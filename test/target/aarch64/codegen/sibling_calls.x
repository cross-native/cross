// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 plus(in u64 a, in u64 b) { return a + b; }

global u64 stack_mix(in u64 a, in u64 b, in u64 c, in u64 d, in u64 e,
                     in u64 f, in u64 g, in u64 h, in u64 i, in u64 j) {
    return a + b + c + d + e + f + g + h + 2u64 * i + 3u64 * j;
}

global u64 reg_sibling(in u64 a, in u64 b) { return plus(b, a); }

global u64 stack_sibling(in u64 a, in u64 b, in u64 c, in u64 d, in u64 e,
                         in u64 f, in u64 g, in u64 h, in u64 i, in u64 j) {
    return stack_mix(b, a, c, d, e, f, g, h, j, i);
}

[[noinline]] global u64 kept(in u64 a) { return 2u64 * a; }

typedef u64 (*operation)(in u64 a, in u64 b);
global u64 indirect_sibling(in operation op, in u64 a, in u64 b) {
    return op(b, kept(a));
}

global u64 too_much_stack(in u64 a, in u64 b) {
    return stack_mix(a, b, 1u64, 1u64, 1u64, 1u64, 1u64, 1u64, 7u64, 9u64);
}

global u64 load(in const u64 *p) { return *p; }
global u64 own_address(in u64 a) {
    u64 local = a;
    return load(&local);
}

global u64 local_on_one_path(in bool side, in u64 a) {
    if (side) return kept(a);
    u64 local = a;
    return load(&local);
}

global const u64 *saved;
global void remember(in const u64 *p) { saved = p; }
global u64 recall() { return *saved; }

global u64 earlier_escape(in u64 a) {
    u64 local = a;
    remember(&local);
    return recall();
}

global u64 kept_call(in u64 a) { return kept(a); }

global u64 counted;
global u64 count(in u64 n) { return counted += n; }
global void dropped_call(in u64 n) { count(n); }

global u64 choose(in bool side, in u64 x) {
    return side ? kept(x) : plus(x, 5u64);
}

global u64 mixed(in bool side, in u64 x) {
    return side ? kept(x) : plus(x, 5u64) + 1u64;
}

global u32 choice;
global void set_first() { choice = 1; }
global void set_second() { choice = 2; }
global void choose_void(in bool side) { if (side) set_first(); else set_second(); }

global i32 test_main() {
    if (reg_sibling(23u64, 4u64) != 27u64) return 1;
    if (stack_sibling(1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64,
                      9u64, 10u64) != 83u64) return 2;
    if (indirect_sibling(&plus, 5u64, 7u64) != 17u64) return 3;
    if (too_much_stack(2u64, 3u64) != 52u64) return 4;
    if (own_address(19u64) != 19u64) return 5;
    if (kept_call(7u64) != 14u64) return 6;
    if (choose(1, 4u64) != 8u64 || choose(0, 4u64) != 9u64) return 7;
    if (mixed(1, 4u64) != 8u64 || mixed(0, 4u64) != 10u64) return 8;
    choose_void(1);
    if (choice != 1) return 9;
    choose_void(0);
    if (choice != 2) return 10;
    if (local_on_one_path(1, 9u64) != 18u64) return 11;
    if (local_on_one_path(0, 7u64) != 7u64) return 12;
    if (earlier_escape(23u64) != 23u64) return 13;
    return 0;
}
