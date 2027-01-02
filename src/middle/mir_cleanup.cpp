// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_cleanup.hpp"
#include "common/floating_semantics.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_slot_liveness.hpp"
#include "middle/mir_slots.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool is_effectful_value(const ManagedValue& value) {
    return value.effect_input.has_value() || value.effect_output.has_value();
}

// Rewrites every reference to a recorded effect to the end of its chain.
void forward_effects(ManagedFunction& function,
                     std::unordered_map<std::uint32_t, EffectId>& forwarded) {
    const auto resolve = [&](EffectId effect) {
        auto target = effect;
        for (auto found = forwarded.find(target.value); found != forwarded.end();
             found = forwarded.find(target.value))
            target = found->second;
        for (auto found = forwarded.find(effect.value); found != forwarded.end();
             found = forwarded.find(effect.value)) {
            effect = found->second;
            found->second = target;
        }
        return target;
    };
    for (auto& value : function.values)
        if (value.effect_input) value.effect_input = resolve(*value.effect_input);
    for (auto& effect : function.effects) {
        if (effect.input) effect.input = resolve(*effect.input);
        for (auto& incoming : effect.incoming) incoming.effect = resolve(incoming.effect);
    }
    for (auto& block : function.blocks)
        block.terminator.effect = resolve(block.terminator.effect);
}

void replace_value_uses(ManagedFunction& function, ValueId from, ValueId to) {
    for (auto& value : function.values) {
        for (auto& operand : value.operands) {
            if (operand == from) operand = to;
        }
        for (auto& argument : value.call_arguments) {
            if (argument.value == from) argument.value = to;
        }
        for (auto& incoming : value.incoming) {
            if (incoming.value == from) incoming.value = to;
        }
    }
    for (auto& block : function.blocks) {
        if (block.terminator.value == from) block.terminator.value = to;
    }
    replace_debug_value(function, from, to);
}

// Renumbers the blocks in `order`, which lists every block once.
void reorder_blocks(ManagedFunction& function, const std::vector<BlockId>& order) {
    std::vector<BlockId> remap(order.size());
    for (std::size_t index = 0; index < order.size(); ++index)
        remap[order[index].value] = {static_cast<std::uint32_t>(index)};
    std::vector<ManagedBlock> blocks;
    blocks.reserve(order.size());
    for (const auto id : order) blocks.push_back(std::move(function.blocks[id.value]));
    for (auto& block : blocks) {
        block.id = remap[block.id.value];
        for (auto& predecessor : block.predecessors) predecessor = remap[predecessor.value];
        for (auto& successor : block.terminator.successors)
            successor = remap[successor.value];
        for (auto& incoming : function.effects[block.effect.value].incoming)
            incoming.predecessor = remap[incoming.predecessor.value];
        for (const auto id : block.values) {
            for (auto& incoming : function.values[id.value].incoming)
                incoming.predecessor = remap[incoming.predecessor.value];
        }
    }
    function.entry = remap[function.entry.value];
    for (auto& label : function.labels) label.block = remap[label.block.value];
    function.blocks = std::move(blocks);
    remap_debug_blocks(function, std::vector<std::optional<BlockId>>(remap.begin(), remap.end()));
}

