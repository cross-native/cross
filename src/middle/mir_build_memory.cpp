// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "common/continuation_task.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/initializer.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_build.hpp"
#include "middle/mir_literals.hpp"
#include "middle/mir_types.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cross::mir {

ValueId ManagedLowerer::global_address(const hir::Object& object,
                       SourceLocation location) {
    if (object.fixed_address) {
        const auto value = constant(UInt128{*object.fixed_address}, hir_.pointer_to(object.type), location);
        // Keep the declaration for the effects check only.
        if (hir_.function(current_.source).effects) current_.values[value.value].object = object.id;
        return value;
    }
    const auto value = add_value(ValueKind::GlobalAddress,
                                 hir_.pointer_to(object.type), location);
    current_.values[value.value].object = object.id;
    return value;
}

// An address index has address width: a narrower index extends by its
// signedness and a wider one keeps its low bits, as in pointer arithmetic.
ValueId ManagedLowerer::address_index(ValueId index, SourceLocation location) {
    if (type_bits(hir_, current_.values[index.value].type) == hir_.address_bits)
        return index;
    return cast(index, *hir_.builtin(BuiltinType::Iptr), location);
}

ValueId ManagedLowerer::indexed_address(ValueId base, ValueId index,
                        hir::TypeId pointee, SourceLocation location) {
    index = address_index(index, location);
    const auto space = hir_.type(current_.values[base.value].type).address_space;
    const auto result_type = hir_.pointer_to(pointee, space);
    if (model_address_space(space)) {
        const auto uptr = *hir_.builtin(BuiltinType::Uptr);
        const auto scale = storage_size(hir_, pointee, target_);
        const auto offset = cast(index, uptr, location);
        const auto delta = scale == 1 ? offset
            : integer_binary(BinaryOperation::Multiply, uptr, offset,
                             constant(UInt128{scale}, uptr, location), location);
        return cast(integer_binary(BinaryOperation::Add, uptr, cast(base, uptr, location),
                                   delta, location), result_type, location);
    }
    const auto value = add_value(ValueKind::IndexedAddress, result_type, location);
    current_.values[value.value].operands = {base, index};
    return value;
}

hir::TypeId ManagedLowerer::qualified_array_element(hir::TypeId array) const {
    const auto& type = hir_.type(array);
    return hir_.add_qualifiers(*type.element, type.is_const, type.is_volatile,
                               type.may_alias);
}

ValueId ManagedLowerer::decay_array_address(ValueId address, hir::TypeId array,
                            SourceLocation location) {
    const auto space = hir_.type(current_.values[address.value].type).address_space;
    return cast(address, hir_.pointer_to(qualified_array_element(array), space), location);
}

const hir::RecordMember* ManagedLowerer::resolve_member(hir::TypeId record_type,
                                        const MemberName& name,
                                        SourceLocation location,
                                        bool diagnose) {
    const auto& type = hir_.type(record_type);
    if (type.kind != hir::Type::Kind::Record || !type.record) {
        if (diagnose) {
            diagnostics_.error(location,
                               "member access requires a record object");
            failed_ = true;
        }
        return nullptr;
    }
    const auto& record = hir_.record(*type.record);
    if (!record.complete) {
        if (diagnose) {
            diagnostics_.error(location,
                               "member access requires a complete record type");
            failed_ = true;
        }
        return nullptr;
    }
    const auto* member = hir_.member(*type.record, name);
    if (!member && diagnose) {
        diagnostics_.error(location,
                           "record '" + record.source_name +
                               "' has no member named '" +
                               name.spelling + "'");
        failed_ = true;
    }
    return member;
}

hir::TypeId ManagedLowerer::qualified_member_type(hir::TypeId record_type,
                                  const hir::RecordMember& member) {
    const auto& owner = hir_.type(record_type);
    return hir_.add_qualifiers(member.type, owner.is_const,
                               owner.is_volatile, owner.may_alias);
}

// The unsigned type through which code accesses a bit-field that BYTES
// bytes hold; u8 where no one type covers them.
hir::TypeId ManagedLowerer::bit_field_storage_type(hir::TypeId member_type, unsigned bytes) {
    const auto& source = hir_.type(member_type);
    BuiltinType storage = BuiltinType::U8;
    switch (bytes * 8U) {
    case 8: storage = BuiltinType::U8; break;
    case 16: storage = BuiltinType::U16; break;
    case 32: storage = BuiltinType::U32; break;
    case 64:
        storage = source.builtin == BuiltinType::Iptr ||
                          source.builtin == BuiltinType::Uptr
                      ? BuiltinType::Uptr
                      : BuiltinType::U64;
        break;
    case 128: storage = BuiltinType::U128; break;
    default: break;
    }
    const auto order = source.byte_order;
    const auto is_volatile = source.is_volatile;
    const auto type = hir_.with_byte_order(*hir_.builtin(storage), order);
    return hir_.add_qualifiers(type, false, is_volatile);
}

ManagedLowerer::LocalBinding ManagedLowerer::compound_storage(hir::TypeId type, SourceLocation location, bool is_volatile) {
    const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
    current_.slots.push_back({slot, location, type,
        "$compound." + std::to_string(slot.value), std::nullopt, is_volatile, true, false,
        is_volatile ? 1U : unit_slot_alignment(type), std::nullopt});
    add_scope_slot(slot);
    (void)lifetime(ValueKind::LifetimeStart, slot, location);
    return {slot, type, std::nullopt, std::nullopt};
}

