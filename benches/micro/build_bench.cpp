#include "../support/records.hpp"

int
main(int argc, char **argv)
{
  if ( !bench_output::parse(argc, argv, "build_bench") ) return 2;
  return records::each(argc, argv, [](cjson::bytes in) {
    cjson::scratch sc;
    if ( !sc.ensure(in.len) or !sc.ensure_pool(in.len + cjson::padding) ) return false;
    const max_t count = cjson::__scan::index_input(in.ptr, in.len, sc.idx, {});
    if ( count <= 0 or !sc.ensure_vals(usize(count) + 2) ) return false;
    cjson::__parse::arena arena{ sc.vals, sc.vals_cap };
    bool ok = true;
    mb::print_row(mb::bench_one("validate/indexes", "cjson", in.len, in.len, [&] {
      usize used = 0;
      ok &= cjson::__parse::validate_indexes(in.ptr, in.len, sc.idx, count, {}, used) == 0 and used == in.len;
      mb::sink_size(used);
    }));
    // strings are decoded in place, so restore the pool for every build
    mb::print_row(mb::bench_one("build/copy", "cjson", in.len, in.len, [&] {
      micron::memcpy(sc.pool, in.ptr, in.len + cjson::padding);
      mb::clobber(sc.pool);
    }));
    auto run = [&](const char *op, cjson::opts opts) {
      mb::print_row(mb::bench_one(op, "cjson", in.len, in.len, [&] {
        micron::memcpy(sc.pool, in.ptr, in.len + cjson::padding);
        usize used = 0;
        const max_t n = cjson::__parse::build(sc.pool, in.len, sc.idx, count, opts, arena, used);
        ok &= n > 0 and used == in.len;
        mb::clobber(arena.slab);
        mb::sink_size(usize(n));
      }));
    };
    run("build/copy+dom", {});
    run("build/copy+raw", { .numbers_as_raw = true });
    return ok;
  });
}
