// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_expand.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_rewrite.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/semantic_warnings.hpp"
#include "frontend/source_type_query.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

namespace {

// Marks the bases of the brace lists of static initializers, local
// declarations, and compound literals, for the passes up to lowering.
void mark_program_initializer_bases(Program& program) {
    const auto mark = [&](FunctionDecl* owner, const auto& visit) {
        std::optional<GenericExpansionState> state;
        const auto type_of = [&](const Expr& value) {
            if (!state) {
                state.emplace();
                if (owner) collect_function_types(*owner, *state);
            }
            return infer_generic_actual(value, owner, program, *state, false);
        };
        visit([&](Expr* root, const TypePtr& type) {
            if (root && type) mark_initializer_bases(*root, type, program, type_of);
            std::vector<Expr*> pending{root};
            while (!pending.empty()) {
                auto* node = pending.back();
                pending.pop_back();
                if (!node) continue;
                if (node->kind == Expr::Kind::CompoundLiteral && node->left)
                    mark_initializer_bases(*node->left, node->type, program, type_of);
                pending.push_back(node->left.get());
                pending.push_back(node->right.get());
                pending.push_back(node->third.get());
                for (auto& argument : node->arguments) pending.push_back(argument.get());
                for (auto& entry : node->initializer_entries) pending.push_back(entry.value.get());
            }
        });
    };
    for (auto& object : program.objects)
        if (object->initializer)
            mark(object_lexical_function(program, *object), [&](const auto& root) {
                root(object->initializer.get(), object->type);
            });
    for (auto& function : program.functions) {
        if (!function->body || !function->generic_parameters.empty()) continue;
        mark(function.get(), [&](const auto& root) {
            std::vector<Statement*> pending{function->body.get()};
            while (!pending.empty()) {
                auto& statement = *pending.back();
                pending.pop_back();
                if (statement.declaration) {
                    root(statement.declaration->initializer.get(), statement.declaration->type);
                    root(statement.declaration->dynamic_array_bound.get(), nullptr);
                }
                root(statement.expression.get(), nullptr);
                root(statement.condition.get(), nullptr);
                for (auto& increment : statement.increments) root(increment.get(), nullptr);
                for (auto& child : statement.statements) pending.push_back(child.get());
                if (statement.first) pending.push_back(statement.first.get());
                if (statement.second) pending.push_back(statement.second.get());
            }
        });
    }
}

EvaluationTask<bool> expand_evaluation_impl_async(Program& program, Diagnostics& diagnostics,
                       bool opportunistic) {
    mark_program_initializer_bases(program);
    // Initializers spell lifted strings, compound literals, and adapters
    // here; the passes after this one erase functions and fold initializers.
    EvaluationPhase phase{program};
    // Each instance is validated once for all the evaluators below.
    struct ValidDefinitions {
        Program& program;
        std::unordered_set<const FunctionDecl*> functions;
        std::unordered_set<const FunctionDecl*>* previous{std::exchange(program.validated_definitions, &functions)};
        ~ValidDefinitions() { program.validated_definitions = previous; }
    } valid_definitions{program, {}};
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.invalid_constant_address_context || program.evaluation_resource_errors != epoch; };
    const bool typed_warnings = TypedWarnings::wanted(program, diagnostics);
    CheckerEvaluators checkers;
    // These functions disappear before runtime HIR declaration merging. Check
    // their source interfaces here, without assigning a physical call ABI.
    std::unordered_set<std::string_view> meta_names;
    for (const auto& function : program.functions)
        if (function->has_meta_signature()) meta_names.insert(function->name);
    std::unordered_map<std::string_view, std::size_t> next_declaration;
    for (const auto& function : program.functions) {
        const auto& left = *function;
        if (!meta_names.contains(left.name)) continue;
        const auto declarations = program.functions_named(left.name);
        const bool left_meta = left.has_meta_signature();
        for (const auto* declaration : declarations.subspan(++next_declaration[left.name])) {
            const auto& right = *declaration;
            if ((!left_meta && !right.has_meta_signature()) || !same_function_entity(left, right)) continue;
            if (left.body && right.body)
                diagnostics.error(right.location, "duplicate definition of meta helper '" + right.name + "'");
            else if (left.linkage != right.linkage ||
                !same_type(function_type(left.return_type, left.parameters, left.variadic),
                           function_type(right.return_type, right.parameters, right.variadic)))
                diagnostics.error(right.location, "declarations of meta helper '" + right.name +
                    "' have incompatible interfaces");
        }
    }
    for (std::size_t record_index = 0; record_index < program.records.size(); ++record_index) {
        const auto identity = program.records[record_index].nominal_identity;
        const auto* owner = identity ? lexical_function(program, identity->function_scope) : nullptr;
        if (owner && evaluation_only(*owner)) continue;
        for (std::size_t member_index = 0;
             member_index < program.records[record_index].members.size(); ++member_index) {
            auto& member = program.records[record_index].members[member_index];
            if (contains_meta_type(member.type))
                diagnostics.error(member.location, "meta values cannot be record members");
            if (!member.bit_width || contains_layout_query(*member.bit_width)) continue;
            // Keep the allocated requirement visible to nested source/layout
            // queries. Preparation may grow either vector; reacquire its slot
            // after suspension rather than borrowing that slot across the proof.
            const auto* width = member.bit_width.get();
            Evaluator evaluator(program, diagnostics, nullptr);
            const auto value = co_await evaluator.required_integer_async(*width);
            if (value) replace_required_integer(
                program.records[record_index].members[member_index].bit_width,
                *value, program.address_bits);
            else evaluator.diagnose(width->location);
            if (stopped()) co_return false;
        }
    }
    program.constant_address_layout_revision = 0;
    struct InvalidateAddressLayout {
        Program& program;
        ~InvalidateAddressLayout() { program.constant_address_layout_revision.reset(); }
    } invalidate_address_layout{program};
    const auto check_roots = [&]() -> EvaluationTask<bool> {
        for (const auto& object : program.objects) {
            if (!object->initializer) continue;
            auto* owner = object_lexical_function(program, *object);
            FunctionDecl context;
            context.source_namespace = namespace_prefix(object->name);
            context.source_unit = object->source_unit;
            GenericExpansionState scope;
            if (owner) collect_function_types(*owner, scope);
            co_await TypedWarnings(program, diagnostics, owner ? *owner : context, checkers)
                .root_async(*object->initializer, object->type, std::move(scope.local_types));
            if (stopped()) co_return false;
        }
        for (const auto& assertion : program.static_assertions) {
            auto* owner = assertion_lexical_function(program, assertion);
            FunctionDecl context;
            context.source_namespace = assertion.source_namespace;
            if (assertion.location.file)
                context.source_unit = assertion.location.file->source_unit_at(assertion.location.line);
            co_await TypedWarnings(program, diagnostics, owner ? *owner : context, checkers)
                .root_async(*assertion.condition, {}, assertion.local_types);
            if (stopped()) co_return false;
        }
        co_return diagnostics.errors() == 0;
    };
    // The walk includes bodies introduced by expanders, even those in
    // initializers and assertions. Check the roots once after source bodies.
    bool roots_pending = typed_warnings;
    // Validation can append instances. Without translation-only functions
    // there is no runtime address of one to diagnose.
    bool check_addresses = program.expansion_constant_reads || !program.evaluation_definitions.empty();
    std::size_t examined = 0;
    for (std::size_t index = 0; index < program.functions.size() || roots_pending; ++index) {
        if (index == program.functions.size()) {
            if (diagnostics.errors() || !(co_await check_roots())) co_return false;
            roots_pending = false;
            if (index == program.functions.size()) break;
        }
        auto* function = program.functions[index].get();
        if (!function->body) continue;
        const auto body_errors = diagnostics.errors();
        while (!check_addresses && examined < program.functions.size())
            check_addresses = evaluation_only(*program.functions[examined++]);
        std::vector<NameMap<bool>> scopes(1);
        for (const auto& parameter : function->parameters)
            scopes.back()[name_key(parameter)] = parameter.type->is_const;
        struct Frame { const Expr* expression; bool direct_callee; };
        std::vector<Frame> expressions;
        const auto check_expression = [&](const Expr* root) {
            if (!root) return;
            expressions.push_back({root, false});
            while (!expressions.empty()) {
                const auto [expression, direct_callee] = expressions.back();
                expressions.pop_back();
                if (!expression) continue;
                if (expression->kind == Expr::Kind::Call && expression->left &&
                    expression->left->kind == Expr::Kind::Name &&
                    expression->left->text == "$::io::write" && !evaluation_only(*function))
                    diagnostics.error(expression->location,
                        "$::io::write can be called only in an eval_only function or a file-scope $::eval item");
                if (check_addresses && expression->kind == Expr::Kind::Name && !direct_callee &&
                    std::none_of(scopes.rbegin(), scopes.rend(),
                        [key = name_key(*expression)](const auto& scope) {
                            return scope.contains(key);
                        }) && !resolve_object(program, function, *expression)) {
                    if (const auto* target = resolve_function(program, function, *expression,
                            [](const FunctionDecl& candidate) { return evaluation_only(candidate); }))
                        diagnostics.error(expression->location,
                            "eval-only function '" + target->name + "' has no runtime address");
                }
                const bool write = expression->kind == Expr::Kind::Assign ||
                    (expression->kind == Expr::Kind::Unary &&
                     (expression->text == "++" || expression->text == "--" ||
                      expression->text == "post++" || expression->text == "post--"));
                const Expr* destination = expression->left.get();
                while (write && destination && destination->kind == Expr::Kind::Parenthesized)
                    destination = destination->left.get();
                if (write && destination && destination->kind == Expr::Kind::Name) {
                    std::optional<bool> read_only;
                    const auto key = name_key(*destination);
                    for (auto scope = scopes.rbegin(); scope != scopes.rend(); ++scope) {
                        const auto found = scope->find(key);
                        if (found != scope->end()) { read_only = found->second; break; }
                    }
                    if (!read_only) {
                        if (const auto* object = resolve_object(program, function, *destination))
                            read_only = object->type->is_const;
                    }
                    if (read_only.value_or(false))
                        diagnostics.error(expression->location, "cannot write a const cell");
                }

                for (auto entry = expression->initializer_entries.rbegin();
                     entry != expression->initializer_entries.rend(); ++entry) {
                    expressions.push_back({entry->value.get(), false});
                    for (auto designator = entry->designators.rbegin();
                         designator != entry->designators.rend(); ++designator)
                        { expressions.push_back({designator->last_index.get(), false}); expressions.push_back({designator->index.get(), false}); }
                }
                for (auto argument = expression->arguments.rbegin();
                     argument != expression->arguments.rend(); ++argument)
                    expressions.push_back({argument->get(), false});
                expressions.push_back({expression->third.get(), false});
                expressions.push_back({expression->right.get(), false});
                expressions.push_back({expression->left.get(), expression->kind == Expr::Kind::Call ||
                    (direct_callee && expression->kind == Expr::Kind::Parenthesized)});
            }
        };
        enum class Visit { Enter, Expressions, Exit };
        struct StatementFrame { const Statement* statement; Visit visit; };
        std::vector<StatementFrame> pending{{function->body.get(), Visit::Enter}};
        while (!pending.empty()) {
            const auto [node, visit] = pending.back();
            pending.pop_back();
            const auto& statement = *node;
            if (visit == Visit::Exit) { scopes.pop_back(); continue; }
            if (visit == Visit::Expressions) {
                check_expression(statement.expression.get());
                check_expression(statement.condition.get());
                for (const auto& increment : statement.increments) check_expression(increment.get());
                continue;
            }
            const bool scoped = statement.kind == Statement::Kind::Compound ||
                statement.kind == Statement::Kind::For;
            if (scoped) {
                scopes.emplace_back();
                pending.push_back({node, Visit::Exit});
            }
            if (statement.declaration) {
                if (contains_meta_type(statement.declaration->type) &&
                    (!evaluation_only(*function) || !is_meta_type(statement.declaration->type))) {
                    diagnostics.error(statement.declaration->location,
                        "meta values cannot have runtime local storage");
                }
                const auto& declaration = *statement.declaration;
                if (is_meta_type(declaration.type) &&
                    (declaration.type->is_volatile || declaration.type->is_atomic ||
                     declaration.storage_static || declaration.storage_register || declaration.storage_stack ||
                     declaration.location_name || std::any_of(declaration.attributes.begin(), declaration.attributes.end(),
                         [](const Attribute& attribute) { return attribute.name != "maybe_unused"; })))
                    diagnostics.error(declaration.location,
                        "meta cells require automatic translation-only storage without runtime qualifiers");
                scopes.back()[name_key(*statement.declaration)] = statement.declaration->type->is_const;
                check_expression(statement.declaration->initializer.get());
                check_expression(statement.declaration->dynamic_array_bound.get());
            }

            if (statement.second) pending.push_back({statement.second.get(), Visit::Enter});
            for (auto child = statement.statements.rbegin(); child != statement.statements.rend(); ++child)
                pending.push_back({child->get(), Visit::Enter});
            pending.push_back({node, Visit::Expressions});
            if (statement.first) pending.push_back({statement.first.get(), Visit::Enter});
        }
        const auto errors_before_validation = diagnostics.errors();
        Evaluator source_validator(program, diagnostics, function, function->source_namespace);
        if (!(co_await source_validator.validate_source_body_async(*function))) source_validator.diagnose(function->location);
        if (diagnostics.errors() != body_errors) note_instance(diagnostics, *function);
        if (stopped()) co_return false;
        if (diagnostics.errors() == errors_before_validation &&
            (typed_warnings || no_caller(program, *function) || (diagnostics.enabled(Warning::InvalidNoreturn) &&
                                function_entity_attribute(program, *function, "noreturn")))) {
            co_await TypedWarnings(program, diagnostics, *function, checkers).run_async();
            if (stopped()) co_return false;
        }
    }
    if (diagnostics.errors() != 0) co_return false;
    if (TypedWarnings::cast_warnings(diagnostics)) {
        for (const auto& enumeration : program.enumerations) {
            const auto& identity = enumeration.nominal_identity;
            if (identity && identity->generic_owner) continue;
            const auto* owner = identity ? lexical_function(program, identity->function_scope) : nullptr;
            FunctionDecl context;
            context.source_namespace = namespace_prefix(enumeration.name);
            if (enumeration.location.file)
                context.source_unit = enumeration.location.file->source_unit_at(enumeration.location.line);
            GenericExpansionState scope;
            if (owner) collect_function_types(*owner, scope);
            for (const auto& enumerator : enumeration.enumerators)
                if (enumerator.initializer && enumerator.value) {
                    co_await TypedWarnings(program, diagnostics, owner ? *owner : context, checkers)
                        .root_casts_async(*enumerator.initializer, true, scope.local_types);
                    if (stopped()) co_return false;
                }
        }
        for (const auto& item : program.eval_items) {
            FunctionDecl context;
            context.source_namespace = item.source_namespace;
            if (item.location.file)
                context.source_unit = item.location.file->source_unit_at(item.location.line);
            co_await TypedWarnings(program, diagnostics, context, checkers).root_casts_async(*item.expression, false);
            if (stopped()) co_return false;
        }
    }
    if (diagnostics.errors() != 0) co_return false;
    for (const auto& function : program.functions) {
        if (contains_meta_type(function->return_type) &&
            !is_meta_type(function->return_type))
            diagnostics.error(function->location, "meta types cannot be nested in runtime function types");
        for (const auto& parameter : function->parameters) {
            if (contains_meta_type(parameter.type) &&
                !is_meta_type(parameter.type))
                diagnostics.error(parameter.location, "meta types cannot be nested in runtime function types");
        }
        if (!evaluation_only(*function)) continue;
        if (function->has_meta_signature()) {
            if (function->linkage != Linkage::Static)
                diagnostics.error(function->location,
                    "function with a meta type in its signature must be static");
        }
        if (!function->body && !(function->has_meta_signature() &&
            std::ranges::any_of(program.functions_named(function->name), [&](const auto* candidate) {
                return candidate->body && same_function_entity(*function, *candidate);
            }))) {
            diagnostics.error(
                function->location,
                "eval_only requires a visible function definition");
        }
        if (function->linkage == Linkage::Global) {
            diagnostics.error(
                function->location,
                "eval_only function cannot have global linkage");
        }
        if (function->return_type &&
            function->return_type->kind == Type::Kind::Pointer) {
            diagnostics.error(function->location,
                              "eval_only function cannot return a pointer");
        }
        for (const auto& parameter : function->parameters) {
            if (parameter.mode != ParameterMode::In) {
                diagnostics.error(parameter.location,
                                  "eval_only parameters must use 'in'");
            }
        }
    }
    for (std::size_t index = 0; index < program.functions.size(); ++index) {
        auto* function = program.functions[index].get();
        if (evaluation_only(*function)) continue;
        if (function->body) {
            co_await rewrite_eval_statement_async(*function->body, function, program,
                                   diagnostics, opportunistic);
            if (stopped()) co_return false;
        }
    }
    for (std::size_t index = 0; index < program.objects.size(); ++index) {
        if (stopped()) co_return false;
        auto* object = program.objects[index].get();
        if (contains_meta_type(object->type)) {
            diagnostics.error(object->location,
                "meta values cannot have runtime object storage");
            continue;
        }
        if (object->initializer) {
            if (const auto unbraced = unbrace_initializer(*object->initializer, object->type);
                unbraced.value != object->initializer.get()) {
                if (!unbraced.value) {
                    if (unbraced.error) diagnostics.error(unbraced.error_location, unbraced.error);
                    continue;
                }
                auto value = std::move(object->initializer->initializer_entries.front().value);
                object->initializer = std::move(value);
            }
            if (const auto* builtin = uncalled_builtin(*object->initializer)) {
                diagnostics.error(builtin->location, builtin_value_error(builtin->text));
                continue;
            }
            auto* owner = object_lexical_function(program, *object);
            const auto source_namespace = owner ? owner->source_namespace : namespace_prefix(object->name);
            const bool byte_array = object->type &&
                object->type->kind == Type::Kind::Array && object->type->element &&
                object->type->element->kind == Type::Kind::Builtin &&
                object->type->element->builtin == BuiltinType::U8;
            if (byte_array && object->initializer->kind != Expr::Kind::String &&
                object->initializer->kind != Expr::Kind::AggregateInitializer) {
                Evaluator evaluator(program, diagnostics, owner, source_namespace);
                GenericExpansionState query_scope;
                if (owner) collect_function_types(*owner, query_scope);
                auto bytes = co_await evaluator.required_bytes_async(*object->initializer, query_scope.local_types);
                if (!bytes) evaluator.diagnose(object->initializer->location);
                else if (bytes->empty() ||
                         bytes->size() > std::numeric_limits<std::uint32_t>::max() ||
                         !fits_unsigned(UInt128{bytes->size()}, program.address_bits)) {
                    diagnostics.error(object->initializer->location,
                        "materialized byte array has an invalid target-sized bound");
                } else if (object->type->lanes != 0 &&
                           object->type->lanes != bytes->size()) {
                    diagnostics.error(object->initializer->location,
                        "explicit byte-array bound must equal the embedded byte count");
                } else {
                    if (object->type->lanes == 0) {
                        object->type->lanes = static_cast<std::uint32_t>(bytes->size());
                        program.completed_arrays.push_back(object);
                    }
                    auto replacement = std::make_unique<Expr>();
                    replacement->kind = Expr::Kind::ByteSequence;
                    replacement->location = object->initializer->location;
                    replacement->rare.edit().string_value = std::move(*bytes);
                    object->initializer = std::move(replacement);
                }
                continue;
            }
            {
                Evaluator evaluator(program, diagnostics, owner, source_namespace);
                GenericExpansionState query_scope;
                if (owner) collect_function_types(*owner, query_scope);
                if (!(co_await evaluator.static_initializer_conversions_async(*object->initializer, object->type,
                        query_scope.local_types))) {
                    evaluator.diagnose(object->initializer->location);
                    continue;
                }
            }
            bool folded_pointer{};
            if (is_integer(object->type))
                bind_label_conversions(object->initializer, owner, program);
            if (object->type && object->type->kind == Type::Kind::Pointer)
                folded_pointer = co_await fold_pointer_integer_initializer_async(object->initializer,
                    program, diagnostics, owner, source_namespace);
            if (stopped()) co_return false;
            if (folded_pointer) {
                // The destination conversion is target-owned, not an optional fold.
            } else if (is_label_type(object->type)) {
                Evaluator evaluator(program, diagnostics, owner, source_namespace);
                auto label = co_await evaluator.required_label_async(*object->initializer);
                if (label) object->initializer = std::move(label);
                else evaluator.diagnose(object->initializer->location);
            } else if ((is_integer(object->type) || is_floating(object->type)) &&
                object->initializer->kind !=
                    Expr::Kind::AggregateInitializer &&
                (object->type->builtin == BuiltinType::Bool || !contains_relocation_candidate(
                    *object->initializer, program, source_namespace))) {
                // Required initializers own the complete expression. Visiting
                // child calls first would evaluate untaken logical/conditional
                // arms and lose their short-circuit semantics.
                if (!contains_layout_query(*object->initializer) ||
                    (program.evaluation_size_of && program.evaluation_align_of)) {
                    if (is_floating(object->type) || object->type->builtin == BuiltinType::Bool) {
                        (void)(co_await rewrite_required_scalar_initializer_async(object->initializer, owner,
                                                  program, diagnostics,
                                                  object->type));
                    } else {
                        (void)(co_await rewrite_required_integer_async(object->initializer, owner,
                                                 program, diagnostics));
                    }
                }
            } else {
                co_await rewrite_eval_expr_async(object->initializer, owner, program,
                                  diagnostics, opportunistic, true);
            }
            if (stopped()) co_return false;
            if (object->type && (object->type->kind == Type::Kind::Record ||
                                 object->type->kind == Type::Kind::Vector) &&
                object->initializer->kind != Expr::Kind::AggregateInitializer &&
                object->initializer->kind != Expr::Kind::ByteSequence) {
                // An aggregate value is the image of a translation-time value.
                Evaluator evaluator(program, diagnostics, owner, source_namespace);
                const auto value = co_await evaluator.required_object_async(*object->initializer, object->type);
                if (!value) evaluator.diagnose(object->initializer->location);
                else materialize_eval_value(object->initializer, *value, diagnostics, true, &program);
                if (stopped()) co_return false;
            }
            if (object->type && object->type->kind == Type::Kind::Array && !object->type->lanes) {
                Evaluator evaluator(program, diagnostics, owner, source_namespace);
                co_await evaluator.complete_initializer_extent_async(object->type);
            }
            const auto previous_lanes = object->type ? object->type->lanes : 0;
            infer_initializer_array_bound(object->type,
                                          object->initializer.get(),
                                          diagnostics);
            if (object->type && object->type->lanes != previous_lanes)
                program.completed_arrays.push_back(object);
            if (object->type && object->type->kind == Type::Kind::Array &&
                object->type->lanes == 0)
                diagnostics.error(object->initializer->location,
                    "an omitted array bound requires a string, brace, or meta-byte initializer");
            co_await fold_static_initializer_async(*object->initializer, object->type,
                                    program, diagnostics, nullptr, nullptr, source_namespace, owner);
            if (stopped()) co_return false;
        }
    }
    if (stopped()) co_return false;
    // Required assertions must retain access to translation-only helpers.
    // Fold their scalar value before removing those helpers; the target
    // finalization stage still owns assertion success/failure diagnostics.
    for (std::size_t index = 0; index < program.static_assertions.size(); ++index) {
        auto assertion = std::move(program.static_assertions[index]);
        struct RestoreAssertion {
            Program& program;
            std::size_t index;
            StaticAssertDecl& assertion;
            ~RestoreAssertion() { program.static_assertions[index] = std::move(assertion); }
        } restore{program, index, assertion};
        if (contains_layout_query(*assertion.condition) && !program.evaluation_size_of)
            continue;
        Evaluator evaluator(program, diagnostics, assertion_lexical_function(program, assertion),
                            assertion.source_namespace);
        const auto value = co_await evaluator.required_scalar_with_types_async(*assertion.condition,
                            assertion.local_types);
        const auto truth = value ? evaluator.required_truth(*value, assertion.location) : std::nullopt;
        if (truth) replace_eval_value(assertion.condition, EvalValue{UInt128{*truth}, builtin_type(BuiltinType::Bool)});
        else evaluator.diagnose(assertion.location);
        if (stopped()) co_return false;
    }
    program.functions.erase(
        std::remove_if(program.functions.begin(), program.functions.end(),
                       [&](auto& function) {
                           if (!evaluation_only(*function)) return false;
                           // Later target layout and patch/value proofs can
                           // still call these source helpers. Retain ownership,
                           // not a runtime declaration or a dangling name entry.
                           program.evaluation_definitions.push_back(std::move(function));
                           return true;
                       }),
        program.functions.end());
    program.function_index = {};
    for (auto& function : program.functions) {
        std::erase_if(function->attributes, [](const Attribute& attribute) {
            return attribute.name == "runtime_only";
        });
    }
    co_return diagnostics.errors() == 0;
}

} // namespace

