// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_motion.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_loop_builder.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

// GCC's code hoisting: a pure expression that every successor of a branch
// computes, from values the branch already has, moves into the branch
// block, where value numbering then shares it with the successors' copies
// and with the expressions they dominate. It already ran on every path
// through the branch, so nothing runs where the source did not run it.
// Divisions, operations that may raise a trapped floating exception, and
// what each use absorbs (shared_across_blocks) keep their place. Constant
// operands are copied with the expression. A moved value lives from the
// branch to its uses, so expressions move only while the values live into
// the successors fit the target's registers (the budget loop-invariant
// motion uses). Returns whether it moved any.
bool hoist_successor_expressions(ManagedFunction& function, const hir::Module& hir_module,
                                 const Subtarget& subtarget, const CompilerOptions& options) {
    if (function.blocks.size() < 3) return false;
    const auto& environment = options.floating_environment;
    const RegisterBudget budget(function, hir_module, subtarget, options);
    // Most functions have nothing to hoist and need neither.
    std::optional<BlockLiveness> liveness;
    std::optional<std::array<unsigned, 2>> pressure;
    const auto capacity = budget.capacity();
    std::vector<std::optional<BlockId>> defined(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) defined[id.value] = block.id;
    }
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    const auto constant = [&](ValueId id) {
        const auto kind = function.values[id.value].kind;
        return kind == ValueKind::ConstantInteger || kind == ValueKind::ConstantFloating;
    };
    const auto hoistable = [&](const ManagedValue& value) {
        switch (value.kind) {
        case ValueKind::Unary:
        case ValueKind::Cast:
        case ValueKind::Select:
        case ValueKind::IndexedAddress:
        case ValueKind::GlobalAddress:
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement:
        case ValueKind::Intrinsic:
        case ValueKind::MachineInstruction:
            break;
        case ValueKind::Binary:
            if (value.binary == BinaryOperation::SignedDivide ||
                value.binary == BinaryOperation::UnsignedDivide ||
                value.binary == BinaryOperation::SignedRemainder ||
                value.binary == BinaryOperation::UnsignedRemainder) {
                return false;
            }
            break;
        default: return false;
        }
        return !is_effectful_value(value) &&
               !traps_where_speculated(value, function, hir_module, environment) &&
               shared_across_blocks(function, hir_module, subtarget, value);
    };
    // Whether BRANCH tests the counter that VALUE steps. The old value dies
    // at the test, so a step before it would keep both.
    const auto steps_tested = [&](const ManagedValue& value, const ManagedBlock& branch) {
        if (value.kind != ValueKind::Binary || !branch.terminator.value ||
            (value.binary != BinaryOperation::Add && value.binary != BinaryOperation::Subtract)) return false;
        const auto counter = value.operands[0];
        return function.values[counter.value].kind == ValueKind::Phi && defined[counter.value] == branch.id &&
               std::ranges::count(function.values[branch.terminator.value->value].operands, counter) != 0;
    };
    // Whether `value` of block `at` reads only values the branch has.
    const auto ready = [&](const ManagedValue& value, BlockId at) {
        return std::all_of(value.operands.begin(), value.operands.end(), [&](ValueId operand) {
            return defined[operand.value] &&
                   (*defined[operand.value] != at || constant(operand));
        });
    };
    bool changed = false;
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        const auto successors = function.blocks[index].terminator.successors;
        if (successors.size() < 2 || function.blocks[index].terminator.kind ==
                                         TerminatorKind::IndirectBranch) {
            continue;
        }
        const BlockId branch{static_cast<std::uint32_t>(index)};
        if (std::any_of(successors.begin(), successors.end(), [&](BlockId successor) {
                const auto& block = function.blocks[successor.value];
                return successor == branch || labeled[successor.value] ||
                       block.predecessors.size() != 1 ||
                       std::count(successors.begin(), successors.end(), successor) != 1;
            })) {
            continue;
        }
        // The most values of each bank live at once into and in the
        // successors, where a moved value adds to them.
        pressure.reset();
        const auto measure = [&] {
            pressure.emplace();
            if (!liveness) liveness = block_liveness(function);
            const auto count = [&](const std::unordered_set<std::uint32_t>& live) {
                std::array<unsigned, 2> held{};
                for (const auto id : live) {
                    const auto units = budget.weight(ValueId{id});
                    for (unsigned bank = 0; bank < held.size(); ++bank) held[bank] += units[bank];
                }
                for (unsigned bank = 0; bank < held.size(); ++bank)
                    (*pressure)[bank] = std::max((*pressure)[bank], held[bank]);
            };
            count(liveness->live_out[index]);
            for (const auto successor : successors) {
                const auto& block = function.blocks[successor.value];
                auto live = liveness->live_out[successor.value];
                if (block.terminator.value) live.insert(block.terminator.value->value);
                count(live);
                for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
                    const auto& value = function.values[id->value];
                    live.erase(id->value);
                    if (value.kind == ValueKind::Phi) continue;
                    for (const auto operand : value.operands) live.insert(operand.value);
                    for (const auto& argument : value.call_arguments) {
                        if (argument.value) live.insert(argument.value->value);
                    }
                    count(live);
                }
            }
        };
        const auto first = successors.front();
        const auto candidates = function.blocks[first.value].values;
        for (const auto id : candidates) {
            const auto value = function.values[id.value];
            if (!hoistable(value) || !ready(value, first) || steps_tested(value, function.blocks[index])) continue;
            const auto key = redundant_expression_key(function, hir_module, value);
            if (!key) continue;
            const bool everywhere = std::all_of(
                successors.begin() + 1, successors.end(), [&](BlockId successor) {
                    const auto& others = function.blocks[successor.value].values;
                    return std::any_of(others.begin(), others.end(), [&](ValueId other) {
                        const auto& candidate = function.values[other.value];
                        return candidate.type == value.type && hoistable(candidate) && ready(candidate, successor) &&
                               redundant_expression_key(function, hir_module, candidate) == key;
                    });
                });
            if (!everywhere) continue;
            if (budget.modeled()) {
                if (!pressure) measure();
                auto& held = *pressure;
                const auto units = budget.weight(id);
                bool fits = true;
                for (unsigned bank = 0; bank < held.size(); ++bank) {
                    fits = fits && (!units[bank] || held[bank] + units[bank] <= capacity[bank]);
                }
                if (!fits) continue;
                for (unsigned bank = 0; bank < held.size(); ++bank) held[bank] += units[bank];
            }
            const auto append = [&](ManagedValue copy) {
                // This shared calculation precedes the branch. It no
                // longer executes either successor's statement.
                copy.location.moved = true;
                copy.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                const auto copied = copy.id;
                function.values.push_back(std::move(copy));
                function.blocks[index].values.push_back(copied);
                defined.push_back(branch);
                return copied;
            };
            auto copy = value;
            for (auto& operand : copy.operands) {
                if (*defined[operand.value] == first) operand = append(function.values[operand.value]);
            }
            append(std::move(copy));
            changed = true;
        }
    }
    return changed;
}

