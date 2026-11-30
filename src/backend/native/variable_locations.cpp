// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"

#include <algorithm>
#include <limits>

namespace cross::native {

DebugBindingSelection::DebugBindingSelection(const mir::ManagedFunction& source,
                                             machine::Function& target)
    : source_(source), target_(target), active_(!source.debug_bindings.empty()) {
    for (std::uint32_t id = 0; id < source.debug_variables.size(); ++id) {
        const auto slot = source.debug_variables[id].slot;
        if (slot && slot->value < target.stack_slots.size() && target.stack_slots[slot->value].frame_color)
            shared_locals_.emplace(slot->value, id);
    }
    active_ |= !shared_locals_.empty();
    if (!active_) return;
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> blocks(source.values.size(), none);
    for (const auto& block : source.blocks) {
        for (const auto value : block.values) {
            if (value.value < blocks.size()) blocks[value.value] = block.id.value;
        }
    }
    for (std::size_t index = 0; index < source.debug_bindings.size(); ++index) {
        const auto& binding = source.debug_bindings[index];
        if (binding.variable.value >= source.debug_variables.size()) continue;
        // The nearest value before the binding that its block still holds.
        const auto anchor = std::find_if(
            binding.after.begin(), binding.after.end(), [&](mir::ValueId value) {
                return value.value < blocks.size() && blocks[value.value] == binding.block.value;
            });
        if (anchor == binding.after.end()) starts_[binding.block.value].push_back(index);
        else after_[anchor->value].push_back(index);
    }

    // What each variable holds on entry to each block: what every
    // predecessor leaves it holding.
    const auto count = source.debug_variables.size();
    entries_.assign(source.blocks.size(), State(count));
    std::vector<State> exits(source.blocks.size(), State(count));
    for (auto& held : entries_[source.entry.value]) held.kind = Held::Kind::None;
    const auto run = [&](const mir::ManagedBlock& block, State state) {
        if (const auto found = starts_.find(block.id.value); found != starts_.end())
            apply(found->second, state);
        for (const auto value : block.values) advance(value, state);
        return state;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : source.blocks) {
            State state(count);
            if (block.id == source.entry) {
                state = entries_[block.id.value];
            } else {
                std::vector<bool> differ(count);
                bool first = true;
                for (const auto predecessor : block.predecessors) {
                    if (predecessor.value >= exits.size()) continue;
                    const auto& out = exits[predecessor.value];
                    for (std::size_t variable = 0; variable < count; ++variable) {
                        const auto& incoming = out[variable];
                        auto& merged = state[variable];
                        if (incoming.kind == Held::Kind::Unknown) continue;
                        if (first || merged.kind == Held::Kind::Unknown) {
                            merged = incoming;
                        } else if (merged != incoming) {
                            merged = Held{Held::Kind::None};
                            differ[variable] = true;
                        }
                    }
                    first = false;
                }
                // A phi that joins exactly what each predecessor leaves a
                // variable holding holds the variable.
                for (std::size_t variable = 0; variable < count; ++variable) {
                    if (!differ[variable]) continue;
                    for (const auto id : block.values) {
                        const auto& phi = source.values[id.value];
                        if (phi.kind != mir::ValueKind::Phi) break;
                        const bool joins = phi.incoming.size() == block.predecessors.size() &&
                            std::all_of(phi.incoming.begin(), phi.incoming.end(),
                                        [&](const mir::PhiIncoming& incoming) {
                                            if (incoming.predecessor.value >= exits.size()) return false;
                                            const auto& held = exits[incoming.predecessor.value][variable];
                                            return held.kind == Held::Kind::Unknown ||
                                                   (held.kind == Held::Kind::Value &&
                                                    held.value == incoming.value);
                                        });
                        if (joins) {
                            state[variable] = Held{Held::Kind::Value, id};
                            break;
                        }
                    }
                }
            }
            auto out = run(block, state);
            if (state != entries_[block.id.value] || out != exits[block.id.value]) {
                entries_[block.id.value] = std::move(state);
                exits[block.id.value] = std::move(out);
                changed = true;
            }
        }
    }
}

void DebugBindingSelection::apply(const std::vector<std::size_t>& bindings, State& state) const {
    for (const auto index : bindings) {
        const auto& binding = source_.debug_bindings[index];
        state[binding.variable.value] = binding.value
            ? Held{Held::Kind::Value, *binding.value}
            : Held{Held::Kind::None};
    }
}

void DebugBindingSelection::begin_block(const mir::ManagedBlock& block, machine::Block& target) {
    if (!active_) return;
    block_ = block.id;
    target.origins = {block.id};
    current_ = entries_[block.id.value];
    if (const auto found = starts_.find(block.id.value); found != starts_.end())
        apply(found->second, current_);
}

