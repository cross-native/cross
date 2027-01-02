// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_generics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/callable_abi.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/record_constraints.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_enums.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lift.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_rewrite.hpp"
#include "frontend/vector_constraints.hpp"
#include "model/model.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

std::uint64_t stable_hash(std::string_view text) {
    std::uint64_t value = 1469598103934665603ULL;
    for (const char character : text) {
        value ^= static_cast<unsigned char>(character);
        value *= 1099511628211ULL;
    }
    return value;
}

namespace {

std::string_view parameter_mode_name(ParameterMode mode) {
    switch (mode) {
    case ParameterMode::In: return "in";
    case ParameterMode::Out: return "out";
    case ParameterMode::InOut: return "inout";
    }
    return {};
}

ManglingArgument generic_argument_descriptor(const Expr::GenericArgument& argument,
                                            TypeSpelling mode) {
    if (argument.type)
        return {ManglingArgument::Kind::Type, canonical_type_name(argument.type, mode)};
    std::string spelling = argument.value ? argument.value->text : "<invalid>";
    if (argument.value && argument.value->name_context &&
        argument.value->name_context->label_address) {
        const auto& address = *argument.value->name_context->label_address;
        if (!address.global_name.empty()) spelling = address.global_name;
        else {
            const auto& owner = *address.owner;
            const auto& unit = owner.linkage == Linkage::Static ? owner.source_unit : std::string{};
            spelling = "label<" + std::to_string(unit.size()) + ':' + unit + ':' +
                std::to_string(owner.name.size()) + ':' + owner.name + ':' +
                std::to_string(address.ordinal) + '>';
        }
    }
    if (argument.value && argument.value->rare->evaluated_address) {
        const auto& address = *argument.value->rare->evaluated_address;
        spelling = canonical_type_name(argument.value->type, mode) + "=";
        if (address.kind == AddressConstant::Kind::Absolute) {
            spelling += to_decimal(address.absolute);
        } else {
            const auto& name = address.object ? address.object->name
                                              : address.function->name;
            const auto& unit = address.object ? address.object->source_unit
                                              : address.function->source_unit;
            const auto linkage = address.object ? address.object->linkage
                                                 : address.function->linkage;
            spelling += '&';
            if (linkage == Linkage::Static)
                spelling += std::to_string(stable_hash(unit)) + ':';
            spelling += name + (address.addend < 0 ? "" : "+") +
                        std::to_string(address.addend);
        }
    }
    if (argument.value && argument.value->type &&
        !argument.value->type->nominal_key().empty()) {
        spelling = canonical_type_name(argument.value->type, mode) + "=" + spelling;
    }
    return {ManglingArgument::Kind::Value, std::move(spelling)};
}

std::vector<ManglingArgument> generic_argument_descriptors(
    const std::vector<Expr::GenericArgument>& arguments,
    TypeSpelling mode = TypeSpelling::Mangling) {
    std::vector<ManglingArgument> rendered;
    rendered.reserve(arguments.size());
    for (const auto& argument : arguments)
        rendered.push_back(generic_argument_descriptor(argument, mode));
    return rendered;
}

} // namespace

void note_instance(Diagnostics& diagnostics, const FunctionDecl& function) {
    if (const auto& instance = function.generic_instance)
        diagnostics.note(instance->request, "in instance '" + instance->spelling + "' requested here");
}

namespace {

std::vector<GenericArgumentKey> generic_argument_keys(
    const std::vector<Expr::GenericArgument>& arguments) {
    std::vector<GenericArgumentKey> result;
    for (const auto& argument : arguments) {
        GenericArgumentKey key;
        key.type = argument.type;
        if (argument.value) {
            key.type = argument.value->type;
            if (argument.value->rare->evaluated_address) {
                key.kind = GenericArgumentKey::Kind::Address;
                key.address = *argument.value->rare->evaluated_address;
            } else if (argument.value->evaluated_integer) {
                key.kind = GenericArgumentKey::Kind::Integer;
                key.integer = argument.value->evaluated_integer->value;
                if (!key.type) key.type = builtin_type(argument.value->evaluated_integer->type);
            } else {
                key.kind = GenericArgumentKey::Kind::Label;
                if (argument.value->name_context && argument.value->name_context->label_address)
                    key.label = *argument.value->name_context->label_address;
            }
        }
        result.push_back(std::move(key));
    }
    return result;
}

} // namespace

bool normalize_generic_callable_abis(TypePtr& type,
                                     const GenericExpansionState& state,
                                     Diagnostics& diagnostics,
                                     SourceLocation location) {
    std::string unknown;
    if (canonicalize_callable_abis(type, state.canonical_abi, &unknown)) return true;
    diagnostics.error(location, "unknown callable ABI '" + unknown + "'");
    return false;
}

namespace {

// A generic instance's mangling input is the instance's own signature:
// arguments replace the generic parameters and callable types name their
// canonical ABI, so the names of type parameters never reach link names.
std::optional<std::string> generic_link_name(
    std::string_view name, const FunctionDecl& instance,
    const std::vector<Expr::GenericArgument>& arguments,
    const GenericExpansionState& state, Diagnostics& diagnostics,
    std::string_view mangling) {
    const auto spelling = [&](const TypePtr& source) -> std::optional<std::string> {
        auto type = clone_type(source);
        if (!normalize_generic_callable_abis(type, state, diagnostics, instance.location))
            return std::nullopt;
        return canonical_type_name(type);
    };
    std::vector<ManglingParameter> parameters;
    parameters.reserve(instance.parameters.size());
    for (const auto& parameter : instance.parameters) {
        auto text = spelling(callable_parameter_type(parameter.type, parameter.mode));
        if (!text) return std::nullopt;
        parameters.push_back({.spelling = std::move(*text),
                              .mode = std::string(parameter_mode_name(parameter.mode))});
    }
    const auto result = spelling(callable_result_type(instance.return_type));
    if (!result) return std::nullopt;
    return encode_model_generic_link_name(
        {.qualified_name = name,
         .kind = "function",
         .result = *result,
         .parameters = parameters,
         .variadic = instance.variadic},
        generic_argument_descriptors(arguments), mangling);
}

} // namespace

TypePtr source_function_type(const FunctionDecl& function,
                             const TypeSubstitutions& type_names,
                             const ValueSubstitutions& values) {
    auto parameters = function.parameters;
    for (auto& parameter : parameters) {
        parameter.type = clone_type(parameter.type, type_names, values);
        parameter.declared_array_type = clone_type(parameter.declared_array_type, type_names, values);
    }
    auto type = function_type(clone_type(function.return_type, type_names, values),
                              std::move(parameters), function.variadic);
    type->function->result_location = function.result_location;
    if (const auto* abi = function.attribute("abi"); abi &&
        abi->arguments.size() == 1)
        type->function->abi =
            decode_string_literal(abi->arguments.front()).value_or("");
    if (const auto* cleanup = function.attribute("stack_cleanup"); cleanup &&
        cleanup->arguments.size() == 1)
        type->function->stack_cleanup =
            decode_string_literal(cleanup->arguments.front());
    for (const auto& attribute : function.attributes) {
        if (attribute.name != "clobber") continue;
        for (const auto& argument : attribute.arguments)
            if (const auto resource = decode_string_literal(argument))
                type->function->clobbers.push_back(*resource);
    }
    return type;
}

namespace {

// A record or enumeration defined by a generic function header.
struct HeaderDefinition {
    NominalTypeKey key;
    const RecordDecl* record{};
    const EnumDecl* enumeration{};

    [[nodiscard]] SourceLocation location() const { return record ? record->location : enumeration->location; }
    [[nodiscard]] std::string description() const {
        const std::string keyword = enumeration ? "enum" : record->is_union ? "union" : "struct";
        const auto& name = record ? record->name : enumeration->name;
        return name.empty() ? "an anonymous " + keyword : "'" + keyword + " " + name + "'";
    }
};

std::vector<HeaderDefinition> header_definitions(const Program& program, const FunctionDecl& function) {
    std::vector<HeaderDefinition> result;
    for (const auto& key : function.header_types) {
        HeaderDefinition definition{key};
        for (const auto& record : program.records)
            if (record.complete && record.nominal_key() == key) definition.record = &record;
        for (const auto& enumeration : program.enumerations)
            if (enumeration.nominal_key() == key) definition.enumeration = &enumeration;
        if (definition.record || definition.enumeration) result.push_back(definition);
    }
    return result;
}

// Written-form equality of two cloned header expressions. Generic parameters
// were replaced by position, so the remaining names compare by spelling.
bool same_written_expression(const Expr* left, const Expr* right) {
    if (!left || !right) return left == right;
    if (left->kind != right->kind || left->text != right->text ||
        left->rare->string_value != right->rare->string_value ||
        static_cast<bool>(left->type) != static_cast<bool>(right->type) ||
        (left->type && compare_generic_types(left->type, right->type) == TypeComparison::Different) ||
        !same_written_expression(left->left.get(), right->left.get()) ||
        !same_written_expression(left->right.get(), right->right.get()) ||
        !same_written_expression(left->third.get(), right->third.get()) ||
        left->arguments.size() != right->arguments.size() ||
        left->rare->generic_arguments.size() != right->rare->generic_arguments.size() ||
        left->initializer_entries.size() != right->initializer_entries.size()) return false;
    for (std::size_t index = 0; index < left->arguments.size(); ++index)
        if (!same_written_expression(left->arguments[index].get(), right->arguments[index].get())) return false;
    for (std::size_t index = 0; index < left->rare->generic_arguments.size(); ++index) {
        const auto& a = left->rare->generic_arguments[index];
        const auto& b = right->rare->generic_arguments[index];
        if (static_cast<bool>(a.type) != static_cast<bool>(b.type) ||
            (a.type && compare_generic_types(a.type, b.type) == TypeComparison::Different) ||
            !same_written_expression(a.value.get(), b.value.get())) return false;
    }
    for (std::size_t index = 0; index < left->initializer_entries.size(); ++index) {
        const auto& a = left->initializer_entries[index];
        const auto& b = right->initializer_entries[index];
        if (a.designators.size() != b.designators.size() || a.base != b.base ||
            !same_written_expression(a.value.get(), b.value.get())) return false;
        for (std::size_t at = 0; at < a.designators.size(); ++at)
            if (a.designators[at].kind != b.designators[at].kind ||
                !(a.designators[at].member_name() == b.designators[at].member_name()) ||
                !same_written_expression(a.designators[at].index.get(), b.designators[at].index.get()) ||
                !same_written_expression(a.designators[at].last_index.get(), b.designators[at].last_index.get()))
                return false;
    }
    return true;
}

// A redeclaration repeats each definition of the earlier declaration's generic
// header. Map the earlier definitions onto the later ones by position, so both
// declarations denote the same per-instance types, and report the first difference.
bool map_header_definitions(const Program& program, const FunctionDecl& left, const FunctionDecl& right,
    TypeSubstitutions& left_names, const ValueSubstitutions& left_values,
    const TypeSubstitutions& right_names, const ValueSubstitutions& right_values,
    Diagnostics& diagnostics, bool& pending) {
    const auto earlier = header_definitions(program, left);
    const auto later = header_definitions(program, right);
    if (earlier.empty() && later.empty()) return true;
    const auto function = " generic function '" + right.name + "'";
    const auto differ = [&](SourceLocation location, const std::string& message,
                            SourceLocation previous, const std::string& note) {
        diagnostics.error(location, message);
        diagnostics.note(previous, note);
        return false;
    };
    for (std::size_t index = 0; index < std::max(earlier.size(), later.size()); ++index) {
        if (index == earlier.size())
            return differ(later[index].location(), "redeclaration of" + function + " defines " +
                later[index].description() + ", which its earlier declaration does not define",
                left.location, "earlier declaration is here");
        if (index == later.size())
            return differ(right.location, "redeclaration of" + function + " does not repeat the definition of " +
                earlier[index].description(), earlier[index].location(), "earlier definition is here");
        const auto& a = earlier[index];
        const auto& b = later[index];
        if (a.description() != b.description())
            return differ(b.location(), "redeclaration of" + function + " defines " + b.description() +
                " where its earlier declaration defines " + a.description(), a.location(), "earlier definition is here");
    }
    left_names.nominal = std::make_shared<NominalInstantiation>();
    left_names.nominal->owner = left.generic_tag_owner;
    for (std::size_t index = 0; index < earlier.size(); ++index)
        left_names.nominal->identities.emplace(earlier[index].key.identity.get(), later[index].key.identity);
    const auto same_expression = [&](const Expr* a, const Expr* b) {
        if (!a || !b) return a == b;
        return same_written_expression(clone_expr(*a, left_names, left_values).get(),
                                       clone_expr(*b, right_names, right_values).get());
    };
    const auto same_attributes = [&](const std::vector<Attribute>& a, const std::vector<Attribute>& b) {
        if (a.size() != b.size()) return false;
        for (std::size_t index = 0; index < a.size(); ++index) {
            if (a[index].name != b[index].name || a[index].arguments.size() != b[index].arguments.size() ||
                !same_expression(a[index].expression_argument.get(), b[index].expression_argument.get()))
                return false;
            for (std::size_t at = a[index].expression_argument ? 1 : 0; at < a[index].arguments.size(); ++at)
                if (a[index].arguments[at] != b[index].arguments[at]) return false;
        }
        return true;
    };
    for (std::size_t index = 0; index < earlier.size(); ++index) {
        const auto& a = earlier[index];
        const auto& b = later[index];
        const auto subject = b.description();
        const auto previous = " than in the earlier declaration of" + function;
        if (!same_attributes(a.record ? a.record->attributes : a.enumeration->attributes,
                             b.record ? b.record->attributes : b.enumeration->attributes) ||
            (a.enumeration && a.enumeration->underlying != b.enumeration->underlying))
            return differ(b.location(), subject + " has different attributes" + previous,
                          a.location(), "earlier definition is here");
        const auto element = [&](std::size_t at) {
            return a.record ? std::pair{a.record->members[at].name, a.record->members[at].location}
                            : std::pair{a.enumeration->enumerators[at].name, a.enumeration->enumerators[at].location};
        };
        const auto later_element = [&](std::size_t at) {
            return b.record ? std::pair{b.record->members[at].name, b.record->members[at].location}
                            : std::pair{b.enumeration->enumerators[at].name, b.enumeration->enumerators[at].location};
        };
        const std::string kind = a.record ? "member '" : "enumerator '";
        const auto earlier_count = a.record ? a.record->members.size() : a.enumeration->enumerators.size();
        const auto later_count = b.record ? b.record->members.size() : b.enumeration->enumerators.size();
        for (std::size_t at = 0; at < std::max(earlier_count, later_count); ++at) {
            if (at == earlier_count)
                return differ(later_element(at).second, kind + later_element(at).first + "' of " + subject +
                    " is not in the earlier declaration of" + function, a.location(), "earlier definition is here");
            if (at == later_count)
                return differ(b.location(), subject + " lacks " + kind + element(at).first +
                    "' of the earlier declaration of" + function, element(at).second, "earlier " + kind +
                    element(at).first + "' is here");
            const auto [name, location] = later_element(at);
            const auto note = "earlier " + kind + element(at).first + "' is here";
            const bool same_name = a.record
                ? a.record->members[at].member_name() == b.record->members[at].member_name()
                : a.enumeration->enumerators[at].name == b.enumeration->enumerators[at].name;
            if (!same_name)
                return differ(location, kind + name + "' of " + subject + " does not match " + kind +
                    element(at).first + "' of the earlier declaration of" + function, element(at).second, note);
            if (a.enumeration) {
                if (!same_expression(a.enumeration->enumerators[at].initializer.get(),
                                     b.enumeration->enumerators[at].initializer.get()))
                    return differ(location, kind + name + "' of " + subject + " has a different value" + previous,
                                  element(at).second, note);
                continue;
            }
            const auto& earlier_member = a.record->members[at];
            const auto& later_member = b.record->members[at];
            const auto comparison = compare_generic_types(clone_type(earlier_member.type, left_names, left_values),
                                                          clone_type(later_member.type, right_names, right_values));
            if (comparison == TypeComparison::Different)
                return differ(location, kind + name + "' of " + subject + " has a different type" + previous,
                              element(at).second, note);
            pending = pending || comparison == TypeComparison::DeferredBound;
            if (!same_expression(earlier_member.bit_width.get(), later_member.bit_width.get()))
                return differ(location, kind + name + "' of " + subject + " has a different bit-field width" +
                              previous, element(at).second, note);
            if (!same_attributes(earlier_member.attributes, later_member.attributes))
                return differ(location, kind + name + "' of " + subject + " has different attributes" + previous,
                              element(at).second, note);
        }
    }
    return true;
}

// Reports its own error, so a caller only records a deferred comparison.
TypeComparison compatible_generic_declarations(const Program& program,
    const FunctionDecl& left, const FunctionDecl& right,
    const GenericExpansionState& state, Diagnostics& diagnostics) {
    const auto incompatible = [&] {
        diagnostics.error(right.location, "generic declarations of '" + right.name +
            "' have incompatible interfaces");
        return TypeComparison::Different;
    };
    if (left.linkage != right.linkage ||
        left.generic_parameters.size() != right.generic_parameters.size())
        return incompatible();
    bool pending{};
    TypeSubstitutions left_names;
    TypeSubstitutions right_names;
    ValueSubstitutions left_values;
    ValueSubstitutions right_values;
    std::vector<std::unique_ptr<Expr>> value_placeholders;
    for (std::size_t index = 0; index < left.generic_parameters.size();
         ++index) {
        const auto& a = left.generic_parameters[index];
        const auto& b = right.generic_parameters[index];
        if (static_cast<bool>(a.value_type) !=
            static_cast<bool>(b.value_type)) return incompatible();
        if (!a.value_type) {
            const auto placeholder = generic_type(
                "__generic_parameter_" + std::to_string(index));
            left_names.emplace(name_key(a), placeholder);
            right_names.emplace(name_key(b), placeholder);
        } else {
            auto placeholder = std::make_unique<Expr>();
            placeholder->kind = Expr::Kind::Name;
            placeholder->text = "__generic_value_" + std::to_string(index);
            left_values.emplace(name_key(a), placeholder.get());
            right_values.emplace(name_key(b), placeholder.get());
            value_placeholders.push_back(std::move(placeholder));
        }
    }
    if (!map_header_definitions(program, left, right, left_names, left_values,
                                right_names, right_values, diagnostics, pending))
        return TypeComparison::Different;
    for (std::size_t index = 0; index < left.generic_parameters.size();
         ++index) {
        const auto& a = left.generic_parameters[index];
        const auto& b = right.generic_parameters[index];
        if (!a.value_type) continue;
        auto a_type = clone_type(a.value_type, left_names);
        auto b_type = clone_type(b.value_type, right_names);
        if (!normalize_generic_callable_abis(a_type, state, diagnostics,
                                             a.location) ||
            !normalize_generic_callable_abis(b_type, state, diagnostics,
                                             b.location)) return incompatible();
        const auto comparison = compare_generic_types(a_type, b_type);
        if (comparison == TypeComparison::Different) return incompatible();
        pending = pending || comparison == TypeComparison::DeferredBound;
    }
    auto a_type = source_function_type(left, left_names);
    auto b_type = source_function_type(right, right_names);
    if (!normalize_generic_callable_abis(a_type, state, diagnostics, left.location) ||
        !normalize_generic_callable_abis(b_type, state, diagnostics, right.location)) return incompatible();
    const auto result = compare_generic_types(a_type, b_type);
    if (result == TypeComparison::Different) return incompatible();
    return pending || result == TypeComparison::DeferredBound ? TypeComparison::DeferredBound : TypeComparison::Same;
}

} // namespace

