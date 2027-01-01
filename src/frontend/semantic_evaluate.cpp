// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constants.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/semantic_warnings.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"
#include "frontend/vector_constraints.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

// Makes this evaluator run a [[checker]] function, whose warnings are
// controlled by `warning`, or are uncategorized without one.
void Evaluator::check_call(std::optional<Warning> warning) {
    checking_ = true;
    checker_warning_ = warning;
}

// A [[checker]] evaluator serves every call of its checker. Between calls
// it is suspended, so that other evaluators own the program's evaluation
// queries; each call resumes it with that call's context and budgets.
void Evaluator::suspend() {
    projections_.clear();
    record_layouts_.clear();
    plain_addresses_.reset();
    uninstall();
}

void Evaluator::resume(std::shared_ptr<const SyntaxContext> context) {
    install();
    macro_context_ = context;
    call_context_ = std::move(context);
    construction_contexts_.clear();
    charged_contexts_.clear();
    charged_environments_.clear();
    counted_asset_backings_.clear();
    token_bytes_ = 0;
    meta_bytes_ = 0;
    steps_ = 0;
    budget_diagnosed_ = false;
    context_unavailable_ = false;
    failure_location_ = {};
    failure_reason_.reset();
    failure_trace_.clear();
}

// Installs this evaluator's queries into the program, keeping the ones
// they replace for uninstall to restore.
void Evaluator::install() {
    installed_ = true;
    // An isolated proof owns its validation and accounting state.
    if (program_.expansion_constant_reads) program_.expansion_constant_reads->repeatable = false;
    previous_record_query_ = std::move(program_.evaluation_record_definition);
    inherited_record_query_ = previous_record_query_;
    previous_layout_preparation_ = std::move(program_.evaluation_prepare_layout);
    previous_layout_scope_ = std::move(program_.evaluation_layout_scope);
    program_.evaluation_layout_scope = layout_scope_;
    program_.evaluation_record_definition = [this](const NominalTypeKey& key) -> std::shared_ptr<const RecordDecl> {
        if (const auto found = record_views_->find(key); found != record_views_->end()) return found->second.definition;
        return inherited_record_query_ ? inherited_record_query_(key) : nullptr;
    };
    program_.evaluation_prepare_layout = [this](const TypePtr& type, EvaluationLayoutKind kind) -> EvaluationTask<bool> {
        const auto result = co_await prepare_layout_async(type, kind);
        if (result == Preparation::Deferred) fail_context(current_function_ ? current_function_->location : SourceLocation{});
        co_return result == Preparation::Ready;
    };
    previous_integer_query_ = std::move(program_.evaluation_required_integer);
    previous_generic_query_ = std::move(program_.evaluation_generic_value);
    program_.evaluation_generic_value = [this](const Expr& source, const TypePtr& destination,
        Diagnostics& diagnostics, const FunctionDecl* caller,
        std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context)
            -> EvaluationTask<EvaluationGenericValueResult> {
        co_return co_await generic_value_requirement_async(source, destination, diagnostics, caller, local_types, context);
    };
    program_.evaluation_required_integer = [this](const Expr& source, Diagnostics& diagnostics,
        const LayoutQuery& size_of, const LayoutQuery& align_of, std::string_view source_namespace,
        const FunctionDecl* caller, std::span<const std::pair<NameKey, TypePtr>> local_types,
        EvaluationIntegerContext context) -> EvaluationTask<EvaluationIntegerResult> {
        EvaluationIntegerResult result;
        const auto errors = diagnostics.errors();
        bool needs_context{};
        // Namespace-only synthetic callers are not lexical expansion
        // owners. The requester must supply the actual source definition.
        const bool invocation = context == EvaluationIntegerContext::CallerInvocation &&
            caller && caller->definition();
        const bool optional = context == EvaluationIntegerContext::ProbeDefinition;
        const auto value = co_await isolated_source_probe_async<EvalValue>(nullptr, !optional,
            [&](Evaluator& probe) -> EvaluationTask<std::optional<EvalValue>> {
                probe.current_function_ = caller;
                probe.current_namespace_ = source_namespace;
                if (size_of) probe.size_of_ = &size_of;
                if (align_of) probe.align_of_ = &align_of;
                // Persistent declaration preparation must not borrow an
                // invocation, nor can a file-scope requirement acquire one
                // just because a macro requests that global layout.
                if (!invocation) {
                    probe.procedural_ = false;
                    probe.macro_context_.reset();
                    probe.syntax_parse_ = {};
                    probe.call_context_.reset();
                    probe.reset_record_views();
                }
                if (context == EvaluationIntegerContext::StagedDefinition && caller &&
                    caller->definition() && evaluation_only(*caller)) {
                    const auto probed = co_await probe.probe_integer_async(source, local_types, &needs_context, true);
                    if (!probed) co_return std::nullopt;
                    co_return EvalValue{probed->value, builtin_type(probed->type)};
                }
                co_return co_await probe.required_integer_with_types_async(source, local_types);
            }, optional);
        if (value) {
            result.status = EvaluationIntegerResult::Status::Value;
            result.value = Expr::IntegerConstant{value->integer, value->type->builtin};
        } else if (needs_context) {
            result.status = EvaluationIntegerResult::Status::ContextUnavailable;
        } else if (context_unavailable_ && !resource_exhausted_ && invocation &&
                   !procedural_ && evaluation_only(*caller) && diagnostics.errors() == errors) {
            result.status = EvaluationIntegerResult::Status::ContextUnavailable;
        } else if (diagnostics.errors() == errors && (!optional || resource_exhausted_)) {
            diagnose(diagnostics, source.location);
        }
        co_return result;
    };
}

void Evaluator::uninstall() {
    installed_ = false;
    program_.evaluation_required_integer = std::move(previous_integer_query_);
    program_.evaluation_generic_value = std::move(previous_generic_query_);
    program_.evaluation_record_definition = std::move(previous_record_query_);
    program_.evaluation_prepare_layout = std::move(previous_layout_preparation_);
    program_.evaluation_layout_scope = std::move(previous_layout_scope_);
}

void Evaluator::reset_record_views() {
    projections_.clear();
    record_layouts_.clear();
    plain_addresses_.reset();
    record_views_ = std::make_shared<RecordViews>();
    layout_scope_ = std::make_shared<EvaluationLayoutScopeIdentity>();
    program_.evaluation_layout_scope = layout_scope_;
    inherited_record_query_ = {};
}

bool Evaluator::charge_input_tokens(const TokenSequence& tokens, SourceLocation location) {
    std::size_t size = 0;
    const auto byte_limit = static_cast<std::size_t>(program_.evaluation_limits.bytes);
    for (const auto& token : tokens) {
        const auto metadata_cost = meta_token_storage_bytes + origin_binding_storage(token.origin);
        if (!charge_input_context(token.origin.context, location)) return false;
        if (token.splice && !charge_input_node(*token.splice, location)) return false;
        if (size > byte_limit || token.text.size() > byte_limit - size ||
            metadata_cost > byte_limit - size - token.text.size()) {
            fail_resource(location, byte_limit_note, "translation-time token input budget exceeded " +
                std::to_string(byte_limit) + " bytes");
            return false;
        }
        size += token.text.size() + metadata_cost;
    }
    return charge_meta_bytes(size, location);
}

bool Evaluator::charge_input_node(const SyntaxNode& node, SourceLocation location) {
    const auto size = syntax_node_storage(node,
        std::min(program_.evaluation_limits.bytes, program_.evaluation_limits.memory));
    if (size > program_.evaluation_limits.bytes ||
        size > std::numeric_limits<std::size_t>::max()) {
        fail_resource(location, byte_limit_note, "public syntax tree exceeds translation-time storage capacity");
        return false;
    }
    return charge_meta_bytes(static_cast<std::size_t>(size), location);
}

bool Evaluator::charge_input_match(const SyntaxMatchValue& match, SourceLocation location) {
    struct Frame {
        const SyntaxMatchValue* match;
        std::size_t field{};
        std::size_t record{};
        bool entered{};
        bool field_entered{};
    };
    std::vector<Frame> pending{{&match}};
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto& current = *frame.match;
        if (!frame.entered) {
            // Preserve the original preorder and per-occurrence logical
            // charge, including repeated records that share one identity.
            if (!charge_input_context(current.context, location) ||
                !charge_meta_bytes(syntax_match_storage_bytes, location) ||
                !charge_input_tokens(current.input, location)) return false;
            if (current.variant && !charge_meta_bytes(32 + current.variant->size(), location)) return false;
            for (const auto& label : current.variant_labels)
                if (!charge_meta_bytes(32 + label.size(), location)) return false;
            frame.entered = true;
        }
        if (frame.field == current.fields.size()) {
            pending.pop_back();
            continue;
        }
        const auto& field = current.fields[frame.field];
        if (!frame.field_entered) {
            if (!charge_meta_bytes(syntax_field_storage_bytes + field.name.size(), location) ||
                !charge_input_tokens(field.tokens, location)) return false;
            if (field.node && !charge_input_node(*field.node, location)) return false;
            frame.field_entered = true;
        }
        if (frame.record < field.records.size()) {
            const auto* child = field.records[frame.record++].get();
            pending.push_back({child});
            continue;
        }
        ++frame.field;
        frame.record = 0;
        frame.field_entered = false;
    }
    return true;
}

// Synchronous entry points for parser/layout/source-validation clients.
// Execution-to-execution edges below await continuations on one pump.
std::optional<EvalValue> Evaluator::expression(const Expr& source) {
    return expression_async(source).run();
}

std::optional<EvalValue> Evaluator::call(const FunctionDecl& function,
    const std::vector<EvalValue>& arguments, SourceLocation location) {
    return call_values_async(function, arguments, location).run();
}

EvaluationTask<std::optional<EvalValue>> Evaluator::call_values_async(const FunctionDecl& function,
    std::vector<EvalValue> arguments, SourceLocation location) {
    // Value-only entry clients have no source actuals to capture. Do not
    // silently discard outputs when such a client attempts an ordinary call.
    std::vector<EvaluatedCallArgument> captured;
    for (const auto& parameter : function.parameters) {
        if (parameter.mode != ParameterMode::In) {
            fail(location, "translation-time output call requires captured source arguments");
            co_return std::nullopt;
        }
    }
    for (const auto& argument : arguments)
        captured.push_back({argument, {}, location});
    co_return co_await call_async(function, captured, location);
}

std::optional<EvalValue> Evaluator::required_integer_with_types(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> types, const TypePtr& destination) {
    return required_integer_with_types_async(source, types, destination).run();
}

std::optional<EvalValue> Evaluator::required_scalar_with_types(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> types) {
    return required_scalar_with_types_async(source, types).run();
}

