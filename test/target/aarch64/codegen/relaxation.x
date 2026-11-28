// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 relax_0_0(in u64 x);
global u32 relax_0_1(in u64 x);
global u32 relax_0_2(in u64 x);
global u32 relax_0_3(in u64 x);
global u32 relax_1_0(in u64 x);
global u32 relax_1_1(in u64 x);
global u32 relax_1_2(in u64 x);
global u32 relax_1_3(in u64 x);
global u32 relax_2_0(in u64 x);
global u32 relax_2_1(in u64 x);
global u32 relax_2_2(in u64 x);
global u32 relax_2_3(in u64 x);

global u32 relax_3_0();
global u32 relax_3_1();
global u32 relax_3_2(in u64 x);

global u32 test_main() {
    if (relax_0_0(0u64) != 0u32 || relax_0_0(1u64) != 1u32) return 1u32;
    if (relax_0_1(0u64) != 0u32 || relax_0_1(1u64) != 1u32) return 2u32;
    if (relax_0_2(0u64) != 0u32 || relax_0_2(1u64) != 1u32) return 3u32;
    if (relax_0_3(0u64) != 0u32 || relax_0_3(1u64) != 1u32) return 4u32;
    if (relax_1_0(0u64) != 0u32 || relax_1_0(1u64) != 1u32) return 5u32;
    if (relax_1_1(0u64) != 0u32 || relax_1_1(1u64) != 1u32) return 6u32;
    if (relax_1_2(0u64) != 0u32 || relax_1_2(1u64) != 1u32) return 7u32;
    if (relax_1_3(0u64) != 0u32 || relax_1_3(1u64) != 1u32) return 8u32;
    if (relax_2_0(0u64) != 0u32 || relax_2_0(1u64 << 40) != 1u32) return 9u32;
    if (relax_2_1(0u64) != 0u32 || relax_2_1(1u64 << 40) != 1u32) return 10u32;
    if (relax_2_2(0u64) != 0u32 || relax_2_2(1u64 << 40) != 1u32) return 11u32;
    if (relax_2_3(0u64) != 0u32 || relax_2_3(1u64 << 40) != 1u32) return 12u32;
    if (relax_3_0() != 0u32 || relax_3_1() != 0u32) return 13u32;
    if (relax_3_2(0u64) != 0u32 || relax_3_2(1u64) != 1u32) return 14u32;
    return 0u32;
}