void DebugBindingSelection::advance(mir::ValueId id, State& state) const {
    if (const auto found = after_.find(id.value); found != after_.end())
        apply(found->second, state);
    const auto& value = source_.values[id.value];
    if (value.slot && (value.kind == mir::ValueKind::LifetimeStart || value.kind == mir::ValueKind::LifetimeEnd)) {
        if (const auto at = shared_locals_.find(value.slot->value); at != shared_locals_.end())
            state[at->second] = Held{value.kind == mir::ValueKind::LifetimeStart ? Held::Kind::Local : Held::Kind::None};
    }
}

void DebugBindingSelection::after_value(mir::ValueId value) {
    if (active_) advance(value, current_);
}

void DebugBindingSelection::mark(std::vector<machine::Instruction>& instructions,
                                 std::size_t first) {
    if (!active_ || first >= instructions.size()) return;
    if (states_.empty() || states_.back() != current_ || origins_.back() != block_) {
        states_.push_back(current_);
        origins_.push_back(block_);
    }
    for (auto index = first; index < instructions.size(); ++index) {
        if (instructions[index].debug_state == 0)
            instructions[index].debug_state = static_cast<std::uint32_t>(states_.size());
    }
}

void DebugBindingSelection::finish(
    const hir::Module& module, const TargetInfo& target,
    const std::function<std::optional<machine::Register>(mir::ValueId)>& reg,
    const std::function<std::optional<machine::Register>(unsigned, std::uint64_t)>& entry) {
    if (!active_) return;
    // What holds each bound MIR value in the machine code.
    std::unordered_map<std::uint32_t, std::optional<machine::DebugValue>> holders;
    const auto holder = [&](std::uint32_t variable, mir::ValueId id) -> std::optional<machine::DebugValue> {
        if (id.value >= source_.values.size()) return std::nullopt;
        const auto& value = source_.values[id.value];
        const auto& type = module.type(value.type);
        const auto bytes = hir::natural_size(module, value.type, target);
        // A value narrowed or widened since it was bound is not the
        // variable's.
        if (!bytes || bytes != hir::natural_size(module, source_.debug_variables[variable].type, target))
            return std::nullopt;
        machine::DebugValue result;
        result.variable = variable;
        if (value.kind == mir::ValueKind::ConstantInteger && *bytes <= 8 &&
            (type.kind == hir::Type::Kind::Builtin || type.kind == hir::Type::Kind::Pointer)) {
            const bool is_signed = type.kind == hir::Type::Kind::Builtin &&
                (type.builtin == BuiltinType::I8 || type.builtin == BuiltinType::I16 ||
                 type.builtin == BuiltinType::I32 || type.builtin == BuiltinType::I64 ||
                 type.builtin == BuiltinType::Iptr);
            result.constant = machine::ImmediateOperand{
                value.integer, 0, machine::IntegerMode{static_cast<std::uint16_t>(*bytes * 8)},
                is_signed};
            return result;
        }
        const auto found = reg(id);
        if (!found) return std::nullopt;
        result.value = *found;
        return result;
    };
    const auto& parameters = module.function(source_.source).parameters;
    const mir::UseLists uses(source_);
    std::vector<std::optional<machine::Register>> entry_registers(source_.debug_variables.size());
    for (std::uint32_t id = 0; id < source_.debug_variables.size(); ++id) {
        const auto& variable = source_.debug_variables[id];
        if (!variable.parameter || variable.inline_site ||
            *variable.parameter >= parameters.size() ||
            parameters[*variable.parameter].mode != ParameterMode::In)
            continue;
        if (const auto bytes = hir::natural_size(module, variable.type, target))
            entry_registers[id] = entry(*variable.parameter, *bytes);
    }
    for (const auto& state : states_) {
        std::vector<machine::DebugValue> values;
        for (std::uint32_t variable = 0; variable < state.size(); ++variable) {
            if (state[variable].kind == Held::Kind::Local) {
                machine::DebugValue local;
                local.variable = variable;
                local.spill = machine::StackSlotId{source_.debug_variables[variable].slot->value};
                values.push_back(local);
                continue;
            }
            if (state[variable].kind != Held::Kind::Value) continue;
            const auto key = state[variable].value.value;
            auto found = holders.find(key);
            if (found == holders.end())
                found = holders.emplace(key, holder(variable, state[variable].value)).first;
            const auto& source = source_.values[key];
            const auto& declared = source_.debug_variables[variable];
            auto value = found->second.value_or(machine::DebugValue{});
            value.variable = variable;
            if (entry_registers[variable] && source.kind == mir::ValueKind::Parameter &&
                source.parameter_index == *declared.parameter && source.type == declared.type &&
                !source.parameter_address && !source.parameter_memory &&
                !source.parameter_byte_offset && !source.parameter_fields &&
                !source.parameter_unused && !uses.uses(source.id).empty())
                value.entry_register = entry_registers[variable];
            if (found->second || value.entry_register) values.push_back(value);
        }
        target_.debug_states.push_back(std::move(values));
    }
    target_.debug_origins = std::move(origins_);
}

