// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"

#include <algorithm>
#include <map>
#include <ranges>

namespace cross::arm {
namespace {

using machine::Instruction;
using machine::InstructionKind;
using machine::Register;
using native::immediate_operand;
using native::register_operand;

bool writes_flags(const Instruction& i) {
    return std::ranges::find(i.defs, hard(apsr)) != i.defs.end();
}

bool arm_product(const Instruction& i) {
    return i.opcode == Op::Umull || i.opcode == Op::Smull || i.opcode == Op::LongProduct;
}

bool commutes(Op op) {
    return op == Op::Adds || op == Op::Adcs || op == Op::Muls || op == Op::Ands || op == Op::Orrs || op == Op::Eors;
}

// The Thumb arithmetic forms have a mandatory flag output. Destructive
// instructions keep their SSA inputs until allocation has tried the tie.
void arithmetic(Instruction& i) {
    if (i.defs.empty() || (i.defs.front().id == sp && i.defs.front().kind == machine::RegisterKind::Physical)) return;
    const auto reg = [](const auto& arg) { return std::holds_alternative<machine::RegisterOperand>(arg); };
    unsigned tie = 2;
    switch (opcode(i.opcode)) {
    case Op::Mov:
        if (!i.uses.empty()) return;
        i.opcode = Op::Movs;
        break;
    case Op::Add: case Op::Sub: case Op::Adds: case Op::Subs:
        if (i.uses[0].kind == machine::RegisterKind::Physical &&
            std::ranges::any_of(i.uses, [](auto r) { return r.id >= 8; })) return;
        if (auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[1]); imm && imm->value >= 8) tie = 0;
        i.opcode = i.opcode == Op::Sub || i.opcode == Op::Subs ? Op::Subs : Op::Adds;
        break;
    case Op::Lsl: case Op::Lsr: case Op::Asr:
        if (reg(i.operands[1])) tie = 0;
        i.opcode = i.opcode == Op::Lsl ? Op::Lsls : i.opcode == Op::Lsr ? Op::Lsrs : Op::Asrs;
        break;
    case Op::Rsb: i.opcode = Op::Rsbs; break;
    case Op::Mvn: i.opcode = Op::Mvns; break;
    case Op::Ror: i.opcode = Op::Rors; tie = 0; break;
    case Op::Adc: i.opcode = Op::Adcs; tie = 0; break;
    case Op::Sbc: i.opcode = Op::Sbcs; tie = 0; break;
    case Op::Mul: i.opcode = Op::Muls; tie = 1; break;
    case Op::Eor: i.opcode = Op::Eors; tie = 0; break;
    case Op::And: i.opcode = Op::Ands; tie = 0; break;
    case Op::Orr: i.opcode = Op::Orrs; tie = 0; break;
    case Op::Bic: i.opcode = Op::Bics; tie = 0; break;
    default: return;
    }
    if (!writes_flags(i)) i.defs.push_back(hard(apsr));
    if (tie < 2 && i.ties.empty()) i.ties.push_back({0, static_cast<std::uint16_t>(tie)});
}

bool unassigned_phi(const machine::Function& f, const Instruction& i, std::vector<bool>& used) {
    if (i.opcode != Op::Phi) return false;
    const auto mark = [&](Register r) {
        if (r.kind == machine::RegisterKind::Virtual && !f.virtual_register_assignments[r.id]) used[r.id] = true;
    };
    for (auto r : i.defs) mark(r);
    for (auto r : i.uses) mark(r);
    for (const auto& operand : i.operands)
        if (const auto* r = std::get_if<machine::RegisterOperand>(&operand)) mark(r->value);
    return true;
}

} // namespace

void constrain_thumb1(machine::Function& f, native::AllocationPolicy& policy) {
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (arm_product(i)) i.clobbers.push_back(hard(ip));
        if (i.kind == InstructionKind::Target) arithmetic(i);
    }
    policy.destructive = [](const Instruction& i) { return std::vector<machine::OperandTie>(i.ties.begin(), i.ties.end()); };
}

