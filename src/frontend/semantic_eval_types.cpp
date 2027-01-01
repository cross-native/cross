// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/callable_abi.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/source_type_query.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace cross {

bool Evaluator::macro_convertible(const TypePtr& from, const TypePtr& to, bool explicit_cast,
                               bool direct_function) {
    if (!from || !to) return false;
    if (is_label_type(from) || is_label_type(to)) {
        if (is_label_type(from) && is_label_type(to)) return true;
        const auto& other = is_label_type(from) ? to : from;
        return explicit_cast && other->kind == Type::Kind::Builtin &&
            other->builtin == BuiltinType::Uptr;
    }
    if (is_meta_type(from) || is_meta_type(to))
        return from->kind == to->kind;
    if ((is_integer(from) || is_floating(from)) && (is_integer(to) || is_floating(to)))
        return true;
    if (from->kind == Type::Kind::Pointer && to->kind == Type::Kind::Builtin &&
        to->builtin == BuiltinType::Bool) return true;
    if (explicit_cast && is_integer(from) && to->kind == Type::Kind::Pointer) return true;
    if (to->kind == Type::Kind::Record && from->kind == Type::Kind::Record) {
        auto a = without_alignment(from), b = without_alignment(to);
        a->is_const = b->is_const = false;
        return same_type(a, b);
    }
    if (is_vector(to) && !to->scalable) {
        const auto element = is_vector(from) ? from->element : from;
        return (!is_vector(from) || (!from->scalable && from->lanes == to->lanes)) &&
            (is_integer(element) || is_floating(element)) &&
            (is_integer(to->element) || is_floating(to->element));
    }
    if (from->kind == Type::Kind::Pointer && to->kind == Type::Kind::Pointer &&
        from->pointee && to->pointee && from->pointee->kind == Type::Kind::Function &&
        to->pointee->kind == Type::Kind::Function)
        return from->address_space == to->address_space &&
            !source_conversion_error(from, to,
                explicit_cast ? SourceConversion::Explicit : SourceConversion::Implicit,
                direct_function);
    if (const auto embedded = embedded_pointer_conversion(program_, from, to, explicit_cast))
        return from->address_space == to->address_space && !embedded->path.ambiguous &&
            !embedded_conversion_qualifier_error(*embedded, from, to);
    return from->kind == Type::Kind::Pointer && to->kind == Type::Kind::Pointer &&
        address_space_convertible(from->address_space, to->address_space, explicit_cast) &&
        (compatible_pointee(from->pointee, to->pointee) ||
         (explicit_cast && from->pointee && to->pointee));
}

EvaluationTask<bool> Evaluator::macro_convertible_expression_async(const Expr& source, const TypePtr& destination,
                                  bool explicit_cast) {
    const auto from = expression_type(source);
    if (!explicit_cast)
        if (const auto* zero = null_pointer_operand(source, from, destination,
                [&](const Expr& operand) { return expression_type(operand); })) {
            const bool null = (co_await null_integer_async(*zero)).has_value();
            if (null || is_integer(from)) co_return null;
        }
    co_return macro_convertible(from, destination, explicit_cast,
        source_function_designator(source,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); }));
}

bool Evaluator::translation_lvalue(const Expr& node) {
    return source_object_lvalue(node,
        [&](const Expr& expression) { return expression_type(expression); },
        [&](const Expr& name) {
            if (lookup_mutable(name) || resolve_object(program_, current_function_, name)) return true;
            return current_function_ && std::any_of(current_function_->parameters.begin(),
                current_function_->parameters.end(),
                [&](const ParameterDecl& parameter) { return name_key(parameter) == name_key(name); });
        });
}

// An lvalue that designates an existing object, not a new literal.
bool Evaluator::object_designator(const Expr& node) {
    const auto* designator = &node;
    while (designator->kind == Expr::Kind::Parenthesized && designator->left)
        designator = designator->left.get();
    return designator->kind != Expr::Kind::CompoundLiteral && translation_lvalue(*designator);
}

