# cjson — working rules

cjson is **constexpr-json**: header-only, micron-only C++26 JSON (parse / validate /
iterate / minify / write / build) with a native comptime mode. Perf bar: ≥ yyjson and
≥ simdjson, flag-matched, on this box. See docs/ARCHITECTURE.md for the engine.

## Hard rules

1. **micron only.** No STL, no libc on any codec path (`research/comparison/` and `*_vs.cpp`
   benches are exempt). If a needed primitive is generic, ask first why it isn't micron's.
2. **The constexpr contract** (docs/ARCHITECTURE.md) is load-bearing: every codec-path
   function `constexpr`; machine paths behind `if !consteval` with twins producing
   identical results; no `goto` anywhere constexpr-reachable; comptime allocation is
   transient `new[]`. `tests/rigor/comptime.cpp` enforces it — keep it enforcing.
3. **SIMD** only via `micron::simd::{sse,avx2,neon,...}` alias wrappers (raw intrinsics
   allowed where an alias is missing), gated on `__micron_*` macros — never `__AVX2__`.
   **An amd64 kernel obliges the arm64 AND arm32 bodies** — all three files or the
   change is not done. No runtime dispatch.
4. **The scalar twin is the oracle.** SIMD kernels are pinned to it by identity tests
   (index arrays, error codes, doc bytes). Break the twin, break everything.

## Traps (rediscovering these wastes a day)

- `micron::option`: `has_value()` is true for BOTH alternatives — success is
  `is_first()`, value via `cast<T>()`.
- `micron::memcpy` counts ELEMENTS (constexpr); `bytecpy` counts BYTES (not constexpr);
  `memset/byteset` are NOT constexpr.
- `hstring` overloads unary `&` — use `micron::addressof`. `vector::max_size()` IS the
  capacity. `micron::pair` fields are `.a`/`.b`. `slice::end()` points at the LAST
  element. `*512` memory variants SIGILL without AVX-512.
- duck: `--def NAME` never `-D`; the FIRST `-i` replaces the default `./src`; header-only
  edits need `-f` (mtime cache); duck's `-w` ADDS warnings; keep LTO on for hosted
  builds; bench builds use `--perf --fp --no-ssp --no-lto`.
- Test binaries: **`return 1` is the pass sentinel** (exit 6 = require-fail, 0 = fail).
- Borrowing is per-API, not per-scratch: `iterate` (view) and `parse_reuse` /
  `parse_insitu_reuse` (doc) BORROW — valid until the next parse on that scratch, a
  failed one included, or until `sc.release()`. Plain `parse` / `parse_insitu` still
  return an OWNING doc that may outlive the scratch. One scratch per thread/shard,
  never shared. A warm scratch retains idx, pool and the value capacity estimated
  by `__parse::value_slots`. A fresh scratch holds about 152 MiB after the 26 MB
  large-file corpus until `release()`.
- cjson `__store16` writes 2 bytes (bit-named, unlike czlib's byte-named 16-byte
  `__store16`); 16-byte block ops here are `__copy16`/`__move16`.
- **micron's Ryū is WRONG for some doubles** (verified: `double_to_string` of bits
  0x2db34076d9def5a7-region prints a shortest form that decodes to a different double;
  python + strtod + cjson all agree against it). NEVER use it as a round-trip oracle;
  bit-exact number oracles live in research/comparison/yy_xvalidate.cpp (strtod) and in compiler
  literals (tests/rigor/number.cpp).
- Corpus reality: `benches/corpora/sample.json` is BROKEN json (pre-existing working-tree damage;
  kept as a reject-case) and `benches/corpora/flowers.json` is NDJSON (parses only with
  `stop_when_done`). Valid corpus: 64kb/128KB/256KB/512KB/1MB/5MB/twitter/large-file.
- This box ships uutils coreutils: `cp -u` SILENTLY SKIPS copies GNU cp would make —
  scripts must use explicit `[ -nt ]` tests.
- `research/comparison/yy_xvalidate.cpp` MUST be built FP-safe (`--perf`, never duck's default
  -Ofast): its strtod-overflow oracle detects inf via compares that
  -ffinite-math-only folds away, yielding phantom "unexpected reject" failures.
- EL pow5 table rounding: negative powers q in [-27,-1] MUST be ceil (exact-division
  ties like 5200499112550317.5 land one epsilon below the tie against a truncated
  reciprocal); q <= -28 is floor (5^28 > 2^64 makes those ties unreachable). Pinned in
  tables.hpp; do not "simplify" to uniform truncation.

## Directory map

`src/cjson/` flat one-concern headers (umbrella `cjson.hpp`, `ct.hpp` last) ·
`tests/` snowball TUs (one binary each) · `examples/` narrated per-layer programs ·
`research/comparison/` yyjson differential + one `*_shim.cpp` per competitor ·
`benches/` bbench TUs + `micro/` stage probes + `results/` snapshots · `benches/support/` sample generator ·
`benches/corpora/` corpus (628B → 208MB) + gitignored `web/` (scripts/fetch_corpus.sh) ·
`scripts/` format.sh · ctbuild · vsbuild · fetch_corpus · ab · snapshot ·
install_local.py · gen.py.

## Commands

```
duck batch duckfiles/build.duck            # freestanding gate + tools
duck batch duckfiles/tests.duck            # all snowball suites
duck test tests/ -i ../micron/tests -i ../micron -i ../micron/src    # same, direct
duck debug tests/fuzz/fuzz_parse.cpp --asan --ubsan -i ../micron/tests -i ../micron -i ../micron/src
scripts/ctbuild.sh                  # comptime stress (raised constexpr limits)
scripts/vsbuild.sh benches/vs/parse_vs.cpp   # head-to-head builds (see scripts/fetch_vs.py)
scripts/format.sh                # before finishing any change
```

## Perf discipline

Interleaved A/B against a HEAD binary, instruction counts (cyc/op × IPC), medians of 7.
Single-run cycle numbers are noise on this desktop. Rejected optimizations go to
docs/ARCHITECTURE.md "Negative results" WITH their numbers.

## Repository rules

Follow `/code/rules/` for repository layout, Git policy and Micron usage. Create directories only when they have content.

## Commit messages

Only create or amend commits whose entire message follows the commit grammar in
`/code/rules/git-rules.bnf`. Check every line before committing.

Use one entry per line, with a single space after the prefix and lowercase
text. Separate entries with a single newline. Omit blank lines, unprefixed
subjects, prose bodies and trailers.

| Prefix | Change |
| --- | --- |
| `+` | Addition |
| `-` | Removal |
| `*` | Modification |
| `!` | Fix |
| `~` | Refactor |
| `^` | Performance |
| `?` | Test |
| `=` | Style |
| `@` | Build |
| `$` | CI/CD |
| `%` | Repository metadata |
| `&` | Raw Git text, the only entry that permits mixed case |
