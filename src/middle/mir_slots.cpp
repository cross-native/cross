// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_slots.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

// An indirect edge cannot carry phi copies. A local target reached
// only through a single dispatch, or through none, never needs any.
bool allows_slot_phis(const ManagedFunction& function, const hir::Module& module) {
    return std::ranges::none_of(function.labels, [&](const ManagedLabel& label) {
        const auto& source = module.label(label.label);
        if (!computed_goto_target(source)) return false;
        const auto& preds = function.blocks[label.block.value].predecessors;
        return label.external || source.is_global || label.block == function.entry ||
            (preds.size() != 1 && std::ranges::any_of(preds, [&](BlockId from) {
                return function.blocks[from.value].terminator.kind == TerminatorKind::IndirectBranch;
            }));
    });
}

bool optimizable_slot(const ManagedFunction& function, SlotId slot) {
    const auto& value = function.slots[slot.value];
    return !value.is_volatile && !value.physical_location &&
           !value.address_taken;
}

std::vector<bool> mir_reachable_blocks(const ManagedFunction& function) {
    std::vector<bool> reachable(function.blocks.size());
    std::vector<BlockId> pending{function.entry};
    while (!pending.empty()) {
        const auto block = pending.back();
        pending.pop_back();
        if (block.value >= reachable.size() || reachable[block.value]) {
            continue;
        }
        reachable[block.value] = true;
        for (const auto successor :
             function.blocks[block.value].terminator.successors) {
            pending.push_back(successor);
        }
    }
    return reachable;
}

namespace {

// Scalar slot promotion visits each slot's own loads, stores, and lifetime
// markers rather than the whole function, and defers phi insertion, use
// replacement, and value removal to one pass after every slot is decided.
class ScalarSlotPromotion {
public:
    ScalarSlotPromotion(ManagedFunction& function, const hir::Module& hir_module,
                        std::span<const SlotId> vector_cells)
        : function_(function), reachable_(mir_reachable_blocks(function)),
          region_index_(function.blocks.size()), occurrences_(function.slots.size()), candidates_(function.slots.size()),
          inserted_phis_(function.blocks.size()), variables_(function.slots.size()) {
        for (std::uint32_t index = 0; index < function.debug_variables.size(); ++index) {
            if (const auto slot = function.debug_variables[index].slot)
                variables_[slot->value] = DebugVariableId{index};
        }
        const bool entered_by_address = !allows_slot_phis(function, hir_module);
        for (std::uint32_t index = 0; index < function.slots.size(); ++index) {
            candidates_[index] = !entered_by_address &&
                (promotable_scalar_slot(function.slots[index], hir_module) ||
                 std::ranges::binary_search(vector_cells, index, {}, &SlotId::value)) &&
                !function.slots[index].live_on_return;
        }
        for (const auto& value : function.values) {
            if (value.slot && value.kind != ValueKind::Load &&
                value.kind != ValueKind::Store &&
                value.kind != ValueKind::LifetimeStart &&
                value.kind != ValueKind::LifetimeEnd) {
                candidates_[value.slot->value] = false;
            }
            if (value.kind == ValueKind::Call)
                for (const auto& argument : value.call_arguments)
                    if (argument.cell) candidates_[argument.cell->value] = false;
        }
        for (const auto& block : function.blocks) {
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (!value.slot || !candidates_[value.slot->value]) continue;
                auto& groups = occurrences_[value.slot->value];
                if (groups.empty() || groups.back().first != block.id.value)
                    groups.push_back({block.id.value, {}});
                groups.back().second.push_back(id);
            }
        }
    }

