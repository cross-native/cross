// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/vector_forms.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/vector_operations.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>

namespace cross::x86_64 {

// Packed integer forms the emitter can issue at one width. Allocation
// consults the same table so a colored vector value never reaches an
// operation that would be chunked or expanded through its spill home.
std::optional<unsigned> packed_vector_compare_predicate(
    machine::TargetOpcodeId opcode) {
    switch (decode_opcode(opcode)) {
    case Opcode::VcmpEq: return 0;
    case Opcode::VcmpNe: return 4;
    case Opcode::VcmpSlt:
    case Opcode::VcmpUlt: return 1;
    case Opcode::VcmpSle:
    case Opcode::VcmpUle: return 2;
    case Opcode::VcmpSgt:
    case Opcode::VcmpUgt: return 6;
    case Opcode::VcmpSge:
    case Opcode::VcmpUge: return 5;
    default: break;
    }
    return std::nullopt;
}

bool packed_integer_operation_supported(const Subtarget& subtarget,
                                        machine::TargetOpcodeId opcode,
                                        unsigned element_bits,
                                        unsigned width,
                                        bool immediate_shift) {
    using O = CostedVectorOperation;
    O operation{};
    switch (decode_opcode(opcode)) {
    case Opcode::Vadd: operation = O::Add; break;
    case Opcode::Vsub: operation = O::Subtract; break;
    case Opcode::Vand: operation = O::BitAnd; break;
    case Opcode::Vor: operation = O::BitOr; break;
    case Opcode::Vxor: operation = O::BitXor; break;
    case Opcode::Vmul:
    case Opcode::VmulImm: operation = O::Multiply; break;
    case Opcode::Vshl: operation = O::ShiftLeft; break;
    case Opcode::VshrS: operation = O::ShiftRightArithmetic; break;
    case Opcode::VshrU: operation = O::ShiftRightLogical; break;
    default:
        if (!packed_vector_compare_predicate(opcode)) return false;
        operation = O::Compare;
        break;
    }
    return packed_integer_operation(subtarget, operation, element_bits,
                                    width, immediate_shift);
}

// Packed-integer selection uses VEX or EVEX forms, which accept any memory
// operand alignment, above 128 bits or with AVX2. The legacy-SSE forms
// selected otherwise fault on a memory operand that is not 16-byte aligned.
bool vex_packed_integer_form(const Subtarget& subtarget, unsigned width) {
    return width != 128 || subtarget.has_feature(Feature::Avx2);
}

PermutationWord permutation_word(InstructionCostId id) {
    switch (static_cast<x86_64::Instruction>(id.value)) {
#define SHARED_WORD(name, mnemonic, layout) \
    case x86_64::Instruction::name: return {Opcode::Simd##name, PermutationWord::layout};
#define NEW_WORD SHARED_WORD
#include "target/x86_64/permutation_words.def"
#undef NEW_WORD
#undef SHARED_WORD
    default: std::abort();
    }
}

bool vector_select_blend(const Subtarget& subtarget, unsigned element_bits) {
    return subtarget.has_feature(Feature::Avx) &&
           (element_bits >= 32 || subtarget.has_feature(Feature::Avx2));
}

VectorShape vector_shape(const machine::Instruction& value) {
    for (auto operand = value.operands.rbegin();
         operand != value.operands.rend(); ++operand) {
        if (const auto* metadata =
                std::get_if<machine::ImmediateOperand>(&*operand)) {
            return {
                static_cast<unsigned>(metadata->value),
                static_cast<unsigned>(metadata->high & 0xffffffffULL),
                (metadata->high & (1ULL << 32U)) != 0,
                metadata->is_signed,
            };
        }
    }
    return {};
}

unsigned memory_vector_width(const Subtarget& subtarget, machine::Register value) {
    if (value.mode.bits >= 512 && subtarget.has_feature(Feature::Avx512f)) {
        return 512;
    }
    if (value.mode.bits >= 256 && subtarget.has_feature(Feature::Avx)) {
        return 256;
    }
    return 128;
}

unsigned preferred_vector_width(const CompilerOptions& options) {
    const auto preference = resolved_text(
        options, "m.prefer-vector-width", "none");
    return preference == "128" ? 128U
         : preference == "256" ? 256U
         : 512U;
}

// Native SLP views the low two singles of a packed register as the
// corresponding scalar ABI or memory carrier. The other two lanes have
// no consumers. A vector conversion has two shape operands instead.
bool low_vector_view(const machine::Instruction& instruction) {
    if (instruction.opcode != Opcode::Vcast || instruction.operands.size() != 2 ||
        instruction.uses.size() != 1 || instruction.defs.size() != 1) return false;
    const auto in = instruction.uses.front().mode.bits, out = instruction.defs.front().mode.bits;
    const auto* shape = std::get_if<machine::ImmediateOperand>(&instruction.operands.back());
    if (!shape) return false;
    const auto low = std::min(in, out);
    return std::max(in, out) == 128 &&
        ((low == 64 && shape->value == 32 && (shape->high & (1ULL << 32U))) ||
         (low < 128 && shape->value * (shape->high & 0xffffffffU) == low));
}

bool packed_word_extension(const machine::Instruction& instruction, const machine::Function& function,
                           const Subtarget& subtarget, const CompilerOptions& options) {
    if (instruction.opcode != Opcode::Vcast || instruction.defs.size() != 1 ||
        (instruction.uses.size() != 1 && instruction.uses.size() != 2) ||
        instruction.operands.size() != instruction.uses.size() + 2) return false;
    const auto* from = std::get_if<machine::ImmediateOperand>(&instruction.operands[1]);
    const auto* to = std::get_if<machine::ImmediateOperand>(&instruction.operands[2]);
    if (!from || !to || from->high != to->high ||
        (from->value != 32 && from->value != 16 && from->value != 8)) return false;
    const auto wide = subtarget.has_feature(Feature::Avx2) && preferred_vector_width(options) >= 256 &&
                      options.optimize_for == OptimizationGoal::Speed;
    const bool quarter = from->value == 8 && to->value == 32 && from->high == 8 && wide;
    if (!quarter && to->value != 2 * from->value) return false;
    if (from->high * from->value == 64) {
        const auto input = instruction.uses.front();
        return input.kind == machine::RegisterKind::Virtual && input.mode.bits == 64 &&
               function.virtual_register_classes[input.id] == machine::VirtualRegisterClass::Floating;
    }
    return from->value * from->high == 128 && wide;
}

unsigned integer_operation_width(const Subtarget& subtarget, const CompilerOptions& options,
                                 const machine::Instruction& value, const VectorShape& shape) {
    const auto total = static_cast<unsigned>(
        value.defs.front().mode.bits);
    const auto preferred = preferred_vector_width(options);
    const bool immediate_shift =
        (value.opcode == Opcode::Vshl ||
         value.opcode == Opcode::VshrS ||
         value.opcode == Opcode::VshrU) &&
        value.uses.size() == 1 && value.operands.size() >= 3 &&
        std::holds_alternative<machine::ImmediateOperand>(
            value.operands[1]);
    if (preferred >= 512 && total >= 512 &&
        packed_integer_operation_supported(subtarget, value.opcode, shape.element_bits, 512, immediate_shift)) {
        return 512;
    }
    if (preferred >= 256 && total >= 256 &&
        packed_integer_operation_supported(subtarget, value.opcode, shape.element_bits, 256, immediate_shift)) {
        return 256;
    }
    if (packed_integer_operation_supported(subtarget, value.opcode, shape.element_bits, 128, immediate_shift)) {
        return 128;
    }
    return 0;
}

unsigned floating_operation_width(const Subtarget& subtarget,
                                  const CompilerOptions& options, machine::Register result) {
    const auto total = result.mode.bits;
    const auto preferred = preferred_vector_width(options);
    if (preferred >= 512 && total >= 512 &&
        subtarget.has_feature(Feature::Avx512f)) {
        return 512;
    }
    if (preferred >= 256 && total >= 256 &&
        subtarget.has_feature(Feature::Avx)) return 256;
    return 128;
}

} // namespace cross::x86_64
