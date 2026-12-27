//  Copyright (c) 2025- David Lucius Severus
//
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE or copy at
//  http://www.boost.org/LICENSE_1_0.txt

// select one region and one corpus for perf stat with --stat
#include "../src/cjson/cjson.hpp"
#include "_bench_common.hpp"
#include "support/corpus.hpp"

using namespace corpus_data;

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "uarch_probe") ) return 2;
  mb::pin_cpu0();

  const char *region = argc > 1 ? argv[1] : nullptr;
  const char *corpus = argc > 2 ? argv[2] : "twitter";
  const bool all = region == nullptr or streq(region, "all");
  auto want = [&](const char *r) noexcept { return all or streq(region, r); };

  auto data = slurp(corpus_path(corpus));
  if ( argc > 3 or data.size() == 0 ) return 2;
  const usize n = data.size();

  bench_output::section = corpus;
  mb::print_header();
  const cjson::bytes in{ data.cbegin(), n };
  if ( want("reuse") or want("owning") or want("scratch") ) {
    cjson::scratch sc;
    auto run = [&](const char *name, auto parse) {
      auto row = mb::bench_one(name, "cjson", n, n, [&] {
        auto result = parse();
        if ( result.is_second() ) [[unlikely]]
          __builtin_trap();
        mb::sink_size(result.template cast<cjson::doc>().size());
      });
      mb::print_row(row);
    };
    if ( want("reuse") ) run("parse/reuse", [&] { return cjson::parse_reuse(in, {}, sc); });
    if ( want("scratch") ) run("parse/scratch", [&] { return cjson::parse(in, {}, sc); });
    if ( want("owning") ) run("parse/owning", [&] { return cjson::parse(in); });
    if ( !all ) return 0;
  }
  if ( !(want("s1") or want("build") or want("poolcopy") or want("validate") or want("wmin") or want("wpretty") or want("msweep")) )
    return 2;

  micron::vector<u8> pristine = data.clone();
  for ( usize i = 0; i < cjson::padding; i++ ) pristine.push_back(i == 0 ? 0 : 0x20);

  cjson::scratch sc;
  if ( !sc.ensure(n) ) return 1;
  const max_t nidx = cjson::__scan::index_input(pristine.cbegin(), n, sc.idx, {});
  if ( nidx <= 0 ) return 1;

  if ( want("s1") ) {
    mb::print_row(mb::bench_one("uarch/s1", "cjson", n, n, [&] {
      const max_t r = cjson::__scan::index_input(pristine.cbegin(), n, sc.idx, {});
      mb::sink_size(usize(r));
    }));
  }

  if ( want("poolcopy") or want("build") ) {
    micron::vector<u8> pool = pristine.clone();
    cjson::__parse::arena a;
    if ( !a.ensure(usize(nidx) + 8, 0) ) return 1;

    if ( want("poolcopy") ) {
      mb::print_row(mb::bench_one("uarch/poolcopy", "cjson", n, n, [&] {
        micron::memcpy(pool.begin(), pristine.cbegin(), n + cjson::padding);
        mb::clobber(pool.begin());
      }));
    }

    if ( want("build") ) {
      mb::print_row(mb::bench_one("uarch/copy+build", "cjson", n, n, [&] {
        micron::memcpy(pool.begin(), pristine.cbegin(), n + cjson::padding);
        usize consumed = 0;
        const max_t r = cjson::__parse::build(pool.begin(), n, sc.idx, nidx, {}, a, consumed);
        if ( r < 0 ) __builtin_trap();
        mb::sink_size(usize(r));
      }));
    }
    a.release();
  }

  if ( want("validate") ) {
    mb::print_row(mb::bench_one("uarch/validate-fsm", "cjson", n, n, [&] {
      usize consumed = 0;
      const max_t r = cjson::__parse::validate_indexes(pristine.cbegin(), n, sc.idx, nidx, {}, consumed);
      if ( r < 0 ) __builtin_trap();
      mb::sink_size(usize(r));
    }));
  }

  if ( want("wmin") or want("wpretty") ) {
    auto r = cjson::parse(cjson::bytes{ data.cbegin(), n }, cjson::opts{ .with_write_bound = true });
    if ( r.is_second() ) return 1;
    {
      const cjson::doc &d = r.cast<cjson::doc>();
      const usize cap = cjson::write_bound(d, cjson::style{ .indent = 4 });
      micron::vector<u8> out;
      out.reserve(cap + 8);

      if ( want("wmin") ) {
        mb::print_row(mb::bench_one("uarch/emit-minify", "cjson", n, n, [&] {
          const max_t w = cjson::write_into(d, cjson::wbytes{ out.begin(), cap });
          if ( w < 0 ) __builtin_trap();
          mb::sink_size(usize(w));
        }));
      }
      if ( want("wpretty") ) {
        mb::print_row(mb::bench_one("uarch/emit-pretty4", "cjson", n, n, [&] {
          const max_t w = cjson::write_into(d, cjson::wbytes{ out.begin(), cap }, cjson::style{ .indent = 4 });
          if ( w < 0 ) __builtin_trap();
          mb::sink_size(usize(w));
        }));
      }
    }
  }

  if ( want("msweep") ) {
    micron::vector<u8> out;
    out.reserve(n + 8);
    cjson::scratch msc;
    mb::print_row(mb::bench_one("uarch/minify-sweep", "cjson", n, n, [&] {
      const max_t r = cjson::minify_into(data.cbegin(), n, out.begin(), n, {}, msc);
      mb::sink_size(usize(r));
    }));
  }

  return 0;
}