    // Returns the promoted slots.
    std::vector<bool> run() {
        std::vector<bool> promoted(function_.slots.size());
        for (std::uint32_t index = 0; index < function_.slots.size(); ++index)
            promoted[index] = candidates_[index] && promote(SlotId{index});
        // Each promotion put its phi first in the block, so the last slot's
        // phi leads.
        for (auto& block : function_.blocks) {
            auto& phis = inserted_phis_[block.id.value];
            if (phis.empty()) continue;
            block.values.insert(block.values.begin(), phis.rbegin(), phis.rend());
        }
        if (!undefined_.empty()) {
            auto& values = function_.blocks[function_.entry.value].values;
            const auto start = std::ranges::find_if(values, [&](ValueId id) {
                const auto kind = function_.values[id.value].kind;
                return kind != ValueKind::Phi && kind != ValueKind::Parameter;
            });
            values.insert(start, undefined_.begin(), undefined_.end());
        }
        bind_variables();
        replacements_.apply(function_);
        remove_effectful_values(function_, removed_);
        return promoted;
    }

private:
    using Group = std::pair<std::uint32_t, std::vector<ValueId>>;

    // A promoted variable's value from the access at `at` on, or from the
    // start of `block` without one.
    struct PendingBinding {
        DebugVariableId variable;
        std::optional<ValueId> value;
        BlockId block;
        std::optional<ValueId> at;
    };

    // Each binding follows the values before its access that remain.
    void bind_variables() {
        if (bindings_.empty()) return;
        std::unordered_map<std::uint32_t, std::uint32_t> positions;
        for (const auto& block : function_.blocks) {
            for (std::uint32_t index = 0; index < block.values.size(); ++index)
                positions.emplace(block.values[index].value, index);
        }
        for (const auto& pending : bindings_) {
            DebugBinding binding{pending.variable,
                                 pending.value ? std::optional{replacements_.resolve(*pending.value)}
                                               : std::nullopt,
                                 pending.block, {}, {}};
            const auto& values = function_.blocks[pending.block.value].values;
            std::size_t next = 0;
            if (pending.at) {
                const auto at = positions.at(pending.at->value);
                for (auto index = at; index-- > 0 && binding.after.size() < 4;) {
                    if (!removed_.contains(values[index].value))
                        binding.after.push_back(values[index]);
                }
                next = at + 1;
            }
            for (auto index = next; index < values.size() && binding.before.size() < 4; ++index) {
                const auto id = values[index];
                if (!removed_.contains(id.value) && function_.values[id.value].kind != ValueKind::Phi)
                    binding.before.push_back(id);
            }
            function_.debug_bindings.push_back(std::move(binding));
        }
    }

