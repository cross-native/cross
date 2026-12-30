// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 visits;
static volatile u64 input = 0x8000000012345678u64;

[[noinline]] static u32 word(u32 x) {
    ++visits;
    return x ^ 493;
}

[[noinline]] static u64 wide(u64 x) {
    ++visits;
    return x ^ 493;
}

[[noinline]] static uptr native_width(uptr x) {
    ++visits;
    return x ^ 493;
}

[[export]] global i32 test_main() {
    u64 x = input;
    if (word((u32)x) != ((u32)x ^ 493) || visits != 1) return 1;
    if (wide(x) != (x ^ 493) || visits != 2) return 2;
    if (native_width((uptr)x) != ((uptr)x ^ 493) || visits != 3) return 3;
    return 0;
}
