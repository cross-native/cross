// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_constraints.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cross {

EvaluationTask<void> normalize_automatic_array_bound_async(VariableDecl& declaration, const FunctionDecl* caller,
    Program& program, Diagnostics& diagnostics,
    std::span<const std::pair<NameKey, TypePtr>> local_types);

EvaluationTask<EvaluationInitializerTypePlan> initializer_entry_types_async(
    Program& program, const Expr& source, const TypePtr& destination);

bool same_initializer_type(const TypePtr& value, const TypePtr& destination);

TypePtr initializer_child_type(const Program& program, const TypePtr& parent,
                               const Expr::InitializerDesignator* designator,
                               std::size_t position);

TypePtr initializer_entry_type(const Program& program, const TypePtr& destination,
                               const Expr::InitializerEntry& entry, std::size_t& cursor);

// Calls `visit(list, destination)` for a brace list that initializes a
// `destination` and for each brace list nested in it, outer lists first.
template<class Visit>
void visit_initializer_lists(Expr& initializer, const TypePtr& destination, const Program& program,
                             const Visit& visit) {
    if (!destination || initializer.kind != Expr::Kind::AggregateInitializer) return;
    visit(initializer, destination);
    if (destination->kind != Type::Kind::Record && destination->kind != Type::Kind::Array) return;
    std::size_t cursor{};
    for (auto& entry : initializer.initializer_entries) {
        if (!entry.value || entry.base) continue;
        const auto child = initializer_entry_type(program, destination, entry, cursor);
        if (entry.value->kind == Expr::Kind::AggregateInitializer)
            visit_initializer_lists(*entry.value, child, program, visit);
    }
}

// The error of the first brace list with an entry that gives a record,
// union, or array a scalar, or a string unless it is a u8 array: C would
// elide that aggregate's braces.
template<class TypeOf>
std::optional<std::pair<SourceLocation, std::string>> initializer_elision_error(const Expr& initializer,
    const TypePtr& destination, const Program& program, const TypeOf& type_of) {
    std::optional<std::pair<SourceLocation, std::string>> issue;
    visit_initializer_lists(const_cast<Expr&>(initializer), destination, program,
        [&](const Expr& list, const TypePtr& type) {
        if (issue || (type->kind != Type::Kind::Record && type->kind != Type::Kind::Array)) return;
        std::size_t cursor{};
        for (const auto& entry : list.initializer_entries) {
            if (!entry.value || entry.base) continue;
            const auto child = initializer_entry_type(program, type, entry, cursor);
            if (!child || (child->kind != Type::Kind::Record && child->kind != Type::Kind::Array) ||
                entry.value->kind == Expr::Kind::AggregateInitializer) continue;
            const auto value = type_of(*entry.value);
            const bool byte_array = child->kind == Type::Kind::Array && child->element &&
                child->element->kind == Type::Kind::Builtin && child->element->builtin == BuiltinType::U8;
            if (!value || !(is_scalar(value) || value->kind == Type::Kind::Function ||
                            (entry.value->kind == Expr::Kind::String && !byte_array))) continue;
            const auto hint = child->kind == Type::Kind::Array
                ? "enclose the elements in braces or use {} for an all-zero array"
                : "C brace elision is not supported";
            issue.emplace(entry.value->location, "'" + type_name(child) +
                "' needs its own brace list, got '" + type_name(value) + "' (" + hint + ")");
            return;
        }
    });
    return issue;
}