    // Definite assignment is a forward intersection problem. Reachable
    // non-entry blocks start at the lattice top so initialized loop-carried
    // cells converge to true instead of being rejected on the first round.
    void definitely_assigned(const std::vector<BlockId>& region,
                             const std::vector<const Group*>& by_block,
                             std::vector<bool>& assigned_in,
                             std::vector<bool>& assigned_out) const {
        const auto count = region.size();
        assigned_in.assign(count, true);
        assigned_out.assign(count, true);
        for (std::size_t index = 0; index < count; ++index) {
            if (!reachable_[region[index].value]) {
                assigned_in[index] = false;
                assigned_out[index] = false;
            }
        }

        const auto transfer = [&](std::size_t block, bool assigned) {
            if (!by_block[block]) return assigned;
            for (const auto id : by_block[block]->second) {
                const auto& value = function_.values[id.value];
                if (value.kind == ValueKind::Store) assigned = true;
                else if (value.kind == ValueKind::LifetimeStart ||
                         value.kind == ValueKind::LifetimeEnd) {
                    assigned = false;
                }
            }
            return assigned;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t index = 0; index < count; ++index) {
                const auto& block = function_.blocks[region[index].value];
                if (!reachable_[block.id.value]) continue;
                bool next_in = false;
                if (block.id != function_.entry && !block.predecessors.empty()) {
                    next_in = std::all_of(
                        block.predecessors.begin(), block.predecessors.end(),
                        [&](BlockId predecessor) {
                            return predecessor.value < region_index_.size() &&
                                   region_index_[predecessor.value] < count &&
                                   region[region_index_[predecessor.value]] == predecessor &&
                                   assigned_out[region_index_[predecessor.value]];
                        });
                }
                const auto next_out = transfer(index, next_in);
                if (assigned_in[index] != next_in ||
                    assigned_out[index] != next_out) {
                    assigned_in[index] = next_in;
                    assigned_out[index] = next_out;
                    changed = true;
                }
            }
        }
    }

    bool promote(SlotId slot) {
        const auto& groups = occurrences_[slot.value];
        // With stores in one block, a definitely assigned edge must leave
        // that block or one it dominates. Other accesses enter unassigned.
        std::optional<BlockId> store;
        bool multiple = false;
        for (const auto& [block, values] : groups) {
            if (!reachable_[block]) return false;
            if (std::any_of(values.begin(), values.end(), [&](ValueId id) {
                    return function_.values[id.value].kind == ValueKind::Store;
                })) {
                multiple = store.has_value();
                store = BlockId{block};
                if (multiple) break;
            }
        }
        // If every block starts by defining the slot or its lifetime,
        // no load can observe an incoming value. Debug locations can
        // still need a binding at an otherwise unread join.
        const bool local = !variables_[slot.value] && std::ranges::none_of(groups, [&](const Group& group) {
            return function_.values[group.second.front().value].kind == ValueKind::Load;
        });
        std::vector<BlockId> region;
        if (local) {
            for (const auto& group : groups) region.push_back(BlockId{group.first});
        } else if (multiple) {
            // An assignment can reach only successors of a store, up to
            // the next lifetime boundary. Other blocks enter unassigned.
            std::unordered_set<std::uint32_t> kills;
            const auto add = [&](BlockId block) {
                auto& index = region_index_[block.value];
                if (index < region.size() && region[index] == block) return;
                index = region.size();
                region.push_back(block);
            };
            for (const auto& [block, values] : groups) {
                for (auto it = values.rbegin(); it != values.rend(); ++it) {
                    const auto kind = function_.values[it->value].kind;
                    if (kind == ValueKind::Load) continue;
                    if (kind == ValueKind::Store) add(BlockId{block});
                    else kills.insert(block);
                    break;
                }
            }
            for (std::size_t i = 0; i < region.size(); ++i) {
                if (kills.contains(region[i].value)) continue;
                for (const auto next : function_.blocks[region[i].value].terminator.successors)
                    add(next);
            }
            for (const auto& group : groups) add(BlockId{group.first});
            std::sort(region.begin(), region.end(), [](BlockId a, BlockId b) { return a.value < b.value; });
        } else {
            if (store) {
                if (!dominance_) dominance_.emplace(function_);
                region.push_back(*store);
                for (std::size_t i = 0; i < region.size(); ++i) {
                    const auto& children = dominance_->children(region[i]);
                    region.insert(region.end(), children.begin(), children.end());
                }
            }
            for (const auto& group : groups) region.push_back(BlockId{group.first});
            std::sort(region.begin(), region.end(), [](BlockId a, BlockId b) { return a.value < b.value; });
            region.erase(std::unique(region.begin(), region.end()), region.end());
        }
        for (std::size_t i = 0; i < region.size(); ++i) region_index_[region[i].value] = i;
        std::vector<const Group*> by_block(region.size());
        for (const auto& group : groups) by_block[region_index_[group.first]] = &group;

        std::vector<bool> assigned_in;
        std::vector<bool> assigned_out;
        if (local) assigned_in.resize(region.size());
        else definitely_assigned(region, by_block, assigned_in, assigned_out);
        // Keep the usual phi placement for assigned paths. Where a load
        // can also see an indeterminate value, include the paths from
        // conditional stores outside the ordinary dominance region.
        auto live_in = std::move(assigned_in);
        std::vector<BlockId> pending;
        const auto require_input = [&](BlockId block) {
            const auto i = region_index_[block.value];
            if (live_in[i] || block == function_.entry ||
                (by_block[i] && function_.values[by_block[i]->second.front().value].kind != ValueKind::Load))
                return;
            live_in[i] = true;
            pending.push_back(block);
        };
        for (const auto& [block, values] : groups) {
            if (!reachable_[block]) return false;
            if (store) require_input(BlockId{block});
        }
        // With a sparse multiway choice of constants, keeping the
        // selected literal live across the join can cost more edge
        // transfers than the few loads it replaces. This does not
        // apply to a merge write, which defines a computed value.
        if (multiple && !pending.empty()) {
            unsigned stores = 0, loads = 0;
            bool literals = true;
            for (const auto& group : groups) {
                for (const auto id : group.second) {
                    const auto& op = function_.values[id.value];
                    if (op.kind == ValueKind::Load) ++loads;
                    if (op.kind != ValueKind::Store) continue;
                    ++stores;
                    auto input = op.operands.front();
                    while (function_.values[input.value].kind == ValueKind::Cast)
                        input = function_.values[input.value].operands.front();
                    literals &= function_.values[input.value].kind == ValueKind::ConstantInteger;
                }
            }
            if (literals && stores > loads && stores > 2) return false;
        }
        for (std::size_t i = 0; i < pending.size(); ++i) {
            for (auto pred : function_.blocks[pending[i].value].predecessors) {
                if (!reachable_[pred.value]) return false;
                auto& index = region_index_[pred.value];
                if (index >= region.size() || region[index] != pred) {
                    index = region.size();
                    region.push_back(pred);
                    by_block.push_back(nullptr);
                    live_in.push_back(false);
                }
                require_input(pred);
            }
        }
        const auto count = region.size();

        // A block's incoming value matters only where a load can read it.
        std::vector<bool> read(count);
        std::vector<std::size_t> reading;
        const auto reads = [&](std::size_t index) {
            if (read[index]) return;
            read[index] = true;
            reading.push_back(index);
        };
        for (std::size_t index = 0; index < count; ++index)
            if (by_block[index] && function_.values[by_block[index]->second.front().value].kind == ValueKind::Load)
                reads(index);
        while (!reading.empty()) {
            const auto block = region[reading.back()];
            reading.pop_back();
            for (const auto pred : function_.blocks[block.value].predecessors) {
                const auto index = region_index_[pred.value];
                if (index < count && region[index] == pred && !by_block[index]) reads(index);
            }
        }

        struct ReachingValue {
            bool resolved{};
            std::optional<ValueId> value;
        };
        std::vector<ReachingValue> entry(count);
        std::vector<ReachingValue> outgoing(count);

        std::vector<std::pair<BlockId, ValueId>> phi_blocks;
        std::vector<BlockId> unread_joins;
        const auto first_phi = function_.values.size();
        for (std::size_t index = 0; index < count; ++index) {
            const auto& block = function_.blocks[region[index].value];
            if (!reachable_[block.id.value]) continue;
            if (!live_in[index] || block.id == function_.entry || block.predecessors.empty()) {
                entry[index].resolved = true;
                continue;
            }
            if (block.predecessors.size() <= 1) continue;
            if (!read[index]) {
                entry[index].resolved = true;
                unread_joins.push_back(block.id);
                continue;
            }
            ManagedValue phi;
            phi.id = {static_cast<std::uint32_t>(function_.values.size())};
            phi.location = block.location;
            phi.type = function_.slots[slot.value].type;
            phi.kind = ValueKind::Phi;
            function_.values.push_back(std::move(phi));
            entry[index] = {true, function_.values.back().id};
            phi_blocks.emplace_back(block.id, function_.values.back().id);
        }
        const auto discard_phis = [&] { function_.values.resize(first_phi); };

        const auto simulate = [&](std::size_t block, std::optional<ValueId> current) {
            if (!by_block[block]) return current;
            for (const auto id : by_block[block]->second) {
                const auto& value = function_.values[id.value];
                if (value.kind == ValueKind::Store) {
                    current = value.operands.front();
                } else if (value.kind == ValueKind::LifetimeStart ||
                           value.kind == ValueKind::LifetimeEnd) {
                    current.reset();
                }
            }
            return current;
        };
        for (bool progress = true; progress;) {
            progress = false;
            for (std::size_t index = 0; index < count; ++index) {
                const auto& block = function_.blocks[region[index].value];
                if (!reachable_[block.id.value] || outgoing[index].resolved) {
                    continue;
                }
                auto& block_entry = entry[index];
                if (!block_entry.resolved) {
                    if (block.predecessors.size() != 1) continue;
                    const auto predecessor = block.predecessors.front();
                    if (!outgoing[region_index_[predecessor.value]].resolved) continue;
                    block_entry = outgoing[region_index_[predecessor.value]];
                }
                outgoing[index] = {true, simulate(index, block_entry.value)};
                progress = true;
            }
        }
        for (std::size_t index = 0; index < count; ++index) {
            if (reachable_[region[index].value] && !outgoing[index].resolved) {
                discard_phis();
                return false;
            }
        }
        std::optional<ValueId> undefined;
        const auto reaching = [&](std::optional<ValueId> current) {
            if (current) return *current;
            if (!undefined) {
                ManagedValue value;
                value.id = {static_cast<std::uint32_t>(function_.values.size())};
                value.location = function_.slots[slot.value].location;
                value.type = function_.slots[slot.value].type;
                value.kind = ValueKind::Undefined;
                undefined = value.id;
                function_.values.push_back(std::move(value));
                undefined_.push_back(*undefined);
            }
            return *undefined;
        };
        for (const auto& [block, id] : phi_blocks) {
            for (const auto pred : function_.blocks[block.value].predecessors) {
                const auto incoming = reaching(outgoing[region_index_[pred.value]].value);
                function_.values[id.value].incoming.push_back({pred, incoming});
            }
        }
        for (const auto& [block, id] : phi_blocks)
            inserted_phis_[block.value].push_back(id);

        std::vector<std::uint32_t> removed;
        std::vector<PendingBinding> bindings;
        const auto variable = variables_[slot.value];
        if (variable) {
            for (const auto& [block, id] : phi_blocks)
                bindings.push_back({*variable, id, block, {}});
            for (const auto block : unread_joins)
                bindings.push_back({*variable, {}, block, {}});
        }
        for (const auto& [block, values] : groups) {
            auto current = entry[region_index_[block]].value;
            for (const auto id : values) {
                const auto& value = function_.values[id.value];
                if (value.kind == ValueKind::Load) {
                    replacements_.add(id, reaching(current));
                } else if (value.kind == ValueKind::Store) {
                    current = replacements_.resolve(value.operands.front());
                    if (variable) bindings.push_back({*variable, current, {block}, id});
                } else {
                    current.reset();
                    // A variable starts without a value; after its lifetime
                    // it keeps its last one.
                    if (variable && value.kind == ValueKind::LifetimeStart)
                        bindings.push_back({*variable, {}, {block}, id});
                }
                removed.push_back(id.value);
            }
        }
        removed_.insert(removed.begin(), removed.end());
        bindings_.insert(bindings_.end(), bindings.begin(), bindings.end());
        return true;
    }

    ManagedFunction& function_;
    std::vector<bool> reachable_;
    std::vector<std::size_t> region_index_;
    std::optional<DominatorTree> dominance_;
    std::vector<ValueId> undefined_;
    std::vector<std::vector<Group>> occurrences_;
    std::vector<bool> candidates_;
    std::vector<std::vector<ValueId>> inserted_phis_;
    ValueReplacements replacements_;
    std::unordered_set<std::uint32_t> removed_;
    // The variable of each slot that -g describes, and the bindings of the
    // promoted ones.
    std::vector<std::optional<DebugVariableId>> variables_;
    std::vector<PendingBinding> bindings_;
};

