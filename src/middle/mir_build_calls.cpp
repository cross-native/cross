// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "common/continuation_task.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "middle/abi_value.hpp"
#include "middle/data_ir.hpp"
#include "middle/mir_build.hpp"
#include "middle/mir_build_support.hpp"
#include "middle/mir_literals.hpp"
#include "middle/mir_types.hpp"
#include "target/instruction_constraints.hpp"
#include "target/subtarget.hpp"
#include "target/variadic.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

ValueId ManagedLowerer::variadic_state(AbiStateId state, hir::TypeId type,
                       SourceLocation location) {
    const auto value = add_value(ValueKind::VariadicState, type, location);
    current_.values[value.value].variadic_state = state;
    return value;
}

// The frame record of a record_address binding.
SlotId ManagedLowerer::variadic_record(const hir::VariadicBinding& binding,
                       const AbiVariadicState* state) {
    const auto location = binding.location;
    const auto byte = *hir_.builtin(BuiltinType::U8);
    const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
    const auto type = hir_.array_of(byte, binding.record_bytes);
    current_.slots.push_back(
        {slot, location, type,
         "$variadic.record." + (state ? state->canonical_name : binding.name),
         std::nullopt, false, true, false, binding.record_alignment,
         std::nullopt});
    add_scope_slot(slot);
    (void)lifetime(ValueKind::LifetimeStart, slot, location);
    return slot;
}

// The entry value of a binding: its state, or the address of its record
// after storing the entry values of the record's states at their offsets.
ValueId ManagedLowerer::variadic_value(const hir::VariadicBinding& binding,
                       std::optional<SlotId> record, SourceLocation location) {
    if (!record) return variadic_state(binding.state, binding.type, location);
    const auto byte = *hir_.builtin(BuiltinType::U8);
    const LocalBinding cell{*record, current_.slots[record->value].type,
                            std::nullopt, std::nullopt};
    const auto record_address = slot_address(cell, location);
    const auto bytes_type = hir_.pointer_to(byte);
    const auto base = cast(record_address, bytes_type, location);
    for (const auto& field : binding.fields) {
        auto address = base;
        if (field.offset != 0) {
            address = indexed_address(
                base,
                constant(UInt128{field.offset},
                         *hir_.builtin(BuiltinType::Uptr), location),
                byte, location);
        }
        const auto field_address = cast(address, hir_.pointer_to(field.type), location);
        const auto initial = variadic_state(field.state, field.type, location);
        (void)store_pointer(field_address, initial, location);
    }
    return cast(base, binding.type, location);
}

std::optional<ManagedLowerer::VariadicRange> ManagedLowerer::variadic_range(const AbiEntry& abi, const AbiVariadicState& state,
                                            const hir::VariadicBinding& binding, const Expr& read) {
    const auto type = hir_.intern_type(variadic_read_type(read.type));
    if (!scalar_type(hir_, type)) return {};
    const auto value = hir::abi_value_for(hir_, type, target_, abi);
    const auto plan = classify_variadic_read(abi, state, value, subtarget_.abi_features());
    if (!plan || !plan->stack || plan->pieces.size() != 1 || plan->cursor_alignment != 1 ||
        plan->stack_alignment > abi.stack_slot_bytes) return {};
    const auto& piece = plan->pieces.front();
    const auto& cursor = plan->cursors.front();
    const auto& encoding = abi.variadic_states[cursor.field->state.value];
    if (cursor.advance != 1 || piece.offset || piece.scale != plan->stack_size) return {};
    const auto& area = abi.variadic_states[piece.area->state.value];

    const auto at = binding.location;
    const auto word = *hir_.builtin(BuiltinType::Uptr);
    const auto field = [&](const AbiVariadicField* member) {
        const auto& f = binding.fields[static_cast<std::size_t>(member - state.fields.data())];
        return variadic_state(f.state, f.type, at);
    };
    const auto raw = cast(field(cursor.field), word, at);
    const auto base = constant(static_cast<std::uint64_t>(encoding.base), word, at);
    auto index = encoding.stride > 0
        ? integer_binary(BinaryOperation::Subtract, word, raw, base, at)
        : integer_binary(BinaryOperation::Subtract, word, base, raw, at);
    const auto stride = static_cast<std::uint64_t>(std::abs(std::int64_t{encoding.stride}));
    if (stride != piece.scale) {
        index = integer_binary(BinaryOperation::UnsignedDivide, word, index,
                               constant(stride, word, at), at);
        index = integer_binary(BinaryOperation::Multiply, word, index,
                               constant(piece.scale, word, at), at);
    }
    const auto origin = variadic_offset(field(piece.area), piece.displacement, at);
    const auto saved = cast(origin, word, at);
    const auto bytes = constant(piece.scale * cursor.capacity, word, at);
    // A moving bank address already includes the initial cursor offset.
    const auto first = area.cursor.empty()
        ? integer_binary(BinaryOperation::Add, word, saved, index, at) : saved;
    const auto remaining = area.cursor.empty()
        ? bytes : integer_binary(BinaryOperation::Subtract, word, bytes, index, at);
    const auto end = integer_binary(BinaryOperation::Add, word, saved, remaining, at);
    const auto stack = variadic_offset(field(plan->stack), static_cast<std::int64_t>(plan->stack_offset), at);
    const auto overflow = cast(stack, word, at);
    const auto fits = integer_binary(BinaryOperation::UnsignedLess, *hir_.builtin(BuiltinType::Bool),
                                     index, bytes, at);
    const auto selected = add_value(ValueKind::Select, word, at);
    current_.values[selected.value].operands = {fits, first, overflow};
    return VariadicRange{cast(selected, binding.type, at), end, overflow};
}

ValueId ManagedLowerer::variadic_offset(ValueId address, std::int64_t displacement, SourceLocation location) {
    const auto byte = *hir_.builtin(BuiltinType::U8);
    const auto base = cast(address, hir_.pointer_to(byte), location);
    if (!displacement) return base;
    const auto offset = constant(static_cast<std::uint64_t>(displacement),
                                 *hir_.builtin(BuiltinType::Iptr), location);
    return indexed_address(base, offset, byte, location);
}

ValueId ManagedLowerer::variadic_field(const AbiEntry& abi, ValueId base, const AbiVariadicField& field,
                       SourceLocation location) {
    const auto& state = abi.variadic_states[field.state.value];
    const auto type = state.type.ends_with('*')
        ? hir_.pointer_to(*hir_.builtin(BuiltinType::Void))
        : *hir_.builtin(*builtin_kind(state.type));
    const auto address = variadic_offset(base, field.offset, location);
    return cast(address, hir_.pointer_to(type), location);
}

// Copy scattered register pieces into an object in source address order.
void ManagedLowerer::variadic_piece(ValueId to, unsigned offset, ValueId from, unsigned bytes,
                    SourceLocation location) {
    for (unsigned i = 0; i < bytes;) {
        const auto width = std::bit_floor(std::min(8U, bytes - i));
        const auto type = *hir_.builtin(width == 8 ? BuiltinType::U64 :
            width == 4 ? BuiltinType::U32 : width == 2 ? BuiltinType::U16 : BuiltinType::U8);
        // This is a byte copy, even when a word came from a floating
        // member. Its integer transport type implies no alias restriction.
        const auto pointer = hir_.pointer_to(hir_.add_qualifiers(type, false, false, true));
        const auto source = cast(variadic_offset(from, i, location), pointer, location);
        const auto dest = cast(variadic_offset(to, offset + i, location), pointer, location);
        const auto value = load_pointer(source, location, 1);
        (void)store_pointer(dest, *value, location, 1);
        i += width;
    }
}

ValueId ManagedLowerer::variadic_align(ValueId value, std::size_t alignment, SourceLocation location) {
    if (alignment <= 1) return value;
    const auto type = current_.values[value.value].type;
    const auto mask = alignment - 1;
    const auto padded = integer_binary(BinaryOperation::Add, type, value,
                                        constant(mask, type, location), location);
    return integer_binary(BinaryOperation::BitAnd, type, padded,
                          constant(~mask, type, location), location);
}

