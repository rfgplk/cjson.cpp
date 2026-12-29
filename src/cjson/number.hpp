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
#include "error.hpp"
#include "simd.hpp"
#include "tables.hpp"
#include "value.hpp"

#include <micron/math/__precision.hpp>
#include <micron/string/conversions/decimal_prefix.hpp>
#include <micron/types.hpp>

// NOTE: keep nineteen significant digits and resolve ambiguous tails by exact comparison

namespace cjson::__num
{

// %%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
// eisel-lemire: sig * 10^power -> correctly rounded f64 bits
// Normal skips range checks only for a nonzero, bounded significand and
// decimal scale. The full conversion returns overflow_bits on overflow.

inline constexpr u64 overflow_bits = 0x7ff0000000000000ull;

template<bool Normal>
[[gnu::always_inline]] constexpr u64
round_decimal(i64 power, u64 sig) noexcept
{
  if constexpr ( !Normal ) {
    if ( sig == 0 or power < pow5_min_q ) return 0;
    if ( power > pow5_max_q ) return overflow_bits;
  }
  const i32 lz = __builtin_clzll(sig);
  const u64 w = sig << lz;
  const auto p5 = pow5(i32(power));
  const u128 first = u128(w) * p5.hi;
  u64 fhi = u64(first >> 64);
  u64 flo = u64(first);
  if ( (fhi & 0x1ff) == 0x1ff ) {
    const u128 second = u128(w) * p5.lo;
    const u64 shi = u64(second >> 64);
    const u128 refined = first + shi;
    fhi = u64(refined >> 64);
    flo = u64(refined);
  }
  const u64 upperbit = fhi >> 63;
  u64 mantissa = fhi >> (upperbit + 9);
  const i32 exponent = i32(((152170 + 65536) * power) >> 16) + 1024 + 63;
  const i32 real_exponent = exponent - (lz + i32(1 ^ upperbit));
  if constexpr ( !Normal ) {
    if ( real_exponent <= 0 ) [[unlikely]] {
      if ( real_exponent <= -63 ) return 0;
      // Rounding can promote the largest subnormal to the first normal.
      mantissa >>= 1 - real_exponent;
      return (mantissa + 1) >> 1;
    }
  }
  // round-ties-to-even guard for exact halves (5^q fits the product window)
  if ( flo <= 1 and power >= -4 and power <= 23 and (mantissa & 3) == 1 ) [[unlikely]] {
    if ( (mantissa << (upperbit + 64 - 53 - 2)) == fhi ) mantissa &= ~u64(1);
  }
  // The implicit bit supplies one unit of biased exponent. Adding instead
  // of masking it also carries a rounded-up significand into the next binade.
  const u64 raw = (u64(real_exponent - 1) << 52) + ((mantissa + 1) >> 1);
  if constexpr ( !Normal ) {
    if ( raw >= overflow_bits ) [[unlikely]]
      return overflow_bits;
  }
  return raw;
}

[[gnu::noinline]] constexpr u64
compute_f64(i64 power, u64 sig) noexcept
{
  return round_decimal<false>(power, sig);
}

// %%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
// 4096-bit stack bigint comparing the full decimal against the upper
// halfway boundary of the eisel-lemire candidate

struct bigint {
  u32 used = 1;
  u64 limb[64];

