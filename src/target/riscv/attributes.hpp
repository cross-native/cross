// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace cross::riscv {

struct Attributes {
    std::map<unsigned, unsigned> integers;
    std::map<unsigned, std::string> strings;

    std::vector<std::uint8_t> encode() const {
        std::vector<std::uint8_t> out{'A', 0,0,0,0, 'r','i','s','c','v',0, 1, 0,0,0,0};
        const auto leb = [&](unsigned n) {
            do {
                out.push_back((n & 127) | (n > 127 ? 128 : 0));
                n >>= 7;
            } while (n);
        };
        auto i = integers.begin();
        auto s = strings.begin();
        while (i != integers.end() || s != strings.end()) {
            if (s == strings.end() || (i != integers.end() && i->first < s->first)) {
                leb(i->first);
                leb(i++->second);
            } else {
                leb(s->first);
                out.insert(out.end(), s->second.begin(), s->second.end());
                out.push_back(0);
                ++s;
            }
        }
        for (unsigned j = 0; j < 4; ++j) {
            out[1 + j] = std::uint8_t((out.size() - 1) >> (8 * j));
            out[12 + j] = std::uint8_t((out.size() - 11) >> (8 * j));
        }
        return out;
    }

    bool decode(std::span<const std::uint8_t> bytes) {
        auto length = [&](unsigned pos) {
            std::uint32_t n = 0;
            for (unsigned j = 0; j < 4; ++j) n |= std::uint32_t(bytes[pos + j]) << (8 * j);
            return n;
        };
        if (bytes.size() < 16 || bytes[0] != 'A' || length(1) != bytes.size() - 1 ||
            !std::equal(bytes.begin() + 5, bytes.begin() + 11, "riscv") ||
            bytes[11] != 1 || length(12) != bytes.size() - 11) return false;
        bytes = bytes.subspan(16);
        auto leb = [&](unsigned& value) {
            value = 0;
            for (unsigned shift = 0; !bytes.empty() && shift < 32; shift += 7) {
                const auto byte = bytes.front();
                bytes = bytes.subspan(1);
                if (shift == 28 && byte > 15) return false;
                value |= unsigned(byte & 127) << shift;
                if (!(byte & 128)) return true;
            }
            return false;
        };
        while (!bytes.empty()) {
            unsigned tag{};
            if (!leb(tag)) return false;
            if (tag & 1) {
                const auto end = std::ranges::find(bytes, 0);
                if (end == bytes.end()) return false;
                strings[tag].assign(bytes.begin(), end);
                bytes = bytes.subspan(static_cast<std::size_t>(end - bytes.begin()) + 1);
            } else if (!leb(integers[tag])) return false;
        }
        return true;
    }
};

} // namespace cross::riscv
