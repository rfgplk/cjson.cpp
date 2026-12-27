//  Copyright (c) 2025- David Lucius Severus
//
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE or copy at
//  http://www.boost.org/LICENSE_1_0.txt

// dom parse throughput per corpus file: owning parse, scratch-hot parse, validate-only
// and stage-1-only rows. cyc/op is a whole-document operation; bytes/cycle falls out of
// the size column. build via duckfiles/benches.duck; run pinned (the harness pins cpu 0)

#include "_bench_common.hpp"

#include "../src/cjson/cjson.hpp"

#include "support/corpus.hpp"

using corpus_data::slurp;

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "parse_bench") ) return 2;
  mb::pin_cpu0();
  mb::print_header();

  const bool only_s1 = argc == 2 and bench_output::equal(argv[1], "s1");
  const bool only_s2 = argc == 2 and bench_output::equal(argv[1], "s2");
  const bool big = argc == 2 and bench_output::equal(argv[1], "big");
  if ( argc > 1 and !(only_s1 or only_s2 or big) ) return 2;

  bool ok = true;
  auto check = [&](bool success) {
    ok &= success;
    mb::sink_bool(success);
  };
  if ( !only_s1 and !only_s2 ) {
    auto data = slurp("benches/corpora/sample.json");
    const cjson::bytes in{ data.cbegin(), data.size() };
    if ( !in.len or cjson::validate(in) == cjson::error::ok ) return 1;
    cjson::scratch sc;
    mb::print_row(mb::bench_one("reject/syntax", "cjson", in.len, in.len, [&] { check(cjson::parse_reuse(in, {}, sc).is_second()); }));
  }
  for ( auto name : corpus_data::cases ) {
    if ( only_s2 ) break;
    auto data = slurp(corpus_data::corpus_path(name));
    const cjson::bytes in{ data.cbegin(), data.size() };
    if ( !in.len or cjson::validate(in) != cjson::error::ok ) return 1;
    bench_output::section = name;
    constexpr cjson::opts nd{};

    if ( !only_s1 ) {
      // owning parse (alloc + copy + stage1 + build per op)
      mb::print_row(mb::bench_one("parse/owning", "cjson", data.size(), data.size(), [&] {
        auto r = cjson::parse(in, nd);
        check(r.is_first());
      }));

      // scratch-hot parse (index buffer retained across ops)
      {
        cjson::scratch sc;
        mb::print_row(mb::bench_one("parse/scratch", "cjson", data.size(), data.size(), [&] {
          auto r = cjson::parse(in, nd, sc);
          check(r.is_first());
        }));
      }

      // fully-warm parse
      {
        cjson::scratch sc;
        mb::print_row(mb::bench_one("parse/reuse", "cjson", data.size(), data.size(), [&] {
          auto r = cjson::parse_reuse(in, nd, sc);
          check(r.is_first());
        }));
      }

      // validate only (no arena, no pool copy)
      mb::print_row(
          mb::bench_one("validate", "cjson", data.size(), data.size(), [&] { check(cjson::validate(in, nd) == cjson::error::ok); }));
    }

    // stage 1 only: structural indexing over a padded copy (measures the sweep itself)
    {
      cjson::scratch sc;
      if ( !sc.ensure(data.size()) ) return 1;
      micron::vector<u8> padded = data.clone();
      for ( usize i = 0; i < cjson::padding; i++ ) padded.push_back(i == 0 ? 0 : 0x20);
      mb::print_row(mb::bench_one("stage1", "cjson", data.size(), data.size(), [&] {
        const max_t n = cjson::__scan::index_input(padded.cbegin(), data.size(), sc.idx, {});
        ok &= n > 0;
        mb::sink_size(usize(n));
      }));
    }
  }
  if ( only_s1 ) return ok ? 0 : 1;

  // stage-2 isolation
  const char *s2files[] = { "twitter", "5MB" };
  for ( auto name : s2files ) {
    bench_output::section = name;
    auto data = slurp(corpus_data::corpus_path(name));
    if ( data.size() == 0 ) return 1;
    const usize n = data.size();
    micron::vector<u8> pristine = data.clone();
    for ( usize i = 0; i < cjson::padding; i++ ) pristine.push_back(i == 0 ? 0 : 0x20);
    micron::vector<u8> pool = pristine.clone();
    cjson::scratch sc;
    if ( !sc.ensure(n) ) return 1;
    const max_t nidx = cjson::__scan::index_input(pristine.cbegin(), n, sc.idx, {});
    if ( nidx < 0 ) return 1;
    cjson::__parse::arena a;
    if ( !a.ensure(usize(nidx) + 8, 0) ) return 1;

    mb::print_row(mb::bench_one("stage2/poolcopy", "cjson", n, n, [&] {
      micron::memcpy(pool.begin(), pristine.cbegin(), n + cjson::padding);
      mb::clobber(pool.begin());
    }));

    mb::print_row(mb::bench_one("stage2/copy+build", "cjson", n, n, [&] {
      micron::memcpy(pool.begin(), pristine.cbegin(), n + cjson::padding);
      usize consumed = 0;
      const max_t r = cjson::__parse::build(pool.begin(), n, sc.idx, nidx, {}, a, consumed);
      check(r > 0 and consumed == n);
    }));
    a.release();
  }

  // pure build (no copy term)
  {
    bench_output::section = "numeric";
    static u8 num[1u << 20];
    usize w = 0;
    num[w++] = u8('[');
    u64 seed = 0x9e3779b97f4a7c15ull;
    while ( w + 40 < sizeof(num) - cjson::padding ) {
      seed ^= seed << 13;
      seed ^= seed >> 7;
      seed ^= seed << 17;
      u8 *e = cjson::__itoa::write_u64(num + w, seed >> (seed % 48));
      w = usize(e - num);
      if ( (seed & 3) == 0 ) {
        num[w++] = u8('.');
        e = cjson::__itoa::write_u64(num + w, (seed >> 20) % 100000);
        w = usize(e - num);
      }
      num[w++] = u8(',');
    }
    num[w - 1] = u8(']');
    num[w] = 0;
    for ( usize i = w + 1; i < w + cjson::padding; i++ ) num[i] = 0x20;

    cjson::scratch sc;
    if ( !sc.ensure(w) ) return 1;
    const max_t nidx = cjson::__scan::index_input(num, w, sc.idx, {});
    if ( nidx <= 0 ) return 1;
    {
      cjson::__parse::arena a;
      if ( !a.ensure(usize(nidx) + 8, 0) ) return 1;
      mb::print_row(mb::bench_one("stage2/build-numeric", "cjson", w, w, [&] {
        usize consumed = 0;
        const max_t r = cjson::__parse::build(num, w, sc.idx, nidx, {}, a, consumed);
        check(r > 0 and consumed == w);
      }));
      a.release();
    }
  }

  if ( only_s2 ) return ok ? 0 : 1;
  if ( big ) {
    bench_output::section = "random";
    auto data = slurp("benches/corpora/random.json");
    if ( data.size() == 0 ) return 1;
    {
      const cjson::bytes in{ data.cbegin(), data.size() };
      cjson::scratch sc;
      mb::print_row(mb::bench_one(
          "parse/scratch", "cjson", data.size(), data.size(),
          [&] {
            auto r = cjson::parse(in, {}, sc);
            check(r.is_first());
          },
          4));
      mb::print_row(
          mb::bench_one("validate", "cjson", data.size(), data.size(), [&] { check(cjson::validate(in, {}) == cjson::error::ok); }, 4));
    }
  }
  return ok ? 0 : 1;
}
