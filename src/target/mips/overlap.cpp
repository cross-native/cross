// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The passes of a loop overlap when the first operations of a pass run at
// the end of the pass before. That turns the sequence of operations by one
// place and changes no order, so it needs no facts about memory. The
// scheduler then lets the moved operations run beside the rest.

#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/implicit_values.hpp"
#include "target/mips/issue.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace cross::mips {

namespace detail {

namespace {

constexpr std::uint32_t outside = std::numeric_limits<std::uint32_t>::max();

bool is_virtual(machine::Register reg) { return reg.kind == machine::RegisterKind::Virtual; }

// What `phi` takes along the edge from `block`.
std::optional<machine::Register> incoming(const machine::Instruction& phi, machine::BlockId block) {
    for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2)
        if (std::get<machine::BlockOperand>(phi.operands[i]).target == block)
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&phi.operands[i + 1])) return reg->value;
    return std::nullopt;
}

using Names = std::unordered_map<std::uint32_t, machine::Register>;

void rename(machine::Register& reg, const Names& names) {
    if (!is_virtual(reg)) return;
    if (const auto it = names.find(reg.id); it != names.end()) {
        const auto mode = reg.mode;
        reg = it->second;
        if (is_virtual(reg)) reg.mode = mode;
    }
}

void rename_uses(machine::Instruction& op, const Names& names) {
    for (auto& use : op.uses) rename(use, names);
    for (auto& operand : op.operands)
        if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) rename(reg->value, names);
}

// An address that is new in each pass may be any other, which `id` names.
void hide_address(mir::MemoryAccess& access, std::uint32_t id) {
    auto& address = access.address;
    if (address.base == mir::MemoryAddress::Base::Value) address.id = id;
    if (address.base == mir::MemoryAddress::Base::Value && !address.index) return;
    address.index = mir::ValueId{id};
    address.scale = std::max<std::uint64_t>(1, address.scale);
}

} // namespace

// The block whose PHIs carry values from one pass of `body` to the next:
// `body` itself, or a test alone in front of it.
const machine::Block* MachineLowerer::pass_head(const machine::Function& function, const machine::Block& body) const {
    if (std::ranges::find(body.successors, body.id) != body.successors.end()) return &body;
    if (body.successors.size() != 1 || body.predecessors.size() != 1 || body.predecessors != body.successors) return nullptr;
    const auto& head = function.blocks[body.successors.front().value];
    const bool test = std::ranges::all_of(head.instructions, [&](const machine::Instruction& op) {
        return phi_instruction(op) || op.kind == machine::InstructionKind::ConditionalBranch ||
            (op.kind == machine::InstructionKind::Target && !op.may_load && !op.may_store && !op.has_side_effects &&
             op.clobbers.empty() && op.opcode != Opcode::Machine && !zero_vector(op));
    });
    return test ? &head : nullptr;
}

// Forms the address of an access, or one beside it, from `to` instead of
// `from`, which holds `bytes` less, where the displacement fits.
bool MachineLowerer::displace_access(machine::Instruction& op, machine::Register from, machine::Register to,
                                     std::int64_t bytes) const {
    if (std::ranges::count(op.uses, from) != 1) return false;
    if (op.opcode == Opcode::Machine) {
        auto step = target_instruction(Opcode::PointerOffset, op.location);
        step.uses = {to};
        step.operands = {machine::RegisterOperand{to},
                         machine::ImmediateOperand{static_cast<std::uint64_t>(-bytes), 0, to.mode, true}};
        std::vector<const machine::Instruction*> definitions(from.id + 1);
        definitions[from.id] = &step;
        return fold_form_displacements(op, definitions);
    }
    const bool access = op.opcode == Opcode::PointerLoadSigned || op.opcode == Opcode::PointerLoadUnsigned ||
        op.opcode == Opcode::FpointerLoad || op.opcode == Opcode::PointerStore || op.opcode == Opcode::FpointerStore;
    if ((!access && op.opcode != Opcode::PointerOffset) || op.uses.front() != from ||
        op.operands.size() < op.uses.size()) return false;
    const auto field = op.operands.size() == op.uses.size() + 1
        ? std::get_if<machine::ImmediateOperand>(&op.operands.back()) : nullptr;
    if (!field && op.operands.size() != op.uses.size()) return false;
    const auto sum = (field ? static_cast<std::int64_t>(field->value) : 0) - bytes;
    const bool wide = op.opcode == Opcode::FpointerLoad || op.opcode == Opcode::FpointerStore;
    if (wide ? sum % 16 || sum < -1024 || sum > 1008 : !std::in_range<std::int16_t>(sum)) return false;
    op.uses.front() = to;
    op.operands.front() = machine::RegisterOperand{to};
    const auto value = machine::ImmediateOperand{static_cast<std::uint64_t>(sum), 0, to.mode, true};
    if (field) op.operands.back() = value;
    else op.operands.push_back(value);
    return true;
}

