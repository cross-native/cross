// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/bit_field.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

bool Evaluator::byte_meta_type(BuiltinType type) {
    return type == BuiltinType::U8 || type == BuiltinType::I8;
}

bool Evaluator::meta_scalar_type(const TypePtr& type) {
    if (is_integer(type)) return true;
    return type && type->kind == Type::Kind::Builtin &&
        (type->builtin == BuiltinType::F32 ||
         type->builtin == BuiltinType::F64 ||
         type->builtin == BuiltinType::F80 ||
         type->builtin == BuiltinType::F128 ||
         type->builtin == BuiltinType::Fptr);
}

bool Evaluator::meta_object_type(const TypePtr& type) {
    if (meta_scalar_type(type) || is_label_type(type)) return true;
    if (type && type->kind == Type::Kind::Pointer) return true;
    if (type && (type->kind == Type::Kind::Record ||
                 (type->kind == Type::Kind::Vector && !type->scalable)))
        return true;
    return type && type->kind == Type::Kind::Array && type->lanes != 0 &&
        meta_object_type(type->element);
}

bool Evaluator::meta_leaf_const(const TypePtr& type) {
    return type && (type->is_const ||
        (type->kind == Type::Kind::Array &&
         meta_leaf_const(type->element)));
}

bool Evaluator::meta_volatile_or_atomic(const TypePtr& type) {
    return type && (type->is_volatile || type->is_atomic ||
        (type->kind == Type::Kind::Array &&
         meta_volatile_or_atomic(type->element)));
}

bool Evaluator::compatible_meta_type(BuiltinType stored, BuiltinType access) {
    if (stored == access) return true;
    switch (stored) {
    case BuiltinType::I16: return access == BuiltinType::U16;
    case BuiltinType::U16: return access == BuiltinType::I16;
    case BuiltinType::I32: return access == BuiltinType::U32;
    case BuiltinType::U32: return access == BuiltinType::I32;
    case BuiltinType::I64: return access == BuiltinType::U64;
    case BuiltinType::U64: return access == BuiltinType::I64;
    case BuiltinType::I128: return access == BuiltinType::U128;
    case BuiltinType::U128: return access == BuiltinType::I128;
    case BuiltinType::Iptr: return access == BuiltinType::Uptr;
    case BuiltinType::Uptr: return access == BuiltinType::Iptr;
    default: return false;
    }
}

// The bytes that an access through the pointer VALUE touches.
std::size_t Evaluator::meta_scalar_size(const EvalValue& value) const {
    if (const auto& pointer = value.extra().meta_pointer; pointer && pointer->bit_field)
        return pointer->bit_field->bytes;
    return static_cast<std::size_t>(builtin_storage_size(value.type->pointee->builtin,
        program_.address_bits, program_.evaluation_layout.f80_storage_bytes).value_or(0));
}

BitFieldByte Evaluator::field_byte(const EvalMetaPointer::BitField& field, std::size_t lane) {
    return {field.width, field.offset, lane};
}

UInt128 Evaluator::convert_meta_bit_field(UInt128 bits, const EvalValue& base) const {
    const auto& field = *base.extra().meta_pointer->bit_field;
    auto value = mask_to(bits, field.width);
    const auto type = integer_type(base.type->pointee);
    if (type.is_signed && bit(value, field.width - 1))
        value = bit_or(value, bit_not(mask_to(bit_not(UInt128{}),
                                             field.width)));
    return mask_to(value, type.bits);
}

const Evaluator::RecordLayout* Evaluator::record_layout(const TypePtr& type) const {
    if (type->kind != Type::Kind::Record || work_ || program_.expansion_constant_reads ||
        record_layouts_.empty()) return nullptr;
    const auto found = record_layouts_.find(type->nominal_key());
    return found == record_layouts_.end() ? nullptr : &found->second;
}

EvaluationTask<std::optional<std::size_t>> Evaluator::meta_object_size_async(TypePtr type) const {
    // A typedef's requested alignment rounds the natural size up.
    if (type && type->alignment) {
        const auto size = co_await meta_object_size_async(without_alignment(type));
        const auto alignment = co_await meta_object_alignment_async(type);
        if (!size || !alignment) co_return std::nullopt;
        const auto storage = requested_storage({*size, *alignment}, type->alignment);
        co_return storage && storage->size <= std::numeric_limits<std::size_t>::max()
            ? std::optional<std::size_t>(static_cast<std::size_t>(storage->size)) : std::nullopt;
    }
    // Multiply out nested array layers in one pass rather than revisiting
    // the rest of the chain at every level; a layer with its own requested
    // alignment is sized separately.
    if (type && type->kind == Type::Kind::Array) {
        std::size_t count = 1;
        do {
            if (!type->lanes || !type->element ||
                count > std::numeric_limits<std::size_t>::max() / type->lanes) co_return std::nullopt;
            count *= type->lanes;
            type = type->element;
        } while (type->kind == Type::Kind::Array && !type->alignment);
        const auto element = co_await meta_object_size_async(type);
        if (!element || *element == 0 || count > std::numeric_limits<std::size_t>::max() / *element)
            co_return std::nullopt;
        co_return *element * count;
    }
    if (is_label_type(type)) {
        std::optional<std::uint64_t> size;
        if (size_of_) size = co_await size_of_->async(type);
        co_return size && *size != 0 && *size <= std::numeric_limits<std::size_t>::max()
            ? std::optional<std::size_t>(static_cast<std::size_t>(*size)) : std::nullopt;
    }
    if (type && type->kind == Type::Kind::Pointer) {
        std::optional<std::uint64_t> size;
        if (size_of_) size = co_await size_of_->async(type);
        else size = (program_.address_bits + 7U) / 8U;
        co_return size && *size <= std::numeric_limits<std::size_t>::max()
            ? std::optional<std::size_t>(static_cast<std::size_t>(*size)) : std::nullopt;
    }
    if (!meta_object_type(type)) co_return std::nullopt;
    if (type->kind == Type::Kind::Record ||
        type->kind == Type::Kind::Vector) {
        if (!size_of_) co_return std::nullopt;
        if (const auto* layout = record_layout(type)) co_return layout->size;
        const auto size = co_await size_of_->async(type);
        if (!size || *size == 0 ||
            *size > std::numeric_limits<std::size_t>::max())
            co_return std::nullopt;
        co_return static_cast<std::size_t>(*size);
    }
    co_return static_cast<std::size_t>(builtin_storage_size(type->builtin, program_.address_bits,
        program_.evaluation_layout.f80_storage_bytes).value_or(0));
}

EvaluationTask<std::optional<std::size_t>> Evaluator::meta_object_alignment_async(TypePtr type) const {
    // Array counts do not affect alignment; the outermost typedef request
    // is the alignment, even below the natural one.
    for (; type; type = type->element) {
        if (type->alignment) co_return static_cast<std::size_t>(type->alignment);
        if (type->kind != Type::Kind::Array) break;
    }
    if (!type) co_return std::nullopt;
    if (const auto* layout = record_layout(type)) co_return layout->alignment;
    std::optional<std::uint64_t> alignment;
    if (is_label_type(type) || type->kind == Type::Kind::Pointer ||
        type->kind == Type::Kind::Record || type->kind == Type::Kind::Vector) {
        if (align_of_) alignment = co_await align_of_->async(type);
        else if (type->kind == Type::Kind::Pointer) {
            const auto size = co_await meta_object_size_async(type);
            if (size) alignment = natural_storage_alignment(*size, false,
                program_.evaluation_layout.natural_alignment_limit, program_.evaluation_layout.f80_alignment);
        }
    } else if (const auto size = co_await meta_object_size_async(type)) {
        alignment = natural_storage_alignment(*size,
            type->builtin == BuiltinType::F80, program_.evaluation_layout.natural_alignment_limit,
            program_.evaluation_layout.f80_alignment);
    }
    if (!alignment || *alignment == 0 || *alignment > std::numeric_limits<std::size_t>::max())
        co_return std::nullopt;
    co_return static_cast<std::size_t>(*alignment);
}

bool Evaluator::same_meta_object_type(const TypePtr& left, const TypePtr& right) {
    auto a = without_alignment(left);
    auto b = without_alignment(right);
    a->is_const = b->is_const = false;
    return same_type(a, b);
}

