// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <span>
#include <string>

namespace cross {

struct MemoryLocations {
    bool arguments{};
    bool inaccessible{};
    [[nodiscard]] bool empty() const { return !arguments && !inaccessible; }
};

struct MemoryEffects {
    MemoryLocations reads;
    MemoryLocations writes;
    bool reads_any{};
};

[[nodiscard]] std::optional<MemoryEffects> declared_effects(std::span<const std::string> clauses);

} // namespace cross