std::optional<EvalValue> Evaluator::required_integer(const Expr& source, const TypePtr& destination) {
    return required_integer_async(source, destination).run();
}

std::optional<EvalValue> Evaluator::required_scalar(const Expr& source) {
    return required_scalar_async(source).run();
}

// The truth value of a required condition, absent when taking it traps.
std::optional<bool> Evaluator::required_truth(const EvalValue& value, SourceLocation location) {
    if (!known_truth(value, location)) return std::nullopt;
    return value.truthy();
}

bool Evaluator::validate_required_tree(const Expr& source) {
    return validate_required_tree_async(source).run();
}

EvaluationTask<std::optional<EvalValue>> Evaluator::required_integer_with_types_async(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> local_types, const TypePtr& destination) {
    co_return (co_await required_value_with_types_async(source, local_types, false, destination));
}

EvaluationTask<std::optional<EvalValue>> Evaluator::required_scalar_with_types_async(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    co_return (co_await required_value_with_types_async(source, local_types, true));
}

EvaluationTask<std::optional<EvalValue>> Evaluator::required_value_with_types_async(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> local_types, bool scalar, const TypePtr& destination) {
    std::unique_ptr<Expr> prepared;
    if (validation_phase_ == SourceValidationPhase::Invocation && program_.evaluation_prepare_expression) {
        std::vector<const Expr*> pending{&source};
        bool deferred{};
        while (!pending.empty() && !deferred) {
            const auto* node = pending.back(); pending.pop_back();
            if (!node) continue;
            deferred = node->rare->deferred_generic_signature != nullptr;
            pending.push_back(node->left.get());
            pending.push_back(node->right.get());
            pending.push_back(node->third.get());
            for (const auto& argument : node->arguments) pending.push_back(argument.get());
            for (const auto& argument : node->rare->generic_arguments) pending.push_back(argument.value.get());
            for (const auto& entry : node->initializer_entries) {
                pending.push_back(entry.value.get());
                for (const auto& designator : entry.designators)
                    for (const auto* bound : designator.bounds()) pending.push_back(bound->get());
            }
        }
        if (deferred) {
            prepared = clone_expr(source);
            const auto prepare = program_.evaluation_prepare_expression;
            if (!(co_await prepare.async(prepared, current_function_, local_types))) co_return std::nullopt;
        }
    }
    const auto& expression = prepared ? *prepared : source;
    push_source_types(local_types);
    std::optional<EvalValue> value;
    if (scalar) value = co_await required_scalar_async(expression);
    else value = co_await required_integer_async(expression, destination);
    pop_scope();
    co_return value;
}

void Evaluator::push_source_types(std::span<const std::pair<NameKey, TypePtr>> local_types) {
    // Types are available to unevaluated layout queries; runtime cell
    // values are deliberately unavailable even during an evaluated call.
    scopes_.emplace_back();
    if (current_function_)
        for (const auto& parameter : current_function_->parameters)
            scopes_.back()[name_key(parameter)] = {
                EvalValue{UInt128{}, parameter.type}, false, parameter.type->is_const, true};
    if (current_function_)
        for (const auto& attribute : current_function_->attributes)
            for (const auto& binding : attribute.variadic_bindings)
                scopes_.back()[name_key(binding)] = {
                    EvalValue{UInt128{}, binding.type}, false, binding.type->is_const, true};
    for (const auto& [name, type] : local_types)
        scopes_.back()[name] = {EvalValue{UInt128{}, type}, false, type && type->is_const, true};
}

EvaluationTask<std::optional<EvalValue>> Evaluator::generic_value_with_types_async(const Expr& source,
    const TypePtr& destination, std::span<const std::pair<NameKey, TypePtr>> local_types) {
    push_source_types(local_types);
    struct Pop { Evaluator& evaluator; ~Pop() { evaluator.pop_scope(); } } pop{*this};
    if (is_integer(destination)) co_return co_await required_integer_async(source, destination);
    if (!(co_await validate_required_tree_async(source))) co_return std::nullopt;
    const auto from = expression_type(source);
    if (is_label_type(destination)) {
        if (!is_label_type(from)) {
            fail(source.location, "generic label argument requires a visible label address constant");
            co_return std::nullopt;
        }
    } else if (destination && destination->kind == Type::Kind::Pointer) {
        if (!from || (from->kind != Type::Kind::Pointer && !is_integer(from))) {
            fail(source.location, "generic pointer argument requires a compatible address constant");
            co_return std::nullopt;
        }
        const auto reason = co_await conversion_error_async(source, from, destination);
        if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
        if (reason) {
            fail(source.location, *reason);
            co_return std::nullopt;
        }
    } else {
        fail(source.location, "generic value parameter requires an integer, enumeration, bool, label, or pointer type");
        co_return std::nullopt;
    }
    if (has_context_dependent_type_bound(destination)) {
        fail_context(source.location);
        co_return std::nullopt;
    }
    auto value = co_await expression_async(source);
    if (!value) co_return std::nullopt;
    value = (co_await convert_async(*value, destination, source.location));
    if (value && destination->kind == Type::Kind::Pointer && !value->extra().address) {
        fail(source.location, "translation-time object pointer cannot escape into a generic argument");
        co_return std::nullopt;
    }
    co_return value;
}

EvaluationTask<EvaluationGenericValueResult> Evaluator::generic_value_requirement_async(const Expr& source,
    const TypePtr& destination, Diagnostics& diagnostics, const FunctionDecl* caller,
    std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context) {
    const auto errors = diagnostics.errors();
    bool needs_context{};
    const bool invocation = context == EvaluationIntegerContext::CallerInvocation && caller && caller->definition();
    const auto value = co_await isolated_source_probe_async<EvalValue>(nullptr, true,
        [&](Evaluator& probe) -> EvaluationTask<std::optional<EvalValue>> {
            probe.current_function_ = caller;
            probe.current_namespace_ = caller ? caller->source_namespace : std::string{};
            probe.validation_phase_ = invocation ? SourceValidationPhase::Invocation : SourceValidationPhase::Definition;
            if (!invocation) {
                probe.procedural_ = false;
                probe.macro_context_.reset();
                probe.call_context_.reset();
                probe.syntax_parse_ = {};
                probe.reset_record_views();
            }
            if (context == EvaluationIntegerContext::StagedDefinition && caller && evaluation_only(*caller))
                co_return co_await probe.isolated_source_probe_async<EvalValue>(&needs_context, true,
                    [&](Evaluator& check) -> EvaluationTask<std::optional<EvalValue>> {
                        co_return co_await check.generic_value_with_types_async(source, destination, local_types);
                    });
            co_return co_await probe.generic_value_with_types_async(source, destination, local_types);
        });
    if (value) {
        auto expression = value_expression(*value, source.location);
        if (expression && is_integer(value->type)) {
            const auto shape = integer_type(value->type);
            expression->text = integer_negative(value->integer, shape)
                ? "-" + to_decimal(mask_to(negate(value->integer), shape.bits)) + literal_suffix(value->type)
                : to_decimal(value->integer) + literal_suffix(value->type);
        }
        if (expression) co_return EvaluationGenericValueResult{
            EvaluationGenericValueResult::Status::Value, std::move(expression)};
    }
    if (needs_context) co_return EvaluationGenericValueResult{
        EvaluationGenericValueResult::Status::ContextUnavailable, {}};
    if (diagnostics.errors() == errors) diagnose(diagnostics, source.location);
    co_return EvaluationGenericValueResult{};
}

EvaluationTask<std::optional<Expr::IntegerConstant>> Evaluator::probe_integer_async(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> local_types, bool* needs_context,
    bool required, const TypePtr& destination) {
    if (resource_exhausted_ || (!required && !source_constant_candidate(source))) co_return std::nullopt;
    const auto value = co_await isolated_source_probe_async<EvalValue>(needs_context, required,
        [&](Evaluator& probe) -> EvaluationTask<std::optional<EvalValue>> {
            co_return co_await probe.required_integer_with_types_async(source, local_types, destination);
        });
    if (!value) co_return std::nullopt;
    co_return Expr::IntegerConstant{value->integer, value->type->builtin};
}

EvaluationTask<SourceInitializerProbe> Evaluator::probe_initializer_async(const Expr& source,
    std::span<const std::pair<NameKey, TypePtr>> types, const TypePtr& destination, bool defer_context) {
    SourceInitializerProbe result;
    const auto proof = co_await isolated_source_probe_async<bool>(
        defer_context ? &result.needs_invocation_context : nullptr, true,
        [&](Evaluator& probe) -> EvaluationTask<std::optional<bool>> {
            probe.push_source_types(types);
            const bool valid = co_await probe.static_initializer_async(source, destination,
                &result.symbolic, &result.integer);
            probe.pop_scope();
            co_return valid ? std::optional<bool>{true} : std::nullopt;
        });
    result.valid = proof.has_value();
    co_return result;
}

bool Evaluator::integer_expression(const Expr& source) {
    return is_integer(expression_type(source));
}

void Evaluator::diagnose(SourceLocation fallback) const {
    // A synchronous layout client may already have reported this failure
    // to the same sink before propagating it back through the evaluator.
    if (diagnostics_.errors() == diagnostics_at_entry_)
        diagnose(diagnostics_, fallback);
}

void Evaluator::diagnose(Diagnostics& diagnostics, SourceLocation fallback) const {
    const auto location = failure_location_.valid() ? failure_location_ : fallback;
    diagnostics.error(location, failure_reason_ ? failure_reason_->message
                                                : "expression is not a translation-time value");
    if (failure_reason_ && !failure_reason_->note.empty())
        diagnostics.note(location, failure_reason_->note);
    for (auto frame = failure_trace_.rbegin();
         frame != failure_trace_.rend(); ++frame) {
        diagnostics.note(frame->location, frame->initializer
            ? "while evaluating the initializer of '" + frame->function + "'"
            : "while evaluating call to '" + frame->function + "'");
    }
}

