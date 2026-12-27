<img align="left" width="190" src="https://github.com/user-attachments/assets/8d0957bd-aad7-4aa5-bd9a-59ae9c742a9e" alt="cjson logo">

# cjson

**Header-only C++26 JSON for Micron.** Parse and edit a document, read selected
fields on demand, validate input, or build and serialize a response. Compile-time
parsing turns a JSON literal into a tree you can query in a `static_assert`.

[Quickstart](#quickstart) · [Benchmarks](#benchmarks) · [API](#api) · [Examples](#examples) · [Build](#building-and-integration)

<br clear="left">

## Quickstart

Include [`<cjson/cjson.hpp>`](src/cjson/cjson.hpp) and put Micron on the include
path. The codec uses Micron for memory, strings and containers. It has no STL or
libc dependency. The example uses Micron's console output.

```cpp
#include <cjson/cjson.hpp>
#include <micron/io/echo.hpp>

static constexpr cjson::ct::str config{ R"({"port":8080})" };
constexpr auto defaults = cjson::ct::parse<config>();
static_assert(defaults.root()["port"].i64_or(0) == 8080);

int main()
{
  constexpr char body[] = R"({"port":8080,"tls":false})";
  auto result = cjson::parse(body, sizeof(body) - 1);
  if ( result.is_second() ) {
    micron::io::echo(cjson::error_name(result.cast<cjson::error>()));
    return 1;
  }

  auto &doc = result.cast<cjson::doc>();
  doc["tls"] = true;
  if ( doc.mut_error() != cjson::error::ok ) return 2;
  micron::io::echo(cjson::write_str(doc));
}
```

Save the example as `main.cpp` and run it from the repository root with a
sibling `../micron` checkout. The output is `{"port":8080,"tls":true}`.

```sh
g++ -std=c++26 -O2 -march=native -fext-numeric-literals \
    -Isrc -I../micron -I../micron/src main.cpp -lpthread -o main
./main
```

Check `is_first()` for success or `is_second()` for an error before calling
`cast<T>()`. Micron's `has_value()` is true for either alternative.

### Choosing a parser

| Task | Entry point | Storage and lifetime |
| --- | --- | --- |
| Keep a document or edit it | `parse(in, {}, sc)` | The document owns its values and text. The optional scratch retains the structural index. |
| Process a stream of independent documents | `parse_reuse(in, {}, sc)` | The document borrows the value and text buffers from `sc`. |
| Read selected fields | `iterate(in, sc)` | A view borrows the input and the index in `sc`. |
| Decode strings in writable input | `parse_insitu` or `parse_insitu_reuse` | Keep the input alive with `cjson::padding` extra writable bytes. The reuse variant also borrows the values from `sc`. |
| Use caller-provided arrays | [`parse_into`](src/cjson/fixed.hpp) | Supply disjoint index, text and value buffers. The result borrows them. |
| Check syntax without building a document | `validate(in, {}, sc)` | Returns an `error` and uses only the index buffer. |

Use one `scratch` per worker. **Any subsequent parse on the same scratch invalidates
borrowed results**, including a failed parse. `sc.release()` also invalidates them
and frees retained storage. Owning documents may outlive their scratch.

`iterate` builds an index and checks UTF-8, string termination and control
characters. Pass `{ .check_grammar = true }` to check the full grammar before
accessing fields. The [compliance notes](docs/COMPLIANCE.md) cover one-shot
lookups, numeric range checks and duplicate keys.

## Benchmarks

<!-- bench:host -->

**Intel Core i7-5960X  ·  CPU 2  ·  a221151**  ·  GCC 16.2.1  ·  Linux 7.3.11

<!-- /bench:host -->

The single-threaded [harness](benches/_bench_common.hpp) runs four warmups and
reports the median of seven timed batches per cell. Every comparison uses
`-O3 -march=native -fno-lto`. Elapsed time determines GB/s. Hardware counters
measure core cycles and retired instructions in user space. This host was shared,
so small timing differences can change between runs.

**Bold green cells** mark the best saved value in each column. The shading
shows the ratio to that value. Lower cycles and instructions are better.
Throughput uses the inverse ratio so higher GB/s is better.

### Nine libraries and two cjson parse paths

The [generated inputs](benches/support/records.hpp) cover short objects,
floating-point conversion, escapes, UTF-8 and long strings. The snapshot runs
each input in a separate process and records its page faults. Within that
process, every parser builds a schema-less DOM from the same bytes. `cjson`
allocates a fresh index for each parse. `cjson reuse` borrows all three
buffers. The last row, `cJSON`, is the separate C library.

<!-- bench:digits -->

On 30,000 single-digit integers, cjson took **852,741** cycles per document
with an owning result and **896,722** with scratch reuse. yyjson took 1,072,074
and simdjson DOM took 1,378,755.

<!-- /bench:digits -->

[![Core cycles to parse each of nine generated documents](benches/charts/records-parse-cycles.svg)](benches/results/records_vs.bbench)

<details>
<summary>Throughput and retired instructions for the generated inputs</summary>

The saved tables round GB/s to two decimal places. A rate below 0.005 GB/s
has no ratio shading because the saved value rounds to zero.

[![Input GB/s for nine generated documents](benches/charts/records-parse.svg)](benches/results/records_vs.bbench)

[![Instructions per generated document](benches/charts/records-parse-instructions.svg)](benches/results/records_vs.bbench)

</details>

[Measurements](benches/results/records_vs.bbench) · [Build and counters](benches/results/records_vs.json) · [Driver](benches/vs/records_vs.cpp) · [Parser optimizations and A/B results](docs/PERFORMANCE.md)

### Parsing 22 documents

The corpus driver groups flat indexes and tapes separately from owning node
trees. Here `cjson` retains the index between parses and returns an owning
document. `cjson reuse` also retains text and values. The simdjson DOM parser
stays warm. yyjson allocates and frees its document on every iteration.

Selected inputs in **GB/s**, followed by the full corpus in order of byte size.

<!-- bench:corpus -->

| Input | cjson | cjson reuse | yyjson | simdjson DOM |
| --- | ---: | ---: | ---: | ---: |
| `github_events` | 2.09 | 2.10 | 1.42 | 2.00 |
| `twitter` | 2.08 | 1.43 | 0.93 | 2.19 |
| `1MB` | 1.56 | 1.57 | 0.67 | 2.52 |
| `canada` | 0.24 | 0.21 | 0.48 | 0.48 |
| `large-file` | 1.16 | 1.16 | 0.90 | 1.39 |

<!-- /bench:corpus -->

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/op-parse_index.gbps.github.png">
    <img alt="Input GB/s for cjson, cjson reuse, yyjson and simdjson DOM on 22 documents" src="benches/charts/op-parse_index.gbps.png" width="100%">
  </picture>
</a>

<details>
<summary>Core cycles per document and three individual comparisons</summary>

[![Core cycles for index and tape parsers](benches/charts/parse-index-cycles.svg)](benches/results/corpus_vs.bbench)

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/headline-github_events-parse_index.github.png">
    <img alt="GitHub events throughput, cycles and instructions" src="benches/charts/headline-github_events-parse_index.png" width="100%">
  </picture>
</a>

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/headline-1MB-parse_index.github.png">
    <img alt="1 MB fixture throughput, cycles and instructions" src="benches/charts/headline-1MB-parse_index.png" width="100%">
  </picture>
</a>

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/headline-large-file-parse_index.github.png">
    <img alt="Large file throughput, cycles and instructions" src="benches/charts/headline-large-file-parse_index.png" width="100%">
  </picture>
</a>

</details>

<details>
<summary>Owning trees with RapidJSON, Glaze generic, Boost.JSON and nlohmann/json</summary>

Glaze uses its schema-less `glz::generic` representation. This test includes
building and destroying the tree.

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/op-parse_tree.gbps.github.png">
    <img alt="Throughput for four owning tree parsers" src="benches/charts/op-parse_tree.gbps.png" width="100%">
  </picture>
</a>

[![Core cycles for owning tree parsers](benches/charts/parse-tree-cycles.svg)](benches/results/corpus_vs.bbench)

</details>

<details>
<summary>Parse and look up one field using a JSON Pointer</summary>

These measurements include the entire DOM build and one lookup on each file
with a configured pointer. The cjson row uses `parse_reuse`. The driver
cross-checks the lookup result before timing each implementation.

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/op-extract-dom_index.gbps.github.png">
    <img alt="Throughput for building a flat DOM and resolving one pointer" src="benches/charts/op-extract-dom_index.gbps.png" width="100%">
  </picture>
</a>

[![Cycles to build a flat DOM and resolve a pointer](benches/charts/extract-dom-index-cycles.svg)](benches/results/corpus_vs.bbench)

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/op-extract-dom_tree.gbps.github.png">
    <img alt="Throughput for building an owning tree and resolving one pointer" src="benches/charts/op-extract-dom_tree.gbps.png" width="100%">
  </picture>
</a>

[![Cycles to build a tree and resolve a pointer](benches/charts/extract-dom-tree-cycles.svg)](benches/results/corpus_vs.bbench)

</details>

<details>
<summary>Serialize a prebuilt document</summary>

Throughput uses the length of cjson's minified output as the common byte count.
`cjson reuse`, RapidJSON, Glaze and Boost.JSON reuse output storage.
`cjson`, yyjson and nlohmann/json allocate output for each write.

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/op-serialize_index.gbps.github.png">
    <img alt="Serialization throughput from flat documents" src="benches/charts/op-serialize_index.gbps.png" width="100%">
  </picture>
</a>

[![Serialization cycles for flat documents](benches/charts/serialize-index-cycles.svg)](benches/results/corpus_vs.bbench)

<a href="benches/results/corpus_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/op-serialize_tree.gbps.github.png">
    <img alt="Serialization throughput from owning trees" src="benches/charts/op-serialize_tree.gbps.png" width="100%">
  </picture>
</a>

[![Serialization cycles for owning trees](benches/charts/serialize-tree-cycles.svg)](benches/results/corpus_vs.bbench)

</details>

[Measurements](benches/results/corpus_vs.bbench) · [Build and counters](benches/results/corpus_vs.json) · [Corpus driver](benches/vs/corpus_vs.cpp)

### Lazy extraction

The [Twitter fixture](benches/corpora/twitter.json) holds 100 records in
631,659 bytes. Each operation opens one document and reads 1 to 64 numeric
fields. The first layout reads up to four fields per record from the front.
The second reads one field per record at intervals across the file. Some
parsers can stop at the target, so the comparison uses cycles per document.

<!-- bench:lazy -->

Glaze `lazy_json` took **1,591 cycles** to read the first field.
For 64 fields spread across the document, a single cjson cursor took
**1,619,239 cycles**. Resolving each pointer from the root took 18,790,429.

<!-- /bench:lazy -->

<a href="benches/results/lazy_vs.bbench">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="benches/charts/lazy_vs-corpus-twitter.cyc.github.png">
    <img alt="Cycles to read adjacent and spread-out fields on Twitter, logarithmic scale" src="benches/charts/lazy_vs-corpus-twitter.cyc.png" width="100%">
  </picture>
</a>

<details>
<summary>Cycle counts for both layouts and one-field lookups across the corpus</summary>

[![Twitter field extraction cycles by field count and layout](benches/charts/lazy-twitter-cycles.svg)](benches/results/lazy_vs.bbench)

[![Core cycles for on-demand extraction of one field in each corpus document](benches/charts/extract-lazy-cycles.svg)](benches/results/corpus_vs.bbench)

</details>

[Measurements](benches/results/lazy_vs.bbench) · [Build and counters](benches/results/lazy_vs.json) · [Lazy driver](benches/vs/lazy_vs.cpp) · [Reproduce the charts](#running-benchmarks)

## API

The [umbrella header](src/cjson/cjson.hpp) includes the DOM, on-demand cursors,
JSON Pointer lookups, lazy range adaptors, container conversions, builders,
writers and compile-time operations. Include [`<cjson/fixed.hpp>`](src/cjson/fixed.hpp)
for `fixed_scratch`, `parse_into`, `quote_into` and `fixed_writer`. Linux
`io_uring` file output lives in [`<cjson/flash.hpp>`](src/cjson/flash.hpp).

<details>
<summary>Types, options and function signatures</summary>

This outline groups related overloads. A vertical bar separates accepted types.
The [headers](src/cjson/) contain the full declarations and constraints.

```cpp
namespace cjson {

// types
struct jnull { };                              // json null, distinct from "no value"
struct vref  { const doc *d; const value *v; };  // borrowed subtree
struct jraw  { strv text; };                   // a span of the caller's json text

using pun    = micron::any<bool, u64, i64, f64, micron::string, vref, jraw, jnull>;
using bytes  = micron::raw_slice<const u8>;    // borrowed input view
using wbytes = micron::raw_slice<u8>;          // writable bytes
using strv   = micron::raw_slice<const char>;  // strings out of getters ({.ptr,.len})
using fjson  = micron::slice<u8>;              // owned byte output

enum class kind : u8 { none, raw, null, boolean, number, string, array, object };

enum class error : i32 {
  ok, bad_syntax, bad_number, bad_string, bad_escape, bad_utf8, bad_surrogate,
  depth_exceeded, trailing_garbage, empty_input, short_output, wrong_type,
  no_such_field, out_of_range, oom, io_error,
};
constexpr const char *error_name(error) noexcept;
constexpr error as_error(max_t) noexcept;

// inspect the active alternative before reading the result
template <typename T> using result = micron::option<T, error>;

struct opts {
  bool numbers_as_raw   : 1 = false;  // store numbers as raw {ofs,len}, no conversion
  bool skip_utf8        : 1 = false;  // skip utf-8 validation of the input
  bool stop_when_done   : 1 = false;  // accept trailing bytes after the first root
  bool relaxed          : 1 = false;  // reserved
  bool with_write_bound : 1 = false;  // compute writer bounds during stage 2
  bool check_grammar    : 1 = false;  // validate grammar before returning a view
};

struct style {
  u8   indent     = 0;      // zero for compact output
  bool ascii_only = false;  // reserved
};

template <typename C> concept byte_source  = /* iterable container of trivially-copyable */;
template <typename C> concept text_source  = byte_source<C> || micron::is_string<C>;

bytes  as_bytes(const C &);        wbytes as_wbytes(C &);
constexpr strv as_strv(const char *);   // also accepts strv and has_cstr

// scratch and doc
struct scratch {                         // move-only
  constexpr bool ensure(usize) noexcept; // idx
  constexpr bool ensure_pool(usize) noexcept;
  constexpr bool ensure_vals(usize) noexcept;
  constexpr void release() noexcept;     // release all three buffers
};

class doc {                              // move-only
  constexpr val   root() const noexcept;
  constexpr usize size() const noexcept;      // value slots
  constexpr usize consumed() const noexcept;  // byte offset one past the root
  constexpr bool  borrowed() const noexcept;
  constexpr bool  alive() const noexcept;
  constexpr void  release() noexcept;

  // edits
  constexpr val   operator[](strv|const char*|usize) const noexcept;
  constexpr mut   operator[](strv|const char*|usize) noexcept;
  constexpr mut   edit() noexcept;            // mutable root, for chaining
  constexpr error mut_error() const noexcept;
  constexpr void  clear_mut_error() noexcept;
};

class mut : public val {
  const mut &operator=(bool|integral|floating|const char*|strv|is_string|nullptr) const;

  constexpr error set(i64|u64|f64|bool|strv|const char*|is_string) const noexcept;
  constexpr error set_null() const noexcept;
  constexpr error set_number(bytes) const noexcept;   // via the parser's own kernel

  // objects
  constexpr mut   insert(strv|const char*|is_string) const noexcept;  // create-or-find
  constexpr mut   insert_object(...) const noexcept;  // create-or-find as empty {}
  constexpr mut   insert_array(...) const noexcept;   // create-or-find as empty []
  constexpr error rename(strv from, strv to) const noexcept;  // in place, keeps position
  constexpr error erase(strv|const char*|is_string) const noexcept;

  // arrays
  constexpr mut   push_back() const noexcept;   // appends null, hands back the slot
  constexpr mut   push_object() const noexcept;
  constexpr mut   push_array() const noexcept;
  constexpr error erase(usize) const noexcept;

  constexpr error clear() const noexcept;       // either container -> {} or []
};

// parse / validate
// immutable inputs also accept pointer and length, string views and byte containers
result<doc> parse(bytes, opts = {});                    // owning
result<doc> parse(bytes, opts, scratch &);              // owning, warm scratch
result<doc> parse_reuse(bytes, opts, scratch &);        // borrows the scratch
result<doc> parse_insitu(wbytes, opts = {});            // rewrites the input
result<doc> parse_insitu(C &, opts = {});               // writable byte container
result<doc> parse_insitu_reuse(wbytes, opts, scratch &);

constexpr error validate(bytes, opts = {}) noexcept;
constexpr error validate(bytes, opts, scratch &) noexcept;
constexpr bool  is_valid(bytes, opts = {}) noexcept;


// value and cursor access
constexpr kind  type()   const noexcept;
constexpr usize size()   const noexcept;  // val: elements, pairs or bytes by kind
constexpr usize count()  const noexcept;  // cur: same, by walking
constexpr explicit operator bool() const noexcept;
constexpr bool  is_null() const noexcept;

// lossy
constexpr i64  i64_or (i64  = 0)     const noexcept;
constexpr u64  u64_or (u64  = 0)     const noexcept;
constexpr f64  f64_or (f64  = 0)     const noexcept;
constexpr bool bool_or(bool = false) const noexcept;
constexpr strv str_or (strv = {})    const noexcept;   // val: escapes decoded
constexpr strv str_raw()             const noexcept;   // cur: escapes retained
constexpr max_t str(wbytes out)      const noexcept;   // cur: decode into your buffer

constexpr result<i64>  try_i64()  const noexcept;
constexpr result<u64>  try_u64()  const noexcept;
constexpr result<f64>  try_f64()  const noexcept;
constexpr result<bool> try_bool() const noexcept;
constexpr result<strv> try_str()  const noexcept;

// navigation
constexpr val/cur operator[](strv key) const noexcept;  // first match wins on dupes
constexpr val/cur at(usize i)          const noexcept;  // unambiguous array index
constexpr val/cur at_pointer(strv ptr) const noexcept;  // rfc 6901; "" names the root

// iteration
constexpr arr_range     items()   const noexcept;  // yields val
constexpr obj_range     members() const noexcept;  // yields member { strv key; val v; }
constexpr cur_arr_range items()   const noexcept;  // yields cur
constexpr cur_obj_range members() const noexcept;  // yields cur_member { strv key; cur v; }

// on-demand
result<view> iterate(bytes, scratch &);         // opts defaulted
result<view> iterate(bytes, opts, scratch &);
class view { constexpr cur root() const noexcept; constexpr bool alive() const noexcept; };

// functional adaptors/lazy pipelines

// lazy adaptors and curried forms
fmap(fn, r)            filter(p, r)                 fmap_c(fn)      filter_c(p)
reject(p, r)           take(n, r)   drop(n, r)      reject_c(p)     take_c(n)  drop_c(n)
take_while(p, r)       drop_while(p, r)             take_while_c(p) drop_while_c(p)
enumerate(r)           flat_map(fn, r)              enumerate_c()   flat_map_c(fn)
keys(r)  values(r)     pluck(key, r)                keys_c() values_c() pluck_c(key)

// terminals
fold(r, init, fn)      count(r)        count_if(p, r)
any_of(p, r)           all_of(p, r)    none_of(p, r)
find_first(p, r)       -> result<T>
max_by(proj, r)        min_by(proj, r) -> result<T>
for_each(fn, r)
// curried forms include fold_c(init, fn), any_of_c(p) and find_first_c(p)

// collect
collect_into<C>(r)     collect_into_c<C>()

// combinators and projections
plus  minus  times  max_of  min_of
to_i64  to_u64  to_f64  to_bool  to_str
is_truthy   is_kind(k)   has(key)   key_is(key)
field(key)
field_i64(key)  field_u64(key)  field_f64(key)  field_bool(key)   // ordered/typed


// one shot helpers
result<pun> get(jtext, jptr, opts = {});
template <class T> result<T> get(jtext, jptr, opts = {});        // i64/u64/f64/bool/string
template <class T> result<T> get(jtext, jptr, scratch &);
template <class T> T         get_or(jtext, jptr, T dflt, opts = {});
result<strv>  get_str_raw(jtext, jptr, scratch &);   // borrows

bool          exists(jtext, jptr, opts = {});
kind          kind_at(jtext, jptr, opts = {});
result<usize> count_at(jtext, jptr, opts = {});
error         each(jtext, jptr, Fn);                 // callback takes cur or cur_member

bool                   valid(jtext, opts = {}) noexcept;
result<micron::string> compact(jtext, opts = {});
result<micron::string> pretty(jtext, u8 indent = 2, opts = {});
result<micron::string> reformat(jtext, style, opts = {});

// writing
constexpr usize write_bound(const doc &, style = {}) noexcept;  // constant time with with_write_bound
constexpr max_t write_into(const doc &, wbytes, style = {}) noexcept;
fjson           write(const doc &, style = {});                 // owning
micron::string  write_str(const doc &, style = {});

constexpr usize minify_bound(usize n) noexcept;                 // == n
constexpr max_t minify(bytes in, wbytes out, opts = {}) noexcept;
result<fjson>          minify(bytes, opts = {});
result<micron::string> minify_str(bytes, opts = {});

// subtree writers
constexpr usize        write_bound(val, style = {}) noexcept;
constexpr max_t        write_into (val, wbytes, style = {}) noexcept;
micron::string         write_str  (val, style = {});
fjson                  write      (val, style = {});

// json <-> micron containers (runtime only)
using object_map = micron::hswiss<micron::string, pun>;
using array_vec  = micron::vector<pun>;

result<object_map> to_map(val);        result<object_map> to_map(cur);
result<array_vec>  to_vector(val);     result<array_vec>  to_vector(cur);

template <pun_map M> error to_map_into(val|cur, M &);
template <pun_seq V> error to_vector_into(val|cur, V &);

constexpr usize map_slots(val) noexcept;

template <pun_map M> result<micron::string> to_json(const M &);
template <pun_seq V> result<micron::string> to_json_seq(const V &);
template <pun_map M> error write_map(builder &, const M &);
template <pun_seq V> error write_seq(builder &, const V &);
void write_pun(builder &, const pun &);    // one value, any kind, into a builder

struct key_view { key_view(strv); strv view() const noexcept; /* ... */ };

class builder {
  builder();  explicit builder(micron::string &&reuse);  // recycle the buffer
  error err() const noexcept;
  builder &obj();  builder &arr();  builder &end();
  builder &key(strv);                              // + const char*, is_string
  builder &value(strv);                            // + const char*, is_string
  builder &value(i64/u64/i32/u32/f64/bool);
  builder &null();
  builder &raw(strv json);                         // preserialized, trusted verbatim
  template <class V> builder &kv(key, V v);
  strv           out() noexcept;                   // empty unless balanced and clean
  micron::string take() noexcept;                  // move the buffer out, reset
};

} // namespace cjson

namespace cjson::ct {   // comptime consteval

template <usize N> struct str;             // json literal for a template argument
template <str S, opts O = {}> consteval bool  validate();
template <str S, opts O = {}> consteval auto  minify();        // fixed byte array
template <str S, opts O = {}> consteval auto  parse();         // fixed tree
template <auto &Tree, style St = {}> consteval auto write();   // fixed byte array

} // namespace cjson::ct
```

</details>

## Examples

| Program | Focus |
| --- | --- |
| [Quickstart](examples/01_quickstart.cpp) | Parse, read, edit and write a document |
| [DOM](examples/02_dom.cpp) | Getters, iteration, JSON Pointer and lifetimes |
| [On demand](examples/03_ondemand.cpp) | Views, cursors and scratch reuse |
| [Pipelines](examples/04_functional.cpp) | Compose `filter`, `pluck`, `fmap` and `fold` |
| [One-shot lookups](examples/05_oneshot.cpp) | Extract typed values, query a path or reformat a document |
| [Build and write](examples/06_build_write.cpp) | Builder errors, serialization and minification |
| [Compile time](examples/07_comptime.cpp) | Validate, parse, minify and write literals |
| [Strings](examples/08_strings.cpp) | Text sources and borrowed spans |
| [Containers](examples/09_porcelain.cpp) | Convert between JSON and Micron maps and vectors |

## Building and integration

This checkout uses C++26 and a sibling `../micron` directory. The examples and
benchmarks here were built with GCC 16. See [INSTALL](INSTALL) for system-wide
headers and benchmark prerequisites.

```sh
scripts/build_examples.sh
./bin/01_quickstart
duck batch duckfiles/build.duck
duck batch duckfiles/tests.duck
scripts/ctbuild.sh
```

The Snowball test binaries use exit code `1` for a pass. The compile-time stress
build raises the compiler's constant evaluation limits.

## Running benchmarks

### Regenerate the charts and README

The chart generator reads three saved `.bbench` tables and their companion
`.json` files in [`benches/results`](benches/results/). It updates the figures
and the marked README summaries. No compiler, downloads of comparison sources
or performance counters are needed to render saved data.

```sh
python3.10 -m venv /tmp/cjson-plots
/tmp/cjson-plots/bin/python -m pip install matplotlib==3.10.9 numpy==2.2.6
/tmp/cjson-plots/bin/python scripts/chart_readme.py
/tmp/cjson-plots/bin/python scripts/chart_readme.py --check
```

`--check` compares the README and every generated PNG and SVG byte for byte.
Use the same rendering environment when checking PNGs. The SVG tables adapt
to the viewer's color scheme. The PNG charts include separate light and dark
versions.

### Take new measurements

The comparison suite needs Linux `perf` access to user-space hardware counters.
Run the following commands at the repository root with an available logical
CPU. The snapshots replace the three saved result pairs.

```sh
scripts/fetch_corpus.sh
scripts/fetch_corpus.sh --verify
export VS_DIR=/code/Git
python3 scripts/run_vs.py --dir "$VS_DIR" --fetch --build-only corpus lazy records
CPU=2 scripts/snapshot.sh lazy_vs corpus_vs records_vs
/tmp/cjson-plots/bin/python scripts/chart_readme.py
```

Set `VS_DIR` to another checkout parent to keep the libraries and build
receipts elsewhere. [`fetch_vs.py`](scripts/fetch_vs.py) fetches missing
checkouts at pinned revisions and preserves existing ones. To prepare all
nine libraries separately, run `python3 scripts/fetch_vs.py --dir "$VS_DIR"`.

### Run individual workloads

```sh
python3 scripts/run_benches.py --list
python3 scripts/run_benches.py --suite micro --quick
python3 scripts/run_benches.py memory --json -- 5MB
python3 scripts/run_benches.py uarch_probe --perf-stat --cpu 2 -- reuse twitter
python3 scripts/run_vs.py --list
python3 scripts/run_vs.py records --json -- digits
python3 scripts/run_vs.py records --json -- 64kb
python3 scripts/run_vs.py corpus -- parse only=twitter,canada,numbers
```

Both runners support `--build-only`, `--no-build`, `--cpu N` and `--output PATH`.
Pass workload arguments after `--` for a single target. `--quick` is for smoke
tests. `--json` emits one object per row. `--perf-stat` reports process counters
on stderr and disables the nested bbench counters. The [profiling notes](docs/PERFORMANCE.md)
explain how to measure parser stages and compare revisions.

Without target names the runners select the whole suite. The comparison runner
skips `huge_vs` until `scripts/fetch_corpus.sh --gen-1g` creates the 1 GB file.
`flash_bench` requires `io_uring`.

## Configuration and limitations

- `CJSON_DEPTH_LIMIT` defaults to 1024. Setting it to zero disables the normal nesting check.
- SIMD selection happens at compile time. Build for the target CPU. A binary
  built for AVX2 requires an AVX2-capable host.
- A scratch retains capacity for previous inputs until `release()`. The
  [memory measurements](benches/results/memory_bench.bbench) show storage by workload.
- Structural edits invalidate handles. Erasing a member leaves its bytes in the text pool.
- The lazy pipeline supports left folds. Micron container conversions run at
  runtime. Object keys read from a cursor retain their JSON escapes.
- `opts::relaxed` and `style::ascii_only` are reserved.

## License

[MIT](LICENSE)