  // Operations read only the initialized prefix [0, used).
  constexpr explicit bigint(u64 v = 0) noexcept { limb[0] = v; }
};

constexpr void
big_mul_small(bigint &a, u64 m) noexcept
{
  u64 carry = 0;
  for ( u32 i = 0; i < a.used; ++i ) {
    const u128 t = u128(a.limb[i]) * m + carry;
    a.limb[i] = u64(t);
    carry = u64(t >> 64);
  }
  if ( carry ) a.limb[a.used++] = carry;
}

constexpr void
big_add_small(bigint &a, u64 v) noexcept
{
  u64 carry = v;
  for ( u32 i = 0; i < a.used and carry; ++i ) {
    const u64 s = a.limb[i] + carry;
    carry = s < carry ? 1 : 0;
    a.limb[i] = s;
  }
  if ( carry ) a.limb[a.used++] = carry;
}

inline constexpr u64 pow10_u64_max = 10000000000000000000ull;      // 10^19

// These carry chains process at most 64 limbs. Keep the compilers from expanding
// them into AVX loops or calling memset for the low words of a shift.
#if defined(__GNUC__) && !defined(__clang__)
[[gnu::optimize("no-tree-vectorize")]]
#endif
constexpr void
big_mul_pow10(bigint &a, u32 e) noexcept
{
  while ( e >= 19 ) {
    big_mul_small(a, pow10_u64_max);
    e -= 19;
  }
  if ( e ) {
    u64 m = 1;
    for ( u32 i = 0; i < e; ++i ) m *= 10;
    big_mul_small(a, m);
  }
}

#if defined(__GNUC__) && !defined(__clang__)
[[gnu::optimize("no-tree-vectorize", "no-tree-loop-distribute-patterns")]]
#elif defined(__clang__)
[[clang::no_builtin("memset", "memmove")]]
#endif
constexpr void
big_mul_pow2(bigint &a, u32 e) noexcept
{
  const u32 words = e / 64;
  const u32 bits = e % 64;
  if ( words ) {
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable) unroll(disable)
#endif
    for ( i32 i = i32(a.used) - 1; i >= 0; --i ) a.limb[u32(i) + words] = a.limb[i];
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable) unroll(disable)
#endif
    for ( u32 i = 0; i < words; ++i ) a.limb[i] = 0;
    a.used += words;
  }
  if ( bits ) {
    u64 carry = 0;
    // The newly inserted low limbs are already zero.
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable) unroll(disable)
#endif
    for ( u32 i = words; i < a.used; ++i ) {
      const u64 nc = a.limb[i] >> (64 - bits);
      a.limb[i] = (a.limb[i] << bits) | carry;
      carry = nc;
    }
    if ( carry ) a.limb[a.used++] = carry;
  }
}

constexpr i32
big_cmp(const bigint &a, const bigint &b) noexcept
{
  if ( a.used != b.used ) return a.used < b.used ? -1 : 1;
  for ( i32 i = i32(a.used) - 1; i >= 0; --i )
    if ( a.limb[i] != b.limb[i] ) return a.limb[i] < b.limb[i] ? -1 : 1;
  return 0;
}

inline constexpr u32 max_big_digits = 768;      // beyond this a sticky digit preserves ordering

// Keep both 520-byte bigints off the common conversion stack.
[[gnu::noinline, gnu::cold]] constexpr bool
__exact_boundary(const u8 *p, usize len, i64 exp_lit, f64 cand, f64 &out) noexcept
{
  usize s = 0;
  if ( s < len and p[s] == u8('-') ) ++s;
  const usize int_start = s;
  while ( s < len and u32(p[s]) - u32('0') <= 9 ) ++s;
  const usize int_end = s;
  usize frac_start = s, frac_end = s;
  if ( s < len and p[s] == u8('.') ) {
    ++s;
    frac_start = s;
    while ( s < len and u32(p[s]) - u32('0') <= 9 ) ++s;
    frac_end = s;
  }
#if __has_cpp_attribute(indeterminate)
  [[indeterminate]]
#endif
  bigint full{};
  u32 digits = 0;
  i64 tail_exp = exp_lit;
  bool sticky = false;
  u64 chunk = 0;
  u32 chunk_n = 0;
  bool leading = true;
  for ( u32 part = 0; part < 2; ++part ) {
    const usize a = part == 0 ? int_start : frac_start;
    const usize b = part == 0 ? int_end : frac_end;
    for ( usize i = a; i < b; ++i ) {
      const u64 dg = u64(p[i] - u8('0'));
      if ( part == 1 ) --tail_exp;
      if ( leading and dg == 0 ) continue;
      leading = false;
      if ( digits >= max_big_digits ) {
        sticky = sticky or dg != 0;
        ++tail_exp;
        continue;
      }
      chunk = chunk * 10 + dg;
      if ( ++chunk_n == 19 ) {
        big_mul_pow10(full, 19);
        big_add_small(full, chunk);
        chunk = 0;
        chunk_n = 0;
      }
      ++digits;
    }
  }
  if ( chunk_n ) {
    big_mul_pow10(full, chunk_n);
    big_add_small(full, chunk);
  }
  if ( sticky ) {
    big_mul_pow10(full, 1);
    big_add_small(full, 1);
    --tail_exp;
  }
  // candidate upper boundary
  const u64 raw = __builtin_bit_cast(u64, cand);
  const u64 efield = (raw >> 52) & 0x7ff;
  const u64 mant = efield ? ((raw & 0x000fffffffffffffull) | (u64(1) << 52)) : (raw & 0x000fffffffffffffull);
  const i64 e2 = i64(efield ? efield : 1) - 1075;
#if __has_cpp_attribute(indeterminate)
  [[indeterminate]]
#endif
  bigint comp(mant * 2 + 1);
  const i64 e_up = e2 - 1;
  if ( tail_exp >= 0 )
    big_mul_pow10(full, u32(tail_exp));
  else
    big_mul_pow10(comp, u32(-tail_exp));
  if ( e_up >= 0 )
    big_mul_pow2(comp, u32(e_up));
  else
    big_mul_pow2(full, u32(-e_up));
  const i32 cmp = big_cmp(full, comp);
  u64 out_raw = raw;
  if ( cmp > 0 )
    out_raw += 1;
  else if ( cmp == 0 )
    out_raw += out_raw & 1;
  if ( ((out_raw >> 52) & 0x7ff) == 0x7ff ) return false;
  out = __builtin_bit_cast(f64, out_raw);
  return true;
}