// The operations of a pass of `body`, of those `wanted`, that can run in the
// pass before: those that only compute or load, and need nothing of this
// pass that does not move. A sum through the accumulator moves as a whole.
std::vector<bool> MachineLowerer::early_operations(const machine::Function& function, const machine::Block& body,
                                                   const std::vector<bool>& wanted) const {
    const auto& code = body.instructions;
    const auto& head = *pass_head(function, body);
    const auto count = code.size();
    const auto entry = units_on_entry(function);
    unsigned after = 0;
    for (const auto* block : {&head, &body}) for (const auto next : block->successors)
        if (next != body.id && next != head.id) after |= entry[next.value];

    // Where the pass defines each value, and who reads it: each operation
    // of the pass by its place, and all other code as `outside`.
    std::unordered_map<std::uint32_t, std::uint32_t> definition;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> readers;
    for (const auto& block : function.blocks) {
        for (std::uint32_t i = 0; i < block.instructions.size(); ++i) {
            const auto& op = block.instructions[i];
            const bool inside = &block == &body && !phi_instruction(op);
            if (&block == &body || &block == &head) if (!phi_instruction(op))
                for (const auto def : op.defs) if (is_virtual(def)) definition[def.id] = inside ? i : outside;
            if (&block == &head && phi_instruction(op)) {
                for (std::size_t j = 0; j + 1 < op.operands.size(); j += 2)
                    if (const auto* use = std::get_if<machine::RegisterOperand>(&op.operands[j + 1]);
                        use && is_virtual(use->value) && std::get<machine::BlockOperand>(op.operands[j]).target != body.id)
                        readers[use->value.id].push_back(outside);
                continue;
            }
            for (const auto use : op.uses) if (is_virtual(use)) readers[use.id].push_back(inside ? i : outside);
        }
    }
    std::vector<ValueIssue> facts;
    std::vector<bool> can_move(count);
    std::size_t limit = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& op = code[i];
        facts.push_back(issue_facts(op));
        if (phi_instruction(op)) {
            limit = i + 1;
            continue;
        }
        if (limit != i) continue;
        if (scheduling_barrier(op)) continue;
        limit = i + 1;
        // The effects of a vector operation are those on the accumulator.
        can_move[i] = wanted[i] && !op.may_store && (!op.has_side_effects || op.opcode == Opcode::Machine) &&
            !op.is_volatile_access && !op.may_trap && op.clobbers.empty() && !op.defs.empty() &&
            !(facts[i].writes & after) && std::ranges::all_of(op.defs, [&](auto def) {
                // The branch is the last to read a value, behind what would
                // take its register.
                return is_virtual(def) && std::ranges::none_of(readers[def.id], [&](auto at) { return at == outside || at + 1 == count; });
            });
    }

    // What each operation reads of the accumulator and the flags: the place
    // that wrote it, or that the carry is clear.
    using Units = std::array<std::size_t, rsp_resources.size()>;
    constexpr auto live_in = std::numeric_limits<std::size_t>::max(), clear = live_in - 1;
    const auto at_end = units_needed(entry, body, count);
    const auto carry = carry_on_entry(function)[body.id.value];
    const auto flows = [&](const std::vector<bool>& early) {
        std::vector<Units> seen(count + 1);
        Units state;
        state.fill(live_in);
        if (carry == Carry::Clear) state[std::countr_zero(rsp_carry)] = clear;
        for (auto& units : seen) units.fill(live_in);
        for (const bool first : {true, false}) for (std::size_t i = 0; i < count; ++i) {
            if (early[i] != first) continue;
            for (unsigned unit = 0; unit < state.size(); ++unit) {
                if (facts[i].reads >> unit & 1) seen[i][unit] = state[unit];
                if (facts[i].writes >> unit & 1) state[unit] = facts[i].clears >> unit & 1 ? clear : i;
            }
        }
        for (unsigned unit = 0; unit < state.size(); ++unit) if (at_end >> unit & 1) seen[count][unit] = state[unit];
        return seen;
    };
    const auto order = flows(std::vector<bool>(count));
    std::vector<std::size_t> group(count);
    std::iota(group.begin(), group.end(), 0U);
    const auto leader = [&](std::size_t i) {
        while (group[i] != i) i = group[i];
        return i;
    };
    for (std::size_t i = 0; i < count; ++i) for (const auto writer : order[i])
        if (writer < count) group[leader(i)] = leader(writer);
    std::unordered_map<std::size_t, std::vector<std::size_t>> members;
    for (std::size_t i = 0; i < count; ++i) members[leader(i)].push_back(i);

    for (;;) {
        std::vector<bool> early(count);
        const auto joins = [&](const std::vector<std::size_t>& ops) {
            auto with = early;
            for (const auto i : ops) {
                if (!can_move[i]) return false;
                with[i] = true;
            }
            for (const auto i : ops) {
                for (const auto use : code[i].uses)
                    if (const auto it = definition.find(use.id); is_virtual(use) && it != definition.end())
                        if (it->second == outside || !with[it->second]) return false;
                if (code[i].may_load) for (std::size_t other = 0; other < i; ++other)
                    if (code[other].may_store && (!code[i].memory || !code[other].memory ||
                                                  mir::may_read_written(*code[other].memory, *code[i].memory))) return false;
            }
            return flows(with) == order;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t i = 0; i < count; ++i) {
                if (early[i] || leader(i) != i) continue;
                if (const auto& ops = members[i]; joins(ops)) {
                    for (const auto op : ops) early[op] = true;
                    changed = true;
                }
            }
        }
        // A value that the next pass takes over must not be needed beside
        // the one that replaces it.
        bool again = false;
        for (const auto& phi : head.instructions) {
            if (!phi_instruction(phi)) break;
            const auto next = incoming(phi, body.id);
            if (!next || !is_virtual(*next)) continue;
            const auto it = definition.find(next->id);
            if (it == definition.end() || it->second == outside || !early[it->second]) continue;
            bool kept = std::ranges::any_of(readers[phi.defs.front().id], [&](auto i) { return i == outside || !early[i]; });
            for (const auto& other : head.instructions)
                kept |= phi_instruction(other) && incoming(other, body.id) == phi.defs.front();
            if (kept) {
                can_move[it->second] = false;
                again = true;
            }
        }
        if (!again) return early;
    }
}

