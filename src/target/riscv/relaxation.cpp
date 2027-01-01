// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/machine.hpp"

#include "backend/native/branch_relaxation.hpp"

namespace cross::riscv {
namespace {

// The most bytes that a final word takes. An assembler or a linker can only
// shorten it.
std::int64_t most_bytes(const machine::Instruction& i) {
    if (i.frame_effect) return 16;
    switch (decode(i.opcode)) {
    case Opcode::Atomic: return 176;
    case Opcode::Ret: return 20; // An interrupt handler restores more first.
    case Opcode::SoftMultiply: case Opcode::SoftDivide: case Opcode::StackAllocate: return 48;
    case Opcode::Constant: {
        const auto value = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(i.operands.front()).value);
        return value == static_cast<std::int32_t>(value) ? 8 : 32;
    }
    case Opcode::DescriptorTLS: return 16;
    case Opcode::LocalTLS: case Opcode::InitialTLS: case Opcode::FloatSelect: return 12;
    case Opcode::Address: case Opcode::GotAddress: case Opcode::Branch: case Opcode::J: case Opcode::Call: return 8;
    default: return 4;
    }
}

} // namespace

void relax_branches(machine::Function& function, std::int64_t jump_reach) {
    std::int64_t size = 0;
    for (const auto& block : function.blocks) for (const auto& i : block.instructions)
        if (facts(0).emits_word(i)) size += most_bytes(i);
    if (size < jump_reach) return;
    // An assembler turns a branch beyond 4 KiB into one that skips a JAL.
    const native::BranchRelaxation target{
        .jump_reach = jump_reach,
        .reach = [](machine::TargetOpcodeId op) -> std::int64_t { return op == Opcode::Branch ? (1 << 20) - 8 : 0; },
        .target_index = [](machine::TargetOpcodeId) -> std::size_t { return 3; },
        .invert = [](machine::Instruction& branch) {
            std::get<machine::ImmediateOperand>(branch.operands[0]).value ^= 1;
        },
        .bytes = most_bytes,
    };
    native::relax_branches(function, facts(0), target);
}

} // namespace cross::riscv
