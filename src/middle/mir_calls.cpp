// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls through pointers that can only hold the address of one function, or
// that mostly hold that of one.

#include "middle/mir_transform.hpp"
#include "middle/mir.hpp"
#include "middle/mir_call_optimization.hpp"
#include "common/uint128.hpp"
#include "common/workers.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_inline.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_slots.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {

bool indirect_call(const ManagedValue& value) {
    return value.kind == ValueKind::Call && value.call_signature && !value.callee && !value.operands.empty();
}

// Follows a value back through joins, casts that keep its bits, scalar cells
// and fields of local records to the addresses it may hold.
class FunctionAddresses {
public:
    FunctionAddresses(const ManagedFunction& function, const hir::Module& module,
                      const TargetInfo& target, const ConstantObjects* objects)
        : function_(function), module_(module), target_(target), objects_(objects) {}

    // The function if every source of the value is its address. A value
    // that nothing defines may hold it as well.
    std::optional<hir::FunctionId> operator()(ValueId start) {
        std::vector<ValueId> pending{start};
        std::unordered_set<std::uint32_t> seen{start.value};
        const auto follow = [&](ValueId id) {
            if (seen.insert(id.value).second) pending.push_back(id);
        };
        std::optional<hir::FunctionId> found;
        while (!pending.empty()) {
            const auto& value = function_.values[pending.back().value];
            pending.pop_back();
            std::optional<hir::FunctionId> source;
            switch (value.kind) {
            case ValueKind::Undefined: continue;
            case ValueKind::FunctionAddress: source = value.callee; break;
            case ValueKind::Cast: {
                const auto operand = value.operands.front();
                const auto size = hir::natural_size(module_, value.type, target_);
                if (value.cast != CastOperation::Reinterpret || !size ||
                    size != hir::natural_size(module_, function_.values[operand.value].type, target_)) return {};
                follow(operand);
                continue;
            }
            case ValueKind::Phi:
                for (const auto& incoming : value.incoming) follow(incoming.value);
                continue;
            case ValueKind::Select:
                follow(value.operands[1]);
                follow(value.operands[2]);
                continue;
            case ValueKind::Load: {
                const auto* stored = value.is_volatile_access || !value.slot ? nullptr : cell(*value.slot);
                if (!stored) return {};
                for (const auto id : *stored) follow(id);
                continue;
            }
            case ValueKind::GlobalLoad:
            case ValueKind::PointerLoad:
            case ValueKind::IndexedLoad: {
                if (!accesses_) accesses_.emplace(function_, module_, target_);
                const auto access = value.is_volatile_access ? std::nullopt : read(value);
                if (!access || access->address.index) return {};
                if (access->address.base == MemoryAddress::Base::Object && objects_) {
                    source = objects_->read_function({access->address.id}, access->address.offset, access->size);
                    break;
                }
                const auto stored = field(*access);
                if (stored.empty()) return {};
                for (const auto id : stored) follow(id);
                continue;
            }
            default: return {};
            }
            if (!source || (found && *found != *source)) return {};
            found = source;
        }
        return found;
    }

private:
    // What is stored in a cell that only loads and stores reach.
    const std::vector<ValueId>* cell(SlotId slot) {
        if (!cells_) {
            cells_.emplace(function_.slots.size());
            for (const auto& entry : function_.slots) {
                if (!entry.is_volatile && !entry.physical_location && !entry.address_taken &&
                    !entry.live_on_return && module_.type(entry.type).kind == hir::Type::Kind::Pointer)
                    (*cells_)[entry.id.value].emplace();
            }
            for (const auto& value : function_.values) {
                if (value.slot) {
                    auto& stored = (*cells_)[value.slot->value];
                    if (value.kind == ValueKind::Store && !value.is_volatile_access) {
                        if (stored) stored->push_back(value.operands.back());
                    } else if (value.kind != ValueKind::Load && value.kind != ValueKind::LifetimeStart &&
                               value.kind != ValueKind::LifetimeEnd) {
                        stored.reset();
                    }
                }
                for (const auto& argument : value.call_arguments)
                    if (argument.cell) (*cells_)[argument.cell->value].reset();
            }
        }
        const auto& stored = (*cells_)[slot.value];
        return stored && !stored->empty() ? &*stored : nullptr;
    }

    // The memory that a load or store accesses. Folding has not run on every
    // index yet.
    [[nodiscard]] std::optional<MemoryAccess> read(const ManagedValue& value) const {
        return accesses_->access(value, [&](ValueId id) { return index(id); });
    }

    [[nodiscard]] std::optional<std::int64_t> index(ValueId id) const {
        const auto& value = function_.values[id.value];
        const auto size = hir::natural_size(module_, value.type, target_).value_or(0);
        if (!size || size > 8) return {};
        std::uint64_t bits = value.integer;
        if (value.kind == ValueKind::Cast &&
            (value.cast == CastOperation::SignExtend || value.cast == CastOperation::ZeroExtend)) {
            const auto operand = index(value.operands.front());
            const auto from = hir::natural_size(
                module_, function_.values[value.operands.front().value].type, target_).value_or(0);
            if (!operand || !from || from > 8) return {};
            bits = static_cast<std::uint64_t>(*operand);
            if (value.cast == CastOperation::ZeroExtend && from < 8) bits &= (std::uint64_t{1} << (8 * from)) - 1U;
        } else if (value.kind != ValueKind::ConstantInteger) {
            return {};
        }
        const auto unused = 64U - 8U * static_cast<unsigned>(size);
        return static_cast<std::int64_t>(bits << unused) >> unused;
    }