bool expand_evaluation(Program& program, Diagnostics& diagnostics, bool opportunistic) {
    return expand_evaluation_impl_async(program, diagnostics, opportunistic).run();
}

ContinuationTask<bool> expand_evaluation_async(Program& program,
    Diagnostics& diagnostics, bool opportunistic) {
    co_return co_await expand_evaluation_impl_async(program, diagnostics, opportunistic);
}

EvaluationTask<void> validate_static_assertion_async(Program& program, Diagnostics& diagnostics,
    const StaticAssertDecl& assertion, const FunctionDecl* caller,
    const LayoutQuery* size_of, const LayoutQuery* align_of) {
    if (const auto* owner = assertion_lexical_function(program, assertion)) caller = owner;
    const auto errors = diagnostics.errors();
    Evaluator evaluator(program, diagnostics, caller, assertion.source_namespace, size_of, align_of);
    const auto value = co_await evaluator.required_scalar_with_types_async(*assertion.condition, assertion.local_types);
    if (!value) {
        if (!evaluator.resource_exhausted())
            diagnostics.error(assertion.location,
                "$::static_assert condition is not a scalar constant expression");
        evaluator.diagnose(assertion.location);
    } else if (const auto truth = evaluator.required_truth(*value, assertion.location); !truth) {
        evaluator.diagnose(assertion.location);
    } else if (!*truth) {
        diagnostics.error(assertion.location, "$::static_assert failed: " + assertion.message);
    }
    if (caller && diagnostics.errors() != errors) note_instance(diagnostics, *caller);
}

