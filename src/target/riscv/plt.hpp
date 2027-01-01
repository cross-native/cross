// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/riscv/elf.hpp"

#include <span>
#include <string>

namespace cross::riscv {

inline std::string interpreter(bool wide, unsigned flags) {
    std::string path = wide ? "/lib/ld-linux-riscv64-lp64" : "/lib/ld-linux-riscv32-ilp32";
    if (flags & 6) path += " fdq"[(flags >> 1) & 3];
    return path + ".so.1";
}

// The resolver receives the link map in t0 and a byte offset in t1.
// A PLT entry links through t1 so the caller's return address survives.
inline bool plt(std::span<std::uint8_t> code, std::uint64_t pc, std::uint64_t slot, bool wide, bool header) {
    const auto delta = std::int64_t(slot - pc);
    if (wide && (delta < -2147485696LL || delta > 2147481599LL)) return false;
    const auto hi = (std::uint32_t(delta) + 0x800) & 0xfffff000;
    const auto lo = std::uint32_t(delta) << 20;
    const auto load = wide ? 0x3003U : 0x2003U;
    const auto emit = [&](unsigned word) {
        for (unsigned i = 0; i < 4; ++i) code[i] = std::uint8_t(word >> (8*i));
        code = code.subspan(4);
    };
    if (header) {
        emit(hi | 0x397);                                // auipc t2
        emit(0x41c30333);                                // sub t1,t1,t3
        emit(lo | load | (7 << 15) | (28 << 7));         // ld t3,lo(t2)
        emit(0xfd430313);                                // addi t1,t1,-44
        emit(lo | 0x38293);                              // addi t0,t2,lo
        emit(wide ? 0x135313 : 0x235313);                // srli t1,t1,1/2
        emit(load | (5 << 15) | (5 << 7) | ((wide ? 8U : 4U) << 20));
        emit(0xe0067);                                   // jr t3
    } else {
        emit(hi | 0xe17);                                // auipc t3
        emit(lo | load | (28 << 15) | (28 << 7));        // ld t3,lo(t3)
        emit(0xe0367);                                   // jalr t1,t3
        emit(0x13);
    }
    return true;
}

} // namespace cross::riscv
