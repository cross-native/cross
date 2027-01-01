// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/relocation_addend.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lift.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"
#include "frontend/vector_constraints.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross {

EvaluationTask<std::optional<EvalValue>> Evaluator::new_object_async(TypePtr type, SourceLocation location,
                                   bool initialized, bool provides_storage) {
    const auto size = co_await meta_object_size_async(type);
    if (!size || *size > program_.evaluation_limits.bytes ||
        *size > std::numeric_limits<std::size_t>::max() / 3) {
        const auto reason = "translation-time object exceeds target layout or byte budget";
        if (size) fail_resource(location, byte_limit_note, reason);
        else fail(location, reason);
        co_return std::nullopt;
    }
    if (!charge_meta_bytes(*size * 3, location)) co_return std::nullopt;
    EvalValue value{UInt128{}, clone_type(type)};
    value.edit().object = std::make_shared<EvalBuffer>();
    value.extra().object->data.resize(*size, '\0');
    value.extra().object->assigned.resize(*size, initialized ? 0xffU : 0);
    value.extra().object->effective_type.resize(*size, 0);
    if (!provides_storage || initialized) {
        if (!(co_await stamp_meta_object_types_async(*value.extra().object, type, 0, location,
                                                    provides_storage))) co_return std::nullopt;
        if (!(co_await register_meta_record_async(*value.extra().object, 0, type, location))) co_return std::nullopt;
    }
    co_return value;
}

EvaluationTask<EvalValue> Evaluator::vector_lane_pointer_async(const EvalValue& value, std::size_t lane) const {
    auto pointer = object_pointer(value);
    const auto stride = *(co_await meta_object_size_async(value.type->element));
    pointer.type = pointer_type(clone_type(value.type->element));
    pointer.edit().meta_pointer->view_offset = lane * stride;
    pointer.edit().meta_pointer->view_length = stride;
    co_return pointer;
}

TypePtr Evaluator::vector_operation_type(const TypePtr& left, const TypePtr& right,
                               std::string_view operation) const {
    if (operation != "+" && operation != "-" && operation != "*" && operation != "/" &&
        operation != "%" && operation != "&" && operation != "|" && operation != "^" &&
        operation != "<<" && operation != ">>" && operation != "==" && operation != "!=" &&
        operation != "<" && operation != "<=" && operation != ">" && operation != ">=") return {};
    const auto shape = deferred_vector_extent(right) ? right : is_vector(left) ? left : right;
    if (!shape || !is_vector(shape) || shape->scalable ||
        (is_vector(left) && is_vector(right) &&
         !compatible_vector_shape(left, right))) return {};
    const auto a = is_vector(left) ? left->element : left;
    const auto b = is_vector(right) ? right->element : right;
    if ((!is_integer(a) && !is_floating(a)) ||
        (!is_integer(b) && !is_floating(b))) return {};
    const bool shift = operation == "<<" || operation == ">>";
    if ((is_floating(a) || is_floating(b)) &&
        (shift || operation == "%" || operation == "&" || operation == "|" || operation == "^")) return {};
    if (shift && (!is_integer(a) || !is_integer(b))) return {};
    // Lanes keep their type, and a scalar takes it.
    const auto element = !is_vector(left) ? b : shift || !is_vector(right) ? a
        : is_floating(a) || is_floating(b) ? common_floating_type(a, b)
        : arithmetic_integer_result(common_lane_type(integer_type(a), integer_type(b)), a, b);
    return vector_result_type(element, shape);
}

TypePtr Evaluator::vector_mask_type(const TypePtr& type) const {
    auto bits = type_bits(type->element);
    if (type->element->builtin == BuiltinType::Fptr ||
        type->element->builtin == BuiltinType::Iptr ||
        type->element->builtin == BuiltinType::Uptr) bits = program_.address_bits;
    return vector_result_type(builtin_integer({bits, true}), type);
}

EvaluationTask<std::optional<EvalValue>> Evaluator::vector_binary_values_async(std::string_view operation,
    const EvalValue& left, const EvalValue& right, SourceLocation location) {
    const auto common = vector_operation_type(left.type, right.type, operation);
    if (!common || operation == "&&" || operation == "||") {
        fail(location, "translation-time vector operator requires compatible lane shapes and numeric elements");
        co_return std::nullopt;
    }
    const bool comparison = operation == "==" || operation == "!=" || operation == "<" ||
        operation == "<=" || operation == ">" || operation == ">=";
    auto result = (co_await new_object_async(comparison ? vector_mask_type(common) : common, location));
    if (!result) co_return std::nullopt;
    // A result keeps the low bits that fit its lane. In 32 bits of the
    // same sign no operation on narrower lanes overflows, except a shift
    // of a negative value.
    const auto lane_type = is_integer(common->element) ? integer_type(common->element) : IntegerType{};
    const auto work = lane_type.bits && lane_type.bits < 32
        ? builtin_integer({32, lane_type.is_signed && operation != "<<"}) : common->element;
    const bool shift = operation == "<<" || operation == ">>";
    for (std::size_t lane = 0; lane < common->lanes; ++lane) {
        if (!step(location)) co_return std::nullopt;
        std::optional<EvalValue> a = left, b = right;
        if (is_vector(left.type))
            a = co_await read_meta_pointer_async(co_await vector_lane_pointer_async(left, lane), location);
        if (is_vector(right.type))
            b = co_await read_meta_pointer_async(co_await vector_lane_pointer_async(right, lane), location);
        if (!a || !b) co_return std::nullopt;
        a = (co_await convert_async(*a, common->element, location));
        if (a) a = (co_await convert_async(*a, work, location));
        if (!shift) {
            b = (co_await convert_async(*b, common->element, location));
            if (b) b = (co_await convert_async(*b, work, location));
        } else if (is_integer(b->type) && (integer_negative(b->integer, integer_type(b->type)) ||
                                          b->integer.high || b->integer.low >= lane_type.bits)) {
            fail(location, "translation-time shift count is not below the width of the lane");
            co_return std::nullopt;
        }
        if (!a || !b) co_return std::nullopt;
        auto value = (co_await scalar_binary_values_async(operation, *a, *b, location));
        if (!value) co_return std::nullopt;
        if (comparison) *value = EvalValue{value->truthy()
            ? mask_to(bit_not(UInt128{}), integer_type(result->type->element).bits) : UInt128{},
            result->type->element};
        if (!(co_await store_meta_pointer_async((co_await vector_lane_pointer_async(*result, lane)), value, location))) co_return std::nullopt;
    }
    co_return result;
}

