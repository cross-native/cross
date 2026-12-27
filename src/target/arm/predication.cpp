// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>

namespace cross::arm {
namespace {

using machine::Block;
using machine::Instruction;
using Kind = machine::InstructionKind;

bool anchor(const Instruction& i) {
    return i.opcode == Op::DebugAnchor || i.opcode == Op::DebugExit;
}

bool conditional(const Instruction& i) {
    return i.kind == Kind::ConditionalBranch && i.opcode == Op::Bcc;
}

unsigned condition(const Instruction& i) {
    return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[0]).value);
}

bool plain(Op op) {
    return (op >= Op::Mov && op <= Op::Bfi) || op == Op::AddLsl || op == Op::Literal ||
           (op >= Op::Ldr && op <= Op::Strh) || op == Op::Ldm || op == Op::Stm ||
           op == Op::Ldrd || op == Op::Strd;
}

// A guarded compare must be the last word before the consumer. On the
// skipped path the first comparison already has the required outcome.
std::optional<unsigned> cost(const Block& arm, bool compare) {
    unsigned words = 0;
    bool tested = false;
    for (const auto& i : arm.instructions) {
        if (anchor(i) || &i == &arm.instructions.back()) continue;
        if (tested || i.kind != Kind::Target || i.frame_effect || i.patch || i.condition_predicate.valid() ||
            !i.clobbers.empty() || i.is_volatile_access || i.has_side_effects ||
            std::ranges::find(i.uses, hard(apsr)) != i.uses.end()) return {};
        tested = i.opcode == Op::Cmp || i.opcode == Op::Tst || i.opcode == Op::Cmn || i.opcode == Op::Teq;
        if (!tested && (!plain(opcode(i.opcode)) || std::ranges::find(i.defs, hard(apsr)) != i.defs.end())) return {};
        ++words;
    }
    if (tested != compare) return {};
    return words;
}

void predicate(Instruction& i, unsigned cc) {
    i.condition_predicate = machine::TargetOpcodeId{static_cast<unsigned>(Op::IfEq) + cc};
    i.uses.push_back(hard(apsr));
    for (auto r : i.defs) if (r.id != apsr) i.uses.push_back(r);
}

void guard(Block& arm, unsigned cc) {
    // Either path now passes these PCs. An arm-local value location
    // cannot describe both paths.
    for (auto& i : arm.instructions) {
        i.debug_state = 0;
        if (anchor(i) || &i == &arm.instructions.back()) continue;
        predicate(i, cc);
    }
}

bool profitable(const Block& head, machine::BlockId taken, unsigned first, unsigned second,
                unsigned saved, unsigned penalty, const CompilerOptions& options) {
    if (options.if_conversion_limit_explicit && first + second > options.if_conversion_limit) return false;
    auto p = branch_certain / 2;
    if (head.prediction) {
        const auto& pred = *head.prediction;
        p = taken.value == pred.truth ? pred.taken : branch_certain - pred.taken;
    }
    // Pay for issued words whose predicate fails. Estimate a missed
    // prediction on half the minority edges. Size also credits each
    // instruction removed from the text.
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    const auto extra = first * p + second * (branch_certain - p);
    auto budget = branch_certain + penalty * std::min(p, branch_certain - p) / 2;
    if (size) budget += saved * branch_certain;
    return extra <= budget;
}

} // namespace

std::optional<unsigned> predicate_condition(const Instruction& i) {
    if (i.condition_predicate.valid()) return i.condition_predicate.value - static_cast<unsigned>(Op::IfEq);
    if (i.opcode == Op::ReturnCc) return condition(i);
    if (i.opcode == Op::CmpEq) return Eq;
    if (i.opcode == Op::SubCs) return Cs;
    if (i.opcode == Op::MovCc || i.opcode == Op::Vselect)
        return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[1]).value);
    return {};
}

