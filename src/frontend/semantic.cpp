// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_enums.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_expand.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lift.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_warnings.hpp"

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

struct ExpansionSemantics::Impl {
    Program& program;
    Diagnostics& diagnostics;
    std::string mangling;
    GenericExpansionState state;
    OperatorBinder operators;
    std::unordered_set<std::size_t> active_enumerations;
    std::size_t next_assertion{};
    decltype(Program::evaluation_prepare_type) previous_type;
    decltype(Program::evaluation_prepare_function) previous_function;
    decltype(Program::evaluation_prepare_expression) previous_expression;
    decltype(Program::evaluation_prepare_enumerator) previous_enumerator;
    GenericAbiCanonicalizer previous_abi;

    Impl(Program& declarations, Diagnostics& reporter, std::string model,
         GenericAbiCanonicalizer canonical_abi)
        : program(declarations), diagnostics(reporter), mangling(std::move(model)),
          operators(program, diagnostics),
          previous_type(std::move(program.evaluation_prepare_type)),
          previous_function(std::move(program.evaluation_prepare_function)),
          previous_expression(std::move(program.evaluation_prepare_expression)),
          previous_enumerator(std::move(program.evaluation_prepare_enumerator)),
          previous_abi(std::move(program.canonical_callable_abi)) {
        state.expansion_evaluation = true;
        state.canonical_abi = canonical_abi ? std::move(canonical_abi) : previous_abi;
        program.canonical_callable_abi = state.canonical_abi;
        state.pointer_resolver = program.evaluation_pointer_resolver;
        state.rewrite_operator = [this](std::unique_ptr<Expr>& expression, const FunctionDecl* caller) {
            operators.rewrite(expression, caller, state);
        };
        program.evaluation_prepare_type = [this](const TypePtr& type, EvaluationLayoutKind kind) -> EvaluationTask<bool> {
            co_return co_await prepare_generic_layout_type_async(type, kind, program, diagnostics, state, mangling);
        };
        program.evaluation_prepare_function = [this](FunctionDecl& function) -> EvaluationTask<bool> {
            const auto errors = diagnostics.errors();
            struct Restore {
                GenericExpansionState& state;
                const FunctionDecl* previous;
                const FunctionDecl* prepared;
                ~Restore() {
                    state.forget(prepared);
                    state.invocation_owner = previous;
                }
            } restore{state, state.invocation_owner, &function};
            state.invocation_owner = &function;
            state.rewritten_functions.erase(&function);
            co_await rewrite_generic_function_async(function, program, diagnostics, state, mangling);
            co_return diagnostics.errors() == errors;
        };
        program.evaluation_prepare_expression = [this](std::unique_ptr<Expr>& expression,
            const FunctionDecl* caller, std::span<const std::pair<NameKey, TypePtr>> types) -> EvaluationTask<bool> {
            const auto errors = diagnostics.errors();
            struct Restore {
                GenericExpansionState& state;
                const FunctionDecl* previous;
                ~Restore() { state.invocation_owner = previous; }
            } restore{state, state.invocation_owner};
            ScopedGenericBindings restore_bindings{state};
            state.invocation_owner = caller;
            state.local_types.assign(types.begin(), types.end());
            state.locals.clear();
            for (const auto& [name, type] : types) state.locals.push_back(name);
            co_await rewrite_generic_expr_async(expression, caller, program, diagnostics, state, mangling);
            co_return diagnostics.errors() == errors;
        };
        program.evaluation_prepare_enumerator = [this](Program::EnumerationPosition position) -> EvaluationTask<bool> {
            if (position.declaration >= program.enumerations.size() ||
                position.enumerator >= program.enumerations[position.declaration].enumerators.size()) co_return false;
            if (const auto& owner = program.enumerations[position.declaration].nominal_identity;
                owner && owner->generic_owner) co_return false;
            if (const auto active = program.evaluation_enumerator_position; active &&
                (position.declaration > active->declaration ||
                 (position.declaration == active->declaration && position.enumerator >= active->enumerator)))
                co_return false;
            if (!active_enumerations.insert(position.declaration).second) co_return false;
            struct Pop {
                std::unordered_set<std::size_t>& active;
                std::size_t index;
                ~Pop() { active.erase(index); }
            } pop{active_enumerations, position.declaration};
            // A nested enum dependency must not inherit an outer function's
            // automatic-name classification while preparing generic arguments.
            ScopedGenericBindings restore_bindings{state};
            co_return co_await evaluate_enumerations_async(program, diagnostics, position.declaration,
                [this](std::unique_ptr<Expr>& expression) -> EvaluationTask<void> {
                    co_await rewrite_generic_expr_async(expression, nullptr, program, diagnostics, state, mangling);
                }, position);
        };
    }

