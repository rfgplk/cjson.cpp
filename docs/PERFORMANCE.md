# Parser performance

## Choosing a parse path

| Workload | Entry point | Storage and contract |
| --- | --- | --- |
| Keep the document after the next parse | `parse(in, {}, sc)` | An owning document. The scratch retains structural indexes. |
| Process each document immediately | `parse_reuse(in, {}, sc)` | Reuses the index, text and value buffers. Use one scratch per worker. |
| Decode a writable buffer in place | `parse_insitu_reuse` | Requires writable padding. Keep the input alive and exclusively writable while parsing. |
| Preserve decimal text | `parse_reuse(in, { .numbers_as_raw = true }, sc)` | Checks JSON number syntax and stores offsets and lengths. Conversion and representability checks are deferred. |
| Check syntax | `validate(in, {}, sc)` | Needs an index buffer only. |
| Read selected fields | `iterate(in, sc)` | Builds the index and defers traversal. Use full validation if every value must be checked. |

A borrowed document or view expires on the next parse on its scratch, including a
failed parse, or on `sc.release()`. An owning document can outlive the scratch.
The optimizations below are automatic. They introduce no public options, symbols,
layout changes or new lifetime rules.

* A single unsigned digit followed by a legal number terminator goes straight to
  the unsigned integer slot. Signs, fractions, exponents, leading zero checks and
  an unpadded scalar at end of input use the general conversion path.
* Raw number and source range handling reuse the scanned token length. The
  parser no longer walks the same token again to find its end.
* An escaped string keeps its prefix in place. Short overlapping copies load
  both ends first. The ordinary unescaped case still uses adjacent quote indexes.
* An object iteration consumes a key and colon before the common value path.
  The parser remembers the current container kind and restores the parent on close.
  This removes a dispatch per member and avoids reloading the parent tag at every comma.
  GCC unrolling added a trip count check per value under the benchmark flags.
  It is disabled locally in the builder and the validator's closing loop.
* A closed container provides a delimiter for its first child. Other children
  have separators, and object keys have two quotes. With `n` structural indexes
  and depth limit `d`, a safe value count for `n > d > 0` is
  `d + (n - d) / 2 + 2`. This includes truncated input with up to `d` unmatched
  openings. Small inputs and unbounded depth keep the original `n + 2` bound.
  The owning path keeps that bound when shrinking would put the allocation in the
  same fibmalloc mapping bin as the pool or index buffer. Fixed buffers still use
  the caller's capacity.

The [memory table](../benches/results/memory_bench.bbench) reports scratch
capacity in bytes, excluding the input and any owning document. A fresh scratch
kept 29,593,978 bytes after the 5 MB fixture and 159,484,024 bytes after
large-file. Capacity depends on the sequence of inputs. Release a worker's
scratch after an unusually large document if that capacity is no longer useful.

## Decimal conversion

The number reader handles the JSON grammar and chooses signed integer,
unsigned integer or binary64 storage. Both DOM and on-demand conversion
use it. Raw numbers only need the token length. Micron supplies the
bounded eight-digit reader and SIMD aliases. The JSON reader keeps its own cached powers,
overflow rules and exact midpoint comparison.

### Bounded SIMD decimal reader

On the i7-5960X, the main cost for ordinary decimals was finding and
combining two runs of digits. The old reader separately scanned the
integer and fractional parts, tracked discarded digits even for short
tokens and returned through a large function. The power table also
required selection between separately generated chunks. GCC had already
strength-reduced the division by 43 in that selection.

The runtime reader uses a 16-byte SSSE3 or NEON block when at least
22 bytes remain. This bound covers an optional sign, 19 digits, a point
and the following byte. A mask finds the point and the end, one shuffle
removes the point and right-aligns the digits, and adjacent reductions
form the significand. A long fractional tail continues from the block
with room for any leading zeros. Short spans, constant evaluation and
other targets use the scalar reader with Micron's bounded
`read_decimal_digits8` from its recent decimal prefix changes
(`1cd5ec05`). Micron's full 16-byte decimal reader expects
digits and at most one point throughout its window. JSON needs the
prefix ending at the first delimiter inside that window. Micron's
updated float scanner already handles three leading digits and two
bounded eight-byte blocks. It also handles leading fractional zeros.
Calling that scanner after detecting a decimal point in cjson would
repeat work. The JSON kernel instead keeps the significand and decimal
position from the same load.

