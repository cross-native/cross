// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 objects[3] = {17, 23, 41};
[[noinline]] global u64 *address(in uptr i) { return &objects[i]; }
[[noinline]] global u64 read_cell(in uptr i) { return *address(i); }
#ifdef FAR_ADDRESS
global void distant();
#endif
global i32 test_main() {
#ifdef FAR_ADDRESS
    if ((uptr)&distant != 0x123456789abc0000uptr) return 2;
#endif
    return read_cell(2) == 41u64 && address(1) == &objects[1] ? 0 : 1;
}