ContinuationTask<std::optional<ManagedLowerer::DesignatorAddress>> ManagedLowerer::lower_designator_address_async(
    const Expr& expression, ObjectAccess access) {
    if (expression.kind == Expr::Kind::Parenthesized &&
        expression.left) {
        co_return co_await lower_designator_address_async(*expression.left, access);
    }
    if (expression.kind == Expr::Kind::CompoundLiteral && expression.type && expression.left) {
        // An unnamed object of the enclosing block, initialized anew on
        // each evaluation.
        const auto type = hir_.intern_type(expression.type);
        if (!managed_object_type(hir_, type)) co_return std::nullopt;
        const auto binding = compound_storage(type, expression.location, expression.type->is_volatile);
        // Braces may enclose a scalar's value or a u8 array's string.
        const auto* value = initializer::unbrace(*expression.left, hir_, type).value;
        if (!value || value == expression.left.get()) {
            (void)initialize_aggregate(binding, *expression.left);
        } else if (array_type(hir_, type)) {
            (void)initialize_string_array(binding, *value);
        } else {
            const auto stored = co_await lower_expression_async(*value, type);
            if (!stored) co_return std::nullopt;
            (void)store_slot(binding, *stored, expression.location);
        }
        co_return DesignatorAddress{slot_address(binding, expression.location),
            type, storage_alignment(hir_, type, target_)};
    }
    if (expression.kind == Expr::Kind::Name) {
        if (unbound_naked_parameter(expression)) co_return std::nullopt;
        if (const auto* local = find_local(name_key(expression))) {
            if (local->dynamic_address) {
                co_return DesignatorAddress{
                    cast(*local->dynamic_address,
                         hir_.pointer_to(local->type),
                         expression.location),
                    local->type,
                    storage_alignment(hir_, local->type, target_)};
            }
            if (current_.slots[local->slot.value].physical_location) {
                co_return std::nullopt;
            }
            co_return DesignatorAddress{
                slot_address(*local, expression.location), local->type,
                storage_alignment(hir_, local->type, target_)};
        }
        if (const auto* object = resolve_object(expression);
            object && global_object(*object)) {
            co_return DesignatorAddress{
                global_address(*object, expression.location), object->type,
                storage_alignment(hir_, object->type, target_)};
        }
        co_return std::nullopt;
    }
    if (expression.kind == Expr::Kind::Unary &&
        expression.text == "*" && expression.left) {
        auto address = co_await lower_expression_async(*expression.left);
        if (!address) co_return std::nullopt;
        const auto& pointer =
            hir_.type(current_.values[address->value].type);
        if (pointer.kind != hir::Type::Kind::Pointer ||
            !pointer.pointee) {
            co_return std::nullopt;
        }
        co_return DesignatorAddress{
            *address, *pointer.pointee,
            access_alignment(hir_, *pointer.pointee, target_)};
    }
    if (expression.kind == Expr::Kind::Binary &&
        expression.text == "index" && expression.left &&
        expression.right) {
        std::optional<ValueId> base;
        hir::TypeId element{};
        unsigned base_alignment{1};
        // Classify without evaluating first. A pointer-valued member is
        // not an array designator, and probing its address would execute
        // a side-effecting base twice before the fallback value load.
        const auto aggregate_type = designator_type(*expression.left, nullptr, access);
        if (aggregate_type && vector_type(hir_, *aggregate_type)) {
            const auto lane = co_await lower_vector_lane_async(expression, true);
            co_return lane ? lane->memory : std::nullopt;
        }
        std::optional<ValueId> dynamic_count;
        std::uint64_t fixed_count{};
        std::optional<hir::RecordId> record;
        std::optional<std::uint64_t> record_offset;
        std::uint32_t begin{}, end{};
        if (aggregate_type && array_type(hir_, *aggregate_type)) {
            const auto aggregate = co_await lower_designator_address_async(*expression.left, access);
            if (!aggregate) co_return std::nullopt;
            fixed_count = hir_.type(aggregate->type).lanes;
            if (fixed_count == 0) {
                const auto name = local_name(*expression.left);
                const auto* local = name ? find_local(*name) : nullptr;
                if (local && local->dynamic_address)
                    dynamic_count = dynamic_counts_.at(local->dynamic_address->value);
            }
            element = qualified_array_element(aggregate->type);
            record = aggregate->record;
            record_offset = aggregate->record_offset;
            begin = aggregate->record_begin;
            end = aggregate->record_end;
            base = decay_array_address(aggregate->address,
                                       aggregate->type,
                                       expression.location);
            base_alignment = aggregate->alignment;
        } else {
            base = co_await lower_expression_async(*expression.left);
            if (!base) co_return std::nullopt;
            const auto& pointer =
                hir_.type(current_.values[base->value].type);
            if (pointer.kind != hir::Type::Kind::Pointer ||
                !pointer.pointee) {
                co_return std::nullopt;
            }
            element = *pointer.pointee;
            base_alignment =
                access_alignment(hir_, element, target_);
        }
        auto index = co_await lower_expression_async(*expression.right);
        if (!index ||
            !integer_type(hir_, current_.values[index->value].type)) {
            co_return std::nullopt;
        }
        if (bounds_checks_ && (fixed_count != 0 || dynamic_count))
            require_subscript_in_bounds(*index, fixed_count, dynamic_count,
                                        &expression == one_past_subscript_,
                                        expression.location);
        // A constant index preserves the alignment of its displacement.
        // For a variable index only the element stride is guaranteed.
        if (base_alignment > 1 && aggregate_type && array_type(hir_, *aggregate_type)) {
            const auto offset = element_offset(0, *index, element);
            const auto step = offset ? *offset : storage_size(hir_, element, target_);
            base_alignment = static_cast<unsigned>(std::gcd<std::uint64_t>(base_alignment, step));
        }
        if (hir_.type(element).may_alias) record.reset();
        co_return DesignatorAddress{
            indexed_address(*base, *index, element,
                            expression.location),
            element, base_alignment, std::nullopt, record,
            record ? element_offset(record_offset, *index, element) : std::nullopt, begin, end};
    }
    if (expression.kind == Expr::Kind::Binary &&
        (expression.text == "member" ||
         expression.text == "pointer_member") &&
        expression.left && expression.right &&
        expression.right->kind == Expr::Kind::Name) {
        std::optional<DesignatorAddress> base;
        if (expression.text == "member") {
            base = co_await lower_designator_address_async(*expression.left, access);
        } else {
            auto address = co_await lower_expression_async(*expression.left);
            if (address) {
                const auto& pointer =
                    hir_.type(current_.values[address->value].type);
                if (pointer.kind == hir::Type::Kind::Pointer &&
                    pointer.pointee) {
                    base = DesignatorAddress{
                        *address, *pointer.pointee,
                        access_alignment(hir_, *pointer.pointee,
                                         target_)};
                }
            }
        }
        if (!base) {
            if (access == ObjectAccess::Designator && expression.text == "member" &&
                designator_type(*expression.left, nullptr, ObjectAccess::Value)) {
                diagnostics_.error(expression.location,
                    "a member of a record value is not an object designator");
                failed_ = true;
            }
            co_return std::nullopt;
        }
        const auto* member = resolve_member(
            base->type, member_name(*expression.right),
            expression.right->location);
        if (!member) co_return std::nullopt;
        const auto member_type =
            qualified_member_type(base->type, *member);
        const auto space = hir_.type(current_.values[base->address.value].type).address_space;
        auto address = cast(
            base->address,
            hir_.pointer_to(*hir_.builtin(BuiltinType::U8), space),
            expression.location);
        if (member->offset != 0) {
            const auto offset = constant(
                member->offset, *hir_.builtin(BuiltinType::Uptr),
                expression.location);
            address = indexed_address(
                address, offset, *hir_.builtin(BuiltinType::U8),
                expression.location);
        }
        const auto address_type = member->bit_width
                                      ? bit_field_storage_type(member_type, member->unit_bytes)
                                      : member_type;
        address = cast(address, hir_.pointer_to(address_type, space), expression.location);
        const auto& owner = hir_.type(base->type);
        // The elements of a flexible array are not part of the record.
        const auto& flexible = hir_.record(*owner.record).flexible;
        const bool outside = owner.may_alias || (flexible && member == &*flexible);
        std::optional<std::uint64_t> member_offset = member->offset;
        if (base->record) {
            member_offset = base->record_offset
                ? std::optional(*base->record_offset + member->offset) : std::nullopt;
        }
        auto begin = base->record_begin, end = base->record_end;
        if (member_offset) {
            const auto size = member->bit_width ? member->unit_bytes
                : hir::layout_size(hir_, member->type, target_).value_or(0);
            const bool known = !outside && *member_offset + size <= std::numeric_limits<std::uint32_t>::max();
            begin = known ? static_cast<std::uint32_t>(*member_offset) : 0;
            end = known ? static_cast<std::uint32_t>(*member_offset + size) : 0;
        }
        // Keep stronger alignment for block transfers when it buys
        // a single access. In a record the other end need not have
        // more than ABI word alignment, unlike a private slot.
        auto alignment = std::min(base->alignment, member->alignment);
        if (base->alignment > alignment) {
            const auto unit = std::min(unit_slot_alignment(member_type), hir_.address_bits / 8U);
            const auto proven = std::gcd<std::uint64_t>(base->alignment, member->offset);
            alignment = std::max(alignment, std::min(unit, static_cast<unsigned>(proven)));
        }
        co_return DesignatorAddress{
            address, member_type, alignment,
            member->bit_width
                ? std::optional<BitFieldAccess>(BitFieldAccess{
                      *member->bit_width, member->bit_offset, member->unit_bytes})
                : std::nullopt,
            outside ? std::nullopt : base->record ? base->record : owner.record,
            outside ? std::nullopt : member_offset, begin, end};
    }
    if (access == ObjectAccess::Value) {
        const auto type = infer_type(expression);
        if (type && record_value_type(hir_, *type)) {
            const auto value = co_await lower_expression_async(expression);
            if (!value) co_return std::nullopt;
            // A record SSA result has no source designator. Give this
            // occurrence a typed storage home for common member/bit-field
            // projection; target ABI lowering still owns its transport.
            const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
            current_.slots.push_back({slot, expression.location, *type,
                "$record.value." + std::to_string(slot.value), std::nullopt,
                false, true, false, storage_alignment(hir_, *type, target_), std::nullopt});
            add_scope_slot(slot);
            (void)lifetime(ValueKind::LifetimeStart, slot, expression.location);
            const LocalBinding temporary{slot, *type, std::nullopt, std::nullopt};
            (void)store_slot(temporary, *value, expression.location);
            co_return DesignatorAddress{slot_address(temporary, expression.location),
                *type, storage_alignment(hir_, *type, target_)};
        }
    }
    co_return std::nullopt;
}

