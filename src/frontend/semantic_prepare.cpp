// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/record_constraints.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/vector_constraints.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

bool Evaluator::validate_source_body(const FunctionDecl& function) {
    return validate_source_body_async(function).run();
}

const FunctionDecl* Evaluator::record_owner(const NominalTypeKey& key) {
    if (!key.identity || !key.identity->function_scope) return nullptr;
    const auto& scope = key.identity->function_scope;
    if (current_function_ && current_function_->function_scope == scope) return current_function_;
    for (const auto& [source, view] : invocation_functions_)
        if (view->function_scope == scope) return view.get();
    const auto* source = lexical_function(program_, scope);
    if (!source || !evaluation_only(*source)) return nullptr;
    auto& view = invocation_functions_[source];
    if (!view) view = copy_evaluation_declaration(*source);
    return view.get();
}

EvaluationTask<Evaluator::Preparation> Evaluator::prepare_record_attributes_async(std::vector<Attribute>& attributes,
    std::string_view subject, std::span<const std::pair<NameKey, TypePtr>> local_types) {
    bool deferred{};
    for (auto& attribute : attributes) {
        if (attribute.name == "packed") {
            if (attribute.arguments.empty()) continue;
            fail(attribute.location, "packed on " + std::string(subject) + " does not take arguments");
            co_return Preparation::Invalid;
        }
        if (attribute.name != "aligned") {
            fail(attribute.location, "attribute '" + attribute.name + "' is not valid on " + std::string(subject));
            co_return Preparation::Invalid;
        }
        if (attribute.arguments.size() != 1 || !attribute.expression_argument) {
            fail(attribute.location, "aligned on " + std::string(subject) + " requires one integer argument");
            co_return Preparation::Invalid;
        }
        bool needs_context{};
        const auto value = co_await probe_integer_async(*attribute.expression_argument, local_types,
            validation_phase_ == SourceValidationPhase::Definition ? &needs_context : nullptr, true);
        if (needs_context) { deferred = true; continue; }
        if (!value) co_return context_unavailable_ && !resource_exhausted_
            ? Preparation::Deferred : Preparation::Invalid;
        if (!alignment_value(*value)) {
            fail(attribute.location, "aligned argument must be a positive power-of-two integer constant");
            co_return Preparation::Invalid;
        }
        auto expression = clone_expr(*attribute.expression_argument);
        expression->evaluated_integer = value;
        attribute.expression_argument = std::move(expression);
    }
    co_return deferred ? Preparation::Deferred : Preparation::Ready;
}