// A [[musttail]] return releases its frame before the callee runs, so a
// chain of tail calls runs at the depth of its first call.
EvaluationTask<std::optional<EvalValue>> Evaluator::call_async(const FunctionDecl& source,
                              const std::vector<EvaluatedCallArgument>& arguments,
                              SourceLocation location) {
    std::shared_ptr<PreparedCall> tail;
    auto result = co_await call_frame_async(source, arguments, location, tail);
    if (!tail) co_return result;
    while (tail) {
        const auto next = std::move(tail);
        result = co_await call_frame_async(*next->function, next->arguments, next->location, tail);
    }
    if (result && source.return_type && !(source.return_type->kind == Type::Kind::Builtin &&
                                            source.return_type->builtin == BuiltinType::Void))
        result = co_await convert_async(*result, source.return_type, location);
    co_return result;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::call_frame_async(const FunctionDecl& source,
                              const std::vector<EvaluatedCallArgument>& arguments,
                              SourceLocation location, std::shared_ptr<PreparedCall>& tail) {
    if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
    const FunctionDecl* selected = &source;
    if (evaluation_only(source)) {
        auto& prepared = invocation_functions_[&source];
        if (!prepared) prepared = copy_evaluation_declaration(source);
        selected = prepared.get();
    }
    const auto& function = *selected;
    if (work_) {
        work_->peak_depth = std::max(work_->peak_depth, depth_ + 1);
        work_->calls.try_emplace(&source, source_validated_.contains(&function));
        if (evaluation_only(source)) work_->reads.repeatable = false;
    }
    if (++depth_ > program_.evaluation_limits.depth) {
        fail_resource(location, depth_limit_note,
             "translation-time recursion depth exceeded " +
                 std::to_string(program_.evaluation_limits.depth));
        --depth_;
        co_return std::nullopt;
    }
    if (!function.body || arguments.size() != function.parameters.size()) {
        fail(location,
             "function '" + function.name +
                 "' has no visible implementation for translation-time "
                 "evaluation");
        --depth_;
        co_return std::nullopt;
    }
    for (const auto& parameter : function.parameters) {
        if (evaluation_only(source) && parameter.mode != ParameterMode::In) {
            fail(location,
                 "translation-time evaluation of '" + function.name +
                     "' requires only 'in' parameters");
            --depth_;
            co_return std::nullopt;
        }
    }
    call_stack_.push_back({function.name, location});
    if (!source_validated_.contains(&function)) {
        if (evaluation_only(source) && program_.evaluation_prepare_function) {
            auto& prepared = *invocation_functions_.at(&source);
            const auto* previous = current_function_;
            const auto previous_phase = validation_phase_;
            current_function_ = &prepared;
            validation_phase_ = SourceValidationPhase::Invocation;
            const bool bounds_ready = co_await prepare_bound_types_async(prepared, SourceValidationPhase::Invocation);
            const auto prepare = program_.evaluation_prepare_function;
            const bool ready = bounds_ready && (co_await prepare.async(prepared));
            current_function_ = previous;
            validation_phase_ = previous_phase;
            if (!ready) {
                call_stack_.pop_back();
                --depth_;
                co_return std::nullopt;
            }
        }
        const auto cases = validated_cases_.size();
        const auto initializers = validated_initializers_.size();
        if (!(co_await validate_source_body_async(function, SourceValidationPhase::Invocation))) {
            call_stack_.pop_back();
            --depth_;
            co_return std::nullopt;
        }
        if (work_ && (cases != validated_cases_.size() || initializers != validated_initializers_.size()))
            work_->reads.repeatable = false;
        source_validated_.insert(&function);
    }
    const auto previous_base = frame_base_;
    frame_base_ = scopes_.size();
    scopes_.emplace_back();
    const auto previous = current_function_;
    current_function_ = &function;
    bool valid = true;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& parameter = function.parameters[index];
        std::optional<EvalValue> value;
        if (parameter.mode == ParameterMode::Out) {
            value = EvalValue{UInt128{}, clone_type(parameter.type)};
            if (parameter.type->kind == Type::Kind::Record ||
                parameter.type->kind == Type::Kind::Vector)
                value = co_await new_object_async(parameter.type, arguments[index].location);
        } else if (arguments[index].input) {
            value = (co_await convert_async(*arguments[index].input, parameter.type, arguments[index].location));
        }
        if (!value) { valid = false; break; }
        scopes_.back()[name_key(parameter)] = {
            *value, parameter.mode != ParameterMode::Out || value->extra().object != nullptr,
            parameter.type->is_const};
    }
    Flow flow{Flow::Failed};
    if (valid) flow = co_await statement_async(*function.body);
    if (flow.kind == Flow::Return && flow.tail) {
        tail = std::move(flow.tail);
        current_function_ = previous;
        pop_scope();
        frame_base_ = previous_base;
        call_stack_.pop_back();
        --depth_;
        co_return std::nullopt;
    }
    // A successful evaluator call is a normal return, including implicit
    // fallthrough. Preserve failures from the body (assertions, sandbox or
    // resource limits), and enforce the contract before returning any value.
    const bool no_return = function_entity_attribute(program_, function, "noreturn");
    if (no_return && (flow.kind == Flow::Normal || flow.kind == Flow::Return)) {
        fail(flow.return_location.valid() ? flow.return_location : function.body->location,
            "noreturn function '" + function.name + "' returned normally during translation-time evaluation");
        flow.kind = Flow::Failed;
    }
    std::optional<EvalValue> result;
    if (function.return_type && function.return_type->kind == Type::Kind::Builtin &&
        function.return_type->builtin == BuiltinType::Void &&
        (flow.kind == Flow::Normal || (flow.kind == Flow::Return &&
         (!flow.value || (flow.value->type && flow.value->type->kind == Type::Kind::Builtin &&
                          flow.value->type->builtin == BuiltinType::Void))))) {
        result = EvalValue{UInt128{}, builtin_type(BuiltinType::Void)};
    } else if (flow.kind == Flow::Return && flow.value) {
        // Save the ordinary result before any destination can be changed.
        result = (co_await convert_async(*flow.value, function.return_type, location));
    } else if (flow.kind != Flow::Failed) {
        fail(location,
             "translation-time call to '" + function.name +
                 "' did not produce a value");
    }
    // Snapshot all output cells before delivery: parameter cells are
    // distinct even when their actuals alias, and a failed body/return or
    // uninitialized output must not start copy-out. Keep callee storage
    // alive until the snapshots and stores have finished.
    std::vector<std::optional<EvalValue>> outputs(arguments.size());
    if (result) {
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const auto& parameter = function.parameters[index];
            if (parameter.mode == ParameterMode::In) continue;
            const auto& cell = scopes_[frame_base_].at(name_key(parameter));
            if (parameter.mode == ParameterMode::Out && cell.value.extra().object &&
                !(co_await initialized_meta_output_async(cell.value, location))) {
                fail(location, "output parameter '" + parameter.name +
                    "' was not assigned on normal return during translation-time evaluation");
                result.reset();
                break;
            }
            outputs[index] = (co_await read_cell_async(cell, location));
            if (!outputs[index]) { result.reset(); break; }
        }
    }
    struct OutputUndo {
        std::shared_ptr<EvalBuffer> storage;
        std::size_t offset{};
        std::string data;
        std::vector<std::uint8_t> assigned, effective_type;
    };
    struct OutputMetadataUndo {
        std::shared_ptr<EvalBuffer> storage;
        std::vector<EvalBuffer::TypedObject> typed_objects;
        std::vector<EvalBuffer::PointerObject> pointers;
        std::vector<EvaluationUnionMember> active_members;
    };
    std::vector<OutputUndo> undo;
    std::vector<OutputMetadataUndo> metadata_undo;
    std::unordered_set<EvalBuffer*> saved_metadata;
    if (result) {
        // Journal only affected ranges (including partially overwritten
        // opaque slots), not entire allocations behind sliced views. All
        // snapshots and their budget charges precede the first copy-out.
        for (const auto& argument : arguments) {
            if (!argument.destination) continue;
            const auto& destination = *argument.destination;
            const auto index = (co_await meta_access_index_async(destination, argument.location, true));
            const auto extent = (co_await meta_object_size_async(destination.type->pointee));
            if (!index || !extent || !destination.extra().meta_pointer->mutable_buffer) {
                result.reset();
                break;
            }
            const auto storage = destination.extra().meta_pointer->mutable_buffer;
            auto begin = *index, end = *index + *extent;
            for (const auto& slot : storage->pointers) {
                if (*index >= slot.offset + slot.length || slot.offset >= *index + *extent) continue;
                begin = std::min(begin, slot.offset);
                end = std::max(end, slot.offset + slot.length);
            }
            if (end - begin > std::numeric_limits<std::size_t>::max() / 3 ||
                !charge_meta_bytes((end - begin) * 3, argument.location)) {
                result.reset();
                break;
            }
            if (saved_metadata.insert(storage.get()).second) {
                if (!charge_meta_bytes(storage->typed_objects.size() * 24 +
                                       storage->pointers.size() * 64 +
                                       storage->active_members.size() * 48, argument.location)) {
                    result.reset();
                    break;
                }
                metadata_undo.push_back({storage, storage->typed_objects, storage->pointers, storage->active_members});
            }
            undo.push_back({storage, begin, storage->data.substr(begin, end - begin),
                {storage->assigned.begin() + static_cast<std::ptrdiff_t>(begin),
                 storage->assigned.begin() + static_cast<std::ptrdiff_t>(end)},
                {storage->effective_type.begin() + static_cast<std::ptrdiff_t>(begin),
                 storage->effective_type.begin() + static_cast<std::ptrdiff_t>(end)}});
        }
    }
    if (result) {
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (!arguments[index].destination) continue;
            if (!(co_await store_meta_pointer_async(arguments[index].destination, outputs[index],
                                    arguments[index].location))) {
                result.reset();
                for (const auto& saved : undo) {
                    std::copy(saved.data.begin(), saved.data.end(), saved.storage->data.begin() +
                        static_cast<std::ptrdiff_t>(saved.offset));
                    std::copy(saved.assigned.begin(), saved.assigned.end(), saved.storage->assigned.begin() +
                        static_cast<std::ptrdiff_t>(saved.offset));
                    std::copy(saved.effective_type.begin(), saved.effective_type.end(), saved.storage->effective_type.begin() +
                        static_cast<std::ptrdiff_t>(saved.offset));
                }
                for (auto& saved : metadata_undo) {
                    saved.storage->typed_objects = std::move(saved.typed_objects);
                    saved.storage->pointers = std::move(saved.pointers);
                    saved.storage->active_members = std::move(saved.active_members);
                }
                break;
            }
        }
    }
    current_function_ = previous;
    pop_scope();
    frame_base_ = previous_base;
    call_stack_.pop_back();
    --depth_;
    co_return result;
}

std::optional<EvalValue> Evaluator::integer_literal(const Expr& expression) {
    if (expression.evaluated_integer) {
        const auto& value = *expression.evaluated_integer;
        return EvalValue{value.value, expression.type ? clone_type(expression.type) : integer_value_type(value.type)};
    }
    auto [entry, inserted] = integer_literals_.try_emplace(expression.text);
    if (inserted) {
        auto value = parse_integer_value(expression, program_.address_bits);
        if (value) entry->second = Expr::IntegerConstant{value->integer, value->type->builtin};
        return value;
    }
    if (!entry->second) return std::nullopt;
    return EvalValue{entry->second->value, integer_value_type(entry->second->type)};
}