// Moves `early` operations of each pass of `block` to the pass before, and
// those of the first pass in front of the loop. `clocks` holds a number for
// each operation of the block, which goes along with it.
bool MachineLowerer::overlap_passes(machine::Function& function, machine::BlockId block, const std::vector<bool>& early,
                                    std::vector<unsigned>* clocks) {
    const auto head_id = pass_head(function, function.blocks[block.value])->id;
    std::optional<machine::BlockId> before;
    for (const auto id : function.blocks[head_id.value].predecessors) {
        if (id == block) continue;
        if (before) return false;
        before = id;
    }
    if (!before) return false;
    auto front = *before;
    if (function.blocks[front.value].successors.size() != 1) {
        front = {static_cast<std::uint32_t>(function.blocks.size())};
        auto& pred = function.blocks[before->value];
        auto& branch = pred.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch) return false;
        machine::Block split;
        split.id = front;
        split.location = branch.location;
        split.label = "overlap." + std::to_string(front.value);
        split.predecessors = {pred.id};
        split.successors = {head_id};
        split.cold = pred.cold || function.blocks[head_id.value].cold;
        split.reachable = true;
        machine::Instruction jump;
        jump.kind = machine::InstructionKind::Branch;
        jump.location = branch.location;
        jump.inline_site = branch.inline_site;
        jump.operands = {machine::BlockOperand{head_id}};
        split.instructions.push_back(std::move(jump));
        for (auto& operand : branch.operands)
            if (auto* target = std::get_if<machine::BlockOperand>(&operand); target && target->target == head_id)
                target->target = front;
        pred.redirect_successor(head_id, front);
        // In front of the loop, whose first block falls through from here.
        auto place = std::ranges::find(function.layout, head_id);
        if (place != function.layout.begin() && place[-1] == block) --place;
        function.layout.insert(place, front);
        auto& head = function.blocks[head_id.value];
        std::ranges::replace(head.predecessors, *before, front);
        for (auto& phi : head.instructions) if (phi_instruction(phi))
            for (auto& operand : phi.operands)
                if (auto* edge = std::get_if<machine::BlockOperand>(&operand); edge && edge->target == *before)
                    edge->target = front;
        function.blocks.push_back(std::move(split));
    }

    const auto fresh = [&](const machine::Register& like) {
        auto value = create_integer_temporary(function, function.virtual_registers[like.id], {}, "overlap");
        function.virtual_register_classes[value.id] = function.virtual_register_classes[like.id];
        function.rematerialized_immediates[value.id] = function.rematerialized_immediates[like.id];
        return value;
    };
    auto& head = function.blocks[head_id.value];
    auto& body = function.blocks[block.value];
    std::unordered_map<std::uint32_t, const machine::Instruction*> definition;
    for (const auto* part : {&head, &body}) for (const auto& op : part->instructions)
        for (const auto def : op.defs) if (is_virtual(def)) definition[def.id] = &op;

    // The values of the moved operations: in this pass, in the first one
    // and in the next.
    std::vector<machine::Instruction> moved, first, next, rest;
    for (std::size_t i = 0; i < body.instructions.size(); ++i) if (early[i]) moved.push_back(body.instructions[i]);
    Names now, initial, later;
    for (const auto& op : moved) for (const auto def : op.defs) {
        now[def.id] = fresh(def);
        initial[def.id] = fresh(def);
        later[def.id] = fresh(def);
    }
    for (const auto& phi : head.instructions) {
        if (!phi_instruction(phi)) break;
        const auto value = phi.defs.front();
        for (const bool start : {true, false}) {
            auto from = incoming(phi, start ? front : block);
            if (!from) {
                from = fresh(value);
                (start ? first : next).push_back(machine::implicit_def(*from, phi.location));
            } else if (!start) {
                rename(*from, now);
            }
            (start ? initial : later)[value.id] = *from;
        }
    }
    auto unknown = outside;
    for (const auto& op : moved) {
        const auto stride = op.may_load || op.opcode == Opcode::PointerOffset ? pass_stride(function, body, op) : 0;
        for (const bool start : {true, false}) {
            auto copy = op;
            const auto& names = start ? initial : later;
            rename_uses(copy, names);
            for (auto& def : copy.defs) rename(def, names);
            copy.debug_state = copy.debug_order = 0;
            if (stride && *stride && !start) {
                // The address of this pass and a step, which may have moved too.
                const auto from = std::ranges::find_if(op.uses, [&](auto use) {
                    return is_virtual(use) && definition.contains(use.id) && phi_instruction(*definition.at(use.id));
                });
                if (!now.contains(incoming(*definition.at(from->id), block)->id))
                    (void)displace_access(copy, later.at(from->id), *from, -*stride);
                if (copy.memory) copy.memory->address.offset += *stride;
            } else if (copy.memory && (!stride || *stride)) {
                hide_address(*copy.memory, --unknown);
            }
            (start ? first : next).push_back(std::move(copy));
        }
    }
    auto& lead = function.blocks[front.value].instructions;
    lead.insert(lead.end() - 1, std::make_move_iterator(first.begin()), std::make_move_iterator(first.end()));

    if (clocks) {
        std::vector<unsigned> sorted;
        for (std::size_t i = 0; i + 1 < body.instructions.size(); ++i)
            if (!early[i] && !phi_instruction(body.instructions[i])) sorted.push_back((*clocks)[i]);
        sorted.resize(sorted.size() + next.size() - moved.size());
        for (std::size_t i = 0; i < early.size(); ++i) if (early[i]) sorted.push_back((*clocks)[i]);
        sorted.push_back(0);
        *clocks = std::move(sorted);
    }
    for (std::size_t i = 0; i + 1 < body.instructions.size(); ++i) if (!early[i]) rest.push_back(std::move(body.instructions[i]));
    rest.insert(rest.end(), std::make_move_iterator(next.begin()), std::make_move_iterator(next.end()));
    rest.push_back(std::move(body.instructions.back()));
    body.instructions = std::move(rest);
    for (auto& op : body.instructions) if (!phi_instruction(op)) rename_uses(op, now);
    for (auto& state : function.debug_states) for (auto& value : state) if (value.value) rename(*value.value, now);

    std::vector<machine::Instruction> phis;
    for (const auto& op : moved) for (const auto def : op.defs) {
        auto phi = target_instruction(Opcode::Phi, op.location);
        phi.defs = {now[def.id]};
        phi.uses = {initial[def.id], later[def.id]};
        phi.operands = {machine::BlockOperand{front}, machine::RegisterOperand{initial[def.id]},
                        machine::BlockOperand{block}, machine::RegisterOperand{later[def.id]}};
        phis.push_back(std::move(phi));
    }
    const auto end = std::ranges::find_if_not(head.instructions, phi_instruction);
    head.instructions.insert(end, std::make_move_iterator(phis.begin()), std::make_move_iterator(phis.end()));

    // A PHI that only moved operations read is gone.
    for (bool changed = true; changed;) {
        std::unordered_set<std::uint32_t> read;
        machine::for_each_instruction(function, [&](const machine::Instruction& op) {
            for (const auto use : op.uses)
                if (is_virtual(use) && (op.defs.empty() || op.defs.front() != use)) read.insert(use.id);
        });
        changed = std::erase_if(head.instructions, [&](const machine::Instruction& op) {
            return phi_instruction(op) && !read.contains(op.defs.front().id);
        });
    }
    if (clocks) {
        const auto& code = function.blocks[block.value].instructions;
        const auto count = std::ranges::find_if_not(code, phi_instruction) - code.begin();
        clocks->insert(clocks->begin(), static_cast<std::size_t>(count), 0U);
    }
    return true;
}