const ValuePiece* debug_entry_piece(const CallLayout* layout, unsigned parameter,
                                   std::uint64_t bytes) {
    if (!layout || parameter >= layout->arguments.size()) return nullptr;
    const auto& pieces = layout->arguments[parameter].pieces;
    if (pieces.size() != 1) return nullptr;
    const auto& piece = pieces.front();
    return piece.location.kind == LocationKind::Register && piece.value_bit_offset == 0 &&
           !piece.indirect_value_bits && piece.value_bits == bytes * 8
        ? &piece : nullptr;
}

namespace {

// The constant an immediate denotes, as its type reads it.
DebugLocation constant_location(const machine::ImmediateOperand& immediate) {
    const auto bits = immediate.mode.bits;
    auto value = immediate.value;
    if (bits != 0 && bits < 64) {
        const auto mask = (std::uint64_t{1} << bits) - 1U;
        value &= mask;
        if (immediate.is_signed && ((value >> (bits - 1U)) & 1U) != 0) value |= ~mask;
    }
    return {DebugLocation::Kind::Constant, 0, static_cast<std::int64_t>(value), immediate.is_signed};
}

} // namespace

std::vector<std::uint32_t> held_states(const machine::Function& function,
                                       const machine::Block& block) {
    const auto count = block.instructions.size();
    // A state holds where its MIR block's code is; elsewhere it holds
    // nothing, as on an instruction that a pass moved there.
    const auto trusted = [&](std::uint32_t state) {
        if (state == 0 || state > function.debug_states.size()) return false;
        if (function.debug_origins.empty()) return true;
        return std::find(block.origins.begin(), block.origins.end(),
                         function.debug_origins[state - 1]) != block.origins.end();
    };
    constexpr auto nothing = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> held(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto state = block.instructions[index].debug_state;
        held[index] = state == 0 ? 0 : trusted(state) ? state : nothing;
    }
    // An instruction that a pass added holds the state of the next selected
    // instruction of its block, or else of the one before it.
    std::uint32_t next = 0;
    for (auto index = count; index-- > 0;) {
        if (held[index] != 0) next = held[index];
        else held[index] = next;
    }
    std::uint32_t last = 0;
    for (std::size_t index = 0; index < count; ++index) {
        if (held[index] != 0) last = held[index];
        else held[index] = last;
    }
    for (auto& state : held) {
        if (state == nothing) state = 0;
    }
    return held;
}

namespace {

class SpillContents {
public:
    using State = std::vector<int>;

    explicit SpillContents(const machine::Function& function) : cells_(function.stack_slots.size(), -1) {
        std::unordered_map<std::int32_t, int> offsets;
        for (const auto& slot : function.stack_slots) {
            if (slot.kind == machine::StackSlotKind::Spill && !slot.elided && slot.frame_offset)
                cells_[slot.id.value] = offsets.try_emplace(*slot.frame_offset, offsets.size()).first->second;
        }
        const State empty(offsets.size(), -1);
        for (const auto& block : function.blocks)
            entries_.emplace(block.id.value, State(offsets.size(), unseen));
        auto exits = entries_;
        if (offsets.empty()) return;
        bool changed;
        do {
            changed = false;
            for (const auto& block : function.blocks) {
                auto& entry = entries_[block.id.value];
                if (block.id == function.entry || block.predecessors.empty()) entry = empty;
                for (const auto pred : block.predecessors) {
                    const auto& from = exits.at(pred.value);
                    for (std::size_t cell = 0; cell < entry.size(); ++cell) {
                        if (entry[cell] == unseen) entry[cell] = from[cell];
                        else if (from[cell] != unseen && from[cell] != entry[cell]) entry[cell] = -1;
                    }
                }
                for (const auto slot : block.debug_phi_homes)
                    entry[static_cast<std::size_t>(cells_[slot.value])] = static_cast<int>(slot.value);
                auto state = entry;
                for (const auto& instruction : block.instructions) store(state, instruction);
                if (state != exits[block.id.value]) {
                    exits[block.id.value] = std::move(state);
                    changed = true;
                }
            }
        } while (changed);
    }