Evaluator::ExpressionOperand Evaluator::expression_async(const Expr& expression) {
    return {*this, expression, {}, {}};
}

EvaluationTask<std::optional<EvalValue>> Evaluator::other_expression_async(const Expr& expression) {
    switch (expression.kind) {
    case Expr::Kind::VoidValue:
        co_return EvalValue{0, builtin_type(BuiltinType::Void)};
    case Expr::Kind::Quote: {
        if (!procedural_) {
            fail_context(expression.location);
            co_return std::nullopt;
        }
        if (expression.rare->quote_fragments.size() != expression.arguments.size() + 1) {
            fail(expression.location, "invalid quotation fragment structure");
            co_return std::nullopt;
        }
        TokenSequence result;
        const auto context = literal_context(expression);
        if (!context) co_return std::nullopt;
        for (std::size_t index = 0; index < expression.rare->quote_fragments.size(); ++index) {
            auto literal = expression.rare->quote_fragments[index];
            for (auto& token : literal) {
                // Names bound to the helper's block-scope types keep them.
                auto alias = std::move(token.origin.alias_binding);
                auto tag = std::move(token.origin.tag_binding);
                token.origin = {token_origin(macro_context_->invocation).span,
                                {}, context, {}, 0, {}};
                token.origin.span_end = token_origin(macro_context_->invocation).last_span();
                token.origin.alias_binding = std::move(alias);
                token.origin.tag_binding = std::move(tag);
            }
            if (!append_tokens(result, literal, expression.location))
                co_return std::nullopt;
            if (index == expression.arguments.size()) break;
            auto value = (co_await this->expression_async(*expression.arguments[index]));
            if (!value) co_return std::nullopt;
            if (value->extra().syntax_node) {
                MetaToken splice;
                splice.kind = TokenKind::StructuredSplice;
                splice.text = "__cross_syntax_splice";
                splice.origin = token_origin(value->extra().syntax_node->span.first);
                splice.origin.context = value->extra().syntax_node->context;
                splice.splice = value->extra().syntax_node;
                if (!append_tokens(result, {splice}, expression.arguments[index]->location))
                    co_return std::nullopt;
                continue;
            }
            if (!value->extra().tokens) {
                fail(expression.arguments[index]->location,
                     "$::unquote requires a token value or syntax node");
                co_return std::nullopt;
            }
            if (!append_tokens(result, *value->extra().tokens, expression.arguments[index]->location))
                co_return std::nullopt;
        }
        co_return token_value(std::move(result), expression.location);
    }
    case Expr::Kind::ByteSequence:
        if (expression.type) {
            auto value = co_await new_object_async(expression.type, expression.location, true);
            if (!value || expression.rare->string_value.size() != value->extra().object->data.size()) co_return std::nullopt;
            value->extra().object->data = expression.rare->string_value;
            for (const auto& relocation : expression.rare->object_relocations) {
                auto pointer = std::make_shared<EvalValue>(UInt128{}, relocation.type);
                if (const auto* address = std::get_if<AddressConstant>(&relocation.address)) {
                    pointer->edit().address = *address;
                } else {
                    const auto& label = std::get<LabelAddressConstant>(relocation.address);
                    if (!charge_meta_bytes(64 + label.global_name.size(), expression.location)) co_return std::nullopt;
                    pointer->edit().label_address = std::make_shared<const LabelAddressConstant>(label);
                }
                const auto length = co_await meta_object_size_async(relocation.type);
                if (!length || *length != relocation.length || relocation.offset > value->extra().object->data.size() ||
                    *length > value->extra().object->data.size() - relocation.offset ||
                    !charge_meta_bytes(64 + type_name(relocation.type).size(), expression.location)) co_return std::nullopt;
                value->extra().object->pointers.push_back({static_cast<std::size_t>(relocation.offset),
                    *length, std::move(pointer), {}, false});
            }
            co_return value;
        }
        fail(expression.location, "materialized bytes are not an expression");
        co_return std::nullopt;
    case Expr::Kind::Floating: {
        auto value = parse_floating_value(expression, program_.address_bits);
        if (!value) fail(expression.location, literal_diagnostic(expression, invalid_floating_literal));
        co_return value;
    }
    case Expr::Kind::Character: {
        const auto decoded = decode_character_literal(expression.text);
        if (!decoded) {
            fail(expression.location, "invalid character literal");
            co_return std::nullopt;
        }
        co_return EvalValue{UInt128{*decoded},
                         builtin_type(BuiltinType::U32)};
    }
    case Expr::Kind::String: {
        const auto literal = string_literal_storage(expression);
        if (!literal) co_return std::nullopt;
        EvalValue value{{}, pointer_type(builtin_type(BuiltinType::U8, true)), {literal, &literal->bytes}};
        value.edit().literal = literal;
        if (current_function_) value.edit().literal_scope = current_function_->function_scope;
        co_return value;
    }
    case Expr::Kind::Address: {
        // A folded relocatable address stays one.
        if (expression.rare->evaluated_address && expression.type && expression.type->kind == Type::Kind::Pointer &&
            expression.rare->evaluated_address->kind != AddressConstant::Kind::Absolute) {
            EvalValue value{UInt128{}, clone_type(expression.type)};
            value.edit().address = expression.rare->evaluated_address;
            co_return value;
        }
        if (!pointer_resolver_ || !expression.rare->evaluated_address) {
            fail(expression.location,
                 "a runtime address cannot be inspected during translation-time execution");
            co_return std::nullopt;
        }
        co_return co_await resolve_pointer_async(clone_expr(expression), expression.type);
    }
    case Expr::Kind::Cast: {
        std::optional<EvalValue> value;
        if (expression.left) value = co_await this->expression_async(*expression.left);
        if (!value || !expression.type) co_return std::nullopt;
        // `(void)value` evaluates its operand and discards the value.
        if (is_void_type(expression.type)) co_return EvalValue{UInt128{}, builtin_type(BuiltinType::Void)};
        co_return co_await convert_async(*value, expression.type, expression.location, true);
    }
    case Expr::Kind::CompoundLiteral: {
        const auto object = co_await compound_literal_async(expression);
        if (!object) co_return std::nullopt;
        co_return co_await read_meta_pointer_async(object_pointer(*object), expression.location);
    }
    case Expr::Kind::Sizeof:
    case Expr::Kind::Alignof: {
        auto type = expression.type
                              ? expression.type
                              : expression.left
                                    ? expression_type(*expression.left, false)
                                    : TypePtr{};
        const Expr* operand = expression.left.get();
        while (operand && operand->kind == Expr::Kind::Parenthesized) operand = operand->left.get();
        if (!expression.type && operand && operand->kind == Expr::Kind::CompoundLiteral && operand->left)
            type = co_await compound_literal_type_async(operand->type, *operand->left);
        const auto* query = expression.kind == Expr::Kind::Sizeof
                                ? size_of_
                                : align_of_;
        if (type && (type->kind == Type::Kind::Tokens ||
                     type->kind == Type::Kind::SyntaxMatch ||
                     type->kind == Type::Kind::Syntax ||
                     type->kind == Type::Kind::Span ||
                     type->kind == Type::Kind::Context ||
                     type->kind == Type::Kind::Bytes ||
                     type->kind == Type::Kind::Buffer ||
                     type->kind == Type::Kind::TypeValue)) {
            fail(expression.location, type_name(type) + " has no runtime size or alignment");
            co_return std::nullopt;
        }
        if (!type) {
            fail(expression.location,
                 "target layout is unavailable for this translation-time query");
            co_return std::nullopt;
        }
        if (expression.kind == Expr::Kind::Sizeof && !expression.type)
            co_await complete_initializer_extent_async(type);
        // Array alignment is independent of its count; vector alignment
        // can depend on its lanes. Pointer layout never needs either
        // pointee extent. Genuine incomplete arrays/VLAs are not deferred.
        for (auto array = type; array; array = array->element) {
            if (deferred_vector_extent(array)) {
                fail_context(expression.location);
                co_return std::nullopt;
            }
            if (array->kind != Type::Kind::Array) break;
            if (expression.kind == Expr::Kind::Sizeof) {
                if (!array->lanes &&
                    array->array_extent_dependency == Type::ArrayExtentDependency::ExpansionContext) {
                    fail_context(expression.location);
                    co_return std::nullopt;
                }
            }
        }
        if (!query && meta_object_type(type)) {
            if (const auto size = (co_await meta_object_size_async(type))) {
                auto value = size;
                if (expression.kind == Expr::Kind::Alignof)
                    value = co_await meta_object_alignment_async(type);
                if (value)
                    co_return EvalValue{UInt128{*value},
                                     builtin_type(BuiltinType::Uptr)};
            }
        }
        if (!query) {
            fail(expression.location,
                 "target layout is unavailable for this translation-time query");
            co_return std::nullopt;
        }
        const auto value = co_await query->async(type);
        if (!value) {
            fail(expression.location,
                 expression.kind == Expr::Kind::Sizeof
                     ? "sizeof requires a complete object type with fixed size"
                     : "$::alignof requires a complete object type");
            co_return std::nullopt;
        }
        co_return EvalValue{UInt128{*value},
                         builtin_type(BuiltinType::Uptr)};
    }
    case Expr::Kind::Offsetof: {
        std::vector<OffsetofStep> steps;
        if (const auto issue = source_offsetof_error(expression, program_, &steps)) {
            fail(issue->location, issue->message);
            co_return std::nullopt;
        }
        std::uint64_t offset{};
        for (const auto& step : steps) {
            std::optional<std::uint64_t> displacement;
            if (step.member) {
                if (program_.evaluation_member_layout)
                    if (const auto layout = co_await program_.evaluation_member_layout.async(
                            step.owner, step.member->member_name()))
                        displacement = layout->offset;
            } else {
                const auto index = co_await this->expression_async(*step.designator->index);
                if (!index) co_return std::nullopt;
                if (!is_integer(index->type) || integer_negative(index->integer,
                        evaluation_integer_type(index->type, program_.address_bits)) ||
                    index->integer.high != 0 ||
                    (index->integer.low >= step.owner->lanes && !step.owner->omits_bound())) {
                    fail(step.designator->location, "$::offsetof index is out of range");
                    co_return std::nullopt;
                }
                const auto size = size_of_ ? co_await size_of_->async(step.owner->element)
                                           : std::nullopt;
                if (size && (*size == 0 ||
                             index->integer.low <= std::numeric_limits<std::uint64_t>::max() / *size))
                    displacement = index->integer.low * *size;
            }
            if (!displacement || *displacement > std::numeric_limits<std::uint64_t>::max() - offset) {
                fail(expression.location, "target layout is unavailable for this translation-time query");
                co_return std::nullopt;
            }
            offset += *displacement;
        }
        if (!fits_unsigned(UInt128{offset}, program_.address_bits)) {
            fail(expression.location, "$::offsetof result is not representable as uptr");
            co_return std::nullopt;
        }
        co_return EvalValue{UInt128{offset}, builtin_type(BuiltinType::Uptr)};
    }
    case Expr::Kind::Conditional: {
        const auto type = expression_type(expression);
        auto condition = (co_await this->expression_async(*expression.left));
        if (!condition || !known_truth(*condition, expression.location) || !type)
            co_return std::nullopt;
        auto value = (co_await this->expression_async(*(condition->truthy()
                                      ? expression.right
                                      : expression.third)));
        if (!value) co_return std::nullopt;
        co_return co_await convert_async(*value, type, expression.location);
    }
    case Expr::Kind::AggregateInitializer:
        fail(expression.location,
             "an aggregate initializer is not a scalar expression");
        co_return std::nullopt;
    default: break;
    }
    co_return std::nullopt;
}