void compact_effects(ManagedFunction& function) {
    std::vector<bool> live_values(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto value : block.values) {
            if (value.value < live_values.size()) live_values[value.value] = true;
        }
    }

    std::vector<bool> used(function.effects.size());
    std::vector<EffectId> pending;
    const auto mark = [&](EffectId effect) {
        if (effect.value < used.size() && !used[effect.value]) {
            used[effect.value] = true;
            pending.push_back(effect);
        }
    };
    for (const auto& block : function.blocks) {
        mark(block.effect);
        mark(block.terminator.effect);
    }
    for (std::size_t index = 0; index < function.values.size(); ++index) {
        if (!live_values[index]) continue;
        const auto& value = function.values[index];
        if (value.effect_input) mark(*value.effect_input);
        if (value.effect_output) mark(*value.effect_output);
    }
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        const auto& effect = function.effects[id.value];
        if (effect.input) mark(*effect.input);
        for (const auto& incoming : effect.incoming) mark(incoming.effect);
    }

    std::vector<std::optional<EffectId>> remap(function.effects.size());
    std::vector<ManagedEffect> effects;
    effects.reserve(function.effects.size());
    for (std::size_t index = 0; index < function.effects.size(); ++index) {
        if (!used[index]) continue;
        const EffectId id{static_cast<std::uint32_t>(effects.size())};
        remap[index] = id;
        auto& effect = effects.emplace_back(std::move(function.effects[index]));
        effect.id = id;
    }
    const auto map = [&](EffectId id) {
        return *remap[id.value];
    };
    for (auto& effect : effects) {
        if (effect.input) effect.input = map(*effect.input);
        for (auto& incoming : effect.incoming) {
            incoming.effect = map(incoming.effect);
        }
    }
    for (auto& block : function.blocks) {
        block.effect = map(block.effect);
        block.terminator.effect = map(block.terminator.effect);
    }
    for (std::size_t index = 0; index < function.values.size(); ++index) {
        if (!live_values[index]) continue;
        auto& value = function.values[index];
        if (value.effect_input) value.effect_input = map(*value.effect_input);
        if (value.effect_output) value.effect_output = map(*value.effect_output);
    }
    function.effects = std::move(effects);
}

