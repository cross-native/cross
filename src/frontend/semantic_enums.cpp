// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_enums.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross {

namespace {

bool signed_builtin(BuiltinType type) {
    return type == BuiltinType::I8 || type == BuiltinType::I16 ||
           type == BuiltinType::I32 || type == BuiltinType::I64 ||
           type == BuiltinType::I128 || type == BuiltinType::Iptr;
}

} // namespace

bool evaluate_enumerations(Program& program, Diagnostics& diagnostics, std::size_t first,
                           const EnumInitializerPreparation& prepare,
                           std::optional<Program::EnumerationPosition> through) {
    return evaluate_enumerations_async(program, diagnostics, first, prepare, through).run();
}

EvaluationTask<bool> evaluate_enumerations_async(Program& program, Diagnostics& diagnostics,
    std::size_t first, const EnumInitializerPreparation& prepare,
    std::optional<Program::EnumerationPosition> through) {
    struct InitializerOwner {
        Program& program;
        Program::EnumerationPosition position;
        std::unique_ptr<Expr> expression;
        ~InitializerOwner() {
            program.enumerations[position.declaration].enumerators[position.enumerator].initializer =
                std::move(expression);
        }
    };
    const auto errors = diagnostics.errors();
    const auto resources = program.evaluation_resource_errors;
    std::unordered_map<std::string, SourceLocation> names;
    // Nested instantiation prepares its own enums. Visit only this publication
    // batch, in declaration order, so a later generic actual may use an earlier
    // enumerator. Neither preparation nor evaluation may retain vector-element
    // references: a layout query can instantiate further records and enums.
    const auto last = through ? std::min(program.enumerations.size(), through->declaration + 1)
                              : program.enumerations.size();
    // A name declared twice names no enumerator, so an initializer that uses
    // it would only report an unresolved name.
    for (auto index = first; index < last; ++index) {
        const auto& enumeration = program.enumerations[index];
        const auto owner = enumeration.nominal_identity;
        if (enumeration.local || enumeration.repeated || (owner && owner->generic_owner)) continue;
        for (const auto& enumerator : enumeration.enumerators) {
            const auto [declared, inserted] = names.try_emplace(enumerator.name, enumerator.location);
            if (inserted) continue;
            diagnostics.error(enumerator.location, "enumerator '" + enumerator.name + "' is declared more than once");
            diagnostics.note(declared->second, "the other declaration is here");
        }
    }
    if (diagnostics.errors() != errors) co_return false;
    for (auto index = first; index < last; ++index) {
        const auto owner = program.enumerations[index].nominal_identity;
        if (owner && owner->generic_owner) continue;
        const auto type = enum_type(program.enumerations[index]);
        std::optional<EvalValue> previous;
        for (std::size_t item = 0; item < program.enumerations[index].enumerators.size(); ++item) {
            if (through && index == through->declaration && item > through->enumerator) break;
            struct RestorePosition {
                Program& program;
                std::optional<Program::EnumerationPosition> previous;
                ~RestorePosition() { program.evaluation_enumerator_position = previous; }
            } restore_position{program, program.evaluation_enumerator_position};
            program.evaluation_enumerator_position = Program::EnumerationPosition{index, item};
            if (prepare && !program.enumerations[index].enumerators[item].value) {
                InitializerOwner initializer{program, {index, item},
                    std::move(program.enumerations[index].enumerators[item].initializer)};
                co_await prepare.async(initializer.expression);
                if (diagnostics.errors() != errors || program.evaluation_resource_errors != resources) co_return false;
            }
            const auto location = program.enumerations[index].enumerators[item].location;
            const auto underlying = program.enumerations[index].underlying;
            std::optional<EvalValue> value;
            if (const auto known = program.enumerations[index].enumerators[item].value) {
                value = EvalValue{known->value, clone_type(type)};
            } else if (program.enumerations[index].enumerators[item].initializer) {
                // Own the consumer outside the growable declaration vector.
                // An active required-value service carries its logical work,
                // call ancestry and capabilities, never caller value cells.
                FunctionDecl context;
                context.source_namespace = namespace_prefix(program.enumerations[index].name);
                if (location.file) context.source_unit = location.file->source_unit_at(location.line);
                InitializerOwner initializer{program, {index, item},
                    std::move(program.enumerations[index].enumerators[item].initializer)};
                if (program.evaluation_generic_value) {
                    const auto query = program.evaluation_generic_value;
                    const auto result = co_await query.async(*initializer.expression, type, diagnostics,
                        &context, {}, EvaluationIntegerContext::Definition);
                    if (result.status == EvaluationGenericValueResult::Status::Value &&
                        result.value && result.value->evaluated_integer)
                        value = EvalValue{result.value->evaluated_integer->value, clone_type(type)};
                } else {
                    Evaluator evaluator(program, diagnostics, nullptr, context.source_namespace);
                    value = co_await evaluator.required_integer_async(*initializer.expression, type);
                    if (!value) evaluator.diagnose(location);
                }
                if (program.evaluation_resource_errors != resources) co_return false;
            } else if (!previous) {
                value = EvalValue{UInt128{}, clone_type(type)};
            } else {
                auto bits = type_bits(type);
                if (underlying == BuiltinType::Iptr ||
                    underlying == BuiltinType::Uptr) {
                    bits = program.address_bits;
                }
                const bool is_signed =
                    signed_builtin(underlying);
                const auto limit = is_signed
                                       ? subtract(shift_left(UInt128{1},
                                                             bits - 1),
                                                  UInt128{1})
                                       : mask_to(bit_not(UInt128{}), bits);
                const auto incremented = checked_integer_operation(
                    IntegerOperation::Add, previous->integer, UInt128{1},
                    {bits, is_signed});
                if (previous->integer == limit ||
                    incremented.error != IntegerError::None) {
                    diagnostics.error(
                        location,
                        "implicit enumerator value is not representable in '" +
                            type_name(type) + "'");
                } else {
                    value = EvalValue{incremented.value, clone_type(type)};
                }
            }
            if (!value) continue;
            program.enumerations[index].enumerators[item].value = Expr::IntegerConstant{
                value->integer, underlying};
            previous = *value;
        }
    }
    co_return diagnostics.errors() == errors && program.evaluation_resource_errors == resources;
}

