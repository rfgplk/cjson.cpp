#include "../support/records.hpp"

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "scan_bench") ) return 2;
  return records::each(argc, argv, [](cjson::bytes in) {
    cjson::scratch sc;
    if ( !sc.ensure(in.len) or !sc.ensure_pool(in.len + cjson::padding) ) return false;
    const max_t count = cjson::__scan::index_input(in.ptr, in.len, sc.idx, {});
    if ( count <= 0 ) return false;
    auto run = [&](const char *name, auto scan) {
      bool ok = true;
      auto row = mb::bench_one(name, "cjson", in.len, in.len, [&] {
        const max_t n = scan();
        ok &= n == count;
        mb::clobber(sc.idx);
        mb::sink_size(usize(n));
      });
      if ( ok ) mb::print_row(row);
      return ok;
    };
    return run("scan/index", [&] { return cjson::__scan::index_input(in.ptr, in.len, sc.idx, {}); })
           and run("scan/index+copy", [&] { return cjson::__scan::index_input_copy(in.ptr, in.len, sc.idx, sc.pool, {}); })
           and run("scan/skip-utf8", [&] { return cjson::__scan::index_input(in.ptr, in.len, sc.idx, { .skip_utf8 = true }); });
  });
}