std::optional<ManagedLowerer::DesignatorAddress> ManagedLowerer::lower_designator_address(
    const Expr& expression, ObjectAccess access) {
    return lower_designator_address_async(expression, access).run();
}

std::optional<hir::TypeId> ManagedLowerer::designator_type(
    const Expr& expression, bool* is_bit_field,
    ObjectAccess access) {
    if (is_bit_field) *is_bit_field = false;
    if (expression.kind == Expr::Kind::Parenthesized &&
        expression.left) {
        return designator_type(*expression.left, is_bit_field, access);
    }
    if (expression.kind == Expr::Kind::CompoundLiteral && expression.type)
        return hir_.intern_type(expression.type);
    if (expression.kind == Expr::Kind::Name) {
        if (const auto* local = find_local(name_key(expression))) {
            return local->type;
        }
        if (const auto* object = resolve_object(expression);
            object && global_object(*object)) {
            return object->type;
        }
        return std::nullopt;
    }
    if (expression.kind == Expr::Kind::Unary &&
        expression.text == "*" && expression.left) {
        const auto pointer_id = infer_type(*expression.left);
        if (!pointer_id) return std::nullopt;
        const auto& pointer = hir_.type(*pointer_id);
        return pointer.kind == hir::Type::Kind::Pointer &&
                       pointer.pointee
                   ? pointer.pointee
                   : std::nullopt;
    }
    if (expression.kind == Expr::Kind::Binary &&
        expression.text == "index" && expression.left) {
        const auto pointer_id = infer_type(*expression.left);
        if (!pointer_id) return std::nullopt;
        if (vector_type(hir_, *pointer_id) && designator_type(*expression.left)) {
            return qualified_array_element(*pointer_id);
        }
        const auto& pointer = hir_.type(*pointer_id);
        return pointer.kind == hir::Type::Kind::Pointer &&
                       pointer.pointee
                   ? pointer.pointee
                   : std::nullopt;
    }
    if (expression.kind == Expr::Kind::Binary &&
        (expression.text == "member" ||
         expression.text == "pointer_member") &&
        expression.left && expression.right &&
        expression.right->kind == Expr::Kind::Name) {
        auto owner = expression.text == "pointer_member"
                         ? infer_type(*expression.left)
                         : designator_type(*expression.left, nullptr, access);
        if (!owner) return std::nullopt;
        if (expression.text == "pointer_member") {
            const auto& pointer = hir_.type(*owner);
            if (pointer.kind != hir::Type::Kind::Pointer ||
                !pointer.pointee) {
                return std::nullopt;
            }
            owner = pointer.pointee;
        }
        const auto* member = resolve_member(
            *owner, member_name(*expression.right),
            expression.right->location, false);
        if (member && is_bit_field) {
            *is_bit_field = member->bit_width.has_value();
        }
        return member ? std::optional<hir::TypeId>(
                            qualified_member_type(*owner, *member))
                      : std::nullopt;
    }
    if (access == ObjectAccess::Value) {
        const auto type = infer_type(expression);
        if (type && record_value_type(hir_, *type)) return type;
    }
    return std::nullopt;
}

const Expr* ManagedLowerer::vector_lane_expression(const Expr& expression) {
    const auto* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left) {
        node = node->left.get();
    }
    if (node->kind != Expr::Kind::Binary || node->text != "index" ||
        !node->left || !node->right) return nullptr;
    const auto type = infer_type(*node->left);
    return type && vector_type(hir_, *type) ? node : nullptr;
}

ContinuationTask<std::optional<ManagedLowerer::VectorLane>> ManagedLowerer::lower_vector_lane_async(const Expr& expression,
                                            bool require_address) {
    const auto type = designator_type(*expression.left);
    if (!type || !vector_type(hir_, *type)) co_return std::nullopt;
    const auto lanes = hir_.type(*type).lanes;
    const auto element = qualified_array_element(*type);
    std::optional<LocalBinding> local;
    std::optional<DesignatorAddress> memory;
    const auto name = local_name(*expression.left);
    const auto* binding = name ? find_local(*name) : nullptr;
    // Keep ordinary and hard-bound vector cells in SSA. Volatile memory
    // lanes instead use scalar addresses, without widening an access to
    // the whole vector. A physical register has no memory address.
    if (!require_address && binding && !binding->dynamic_address &&
        (!hir_.type(*type).is_volatile ||
         current_.slots[binding->slot.value].physical_location)) {
        local = *binding;
    } else {
        memory = co_await lower_designator_address_async(*expression.left);
        if (!memory) co_return std::nullopt;
    }
    const auto index = co_await lower_expression_async(*expression.right);
    if (!index || !integer_type(hir_, current_.values[index->value].type)) {
        co_return std::nullopt;
    }
    const auto& value = current_.values[index->value];
    const auto literal = patch_initial(*expression.right, hir_.address_bits);
    if ((literal && (literal->value.high != 0 || literal->value.low >= lanes)) ||
        (value.kind == ValueKind::ConstantInteger &&
         (value.integer_high != 0 || value.integer >= lanes))) {
        diagnostics_.error(expression.right->location,
                           "fixed-vector lane index is out of range");
        failed_ = true;
        co_return std::nullopt;
    }
    if (memory) {
        const auto base = cast(memory->address, hir_.pointer_to(element),
                               expression.location);
        memory->address = indexed_address(base, *index, element,
                                           expression.location);
        if (memory->record)
            memory->record_offset = element_offset(memory->record_offset, *index, element);
        memory->type = element;
        memory->alignment = std::min(memory->alignment,
                                     storage_alignment(hir_, element, target_));
    }
    co_return VectorLane{local, memory, *index, element, {expression.rare->known_vector_lane}};
}

