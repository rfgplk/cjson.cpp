#!/usr/bin/env python3
"""render the readme figures and summary from paired benchmark snapshots."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import re
from tempfile import TemporaryDirectory

from _chart_table import table
from _chartlib import GRID, INK, SUFFIX, SURFACE, colour_for, cpu_model, parse, plt, revision_label, subtitle_for
from matplotlib.patches import Rectangle
from matplotlib.ticker import FixedLocator, FuncFormatter

ROOT = Path(__file__).resolve().parents[1]
WIDTH = 1000
RECORD_COLORS = {"jsoncpp": "#269bb5", "parson": "#bb8060", "cJSON": "#8496ad"}
LABELS = {
    "cjson": "cjson", "cjson-dom": "cjson reuse", "cjson-reuse": "cjson reuse",
    "simdjson-dom(warm)": "simdjson DOM", "simdjson-dom": "simdjson DOM",
    "glz::generic": "Glaze generic", "glaze": "Glaze generic", "boost.json": "Boost.JSON",
    "rapidjson": "RapidJSON", "nlohmann(alloc)": "nlohmann/json", "nlohmann": "nlohmann/json",
    "parson": "Parson", "jsoncpp": "JsonCpp", "glaze-lazy": "Glaze get_view_json",
}
HEADLINES = {"github_events": "GitHub events", "1MB": "1 MB fixture", "large-file": "Large file"}
CORPUS = {
    "parse/index": "DOM parsing - index and tape",
    "parse/tree": "DOM parsing - owning trees",
    "extract-dom/index": "Parse and look up a field - index and tape",
    "extract-dom/tree": "Parse and look up a field - owning trees",
    "serialize/index": "Serialization - index and tape",
    "serialize/tree": "Serialization - owning trees",
}
LAZY = {
    "cjson-ondemand": ("cjson pointer", "cjson", "o"),
    "cjson-cursor": ("cjson cursor", "cjson-reuse", "s"),
    "simdjson-ondemand": ("simdjson On-Demand", "simdjson", "D"),
    "yyjson": ("yyjson", "yyjson", "^"),
    "glaze-lazyjson": ("Glaze lazy_json", "boost.json", "v"),
    "glaze-getview": ("Glaze get_view_json", "rapidjson", "P"),
}
LABELS.update({impl: data[0] for impl, data in LAZY.items()})
SHAPES = ["tiny", "objects", "digits", "dense", "floats", "escapes", "spans", "utf8", "sparse"]


def read_table(directory, name):
    path = directory / (name + ".bbench")
    meta = json.loads(path.with_suffix(".json").read_text())
    text = path.read_text()
    rows = parse(text)
    if meta["benchmark"] != name or not rows or len(rows) != len(re.findall(r"^ *\d+ +", text, re.M)):
        raise ValueError(f"{path} has missing or unrecognized rows")
    keys = Counter((r["corpus"], r["op"], r["impl"]) for r in rows)
    if max(keys.values()) != 1:
        raise ValueError(f"{path} has duplicate measurements")
    for r in rows:
        if not all(math.isfinite(r[k]) for k in ("cyc", "ins", "gbps")) or min(r["cyc"], r["ins"]) <= 0 or r["gbps"] < 0:
            raise ValueError(f"{path} has missing counters or invalid measurements")
    # Older snapshots predate the optional source identifiers.
    return rows, {"working_tree_sha256": None, "micron": None, **meta}


def size_label(n):
    if n < 1000:
        return f"{n} B"
    return f"{n / 1e6:.2f} MB" if n >= 1e6 else f"{n / 1e3:.1f} kB"


def compact(n):
    for scale, suffix in [(1e9, "G"), (1e6, "M"), (1e3, "k")]:
        if n >= scale:
            v = n / scale
            return f"{v:.{2 if v < 10 else 1 if v < 100 else 0}f}{suffix}"
    return f"{n:.0f}"


class Chart:
    def __init__(self, mode, height, title, caption, host):
        self.mode = mode
        self.height = height
        self.ink, self.muted = INK[mode]
        self.fig = plt.figure(figsize=(WIDTH / 72, height / 72), dpi=144, facecolor=SURFACE[mode])
        self.ax = self.fig.add_axes([0, 0, 1, 1], xlim=(0, WIDTH), ylim=(height, 0))
        self.ax.set_axis_off()
        self.text(24, 31, title, 23, bold=True)
        self.text(24, 60, caption, 15, color=self.muted)
        self.text(WIDTH - 24, 59, host, 13, color=self.muted, align="right")
        self.rule(82)

    def text(self, x, y, label, size=15, color=None, align="left", bold=False):
        self.ax.text(x, y, label, color=color or self.ink, fontsize=size,
                     ha=align, va="center", weight="bold" if bold else "normal")

    def box(self, x, y, w, h, color, alpha=1):
        self.ax.add_patch(Rectangle((x, y), w, h, facecolor=color, alpha=alpha, linewidth=0))

    def rule(self, y):
        self.box(24, y, WIDTH - 48, 1, GRID[self.mode])

    def bar(self, x, y, width, value, limit, color, height=10):
        self.box(x, y - height / 2, width, height, GRID[self.mode], .42)
        self.box(x, y - height / 2, width * value / limit, height, color)

    def save(self, dest, stem):
        self.fig.savefig(dest / f"{stem}{SUFFIX[self.mode]}.png", dpi=144, metadata={"Software": "cjson"})
        plt.close(self.fig)


def parser_columns(fig, parsers, values, x, baseline, pitch, height, limit, metric="gbps"):
    best = (max if metric == "gbps" else min)(values.values())
    for i, impl in enumerate(parsers):
        cx = x + (i + .5) * pitch
        value = values[impl]
        h = height * value / limit if limit else 0
        color = RECORD_COLORS.get(impl) or colour_for(impl, fig.mode, parsers)
        fig.box(cx - pitch * .44, baseline - h, pitch * .88, h, color)
        if value == best:
            shade = "#aceebb" if fig.mode == "light" else "#125239"
            fig.box(cx - pitch * .48, baseline + 5, pitch * .96, 24, shade)
        label = (f"{value:.2f}" if value else "<0.005") if metric == "gbps" else compact(value)
        fig.text(cx, baseline + 17, label, 15, align="center", bold=value == best)


def parser_legend(fig, parsers):
    for i, impl in enumerate(parsers):
        x = 68 + i * 230
        fig.box(x, 101, 22, 16, colour_for(impl, fig.mode, parsers))
        fig.text(x + 32, 109, LABELS[impl], 17, bold=True)


def headline(mode, dest, host, name, rows):
    entries = [r for r in rows if r["corpus"] == name and r["op"] == "parse/index"]
    parsers = [r["impl"] for r in entries]
    fig = Chart(mode, 364, HEADLINES[name] + " - DOM parsing",
                f"{entries[0]['size']:,} input bytes - user-space cycles and instructions", host)
    parser_legend(fig, parsers)
    for i, (metric, label) in enumerate([("gbps", "GB/s  ↑"), ("cyc", "Cycles  ↓"), ("ins", "Instructions  ↓")]):
        x = 44 + i * 320
        values = {r["impl"]: r[metric] for r in entries}
        fig.text(x + 136, 158, label, 17, bold=True, align="center")
        fig.box(x, 311, 272, 1, GRID[mode])
        parser_columns(fig, parsers, values, x, 311, 68, 128, max(values.values()), metric)
    fig.save(dest, f"headline-{name}-parse_index")


def dom_chart(mode, dest, host, op, rows):
    entries = [r for r in rows if r["op"] == op]
    data = columns(entries, "corpus", "gbps")
    sizes = {r["corpus"]: r["size"] for r in entries}
    names = sorted(data, key=sizes.get)
    parsers = list(data[names[0]])
    # keep the bar labels horizontal and distribute the inputs evenly
    strips = math.ceil(len(names) / 5)
    count, extra = divmod(len(names), strips)
    peak = max(r["gbps"] for r in entries) or 1
    scale = 10 ** math.floor(math.log10(peak / 3))
    tick = next(n * scale for n in (1, 2, 2.5, 5, 10) if 3 * n * scale >= peak)
    fig = Chart(mode, 140 + 195 * strips, CORPUS[op],
                "Input GB/s - higher is better - best rate highlighted", host)
    parser_legend(fig, parsers)
    offset = 0
    for i in range(strips):
        length = count + (i < extra)
        width = 930 / length
        top = 135 + i * 195
        baseline = top + 152
        for n in range(4):
            y = baseline - n * 32
            fig.box(50, y, 930, 1, GRID[mode], .65 if n else 1)
            fig.text(40, y, f"{n * tick:g}", 13, color=fig.muted, align="right")
        for j, name in enumerate(names[offset:offset + length]):
            cx = 50 + (j + .5) * width
            fig.text(cx, top + 14, name, 16, align="center", bold=True)
            fig.text(cx, top + 35, size_label(sizes[name]), 14, color=fig.muted, align="center")
            parser_columns(fig, parsers, data[name], cx - 84, baseline, 42, 96, 3 * tick)
        offset += length
    fig.save(dest, "op-" + op.replace("/", "_") + ".gbps")


def records_chart(mode, dest, host, rows):
    data = columns(rows, "corpus", "gbps")
    parsers = list(data[SHAPES[0]])
    sizes = {r["corpus"]: r["size"] for r in rows}
    fig = Chart(mode, 158 + 98 * len(SHAPES), "Generated documents - Full DOM parsing",
                "Input GB/s - higher is better - each row has its own scale", host)
    left = 108
    pitch = (990 - left) / len(parsers)
    split = {"cjson-reuse": "cjson\nreuse", "simdjson-dom": "simdjson\nDOM",
             "glaze": "Glaze\ngeneric", "nlohmann": "nlohmann/\njson"}
    fig.text(24, 114, "Input", 15, bold=True)
    for j, impl in enumerate(parsers):
        cx = left + pitch * (j + .5)
        if j % 2:
            fig.box(cx - pitch / 2, 84, pitch, fig.height - 96, GRID[mode], .16)
        fig.text(cx, 114, split.get(impl, LABELS.get(impl, impl)), 13.5, align="center")
    fig.rule(143)
    for i, name in enumerate(SHAPES):
        top = 147 + i * 98
        fig.text(24, top + 34, name, 16, bold=True)
        fig.text(24, top + 56, size_label(sizes[name]), 14, color=fig.muted)
        fig.box(left, top + 61, 990 - left, 1, GRID[mode])
        parser_columns(fig, parsers, data[name], left, top + 61, pitch, 54, max(data[name].values()))
    fig.save(dest, "records-parse.gbps")


def corpus_chart(mode, dest, host, op, rows):
    entries = [r for r in rows if r["op"] == op]
    series = list(dict.fromkeys(r["impl"] for r in entries))
    sizes = {r["corpus"]: r["size"] for r in entries}
    values = {(r["corpus"], r["impl"]): r["gbps"] for r in entries}
    limit = max(values.values())
    unit = "Minified output" if op.startswith("serialize/") else "Input"
    fig = Chart(mode, 141 + 30 * len(sizes), CORPUS[op],
                f"{unit} GB/s - higher is better - shared scale", host)
    fig.text(24, 108, "Document", bold=True)
    fig.text(264, 108, "Size", bold=True, align="right")
    step = 700 / len(series)
    for col, impl in enumerate(series):
        x = 286 + col * step
        fig.text(x, 108, LABELS.get(impl, impl), 15, bold=True)
    for i, name in enumerate(sorted(sizes, key=sizes.get)):
        y = 144 + 30 * i
        if not i % 2:
            fig.box(16, y - 15, WIDTH - 32, 30, GRID[mode], .18)
        fig.text(24, y, name, 14)
        fig.text(264, y, size_label(sizes[name]), 13, color=fig.muted, align="right")
        for col, impl in enumerate(series):
            x = 286 + col * step
            v = values.get((name, impl))
            if v is not None:
                fig.bar(x, y, step - 64, v, limit, colour_for(impl, mode, sorted(series)))
            fig.text(x + step - 12, y, "—" if v is None else f"{v:.2f}", 14, align="right")
    fig.save(dest, "op-" + op.replace("/", "_") + ".gbps")


def lazy_chart(mode, dest, host, rows):
    fig = Chart(mode, 548, "Twitter - Field extraction",
                "Cycles per document - logarithmic scale - lower is better", host)
    limits = [10 ** fn(math.log10(select(r["cyc"] for r in rows)))
              for fn, select in [(math.floor, min), (math.ceil, max)]]
    for i, (layout, title) in enumerate([("head", "Adjacent records"), ("spread", "Spread across the document")]):
        ax = fig.fig.add_axes([.075 + i * .49, .245, .394, .51], facecolor=SURFACE[mode])
        ax.set_title(title, fontsize=16, color=fig.ink, pad=13, weight="bold")
        ax.set_xlabel("Fields per document", fontsize=14, color=fig.muted, labelpad=8)
        ax.tick_params(colors=fig.muted, length=0, labelsize=13, pad=6)
        ax.spines[:].set_visible(False)
        ax.set_yscale("log")
        ax.minorticks_off()
        ax.set_ylim(limits)
        ax.grid(axis="y", color=GRID[mode])
        ax.yaxis.set_major_locator(FixedLocator([10**n for n in range(10) if limits[0] <= 10**n <= limits[1]]))
        ax.yaxis.set_major_formatter(FuncFormatter(lambda v, _: f"{v/1e6:g}M" if v >= 1e6 else f"{v/1e3:g}k"))
        ax.set_xticks(range(7), [str(2**n) for n in range(7)])
        for impl, (label, slot, marker) in LAZY.items():
            series = {r["op"]: r["cyc"] for r in rows if r["impl"] == impl}
            points = [series[f"n{2**n}-{layout}"] for n in range(7)]
            ax.plot(range(7), points, color=colour_for(slot, mode, []), marker=marker, label=label,
                    linewidth=2.2, markersize=6.5, linestyle="--" if impl in ("glaze-getview", "cjson-cursor") else "-")
    fig.fig.legend(*ax.get_legend_handles_labels(), loc="lower center", ncol=3, bbox_to_anchor=(.5, .012),
                   frameon=False, labelcolor=fig.ink, fontsize=14, columnspacing=3, handlelength=2.6)
    fig.save(dest, "lazy_vs-corpus-twitter.cyc")


def columns(rows, key, metric):
    data = {}
    for row in rows:
        data.setdefault(row[key], {})[row["impl"]] = row[metric]
    return data


def heatmaps(dest, corpus, lazy, records):
    for metric, suffix, units in [
        ("cyc", "-cycles", "Core cycles per document - lower is better"),
        ("ins", "-instructions", "Instructions per document - lower is better"),
        ("gbps", "", "Input GB/s - higher is better"),
    ]:
        data = columns(records, "corpus", metric)
        group = [(name, data[name]) for name in SHAPES]
        table(dest / f"records-parse{suffix}.svg", "Generated documents - Full DOM parsing",
              units, [("Input shape", group)], LABELS, throughput=metric == "gbps")

    cycles = "Core cycles per document - lower is better"
    queries = columns(lazy, "op", "cyc")
    groups = []
    for layout, title in [("head", "Adjacent records"), ("spread", "Spread across the document")]:
        group = [(str(n), queries[f"n{n}-{layout}"]) for n in (1, 2, 4, 8, 16, 32, 64)]
        groups.append((title + " - fields requested", group))
    table(dest / "lazy-twitter-cycles.svg", "Twitter - Field extraction", cycles, groups, LABELS)

    for op, title in {**CORPUS, "extract-lazy": "On-demand lookup - One field"}.items():
        entries = [r for r in corpus if r["op"] == op]
        sizes = {r["corpus"]: r["size"] for r in entries}
        data = columns(entries, "corpus", "cyc")
        names = sorted(data, key=sizes.get)
        if not names:
            raise ValueError(f"missing {op} results")
        step = math.ceil(len(names) / math.ceil(len(names) / 8))
        groups = []
        for i in range(0, len(names), step):
            batch = names[i:i + step]
            heading = f"Input size - {size_label(sizes[batch[0]])} to {size_label(sizes[batch[-1]])}"
            groups.append((heading, [(name, data[name]) for name in batch]))
        table(dest / (op.replace("/", "-") + "-cycles.svg"), title, cycles, groups, LABELS)


def update_summary(readme, meta, corpus, lazy, records):
    def replace(name, value):
        nonlocal readme
        start, end = f"<!-- bench:{name} -->", f"<!-- /bench:{name} -->"
        if readme.count(start) != 1 or readme.count(end) != 1:
            raise ValueError(f"expected one {name} block in README.md")
        old = readme.split(start)[1].split(end)[0]
        readme = readme.replace(start + old + end, f"{start}\n\n{value}\n\n{end}")

    replace("host", f"**{cpu_model(meta)}** - **GB/s and core cycles per document** - [Measurement method](#measurement-method)")
    replace("build", f"cjson `{revision_label(meta)}` - GCC {meta['compilers']['g++']} - "
            f"Linux {meta['kernel'].split('-')[0]} - logical CPU {meta['logical_cpu']}")
    rates = columns(records, "corpus", "gbps")
    digits, floats = rates["digits"], rates["floats"]
    replace("digits",
            f"On **digits**, `parse_reuse` processes **{digits['cjson-reuse']:.2f} GB/s**, "
            f"yyjson {digits['yyjson']:.2f} and simdjson DOM {digits['simdjson-dom']:.2f}. "
            f"On **floats**, simdjson DOM processes **{floats['simdjson-dom']:.2f} GB/s**, "
            f"yyjson {floats['yyjson']:.2f} and `parse_reuse` {floats['cjson-reuse']:.2f}.")
    cycles = columns(records, "corpus", "cyc")["digits"]
    replace("digit-cycles",
            f"Parsing **30,000 single-digit integers** takes **{cycles['cjson']:,.0f} core cycles** with `parse`, "
            f"{cycles['cjson-reuse']:,.0f} with `parse_reuse`, {cycles['yyjson']:,.0f} with yyjson "
            f"and {cycles['simdjson-dom']:,.0f} with simdjson DOM.")

    def corpus_rates(op):
        return columns([r for r in corpus if r["op"] == op], "corpus", "gbps")

    data = corpus_rates("parse/index")
    events, twitter = data["github_events"], data["twitter"]
    replace("index",
            f"On **github_events**, `parse_reuse` reaches **{events['cjson-reuse']:.2f} GB/s**, "
            f"simdjson DOM {events['simdjson-dom(warm)']:.2f} and yyjson {events['yyjson']:.2f}. "
            f"On **twitter**, simdjson DOM reaches **{twitter['simdjson-dom(warm)']:.2f} GB/s**, "
            f"`parse` {twitter['cjson']:.2f} and `parse_reuse` {twitter['cjson-reuse']:.2f}.")
    names = ["github_events", "twitter", "1MB", "canada", "large-file"]
    rows = ["| Input | cjson | cjson reuse | yyjson | simdjson DOM |", "| --- | ---: | ---: | ---: | ---: |"]
    for name in names:
        values = data[name]
        cells = [f"{values[impl]:.2f}" for impl in ("cjson", "cjson-reuse", "yyjson", "simdjson-dom(warm)")]
        rows.append(f"| `{name}` | " + " | ".join(cells) + " |")
    replace("corpus", "\n".join(rows))
    tree = corpus_rates("parse/tree")["twitter"]
    replace("tree",
            f"On **twitter**, RapidJSON parses **{tree['rapidjson']:.2f} GB/s**, "
            f"Glaze {tree['glz::generic']:.2f}, Boost.JSON {tree['boost.json']:.2f} and nlohmann/json {tree['nlohmann']:.2f}.")
    lookup = corpus_rates("extract-dom/index")["twitter"]
    replace("lookup",
            f"Parsing **twitter** and resolving `/statuses/0/user/screen_name` yields "
            f"**{lookup['cjson-dom']:.2f} GB/s** with `parse_reuse` and {lookup['yyjson']:.2f} GB/s with yyjson.")
    output = corpus_rates("serialize/index")["twitter"]
    replace("write",
            f"On **twitter**, `write_into` emits **{output['cjson-reuse']:.2f} GB/s**, "
            f"`write` {output['cjson']:.2f} and `yyjson_write` {output['yyjson']:.2f}.")

    data = columns(lazy, "op", "cyc")
    first, spread = data["n1-head"], data["n64-spread"]
    replace("lazy",
            f"Reading **the first status ID** takes **{first['glaze-lazyjson']:,.0f} core cycles** with Glaze `lazy_json` "
            f"and {first['cjson-ondemand']:,.0f} with a cjson pointer. "
            f"For **64 fields across 64 records**, cjson averages **{spread['cjson-cursor']:,.0f} core cycles** "
            f"with a forward cursor and {spread['cjson-ondemand']:,.0f} with independent pointers.")
    return readme


def render(dest, readme):
    results = ROOT / "benches/results"
    corpus, meta = read_table(results, "corpus_vs")
    lazy, lmeta = read_table(results, "lazy_vs")
    records, rmeta = read_table(results, "records_vs")
    for field in ("revision", "working_tree_sha256", "micron", "logical_cpu", "cpu", "kernel", "compilers", "flags"):
        if meta[field] != lmeta[field] or meta[field] != rmeta[field]:
            raise ValueError(f"mismatched {field} in the three snapshots")
    for run in (meta, lmeta):
        if not run["libraries"].items() <= rmeta["libraries"].items():
            raise ValueError("the library revisions do not match")
    for op in ("parse/index", "parse/tree"):
        data = columns([r for r in corpus if r["op"] == op], "corpus", "cyc")
        if len(data) != 22 or any(len(col) != 4 for col in data.values()):
            raise ValueError(f"incomplete {op} corpus, run scripts/fetch_corpus.sh before taking snapshots")
    if len(records) != len(SHAPES) * 11 or len(lazy) != 14 * len(LAZY):
        raise ValueError("expected all generated inputs and both field layouts")
    host = subtitle_for(results / "corpus_vs.bbench")
    updated = update_summary(readme, meta, corpus, lazy, records)
    heatmaps(dest, corpus, lazy, records)
    for mode in ("light", "github"):
        for name in HEADLINES:
            headline(mode, dest, host, name, corpus)
        records_chart(mode, dest, host, records)
        for op in CORPUS:
            if op.startswith("parse/"):
                dom_chart(mode, dest, host, op, corpus)
            else:
                corpus_chart(mode, dest, host, op, corpus)
        lazy_chart(mode, dest, host, lazy)
    return updated


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare regenerated files without writing to the repository")
    args = parser.parse_args()
    readme = ROOT / "README.md"
    charts = ROOT / "benches/charts"
    with TemporaryDirectory() as work:
        temp = Path(work)
        updated = render(temp, readme.read_text())
        files = {charts / p.name: p.read_bytes() for p in temp.iterdir()}
        linked = set(re.findall(r"benches/charts/([\w.-]+\.(?:svg|png))", updated))
        missing = linked ^ {path.name for path in files}
        if missing:
            raise ValueError(f"chart files and README links differ: {sorted(missing)}")
        print(f"Rendered {len(files)} charts and the README summary")
        files[readme] = updated.encode()
        changed = [p for p, contents in files.items() if not p.exists() or p.read_bytes() != contents]
        if args.check:
            if changed:
                parser.exit(1, "Stale files: " + ", ".join(p.name for p in changed) + "\n")
            return
        charts.mkdir(parents=True, exist_ok=True)
        for path in changed:
            path.write_bytes(files[path])


if __name__ == "__main__":
    main()
