#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
exec git clone --depth=1 https://github.com/rfgplk/micron.cpp.git ../micron
