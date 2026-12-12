// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Automatic objects whose lifetimes are disjoint may share frame storage
// (-fstack-reuse). Each case keeps objects live while others start and end
// around them, then checks their bytes against sums computed without them.

struct block16 {
    u32 words[16];
};

volatile u32 seed = 3u32;
u32 *kept = 0;

[[noinline]] static void fill(in struct block16 *b, in u32 v) {
    for (u32 i = 0u32; i < 16u32; ++i) b->words[i] = v * 31u32 + i;
}

[[noinline]] static u32 sum(in const struct block16 *b) {
    u32 s = 0u32;
    for (u32 i = 0u32; i < 16u32; ++i) s = s + b->words[i] * (i + 1u32);
    return s;
}

// What sum returns for a block that fill gave `v`.
[[noinline]] static u32 expect(in u32 v) {
    u32 s = 0u32;
    for (u32 i = 0u32; i < 16u32; ++i) s = s + (v * 31u32 + i) * (i + 1u32);
    return s;
}

[[noinline]] static void keep(in u32 *p) { kept = p; }

[[noinline]] static u32 read_kept(in u32 index) { return kept[index]; }

[[noinline]] static u32 opaque(in u32 x) { return x; }

// Each inlined copy has its own `q`, live only during its call.
[[always_inline]] static u32 probe(in u32 v) {
    struct block16 q;
    fill(&q, v);
    return sum(&q);
}

[[noinline]] static u32 inlined_copies(in u32 a, in u32 b) {
    return probe(a) + probe(b) * 3u32 + probe(a + b) * 5u32;
}

// Addresses that escape into calls, and loads through the escaped pointer
// that only a later block uses.
[[noinline]] static u32 escaped(in u32 v) {
    u32 total = 0u32;
    u32 late = 0u32;
    {
        u32 a[8];
        for (u32 i = 0u32; i < 8u32; ++i) a[i] = v + i;
        keep(&a[0]);
        total = total + read_kept(3u32);
        late = kept[2];
    }
    {
        u32 b[8];
        for (u32 i = 0u32; i < 8u32; ++i) b[i] = v * 2u32 + i;
        keep(&b[0]);
        total = total + read_kept(5u32);
    }
    if (opaque(v) != 0u32) total = total + late * 7u32;
    return total;
}

[[noinline]] static u32 nested(in u32 v) {
    struct block16 outer;
    fill(&outer, v);
    u32 r = 0u32;
    {
        struct block16 inner;
        fill(&inner, v + 1u32);
        r = r + sum(&inner);
        {
            struct block16 deeper;
            fill(&deeper, v + 2u32);
            r = r + sum(&deeper) + sum(&inner);
        }
        r = r + sum(&inner);
    }
    {
        struct block16 sibling;
        fill(&sibling, v + 3u32);
        r = r + sum(&sibling);
    }
    return r + sum(&outer);
}

// A block entered in each pass does not take the storage of objects live
// around the loop, one of them first written in the loop.
[[noinline]] static u32 loops(in u32 v) {
    struct block16 around;
    fill(&around, v);
    struct block16 last;
    u32 r = 0u32;
    for (u32 n = 0u32; n < 4u32; ++n) {
        struct block16 each;
        fill(&each, v + n + 10u32);
        r = r + sum(&each) + sum(&around);
        if (n == 2u32) fill(&last, v + 20u32);
    }
    return r + sum(&around) + sum(&last);
}

[[noinline]] static u32 jumps(in u32 v) {
    u32 r = 0u32;
    {
        struct block16 a;
        fill(&a, v);
        if (opaque(v) > 1u32) goto leave;
        r = r + sum(&a);
    }
leave:
    {
        struct block16 b;
        fill(&b, v + 5u32);
        r = r + sum(&b);
    }
    if (opaque(v) == 4u32) goto inside;
    {
        struct block16 c;
        fill(&c, v + 6u32);
        r = r + sum(&c);
inside:
        {
            struct block16 d;
            fill(&d, v + 7u32);
            r = r + sum(&d);
        }
    }
    return r;
}

// Fixed-size objects around blocks with dynamic stack regions.
[[noinline]] static u32 dynamic(in u32 v, in u32 n) {
    u32 r = 0u32;
    {
        u32 numbers[n];
        for (u32 i = 0u32; i < n; ++i) numbers[i] = v + i;
        struct block16 a;
        fill(&a, v);
        r = r + numbers[n - 1u32] + sum(&a);
    }
    {
        struct block16 b;
        fill(&b, v + 1u32);
        u32 more[n];
        for (u32 i = 0u32; i < n; ++i) more[i] = v * 2u32 + i;
        r = r + sum(&b) + more[0];
    }
    return r;
}

[[noinline]] static u32 cases(in u32 k, in u32 v) {
    u32 r = 0u32;
    switch (k) {
    case 0u32: {
        struct block16 a;
        fill(&a, v);
        r = sum(&a);
        break;
    }
    case 1u32: {
        struct block16 b;
        fill(&b, v + 1u32);
        struct block16 c;
        fill(&c, v + 2u32);
        r = sum(&b) + sum(&c);
        break;
    }
    default:
        r = 1u32;
        break;
    }
    return r;
}

[[noinline]] static u32 *pass(in u32 *p) { return p; }

[[noinline]] static void put(in u32 *p, in u32 v) { p[0] = v; }

[[noinline]] static u32 get(in u32 *p) { return p[0]; }

[[noinline]] static void fill_words(in u32 *b, in u32 v) {
    for (u32 i = 0u32; i < 4u32; ++i) b[i] = v;
}