std::optional<ManagedLowerer::VectorLane> ManagedLowerer::lower_vector_lane(const Expr& expression,
                                            bool require_address) {
    return lower_vector_lane_async(expression, require_address).run();
}

std::optional<ValueId> ManagedLowerer::load_vector_lane(const VectorLane& lane,
                                         SourceLocation location) {
    if (lane.memory) {
        return load_pointer(lane.memory->address, location,
                            lane.memory->alignment, accessed_record(*lane.memory));
    }
    const auto vector = load_slot(*lane.local, location);
    current_.values[vector.value].lane_access = lane.access;
    const auto value = add_value(
        ValueKind::ExtractElement,
        *hir_.type(current_.values[vector.value].type).element, location);
    current_.values[value.value].operands = {vector, lane.index};
    return value;
}

std::optional<ValueId> ManagedLowerer::store_vector_lane(const VectorLane& lane,
                                          ValueId value,
                                          SourceLocation location) {
    if (hir_.type(lane.element_type).is_const) return std::nullopt;
    value = assignment_cast(value, lane.element_type, location);
    if (lane.memory) {
        if (!store_pointer(lane.memory->address, value, location,
                           lane.memory->alignment, accessed_record(*lane.memory))) {
            return std::nullopt;
        }
    } else {
        // The RHS may have changed other lanes. Reload the current cell
        // before inserting only the remembered destination lane.
        const auto vector = load_slot(*lane.local, location);
        current_.values[vector.value].partial_update_read = true;
        const auto inserted = add_value(ValueKind::InsertElement,
                                         lane.local->type, location);
        current_.values[inserted.value].operands = {vector, lane.index, value};
        const auto store = store_slot(*lane.local, inserted, location);
        current_.values[store.value].lane_access = lane.access;
    }
    return value;
}

ContinuationTask<std::optional<ManagedLowerer::AtomicLvalue>> ManagedLowerer::lower_atomic_lvalue_async(
    const Expr& expression) {
    const auto object_type = designator_type(expression);
    if (!object_type || !atomic_object_type(hir_, *object_type)) {
        co_return std::nullopt;
    }
    const auto& object = hir_.type(*object_type);
    // Lowering adds types, which may move this one.
    const bool is_volatile = object.is_volatile;
    if (object.is_const) {
        diagnostics_.error(expression.location,
                           "cannot modify a const atomic object");
        failed_ = true;
        co_return std::nullopt;
    }
    if (!lock_free_atomic_type(hir_.unqualified(*object_type))) {
        diagnostics_.error(
            expression.location,
            "selected target '" + std::string(target_.architecture) +
                "' has no runtime-free atomic operation for " +
                hir::type_name(hir_, hir_.unqualified(*object_type)));
        failed_ = true;
        co_return std::nullopt;
    }

    if (auto designator = co_await lower_designator_address_async(expression)) {
        const auto natural = static_cast<unsigned>(
            hir::natural_alignment(hir_, *object_type, target_).value_or(1));
        if (designator->alignment < natural) {
            diagnostics_.error(
                expression.location,
                "an atomic object cannot be accessed through an under-aligned packed member or type");
            failed_ = true;
            co_return std::nullopt;
        }
        co_return AtomicLvalue{designator->address, *object_type,
                            is_volatile};
    }

    const Expr* source = &expression;
    while (source->kind == Expr::Kind::Parenthesized && source->left) {
        source = source->left.get();
    }
    std::optional<ValueId> address;
    if (source->kind == Expr::Kind::Name) {
        if (const auto* local = find_local(name_key(*source))) {
            if (current_.slots[local->slot.value].physical_location) {
                diagnostics_.error(
                    source->location,
                    "an atomic object cannot be bound to a machine register");
                failed_ = true;
                co_return std::nullopt;
            }
            address = slot_address(*local, source->location);
        } else if (const auto* global = resolve_object(*source);
                   global && global_scalar(*global)) {
            address = global_address(*global, source->location);
        }
    } else if (source->kind == Expr::Kind::Unary &&
               source->text == "*" && source->left) {
        address = co_await lower_expression_async(*source->left);
    } else if (source->kind == Expr::Kind::Binary &&
               source->text == "index" && source->left &&
               source->right) {
        auto base = co_await lower_expression_async(*source->left);
        auto index = co_await lower_expression_async(*source->right);
        if (base && index &&
            integer_type(hir_, current_.values[index->value].type)) {
            address = indexed_address(*base, *index, *object_type,
                                      source->location);
        }
    }
    if (!address) co_return std::nullopt;
    co_return AtomicLvalue{*address, *object_type, is_volatile};
}

std::optional<ManagedLowerer::AtomicLvalue> ManagedLowerer::lower_atomic_lvalue(
    const Expr& expression) {
    return lower_atomic_lvalue_async(expression).run();
}

std::optional<ByteOrder> ManagedLowerer::scalar_storage_order(hir::TypeId type) const {
    const auto& source = hir_.type(type);
    if (source.kind == hir::Type::Kind::Builtin) return source.byte_order;
    if (const auto* space = model_address_space(source.address_space)) return space->byte_order;
    return {};
}

bool ManagedLowerer::reverses_bytes(hir::TypeId type) const {
    const auto order = scalar_storage_order(type);
    return order && *order != target_.data_layout.byte_order;
}

bool ManagedLowerer::reversed_extended_float(hir::TypeId type) const {
    const auto& source = hir_.type(type);
    return source.kind == hir::Type::Kind::Builtin && source.builtin == BuiltinType::F80 &&
        !source.is_atomic && reverses_bytes(type) &&
        hir::natural_size(hir_, type, target_) == 16;
}

hir::TypeId ManagedLowerer::extended_float_image(hir::TypeId type, bool read) {
    const auto source = hir_.type(type);
    return hir_.add_qualifiers(*hir_.builtin(BuiltinType::F128),
        read && source.is_const, source.is_volatile, source.may_alias);
}

ValueId ManagedLowerer::value_view(ValueId source, hir::TypeId type, SourceLocation location) {
    if (current_.values[source.value].type == type) return source;
    const auto value = add_value(ValueKind::Cast, type, location);
    current_.values[value.value].cast = CastOperation::Reinterpret;
    current_.values[value.value].operands = {source};
    return value;
}

