// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "common/continuation_task.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "middle/abi_value.hpp"
#include "middle/initializer.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_build.hpp"
#include "middle/mir_literals.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::mir {

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_expression_async(const Expr& expression,
                                        std::optional<hir::TypeId> destination) {
    if (!current_block_) co_return std::nullopt;
    if (destination && pointer_type(hir_, *destination) && expression.evaluated_integer &&
        expression.evaluated_integer->value == UInt128{}) {
        const auto source = infer_type(expression);
        if (source && integer_type(hir_, *source))
            co_return null_pointer_constant(*destination, expression.location);
    }
    std::optional<ValueId> result;
    switch (expression.kind) {
    case Expr::Kind::VoidValue:
        result = add_value(ValueKind::VoidValue, *hir_.builtin(BuiltinType::Void),
                           expression.location);
        break;
    case Expr::Kind::Quote:
        diagnostics_.error(expression.location,
            "translation-time token quotation cannot enter runtime lowering");
        co_return std::nullopt;
    case Expr::Kind::ByteSequence:
        diagnostics_.error(expression.location,
            "materialized bytes cannot enter runtime lowering");
        co_return std::nullopt;
    case Expr::Kind::Offsetof:
        diagnostics_.error(expression.location,
            "$::offsetof was not resolved before runtime lowering");
        co_return std::nullopt;
    case Expr::Kind::Address: {
        if (!expression.type || !expression.rare->evaluated_address) break;
        const auto type = hir_.intern_type(expression.type);
        const auto& address = *expression.rare->evaluated_address;
        if (address.kind == AddressConstant::Kind::Absolute) {
            result = constant(address.absolute, type, expression.location);
            break;
        }
        if (address.kind == AddressConstant::Kind::Object && address.object) {
            if (const auto* object = hir_.object(*address.object))
                result = global_address(*object, expression.location);
        } else if (address.kind == AddressConstant::Kind::Function && address.function) {
            if (const auto* function = hir_.function(*address.function))
                result = function_address(*function, expression.location);
        }
        if (!result) break;
        if (address.addend != 0) {
            const auto byte = *hir_.builtin(BuiltinType::U8);
            const auto base = cast(*result, hir_.pointer_to(byte), expression.location);
            const auto offset = constant(static_cast<std::uint64_t>(address.addend),
                                         *hir_.builtin(BuiltinType::Iptr), expression.location);
            result = indexed_address(base, offset, byte, expression.location);
        }
        result = cast(*result, type, expression.location);
        break;
    }
    case Expr::Kind::Integer: {
        const auto parsed = patch_initial(expression, hir_.address_bits);
        if (!parsed) break;
        const auto type = expression.type
                              ? std::optional<hir::TypeId>(
                                    hir_.intern_type(expression.type))
                              : hir_.builtin(parsed->type);
        if (!type) break;
        result = constant(parsed->value, *type, expression.location);
        break;
    }
    case Expr::Kind::Floating: {
        const auto parsed = parse_floating(expression,
                                           hir_.address_bits);
        if (!parsed) break;
        const auto type = hir_.builtin(parsed->type);
        if (!type) break;
        result = floating_constant(parsed->bits, *type,
                                   parsed->bits_high,
                                   expression.location);
        break;
    }
    case Expr::Kind::Name: {
        if (unbound_naked_parameter(expression)) break;
        if (const auto* local = find_local(name_key(expression))) {
            if (array_type(hir_, local->type)) {
                result = local->dynamic_address
                             ? *local->dynamic_address
                             : decay_array_address(
                                   slot_address(*local,
                                                expression.location),
                                   local->type, expression.location);
            } else if (managed_value_type(hir_, local->type)) {
                result = load_slot(*local, expression.location);
            }
        } else {
            const auto found = parameter_values_.find(name_key(expression));
            if (found != parameter_values_.end()) {
                result = found->second;
            } else if (const auto* object = resolve_object(expression);
                       object && global_object(*object)) {
                if (array_type(hir_, object->type)) {
                    result = decay_array_address(
                        global_address(*object, expression.location),
                        object->type, expression.location);
                } else if (managed_value_type(hir_, object->type)) {
                    result = load_global(*object, expression.location);
                }
            } else if (const auto* label =
                           resolve_label(expression)) {
                result = label_address(*label, expression.location);
            } else if (const auto* function =
                           resolve_function(expression)) {
                result = function_address(*function, expression.location);
            } else if (resolved_label_binding(expression).kind == LabelBinding::Kind::Reference) {
                const auto location = expression.name_context &&
                    expression.name_context->last_component_location.valid()
                        ? expression.name_context->last_component_location : expression.location;
                diagnostics_.error(location,
                    "label address does not name a visible label in its retained source binding");
            }
        }
        break;
    }
    case Expr::Kind::Parenthesized:
        if (expression.left) result = co_await lower_expression_async(*expression.left);
        break;
    case Expr::Kind::CompoundLiteral: {
        if (const auto type = expression.type ? hir_.intern_type(expression.type) : hir::TypeId{};
            expression.type && expression.left && expression.left->kind == Expr::Kind::AggregateInitializer &&
            hir_.type(type).kind == hir::Type::Kind::Vector && managed_object_type(hir_, type)) {
            const auto plan = initializer::build(*expression.left, type, hir_, target_, diagnostics_);
            if (plan.valid) result = vector_of_lanes(type, plan, expression.location);
            break;
        }
        const auto designator = co_await lower_designator_address_async(expression);
        if (!designator) break;
        result = array_type(hir_, designator->type)
            ? std::optional<ValueId>(decay_array_address(designator->address, designator->type,
                  expression.location))
            : load_pointer(designator->address, expression.location, designator->alignment);
        break;
    }
    case Expr::Kind::Cast: {
        if (!expression.left || !expression.type) break;
        const auto destination_type = hir_.intern_type(expression.type);
        if (void_type(hir_, destination_type)) {
            // `(void)value` evaluates its operand and discards the value.
            if (co_await lower_expression_async(*expression.left))
                result = add_value(ValueKind::VoidValue, destination_type,
                                   expression.location);
            break;
        }
        if (pointer_type(hir_, destination_type) && expression.left->evaluated_integer &&
            expression.left->evaluated_integer->value == UInt128{}) {
            const auto source_type = infer_type(*expression.left);
            if (source_type && integer_type(hir_, *source_type)) {
                result = null_pointer_constant(destination_type, expression.location);
                break;
            }
        }
        auto source = co_await lower_expression_async(*expression.left);
        if (!source) break;
        if (const auto embedded = embedded_pointer_cast(*source, destination_type, true,
                                                        expression.location)) {
            result = *embedded;
            break;
        }
        const auto source_type = current_.values[source->value].type;
        if (naked_ && label_type(hir_, destination_type) &&
            current_.values[source->value].kind == ValueKind::FunctionAddress) {
            result = value_view(*source, destination_type, expression.location);
            break;
        }
        // Numeric vector casts use the same lane conversions as assignment.
        const bool vector_conversion = vector_type(hir_, destination_type) &&
            (integer_type(hir_, source_type) || floating_type(hir_, source_type) ||
             vector_type(hir_, source_type));
        if (!vector_conversion && (!scalar_type(hir_, source_type) ||
                       !scalar_type(hir_, destination_type)) &&
            !representation_compatible(hir_, source_type,
                                       destination_type)) {
            diagnostics_.error(
                expression.location,
                "explicit cast requires arithmetic, pointer, or compatible aggregate types");
            break;
        }
        const auto source_pointer = pointer_type(hir_, source_type);
        const auto destination_pointer =
            pointer_type(hir_, destination_type);
        const bool destination_bool =
            hir_.type(destination_type).kind == hir::Type::Kind::Builtin &&
            hir_.type(destination_type).builtin == BuiltinType::Bool;
        if (source_pointer && destination_pointer) {
            const auto& source_pointer_type = hir_.type(source_type);
            const auto& destination_pointer_type =
                hir_.type(destination_type);
            // An explicit cast reinterprets one object pointer as another,
            // or one function pointer as another, but never mixes the two.
            const auto function_pointer = [&](const hir::Type& pointer) {
                return hir_.type(*pointer.pointee).kind == hir::Type::Kind::Function;
            };
            if (!source_pointer_type.pointee ||
                !destination_pointer_type.pointee ||
                function_pointer(source_pointer_type) !=
                    function_pointer(destination_pointer_type)) {
                // A null pointer constant converts to every pointer type.
                if (source_pointer_type.pointee && destination_pointer_type.pointee &&
                    null_pointer_value(*source)) {
                    result = null_pointer_constant(destination_type, expression.location);
                    break;
                }
                diagnostics_.error(
                    expression.location,
                    "explicit cast cannot convert between a function pointer and an object pointer");
                break;
            }
            if (!address_space_convertible(source_pointer_type.address_space,
                destination_pointer_type.address_space, true)) {
                diagnostics_.error(expression.location,
                    "explicit pointer conversion changes address space");
                break;
            }
        } else if ((source_pointer || destination_pointer) &&
                   !destination_bool &&
                   !integer_type(hir_, source_pointer ? destination_type
                                                     : source_type)) {
            diagnostics_.error(
                expression.location,
                "explicit cast cannot convert between a pointer and a non-integer type");
            break;
        } else if (!destination_bool &&
                   ((source_pointer &&
                     type_bits(hir_, destination_type) <
                         hir_.address_bits) ||
                    (destination_pointer &&
                     hir_.type(destination_type).pointee &&
                     hir_.type(*hir_.type(destination_type).pointee).kind ==
                         hir::Type::Kind::Function &&
                     type_bits(hir_, source_type) < hir_.address_bits))) {
            diagnostics_.error(
                expression.location,
                "pointer casts require an integer at least as wide as the target address");
            break;
        }
        if (destination_pointer && !source_pointer) {
            // An integer becomes an object address like an index: a
            // narrower one extends by its signedness. A wider constant
            // must fit.
            const auto& value = current_.values[source->value];
            const auto bits = type_bits(hir_, source_type);
            if (value.kind == ValueKind::ConstantInteger &&
                bits > hir_.address_bits &&
                !fits_unsigned(mask_to(UInt128{value.integer, value.integer_high}, bits),
                               hir_.address_bits)) {
                diagnostics_.error(
                    expression.location,
                    "integer value is not representable as a target address");
                break;
            }
            source = address_index(*source, expression.location);
        }
        result = cast(*source, destination_type, expression.location);
        break;
    }
    case Expr::Kind::Sizeof: {
        if (!expression.type && expression.left) {
            const auto name = local_name(*expression.left);
            const auto* local = name ? find_local(*name) : nullptr;
            if (local && local->dynamic_size) {
                result = *local->dynamic_size;
                break;
            }
        }
        std::optional<hir::TypeId> queried;
        bool bit_field{};
        if (expression.type) {
            queried = hir_.intern_type(expression.type);
        } else if (expression.left) {
            queried = designator_type(*expression.left, &bit_field, ObjectAccess::Value);
            if (!queried) queried = infer_type(*expression.left);
        }
        if (!queried) break;
        if (bit_field) {
            diagnostics_.error(expression.location,
                               "sizeof cannot be applied to a bit-field");
            break;
        }
        const auto& type = hir_.type(*queried);
        const auto invalid =
            type.kind == hir::Type::Kind::Function ||
            (type.kind == hir::Type::Kind::Builtin &&
             type.builtin == BuiltinType::Void) ||
            (type.kind == hir::Type::Kind::Vector && type.scalable) ||
            (type.kind == hir::Type::Kind::Record &&
             (!type.record || !hir_.record(*type.record).complete));
        const auto size = storage_size(hir_, *queried, target_);
        if (invalid || size == 0) {
            diagnostics_.error(expression.location,
                               "sizeof requires a complete object type with fixed size");
            break;
        }
        result = constant(UInt128{size},
                          *hir_.builtin(BuiltinType::Uptr),
                          expression.location);
        break;
    }
    case Expr::Kind::Alignof: {
        std::optional<hir::TypeId> queried;
        bool bit_field{};
        if (expression.type) {
            queried = hir_.intern_type(expression.type);
        } else if (expression.left) {
            queried = designator_type(*expression.left, &bit_field, ObjectAccess::Value);
            if (!queried) queried = infer_type(*expression.left);
        }
        if (!queried) break;
        if (bit_field) {
            diagnostics_.error(
                expression.location,
                "$::alignof cannot be applied to a bit-field");
            break;
        }
        const auto& type = hir_.type(*queried);
        const auto invalid =
            type.kind == hir::Type::Kind::Function ||
            (type.kind == hir::Type::Kind::Builtin &&
             type.builtin == BuiltinType::Void) ||
            (type.kind == hir::Type::Kind::Record &&
             (!type.record || !hir_.record(*type.record).complete));
        if (invalid) {
            diagnostics_.error(
                expression.location,
                "$::alignof requires a complete object type");
            break;
        }
        result = constant(
            UInt128{storage_alignment(hir_, *queried, target_)},
            *hir_.builtin(BuiltinType::Uptr), expression.location);
        break;
    }
    case Expr::Kind::Unary: {
        if (expression.text == "&") {
            const Expr* operand = expression.left.get();
            while (operand &&
                   operand->kind == Expr::Kind::Parenthesized &&
                   operand->left) {
                operand = operand->left.get();
            }
            if (operand && operand->kind == Expr::Kind::Unary &&
                operand->text == "*" && operand->left) {
                result = co_await lower_expression_async(*operand->left);
                break;
            }
            if (operand) {
                // A register object, including a lane of a register
                // vector, has no address.
                const Expr* root = operand;
                if (root->kind == Expr::Kind::Binary && root->text == "index" &&
                    root->left) {
                    const Expr* base = root->left.get();
                    while (base->kind == Expr::Kind::Parenthesized && base->left)
                        base = base->left.get();
                    if (const auto type = infer_type(*base); type && vector_type(hir_, *type))
                        root = base;
                }
                const auto name = local_name(*root);
                const auto* local = name ? find_local(*name) : nullptr;
                if (local && !local->dynamic_address &&
                    (local->register_storage ||
                     current_.slots[local->slot.value].physical_location)) {
                    diagnostics_.error(expression.location,
                                       "a register object has no address");
                    failed_ = true;
                    break;
                }
            }
            if (operand) {
                const auto* enclosing = std::exchange(one_past_subscript_, operand);
                auto designator = co_await lower_designator_address_async(*operand);
                one_past_subscript_ = enclosing;
                if (designator) {
                    if (designator->bit_field) {
                        diagnostics_.error(
                            expression.location,
                            "cannot take the address of a bit-field");
                        failed_ = true;
                        break;
                    }
                    const auto natural = access_alignment(
                        hir_, designator->type, target_);
                    if (designator->alignment < natural) {
                        diagnostics_.warning(
                            Warning::AddressOfPackedMember, expression.location,
                            "forming a pointer to a potentially under-aligned packed member");
                    }
                    result = designator->address;
                    break;
                }
            }
            if (operand && operand->kind == Expr::Kind::Binary &&
                operand->text == "index" && operand->left &&
                operand->right) {
                const auto pointee = designator_type(*operand);
                auto base = co_await lower_expression_async(*operand->left);
                auto index = co_await lower_expression_async(*operand->right);
                if (pointee && base && index &&
                    integer_type(hir_,
                                 current_.values[index->value].type)) {
                    result = indexed_address(*base, *index, *pointee,
                                             expression.location);
                }
                break;
            }
            const auto name = operand ? local_name(*operand)
                                      : std::nullopt;
            const auto* found = name ? find_local(*name) : nullptr;
            if (found) {
                if (found->dynamic_address) {
                    result = cast(*found->dynamic_address,
                                  hir_.pointer_to(found->type),
                                  expression.location);
                } else {
                    auto& slot = current_.slots[found->slot.value];
                    slot.address_taken = true;
                    result = add_value(ValueKind::SlotAddress,
                                       hir_.pointer_to(found->type),
                                       expression.location);
                    current_.values[result->value].slot = found->slot;
                }
                break;
            }
            if (name) {
                if (const auto* object = resolve_object(*expression.left);
                    object && global_object(*object)) {
                    result = global_address(*object, expression.location);
                } else if (const auto* function = resolve_function(*expression.left)) {
                    result =
                        function_address(*function, expression.location);
                }
            }
            break;
        }
        if (expression.text == "++" || expression.text == "--" ||
            expression.text == "post++" || expression.text == "post--") {
            if (const auto* node = vector_lane_expression(*expression.left)) {
                const auto lane = co_await lower_vector_lane_async(*node);
                if (!lane) break;
                const auto old = load_vector_lane(*lane, expression.location);
                if (!old) break;
                const auto one = unit_value(lane->element_type,
                                             expression.location);
                const auto updated = compound_value(
                    expression.text.ends_with("++") ? "+=" : "-=",
                    *old, one, lane->element_type, expression.location);
                if (!updated || !store_vector_lane(*lane, *updated,
                                                   expression.location)) break;
                result = expression.text.starts_with("post") ? *old : *updated;
                break;
            }
            const auto object_type = expression.left
                                         ? designator_type(*expression.left)
                                         : std::nullopt;
            if (object_type && atomic_object_type(hir_, *object_type)) {
                const auto value_type = hir_.unqualified(*object_type);
                if (!integer_type(hir_, value_type) &&
                    !floating_type(hir_, value_type)) {
                    diagnostics_.error(
                        expression.location,
                        "atomic update requires an integer or floating object");
                    break;
                }
                auto lvalue = co_await lower_atomic_lvalue_async(*expression.left);
                if (!lvalue) break;
                const auto one = unit_value(value_type,
                                            expression.location);
                result = atomic_update(
                    *lvalue, one,
                    expression.text == "++" ||
                            expression.text == "post++"
                        ? "+=" : "-=",
                    expression.location,
                    expression.text.starts_with("post"));
                break;
            }
            const auto name = local_name(*expression.left);
            const auto* found = name ? find_local(*name) : nullptr;
            if (!found) {
                auto designator =
                    co_await lower_designator_address_async(*expression.left);
                if (designator && hir_.type(designator->type).is_const) {
                    diagnostics_.error(expression.location, "cannot write a const subobject");
                    failed_ = true;
                    break;
                }
                if (!designator ||
                    !managed_value_type(hir_, designator->type) ||
                    hir_.type(designator->type).is_const ||
                    (!integer_type(hir_, designator->type) &&
                     !floating_type(hir_, designator->type) &&
                     !pointer_type(hir_, designator->type))) {
                    break;
                }
                std::optional<ValueId> old;
                std::optional<ValueId> loaded_storage;
                if (designator->bit_field) {
                    auto loaded = load_bit_field(*designator,
                                                 expression.location);
                    if (!loaded) break;
                    old = loaded->value;
                    loaded_storage = loaded->storage;
                } else {
                    old = load_pointer(
                        designator->address, expression.location,
                        designator->alignment, accessed_record(*designator));
                }
                if (!old) break;
                std::optional<ValueId> updated;
                if (pointer_type(hir_, designator->type)) {
                    const auto one = constant(
                        UInt128{1}, *hir_.builtin(BuiltinType::Iptr),
                        expression.location);
                    updated = pointer_offset(
                        *old, designator->type, one,
                        expression.text == "++" ||
                            expression.text == "post++",
                        expression.location);
                } else {
                    const auto one = unit_value(
                        designator->type, expression.location);
                    updated = compound_value(
                        expression.text.ends_with("++") ? "+=" : "-=",
                        *old, one, designator->type, expression.location);
                }
                if (!updated) break;
                const auto stored = designator->bit_field
                                        ? store_bit_field(
                                              *designator, *updated,
                                              expression.location,
                                              loaded_storage)
                                        : store_pointer(
                                              designator->address,
                                              *updated,
                                              expression.location,
                                              designator->alignment,
                                              accessed_record(*designator));
                if (!stored) {
                    break;
                }
                result = expression.text.starts_with("post")
                             ? *old
                             : (designator->bit_field ? *stored
                                                      : *updated);
                break;
            }
            if (found->dynamic_address ||
                array_type(hir_, found->type)) break;
            const auto binding = *found;
            const auto old = load_slot(binding, expression.location);
            if (pointer_type(hir_, binding.type)) {
                const auto one = constant(
                    UInt128{1}, *hir_.builtin(BuiltinType::Iptr),
                    expression.location);
                const auto updated = pointer_offset(
                    old, binding.type, one,
                    expression.text == "++" ||
                        expression.text == "post++",
                    expression.location);
                if (!updated) break;
                (void)store_slot(binding, *updated,
                                 expression.location);
                result = expression.text.starts_with("post")
                             ? old
                             : *updated;
                break;
            }
            auto one_type = binding.type;
            if (vector_type(hir_, binding.type)) {
                one_type = *hir_.type(binding.type).element;
            }
            auto one = unit_value(one_type, expression.location);
            if (one_type != binding.type) {
                one = cast(one, binding.type, expression.location);
            }
            const auto updated = compound_value(
                expression.text.ends_with("++") ? "+=" : "-=",
                old, one, binding.type, expression.location);
            if (!updated) break;
            (void)store_slot(binding, *updated, expression.location);
            result = expression.text.starts_with("post") ? old : *updated;
            break;
        }
        auto operand = co_await lower_expression_async(*expression.left);
        if (!operand) break;
        if (expression.text == "*") {
            const auto& pointer =
                hir_.type(current_.values[operand->value].type);
            result = pointer.kind == hir::Type::Kind::Pointer &&
                             pointer.pointee &&
                             hir_.type(*pointer.pointee).kind ==
                                 hir::Type::Kind::Function
                         ? operand
                         : load_pointer(*operand, expression.location);
            break;
        }
        const auto operand_type = current_.values[operand->value].type;
        const bool operand_vector = vector_type(hir_, operand_type);
        if (expression.text == "!" &&
            (pointer_type(hir_, operand_type) || label_type(hir_, operand_type))) {
            // Test against the selected null encoding before negating;
            // neither an uptr cast nor a raw zero test defines pointer truth.
            operand = booleanize(*operand, expression.location);
        } else if (!floating_type(hir_, operand_type) &&
                   !operand_vector) {
            const auto promoted = promote(operand_type);
            if (!promoted) break;
            operand = cast(*operand, *promoted, expression.location);
        }
        if (operand_vector && expression.text == "~" &&
            !vector_integer_type(hir_, operand_type)) {
            break;
        }
        if (expression.text == "+") {
            result = *operand;
            break;
        }
        const auto type = expression.text == "!"
                              ? (operand_vector
                                     ? *vector_mask_type(operand_type)
                                     : *hir_.builtin(BuiltinType::Bool))
                              : current_.values[operand->value].type;
        const auto value = add_value(ValueKind::Unary, type, expression.location);
        auto& unary = current_.values[value.value];
        unary.operands.push_back(*operand);
        unary.unary = expression.text == "-" ? UnaryOperation::Negate
                      : expression.text == "~" ? UnaryOperation::BitNot
                                               : UnaryOperation::IsZero;
        result = value;
        break;
    }
    case Expr::Kind::Binary:
        if (expression.text == "member" ||
            expression.text == "pointer_member") {
            auto designator = co_await lower_designator_address_async(expression, ObjectAccess::Value);
            if (designator) {
                const auto& type = hir_.type(designator->type);
                if (type.kind == hir::Type::Kind::Array &&
                    type.element) {
                    result = decay_array_address(
                        designator->address, designator->type,
                        expression.location);
                } else if (managed_value_type(hir_,
                                              designator->type)) {
                    if (designator->bit_field) {
                        const auto loaded = load_bit_field(
                            *designator, expression.location);
                        if (loaded) result = loaded->value;
                    } else {
                        result = load_pointer(
                            designator->address, expression.location,
                            designator->alignment, accessed_record(*designator));
                    }
                }
            }
        } else if (expression.text == "index") {
            const auto aggregate_type =
                infer_type(*expression.left);
            if (aggregate_type && vector_type(hir_, *aggregate_type) &&
                designator_type(*expression.left)) {
                const auto lane = co_await lower_vector_lane_async(expression);
                if (lane) result = load_vector_lane(*lane, expression.location);
                break;
            }
            if (!aggregate_type ||
                !vector_type(hir_, *aggregate_type)) {
                if (auto designator =
                        co_await lower_designator_address_async(expression, ObjectAccess::Value);
                    designator &&
                    (managed_value_type(hir_, designator->type) ||
                     array_type(hir_, designator->type))) {
                    result = load_pointer(
                        designator->address, expression.location,
                        designator->alignment, accessed_record(*designator));
                    break;
                }
            }
            auto base = co_await lower_expression_async(*expression.left);
            auto index = co_await lower_expression_async(*expression.right);
            if (base && index &&
                vector_type(hir_, current_.values[base->value].type)) {
                const auto& vector =
                    hir_.type(current_.values[base->value].type);
                const auto& index_value = current_.values[index->value];
                if (index_value.kind == ValueKind::ConstantInteger &&
                    (index_value.integer_high != 0 ||
                     index_value.integer >= vector.lanes)) {
                    diagnostics_.error(expression.right->location,
                                       "fixed-vector lane index is out of range");
                    failed_ = true;
                    break;
                }
                result = add_value(ValueKind::ExtractElement,
                                   *vector.element,
                                   expression.location);
                current_.values[result->value].operands = {*base, *index};
            } else if (base && index) {
                result = load_indexed(*base, *index,
                                      expression.location);
            }
        } else {
            if (expression.text == "&&" || expression.text == "||")
                result = co_await lower_logical_async(expression);
            else
                result = co_await lower_binary_async(expression);
        }
        break;
    case Expr::Kind::Conditional:
        result = co_await lower_conditional_async(expression);
        break;
    case Expr::Kind::Assign:
        result = co_await lower_assignment_async(expression);
        break;
    case Expr::Kind::Call:
        result = co_await lower_call_async(expression);
        break;
    case Expr::Kind::Character: {
        const auto value = decode_character_literal(expression.text);
        if (value) result = constant(UInt128{*value}, *hir_.builtin(BuiltinType::U32), expression.location);
        break;
    }
    case Expr::Kind::String:
        break;
    case Expr::Kind::AggregateInitializer:
        diagnostics_.error(
            expression.location,
            "an aggregate initializer is not a scalar expression");
        break;
    }
    if (!result) {
        failed_ = true;
        co_return std::nullopt;
    }
    // After a terminating operand, build the rest of the expression in
    // a detached block. Pruning removes it and its inputs to any joins
    // before verification, including conversions and short-circuit edges.
    if (!current_block_ && &expression != discarded_expression_ && !naked_)
        enter(new_block(expression.location));
    co_return destination ? std::optional<ValueId>(assignment_cast(*result, *destination,
                                                     expression.location))
                       : result;
}