inline constexpr u32 digit_scale[9] = { 1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000 };

__micron_math_precise_begin

#if defined(__micron_flt_eval_method) && __micron_flt_eval_method != 0
    inline constexpr bool narrow = false;
#else
    inline constexpr bool narrow = true;
#endif

constexpr void
store_integer(value &out, u64 sig, bool neg) noexcept
{
  if ( neg ) {
    out.tag = make_tag(kind::number, s_sint, 0);
    out.pay.i = i64(~sig + 1);
  } else {
    out.tag = make_tag(kind::number, s_uint, 0);
    out.pay.u = sig;
  }
}

constexpr bool
store_uint20(value &out, u64 sig, u32 last) noexcept
{
  if ( sig > 1844674407370955161ull or (sig == 1844674407370955161ull and last > 5) ) return false;
  out.tag = make_tag(kind::number, s_uint, 0);
  out.pay.u = sig * 10 + last;
  return true;
}

constexpr void
store_real(value &out, u64 bits, bool neg) noexcept
{
  out.tag = make_tag(kind::number, s_real, 0);
  out.pay.f = __builtin_bit_cast(f64, bits | (u64(neg) << 63));
}

// Both operands must be exact in binary64. A rounded reciprocal can
// give a different last bit, so retain the division for negative scales.
constexpr u64
clinger(u64 sig, i64 exp10) noexcept
{
  const f64 d = f64(i64(sig));
  return __builtin_bit_cast(u64, exp10 < 0 ? d / pow10_exact.v[-exp10] : d * pow10_exact.v[exp10]);
}

[[gnu::always_inline]] constexpr max_t
finish_real(const u8 *p, usize len, usize i, u64 sig, i64 exp_adjust, bool truncated, value &out) noexcept
{
  const bool neg = p[0] == '-';
  i64 exp_lit = 0;
  if ( i < len and (p[i] | 32) == 'e' ) {
    ++i;
    if ( i == len ) [[unlikely]]
      return fail(error::bad_number);
    const u8 sign = p[i];
    const bool eneg = sign == '-';
    i += usize(eneg | (sign == '+'));
    if ( i >= len or !is_digit(p[i]) ) [[unlikely]]
      return fail(error::bad_number);
    exp_lit = p[i++] - '0';
    if ( i < len and is_digit(p[i]) ) {
      exp_lit = exp_lit * 10 + (p[i++] - '0');
#if defined(__GNUC__)
#pragma GCC unroll 1
#endif
      while ( i < len and is_digit(p[i]) ) {
        if ( exp_lit < 100000000000000000ll ) exp_lit = exp_lit * 10 + (p[i] - '0');
        ++i;
      }
    }
    if ( eneg ) exp_lit = -exp_lit;
  }
  if ( i < len and !is_num_end(p[i]) ) [[unlikely]]
    return fail(error::bad_number);

  const i64 exp10 = exp_lit + exp_adjust;
  u64 bits;
  if ( narrow and !truncated and sig <= (u64(1) << 53) and exp10 >= -22 and exp10 <= 22 ) {
    bits = clinger(sig, exp10);
  } else {
    bits = compute_f64(exp10, sig);
    if ( bits == overflow_bits ) return fail(error::bad_number);
    // Matching endpoints determine the rounded value, including exact ties.
    if ( truncated and bits != compute_f64(exp10, sig + 1) ) [[unlikely]] {
      f64 d;
      if ( !__exact_boundary(p, len, exp_lit, __builtin_bit_cast(f64, bits), d) ) return fail(error::bad_number);
      bits = __builtin_bit_cast(u64, d);
    }
  }
  store_real(out, bits, neg);
  return max_t(i);
}

