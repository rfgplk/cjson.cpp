#!/usr/bin/env python3
"""sample one parse region per process with perf stat and report event medians."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess as sp
import sys

ROOT = Path(__file__).resolve().parents[1]
REGIONS = ("reuse", "owning", "scratch", "s1", "poolcopy", "build", "validate", "wmin", "wpretty", "msweep")
GROUPS = (
    "cycles,instructions,branches,branch-misses,page-faults,major-faults",
    "cycles,L1-dcache-load-misses,dTLB-load-misses,cache-misses",
    "cycles,idq_uops_not_delivered.core,uops_retired.retire_slots,resource_stalls.any",
    "cycles,idq.mite_uops,idq.dsb_uops,icache.ifetch_stall",
    "cycles,cycle_activity.stalls_l1d_pending,cycle_activity.stalls_l2_pending",
    "cycles,stalled-cycles-frontend,stalled-cycles-backend",
)


def measure(events, command):
    group = ",".join(f"{e}:u" for e in events.split(","))
    result = sp.run(["perf", "stat", "-x", ";", "-e", group, "--", *command], cwd=ROOT, text=True,
                    env={**os.environ, "LC_ALL": "C"}, stdout=sp.DEVNULL, stderr=sp.PIPE, check=True)
    values = {}
    for line in result.stderr.splitlines():
        fields = line.split(";")
        if len(fields) >= 5 and fields[2].removesuffix(":u") in events.split(","):
            if fields[0].startswith("<") or float(fields[4]) < 99:
                raise ValueError(f"unavailable or multiplexed counter {fields[2]}")
            values[fields[2].removesuffix(":u")] = float(fields[0])
    if set(values) != set(events.split(",")):
        raise ValueError(f"incomplete perf output for {events}")
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("region", nargs="?", choices=("all", *REGIONS), default="all")
    parser.add_argument("corpus", nargs="?", default="twitter")
    parser.add_argument("--binary", type=Path, default=ROOT / "bin/benches/uarch_probe")
    parser.add_argument("--baseline", type=Path, help="alternate with this probe each round")
    parser.add_argument("--cpu", type=int, default=min(os.sched_getaffinity(0)))
    parser.add_argument("--rounds", type=int, default=7)
    parser.add_argument("--core", action="store_true", help="limit collection to instructions, branches, cycles and faults")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    if args.rounds < 1 or args.cpu not in os.sched_getaffinity(0):
        parser.error("invalid round count or cpu")
    binaries = [args.binary.resolve()]
    if args.baseline:
        binaries.append(args.baseline.resolve())
    groups = []
    for group in GROUPS[:1] if args.core else GROUPS:
        try:
            measure(group, ["true"])
            groups.append(group)
        except (ValueError, sp.CalledProcessError) as error:
            if group == GROUPS[0]:
                sys.exit(getattr(error, "stderr", None) or str(error))
            print(f"Skipping unsupported group {group}", file=sys.stderr)
    for region in REGIONS if args.region == "all" else (args.region,):
        for events in groups:
            samples = {path: [] for path in binaries}
            for repeat in range(args.rounds):
                for binary in binaries[::1 if repeat % 2 == 0 else -1]:
                    cmd = ["taskset", "-c", str(args.cpu), binary, "--stat", region, args.corpus]
                    samples[binary].append(measure(events, cmd))
            for binary, rows in samples.items():
                medians = {k: statistics.median(row[k] for row in rows) for k in rows[0]}
                if args.json:
                    print(json.dumps(dict(binary=str(binary), region=region, corpus=args.corpus, cpu=args.cpu,
                                          rounds=args.rounds, counters=medians)), flush=True)
                else:
                    print(binary.name, region, args.corpus, *(f"{k}={v:.0f}" for k, v in medians.items()), flush=True)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, sp.CalledProcessError) as error:
        sys.exit(getattr(error, "stderr", None) or str(error))