EvaluationTask<std::unique_ptr<Expr>> Evaluator::normalized_object_initializer_async(const Expr& source,
                                                                         const TypePtr& type) {
    // Designators are required constants, independent of current local values.
    std::vector<std::pair<NameKey, TypePtr>> local_types;
    for (auto scope = frame_base_; scope < scopes_.size(); ++scope)
        for (const auto& [name, cell] : scopes_[scope])
            local_types.emplace_back(name, cell.value.type);
    auto normalized = clone_expr(source);
    mark_initializer_bases(*normalized, type, program_,
        [&](const Expr& value) { return expression_type(value, false); });
    const auto normalize = [&](const auto& self, Expr& list) -> EvaluationTask<bool> {
        for (auto& entry : list.initializer_entries) {
            for (auto& designator : entry.designators) {
                for (auto* bound : designator.bounds()) {
                    if (!*bound) continue;
                    auto index = (co_await required_integer_with_types_async(**bound, local_types,
                        builtin_type(BuiltinType::Uptr)));
                    if (!index) {
                        fail(designator.location, "array initializer designator requires a nonnegative integer constant");
                        co_return false;
                    }
                    (*bound)->kind = Expr::Kind::Integer;
                    (*bound)->evaluated_integer = Expr::IntegerConstant{index->integer, BuiltinType::Uptr};
                }
            }
            if (entry.value && entry.value->kind == Expr::Kind::AggregateInitializer &&
                !(co_await self(self, *entry.value))) co_return false;
        }
        co_return true;
    };
    co_return (co_await normalize(normalize, *normalized)) ? std::move(normalized) : nullptr;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::initialize_object_async(const Expr& initializer,
                                           const TypePtr& type,
                                           const PreparedObjectInitializer* prepared,
                                           bool provides_storage) {
    auto value = co_await new_object_async(type, initializer.location, true, provides_storage);
    if (!value) co_return std::nullopt;
    const auto unbraced = unbrace_initializer(initializer, type);
    if (!unbraced.value) {
        fail(unbraced.error ? unbraced.error_location : initializer.location,
             unbraced.error ? unbraced.error : "invalid initializer");
        co_return std::nullopt;
    }
    const auto& source = *unbraced.value;
    if (is_scalar(type)) {
        // A scalar's value, as a lifted compound literal object keeps it.
        auto pointer = object_pointer(*value);
        pointer.type->pointee->is_const = false;
        if (!(co_await store_meta_pointer_async(pointer, (co_await this->expression_async(source)),
                source.location))) co_return std::nullopt;
        co_return value;
    }
    if (source.kind == Expr::Kind::String && type->kind == Type::Kind::Array &&
        type->element->kind == Type::Kind::Builtin && type->element->builtin == BuiltinType::U8) {
        auto text = source.rare->string_value.empty() ? decode_string_literal(source.text)
                                               : std::optional<std::string>(source.rare->string_value);
        if (!text || text->size() >= value->extra().object->data.size()) {
            fail(source.location, "string initializer does not fit in the u8 array");
            co_return std::nullopt;
        }
        std::copy(text->begin(), text->end(), value->extra().object->data.begin());
        co_return value;
    }
    if (!program_.evaluation_initializer_plan) {
        fail(source.location, "target initializer layout is unavailable during translation-time execution");
        co_return std::nullopt;
    }
    std::unique_ptr<Expr> normalized;
    EvaluationInitializerPlan generated_plan;
    const EvaluationInitializerPlan* plan{};
    if (prepared) plan = &prepared->plan;
    else {
        normalized = co_await normalized_object_initializer_async(source, type);
        if (!normalized) co_return std::nullopt;
        generated_plan = co_await program_.evaluation_initializer_plan.async(*normalized, type);
        plan = &generated_plan;
    }
    if (!plan->valid) {
        fail(plan->error_location.file ? plan->error_location : source.location,
             plan->error_message.empty() ? "invalid aggregate initializer" : plan->error_message);
        co_return std::nullopt;
    }
    if (type->kind == Type::Kind::Array && plan->minimum_elements > type->lanes) {
        fail(source.location, "array initializer designator is out of range");
        co_return std::nullopt;
    }
    std::unordered_map<const Expr*, unsigned> uses;
    for (const auto& item : plan->items) ++uses[item.expression];
    std::unordered_map<const Expr*, EvalValue> values;
    for (const auto& item : plan->items) {
        if (!step(item.expression->location)) co_return std::nullopt;
        if (!item.replaced)
            for (const auto& member : item.unions)
                if (!activate_union_member(*value->extra().object, member, item.expression->location))
                    co_return std::nullopt;
        if (item.whole) {
            if (uses[item.expression] == 1 && !is_vector(item.type)) {
                if (!(co_await copy_initializer_value_async(*value, item))) co_return std::nullopt;
                continue;
            }
            auto found = values.find(item.expression);
            if (found == values.end()) {
                auto snapshot = co_await required_object_async(*item.expression, item.type);
                if (!snapshot) co_return std::nullopt;
                found = values.emplace(item.expression, std::move(*snapshot)).first;
            }
            if (!(co_await copy_initializer_value_async(*value, item, object_pointer(found->second))))
                co_return std::nullopt;
            continue;
        }
        auto pointer = object_pointer(*value);
        auto destination = clone_type(item.type);
        destination->is_const = false; // Initialization, not a modifying const access.
        pointer.type = pointer_type(destination);
        pointer.edit().meta_pointer->view_offset = static_cast<std::size_t>(item.layout.offset);
        pointer.edit().meta_pointer->view_length = item.layout.bit_width ? item.layout.unit_bytes
            : (co_await meta_object_size_async(destination)).value_or(0);
        pointer.edit().meta_pointer->access_alignment = item.layout.alignment;
        pointer.edit().meta_pointer->union_member_view = true; // Destination types already stamped.
        if (item.layout.bit_width) pointer.edit().meta_pointer->bit_field = EvalMetaPointer::BitField{
            *item.layout.bit_width, item.layout.bit_offset, item.layout.unit_bytes, {}, 0};
        if (item.type->kind == Type::Kind::Array && item.expression->kind == Expr::Kind::String) {
            if (item.replaced) continue;
            auto nested = (co_await initialize_object_async(*item.expression, item.type));
            if (!nested) co_return std::nullopt;
            const auto& bytes = nested->extra().object->data;
            const auto at = value->extra().object->data.begin() + static_cast<std::ptrdiff_t>(item.layout.offset);
            if (item.regions.empty()) std::copy(bytes.begin(), bytes.end(), at);
            // Only the bytes that no later entry replaces.
            for (const auto& region : item.regions)
                for (std::uint64_t copy = 0; copy < region.count; ++copy) {
                    const auto start = static_cast<std::ptrdiff_t>(region.offset + copy * region.stride);
                    std::copy_n(bytes.begin() + start, region.size, at + start);
                }
        } else {
            auto found = values.find(item.expression);
            if (found == values.end()) {
                auto evaluated = co_await this->expression_async(*item.expression);
                if (!evaluated) co_return std::nullopt;
                found = values.emplace(item.expression, std::move(*evaluated)).first;
            }
            // A later entry stores a replaced item's destination.
            if (item.replaced) continue;
            if (!(co_await store_meta_pointer_async(pointer, found->second,
                    item.expression->location))) co_return std::nullopt;
        }
    }
    co_return value;
}

// Copies the regions of an aggregate value that initializes a part of
// `object`, before the entries that replace its other parts.
EvaluationTask<bool> Evaluator::copy_initializer_value_async(EvalValue& object, const EvaluationInitializerItem& item,
                                                  std::optional<EvalValue> prepared) {
    const auto location = item.expression->location;
    auto source = prepared ? prepared : co_await meta_designator_pointer_async(*item.expression);
    if (source && !source->extra().meta_pointer) source = co_await constant_pointer_async(*source, location);
    if (!source || !source->extra().meta_pointer || !source->type || source->type->kind != Type::Kind::Pointer) {
        fail(location, "aggregate initializer value is not a translation-time object");
        co_return false;
    }
    source->type = pointer_type(item.type);
    if (source->extra().meta_pointer->indirect_unions &&
        !(co_await check_union_read_async(*source, location))) co_return false;
    const auto from = co_await meta_access_index_async(*source, location);
    if (!from) co_return false;
    const auto& pointer = *source->extra().meta_pointer;
    const auto* backing = pointer.mutable_buffer.get();
    const auto& data = backing ? backing->data : *pointer.immutable;
    auto& destination = *object.extra().object;
    const auto order = program_.evaluation_layout.byte_order;
    const auto unit = [&](const std::string& bytes, std::size_t at, std::size_t size) {
        UInt128 bits;
        for (std::size_t byte = 0; byte < size; ++byte) {
            const auto lane = order == EvaluationByteOrder::Little ? byte : size - 1 - byte;
            bits = bit_or(bits, shift_left(UInt128{static_cast<unsigned char>(bytes[at + byte])},
                                          static_cast<unsigned>(lane * 8)));
        }
        return bits;
    };
    for (const auto& region : item.regions)
        for (std::uint64_t copy = 0; copy < region.count; ++copy) {
            if (!step(location)) co_return false;
            const auto part = static_cast<std::size_t>(region.offset + copy * region.stride);
            const auto at = static_cast<std::size_t>(item.layout.offset) + part;
            const auto start = *from + part;
            const auto size = static_cast<std::size_t>(region.size);
            if (region.mask) {
                const auto bits = bit_or(bit_and(unit(destination.data, at, size), bit_not(*region.mask)),
                                         bit_and(unit(data, start, size), *region.mask));
                for (std::size_t byte = 0; byte < size; ++byte) {
                    const auto lane = order == EvaluationByteOrder::Little ? byte : size - 1 - byte;
                    destination.data[at + byte] = static_cast<char>(shift_right(bits,
                        static_cast<unsigned>(lane * 8)).low & 0xffU);
                }
                continue;
            }
            std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(start), size,
                        destination.data.begin() + static_cast<std::ptrdiff_t>(at));
            if (!backing) continue;
            if (!copy_union_members(destination, at, *backing, start, size, location, pointer.union_path, true))
                co_return false;
            std::copy_n(backing->assigned.begin() + static_cast<std::ptrdiff_t>(start), size,
                        destination.assigned.begin() + static_cast<std::ptrdiff_t>(at));
            for (const auto& slot : backing->pointers)
                if (slot.offset >= start && slot.offset + slot.length <= start + size) {
                    auto moved = slot;
                    moved.offset = slot.offset - start + at;
                    destination.pointers.push_back(std::move(moved));
                }
        }
    co_return true;
}