// GCC otherwise widens the zero scan and unrolls the tail loops, forcing
// stack realignment and AVX cleanup even for short scalar inputs.
#if defined(__GNUC__) && !defined(__clang__)
[[gnu::optimize("no-tree-vectorize", "no-unroll-loops")]]
#endif
[[gnu::noinline]] constexpr max_t
read_number_scalar(const u8 *p, usize len, usize start, value &out) noexcept
{
  if ( start >= len ) [[unlikely]]
    return fail(error::bad_number);
  p += start;
  len -= start;
  usize i = 0;
  const bool neg = p[i] == u8('-');
  if ( neg ) ++i;
  const usize begin = i;
  if ( i == len or !is_digit(p[i]) ) [[unlikely]]
    return fail(error::bad_number);
  u64 sig = p[i++] - '0';
  if ( i < len and is_digit(p[i]) ) {
    if ( !sig ) [[unlikely]]
      return fail(error::bad_number);
    sig = sig * 10 + u32(p[i++] - '0');
    if ( i < len and is_digit(p[i]) ) sig = sig * 10 + u32(p[i++] - '0');
  }
  i64 dropped_int = 0;
  bool truncated = false;
  // NOTE: three scalar digits and two blocks fit in the significand
  if ( i < len and is_digit(p[i]) ) {
    for ( u32 j = 0; j < 2; ++j ) {
      const auto part = micron::read_decimal_digits8(p + i, len - i);
      sig = sig * digit_scale[part.count] + part.value;
      i += part.count;
      if ( part.count < 8 ) break;
    }
    const usize limit = i;
    while ( i < len and is_digit(p[i]) ) {
      if ( p[i++] != '0' ) truncated = true;
    }
    dropped_int = i64(i - limit);
  }

  if ( i == len or p[i] != '.' ) {
    if ( i == len or is_num_end(p[i]) ) {
      if ( dropped_int == 0 and (!neg or sig <= (u64(1) << 63)) ) {
        store_integer(out, sig, neg);
        return max_t(i);
      }
      if ( dropped_int == 1 and !neg and store_uint20(out, sig, p[i - 1] - '0') ) return max_t(i);
    } else if ( (p[i] | 32) != 'e' )
      return fail(error::bad_number);
  }

  i64 exp_adjust = dropped_int;
  if ( i < len and p[i] == '.' ) {
    u32 sig_digits = dropped_int ? 19 : u32(i - begin);
    const usize fraction = ++i;
    if ( i == len or !is_digit(p[i]) ) [[unlikely]]
      return fail(error::bad_number);
    // With at most 19 digits in the entire span no precision can be lost.
    if ( len - begin <= 20 ) {
      while ( len - i >= 8 ) {
        const auto part = micron::read_decimal_digits8(p + i, 8);
        sig = sig * digit_scale[part.count] + part.value;
        i += part.count;
        if ( part.count < 8 ) break;
      }
      while ( i < len and is_digit(p[i]) ) sig = sig * 10 + u32(p[i++] - '0');
      exp_adjust -= i64(i - fraction);
    } else if ( len - i >= 3 and sig_digits <= 17 and is_digit(p[i + 1]) and !is_digit(p[i + 2]) ) {
      sig = sig * 100 + 10 * u32(p[i] - '0') + u32(p[i + 1] - '0');
      i += 2;
      exp_adjust -= 2;
    } else {
      if ( sig == 0 ) {
        sig_digits = 0;
        while ( i < len and p[i] == '0' ) ++i;
      }
      while ( sig_digits <= 11 and len - i >= 8 ) {
        const auto part = micron::read_decimal_digits8(p + i, 8);
        sig = sig * digit_scale[part.count] + part.value;
        i += part.count;
        sig_digits += part.count;
        if ( part.count < 8 ) break;
      }
      while ( i < len and sig_digits < 19 and is_digit(p[i]) ) {
        sig = sig * 10 + u32(p[i++] - '0');
        ++sig_digits;
      }
      exp_adjust -= i64(i - fraction);
      if ( sig_digits == 19 ) {
        while ( i < len and is_digit(p[i]) ) {
          if ( p[i++] != '0' ) truncated = true;
        }
      }
    }
  }

  return finish_real(p, len, i, sig, exp_adjust, truncated, out);
}

[[gnu::noinline]] constexpr max_t
real_suffix(const u8 *p, usize len, usize i, u64 sig, i64 exp_adjust, value &out) noexcept
{
  return finish_real(p, len, i, sig, exp_adjust, false, out);
}

// The first 19 digits included the integer zero in 0.xxx. Make room
// for all significant digits before reducing the rest to a sticky bit.
[[gnu::noinline]] constexpr max_t
long_fraction(const u8 *p, usize len, usize i, u64 sig, i64 exp_adjust, value &out) noexcept
{
  while ( sig < 1000000000000000000ull and i < len and is_digit(p[i]) ) {
    sig = sig * 10 + u32(p[i++] - '0');
    --exp_adjust;
  }
  bool truncated = false;
  while ( i < len and is_digit(p[i]) ) {
    if ( p[i++] != '0' ) truncated = true;
  }
  return finish_real(p, len, i, sig, exp_adjust, truncated, out);
}