bool Evaluator::meta_pointer_source(const Expr& source) {
    std::vector<const Expr*> work{&source};
    while (!work.empty()) {
        const auto* selected = work.back();
        work.pop_back();
        if (selected->kind == Expr::Kind::Call && selected->left &&
            selected->left->kind == Expr::Kind::Name &&
            selected->left->text == "$::meta::data") return true;
        if (selected->kind == Expr::Kind::CompoundLiteral) return true;
        if (selected->kind == Expr::Kind::Name) {
            const auto* cell = lookup_mutable(*selected);
            if (cell && (cell->value.extra().meta_pointer.has_value() ||
                         cell->value.extra().object != nullptr || cell->storage != nullptr)) return true;
            continue;
        }
        if (selected->kind == Expr::Kind::Unary && selected->text == "&" && selected->left) {
            const auto* object = selected->left.get();
            while (object->kind == Expr::Kind::Parenthesized && object->left) object = object->left.get();
            // Address formation can create local scalar backing. This is
            // classification only; execution still rejects type-only cells.
            if (object->kind == Expr::Kind::Name) {
                const auto* cell = lookup_mutable(*object);
                if (cell && meta_object_type(cell->value.type)) return true;
            } else work.push_back(object);
            continue;
        }
        if (selected->kind == Expr::Kind::Parenthesized || selected->kind == Expr::Kind::Cast ||
            (selected->kind == Expr::Kind::Unary && selected->text == "*") ||
            (selected->kind == Expr::Kind::Binary && (selected->text == "index" ||
                selected->text == "member" || selected->text == "pointer_member"))) {
            if (selected->left) work.push_back(selected->left.get());
        } else if (selected->kind == Expr::Kind::Binary &&
                   (selected->text == "+" || selected->text == "-")) {
            if (selected->right) work.push_back(selected->right.get());
            if (selected->left) work.push_back(selected->left.get());
        }
    }
    return false;
}

