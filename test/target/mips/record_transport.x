// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records through the ABIs of test/model/record_transport.y and eabi32 on
// MIPS: passed by reference to a callee that copies them or that owns the
// caller's copy, small records in t0 and t1, records split between t0, t1,
// and the stack, and record results through a hidden pointer. Each callee
// changes its parameter and the argument's source, which neither may see
// through the other.
// record_transport_entry returns 1 when every check holds, and otherwise
// the number of the first that fails.

struct w8 { u32 a; u32 b; };
struct w12 { u8 v[12]; };
struct w24 { u32 v[6]; };
struct w64 { u32 v[16]; };

[[noinline]] static u32 digest(in const u32 *v, in u32 count) {
    u32 h = 7u32;
    for (u32 i = 0u32; i < count; ++i) h = h * 31u32 + v[i] + i;
    return h;
}

[[noinline]] static void fill64(in struct w64 *r, in u32 seed) {
    for (u32 i = 0u32; i < 16u32; ++i) r->v[i] = seed * 100u32 + i;
}

global struct w64 *source;

[[abi("mips_ref_callee"), noinline]] static u32 ref_callee(in struct w64 r, in u32 k) {
    source->v[1] = 9999u32;
    r.v[0] += k;
    return digest(r.v, 16u32);
}

[[abi("mips_ref_caller"), noinline]] static u32 ref_caller(in struct w64 r, in u32 k) {
    source->v[1] = 8888u32;
    r.v[0] += k;
    return digest(r.v, 16u32);
}

[[abi("eabi32"), noinline]] static u32 eabi_callee(in struct w64 r, in u32 k) {
    source->v[1] = 7777u32;
    r.v[0] += k;
    return digest(r.v, 16u32);
}

[[abi("mips_ref_callee"), noinline]] static u32 registers(in struct w8 r, in struct w8 s, in u32 k) {
    return r.a * 1000u32 + r.b * 100u32 + s.a * 10u32 + s.b + k;
}

[[abi("mips_ref_callee"), noinline]] static u32 bytes(in struct w12 r) {
    u32 h = 3u32;
    for (u32 i = 0u32; i < 12u32; ++i) h = h * 5u32 + r.v[i];
    return h;
}

[[abi("mips_partial"), noinline]] static u32 partial(in struct w24 r, in struct w8 s) {
    r.v[5] += 1u32;
    return digest(r.v, 6u32) + s.a * 3u32 + s.b;
}

[[abi("mips_ref_callee"), noinline]] static struct w64 made(in u32 seed) {
    struct w64 r;
    for (u32 i = 0u32; i < 16u32; ++i) r.v[i] = seed + i;
    return r;
}

[[abi("mips_ref_caller"), noinline]] static struct w64 copied(in const struct w64 *p) { return *p; }

[[abi("eabi32"), noinline]] static struct w64 eabi_made(in u32 seed) {
    return (struct w64){ .v = { seed, [15] = seed + 15u32 } };
}

[[noinline]] static u32 pass_callee(in struct w64 *p) { return ref_callee(*p, 3u32); }
[[noinline]] static u32 pass_caller(in struct w64 *p) { return ref_caller(*p, 4u32); }
[[noinline]] static u32 pass_eabi(in struct w64 *p) { return eabi_callee(*p, 5u32); }
[[noinline]] static u32 pass_registers(in const struct w8 *r, in const struct w8 *s) {
    return registers(*r, *s, 7u32);
}
[[noinline]] static u32 pass_bytes(in const struct w12 *r) { return bytes(*r); }
[[noinline]] static u32 pass_partial(in const struct w24 *r, in const struct w8 *s) {
    return partial(*r, *s);
}

global struct w64 global64;

[[noinline]] static u32 pass_global() { return ref_callee(global64, 1u32); }
[[noinline]] static u32 nested(in u32 seed) { return ref_callee(made(seed), 0u32); }

typedef u32 v2u [[vector_size(8)]];
typedef u32 v4u [[vector_size(16)]];
union lanes2 { v2u vector; u32 lanes[2]; };
union lanes4 { v4u vector; u32 lanes[4]; };
[[abi("mips_ref_callee"), noinline]] static v2u direct_vector(v2u value) { return value; }
[[abi("mips_ref_callee"), noinline]] static v4u indirect_vector(v4u value) { return value; }

[[link_name("record_transport_entry")]]
global i32 record_transport_entry() {
    union lanes2 small;
    small.lanes[0] = 901u32; small.lanes[1] = 47u32;
    small.vector = direct_vector(small.vector);
    if (small.lanes[0] != 901u32 || small.lanes[1] != 47u32) return 24;
    union lanes4 large;
    large.lanes[0] = 15u32; large.lanes[1] = 31u32; large.lanes[2] = 71u32; large.lanes[3] = 149u32;
    large.vector = indirect_vector(large.vector);
    if (large.lanes[0] != 15u32 || large.lanes[1] != 31u32 ||
        large.lanes[2] != 71u32 || large.lanes[3] != 149u32) return 25;
    struct w64 r;
    fill64(&r, 2u32);
    struct w64 expect = r;
    expect.v[0] += 3u32;
    source = &r;
    if (pass_callee(&r) != digest(expect.v, 16u32)) return 10;
    if (r.v[0] != 200u32 || r.v[1] != 9999u32) return 11;
    fill64(&r, 2u32);
    expect = r;
    expect.v[0] += 4u32;
    if (pass_caller(&r) != digest(expect.v, 16u32)) return 12;
    if (r.v[0] != 200u32 || r.v[1] != 8888u32) return 13;
    fill64(&r, 2u32);
    expect = r;
    expect.v[0] += 5u32;
    if (pass_eabi(&r) != digest(expect.v, 16u32)) return 14;
    if (r.v[0] != 200u32 || r.v[1] != 7777u32) return 15;
    fill64(&global64, 4u32);
    expect = global64;
    expect.v[0] += 1u32;
    source = &global64;
    if (pass_global() != digest(expect.v, 16u32)) return 16;
    if (global64.v[0] != 400u32 || global64.v[1] != 9999u32) return 17;
    struct w8 a = { 1u32, 2u32 };
    struct w8 b = { 3u32, 4u32 };
    if (pass_registers(&a, &b) != 1234u32 + 7u32) return 18;
    struct w12 c;
    u32 h = 3u32;
    for (u32 i = 0u32; i < 12u32; ++i) {
        c.v[i] = (u8)(i * 7u32 + 2u32);
        h = h * 5u32 + c.v[i];
    }
    if (pass_bytes(&c) != h) return 19;
    struct w24 d = { { 1u32, 2u32, 3u32, 4u32, 5u32, 6u32 } };
    struct w24 bumped = d;
    bumped.v[5] += 1u32;
    if (pass_partial(&d, &b) != digest(bumped.v, 6u32) + 13u32 || d.v[5] != 6u32) return 20;
    struct w64 m = made(10u32);
    if (m.v[0] != 10u32 || m.v[15] != 25u32) return 21;
    m = copied(&r);
    if (digest(m.v, 16u32) != digest(r.v, 16u32)) return 22;
    m = eabi_made(30u32);
    if (m.v[0] != 30u32 || m.v[1] != 0u32 || m.v[15] != 45u32) return 23;
    struct w64 n;
    for (u32 i = 0u32; i < 16u32; ++i) n.v[i] = 7u32 + i;
    const u32 expect_n = digest(n.v, 16u32);
    source = &n;
    if (nested(7u32) != expect_n || n.v[1] != 9999u32) return 24;
    return 1;
}
