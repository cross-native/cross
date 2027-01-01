// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/builtin_registry.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

bool is_void_type(const TypePtr& type) {
    return type && type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Void;
}

bool incompatible_records(const TypePtr& left, const TypePtr& right) {
    // Value copying ignores top-level value qualifiers, not nominal identity.
    if (!left || !right || left->kind == Type::Kind::Generic || right->kind == Type::Kind::Generic)
        return false;
    if (left->kind != Type::Kind::Record && right->kind != Type::Kind::Record) return false;
    return left->kind != right->kind || left->is_union != right->is_union ||
        left->nominal_key() != right->nominal_key();
}

std::optional<SourceExpressionIssue> source_offsetof_error(const Expr& node, const Program& program,
                                                          std::vector<OffsetofStep>* steps) {
    auto type = node.type;
    if (!type || type->kind == Type::Kind::Generic) return {};
    if (type->kind != Type::Kind::Record || !program.record_definition(type->nominal_key()))
        return SourceExpressionIssue{node.location, "$::offsetof requires a complete record type"};
    for (const auto& designator : node.initializer_entries.front().designators) {
        if (!type || type->kind == Type::Kind::Generic) return {};
        OffsetofStep step{&designator, type, {}, nullptr};
        if (designator.kind == Expr::InitializerDesignator::Kind::Index) {
            if (type->kind != Type::Kind::Array)
                return SourceExpressionIssue{designator.location, "$::offsetof index requires an array member"};
            type = type->element;
        } else {
            step.record = type->kind == Type::Kind::Record
                ? program.record_definition(type->nominal_key()) : nullptr;
            if (!step.record)
                return SourceExpressionIssue{designator.location, "$::offsetof member designator requires a record"};
            const auto lookup = find_record_member(program, *step.record, designator.member_name());
            if (lookup.ambiguous)
                return SourceExpressionIssue{designator.location, "member '" + designator.member +
                    "' is ambiguous: embedded members at the same depth both have it"};
            if (!lookup.member())
                return SourceExpressionIssue{designator.location,
                    "record has no member named '" + designator.member + "'"};
            if (lookup.member()->bit_width)
                return SourceExpressionIssue{designator.location, "$::offsetof cannot be applied to a bit-field"};
            // A promoted member contributes one step per embedded member.
            for (std::size_t at = 0; at < lookup.members.size(); ++at) {
                step.member = lookup.members[at];
                if (at) {
                    step.owner = type;
                    step.record = lookup.owners[at];
                }
                type = step.member->type;
                if (steps && at + 1 < lookup.members.size()) steps->push_back(step);
            }
        }
        if (steps) steps->push_back(std::move(step));
    }
    return {};
}

SourceExpressionUse source_left_use(const Expr& node, SourceExpressionUse inherited) {
    if (node.kind == Expr::Kind::Parenthesized) return inherited;
    if (node.kind == Expr::Kind::Sizeof || node.kind == Expr::Kind::Alignof ||
        (node.kind == Expr::Kind::Unary && node.text == "&") ||
        (node.kind == Expr::Kind::Assign && node.text == "=") ||
        (node.kind == Expr::Kind::Binary && node.text == "member"))
        return SourceExpressionUse::Designator;
    return SourceExpressionUse::Value;
}

// Source completeness for operations that scale by an object's size. Retained
// bounds and invocation-dependent extents are promises, not invented strides;
// independent invalid element types still reject before that promise resolves.
bool source_scaled_object_type(const TypePtr& object, const Program& program) {
    if (!object || object->kind == Type::Kind::Generic) return true;
    if (invalid_layout_query_type(object, program, true)) return false;
    for (auto array = object; array && array->kind == Type::Kind::Array; array = array->element)
        if (array->lanes == 0 && !array->array_bound &&
            array->array_extent_dependency != Type::ArrayExtentDependency::ExpansionContext) return false;
    return true;
}

namespace {

// Parts of a callable interface that an adapter can bridge for a named function.
enum CallableInterfacePart : unsigned {
    CallableAbi = 1U << 0,
    CallableEndpoints = 1U << 1,
    CallableResultLocation = 1U << 2,
    CallableClobbers = 1U << 3,
    CallableCleanup = 1U << 4,
    CallableInterface = (1U << 5) - 1,
};

void adopt_callable_interface(FunctionType& target, const FunctionType& source, unsigned parts) {
    if (parts & CallableAbi) target.abi = source.abi;
    if (parts & CallableEndpoints)
        for (std::size_t index = 0; index < target.parameters.size(); ++index)
            target.parameters[index].location_name = source.parameters[index].location_name;
    if (parts & CallableResultLocation) target.result_location = source.result_location;
    if (parts & CallableClobbers) target.clobbers = source.clobbers;
    if (parts & CallableCleanup) target.stack_cleanup = source.stack_cleanup;
}

} // namespace

