//  Copyright (c) 2025- David Lucius Severus
//
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE or copy at
//  http://www.boost.org/LICENSE_1_0.txt

#pragma once
#include <micron/io/stdout.hpp>

namespace bench_output
{
inline bool json = false, legacy = false;
inline bool quick = false, external = false;
inline const char *section = "";
inline const char *previous = nullptr;

inline bool
equal(const char *a, const char *b)
{
  while ( *a && *a == *b ) {
    ++a;
    ++b;
  }
  return *a == *b;
}

// Consume only presentation options. The workload keeps its positional arguments.
inline bool
parse(int &argc, char **argv, const char *title)
{
  section = title;
  int end = 1;
  const char *format = nullptr;
  for ( int i = 1; i < argc; ++i ) {
    auto arg = argv[i];
    if ( equal(arg, "--quick") ) {
      quick = true;
    } else if ( equal(arg, "--stat") ) {
      external = true;
    } else if ( equal(arg, "--json") || equal(arg, "--human") || equal(arg, "--legacy") ) {
      if ( format && !equal(arg, format) ) return false;
      format = arg;
      json = equal(arg, "--json");
      legacy = equal(arg, "--legacy");
    } else
      argv[end++] = arg;
  }
  argc = end;
  argv[end] = nullptr;
  return true;
}

// Format outside the measured region, including on freestanding builds.
struct line {
  char data[4096]{};
  usize used = 0;

  void
  add(char c)
  {
    if ( used + 1 >= sizeof(data) ) __builtin_trap();
    data[used++] = c;
  }

  void
  put(const char *s)
  {
    while ( *s ) add(*s++);
  }

  void
  quote(const char *s)
  {
    constexpr char hex[] = "0123456789abcdef";
    add('"');
    while ( *s ) {
      auto c = static_cast<unsigned char>(*s++);
      if ( c < 32 ) {
        put("\\u00");
        add(hex[c >> 4]);
        add(hex[c & 15]);
      } else {
        if ( c == '"' || c == '\\' ) add('\\');
        add(static_cast<char>(c));
      }
    }
    add('"');
  }

  void
  integer(u64 x)
  {
    char tmp[20];
    usize i = 0;
    do {
      tmp[i++] = char('0' + x % 10);
      x /= 10;
    } while ( x );
    while ( i ) add(tmp[--i]);
  }

  void
  decimal(f64 x)
  {
    if ( x < 0 ) {
      add('-');
      x = -x;
    }
    if ( !(x < 1.84e19) ) {
      put(json ? "null" : "-");
      return;
    }
    u64 whole = u64(x);
    const u64 scale = json ? 1000000 : 100;
    u64 fraction = u64((x - f64(whole)) * f64(scale) + 0.5);
    if ( fraction == scale ) {
      ++whole;
      fraction = 0;
    }
    integer(whole);
    add('.');
    for ( u64 factor = scale / 10; factor; factor /= 10 ) add(char('0' + fraction / factor % 10));
  }

  void
  left(const char *s, usize width)
  {
    const usize end = used + width;
    put(s);
    do {
      add(' ');
    } while ( used < end );
  }

  void
  right(usize start, usize width)
  {
    usize n = used - start;
    usize pad = n < width ? width - n : 1;
    if ( used + pad >= sizeof(data) ) __builtin_trap();
    for ( usize i = used; i > start; --i ) data[i + pad - 1] = data[i - 1];
    while ( pad ) data[start + --pad] = ' ';
    used = start + (n < width ? width : n + 1);
  }

  void
  print()
  {
    micron::io::println(data);
  }
};

struct metric {
  const char *name;
  f64 value;
  bool available = true;
};

inline usize
width(const char *name)
{
  usize size = 0;
  while ( name[size] ) ++size;
  const usize minimum = equal(name, "IPC") || equal(name, "bmiss%") ? 10 : 12;
  return size < minimum ? minimum : size + 1;
}

template<usize Count>
inline void
row(const char *op, const char *impl, u64 n, const metric (&fields)[Count])
{
  line out;
  if ( json ) {
    out.put("{\"section\":");
    out.quote(section);
    out.put(",\"op\":");
    out.quote(op);
    out.put(",\"impl\":");
    out.quote(impl);
    out.put(",\"N\":");
    out.integer(n);
    for ( const auto &f : fields ) {
      out.add(',');
      out.quote(f.name);
      out.add(':');
      if ( f.available )
        out.decimal(f.value);
      else
        out.put("null");
    }
    out.add('}');
    out.print();
    return;
  }
  // Each reporting site has a stable schema.
  static const char *last_metric = nullptr;
  if ( previous != section || last_metric != fields[0].name ) {
    previous = section;
    last_metric = fields[0].name;
    micron::io::println("\n[", section, "]");
    line header;
    header.left("op", 24);
    header.left("impl", 18);
    header.put("         N");
    for ( const auto &f : fields ) {
      auto start = header.used;
      header.put(f.name);
      header.right(start, width(f.name));
    }
    header.print();
    for ( usize i = 0; i < header.used; ++i ) header.data[i] = '-';
    header.print();
  }
  out.left(op, 24);
  out.left(impl, 18);
  auto start = out.used;
  out.integer(n);
  out.right(start, 10);
  for ( const auto &f : fields ) {
    start = out.used;
    if ( f.available )
      out.decimal(f.value);
    else
      out.add('-');
    out.right(start, width(f.name));
  }
  out.print();
}
}      // namespace bench_output