std::optional<ValueId> ManagedLowerer::lower_expression(const Expr& expression,
                                        std::optional<hir::TypeId> destination) {
    return lower_expression_async(expression, destination).run();
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_binary_async(const Expr& expression) {
    const auto left_type = infer_type(*expression.left);
    const auto right_type = infer_type(*expression.right);
    if (!left_type || !right_type) co_return std::nullopt;
    const bool left_pointer = pointer_type(hir_, *left_type);
    const bool right_pointer = pointer_type(hir_, *right_type);
    // A null pointer constant, an integer zero or a cast of one to `void *`
    // whose proof source validation retained, compares as the other
    // operand's null pointer.
    const bool left_null = left_pointer && right_pointer && proven_null_pointer_cast(*expression.left);
    const bool right_null = left_pointer && right_pointer && proven_null_pointer_cast(*expression.right);
    if ((expression.text == "==" || expression.text == "!=") &&
        (left_pointer != right_pointer || left_null != right_null)) {
        const bool pointer_first = left_pointer != right_pointer ? left_pointer : right_null;
        const auto& null = pointer_first ? *expression.right : *expression.left;
        if (left_pointer != right_pointer &&
            (!integer_type(hir_, pointer_first ? *right_type : *left_type) || !null.evaluated_integer ||
             null.evaluated_integer->value != UInt128{})) {
            diagnostics_.error(null.location,
                "pointer/integer equality requires an integer constant zero");
            co_return std::nullopt;
        }
        const auto pointer_type_id = pointer_first ? *left_type : *right_type;
        const auto pointer = co_await lower_expression_async(pointer_first ? *expression.left : *expression.right,
                                               pointer_type_id);
        if (!pointer) co_return std::nullopt;
        const auto zero = null_pointer_constant(pointer_type_id, null.location);
        if (!zero) co_return std::nullopt;
        const auto result = add_value(ValueKind::Binary, *hir_.builtin(BuiltinType::Bool), expression.location);
        auto& value = current_.values[result.value];
        value.binary = expression.text == "==" ? BinaryOperation::Equal : BinaryOperation::NotEqual;
        value.operands = pointer_first ? std::vector<ValueId>{*pointer, *zero}
                                       : std::vector<ValueId>{*zero, *pointer};
        co_return result;
    }
    const bool addition = expression.text == "+";
    const bool subtraction = expression.text == "-";
    if ((addition || subtraction) &&
        (left_pointer || right_pointer)) {
        if (left_pointer && right_pointer) {
            // The pointees may differ in qualification, as for comparison.
            const auto left_pointee = hir_.type(*left_type).pointee;
            const auto right_pointee = hir_.type(*right_type).pointee;
            const bool same_pointee = left_pointee && right_pointee &&
                hir_.type(*left_type).address_space == hir_.type(*right_type).address_space &&
                hir_.type(*left_pointee).is_atomic == hir_.type(*right_pointee).is_atomic &&
                hir_.unqualified(*left_pointee) == hir_.unqualified(*right_pointee);
            if (!subtraction || !same_pointee) {
                diagnostics_.error(
                    expression.location,
                    "pointer subtraction requires matching pointer types");
                co_return std::nullopt;
            }
            const auto& pointer = hir_.type(*left_type);
            if (!pointer.pointee ||
                storage_size(hir_, *pointer.pointee, target_) == 0) {
                diagnostics_.error(
                    expression.location,
                    "pointer subtraction requires a complete pointed-to object type");
                co_return std::nullopt;
            }
            auto left = co_await lower_expression_async(*expression.left);
            auto right = co_await lower_expression_async(*expression.right);
            if (!left || !right) co_return std::nullopt;
            const auto iptr = *hir_.builtin(BuiltinType::Iptr);
            left = cast(*left, iptr, expression.left->location);
            right = cast(*right, iptr, expression.right->location);
            const auto bytes = add_value(ValueKind::Binary, iptr,
                                         expression.location);
            auto& difference = current_.values[bytes.value];
            difference.binary = BinaryOperation::Subtract;
            difference.operands = {*left, *right};
            // Both pointers address one array, so their byte difference
            // is an exact multiple of the element size: an arithmetic
            // shift divides by its power of two, and a multiplication by
            // the inverse of its odd part modulo the address width
            // divides by the rest.
            const auto element_size =
                storage_size(hir_, *pointer.pointee, target_);
            const auto shift =
                static_cast<unsigned>(std::countr_zero(element_size));
            const auto odd = element_size >> shift;
            auto quotient = bytes;
            if (shift != 0) {
                quotient = integer_binary(
                    BinaryOperation::ShiftRightArithmetic, iptr, quotient,
                    constant(UInt128{shift}, iptr, expression.location),
                    expression.location);
            }
            if (odd != 1) {
                const auto inverse = odd_inverse(odd);
                quotient = integer_binary(
                    BinaryOperation::Multiply, iptr, quotient,
                    constant(mask_to(UInt128{inverse}, hir_.address_bits), iptr,
                             expression.location),
                    expression.location);
            }
            co_return quotient;
        }

        const bool pointer_on_left = left_pointer;
        if ((!pointer_on_left && !addition) ||
            !integer_type(hir_, pointer_on_left ? *right_type
                                               : *left_type)) {
            diagnostics_.error(
                expression.location,
                "pointer arithmetic requires one pointer and one integer operand");
            co_return std::nullopt;
        }
        const auto pointer_type_id =
            pointer_on_left ? *left_type : *right_type;
        const auto& pointer = hir_.type(pointer_type_id);
        if (!pointer.pointee ||
            storage_size(hir_, *pointer.pointee, target_) == 0) {
            diagnostics_.error(
                expression.location,
                "pointer arithmetic requires a complete pointed-to object type");
            co_return std::nullopt;
        }
        auto base = co_await lower_expression_async(
            *(pointer_on_left ? expression.left : expression.right));
        auto index = co_await lower_expression_async(
            *(pointer_on_left ? expression.right : expression.left));
        if (!base || !index) co_return std::nullopt;
        const auto iptr = *hir_.builtin(BuiltinType::Iptr);
        index = cast(*index, iptr,
                     pointer_on_left ? expression.right->location
                                     : expression.left->location);
        if (subtraction) {
            const auto negated = add_value(ValueKind::Unary, iptr,
                                           expression.location);
            auto& unary = current_.values[negated.value];
            unary.unary = UnaryOperation::Negate;
            unary.operands.push_back(*index);
            index = negated;
        }
        co_return indexed_address(*base, *index, *pointer.pointee,
                               expression.location);
    }
    const bool shift = expression.text == "<<" || expression.text == ">>";
    const bool floating = floating_type(hir_, *left_type) ||
                          floating_type(hir_, *right_type) ||
                          vector_floating_type(hir_, *left_type) ||
                          vector_floating_type(hir_, *right_type);
    if (floating && shift) {
        co_return std::nullopt;
    }
    auto common = shift ? shift_type(*left_type, *right_type)
                        : common_type(*left_type, *right_type);
    if (!common) co_return std::nullopt;
    auto left = co_await lower_expression_async(*expression.left, *common);
    std::optional<ValueId> right;
    if (shift) right = co_await lower_expression_async(*expression.right);
    else right = co_await lower_expression_async(*expression.right, *common);
    if (!left || !right) co_return std::nullopt;
    const auto lanes = *common;
    if (const auto wide = division_type(expression.text, lanes)) {
        left = cast(*left, *wide, expression.location);
        right = cast(*right, *wide, expression.location);
        common = wide;
    }
    if (shift) {
        const auto right_promoted = promote(current_.values[right->value].type);
        if (!right_promoted) co_return std::nullopt;
        right = cast(*right, *right_promoted, expression.right->location);
        right = cast(*right, *common, expression.right->location);
    }
    const bool comparison = expression.text == "==" || expression.text == "!=" ||
                            expression.text == "<" || expression.text == "<=" ||
                            expression.text == ">" || expression.text == ">=";
    const bool pointer = pointer_type(hir_, *left_type) ||
                         pointer_type(hir_, *right_type);
    if (pointer &&
        (!pointer_type(hir_, *left_type) ||
         !pointer_type(hir_, *right_type) ||
         !comparison)) {
        co_return std::nullopt;
    }
    if (floating && expression.text == "%") {
        diagnostics_.error(
            expression.location,
            "floating remainder has no runtime-free lowering on this target");
        co_return std::nullopt;
    }
    if (floating && expression.text != "+" && expression.text != "-" &&
        expression.text != "*" && expression.text != "/" && !comparison) {
        co_return std::nullopt;
    }
    if ((expression.text == "==" || expression.text == "!=") && integer_type(hir_, *common) &&
        options_.tree_ccp) {
        const auto fold_ordered_comparison = [&](hir::TypeId source_type, ValueId& loaded, ValueId& other) {
            if (!reverses_bytes(source_type)) return;
            const auto original = unswapped(loaded);
            const auto& literal = current_.values[bitwise_origin(other).value];
            if (!original || literal.kind != ValueKind::ConstantInteger) return;
            const auto bits = type_bits(hir_, *common);
            const auto native = byte_swap({literal.integer, literal.integer_high}, bits);
            loaded = value_view(*original, *common, expression.location);
            other = constant(native, *common, expression.location);
        };
        fold_ordered_comparison(*left_type, *left, *right);
        fold_ordered_comparison(*right_type, *right, *left);
    }
    const auto result_type = comparison && vector_type(hir_, *common)
                                 ? *vector_mask_type(*common)
                             : comparison
                                 ? *hir_.builtin(BuiltinType::Bool)
                                 : *common;
    const auto result = add_value(ValueKind::Binary, result_type, expression.location);
    auto& value = current_.values[result.value];
    value.operands = {*left, *right};
    const bool sign = signed_type(hir_, *common);
    if (expression.text == "+") value.binary = BinaryOperation::Add;
    else if (expression.text == "-") value.binary = BinaryOperation::Subtract;
    else if (expression.text == "*") value.binary = BinaryOperation::Multiply;
    else if (expression.text == "/") value.binary = floating ? BinaryOperation::SignedDivide
                                                                : sign ? BinaryOperation::SignedDivide
                                                                       : BinaryOperation::UnsignedDivide;
    else if (expression.text == "%") value.binary = sign ? BinaryOperation::SignedRemainder
                                                           : BinaryOperation::UnsignedRemainder;
    else if (expression.text == "&") value.binary = BinaryOperation::BitAnd;
    else if (expression.text == "|") value.binary = BinaryOperation::BitOr;
    else if (expression.text == "^") value.binary = BinaryOperation::BitXor;
    else if (expression.text == "<<") value.binary = BinaryOperation::ShiftLeft;
    else if (expression.text == ">>") value.binary = sign
        ? BinaryOperation::ShiftRightArithmetic : BinaryOperation::ShiftRightLogical;
    else if (expression.text == "==") value.binary = BinaryOperation::Equal;
    else if (expression.text == "!=") value.binary = BinaryOperation::NotEqual;
    else if (expression.text == "<") value.binary = sign || floating
        ? BinaryOperation::SignedLess : BinaryOperation::UnsignedLess;
    else if (expression.text == "<=") value.binary = sign || floating
        ? BinaryOperation::SignedLessEqual : BinaryOperation::UnsignedLessEqual;
    else if (expression.text == ">") value.binary = sign || floating
        ? BinaryOperation::SignedGreater : BinaryOperation::UnsignedGreater;
    else if (expression.text == ">=") value.binary = sign || floating
        ? BinaryOperation::SignedGreaterEqual : BinaryOperation::UnsignedGreaterEqual;
    else co_return std::nullopt;
    co_return *common == lanes ? result : cast(result, lanes, expression.location);
}

std::optional<ValueId> ManagedLowerer::lower_binary(const Expr& expression) {
    return lower_binary_async(expression).run();
}

// Keep already available SSA operands. Lowering the expression itself
// could execute a load, division or floating operation at the marker.
ValueId ManagedLowerer::record_assumption(const Expr& expression, SourceLocation location) {
    if (expression.kind == Expr::Kind::Parenthesized && expression.left)
        return record_assumption(*expression.left, location);
    if (expression.kind == Expr::Kind::Binary && expression.text == "&&") {
        (void)record_assumption(*expression.left, location);
        return record_assumption(*expression.right, location);
    }
    const auto id = add_effectful(ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void), location);
    auto& fact = current_.values[id.value];
    fact.intrinsic = IntrinsicOperation::Assume;
    if (expression.kind != Expr::Kind::Binary) return id;
    const auto name = [&](const Expr& e) -> std::optional<ValueId> {
        const auto key = local_name(e);
        if (!key) return std::nullopt;
        if (const auto* local = find_local(*key)) {
            const auto& slot = current_.slots[local->slot.value];
            if (!integer_type(hir_, local->type) || !promotable_scalar_slot(slot, hir_) ||
                local->dynamic_address || reverses_bytes(local->type) || !current_block_)
                return std::nullopt;
            // A nearby direct store already has the scalar SSA value.
            // Stop at any other effect that could change the cell.
            const auto& values = block(*current_block_).values;
            unsigned scanned = 0;
            for (auto it = values.rbegin(); it != values.rend() && scanned++ < 32; ++it) {
                const auto& v = current_.values[it->value];
                if (v.kind == ValueKind::Store && v.slot == local->slot &&
                    v.operands.size() == 1) return v.operands.front();
                if (v.effect_input && !(v.kind == ValueKind::Intrinsic &&
                                        v.intrinsic == IntrinsicOperation::Assume)) break;
            }
            return std::nullopt;
        }
        const auto it = parameter_values_.find(*key);
        if (it == parameter_values_.end() || !integer_type(hir_, current_.values[it->second.value].type))
            return std::nullopt;
        return it->second;
    };
    auto left = name(*expression.left);
    auto right = name(*expression.right);
    const bool reversed = !left && right;
    if (reversed) std::swap(left, right);
    if (!left) return id;
    const auto type = current_.values[left->value].type;
    const auto& other = reversed ? *expression.left : *expression.right;
    const Expr* operand = &other;
    while (operand->kind == Expr::Kind::Parenthesized) operand = operand->left.get();
    // For two operands the immediate is an offset on the RHS, in the
    // common operand width. No arithmetic is emitted at the marker.
    const bool offset = !right && operand->kind == Expr::Kind::Binary &&
                        (operand->text == "+" || operand->text == "-");
    if (offset) right = name(*operand->left);
    const auto rhs_type = infer_type(other);
    if (!rhs_type || !integer_type(hir_, *rhs_type)) return id;
    const auto common = common_type(type, *rhs_type);
    if (!common) return id;
    const auto bits = type_bits(hir_, type);
    const auto width = type_bits(hir_, *common);
    const bool sign = width == bits ? signed_type(hir_, *common) : signed_type(hir_, type);
    if (width > bits && sign && !signed_type(hir_, *common)) return id;
    using B = BinaryOperation;
    const auto op = expression.text;
    if (op == "==") fact.binary = B::Equal;
    else if (op == "!=") fact.binary = B::NotEqual;
    else if (op == (reversed ? ">" : "<")) fact.binary = sign ? B::SignedLess : B::UnsignedLess;
    else if (op == (reversed ? ">=" : "<=")) fact.binary = sign ? B::SignedLessEqual : B::UnsignedLessEqual;
    else if (op == (reversed ? "<" : ">")) fact.binary = sign ? B::SignedGreater : B::UnsignedGreater;
    else if (op == (reversed ? "<=" : ">=")) fact.binary = sign ? B::SignedGreaterEqual : B::UnsignedGreaterEqual;
    else return id;
    if (right) {
        if (type_bits(hir_, current_.values[right->value].type) != bits ||
            type_bits(hir_, *rhs_type) != bits ||
            (width != bits && signed_type(hir_, *rhs_type) != sign)) return id;
        if (offset) {
            const auto c = patch_initial(*operand->right, hir_.address_bits);
            if (!c || bits > 64 || width != bits ||
                fact.binary == B::Equal || fact.binary == B::NotEqual) return id;
            const auto amount = convert_integer(c->value,
                {builtin_bits(c->type, hir_.address_bits), builtin_signed(c->type)},
                {width, sign}).low;
            fact.integer = operand->text == "+" ? amount : 0 - amount;
        }
        fact.operands = {*left, *right};
    } else if (const auto literal = patch_initial(other, hir_.address_bits)) {
        const IntegerType promoted{width, signed_type(hir_, *common)};
        const IntegerType source{bits, sign};
        const auto limit = convert_integer(literal->value,
            {builtin_bits(literal->type, hir_.address_bits), builtin_signed(literal->type)}, promoted);
        const auto narrow = convert_integer(limit, promoted, source);
        if (convert_integer(narrow, source, promoted) == limit) {
            fact.operands = {*left};
            fact.integer = narrow.low;
            fact.integer_high = narrow.high;
        }
    }
    return id;
}

