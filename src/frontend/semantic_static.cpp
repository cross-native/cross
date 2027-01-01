// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/integer_semantics.hpp"
#include "common/relocation_addend.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/semantic_warnings.hpp"
#include "frontend/vector_constraints.hpp"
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

bool Evaluator::static_addend_offset(RelocationAddend& base, RelocationAddend offset,
                          std::uint64_t scale, bool addition, SourceLocation location) {
    const auto result = offset_relocation_addend(base, offset, scale, addition);
    if (!result || (program_.evaluation_relocation_addend &&
                    !program_.evaluation_relocation_addend(*result))) {
        fail(location, "static address addend exceeds the supported relocation range");
        return false;
    }
    base = *result;
    return true;
}

EvaluationTask<bool> Evaluator::static_address_offset_async(StaticValue& base, RelocationAddend offset,
                           std::uint64_t scale, bool addition, SourceLocation location) {
    if (base.address_type)
        co_return static_addend_offset(base.addend, offset, scale, addition, location);
    if (!pointer_resolver_ || !base.value || !base.value->extra().address ||
        base.value->extra().address->kind != AddressConstant::Kind::Absolute) co_return false;
    // Absolute addresses have known target bits, not relocation addends.
    // In particular, the relocation-record range is not their address range.
    const auto delta = offset_relocation_addend({}, offset, scale, addition);
    std::optional<std::uint64_t> bytes;
    if (size_of_) bytes = co_await size_of_->async(base.type);
    if (!delta || !bytes || !*bytes || *bytes > 16) {
        fail(location, "static absolute address requires a representable target pointer offset");
        co_return false;
    }
    const auto before = base.value->extra().address->absolute;
    const auto after = delta->negative ? subtract(before, delta->magnitude) : add(before, delta->magnitude);
    if ((delta->negative && before < delta->magnitude) ||
        (!delta->negative && after < before) || !fits_unsigned(after, static_cast<unsigned>(*bytes * 8))) {
        fail(location, "static absolute address arithmetic overflows the selected target width");
        co_return false;
    }
    base.value->edit().address->absolute = after;
    co_return true;
}

EvaluationTask<std::optional<Evaluator::StaticValue>> Evaluator::static_designator_async(
    const Expr& source, bool* known_symbolic) {
    if (!step(source.location)) co_return std::nullopt;
    if (source.kind == Expr::Kind::Parenthesized && source.left)
        co_return co_await static_designator_async(*source.left, known_symbolic);
    if (source.kind == Expr::Kind::Name) {
        const auto object = source_object_declaration(source, program_, current_function_);
        if (object.storage == SourceObjectStorage::ThreadLocal) {
            // The ordinary static relocation contract does not describe a
            // per-thread address. Check this before a contextual addend can
            // defer the proof or an erased helper can bypass Data IR.
            fail(source.location, "a thread-local address is not an ordinary static relocation");
            co_return std::nullopt;
        }
        if (object.storage == SourceObjectStorage::Static ||
            (object.storage == SourceObjectStorage::NotObject && direct_function(source))) {
            if (known_symbolic) *known_symbolic = true;
            const auto type = pointer_type(expression_type(source, false));
            co_return StaticValue{{}, type, type};
        }
    } else if (source.kind == Expr::Kind::String) {
        if (known_symbolic) *known_symbolic = true;
        const auto type = pointer_type(expression_type(source, false));
        co_return StaticValue{{}, type, type};
    } else if (source.kind == Expr::Kind::Unary && source.text == "*" && source.left) {
        auto pointer = co_await static_value_async(*source.left, known_symbolic);
        if (pointer && pointer->type && pointer->type->kind == Type::Kind::Pointer &&
            (!pointer->value || !pointer->value->extra().meta_pointer)) co_return pointer;
        co_return std::nullopt;
    } else if (source.kind == Expr::Kind::Binary && source.left && source.right) {
        if (source.text == "member" || source.text == "index" || source.text == "pointer_member") {
            const auto type = expression_type(*source.left, false);
            std::optional<StaticValue> base;
            if (source.text == "member" || (type &&
                (type->kind == Type::Kind::Array || type->kind == Type::Kind::Vector)))
                base = co_await static_designator_async(*source.left, known_symbolic);
            else base = co_await static_value_async(*source.left, known_symbolic);
            if (!base || !base->type || base->type->kind != Type::Kind::Pointer ||
                (base->value && base->value->extra().meta_pointer)) co_return std::nullopt;
            if (source.text == "member" || source.text == "pointer_member") {
                const auto owner = source.text == "pointer_member" && type
                    ? (type->kind == Type::Kind::Array ? qualified_element_type(type) : type->pointee) : type;
                std::optional<EvaluationMemberLayout> member;
                if (program_.evaluation_member_layout && owner && owner->kind == Type::Kind::Record)
                    if (const auto record = program_.record_definition(owner->nominal_key())) {
                        // A promoted member adds the offset of each embedded member.
                        const auto lookup = find_record_member(program_, *record, member_name(*source.right));
                        auto step_owner = owner;
                        std::uint64_t offset{};
                        for (std::size_t at = 0; lookup.member() && at < lookup.members.size(); ++at) {
                            const auto* step = lookup.members[at];
                            member = co_await program_.evaluation_member_layout.async(step_owner, step->member_name());
                            if (!member) break;
                            offset += member->offset;
                            step_owner = member_storage_type(program_, step->type,
                                record_byte_order(*lookup.owners[at], step_owner));
                        }
                        if (member) member->offset = offset;
                    }
                if (!member || member->bit_width) {
                    fail(source.location, "static address member requires a complete addressable target subobject");
                    co_return std::nullopt;
                }
                if (!(co_await static_address_offset_async(*base, {UInt128{member->offset}, false},
                                           1, true, source.location))) co_return std::nullopt;
            } else {
                const auto index = co_await required_integer_async(*source.right);
                if (!index) co_return std::nullopt;
                const auto element = type &&
                    (type->kind == Type::Kind::Array || type->kind == Type::Kind::Vector) ? type->element
                    : type && type->kind == Type::Kind::Pointer ? type->pointee : TypePtr{};
                std::optional<std::uint64_t> size;
                if (element && size_of_) size = co_await size_of_->async(element);
                if (!size || !*size) {
                    fail(source.location, "static address index requires a complete target object type");
                    co_return std::nullopt;
                }
                if (!(co_await static_address_offset_async(*base,
                    relocation_addend(index->integer, integer_type(index->type)),
                    *size, true, source.location))) co_return std::nullopt;
            }
            const auto selected = pointer_type(expression_type(source, false));
            selected->address_space = base->type->address_space;
            base->type = selected;
            if (base->value) base->value->type = selected;
            co_return base;
        }
    }
    fail(source.location, "static initializer address cannot depend on an automatic local or parameter");
    co_return std::nullopt;
}

