// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/compression.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>

namespace cross {
namespace {

// RFC 1951 packs fields low bit first. Huffman codes start with the high bit.
struct Bits {
    std::span<const std::uint8_t> bytes;
    unsigned buffer{}, available{};
    bool ok{true};

    unsigned read(unsigned width) {
        while (available < width) {
            if (bytes.empty()) {
                ok = false;
                return 0;
            }
            buffer |= unsigned{bytes.front()} << available;
            bytes = bytes.subspan(1);
            available += 8;
        }
        const auto value = buffer & ((1U << width) - 1);
        buffer >>= width;
        available -= width;
        return value;
    }
};

struct Tree {
    std::array<unsigned, 16> counts{};
    std::array<unsigned, 288> symbols{};

    bool build(std::span<const unsigned> widths, bool code_lengths = false) {
        for (unsigned width : widths) ++counts[width];
        int remaining = 1;
        std::array<unsigned, 16> start{};
        for (unsigned width = 1; width <= 15; ++width) {
            remaining = 2 * remaining - static_cast<int>(counts[width]);
            if (remaining < 0) return false;
            if (width < 15) start[width + 1] = start[width] + counts[width];
        }
        if (remaining && (code_lengths || counts[0] + counts[1] != widths.size())) return false;
        for (unsigned symbol = 0; symbol < widths.size(); ++symbol) {
            if (widths[symbol]) symbols[start[widths[symbol]]++] = symbol;
        }
        return true;
    }

    unsigned decode(Bits& bits) const {
        unsigned code = 0, first = 0, start = 0;
        for (unsigned width = 1; width <= 15; ++width) {
            code = (code << 1) | bits.read(1);
            if (code - first < counts[width]) return symbols[start + code - first];
            start += counts[width];
            first = (first + counts[width]) << 1;
        }
        bits.ok = false;
        return 0;
    }
};

bool build_trees(Bits& bits, bool fixed, Tree& literals, Tree& distances) {
    std::array<unsigned, 320> widths{};
    unsigned nl = 288, nd = 32;
    if (fixed) {
        std::fill_n(widths.begin(), 144, 8);
        std::fill_n(widths.begin() + 144, 112, 9);
        std::fill_n(widths.begin() + 256, 24, 7);
        std::fill_n(widths.begin() + 280, 8, 8);
        std::fill_n(widths.begin() + 288, 32, 5);
    } else {
        nl = bits.read(5) + 257;
        nd = bits.read(5) + 1;
        const unsigned nc = bits.read(4) + 4;
        if (nl > 286) return false;
        constexpr unsigned order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        std::array<unsigned, 19> lengths{};
        for (unsigned i = 0; i < nc; ++i) lengths[order[i]] = bits.read(3);
        Tree codes;
        if (!codes.build(lengths, true)) return false;
        for (unsigned i = 0; i < nl + nd;) {
            const auto symbol = codes.decode(bits);
            if (!bits.ok || (symbol == 16 && !i)) return false;
            if (symbol <= 15) {
                widths[i++] = symbol;
            } else {
                const auto width = symbol == 16 ? widths[i - 1] : 0;
                const auto count = symbol == 18 ? 11 + bits.read(7) : 3 + bits.read(symbol == 16 ? 2 : 3);
                if (count > nl + nd - i) return false;
                std::fill_n(widths.data() + i, count, width);
                i += count;
            }
        }
    }
    return widths[256] && literals.build(std::span(widths).first(nl)) &&
           distances.build(std::span(widths).subspan(nl, nd));
}

bool coded_block(Bits& bits, bool fixed, unsigned window, std::uint64_t size, std::vector<std::uint8_t>& out) {
    Tree literals, distances;
    if (!build_trees(bits, fixed, literals, distances)) return false;
    constexpr unsigned bases[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    for (;;) {
        const auto symbol = literals.decode(bits);
        if (!bits.ok || symbol > 285) return false;
        if (symbol == 256) return true;
        if (symbol < 256) {
            if (out.size() == size) return false;
            out.push_back(static_cast<std::uint8_t>(symbol));
        } else {
            const auto index = symbol - 257;
            const auto extra = index < 8 || index == 28 ? 0 : index / 4 - 1;
            const auto length = bases[index] + bits.read(extra);
            const auto d = distances.decode(bits);
            if (!bits.ok || d >= 30 || length > size - out.size()) return false;
            const auto shift = d < 4 ? 0 : d / 2 - 1;
            const auto distance = d < 4 ? d + 1 : ((2 + (d & 1)) << shift) + 1 + bits.read(shift);
            if (!bits.ok || distance > out.size() || distance > window) return false;
            for (unsigned i = 0; i < length; ++i) out.push_back(out[out.size() - distance]);
        }
    }
}

// Decodes the blocks of one deflate stream. `bits.bytes` then starts at the
// first byte after it.
bool blocks(Bits& bits, unsigned window, std::uint64_t size, std::vector<std::uint8_t>& out) {
    unsigned last;
    do {
        last = bits.read(1);
        const auto type = bits.read(2);
        if (type == 0) {
            bits.read(bits.available);
            const auto length = bits.read(16);
            if ((length ^ bits.read(16)) != 65535 || length > size - out.size() ||
                length > bits.bytes.size()) return false;
            const auto stored = bits.bytes.first(length);
            out.insert(out.end(), stored.begin(), stored.end());
            bits.bytes = bits.bytes.subspan(length);
        } else if (type == 3 || !coded_block(bits, type == 1, window, size, out)) {
            return false;
        }
    } while (bits.ok && !last);
    return bits.ok;
}

std::uint32_t crc32(std::span<const std::uint8_t> bytes) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> entries{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            auto value = i;
            for (int bit = 0; bit < 8; ++bit) value = (value >> 1) ^ (0xedb88320U & (0U - (value & 1U)));
            entries[i] = value;
        }
        return entries;
    }();
    std::uint32_t crc = 0xffffffffU;
    for (const auto byte : bytes) crc = (crc >> 8) ^ table[(crc ^ byte) & 255];
    return ~crc;
}

std::uint32_t little32(std::span<const std::uint8_t> bytes) {
    return std::uint32_t{bytes[0]} | std::uint32_t{bytes[1]} << 8 | std::uint32_t{bytes[2]} << 16 |
           std::uint32_t{bytes[3]} << 24;
}

} // namespace