// A spill color can live in a high register if every access is a
// move. Keep homes used for parallel edge copies in the frame.
void thumb_homes(machine::Function& f, const native::RegisterFile& file) {
    std::vector<bool> phis(f.virtual_registers.size());
    std::vector<unsigned> available;
    if (!file.reserved.contains(ip)) available.push_back(ip);
    for (unsigned r = 8; r <= fp; ++r)
        if (!file.reserved.contains(r)) available.push_back(r);
    std::map<unsigned, unsigned> counts;
    for (const auto& b : f.blocks) for (const auto& i : b.instructions) {
        if (unassigned_phi(f, i, phis)) continue;
        for (const auto* list : {&i.uses, &i.defs, &i.clobbers})
            for (auto r : *list) if (r.kind == machine::RegisterKind::Physical) std::erase(available, r.id);
        if (!i.spill_value) continue;
        const auto at = std::get<machine::StackSlotOperand>(i.operands.front());
        const auto& s = f.stack_slots[at.slot.value];
        if (s.frame_color && !s.elided && s.size == 4) ++counts[*s.frame_color];
    }
    std::map<unsigned, unsigned> homes;
    for (const auto& s : f.stack_slots) {
        if (!s.frame_color || s.elided) continue;
        if (!s.spill_for || phis[s.spill_for->value] || s.size != 4 ||
            f.virtual_register_assignments[s.spill_for->value]) counts.erase(*s.frame_color);
    }
    for (auto r : available) {
        if (counts.empty()) break;
        const auto best = std::ranges::max_element(counts, {}, [](auto p) { return p.second; });
        homes.emplace(best->first, r);
        counts.erase(best);
        if (r != ip) native::add_callee_save(f, hard(r), "$save." + name(hard(r)));
    }
    f.virtual_register_homes.resize(f.virtual_registers.size());
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if (!i.spill_value) continue;
        const auto at = std::get<machine::StackSlotOperand>(i.operands.front());
        auto& s = f.stack_slots[at.slot.value];
        if (!s.frame_color || !homes.contains(*s.frame_color)) continue;
        (i.may_load ? i.uses : i.defs).push_back(hard(homes.at(*s.frame_color)));
        i.may_load = i.may_store = i.has_side_effects = false;
        i.operands.clear();
        i.spill_value.reset();
        s.elided = true;
        f.virtual_register_homes[s.spill_for->value] = machine::PhysicalRegisterId{homes.at(*s.frame_color)};
    }
}