namespace {

class EnumeratorMaterializer {
public:
    EnumeratorMaterializer(Program& program, Diagnostics& diagnostics)
        : program_(program), diagnostics_(diagnostics) {}

    void run() {
        for (auto& record : program_.records) {
            if (record.nominal_identity && record.nominal_identity->generic_owner) continue;
            caller_ = nullptr;
            current_namespace_ = namespace_prefix(record.name);
            scopes_.emplace_back();
            for (const auto& parameter : record.generic_parameters) scopes_.back().insert(name_key(parameter));
            for (auto& member : record.members) {
                rewrite(member.bit_width);
            }
            scopes_.pop_back();
        }
        for (auto& assertion : program_.static_assertions) {
            caller_ = assertion_lexical_function(program_, assertion);
            current_namespace_ = assertion.source_namespace;
            scopes_.emplace_back();
            for (const auto& [name, type] : assertion.local_types) scopes_.back().insert(name);
            rewrite(assertion.condition);
            scopes_.pop_back();
        }
        for (auto& object : program_.objects) {
            caller_ = object_lexical_function(program_, *object);
            current_namespace_ = caller_ ? caller_->source_namespace : namespace_prefix(object->name);
            // Lifted initializers retain their lexical owner's types. Exact
            // binder keys preserve hygiene; later required evaluation still
            // supplies no runtime values for these names.
            GenericExpansionState query_scope;
            if (caller_) collect_function_types(*caller_, query_scope);
            scopes_.emplace_back();
            for (const auto& name : query_scope.locals) scopes_.back().insert(name);
            rewrite(object->initializer);
            scopes_.pop_back();
        }
        for (auto& function : program_.functions) {
            caller_ = function.get();
            current_namespace_ = function->source_namespace;
            scopes_.clear();
            scopes_.emplace_back();
            for (const auto& parameter : function->parameters) {
                scopes_.back().insert(name_key(parameter));
            }
            for (const auto& parameter : function->generic_parameters) {
                scopes_.back().insert(name_key(parameter));
            }
            for (const auto& attribute : function->attributes)
                if (attribute.name == "variadic")
                    for (const auto& name : attribute.variadic_bindings)
                        scopes_.back().insert(name_key(name));
            if (function->body) rewrite(*function->body);
        }
        caller_ = nullptr;
        scopes_.clear();
    }

private:
    bool local(const NameKey& key) const {
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
            if (scope->contains(key)) return true;
        }
        return false;
    }