namespace {

// Whether a value that a store reads still fits the target's registers when
// it lives from a point of a block, before the value at position `from`, to
// the end of the block, as when the store leaves the block: RegisterBudget's
// colors less scratch hold the values live at each point that the block's
// innermost loop reads or defines (the others can wait outside the loop), a
// reinterpretation within a bank sharing its operand's register. A stored
// constant is formed again where the store lands.
class StoreValueRoom {
public:
    StoreValueRoom(const ManagedFunction& function, const hir::Module& module,
                   const Subtarget& subtarget, const CompilerOptions& options,
                   const LoopForest& forest)
        : function_(function), module_(module), forest_(forest),
          budget_(function, module, subtarget, options),
          capacity_(budget_.capacity()), extended_(function.blocks.size()) {}

    [[nodiscard]] bool fits(BlockId block, std::size_t from, ValueId stored) const {
        const auto kind = function_.values[stored.value].kind;
        if (!budget_.modeled() || kind == ValueKind::ConstantInteger ||
            kind == ValueKind::ConstantFloating) {
            return true;
        }
        const auto& owner = function_.blocks[block.value];
        std::unordered_set<std::uint32_t> alive;
        std::array<unsigned, 2> held{};
        const auto change = [&](std::uint32_t id, bool add) {
            const auto units = budget_.weight(ValueId{id});
            for (unsigned bank = 0; bank < held.size(); ++bank)
                held[bank] = add ? held[bank] + units[bank] : held[bank] - units[bank];
        };
        const auto* active = active_values(block);
        const auto read = [&](ValueId operand) {
            const auto holder = root(operand.value);
            if (active && !active->contains(holder)) return;
            if (alive.insert(holder).second) change(holder, true);
        };
        if (!liveness_) liveness_ = block_liveness(function_);
        if (block.value < liveness_->live_out.size()) {
            for (const auto id : liveness_->live_out[block.value]) read(ValueId{id});
        }
        for (const auto id : extended_[block.value]) read(ValueId{id});
        if (owner.terminator.value) read(*owner.terminator.value);
        const auto value = root(stored.value);
        if (alive.contains(value)) return true;
        auto peak = held;
        // Back to `from`, or to a later read of the value, before which it
        // is live already.
        for (auto at = owner.values.size(); at-- > from;) {
            const auto& other = function_.values[owner.values[at].value];
            const auto defined = root(other.id.value);
            if (alive.erase(defined) != 0) change(defined, false);
            if (other.kind != ValueKind::Phi) {
                for (const auto operand : other.operands) read(operand);
                for (const auto& argument : other.call_arguments)
                    if (argument.value) read(*argument.value);
            }
            if (alive.contains(value)) break;
            for (unsigned bank = 0; bank < peak.size(); ++bank)
                peak[bank] = std::max(peak[bank], held[bank]);
        }
        const auto units = budget_.weight(ValueId{value});
        for (unsigned bank = 0; bank < peak.size(); ++bank) {
            if (units[bank] != 0 && peak[bank] + units[bank] > capacity_[bank]) return false;
        }
        return true;
    }

    // The value now lives to the end of the block.
    void extend(BlockId block, ValueId stored) { extended_[block.value].insert(stored.value); }

private:
    // The values, by root, that the block's innermost loop reads or defines,
    // or nothing outside loops.
    const std::unordered_set<std::uint32_t>* active_values(BlockId block) const {
        const auto loop = forest_.innermost_loop(block);
        if (!loop) return nullptr;
        auto [found, added] = active_.try_emplace(*loop);
        if (added) {
            for (const auto member : forest_.loops()[*loop].blocks) {
                const auto& owner = function_.blocks[member];
                if (owner.terminator.value) found->second.insert(root(owner.terminator.value->value));
                for (const auto id : owner.values) {
                    const auto& value = function_.values[id.value];
                    found->second.insert(root(id.value));
                    for (const auto operand : value.operands) found->second.insert(root(operand.value));
                    for (const auto& argument : value.call_arguments)
                        if (argument.value) found->second.insert(root(argument.value->value));
                    for (const auto& incoming : value.incoming)
                        found->second.insert(root(incoming.value.value));
                }
            }
        }
        return &found->second;
    }

    std::uint32_t root(std::uint32_t id) const {
        for (;;) {
            const auto& value = function_.values[id];
            if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret) return id;
            const auto source = value.operands.front().value;
            if (floating_type(module_, value.type) !=
                    floating_type(module_, function_.values[source].type) ||
                budget_.weight(ValueId{id}) != budget_.weight(ValueId{source})) {
                return id;
            }
            id = source;
        }
    }