// A floating operation that may raise a trapped exception stays even when
// its result is unused where its function's behavior is `strict`.
void eliminate_dead_values(ManagedFunction& function,
                           const hir::Module& hir_module,
                           const floating::Environment& environment) {
    std::vector<bool> live(function.values.size());
    std::vector<ValueId> pending;
    const auto mark = [&](ValueId value) {
        if (value.value < live.size() && !live[value.value]) {
            live[value.value] = true;
            pending.push_back(value);
        }
    };
    // A non-volatile load orders with memory effects but changes nothing,
    // so one whose value nothing reads goes too.
    const auto plain_load = [](const ManagedValue& value) {
        return (value.kind == ValueKind::Load ||
                value.kind == ValueKind::PointerLoad ||
                value.kind == ValueKind::IndexedLoad ||
                value.kind == ValueKind::GlobalLoad) &&
               !value.is_volatile_access;
    };
    for (const auto parameter : function.parameters) mark(parameter);
    for (const auto& block : function.blocks) {
        if (block.terminator.value) mark(*block.terminator.value);
        for (const auto value_id : block.values) {
            const auto& value = function.values[value_id.value];
            if ((is_effectful_value(value) && !plain_load(value)) ||
                traps_in_place(value, function, hir_module, environment)) {
                mark(value_id);
            }
        }
    }
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        const auto& value = function.values[id.value];
        for (const auto operand : value.operands) mark(operand);
        for (const auto& argument : value.call_arguments) {
            if (argument.value) mark(*argument.value);
        }
        for (const auto& incoming : value.incoming) mark(incoming.value);
    }
    // An assignment of a literal outlives the literal.
    for (auto& binding : function.debug_bindings) {
        if (!binding.value || live[binding.value->value]) continue;
        const auto& value = function.values[binding.value->value];
        if (value.kind == ValueKind::ConstantInteger &&
            value.type == function.debug_variables[binding.variable.value].type)
            binding.constant = value.integer;
    }
    // The lifetime of a slot nothing else accesses or addresses marks no
    // storage.
    std::vector<bool> referenced(function.slots.size());
    for (const auto& slot : function.slots) {
        referenced[slot.id.value] = slot.is_volatile ||
                                    slot.physical_location ||
                                    slot.live_on_return;
    }
    for (const auto& value : function.values) {
        if (!live[value.id.value]) continue;
        if (value.slot && value.kind != ValueKind::LifetimeStart &&
            value.kind != ValueKind::LifetimeEnd) {
            referenced[value.slot->value] = true;
        }
        for (const auto& argument : value.call_arguments) {
            if (argument.cell) referenced[argument.cell->value] = true;
        }
    }
    std::unordered_set<std::uint32_t> lifetimes;
    for (const auto& value : function.values) {
        if ((value.kind == ValueKind::LifetimeStart ||
             value.kind == ValueKind::LifetimeEnd) &&
            value.slot && !referenced[value.slot->value]) {
            lifetimes.insert(value.id.value);
        }
    }
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            if (!live[id.value] && plain_load(function.values[id.value])) {
                lifetimes.insert(id.value);
            }
        }
    }
    preserve_debug_positions(function, [&](ValueId id) {
        return !live[id.value] || lifetimes.contains(id.value);
    });
    for (auto& block : function.blocks) {
        std::erase_if(block.values, [&](ValueId value) {
            return !live[value.value] && !lifetimes.contains(value.value);
        });
    }
    if (!lifetimes.empty()) {
        remove_effectful_values(function, lifetimes);
    } else {
        compact_effects(function);
        compact_managed_values(function);
    }
    // A slot nothing references any more needs no storage; parameter,
    // hard-bound, volatile, and copied-out cells stay.
    std::vector<bool> kept(function.slots.size());
    for (const auto& slot : function.slots) {
        kept[slot.id.value] = slot.source_parameter || slot.physical_location ||
                              slot.is_volatile || slot.live_on_return;
    }
    for (const auto& value : function.values) {
        if (value.slot) kept[value.slot->value] = true;
        for (const auto& argument : value.call_arguments) {
            if (argument.cell) kept[argument.cell->value] = true;
        }
    }
    if (std::find(kept.begin(), kept.end(), false) == kept.end()) return;
    std::vector<std::optional<SlotId>> renumbered(function.slots.size());
    std::vector<ManagedSlot> slots;
    for (auto& slot : function.slots) {
        if (!kept[slot.id.value]) continue;
        renumbered[slot.id.value] =
            SlotId{static_cast<std::uint32_t>(slots.size())};
        slot.id = *renumbered[slot.id.value];
        slots.push_back(std::move(slot));
    }
    function.slots = std::move(slots);
    for (auto& value : function.values) {
        if (value.slot) value.slot = renumbered[value.slot->value];
        for (auto& argument : value.call_arguments) {
            if (argument.cell) argument.cell = renumbered[argument.cell->value];
        }
    }
    remap_debug_slots(function, renumbered);
}

void remove_effectful_values(
    ManagedFunction& function,
    const std::unordered_set<std::uint32_t>& removed) {
    if (removed.empty()) return;
    std::unordered_map<std::uint32_t, EffectId> forwarded;
    for (const auto id : removed) {
        const auto& value = function.values[id];
        if (value.effect_input && value.effect_output && *value.effect_input != *value.effect_output)
            forwarded[value.effect_output->value] = *value.effect_input;
    }
    forward_effects(function, forwarded);
    preserve_debug_positions(function, [&](ValueId id) { return removed.contains(id.value); });
    for (auto& block : function.blocks) {
        std::erase_if(block.values, [&](ValueId value) {
            return removed.contains(value.value);
        });
    }
    compact_effects(function);
    compact_managed_values(function);
}

