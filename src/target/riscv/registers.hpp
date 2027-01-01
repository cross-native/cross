// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <charconv>
#include <string_view>

namespace cross::riscv {

inline constexpr std::string_view integer_names[] = {
    "zero","ra","sp","gp","tp","t0","t1","t2","s0","s1","a0","a1","a2","a3","a4","a5",
    "a6","a7","s2","s3","s4","s5","s6","s7","s8","s9","s10","s11","t3","t4","t5","t6"};
inline constexpr std::string_view floating_names[] = {
    "ft0","ft1","ft2","ft3","ft4","ft5","ft6","ft7","fs0","fs1","fa0","fa1","fa2","fa3","fa4","fa5",
    "fa6","fa7","fs2","fs3","fs4","fs5","fs6","fs7","fs8","fs9","fs10","fs11","ft8","ft9","ft10","ft11"};

inline int register_index(std::string_view name, bool floating = false) {
    if (!floating && name == "fp") return 8;
    for (int i = 0; i < 32; ++i) if (name == (floating ? floating_names : integer_names)[i]) return i;
    if (name.size() >= 2 && name.front() == (floating ? 'f' : 'x')) {
        int n{};
        const auto end = name.data() + name.size();
        const auto [last, ec] = std::from_chars(name.data() + 1, end, n);
        if (last == end && ec == std::errc{} && n >= 0 && n < 32) return n;
    }
    return -1;
}

} // namespace cross::riscv