// How far the address that an operation uses or forms moves from one pass to
// the next: nothing where it stays, and a constant step where each pass of
// `body` can form it from the pointer of the pass before.
std::optional<std::int64_t> MachineLowerer::pass_stride(const machine::Function& function, const machine::Block& body,
                                                        const machine::Instruction& access) const {
    const auto& head = *pass_head(function, body);
    std::int64_t stride = 0;
    const auto base = access.may_store && access.opcode != Opcode::Machine ? 1U : access.uses.size();
    for (std::size_t i = 0; i < access.uses.size(); ++i) {
        const auto use = access.uses[i];
        if (!is_virtual(use)) continue;
        const machine::Instruction* definition = nullptr;
        for (const auto* block : {&head, &body}) for (const auto& op : block->instructions)
            if (std::ranges::find(op.defs, use.id, &machine::Register::id) != op.defs.end()) definition = &op;
        // The stored value, or what the other lanes keep, is no address.
        const bool value = i >= base || use.mode.bits == 128 ||
            (access.opcode == Opcode::Machine && !i && access.may_store);
        if (!definition || value) continue;
        if (!phi_instruction(*definition)) return std::nullopt;
        const auto next = incoming(*definition, body.id);
        const auto step = next ? std::ranges::find_if(body.instructions, [&](const auto& op) {
            return op.opcode == Opcode::PointerOffset && op.defs.front() == *next && op.uses.size() == 1 && op.uses.front().id == use.id;
        }) : body.instructions.end();
        if (step == body.instructions.end() || stride) return std::nullopt;
        const auto* bytes = std::get_if<machine::ImmediateOperand>(&step->operands.back());
        auto trial = access;
        if (!bytes || !displace_access(trial, use, use, -static_cast<std::int64_t>(bytes->value))) return std::nullopt;
        stride = static_cast<std::int64_t>(bytes->value);
    }
    return stride;
}