bool validate_generic_redeclarations(const Program& program,
                                     GenericExpansionState& state,
                                     Diagnostics& diagnostics) {
    const auto errors = diagnostics.errors();
    for (std::size_t left = 0; left < program.functions.size(); ++left) {
        const auto& a = *program.functions[left];
        if (a.generic_parameters.empty()) continue;
        for (std::size_t right = std::max(left + 1, state.validated_declarations);
             right < program.functions.size(); ++right) {
            const auto& b = *program.functions[right];
            if (b.generic_parameters.empty() || a.name != b.name) continue;
            if ((a.linkage == Linkage::Static ||
                 b.linkage == Linkage::Static) &&
                a.source_unit != b.source_unit) continue;
            if (a.body && b.body) {
                diagnostics.error(b.location,
                                  "duplicate definition of generic function '" +
                                      b.name + "'");
            } else {
                if (compatible_generic_declarations(program, a, b, state, diagnostics) ==
                    TypeComparison::DeferredBound)
                    state.pending_interfaces.push_back({&a, &b});
            }
        }
    }
    state.validated_declarations = program.functions.size();
    return diagnostics.errors() == errors;
}

namespace {

// Each declaration of a generic record or union repeats the parameter list
// of the first one: the same kinds and, for value parameters, the same types.
bool validate_generic_record_redeclarations(const Program& program, Diagnostics& diagnostics) {
    const auto errors = diagnostics.errors();
    for (std::size_t left = 0; left < program.records.size(); ++left) {
        const auto& first = program.records[left];
        if (first.generic_parameters.empty()) continue;
        for (std::size_t right = left + 1; right < program.records.size(); ++right) {
            const auto& later = program.records[right];
            if (later.generic_parameters.empty() || !(later.nominal_key() == first.nominal_key())) continue;
            bool same = first.generic_parameters.size() == later.generic_parameters.size();
            TypeSubstitutions first_names;
            TypeSubstitutions later_names;
            for (std::size_t index = 0; same && index < first.generic_parameters.size(); ++index) {
                const auto& a = first.generic_parameters[index];
                const auto& b = later.generic_parameters[index];
                if (static_cast<bool>(a.value_type) != static_cast<bool>(b.value_type)) {
                    same = false;
                } else if (!a.value_type) {
                    const auto placeholder = generic_type("__generic_parameter_" + std::to_string(index));
                    first_names.emplace(name_key(a), placeholder);
                    later_names.emplace(name_key(b), placeholder);
                } else {
                    same = compare_generic_types(clone_type(a.value_type, first_names),
                        clone_type(b.value_type, later_names)) != TypeComparison::Different;
                }
            }
            if (!same) {
                diagnostics.error(later.location, "record tag '" + later.name +
                    "' was previously declared with a different generic parameter list");
                diagnostics.note(first.location, "earlier declaration is here");
            }
            break;
        }
    }
    return diagnostics.errors() == errors;
}

bool match_deduced_type(const TypePtr& formal, const TypePtr& actual,
                        TypeSubstitutions& bindings,
                        const NameSet& type_parameters,
                        std::string& conflict, bool allow_deferred = false) {
    if (!formal || !actual) return false;
    if (formal->kind == Type::Kind::Generic &&
        type_parameters.contains(generic_type_key(*formal))) {
        const auto found = bindings.find(generic_type_key(*formal));
        if (found != bindings.end()) {
            if (allow_deferred ? compare_source_types(found->second, actual) == TypeComparison::Different
                               : !same_type(found->second, actual)) {
                conflict = formal->rare->generic_name;
                return false;
            }
            return true;
        }
        bindings.emplace(generic_type_key(*formal), clone_type(actual));
        return true;
    }
    const auto has_unbound = [&](const auto& self, const TypePtr& type)
                                 -> bool {
        if (!type) return false;
        if (type->kind == Type::Kind::Generic)
            return type_parameters.contains(generic_type_key(*type));
        if (type->kind == Type::Kind::Record && type->nominal_arguments)
            return std::any_of(type->nominal_arguments->items.begin(), type->nominal_arguments->items.end(),
                [&](const NominalArguments::Argument& item) { return self(self, item.type); });
        if (type->kind == Type::Kind::Pointer)
            return self(self, type->pointee);
        if (type->kind == Type::Kind::Array ||
            type->kind == Type::Kind::Vector)
            return self(self, type->element);
        if (type->kind == Type::Kind::Function && type->function) {
            if (self(self, type->function->result)) return true;
            for (const auto& parameter : type->function->parameters)
                if (self(self, parameter.type)) return true;
        }
        return false;
    };
    if (!has_unbound(has_unbound, formal)) return true;
    if (formal->kind != actual->kind ||
        formal->is_const != actual->is_const ||
        formal->is_volatile != actual->is_volatile ||
        formal->is_atomic != actual->is_atomic ||
        formal->is_restrict != actual->is_restrict) return false;
    if (formal->kind == Type::Kind::Pointer)
        return formal->address_space == actual->address_space &&
               match_deduced_type(formal->pointee, actual->pointee,
                                  bindings, type_parameters, conflict, allow_deferred);
    if (formal->kind == Type::Kind::Record) {
        // An instance of the same generic record binds the type arguments;
        // value arguments are checked after substitution.
        const auto& written = formal->nominal_arguments->items;
        if (formal->is_union != actual->is_union || !actual->nominal_arguments ||
            !(formal->nominal_key().generic() == actual->nominal_key().generic()) ||
            written.size() != actual->nominal_arguments->items.size()) return false;
        for (std::size_t index = 0; index < written.size(); ++index) {
            const auto& item = actual->nominal_arguments->items[index];
            if (static_cast<bool>(written[index].type) != static_cast<bool>(item.type) ||
                (item.type && !match_deduced_type(written[index].type, item.type,
                                                  bindings, type_parameters, conflict, allow_deferred)))
                return false;
        }
        return true;
    }
    if (formal->kind == Type::Kind::Array ||
        formal->kind == Type::Kind::Vector) {
        const auto pending_extent = [](const TypePtr& type) {
            return deferred_vector_extent(type) || (type->kind == Type::Kind::Array && !type->lanes &&
                type->array_extent_dependency == Type::ArrayExtentDependency::ExpansionContext);
        };
        return (formal->lanes == actual->lanes || (allow_deferred &&
                (pending_extent(formal) || pending_extent(actual)))) &&
               formal->scalable == actual->scalable &&
               match_deduced_type(formal->element, actual->element,
                                  bindings, type_parameters, conflict, allow_deferred);
    }
    if (formal->kind == Type::Kind::Function && formal->function &&
        actual->function) {
        const auto& left = *formal->function;
        const auto& right = *actual->function;
        auto left_clobbers = left.clobbers;
        auto right_clobbers = right.clobbers;
        std::sort(left_clobbers.begin(), left_clobbers.end());
        std::sort(right_clobbers.begin(), right_clobbers.end());
        if (left.abi != right.abi || left.variadic != right.variadic ||
            left.result_location.value_or("auto") !=
                right.result_location.value_or("auto") ||
            left.stack_cleanup.value_or("caller") !=
                right.stack_cleanup.value_or("caller") ||
            left_clobbers != right_clobbers ||
            left.parameters.size() != right.parameters.size()) return false;
        if (!match_deduced_type(callable_result_type(left.result), callable_result_type(right.result),
                                bindings, type_parameters, conflict, allow_deferred)) return false;
        for (std::size_t index = 0; index < left.parameters.size(); ++index) {
            if (left.parameters[index].mode != right.parameters[index].mode ||
                left.parameters[index].location_name.value_or("auto") !=
                    right.parameters[index].location_name.value_or("auto") ||
                !match_deduced_type(
                    callable_parameter_type(left.parameters[index].type,
                                            left.parameters[index].mode),
                    callable_parameter_type(right.parameters[index].type,
                                            right.parameters[index].mode),
                    bindings, type_parameters, conflict, allow_deferred)) return false;
        }
        return true;
    }
    return same_type(formal, actual);
}

// The first name in an argument without a type that is no name here, and why.
std::optional<std::pair<const Expr*, EvaluationError>> undeclared_name(
    const Expr& argument, const FunctionDecl* caller, Program& program, const GenericExpansionState& state) {
    std::optional<std::pair<const Expr*, EvaluationError>> found;
    const Expr* callee = nullptr;
    visit_source_expressions(&argument, [&](const Expr& node) {
        if (node.kind == Expr::Kind::Call) callee = node.left.get();
        if (found || node.kind != Expr::Kind::Name) return;
        const auto type = [&](const Expr& name) { return infer_generic_actual(name, caller, program, state, false); };
        if (auto reason = source_name_error(node, program, caller, type, &node == callee))
            found.emplace(&node, std::move(*reason));
    });
    return found;
}

bool deduce_generic_arguments(const FunctionDecl& generic,
                              const Expr& call, const FunctionDecl* caller,
                              Program& program,
                              const GenericExpansionState& state,
                              std::vector<Expr::GenericArgument>& arguments,
                              Diagnostics& diagnostics, bool* context_dependent = nullptr) {
    if (arguments.size() > generic.generic_parameters.size()) {
        diagnostics.error(call.location, "generic argument count does not match '" +
                                             generic.name + "'");
        return false;
    }
    NameSet type_parameters;
    TypeSubstitutions bindings;
    for (const auto& parameter : generic.generic_parameters)
        if (!parameter.value_type) type_parameters.insert(name_key(parameter));
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& parameter = generic.generic_parameters[index];
        if (parameter.value_type) {
            if (!arguments[index].value) {
                diagnostics.error(call.location,
                                  "generic value parameter '" + parameter.name +
                                      "' requires a value argument");
                return false;
            }
        } else if (arguments[index].type) {
            arguments[index].type = clone_type(arguments[index].type);
            if (!normalize_generic_callable_abis(arguments[index].type,
                                                 state, diagnostics,
                                                 call.location)) return false;
            bindings.emplace(name_key(parameter), arguments[index].type);
            if (context_dependent && has_context_dependent_type_bound(arguments[index].type))
                *context_dependent = true;
            type_parameters.erase(name_key(parameter));
        } else {
            diagnostics.error(call.location,
                              "generic type parameter '" + parameter.name +
                                  "' requires a type argument");
            return false;
        }
    }
    if (call.arguments.size() < generic.parameters.size()) {
        diagnostics.error(call.location,
                          "generic call has too few fixed arguments for deduction");
        return false;
    }
    for (std::size_t index = 0; index < generic.parameters.size(); ++index) {
        const auto& parameter = generic.parameters[index];
        const auto& argument = *call.arguments[index];
        // The discard has no type to deduce from.
        if (parameter.mode == ParameterMode::Out && discard_expression(argument)) continue;
        auto actual = infer_generic_actual(
            argument, caller, program, state,
            parameter.mode == ParameterMode::In);
        if (!actual) {
            if (const auto* literal = first_unrepresentable_literal(argument, program.address_bits))
                diagnostics.error(literal->location,
                    literal_diagnostic(*literal, source_literal_error(*literal, program.address_bits)));
            else if (const auto name = undeclared_name(argument, caller, program, state)) {
                diagnostics.error(name->first->location, name->second.message);
                if (!name->second.note.empty()) diagnostics.note(name->first->location, name->second.note);
            } else
                diagnostics.error(argument.location,
                                  "cannot determine generic call argument type");
            return false;
        }
        if (has_pending_type_bound(actual)) {
            if (context_dependent && has_context_dependent_type_bound(actual)) {
                *context_dependent = true;
            } else {
                diagnostics.error(argument.location,
                    "generic deduction requires resolved fixed type bounds");
                return false;
            }
        }
        actual = clone_type(actual);
        auto formal = clone_type(
            callable_parameter_type(parameter.type, parameter.mode));
        // An `in` actual is a value: like lvalue conversion, it drops its
        // top-level qualifiers.
        if (parameter.mode == ParameterMode::In) {
            actual = callable_parameter_type(actual, ParameterMode::In);
            actual->is_volatile = actual->is_atomic = actual->is_restrict = false;
        }
        if (!normalize_generic_callable_abis(formal, state, diagnostics,
                                             parameter.location) ||
            !normalize_generic_callable_abis(actual, state, diagnostics,
                                             argument.location)) return false;
        std::string conflict;
        if (!match_deduced_type(formal, actual, bindings,
                                type_parameters, conflict, context_dependent != nullptr)) {
            diagnostics.error(argument.location,
                conflict.empty()
                    ? "generic type deduction requires an exact structural match"
                    : "conflicting deductions for generic type parameter '" +
                          conflict + "'");
            return false;
        }
    }
    std::vector<Expr::GenericArgument> complete(
        generic.generic_parameters.size());
    for (std::size_t index = 0; index < arguments.size(); ++index)
        complete[index] = std::move(arguments[index]);
    for (std::size_t index = arguments.size();
         index < generic.generic_parameters.size(); ++index) {
        const auto& parameter = generic.generic_parameters[index];
        if (parameter.value_type) {
            diagnostics.error(call.location,
                              "generic value parameter '" + parameter.name +
                                  "' requires an explicit argument");
            return false;
        }
        const auto found = bindings.find(name_key(parameter));
        if (found == bindings.end()) {
            diagnostics.error(call.location,
                              "could not deduce generic type parameter '" +
                                  parameter.name + "'");
            return false;
        }
        complete[index].type = found->second;
    }
    arguments = std::move(complete);
    return true;
}

