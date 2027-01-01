// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/builtin_registry.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/source_type_query.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <optional>
#include <string_view>

namespace cross {

TypePtr call_reflection_result_type(std::string_view name);

TypePtr reflection_result_type(std::string_view name);

template <typename TypeOf>
TypePtr translation_intrinsic_type(const Expr& expression, bool procedural, TypeOf&& type_of) {
    if (expression.kind != Expr::Kind::Call || !expression.left ||
        expression.left->kind != Expr::Kind::Name) return {};
    if (is_machine_builtin_name(expression.left->text)) return builtin_type(BuiltinType::Void);
    switch (control_intrinsic(expression)) {
    case ControlIntrinsic::Expect:
        return expression.arguments.empty() ? TypePtr{} : type_of(*expression.arguments.front());
    case ControlIntrinsic::Assume: case ControlIntrinsic::Unreachable: case ControlIntrinsic::Trap:
    case ControlIntrinsic::VariadicStart:
        return builtin_type(BuiltinType::Void);
    case ControlIntrinsic::ReturnAddress: case ControlIntrinsic::StackAddress:
        return builtin_type(BuiltinType::Uptr);
    case ControlIntrinsic::VariadicNext:
        return variadic_read_type(expression.type);
    case ControlIntrinsic::VariadicCopy:
        return pointer_type(builtin_type(BuiltinType::Void));
    case ControlIntrinsic::None: break;
    }
    if (memory_intrinsic(expression) != MemoryIntrinsic::None)
        return expression.arguments.empty() ? TypePtr{} : atomic_value_type(type_of(*expression.arguments.front()));
    if (floating_intrinsic(expression) != FloatingIntrinsic::None)
        return expression.arguments.empty() ? TypePtr{} : type_of(*expression.arguments.front());
    if (const auto operation = bit_intrinsic(expression); operation != BitIntrinsic::None) {
        if (bit_count_intrinsic(operation)) return builtin_type(BuiltinType::U32);
        return expression.arguments.empty() ? TypePtr{}
                                            : atomic_value_type(type_of(*expression.arguments.front()));
    }
    switch (atomic_builtin(expression)) {
    case AtomicBuiltin::Store: case AtomicBuiltin::ThreadFence: case AtomicBuiltin::SignalFence:
        return builtin_type(BuiltinType::Void);
    case AtomicBuiltin::CompareExchange: case AtomicBuiltin::IsLockFree:
        return builtin_type(BuiltinType::Bool);
    case AtomicBuiltin::None: break;
    default: {
        const auto pointer = expression.arguments.empty() ? TypePtr{} : type_of(*expression.arguments.front());
        return pointer && pointer->kind == Type::Kind::Pointer ? atomic_value_type(pointer->pointee) : TypePtr{};
    }
    }
    if (procedural && (expression.left->text == "$::syntax::at" ||
        expression.left->text == "$::meta::extension_match")) return syntax_match_type();
    if (procedural && expression.left->text == "$::syntax::node") return syntax_type();
    if (procedural && expression.left->text == "$::syntax::context") return context_type();
    if (procedural && (expression.left->text == "$::syntax::span" ||
        expression.left->text == "$::syntax::capture_span" ||
        expression.left->text == "$::meta::span" ||
        expression.left->text == "$::meta::node_span")) return span_type();
    if (procedural && (expression.left->text == "$::syntax::error" ||
        expression.left->text == "$::syntax::warning" ||
        expression.left->text == "$::syntax::note" ||
        expression.left->text == "$::meta::error" || expression.left->text == "$::meta::warning" ||
        expression.left->text == "$::meta::note")) return builtin_type(BuiltinType::Void);
    if (procedural && expression.left->text == "$::meta::spelling") return bytes_type();
    if (procedural && expression.left->text == "$::meta::children") return tokens_type();
    if (procedural && (expression.left->text == "$::meta::token" ||
        expression.left->text == "$::meta::group")) return tokens_type();
    if (procedural && expression.left->text == "$::meta::delimiter")
        return pointer_type(builtin_type(BuiltinType::U8, true));
    if (procedural && expression.left->text == "$::syntax::count") return builtin_type(BuiltinType::Uptr);
    if (procedural && expression.left->text == "$::syntax::is_variant")
        return builtin_type(BuiltinType::Bool);
    if (procedural && (expression.left->text == "$::syntax::input" ||
        expression.left->text == "$::syntax::capture")) return tokens_type();
    if (procedural && expression.left->text == "$::meta::tokens") return tokens_type();
    if (procedural && expression.left->text == "$::meta::call_site") return tokens_type();
    if (procedural && expression.left->text == "$::meta::gensym") return tokens_type();
    if (auto reflection = reflection_result_type(expression.left->text)) return reflection;
    if (procedural && (expression.left->text == "$::meta::child" ||
        expression.left->text == "$::meta::replace_child")) return syntax_type();
    if (procedural && expression.left->text == "$::meta::child_count")
        return builtin_type(BuiltinType::Uptr);
    if (procedural && (expression.left->text == "$::meta::is_kind" ||
        expression.left->text == "$::meta::is_production" ||
        expression.left->text == "$::meta::is_extension"))
        return builtin_type(BuiltinType::Bool);
    if (auto call = call_reflection_result_type(expression.left->text)) return call;
    if (expression.left->text == "$::embed") return bytes_type();
    if (expression.left->text == "$::io::write") return builtin_type(BuiltinType::Void);
    if (expression.left->text == "$::meta::len")
        return builtin_type(BuiltinType::Uptr);
    if (expression.left->text == "$::meta::alloc")
        return buffer_type();
    if (expression.left->text == "$::meta::cap")
        return builtin_type(BuiltinType::Uptr);
    if (expression.left->text == "$::meta::freeze")
        return bytes_type();
    if (expression.left->text == "$::meta::data") {
        if (expression.arguments.size() != 1U) return {};
        const auto sequence = type_of(*expression.arguments.front());
        if (!sequence || (sequence->kind != Type::Kind::Bytes &&
                          sequence->kind != Type::Kind::Buffer)) return {};
        return pointer_type(builtin_type(BuiltinType::U8,
            sequence->kind == Type::Kind::Bytes));
    }
    if (expression.left->text == "$::meta::at" ||
        expression.left->text == "$::meta::slice" ||
        expression.left->text == "$::meta::concat") {
        if (expression.arguments.empty()) return {};
        const auto sequence = type_of(*expression.arguments.front());
        if (!sequence || (sequence->kind != Type::Kind::Bytes &&
                          sequence->kind != Type::Kind::Tokens)) return {};
        return expression.left->text == "$::meta::at" &&
               sequence->kind == Type::Kind::Bytes
            ? builtin_type(BuiltinType::U8) : sequence;
    }
    if (procedural && expression.left->text == "$::meta::parse")
        return expression.arguments.size() == 3U ? syntax_type() : tokens_type();
    if ((expression.left->text == "$::eval" || expression.left->text == "$::runtime") &&
        expression.arguments.size() == 1) return type_of(*expression.arguments.front());
    if (patch_intrinsic(expression) && !expression.arguments.empty() && expression.arguments.size() <= 2)
        return type_of(*expression.arguments.front());
    return {};
}

std::optional<TokenKind> meta_lexical_kind(std::string_view name);

TypePtr conditional_meta_type(const TypePtr& left, const TypePtr& right);

// The integer expression whose source-constant zero makes `source` a null
// pointer constant for the pointer type `destination`: an integer source, or
// the integer operand of a cast to `void *`.
template<class TypeOf>
const Expr* null_pointer_operand(const Expr& source, const TypePtr& source_type,
                                 const TypePtr& destination, const TypeOf& type_of) {
    if (!destination || destination->kind != Type::Kind::Pointer) return nullptr;
    if (is_integer(source_type)) return &source;
    const auto* operand = void_pointer_cast_operand(source);
    return operand && is_integer(type_of(*operand)) ? operand : nullptr;
}

TypePtr conditional_pointer_type(const TypePtr& left, const TypePtr& right,
                                 const Expr& yes, const Expr& no);

TypePtr infer_generic_actual(const Expr& expression,
                             const FunctionDecl* caller,
                             Program& program,
                             const GenericExpansionState& state,
                             bool decay = true,
                             SourceTypeMemo* memo = nullptr);

// The enumeration that an expression names a value of for -Wenum-conversion:
// its own type, or that of the left operand of `+`, `-`, `|`, `&` or `^`.
template<class TypeOf>
TypePtr named_enumeration(const Expr& expression, const TypeOf& type_of) {
    for (const auto* node = &expression;; node = node->left.get()) {
        if (auto own = type_of(*node); own && own->kind == Type::Kind::Builtin && !own->nominal_name.empty()) return own;
        const bool from_left = node->kind == Expr::Kind::Parenthesized ||
            (node->kind == Expr::Kind::Unary && node->text == "~") ||
            (node->kind == Expr::Kind::Binary && (node->text == "+" || node->text == "-" || node->text == "|" ||
             node->text == "&" || node->text == "^"));
        if (!from_left || !node->left) return {};
    }
}

template<class TypeOf>
const char* source_layout_query_error(const Expr& node, const TypePtr& queried,
                                      const Program& program, const TypeOf& type_of) {
    if (contains_meta_type(queried)) return "meta values have no runtime size or alignment";
    const bool size_query = node.kind == Expr::Kind::Sizeof;
    // An explicitly written type has no object initializer or captured VLA
    // extent to complete an omitted bound. Retained bound expressions may still
    // need their ordinary required-expression preparation.
    if (size_query && node.type) {
        for (auto array = queried; array && array->kind == Type::Kind::Array; array = array->element)
            if (array->lanes == 0 && !array->array_bound)
                return "sizeof requires a complete object type with fixed size";
    }
    if (invalid_layout_query_type(queried, program, size_query))
        return size_query ? "sizeof requires a complete object type with fixed size"
                          : "$::alignof requires a complete object type";
    if (!node.type && node.left) {
        const auto* member = source_record_member(*node.left, program, type_of);
        if (member && member->bit_width)
            return size_query ? "sizeof cannot be applied to a bit-field"
                              : "$::alignof cannot be applied to a bit-field";
    }
    return nullptr;
}

template<class TypeOf>
const Expr* invalid_unquote_argument(const Expr& quote, const TypeOf& type_of) {
    for (const auto& argument : quote.arguments) {
        const auto type = type_of(*argument);
        if (!type || (type->kind != Type::Kind::Tokens && type->kind != Type::Kind::Syntax))
            return argument.get();
    }
    return nullptr;
}

} // namespace cross