// A size query can precede the processing of a static array whose bound
// comes from its initializer. Complete that bound from the initializer,
// evaluated in the object's own context; failures are left to the
// initializer's ordinary checks.
EvaluationTask<void> Evaluator::complete_initializer_extent_async(const TypePtr& type) {
    if (!type || type->kind != Type::Kind::Array || type->lanes || type->array_bound) co_return;
    const auto found = std::find_if(program_.objects.begin(), program_.objects.end(),
        [&](const auto& object) { return object->type == type && object->initializer; });
    if (found == program_.objects.end()) co_return;
    if (work_) work_->reads.repeatable = false;
    auto* object = found->get();
    const auto* owner = object_lexical_function(program_, *object);
    const auto source_namespace = owner ? owner->source_namespace : namespace_prefix(object->name);
    const LayoutQuery size_of = size_of_ ? *size_of_ : LayoutQuery{};
    const LayoutQuery align_of = align_of_ ? *align_of_ : LayoutQuery{};
    std::uint64_t count{};
    const auto type_of = [&](const Expr& value) { return expression_type(value, false); };
    mark_initializer_bases(*object->initializer, type, program_, type_of);
    const auto* unbraced = unbrace_initializer(*object->initializer, type).value;
    if (!unbraced) co_return;
    const auto& source = *unbraced;
    if (source.kind == Expr::Kind::String) {
        count = source.rare->string_value.size() + 1;
    } else if (const auto extent = initializer_base_extent(source, type, type_of)) {
        count = *extent;
    } else if (source.kind == Expr::Kind::AggregateInitializer) {
        std::uint64_t cursor{};
        for (const auto& entry : source.initializer_entries) {
            auto selected = cursor;
            if (!entry.designators.empty() && entry.designators.front().index &&
                entry.designators.front().kind == Expr::InitializerDesignator::Kind::Index) {
                const auto index = (co_await evaluate_target_integer_requirement_async(program_,
                    *entry.designators.front().final_index(), diagnostics_, size_of, align_of, source_namespace,
                    owner, {}, EvaluationIntegerContext::ProbeDefinition)).value;
                if (!index || index->value.high || integer_negative(index->value,
                        evaluation_integer_type(builtin_type(index->type), program_.address_bits)))
                    co_return;
                selected = index->value.low;
            }
            if (selected >= std::numeric_limits<std::uint32_t>::max()) co_return;
            cursor = selected + 1;
            count = std::max(count, cursor);
        }
    } else if (type->element &&
               type->element->kind == Type::Kind::Builtin && type->element->builtin == BuiltinType::U8) {
        Expr length;
        length.kind = Expr::Kind::Call;
        length.location = source.location;
        length.left = std::make_unique<Expr>();
        length.left->kind = Expr::Kind::Name;
        length.left->location = source.location;
        length.left->text = "$::meta::len";
        length.arguments.push_back(clone_expr(source));
        const auto bytes = (co_await evaluate_target_integer_requirement_async(program_, length,
            diagnostics_, size_of, align_of, source_namespace, owner, {},
            EvaluationIntegerContext::ProbeDefinition)).value;
        if (!bytes || bytes->value.high) co_return;
        count = bytes->value.low;
    }
    if (count && count <= std::numeric_limits<std::uint32_t>::max() &&
        fits_unsigned(UInt128{count}, program_.address_bits)) {
        type->lanes = static_cast<std::uint32_t>(count);
        program_.completed_arrays.push_back(object);
    }
}

