// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_lookup.hpp"

#include <memory>
#include <optional>

namespace cross {

// This checks portable source shape, not materializer availability or physical
// sink representation. In particular, a target's sink type need not be uptr.
template<class TypeOf>
std::optional<SourceExpressionIssue> source_patch_intrinsic_error(
    const Expr& call, const Program& program, const FunctionDecl* caller, const TypeOf& type_of) {
    if (!patch_intrinsic(call)) return {};
    if (call.arguments.empty() || call.arguments.size() > 2)
        return SourceExpressionIssue{call.location, "$::patch requires an initial value and optional address sink"};
    const auto& initial = *call.arguments.front();
    if (const auto type = type_of(initial, true); type && type->kind != Type::Kind::Generic && !is_scalar(type))
        return SourceExpressionIssue{initial.location, "$::patch initial value must have scalar type"};
    if (call.arguments.size() == 1) return {};
    const auto& sink = *call.arguments[1];
    if (const auto type = type_of(sink, false); type && type->kind != Type::Kind::Generic && !is_scalar(type))
        return SourceExpressionIssue{sink.location, "$::patch address sink must designate a scalar subobject"};
    const Expr* selected = &sink;
    while (selected) {
        if (const auto type = type_of(*selected, false); type &&
            (type->is_const || type->is_volatile || type->is_atomic || type->is_restrict))
            return SourceExpressionIssue{selected->location, "$::patch address sink must be unqualified and non-atomic"};
        if (selected->kind == Expr::Kind::Parenthesized && selected->left) {
            selected = selected->left.get();
            continue;
        }
        if (selected->kind == Expr::Kind::Name) {
            // Leave unresolved names to the ordinary source-name validator.
            if (!type_of(*selected, false)) return {};
            switch (source_object_declaration(*selected, program, caller).storage) {
            case SourceObjectStorage::Static: return {};
            case SourceObjectStorage::ThreadLocal:
                return SourceExpressionIssue{selected->location, "$::patch address sink cannot designate thread-local storage"};
            default:
                return SourceExpressionIssue{selected->location, "$::patch address sink must designate a static-duration object"};
            }
        }
        if (selected->kind != Expr::Kind::Binary || !selected->left || !selected->right ||
            (selected->text != "member" && selected->text != "index"))
            return SourceExpressionIssue{selected->location,
                "$::patch address sink must be a static object followed only by direct member or constant array selections"};
        if (selected->text == "member") {
            const auto* member = source_record_member(*selected, program,
                [&](const Expr& node) { return type_of(node, false); });
            if (member && member->bit_width)
                return SourceExpressionIssue{selected->location, "$::patch address sink cannot designate a bit-field"};
        } else {
            const auto base = type_of(*selected->left, false);
            if (base && base->kind != Type::Kind::Generic && base->kind != Type::Kind::Array)
                return SourceExpressionIssue{selected->location, "$::patch array sink requires a direct array object"};
        }
        selected = selected->left.get();
    }
    return {};
}

template<class TypeOf>
std::optional<SourceExpressionIssue> source_staging_intrinsic_error(const Expr& call, const TypeOf& type_of) {
    if (const auto* reason = staging_intrinsic_arity_error(call))
        return SourceExpressionIssue{call.location, reason};
    if (staging_intrinsic(call) == StagingIntrinsic::Runtime &&
        is_meta_type(type_of(*call.arguments.front())))
        return SourceExpressionIssue{call.location, "meta values cannot enter runtime expressions"};
    return {};
}

template<class TypeOf>
TypePtr atomic_query_type(const Expr& call, const TypeOf& type_of) {
    if (call.type) return call.type;
    if (call.arguments.size() != 1) return {};
    // No lvalue read or array/function decay belongs to this type query.
    return type_of(*call.arguments.front(), false);
}

// A floating intrinsic takes operands of one floating type, its result type.
// The target decides which floating types have an inline form.
template<class TypeOf>
std::optional<SourceExpressionIssue> source_floating_intrinsic_error(
    const Expr& call, const TypeOf& type_of) {
    const auto operation = floating_intrinsic(call);
    if (operation == FloatingIntrinsic::None) return std::nullopt;
    const auto& name = call.left->text;
    const auto arity = floating_intrinsic_arity(operation);
    if (call.arguments.size() != arity)
        return SourceExpressionIssue{call.location,
            name + (arity == 1 ? " requires one argument" : " requires two arguments")};
    TypePtr first;
    for (const auto& argument : call.arguments) {
        const auto type = type_of(*argument, true);
        if (!type || type->kind == Type::Kind::Generic) continue;
        if (!is_floating(type))
            return SourceExpressionIssue{argument->location, name + " requires floating operands"};
        if (!first) first = type;
        else if (first->builtin != type->builtin)
            return SourceExpressionIssue{argument->location,
                name + " requires operands of one floating type"};
    }
    return std::nullopt;
}

// A bit intrinsic takes integer operands of any width; every target has an
// inline form.
template<class TypeOf>
std::optional<SourceExpressionIssue> source_bit_intrinsic_error(
    const Expr& call, const TypeOf& type_of) {
    const auto operation = bit_intrinsic(call);
    if (operation == BitIntrinsic::None) return std::nullopt;
    const auto& name = call.left->text;
    const auto arity = bit_intrinsic_arity(operation);
    if (call.arguments.size() != arity)
        return SourceExpressionIssue{call.location,
            name + (arity == 1 ? " requires one argument" : " requires two arguments")};
    for (const auto& argument : call.arguments) {
        const auto type = type_of(*argument, true);
        if (!type || type->kind == Type::Kind::Generic) continue;
        if (!is_integer(type) || type->builtin == BuiltinType::Bool)
            return SourceExpressionIssue{argument->location, name + " requires integer operands"};
    }
    return std::nullopt;
}

template<class TypeOf>
std::optional<SourceExpressionIssue> source_memory_intrinsic_error(
    const Expr& call, const TypeOf& type_of) {
    const auto operation = memory_intrinsic(call);
    if (operation == MemoryIntrinsic::None) return std::nullopt;
    const auto& name = call.left->text;
    if (call.arguments.size() != 3)
        return SourceExpressionIssue{call.location, name + " requires three arguments"};
    for (unsigned index = 0; index < 3; ++index) {
        const auto& argument = *call.arguments[index];
        const auto type = type_of(argument, true);
        if (!type || type->kind == Type::Kind::Generic) continue;
        if (index == 2 || (index == 1 && operation == MemoryIntrinsic::Set)) {
            if (!is_integer(type) && !is_floating(type))
                return SourceExpressionIssue{argument.location, name + " requires an arithmetic " +
                    (index == 2 ? "count" : "value")};
            continue;
        }
        if (type->kind != Type::Kind::Pointer || !type->pointee ||
            type->pointee->kind == Type::Kind::Function)
            return SourceExpressionIssue{argument.location, name + " requires object pointers"};
        auto pointee = type->pointee;
        if (index == 0 && pointee->is_const)
            return SourceExpressionIssue{argument.location, name + " destination is const"};
        // Array qualification applies to its elements.
        while (pointee) {
            if (pointee->is_volatile || pointee->is_atomic)
                return SourceExpressionIssue{argument.location,
                    name + " does not accept volatile or atomic pointees"};
            if (index == 0 && pointee->is_const)
                return SourceExpressionIssue{argument.location, name + " destination is const"};
            pointee = pointee->kind == Type::Kind::Array ? pointee->element : nullptr;
        }
    }
    return std::nullopt;
}

enum class SourceValidationPhase { Definition, Invocation };

struct PreparedObjectInitializer {
    std::unique_ptr<Expr> source;
    TypePtr type;
    EvaluationInitializerPlan plan;
};

bool label_matches(const Statement& candidate, const NameKey& key, const LabelBinding& binding);

} // namespace cross