EvaluationTask<std::optional<Evaluator::StaticValue>> Evaluator::static_conversion_async(StaticValue value, TypePtr destination,
                                            SourceLocation location, bool explicit_cast) {
    if (!destination) co_return std::nullopt;
    if (explicit_cast && value.value && value.value->extra().string &&
        is_integer(destination) && destination->builtin != BuiltinType::Bool) {
        value.address_type = value.type;
        value.addend = {UInt128{value.value->extra().offset}, false};
        value.value.reset();
    }
    if (!value.address_type) {
        if (!value.value) co_return std::nullopt;
        auto converted = (co_await convert_async(*value.value, destination, location, explicit_cast));
        if (!converted) co_return std::nullopt;
        co_return StaticValue{std::move(converted), destination, {}};
    }
    const bool same_label = is_label_type(value.type) && is_label_type(destination);
    const bool pointer = value.type && value.type->kind == Type::Kind::Pointer &&
        destination->kind == Type::Kind::Pointer;
    std::optional<std::uint64_t> address_size, destination_size;
    if (size_of_) {
        address_size = co_await size_of_->async(value.address_type);
        destination_size = co_await size_of_->async(destination);
    }
    const bool integer = is_integer(destination) && (explicit_cast || is_integer(value.type)) &&
        address_size && destination_size && *address_size == *destination_size;
    const bool integer_pointer = explicit_cast && is_integer(value.type) &&
        destination->kind == Type::Kind::Pointer && address_size && destination_size &&
        *address_size == *destination_size;
    if (!same_label && !pointer && !integer && !integer_pointer) {
        fail(location, "static address initializer requires a compatible pointer, label, or address-width integer type");
        co_return std::nullopt;
    }
    if (pointer && value.type->address_space != destination->address_space) {
        const auto* from = model_address_space(value.type->address_space);
        const auto* to = model_address_space(destination->address_space);
        const auto relocatable = [&](const AddressSpaceEntry* space) {
            return !space || (space->base == 0 && space->base_object.empty() &&
                space->pointer_bits == program_.address_bits &&
                space->byte_order.value_or(program_.evaluation_layout.byte_order) ==
                    program_.evaluation_layout.byte_order);
        };
        if ((from || to) &&
            (!address_space_convertible(value.type->address_space, destination->address_space, explicit_cast) ||
             !relocatable(from) || !relocatable(to))) {
            fail(location, "static initializer cannot compute a distance from a symbolic address");
            co_return std::nullopt;
        }
    }
    if (pointer)
        if (const auto embedded = embedded_pointer_conversion(program_, value.type, destination, explicit_cast)) {
            const auto offset = embedded->path.ambiguous ? std::nullopt
                : co_await embedded_offset_async(*embedded,
                    embedded->downward ? destination->pointee : value.type->pointee);
            if (!offset || !(co_await static_address_offset_async(value, {UInt128{*offset}, false}, 1,
                    !embedded->downward, location))) {
                fail(location, "static address initializer requires an unambiguous embedded member");
                co_return std::nullopt;
            }
        }
    value.type = destination;
    co_return value;
}

