// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_inference.hpp"
#include "common/integer_semantics.hpp"
#include "frontend/callable_abi.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/source_type_query.hpp"
#include "frontend/token_tree.hpp"
#include "frontend/vector_constraints.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace cross {

// The result types of the operations on a $::meta::call; null for other names.
TypePtr call_reflection_result_type(std::string_view name) {
    if (name == "$::meta::argument_count" || name == "$::meta::parameter_count")
        return builtin_type(BuiltinType::Uptr);
    if (name == "$::meta::argument_type" || name == "$::meta::parameter_type" ||
        name == "$::meta::abi_type")
        return type_value_type();
    if (name == "$::meta::argument_span" || name == "$::meta::call_span") return span_type();
    if (name == "$::meta::argument_string") return bytes_type();
    if (name == "$::meta::argument") return tokens_type();
    if (name == "$::meta::argument_is_constant") return builtin_type(BuiltinType::Bool);
    if (name == "$::meta::argument_integer") return builtin_type(BuiltinType::U128);
    if (name == "$::meta::argument_float") return builtin_type(BuiltinType::F128);
    if (name == "$::meta::is_variadic") return builtin_type(BuiltinType::Bool);
    return {};
}

// The result types of the type-reflection operations; null for other names.
TypePtr reflection_result_type(std::string_view name) {
    if (name == "$::meta::type" || name == "$::meta::member_type" || name == "$::meta::element")
        return type_value_type();
    if (name == "$::meta::same_type" || name == "$::meta::is_type_kind" || name == "$::meta::is_signed")
        return builtin_type(BuiltinType::Bool);
    if (name == "$::meta::size" || name == "$::meta::align" || name == "$::meta::member_count" ||
        name == "$::meta::member_offset" || name == "$::meta::count" || name == "$::meta::enumerator_count")
        return builtin_type(BuiltinType::Uptr);
    if (name == "$::meta::bits" || name == "$::meta::member_bit_offset" || name == "$::meta::member_bit_width")
        return builtin_type(BuiltinType::U32);
    if (name == "$::meta::member_name" || name == "$::meta::enumerator_name" || name == "$::meta::type_tokens")
        return tokens_type();
    if (name == "$::meta::type_spelling") return bytes_type();
    return {};
}

std::optional<TokenKind> meta_lexical_kind(std::string_view name) {
    static constexpr std::pair<std::string_view, TokenKind> kinds[] = {
        {"identifier", TokenKind::Identifier}, {"builtin", TokenKind::BuiltinName},
        {"integer", TokenKind::Integer}, {"floating", TokenKind::Floating},
        {"character", TokenKind::Character}, {"string", TokenKind::String},
        {"punctuation", TokenKind::Punctuator}, {"splice", TokenKind::StructuredSplice}};
    const auto found = std::find_if(std::begin(kinds), std::end(kinds),
        [&](const auto& entry) { return entry.first == name; });
    return found == std::end(kinds) ? std::nullopt : std::optional(found->second);
}

TypePtr conditional_meta_type(const TypePtr& left, const TypePtr& right) {
    if (!is_meta_type(left) || !is_meta_type(right)) return {};
    // A conditional selects a value, not a cell. Top-level const therefore
    // does not distinguish its alternatives, but opaque meta kinds and every
    // other qualifier remain distinct. No runtime representation is invented.
    const auto a = callable_parameter_type(left, ParameterMode::In);
    const auto b = callable_parameter_type(right, ParameterMode::In);
    return same_type(a, b) ? a : TypePtr{};
}

// Type selection does not execute a zero proof. The shared source-operator
// checker validates a null pointer constant arm before evaluation or erasure
// and retains the proof of a cast to `void *`. A null pointer constant arm
// takes the other pointer arm's type.
TypePtr conditional_pointer_type(const TypePtr& left, const TypePtr& right,
                                 const Expr& yes, const Expr& no) {
    if (!left || !right) return {};
    TypePtr pointer;
    if (left->kind == Type::Kind::Pointer && is_integer(right)) pointer = left;
    else if (right->kind == Type::Kind::Pointer && is_integer(left)) pointer = right;
    else if (left->kind == Type::Kind::Pointer && right->kind == Type::Kind::Pointer) {
        const bool yes_null = proven_null_pointer_cast(yes), no_null = proven_null_pointer_cast(no);
        if (yes_null == no_null) return common_pointer_type(left, right).type.value_or(TypePtr{});
        pointer = no_null ? left : right;
    }
    if (!pointer) return {};
    auto result = std::make_shared<Type>(*pointer);
    result->is_const = result->is_volatile = result->is_atomic = result->is_restrict = false;
    return result;
}