void compact_promoted_slots(ManagedFunction& function,
                            const std::vector<bool>& promoted) {
    std::vector<bool> referenced(function.slots.size());
    for (const auto& value : function.values) {
        if (value.slot) referenced[value.slot->value] = true;
        for (const auto& argument : value.call_arguments) {
            if (argument.cell) referenced[argument.cell->value] = true;
        }
    }
    std::vector<std::optional<SlotId>> remap(function.slots.size());
    std::vector<ManagedSlot> slots;
    slots.reserve(function.slots.size());
    for (std::size_t index = 0; index < function.slots.size(); ++index) {
        if (index < promoted.size() && promoted[index] &&
            !referenced[index]) {
            continue;
        }
        const SlotId replacement{
            static_cast<std::uint32_t>(slots.size())};
        remap[index] = replacement;
        auto value = std::move(function.slots[index]);
        value.id = replacement;
        slots.push_back(std::move(value));
    }
    for (auto& value : function.values) {
        if (value.slot) value.slot = *remap[value.slot->value];
        for (auto& argument : value.call_arguments) {
            if (argument.cell) {
                argument.cell = *remap[argument.cell->value];
            }
        }
    }
    function.slots = std::move(slots);
    remap_debug_slots(function, remap);
}

} // namespace

// Recover additional cells in leaves. Otherwise the promoted values
// may need extra saves, even on paths that never touch the cells.
bool allows_local_sra(const ManagedFunction& function, const hir::Module& module) {
    return allows_slot_phis(function, module) &&
        std::ranges::none_of(function.values, [](const ManagedValue& value) {
            return value.kind == ValueKind::Call;
        });
}