// Select a saved image or the next stack image. Keep the load itself
// after the join, including the extra indirection of a reference rule.
ValueId ManagedLowerer::variadic_record_read(const AbiEntry& abi, ValueId list, const VariadicArgument& plan,
                             hir::TypeId type, SourceLocation location) {
    const auto byte = *hir_.builtin(BuiltinType::U8);
    const auto bytes = hir_.pointer_to(byte);
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto word = *hir_.builtin(BuiltinType::U32);
    const auto boolean = *hir_.builtin(BuiltinType::Bool);
    const auto stack = [&](std::size_t alignment, std::size_t size, std::size_t offset) {
        const auto field = variadic_field(abi, list, *plan.stack, location);
        const auto pointer = *load_pointer(field, location);
        auto base = pointer;
        if (alignment > abi.stack_slot_bytes) {
            const auto raw = cast(pointer, uptr, location);
            base = cast(variadic_align(raw, alignment, location), bytes, location);
        }
        const auto next = variadic_offset(base, static_cast<std::int64_t>(size), location);
        (void)store_pointer(field, next, location);
        return variadic_offset(base, static_cast<std::int64_t>(offset), location);
    };
    if (plan.pieces.empty()) return stack(plan.stack_alignment, plan.stack_size, plan.stack_offset);

    // A partial placement consumes successive positions even when a
    // register bank runs out in the middle of the argument.
    const bool split = plan.failure == AbiRegisterFailure::Partial && plan.pieces.size() > 1;
    const auto& first = plan.pieces.front();
    const bool gather = split || first.offset || std::ranges::any_of(plan.pieces,
        [&](const VariadicPiece& piece) {
            return piece.cursor != first.cursor || piece.area != first.area ||
                   piece.displacement != first.displacement + piece.offset;
        });
    std::optional<ValueId> memory;
    if (gather) {
        const auto temp = compound_storage(type, location, false);
        memory = variadic_offset(slot_address(temp, location), 0, location);
    }
    std::vector<std::size_t> consumed(plan.cursors.size());
    for (const auto& part : plan.pieces) {
        struct Position {
            ValueId address, distance, index, next;
            std::size_t advance{};
        };
        std::vector<Position> positions(plan.cursors.size());
        std::optional<ValueId> fits;
        for (std::size_t i = 0; i < plan.cursors.size(); ++i) {
            if (split && part.cursor != i) continue;
            const auto& cursor = plan.cursors[i];
            const auto& state = abi.variadic_states[cursor.field->state.value];
            const auto field = variadic_field(abi, list, *cursor.field, location);
            const auto raw = *load_pointer(field, location);
            const auto encoded = cast(raw, word, location);
            const auto stride = static_cast<std::uint64_t>(std::abs(std::int64_t{state.stride}));
            const auto base = constant(static_cast<std::uint32_t>(state.base), word, location);
            const auto distance = state.stride > 0
                ? integer_binary(BinaryOperation::Subtract, word, encoded, base, location)
                : integer_binary(BinaryOperation::Subtract, word, base, encoded, location);
            const auto alignment = consumed[i] ? 1 : plan.cursor_alignment;
            auto index = distance;
            if (alignment > 1) {
                index = integer_binary(BinaryOperation::UnsignedDivide, word, index,
                                       constant(stride, word, location), location);
                index = variadic_align(index, alignment, location);
                index = integer_binary(BinaryOperation::Multiply, word, index,
                                       constant(stride, word, location), location);
            }
            const auto advance = split && consumed[i] + 1 < cursor.advance ? 1 : cursor.advance - consumed[i];
            const auto last = constant((cursor.capacity - advance) * stride, word, location);
            const auto ok = advance > cursor.capacity ? constant(0, boolean, location)
                : integer_binary(BinaryOperation::UnsignedLessEqual, boolean, index, last, location);
            fits = fits ? integer_binary(BinaryOperation::BitAnd, boolean, *fits, ok, location) : ok;
            const auto moved = integer_binary(BinaryOperation::Add, word, index,
                                               constant(advance * stride, word, location), location);
            const auto next = integer_binary(state.stride > 0 ? BinaryOperation::Add : BinaryOperation::Subtract,
                                             word, base, moved, location);
            positions[i] = {field, distance, index, next, advance};
        }

        const auto saved = new_block(location);
        const auto overflow = new_block(location);
        const auto join = new_block(location);
        terminate(TerminatorKind::ConditionalBranch, location, fits, {saved, overflow});
        enter(saved);
        for (std::size_t i = 0; i < positions.size(); ++i)
            if (!split || part.cursor == i)
                (void)store_pointer(positions[i].address, positions[i].next, location);
        auto address = memory.value_or(ValueId{});
        std::vector<std::pair<ValueId, ValueId>> updates;
        for (const auto& piece : plan.pieces) {
            if (split && &part != &piece) continue;
            const auto& state = abi.variadic_states[plan.cursors[piece.cursor].field->state.value];
            const auto stride = static_cast<std::uint64_t>(std::abs(std::int64_t{state.stride}));
            const auto& position = positions[piece.cursor];
            const bool moving = !abi.variadic_states[piece.area->state.value].cursor.empty();
            auto offset = position.index;
            if (moving)
                offset = integer_binary(BinaryOperation::Subtract, word, offset, position.distance, location);
            if (stride != piece.scale) {
                if (stride > 1)
                    offset = integer_binary(BinaryOperation::UnsignedDivide, word, offset,
                                            constant(stride, word, location), location);
                offset = integer_binary(BinaryOperation::Multiply, word, offset,
                                        constant(piece.scale, word, location), location);
            }
            const auto field = variadic_field(abi, list, *piece.area, location);
            const auto origin = *load_pointer(field, location);
            if (moving) {
                const auto current = indexed_address(variadic_offset(origin, 0, location), offset, byte, location);
                const auto next = variadic_offset(current, static_cast<std::int64_t>(position.advance * piece.scale),
                                                  location);
                updates.emplace_back(field, next);
            }
            const auto disp = piece.displacement -
                static_cast<std::int64_t>(consumed[piece.cursor] * piece.scale);
            const auto base = variadic_offset(origin, disp, location);
            auto source = indexed_address(base, offset, byte, location);
            if (piece.f32_register && target_.saves_f32_as_f64) {
                // Only the saved register is widened. A following member
                // of the same record may already be on the stack.
                const auto single = *hir_.builtin(BuiltinType::F32);
                const auto pointer = hir_.pointer_to(*hir_.builtin(BuiltinType::F64));
                const auto value = *load_pointer(cast(source, pointer, location), location);
                const auto temp = compound_storage(single, location, false);
                (void)store_slot(temp, cast(value, single, location), location);
                source = variadic_offset(slot_address(temp, location), 0, location);
            }
            if (!gather || split) {
                address = source;
                break;
            }
            variadic_piece(*memory, piece.offset, source, piece.bytes, location);
        }
        for (const auto& [field, next] : updates) (void)store_pointer(field, next, location);
        const auto saved_end = *current_block_;
        terminate(TerminatorKind::Branch, location, std::nullopt, {join});
        enter(overflow);
        if (plan.failure == AbiRegisterFailure::Exhaust || split) {
            for (std::size_t i = 0; i < positions.size(); ++i) {
                if (split && part.cursor != i) continue;
                const auto& cursor = plan.cursors[i];
                const auto& state = abi.variadic_states[cursor.field->state.value];
                const auto end = state.base + static_cast<std::int64_t>(cursor.capacity) * state.stride;
                const auto full = constant(static_cast<std::uint32_t>(end), word, location);
                (void)store_pointer(positions[i].address, full, location);
            }
        }
        const auto width = std::max<std::size_t>(abi.stack_slot_bytes, part.bytes);
        const auto spilled = split
            ? stack(&part == &first ? std::max(width, plan.partial_alignment) : width, width, 0)
            : stack(plan.stack_alignment, plan.stack_size, plan.stack_offset);
        const auto overflow_end = *current_block_;
        terminate(TerminatorKind::Branch, location, std::nullopt, {join});
        enter(join);
        const auto selected = add_value(ValueKind::Phi, bytes, location);
        current_.values[selected.value].incoming = {{saved_end, address}, {overflow_end, spilled}};
        if (!split) return selected;
        variadic_piece(*memory, part.offset, selected, part.bytes, location);
        ++consumed[part.cursor];
    }
    return *memory;
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_variadic_async(const Expr& expression) {
    const auto location = expression.location;
    const auto& function = hir_.function(current_.source);
    const auto* abi = expression.text.empty() ? find_abi(target_, function.abi)
        : find_abi(target_, expression.text, options_.target);
    if (!abi || !abi->variadic_supported || abi->address_bits != hir_.address_bits) {
        diagnostics_.error(location, "no compatible variadic ABI '" + expression.text + "'");
        co_return std::nullopt;
    }
    const auto& operand = *expression.arguments.front();
    const auto name = local_name(operand);
    const auto* local = name ? find_local(*name) : nullptr;
    const auto binding = local ? current_.slots[local->slot.value].variadic_binding : std::nullopt;
    const AbiVariadicState* state{};
    if (binding && abi->id == function.abi) {
        state = &abi->variadic_states[function.variadic_bindings[*binding].state.value];
    } else if (!binding) {
        const auto enabled = [&](const std::string& feature) {
            return resolved_target_feature(options_, feature);
        };
        for (const auto& candidate : abi->variadic_states)
            if (candidate.canonical_name == "va_list" &&
                std::ranges::all_of(candidate.required_features, enabled) &&
                std::ranges::none_of(candidate.forbidden_features, enabled)) {
                state = &candidate;
                break;
            }
    }
    const auto cursor = infer_type(operand);
    if (!state || !cursor || !pointer_type(hir_, *cursor) ||
        (state->fields.empty() && state->kind != AbiVariadicStateKind::CursorAddress &&
         state->kind != AbiVariadicStateKind::StackAddress)) {
        diagnostics_.error(operand.location, "expected an iterable variadic cursor of ABI '" +
                           abi->canonical_name + "'");
        co_return std::nullopt;
    }
    const auto copy = control_intrinsic(expression) == ControlIntrinsic::VariadicCopy;
    const auto pointer = hir_.pointer_to(*hir_.builtin(BuiltinType::Void));
    std::optional<DesignatorAddress> place;
    std::optional<ValueId> list;
    if (!copy && state->fields.empty() && !local) {
        place = co_await lower_designator_address_async(operand);
        if (!place) {
            diagnostics_.error(operand.location, "a linear variadic cursor requires a modifiable pointer");
            co_return std::nullopt;
        }
        list = load_pointer(place->address, location, place->alignment);
    } else list = co_await lower_expression_async(operand);
    if (!list) co_return std::nullopt;
    if (copy) {
        if (state->fields.empty()) co_return cast(*list, pointer, location);
        const auto array = hir_.array_of(*hir_.builtin(BuiltinType::U8), state->record_bytes);
        const auto storage = compound_storage(array, location, false);
        current_.slots[storage.slot.value].minimum_alignment = state->record_alignment;
        variadic_copies_.push_back(storage.slot);
        const auto dest = slot_address(storage, location);
        for (const auto& field : state->fields) {
            const auto from = variadic_field(*abi, *list, field, location);
            const auto to = variadic_field(*abi, dest, field, location);
            const auto value = load_pointer(from, location);
            (void)store_pointer(to, *value, location);
        }
        co_return cast(dest, pointer, location);
    }

    const auto type = hir_.intern_type(variadic_read_type(expression.type));
    if (!supported_call_type(hir_, type, CallTypeUse::Variadic) || !check_record_transfer(type, location)) {
        diagnostics_.error(location, "unsupported variadic argument type");
        co_return std::nullopt;
    }
    const auto value = hir::abi_value_for(hir_, type, target_, *abi);
    const auto plan = classify_variadic_read(*abi, *state, value, subtarget_.abi_features());
    if (!plan) {
        diagnostics_.error(location, "variadic state '" + state->canonical_name +
            "' cannot traverse this argument type under ABI '" + abi->canonical_name + "'");
        co_return std::nullopt;
    }
    ValueId address;
    if (binding && variadic_ranges_[*binding]) {
        // A homogeneous stream visits the register image first and
        // changes over to the stack exactly at the bank boundary.
        const auto& range = *variadic_ranges_[*binding];
        const auto word = *hir_.builtin(BuiltinType::Uptr);
        const auto current = cast(*list, word, location);
        const auto boundary = integer_binary(BinaryOperation::Equal, *hir_.builtin(BuiltinType::Bool),
                                             current, range.end, location);
        const auto selected = add_value(ValueKind::Select, word, location);
        current_.values[selected.value].operands = {boundary, range.stack, current};
        address = cast(selected, pointer, location);
        const auto next = variadic_offset(address, static_cast<std::int64_t>(plan->stack_size), location);
        (void)store_slot(*local, next, location);
    } else if (plan->stack) {
        address = variadic_record_read(*abi, *list, *plan, type, location);
    } else {
        if (hir_.type(local ? local->type : place->type).is_const) {
            diagnostics_.error(location, "a linear variadic cursor requires a modifiable pointer");
            co_return std::nullopt;
        }
        auto base = *list;
        if (plan->stack_alignment > abi->stack_slot_bytes) {
            const auto raw = cast(base, *hir_.builtin(BuiltinType::Uptr), location);
            base = cast(variadic_align(raw, plan->stack_alignment, location), pointer, location);
        }
        const auto next = variadic_offset(base, static_cast<std::int64_t>(plan->stack_size), location);
        if (local) (void)store_slot(*local, next, location);
        else (void)store_pointer(place->address, next, location, place->alignment);
        address = variadic_offset(base, static_cast<std::int64_t>(plan->stack_offset), location);
    }
    const auto object = hir_.pointer_to(type);
    if (plan->indirect) {
        const auto indirect = cast(address, hir_.pointer_to(object), location);
        address = *load_pointer(indirect, location);
    }
    co_return load_pointer(cast(address, object, location), location);
}

const Expr& ManagedLowerer::without_parentheses(const Expr& expression) {
    const Expr* result = &expression;
    while (result->kind == Expr::Kind::Parenthesized && result->left)
        result = result->left.get();
    return *result;
}

bool ManagedLowerer::memory_designator(const Expr& expression) {
    return (expression.kind == Expr::Kind::Unary &&
            expression.text == "*") ||
           (expression.kind == Expr::Kind::Binary &&
            (expression.text == "index" || expression.text == "member" ||
             expression.text == "pointer_member"));
}

const hir::Function* ManagedLowerer::named_function(const Expr& argument) const {
    if (argument.kind != Expr::Kind::Name || find_local(name_key(argument)) ||
        parameter_values_.contains(name_key(argument))) return nullptr;
    return resolve_function(argument);
}

const RegisterEntry* ManagedLowerer::instruction_register(const Expr& argument) const {
    const auto& arg = without_parentheses(argument);
    if (arg.kind != Expr::Kind::Name) return nullptr;
    if (arg.text.starts_with("$::reg::")) return find_register(target_, arg.text.substr(8));
    const auto* local = find_local(name_key(arg));
    if (!local || local->dynamic_address) return nullptr;
    const auto& physical = current_.slots[local->slot.value].physical_location;
    return physical ? find_register(target_, *physical) : nullptr;
}

bool ManagedLowerer::machine_operand_matches(const InstructionOperandEntry& field,
                             const Expr& argument, unsigned& materialized) {
    if (field.allow_label) {
        if (argument.kind != Expr::Kind::Name) return false;
        if (const auto* label = resolve_label(argument))
            return instruction_label_accepts(field, label->owner == current_.source);
        return field.label_scope == InstructionLabelScope::AnyVisible && named_function(argument);
    }
    if (naked_ && target_.instruction_model && target_.instruction_model->fixed_operands) {
        if (argument.kind == Expr::Kind::Call && argument.left && argument.left->text == "$::patch")
            return field.patchable;
        if (const auto* view = instruction_register(argument))
            return field.allow_register && view->bits == field.register_bits &&
                (field.register_class.empty() || field.register_class == view->register_class) &&
                (field.register_storage.empty() || field.register_storage == view->storage);
        if (!field.allow_immediate && !field.allow_memory) return false;
    }
    const auto type = infer_type(argument);
    if (type && field.lane_bits) {
        const auto& v = hir_.type(*type);
        if (!vector_type(hir_, *type) || v.scalable || v.lanes * field.lane_bits != field.value_bits ||
            !integer_type(hir_, *v.element) || type_bits(hir_, *v.element) != field.lane_bits) return false;
    }
    const bool name = argument.kind == Expr::Kind::Name;
    if (field.allow_memory && memory_designator(argument)) {
        const auto pointee = designator_type(argument);
        return (!field.memory_bits ||
                (pointee && type_bits(hir_, *pointee) == field.memory_bits)) &&
               (field.role == InstructionOperandRole::Input ||
                (naked_ && target_.instruction_model && target_.instruction_model->fixed_operands) ||
                (pointee && !hir_.type(*pointee).is_const));
    }
    if (field.allow_register && (name || (field.role == InstructionOperandRole::Input &&
                                           !(field.allow_immediate && argument.evaluated_integer)))) {
        if (!type || hir_.type(*type).is_atomic ||
            (field.role != InstructionOperandRole::Input && hir_.type(*type).is_const)) return false;
        if (!name) ++materialized;
        const auto bits = type_bits(hir_, *type);
        if (field.value_bits && bits != field.value_bits) return false;
        const bool floating = floating_type(hir_, *type);
        if (!scalar_type(hir_, *type) && !vector_type(hir_, *type)) return false;
        return std::ranges::any_of(target_.registers, [&](const RegisterEntry& reg) {
            if (reg.bits != field.register_bits ||
                (!field.register_class.empty() && reg.register_class != field.register_class) ||
                (!field.register_storage.empty() && reg.storage != field.register_storage)) return false;
            if (vector_type(hir_, *type)) return reg.instruction_vector_values && reg.bits == bits;
            return std::ranges::any_of(reg.instruction_scalar_modes, [&](auto mode) {
                return mode.bits == bits && mode.floating == floating;
            });
        });
    }
    if (!field.allow_immediate || !argument.evaluated_integer) {
        return false;
    }
    const auto value = convert_integer(
        argument.evaluated_integer->value,
        {builtin_bits(argument.evaluated_integer->type, hir_.address_bits),
         builtin_signed(argument.evaluated_integer->type), false},
        {128, true, false});
    return (!value.high || (value.high == UINT64_MAX &&
                            value.low >= (std::uint64_t{1} << 63))) &&
           instruction_immediate_fits(value.low, field) &&
           instruction_immediate_in_range(value.low, value.high != 0, field);
}

// The constant values of a call's arguments, for constraints.
std::vector<std::optional<std::int64_t>> ManagedLowerer::machine_immediates(const Expr& call) {
    std::vector<std::optional<std::int64_t>> result;
    for (const auto& item : call.arguments) {
        const auto& argument = without_parentheses(*item);
        auto& slot = result.emplace_back();
        if (!argument.evaluated_integer) continue;
        const auto value = convert_integer(
            argument.evaluated_integer->value,
            {builtin_bits(argument.evaluated_integer->type, hir_.address_bits),
             builtin_signed(argument.evaluated_integer->type), false},
            {128, true, false});
        if (!value.high ||
            (value.high == UINT64_MAX && value.low >= (std::uint64_t{1} << 63))) {
            slot = static_cast<std::int64_t>(value.low);
        }
    }
    return result;
}

// The available registry form a machine-instruction call names, or a
// diagnostic explaining why none or several apply.
const InstructionEntry* ManagedLowerer::select_machine_form(const Expr& call) {
    const auto& name = call.left->text;
    const InstructionEntry* selected = nullptr;
    bool arity = false;
    bool ambiguous = false;
    std::optional<InstructionFeatureConflict> conflict;
    const auto immediates = machine_immediates(call);
    unsigned best{};
    const auto forms = find_instruction_forms(target_, name);
    std::optional<std::string_view> required_class;
    for (const auto* form : forms) {
        if (form->operands.size() != call.arguments.size()) continue;
        arity = true;
        bool matches = true;
        unsigned materialized{};
        for (std::size_t index = 0; index < form->operands.size();
             ++index) {
            if (!machine_operand_matches(
                    form->operands[index],
                    without_parentheses(*call.arguments[index]), materialized)) {
                if (forms.size() == 1 && naked_ && target_.instruction_model && target_.instruction_model->fixed_operands) {
                    const auto& field = form->operands[index];
                    const auto* reg = instruction_register(*call.arguments[index]);
                    if (field.allow_register && !field.register_class.empty() && reg &&
                        field.register_class != reg->register_class) required_class = field.register_class;
                }
                matches = false;
                break;
            }
        }
        if (!matches || !instruction_constraints_hold(*form, immediates)) continue;
        if (const auto missing = current_.processor(subtarget_).form_conflict(*form)) {
            if (!conflict) conflict = missing;
            continue;
        }
        // Prefer an encodable immediate or memory operand to a temporary.
        if (selected && materialized > best) continue;
        ambiguous = selected && materialized == best;
        best = materialized;
        selected = form;
    }
    const auto prefix = "target instruction '" + name + "' ";
    std::string message;
    if (ambiguous) {
        message = prefix + "has ambiguous typed forms for these operands";
    } else if (selected) {
        return selected;
    } else if (conflict) {
        message = prefix + instruction_conflict_reason(*conflict,
                                                       current_.processor(subtarget_).cpu());
    } else if (forms.empty()) {
        const auto* unexposed = find_unexposed_instruction(target_, name);
        message = prefix + (unexposed ? unexposed->reason
                                      : "is not registered for the selected target");
    } else if (!arity) {
        const bool single = forms.size() == 1;
        const auto count = single ? forms.front()->operands.size() : call.arguments.size();
        message = prefix + (single ? "requires " : "has no form accepting ") +
                  std::to_string(count) + (count == 1 ? " operand" : " operands");
    } else if (required_class) {
        message = "instruction operand requires target register class '" + std::string(*required_class) + "'";
    } else if (naked_ && call.arguments.size() == 1 &&
               std::ranges::any_of(forms, [](const auto* form) {
                   return form->operands.size() == 1 && form->operands.front().allow_label;
               }) && without_parentheses(*call.arguments.front()).kind == Expr::Kind::Name) {
        message = "unknown same-function raw label '" + without_parentheses(*call.arguments.front()).text + "'";
    } else {
        message = "no typed form of " + prefix + "matches these operands";
    }
    diagnostics_.error(call.location, message);
    failed_ = true;
    return nullptr;
}

std::optional<ValueId> ManagedLowerer::lower_instruction_operation(
    InstructionOperation operation, hir::TypeId result_type,
    const std::vector<ValueId>& operands, SourceLocation location) {
    using enum InstructionOperation;
    if (operation == None || naked_ || operands.size() != 2 ||
        !integer_type(hir_, result_type) ||
        !std::ranges::all_of(operands, [&](ValueId operand) {
            return integer_type(hir_, current_.values[operand.value].type);
        })) return std::nullopt;
    const auto bits = type_bits(hir_, result_type);
    const bool signed_right = operation == ShiftRightSigned;
    const auto type = *hir_.builtin(bits == 64 ? (signed_right ? BuiltinType::I64 : BuiltinType::U64)
                                              : (signed_right ? BuiltinType::I32 : BuiltinType::U32));
    BinaryOperation opcode{};
    switch (operation) {
    case Add: opcode = BinaryOperation::Add; break;
    case Subtract: opcode = BinaryOperation::Subtract; break;
    case And: opcode = BinaryOperation::BitAnd; break;
    case Or: opcode = BinaryOperation::BitOr; break;
    case Xor: opcode = BinaryOperation::BitXor; break;
    case ShiftLeft: opcode = BinaryOperation::ShiftLeft; break;
    case ShiftRight: opcode = BinaryOperation::ShiftRightLogical; break;
    case ShiftRightSigned: opcode = BinaryOperation::ShiftRightArithmetic; break;
    case None: return std::nullopt;
    }
    const auto left = cast(operands[0], type, location);
    auto right = cast(operands[1], type, location);
    if (operation >= ShiftLeft) {
        const auto mask = constant(bits - 1, type, location);
        right = integer_binary(BinaryOperation::BitAnd, type, right, mask, location);
    }
    return cast(integer_binary(opcode, type, left, right, location), result_type, location);
}

bool ManagedLowerer::check_label_transfer(const hir::Label& label, SourceLocation location) {
    if (label.owner == current_.source) return true;
    std::string reason;
    if (hir::compatible_label_transfer(hir_, current_.source, label, &reason)) return true;
    diagnostics_.error(location, naked_ ? reason : "managed goto target must belong to the current function");
    failed_ = true;
    return false;
}

std::optional<ValueId> ManagedLowerer::jump_target(const Expr& target) {
    if (const auto* label = resolve_label(target)) {
        if (!check_label_transfer(*label, target.location)) return std::nullopt;
        return label_address(*label, target.location);
    }
    const auto* function = named_function(target);
    if (!function || function->fixed_address) {
        diagnostics_.error(target.location, "direct jump requires a function or label with a link symbol");
        failed_ = true;
        return std::nullopt;
    }
    return function_address(*function, target.location);
}

bool ManagedLowerer::reads_zero(const Expr& argument) const {
    if (argument.evaluated_integer) return argument.evaluated_integer->value == UInt128{};
    // Naked bindings already name the physical register. Preserve the
    // explicit load for the constrained allocator and its lifetime checks.
    if (naked_ || argument.kind != Expr::Kind::Name) return false;
    const auto* binding = find_local(name_key(argument));
    if (!binding || binding->dynamic_address) return false;
    const auto& slot = current_.slots[binding->slot.value];
    if (!slot.physical_location || slot.is_volatile) return false;
    const auto* reg = find_register(target_, *slot.physical_location);
    return reg && reg->reads_zero;
}

bool ManagedLowerer::undefines_memory(const InstructionEntry& form, const Expr& expression) {
    if (!form.undefines_memory) return false;
    const auto& [operand, values] = *form.undefines_memory;
    if (!operand) return true;
    const auto& argument = expression.arguments[*operand]->evaluated_integer;
    return argument && !argument->value.high &&
        std::ranges::find(values, argument->value.low) != values.end();
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_machine_instruction_async(
    const Expr& expression) {
    const auto& name = expression.left->text;
    const auto fail = [&](std::string message) -> std::optional<ValueId> {
        diagnostics_.error(expression.location,
                           "target instruction '" + name + "' " +
                               std::move(message));
        failed_ = true;
        return std::nullopt;
    };
    if (naked_ && target_.instruction_model && target_.instruction_model->fixed_operands) {
        for (const auto& arg : expression.arguments)
            if (without_parentheses(*arg).kind == Expr::Kind::Name &&
                unbound_naked_parameter(without_parentheses(*arg))) co_return std::nullopt;
    }
    const auto* form = select_machine_form(expression);
    if (!form) co_return std::nullopt;
    // Physical operands are effects on the named storage, including forms
    // with several outputs. Only the immediate fields have SSA values.
    if (naked_ && target_.instruction_model && target_.instruction_model->fixed_operands) {
        using Control = InstructionControlEffect;
        const auto at = expression.location;
        if (form->control == Control::UnconditionalBranch && form->operands.back().allow_label)
            co_return co_await lower_machine_branch_async(expression, *form);
        const auto binding = [&](const Expr& expr) -> std::optional<std::uint32_t> {
            if (const auto* reg = instruction_register(expr))
                return static_cast<std::uint32_t>(reg - target_.registers.data());
            return {};
        };
        std::vector<FixedOperand> fields(form->operands.size());
        std::vector<ValueId> inputs;
        std::optional<BlockId> destination;
        bool is_volatile = false;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            auto& operand = fields[i];
            const auto& arg = without_parentheses(*expression.arguments[i]);
            const auto& field = form->operands[i];
            if (field.allow_label) {
                const auto* label = hir_.label(current_.source, arg);
                if (!label) co_return fail("requires a label in the current function");
                destination = label_blocks_.at(label->id.value);
            } else if (field.allow_memory && memory_designator(arg)) {
                const auto type = designator_type(arg);
                if (!type || !arg.left || !(operand.reg = binding(*arg.left)))
                    co_return fail("requires a hard-bound address register");
                const auto bytes = hir::layout_size(hir_, *type, target_);
                if (!bytes) co_return fail("requires a complete object type");
                if (hir_.type(*type).is_atomic && !field.allow_atomic_memory)
                    co_return fail("ordinary instruction form cannot access an atomic-qualified lvalue");
                if (field.role != InstructionOperandRole::Input && hir_.type(*type).is_const)
                    co_return fail("instruction cannot write a const-qualified lvalue");
                operand.memory = true;
                is_volatile |= hir_.type(*type).is_volatile;
                if (arg.kind == Expr::Kind::Binary && arg.right) {
                    const auto& index = without_parentheses(*arg.right);
                    if (const auto& constant = arg.right->evaluated_integer) {
                        const auto amount = relocation_addend(constant->value,
                            {builtin_bits(constant->type, hir_.address_bits), builtin_signed(constant->type), false});
                        const auto offset = offset_relocation_addend({}, amount, *bytes, true);
                        const auto delta = offset ? relocation_addend_i64(*offset) : std::nullopt;
                        if (!delta) co_return fail("has an unrepresentable address displacement");
                        operand.displacement = *delta;
                    } else {
                        operand.index = binding(index);
                        if (!operand.index) co_return fail("requires a hard-bound index register");
                        operand.scale = static_cast<unsigned>(*bytes);
                    }
                }
            } else if (field.allow_register && (operand.reg = binding(arg))) {
                if (field.role != InstructionOperandRole::Input && !target_.registers[*operand.reg].instruction_writable)
                    co_return fail("cannot modify this register directly");
            } else if (field.allow_immediate && arg.evaluated_integer) {
                // Preserve the mathematical value, including a narrow
                // negative operand, until the instruction encodes it.
                const auto& initial = *arg.evaluated_integer;
                const auto number = convert_integer(initial.value,
                    {builtin_bits(initial.type, hir_.address_bits), builtin_signed(initial.type), false},
                    {64, field.immediate_signed, false});
                inputs.push_back(constant(number.low, *hir_.builtin(BuiltinType::U64), arg.location));
            } else if (field.allow_immediate) {
                const auto value = co_await lower_expression_async(arg);
                if (!value) co_return std::nullopt;
                inputs.push_back(*value);
            } else {
                co_return fail("requires a hard-bound register operand");
            }
        }
        const auto result = add_effectful(ValueKind::MachineInstruction,
            *hir_.builtin(destination ? BuiltinType::Bool : BuiltinType::Void), at);
        auto& operation = current_.values[result.value];
        operation.instruction_form = instruction_form_id(target_, *form);
        operation.rare.edit().fixed_operands = std::move(fields);
        operation.operands = std::move(inputs);
        operation.is_volatile_access = is_volatile;
        if (destination) {
            const auto next = new_block(at);
            terminate(TerminatorKind::ConditionalBranch, at, result, {*destination, next});
            enter(next);
        } else if (form->control != Control::None) {
            terminate(TerminatorKind::Unreachable, at, std::nullopt, {});
        }
        co_return result;
    }
    const bool symbolic_jump = form->control == InstructionControlEffect::UnconditionalBranch &&
        !form->operands.empty() && form->operands.back().symbolic_label;
    if (naked_ && !symbolic_jump &&
        (form->control == InstructionControlEffect::UnconditionalBranch ||
         (form->control == InstructionControlEffect::ConditionalBranch &&
          form->branch_condition != InstructionBranchCondition::None))) {
        co_return co_await lower_machine_branch_async(expression, *form);
    }
    // A naked body leaves through a target return, trap or symbolic jump.
    const bool exit = symbolic_jump || form->control == InstructionControlEffect::RawReturn ||
                      form->control == InstructionControlEffect::Trap;
    if (form->control != InstructionControlEffect::None &&
        (!naked_ || !exit)) {
        co_return fail(naked_ ? "is a raw branch; use goto or structured "
                                "control flow in this naked function"
                              : "transfers control and is only available "
                                "in a naked function");
    }
    if (form->stack_delta != 0 || form->ordered_stack_delta != 0 ||
        form->ordered_stack_reset) {
        co_return fail("changes machine stack state and is only "
                       "available in a naked function");
    }
    std::vector<ValueId> operands;
    const Expr* output = nullptr;
    std::uint64_t zero_inputs{};
    std::uint16_t type_classes = 0;
    unsigned accesses = 0;
    for (std::size_t index = 0; index < form->operands.size(); ++index) {
        const auto& field = form->operands[index];
        const auto& argument =
            without_parentheses(*expression.arguments[index]);
        if (field.symbolic_label) {
            const auto address = jump_target(argument);
            if (!address) co_return std::nullopt;
            operands.push_back(*address);
            continue;
        }
        if (field.allow_memory && memory_designator(argument)) {
            const auto designator =
                co_await lower_designator_address_async(argument);
            if (!designator) co_return std::nullopt;
            operands.push_back(designator->address);
            type_classes = accesses++ ? 0 : lvalue_classes(designator->type, designator->address);
            continue;
        }
        if (field.allow_register) {
            if (field.role == InstructionOperandRole::Input && !field.zero_register.empty() && index < 64 &&
                (naked_ || form->operation == InstructionOperation::None) &&
                form->distinct.empty() && form->register_constraints.empty() && reads_zero(argument)) {
                zero_inputs |= std::uint64_t{1} << index;
                continue;
            }
            if (field.role != InstructionOperandRole::Input) {
                if (output) co_return fail("has more than one output");
                output = &argument;
            }
            if (field.role == InstructionOperandRole::Output) continue;
            const auto value = co_await lower_expression_async(argument);
            if (!value) co_return std::nullopt;
            // The part of its output that a form keeps is not read.
            if (field.keeps && load_kind(current_.values[value->value].kind))
                current_.values[value->value].partial_update_read = true;
            operands.push_back(*value);
            continue;
        }
        const auto type = infer_type(argument);
        if (!argument.evaluated_integer || !type) {
            co_return fail("requires a translation-time constant for "
                           "operand " + std::to_string(index + 1));
        }
        const auto constant =
            add_value(ValueKind::ConstantInteger, *type, argument.location);
        current_.values[constant.value].integer =
            argument.evaluated_integer->value.low;
        current_.values[constant.value].integer_high =
            argument.evaluated_integer->value.high;
        operands.push_back(constant);
    }
    const LocalBinding* local = nullptr;
    const hir::Object* object = nullptr;
    auto result_type = *hir_.builtin(BuiltinType::Void);
    if (output) {
        local = find_local(name_key(*output));
        object = local ? nullptr : resolve_object(*output);
        if ((!local && (!object || !global_scalar(*object))) ||
            (local && local->dynamic_address)) {
            co_return fail("output must name a scalar object");
        }
        result_type = hir_.unqualified(local ? local->type : object->type);
    }
    auto result = lower_instruction_operation(form->operation, result_type,
                                              operands, expression.location);
    if (!result) {
        result = pure_instruction_form(*form)
            ? add_value(ValueKind::MachineInstruction, result_type, expression.location)
            : add_effectful(ValueKind::MachineInstruction, result_type, expression.location);
        current_.values[result->value].instruction_form = instruction_form_id(target_, *form);
        current_.values[result->value].undefines_memory = undefines_memory(*form, expression);
        current_.values[result->value].integer = zero_inputs;
        current_.values[result->value].type_classes = type_classes;
        current_.values[result->value].operands = std::move(operands);
    }
    if (local) {
        (void)store_slot(*local, *result, expression.location, output);
    } else if (object) {
        (void)store_global(*object, *result, expression.location);
    }
    if (exit) {
        terminate(TerminatorKind::Unreachable, expression.location,
                  std::nullopt, {});
    }
    co_return result;
}

// A branch form in a naked body: a branch to its label, after the
// comparison its registry entry describes when it is conditional. The
// target selects and schedules the branch instruction.
ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_machine_branch_async(
    const Expr& expression, const InstructionEntry& form) {
    const auto location = expression.location;
    const auto& target = without_parentheses(*expression.arguments.back());
    const auto* label = hir_.label(current_.source, target);
    if (!label && form.control == InstructionControlEffect::UnconditionalBranch) {
        const auto address = jump_target(target);
        if (!address) co_return std::nullopt;
        const auto result = add_value(ValueKind::VoidValue, *hir_.builtin(BuiltinType::Void), location);
        terminate(TerminatorKind::IndirectBranch, location, address, {});
        co_return result;
    }
    const auto found = label ? label_blocks_.find(label->id.value)
                             : label_blocks_.end();
    if (found == label_blocks_.end()) {
        failed_ = true;
        co_return std::nullopt;
    }
    const auto result = add_value(
        ValueKind::VoidValue, *hir_.builtin(BuiltinType::Void), location);
    if (form.control == InstructionControlEffect::UnconditionalBranch) {
        if (target_.instruction_model && target_.instruction_model->fixed_operands) {
            // An explicit jump must survive even when its target is next.
            const auto address = label_address(*label, target.location);
            terminate(TerminatorKind::IndirectBranch, location, address, {found->second});
            co_return result;
        }
        terminate(TerminatorKind::Branch, location, std::nullopt,
                  {found->second});
        co_return result;
    }
    std::vector<ValueId> operands;
    const bool encoded = encoded_branch_condition(form.branch_condition);
    for (std::size_t index = 0; index + 1 < form.operands.size();
         ++index) {
        const auto value = co_await lower_expression_async(
            without_parentheses(*expression.arguments[index]));
        if (!value) co_return std::nullopt;
        operands.push_back(*value);
    }
    if (encoded) {
        const auto condition = add_effectful(
            ValueKind::MachineInstruction, *hir_.builtin(BuiltinType::Bool), location);
        auto& predicate = current_.values[condition.value];
        predicate.instruction_form = instruction_form_id(target_, form);
        predicate.operands = std::move(operands);
        const auto next = new_block(location);
        terminate(TerminatorKind::ConditionalBranch, location, condition,
                  {found->second, next});
        enter(next);
        co_return result;
    }
    const auto type =
        hir_.unqualified(current_.values[operands.front().value].type);
    if (operands.size() == 1) {
        operands.push_back(constant(0, type, location));
    } else {
        operands[1] = cast(operands[1], type, location);
    }
    auto operation = BinaryOperation::Equal;
    switch (form.branch_condition) {
    case InstructionBranchCondition::FccTrue:
    case InstructionBranchCondition::FccFalse:
    case InstructionBranchCondition::FprBitZero:
    case InstructionBranchCondition::FprBitNonzero:
    case InstructionBranchCondition::GprBitZero:
    case InstructionBranchCondition::GprBitNonzero:
    case InstructionBranchCondition::Overflow:
    case InstructionBranchCondition::NoOverflow:
    case InstructionBranchCondition::None:
    case InstructionBranchCondition::Equal:
        break;
    case InstructionBranchCondition::NotEqual:
        operation = BinaryOperation::NotEqual;
        break;
    case InstructionBranchCondition::LessThanZero:
        operation = BinaryOperation::SignedLess;
        break;
    case InstructionBranchCondition::GreaterEqualZero:
        operation = BinaryOperation::SignedGreaterEqual;
        break;
    case InstructionBranchCondition::LessEqualZero:
        operation = BinaryOperation::SignedLessEqual;
        break;
    case InstructionBranchCondition::GreaterThanZero:
        operation = BinaryOperation::SignedGreater;
        break;
    case InstructionBranchCondition::LessThan:
        operation = BinaryOperation::SignedLess;
        break;
    case InstructionBranchCondition::GreaterEqual:
        operation = BinaryOperation::SignedGreaterEqual;
        break;
    case InstructionBranchCondition::LessThanUnsigned:
        operation = BinaryOperation::UnsignedLess;
        break;
    case InstructionBranchCondition::GreaterEqualUnsigned:
        operation = BinaryOperation::UnsignedGreaterEqual;
        break;
    }
    const auto condition = add_value(
        ValueKind::Binary, *hir_.builtin(BuiltinType::Bool), location);
    current_.values[condition.value].binary = operation;
    current_.values[condition.value].operands = std::move(operands);
    const auto next = new_block(location);
    terminate(TerminatorKind::ConditionalBranch, location, condition,
              {found->second, next});
    enter(next);
    co_return result;
}

// A bit intrinsic computes on the unsigned type of its operand's width.
// A rotation count converts to that type, which keeps it modulo the
// width, and rotations and byte swaps convert back to the operand type.
ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_bit_intrinsic_async(
    const Expr& expression, BitIntrinsic operation) {
    const auto& name = expression.left->text;
    std::vector<hir::TypeId> types;
    for (const auto& argument : expression.arguments) {
        const auto type = infer_type(*argument);
        if (!type || !integer_type(hir_, *type) ||
            hir_.type(*type).builtin == BuiltinType::Bool) {
            diagnostics_.error(argument->location,
                               name + " requires integer operands");
            co_return std::nullopt;
        }
        types.push_back(hir_.unqualified(*type));
    }
    if (types.size() != bit_intrinsic_arity(operation)) {
        diagnostics_.error(expression.location,
                           name + (bit_intrinsic_arity(operation) == 1
                                       ? " requires one argument"
                                       : " requires two arguments"));
        co_return std::nullopt;
    }
    const auto type = types.front();
    const auto bits = type_bits(hir_, type);
    const auto domain = *hir_.builtin(
        hir_.type(type).builtin == BuiltinType::Iptr ||
                hir_.type(type).builtin == BuiltinType::Uptr
            ? BuiltinType::Uptr
        : bits == 8 ? BuiltinType::U8
        : bits == 16 ? BuiltinType::U16
        : bits == 32 ? BuiltinType::U32
        : bits == 64 ? BuiltinType::U64 : BuiltinType::U128);
    std::vector<ValueId> operands;
    for (const auto& argument : expression.arguments) {
        auto source = co_await lower_expression_async(*argument);
        if (!source) co_return std::nullopt;
        operands.push_back(cast(*source, domain, argument->location));
    }
    ValueId result;
    if (operation == BitIntrinsic::Rotl || operation == BitIntrinsic::Rotr) {
        result = add_value(ValueKind::Binary, domain, expression.location);
        current_.values[result.value].binary =
            operation == BitIntrinsic::Rotl ? BinaryOperation::RotateLeft
                                            : BinaryOperation::RotateRight;
    } else {
        result = add_value(ValueKind::Intrinsic,
                           bit_count_intrinsic(operation)
                               ? *hir_.builtin(BuiltinType::U32) : domain,
                           expression.location);
        current_.values[result.value].intrinsic =
            operation == BitIntrinsic::Clz ? IntrinsicOperation::Clz
            : operation == BitIntrinsic::Ctz ? IntrinsicOperation::Ctz
            : operation == BitIntrinsic::Popcount ? IntrinsicOperation::Popcount
                                                  : IntrinsicOperation::Bswap;
    }
    current_.values[result.value].operands = std::move(operands);
    if (bit_count_intrinsic(operation)) co_return result;
    co_return cast(result, type, expression.location);
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_call_async(const Expr& expression) {
    if (!expression.left || expression.left->kind != Expr::Kind::Name) {
        co_return co_await lower_indirect_call_async(expression);
    }
    if (expression.left->text == "$::patch") {
        co_return lower_patch(expression);
    }
    if (atomic_intrinsic(expression.left->text)) {
        co_return co_await lower_atomic_call_async(expression);
    }
    if (expression.left->text == "$::alignof") {
        if (expression.arguments.size() != 1) {
            co_return std::nullopt;
        }
        static constexpr std::pair<std::string_view, BuiltinType> types[]{
            {"bool", BuiltinType::Bool},
            {"i8", BuiltinType::I8}, {"u8", BuiltinType::U8},
            {"i16", BuiltinType::I16}, {"u16", BuiltinType::U16},
            {"i32", BuiltinType::I32}, {"u32", BuiltinType::U32},
            {"i64", BuiltinType::I64}, {"u64", BuiltinType::U64},
            {"i128", BuiltinType::I128}, {"u128", BuiltinType::U128},
            {"iptr", BuiltinType::Iptr}, {"uptr", BuiltinType::Uptr},
            {"f32", BuiltinType::F32}, {"f64", BuiltinType::F64},
            {"f80", BuiltinType::F80}, {"f128", BuiltinType::F128},
            {"fptr", BuiltinType::Fptr},
        };
        std::optional<hir::TypeId> queried;
        if (expression.arguments.front()->kind == Expr::Kind::Name) {
            const auto found = std::find_if(
                std::begin(types), std::end(types),
                [&](const auto& candidate) {
                    return candidate.first ==
                           expression.arguments.front()->text;
                });
            if (found != std::end(types)) {
                queried = hir_.builtin(found->second);
            }
        }
        if (!queried) {
            queried = designator_type(*expression.arguments.front());
        }
        if (!queried) {
            queried = infer_type(*expression.arguments.front());
        }
        if (!queried) co_return std::nullopt;
        const auto alignment = storage_alignment(
            hir_, *queried, target_);
        co_return constant(alignment, *hir_.builtin(BuiltinType::Uptr),
                        expression.location);
    }
    if (expression.left->text == "$::return_address" ||
        expression.left->text == "$::stack_address") {
        if (const auto* reason = control_intrinsic_arity_error(expression)) {
            diagnostics_.error(expression.location, reason);
            co_return std::nullopt;
        }
        const bool returns = expression.left->text == "$::return_address";
        if (returns && find_abi(target_, hir_.function(current_.source).abi)->no_caller) {
            diagnostics_.error(expression.location, "entry function has no return address");
            co_return std::nullopt;
        }
        if (naked_ && returns) {
            diagnostics_.error(expression.location,
                "$::return_address requires managed entry state and is not permitted in a naked function");
            co_return std::nullopt;
        }
        co_return add_effectful(returns ? ValueKind::ReturnAddress : ValueKind::StackAddress,
            *hir_.builtin(BuiltinType::Uptr), expression.location);
    }
    if (expression.left->text == "$::expect") {
        if (expression.arguments.size() != 2) {
            diagnostics_.error(expression.location,
                               "$::expect requires two arguments");
            co_return std::nullopt;
        }
        const auto type = infer_type(*expression.arguments.front());
        const auto expected = patch_initial(
            *expression.arguments[1], hir_.address_bits);
        if (!type || !integer_type(hir_, *type)) {
            diagnostics_.error(
                expression.arguments.front()->location,
                "$::expect requires a boolean, integer, or enumeration value");
            co_return std::nullopt;
        }
        if (!expected) {
            diagnostics_.error(
                expression.arguments[1]->location,
                "$::expect requires an integer constant expectation");
            co_return std::nullopt;
        }
        auto source = co_await lower_expression_async(*expression.arguments.front());
        if (!source) co_return std::nullopt;
        source = cast(*source, *type, expression.location);
        const auto result = add_value(ValueKind::Intrinsic, *type,
                                      expression.location);
        auto& intrinsic = current_.values[result.value];
        intrinsic.intrinsic = IntrinsicOperation::Expect;
        intrinsic.operands.push_back(*source);
        const auto bits = type_bits(hir_, *type);
        const auto converted = mask_to(expected->value, bits);
        intrinsic.integer = converted.low;
        intrinsic.integer_high = converted.high;
        co_return result;
    }
    if (const auto operation = floating_intrinsic(expression);
        operation != FloatingIntrinsic::None) {
        const auto& name = expression.left->text;
        const auto type = infer_type(expression);
        if (expression.arguments.size() != floating_intrinsic_arity(operation) ||
            !type || !floating_type(hir_, *type)) {
            diagnostics_.error(expression.location,
                               name + " requires operands of one floating type");
            co_return std::nullopt;
        }
        std::vector<ValueId> operands;
        for (const auto& argument : expression.arguments) {
            const auto argument_type = infer_type(*argument);
            if (!argument_type || hir_.unqualified(*argument_type) != *type) {
                diagnostics_.error(argument->location,
                                   name + " requires operands of one floating type");
                co_return std::nullopt;
            }
            auto source = co_await lower_expression_async(*argument);
            if (!source) co_return std::nullopt;
            operands.push_back(cast(*source, *type, argument->location));
        }
        const auto result = add_value(ValueKind::Intrinsic, *type,
                                      expression.location);
        auto& intrinsic = current_.values[result.value];
        intrinsic.intrinsic =
            operation == FloatingIntrinsic::Sqrt ? IntrinsicOperation::Sqrt
            : operation == FloatingIntrinsic::Fabs ? IntrinsicOperation::Fabs
            : operation == FloatingIntrinsic::Copysign ? IntrinsicOperation::Copysign
            : operation == FloatingIntrinsic::Fmin ? IntrinsicOperation::Fmin
                                                    : IntrinsicOperation::Fmax;
        intrinsic.operands = std::move(operands);
        co_return result;
    }
    if (const auto operation = memory_intrinsic(expression); operation != MemoryIntrinsic::None) {
        if (expression.arguments.size() != 3) co_return std::nullopt;
        std::vector<ValueId> operands;
        for (const auto& argument : expression.arguments) {
            auto value = co_await lower_expression_async(*argument);
            if (!value) co_return std::nullopt;
            operands.push_back(*value);
        }
        if (operation == MemoryIntrinsic::Set)
            operands[1] = cast(operands[1], *hir_.builtin(BuiltinType::U8), expression.location);
        operands[2] = cast(operands[2], *hir_.builtin(BuiltinType::Uptr), expression.location);
        const auto result = operands[0];
        require_within_object(operands[0], operands[2], expression.location);
        if (operation != MemoryIntrinsic::Set) require_within_object(operands[1], operands[2], expression.location);
        const auto id = add_effectful(ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void), expression.location);
        auto& value = current_.values[id.value];
        value.intrinsic = operation == MemoryIntrinsic::Copy ? IntrinsicOperation::Memcpy
            : operation == MemoryIntrinsic::Move ? IntrinsicOperation::Memmove : IntrinsicOperation::Memset;
        value.operands = std::move(operands);
        co_return result;
    }
    if (const auto operation = bit_intrinsic(expression);
        operation != BitIntrinsic::None) {
        co_return co_await lower_bit_intrinsic_async(expression, operation);
    }
    if (expression.left->text == "$::assume") {
        if (expression.arguments.size() != 1) {
            diagnostics_.error(expression.location,
                               "$::assume requires one argument");
            co_return std::nullopt;
        }
        const auto& condition = *expression.arguments.front();
        const auto type = infer_type(condition);
        if (!type || !scalar_type(hir_, *type)) {
            diagnostics_.error(condition.location,
                               "$::assume requires a scalar condition");
            co_return std::nullopt;
        }
        if (const auto violation = assumption_violation(condition, [&](const Expr& node) {
                auto queried = designator_type(node, nullptr, ObjectAccess::Value);
                if (!queried) queried = infer_type(node);
                if (!queried) return false;
                const auto& source = hir_.type(*queried);
                return source.kind != hir::Type::Kind::Array && source.kind != hir::Type::Kind::Function &&
                    (source.is_volatile || source.is_atomic);
            })) {
            diagnostics_.error(violation->expression->location, violation->message());
            co_return std::nullopt;
        }
        co_return record_assumption(condition, expression.location);
    }
    if (expression.left->text == "$::variadic_next" || expression.left->text == "$::variadic_copy")
        co_return co_await lower_variadic_async(expression);
    if (expression.left->text == "$::variadic_start") {
        if (const auto* reason = control_intrinsic_arity_error(expression)) {
            diagnostics_.error(expression.location, reason);
            co_return std::nullopt;
        }
        const auto& operand = *expression.arguments.front();
        const auto* local = find_local(name_key(operand));
        const auto index = local
            ? current_.slots[local->slot.value].variadic_binding : std::nullopt;
        if (!index) {
            diagnostics_.error(operand.location,
                "$::variadic_start requires a variadic binding of the enclosing definition");
            co_return std::nullopt;
        }
        const auto& binding = hir_.function(current_.source).variadic_bindings[*index];
        (void)store_slot(*local,
                         variadic_value(binding, variadic_records_[*index], expression.location),
                         expression.location);
        co_return add_value(ValueKind::VoidValue, *hir_.builtin(BuiltinType::Void),
                            expression.location);
    }
    if (expression.left->text == "$::unreachable" ||
        expression.left->text == "$::trap") {
        const bool trap = expression.left->text == "$::trap";
        if (!expression.arguments.empty()) {
            diagnostics_.error(
                expression.location,
                trap ? "$::trap takes no arguments"
                     : "$::unreachable takes no arguments");
            co_return std::nullopt;
        }
        const auto result = add_effectful(
            ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void),
            expression.location);
        current_.values[result.value].intrinsic =
            trap ? IntrinsicOperation::Trap
                 : IntrinsicOperation::Unreachable;
        terminate(trap ? TerminatorKind::Trap
                       : TerminatorKind::Unreachable,
                  expression.location, std::nullopt, {});
        co_return result;
    }
    if (expression.left->text == "$::_nop") {
        if (!expression.arguments.empty()) {
            diagnostics_.error(expression.location,
                               "$::_nop takes no arguments");
            co_return std::nullopt;
        }
        if (!target_has_instruction(target_, expression.left->text)) {
            diagnostics_.error(
                expression.location,
                "target instruction '$::_nop' is not available for '" +
                    std::string(target_.architecture) + "'");
            co_return std::nullopt;
        }
        const auto result = add_effectful(
            ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void),
            expression.location);
        current_.values[result.value].intrinsic =
            IntrinsicOperation::MachineNop;
        co_return result;
    }
    // A managed expression can use the ordinary scalar operation when
    // the instruction's physical effects are not part of the interface.
    if ((expression.left->text == "$::_movabs" ||
         expression.left->text == "$::_add" ||
         expression.left->text == "$::_cmp") &&
        expression.arguments.size() == 2 &&
        !naked_ && target_.instruction_model && target_.instruction_model->fixed_operands) {
        const auto name = local_name(*expression.arguments.front());
        const auto* found = name ? find_local(*name) : nullptr;
        if (!found || found->dynamic_address) co_return std::nullopt;
        const auto binding = *found;
        auto right = co_await lower_expression_async(*expression.arguments[1],
                                      binding.type);
        if (!right) co_return std::nullopt;
        if (expression.left->text == "$::_movabs") {
            (void)store_slot(binding, *right, expression.location);
            co_return *right;
        }
        const auto left = load_slot(binding, expression.location);
        const auto comparison =
            expression.left->text == "$::_cmp";
        const auto result = add_value(
            ValueKind::Binary,
            comparison ? *hir_.builtin(BuiltinType::Bool) : binding.type,
            expression.location);
        auto& operation = current_.values[result.value];
        operation.operands = {left, *right};
        operation.binary = comparison ? BinaryOperation::Equal
                                      : BinaryOperation::Add;
        if (!comparison) {
            (void)store_slot(binding, result, expression.location);
        }
        co_return result;
    }
    if (expression.left->text.starts_with("$::_")) {
        co_return co_await lower_machine_instruction_async(expression);
    }
    if (find_local(name_key(*expression.left)) ||
        parameter_values_.contains(name_key(*expression.left)) ||
        resolve_object(*expression.left))
        co_return co_await lower_indirect_call_async(expression);
    const auto* callee = resolve_function(*expression.left);
    if (!callee || !callable(*callee)) co_return std::nullopt;
    if (callee->fixed_address) co_return co_await lower_indirect_call_async(expression);
    co_return co_await lower_resolved_call_async(
        expression, *hir::call_signature(hir_, callee->id, {}), callee);
}

