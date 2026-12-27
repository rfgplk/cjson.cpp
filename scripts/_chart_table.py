"""render comparison tables with a separate reference value for each column."""
from html import escape

WIDTH = 1248
LEFT = 216
STEP = 40
LEGEND = (("best", "Best"), ("near", "≤1.25×"), ("mid", "≤1.5×"), ("slow", "≤2×"), ("last", ">2×"))
STYLE = """<style>
text {font-family:'IBM Plex Sans',-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif;font-variant-numeric:tabular-nums}
.canvas{fill:#0d1117}.layer{fill:#161b22}.header{fill:#21262d}.rule{fill:#30363d}
.text{fill:#f0f6fc}.muted{fill:#b1bac4}.accent{fill:#79c0ff}
.best{fill:#125239}.near{fill:#16372f}.mid{fill:#182d41}.slow{fill:#272e39}.last{fill:#462b1c}
@media (prefers-color-scheme:light) {
.canvas{fill:#ffffff}.layer{fill:#f6f8fa}.header{fill:#eaeef2}.rule{fill:#d0d7de}
.text{fill:#1f2328}.muted{fill:#59636e}.accent{fill:#0969da}
.best{fill:#aceebb}.near{fill:#dafbe1}.mid{fill:#ddf4ff}.slow{fill:#eaeef2}.last{fill:#fff1e5}
}
</style>"""


def band(ratio):
    if ratio == 1:
        return "best"
    if ratio <= 1.25:
        return "near"
    if ratio <= 1.5:
        return "mid"
    return "slow" if ratio <= 2 else "last"


def table(path, title, units, sections, labels, *, throughput=False):
    """each section contains a heading and a sequence of (column, parser values) pairs."""
    svg = []

    def box(x, y, w, h, style):
        svg.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" class="{style}"/>')

    def text(x, y, s, style="text", size=17, anchor="start", bold=False):
        svg.append(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" '
                   f'font-weight="{600 if bold else 400}" class="{style}">{escape(s)}</text>')

    box(0, 0, WIDTH, 88, "layer")
    text(16, 34, title, size=24)
    text(16, 64, units, "muted")
    reference = "Highest rate divided by each rate" if throughput else "Relative to the lowest value in each column"
    text(792, 27, reference, "muted", 16)
    for i, (style, label) in enumerate(LEGEND):
        x = 792 + i * 88
        box(x, 38, 88, 32, style)
        text(x + 44, 60, label, size=16, anchor="middle", bold=i == 0)

    y = 88
    for heading, columns in sections:
        parsers = list(dict.fromkeys(impl for _, values in columns for impl in values))
        height = STEP * (len(parsers) + 2)
        box(0, y, WIDTH, height, "layer")
        box(0, y, WIDTH, 1, "rule")
        text(16, y + 26, heading, "accent", bold=True)
        box(0, y + STEP, WIDTH, STEP, "header")
        text(16, y + STEP + 26, "Parser", bold=True)
        for i, impl in enumerate(parsers):
            top = y + (i + 2) * STEP
            local = impl.startswith("cjson")
            if local:
                box(0, top, 4, STEP, "accent")
            text(16, top + 26, labels.get(impl, impl), "accent" if local else "text", bold=local)

        bounds = [LEFT + round(i * (WIDTH - LEFT) / len(columns)) for i in range(len(columns) + 1)]
        for col, (name, values) in enumerate(columns):
            x, right = bounds[col:col + 2]
            text(right - 10, y + STEP + 26, name, size=14 if len(name) > 12 else 16, anchor="end", bold=True)
            best = (max if throughput else min)(values.values())
            for i, impl in enumerate(parsers):
                top = y + (i + 2) * STEP
                if impl not in values:
                    text(right - 10, top + 26, "—", "muted", anchor="end")
                    continue
                value = values[impl]
                # throughput below the table precision rounds to zero
                if throughput:
                    style = band(best / value) if value else "layer"
                else:
                    style = band(value / best)
                box(x, top, right - x, STEP, style)
                label = f"{value:.2f}" if throughput else f"{value:,.0f}"
                if throughput and not value:
                    label = "<0.005"
                text(right - 10, top + 26, label, size=15 if len(label) > 10 else 17,
                     anchor="end", bold=style == "best")
            box(x, y + STEP, 1, height - STEP, "rule")
        y += height

    head = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{y}" viewBox="0 0 {WIDTH} {y}" role="img">',
            f'<title>{escape(title)} - {escape(units)}</title>',
            '<desc>Bold cells mark the best recorded value in each column. Dashes indicate missing measurements.</desc>',
            STYLE]
    path.write_text("\n".join([*head, *svg, "</svg>", ""]))
