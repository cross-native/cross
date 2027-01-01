// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"

#include <functional>
#include <memory>
#include <string>

namespace cross {

bool evaluation_only(const FunctionDecl& function);

bool is_label_type(const TypePtr& type);

std::shared_ptr<const LabelAddressConstant> resolve_label_constant(
    const Expr& source, const FunctionDecl* caller, Program& program,
    std::string* error = nullptr, const std::function<bool(SourceLocation)>& work = {});

const char* label_address_error(const LabelAddressConstant& address);

std::unique_ptr<Expr> label_constant_expression(
    std::shared_ptr<const LabelAddressConstant> address, SourceLocation location);

void bind_label_conversions(std::unique_ptr<Expr>& root, const FunctionDecl* owner,
                            Program& program);

} // namespace cross