EvaluationTask<void> prepare_generic_inferred_array_async(VariableDecl& declaration, const FunctionDecl& caller,
    Program& program, Diagnostics& diagnostics, const GenericExpansionState& state);

EvaluationTask<bool> normalize_generic_arguments_async(std::span<const GenericParameter> parameters,
                                 std::string_view name,
                                 std::vector<Expr::GenericArgument>& arguments,
                                 const FunctionDecl* caller, Program& program,
                                 Diagnostics& diagnostics, SourceLocation location,
                                 GenericExpansionState& state, std::string_view mangling,
                                 bool* context_dependent = nullptr);

void rewrite_generic_expr(std::unique_ptr<Expr>& expression,
                          const FunctionDecl* caller, Program& program,
                          Diagnostics& diagnostics,
                          GenericExpansionState& state,
                          std::string_view mangling);

} // namespace

const char* source_array_element_error(const TypePtr& type, const Program& program) {
    if (!type || type->kind != Type::Kind::Array) return nullptr;
    const auto& element = type->element;
    if (!element || element->kind == Type::Kind::Function)
        return "array element requires an object type";
    if (element->kind == Type::Kind::Builtin && element->builtin == BuiltinType::Void)
        return "array element type cannot be void";
    if (element->kind == Type::Kind::Vector && element->scalable)
        return "array element type cannot be a scalable vector";
    if (element->kind == Type::Kind::Array && !element->lanes && !element->array_bound)
        return "only the first array bound may be omitted";
    if (element->is_atomic) return "an array element type cannot be atomic-qualified";
    if (is_meta_type(element)) return "opaque meta values cannot appear inside runtime pointer, array, or function types";
    if (element->kind == Type::Kind::Record)
        if (const auto record = program.record_definition(element->nominal_key()); record && record->has_flexible_array())
            return "a structure with a flexible array member cannot be a record member or an array element";
    return nullptr;
}

namespace {

EvaluationTask<bool> instantiate_record_use_async(TypePtr type, const FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling, SourceLocation location);

// Adjust a parameter whose array or function type became known only after
// substitution. Keep its lexical cell shared with earlier type-only lookups.
void adjust_queried_parameter(ParameterDecl& parameter, Diagnostics& diagnostics) {
    auto& type = parameter.type;
    if (type->kind == Type::Kind::Array) {
        parameter.declared_array_type = std::make_shared<Type>(std::move(*type));
        *type = std::move(*pointer_type(qualified_element_type(parameter.declared_array_type)));
    } else if (type->kind == Type::Kind::Function) {
        auto signature = std::make_shared<Type>(std::move(*type));
        *type = std::move(*pointer_type(std::move(signature)));
    } else if (parameter.mode != ParameterMode::In && type->is_const) {
        diagnostics.error(parameter.location, "'out' and 'inout' parameter cells cannot be const");
    }
}

EvaluationTask<void> prepare_parameters_async(std::span<ParameterDecl> parameters, const FunctionDecl* caller,
    Program& program, Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    for (auto& parameter : parameters) {
        const bool query = parameter.type->kind == Type::Kind::Typeof;
        co_await rewrite_generic_type_bounds_async(parameter.type, caller, program, diagnostics, state,
            mangling, parameter.location);
        if (query) adjust_queried_parameter(parameter, diagnostics);
        co_await rewrite_generic_type_bounds_async(parameter.declared_array_type, caller, program,
            diagnostics, state, mangling, parameter.location);
    }
}

} // namespace

EvaluationTask<void> rewrite_generic_type_bounds_async(TypePtr type, const FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling,
    SourceLocation location) {
    GenericResourceFrame resource_frame(state, program);
    if (!type || state.resource_failed(program)) co_return;
    if (!location.valid() && caller) location = caller->location;
    if (type->kind == Type::Kind::Typeof) {
        location = type->rare->typeof_location;
        if (!state.resolving_queries.insert(type.get()).second) {
            diagnostics.error(location, "typeof operand depends on its own declaration");
            co_return;
        }
        const auto errors = diagnostics.errors();
        auto selected = type->element;
        if (type->rare->typeof_operand) {
            auto operand = clone_expr(*type->rare->typeof_operand);
            co_await rewrite_generic_expr_async(operand, caller, program, diagnostics, state, mangling);
            if (diagnostics.errors() == errors) {
                Evaluator evaluator(program, diagnostics, caller, caller ? caller->source_namespace : std::string{});
                selected = co_await evaluator.unevaluated_type_async(*operand, state.bindings().local_types);
            }
        } else {
            co_await rewrite_generic_type_bounds_async(selected, caller, program, diagnostics, state, mangling, location);
        }
        state.resolving_queries.erase(type.get());
        if (!selected || diagnostics.errors() != errors) co_return;
        auto result = copy_type(selected);
        result->is_const |= type->is_const;
        result->is_volatile |= type->is_volatile;
        result->is_restrict |= type->is_restrict;
        result->may_alias |= type->may_alias;
        if (result->is_restrict && result->kind != Type::Kind::Pointer)
            diagnostics.error(location, "restrict qualifier requires a pointer type");
        if (type->is_atomic && result->is_atomic)
            diagnostics.error(location, "duplicate 'atomic' type qualifier");
        result->is_atomic |= type->is_atomic;
        if (type->byte_order) {
            if (!result->nominal_key().empty() || (!is_integer(result) && !is_floating(result)))
                diagnostics.error(location, "byte_order requires an integer or floating typedef");
            else if (result->byte_order)
                diagnostics.error(location, "duplicate byte_order type qualifier");
            else if (byte_order_scalar(*result)) result->byte_order = type->byte_order;
        }
        result->alignment = std::max(result->alignment, type->alignment);
        for (const auto& request : type->rare->alignment_requests)
            result->rare.edit().alignment_requests.push_back(request);
        *type = std::move(*result);
    }
    if (type->element && type->element->kind == Type::Kind::Typeof) {
        co_await rewrite_generic_type_bounds_async(type->element, caller, program, diagnostics, state, mangling, location);
        if (type->kind == Type::Kind::Vector) {
            type->is_const |= type->element->is_const;
            type->is_volatile |= type->element->is_volatile;
            type->element->is_const = type->element->is_volatile = false;
            type->element->alignment = 0;
            clear_alignment_requests(*type->element);
        }
    }
    if (type->kind == Type::Kind::Record && type->nominal_arguments &&
        !(co_await instantiate_record_use_async(type, caller, program, diagnostics, state, mangling, location)))
        co_return;
    if (const auto* reason = source_array_element_error(type, program)) {
        diagnostics.error(location, reason);
        co_return;
    }
    if (type->kind == Type::Kind::Vector)
        if (const auto* reason = vector_element_error(type->element)) {
            diagnostics.error(type->rare->vector_bound ? type->rare->vector_bound->location : location, reason);
            co_return;
        }
    co_await rewrite_generic_type_bounds_async(type->pointee, caller, program, diagnostics, state, mangling, location);
    co_await rewrite_generic_type_bounds_async(type->element, caller, program, diagnostics, state, mangling, location);
    if (state.resource_failed(program)) co_return;
    if (type->function) {
        // Prototype cells have exact parser identities, including nested
        // callbacks. They provide types for unevaluated operands, never values
        // for fixed-bound proofs or names in the surrounding function body.
        std::optional<ScopedGenericBindings> prototype;
        if (state.record_bindings && !type->function->parameters.empty()) {
            const auto* owner = state.record_bindings;
            prototype.emplace(state);
            static_cast<FunctionBindings&>(state) = *owner;
        }
        struct RestorePrototypeTypes {
            GenericExpansionState& state;
            std::size_t names, types;
            ~RestorePrototypeTypes() {
                state.locals.resize(names);
                state.local_types.resize(types);
            }
        } restore{state, state.locals.size(), state.local_types.size()};
        for (const auto& parameter : type->function->parameters) {
            state.locals.push_back(name_key(parameter));
            state.local_types.emplace_back(name_key(parameter), parameter.type);
        }
        // Source compatibility must compare model identities, not written ABI
        // aliases. This applies to every prepared type use, not just deduction.
        if (state.canonical_abi) {
            const auto abi = state.canonical_abi(type->function->abi);
            if (!abi) {
                diagnostics.error(location, "unknown callable ABI '" + type->function->abi + "'");
                co_return;
            }
            type->function->abi = *abi;
        }
        co_await rewrite_generic_type_bounds_async(type->function->result, caller, program, diagnostics, state, mangling, location);
        co_await prepare_parameters_async(type->function->parameters, caller, program, diagnostics, state, mangling);
    }
    if (type->rare->vector_bound && (type->lanes == 0 || type->element->kind == Type::Kind::Generic)) {
        auto expression = clone_expr(*type->rare->vector_bound);
        co_await rewrite_generic_expr_async(expression, caller, program, diagnostics, state, mangling);
        type->rare.edit().vector_bound = std::move(expression);
        if (state.resource_failed(program)) co_return;
        if (type->element->kind != Type::Kind::Generic)
            (void)(co_await resolve_vector_bound_async(program, type, diagnostics,
                program.evaluation_size_of, program.evaluation_align_of,
                caller ? caller->source_namespace : std::string_view{}, caller, state.bindings().local_types,
                caller && evaluation_only(*caller) ? EvaluationIntegerContext::StagedDefinition
                                                   : EvaluationIntegerContext::Definition));
    }
    if (!type->rare->alignment_requests.empty()) {
        for (auto& request : type->rare.edit().alignment_requests) {
            auto expression = clone_expr(*request);
            co_await rewrite_generic_expr_async(expression, caller, program, diagnostics, state, mangling);
            request = std::move(expression);
            if (state.resource_failed(program)) co_return;
        }
        (void)(co_await resolve_alignment_requests_async(program, type, diagnostics,
            program.evaluation_size_of, program.evaluation_align_of,
            caller ? caller->source_namespace : std::string_view{}, caller, state.bindings().local_types,
            caller && evaluation_only(*caller) ? EvaluationIntegerContext::StagedDefinition
                                               : EvaluationIntegerContext::Definition));
    }
    if (!type->array_bound || type->lanes != 0 || state.resource_failed(program)) co_return;
    auto expression = clone_expr(*type->array_bound);
    co_await rewrite_generic_expr_async(expression, caller, program, diagnostics, state, mangling);
    type->array_bound = std::move(expression);
    if (state.resource_failed(program)) co_return;
    // Fixed extents are required source semantics, including unused aliases
    // and adjusted array parameters. Resolve them before deduction or erasure.
    const auto bound_expression = type->array_bound;
    const auto result = co_await evaluate_target_integer_requirement_async(program, *bound_expression, diagnostics,
        program.evaluation_size_of, program.evaluation_align_of,
        caller ? caller->source_namespace : std::string_view{}, caller, state.bindings().local_types,
        caller && evaluation_only(*caller) ? EvaluationIntegerContext::StagedDefinition
                                           : EvaluationIntegerContext::Definition);
    if (!result.value && !state.resolving_queries.empty())
        diagnostics.note(bound_expression->location, "typeof cannot evaluate a runtime bound again; use the array name");
    if (result.status == EvaluationIntegerResult::Status::ContextUnavailable) {
        type->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
    } else if (result.value) {
        if (const auto bound = fixed_array_bound_value(*result.value, program.address_bits)) {
            type->lanes = *bound;
            type->array_extent_dependency = Type::ArrayExtentDependency::None;
        } else diagnostics.error(bound_expression->location,
            "fixed array bound must be a positive integer representable in 32 bits");
    }
}

