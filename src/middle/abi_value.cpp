// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "middle/abi_value.hpp"

#include <limits>

namespace cross::hir {
namespace {

ScalarMode scalar_mode(const hir::Module& module, hir::TypeId id, const AbiEntry& abi) {
    const auto& type = module.type(id);
    const auto bits = type_bits(module, id);
    if (type.kind == hir::Type::Kind::Pointer && model_address_space(type.address_space))
        return ScalarMode::integer(static_cast<std::uint16_t>(bits));
    if (type.kind == hir::Type::Kind::Pointer ||
        (type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::Label)) {
        return ScalarMode::pointer(static_cast<std::uint16_t>(abi.address_bits));
    }
    if (type.kind == hir::Type::Kind::Record) return ScalarMode::aggregate(bits);
    if (type.kind == hir::Type::Kind::Array) return ScalarMode::array(bits);
    if (type.kind == hir::Type::Kind::Vector) return ScalarMode::vector(bits);
    if (is_floating(module, id)) return ScalarMode::floating(bits);
    return bits == 0 ? ScalarMode::zero() : ScalarMode::integer(bits);
}

} // namespace

AbiValue abi_value_for(const hir::Module& module, hir::TypeId id, const TargetInfo& target,
                       const AbiEntry& abi, ValueTransport transport) {
    AbiValue result;
    result.byte_order = target.data_layout.byte_order;
    result.mode = scalar_mode(module, id, abi);
    result.transport = transport;
    result.signed_integer = is_signed_integer(module, id);
    // A value is transported as its type without the type's own request.
    result.alignment_bits = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(hir::natural_alignment(module, id, target).value_or(1),
                                max_record_transfer_bytes) * 8U);
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto& record = module.record(*type.record);
        result.union_value = record.is_union;
        result.flexible_array = record.flexible.has_value();
        for (const auto& part : hir::record_parts(module, record, target)) {
            result.elements.push_back(abi_value_for(module, part.type, target, abi));
            result.elements.back().bits = part.bits;
            result.element_offsets_bits.push_back(static_cast<std::uint32_t>(part.offset * 8U));
        }
    } else if (type.kind == hir::Type::Kind::Vector && type.element) {
        result.element_count = type.lanes;
        result.elements.push_back(abi_value_for(module, *type.element, target, abi));
    } else if (type.kind == hir::Type::Kind::Array && type.element) {
        auto element = abi_value_for(module, *type.element, target, abi);
        result.element_count = type.lanes;
        const auto size = layout_size(module, *type.element, target).value_or(0);
        const auto stride = size <= std::numeric_limits<unsigned>::max() ? static_cast<unsigned>(size) * 8U : 0U;
        if (stride == element.mode.bits) {
            result.elements.push_back(std::move(element));
            return result;
        }
        // Padded elements are placed explicitly at their storage stride.
        result.mode = ScalarMode::array(static_cast<std::uint32_t>(std::min<std::uint64_t>(
            std::uint64_t{stride} * type.lanes, max_record_transfer_bytes * 8U)));
        for (std::uint32_t index = 0; index < type.lanes; ++index) {
            result.elements.push_back(element);
            result.element_offsets_bits.push_back(index * stride);
        }
    }
    return result;
}

} // namespace cross::hir
