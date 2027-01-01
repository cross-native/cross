// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_allocation.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// The channels of the function's returned cells, and its calls'
// copy-ins and copy-outs of the cells that their callees return, which
// plan_dynamic_interfaces found in these places: each copy-in just
// before its call in its block, and each copy-out after it.
machine::Register MachineLowerer::cell_temporary(hir::TypeId type, SourceLocation loc) {
    const auto value = create_integer_temporary(current_, mode_for(hir_, type), loc, "cell");
    if (is_floating(hir_, type))
        current_.virtual_register_classes[value.id] = machine::VirtualRegisterClass::Floating;
    return value;
}

// The source scope check handles repeated names. In FR=0 a double
// also owns the next FPR. Check the lifetimes of just the bindings
// whose physical units can overlap.
void MachineLowerer::check_hard_pairs(const mir::ManagedFunction& source) {
    if (!paired_fprs(subtarget_) || hard_widths_.size() < 2) return;
    std::vector<std::pair<unsigned, unsigned>> pairs;
    for (const auto& [slot, reg] : hard_slots_) {
        if (reg.value < fpr_physical_base || type_bits(hir_, source.slots[slot].type) != 64 ||
            !hard_widths_.contains(reg.value + 1)) continue;
        for (const auto& [other, half] : hard_slots_)
            if (half.value == reg.value + 1) pairs.emplace_back(slot, other);
    }
    if (pairs.empty()) return;
    // Expose only these register slots to the frame lifetime analysis.
    auto objects = source;
    for (auto& slot : objects.slots) {
        slot.distinct = !hard_slots_.contains(slot.id.value);
        slot.physical_location.reset();
        slot.is_volatile = false;
    }
    const auto lifetimes = mir::slot_conflicts(objects, hir_, StackReuse::All);
    for (const auto [slot, other] : pairs) {
        if (!lifetimes.shared[slot] || std::ranges::find(lifetimes.conflicts[slot], other) !=
                lifetimes.conflicts[slot].end())
            diagnostics_.error(source.slots[other].location, "overlapping MIPS hard register objects");
    }
}

// A bound object's value is needed up to its next write or lifetime
// boundary. Calls can split that range even when its next read is in a
// different block.
std::vector<RegisterUnits> MachineLowerer::hard_liveness(const mir::ManagedFunction& source) const {
    if (hard_widths_.empty()) return {};
    std::vector<RegisterUnits> reads(source.blocks.size()), kills(reads.size()), incoming(reads.size());
    const auto effect = [&](const mir::ManagedValue& value, RegisterUnits& live) {
        if (!value.slot || !hard_slots_.contains(value.slot->value)) return;
        const auto& slot = source.slots[value.slot->value];
        if (!hard_widths_.contains(hard_slots_.at(value.slot->value).value)) return;
        const auto units = endpoint_units(subtarget_, *slot.physical_location, type_bits(hir_, slot.type));
        if (value.kind == mir::ValueKind::Load) live |= units;
        if (value.kind == mir::ValueKind::Store || value.kind == mir::ValueKind::LifetimeStart ||
            value.kind == mir::ValueKind::LifetimeEnd) live &= ~units;
    };
    for (const auto& block : source.blocks) {
        auto& gen = reads[block.id.value];
        RegisterUnits surviving;
        surviving.set();
        for (auto id : std::views::reverse(block.values)) {
            effect(source.values[id.value], gen);
            effect(source.values[id.value], surviving);
        }
        kills[block.id.value] = ~surviving;
    }
    const auto outgoing = [&](const mir::ManagedBlock& block) {
        RegisterUnits out;
        for (auto successor : block.terminator.successors) out |= incoming[successor.value];
        return out;
    };
    bool changed;
    do {
        changed = false;
        for (const auto& block : std::views::reverse(source.blocks)) {
            const auto i = block.id.value;
            const auto next = reads[i] | (outgoing(block) & ~kills[i]);
            if (incoming[i] != next) { incoming[i] = next; changed = true; }
        }
    } while (changed);
    std::vector<RegisterUnits> after(source.values.size());
    for (const auto& block : source.blocks) {
        auto live = outgoing(block);
        for (auto id : std::views::reverse(block.values)) {
            after[id.value] = live;
            effect(source.values[id.value], live);
        }
    }
    return after;
}