    // What the function stores in a field of a local record if each write that
    // may reach the field stores all of it.
    std::vector<ValueId> field(const MemoryAccess& access) {
        if (access.address.base != MemoryAddress::Base::Slot) return {};
        const SlotId slot{access.address.id};
        const auto& storage = function_.slots[slot.value];
        if (storage.is_volatile || storage.physical_location || storage.live_on_return) return {};
        std::vector<ValueId> stored;
        for (const auto& value : function_.values) {
            if (value.kind == ValueKind::Store || value.kind == ValueKind::PointerStore ||
                value.kind == ValueKind::GlobalStore) {
                const auto written = read(value);
                if (written && !accesses_->may_alias(*written, access)) continue;
                if (!written || written->address != access.address || written->size != access.size) return {};
                stored.push_back(value.operands.back());
            } else if (value.kind == ValueKind::Parameter) {
                // An incoming record starts out with the caller's contents.
                if (value.slot == slot) return {};
            } else if (value.kind == ValueKind::Call) {
                if (accesses_->call_may_write(value, access)) return {};
            } else if (value.effect_output && value.kind != ValueKind::Load &&
                       value.kind != ValueKind::PointerLoad && value.kind != ValueKind::IndexedLoad &&
                       value.kind != ValueKind::GlobalLoad && value.kind != ValueKind::LifetimeStart &&
                       value.kind != ValueKind::LifetimeEnd && accesses_->addressed(slot)) {
                return {};
            }
        }
        return stored;
    }

    const ManagedFunction& function_;
    const hir::Module& module_;
    const TargetInfo& target_;
    const ConstantObjects* objects_;
    std::optional<std::vector<std::optional<std::vector<ValueId>>>> cells_;
    std::optional<AccessAnalysis> accesses_;
};

} // namespace

bool has_indirect_calls(const ManagedFunction& function) {
    return std::ranges::any_of(function.values, indirect_call);
}

// Callable types ignore some qualifiers that are part of an SSA type.
// Only an ordinary input can be viewed as another type at the call.
bool can_bind_call(const hir::Module& module, const ManagedValue& call, hir::FunctionId callee) {
    if (!hir::callable_as(module, callee, *call.call_signature)) return false;
    const auto& target = module.function(callee);
    if (!unqualified_representation_compatible(module, target.result_type, call.type)) return false;
    for (std::size_t i = 0; i < target.parameters.size(); ++i) {
        const auto& parameter = target.parameters[i];
        const auto& argument = call.call_arguments[i];
        if (argument.type != parameter.type &&
            (parameter.mode != ParameterMode::In || !argument.value ||
             argument.in_memory || argument.native_piece_count)) return false;
    }
    return true;
}

static void bind_call(ManagedValue& call, const hir::Module& module, hir::FunctionId callee,
                      ManagedFunction& function, std::vector<ValueId>& prefix) {
    call.callee = callee;
    call.call_signature.reset();
    call.bound = true;
    call.operands.erase(call.operands.begin());
    const auto& parameters = module.function(callee).parameters;
    std::size_t operand = 0;
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        auto& argument = call.call_arguments[i];
        if (!argument.value) continue;
        if (argument.type != parameters[i].type) {
            argument.type = parameters[i].type;
            auto view = make_cast(function, module, argument.type, CastOperation::Reinterpret, *argument.value);
            view.location = call.location;
            view.inline_site = call.inline_site;
            view.id = {static_cast<std::uint32_t>(function.values.size())};
            prefix.push_back(view.id);
            argument.value = call.operands[operand] = view.id;
            function.values.push_back(std::move(view));
        }
        operand += std::max(1U, argument.native_piece_count);
    }
}

std::vector<hir::FunctionId> bind_known_calls(ManagedFunction& function, const hir::Module& module,
                                              const TargetInfo& target, const ConstantObjects* objects) {
    std::vector<std::pair<ValueId, hir::FunctionId>> known;
    {
        FunctionAddresses addresses(function, module, target, objects);
        for (const auto& call : function.values) {
            if (!indirect_call(call)) continue;
            const auto callee = addresses(call.operands.front());
            // A call through a pointer of another type keeps that type's
            // interface.
            if (callee && can_bind_call(module, call, *callee))
                known.emplace_back(call.id, *callee);
        }
    }
    std::vector<hir::FunctionId> bound;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> insertions;
    for (const auto& [id, callee] : known) {
        auto call = std::move(function.values[id.value]);
        std::vector<ValueId> prefix;
        bind_call(call, module, callee, function, prefix);
        function.values[id.value] = std::move(call);
        if (!prefix.empty()) insertions.emplace(id.value, std::move(prefix));
        bound.push_back(callee);
    }
    if (!insertions.empty()) {
        for (auto& block : function.blocks) {
            std::vector<ValueId> values;
            for (const auto id : block.values) {
                if (const auto found = insertions.find(id.value); found != insertions.end())
                    values.insert(values.end(), found->second.begin(), found->second.end());
                values.push_back(id);
            }
            block.values = std::move(values);
        }
    }
    return bound;
}

