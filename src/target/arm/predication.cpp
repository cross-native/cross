// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <set>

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

Instruction* zero_test(std::vector<Instruction>& code, std::size_t n) {
    auto& branch = code[n];
    while (n && anchor(code[n - 1])) --n;
    if (!n || condition(branch) > Ne) return nullptr;
    auto& test = code[n - 1];
    if (predicate_condition(test) || test.operands.size() != 2 || test.uses.empty() || test.uses[0].id > 7)
        return nullptr;
    if (test.opcode == Op::Cmp) {
        const auto* imm = std::get_if<machine::ImmediateOperand>(&test.operands[1]);
        if (!imm || imm->value) return nullptr;
    } else if (test.opcode != Op::Tst || test.uses.size() != 2 || test.uses[0] != test.uses[1]) return nullptr;
    return &test;
}

// The words an operation counts for under a condition, none if it has no
// conditional form. A floating result takes longer, and the operation that
// writes the same register on the other path waits for it.
unsigned weight(const Instruction& i) {
    const auto op = opcode(i.opcode);
    if ((op >= Op::Mov && op <= Op::Bfi) || op == Op::AddLsl || op == Op::Literal ||
        (op >= Op::Ldr && op <= Op::Strh) || op == Op::Ldm || op == Op::Stm ||
        op == Op::Ldrd || op == Op::Strd) return 1;
    // Encodings of the vector unit are unconditional.
    for (const auto* regs : {&i.defs, &i.uses})
        for (const auto r : *regs) if (r.mode.bits == 128 || high_lane(r)) return 0;
    switch (op) {
    case Op::Vldr: case Op::Vstr: case Op::Vmov: case Op::Vcopy: case Op::Vabs: case Op::Vneg: return 1;
    case Op::Vadd: case Op::Vsub: case Op::Vmul: return 2;
    default: return 0;
    }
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
        const auto count = tested ? 1 : weight(i);
        if (!count || (!tested && std::ranges::find(i.defs, hard(apsr)) != i.defs.end())) return {};
        words += count;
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
        // A short forward zero branch includes its comparison.
        // Replacing it with an IT would retain a separate test.
        if (adjacent && cpu.has_feature("thumb") && options.compare_branch_fusion &&
            (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize) &&
            zero_test(head.instructions, head.instructions.size() - 1)) continue;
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
            // If the taken arm falls through to the join, it can
            // precede the other arm and reuse its explicit branch.
            // The extra jump can cost as much as the old test if we
            // also need an IT or put memory traffic on both paths.
            const auto memory = [](const Instruction& i) { return i.may_load || i.may_store; };
            if (first && join && !adjacent && !cpu.has_feature("thumb") &&
                taken.instructions.back().opcode.empty() && end.opcode == Op::B &&
                std::ranges::none_of(arm.instructions, memory) && std::ranges::none_of(taken.instructions, memory)) {
                const auto second = cost(taken, false);
                if (second && pays(*first, *second)) {
                    const auto dest = f.layout.begin() + static_cast<std::ptrdiff_t>(n + 1);
                    const auto at = std::ranges::find(f.layout, taken.id);
                    if (at == f.layout.end()) continue;
                    if (at < dest) std::rotate(at, at + 1, dest);
                    else std::rotate(dest, at, at + 1);
                    // Put a loop latch after both arms. The branch
                    // copier can then place the test at the backedge.
                    if (at < dest && *at == arm.successors.front() && options.reorder_blocks &&
                        options.optimize_for == OptimizationGoal::Speed) {
                        auto& latch = *blocks[at->value];
                        if (latch.id != f.entry && latch.cold == head.cold && !latch.instructions.empty() &&
                            branch(latch) && latch.instructions.back().opcode.empty() &&
                            latch.successors.front() == *(at + 1) && !blocks[(at + 1)->value]->instructions.empty() &&
                            conditional(blocks[(at + 1)->value]->instructions.back())) {
                            latch.instructions.back().opcode = Op::B;
                            end.opcode = {};
                            std::rotate(at, at + 1, dest + 1);
                        }
                    }
                    guard(taken, cc);
                    guard(arm, cc ^ 1);
                    jump.opcode = {};
                    continue;
                }
            }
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

namespace {

bool end_it(const Instruction& i) {
    return i.opcode == Op::ReturnCc || std::ranges::find(i.defs, hard(apsr)) != i.defs.end();
}

// Pool insertion is already complete. Only debug anchors may separate
// adjacent slots, also where the arms are blocks of their own that no branch
// enters, and neither a PC write nor a new flag value can have another slot
// after it.
void it_blocks(machine::Function& f) {
    std::vector<bool> entered(f.blocks.size());
    for (const auto& label : f.labels) entered[label.block.value] = true;
    for (const auto& table : f.jump_tables)
        for (const auto id : table.entries) entered[id.value] = true;
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        if (i.opcode.empty()) continue;
        // A conditional branch names its fallthrough last.
        const auto count = i.operands.size() - conditional(i);
        for (std::size_t n = 0; n < count; ++n)
            if (const auto* target = std::get_if<machine::BlockOperand>(&i.operands[n])) entered[target->target.value] = true;
    }
    struct Open { machine::BlockId block; std::size_t at; unsigned cc; };
    std::optional<Open> open;
    bool cold = false;
    for (const auto id : f.layout) {
        auto& block = f.blocks[id.value];
        if (entered[id.value] || block.cold != cold) open.reset();
        cold = block.cold;
        const bool guarded = std::ranges::any_of(block.instructions, [](const auto& i) { return predicate_condition(i).has_value(); });
        if (!guarded) {
            if (std::ranges::any_of(block.instructions, [](const auto& i) { return !anchor(i) && !i.opcode.empty(); })) open.reset();
            continue;
        }
        std::vector<Instruction> result;
        result.reserve(block.instructions.size() + 1);
        for (auto& i : block.instructions) {
            const auto cc = predicate_condition(i);
            if (!cc) {
                if (!anchor(i) && !i.opcode.empty()) open.reset();
                result.push_back(std::move(i));
                continue;
            }
            const auto it = [&]() -> Instruction& {
                return open->block == id ? result[open->at] : f.blocks[open->block.value].instructions[open->at];
            };
            if (!open || (*cc ^ open->cc) > 1 || it().operands.size() == 4) {
                open = Open{id, result.size(), *cc};
                auto& first = result.emplace_back();
                first.opcode = Op::It;
                first.location = i.location;
                first.inline_site = i.inline_site;
                first.debug_continuation = true;
                first.uses = {hard(apsr)};
            }
            it().operands.push_back(native::immediate_operand(*cc));
            const bool end = end_it(i);
            result.push_back(std::move(i));
            if (end) open.reset();
        }
        block.instructions.swap(result);
    }
}

bool zero_branch(std::vector<Instruction>& code, std::size_t n) {
    auto* matched = zero_test(code, n);
    if (!matched) return false;
    auto& branch = code[n];
    auto& test = *matched;
    branch.opcode = condition(branch) == Eq ? Op::Cbz : Op::Cbnz;
    branch.operands[0] = test.operands[0];
    branch.uses = {test.uses[0]};
    test.opcode = Op::DebugAnchor;
    test.defs.clear();
    test.uses.clear();
    test.operands.clear();
    return true;
}

// Distances are measured from the end of the function. At a dispatch,
// 'here' excludes the table and its optional out-of-line destinations.
// Entries are unsigned halfword counts from the PC just past TBB/TBH.
std::int64_t table_width(const machine::Function& f, const Block& block, Instruction& i,
                         const std::vector<std::int64_t>& positions, std::int64_t here) {
    const auto index = std::get<machine::ImmediateOperand>(i.operands[1]).value;
    const auto& entries = f.jump_tables[index].entries;
    const auto count = static_cast<std::int64_t>(entries.size());
    std::set<unsigned> stubs;
    std::int64_t furthest = 0;
    for (const auto id : entries) {
        const auto dest = positions[id.value];
        if (dest < 0 || f.blocks[id.value].cold != block.cold || here - dest + 6 * count > 131070)
            stubs.insert(id.value);
        else furthest = std::max(furthest, here - dest);
    }
    for (auto id : stubs) i.operands.push_back(native::immediate_operand(id));
    const auto extra = 4 * static_cast<std::int64_t>(stubs.size());
    const auto small = (count + 1) & ~std::int64_t{1};
    if (small + extra + furthest <= 510) i.opcode = Op::Tbb;
    return 4 + extra + (i.opcode == Op::Tbb ? small : count * 2);
}

} // namespace

