//  Copyright (c) 2025- David Lucius Severus
//
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE or copy at
//  http://www.boost.org/LICENSE_1_0.txt

// compare full dom parsers on the same padded input
#include "../_bench_common.hpp"
#include "../support/corpus.hpp"

#include "../../src/cjson/cjson.hpp"

#include <yyjson.h>

// simdjson lives behind research/comparison/simdjson_shim.cpp: micron reimplements the x86
// intrinsics, so micron headers and <immintrin.h>-world code cannot share a tu
extern "C" {
void *sj_dom_parser_new();
void sj_dom_parser_free(void *);
int sj_dom_parse(void *, const char *, unsigned long);
void *sj_od_parser_new();
void sj_od_parser_free(void *);
int sj_od_touch(void *, const char *, unsigned long);
};

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "parse_vs") ) return 2;
  mb::pin_cpu0();
  mb::print_header();

  if ( argc > 2 ) return 2;
  bool ran = false;
  for ( auto label : corpus_data::cases ) {
    const char *name = bench_output::equal(label, "large") ? "large-file" : label;
    if ( argc == 2 and !bench_output::equal(name, argv[1]) and !bench_output::equal(label, argv[1]) ) continue;
    auto data = corpus_data::slurp(corpus_data::corpus_path(name));
    usize n = data.size();
    if ( !n ) return 1;
    for ( usize i = 0; i < cjson::padding; ++i ) data.push_back(0);
    auto buf = reinterpret_cast<char *>(data.data());
    const cjson::bytes in{ data.data(), n };
    ran = true;
    bool ok = true;
    auto check = [&](bool success) {
      ok &= success;
      mb::sink_bool(success);
    };

    bench_output::section = name;
    if ( bench_output::legacy ) micron::io::println("### ", name, "  (", n, " B)");

    mb::row group[4];

    // owning doc: allocates and frees its pool + value slab per op, like yyjson's row
    {
      cjson::scratch sc;
      group[0] = mb::bench_one("parse", "cjson", n, n, [&] {
        auto r = cjson::parse(in, {}, sc);
        check(r.is_first());
      });
    }

    // borrowed doc off a warm scratch
    {
      cjson::scratch sc;
      group[1] = mb::bench_one("parse", "cjson-reuse", n, n, [&] {
        auto r = cjson::parse_reuse(in, {}, sc);
        check(r.is_first());
      });
    }

    group[2] = mb::bench_one("parse", "yyjson", n, n, [&] {
      yyjson_doc *d = yyjson_read(buf, n, 0);
      check(d != nullptr);
      if ( d ) yyjson_doc_free(d);
    });

    {
      void *parser = sj_dom_parser_new();
      group[3] = mb::bench_one("parse", "simdjson-dom", n, n, [&] { check(sj_dom_parse(parser, buf, n) == 1); });
      sj_dom_parser_free(parser);
    }

    if ( !ok ) return 1;
    mb::print_group(group, 4);

    // parse+touch-root does fundamentally less work (root-only touch, no full
    // materialize) than the "parse" group above — not comparable, stays its own group.
    {
      void *parser = sj_od_parser_new();
      mb::row solo = mb::bench_one("parse+touch-root", "simdjson-ondemand", n, n, [&] { check(sj_od_touch(parser, buf, n) == 1); });
      sj_od_parser_free(parser);
      if ( !ok ) return 1;
      mb::print_group(&solo, 1);
    }
  }
  return ran ? 0 : 2;
}
