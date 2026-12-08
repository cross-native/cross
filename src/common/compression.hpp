// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

// Decode one zlib stream or zstd frames of exactly `size` bytes, the size an
// ELF compression header records.
bool inflate_zlib(std::span<const std::uint8_t> input, std::uint64_t size, std::vector<std::uint8_t>& output);
bool inflate_zstd(std::span<const std::uint8_t> input, std::uint64_t size, std::vector<std::uint8_t>& output);
// Decode whole gzip members or zstd frames of any size.
bool inflate_gzip(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& output);
bool inflate_zstd_frames(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& output);

// The contents of an input file, decompressed when its first bytes start a
// zstd frame or a gzip member; nullopt after an error naming `what`.
std::optional<std::string> read_input_file(const std::filesystem::path& path, std::string_view what,
                                           Diagnostics& diagnostics);

} // namespace cross