EvaluationTask<std::optional<Evaluator::StaticValue>> Evaluator::static_value_async(const Expr& source, bool* known_symbolic) {
    if (!step(source.location)) co_return std::nullopt;
    if (source.kind == Expr::Kind::Parenthesized && source.left)
        co_return co_await static_value_async(*source.left, known_symbolic);
    if (source.kind == Expr::Kind::Conditional && source.left && source.right && source.third) {
        const auto condition = co_await expression_async(*source.left);
        if (!condition || !known_truth(*condition, source.location)) co_return std::nullopt;
        auto value = co_await static_value_async(condition->truthy() ? *source.right : *source.third, known_symbolic);
        if (!value) co_return std::nullopt;
        co_return co_await static_conversion_async(std::move(*value), expression_type(source), source.location);
    }
    if (source.kind == Expr::Kind::Cast && source.left) {
        auto value = co_await static_value_async(*source.left, known_symbolic);
        if (!value) co_return std::nullopt;
        co_return co_await static_conversion_async(std::move(*value), source.type, source.location, true);
    }
    if (source.kind == Expr::Kind::Unary && source.text == "&" && source.left) {
        co_return co_await static_designator_async(*source.left, known_symbolic);
    }
    const auto object_type = expression_type(source, false);
    if (source.kind != Expr::Kind::String && object_type &&
        (object_type->kind == Type::Kind::Array || object_type->kind == Type::Kind::Function)) {
        auto value = co_await static_designator_async(source, known_symbolic);
        if (!value) co_return std::nullopt;
        const auto type = pointer_type(object_type->kind == Type::Kind::Array
            ? qualified_element_type(object_type) : object_type);
        type->address_space = value->type->address_space;
        value->type = type;
        if (value->value) value->value->type = type;
        co_return value;
    }
    if (source.kind == Expr::Kind::Binary && source.left && source.right &&
        (source.text == "+" || source.text == "-")) {
        bool left_symbolic{}, right_symbolic{};
        auto left = co_await static_value_async(*source.left, &left_symbolic);
        // A known symbolic base plus an integer still requires a relocation,
        // even if proving the addend needs an unavailable invocation context.
        // Retain only this category fact, never an unproven value or offset.
        if (known_symbolic && left_symbolic && is_integer(expression_type(*source.right)))
            *known_symbolic = true;
        if (!left) co_return std::nullopt;
        auto right = co_await static_value_async(*source.right, &right_symbolic);
        if (known_symbolic && source.text == "+" && right_symbolic && is_integer(left->type))
            *known_symbolic = true;
        if (!right) co_return std::nullopt;
        const auto address = [](const StaticValue& value) {
            return value.address_type || (value.value && value.value->extra().address);
        };
        if (address(*left) || address(*right)) {
            auto base = address(*left) ? *left : *right;
            const auto& offset = address(*left) ? *right : *left;
            if (offset.address_type || !offset.value || !is_integer(offset.type) ||
                (address(*right) && source.text == "-")) {
                fail(source.location, "static address initializer requires one address and an integer constant addend");
                co_return std::nullopt;
            }
            std::optional<std::uint64_t> size{1};
            if (base.type && base.type->kind == Type::Kind::Pointer) {
                size.reset();
                if (size_of_) size = co_await size_of_->async(base.type->pointee);
            }
            if (!size || !*size) {
                fail(source.location, "static address arithmetic requires a complete target object type");
                co_return std::nullopt;
            }
            if (!(co_await static_address_offset_async(base,
                    relocation_addend(offset.value->integer, integer_type(offset.type)),
                    *size, source.text == "+", source.location))) co_return std::nullopt;
            if (const auto type = expression_type(source)) {
                base.type = type;
                if (base.value) base.value->type = type;
            }
            co_return base;
        }
        if (!left->value || !right->value) co_return std::nullopt;
        std::optional<EvalValue> value;
        if (is_vector(left->type) || is_vector(right->type))
            value = (co_await vector_binary_values_async(source.text, *left->value, *right->value, source.location));
        else if (left->value->extra().meta_pointer && right->value->extra().meta_pointer && source.text == "-")
            value = (co_await compare_meta_pointers_async(*left->value, *right->value, source.text, source.location));
        else if (left->value->extra().meta_pointer)
            value = (co_await meta_pointer_offset_async(*left->value, *right->value, source.text == "-", source.location));
        else if (right->value->extra().meta_pointer && source.text == "+")
            value = (co_await meta_pointer_offset_async(*right->value, *left->value, false, source.location));
        else value = (co_await scalar_binary_values_async(source.text, *left->value, *right->value, source.location));
        if (!value) co_return std::nullopt;
        co_return StaticValue{value, value->type, {}};
    }
    auto value = co_await expression_async(source);
    if (!value) co_return std::nullopt;
    if ((value->extra().address && value->extra().address->kind != AddressConstant::Kind::Absolute) || value->extra().label_address) {
        if (known_symbolic) *known_symbolic = true;
        co_return StaticValue{{}, value->type, value->type,
            value->extra().address ? relocation_addend(value->extra().address->addend) : RelocationAddend{}};
    }
    co_return StaticValue{value, value->type, {}};
}

