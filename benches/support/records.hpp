#pragma once

#include "../../src/cjson/cjson.hpp"
#include "../_bench_common.hpp"
#include "corpus.hpp"

namespace records
{
struct shape {
  const char *name;
  const char *element;
  usize count;
};

inline constexpr shape shapes[] = {
  { "tiny", R"({"id":7,"ok":true,"tag":"new"})", 1 },
  { "objects", R"({"id":24312,"active":false,"score":15.25,"name":"alpha","meta":{"v":2,"tags":["x","y"]}})", 512 },
  { "digits", "0,1,2,3,4,5,6,7,8,9", 3000 },
  { "dense", R"([0,1,2,-3,true,false,null,[],{}])", 1024 },
  { "floats", R"([0.01,-372.96,1.457e12,5.25e-17,1234567.875])", 1024 },
  { "escapes", R"({"path":"start/0123456789/abcde\\x\n\u03bb\ud83d\ude00","name":"caf\u00e9"})", 512 },
  { "spans", R"(["a\nx","b\tcd","c\r123","d\n12345","e\t123456789","f\n1234567890123456789"])", 768 },
  { "utf8", R"({"city":"Zagreb","currency":"€","text":"日本語 δοκιμή пример"})", 512 },
  { "sparse",
    R"("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")",
    256 },
};

// keep the nul and simd padding outside the document length
template<class Fn>
int
each(int argc, char **argv, Fn fn)
{
  if ( argc > 2 ) return 2;
  mb::pin_cpu0();
  mb::print_header();
  auto run = [&](const char *name, const u8 *ptr, usize size) {
    const cjson::bytes in{ ptr, size };
    if ( cjson::validate(in) != cjson::error::ok ) return false;
    bench_output::section = name;
    if ( bench_output::legacy ) micron::io::println("### ", name, "  (", size, " B)");
    return fn(in);
  };
  if ( argc == 2 ) {
    if ( auto path = corpus_data::corpus_path(argv[1]) ) {
      auto data = corpus_data::slurp(path);
      const usize n = data.size();
      if ( !n ) return 1;
      for ( usize i = 0; i < cjson::padding; ++i ) data.push_back(0);
      return run(argv[1], data.cbegin(), n) ? 0 : 1;
    }
  }
  bool ran = false;
  for ( auto s : shapes ) {
    if ( argc == 2 and !bench_output::equal(argv[1], s.name) ) continue;
    ran = true;
    alignas(64) static u8 buffer[(64u << 10) + cjson::padding];
    usize n = 0;
    buffer[n++] = '[';
    for ( usize i = 0; i < s.count; ++i ) {
      if ( i ) buffer[n++] = ',';
      for ( auto p = s.element; *p; ++p ) {
        if ( n >= sizeof(buffer) - cjson::padding - 1 ) return 1;
        buffer[n++] = u8(*p);
      }
    }
    buffer[n++] = ']';
    for ( usize i = 0; i < cjson::padding; ++i ) buffer[n + i] = 0;
    if ( !run(s.name, buffer, n) ) return 1;
  }
  return ran ? 0 : 2;
}
}      // namespace records