// Metadata queries may themselves run required layout/value continuations.
// Retain source-ordered frames rather than one native frame per ancestor;
// do not query later members before the selected child's search finishes.
EvaluationTask<bool> Evaluator::meta_projection_matches_async(TypePtr owner, std::size_t offset,
                              const MetaProjectionQuery& query) const {
    struct Frame {
        TypePtr type;
        std::size_t offset{};
        std::shared_ptr<const RecordDecl> record;
        std::size_t next{};
    };
    std::vector<Frame> frames{{std::move(owner), offset, {}, 0}};
    const auto resource_epoch = program_.evaluation_resource_errors;
    while (!frames.empty()) {
        if (program_.evaluation_resource_errors != resource_epoch) co_return false;
        auto& frame = frames.back();
        if (!frame.record) {
            const auto size = (co_await meta_object_size_async(frame.type));
            if (program_.evaluation_resource_errors != resource_epoch) co_return false;
            if (!size || frame.offset > *size || query.length > *size - frame.offset) {
                frames.pop_back();
                continue;
            }
            if (query.kind == MetaProjectionQuery::Kind::Subobject) {
                if (frame.offset == 0 && query.length == *size &&
                    same_meta_object_type(frame.type, query.requested)) co_return true;
                // Read-only nested qualification conversion preserves an
                // opaque pointer cell, not its representation bytes.
                if (query.qualified_pointer_read && frame.offset == 0 && query.length == *size &&
                    frame.type->kind == Type::Kind::Pointer && query.requested->kind == Type::Kind::Pointer &&
                    query.requested->is_const && compatible_pointee(frame.type, query.requested)) co_return true;
                if (frame.offset == 0 && query.length == *size && frame.type->nominal_key().empty() &&
                    query.requested->nominal_key().empty() && meta_scalar_type(frame.type) &&
                    meta_scalar_type(query.requested) &&
                    compatible_meta_type(frame.type->builtin, query.requested->builtin)) co_return true;
            } else {
                if (meta_scalar_type(frame.type)) {
                    if (query.tag != 0xffU && compatible_meta_type(
                        static_cast<BuiltinType>(query.tag - 1), frame.type->builtin)) co_return true;
                    frames.pop_back();
                    continue;
                }
                if (frame.type->kind == Type::Kind::Pointer || is_label_type(frame.type)) {
                    if (query.tag == 0xffU) co_return true;
                    frames.pop_back();
                    continue;
                }
            }
            if (frame.type->kind == Type::Kind::Array || frame.type->kind == Type::Kind::Vector) {
                const auto stride = (co_await meta_object_size_async(frame.type->element));
                if (program_.evaluation_resource_errors != resource_epoch) co_return false;
                if (!stride || !*stride) { frames.pop_back(); continue; }
                // An element is the only candidate: replace this frame.
                const auto element = frame.type->element;
                const auto element_offset = frame.offset % *stride;
                frame = Frame{element, element_offset, {}, 0};
                continue;
            }
            if (frame.type->is_union && query.storage) {
                const auto active = active_union_type(*query.storage, frame.type, query.absolute - frame.offset);
                if (active) {
                    frame = Frame{active, frame.offset, {}, 0};
                    continue;
                }
            }
            if (frame.type->kind != Type::Kind::Record || frame.type->is_union) {
                if (frame.type->kind == Type::Kind::Record && frame.type->is_union &&
                    query.kind == MetaProjectionQuery::Kind::EffectiveTag) co_return true;
                frames.pop_back();
                continue;
            }
            frame.record = program_.record_definition(frame.type->nominal_key());
            if (!frame.record) { frames.pop_back(); continue; }
        }
        if (frame.next == frame.record->members.size()) {
            // An aggregate's padding retains its aggregate tag. This is
            // not a scalar compatibility or union exception for casts.
            if (query.kind == MetaProjectionQuery::Kind::EffectiveTag && query.tag == 0xffU) co_return true;
            frames.pop_back();
            continue;
        }
        const auto& member = frame.record->members[frame.next++];
        if (!member.initialized()) continue;
        const auto member_type = member_storage_type(program_, member.type,
            record_byte_order(*frame.record, frame.type));
        const auto member_name = member.member_name();
        std::optional<EvaluationMemberLayout> layout;
        if (const auto* record = record_layout(frame.type)) {
            if (const auto found = record->members.find(member_name); found != record->members.end())
                layout = found->second;
        }
        if (!layout && program_.evaluation_member_layout)
            layout = co_await program_.evaluation_member_layout.async(frame.type, member_name);
        if (program_.evaluation_resource_errors != resource_epoch) co_return false;
        const auto member_size = (co_await meta_object_size_async(member_type));
        if (program_.evaluation_resource_errors != resource_epoch) co_return false;
        if (layout && member_size && layout->offset <= frame.offset &&
            frame.offset - layout->offset <= *member_size &&
            query.length <= *member_size - (frame.offset - layout->offset)) {
            const auto child_offset = frame.offset - static_cast<std::size_t>(layout->offset);
            frames.push_back({member_type, child_offset, {}, 0});
        }
    }
    co_return false;
}

EvaluationTask<bool> Evaluator::meta_record_subobject_async(const TypePtr& owner, std::size_t offset,
                           const TypePtr& requested, std::size_t length,
                           bool qualified_pointer_read, const EvalBuffer* storage,
                           std::size_t absolute) const {
    co_return (co_await meta_projection_matches_async(owner, offset,
        {MetaProjectionQuery::Kind::Subobject, requested, length, qualified_pointer_read, 0, storage, absolute}));
}

// A record defined [[may_alias]] qualifies each use like a may_alias typedef.
bool Evaluator::may_alias(const TypePtr& type) const {
    if (type->may_alias) return true;
    if (type->kind != Type::Kind::Record) return false;
    if (const auto* layout = record_layout(type)) return layout->may_alias;
    const auto definition = program_.record_definition(type->nominal_key());
    return definition && definition->attribute("may_alias");
}

bool Evaluator::activate_union_member(EvalBuffer& storage, const EvaluationUnionMember& selected,
                           SourceLocation location) {
    auto& members = storage.active_members;
    auto at = union_position(members, selected);
    if (at != members.end() && at->offset == selected.offset) {
        at->member = selected.member;
    } else {
        if (!charge_meta_bytes(48, location)) return false;
        members.insert(at, selected);
    }
    return true;
}

bool Evaluator::copy_union_members(EvalBuffer& destination, std::size_t at, const EvalBuffer& source,
                        std::size_t start, std::size_t size, SourceLocation location,
                        std::span<const EvaluationUnionMember> enclosing, bool copy_tags) {
    const auto& members = source.active_members;
    for (auto it = std::ranges::lower_bound(members, start, {}, &EvaluationUnionMember::offset);
         it != members.end() && it->offset - start < size; ++it) {
        if (it->size > size - (it->offset - start) ||
            std::ranges::any_of(enclosing, [&](const auto& parent) {
                return parent.offset == it->offset && parent.owner->nominal_key() == it->owner->nominal_key();
            })) continue;
        auto copy = *it;
        copy.offset = at + (copy.offset - start);
        if (!activate_union_member(destination, copy, location)) return false;
        if (copy_tags)
            std::copy_n(source.effective_type.begin() + static_cast<std::ptrdiff_t>(it->offset),
                        it->size, destination.effective_type.begin() + static_cast<std::ptrdiff_t>(copy.offset));
    }
    return true;
}

TypePtr Evaluator::active_union_type(const EvalBuffer& storage, const TypePtr& owner, std::size_t offset) const {
    const auto& members = storage.active_members;
    const auto at = union_position(members, {offset, 0, owner, {}});
    if (at != members.end() && at->offset == offset) return at->member;
    const auto record = program_.record_definition(owner->nominal_key());
    if (!record) return {};
    const auto first = std::ranges::find_if(record->members, [](const auto& member) {
        return member.initialized();
    });
    return first == record->members.end() ? TypePtr{} : first->type;
}

EvaluationTask<bool> Evaluator::check_union_read_async(const EvalValue& base, SourceLocation location) {
    const auto& pointer = *base.extra().meta_pointer;
    if (!pointer.mutable_buffer || may_alias(base.type->pointee)) co_return true;
    for (const auto& selected : std::span(pointer.union_path).first(pointer.indirect_unions)) {
        const auto& type = selected.member;
        if (may_alias(type) || (meta_scalar_type(type) && byte_meta_type(type->builtin))) continue;
        const auto active = active_union_type(*pointer.mutable_buffer, selected.owner, selected.offset);
        if (active && same_meta_object_type(active, type)) continue;
        if (active && active->nominal_key().empty() && type->nominal_key().empty() &&
            meta_scalar_type(active) && meta_scalar_type(type) &&
            compatible_meta_type(active->builtin, type->builtin)) continue;
        if (active && (active->kind == Type::Kind::Record || active->kind == Type::Kind::Array)) {
            const auto size = co_await meta_object_size_async(type);
            if (size && (co_await meta_record_subobject_async(active, 0, type, *size, true,
                    pointer.mutable_buffer.get(), selected.offset))) continue;
        }
        if (active && type->kind == Type::Kind::Record) {
            const auto size = co_await meta_object_size_async(active);
            if (size && (co_await meta_record_subobject_async(type, 0, active, *size))) continue;
        }
        fail(location, "pointer read of an inactive union member violates effective type");
        co_return false;
    }
    co_return true;
}

EvaluationTask<bool> Evaluator::meta_record_effective_access_async(const EvalValue& base,
                                  SourceLocation location, bool write, bool* declared_record) {
    if (!base.extra().meta_pointer || !base.extra().meta_pointer->mutable_buffer ||
        base.extra().meta_pointer->union_member_view || may_alias(base.type->pointee)) co_return true;
    const auto index = (co_await meta_access_index_async(base, location, write));
    const auto size = (co_await meta_object_size_async(base.type->pointee));
    if (!index || !size) co_return false;
    for (const auto& object : base.extra().meta_pointer->mutable_buffer->typed_objects) {
        if (*index >= object.offset + object.length ||
            object.offset >= *index + *size) continue;
        const bool contained = *index >= object.offset &&
            *index - object.offset <= object.length &&
            *size <= object.length - (*index - object.offset) &&
            (co_await meta_record_subobject_async(object.type, *index - object.offset,
                                  base.type->pointee, *size, !write,
                                  base.extra().meta_pointer->mutable_buffer.get(), *index));
        const bool containing = object.offset >= *index &&
            object.offset - *index <= *size &&
            object.length <= *size - (object.offset - *index) &&
            (co_await meta_record_subobject_async(base.type->pointee, object.offset - *index,
                                  object.type, object.length, false,
                                  base.extra().meta_pointer->mutable_buffer.get(), object.offset));
        if (declared_record && contained && object.type->kind == Type::Kind::Record)
            *declared_record = true;
        if (!contained && !containing) {
            fail(location, write ? "meta pointer write violates aggregate effective type"
                                 : "meta pointer read violates aggregate effective type");
            co_return false;
        }
    }
    co_return true;
}