// Keep bound objects through call setup, the call's own writes, and
// result capture. Their temporary values use ordinary call preservation.
void MachineLowerer::protect_hard_registers(machine::Instruction& instruction, RegisterUnits live) {
    if (live.none() || instruction.must_tail) return;
    RegisterUnits clobbered;
    for (const auto reg : instruction.clobbers) {
        if (reg.kind != machine::RegisterKind::Physical || reg.id >= 64) continue;
        allocated_register_units(subtarget_, current_, reg, false,
                                 [&](auto unit) { clobbered.set(unit); });
    }
    // Selection can expand an operation into several words using the
    // emitter staging registers, even when allocation is disabled.
    if (instruction.kind == machine::InstructionKind::Target &&
        instruction.opcode != Opcode::Machine && instruction.opcode != Opcode::LifetimeStart &&
        instruction.opcode != Opcode::LifetimeEnd && instruction.opcode != Opcode::Parameter &&
        instruction.opcode != Opcode::Fparameter && instruction.opcode != Opcode::Phi) {
        const auto protect = [&](unsigned id) {
            if (!live.test(id) || clobbered.test(id)) return;
            instruction.clobbers.push_back(machine::Register::physical_register({id}, machine::i32));
            clobbered.set(id);
        };
        if (!keeps_low_scratches(current_, instruction)) {
            for (unsigned slot : {0U, 1U}) protect(staging_gpr(current_, slot).value);
        }
        if (uses_scratch_colors(instruction)) {
            for (unsigned slot : {2U, 3U}) protect(staging_gpr(current_, slot).value);
        }
        for (unsigned id = fpr_physical_base; id < fpr_physical_base + 6; ++id) protect(id);
    }
    for (const auto& [id, bits] : hard_widths_) {
        const auto hard = machine::Register::physical_register({id},
            {static_cast<std::uint16_t>(bits)});
        if (!live.test(id)) continue;
        if (!clobbered.test(id) && !(id >= fpr_physical_base && bits == 64 &&
            paired_fprs(subtarget_) && clobbered.test(id ^ 1U))) continue;
        const auto temp = abi_temporary(bits, id >= fpr_physical_base, instruction.location);
        machine::Instruction copy;
        copy.kind = machine::InstructionKind::Copy;
        copy.location = instruction.location;
        copy.defs = {temp};
        copy.uses = {hard};
        prelude_.insert(prelude_.begin(), copy);
        std::swap(copy.uses, copy.defs);
        postlude_.push_back(std::move(copy));
    }
}

