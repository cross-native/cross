// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace cross::linker {

// Decodes one zlib stream of exactly the ELF compression header's size.
bool inflate_zlib(std::span<const std::uint8_t> input, std::uint64_t size, std::vector<std::uint8_t>& output);
bool inflate_zstd(std::span<const std::uint8_t> input, std::uint64_t size, std::vector<std::uint8_t>& output);

} // namespace cross::linker
