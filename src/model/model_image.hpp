// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/model.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace cross {

std::string_view shipped_model_image(std::string_view key);
void read_catalog(InstructionTable& table, std::string_view image);
void prepare_edits(InstructionTable& table, std::span<const std::shared_ptr<ModelDeclaration>> declarations);
void replace_instruction(InstructionTable& table, ModelInstruction&& replacement);
std::optional<std::string_view> selected_model_architecture(
    const ModelRegistry& registry, const CompilerOptions& options);


// The writer and reader are built for the same host, from the same headers.
// Only scalars have a native representation in the image. Strings and
// sequences are length-prefixed. Views borrow the executable's read-only data.
template<bool writing>
class ModelImage {
public:
    std::string output;
    std::string_view input;

    template<class... T>
    void operator()(T&... items) { (field(items), ...); }

    static const auto& declarations(const ModelRegistry& r) { return r.declarations_; }

    void common(ModelRegistry& r) {
        (*this)(r.profiles_, r.manglings_, r.optimizations_, r.unwinds_, r.debugs_,
                r.data_bases_, r.init_tables_, r.address_spaces_, r.origins_);
    }

    void registry_forms(InstructionTable& table) {
        (*this)(table.architecture, table.costs, table.cost_listing, table.builtins,
                table.builtin_costs, table.builtin_entries, table.unexposed);
    }

private:
    template<class T> requires (std::is_arithmetic_v<T> || std::is_enum_v<T>)
    void field(T& scalar) {
        if constexpr (writing) {
            output.append(reinterpret_cast<const char*>(&scalar), sizeof(T));
        } else {
            std::memcpy(&scalar, input.data(), sizeof(T));
            input.remove_prefix(sizeof(T));
        }
    }

    std::uint32_t length(std::size_t count) {
        if constexpr (writing)
            if (count > UINT32_MAX) throw std::length_error("model image field too long");
        auto size = static_cast<std::uint32_t>(count);
        field(size);
        return size;
    }

    void field(std::string_view& text) {
        const auto size = length(text.size());
        if constexpr (writing) {
            output.append(text);
        } else {
            text = input.substr(0, size);
            input.remove_prefix(size);
        }
    }

    void field(std::string& text) {
        std::string_view view = text;
        field(view);
        if constexpr (!writing) text = view;
    }

    template<class T>
    void field(std::vector<T>& items) {
        const auto size = length(items.size());
        if constexpr (!writing) items.resize(size);
        for (auto& item : items) field(item);
    }

    template<class T, std::size_t n>
    void field(std::array<T, n>& items) {
        for (auto& item : items) field(item);
    }

    template<class T, class U>
    void field(std::pair<T, U>& item) { (*this)(item.first, item.second); }

    template<class T>
    void field(std::optional<T>& item) {
        bool present = item.has_value();
        field(present);
        if (!present) return;
        if constexpr (!writing) item.emplace();
        field(*item);
    }

    template<class T>
    void field(std::shared_ptr<T>& previous) {
        bool present = static_cast<bool>(previous);
        field(present);
        if (!present) return;
        if constexpr (!writing) previous = std::make_shared<T>();
        field(*previous);
    }

    void field(HazardStages& stages) {
        std::vector<std::pair<std::string, unsigned>> ordered;
        if constexpr (writing) {
            ordered.assign(stages.begin(), stages.end());
            std::ranges::sort(ordered);
        }
        field(ordered);
        if constexpr (!writing) stages.insert(ordered.begin(), ordered.end());
    }

    void field(OptionValue& option) {
        auto index = static_cast<unsigned char>(option.index());
        field(index);
        if constexpr (!writing) {
            if (index == 1) option.emplace<1>();
            if (index == 2) option.emplace<2>();
        }
        std::visit([&](auto& part) { field(part); }, option);
    }