namespace {

template<class TypeOf>
TypePtr infer_generic_actual_step(const Expr& expression,
                             const FunctionDecl* caller,
                             Program& program,
                             const GenericExpansionState& state,
                             bool decay, const TypeOf& type_of) {
    const auto adjusted = [&](TypePtr type) -> TypePtr {
        if (!type || !decay) return type;
        if (type->kind == Type::Kind::Array)
            return pointer_type(qualified_element_type(type));
        if (type->kind == Type::Kind::Function)
            return pointer_type(type);
        return type;
    };
    const auto integer_shape = [&](const TypePtr& type) {
        const auto kind = type->builtin;
        const bool signed_type = kind == BuiltinType::I8 || kind == BuiltinType::I16 ||
            kind == BuiltinType::I32 || kind == BuiltinType::I64 ||
            kind == BuiltinType::I128 || kind == BuiltinType::Iptr;
        const auto bits = kind == BuiltinType::Iptr || kind == BuiltinType::Uptr
            ? program.address_bits : type_bits(type);
        return IntegerType{bits, signed_type, kind == BuiltinType::Bool};
    };
    const auto integer_result = [&](IntegerType shape,
                                    const TypePtr& left,
                                    const TypePtr& right) -> TypePtr {
        for (const auto& candidate : {left, right}) {
            if (!is_integer(candidate)) continue;
            const auto candidate_shape = integer_shape(candidate);
            if (candidate_shape.bits >= 32 &&
                candidate_shape.bits == shape.bits &&
                candidate_shape.is_signed == shape.is_signed)
                return builtin_type(candidate->builtin);
        }
        const auto kind = shape.bits == 8
            ? (shape.is_signed ? BuiltinType::I8 : BuiltinType::U8)
            : shape.bits == 16
            ? (shape.is_signed ? BuiltinType::I16 : BuiltinType::U16)
            : shape.bits == 32
            ? (shape.is_signed ? BuiltinType::I32 : BuiltinType::U32)
            : shape.bits == 64
            ? (shape.is_signed ? BuiltinType::I64 : BuiltinType::U64)
            : (shape.is_signed ? BuiltinType::I128 : BuiltinType::U128);
        return builtin_type(kind);
    };
    const auto common_scalar_numeric = [&](const TypePtr& left,
                                           const TypePtr& right) -> TypePtr {
        if (!left || !right ||
            (!is_integer(left) && !is_floating(left)) ||
            (!is_integer(right) && !is_floating(right))) return {};
        if (is_floating(left) || is_floating(right)) {
            if (!is_floating(left)) return builtin_type(right->builtin);
            if (!is_floating(right)) return builtin_type(left->builtin);
            const auto rank = [&](const TypePtr& type) {
                return type->builtin == BuiltinType::Fptr
                    ? program.address_bits : type_bits(type);
            };
            return builtin_type(rank(left) >= rank(right)
                ? left->builtin : right->builtin);
        }
        return integer_result(common_integer_type(integer_shape(left),
                                                  integer_shape(right)),
                              left, right);
    };
    const auto common_numeric = [&](const TypePtr& left,
                                    const TypePtr& right) -> TypePtr {
        if (!left || !right) return {};
        const bool left_vector = left->kind == Type::Kind::Vector;
        const bool right_vector = right->kind == Type::Kind::Vector;
        if (!left_vector && !right_vector)
            return common_scalar_numeric(left, right);
        if (left_vector && right_vector && !compatible_vector_shape(left, right)) return {};
        const auto& shape = deferred_vector_extent(right) ? right : left_vector ? left : right;
        // Lanes keep their type, and a scalar takes it.
        const auto& a = left_vector ? left->element : left;
        const auto& b = right_vector ? right->element : right;
        auto element = common_scalar_numeric(a, b);
        if (element && !left_vector) element = clone_type(b);
        else if (element && !right_vector) element = clone_type(a);
        else if (element && is_integer(element))
            element = integer_result(common_lane_type(integer_shape(a), integer_shape(b)), a, b);
        return element ? vector_result_type(element, shape)
                       : TypePtr{};
    };
    const auto vector_mask = [&](const TypePtr& type) -> TypePtr {
        if (!type || type->kind != Type::Kind::Vector || !type->element)
            return {};
        const auto bits = type->element->builtin == BuiltinType::Fptr ||
            type->element->builtin == BuiltinType::Iptr || type->element->builtin == BuiltinType::Uptr
            ? program.address_bits : type_bits(type->element);
        const auto mask = bits == 8 ? BuiltinType::I8
            : bits == 16 ? BuiltinType::I16
            : bits == 32 ? BuiltinType::I32
            : bits == 64 ? BuiltinType::I64
            : bits == 128 ? BuiltinType::I128
            : BuiltinType::Void;
        return mask == BuiltinType::Void ? TypePtr{}
            : vector_result_type(builtin_type(mask), type);
    };
    switch (expression.kind) {
    case Expr::Kind::VoidValue: return builtin_type(BuiltinType::Void);
    case Expr::Kind::Integer: {
        const auto value = parse_integer_value(expression, program.address_bits);
        return value ? value->type : TypePtr{};
    }
    case Expr::Kind::Floating:
        return builtin_type(expression.rare->evaluated_floating
            ? expression.rare->evaluated_floating->type
            : floating_suffix(expression.text).type);
    case Expr::Kind::Character:
        return builtin_type(BuiltinType::U32);
    case Expr::Kind::String:
        return source_string_type(expression, decay);
    case Expr::Kind::Quote:
        return tokens_type();
    case Expr::Kind::ByteSequence:
        return expression.type ? expression.type : bytes_type();
    case Expr::Kind::Address:
        return expression.type;
    case Expr::Kind::Name: {
        if (expression.rare->deferred_generic_signature) return adjusted(expression.rare->deferred_generic_signature);
        if (expression.name_context && expression.name_context->label_address)
            return builtin_type(BuiltinType::Label);
        const auto key = name_key(expression);
        for (auto entry = state.bindings().local_types.rbegin();
             entry != state.bindings().local_types.rend(); ++entry)
            if (entry->first == key) return adjusted(entry->second);
        if (const auto* object = resolve_object(program, caller, expression))
            return adjusted(object->type);
        if (const auto found = resolve_enumerator(program, caller,
                caller ? caller->source_namespace : std::string_view{}, expression))
            return enum_type(*found->enumeration);
        if (predeclared_constant(program, caller, caller ? caller->source_namespace : std::string_view{}, expression))
            return builtin_type(BuiltinType::Bool);
        if (const auto* function = resolve_function(
                program, caller, expression,
                [](const FunctionDecl& candidate) {
                    return candidate.generic_parameters.empty();
                })) {
            auto type = source_function_type(*function);
            if (!canonicalize_callable_abis(type, program.canonical_callable_abi)) return {};
            return adjusted(type);
        }
        if (resolve_label_constant(expression, caller, program))
            return builtin_type(BuiltinType::Label);
        return {};
    }
    case Expr::Kind::Parenthesized:
        return expression.left
                   ? type_of(*expression.left, decay)
                   : TypePtr{};
    case Expr::Kind::Cast:
    case Expr::Kind::CompoundLiteral:
        return adjusted(expression.type);
    case Expr::Kind::Sizeof:
    case Expr::Kind::Alignof:
    case Expr::Kind::Offsetof:
        return builtin_type(BuiltinType::Uptr);
    case Expr::Kind::Assign:
        return expression.left
                   ? type_of(*expression.left, false)
                   : TypePtr{};
    case Expr::Kind::Unary: {
        if (!expression.left) return {};
        auto operand = type_of(*expression.left, expression.text != "&");
        if (!operand) return {};
        if (expression.text == "!")
            return operand->kind == Type::Kind::Vector
                ? vector_mask(operand) : builtin_type(BuiltinType::Bool);
        if (expression.text == "&") return pointer_type(operand);
        if (expression.text == "*")
            return operand->kind == Type::Kind::Pointer
                       ? adjusted(operand->pointee)
                       : TypePtr{};
        if ((expression.text == "+" || expression.text == "-" ||
             expression.text == "~") && is_integer(operand))
            return integer_result(promote_integer(integer_shape(operand)),
                                  operand, {});
        if (expression.text == "~") return {};
        if ((expression.text == "+" || expression.text == "-") &&
            is_floating(operand)) return builtin_type(operand->builtin);
        return operand;
    }
    case Expr::Kind::Binary: {
        if (!expression.left || !expression.right) return {};
        if (expression.text == "member" ||
            expression.text == "pointer_member") {
            TypePtr base;
            const auto* member = source_record_member(expression, program,
                [&](const Expr& operand) { return type_of(operand, false); },
                &base);
            if (!member) return {};
            auto result = clone_type(member_storage_type(program, member->type, base->byte_order));
            result->is_const = result->is_const || base->is_const;
            result->is_volatile = result->is_volatile || base->is_volatile;
            return adjusted(result);
        }
        if (expression.text == "&&" || expression.text == "||")
            return builtin_type(BuiltinType::Bool);
        if (expression.text == "==" || expression.text == "!=" ||
            expression.text == "<" || expression.text == "<=" ||
            expression.text == ">" || expression.text == ">=") {
            const auto compared_left = type_of(*expression.left);
            const auto compared_right = type_of(*expression.right);
            if (!compared_left || !compared_right) return {};
            if (compared_left->kind != Type::Kind::Vector &&
                compared_right->kind != Type::Kind::Vector)
                return builtin_type(BuiltinType::Bool);
            const auto common = common_numeric(compared_left, compared_right);
            if (!common || common->kind != Type::Kind::Vector ||
                !common->element) return {};
            return vector_mask(common);
        }
        const auto left = type_of(*expression.left);
        if (expression.text == "index") {
            const auto index = type_of(*expression.right);
            if (!left || !is_integer(index)) return {};
            return left->kind == Type::Kind::Pointer ||
                           left->kind == Type::Kind::Array ||
                           left->kind == Type::Kind::Vector
                       ? adjusted(left->kind == Type::Kind::Pointer
                                      ? left->pointee
                                      : qualified_element_type(left))
                       : TypePtr{};
        }
        const auto right = type_of(*expression.right);
        if (!left || !right) return {};
        if ((expression.text == "+" || expression.text == "-") &&
            left->kind == Type::Kind::Pointer && is_integer(right))
            return left;
        if (expression.text == "+" && is_integer(left) &&
            right->kind == Type::Kind::Pointer) return right;
        if (expression.text == "-" && left->kind == Type::Kind::Pointer &&
            right->kind == Type::Kind::Pointer)
            return builtin_type(BuiltinType::Iptr);
        const auto integer_or_integer_vector = [](const TypePtr& type) {
            return is_integer(type) ||
                   (type->kind == Type::Kind::Vector &&
                    is_integer(type->element));
        };
        if ((expression.text == "<<" || expression.text == ">>") &&
            integer_or_integer_vector(left) &&
            integer_or_integer_vector(right))
            return left->kind == Type::Kind::Vector
                ? vector_result_type(clone_type(left->element), left)
                : right->kind == Type::Kind::Vector
                ? vector_result_type(clone_type(right->element), right)
                : integer_result(promote_integer(integer_shape(left)),
                                 left, {});
        if ((expression.text == "%" || expression.text == "&" ||
             expression.text == "|" || expression.text == "^") &&
            (!integer_or_integer_vector(left) ||
             !integer_or_integer_vector(right))) return {};
        if (expression.text == "+" || expression.text == "-" ||
            expression.text == "*" || expression.text == "/" ||
            expression.text == "%" || expression.text == "&" ||
            expression.text == "|" || expression.text == "^")
            return common_numeric(left, right);
        return same_type(left, right) ? left : TypePtr{};
    }
    case Expr::Kind::Conditional: {
        if (!expression.right || !expression.third) return {};
        const auto yes = type_of(*expression.right);
        const auto no = type_of(*expression.third);
        if (is_meta_type(yes) || is_meta_type(no)) return conditional_meta_type(yes, no);
        if ((yes && yes->kind == Type::Kind::Pointer) || (no && no->kind == Type::Kind::Pointer))
            return conditional_pointer_type(yes, no, *expression.right, *expression.third);
        if (same_type(yes, no)) return yes;
        return common_numeric(yes, no);
    }
    case Expr::Kind::Call: {
        if (!expression.left) return {};
        if (auto type = translation_intrinsic_type(expression, true,
                [&](const Expr& argument) {
                    return type_of(argument);
                })) return adjusted(type);
        auto callee = type_of(*expression.left);
        if (callee && callee->kind == Type::Kind::Pointer)
            callee = callee->pointee;
        return callee && callee->kind == Type::Kind::Function &&
                       callee->function
                   ? adjusted(callee->function->result)
                   : TypePtr{};
    }
    default:
        return {};
    }
}

} // namespace

TypePtr infer_generic_actual(const Expr& expression, const FunctionDecl* caller,
                             Program& program, const GenericExpansionState& state, bool decay,
                             SourceTypeMemo* memo) {
    const auto resources = program.evaluation_resource_errors;
    return classify_source_type(expression, decay,
        [&](const Expr& source, bool child_decay, const auto& type_of) {
            return infer_generic_actual_step(source, caller, program, state, child_decay, type_of);
        }, [&] { return program.evaluation_resource_errors != resources; }, memo);
}

} // namespace cross