void MachineLowerer::prepare_returned_cells(const mir::ManagedFunction& source) {
    returned_channels_.clear();
    block_cells_.clear();
    vanishing_values_.clear();
    vanishing_slots_.clear();
    cell_inputs_.clear();
    cell_loads_.clear();
    cell_definitions_.clear();
    cell_outputs_.clear();
    std::unordered_map<std::uint32_t, mir::BlockId> naked_cells;
    const auto& entity = hir_.function(source.source);
    manual_channels_.clear();
    manual_output_pointers_.clear();
    if (const auto layout = !entity.naked && hir::manual_interface(entity)
            ? own_interface_layout(current_) : std::nullopt) {
        for (const auto& slot : source.slots) {
            if (!slot.live_on_return || !slot.source_parameter) continue;
            const auto index = *slot.source_parameter;
            const auto& output = layout->manual_outputs[index];
            if (!output)
                manual_channels_.emplace(index, abi_temporary(hir_.address_bits, false, slot.location));
            else if (output->indirect_value_bits)
                manual_output_pointers_.emplace(index, abi_temporary(hir_.address_bits, false, slot.location));
        }
    }
    for (const auto& block : source.blocks) {
        for (const auto id : block.values) {
            const auto& value = source.values[id.value];
            if (value.kind == mir::ValueKind::Parameter &&
                planned_unread(entity, value.parameter_index)) {
                vanishing_values_.insert(id.value);
            }
            if (value.kind == mir::ValueKind::Parameter &&
                planned_output(entity, value.parameter_index)) {
                if (entity.dynamic_registers)
                    returned_channels_.emplace(id.value, value.parameter_index);
                if (entity.parameters[value.parameter_index].mode == ParameterMode::Out) {
                    vanishing_values_.insert(id.value);
                }
            }
            if (value.kind != mir::ValueKind::Call || !value.callee) continue;
            const auto& callee = hir_.function(*value.callee);
            for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
                const auto& channel = value.call_arguments[index].cell;
                if (planned_output(callee, index) && channel) {
                    vanishing_slots_.insert(channel->value);
                    if (callee.naked) {
                        const auto [first, inserted] = naked_cells.emplace(channel->value, block.id);
                        if (!inserted && first->second != block.id)
                            vanishing_slots_.erase(channel->value);
                    }
                }
            }
        }
    }
    // A later argument can branch after an inout's copy-in. Keep the
    // actual cell when its accesses span blocks.
    if (!naked_cells.empty()) {
        for (const auto& block : source.blocks) {
            for (const auto id : block.values) {
                const auto& v = source.values[id.value];
                if (!v.slot || (v.kind != mir::ValueKind::Load && v.kind != mir::ValueKind::Store)) continue;
                const auto call = naked_cells.find(v.slot->value);
                if (call != naked_cells.end() && call->second != block.id)
                    vanishing_slots_.erase(v.slot->value);
            }
        }
    }
    for (const auto& block : source.blocks) {
        std::unordered_map<std::uint32_t, std::uint32_t> copied_in;
        std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> called;
        for (const auto id : block.values) {
            const auto& value = source.values[id.value];
            if (value.kind == mir::ValueKind::Store && value.slot &&
                vanishing_slots_.contains(value.slot->value)) {
                copied_in[value.slot->value] = id.value;
                vanishing_values_.insert(id.value);
            } else if (value.kind == mir::ValueKind::Load && value.slot &&
                       vanishing_slots_.contains(value.slot->value)) {
                if (const auto found = called.find(value.slot->value);
                    found != called.end()) {
                    cell_loads_.emplace(id.value, found->second);
                }
            } else if (value.kind == mir::ValueKind::Call && value.callee) {
                const auto& callee = hir_.function(*value.callee);
                for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
                    const auto& channel = value.call_arguments[index].cell;
                    if (!planned_output(callee, index) || !channel) continue;
                    if (const auto found = copied_in.find(channel->value);
                        found != copied_in.end()) {
                        cell_inputs_.emplace(
                            std::pair{id.value, index},
                            source.values[found->second].operands.front());
                        copied_in.erase(found);
                    }
                    called[channel->value] = {id.value, index};
                }
            }
        }
    }
    // A call defines the value of its cell's only copy-out itself.
    std::map<std::pair<std::uint32_t, std::size_t>, std::vector<std::uint32_t>> copies;
    for (const auto& [load, call] : cell_loads_) copies[call].push_back(load);
    for (const auto& [call, loads] : copies) {
        if (loads.size() != 1) continue;
        cell_definitions_.emplace(call, mir::ValueId{loads.front()});
        cell_loads_.erase(loads.front());
        vanishing_values_.insert(loads.front());
    }
    // Nothing addresses a vanished channel, whose slot stays, elided,
    // only so that slots keep MIR's numbering.
    for (const auto slot : vanishing_slots_) {
        if (slot < current_.stack_slots.size()) current_.stack_slots[slot].elided = true;
    }
}

