/* Copyright (C) 2026 Cross contributors
   SPDX-License-Identifier: GPL-3.0-or-later */

#ifdef RECORD_WIN64
# define ABI __attribute__((ms_abi))
#else
# define ABI
#endif

typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned char u8;

struct pair { u64 first, last; };
struct quad { u64 a, b, c, d; };
struct words { u32 a, b, c; };
struct floats { float a, b; };
struct mixed { u32 tag; double payload; };
struct flags { u32 a : 5, b : 9, c; };
struct bytes { u8 a, b, c; };

ABI struct pair x_pair(u64);
ABI struct quad x_quad(u64);
ABI struct words x_words(u32);
ABI struct floats x_floats(float, float);
ABI struct mixed x_mixed(u32, double);
ABI struct flags x_flags(u32);
ABI struct bytes x_bytes(u32);
ABI struct pair x_addressed(u64);
ABI struct pair x_volatile(u64);
ABI u64 x_digest(struct pair);
ABI u32 x_digest_flags(struct flags);
ABI float x_digest_floats(struct floats);
ABI u32 x_digest_bytes(struct bytes);
ABI double x_digest_mixed(struct mixed);
ABI u32 drive_cross(u32);

ABI struct pair c_pair(u64 seed) {
    struct pair result = {seed + 1, seed << 3};
    return result;
}

ABI struct quad c_quad(u64 seed) {
    struct quad result = {seed + 1, seed << 3, seed ^ 234, seed - 3};
    return result;
}

ABI struct words c_words(u32 seed) {
    struct words result = {seed + 1, seed << 3, seed ^ 234};
    return result;
}

ABI struct floats c_floats(float a, float b) {
    struct floats result = {a + 1.0f, b - 2.0f};
    return result;
}

ABI struct mixed c_mixed(u32 tag, double payload) {
    struct mixed result = {tag ^ 0xf43, payload * 2.0};
    return result;
}

ABI struct flags c_flags(u32 seed) {
    struct flags result = {seed >> 3, seed ^ 7, seed + 31};
    return result;
}

ABI struct bytes c_bytes(u32 seed) {
    struct bytes result = {(u8)seed, (u8)(seed >> 8), (u8)(seed >> 16)};
    return result;
}

ABI u64 c_digest(struct pair p) {
    return (p.first << 1) + p.last;
}

ABI u32 c_digest_flags(struct flags f) {
    return f.a * 7 + f.b * 3 + f.c;
}

ABI __attribute__((noinline)) float c_digest_floats(struct floats p) {
    return p.a - p.b;
}

ABI __attribute__((noinline)) u32 c_digest_bytes(struct bytes p) {
    return (u32)p.a + 7 * (u32)p.b + 19 * (u32)p.c;
}

ABI __attribute__((noinline)) u32 c_digest_shared(struct bytes first, struct bytes second) {
    return c_digest_bytes(first) + 3 * c_digest_bytes(second);
}

ABI __attribute__((noinline)) double c_digest_mixed(struct mixed p) {
    return p.payload - (double)(p.tag & 127);
}

ABI u64 c_send_pair(u64 seed) {
    const struct pair p = {seed + 1, seed << 3};
    return x_digest(p);
}

ABI float c_send_floats(float a, float b) {
    struct floats p = {a + 1.0f, b - 2.0f};
    return c_digest_floats(p);
}

ABI float c_read_floats(float a, float b) {
    struct floats p = x_floats(a, b);
    return p.a - p.b;
}

ABI u32 c_send_bytes(u8 a, u8 b, u8 c) {
    struct bytes p = {a, b, c};
    return c_digest_bytes(p);
}

ABI u32 c_send_shared(u8 a, u8 b, u8 c) {
    struct bytes p = {a, b, c};
    return c_digest_shared(p, p);
}

ABI double c_send_mixed(u32 tag, double payload) {
    struct mixed p = {tag + 1, payload * 2.0};
    return c_digest_mixed(p);
}

ABI float c_forward_floats(float a, float b) {
    struct floats p = x_floats(a, b);
    return c_digest_floats(p);
}

ABI void c_adjust(struct pair *p) {
    p->last += 42;
}

ABI u64 c_read_pair(u64 seed) {
    struct pair result = x_pair(seed);
    return result.first ^ result.last;
}

ABI u64 c_read_last(u64 seed) {
    struct pair result = x_pair(seed);
    return result.last;
}

static volatile u32 input = 0x87654321;

int test_entry(void) {
    const u32 seed = input;
    const u64 wide = 0x89abcdef00100000ULL | seed;
    struct pair pair = x_pair(wide);
    if (pair.first != wide + 1 || pair.last != wide << 3) return 11;
    if (x_digest(pair) != ((wide + 1) << 1) + (wide << 3)) return 12;
    struct quad quad = x_quad(wide);
    if (quad.a != wide + 1 || quad.b != wide << 3 || quad.c != (wide ^ 234) || quad.d != wide - 3)
        return 13;
    struct words words = x_words(seed);
    if (words.a != seed + 1 || words.b != seed << 3 || words.c != (seed ^ 234)) return 14;
    struct floats floats = x_floats(4.5f, -2.25f);
    if (floats.a != 5.5f || floats.b != -4.25f) return 15;
    struct mixed mixed = x_mixed(seed, -4.125);
    if (mixed.tag != (seed ^ 0xf43) || mixed.payload != -8.25) return 16;
    struct flags flags = x_flags(seed);
    if (flags.a != ((seed >> 3) & 31) || flags.b != ((seed ^ 7) & 511) || flags.c != seed + 31)
        return 17;
    if (x_digest_flags(flags) != c_digest_flags(flags)) return 21;
    struct bytes bytes = x_bytes(seed);
    if (bytes.a != (u8)seed || bytes.b != (u8)(seed >> 8) || bytes.c != (u8)(seed >> 16)) return 18;
    pair = x_addressed(wide);
    if (pair.first != wide + 1 || pair.last != (wide << 3) + 42) return 19;
    pair = x_volatile(wide);
    if (pair.first != wide + 1 || pair.last != wide << 3) return 20;
    if (x_digest_floats(floats) != 9.75f || x_digest_bytes(bytes) != c_digest_bytes(bytes) ||
        x_digest_mixed(mixed) != c_digest_mixed(mixed)) return 24;
    return drive_cross(seed);
}

#ifdef RECORD_NATIVE_MAIN
int main(void) { return test_entry(); }
#endif

#ifdef __aarch64__
int test_main(void) { return test_entry(); }
#endif