void predicate_arms(machine::Function& f, const Subtarget& cpu, const CompilerOptions& options) {
    if (!options.if_conversion || !options.register_allocation || cpu.schedule().empty() ||
        (options.if_conversion_limit_explicit && !options.if_conversion_limit)) return;
    const auto penalty = cpu.schedule()[3]; // branch-penalty
    std::vector<Block*> blocks(f.blocks.size());
    for (auto& block : f.blocks) blocks[block.id.value] = &block;
    const auto private_arm = [&](const Block& arm) {
        return arm.id != f.entry && arm.predecessors.size() == 1 && !arm.instructions.empty() &&
               std::ranges::none_of(f.labels, [&](const auto& l) { return l.block == arm.id; });
    };
    for (std::size_t n = 0; n + 1 < f.layout.size(); ++n) {
        auto& head = *blocks[f.layout[n].value];
        if (head.instructions.empty() || !conditional(head.instructions.back())) continue;
        auto& jump = head.instructions.back();
        auto& arm = *blocks[f.layout[n + 1].value];
        auto& taken = *blocks[std::get<machine::BlockOperand>(jump.operands[1]).target.value];
        const auto cc = condition(jump);
        if (taken.id == arm.id || head.cold != arm.cold) continue;
        const auto pays = [&](unsigned fall, unsigned other = 0, unsigned saved = 1) {
            return profitable(head, taken.id, fall, other, saved, penalty, options);
        };
        const bool local = private_arm(arm);
        const bool other = taken.cold == head.cold && private_arm(taken);
        const bool adjacent = n + 2 < f.layout.size() && f.layout[n + 2] == taken.id && taken.cold == arm.cold;
        const auto branch = [](const Block& b) { return b.instructions.back().kind == Kind::Branch; };
        const auto returns = [](const Block& b) { return b.instructions.back().opcode == Op::Return; };
        // Pull a private, out-of-line path in front of its join. It has
        // neither a fallthrough predecessor nor a fallthrough exit.
        const bool remote = other && branch(taken) && taken.instructions.back().opcode == Op::B;
        const auto bring_forward = [&](std::size_t position) {
            const auto dest = f.layout.begin() + static_cast<std::ptrdiff_t>(position);
            const auto at = std::find(dest, f.layout.end(), taken.id);
            if (at == f.layout.end()) return false;
            std::rotate(dest, at, at + 1);
            taken.instructions.back().opcode = {};
            return true;
        };
        // Keep the logical CFG edges for frame and variable tracking,
        // just as for a branch that became a fallthrough.
        if (remote && taken.successors.front() == arm.id) {
            if (auto words = cost(taken, false); words && pays(0, *words, 2) && bring_forward(n + 1)) {
                guard(taken, cc);
                jump.opcode = {};
                continue;
            }
        }
        if (local) {
            auto& end = arm.instructions.back();
            const auto first = cost(arm, conditional(end));
            const bool chain = conditional(end) &&
                ((condition(end) == cc && arm.successors[0] == taken.id) ||
                 (condition(end) == (cc ^ 1) && arm.successors[1] == taken.id));
            if (first && (chain || (branch(arm) && arm.successors.front() == taken.id)) && pays(*first)) {
                guard(arm, cc ^ 1);
                jump.opcode = {};
                continue;
            }
            const bool join = other && branch(arm) && branch(taken) && arm.successors == taken.successors;
            const bool exits = other && returns(arm) && returns(taken);
            const bool move = join && remote && end.opcode.empty();
            if (first && (move || (adjacent && (join || exits)))) {
                const auto second = cost(taken, false);
                if (second && pays(*first, *second, 2) && (!move || bring_forward(n + 2))) {
                    guard(arm, cc ^ 1);
                    guard(taken, cc);
                    jump.opcode = {};
                    end.opcode = {};
                    continue;
                }
            }
            if (first && adjacent && returns(arm) && pays(*first + 1)) {
                guard(arm, cc ^ 1);
                jump.opcode = {};
                end.opcode = Op::ReturnCc;
                end.operands = {native::immediate_operand(cc ^ 1)};
                end.uses.push_back(hard(apsr));
                continue;
            }
        }
        if (!taken.instructions.empty() && returns(taken) && cost(taken, false) == 0) {
            jump.opcode = Op::ReturnCc;
            jump.uses.push_back(hard(lr));
        }
    }
}

} // namespace cross::arm