EvaluationTask<Evaluator::Preparation> Evaluator::prepare_layout_async(const TypePtr& type, EvaluationLayoutKind kind) {
    if (!type) co_return Preparation::Ready;
    if (!type->rare->alignment_requests.empty()) {
        LayoutBindings scope{*this, current_function_};
        const auto prepared = co_await prepare_alignment_requests_async(type, layout_bindings_->storage.local_types);
        if (prepared != Preparation::Ready) co_return prepared;
    }
    if (type->kind == Type::Kind::Vector) {
        LayoutBindings scope{*this, current_function_};
        co_return co_await prepare_vector_extent_async(type, layout_bindings_->storage.local_types);
    }
    if (type->kind == Type::Kind::Array) {
        const auto element = co_await prepare_layout_async(type->element, kind);
        if (element == Preparation::Invalid) co_return element;
        if (kind == EvaluationLayoutKind::Alignment || type->lanes || !type->array_bound) co_return element;
        if (!preparing_type_bounds_.insert(type.get()).second) {
            fail(type->array_bound->location, "fixed array bound depends on its own layout");
            co_return Preparation::Invalid;
        }
        LayoutBindings scope{*this, current_function_};
        bool needs_context{};
        const auto value = co_await probe_integer_async(*type->array_bound, layout_bindings_->storage.local_types,
            validation_phase_ == SourceValidationPhase::Definition ? &needs_context : nullptr, true);
        preparing_type_bounds_.erase(type.get());
        if (needs_context) {
            type->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
            co_return Preparation::Deferred;
        }
        if (!value) co_return context_unavailable_ && !resource_exhausted_
            ? Preparation::Deferred : Preparation::Invalid;
        const auto bound = fixed_array_bound_value(*value, program_.address_bits);
        if (!bound) {
            fail(type->array_bound->location, "fixed array bound must be a positive integer representable in 32 bits");
            co_return Preparation::Invalid;
        }
        type->lanes = *bound;
        type->array_extent_dependency = Type::ArrayExtentDependency::None;
        program_.change_constant_address_layout();
        co_return element;
    }
    if (type->kind != Type::Kind::Record) co_return Preparation::Ready;
    const auto key = type->nominal_key();
    const auto* owner = record_owner(key);
    if (!owner || !evaluation_only(*owner) || !owner->generic_parameters.empty()) co_return Preparation::Ready;
    if (work_) work_->reads.repeatable = false;
    auto found = record_views_->find(key);
    if (found == record_views_->end()) {
        // Instantiate required generic calls on the definition graph before
        // copying it. That preparation has definition-only capabilities;
        // invocation values are resolved exclusively in the private view.
        const auto prepare_type = program_.evaluation_prepare_type;
        if (prepare_type &&
            !(co_await prepare_type.async(type, EvaluationLayoutKind::Complete)))
            co_return Preparation::Invalid;
        const auto* definition = program_.record_index.definition(program_, key);
        if (!definition) co_return Preparation::Ready;
        if (const auto error = record_source_error(*definition, program_, program_.record_index,
                &record_source_proofs_)) {
            fail(error->location, error->message);
            co_return Preparation::Invalid;
        }
        program_.constant_address_layout_revision.reset();
        found = record_views_->emplace(key, PreparedRecord{
            std::make_shared<RecordDecl>(copy_evaluation_declaration(*definition))}).first;
    }
    auto& record = found->second;
    auto& state = kind == EvaluationLayoutKind::Alignment ? record.alignment : record.complete;
    if (state == Preparation::Preparing) {
        fail(record.definition->location, "record layout depends on its own preparation");
        co_return Preparation::Invalid;
    }
    if (state != Preparation::Unprepared) co_return state;
    state = Preparation::Preparing;
    const auto* previous_function = current_function_;
    auto previous_namespace = std::move(current_namespace_);
    current_function_ = owner;
    current_namespace_ = owner->source_namespace;
    struct Restore {
        Evaluator& evaluator;
        const FunctionDecl* function;
        std::string name_space;
        ~Restore() { evaluator.current_function_ = function; evaluator.current_namespace_ = std::move(name_space); }
    } restore{*this, previous_function, std::move(previous_namespace)};
    LayoutBindings scope{*this, owner};
    bool deferred{};
    const auto accept = [&](Preparation result) {
        if (result == Preparation::Deferred) deferred = true;
        if (result == Preparation::Invalid) { state = result; return false; }
        return true;
    };
    if (kind == EvaluationLayoutKind::Complete) {
        if (!accept(co_await prepare_layout_async(type, EvaluationLayoutKind::Alignment))) co_return state;
    } else {
        if (!accept(co_await prepare_record_attributes_async(record.definition->attributes,
                "a record definition", layout_bindings_->storage.local_types))) co_return state;
        for (auto& member : record.definition->members)
            if (!accept(co_await prepare_record_attributes_async(member.attributes,
                    "a record member", layout_bindings_->storage.local_types))) co_return state;
    }
    for (auto& member : record.definition->members) {
        const auto prepared = co_await prepare_layout_async(member.type, kind);
        if (!accept(prepared)) co_return state;
        if (kind == EvaluationLayoutKind::Complete && prepared == Preparation::Ready && size_of_) {
            if (!(co_await size_of_->async(member.flexible() ? member.type->element : member.type))) {
                fail(member.location, "record member requires a complete target layout");
                state = Preparation::Invalid;
                co_return state;
            }
        }
        if (kind == EvaluationLayoutKind::Alignment || !member.bit_width) continue;
        bool needs_context{};
        const auto value = co_await probe_integer_async(*member.bit_width, layout_bindings_->storage.local_types,
            validation_phase_ == SourceValidationPhase::Definition ? &needs_context : nullptr, true);
        if (needs_context) { deferred = true; continue; }
        if (!value) {
            state = context_unavailable_ && !resource_exhausted_ ? Preparation::Deferred : Preparation::Invalid;
            co_return state;
        }
        std::optional<std::uint64_t> size;
        if (size_of_) size = co_await size_of_->async(member.type);
        if (!size) { state = Preparation::Invalid; co_return state; }
        const auto* error = bit_field_width_error(*value, program_.address_bits, *size * 8, !member.name.empty());
        if (error) { fail(member.location, error); state = Preparation::Invalid; co_return state; }
        member.bit_width->evaluated_integer = value;
    }
    state = deferred ? Preparation::Deferred : Preparation::Ready;
    co_return state;
}

