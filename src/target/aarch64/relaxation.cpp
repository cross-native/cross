// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/relaxation.hpp"

#include "backend/native/branch_relaxation.hpp"
#include "target/aarch64/machine.hpp"

namespace cross::aarch64 {

void relax_branches(machine::Function& function, std::int64_t jump_reach) {
    const native::BranchRelaxation target{
        .jump_reach = jump_reach,
        .reach = [](machine::TargetOpcodeId opcode) -> std::int64_t {
            switch (decode_opcode(opcode)) {
            case Opcode::BCond:
            case Opcode::Cbz:
            case Opcode::Cbnz: return 1 << 20;
            case Opcode::Tbz:
            case Opcode::Tbnz: return 1 << 15;
            default: return 0;
            }
        },
        .target_index = [](machine::TargetOpcodeId opcode) -> std::size_t {
            return opcode == Opcode::Tbz || opcode == Opcode::Tbnz ? 2 : 1;
        },
        .invert = [](machine::Instruction& branch) {
            switch (decode_opcode(branch.opcode)) {
            case Opcode::BCond: std::get<machine::ImmediateOperand>(branch.operands[0]).value ^= 1U; break;
            case Opcode::Cbz: branch.opcode = Opcode::Cbnz; break;
            case Opcode::Cbnz: branch.opcode = Opcode::Cbz; break;
            case Opcode::Tbz: branch.opcode = Opcode::Tbnz; break;
            case Opcode::Tbnz: branch.opcode = Opcode::Tbz; break;
            default: break;
            }
        },
    };
    native::relax_branches(function, target_facts(), target);
}

} // namespace cross::aarch64
