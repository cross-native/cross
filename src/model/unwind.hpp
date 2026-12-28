// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cross {

enum class UnwindFormat { Cfi, Seh, Ehabi, Records };

enum class UnwindFact {
    Start, End, Length, CfaRegister, CfaOffset, FrameRegister, FrameOffset,
    ReturnAddress, SavedMask, SaveBase, Save,
};

struct UnwindField {
    std::string name;
    UnwindFact fact{};
    std::string reg;
    unsigned width{};
    bool is_signed{};
    unsigned scale{1};
    std::optional<std::uint64_t> absent;
    bool pc_relative{};
};

struct UnwindEntry {
    std::string canonical_name;
    std::string source;
    UnwindFormat format{};
    std::string section;
    bool ranges{};
    std::optional<std::vector<std::string>> cfa_registers;
    std::vector<std::string> frame_registers;
    std::vector<std::string> registers;
    bool all_saves{true};
    // Address difference between successive listed saves, zero if unconstrained.
    std::int64_t stride{};
    std::vector<UnwindField> fields;
};

} // namespace cross
