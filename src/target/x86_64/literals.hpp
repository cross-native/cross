// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/instructions.hpp"

#include <cstdint>

namespace cross::x86_64 {

machine::LiteralPoolOperand scalar_literal(machine::ImmediateOperand value);

machine::LiteralPoolOperand vector_pool_entry(const machine::Instruction& instruction);

enum class DoubleConstantSelect { Blend, ConditionalMove, MaskedXor, Indexed };

struct DoubleSelectMask {
    std::uint64_t bits;
    unsigned shift;
};

DoubleSelectMask double_select_mask(std::uint64_t difference);

bool optimizing_for_size(const CompilerOptions& options);

bool double_literal_pool(const CompilerOptions& options);

} // namespace cross::x86_64
