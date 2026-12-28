// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct pair { u64 first; u64 last; };
struct quad { u64 a; u64 b; u64 c; u64 d; };
struct words { u32 a; u32 b; u32 c; };
struct floats { f32 a; f32 b; };
struct mixed { u32 tag; f64 payload; };
struct flags { u32 a : 5; u32 b : 9; u32 c; };
struct bytes { u8 a; u8 b; u8 c; };

global struct pair c_pair(u64 seed);
global struct words c_words(u32 seed);
global struct floats c_floats(f32 a, f32 b);
global struct mixed c_mixed(u32 tag, f64 payload);
global struct flags c_flags(u32 seed);
global struct bytes c_bytes(u32 seed);
global u64 c_digest(struct pair p);
global u32 c_digest_flags(struct flags f);
global f32 c_digest_floats(struct floats p);
global u32 c_digest_bytes(struct bytes p);
global u32 c_digest_shared(struct bytes first, struct bytes second);
global f64 c_digest_mixed(struct mixed p);
global void c_adjust(struct pair *p);

[[noinline]] global struct pair x_pair(u64 seed) {
    struct pair result;
    result.first = seed + 1u64;
    result.last = seed << 3u32;
    return result;
}

[[noinline]] global struct quad x_quad(u64 seed) {
    struct quad result;
    result.a = seed + 1u64;
    result.b = seed << 3u32;
    result.c = seed ^ 234u64;
    result.d = seed - 3u64;
    return result;
}

[[noinline]] global struct words x_words(u32 seed) {
    struct words result;
    result.a = seed + 1u32;
    result.b = seed << 3u32;
    result.c = seed ^ 234u32;
    return result;
}

[[noinline]] global struct floats x_floats(f32 a, f32 b) {
    struct floats result;
    result.a = a + 1.0f32;
    result.b = b - 2.0f32;
    return result;
}

[[noinline]] global struct mixed x_mixed(u32 tag, f64 payload) {
    struct mixed result;
    result.tag = tag ^ 0xf43u32;
    result.payload = payload * 2.0;
    return result;
}

[[noinline]] global struct flags x_flags(u32 seed) {
    struct flags result;
    result.a = seed >> 3u32;
    result.b = seed ^ 7u32;
    result.c = seed + 31u32;
    return result;
}

[[noinline]] global struct bytes x_bytes(u32 seed) {
    struct bytes result;
    result.a = (u8)seed;
    result.b = (u8)(seed >> 8u32);
    result.c = (u8)(seed >> 16u32);
    return result;
}

[[noinline]] global struct pair x_addressed(u64 seed) {
    struct pair result = {seed + 1u64, seed << 3u32};
    c_adjust(&result);
    return result;
}

[[noinline]] global struct pair x_volatile(u64 seed) {
    volatile struct pair result;
    result.first = seed + 1u64;
    result.last = seed << 3u32;
    return result;
}

[[noinline]] static struct pair private_pair(u64 seed) {
    struct pair result;
    result.first = seed + 3u64;
    result.last = seed << 2u32;
    return result;
}

[[noinline]] global u64 x_read_pair(u64 seed) {
    struct pair result = c_pair(seed);
    return result.first ^ result.last;
}

[[noinline]] global u64 x_read_last(u64 seed) {
    struct pair result = c_pair(seed);
    return result.last;
}

[[noinline]] global u64 x_digest(struct pair p) {
    return (p.first << 1u32) + p.last;
}

[[noinline]] global u32 x_digest_flags(struct flags f) {
    return f.a * 7u32 + f.b * 3u32 + f.c;
}

[[noinline]] global f32 x_digest_floats(struct floats p) {
    return p.a - p.b;
}

[[noinline]] global u32 x_digest_bytes(struct bytes p) {
    return (u32)p.a + 7u32 * (u32)p.b + 19u32 * (u32)p.c;
}

[[noinline]] global f64 x_digest_mixed(struct mixed p) {
    return p.payload - (f64)(p.tag & 127u32);
}

[[noinline]] global u64 x_send_pair(u64 seed) {
    struct pair p = {seed + 1u64, seed << 3u32};
    return c_digest(p);
}

[[noinline]] global f32 x_send_floats(f32 a, f32 b) {
    struct floats p = {a + 1.0f32, b - 2.0f32};
    return c_digest_floats(p);
}

[[noinline]] global f32 x_read_floats(f32 a, f32 b) {
    struct floats p = c_floats(a, b);
    return p.a - p.b;
}

[[noinline]] global u32 x_send_bytes(u8 a, u8 b, u8 c) {
    struct bytes p = {a, b, c};
    return c_digest_bytes(p);
}

[[noinline]] global u32 x_send_shared(u8 a, u8 b, u8 c) {
    struct bytes p = {a, b, c};
    return c_digest_shared(p, p);
}

[[noinline]] global f64 x_send_mixed(u32 tag, f64 payload) {
    struct mixed p = {tag + 1u32, payload * 2.0};
    return c_digest_mixed(p);
}

[[noinline]] global f32 x_forward_floats(f32 a, f32 b) {
    struct floats p = c_floats(a, b);
    return c_digest_floats(p);
}

