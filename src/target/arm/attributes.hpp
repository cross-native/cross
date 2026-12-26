// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/arm/elf.hpp"

#include <map>
#include <vector>

namespace cross::arm {

using Attributes = std::map<unsigned, unsigned>;

inline std::vector<std::uint8_t> encode_attributes(const Attributes& tags) {
    std::vector<std::uint8_t> bytes{'A', 0, 0, 0, 0, 'a', 'e', 'a', 'b', 'i', 0, 1, 0, 0, 0, 0};
    auto uleb = [&](unsigned n) {
        do {
            bytes.push_back(static_cast<std::uint8_t>((n & 127) | (n >= 128 ? 128 : 0)));
            n >>= 7;
        } while (n);
    };
    for (auto [tag, value] : tags) {
        uleb(tag);
        uleb(value);
    }
    write_word(std::span(bytes).subspan(1, 4), static_cast<unsigned>(bytes.size() - 1));
    write_word(std::span(bytes).subspan(12, 4), static_cast<unsigned>(bytes.size() - 11));
    return bytes;
}

} // namespace cross::arm
