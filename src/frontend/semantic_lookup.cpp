// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

std::string namespace_prefix(std::string_view name) {
    const auto separator = name.rfind("::");
    return separator == std::string_view::npos
               ? std::string{}
               : std::string(name.substr(0, separator));
}

FunctionDecl* lexical_function(Program& program, const std::shared_ptr<const FunctionScopeIdentity>& scope) {
    if (!scope) return nullptr;
    for (const auto& function : program.functions)
        if (function->function_scope == scope) return function.get();
    for (const auto& function : program.evaluation_definitions)
        if (function->function_scope == scope) return function.get();
    for (const auto& function : program.expansion_definitions)
        if (function->function_scope == scope) return function.get();
    return nullptr;
}

FunctionDecl* object_lexical_function(Program& program, const ObjectDecl& object) {
    return lexical_function(program, object.lexical_function);
}

FunctionDecl* assertion_lexical_function(Program& program, const StaticAssertDecl& assertion) {
    return lexical_function(program, assertion.lexical_function);
}

// Why translation-time evaluation cannot read a static-duration object, or
// null for a constant object: one defined in the compilation group with an
// initializer, of a type const at every array level and neither volatile nor
// atomic, that no declaration makes weak, an alias, located, or noinit.
const char* constant_object_error(const Program& program, const ObjectDecl& object) {
    bool constant{};
    for (auto type = object.type; type; type = type->kind == Type::Kind::Array ? type->element : nullptr) {
        if (type->is_volatile || type->is_atomic) return "has a volatile or atomic type";
        constant = constant || type->is_const;
    }
    if (!constant) return "is not const";
    for (const auto* declaration : program.objects_named(object.name)) {
        if (!same_object_entity(*declaration, object)) continue;
        for (const auto& attribute : declaration->attributes) {
            if (attribute.name == "weak" || attribute.name == "weakref") return "is weak";
            if (attribute.name == "alias") return "is an alias";
            if (attribute.name == "address") return "has a fixed address";
            if (attribute.name == "noinit") return "is noinit";
        }
    }
    if (!object.initializer) return "has no initializer in the compilation group";
    return nullptr;
}

std::string lookup_source_unit(NameUse name, const FunctionDecl* caller) {
    if (name.location.file) return name.location.file->source_unit_at(name.location.line);
    return caller ? caller->source_unit : std::string{};
}

std::optional<std::string> value_namespace(
    const Program& program, const FunctionDecl* caller, NameUse name,
    std::string_view fallback_namespace) {
    const auto unit = lookup_source_unit(name, caller);
    const auto visible = [&](const auto& declaration) {
        return declaration.linkage != Linkage::Static || unit.empty() ||
               declaration.source_unit == unit;
    };
    const auto candidates = namespace_candidates(
        name, fallback_namespace.empty() && caller ? caller->source_namespace : fallback_namespace,
        caller ? caller->imports : std::vector<std::string>{});
    for (const auto& candidate : candidates) {
        for (const auto* object : program.objects_named(candidate))
            if (visible(*object)) return candidate;
        for (const auto declarations : {program.functions_named(candidate),
                                         program.evaluation_definitions_named(candidate)})
            for (const auto* function : declarations)
                if (visible(*function)) return candidate;
        if (!program.enumerator_index.named(program, candidate).empty()) return candidate;
    }
    return std::nullopt;
}

// The position among the members an initializer fills by position of the
// member a designator names, or of the embedded member it is promoted from.
std::optional<std::size_t> designated_position(const Program& program, const RecordDecl& record,
                                               const MemberName& name) {
    const auto lookup = find_record_member(program, record, name);
    if (!lookup.member()) return {};
    return static_cast<std::size_t>(std::count_if(record.members.data(), lookup.members.front(),
        [](const RecordMemberDecl& candidate) { return candidate.initialized(); }));
}

std::optional<unsigned> operator_arity(std::string_view token,
                                      unsigned parameter_count) {
    static constexpr std::string_view unary[] = {
        "+", "-", "~", "!",
    };
    static constexpr std::string_view binary[] = {
        "+", "-", "*", "/", "%", "<<", ">>", "&", "^", "|",
        "==", "!=", "<", "<=", ">", ">=",
    };
    if (parameter_count == 1 &&
        std::find(std::begin(unary), std::end(unary), token) !=
            std::end(unary)) {
        return 1;
    }
    if (parameter_count == 2 &&
        std::find(std::begin(binary), std::end(binary), token) !=
            std::end(binary)) {
        return 2;
    }
    return std::nullopt;
}