Scales with two exact binary64 operands use Clinger's conversion. The
Eisel–Lemire path indexes one contiguous table generated from the same
rounded powers. The common bounded case can skip overflow and subnormal
handling. A discarded nonzero tail still requires agreement between
both rounded endpoints or an exact midpoint comparison. Only initialized
bigint limbs participate in that comparison.

The default DOM builder writes numeric array prefixes directly. Each
consecutive digit-comma pair advances both the byte and index cursors by
two, so it avoids another index lookup per digit. A mixed
array resumes ordinary traversal at the next child with the correct count.
Raw numbers, source ranges, fixed buffers and write bounds retain the
general traversal.

#### Measurements against `b8b428f`

GCC 16.2.1, Micron `90b6be69`, Haswell-E, C++26, native ISA,
`--perf --fp --no-ssp --no-lto`. Each figure is the median of seven
alternating runs. The shared machine showed substantial cycle variation.
Retired instructions were more stable. Treat close cycle results as ties.

The DOM timings use CPU 6. The cjson columns use `parse_reuse` with
a warm scratch, yyjson builds and frees an owning document and simdjson
uses a warm DOM parser with padded input. The comparison drivers and
competitor libraries have matching native optimization flags and
`NDEBUG`. The timings include indexing and conversion. The owning
`parse` results are included separately in the local measurements.

| Full document | Before cycles | New cycles | Cycle change | Instruction change | yyjson cycles | simdjson cycles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| numbers | 1,547,771 | 892,797 | −42.3% | −59.8% | 1,051,703 | 959,715 |
| Canada | 26,846,629 | 15,708,399 | −41.5% | −47.9% | 16,651,542 | 15,583,368 |
| countries.geo | 3,681,505 | 2,637,807 | −28.3% | −45.0% | 2,383,564 | 2,446,745 |
| mesh | 8,922,950 | 5,939,856 | −33.4% | −51.8% | 6,201,038 | 5,612,179 |
| marine_ik | 31,986,581 | 23,346,655 | −27.0% | −43.2% | 23,497,515 | 20,898,237 |
| Float records | 469,650 | 356,615 | −24.1% | −44.3% | 320,674 | 339,669 |
| Twitter | 1,874,199 | 1,979,761 | +5.6% | −0.6% | 2,465,315 | 1,671,211 |
| 1 MB | 2,356,652 | 2,616,186 | +11.0% | −2.4% | 3,818,135 | 2,507,290 |

cjson had the lowest median on numbers and was within 1% of simdjson
on Canada. yyjson led on countries.geo and the generated float records.
simdjson led on mesh and marine_ik. Twitter and 1 MB took more cycles
despite retiring fewer instructions. Even the unchanged simdjson build
varied 6.4% and 10.6% between the same two sets of runs on those inputs.

The 1,024-value loops in [`number_bench`](../benches/results/number_bench.bbench)
retired 57.3% fewer instructions for mixed fractions, 46.1% fewer for
mixed exponents and 50.6% fewer for mixed integers. With precomputed
indexes, [`build/copy+dom`](../benches/results/build_bench.bbench) on
float records fell from 1,391,803 to 706,958 instructions and took 29.0% fewer
cycles. The digit control used 45.1% fewer instructions and 12.8% fewer
cycles. Individual short tokens pay for the length check and scalar call.
The one-digit microbenchmark rose from 73 to 89 instructions. The
isolated `3.14159` row used 12.3% fewer instructions. Its cycle count
rose 6.7% in one run of seven pairs and 0.2% on repetition.

A separate fixed-count `perf stat` test included reading the input and
initial scratch allocation. Across 60 parses of countries.geo per
process, branch misses fell from 9,672 to 3,524 per parse and split loads
rose from 2,023 to 4,955. Split stores were stable at about 3,141.
Canada used 26.71 million instructions per parse, down from 51.02 million
across 12 parses per process.