void thumb1_words(machine::Function& f, unsigned& label, const Subtarget& cpu, const CompilerOptions& options,
                  Diagnostics& diagnostics) {
    const Encoding state(cpu);
    const auto scratch = thumb_scratch(cpu, options);
    const auto fixed = [&](unsigned r) {
        return register_reserved(cpu.target(), options, cpu.abi_info(), name(hard(r)));
    };
    const bool fixed_ip = fixed(ip);
    const auto bridge = [&] {
        if (!fixed_ip) return hard(ip);
        if (fixed(lr) || std::ranges::find(f.callee_saved_registers, machine::PhysicalRegisterId{lr}) ==
                         f.callee_saved_registers.end())
            diagnostics.error(f.location, "Thumb-1 flag-preserving copy requires a high temporary");
        return hard(lr);
    };
    for (auto& block : f.blocks) {
        // Values of APSR never enter a block in this state. The word
        // selector also inserts copies and arithmetic after allocation.
        bool live = false;
        for (auto& i : block.instructions | std::views::reverse) {
            if (!facts().emits_word(i)) continue;
            if (!i.frame_effect && i.opcode != Op::Builtin) arithmetic(i);
            if (!live && !state.low_move && i.opcode == Op::Mov && !i.uses.empty() &&
                i.uses[0].id < 8 && i.defs[0].id < 8) {
                i.opcode = Op::Movs;
                i.defs.push_back(hard(apsr));
            }
            if (writes_flags(i)) live = false;
            if (std::ranges::find(i.uses, hard(apsr)) != i.uses.end()) live = true;
        }
        std::vector<Instruction> result;
        result.reserve(block.instructions.size());
        for (auto& i : block.instructions) {
            const auto put = [&](Op op, std::initializer_list<machine::Operand> args) -> Instruction& {
                auto& w = result.emplace_back();
                w.opcode = op;
                w.operands = args;
                w.location = i.location;
                w.inline_site = i.inline_site;
                w.debug_continuation = true;
                return w;
            };
            const auto move = [&](Register dest, Register src) {
                auto& w = put(Op::Mov, {register_operand(src)});
                w.uses = {src};
                w.defs = {dest};
            };
            const auto copy = [&](Register dest, Register src) {
                // Pre-v6 MOV between two low registers would set flags.
                // The high-register path also works across a carry chain.
                if (!state.low_move && dest.id < 8 && src.id < 8) {
                    if (std::ranges::find(i.uses, hard(apsr)) == i.uses.end()) {
                        auto& w = put(Op::Movs, {register_operand(src)});
                        w.defs = {dest, hard(apsr)};
                        w.uses = {src};
                        return;
                    }
                    const auto temp = bridge();
                    move(temp, src);
                    src = temp;
                }
                move(dest, src);
            };
            if (i.kind == InstructionKind::Call && (i.opcode == Op::B || i.opcode == Op::Bx)) {
                // Get the target into a call-clobbered register before
                // restoring the frame. IP leaves all four arguments free.
                const bool direct = i.opcode == Op::B;
                if (!direct && i.uses.front().id < 4) {
                    result.push_back(std::move(i));
                    continue;
                }
                auto target = hard(ip);
                if (fixed_ip) {
                    for (unsigned r : {3U, 2U, 1U, 0U}) {
                        if (fixed(r) || std::ranges::any_of(i.uses, [r](auto u) { return u.id == r; })) continue;
                        target = hard(r);
                        break;
                    }
                    if (target.id == ip) diagnostics.error(i.location, "Thumb-1 tail call requires a free call-clobbered register");
                }
                auto at = result.size();
                while (at && result[at - 1].frame_effect) --at;
                const auto split = result.size();
                if (direct) {
                    const auto low = target.id == ip ? hard(scratch) : target;
                    put(Op::Literal, {i.operands[0]}).defs = {low};
                    if (low != target) move(target, low);
                    i.uses.push_back(target);
                } else {
                    copy(target, i.uses[0]);
                    i.uses[0] = target;
                    i.operands[0] = register_operand(target);
                }
                std::rotate(result.begin() + static_cast<std::ptrdiff_t>(at),
                            result.begin() + static_cast<std::ptrdiff_t>(split), result.end());
                i.opcode = Op::Bx;
                result.push_back(std::move(i));
                continue;
            }
            if (i.opcode == Op::CmpEq) {
                const auto done = immediate_operand(label++);
                put(Op::Bcc, {immediate_operand(Ne), done}).uses = {hard(apsr)};
                i.opcode = Op::Cmp;
                i.uses.pop_back();
                result.push_back(std::move(i));
                put(Op::Label, {done});
                continue;
            }
            if (i.opcode == Op::Mov && !i.uses.empty() && !state.low_move &&
                i.defs[0].id < 8 && i.uses[0].id < 8) {
                const auto temp = bridge();
                move(temp, i.uses[0]);
                i.uses[0] = temp;
                i.operands[0] = register_operand(temp);
            }
            if (!i.frame_effect && i.opcode != Op::Builtin) {
                for (auto tie : i.ties) {
                    const auto dest = i.defs[tie.definition];
                    auto& src = i.uses[tie.use];
                    if (dest == src) continue;
                    const auto other = 1U - tie.use;
                    if (i.uses.size() >= 2 && dest == i.uses[other]) {
                        if (!commutes(opcode(i.opcode)))
                            diagnostics.error(i.location, "Thumb-1 result overlaps the second operand");
                        std::swap(i.uses[0], i.uses[1]);
                        std::swap(i.operands[0], i.operands[1]);
                    } else {
                        copy(dest, src);
                        src = dest;
                        i.operands[tie.use] = register_operand(dest);
                    }
                }
            }
            result.push_back(std::move(i));
        }
        block.instructions.swap(result);
    }
}

// Both the literal pass and branch relaxation must reserve the largest
// replacement of a CFG edge, including alignment of its address word.
unsigned thumb1_max_bytes(const Instruction& i) {
    if (!facts().emits_word(i)) return 0;
    // Before pool placement each product may need its own state
    // transitions. The branch walk sees the actual shared transitions.
    if (arm_product(i)) {
        const unsigned body = i.opcode != Op::LongProduct ? 4 : i.uses.size() == 4 ? 12 : 16;
        return body + (i.clobbers.empty() ? 0 : 14);
    }
    if (i.opcode == Op::ArmBegin) return 6;
    if (i.opcode == Op::ArmEnd) return 8;
    if (i.opcode == Op::PoolWord) return 6;
    if (i.opcode == Op::Blx) return 8;
    if (i.opcode == Op::Bl || i.opcode == Op::Builtin || i.frame_effect) return 4;
    if (i.opcode == Op::B || i.opcode == Op::Bcc) return 12;
    return 2;
}

