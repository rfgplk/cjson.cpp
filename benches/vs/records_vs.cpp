#include "../support/records.hpp"
#include <yyjson.h>

#include <cstdio>

extern "C" {
void *sj_dom_parser_new();
void sj_dom_parser_free(void *);
int sj_dom_parse(void *, const char *, unsigned long);
void *gl_new();
void gl_free(void *);
int gl_parse(void *, const char *, unsigned long);
void *rj_new();
void rj_free(void *);
int rj_parse(void *, const char *, unsigned long);
void *bj_new();
void bj_free(void *);
int bj_parse(void *, const char *, unsigned long);
void *nl_new();
void nl_free(void *);
int nl_parse(void *, const char *, unsigned long);
void *jc_new();
void jc_free(void *);
int jc_parse(void *, const char *, unsigned long);
int parson_parse(void *, const char *, unsigned long);
int cjson_c_parse(void *, const char *, unsigned long);
}

namespace
{
struct adapter {
  const char *name;
  void *(*create)();
  void (*destroy)(void *);
  int (*parse)(void *, const char *, unsigned long);
};

constexpr adapter parsers[] = {
  { "simdjson-dom", sj_dom_parser_new, sj_dom_parser_free, sj_dom_parse },
  { "glaze", gl_new, gl_free, gl_parse },
  { "rapidjson", rj_new, rj_free, rj_parse },
  { "boost.json", bj_new, bj_free, bj_parse },
  { "nlohmann", nl_new, nl_free, nl_parse },
  { "jsoncpp", jc_new, jc_free, jc_parse },
  { "parson", nullptr, nullptr, parson_parse },
  { "cJSON", nullptr, nullptr, cjson_c_parse },
};

template<class Fn>
bool
measure(const char *name, usize n, Fn parse)
{
  bool ok = true;
  auto row = mb::bench_one("parse", name, n, n, [&] {
    const bool success = parse();
    ok &= success;
    mb::sink_bool(success);
  });
  if ( !ok ) {
    micron::io::println("parse failed for ", name, " on ", bench_output::section);
    return false;
  }
  mb::print_row(row);
  return true;
}
}      // namespace

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "records_vs") ) return 2;
  const bool file = argc == 2 and corpus_data::corpus_path(argv[1]);
  return records::each(argc, argv, [file](cjson::bytes in) {
    auto buf = reinterpret_cast<const char *>(in.ptr);
    cjson::scratch sc;
    if ( !measure("cjson", in.len, [&] { return cjson::parse(in).is_first(); }) ) return false;
    if ( !measure("cjson-reuse", in.len, [&] { return cjson::parse_reuse(in, {}, sc).is_first(); }) ) return false;
    if ( !measure("yyjson", in.len, [&] {
           auto *doc = yyjson_read(buf, in.len, 0);
           if ( !doc ) return false;
           yyjson_doc_free(doc);
           return true;
         }) )
      return false;
    for ( auto &parser : parsers ) {
      void *state = parser.create ? parser.create() : nullptr;
      if ( parser.create and !state ) return false;
      // some parsers reject real files with duplicate keys
      if ( file and parser.parse(state, buf, in.len) != 1 ) {
        std::fprintf(stderr, "%s rejected %s before timing, skipping row\n", parser.name, bench_output::section);
        if ( parser.destroy ) parser.destroy(state);
        continue;
      }
      bool ok = measure(parser.name, in.len, [&] { return parser.parse(state, buf, in.len) == 1; });
      if ( parser.destroy ) parser.destroy(state);
      if ( !ok ) return false;
    }
    return true;
  });
}
