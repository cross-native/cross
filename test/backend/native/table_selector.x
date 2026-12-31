// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A jump through a table changes its selector's register. An arm that forms
// the same word again has to take it from the original value.
union payload { i32 small; u32 *counter; };
struct value { union payload u; i64 tag; };
static u32 released;

[[noinline]] global struct value named(void *context, u32 atom) {
    struct value v;
    v.u.small = (i32)atom;
    v.tag = 3;
    return v;
}

[[noinline]] global struct value primitive(void *context, struct value v, i32 hint) {
    v.tag = -7;
    return v;
}

[[noinline]] global struct value joined(void *context, struct value v) {
    --*v.u.counter;
    v.tag = -7;
    return v;
}

[[noinline]] global void release(void *context, struct value v) { ++released; }

static struct value keep(struct value v) {
    if ((u32)(i32)v.tag >= (u32)-9) ++*v.u.counter;
    return v;
}

static void drop(void *context, struct value v) {
    if ((u32)(i32)v.tag >= (u32)-9 && (i32)--*v.u.counter <= 0) release(context, v);
}

static struct value reduced(void *context, struct value v, i32 hint) {
    return primitive(context, keep(v), hint);
}

[[noinline]] global struct value text(void *context, struct value v, i32 key) {
    u8 digits[32];
    const u32 tag = (u32)(i32)v.tag;
    switch ((i32)tag) {
    case -7: return keep(v);
    case -6: return joined(context, keep(v));
    case 0: digits[0] = (u8)v.u.small; return named(digits, digits[0] & 7u32);
    case 1: return named(context, v.u.small ? 11 : 12);
    case 2: return named(context, 13);
    case 3: return named(context, 14);
    case 6: { struct value e; e.u.small = 0; e.tag = 6; return e; }
    case -1: {
        struct value next, result;
        next = reduced(context, v, 0);
        if ((i32)next.tag == 6) return next;
        result = text(context, next, key);
        drop(context, next);
        return result;
    }
    case -2: return named(context, 15);
    case -8: if (key) return keep(v); return named(context, 16);
    case 7: case -9: return joined(context, v);
    default: return named(context, 17);
    }
}

global i32 test_main() {
    u32 count = 1;
    struct value v;
    v.u.counter = &count;
    v.tag = -1;
    struct value result = text(0, v, 0);
    if (result.tag != -7 || result.u.counter != &count || count != 2 || released) return 1;
    v.tag = -7;
    result = text(0, v, 0);
    if (result.tag != -7 || count != 3) return 2;
    v.tag = -8;
    if (text(0, v, 1).tag != -8 || count != 4 || text(0, v, 0).u.small != 16) return 3;
    v.tag = 0;
    v.u.small = 13;
    if (text(0, v, 0).u.small != 5) return 4;
    v.tag = 40;
    return text(0, v, 0).u.small == 17 ? 0 : 5;
}

global i32 test_entry() { return test_main(); }