bool discard_unread_results(ManagedModule& module, const hir::Module& hir_module, std::vector<bool>& changed) {
    std::vector<bool> called(hir_module.functions.size());
    std::vector<bool> discarded(hir_module.functions.size());
    std::vector<bool> read(hir_module.functions.size());
    for (const auto& caller : module.functions) {
        std::vector<bool> used(caller.values.size());
        for (const auto& value : caller.values) {
            for (const auto operand : value.operands) used[operand.value] = true;
            for (const auto& argument : value.call_arguments)
                if (argument.value) used[argument.value->value] = true;
            for (const auto& incoming : value.incoming) used[incoming.value.value] = true;
        }
        for (const auto& block : caller.blocks)
            if (block.terminator.value) used[block.terminator.value->value] = true;
        for (const auto& block : caller.blocks) {
            for (const auto id : block.values) {
                const auto& call = caller.values[id.value];
                if (call.kind != ValueKind::Call || !call.callee) continue;
                called[call.callee->value] = true;
                if (used[id.value] || call.slot || call.must_tail) read[call.callee->value] = true;
            }
        }
    }
    const auto aliases = alias_targets(hir_module);
    bool any = false;
    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        auto& function = module.functions[index];
        const auto& entity = hir_module.function(function.source);
        const auto& type = hir_module.type(function.result_type);
        const bool scalar = type.kind == hir::Type::Kind::Pointer ||
            (type.kind == hir::Type::Kind::Builtin && type.builtin != BuiltinType::Void);
        if (!scalar || !called[function.source.value] || read[function.source.value] || entity.naked ||
            !private_direct_entry(entity, aliases) || !function.labels.empty()) continue;
        std::optional<ValueId> undefined;
        for (auto& block : function.blocks) {
            auto& end = block.terminator;
            if (end.kind != TerminatorKind::Return || !end.value ||
                function.values[end.value->value].kind == ValueKind::Undefined) continue;
            if (!undefined) {
                ManagedValue value;
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.kind = ValueKind::Undefined;
                value.type = function.result_type;
                value.location = entity.location;
                undefined = value.id;
                function.values.push_back(std::move(value));
                auto& entry = function.blocks[function.entry.value].values;
                entry.insert(std::ranges::find_if(entry, [&](ValueId id) {
                    return function.values[id.value].kind != ValueKind::Parameter;
                }), *undefined);
            }
            end.value = undefined;
            discarded[function.source.value] = true;
            changed[index] = any = true;
        }
    }
    // The call and its effects remain, but the ABI result register no
    // longer carries the source result. Keep the assignment as a kill.
    if (any) {
        for (auto& caller : module.functions) {
            discard_debug_values(caller, [&](ValueId id) {
                const auto& value = caller.values[id.value];
                return value.kind == ValueKind::Call && value.callee &&
                       discarded[value.callee->value];
            });
        }
    }
    return any;
}

std::array<BlockId, 3> guard_known_call(ManagedFunction& function, const hir::Module& module, BlockId site,
                                        std::size_t position, hir::FunctionId callee) {
    const auto id = function.blocks[site.value].values[position];
    const auto original = function.values[id.value];
    const auto target = original.operands.front();
    const auto add_value = [&](ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(function.values.size())};
        value.location = original.location;
        value.inline_site = original.inline_site;
        function.values.push_back(std::move(value));
        return function.values.back().id;
    };
    const auto add_effect = [&](EffectKind kind) -> ManagedEffect& {
        ManagedEffect effect;
        effect.id = {static_cast<std::uint32_t>(function.effects.size())};
        effect.location = original.location;
        effect.kind = kind;
        function.effects.push_back(std::move(effect));
        return function.effects.back();
    };

    ManagedValue address;
    address.kind = ValueKind::FunctionAddress;
    address.type = function.values[target.value].type;
    address.callee = callee;
    ManagedValue test;
    test.kind = ValueKind::Binary;
    test.binary = BinaryOperation::Equal;
    test.type = *module.builtin(BuiltinType::Bool);
    test.operands = {target, add_value(std::move(address))};
    const auto condition = add_value(std::move(test));

    // The bindings whose nearest value before them is the call or behind it.
    std::vector<std::size_t> behind;
    for (std::size_t index = 0; index < function.debug_bindings.size(); ++index) {
        const auto& binding = function.debug_bindings[index];
        if (binding.block != site) continue;
        const auto& values = function.blocks[site.value].values;
        for (const auto anchor : binding.after) {
            const auto found = std::ranges::find(values, anchor);
            if (found == values.end()) continue;
            if (found - values.begin() >= static_cast<std::ptrdiff_t>(position)) behind.push_back(index);
            break;
        }
    }

    const BlockId first{static_cast<std::uint32_t>(function.blocks.size())};
    const std::array added{first, BlockId{first.value + 1}, BlockId{first.value + 2}};
    const auto [direct, other, join] = added;
    std::vector<ValueId> rest;
    ManagedTerminator continuation;
    {
        auto& head = function.blocks[site.value];
        rest.assign(head.values.begin() + static_cast<std::ptrdiff_t>(position) + 1, head.values.end());
        head.values.resize(position);
        head.values.push_back(function.values[condition.value].operands.back());
        head.values.push_back(condition);
        continuation = std::move(head.terminator);
        head.terminator = {};
        head.terminator.kind = TerminatorKind::ConditionalBranch;
        head.terminator.location = original.location;
        head.terminator.inline_site = original.inline_site;
        head.terminator.value = condition;
        head.terminator.successors = {direct, other};
        head.terminator.effect = *original.effect_input;
    }
    const auto result = *original.effect_output;
    std::vector<EffectIncoming> effects;
    std::vector<PhiIncoming> results;
    for (const auto block_id : {direct, other}) {
        auto& entry = add_effect(EffectKind::Phi);
        entry.incoming = {{site, *original.effect_input}};
        const auto start = entry.id;
        auto call = original;
        call.bound = true;
        ManagedBlock block;
        if (block_id == direct) bind_call(call, module, callee, function, block.values);
        call.effect_input = start;
        const auto call_id = add_value(std::move(call));
        auto& output = add_effect(EffectKind::Operation);
        output.input = start;
        output.operation = call_id;
        function.values[call_id.value].effect_output = output.id;
        block.id = block_id;
        block.location = original.location;
        block.predecessors = {site};
        block.effect = start;
        block.values.push_back(call_id);
        block.terminator.kind = TerminatorKind::Branch;
        block.terminator.location = original.location;
        block.terminator.inline_site = original.inline_site;
        block.terminator.successors = {join};
        block.terminator.effect = output.id;
        effects.push_back({block_id, output.id});
        results.push_back({block_id, call_id});
        function.blocks.push_back(std::move(block));
    }
    // What followed the call reads the joined effect and result under the
    // names that the call had.
    ManagedBlock block;
    block.id = join;
    block.location = original.location;
    block.predecessors = {direct, other};
    block.effect = result;
    auto& effect = function.effects[result.value];
    effect.kind = EffectKind::Phi;
    effect.input.reset();
    effect.operation.reset();
    effect.incoming = std::move(effects);
    const bool valued = !original.slot && (module.type(original.type).kind != hir::Type::Kind::Builtin ||
                                           module.type(original.type).builtin != BuiltinType::Void);
    if (valued) {
        ManagedValue phi;
        phi.id = id;
        phi.kind = ValueKind::Phi;
        phi.type = original.type;
        phi.location = original.location;
        phi.inline_site = original.inline_site;
        phi.incoming = std::move(results);
        function.values[id.value] = std::move(phi);
        block.values.push_back(id);
    }
    block.values.insert(block.values.end(), rest.begin(), rest.end());
    block.terminator = std::move(continuation);
    for (const auto index : behind) {
        auto& binding = function.debug_bindings[index];
        binding.block = join;
        std::erase_if(binding.after, [&](ValueId anchor) {
            return anchor != id && std::ranges::find(rest, anchor) == rest.end();
        });
        if (!valued) std::erase(binding.after, id);
        else if (binding.after.empty()) binding.after.push_back(id);
    }
    for (const auto successor : block.terminator.successors) {
        auto& next = function.blocks[successor.value];
        std::ranges::replace(next.predecessors, site, join);
        for (auto& incoming : function.effects[next.effect.value].incoming)
            if (incoming.predecessor == site) incoming.predecessor = join;
        for (const auto value : next.values)
            for (auto& incoming : function.values[value.value].incoming)
                if (incoming.predecessor == site) incoming.predecessor = join;
    }
    function.blocks.push_back(std::move(block));
    return added;
}