    State entry(machine::BlockId id) const { return entries_.at(id.value); }
    bool holds(const State& state, machine::StackSlotId slot) const {
        const int cell = cells_[slot.value];
        return cell >= 0 && state[static_cast<std::size_t>(cell)] == static_cast<int>(slot.value);
    }
    void store(State& state, const machine::Instruction& instruction) const {
        if (!instruction.may_store || state.empty()) return;
        const auto set = [&](machine::StackSlotId slot) {
            if (cells_[slot.value] >= 0) state[static_cast<std::size_t>(cells_[slot.value])] = static_cast<int>(slot.value);
        };
        for (const auto& operand : instruction.operands) {
            if (const auto* stack = std::get_if<machine::StackSlotOperand>(&operand)) set(stack->slot);
        }
        if (instruction.debug_paired_store) set(*instruction.debug_paired_store);
    }

private:
    static constexpr int unseen = -2;
    std::vector<int> cells_;
    std::unordered_map<std::uint32_t, State> entries_;
};

} // namespace

VariableLocations::VariableLocations(const machine::Function& function, Target given)
    : function_(function), target_(std::move(given)), active_(!function.debug_states.empty()) {
    const auto& target = target_;
    if (!active_) return;
    const auto block_count = function.blocks.size();
    for (std::size_t index = 0; index < block_count; ++index)
        blocks_.emplace(function.blocks[index].id.value, index);
    const auto entry_location = [&](const machine::DebugValue& binding) -> std::optional<DebugLocation> {
        if (binding.entry_register) {
            if (const auto reg = target.reg(*binding.entry_register))
                return DebugLocation{DebugLocation::Kind::EntryRegister, *reg, 0, false};
        }
        return {};
    };
    const auto held_states = [&](const machine::Block& source) {
        return native::held_states(function, source);
    };
    if (target.resolved) {
        states_.resize(block_count);
        writing_.resize(block_count);
        held_.resize(block_count);
        calls_.resize(block_count);
        for (std::size_t block = 0; block < block_count; ++block) {
            held_[block] = held_states(function.blocks[block]);
            for (std::size_t index = 0; index < held_[block].size(); ++index) {
                const auto held = held_[block][index];
                State state;
                if (held != 0 && held <= function.debug_states.size()) {
                    for (const auto& value : function.debug_states[held - 1]) {
                        std::optional<DebugLocation> location;
                        if (value.spill && function.stack_slots[value.spill->value].kind == machine::StackSlotKind::Local)
                            location = DebugLocation{DebugLocation::Kind::LocalSlot, value.spill->value};
                        else if (value.spill) location = target.spill_location(*value.spill);
                        else if (value.constant) location = constant_location(*value.constant);
                        else if (value.value) {
                            if (const auto reg = target.reg(*value.value))
                                location = DebugLocation{DebugLocation::Kind::Register, *reg, 0, false};
                        }
                        if (!location) location = entry_location(value);
                        if (location) state.emplace_back(value.variable, *location);
                    }
                }
                const auto written = this->written(function.blocks[block].instructions[index]);
                auto reduced = state;
                std::erase_if(reduced, [&](const auto& entry) {
                    return std::find(written.begin(), written.end(), entry.second) != written.end();
                });
                if (reduced != state) writing_[block].emplace(index, std::move(reduced));
                states_[block].push_back(std::move(state));
            }
        }
        return;
    }
    // The values that states bind, numbered densely.
    const auto value_count = function.virtual_registers.size();
    constexpr auto untracked = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> tracked(value_count, untracked);
    std::size_t tracked_count = 0;
    for (const auto& state : function.debug_states) {
        for (const auto& value : state) {
            if (value.value && value.value->kind == machine::RegisterKind::Virtual &&
                value.value->id < value_count && tracked[value.value->id] == untracked)
                tracked[value.value->id] = static_cast<std::uint32_t>(tracked_count++);
        }
    }
    const auto dense = [&](const machine::Register& reg) -> std::optional<std::uint32_t> {
        if (reg.kind != machine::RegisterKind::Virtual || reg.id >= value_count ||
            tracked[reg.id] == untracked)
            return std::nullopt;
        return tracked[reg.id];
    };
    const auto assigned = [&](std::uint32_t value) {
        return value < function.virtual_register_assignments.size() &&
               function.virtual_register_assignments[value].has_value();
    };
    const auto virtual_register = [&](std::uint32_t value) {
        return machine::Register::virtual_register({value}, function.virtual_registers[value]);
    };

    // For each allocated register and frame cell, meet its last known
    // occupant over all incoming edges. Unvisited backedges impose no
    // constraint until reached. An untracked write still kills a location.
    constexpr int empty = -1, unseen = -2;
    using Contents = std::vector<int>;
    std::unordered_map<unsigned, std::size_t> register_cells;
    std::unordered_map<std::int32_t, std::size_t> frame_cells;
    std::vector<std::optional<std::size_t>> reg_cell(value_count), home_cell(value_count);
    for (std::uint32_t id = 0; id < value_count; ++id) {
        if (const auto reg = target.reg(virtual_register(id)))
            reg_cell[id] = register_cells.try_emplace(*reg, register_cells.size()).first->second;
    }
    for (const auto& slot : function.stack_slots) {
        if (!slot.spill_for || !slot.frame_offset || slot.elided) continue;
        home_cell[slot.spill_for->value] = frame_cells.try_emplace(
            *slot.frame_offset, register_cells.size() + frame_cells.size()).first->second;
    }
    const auto write = [&](Contents& state, const machine::Instruction& inst) {
        // A machine use witnesses the value in its assigned storage. Phi
        // operands are edge uses and do not witness it inside this block.
        if (!target.is_phi(inst)) for (const auto use : inst.uses) {
            if (use.kind == machine::RegisterKind::Virtual && reg_cell[use.id])
                state[*reg_cell[use.id]] = static_cast<int>(use.id);
        }
        for (const auto* list : {&inst.defs, &inst.clobbers}) for (const auto def : *list) {
            if (const auto reg = target.reg(def)) {
                if (const auto at = register_cells.find(*reg); at != register_cells.end()) state[at->second] = empty;
            }
        }
        if (target.homes_at_definition) for (const auto def : inst.defs) {
            if (def.kind == machine::RegisterKind::Virtual && !assigned(def.id) && home_cell[def.id])
                state[*home_cell[def.id]] = static_cast<int>(def.id);
        }
        if (inst.kind == machine::InstructionKind::Call && target.splits) {
            for (const auto split : target.splits(inst)) {
                if (home_cell[split.id]) state[*home_cell[split.id]] = static_cast<int>(split.id);
            }
        }
        if (inst.may_store) for (const auto& operand : inst.operands) {
            const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
            if (!stack) continue;
            const auto& slot = function.stack_slots[stack->slot.value];
            if (slot.spill_for && home_cell[slot.spill_for->value])
                state[*home_cell[slot.spill_for->value]] = static_cast<int>(slot.spill_for->value);
        }
    };
    const auto cells = register_cells.size() + frame_cells.size();
    std::vector<Contents> incoming(block_count, Contents(cells, unseen));
    auto outgoing = incoming;
    auto transfer = incoming;
    for (std::size_t b = 0; b < block_count; ++b)
        for (const auto& inst : function.blocks[b].instructions) write(transfer[b], inst);
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t b = 0; b < block_count; ++b) {
            const auto& block = function.blocks[b];
            auto& entry = incoming[b];
            if (block.id == function.entry || block.predecessors.empty())
                std::fill(entry.begin(), entry.end(), empty);
            for (const auto pred : block.predecessors) {
                const auto& from = outgoing[blocks_.at(pred.value)];
                for (std::size_t c = 0; c < cells; ++c) {
                    if (entry[c] == unseen) entry[c] = from[c];
                    else if (from[c] != unseen && from[c] != entry[c]) entry[c] = empty;
                }
            }
            for (std::size_t c = 0; c < cells; ++c) {
                const int result = transfer[b][c] == unseen ? entry[c] : transfer[b][c];
                if (outgoing[b][c] != result) {
                    outgoing[b][c] = result;
                    changed = true;
                }
            }
        }
    }

    // Where a bound value is: a rematerialized constant anywhere, its home
    // once stored, its register while it lives and is not overwritten.
    std::optional<SpillContents> saves;
    if (!target.saved_slots.empty()) saves.emplace(function);
    SpillContents::State contents;
    const auto place = [&](std::uint32_t value, bool in_home, bool kept,
                           const std::vector<unsigned>& writes) -> std::optional<DebugLocation> {
        if (value < function.rematerialized_immediates.size() &&
            function.rematerialized_immediates[value] && !assigned(value))
            return constant_location(*function.rematerialized_immediates[value]);
        // A home that other values share holds this one while it lives.
        const auto saved = saves ? target.saved_slots[value] : std::nullopt;
        if (saved) {
            if (saves->holds(contents, *saved)) return target.spill_location(*saved);
        } else if (in_home) {
            if (const auto home = target.home(virtual_register(value))) return home;
        }
        if (!kept) return std::nullopt;
        const auto reg = target.reg(virtual_register(value));
        if (!reg || std::find(writes.begin(), writes.end(), *reg) != writes.end())
            return std::nullopt;
        return DebugLocation{DebugLocation::Kind::Register, *reg, 0, false};
    };
    const auto locate = [&](const std::vector<machine::DebugValue>& values,
                            const std::vector<bool>& kept, const Contents& occupants,
                            const std::vector<unsigned>& writes) {
        State state;
        for (const auto& value : values) {
            std::optional<DebugLocation> location;
            if (value.spill) {
                location = DebugLocation{DebugLocation::Kind::LocalSlot, value.spill->value};
            } else if (value.constant) {
                location = constant_location(*value.constant);
            } else if (const auto index = value.value ? dense(*value.value) : std::nullopt) {
                const auto id = value.value->id;
                const bool homed = home_cell[id] && occupants[*home_cell[id]] == static_cast<int>(id);
                location = place(id, homed, kept[*index], writes);
            }
            if (!location) location = entry_location(value);
            if (location) state.emplace_back(value.variable, *location);
        }
        return state;
    };

    std::vector<std::optional<unsigned>> storage(tracked_count);
    for (std::uint32_t value = 0; value < value_count; ++value) {
        if (tracked[value] != untracked)
            storage[tracked[value]] = target.reg(virtual_register(value));
    }
    const auto liveness = virtual_liveness(function, target.is_phi);
    const LivenessIdentity identity = [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
        return std::nullopt;
    };
    const std::vector<machine::DebugValue> unknown;
    states_.resize(block_count);
    writing_.resize(block_count);
    held_.resize(block_count);
    calls_.resize(block_count);
    for (std::size_t block = 0; block < block_count; ++block) {
        const auto& source = function.blocks[block];
        const auto count = source.instructions.size();
        // The bound values live before each instruction.
        std::vector<std::vector<bool>> live(count, std::vector<bool>(tracked_count));
        walk_liveness(source, liveness.blocks[liveness.index(source.id)], identity, target.is_phi,
                      [&](std::size_t index, const LiveSet& before, const LiveSet&) {
                          before.each([&](std::size_t id) {
                              if (id < value_count && tracked[id] != untracked)
                                  live[index][tracked[id]] = true;
                          });
                      });
        const auto held = held_states(source);
        held_[block] = held;
        auto occupants = incoming[block];
        if (saves) contents = saves->entry(source.id);
        std::vector<bool> kept(tracked_count);
        for (std::uint32_t id = 0; id < value_count; ++id) {
            if (tracked[id] != untracked && reg_cell[id])
                kept[tracked[id]] = occupants[*reg_cell[id]] == static_cast<int>(id);
        }
        auto& states = states_[block];
        states.resize(count);
        for (std::size_t index = 0; index < count; ++index) {
            const auto& instruction = source.instructions[index];
            const auto& values = held[index] != 0 && held[index] <= function.debug_states.size()
                ? function.debug_states[held[index] - 1]
                : unknown;
            std::vector<unsigned> writes;
            for (const auto* registers : {&instruction.defs, &instruction.clobbers}) {
                for (const auto& value : *registers) {
                    if (const auto reg = target.reg(value)) writes.push_back(*reg);
                }
            }
            // A live value occupies its assigned register. The value stays
            // available after its last use until an instruction writes that
            // storage, including call clobbers.
            for (std::size_t id = 0; id < tracked_count; ++id)
                kept[id] = kept[id] || live[index][id];
            states[index] = locate(values, kept, occupants, {});
            auto after = occupants;
            write(after, instruction);
            // Only keep a previously established home during the expansion
            // if the instruction leaves that same value there.
            for (const auto& [offset, cell] : frame_cells)
                if (after[cell] != occupants[cell]) occupants[cell] = empty;
            auto reduced = locate(values, kept, occupants, writes);
            if (reduced != states[index]) writing_[block].emplace(index, std::move(reduced));
            // A call that splits values holds them in their homes while it
            // runs.
            if (instruction.kind == machine::InstructionKind::Call && target.splits) {
                const auto split = target.splits(instruction);
                if (!split.empty()) {
                    auto during = locate(values, kept, occupants, writes);
                    for (const auto& value : values) {
                        if (!value.value || std::find(split.begin(), split.end(), *value.value) == split.end())
                            continue;
                        const auto saved = saves ? target.saved_slots[value.value->id] : std::nullopt;
                        if (saved && !saves->holds(contents, *saved)) continue;
                        const auto home = target.home(*value.value);
                        if (!home) continue;
                        const auto at = std::lower_bound(during.begin(), during.end(), value.variable,
                            [](const auto& entry, std::uint32_t variable) { return entry.first < variable; });
                        if (at != during.end() && at->first == value.variable) at->second = *home;
                        else during.insert(at, {value.variable, *home});
                    }
                    calls_[block].emplace(index, std::move(during));
                }
            }
            for (std::size_t id = 0; id < tracked_count; ++id) {
                if (!storage[id] || std::find(writes.begin(), writes.end(), *storage[id]) != writes.end())
                    kept[id] = false;
            }
            occupants = std::move(after);
            if (saves) saves->store(contents, instruction);
        }
    }
}

