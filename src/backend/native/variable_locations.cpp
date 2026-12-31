// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>

namespace cross::native {

DebugBindingSelection::DebugBindingSelection(const hir::Module& module, const TargetInfo& info,
                                             const CompilerOptions& options, const mir::ManagedFunction& source,
                                             machine::Function& target,
                                             std::optional<machine::Register> result_address)
    : source_(source), target_(target), result_address_(result_address),
      active_(!source.debug_bindings.empty()) {
    for (const auto& variable : source.debug_variables)
        active_ |= result_address && mir::built_in_result(source, variable);
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> blocks(source.values.size(), none);
    std::vector<std::uint32_t> positions(source.values.size());
    for (const auto& block : source.blocks) {
        std::uint32_t position = 0;
        for (const auto value : block.values) {
            if (value.value >= blocks.size()) continue;
            blocks[value.value] = block.id.value;
            positions[value.value] = ++position;
        }
    }
    for (const auto& binding : source.debug_bindings) {
        if (binding.variable.value >= source.debug_variables.size()) continue;
        // The nearest value before the binding that its block still holds.
        const auto anchor = std::find_if(
            binding.after.begin(), binding.after.end(), [&](mir::ValueId value) {
                return value.value < blocks.size() && blocks[value.value] == binding.block.value;
            });
        // Test availability after MIR optimization. An intermediate
        // forward reference still counts as an assignment when deciding
        // whether to keep a dead literal. At selection, a later definition
        // cannot supply an earlier value even if scheduled before it.
        const bool start = anchor == binding.after.end();
        const auto at = start ? 0U : positions[anchor->value];
        Held held{Held::Kind::None};
        if (binding.value) {
            const auto id = binding.value->value;
            const auto kind = source.values[id].kind;
            const auto& piece = source.debug_variables[binding.variable.value].fragment;
            const bool incoming = binding.block == source.entry && piece &&
                source.debug_variables[piece->variable.value].parameter.has_value();
            if (blocks[id] != binding.block.value || positions[id] <= at ||
                kind == mir::ValueKind::Phi || kind == mir::ValueKind::Parameter || incoming)
                held = {Held::Kind::Value, *binding.value};
        } else if (binding.constant) {
            held = {Held::Kind::Constant, {}, *binding.constant};
        }
        auto& list = start ? starts_[binding.block.value] : after_[anchor->value];
        list.push_back({binding.variable.value, held});
    }
    follow_memory(module, info, options);
    active_ |= !memory_.empty();
    if (!active_) return;

    // What each variable holds on entry to each block: what every
    // predecessor leaves it holding.
    const auto count = source.debug_variables.size();
    const auto run = [&](const mir::ManagedBlock& block, State state) {
        if (const auto found = starts_.find(block.id.value); found != starts_.end())
            apply(found->second, state);
        for (const auto value : block.values) advance(value, state);
        return state;
    };
    const auto solve = [&](bool conservative) {
        entries_.assign(source.blocks.size(), State(count));
        std::vector<State> exits(source.blocks.size(), State(count));
        for (auto& held : entries_[source.entry.value]) held.kind = Held::Kind::None;
        for (const auto variable : arriving_) entries_[source.entry.value][variable].kind = Held::Kind::Local;
        std::optional<std::vector<State>> checkpoint;
        for (std::size_t span = 1, remaining = 1;;) {
            bool changed = false;
            for (const auto& block : source.blocks) {
                State state(count);
                if (block.id == source.entry) {
                    state = entries_[block.id.value];
                } else {
                    std::vector<bool> differ(count), partial(count);
                    for (const auto predecessor : block.predecessors) {
                        if (predecessor.value >= exits.size()) continue;
                        const auto& out = exits[predecessor.value];
                        for (std::size_t variable = 0; variable < count; ++variable) {
                            const auto& incoming = out[variable];
                            auto& merged = state[variable];
                            if (incoming.kind == Held::Kind::Unknown) {
                                partial[variable] = true;
                                continue;
                            }
                            if (merged.kind == Held::Kind::Unknown) {
                                merged = incoming;
                            } else if (merged != incoming) {
                                merged = Held{Held::Kind::None};
                                differ[variable] = true;
                            }
                        }
                    }
                    // Prefer a matching phi while backedges are unknown, so a
                    // loop can establish its own incoming value in one step.
                    for (std::size_t variable = 0; variable < count; ++variable) {
                        if (!differ[variable] && !(conservative && partial[variable] &&
                            state[variable].kind == Held::Kind::Value)) continue;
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
                // A tentative fact can lose its proof as a backedge becomes
                // known. Discard conflicting facts permanently at this join,
                // otherwise mutually dependent phis can cycle between values.
                if (conservative) {
                    const auto& previous = entries_[block.id.value];
                    for (std::size_t variable = 0; variable < count; ++variable) {
                        if (previous[variable].kind != Held::Kind::Unknown &&
                            previous[variable] != state[variable])
                            state[variable] = Held{Held::Kind::None};
                    }
                }
                auto out = run(block, state);
                if (state != entries_[block.id.value] || out != exits[block.id.value]) {
                    entries_[block.id.value] = std::move(state);
                    exits[block.id.value] = std::move(out);
                    changed = true;
                }
            }
            if (!changed) return true;
            if (conservative) continue;
            // Exits are a function of the entries after each sweep. Compare
            // increasingly spaced snapshots to detect a repeated state without
            // retaining a history of every iteration.
            if (checkpoint && entries_ == *checkpoint) return false;
            if (--remaining == 0) {
                checkpoint = entries_;
                span *= 2;
                remaining = span;
            }
        }
    };
    if (!solve(false)) solve(true);
}

void DebugBindingSelection::apply(const std::vector<Assignment>& bindings, State& state) {
    for (const auto& binding : bindings) state[binding.variable] = binding.value;
}

void DebugBindingSelection::begin_block(const mir::ManagedBlock& block, machine::Block& target) {
    if (!active_) return;
    block_ = block.id;
    target.origins = {block.id};
    target_.debug_starts.push_back(order_ + 1);
    current_ = entries_[block.id.value];
    if (const auto found = starts_.find(block.id.value); found != starts_.end())
        apply(found->second, current_);
}

// A slot is where its variable is, unless another can be in its frame range
// or the variable has assignments that no store makes any more.
void DebugBindingSelection::follow_memory(const hir::Module& module, const TargetInfo& info,
                                          const CompilerOptions& options) {
    const auto traced = mir::traced_variables(source_, module, options);
    std::unordered_map<std::uint32_t, std::uint32_t> variables;
    std::vector<std::pair<std::uint32_t, mir::MemoryAccess>> cells;
    std::optional<mir::AccessAnalysis> analysis;
    for (std::uint32_t id = 0; id < source_.debug_variables.size(); ++id) {
        const auto& variable = source_.debug_variables[id];
        if (!variable.slot || variable.slot->value >= target_.stack_slots.size() ||
            (!traced[id] && !target_.stack_slots[variable.slot->value].frame_color)) continue;
        variables.emplace(variable.slot->value, id);
        if (!traced[id]) continue;
        if (!analysis) analysis.emplace(source_, module, info);
        auto& cell = cells.emplace_back(id, mir::MemoryAccess{}).second;
        cell.address.base = mir::MemoryAddress::Base::Slot;
        cell.address.id = variable.slot->value;
        cell.address.addressed = analysis->addressed(*variable.slot);
        cell.address.escaped = analysis->escaped(*variable.slot);
        cell.size = hir::natural_size(module, variable.type, info).value_or(0);
    }
    if (variables.empty()) return;
    using Event = MemoryEvent::Kind;
    using Kind = mir::ValueKind;
    std::vector<bool> begins(source_.debug_variables.size());
    // The bytes of each variable that stores of a block wrote since a binding.
    std::unordered_map<std::uint32_t, std::uint64_t> written;
    const auto follow = [&](mir::ValueId id) {
        const auto& value = source_.values[id.value];
        if (value.kind == Kind::LifetimeStart || value.kind == Kind::LifetimeEnd) {
            const auto at = value.slot ? variables.find(value.slot->value) : variables.end();
            if (at == variables.end()) return;
            const bool start = value.kind == Kind::LifetimeStart;
            // A cell that shares its memory with no other keeps its value.
            if (!start && !target_.stack_slots[value.slot->value].frame_color) return;
            begins[at->second] = begins[at->second] || start;
            written.erase(at->second);
            memory_[id.value].push_back({at->second, start ? Event::Begins : Event::Ends});
            return;
        }
        if (!value.effect_output || value.kind == Kind::Load || value.kind == Kind::GlobalLoad ||
            value.kind == Kind::PointerLoad || value.kind == Kind::IndexedLoad) return;
        const bool store = value.kind == Kind::Store || value.kind == Kind::GlobalStore || value.kind == Kind::PointerStore;
        const auto access = store && !cells.empty() ? analysis->access(value) : std::nullopt;
        for (const auto& [variable, cell] : cells) {
            // A target can store a value in parts.
            if (access && access->address.base == cell.address.base && access->address.id == cell.address.id &&
                !access->address.index && access->address.offset >= 0 && access->size <= cell.size &&
                static_cast<std::uint64_t>(access->address.offset) <= cell.size - access->size && cell.size < 64) {
                auto& bytes = written[variable];
                bytes |= ((std::uint64_t{1} << access->size) - 1) << access->address.offset;
                const bool whole = bytes == (std::uint64_t{1} << cell.size) - 1;
                if (whole) bytes = 0;
                memory_[id.value].push_back({variable, whole ? Event::Written : Event::Touched});
            } else if (access ? analysis->may_touch(*source_.debug_variables[variable].slot, *access)
                            : value.kind != Kind::Call || analysis->call_may_write(value, cell))
                memory_[id.value].push_back({variable, Event::Touched});
        }
    };
    for (const auto& block : source_.blocks) {
        written.clear();
        for (const auto id : block.values) {
            follow(id);
            if (const auto bound = after_.find(id.value); bound != after_.end())
                for (const auto& binding : bound->second) written.erase(binding.variable);
        }
    }
    for (const auto& [variable, cell] : cells) if (!begins[variable]) arriving_.push_back(variable);
}

void DebugBindingSelection::advance(mir::ValueId id, State& state) const {
    if (const auto found = memory_.find(id.value); found != memory_.end()) {
        for (const auto [variable, kind] : found->second) {
            auto& held = state[variable];
            // Something else that may write a stale cell leaves it unknown.
            if (kind == MemoryEvent::Kind::Touched && held.kind == Held::Kind::Local) continue;
            held = Held{kind == MemoryEvent::Kind::Begins || kind == MemoryEvent::Kind::Written ? Held::Kind::Local
                                                                                                : Held::Kind::None};
        }
    }
    if (const auto found = after_.find(id.value); found != after_.end())
        apply(found->second, state);
}

void DebugBindingSelection::after_value(mir::ValueId value) {
    if (active_) advance(value, current_);
}

void DebugBindingSelection::mark(std::vector<machine::Instruction>& instructions,
                                 std::size_t first, std::optional<mir::ValueId> value) {
    if (!active_ || first >= instructions.size()) return;
    // A preheader calculation can run before the first loop test,
    // a sunk initializer after the last. Neither stops at the original
    // statement with the variable values at that point.
    const auto& end = source_.blocks[block_.value].terminator;
    bool moved = value ? source_.values[value->value].location.moved : end.location.moved;
    // A constant can move behind the assignment that first named it. A stop
    // on the line of that assignment would then show it done.
    if (value && source_.values[value->value].kind == mir::ValueKind::ConstantInteger) {
        const Held constant{Held::Kind::Value, *value};
        const auto& entry = entries_[block_.value];
        for (std::size_t variable = 0; variable < current_.size(); ++variable)
            moved |= current_[variable] == constant && entry[variable] != constant;
    }
    if (moved)
        for (auto index = first; index < instructions.size(); ++index) instructions[index].location.moved = true;
    if (states_.empty() || states_.back() != current_ || origins_.back() != block_) {
        states_.push_back(current_);
        origins_.push_back(block_);
    }
    for (auto index = first; index < instructions.size(); ++index) {
        auto& instruction = instructions[index];
        if (instruction.debug_state != 0) continue;
        instruction.debug_state = static_cast<std::uint32_t>(states_.size());
        instruction.debug_order = ++order_;
    }
}

void DebugBindingSelection::finish(
    const hir::Module& module, const TargetInfo& target,
    const std::function<std::optional<machine::Register>(mir::ValueId)>& reg,
    const std::function<std::optional<machine::Register>(unsigned, std::uint64_t)>& entry,
    const Parts& parts) {
    if (!active_) return;
    // What holds each bound MIR value in the machine code.
    std::unordered_map<std::uint64_t, std::optional<machine::DebugValue>> holders;
    const auto literal = [&](hir::TypeId type_id, std::uint64_t bits)
        -> std::optional<machine::ImmediateOperand> {
        const auto& type = module.type(type_id);
        const auto bytes = hir::natural_size(module, type_id, target);
        if (!bytes || *bytes > 8 ||
            (type.kind != hir::Type::Kind::Builtin && type.kind != hir::Type::Kind::Pointer))
            return {};
        const bool is_signed = type.kind == hir::Type::Kind::Builtin &&
            (type.builtin == BuiltinType::I8 || type.builtin == BuiltinType::I16 ||
             type.builtin == BuiltinType::I32 || type.builtin == BuiltinType::I64 ||
             type.builtin == BuiltinType::Iptr);
        return machine::ImmediateOperand{bits, 0,
            machine::IntegerMode{static_cast<std::uint16_t>(*bytes * 8)}, is_signed};
    };
    const auto holder = [&](std::uint32_t variable, mir::ValueId id) -> std::optional<machine::DebugValue> {
        if (id.value >= source_.values.size()) return std::nullopt;
        const auto& value = source_.values[id.value];
        const auto bytes = hir::natural_size(module, value.type, target);
        // A value narrowed or widened since it was bound is not the
        // variable's.
        const auto& declared = source_.debug_variables[variable];
        if (!bytes || (bytes != hir::natural_size(module, declared.type, target) &&
                       !mir::read_through_pointer(source_, declared, module)))
            return std::nullopt;
        machine::DebugValue result;
        result.variable = variable;
        if (value.kind == mir::ValueKind::ConstantInteger) {
            result.constant = literal(value.type, value.integer);
            if (result.constant) return result;
        }
        const auto found = reg(id);
        if (!found) return std::nullopt;
        result.value = *found;
        return result;
    };
    const auto& entity = module.function(source_.source);
    const auto& parameters = entity.parameters;
    const bool pointer_transport = !hir::manual_interface(entity);
    std::vector<std::optional<machine::Register>> entry_registers(parameters.size());
    for (unsigned index = 0; index < parameters.size(); ++index) {
        const auto& parameter = parameters[index];
        if (parameter.mode == ParameterMode::In) {
            if (const auto bytes = hir::natural_size(module, parameter.type, target))
                entry_registers[index] = entry(index, *bytes);
        } else if (pointer_transport) {
            entry_registers[index] = entry(index, (module.address_bits + 7U) / 8U);
        }
    }
    std::unordered_map<std::uint32_t, std::uint32_t> fragments;
    for (const auto& state : states_) {
        std::vector<machine::DebugValue> values, pieces;
        for (std::uint32_t variable = 0; variable < state.size(); ++variable) {
            const auto& declared = source_.debug_variables[variable];
            if (declared.output_channel && returns_parameter_cell(entity, *declared.parameter)) continue;
            if (result_address_ && mir::built_in_result(source_, declared)) {
                machine::DebugValue address;
                address.variable = variable;
                address.value = result_address_;
                values.push_back(address);
                continue;
            }
            if (state[variable].kind == Held::Kind::Local) {
                machine::DebugValue local;
                local.variable = variable;
                local.spill = machine::StackSlotId{source_.debug_variables[variable].slot->value};
                values.push_back(local);
                continue;
            }
            if (state[variable].kind == Held::Kind::Constant) {
                if (const auto bits = literal(declared.type, state[variable].constant)) {
                    machine::DebugValue value;
                    value.variable = variable;
                    value.constant = bits;
                    values.push_back(value);
                }
            }
            if (state[variable].kind != Held::Kind::Value) continue;
            // A selector may itself keep a value in several registers,
            // including a partial last register. Use the same byte ranges as MIR.
            if (parts && source_.values[state[variable].value.value].type == declared.type) {
                if (const auto regs = parts(state[variable].value); !regs.empty()) {
                    if (regs.size() == 1) {
                        machine::DebugValue binding;
                        binding.variable = variable;
                        binding.value = regs.front();
                        values.push_back(binding);
                        continue;
                    }
                    const auto first = static_cast<std::uint32_t>(
                        source_.debug_variables.size() + target_.debug_fragments.size());
                    const auto [it, inserted] = fragments.emplace(variable, first);
                    const auto bytes = type_bits(module, declared.type) / 8;
                    const auto parent = declared.fragment.value_or(mir::DebugFragment{{variable}, 0, bytes});
                    unsigned offset = 0;
                    for (unsigned i = 0; i < regs.size() && offset < bytes; ++i) {
                        const auto size = std::min(bytes - offset, regs[i].mode.bits / 8U);
                        if (inserted)
                            target_.debug_fragments.push_back({parent.variable, parent.offset + offset, size});
                        machine::DebugValue piece;
                        piece.variable = it->second + i;
                        piece.value = regs[i];
                        pieces.push_back(piece);
                        offset += size;
                    }
                    continue;
                }
            }
            // A narrow load can be shared by the old wide variable and
            // its truncation. Only the latter still has a matching size.
            const auto key = (std::uint64_t{declared.type.value} << 32) | state[variable].value.value;
            auto found = holders.find(key);
            if (found == holders.end())
                found = holders.emplace(key, holder(variable, state[variable].value)).first;
            const auto& source = source_.values[state[variable].value.value];
            auto value = found->second.value_or(machine::DebugValue{});
            value.variable = variable;
            if (source.kind == mir::ValueKind::Parameter && source.parameter_index < parameters.size() &&
                source.type == declared.type && !source.parameter_address && !source.parameter_memory &&
                !source.parameter_byte_offset && !source.parameter_fields && !source.parameter_unused)
                value.entry_register = entry_registers[source.parameter_index];
            if (found->second || value.entry_register) values.push_back(value);
        }
        if (!pieces.empty()) {
            std::ranges::sort(pieces, {}, &machine::DebugValue::variable);
            values.insert(values.end(), pieces.begin(), pieces.end());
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

void discard_debug_values(machine::Function& function, const std::vector<bool>& changed) {
    for (auto& state : function.debug_states)
        for (auto& binding : state)
            if (binding.value && binding.value->kind == machine::RegisterKind::Virtual &&
                binding.value->id < changed.size() && changed[binding.value->id])
                binding.value.reset();
}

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

void hold_states(machine::Function& function) {
    if (function.debug_states.empty()) return;
    std::uint32_t unknown = 0;
    for (auto& block : function.blocks) {
        const auto place = [order = 0U](machine::Instruction& instruction) mutable {
            if (instruction.debug_order) order = instruction.debug_order;
            else instruction.debug_order = order;
        };
        std::for_each(block.instructions.rbegin(), block.instructions.rend(), place);
        std::ranges::for_each(block.instructions, place);
        const auto held = held_states(function, block);
        for (std::size_t index = 0; index < held.size(); ++index) {
            auto& state = block.instructions[index].debug_state;
            if (state) continue;
            state = held[index];
            if (state) continue;
            if (!unknown) {
                function.debug_states.emplace_back();
                if (!function.debug_origins.empty()) function.debug_origins.emplace_back();
                unknown = static_cast<std::uint32_t>(function.debug_states.size());
            }
            state = unknown;
        }
    }
}

namespace {

// The physical registers that a register's value takes; none for a value
// without one.
struct Storage {
    std::uint32_t first{}, count{};
    bool contains(std::uint32_t unit) const { return unit - first < count; }
};

Storage storage(const machine::Function& function, machine::Register reg) {
    if (reg.kind == machine::RegisterKind::Virtual) {
        const auto assigned = machine::storage_register(function, reg.id);
        if (!assigned) return {};
        reg.id = assigned->value;
    }
    const unsigned part = function.register_part_bits;
    return {reg.id, part && reg.mode.bits > part ? reg.mode.bits / part : 1U};
}

// Visits the target's number of each register that a value takes. The
// narrow parts of a register can share one number.
template<class Visitor>
void each_number(const machine::Function& function, const VariableLocations::Target& target,
                 machine::Register reg, Visitor visit) {
    auto last = target.reg(reg);
    if (!last) return;
    visit(*last);
    const auto units = storage(function, reg);
    for (std::uint32_t n = 1; n < units.count; ++n) {
        const auto next = target.reg(machine::Register::physical_register(
            {units.first + n}, machine::IntegerMode{function.register_part_bits}));
        if (next && next != last) visit(*next);
        last = next;
    }
}

// The copy that takes a call's result from its register can be gone. Such
// a value begins at the write of the register that it has. Without that,
// a loop would keep it alive from its last read around to the next call.
std::optional<machine::Function> delivered_values(const machine::Function& function,
                                                  const VariableLocations::Target& target) {
    std::vector<bool> defined(function.virtual_registers.size()), read(defined.size());
    machine::for_each_instruction(function, [&](const machine::Instruction& instruction) {
        for (const auto def : instruction.defs) if (def.kind == machine::RegisterKind::Virtual) defined[def.id] = true;
        for (const auto use : instruction.uses) if (use.kind == machine::RegisterKind::Virtual) read[use.id] = true;
    });
    std::unordered_map<unsigned, std::vector<machine::Register>> delivered;
    for (std::uint32_t id = 0; id < defined.size(); ++id) {
        const auto value = machine::Register::virtual_register({id}, function.virtual_registers[id]);
        if (read[id] && !defined[id])
            each_number(function, target, value, [&](unsigned number) { delivered[number].push_back(value); });
    }
    if (delivered.empty()) return std::nullopt;
    machine::Function flow;
    flow.entry = function.entry;
    flow.virtual_registers = function.virtual_registers;
    for (const auto& source : function.blocks) {
        machine::Block block;
        block.id = source.id;
        block.predecessors = source.predecessors;
        block.successors = source.successors;
        block.debug_phi_copies = source.debug_phi_copies;
        for (const auto& instruction : source.instructions) {
            machine::Instruction step;
            step.opcode = instruction.opcode;
            step.defs = instruction.defs;
            step.uses = instruction.uses;
            if (target.is_phi(instruction)) step.operands = instruction.operands;
            for (const auto* written : {&instruction.defs, &instruction.clobbers}) for (const auto reg : *written)
                each_number(function, target, reg, [&](unsigned number) {
                    if (const auto found = delivered.find(number); found != delivered.end())
                        step.defs.insert(step.defs.end(), found->second.begin(), found->second.end());
                });
            block.instructions.push_back(std::move(step));
        }
        flow.blocks.push_back(std::move(block));
    }
    return flow;
}

using Contents = std::vector<int>;
constexpr int empty_cell = -1, unseen_cell = -2;

// Each block's last write to a cell replaces the incoming definition.
// Unvisited backedges impose no constraint until reached.
template<class Transfer>
std::unordered_map<std::uint32_t, Contents> reaching_contents(
    const machine::Function& function, const Contents& initial, Transfer transfer) {
    const auto cells = initial.size();
    const Contents unknown(cells, unseen_cell);
    std::unordered_map<std::uint32_t, Contents> entries, exits, writes;
    for (const auto& block : function.blocks) {
        entries.emplace(block.id.value, unknown);
        exits.emplace(block.id.value, unknown);
        auto& out = writes.emplace(block.id.value, unknown).first->second;
        transfer(block, out);
    }
    bool changed;
    do {
        changed = false;
        for (const auto& block : function.blocks) {
            auto& entry = entries.at(block.id.value);
            if (block.id == function.entry || block.predecessors.empty()) entry = initial;
            for (const auto pred : block.predecessors) {
                const auto& from = exits.at(pred.value);
                for (std::size_t c = 0; c < cells; ++c) {
                    if (entry[c] == unseen_cell) entry[c] = from[c];
                    else if (from[c] != unseen_cell && from[c] != entry[c]) entry[c] = empty_cell;
                }
            }
            const auto& last = writes.at(block.id.value);
            auto& out = exits.at(block.id.value);
            for (std::size_t c = 0; c < cells; ++c) {
                const auto result = last[c] == unseen_cell ? entry[c] : last[c];
                if (out[c] != result) {
                    out[c] = result;
                    changed = true;
                }
            }
        }
    } while (changed);
    return entries;
}

// Whose home holds each value: a reload is another name for the value.
std::vector<std::uint32_t> home_owners(const machine::Function& function) {
    std::vector<std::uint32_t> result(function.virtual_registers.size());
    std::iota(result.begin(), result.end(), 0);
    for (const auto& block : function.blocks) for (const auto& inst : block.instructions)
        if (inst.kind == machine::InstructionKind::Copy && inst.may_load && inst.spill_value && inst.defs.size() == 1 &&
            inst.defs[0].kind == machine::RegisterKind::Virtual &&
            inst.defs[0].mode == function.virtual_registers[inst.spill_value->value])
            result[inst.defs[0].id] = inst.spill_value->value;
    return result;
}

// Physical locations indexed by their actual register or frame displacement.
// An untracked value that overwrites a cell also ends its previous location.
class ValueContents {
public:
    ValueContents(const machine::Function& function, const VariableLocations::Target& target)
        : function_(function), target_(target), registers_(function.virtual_registers.size()),
          homes_(registers_.size()), owners_(home_owners(function)) {
        const auto value = [&](std::uint32_t id) {
            return machine::Register::virtual_register({id}, function.virtual_registers[id]);
        };
        // Consecutive registers have consecutive cells.
        for (std::uint32_t id = 0; id < registers_.size(); ++id)
            each_number(function, target, value(id), [&](unsigned number) { units_.emplace(number, 0); });
        std::size_t cell = 0;
        for (auto& unit : units_) unit.second = cell++;
        for (std::uint32_t id = 0; id < registers_.size(); ++id)
            each_number(function, target, value(id), [&](unsigned number) {
                if (!registers_[id].count++) registers_[id].first = units_.at(number);
            });
        std::unordered_map<std::int32_t, std::size_t> offsets;
        for (const auto& slot : function.stack_slots) {
            if (!slot.spill_for || !slot.frame_offset || slot.elided) continue;
            homes_[slot.spill_for->value] = offsets.try_emplace(
                *slot.frame_offset, units_.size() + offsets.size()).first->second;
        }
        for (const auto& slot : function.stack_slots) {
            if (slot.kind != machine::StackSlotKind::Spill || slot.spill_for ||
                !slot.frame_offset || slot.elided) continue;
            if (const auto at = offsets.find(*slot.frame_offset); at != offsets.end())
                scratch_.emplace(slot.id.value, at->second);
        }
        for (std::uint32_t id = 0; id < homes_.size(); ++id) homes_[id] = homes_[owners_[id]];
        Contents initial(units_.size() + offsets.size(), empty_cell);
        for (const auto& slot : function.stack_slots)
            if (slot.arrives && slot.spill_for && homes_[slot.spill_for->value])
                initial[*homes_[slot.spill_for->value]] = static_cast<int>(slot.spill_for->value);
        entries_ = reaching_contents(function, initial,
            [&](const machine::Block& block, Contents& state) {
                for (const auto& inst : block.instructions) advance(state, inst);
            });
    }
    const Contents& entry(machine::BlockId block) const { return entries_.at(block.value); }
    bool in_register(const Contents& state, std::uint32_t id) const {
        const auto cells = std::span(state).subspan(registers_[id].first, registers_[id].count);
        return !cells.empty() && std::ranges::count(cells, static_cast<int>(id)) == std::ssize(cells);
    }
    // A coalesced PHI input can keep a name live on the outgoing
    // edge after a different value has occupied its register. Do not
    // propagate that demand backwards through an intervening write.
    void observe_writes(std::vector<std::size_t>& writes, const machine::Instruction& instruction,
                        std::size_t index) const {
        for (const auto* list : {&instruction.defs, &instruction.clobbers})
            for (const auto def : *list)
                each_number(function_, target_, def, [&](unsigned number) {
                    const auto at = units_.find(number);
                    if (at != units_.end()) writes[at->second] = index;
                });
    }
    bool reaches(std::span<const std::size_t> writes, std::size_t id, std::size_t use) const {
        const auto cells = registers_[id];
        for (auto next : writes.subspan(cells.first, cells.count))
            if (next < use) return false;
        return true;
    }
    std::size_t register_count() const { return units_.size(); }
    bool in_home(const Contents& state, std::uint32_t id) const {
        return homes_[id] && state[*homes_[id]] == static_cast<int>(owners_[id]);
    }
    std::uint32_t home_owner(std::uint32_t id) const { return owners_[id]; }
    bool incoming_or_defined(const Contents& writers, std::uint32_t id) const {
        const auto cells = registers_[id];
        const auto written = std::span(writers).subspan(cells.first, cells.count);
        return std::ranges::all_of(written, [](int cell) { return cell == unseen_cell; }) ||
               in_register(writers, id);
    }
    void advance(Contents& state, const machine::Instruction& inst, Contents* writers = nullptr) const {
        // A read witnesses the occupant. Phi operands are edge uses.
        if (!target_.is_phi(inst)) for (const auto use : inst.uses) {
            if (use.kind == machine::RegisterKind::Virtual) occupy(state, use.id);
        }
        // Copying a result to its own ABI register preserves its bits.
        // In particular, a return may be the very next instruction.
        if (inst.kind == machine::InstructionKind::Copy && inst.defs.size() == 1 &&
            inst.uses.size() == 1 && inst.clobbers.empty() && !inst.debug_definition &&
            inst.defs.front().kind == machine::RegisterKind::Physical &&
            inst.uses.front().kind == machine::RegisterKind::Virtual &&
            inst.uses.front().mode == inst.defs.front().mode &&
            target_.reg(inst.defs.front()) == target_.reg(inst.uses.front())) return;
        for (const auto* list : {&inst.defs, &inst.clobbers}) for (const auto def : *list) {
            each_number(function_, target_, def, [&](unsigned number) {
                const auto at = units_.find(number);
                if (at == units_.end()) return;
                state[at->second] = empty_cell;
                if (writers) (*writers)[at->second] =
                    list == &inst.defs && def.kind == machine::RegisterKind::Virtual
                        ? static_cast<int>(def.id) : empty_cell;
            });
        }
        // Incoming copies establish the PHI on every edge. A branch
        // may have no further reads of the current accumulator, but
        // the register still holds it until that arm overwrites it.
        if (target_.resolved || target_.is_phi(inst)) for (const auto def : inst.defs) {
            if (def.kind == machine::RegisterKind::Virtual) occupy(state, def.id);
        }
        if (inst.debug_definition) occupy(state, inst.debug_definition->value);
        if (target_.homes_at_definition) for (const auto def : inst.defs) {
            if (def.kind == machine::RegisterKind::Virtual && homes_[def.id] &&
                (def.id >= function_.virtual_register_assignments.size() || !function_.virtual_register_assignments[def.id]))
                state[*homes_[def.id]] = static_cast<int>(def.id);
        }
        if (inst.kind == machine::InstructionKind::Call && target_.splits) {
            for (const auto split : target_.splits(inst))
                if (homes_[split.id]) state[*homes_[split.id]] = static_cast<int>(owners_[split.id]);
        }
        if (inst.may_store) for (const auto& operand : inst.operands) {
            const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
            if (!stack) continue;
            const auto& slot = function_.stack_slots[stack->slot.value];
            if (slot.spill_for && homes_[slot.spill_for->value]) {
                const auto id = slot.spill_for->value;
                // A partial store kills another occupant, but cannot
                // establish the whole new value.
                auto& cell = state[*homes_[id]];
                if (!stack->offset && stack->mode.bits >= function_.virtual_registers[id].bits)
                    cell = static_cast<int>(id);
                else cell = empty_cell;
            } else if (const auto cell = scratch_.find(slot.id.value); cell != scratch_.end()) {
                // A cycle break or a temporary eviction has no value of
                // its own to track, but can reuse a dead spill's bytes.
                state[cell->second] = empty_cell;
            }
        }
    }
private:
    struct Cells {
        std::size_t first{}, count{};
    };
    void occupy(Contents& state, std::uint32_t id) const {
        std::ranges::fill(std::span(state).subspan(registers_[id].first, registers_[id].count), static_cast<int>(id));
    }
    const machine::Function& function_;
    const VariableLocations::Target& target_;
    std::map<unsigned, std::size_t> units_;
    std::vector<Cells> registers_;
    std::vector<std::optional<std::size_t>> homes_;
    std::unordered_map<std::uint32_t, std::size_t> scratch_;
    std::vector<std::uint32_t> owners_;
    std::unordered_map<std::uint32_t, Contents> entries_;
};

class SpillContents {
public:
    using State = std::vector<int>;

    explicit SpillContents(const machine::Function& function) : cells_(function.stack_slots.size(), -1) {
        std::unordered_map<std::int32_t, int> offsets;
        for (const auto& slot : function.stack_slots) {
            if ((slot.kind == machine::StackSlotKind::Spill || (slot.kind == machine::StackSlotKind::IncomingArgument && slot.spill_for)) &&
                !slot.elided && slot.frame_offset)
                cells_[slot.id.value] = offsets.try_emplace(*slot.frame_offset, offsets.size()).first->second;
        }
        Contents initial(offsets.size(), empty_cell);
        for (const auto& slot : function.stack_slots) if (slot.arrives && slot.spill_for) set(initial, slot.id);
        entries_ = reaching_contents(function, initial,
            [&](const machine::Block& block, Contents& state) {
                for (const auto slot : block.debug_phi_homes) set(state, slot);
                for (const auto& instruction : block.instructions) store(state, instruction);
            });
    }

    State entry(const machine::Block& block) const {
        auto state = entries_.at(block.id.value);
        for (const auto slot : block.debug_phi_homes) set(state, slot);
        return state;
    }
    bool holds(const State& state, machine::StackSlotId slot) const {
        const int cell = cells_[slot.value];
        return cell >= 0 && state[static_cast<std::size_t>(cell)] == static_cast<int>(slot.value);
    }
    void store(State& state, const machine::Instruction& instruction) const {
        if (!instruction.may_store || state.empty()) return;
        for (const auto& operand : instruction.operands) {
            if (const auto* stack = std::get_if<machine::StackSlotOperand>(&operand)) set(state, stack->slot);
        }
        if (instruction.debug_paired_store) set(state, *instruction.debug_paired_store);
    }

private:
    void set(State& state, machine::StackSlotId slot) const {
        const auto cell = cells_[slot.value];
        if (cell >= 0) state[static_cast<std::size_t>(cell)] = static_cast<int>(slot.value);
    }
    std::vector<int> cells_;
    std::unordered_map<std::uint32_t, State> entries_;
};

// The writes to memory that an instruction and they moved past each other,
// by the index of the instruction in its block. Only those that came from
// the same selected block count.
std::unordered_map<std::size_t, std::vector<const machine::Instruction*>> passed_writes(
    const machine::Function& function, const machine::Block& block) {
    const auto& code = block.instructions;
    const auto writes = [](const machine::Instruction& instruction) {
        return instruction.debug_order && !instruction.spill_value &&
            (instruction.may_store || instruction.kind == machine::InstructionKind::Call);
    };
    // The first of them in the original order that runs from each index on.
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> rest(code.size() + 1, none);
    std::vector<std::size_t> places;
    for (auto at = code.size(); at-- > 0;) {
        rest[at] = rest[at + 1];
        if (!writes(code[at])) continue;
        rest[at] = std::min(rest[at], code[at].debug_order);
        places.push_back(at);
    }
    std::unordered_map<std::size_t, std::vector<const machine::Instruction*>> result;
    const auto& starts = function.debug_starts;
    std::uint32_t last = 0;
    for (std::size_t at = 0; at < code.size(); ++at) {
        const auto order = code[at].debug_order;
        if (order && (last > order || rest[at + 1] < order)) {
            const auto end = std::ranges::upper_bound(starts, order);
            for (const auto place : places) {
                const auto other = code[place].debug_order;
                if (other != order && (place < at) != (other < order) && other >= *std::prev(end) &&
                    (end == starts.end() || other < *end)) result[at].push_back(&code[place]);
            }
        }
        if (writes(code[at])) last = std::max(last, order);
    }
    return result;
}

// Whether an instruction can write to a local slot.
bool may_write(const machine::Function& function, const machine::Instruction& instruction,
               machine::StackSlotId slot) {
    using Base = mir::MemoryAddress::Base;
    if (instruction.kind == machine::InstructionKind::Call) return true;
    bool named = false;
    for (const auto& operand : instruction.operands)
        if (const auto* stack = std::get_if<machine::StackSlotOperand>(&operand)) {
            if (stack->slot == slot) return true;
            named = true;
        }
    if (named && !instruction.may_load) return false;
    if (!instruction.memory || instruction.memory->address.base == Base::Value) return true;
    // An access names one of the slots that share a place in the frame.
    if (instruction.memory->address.base != Base::Slot) return false;
    const auto& own = function.stack_slots[slot.value];
    const auto& other = function.stack_slots[instruction.memory->address.id];
    return own.id == other.id || (own.frame_color && own.frame_color == other.frame_color);
}

// Which instructions of a block passed a write of another statement, if
// others of their own statement did not.
std::vector<bool> displaced_instructions(
    const machine::Block& block,
    const std::unordered_map<std::size_t, std::vector<const machine::Instruction*>>& passed) {
    const auto& code = block.instructions;
    std::vector<bool> result;
    if (passed.empty()) return result;
    const auto together = [](const machine::Instruction& a, const machine::Instruction& b) {
        return a.location.file == b.location.file && a.location.line == b.location.line &&
               a.inline_site == b.inline_site;
    };
    std::vector<std::size_t> original;
    for (std::size_t at = 0; at < code.size(); ++at)
        if (code[at].debug_order && code[at].location.valid() && !code[at].location.moved) original.push_back(at);
    std::ranges::stable_sort(original, {}, [&](std::size_t at) { return code[at].debug_order; });
    result.resize(code.size());
    for (auto first = original.begin(); first != original.end();) {
        const auto end = std::find_if(first, original.end(), [&](std::size_t at) {
            return !together(code[at], code[*first]);
        });
        const auto stays = [&](std::size_t at) {
            const auto found = passed.find(at);
            return found == passed.end() || std::ranges::all_of(found->second,
                [&](const machine::Instruction* write) { return together(*write, code[at]); });
        };
        if (std::any_of(first, end, stays))
            for (auto at = first; at != end; ++at) result[*at] = !stays(*at);
        first = end;
    }
    return result;
}

} // namespace

// A frame that is not set up holds nothing.
static void remove_homes(VariableLocations::State& state) {
    std::erase_if(state, [](const auto& entry) {
        const auto kind = entry.second.kind;
        return kind == DebugLocation::Kind::Memory || kind == DebugLocation::Kind::LocalSlot ||
               kind == DebugLocation::Kind::Composite;
    });
}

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
    // A location can outlive the last real use of its value. In
    // particular a home valid at the end of a split call is gone
    // once the enclosing frame has been released.
    const auto framed = function.frame.regional() ? machine::framed_blocks(function) : std::vector<bool>{};
    std::unordered_map<std::size_t, std::vector<const machine::Instruction*>> passed;
    const auto settled = [&](std::size_t index, machine::StackSlotId slot) {
        const auto writes = passed.find(index);
        return writes == passed.end() || std::ranges::none_of(writes->second,
            [&](const machine::Instruction* write) { return may_write(function, *write, slot); });
    };
    displaced_.resize(block_count);
    if (target.resolved) {
        states_.resize(block_count);
        writing_.resize(block_count);
        held_.resize(block_count);
        calls_.resize(block_count);
        for (std::size_t block = 0; block < block_count; ++block) {
            held_[block] = held_states(function.blocks[block]);
            passed = passed_writes(function, function.blocks[block]);
            displaced_[block] = displaced_instructions(function.blocks[block], passed);
            for (std::size_t index = 0; index < held_[block].size(); ++index) {
                const auto held = held_[block][index];
                const auto written = this->written(function.blocks[block].instructions[index]);
                State state, reduced;
                if (held != 0 && held <= function.debug_states.size()) {
                    for (const auto& value : function.debug_states[held - 1]) {
                        std::optional<DebugLocation> location;
                        if (value.spill && function.stack_slots[value.spill->value].kind == machine::StackSlotKind::Local) {
                            if (settled(index, *value.spill))
                                location = DebugLocation{DebugLocation::Kind::LocalSlot, value.spill->value};
                        } else if (value.spill) location = target.spill_location(*value.spill);
                        else if (value.constant) location = constant_location(*value.constant);
                        else if (value.value) {
                            if (const auto reg = target.reg(*value.value))
                                location = DebugLocation{DebugLocation::Kind::Register, *reg, 0, false};
                        }
                        if (!location) location = entry_location(value);
                        if (!location) continue;
                        state.emplace_back(value.variable, *location);
                        if (location->kind == DebugLocation::Kind::Register ? !overwritten(*value.value, written)
                                : std::ranges::find(written, *location) == written.end())
                            reduced.emplace_back(value.variable, *location);
                    }
                }
                if (!framed.empty() && !framed[function.blocks[block].id.value]) {
                    remove_homes(state);
                    remove_homes(reduced);
                }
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
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> assignments;
    for (const auto& state : function.debug_states) {
        for (const auto& value : state) {
            if (!value.value || value.value->kind != machine::RegisterKind::Virtual ||
                value.value->id >= value_count) continue;
            auto& index = tracked[value.value->id];
            if (index == untracked) index = static_cast<std::uint32_t>(tracked_count++);
            auto& choices = assignments[value.variable];
            if (std::ranges::find(choices, index) == choices.end()) choices.push_back(index);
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

    ValueContents available(function, target);
    // Where a bound value is: a rematerialized constant anywhere, its home
    // once stored, its register while it lives and is not overwritten.
    std::optional<SpillContents> saves;
    if (!target.saved_slots.empty()) saves.emplace(function);
    SpillContents::State contents;
    const auto place = [&](std::uint32_t value, bool in_home, bool kept,
                           const std::vector<DebugLocation>& writes) -> std::optional<DebugLocation> {
        if (value < function.rematerialized_immediates.size() &&
            function.rematerialized_immediates[value] && !assigned(value))
            return constant_location(*function.rematerialized_immediates[value]);
        // Explicit call saves must have reached their physical spill cell.
        const auto saved = saves ? target.saved_slots[value] : std::nullopt;
        if (saved) {
            if (saves->holds(contents, *saved)) return target.spill_location(*saved);
        } else if (in_home) {
            if (const auto home = target.home(virtual_register(available.home_owner(value)))) return home;
        }
        if (!kept) return std::nullopt;
        const auto reg = target.reg(virtual_register(value));
        if (!reg || overwritten(virtual_register(value), writes)) return std::nullopt;
        return DebugLocation{DebugLocation::Kind::Register, *reg, 0, false};
    };
    std::vector<std::size_t> last_read;
    Contents writers;
    constexpr auto no_read = std::numeric_limits<std::size_t>::max();
    const auto locate = [&](std::size_t at, const std::vector<machine::DebugValue>& values,
                            const std::vector<bool>& live, const Contents& occupants, const Contents& after,
                            const std::vector<DebugLocation>& writes) {
        State state;
        for (const auto& value : values) {
            std::optional<DebugLocation> location;
            if (value.spill) {
                if (settled(at, *value.spill))
                    location = DebugLocation{DebugLocation::Kind::LocalSlot, value.spill->value};
            } else if (value.constant) {
                location = constant_location(*value.constant);
            } else if (const auto index = value.value ? dense(*value.value) : std::nullopt) {
                const auto id = value.value->id;
                // A later assignment can be scheduled before the source
                // marker that changes the binding. Do not extend the old
                // value from storage alone if another assignment is live.
                if (!live[*index] && std::ranges::any_of(assignments.at(value.variable),
                        [&](std::uint32_t other) { return live[other]; }))
                    continue;
                const bool homed = available.in_home(occupants, id) && available.in_home(after, id);
                // After a local read the forward contents already
                // witness the value up to its next clobber. An edge
                // use of a coalesced PHI cannot extend it past that.
                // With no local read, liveness can witness an
                // incoming register only up to its first write. A
                // definition in this block can itself reach an edge
                // without any local read, e.g. a switch arm result.
                const bool needed = live[*index] && at <= last_read[*index] &&
                    (last_read[*index] != no_read || available.incoming_or_defined(writers, id));
                location = place(id, homed, needed || available.in_register(occupants, id), writes);
            }
            if (!location) location = entry_location(value);
            if (location) state.emplace_back(value.variable, *location);
        }
        return state;
    };

    const auto delivered = delivered_values(function, target);
    const auto& flow = delivered ? *delivered : function;
    const auto liveness = virtual_liveness(flow, target.is_phi, true);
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
        passed = passed_writes(function, source);
        displaced_[block] = displaced_instructions(source, passed);
        // A local read still witnesses the value up to and including
        // the word that reads and replaces it. PHI operands are edge uses.
        last_read.assign(tracked_count, no_read);
        std::vector<std::size_t> reads(tracked_count, count), next_writes(available.register_count(), count);
        std::vector<std::vector<bool>> live(count, std::vector<bool>(tracked_count));
        walk_liveness(flow.blocks[block], liveness.blocks[liveness.index(source.id)], identity, target.is_phi,
                      [&](std::size_t index, const LiveSet& before, const LiveSet&) {
                          const auto& instruction = source.instructions[index];
                          available.observe_writes(next_writes, instruction, index);
                          if (!target.is_phi(instruction))
                              for (auto use : instruction.uses)
                                  if (const auto at = dense(use)) {
                                      if (reads[*at] == count) last_read[*at] = index;
                                      reads[*at] = index;
                                  }
                          before.each([&](std::size_t id) {
                              if (id < value_count && tracked[id] != untracked)
                                  live[index][tracked[id]] = available.reaches(next_writes, id, reads[tracked[id]]);
                          });
                      });
        writers.assign(available.register_count(), unseen_cell);
        const auto held = held_states(source);
        held_[block] = held;
        auto occupants = available.entry(source.id);
        if (saves) contents = saves->entry(source);
        auto& states = states_[block];
        bool outside = !framed.empty() && !framed[source.id.value];
        states.resize(count);
        for (std::size_t index = 0; index < count; ++index) {
            const auto& instruction = source.instructions[index];
            const auto& values = held[index] != 0 && held[index] <= function.debug_states.size()
                ? function.debug_states[held[index] - 1]
                : unknown;
            const auto writes = written(instruction);
            // A live value occupies its assigned register. The value stays
            // available after its last use until an instruction writes that
            // storage, including call clobbers.
            states[index] = locate(index, values, live[index], occupants, occupants, {});
            auto after = occupants;
            available.advance(after, instruction, &writers);
            auto reduced = locate(index, values, live[index], occupants, after, writes);
            if (instruction.frame_effect && function.frame.ends_at(source.id) &&
                instruction.frame_effect->region == machine::FrameRegion::BodyRestore) outside = true;
            if (outside) {
                remove_homes(states[index]);
                remove_homes(reduced);
            }
            if (reduced != states[index]) writing_[block].emplace(index, std::move(reduced));
            // A call that splits values holds them in their homes while it
            // runs.
            if (instruction.kind == machine::InstructionKind::Call && target.splits) {
                const auto split = target.splits(instruction);
                if (!split.empty()) {
                    auto during = locate(index, values, live[index], occupants, after, writes);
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
            occupants = std::move(after);
            if (saves) saves->store(contents, instruction);
        }
    }
}

bool VariableLocations::overwritten(machine::Register value, const std::vector<DebugLocation>& written) const {
    bool found = false;
    each_number(function_, target_, value, [&](unsigned number) {
        found |= std::ranges::find(written, DebugLocation{DebugLocation::Kind::Register, number}) != written.end();
    });
    return found;
}

std::vector<DebugLocation> VariableLocations::written(const machine::Instruction& instruction) const {
    std::vector<DebugLocation> result;
    if (instruction.may_store) {
        for (const auto& operand : instruction.operands) {
            const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
            if (!stack) continue;
            const auto& slot = function_.stack_slots[stack->slot.value];
            if (slot.kind == machine::StackSlotKind::Local) {
                result.push_back({DebugLocation::Kind::LocalSlot, slot.id.value});
            } else if (slot.spill_for && !target_.saved_slots.empty()) {
                if (const auto location = target_.spill_location(slot.id)) result.push_back(*location);
            }
        }
    }
    for (const auto* registers : {&instruction.defs, &instruction.clobbers}) {
        for (const auto& value : *registers) {
            if (target_.reg(value)) {
                each_number(function_, target_, value, [&](unsigned number) {
                    result.push_back({DebugLocation::Kind::Register, number});
                });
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
        if (entry.second.kind == DebugLocation::Kind::Constant || entry.second.kind == DebugLocation::Kind::LocalSlot ||
            (entry.second.kind == DebugLocation::Kind::Register && kept(entry.second.reg)))
            state.push_back(entry);
    }
    return state;
}

VariableLocations::State VariableLocations::entering(machine::BlockId block) const {
    auto state = before(block, 0);
    remove_homes(state);
    return state;
}

VariableLocations::State VariableLocations::at_exit(const std::function<bool(unsigned)>& kept) const {
    if (!active_) return {};
    std::optional<State> result;
    const auto framed = machine::framed_blocks(function_);
    for (const auto& block : function_.blocks) {
        if (!framed[block.id.value]) continue;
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
    const auto owners = home_owners(function);
    for (std::size_t id = 0; id < spills.size(); ++id) spills[id] = spills[owners[id]];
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
            if (resolved.empty() || resolved.back() != values) resolved.push_back(std::move(values));
            instructions[index].debug_state = static_cast<std::uint32_t>(resolved.size());
        }
    }
    function.debug_states = std::move(resolved);
    function.debug_origins.clear();
}

void end_register_locations(machine::Function& function, machine::BlockId block,
                            std::size_t index, std::uint32_t unit,
                            const MachineLiveness* cfg) {
    if (function.debug_states.empty()) return;
    const auto matches = [&](machine::Register reg) { return storage(function, reg).contains(unit); };
    // A coalesced PHI may still be live under a different name. At a join,
    // one path missing the definition is enough to lose the location.
    DenseSet visited(function.blocks.size());
    std::vector<std::pair<machine::BlockId, std::size_t>> pending{{block, index}};
    while (!pending.empty()) {
        auto [id, start] = pending.back();
        pending.pop_back();
        const auto b = cfg ? cfg->index(id) : id.value;
        if (visited.contains(b)) continue;
        // A backedge may reach the prefix of the initial block as well.
        if (start == 0) visited.insert(b);
        auto& current = function.blocks[b];
        const auto held = held_states(function, current);
        for (; start < current.instructions.size(); ++start) {
            auto& inst = current.instructions[start];
            if (const auto state = held[start]) {
                const auto& values = function.debug_states[state - 1];
                const auto lost = [&](const machine::DebugValue& value) {
                    return value.value && matches(*value.value);
                };
                if (std::ranges::any_of(values, lost)) {
                    auto kept = values;
                    for (auto& value : kept) if (lost(value)) value.value.reset();
                    function.debug_states.push_back(std::move(kept));
                    if (!function.debug_origins.empty())
                        function.debug_origins.push_back(function.debug_origins[state - 1]);
                    inst.debug_state = static_cast<std::uint32_t>(function.debug_states.size());
                }
            }
            // Locations describe the point before the instruction writes.
            if (std::ranges::any_of(inst.defs, matches) || std::ranges::any_of(inst.clobbers, matches)) break;
        }
        if (start == current.instructions.size())
            for (const auto next : current.successors) pending.emplace_back(next, 0);
    }
}

void settle_resolved_locations(machine::Function& function) {
    if (function.debug_states.empty()) return;
    const auto physical = [&](const machine::Register& reg) -> std::optional<std::uint32_t> {
        if (reg.kind == machine::RegisterKind::Physical) return reg.id;
        const auto storage = machine::storage_register(function, reg.id);
        return storage ? std::optional{storage->value} : std::nullopt;
    };
    VariableLocations::Target target;
    target.reg = physical;
    target.resolved = true;
    target.homes_at_definition = false;
    target.is_phi = [](const machine::Instruction&) { return false; };
    const ValueContents registers(function, target);
    const auto delivered = delivered_values(function, target);
    const auto& flow = delivered ? *delivered : function;
    const auto liveness = virtual_liveness(flow, target.is_phi);
    const LivenessIdentity identity = [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
        return {};
    };
    const SpillContents spills(function);
    auto states = function.debug_states;
    for (std::size_t at = 0; at < function.blocks.size(); ++at) {
        auto& block = function.blocks[at];
        auto& instructions = block.instructions;
        const auto count = instructions.size();
        const auto held = held_states(function, block);
        std::vector<LiveSet> live(count);
        walk_liveness(flow.blocks[at], liveness.blocks[liveness.index(block.id)], identity, target.is_phi,
            [&](std::size_t index, const LiveSet& before, const LiveSet&) { live[index] = before; });
        auto occupants = registers.entry(block.id);
        auto contents = spills.entry(block);
        for (std::size_t index = 0; index < count; ++index) {
            if (held[index] == 0) {
                registers.advance(occupants, instructions[index]);
                spills.store(contents, instructions[index]);
                continue;
            }
            const auto& values = function.debug_states[held[index] - 1];
            std::vector<machine::DebugValue> kept;
            for (auto value : values) {
                if (value.spill && function.stack_slots[value.spill->value].kind == machine::StackSlotKind::Spill &&
                    !spills.holds(contents, *value.spill)) value.spill.reset();
                if (value.value) {
                    const auto reg = *value.value;
                    if (reg.kind != machine::RegisterKind::Virtual ||
                        (!live[index].contains(reg.id) && !registers.in_register(occupants, reg.id)))
                        value.value.reset();
                }
                if (value.value || value.entry_register || value.constant || value.spill)
                    kept.push_back(std::move(value));
            }
            registers.advance(occupants, instructions[index]);
            spills.store(contents, instructions[index]);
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

void move_store_locations(machine::Function& function, std::span<machine::Instruction> passed,
                          const machine::Instruction& store) {
    if (function.debug_states.empty()) return;
    std::unordered_map<std::uint32_t, std::uint32_t> reduced;
    for (auto& instruction : passed) {
        auto& state = instruction.debug_state;
        if (!state) continue;
        const auto [found, fresh] = reduced.try_emplace(state, state);
        if (fresh) {
            auto values = function.debug_states[state - 1];
            if (std::erase_if(values, [&](const machine::DebugValue& value) {
                    return value.spill && may_write(function, store, *value.spill) &&
                           function.stack_slots[value.spill->value].kind == machine::StackSlotKind::Local;
                })) {
                function.debug_states.push_back(std::move(values));
                if (!function.debug_origins.empty())
                    function.debug_origins.push_back(function.debug_origins[state - 1]);
                found->second = static_cast<std::uint32_t>(function.debug_states.size());
            }
        }
        state = found->second;
    }
}

void restrict_locations(machine::Function& function, std::span<const std::span<machine::Instruction>> run,
                        std::span<const unsigned> order) {
    constexpr auto live_in = std::numeric_limits<unsigned>::max();
    // For each register that the run writes, the words that write it and
    // the places those words move to, in the order of either.
    struct Writes {
        std::vector<unsigned> before, after;
    };
    std::unordered_map<std::uint32_t, Writes> writes;
    const auto record = [&](unsigned word, std::vector<unsigned> Writes::* list, unsigned at) {
        for (const auto* regs : {&run[word].back().defs, &run[word].back().clobbers})
            for (const auto reg : *regs) {
                const auto units = storage(function, reg);
                for (std::uint32_t n = 0; n < units.count; ++n) (writes[units.first + n].*list).push_back(at);
            }
    };
    for (unsigned n = 0; n < run.size(); ++n) record(n, &Writes::before, n);
    for (unsigned n = 0; n < order.size(); ++n) record(order[n], &Writes::after, n);
    const auto last = [](const std::vector<unsigned>& list, unsigned end) {
        const auto at = std::ranges::lower_bound(list, end);
        return at == list.begin() ? live_in : *std::prev(at);
    };
    const auto lost = [&](const machine::DebugValue& value, unsigned from, unsigned to) {
        if (!value.value) return false;
        const auto units = storage(function, *value.value);
        for (std::uint32_t n = 0; n < units.count; ++n) {
            const auto found = writes.find(units.first + n);
            if (found == writes.end()) continue;
            if (order.empty()) return true;
            const auto writer = last(found->second.after, to);
            if (last(found->second.before, from) != (writer == live_in ? live_in : order[writer])) return true;
        }
        // Before resolution an uncolored value can still have a home.
        // Its validity follows stores, independent of register writes.
        return !units.count && function.debug_origins.empty();
    };
    const auto restrict = [&](unsigned from, unsigned to) {
        run[from].front().debug_continuation = false;
        for (auto& word : run[from]) {
            if (!word.debug_state) continue;
            auto values = function.debug_states[word.debug_state - 1];
            if (!std::erase_if(values, [&](const auto& value) { return lost(value, from, to); })) continue;
            if (!function.debug_origins.empty())
                function.debug_origins.push_back(function.debug_origins[word.debug_state - 1]);
            function.debug_states.push_back(std::move(values));
            word.debug_state = static_cast<std::uint32_t>(function.debug_states.size());
        }
    };
    for (unsigned n = 0; n < run.size(); ++n) restrict(order.empty() ? n : order[n], n);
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

bool VariableLocations::displaced(machine::BlockId block, std::size_t index) const {
    const auto found = blocks_.find(block.value);
    return active_ && found != blocks_.end() && index < displaced_[found->second].size() &&
           displaced_[found->second][index];
}

VariableLocations::State VariableLocations::during_call(machine::BlockId block,
                                                        std::size_t index) const {
    const auto found = blocks_.find(block.value);
    if (!active_ || found == blocks_.end()) return {};
    const auto call = calls_[found->second].find(index);
    return call != calls_[found->second].end() ? call->second : writing(block, index);
}

} // namespace cross::native