namespace {

bool acyclic_control_flow(const ManagedFunction& function) {
    std::vector<unsigned char> state(function.blocks.size());
    const auto visit = [&](const auto& self, BlockId id) -> bool {
        if (state[id.value] == 1) return false;
        if (state[id.value] == 2) return true;
        state[id.value] = 1;
        for (const auto successor :
             function.blocks[id.value].terminator.successors) {
            if (!self(self, successor)) return false;
        }
        state[id.value] = 2;
        return true;
    };
    return visit(visit, function.entry);
}

bool locally_removable_function(const ManagedFunction& function,
                                const hir::Module& hir_module,
                                const CompilerOptions& options) {
    const auto& entity = hir_module.function(function.source);
    if (!can_infer_call_effects(entity, options) ||
        !function.labels.empty() || !acyclic_control_flow(function) ||
        std::any_of(entity.parameters.begin(), entity.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In ||
                               parameter.physical_location.has_value();
                    })) {
        return false;
    }
    for (const auto& block : function.blocks) {
        if (block.terminator.kind == TerminatorKind::IndirectBranch ||
            block.terminator.kind == TerminatorKind::Unreachable ||
            block.terminator.kind == TerminatorKind::Trap) {
            return false;
        }
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            // A machine instruction with effects, such as a coprocessor
            // write or a cache operation, and a machine nop are kept like
            // stores; so are the memory intrinsics.
            if (value.is_volatile_access ||
                value.kind == ValueKind::PointerStore ||
                value.kind == ValueKind::GlobalStore ||
                value.kind == ValueKind::Atomic ||
                value.kind == ValueKind::PatchValue ||
                (value.kind == ValueKind::MachineInstruction && is_effectful_value(value)) ||
                (value.kind == ValueKind::Intrinsic &&
                 (value.intrinsic == IntrinsicOperation::MachineNop ||
                  value.intrinsic == IntrinsicOperation::Memcpy ||
                  value.intrinsic == IntrinsicOperation::Memmove ||
                  value.intrinsic == IntrinsicOperation::Memset)) ||
                traps_in_place(value, function, hir_module, options.floating_environment)) {
                return false;
            }
            if ((value.kind == ValueKind::Load ||
                 value.kind == ValueKind::Store) &&
                value.slot &&
                !optimizable_slot(function, *value.slot)) {
                return false;
            }
            if (value.kind == ValueKind::Call &&
                std::any_of(value.call_arguments.begin(),
                            value.call_arguments.end(),
                            [](const CallArgument& argument) {
                                return argument.cell.has_value();
                            })) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

std::unordered_set<std::uint32_t> infer_removable_functions(
    const ManagedModule& module, const hir::Module& hir_module,
    const CompilerOptions& options) {
    const auto jobs = options.jobs;
    std::vector<unsigned char> candidates;
    if (worker_count(module.functions.size(), jobs) > 1) {
        candidates.resize(module.functions.size());
        run_jobs(candidates.size(), jobs, [&](std::size_t index) {
            candidates[index] = locally_removable_function(module.functions[index], hir_module,
                                                           options);
        });
    }
    std::unordered_set<std::uint32_t> removable;
    for (const auto& entity : hir_module.functions)
        if (entity.read_only() && std::ranges::all_of(entity.parameters, [](const auto& parameter) {
                return parameter.mode == ParameterMode::In;
            }))
            removable.insert(entity.id.value);
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t index = 0; index < module.functions.size(); ++index) {
            const auto& function = module.functions[index];
            if (removable.contains(function.source.value) ||
                (candidates.empty() ? !locally_removable_function(function, hir_module, options)
                                    : !candidates[index])) {
                continue;
            }
            bool calls_are_removable = true;
            for (const auto& value : function.values) {
                if (value.kind != ValueKind::Call) continue;
                if (!value.callee ||
                    !removable.contains(value.callee->value)) {
                    calls_are_removable = false;
                    break;
                }
            }
            if (calls_are_removable) {
                removable.insert(function.source.value);
                changed = true;
            }
        }
    }
    return removable;
}