std::vector<DebugLocation> VariableLocations::written(const machine::Instruction& instruction) const {
    std::vector<DebugLocation> result;
    if (instruction.may_store && !target_.saved_slots.empty()) {
        for (const auto& operand : instruction.operands) {
            const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
            if (stack && function_.stack_slots[stack->slot.value].spill_for) {
                if (const auto location = target_.spill_location(stack->slot)) result.push_back(*location);
            }
        }
    }
    for (const auto* registers : {&instruction.defs, &instruction.clobbers}) {
        for (const auto& value : *registers) {
            if (const auto reg = target_.reg(value)) {
                result.push_back({DebugLocation::Kind::Register, *reg, 0, false});
            } else if (value.kind == machine::RegisterKind::Virtual && target_.home) {
                if (const auto home = target_.home(value)) result.push_back(*home);
            }
        }
    }
    return result;
}

const std::vector<machine::DebugValue>* VariableLocations::bindings(machine::BlockId block,
                                                                    std::size_t index) const {
    const auto found = blocks_.find(block.value);
    if (!active_ || found == blocks_.end() || index >= held_[found->second].size()) return nullptr;
    const auto held = held_[found->second][index];
    return held != 0 && held <= function_.debug_states.size() ? &function_.debug_states[held - 1]
                                                             : nullptr;
}

