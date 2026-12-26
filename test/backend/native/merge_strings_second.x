// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

const u8 *saved;
const u8 named[9];
global const u8 *same();
global const u8 *different();
global const u8 *interior();
global const u8 *empty_string();
global const u8 *choose(in i32 x);

global i32 test_main() {
    const u8 *local = "alphabet";
    if (saved[0] != 'a' || saved[7] != 't' || local[8] != 0) return 1;
    if ((same() == saved) != MERGE) return 2;
    if ((saved == local) != MERGE) return 3;
    if ((same() == "alphabet") != MERGE) return 4;
    if (different() == local || local == named) return 5;
    if (interior()[0] != 'a' || interior()[1] != 0 ||
        interior()[2] != 'b' || interior()[3] != 0) return 6;
    if (*empty_string() != 0) return 7;
    if ((&"again"[0] == &"again"[0]) != MERGE) return 8;
    if ((choose(3) == choose(9)) != MERGE) return 9;
    if ((choose(0) == choose(3)) != MERGE) return 10;
    return 0;
}