namespace {

// For each value, the address-taken slot it points into when every use of
// the slot's address, through pointer copies and indexing, is the address of
// an ordinary load or store: no call, stored or compared address, phi,
// return, or other escape can then reach the slot's memory, so its accesses
// are all visible.
struct ContainedSlots {
    std::vector<std::optional<SlotId>> pointee;
    std::vector<bool> slots;
};

ContainedSlots contained_slot_addresses(const ManagedFunction& function) {
    std::vector<std::optional<SlotId>> pointee(function.values.size());
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& value : function.values) {
            if (pointee[value.id.value]) continue;
            std::optional<SlotId> slot;
            if (value.kind == ValueKind::SlotAddress && value.slot) {
                slot = value.slot;
            } else if ((value.kind == ValueKind::IndexedAddress ||
                        (value.kind == ValueKind::Cast &&
                         value.cast == CastOperation::Reinterpret)) &&
                       !value.operands.empty()) {
                slot = pointee[value.operands[0].value];
            }
            if (slot) {
                pointee[value.id.value] = slot;
                changed = true;
            }
        }
    }
    std::vector<bool> escaped(function.slots.size());
    const auto escape = [&](ValueId id) {
        if (const auto slot = pointee[id.value]) escaped[slot->value] = true;
    };
    for (const auto& value : function.values) {
        if (value.slot && value.kind != ValueKind::Load && value.kind != ValueKind::Store &&
            value.kind != ValueKind::LifetimeStart && value.kind != ValueKind::LifetimeEnd &&
            value.kind != ValueKind::SlotAddress)
            escaped[value.slot->value] = true;
        for (std::size_t index = 0; index < value.operands.size(); ++index) {
            const bool access =
                index == 0 && !value.is_volatile_access &&
                (value.kind == ValueKind::PointerLoad ||
                 value.kind == ValueKind::IndexedLoad ||
                 value.kind == ValueKind::PointerStore);
            const bool derivation =
                index == 0 &&
                (value.kind == ValueKind::IndexedAddress ||
                 (value.kind == ValueKind::Cast &&
                  value.cast == CastOperation::Reinterpret));
            if (!access && !derivation) escape(value.operands[index]);
        }
        for (const auto& argument : value.call_arguments) {
            if (argument.value) escape(*argument.value);
            if (argument.cell) escaped[argument.cell->value] = true;
        }
        for (const auto& incoming : value.incoming) escape(incoming.value);
    }
    for (const auto& block : function.blocks) {
        if (block.terminator.value) escape(*block.terminator.value);
    }
    ContainedSlots result{std::move(pointee),
                          std::vector<bool>(function.slots.size())};
    for (const auto& slot : function.slots)
        result.slots[slot.id.value] = !escaped[slot.id.value] && !slot.is_volatile &&
                                      !slot.physical_location && !slot.live_on_return;
    for (auto& slot : result.pointee)
        if (slot && !result.slots[slot->value]) slot.reset();
    return result;
}

void transfer_slot_liveness(
    const ManagedFunction& function, const ManagedBlock& block,
    SlotSet& needed,
    const ContainedSlots& contained,
    std::unordered_set<std::uint32_t>* removed) {
    for (auto item = block.values.rbegin();
         item != block.values.rend(); ++item) {
        const auto& value = function.values[item->value];
        // A load or store through a contained slot's address reads or
        // writes part of that slot.
        if (!value.operands.empty() &&
            (value.kind == ValueKind::PointerLoad ||
             value.kind == ValueKind::IndexedLoad ||
             value.kind == ValueKind::PointerStore)) {
            if (const auto slot = contained.pointee[value.operands[0].value]) {
                if (value.kind != ValueKind::PointerStore) {
                    needed.insert(slot->value);
                } else if (removed && !needed.contains(slot->value)) {
                    removed->insert(value.id.value);
                }
                continue;
            }
        }
        const auto visible = [&](SlotId slot) {
            return optimizable_slot(function, slot) ||
                   contained.slots[slot.value];
        };
        if ((value.kind == ValueKind::Load ||
             value.kind == ValueKind::Store ||
             value.kind == ValueKind::LifetimeStart ||
             value.kind == ValueKind::LifetimeEnd) &&
            value.slot && visible(*value.slot)) {
            const auto slot = value.slot->value;
            if (value.kind == ValueKind::Load) {
                needed.insert(slot);
            } else if (value.kind == ValueKind::Store) {
                if (removed && !needed.contains(slot)) {
                    removed->insert(value.id.value);
                }
                // This definition supplies all later reads, so the value held
                // before it is not live even when the store itself is live.
                needed.erase(slot);
            } else if (value.kind == ValueKind::LifetimeEnd &&
                       function.slots[slot].live_on_return) {
                // ABI copy-out consumes the final parameter-cell value at the
                // return boundary, after source lifetime markers.
                needed.insert(slot);
            } else {
                // Neither the previous nor the next source lifetime may use
                // the storage value across a lifetime boundary.
                needed.erase(slot);
            }
            continue;
        }
        if (value.kind != ValueKind::Call) continue;
        // Cell arguments are the only way an ordinary managed call can access
        // a caller slot. Conservatively require the incoming value until
        // parameter-specific mod/ref summaries are available.
        for (const auto& argument : value.call_arguments) {
            if (argument.cell &&
                optimizable_slot(function, *argument.cell)) {
                needed.insert(argument.cell->value);
            }
        }
    }
}

} // namespace

