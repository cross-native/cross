// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Reference { iptr address; u32 length; };
global const uptr title_address = (uptr)"index";
global struct Reference references[] = {
    { (iptr)("axis"), 4 },
    { (iptr)"entry" + 2, 3 },
    { (iptr)((const u8 *)"raster" + 3), 3 },
};

global i32 test_entry() {
    static uptr local_address = (uptr)"local";
    const u8 *local = (const u8 *)local_address;
    const u8 *title = (const u8 *)title_address;
    const u8 *first = (const u8 *)references[0].address;
    const u8 *second = (const u8 *)references[1].address;
    const u8 *third = (const u8 *)references[2].address;
    return third[0] != 't' || third[references[2].length] || local[0] != 'l' || title[0] != 'i' || title[4] != 'x' || title[5] ||
           first[1] != 'x' || first[references[0].length] ||
           second[0] != 't' || second[references[1].length];
}

global i32 test_main() { return test_entry(); }
