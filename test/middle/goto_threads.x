// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An interpreter whose handlers also jump to each other, so that its loops
// have several entries. Most paths of each check know that nothing failed.
// test_entry returns zero when the results match values computed
// independently.

struct Machine { i32 budget; u32 stops; };

[[noinline, runtime_only]]
global i32 refill(struct Machine *m) {
    ++m->stops;
    m->budget = 3;
    return m->stops > 40u32 ? -1 : 0;
}

static inline i32 poll(struct Machine *m) {
    if (--m->budget <= 0) return refill(m);
    return 0;
}

[[noinline, runtime_only]]
global u32 run(struct Machine *m, const u8 *pc) {
    static const label words[5] = { run::done, run::add, run::back, run::mul, run::skip };
    u32 sum = 1u32;
    u32 n = 5u32;
    goto words[*pc++];
add:
    sum += *pc++;
    goto words[*pc++];
back:
    if (--n == 0u32) goto skip;
    pc -= *pc;
    if (poll(m) != 0) goto failed;
    goto words[*pc++];
mul:
    sum = sum * 3u32 + *pc++;
    goto words[*pc++];
skip:
    pc += *pc;
    if (poll(m) != 0) goto failed;
    if (*pc == 9u8) { ++pc; goto back; }
    goto words[*pc++];
failed:
    return 77u32 + sum;
done:
    return sum;
}

[[noinline, runtime_only]]
global void note(u32 *seen, u32 x) { *seen = *seen * 3u32 + x; }

// A walk that resumes at the end of its loop. The budget that a round has
// seen says nothing about the next round.
[[noinline, runtime_only]]
global u32 resume(u32 at, u32 on, u32 *seen) {
    u32 budget = 40u32;
    switch (at) {
    case 0u32:
        while (on != 0u32) {
            if (--budget == 0u32) return 99u32;
            if (on != 5u32) note(seen, on);
    case 1u32:
        }
    }
    return 98u32;
}

// The step that the first way in brings decides both tests. The loop leads
// back to the second one, which reads what the block before the first test
// computed.
[[noinline, runtime_only]]
global u32 revisit(u32 at, u32 *left) {
    u32 step = 3u32;
    if (at != 0u32) step = *left + at;
    u32 twice = step * 2u32;
    if (twice == 8u32) goto inside;
again:
    if (twice < 5u32) return 100u32;
inside:
    if (--*left == 0u32) return 7u32;
    goto again;
}

global i32 test_entry() {
    static const u8 code[24] = {
        3, 3, 3, 5, 1, 6, 3, 4, 2, 9, 4, 6, 7, 2, 9, 1, 2, 3, 2, 4, 0, 0, 0, 0
    };
    struct Machine m = { 2, 0u32 };
    if (run(&m, code) != 149007881u32) return 1;
    if (m.stops != 2u32) return 2;
    u32 seen = 0u32;
    if (resume(0u32, 1u32, &seen) != 99u32) return 3;
    if (resume(1u32, 5u32, &seen) != 99u32) return 4;
    if (resume(1u32, 0u32, &seen) != 98u32) return 5;
    u32 left = 5u32;
    if (revisit(0u32, &left) != 7u32 || left != 0u32) return 6;
    left = 3u32;
    if (revisit(1u32, &left) != 7u32 || left != 0u32) return 7;
    left = 1u32;
    if (revisit(1u32, &left) != 100u32 || left != 1u32) return 8;
    left = 3u32;
    if (revisit(3u32, &left) != 7u32 || left != 0u32) return 9;
    return 0;
}

global i32 test_main() { return test_entry(); }