void eliminate_dead_stores(ManagedFunction& function) {
    if (function.slots.empty()) return;
    const auto contained = contained_slot_addresses(function);
    std::unordered_set<std::uint32_t> removed;
    visit_slot_liveness(function, [&](const ManagedBlock& block, SlotSet& live, bool final) {
        transfer_slot_liveness(function, block, live, contained, final ? &removed : nullptr);
    });
    // Binding indirect calls can run DSE before scalar promotion. Record
    // the assignments promotion will never see, or the previous value
    // (often a parameter) would survive through the eliminated store.
    if (!removed.empty() && !function.debug_variables.empty()) {
        const auto whole = [&](const ManagedValue& store) {
            if (store.kind == ValueKind::Store) return true;
            const auto* address = &function.values[store.operands.front().value];
            while (address->kind == ValueKind::Cast) address = &function.values[address->operands.front().value];
            return address->kind == ValueKind::SlotAddress;
        };
        for (const auto& block : function.blocks) {
            for (const auto id : block.values) {
                if (!removed.contains(id.value)) continue;
                const auto& store = function.values[id.value];
                keep_departing_assignment(function, block.id, id, store.kind == ValueKind::Store
                    ? *store.slot : *contained.pointee[store.operands.front().value], whole(store));
            }
        }
    }
    remove_effectful_values(function, removed);
}

void remove_replaced_values(
    ManagedFunction& function,
    const std::unordered_set<std::uint32_t>& removed) {
    if (removed.empty()) return;
    preserve_debug_positions(function, [&](ValueId id) { return removed.contains(id.value); });
    for (auto& block : function.blocks) {
        std::erase_if(block.values, [&](ValueId value) {
            return removed.contains(value.value);
        });
    }
    compact_managed_values(function);
}