ValueId ManagedLowerer::bitwise_origin(ValueId source) const {
    for (;;) {
        const auto& value = current_.values[source.value];
        if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret)
            return source;
        const auto from = value.operands.front();
        if (type_bits(hir_, current_.values[from.value].type) != type_bits(hir_, value.type))
            return source;
        source = from;
    }
}

std::optional<ValueId> ManagedLowerer::unswapped(ValueId source) const {
    const auto& value = current_.values[bitwise_origin(source).value];
    if (value.kind == ValueKind::Intrinsic && value.intrinsic == IntrinsicOperation::Bswap)
        return value.operands.front();
    return std::nullopt;
}

ValueId ManagedLowerer::storage_order(ValueId source, hir::TypeId type, SourceLocation location) {
    if (!reverses_bytes(type)) return source;
    if (const auto previous = unswapped(source))
        return value_view(*previous, type, location);
    BuiltinType carrier;
    switch (type_bits(hir_, type)) {
    case 16: carrier = BuiltinType::U16; break;
    case 32: carrier = BuiltinType::U32; break;
    case 64: carrier = BuiltinType::U64; break;
    case 80:
    case 128: carrier = BuiltinType::U128; break;
    default:
        diagnostics_.error(location, "target cannot reverse this scalar storage width");
        failed_ = true;
        return source;
    }
    const auto image = *hir_.builtin(carrier);
    source = value_view(source, image, location);
    const auto value = add_value(ValueKind::Intrinsic, image, location);
    current_.values[value.value].intrinsic = IntrinsicOperation::Bswap;
    current_.values[value.value].operands = {source};
    // The 80-bit payload precedes the padding in memory. Its image
    // occupies the low bits on entry to the swap and the high bits
    // afterwards.
    const auto bits = type_bits(hir_, type) == 80
        ? integer_binary(BinaryOperation::ShiftRightLogical, image, value,
                         constant(UInt128{48}, image, location), location)
        : value;
    return value_view(bits, type, location);
}

ValueId ManagedLowerer::store_extended_float(ValueId address, hir::TypeId type, ValueId source,
                             SourceLocation location, unsigned alignment, AccessPath path) {
    const auto image = extended_float_image(type, false);
    const auto raw = value_view(storage_order(assignment_cast(source, type, location), type, location),
                                image, location);
    const auto image_address = value_view(address, hir_.pointer_to(image), location);
    const auto stored = store_pointer(image_address, raw, location, pointee_alignment(type, alignment), path);
    current_.values[stored->value].type_classes = lvalue_classes(type, address);
    return *stored;
}

ValueId ManagedLowerer::atomic_operation(AtomicOperation operation, hir::TypeId type,
                         std::vector<ValueId> operands,
                         MemoryOrder order, SourceLocation location,
                         MemoryOrder failure,
                         bool is_volatile) {
    const bool fence = operation == AtomicOperation::ThreadFence ||
                       operation == AtomicOperation::SignalFence;
    if (!fence && !operands.empty() &&
        operands.front().value < current_.values.size()) {
        operands.front() = access_address(operands.front(), location);
        if (operation == AtomicOperation::CompareExchange)
            operands[1] = access_address(operands[1], location);
        const auto& pointer = hir_.type(
            current_.values[operands.front().value].type);
        if (pointer.kind == hir::Type::Kind::Pointer && pointer.pointee &&
            atomic_object_type(hir_, *pointer.pointee)) {
            const auto value_type = hir_.unqualified(*pointer.pointee);
            if (!lock_free_atomic_type(value_type)) {
                diagnostics_.error(
                    location,
                    "selected target '" + std::string(target_.architecture) +
                        "' has no runtime-free atomic operation for " +
                        hir::type_name(hir_, value_type));
                failed_ = true;
            }
            require_within_object(operands.front(), value_type, location);
        }
    }
    const auto value_index = operation == AtomicOperation::CompareExchange ? 2U : 1U;
    if (operation == AtomicOperation::Store || operation == AtomicOperation::Exchange ||
        operation == AtomicOperation::CompareExchange) {
        const auto stored_type = current_.values[operands[value_index].value].type;
        operands[value_index] = storage_order(operands[value_index], stored_type, location);
    }
    const auto value = add_effectful(ValueKind::Atomic, type, location);
    auto& atomic = current_.values[value.value];
    atomic.atomic = operation;
    atomic.memory_order = order;
    atomic.failure_order = failure;
    atomic.operands = std::move(operands);
    atomic.is_volatile_access = is_volatile;
    return operation == AtomicOperation::Load || operation == AtomicOperation::Exchange
        ? storage_order(value, type, location) : value;
}

ValueId ManagedLowerer::load_slot(const LocalBinding& binding, SourceLocation location) {
    if (reversed_extended_float(binding.type))
        return *load_pointer(slot_address(binding, location), location);
    if (atomic_object_type(hir_, binding.type)) {
        const auto value_type = hir_.unqualified(binding.type);
        const auto address = slot_address(binding, location);
        return atomic_operation(
            AtomicOperation::Load, value_type,
            {address}, MemoryOrder::SeqCst,
            location, MemoryOrder::SeqCst,
            hir_.type(binding.type).is_volatile);
    }
    const auto value = add_effectful(ValueKind::Load, binding.type, location);
    current_.values[value.value].slot = binding.slot;
    current_.values[value.value].type_classes = lvalue_classes(binding.type);
    current_.values[value.value].is_volatile_access =
        current_.slots[binding.slot.value].is_volatile;
    return storage_order(value, binding.type, location);
}

ValueId ManagedLowerer::store_slot(const LocalBinding& binding, ValueId source,
                   SourceLocation location, const Expr* output_operand) {
    const auto& slot = current_.slots[binding.slot.value];
    if (!naked_ && slot.physical_location) {
        const auto* view = find_register(target_, *slot.physical_location);
        if (view && view->managed_read_only()) {
            diagnostics_.error(output_operand ? output_operand->location : location,
                               "cannot write read-only register '" + *slot.physical_location + "'");
            failed_ = true;
            return source;
        }
    }
    if (reversed_extended_float(binding.type))
        return store_extended_float(slot_address(binding, location), binding.type, source, location, 0);
    if (atomic_object_type(hir_, binding.type)) {
        const auto value_type = hir_.unqualified(binding.type);
        source = cast(source, value_type, location);
        return atomic_operation(
            AtomicOperation::Store, *hir_.builtin(BuiltinType::Void),
            {slot_address(binding, location), source},
            MemoryOrder::SeqCst, location, MemoryOrder::SeqCst,
            hir_.type(binding.type).is_volatile);
    }
    source = assignment_cast(source, binding.type, location);
    source = storage_order(source, binding.type, location);
    const auto value = add_effectful(ValueKind::Store,
                                     *hir_.builtin(BuiltinType::Void), location);
    auto& store = current_.values[value.value];
    store.slot = binding.slot;
    store.type_classes = lvalue_classes(binding.type);
    store.is_volatile_access =
        current_.slots[binding.slot.value].is_volatile;
    store.operands.push_back(source);
    return value;
}

