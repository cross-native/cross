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
    // The target's name in diagnostics and in local labels.
    std::string_view name;
    std::string_view label_name;
    // The widths of a general register and of a floating-point and vector
    // register.
    unsigned word_bits{};
    unsigned vector_bits{};
    unsigned stack_alignment{16};
    std::uint32_t stack_pointer{};
    std::uint32_t frame_pointer{};
    std::uint32_t link_register{};
    std::optional<std::uint32_t> zero_register;
    // Registers that a branch can overwrite on its way to a distant or
    // replaceable symbol, and all that a call changes whatever its callee
    // does.
    std::array<std::uint32_t, 2> branch_scratch{};
    std::vector<std::uint32_t> call_scratch;
    // Stack allocation overwrites two general temporaries, followed by
    // any fixed clobbers, in addition to SP and its result.
    std::vector<std::uint32_t> allocation_scratch;
    // Whether the frame can hold the register words of a record argument
    // directly below its words on the stack.
    bool completes_split_records{};
    // Registers in which a function can return the final cells of its
    // parameters, best first.
    std::vector<std::string_view> cell_registers;
    // The storage that a model register name gives; whether it is a
    // floating-point and vector register; and whether values can travel in
    // it between functions.
    std::optional<std::uint32_t> (*unit)(std::string_view name){};
    bool (*floating)(std::uint32_t unit){};
    bool (*transports)(std::uint32_t unit){};
    // The number of a register in debug and unwind information.
    unsigned (*dwarf_register)(std::uint32_t unit){};
    // Whether an assembler can read the bare name of a symbol as a register
    // or a keyword.
    bool (*needs_symbol_quotes)(std::string_view name){};
    // The directives of data of 1, 2, 4, and 8 bytes.
    std::array<std::string_view, 4> data_directives;
    machine::TargetOpcodeId phi;
    machine::TargetOpcodeId stack_address;
    machine::TargetOpcodeId copy_loop;
    machine::TargetOpcodeId builtin;
    machine::TargetOpcodeId patch_load;
    machine::TargetOpcodeId read_stack_pointer;
    machine::TargetOpcodeId stack_save;
    machine::TargetOpcodeId stack_allocate;
    machine::TargetOpcodeId stack_restore;
    // Final words (word_selection.hpp): transfers of control, a label of
    // local code, and what -g keeps of an instruction whose own words follow
    // or vanish and of a frame exit; and whether an instruction is a word at
    // all.
    machine::TargetOpcodeId jump;
    machine::TargetOpcodeId jump_register;
    machine::TargetOpcodeId call;
    machine::TargetOpcodeId call_register;
    machine::TargetOpcodeId leave;
    machine::TargetOpcodeId label;
    machine::TargetOpcodeId debug_anchor;
    machine::TargetOpcodeId debug_exit;
    bool (*emits_word)(const machine::Instruction& instruction){};
};

} // namespace cross::native