// One pass of `body` as the modulo scheduler sees it. A plan that comes of it
// is no more than one to try: the scheduler of the block checks each order.
MachineLowerer::PassModel MachineLowerer::pass_model(const machine::Function& function, const machine::Block& body, int stages) {
    const auto& head = *pass_head(function, body);
    const auto& code = body.instructions;
    const auto count = code.size();
    const auto branch = count - 1;
    std::unordered_map<std::uint32_t, std::size_t> definition;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> readers;
    std::unordered_map<std::uint32_t, const machine::Instruction*> phis;
    for (const auto& phi : head.instructions) if (phi_instruction(phi)) phis[phi.defs.front().id] = &phi;
    for (std::size_t i = 0; i < count; ++i) {
        if (phi_instruction(code[i])) continue;
        for (const auto def : code[i].defs) if (is_virtual(def)) definition[def.id] = i;
        for (const auto use : code[i].uses) if (is_virtual(use)) readers[use.id].push_back(i);
    }
    const auto tied = [&](const machine::Instruction& op, std::size_t use) {
        return (op.opcode == Opcode::RspInsert && !use) ||
            std::ranges::any_of(op.ties, [&](auto tie) { return tie.use == use; });
    };
    std::vector<ValueIssue> facts;
    for (std::size_t i = 0; i < count; ++i) {
        auto& op = facts.emplace_back(issue_facts(code[i]));
        if (phi_instruction(code[i]) || i == branch) {
            op = {};
            op.copy = true;
        } else if (code[i].kind == machine::InstructionKind::Copy && code[i].defs.front().mode.bits == 128 &&
                   is_virtual(code[i].uses.front()) && std::ranges::max(readers[code[i].uses.front().id]) > i) {
            // A copy beside a source that lives on.
            op.copy = false;
            op.kind = IssueClass::Cop2;
            op.latency = subtarget_.latency(*find_instruction_cost(subtarget_.target(), "vor"));
            op.spoils = rsp_low;
        }
    }
    const auto after = units_needed(units_on_entry(function), body, count);
    const ImplicitValues values(facts, after, carry_on_entry(function)[body.id.value] == Carry::Clear ? rsp_carry : 0U);
    const auto holds = values.holds();
    PassModel model;
    std::vector<std::size_t> group(count);
    std::iota(group.begin(), group.end(), 0U);
    const auto leader = [&](std::size_t i) {
        while (group[i] != i) i = group[i];
        return i;
    };
    for (const auto& hold : holds) for (const auto reader : hold.readers) {
        const auto a = leader(hold.from), b = leader(reader);
        group[std::max(a, b)] = std::min(a, b);
    }
    // A copy that costs nothing goes with its reader.
    for (std::size_t i = 0; i < count; ++i) {
        if (phi_instruction(code[i]) || i == branch || !facts[i].copy || code[i].defs.empty()) continue;
        for (const auto reader : readers[code[i].defs.front().id]) {
            if (reader == branch) continue;
            const auto a = leader(i), b = leader(reader);
            group[std::max(a, b)] = std::min(a, b);
            break;
        }
    }
    // The step of a pointer stays in its pass; accesses ahead of it add it.
    std::vector<bool> wanted(count, true);
    for (const auto& [id, phi] : phis)
        if (const auto next = incoming(*phi, body.id); next && is_virtual(*next))
            if (const auto step = definition.find(next->id); step != definition.end() &&
                code[step->second].opcode == Opcode::PointerOffset) wanted[step->second] = false;
    const auto can_move = early_operations(function, body, wanted);
    std::unordered_map<std::size_t, std::size_t> index;
    model.place.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (phi_instruction(code[i]) || i == branch) continue;
        const auto [it, added] = index.try_emplace(leader(i), model.groups.size());
        if (added) model.groups.push_back({.words = {}, .holds = {}, .length = 0, .early = true});
        auto& to = model.groups[it->second];
        int at = to.length;
        for (const auto use : code[i].uses)
            if (const auto def = definition.find(use.id); is_virtual(use) && def != definition.end() && def->second < i &&
                leader(def->second) == leader(i))
                at = std::max(at, model.place[def->second].second + static_cast<int>(facts[def->second].latency));
        model.place[i] = {it->second, at};
        const auto& op = facts[i];
        to.words.push_back({i, at, op.copy ? PassPipe::None : op.kind == IssueClass::Cop2 ? PassPipe::Vector : PassPipe::Scalar,
                            static_cast<int>(op.repeats), op.reads | op.writes | op.spoils, op.load, op.store});
        if (!op.copy) to.length = at + static_cast<int>(op.repeats);
        to.early = to.early && can_move[i];
        to.tested = to.tested || std::ranges::any_of(code[i].defs, [&](auto def) {
            return std::ranges::find(code[branch].uses, def) != code[branch].uses.end();
        });
    }
    for (const auto& hold : holds)
        for (const auto reader : hold.readers)
            model.groups[model.place[hold.from].first].holds.push_back(
                {hold.unit, model.place[hold.from].second, model.place[reader].second});
    const auto link = [&](std::size_t from, std::size_t to, int clocks, int passes = 0) {
        if (phi_instruction(code[from]) || phi_instruction(code[to]) || from == branch || to == branch) return;
        const auto [a, x] = model.place[from];
        const auto [b, y] = model.place[to];
        if (a != b || passes) model.links.push_back({a, b, clocks + x - y, passes});
    };
    // The first operation that writes the register of a value: those that
    // change a part of it, and copies, keep it.
    const auto origin = [&](std::size_t i) {
        for (;;) {
            std::optional<std::size_t> from;
            for (std::size_t use = 0; use < code[i].uses.size(); ++use)
                if (facts[i].copy || tied(code[i], use))
                    if (const auto def = definition.find(code[i].uses[use].id); is_virtual(code[i].uses[use]) && def != definition.end())
                        from = def->second;
            if (!from || *from >= i) return i;
            i = *from;
        }
    };
    std::vector<std::optional<std::int64_t>> strides(count);
    for (std::size_t i = 0; i < count; ++i)
        if (code[i].may_load || code[i].may_store || code[i].opcode == Opcode::PointerOffset)
            strides[i] = pass_stride(function, body, code[i]);
    for (std::size_t i = 0; i < count; ++i) {
        if (phi_instruction(code[i])) continue;
        const auto& op = code[i];
        for (std::size_t k = 0; k < op.uses.size(); ++k) {
            const auto use = op.uses[k];
            if (!is_virtual(use)) continue;
            const auto clocks = [&](std::size_t from) { return facts[from].copy ? 0 : tied(op, k) ? 1 : static_cast<int>(facts[from].latency); };
            auto def = definition.find(use.id);
            if (def != definition.end()) {
                link(def->second, i, clocks(def->second));
                // Its register is free again before the next pass needs it.
                if (const auto first = origin(def->second); first != i) link(i, first, 1, 1);
            } else if (const auto phi = phis.find(use.id); phi != phis.end()) {
                const auto next = incoming(*phi->second, body.id);
                if (!next || !is_virtual(*next) || (def = definition.find(next->id)) == definition.end()) continue;
                const bool stepped = code[def->second].opcode == Opcode::PointerOffset && i != def->second;
                if (stepped && !tied(op, k) && strides[i].value_or(0)) continue;
                link(def->second, i, clocks(def->second), 1);
                if (def->second != i && origin(def->second) != i) link(i, origin(def->second), 1);
            }
            if (tied(op, k)) for (const auto other : readers[use.id]) if (other < i) link(other, i, 1);
        }
    }
    // A carry from the pass before, or for the next one, holds its place too.
    std::vector<std::vector<std::size_t>> order(count);
    values.order(order, [&](std::size_t from, std::size_t to) {
        if (std::ranges::find(order[from], to) != order[from].end()) return;
        order[from].push_back(to);
        link(from, to, 1);
    });
    // What a store writes may be read or written again, in this pass or a later one.
    for (std::size_t i = 0; i < count; ++i) for (std::size_t j = 0; j < count; ++j) {
        if (i == j || !code[i].may_store || !(code[j].may_load || code[j].may_store)) continue;
        for (int passes = 0; passes < stages; ++passes) {
            bool meet = true;
            if (code[i].memory && code[j].memory) {
                auto other = *code[j].memory;
                if (passes && strides[j]) other.address.offset += *strides[j] * passes;
                else if (passes) hide_address(other, outside - 1);
                meet = code[j].may_store ? mir::may_alias(*code[i].memory, other)
                                         : mir::may_read_written(*code[i].memory, other);
            }
            if (meet && (passes || i < j)) link(i, j, 1, passes);
            else if (meet) link(j, i, 1);
        }
    }
    // The registers that the values of a pass take, and those left to them
    // by what the loop only reads or passes by.
    const auto vector = [](machine::Register reg) { return reg.mode.bits == 128; };
    floating_scratch_channels_ = floating_scratch_channels(function);
    model.room = {static_cast<unsigned>(allocatable_gprs(function).size()), static_cast<unsigned>(allocatable_fprs().size())};
    floating_scratch_channels_ = 0;
    std::unordered_map<std::uint32_t, std::size_t> value_of;
    for (std::size_t i = 0; i < count; ++i) {
        if (phi_instruction(code[i]) || i == branch) continue;
        for (const auto def : code[i].defs) if (is_virtual(def)) {
            value_of[def.id] = model.values.size();
            model.values.push_back({{model.place[i].first, model.place[i].second}, {}, vector(def)});
        }
    }
    std::unordered_set<std::uint32_t> outer;
    for (std::size_t i = 0; i < count; ++i) {
        if (phi_instruction(code[i])) continue;
        for (const auto use : code[i].uses) {
            if (!is_virtual(use)) continue;
            auto value = value_of.find(use.id);
            int passes = 0;
            if (const auto phi = phis.find(use.id); phi != phis.end()) {
                const auto next = incoming(*phi->second, body.id);
                value = next && is_virtual(*next) ? value_of.find(next->id) : value_of.end();
                passes = 1;
            }
            if (value == value_of.end()) outer.insert(use.id);
            else if (i != branch) model.values[value->second].readers.push_back({model.place[i].first, model.place[i].second, passes});
        }
    }
    const auto live = virtual_live_out(function);
    for (const auto id : live[body.id.value])
        if (!value_of.contains(id) && !phis.contains(id)) outer.insert(id);
    for (const auto id : outer) {
        auto& room = model.room[function.virtual_registers[id].bits == 128];
        room -= std::min(room, 1U);
    }
    for (auto& room : model.room) room -= std::min(room, static_cast<unsigned>(spared_colors_));
    std::array<int, 2> words{};
    for (const auto& part : model.groups) for (const auto& word : part.words)
        if (word.pipe != PassPipe::None) words[word.pipe == PassPipe::Vector] += word.length;
    model.interval = std::max(words[0] + 2, words[1] + 1);
    return model;
}

