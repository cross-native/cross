// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls through pointers that can only hold the address of one function, or
// that mostly hold that of one.

#include "middle/mir_transform.hpp"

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
    if (target.result_type != call.type) return false;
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

} // namespace cross::mir
