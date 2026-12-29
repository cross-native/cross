// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The bridge is above the O2 callee limit and the mix call grows it too
// much outside a loop. Called-once inlining brings the mix call to the loop.
global u32 mix(in u32 x, in u32 salt) {
    x ^= salt;
    x += x << 5u32;
    x ^= x >> 7u32;
    x += x << 3u32;
    x ^= x >> 11u32;
    x ^= x >> 17u32;
    x += salt;
    return x ^ (x << 13u32);
}

[[noinline]] global u32 boundary(in u32 x) { return x ^ 19u32; }

[[link_name("bridge")]]
static u32 bridge(in u32 x, in u32 salt) {
    x ^= x >> 5u32;
    x += x << 6u32;
    x ^= x >> 7u32;
    x += x << 8u32;
    x ^= x >> 9u32;
    x += x << 10u32;
    x ^= x >> 11u32;
    x += x << 12u32;
    x ^= x >> 13u32;
    x += x << 14u32;
    x ^= x >> 15u32;
    x += x << 16u32;
    x ^= x >> 17u32;
    x += x << 18u32;
    x ^= x >> 19u32;
    x += x << 20u32;
    x ^= x >> 21u32;
    x += x << 22u32;
    return mix(x, salt) ^ boundary(x);
}

[[noinline]] global u32 loop_entry(in u32 x, in u32 count) {
    for (u32 step = 0u32; step < count; step += 1u32)
        x = bridge(x, step);
    return x;
}

[[link_name("straight_bridge")]]
static u32 straight_bridge(in u32 x, in u32 salt) {
    return mix(x, salt) ^ boundary(x);
}

[[noinline]] global u32 straight_entry(in u32 x, in u32 salt) {
    return straight_bridge(x, salt);
}

[[always_inline, link_name("required_bridge")]]
static u32 required_bridge(in u32 x, in u32 salt) { return mix(x, salt); }

[[noinline]] global u32 required_entry(in u32 x, in u32 salt) {
    return required_bridge(x, salt);
}

global u32 recur_entry(in u32 n) {
    if (n == 0u32) return 1u32;
    return recur_entry(n - 1u32) + boundary(n);
}

// The helper alone takes the address. Inlining exposes all updates
// to scalar replacement and memory forwarding.
global void advance(in u32 *state, in u32 n) {
    *state = *state * 5u32 + n;
}

[[noinline]]
global u32 roll(in u32 seed, in u32 n) {
    u32 state = seed;
    for (u32 i = 0; i < n; ++i)
        advance(&state, i);
    return state;
}

global u32 increment(in u32 x) { return x + 1u32; }
global u32 triple(in u32 x) { return x * 3u32; }

typedef u32 (*Transform)(in u32);
[[always_inline]] static u32 decide(in u32 x, in u32 kind) {
    if (kind == 0u32) return increment(x);
    Transform f = kind == 1u32 ? triple : increment;
    return f(x);
}

[[noinline]] global u32 chosen(in u32 x) { return decide(x, (u32)1); }
[[noinline]] global u32 varied(in u32 x, in u32 kind) { return decide(x, kind); }

struct Components { f32 a, b, c, d; };

[[link_name("add_components")]]
static inline struct Components add_components(struct Components x, struct Components y) {
    return (struct Components){x.a + y.a, x.b + y.b, x.c + y.c, x.d + y.d};
}

[[noinline]] global f32 accumulate(struct Components x, struct Components step) {
    // Even four operations per call exhaust the ordinary size budget.
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    x = add_components(x, step);
    return x.a + x.b + x.c + x.d;
}

struct Item { u64 payload; i64 tag; };

[[link_name("matches")]]
static inline i32 matches(struct Item v) {
    return !!((i32)v.tag == 6);
}

[[noinline]] global i32 test_tags(struct Item x, struct Item y) {
    i32 sum = 0;
    sum += matches(x) + 2 * matches(y);
    sum += matches(x) + 2 * matches(y);
    sum += matches(x) + 2 * matches(y);
    sum += matches(x) + 2 * matches(y);
    sum += matches(x) + 2 * matches(y);
    sum += matches(x) + 2 * matches(y);
    return sum;
}

struct Complex { f32 re, im; };

[[link_name("product")]]
static inline struct Complex product(struct Complex a, struct Complex b) {
    return (struct Complex){a.re * b.re - a.im * b.im, a.im * b.re + a.re * b.im};
}

[[noinline]] global f32 test_product(struct Complex a, struct Complex b) {
    struct Complex c = product(a, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    c = product(c, b);
    return product(c, b).im;
}

global u32 test_entry() {
    if (loop_entry($::runtime(21u32), $::runtime(9u32)) != 2284032787u32) return 1u32;
    if (straight_entry($::runtime(21u32), $::runtime(10u32)) != 75031488u32) return 2u32;
    if (required_entry($::runtime(21u32), $::runtime(10u32)) != 75031494u32) return 3u32;
    if (recur_entry($::runtime(5u32)) != 97u32) return 4u32;
    if (roll($::runtime(2u32), $::runtime(0u32)) != 2u32) return 5u32;
    if (roll($::runtime(2u32), $::runtime(4u32)) != 1288u32) return 6u32;
    if (chosen($::runtime(7u32)) != 21u32) return 7u32;
    if (varied(7u32, $::runtime(0u32)) != 8u32 ||
        varied(7u32, $::runtime(1u32)) != 21u32 ||
        varied(7u32, $::runtime(2u32)) != 8u32) return 8u32;
    struct Components x = {1, 2, 3, 4};
    struct Components step = {$::runtime(2.0f32), 1, 1, -1};
    if (accumulate(x, step) != 46.0f32) return 9u32;
    struct Complex a = {3, 4};
    struct Complex b = {0, 1};
    if (test_product(a, b) != -3) return 10u32;
    struct Item hit = {100, 6};
    struct Item miss = {200, 5};
    if (test_tags(hit, miss) != 6 || test_tags(miss, hit) != 12) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