// After inlining a pointer parameter, an addressed scalar can be a
// plain cell again. Check every use of every address of the same cell.
bool recover_scalar_slots(ManagedFunction& function, const hir::Module& module,
                          const Subtarget& cpu, const CompilerOptions& options) {
    std::vector<bool> eligible(function.slots.size());
    bool any = false;
    for (const auto& slot : function.slots) {
        if (!slot.address_taken || slot.result || slot.source_parameter || slot.live_on_return ||
            slot.variadic_binding || slot.rounded_alignment) continue;
        if (scalar_type(module, slot.type) && !slot.is_volatile && !slot.physical_location &&
            !module.type(slot.type).is_atomic) {
            eligible[slot.id.value] = true;
            any = true;
        }
    }
    if (!any) return false;
    const bool need_loop = !allows_local_sra(function, module);
    if (need_loop) {
        // A repeated access can pay for an extra save across a call
        // when a load ties up the processor for several cycles.
        const auto path = cpu.target().cost_model.integer_operation;
        if (options.optimize_for != OptimizationGoal::Speed || !options.register_allocation ||
            !path || !allows_slot_phis(function, module)) return false;
        const auto load = path(cpu, CostedIntegerOperation::Load,
                               {cpu.integer_register_bits(), false, {}, true});
        if (load.size() != 1 || cpu.instruction_cost(load.front()).issue <= 1) return false;
    }
    const UseLists uses(function);
    for (const auto& value : function.values) {
        for (const auto& argument : value.call_arguments)
            if (argument.cell) eligible[argument.cell->value] = false;
        if (value.kind != ValueKind::SlotAddress || !eligible[value.slot->value]) continue;
        const auto type = function.slots[value.slot->value].type;
        for (const auto& use : uses.uses(value.id)) {
            if (use.kind == UseKind::Operand && use.index == 0 && use.user) {
                const auto& op = function.values[use.user->value];
                if (!op.is_volatile_access &&
                    ((op.kind == ValueKind::PointerLoad && op.type == type) ||
                     (op.kind == ValueKind::PointerStore && function.values[op.operands[1].value].type == type)))
                    continue;
            }
            eligible[value.slot->value] = false;
            break;
        }
    }
    if (need_loop) {
        FunctionAnalysisManager analyses(function);
        std::vector<bool> repeated(eligible.size());
        for (const auto& value : function.values) {
            if (value.kind != ValueKind::SlotAddress || !eligible[value.slot->value]) continue;
            for (const auto& use : uses.uses(value.id)) {
                if (analyses.loops().innermost_loop(use.block)) {
                    repeated[value.slot->value] = true;
                    break;
                }
            }
        }
        eligible.swap(repeated);
    }
    std::unordered_set<std::uint32_t> removed;
    for (const auto& address : function.values) {
        if (address.kind != ValueKind::SlotAddress || !eligible[address.slot->value]) continue;
        function.slots[address.slot->value].address_taken = false;
        for (const auto& use : uses.uses(address.id)) {
            auto& op = function.values[use.user->value];
            op.kind = op.kind == ValueKind::PointerLoad ? ValueKind::Load : ValueKind::Store;
            op.slot = address.slot;
            op.operands.erase(op.operands.begin());
            op.memory_alignment = 0;
        }
        removed.insert(address.id.value);
    }
    remove_replaced_values(function, removed);
    return !removed.empty();
}

namespace {

void propagate_phi_scc_copies(ManagedFunction& function) {
    const auto count = function.values.size();
    std::vector<int> index(count, -1);
    std::vector<int> low_link(count, -1);
    std::vector<bool> on_stack(count);
    std::vector<ValueId> stack;
    std::vector<std::vector<ValueId>> components;
    int next_index{};
    std::function<void(ValueId)> visit = [&](ValueId id) {
        index[id.value] = next_index;
        low_link[id.value] = next_index++;
        stack.push_back(id);
        on_stack[id.value] = true;
        for (const auto& incoming : function.values[id.value].incoming) {
            const auto source = incoming.value;
            if (source.value >= count ||
                function.values[source.value].kind != ValueKind::Phi) {
                continue;
            }
            if (index[source.value] == -1) {
                visit(source);
                low_link[id.value] = std::min(low_link[id.value],
                                              low_link[source.value]);
            } else if (on_stack[source.value]) {
                low_link[id.value] = std::min(low_link[id.value],
                                              index[source.value]);
            }
        }
        if (low_link[id.value] != index[id.value]) return;
        std::vector<ValueId> component;
        while (!stack.empty()) {
            const auto member = stack.back();
            stack.pop_back();
            on_stack[member.value] = false;
            component.push_back(member);
            if (member == id) break;
        }
        components.push_back(std::move(component));
    };
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::Phi && index[value.id.value] == -1) {
            visit(value.id);
        }
    }

    std::unordered_set<std::uint32_t> removed;
    ValueReplacements replacements;
    for (const auto& component : components) {
        std::unordered_set<std::uint32_t> members;
        for (const auto id : component) members.insert(id.value);
        std::optional<ValueId> replacement;
        bool compatible = true;
        for (const auto id : component) {
            auto& phi = function.values[id.value];
            replacements.rewrite(phi);
            for (const auto& incoming : phi.incoming) {
                if (members.contains(incoming.value.value)) continue;
                if (!replacement) replacement = incoming.value;
                else if (*replacement != incoming.value) {
                    compatible = false;
                    break;
                }
            }
            if (!compatible) break;
        }
        if (!compatible || !replacement ||
            function.values[replacement->value].type !=
                function.values[component.front().value].type) {
            continue;
        }
        for (const auto id : component) {
            replacements.add(id, *replacement);
            removed.insert(id.value);
        }
    }
    replacements.apply(function);
    remove_replaced_values(function, removed);
}

} // namespace

