// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Buffers that are zero apart from a few bytes, and a large alignment.
typedef struct { u16 pc; u8 memory[1048576]; u32 cycles; } Machine;

global u32 paged [[aligned(1048576)]] = 20;
global Machine started = { 256, {}, 7 };
global Machine sparse = { 1, { [70000] = 9, [70020] = 5 }, 2 };
global u8 empty[1048576];

global i32 test_main() {
    if (started.pc != 256 || started.cycles != 7 || started.memory[0] || started.memory[1048575]) return 1;
    if (sparse.pc != 1 || sparse.cycles != 2 || sparse.memory[70000] != 9 || sparse.memory[70020] != 5) return 2;
    if (sparse.memory[69999] || sparse.memory[70001] || sparse.memory[70019] || sparse.memory[70021]) return 3;
    if ((uptr)&paged & 1048575uptr || paged != 20 || empty[1048575]) return 4;
    return 0;
}

global i32 test_entry() { return test_main(); }