std::optional<BinaryOperation> ManagedLowerer::compound_operation(
    std::string_view spelling, hir::TypeId type,
    SourceLocation location) {
    const bool floating = floating_type(hir_, type) ||
                          vector_floating_type(hir_, type);
    const bool sign = signed_type(hir_, type);
    if (spelling == "+=") return BinaryOperation::Add;
    if (spelling == "-=") return BinaryOperation::Subtract;
    if (spelling == "*=") return BinaryOperation::Multiply;
    if (spelling == "/=") {
        return floating || sign ? BinaryOperation::SignedDivide
                                : BinaryOperation::UnsignedDivide;
    }
    if (spelling == "%=") {
        if (floating) {
            diagnostics_.error(
                location,
                "floating remainder has no runtime-free lowering on this target");
            return std::nullopt;
        }
        return sign ? BinaryOperation::SignedRemainder
                    : BinaryOperation::UnsignedRemainder;
    }
    if (spelling == "&=") {
        return floating ? std::nullopt
                        : std::optional<BinaryOperation>(
                              BinaryOperation::BitAnd);
    }
    if (spelling == "^=") {
        return floating ? std::nullopt
                        : std::optional<BinaryOperation>(
                              BinaryOperation::BitXor);
    }
    if (spelling == "|=") {
        return floating ? std::nullopt
                        : std::optional<BinaryOperation>(
                              BinaryOperation::BitOr);
    }
    if (spelling == "<<=") {
        return floating ? std::nullopt
                        : std::optional<BinaryOperation>(
                              BinaryOperation::ShiftLeft);
    }
    if (spelling == ">>=") {
        return floating
                   ? std::nullopt
                   : std::optional<BinaryOperation>(
                         sign ? BinaryOperation::ShiftRightArithmetic
                              : BinaryOperation::ShiftRightLogical);
    }
    return std::nullopt;
}

