// Copyright (c) 2025 David Lucius Severus
//
// Permission is hereby granted, free of charge, to any person obtaining
// a copy of this software and associated documentation files (the
// "Software"), to deal in the Software without restriction, including
// without limitation the rights to use, copy, modify, merge, publish,
// distribute, sublicense, and/or sell copies of the Software, and to
// permit persons to whom the Software is furnished to do so, subject to
// the following conditions:
//
// The above copyright notice and this permission notice shall be
// included in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
// EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
// MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
// LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
// OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
// WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#pragma once

#include "config.hpp"
#include "tables.hpp"

#include <micron/types.hpp>

// scalar path, these are used in constexpr contextx

namespace cjson::__scan
{

// Up to sixteen bytes after the sign. Stop at the first non-digit, allowing
// one point. The caller checks leading zeroes, missing digits and the suffix.
struct decimal_block {
  u64 sig;
  u32 whole;
  u32 end;
};

constexpr decimal_block
decimal16_scalar(const u8 *p) noexcept
{
  u64 sig = 0;
  u32 i = 0;
  while ( i < 16 and is_digit(p[i]) ) sig = sig * 10 + u32(p[i++] - '0');
  const u32 whole = i;
  if ( i < 16 and p[i] == '.' ) {
    ++i;
    while ( i < 16 and is_digit(p[i]) ) sig = sig * 10 + u32(p[i++] - '0');
  }
  return { sig, whole, i };
}

// Micron's digit prefix stops at the point. Here the shuffle removes
// that point and right-justifies both runs in one lookup. Row 16 keeps
// every digit. Each window fits in one cache line, including its zero fill.
alignas(64) inline constexpr auto decimal_shuffle = [] consteval {
  struct rows {
    u8 index[17][32];
  } table{};
  for ( u32 point = 0; point <= 16; ++point )
    for ( u32 j = 0; j < 16; ++j ) {
      table.index[point][j] = 0x80;
      table.index[point][16 + j] = u8(j + (j >= point));
    }
  return table;
}();

struct decimal_layout {
  u32 whole;
  u32 end;
  const u8 *shuffle;
};

constexpr decimal_layout
decimal_lanes(const u8 *p, u32 digit_mask) noexcept
{
  // Invert the low 16 lanes and supply two trailing-zero sentinels.
  const u32 stops = digit_mask ^ 0x3ffffu;
  const u32 whole = u32(__builtin_ctz(stops));
  if ( whole < 16 and p[whole] == '.' ) {
    const u32 end = u32(__builtin_ctz(stops & (stops - 1)));
    return { whole, end, decimal_shuffle.index[whole] + (end - 1) };
  }
  return { whole, whole, decimal_shuffle.index[16] + whole };
}

// one 64-byte block classified into bitmasks (bit i == byte i)
struct block_masks {
  u64 ws = 0;         // \t \n \r space
  u64 op = 0;         // { } [ ] : ,
  u64 quote = 0;      // " (raw, escape-unaware)
  u64 bs = 0;         // backslash
  u64 ctrl = 0;       // bytes <= 0x1f (incl. nul)
};

constexpr block_masks
classify_scalar(const u8 *p) noexcept
{
  block_masks m{};
  for ( u32 i = 0; i < 64; ++i ) {
    const u8 c = p[i];
    const u64 bit = u64(1) << i;
    const u8 cls = char_class[c];
    if ( cls & c_space ) m.ws |= bit;
    if ( (cls & c_struct) or c == 0x0c or c == 0x1a ) m.op |= bit;
    if ( c == u8('"') ) m.quote |= bit;
    if ( c == u8('\\') ) m.bs |= bit;
    if ( c <= 0x1f ) m.ctrl |= bit;
  }
  return m;
}

inline constexpr u64 odd_bits = 0xaaaaaaaaaaaaaaaaull;

struct escaped_and_escape {
  u64 escaped;
  u64 escape;
};

constexpr u64
__next_escape_and_terminal(u64 potential) noexcept
{
  const u64 maybe_escaped = potential << 1;
  const u64 maybe_escaped_and_odd = maybe_escaped | odd_bits;
  const u64 even_series_and_odd = maybe_escaped_and_odd - potential;
  return even_series_and_odd ^ odd_bits;
}

constexpr escaped_and_escape
resolve_escapes(u64 bs, u64 &next_is_escaped) noexcept
{
  if ( bs == 0 ) {
    const u64 escaped = next_is_escaped;
    next_is_escaped = 0;
    return { escaped, 0 };
  }
  const u64 potential = bs & ~next_is_escaped;
  const u64 eat = __next_escape_and_terminal(potential);
  const u64 escaped = eat ^ (bs | next_is_escaped);
  const u64 escape = eat & bs;
  next_is_escaped = escape >> 63;
  return { escaped, escape };
}

// kogge-stone doubling
constexpr u64
prefix_xor_scalar(u64 x) noexcept
{
  x ^= x << 1;
  x ^= x << 2;
  x ^= x << 4;
  x ^= x << 8;
  x ^= x << 16;
  x ^= x << 32;
  return x;
}

constexpr u32
flatten_scalar(u32 *tail, u32 base, u64 bits) noexcept
{
  u32 n = 0;
  while ( bits ) {
    tail[n++] = base + u32(__builtin_ctzll(bits));
    bits &= bits - 1;
  }
  return n;
}

};      // namespace cjson::__scan