    const ManagedFunction& function_;
    const hir::Module& module_;
    const LoopForest& forest_;
    RegisterBudget budget_;
    mutable std::optional<BlockLiveness> liveness_;
    std::array<unsigned, 2> capacity_;
    std::vector<std::unordered_set<std::uint32_t>> extended_;
    mutable std::unordered_map<std::size_t, std::unordered_set<std::uint32_t>> active_;
};

} // namespace

// GCC's store sinking (tree-ssa-sink.cc), as partial dead-store
// elimination: a non-volatile store of a scalar or vector to a slot at a
// constant offset moves to the start of the one successor of its block from
// which its bytes may still be read, when that successor has no other
// predecessor and another successor leaves them unread. A path reads them
// when, before a store covers them, the slot's lifetime starts or ends, or
// the function returns, it reaches a load that may read them, a call that
// may (AccessAnalysis::call_may_read), any other effect, a patch value, or a
// floating operation that may raise a trap the environment enables; under
// -ftree-dse, a store that no path reads goes. A store moves only past
// operations that neither read its bytes nor may write them, including
// calls with a suitable contract, and only while its stored value fits
// the target's registers where it now lives longer (StoreValueRoom). Back
// edges, labeled blocks, and empty latches receive no stores; a function
// with an irreducible cycle or a returns_twice call keeps its stores. First,
// as GCC's sink_common_stores_to_bb, when every predecessor of a join
// branches only there and its last effect, past loads that cannot read its
// bytes, is such a store of the same type to the same bytes, one store of
// their values (a phi, unless they agree) at the start of the join replaces
// them, when it can then leave the join as above and their values fit the
// registers to the ends of their blocks. Returns whether a store moved or
// went.
bool sink_partially_dead_stores(ManagedFunction& function, const hir::Module& hir_module,
                                const Subtarget& subtarget, const CompilerOptions& options,
                                const GroupEffects* effects) {
    const auto count = function.blocks.size();
    if (std::any_of(function.values.begin(), function.values.end(), [&](const ManagedValue& value) {
            return value.kind == ValueKind::Call && value.callee &&
                   hir_module.function(*value.callee).returns_twice();
        })) {
        return false;
    }
    const DominatorTree dominators(function);
    if (!reducible_control_flow(function, dominators)) return false;
    const AccessAnalysis analysis(function, hir_module, subtarget.target(), effects);
    const auto load = [](ValueKind kind) {
        return kind == ValueKind::Load || kind == ValueKind::GlobalLoad ||
               kind == ValueKind::PointerLoad || kind == ValueKind::IndexedLoad;
    };
    const auto store = [](ValueKind kind) {
        return kind == ValueKind::Store || kind == ValueKind::GlobalStore ||
               kind == ValueKind::PointerStore;
    };
    std::vector<std::optional<MemoryAccess>> accesses(function.values.size());
    for (const auto& value : function.values) {
        if (load(value.kind) || store(value.kind)) accesses[value.id.value] = analysis.access(value);
    }
    // The bytes that the candidate stores write, and each candidate's.
    std::vector<MemoryAccess> locations;
    std::vector<std::optional<std::size_t>> location(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            const auto& access = accesses[id.value];
            if ((value.kind != ValueKind::Store && value.kind != ValueKind::PointerStore) ||
                !access || access->address.base != MemoryAddress::Base::Slot ||
                access->address.index) {
                continue;
            }
            const auto& slot = function.slots[access->address.id];
            const auto kind = hir_module.type(function.values[value.operands.back().value].type).kind;
            if (slot.live_on_return || slot.result || kind == hir::Type::Kind::Record ||
                kind == hir::Type::Kind::Array) {
                continue;
            }
            auto found = std::find(locations.begin(), locations.end(), *access);
            if (found == locations.end()) found = locations.insert(locations.end(), *access);
            location[id.value] = static_cast<std::size_t>(found - locations.begin());
        }
    }
    if (locations.empty()) return false;

    // What an operation does to the bytes of `at`: reads them, ends them (a
    // store covers them, or the slot's lifetime starts or ends), or neither.
    enum class Event : std::uint8_t { None, Read, End };
    const auto& environment = options.floating_environment;
    const auto event = [&](const ManagedValue& value, const MemoryAccess& at) {
        const auto& access = accesses[value.id.value];
        if (load(value.kind)) {
            return !access || analysis.may_read_written(at, *access) ? Event::Read : Event::None;
        }
        if (store(value.kind)) {
            const bool covers =
                access && access->address.base == MemoryAddress::Base::Slot &&
                access->address.id == at.address.id && !access->address.index &&
                access->address.offset <= at.address.offset &&
                access->address.offset + static_cast<std::int64_t>(access->size) >=
                    at.address.offset + static_cast<std::int64_t>(at.size);
            return covers ? Event::End : Event::None;
        }
        if ((value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) &&
            value.slot) {
            return value.slot->value == at.address.id ? Event::End : Event::None;
        }
        if (value.kind == ValueKind::Call) {
            return analysis.call_may_read(value, at) ? Event::Read : Event::None;
        }
        // Atomics, volatile accesses, machine instructions, and the other
        // effects may read anything, and a trap sees memory as it is.
        return is_effectful_value(value) || value.kind == ValueKind::PatchValue ||
                       traps_in_place(value, function, hir_module, environment)
                   ? Event::Read
                   : Event::None;
    };
    const auto ending = [](const ManagedTerminator& terminator) {
        switch (terminator.kind) {
        case TerminatorKind::Return: return terminator.in_memory ? Event::Read : Event::End;
        case TerminatorKind::Unreachable: return Event::End;
        case TerminatorKind::Trap: return Event::Read;
        default: return Event::None;
        }
    };
    // For each block, the locations that a path from its start may read,
    // 64 to a word. Moving a store later on its paths, or removing one that
    // no path reads, leaves these facts true for the other locations.
    const auto words = (locations.size() + 63) / 64;
    std::vector<std::uint64_t> reads(count * words), ends(count * words), live(count * words);
    for (const auto& block : function.blocks) {
        for (std::size_t word = 0; word < words; ++word) {
            const auto first = word * 64;
            const auto size = std::min<std::size_t>(64, locations.size() - first);
            auto open = size == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << size) - 1U;
            std::uint64_t read = 0;
            std::uint64_t end = 0;
            const auto decide = [&](const auto& classify) {
                for (auto bits = open; bits != 0; bits &= bits - 1U) {
                    const auto bit = static_cast<unsigned>(std::countr_zero(bits));
                    const auto happens = classify(locations[first + bit]);
                    if (happens == Event::Read) read |= std::uint64_t{1} << bit;
                    if (happens == Event::End) end |= std::uint64_t{1} << bit;
                }
                open &= ~(read | end);
            };
            for (const auto id : block.values) {
                if (open == 0) break;
                const auto& value = function.values[id.value];
                if (!is_effectful_value(value) && value.kind != ValueKind::PatchValue &&
                    !traps_in_place(value, function, hir_module, environment)) {
                    continue;
                }
                decide([&](const MemoryAccess& at) { return event(value, at); });
            }
            if (open != 0) decide([&](const MemoryAccess&) { return ending(block.terminator); });
            reads[block.id.value * words + word] = read;
            ends[block.id.value * words + word] = end;
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (auto block = count; block-- > 0;) {
            for (std::size_t word = 0; word < words; ++word) {
                std::uint64_t out = 0;
                for (const auto successor : function.blocks[block].terminator.successors)
                    out |= live[successor.value * words + word];
                const auto index = block * words + word;
                const auto in = reads[index] | (out & ~ends[index]);
                if (in != live[index]) {
                    live[index] = in;
                    changed = true;
                }
            }
        }
    }
    const auto live_into = [&](BlockId block, std::size_t index) {
        return ((live[block.value * words + index / 64] >> (index % 64)) & 1U) != 0;
    };

    const LoopForest forest(function, dominators);
    StoreValueRoom room(function, hir_module, subtarget, options, forest);
    std::vector<bool> labeled(count);
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    // An empty block that branches back to a block that dominates it: a
    // store there would cost a jump in each pass of its loop.
    const auto empty_latch = [&](BlockId id) {
        const auto& block = function.blocks[id.value];
        return block.terminator.kind == TerminatorKind::Branch &&
               block.terminator.successors.size() == 1 &&
               dominators.dominates(block.terminator.successors.front(), id) &&
               std::all_of(block.values.begin(), block.values.end(), [&](ValueId value) {
                   return function.values[value.value].kind == ValueKind::Phi;
               });
    };
    std::unordered_set<std::uint32_t> removed;
    const auto leaves = [&](BlockId block, ValueId id) {
        const auto& address = locations[*location[id.value]].address;
        keep_departing_assignment(function, block, id, SlotId{address.id}, !address.offset);
    };
    enum class Fate : std::uint8_t { Stays, Goes, Moves };
    // Where a store of `stored` to location `index` that runs before the
    // value at position `from` of `block` goes: it moves to the one
    // successor it may reach that may read its bytes, goes when no path
    // reads them, or stays.
    const auto fate = [&](BlockId block, std::size_t from, std::size_t index,
                          ValueId stored) -> std::pair<Fate, std::optional<BlockId>> {
        const auto& at = locations[index];
        const auto& values = function.blocks[block.value].values;
        for (auto next = from; next < values.size(); ++next) {
            if (removed.contains(values[next].value)) continue;
            const auto& value = function.values[values[next].value];
            const auto happens = event(value, at);
            const auto& access = accesses[value.id.value];
            if (happens == Event::End) return {Fate::Goes, std::nullopt};
            if (happens == Event::Read ||
                (value.kind == ValueKind::Call &&
                 (!value.callee || !hir_module.function(*value.callee).effects ||
                  !analysis.call_preserves(value, at))) ||
                (store(value.kind) && (!access || analysis.may_alias(*access, at)))) {
                return {Fate::Stays, std::nullopt};
            }
        }
        const auto& terminator = function.blocks[block.value].terminator;
        const auto happens = ending(terminator);
        if (happens == Event::End) return {Fate::Goes, std::nullopt};
        if (happens == Event::Read || terminator.kind == TerminatorKind::IndirectBranch)
            return {Fate::Stays, std::nullopt};
        std::optional<BlockId> target;
        bool unread = false;
        bool several = false;
        for (const auto successor : terminator.successors) {
            if (!live_into(successor, index)) {
                unread = true;
            } else {
                several = several || target.has_value();
                target = successor;
            }
        }
        if (!target) return {Fate::Goes, std::nullopt};
        if (several || !unread || function.blocks[target->value].predecessors.size() != 1 ||
            dominators.dominates(*target, block) || labeled[target->value] ||
            empty_latch(*target) || !room.fits(block, from, stored)) {
            return {Fate::Stays, std::nullopt};
        }
        return {Fate::Moves, target};
    };

    // Common stores at joins.
    std::vector<std::optional<BlockId>> defined(function.values.size());
    for (const auto& block : function.blocks)
        for (const auto id : block.values) defined[id.value] = block.id;
    // The last candidate store of `block` that the loads after it, which
    // cannot read its bytes, and no other effect or operation that may trap
    // follow.
    const auto last_store = [&](BlockId block) -> std::optional<ValueId> {
        std::vector<ValueId> loads;
        for (auto effect = function.blocks[block.value].terminator.effect;;) {
            const auto& at = function.effects[effect.value];
            if (at.kind != EffectKind::Operation) return std::nullopt;
            const auto& value = function.values[at.operation->value];
            if (value.id.value < location.size() && location[value.id.value]) {
                const auto& written = locations[*location[value.id.value]];
                const auto& values = function.blocks[block.value].values;
                if (std::any_of(loads.begin(), loads.end(),
                                [&](ValueId other) {
                                    const auto& read = accesses[other.value];
                                    return !read || analysis.may_read_written(written, *read);
                                }) ||
                    std::any_of(std::find(values.begin(), values.end(), value.id), values.end(),
                                [&](ValueId other) {
                                    return traps_in_place(function.values[other.value], function,
                                                          hir_module, environment);
                                })) {
                    return std::nullopt;
                }
                return value.id;
            }
            if (!load(value.kind)) return std::nullopt;
            loads.push_back(value.id);
            effect = *at.input;
        }
    };
    bool changed = false;
    for (auto& join : function.blocks) {
        if (join.predecessors.size() < 2 || labeled[join.id.value] ||
            !dominators.reachable(join.id)) {
            continue;
        }
        for (;;) {
            std::vector<ValueId> stores;
            for (const auto predecessor : join.predecessors) {
                if (function.blocks[predecessor.value].terminator.successors.size() != 1 ||
                    !dominators.reachable(predecessor)) {
                    break;
                }
                const auto found = last_store(predecessor);
                if (!found) break;
                stores.push_back(*found);
            }
            if (stores.size() != join.predecessors.size()) break;
            const auto kept = stores.front();
            const auto index = *location[kept.value];
            const auto type = function.values[function.values[kept.value].operands.back().value].type;
            // The merged store goes before the join's first effect or
            // operation that may trap, after the addresses of the stores
            // merged before it.
            const auto start = static_cast<std::size_t>(
                std::find_if(join.values.begin(), join.values.end(),
                             [&](ValueId id) {
                                 const auto& value = function.values[id.value];
                                 return is_effectful_value(value) ||
                                        traps_in_place(value, function, hir_module, environment);
                             }) -
                join.values.begin());
            bool mergeable = fate(join.id, start, index, function.values[kept.value].operands.back())
                                 .first == Fate::Moves;
            for (std::size_t position = 0; position < stores.size() && mergeable; ++position) {
                const auto& value = function.values[stores[position].value];
                const auto& values = function.blocks[join.predecessors[position].value].values;
                mergeable =
                    value.kind == function.values[kept.value].kind &&
                    location[value.id.value] == index &&
                    function.values[value.operands.back().value].type == type &&
                    room.fits(join.predecessors[position],
                              static_cast<std::size_t>(std::find(values.begin(), values.end(),
                                                                 value.id) -
                                                       values.begin()) + 1,
                              value.operands.back());
            }
            if (!mergeable) break;
            // The first store moves to the join, whose phi, unless the
            // stores agree, gives it each predecessor's value; the others go.
            // A pointer store's address is formed again where it is not
            // formed above the join.
            std::optional<ValueId> formed;
            const auto before = join.values.size();
            if (function.values[kept.value].kind == ValueKind::PointerStore) {
                formed = form_address_again(
                    function, function.values[kept.value].operands.front(), join.id, start,
                    [&](ValueId value) {
                        return value.value < defined.size() && defined[value.value] &&
                               *defined[value.value] != join.id &&
                               dominators.dominates(*defined[value.value], join.id);
                    });
                if (!formed) break;
            }
            for (std::size_t position = 0; position < stores.size(); ++position) {
                room.extend(join.predecessors[position],
                            function.values[stores[position].value].operands.back());
                leaves(join.predecessors[position], stores[position]);
            }
            move_to_block_start(function, kept, join.predecessors.front(), join.id);
            // The first arm's row cannot describe all incoming paths.
            function.values[kept.value].location.moved = true;
            join.values.erase(std::find(join.values.begin(), join.values.end(), kept));
            join.values.insert(
                join.values.begin() + static_cast<std::ptrdiff_t>(start + join.values.size() - before),
                kept);
            if (formed) function.values[kept.value].operands.front() = *formed;
            ManagedValue phi;
            phi.kind = ValueKind::Phi;
            phi.type = type;
            phi.location = join.location;
            for (std::size_t position = 0; position < stores.size(); ++position) {
                phi.incoming.push_back({join.predecessors[position],
                                        function.values[stores[position].value].operands.back()});
            }
            if (std::any_of(phi.incoming.begin(), phi.incoming.end(), [&](const PhiIncoming& incoming) {
                    return incoming.value != phi.incoming.front().value;
                })) {
                // The join may merge the values already.
                const auto same = std::ranges::find_if(join.values, [&](ValueId id) {
                    const auto& value = function.values[id.value];
                    return value.kind == ValueKind::Phi && value.type == phi.type && value.incoming == phi.incoming;
                });
                if (same != join.values.end()) {
                    function.values[kept.value].operands.back() = *same;
                } else {
                    phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                    function.values[kept.value].operands.back() = phi.id;
                    function.values.push_back(std::move(phi));
                    join.values.insert(join.values.begin(), function.values.back().id);
                }
            }
            for (std::size_t position = 1; position < stores.size(); ++position) {
                take_from_block(function, stores[position], join.predecessors[position]);
                removed.insert(stores[position].value);
            }
            // The phi and the formed address neither load nor store.
            defined.resize(function.values.size());
            accesses.resize(function.values.size());
            changed = true;
        }
    }

    // Parents before children: a store that moves to a child moves on from
    // there.
    std::vector<BlockId> order;
    for (std::vector<BlockId> pending{function.entry}; !pending.empty();) {
        const auto block = pending.back();
        pending.pop_back();
        order.push_back(block);
        for (const auto child : dominators.children(block) | std::views::reverse) pending.push_back(child);
    }
    for (const auto from : order) {
        for (auto position = function.blocks[from.value].values.size(); position-- > 0;) {
            const auto id = function.blocks[from.value].values[position];
            if (id.value >= location.size() || !location[id.value] || removed.contains(id.value))
                continue;
            const auto stored = function.values[id.value].operands.back();
            const auto [what, target] = fate(from, position + 1, *location[id.value], stored);
            if (what == Fate::Moves) {
                room.extend(from, stored);
                leaves(from, id);
                move_to_block_start(function, id, from, *target);
                // A partially dead write now occurs after the test and
                // may cross assignments that preceded the branch.
                function.values[id.value].location.moved = true;
                // A stored constant is formed again before the store, unless
                // the block forms it already, so that it does not live from
                // where it was formed.
                const auto constant = function.values[stored.value];
                if (constant.kind == ValueKind::ConstantInteger ||
                    constant.kind == ValueKind::ConstantFloating) {
                    auto& values = function.blocks[target->value].values;
                    const auto at = std::find(values.begin(), values.end(), id);
                    const auto same = std::find_if(values.begin(), at, [&](ValueId other) {
                        const auto& value = function.values[other.value];
                        return value.kind == constant.kind && value.type == constant.type &&
                               value.integer == constant.integer &&
                               value.integer_high == constant.integer_high;
                    });
                    if (same != at) {
                        function.values[id.value].operands.back() = *same;
                    } else {
                        auto again = constant;
                        again.location.moved = true;
                        again.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                        values.insert(at, again.id);
                        function.values[id.value].operands.back() = again.id;
                        function.values.push_back(std::move(again));
                        accesses.resize(function.values.size());
                    }
                }
                changed = true;
            } else if (what == Fate::Goes && options.tree_dse) {
                // A store that no path reads is dead-store elimination's.
                leaves(from, id);
                removed.insert(id.value);
                changed = true;
            }
        }
    }
    remove_effectful_values(function, removed);
    return changed;
}