void eliminate_dead_removable_calls(
    ManagedFunction& function,
    const std::unordered_set<std::uint32_t>& removable) {
    std::vector<bool> live(function.values.size());
    std::vector<ValueId> pending;
    const auto mark = [&](ValueId value) {
        if (value.value < live.size() && !live[value.value]) {
            live[value.value] = true;
            pending.push_back(value);
        }
    };
    for (const auto parameter : function.parameters) mark(parameter);
    for (const auto& block : function.blocks) {
        if (block.terminator.value) mark(*block.terminator.value);
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            const bool removable_call =
                value.kind == ValueKind::Call && value.callee &&
                removable.contains(value.callee->value);
            if (is_effectful_value(value) && !removable_call) mark(id);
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

    std::unordered_set<std::uint32_t> removed;
    for (const auto& value : function.values) {
        if (!live[value.id.value] && value.kind == ValueKind::Call &&
            value.callee && removable.contains(value.callee->value)) {
            removed.insert(value.id.value);
            pending.push_back(value.id);
        }
    }
    if (removed.empty()) return;
    // What reads a removed call is dead as well, and goes with it.
    const UseLists uses(function);
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        for (const auto& use : uses.uses(id)) {
            if (use.user && removed.insert(use.user->value).second) {
                pending.push_back(*use.user);
            }
        }
    }
    remove_effectful_values(function, removed);
}

// Undo a pack when its fields came from matching slices of one integer.
// Padding is zero, including bits discarded by narrowing or by a shift.
static void fold_record_piece_images(ManagedFunction& function, const hir::Module& module) {
    std::unordered_set<std::uint32_t> carriers;
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::RecordPieces) {
            for (const auto operand : value.operands) carriers.insert(operand.value);
        } else if (value.kind == ValueKind::Call) {
            std::size_t input = value.call_signature.has_value();
            for (const auto& argument : value.call_arguments) {
                for (unsigned i = 0; i < argument.native_piece_count; ++i)
                    carriers.insert(value.operands[input++].value);
                if (!argument.native_piece_count && argument.value) ++input;
            }
        }
    }
    if (carriers.empty()) return;

    const auto mask = [](unsigned bits) {
        return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
    };
    struct Image {
        ValueId source;
        int shift;
        std::uint64_t copied;
        std::uint64_t sign_bits;
        bool joined;
    };
    const auto image = [&](const auto& self, ValueId id, unsigned depth) -> Image {
        const auto& value = function.values[id.value];
        const auto bits = type_bits(module, value.type);
        const Image identity{id, 0, mask(bits), 0, false};
        if (depth == 0 || !integer_type(module, value.type) || bits > 64) return identity;
        if (value.kind == ValueKind::Cast &&
            (value.cast == CastOperation::Truncate || value.cast == CastOperation::Reinterpret ||
             value.cast == CastOperation::ZeroExtend || value.cast == CastOperation::SignExtend)) {
            const auto input = value.operands.front();
            const auto input_type = function.values[input.value].type;
            if (!integer_type(module, input_type) || type_bits(module, input_type) > 64) return identity;
            auto part = self(self, input, depth - 1U);
            if (value.cast == CastOperation::SignExtend)
                part.sign_bits |= mask(bits) & ~mask(type_bits(module, input_type));
            part.copied &= mask(bits);
            part.sign_bits &= mask(bits);
            return part;
        }
        if (value.kind != ValueKind::Binary) return identity;
        const auto left = value.operands[0];
        const auto right = value.operands[1];
        if (value.binary == BinaryOperation::BitOr) {
            auto a = self(self, left, depth - 1U);
            const auto b = self(self, right, depth - 1U);
            if (a.source != b.source || a.shift != b.shift) return identity;
            return {a.source, a.shift, a.copied | b.copied, a.sign_bits | b.sign_bits, true};
        }
        if (value.binary != BinaryOperation::ShiftLeft && value.binary != BinaryOperation::ShiftRightLogical &&
            value.binary != BinaryOperation::BitAnd) return identity;
        const auto& constant = function.values[right.value];
        if (constant.kind != ValueKind::ConstantInteger || constant.integer_high != 0) return identity;
        auto part = self(self, left, depth - 1U);
        if (value.binary == BinaryOperation::BitAnd) {
            part.copied &= constant.integer;
            part.sign_bits &= constant.integer;
        } else {
            const auto amount = static_cast<unsigned>(constant.integer % bits);
            if (value.binary == BinaryOperation::ShiftLeft) {
                part.copied = (part.copied << amount) & mask(bits);
                part.sign_bits = (part.sign_bits << amount) & mask(bits);
                part.shift += static_cast<int>(amount);
            } else {
                part.copied >>= amount;
                part.sign_bits >>= amount;
                part.shift -= static_cast<int>(amount);
            }
        }
        return part;
    };
    ValueReplacements replacements;
    for (auto& block : function.blocks) {
        std::vector<ValueId> values;
        for (const auto id : block.values) {
            values.push_back(id);
            if (!carriers.contains(id.value)) continue;
            const auto part = image(image, id, 12);
            if (!part.joined || part.sign_bits || !part.copied) continue;
            const auto original = function.values[id.value];
            const auto input_type = function.values[part.source.value].type;
            const auto input_bits = type_bits(module, input_type);
            const auto bits = type_bits(module, original.type);
            const auto add = [&](ManagedValue value) {
                value.location = original.location;
                value.inline_site = original.inline_site;
                value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                values.push_back(value.id);
                function.values.push_back(std::move(value));
                return values.back();
            };
            const auto binary = [&](ValueId input, BinaryOperation op, std::uint64_t amount) {
                const auto type = function.values[input.value].type;
                ManagedValue constant;
                constant.kind = ValueKind::ConstantInteger;
                constant.type = type;
                constant.integer = amount;
                ManagedValue result;
                result.kind = ValueKind::Binary;
                result.type = type;
                result.binary = op;
                result.operands = {input, add(std::move(constant))};
                return add(std::move(result));
            };
            auto result = part.source;
            auto available = mask(input_bits);
            if (part.shift < 0) {
                const auto amount = static_cast<unsigned>(-part.shift);
                result = binary(result, BinaryOperation::ShiftRightLogical, amount);
                available >>= amount;
            }
            if (original.type != input_type) {
                const auto op = input_bits == bits ? CastOperation::Reinterpret
                    : input_bits > bits ? CastOperation::Truncate : CastOperation::ZeroExtend;
                result = add(make_cast(function, module, original.type, op, result));
            }
            if (part.shift > 0) {
                const auto amount = static_cast<unsigned>(part.shift);
                result = binary(result, BinaryOperation::ShiftLeft, amount);
                available <<= amount;
            }
            if ((available & mask(bits)) != part.copied)
                result = binary(result, BinaryOperation::BitAnd, part.copied);
            replacements.add(id, result);
        }
        block.values = std::move(values);
    }
    replacements.apply(function);
}

