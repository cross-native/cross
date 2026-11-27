// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[always_inline]] static u8 byte_cell() { return $::patch(0xb7u8); }

global u32 test_entry() {
    if (byte_cell() != 0xb7u8 || byte_cell() != 0xb7u8) return 1u32;
    if ($::patch(0x9c43u16) != 0x9c43u16) return 2u32;
    if ($::patch(0x789abcdeu32) != 0x789abcdeu32) return 3u32;
    if ($::patch(0x1122334455667788u64) != 0x1122334455667788u64) return 4u32;
    return 0u32;
}
