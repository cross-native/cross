// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/literals.hpp"
#include "backend/native/literal_pool.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"

#include <cstdint>
#include <optional>

namespace cross::mips {

namespace detail {

// The instructions LI of a word is: one for a 16-bit word or one whose low
// half is zero, else two (the expansion of LLVM MC and GNU as).
unsigned word_instructions(std::uint32_t word) {
    const auto value = static_cast<std::int32_t>(word);
    return (value >= -32768 && value <= 32767) || word <= 0xffffU ||
                   (word & 0xffffU) == 0
               ? 1U : 2U;
}

// Whether one LI materializes a constant of `bits` bits: a word that a
// 16-bit form or LUI alone loads, sign-extended where it is wider.
bool single_instruction_constant(std::uint64_t low, std::uint64_t high, unsigned bits) {
    const auto word = static_cast<std::int32_t>(static_cast<std::uint32_t>(low));
    return high == 0 && word_instructions(static_cast<std::uint32_t>(word)) == 1 &&
        (bits <= 32 || static_cast<std::int64_t>(low) == word);
}

const DataBaseOptions* literal_data_base(const CompilerOptions& options) {
    // The integer and floating pools share one section for both widths.
    return native::literal_data_base(options, 8);
}

namespace {

unsigned immediate_instructions(std::uint64_t value) {
    const auto low = static_cast<std::uint32_t>(value);
    if (static_cast<std::int64_t>(value) == static_cast<std::int32_t>(low))
        return word_instructions(low);
    return word_instructions(static_cast<std::uint32_t>(value >> 32U)) +
           ((low >> 16U) != 0 ? 3U : 1U) + ((low & 0xffffU) != 0 ? 1U : 0U);
}

// Charge both the load sequence and a complete copy of the constant,
// even if another use in the unit could share it.
std::optional<unsigned> literal_words(const CompilerOptions& options, unsigned address_bits,
                                      unsigned data_words, bool split_load) {
    if (!options.machine_combine ||
        (options.optimize_for != OptimizationGoal::Size &&
         options.optimize_for != OptimizationGoal::MinimumSize)) return std::nullopt;
    const bool large = address_bits > 32 && options.code_model == CodeModel::Large;
    unsigned load = literal_data_base(options) ? 1U : large ? 7U : 2U;
    if (split_load) load += 2U;
    return load + data_words;
}

} // namespace

bool prefer_integer_literal(const CompilerOptions& options, unsigned address_bits,
                            const machine::ImmediateOperand& immediate) {
    if (immediate.mode.bits != 64) return false;
    const auto pool = literal_words(options, address_bits, 2, false);
    return pool && *pool < immediate_instructions(immediate.value);
}

bool prefer_float_literal(const CompilerOptions& options, const Subtarget& subtarget,
                          unsigned address_bits, const machine::ImmediateOperand& immediate) {
    const bool single = immediate.mode.bits == 32;
    if (!single && immediate.mode.bits != 64) return false;
    const bool split = !subtarget.has_feature(Feature::Mips2);
    const auto pool = literal_words(options, address_bits, single ? 1U : 2U, split);
    if (!pool) return false;

    // When transferring words into the FPU, break a tie in favour
    // of one floating load. It saves issue slots and the pool entry
    // can be shared. Avoid introducing a GOT setup or a split load.
    const bool pair = !subtarget.has_feature(Feature::Mips3);
    const bool word_transfer = (single || pair) && !split && address_bits == 32 &&
                               pic_model(subtarget, options) == PicModel::None;
    if (single && !word_transfer) return false;
    const auto low = word_instructions(static_cast<std::uint32_t>(immediate.value));
    const auto words = single ? low + 1U : pair
        ? low + word_instructions(static_cast<std::uint32_t>(immediate.value >> 32U)) + 2U
        : immediate_instructions(immediate.value) + 1U;
    return *pool < words || (word_transfer && *pool == words);
}

} // namespace detail

} // namespace cross::mips