template<class TypeOf>
TypePtr Evaluator::expression_type_step(const Expr& expression, bool decay, const TypeOf& type_of) {
    switch (expression.kind) {
    case Expr::Kind::VoidValue: return builtin_type(BuiltinType::Void);
    case Expr::Kind::Quote: return tokens_type();
    case Expr::Kind::Integer: {
        const auto value = integer_literal(expression);
        if (!value) return {};
        if (expression.evaluated_integer && expression.type) return value->type;
        return builtin_type(value->type->builtin);
    }
    case Expr::Kind::Character: return builtin_type(BuiltinType::U32);
    case Expr::Kind::Name:
        if (expression.rare->deferred_generic_signature)
            return decay ? pointer_type(expression.rare->deferred_generic_signature) : expression.rare->deferred_generic_signature;
        if (expression.name_context && expression.name_context->label_address)
            return builtin_type(BuiltinType::Label);
        if (const auto* cell = lookup_mutable(expression)) {
            if (decay && cell->value.type->kind == Type::Kind::Array)
                return pointer_type(qualified_element_type(cell->value.type));
            return cell->value.type;
        }
        if (current_function_) {
            const auto key = name_key(expression);
            for (const auto& parameter : current_function_->parameters)
                if (name_key(parameter) == key) return parameter.type;
            for (const auto& attribute : current_function_->attributes)
                for (const auto& binding : attribute.variadic_bindings)
                    if (name_key(binding) == key) return binding.type;
        }
        if (const auto* object = resolve_object(program_, current_function_, expression)) {
            if (pointer_resolver_ && decay && object->type->kind == Type::Kind::Array)
                return pointer_type(qualified_element_type(object->type));
            return object->type;
        }
        {
            if (const auto* function = resolve_function(program_, current_function_, expression,
                    [](const FunctionDecl&) { return true; })) {
                auto type = source_function_type(*function);
                if (!canonicalize_callable_abis(type, program_.canonical_callable_abi)) return {};
                return decay ? pointer_type(type) : type;
            }
        }
        if (const auto found = resolve_enumerator(
                program_, current_function_, current_namespace_,
                expression);
            found && (found->enumerator->value || program_.evaluation_prepare_enumerator)) {
            return enum_type(*found->enumeration);
        }
        if (predeclared_constant(program_, current_function_, current_namespace_, expression))
            return builtin_type(BuiltinType::Bool);
        if (resolve_label_constant(expression, current_function_, program_, nullptr,
                [&](SourceLocation at) { return step(at); }))
            return builtin_type(BuiltinType::Label);
        return {};
    case Expr::Kind::Parenthesized:
        return expression.left ? type_of(*expression.left, decay) : nullptr;
    case Expr::Kind::Address:
        return expression.type;
    case Expr::Kind::Cast:
        return expression.type;
    case Expr::Kind::CompoundLiteral:
        if (decay && expression.type && expression.type->kind == Type::Kind::Array)
            return pointer_type(qualified_element_type(expression.type));
        return expression.type;
    case Expr::Kind::Sizeof:
    case Expr::Kind::Alignof:
    case Expr::Kind::Offsetof:
        return builtin_type(BuiltinType::Uptr);
    case Expr::Kind::Assign:
        return type_of(*expression.left);
    case Expr::Kind::Unary: {
        auto type = type_of(*expression.left, expression.text != "&");
        if (!type) return {};
        if (expression.text == "&") {
            const auto* operand = expression.left.get();
            while (operand->kind == Expr::Kind::Parenthesized && operand->left) operand = operand->left.get();
            if (operand->kind == Expr::Kind::Unary && operand->text == "*" && operand->left)
                return type_of(*operand->left);
            return pointer_type(type);
        }
        if (is_vector(type)) return expression.text == "!" ? vector_mask_type(type)
            : vector_operation_type(type, type->element, "+");
        if (expression.text == "!") return builtin_type(BuiltinType::Bool);
        if (expression.text == "*" && type->kind == Type::Kind::Pointer) {
            if (decay && type->pointee && (type->pointee->kind == Type::Kind::Array ||
                                           type->pointee->kind == Type::Kind::Function)) {
                auto result = pointer_type(type->pointee->kind == Type::Kind::Array
                    ? qualified_element_type(type->pointee) : type->pointee);
                result->address_space = type->address_space;
                return result;
            }
            return type->pointee;
        }
        if (type->kind == Type::Kind::Pointer &&
            (expression.text == "++" || expression.text == "--" ||
             expression.text == "post++" || expression.text == "post--")) return type;
        if (is_floating(type)) return type;
        if (!is_integer(type)) return {};
        if (expression.text == "++" || expression.text == "--" || expression.text.starts_with("post")) return type;
        return builtin_integer(promote_integer(integer_type(type)));
    }
    case Expr::Kind::Binary:
    case Expr::Kind::Conditional: {
        const bool conditional = expression.kind == Expr::Kind::Conditional;
        if (!conditional &&
            (expression.text == "member" ||
             expression.text == "pointer_member")) {
            TypePtr owner;
            const auto* member = source_record_member(expression, program_,
                [&](const Expr& operand) { return type_of(operand, false); }, &owner);
            if (!member || !owner) return {};
            auto result = clone_type(member_storage_type(program_, member->type, owner->byte_order));
            result->is_const = result->is_const || owner->is_const;
            result->is_volatile = result->is_volatile ||
                                  owner->is_volatile;
            if (pointer_resolver_ && decay && result->kind == Type::Kind::Array) {
                return pointer_type(qualified_element_type(result));
            }
            return result;
        }
        if (!conditional && expression.text == "index") {
            const auto base = type_of(*expression.left);
            auto result = base && base->kind == Type::Kind::Pointer ? base->pointee
                : base && (base->kind == Type::Kind::Array ||
                           base->kind == Type::Kind::Vector)
                    ? qualified_element_type(base) : nullptr;
            if (decay && result && result->kind == Type::Kind::Array) {
                result = pointer_type(qualified_element_type(result));
                if (base->kind == Type::Kind::Pointer) result->address_space = base->address_space;
            }
            return result;
        }
        const auto left = type_of(*(conditional ? expression.right : expression.left));
        const auto right = type_of(*(conditional ? expression.third : expression.right));
        if (!left || !right) return {};
        if (is_label_type(left) || is_label_type(right)) {
            if (!is_label_type(left) || !is_label_type(right)) return {};
            if (conditional) return builtin_type(BuiltinType::Label);
            if (expression.text == "==" || expression.text == "!=")
                return builtin_type(BuiltinType::Bool);
            return {};
        }
        if (conditional && left->kind == Type::Kind::Record && right->kind == Type::Kind::Record) {
            auto a = without_alignment(left);
            auto b = without_alignment(right);
            a->is_const = b->is_const = false;
            return same_type(a, b) ? a : TypePtr{};
        }
        if (is_vector(left) || is_vector(right)) {
            const auto common = vector_operation_type(left, right, conditional ? "+" : expression.text);
            if (!common) return {};
            return !conditional && (expression.text == "==" || expression.text == "!=" ||
                expression.text == "<" || expression.text == ">" || expression.text == "<=" ||
                expression.text == ">=") ? vector_mask_type(common) : common;
        }
        if (!conditional && (expression.text == "==" || expression.text == "!=" ||
            expression.text == "<" || expression.text == ">" || expression.text == "<=" ||
            expression.text == ">=" || expression.text == "&&" || expression.text == "||"))
            return builtin_type(BuiltinType::Bool);
        if (conditional && (is_meta_type(left) || is_meta_type(right)))
            return conditional_meta_type(left, right);
        if (conditional && (left->kind == Type::Kind::Pointer || right->kind == Type::Kind::Pointer))
            return conditional_pointer_type(left, right, *expression.right, *expression.third);
        const auto object_pointer = [](const TypePtr& type) {
            return type->kind == Type::Kind::Pointer && type->pointee &&
                meta_object_type(type->pointee);
        };
        if (pointer_resolver_ ||
            ((object_pointer(left) || object_pointer(right)) &&
             ((expression.left && meta_pointer_source(*expression.left)) ||
              (expression.right && meta_pointer_source(*expression.right))))) {
            if (!conditional && (expression.text == "+" || expression.text == "-")) {
                if (left->kind == Type::Kind::Pointer && is_integer(right)) return left;
                if (expression.text == "+" && is_integer(left) && right->kind == Type::Kind::Pointer) return right;
                if (expression.text == "-" && left->kind == Type::Kind::Pointer &&
                    right->kind == Type::Kind::Pointer)
                    return builtin_type(BuiltinType::Iptr);
            }
        }
        if (is_floating(left) || is_floating(right)) {
            if ((!is_integer(left) && !is_floating(left)) ||
                (!is_integer(right) && !is_floating(right))) return {};
            if (!is_floating(left)) return right;
            if (!is_floating(right)) return left;
            const auto left_bits = left->builtin == BuiltinType::Fptr
                ? program_.address_bits : type_bits(left);
            const auto right_bits = right->builtin == BuiltinType::Fptr
                ? program_.address_bits : type_bits(right);
            return left_bits >= right_bits ? left : right;
        }
        if (!is_integer(left) || !is_integer(right)) return {};
        if (!conditional && (expression.text == "<<" || expression.text == ">>"))
            return arithmetic_integer_result(
                promote_integer(integer_type(left)), left, {});
        return arithmetic_integer_result(
            common_integer_type(integer_type(left), integer_type(right)),
            left, right);
    }
    case Expr::Kind::Call: {
        if (!expression.left) return {};
        // Types are context-independent; only executing a contextual meta
        // operation requires an active expansion.
        if (auto type = translation_intrinsic_type(expression, true,
                [&](const Expr& argument) { return type_of(argument); })) return type;
        auto callee = type_of(*expression.left);
        if (callee && callee->kind == Type::Kind::Pointer) callee = callee->pointee;
        return callee && callee->kind == Type::Kind::Function && callee->function
            ? callee->function->result : TypePtr{};
    }
    case Expr::Kind::String: return source_string_type(expression, decay);
    case Expr::Kind::ByteSequence: return expression.type ? expression.type : bytes_type();
    case Expr::Kind::Floating:
        return builtin_type(expression.rare->evaluated_floating
            ? expression.rare->evaluated_floating->type
            : floating_suffix(expression.text).type);
    case Expr::Kind::AggregateInitializer: return {};
    }
    return {};
}

