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
bounded digit reader. The JSON reader keeps its own cached powers,
overflow rules and exact midpoint comparison.

[Paired measurements](../benches/results/float_ab.bbench) compare
`784bc61` with `8f5029e` using the same updated workloads. The
[JSON file](../benches/results/float_ab.json) includes the revisions,
counter medians and comparison library versions. The full float record
contains 5,120 numbers. Each mixed kernel row covers 1,024 numbers.
The rows below use the median of seven alternating pairs on logical
CPU 2 of a shared i7-5960X. The README charts use separate snapshots
on CPU 0.

| Workload | Cycles before | Cycles after | Change | Instruction change |
| --- | ---: | ---: | ---: | ---: |
| Float records, owning parse | 995,850 | 832,118 | −16.4% | −12.7% |
| Float records, reuse | 1,013,137 | 827,345 | −18.3% | −12.7% |
| Canada, reuse | 17,739,078 | 16,000,222 | −9.8% | −13.9% |
| countries.geo, reuse | 2,854,003 | 2,528,178 | −11.4% | −13.7% |
| Mixed fractions | 194,094 | 153,308 | −21.0% | −13.0% |
| Mixed exponents | 227,036 | 168,685 | −25.7% | −17.1% |
| Mixed integers | 86,370 | 89,276 | +3.4% | +0.3% |

The [build benchmark](../benches/results/build_bench.bbench) restores
the text and constructs a DOM from precomputed indexes. This cost fell
14.1% on Canada and 15.5% on countries.geo. The single-digit control
used the same instruction count and 1.3% more cycles. The
[number benchmark](../benches/results/number_bench.bbench) also shows
where the new reader still costs more. A single fractional digit used
2.3% more instructions and the leading-zero example used 4.3% more.

Separate `perf stat` runs include the entire reuse process. Instructions
fell 13.8% on Canada and 13.7% on countries.geo. Branch misses fell 13.7%
and 37.5% respectively. Whole-process cycles rose 11.0% on Canada and fell
13.4% on countries.geo. The Canada process result and the timed parse
loop differ in direction. Shared CPU load makes the cycle deltas less
stable than retired instruction counts.

The original reader probed for eight digits before handling a short
fraction one digit at a time. The current reader consumes up to three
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

## Verification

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
