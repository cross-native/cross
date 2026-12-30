// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Handlers that leave for a common exit when their call fails. test_entry
// returns zero when the interpreter gets through all of them.

struct Ctx { i32 counter; u32 total; };
[[noinline, runtime_only]] global i32 op_a(struct Ctx *c, i32 a, i32 b) { c->total += (u32)(a + b); return a - 100; }
[[noinline, runtime_only]] global i32 op_b(struct Ctx *c, i32 a, i32 b) { c->total ^= (u32)(a * b); return b; }
[[noinline, runtime_only]] global i32 op_c(struct Ctx *c, i32 a, i32 b) { c->total = c->total * 3u32 + (u32)a; return b; }
[[noinline, runtime_only]] global i32 op_d(struct Ctx *c, i32 a, i32 b) { c->total -= (u32)b; return a; }
[[noinline, runtime_only]] global void fail(struct Ctx *c, i32 a) { c->counter += a; }
[[noinline, runtime_only]]
global u32 run(struct Ctx *c, const u8 *pc, i32 *sp) {
    i32 opcode;
    i32 *base = sp;
    static const label targets[6] = { run::done, run::push, run::a, run::b, run::c1, run::d };
    goto targets[opcode = *pc++];
push:
    *sp++ = (i32)*pc++ + opcode;
    goto targets[opcode = *pc++];
a: {
        i32 ret = op_a(c, sp[-2], sp[-1]);
        if (ret < 0) goto exception;
    }
    goto targets[opcode = *pc++];
b: {
        i32 ret = op_b(c, sp[-2], sp[-1]);
        if (ret < 0) goto exception;
    }
    goto targets[opcode = *pc++];
c1: {
        i32 ret = op_c(c, sp[-2], sp[-1]);
        --sp;
        if (ret < 0) goto exception;
    }
    goto targets[opcode = *pc++];
d: {
        i32 ret = op_d(c, sp[-2], sp[-1]);
        --sp;
        if (ret < 0) goto exception;
    }
    goto targets[opcode = *pc++];
done:
    return c->total;
exception:
    while (sp > base) { --sp; if (*sp == 9) { *sp++ = 5; pc += 3; goto targets[opcode = *pc++]; } fail(c, *sp); }
    return 77u32;
}

global i32 test_entry() {
    // The second call of op_a fails, and the handler finds a nine.
    static const u8 code[20] = { 1, 119, 1, 8, 3, 1, 20, 4, 2, 5, 1, 8, 1, 3, 2, 0, 0, 0, 3, 0 };
    i32 cells[8];
    struct Ctx c = { 0, 1u32 };
    if (run(&c, code, cells) != 3937u32) return 1;
    if (c.counter != 4 || c.total != 3937u32) return 2;
    return 0;
}

global i32 test_main() { return test_entry(); }