const ObjectDecl* resolve_object(const Program& program,
                                 const FunctionDecl* caller,
                                 NameUse name) {
    const auto selected = value_namespace(program, caller, name);
    if (!selected) return nullptr;
    const auto unit = lookup_source_unit(name, caller);
    // A definition in the group, which completes an incomplete array
    // declaration, takes precedence over forward declarations.
    const auto definition = [](const ObjectDecl& object) {
        return object.initializer || object.linkage != Linkage::Group;
    };
    const ObjectDecl* shared{};
    for (const auto* candidate : program.objects_named(*selected)) {
        if (candidate->linkage == Linkage::Static) {
            if (unit.empty() || candidate->source_unit == unit) return candidate;
        } else if (!shared || (!definition(*shared) && definition(*candidate))) shared = candidate;
    }
    return shared;
}

namespace {

std::optional<ResolvedEnumerator> exact_enumerator(
    const Program& program, std::string_view name) {
    std::optional<ResolvedEnumerator> result;
    for (const auto position : program.enumerator_index.named(program, name)) {
        const auto& enumeration = program.enumerations[position.declaration];
        if (enumeration.repeated) continue;
        if (result) return std::nullopt;
        result = ResolvedEnumerator{&enumeration, &enumeration.enumerators[position.enumerator]};
    }
    return result;
}

} // namespace

std::optional<ResolvedEnumerator> resolve_enumerator(
    const Program& program, const FunctionDecl* caller,
    std::string_view current_namespace, NameUse name) {
    if (name.context && name.context->value_binding.kind == ValueBinding::Kind::Enumerator) {
        if (const auto position = program.enumerator_index.bound(program, name.context->value_binding)) {
            const auto& enumeration = program.enumerations[position->declaration];
            program.observe_constant_name(enumeration.name);
            return ResolvedEnumerator{&enumeration, &enumeration.enumerators[position->enumerator]};
        }
        return {};
    }
    const auto selected = value_namespace(program, caller, name, current_namespace);
    return selected ? exact_enumerator(program, *selected) : std::nullopt;
}

std::optional<bool> predeclared_constant(Program& program, const FunctionDecl* caller,
                                         std::string_view current_namespace, NameUse name) {
    if (name.spelling != "true" && name.spelling != "false") return std::nullopt;
    if (resolve_object(program, caller, name) ||
        resolve_function(program, caller, name, [](const FunctionDecl&) { return true; }) ||
        resolve_enumerator(program, caller, current_namespace, name)) return std::nullopt;
    return name.spelling == "true";
}

bool OperatorBinder::refresh(const GenericExpansionState& state) {
    const auto errors = diagnostics_.errors();
    for (; next_function_ < program_.functions.size(); ++next_function_) {
        const auto& function = program_.functions[next_function_];
        std::vector<const Attribute*> declarations;
        for (const auto& attribute : function->attributes) {
            if (attribute.name == "operator") {
                declarations.push_back(&attribute);
            }
        }
        if (declarations.empty()) continue;
        if (declarations.size() != 1) {
            diagnostics_.error(
                declarations[1]->location,
                "a declaration has at most one 'operator' attribute");
            continue;
        }
        const auto* attribute = declarations.front();
        if (attribute->arguments.size() != 1) {
            diagnostics_.error(
                attribute->location,
                "'operator' requires exactly one quoted operator token");
            continue;
        }
        const auto token =
            decode_string_literal(attribute->arguments.front());
        if (!token) {
            diagnostics_.error(
                attribute->location,
                "'operator' argument must be a string literal");
            continue;
        }
        if (!operator_arity(*token,
                            static_cast<unsigned>(
                                function->parameters.size()))) {
            diagnostics_.error(
                attribute->location,
                "operator '" + *token + "' is not overloadable with " +
                    std::to_string(function->parameters.size()) +
                    " operand(s)");
            continue;
        }
        if (function->variadic ||
            !function->generic_parameters.empty()) {
            diagnostics_.error(
                attribute->location,
                "operator bindings cannot be variadic or generic");
            continue;
        }
        bool nominal = false;
        bool valid_modes = true;
        std::vector<TypePtr> parameters;
        for (const auto& parameter : function->parameters) {
            auto type = clone_type(callable_parameter_type(parameter.type, ParameterMode::In));
            if (!normalize_generic_callable_abis(type, state, diagnostics_, parameter.location))
                return false;
            parameters.push_back(std::move(type));
            nominal = nominal || is_nominal(parameter.type);
            valid_modes =
                valid_modes && parameter.mode == ParameterMode::In &&
                !parameter.location_name;
        }
        if (!nominal) {
            diagnostics_.error(
                attribute->location,
                "an operator binding requires at least one nominal "
                "user-defined operand type");
            continue;
        }
        if (!valid_modes || function->result_location) {
            diagnostics_.error(
                attribute->location,
                "operator operands and result use ordinary automatic "
                "'in' locations");
            continue;
        }
        const auto previous = std::find_if(bindings_.begin(), bindings_.end(),
            [&](const OperatorBinding& binding) { return binding.same_function(*function); });
        if (previous != bindings_.end() && !previous->matches(*token, parameters)) {
            diagnostics_.error(
                attribute->location,
                "operator binding redeclarations of '" +
                    function->name + "' disagree");
            continue;
        }
        const auto duplicate = std::find_if(bindings_.begin(), bindings_.end(),
            [&](const OperatorBinding& binding) { return binding.matches(*token, parameters); });
        if (duplicate != bindings_.end() && !duplicate->same_function(*function)) {
            diagnostics_.error(
                attribute->location,
                "duplicate exact operator binding for '" + *token + "'");
        } else if (duplicate == bindings_.end()) {
            bindings_.push_back({*token, std::move(parameters), function.get()});
        }
    }
    return diagnostics_.errors() == errors;
}