void promote_scalar_slots(ManagedFunction& function, const hir::Module& hir_module,
                          std::span<const SlotId> vector_cells) {
    const auto promoted = ScalarSlotPromotion(function, hir_module, vector_cells).run();
    if (std::any_of(promoted.begin(), promoted.end(),
                    [](bool value) { return value; })) {
        compact_promoted_slots(function, promoted);
    }
}

namespace {

// Gives each local whose alignment `stack` does not provide an address of
// its own: its slot grows by the difference, the entry rounds the slot's
// address up once, and every access goes through that address, so the frame
// keeps the stack's alignment. A slot that a call's result fills or that a
// parameter or a cell argument passes keeps its alignment.
void round_function_slots(ManagedFunction& function, hir::Module& hir_module,
                          const TargetInfo& target, unsigned stack) {
    std::vector<unsigned> rounding(function.slots.size());
    bool any = false;
    for (const auto& slot : function.slots) {
        const auto alignment = std::max(
            {storage_alignment(hir_module, slot.type, target),
             static_cast<unsigned>(
                 hir::natural_alignment(hir_module, slot.type, target).value_or(1)),
             slot.minimum_alignment});
        if (alignment > stack && !slot.rounded_alignment && !slot.physical_location &&
            !slot.result && !slot.is_volatile && !slot.live_on_return) {
            rounding[slot.id.value] = alignment;
            any = true;
        }
    }
    if (!any) return;
    // A slot that a call's result fills, that a cell argument passes, that
    // holds an incoming value, or whose value a return passes stays for the
    // target to place at that interface, where it keeps the frame
    // realigned; the other slots of such a function then need no rounding.
    bool interface = false;
    const auto keep = [&](SlotId slot) { interface |= rounding[slot.value] != 0; };
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            for (const auto& argument : value.call_arguments)
                if (argument.cell) keep(*argument.cell);
            if (!value.slot) continue;
            switch (value.kind) {
            case ValueKind::SlotAddress:
            case ValueKind::LifetimeStart:
            case ValueKind::LifetimeEnd:
            case ValueKind::Load: break;
            case ValueKind::Store:
                if (function.values[value.operands.front().value].kind == ValueKind::Parameter)
                    keep(*value.slot);
                break;
            default: keep(*value.slot);
            }
        }
        const auto& terminator = block.terminator;
        if (terminator.kind != TerminatorKind::Return || !terminator.value) continue;
        const auto& value = function.values[terminator.value->value];
        if ((value.kind == ValueKind::SlotAddress || value.kind == ValueKind::Load) && value.slot)
            keep(*value.slot);
    }
    if (interface) return;
    const auto uptr = *hir_module.builtin(BuiltinType::Uptr);
    const auto width_mask = hir_module.address_bits >= 64
        ? ~std::uint64_t{0}
        : (std::uint64_t{1} << hir_module.address_bits) - 1U;
    // Each slot's address is rounded where it is first needed: before its
    // first access in the block that dominates them all, or at that block's
    // end, so that it lives no longer than its uses.
    const DominatorTree dominators(function);
    std::vector<std::optional<std::pair<std::uint32_t, std::size_t>>> place(function.slots.size());
    for (std::uint32_t block = 0; block < function.blocks.size(); ++block) {
        const auto& values = function.blocks[block].values;
        for (std::size_t position = 0; position < values.size(); ++position) {
            const auto& value = function.values[values[position].value];
            if (!value.slot || !rounding[value.slot->value] ||
                value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd)
                continue;
            auto& at = place[value.slot->value];
            const BlockId here{block};
            if (!dominators.reachable(here)) {
                at = {function.entry.value, 0};
            } else if (!at) {
                at = {block, position};
            } else if (at->first == block) {
                at->second = std::min(at->second, position);
            } else {
                auto common = BlockId{at->first};
                while (!dominators.dominates(common, here))
                    common = *dominators.immediate_dominator(common);
                if (common == here)
                    at = {block, position};
                else if (common.value != at->first)
                    at = {common.value, function.blocks[common.value].values.size()};
            }
        }
    }
    for (auto& at : place) {
        if (!at || at->first != function.entry.value) continue;
        const auto& values = function.blocks[at->first].values;
        const auto leading = static_cast<std::size_t>(
            std::find_if(values.begin(), values.end(), [&](ValueId id) {
                const auto kind = function.values[id.value].kind;
                return kind != ValueKind::Parameter && kind != ValueKind::VariadicState;
            }) - values.begin());
        at->second = std::max(at->second, leading);
    }
    // The rounded address of each slot, and the one that its stores use,
    // which a constant object's initialization writes through.
    std::unordered_map<std::uint32_t, std::pair<ValueId, ValueId>> rounded;
    std::unordered_set<std::uint32_t> starts;
    std::vector<std::tuple<std::uint32_t, std::size_t, std::vector<ValueId>>> insertions;
    for (std::uint32_t index = 0; index < function.slots.size(); ++index) {
        const auto alignment = rounding[index];
        if (!alignment) continue;
        auto& slot = function.slots[index];
        slot.rounded_alignment = alignment;
        slot.address_taken = true;
        if (!place[index]) continue;
        const auto pointer = hir_module.pointer_to(slot.type);
        std::vector<ValueId> added;
        const auto append = [&](ManagedValue value) {
            value.id = {static_cast<std::uint32_t>(function.values.size())};
            value.location = slot.location;
            added.push_back(value.id);
            function.values.push_back(std::move(value));
            return added.back();
        };
        const auto constant = [&](std::uint64_t bits) {
            ManagedValue value;
            value.type = uptr;
            make_integer_constant(value, UInt128{bits & width_mask});
            return append(std::move(value));
        };
        const auto operation = [&](ValueKind kind, hir::TypeId type,
                                   std::vector<ValueId> operands) {
            ManagedValue value;
            value.kind = kind;
            value.type = type;
            value.operands = std::move(operands);
            return append(std::move(value));
        };
        ManagedValue start;
        start.kind = ValueKind::SlotAddress;
        start.type = pointer;
        start.slot = SlotId{index};
        const auto address = append(std::move(start));
        starts.insert(address.value);
        const auto bits = operation(ValueKind::Cast, uptr, {address});
        function.values[bits.value].cast = CastOperation::Reinterpret;
        const auto sum = operation(ValueKind::Binary, uptr, {bits, constant(alignment - 1U)});
        const auto mask = constant(~std::uint64_t{alignment - 1U});
        const auto aligned = operation(ValueKind::Binary, uptr, {sum, mask});
        function.values[aligned.value].binary = BinaryOperation::BitAnd;
        const auto object = operation(ValueKind::Cast, pointer, {aligned});
        function.values[object.value].cast = CastOperation::Reinterpret;
        auto writable = object;
        if (hir_module.type(slot.type).is_const) {
            writable = operation(ValueKind::Cast,
                                 hir_module.pointer_to(hir_module.without_top_level_const(slot.type)),
                                 {object});
            function.values[writable.value].cast = CastOperation::Reinterpret;
        }
        rounded.emplace(index, std::pair{object, writable});
        insertions.emplace_back(place[index]->first, place[index]->second, std::move(added));
    }
    // Later positions first, so that earlier ones stay valid.
    std::sort(insertions.begin(), insertions.end(), [](const auto& left, const auto& right) {
        return std::get<1>(left) > std::get<1>(right);
    });
    for (const auto& [block, position, added] : insertions) {
        auto& values = function.blocks[block].values;
        values.insert(values.begin() + static_cast<std::ptrdiff_t>(position), added.begin(),
                      added.end());
    }
    if (rounded.empty()) return;
    // Accesses and addresses of the slot now use its rounded address.
    std::unordered_map<std::uint32_t, ValueId> replaced;
    for (auto& block : function.blocks) {
        std::erase_if(block.values, [&](ValueId id) {
            auto& value = function.values[id.value];
            if (!value.slot) return false;
            const auto found = rounded.find(value.slot->value);
            if (found == rounded.end()) return false;
            const auto [object, writable] = found->second;
            if (value.kind == ValueKind::SlotAddress) {
                if (starts.contains(id.value)) return false;
                replaced.emplace(id.value, object);
                return true;
            }
            if (value.kind == ValueKind::Load || value.kind == ValueKind::Store) {
                const bool store = value.kind == ValueKind::Store;
                value.kind = store ? ValueKind::PointerStore : ValueKind::PointerLoad;
                value.operands.insert(value.operands.begin(), store ? writable : object);
                value.memory_alignment = function.slots[value.slot->value].rounded_alignment;
                value.slot.reset();
            }
            return false;
        });
    }
    if (replaced.empty()) return;
    const auto map = [&](ValueId id) {
        const auto found = replaced.find(id.value);
        return found == replaced.end() ? id : found->second;
    };
    for (auto& value : function.values) {
        for (auto& operand : value.operands) operand = map(operand);
        for (auto& argument : value.call_arguments)
            if (argument.value) argument.value = map(*argument.value);
        for (auto& incoming : value.incoming) incoming.value = map(incoming.value);
    }
    for (auto& block : function.blocks)
        if (block.terminator.value) block.terminator.value = map(*block.terminator.value);
    compact_managed_values(function);
}

} // namespace

void round_overaligned_slots(ManagedModule& module, hir::Module& hir_module,
                             const Subtarget& subtarget) {
    const auto stack = std::max(1U, subtarget.abi_info().stack_alignment);
    for (auto& function : module.functions) {
        if (!hir_module.function(function.source).naked)
            round_function_slots(function, hir_module, subtarget.target(), stack);
    }
}

} // namespace cross::mir