EvaluationTask<TypePtr> Evaluator::unevaluated_type_async(const Expr& operand,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    push_source_types(local_types);
    TypePtr result;
    if (co_await validate_unevaluated_constraints_async(operand, true, {}, false, SourceExpressionUse::Designator)) {
        const auto* member = source_record_member(operand, program_,
            [&](const Expr& base) { return expression_type(base, false); });
        if (member && member->bit_width)
            fail(operand.location, "typeof cannot be applied to a bit-field; use typeof(+s.f) or a cast");
        else {
            result = expression_type(operand, false);
            if (!result) fail(operand.location, "cannot determine type of typeof operand");
            else if (result->kind != Type::Kind::Array && result->kind != Type::Kind::Function &&
                     !translation_lvalue(operand)) {
                result = without_alignment(result);
                result->is_const = result->is_volatile = result->is_restrict = result->is_atomic = false;
                result->byte_order.reset();
            }
        }
    }
    pop_scope();
    if (!result) diagnose(operand.location);
    co_return result;
}

TypePtr Evaluator::expression_type(const Expr& expression, bool decay) {
    if (expression.kind == Expr::Kind::Name && !expression.rare->deferred_generic_signature &&
        !(expression.name_context && expression.name_context->label_address)) {
        if (const auto* cell = lookup_mutable(expression)) {
            const auto& type = cell->value.type;
            if (!decay || type->kind != Type::Kind::Array) return type;
            return pointer_type(qualified_element_type(type));
        }
    }
    if (expression.kind == Expr::Kind::Binary)
        if (auto type = projection_type(expression, decay)) return type;
    return classify_expression(expression, decay);
}

