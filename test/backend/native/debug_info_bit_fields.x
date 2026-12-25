// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

enum Shade [[underlying(u16)]] { ochre = 357 };
typedef u16 little_word [[byte_order("little")]];
typedef u16 big_word [[byte_order("big")]];

struct Native {
    u32 first : 5;
    i32 second : 11;
    u32 : 0;
    u16 third : 9;
};
struct Big [[byte_order("big")]] {
    u16 first : 5;
    i16 second : 11;
    enum Shade third : 9;
    little_word fourth : 9;
};
struct Little [[byte_order("little")]] {
    u16 first : 5;
    i16 second : 11;
    enum Shade third : 9;
    big_word fourth : 9;
};
union Choice [[byte_order("big")]] { u32 first : 5; u32 whole; };

// Fields that no unit of their types holds.
struct Packed [[packed]] {
    u16 first : 5;
    i32 second : 30;
    u8 third : 7;
    u64 fourth : 50;
};

global struct Native native_fields = {19, -257, 357};
global struct Big big_fields = {19, -257, ochre, 275};
global struct Little little_fields = {19, -257, ochre, 275};
global union Choice union_field = {19};
global struct Packed packed_fields = {19, -257, 101, 275};

global i32 entry(in i32 value) {
    return value + native_fields.second + big_fields.second + little_fields.second + packed_fields.second;
}