EvaluationTask<Evaluator::Preparation> Evaluator::prepare_vector_extent_async(const TypePtr& type,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    if (const auto* error = vector_element_error(type->element)) {
        fail(type->rare->vector_bound ? type->rare->vector_bound->location :
            current_function_ ? current_function_->location : SourceLocation{}, error);
        co_return Preparation::Invalid;
    }
    if (type->lanes || !type->rare->vector_bound || type->element->kind == Type::Kind::Generic)
        co_return Preparation::Ready;
    if (!preparing_type_bounds_.insert(type.get()).second) {
        fail(type->rare->vector_bound->location, "vector bound depends on its own layout");
        co_return Preparation::Invalid;
    }
    bool needs_context{};
    const auto value = co_await probe_integer_async(*type->rare->vector_bound, local_types,
        validation_phase_ == SourceValidationPhase::Definition ? &needs_context : nullptr, true);
    preparing_type_bounds_.erase(type.get());
    if (needs_context) {
        type->vector_extent_dependency = Type::VectorExtentDependency::ExpansionContext;
        co_return Preparation::Deferred;
    }
    if (!value) co_return context_unavailable_ && !resource_exhausted_
        ? Preparation::Deferred : Preparation::Invalid;
    const auto extent = vector_bound_value(type, *value, program_.address_bits);
    if (!extent.lanes) {
        fail(type->rare->vector_bound->location, extent.error);
        co_return Preparation::Invalid;
    }
    type->lanes = *extent.lanes;
    type->vector_extent_dependency = Type::VectorExtentDependency::None;
    program_.change_constant_address_layout();
    co_return Preparation::Ready;
}

EvaluationTask<Evaluator::Preparation> Evaluator::prepare_alignment_requests_async(const TypePtr& type,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    if (!preparing_type_bounds_.insert(type.get()).second) {
        fail(type->rare->alignment_requests.front()->location, "type alignment depends on its own layout");
        co_return Preparation::Invalid;
    }
    const auto requests = std::move(type->rare.edit().alignment_requests);
    type->rare.edit().alignment_requests.clear();
    auto result = Preparation::Ready;
    for (const auto& request : requests) {
        if (result == Preparation::Invalid) {
            type->rare.edit().alignment_requests.push_back(request);
            continue;
        }
        bool needs_context{};
        const auto value = co_await probe_integer_async(*request, local_types,
            validation_phase_ == SourceValidationPhase::Definition ? &needs_context : nullptr, true);
        if (needs_context || (!value && context_unavailable_ && !resource_exhausted_)) {
            type->rare.edit().alignment_requests.push_back(request);
            result = Preparation::Deferred;
            continue;
        }
        const auto alignment = value ? alignment_value(*value) : std::nullopt;
        if (!alignment) {
            if (value) fail(request->location, "aligned argument must be a positive power-of-two integer constant");
            type->rare.edit().alignment_requests.push_back(request);
            result = Preparation::Invalid;
            continue;
        }
        if (type->alignment < *alignment) {
            type->alignment = *alignment;
            program_.change_constant_address_layout();
        }
    }
    preparing_type_bounds_.erase(type.get());
    co_return result;
}