// The interface parts in which two function types differ, or zero when their
// results, parameter types, modes, or variadic forms differ as well.
unsigned callable_interface_differences(const TypePtr& source, const TypePtr& destination) {
    if (!source->function || !destination->function ||
        source->function->parameters.size() != destination->function->parameters.size())
        return 0;
    const auto agrees_with = [&](unsigned parts) {
        auto adapted = clone_type(source);
        adopt_callable_interface(*adapted->function, *destination->function, parts);
        return compare_source_types(adapted, destination) != TypeComparison::Different;
    };
    if (!agrees_with(CallableInterface)) return 0;
    unsigned differences = 0;
    for (unsigned part = 1; part < CallableInterface; part <<= 1)
        if (!agrees_with(CallableInterface & ~part)) differences |= part;
    return differences;
}

namespace {

// One message per combination of differing parts: the prefix followed by a
// list such as "ABI and result location".
std::array<std::string, CallableInterface + 1> callable_interface_messages(std::string_view prefix) {
    constexpr std::array<std::string_view, 5> names{
        "ABI", "parameter endpoints", "result location", "clobbers", "stack cleanup"};
    std::array<std::string, CallableInterface + 1> result;
    for (unsigned mask = 1; mask <= CallableInterface; ++mask) {
        std::vector<std::string_view> parts;
        for (unsigned bit = 0; bit < names.size(); ++bit)
            if (mask & (1U << bit)) parts.push_back(names[bit]);
        auto& text = result[mask];
        text = prefix;
        for (std::size_t index = 0; index < parts.size(); ++index) {
            if (index != 0)
                text += index + 1 < parts.size() ? ", " : parts.size() > 2 ? ", and " : " and ";
            text += parts[index];
        }
    }
    return result;
}

// Only a named function can be adapted; a held value keeps its interface.
const char* callable_value_conversion_error(unsigned differences) {
    static const auto messages =
        callable_interface_messages("a function-pointer value cannot change its callable ");
    return messages[differences & CallableInterface].c_str();
}

} // namespace

// A conditional chooses no adapter, so its arms must share one interface.
const char* conditional_callable_error(unsigned differences) {
    static const auto messages =
        callable_interface_messages("conditional function-pointer operands differ in their callable ");
    return messages[differences & CallableInterface].c_str();
}

const char* source_value_error(const TypePtr& type) {
    return is_void_type(type) ? "void expression cannot supply a value" : nullptr;
}

// C's rule, also C++'s, Go's, and Rust's: an implicit conversion between a
// pointer and an integer requires a cast; the callers accept a null pointer
// constant. A label converts implicitly only to a label or to bool.
std::optional<std::string> implicit_address_conversion_error(const TypePtr& source,
                                                             const TypePtr& destination) {
    if (!source || !destination) return std::nullopt;
    const auto pointer = [](const TypePtr& type) { return type->kind == Type::Kind::Pointer; };
    const auto boolean = [](const TypePtr& type) {
        return type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Bool;
    };
    const auto value = [](const TypePtr& type) { return is_scalar(type) || is_vector(type); };
    const bool label = is_label_type(source) != is_label_type(destination) &&
        value(source) && value(destination) && !(is_label_type(source) && boolean(destination));
    const bool address = (pointer(source) && is_integer(destination) && !boolean(destination)) ||
        (is_integer(source) && pointer(destination));
    if (!label && !address) return std::nullopt;
    const auto operand = [&](const TypePtr& type) {
        if (is_label_type(type)) return std::string("label");
        return (pointer(type) ? "pointer '" : is_integer(type) ? "integer '" : "'") + type_name(type) + "'";
    };
    return "implicit conversion from " + operand(source) + " to " + operand(destination) +
        (is_integer(source) || is_integer(destination) ? " requires an explicit cast" : " is not allowed");
}

