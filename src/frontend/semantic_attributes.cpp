// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_attributes.hpp"
#include "common/floating_semantics.hpp"
#include "common/uint128.hpp"
#include "common/workers.hpp"
#include "frontend/effects.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_warnings.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

std::span<const std::string_view> core_attribute_names() {
    static constexpr std::string_view names[] = {
        "abi", "address", "address_space", "alias", "aligned", "always_inline", "byte_order",
        "atomic", "check", "checker", "clobber", "cold", "constructor", "destructor", "effects", "eval_only", "expand",
        "exhaustive", "export", "ext_vector_type", "fallthrough", "fp_exceptions",
        "hot", "interrupt", "likely", "link_name", "macro", "may_alias", "maybe_unused",
        "musttail", "naked", "no_sanitize", "no_stack_protector", "noinit",
        "noinline", "unique_address", "noreturn", "operator", "packed", "raw_inline",
        "retain", "returns_twice", "runtime_only", "scalable_vector",
        "section", "stack_cleanup", "storage", "syntax_expander", "target", "thread_local", "tls_model",
        "underlying", "unlikely", "used", "variadic", "vector_size", "visibility",
        "weak", "weakref",
    };
    return names;
}

std::optional<MemoryEffects> declared_effects(std::span<const std::string> clauses) {
    MemoryEffects effects;
    if (clauses.empty()) return std::nullopt;
    if (clauses.size() == 1 && clauses.front() == "none") return effects;
    const auto locations = [](std::string_view suffix, MemoryLocations& set) {
        if (suffix == "(arguments)") set.arguments = true;
        else if (suffix == "(inaccessible)") set.inaccessible = true;
        else if (suffix == "(arguments,inaccessible)") set = {true, true};
        else return false;
        return true;
    };
    if (clauses.front().starts_with("reads")) {
        const auto suffix = std::string_view(clauses.front()).substr(5);
        if (suffix.empty()) {
            effects.reads_any = true;
            effects.reads = {true, true};
        } else if (!locations(suffix, effects.reads)) {
            return std::nullopt;
        }
        clauses = clauses.subspan(1);
        if (clauses.empty()) return effects;
    }
    if (clauses.size() != 1 || !clauses.front().starts_with("writes") ||
        !locations(std::string_view(clauses.front()).substr(6), effects.writes))
        return std::nullopt;
    return effects;
}

bool is_known_attribute(std::string_view name) {
    const auto names = core_attribute_names();
    return std::find(names.begin(), names.end(), name) != names.end();
}

bool no_caller(const Program& program, const FunctionDecl& function) {
    const auto* abi = function.attribute("abi");
    return abi && abi->arguments.size() == 1 && program.no_caller_abi &&
           program.no_caller_abi(decode_string_literal(abi->arguments.front()).value_or(""));
}

bool same_function_entity(const FunctionDecl& left, const FunctionDecl& right) {
    return left.name == right.name && left.fresh == right.fresh &&
        ((left.linkage != Linkage::Static && right.linkage != Linkage::Static) ||
         left.source_unit == right.source_unit);
}

const Attribute* function_entity_attribute(const Program& program,
    const FunctionDecl& function, std::string_view name) {
    if (const auto* attribute = function.attribute(name)) return attribute;
    for (const auto declarations : {program.functions_named(function.name),
                                     program.evaluation_definitions_named(function.name)})
        for (const auto* declaration : declarations)
            if (same_function_entity(function, *declaration))
                if (const auto* attribute = declaration->attribute(name)) return attribute;
    return nullptr;
}

bool same_object_entity(const ObjectDecl& left, const ObjectDecl& right) {
    const bool left_forward = left.linkage == Linkage::Group && !left.initializer;
    const bool right_forward = right.linkage == Linkage::Group && !right.initializer;
    return left.name == right.name && left.fresh == right.fresh &&
        (left.linkage == right.linkage || left_forward || right_forward) &&
        ((left.linkage != Linkage::Static && right.linkage != Linkage::Static) ||
         left.source_unit == right.source_unit);
}