ValueId ManagedLowerer::load_global(const hir::Object& object, SourceLocation location) {
    // A fixed address, or a type whose alignment a typedef lowers, is
    // accessed through the object's address, which carries it.
    if ((object.fixed_address && !(naked_ && target_.instruction_model && target_.instruction_model->fixed_operands)) ||
        pointee_alignment(object.type, 0) != 0 ||
        reversed_extended_float(object.type))
        return *load_pointer(global_address(object, location), location);
    if (atomic_object_type(hir_, object.type)) {
        const auto value_type = hir_.unqualified(object.type);
        const auto address = global_address(object, location);
        return atomic_operation(
            AtomicOperation::Load, value_type,
            {address}, MemoryOrder::SeqCst,
            location, MemoryOrder::SeqCst,
            hir_.type(object.type).is_volatile);
    }
    const auto value = add_effectful(ValueKind::GlobalLoad, object.type, location);
    auto& load = current_.values[value.value];
    load.object = object.id;
    load.type_classes = lvalue_classes(object.type);
    load.is_volatile_access = hir_.type(object.type).is_volatile;
    return storage_order(value, object.type, location);
}

ValueId ManagedLowerer::store_global(const hir::Object& object, ValueId source,
                     SourceLocation location) {
    if ((object.fixed_address && !(naked_ && target_.instruction_model && target_.instruction_model->fixed_operands)) ||
        pointee_alignment(object.type, 0) != 0 ||
        reversed_extended_float(object.type))
        return *store_pointer(global_address(object, location), source, location);
    if (atomic_object_type(hir_, object.type)) {
        const auto value_type = hir_.unqualified(object.type);
        source = cast(source, value_type, location);
        return atomic_operation(
            AtomicOperation::Store, *hir_.builtin(BuiltinType::Void),
            {global_address(object, location), source},
            MemoryOrder::SeqCst, location, MemoryOrder::SeqCst,
            hir_.type(object.type).is_volatile);
    }
    source = assignment_cast(source, object.type, location);
    source = storage_order(source, object.type, location);
    const auto value = add_effectful(ValueKind::GlobalStore,
                                     *hir_.builtin(BuiltinType::Void), location);
    auto& store = current_.values[value.value];
    store.object = object.id;
    store.type_classes = lvalue_classes(object.type);
    store.is_volatile_access = hir_.type(object.type).is_volatile;
    store.operands.push_back(source);
    return value;
}

std::optional<ValueId> ManagedLowerer::load_indexed(ValueId base, ValueId index,
                                    SourceLocation location) {
    const auto& pointer = hir_.type(current_.values[base.value].type);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee ||
        !integer_type(hir_, current_.values[index.value].type)) {
        return std::nullopt;
    }
    if (model_address_space(pointer.address_space) || reversed_extended_float(*pointer.pointee) || object_checks_)
        return load_pointer(indexed_address(base, index, *pointer.pointee, location), location);
    if (array_type(hir_, *pointer.pointee)) {
        const auto address = indexed_address(base, index, *pointer.pointee,
                                             location);
        return decay_array_address(address, *pointer.pointee, location);
    }
    if (!managed_value_type(hir_, *pointer.pointee)) {
        return std::nullopt;
    }
    if (atomic_object_type(hir_, *pointer.pointee)) {
        const auto pointee = *pointer.pointee;
        const auto is_volatile = hir_.type(pointee).is_volatile;
        const auto address = indexed_address(base, index,
                                             pointee, location);
        return atomic_operation(
            AtomicOperation::Load,
            hir_.unqualified(pointee), {address},
            MemoryOrder::SeqCst, location, MemoryOrder::SeqCst,
            is_volatile);
    }
    index = address_index(index, location);
    const auto value = add_effectful(ValueKind::IndexedLoad, *pointer.pointee,
                                     location);
    auto& load = current_.values[value.value];
    load.operands = {base, index};
    load.type_classes = lvalue_classes(*pointer.pointee, base);
    load.is_volatile_access = hir_.type(*pointer.pointee).is_volatile;
    return storage_order(value, *pointer.pointee, location);
}

// `path`: the record or union whose object the source lvalue accesses
// (ManagedValue::access_record).
std::optional<ValueId> ManagedLowerer::load_pointer(ValueId address, SourceLocation location,
                                    unsigned alignment, AccessPath path) {
    address = access_address(address, location);
    const auto& pointer = hir_.type(current_.values[address.value].type);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee) {
        return std::nullopt;
    }
    // A record's value is of its unqualified type: a const record loads
    // through an unqualified pointer, so no conversion copies the value.
    if (const auto& pointee = hir_.type(*pointer.pointee);
        pointee.is_const && !pointee.is_volatile &&
        record_value_type(hir_, *pointer.pointee)) {
        const auto natural = pointee_alignment(*pointer.pointee, alignment);
        auto unqualified = pointer;
        unqualified.pointee = hir_.add_qualifiers(hir_.unqualified(*pointer.pointee), false,
                                                  false, pointee.may_alias);
        const auto type = hir_.pointer_to(*unqualified.pointee, pointer.address_space);
        return load_pointer(cast(address, type, location), location, natural, path);
    }
    if (array_type(hir_, *pointer.pointee)) {
        return decay_array_address(address, *pointer.pointee, location);
    }
    if (!managed_value_type(hir_, *pointer.pointee)) {
        return std::nullopt;
    }
    if (reversed_extended_float(*pointer.pointee)) {
        const auto type = *pointer.pointee;
        const auto image = extended_float_image(type, true);
        const auto raw_address = value_view(address, hir_.pointer_to(image), location);
        const auto raw = load_pointer(raw_address, location, pointee_alignment(type, alignment), path);
        if (!raw) return std::nullopt;
        current_.values[raw->value].type_classes = lvalue_classes(type, address);
        return storage_order(value_view(*raw, type, location), type, location);
    }
    if (atomic_object_type(hir_, *pointer.pointee)) {
        const auto pointee = *pointer.pointee;
        if (!atomic_alignment(pointee, alignment, location)) return std::nullopt;
        const auto is_volatile = hir_.type(pointee).is_volatile;
        return atomic_operation(
            AtomicOperation::Load,
            hir_.unqualified(pointee), {address},
            MemoryOrder::SeqCst, location, MemoryOrder::SeqCst,
            is_volatile);
    }
    require_within_object(address, *pointer.pointee, location);
    const auto value = add_effectful(ValueKind::PointerLoad, *pointer.pointee,
                                     location);
    auto& load = current_.values[value.value];
    load.operands = {address};
    load.type_classes = lvalue_classes(*pointer.pointee, address);
    load.access_record = path.record;
    load.access_offset = path.offset;
    load.access_begin = path.begin;
    load.access_end = path.end;
    load.is_volatile_access = hir_.type(*pointer.pointee).is_volatile;
    load.memory_alignment = pointee_alignment(*pointer.pointee, alignment);
    return storage_order(value, *pointer.pointee, location);
}

