// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_object_bounds.hpp"

#include "middle/mir_analysis.hpp"
#include "middle/mir_types.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <unordered_set>

namespace cross::mir {
namespace {

using Base = MemoryAddress::Base;
using Wide = __int128;

// The size of a local variable, or of an object that this translation
// defines and no other definition can replace.
std::optional<std::uint64_t> object_size(const ManagedFunction& function, const hir::Module& module,
                                         const TargetInfo& target, Base base, std::uint32_t id) {
    if (base == Base::Slot) return hir::layout_size(module, function.slots[id].type, target);
    const auto& object = module.object(hir::ObjectId{id});
    if ((!object.definition && !object.literal) || object.weak || object.alias_target ||
        object.weakref_target || object.fixed_address) return std::nullopt;
    return hir::layout_size(module, object.type, target);
}

struct Decision {
    ValueId test;
    bool truth{true};
    // VALUE - FIRST is below COUNT. The value is the index of an element, a
    // number of bytes, or, with START, a pointer as its distance from there.
    std::optional<ValueId> value{};
    Wide first{};
    std::uint64_t count{};
    std::optional<std::pair<Base, std::uint32_t>> start{};
    // So many bytes follow before the COUNT of that distance ends.
    std::optional<ValueId> bytes{};
};

// What divides the distance of POINTER from the object where it starts on
// every way, zero if it stays there.
std::uint64_t pointer_step(const ManagedFunction& function, const hir::Module& module, const TargetInfo& target,
                           ValueId pointer) {
    std::uint64_t step = 0;
    std::unordered_set<std::uint32_t> visited;
    std::vector<ValueId> pending{pointer};
    while (!pending.empty()) {
        const auto& value = function.values[pending.back().value];
        pending.pop_back();
        if (!visited.insert(value.id.value).second) continue;
        for (const auto& incoming : value.incoming) pending.push_back(incoming.value);
        if (value.kind != ValueKind::IndexedAddress && value.kind != ValueKind::Cast) continue;
        pending.push_back(value.operands[0]);
        if (value.kind == ValueKind::Cast) continue;
        const auto& index = function.values[value.operands[1].value];
        const auto stride = std::max<std::uint64_t>(
            1, hir::layout_size(module, *module.type(value.type).pointee, target).value_or(1));
        step = std::gcd(step, index.kind == ValueKind::ConstantInteger ? stride * index.integer : stride);
    }
    return step;
}

Decision decide(const ManagedValue& test, const ManagedFunction& function, const hir::Module& module,
                const TargetInfo& target, const AccessAnalysis& accesses) {
    Decision result{test.id};
    const auto pointer = test.operands[0];
    const auto at = accesses.decompose(pointer);
    const auto origin = at.base != Base::Value ? std::optional(std::pair{at.base, at.id})
                                               : accesses.pointer_origin(pointer);
    const auto size = origin ? object_size(function, module, target, origin->first, origin->second) : std::nullopt;
    if (!size || *size == UINT64_MAX) return result;
    const auto refuse = [&] { result.truth = false; return result; };
    const auto& bytes = function.values[test.operands[1].value];
    const bool fixed = at.base != Base::Value && !at.index;
    if (fixed && (at.offset < 0 || static_cast<std::uint64_t>(at.offset) > *size)) return refuse();
    if (bytes.kind != ValueKind::ConstantInteger) {
        result.value = fixed ? bytes.id : pointer;
        result.count = *size - (fixed ? static_cast<std::uint64_t>(at.offset) : 0) + 1;
        if (!fixed) {
            result.start = origin;
            result.bytes = bytes.id;
        }
        return result;
    }
    if (bytes.integer > *size) return refuse();
    const auto last = *size - bytes.integer;
    if (fixed) {
        result.truth = static_cast<std::uint64_t>(at.offset) <= last;
        return result;
    }
    // The indices whose elements lie in the object, among those of the type,
    // or the distances of a pointer in the steps that it takes. Accesses to
    // the members of one record then share a test.
    Wide least = -(Wide{1} << 64), greatest = Wide{1} << 64;
    Wide scale = at.scale, offset = at.offset;
    if (at.base == Base::Value) {
        result.start = origin;
        result.value = at.index ? pointer : ValueId{at.id};
        if (at.index) offset = 0;
        scale = pointer_step(function, module, target, *result.value);
        if (scale == 0) scale = Wide{1} << 64;
    } else {
        const auto type = function.values[at.index->value].type;
        const auto bits = type_bits(module, type);
        const bool is_signed = signed_type(module, type);
        least = is_signed ? -(Wide{1} << (bits - 1)) : 0;
        greatest = (Wide{1} << (bits - is_signed)) - 1;
        result.value = *at.index;
    }
    const auto floor = [&](Wide value) { return value >= 0 ? value / scale : -((scale - 1 - value) / scale); };
    const auto first = std::max(-floor(offset), least), end = std::min(floor(Wide{last} - offset), greatest);
    if (first > end) return refuse();
    if (result.start) {
        result.first = first * scale;
        result.count = static_cast<std::uint64_t>((end - first) * scale + 1);
        return result;
    }
    if (first == least && end == greatest) return Decision{test.id};
    result.first = first;
    result.count = static_cast<std::uint64_t>(end - first + 1);
    return result;
}

} // namespace

bool decide_object_tests(ManagedFunction& function, const hir::Module& module, const TargetInfo& target) {
    if (std::ranges::none_of(function.values, object_test)) return false;
    std::vector<Decision> decisions;
    {
        const AccessAnalysis accesses(function, module, target);
        for (const auto& block : function.blocks)
            for (const auto id : block.values)
                if (const auto& value = function.values[id.value]; object_test(value))
                    decisions.push_back(decide(value, function, module, target, accesses));
    }
    // An address of each object or slot that a pointer starts from.
    std::map<std::pair<Base, std::uint32_t>, ValueId> starts;
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::SlotAddress && value.slot)
            starts.try_emplace({Base::Slot, value.slot->value}, value.id);
        else if (value.kind == ValueKind::GlobalAddress && value.object)
            starts.try_emplace({Base::Object, value.object->value}, value.id);
    }
    const auto uptr = *module.builtin(BuiltinType::Uptr);
    const auto boolean = *module.builtin(BuiltinType::Bool);
    auto next = decisions.begin();
    for (auto& block : function.blocks) {
        std::vector<ValueId> values;
        values.reserve(block.values.size());
        for (const auto id : block.values) {
            if (next == decisions.end() || next->test != id) {
                values.push_back(id);
                continue;
            }
            const auto& plan = *next++;
            const auto add = [&](ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.location = function.values[id.value].location;
                value.inline_site = function.values[id.value].inline_site;
                values.push_back(value.id);
                function.values.push_back(std::move(value));
                return values.back();
            };
            const auto constant = [&](hir::TypeId type, Wide number) {
                ManagedValue value;
                value.kind = ValueKind::ConstantInteger;
                value.type = type;
                value.integer = static_cast<std::uint64_t>(number);
                if (const auto bits = type_bits(module, type); bits < 64)
                    value.integer &= (std::uint64_t{1} << bits) - 1;
                return add(std::move(value));
            };
            const auto binary = [&](BinaryOperation operation, hir::TypeId type, ValueId left, ValueId right) {
                ManagedValue value;
                value.kind = ValueKind::Binary;
                value.binary = operation;
                value.type = type;
                value.operands = {left, right};
                return value;
            };
            const auto address = [&](ValueId of) {
                ManagedValue value;
                value.kind = ValueKind::Cast;
                value.cast = CastOperation::Reinterpret;
                value.type = uptr;
                value.operands = {of};
                return add(std::move(value));
            };
            ManagedValue test;
            test.kind = ValueKind::ConstantInteger;
            test.integer = plan.truth;
            if (plan.value) {
                auto value = *plan.value;
                if (plan.start) {
                    const auto start = add(ManagedValue(function.values[starts.at(*plan.start).value]));
                    value = address(value);
                    value = add(binary(BinaryOperation::Subtract, uptr, value, address(start)));
                }
                const auto type = function.values[value.value].type;
                if (plan.first != 0)
                    value = add(binary(BinaryOperation::Subtract, type, value, constant(type, plan.first)));
                const auto count = constant(type, plan.count);
                test = binary(BinaryOperation::UnsignedLess, boolean, value, count);
                if (plan.bytes) {
                    const auto within = add(std::move(test));
                    const auto room = add(binary(BinaryOperation::Subtract, uptr, count, value));
                    test = binary(BinaryOperation::BitAnd, boolean, within,
                                  add(binary(BinaryOperation::UnsignedLess, boolean, *plan.bytes, room)));
                }
            }
            auto& old = function.values[id.value];
            test.id = id;
            test.type = boolean;
            test.location = old.location;
            test.inline_site = old.inline_site;
            old = std::move(test);
            values.push_back(id);
        }
        block.values = std::move(values);
    }
    return true;
}

} // namespace cross::mir