// The lead byte gives both the sign length (0 or 1) and a non-number
// sentinel (2). A byte load avoids a partial-register dependency on the
// preceding result in GCC's inlined loop on Haswell.
inline constexpr auto number_lead = [] consteval {
  tbl<256> lead{};
  for ( u32 c = 0; c < 256; ++c ) lead.v[c] = is_digit(u8(c)) ? 0 : c == '-' ? 1 : 2;
  return lead;
}();

#if !defined(__micron_fast_math)
[[gnu::always_inline]]
#endif
constexpr max_t
read_number(const u8 *p, usize len, usize start, value &out) noexcept
{
  if !consteval {
    // Sign + 19 digits + point + terminator, all inside the supplied span.
    if ( !__scan::has_decimal16 or start >= len or len - start < 22 ) [[unlikely]]
      return read_number_scalar(p, len, start, out);
    p += start;
    len -= start;
    const u32 sign = number_lead[p[0]];
    if ( sign > 1 ) [[unlikely]]
      return fail(error::bad_number);
    const u8 *const first = p + sign;
    const auto block = __scan::decimal16(first);
    const u32 whole = block.whole;
    u32 n = block.end;
    u64 sig = block.sig;
    if ( !whole or (whole != 1 and first[0] == '0') ) [[unlikely]]
      return fail(error::bad_number);
    i64 exp_adjust = 0;
    if ( n == whole ) {
      if ( n == 16 ) {
        while ( n < 19 and is_digit(first[n]) ) sig = sig * 10 + u32(first[n++] - '0');
        if ( n == 19 and !sign and is_digit(first[n]) and is_num_end(first[n + 1]) and store_uint20(out, sig, first[n] - '0') ) return 20;
        if ( !is_num_end(first[n]) or (sign and sig > (u64(1) << 63)) ) return read_number_scalar(p, len, 0, out);
      }
      if ( is_num_end(first[n]) ) {
        store_integer(out, sig, sign);
        return max_t(n + sign);
      }
    } else {
      // A full block with a point holds 15 digits. Up to four more fit.
      if ( n == 16 ) {
        while ( n < 20 and u32(first[n]) - '0' <= 9 ) sig = sig * 10 + u32(first[n++] - '0');
        if ( n == 20 and is_digit(first[n]) ) [[unlikely]]
          return long_fraction(p, len, n + sign, sig, i64(whole) - 19, out);
      }
      if ( n == whole + 1 ) [[unlikely]]
        return fail(error::bad_number);
      exp_adjust = i64(whole + 1) - n;
    }
    if ( is_num_end(first[n]) ) [[likely]] {
      // A fraction with at most 19 digits has scale -18 through -1.
      if ( narrow and sig <= (u64(1) << 53) ) {
        store_real(out, __builtin_bit_cast(u64, f64(i64(sig)) / pow10_exact.v[-exp_adjust]), sign);
        return max_t(n + sign);
      }
    } else {
      // Up to 15 bytes leave room for e, an optional sign,
      // two digits and a delimiter inside the same span.
      if ( n > 15 or (first[n] | 32) != 'e' ) [[unlikely]]
        return real_suffix(p, len, n + sign, sig, exp_adjust, out);
      const u8 c = first[n + 1];
      u32 end = n + 1 + u32((c == '-') | (c == '+'));
      i64 exp = first[end++] - '0';
      if ( u64(exp) > 9 ) [[unlikely]]
        return fail(error::bad_number);
      if ( is_digit(first[end]) ) exp = exp * 10 + (first[end++] - '0');
      if ( !is_num_end(first[end]) ) [[unlikely]]
        return real_suffix(p, len, n + sign, sig, exp_adjust, out);
      exp_adjust += c == '-' ? -exp : exp;
      n = end;
      if ( narrow and exp_adjust >= -22 and exp_adjust <= 22 ) {
        store_real(out, clinger(sig, exp_adjust), sign);
        return max_t(n + sign);
      }
    }
    // At most 19 digits and a scale in [-117, 99] stay finite and normal
    // for nonzero sig. Zero must bypass clz even on excess-precision targets.
    store_real(out, sig ? round_decimal<true>(exp_adjust, sig) : 0, sign);
    return max_t(n + sign);
  }
  return read_number_scalar(p, len, start, out);
}

__micron_math_precise_end

};      // namespace cjson::__num
