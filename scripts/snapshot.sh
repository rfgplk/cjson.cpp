#!/bin/sh
# keep the table and counters from the same run
set -eu
cd "$(dirname "$0")/.."
mkdir -p benches/results
snapshot_section() {
  taskset -c "$cpu" perf stat -j -o "$tmp/$section.perf" -e context-switches,minor-faults,major-faults,page-faults \
    -- "$binary" --legacy "$@" > "$tmp/$section.table"
  test -s "$tmp/$section.table"
}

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
  cpu=${CPU:-0}
  sections=all
  # start each generated input with a fresh process and separate fault counters
  if [ "$name" = records_vs ]; then
    sections="tiny objects digits dense floats escapes spans utf8 sparse"
  fi
  for section in $sections; do
    if [ "$section" = all ]; then
      snapshot_section
    else
      snapshot_section "$section"
    fi
  done
  python3 - "$tmp" "$name" "$cpu" "$sections" <<'PY'
import hashlib
import json
import os
import platform
import subprocess
import sys
from pathlib import Path

directory, name, cpu, sections = sys.argv[1:]
tmp = Path(directory)
rows, stats = [], []
for section in sections.split():
    lines = (tmp / f"{section}.table").read_text().splitlines()
    if section != "all":
        if len(lines) < 4 or not lines[2].startswith(f"### {section} ") or (rows and lines[:2] != rows[:2]):
            raise ValueError(f"unexpected table header for {section}")
        if rows:
            lines = lines[2:]
    rows.extend(lines)
    for line in (tmp / f"{section}.perf").read_text().splitlines():
        if line.strip():
            event = json.loads(line)
            if section != "all":
                event["section"] = section
            stats.append(event)
data = {"benchmark": name, "logical_cpu": int(cpu), "kernel": platform.release(),
        "cpu": next(s.split(":", 1)[1].strip() for s in Path("/proc/cpuinfo").read_text().splitlines() if s.startswith("model name")),
        "revision": subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip(),
        "perf": stats}
# Limit the working-tree check to the codec. Saving one table changes the
# checkout before the other drivers have even run.
if subprocess.check_output(["git", "status", "--porcelain", "--", "src"]):
    digest = hashlib.sha256()
    for path in sorted(Path("src").rglob("*.hpp")):
        digest.update(str(path).encode() + b"\0" + path.read_bytes())
    data["working_tree_sha256"] = digest.hexdigest()
if Path("../micron/.git").exists():
    data["micron"] = subprocess.check_output(["git", "-C", "../micron", "rev-parse", "HEAD"], text=True).strip()
if name.endswith("_vs"):
    sys.path.insert(0, "scripts")
    from build_vs import BASE, TARGETS
    cache = Path(os.environ.get("VS_DIR", BASE)) / "cjson-vs-build"
    receipts = {lib: cache / lib / "build.json" for lib in TARGETS.get(name, ())}
    if receipts and all(path.is_file() for path in receipts.values()):
        builds = {lib: json.loads(path.read_text()) for lib, path in receipts.items()}
        data["libraries"] = {lib: build["commit"] for lib, build in builds.items()}
        first = next(iter(builds.values()))
        for key in ("compilers", "flags"):
            if key in first and all(build.get(key) == first[key] for build in builds.values()):
                data[key] = first[key]
(tmp / "table").write_text("\n".join(rows).rstrip() + "\n")
(tmp / "metadata").write_text(json.dumps(data, indent=2) + "\n")
PY
  mv "$tmp/metadata" "$out.json"
  mv "$tmp/table" "$out.bbench"
  rm -rf "$tmp"
  trap - EXIT
done