void collect_function_types(const FunctionDecl& function, FunctionBindings& state,
                            FunctionLocalDeclarations* declarations) {
    for (const auto& parameter : function.parameters) {
        state.locals.push_back(name_key(parameter));
        state.local_types.emplace_back(name_key(parameter), parameter.type);
    }
    for (const auto& attribute : function.attributes)
        for (const auto& binding : attribute.variadic_bindings) {
            state.locals.push_back(name_key(binding));
            state.local_types.emplace_back(name_key(binding), binding.type);
        }
    std::vector<const Statement*> pending;
    if (function.body) pending.push_back(function.body.get());
    while (!pending.empty()) {
        const auto& statement = *pending.back();
        pending.pop_back();
        if (statement.declaration) {
            if (declarations) {
                declarations->declarations.push_back(statement.declaration.get());
                declarations->named.emplace(name_key(*statement.declaration), statement.declaration.get());
            }
            state.locals.push_back(name_key(*statement.declaration));
            state.local_types.emplace_back(name_key(*statement.declaration), statement.declaration->type);
        }
        if (statement.second) pending.push_back(statement.second.get());
        for (auto child = statement.statements.rbegin(); child != statement.statements.rend(); ++child)
            pending.push_back(child->get());
        if (statement.first) pending.push_back(statement.first.get());
    }
}

namespace {

std::shared_ptr<FunctionLocalDeclarations> record_owner_declarations(
    GenericExpansionState& state, const FunctionDecl& function) {
    auto& entry = state.record_owners[&function];
    if (!entry) {
        entry = std::make_shared<FunctionLocalDeclarations>();
        collect_function_types(function, entry->bindings, entry.get());
    }
    return entry;
}

EvaluationTask<void> prepare_generic_local_types_async(FunctionDecl& function, Program& program, Diagnostics& diagnostics,
    GenericExpansionState& state, std::string_view mangling, const FunctionLocalDeclarations& owner,
    const RecordDecl* consumer = nullptr) {
    GenericResourceFrame resource_frame(state, program);
    if (state.resource_failed(program)) co_return;
    std::unordered_set<const VariableDecl*> prepared;
    std::unordered_set<const Type*> visited_types;
    std::function<EvaluationTask<void>(VariableDecl&)> prepare;
    std::function<EvaluationTask<void>(const Expr*)> expression;
    std::function<EvaluationTask<void>(TypePtr)> type;
    type = [&](TypePtr value) -> EvaluationTask<void> {
        if (!value || state.resource_failed(program) || !visited_types.insert(value.get()).second) co_return;
        const auto operand = value->rare->typeof_operand;
        co_await expression(operand.get());
        const auto array_bound = value->array_bound;
        const auto vector_bound = value->rare->vector_bound;
        const auto alignment_requests = value->rare->alignment_requests;
        co_await expression(array_bound.get());
        co_await expression(vector_bound.get());
        for (const auto& request : alignment_requests) co_await expression(request.get());
        co_await type(value->element);
        co_await type(value->pointee);
        if (value->function) {
            co_await type(value->function->result);
            for (const auto& parameter : value->function->parameters) co_await type(parameter.type);
        }
    };
    expression = [&](const Expr* value) -> EvaluationTask<void> {
        if (!value || state.resource_failed(program)) co_return;
        if (value->kind == Expr::Kind::Name) {
            if (const auto found = owner.named.find(name_key(*value)); found != owner.named.end()) co_await prepare(*found->second);
            else {
                TypePtr binding;
                for (const auto& [name, candidate] : state.bindings().local_types)
                    if (name == name_key(*value)) { binding = candidate; break; }
                if (binding) {
                    co_await type(binding);
                    co_await rewrite_generic_type_bounds_async(binding, &function, program, diagnostics, state, mangling, value->location);
                }
            }
        }
        co_await type(value->type);
        co_await expression(value->left.get());
        co_await expression(value->right.get());
        co_await expression(value->third.get());
        for (const auto& argument : value->arguments) co_await expression(argument.get());
        for (const auto& argument : value->rare->generic_arguments) {
            co_await type(argument.type);
            co_await expression(argument.value.get());
        }
    };
    std::function<EvaluationTask<void>(Expr&, bool)> indices;
    indices = [&](Expr& source, bool rewrite) -> EvaluationTask<void> {
        if (state.resource_failed(program)) co_return;
        for (auto& entry : source.initializer_entries) {
            if (state.resource_failed(program)) co_return;
            for (auto& designator : entry.designators) {
                for (auto* bound : designator.bounds()) {
                    if (rewrite) co_await rewrite_generic_expr_async(*bound, &function, program, diagnostics, state, mangling);
                    else co_await expression(bound->get());
                }
            }
            if (entry.value && entry.value->kind == Expr::Kind::AggregateInitializer)
                co_await indices(*entry.value, rewrite);
        }
    };
    prepare = [&](VariableDecl& declaration) -> EvaluationTask<void> {
        if (state.resource_failed(program) || !prepared.insert(&declaration).second) co_return;
        co_await type(declaration.type);
        const auto value = declaration.type;
        const bool static_bytes = declaration.storage_static && declaration.initializer &&
            declaration.initializer->kind != Expr::Kind::AggregateInitializer &&
            value && value->kind == Type::Kind::Array && value->element &&
            value->element->kind == Type::Kind::Builtin && value->element->builtin == BuiltinType::U8;
        if (static_bytes) co_await expression(declaration.initializer.get());
        if (declaration.initializer) co_await indices(*declaration.initializer, false);
        co_await rewrite_generic_type_bounds_async(declaration.type, &function, program, diagnostics, state, mangling,
            declaration.location);
        if (state.resource_failed(program)) co_return;
        if (value && value->rare->extent_owner && !declaration.dynamic_array_bound) {
            if (declaration.storage_static) {
                diagnostics.error(value->rare->extent_owner->location,
                    "a runtime array bound cannot be reused for static storage");
                co_return;
            }
            // Reuse the saved byte count, never the original bound expression.
            auto& bound = declaration.dynamic_array_bound;
            bound = std::make_unique<Expr>();
            bound->location = declaration.location;
            bound->kind = Expr::Kind::Binary;
            bound->text = "/";
            bound->left = std::make_unique<Expr>();
            bound->right = std::make_unique<Expr>();
            bound->left->kind = bound->right->kind = Expr::Kind::Sizeof;
            bound->left->location = bound->right->location = declaration.location;
            bound->left->left = clone_expr(*value->rare->extent_owner);
            bound->right->type = value->element;
        }
        if ((evaluation_only(function) || declaration.storage_static) && value && value->kind == Type::Kind::Array &&
            !value->lanes && !value->array_bound && !declaration.dynamic_array_bound && declaration.initializer) {
            co_await indices(*declaration.initializer, true);
            if (static_bytes)
                co_await rewrite_generic_expr_async(declaration.initializer, &function, program, diagnostics, state, mangling);
            co_await prepare_generic_inferred_array_async(declaration, function, program, diagnostics, state);
        }
    };
    if (!consumer) {
        for (auto* declaration : owner.declarations) co_await prepare(*declaration);
    } else {
        // A record needs only its actual lexical dependencies, not a later
        // local whose initializer may itself query this record. Snapshot roots
        // before generic publication can grow the declaration tables.
        std::vector<TypePtr> types;
        std::vector<std::shared_ptr<const Expr>> expressions;
        for (const auto& attribute : consumer->attributes) expressions.push_back(attribute.expression_argument);
        for (const auto& member : consumer->members) {
            types.push_back(member.type);
            if (member.bit_width) expressions.push_back(std::shared_ptr<const Expr>(clone_expr(*member.bit_width)));
            for (const auto& attribute : member.attributes) expressions.push_back(attribute.expression_argument);
        }
        for (const auto& root : types) co_await type(root);
        for (const auto& root : expressions) co_await expression(root.get());
    }
}

EvaluationTask<bool> instantiate_member_records_async(NominalTypeKey key, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling);

EvaluationTask<bool> prepare_generic_record_async(NominalTypeKey key, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling,
    EvaluationLayoutKind kind = EvaluationLayoutKind::Complete, bool substituted_members = false) {
    GenericResourceFrame resource_frame(state, program);
    if (state.resource_failed(program)) co_return false;
    program.observe_constant_name(key.name);
    if (key.identity && key.identity->generic_owner) co_return true;
    auto& prepared_records = kind == EvaluationLayoutKind::Alignment
        ? state.required_record_alignments : state.required_records;
    if (const auto found = prepared_records.find(key); found != prepared_records.end())
        co_return found->second != GenericExpansionState::RecordPreparation::Failed;
    if (!(co_await instantiate_member_records_async(key, program, diagnostics, state, mangling))) co_return false;
    const auto* definition = program.record_index.definition(program, key);
    // A generic record or union is prepared through its instances.
    if (!definition || !definition->generic_parameters.empty()) co_return true;
    const auto index = static_cast<std::size_t>(definition - program.records.data());
    bool incomplete{};
    if (const auto error = record_source_error(*definition, program, program.record_index, &state.record_proofs,
            substituted_members ? &incomplete : nullptr)) {
        diagnostics.error(error->location, error->message);
        if (key.arguments)
            diagnostics.note(key.arguments->location, "in instance '" + type_name(record_type(*definition)) + "'");
        prepared_records[key] = GenericExpansionState::RecordPreparation::Failed;
        co_return false;
    }
    if (incomplete) {
        program.records[index].complete = false;
        state.incomplete_instances[key] = program.evaluation_phase;
    }
    prepared_records.emplace(key, GenericExpansionState::RecordPreparation::Preparing);
    const auto errors = diagnostics.errors();
    FunctionDecl context;
    context.source_namespace = namespace_prefix(program.records[index].name);
    const auto location = program.records[index].location;
    if (location.file) context.source_unit = location.file->source_unit_at(location.line);
    // A reached record's expressions carry their lexical bindings. Do not let
    // the function that happened to request its layout shadow those bindings.
    auto* owner = key.identity ? lexical_function(program, key.identity->function_scope) : nullptr;
    const auto declarations = owner ? record_owner_declarations(state, *owner) : nullptr;
    ScopedGenericBindings bindings{state, declarations ? &declarations->bindings : nullptr};
    auto* caller = owner ? owner : &context;
    // Record requirements may query an alias-expanded local array type before
    // ordinary function rewriting reaches it. Prepare those exact lexical
    // types with their owner, retaining missing-context dependencies rather
    // than sending an unowned array to the target's layout service.
    if (owner) {
        co_await prepare_generic_local_types_async(*owner, program, diagnostics, state, mangling, *declarations, &program.records[index]);
    }
    const auto rewrite_attribute = [&](std::optional<std::size_t> member, std::size_t attribute) -> EvaluationTask<void> {
        if (state.resource_failed(program)) co_return;
        const auto& attributes = member ? program.records[index].members[*member].attributes
                                       : program.records[index].attributes;
        if (!attributes[attribute].expression_argument) co_return;
        auto value = clone_expr(*attributes[attribute].expression_argument);
        co_await rewrite_generic_expr_async(value, caller, program, diagnostics, state, mangling);
        auto& updated = member ? program.records[index].members[*member].attributes
                               : program.records[index].attributes;
        updated[attribute].expression_argument = std::shared_ptr<Expr>(std::move(value));
    };
    for (std::size_t attribute = 0; attribute < program.records[index].attributes.size(); ++attribute)
        co_await rewrite_attribute({}, attribute);
    for (std::size_t member = 0; member < program.records[index].members.size(); ++member) {
        if (state.resource_failed(program)) break;
        auto type = program.records[index].members[member].type;
        if (kind == EvaluationLayoutKind::Alignment)
            while (type && type->kind == Type::Kind::Array) type = type->element;
        if (kind == EvaluationLayoutKind::Complete || (type && type->kind == Type::Kind::Vector))
            co_await rewrite_generic_type_bounds_async(type, caller, program, diagnostics, state, mangling,
                program.records[index].members[member].location);
        if (kind == EvaluationLayoutKind::Complete) {
            auto width = std::move(program.records[index].members[member].bit_width);
            co_await rewrite_generic_expr_async(width, caller, program, diagnostics, state, mangling);
            program.records[index].members[member].bit_width = std::move(width);
        }
        for (std::size_t attribute = 0; attribute < program.records[index].members[member].attributes.size(); ++attribute)
            co_await rewrite_attribute(member, attribute);
    }
    const bool valid = !state.resource_failed(program) && diagnostics.errors() == errors;
    prepared_records[key] = valid ? GenericExpansionState::RecordPreparation::Prepared
                                        : GenericExpansionState::RecordPreparation::Failed;
    co_return valid;
}

bool prepare_generic_record(const NominalTypeKey& key, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling,
    EvaluationLayoutKind kind = EvaluationLayoutKind::Complete) {
    return prepare_generic_record_async(key, program, diagnostics, state, mangling, kind).run();
}

// An instance has the generic record's members and attributes with the
// arguments substituted for the parameters, followed by copies of the
// anonymous records and unions those members define.
std::vector<RecordDecl> make_record_instance(const Program& program, const RecordDecl& generic,
    const std::shared_ptr<const NominalArguments>& arguments, Diagnostics& diagnostics) {
    TypeSubstitutions types;
    types.diagnostics = &diagnostics;
    ValueSubstitutions values;
    for (std::size_t index = 0; index < generic.generic_parameters.size(); ++index) {
        const auto& parameter = generic.generic_parameters[index];
        if (parameter.value_type) values.emplace(name_key(parameter), arguments->items[index].value.get());
        else types.emplace(name_key(parameter), arguments->items[index].type);
    }
    if (generic.generic_tag_owner) {
        types.nominal = std::make_shared<NominalInstantiation>();
        types.nominal->owner = generic.generic_tag_owner;
        types.nominal->function_scope = generic.nominal_identity ? generic.nominal_identity->function_scope : nullptr;
        types.nominal->serialization = generic.name +
            canonical_nominal_arguments(*arguments, TypeSpelling::Identity);
        if (!generic.nominal_identity)
            types.nominal->spellings = owned_type_spellings(program,
                generic.generic_tag_owner, types.nominal->serialization,
                generic.name + canonical_nominal_arguments(*arguments));
    }
    std::vector<RecordDecl> result(1);
    auto& instance = result.front();
    instance.location = generic.location;
    instance.name = generic.name;
    instance.is_union = generic.is_union;
    instance.complete = generic.complete;
    instance.nominal_identity = generic.nominal_identity;
    instance.nominal_arguments = arguments;
    instance.attributes = clone_attributes(generic.attributes, types, values);
    for (const auto& member : generic.members)
        instance.members.push_back({member.location, member.name, clone_type(member.type, types, values),
            member.bit_width ? clone_expr(*member.bit_width, types, values) : nullptr,
            clone_attributes(member.attributes, types, values), member.fresh, member.embedded, member.name_location});
    if (types.nominal)
        for (auto index : program.record_index.owned(program, *generic.generic_tag_owner))
            result.push_back(instantiate_record(program.records[index], types, values));
    return result;
}

// Normalizes the arguments of a generic record or union use and creates
// the instance they select on first use, together with the instances its
// members name. Equal normalized arguments select the same instance.
EvaluationTask<bool> instantiate_record_use_async(TypePtr type, const FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling, SourceLocation location) {
    GenericResourceFrame resource_frame(state, program);
    if (state.resource_failed(program)) co_return false;
    const auto written = type->nominal_arguments;
    const NominalTypeKey generic_key{type->nominal_name, type->nominal_identity};
    const auto display = type_name(record_type(type->nominal_name, type->is_union));
    auto generic = program.record_index.declaration(program, generic_key);
    if (!generic || program.records[*generic].generic_parameters.empty()) {
        diagnostics.error(written->location, "record '" + type->nominal_name + "' is not generic");
        co_return false;
    }
    if (!written->normalized) {
        const auto parameters = program.records[*generic].generic_parameters;
        if (written->items.size() != parameters.size()) {
            diagnostics.error(written->location, "'" + display + "' takes " +
                std::to_string(parameters.size()) + " generic argument" + (parameters.size() == 1 ? "" : "s") +
                ", but " + std::to_string(written->items.size()) + (written->items.size() == 1 ? " was" : " were") +
                " given");
            co_return false;
        }
        const auto errors = diagnostics.errors();
        std::vector<Expr::GenericArgument> arguments(parameters.size());
        for (std::size_t index = 0; index < parameters.size(); ++index) {
            const auto& item = written->items[index];
            const bool value = parameters[index].value_type != nullptr;
            if (value ? !item.value : !item.type) {
                diagnostics.error(written->location, "generic " + std::string(value ? "value" : "type") +
                    " parameter '" + parameters[index].name + "' of '" + display + "' requires a " +
                    (value ? "value" : "type") + " argument");
                co_return false;
            }
            if (value) {
                arguments[index].value = clone_expr(*item.value);
                continue;
            }
            arguments[index].type = clone_type(item.type);
            co_await rewrite_generic_type_bounds_async(arguments[index].type, caller, program, diagnostics,
                state, mangling, location);
            if (diagnostics.errors() != errors || state.resource_failed(program) ||
                !normalize_generic_callable_abis(arguments[index].type, state, diagnostics, written->location))
                co_return false;
        }
        if (!(co_await normalize_generic_arguments_async(parameters, display, arguments, caller, program,
                diagnostics, written->location, state, mangling))) co_return false;
        auto normalized = std::make_shared<NominalArguments>();
        normalized->location = written->location;
        normalized->normalized = true;
        for (auto& argument : arguments) {
            NominalArguments::Argument item;
            item.type = std::move(argument.type);
            if (!item.type) {
                item.spelling = generic_argument_descriptor(argument, TypeSpelling::Identity).spelling;
                auto spelling = generic_argument_descriptor(argument, TypeSpelling::Mangling).spelling;
                if (item.spelling != spelling) item.mangling_spelling = std::move(spelling);
            }
            item.value = std::shared_ptr<const Expr>(std::move(argument.value));
            normalized->items.push_back(std::move(item));
        }
        type->nominal_arguments = std::move(normalized);
    }
    const auto key = type->nominal_key();
    generic = program.record_index.declaration(program, generic_key);
    const auto existing = program.record_index.declaration(program, key);
    if (existing && (program.records[*existing].complete || !program.records[*generic].complete)) co_return true;
    if (const auto prior = state.incomplete_instances.find(key);
        prior != state.incomplete_instances.end() && prior->second == program.evaluation_phase) co_return true;
    const auto& limits = program.evaluation_limits;
    if (state.depth >= limits.generic_depth ||
        (!existing && state.instances.size() + state.record_instances >= limits.generic_instances)) {
        ++program.evaluation_resource_errors;
        diagnostics.error(written->location,
            state.depth >= limits.generic_depth
                ? "generic instantiation budget exceeded: nesting depth limit " +
                      std::to_string(limits.generic_depth) + " (-fgeneric-depth-limit)"
                : "generic instantiation budget exceeded: instance limit " +
                      std::to_string(limits.generic_instances) + " (-fgeneric-instance-limit)");
        co_return false;
    }
    const auto errors = diagnostics.errors();
    auto records = make_record_instance(program, program.records[*generic], type->nominal_arguments, diagnostics);
    if (diagnostics.errors() != errors) co_return false;
    if (!existing) ++state.record_instances;
    std::vector<NominalTypeKey> keys;
    for (auto& record : records) {
        const auto record_key = record.nominal_key();
        keys.push_back(record_key);
        // Refresh the instance and its anonymous members in place after a publication.
        if (const auto previous = existing ? program.record_index.declaration(program, record_key) : std::nullopt) {
            program.records[*previous] = std::move(record);
            state.member_records.erase(record_key);
            state.required_records.erase(record_key);
            state.required_record_alignments.erase(record_key);
        } else {
            program.records.push_back(std::move(record));
        }
    }
    ++state.depth;
    struct RestoreDepth {
        unsigned& depth;
        ~RestoreDepth() { --depth; }
    } restore_depth{state.depth};
    for (const auto& record_key : keys)
        if (!(co_await prepare_generic_record_async(record_key, program, diagnostics, state, mangling,
                EvaluationLayoutKind::Complete, true))) co_return false;
    co_return true;
}

// The structural record checks compare normalized keys. First select the
// instances that the record's members name, and those that the records it
// contains by value name.
EvaluationTask<bool> instantiate_member_records_async(NominalTypeKey key, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    if ((key.identity && key.identity->generic_owner) || !state.member_records.insert(key).second) co_return true;
    const auto index = program.record_index.declaration(program, key);
    if (!index || !program.records[*index].generic_parameters.empty()) co_return true;
    const auto& record = program.records[*index];
    FunctionDecl context;
    context.source_namespace = namespace_prefix(record.name);
    if (record.location.file) context.source_unit = record.location.file->source_unit_at(record.location.line);
    const auto* owner = record.nominal_identity ? lexical_function(program, record.nominal_identity->function_scope)
                                                : nullptr;
    std::vector<std::pair<TypePtr, SourceLocation>> roots;
    for (const auto& member : record.members) roots.emplace_back(member.type, member.location);
    std::vector<NominalTypeKey> contained;
    for (const auto& [root, location] : roots) {
        std::vector<TypePtr> pending{root};
        std::unordered_set<const Type*> seen;
        while (!pending.empty()) {
            auto next = std::move(pending.back());
            pending.pop_back();
            if (!next || !seen.insert(next.get()).second) continue;
            if (next->kind == Type::Kind::Record && next->nominal_arguments &&
                !(co_await instantiate_record_use_async(next, owner ? owner : &context, program, diagnostics,
                    state, mangling, location))) co_return false;
            pending.push_back(next->pointee);
            pending.push_back(next->element);
            if (next->function) {
                pending.push_back(next->function->result);
                for (const auto& parameter : next->function->parameters) pending.push_back(parameter.type);
            }
        }
        auto type = root;
        while (type && (type->kind == Type::Kind::Array || type->kind == Type::Kind::Vector)) type = type->element;
        if (type && type->kind == Type::Kind::Record && !type->nominal_arguments) contained.push_back(type->nominal_key());
    }
    for (const auto& member_key : contained)
        if (!(co_await instantiate_member_records_async(member_key, program, diagnostics, state, mangling)))
            co_return false;
    co_return true;
}

} // namespace

