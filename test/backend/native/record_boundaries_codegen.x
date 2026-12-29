// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records at call and return boundaries whose code
// record_boundaries_codegen.cmake checks: each copied once, with no
// temporary between its source and the boundary.

struct big { u32 v[16]; };
struct huge { u32 v[64]; };

global void take(in struct big b);
global struct big make(in u32 seed);

// The hidden result address goes straight to the callee.
global struct big relay(in u32 seed) { return make(seed); }

// The first callee still needs the frame. The second result changes
// after the call. Neither can inherit the caller's return address.
global struct big inspect_seed(u32 *seed);
global struct big live_frame(u32 seed) { return inspect_seed(&seed); }
global struct big changed(u32 seed) {
    struct big result = make(seed);
    ++result.v[0];
    return result;
}

// The argument copies from the pointer into its registers and stack slots.
global void pass_pointer(in const struct big *r) { take(*r); }

// The returned record copies from the pointer into the caller's memory.
global struct big return_pointer(in const struct big *r) { return *r; }

// The literal is built in the caller's memory.
global struct big return_literal(in u32 a, in u32 b) {
    return (struct big){ .v = { a, b, 3u32, 4u32 } };
}

// The call delivers its record into the local.
global u32 into_local(in u32 seed) {
    struct big x = make(seed);
    return x.v[0] + x.v[9];
}

// The record that the inlined call returns copies once, in the direction
// that its overlap with the destination needs.
static struct huge get(in const struct huge *q) { return *q; }
global void returned_huge(in struct huge *p, in const struct huge *q) { *p = get(q); }

// The local is built in the caller's memory.
global struct big named(in u32 a) {
    struct big r = {};
    r.v[0] = a;
    r.v[9] = a + 1u32;
    return r;
}

// The literal's entries are read before it initializes its destination.
global void literal_reads(in struct huge *p, in u32 a) {
    *p = (struct huge){ .v = { p->v[1], a, 7u32 } };
}

struct pair_words { u64 first; u64 second; };
global u64 take_words(in struct pair_words words);
global u64 pass_words(in const struct pair_words *p) { return take_words(*p); }

// Computing the address of a nested record can fold into the first
// copy load, even when the copy has a debug location.
struct payload { u32 v[6]; };
struct tagged_payload { u32 tag; struct payload data; };
global struct payload fetch(in const struct tagged_payload *p, in u32 n) {
    return p[n].data;
}