// Bits that pass through a type of the other register bank, as a union's
// members do, need no moves there and back, and a vector that returns to its
// type is the same one.
bool uncross_cast(ManagedValue& value, const ManagedFunction& function, const hir::Module& module) {
    if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret) return false;
    const bool floating = floating_type(module, value.type);
    const bool vector = vector_type(module, value.type);
    bool crossed = false;
    for (auto source = value.operands.front();;) {
        const auto& step = function.values[source.value];
        if (floating_type(module, step.type) != floating) {
            crossed = true;
        } else if (crossed || (vector && step.type == value.type && source != value.operands.front())) {
            value.operands.front() = source;
            return true;
        }
        if (step.kind != ValueKind::Cast || step.cast != CastOperation::Reinterpret) return false;
        source = step.operands.front();
    }
}

namespace {

void fold_cast_operand(ManagedValue& value, const ManagedFunction& function,
                       const hir::Module& module) {
    if (value.kind != ValueKind::Cast || value.operands.size() != 1) return;
    const auto& input = function.values[value.operands.front().value];
    if (input.kind == ValueKind::ConstantInteger && integer_type(module, value.type)) {
        fold_literal_cast(value, module, value.cast, input);
    } else {
        (void)uncross_cast(value, function, module);
    }
}

} // namespace

void propagate_trivial_copies(ManagedFunction& function, const hir::Module& module) {
    // Nested control flow often creates a cycle of pass-through phis around
    // one invariant value. No member is locally trivial, but the SCC as a
    // whole is when it has exactly one incoming value from outside. Collapse
    // those cycles before the ordinary one-phi copy rules.
    propagate_phi_scc_copies(function);
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed;
    for (auto& value : function.values) {
        replacements.rewrite(value);
        // A forwarded phi can expose a literal even after the last CCP round.
        fold_cast_operand(value, function, module);
        std::optional<ValueId> replacement;
        if (value.kind == ValueKind::Phi && !value.incoming.empty()) {
            std::optional<ValueId> candidate;
            bool compatible = true;
            for (const auto& incoming : value.incoming) {
                // A recurrence with no update (`x = phi(initial, x)`) is a
                // forwarding phi. Ignoring the self edge exposes `initial`
                // to nested-loop and induction optimizations.
                if (incoming.value == value.id) continue;
                if (!candidate) candidate = incoming.value;
                else if (*candidate != incoming.value) {
                    compatible = false;
                    break;
                }
            }
            if (compatible && candidate) {
                replacement = *candidate;
            }
        } else if (value.kind == ValueKind::Cast &&
                   value.cast == CastOperation::Reinterpret &&
                   value.operands.size() == 1 &&
                   function.values[value.operands.front().value].type ==
                       value.type) {
            replacement = value.operands.front();
        } else if (value.kind == ValueKind::Select && value.operands.size() == 3) {
            // An undefined arm may be the other one.
            const auto undefined = [&](ValueId id) { return function.values[id.value].kind == ValueKind::Undefined; };
            if (value.operands[1] == value.operands[2] || undefined(value.operands[2])) replacement = value.operands[1];
            else if (undefined(value.operands[1])) replacement = value.operands[2];
        }
        if (!replacement) continue;
        replacements.add(value.id, *replacement);
        removed.insert(value.id.value);
    }
    replacements.apply(function);
    remove_replaced_values(function, removed);
}

