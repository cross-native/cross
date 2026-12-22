// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace cross::native {

// What the shared code needs to know about a target's registers and opcodes.
struct TargetFacts {
    // The target's name in diagnostics.
    std::string_view name;
    // The widths of a general register and of a floating-point and vector
    // register.
    unsigned word_bits{};
    unsigned vector_bits{};
    std::uint32_t stack_pointer{};
    std::uint32_t frame_pointer{};
    std::uint32_t link_register{};
    std::optional<std::uint32_t> zero_register;
    // Registers that a branch can overwrite on its way to a distant or
    // replaceable symbol, and all that a call changes whatever its callee
    // does.
    std::array<std::uint32_t, 2> branch_scratch{};
    std::vector<std::uint32_t> call_scratch;
    // Registers in which a function can return the final cells of its
    // parameters, best first.
    std::vector<std::string_view> cell_registers;
    // The storage that a model register name gives; whether it is a
    // floating-point and vector register; and whether values can travel in
    // it between functions.
    std::optional<std::uint32_t> (*unit)(std::string_view name){};
    bool (*floating)(std::uint32_t unit){};
    bool (*transports)(std::uint32_t unit){};
    machine::TargetOpcodeId phi;
    machine::TargetOpcodeId stack_address;
    machine::TargetOpcodeId copy_loop;
};

} // namespace cross::native