bool inflate_zlib(std::span<const std::uint8_t> input, std::uint64_t size, std::vector<std::uint8_t>& out) {
    if (input.size() < 6 || (input[0] & 15) != 8 || input[0] >> 4 > 7 ||
        (input[0] * 256 + input[1]) % 31 || (input[1] & 32) || size > out.max_size()) return false;
    const unsigned window = 256U << (input[0] >> 4);
    Bits bits{input.subspan(2, input.size() - 6)};
    if (!blocks(bits, window, size, out) || !bits.bytes.empty() || out.size() != size) return false;
    unsigned a = 1, b = 0;
    for (const auto byte : out) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    std::uint32_t checksum = 0;
    for (auto byte : input.last(4)) checksum = checksum * 256 + byte;
    return checksum == (b << 16 | a);
}

bool inflate_gzip(std::span<const std::uint8_t> input, std::vector<std::uint8_t>& out) {
    out.clear();
    if (input.empty()) return false;
    // RFC 1952: members follow one another; each ends with its CRC-32 and size.
    while (!input.empty()) {
        if (input.size() < 18 || input[0] != 0x1f || input[1] != 0x8b || input[2] != 8 || (input[3] & 0xe0))
            return false;
        const unsigned flags = input[3];
        std::size_t at = 10;
        if (flags & 4) {
            if (input.size() < at + 2) return false;
            at += 2 + (std::size_t{input[at]} | std::size_t{input[at + 1]} << 8);
        }
        for (const unsigned text : {8U, 16U}) {
            if (!(flags & text)) continue;
            while (at < input.size() && input[at]) ++at;
            ++at;
        }
        if (flags & 2) at += 2;
        if (at >= input.size()) return false;
        const auto start = out.size();
        Bits bits{input.subspan(at)};
        if (!blocks(bits, 32768, out.max_size(), out) || bits.bytes.size() < 8) return false;
        const auto member = std::span(out).subspan(start);
        if (little32(bits.bytes) != crc32(member) ||
            little32(bits.bytes.subspan(4)) != static_cast<std::uint32_t>(member.size())) return false;
        input = bits.bytes.subspan(8);
    }
    return true;
}

std::optional<std::string> read_input_file(const std::filesystem::path& path, std::string_view what,
                                           Diagnostics& diagnostics) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        diagnostics.command_error("cannot read " + std::string(what) + " '" + path.string() + "'");
        return std::nullopt;
    }
    // Few large reads: a network file system answers each of them slowly.
    std::string text;
    for (std::size_t size = 0, block = std::size_t{1} << 20;; block = size) {
        text.resize(size + block);
        stream.read(text.data() + size, static_cast<std::streamsize>(block));
        size += static_cast<std::size_t>(stream.gcount());
        if (stream) continue;
        text.resize(size);
        break;
    }
    const std::span bytes(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    const auto starts = [&](std::initializer_list<std::uint8_t> magic) {
        return bytes.size() >= magic.size() && std::equal(magic.begin(), magic.end(), bytes.begin());
    };
    const bool zstd = starts({0x28, 0xb5, 0x2f, 0xfd}) ||
                      (bytes.size() >= 4 && (bytes[0] & 0xf0) == 0x50 && starts({bytes[0], 0x2a, 0x4d, 0x18}));
    const bool gzip = starts({0x1f, 0x8b});
    if (!zstd && !gzip) return text;
    std::vector<std::uint8_t> decoded;
    if (zstd ? !inflate_zstd_frames(bytes, decoded) : !inflate_gzip(bytes, decoded)) {
        diagnostics.command_error(std::string(what) + " '" + path.string() + "' is not valid " +
                                  (zstd ? "zstd" : "gzip") + " data");
        return std::nullopt;
    }
    return std::string(decoded.begin(), decoded.end());
}

} // namespace cross
