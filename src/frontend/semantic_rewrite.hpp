// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_values.hpp"

#include <memory>
#include <string_view>

namespace cross {

void replace_eval_value(std::unique_ptr<Expr>& expression, const EvalValue& value, Program* static_program = nullptr);

bool contains_layout_query(const Expr& expression);

bool contains_relocation_candidate(const Expr& expression,
                                   const Program& program,
                                   std::string_view source_namespace);

void materialize_eval_value(std::unique_ptr<Expr>& expression, const EvalValue& value,
                            Diagnostics& diagnostics, bool required, Program* static_program = nullptr);

void replace_required_integer(std::unique_ptr<Expr>& expression,
    const EvalValue& value, unsigned address_bits);

EvaluationTask<bool> rewrite_required_integer_async(std::unique_ptr<Expr>& expression,
                              const FunctionDecl* caller, Program& program,
                              Diagnostics& diagnostics,
                              const TypePtr& destination = {});

EvaluationTask<bool> rewrite_required_scalar_initializer_async(std::unique_ptr<Expr>& expression,
                               const FunctionDecl* caller, Program& program,
                               Diagnostics& diagnostics,
                               TypePtr destination,
                               const LayoutQuery* size_of = nullptr,
                               const LayoutQuery* align_of = nullptr,
                               std::string_view source_namespace = {});

EvaluationTask<bool> fold_pointer_integer_initializer_async(std::unique_ptr<Expr>& expression,
                                      Program& program, Diagnostics& diagnostics,
                                      const FunctionDecl* caller,
                                      std::string_view source_namespace,
                                      const LayoutQuery* size_of = nullptr,
                                      const LayoutQuery* align_of = nullptr);

EvaluationTask<void> fold_relocation_offsets_async(std::unique_ptr<Expr>& expression,
                             Program& program, Diagnostics& diagnostics,
                             const LayoutQuery& size_of, const LayoutQuery& align_of,
                             std::string_view source_namespace,
                             const FunctionDecl* caller = nullptr, bool designator = false);

EvaluationTask<void> fold_patch_initial_offsets_async(Statement& statement, Program& program,
                                Diagnostics& diagnostics,
                                const LayoutQuery& size_of, const LayoutQuery& align_of,
                                std::string_view source_namespace,
                                const FunctionDecl* caller = nullptr);

enum class EvalCallRewrite { Fold, PreserveRoot };

EvaluationTask<void> rewrite_eval_expr_async(std::unique_ptr<Expr>& expression,
                       FunctionDecl* caller, Program& program,
                       Diagnostics& diagnostics,
                       bool opportunistic,
                       bool required_context = false,
                       bool runtime_context = false,
                       EvalCallRewrite call_rewrite = EvalCallRewrite::Fold);

EvaluationTask<void> fold_static_initializer_async(Expr& initializer, TypePtr type,
                             Program& program, Diagnostics& diagnostics,
                             const LayoutQuery* size_of = nullptr,
                             const LayoutQuery* align_of = nullptr,
                             std::string_view source_namespace = {},
                             const FunctionDecl* caller = nullptr);

EvaluationTask<void> rewrite_eval_statement_async(Statement& statement, FunctionDecl* caller,
                            Program& program, Diagnostics& diagnostics,
                            bool opportunistic);

} // namespace cross
