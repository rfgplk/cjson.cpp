#!/usr/bin/env python3
"""fetch complete comparison trees and prepare their benchmark libraries."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
import subprocess as sp
import sys
import tempfile

BASE = Path("/code/Git")
SOURCES = {
    "simdjson": ("simdjson/simdjson", "ebe5e1bf3c06f3ab3fdf352d70f541fb820aa7a0"),
    "yyjson": ("ibireme/yyjson", "9365ddc7061033df656578bf86040048b5b5531a"),
    "glaze": ("stephenberry/glaze", "94d3ed55493e2328fd0a08a526b38e07adae3fed"),
    "nlohmann": ("nlohmann/json", "55f93686c01528224f448c19128836e7df245f72"),
    "rapidjson": ("Tencent/rapidjson", "297637bc0a0f00dc504dbc1a47ebdaa577f8ae19"),
    "boostjson": ("boostorg/json", "64db9b700d5030f39c4f0cc466c14745c48b990c"),
    "jsoncpp": ("open-source-parsers/jsoncpp", "89e2973c754a9c02a49974d839779b151e95afd6"),
    "parson": ("kgabis/parson", "ec53fb6528b45811df9db0db22cab96a94a96a11"),
    "cJSON": ("DaveGamble/cJSON", "c859b25da02955fef659d658b8f324b5cde87be3"),
}


def git(path, *args):
    return sp.check_output(["git", "-C", path, *args], text=True, timeout=600).strip()


def revision(path):
    if not (path / ".git").exists() or Path(git(path, "rev-parse", "--show-toplevel")) != path.resolve():
        raise ValueError(f"{path} is not a checkout")
    return git(path, "rev-parse", "HEAD")


def fetch(base, name):
    origin, pin = SOURCES[name]
    path = base / name
    if not path.exists():
        base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            repo = Path(tmp) / name
            git(tmp, "init", "-q", repo)
            git(repo, "remote", "add", "origin", f"https://github.com/{origin}.git")
            git(repo, "fetch", "-q", "--depth=1", "origin", pin)
            git(repo, "checkout", "-q", "--detach", pin)
            repo.rename(path)
    head = revision(path)
    print(path, head + ("" if head == pin else f" (expected {pin}, left unchanged)"), file=sys.stderr, flush=True)


def provision(base, names, jobs, prepare=True):

    def install(name):
        fetch(base, name)
        if prepare:
            from build_vs import prepare_library
            prepare_library(base, name)

    failed = []
    with ThreadPoolExecutor(jobs) as pool:
        tasks = {pool.submit(install, name): name for name in dict.fromkeys(names)}
        for task in as_completed(tasks):
            try:
                task.result()
            except (OSError, ValueError, sp.SubprocessError) as error:
                failed.append(tasks[task])
                print(f"{tasks[task]}: {error}", file=sys.stderr)
    if failed:
        sys.exit("Failed dependencies: " + ", ".join(sorted(failed)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path, default=BASE, help="checkout parent (default /code/Git)")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--sources-only", action="store_true")
    parser.add_argument("names", nargs="*")
    args = parser.parse_args()
    if args.list:
        print(*SOURCES, sep="\n")
        return
    if unknown := set(args.names) - SOURCES.keys():
        parser.error(f"unknown dependencies {sorted(unknown)}")
    if args.jobs < 1:
        parser.error("jobs must be positive")
    provision(args.dir.resolve(), args.names or SOURCES, args.jobs, not args.sources_only)


if __name__ == "__main__":
    main()
