// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/sample_profile.hpp"

namespace cross::sample {

struct TemporalRange {
    std::uint64_t body_size{}, offset{}, length{};
    bool relative{};
};

struct TemporalPiece {
    std::string function;
    std::uint64_t visits{};
    std::optional<Key> line;
    std::vector<TemporalRange> ranges;
};

struct TemporalProfile {
    std::vector<TemporalPiece> pieces;
    // Sorted by peer, with each undirected edge in both adjacency lists.
    using Neighbors = std::vector<std::pair<std::size_t, std::uint64_t>>;
    std::vector<Neighbors> edges;
};

std::optional<TemporalProfile> read_temporal(const std::filesystem::path& path, Diagnostics& diagnostics);

} // namespace cross::sample