namespace {

// Give a scalar select real edges immediately before the first operation
// that uses it. Keep the condition and both operands in the original block.
BlockId branch_for_select(detail::LoopBuilder& builder, BlockId head, ValueId first,
                          ValueId condition, bool work_on_true) {
    auto& function = builder.function;
    const auto work = builder.block();
    const auto tail = builder.block();
    auto& before = function.blocks[head.value];
    auto& after = function.blocks[tail.value];
    const auto at = std::ranges::find(before.values, first);
    after.values.assign(at, before.values.end());
    before.values.erase(at, before.values.end());
    after.terminator = std::move(before.terminator);
    const auto site = after.terminator.inline_site;
    auto current = before.effect;
    for (const auto id : before.values)
        if (const auto effect = function.values[id.value].effect_output) current = *effect;
    for (const auto id : after.values) {
        auto& value = function.values[id.value];
        if (value.effect_input != current) continue;
        value.effect_input = after.effect;
        if (value.effect_output) function.effects[value.effect_output->value].input = after.effect;
    }
    if (after.terminator.effect == current) after.terminator.effect = after.effect;
    for (const auto target : after.terminator.successors) {
        auto& block = function.blocks[target.value];
        std::ranges::replace(block.predecessors, head, tail);
        for (auto& edge : function.effects[block.effect.value].incoming)
            if (edge.predecessor == head) edge = {tail, after.terminator.effect};
        for (const auto id : block.values)
            for (auto& edge : function.values[id.value].incoming)
                if (edge.predecessor == head) edge.predecessor = tail;
    }
    before.terminator = {};
    builder.branch(head, {work_on_true ? work : tail, work_on_true ? tail : work}, current, condition);
    before.terminator.inline_site = site;
    builder.branch(work, {tail}, function.blocks[work.value].effect);
    return tail;
}

// MIR has no allocation yet. When callers use callee clobber summaries,
// even an otherwise free color can cost a save in a hotter caller.
// A target can retry with a price for keeping additional FP colors.
bool floating_placement_fits(const ManagedFunction& function, const hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             BlockId owner, PressureJoin join,
                             std::optional<__uint128_t> spill_budget) {
    const RegisterBudget budget(function, module, subtarget, options, 0, std::nullopt, true);
    if (!budget.modeled()) return false;
    const auto live = block_liveness(function);
    const std::unordered_set<std::uint32_t> blocks{owner.value};
    PressureJoin original{join.first, {}};
    const auto before = loop_pressure(function, budget, live, blocks, {}, true, &original);
    const auto after = loop_pressure(function, budget, live, blocks, {}, true, &join);
    const auto capacity = budget.capacity();
    const auto calls = loop_call_abis(function, module, subtarget.target(), blocks);
    const auto preserved = budget.capacity(calls);
    for (unsigned bank = 0; bank < capacity.size(); ++bank) {
        if (bank == 1 && spill_budget) {
            // The join results have to fit, and no new value can span a
            // call. A transient peak before scheduling is less certain.
            // Charge a store, reload and load delay for each excess color.
            if (join.entry[bank] > std::max(original.entry[bank], capacity[bank]) ||
                after.across[bank] > before.across[bank]) return false;
            const auto limit = std::max(before.peak[bank], capacity[bank]);
            if (after.peak[bank] > limit &&
                (after.peak[bank] - limit) * (2 + budget.loop_load_interlock(bank)) >
                    *spill_budget) return false;
            continue;
        }
        if (after.across[bank] > std::max(before.across[bank], preserved[bank]) ||
            after.peak[bank] > std::max(before.peak[bank], capacity[bank])) return false;
        if (options.ipa_ra && options.private_abi &&
            (join.entry[bank] > original.entry[bank] || after.peak[bank] > before.peak[bank] ||
             after.across[bank] > before.across[bank])) return false;
    }
    return true;
}

// A split edge executes less often than its source. Subtract the other
// arm when it has a single predecessor, including with sample counts.
std::uint64_t floating_edge_frequency(const ManagedFunction& function, const hir::Module& module,
                                      std::span<const std::uint64_t> counts,
                                      BlockId from, BlockId to) {
    const auto& targets = function.blocks[from.value].terminator.successors;
    if (targets.size() == 1) return counts[from.value];
    const auto other = targets[targets.front() == to];
    const auto upper = std::min(counts[from.value], counts[to.value]);
    if (function.blocks[other.value].predecessors.size() == 1)
        return std::min(upper, counts[from.value] - std::min(counts[from.value], counts[other.value]));
    const auto prediction = predict_branches(function, module)[from.value];
    if (!prediction) return upper / 2;
    const auto odds = prediction->truth == to.value ? prediction->taken
                                                    : branch_certain - prediction->taken;
    return std::min(upper, apply_branch_probability(counts[from.value], odds));
}

} // namespace