EvaluationTask<bool> Evaluator::static_initializer_async(const Expr& source, const TypePtr& destination,
                                               bool* symbolic,
                                               std::optional<Expr::IntegerConstant>* integer) {
    // A link-time value is not an instruction to evaluate address bytes.
    // Check source legality here; numeric leaves still use the sandbox below.
    if (!(co_await validate_unevaluated_constraints_async(source))) co_return false;
    auto value = co_await static_value_async(source, symbolic);
    if (!value) co_return false;
    if (value->value && (value->value->extra().meta_pointer || (value->value->extra().object &&
            std::any_of(value->value->extra().object->pointers.begin(), value->value->extra().object->pointers.end(),
                [](const auto& slot) { return slot.value && slot.value->extra().meta_pointer; })))) {
        fail(source.location, "translation-time object pointer cannot escape into static initialization");
        co_return false;
    }
    if (value->value && value->value->extra().bytes && destination && destination->kind == Type::Kind::Array) {
        const auto size = value->value->extra().byte_length;
        if (!size || size > std::numeric_limits<std::uint32_t>::max() ||
            !fits_unsigned(UInt128{size}, program_.address_bits) ||
            (destination->lanes && destination->lanes != size)) {
            fail(source.location, "materialized byte array has an invalid target-sized bound");
            co_return false;
        }
        if (!destination->lanes) {
            destination->lanes = static_cast<std::uint32_t>(size);
            program_.change_constant_address_layout();
        }
        co_return true;
    }
    const auto converted = co_await static_conversion_async(std::move(*value), destination, source.location);
    if (converted && converted->address_type && program_.evaluation_relocation_addend &&
        !program_.evaluation_relocation_addend(converted->addend)) {
        fail(source.location, "static address addend exceeds the supported relocation range");
        co_return false;
    }
    if (symbolic && converted) *symbolic = static_cast<bool>(converted->address_type);
    if (integer && converted && converted->value && is_integer(converted->type))
        *integer = Expr::IntegerConstant{converted->value->integer, converted->type->builtin};
    co_return converted.has_value();
}

// Assignment conversion of each value of a static object's initializer,
// as in a block. Brace and array shape errors belong to the later
// initializer checks.
EvaluationTask<bool> Evaluator::static_initializer_conversions_async(const Expr& source, const TypePtr& destination,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    push_source_types(local_types);
    struct Pop { Evaluator& evaluator; ~Pop() { evaluator.pop_scope(); } } pop{*this};
    // Relocations can bypass evaluation. Check their written pointer casts
    // before lowering loses the source types and cast locations.
    std::vector<const Expr*> casts;
    visit_source_expressions(&source, [&](const Expr& node) {
        if (node.kind == Expr::Kind::Cast && node.type && node.type->kind == Type::Kind::Pointer)
            casts.push_back(&node);
    });
    for (const auto* cast : casts) {
        if (const auto reason = co_await expression_conversion_error_async(*cast)) {
            fail(cast->location, *reason);
            co_return false;
        }
    }
    co_return co_await static_conversions_async(source, destination);
}