void thumb1_branches(machine::Function& f, unsigned scratch) {
    // Pools are fixed now. No branch, label or pool can split a visit.
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        if (std::ranges::none_of(code, arm_product)) continue;
        std::vector<Instruction> words;
        bool arm = false;
        for (auto& i : code) {
            if (arm_product(i)) {
                if (!arm) {
                    auto& begin = words.emplace_back();
                    begin.opcode = Op::ArmBegin;
                    begin.location = i.location;
                    begin.inline_site = i.inline_site;
                    arm = true;
                }
                i.clobbers.clear();
                if (i.opcode == Op::LongProduct) i.defs.push_back(hard(ip));
            } else if (arm && i.opcode != Op::DebugAnchor && i.opcode != Op::DebugExit) {
                auto& end = words.emplace_back();
                end.opcode = Op::ArmEnd;
                end.defs = {hard(ip)};
                end.debug_continuation = true;
                arm = false;
            }
            words.push_back(std::move(i));
        }
        if (arm) {
            auto& end = words.emplace_back();
            end.opcode = Op::ArmEnd;
            end.defs = {hard(ip)};
            end.debug_continuation = true;
        }
        code.swap(words);
    }
    // A pool can separate a short compare or divide branch from its
    // local label too.
    std::vector<std::int64_t> position(f.blocks.size());
    std::map<std::uint64_t, std::int64_t> local;
    std::int64_t here = 0;
    for (auto id : f.layout) {
        position[id.value] = here;
        for (const auto& i : f.blocks[id.value].instructions) {
            if (i.opcode == Op::Label)
                local.emplace(std::get<machine::ImmediateOperand>(i.operands.front()).value, here);
            here += thumb1_max_bytes(i);
        }
    }
    here = 0;
    for (auto id : f.layout) {
        for (auto& i : f.blocks[id.value].instructions) {
            const auto pc_at = here + 4;
            here += thumb1_max_bytes(i);
            if (i.opcode != Op::Bcc && i.opcode != Op::B) continue;
            const bool conditional = i.opcode == Op::Bcc;
            const auto* dest = std::get_if<machine::BlockOperand>(&i.operands[conditional]);
            const auto* target = std::get_if<machine::ImmediateOperand>(&i.operands[conditional]);
            if (!dest && !target) continue;
            const auto delta = (dest ? position[dest->target.value] : local.at(target->value)) - pc_at;
            if (delta < -2046 || delta > 2046) {
                i.opcode = conditional ? Op::FarCc : Op::Far;
                i.clobbers.push_back(hard(scratch));
            } else if (conditional && (delta < -256 || delta > 254)) i.opcode = Op::LongCc;
        }
    }
}

void verify_thumb1(const machine::Function& f, Diagnostics& diagnostics) {
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        if (predicate_condition(i) || i.opcode == Op::It)
            diagnostics.error(i.location, "predication requires Thumb-2");
        if (memory(opcode(i.opcode))) {
            const auto data = i.may_store ? i.uses.front() : i.defs.front();
            if (data.id >= 8 || std::ranges::any_of(i.uses, [](auto r) { return r.id >= 8 && r.id != sp; }))
                diagnostics.error(i.location, "Thumb-1 memory operation requires low registers");
        }
        if (!i.frame_effect && i.opcode != Op::Builtin && writes_flags(i)) {
            const auto high = [](auto r) { return r.id >= 8 && r.id != apsr; };
            if (std::ranges::any_of(i.defs, high) || (i.opcode != Op::Cmp && std::ranges::any_of(i.uses, high)))
                diagnostics.error(i.location, "Thumb-1 arithmetic requires low registers");
        }
        for (auto tie : i.ties)
            if (i.opcode != Op::Builtin && i.defs[tie.definition] != i.uses[tie.use])
                diagnostics.error(i.location, "untied Thumb-1 instruction");
    }
}

} // namespace cross::arm
