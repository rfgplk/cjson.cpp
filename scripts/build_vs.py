#!/usr/bin/env python3
"""build the selected comparison with one optimization profile for all objects."""
import argparse
import hashlib
import json
from functools import cache
from pathlib import Path
import subprocess as sp
import sys
import tempfile

from fetch_vs import BASE, SOURCES, revision

ROOT = Path(__file__).resolve().parents[1]
FLAGS = ["-O3", "-march=native", "-fno-lto", "-fno-stack-protector", "-fno-omit-frame-pointer",
         "-funroll-loops", "-DNDEBUG"]
CORE = ("yyjson", "simdjson")
DOM = (*CORE, "rapidjson", "nlohmann", "boostjson", "glaze")
TARGETS = {
    "yy_xvalidate": ("yyjson",), "parse_vs": CORE, "ondemand_vs": CORE, "write_vs": CORE, "lazy_vs": (*CORE, "glaze"),
    "corpus_vs": DOM, "huge_vs": DOM, "records_vs": tuple(SOURCES),
}
HEADERS = {
    "yyjson": "src/yyjson.h", "simdjson": "include/simdjson.h", "rapidjson": "include/rapidjson/document.h",
    "nlohmann": "include/nlohmann/json.hpp", "glaze": "include/glaze/glaze.hpp", "boostjson": "include/boost/json.hpp",
    "jsoncpp": "include/json/json.h", "cJSON": "cJSON.h", "parson": "parson.h",
}
UNITS = {
    "yyjson": ("src/yyjson.c",),
    "simdjson": ("src/simdjson.cpp",),
    "boostjson": ("src/src.cpp",),
    "jsoncpp": tuple(f"src/lib_json/json_{part}.cpp" for part in ("reader", "value", "writer")),
    "parson": ("parson.c",),
    "cJSON": ("cJSON.c",),
}


@cache
def toolchain():
    # native code depends on the cpu selected by the compiler
    target = sp.check_output(["g++", "-march=native", "-Q", "--help=target"])
    return {"target": hashlib.sha256(target).hexdigest(),
            "compilers": {cc: sp.check_output([cc, "-dumpfullversion"], text=True).strip() for cc in ("gcc", "g++")}}


def prepare_library(base, name):
    repo = base / name
    head = revision(repo)
    if not (repo / HEADERS[name]).is_file():
        raise ValueError(f"missing header {repo / HEADERS[name]}")
    units = [repo / file for file in UNITS.get(name, ())]
    if name != "yyjson":
        units.append(ROOT / f"research/comparison/{name}_shim.cpp")
    includes = [repo / "include", repo / "src"] if name not in ("parson", "cJSON") else [repo]
    # include local edits in the cache key without touching the checkout
    digest = hashlib.sha256()
    for path in sorted({p for d in includes for p in d.rglob("*")
                        if p.suffix in (".h", ".hpp", ".ipp", ".inl", ".inc", ".tcc", ".cpp", ".c")} | set(units)):
        digest.update(str(path).encode())
        digest.update(path.read_bytes())
    stamp = {"source": str(repo), "commit": head, "inputs": digest.hexdigest(), "flags": FLAGS,
             **toolchain()}
    cache = base / "cjson-vs-build" / name
    cache.mkdir(parents=True, exist_ok=True)
    archive = cache / f"lib{name}.a"
    receipt = cache / "build.json"
    manifest = json.dumps(stamp, indent=2) + "\n"
    if archive.is_file() and receipt.is_file() and receipt.read_text() == manifest:
        return archive
    print(f"Building {name} at {head[:12]}", file=sys.stderr, flush=True)
    with tempfile.TemporaryDirectory(dir=cache) as tmp:
        objects = []
        for source in units:
            compiler = ["gcc", "-std=c17"] if source.suffix == ".c" else ["g++", "-std=c++23"]
            obj = Path(tmp) / (source.stem + ".o")
            sp.run([*compiler, *FLAGS, *(f"-I{p}" for p in includes), "-c", source, "-o", obj], check=True)
            objects.append(obj)
        result = Path(tmp) / archive.name
        sp.run(["ar", "rcs", result, *objects], check=True)
        result.replace(archive)
        receipt.write_text(manifest)
    return archive


def build(source, base, root=ROOT):
    names = TARGETS[source.stem]
    missing = [n for n in names if not (base / n / ".git").exists()]
    if missing:
        raise ValueError(f"run scripts/fetch_vs.py --dir {base} {' '.join(missing)}")
    archives = [prepare_library(base, name) for name in names]
    target = root / "bin/vs" / source.stem
    target.parent.mkdir(exist_ok=True, parents=True)
    sp.run(["g++", "-std=c++26", *FLAGS, "-fext-numeric-literals", "-I../micron/tests", "-I../micron", "-I../micron/src",
            f"-I{base}/yyjson/src", source, *archives, "-lm", "-lpthread", "-o", target], cwd=root, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, default=ROOT / "benches/vs/parse_vs.cpp", nargs="?")
    parser.add_argument("base", type=Path, default=BASE, nargs="?")
    args = parser.parse_args()
    if args.source.stem not in TARGETS:
        parser.error(f"unknown comparison {args.source}")
    try:
        build(args.source.resolve(), args.base.resolve())
    except (OSError, ValueError, sp.SubprocessError) as error:
        parser.exit(1, f"{error}\n")
