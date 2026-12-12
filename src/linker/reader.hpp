// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>

namespace cross::linker {

class Reader {
public:
    Reader(std::span<const std::uint8_t> bytes, bool big_endian) : bytes_(bytes), big_(big_endian) {}

    [[nodiscard]] bool contains(std::uint64_t offset, std::uint64_t size) const {
        return offset <= bytes_.size() && size <= bytes_.size() - offset;
    }
    [[nodiscard]] std::uint64_t integer(std::uint64_t offset, unsigned size) const {
        std::uint64_t value = 0;
        for (unsigned index = 0; index < size; ++index) {
            const unsigned shift = big_ ? (size - 1 - index) * 8 : index * 8;
            value |= std::uint64_t{bytes_[offset + index]} << shift;
        }
        return value;
    }
    [[nodiscard]] std::uint8_t u8(std::uint64_t offset) const { return bytes_[offset]; }
    [[nodiscard]] std::uint64_t u16(std::uint64_t offset) const { return integer(offset, 2); }
    [[nodiscard]] std::uint64_t u32(std::uint64_t offset) const { return integer(offset, 4); }
    [[nodiscard]] std::uint64_t u64(std::uint64_t offset) const { return integer(offset, 8); }

private:
    std::span<const std::uint8_t> bytes_;
    bool big_;
};

} // namespace cross::linker
