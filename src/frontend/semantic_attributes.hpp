// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace cross {

const Attribute* function_entity_attribute(const Program& program,
    const FunctionDecl& function, std::string_view name);

bool no_caller(const Program& program, const FunctionDecl& function);

bool same_object_entity(const ObjectDecl& left, const ObjectDecl& right);

const Attribute* object_entity_attribute(const Program& program, const ObjectDecl& object,
                                         std::string_view name);

template <typename Visitor>
void visit_initializer_children(Expr& expression, Visitor&& visitor) {
    for (auto& entry : expression.initializer_entries) {
        for (auto& designator : entry.designators) {
            for (auto* bound : designator.bounds()) if (*bound) visitor(*bound);
        }
        if (entry.value) visitor(entry.value);
    }
}

template <typename Visitor>
void visit_initializer_children(const Expr& expression, Visitor&& visitor) {
    for (const auto& entry : expression.initializer_entries) {
        for (const auto& designator : entry.designators) {
            for (const auto* bound : designator.bounds()) if (*bound) visitor(**bound);
        }
        if (entry.value) visitor(*entry.value);
    }
}

void merge_declaration_attributes(Program& program, Diagnostics& diagnostics);

std::optional<std::string> function_attribute_error(const Attribute& attribute);

std::optional<std::string> function_attribute_conflict(const FunctionDecl& function);

std::optional<unsigned> alignment_value(const Expr::IntegerConstant& value);

const Attribute* malformed_tail_return(const Statement& statement);

bool table_attribute(std::string_view name);

bool validate_attribute_names(const Program& program,
                              Diagnostics& diagnostics, unsigned jobs);

} // namespace cross