void thumb_branches(machine::Function& f, const CompilerOptions& options) {
    it_blocks(f);
    std::vector<std::int64_t> positions(f.blocks.size(), -1);
    std::int64_t here = 0;
    // Visit successors first. Count wide forms until the assembler has
    // chosen the narrowest legal form and relaxed local branches.
    for (auto at = f.layout.rbegin(); at != f.layout.rend(); ++at) {
        auto& block = f.blocks[at->value];
        auto& code = block.instructions;
        for (auto n = code.size(); n; --n) {
            auto& i = code[n - 1];
            if (!facts().emits_word(i)) continue;
            if (i.opcode == Op::Tbh) {
                here += table_width(f, block, i, positions, here);
                continue;
            }
            if (options.compare_branch_fusion && conditional(i)) {
                const auto id = std::get<machine::BlockOperand>(i.operands[1]).target.value;
                // CBZ is two bytes long but reads PC four bytes ahead.
                const auto offset = here - positions[id] - 2;
                if (positions[id] >= 0 && block.cold == f.blocks[id].cold &&
                    offset >= 0 && offset <= 126 && zero_branch(code, n - 1)) {
                    here += 2;
                    continue;
                }
            }
            here += anchored(opcode(i.opcode)) ? address_bytes(opcode(i.opcode), false) :
                    i.opcode == Op::It ? 2 : i.opcode == Op::PoolWord ? 6 : 4;
        }
        positions[at->value] = here;
    }
}

void verify_thumb(const machine::Function& f, Diagnostics& diagnostics) {
    const Instruction* it = nullptr;
    std::size_t slot = 0;
    for (const auto id : f.layout) {
        for (const auto& i : f.blocks[id.value].instructions) {
            // The arms of a diamond lose their jumps.
            if (anchor(i) || i.opcode.empty()) continue;
            const auto cc = predicate_condition(i);
            if (it) {
                if (!cc || *cc != std::get<machine::ImmediateOperand>(it->operands[slot]).value)
                    diagnostics.error(i.location, "inconsistent Thumb IT predicate");
                if (++slot == it->operands.size()) it = nullptr;
                else if (end_it(i)) diagnostics.error(i.location, "Thumb IT block continues after a flag or PC write");
            } else if (cc) diagnostics.error(i.location, "missing Thumb IT block");
            if (i.opcode == Op::It) {
                if (i.operands.empty() || i.operands.size() > 4)
                    diagnostics.error(i.location, "invalid Thumb IT length");
                else {
                    it = &i;
                    slot = 0;
                }
            }
            if ((i.opcode == Op::Cbz || i.opcode == Op::Cbnz) && i.uses[0].id > 7)
                diagnostics.error(i.location, "Thumb compare branch requires a low register");
        }
    }
    if (it) diagnostics.error(it->location, "incomplete Thumb IT block");
}

} // namespace cross::arm
