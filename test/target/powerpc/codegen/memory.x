// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Header { u8 tag; u8 length[4]; u16 kind; };
union Word { f32 real; u32 bits; };

global volatile u32 port = 0x01020304u32;
global volatile u16 half_port = 0x0506u16;
global u32 word = 0xa1b2c3d4u32;

[[noinline]] global u32 load_word(in const u32 *p) { return $::bswap(*p); }
[[noinline]] global i32 load_half(in const i16 *p) { return $::bswap(*p); }
[[noinline]] global u32 load_at(in const u32 *p, i32 n) { return $::bswap(p[n]); }
[[noinline]] global u32 half_at(in const u16 *p, u32 n) { return $::bswap(p[n]); }
[[noinline]] global void store_word(u32 *p, u32 x) { *p = $::bswap(x); }
[[noinline]] global void narrow_sum(u8 *p, u16 *q, i32 a, i32 b) {
    *p = (u8)((a + b) & 255);
    *q = (u16)((a - b) & 65535);
}
[[noinline]] global void masked_sum(u8 *p, i32 a, i32 b) { *p = (u8)((a + b) & 127); }
[[noinline]] global void store_half(u16 *p, u32 x) { *p = $::bswap((u16)x); }
[[noinline]] global void store_at(u32 *p, u32 n, u32 x) { p[n] = $::bswap(x); }
[[noinline]] global u32 swap_word(u32 x) { return $::bswap(x) + 1u32; }
[[noinline]] global u32 swap_half(u16 x) { return (u32)$::bswap(x) + 1u32; }
[[noinline]] global u64 swap_double(u64 x) { return $::bswap(x); }
[[noinline]] global u64 load_double(in const u64 *p) { return $::bswap(*p); }
[[noinline]] global void store_double(u64 *p, u64 x) { *p = $::bswap(x); }

[[noinline]] global u32 ports() {
    port = $::bswap(port);
    half_port = $::bswap(half_port);
    return $::bswap(port) + $::bswap(half_port) + $::bswap(word);
}

// The loaded value has another reader, and memory changes before the swap.
[[noinline]] global u32 both(u32 *p, u32 *q) {
    const u32 x = *p;
    *q = 5u32;
    return x ^ $::bswap(x);
}
[[noinline]] global u32 before_store(in const u32 *p, u32 *q) {
    const u32 x = *p;
    *q = 0u32;
    return $::bswap(x);
}

// Floating values keep their bytes apart from their registers.
[[noinline]] global f32 read_real(u32 *p) {
    union Word x;
    x.bits = *p;
    return x.real;
}
[[noinline]] global void write_real(u32 *p, f32 value) {
    union Word x;
    x.real = value;
    *p = x.bits;
}
[[packed]] struct PackedReal { u8 pad; u32 bits; };
[[noinline]] global f32 exchange_real(struct PackedReal *p, f32 value) {
    union Word old, replacement;
    old.bits = p->bits;
    replacement.real = value;
    p->bits = replacement.bits;
    return old.real;
}
[[noinline]] global f32 swapped_real(in const u32 *p) {
    union Word x;
    x.bits = $::bswap(*p);
    return x.real;
}
[[noinline]] global u32 bits_of_real(in const f32 *p) {
    union Word x;
    x.real = *p;
    return $::bswap(x.bits);
}
[[noinline]] global void store_real(u32 *p, f32 value) {
    union Word x;
    x.real = value;
    *p = $::bswap(x.bits);
}

// Little-endian fields read and written byte by byte.
[[noinline]] global u32 length_of(in const struct Header *p) {
    return (u32)p->length[0] | (u32)p->length[1] << 8 | (u32)p->length[2] << 16 | (u32)p->length[3] << 24;
}
[[noinline]] global void set_length(struct Header *p, u32 x) {
    p->length[0] = (u8)x;
    p->length[1] = (u8)(x >> 8);
    p->length[2] = (u8)(x >> 16);
    p->length[3] = (u8)(x >> 24);
}

[[noinline]] global i32 sum_halves(in const i16 *p, u32 n) {
    i32 sum = 0;
    for (u32 i = 0u32; i < n; ++i) sum += p[i];
    return sum;
}
[[noinline]] global i32 dot_halves(in const i16 *a, in const i16 *b, u32 n) {
    i32 sum = 0;
    for (u32 i = 0u32; i < n; ++i) sum += (i32)a[i] * b[i];
    return sum;
}
// Both the extended and the plain value.
[[noinline]] global u32 extended(in const u16 *p) {
    const u16 x = *p;
    return (u32)(i32)(i16)x ^ x;
}

