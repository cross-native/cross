// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/relaxation.hpp"

#include "backend/native/branch_relaxation.hpp"
#include "target/powerpc/machine.hpp"

namespace cross::powerpc {

void relax_branches(machine::Function& function, std::int64_t jump_reach) {
    const native::BranchRelaxation target{
        .jump_reach = jump_reach,
        .reach = [](machine::TargetOpcodeId op) -> std::int64_t { return op == Opcode::Bc ? 32768 : 0; },
        .target_index = [](machine::TargetOpcodeId) -> std::size_t { return 1; },
        .invert = [](machine::Instruction& branch) {
            std::get<machine::ImmediateOperand>(branch.operands[0]).value ^= 4;
        },
    };
    native::relax_branches(function, target_facts(), target);
}

} // namespace cross::powerpc