EvaluationTask<bool> prepare_generic_layout_type_async(TypePtr type, EvaluationLayoutKind kind, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    if (kind == EvaluationLayoutKind::Alignment)
        while (type && type->kind == Type::Kind::Array) type = type->element;
    if (!type || type->kind == Type::Kind::Pointer || type->kind == Type::Kind::Function) co_return true;
    const auto errors = diagnostics.errors();
    if (kind == EvaluationLayoutKind::Complete || type->kind == Type::Kind::Vector)
        co_await rewrite_generic_type_bounds_async(type, nullptr, program, diagnostics, state, mangling);
    const bool ready = type->kind != Type::Kind::Record ||
        (co_await prepare_generic_record_async(type->nominal_key(), program, diagnostics, state, mangling, kind));
    co_return ready && diagnostics.errors() == errors;
}

std::string type_requirement_error(const TypeRequirement& requirement) {
    if (requirement.kind == TypeRequirement::Kind::GenericInterface)
        return "generic declarations of '" + requirement.name + "' have incompatible interfaces after substitution";
    return "typedef '" + requirement.name + "' redeclared with a different type";
}

namespace {

EvaluationTask<void> rewrite_required_type_async(const TypeRequirement& requirement, FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    const auto errors = diagnostics.errors();
    GenericResourceFrame resource_frame(state, program);
    if (state.resource_failed(program)) co_return;
    co_await rewrite_generic_type_bounds_async(requirement.type, caller, program, diagnostics, state, mangling, requirement.location);
    if (state.resource_failed(program)) co_return;
    const auto& type = requirement.type;
    if (requirement.kind == TypeRequirement::Kind::AlignedAlias && type &&
        diagnostics.enabled(Warning::AlignedTypedefSize) &&
        type->kind == Type::Kind::Record && type->alignment &&
        program.record_definition(type->nominal_key()) && program.evaluation_size_of) {
        auto record_type = clone_type(type);
        record_type->alignment = 0;
        clear_alignment_requests(*record_type);
        const auto record_size = co_await program.evaluation_size_of.async(record_type);
        const auto alias_size = co_await program.evaluation_size_of.async(type);
        if (record_size && alias_size && *alias_size > *record_size)
            diagnostics.warning(Warning::AlignedTypedefSize, requirement.location,
                "alignment of typedef '" + requirement.name + "' increases its size beyond the record's size; "
                "put [[aligned(...)]] after the record's tag to align the record");
    }
    if (requirement.compatible_with) {
        co_await rewrite_generic_type_bounds_async(requirement.compatible_with, caller, program, diagnostics, state, mangling, requirement.location);
        const bool compatible = caller && evaluation_only(*caller)
            ? compare_source_types(requirement.type, requirement.compatible_with) != TypeComparison::Different
            : same_type(requirement.type, requirement.compatible_with);
        if (diagnostics.errors() == errors && !compatible)
            diagnostics.error(requirement.location, type_requirement_error(requirement));
    }
}

void rewrite_required_type(const TypeRequirement& requirement, FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    rewrite_required_type_async(requirement, caller, program, diagnostics, state, mangling).run();
}

EvaluationTask<void> rewrite_generic_statement_async(
    Statement& statement, FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics,
    GenericExpansionState& state,
    std::string_view mangling) {
    GenericResourceFrame resource_frame(state, program);
    if (state.resource_failed(program)) co_return;
    const auto saved_locals = state.locals.size();
    const auto saved_local_types = state.local_types.size();
    const bool scoped = statement.kind == Statement::Kind::Compound ||
                        statement.kind == Statement::Kind::For;
    if (statement.kind == Statement::Kind::For && statement.first) {
        co_await rewrite_generic_statement_async(*statement.first, caller, program, diagnostics,
                                  state, mangling);
    }
    for (auto& child : statement.statements) {
        co_await rewrite_generic_statement_async(*child, caller, program, diagnostics,
                                  state, mangling);
    }
    if (statement.declaration) {
        co_await rewrite_generic_type_bounds_async(statement.declaration->type, caller, program,
            diagnostics, state, mangling, statement.declaration->location);
        state.locals.push_back(name_key(*statement.declaration));
        state.local_types.emplace_back(name_key(*statement.declaration),
                                       statement.declaration->type);
        for (auto& attribute : statement.declaration->attributes) {
            if (!attribute.expression_argument) continue;
            auto expression = clone_expr(*attribute.expression_argument);
            co_await rewrite_generic_expr_async(expression, caller, program, diagnostics, state, mangling);
            attribute.expression_argument = std::shared_ptr<Expr>(std::move(expression));
        }
        if (statement.declaration->dynamic_array_bound) {
            co_await rewrite_generic_expr_async(statement.declaration->dynamic_array_bound,
                                 caller, program, diagnostics, state, mangling);
            if (!state.resource_failed(program))
                co_await normalize_automatic_array_bound_async(*statement.declaration, caller, program,
                    diagnostics, state.local_types);
            state.local_types.back().second = statement.declaration->type;
            state.record_owners.erase(caller);
        }
        if (statement.declaration->initializer) {
            co_await rewrite_generic_expr_async(statement.declaration->initializer, caller,
                                 program, diagnostics, state, mangling);
            if (!statement.declaration->dynamic_array_bound)
                complete_listed_array(statement.declaration->type, statement.declaration->initializer.get(),
                                      caller, program, state);
        }
    }
    if (statement.expression) {
        co_await rewrite_generic_expr_async(statement.expression, caller, program, diagnostics,
                             state, mangling);
    }
    if (statement.kind == Statement::Kind::StaticAssert &&
        (!caller || !evaluation_only(*caller))) {
        program.static_assertions.push_back({statement.location,
            caller ? caller->source_namespace : std::string{},
            std::move(statement.expression), std::move(statement.assertion_message),
            caller ? caller->function_scope : nullptr, state.local_types});
        statement.kind = Statement::Kind::Empty;
    }
    if (statement.condition) {
        co_await rewrite_generic_expr_async(statement.condition, caller, program, diagnostics,
                             state, mangling);
    }
    for (auto& increment : statement.increments)
        co_await rewrite_generic_expr_async(increment, caller, program, diagnostics,
                             state, mangling);
    if (statement.first && statement.kind != Statement::Kind::For) {
        co_await rewrite_generic_statement_async(*statement.first, caller, program, diagnostics,
                                  state, mangling);
    }
    if (statement.second) {
        co_await rewrite_generic_statement_async(*statement.second, caller, program, diagnostics,
                                  state, mangling);
    }
    if (scoped) {
        state.locals.resize(saved_locals);
        state.local_types.resize(saved_local_types);
    }
}

} // namespace