// Jumps into a scope past the creation of an object, never taken here: the
// first pass uses the object through a pointer that a call returns, while
// `c` starts and ends. The block's exit, which ends the object, continues
// at the label; a jump-bypassed object keeps its own storage.
[[noinline]] static u32 reenter(in u32 count) {
    u32 n = count;
    u32 *p = 0;
    {
        u32 a[4];
        p = pass(&a[0]);
inside:
        put(p, n);
        n = n - 1u32;
        if (n == 0u32) {
            u32 c[4];
            fill_words(&c[0], 77u32);
            return c[1] + get(p);
        }
    }
    goto inside;
}

[[noinline]] static u32 reenter_literal(in u32 count) {
    u32 n = count;
    u32 *p = 0;
    {
        p = pass(&(u32[4]){ 0u32, 0u32, 0u32, 0u32 }[0]);
inside:
        put(p, n);
        n = n - 1u32;
        if (n == 0u32) {
            u32 c[4];
            fill_words(&c[0], 77u32);
            return c[1] + get(p);
        }
    }
    goto inside;
}

// A case label after a declaration in the switch's block.
[[noinline]] static u32 reenter_case(in u32 count) {
    u32 n = count;
    u32 *p = 0;
    u32 k = 1u32;
    for (;;) {
        switch (k) {
        case 1u32:
            u32 a[4];
            p = pass(&a[0]);
        case 2u32:
            put(p, n);
            n = n - 1u32;
            if (n == 0u32) {
                u32 c[4];
                fill_words(&c[0], 77u32);
                return c[1] + get(p);
            }
            break;
        default:
            return 0u32;
        }
        k = 2u32;
    }
}

[[noinline]] static u32 reenter_computed(in u32 count) {
    u32 n = count;
    u32 *p = 0;
    label again = reenter_computed::inside;
    {
        u32 a[4];
        p = pass(&a[0]);
inside:
        put(p, n);
        n = n - 1u32;
        if (n == 0u32) {
            u32 c[4];
            fill_words(&c[0], 77u32);
            return c[1] + get(p);
        }
    }
    goto again;
}

// A transfer can skip execution of a declaration without hiding the
// object from a later label. Even the initializer must stay skipped.
[[noinline]] static u32 bypass(in u32 v) {
    {
        stack volatile u8 bytes[v];
        bytes[0] = 1u8;
        goto assign;
    }
    {
        u32 a, b = ++seed;
    assign:
        a = v;
        b = a + 1u32;
        return a + b;
    }
}

[[noinline]] static u32 dispatch(in u32 v) {
    label destination = dispatch::assign;
    goto destination;
    {
        u32 words[2];
    assign:
        words[0] = v;
        words[1] = words[0] + 2u32;
        return words[1];
    }
}

[[noinline]] static u32 leave_loop(in u32 v) {
    u32 total = 0u32;
    for (u32 i = 0u32; i < 3u32; ++i) {
        switch (i) {
        case 0u32:
            continue;
            u32 a;
        case 1u32:
            a = v;
            total = a;
            break;
            u32 b;
        default:
            b = v + 3u32;
            total += b;
        }
    }
    return total;
}

// Reenter the same block before its second dynamic allocation.
[[noinline]] static u32 revisit(in u32 n) {
    stack volatile u8 outer[n];
    outer[0] = 5u8;
    uptr previous = 0uptr;
    u32 visits = 0u32;
again:
    stack volatile u8 inner[n];
    if (visits && previous != (uptr)inner) return 0u32;
    previous = (uptr)inner;
    inner[0] = outer[0];
    visits += 1u32;
    if (visits < n) goto again;
    return inner[0];
}

global u32 test_entry() {
    const u32 v = seed;
    if (inlined_copies(v, v + 1u32) !=
        expect(v) + expect(v + 1u32) * 3u32 + expect(v + v + 1u32) * 5u32)
        return 1u32;
    if (escaped(v) != (v + 3u32) + (v * 2u32 + 5u32) + (v + 2u32) * 7u32) return 2u32;
    if (nested(v) != expect(v + 1u32) * 2u32 + expect(v + 2u32) + expect(v + 1u32) +
                         expect(v + 3u32) + expect(v))
        return 3u32;
    u32 looped = expect(v) * 5u32 + expect(v + 20u32);
    for (u32 n = 0u32; n < 4u32; ++n) looped = looped + expect(v + n + 10u32);
    if (loops(v) != looped) return 4u32;
    if (jumps(v) != expect(v + 5u32) + expect(v + 6u32) + expect(v + 7u32)) return 5u32;
    if (jumps(4u32) != expect(9u32) + expect(11u32)) return 6u32;
    if (jumps(1u32) != expect(1u32) + expect(6u32) + expect(7u32) + expect(8u32)) return 7u32;
    if (dynamic(v, 5u32) != (v + 4u32) + expect(v) + expect(v + 1u32) + v * 2u32) return 8u32;
    if (cases(0u32, v) != expect(v)) return 9u32;
    if (cases(1u32, v) != expect(v + 1u32) + expect(v + 2u32)) return 10u32;
    if (reenter(v - 2u32) != 78u32) return 11u32;
    if (reenter_literal(v - 2u32) != 78u32) return 12u32;
    if (reenter_case(v - 2u32) != 78u32) return 13u32;
    if (reenter_computed(v - 2u32) != 78u32) return 14u32;
    if (bypass(v) != 7u32 || seed != v) return 15u32;
    if (dispatch(v) != 5u32) return 16u32;
    if (leave_loop(v) != 9u32) return 17u32;
    if (revisit(v) != 5u32) return 18u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