const Attribute* object_entity_attribute(const Program& program, const ObjectDecl& object,
                                         std::string_view name) {
    const auto own = [&](const ObjectDecl& declaration) -> const Attribute* {
        for (const auto& attribute : declaration.attributes)
            if (attribute.name == name) return &attribute;
        return nullptr;
    };
    if (const auto* attribute = own(object)) return attribute;
    for (const auto* declaration : program.objects_named(object.name))
        if (same_object_entity(object, *declaration))
            if (const auto* attribute = own(*declaration)) return attribute;
    return nullptr;
}

// Resolve attributes before instantiation, evaluation and emission each
// choose a definition (or the last declaration of an import).
void merge_declaration_attributes(Program& program, Diagnostics& diagnostics) {
    const auto merge = [&](const auto& source, auto& target, bool function) {
        for (const auto& attribute : source.attributes) {
            const auto& name = attribute.name;
            const bool unique_string = name == "section" || name == "link_name" ||
                                       (!function && name == "tls_model");
            if (!unique_string && name != "used" && name != "retain" &&
                !(function ? name == "always_inline" || name == "noinline" || name == "unique_address" ||
                             name == "hot" || name == "cold" || name == "no_sanitize" ||
                             name == "no_stack_protector" || name == "runtime_only" ||
                             name == "eval_only"
                           : name == "thread_local" || name == "noinit")) continue;
            const auto value = [](const Attribute& item) {
                return item.arguments.size() == 1
                    ? decode_string_literal(item.arguments.front()) : std::nullopt;
            };
            if (unique_string) {
                const auto text = value(attribute);
                if (!text || text->empty() || text->find('\0') != std::string::npos) {
                    diagnostics.error(attribute.location, name + " requires one nonempty string without null bytes");
                    continue;
                }
            }
            const auto prior = std::ranges::find_if(target.attributes, [&](const Attribute& item) {
                return item.name == name && (name != "no_sanitize" || value(item) == value(attribute));
            });
            if (prior == target.attributes.end()) {
                target.attributes.push_back(attribute);
            } else if (unique_string && value(*prior) != value(attribute)) {
                diagnostics.error(attribute.location, "conflicting " + name + " attributes for '" + source.name + "'");
                diagnostics.note(prior->location, "other attribute is here");
            }
        }
    };
    for (const auto& source : program.functions) {
        if (source->attributes.empty()) continue;
        auto* target = source.get();
        for (auto* candidate : program.functions_named(source->name)) {
            if (!same_function_entity(*source, *candidate)) continue;
            target = candidate;
            if (target->definition()) break;
        }
        merge(*source, *target, true);
    }
    for (const auto& source : program.objects) {
        if (source->attributes.empty()) continue;
        auto* target = source.get();
        if (source->linkage == Linkage::Group && !source->initializer) {
            for (auto* candidate : program.objects_named(source->name)) {
                if (!same_object_entity(*source, *candidate)) continue;
                if (candidate->linkage == Linkage::Static) {
                    target = candidate;
                    break;
                }
                if (candidate->initializer || candidate->linkage == Linkage::Global ||
                    (target->linkage == Linkage::Group && !target->initializer))
                    target = candidate;
            }
        }
        merge(*source, *target, false);
    }
}

namespace {

std::optional<std::string> attribute_argument_error(const Attribute& attribute) {
    if (attribute.arguments.empty()) return {};
    // These core contracts take no arguments regardless of declaration
    // context, target or ABI. Validate before translation-only erasure as
    // well as at ordinary source entry; HIR cannot check an erased helper.
    static constexpr std::string_view argument_free[] = {
        "always_inline", "atomic", "cold", "eval_only", "exhaustive", "export",
        "fallthrough", "hot", "likely", "macro",
        "may_alias", "maybe_unused", "musttail",
        "naked", "no_stack_protector", "noinit", "noinline", "unique_address", "noreturn", "packed",
        "raw_inline", "retain", "returns_twice", "runtime_only", "storage", "syntax_expander",
        "thread_local", "unlikely", "used", "weak",
    };
    if (std::find(std::begin(argument_free), std::end(argument_free), attribute.name) !=
        std::end(argument_free))
        return attribute.name + " does not take arguments";
    return {};
}

} // namespace

