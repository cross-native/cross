// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct name { const u8 *text; };
static const u8 *pick(in i32 n) { return n ? "north" : "south"; }
static struct name make_name(in i32 n) { struct name s = { pick(n) }; return s; }
static const u8 *const top = pick(1);
static const struct name south = { pick(0) };
static const struct name north = make_name(1);
static const struct name forced = $::eval(make_name(0));
static const u8 *tail(in i32 n) { return pick(n) + 2; }
global const u8 *suffix = tail(0);
global const u8 *copy = south.text;
$::static_assert(top[0] == 'n' && south.text[0] == 's', "read through returned addresses");
$::static_assert(north.text == top, "one literal occurrence");

global i32 test_entry() {
    return top != $::runtime(pick(1)) || copy != $::runtime(pick(0)) ||
           north.text != top || forced.text != copy ||
           suffix != copy + 2 || suffix[0] != 'u' || copy[4] != 'h' || top[5] != 0;
}
global i32 test_main() { return test_entry(); }