EvaluationTask<bool> Evaluator::register_meta_record_async(EvalBuffer& storage, std::size_t offset,
                          TypePtr type, SourceLocation location) {
    if (type->kind != Type::Kind::Record && type->kind != Type::Kind::Pointer && !is_label_type(type) &&
        type->nominal_key().empty()) co_return true;
    const auto size = co_await meta_object_size_async(type);
    if (!size) co_return false;
    for (const auto& object : storage.typed_objects)
        if (offset >= object.offset && offset - object.offset <= object.length &&
            *size <= object.length - (offset - object.offset)) co_return true;
    // Account for logical range and type identity, not host shared_ptr size.
    if (!charge_meta_bytes(24 + type_name(type).size(), location)) co_return false;
    std::erase_if(storage.typed_objects, [&](const EvalBuffer::TypedObject& object) {
        return object.offset >= offset && object.offset - offset <= *size &&
            object.length <= *size - (object.offset - offset);
    });
    storage.typed_objects.push_back({offset, *size, clone_type(type)});
    co_return true;
}

EvaluationTask<bool> Evaluator::meta_bit_field_record_view_async(const EvalMetaPointer& pointer) const {
    if (!pointer.bit_field || !pointer.bit_field->owner ||
        !pointer.mutable_buffer) co_return false;
    const auto& field = *pointer.bit_field;
    const auto size = (co_await meta_object_size_async(field.owner));
    if (!size) co_return false;
    for (const auto& object : pointer.mutable_buffer->typed_objects)
        if (field.owner_offset >= object.offset &&
            field.owner_offset - object.offset <= object.length &&
            *size <= object.length - (field.owner_offset - object.offset) &&
            (co_await meta_record_subobject_async(object.type, field.owner_offset - object.offset,
                                  field.owner, *size))) co_return true;
    co_return false;
}

EvaluationTask<bool> Evaluator::meta_object_accepts_tag_at_async(const TypePtr& type, std::size_t offset,
                                std::uint8_t tag) const {
    co_return (co_await meta_projection_matches_async(type, offset,
        {MetaProjectionQuery::Kind::EffectiveTag, {}, 1, false, tag}));
}

// A whole aggregate write establishes the declared leaf types. Padding
// and unions retain an aggregate tag rather than becoming raw storage;
// projected union members still have their explicit reinterpretation rule.
EvaluationTask<bool> Evaluator::stamp_meta_object_types_async(EvalBuffer& storage, TypePtr type,
                             std::size_t offset, SourceLocation location, bool raw_bytes,
                                            const std::uint8_t* original_tags) {
    const auto size = co_await meta_object_size_async(type);
    if (!size || offset > storage.data.size() ||
        *size > storage.data.size() - offset ||
        meta_volatile_or_atomic(type)) {
        fail(location, "meta aggregate requires supported non-volatile object members");
        co_return false;
    }
    if (meta_scalar_type(type)) {
        if (raw_bytes && type->nominal_key().empty() && byte_meta_type(type->builtin))
            co_return true;
        std::fill_n(storage.effective_type.begin() +
                        static_cast<std::ptrdiff_t>(offset), *size,
                    static_cast<std::uint8_t>(
                        static_cast<std::uint8_t>(type->builtin) + 1));
        co_return co_await register_meta_record_async(storage, offset, type, location);
    }
    if (type->kind == Type::Kind::Pointer || is_label_type(type)) {
        std::fill_n(storage.effective_type.begin() + static_cast<std::ptrdiff_t>(offset),
                    *size, static_cast<std::uint8_t>(0xffU));
        co_return co_await register_meta_record_async(storage, offset, type, location);
    }
    if (type->kind == Type::Kind::Array ||
        type->kind == Type::Kind::Vector) {
        const auto stride = co_await meta_object_size_async(type->element);
        if (!stride) co_return false;
        for (std::size_t lane = 0; lane < type->lanes; ++lane)
            if (!(co_await stamp_meta_object_types_async(storage, type->element,
                    offset + lane * *stride, location,
                    raw_bytes && type->kind == Type::Kind::Array, original_tags))) co_return false;
        co_return true;
    }
    if (type->kind != Type::Kind::Record) co_return false;
    const auto start = storage.effective_type.begin() + static_cast<std::ptrdiff_t>(offset);
    if (type->is_union) {
        // A union has no single scalar layout. A value copy carries the
        // active member's tags, including inside an array or record.
        if (original_tags) std::copy_n(original_tags + offset, *size, start);
        else std::fill_n(start, *size, 0);
        co_return true;
    }
    std::fill_n(start, *size, static_cast<std::uint8_t>(0xffU));
    const auto record = program_.record_definition(type->nominal_key());
    if (!record) co_return false;
    for (const auto& member : record->members) {
        if (!member.initialized()) continue;
        const auto child = member_storage_type(program_, member.type, record_byte_order(*record, type));
        std::optional<EvaluationMemberLayout> layout;
        if (program_.evaluation_member_layout)
            layout = co_await program_.evaluation_member_layout.async(type, member.member_name());
        if (layout && layout->bit_width) {
            const std::size_t unit = layout->unit_bytes;
            if (layout->offset > *size || unit > *size - layout->offset ||
                *layout->bit_width == 0 || *layout->bit_width > unit * 8 ||
                layout->bit_offset > unit * 8 - *layout->bit_width) {
                fail(location, "meta bit-field has invalid target layout");
                co_return false;
            }
            // A target allocation unit can overlap a preceding ordinary
            // member. Stamp only bytes touched by the actual field bits.
            for (std::size_t byte = 0; byte < unit; ++byte) {
                const auto lane = child->byte_order.value_or(program_.evaluation_layout.byte_order) ==
                    EvaluationByteOrder::Little ? byte : unit - 1 - byte;
                if (BitFieldByte(*layout->bit_width, layout->bit_offset, lane).mask)
                    storage.effective_type[offset + layout->offset + byte] =
                        static_cast<std::uint8_t>(member.type->builtin) + 1;
            }
            continue;
        }
        if (!layout || layout->offset > *size) co_return false;
        if (!(co_await stamp_meta_object_types_async(storage, child,
                offset + static_cast<std::size_t>(layout->offset), location, false, original_tags))) co_return false;
    }
    co_return true;
}

EvaluationTask<bool> Evaluator::initialized_meta_output_async(const EvalValue& value,
                                                   SourceLocation location) {
    // Value copying may retain a union's partly indeterminate representation.
    // An out cell additionally needs one complete alternative on normal
    // return. Check semantic fields/bits, never padding, with heap frames.
    struct Frame {
        TypePtr type;
        std::size_t offset{}, next{};
        std::optional<std::size_t> size, stride;
        std::optional<EvalMetaPointer::BitField> field;
        std::shared_ptr<const RecordDecl> record;
        bool any{};
    };
    std::vector<Frame> work;
    Frame root;
    root.type = value.type;
    work.push_back(std::move(root));
    std::optional<bool> child;
    const auto finish = [&](bool complete) {
        work.pop_back();
        child = complete;
    };
    while (!work.empty()) {
        if (!step(location)) co_return false;
        auto& frame = work.back();
        if (child) {
            const bool complete = *child;
            child.reset();
            if ((frame.any && complete) || (!frame.any && !complete)) {
                finish(complete);
                continue;
            }
        }
        if (!frame.size) {
            if (frame.field) frame.size = frame.field->bytes;
            else frame.size = co_await meta_object_size_async(frame.type);
            if (!frame.size || frame.offset > value.extra().object->assigned.size() ||
                *frame.size > value.extra().object->assigned.size() - frame.offset) {
                fail(location, "meta output cell has invalid target layout");
                co_return false;
            }
            if (meta_scalar_type(frame.type) || frame.type->kind == Type::Kind::Pointer ||
                is_label_type(frame.type)) {
                bool complete = true;
                for (std::size_t byte = 0; byte < *frame.size; ++byte) {
                    const auto lane = frame.type->byte_order.value_or(program_.evaluation_layout.byte_order) ==
                        EvaluationByteOrder::Little ? byte : *frame.size - 1 - byte;
                    if (frame.type->kind == Type::Kind::Builtin &&
                        frame.type->builtin == BuiltinType::F80 && lane >= 10) continue;
                    const auto required = frame.field
                        ? field_byte(*frame.field, lane).mask
                        : static_cast<std::uint8_t>(0xffU);
                    if ((value.extra().object->assigned[frame.offset + byte] & required) != required) {
                        complete = false;
                        break;
                    }
                }
                finish(complete);
                continue;
            }
            if (frame.type->kind == Type::Kind::Record) {
                frame.record = program_.record_definition(frame.type->nominal_key());
                frame.any = frame.type->is_union;
                if (!frame.record) co_return false;
            } else if (frame.type->kind == Type::Kind::Array || frame.type->kind == Type::Kind::Vector) {
                frame.stride = co_await meta_object_size_async(frame.type->element);
                if (!frame.stride) co_return false;
            } else co_return false;
        }
        Frame next;
        if (frame.record) {
            while (frame.next < frame.record->members.size() &&
                   !frame.record->members[frame.next].initialized()) ++frame.next;
            if (frame.next == frame.record->members.size()) {
                finish(!frame.any);
                continue;
            }
            const auto& member = frame.record->members[frame.next++];
            next.type = member_storage_type(program_, member.type,
                record_byte_order(*frame.record, frame.type));
            const auto member_name = member.member_name();
            std::optional<EvaluationMemberLayout> layout;
            if (program_.evaluation_member_layout)
                layout = co_await program_.evaluation_member_layout.async(frame.type, member_name);
            if (!layout || layout->offset > *frame.size) co_return false;
            next.offset = frame.offset + static_cast<std::size_t>(layout->offset);
            if (layout->bit_width)
                next.field = EvalMetaPointer::BitField{*layout->bit_width, layout->bit_offset,
                                                       layout->unit_bytes, {}, 0};
        } else {
            if (frame.next == frame.type->lanes) {
                finish(true);
                continue;
            }
            next.type = frame.type->element;
            next.offset = frame.offset + frame.next++ * *frame.stride;
        }
        work.push_back(std::move(next));
    }
    co_return child.value_or(false);
}

