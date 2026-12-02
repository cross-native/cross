// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace cross::x86_64 {

inline constexpr std::uint16_t em_x86_64 = 62;

// ELF x86-64 relocation numbers.
enum : std::uint32_t {
    r_x86_64_none = 0, r_x86_64_relative = 8,
    r_x86_64_64 = 1, r_x86_64_pc32 = 2, r_x86_64_got32 = 3, r_x86_64_plt32 = 4, r_x86_64_gotpcrel = 9,
    r_x86_64_32 = 10, r_x86_64_32s = 11, r_x86_64_16 = 12, r_x86_64_pc16 = 13, r_x86_64_8 = 14,
    r_x86_64_pc8 = 15, r_x86_64_dtpoff64 = 17, r_x86_64_tpoff64 = 18, r_x86_64_tlsgd = 19,
    r_x86_64_tlsld = 20, r_x86_64_dtpoff32 = 21, r_x86_64_gottpoff = 22, r_x86_64_tpoff32 = 23,
    r_x86_64_pc64 = 24, r_x86_64_gotoff64 = 25, r_x86_64_gotpc32 = 26, r_x86_64_got64 = 27,
    r_x86_64_gotpcrel64 = 28, r_x86_64_gotpc64 = 29, r_x86_64_pltoff64 = 31, r_x86_64_size32 = 32, r_x86_64_size64 = 33,
    r_x86_64_gotpc32_tlsdesc = 34, r_x86_64_tlsdesc_call = 35, r_x86_64_gotpcrelx = 41,
    r_x86_64_rex_gotpcrelx = 42,
    r_x86_64_code4_gotpcrelx = 43, r_x86_64_code4_gottpoff = 44, r_x86_64_code4_tlsdesc = 45,
    r_x86_64_code6_gotpcrelx = 49, r_x86_64_code6_gottpoff = 50, r_x86_64_code6_tlsdesc = 51,
};

} // namespace cross::x86_64
