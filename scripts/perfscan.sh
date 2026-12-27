#!/bin/sh
# keep hardware event sets small and disable the nested bbench counters
set -eu
binary=$1
shift
cpu=${CPU:-0}
for events in cycles:u,instructions:u,branches:u,branch-misses:u,page-faults \
              cycles:u,cache-misses:u,L1-dcache-load-misses:u,dTLB-load-misses:u
do
  taskset -c "$cpu" perf stat -e "$events" -- "$binary" --stat "$@" >/dev/null
done

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
taskset -c "$cpu" perf record -q -e cycles:u -F 997 -o "$tmp/perf.data" -- "$binary" --stat "$@" >/dev/null
perf report --stdio --no-children --percent-limit 1 --sort symbol -i "$tmp/perf.data" | head -60
