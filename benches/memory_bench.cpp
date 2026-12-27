#include "../src/cjson/cjson.hpp"
#include "_bench_common.hpp"
#include "support/corpus.hpp"
#include <micron/linux/sys/resource.hpp>

namespace
{
template<class Fn>
bool
measure(const char *op, cjson::bytes in, cjson::scratch &sc, Fn parse)
{
  auto step = [&] {
    auto result = parse();
    if ( result.is_second() ) return false;
    const auto &doc = result.template cast<cjson::doc>();
    mb::sink_size(doc.size());
    return doc.consumed() == in.len;
  };
  if ( !step() ) return false;
  const usize reps = bench_output::quick ? 1 : 1 + (8u << 20) / in.len;
  f64 minor[mb::K_MEASUREMENTS], major[mb::K_MEASUREMENTS], ns[mb::K_MEASUREMENTS];
  for ( u32 i = 0; i < mb::K_MEASUREMENTS; ++i ) {
    micron::posix::rusage_t before{}, after{};
    bbench::time_clock_mono clock{};
    if ( micron::posix::getrusage(micron::posix::rusage_thread, before) < 0 ) return false;
    clock.begin();
    for ( usize j = 0; j < reps; ++j )
      if ( !step() ) return false;
    clock.end();
    if ( micron::posix::getrusage(micron::posix::rusage_thread, after) < 0 ) return false;
    minor[i] = f64(after.ru_minflt - before.ru_minflt) / reps;
    major[i] = f64(after.ru_majflt - before.ru_majflt) / reps;
    ns[i] = clock.elapsed<bbench::time_resolution::ns>() / f64(reps);
  }
  const usize retained = sc.idx_cap * sizeof(u32) + sc.pool_cap + sc.vals_cap * sizeof(cjson::value);
  bench_output::row(op, "cjson", in.len,
                    { { "GB/s", f64(in.len) / mb::median_f64(ns, mb::K_MEASUREMENTS) },
                      { "minor/op", mb::median_f64(minor, mb::K_MEASUREMENTS) },
                      { "major/op", mb::median_f64(major, mb::K_MEASUREMENTS) },
                      { "scratch(B)", f64(retained) } });
  return true;
}
}      // namespace

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "memory_bench") or argc > 2 ) return 2;
  mb::pin_cpu0();
  bool ran = false;
  for ( auto name : corpus_data::cases ) {
    if ( argc == 2 and !bench_output::equal(name, argv[1]) ) continue;
    ran = true;
    auto buffer = corpus_data::slurp(corpus_data::corpus_path(name));
    const cjson::bytes in{ buffer.cbegin(), buffer.size() };
    if ( !in.len ) return 1;
    bench_output::section = name;
    cjson::scratch sc;
    if ( !measure("parse/owning", in, sc, [&] { return cjson::parse(in); })
         or !measure("parse/scratch", in, sc, [&] { return cjson::parse(in, {}, sc); })
         or !measure("parse/reuse", in, sc, [&] { return cjson::parse_reuse(in, {}, sc); }) )
      return 1;
  }
  return ran ? 0 : 2;
}
