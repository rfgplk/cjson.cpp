
# cjson · RFC 8259 compliance ledger

## RFC Departures; RFC-permitted, documented choices

RFC 8259 §9: *"A JSON parser MAY accept non-JSON forms or extensions."*

### F2 — `iterate` does not run the grammar FSM · **opt-in**

`iterate` runs stage 1 only. UTF-8 validity, string termination and the
control-character rule are all enforced; **the grammar is not**. So by default `iterate`
returns a live `view` for `[1,,2]`, `{,}`, `[1 2]`, `{"a" 1}`, `[1,2`.

Everything in `oneshot.hpp` that routes through `iterate` inherits this: `get`, `get_or`,
`exists`, `kind_at`, `count_at`, `each`, `get_str_raw`. The strict members of that header
are `valid()` (→ `validate`), `compact()` (→ `minify`), `pretty()` / `reformat()`
(→ `parse`).

```cpp
cjson::opts{ .check_grammar = true }
```

runs `validate_indexes` after the index build and lands on the identical error code
`validate` would return. **Off by default**

### F3 — `validate` and `parse` disagree on number range · **documented**

§6: *"This specification allows implementations to set limits on the range and precision
of numbers accepted."*

| input | `validate` / `minify` / `numbers_as_raw` | `parse` |
|---|---|---|
| `1e309`, `-1e309`, `1e400`, `1e999999` | `ok` | `bad_number` |
| `1e308`, `1.7976931348623157e308` | `ok` | `ok` |
| `1e-400` (underflow) | `ok` | `ok`, value `0.0` |
| `1234…` (> u64) | `ok` | `ok`, rounded to double |

`validate_number` is a pure grammar walk; `read_number` additionally refuses anything
that would round to infinity. Each side conforms on its own.

> **`is_valid()` is a grammar check, not a promise that `parse()` will succeed.**

### Other documented choices

| Behaviour | RFC basis | cjson |
|---|---|---|
| Byte order mark | §8.1 — ignoring it is a **MAY** | **Rejected** (`bad_syntax`). No BOM handling exists anywhere in the tree. A BOM *inside* a string is ordinary content. |
| Duplicate names | §4 — names **SHOULD** be unique; behaviour left open | All kept; first match wins on lookup; `size()` counts them all |
| Nesting depth | §9 — implementations may cap | `CJSON_DEPTH_LIMIT`, default **1024**, reported as `depth_exceeded`. Empty-container fast paths short-circuit before the counter, so `{}`/`[]` innermost survives one level deeper — deliberate, simdjson semantics |
| Integer overflow past u64/i64 | §6 — range limits permitted | Silently becomes a correctly-rounded `double`; never an error |
| Underflow | §6 | Silently `±0.0`; never an error |
| Input size | §9 — size limits permitted | ≥ 4 GiB − 2 → `error::oom` |
| String length / element count | §9 | No limit short of the input cap |
| Non-finite doubles on output | §10 — output **MUST** conform | Emitted as `null`, never `Infinity`/`NaN` text. `null` is conforming; the alternatives are not |
| `\u0000` in strings | §7 — legal | Decodes to a real NUL. `strv.len` carries it; any `c_str()`-shaped reader truncates |
| Error offsets | — | Not available. `struct fault` in `error.hpp` is dead code |

### Opt-in extensions (all default `false`)

| Option | Effect | Conformance |
|---|---|---|
| `check_grammar` | `iterate` also runs the grammar FSM | **Narrows** acceptance to strict |
| `stop_when_done` | accept trailing bytes after one root (NDJSON) | Widens — §9 extension |
| `skip_utf8` | skip UTF-8 validation entirely | Widens — **non-conforming if set**; grammar and control-character rules still apply |
| `numbers_as_raw` | store number tokens unconverted | Widens: no conversion, so no range limit |
| `relaxed` | *reserved, never read* | No effect. Comments and trailing commas are **not** implemented |
| `with_write_bound` | O(1) writer bounds | No grammar effect |

---

## 3. What conforms without qualification

Verified exhaustively, not spot-checked:

