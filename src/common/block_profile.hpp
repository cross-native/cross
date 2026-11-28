// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <limits>
#include <string_view>

namespace cross::sample {

// The ELF block profile format described in doc/targets.md.
inline constexpr std::string_view block_profile_section = ".debug_cross_block_profile";
inline constexpr std::uint32_t block_profile_version = 1;
inline constexpr std::uint64_t block_profile_entry_size = 16;
inline constexpr auto block_profile_unknown = std::numeric_limits<std::uint64_t>::max();

struct BlockRange {
    std::uint64_t offset{};
    std::uint64_t size{};
    std::uint64_t count{};
};

} // namespace cross::sample