void OperatorBinder::rewrite(std::unique_ptr<Expr>& expression, const FunctionDecl* caller,
             const GenericExpansionState& state) {
    if (program_.expansion_constant_reads && expression &&
        (expression->kind == Expr::Kind::Unary || expression->kind == Expr::Kind::Binary))
        program_.observe_constant_name("operator");
    if (!expression || bindings_.empty()) return;
    const auto infer = [&](const Expr& operand) {
        return infer_generic_actual(operand, caller, program_, state);
    };
    const unsigned arity = expression->kind == Expr::Kind::Unary ? 1
        : expression->kind == Expr::Kind::Binary ? 2 : 0;
    if (!operator_arity(expression->text, arity)) return;
    std::vector<TypePtr> parameters;
    if (expression->kind == Expr::Kind::Unary && expression->left) {
        parameters.push_back(infer(*expression->left));
    } else if (expression->kind == Expr::Kind::Binary &&
               expression->left && expression->right) {
        parameters.push_back(infer(*expression->left));
        parameters.push_back(infer(*expression->right));
    } else {
        return;
    }
    if (std::any_of(parameters.begin(), parameters.end(),
                    [](const TypePtr& type) { return !type; })) {
        return;
    }
    if (std::none_of(parameters.begin(), parameters.end(), is_nominal)) return;
    for (auto& parameter : parameters) {
        parameter = clone_type(callable_parameter_type(parameter, ParameterMode::In));
        if (!normalize_generic_callable_abis(parameter, state, diagnostics_, expression->location)) return;
    }
    const auto found = std::find_if(bindings_.begin(), bindings_.end(),
        [&](const OperatorBinding& binding) { return binding.matches(expression->text, parameters); });
    if (found == bindings_.end()) return;

    auto call = std::make_unique<Expr>();
    call->kind = Expr::Kind::Call;
    call->location = expression->location;
    call->left = std::make_unique<Expr>();
    call->left->kind = Expr::Kind::Name;
    // The operation keeps its use-site diagnostic location; the selected
    // name keeps the declaration's unit, including a private binding in a
    // different compilation-group input. Do not redo namespace lookup.
    call->left->location = found->function->location;
    bind_exact_name(*call->left, found->function->name);
    call->arguments.push_back(std::move(expression->left));
    if (arity == 2) {
        call->arguments.push_back(std::move(expression->right));
    }
    expression = std::move(call);
}

bool install_operator_bindings(Program& program, Diagnostics& diagnostics,
                               GenericExpansionState& state) {
    auto bindings = std::make_shared<OperatorBinder>(program, diagnostics);
    if (!bindings->refresh(state)) return false;
    state.rewrite_operator = [bindings = std::move(bindings), &state](
        std::unique_ptr<Expr>& expression, const FunctionDecl* caller) {
        bindings->rewrite(expression, caller, state);
    };
    return true;
}

} // namespace cross