EvaluationTask<void> rewrite_generic_function_async(FunctionDecl& function, Program& program,
                              Diagnostics& diagnostics,
                              GenericExpansionState& state,
                              std::string_view mangling) {
    GenericResourceFrame resource_frame(state, program);
    if (state.resource_failed(program)) co_return;
    if (!function.generic_parameters.empty() ||
        !state.rewritten_functions.insert(&function).second) co_return;
    const auto local_positions = [&] { return program.record_index.local(program, function.function_scope.get()); };
    std::vector<NominalTypeKey> local_records;
    for (const auto index : local_positions()) {
        const auto& record = program.records[index];
        if (record.generic_parameters.empty()) local_records.push_back(record.nominal_key());
    }
    for (const auto& key : local_records)
        if (!(co_await instantiate_member_records_async(key, program, diagnostics, state, mangling))) co_return;
    for (const auto index : local_positions()) {
        const auto& record = program.records[index];
        if (!record.generic_parameters.empty()) continue;
        if (const auto error = record_source_error(record, program, program.record_index, &state.record_proofs)) {
            diagnostics.error(error->location, error->message);
            co_return;
        }
    }
    const auto errors_before_bounds = diagnostics.errors();
    ScopedGenericBindings restore_bindings{state};
    auto header_binding_count = function.parameters.size();
    for (const auto& attribute : function.attributes)
        header_binding_count += attribute.variadic_bindings.size();
    // Every parsed local use carries its declaring identity. Expose those
    // declarations' types (never values) to required layout operands, even in
    // unused typedef constraints. This does not make later or unrelated
    // same-spelled declarations visible to an earlier use.
    const auto declarations = record_owner_declarations(state, function);
    static_cast<FunctionBindings&>(state) = declarations->bindings;
    // A local query must see the adjusted type of every parameter.
    co_await prepare_parameters_async(function.parameters, &function, program, diagnostics, state, mangling);
    // Typedef requirements can query earlier locals. Their alias-expanded
    // types are distinct graphs, so prepare those exact declaration types
    // before a required layout query can reach a context-free target service.
    co_await prepare_generic_local_types_async(function, program, diagnostics, state, mangling, *declarations);
    // Record bounds may query an earlier initializer-inferred local. Prepare
    // those lexical extents first, then records before ordinary expression
    // deduction can project their members. Invocation-private record views
    // have already been prepared and must not be written back to source.
    if (state.invocation_owner != &function) {
        for (std::size_t index = 0;; ++index) {
            const auto positions = local_positions();
            if (index == positions.size()) break;
            const auto key = program.records[positions[index]].nominal_key();
            (void)(co_await prepare_generic_record_async(key, program, diagnostics, state, mangling));
        }
    }
    co_await rewrite_generic_type_bounds_async(function.return_type, &function, program, diagnostics, state, mangling);
    for (const auto& requirement : function.required_types)
        co_await rewrite_required_type_async(requirement, &function, program, diagnostics, state, mangling);
    for (const auto& attribute : function.attributes)
        for (const auto& binding : attribute.variadic_bindings)
            co_await rewrite_generic_type_bounds_async(binding.type, &function, program, diagnostics, state, mangling, binding.location);
    state.locals.resize(header_binding_count);
    state.local_types.resize(header_binding_count);
    if (diagnostics.errors() != errors_before_bounds) {
        co_return;
    }
    // Resolve source-local bound queries before static cells leave the body;
    // lift before ordinary expression rewriting so generic pointer arguments
    // can still refer to the resulting static object identities.
    // Translation-only bodies have no emitted storage. Keep their declarations
    // for source validation and reached sandbox checks; lifting them would force
    // invocation-dependent initializers outside the expansion that owns them.
    state.record_owners.erase(&function);
    if (function.body && !state.expansion_evaluation && !evaluation_only(function)) {
        const auto first = program.objects.size();
        lift_static_locals(program, function);
        complete_listed_arrays(program, state, first);
    }
    // Function attributes contain required expressions too. Rewrite after
    // generic substitution, before evaluating alignment, and detach the shared
    // expression so declarations/instances cannot mutate one another's tree.
    for (auto& attribute : function.attributes) {
        if (!attribute.expression_argument) continue;
        auto expression = clone_expr(*attribute.expression_argument);
        co_await rewrite_generic_expr_async(expression, &function, program, diagnostics, state, mangling);
        attribute.expression_argument = std::shared_ptr<Expr>(std::move(expression));
    }
    if (function.body)
        co_await rewrite_generic_statement_async(*function.body, &function, program, diagnostics,
                                  state, mangling);
}

namespace {

void rewrite_generic_function(FunctionDecl& function, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    rewrite_generic_function_async(function, program, diagnostics, state, mangling).run();
}

std::unique_ptr<FunctionDecl> instantiate(
    const FunctionDecl& source, const std::vector<Expr::GenericArgument>& arguments,
    std::string internal_name, std::string instance_key, Program& program,
    Diagnostics& diagnostics, const GenericExpansionState& state) {
    if (source.generic_parameters.size() != arguments.size()) {
        diagnostics.error(source.location,
                          "generic argument count does not match '" + source.name + "'");
        return {};
    }
    const auto initial_errors = diagnostics.errors();
    TypeSubstitutions types;
    types.diagnostics = &diagnostics;
    if (source.generic_tag_owner) {
        types.nominal = std::make_shared<NominalInstantiation>();
        types.nominal->owner = source.generic_tag_owner;
        types.nominal->serialization = std::move(instance_key);
        // A global instance is one program-wide entity, so the types it owns
        // need no source-unit identity in mangling input.
        if (source.linkage == Linkage::Global) {
            const auto instance_spelling = [&](TypeSpelling mode) {
                std::string spelling = source.name + '<';
                const auto descriptors = generic_argument_descriptors(arguments, mode);
                for (std::size_t index = 0; index < descriptors.size(); ++index)
                    spelling += (index ? "," : "") + descriptors[index].spelling;
                return spelling + '>';
            };
            types.nominal->spellings = owned_type_spellings(program,
                source.generic_tag_owner, instance_spelling(TypeSpelling::Identity),
                instance_spelling(TypeSpelling::Mangling));
        }
        for (const auto& record : program.records)
            if (record.generic_tag_owner && record.nominal_identity &&
                record.nominal_identity->generic_owner == source.generic_tag_owner) {
                types.nominal->nested_owners.emplace(record.generic_tag_owner.get(),
                    std::make_shared<const GenericTagOwner>());
                keep_type_parameters(types, record);
            }
    }
    ValueSubstitutions values;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& parameter = source.generic_parameters[index];
        const auto& argument = arguments[index];
        if (!parameter.value_type) {
            if (!argument.type) {
                diagnostics.error(source.location,
                                  "generic type parameter '" + parameter.name +
                                      "' requires a type argument");
                return {};
            }
            types.emplace(name_key(parameter), argument.type);
        } else {
            if (!argument.value ||
                (argument.value->kind != Expr::Kind::Integer &&
                 argument.value->kind != Expr::Kind::Address &&
                 !(argument.value->type &&
                   argument.value->type->kind == Type::Kind::Builtin &&
                   argument.value->type->builtin == BuiltinType::Label &&
                   argument.value->kind == Expr::Kind::Name))) {
                diagnostics.error(source.location,
                                  "generic value parameter '" + parameter.name +
                                      "' requires a normalized constant argument");
                return {};
            }
            values.emplace(name_key(parameter), argument.value.get());
        }
    }

    auto result = std::make_unique<FunctionDecl>();
    if (types.nominal) result->function_scope = types.nominal->function_scope;
    result->location = source.location;
    result->name = std::move(internal_name);
    result->source_namespace = source.source_namespace;
    result->source_unit = source.source_unit;
    result->imports = source.imports;
    result->translation_context = source.translation_context;
    result->return_type = clone_type(source.return_type, types, values);
    for (const auto& requirement : source.required_types)
        result->required_types.push_back({clone_type(requirement.type, types, values),
            clone_type(requirement.compatible_with, types, values), requirement.location,
            requirement.source_namespace, requirement.name, requirement.kind});
    for (const auto& parameter : source.parameters) {
        result->parameters.push_back(
            {parameter.location, parameter.name, clone_type(parameter.type, types, values),
             parameter.mode, parameter.explicit_mode, parameter.location_name,
             clone_type(parameter.declared_array_type, types, values), parameter.binding});
    }
    for (const auto& attribute : source.attributes) {
        auto copy = attribute;
        for (auto& binding : copy.variadic_bindings)
            binding.type = clone_type(binding.type, types, values);
        if (attribute.expression_argument) {
            copy.expression_argument = std::shared_ptr<Expr>(
                clone_expr(*attribute.expression_argument, types, values));
        }
        result->attributes.push_back(std::move(copy));
    }
    // Concrete instances have a new entity name and templates disappear before
    // evaluation/lowering. Keep return contracts supplied by redeclarations.
    for (const auto name : {"noreturn", "returns_twice"}) {
        if (!result->attribute(name))
            if (const auto* attribute = function_entity_attribute(program, source, name))
                result->attributes.push_back(*attribute);
    }
    result->result_location = source.result_location;
    // Preserve each deferred declaration promise on the concrete instance.
    // Required-type preparation resolves these private graphs using the target
    // services; translation-only calls recheck context-dependent extents at
    // invocation as they do other retained type constraints.
    for (const auto& pair : state.pending_interfaces) {
        const auto* declaration = pair.left == &source ? pair.right : pair.right == &source ? pair.left : nullptr;
        if (!declaration) continue;
        TypeSubstitutions declaration_types;
        ValueSubstitutions declaration_values;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const auto key = name_key(declaration->generic_parameters[index]);
            if (arguments[index].type) declaration_types.emplace(key, arguments[index].type);
            else declaration_values.emplace(key, arguments[index].value.get());
        }
        // Parameter names do not affect callable identity. A bound's sizeof
        // operand or invocation-time meta use must name the selected definition's
        // corresponding cell, while all unrelated captured uses retain identity.
        std::vector<std::unique_ptr<Expr>> parameter_uses;
        for (std::size_t index = 0; index < declaration->parameters.size(); ++index) {
            const auto& parameter = result->parameters[index];
            auto use = std::make_unique<Expr>();
            use->kind = Expr::Kind::Name;
            use->text = parameter.name;
            use->location = parameter.location;
            auto context = std::make_shared<NameLookupContext>();
            context->kind = NameLookupContext::Kind::Local;
            context->value_binding = parameter.binding;
            use->name_context = std::move(context);
            declaration_values.emplace(name_key(declaration->parameters[index]), use.get());
            parameter_uses.push_back(std::move(use));
        }
        const auto require_interface = [&](TypePtr expected, TypePtr actual) {
            result->required_types.push_back({std::move(expected), std::move(actual), declaration->location,
                declaration->source_namespace, source.name, TypeRequirement::Kind::GenericInterface});
        };
        // The declaration's header definitions denote this instance's types.
        const auto declared = header_definitions(program, *declaration);
        const auto defined = header_definitions(program, source);
        if (types.nominal && !declared.empty()) {
            declaration_types.nominal = std::make_shared<NominalInstantiation>();
            declaration_types.nominal->owner = declaration->generic_tag_owner;
            for (std::size_t index = 0; index < std::min(declared.size(), defined.size()); ++index)
                declaration_types.nominal->identities.emplace(declared[index].key.identity.get(),
                    types.nominal->substitute(defined[index].key.identity));
        }
        require_interface(source_function_type(*declaration, declaration_types, declaration_values),
                          source_function_type(*result));
        for (std::size_t index = 0; index < std::min(declared.size(), defined.size()); ++index) {
            if (!declared[index].record || !defined[index].record) continue;
            const auto& members = declared[index].record->members;
            for (std::size_t at = 0; at < std::min(members.size(), defined[index].record->members.size()); ++at)
                require_interface(clone_type(members[at].type, declaration_types, declaration_values),
                                  clone_type(defined[index].record->members[at].type, types, values));
        }
        for (std::size_t index = 0; index < arguments.size(); ++index)
            if (source.generic_parameters[index].value_type)
                require_interface(clone_type(declaration->generic_parameters[index].value_type,
                                             declaration_types, declaration_values),
                                  clone_type(source.generic_parameters[index].value_type, types, values));
    }
    for (const auto& assertion : source.deferred_static_assertions) {
        result->deferred_static_assertions.push_back(
            {assertion.location, assertion.source_namespace,
             assertion.condition
                 ? clone_expr(*assertion.condition, types, values)
                 : std::unique_ptr<Expr>{},
             assertion.message});
    }
    if (source.body) result->body = clone_statement(*source.body, types, values);
    if (diagnostics.errors() != initial_errors) return {};
    result->linkage = source.linkage;
    result->variadic = source.variadic;
    result->inline_hint = source.inline_hint;
    if (types.nominal) {
        // Clone into temporary vectors: publication can reallocate the program
        // tables, and definitions may refer to each other in either direction.
        std::vector<RecordDecl> records;
        std::vector<EnumDecl> enumerations;
        for (const auto& record : program.records)
            if (record.nominal_identity && record.nominal_identity->generic_owner &&
                (record.nominal_identity->generic_owner == source.generic_tag_owner ||
                 types.nominal->nested_owners.contains(record.nominal_identity->generic_owner.get())))
                records.push_back(instantiate_record(record, types, values));
        for (const auto& enumeration : program.enumerations)
            if (enumeration.nominal_identity &&
                enumeration.nominal_identity->generic_owner == source.generic_tag_owner)
                enumerations.push_back(instantiate_enumeration(enumeration, types, values));
        if (diagnostics.errors() != initial_errors) return {};
        program.records.insert(program.records.end(),
            std::make_move_iterator(records.begin()), std::make_move_iterator(records.end()));
        program.enumerations.insert(program.enumerations.end(),
            std::make_move_iterator(enumerations.begin()), std::make_move_iterator(enumerations.end()));
    }
    return result;
}