// The call reads the destination before replacing it.
[[noinline]] static struct pair reversed(struct pair *old) {
    struct pair x = {old->last, old->first};
    return x;
}

[[noinline]] global u64 x_dispatch(struct pair *dst, u64 seed, u32 choice) {
    static const label paths[3] = {read, send, replace};
    goto paths[choice];
read:
    struct pair x = c_pair(seed);
    return x.last ^ x.first;
send:
    return c_digest(c_pair(seed));
replace:
    *dst = reversed(dst);
    return 0u64;
}

[[noinline]] global u64 x_guarded(struct pair *dst, u64 seed) {
    struct pair x = c_pair(seed);
    if (x.first == 1u64) goto failed;
    *dst = x;
    return c_digest(x);
failed:
    return x.last;
}

// At the return the call and the local meet in a record phi.
[[noinline]] global struct pair x_join(u64 seed) {
    struct pair x;
    if (seed & 1u64) x = c_pair(seed);
    else if (seed & 2u64) x = c_pair(seed + 3u64);
    else { x.first = 3u64; x.last = 111u64; }
    return x;
}

[[abi("x"), noinline]] static struct pair both(out struct pair copy, u64 seed) {
    copy = c_pair(seed + 1u64);
    return c_pair(seed);
}

[[noinline]] static struct pair add_old(struct pair value, u64 old) {
    value.first += old;
    return value;
}

global u32 drive_cross(u32 seed) {
    const u64 wide = 0x89abcdef00100000u64 | (u64)seed;
    struct words words = c_words(seed);
    if (words.a != seed + 1u32 || words.b != seed << 3u32 || words.c != (seed ^ 234u32)) return 1u32;
    struct floats floats = c_floats(4.5f32, -2.25f32);
    if (floats.a != 5.5f32 || floats.b != -4.25f32) return 2u32;
    struct mixed mixed = c_mixed(seed, -4.125);
    if (mixed.tag != (seed ^ 0xf43u32) || mixed.payload != -8.25) return 3u32;
    struct flags flags = c_flags(seed);
    if (flags.a != ((seed >> 3u32) & 31u32) ||
        flags.b != ((seed ^ 7u32) & 511u32) || flags.c != seed + 31u32) return 4u32;
    struct bytes bytes = c_bytes(seed);
    if (bytes.a != (u8)seed || bytes.b != (u8)(seed >> 8u32) || bytes.c != (u8)(seed >> 16u32)) return 5u32;
    if (x_read_pair(wide) != ((wide + 1u64) ^ (wide << 3u32))) return 6u32;
    if (x_read_last(wide) != (wide << 3u32)) return 7u32;
    struct pair private_result = private_pair(wide);
    if (c_digest(private_result) != (((wide + 3u64) << 1u32) + (wide << 2u32))) return 8u32;
    struct flags narrow;
    narrow.a = seed >> 3u32;
    narrow.b = seed ^ 7u32;
    narrow.c = seed + 31u32;
    if (c_digest_flags(narrow) != ((seed >> 3u32) & 31u32) * 7u32 +
        ((seed ^ 7u32) & 511u32) * 3u32 + seed + 31u32) return 9u32;
    if (x_send_floats(4.5f32, -2.25f32) != 9.75f32 ||
        x_read_floats(4.5f32, -2.25f32) != 9.75f32 ||
        x_forward_floats(4.5f32, -2.25f32) != 9.75f32) return 10u32;
    if (x_send_bytes(0xe1u8, 0x92u8, 0xe7u8) != 5636u32 ||
        x_send_shared(0xe1u8, 0x92u8, 0xe7u8) != 22544u32) return 22u32;
    if (x_send_mixed(38u32, -2.25) != -43.5) return 23u32;
    if (x_send_pair(wide) != ((wide + 1u64) << 1u32) + (wide << 3u32)) return 25u32;
    struct pair dst = {11u64, 29u64};
    if (x_dispatch(&dst, wide, 0) != ((wide + 1u64) ^ (wide << 3u32)) ||
        x_dispatch(&dst, wide, 1) != ((wide + 1u64) << 1u32) + (wide << 3u32) ||
        x_dispatch(&dst, wide, 2) || dst.first != 29u64 || dst.last != 11u64) return 26u32;
    if (x_guarded(&dst, 0u64) || dst.first != 29u64 || dst.last != 11u64 ||
        x_guarded(&dst, wide) != ((wide + 1u64) << 1u32) + (wide << 3u32) ||
        dst.first != wide + 1u64 || dst.last != wide << 3u32) return 27u32;
    dst = x_join(2u64);
    if (dst.first != 6u64 || dst.last != 40u64) return 28u32;
    dst = x_join(0u64);
    if (dst.first != 3u64 || dst.last != 111u64) return 29u32;
    dst = add_old(c_pair(5u64), dst.last);
    if (dst.first != 117u64 || dst.last != 40u64) return 30u32;
    struct pair second = both(dst, 5u64);
    if (dst.first != 7u64 || dst.last != 48u64 ||
        second.first != 6u64 || second.last != 40u64) return 31u32;
    return 0u32;
}