    void rewrite(std::unique_ptr<Expr>& expression) {
        if (!expression) return;
        bool visible = false;
        if (expression->kind == Expr::Kind::Name) {
            const auto key = name_key(*expression);
            visible = local(key);
            if (key.binding.kind == ValueBinding::Kind::Local && !visible) {
                diagnostics_.error(expression->location,
                    "captured local value '" + expression->text +
                    "' is not visible at its replacement site");
                return;
            }
        }
        if (visible) {
            auto context = expression->name_context
                ? std::make_shared<NameLookupContext>(*expression->name_context)
                : std::make_shared<NameLookupContext>();
            context->kind = NameLookupContext::Kind::Local;
            expression->name_context = std::move(context);
        }
        if (expression->kind == Expr::Kind::Name && !visible &&
            !resolve_object(program_, caller_, *expression) &&
            !resolve_function(program_, caller_, *expression,
                              [](const FunctionDecl&) { return true; })) {
            if (const auto found = resolve_enumerator(
                    program_, caller_, current_namespace_, *expression);
                found && found->enumerator->value) {
                expression->kind = Expr::Kind::Integer;
                expression->evaluated_integer = found->enumerator->value;
                expression->type = enum_type(*found->enumeration);
                expression->text = to_decimal(
                    found->enumerator->value->value);
                return;
            }
            if (const auto known = predeclared_constant(program_, caller_, current_namespace_, *expression)) {
                expression->kind = Expr::Kind::Integer;
                expression->evaluated_integer = Expr::IntegerConstant{UInt128{*known}, BuiltinType::Bool};
                expression->type = builtin_type(BuiltinType::Bool);
                expression->text = *known ? "1" : "0";
                return;
            }
        }
        rewrite(expression->left);
        const bool member = expression->kind == Expr::Kind::Binary &&
            (expression->text == "member" || expression->text == "pointer_member");
        if (!member) rewrite(expression->right);
        rewrite(expression->third);
        for (auto& argument : expression->arguments) rewrite(argument);
        for (auto& argument : generic_arguments(*expression)) {
            rewrite(argument.value);
        }
        visit_initializer_children(
            *expression,
            [&](std::unique_ptr<Expr>& child) { rewrite(child); });
    }

    void rewrite(Statement& statement) {
        const bool scoped = statement.kind == Statement::Kind::Compound ||
                            statement.kind == Statement::Kind::For;
        if (scoped) scopes_.emplace_back();
        if (statement.kind == Statement::Kind::For && statement.first)
            rewrite(*statement.first);
        if (statement.declaration) {
            scopes_.back().insert(name_key(*statement.declaration));
            rewrite(statement.declaration->dynamic_array_bound);
            rewrite(statement.declaration->initializer);
        }
        rewrite(statement.expression);
        rewrite(statement.condition);
        for (auto& increment : statement.increments) rewrite(increment);
        if (statement.first && statement.kind != Statement::Kind::For)
            rewrite(*statement.first);
        for (auto& child : statement.statements) rewrite(*child);
        if (statement.second) rewrite(*statement.second);
        if (scoped) scopes_.pop_back();
    }

    Program& program_;
    Diagnostics& diagnostics_;
    FunctionDecl* caller_{};
    std::string current_namespace_;
    std::vector<NameSet> scopes_;
};

} // namespace

void materialize_enumerators(Program& program, Diagnostics& diagnostics) {
    EnumeratorMaterializer(program, diagnostics).run();
}

} // namespace cross