// Lets a loop whose passes leave the carry clear, and that reads it, start
// with a clear one too. In front of it nothing has set the carry, so that a
// program may not rely on what it holds.
void MachineLowerer::clear_loop_carry(machine::Function& function, const machine::Block& body) const {
    const auto head = pass_head(function, body)->id;
    const auto carry = carry_on_entry(function);
    if (carry[body.id.value] == Carry::Clear || carry_behind(body.instructions, Carry::Clear) != Carry::Clear ||
        std::ranges::none_of(body.instructions, [&](const auto& op) { return issue_facts(op).reads & rsp_carry; })) return;
    machine::Block* front = nullptr;
    for (const auto id : function.blocks[head.value].predecessors) {
        if (id == body.id) continue;
        if (front) return;
        front = &function.blocks[id.value];
    }
    if (!front || carry_behind(front->instructions, carry[front->id.value]) != Carry::Unspecified) return;
    for (const auto* form : find_instruction_forms(subtarget_.target(), "$::_ctc2")) {
        if (form->feature != "rsp") continue;
        auto clear = target_instruction(Opcode::Machine, front->instructions.back().location);
        const auto zero = machine::Register::physical_register({0}, machine::i32);
        clear.operands = {immediate_operand(instruction_form_id(subtarget_.target(), *form).value, 0, machine::i32),
                          register_operand(zero), immediate_operand(0, 0, machine::i32)};
        clear.uses = {zero};
        clear.has_side_effects = true;
        front->instructions.insert(front->instructions.end() - 1, std::move(clear));
        return;
    }
}