EvaluationTask<bool> Evaluator::static_conversions_async(const Expr& source, const TypePtr& destination,
                                              bool in_list) {
    if (!destination) co_return true;
    const auto unbraced = unbrace_initializer(source, destination);
    if (!unbraced.value) co_return true;
    if (unbraced.value != &source)
        co_return co_await static_conversions_async(*unbraced.value, destination);
    if (source.kind == Expr::Kind::AggregateInitializer) {
        if (!program_.evaluation_initializer_types) co_return true;
        const auto type_of = [&](const Expr& value) { return expression_type(value, false); };
        if (const auto issue = initializer_base_error(source, destination, program_, type_of)) {
            fail(issue->first, issue->second);
            co_return false;
        }
        if (const auto issue = initializer_elision_error(source, destination, program_, type_of)) {
            fail(issue->first, issue->second);
            co_return false;
        }
        const auto plan = co_await initializer_entry_types_async(program_, source, destination);
        if (!plan.valid) co_return true;
        for (const auto& [value, type] : plan.items)
            if (!(co_await static_conversions_async(*value, type, true))) co_return false;
        co_return true;
    }
    if (destination->kind == Type::Kind::Array) {
        // An entry may give an array the value of an array of its type.
        const auto actual = expression_type(source, false);
        if (!in_list || source.kind == Expr::Kind::String || !actual || actual->kind == Type::Kind::Generic ||
            actual->kind == Type::Kind::Bytes || same_initializer_type(actual, destination)) co_return true;
        fail(source.location, "aggregate initializer requires a brace list or an array of type '" +
            type_name(destination) + "', not '" + type_name(actual) + "'");
        co_return false;
    }
    const auto reason = co_await conversion_error_async(source, expression_type(source), destination);
    if (resource_exhausted_ || context_unavailable_) co_return false;
    if (!reason) co_return true;
    // Operand errors take precedence; the initializer's later checks
    // report them.
    const auto operands = co_await isolated_source_probe_async<bool>(nullptr, false,
        [&](Evaluator& probe) -> EvaluationTask<std::optional<bool>> {
            if (co_await probe.validate_unevaluated_constraints_async(source)) co_return true;
            co_return std::nullopt;
        });
    if (resource_exhausted_ || context_unavailable_) co_return false;
    if (!operands) co_return true;
    fail(source.location, *reason + " in static initializer");
    co_return false;
}

std::unique_ptr<Expr> Evaluator::required_pointer(const Expr& source, const TypePtr& destination) {
    return required_pointer_async(source, destination).run();
}

EvaluationTask<std::unique_ptr<Expr>> Evaluator::required_pointer_async(const Expr& source, const TypePtr& destination) {
    if (!(co_await validate_required_tree_async(source))) co_return nullptr;
    auto value = co_await expression_async(source);
    if (value) value = (co_await convert_async(*value, destination, source.location));
    if (!value || !value->extra().address) {
        fail(source.location, "translation-time object pointer cannot escape into a generic argument");
        co_return nullptr;
    }
    co_return value_expression(*value, source.location);
}

std::unique_ptr<Expr> Evaluator::required_label(const Expr& source) {
    return required_label_async(source).run();
}

EvaluationTask<std::unique_ptr<Expr>> Evaluator::required_label_async(const Expr& source) {
    const Expr* root = &source;
    while (root->kind == Expr::Kind::Parenthesized && root->left) root = root->left.get();
    if (root->kind == Expr::Kind::Name && resolved_label_binding(NameUse(*root)).scope &&
        !expression_type(*root)) {
        fail(root->location, "label address does not name a visible label in its retained source binding");
        co_return nullptr;
    }
    if (!(co_await validate_required_tree_async(source))) co_return nullptr;
    auto value = co_await expression_async(source);
    if (!value) co_return nullptr;
    if (!is_label_type(value->type)) {
        fail(source.location, "generic label argument requires a visible label address constant");
        co_return nullptr;
    }
    co_return value_expression(*value, source.location);
}

EvaluationTask<std::optional<EvalValue>> Evaluator::required_integer_async(const Expr& source,
                                         const TypePtr& destination) {
    if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    if (const auto type = expression_type(source); type && !is_integer(type)) {
        fail(source.location, "required expression is not an integer translation-time value");
        co_return std::nullopt;
    }
    auto value = (co_await expression_async(source));
    if (!value) co_return std::nullopt;
    if (value->pointer() || !is_integer(value->type)) {
        fail(source.location, "required expression is not an integer translation-time value");
        co_return std::nullopt;
    }
    if (!destination) co_return value;
    const auto from = integer_type(value->type);
    const auto to = integer_type(destination);
    const bool negative = integer_negative(value->integer, from);
    bool fits;
    if (to.is_bool) {
        fits = !negative && !(UInt128{1} < value->integer);
    } else if (negative) {
        const auto magnitude = mask_to(negate(value->integer), from.bits);
        fits = to.is_signed && !(shift_left(UInt128{1}, to.bits - 1) < magnitude);
    } else {
        fits = to.is_signed ? fits_signed_positive(value->integer, to.bits)
                            : fits_unsigned(value->integer, to.bits);
    }
    if (!fits) {
        fail(source.location, "generic value argument is not representable in parameter type '" +
                              type_name(destination) + "'");
        co_return std::nullopt;
    }
    co_return (co_await convert_async(*value, destination, source.location));
}

