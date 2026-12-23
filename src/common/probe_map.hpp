// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross::sample {

inline constexpr std::uint32_t probe_version = 1;
inline constexpr std::uint32_t probe_map_version = 2;
inline constexpr std::string_view probe_map_section = ".debug_cross_probes";
inline constexpr std::string_view probe_identity_section = ".debug_cross_probe_identity";

enum class ProbeKind : std::uint32_t {
    Root, Cold, Block, Call, InlineCall
};

inline constexpr std::uint32_t probe_anchor_slot = 1;

struct ProbeFunction {
    std::string name;
    std::string identity;
    std::uint64_t checksum{};
    bool defined{};
};

struct ProbeFrame {
    std::uint32_t call{};
    ProbeFunction function;
};

struct ProbeAnchor {
    ProbeKind kind{};
    std::uint32_t probe{};
    ProbeFunction root;
    std::vector<ProbeFrame> path;
    std::string target;
    std::uint32_t flags{};
    std::uint32_t size{};
    std::uint32_t fingerprint{};
};

struct ProbePart {
    ProbeFunction function;
    std::uint64_t offset{};
    bool cold{};
    std::optional<std::uint64_t> profile_signature{};
};

} // namespace cross::sample
