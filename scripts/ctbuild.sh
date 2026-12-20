#!/bin/sh
# Build the compile-time stress test with raised constexpr evaluation limits — duck exposes
# no passthrough for -fconstexpr-* flags, so this drives g++ directly (micron dev-tree
# include order matches duckfiles/tests.duck). Compile success == the comptime round-trips are
# proven; the produced binary is a no-op.
set -e
cd "$(dirname "$0")/.."
src="${1:-tests/rigor/comptime_stress.cpp}"
base=$(basename "$src" | sed 's/\.[^.]*$//')
mkdir -p bin
/usr/bin/g++ -std=c++26 -O2 -march=native -fext-numeric-literals \
  -fconstexpr-ops-limit=2000000000 -fconstexpr-loop-limit=200000000 -fconstexpr-depth=1024 \
  -DCJSON_CT_STRESS \
  -I../micron/tests -I../micron -I../micron/src \
  "$src" -lpthread -o "bin/$base"
echo "ctbuild: $src -> bin/$base (comptime static_asserts proven)"
