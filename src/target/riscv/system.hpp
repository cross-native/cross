// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <string_view>
#include <unordered_map>

namespace cross::riscv {

inline std::optional<unsigned> csr_number(std::string_view text) {
    static const std::unordered_map<std::string_view, unsigned> names{
#include "target/riscv/csr.def"
    };
    if (const auto i = names.find(text); i != names.end()) return i->second;
    return {};
}

inline std::optional<unsigned> fence_mask(std::string_view text) {
    if (text.empty()) return {};
    if (text == "0") return 0;
    unsigned mask = 0;
    for (const char c : text) {
        const auto bit = std::string_view("wroi").find(c);
        if (bit == text.npos) return {};
        mask |= 1U << bit;
    }
    return mask;
}

} // namespace cross::riscv
