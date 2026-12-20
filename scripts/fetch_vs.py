#!/usr/bin/env python3
"""Fetch pinned comparison sources, leaving existing checkouts untouched."""
import argparse
from pathlib import Path
import subprocess as sp
import tempfile

BASE = Path("/code/Git")
SOURCES = {
    "simdjson": ("https://github.com/simdjson/simdjson", "ebe5e1bf3c06f3ab3fdf352d70f541fb820aa7a0"),
    "yyjson": ("https://github.com/ibireme/yyjson", "9365ddc7061033df656578bf86040048b5b5531a"),
    "glaze": ("https://github.com/stephenberry/glaze", "94d3ed55493e2328fd0a08a526b38e07adae3fed"),
}


def fetch(base, name):
    url, revision = SOURCES[name]
    path = base / name
    if not path.exists():
        base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            repo = Path(tmp) / name
            sp.run(["git", "init", "-q", repo], check=True)
            for args in (["remote", "add", "origin", url], ["fetch", "--depth=1", "origin", revision],
                         ["checkout", "--detach", revision]):
                sp.run(["git", "-C", repo, *args], check=True)
            repo.rename(path)
    if not (path / ".git").exists():
        raise ValueError(f"{path} exists and is not a git checkout")
    head = sp.check_output(["git", "-C", path, "rev-parse", "HEAD"], text=True).strip()
    print(path, head + ("" if head == revision else f" (expected {revision}, left unchanged)"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path, default=BASE, help="checkout parent (default /code/Git)")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("names", nargs="*")
    args = parser.parse_args()
    if args.list:
        print(*SOURCES, sep="\n")
        return
    if unknown := set(args.names) - SOURCES.keys():
        parser.error(f"unknown dependencies {sorted(unknown)}")
    for name in args.names or SOURCES:
        try:
            fetch(args.dir, name)
        except (ValueError, OSError, sp.CalledProcessError) as error:
            parser.exit(1, f"{name}: {error}\n")


if __name__ == "__main__":
    main()