// Marks the base of each brace list in an initializer of a `destination`:
// the first entry, without a designator, whose value is neither a brace list
// nor a string and has the list's own type. `type_of` gives an expression's
// type without array decay. The list `{0}` zeroes what starts with an
// aggregate, as in C: its entry becomes an empty list.
template<class TypeOf>
void mark_initializer_bases(Expr& initializer, const TypePtr& destination, const Program& program,
                            const TypeOf& type_of) {
    visit_initializer_lists(initializer, destination, program, [&](Expr& list, const TypePtr& type) {
        if ((type->kind != Type::Kind::Record && type->kind != Type::Kind::Array &&
             type->kind != Type::Kind::Vector) ||
            list.initializer_entries.empty()) return;
        auto& entry = list.initializer_entries.front();
        if (!entry.value || !entry.designators.empty() ||
            entry.value->kind == Expr::Kind::AggregateInitializer || entry.value->kind == Expr::Kind::String) return;
        if (list.initializer_entries.size() == 1 && entry.value->kind == Expr::Kind::Integer && entry.value->text == "0") {
            const auto first = initializer_child_type(program, type, nullptr, 0);
            if (first && (first->kind == Type::Kind::Record || first->kind == Type::Kind::Array ||
                          first->kind == Type::Kind::Vector)) {
                auto empty = std::make_unique<Expr>();
                empty->kind = Expr::Kind::AggregateInitializer;
                empty->location = entry.value->location;
                entry.value = std::move(empty);
            }
            return;
        }
        const auto value = type_of(*entry.value);
        if (value && value->kind != Type::Kind::Generic && same_initializer_type(value, type)) entry.base = true;
    });
}

// The error of a record list's first entry, without a designator, whose
// record value has neither the list's type nor a record type, as its first
// member would.
template<class TypeOf>
std::optional<std::pair<SourceLocation, std::string>> initializer_base_error(const Expr& initializer,
    const TypePtr& destination, const Program& program, const TypeOf& type_of) {
    std::optional<std::pair<SourceLocation, std::string>> issue;
    visit_initializer_lists(const_cast<Expr&>(initializer), destination, program,
        [&](const Expr& list, const TypePtr& type) {
        if (issue || type->kind != Type::Kind::Record || list.initializer_entries.empty()) return;
        const auto& entry = list.initializer_entries.front();
        if (entry.base || !entry.value || !entry.designators.empty() ||
            entry.value->kind == Expr::Kind::AggregateInitializer) return;
        // A record member takes only its own record type, which the ordinary
        // conversion check reports.
        const auto value = type_of(*entry.value);
        const auto member = initializer_child_type(program, type, nullptr, 0);
        if (value && value->kind == Type::Kind::Record && member && member->kind != Type::Kind::Generic &&
            member->kind != Type::Kind::Record)
            issue.emplace(entry.value->location, "a first entry of type '" + type_name(value) +
                "' is neither a base of type '" + type_name(type) + "' nor a value of its first member");
    });
    return issue;
}

// The bound that the base of a brace list gives an array whose bound is
// omitted: that of its array value, or a u8 array's string with its zero.
template<class TypeOf>
std::optional<std::uint64_t> initializer_base_extent(const Expr& list, const TypePtr& destination,
                                                     const TypeOf& type_of) {
    if (list.kind != Expr::Kind::AggregateInitializer || list.initializer_entries.empty() || !destination ||
        destination->kind != Type::Kind::Array) return std::nullopt;
    const auto& entry = list.initializer_entries.front();
    if (!entry.value || !entry.designators.empty()) return std::nullopt;
    if (entry.value->kind == Expr::Kind::String && destination->element &&
        destination->element->kind == Type::Kind::Builtin && destination->element->builtin == BuiltinType::U8) {
        const auto text = entry.value->rare->string_value.empty() ? decode_string_literal(entry.value->text)
            : std::optional<std::string>(entry.value->rare->string_value);
        if (text) return text->size() + 1;
    }
    if (!entry.base) return std::nullopt;
    const auto type = type_of(*entry.value);
    if (type && type->kind == Type::Kind::Array && type->lanes) return type->lanes;
    return std::nullopt;
}

EvaluationTask<bool> normalize_initializer_indices_async(Expr& source,
    std::vector<const Expr*>& deferred, std::span<const std::pair<NameKey, TypePtr>> types,
    const SourceConstantQuery& constant, const SourceReport& report);

bool complete_source_array_extent(const TypePtr& type, std::uint64_t count,
    Program& program, SourceLocation location, const SourceReport& report);

EvaluationTask<bool> prepare_inferred_array_async(VariableDecl& declaration, Program& program,
    std::span<const std::pair<NameKey, TypePtr>> types, const SourceConstantQuery& constant,
    const SourceReport& report, bool invocation);

void infer_initializer_array_bound(TypePtr& type, const Expr* initializer,
                                   Diagnostics& diagnostics,
                                   const std::function<TypePtr(const Expr&)>& type_of = {});

} // namespace cross
