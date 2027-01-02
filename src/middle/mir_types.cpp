// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_types.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "middle/abi_value.hpp"

#include <cstdint>
#include <string_view>

namespace cross::mir {

std::uint64_t storage_size(const hir::Module& module, hir::TypeId id,
                           const TargetInfo& target) {
    return hir::layout_size(module, id, target).value_or(0);
}

unsigned storage_alignment(const hir::Module& module, hir::TypeId id,
                           const TargetInfo& target) {
    return static_cast<unsigned>(hir::layout_alignment(module, id, target).value_or(1));
}

// What a dereference may assume and an access requires: the alignment of the
// type without a (typedef) request that raises it, or the lower one requested.
unsigned access_alignment(const hir::Module& module, hir::TypeId id,
                          const TargetInfo& target) {
    const auto natural = static_cast<unsigned>(hir::natural_alignment(module, id, target).value_or(1));
    const auto requested = module.type(id).alignment;
    return requested && requested < natural ? requested : natural;
}

bool integer_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin &&
           type.builtin >= BuiltinType::Bool && type.builtin <= BuiltinType::Uptr;
}

bool unsigned_integer_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin) return false;
    switch (type.builtin) {
    case BuiltinType::Bool:
    case BuiltinType::U8:
    case BuiltinType::U16:
    case BuiltinType::U32:
    case BuiltinType::U64:
    case BuiltinType::U128:
    case BuiltinType::Uptr: return true;
    default: return false;
    }
}

bool floating_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin &&
           (type.builtin == BuiltinType::F32 ||
            type.builtin == BuiltinType::F64 ||
            type.builtin == BuiltinType::F80 ||
            type.builtin == BuiltinType::F128 ||
            type.builtin == BuiltinType::Fptr);
}

bool pointer_type(const hir::Module& module, hir::TypeId id) {
    return module.type(id).kind == hir::Type::Kind::Pointer;
}

bool vector_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Vector && !type.scalable &&
           type.element && type.lanes != 0;
}

bool array_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Array && type.element;
}

bool vector_integer_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return vector_type(module, id) && integer_type(module, *type.element);
}

bool vector_floating_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return vector_type(module, id) && floating_type(module, *type.element);
}

bool label_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin &&
           type.builtin == BuiltinType::Label;
}

// A known foreign label has no local successors. A register-held target
// in a naked body may leave the function even when it has no local labels,
// and a naked body's musttail jumps to a function.
bool external_label_transfer(const ManagedFunction& function, const ManagedTerminator& terminator,
                             const hir::Module& module) {
    if (!module.function(function.source).naked || !terminator.successors.empty() || !terminator.value ||
        terminator.value->value >= function.values.size()) return false;
    const auto& value = function.values[terminator.value->value];
    if (value.kind == ValueKind::FunctionAddress && value.callee) return true;
    if (!label_type(module, value.type)) return false;
    if (value.kind != ValueKind::LabelAddress || !value.label) return true;
    const auto& label = module.labels.at(value.label->value);
    return label.owner != function.source && hir::compatible_label_transfer(module, function.source, label);
}

// A computed goto can reach a label whose address the group takes, and a
// global label, whose address other groups can take.
bool computed_goto_target(const hir::Label& label) {
    return label.address_taken || label.is_global;
}

bool scalar_type(const hir::Module& module, hir::TypeId id) {
    return integer_type(module, id) || floating_type(module, id) ||
           pointer_type(module, id) || label_type(module, id);
}

bool record_value_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Record || !type.record ||
        type.is_atomic) {
        return false;
    }
    const auto& record = module.record(*type.record);
    return record.complete && record.size != 0 &&
           record.size <= max_record_transfer_bytes;
}

bool managed_value_type(const hir::Module& module, hir::TypeId id) {
    return scalar_type(module, id) || vector_type(module, id) ||
           record_value_type(module, id);
}

bool managed_object_type(const hir::Module& module, hir::TypeId id) {
    if (managed_value_type(module, id)) return true;
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto& record = module.record(*type.record);
        return !type.is_atomic && record.complete && record.size != 0;
    }
    return array_type(module, id) && !type.is_atomic &&
           managed_object_type(module, *type.element);
}

bool atomic_object_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.is_atomic && scalar_type(module, id) &&
           !(type.kind == hir::Type::Kind::Builtin &&
             (type.builtin == BuiltinType::Void ||
              type.builtin == BuiltinType::Label));
}

// Scalar promotion's cell rule, apart from `live_on_return`.
bool promotable_scalar_slot(const ManagedSlot& slot,
                            const hir::Module& module) {
    const auto& type = module.type(slot.type);
    return !slot.is_volatile && !slot.physical_location &&
           !slot.address_taken && !type.is_atomic &&
           (type.kind == hir::Type::Kind::Builtin ||
            type.kind == hir::Type::Kind::Pointer);
}

bool promotable_slot(const ManagedSlot& slot, const hir::Module& module) {
    return promotable_scalar_slot(slot, module) ||
           (!slot.is_volatile && !slot.physical_location && !slot.address_taken &&
            vector_type(module, slot.type) && !module.type(slot.type).is_atomic);
}

bool atomic_intrinsic(std::string_view name) {
    return atomic_builtin(name) != AtomicBuiltin::None;
}

bool representation_compatible(const hir::Module& module, hir::TypeId left,
                               hir::TypeId right) {
    if (left == right) return true;
    const auto& lhs = module.type(left);
    const auto& rhs = module.type(right);
    return lhs.kind == rhs.kind && lhs.builtin == rhs.builtin &&
           lhs.pointee == rhs.pointee && lhs.record == rhs.record &&
           lhs.address_space == rhs.address_space &&
           lhs.function == rhs.function && lhs.element == rhs.element &&
           lhs.lanes == rhs.lanes && lhs.scalable == rhs.scalable &&
           lhs.is_atomic == rhs.is_atomic &&
           lhs.nominal_key() == rhs.nominal_key();
}

bool unqualified_representation_compatible(const hir::Module& module,
                                           hir::TypeId left,
                                           hir::TypeId right) {
    const auto& lhs = module.type(left);
    const auto& rhs = module.type(right);
    return lhs.kind == rhs.kind && lhs.builtin == rhs.builtin &&
           lhs.pointee == rhs.pointee && lhs.element == rhs.element &&
           lhs.address_space == rhs.address_space &&
           lhs.record == rhs.record &&
           lhs.function == rhs.function && lhs.lanes == rhs.lanes &&
           lhs.scalable == rhs.scalable && lhs.nominal_key() == rhs.nominal_key();
}

bool signed_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Vector && type.element) {
        return signed_type(module, *type.element);
    }
    if (type.kind != hir::Type::Kind::Builtin) return false;
    return type.builtin == BuiltinType::I8 || type.builtin == BuiltinType::I16 ||
           type.builtin == BuiltinType::I32 || type.builtin == BuiltinType::I64 ||
           type.builtin == BuiltinType::I128 || type.builtin == BuiltinType::Iptr;
}

bool void_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::Void;
}

} // namespace cross::mir