void optimize_record_arguments(ManagedFunction& function, hir::Module& module,
                               const Subtarget& subtarget, const CompilerOptions& options,
                               Diagnostics& diagnostics) {
    (void)scalarize_local_records(function, module, subtarget);
    promote_scalar_slots(function, module);
    propagate_trivial_copies(function, module);
    fold_record_piece_images(function, module);
    const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                           options.optimize_for == OptimizationGoal::MinimumSize;
    for (unsigned round = 0; round < 3; ++round) {
        propagate_trivial_copies(function, module);
        if (options.tree_ccp)
            (void)fold_constants(function, module, options.floating_environment, subtarget.nan_encoding());
        simplify_integer_operations(function, module, subtarget, options, size_goal);
        if (options.tree_bit_ccp)
            (void)eliminate_redundant_bit_masks(function, module, subtarget.integer_register_bits());
        if (options.tree_ccp)
            (void)fold_constants(function, module, options.floating_environment, subtarget.nan_encoding());
        if (options.tree_dce)
            eliminate_dead_values(function, module, options.floating_environment);
    }
    (void)expand_wide_integers(function, module, subtarget, diagnostics, options);
    refresh_debug_bindings(function);
}

bool specialize_surviving_calls(ManagedModule& module,
                                hir::Module& hir_module,
                                const Subtarget& subtarget,
                                const CompilerOptions& options) {
    if (!options.ipa_cp_clone || !options.ipa_cp_unit_growth ||
        !options.ipa_cp_function_growth) return false;

    // Sum calls of the same variant before pricing it. A sampled call is
    // relative to the hot working set. Otherwise compare visits with entries.
    using Literal = std::tuple<std::size_t, ValueKind, std::uint32_t, std::uint64_t, std::uint64_t>;
    struct Variant {
        std::vector<std::pair<std::size_t, ValueId>> sites;
        std::uint64_t calls{};
        std::uint64_t size{};
        std::uint64_t benefit{};
    };
    struct Price {
        std::vector<std::optional<std::size_t>> blocks;
        std::vector<std::uint64_t> visits;
        std::uint64_t remaining{};
        unsigned copies{};
    };
    // Fixed-point weights, capped at 1024 entries per site.
    constexpr std::uint64_t unit = 1024;
    const auto frequency = [](std::uint64_t count, std::uint64_t base) {
        const auto ratio = divide(multiply(UInt128{count}, UInt128{unit}), UInt128{base}).first;
        return ratio.high ? unit * unit : std::min(unit * unit, ratio.low);
    };
    const auto hot = sample_working_set_count(module, 990);
    std::vector<std::optional<std::size_t>> bodies(hir_module.functions.size());
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        const auto& body = module.functions[i];
        const auto& entity = hir_module.function(body.source);
        if (entity.abi_contract == hir::AbiContract::Dynamic &&
            entity.linkage != Linkage::Global && body.labels.empty() &&
            std::ranges::none_of(body.values, [](const ManagedValue& value) {
                return value.kind == ValueKind::PatchValue;
            })) bodies[body.source.value] = i;
    }

    using Key = std::pair<std::size_t, std::vector<Literal>>;
    std::map<Key, Variant> groups;
    std::vector<decltype(groups)::iterator> variants;
    std::vector<Price> prices(module.functions.size());
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        const auto& caller = module.functions[i];
        auto& visits = prices[i].visits;
        for (const auto& block : caller.blocks) {
            for (const auto id : block.values) {
                const auto& call = caller.values[id.value];
                if (call.kind != ValueKind::Call || call.must_tail || !call.callee ||
                    !bodies[call.callee->value]) continue;
                const auto body = *bodies[call.callee->value];
                const auto count = std::min(module.functions[body].parameters.size(),
                                            call.call_arguments.size());
                std::vector<Literal> literals;
                for (std::size_t index = 0; index < count; ++index) {
                    const auto& argument = call.call_arguments[index];
                    if (!argument.value) continue;
                    const auto& value = caller.values[argument.value->value];
                    if (value.kind == ValueKind::ConstantInteger ||
                        value.kind == ValueKind::ConstantFloating)
                        literals.emplace_back(index, value.kind, value.type.value,
                                              value.integer, value.integer_high);
                }
                if (literals.empty()) continue;
                const auto sampled = sampled_call_count(module, caller, call, hir_module);
                if (sampled && !*sampled) continue;
                const auto [entry, fresh] = groups.try_emplace(Key{body, std::move(literals)});
                if (fresh) {
                    variants.push_back(entry);
                    prices[body].blocks.resize(module.functions[body].blocks.size());
                }
                auto& variant = entry->second;
                variant.sites.emplace_back(i, id);
                if (sampled && hot) {
                    variant.calls += frequency(*sampled, hot);
                } else {
                    if (visits.empty())
                        visits = block_frequencies(module, caller, hir_module, branch_certain);
                    variant.calls += frequency(visits[block.id.value], visits[caller.entry.value]);
                }
            }
        }
    }
    if (variants.empty()) return false;

    // Charge the full surviving body, including a return. Unreachable
    // arms shrink a copy, but never executed on these calls in the first
    // place. Credit only work removed from blocks that still run.
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        auto& price = prices[i];
        const auto size = 1 + estimated_instructions(module.functions[i], hir_module,
                                                     subtarget, options, {}, {}, price.blocks);
        total += size;
        price.remaining = size * options.ipa_cp_function_growth / 100;
    }
    auto remaining = std::max<std::uint64_t>(total, options.large_unit_insns) *
                     options.ipa_cp_unit_growth / 100;
    for (auto& [key, variant] : groups) {
        auto& price = prices[key.first];
        const auto& body = module.functions[key.first];
        std::vector<KnownArgument> arguments(body.parameters.size());
        for (const auto& [param, kind, type, low, high] : key.second) {
            arguments[param].constant = true;
            if (kind == ValueKind::ConstantInteger) arguments[param].integer = UInt128{low, high};
        }
        std::vector<std::optional<std::size_t>> blocks(body.blocks.size());
        variant.size = 1 + estimated_instructions(body, hir_module, body.processor(subtarget), options,
                                                  arguments, {}, blocks);
        if (variant.size > price.remaining || variant.size > remaining) continue;
        if (price.visits.empty())
            price.visits = block_frequencies(module, body, hir_module, branch_certain);
        std::uint64_t before = 0, after = 0;
        for (std::size_t b = 0; b < blocks.size(); ++b) {
            if (!blocks[b]) continue;
            const auto weight = frequency(price.visits[b], price.visits[body.entry.value]);
            before += price.blocks[b].value_or(0) * weight;
            after += *blocks[b] * weight;
        }
        if (before <= after) continue;
        const auto work = multiply(UInt128{variant.calls}, UInt128{before - after});
        const auto benefit = divide(work, UInt128{unit}).first;
        variant.benefit = benefit.high ? UINT64_MAX : benefit.low;
    }

    // Spend scarce growth on the most work saved per instruction. Break
    // ties in first-call order, independent of hash or worker order.
    std::stable_sort(variants.begin(), variants.end(), [](auto left, auto right) {
        const auto& a = left->second;
        const auto& b = right->second;
        return multiply(UInt128{b.benefit}, UInt128{a.size}) <
               multiply(UInt128{a.benefit}, UInt128{b.size});
    });

    // A clone takes the next label ordinal of its origin's unit.
    std::vector<std::uint32_t> next_ordinal;
    for (const auto& function : hir_module.functions) {
        if (!function.definition) continue;
        if (function.unit_index >= next_ordinal.size())
            next_ordinal.resize(function.unit_index + 1);
        next_ordinal[function.unit_index] = std::max(
            next_ordinal[function.unit_index], function.unit_ordinal + 1);
    }
    const auto hex = [](std::uint64_t value) {
        char digits[16];
        const auto end = std::to_chars(digits, digits + 16, value, 16).ptr;
        return std::string(digits, end);
    };
    bool changed = false;
    for (const auto entry : variants) {
        const auto& [key, variant] = *entry;
        auto& price = prices[key.first];
        if (variant.benefit < variant.size * unit || price.copies >= 4 ||
            variant.size > price.remaining || variant.size > remaining) continue;
        ++price.copies;
        price.remaining -= variant.size;
        remaining -= variant.size;

        auto clone = module.functions[key.first];
        auto entity = hir_module.function(clone.source);
        const hir::FunctionId variant_id{static_cast<std::uint32_t>(hir_module.functions.size())};
        entity.id = variant_id;
        entity.clone_of = clone.source;
        entity.unit_ordinal = next_ordinal[entity.unit_index]++;
        entity.source_name += "$const";
        entity.link_symbol += ".const";
        entity.linkage = Linkage::Static;
        entity.abi_contract = hir::AbiContract::Dynamic;
        entity.abi_explicit = false;
        entity.labels.clear();
        clone.source = variant_id;
        auto& values = clone.blocks[clone.entry.value].values;
        auto insertion = std::find_if(values.begin(), values.end(), [&](ValueId id) {
            return clone.values[id.value].kind != ValueKind::Parameter;
        });
        for (const auto& [index, kind, type, low, high] : key.second) {
            entity.link_symbol += '.' + std::to_string(index) + '_' +
                (high ? hex(high) + '_' : std::string{}) + hex(low);
            const ValueId id{static_cast<std::uint32_t>(clone.values.size())};
            ManagedValue constant;
            constant.id = id;
            constant.location = clone.values[clone.parameters[index].value].location;
            constant.type = hir::TypeId{type};
            constant.kind = kind;
            constant.integer = low;
            constant.integer_high = high;
            clone.values.push_back(std::move(constant));
            insertion = values.insert(insertion, id) + 1;
            replace_value_uses(clone, clone.parameters[index], id);
        }
        hir_module.functions.push_back(std::move(entity));
        hir_module.index_names();
        module.definitions.insert(variant_id.value);
        module.functions.push_back(std::move(clone));
        for (const auto& [index, id] : variant.sites)
            module.functions[index].values[id.value].callee = variant_id;
        changed = true;
    }
    return changed;
}

