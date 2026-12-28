// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace cross::mir {

// Ranges of complete instructions in a function's output. Directives and
// debug labels between them have no place in instruction identity or cost.
struct EndWord {
    std::uint32_t begin, end;
    unsigned bytes;
    bool slot;
};
struct CodeEnding {
    std::vector<EndWord> words;
    bool cold;
    bool whole;
    bool preceded;
};
struct Endings {
    std::vector<CodeEnding> exits;
    std::vector<std::int64_t> frame;
    unsigned instructions{};
    unsigned alignment{};
    unsigned reach{};
    unsigned jump_bytes{};
    const char* jump{};
    const char* delay{};
};

} // namespace cross::mir