The separate token and DOM experiments used pinned revisions of
[yyjson](https://github.com/ibireme/yyjson/tree/2c91a2b5061a0572d5fe8c36e7072aa401e0c9da),
[simdjson](https://github.com/simdjson/simdjson/tree/347314131f600c1022e259cf00922c9ea45fc39e),
[fast_float](https://github.com/fastfloat/fast_float/tree/4cac4cd08c48fc7aa985136383734cbdbd3e3c11)
and [Glaze](https://github.com/stephenberry/glaze/tree/ee58258b2dc940ee073d4661b0991181d6340589).
cjson stores JSON reals as binary64, so the comparisons measure that
conversion.

#### Token conversion and execution resources

A separate `perf stat` probe on CPU 0 ran at least two million conversions
per process. The five document rows use the 289,793 original JSON float
spellings, joined with commas. All readers had the same start offsets.
Every iteration checked the end pointer and expected binary64 bits.
Counts include the checking loop, checksum and amortized process setup.
Micron used its decimal prefix reader, fast_float used JSON mode, yyjson
used `yyjson_read_number` and Glaze used its `from_chars` adapter.
The entry points differ in grammar checks and result types. cjson used
fewer cycles than the baseline in all 63 paired token observations.
The five real-corpus median speedups ranged from 1.76× to 2.73×.

| Input | b8b428f cycles | New cycles | fast_float | yyjson | Micron | Glaze | Instructions before → after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| numbers | 168.4 | 61.7 | 92.9 | 92.3 | 136.6 | 116.9 | 272.8 → 98.4 |
| Canada | 181.1 | 86.1 | 130.5 | 165.0 | 161.2 | 145.5 | 309.6 → 142.1 |
| countries.geo | 92.1 | 52.3 | 74.5 | 83.7 | 103.8 | 107.9 | 221.5 → 100.2 |
| marine_ik | 163.4 | 64.0 | 95.3 | 94.6 | 105.5 | 105.8 | 239.0 → 98.6 |
| mesh | 156.4 | 61.9 | 107.4 | 113.5 | 137.2 | 124.5 | 260.6 → 98.5 |
| Float records | 84.0 | 67.9 | 78.8 | 70.4 | 111.6 | 68.1 | 216.7 → 116.8 |
| Mixed fractions | 158.6 | 79.2 | 195.1 | 153.4 | 158.9 | 208.5 | 248.3 → 112.2 |
| Signed exponents | 169.7 | 90.7 | 170.0 | 152.0 | 152.2 | 154.3 | 265.7 → 150.2 |
| Long significands | 336.1 | 236.6 | 939.1 | 296.1 | 414.4 | 590.6 | 492.5 → 411.1 |

The following Haswell counters are median dispatched µops per cycle.
Each group had its own cycle counter. Separate runs avoided multiplexing.

| Input | P0 | P1 | P2 | P3 | P4 | P5 | P6 | P7 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| numbers | .223 | .269 | .141 | .142 | .034 | .280 | .273 | .024 |
| Canada | .314 | .352 | .134 | .135 | .025 | .357 | .351 | .017 |
| Mixed fractions | .241 | .288 | .132 | .133 | .028 | .308 | .234 | .020 |

None of the ports sustained one µop per cycle. The low store pressure
is expected. On numbers, loads fell from 37.7 to 17.4 per token,
stores from 16.6 to 2.1 and branch misses from 0.305 to 0.021. Mixed
fractions fell from 2.41 to 0.98 branch misses per token. LLVM MCA's
Haswell model of the checked short-fraction loop estimated 27.3 cycles
of reciprocal throughput for 99 instructions. The sign lookup, load,
digit mask, shuffle, multiply-adds and scaling form a chain of register
dependencies. Port 5 showed the most resource contention in the model.
The estimate excludes real branch misses, cache effects and SMT sharing.
Canada cycle samples clustered at the multiply-add, pack and transfer
from XMM to an integer register. Sampling skid limits attribution to any
one instruction.

GCC 16 and Clang 23 disassembly of the number probe showed no integer
division, bulk bigint initialization or `vzeroupper` in the reader or
its conversion helpers. The observed `xchg ax,ax` is alignment padding.
The old GCC DOM build called a 6,442-byte reader with a 32-byte stack
realignment and three `vzeroupper` sites. Its cold midpoint routine
cleared two entire 520-byte bigints. The new reader inlines the common
conversion and initializes only the limbs it uses.

The Clinger path intentionally retains `vdivsd` for negative scales.
The divider counter was 1.00 µops per token on numbers and 0.09 on
Canada. The input may start anywhere. GCC folds the unaligned 16-byte
load into `vpaddb` and the shuffle control into `vpshufb`. The control
window stays in one cache line. Split loads rose from 0.216 to 0.232 per
token on numbers. Split stores rounded to zero. Stack spills remain,
and the inlined default builder grew from 1,594 to 5,694 bytes. Other
DOM paths still use unaligned-capable stores. The GCC builder reserves
184 bytes below its saved registers, up from 88. This cost occurs once
per build. The removed reader frame was allocated per number.

#### Checks and reproduction

The native suite passed all 48 binaries. The number tests cover scalar
and SIMD equivalence, all starting offsets modulo 64, arbitrary byte
mutations, exact ties, exponent cutoffs and array transitions. They also
passed with SIMD disabled, on 32-bit x86 and under QEMU on ARM32 and
ARM64. The performance measurements are specific to x86-64.

An independent million-token test agreed with `strtod` on 972,962 finite
results and rejected 27,038 overflows. A million mutations and truncations
matched the scalar reader. All 667 powers matched the previous table.
An ASan and UBSan run comparing 100,000 generated array prefixes to the
general builder also matched on values, errors and consumed lengths.

To repeat the in-tree comparisons with the same compiler and Micron tree,
use the existing workloads with the updated headers.

```sh
python3 scripts/ab.py number_bench 7 --ref b8b428f --cpu 6
python3 scripts/ab.py build_bench 7 --ref b8b428f --cpu 6 -- floats
python3 scripts/ab.py build_bench 7 --ref b8b428f --cpu 6 -- digits
```

The local, gitignored `research/floatstudy/` directory holds the external
checkouts, checked token and DOM drivers, raw counter runs, disassembly
and reproduction commands.

#### Earlier scalar reader measurements

[Paired measurements](../benches/results/float_ab.bbench) compare
`784bc61` with `8f5029e` using the same updated workloads. The
[JSON file](../benches/results/float_ab.json) includes the revisions,
counter medians and comparison library versions. The full float record
contains 5,120 numbers. Each mixed kernel row covers 1,024 numbers.
The rows below use the median of seven alternating pairs on logical
CPU 2 of a shared i7-5960X. The README charts use
[separate snapshots](../README.md#measurement-method).

| Workload | Cycles before | Cycles after | Change | Instruction change |
| --- | ---: | ---: | ---: | ---: |
| Float records, owning parse | 995,850 | 832,118 | −16.4% | −12.7% |
| Float records, reuse | 1,013,137 | 827,345 | −18.3% | −12.7% |
| Canada, reuse | 17,739,078 | 16,000,222 | −9.8% | −13.9% |
| countries.geo, reuse | 2,854,003 | 2,528,178 | −11.4% | −13.7% |
| Mixed fractions | 194,094 | 153,308 | −21.0% | −13.0% |
| Mixed exponents | 227,036 | 168,685 | −25.7% | −17.1% |
| Mixed integers | 86,370 | 89,276 | +3.4% | +0.3% |

The [build benchmark](../benches/results/float_ab.bbench) restores
the text and constructs a DOM from precomputed indexes. This cost fell
14.1% on Canada and 15.5% on countries.geo. The single-digit control
used the same instruction count and 1.3% more cycles. The
[number benchmark](../benches/results/float_ab.bbench) also shows
where the new reader still costs more. A single fractional digit used
2.3% more instructions and the leading-zero example used 4.3% more.

Separate `perf stat` runs include the entire reuse process. Instructions
fell 13.8% on Canada and 13.7% on countries.geo. Branch misses fell 13.7%
and 37.5% respectively. Whole-process cycles rose 11.0% on Canada and fell
13.4% on countries.geo. The Canada process result and the timed parse
loop differ in direction. Shared CPU load makes the cycle deltas less
stable than retired instruction counts.

The early reader probed for eight digits before handling a short
fraction one digit at a time. The scalar reader in that revision consumes up to three
integer digits first, handles a two-digit fraction directly, then uses
bounded blocks for longer spans. It keeps nineteen significant digits,
skips leading fractional zeros and remembers whether discarded digits
were nonzero. For a nonzero discarded tail the reader rounds both
endpoints of the interval. If the lower endpoint is finite and the
endpoints disagree, a bigint comparison resolves the tie. The cached
negative powers retain the rounding needed for division ties.

GCC 16.2.1 lowers the byte mask to a trailing zero count and the exact
scale to a signed conversion and one multiplication or division. Clang
23.1.8 emits alignment-one loads and an ordinary `fdiv double` even with
the fast math profile. A trial helper with nine arguments passed three
on the stack and repeated scanning for tails. Its float build took 10.4%
more cycles over three pairs. A second trial that probed short integers
twice added 16.7% to mixed integer instructions. Both were dropped.

Chef built the native benchmarks using `duckfiles/benches.duck`. For the
comparison drivers it also defined `NDEBUG` and linked the archived
libraries listed in the snapshot metadata. The Chef GCC profile adds
scheduling and global common subexpression elimination flags to the
drivers. For paired runs, build the same workload files against each
version of `src` and save both executables. The optional Canada and
countries.geo inputs come from `scripts/fetch_corpus.sh`.

```sh
chef batch parallel --wait duckfiles/benches.duck
python3 scripts/ab.py number_bench 7 --cpu 2 --baseline /tmp/before/number_bench --current bin/benches/number_bench --json
python3 scripts/ab.py build_bench 7 --cpu 2 --baseline /tmp/before/build_bench --current bin/benches/build_bench --json -- canada
python3 scripts/ab.py records_vs 7 --cpu 2 --baseline /tmp/before/records_vs --current bin/vs/records_vs --json -- floats
python3 scripts/uarch.py reuse countries.geo --core --rounds 7 --cpu 2 --baseline /tmp/before/uarch_probe --json
```

All 48 native suites passed, along with the freestanding gate, compile-time
stress test and a 300,000-input comparison with `strtod`. The number,
writer and byte fuzz tests passed under Clang ASan and UBSan. Number
and writer suites also passed on i386, ARMv7 and AArch64. The packed
tests cover unpadded input, sixteen alignments, delimiter handling,
halfway cases, underflow, overflow and signed zero.

## Earlier parser measurements

The comparison uses the headers from `100c585` and `4fd3e88` with the same
driver in each pair. The host was an Intel Core i7-5960X, Linux 7.3.11,
GCC 16.2.1, CPU 2. Each row is the median of seven interleaved pairs with
alternating order. The machine was shared. Instruction counts were more
stable than cycles, throughput or cache events. These measurements use the
native probe for stage comparisons and separate flag-matched binaries for
the library comparisons.

| Native workload | Instructions before | Instructions after | Cycles before | Cycles after | Missed branches before → after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Warm parse, 64kb | 284,698 | 268,304 | 161,698 | 155,933 | 0.427% → 0.378% |
| Warm parse, Twitter | 3,413,692 | 3,236,351 | 1,582,577 | 1,348,533 | 2.813% → 2.260% |
| Warm parse, 1 MB | 4,729,731 | 4,452,887 | 1,764,358 | 1,717,842 | 1.670% → 1.858% |
| Warm parse, 5 MB | 23,648,669 | 22,264,431 | 10,634,053 | 9,182,024 | 1.696% → 1.848% |
| Index, Twitter | 1,609,450 | 1,566,955 | 636,886 | 621,151 | 4.217% → 3.745% |
| Validate indexes, Twitter | 1,118,112 | 1,027,638 | 581,723 | 395,408 | 2.662% → 0.922% |
| Copy and build, Twitter | 1,734,554 | 1,620,863 | 764,300 | 703,335 | 1.292% → 0.789% |

Full DOM parse, median cycles per document. The digits fixture contains
30,000 unsigned single-digit integers and takes 60,001 bytes. Twitter contains
631,659 bytes. Input padding and fixture generation are outside the timed loop.

| Implementation | Digits | Twitter |
| --- | ---: | ---: |
| cjson, previous owning | 2,515,208 | 2,208,094 |
| cjson, owning | 888,032 | 1,947,359 |
| cjson, borrowed | 894,265 | 1,963,336 |
| yyjson | 992,810 | 2,564,409 |
| simdjson DOM, warm | 1,358,946 | 1,657,311 |

The owning row in `records_vs` allocates its index per parse. In `parse_vs` it
retains the index in a scratch. Both free the document inside the measurement.
The digit path reduced owning parse instructions by 63.9% and beat both
competitors in cycles on that input. On Twitter, simdjson DOM still won.
The independent root-touch measurement performs less work and is excluded.

## CPU counters

The [A/B table](../benches/results/parser_ab.bbench) contains the operation
medians. The [JSON data](../benches/results/parser_ab.json) also includes
process counter medians. Each Twitter or 5 MB probe executes 4 warmups and 7 samples of 32
operations. Process totals include startup, input reading and warmup. The
bbench rows above time only the operation. Event groups run separately.

* **Branches.** On Twitter the initial stage probes recorded 82.2 million
  branches in copy and build versus 15.8 million in indexing. On the full
  warm parse the branch count fell from 96.6 to 89.2 million, with 2.47 to
  1.83 million misses. On 1 MB and 5 MB there were about 8.4% fewer branches.
  Absolute misses increased 2.1% on 1 MB and fell 0.6% on 5 MB. A higher
  miss rate on those files partly reflects the smaller denominator.
* **Front end.** On Twitter, undelivered slots fell from 410 to 385 million.
  Normalized by four slots per cycle, the estimate was nearly flat at 27.9%
  and 28.3%. Decoder delivery increased from 330 to 339 million micro-ops
  while decoded-stream-buffer delivery fell from 495 to 437 million.
  Instruction-fetch stalls fell from 3.49 to 3.04 million cycles.
  The machine uses SMT and the sibling was available to other jobs.
  Decoder throughput still varied considerably between runs.
* **Retirement and memory.** Retired slots per cycle rose from 2.05 to 2.11
  in the same event group. Resource stalls fell from 23.25 to 22.82 million.
  L1 data misses stayed near 10.37 million. Cycles stalled with L1 and L2
  requests pending rose 7.4% and 2.9% respectively. Cache stalls remain a
  constraint. In a separate seven-pair run, the process cycle delta on
  Twitter was +3.4% versus −7.0% in this run. Both showed about 5.2% fewer
  instructions and 26% fewer missed branches.
* **Faults.** The 5 MB owning probe went from 158,512 to 3,927 page faults
  per process with zero major faults in both builds. Its cycle median fell
  22.8%. Warm reuse was already near 3,927 faults including startup. Per-thread
  measurements after warmup showed zero median faults per parse on this file.

## Reproducing the runs

```sh
python3 scripts/fetch_vs.py --dir /code/Git --jobs 2
scripts/fetch_corpus.sh --suite
python3 scripts/run_benches.py --suite micro --quick
python3 scripts/run_benches.py build --json -- spans
python3 scripts/run_benches.py memory --json -- large
python3 scripts/run_vs.py --fetch records --json -- digits
python3 scripts/run_vs.py records --json -- twitter
python3 scripts/run_vs.py corpus -- parse only=twitter,canada,numbers
python3 scripts/ab.py uarch_probe 7 --ref 100c585 --cpu 2 -- reuse twitter
python3 scripts/ab.py build_bench 7 --ref 100c585 --cpu 2 -- digits
python3 scripts/ab.py records_vs 7 --ref 100c585 --cpu 2 -- digits
python3 scripts/ab.py parse_vs 7 --ref 100c585 --cpu 2 -- twitter
```

All nine comparison libraries use complete source trees at the revisions in
`scripts/fetch_vs.py`. Existing checkouts are preserved and their actual
commits are reported. Pass `--dir PATH` to both scripts to select a different
parent. `--sources-only` skips assembly. Archives and build receipts live
under `PATH/cjson-vs-build/<name>/`. The comparison targets and shims use
`-O3 -march=native -fno-lto -fno-stack-protector -fno-omit-frame-pointer
-funroll-loops -DNDEBUG`. The native suite uses the recipes in
`duckfiles/benches.duck`. Native and comparison counts can differ due to
compiler flags and driver code.

The shared shapes are `tiny`, `objects`, `digits`, `dense`, `floats`, `escapes`,
`spans`, `utf8` and `sparse`. The scan, build and records targets also accept
a single tracked corpus name. The scan benchmark separates indexing, fused
copy and trusted input with UTF-8 checking disabled. The build benchmark
uses precomputed indexes and restores the text before constructing each DOM.
A copy-only row gives the cost of restoring the text. The comparison uses
schema-less DOM parsers, including Glaze's generic tree. Parson reads a
NUL-terminated string. Each input has padding excluded from the byte count.

The `records_vs` comparison exercises yyjson, simdjson, Glaze, RapidJSON,
Boost.JSON, nlohmann/json, JsonCpp, Parson and cJSON alongside the two
cjson modes. With a corpus file, incompatible parsers are reported on stderr
before timing. Twitter has a repeated `count` key, which strict JsonCpp and
Parson reject. Those two rows are omitted. Use `records -- 64kb` or any
generated shape to compare all nine. A failure during measurement causes
a nonzero exit.

```sh
python3 scripts/run_benches.py uarch_probe --build-only
scripts/uarch.sh reuse twitter --rounds 7 --cpu 2 --json
scripts/uarch.sh owning 5MB --rounds 7 --cpu 2 --core
CPU=2 scripts/perfscan.sh bin/benches/uarch_probe reuse twitter
CPU=2 scripts/snapshot.sh uarch_probe memory_bench
```

Save the built probe before changing headers and pass its path as
`--baseline PATH` to `uarch.sh` for paired runs. Select `s1`, `poolcopy`,
`build`, `validate`, `owning`, `scratch` or `reuse` to isolate parsing work.
The runner checks event availability, skips unsupported optional groups and
rejects multiplexed samples. This CPU supports the Intel-specific groups
and lacks the generic stalled-cycle pair. The snapshot files are independent
single runs with bbench counters and software-event metadata.

## Earlier verification

The full test run passed all 48 binaries. Both validation and DOM parsing
accepted all 95 required positives and rejected all 188 required negatives
from JSONTestSuite. The 35 implementation-defined cases are counted separately.
The compile-time stress test, freestanding gate, yyjson and strtod differential
checks, and the parser fuzz test under AddressSanitizer and UndefinedBehaviorSanitizer
also passed. A separate scratch run used `CJSON_DEPTH_LIMIT=0`.

An x86-64 consumer built with the original headers linked to a provider built
with the updated headers. It checked size and alignment of ten public types
and exercised validation, owning, borrowed, in-place and fixed-buffer parsing
across the translation unit boundary. Other architectures were not tested.

## Negative results

- **Handling one digit-comma pair at a time.** On the 30,000-digit
  construction control this saved 15.7% of the instructions but raised
  cycles by 26.0% and 27.7% in two seven-pair measurements. A tight
  run of consecutive pairs avoids re-entering the general numeric loop.
- **Using a separate conversion function for short scalar fractions.**
  The `3.14159` probe grew from 217 to 244 instructions over three pairs.
  Inlining the conversion and exploiting the span bound cut it to 190.
- **Marking the Clang bigint shift cold.** The function retained YMM
  instructions and used 2,855 instructions per halfway case against
  2,851 before. Limiting only the copy and fill loops left a vectorized
  carry loop. Limiting all three loops removed AVX cleanup. The final
  Clang boundary probe cost 1.0% more cycles in seven pairs.
- **Rescanning after a decimal block.** Falling back to the beginning
  for every exponent or tail raised instructions per token from 268 to
  353 for signed exponents and from 495 to 598 for long decimals in
  three-run probes. Continuing from the block avoids this cost.
- **Moving the numeric array loop out of line.** The extra calls raised
  retired instructions from 26.85 M to 28.77 M on Canada and from 4.27 M
  to 4.71 M on countries.geo in screening runs. The inline loop keeps
  the parser state live across adjacent values.
- **Materializing the sign with a byte comparison.** GCC reused the low
  byte of the preceding result register in a checked token loop. Across
  seven runs the comparison cost 88.7 cycles per token on numbers, a
  change of integer width cost 86.8, and a lead classification table
  took 65.7. A sign-only table took 65.1 cycles but left the builder
  with 1.45 M instructions on numbers. Classifying non-numeric leads
  too reduced that to 1.39 M.
- **Disabling unrolling throughout exact rounding.** The compact helper
  used 42,060 instructions per subnormal and binade boundary case,
  against 37,487 with ordinary unrolling. Restricting vectorization
  alone and skipping the known zero limbs took 38,195 instructions
  and removed the remaining AVX cleanup in the GCC number routines.
- **Tight value allocation for every owning parse.** In a 228-parse probe the
  5 MB input fell from 158,461 to 3,869 process faults. Twitter rose from 750 to
  24,980 and large-file rose from 21,400 to 1,132,557. The smaller slab competed
  for a cached fibmalloc mapping. Keeping the old upper bound on a bin collision
  brought the latter two counts back to 691 and 21,376 in the follow-up probes.
- **A second plain-key shortcut.** Checking the next indexes for a plain key
  and colon reduced instructions on 1 MB from 4,452,889 to 4,386,022. Branch
  misses rose from 1.83% to 1.94% and median cycles rose from 2,546,235 to
  2,606,726 across seven pairs. The shared string reader remains the fast path.
- **The single-digit shortcut in the grammar scanner.** Seven paired runs
  saved 23.1% of indexed validation instructions on the digit array but cost
  0.7% on Twitter, 2.3% on 1 MB and 5.1% on the floats fixture. Raw float
  construction also cost 4.6% more instructions. Only converted DOM numbers
  take the shortcut.