// The bytes that `op` adds to one of its loop's pointers for the next pass.
std::optional<std::int64_t> MachineLowerer::pointer_step(const machine::Instruction& op) {
    const auto* bytes = op.opcode == Opcode::PointerOffset && op.uses.size() == 1 && is_virtual(op.uses.front())
        ? std::get_if<machine::ImmediateOperand>(&op.operands.back()) : nullptr;
    return bytes ? std::optional(static_cast<std::int64_t>(bytes->value)) : std::nullopt;
}

// For each loop that the schedule leaves waiting, the plan with which a pass
// takes the fewest clocks. `function` is scheduled; the result is not.
bool MachineLowerer::overlap_loops(machine::Function& function) {
    pass_plans_.clear();
    bool changed = false;
    const auto weights = block_weights(function);
    const auto scheduled = latency_clocks_;
    const auto blocks = function.blocks.size();
    for (std::uint32_t id = 0; id < blocks; ++id) {
        const auto count = function.blocks[id].instructions.size();
        if (!function.blocks[id].reachable || weights[id] < 2 || count < 6 || count > 250 ||
            !pass_head(function, function.blocks[id])) continue;
        auto untouched = function;
        clear_loop_carry(function, function.blocks[id]);
        // An access behind the step of its pointer uses the old one, so that
        // it can move to either side.
        std::unordered_set<std::uint32_t> pointers;
        for (const auto& phi : pass_head(function, function.blocks[id])->instructions)
            if (phi_instruction(phi)) pointers.insert(phi.defs.front().id);
        auto& code = function.blocks[id].instructions;
        for (std::size_t i = 0; i < count; ++i)
            if (const auto bytes = pointer_step(code[i]); bytes && pointers.contains(code[i].uses.front().id))
                for (auto at = i + 1; at + 1 < count; ++at)
                    (void)displace_access(code[at], code[i].defs.front(), code[i].uses.front(), -*bytes);
        latency_schedules_ = ordered_stores_ = true;
        const auto model = pass_model(function, function.blocks[id], 3);
        latency_schedules_ = ordered_stores_ = false;
        const auto original = function;
        // A plan as a function whose passes overlap and the clock of each
        // instruction of the block. A word in front of the loop weighs as
        // much as one clock of eight passes.
        struct Plan { machine::Function start; std::vector<unsigned> clocks; std::size_t added{}, price{}; };
        const auto weigh = [&](Plan& plan, unsigned effort) {
            function = plan.start;
            std::vector<bool> only(function.blocks.size());
            only[id] = true;
            pass_plans_[id] = plan.clocks;
            search_effort_ = effort;
            (void)latency_pass(function, only);
            search_effort_ = 1;
            plan.price = 8 * std::size_t{latency_clocks_[id]} + plan.added;
        };
        // A number above the clock of an operation tells how many passes
        // ahead it runs.
        constexpr unsigned ahead = 4096;
        const auto overlap = [&](const std::vector<int>& times, int interval, int stages) {
            Plan plan{original, std::vector<unsigned>(count)};
            auto& clocks = plan.clocks;
            for (std::size_t i = 0; i + 1 < count; ++i) {
                if (phi_instruction(original.blocks[id].instructions[i])) continue;
                const auto [group, at] = model.place[i];
                const auto start = times[group];
                clocks[i] = static_cast<unsigned>(start % interval + at) +
                    ahead * static_cast<unsigned>(stages - 1 - start / interval);
            }
            while (std::ranges::max(clocks) >= ahead) {
                std::vector<bool> wanted;
                for (const auto clock : clocks) wanted.push_back(clock >= ahead);
                latency_schedules_ = ordered_stores_ = true;
                const auto early = early_operations(plan.start, plan.start.blocks[id], wanted);
                latency_schedules_ = ordered_stores_ = false;
                for (std::size_t i = 0; i < clocks.size(); ++i) clocks[i] = early[i] ? clocks[i] - ahead : clocks[i] % ahead;
                const auto moved = static_cast<std::size_t>(std::ranges::count(early, true));
                if (!moved || !overlap_passes(plan.start, {id}, early, &clocks)) break;
                plan.added += moved;
            }
            return plan;
        };
        // The best of many plans by their own clocks are worth a search.
        std::vector<Plan> plans;
        auto least = 8 * std::size_t{scheduled[id]};
        const auto attempts = options_.expensive_optimizations ? 600U : 200U;
        const auto distance = static_cast<int>(PairIssue(subtarget_).cost(IssueClass::LoadDistance));
        for (int interval = model.interval, step = 8;
             8 * static_cast<std::size_t>(interval + 1) < least && plans.size() < 12; interval += step++ / 8) {
            bool found = false;
            for (int stages = 2; stages < 4 && !found; ++stages) {
                ModuloScheduler scheduler(model.groups, model.links, interval, stages, distance);
                for (unsigned variant = 0; variant < attempts && plans.size() < 12; ++variant) {
                    const auto times = scheduler.attempt(variant);
                    if (!times) continue;
                    const auto needed = pass_pressure(model.values, *times, interval);
                    if (needed[0] > model.room[0] || needed[1] > model.room[1]) continue;
                    found = true;
                    auto& plan = plans.emplace_back(overlap(*times, interval, stages));
                    weigh(plan, 0);
                    least = std::min(least, plan.price);
                }
            }
        }
        std::ranges::stable_sort(plans, {}, &Plan::price);
        if (plans.size() > 3) plans.erase(plans.begin() + 3, plans.end());
        for (auto& plan : plans) weigh(plan, 8);
        const auto best = std::ranges::min_element(plans, {}, &Plan::price);
        const bool kept = best != plans.end() && best->price < 8 * std::size_t{scheduled[id]};
        pass_plans_.erase(id);
        if (kept) pass_plans_[id] = std::move(best->clocks);
        changed |= kept;
        function = std::move(kept ? best->start : untouched);
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