TypePtr Evaluator::projection_type(const Expr& expression, bool decay) {
    if (!expression.left || expression.left->kind != Expr::Kind::Name ||
        expression.left->rare->deferred_generic_signature || work_ || program_.expansion_constant_reads) return {};
    const auto found = projections_.find(&expression);
    if (found == projections_.end()) return {};
    const auto* cell = lookup_mutable(*expression.left);
    if (!cell || cell->type_only) return {};
    auto& cache = found->second.types;
    if (cache.owner != cell->value.type) cache = {cell->value.type, {}};
    auto& type = cache.result[decay];
    if (!type) type = classify_expression(expression, decay);
    return type;
}

TypePtr Evaluator::classify_expression(const Expr& expression, bool decay) {
    return classify_source_type(expression, decay,
        [&](const Expr& source, bool child_decay, const auto& type_of) {
            return expression_type_step(source, child_decay, type_of);
        }, [&] { return resource_exhausted_; });
}

IntegerType Evaluator::integer_type(const TypePtr& type) const {
    if (is_integer(type)) {
        auto& shape = integer_shapes_[static_cast<std::size_t>(type->builtin)];
        if (!shape.bits) shape = evaluation_integer_type(type, program_.address_bits);
        return shape;
    }
    return evaluation_integer_type(type, program_.address_bits);
}

// Arithmetic value types carry no source qualifiers or nominal identity.
const TypePtr& Evaluator::integer_value_type(BuiltinType kind) {
    auto& type = integer_value_types_[static_cast<std::size_t>(kind)];
    if (!type) type = builtin_type(kind);
    return type;
}

