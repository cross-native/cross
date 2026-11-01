// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// test_main for a shared test whose entry is test_entry returning u32, 0 on
// success; a failure number that is a multiple of 256 still fails.

global u32 test_entry();

global u32 test_main() {
    const u32 failure = test_entry();
    return failure != 0u32 && (failure & 255u32) == 0u32 ? 255u32 : failure;
}
