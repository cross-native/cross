// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace cross::powerpc {

inline constexpr std::uint16_t em_ppc = 20;

// Relocation types of the System V ABI's PowerPC supplement and, from 101,
// of the embedded ABI.
enum : std::uint32_t {
    r_ppc_none = 0,
    r_ppc_addr32 = 1,
    r_ppc_addr24 = 2,
    r_ppc_addr16 = 3,
    r_ppc_addr16_lo = 4,
    r_ppc_addr16_hi = 5,
    r_ppc_addr16_ha = 6,
    r_ppc_addr14 = 7,
    r_ppc_addr14_brtaken = 8,
    r_ppc_addr14_brntaken = 9,
    r_ppc_rel24 = 10,
    r_ppc_rel14 = 11,
    r_ppc_rel14_brtaken = 12,
    r_ppc_rel14_brntaken = 13,
    r_ppc_got16 = 14,
    r_ppc_got16_lo = 15,
    r_ppc_got16_hi = 16,
    r_ppc_got16_ha = 17,
    r_ppc_pltrel24 = 18,
    r_ppc_copy = 19,
    r_ppc_glob_dat = 20,
    r_ppc_jmp_slot = 21,
    r_ppc_relative = 22,
    r_ppc_local24pc = 23,
    r_ppc_uaddr32 = 24,
    r_ppc_uaddr16 = 25,
    r_ppc_rel32 = 26,
    r_ppc_sdarel16 = 32,
    r_ppc_tls = 67,
    r_ppc_tprel16 = 69,
    r_ppc_tprel16_lo = 70,
    r_ppc_tprel16_hi = 71,
    r_ppc_tprel16_ha = 72,
    r_ppc_tprel32 = 73,
    r_ppc_dtprel32 = 78,
    r_ppc_got_tprel16 = 87,
    r_ppc_emb_sda2rel = 108,
    r_ppc_emb_sda21 = 109,
    r_ppc_rel16 = 249,
    r_ppc_rel16_lo = 250,
    r_ppc_rel16_hi = 251,
    r_ppc_rel16_ha = 252,
};

} // namespace cross::powerpc
