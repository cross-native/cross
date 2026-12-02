// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct words { u64 low; u64 high; };
union bits80 { f80 value; struct words words; };
union bits32 { f32 value; u32 bits; };
union bits64 { f64 value; u64 bits; };

static f80 from_bits(in u64 high, in u64 low) {
    union bits80 cell;
    cell.words.low = low;
    cell.words.high = high;
    return cell.value;
}

static bool same(in f80 a, in f80 b) {
    union bits80 left;
    union bits80 right;
    left.value = a;
    right.value = b;
    return left.words.low == right.words.low &&
           (left.words.high & 0xffffu64) == (right.words.high & 0xffffu64);
}

static u32 word(in f32 value) { union bits32 cell; cell.value = value; return cell.bits; }
static u64 dword(in f64 value) { union bits64 cell; cell.value = value; return cell.bits; }

[[noinline]] global f80 product(in f80 a, in f80 b) { return a * b; }
[[noinline]] global f80 quotient(in f80 a, in f80 b) { return a / b; }
[[noinline]] global f80 difference(in f80 a, in f80 b) { return a - b; }
[[noinline]] global f80 sum(in f80 a, in f80 b) { return a + b; }
[[noinline]] global f80 root(in f80 value) { return $::sqrt(value); }
[[noinline]] global f80 extended(in u64 value) { return (f80)value; }
[[noinline]] global f32 single(in f80 value) { return (f32)value; }
[[noinline]] global f64 double_precision(in f80 value) { return (f64)value; }
[[noinline]] global f80 negated(in f80 value) { return -value; }
[[noinline]] global f80 absolute(in f80 value) { return $::fabs(value); }
[[noinline]] global f80 sign_transfer(in f80 value, in f80 sign) { return $::copysign(value, sign); }
[[noinline]] global bool ordered_less(in f80 a, in f80 b) { return a < b; }
[[noinline]] global bool equal(in f80 a, in f80 b) { return a == b; }

global void clear_status();
global u16 status();

global const f80 tiny = 0x1p-16382f80;
global const f80 quantum = 0x1p-16445f80;
global const f80 quiet_nan = from_bits(0xffffu64, 0xc000000000012345u64);
global const f80 infinity = from_bits(0x7fffu64, 0x8000000000000000u64);

#if defined(FLUSH)
global const f80 expected_tiny = 0.0f80;
global const u32 expected_single = 0x80000000u32;
global const u64 expected_double = 0x8000000000000000u64;
#else
global const f80 expected_tiny = 0x1p-16383f80;
global const u32 expected_single = 0x80000001u32;
global const u64 expected_double = 0x8000000000000001u64;
#endif

$::static_assert(same(product(-tiny, 0.5f80), -expected_tiny), "signed tiny product");
$::static_assert(same(quotient(tiny, 2.0f80), expected_tiny), "tiny quotient");
$::static_assert(same(difference(0x1.8p-16382f80, tiny), expected_tiny), "tiny difference");
$::static_assert(same(sum(tiny, -0x1.8p-16382f80), -expected_tiny), "tiny sum");
$::static_assert(word(single(-0x1p-149f80)) == expected_single, "tiny conversion to f32");
$::static_assert(dword(double_precision(-0x1p-1074f80)) == expected_double, "tiny conversion to f64");
$::static_assert(same(sum(1.0f80, 0x1p-60f80), from_bits(0x3fffu64, 0x8000000000000008u64)),
                 "f80 addition keeps 64 significant bits");
$::static_assert(same(extended(0xffffffffffffffffu64), from_bits(0x403eu64, 0xffffffffffffffffu64)),
                 "integer conversion keeps 64 significant bits");
$::static_assert(same(root(2.0f80), from_bits(0x3fffu64, 0xb504f333f9de6484u64)), "f80 square root");
$::static_assert(same(absolute(quiet_nan), from_bits(0x7fffu64, 0xc000000000012345u64)) &&
                 same(negated(quantum), -quantum) &&
                 same(sign_transfer(infinity, -0.0f80), -infinity), "sign operations");
$::static_assert(!equal(quiet_nan, quiet_nan) &&
                 equal(0.0f80, -0.0f80) && ordered_less(quantum, infinity), "comparisons");

global u32 test_entry() {
    clear_status();
    const f80 rounded = $::runtime(product(-tiny, 0.5f80));
    const u16 flags = status() & 0x3fu16;
#if defined(FLUSH)
    if (flags != 0x30u16) return 1u32;
#else
    if (flags != 0u16) return 1u32;
#endif
    if (!same(rounded, -expected_tiny)) return 2u32;
    if (!same($::runtime(quotient(tiny, 2.0f80)), expected_tiny)) return 3u32;
    if (!same($::runtime(difference(0x1.8p-16382f80, tiny)), expected_tiny)) return 4u32;
    if (!same($::runtime(sum(tiny, -0x1.8p-16382f80)), -expected_tiny)) return 5u32;
    if (word($::runtime(single(-0x1p-149f80))) != expected_single) return 6u32;
    if (dword($::runtime(double_precision(-0x1p-1074f80))) != expected_double) return 7u32;
    if (!same($::runtime(sum(1.0f80, 0x1p-60f80)), $::eval(sum(1.0f80, 0x1p-60f80)))) return 8u32;
    if (!same($::runtime(extended(0xffffffffffffffffu64)), $::eval(extended(0xffffffffffffffffu64)))) return 9u32;
    if (!same($::runtime(root(2.0f80)), $::eval(root(2.0f80)))) return 10u32;
    if (!same($::runtime(absolute(quiet_nan)), $::eval(absolute(quiet_nan))) ||
        !same($::runtime(negated(quantum)), $::eval(negated(quantum))) ||
        !same($::runtime(sign_transfer(infinity, -0.0f80)), $::eval(sign_transfer(infinity, -0.0f80)))) return 11u32;
    if ($::runtime(equal(quiet_nan, quiet_nan)) ||
        !$::runtime(equal(0.0f80, -0.0f80)) ||
        !$::runtime(ordered_less(quantum, infinity))) return 12u32;
    if (!same($::runtime(product(quiet_nan, 1.0f80)), quiet_nan) ||
        !same($::runtime(product(infinity, -1.0f80)), -infinity) ||
        !same($::runtime(product(-0.0f80, 1.0f80)), -0.0f80)) return 13u32;
    return 0u32;
}