BuiltinType Evaluator::integer_kind(IntegerType type) {
    if (type.is_bool) return BuiltinType::Bool;
    return type.bits == 8 ? (type.is_signed ? BuiltinType::I8 : BuiltinType::U8)
                    : type.bits == 16 ? (type.is_signed ? BuiltinType::I16 : BuiltinType::U16)
                    : type.bits == 32 ? (type.is_signed ? BuiltinType::I32 : BuiltinType::U32)
                    : type.bits == 64 ? (type.is_signed ? BuiltinType::I64 : BuiltinType::U64)
                                     : (type.is_signed ? BuiltinType::I128 : BuiltinType::U128);
}

TypePtr Evaluator::builtin_integer(IntegerType type) {
    return builtin_type(integer_kind(type));
}

BuiltinType Evaluator::arithmetic_integer_kind(IntegerType shape,
        const TypePtr& left, IntegerType lhs, const TypePtr& right, IntegerType rhs) {
    const auto matches = [&](IntegerType candidate) {
        return candidate.bits >= 32 && candidate.bits == shape.bits &&
               candidate.is_signed == shape.is_signed;
    };
    if (is_integer(left) && matches(lhs)) return left->builtin;
    if (is_integer(right) && matches(rhs)) return right->builtin;
    return integer_kind(shape);
}

TypePtr Evaluator::arithmetic_integer_result(IntegerType shape,
                                  const TypePtr& left,
                                  const TypePtr& right) const {
    return builtin_type(arithmetic_integer_kind(shape, left, integer_type(left), right, integer_type(right)));
}

TypePtr Evaluator::common_floating_type(const TypePtr& left,
                              const TypePtr& right) const {
    if (!is_floating(left)) return right;
    if (!is_floating(right)) return left;
    const auto left_bits = left->builtin == BuiltinType::Fptr
        ? program_.address_bits : type_bits(left);
    const auto right_bits = right->builtin == BuiltinType::Fptr
        ? program_.address_bits : type_bits(right);
    return left_bits >= right_bits ? left : right;
}

EvalValue Evaluator::object_pointer(const EvalValue& value, bool read_only) {
    EvalValue result{UInt128{}, pointer_type(clone_type(value.type))};
    EvalMetaPointer pointer;
    pointer.mutable_buffer = value.extra().object;
    pointer.view_length = value.extra().object->data.size();
    if (read_only) pointer.protect_view();
    result.edit().meta_pointer = std::move(pointer);
    return result;
}

bool Evaluator::flat_code_addresses(SourceLocation location) {
    if (program_.evaluation_layout.code_addresses == CodeAddressRepresentation::Flat &&
        program_.address_bits != 0 && program_.address_bits <= 128) return true;
    fail(location, "target does not provide numeric code-address representation for translation-time evaluation");
    return false;
}

bool Evaluator::known_truth(const EvalValue& value, SourceLocation location) {
    if (value.extra().label_address) {
        fail(location, "emitted code addresses cannot be inspected during translation-time evaluation");
        return false;
    }
    if (value.extra().tokens || value.extra().bytes || value.extra().buffer || value.extra().object ||
        (!is_integer(value.type) && !is_floating(value.type) && !value.pointer())) {
        fail(location, "translation-time condition requires a scalar value");
        return false;
    }
    if (!address_truth_known(value, location) || !floating_truth_permitted(value, location)) return false;
    return !value.extra().meta_pointer || live_meta_pointer(value, location);
}

// Whether evaluation knows if a pointer is null: the address of an
// object or function is not, unless a weak declaration lets linking
// leave it null.
bool Evaluator::address_truth_known(const EvalValue& value, SourceLocation location) {
    if (!value.extra().address || value.extra().address->kind == AddressConstant::Kind::Absolute) return true;
    const auto place = address_place(value, location);
    if (!place) return false;
    if (place_may_be_null(*place)) {
        fail(location, weak_null_error(*place));
        return false;
    }
    return true;
}

} // namespace cross