// The offset of the embedded member a conversion's path leads to.
EvaluationTask<std::optional<std::uint64_t>> Evaluator::embedded_offset_async(const EmbeddedConversion& conversion,
                                                                   TypePtr outer) {
    std::uint64_t offset{};
    for (const auto* member : conversion.path.members) {
        if (!program_.evaluation_member_layout) co_return std::nullopt;
        const auto layout = co_await program_.evaluation_member_layout.async(outer, member->member_name());
        if (!layout) co_return std::nullopt;
        offset += layout->offset;
        outer = member->type;
    }
    co_return offset;
}

// A pointer converted to or from an embedded member's type moves by that
// member's offset, as at runtime; a null pointer stays null.
EvaluationTask<std::optional<EvalValue>> Evaluator::embedded_conversion_async(EvalValue value,
    const EmbeddedConversion& conversion, const TypePtr& type, SourceLocation location) {
    if (!value.truthy()) {
        value.type = clone_type(type);
        co_return value;
    }
    const auto outer = conversion.downward ? type->pointee : value.type->pointee;
    if (value.extra().meta_pointer && !conversion.downward) {
        // The same subobject view as taking the embedded member's address.
        for (const auto* member : conversion.path.members) {
            auto next = co_await meta_member_step_async(std::move(value), member, location);
            if (!next) co_return std::nullopt;
            value = std::move(*next);
        }
        value.type = clone_type(type);
        co_return value;
    }
    const auto offset = co_await embedded_offset_async(conversion, outer);
    if (!offset) {
        fail(location, "target layout is unavailable for this translation-time query");
        co_return std::nullopt;
    }
    if (value.extra().meta_pointer) {
        auto& pointer = *value.edit().meta_pointer;
        const auto size = co_await meta_object_size_async(outer);
        const auto start = pointer.view_offset + pointer.position;
        const auto backing = pointer.mutable_buffer ? pointer.mutable_buffer->data.size()
            : pointer.immutable ? pointer.immutable->size() : 0;
        if (!size || start < *offset || *size > backing - (start - *offset)) {
            fail(location, "pointer conversion from an embedded member's type requires a pointer to "
                "that member of an enclosing object");
            co_return std::nullopt;
        }
        pointer.view_offset = start - *offset;
        pointer.view_length = *size;
        pointer.position = 0;
        pointer.access_alignment.reset();
        pointer.union_member_view = false;
        pointer.union_path.clear();
        pointer.indirect_unions = 0;
        pointer.bit_field.reset();
    } else if (value.extra().address && value.extra().address->kind == AddressConstant::Kind::Absolute) {
        const auto before = value.extra().address->absolute;
        const auto after = conversion.downward ? subtract(before, UInt128{*offset}) : add(before, UInt128{*offset});
        if ((conversion.downward && before < UInt128{*offset}) || !fits_unsigned(after, program_.address_bits)) {
            fail(location, "pointer conversion to or from an embedded member's type leaves the address range");
            co_return std::nullopt;
        }
        value.edit().address->absolute = after;
    } else if (value.extra().address) {
        const auto moved = offset_relocation_addend(relocation_addend(value.extra().address->addend),
            {UInt128{*offset}, false}, 1, !conversion.downward);
        const auto addend = moved ? relocation_addend_i64(*moved) : std::nullopt;
        if (!addend) {
            fail(location, "static address addend exceeds the supported relocation range");
            co_return std::nullopt;
        }
        value.edit().address->addend = *addend;
    } else {
        fail(location, "pointer conversion to or from an embedded member's type requires an address");
        co_return std::nullopt;
    }
    value.type = clone_type(type);
    co_return value;
}