namespace {

// Target-independent constraints only. Integer/address representation and
// cross-address-space conversions remain owned by the resolved target. This
// check must not execute a source value, including in an untaken helper branch.
const char* conversion_constraint_error(const TypePtr& source, const TypePtr& destination,
                                        SourceConversion conversion, bool direct_function,
                                        const Program* program) {
    if (!source || !destination || source->kind == Type::Kind::Generic ||
        destination->kind == Type::Kind::Generic) return nullptr;
    // A void expression may forward no result, but never becomes a scalar,
    // pointer or aggregate value merely because execution is skipped.
    if (!is_void_type(destination))
        if (const auto* reason = source_value_error(source)) return reason;
    if (is_meta_type(source) ||
        is_meta_type(destination) || source->kind == Type::Kind::Record ||
        destination->kind == Type::Kind::Record || is_label_type(source) ||
        is_label_type(destination)) return nullptr;
    const bool source_pointer = source->kind == Type::Kind::Pointer;
    const bool destination_pointer = destination->kind == Type::Kind::Pointer;
    if (program)
        if (const auto embedded = embedded_pointer_conversion(*program, source, destination,
                conversion == SourceConversion::Explicit))
            return embedded->path.ambiguous
                ? "pointer conversion to an embedded member's type is ambiguous"
                : embedded_conversion_qualifier_error(*embedded, source, destination);
    if ((source_pointer && is_floating(destination)) ||
        (destination_pointer && is_floating(source)))
        return conversion == SourceConversion::Explicit
            ? "explicit cast cannot convert between a pointer and a non-integer type"
            : "conversion cannot convert between a pointer and a floating type";
    // ABI spellings have been canonicalized by the resolved model. An existing
    // pointer value must keep its complete stable interface. A known
    // non-variadic function designator can instead use an adapter when only
    // its interface differs; no adapter is inferred for an indirect value.
    // An explicit cast reinterprets any function pointer as another.
    if (source_pointer && destination_pointer && source->pointee && destination->pointee &&
        source->pointee->kind == Type::Kind::Function &&
        destination->pointee->kind == Type::Kind::Function) {
        if (conversion == SourceConversion::Explicit ||
            compare_pointee(source->pointee, destination->pointee) != PointeeCompatibility::Incompatible) return nullptr;
        const bool variadic = source->pointee->function && source->pointee->function->variadic;
        if (const auto differences = callable_interface_differences(source->pointee, destination->pointee);
            differences && !(direct_function && variadic))
            return direct_function ? nullptr : callable_value_conversion_error(differences);
        return conversion == SourceConversion::Explicit
            ? "explicit pointer conversion discards qualifiers or uses incompatible pointee types"
            : "implicit pointer conversion discards qualifiers or uses incompatible pointee types";
    }
    // An explicit cast converts between any object pointer types, but function
    // and object pointers remain distinct: no registered ABI currently defines
    // a bridge between them.
    const bool function_object_cast = source_pointer && destination_pointer &&
        source->pointee && destination->pointee &&
        ((source->pointee->kind == Type::Kind::Function) !=
         (destination->pointee->kind == Type::Kind::Function));
    if (conversion == SourceConversion::Explicit && function_object_cast)
        return "explicit cast cannot convert between a function pointer and an object pointer";
    if (source_pointer && destination_pointer &&
        (model_address_space(source->address_space) || model_address_space(destination->address_space)) &&
        !address_space_convertible(source->address_space, destination->address_space,
                                  conversion == SourceConversion::Explicit))
        return "implicit pointer conversion changes address space";
    if (source_pointer && destination_pointer && conversion == SourceConversion::Implicit &&
        compare_pointee(source->pointee, destination->pointee) == PointeeCompatibility::Incompatible)
        return "implicit pointer conversion discards qualifiers or uses incompatible pointee types";
    if (is_vector(destination)) {
        if (is_vector(source) && (source->scalable != destination->scalable ||
            (source->lanes && destination->lanes && source->lanes != destination->lanes)))
            return "vector conversion requires matching lane counts and scalability";
        const auto element = is_vector(source) ? source->element : source;
        if (element && element->kind != Type::Kind::Generic &&
            !is_integer(element) && !is_floating(element))
            return "vector conversion requires numeric scalar or vector operands";
    } else if (is_vector(source)) {
        return "vector value cannot convert to a non-vector type";
    }
    return nullptr;
}

} // namespace

// A caller that may convert a null pointer constant proves it when this
// reports an error (see null_pointer_operand).
std::optional<std::string> source_conversion_error(const TypePtr& source, const TypePtr& destination,
                                                   SourceConversion conversion,
                                                   bool direct_function, const Program* program) {
    if (conversion == SourceConversion::Implicit)
        if (auto reason = implicit_address_conversion_error(source, destination)) return reason;
    if (const auto* reason = conversion_constraint_error(source, destination, conversion, direct_function, program))
        return reason;
    return std::nullopt;
}

// Compiler intrinsics and machine instructions are called; they have no
// address, unlike the compiler's named constants.
bool builtin_operation_name(std::string_view name) {
    const auto* core = find_core_expression_builtin(name);
    return core ? core->kind == CoreBuiltinKind::Intrinsic : is_machine_builtin_name(name);
}

std::string builtin_value_error(std::string_view name) {
    return "built-in '" + std::string(name) + "' has no address; it can only be called";
}