    ~Impl() {
        program.evaluation_prepare_type = std::move(previous_type);
        program.evaluation_prepare_function = std::move(previous_function);
        program.evaluation_prepare_expression = std::move(previous_expression);
        program.evaluation_prepare_enumerator = std::move(previous_enumerator);
        program.canonical_callable_abi = std::move(previous_abi);
    }
};

ExpansionSemantics::ExpansionSemantics(Program& program, Diagnostics& diagnostics,
    std::string mangling, GenericAbiCanonicalizer canonical_abi)
    : impl_(std::make_unique<Impl>(program, diagnostics, std::move(mangling), std::move(canonical_abi))) {}

ExpansionSemantics::~ExpansionSemantics() = default;

TypePtr ExpansionSemantics::local_type(const VariableDecl& local) const {
    if (!local.type->omits_bound() || !local.initializer) return local.type;
    auto type = copy_type(local.type);
    complete_listed_array(type, local.initializer.get(), nullptr, impl_->program, impl_->state);
    return type;
}

ContinuationTask<bool> ExpansionSemantics::prepare_type_async(TypePtr type, SourceLocation location,
    std::vector<std::pair<NameKey, TypePtr>> locals) {
    const auto errors = impl_->diagnostics.errors();
    ScopedGenericBindings restore{impl_->state};
    complete_listed_arrays(impl_->program, impl_->state, 0);
    impl_->state.local_types = std::move(locals);
    for (const auto& [key, value] : impl_->state.local_types) impl_->state.locals.push_back(key);
    co_await rewrite_generic_type_bounds_async(type, nullptr, impl_->program, impl_->diagnostics,
        impl_->state, impl_->mangling, location);
    co_return errors == impl_->diagnostics.errors();
}

std::unique_ptr<FunctionDecl> ExpansionSemantics::prepare(const FunctionDecl& function) {
    return prepare_async(function).run();
}

ContinuationTask<std::unique_ptr<FunctionDecl>> ExpansionSemantics::prepare_async(const FunctionDecl& function) {
    GenericResourceFrame resource_frame(impl_->state, impl_->program);
    if (impl_->state.resource_failed(impl_->program)) co_return nullptr;
    auto result = copy_evaluation_declaration(function);
    // Forget the clone's address also when an error or an awaited
    // source/layout callback ends its preparation.
    struct RemoveEntryClone {
        GenericExpansionState& state;
        const FunctionDecl* function;
        ~RemoveEntryClone() { state.forget(function); }
    } remove_entry{impl_->state, result.get()};
    const auto errors = impl_->diagnostics.errors();
    // Expansion declarations grow monotonically. Validate newly published
    // generic interfaces before instantiation, just as in ordinary expansion;
    // otherwise their deferred promises disappear with helper erasure.
    if (!validate_generic_redeclarations(impl_->program, impl_->state, impl_->diagnostics)) co_return nullptr;
    if (!impl_->operators.refresh(impl_->state)) co_return nullptr;
    for (auto& assertion : result->deferred_static_assertions)
        impl_->program.static_assertions.push_back(std::move(assertion));
    result->deferred_static_assertions.clear();
    co_await rewrite_generic_function_async(*result, impl_->program, impl_->diagnostics, impl_->state, impl_->mangling);
    // Entry clones are invocation-local. Only declaration-view helper bodies
    // and concrete instances have stable identities in the persistent cache.
    if (impl_->diagnostics.errors() == errors) co_await validate_assertions_async();
    co_return impl_->diagnostics.errors() == errors ? std::move(result) : nullptr;
}

bool ExpansionSemantics::validate_assertions() {
    return validate_assertions_async().run();
}

