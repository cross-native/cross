// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <type_traits>

namespace cross::mir {

template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedFunction>
void mir_fields(Archive& archive, T&& node) {
    auto&& [target_override, interface_registers, private_call_ranges, inline_listing_estimate, naked_stack_bytes, source,
        location, result_type, entry, parameters, slots, values, effects, blocks, body_labels,
        inline_sites, debug_variables, debug_bindings] = node;
    // Private call ranges are transient and seeded bodies bypass the fit cache.
    archive(interface_registers, inline_listing_estimate, naked_stack_bytes, source, location, result_type, entry,
        parameters, slots, values, effects, blocks, body_labels, inline_sites, debug_variables,
        debug_bindings);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedSlot>
void mir_fields(Archive& archive, T&& node) {
    auto&& [id, location, type, name, physical_location, is_volatile, address_taken,
        live_on_return, minimum_alignment, source_parameter, declared, provides_storage,
        distinct, result, rounded_alignment, variadic_binding] = node;
    archive(id, location, type, name, physical_location, is_volatile, address_taken,
        live_on_return, minimum_alignment, source_parameter, declared, provides_storage,
        distinct, result, rounded_alignment, variadic_binding);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedValue>
void mir_fields(Archive& archive, T&& node) {
    auto&& [integer, integer_high, location, operands, call_arguments, incoming, access_offset,
        bit_field_region, lane_access, rare, id, type, parameter_index, parameter_byte_offset,
        inline_site, effect_input, effect_output, slot, callee, call_signature, label, object,
        memory_alignment, access_record, access_begin, access_end, instruction_form, call_probe,
        type_classes, variadic_state, kind, unary, binary, cast, intrinsic, atomic, memory_order,
        failure_order, is_volatile_access, must_tail, bound, undefines_memory, keep_in_loop,
        array_bounds_trap, partial_update_read, copy_out_read, aggregate_initializer_store,
        parameter_address, parameter_stack_address, parameter_memory, parameter_unused,
        parameter_fields] = node;
    archive(id, type, kind, unary, binary, cast, intrinsic, atomic, memory_order,
        failure_order, is_volatile_access, must_tail, bound, undefines_memory, keep_in_loop,
        array_bounds_trap, partial_update_read, copy_out_read, aggregate_initializer_store,
        parameter_address, parameter_stack_address, parameter_memory, parameter_unused,
        parameter_fields, parameter_index, parameter_byte_offset, integer, integer_high,
        location, inline_site, operands,
        call_arguments, incoming, effect_input, effect_output, slot, callee, call_signature,
        label, object, memory_alignment, type_classes, access_record, access_offset, access_begin, access_end,
        bit_field_region, lane_access, variadic_state, instruction_form, call_probe, rare);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::FixedOperand>
void mir_fields(Archive& archive, T&& node) {
    archive(node.reg, node.index, node.displacement, node.scale, node.memory);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedValue::RareMembers>
void mir_fields(Archive& archive, T&& node) {
    auto&& [fixed_operands, patch_sink, patch_initial_address, patch_id, interleave, lanes16, lanes24] = node;
    archive(fixed_operands, patch_sink, patch_initial_address, patch_id, interleave, lanes16, lanes24);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedEffect>
void mir_fields(Archive& archive, T&& node) {
    auto&& [id, location, kind, input, operation, incoming] = node;
    archive(id, location, kind, input, operation, incoming);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedBlock>
void mir_fields(Archive& archive, T&& node) {
    auto&& [id, location, values, predecessors, terminator, effect, probes, copies_priced, entered] = node;
    archive(id, location, values, predecessors, terminator, effect, probes, copies_priced, entered);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ProbeOrigin>
void mir_fields(Archive& archive, T&& node) {
    auto&& [id, site, kind] = node;
    archive(id, site, kind);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedTerminator>
void mir_fields(Archive& archive, T&& node) {
    auto&& [kind, location, value, successors, effect, inline_site, in_memory,
        memory_alignment, naked_must_tail] = node;
    archive(kind, location, value, successors, effect, inline_site, in_memory,
        memory_alignment, naked_must_tail);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedLabel>
void mir_fields(Archive& archive, T&& node) {
    auto&& [label, block, external] = node;
    archive(label, block, external);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::InlineSite>
void mir_fields(Archive& archive, T&& node) {
    auto&& [callee, location, parent, call_probe] = node;
    archive(callee, location, parent, call_probe);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::DebugArgument>
void mir_fields(Archive& archive, T&& node) {
    auto&& [kind, value] = node;
    archive(kind, value);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::DebugVariable>
void mir_fields(Archive& archive, T&& node) {
    auto&& [name, type, location, parameter, slot, inline_site, origin, fragment,
        argument, output_channel, constant_storage] = node;
    archive(name, type, location, parameter, slot, inline_site, origin, fragment, argument,
            output_channel, constant_storage);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::DebugBinding>
void mir_fields(Archive& archive, T&& node) {
    auto&& [variable, value, block, after, before, constant] = node;
    archive(variable, value, block, after, before, constant);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::DebugFragment>
void mir_fields(Archive& archive, T&& node) {
    auto&& [variable, offset, extent] = node;
    archive(variable, offset, extent);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedValue::BitFieldRegion>
void mir_fields(Archive& archive, T&& node) {
    auto&& [width, offset] = node;
    archive(width, offset);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::ManagedValue::LaneAccess>
void mir_fields(Archive& archive, T&& node) {
    auto&& [index] = node;
    archive(index);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::PhiIncoming>
void mir_fields(Archive& archive, T&& node) {
    auto&& [predecessor, value] = node;
    archive(predecessor, value);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::CallArgument>
void mir_fields(Archive& archive, T&& node) {
    auto&& [value, cell, type, unnamed, in_memory, memory_alignment, native_piece_count, prepared]
        = node;
    archive(value, cell, type, unnamed, in_memory, memory_alignment, native_piece_count, prepared);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::EffectIncoming>
void mir_fields(Archive& archive, T&& node) {
    auto&& [predecessor, effect] = node;
    archive(predecessor, effect);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, mir::PatchSink>
void mir_fields(Archive& archive, T&& node) {
    auto&& [object, offset, representation, storage_bytes] = node;
    archive(object, offset, representation, storage_bytes);
}
template<class Archive, class T> requires std::is_same_v<std::remove_cvref_t<T>, data::AddressConstant>
void mir_fields(Archive& archive, T&& node) {
    auto&& [kind, object, function, label, addend] = node;
    archive(kind, object, function, label, addend);
}
} // namespace cross::mir