    // Structured bindings make additions to a record a compile-time error
    // until both the reader and writer account for the new fields.
#define RECORD(Type, ...)                     \
    void field(Type& row) {                   \
        auto& [__VA_ARGS__] = row;            \
        (*this)(__VA_ARGS__);                 \
    }
    RECORD(AbiId, value)
    RECORD(AbiStateId, value)
    RECORD(AbiVariadicField, state, offset)
    RECORD(AbiVariadicState, id, canonical_name, type, kind, required_features, forbidden_features,
           cursor, base, stride, limit, alignment, field_names, fields, record_bytes, record_alignment,
           llvm_va_list_offset)
    RECORD(AbiVariadicShadow, canonical_name, source_bank, target_bank, fixed_arguments,
           unnamed_arguments)
    RECORD(AbiRegisterBank, canonical_name, register_class, cursor, arguments, results, register_bits,
           backfill_units)
    RECORD(AbiRule, canonical_name, matches, action, bank, min_bits, max_bits, unit_bits, short_unit_first, carrier_bits,
           extension, promotion, max_elements, min_alignment, element_kinds, cursor_alignment, cursor_alignment_value,
           partial_before_stack, require_argument_bank_capacity, required_member_bank, cursor_advance, argument_limit, requires_unused_banks, stack_alignment,
           stack_alignment_value, stack_size, stack_low_bytes, max_stack_alignment, merge_banks, merge_full_chunk_banks,
           padding_bank, member_banks, members, require_natural_alignment, require_result_bank_capacity,
           uniform_members, max_members, required_features, forbidden_features, arguments,
           fixed_arguments, variadic_arguments, variadic_functions, results, failure_override, failure,
           callee_copies)
    RECORD(AbiEntry, no_caller, interrupt, required_features, forbidden_features, entry_stack_residue,
           interrupt_return, return_subtract, save_exception_state, frame_parameter, error_code, id, canonical_name, source, aliases, architecture, address_bits,
           address_bits_from_triple, llvm_calling_convention, gcc_calling_attribute,
           compilation_selectable, function_selectable, elf_abi_tag, bare_elf_traditional_format,
           features, private_carrier_bits, natural_alignment_limit, vector_alignment_limit, banks, rules, call_clobbers,
           pic_call_clobbers, call_preserved_views, reserved_registers, argument_register_failure,
           result_register_failure, stack_layout, argument_stack_base, link_word, back_chain,
           stack_alignment, stack_slot_bytes, promote_stack, variadic_stack_slot_bytes,
           return_address_bytes, stack_order, variadic_supported,
           writable_stack_arguments, variadic_count_cursor, variadic_count_register, variadic_count_bits,
           variadic_shadows, variadic_states, variadic_save_banks, variadic_save_alignment,
           variadic_home_bank, variadic_home_base, variadic_home_stride, variadic_va_list_bytes,
           variadic_va_list_alignment, named_types)
    RECORD(AddressSpaceEntry, number, pointer_bits, null_low, null_high, generic, readable, writable,
           executable, volatile_by_default, abi_transport, native_lowering, canonical_name, base,
           base_object, byte_order, source)
    RECORD(ManglingExpression, kind, literal, integer, boolean, operands, line)
    RECORD(ManglingHelperParameter, name, type)
    RECORD(ManglingHelper, name, result_type, parameters, expression, line)
    RECORD(ManglingEntry, canonical_name, source, entity, label, generic, local, helpers,
           debug_linkage_names)
    RECORD(ProfileEntry::KnownRegister, name, value)
    RECORD(ProfileEntry, canonical_name, source, default_for, reserved_registers, known_registers,
           tls_models, target, abi, mangling, optimization, debug, unwind, constructors, destructors,
           options, minimum_protection_unit, floating_environment)
    RECORD(floating::Environment, traps, flush_denormal_results, behavior)
    RECORD(OptionAssignment, name, value, source)
    RECORD(OptimizationEntry, canonical_name, source, inherits, previous, no_targets, targets, options)
    RECORD(DebugEntry, canonical_name, source, version, eh_frame, lines, frames, variables, types)
    RECORD(UnwindField, name, fact, reg, width, is_signed, scale, absent, pc_relative)
    RECORD(UnwindEntry, canonical_name, source, format, section, ranges, cfa_registers, frame_registers,
           registers, all_saves, stride, fields)
    RECORD(DataBaseEntry, canonical_name, source, base, base_source, sections, max_size, writable,
           readonly, literal, external)
    RECORD(InitTableEntry, canonical_name, source, section, priority_section, invert_priority, abi)
    RECORD(CpuEntry, canonical_name, source, architecture, inherits, previous, first_source,
           first_inherits, features, feature_spelling, address_bits, schedule, issue_width, in_order, per_site_indirect_prediction,
           indirect_miss_cost, switch_dispatch_cost, switch_dispatch_growth, function_alignment, hazard_stages, operand_names, instructions, caches, memories)
    RECORD(CpuCache, name, source_line, level, kind, size, line, ways, fully_associative, replacement)
    RECORD(CpuMemory, name, source_line, size, address, code, data)
    RECORD(CpuInstructionEntry, name, line, instruction, latency, issue, available, minimum_latency,
           minimum_issue)
    RECORD(InstructionOperandEntry, role, keeps, allow_register, allow_immediate, register_bits, immediate_bits,
           immediate_signed, allow_label, patchable, register_class, assembly_indirect, allow_memory,
           memory_bits, allow_atomic_memory, register_storage, patch_types, immediate_range,
           immediate_minimum, immediate_maximum, patch_address, patch_supports_symbol_relocation,
           label_scope, value_bits, lane_bits, assembly_immediate_prefix, symbolic_label, operand_type,
           zero_register, memory_offset_minimum, memory_offset_maximum)
    RECORD(InstructionEntry, name, feature, assembly_mnemonic, operands, implicit_reads, implicit_writes,
           stack_delta, control, required_features, ordered_stack_delta, ordered_stack_reset,
           assembly_mask_operand, assembly_zeroing, assembly_broadcast_operand, assembly_broadcast_count,
           assembly_operand_prefix, forbidden_features, privileged, volatile_effect, undefines_memory,
           hazard_writes, hazard_uses, branch_condition, delay_slot, constraints, assembly_literals,
           repeated_registers, register_constraints, operation, distinct)
    RECORD(AssemblyLiteral, position, text)
    RECORD(UnexposedInstruction, name, reason)
    RECORD(InstructionCostEntry, name, latency, issue)
    RECORD(InstructionCostId, value)
    RECORD(InstructionConstraint, terms, constant, comparison, bound)
    RECORD(HazardFact, resource, stage, operand, when_operand, when_values, stage_name)
    RECORD(OperandCondition, operand, values)
    RECORD(ModelInstruction, name, mnemonic, architecture, origin, line, shipped, operands, fixed_bits,
           fields, encoded, x86, compressed, thumb_bytes, encoding_bytes, features, excludes, reads, writes, hazards,
           control, branch_condition, operation, delay_slot, likely, privileged, volatile_effect,
           undefines_memory, hazard_resources, hazard_uses, hazard_writes, latency, issue, keeps,
           distinct, builtin, no_builtin, unexposed, alias, alias_entry, macro, expands, otherwise,
           constraints, property_lines)
    RECORD(ModelOperand, spelling, name, type_name, type, default_value, default_operand, literal_number)
    RECORD(ModelField, shift, width, terms, constant, low, register_number, register_class)
    RECORD(ModelTerm, operand, part, negative)
    RECORD(ModelEffect, kind, operand, name)
    RECORD(ModelConstraint, terms, constant, comparison, bound, text)
    RECORD(ModelExpansion, mnemonic, operands, entry)
    RECORD(ModelExpansion::Operand, kind, operand, register_name, register_number)
    RECORD(OperandType, kind, register_class, minimum, maximum, relocated_bits, offset_minimum,
           offset_maximum, memory_bits, exposable, widths, required_features, forbidden_features,
           immediate_prefix, pc_relative_label, entry_target, id, relocated_slices, implicit_builtin,
           encoding)
    RECORD(RelocatedSlice, shift, width, low)
    RECORD(OperandWidth, bits, feature, lane_bits)
    RECORD(x86_64::ModelInstructionForm, alternatives, operands, encoding, requires_features,
           locked_mnemonic, stack_delta, x87_stack_delta, x87_stack_reset, mask, zeroing, broadcast,
           broadcast_count, rounding)
    RECORD(x86_64::ModelOperandForm, field, kind, memory_role)
    RECORD(x86_64::NamedEncoding, mnemonic, form)
    RECORD(x86_64::encoding::Form, mnemonic, operands, size, space, map, prefix, opcode, digit, layout,
           flags, tuple, exclude_eax_pair, no_rex2, near_opcode, vector_suffix, att_default32, apx,
           apx_nf, fixed_nf, condition, required_feature)
    RECORD(mips::compressed::Operand, reg, field, bits, scale, memory)
    RECORD(mips::compressed::Encoding, mode, operands, size, slot, wide, extended)
#undef RECORD
};

} // namespace cross
