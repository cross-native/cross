// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls through pointers that can only hold the address of one function.

#include "middle/mir_transform.hpp"

#include <algorithm>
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
            if (callee && module.type(*call.call_signature).function == hir::call_signature(module, callee, {}))
                known.emplace_back(call.id, *callee);
        }
    }
    std::vector<hir::FunctionId> bound;
    for (const auto& [id, callee] : known) {
        auto& call = function.values[id.value];
        call.callee = callee;
        call.call_signature.reset();
        call.bound = true;
        call.operands.erase(call.operands.begin());
        bound.push_back(callee);
    }
    return bound;
}

} // namespace cross::mir
