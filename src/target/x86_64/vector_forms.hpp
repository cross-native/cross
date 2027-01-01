// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <optional>

namespace cross::x86_64 {

std::optional<unsigned> packed_vector_compare_predicate(
    machine::TargetOpcodeId opcode);

bool packed_integer_operation_supported(const Subtarget& subtarget,
                                        machine::TargetOpcodeId opcode,
                                        unsigned element_bits,
                                        unsigned width,
                                        bool immediate_shift);

bool vex_packed_integer_form(const Subtarget& subtarget, unsigned width);

struct PermutationWord {
    enum Form { Unary, Binary, Immediate, Shift, Convert };
    Opcode opcode;
    Form form;
};

PermutationWord permutation_word(InstructionCostId id);

struct VectorShape {
    unsigned element_bits{};
    unsigned lanes{};
    bool floating{};
    bool signed_integer{};
};

bool vector_select_blend(const Subtarget& subtarget, unsigned element_bits);

VectorShape vector_shape(const machine::Instruction& value);

unsigned memory_vector_width(const Subtarget& subtarget, machine::Register value);

unsigned preferred_vector_width(const CompilerOptions& options);

bool low_vector_view(const machine::Instruction& instruction);

bool packed_word_extension(const machine::Instruction& instruction, const machine::Function& function,
                           const Subtarget& subtarget, const CompilerOptions& options);

unsigned integer_operation_width(const Subtarget& subtarget, const CompilerOptions& options,
                                 const machine::Instruction& value, const VectorShape& shape);

unsigned floating_operation_width(const Subtarget& subtarget,
                                  const CompilerOptions& options, machine::Register result);

} // namespace cross::x86_64