void factor_common_select_addends(ManagedFunction& function) {
    // Canonicalize
    //   select(c, common + a, common + b)
    // into
    //   common + select(c, a, b).
    // Besides removing duplicated work, this exposes the ordinary additive
    // reduction shape to the loop vectorizer. Integer addition is modular;
    // floating selection still performs exactly one addition on the chosen
    // arm, so the rewrite does not reassociate arithmetic.
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size();
             ++position) {
            const auto selected_id = block.values[position];
            const auto selected = function.values[selected_id.value];
            if (selected.kind != ValueKind::Select ||
                selected.operands.size() != 3) {
                continue;
            }
            const auto truth_id = selected.operands[1];
            const auto falsity_id = selected.operands[2];
            const auto truth = function.values[truth_id.value];
            const auto falsity = function.values[falsity_id.value];
            if (truth.kind != ValueKind::Binary ||
                falsity.kind != ValueKind::Binary ||
                truth.binary != BinaryOperation::Add ||
                falsity.binary != BinaryOperation::Add ||
                truth.operands.size() != 2 ||
                falsity.operands.size() != 2 ||
                truth.type != selected.type ||
                falsity.type != selected.type) {
                continue;
            }
            std::optional<ValueId> common;
            ValueId truth_term{};
            ValueId falsity_term{};
            for (unsigned truth_index = 0; truth_index < 2 && !common;
                 ++truth_index) {
                for (unsigned falsity_index = 0;
                     falsity_index < 2 && !common; ++falsity_index) {
                    if (truth.operands[truth_index] !=
                        falsity.operands[falsity_index]) {
                        continue;
                    }
                    common = truth.operands[truth_index];
                    truth_term = truth.operands[1U - truth_index];
                    falsity_term = falsity.operands[1U - falsity_index];
                }
            }
            if (!common) continue;

            ManagedValue terms;
            terms.id = {static_cast<std::uint32_t>(function.values.size())};
            terms.location = selected.location;
            terms.inline_site = selected.inline_site;
            terms.type = selected.type;
            terms.kind = ValueKind::Select;
            terms.operands = {
                selected.operands[0], truth_term, falsity_term};
            const auto terms_id = terms.id;
            function.values.push_back(std::move(terms));

            auto& replacement = function.values[selected_id.value];
            replacement.kind = ValueKind::Binary;
            replacement.binary = BinaryOperation::Add;
            replacement.operands = {*common, terms_id};
            replacement.incoming.clear();
            block.values.insert(
                block.values.begin() +
                    static_cast<std::ptrdiff_t>(position),
                terms_id);
            ++position;
        }
    }
}

// Appends an operation to the block and its effect chain.
ValueId append_effectful_value(ManagedFunction& function, BlockId block_id, ManagedValue prototype) {
    prototype.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
    ManagedEffect output;
    output.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
    output.location = prototype.location;
    output.kind = EffectKind::Operation;
    output.input = function.blocks[block_id.value].terminator.effect;
    output.operation = prototype.id;
    prototype.effect_input = output.input;
    prototype.effect_output = output.id;
    auto& block = function.blocks[block_id.value];
    block.values.push_back(prototype.id);
    block.terminator.effect = output.id;
    for (const auto successor : block.terminator.successors) {
        auto& merge = function.effects[function.blocks[successor.value].effect.value];
        for (auto& incoming : merge.incoming) {
            if (incoming.predecessor == block_id) incoming.effect = output.id;
        }
    }
    const auto id = prototype.id;
    function.values.push_back(std::move(prototype));
    function.effects.push_back(std::move(output));
    return id;
}

void remove_dead_values(ManagedFunction& function,
                        const hir::Module& hir_module,
                        const floating::Environment& environment) {
    eliminate_dead_values(function, hir_module, environment);
}

} // namespace cross::mir
