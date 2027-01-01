// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/literals.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/instructions.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cross::x86_64 {

machine::LiteralPoolOperand scalar_literal(machine::ImmediateOperand value) {
    return {value, {}, 0, machine::LiteralPoolKind::Floating};
}

machine::LiteralPoolOperand vector_pool_entry(const machine::Instruction& instruction) {
    machine::LiteralPoolOperand literal{{}, {}, 0, machine::LiteralPoolKind::Vector};
    std::vector<std::uint64_t> words;
    unsigned offset = 0;
    for (std::size_t i = 0; i + 1 < instruction.operands.size(); ++i) {
        const auto& lane = std::get<machine::ImmediateOperand>(instruction.operands[i]);
        for (unsigned byte = 0; byte < lane.mode.bits / 8U; ++byte, ++offset) {
            if (offset % 8U == 0) words.push_back(0);
            words.back() |= ((lane.value >> (8U * byte)) & 255U) << (8U * (offset % 8U));
        }
    }
    literal.value = {words.front(), words.size() > 1 ? words[1] : 0,
                     {static_cast<std::uint16_t>(offset * 8U)}};
    if (words.size() > 2) literal.trailing_words.assign(words.begin() + 2, words.end());
    return literal;
}

DoubleSelectMask double_select_mask(std::uint64_t difference) {
    if (std::in_range<std::int32_t>(static_cast<std::int64_t>(difference)))
        return {difference, 0};
    const auto shift = static_cast<unsigned>(std::countr_zero(difference));
    return {difference >> shift, shift};
}

bool optimizing_for_size(const CompilerOptions& options) {
    return options.optimize_for == OptimizationGoal::Size ||
           options.optimize_for == OptimizationGoal::MinimumSize;
}

bool double_literal_pool(const CompilerOptions& options) {
    return options.code_model != CodeModel::Medium &&
           options.code_model != CodeModel::Large;
}

} // namespace cross::x86_64