void Evaluator::pop_scope() {
    for (auto& [name, cell] : scopes_.back()) {
        if (cell.storage) cell.storage->alive = false;
        if (cell.value.extra().object) cell.value.extra().object->alive = false;
    }
    for (auto& [location, object] : scopes_.back().literals) object.extra().object->alive = false;
    scopes_.pop_back();
}

void Evaluator::fail(SourceLocation location, EvaluationError reason) {
    if (failure_reason_) return;
    failure_location_ = location;
    failure_reason_ = std::move(reason);
    failure_trace_ = call_stack_;
}

void Evaluator::mark_resource_exhausted() {
    if (resource_exhausted_) return;
    resource_exhausted_ = true;
    if (resource_reporting_ == ResourceReporting::Required)
        ++program_.evaluation_resource_errors;
}

void Evaluator::fail_resource(SourceLocation location, std::string_view note, std::string reason) {
    mark_resource_exhausted();
    fail(location, EvaluationError{std::move(reason), note});
}

void Evaluator::fail_context(SourceLocation location) {
    if (failure_reason_) return;
    context_unavailable_ = true;
    fail(location, "meta operation requires an active expansion context");
}

// An opportunistic attempt gives up sooner and leaves the expression to
// run time.
std::uint64_t Evaluator::step_limit() const {
    const auto& limits = program_.evaluation_limits;
    return resource_reporting_ == ResourceReporting::Speculative
        ? std::min(limits.steps, limits.opportunistic_steps) : limits.steps;
}

