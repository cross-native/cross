// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/abi_lowering.hpp"

namespace cross {

// A register cursor is stored as base + stride * position. The area
// holding its registers can have a different origin and stride.
struct VariadicCursor {
    const AbiVariadicField* field{};
    std::size_t capacity{};
    std::size_t advance{};
};

struct VariadicPiece {
    std::size_t cursor{};
    const AbiVariadicField* area{};
    std::int64_t displacement{};
    std::size_t scale{};
    unsigned offset{};
    unsigned bytes{};
    bool f32_register{};
};

struct VariadicArgument {
    // For a linear list, the cursor itself is the next address.
    const AbiVariadicField* stack{};
    std::size_t stack_alignment{};
    // Of the first piece of a value that its rule splits, on the stack.
    std::size_t partial_alignment{1};
    std::size_t stack_size{};
    std::size_t stack_offset{};
    std::size_t cursor_alignment{};
    AbiRegisterFailure failure{};
    bool indirect{};
    std::vector<VariadicCursor> cursors;
    std::vector<VariadicPiece> pieces;
};

std::optional<VariadicArgument> classify_variadic_read(
    const AbiEntry& abi, const AbiVariadicState& state,
    const AbiValue& value, AbiFeatureSet features);

} // namespace cross