namespace {

// Whether an integer constant lies within 4095 of zero as its type reads it.
bool small_constant(const hir::Module& hir_module, const ManagedValue& constant) {
    if (constant.integer_high != 0 && constant.integer_high != ~std::uint64_t{0}) return false;
    const bool signed_type = integer_type(hir_module, constant.type) &&
                             !unsigned_integer_type(hir_module, constant.type);
    const auto bits = std::min<unsigned>(64, std::max<unsigned>(1, type_bits(hir_module, constant.type)));
    const auto mask = bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
    const auto value = constant.integer & mask;
    if (value <= 4095U) return true;
    if (!signed_type || ((value >> (bits - 1U)) & 1U) == 0) return false;
    return mask - value + 1U <= 4095U;
}

} // namespace

bool propagate_constant_arguments(ManagedModule& module, const hir::Module& hir_module,
                                  std::vector<bool>& changed) {
    // The direct calls of each function, by its caller's index.
    std::unordered_map<std::uint32_t, std::vector<std::pair<std::size_t, ValueId>>> calls;
    std::unordered_set<std::uint32_t> tail_called;
    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        const auto& caller = module.functions[index];
        for (const auto& block : caller.blocks) {
            for (const auto id : block.values) {
                const auto& value = caller.values[id.value];
                if (value.kind != ValueKind::Call || !value.callee) continue;
                calls[value.callee->value].emplace_back(index, id);
                if (value.must_tail) tail_called.insert(value.callee->value);
            }
        }
    }
    bool any = false;
    for (std::size_t place = 0; place < module.functions.size(); ++place) {
        auto& function = module.functions[place];
        const auto& entity = hir_module.function(function.source);
        const auto found = calls.find(function.source.value);
        // A dynamic contract means that only direct calls of the group reach
        // the function; code outside them may reach one that is kept for
        // the linker or an assembler, weak, or named by an alias.
        if (found == calls.end() || entity.abi_contract != hir::AbiContract::Dynamic ||
            entity.linkage == Linkage::Global || entity.naked || entity.variadic ||
            entity.used || entity.retain || entity.weak || entity.alias_target ||
            entity.weakref_target || tail_called.contains(function.source.value) ||
            !function.labels.empty() ||
            std::any_of(function.values.begin(), function.values.end(),
                        [](const ManagedValue& value) {
                            return value.kind == ValueKind::PatchValue;
                        })) {
            continue;
        }
        // A parameter that nothing reads needs no constant, nor another
        // cleanup of the group after it has taken one.
        std::vector<bool> read(function.values.size());
        for (const auto& value : function.values) {
            for (const auto operand : value.operands) read[operand.value] = true;
            for (const auto& argument : value.call_arguments)
                if (argument.value) read[argument.value->value] = true;
            for (const auto& input : value.incoming) read[input.value.value] = true;
        }
        for (const auto& block : function.blocks)
            if (block.terminator.value) read[block.terminator.value->value] = true;
        for (std::size_t parameter = 0;
             parameter < entity.parameters.size() && parameter < function.parameters.size();
             ++parameter) {
            if (entity.parameters[parameter].mode != ParameterMode::In) continue;
            const auto channel = function.parameters[parameter];
            const auto& incoming = function.values[channel.value];
            if (incoming.kind != ValueKind::Parameter || !read[channel.value] || incoming.parameter_byte_offset ||
                incoming.parameter_address || incoming.parameter_memory || incoming.slot ||
                incoming.parameter_fields || incoming.parameter_unused) {
                continue;
            }
            // The constant that every call passes: a function that the callee
            // calls, or a small integer, which one instruction materializes
            // where an operation does not take it as an immediate. A callee
            // that rebuilt a wider one at each call would lose what a caller
            // gains by hoisting it.
            const bool called = std::ranges::any_of(function.values, [&](const ManagedValue& value) {
                return value.kind == ValueKind::Call && value.call_signature && value.operands.front() == channel;
            });
            const ManagedValue* constant = nullptr;
            bool uniform = true;
            for (const auto& [caller, call] : found->second) {
                const auto& site = module.functions[caller].values[call.value];
                const auto& argument = parameter < site.call_arguments.size()
                    ? site.call_arguments[parameter].value
                    : std::nullopt;
                const auto* passed = argument
                    ? &module.functions[caller].values[argument->value]
                    : nullptr;
                const bool address = passed && passed->kind == ValueKind::FunctionAddress && called;
                if (!passed || passed->type != incoming.type ||
                    (!address && (passed->kind != ValueKind::ConstantInteger ||
                                  !small_constant(hir_module, *passed))) ||
                    (constant && (passed->kind != constant->kind || passed->callee != constant->callee ||
                                  passed->integer != constant->integer ||
                                  passed->integer_high != constant->integer_high))) {
                    uniform = false;
                    break;
                }
                constant = passed;
            }
            if (!uniform || !constant) continue;
            if (constant->kind == ValueKind::ConstantInteger)
                module.agreed_arguments.push_back({function.source, parameter, constant->type,
                                                   {constant->integer, constant->integer_high}});
            auto value = *constant;
            value.id = {static_cast<std::uint32_t>(function.values.size())};
            value.location = incoming.location;
            value.inline_site.reset();
            value.parameter_index = 0;
            value.slot.reset();
            value.label.reset();
            value.object.reset();
            value.rare = {};
            value.is_volatile_access = false;
            value.effect_input.reset();
            value.effect_output.reset();
            value.operands.clear();
            value.call_arguments.clear();
            value.incoming.clear();
            const auto id = value.id;
            function.values.push_back(std::move(value));
            auto& entry = function.blocks[function.entry.value].values;
            const auto insertion = std::find_if(entry.begin(), entry.end(), [&](ValueId other) {
                return function.values[other.value].kind != ValueKind::Parameter;
            });
            entry.insert(insertion, id);
            replace_value_uses(function, channel, id);
            changed[place] = any = true;
        }
    }
    return any;
}

} // namespace cross::mir