EvaluationTask<bool> Evaluator::validate_meta_object_value_async(const EvalValue& base, SourceLocation location) {
    // One whole-object proof establishes its selected subobjects. Keep the
    // actual target/member projections, not a repeated search from the root
    // typed object for every descendant. Leaf representation checks remain.
    struct Frame {
        EvalValue base;
        MetaObjectAccess access;
        std::optional<std::size_t> index, size, stride, alignment, parent_alignment;
        std::shared_ptr<const RecordDecl> record;
        std::size_t next{};
        Frame(EvalValue value, MetaObjectAccess proof)
            : base(std::move(value)), access(proof) {}
    };
    std::vector<Frame> work;
    work.emplace_back(base, MetaObjectAccess::CheckAggregate);
    while (!work.empty()) {
        auto& frame = work.back();
        const auto type = frame.base.type->pointee;
        if (!frame.index) {
            frame.index = (co_await meta_access_index_async(frame.base, location));
            if (!frame.index) co_return false;
            if (meta_volatile_or_atomic(type)) {
                fail(location, "volatile or atomic access is not permitted during translation-time evaluation");
                co_return false;
            }
            if (meta_scalar_type(type) || type->kind == Type::Kind::Pointer || is_label_type(type)) {
                if (!(co_await read_meta_pointer_async(frame.base, location, frame.access))) co_return false;
                work.pop_back();
                continue;
            }
            if (frame.access == MetaObjectAccess::CheckAggregate &&
                !(co_await meta_record_effective_access_async(frame.base, location))) co_return false;
            // Copy a union's representation; its selected-member read is
            // responsible for checking inactive/indeterminate storage.
            if (type->kind == Type::Kind::Record && type->is_union) {
                work.pop_back();
                continue;
            }
            frame.size = (co_await meta_object_size_async(type));
            if (!frame.size) co_return false;
            if (type->kind == Type::Kind::Array || type->kind == Type::Kind::Vector) {
                frame.stride = (co_await meta_object_size_async(type->element));
                frame.alignment = (co_await meta_object_alignment_async(type->element));
                if (!frame.stride || !frame.alignment) co_return false;
                if (type->kind == Type::Kind::Vector && frame.base.extra().meta_pointer->mutable_buffer &&
                    !frame.base.extra().meta_pointer->union_member_view && !may_alias(type)) {
                    const auto& tags = frame.base.extra().meta_pointer->mutable_buffer->effective_type;
                    for (std::size_t byte = 0; byte < *frame.size; ++byte) {
                        const auto tag = tags[*frame.index + byte];
                        if (tag != 0 && !compatible_meta_type(
                                static_cast<BuiltinType>(tag - 1), type->element->builtin)) {
                            fail(location, "meta pointer read violates effective type");
                            co_return false;
                        }
                    }
                }
            } else if (type->kind == Type::Kind::Record) {
                frame.record = program_.record_definition(type->nominal_key());
                if (!frame.record) co_return false;
            } else co_return false;
        }
        TypePtr child;
        std::size_t offset{}, size{}, alignment{};
        std::optional<EvalMetaPointer::BitField> field;
        if (frame.record) {
            while (frame.next < frame.record->members.size() &&
                   !frame.record->members[frame.next].initialized()) ++frame.next;
            if (frame.next == frame.record->members.size()) {
                work.pop_back();
                continue;
            }
            const auto& member = frame.record->members[frame.next++];
            std::optional<EvaluationMemberLayout> layout;
            if (program_.evaluation_member_layout)
                layout = co_await program_.evaluation_member_layout.async(type, member.member_name());
            std::optional<std::size_t> member_alignment;
            if (meta_object_type(member.type))
                member_alignment = co_await meta_object_alignment_async(member.type);
            auto member_size = (co_await meta_object_size_async(member.type));
            if (layout && layout->bit_width) member_size = layout->unit_bytes;
            if (!layout || !member_alignment || !member_size || layout->offset > *frame.size ||
                *member_size > *frame.size - layout->offset) {
                fail(location, "meta aggregate requires supported complete object members");
                co_return false;
            }
            if (layout->bit_width) {
                if (*layout->bit_width == 0 || *layout->bit_width > *member_size * 8U ||
                    layout->bit_offset > *member_size * 8U - *layout->bit_width) {
                    fail(location, "meta bit-field has invalid target layout");
                    co_return false;
                }
                field = EvalMetaPointer::BitField{*layout->bit_width,
                    layout->bit_offset, layout->unit_bytes, clone_type(type), *frame.index};
            }
            child = member_storage_type(program_, member.type,
                record_byte_order(*frame.record, type));
            offset = static_cast<std::size_t>(layout->offset);
            size = *member_size;
            alignment = std::min<std::size_t>(layout->alignment, *member_alignment);
        } else {
            if (frame.next == type->lanes) {
                work.pop_back();
                continue;
            }
            child = type->element;
            offset = frame.next++ * *frame.stride;
            size = *frame.stride;
            alignment = *frame.alignment;
        }
        if (!frame.parent_alignment) {
            frame.parent_alignment = frame.base.extra().meta_pointer->access_alignment;
            if (!frame.parent_alignment) frame.parent_alignment = (co_await meta_object_alignment_async(type));
            if (!frame.parent_alignment) co_return false;
        }
        EvalValue value = frame.base;
        value.type = pointer_type(clone_type(child));
        value.type->pointee->may_alias = value.type->pointee->may_alias || may_alias(type);
        auto& pointer = *value.edit().meta_pointer;
        pointer.view_offset = *frame.index + offset;
        pointer.view_length = size;
        pointer.position = 0;
        pointer.access_alignment = std::min(*frame.parent_alignment, alignment);
        pointer.bit_field = std::move(field);
        work.emplace_back(std::move(value), MetaObjectAccess::RetainedSubobject);
    }
    co_return true;
}

bool Evaluator::live_meta_pointer(const EvalValue& value, SourceLocation location) {
    if (!value.extra().meta_pointer || !value.type ||
        value.type->kind != Type::Kind::Pointer || !value.type->pointee) {
        fail(location, "invalid meta pointer value");
        return false;
    }
    if (value.extra().meta_pointer->mutable_buffer &&
        !value.extra().meta_pointer->mutable_buffer->alive) {
        fail(location, "translation-time pointer refers to an object outside its lifetime");
        return false;
    }
    if (value.extra().meta_pointer->mutable_buffer &&
        value.extra().meta_pointer->mutable_buffer->frozen) {
        fail(location, "buffer data pointer was used after freeze");
        return false;
    }
    return true;
}

bool Evaluator::scalar_meta_pointer(const EvalValue& value, SourceLocation location) {
    if (!live_meta_pointer(value, location)) return false;
    if (!meta_scalar_type(value.type->pointee)) {
        fail(location, "meta pointer access requires a supported scalar type");
        return false;
    }
    return true;
}

EvaluationTask<bool> Evaluator::sized_meta_pointer_async(const EvalValue& value, SourceLocation location) {
    if (!live_meta_pointer(value, location)) co_return false;
    if (!meta_object_type(value.type->pointee) ||
        !(co_await meta_object_size_async(value.type->pointee))) {
        fail(location, "meta pointer arithmetic requires a supported complete object type");
        co_return false;
    }
    co_return true;
}

