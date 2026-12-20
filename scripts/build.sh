#!/bin/sh
set -e
cd "$(dirname "$0")/.."
mkdir -p bin
/usr/bin/g++ -std=c++26 -Ofast -fmodulo-sched -fmodulo-sched-allow-regmoves -fgcse-sm -fgcse-las -march=native -ffreestanding -nostdlib -nostdlib++ -fno-stack-protector -fno-exceptions -fno-rtti -m64 -Wall -Wextra -Wpedantic -Wno-variadic-macros -Wno-inline -fext-numeric-literals -flto=8 -Wno-odr -Wno-lto-type-mismatch -fdiagnostics-color=always -fconcepts-diagnostics-depth=2 tests/rigor/freestanding_gate.cpp /usr/src/mc_start/start.s /usr/src/mc_start/start.cpp -I../micron -I../micron/src -L./libs/ -o bin/freestanding_gate
/usr/bin/g++ -std=c++26 -Ofast -fmodulo-sched -fmodulo-sched-allow-regmoves -fgcse-sm -fgcse-las -march=native -m64 -Wall -Wextra -Wpedantic -Wno-variadic-macros -Wno-inline -fstack-protector-all -fstack-clash-protection -fstrict-overflow -fext-numeric-literals -flto=8 -fdiagnostics-color=always -fconcepts-diagnostics-depth=2 benches/support/generate_samples.cpp -lpthread -I../micron -I../micron/src -L./libs/ -o bin/generate_samples