bool Evaluator::step(SourceLocation location, std::uint64_t amount) {
    if (resource_exhausted_) return false;
    const auto limit = step_limit();
    if (amount <= limit - std::min(steps_, limit)) {
        steps_ += amount;
        return true;
    }
    steps_ = limit;
    if (!budget_diagnosed_) {
        fail_resource(location, step_limit_note,
             "translation-time instruction budget exceeded " + std::to_string(limit));
        budget_diagnosed_ = true;
    }
    return false;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::unary_async(const Expr& expression) {
    if (!expression.left) co_return std::nullopt;
    if (expression.text == "*") {
        auto pointer = (co_await this->expression_async(*expression.left));
        if (pointer && pointer->extra().address)
            if (auto view = co_await constant_pointer_async(*pointer, expression.location)) pointer = std::move(view);
        if (pointer && pointer->extra().meta_pointer)
            co_return (co_await read_meta_pointer_async(*pointer, expression.location));
        if (pointer && pointer->extra().string)
            co_return read_string_byte(*pointer, UInt128{}, expression.location);
        if (pointer_resolver_)
            fail(expression.location,
                 "runtime/static storage cannot be read during translation-time evaluation");
        co_return std::nullopt;
    }
    if (expression.text == "&") {
        const Expr* designator = expression.left.get();
        while (designator->kind == Expr::Kind::Parenthesized && designator->left)
            designator = designator->left.get();
        const bool local = (designator->kind == Expr::Kind::Name &&
            lookup_mutable(*designator)) || designator->kind == Expr::Kind::CompoundLiteral ||
            (designator->kind == Expr::Kind::Binary && designator->left &&
             meta_pointer_source(*designator->left)) ||
            (designator->kind == Expr::Kind::Unary && designator->text == "*" &&
             designator->left && meta_pointer_source(*designator->left));
        if (local) {
            auto pointer = (co_await meta_designator_pointer_async(*designator));
            if (pointer && pointer->extra().meta_pointer && pointer->extra().meta_pointer->bit_field) {
                fail(expression.location, "cannot take the address of a bit-field");
                co_return std::nullopt;
            }
            if (pointer && pointer->extra().meta_pointer) {
                auto& view = *pointer->edit().meta_pointer;
                view.indirect_unions = view.union_path.size();
            }
            co_return pointer;
        }
        if (designator->kind == Expr::Kind::Unary && designator->text == "*" && designator->left)
            co_return co_await this->expression_async(*designator->left);
        if (!pointer_resolver_) co_return std::nullopt;
        auto source = clone_expr(expression);
        source->left = (co_await address_designator_async(*expression.left));
        if (!source->left) co_return std::nullopt;
        auto value = co_await resolve_pointer_async(std::move(source), expression_type(expression));
        if (value) value->edit().function_designator = direct_function(expression) != nullptr;
        co_return value;
    }
    if (expression.text == "!") {
        const auto type = expression_type(*expression.left);
        if (type && type->kind == Type::Kind::Pointer) {
            auto value = (co_await this->expression_async(*expression.left));
            if (!value) co_return std::nullopt;
            value = (co_await convert_async(*value, builtin_type(BuiltinType::Bool), expression.location));
            co_return value ? std::optional<EvalValue>(EvalValue{UInt128{!value->truthy()}, value->type}) : std::nullopt;
        }
    }
    if (expression.text == "++" || expression.text == "--" ||
        expression.text == "post++" || expression.text == "post--") {
        Expr one;
        one.location = expression.location;
        one.text = "1i32";
        one.evaluated_integer = Expr::IntegerConstant{UInt128{1}, BuiltinType::I32};
        std::optional<EvalValue> previous;
        const bool postfix = expression.text.starts_with("post");
        auto value = co_await assign_async(expression, expression.text.ends_with("++") ? "+=" : "-=",
            *expression.left, one, &previous);
        co_return value && postfix ? std::move(previous) : std::move(value);
    }
    auto value = (co_await this->expression_async(*expression.left));
    if (value && value->extra().object && is_vector(value->type)) {
        const auto result_type = expression_type(expression);
        std::optional<EvalValue> result;
        if (result_type) result = co_await new_object_async(result_type, expression.location);
        if (!result) co_return std::nullopt;
        for (std::size_t lane = 0; lane < value->type->lanes; ++lane) {
            if (!step(expression.location)) co_return std::nullopt;
            auto scalar = (co_await read_meta_pointer_async((co_await vector_lane_pointer_async(*value, lane)), expression.location));
            if (!scalar) co_return std::nullopt;
            std::optional<EvalValue> updated;
            if (expression.text == "!" && !floating_truth_permitted(*scalar, expression.location))
                co_return std::nullopt;
            if (expression.text == "!") updated = EvalValue{scalar->truthy() ? UInt128{}
                : mask_to(bit_not(UInt128{}), integer_type(result_type->element).bits), result_type->element};
            else if (expression.text == "-") {
                if (scalar->floating)
                    updated = EvalValue{floating::negate(*scalar->floating), result_type->element};
                else updated = co_await scalar_binary_values_async("-",
                    EvalValue{UInt128{}, builtin_type(BuiltinType::I32)}, *scalar, expression.location);
            }
            else if (expression.text == "+") updated = (co_await convert_async(*scalar, result_type->element, expression.location));
            else if (expression.text == "~" && is_integer(scalar->type)) {
                scalar = (co_await convert_async(*scalar, result_type->element, expression.location));
                if (scalar) updated = EvalValue{mask_to(bit_not(scalar->integer),
                    integer_type(result_type->element).bits), result_type->element};
            }
            if (!updated || !(co_await store_meta_pointer_async((co_await vector_lane_pointer_async(*result, lane)), updated,
                                                 expression.location))) co_return std::nullopt;
        }
        co_return result;
    }
    if (!value || value->pointer() || value->extra().tokens || value->extra().bytes ||
        value->extra().buffer || value->extra().object) co_return std::nullopt;
    if (value->floating) {
        if (expression.text == "+") co_return value;
        if (expression.text == "-") {
            value->floating = floating::negate(*value->floating);
            co_return value;
        }
        if (expression.text == "!") {
            if (!floating_truth_permitted(*value, expression.location)) co_return std::nullopt;
            co_return EvalValue{UInt128{!value->truthy()},
                             builtin_type(BuiltinType::Bool)};
        }
        co_return std::nullopt;
    }
    value = (co_await convert_async(*value, builtin_integer(promote_integer(integer_type(value->type))), expression.location));
    if (!value) co_return std::nullopt;
    if (expression.text == "+") co_return value;
    if (expression.text == "-") {
        co_return calculate(IntegerOperation::Subtract, EvalValue{UInt128{}, value->type}, *value, expression.location);
    }
    if (expression.text == "~") {
        value->integer = mask_to(bit_not(value->integer), integer_type(value->type).bits);
        co_return value;
    }
    if (expression.text == "!") {
        co_return EvalValue{value->integer == UInt128{} ? UInt128{1} : UInt128{},
                         builtin_type(BuiltinType::Bool)};
    }
    co_return std::nullopt;
}

Evaluator::OperandShape Evaluator::operand_shape(const TypePtr& type) {
    if (is_vector(type)) return OperandShape::Vector;
    return type && type->kind == Type::Kind::Builtin ? OperandShape::Builtin : OperandShape::Other;
}

// Builtin operands cannot produce a vector through ordinary arithmetic.
// Stop the shortcut at other type queries (which can consume evaluator
// steps), and leave arbitrarily deep source to the heap-based classifier.
Evaluator::OperandShape Evaluator::operand_shape(const Expr& operand, unsigned depth) {
    switch (operand.kind) {
    case Expr::Kind::Character:
    case Expr::Kind::Floating:
        return OperandShape::Builtin;
    case Expr::Kind::Integer:
        if (operand.evaluated_integer && operand.type) return operand_shape(operand.type);
        return OperandShape::Builtin;
    case Expr::Kind::Name:
        if (!operand.rare->deferred_generic_signature && !(operand.name_context && operand.name_context->label_address))
            if (auto* cell = lookup_mutable(operand)) return operand_shape(cell->value.type);
        break;
    case Expr::Kind::Parenthesized:
        if (depth && operand.left) return operand_shape(*operand.left, depth - 1);
        break;
    case Expr::Kind::Binary:
        if (operand.text == "member" || operand.text == "pointer_member" || operand.text == "index") {
            if (const auto type = projection_type(operand, true)) return operand_shape(type);
            break;
        }
        if (depth && operand.left && operand.right &&
            operand_shape(*operand.left, depth - 1) == OperandShape::Builtin &&
            operand_shape(*operand.right, depth - 1) == OperandShape::Builtin)
            return OperandShape::Builtin;
        break;
    default: break;
    }
    return OperandShape::Unknown;
}

bool Evaluator::vector_operand(const Expr& operand) {
    const auto shape = operand_shape(operand, 8);
    if (shape != OperandShape::Unknown) return shape == OperandShape::Vector;
    return is_vector(expression_type(operand));
}

EvaluationTask<std::optional<EvalValue>> Evaluator::binary_async(const Expr& expression, std::string_view operation,
                                                       const Expr& lhs, const Expr& rhs) {
    if (operation == "pointer_member" ||
        operation == "member") {
        auto pointer = (co_await meta_member_pointer_async(expression));
        if (!pointer) co_return std::nullopt;
        co_return co_await read_meta_pointer_async(*pointer, expression.location);
    }
    if (operation == "index") {
        const auto owner = expression_type(lhs);
        if (owner && owner->kind == Type::Kind::Vector) {
            auto pointer = (co_await meta_vector_lane_pointer_async(expression));
            if (!pointer) co_return std::nullopt;
            co_return co_await read_meta_pointer_async(*pointer, expression.location);
        }
    }
    auto left = (co_await this->expression_async(lhs));
    if (!left) co_return std::nullopt;
    if (is_vector(left->type) || vector_operand(rhs)) {
        auto right = (co_await this->expression_async(rhs));
        if (!right) co_return std::nullopt;
        co_return co_await vector_binary_values_async(operation, *left, *right, expression.location);
    }
    if ((operation == "==" || operation == "!=") &&
        (left->extra().bytes || left->pointer())) {
        const auto right_type = expression_type(rhs);
        if (left->extra().bytes || (right_type && right_type->kind == Type::Kind::Bytes)) {
            auto right = (co_await this->expression_async(rhs));
            if (!right) co_return std::nullopt;
            const std::string mismatch = "bytes compare only with bytes or a string";
            const auto a = co_await text_async(left, expression.location, mismatch);
            const auto b = co_await text_async(right, expression.location, mismatch);
            if (!a || !b) co_return std::nullopt;
            const bool equal = *a == *b;
            co_return EvalValue{UInt128{operation == "==" ? equal : !equal},
                                builtin_type(BuiltinType::Bool)};
        }
    }
    if (left->extra().tokens || left->extra().bytes || left->extra().buffer || left->extra().object) {
        fail(expression.location, "meta values do not support scalar operators");
        co_return std::nullopt;
    }
    if (operation == "&&" || operation == "||") {
        if (!known_truth(*left, expression.location)) co_return std::nullopt;
        const bool truth = left->truthy();
        if ((operation == "&&" && !truth) ||
            (operation == "||" && truth)) {
            co_return EvalValue{{operation == "||", 0},
                             builtin_type(BuiltinType::Bool)};
        }
        auto right = (co_await this->expression_async(rhs));
        if (!right || !known_truth(*right, expression.location)) co_return std::nullopt;
        co_return EvalValue{{right->truthy(), 0},
                         builtin_type(BuiltinType::Bool)};
    }
    auto right = (co_await this->expression_async(rhs));
    if (!right) co_return std::nullopt;
    if (operation != "index" && left->integer_scalar() && right->integer_scalar())
        co_return integer_binary_value(operation, *left, *right, expression.location);
    if (is_label_type(left->type) || is_label_type(right->type)) {
        if ((operation == "==" || operation == "!=") &&
            is_label_type(left->type) && is_label_type(right->type)) {
            if (left->extra().label_address && right->extra().label_address &&
                *left->extra().label_address == *right->extra().label_address)
                co_return EvalValue{UInt128{operation == "=="}, builtin_type(BuiltinType::Bool)};
            if (!left->extra().label_address && !right->extra().label_address) {
                if (!flat_code_addresses(expression.location)) co_return std::nullopt;
                const bool equal = left->integer == right->integer;
                co_return EvalValue{UInt128{operation == "==" ? equal : !equal}, builtin_type(BuiltinType::Bool)};
            }
            fail(expression.location, "comparison of distinct code labels depends on emitted addresses");
        } else fail(expression.location, "unsupported operation on a code label");
        co_return std::nullopt;
    }
    if (right->extra().tokens || right->extra().bytes || right->extra().buffer || right->extra().object) {
        fail(expression.location, "meta values do not support scalar operators");
        co_return std::nullopt;
    }
    const bool comparison = operation == "==" || operation == "!=" || operation == "<" ||
        operation == "<=" || operation == ">" || operation == ">=";
    if ((comparison && (left->pointer() || right->pointer())) ||
        (operation == "-" && left->pointer() && right->pointer()))
        co_return co_await compare_addresses_async(*left, *right, operation, expression.location);
    if (operation == "index") {
        if (left->extra().address)
            if (auto view = co_await constant_pointer_async(*left, expression.location)) left = std::move(view);
        if (left->extra().meta_pointer) {
            auto pointer = (co_await meta_pointer_offset_async(*left, *right, false,
                                               expression.location));
            if (!pointer) co_return std::nullopt;
            co_return co_await read_meta_pointer_async(*pointer, expression.location);
        }
        if (!left->extra().string || right->pointer()) {
            if (left->extra().address) fail(expression.location,
                "runtime/static storage cannot be read during translation-time evaluation");
            co_return std::nullopt;
        }
        co_return read_string_byte(*left, right->integer, expression.location);
    }
    if (((operation == "+" || operation == "-") && left->extra().string) || (operation == "+" && right->extra().string)) {
        auto base = left->extra().string ? *left : *right;
        const auto& index = left->extra().string ? *right : *left;
        base.edit().meta_pointer.emplace();
        base.edit().meta_pointer->immutable = base.extra().string;
        base.edit().meta_pointer->view_length = base.extra().string->size();
        base.edit().meta_pointer->position = base.extra().offset;
        auto value = co_await meta_pointer_offset_async(std::move(base), index, operation == "-", expression.location);
        if (value) {
            value->edit().offset = value->extra().meta_pointer->position;
            value->edit().meta_pointer.reset();
        }
        co_return value;
    }
    if ((operation == "+" || operation == "-") && left->extra().meta_pointer)
        co_return (co_await meta_pointer_offset_async(*left, *right, operation == "-",
                                   expression.location));
    if (operation == "+" && right->extra().meta_pointer)
        co_return (co_await meta_pointer_offset_async(*right, *left, false,
                                   expression.location));
    if (pointer_resolver_ && (left->extra().address || right->extra().address) &&
        (operation == "+" || operation == "-")) {
        auto source = expression.kind == Expr::Kind::Binary ? clone_expr(expression) : std::make_unique<Expr>();
        source->kind = Expr::Kind::Binary;
        source->text = operation;
        source->location = expression.location;
        auto a = value_expression(*left, lhs.location);
        auto b = value_expression(*right, rhs.location);
        if (!a || !b) co_return std::nullopt;
        // A compound assignment needs the type of its binary operation.
        if (expression.kind != Expr::Kind::Binary) {
            source->left = clone_expr(lhs);
            source->right = clone_expr(rhs);
        }
        const auto type = expression_type(expression.kind == Expr::Kind::Binary ? expression : *source);
        source->left = std::move(a);
        source->right = std::move(b);
        if (!type || type->kind != Type::Kind::Pointer) co_return std::nullopt;
        co_return co_await resolve_pointer_async(std::move(source), type);
    }
    if (left->pointer() || right->pointer()) {
        fail(expression.location, "emitted object addresses cannot be inspected during translation-time evaluation");
        co_return std::nullopt;
    }
    co_return co_await scalar_binary_values_async(operation, *left, *right, expression.location);
}

EvaluationTask<std::optional<EvalValue>> Evaluator::scalar_binary_values_async(std::string_view operation,
    const EvalValue& left, const EvalValue& right, SourceLocation location) {
    if (left.pointer() || right.pointer() ||
        (!is_integer(left.type) && !is_floating(left.type)) ||
        (!is_integer(right.type) && !is_floating(right.type))) {
        fail(location, "translation-time scalar operator requires numeric operands");
        co_return std::nullopt;
    }
    if (left.floating || right.floating)
        co_return (co_await calculate_floating_async(operation, left, right, location));
    co_return integer_binary_value(operation, left, right, location);
}

std::optional<EvalValue> Evaluator::integer_binary_value(std::string_view operation,
    const EvalValue& left, const EvalValue& right, SourceLocation location) {
    static constexpr std::pair<std::string_view, IntegerOperation> operations[] = {
        {"+", IntegerOperation::Add}, {"-", IntegerOperation::Subtract},
        {"*", IntegerOperation::Multiply}, {"/", IntegerOperation::Divide},
        {"%", IntegerOperation::Remainder}, {"&", IntegerOperation::And},
        {"|", IntegerOperation::Or}, {"^", IntegerOperation::Xor},
        {"<<", IntegerOperation::ShiftLeft}, {">>", IntegerOperation::ShiftRight},
        {"==", IntegerOperation::Equal}, {"!=", IntegerOperation::NotEqual},
        {"<", IntegerOperation::Less}, {"<=", IntegerOperation::LessEqual},
        {">", IntegerOperation::Greater}, {">=", IntegerOperation::GreaterEqual},
    };
    for (const auto& [token, opcode] : operations)
        if (operation == token) return calculate(opcode, left, right, location);
    return std::nullopt;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::call_expression_async(const Expr& expression) {
    if (!expression.left || expression.left->kind != Expr::Kind::Name) {
        fail(expression.location, "indirect calls are not permitted during translation-time evaluation");
        co_return std::nullopt;
    }
    if (expression.left->rare->deferred_generic_signature) {
        if (validation_phase_ == SourceValidationPhase::Definition) {
            fail_context(expression.location);
            co_return std::nullopt;
        }
        if (!program_.evaluation_prepare_expression) {
            fail(expression.location, "generic invocation preparation is unavailable");
            co_return std::nullopt;
        }
        auto prepared = clone_expr(expression);
        std::vector<std::pair<NameKey, TypePtr>> types;
        for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
            for (const auto& [name, cell] : scopes_[scope]) types.emplace_back(name, cell.value.type);
        const auto prepare = program_.evaluation_prepare_expression;
        if (!(co_await prepare.async(prepared, current_function_, types))) co_return std::nullopt;
        if (prepared->left->rare->deferred_generic_signature) {
            fail_context(expression.location);
            co_return std::nullopt;
        }
        co_return co_await call_expression_async(*prepared);
    }
    if (!expression.left->text.starts_with("$::") && !direct_function(*expression.left)) {
        fail(expression.location, "indirect calls are not permitted during translation-time evaluation");
        co_return std::nullopt;
    }
    // Do not retain the large intrinsic-dispatch frame across every
    // recursive user/helper call. Tree walkers otherwise exhaust the host
    // stack on modest public trees, well before their evaluation limits.
    if (expression.left->text.starts_with("$::")) co_return (co_await intrinsic_call_expression_async(expression));
    auto prepared = co_await prepare_call_async(expression);
    if (!prepared) co_return std::nullopt;
    co_return (co_await call_async(*prepared->function, prepared->arguments, expression.location));
}

// Resolves a direct call to a visible function and evaluates its arguments.
EvaluationTask<std::optional<Evaluator::PreparedCall>> Evaluator::prepare_call_async(const Expr& expression) {
    if (auto* blocked = resolve_function(
            program_, current_function_, *expression.left,
            [](const FunctionDecl& candidate) {
                return candidate.attribute("runtime_only") != nullptr;
            })) {
        if (const auto message = function_attribute_conflict(*blocked))
            fail(blocked->location, *message);
        else
            fail(expression.location,
                 "call to runtime-only function '" + blocked->name +
                     "' cannot be evaluated during translation");
        co_return std::nullopt;
    }
    auto* function = resolve_function(
        program_, current_function_, *expression.left,
        [](const FunctionDecl& candidate) {
            return candidate.body != nullptr &&
                   candidate.attribute("runtime_only") == nullptr &&
                   candidate.attribute("macro") == nullptr;
        });
    // A replaceable definition cannot predict the result or effects of
    // the linked call, even inside a wrapper with constant arguments.
    const auto replaceable = [&] {
        return function_entity_attribute(program_, *function, "weak") || interposable(*function);
    };
    if (!function || (resource_reporting_ == ResourceReporting::Speculative && replaceable())) {
        fail(expression.location,
             "call has no visible translation-time implementation");
        co_return std::nullopt;
    }
    if (expression.arguments.size() != function->parameters.size()) {
        fail(expression.location, "function call has an invalid argument count");
        co_return std::nullopt;
    }
    std::vector<EvaluatedCallArgument> arguments;
    for (std::size_t index = 0; index < expression.arguments.size(); ++index) {
        const auto& actual = *expression.arguments[index];
        const auto& parameter = function->parameters[index];
        EvaluatedCallArgument argument{{}, {}, actual.location};
        if (parameter.mode == ParameterMode::Out && discard_expression(actual)) {
            arguments.push_back(std::move(argument));
            continue;
        }
        const auto object = expression_type(actual, false);
        if (parameter.mode != ParameterMode::In && translation_lvalue(actual)) {
            // Form the designator once even for a nonmodifiable lvalue.
            // In particular, out does not read an uninitialized actual.
            auto pointer = co_await meta_designator_pointer_async(actual);
            if (!pointer || !pointer->extra().meta_pointer) {
                fail(actual.location, "runtime/static storage cannot be used as a translation-time output destination");
                co_return std::nullopt;
            }
            if (object && !object->is_const && object->kind != Type::Kind::Array &&
                object->kind != Type::Kind::Function)
                argument.destination = *pointer;
            if (parameter.mode == ParameterMode::InOut)
                argument.input = (co_await read_meta_pointer_async(*pointer, actual.location));
        } else {
            auto value = co_await expression_async(actual);
            if (!value) co_return std::nullopt;
            if (parameter.mode != ParameterMode::Out) argument.input = std::move(*value);
        }
        if (parameter.mode != ParameterMode::Out && !argument.input) co_return std::nullopt;
        arguments.push_back(std::move(argument));
    }
    co_return PreparedCall{function, std::move(arguments), expression.location};
}

// Execute either a loop's ordinary entry or the continuation following a
// partially entered body. Switch dispatch can bypass a loop's initial test
// and initializer, but subsequent tests/increments retain ordinary order.
EvaluationTask<Evaluator::Flow> Evaluator::loop_iterations_async(const Statement& loop, bool after_body) {
    const bool is_for = loop.kind == Statement::Kind::For;
    const Statement* body = is_for ? loop.second.get() : loop.first.get();
    if (!body) co_return {Flow::Failed};
    for (;;) {
        if (after_body && is_for)
            for (const auto& increment : loop.increments)
                if (!(co_await expression_async(*increment))) co_return {Flow::Failed};
        if ((after_body || loop.kind != Statement::Kind::DoWhile) && loop.condition) {
            const auto condition = (co_await expression_async(*loop.condition));
            if (!condition || !known_truth(*condition, loop.location)) co_return {Flow::Failed};
            if (!condition->truthy()) co_return {};
        }
        const auto flow = (co_await statement_async(*body));
        if (flow.kind == Flow::Return || flow.kind == Flow::Failed) co_return flow;
        if (flow.kind == Flow::Break) co_return {};
        after_body = true; // Both normal completion and continue reach the tail.
    }
}

void Evaluator::skipped_declaration(const Statement& node) {
    if (node.kind == Statement::Kind::DeclarationList) {
        for (const auto& child : node.statements) skipped_declaration(*child);
    } else if (node.kind == Statement::Kind::Declaration && node.declaration) {
        scopes_.back()[name_key(*node.declaration)] = {
            EvalValue{UInt128{}, clone_type(node.declaration->type)}, false,
            node.declaration->type->is_const};
    }
}

EvaluationTask<Evaluator::Flow> Evaluator::switch_statement_async(const Statement& statement) {
    if (!statement.condition || !statement.first)
        co_return {Flow::Failed};
    auto selector = (co_await expression_async(*statement.condition));
    if (!selector || selector->pointer() || !is_integer(selector->type))
        co_return {Flow::Failed};
    const auto promoted = promote_integer(integer_type(selector->type));
    selector = (co_await convert_async(*selector, builtin_integer(promoted),
                       statement.condition->location));
    if (!selector) co_return {Flow::Failed};

    const Statement* body = statement.first.get();
    std::vector<const Statement*> labels;
    const auto collect = [&](const auto& self, const Statement* node) -> bool {
            if (!node || node->kind == Statement::Kind::Switch) return true;
            if (!step(node->location)) return false;
            if (node->kind == Statement::Kind::Case ||
                node->kind == Statement::Kind::Default) {
                labels.push_back(node);
                return self(self, node->first.get());
            }
            for (const auto& child : node->statements)
                if (!self(self, child.get())) return false;
            return self(self, node->first.get()) && self(self, node->second.get());
        };
    if (!collect(collect, body)) co_return {Flow::Failed};
    if (labels.empty()) co_return {};
    std::optional<std::size_t> selected;
    std::optional<std::size_t> fallback;
    std::vector<UInt128> values;
    for (std::size_t index = 0; index < labels.size(); ++index) {
        const auto* label = labels[index];
        if (label->kind == Statement::Kind::Default) {
            if (fallback) {
                fail(label->location, "duplicate default label in switch");
                co_return {Flow::Failed};
            }
            fallback = index;
            continue;
        }
        if (!label->expression) co_return {Flow::Failed};
        std::optional<EvalValue> value;
        if (const auto found = validated_cases_.find(label); found != validated_cases_.end())
            value = EvalValue{found->second.value, builtin_type(found->second.type)};
        else value = co_await expression_async(*label->expression);
        if (!value || value->pointer() || !is_integer(value->type)) {
            fail(label->location, "case requires a translation-time integer constant");
            co_return {Flow::Failed};
        }
        const auto case_type = integer_type(value->type);
        const bool negative = integer_negative(value->integer, case_type);
        const auto magnitude = negative
            ? mask_to(negate(value->integer), case_type.bits)
            : value->integer;
        const bool representable = promoted.is_signed
            ? (negative ? !(shift_left(UInt128{1}, promoted.bits - 1) < magnitude)
                        : fits_signed_positive(magnitude, promoted.bits))
            : (!negative && fits_unsigned(magnitude, promoted.bits));
        if (!representable) {
            fail(label->location, "case value is not representable in the switch type");
            co_return {Flow::Failed};
        }
        value = (co_await convert_async(*value, builtin_integer(promoted), label->location));
        if (!value) co_return {Flow::Failed};
        for (const auto& prior : values) {
            if (prior == value->integer) {
                fail(label->location, "duplicate case value in switch");
                co_return {Flow::Failed};
            }
        }
        values.push_back(value->integer);
        if (value->integer == selector->integer) selected = index;
    }
    if (!selected) selected = fallback;
    if (!selected) co_return {};
    const auto* selected_label = labels[*selected];
    std::unordered_set<const Statement*> entry_path;
    const auto locate = [&](const auto& self, const Statement* node) -> bool {
        if (!node || node->kind == Statement::Kind::Switch) return false;
        bool found = node == selected_label;
        for (const auto& child : node->statements)
            if (!found) found = self(self, child.get());
        if (!found) found = self(self, node->first.get());
        if (!found) found = self(self, node->second.get());
        if (found) entry_path.insert(node);
        return found;
    };
    if (!locate(locate, body)) co_return {Flow::Failed};
    bool active = false;
    const auto execute = [&](const auto& self, const Statement* node) -> EvaluationTask<Flow> {
        if (!node) co_return {};
        if (node == selected_label) active = true;
        if (active) co_return (co_await this->statement_async(*node));
        if (!entry_path.contains(node)) {
            skipped_declaration(*node);
            co_return {};
        }
        if (node->kind == Statement::Kind::DeclarationList) {
            for (const auto& child : node->statements) {
                auto flow = (co_await self(self, child.get()));
                if (flow.kind != Flow::Normal) co_return flow;
            }
            co_return {};
        }
        if (node->kind == Statement::Kind::Compound) {
            scopes_.emplace_back();
            Flow flow;
            for (const auto& child : node->statements) {
                flow = (co_await self(self, child.get()));
                if (flow.kind != Flow::Normal) break;
            }
            pop_scope();
            co_return flow;
        }
        if (node->kind == Statement::Kind::Case || node->kind == Statement::Kind::Default)
            co_return (co_await self(self, node->first.get()));
        if (node->kind == Statement::Kind::If)
            co_return (co_await self(self, node->first && entry_path.contains(node->first.get())
                ? node->first.get() : node->second.get()));
        if (node->kind == Statement::Kind::While || node->kind == Statement::Kind::DoWhile ||
            node->kind == Statement::Kind::For) {
            const bool is_for = node->kind == Statement::Kind::For;
            if (is_for) {
                scopes_.emplace_back();
                if (node->first) skipped_declaration(*node->first);
            }
            auto flow = (co_await self(self, is_for ? node->second.get() : node->first.get()));
            if (flow.kind == Flow::Break) flow = {};
            else if (flow.kind == Flow::Normal || flow.kind == Flow::Continue)
                flow = (co_await loop_iterations_async(*node, true));
            if (is_for) pop_scope();
            co_return flow;
        }
        fail(node->location, "cannot enter this statement through a case/default label during translation");
        co_return {Flow::Failed};
    };
    auto flow = (co_await execute(execute, body));
    co_return flow.kind == Flow::Break ? Flow{} : flow;
}

EvaluationTask<Evaluator::Flow> Evaluator::statement_async(const Statement& statement) {
    if (!step(statement.location)) co_return {Flow::Failed};
    switch (statement.kind) {
    case Statement::Kind::DeclarationList:
        for (const auto& child : statement.statements) {
            auto flow = (co_await this->statement_async(*child));
            if (flow.kind != Flow::Normal) co_return flow;
        }
        co_return {};
    case Statement::Kind::Compound: {
        scopes_.emplace_back();
        for (const auto& child : statement.statements) {
            auto flow = (co_await this->statement_async(*child));
            if (flow.kind != Flow::Normal) {
                pop_scope();
                co_return flow;
            }
        }
        pop_scope();
        co_return {};
    }
    case Statement::Kind::Declaration: {
        if (!statement.declaration) co_return {Flow::Failed};
        if (statement.declaration->storage_static) {
            fail(statement.location, "runtime/static storage cannot be used during translation-time evaluation");
            co_return {Flow::Failed};
        }
        if (statement.declaration->location_name) {
            fail(statement.location, "physical local storage cannot be used during translation-time evaluation");
            co_return {Flow::Failed};
        }
        if (scopes_.back().contains(name_key(*statement.declaration))) {
            fail(statement.location, "local cell is declared more than once in the same scope");
            co_return {Flow::Failed};
        }
        const auto prepared = validated_initializers_.find(statement.declaration.get());
        const auto* initializer_plan = prepared == validated_initializers_.end() ? nullptr : &prepared->second;
        EvalValue value{UInt128{}, clone_type(initializer_plan ? initializer_plan->type : statement.declaration->type)};
        if (statement.declaration->dynamic_array_bound) {
            auto count = (co_await expression_async(*statement.declaration->dynamic_array_bound));
            if (!count || !is_integer(count->type) ||
                integer_negative(count->integer, integer_type(count->type)) ||
                count->integer == UInt128{} || count->integer.high != 0 ||
                count->integer.low > std::numeric_limits<std::uint32_t>::max() ||
                !fits_unsigned(count->integer, program_.address_bits)) {
                fail(statement.location, "translation-time array bound must be a positive target-sized integer");
                co_return {Flow::Failed};
            }
            value.type->lanes = static_cast<std::uint32_t>(count->integer.low);
        }
        const bool provides_storage = has_attribute(statement.declaration->attributes, "storage");
        const bool aggregate_type = (value.type->kind == Type::Kind::Vector && !value.type->scalable) ||
            value.type->kind == Type::Kind::Record || value.type->kind == Type::Kind::Array;
        std::shared_ptr<EvalBuffer> scalar_storage;
        if (aggregate_type || provides_storage) {
            auto object = co_await new_object_async(value.type, statement.location, false, provides_storage);
            if (!object) co_return {Flow::Failed};
            if (aggregate_type) value = std::move(*object);
            else scalar_storage = std::move(object->edit().object);
        }
        auto& declared = scopes_.back()[name_key(*statement.declaration)];
        declared = {value, value.extra().object != nullptr, statement.declaration->type->is_const};
        declared.storage = std::move(scalar_storage);
        if (statement.declaration->initializer) {
            const auto unbraced = unbrace_initializer(*statement.declaration->initializer, value.type);
            if (!unbraced.value) {
                fail(unbraced.error ? unbraced.error_location : statement.location,
                     unbraced.error ? unbraced.error : "invalid initializer");
                co_return {Flow::Failed};
            }
            const auto& source = *unbraced.value;
            const bool aggregate = source.kind == Expr::Kind::AggregateInitializer ||
                (source.kind == Expr::Kind::String && value.type->kind == Type::Kind::Array);
            std::optional<EvalValue> initializer;
            if (aggregate) initializer = co_await initialize_object_async(source, value.type,
                                                                           initializer_plan, provides_storage);
            else initializer = co_await expression_async(source);
            if (!initializer) co_return {Flow::Failed};
            if (!aggregate) initializer = (co_await convert_async(*initializer, statement.declaration->type, statement.location));
            if (!initializer) co_return {Flow::Failed};
            auto& cell = scopes_.back()[name_key(*statement.declaration)];
            if (cell.value.extra().object) {
                // Initialization preserves an address already formed for this cell.
                *cell.value.extra().object = *initializer->extra().object;
            } else if (cell.storage) {
                EvalValue storage{UInt128{}, cell.value.type};
                storage.edit().object = cell.storage;
                auto pointer = object_pointer(storage);
                pointer.type->pointee->is_const = false;
                if (!(co_await store_meta_pointer_async(pointer, initializer, statement.location))) co_return {Flow::Failed};
            } else cell.value = *initializer;
            cell.initialized = true;
        }
        co_return {};
    }
    case Statement::Kind::Expression:
        if (statement.expression && !(co_await expression_async(*statement.expression))) {
            co_return {Flow::Failed};
        }
        co_return {};
    case Statement::Kind::Return: {
        if (!statement.expression) co_return {Flow::Return, {}, statement.location};
        // A tail call transfers in place of this frame unless the frame or
        // the call has outputs to copy out.
        const auto* call = returned_call(statement);
        if (call && call->left &&
            std::any_of(statement.attributes.begin(), statement.attributes.end(),
                        [](const Attribute& attribute) { return attribute.name == "musttail"; }) &&
            call->left->kind == Expr::Kind::Name && !call->left->text.starts_with("$::") &&
            !call->left->rare->deferred_generic_signature && current_function_ &&
            std::all_of(current_function_->parameters.begin(), current_function_->parameters.end(),
                        [](const ParameterDecl& parameter) {
                            return parameter.mode == ParameterMode::In;
                        })) {
            auto prepared = co_await prepare_call_async(*call);
            if (!prepared) co_return Flow{Flow::Failed};
            if (std::none_of(prepared->arguments.begin(), prepared->arguments.end(),
                             [](const EvaluatedCallArgument& argument) {
                                 return argument.destination.has_value();
                             })) {
                Flow flow{Flow::Return, {}, statement.location};
                flow.tail = std::make_shared<PreparedCall>(std::move(*prepared));
                co_return flow;
            }
            auto value = co_await call_async(*prepared->function, prepared->arguments, call->location);
            co_return value ? Flow{Flow::Return, std::move(value), statement.location} : Flow{Flow::Failed};
        }
        auto value = (co_await expression_async(*statement.expression));
        co_return value ? Flow{Flow::Return, std::move(value), statement.location} : Flow{Flow::Failed};
    }
    case Statement::Kind::If: {
        auto condition = (co_await expression_async(*statement.condition));
        if (!condition || !known_truth(*condition, statement.location)) co_return {Flow::Failed};
        if (condition->truthy()) {
            co_return (co_await this->statement_async(*statement.first));
        }
        if (statement.second) co_return co_await this->statement_async(*statement.second);
        co_return Flow{};
    }
    case Statement::Kind::Switch:
        co_return (co_await switch_statement_async(statement));
    case Statement::Kind::Case:
    case Statement::Kind::Default:
        if (statement.first) co_return co_await this->statement_async(*statement.first);
        co_return Flow{};
    case Statement::Kind::While:
    case Statement::Kind::DoWhile:
        co_return (co_await loop_iterations_async(statement));
    case Statement::Kind::For: {
        scopes_.emplace_back();
        auto initial = (co_await this->statement_async(*statement.first));
        if (initial.kind != Flow::Normal) {
            pop_scope();
            co_return initial;
        }
        const auto flow = (co_await loop_iterations_async(statement));
        pop_scope();
        co_return flow;
    }
    case Statement::Kind::Break: co_return {Flow::Break};
    case Statement::Kind::Continue: co_return {Flow::Continue};
    case Statement::Kind::Empty: co_return {};
    case Statement::Kind::StaticAssert: {
        if (!current_function_ || !evaluation_only(*current_function_)) {
            fail(statement.location, "block assertion was not prepared before evaluation");
            co_return {Flow::Failed};
        }
        // Do not create a type-only environment or cache this condition's
        // value. Every reached assertion observes the current call/iteration,
        // sharing its ordinary evaluation budgets and retained name bindings.
        const auto value = (co_await required_scalar_async(*statement.expression));
        if (!value || !known_truth(*value, statement.location)) co_return {Flow::Failed};
        if (!value->truthy()) {
            fail(statement.location, "$::static_assert failed: " + statement.assertion_message);
            co_return {Flow::Failed};
        }
        co_return {};
    }
    case Statement::Kind::Label:
    case Statement::Kind::Goto:
        fail(statement.location,
             "labels and goto are not permitted during translation-time "
             "evaluation");
        co_return {Flow::Failed};
    }
    co_return {Flow::Failed};
}

ContinuationTask<bool> run_eval_item_async(Program& program, std::size_t index,
    Diagnostics& diagnostics, LayoutQuery size_of, LayoutQuery align_of) {
    const auto& item = program.eval_items[index];
    const auto errors = diagnostics.errors();
    // A record of a translation-only function has no layout in the program
    // that was built.
    const auto complete = [](const LayoutQuery& built, const LayoutQuery& source) {
        return LayoutQuery([&built, &source](const TypePtr& type) -> ContinuationTask<std::optional<std::uint64_t>> {
            if (const auto known = co_await built.async(type); known || !source) co_return known;
            co_return co_await source.async(type);
        });
    };
    const auto size = complete(size_of, program.evaluation_size_of);
    const auto alignment = complete(align_of, program.evaluation_align_of);
    Evaluator evaluator(program, diagnostics, nullptr, item.source_namespace, &size, &alignment);
    evaluator.allow_effects();
    if (!(co_await evaluator.required_item_async(*item.expression))) evaluator.diagnose(item.location);
    co_return diagnostics.errors() == errors;
}

bool run_eval_item(Program& program, std::size_t index, Diagnostics& diagnostics,
                   const LayoutQuery& size_of, const LayoutQuery& align_of) {
    return run_eval_item_async(program, index, diagnostics, size_of, align_of).run();
}

} // namespace cross