// The value of a pointer derived from an integer, an absolute address.
// A pointer that a static initializer stores: absolute address bits, or
// a relocatable address, such as one that a constant object holds.
EvaluationTask<std::optional<EvalValue>> Evaluator::required_static_pointer_async(const Expr& source) {
    if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    auto value = co_await expression_async(source);
    if (value && value->extra().literal) value->edit().address = string_address(program_, *value);
    else if (value) relocate_constant_view(*value);
    if (!value || !value->extra().address || !value->type || value->type->kind != Type::Kind::Pointer)
        co_return std::nullopt;
    co_return value;
}

// A pointer into the value of a constant object is that object's address.
void Evaluator::relocate_constant_view(EvalValue& value) {
    if (!value.extra().meta_pointer || !value.extra().meta_pointer->constant_object) return;
    value.edit().address = AddressConstant{AddressConstant::Kind::Object, {}, value.extra().meta_pointer->constant_object,
        nullptr, static_cast<std::int64_t>(value.extra().meta_pointer->view_offset + value.extra().meta_pointer->position)};
    value.edit().meta_pointer.reset();
}

// The value of an aggregate expression as an object of `type`. An array
// does not decay.
EvaluationTask<std::optional<EvalValue>> Evaluator::required_object_async(const Expr& source, const TypePtr& type) {
    if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    if (type->kind != Type::Kind::Array) {
        auto value = co_await expression_async(source);
        if (!value) co_return std::nullopt;
        co_return co_await convert_async(*value, type, source.location);
    }
    auto value = co_await new_object_async(type, source.location, true);
    const auto size = co_await meta_object_size_async(type);
    if (!value || !size) co_return std::nullopt;
    const EvaluationInitializerItem item{&source, type, {0, 1, std::nullopt, 0}, true,
                                         {{0, *size, std::nullopt, 1, 0}}};
    if (!(co_await copy_initializer_value_async(*value, item))) co_return std::nullopt;
    co_return value;
}

std::optional<EvalValue> Evaluator::required_floating(const Expr& source,
                                           const TypePtr& destination) {
    return required_scalar_initializer_async(source, destination).run();
}