std::optional<ValueId> ManagedLowerer::store_pointer(ValueId address, ValueId source,
                                     SourceLocation location,
                                     unsigned alignment, AccessPath path) {
    address = access_address(address, location);
    const auto& pointer = hir_.type(current_.values[address.value].type);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee ||
        !managed_value_type(hir_, *pointer.pointee) ||
        hir_.type(*pointer.pointee).is_const) {
        return std::nullopt;
    }
    if (reversed_extended_float(*pointer.pointee))
        return store_extended_float(address, *pointer.pointee, source, location, alignment, path);
    if (atomic_object_type(hir_, *pointer.pointee)) {
        const auto pointee = *pointer.pointee;
        if (!atomic_alignment(pointee, alignment, location)) return std::nullopt;
        const auto is_volatile = hir_.type(pointee).is_volatile;
        const auto value_type = hir_.unqualified(pointee);
        source = cast(source, value_type, location);
        return atomic_operation(
            AtomicOperation::Store, *hir_.builtin(BuiltinType::Void),
            {address, source}, MemoryOrder::SeqCst, location,
            MemoryOrder::SeqCst, is_volatile);
    }
    source = assignment_cast(source, *pointer.pointee, location);
    source = storage_order(source, *pointer.pointee, location);
    require_within_object(address, *pointer.pointee, location);
    const auto value = add_effectful(ValueKind::PointerStore,
                                     *hir_.builtin(BuiltinType::Void), location);
    auto& store = current_.values[value.value];
    store.operands = {address, source};
    store.type_classes = lvalue_classes(*pointer.pointee, address);
    store.access_record = path.record;
    store.access_offset = path.offset;
    store.access_begin = path.begin;
    store.access_end = path.end;
    store.is_volatile_access = hir_.type(*pointer.pointee).is_volatile;
    store.memory_alignment = pointee_alignment(*pointer.pointee, alignment);
    return value;
}

// The record or union whose object an access of `designator` accesses
// under -fstrict-aliasing: that of its member accesses, or its own type
// when it is one; none through a may_alias type.
ManagedLowerer::AccessPath ManagedLowerer::accessed_record(const DesignatorAddress& designator) const {
    const auto& type = hir_.type(designator.type);
    if (!options_.strict_aliasing || type.may_alias) return {};
    if (designator.record && !designator.record_offset)
        return {designator.record, std::nullopt, designator.record_begin, designator.record_end};
    if (designator.record) return {designator.record, designator.record_offset, 0, 0};
    if (type.record) return {type.record, 0, 0, 0};
    return {};
}

// Where element `index` of an array that starts at `offset` in a record
// object starts in it, for a constant index.
std::optional<std::uint64_t> ManagedLowerer::element_offset(std::optional<std::uint64_t> offset,
                                            ValueId index, hir::TypeId element) const {
    const auto& value = current_.values[index.value];
    const auto stride = hir::layout_size(hir_, element, target_);
    const auto bits = type_bits(hir_, value.type);
    if (!offset || value.kind != ValueKind::ConstantInteger || !stride || bits == 0 || bits > 64)
        return std::nullopt;
    // Match address_index before computing the member's displacement.
    const IntegerType iptr{hir_.address_bits, true};
    const auto scaled_index = convert_integer(UInt128{value.integer},
                                              {bits, signed_type(hir_, value.type)}, iptr);
    const auto integer = convert_integer(scaled_index, iptr, {64, true}).low;
    const auto start = static_cast<__int128_t>(*offset) +
                       static_cast<__int128_t>(static_cast<std::int64_t>(integer)) * *stride;
    if (start < 0 || start > std::numeric_limits<std::int64_t>::max()) return std::nullopt;
    return static_cast<std::uint64_t>(start);
}

// The type classes of a source access of `type` through `address`;
// zero, any type, without -fstrict-aliasing.
std::uint16_t ManagedLowerer::lvalue_classes(hir::TypeId type, std::optional<ValueId> address) const {
    return options_.strict_aliasing
               ? mir::lvalue_type_classes(current_, hir_, target_, type, address)
               : 0;
}

// An atomic access needs the natural alignment a lowered typedef gives up.
bool ManagedLowerer::atomic_alignment(hir::TypeId pointee, unsigned alignment, SourceLocation location) {
    if ((alignment ? alignment : access_alignment(hir_, pointee, target_)) >=
        hir::natural_alignment(hir_, pointee, target_).value_or(1)) return true;
    diagnostics_.error(location,
        "an atomic object cannot be accessed through an under-aligned packed member or type");
    failed_ = true;
    return false;
}

// An access without a proven alignment assumes the pointee's, which a
// typedef request may lower below the natural one.
unsigned ManagedLowerer::pointee_alignment(hir::TypeId pointee, unsigned alignment) const {
    if (alignment) return alignment;
    const auto access = access_alignment(hir_, pointee, target_);
    return access < hir::natural_alignment(hir_, pointee, target_).value_or(1) ? access : 0;
}

ValueId ManagedLowerer::integer_binary(BinaryOperation operation, hir::TypeId type,
                       ValueId left, ValueId right,
                       SourceLocation location) {
    const auto result = add_value(ValueKind::Binary, type, location);
    auto& binary = current_.values[result.value];
    binary.binary = operation;
    binary.operands = {left, right};
    return result;
}

// The type in which code shifts and masks the storage of bit-fields: at
// least a word, since few targets have narrower operations.
hir::TypeId ManagedLowerer::bit_field_arithmetic_type(hir::TypeId storage) {
    return type_bits(hir_, storage) < 32 ? *hir_.builtin(BuiltinType::U32)
        : hir_.with_byte_order(hir_.unqualified(storage), std::nullopt);
}

ValueId ManagedLowerer::extract_bit_field(ValueId storage, hir::TypeId logical_type,
                          BitFieldAccess field,
                          SourceLocation location) {
    const auto storage_type = current_.values[storage.value].type;
    const auto storage_bits = type_bits(hir_, storage_type);
    const auto type = bit_field_arithmetic_type(storage_type);
    const auto bits = type_bits(hir_, type);
    storage = cast(storage, type, location);
    const auto shifted = [&](BinaryOperation operation, ValueId value, unsigned amount) {
        const auto of = current_.values[value.value].type;
        return amount == 0 ? value
            : integer_binary(operation, of, value, constant(amount, of, location), location);
    };
    if (signed_type(hir_, logical_type)) {
        // The field moves to the top, which its sign then fills.
        storage = shifted(BinaryOperation::ShiftLeft, storage, bits - field.offset - field.width);
        const auto signed_storage = *hir_.builtin(bits == 32 ? BuiltinType::I32 : bits == 64 ? BuiltinType::I64
                                                                                             : BuiltinType::I128);
        return cast(shifted(BinaryOperation::ShiftRightArithmetic, cast(storage, signed_storage, location),
                            bits - field.width), logical_type, location);
    }
    storage = shifted(BinaryOperation::ShiftRightLogical, storage, field.offset);
    if (field.offset + field.width < storage_bits)
        storage = integer_binary(BinaryOperation::BitAnd, type, storage,
                                 constant(mask_to(bit_not(UInt128{}), field.width), type, location), location);
    return cast(storage, logical_type, location);
}