[[noinline]] global u32 swap_all(u32 *to, in const u32 *from, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        to[i] = $::bswap(from[i]);
        sum += from[i];
    }
    return sum;
}

// A store followed by a pointer increment. The final value leaves
// the loop, including when its entry test rejects the first pass.
[[noinline]] global u8 *duplicate(u8 *to, in const u8 *from, u32 n) {
    if (n) do { *to++ = *from++; } while (--n);
    return to;
}

// Pointers step ahead of the first access that every pass makes.
[[noinline]] global void clamp(i32 *p, u32 n, i32 limit) {
    for (u32 i = 0u32; i < n; ++i) if (p[i] > limit) p[i] = limit;
}
[[noinline]] global u32 merge(u32 *to, in const u32 *a, in const u32 *b, u32 n) {
    u32 taken = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        if ((i & 1u32) != 0u32) {
            to[i] = a[i];
            ++taken;
        } else if (b[i] != 0u32) to[i] = b[i];
    }
    return taken;
}
[[noinline]] global u32 pairs(in const u32 *p, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        if (p[2u32 * i] == 0u32) continue;
        sum = sum * 3u32 + p[2u32 * i + 1u32];
        if (sum > 1000u32) break;
    }
    return sum;
}

// A loop between the condition and the end of the pass.
[[noinline]] global u32 odd_places(u8 *to, in const u32 *from, u32 n) {
    u32 ones = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        if ((from[i] & 1u32) != 0u32) to[i] = (u8)(to[i] + 1u8);
        for (u32 rest = from[i]; rest != 0u32; rest >>= 1) ones += rest & 1u32;
    }
    return ones;
}

// Exercise the first word beyond each end of the signed displacement range.
static u32 distant[16386];
[[noinline]] global u32 far_read(in const u32 *p) { return p[8192]; }
[[noinline]] global void far_write(u32 *p, u32 x) { p[-8193] = x; }

struct Buffer { u8 prefix[32769]; u8 data[65536]; };
static struct Buffer buffer;
[[noinline]] global u8 *last_byte(struct Buffer *p) { return p->data + 65535; }
[[noinline]] global u8 read_last(in const struct Buffer *p) { return p->data[65535]; }

[[noinline]] global u8 *bounds(struct Buffer *p, u8 **first) {
    *first = p->data;
    return p->data + 65536;
}

[[noinline]] global u32 expand(u8 *to, u8 *end, in const u32 *p, u32 n) {
    u32 left = 0;
    for (u32 i = 0; i < n; i++) {
        u32 k = p[i];
        if (k < 256u32) {
            left += k;
            while (left >= 8u32) {
                if (to < end) *to++ = (u8)k;
                left -= 8u32;
            }
        } else {
            left = 0;
        }
    }
    return left;
}