EvaluationTask<bool> Evaluator::prepare_bound_types_async(const FunctionDecl& function, SourceValidationPhase phase) {
    if (!evaluation_only(function) || !function.generic_parameters.empty()) co_return true;
    LayoutBindings scope{*this, &function};
    // Nested prototypes add bindings only to this traversal.
    auto bindings = layout_bindings_->storage;
    std::unordered_map<const Type*, VariableDecl*> inferred_arrays;
    // A compound literal's omitted bound is prepared like a declaration's.
    std::vector<std::unique_ptr<VariableDecl>> literals;
    std::vector<const Statement*> declarations;
    if (function.body) declarations.push_back(function.body.get());
    while (!declarations.empty()) {
        const auto* statement = declarations.back();
        declarations.pop_back();
        if (statement->declaration) {
            auto& declaration = *statement->declaration;
            const auto& type = declaration.type;
            // Minimal evaluator clients can provide only a concrete
            // initializer plan. Without the structural service, leave
            // their ordinary source-validation/planning path intact.
            if (program_.evaluation_initializer_types && type && type->kind == Type::Kind::Array && !type->lanes && !type->array_bound &&
                declaration.initializer && !declaration.dynamic_array_bound)
                inferred_arrays.emplace(type.get(), &declaration);
        }
        for (const auto& child : statement->statements) declarations.push_back(child.get());
        if (statement->first) declarations.push_back(statement->first.get());
        if (statement->second) declarations.push_back(statement->second.get());
    }
    struct Work {
        TypePtr type;
        const Expr* expression{};
        const Statement* statement{};
        bool finish{};
    };
    std::vector<Work> work;
    const auto type = [&](TypePtr value) { if (value) work.push_back({std::move(value)}); };
    const auto expression = [&](const Expr* value) { if (value) work.push_back({{}, value}); };
    const auto attributes = [&](const std::vector<Attribute>& list) {
        for (const auto& attribute : list) {
            expression(attribute.expression_argument.get());
            for (const auto& binding : attribute.variadic_bindings) type(binding.type);
        }
    };
    type(function.return_type);
    for (const auto& parameter : function.parameters) {
        type(parameter.type);
        type(parameter.declared_array_type);
    }
    for (const auto& requirement : function.required_types) {
        type(requirement.type);
        type(requirement.compatible_with);
    }
    attributes(function.attributes);
    for (const auto index : program_.record_index.local(program_, function.function_scope.get())) {
        const auto& record = program_.records[index];
        if (record.complete) type(record_type(record));
    }
    if (function.body) work.push_back({{}, {}, function.body.get()});
    std::unordered_set<const Type*> seen_types;
    std::unordered_set<const Expr*> seen_expressions;
    while (!work.empty()) {
        auto next = std::move(work.back());
        work.pop_back();
        if (next.statement) {
            const auto& statement = *next.statement;
            attributes(statement.attributes);
            if (statement.declaration) {
                type(statement.declaration->type);
                expression(statement.declaration->initializer.get());
                expression(statement.declaration->dynamic_array_bound.get());
                attributes(statement.declaration->attributes);
            }
            expression(statement.expression.get());
            expression(statement.condition.get());
            for (const auto& increment : statement.increments) expression(increment.get());
            for (const auto& child : statement.statements) work.push_back({{}, {}, child.get()});
            if (statement.first) work.push_back({{}, {}, statement.first.get()});
            if (statement.second) work.push_back({{}, {}, statement.second.get()});
        } else if (next.expression) {
            const auto& source = *next.expression;
            if (!seen_expressions.insert(&source).second) continue;
            if (program_.evaluation_initializer_types && source.kind == Expr::Kind::CompoundLiteral &&
                source.type && source.left && source.type->kind == Type::Kind::Array &&
                !source.type->lanes && !source.type->array_bound) {
                auto& literal = *literals.emplace_back(std::make_unique<VariableDecl>());
                literal.location = source.location;
                literal.type = source.type;
                literal.initializer = clone_expr(*source.left);
                inferred_arrays.emplace(source.type.get(), &literal);
            }
            type(source.type);
            if (source.kind == Expr::Kind::Name)
                for (const auto& [name, local_type] : bindings.local_types)
                    if (name == name_key(source)) { type(local_type); break; }
            expression(source.left.get());
            expression(source.right.get());
            expression(source.third.get());
            for (const auto& argument : source.arguments) expression(argument.get());
            for (const auto& argument : source.rare->generic_arguments) {
                type(argument.type);
                expression(argument.value.get());
            }
            for (const auto& entry : source.initializer_entries) {
                expression(entry.value.get());
                for (const auto& designator : entry.designators)
                    for (const auto* bound : designator.bounds()) expression(bound->get());
            }
        } else if (next.type) {
            const auto& source = next.type;
            if (!next.finish) {
                if (!seen_types.insert(source.get()).second) continue;
                if (source->rare->pending_address_space) {
                    fail(source->rare->pending_address_space->second, "address_space requires a pointer declarator");
                    co_return false;
                }
                if (source->kind == Type::Kind::Pointer && program_.evaluation_address_space_type_error)
                    if (const auto issue = program_.evaluation_address_space_type_error(source->address_space)) {
                        fail(source->rare->address_space_location.valid() ? source->rare->address_space_location : function.location,
                             *issue);
                        co_return false;
                    }
                if (const auto* reason = source_array_element_error(source, program_)) {
                    fail(source->array_bound ? source->array_bound->location : function.location, reason);
                    co_return false;
                }
                work.push_back({source, {}, {}, true});
                type(source->element);
                type(source->pointee);
                if (const auto inferred = inferred_arrays.find(source.get()); inferred != inferred_arrays.end())
                    expression(inferred->second->initializer.get());
                expression(source->array_bound.get());
                expression(source->rare->vector_bound.get());
                for (const auto& request : source->rare->alignment_requests) expression(request.get());
                if (source->function) {
                    // This dependency walk uses exact NameKeys, so retaining
                    // all visited prototype cells cannot expose them by
                    // spelling in another scope. No value cell is created.
                    for (const auto& parameter : source->function->parameters)
                        bindings.local_types.emplace_back(name_key(parameter), parameter.type);
                    type(source->function->result);
                    for (const auto& parameter : source->function->parameters) {
                        type(parameter.type);
                        type(parameter.declared_array_type);
                    }
                }
                if (source->kind == Type::Kind::Record && source->nominal_identity &&
                    source->nominal_identity->function_scope == function.function_scope) {
                    const auto key = source->nominal_key();
                    if (work_) work_->reads.repeatable = false;
                    auto found = record_views_->find(key);
                    if (found == record_views_->end()) {
                        const auto prepare_type = program_.evaluation_prepare_type;
                        if (prepare_type &&
                            !(co_await prepare_type.async(source, EvaluationLayoutKind::Complete))) co_return false;
                        if (const auto definition = program_.record_definition(key)) {
                            if (const auto issue = record_source_error(*definition, program_,
                                    program_.record_index, &record_source_proofs_)) {
                                fail(issue->location, issue->message);
                                co_return false;
                            }
                            program_.constant_address_layout_revision.reset();
                            found = record_views_->emplace(key, PreparedRecord{
                                std::make_shared<RecordDecl>(copy_evaluation_declaration(*definition))}).first;
                        }
                    }
                    if (found != record_views_->end()) {
                        // Extend the same dependency graph into private
                        // nominal members. Their sizeof(local) operands
                        // must prepare that exact local type before the
                        // containing record's value requirements run.
                        attributes(found->second.definition->attributes);
                        for (const auto& member : found->second.definition->members) {
                            type(member.type);
                            expression(member.bit_width.get());
                            attributes(member.attributes);
                        }
                    }
                }
                continue;
            }
            if (!source->rare->alignment_requests.empty()) {
                const auto location = source->rare->alignment_requests.front()->location;
                const auto result = co_await prepare_alignment_requests_async(source, bindings.local_types);
                if (result == Preparation::Invalid) co_return false;
                if (result == Preparation::Deferred && phase == SourceValidationPhase::Invocation) {
                    fail_context(location);
                    co_return false;
                }
            }
            if (source->kind == Type::Kind::Record) {
                const auto result = co_await prepare_layout_async(source, EvaluationLayoutKind::Complete);
                if (result == Preparation::Invalid) co_return false;
                if (result == Preparation::Deferred && phase == SourceValidationPhase::Invocation) {
                    fail_context(function.location);
                    co_return false;
                }
                if (result == Preparation::Ready && program_.record_definition(source->nominal_key()) && size_of_) {
                    if (!(co_await size_of_->async(source))) {
                        fail(function.location, "record requires a complete target layout");
                        co_return false;
                    }
                }
                if (const auto found = record_views_->find(source->nominal_key()); found != record_views_->end())
                    for (const auto& member : found->second.definition->members) type(member.type);
                continue;
            }
            if (source->kind == Type::Kind::Vector) {
                const auto result = co_await prepare_vector_extent_async(source, bindings.local_types);
                if (result == Preparation::Invalid) co_return false;
                if (result == Preparation::Deferred && phase == SourceValidationPhase::Invocation) {
                    fail_context(source->rare->vector_bound->location);
                    co_return false;
                }
                continue;
            }
            if (const auto inferred = inferred_arrays.find(source.get()); inferred != inferred_arrays.end()) {
                const bool ready = co_await prepare_inferred_array_async(*inferred->second, program_, bindings.local_types,
                    [&](const Expr& operand, std::span<const std::pair<NameKey, TypePtr>> types,
                        const TypePtr& destination) -> EvaluationTask<SourceConstantProbe> {
                        SourceConstantProbe result;
                        result.value = co_await probe_integer_async(operand, types,
                            phase == SourceValidationPhase::Definition ? &result.needs_invocation_context : nullptr,
                            true, destination);
                        co_return result;
                    }, [&](SourceLocation at, std::string message) { fail(at, std::move(message)); },
                    phase == SourceValidationPhase::Invocation);
                if (!ready) co_return false;
            }
            if (source->kind != Type::Kind::Array || source->lanes || !source->array_bound) continue;
            bool needs_context{};
            const auto value = co_await probe_integer_async(*source->array_bound, bindings.local_types,
                phase == SourceValidationPhase::Definition ? &needs_context : nullptr, true);
            if (needs_context) {
                source->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
                continue;
            }
            if (!value) co_return false;
            const auto extent = fixed_array_bound_value(*value, program_.address_bits);
            if (!extent) {
                fail(source->array_bound->location,
                    "fixed array bound must be a positive integer representable in 32 bits");
                co_return false;
            }
            source->lanes = *extent;
            source->array_extent_dependency = Type::ArrayExtentDependency::None;
            program_.change_constant_address_layout();
        }
    }
    for (const auto& requirement : function.required_types) {
        if (!requirement.compatible_with) continue;
        const auto comparison = compare_source_types(requirement.type, requirement.compatible_with);
        if (comparison == TypeComparison::Different ||
            (comparison == TypeComparison::DeferredBound && phase == SourceValidationPhase::Invocation)) {
            fail(requirement.location, type_requirement_error(requirement));
            co_return false;
        }
    }
    co_return true;
}

EvaluationTask<bool> Evaluator::validate_generic_definitions_async() {
    for (std::size_t index = 0;; ++index) {
        // A probe can publish more specializations. Reacquire the span.
        const auto functions = program_.function_index.invocation_specializations(program_);
        if (index == functions.size()) break;
        const auto* function = functions[index];
        auto* valid = program_.validated_definitions;
        if (!function->body || (valid && valid->contains(function)) ||
            !generic_definitions_validated_.insert(function).second) continue;
        const auto result = co_await isolated_source_probe_async<bool>(nullptr, true,
            [&](Evaluator& probe) -> EvaluationTask<std::optional<bool>> {
                const bool meta = evaluation_only(*function);
                if (meta) {
                    probe.procedural_ = false;
                    probe.macro_context_.reset();
                    probe.call_context_.reset();
                }
                if (!(co_await probe.validate_source_body_async(*function, meta
                        ? SourceValidationPhase::Definition : SourceValidationPhase::Invocation)))
                    co_return std::nullopt;
                co_return true;
            });
        if (!result) co_return false;
        if (!valid) continue;
        valid->insert(function);
        generic_definitions_validated_.erase(function);
    }
    co_return true;
}

} // namespace cross