// The first built-in operation that `node` names without calling it.
const Expr* uncalled_builtin(const Expr& node, bool callee) {
    if (node.kind == Expr::Kind::Name)
        return !callee && builtin_operation_name(node.text) ? &node : nullptr;
    const Expr* found = nullptr;
    const auto visit = [&](const Expr& child, bool child_callee = false) {
        if (!found) found = uncalled_builtin(child, child_callee);
    };
    if (node.left) visit(*node.left, node.kind == Expr::Kind::Call ||
                                        (callee && node.kind == Expr::Kind::Parenthesized));
    if (node.right) visit(*node.right);
    if (node.third) visit(*node.third);
    for (const auto& argument : node.arguments) visit(*argument);
    visit_initializer_children(node, [&](const Expr& child) { visit(child); });
    return found;
}

bool source_instruction_call(const Expr& call) {
    return call.kind == Expr::Kind::Call && call.left &&
        call.left->kind == Expr::Kind::Name && call.left->text.starts_with("$::_");
}

bool source_argument_names(const Expr& call, const Expr&) {
    // Instruction operands can name machine resources and raw labels, not just
    // ordinary values. Their interpretation and diagnostics are target-owned.
    // Type-query operands already carry a parsed TypePtr. An expression
    // expander cannot smuggle a type spelling through ordinary value lookup.
    return !source_instruction_call(call);
}

// A result-bearing argument names where the result goes: an `out` or `inout`
// argument is a modifiable lvalue, or `_` for an `out` result to discard.
const char* result_argument_error(ParameterMode mode) {
    return mode == ParameterMode::Out
        ? "an 'out' argument must be a modifiable lvalue or '_'"
        : "an 'inout' argument must be a modifiable lvalue";
}

SourceObjectDeclaration source_object_declaration(const Expr& name, const Program& program,
                                                 const FunctionDecl* caller) {
    const auto key = name_key(name);
    const auto duration = [](bool is_static, const std::vector<Attribute>& attributes) {
        if (!is_static) return SourceObjectStorage::Automatic;
        return std::any_of(attributes.begin(), attributes.end(),
            [](const Attribute& attribute) { return attribute.name == "thread_local"; })
            ? SourceObjectStorage::ThreadLocal : SourceObjectStorage::Static;
    };
    // Retained declaration identities, not spellings, distinguish a local or
    // copied binder from a same-spelled global. Static locals may not have been
    // lifted yet while expansion-time declarations are being validated.
    if (caller) {
        for (const auto& parameter : caller->parameters)
            if (name_key(parameter) == key) return {SourceObjectStorage::Automatic, parameter.type, nullptr,
                parameter.location_name ? std::string_view(*parameter.location_name) : std::string_view{}};
        for (const auto& attribute : caller->attributes)
            for (const auto& binding : attribute.variadic_bindings)
                if (name_key(binding) == key) return {SourceObjectStorage::Automatic, binding.type, nullptr, {}};
        std::vector<const Statement*> pending;
        if (caller->body) pending.push_back(caller->body.get());
        while (!pending.empty()) {
            const auto* statement = pending.back();
            pending.pop_back();
            if (statement->declaration && name_key(*statement->declaration) == key) {
                const auto& declaration = *statement->declaration;
                return {duration(declaration.storage_static, declaration.attributes),
                    declaration.type, declaration.initializer.get(),
                    declaration.location_name ? std::string_view(*declaration.location_name) : std::string_view{}};
            }
            for (const auto& child : statement->statements) pending.push_back(child.get());
            if (statement->first) pending.push_back(statement->first.get());
            if (statement->second) pending.push_back(statement->second.get());
        }
    }
    if (const auto* object = resolve_object(program, caller, name)) {
        SourceObjectDeclaration result{duration(true, object->attributes), object->type, object->initializer.get(), {}};
        // Lookup can select an earlier forward declaration. Inspect the same
        // source entity's definition without confusing fresh private binders
        // or separate translation-unit statics with matching printed names.
        for (const auto& candidate : program.objects) {
            if (object->fresh != candidate->fresh) continue;
            const bool same = object->binding.placement && candidate->binding.placement
                ? object->binding.placement == candidate->binding.placement
                : object->name == candidate->name &&
                    ((object->linkage != Linkage::Static && candidate->linkage != Linkage::Static) ||
                     (object->linkage == Linkage::Static && candidate->linkage == Linkage::Static &&
                      object->source_unit == candidate->source_unit));
            if (!same) continue;
            if (duration(true, candidate->attributes) == SourceObjectStorage::ThreadLocal)
                result.storage = SourceObjectStorage::ThreadLocal;
            if (candidate->initializer) {
                result.type = candidate->type;
                result.initializer = candidate->initializer.get();
            }
        }
        return result;
    }
    return {};
}

} // namespace cross
