// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Evaluated records whose address members are assigned out of order.

typedef i32 (*Step)(in i32 x);
struct steps { Step first; Step second; const u8 *name; i32 count; };
static i32 plus(in i32 x) { return x + 3; }
static i32 times(in i32 x) { return x * 5; }

static struct steps choose(in i32 k) {
    struct steps s = { plus, plus, "plain", k };
    if (k & 2) s.first = times;
    if (k & 4) {
        s.name = "other";
        s.second = times;
        s.first = plus;
    }
    return s;
}
static const struct steps alone = choose(2);
static const struct steps forced = $::eval(choose(6));
static const struct steps table[3] = { choose(1), choose(2), choose(6) };

static bool holds(in const struct steps *s, in i32 first, in i32 second, in u8 name, in i32 count) {
    return s->first(7) == first && s->second(7) == second && s->name[0] == name && s->count == count;
}

global i32 test_entry() {
    if (!holds(&alone, 35, 10, 'p', 2)) return 1;
    if (!holds(&forced, 10, 35, 'o', 6)) return 2;
    if (!holds(&table[0], 10, 10, 'p', 1) || !holds(&table[1], 35, 10, 'p', 2) ||
        !holds(&table[2], 10, 35, 'o', 6)) return 3;
    struct { i32 before; struct steps inside; i32 after; } local = { 1, { plus, plus, "none", 0 }, 2 };
    local.inside = choose(2);
    if (!holds(&local.inside, 35, 10, 'p', 2) || local.before != 1 || local.after != 2) return 4;
    local.inside = $::runtime(choose(6));
    if (!holds(&local.inside, 10, 35, 'o', 6)) return 5;
    return 0;
}
global i32 test_main() { return test_entry(); }
