// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records through the ABIs of test/model/record_transport.y on x86-64:
// passed by reference to a callee that copies them or that owns the
// caller's copy, small records on the stack, and record results through a
// hidden pointer. Each callee changes its parameter and the argument's
// source, which neither may see through the other.
// record_transport_entry returns 1 when every check holds, and otherwise
// the number of the first that fails.

struct w1 { i8 a; };
struct w3 { u8 a; u8 b; u8 c; };
struct w13 { u8 v[13]; };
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

[[abi("x86_ref_caller"), noinline]] global i32 promoted_value(in struct w1 r) {
    return r.a;
}
[[noinline]] global i32 pass_promoted(in const struct w1 *p) { return promoted_value(*p); }

[[abi("x86_ref_callee"), noinline]] static u32 ref_callee(in struct w64 r, in u32 k) {
    source->v[1] = 9999u32;
    r.v[0] += k;
    return digest(r.v, 16u32);
}

[[abi("x86_ref_caller"), noinline]] static u32 ref_caller(in struct w64 r, in u32 k) {
    source->v[1] = 8888u32;
    r.v[0] += k;
    return digest(r.v, 16u32);
}

[[abi("x86_ref_callee"), noinline]] static u32 ref_two(in struct w64 r, in struct w64 s) {
    r.v[2] = 5u32;
    return digest(r.v, 16u32) ^ digest(s.v, 16u32);
}

[[abi("x86_stack_records"), noinline]] static u32 on_stack(in struct w3 r, in struct w13 s, in u32 k) {
    u32 h = (u32)r.a * 65536u32 + (u32)r.b * 256u32 + (u32)r.c;
    for (u32 i = 0u32; i < 13u32; ++i) h = h * 3u32 + s.v[i];
    return h + k;
}

[[abi("x86_ref_callee"), noinline]] static struct w64 made(in u32 seed) {
    struct w64 r;
    for (u32 i = 0u32; i < 16u32; ++i) r.v[i] = seed + i;
    return r;
}

[[abi("x86_ref_caller"), noinline]] static struct w64 copied(in const struct w64 *p) { return *p; }

[[noinline]] static u32 pass_callee(in struct w64 *p) { return ref_callee(*p, 3u32); }
[[noinline]] static u32 pass_caller(in struct w64 *p) { return ref_caller(*p, 4u32); }
[[noinline]] static u32 pass_both(in struct w64 *p) { return ref_two(*p, *p); }

global struct w64 global64;

[[noinline]] static u32 pass_global() { return ref_callee(global64, 1u32); }

[[noinline]] static u32 stacked(in const struct w3 *r, in const struct w13 *s) {
    return on_stack(*r, *s, 5u32);
}

[[noinline]] static u32 nested(in u32 seed) { return ref_callee(made(seed), 0u32); }

[[link_name("record_transport_entry")]]
global i32 record_transport_entry() {
    struct w1 narrow = { -113 };
    if (pass_promoted(&narrow) != -113) return 9;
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
    fill64(&r, 3u32);
    expect = r;
    expect.v[2] = 5u32;
    if (pass_both(&r) != (digest(expect.v, 16u32) ^ digest(r.v, 16u32))) return 14;
    fill64(&global64, 4u32);
    expect = global64;
    expect.v[0] += 1u32;
    source = &global64;
    if (pass_global() != digest(expect.v, 16u32)) return 15;
    if (global64.v[0] != 400u32 || global64.v[1] != 9999u32) return 16;
    struct w3 small = { 1u8, 2u8, 3u8 };
    struct w13 odd;
    for (u32 i = 0u32; i < 13u32; ++i) odd.v[i] = (u8)(i + 1u32);
    u32 h = 0x010203u32;
    for (u32 i = 0u32; i < 13u32; ++i) h = h * 3u32 + i + 1u32;
    if (stacked(&small, &odd) != h + 5u32) return 17;
    struct w64 m = made(10u32);
    if (m.v[0] != 10u32 || m.v[15] != 25u32) return 18;
    m = copied(&r);
    if (digest(m.v, 16u32) != digest(r.v, 16u32)) return 19;
    struct w64 n;
    for (u32 i = 0u32; i < 16u32; ++i) n.v[i] = 7u32 + i;
    const u32 expect_n = digest(n.v, 16u32);
    source = &n;
    if (nested(7u32) != expect_n || n.v[1] != 9999u32) return 20;
    return 1;
}