std::optional<ValueId> ManagedLowerer::lower_call(const Expr& expression) {
    return lower_call_async(expression).run();
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_indirect_call_async(const Expr& expression) {
    if (!expression.left) co_return std::nullopt;
    const auto target = co_await lower_expression_async(*expression.left);
    if (!target) co_return std::nullopt;
    const auto& pointer = hir_.type(current_.values[target->value].type);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee ||
        hir_.type(*pointer.pointee).kind != hir::Type::Kind::Function ||
        !hir_.type(*pointer.pointee).function) {
        diagnostics_.error(
            expression.location,
            "indirect call requires a typed function pointer");
        failed_ = true;
        co_return std::nullopt;
    }
    const auto type = *pointer.pointee;
    const auto signature = *hir_.type(type).function;
    const auto* abi = find_abi(target_, signature.abi);
    if (!abi || abi->no_caller || (!abi->function_selectable && abi->id != hir_.default_abi) ||
        abi->address_bits != hir_.address_bits ||
        (signature.variadic && !abi->variadic_supported)) {
        diagnostics_.error(
            expression.location,
            "indirect call has no compatible registered ABI");
        failed_ = true;
        co_return std::nullopt;
    }
    const auto address = access_address(*target, expression.location);
    co_return co_await lower_resolved_call_async(expression, signature, nullptr, address,
                                                type);
}