// A naked body's hard-bound registers also hold temporaries. A value in
// one block takes a hard register H when, wherever the object's value in
// H is still needed, H holds exactly that value, and no other value is
// written to H while it lives. Values read from or stored to the object
// go first, which removes their copies; any other value may then use an
// H the function writes anyway. A value that fails keeps an ordinary
// color.
void MachineLowerer::coalesce_hard_registers(
    machine::Function& function,
    const native::AllocationProblem& problem) const {
    const auto count = function.virtual_registers.size();
    const auto& entity = hir_.function(function.source);
    const auto is_copy = [](const machine::Instruction& instruction) {
        return instruction.kind == machine::InstructionKind::Copy &&
               instruction.defs.size() == 1 &&
               instruction.uses.size() == 1;
    };
    const auto physical = [](const machine::Register& value,
                             std::uint32_t id) {
        return value.kind == machine::RegisterKind::Physical &&
               value.id == id;
    };
    const auto mentions = [](const std::vector<machine::Register>& list,
                             std::uint32_t id) {
        return std::any_of(list.begin(), list.end(),
                           [&](const machine::Register& value) {
                               return value.kind ==
                                          machine::RegisterKind::Virtual &&
                                      value.id == id;
                           });
    };
    std::unordered_set<std::uint32_t> hard_registers;
    for (const auto& [slot, hard] : hard_slots_) {
        (void)slot;
        hard_registers.insert(hard.value);
    }
    // Only a return through the incoming link has the caller's known
    // outputs. Other raw transfers can pass arbitrary machine state.
    const auto link = *gpr_id("ra");
    const auto layout = entry_layout(hir_, subtarget_, options_, entity);
    const bool keeps_link = layout && !physical_writes(function).test(link.value);
    const auto returns_to_caller = [&](const machine::Block& block) {
        if (!keeps_link || !block.successors.empty()) return false;
        const auto& code = block.instructions;
        for (auto it = code.rbegin(); it != code.rend(); ++it) {
            if (it->kind == machine::InstructionKind::Unreachable) continue;
            if (it->uses.size() != 1) return false;
            if (it->kind != machine::InstructionKind::IndirectBranch) {
                if (it->opcode != Opcode::Machine) return false;
                const auto& form = subtarget_.target().instructions.at(
                    std::get<machine::ImmediateOperand>(it->operands.front()).value);
                if (form.control != InstructionControlEffect::RawReturn) return false;
            } else if (!std::holds_alternative<machine::RegisterOperand>(it->operands.front())) {
                return false;
            }
            const auto target = it->uses.front();
            return physical(target, link.value) || std::any_of(code.begin(), code.end(), [&](const auto& op) {
                return is_copy(op) && op.defs.front() == target && physical(op.uses.front(), link.value);
            });
        }
        return false;
    };
    // Follow local edges through joins and loops. An arbitrary
    // transfer can observe every bound register, even when it also
    // has local successors. A return can discard consumed clobbers.
    struct BoundFlow {
        PhysicalSet reads, written, consumed, in, out;
    };
    std::vector<BoundFlow> flow(function.blocks.size());
    for (const auto& block : function.blocks) {
        auto& state = flow[block.id.value];
        for (const auto& op : block.instructions) {
            if (op.kind == machine::InstructionKind::IndirectBranch || block.successors.empty())
                state.out.set();
            const auto reads = register_units(subtarget_, function, op.uses);
            const auto writes = register_units(subtarget_, function, op.defs);
            state.reads |= reads & ~state.written;
            state.written |= writes;
            state.consumed = (state.consumed | reads) & ~writes;
        }
        if (returns_to_caller(block)) {
            for (const auto& name : entity.clobbers) {
                const auto id = physical_register_id(name);
                if (id && id->value < state.out.size() && !layout_uses_register(*layout, name))
                    state.out.reset(id->value);
            }
        }
    }
    bool changed;
    do {
        changed = false;
        for (const auto& block : std::views::reverse(function.blocks)) {
            auto& state = flow[block.id.value];
            for (auto successor : block.successors) state.out |= flow[successor.value].in;
            const auto in = state.reads | (state.out & ~state.written);
            changed |= in != std::exchange(state.in, in);
        }
    } while (changed);
    for (const bool connected : {true, false}) {
        for (const auto hard_id : hard_registers) {
            const machine::PhysicalRegisterId hard{hard_id};
            const bool floating = hard_id >= fpr_physical_base;
            const auto name = floating ? fpr_name(hard) : gpr_name(hard);
            // Writable without a program store: declared or an interface.
            bool writable = std::ranges::find(entity.clobbers, name) != entity.clobbers.end() ||
                entity.result_location == name ||
                std::any_of(entity.parameters.begin(), entity.parameters.end(),
                            [&](const hir::Parameter& parameter) {
                                return parameter.physical_location == name;
                            });
            for (const auto& block : function.blocks) {
                for (const auto& instruction : block.instructions) {
                    writable = writable ||
                               (is_copy(instruction) &&
                                physical(instruction.defs.front(), hard_id));
                }
            }
            for (const auto& block : function.blocks) {
                const auto& code = block.instructions;
                const auto size = code.size();
                const auto defines = [&](std::size_t index) {
                    return std::any_of(
                        code[index].defs.begin(), code[index].defs.end(),
                        [&](const machine::Register& value) {
                            return physical(value, hard_id);
                        });
                };
                // A final write without a reader can be the state
                // handed on by the exit. Only release a consumed value.
                const auto& state = flow[block.id.value];
                std::vector<bool> needed(size + 1);
                needed.back() = state.out.test(hard_id) || !state.consumed.test(hard_id);
                for (std::size_t index = size; index-- > 0;) {
                    needed[index] = needed[index + 1];
                    if (defines(index)) needed[index] = false;
                    if (std::any_of(code[index].uses.begin(),
                                    code[index].uses.end(),
                                    [&](const machine::Register& value) {
                                        return physical(value, hard_id);
                                    })) {
                        needed[index] = true;
                    }
                }
                // The value equal to the object's value at each position.
                std::vector<std::optional<std::uint32_t>> content(size + 1);
                for (std::size_t index = 0; index < size; ++index) {
                    content[index + 1] = content[index];
                    const auto& instruction = code[index];
                    if (is_copy(instruction) &&
                        physical(instruction.uses.front(), hard_id) &&
                        instruction.defs.front().kind ==
                            machine::RegisterKind::Virtual) {
                        content[index + 1] = instruction.defs.front().id;
                    } else if (is_copy(instruction) &&
                               physical(instruction.defs.front(), hard_id) &&
                               instruction.uses.front().kind ==
                                   machine::RegisterKind::Virtual) {
                        content[index + 1] = instruction.uses.front().id;
                    } else if (defines(index)) {
                        content[index + 1].reset();
                    }
                }
                const auto try_assign = [&](std::uint32_t id) {
                    if (id >= count || !problem.values[id].active ||
                        function.virtual_register_assignments[id] ||
                        (function.virtual_register_classes[id] ==
                         machine::VirtualRegisterClass::Floating) != floating ||
                        problem.live.blocks[problem.live.index(block.id)].in.contains(id) ||
                        problem.live.blocks[problem.live.index(block.id)].out.contains(id)) {
                        return;
                    }
                    std::optional<std::size_t> first;
                    std::size_t last = 0;
                    for (std::size_t index = 0; index < size; ++index) {
                        if (mentions(code[index].defs, id) && !first) {
                            first = index;
                        }
                        if (mentions(code[index].uses, id)) last = index;
                    }
                    if (!first) return;
                    last = std::max(last, *first);
                    // A definition writes H even when nothing reads it,
                    // and an early one before its instruction reads H.
                    const auto& defining = code[*first];
                    const bool early = std::ranges::any_of(defining.constraints, [&](const auto& constraint) {
                        return constraint.kind == machine::OperandConstraint::Kind::Early &&
                            constraint.role == machine::OperandConstraint::Role::Def &&
                            defining.defs[constraint.index].id == id;
                    });
                    for (std::size_t position = *first + (early ? 0 : 1);
                         position <= std::max(last, *first + 1); ++position) {
                        if (needed[position] && content[position] != id) {
                            return;
                        }
                        if (position < last && defines(position) &&
                            !(is_copy(code[position]) &&
                              code[position].uses.front() ==
                                  machine::Register::virtual_register(
                                      {id}, function.virtual_registers[id]))) {
                            return;
                        }
                    }
                    if (std::any_of(problem.values[id].neighbors.begin(),
                                    problem.values[id].neighbors.end(),
                                    [&](std::uint32_t neighbor) {
                                        return neighbor < count &&
                                               function.virtual_register_assignments
                                                       [neighbor] == hard;
                                    })) {
                        return;
                    }
                    function.virtual_register_assignments[id] = hard;
                };
                if (connected) {
                    for (const auto& instruction : code) {
                        if (!is_copy(instruction)) continue;
                        if (physical(instruction.uses.front(), hard_id) &&
                            instruction.defs.front().kind ==
                                machine::RegisterKind::Virtual) {
                            try_assign(instruction.defs.front().id);
                        } else if (physical(instruction.defs.front(),
                                            hard_id) &&
                                   instruction.uses.front().kind ==
                                       machine::RegisterKind::Virtual) {
                            try_assign(instruction.uses.front().id);
                        }
                    }
                    continue;
                }
                if (!writable) continue;
                for (const auto& instruction : code) {
                    for (const auto& definition : instruction.defs) {
                        if (definition.kind == machine::RegisterKind::Virtual) {
                            try_assign(definition.id);
                        }
                    }
                }
            }
        }
    }
}

} // namespace detail

} // namespace cross::mips