// A constant context can also evaluate declaration attributes. Only
// bypass it after a plain conversion observed no such layout work in
// the current set of declarations and private record views.
Evaluator::AddressContext Evaluator::address_context() const {
    return {program_.constant_address_layout_revision, program_.records.size(),
            program_.objects.size(), program_.functions.size(), record_views_->size()};
}

// The resolver supplies the target null bits once per address space.
// Rebinding an absolute address within that space needs no symbol lookup.
// Keep the integer and null-representation probes' source steps. At the
// limit let the probes themselves issue their original diagnostics.
bool Evaluator::convert_plain_pointer(EvalValue& value, const TypePtr& type, bool explicit_cast) {
    if (null_addresses_.empty() || program_.invalid_constant_address_context) return false;
    const auto found = null_addresses_.find(type->address_space);
    if (found == null_addresses_.end()) return false;
    const auto null = found->second;
    const bool integer = value.integer_scalar() && value.integer == UInt128{};
    if (!integer) {
        if (!plain_addresses_ || *plain_addresses_ != address_context()) return false;
        if (!value.extra().address || value.extra().address->kind != AddressConstant::Kind::Absolute ||
            !value.type || value.type->kind != Type::Kind::Pointer ||
            value.type->address_space != type->address_space) return false;
        if (value.extra().address->absolute != null &&
            !same_type(value.type, type) &&
            !(explicit_cast && value.type->pointee && type->pointee &&
              value.type->pointee->kind != Type::Kind::Function && type->pointee->kind != Type::Kind::Function))
            return false;
    }
    // Each synthetic literal is validated and then evaluated.
    const auto cost = integer ? 4U : 2U;
    if (steps_ > step_limit() || step_limit() - steps_ < cost || resource_exhausted_) return false;
    steps_ += cost;
    if (work_) work_->reads.repeatable = false;
    if (integer) value.edit().address = AddressConstant{AddressConstant::Kind::Absolute, null};
    value.edit().null_address = null;
    value.type = type;
    return true;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::convert_async(EvalValue value, const TypePtr& type,
                                 SourceLocation location, bool explicit_cast) {
    if (!type || type->is_volatile || type->is_atomic) {
        fail(location, "volatile or atomic access is not permitted during translation-time evaluation");
        co_return std::nullopt;
    }
    if (is_label_type(value.type) || is_label_type(type)) {
        if (is_label_type(value.type) && is_label_type(type)) {
            value.type = clone_type(type);
            co_return value;
        }
        const auto& other = is_label_type(value.type) ? type : value.type;
        if (!explicit_cast || !other || other->kind != Type::Kind::Builtin ||
            other->builtin != BuiltinType::Uptr) {
            fail(location, "code labels permit only same-type or explicit uptr conversions");
            co_return std::nullopt;
        }
        if (value.extra().label_address) {
            fail(location, "emitted code addresses cannot be inspected during translation-time evaluation");
            co_return std::nullopt;
        }
        if (!flat_code_addresses(location)) {
            co_return std::nullopt;
        }
        value.integer = mask_to(value.integer, program_.address_bits);
        value.type = clone_type(type);
        co_return value;
    }
    if (type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Bool && value.pointer()) {
        if (!address_truth_known(value, location)) co_return std::nullopt;
        co_return EvalValue{UInt128{value.truthy()}, clone_type(type)};
    }
    if (value.extra().syntax_match || type->kind == Type::Kind::SyntaxMatch) {
        if (!procedural_ || !value.extra().syntax_match || type->kind != Type::Kind::SyntaxMatch) {
            fail(location, "syntax matches cannot convert to runtime or other meta values");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().syntax_node || type->kind == Type::Kind::Syntax) {
        if (!procedural_ || !value.extra().syntax_node || type->kind != Type::Kind::Syntax) {
            fail(location, "syntax nodes cannot convert to runtime or other meta values");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().syntax_span || type->kind == Type::Kind::Span) {
        if (!value.extra().syntax_span || type->kind != Type::Kind::Span) {
            fail(location, "syntax spans cannot convert to runtime or other meta values");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().syntax_context || type->kind == Type::Kind::Context ||
        (value.type && value.type->kind == Type::Kind::Context)) {
        if (!procedural_ || !value.extra().syntax_context || type->kind != Type::Kind::Context) {
            fail(location, "syntax contexts cannot convert to runtime or other meta values");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().tokens || type->kind == Type::Kind::Tokens) {
        if ((!procedural_ && !effects_) || !value.extra().tokens || type->kind != Type::Kind::Tokens) {
            fail(location, "token values cannot be converted to or from runtime types");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().reflected || type->kind == Type::Kind::TypeValue) {
        if (!value.extra().reflected || type->kind != Type::Kind::TypeValue) {
            fail(location, "$::meta::type values cannot be converted to or from other values");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().call_site || type->kind == Type::Kind::CallSite) {
        if (!value.extra().call_site || type->kind != Type::Kind::CallSite) {
            fail(location, "$::meta::call values cannot be converted to or from other values");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (value.extra().bytes || value.extra().buffer || type->kind == Type::Kind::Bytes ||
        type->kind == Type::Kind::Buffer) {
        if ((value.extra().bytes && type->kind != Type::Kind::Bytes) ||
            (value.extra().buffer && type->kind != Type::Kind::Buffer) ||
            (!value.extra().bytes && !value.extra().buffer)) {
            fail(location, "meta values cannot be converted to runtime types or other meta types");
            co_return std::nullopt;
        }
        if (value.extra().buffer && value.extra().buffer->frozen) {
            fail(location, "buffer handle was used after freeze");
            co_return std::nullopt;
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (type->kind == Type::Kind::Vector && !type->scalable &&
        (!value.extra().object || is_vector(value.type))) {
        if (is_vector(value.type) &&
            (value.type->scalable || value.type->lanes != type->lanes)) {
            fail(location, "translation-time vector conversion requires matching lane shapes");
            co_return std::nullopt;
        }
        auto result = (co_await new_object_async(type, location));
        if (!result) co_return std::nullopt;
        for (std::size_t lane = 0; lane < type->lanes; ++lane) {
            if (!step(location)) co_return std::nullopt;
            std::optional<EvalValue> scalar = value;
            if (value.extra().object)
                scalar = co_await read_meta_pointer_async(co_await vector_lane_pointer_async(value, lane), location);
            if (!scalar) co_return std::nullopt;
            scalar = (co_await convert_async(*scalar, type->element, location, explicit_cast));
            if (!scalar || !(co_await store_meta_pointer_async((co_await vector_lane_pointer_async(*result, lane)), scalar, location)))
                co_return std::nullopt;
        }
        co_return result;
    }
    if (value.extra().object || type->kind == Type::Kind::Vector ||
        type->kind == Type::Kind::Record) {
        if (!value.extra().object || !value.type ||
            (value.type->kind != Type::Kind::Vector &&
             value.type->kind != Type::Kind::Record) ||
            value.type->kind != type->kind) {
            fail(location, "translation-time aggregate conversion requires a matching value");
            co_return std::nullopt;
        }
        auto from = without_alignment(value.type);
        auto to = without_alignment(type);
        from->is_const = to->is_const = false;
        if (!same_type(from, to) || from->scalable || to->scalable) {
            fail(location, "translation-time aggregate conversion requires the same complete type");
            co_return std::nullopt;
        }
        const auto size = value.extra().object->data.size();
        EvalValue object_pointer{UInt128{}, pointer_type(clone_type(value.type))};
        EvalMetaPointer pointer;
        pointer.mutable_buffer = value.extra().object;
        pointer.view_length = size;
        object_pointer.edit().meta_pointer = std::move(pointer);
        if (!(co_await validate_meta_object_value_async(object_pointer, location)))
            co_return std::nullopt;
        if (size > std::numeric_limits<std::size_t>::max() / 3)
            co_return std::nullopt;
        auto cost = size * 3 + value.extra().object->active_members.size() * 48;
        for (const auto& slot : value.extra().object->pointers)
            cost += 64 + type_name(slot.value->type).size();
        for (const auto& object : value.extra().object->typed_objects) {
            const auto metadata = 24 + type_name(object.type).size();
            if (metadata > std::numeric_limits<std::size_t>::max() - cost)
                co_return std::nullopt;
            cost += metadata;
        }
        if (!charge_meta_bytes(cost, location)) co_return std::nullopt;
        const auto original = value.extra().object;
        value.edit().object = std::make_shared<EvalBuffer>(*original);
        value.type = clone_type(type);
        if (!(co_await stamp_meta_object_types_async(*value.extra().object, value.type, 0, location,
                                                    false, original->effective_type.data())))
            co_return std::nullopt;
        co_return value;
    }
    if (type->kind == Type::Kind::Pointer && value.type && value.type->kind == Type::Kind::Pointer)
        if (const auto embedded = embedded_pointer_conversion(program_, value.type, type, explicit_cast)) {
            if (const auto* reason = embedded->path.ambiguous
                    ? "pointer conversion to an embedded member's type is ambiguous"
                    : embedded_conversion_qualifier_error(*embedded, value.type, type)) {
                fail(location, reason);
                co_return std::nullopt;
            }
            co_return co_await embedded_conversion_async(std::move(value), *embedded, type, location);
        }
    if (value.extra().meta_pointer) {
        if (type->kind != Type::Kind::Pointer) {
            fail(location, "meta data pointers cannot convert to integer or other runtime values");
            co_return std::nullopt;
        }
        const auto void_pointee = [](const TypePtr& pointee) {
            return pointee && pointee->kind == Type::Kind::Builtin &&
                pointee->builtin == BuiltinType::Void;
        };
        if (!type->pointee ||
            (!meta_object_type(type->pointee) &&
             !void_pointee(type->pointee)) ||
            meta_volatile_or_atomic(type->pointee) ||
            !value.type || value.type->kind != Type::Kind::Pointer ||
            !value.type->pointee ||
            (!explicit_cast && meta_leaf_const(value.type->pointee) &&
             !meta_leaf_const(type->pointee)) ||
            type->address_space != value.type->address_space ||
             (!explicit_cast &&
             !compatible_pointee(value.type->pointee, type->pointee))) {
            fail(location, "meta data pointers require a compatible scalar, fixed-array, record, fixed-vector, or void pointer conversion without qualifier loss");
            co_return std::nullopt;
        }
        if (value.extra().meta_pointer->mutable_buffer &&
            value.extra().meta_pointer->mutable_buffer->frozen) {
            fail(location, "buffer data pointer was used after freeze");
            co_return std::nullopt;
        }
        auto& view = *value.edit().meta_pointer;
        view.indirect_unions = view.union_path.size();
        if (!same_type(value.type->pointee, type->pointee)) {
            view.access_alignment.reset();
            if (!same_meta_object_type(value.type->pointee, type->pointee)) {
                view.union_member_view = false;
                view.union_path.clear();
                view.indirect_unions = 0;
            }
            view.bit_field.reset();
        }
        value.type = clone_type(type);
        co_return value;
    }
    if (!pointer_resolver_ && type->kind == Type::Kind::Pointer && is_integer(value.type) && value.integer == UInt128{}) {
        EvalValue result{UInt128{}, clone_type(type)};
        result.edit().address = AddressConstant{};
        co_return result;
    }
    if (type->kind == Type::Kind::Pointer && !value.pointer() && is_integer(value.type)) {
        // A wider integer converts only when its value fits the address.
        const auto from = integer_type(value.type);
        if (from.bits > program_.address_bits &&
            !fits_unsigned(mask_to(value.integer, from.bits), program_.address_bits)) {
            fail(location, "integer value is not representable as a target address");
            co_return std::nullopt;
        }
    }
    // A typed relocatable address keeps its identity in its own type.
    if (type->kind == Type::Kind::Pointer && value.extra().address && !value.extra().function_designator && !explicit_cast &&
        value.extra().address->kind != AddressConstant::Kind::Absolute && value.type &&
        value.type->kind == Type::Kind::Pointer) {
        auto from = clone_type(value.type), to = clone_type(type);
        from->is_const = from->is_volatile = from->is_restrict = false;
        to->is_const = to->is_volatile = to->is_restrict = false;
        if (same_type(from, to)) {
            value.type = clone_type(type);
            co_return value;
        }
    }
    if (type->kind == Type::Kind::Pointer && value.type && value.type->kind == Type::Kind::Pointer &&
        value.type->address_space != type->address_space && value.extra().address &&
        value.extra().address->kind == AddressConstant::Kind::Absolute &&
        (model_address_space(value.type->address_space) || model_address_space(type->address_space))) {
        if (!address_space_convertible(value.type->address_space, type->address_space, explicit_cast)) {
            fail(location, "pointer conversion changes address space");
            co_return std::nullopt;
        }
        const auto bits = rebase_constant_pointer(value.extra().address->absolute,
            program_.address_bits, value.type->address_space, type->address_space);
        if (!bits) {
            fail(location, "pointer distance is not representable as a translation-time constant");
            co_return std::nullopt;
        }
        value.edit().address->absolute = *bits;
        value.type = clone_type(type);
        co_return value;
    }
    if (pointer_resolver_ && type->kind == Type::Kind::Pointer && !value.extra().string) {
        if (convert_plain_pointer(value, type, explicit_cast)) co_return value;
        auto source = value_expression(value, location);
        if (!source) co_return std::nullopt;
        // Check a direct declaration against the destination signature,
        // leaving the registered-ABI adapter to the normal lifting pass.
        // A previously typed pointer must instead retain its ABI identity.
        if (value.extra().function_designator) source->type.reset();
        if (explicit_cast) {
            auto cast = std::make_unique<Expr>();
            cast->kind = Expr::Kind::Cast;
            cast->location = location;
            cast->type = type;
            cast->left = std::move(source);
            source = std::move(cast);
        }
        const auto start = steps_;
        const auto context = address_context();
        auto result = co_await resolve_pointer_async(std::move(source), type);
        if (result && value.extra().address && value.extra().address->kind == AddressConstant::Kind::Absolute &&
            steps_ - start == 2 && context == address_context()) plain_addresses_ = context;
        if (result && result->extra().address && result->extra().address->function) {
            result->edit().entry_interface = value.extra().entry_interface;
            if (value.extra().function_designator && type->pointee && type->pointee->function &&
                !result->extra().address->function->variadic &&
                matches_adapter_signature(*result->extra().address->function, *type->pointee->function))
                result->edit().entry_interface = type->pointee;
        }
        co_return result;
    }
    if (value.extra().address) {
        // Normalization has already established these target address bits.
        // This does not reveal the bits of emitted symbols or meta storage.
        std::optional<std::uint64_t> bytes;
        if (size_of_ && value.type) bytes = co_await size_of_->async(value.type);
        if (explicit_cast && pointer_resolver_ && value.extra().address->kind == AddressConstant::Kind::Absolute &&
            value.type && value.type->kind == Type::Kind::Pointer && value.type->pointee &&
            value.type->pointee->kind != Type::Kind::Function && is_integer(type) && bytes &&
            (*bytes * 8 == integer_type(type).bits ||
             (model_address_space(value.type->address_space) &&
              integer_type(type).bits >= program_.address_bits))) {
            co_return EvalValue{mask_to(value.extra().address->absolute, integer_type(type).bits), clone_type(type)};
        }
        fail(location, "emitted object addresses cannot be inspected during translation-time evaluation");
        co_return std::nullopt;
    }
    if (value.pointer()) {
        if (type->kind == Type::Kind::Pointer) {
            if (value.type->address_space != type->address_space) {
                fail(location, "implicit pointer conversion changes address space");
                co_return std::nullopt;
            }
            if (!type->pointee || !value.type->pointee || (!explicit_cast &&
                ((value.type->pointee->is_const && !type->pointee->is_const) ||
                 (value.type->pointee->is_volatile && !type->pointee->is_volatile)))) {
                fail(location, "implicit pointer conversion discards qualifiers");
                co_return std::nullopt;
            }
            value.type = clone_type(type);
            co_return value;
        }
        if (type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Bool)
            co_return EvalValue{UInt128{1}, clone_type(type)};
        co_return std::nullopt;
    }
    if (is_floating(type)) {
        const auto format = floating_format(type->builtin,
                                            program_.address_bits);
        floating::ExceptionSet raised{};
        if (value.floating) {
            if (value.floating->format != format) {
                value.floating = floating::convert(*value.floating, format,
                    program_.evaluation_layout.nan_encoding, &raised);
                if (!floating_environment_permits(raised, &*value.floating, location))
                    co_return std::nullopt;
            }
        } else if (is_integer(value.type)) {
            const auto source = integer_type(value.type);
            value.floating = floating::from_integer(value.integer,
                source.bits, source.is_signed, format, &raised);
            if (!floating_environment_permits(raised, &*value.floating, location))
                co_return std::nullopt;
        } else co_return std::nullopt;
        value.type = clone_type(type);
        co_return value;
    }
    if (value.floating) {
        if (!is_integer(type)) co_return std::nullopt;
        const auto target = integer_type(type);
        if (target.is_bool) {
            if (!floating_truth_permitted(value, location)) co_return std::nullopt;
            co_return EvalValue{UInt128{floating::nonzero(*value.floating)},
                             clone_type(type)};
        }
        floating::ExceptionSet raised{};
        const auto integer = floating::to_integer(*value.floating,
                                                  target.bits, target.is_signed, &raised);
        if (!integer) {
            fail(location, "floating-to-integer conversion is out of range during translation-time evaluation");
            co_return std::nullopt;
        }
        if (!floating_environment_permits(raised, nullptr, location)) co_return std::nullopt;
        co_return EvalValue{*integer, clone_type(type)};
    }
    if (!is_integer(value.type) || !is_integer(type)) co_return std::nullopt;
    value.integer = convert_integer(value.integer, integer_type(value.type), integer_type(type));
    value.type = clone_type(type);
    co_return value;
}

std::optional<EvalValue> Evaluator::calculate(IntegerOperation operation, const EvalValue& left,
                                   const EvalValue& right, SourceLocation location) {
    const auto lhs = integer_type(left.type);
    const auto rhs = integer_type(right.type);
    const bool shift = operation == IntegerOperation::ShiftLeft ||
                       operation == IntegerOperation::ShiftRight;
    const auto type = shift ? promote_integer(lhs) : common_integer_type(lhs, rhs);
    const auto a = convert_integer(left.integer, lhs, type);
    const auto b = shift ? right.integer : convert_integer(right.integer, rhs, type);
    const auto result = checked_integer_operation(operation, a, b, type,
        program_.evaluation_layout.wrap_signed);
    if (result.error != IntegerError::None) {
        const auto note = result.error == IntegerError::Overflow && operation == IntegerOperation::ShiftLeft
            ? "an unsigned left operand or -fwrapv defines the result of this shift" : "";
        fail(location, EvaluationError{result.error == IntegerError::ShiftCount
            ? "invalid shift count during translation-time evaluation"
            : result.error == IntegerError::DivisionByZero
            ? "division by zero during translation-time evaluation"
            : "signed overflow during translation-time evaluation", note});
        return std::nullopt;
    }
    const bool comparison = operation >= IntegerOperation::Equal;
    const auto kind = comparison ? BuiltinType::Bool
        : arithmetic_integer_kind(type, left.type, lhs, shift ? TypePtr{} : right.type, rhs);
    return EvalValue{result.value, integer_value_type(kind)};
}

EvaluationTask<std::optional<EvalValue>> Evaluator::calculate_floating_async(std::string_view operation,
                                            EvalValue left, EvalValue right,
                                            SourceLocation location) {
    const auto result_type = common_floating_type(left.type, right.type);
    auto converted_left = (co_await convert_async(std::move(left), result_type, location));
    auto converted_right = (co_await convert_async(std::move(right), result_type, location));
    if (!converted_left || !converted_right) co_return std::nullopt;
    left = std::move(*converted_left);
    right = std::move(*converted_right);
    if (operation == "==" || operation == "!=" || operation == "<" ||
        operation == "<=" || operation == ">" || operation == ">=") {
        const auto comparison = operation == "==" ? floating::Comparison::Equal
            : operation == "!=" ? floating::Comparison::NotEqual
            : operation == "<" ? floating::Comparison::Less
            : operation == "<=" ? floating::Comparison::LessEqual
            : operation == ">" ? floating::Comparison::Greater
                               : floating::Comparison::GreaterEqual;
        floating::ExceptionSet raised{};
        const bool result = floating::compare(comparison,
            *left.floating, *right.floating,
            program_.evaluation_layout.nan_encoding, &raised);
        if (!floating_environment_permits(raised, nullptr, location)) co_return std::nullopt;
        co_return EvalValue{UInt128{result}, builtin_type(BuiltinType::Bool)};
    }
    if (operation != "+" && operation != "-" && operation != "*" &&
        operation != "/") co_return std::nullopt;
    const auto opcode = operation == "+" ? floating::Operation::Add
        : operation == "-" ? floating::Operation::Subtract
        : operation == "*" ? floating::Operation::Multiply
                            : floating::Operation::Divide;
    floating::ExceptionSet raised{};
    auto result = floating::binary(opcode, *left.floating,
        *right.floating, floating_format(result_type->builtin,
                                          program_.address_bits),
        program_.evaluation_layout.nan_encoding, &raised);
    if (!floating_environment_permits(raised, &result, location)) co_return std::nullopt;
    co_return EvalValue{result, result_type};
}

// Applies the profile's floating environment to an operation that raised
// `raised`: an operation that would trap is not evaluated.
bool Evaluator::floating_environment_permits(floating::ExceptionSet raised,
                                  floating::Value* result, SourceLocation location) {
    const auto trapped = floating::trap(
        program_.evaluation_layout.floating_environment, raised, result);
    if (!trapped) return true;
    fail(location, *trapped == floating::Exception::DenormalOperand
        ? std::string("floating-point operation traps on a denormal operand during translation-time evaluation")
        : *trapped == floating::Exception::Unimplemented
        ? std::string("floating-point operation with a NaN operand may trap on the target FPU during translation-time evaluation")
        : "floating-point operation raises the enabled '" +
              std::string(floating::exception_name(*trapped)) +
              "' exception during translation-time evaluation");
    return false;
}

// The truth value of a floating operand is its quiet comparison with
// zero, which raises what that comparison raises.
bool Evaluator::floating_truth_permitted(const EvalValue& value, SourceLocation location) {
    if (!value.floating) return true;
    floating::ExceptionSet raised{};
    (void)floating::compare(floating::Comparison::NotEqual, *value.floating,
        floating::Value{UInt128{}, value.floating->format},
        program_.evaluation_layout.nan_encoding, &raised);
    return floating_environment_permits(raised, nullptr, location);
}

} // namespace cross