ContinuationTask<bool> finalize_target_constants_async(Program& program, Diagnostics& diagnostics,
                               LayoutQuery size_of, LayoutQuery align_of) {
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    // Required preparation may publish declarations. Retain allocated owners,
    // not references/iterators into their growable unique_ptr vectors.
    for (std::size_t index = 0; index < program.objects.size(); ++index) {
        if (stopped()) co_return false;
        auto* object = program.objects[index].get();
        if (!object->initializer) continue;
        auto* owner = object_lexical_function(program, *object);
        const auto source_namespace = owner ? owner->source_namespace : namespace_prefix(object->name);
        const bool relocation = contains_relocation_candidate(*object->initializer, program, source_namespace);
        if (relocation) {
            co_await fold_relocation_offsets_async(object->initializer, program, diagnostics,
                size_of, align_of, source_namespace, owner);
            if (stopped()) co_return false;
        }
        if (!contains_layout_query(*object->initializer)) continue;
        if (object->initializer->kind == Expr::Kind::AggregateInitializer) {
            co_await fold_static_initializer_async(*object->initializer, object->type, program,
                diagnostics, &size_of, &align_of, source_namespace, owner);
            continue;
        }
        if (object->type && object->type->kind == Type::Kind::Pointer) {
            if (co_await fold_pointer_integer_initializer_async(object->initializer, program, diagnostics,
                    owner, source_namespace, &size_of, &align_of)) continue;
        }
        if ((is_integer(object->type) && object->type->builtin == BuiltinType::Bool) ||
            (is_floating(object->type) && !relocation)) {
            (void)(co_await rewrite_required_scalar_initializer_async(object->initializer, owner, program,
                diagnostics, object->type, &size_of, &align_of, source_namespace));
            continue;
        }
        if (!is_integer(object->type) || relocation) continue;
        Evaluator evaluator(program, diagnostics, owner, source_namespace, &size_of, &align_of);
        const auto value = co_await evaluator.required_integer_async(*object->initializer);
        if (!value) evaluator.diagnose(object->initializer->location);
        else replace_eval_value(object->initializer, *value);
    }
    if (stopped()) co_return false;
    for (std::size_t index = 0; index < program.static_assertions.size(); ++index) {
        auto assertion = std::move(program.static_assertions[index]);
        struct RestoreAssertion {
            Program& program;
            std::size_t index;
            StaticAssertDecl& assertion;
            ~RestoreAssertion() { program.static_assertions[index] = std::move(assertion); }
        } restore{program, index, assertion};
        co_await validate_static_assertion_async(program, diagnostics, assertion, nullptr, &size_of, &align_of);
        if (stopped()) co_return false;
    }
    for (std::size_t index = 0; index < program.functions.size(); ++index) {
        auto* function = program.functions[index].get();
        if (function->body)
            co_await fold_patch_initial_offsets_async(*function->body, program, diagnostics,
                size_of, align_of, function->source_namespace, function);
        if (stopped()) co_return false;
    }
    co_return diagnostics.errors() == 0;
}

bool finalize_target_constants(Program& program, Diagnostics& diagnostics,
                               const LayoutQuery& size_of, const LayoutQuery& align_of) {
    return finalize_target_constants_async(program, diagnostics, size_of, align_of).run();
}

} // namespace cross