// Translate the operands of each operation through the join. A dominating
// value is available unchanged, a sibling phi supplies its edge value. A
// short load/store prefix can follow the same edges in its original order.
bool distribute_floating_operations(ManagedFunction& function, const ManagedModule& managed,
                                    const hir::Module& module,
                                    const Subtarget& subtarget, const CompilerOptions& options,
                                    std::uint64_t save_budget) {
    const auto& costs = subtarget.target().cost_model;
    if (!costs.floating_instructions || !options.tree_dce || !function.labels.empty() ||
        options.optimize_for != OptimizationGoal::Speed) return false;
    const auto encoding = subtarget.nan_encoding();
    const auto& environment = options.floating_environment;
    std::optional<UseLists> uses;
    bool changed = false;
    const auto original = function.values.size();
    for (std::uint32_t index = 0; index < original; ++index) {
        const auto& source = function.values[index];
        const bool select = source.kind == ValueKind::Select;
        if (!select && source.kind != ValueKind::Phi) continue;
        const auto type = source.type;
        const auto element = vector_floating_type(module, type) && !select
            ? *module.type(type).element : type;
        if (!floating_type(module, element) ||
            !permits_floating_identity(function, module, element, environment, encoding)) continue;
        const auto choice = source.id;
        auto edges = source.incoming;
        if (select) edges = {{{}, source.operands[1]}, {{}, source.operands[2]}};
        const auto lane = [&](ValueId id) -> const ManagedValue& {
            return scalar_or_splat_lane(function, function.values[id.value]);
        };
        const auto bits = type_bits(module, element);
        if (std::ranges::none_of(edges, [&](PhiIncoming edge) {
                return floating_one(lane(edge.value), bits) || floating_zero(lane(edge.value), bits);
            })) continue;
        if (!uses) uses.emplace(function);
        const auto owner = uses->definition_block(choice);
        if (!owner || (!select && (*owner == function.entry || edges.size() < 2 ||
            std::ranges::any_of(edges, [&](PhiIncoming edge) {
                const auto& term = function.blocks[edge.predecessor.value].terminator;
                return edge.predecessor == *owner || (term.kind != TerminatorKind::Branch &&
                    (term.kind != TerminatorKind::ConditionalBranch || term.successors[0] == term.successors[1]));
            })))) continue;

        // Usual arithmetic conversions can requalify one side of the
        // operation to match the other (for instance, a const load).
        const auto matches = [&](ValueId id) {
            const auto& view = function.values[id.value];
            return id == choice || (view.kind == ValueKind::Cast &&
                view.cast == CastOperation::Reinterpret && view.operands.front() == choice &&
                unqualified_representation_compatible(module, view.type, type));
        };
        const auto instructions = costs.floating_instructions(subtarget, bits);
        const auto move = subtarget.latency(instructions.move);
        std::vector<ValueId> operations;
        std::vector<ValueId> prefix;
        std::vector<ValueId> translated;
        std::vector<bool> skip;
        std::uint64_t arithmetic = 0, bypass_moves = 0;
        bool copyable = !select && edges.size() == 2;
        bool needs_prefix = false;
        const auto& values = function.blocks[owner->value].values;
        for (const auto id : values) {
            const auto& op = function.values[id.value];
            if (op.kind == ValueKind::Phi) continue;
            const bool binary = op.kind == ValueKind::Binary &&
                                (matches(op.operands[0]) || matches(op.operands[1]));
            if (binary) {
                const unsigned side = matches(op.operands[1]);
                const auto other = op.operands[1 - side];
                std::vector<bool> identities;
                for (const auto edge : edges)
                    identities.push_back(floating_identity(op.binary, side, lane(edge.value), bits));
                const auto copies = std::ranges::count(identities, false);
                const bool local = uses->definition_block(other) == owner &&
                    function.values[other.value].kind != ValueKind::Phi &&
                    (!select || (!operations.empty() &&
                        std::ranges::find(prefix, other) != prefix.end()));
                if (function.values[other.value].type == op.type && copies &&
                    static_cast<std::size_t>(copies) < edges.size() &&
                    (skip.empty() || skip == identities) && (!local || copyable) &&
                    !traps_where_speculated(op, function, module, environment)) {
                    skip = std::move(identities);
                    const auto instruction = op.binary == BinaryOperation::Multiply ? instructions.multiply
                        : op.binary == BinaryOperation::SignedDivide ? instructions.divide
                        : op.binary == BinaryOperation::Add ? instructions.add : instructions.subtract;
                    arithmetic += subtarget.latency(instruction);
                    if (uses->uses(other).size() > 1) bypass_moves += move;
                    operations.push_back(id);
                    prefix.push_back(id);
                    if (local) {
                        translated = prefix;
                        needs_prefix = true;
                    } else translated.push_back(id);
                    continue;
                }
            }
            if (select && operations.empty()) continue;
            prefix.push_back(id);
            if (op.is_volatile_access || (op.kind != ValueKind::PointerLoad &&
                op.kind != ValueKind::PointerStore && op.kind != ValueKind::IndexedAddress &&
                op.kind != ValueKind::ConstantInteger && op.kind != ValueKind::ConstantFloating &&
                !(op.kind == ValueKind::Cast && op.cast == CastOperation::Reinterpret)))
                copyable = false;
        }
        if (operations.empty()) continue;
        // Only the bypass edges save arithmetic. A live factor still
        // needs its merge, so budget a separate result copy on work
        // edges too. A duplicated prefix runs once on each path.
        const bool dies = std::ranges::all_of(uses->uses(choice), [&](const ValueUse& use) {
            return use.user && std::ranges::find(translated, *use.user) != translated.end();
        });
        const auto prefix_cost = std::ranges::count_if(translated, [&](ValueId id) {
            const auto kind = function.values[id.value].kind;
            return kind != ValueKind::Binary && kind != ValueKind::Cast;
        });
        using Cost = __uint128_t;
        Cost saved = 0, added = 0;
        const auto frequency = select ? std::vector<std::uint64_t>{}
            : block_frequencies(managed, function, module, branch_certain);
        const auto truth = select ? condition_probability(function, source.operands.front()) : 0;
        Cost hottest_work = 0;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            const Cost weight = select ? (i ? branch_certain - truth : truth)
                : floating_edge_frequency(function, module, frequency, edges[i].predecessor, *owner);
            if (skip[i]) {
                saved += weight * (arithmetic + dies);
                added += weight * (bypass_moves + static_cast<std::size_t>(prefix_cost));
            } else {
                if (!dies) added += weight * move * operations.size();
                added += weight * operations.size();
                hottest_work = std::max(hottest_work, weight);
            }
            if (select) {
                if (dies) saved += weight * subtarget.select_cost({bits, true, false}).value_or(1);
                added += weight * (costs.conditional_branch ? subtarget.latency(*costs.conditional_branch) : 1);
            }
        }
        // The hottest work edge inherits the original instructions.
        added -= hottest_work * operations.size();
        const auto split = select ? std::optional{operations.front()} : std::nullopt;
        if (added >= saved) continue;
        // A separately wrapped save can run at the join's frequency.
        if (save_budget && save_budget <= branch_certain &&
            (select || !options.shrink_wrap_separate ||
             Cost{frequency[owner->value]} * branch_certain >=
                 Cost{frequency[function.entry.value]} * save_budget)) continue;
        std::optional<Cost> spill_budget;
        if (save_budget) {
            const auto visits = select ? branch_certain : frequency[owner->value];
            spill_budget = (saved - added - 1) / std::max<std::uint64_t>(1, visits);
        }
        if (!floating_placement_fits(function, module, subtarget, options,
                                     *owner, {split, translated}, spill_budget)) continue;

        detail::LoopBuilder builder{function, module, source.location};
        auto join = *owner;
        if (select) {
            join = branch_for_select(builder, join, operations.front(), source.operands.front(), !skip[0]);
            const auto& successors = function.blocks[owner->value].terminator.successors;
            for (unsigned i : {0U, 1U}) edges[i].predecessor = skip[i] ? *owner : successors[i];
        }
        std::vector<std::vector<PhiIncoming>> results(translated.size());
        for (std::size_t i = 0; i < edges.size(); ++i) {
            auto from = edges[i].predecessor;
            if ((!skip[i] || needs_prefix) &&
                function.blocks[from.value].terminator.successors.size() != 1)
                from = insert_edge_block(function, from, join);
            std::unordered_map<std::uint32_t, ValueId> mapped{{choice.value, edges[i].value}};
            for (std::size_t n = 0; n < translated.size(); ++n) {
                const auto id = translated[n];
                auto op = function.values[id.value];
                const bool fold = skip[i] && op.kind == ValueKind::Binary;
                const unsigned other = fold && matches(op.operands[0]);
                for (auto& input : op.operands) {
                    if (auto found = mapped.find(input.value); found != mapped.end()) input = found->second;
                    else if (matches(input)) {
                        input = builder.cast(from, function.values[input.value].type,
                                             CastOperation::Reinterpret, edges[i].value);
                    } else if (!select && uses->definition_block(input) == owner)
                        input = *phi_value_from(function.values[input.value], from);
                }
                const auto value = fold ? op.operands[other] : op.effect_input
                    ? append_effectful_value(function, from, std::move(op))
                    : builder.append(from, std::move(op));
                mapped.emplace(id.value, value);
                results[n].push_back({from, value});
            }
        }
        std::vector<ValueId> phis;
        for (std::size_t n = 0; n < translated.size(); ++n) {
            const auto id = translated[n];
            take_from_block(function, id, join);
            auto& op = function.values[id.value];
            if (void_type(module, op.type)) {
                op.operands.clear();
                continue;
            }
            ManagedValue phi;
            phi.kind = ValueKind::Phi;
            phi.id = id;
            phi.type = op.type;
            phi.location = op.location;
            phi.inline_site = op.inline_site;
            phi.incoming = std::move(results[n]);
            op = std::move(phi);
            phis.push_back(id);
        }
        auto& body = function.blocks[join.value].values;
        body.insert(body.begin(), phis.begin(), phis.end());
        uses.reset();
        changed = true;
    }
    if (changed) {
        compact_effects(function);
        compact_managed_values(function);
    }
    return changed;
}

bool place_private_floating_operations(ManagedFunction& function, const ManagedModule& managed,
                                       const hir::Module& module, const Subtarget& subtarget,
                                       const CompilerOptions& options, std::uint64_t save_budget) {
    if (!options.tree_pre || !save_budget ||
        !distribute_floating_operations(function, managed, module, subtarget, options, save_budget))
        return false;
    eliminate_dead_values(function, module, options.floating_environment);
    return true;
}

} // namespace cross::mir