VariableLocations::State VariableLocations::leaving(
    machine::BlockId block, std::size_t index, const std::function<bool(unsigned)>& kept) const {
    State state;
    for (const auto& entry : writing(block, index)) {
        if (entry.second.kind == DebugLocation::Kind::Constant ||
            (entry.second.kind == DebugLocation::Kind::Register && kept(entry.second.reg)))
            state.push_back(entry);
    }
    return state;
}

VariableLocations::State VariableLocations::at_exit(const std::function<bool(unsigned)>& kept) const {
    if (!active_) return {};
    std::optional<State> result;
    for (const auto& block : function_.blocks) {
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            if (block.instructions[index].kind != machine::InstructionKind::Return) continue;
            auto state = leaving(block.id, index, kept);
            if (!result) {
                result = std::move(state);
                continue;
            }
            std::erase_if(*result, [&](const auto& entry) {
                return std::find(state.begin(), state.end(), entry) == state.end();
            });
        }
    }
    return result.value_or(State{});
}

void VariableLocations::resolve(machine::Function& function) const {
    if (!active_) return;
    std::vector<std::optional<machine::StackSlotId>> spills(function.virtual_registers.size());
    for (const auto& slot : function.stack_slots) {
        if (slot.spill_for && !slot.elided && slot.frame_offset) spills[slot.spill_for->value] = slot.id;
    }
    std::vector<std::vector<machine::DebugValue>> resolved;
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        auto& machine_block = function.blocks[block];
        auto& instructions = machine_block.instructions;
        for (const auto& phi : instructions) {
            if (!target_.is_phi(phi)) continue;
            for (const auto& result : phi.defs) {
                if (result.kind == machine::RegisterKind::Virtual && spills[result.id] &&
                    !function.virtual_register_assignments[result.id])
                    machine_block.debug_phi_homes.push_back(*spills[result.id]);
            }
        }
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto* bound = bindings(function.blocks[block].id, index);
            std::vector<machine::DebugValue> values;
            const auto& locations = states_[block][index];
            if (bound) for (const auto& binding : *bound) {
                machine::DebugValue value;
                value.variable = binding.variable;
                value.entry_register = binding.entry_register;
                value.spill = binding.spill;
                if (binding.value && binding.value->kind == machine::RegisterKind::Virtual)
                    value.spill = spills[binding.value->id];
                const auto at = std::ranges::lower_bound(locations, binding.variable, {}, &State::value_type::first);
                if (at != locations.end() && at->first == binding.variable) {
                    const auto& location = at->second;
                    if (location.kind == DebugLocation::Kind::Constant) {
                        value.constant = machine::ImmediateOperand{
                            static_cast<std::uint64_t>(location.offset), 0, machine::i64, location.is_signed};
                    } else if (location.kind == DebugLocation::Kind::Register) {
                        value.value = binding.value;
                    }
                }
                if (value.spill || value.constant || value.value || value.entry_register)
                    values.push_back(value);
            }
            const auto same = [&](const std::vector<machine::DebugValue>& other) {
                return other.size() == values.size() &&
                       std::equal(other.begin(), other.end(), values.begin(),
                                  [](const machine::DebugValue& a, const machine::DebugValue& b) {
                                      return a.variable == b.variable && a.value == b.value &&
                                             a.constant == b.constant && a.entry_register == b.entry_register &&
                                             a.spill == b.spill;
                                  });
            };
            if (resolved.empty() || !same(resolved.back())) resolved.push_back(std::move(values));
            instructions[index].debug_state = static_cast<std::uint32_t>(resolved.size());
        }
    }
    function.debug_states = std::move(resolved);
    function.debug_origins.clear();
}

