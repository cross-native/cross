// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/variable_locations.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/passes.hpp"

#include <iostream>

namespace {
namespace m = cross::machine;
using namespace cross::aarch64;
using Kind = m::InstructionKind;

m::ImmediateOperand imm(unsigned n) { return {n, 0, m::i64}; }

enum class Case {
    Fold, Read, Overwrite, Flags, Clobber, Debug, Phi, Call, PatchCompare, PatchSet, PatchCopy, PatchBranch
};

bool check(Case which, unsigned bits, bool nonzero) {
    m::Function fn;
    fn.blocks.resize(3);
    for (unsigned i = 0; i < 3; ++i) fn.blocks[i].id = {i};
    auto& block = fn.blocks[0];
    block.successors = {{1}, {2}};
    fn.blocks[1].predecessors = fn.blocks[2].predecessors = {{0}};
    const auto source = gpr(4, bits);
    const auto other = gpr(5, bits);
    const auto pred = gpr(9, bits);
    const auto alias = gpr(9, bits == 32 ? 64 : 32);
    const auto flags = flags_register();
    auto& code = block.instructions;
    code.resize(4);
    auto& compare = code[0];
    compare.opcode = machine_opcode(Opcode::Cmp);
    compare.uses = {source, other};
    compare.operands = {m::RegisterOperand{source}, m::RegisterOperand{other}};
    compare.defs = {flags};
    auto& set = code[1];
    set.opcode = machine_opcode(Opcode::Cset);
    set.defs = {pred};
    set.uses = {flags};
    set.operands = {imm(static_cast<unsigned>(Condition::Hi))};
    auto& copy = code[2];
    copy.kind = Kind::Copy;
    copy.uses = {source};
    copy.defs = {other};
    auto& branch = code[3];
    branch.kind = Kind::ConditionalBranch;
    branch.uses = {pred};
    branch.condition_predicate = machine_opcode(Opcode::BranchZero);
    branch.operands = {m::RegisterOperand{pred}, imm(nonzero), m::BlockOperand{{1}}, m::BlockOperand{{2}}};
    switch (which) {
    case Case::Fold: break;
    case Case::Read: copy.uses = {alias}; break;
    case Case::Overwrite: copy.defs = {alias}; break;
    case Case::Flags: copy = compare; break;
    case Case::Clobber: copy.clobbers = {flags}; break;
    case Case::Debug: {
        fn.virtual_registers = {alias.mode};
        fn.virtual_register_assignments.emplace_back(m::PhysicalRegisterId{alias.id});
        m::DebugValue value;
        value.value = m::Register::virtual_register({0}, alias.mode);
        set.defs = {*value.value};
        fn.debug_states = {{value}};
        branch.debug_state = 1;
        break;
    }
    case Case::Phi: {
        auto& phi = fn.blocks[2].instructions.emplace_back();
        phi.opcode = machine_opcode(Opcode::Phi);
        phi.defs = {other};
        phi.operands = {m::BlockOperand{{0}}, m::RegisterOperand{pred}};
        phi.uses = {pred};
        break;
    }
    case Case::Call: {
        auto& call = fn.blocks[1].instructions.emplace_back();
        call.kind = Kind::Call;
        call.live_across_call = {alias};
        call.clobbers = {alias};
        break;
    }
    case Case::PatchCompare: compare.patch.emplace(); break;
    case Case::PatchSet: set.patch.emplace(); break;
    case Case::PatchCopy: copy.patch.emplace(); break;
    case Case::PatchBranch: branch.patch.emplace(); break;
    }
    fold_condition_branches(fn);
    const auto& result = code.back();
    if (which == Case::Debug) {
        cross::native::settle_resolved_locations(fn);
        if (result.debug_state && !fn.debug_states[result.debug_state - 1].empty()) return false;
    } else if (which != Case::Fold)
        return code.size() == 4 && code[1].opcode == Opcode::Cset &&
               result.condition_predicate == Opcode::BranchZero && result.uses.front() == pred;
    return code.size() == 3 && code[1].kind == Kind::Copy && result.condition_predicate.empty() &&
           result.uses.front() == flags && result.operands.size() == 3 &&
           std::get<m::ImmediateOperand>(result.operands[0]).value ==
               static_cast<unsigned>(nonzero ? Condition::Hi : Condition::Ls) &&
           std::get<m::BlockOperand>(result.operands[1]).target.value == 1 &&
           std::get<m::BlockOperand>(result.operands[2]).target.value == 2;
}
} // namespace

int main() {
    for (unsigned bits : {32U, 64U}) for (bool nonzero : {false, true})
        for (auto which : {Case::Fold, Case::Read, Case::Overwrite, Case::Flags, Case::Clobber,
                           Case::Debug, Case::Phi, Case::Call, Case::PatchCompare, Case::PatchSet,
                           Case::PatchCopy, Case::PatchBranch}) {
            if (!check(which, bits, nonzero)) {
                std::cerr << "failed case " << static_cast<int>(which) << " bits " << bits
                          << " nonzero " << nonzero << '\n';
                return 1;
            }
        }
}