// The unsigned type with the values of a bit-field declared as TYPE.
hir::TypeId ManagedLowerer::bit_field_value_type(hir::TypeId type) {
    const auto bytes = static_cast<unsigned>(type_bits(hir_, type) / 8U);
    return hir_.with_byte_order(hir_.unqualified(bit_field_storage_type(type, bytes)), std::nullopt);
}

std::array<ManagedLowerer::BitFieldPart, 2> ManagedLowerer::bit_field_parts(const DesignatorAddress& whole, SourceLocation location) {
    const auto field = *whole.bit_field;
    const auto bytes = std::bit_floor(field.bytes);
    const bool little = hir_.type(whole.type).byte_order.value_or(target_.data_layout.byte_order) ==
                        ByteOrder::Little;
    const auto space = hir_.type(current_.values[whole.address.value].type).address_space;
    const auto value_type = bit_field_value_type(whole.type);
    const auto storage = bit_field_storage_type(whole.type, bytes);
    const auto part = [&](bool high, BitFieldAccess access, unsigned shift) {
        auto place = whole;
        const auto offset = high == little ? field.bytes - bytes : 0U;
        if (offset != 0) {
            place.address = indexed_address(place.address,
                constant(offset, *hir_.builtin(BuiltinType::Uptr), location),
                *hir_.type(current_.values[place.address.value].type).pointee, location);
            place.alignment = std::min(place.alignment, 1U << std::countr_zero(offset));
            // A variable subscript keeps the enclosing array's full range.
            if (place.record_offset) *place.record_offset += offset;
        }
        place.address = cast(place.address, hir_.pointer_to(storage, space), location);
        place.type = value_type;
        place.bit_field = access;
        return BitFieldPart{place, shift};
    };
    const auto low = bytes * 8U - field.offset;
    return {part(false, {low, field.offset, bytes}, 0),
            part(true, {field.width - low, (2U * bytes - field.bytes) * 8U, bytes}, low)};
}

std::optional<ManagedLowerer::LoadedBitField> ManagedLowerer::load_bit_field(
    const DesignatorAddress& designator, SourceLocation location) {
    if (!designator.bit_field) return std::nullopt;
    if (!std::has_single_bit(designator.bit_field->bytes)) {
        std::optional<ValueId> value;
        const auto type = bit_field_value_type(designator.type);
        for (const auto& [place, shift] : bit_field_parts(designator, location)) {
            const auto part = load_bit_field(place, location);
            if (!part) return std::nullopt;
            auto bits = cast(part->value, type, location);
            if (shift) bits = integer_binary(BinaryOperation::ShiftLeft, type, bits,
                                             constant(shift, type, location), location);
            value = value ? integer_binary(BinaryOperation::BitOr, type, *value, bits, location) : bits;
        }
        return LoadedBitField{extract_bit_field(*value, designator.type,
                                                {designator.bit_field->width, 0, 0}, location), std::nullopt};
    }
    auto storage = load_pointer(designator.address, location,
                                designator.alignment, accessed_record(designator));
    if (!storage) return std::nullopt;
    current_.values[storage->value].bit_field_region =
        mir::ManagedValue::BitFieldRegion{
            designator.bit_field->width,
            designator.bit_field->offset};
    // A carrier holds other members' bits: it may access any type.
    current_.values[storage->value].type_classes = 0;
    return LoadedBitField{
        extract_bit_field(*storage, designator.type,
                          *designator.bit_field, location),
        *storage};
}

std::optional<ValueId> ManagedLowerer::store_bit_field(
    const DesignatorAddress& designator, ValueId source,
    SourceLocation location,
    std::optional<ValueId> loaded_storage) {
    if (!designator.bit_field) return std::nullopt;
    source = assignment_cast(source, designator.type, location);
    if (!std::has_single_bit(designator.bit_field->bytes)) {
        const auto type = bit_field_value_type(designator.type);
        const auto bits = cast(source, type, location);
        for (const auto& [place, shift] : bit_field_parts(designator, location)) {
            const auto part = shift ? integer_binary(BinaryOperation::ShiftRightLogical, type, bits,
                                                     constant(shift, type, location), location) : bits;
            if (!store_bit_field(place, part, location)) return std::nullopt;
        }
        return extract_bit_field(bits, designator.type, {designator.bit_field->width, 0, 0}, location);
    }
    const auto& pointer =
        hir_.type(current_.values[designator.address.value].type);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee) {
        return std::nullopt;
    }
    const auto storage_type = hir_.unqualified(*pointer.pointee);
    const auto type = bit_field_arithmetic_type(storage_type);
    const auto storage_bits = type_bits(hir_, storage_type);
    // The mask below does what a conversion to a narrower type did.
    auto unconverted = source;
    if (const auto& conversion = current_.values[source.value];
        conversion.kind == ValueKind::Cast && conversion.cast == CastOperation::Truncate &&
        designator.bit_field->width < storage_bits) unconverted = conversion.operands.front();
    auto source_bits = cast(unconverted, type, location);
    const auto field = *designator.bit_field;
    const auto value_mask_bits =
        mask_to(bit_not(UInt128{}), field.width);
    if (field.width < storage_bits) {
        source_bits = integer_binary(BinaryOperation::BitAnd, type, source_bits,
                                     constant(value_mask_bits, type, location), location);
    }
    auto inserted = source_bits;
    if (field.offset != 0) {
        inserted = integer_binary(BinaryOperation::ShiftLeft, type, inserted,
                                  constant(field.offset, type, location), location);
    }
    if (field.width != storage_bits) {
        auto previous = loaded_storage;
        if (!previous) {
            previous = load_pointer(designator.address, location,
                                    designator.alignment, accessed_record(designator));
            if (previous) {
                current_.values[previous->value].partial_update_read = true;
                current_.values[previous->value].type_classes = 0;
            }
        }
        if (!previous) return std::nullopt;
        const auto clear = mask_to(bit_not(shift_left(value_mask_bits, field.offset)), storage_bits);
        const auto stored = cast(*previous, type, location);
        const auto cleared = integer_binary(
            BinaryOperation::BitAnd, type, stored, constant(clear, type, location), location);
        inserted = integer_binary(BinaryOperation::BitOr, type,
                                  cleared, inserted, location);
    }
    const auto stored = store_pointer(designator.address, cast(inserted, storage_type, location),
                                      location, designator.alignment,
                                      accessed_record(designator));
    if (!stored) {
        return std::nullopt;
    }
    current_.values[stored->value].bit_field_region =
        mir::ManagedValue::BitFieldRegion{field.width, field.offset};
    current_.values[stored->value].type_classes = 0;
    return extract_bit_field(source_bits, designator.type,
                             BitFieldAccess{field.width, 0, 0}, location);
}

} // namespace cross::mir
