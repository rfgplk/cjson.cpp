#!/usr/bin/env python3
"""compare identical workloads against two header trees in alternating order."""
import argparse
from io import BytesIO
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess as sp
import sys
import tarfile
import tempfile

from run_benches import BASE, RECIPES, ROOT, build_native


def compile_pair(tmp, name, ref, base):
    # relative includes in the workloads resolve against a private copy of each tree
    (tmp / "micron").symlink_to(ROOT.parent / "micron", target_is_directory=True)
    pair = {}
    revision = sp.check_output(["git", "rev-parse", "--verify", f"{ref}^{{commit}}"], cwd=ROOT, text=True).strip()
    print(f"Comparing working tree with {revision}", file=sys.stderr)
    for label in ("current", "baseline"):
        root = tmp / label
        shutil.copytree(ROOT / "benches", root / "benches", ignore=shutil.ignore_patterns("corpora", "results", "charts"))
        if label == "baseline":
            data = sp.check_output(["git", "archive", revision, "src"], cwd=ROOT)
            with tarfile.open(fileobj=BytesIO(data)) as archive:
                archive.extractall(root, filter="data")
        else:
            (root / "src").symlink_to(ROOT / "src", target_is_directory=True)
        if name in RECIPES:
            target = root / "bin/benches"
            target.mkdir(parents=True)
            build_native(root, name)
        else:
            import build_vs
            target = root / "bin/vs"
            build_vs.build(root / f"benches/vs/{name}.cpp", base, root)
        pair[label] = target / name
    return pair


def read_rows(binary, cpu, options):
    command = ["taskset", "-c", str(cpu), binary, "--json", *options]
    out = sp.check_output(command, cwd=ROOT, text=True)
    rows = {}
    for line in out.splitlines():
        record = json.loads(line)
        key = tuple(record.pop(field) for field in ("section", "op", "impl", "N"))
        if key in rows:
            raise ValueError(f"duplicate row {key}")
        if record.get("cyc/op", 1) is None:
            raise ValueError("hardware counters unavailable")
        rows[key] = record
    if not rows:
        raise ValueError(f"no measurements from {binary}")
    return rows


def compare(pair, args, options):
    runs = {label: [] for label in pair}
    keys = None
    for i in range(args.rounds):
        for label in list(pair)[::1 if i % 2 == 0 else -1]:
            rows = read_rows(pair[label], args.cpu, options)
            if keys is None:
                keys = rows.keys()
            if keys != rows.keys():
                raise ValueError(f"mismatched rows in round {i + 1}: {keys ^ rows.keys()}")
            runs[label].append(rows)
        print(f"Round {i + 1}/{args.rounds}", file=sys.stderr, flush=True)
    for key in keys:
        changes = {}
        for metric in runs["current"][0][key]:
            med = {label: statistics.median(row[key][metric] for row in samples) for label, samples in runs.items()}
            previous = med["baseline"]
            med["delta%"] = 100 * (med["current"] / previous - 1) if previous else None
            changes[metric] = med
        if args.json:
            print(json.dumps(dict(section=key[0], op=key[1], impl=key[2], N=key[3], rounds=args.rounds, metrics=changes),
                             allow_nan=False))
        else:
            print(*key)
            for name, result in changes.items():
                pct = result["delta%"]
                delta = f"{pct:+.2f}%" if pct is not None else "-"
                print(f"  {name:<16} {result['baseline']:>15.3f} -> {result['current']:>15.3f} {delta:>10}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bench", help="source stem or path, including micro and vs targets")
    parser.add_argument("rounds", nargs="?", type=int, default=7)
    parser.add_argument("--ref", default="HEAD")
    parser.add_argument("--copy", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--cpu", type=int, default=min(os.sched_getaffinity(0)))
    parser.add_argument("--dir", type=Path, default=BASE)
    parser.add_argument("--current", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--json", action="store_true")
    argv = sys.argv[1:]
    split = argv.index("--") if "--" in argv else len(argv)
    args = parser.parse_args(argv[:split])
    name = Path(args.bench).stem
    if name not in RECIPES and not (ROOT / f"benches/vs/{name}.cpp").is_file():
        parser.error(f"unknown benchmark {name}")
    if args.rounds < 1 or args.cpu not in os.sched_getaffinity(0):
        parser.error("invalid round count or cpu")
    if bool(args.current) != bool(args.baseline):
        parser.error("supply both --current and --baseline for prebuilt comparisons")
    with tempfile.TemporaryDirectory() as work:
        if args.current:
            pair = dict(current=args.current.resolve(), baseline=args.baseline.resolve())
        else:
            pair = compile_pair(Path(work), name, args.ref, args.dir.resolve())
        compare(pair, args, argv[split+1:])


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, sp.SubprocessError) as error:
        sys.exit(f"ab: {error}")