EvaluationTask<std::optional<EvalValue>> Evaluator::required_scalar_initializer_async(const Expr& source,
                                           const TypePtr& destination) {
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    auto value = co_await expression_async(source);
    if (value && (value->extra().bytes || value->extra().buffer)) {
        fail(source.location, "meta byte values cannot be used as a runtime scalar");
        co_return std::nullopt;
    }
    if (value && destination && destination->builtin == BuiltinType::Bool) {
        const auto truth = required_truth(*value, source.location);
        if (!truth) co_return std::nullopt;
        co_return EvalValue{UInt128{*truth}, builtin_type(BuiltinType::Bool)};
    }
    if (!value || value->pointer() ||
        (!is_integer(value->type) && !is_floating(value->type))) {
        fail(source.location,
             "required expression is not a scalar translation-time value");
        co_return std::nullopt;
    }
    // Initializing a volatile or atomic object accesses none.
    auto type = destination ? clone_type(destination) : TypePtr{};
    if (type) type->is_volatile = type->is_atomic = false;
    value = (co_await convert_async(*value, type, source.location));
    if (!value) fail(source.location,
                     "floating initializer cannot be converted to its type");
    co_return value;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::required_scalar_async(const Expr& source) {
    if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    auto value = (co_await expression_async(source));
    if (value && (value->extra().bytes || value->extra().buffer)) {
        fail(source.location, "meta byte values cannot be used as a runtime scalar");
        co_return std::nullopt;
    }
    if (!value || !is_scalar(value->type)) {
        fail(source.location, "required expression is not a scalar translation-time value");
        co_return std::nullopt;
    }
    co_return value;
}

// The value of a file-scope $::eval item, which may be void.
EvaluationTask<std::optional<EvalValue>> Evaluator::required_item_async(const Expr& source) {
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    co_return co_await expression_async(source);
}

EvaluationTask<std::optional<std::string>> Evaluator::required_bytes_async(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    push_source_types(local_types);
    struct Pop { Evaluator& evaluator; ~Pop() { evaluator.pop_scope(); } } pop{*this};
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    auto value = co_await expression_async(source);
    if (!value) co_return std::nullopt;
    if (!value->extra().bytes || !value->type ||
        value->type->kind != Type::Kind::Bytes) {
        fail(source.location, "static byte array requires a $::meta::bytes initializer; got '" +
             type_name(value->type) + "'");
        co_return std::nullopt;
    }
    if (!charge_meta_bytes(value->extra().byte_length, source.location))
        co_return std::nullopt;
    co_return value->extra().bytes->substr(value->extra().byte_offset, value->extra().byte_length);
}

EvaluationIntegerResult evaluate_target_integer_requirement(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context) {
    return evaluate_target_integer_requirement_async(program, expression, diagnostics, size_of, align_of,
        source_namespace, caller, local_types, context).run();
}

std::optional<Expr::IntegerConstant> evaluate_target_integer_constant(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context) {
    return evaluate_target_integer_constant_async(program, expression, diagnostics, size_of, align_of,
        source_namespace, caller, local_types, context).run();
}

std::optional<std::uint32_t> evaluate_fixed_array_bound(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    return evaluate_fixed_array_bound_async(program, expression, diagnostics, size_of, align_of,
        source_namespace, caller, local_types).run();
}

bool resolve_vector_bound(Program& program, const TypePtr& type, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of, std::string_view source_namespace,
    const FunctionDecl* caller, std::span<const std::pair<NameKey, TypePtr>> local_types,
    EvaluationIntegerContext context) {
    return resolve_vector_bound_async(program, type, diagnostics, size_of, align_of,
        source_namespace, caller, local_types, context).run();
}

std::optional<unsigned> evaluate_alignment_attribute(
    Program& program, const Attribute& attribute, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view subject, std::string_view source_namespace) {
    return evaluate_alignment_attribute_async(program, attribute, diagnostics, size_of, align_of,
        subject, source_namespace).run();
}

static ContinuationTask<EvaluationIntegerResult> evaluate_target_integer_requirement_impl_async(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types,
    EvaluationIntegerContext context) {
    if (program.evaluation_required_integer) {
        // Nested evaluators temporarily replace the installed callback; retain
        // this callable while it creates and runs its isolated source probe.
        const auto query = program.evaluation_required_integer;
        co_return co_await query.async(expression, diagnostics, size_of, align_of,
                     source_namespace, caller, local_types, context);
    }
    Evaluator evaluator(program, diagnostics, caller,
                        std::string(source_namespace), size_of ? &size_of : nullptr,
                        align_of ? &align_of : nullptr);
    if (context == EvaluationIntegerContext::StagedDefinition && caller &&
        caller->definition() && evaluation_only(*caller)) {
        bool needs_context{};
        const auto value = co_await evaluator.probe_integer_async(expression, local_types, &needs_context, true);
        if (needs_context) co_return {EvaluationIntegerResult::Status::ContextUnavailable, {}};
        if (value) co_return {EvaluationIntegerResult::Status::Value, value};
        evaluator.diagnose(expression.location);
        co_return {};
    }
    const auto value = co_await evaluator.required_integer_with_types_async(expression, local_types);
    if (!value) {
        if (context != EvaluationIntegerContext::ProbeDefinition || evaluator.resource_exhausted())
            evaluator.diagnose(expression.location);
        co_return {};
    }
    co_return {EvaluationIntegerResult::Status::Value, Expr::IntegerConstant{value->integer, value->type->builtin}};
}

ContinuationTask<EvaluationIntegerResult> evaluate_target_integer_requirement_async(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types,
    EvaluationIntegerContext context) {
    // Most array bounds and alignments are literals, whose every use asks here.
    if (expression.kind == Expr::Kind::Integer && !expression.runtime_staged)
        if (const auto literal = integer_literal_constant(expression, program.address_bits))
            co_return {EvaluationIntegerResult::Status::Value, literal};
    const auto result = co_await evaluate_target_integer_requirement_impl_async(program, expression, diagnostics,
        size_of, align_of, source_namespace, caller, local_types, context);
    if (result.value && TypedWarnings::cast_warnings(diagnostics)) {
        FunctionDecl source;
        source.source_namespace = source_namespace;
        if (expression.location.file)
            source.source_unit = expression.location.file->source_unit_at(expression.location.line);
        CheckerEvaluators checkers;
        co_await TypedWarnings(program, diagnostics, caller ? *caller : source, checkers)
            .root_casts_async(expression, true, {local_types.begin(), local_types.end()});
    }
    co_return result;
}

ContinuationTask<std::optional<Expr::IntegerConstant>> evaluate_target_integer_constant_async(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context) {
    co_return (co_await evaluate_target_integer_requirement_async(program, expression, diagnostics, size_of, align_of,
        source_namespace, caller, local_types, context)).value;
}

ContinuationTask<std::optional<std::uint32_t>> evaluate_fixed_array_bound_async(
    Program& program, const Expr& expression, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    const auto value = co_await evaluate_target_integer_constant_async(program, expression, diagnostics,
        size_of, align_of, source_namespace, caller, local_types);
    if (!value) co_return {};
    const auto bound = fixed_array_bound_value(*value, program.address_bits);
    if (!bound) {
        diagnostics.error(expression.location,
            "fixed array bound must be a positive integer representable in 32 bits");
        co_return {};
    }
    co_return bound;
}

ContinuationTask<bool> resolve_vector_bound_async(Program& program, const TypePtr& type, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of, std::string_view source_namespace,
    const FunctionDecl* caller, std::span<const std::pair<NameKey, TypePtr>> local_types,
    EvaluationIntegerContext context) {
    if (!type || type->kind != Type::Kind::Vector || !type->rare->vector_bound || type->lanes != 0)
        co_return true;
    const auto location = type->rare->vector_bound->location;
    if (const auto* error = vector_element_error(type->element)) {
        diagnostics.error(location, error);
        co_return false;
    }
    const auto result = co_await evaluate_target_integer_requirement_async(program, *type->rare->vector_bound,
        diagnostics, size_of, align_of, source_namespace, caller, local_types, context);
    if (result.status == EvaluationIntegerResult::Status::ContextUnavailable) {
        type->vector_extent_dependency = Type::VectorExtentDependency::ExpansionContext;
        co_return true;
    }
    if (!result.value) co_return false;
    const auto extent = vector_bound_value(type, *result.value, program.address_bits);
    if (!extent.lanes) {
        diagnostics.error(location, extent.error);
        co_return false;
    }
    type->lanes = *extent.lanes;
    type->vector_extent_dependency = Type::VectorExtentDependency::None;
    program.change_constant_address_layout();
    co_return true;
}

ContinuationTask<bool> resolve_alignment_requests_async(Program& program, const TypePtr& type,
    Diagnostics& diagnostics, const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view source_namespace, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context) {
    if (!type || type->rare->alignment_requests.empty()) co_return true;
    const auto requests = std::move(type->rare.edit().alignment_requests);
    type->rare.edit().alignment_requests.clear();
    bool valid = true;
    for (const auto& request : requests) {
        const auto result = co_await evaluate_target_integer_requirement_async(program, *request,
            diagnostics, size_of, align_of, source_namespace, caller, local_types, context);
        if (result.status == EvaluationIntegerResult::Status::ContextUnavailable) {
            type->rare.edit().alignment_requests.push_back(request);
            continue;
        }
        if (!result.value) {
            valid = false;
            continue;
        }
        const auto alignment = alignment_value(*result.value);
        if (!alignment) {
            diagnostics.error(request->location,
                "aligned argument must be a positive power-of-two integer constant");
            valid = false;
            continue;
        }
        if (type->alignment < *alignment) {
            type->alignment = *alignment;
            program.change_constant_address_layout();
        }
    }
    co_return valid;
}

std::unique_ptr<Expr> evaluate_target_pointer_constant(
    Program& program, const Expr& expression, const TypePtr& destination,
    const FunctionDecl* caller, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    const GenericPointerResolver& resolver) {
    return evaluate_target_pointer_constant_async(program, expression, destination, caller,
        diagnostics, size_of, align_of, resolver).run();
}

ContinuationTask<std::unique_ptr<Expr>> evaluate_target_pointer_constant_async(
    Program& program, const Expr& expression, const TypePtr& destination,
    const FunctionDecl* caller, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    const GenericPointerResolver& resolver) {
    // A pointer-producing helper reached by target normalization is part of
    // the active proof. Share its resources, but keep declaration-only lookup
    // and capabilities instead of borrowing invocation locals or meta context.
    if (program.evaluation_generic_value) {
        const auto query = program.evaluation_generic_value;
        auto result = co_await query.async(expression, destination, diagnostics, caller, {},
            EvaluationIntegerContext::Definition);
        co_return std::move(result.value);
    }
    const auto errors = diagnostics.errors();
    Evaluator evaluator(program, diagnostics, caller,
                        caller ? caller->source_namespace : std::string{},
                        &size_of, &align_of, &resolver);
    auto value = co_await evaluator.required_pointer_async(expression, destination);
    if (!value && diagnostics.errors() == errors) evaluator.diagnose(expression.location);
    co_return value;
}

ContinuationTask<std::optional<unsigned>> evaluate_alignment_attribute_async(
    Program& program, const Attribute& attribute, Diagnostics& diagnostics,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::string_view subject, std::string_view source_namespace) {
    if (attribute.arguments.size() != 1 ||
        !attribute.expression_argument) {
        diagnostics.error(attribute.location,
                          "aligned on " + std::string(subject) +
                              " requires one integer argument");
        co_return std::nullopt;
    }
    auto value = attribute.expression_argument->evaluated_integer;
    if (!value)
        value = co_await evaluate_target_integer_constant_async(program, *attribute.expression_argument,
            diagnostics, size_of, align_of, source_namespace);
    if (!value) co_return std::nullopt;
    const auto alignment = alignment_value(*value);
    if (!alignment) {
        diagnostics.error(
            attribute.location,
            "aligned argument must be a positive power-of-two integer constant");
        co_return std::nullopt;
    }
    co_return alignment;
}

} // namespace cross