- **§2 `ws` is exactly `{0x20, 0x09, 0x0A, 0x0D}`** on all four kernels. `0x0B`, `0x0C`,
  `0x1A`, U+00A0, U+2028, U+2029, U+3000 all reject. (`0x0C`/`0x1A` classify as op false
  positives by design; stage 2 re-reads and rejects them.)
- **§3 literal names are lowercase-only**; no other literal name is accepted.
- **§6 the number ABNF exactly** — leading zeros, `+1`, `.5`, `1.`, `1e`, `1e+`, hex,
  `Infinity`, `NaN` all reject. Accepted values decode **bit-exactly** against compiler
  literals (never against micron's Ryū, which CLAUDE.md records as a wrong oracle).
- **§7 the escape set is exactly the eight forms plus `\uXXXX`.** All 32 control
  characters `U+0000`–`U+001F` reject raw — individually swept, in values *and* in
  names, and behind a backslash. `U+007F` DEL is accepted raw, as `unescaped =
  %x5D-10FFFF` requires.
- **§7/§8.2 surrogates are strictly paired or rejected** — never replaced with U+FFFD.
  Lone high, lone low, reversed, split, and non-adjacent halves all reject.
- **§8.1 UTF-8 is validated over the whole input** — overlongs, surrogates encoded in
  UTF-8, > U+10FFFF, truncations, stray continuations, 5/6-byte forms all reject. Every
  case is re-run at **140 offsets** so it lands before, across and after the 64-byte block
  seam where the fused AVX2 checker's `prev1/2/3` offset loads live.
- **§8.3 string comparison** — `"a\\b"` and `"a\b"` expose the same name, which is
  the spec's own worked example of what goes wrong otherwise.
- **§10 everything cjson emits re-parses** through the strict reader: `write`,
  `write_str`, `write_into` at every indent, `minify`, `compact`, `pretty`, `reformat`,
  `builder`, and the subtree writers. Control characters, quotes and backslashes are
  always escaped on output.
- **The comptime/runtime twin agrees on every case**, error codes included
  (`rfc_comptime.cpp`). Under constant evaluation the SIMD paths are unreachable, so the
  scalar twins run — the oracle, per CLAUDE.md rule 4.

### Known caller-trusted hole

`builder::raw(strv)` is documented as "preserialized, trusted verbatim" and is **not**
re-validated. Garbage in produces a document that fails re-parse. §10 is the library's
promise; `raw()` hands it to the caller. Pinned as a tested property in
`rfc_generator.cpp` rather than left silent.

---

## 4. The files

| TU | Covers |
|---|---|
| `rfc_grammar.cpp` | §2 grammar and the `ws` set · §3 values · §4 objects · §5 arrays · F1 · F2 |
| `rfc_numbers.cpp` | §6 the number ABNF · bit-exact decoding · F3 |
| `rfc_strings.cpp` | §7 strings and escapes · §8.2 surrogates · §8.3 comparison |
| `rfc_utf8.cpp` | §8.1 encoding · the block-seam sweep · `skip_utf8` |
| `rfc_limits.cpp` | §9 depth, size and string limits · `stop_when_done` · `numbers_as_raw` |
| `rfc_generator.cpp` | §10 — everything emitted must re-parse |
| `rfc_comptime.cpp` | the whole table under constant evaluation; the scalar-twin oracle |
| `rfc_suite_external.cpp` | nst/JSONTestSuite `y_`/`n_`/`i_`; skips cleanly when absent |
| `rfc_cases.hpp` | the case record and the six-entry-point agreement runner |

`discretionary` in `rfc_cases.hpp` marks a case the RFC leaves open. Those cases are
still asserted — pinning them is the point — but the flag is what this document is
written against, and `rfc_grammar.cpp` asserts the count so a new one cannot be added
without updating this file.

Run them:

```sh
duck batch tests/rigor/rfc/rfc.duck          # five configurations per TU
duck test tests/rigor/rfc/ -i ../micron/tests -i ../micron -i ../micron/src
scripts/fetch_corpus.sh --suite           # optional, enables rfc_suite_external
```