EvaluationTask<std::optional<std::size_t>> Evaluator::meta_access_index_async(const EvalValue& base,
                                              SourceLocation location,
                                              bool write) {
    if (!(co_await sized_meta_pointer_async(base, location))) co_return std::nullopt;
    const auto& pointer = *base.extra().meta_pointer;
    const auto size = pointer.bit_field ? pointer.bit_field->bytes
        : *(co_await meta_object_size_async(base.type->pointee));
    if (pointer.position > pointer.view_length ||
        size > pointer.view_length - pointer.position) {
        fail(location, write ? "meta pointer write is outside its view"
                             : "meta pointer read is outside its view");
        co_return std::nullopt;
    }
    const auto index = pointer.view_offset + pointer.position;
    if (write && !writable_meta_range(pointer, size, location)) co_return std::nullopt;
    auto alignment = pointer.access_alignment;
    if (!alignment) alignment = co_await meta_object_alignment_async(base.type->pointee);
    if (!alignment || index % *alignment != 0) {
        fail(location, base.type->pointee->kind == Type::Kind::Vector
            ? "misaligned meta pointer access for target vector type"
            : base.type->pointee->kind == Type::Kind::Record
                ? "misaligned meta pointer access for target record type"
            : "misaligned meta pointer access for target scalar type");
        co_return std::nullopt;
    }
    co_return index;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::decay_meta_array_async(EvalValue base,
                                          SourceLocation location) {
    if (!live_meta_pointer(base, location)) co_return std::nullopt;
    // An array without a bound extends to the end of the view.
    const bool open = base.type->pointee->omits_bound() && meta_object_type(base.type->pointee->element);
    if (!open && !(co_await sized_meta_pointer_async(base, location))) co_return std::nullopt;
    if (base.type->pointee->kind != Type::Kind::Array) co_return std::nullopt;
    auto& pointer = *base.edit().meta_pointer;
    auto size = pointer.view_length - std::min(pointer.position, pointer.view_length);
    if (!open) size = *(co_await meta_object_size_async(base.type->pointee));
    if (pointer.position > pointer.view_length ||
        size > pointer.view_length - pointer.position) {
        fail(location, "meta pointer read is outside its view");
        co_return std::nullopt;
    }
    const auto offset = pointer.view_offset + pointer.position;
    auto alignment = pointer.access_alignment;
    if (!alignment) alignment = co_await meta_object_alignment_async(base.type->pointee);
    if (!alignment || offset % *alignment != 0) {
        fail(location, "misaligned meta pointer access for target scalar type");
        co_return std::nullopt;
    }
    pointer.view_offset = offset;
    pointer.view_length = size;
    pointer.position = 0;
    auto element = clone_type(base.type->pointee->element);
    element->is_const = element->is_const || base.type->pointee->is_const;
    element->is_volatile = element->is_volatile || base.type->pointee->is_volatile;
    auto type = pointer_type(element);
    type->address_space = base.type->address_space;
    base.type = std::move(type);
    co_return base;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::meta_member_pointer_async(
    const Expr& expression) {
    if (!expression.left || !expression.right ||
        expression.right->kind != Expr::Kind::Name)
        co_return std::nullopt;
    std::optional<EvalValue> base;
    if (expression.text == "member") base = co_await meta_designator_pointer_async(*expression.left);
    else base = co_await this->expression_async(*expression.left);
    if (base && base->extra().address)
        if (auto view = co_await constant_pointer_async(*base, expression.location)) base = std::move(view);
    const auto owner = base && base->type && base->type->kind == Type::Kind::Pointer
        ? base->type->pointee : nullptr;
    MemberProjection* projection{};
    if (owner && owner->kind == Type::Kind::Record && !owner->is_union &&
        !work_ && !program_.expansion_constant_reads) {
        const auto found = projections_.find(&expression);
        if (found != projections_.end()) projection = &found->second.member;
        if (projection && projection->owner && projection->pointer->address_space == base->type->address_space &&
            owner->may_alias == projection->owner->may_alias && same_type(owner, projection->owner))
            co_return co_await meta_member_step_async(std::move(*base), nullptr, expression.location, projection);
        if (projection) {
            *projection = {};
            found->second.local.reset();
        }
    }
    const auto record = owner && owner->kind == Type::Kind::Record
        ? program_.record_definition(owner->nominal_key()) : nullptr;
    const auto lookup = record ? find_record_member(program_, *record, member_name(*expression.right))
                               : MemberLookup{};
    // A promoted member is reached through each embedded member in turn.
    for (std::size_t at = 0; base && at < std::max<std::size_t>(lookup.members.size(), 1); ++at)
        base = co_await meta_member_step_async(std::move(*base),
            lookup.member() ? lookup.members[at] : nullptr, expression.location,
            lookup.members.size() == 1 ? projection : nullptr);
    co_return base;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::meta_member_step_async(
    EvalValue base, const RecordMemberDecl* member, SourceLocation location,
    MemberProjection* cached) {
    const auto start = steps_;
    bool sized = base.extra().meta_pointer.has_value();
    if (sized) sized = co_await sized_meta_pointer_async(base, location);
    if (!sized || base.type->pointee->kind != Type::Kind::Record) {
        fail(location,
             "meta record member access requires a supported structure pointer");
        co_return std::nullopt;
    }
    if (!(co_await meta_record_effective_access_async(base, location)))
        co_return std::nullopt;
    if (cached && cached->owner)
        co_return project_member(std::move(base), *cached, location);
    std::optional<EvaluationMemberLayout> layout;
    if (member && program_.evaluation_member_layout)
        layout = co_await program_.evaluation_member_layout.async(
            base.type->pointee, member->member_name());
    const bool flexible = member && member->flexible();
    if (!member || !layout ||
        !meta_object_type(flexible ? member->type->element : member->type) ||
        (layout->bit_width && !is_integer(member->type)) ||
        meta_volatile_or_atomic(member->type)) {
        fail(location,
             "meta record member requires a supported non-volatile object type");
        co_return std::nullopt;
    }
    std::optional<std::size_t> member_size = 0;
    if (layout->bit_width) member_size = layout->unit_bytes;
    else if (!flexible) member_size = co_await meta_object_size_async(member->type);
    const auto record_size = (co_await meta_object_size_async(base.type->pointee));
    if (!member_size || !record_size ||
        layout->offset > *record_size ||
        *member_size > *record_size - layout->offset) {
        fail(location, "meta record member is outside its target layout");
        co_return std::nullopt;
    }
    const auto member_alignment = (co_await meta_object_alignment_async(member->type));
    const auto record_alignment =
        (co_await meta_object_alignment_async(base.type->pointee));
    if (!member_alignment || !record_alignment) {
        fail(location, "meta record alignment is unavailable");
        co_return std::nullopt;
    }
    const auto definition = program_.record_definition(base.type->pointee->nominal_key());
    auto type = clone_type(member_storage_type(program_, member->type,
        record_byte_order(*definition, base.type->pointee)));
    type->is_const = type->is_const || base.type->pointee->is_const;
    type->is_volatile = type->is_volatile ||
        base.type->pointee->is_volatile;
    type->may_alias = type->may_alias || may_alias(base.type->pointee);
    auto pointer_type_value = pointer_type(type);
    pointer_type_value->address_space = base.type->address_space;
    MemberProjection projection{base.type->pointee, std::move(pointer_type_value), member->type, *layout,
        *record_size, *record_alignment, *member_size, std::min<std::size_t>(layout->alignment, *member_alignment)};
    if (cached && start == steps_) {
        *cached = projection;
        if (!projection.owner->alignment) {
            auto& record = record_layouts_.try_emplace(projection.owner->nominal_key(), *record_size,
                *record_alignment, definition->attribute("may_alias") != nullptr).first->second;
            record.members.try_emplace(member->member_name(), *layout);
        }
    }
    co_return project_member(std::move(base), projection, location);
}

std::optional<EvalValue> Evaluator::project_member(EvalValue base, const MemberProjection& projection, SourceLocation location) {
    auto& pointer = *base.edit().meta_pointer;
    if (pointer.position > pointer.view_length ||
        projection.record_size > pointer.view_length - pointer.position) {
        fail(location, "meta pointer read is outside its view");
        return std::nullopt;
    }
    const auto record_offset = pointer.view_offset + pointer.position;
    const auto view_end = pointer.view_offset + pointer.view_length;
    const auto effective_record_alignment = pointer.access_alignment
        .value_or(projection.record_alignment);
    if (record_offset % effective_record_alignment != 0) {
        fail(location, "misaligned meta pointer access for target record type");
        return std::nullopt;
    }
    pointer.access_alignment = std::min<std::size_t>(
        effective_record_alignment,
        projection.alignment);
    if (base.type->pointee->is_union) {
        pointer.union_member_view = true;
        pointer.union_path.push_back({record_offset, projection.record_size, base.type->pointee, projection.declared});
    }
    if (projection.layout.bit_width) {
        const auto storage_bits = projection.size * 8U;
        if (*projection.layout.bit_width == 0 ||
            *projection.layout.bit_width > storage_bits ||
            projection.layout.bit_offset > storage_bits - *projection.layout.bit_width) {
            fail(location, "meta bit-field has invalid target layout");
            return std::nullopt;
        }
        pointer.bit_field = EvalMetaPointer::BitField{
            *projection.layout.bit_width, projection.layout.bit_offset, projection.layout.unit_bytes,
            clone_type(base.type->pointee), record_offset};
    } else {
        pointer.bit_field.reset();
    }
    pointer.view_offset = record_offset +
        static_cast<std::size_t>(projection.layout.offset);
    pointer.view_length = projection.size ? projection.size : view_end - pointer.view_offset;
    pointer.position = 0;
    if (meta_leaf_const(projection.declared)) pointer.protect_view();
    base.type = projection.pointer;
    return base;
}

// A compound literal's type; an omitted bound that source preparation has
// not completed comes from the initializer, whose values are not read.
EvaluationTask<TypePtr> Evaluator::compound_literal_type_async(TypePtr type, const Expr& initializer) {
    if (!type || type->kind != Type::Kind::Array || type->lanes) co_return type;
    auto normalized = co_await normalized_object_initializer_async(initializer, type);
    if (!normalized) co_return nullptr;
    if (!program_.evaluation_initializer_types) {
        fail(initializer.location, "target initializer layout is unavailable during translation-time execution");
        co_return nullptr;
    }
    type = clone_type(type);
    if (const auto extent = initializer_base_extent(*normalized, type,
            [&](const Expr& value) { return expression_type(value, false); })) {
        if (!complete_source_array_extent(type, *extent, program_, initializer.location,
                [&](SourceLocation at, std::string message) { fail(at, std::move(message)); }))
            co_return nullptr;
        co_return type;
    }
    const auto plan = co_await program_.evaluation_initializer_types.async(*normalized, type, {});
    if (!plan.valid) {
        fail(plan.error_location.file ? plan.error_location : initializer.location,
             plan.error_message.empty() ? "invalid aggregate initializer" : plan.error_message);
        co_return nullptr;
    }
    if (!complete_source_array_extent(type, plan.minimum_elements, program_,
            initializer.location, [&](SourceLocation at, std::string message) { fail(at, std::move(message)); }))
        co_return nullptr;
    co_return type;
}

// A fresh object initialized from the brace list.
EvaluationTask<std::optional<EvalValue>> Evaluator::compound_literal_async(TypePtr type, const Expr& initializer) {
    type = co_await compound_literal_type_async(std::move(type), initializer);
    if (!type) co_return std::nullopt;
    co_return co_await initialize_object_async(initializer, type);
}

// A literal has one object per block activation, or outside any block one
// per evaluator, initialized anew at each evaluation. Its location names
// it, since evaluation may work on a copy of the expression.
EvaluationTask<std::optional<EvalValue>> Evaluator::compound_literal_async(const Expr& expression) {
    if (!expression.type || !expression.left) co_return std::nullopt;
    auto value = co_await compound_literal_async(expression.type, *expression.left);
    if (!value) co_return value;
    auto& literals = scopes_.empty() ? translation_literals_ : scopes_.back().literals;
    const auto site = std::find_if(literals.begin(), literals.end(), [&](const auto& entry) {
        return entry.first.file == expression.location.file && entry.first.offset == expression.location.offset;
    });
    if (site == literals.end()) {
        literals.emplace_back(expression.location, *value);
        co_return value;
    }
    *site->second.extra().object = *value->extra().object;
    co_return site->second;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::meta_designator_pointer_async(const Expr& source) {
    const Expr* designator = &source;
    while (designator->kind == Expr::Kind::Parenthesized &&
           designator->left)
        designator = designator->left.get();
    if (designator->kind == Expr::Kind::CompoundLiteral) {
        const auto object = co_await compound_literal_async(*designator);
        if (!object) co_return std::nullopt;
        co_return object_pointer(*object, meta_leaf_const(designator->type));
    }
    if (designator->kind == Expr::Kind::Name) {
        auto* cell = lookup_mutable(*designator);
        if (cell && !translation_cell(*cell, designator->location)) co_return std::nullopt;
        if (cell && !cell->value.extra().object && meta_object_type(cell->value.type)) {
            if (!cell->storage) {
                auto storage = (co_await new_object_async(cell->value.type, designator->location));
                if (!storage) co_return std::nullopt;
                cell->storage = storage->extra().object;
                if (cell->initialized) {
                    auto pointer = object_pointer(*storage);
                    pointer.type->pointee->is_const = false;
                    if (!(co_await store_meta_pointer_async(pointer, cell->value, designator->location))) co_return std::nullopt;
                }
            }
            EvalValue value{UInt128{}, cell->value.type};
            value.edit().object = cell->storage;
            co_return object_pointer(value, cell->read_only || meta_leaf_const(value.type));
        }
        if (cell && cell->value.extra().object && cell->value.type &&
            (cell->value.type->kind == Type::Kind::Vector ||
             cell->value.type->kind == Type::Kind::Record ||
             cell->value.type->kind == Type::Kind::Array)) {
            co_return object_pointer(cell->value, cell->read_only || meta_leaf_const(cell->value.type));
        }
        if (const auto* object = cell ? nullptr : resolve_object(program_, current_function_, *designator)) {
            if (!constant_object_error(program_, *object))
                co_return co_await constant_view_async(*object, 0, pointer_type(object->type),
                                                       designator->location);
            if (object->compound_literal && object->initializer) {
                // A read-only view of the literal's initial value, which the
                // initializer that holds it may use, as a value read does.
                auto value = co_await compound_literal_async(object->type, *object->initializer);
                if (!value) co_return std::nullopt;
                auto pointer = object_pointer(*value, true);
                pointer.type->pointee->is_const = true;
                co_return pointer;
            }
        }
    }
    if (designator->kind == Expr::Kind::Unary &&
        designator->text == "*" && designator->left) {
        auto pointer = co_await this->expression_async(*designator->left);
        if (pointer && pointer->extra().address)
            if (auto view = co_await constant_pointer_async(*pointer, designator->location)) co_return view;
        co_return pointer;
    }
    if (designator->kind == Expr::Kind::Binary &&
        (designator->text == "member" ||
         designator->text == "pointer_member"))
        co_return (co_await meta_member_pointer_async(*designator));
    if (designator->kind == Expr::Kind::Binary &&
        designator->text == "index" && designator->left &&
        designator->right) {
        const auto owner = expression_type(*designator->left);
        if (owner && owner->kind == Type::Kind::Vector)
            co_return (co_await meta_vector_lane_pointer_async(*designator));
        auto base = (co_await this->expression_async(*designator->left));
        if (base && base->extra().address)
            if (auto view = co_await constant_pointer_async(*base, designator->location)) base = std::move(view);
        auto index = (co_await this->expression_async(*designator->right));
        if (!base || !index || !base->extra().meta_pointer) co_return std::nullopt;
        co_return (co_await meta_pointer_offset_async(*base, *index, false,
                                   designator->location));
    }
    auto value = (co_await this->expression_async(*designator));
    if (value && value->extra().object && value->type &&
        (value->type->kind == Type::Kind::Vector ||
         value->type->kind == Type::Kind::Record)) {
        auto owner = clone_type(value->type);
        owner->is_const = true;
        EvalValue pointer_value{UInt128{}, pointer_type(owner)};
        EvalMetaPointer pointer;
        pointer.mutable_buffer = value->extra().object;
        pointer.view_length = value->extra().object->data.size();
        pointer.protect_view();
        pointer_value.edit().meta_pointer = std::move(pointer);
        co_return pointer_value;
    }
    co_return std::nullopt;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::meta_vector_lane_pointer_async(const Expr& source) {
    if (!source.left || !source.right) co_return std::nullopt;
    auto base = (co_await meta_designator_pointer_async(*source.left));
    if (!base) {
        auto value = (co_await this->expression_async(*source.left));
        if (!value || !value->extra().object || !value->type ||
            value->type->kind != Type::Kind::Vector) co_return std::nullopt;
        auto owner = clone_type(value->type);
        owner->is_const = true;
        base = EvalValue{UInt128{}, pointer_type(owner)};
        EvalMetaPointer pointer;
        pointer.mutable_buffer = value->extra().object;
        pointer.view_length = value->extra().object->data.size();
        pointer.protect_view();
        base->edit().meta_pointer = std::move(pointer);
    }
    if (!base->extra().meta_pointer || !base->type ||
        base->type->kind != Type::Kind::Pointer ||
        !base->type->pointee ||
        base->type->pointee->kind != Type::Kind::Vector) co_return std::nullopt;
    const auto vector_type = base->type->pointee;
    const auto offset = (co_await meta_access_index_async(*base, source.location));
    if (!offset) co_return std::nullopt;
    auto lane = (co_await this->expression_async(*source.right));
    if (!lane || !is_integer(lane->type) ||
        integer_negative(lane->integer, integer_type(lane->type)) ||
        lane->integer.high != 0 || lane->integer.low >= vector_type->lanes) {
        fail(source.right->location, "meta vector lane index is outside its view");
        co_return std::nullopt;
    }
    const auto lane_size = (co_await meta_object_size_async(vector_type->element));
    const auto lane_alignment = (co_await meta_object_alignment_async(vector_type->element));
    if (!lane_size || !lane_alignment) co_return std::nullopt;
    auto& pointer = *base->edit().meta_pointer;
    pointer.view_offset = *offset +
        static_cast<std::size_t>(lane->integer.low) * *lane_size;
    pointer.view_length = *lane_size;
    pointer.position = 0;
    pointer.access_alignment = std::min<std::size_t>(
        pointer.access_alignment.value_or(*(co_await meta_object_alignment_async(vector_type))),
        *lane_alignment);
    pointer.bit_field.reset();
    auto element = clone_type(vector_type->element);
    element->is_const = element->is_const || vector_type->is_const;
    base->type = pointer_type(element);
    co_return base;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::meta_pointer_offset_async(EvalValue base,
                                             const EvalValue& index,
                                             bool subtract,
                                             SourceLocation location) {
    if (!(co_await sized_meta_pointer_async(base, location))) co_return std::nullopt;
    if (!is_integer(index.type)) {
        fail(location, "meta pointer offset requires an integer");
        co_return std::nullopt;
    }
    const auto type = integer_type(index.type);
    const bool negative = integer_negative(index.integer, type);
    const auto magnitude = negative
        ? mask_to(negate(index.integer), type.bits) : index.integer;
    if (magnitude.high != 0 ||
        magnitude.low > std::numeric_limits<std::size_t>::max()) {
        fail(location, "meta pointer offset is outside its view");
        co_return std::nullopt;
    }
    const auto amount = static_cast<std::size_t>(magnitude.low);
    auto& pointer = *base.edit().meta_pointer;
    const bool backwards = subtract != negative;
    const auto available = backwards ? pointer.position
        : pointer.view_length - pointer.position;
    const auto stride = *(co_await meta_object_size_async(base.type->pointee));
    if (amount > available / stride) {
        fail(location, "meta pointer offset is outside its view");
        co_return std::nullopt;
    }
    pointer.position = backwards ? pointer.position - amount * stride
                                 : pointer.position + amount * stride;
    co_return base;
}

bool Evaluator::writable_meta_range(const EvalMetaPointer& pointer, std::size_t size, SourceLocation location) {
    const auto start = pointer.view_offset + pointer.position;
    const auto& region = pointer.read_only_storage;
    if (start < region.end && region.begin < start + size) {
        fail(location, "translation-time evaluation cannot modify a const object");
        return false;
    }
    return true;
}

bool Evaluator::meta_write_target(const EvalValue& pointer, SourceLocation location) {
    if (pointer.extra().meta_pointer->constant_object) {
        fail(location, "translation-time evaluation cannot modify a const object");
        return false;
    }
    if (!pointer.extra().meta_pointer->mutable_buffer || pointer.type->pointee->is_const) {
        fail(location, "meta pointer write requires mutable supported storage");
        return false;
    }
    return true;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::memory_intrinsic_async(const Expr& expression) {
    if (const auto issue = source_memory_intrinsic_error(expression,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return std::nullopt;
    }
    std::vector<EvalValue> arguments;
    for (const auto& argument : expression.arguments) {
        auto value = co_await expression_async(*argument);
        if (!value) co_return std::nullopt;
        arguments.push_back(std::move(*value));
    }
    const auto location = expression.location;
    const auto operation = memory_intrinsic(expression);
    auto count = co_await convert_async(arguments[2], builtin_type(BuiltinType::Uptr), location);
    if (!count) co_return std::nullopt;
    std::optional<EvalValue> fill;
    if (operation == MemoryIntrinsic::Set) {
        fill = co_await convert_async(arguments[1], builtin_type(BuiltinType::U8), location);
        if (!fill) co_return std::nullopt;
    }
    if (count->integer == UInt128{}) co_return arguments[0];
    if (count->integer.high || count->integer.low > std::numeric_limits<std::size_t>::max()) {
        fail(location, "memory intrinsic count exceeds translation-time storage");
        co_return std::nullopt;
    }
    const auto size = static_cast<std::size_t>(count->integer.low);
    if (!step(location, size) || !charge_meta_bytes(size, location)) co_return std::nullopt;
    for (unsigned index = 0; index < (fill ? 1U : 2U); ++index) {
        auto& value = arguments[index];
        if (!value.extra().meta_pointer) {
            if (value.extra().string) {
                EvalMetaPointer pointer;
                pointer.immutable = value.extra().string;
                pointer.view_length = value.extra().string->size();
                pointer.position = value.extra().offset;
                value.edit().meta_pointer = std::move(pointer);
            } else if (auto view = co_await constant_pointer_async(value, location)) {
                value = std::move(*view);
            }
        }
        if (!value.extra().meta_pointer) {
            fail(location, "memory intrinsic cannot access these bytes during translation-time evaluation");
            co_return std::nullopt;
        }
        if (!live_meta_pointer(value, location) ||
            (index == 0 && !meta_write_target(value, location))) co_return std::nullopt;
        auto& pointer = *value.edit().meta_pointer;
        if (pointer.position > pointer.view_length || size > pointer.view_length - pointer.position) {
            fail(location, "memory intrinsic range is outside its translation-time object");
            co_return std::nullopt;
        }
        if (index == 0 && !writable_meta_range(pointer, size, location)) co_return std::nullopt;
        const auto pointee = value.type->pointee;
        const auto alignment = pointee->kind == Type::Kind::Builtin && pointee->builtin == BuiltinType::Void
            ? std::optional<std::size_t>(1) : co_await meta_object_alignment_async(pointee);
        if (!alignment || (pointer.view_offset + pointer.position) % *alignment != 0) {
            fail(location, "misaligned memory intrinsic pointer during translation-time evaluation");
            co_return std::nullopt;
        }
        value.type = pointer_type(builtin_type(BuiltinType::U8, index != 0));
        pointer.access_alignment = 1;
    }
    if (operation == MemoryIntrinsic::Copy) {
        const auto& to = *arguments[0].extra().meta_pointer;
        const auto& from = *arguments[1].extra().meta_pointer;
        const auto start = to.view_offset + to.position;
        const auto source_start = from.view_offset + from.position;
        if (to.mutable_buffer && to.mutable_buffer == from.mutable_buffer &&
            start < source_start + size && source_start < start + size) {
            fail(location, "$::memcpy ranges overlap during translation-time evaluation");
            co_return std::nullopt;
        }
    }
    std::string bytes(size, fill ? static_cast<char>(fill->integer.low) : 0);
    if (!fill) {
        auto source = arguments[1];
        for (std::size_t at = 0; at < size; ++at, ++source.edit().meta_pointer->position) {
            auto byte = co_await read_meta_pointer_async(source, location);
            if (!byte) co_return std::nullopt;
            bytes[at] = static_cast<char>(byte->integer.low);
        }
    }
    auto destination = arguments[0];
    for (std::size_t at = 0; at < size; ++at, ++destination.edit().meta_pointer->position)
        if (!(co_await store_meta_pointer_async(destination,
                EvalValue{UInt128{static_cast<unsigned char>(bytes[at])}, builtin_type(BuiltinType::U8)},
                location))) co_return std::nullopt;
    arguments[0].type = expression_type(*expression.arguments[0]);
    co_return arguments[0];
}

EvaluationTask<std::optional<EvalValue>> Evaluator::store_meta_pointer_async(std::optional<EvalValue> pointer,
                                            std::optional<EvalValue> source,
                                            SourceLocation location) {
    bool sized = pointer && source;
    if (sized) sized = co_await sized_meta_pointer_async(*pointer, location);
    if (!sized || !meta_write_target(*pointer, location)) co_return std::nullopt;
    const auto& target = *pointer->extra().meta_pointer;
    const auto offset = (co_await meta_access_index_async(*pointer, location, true));
    if (!offset) co_return std::nullopt;
    const auto extent = *(co_await meta_object_size_async(pointer->type->pointee));
    for (const auto& member : target.union_path)
        if (!activate_union_member(*target.mutable_buffer, member, location)) co_return std::nullopt;
    const auto erase_pointer_slots = [&] {
        std::erase_if(target.mutable_buffer->pointers, [&](const EvalBuffer::PointerObject& slot) {
            if (*offset >= slot.offset + slot.length || slot.offset >= *offset + extent) return false;
            // Partial writes cannot manufacture the unobservable remainder.
            if (*offset > slot.offset || extent < slot.length)
                std::fill_n(target.mutable_buffer->assigned.begin() +
                    static_cast<std::ptrdiff_t>(slot.offset), slot.length, 0);
            return true;
        });
    };
    if (pointer->type->pointee->kind == Type::Kind::Pointer || is_label_type(pointer->type->pointee)) {
        if (!(co_await meta_record_effective_access_async(*pointer, location, true))) co_return std::nullopt;
        source = (co_await convert_async(*source, pointer->type->pointee, location));
        if (!source) co_return std::nullopt;
        const bool untyped = may_alias(pointer->type->pointee);
        for (std::size_t byte = 0; byte < extent; ++byte) {
            const auto tag = target.mutable_buffer->effective_type[*offset + byte];
            if (!target.union_member_view && !untyped && tag != 0 && tag != 0xffU) {
                fail(location, "meta pointer write violates effective type");
                co_return std::nullopt;
            }
        }
        if (!untyped && !(co_await register_meta_record_async(*target.mutable_buffer, *offset,
                pointer->type->pointee, location)))
            co_return std::nullopt;
        erase_pointer_slots();
        const bool opaque = source->extra().meta_pointer || source->extra().string || source->extra().label_address ||
            (source->extra().address && source->extra().address->kind != AddressConstant::Kind::Absolute);
        if (is_label_type(source->type) && !opaque && !flat_code_addresses(location))
            co_return std::nullopt;
        const auto bits = opaque ? UInt128{} : source->extra().address
            ? source->extra().address->absolute : source->integer;
        const auto* space = model_address_space(pointer->type->pointee->address_space);
        const auto order = space && space->byte_order ? *space->byte_order : program_.evaluation_layout.byte_order;
        for (std::size_t byte = 0; byte < extent; ++byte) {
            const auto lane = order == EvaluationByteOrder::Little ? byte : extent - 1 - byte;
            target.mutable_buffer->data[*offset + byte] = static_cast<char>(
                shift_right(bits, static_cast<unsigned>(lane * 8)).low & 0xffU);
            target.mutable_buffer->assigned[*offset + byte] = 0xffU;
            if (!untyped) target.mutable_buffer->effective_type[*offset + byte] = 0xffU;
        }
        if (opaque) {
            if (!charge_meta_bytes(64 + type_name(source->type).size(), location)) co_return std::nullopt;
            auto saved = std::make_shared<EvalValue>(*source);
            EvalBuffer::PointerObject slot{*offset, extent, saved, {}, false};
            if (saved->extra().meta_pointer && saved->extra().meta_pointer->mutable_buffer) {
                slot.backing = saved->extra().meta_pointer->mutable_buffer;
                slot.has_backing = true;
                saved->edit().meta_pointer->mutable_buffer.reset();
            }
            target.mutable_buffer->pointers.push_back(std::move(slot));
        }
        co_return source;
    }
    if (pointer->type->pointee->kind == Type::Kind::Record ||
        pointer->type->pointee->kind == Type::Kind::Vector) {
        bool declared_record = false;
        if (pointer->type->pointee->kind == Type::Kind::Record &&
            !(co_await meta_record_effective_access_async(*pointer, location, true, &declared_record)))
            co_return std::nullopt;
        source = (co_await convert_async(*source, pointer->type->pointee,
                         location));
        if (!source || !source->extra().object) co_return std::nullopt;
        const auto size = *(co_await meta_object_size_async(pointer->type->pointee));
        const bool untyped = may_alias(pointer->type->pointee);
        for (std::size_t byte = 0; byte < size; ++byte) {
            const auto incoming = source->extra().object->effective_type[byte];
            const auto previous = target.mutable_buffer->effective_type[*offset + byte];
            // Copying a checked record can replace the active alternative
            // of any union in it, and hence the effective tags of its bytes.
            if (!declared_record && !target.union_member_view && !untyped && incoming != 0 && previous != 0 &&
                incoming != previous &&
                (incoming == 0xffU || previous == 0xffU ||
                 !compatible_meta_type(
                     static_cast<BuiltinType>(previous - 1),
                     static_cast<BuiltinType>(incoming - 1)))) {
                fail(location,
                     "meta pointer write violates effective type");
                co_return std::nullopt;
            }
        }
        erase_pointer_slots();
        // A whole-value store also replaces implicit (first) alternatives.
        std::erase_if(target.mutable_buffer->active_members, [&](const auto& member) {
            return member.offset >= *offset && member.offset + member.size <= *offset + size &&
                std::ranges::none_of(target.union_path, [&](const auto& parent) {
                    return parent.offset == member.offset && parent.owner->nominal_key() == member.owner->nominal_key();
                });
        });
        if (!copy_union_members(*target.mutable_buffer, *offset, *source->extra().object, 0, size, location))
            co_return std::nullopt;
        for (const auto& slot : source->extra().object->pointers) {
            if (!charge_meta_bytes(64 + type_name(slot.value->type).size(), location)) co_return std::nullopt;
            auto copy = slot;
            copy.offset += *offset;
            target.mutable_buffer->pointers.push_back(std::move(copy));
        }
        for (std::size_t byte = 0; byte < size; ++byte) {
            target.mutable_buffer->data[*offset + byte] = source->extra().object->data[byte];
            target.mutable_buffer->assigned[*offset + byte] = source->extra().object->assigned[byte];
            if (!untyped)
                target.mutable_buffer->effective_type[*offset + byte] =
                    source->extra().object->effective_type[byte];
        }
        if (!untyped && !(co_await register_meta_record_async(*target.mutable_buffer, *offset,
                pointer->type->pointee, location)))
            co_return std::nullopt;
        co_return source;
    }
    if (!scalar_meta_pointer(*pointer, location)) co_return std::nullopt;
    const auto size = meta_scalar_size(*pointer);
    const auto access_type = pointer->type->pointee->builtin;
    // Like a byte access, a may_alias access neither checks nor
    // establishes an effective type.
    const bool untyped = byte_meta_type(access_type) || may_alias(pointer->type->pointee);
    if (!untyped && !target.bit_field &&
        !(co_await meta_record_effective_access_async(*pointer, location, true))) co_return std::nullopt;
    if (!untyped && !target.union_member_view &&
        (!target.bit_field || !(co_await meta_bit_field_record_view_async(target)))) {
        for (std::size_t index = 0; index < size; ++index) {
            if (target.bit_field) {
                const auto lane = pointer->type->pointee->byte_order.value_or(program_.evaluation_layout.byte_order) ==
                    EvaluationByteOrder::Little ? index : size - 1 - index;
                if (!field_byte(*target.bit_field, lane).mask)
                    continue;
            }
            const auto tag = target.mutable_buffer->effective_type[*offset + index];
            if (tag != 0 &&
                !compatible_meta_type(static_cast<BuiltinType>(tag - 1),
                                      access_type)) {
                fail(location,
                    "meta pointer write violates effective type");
                co_return std::nullopt;
            }
        }
    }
    source = (co_await convert_async(*source, pointer->type->pointee,
                     location));
    if (!source) co_return std::nullopt;
    if (!(co_await register_meta_record_async(*target.mutable_buffer, *offset, pointer->type->pointee, location))) co_return std::nullopt;
    erase_pointer_slots();
    const auto bits = source->floating ? source->floating->bits
                                       : source->integer;
    if (target.bit_field) {
        if (target.bit_field->owner && !target.union_member_view &&
            !(co_await meta_bit_field_record_view_async(target))) {
            const auto owner_size = (co_await meta_object_size_async(target.bit_field->owner));
            if (!owner_size) co_return std::nullopt;
            for (std::size_t byte = 0; byte < *owner_size; ++byte) {
                const auto tag = target.mutable_buffer->effective_type[
                    target.bit_field->owner_offset + byte];
                if (tag != 0 && !(co_await meta_object_accepts_tag_at_async(
                        target.bit_field->owner, byte, tag))) {
                    fail(location,
                         "meta pointer write violates aggregate effective type");
                    co_return std::nullopt;
                }
            }
        }
        if (target.bit_field->owner &&
            !(co_await register_meta_record_async(*target.mutable_buffer,
                target.bit_field->owner_offset, target.bit_field->owner,
                location))) co_return std::nullopt;
        for (std::size_t index = 0; index < size; ++index) {
            const auto lane = pointer->type->pointee->byte_order.value_or(program_.evaluation_layout.byte_order) ==
                EvaluationByteOrder::Little ? index : size - 1 - index;
            const auto part = field_byte(*target.bit_field, lane);
            if (!part.mask) continue;
            auto& dest = target.mutable_buffer->data[*offset + index];
            dest = static_cast<char>(part.insert(static_cast<std::uint8_t>(dest), bits));
            target.mutable_buffer->assigned[*offset + index] |= part.mask;
            target.mutable_buffer->effective_type[*offset + index] =
                static_cast<std::uint8_t>(access_type) + 1;
        }
        co_return EvalValue{convert_meta_bit_field(bits, *pointer),
                         clone_type(pointer->type->pointee)};
    }
    const auto payload = access_type == BuiltinType::F80 && pointer->type->pointee->byte_order
        ? 10U : size;
    const auto order = pointer->type->pointee->byte_order.value_or(program_.evaluation_layout.byte_order);
    for (std::size_t index = 0; index < size; ++index) {
        const auto lane = order == EvaluationByteOrder::Little || index >= payload
            ? index : payload - 1 - index;
        target.mutable_buffer->data[*offset + index] = static_cast<char>(
            index >= payload ? 0 : shift_right(bits, static_cast<unsigned>(lane * 8)).low & 0xffU);
        target.mutable_buffer->assigned[*offset + index] = 0xffU;
        if (!untyped)
            target.mutable_buffer->effective_type[*offset + index] =
                static_cast<std::uint8_t>(access_type) + 1;
    }
    co_return source;

}

EvaluationTask<std::optional<EvalValue>> Evaluator::assign_async(const Expr& expression, std::string_view operation,
                              const Expr& left, const Expr& right,
                              std::optional<EvalValue>* previous_value) {
    const Expr* designator = &left;
    while (designator && designator->kind == Expr::Kind::Parenthesized)
        designator = designator->left.get();
    auto* destination = designator && designator->kind == Expr::Kind::Name ? lookup_mutable(*designator) : nullptr;
    if (designator &&
        ((destination && (destination->storage || destination->value.extra().object)) ||
         (designator->kind == Expr::Kind::Binary &&
          (designator->text == "index" ||
           designator->text == "member" ||
           designator->text == "pointer_member")) ||
         (designator->kind == Expr::Kind::Unary && designator->text == "*"))) {
        auto pointer = (co_await meta_designator_pointer_async(*designator));
        if (!pointer || !pointer->extra().meta_pointer) {
            fail(designator->location,
                "translation-time assignment requires a meta data pointer");
            co_return std::nullopt;
        }
        if (!(co_await sized_meta_pointer_async(*pointer, designator->location)) ||
            !meta_write_target(*pointer, designator->location)) co_return std::nullopt;
        const auto offset = (co_await meta_access_index_async(*pointer, designator->location, true));
        if (!offset) co_return std::nullopt;
        std::optional<EvalValue> prior_value;
        if (operation != "=") {
            if (pointer->type->pointee->kind != Type::Kind::Pointer &&
                !is_vector(pointer->type->pointee) &&
                !scalar_meta_pointer(*pointer, designator->location)) {
                fail(designator->location,
                     "meta aggregate compound assignment requires an implemented value operator");
                co_return std::nullopt;
            }
            prior_value = (co_await read_meta_pointer_async(*pointer, designator->location));
            if (!prior_value) co_return std::nullopt;
            if (previous_value) *previous_value = prior_value;
        }
        record_read_.reset();
        auto source = (co_await this->expression_async(right));
        if (!source) co_return std::nullopt;
        if (operation == "=" && pointer->type->pointee->kind == Type::Kind::Record &&
            record_read_ && record_read_->storage == pointer->extra().meta_pointer->mutable_buffer.get() &&
            object_designator(right)) {
            // The source read last is the object the lvalue designates.
            const auto size = *(co_await meta_object_size_async(pointer->type->pointee));
            if (record_read_->offset < *offset + size && *offset < record_read_->offset + record_read_->size &&
                (record_read_->offset != *offset || record_read_->size != size)) {
                fail(expression.location, "record assignment source partially overlaps its destination");
                co_return std::nullopt;
            }
        }
        if (prior_value) {
            if (prior_value->extra().meta_pointer && operation != "+=" && operation != "-=") {
                fail(expression.location, "pointer compound assignment requires += or -=");
                co_return std::nullopt;
            }
            if (prior_value->extra().meta_pointer)
                source = co_await meta_pointer_offset_async(*prior_value, *source,
                    operation == "-=", expression.location);
            else if (is_vector(prior_value->type))
                source = co_await vector_binary_values_async(
                    operation.substr(0, operation.size() - 1), *prior_value, *source, expression.location);
            else source = co_await scalar_binary_values_async(
                operation.substr(0, operation.size() - 1), *prior_value, *source, expression.location);
            if (!source) co_return std::nullopt;
        }
        co_return (co_await store_meta_pointer_async(pointer, source, designator->location));
    }
    if (!destination) co_return std::nullopt;
    if (!translation_cell(*destination, designator->location)) co_return std::nullopt;
    if (destination->read_only) {
        fail(expression.location, "cannot write a const cell");
        co_return std::nullopt;
    }
    const auto destination_type = destination->value.type;
    std::optional<EvalValue> result;
    if (operation == "=") {
        result = co_await this->expression_async(right);
    } else {
        if (previous_value) {
            if (!readable_cell(*destination, designator->location)) co_return std::nullopt;
            previous_value->emplace(destination->value);
        }
        result = co_await binary_async(expression, operation.substr(0, operation.size() - 1), left, right);
    }
    if (!result) co_return std::nullopt;
    if (result->integer_scalar() && is_integer(destination_type) &&
        !destination_type->is_volatile && !destination_type->is_atomic) {
        // A scalar cell already owns its prepared destination type.
        result->integer = convert_integer(result->integer, integer_type(result->type), integer_type(destination_type));
        result->type = destination_type;
    } else {
        result = co_await convert_async(std::move(*result), destination_type, expression.location);
        if (!result) co_return std::nullopt;
    }
    *destination = {*result, true, false};
    co_return result;
}

} // namespace cross
