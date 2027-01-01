// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_values.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

std::optional<std::uint32_t> fixed_array_bound_value(Expr::IntegerConstant value, unsigned address_bits);

template<class Visitor>
void visit_source_expressions(const Expr* root, Visitor&& visitor);

const Expr* first_unrepresentable_literal(const Expr& root, unsigned address_bits);

const char* source_literal_error(const Expr& node, unsigned address_bits);

constexpr const char* unrepresentable_integer_literal =
    "integer literal is not representable in its type";

constexpr const char* invalid_floating_literal =
    "floating literal is invalid or not representable";

std::string literal_diagnostic(const Expr& node, std::string_view reason);

void complete_listed_array(const TypePtr& type, const Expr* initializer, const FunctionDecl* owner,
                           Program& program, const GenericExpansionState& state);

void complete_listed_arrays(Program& program, const GenericExpansionState& state, std::size_t first);

const ObjectDecl& lift_string_object(Program& program, std::unique_ptr<Expr> literal,
    std::string unit, std::shared_ptr<const FunctionScopeIdentity> scope);

const ObjectDecl* emitted_string(Program& program, const StringLiteralStorage* literal,
                                 const FunctionScopeIdentity* scope);

AddressConstant string_address(Program& program, const EvalValue& value);

// The type that the suffix of a floating literal names and the suffix's
// length: f64 and zero without one.
struct FloatingSuffix {
    BuiltinType type{BuiltinType::F64};
    std::size_t length{};
};
FloatingSuffix floating_suffix(std::string_view text);

floating::Format floating_format(BuiltinType type, unsigned address_bits);

std::optional<EvalValue> parse_floating_value(const Expr& expression,
                                             unsigned address_bits);

IntegerType evaluation_integer_type(const TypePtr& type, unsigned address_bits);

// An integer or floating type, for deciding which values a conversion keeps.
struct Arithmetic {
    bool floating{};
    IntegerType integer;
    floating::Format format{};
    unsigned rank{};
    unsigned precision{};
};

std::optional<Arithmetic> arithmetic_type(const TypePtr& type, unsigned address_bits);

bool constant_fits(const EvalValue& value, const Arithmetic& target, const Program& program);

std::optional<Expr::IntegerConstant> integer_literal_constant(const Expr& expression, unsigned address_bits);

std::optional<EvalValue> parse_integer_value(const Expr& expression, unsigned address_bits);

TypePtr source_string_type(const Expr& expression, bool decay);

bool invalid_layout_query_type(const TypePtr& type, const Program& program,
                               bool size_query, bool array_element = false);

bool signed_integer_type(const TypePtr& type);

std::string literal_suffix(const TypePtr& type);

// Each expression in a tree, parents first. Member names and the record of
// $::offsetof are not value names; types in casts and layout queries carry
// their bound expressions.
template <typename Visitor>
void visit_source_expressions(const Expr* root, Visitor&& visitor) {
    std::vector<const Expr*> pending{root};
    std::vector<const Type*> types;
    const auto type_bounds = [&](const TypePtr& type) {
        for (auto* current = type.get(); current; current = current->element ? current->element.get()
                                                                              : current->pointee.get()) {
            if (std::find(types.begin(), types.end(), current) != types.end()) break;
            types.push_back(current);
            if (current->array_bound) pending.push_back(current->array_bound.get());
            if (current->rare->vector_bound) pending.push_back(current->rare->vector_bound.get());
        }
    };
    while (!pending.empty()) {
        const auto* expression = pending.back();
        pending.pop_back();
        if (!expression) continue;
        visitor(*expression);
        type_bounds(expression->type);
        for (const auto& argument : expression->rare->generic_arguments) {
            type_bounds(argument.type);
            pending.push_back(argument.value.get());
        }
        for (const auto& entry : expression->initializer_entries) {
            pending.push_back(entry.value.get());
            for (const auto& designator : entry.designators)
                for (const auto* bound : designator.bounds()) pending.push_back(bound->get());
        }
        for (const auto& argument : expression->arguments) pending.push_back(argument.get());
        pending.push_back(expression->third.get());
        const bool member = expression->kind == Expr::Kind::Binary &&
            (expression->text == "member" || expression->text == "pointer_member");
        if (!member) pending.push_back(expression->right.get());
        pending.push_back(expression->left.get());
    }
}

} // namespace cross
