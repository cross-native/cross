// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Private objects without const that nothing writes, whose reads fold, and
// ones that something may write, whose reads stay. test_main returns zero
// when every read gives the value that the object holds then.

struct Settings { i32 speed; f32 scale; u8 flags[4]; const u8 *name; };

static i32 fixed_number = 5;
static i32 fixed_zero;
static f32 fixed_real = 1.5f32;
static u16 fixed_table[4] = {10, 20, 30, 40};
static struct Settings fixed_settings = {-3, 0.5f32, {1, 2, 3, 4}, "ab"};
static i32 passed_only = 11;

static i32 written = 1;
static i32 written_later[2] = {2, 3};
static i32 written_through = 4;
static i32 written_by_callee[2] = {5, 6};
static struct Settings copied = {7, 2.0f32, {9, 8, 7, 6}, "cd"};
static struct Settings source = {-3, 0.25f32, {5, 5, 5, 5}, "ef"};
static volatile i32 watched = 8;
[[used]] static i32 used_elsewhere = 12;
static i32 kept_address = 13;
static i32 *holder = &kept_address;

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }

[[noinline]] global i32 folded_number(i32 a) { return a * fixed_number + fixed_zero; }
[[noinline]] global f32 folded_real(f32 a) { return a * fixed_real; }
[[noinline]] global i32 folded_element() { return fixed_table[2] + fixed_settings.flags[3] + fixed_settings.speed; }
[[noinline]] global i32 indexed(i32 i) { return fixed_table[i & 3]; }
[[noinline]] static i32 read_twice(const i32 *p) { return *p + *p; }
[[noinline]] global i32 passed() { return read_twice(&passed_only); }

[[noinline]] global i32 read_written() { return written; }
[[noinline]] global i32 read_later(i32 i) { return written_later[1] + written_later[i & 1]; }
[[noinline]] global i32 read_through() { return written_through; }
[[noinline]] global i32 read_by_callee() { return written_by_callee[1]; }
[[noinline]] global i32 read_copied() { return copied.speed; }
[[noinline]] global i32 read_watched() { return watched + used_elsewhere; }
[[noinline]] global i32 read_kept() { return kept_address; }

[[noinline]] static void store(i32 *p, i32 value) { *p = value; }
[[noinline]] global i32 *address_through(bool other) { return other ? &written_through : (i32 *)0; }
[[noinline]] global void copy_settings(struct Settings *to, const struct Settings *from) { *to = *from; }

global u32 test_main() {
    expect(folded_number(3) == 15 && folded_real(2.0f32) == 3.0f32 && folded_element() == 31);
    expect(indexed(1) == 20 && indexed(7) == 40 && passed() == 22 && fixed_settings.name[1] == 98 && source.speed == -3);
    expect(read_written() == 1 && read_later(0) == 5 && read_through() == 4 && read_by_callee() == 6);
    expect(read_copied() == 7 && read_watched() == 20 && read_kept() == 13);
    written = 21;
    written_later[1] = 23;
    *address_through(failures == 0) = 24;
    store(&written_by_callee[1], 25);
    copy_settings(&copied, &source);
    watched = 28;
    *holder = 33;
    expect(read_written() == 21 && read_later(0) == 25 && read_through() == 24 && read_by_callee() == 25);
    expect(read_copied() == -3 && read_watched() == 40 && read_kept() == 33);
    return failures;
}

global u32 test_entry() { return test_main(); }