std::optional<std::string> function_attribute_error(const Attribute& attribute) {
    if (const auto error = attribute_argument_error(attribute)) return error;
    if (attribute.name == "no_sanitize") {
        if (attribute.arguments.size() != 1)
            return "no_sanitize requires one instrumentation-name string";
        const auto name = decode_string_literal(attribute.arguments.front());
        if (!name || name->empty())
            return "no_sanitize requires one nonempty instrumentation-name string";
    }
    if (attribute.name == "packed" || attribute.name == "underlying" ||
        attribute.name == "noinit" || attribute.name == "thread_local" ||
        attribute.name == "tls_model" || attribute.name == "musttail" ||
        attribute.name == "exhaustive" || attribute.name == "fallthrough" ||
        attribute.name == "storage")
        return "attribute '" + attribute.name + "' is not valid on a function";
    if (attribute.name == "effects" && !declared_effects(attribute.arguments))
        return "effects requires none, a reads clause, a writes clause with locations, "
               "or reads followed by writes; locations are arguments and inaccessible";
    if (attribute.name == "expand" && attribute.arguments.size() != 1)
        return "expand requires the name of one call expander";
    if (attribute.name == "check" && attribute.arguments.size() != 1)
        return "check requires the name of one [[checker]] function";
    if (attribute.name == "fp_exceptions" &&
        (attribute.arguments.size() != 1 ||
         !floating::exception_behavior(attribute.arguments.front())))
        return "fp_exceptions requires one of ignore, maytrap, or strict";
    if (attribute.name == "checker") {
        if (attribute.arguments.size() > 1)
            return "checker takes at most one warning-name string";
        if (attribute.arguments.size() == 1) {
            const auto name = decode_string_literal(attribute.arguments.front());
            if (!name) return "checker takes a warning-name string, such as \"format\"";
            if (!find_warning(*name))
                return "checker names unknown warning '" + *name + "'";
        }
    }
    return {};
}