void settle_resolved_locations(machine::Function& function) {
    if (function.debug_states.empty()) return;
    const auto physical = [&](const machine::Register& reg) -> std::optional<std::uint32_t> {
        if (reg.kind == machine::RegisterKind::Physical) return reg.id;
        if (reg.id < function.virtual_register_assignments.size() &&
            function.virtual_register_assignments[reg.id])
            return function.virtual_register_assignments[reg.id]->value;
        return std::nullopt;
    };
    const SpillContents spills(function);
    auto states = function.debug_states;
    for (auto& block : function.blocks) {
        auto& instructions = block.instructions;
        const auto count = instructions.size();
        const auto held = held_states(function, block);
        // Each register location that continues from the instruction before,
        // and whether an instruction has written its register since it began.
        struct Run {
            std::uint32_t variable;
            machine::Register value;
            std::uint32_t reg;
            bool written;
        };
        auto contents = spills.entry(block.id);
        std::vector<Run> runs;
        for (std::size_t index = 0; index < count; ++index) {
            if (held[index] == 0) {
                spills.store(contents, instructions[index]);
                continue;
            }
            const auto& values = function.debug_states[held[index] - 1];
            std::vector<machine::DebugValue> kept;
            std::vector<Run> next;
            for (auto value : values) {
                if (value.spill && function.stack_slots[value.spill->value].kind == machine::StackSlotKind::Spill &&
                    !spills.holds(contents, *value.spill)) value.spill.reset();
                const auto reg = value.value ? physical(*value.value) : std::nullopt;
                if (!reg) {
                    if (!value.value) kept.push_back(value);
                    continue;
                }
                const auto found = std::find_if(runs.begin(), runs.end(), [&](const Run& run) {
                    return run.variable == value.variable && run.value == *value.value;
                });
                const bool written = found != runs.end() && found->written;
                if (!written) kept.push_back(value);
                else if (value.entry_register || value.spill) {
                    auto entry = value;
                    entry.value.reset();
                    kept.push_back(std::move(entry));
                }
                next.push_back({value.variable, *value.value, *reg, written});
            }
            for (const auto* registers : {&instructions[index].defs, &instructions[index].clobbers}) {
                for (const auto& reg : *registers) {
                    const auto id = physical(reg);
                    if (!id) continue;
                    for (auto& run : next) {
                        if (run.reg == *id) run.written = true;
                    }
                }
            }
            spills.store(contents, instructions[index]);
            runs = std::move(next);
            if (kept.size() != values.size() ||
                !std::equal(kept.begin(), kept.end(), values.begin(), [](const auto& a, const auto& b) {
                    return a.value == b.value && a.spill == b.spill;
                })) {
                states.push_back(std::move(kept));
                instructions[index].debug_state = static_cast<std::uint32_t>(states.size());
            } else {
                instructions[index].debug_state = held[index];
            }
        }
    }
    function.debug_states = std::move(states);
}

const VariableLocations::State& VariableLocations::writing(machine::BlockId block,
                                                           std::size_t index) const {
    const auto found = blocks_.find(block.value);
    if (!active_ || found == blocks_.end()) return empty_;
    const auto reduced = writing_[found->second].find(index);
    return reduced != writing_[found->second].end() ? reduced->second : before(block, index);
}

const VariableLocations::State& VariableLocations::before(machine::BlockId block,
                                                          std::size_t index) const {
    const auto found = blocks_.find(block.value);
    if (!active_ || found == blocks_.end() || index >= states_[found->second].size())
        return empty_;
    return states_[found->second][index];
}

VariableLocations::State VariableLocations::during_call(machine::BlockId block,
                                                        std::size_t index) const {
    const auto found = blocks_.find(block.value);
    if (!active_ || found == blocks_.end()) return {};
    const auto call = calls_[found->second].find(index);
    return call != calls_[found->second].end() ? call->second : writing(block, index);
}

} // namespace cross::native