// Lanes narrower than `i32` divide in it, where the quotient of the
// least value and -1 exists, and keep the low bits of the result.
std::optional<hir::TypeId> ManagedLowerer::division_type(std::string_view operation, hir::TypeId common) {
    const auto& shape = hir_.type(common);
    if ((operation != "/" && operation != "%") || !vector_integer_type(hir_, common) ||
        type_bits(hir_, *shape.element) >= 32) return std::nullopt;
    return hir_.vector_of(*hir_.builtin(BuiltinType::I32), shape.lanes, shape.scalable);
}

std::optional<ValueId> ManagedLowerer::compound_value(std::string_view spelling,
                                       ValueId left, ValueId right,
                                       hir::TypeId destination,
                                       SourceLocation location) {
    const auto left_type = current_.values[left.value].type;
    const auto right_type = current_.values[right.value].type;
    const bool shift = spelling == "<<=" || spelling == ">>=";
    if (shift && (!integer_type(hir_, right_type) &&
                  !vector_integer_type(hir_, right_type))) return std::nullopt;
    auto common = shift ? promote(left_type)
                        : common_type(left_type, right_type);
    if (!common) return std::nullopt;
    if (const auto wide = division_type(spelling.substr(0, spelling.size() - 1), *common)) {
        left = cast(left, *common, location);
        right = cast(right, *common, location);
        common = wide;
    }
    const auto operation = compound_operation(spelling, *common, location);
    if (!operation) return std::nullopt;
    left = cast(left, *common, location);
    if (shift) {
        const auto promoted = promote(right_type);
        if (!promoted) return std::nullopt;
        right = cast(right, *promoted, location);
    }
    right = cast(right, *common, location);
    const auto result = add_value(ValueKind::Binary, *common, location);
    current_.values[result.value].operands = {left, right};
    current_.values[result.value].binary = *operation;
    return assignment_cast(result, destination, location);
}