// A query can precede normal preparation of an object or callable. Finish
// the original type before the evaluator takes a copy, so recursive uses
// encounter the declaration already being resolved.
EvaluationTask<void> prepare_query_name_async(const Expr& name, const FunctionDecl* caller,
    Program& program, Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    const auto key = name_key(name);
    TypePtr local;
    for (const auto& [candidate, binding] : state.bindings().local_types)
        if (candidate == key) { local = binding; break; }
    if (local) {
        co_await rewrite_generic_type_bounds_async(local, caller, program, diagnostics, state, mangling, name.location);
        if (!local->omits_bound() || !caller) co_return;
        const auto owner = record_owner_declarations(state, *caller);
        const auto found = owner->named.find(key);
        if (found == owner->named.end()) co_return;
        auto& declaration = *found->second;
        if (declaration.dynamic_array_bound) {
            co_await normalize_automatic_array_bound_async(declaration, caller, program, diagnostics,
                state.bindings().local_types);
            if (declaration.dynamic_array_bound) local->rare.edit().extent_owner = clone_expr(name);
            else local->lanes = declaration.type->lanes;
        } else if (declaration.initializer)
            complete_listed_array(local, declaration.initializer.get(), caller, program, state);
    } else if (const auto* object = resolve_object(program, caller, name)) {
        ScopedGenericBindings restore{state};
        FunctionDecl context;
        context.source_namespace = namespace_prefix(object->name);
        context.source_unit = object->source_unit;
        co_await rewrite_generic_type_bounds_async(object->type, &context, program, diagnostics,
            state, mangling, object->location);
    } else if (auto* function = resolve_function(program, caller, name,
                   [](const FunctionDecl& f) { return f.generic_parameters.empty(); })) {
        ScopedGenericBindings restore{state};
        collect_function_types(*function, state);
        co_await prepare_parameters_async(function->parameters, function, program, diagnostics, state, mangling);
        co_await rewrite_generic_type_bounds_async(function->return_type, function, program,
            diagnostics, state, mangling, function->location);
    }
}

} // namespace

EvaluationTask<void> rewrite_generic_expr_async(std::unique_ptr<Expr>& expression,
                          const FunctionDecl* caller, Program& program,
                          Diagnostics& diagnostics,
                          GenericExpansionState& state,
                          std::string_view mangling) {
    GenericResourceFrame resource_frame(state, program);
    if (!expression || state.resource_failed(program)) co_return;
    if (!state.resolving_queries.empty() && expression->kind == Expr::Kind::Name)
        co_await prepare_query_name_async(*expression, caller, program, diagnostics, state, mangling);
    co_await rewrite_generic_type_bounds_async(expression->type, caller, program, diagnostics, state, mangling, expression->location);
    if (expression->kind == Expr::Kind::Sizeof && expression->type && expression->type->rare->extent_owner) {
        expression->left = clone_expr(*expression->type->rare->extent_owner);
        expression->type.reset();
    }
    for (auto& argument : generic_arguments(*expression))
        co_await rewrite_generic_type_bounds_async(argument.type, caller, program, diagnostics, state, mangling, expression->location);
    if (expression->left) {
        co_await rewrite_generic_expr_async(expression->left, caller, program, diagnostics,
                             state, mangling);
    }
    const bool member = expression->kind == Expr::Kind::Binary &&
        (expression->text == "member" || expression->text == "pointer_member");
    if (expression->right && (!member || state.resolving_queries.empty())) {
        co_await rewrite_generic_expr_async(expression->right, caller, program, diagnostics,
                             state, mangling);
    }
    if (expression->third) {
        co_await rewrite_generic_expr_async(expression->third, caller, program, diagnostics,
                             state, mangling);
    }
    for (auto& argument : expression->arguments) {
        co_await rewrite_generic_expr_async(argument, caller, program, diagnostics,
                             state, mangling);
    }
    for (auto& argument : generic_arguments(*expression)) {
        if (argument.value) {
            co_await rewrite_generic_expr_async(argument.value, caller, program, diagnostics,
                                 state, mangling);
        }
    }
    for (auto& entry : expression->initializer_entries) {
        for (auto& designator : entry.designators)
            for (auto* bound : designator.bounds())
                if (*bound) co_await rewrite_generic_expr_async(*bound, caller, program, diagnostics, state, mangling);
        if (entry.value)
            co_await rewrite_generic_expr_async(entry.value, caller, program, diagnostics, state, mangling);
    }
    if (state.resource_failed(program)) co_return;
    if (member && expression->left && (caller != state.invocation_owner || !state.resolving_queries.empty())) {
        auto base = infer_generic_actual(*expression->left, caller, program, state, false);
        if (base && expression->text == "pointer_member" && base->kind == Type::Kind::Pointer) base = base->pointee;
        if (base && base->kind == Type::Kind::Record &&
            !(co_await prepare_generic_record_async(base->nominal_key(), program, diagnostics, state, mangling))) co_return;
    }
    if (state.rewrite_operator) state.rewrite_operator(expression, caller);
    const bool address_use = expression->kind == Expr::Kind::Name &&
        !expression->rare->generic_arguments.empty();
    auto* designator = address_use ? expression.get()
        : expression->kind == Expr::Kind::Call ? expression->left.get() : nullptr;
    if (!designator || designator->kind != Expr::Kind::Name) co_return;
    if (std::find(state.bindings().locals.begin(), state.bindings().locals.end(),
                  name_key(*designator)) != state.bindings().locals.end()) {
        if (!expression->rare->generic_arguments.empty())
            diagnostics.error(expression->location,
                "generic arguments applied to non-generic local value '" + designator->text + "'");
        co_return;
    }
    const auto name = designator->text;
    const auto candidates = function_candidates(program, caller, *designator);
    auto* declared_generic = candidates(
        [](const FunctionDecl& candidate) {
            return !candidate.generic_parameters.empty();
        });
    auto* generic = candidates(
        [](const FunctionDecl& candidate) {
            return !candidate.generic_parameters.empty() &&
                   candidate.body != nullptr;
        });
    if (!generic && !declared_generic &&
        expression->rare->generic_arguments.empty()) {
        if (auto* function = candidates(
                       [](const FunctionDecl& candidate) { return candidate.body != nullptr; })) {
            // An ordinary helper used by a generic constant may itself call
            // generics. Prepare its definition before any evaluator enters it,
            // regardless of declaration order. The visited set breaks cycles.
            co_await rewrite_generic_function_async(*function, program, diagnostics, state, mangling);
        }
        co_return;
    }
    // A query needs the substituted interface only. A definition with
    // instance-owned tags still needs the ordinary header instantiation.
    const bool signature_only = !state.resolving_queries.empty() && declared_generic &&
        (!generic || generic->header_types.empty());
    if (signature_only && !generic) generic = declared_generic;
    if (!generic) {
        diagnostics.error(
            expression->location,
            declared_generic
                ? "definition of generic function '" + name +
                      "' is not visible in this compilation group"
                : "generic arguments applied to non-generic function '" +
                      name + "'");
        co_return;
    }
    if (!expression->generic_visible_at_call) {
        diagnostics.error(expression->location,
                          "generic function '" + name +
                              "' must be declared before use");
        co_return;
    }
    std::vector<Expr::GenericArgument> arguments;
    for (const auto& source : expression->rare->generic_arguments) {
        Expr::GenericArgument argument;
        if (source.type) argument.type = clone_type(source.type);
        if (source.value) argument.value = clone_expr(*source.value);
        arguments.push_back(std::move(argument));
    }
    bool context_dependent{};
    const bool allow_deferred = caller && evaluation_only(*caller) && caller != state.invocation_owner;
    // An address application supplies its complete argument list; there are
    // no call operands from which to deduce missing type parameters. It uses
    // the same canonical type/value normalization and instance cache as calls.
    if (address_use) {
        for (auto& argument : arguments) {
            if (!argument.type) continue;
            argument.type = clone_type(argument.type);
            if (!normalize_generic_callable_abis(argument.type, state,
                                                 diagnostics, expression->location)) co_return;
            if (has_context_dependent_type_bound(argument.type)) context_dependent = true;
        }
    } else if (!deduce_generic_arguments(*generic, *expression, caller, program,
                                  state, arguments,
                                  diagnostics, allow_deferred ? &context_dependent : nullptr)) co_return;
    if (!(co_await normalize_generic_arguments_async(generic->generic_parameters, generic->name, arguments,
                                     caller, program, diagnostics, expression->location,
                                     state, mangling, allow_deferred ? &context_dependent : nullptr))) co_return;
    if (context_dependent || signature_only) {
        if (context_dependent && !allow_deferred) {
            diagnostics.error(expression->location, "generic application requires resolved fixed type bounds");
            co_return;
        }
        TypeSubstitutions types;
        ValueSubstitutions values;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const auto key = name_key(generic->generic_parameters[index]);
            if (arguments[index].type) types.emplace(key, arguments[index].type);
            else if (arguments[index].value) values.emplace(key, arguments[index].value.get());
        }
        auto signature = source_function_type(*generic, types, values);
        co_await rewrite_generic_type_bounds_async(signature, caller, program, diagnostics, state, mangling, expression->location);
        if (!normalize_generic_callable_abis(signature, state, diagnostics, expression->location)) co_return;
        designator->rare.edit().deferred_generic_signature = std::move(signature);
        co_return;
    }
    if (auto* rare = designator->rare.get()) rare->deferred_generic_signature.reset();
    expression->rare.edit().generic_arguments = std::move(arguments);
    // A user mangler controls external spelling, never semantic equivalence.
    std::string identity;
    const auto append_identity = [&](std::string_view text) {
        identity += std::to_string(text.size()) + ':' + std::string(text);
    };
    append_identity(generic->name);
    append_identity(generic->linkage == Linkage::Static ? generic->source_unit : "");
    for (const auto& argument : generic_argument_descriptors(expression->rare->generic_arguments,
                                                              TypeSpelling::Identity)) {
        identity += argument.kind == ManglingArgument::Kind::Type ? 'T' : 'V';
        append_identity(argument.spelling);
    }
    auto keys = generic_argument_keys(expression->rare->generic_arguments);
    const auto found = std::find_if(state.instances.begin(), state.instances.end(),
        [&](const GenericExpansionState::Instance& instance) {
            return instance.generic == generic && instance.arguments == keys;
        });
    std::string internal_name;
    if (found != state.instances.end()) {
        internal_name = found->name;
    } else {
        const auto& limits = program.evaluation_limits;
        if (state.depth >= limits.generic_depth ||
            state.instances.size() >= limits.generic_instances) {
            ++program.evaluation_resource_errors;
            diagnostics.error(expression->location,
                state.depth >= limits.generic_depth
                    ? "generic instantiation budget exceeded: nesting depth limit " +
                          std::to_string(limits.generic_depth) + " (-fgeneric-depth-limit)"
                    : "generic instantiation budget exceeded: instance limit " +
                          std::to_string(limits.generic_instances) + " (-fgeneric-instance-limit)");
            co_return;
        }
        internal_name = generic->name + "$G" +
                        std::to_string(stable_hash(identity));
        while (std::any_of(state.instances.begin(), state.instances.end(),
                          [&](const auto& instance) { return instance.name == internal_name; }))
            internal_name += '$';
        const auto first_record = program.records.size();
        const auto first_enumeration = program.enumerations.size();
        auto instance = instantiate(*generic, expression->rare->generic_arguments,
                                    internal_name, identity, program, diagnostics, state);
        if (!instance) co_return;
        std::string spelling = generic->name + "::<";
        for (const auto& argument : expression->rare->generic_arguments) {
            if (spelling.back() != '<') spelling += ", ";
            if (argument.type) spelling += type_name(argument.type);
            else spelling += generic_argument_descriptor(argument, TypeSpelling::Mangling).spelling;
        }
        instance->generic_instance = std::make_shared<FunctionDecl::GenericInstance>(
            designator->location, spelling + '>');
        instance->invocation_specialization = state.invocation_owner != nullptr ||
            (caller && evaluation_only(*caller));
        state.instances.push_back({generic, std::move(keys), internal_name});
        auto* concrete = instance.get();
        program.functions.push_back(std::move(instance));
        for (auto& assertion : concrete->deferred_static_assertions)
            program.static_assertions.push_back(std::move(assertion));
        concrete->deferred_static_assertions.clear();
        ++state.depth;
        struct RestoreDepth {
            unsigned& depth;
            ~RestoreDepth() { --depth; }
        } restore_depth{state.depth};
        // Publish the concrete function first so enum initializers may call
        // generics (including recursive references) through the normal table.
        if (!(co_await evaluate_enumerations_async(program, diagnostics, first_enumeration,
                [&](std::unique_ptr<Expr>& initializer) -> EvaluationTask<void> {
                    co_await rewrite_generic_expr_async(initializer, concrete, program, diagnostics, state, mangling);
                }))) co_return;
        for (auto index = first_record; index < program.records.size(); ++index) {
            const auto key = program.records[index].nominal_key();
            if (!(co_await prepare_generic_record_async(key, program, diagnostics, state, mangling))) co_return;
        }
        // Publish before walking the body so recursive identical instances
        // resolve to the in-progress function. Nested constant generic calls
        // can then be evaluated through the same visible definition table.
        if (concrete->body) {
            co_await rewrite_generic_function_async(*concrete, program, diagnostics, state, mangling);
        }
        // The mangling input spells the prepared signature, whose generic
        // record uses name their instances.
        if (concrete->linkage == Linkage::Global && !concrete->attribute("link_name")) {
            const auto link_name = generic_link_name(generic->name, *concrete,
                expression->rare->generic_arguments, state, diagnostics, mangling);
            if (!link_name) co_return;
            concrete->attributes.push_back(
                {"link_name", {'"' + *link_name + '"'}, concrete->location});
        }
    }
    if (!designator->rare->instance_label.empty()) {
        bool found_label = false;
        std::vector<const Statement*> pending;
        if (generic->body) pending.push_back(generic->body.get());
        while (!pending.empty() && !found_label) {
            const auto* statement = pending.back();
            pending.pop_back();
            found_label = statement->kind == Statement::Kind::Label &&
                statement->label_name == designator->rare->instance_label;
            if (statement->first) pending.push_back(statement->first.get());
            if (statement->second) pending.push_back(statement->second.get());
            for (const auto& child : statement->statements) pending.push_back(child.get());
        }
        if (!found_label) {
            diagnostics.error(expression->location, "generic function '" + name +
                "' has no label '" + designator->rare->instance_label + "'");
            co_return;
        }
        internal_name += "::" + std::exchange(designator->rare.edit().instance_label, {});
    }
    bind_exact_name(*designator, std::move(internal_name));
    expression->rare.edit().generic_arguments.clear();
}