std::optional<ValueId> ManagedLowerer::lower_indirect_call(const Expr& expression) {
    return lower_indirect_call_async(expression).run();
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_resolved_call_async(
    const Expr& expression, hir::FunctionSignature signature,
    const hir::Function* callee, std::optional<ValueId> target,
    std::optional<hir::TypeId> indirect_signature) {
    if (expression.arguments.size() < signature.parameters.size() ||
        (!signature.variadic &&
         expression.arguments.size() != signature.parameters.size())) {
        diagnostics_.error(
            expression.location,
            "call to '" +
                (callee ? callee->source_name
                        : std::string("function pointer")) +
                "' requires " +
                std::to_string(signature.parameters.size()) +
                (signature.variadic ? " or more arguments" : " arguments"));
        failed_ = true;
        co_return std::nullopt;
    }
    if (!check_record_transfer(signature.result_type, expression.location)) {
        failed_ = true;
        co_return std::nullopt;
    }
    struct PendingCopyOut {
        SlotId cell;
        std::optional<LocalBinding> local;
        std::optional<hir::ObjectId> object;
        std::optional<DesignatorAddress> designator;
        std::optional<VectorLane> lane;
        SourceLocation location;
        bool copy_out = true;
    };
    std::vector<CallArgument> arguments;
    std::vector<PendingCopyOut> copyouts;
    // A `[[musttail]]` call passes the transport pointer of each caller
    // output given as an output argument on to the callee, which then
    // delivers it; the caller delivers its other outputs before the call.
    const bool forward_outputs =
        &expression == musttail_call_ &&
        (target_.supports_manual_tail_outputs || (!hir::manual_interface(signature) &&
         !hir::manual_interface(hir_.function(current_.source))));
    std::unordered_set<std::uint32_t> forwarded_cells;
    std::vector<bool> forwarded(copy_outs_.size());
    for (std::size_t index = 0; index < signature.parameters.size();
         ++index) {
        const auto& parameter = signature.parameters[index];
        const auto& actual = *expression.arguments[index];
        if (!check_record_transfer(parameter.type, actual.location)) {
            failed_ = true;
            co_return std::nullopt;
        }
        const bool naked_register = callee && callee->naked;
        const bool manual_cell = parameter.mode == ParameterMode::In && !naked_register &&
                                 parameter.physical_location &&
                                 *parameter.physical_location != "auto";
        if (parameter.mode == ParameterMode::In && !manual_cell) {
            auto argument = co_await lower_expression_async(actual, parameter.type);
            if (!argument) co_return std::nullopt;
            arguments.push_back(
                {*argument, std::nullopt, parameter.type, false});
            continue;
        }
        if (forward_outputs && parameter.mode != ParameterMode::In) {
            const auto name = local_name(actual);
            const auto* local = name ? find_local(*name) : nullptr;
            if (hir::manual_interface(hir_.function(current_.source))) {
                // A manual output has a value cell. Keep its identity
                // so target selection can match the two output channels.
                const auto param = local ? current_.slots[local->slot.value].source_parameter : std::nullopt;
                if (!param || hir_.function(current_.source).parameters[*param].mode == ParameterMode::In ||
                    !hir::same_callable_type(hir_, local->type, parameter.type) ||
                    !forwarded_cells.insert(local->slot.value).second) {
                    diagnostics_.error(expression.location, "musttail requires each output argument to be a "
                                       "distinct caller output parameter of the same type");
                    failed_ = true;
                    co_return std::nullopt;
                }
                arguments.push_back({std::nullopt, local->slot, parameter.type, false});
                continue;
            }
            const auto found = std::find_if(
                copy_outs_.begin(), copy_outs_.end(),
                [&](const std::pair<LocalBinding, ValueId>& output) {
                    return local && output.first.slot == local->slot;
                });
            const auto position =
                static_cast<std::size_t>(found - copy_outs_.begin());
            if (found == copy_outs_.end() ||
                !hir::same_callable_type(hir_, found->first.type,
                                         parameter.type) ||
                forwarded[position]) {
                diagnostics_.error(
                    expression.location,
                    "musttail requires each output argument to be a "
                    "distinct caller output parameter of the same type");
                failed_ = true;
                co_return std::nullopt;
            }
            forwarded[position] = true;
            require_output_channel(found->second, actual.location);
            // The callee reads an `inout` value through the pointer.
            if (parameter.mode == ParameterMode::InOut &&
                !store_pointer(found->second,
                               load_slot(found->first, actual.location),
                               actual.location)) {
                failed_ = true;
                co_return std::nullopt;
            }
            arguments.push_back(
                {found->second, std::nullopt, parameter.type, false});
            continue;
        }
        std::optional<LocalBinding> actual_local;
        const hir::Object* actual_object{};
        std::optional<DesignatorAddress> actual_designator;
        std::optional<VectorLane> actual_lane;
        if (!manual_cell) {
            if (const auto name = local_name(actual)) {
                if (const auto* found = find_local(*name)) {
                    actual_local = *found;
                } else {
                    actual_object = resolve_object(actual);
                }
            } else if (const auto* lane = vector_lane_expression(actual);
                       lane && designator_type(actual)) {
                actual_lane = co_await lower_vector_lane_async(*lane);
                if (!actual_lane) co_return std::nullopt;
            } else if (designator_type(actual)) {
                actual_designator = co_await lower_designator_address_async(actual);
                if (!actual_designator) co_return std::nullopt;
            }
        }
        const SlotId cell{
            static_cast<std::uint32_t>(current_.slots.size())};
        current_.slots.push_back(
            {cell, actual.location, parameter.type,
             "$call." + std::to_string(current_.values.size()) + "." +
                 std::to_string(index),
             std::nullopt, false, false, false, 1, std::nullopt});
        (void)lifetime(ValueKind::LifetimeStart, cell, actual.location);
        const LocalBinding temporary{cell, parameter.type, std::nullopt,
                                     std::nullopt};
        if (parameter.mode == ParameterMode::InOut || manual_cell) {
            if (actual_designator) require_output_channel(actual_designator->address, actual.location);
            if (actual_lane && actual_lane->memory)
                require_output_channel(actual_lane->memory->address, actual.location);
            std::optional<ValueId> initial;
            if (manual_cell) {
                initial = co_await lower_expression_async(actual, parameter.type);
            } else if (actual_local) {
                initial = assignment_cast(
                    load_slot(*actual_local, actual.location),
                    parameter.type, actual.location);
            } else if (actual_object && global_scalar(*actual_object)) {
                initial = assignment_cast(
                    load_global(*actual_object, actual.location),
                    parameter.type, actual.location);
            } else if (actual_lane) {
                initial = load_vector_lane(*actual_lane, actual.location);
                if (initial) initial = assignment_cast(*initial, parameter.type, actual.location);
            } else if (actual_designator) {
                if (actual_designator->bit_field) {
                    const auto loaded = load_bit_field(*actual_designator, actual.location);
                    if (loaded) initial = loaded->value;
                } else {
                    initial = load_pointer(actual_designator->address, actual.location,
                                           actual_designator->alignment);
                }
                if (initial) {
                    initial = assignment_cast(*initial, parameter.type,
                                              actual.location);
                }
            } else {
                initial = co_await lower_expression_async(actual, parameter.type);
            }
            if (!initial) co_return std::nullopt;
            (void)store_slot(temporary, *initial, actual.location);
        } else if (!actual_local && !actual_object && !actual_designator && !actual_lane &&
                   !discard_expression(actual)) {
            // Source validation admits only lvalues and `_` here.
            if (!co_await lower_expression_async(actual)) co_return std::nullopt;
        }
        arguments.push_back({std::nullopt, cell, parameter.type, false});
        PendingCopyOut copyout;
        copyout.cell = cell;
        copyout.location = actual.location;
        copyout.copy_out = !manual_cell;
        const auto modifiable = [&](hir::TypeId type) {
            const auto& object = hir_.type(type);
            return !object.is_const && object.kind != hir::Type::Kind::Array &&
                object.kind != hir::Type::Kind::Function;
        };
        if (actual_local && modifiable(actual_local->type)) {
            copyout.local = actual_local;
        }
        if (actual_object && modifiable(actual_object->type)) {
            copyout.object = actual_object->id;
        }
        if (actual_designator && modifiable(actual_designator->type))
            copyout.designator = actual_designator;
        if (actual_lane && modifiable(actual_lane->element_type)) copyout.lane = actual_lane;
        copyouts.push_back(std::move(copyout));
    }
    for (std::size_t index = signature.parameters.size();
         index < expression.arguments.size(); ++index) {
        const auto& actual = *expression.arguments[index];
        auto type = infer_type(actual);
        // A variadic actual is a value: lvalue conversion drops qualifiers.
        if (type) type = hir_.unqualified(*type);
        if (type && !check_record_transfer(*type, actual.location)) {
            failed_ = true;
            co_return std::nullopt;
        }
        if (!type || !supported_call_type(hir_, *type, CallTypeUse::Variadic)) {
            diagnostics_.error(actual.location,
                               "unsupported variadic argument type");
            failed_ = true;
            co_return std::nullopt;
        }
        auto promoted = *type;
        if (integer_type(hir_, promoted) &&
            type_bits(hir_, promoted) < 32) {
            promoted = *hir_.builtin(BuiltinType::I32);
        } else if (hir_.type(promoted).kind == hir::Type::Kind::Builtin &&
                   hir_.type(promoted).builtin == BuiltinType::F32) {
            promoted = *hir_.builtin(BuiltinType::F64);
        }
        auto value = co_await lower_expression_async(actual, promoted);
        if (!value) co_return std::nullopt;
        value = cast(*value, promoted, actual.location);
        arguments.push_back({*value, std::nullopt, promoted, true});
    }
    if (forward_outputs) {
        for (std::size_t index = 0; index < copy_outs_.size(); ++index) {
            if (forwarded[index]) continue;
            const auto& [cell, pointer] = copy_outs_[index];
            require_output_channel(pointer, expression.location);
            const auto value = load_slot(cell, expression.location);
            current_.values[value.value].copy_out_read = true;
            if (!store_pointer(pointer, value, expression.location)) {
                failed_ = true;
                co_return std::nullopt;
            }
        }
    }
    // Arguments and pre-transfer outputs may read dynamic storage.
    // Release it only after those evaluations have finished.
    if (&expression == musttail_call_) {
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope)
            if (scope->dynamic_stack_mark)
                (void)dynamic_stack_restore(*scope->dynamic_stack_mark, expression.location);
    }
    const auto result = add_effectful(
        ValueKind::Call, hir_.unqualified(signature.result_type), expression.location);
    auto& call = current_.values[result.value];
    if (callee) call.callee = callee->id;
    call.call_signature = indirect_signature;
    if (target) call.operands.push_back(*target);
    call.call_arguments = std::move(arguments);
    for (const auto& argument : call.call_arguments) {
        if (argument.value) call.operands.push_back(*argument.value);
    }
    if (callee && callee->noreturn() && &expression != musttail_call_) {
        terminate_no_return(expression.location);
        co_return result;
    }
    for (const auto& copyout : copyouts) {
        const LocalBinding temporary{
            copyout.cell, current_.slots[copyout.cell.value].type,
            std::nullopt, std::nullopt};
        if (copyout.copy_out) {
            const auto value = load_slot(temporary, copyout.location);
            if (copyout.local) {
                (void)store_slot(*copyout.local, value, copyout.location);
            } else if (copyout.object) {
                (void)store_global(hir_.object(*copyout.object), value,
                                   copyout.location);
            } else if (copyout.lane) {
                if (copyout.lane->memory)
                    require_output_channel(copyout.lane->memory->address, copyout.location);
                if (!store_vector_lane(*copyout.lane, value, copyout.location))
                    co_return std::nullopt;
            } else if (copyout.designator) {
                const auto& destination = *copyout.designator;
                require_output_channel(destination.address, copyout.location);
                const auto stored = destination.bit_field
                    ? store_bit_field(destination, value, copyout.location)
                    : store_pointer(destination.address, value, copyout.location,
                                    destination.alignment);
                if (!stored) co_return std::nullopt;
            }
        }
        (void)lifetime(ValueKind::LifetimeEnd, copyout.cell,
                       copyout.location);
    }
    co_return result;
}