ValueId ManagedLowerer::unit_value(hir::TypeId type, SourceLocation location) {
    const auto& value = hir_.type(type);
    if (value.kind == hir::Type::Kind::Builtin &&
        value.builtin == BuiltinType::F32) {
        return floating_constant(0x3f800000U, type, 0, location);
    }
    if (value.kind == hir::Type::Kind::Builtin &&
        (value.builtin == BuiltinType::F64 ||
         value.builtin == BuiltinType::Fptr)) {
        return floating_constant(0x3ff0000000000000ULL, type, 0,
                                 location);
    }
    if (value.kind == hir::Type::Kind::Builtin &&
        value.builtin == BuiltinType::F80) {
        return floating_constant(0x8000000000000000ULL, type,
                                 0x3fffU, location);
    }
    if (value.kind == hir::Type::Kind::Builtin &&
        value.builtin == BuiltinType::F128) {
        return floating_constant(0, type,
                                 0x3fff000000000000ULL, location);
    }
    return constant(1, type, location);
}

std::optional<ValueId> ManagedLowerer::pointer_offset(ValueId base,
                                      hir::TypeId pointer_type_id,
                                      ValueId index, bool addition,
                                      SourceLocation location) {
    const auto& pointer = hir_.type(pointer_type_id);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee ||
        storage_size(hir_, *pointer.pointee, target_) == 0 ||
        !integer_type(hir_, current_.values[index.value].type)) {
        diagnostics_.error(
            location,
            "pointer arithmetic requires an integer offset and a complete pointed-to object type");
        return std::nullopt;
    }
    const auto iptr = *hir_.builtin(BuiltinType::Iptr);
    index = cast(index, iptr, location);
    if (!addition) {
        const auto negated = add_value(ValueKind::Unary, iptr, location);
        auto& unary = current_.values[negated.value];
        unary.unary = UnaryOperation::Negate;
        unary.operands.push_back(index);
        index = negated;
    }
    return indexed_address(base, index, *pointer.pointee, location);
}

template<class Compute>
std::optional<ValueId> ManagedLowerer::atomic_cas_update(const AtomicLvalue& lvalue, hir::TypeId type,
                                         MemoryOrder order, SourceLocation location,
                                         bool return_old, Compute compute) {
    const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
    current_.slots.push_back({slot, location, type,
        "$atomic.expected." + std::to_string(slot.value), std::nullopt,
        false, true, false, storage_alignment(hir_, type, target_), std::nullopt});
    const LocalBinding expected{slot, type, std::nullopt, std::nullopt};
    (void)lifetime(ValueKind::LifetimeStart, slot, location);
    const auto failure = order == MemoryOrder::SeqCst ? order : MemoryOrder::Relaxed;
    const auto initial = atomic_operation(
        AtomicOperation::Load, type, {lvalue.address}, failure, location,
        MemoryOrder::SeqCst, lvalue.is_volatile);
    (void)store_slot(expected, initial, location);
    const auto expected_address = slot_address(expected, location);
    const auto loop = new_block(location);
    const auto end = new_block(location);
    terminate(TerminatorKind::Branch, location, std::nullopt, {loop});
    enter(loop);
    const auto old = load_slot(expected, location);
    const auto updated = compute(old);
    if (!updated) return std::nullopt;
    const auto success = atomic_operation(
        AtomicOperation::CompareExchange, *hir_.builtin(BuiltinType::Bool),
        {lvalue.address, expected_address, *updated}, order,
        location, failure, lvalue.is_volatile);
    terminate(TerminatorKind::ConditionalBranch, location, success, {end, loop});
    enter(end);
    (void)lifetime(ValueKind::LifetimeEnd, slot, location);
    return return_old ? old : *updated;
}