ContinuationTask<bool> ExpansionSemantics::validate_assertions_async() {
    GenericResourceFrame resource_frame(impl_->state, impl_->program);
    if (impl_->state.resource_failed(impl_->program)) co_return false;
    const auto errors = impl_->diagnostics.errors();
    auto& assertions = impl_->program.static_assertions;
    // Publication can grow the vector during either suspended proof. Keep the
    // active declaration owned and restore it even if a callback throws.
    while (impl_->next_assertion < assertions.size() && impl_->diagnostics.errors() == errors) {
        const auto index = impl_->next_assertion++;
        auto assertion = std::move(assertions[index]);
        struct RestoreAssertion {
            std::vector<StaticAssertDecl>& declarations;
            std::size_t index;
            StaticAssertDecl& assertion;
            ~RestoreAssertion() { declarations[index] = std::move(assertion); }
        } restore_assertion{assertions, index, assertion};
        FunctionDecl context;
        context.source_namespace = assertion.source_namespace;
        if (assertion.location.file)
            context.source_unit = assertion.location.file->source_unit_at(assertion.location.line);
        auto* owner = assertion_lexical_function(impl_->program, assertion);
        {
            ScopedGenericBindings restore_bindings{impl_->state};
            impl_->state.local_types = assertion.local_types;
            for (const auto& [name, type] : assertion.local_types) impl_->state.locals.push_back(name);
            co_await rewrite_generic_expr_async(assertion.condition, owner ? owner : &context, impl_->program,
                impl_->diagnostics, impl_->state, impl_->mangling);
        }
        if (impl_->diagnostics.errors() == errors)
            co_await validate_static_assertion_async(impl_->program, impl_->diagnostics, assertion, &context);
    }
    co_return impl_->diagnostics.errors() == errors;
}

bool ExpansionSemantics::validate_source(const FunctionDecl& function) {
    return validate_source_async(function).run();
}

ContinuationTask<bool> ExpansionSemantics::validate_source_async(const FunctionDecl& function) {
    auto prepared = co_await prepare_async(function);
    if (!prepared) co_return false;
    Evaluator validator(impl_->program, impl_->diagnostics, prepared.get(),
        prepared->source_namespace, &impl_->program.evaluation_size_of,
        &impl_->program.evaluation_align_of);
    if (co_await validator.validate_source_body_async(*prepared)) co_return true;
    validator.diagnose(prepared->location);
    co_return false;
}

void discard_unreferenced_invocation_specializations(Program& program);

bool expand_semantics(Program& program, Diagnostics& diagnostics,
                      bool evaluate_calls, std::string_view mangling,
                      std::string_view default_abi,
                      const GenericPointerResolver& pointer_resolver,
                      const GenericAbiCanonicalizer& canonical_abi,
                      const EvaluationLayoutInstaller& install_layout, unsigned jobs) {
    struct RestoreAbiResolver {
        Program& program;
        GenericAbiCanonicalizer previous;
        ~RestoreAbiResolver() { program.canonical_callable_abi = std::move(previous); }
    } restore_abi{program, std::move(program.canonical_callable_abi)};
    program.canonical_callable_abi = canonical_abi ? canonical_abi : restore_abi.previous;
    // Generated code brings copies of the helper-local definitions that it names.
    // Keep one definition of each; their owner's records are laid out for runtime.
    std::vector<std::shared_ptr<const FunctionScopeIdentity>> carried_owners;
    std::unordered_set<NominalTypeKey, NominalTypeKeyHash> defined;
    for (const auto& record : program.records)
        if (record.complete && !record.carried) defined.insert(record.nominal_key());
    for (const auto& enumeration : program.enumerations)
        if (!enumeration.carried) defined.insert(enumeration.nominal_key());
    std::erase_if(program.records, [&](const RecordDecl& record) {
        if (!record.carried) return false;
        carried_owners.push_back(record.nominal_identity->function_scope);
        return !defined.insert(record.nominal_key()).second;
    });
    program.record_index = {};
    std::erase_if(program.enumerations, [&](const EnumDecl& enumeration) {
        return enumeration.carried && !defined.insert(enumeration.nominal_key()).second;
    });
    program.enumerator_index = {};
    merge_declaration_attributes(program, diagnostics);
    if (diagnostics.errors() != 0) return false;
    if (!validate_attribute_names(program, diagnostics, jobs)) return false;
    if (!validate_check_attributes(program, diagnostics)) return false;
    SourceWarnings(program, diagnostics).run();
    if (diagnostics.errors() != 0) return false;
    if (!expand_generics(program, diagnostics, mangling, pointer_resolver,
                         program.canonical_callable_abi)) {
        if (diagnostics.errors() == 0) {
            diagnostics.command_error("generic expansion failed without a diagnostic");
        }
        return false;
    }
    materialize_enumerators(program, diagnostics);
    lift_initializer_table_entries(program, diagnostics);
    if (diagnostics.errors() != 0) return false;
    lift_function_pointer_adapters(program, default_abi);
    CompoundLiteralLifter(program).run();
    StringPoolLifter(program).constant_pointers();
    const auto remember_record_owner = [&](const FunctionDecl& function) {
        if (evaluation_only(function) && function.function_scope &&
            std::find(carried_owners.begin(), carried_owners.end(), function.function_scope) == carried_owners.end() &&
            std::find(program.translation_only_record_scopes.begin(), program.translation_only_record_scopes.end(),
                function.function_scope) == program.translation_only_record_scopes.end())
            program.translation_only_record_scopes.push_back(function.function_scope);
    };
    for (const auto& function : program.functions) remember_record_owner(*function);
    for (const auto& function : program.expansion_definitions) remember_record_owner(*function);
    // Operator attributes have been validated and all bound expressions became
    // ordinary calls during generic/required-expression preparation.
    for (auto& function : program.functions)
        std::erase_if(function->attributes, [](const Attribute& attribute) {
            return attribute.name == "operator";
        });
    if (install_layout) install_layout(program);
    if (diagnostics.errors() != 0) return false;
    if (!expand_evaluation(program, diagnostics, evaluate_calls)) {
        if (diagnostics.errors() == 0) {
            diagnostics.command_error("compile-time evaluation failed without a diagnostic");
        }
        return false;
    }
    discard_unreferenced_invocation_specializations(program);
    if (!expand_raw_inline(program, diagnostics)) {
        if (diagnostics.errors() == 0) {
            diagnostics.command_error("raw-compatible inlining failed without a diagnostic");
        }
        return false;
    }
    lift_string_literals(program);
    // Later evaluators read the initializers as they stay.
    ++program.evaluation_phase;
    return true;
}

