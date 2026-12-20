#!/usr/bin/env python3
"""Build and run cjson benchmarks. Pass workload options after -- for a single target."""
import argparse
from contextlib import nullcontext
import json
from pathlib import Path
import subprocess as sp
import sys
import shlex

ROOT = Path(__file__).resolve().parents[1]
BASE = Path("/code/Git")


def run(*command):
    sp.run(command, cwd=ROOT, check=True, stdout=sys.stderr)


def build(source, binary, base):
    binary.parent.mkdir(parents=True, exist_ok=True)
    if source.parent.name == "vs":
        build_vs(source, binary, base)
        return
    recipe = RECIPES[source.stem]
    run("duck", *recipe, "-o", binary.parent.relative_to(ROOT))


def recipes():
    result = {}
    for manifest in ['benches.duck']:
        for line in (ROOT / "duckfiles" / manifest).read_text().splitlines():
            if not line.startswith("build benches/"):
                continue
            args = shlex.split(line)
            if "-o" in args:
                i = args.index("-o")
                del args[i:i+2]
            result.setdefault(Path(args[1]).stem, args)
    return result


RECIPES = recipes()


def build_vs(source, binary, base):
    run("scripts/vsbuild.sh", source.relative_to(ROOT), base)


def measure(binary, options, args, stream):
    name = binary.name
    print(f"Running {name}", file=sys.stderr, flush=True)
    command = [binary, "--json" if args.json else "--human", *options]
    result = sp.run(command, cwd=ROOT, text=True, stdout=sp.PIPE, timeout=args.timeout)
    if result.returncode != 0:
        raise RuntimeError(f"unexpected exit {result.returncode}")
    if not result.stdout.strip():
        if name == "flash_bench":
            raise ValueError("no measurements, check io_uring availability and the output directory")
        if name == "huge_vs":
            raise ValueError("no measurements, prepare the corpus with scripts/fetch_corpus.sh --gen-1g")
        raise ValueError("empty output")
    if args.json:
        for line in result.stdout.splitlines():
            record = json.loads(line)
            if not isinstance(record, dict) or not record.keys() >= {"op", "impl", "N"}:
                raise ValueError("missing benchmark fields")
            print(json.dumps({"benchmark": name, **record}, allow_nan=False, ensure_ascii=False), file=stream)
    else:
        print(result.stdout, end="", file=stream)
    stream.flush()


def main(vs=False):
    category = "vs" if vs else "benches"
    directory = ROOT / "benches/vs" if vs else ROOT / "benches"
    sources = {p.stem: p for p in sorted(directory.glob("*.cpp"))}
    aliases = {n.removesuffix("_vs" if vs else "_bench"): n for n in sources}
    parser = argparse.ArgumentParser(description=("Run comparison benchmarks." if vs else __doc__))
    parser.add_argument("names", nargs="*", help="source stems or short names (default all)")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--dir", type=Path, default=BASE, help="reference checkout parent (default /code/Git)")
    parser.add_argument("--timeout", type=int, default=900, help="seconds per workload")
    parser.add_argument("--output", type=Path)
    build_mode = parser.add_mutually_exclusive_group()
    build_mode.add_argument("--no-build", action="store_true")
    build_mode.add_argument("--build-only", action="store_true")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--json", action="store_true", help="emit JSON Lines")
    mode.add_argument("--human", action="store_true", help="emit aligned tables (default)")
    argv = sys.argv[1:]
    split = argv.index("--") if "--" in argv else len(argv)
    args = parser.parse_intermixed_args(argv[:split])
    options = argv[split+1:]
    if args.list:
        print(*sources, sep="\n")
        return
    names = [aliases.get(n, n) for n in args.names] or list(sources)
    if unknown := set(names) - sources.keys():
        parser.error(f"unknown benchmarks {sorted(unknown)}")
    if options and (len(names) != 1 or args.build_only):
        parser.error("workload arguments require one benchmark to run")
    if {"--json", "--human", "--legacy", "--csv"} & set(options):
        parser.error("put --json or --human before --")
    if args.timeout <= 0:
        parser.error("timeout must be positive")
    if args.output and not args.build_only:
        args.output.parent.mkdir(exist_ok=True, parents=True)
    failed = []
    with (args.output.open("w") if args.output and not args.build_only else nullcontext(sys.stdout)) as stream:
        for name in names:
            binary = ROOT / "bin" / category / name
            try:
                if not args.no_build:
                    build(sources[name], binary, args.dir.resolve())
                if args.build_only:
                    continue
                measure(binary, options, args, stream)
            except (OSError, ValueError, RuntimeError, sp.SubprocessError) as error:
                failed.append(name)
                print(f"{name} failed: {error}", file=sys.stderr)
    if failed:
        sys.exit("Failed benchmarks: " + ", ".join(failed))


if __name__ == "__main__":
    main()
