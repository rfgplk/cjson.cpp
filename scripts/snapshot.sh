#!/bin/sh
# keep the table and counters from the same run
set -eu
cd "$(dirname "$0")/.."
mkdir -p benches/results
if [ "$#" -eq 0 ]; then
  set -- bin/benches/* bin/vs/*_vs
fi
for target do
  name=$(basename "$target")
  case "$name" in
    *_vs) binary=bin/vs/$name ;;
    *) binary=bin/benches/$name ;;
  esac
  case "$name" in
    '*'|'*_vs') continue ;;
    huge_vs) [ -f benches/corpora/web/1GB.json ] || continue ;;
  esac
  [ -x "$binary" ] && [ -f "$binary" ] || { echo "missing $binary" >&2; exit 1; }
  out="benches/results/$name"
  echo "snapshot $binary -> $out"
  tmp=$(mktemp -d)
  trap 'rm -rf "$tmp"' EXIT
  taskset -c "${CPU:-0}" perf stat -j -o "$tmp/stat" -e context-switches,minor-faults,major-faults,page-faults \
    -- "$binary" --legacy > "$tmp/table"
  test -s "$tmp/table"
  python3 - "$tmp/stat" "$tmp/metadata" "$name" <<'PY'
import json
import platform
import subprocess
import sys
from pathlib import Path

stats, output, name = sys.argv[1:]
data = {"benchmark": name, "kernel": platform.release(),
        "cpu": next(s.split(":", 1)[1].strip() for s in Path("/proc/cpuinfo").read_text().splitlines() if s.startswith("model name")),
        "revision": subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip(),
        "perf": [json.loads(s) for s in Path(stats).read_text().splitlines() if s.strip()]}
Path(output).write_text(json.dumps(data, indent=2) + "\n")
PY
  mv "$tmp/metadata" "$out.json"
  mv "$tmp/table" "$out.bbench"
  rm "$tmp/stat"
  rmdir "$tmp"
  trap - EXIT
done