global i32 test() {
    u8 bytes[16];
    for (u32 i = 0u32; i < 16u32; ++i) bytes[i] = (u8)(0xf1u32 + i);
    for (u32 i = 0u32; i < 4u32; ++i) {
        const u32 *p = (const u32 *)(bytes + i);
        const u32 expected = 0xf4f3f2f1u32 + 0x01010101u32 * i;
        if (load_word(p) != expected || load_at(p - 1, 1) != expected || before_store(p, &word) != expected) return 1;
        word = 0xa1b2c3d4u32;
        if (half_at((const u16 *)p - 3, 3u32) != (expected & 0xffffu32)) return 2;
        if (load_half((const i16 *)p) != (i32)expected << 16 >> 16) return 3;
        if (bits_of_real((const f32 *)p) != expected) return 4;
        if (load_double((const u64 *)p) != 0xf8f7f6f5f4f3f2f1u64 + 0x0101010101010101u64 * i) return 5;
    }
    if (swap_word(0x01020304u32) != 0x04030202u32 || swap_half(0xff01u16) != 0x200u32) return 6;
    if (swap_double(0x0102030405060708u64) != 0x0807060504030201u64) return 7;
    if (ports() != 0x01020304u32 + 0x0506u32 + 0xd4c3b2a1u32 || port != 0x04030201u32 || half_port != 0x0605u16)
        return 8;
    u32 words[8];
    for (u32 i = 0u32; i < 8u32; ++i) words[i] = i * 0x01020304u32;
    if (both(words + 1, words + 1) != 0x05010105u32 || words[1] != 5u32) return 9;
    words[1] = 0x01020304u32;
    store_word(words, 0x11223344u32);
    store_half((u16 *)(words + 2), 0x9988aabbu32);
    store_at(words, 3u32, 0x55667788u32);
    if (words[0] != 0x44332211u32 || words[2] != 0xbbaa0608u32 || words[3] != 0x88776655u32) return 10;
    store_double((u64 *)(words + 4), 0x0102030405060708u64);
    if (words[4] != 0x08070605u32 || words[5] != 0x04030201u32) return 11;
    words[6] = 0x0000803fu32;
    if (swapped_real(words + 6) != 1.0f32) return 12;
    write_real(words + 7, -0.0f32);
    if (words[7] != 0x80000000u32 || read_real(words + 7) != 0.0f32) return 33;
    struct PackedReal packed = { 5, 0xc0000000u32 };
    if (exchange_real(&packed, 1.5f32) != -2.0f32 || packed.bits != 0x3fc00000u32 || packed.pad != 5) return 34;
    words[7] = packed.bits;
    if (read_real(words + 7) != 1.5f32) return 35;
    store_real(words + 7, -2.0f32);
    if (words[7] != 0x000000c0u32) return 13;
    struct Header header = {1u8, {0x78u8, 0x56u8, 0x34u8, 0x12u8}, 9u16};
    if (length_of(&header) != 0x12345678u32) return 14;
    set_length(&header, 0xcafe1234u32);
    if (length_of(&header) != 0xcafe1234u32 || header.length[0] != 0x34u8 || header.tag != 1u8 || header.kind != 9u16)
        return 15;
    i16 halves[5] = {-1i16, 2i16, (i16)-32768, 32767i16, 7i16};
    if (sum_halves(halves, 5u32) != 7 || dot_halves(halves, halves, 5u32) != 2147418167) return 16;
    if (extended((const u16 *)halves) != 0xffff0000u32 || extended((const u16 *)halves + 1) != 0u32) return 17;
    u32 swapped[8];
    if (swap_all(swapped, words, 4u32) != words[0] + words[1] + words[2] + words[3]) return 18;
    for (u32 i = 0u32; i < 4u32; ++i) if ($::bswap(swapped[i]) != words[i]) return 19;
    if (swap_all(words, words, 4u32) == 0u32 || words[1] != swapped[1] || words[3] != swapped[3]) return 20;
    i32 limits[6] = {4, 9, -3, 7, 8, 7};
    clamp(limits, 6u32, 7);
    if (limits[0] != 4 || limits[1] != 7 || limits[2] != -3 || limits[3] != 7 || limits[4] != 7 || limits[5] != 7)
        return 21;
    u32 left[6] = {1u32, 2u32, 3u32, 4u32, 5u32, 6u32}, right[6] = {10u32, 0u32, 0u32, 0u32, 50u32, 0u32};
    u32 merged[6] = {0u32, 0u32, 77u32};
    if (merge(merged, left, right, 6u32) != 3u32 || merged[0] != 10u32 || merged[1] != 2u32 || merged[2] != 77u32 ||
        merged[3] != 4u32 || merged[4] != 50u32 || merged[5] != 6u32) return 22;
    // The written row feeds later passes.
    if (merge(left + 1, left, left, 5u32) != 2u32 || left[1] != 1u32 || left[2] != 1u32 || left[5] != 1u32) return 23;
    if (pairs(right, 3u32) != 0u32 || pairs(left, 3u32) != 13u32) return 24;
    u8 copy[6] = { 7, 8 };
    if (duplicate(copy + 1, copy, 0) != copy + 1 || copy[1] != 8) return 36;
    if (duplicate(copy + 1, copy, 4) != copy + 5 || copy[4] != 7 || copy[5]) return 37;
    u8 marks[6] = {};
    if (odd_places(marks, merged, 6u32) != 13u32) return 25;
    if (marks[0] != 0u8 || marks[1] != 0u8 || marks[2] != 1u8 || marks[3] != 0u8 || marks[4] != 0u8) return 26;
    far_write(distant + 16385, 0x1234abcdu32);
    if (far_read(distant) != 0x1234abcdu32 || distant[8192] != 0x1234abcdu32) return 27;
    u8 byte = 0;
    u16 half = 0;
    narrow_sum(&byte, &half, 0x1234fe, 3);
    if (byte != 1 || half != 0x34fb) return 28;
    masked_sum(&byte, 125, 4);
    if (byte != 1) return 29;
    *last_byte(&buffer) = 61u8;
    if (read_last(&buffer) != 61u8 || ((u8 *)&buffer)[98304] != 61u8) return 30;
    u8 *first;
    if (bounds(&buffer, &first) != buffer.data + 65536 || first != buffer.data) return 32;
    u32 runs[] = {3, 6, 24, 256, 5};
    u8 expanded[4] = {};
    if (expand(expanded, expanded + 3, runs, 5) != 5 || expanded[0] != 6 || expanded[1] != 24 ||
        expanded[2] != 24 || expanded[3] != 0) return 31;
    return 0;
}