namespace {

// Attributes that only a function, a statement, or a declared object or
// parameter can carry.
const char* misplaced_attribute_subject(std::string_view name) {
    if (name == "target" || name == "check" || name == "checker" || name == "fp_exceptions" ||
        name == "expand" || name == "effects") return "a function";
    if (name == "likely" || name == "unlikely") return "a statement or label";
    if (name == "fallthrough") return "an empty statement";
    if (name == "export") return "a function or static-duration object";
    if (name == "maybe_unused") return "a function, object, or parameter";
    return nullptr;
}

// These contracts need an emitted function, physical call boundary or machine
// entry/exit. Expansion functions and meta helpers have none, on any model.
bool runtime_contract_attribute(std::string_view name) {
    static constexpr std::string_view names[] = {
        "abi", "alias", "aligned", "clobber", "constructor", "destructor", "export",
        "interrupt", "link_name", "naked", "raw_inline", "retain",
        "returns_twice", "section", "stack_cleanup", "used", "variadic",
        "visibility", "weak", "weakref",
    };
    return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

std::string runtime_contract_error(const Attribute& attribute, std::string_view subject) {
    return "attribute '" + attribute.name + "' requires runtime symbol, ABI transport or "
        "entry/exit machinery; it is not valid on " + std::string(subject);
}

} // namespace

std::optional<std::string> function_attribute_conflict(const FunctionDecl& function) {
    // These are source contracts, not lowering constraints. Check them before
    // evaluation or generic-template erasure, including the implicit eval-only
    // contract of a direct meta signature. No physical ABI is needed here.
    for (const auto name : {"effects", "expand", "target"}) {
        if (std::ranges::count(function.attributes, name, &Attribute::name) > 1)
            return "duplicate function attribute '" + std::string(name) + "'";
    }
    if (function.attribute("effects") &&
        (function.attribute("noreturn") || function.attribute("returns_twice")))
        return "effects requires normal return exactly once";
    if (function.attribute("always_inline") && function.attribute("noinline"))
        return "a function cannot be both always_inline and noinline";
    if (function.attribute("hot") && function.attribute("cold"))
        return "a function cannot be both hot and cold";
    if (evaluation_only(function) && function.attribute("runtime_only"))
        return "a function cannot be both eval_only and runtime_only";
    if (function.attribute("raw_inline") && function.attribute("naked"))
        return "raw_inline function is managed and cannot also be naked";
    return {};
}

std::optional<unsigned> alignment_value(const Expr::IntegerConstant& value) {
    if (value.value.high != 0 || value.value.low > std::numeric_limits<unsigned>::max() ||
        value.value.low == 0 || (value.value.low & (value.value.low - 1U)) != 0)
        return {};
    return static_cast<unsigned>(value.value.low);
}

const Attribute* malformed_tail_return(const Statement& statement) {
    if (statement.kind != Statement::Kind::Return || returned_call(statement)) return nullptr;
    for (const auto& attribute : statement.attributes)
        if (attribute.name == "musttail") return &attribute;
    return nullptr;
}

bool table_attribute(std::string_view name) {
    return name == "constructor" || name == "destructor";
}

namespace {

// [[constructor]] and [[destructor]] each appear once, with at most one
// priority, on a function definition without parameters or result, or on
// an initialized static-duration object that nothing else places.
void validate_table_attributes(const std::vector<Attribute>& attributes,
                               const FunctionDecl* function, const ObjectDecl* object,
                               Diagnostics& diagnostics) {
    const Attribute* constructor{};
    const Attribute* destructor{};
    for (const auto& attribute : attributes) {
        if (!table_attribute(attribute.name)) continue;
        const auto subject = "attribute '" + attribute.name + "'";
        const bool is_constructor = attribute.name == "constructor";
        auto& seen = is_constructor ? constructor : destructor;
        const auto* opposite = is_constructor ? destructor : constructor;
        if (attribute.arguments.size() > 1) {
            diagnostics.error(attribute.location, subject + " takes at most one priority");
        } else if (seen) {
            diagnostics.error(attribute.location, subject + " appears more than once");
        } else if (object && opposite) {
            diagnostics.error(attribute.location,
                "an object cannot be both a constructor and a destructor entry");
        } else if (function && !function->generic_parameters.empty()) {
            diagnostics.error(attribute.location, subject + " is not valid on a generic function");
        } else if (function && evaluation_only(*function) &&
                   !function->has_meta_signature()) {
            diagnostics.error(attribute.location,
                runtime_contract_error(attribute, "an eval_only function"));
        } else if (function && !function->definition()) {
            diagnostics.error(attribute.location, subject + " requires a function definition");
        } else if (function && (!function->parameters.empty() || function->variadic ||
                   !function->return_type ||
                   function->return_type->kind != Type::Kind::Builtin ||
                   function->return_type->builtin != BuiltinType::Void)) {
            diagnostics.error(attribute.location,
                "a function with " + subject + " takes no parameters and returns void");
        } else if (object && !object->initializer) {
            diagnostics.error(attribute.location, "an object with " + subject +
                " requires an initializer");
        } else if (object) {
            for (const auto& other : attributes) {
                if (other.name == "section" || other.name == "thread_local" ||
                    other.name == "noinit" || other.name == "address" ||
                    other.name == "alias" || other.name == "weakref") {
                    diagnostics.error(other.location, "attribute '" + other.name +
                        "' is not valid with " + subject);
                }
            }
        }
        if (!seen) seen = &attribute;
    }
}

// Expansion functions are removed before ordinary semantic validation.
// Apply the same return constraint while walking either kind of body.
void check_body_statements(const FunctionDecl& function, bool nonreturning,
                           Diagnostics& messages, const auto& check) {
    const auto visit = [&](const auto& self, const Statement& statement) -> void {
        if (nonreturning && statement.kind == Statement::Kind::Return)
            messages.error(statement.location, "return statement in noreturn function '" + function.name + "'");
        check(statement);
        for (const auto& child : statement.statements) self(self, *child);
        if (statement.first) self(self, *statement.first);
        if (statement.second) self(self, *statement.second);
    };
    if (function.body) visit(visit, *function.body);
}

} // namespace

bool validate_attribute_names(const Program& program,
                              Diagnostics& diagnostics, unsigned jobs) {
    enum class Subject { General, Function, Object, Statement };
    const auto validate = [](Diagnostics& messages, const std::vector<Attribute>& attributes,
                             Subject subject = Subject::General) {
        for (const auto& attribute : attributes) {
            const auto* only = misplaced_attribute_subject(attribute.name);
            const bool statement_only = attribute.name == "fallthrough" ||
                attribute.name == "likely" || attribute.name == "unlikely";
            if (!is_known_attribute(attribute.name)) {
                messages.error(attribute.location,
                               "unknown attribute '" + attribute.name + "'");
            } else if (only && !(subject == Subject::Function && !statement_only) &&
                       !(subject == Subject::Object && (attribute.name == "maybe_unused" ||
                                                        attribute.name == "export")) &&
                       !(subject == Subject::Statement && statement_only)) {
                messages.error(attribute.location, "attribute '" + attribute.name +
                    "' is valid only on " + std::string(only));
            } else if (attribute.name == "storage" &&
                       subject != Subject::Object && subject != Subject::Function) {
                messages.error(attribute.location,
                               "attribute 'storage' is valid only on an object definition");
            } else if (attribute.name == "syntax_expander") {
                messages.error(attribute.location,
                    "syntax_expander requires a dedicated static expansion-function declaration");
            } else if (const auto error = subject == Subject::Function ? function_attribute_error(attribute)
                                                                      : attribute_argument_error(attribute)) {
                messages.error(attribute.location, *error);
            } else if (subject == Subject::Object &&
                       (attribute.name == "packed" || attribute.name == "underlying" ||
                        attribute.name == "may_alias" || attribute.name == "exhaustive")) {
                messages.error(attribute.location,
                    "attribute '" + attribute.name + "' is not valid on an object");
            }
        }
    };
    for (const auto& enumeration : program.enumerations) {
        validate(diagnostics, enumeration.attributes);
    }
    for (const auto& record : program.records) {
        validate(diagnostics, record.attributes);
        for (const auto& member : record.members) {
            validate(diagnostics, member.attributes);
        }
    }
    const auto no_return = [&](const FunctionDecl& function) {
        return function_entity_attribute(program, function, "noreturn") != nullptr;
    };
    const auto check = [&](const FunctionDecl& function, bool nonreturning, Diagnostics& messages) {
        validate(messages, function.attributes, Subject::Function);
        validate_table_attributes(function.attributes, &function, nullptr, messages);
        if (const auto error = function_attribute_conflict(function))
            messages.error(function.location, *error);
        if (const auto* attribute = function.attribute("fp_exceptions");
            attribute && !function.body)
            messages.error(attribute->location,
                           "fp_exceptions is valid only on a function definition");
        if (function.has_meta_signature())
            for (const auto& attribute : function.attributes)
                if (runtime_contract_attribute(attribute.name))
                    messages.error(attribute.location,
                        runtime_contract_error(attribute, "a translation-only helper"));
        if (nonreturning) {
            for (const auto& parameter : function.parameters)
                if (parameter.mode != ParameterMode::In)
                    messages.warning(parameter.location, "output of parameter '" + parameter.name +
                        "' is unobservable in a noreturn function");
        }
        if (function.attribute("checker")) {
            if (function.linkage != Linkage::Static || !function.generic_parameters.empty() ||
                !function.body || function.variadic || function.parameters.size() != 1 ||
                function.parameters.front().mode != ParameterMode::In ||
                !function.parameters.front().type ||
                function.parameters.front().type->kind != Type::Kind::CallSite ||
                !function.return_type || function.return_type->kind != Type::Kind::Builtin ||
                function.return_type->builtin != BuiltinType::Void)
                messages.error(function.location, "a [[checker]] function is a static, nongeneric "
                    "definition with one 'in $::meta::call' parameter and a void result");
        }
        check_body_statements(function, nonreturning, messages, [&](const Statement& statement) {
            validate(messages, statement.attributes, Subject::Statement);
            if (const auto* attribute = malformed_tail_return(statement))
                messages.error(attribute->location,
                    "musttail requires returning a call expression directly");
        });
    };
    if (worker_count(program.source_units.size(), jobs) < 2 || program.functions.empty()) {
        for (const auto& function : program.functions)
            check(*function, no_return(*function), diagnostics);
    } else {
        // Resolve cross-declaration attributes before workers read the
        // bodies. The group name indexes grow lazily on lookup.
        std::vector<unsigned char> nonreturning;
        std::vector<std::size_t> units{0};
        for (std::size_t i = 0; i < program.functions.size(); ++i) {
            const auto& function = *program.functions[i];
            if (i && function.source_unit != program.functions[i - 1]->source_unit)
                units.push_back(i);
            nonreturning.push_back(no_return(function));
        }
        units.push_back(program.functions.size());
        std::vector<DiagnosticBuffer> reports(units.size() - 1);
        run_jobs(reports.size(), jobs, [&](std::size_t unit) {
            Diagnostics local(diagnostics, reports[unit]);
            for (auto i = units[unit]; i < units[unit + 1]; ++i)
                check(*program.functions[i], nonreturning[i], local);
        });
        for (const auto& report : reports) report.replay(diagnostics);
    }
    for (const auto& label : program.global_labels) validate(diagnostics, label.attributes);
    for (const auto& object : program.objects) {
        validate(diagnostics, object->attributes, Subject::Object);
        for (const auto& attribute : object->attributes) {
            if (attribute.name == "storage" && !object->initializer &&
                (object->linkage == Linkage::Group ||
                 object_entity_attribute(program, *object, "alias") ||
                 object_entity_attribute(program, *object, "weakref") ||
                 object_entity_attribute(program, *object, "address"))) {
                diagnostics.error(attribute.location, "attribute 'storage' requires an object definition");
            }
        }
        validate_table_attributes(object->attributes, nullptr, object.get(), diagnostics);
    }
    return diagnostics.errors() == 0;
}

bool validate_expansion_function_declaration(const FunctionDecl& function,
    bool syntax_expander, Program& declarations, Diagnostics& diagnostics) {
    const auto errors = diagnostics.errors();
    const auto role = syntax_expander ? "syntax_expander" : "macro";
    const auto input = syntax_expander ? Type::Kind::SyntaxMatch : Type::Kind::Tokens;
    if (function.linkage != Linkage::Static)
        diagnostics.error(function.location, "'" + std::string(role) + "' functions must be static and cannot be global");
    if (!function.return_type || function.return_type->kind != Type::Kind::Tokens)
        diagnostics.error(function.location, "'" + std::string(role) + "' functions must return $::meta::tokens");
    if (!function.body || function.variadic || function.parameters.size() != 1 ||
        function.parameters.front().mode != ParameterMode::In ||
        !function.parameters.front().type || function.parameters.front().type->kind != input ||
        function.parameters.front().name.empty())
        diagnostics.error(function.location, "expansion function requires exactly one 'in [const] " +
            std::string(syntax_expander ? "$::meta::syntax_match" : "$::meta::tokens") + " name' parameter and a body");
    if (function.result_location)
        diagnostics.error(function.location, "expansion functions cannot specify a result location");
    for (const auto& parameter : function.parameters)
        if (parameter.location_name)
            diagnostics.error(parameter.location, "expansion functions cannot specify a parameter location");
    if (!function.generic_parameters.empty())
        diagnostics.error(function.location, "generic expansion functions are not supported");
    for (const auto& attribute : function.attributes) {
        if (!is_known_attribute(attribute.name))
            diagnostics.error(attribute.location, "unknown attribute '" + attribute.name + "'");
        else if (const auto error = function_attribute_error(attribute))
            diagnostics.error(attribute.location, *error);
    }
    if (const auto error = function_attribute_conflict(function))
        diagnostics.error(function.location, *error);
    if (diagnostics.errors() != errors) return false;
    for (const auto& attribute : function.attributes) {
        if (attribute.name == role || attribute.name == "eval_only" ||
            attribute.name == "always_inline" || attribute.name == "noinline" ||
            attribute.name == "hot" || attribute.name == "cold" ||
            attribute.name == "no_stack_protector" || attribute.name == "no_sanitize" ||
            attribute.name == "noreturn" || attribute.name == "fp_exceptions") continue;
        if (runtime_contract_attribute(attribute.name))
            diagnostics.error(attribute.location,
                runtime_contract_error(attribute, "an expansion function"));
        else diagnostics.error(attribute.location,
            "attribute '" + attribute.name + "' is not valid on an expansion function");
    }
    if (function.attribute("noreturn") && function.body) {
        check_body_statements(function, true, diagnostics, [](const Statement&) {});
        if (diagnostics.errors() == errors && diagnostics.enabled(Warning::InvalidNoreturn) &&
            FunctionEnd(declarations, function).reaches_end(*function.body))
            diagnostics.warning(Warning::InvalidNoreturn, function.body->scope_end,
                                "control reaches end of noreturn function");
    }
    return diagnostics.errors() == errors;
}

} // namespace cross