std::optional<ValueId> ManagedLowerer::lower_resolved_call(
    const Expr& expression, hir::FunctionSignature signature,
    const hir::Function* callee, std::optional<ValueId> target,
    std::optional<hir::TypeId> indirect_signature) {
    return lower_resolved_call_async(expression, std::move(signature), callee, target, indirect_signature).run();
}

std::optional<ValueId> ManagedLowerer::lower_patch(const Expr& expression) {
    if (speculative_) throw OrderedChange{};
    if (expression.arguments.empty() || expression.arguments.size() > 2) {
        diagnostics_.error(
            expression.location,
            "$::patch requires an initial value and optional address sink");
        failed_ = true;
        return std::nullopt;
    }
    const auto& initial_expression = *expression.arguments.front();
    const auto initial = patch_initial(initial_expression,
                                       hir_.address_bits);
    std::optional<data::AddressConstant> initial_address;
    BuiltinType initial_type{};
    if (initial) {
        initial_type = initial->type;
    } else {
        const auto& caller = hir_.function(current_.source);
        const std::function<bool(const Expr&)> names_runtime_cell =
            [&](const Expr& node) {
                if (node.kind == Expr::Kind::Name &&
                    node.text.find("::") == std::string::npos &&
                    (find_local(name_key(node)) ||
                     parameter_values_.contains(name_key(node)))) return true;
                if (node.left && names_runtime_cell(*node.left)) return true;
                if (node.right && names_runtime_cell(*node.right)) return true;
                if (node.third && names_runtime_cell(*node.third)) return true;
                return std::any_of(
                    node.arguments.begin(), node.arguments.end(),
                    [&](const auto& argument) {
                        return names_runtime_cell(*argument);
                    });
            };
        if (!names_runtime_cell(initial_expression)) {
            initial_address = data::relocatable_address(
                hir_, {caller.source_name, caller.source_unit},
                initial_expression, current_.processor(subtarget_), true);
        }
        if (initial_address) {
            const auto inferred = infer_type(initial_expression);
            if (!inferred ||
                hir_.type(*inferred).kind != hir::Type::Kind::Builtin ||
                type_bits(hir_, *inferred) != hir_.address_bits) {
                diagnostics_.error(initial_expression.location,
                    "$::patch relocatable initial requires an address-width integer type");
                failed_ = true;
                return std::nullopt;
            }
            initial_type = hir_.type(*inferred).builtin;
            if (initial_address->kind == data::AddressKind::Object &&
                initial_address->object &&
                hir_.object(*initial_address->object).is_thread_local) {
                diagnostics_.error(initial_expression.location,
                    "$::patch initial cannot use an ordinary relocation to thread-local storage");
                failed_ = true;
                return std::nullopt;
            }
            if (initial_address->kind == data::AddressKind::Label && initial_address->label) {
                if (!hir::stabilize_label_address(hir_, *initial_address->label,
                                                  initial_expression.location, diagnostics_)) {
                    failed_ = true;
                    return std::nullopt;
                }
            } else if (initial_address->kind == data::AddressKind::Function &&
                       initial_address->function) {
                hir::stabilize_function_address(hir_, *initial_address->function);
            }
        }
    }
    if (!initial && !initial_address) {
        diagnostics_.error(
            expression.arguments.front()->location,
            "$::patch initial value must be a translation-time integer or relocatable address");
        failed_ = true;
        return std::nullopt;
    }
    const auto source_type = builtin_type(initial_type);
    const auto materializer = find_patch_value_materializer(
        target_, type_name(source_type));
    if (!materializer || !current_.processor(subtarget_).supports_registry_feature(materializer->feature)) {
        diagnostics_.error(
            expression.arguments.front()->location,
            "selected target has no contiguous $::patch materializer for " +
                std::string(type_name(source_type)));
        failed_ = true;
        return std::nullopt;
    }
    if (initial_address && !materializer->supports_symbol_relocation) {
        diagnostics_.error(initial_expression.location,
            "selected target patch materializer cannot encode a symbol relocation");
        failed_ = true;
        return std::nullopt;
    }
    const auto type = hir_.builtin(initial_type);
    if (!type) {
        failed_ = true;
        return std::nullopt;
    }
    std::optional<PatchSink> sink;
    if (expression.arguments.size() == 2) {
        if (materializer->patch_address == PatchAddressRepresentation::Unavailable) {
            diagnostics_.error(
                expression.arguments[1]->location,
                "selected target does not support a $::patch address sink for this materializer");
            failed_ = true;
            return std::nullopt;
        }
        sink = resolve_patch_sink(*expression.arguments[1], materializer->patch_address);
        if (!sink) return std::nullopt;
    }
    const auto origin = token_origin(expression.left->location).identity;
    const auto previous = current_patch_origins_.find(origin);
    const bool copied = origin.source_unit && previous != current_patch_origins_.end();
    std::uint32_t identity{};
    if (copied) {
        const auto& original = current_.values[previous->second.value];
        if (original.type != *type || original.rare->patch_sink != sink ||
            original.rare->patch_initial_address != initial_address ||
            original.integer != (initial ? initial->value.low : 0) ||
            original.integer_high != (initial ? initial->value.high : 0)) {
            diagnostics_.error(expression.location,
                "copies of one $::patch expression disagree on type, initial value, or address sink");
            diagnostics_.note(original.location, "first use of this patch expression is here");
            failed_ = true;
            return std::nullopt;
        }
        if (!materializer->supports_shared_cell) {
            diagnostics_.error(expression.location,
                "selected target cannot share one $::patch cell across copied uses");
            failed_ = true;
            return std::nullopt;
        }
        identity = original.rare->patch_id;
    } else {
        if (sink) {
            const auto key = std::pair{sink->object.value, sink->offset};
            if (patch_sinks_.contains(key) || !current_patch_sinks_.insert(key).second) {
                diagnostics_.error(expression.arguments[1]->location,
                    "$::patch address sink is used by more than one site");
                failed_ = true;
                return std::nullopt;
            }
        }
        identity = next_patch_id_++;
    }
    const auto result = add_value(ValueKind::PatchValue, *type,
                                  expression.location);
    auto& patch = current_.values[result.value];
    if (initial) {
        patch.integer = initial->value.low;
        patch.integer_high = initial->value.high;
    } else {
        patch.rare.edit().patch_initial_address = *initial_address;
    }
    patch.rare.edit().patch_id = identity;
    if (sink) patch.rare.edit().patch_sink = *sink;
    if (origin.source_unit && !copied) current_patch_origins_.emplace(origin, result);
    return result;
}

} // namespace cross::mir
