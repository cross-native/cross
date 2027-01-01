// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>

namespace cross {

using OperandNames = std::unordered_map<std::string, unsigned>;

enum class CacheKind { Instruction, Data, Unified };
enum class CacheReplacement { Unknown, Lru, PseudoLru, Fifo, Random, Lrf };

inline std::string_view cache_kind_name(CacheKind kind) {
    switch (kind) {
    case CacheKind::Instruction: return "instruction";
    case CacheKind::Data: return "data";
    case CacheKind::Unified: return "unified";
    }
    return {};
}

inline std::string_view cache_replacement_name(CacheReplacement replacement) {
    switch (replacement) {
    case CacheReplacement::Unknown: return "unknown";
    case CacheReplacement::Lru: return "lru";
    case CacheReplacement::PseudoLru: return "pseudo-lru";
    case CacheReplacement::Fifo: return "fifo";
    case CacheReplacement::Random: return "random";
    case CacheReplacement::Lrf: return "lrf";
    }
    return {};
}

struct CpuCache {
    std::string name;
    unsigned source_line{};
    unsigned level{};
    CacheKind kind{};
    std::uint64_t size{};
    unsigned line{};
    std::uint64_t ways{};
    bool fully_associative{};
    CacheReplacement replacement{};

    bool operator==(const CpuCache& other) const {
        return std::tie(level, kind, size, line, ways, fully_associative,
                        replacement) ==
               std::tie(other.level, other.kind, other.size, other.line,
                        other.ways, other.fully_associative, other.replacement);
    }
};

struct CpuMemory {
    std::string name;
    unsigned source_line{};
    std::uint64_t size{};
    std::optional<std::uint64_t> address;
    bool code{};
    bool data{};

    bool operator==(const CpuMemory& other) const {
        return std::tie(size, address, code, data) ==
               std::tie(other.size, other.address, other.code, other.data);
    }
};

} // namespace cross