std::optional<ValueId> ManagedLowerer::atomic_update(
    const AtomicLvalue& lvalue, ValueId right, std::string_view spelling,
    SourceLocation location, bool return_old) {
    const auto type = hir_.unqualified(lvalue.object_type);
    if (!integer_type(hir_, type) && !floating_type(hir_, type)) {
        diagnostics_.error(
            location,
            "atomic compound operations require an integer or floating object");
        return std::nullopt;
    }

    const auto right_type = current_.values[right.value].type;
    if ((spelling == "<<=" || spelling == ">>=") &&
        !integer_type(hir_, right_type)) return std::nullopt;
    const auto common = spelling == "<<=" || spelling == ">>="
                            ? promote(type) : common_type(type, right_type);
    if (!common) return std::nullopt;
    const auto operation = compound_operation(spelling, *common, location);
    if (!operation) return std::nullopt;
    if (reverses_bytes(type) || floating_type(hir_, type) ||
        type_bits(hir_, type) > current_.processor(subtarget_).integer_register_bits() ||
        !representation_compatible(hir_, type, *common)) {
        // Arithmetic that the target cannot do in a primitive update runs
        // in a CAS loop. The address and RHS are captured once.
        return atomic_cas_update(lvalue, type, MemoryOrder::SeqCst, location,
                                 return_old, [&](ValueId old) {
            return compound_value(spelling, old, right, type, location);
        });
    }

    right = assignment_cast(right, type, location);

    AtomicOperation atomic = AtomicOperation::FetchUpdate;
    if (integer_type(hir_, type)) {
        if (*operation == BinaryOperation::Add) {
            atomic = AtomicOperation::FetchAdd;
        } else if (*operation == BinaryOperation::Subtract) {
            atomic = AtomicOperation::FetchSub;
        } else if (*operation == BinaryOperation::BitAnd) {
            atomic = AtomicOperation::FetchAnd;
        } else if (*operation == BinaryOperation::BitXor) {
            atomic = AtomicOperation::FetchXor;
        } else if (*operation == BinaryOperation::BitOr) {
            atomic = AtomicOperation::FetchOr;
        }
    }
    const auto old = atomic_operation(
        atomic, type, {lvalue.address, right}, MemoryOrder::SeqCst,
        location, MemoryOrder::SeqCst, lvalue.is_volatile);
    current_.values[old.value].binary = *operation;
    if (return_old) return old;

    const auto updated = add_value(ValueKind::Binary, type, location);
    auto& binary = current_.values[updated.value];
    binary.binary = *operation;
    binary.operands = {old, right};
    return updated;
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_atomic_assignment_async(
    const Expr& expression, hir::TypeId object_type) {
    const auto value_type = hir_.unqualified(object_type);
    if (expression.text == "=") {
        auto lvalue = co_await lower_atomic_lvalue_async(*expression.left);
        auto source = co_await lower_expression_async(*expression.right, value_type);
        if (!lvalue || !source) co_return std::nullopt;
        (void)atomic_operation(
            AtomicOperation::Store, *hir_.builtin(BuiltinType::Void),
            {lvalue->address, *source}, MemoryOrder::SeqCst,
            expression.location, MemoryOrder::SeqCst,
            lvalue->is_volatile);
        co_return source;
    }
    if (!integer_type(hir_, value_type) &&
        !floating_type(hir_, value_type)) {
        diagnostics_.error(
            expression.location,
            "atomic compound operations require an integer or floating object");
        co_return std::nullopt;
    }
    auto lvalue = co_await lower_atomic_lvalue_async(*expression.left);
    if (!lvalue) co_return std::nullopt;
    auto right = co_await lower_expression_async(*expression.right);
    if (!right) co_return std::nullopt;
    co_return atomic_update(*lvalue, *right, expression.text,
                         expression.location);
}

std::optional<ValueId> ManagedLowerer::lower_atomic_assignment(
    const Expr& expression, hir::TypeId object_type) {
    return lower_atomic_assignment_async(expression, object_type).run();
}

// Whether evaluating `expression` may access memory other than locals
// whose address no one takes, or names `local`.
bool ManagedLowerer::accesses_memory(const Expr& expression, const std::optional<NameKey>& local) const {
    const auto any = [&](const Expr* operand) {
        return operand && accesses_memory(*operand, local);
    };
    switch (expression.kind) {
    case Expr::Kind::Integer:
    case Expr::Kind::Floating:
    case Expr::Kind::String:
    case Expr::Kind::Character:
    case Expr::Kind::Offsetof:
    case Expr::Kind::Address:
    case Expr::Kind::VoidValue:
        return false;
    case Expr::Kind::Name: {
        const auto key = name_key(expression);
        if (local && key == *local) return true;
        if (const auto* found = find_local(key)) {
            const auto& slot = current_.slots[found->slot.value];
            return found->dynamic_address || slot.address_taken || slot.is_volatile;
        }
        return !parameter_values_.contains(key) && !resolve_function(expression) &&
               !resolve_label(expression);
    }
    case Expr::Kind::Parenthesized:
    case Expr::Kind::Cast:
    case Expr::Kind::Sizeof:
    case Expr::Kind::Alignof:
    case Expr::Kind::CompoundLiteral:
        return any(expression.left.get());
    case Expr::Kind::Unary:
        return (expression.text != "-" && expression.text != "+" &&
                expression.text != "~" && expression.text != "!") ||
               any(expression.left.get());
    case Expr::Kind::Binary:
        if (expression.text == "pointer_member" || expression.text == "index") return true;
        if (expression.text == "member") return any(expression.left.get());
        return any(expression.left.get()) || any(expression.right.get());
    case Expr::Kind::Conditional:
        return any(expression.left.get()) || any(expression.right.get()) ||
               any(expression.third.get());
    case Expr::Kind::AggregateInitializer:
        for (const auto& entry : expression.initializer_entries) {
            if (any(entry.value.get())) return true;
            for (const auto& designator : entry.designators)
                if (any(designator.index.get())) return true;
        }
        return false;
    default:
        return true;
    }
}

// The brace list of a compound literal of `type` that can initialize an
// object of that type in place.
const Expr* ManagedLowerer::literal_initializer(const Expr& expression, hir::TypeId type,
                                hir::TypeId* resolved_type) {
    const auto* literal = &expression;
    while (literal->kind == Expr::Kind::Parenthesized && literal->left)
        literal = literal->left.get();
    if (literal->kind != Expr::Kind::CompoundLiteral || !literal->type || !literal->left ||
        literal->left->kind != Expr::Kind::AggregateInitializer) return nullptr;
    const auto literal_type = hir_.intern_type(literal->type);
    const auto& object = hir_.type(type);
    if ((object.kind != hir::Type::Kind::Record && object.kind != hir::Type::Kind::Array) ||
        !managed_object_type(hir_, type) ||
        !unqualified_representation_compatible(hir_, literal_type, type) ||
        hir::layout_size(hir_, literal_type, target_) != hir::layout_size(hir_, type, target_))
        return nullptr;
    if (resolved_type) *resolved_type = literal_type;
    const auto* value = initializer::unbrace(*literal->left, hir_, literal_type).value;
    return !value || value == literal->left.get() ? literal->left.get() : nullptr;
}

// `destination = (T){ entries }` that initializes the destination in
// place: the entries cannot see the destination, so evaluating them
// first, as the assignment does, changes nothing. A result that a use
// reads is loaded back.
std::optional<std::optional<ValueId>> ManagedLowerer::lower_literal_assignment(const Expr& expression) {
    if (expression.text != "=" || !expression.left || !expression.right) return std::nullopt;
    const Expr* target = expression.left.get();
    while (target->kind == Expr::Kind::Parenthesized && target->left) target = target->left.get();
    const auto type = designator_type(*target);
    if (!type) return std::nullopt;
    hir::TypeId literal_type;
    const auto* initializer = literal_initializer(*expression.right, *type, &literal_type);
    const auto& object = hir_.type(*type);
    if (!initializer || object.is_volatile || object.is_const || object.is_atomic ||
        object.kind != hir::Type::Kind::Record) return std::nullopt;
    // A local whose address no one takes is out of reach of everything
    // but its name.
    std::optional<NameKey> local;
    if (const auto name = local_name(*target)) {
        if (const auto* found = find_local(*name);
            found && !found->dynamic_address &&
            !current_.slots[found->slot.value].address_taken)
            local = *name;
    }
    // Entries that read memory, the destination's included, are all
    // evaluated before the first store; an entry that copies an object
    // reads it as it stores, so such a literal is built first.
    const bool reads = local ? accesses_memory(*initializer, local)
                             : accesses_memory(*initializer, std::nullopt);
    auto plan = initializer::build(*initializer, *type, hir_, target_, diagnostics_);
    const auto whole = std::ranges::find_if(plan.items, &initializer::Item::whole);
    const bool copies = reads && plan.valid && whole != plan.items.end();
    // A single leading value can be streamed after the other entries
    // have been evaluated, provided those entries cannot change it.
    // Copy regions must be ordered and must not need to merge bits.
    if (copies && (hir_.type(literal_type).is_volatile || hir_.type(literal_type).is_atomic ||
        whole != plan.items.begin() || whole->replaced || vector_type(hir_, whole->type) ||
        std::ranges::any_of(whole->regions, [](const auto& region) {
            return region.mask || region.count != 1;
        }) ||
        std::ranges::any_of(std::span(plan.items).subspan(1), [&](const auto& item) {
            return item.whole || item.bit_width || !item.expression ||
                accesses_memory(*item.expression, local);
        }))) return std::nullopt;
    const auto designator = lower_designator_address(*target);
    if (!designator || designator->bit_field) return std::nullopt;
    if (!plan.valid) {
        failed_ = true;
        return std::optional<ValueId>{};
    }
    const auto size = hir::layout_size(hir_, *type, target_);
    if (!size || *size == 0) return std::nullopt;
    const auto byte = *hir_.builtin(BuiltinType::U8);
    const auto alignment =
        designator->alignment ? designator->alignment : storage_alignment(hir_, *type, target_);
    std::optional<DesignatorAddress> source;
    bool backwards = false;
    if (copies) {
        source = lower_designator_address(*whole->expression, ObjectAccess::Value);
        if (!source) return std::optional<ValueId>{};
        const AccessAnalysis analysis(current_, hir_, target_);
        const auto from = analysis.decompose(source->address);
        const auto to = analysis.decompose(designator->address);
        const bool distinct = to.base != MemoryAddress::Base::Value &&
                              from.base != MemoryAddress::Base::Value &&
                              (to.base != from.base || to.id != from.id);
        const auto from_offset = constant_address_offset(current_, hir_, target_, source->address);
        const auto to_offset = constant_address_offset(current_, hir_, target_, designator->address);
        const auto source_size = hir::layout_size(hir_, whole->type, target_).value_or(*size);
        // An ascending copy only overlaps harmfully when its destination
        // starts inside the source, after its first byte.
        const auto order = from_offset && to_offset
            ? mask_to(subtract(add(to_offset->second, UInt128{whole->offset}), from_offset->second),
                      hir_.address_bits) : UInt128{};
        const bool same_base = from_offset && to_offset && from_offset->first == to_offset->first;
        backwards = same_base && order != UInt128{} && order < UInt128{source_size};
        if ((!distinct && !same_base) || hir_.type(source->type).is_volatile) {
            const auto temporary = compound_storage(literal_type, expression.right->location, false);
            const auto address = slot_address(temporary, initializer->location);
            const auto bytes = cast(address, hir_.pointer_to(byte), initializer->location);
            const auto folded = store_initializer_image(bytes, *size, slot_alignment(temporary),
                                                        plan, initializer->location);
            if (!initialize_aggregate_items(bytes, byte, false, plan, folded, source))
                return std::optional<ValueId>{};
            const auto value = load_pointer(slot_address(temporary, expression.right->location),
                                            expression.right->location,
                                            storage_alignment(hir_, literal_type, target_));
            if (!value || !store_pointer(designator->address, *value, expression.location, alignment,
                                         accessed_record(*designator)))
                return std::optional<ValueId>{};
            return value;
        }
        for (auto& item : plan.items)
            item.alignment = std::min(item.alignment, alignment);
    }
    const auto base = cast(designator->address, hir_.pointer_to(byte), expression.location);
    if (reads) {
        if (!initialize_after_entries(base, byte, *size, alignment, plan, expression.location,
                                      source, backwards))
            return std::optional<ValueId>{};
    } else {
        const auto folded = store_initializer_image(base, *size, alignment, plan,
                                                    expression.location);
        if (!initialize_aggregate_items(base, byte, false, plan, folded))
            return std::optional<ValueId>{};
    }
    if (&expression == discarded_expression_)
        return std::optional<ValueId>{add_value(ValueKind::VoidValue, *hir_.builtin(BuiltinType::Void),
                                                expression.location)};
    return std::optional<ValueId>{
        load_pointer(designator->address, expression.location, designator->alignment)};
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_assignment_async(const Expr& expression) {
    if (auto direct = lower_literal_assignment(expression)) co_return *direct;
    const Expr* target = expression.left.get();
    while (target && target->kind == Expr::Kind::Parenthesized &&
           target->left) target = target->left.get();
    if (!target) co_return std::nullopt;
    if (const auto* node = vector_lane_expression(*target)) {
        const auto lane = co_await lower_vector_lane_async(*node);
        if (!lane || hir_.type(lane->element_type).is_const) co_return std::nullopt;
        std::optional<ValueId> old;
        if (expression.text != "=") {
            old = load_vector_lane(*lane, expression.location);
            if (!old) co_return std::nullopt;
        }
        auto source = co_await lower_expression_async(*expression.right);
        if (!source) co_return std::nullopt;
        if (old) source = compound_value(expression.text, *old, *source,
                                         lane->element_type, expression.location);
        co_return source ? store_vector_lane(*lane, *source, expression.location)
                      : std::nullopt;
    }
    const auto object_type = designator_type(*target);
    if (object_type && atomic_object_type(hir_, *object_type)) {
        co_return co_await lower_atomic_assignment_async(expression, *object_type);
    }
    if (target->kind == Expr::Kind::Binary &&
        (target->text == "member" ||
         target->text == "pointer_member" ||
         target->text == "index")) {
        std::optional<DesignatorAddress> designator;
        const auto aggregate_type = target->text == "index" &&
                                            target->left
                                        ? infer_type(
                                              *target->left)
                                        : std::nullopt;
        if (!aggregate_type ||
            !vector_type(hir_, *aggregate_type)) {
            designator =
                co_await lower_designator_address_async(*target);
        }
        if (designator) {
            if (hir_.type(designator->type).is_const) {
                diagnostics_.error(expression.location, "cannot write a const subobject");
                failed_ = true;
                co_return std::nullopt;
            }
            if (!managed_value_type(hir_, designator->type)) {
                co_return std::nullopt;
            }
        if (expression.text == "=") {
            auto source = co_await lower_expression_async(*expression.right,
                                           designator->type);
            if (!source) {
                co_return std::nullopt;
            }
            if (designator->bit_field) {
                co_return store_bit_field(*designator, *source,
                                       expression.location);
            }
            if (!store_pointer(designator->address, *source,
                               expression.location,
                               designator->alignment,
                               accessed_record(*designator))) {
                co_return std::nullopt;
            }
            co_return source;
        }
        std::optional<ValueId> left;
        if (designator->bit_field) {
            const auto loaded = load_bit_field(*designator,
                                               expression.location);
            if (loaded) {
                left = loaded->value;
            }
        } else {
            left = load_pointer(designator->address,
                                expression.location,
                                designator->alignment,
                                accessed_record(*designator));
        }
        if (left && pointer_type(hir_, designator->type)) {
            if (expression.text != "+=" && expression.text != "-=") {
                co_return std::nullopt;
            }
            auto right = co_await lower_expression_async(*expression.right);
            if (!right) co_return std::nullopt;
            const auto result = pointer_offset(
                *left, designator->type, *right,
                expression.text == "+=", expression.location);
            if (!result ||
                !store_pointer(designator->address, *result,
                               expression.location,
                               designator->alignment,
                               accessed_record(*designator))) {
                co_return std::nullopt;
            }
            co_return result;
        }
        const auto right = co_await lower_expression_async(*expression.right);
        if (!left || !right) co_return std::nullopt;
        const auto result = compound_value(expression.text, *left, *right,
                                            designator->type, expression.location);
        if (!result) co_return std::nullopt;
        const auto stored = designator->bit_field
                                ? store_bit_field(
                                      *designator, *result,
                                      expression.location)
                                : store_pointer(
                                      designator->address, *result,
                                      expression.location,
                                      designator->alignment,
                                      accessed_record(*designator));
        if (!stored) {
            co_return std::nullopt;
        }
        co_return designator->bit_field ? stored : result;
        }
    }
    if (target->kind == Expr::Kind::Binary &&
        target->text == "index" &&
        target->left && target->right) {
        const auto element_type = designator_type(*target);
        if (element_type && managed_value_type(hir_, *element_type) &&
            !hir_.type(*element_type).is_const) {
            auto base = co_await lower_expression_async(*target->left);
            auto index = co_await lower_expression_async(*target->right);
            if (!base || !index ||
                !integer_type(hir_, current_.values[index->value].type)) {
                co_return std::nullopt;
            }
            const auto address = indexed_address(
                *base, *index, *element_type, expression.location);
            if (expression.text == "=") {
                auto source = co_await lower_expression_async(*expression.right,
                                               *element_type);
                if (!source ||
                    !store_pointer(address, *source,
                                   expression.location)) {
                    co_return std::nullopt;
                }
                co_return source;
            }
            auto left = load_pointer(address, expression.location);
            if (left && pointer_type(hir_, *element_type)) {
                if (expression.text != "+=" &&
                    expression.text != "-=") {
                    co_return std::nullopt;
                }
                auto right = co_await lower_expression_async(*expression.right);
                if (!right) co_return std::nullopt;
                const auto pointer_result = pointer_offset(
                    *left, *element_type, *right,
                    expression.text == "+=", expression.location);
                if (!pointer_result ||
                    !store_pointer(address, *pointer_result,
                                   expression.location)) {
                    co_return std::nullopt;
                }
                co_return pointer_result;
            }
            const auto right = co_await lower_expression_async(*expression.right);
            if (!left || !right) co_return std::nullopt;
            const auto result = compound_value(expression.text, *left, *right,
                                                *element_type, expression.location);
            if (!result || !store_pointer(address, *result, expression.location)) {
                co_return std::nullopt;
            }
            co_return result;
        }
    }
    if (target->kind == Expr::Kind::Unary &&
        target->text == "*" && target->left) {
        auto address = co_await lower_expression_async(*target->left);
        const auto type = infer_type(*target);
        if (!address || !type) co_return std::nullopt;
        if (expression.text == "=") {
            auto source = co_await lower_expression_async(*expression.right, *type);
            if (!source ||
                !store_pointer(*address, *source, expression.location)) {
                co_return std::nullopt;
            }
            co_return source;
        }
        auto left = load_pointer(*address, expression.location);
        if (left && pointer_type(hir_, *type)) {
            if (expression.text != "+=" && expression.text != "-=") {
                co_return std::nullopt;
            }
            auto right = co_await lower_expression_async(*expression.right);
            if (!right) co_return std::nullopt;
            const auto result = pointer_offset(
                *left, *type, *right, expression.text == "+=",
                expression.location);
            if (!result ||
                !store_pointer(*address, *result,
                               expression.location)) {
                co_return std::nullopt;
            }
            co_return result;
        }
        const auto right = co_await lower_expression_async(*expression.right);
        if (!left || !right) co_return std::nullopt;
        const auto result = compound_value(expression.text, *left, *right,
                                            *type, expression.location);
        if (!result || !store_pointer(*address, *result, expression.location)) {
            co_return std::nullopt;
        }
        co_return result;
    }
    const auto name = local_name(*target);
    const auto* found = name ? find_local(*name) : nullptr;
    const auto* object = found || !name ? nullptr : resolve_object(*target);
    if (found && (found->dynamic_address ||
                  array_type(hir_, found->type))) {
        co_return std::nullopt;
    }
    if (!found && (!object || !global_scalar(*object) ||
                   hir_.type(object->type).is_const)) {
        co_return std::nullopt;
    }
    const auto type = found ? found->type : object->type;
    ValueId result;
    if (expression.text == "=") {
        auto source = co_await lower_expression_async(*expression.right, type);
        if (!source) co_return std::nullopt;
        result = *source;
    } else {
        const auto left = found ? load_slot(*found, expression.location)
                                : load_global(*object, expression.location);
        if (pointer_type(hir_, type)) {
            if (expression.text != "+=" && expression.text != "-=") {
                co_return std::nullopt;
            }
            auto right = co_await lower_expression_async(*expression.right);
            if (!right) co_return std::nullopt;
            const auto updated = pointer_offset(
                left, type, *right, expression.text == "+=",
                expression.location);
            if (!updated) co_return std::nullopt;
            result = *updated;
            if (found) {
                (void)store_slot(*found, result, expression.location);
            } else {
                (void)store_global(*object, result,
                                   expression.location);
            }
            co_return result;
        }
        auto right = co_await lower_expression_async(*expression.right);
        if (!right) co_return std::nullopt;
        const auto updated = compound_value(expression.text, left, *right,
                                              type, expression.location);
        if (!updated) co_return std::nullopt;
        result = *updated;
    }
    if (found) {
        (void)store_slot(*found, result, expression.location);
    } else {
        (void)store_global(*object, result, expression.location);
    }
    co_return result;
}

std::optional<ValueId> ManagedLowerer::lower_assignment(const Expr& expression) {
    return lower_assignment_async(expression).run();
}

std::optional<MemoryOrder> ManagedLowerer::parse_memory_order(const Expr& expression) {
    return parse_source_memory_order(expression);
}

bool ManagedLowerer::lock_free_atomic_type(hir::TypeId type) const {
    return hir::lock_free_atomic_type(hir_, type, target_, current_.processor(subtarget_));
}

bool ManagedLowerer::valid_failure_order(MemoryOrder success,
                         MemoryOrder failure) const {
    return valid_atomic_failure_order(success, failure);
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_atomic_call_async(const Expr& expression) {
    const auto& name = expression.left->text;
    const auto diagnose_order = [&](const Expr& order_expression) {
        diagnostics_.error(
            order_expression.location,
            "expected one of $::memory::relaxed, acquire, release, "
            "acq_rel, or seq_cst");
    };
    if (name == "$::atomic_is_lock_free") {
        if (expression.arguments.size() + (expression.type ? 1U : 0U) != 1) {
            diagnostics_.error(expression.location,
                               "$::atomic_is_lock_free requires one type or expression");
            co_return std::nullopt;
        }
        auto type = expression.type ? std::optional<hir::TypeId>(hir_.intern_type(expression.type))
            : infer_type(*expression.arguments.front());
        if (!type || !scalar_type(hir_, *type)) {
            diagnostics_.error(expression.location,
                               "$::atomic_is_lock_free requires a scalar type or expression");
            co_return std::nullopt;
        }
        co_return constant(lock_free_atomic_type(*type) ? 1U : 0U,
                        *hir_.builtin(BuiltinType::Bool),
                        expression.location);
    }
    if (name == "$::atomic_thread_fence" ||
        name == "$::atomic_signal_fence") {
        if (expression.arguments.size() != 1) {
            diagnostics_.error(
                expression.location,
                name + " requires one memory-order argument");
            co_return std::nullopt;
        }
        const auto order = parse_memory_order(
            *expression.arguments.front());
        if (!order) {
            diagnose_order(*expression.arguments.front());
            co_return std::nullopt;
        }
        co_return atomic_operation(
            name == "$::atomic_thread_fence"
                ? AtomicOperation::ThreadFence
                : AtomicOperation::SignalFence,
            *hir_.builtin(BuiltinType::Void), {}, *order,
            expression.location);
    }

    const std::size_t required =
        name == "$::atomic_load" ? 2U :
        name == "$::atomic_compare_exchange" ? 5U : 3U;
    if (expression.arguments.size() != required) {
        diagnostics_.error(
            expression.location,
            name + " requires " + std::to_string(required) +
                " arguments");
        co_return std::nullopt;
    }
    const auto pointee = atomic_pointee(*expression.arguments[0]);
    if (!pointee) {
        diagnostics_.error(
            expression.arguments[0]->location,
            name + " requires a pointer to an atomic-qualified scalar");
        co_return std::nullopt;
    }
    const auto atomic_type = *pointee;
    const auto value_type = hir_.unqualified(atomic_type);
    if (name != "$::atomic_load" &&
        hir_.type(atomic_type).is_const) {
        diagnostics_.error(
            expression.arguments[0]->location,
            name + " cannot modify a const atomic object");
        co_return std::nullopt;
    }
    if (!lock_free_atomic_type(value_type)) {
        diagnostics_.error(
            expression.arguments[0]->location,
            "selected target '" + std::string(target_.architecture) +
                "' has no runtime-free atomic operation for " +
                hir::type_name(hir_, value_type));
        co_return std::nullopt;
    }
    const auto is_volatile = hir_.type(atomic_type).is_volatile;
    auto address = co_await lower_expression_async(*expression.arguments[0]);
    if (!address) co_return std::nullopt;

    if (name == "$::atomic_load") {
        const auto order = parse_memory_order(*expression.arguments[1]);
        if (!order) {
            diagnose_order(*expression.arguments[1]);
            co_return std::nullopt;
        }
        if (*order == MemoryOrder::Release ||
            *order == MemoryOrder::AcqRel) {
            diagnostics_.error(expression.arguments[1]->location,
                               "atomic load order must be relaxed, acquire, or seq_cst");
            co_return std::nullopt;
        }
        co_return atomic_operation(AtomicOperation::Load, value_type,
                                {*address}, *order,
                                expression.location,
                                MemoryOrder::SeqCst, is_volatile);
    }

    if (name == "$::atomic_compare_exchange") {
        const auto expected_pointer =
            infer_type(*expression.arguments[1]);
        if (!expected_pointer) co_return std::nullopt;
        const auto expected_pointer_value = hir_.type(*expected_pointer);
        if (expected_pointer_value.kind != hir::Type::Kind::Pointer ||
            !expected_pointer_value.pointee) {
            diagnostics_.error(
                expression.arguments[1]->location,
                "$::atomic_compare_exchange expected argument must be a pointer");
            co_return std::nullopt;
        }
        const auto expected_type = *expected_pointer_value.pointee;
        if (hir_.type(expected_type).is_const ||
            hir_.type(expected_type).is_atomic ||
            hir_.unqualified(expected_type) != value_type) {
            diagnostics_.error(
                expression.arguments[1]->location,
                "$::atomic_compare_exchange expected pointer has an incompatible type");
            co_return std::nullopt;
        }
        auto expected = co_await lower_expression_async(*expression.arguments[1]);
        auto desired = co_await lower_expression_async(*expression.arguments[2],
                                        value_type);
        const auto success = parse_memory_order(*expression.arguments[3]);
        const auto failure = parse_memory_order(*expression.arguments[4]);
        if (!success) diagnose_order(*expression.arguments[3]);
        if (!failure) diagnose_order(*expression.arguments[4]);
        if (!expected || !desired || !success || !failure) {
            co_return std::nullopt;
        }
        if (!valid_failure_order(*success, *failure)) {
            diagnostics_.error(
                expression.arguments[4]->location,
                "compare-exchange failure order is invalid or stronger than success");
            co_return std::nullopt;
        }
        co_return atomic_operation(
            AtomicOperation::CompareExchange,
            *hir_.builtin(BuiltinType::Bool),
            {*address, *expected, *desired}, *success,
            expression.location, *failure, is_volatile);
    }

    auto source = co_await lower_expression_async(*expression.arguments[1], value_type);
    const auto order = parse_memory_order(*expression.arguments[2]);
    if (!order) diagnose_order(*expression.arguments[2]);
    if (!source || !order) co_return std::nullopt;
    if (name == "$::atomic_store") {
        if (*order == MemoryOrder::Acquire ||
            *order == MemoryOrder::AcqRel) {
            diagnostics_.error(expression.arguments[2]->location,
                               "atomic store order must be relaxed, release, or seq_cst");
            co_return std::nullopt;
        }
        co_return atomic_operation(
            AtomicOperation::Store,
            *hir_.builtin(BuiltinType::Void), {*address, *source},
            *order, expression.location, MemoryOrder::SeqCst,
            is_volatile);
    }
    AtomicOperation operation = AtomicOperation::Exchange;
    if (name == "$::atomic_fetch_add") operation = AtomicOperation::FetchAdd;
    else if (name == "$::atomic_fetch_sub") operation = AtomicOperation::FetchSub;
    else if (name == "$::atomic_fetch_and") operation = AtomicOperation::FetchAnd;
    else if (name == "$::atomic_fetch_xor") operation = AtomicOperation::FetchXor;
    else if (name == "$::atomic_fetch_or") operation = AtomicOperation::FetchOr;
    if (operation != AtomicOperation::Exchange &&
        !integer_type(hir_, value_type)) {
        diagnostics_.error(
            expression.arguments[0]->location,
            "atomic fetch arithmetic and bitwise operations require an integer object");
        co_return std::nullopt;
    }
    if (operation != AtomicOperation::Exchange &&
        (reverses_bytes(value_type) ||
         type_bits(hir_, value_type) > current_.processor(subtarget_).integer_register_bits())) {
        const auto binary = operation == AtomicOperation::FetchAdd ? BinaryOperation::Add :
                            operation == AtomicOperation::FetchSub ? BinaryOperation::Subtract :
                            operation == AtomicOperation::FetchAnd ? BinaryOperation::BitAnd :
                            operation == AtomicOperation::FetchXor ? BinaryOperation::BitXor :
                                                                    BinaryOperation::BitOr;
        co_return atomic_cas_update({*address, atomic_type, is_volatile}, value_type,
                                   *order, expression.location, true,
                                   [&](ValueId old) -> std::optional<ValueId> {
            const auto updated = add_value(ValueKind::Binary, value_type, expression.location);
            current_.values[updated.value].binary = binary;
            current_.values[updated.value].operands = {old, *source};
            return updated;
        });
    }
    co_return atomic_operation(operation, value_type,
                            {*address, *source}, *order,
                            expression.location, MemoryOrder::SeqCst,
                            is_volatile);
}

std::optional<ValueId> ManagedLowerer::lower_atomic_call(const Expr& expression) {
    return lower_atomic_call_async(expression).run();
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_logical_async(const Expr& expression) {
    auto left = co_await lower_expression_async(*expression.left);
    if (!left || !current_block_) co_return std::nullopt;
    left = booleanize(*left, expression.left->location);
    const auto short_predecessor = *current_block_;
    const auto short_value = constant(expression.text == "||" ? 1 : 0,
                                      *hir_.builtin(BuiltinType::Bool),
                                      expression.location);
    const auto right_block = new_block(expression.right->location);
    const auto merge_block = new_block(expression.location);
    const auto first = expression.text == "&&" ? right_block : merge_block;
    const auto second = expression.text == "&&" ? merge_block : right_block;
    terminate(TerminatorKind::ConditionalBranch, expression.location, *left,
              {first, second});

    enter(right_block);
    auto right = co_await lower_expression_async(*expression.right);
    if (!right) co_return std::nullopt;
    right = booleanize(*right, expression.right->location);
    const auto right_predecessor = *current_block_;
    terminate(TerminatorKind::Branch, expression.location, std::nullopt,
              {merge_block});

    enter(merge_block);
    const auto result = add_value(ValueKind::Phi,
                                  *hir_.builtin(BuiltinType::Bool),
                                  expression.location);
    current_.values[result.value].incoming = {
        {short_predecessor, short_value}, {right_predecessor, *right},
    };
    co_return result;
}

std::optional<ValueId> ManagedLowerer::lower_logical(const Expr& expression) {
    return lower_logical_async(expression).run();
}

ContinuationTask<std::optional<ValueId>> ManagedLowerer::lower_conditional_async(const Expr& expression) {
    const auto then_type = infer_type(*expression.right);
    const auto else_type = infer_type(*expression.third);
    if (!then_type || !else_type) {
        const auto& arm = then_type ? *expression.third : *expression.right;
        diagnostics_.error(arm.location, "cannot determine the type of this conditional operand");
        co_return std::nullopt;
    }
    const auto common = conditional_type(expression, *then_type, *else_type);
    if (!common) {
        diagnostics_.error(expression.location, "conditional operands have no compatible common type");
        co_return std::nullopt;
    }
    auto condition = co_await lower_expression_async(*expression.left);
    if (!condition || !current_block_) co_return std::nullopt;
    const auto selector = current_.values[condition->value].type;
    if (vector_integer_type(hir_, selector) && vector_type(hir_, *common)) {
        const auto& shape = hir_.type(selector);
        const auto& result = hir_.type(*common);
        if (shape.lanes != result.lanes || shape.scalable || result.scalable ||
            type_bits(hir_, *shape.element) != type_bits(hir_, *result.element)) {
            diagnostics_.error(expression.location, "vector selector and result must have the same lane shape");
            co_return std::nullopt;
        }
        const auto& mask = current_.values[condition->value];
        if (mask.kind != ValueKind::Binary || !is_comparison(mask.binary)) {
            const auto zero = constant(0, *shape.element, expression.location);
            const auto splat = add_value(ValueKind::Splat, selector, expression.location);
            current_.values[splat.value].operands = {zero};
            const auto compare = add_value(ValueKind::Binary, *vector_mask_type(selector), expression.location);
            current_.values[compare.value].binary = BinaryOperation::NotEqual;
            current_.values[compare.value].operands = {*condition, splat};
            condition = compare;
        }
        auto yes = co_await lower_expression_async(*expression.right, *common);
        if (!yes || !current_block_) co_return std::nullopt;
        auto no = co_await lower_expression_async(*expression.third, *common);
        if (!no || !current_block_) co_return std::nullopt;
        const auto selected = add_value(ValueKind::Select, *common, expression.location);
        current_.values[selected.value].operands = {*condition, *yes, *no};
        co_return selected;
    }
    condition = booleanize(*condition, expression.left->location);
    const auto then_block = new_block(expression.right->location);
    const auto else_block = new_block(expression.third->location);
    const auto merge_block = new_block(expression.location);
    terminate(TerminatorKind::ConditionalBranch, expression.location, *condition,
              {then_block, else_block});

    enter(then_block);
    auto then_value = co_await lower_expression_async(*expression.right, *common);
    if (!then_value || !current_block_) co_return std::nullopt;
    const auto then_predecessor = *current_block_;
    terminate(TerminatorKind::Branch, expression.location, std::nullopt,
              {merge_block});

    enter(else_block);
    auto else_value = co_await lower_expression_async(*expression.third, *common);
    if (!else_value || !current_block_) co_return std::nullopt;
    const auto else_predecessor = *current_block_;
    terminate(TerminatorKind::Branch, expression.location, std::nullopt,
              {merge_block});

    enter(merge_block);
    if (void_type(hir_, *common))
        co_return add_value(ValueKind::VoidValue, *common, expression.location);
    const auto result = add_value(ValueKind::Phi, *common, expression.location);
    current_.values[result.value].incoming = {
        {then_predecessor, *then_value}, {else_predecessor, *else_value},
    };
    co_return result;
}

std::optional<ValueId> ManagedLowerer::lower_conditional(const Expr& expression) {
    return lower_conditional_async(expression).run();
}

} // namespace cross::mir