namespace {

void rewrite_generic_expr(std::unique_ptr<Expr>& expression,
    const FunctionDecl* caller, Program& program, Diagnostics& diagnostics,
    GenericExpansionState& state, std::string_view mangling) {
    rewrite_generic_expr_async(expression, caller, program, diagnostics, state, mangling).run();
}

// Rewrites an object's type bounds and initializer once. An evaluator that
// reads a constant object before the object pass reaches it rewrites it
// first, as a call prepares its callee, so that every reader of the phase
// computes the value the object keeps.
EvaluationTask<bool> prepare_generic_object_async(ObjectDecl& object, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling) {
    if (const auto found = state.prepared_objects.find(&object); found != state.prepared_objects.end())
        co_return found->second;
    state.prepared_objects.emplace(&object, false);
    const auto errors = diagnostics.errors();
    auto* owner = object_lexical_function(program, object);
    ScopedGenericBindings restore_bindings{state};
    if (owner) collect_function_types(*owner, state);
    FunctionDecl type_context;
    type_context.source_namespace = namespace_prefix(object.name);
    type_context.source_unit = object.source_unit;
    co_await rewrite_generic_type_bounds_async(object.type, owner ? owner : &type_context,
        program, diagnostics, state, mangling, object.location);
    if (object.initializer) {
        FunctionDecl context;
        context.name = object.name;
        context.source_namespace = namespace_prefix(object.name);
        context.source_unit = object.source_unit;
        co_await rewrite_generic_expr_async(object.initializer, owner ? owner : &context, program,
                                            diagnostics, state, mangling);
    }
    state.prepared_objects[&object] = true;
    co_return diagnostics.errors() == errors;
}

// No pointer or parameter list distinguishes "typeof(f) g;" from an
// object declaration until the operand is typed. Keep the ordinary name
// index intact while resolving dependencies between such declarations.
bool classify_queried_declarations(Program& program, Diagnostics& diagnostics,
    GenericExpansionState& state, std::string_view mangling) {
    bool deferred = false;
    for (std::size_t i = 0; i < program.objects.size(); ++i) {
        auto& object = *program.objects[i];
        if (object.type->kind == Type::Kind::Typeof) {
            deferred = true;
            FunctionDecl context;
            context.source_namespace = namespace_prefix(object.name);
            context.source_unit = object.source_unit;
            rewrite_generic_type_bounds_async(object.type, &context, program, diagnostics,
                state, mangling, object.location).run();
            if (diagnostics.errors()) return false;
        }
        if (object.type->kind != Type::Kind::Function) continue;
        deferred = true;
        if (object.initializer) {
            diagnostics.error(object.initializer->location, "a function declaration cannot have an initializer");
            return false;
        }
        auto function = std::make_unique<FunctionDecl>();
        function->location = object.location;
        function->name_location = object.name_location;
        function->name = object.name;
        function->source_namespace = namespace_prefix(object.name);
        function->source_unit = object.source_unit;
        function->binding = object.binding;
        function->fresh = object.fresh;
        function->linkage = object.linkage;
        function->attributes = std::move(object.attributes);
        function->return_type = object.type->function->result;
        apply_function_signature(*function, *object.type->function);
        program.functions.push_back(std::move(function));
    }
    if (deferred) {
        if (std::erase_if(program.objects, [](const auto& object) { return object->type->kind == Type::Kind::Function; }))
            program.object_index = {};
        check_ordinary_names(program, diagnostics);
    }
    return !diagnostics.errors();
}

} // namespace

bool expand_generics(Program& program, Diagnostics& diagnostics,
                     std::string_view mangling,
                     const GenericPointerResolver& pointer_resolver,
                     const GenericAbiCanonicalizer& canonical_abi) {
    EvaluationPhase phase{program};
    GenericExpansionState state;
    state.pointer_resolver = pointer_resolver;
    state.canonical_abi = canonical_abi;
    if (!validate_generic_redeclarations(program, state, diagnostics) ||
        !validate_generic_record_redeclarations(program, diagnostics))
        return false;
    if (!install_operator_bindings(program, diagnostics, state)) return false;
    auto previous_prepare = std::move(program.evaluation_prepare_type);
    struct RestorePreparation {
        Program& program;
        decltype(Program::evaluation_prepare_type) previous;
        decltype(Program::evaluation_prepare_object) previous_object;
        ~RestorePreparation() {
            program.evaluation_prepare_type = std::move(previous);
            program.evaluation_prepare_object = std::move(previous_object);
        }
    } restore_preparation{program, std::move(previous_prepare), std::move(program.evaluation_prepare_object)};
    program.evaluation_prepare_type = [&](const TypePtr& type, EvaluationLayoutKind kind) -> EvaluationTask<bool> {
        co_return co_await prepare_generic_layout_type_async(type, kind, program, diagnostics, state, mangling);
    };
    program.evaluation_prepare_object = [&](ObjectDecl& object) -> EvaluationTask<bool> {
        co_return co_await prepare_generic_object_async(object, program, diagnostics, state, mangling);
    };
    if (!evaluate_enumerations(program, diagnostics, 0,
            [&](std::unique_ptr<Expr>& initializer) -> EvaluationTask<void> {
                co_await rewrite_generic_expr_async(initializer, nullptr, program, diagnostics, state, mangling);
            })) return false;
    materialize_enumerators(program, diagnostics);
    complete_listed_arrays(program, state, 0);
    if (!classify_queried_declarations(program, diagnostics, state, mangling)) return false;
    for (const auto& requirement : program.required_types) {
        FunctionDecl context;
        context.source_namespace = requirement.source_namespace;
        rewrite_required_type(requirement, &context, program, diagnostics, state, mangling);
    }
    for (std::size_t index = 0; index < program.records.size(); ++index) {
        const auto key = program.records[index].nominal_key();
        if (!prepare_generic_record(key, program, diagnostics, state, mangling)) return false;
    }
    for (std::size_t index = 0; index < program.functions.size(); ++index) {
        auto* function = program.functions[index].get();
        if (!function->generic_parameters.empty()) continue;
        rewrite_generic_function(*function, program, diagnostics, state, mangling);
    }
    for (std::size_t index = 0; index < program.objects.size(); ++index)
        (void)prepare_generic_object_async(*program.objects[index], program, diagnostics, state, mangling).run();
    // Assertions are required expressions too. Instantiating one can append
    // assertions from the substituted body, so drain the growing list before
    // removing generic definitions. Do not hold a vector element reference
    // across a rewrite that may reallocate that same list.
    for (std::size_t index = 0; index < program.static_assertions.size(); ++index) {
        FunctionDecl context;
        context.source_namespace = program.static_assertions[index].source_namespace;
        const auto location = program.static_assertions[index].location;
        if (location.file)
            context.source_unit = location.file->source_unit_at(location.line);
        auto* owner = assertion_lexical_function(program, program.static_assertions[index]);
        auto saved_locals = std::move(state.locals);
        auto saved_types = std::move(state.local_types);
        state.locals.clear();
        state.local_types = program.static_assertions[index].local_types;
        for (const auto& [name, type] : state.local_types) state.locals.push_back(name);
        auto condition = std::move(program.static_assertions[index].condition);
        rewrite_generic_expr(condition, owner ? owner : &context, program, diagnostics, state, mangling);
        program.static_assertions[index].condition = std::move(condition);
        state.locals = std::move(saved_locals);
        state.local_types = std::move(saved_types);
    }
    for (std::size_t index = 0; index < program.eval_items.size(); ++index) {
        FunctionDecl context;
        context.source_namespace = program.eval_items[index].source_namespace;
        const auto location = program.eval_items[index].location;
        if (location.file) context.source_unit = location.file->source_unit_at(location.line);
        auto saved_locals = std::move(state.locals);
        auto saved_types = std::move(state.local_types);
        state.locals.clear();
        state.local_types.clear();
        auto expression = std::move(program.eval_items[index].expression);
        rewrite_generic_expr(expression, &context, program, diagnostics, state, mangling);
        program.eval_items[index].expression = std::move(expression);
        state.locals = std::move(saved_locals);
        state.local_types = std::move(saved_types);
    }
    program.functions.erase(
        std::remove_if(program.functions.begin(), program.functions.end(),
                       [](const auto& function) {
                           return !function->generic_parameters.empty();
                       }),
        program.functions.end());
    program.function_index = {};
    std::erase_if(program.records, [](const auto& record) {
        return (record.nominal_identity && record.nominal_identity->generic_owner) ||
            !record.generic_parameters.empty();
    });
    program.record_index = {};
    std::erase_if(program.enumerations, [](const auto& enumeration) {
        return enumeration.nominal_identity && enumeration.nominal_identity->generic_owner;
    });
    program.enumerator_index = {};
    return diagnostics.errors() == 0;
}

namespace {

EvaluationTask<void> prepare_generic_inferred_array_async(VariableDecl& declaration, const FunctionDecl& caller,
    Program& program, Diagnostics& diagnostics, const GenericExpansionState& state) {
    // Definition preparation is context-free even when requested by an active
    // expansion. Invocation-owned declarations were prepared by the evaluator.
    if (state.invocation_owner == &caller) co_return;
    const auto errors = diagnostics.errors();
    (void)(co_await prepare_inferred_array_async(declaration, program, state.bindings().local_types,
        [&](const Expr& source, std::span<const std::pair<NameKey, TypePtr>> types,
            const TypePtr&) -> EvaluationTask<SourceConstantProbe> {
            const auto proof = co_await evaluate_target_integer_requirement_async(program, source, diagnostics,
                program.evaluation_size_of, program.evaluation_align_of, caller.source_namespace,
                &caller, types, EvaluationIntegerContext::StagedDefinition);
            SourceConstantProbe result;
            result.needs_invocation_context = proof.status == EvaluationIntegerResult::Status::ContextUnavailable;
            if (proof.value && !integer_negative(proof.value->value,
                    evaluation_integer_type(builtin_type(proof.value->type), program.address_bits)) &&
                fits_unsigned(proof.value->value, program.address_bits)) result.value = proof.value;
            co_return result;
        }, [&](SourceLocation at, std::string message) {
            if (diagnostics.errors() == errors) diagnostics.error(at, message);
        }, false));
}

EvaluationTask<bool> normalize_generic_label_async(std::unique_ptr<Expr>& value,
                             const FunctionDecl* caller, Program& program,
                             Diagnostics& diagnostics) {
    const Expr* root = value.get();
    while (root->kind == Expr::Kind::Parenthesized && root->left) root = root->left.get();
    if (root->kind == Expr::Kind::Name) {
        // Keep the direct-name visibility diagnostics; compound expressions
        // use the same resolver through ordinary typed evaluation below.
        std::string error;
        auto address = resolve_label_constant(*root, caller, program, &error);
        if (!address) {
            diagnostics.error(root->location, error);
            co_return false;
        }
        if (const auto* invalid = label_address_error(*address)) {
            diagnostics.error(root->location, invalid);
            co_return false;
        }
        value = label_constant_expression(std::move(address), value->location);
        co_return true;
    }
    Evaluator evaluator(program, diagnostics, caller);
    auto result = co_await evaluator.required_label_async(*value);
    if (!result) {
        evaluator.diagnose(value->location);
        co_return false;
    }
    value = std::move(result);
    co_return true;
}

EvaluationTask<bool> normalize_generic_arguments_async(std::span<const GenericParameter> parameters,
                                 std::string_view name,
                                 std::vector<Expr::GenericArgument>& arguments,
                                 const FunctionDecl* caller, Program& program,
                                 Diagnostics& diagnostics, SourceLocation location,
                                 GenericExpansionState& state, std::string_view mangling,
                                 bool* context_dependent) {
    if (arguments.size() != parameters.size()) {
        diagnostics.error(location, "generic argument count does not match '" + std::string(name) + "'");
        co_return false;
    }
    TypeSubstitutions types;
    ValueSubstitutions values;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& parameter = parameters[index];
        auto& argument = arguments[index];
        if (!parameter.value_type) {
            if (argument.type) {
                types.emplace(name_key(parameter), argument.type);
                continue;
            }
            diagnostics.error(location, "generic type parameter '" + parameter.name +
                                        "' requires a type argument");
            co_return false;
        }
        if (!argument.value) {
            diagnostics.error(location, "generic value parameter '" + parameter.name +
                                        "' requires a value argument");
            co_return false;
        }
        const auto value_type = clone_type(parameter.value_type, types, values);
        const auto errors = diagnostics.errors();
        co_await rewrite_generic_type_bounds_async(value_type, caller, program, diagnostics, state, mangling, location);
        if (diagnostics.errors() != errors || state.resource_failed(program)) co_return false;
        // Preparation reached from a layout/enum dependency is still charged
        // to its active evaluator. Definition ownership controls capabilities,
        // not whether the nested proof can reset work or start another pump.
        if (context_dependent || state.invocation_owner || program.evaluation_generic_value) {
            if (value_type->kind == Type::Kind::Pointer) {
                if (!state.pointer_resolver) {
                    diagnostics.error(location, "pointer-valued generic argument normalization is not implemented yet");
                    co_return false;
                }
                lift_pointer_argument_strings(program, argument.value, caller);
            }
            const auto context = context_dependent ? EvaluationIntegerContext::StagedDefinition
                : state.invocation_owner ? EvaluationIntegerContext::CallerInvocation
                                         : EvaluationIntegerContext::Definition;
            EvaluationGenericValueResult result;
            if (program.evaluation_generic_value) {
                const auto query = program.evaluation_generic_value;
                result = co_await query.async(*argument.value, value_type, diagnostics, caller, state.bindings().local_types, context);
            } else {
                Evaluator evaluator(program, diagnostics, caller);
                result = co_await evaluator.generic_value_requirement_async(*argument.value, value_type,
                    diagnostics, caller, state.bindings().local_types, context);
            }
            if (result.status == EvaluationGenericValueResult::Status::ContextUnavailable && context_dependent) {
                *context_dependent = true;
                // This private substitution supplies the parameter's type to
                // provisional signatures (e.g. sizeof a narrow value parameter).
                // The original argument stays untouched and is range-checked
                // again before a concrete invocation can be instantiated.
                auto converted = std::make_unique<Expr>();
                converted->kind = Expr::Kind::Cast;
                converted->location = argument.value->location;
                converted->type = value_type;
                converted->left = std::move(argument.value);
                argument.value = std::move(converted);
            } else if (result.status == EvaluationGenericValueResult::Status::Value) {
                argument.value = std::move(result.value);
            } else co_return false;
            values.emplace(name_key(parameter), argument.value.get());
            continue;
        }
        if (value_type->kind == Type::Kind::Pointer && state.pointer_resolver) {
            lift_pointer_argument_strings(program, argument.value, caller);
            if (!(co_await state.pointer_resolver.async(argument.value, value_type, caller,
                                         state.bindings().locals))) co_return false;
            values.emplace(name_key(parameter), argument.value.get());
            continue;
        }
        if (value_type->kind == Type::Kind::Builtin &&
            value_type->builtin == BuiltinType::Label) {
            if (!(co_await normalize_generic_label_async(argument.value, caller, program,
                                         diagnostics))) co_return false;
            values.emplace(name_key(parameter), argument.value.get());
            continue;
        }
        if (!is_integer(value_type)) {
            diagnostics.error(location,
                value_type->kind == Type::Kind::Pointer
                    ? "pointer-valued generic argument normalization is not implemented yet"
                    : "generic value parameter requires an integer, enumeration, bool, label, or pointer type");
            co_return false;
        }
        if (!(co_await rewrite_required_integer_async(argument.value, caller, program, diagnostics,
                                      value_type))) co_return false;
        values.emplace(name_key(parameter), argument.value.get());
    }
    co_return true;
}

} // namespace

} // namespace cross