// Translation-only uses do not create a runtime-code obligation for a private
// specialization. Preserve any surviving direct, indirect or symbolic use,
// including transitive helpers, before discarding evaluation-only instances.
void discard_unreferenced_invocation_specializations(Program& program) {
    if (program.function_index.invocation_specializations(program).empty()) return;
    std::unordered_set<const FunctionDecl*> live;
    std::vector<const FunctionDecl*> work;
    const auto keep = [&](const FunctionDecl* function) {
        if (function && live.insert(function).second) work.push_back(function);
    };
    const auto expressions = [&](const Expr* root, const FunctionDecl* caller) {
        std::vector<const Expr*> pending{root};
        while (!pending.empty()) {
            const auto* expression = pending.back(); pending.pop_back();
            if (!expression) continue;
            if (expression->kind == Expr::Kind::Name)
                keep(resolve_function(program, caller, *expression, [](const FunctionDecl&) { return true; }));
            if (expression->rare->evaluated_address) keep(expression->rare->evaluated_address->function);
            if (expression->name_context && expression->name_context->label_address)
                keep(expression->name_context->label_address->owner);
            for (const auto& relocation : expression->rare->object_relocations)
                std::visit([&](const auto& address) {
                    using Address = std::decay_t<decltype(address)>;
                    if constexpr (std::is_same_v<Address, AddressConstant>) keep(address.function);
                    else keep(address.owner);
                }, relocation.address);
            pending.push_back(expression->left.get());
            pending.push_back(expression->right.get());
            pending.push_back(expression->third.get());
            for (const auto& argument : expression->arguments) pending.push_back(argument.get());
            for (const auto& entry : expression->initializer_entries) {
                pending.push_back(entry.value.get());
                for (const auto& designator : entry.designators)
                    for (const auto* bound : designator.bounds()) pending.push_back(bound->get());
            }
        }
    };
    for (const auto& function : program.functions)
        if (!function->invocation_specialization || function->linkage == Linkage::Global ||
            function->attribute("used") || function->attribute("retain")) keep(function.get());
    for (const auto& object : program.objects) {
        FunctionDecl context;
        context.source_namespace = namespace_prefix(object->name);
        context.source_unit = object->source_unit;
        expressions(object->initializer.get(), &context);
    }
    while (!work.empty()) {
        const auto* function = work.back(); work.pop_back();
        std::vector<const Statement*> statements{function->body.get()};
        while (!statements.empty()) {
            const auto* statement = statements.back(); statements.pop_back();
            if (!statement) continue;
            expressions(statement->expression.get(), function);
            expressions(statement->condition.get(), function);
            for (const auto& increment : statement->increments) expressions(increment.get(), function);
            if (statement->declaration) {
                expressions(statement->declaration->initializer.get(), function);
                expressions(statement->declaration->dynamic_array_bound.get(), function);
            }
            statements.push_back(statement->first.get());
            statements.push_back(statement->second.get());
            for (const auto& child : statement->statements) statements.push_back(child.get());
        }
    }
    if (std::erase_if(program.functions, [&](const auto& function) {
            return function->invocation_specialization && !live.contains(function.get());
        }))
        program.function_index = {};
}

} // namespace cross
