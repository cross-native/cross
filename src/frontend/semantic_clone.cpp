// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross {

// The types that `owner` owns are spelled in mangling input as the owning
// instance's spelling, `::`, and the tag, in source order: a repeated tag
// adds `#N` for its N-th repetition, and the N-th anonymous type is `{N}`.
std::unordered_map<const NominalTypeIdentity*, OwnedTypeSpelling> owned_type_spellings(
    const Program& program, const std::shared_ptr<const GenericTagOwner>& owner, const std::string& instance,
    const std::string& mangled_instance) {
    std::vector<std::pair<const NominalTypeIdentity*, const std::string*>> owned;
    const auto add = [&](const auto& declaration) {
        const auto* identity = declaration.nominal_identity.get();
        if (identity && identity->generic_owner == owner &&
            std::none_of(owned.begin(), owned.end(), [&](const auto& item) { return item.first == identity; }))
            owned.emplace_back(identity, &declaration.name);
    };
    for (auto index : program.record_index.owned(program, *owner)) add(program.records[index]);
    for (auto index : program.enumerator_index.owned(program, *owner)) add(program.enumerations[index]);
    std::stable_sort(owned.begin(), owned.end(),
        [](const auto& left, const auto& right) { return left.first->ordinal < right.first->ordinal; });
    std::unordered_map<const NominalTypeIdentity*, OwnedTypeSpelling> result;
    std::unordered_map<std::string, unsigned> repeated;
    unsigned anonymous = 0;
    for (const auto& [identity, name] : owned) {
        std::string suffix;
        if (name->empty()) {
            suffix = "::{" + std::to_string(anonymous++) + "}";
        } else {
            const auto ordinal = repeated[*name]++;
            suffix = "::" + *name + (ordinal ? "#" + std::to_string(ordinal) : "");
        }
        result.emplace(identity, OwnedTypeSpelling{instance + suffix,
            instance == mangled_instance ? std::string{} : mangled_instance + suffix});
    }
    return result;
}

namespace {

ContinuationTask<std::unique_ptr<Expr>> clone_expr_async(const Expr& source,
    const TypeSubstitutions& types = {}, const ValueSubstitutions& values = {});

} // namespace

ContinuationTask<TypePtr> clone_type_async(const TypePtr& source,
                   const TypeSubstitutions& substitutions,
                   const ValueSubstitutions& values) {
    if (!source) co_return TypePtr{};
    TypePtr result;
    if (source->kind == Type::Kind::Builtin) {
        result = source->nominal_key().empty()
                     ? builtin_type(source->builtin)
                     : enum_type(source->nominal_name, source->builtin);
    } else if (source->kind == Type::Kind::Typeof) {
        result = std::make_shared<Type>();
        result->kind = Type::Kind::Typeof;
        result->rare.edit().typeof_location = source->rare->typeof_location;
        if (source->rare->typeof_operand)
            result->rare.edit().typeof_operand = co_await clone_expr_async(
                *source->rare->typeof_operand, substitutions, values);
        else result->element = co_await clone_type_async(source->element, substitutions, values);
    } else if (source->kind == Type::Kind::Pointer) {
        result = pointer_type(co_await clone_type_async(source->pointee, substitutions, values));
    } else if (source->kind == Type::Kind::Function && source->function) {
        auto parameters = source->function->parameters;
        for (auto& parameter : parameters) {
            parameter.type = co_await clone_type_async(parameter.type, substitutions, values);
            parameter.declared_array_type = co_await clone_type_async(parameter.declared_array_type, substitutions, values);
        }
        result =
            function_type(co_await clone_type_async(source->function->result, substitutions, values),
                          std::move(parameters), source->function->variadic,
                          source->function->abi);
        result->function->result_location =
            source->function->result_location;
        result->function->clobbers = source->function->clobbers;
        result->function->stack_cleanup =
            source->function->stack_cleanup;
    } else if (source->kind == Type::Kind::Vector) {
        result = vector_type(co_await clone_type_async(source->element, substitutions, values),
                             source->lanes, source->scalable);
        result->vector_bound_unit = source->vector_bound_unit;
        result->vector_extent_dependency = source->vector_extent_dependency;
        if (source->rare->vector_bound)
            result->rare.edit().vector_bound = co_await clone_expr_async(*source->rare->vector_bound, substitutions, values);
    } else if (source->kind == Type::Kind::Array) {
        result = array_type(co_await clone_type_async(source->element, substitutions, values),
                            source->lanes);
        result->array_extent_dependency = source->array_extent_dependency;
        if (source->rare->extent_owner)
            result->rare.edit().extent_owner = co_await clone_expr_async(*source->rare->extent_owner, substitutions, values);
        if (source->array_bound)
            result->array_bound = co_await clone_expr_async(*source->array_bound, substitutions, values);
    } else if (source->kind == Type::Kind::Record) {
        result = record_type(source->nominal_name, source->is_union);
        // A normalized list is concrete and immutable; a written one may
        // name generic parameters.
        if (source->nominal_arguments && source->nominal_arguments->normalized) {
            result->nominal_arguments = source->nominal_arguments;
        } else if (source->nominal_arguments) {
            auto arguments = std::make_shared<NominalArguments>();
            arguments->location = source->nominal_arguments->location;
            for (const auto& item : source->nominal_arguments->items) {
                NominalArguments::Argument copy;
                if (item.type) copy.type = co_await clone_type_async(item.type, substitutions, values);
                if (item.value)
                    copy.value = std::shared_ptr<const Expr>(co_await clone_expr_async(*item.value, substitutions, values));
                arguments->items.push_back(std::move(copy));
            }
            result->nominal_arguments = std::move(arguments);
        }
    } else if (source->kind == Type::Kind::Tokens) {
        result = tokens_type();
    } else if (source->kind == Type::Kind::SyntaxMatch) {
        result = syntax_match_type();
    } else if (source->kind == Type::Kind::Syntax) {
        result = syntax_type();
    } else if (source->kind == Type::Kind::Span) {
        result = span_type();
    } else if (source->kind == Type::Kind::Context) {
        result = context_type();
    } else if (source->kind == Type::Kind::Bytes) {
        result = bytes_type();
    } else if (source->kind == Type::Kind::Buffer) {
        result = buffer_type();
    } else if (source->kind == Type::Kind::TypeValue) {
        result = type_value_type();
    } else if (source->kind == Type::Kind::CallSite) {
        result = call_site_type();
    } else {
        const auto found = substitutions.find(generic_type_key(*source));
        if (found == substitutions.end()) {
            result = generic_type(source->rare->generic_name);
            result->rare.edit().generic_location = source->rare->generic_location;
            result->rare.edit().generic_binding = source->rare->generic_binding;
            if (substitutions.diagnostics)
                substitutions.diagnostics->error(source->rare->generic_location,
                    "captured generic type parameter '" + source->rare->generic_name +
                    "' is not visible in this instantiation");
        } else {
            result = co_await clone_type_async(found->second);
        }
    }
    const bool substituted = source->kind == Type::Kind::Generic && result->kind != Type::Kind::Generic;
    // A typedef's requested alignment raises any alignment of the substituted type.
    result->alignment = std::max(result->alignment, source->alignment);
    for (const auto& request : source->rare->alignment_requests)
        result->rare.edit().alignment_requests.push_back(co_await clone_expr_async(*request, substitutions, values));
    result->is_const = source->is_const || (substituted && result->is_const);
    result->is_volatile = source->is_volatile || (substituted && result->is_volatile);
    result->is_atomic = source->is_atomic || (substituted && result->is_atomic);
    result->is_restrict = source->is_restrict || (substituted && result->is_restrict);
    result->may_alias = source->may_alias || (substituted && result->may_alias);
    if (!substituted || source->byte_order) result->byte_order = source->byte_order;
    if (!substituted || source->rare->address_space_location.valid()) {
        result->address_space = source->address_space;
    }
    if (source->kind == Type::Kind::Vector && source->element &&
        source->element->kind == Type::Kind::Generic && result->element) {
        result->is_const = result->is_const || result->element->is_const;
        result->is_volatile = result->is_volatile || result->element->is_volatile;
        result->element->is_const = result->element->is_volatile = false;
        result->element->alignment = 0;
        clear_alignment_requests(*result->element);
    }
    if (source->rare.get() || result->rare.get()) {
        const auto& from = source->rare;
        auto& to = result->rare.edit();
        to.address_space_location = from->address_space_location;
        to.pending_address_space = from->pending_address_space;
        to.captured_errors.insert(to.captured_errors.end(),
            from->captured_errors.begin(), from->captured_errors.end());
        if (from->captured_tag_errors) to.captured_tag_errors = from->captured_tag_errors;
    }
    // A substituted generic may already carry a nominal identity of its own.
    if (source->nominal_identity)
        result->nominal_identity = substitutions.nominal
            ? substitutions.nominal->substitute(source->nominal_identity) : source->nominal_identity;
    co_return result;
}

namespace {

void instantiate_token_bindings(TokenSequence& tokens, const TypeSubstitutions& types,
                                const ValueSubstitutions& values);

} // namespace

std::shared_ptr<const StringLiteralStorage> string_literal_storage(const Expr& source) {
    if (!source.rare->literal_storage) {
        auto decoded = source.rare->string_value.empty() ? decode_string_literal(source.text)
                                                   : std::optional<std::string>(source.rare->string_value);
        if (!decoded) return {};
        decoded->push_back('\0');
        source.rare.edit().literal_storage = std::make_shared<StringLiteralStorage>(
            StringLiteralStorage{source.location, source.text, std::move(*decoded)});
    }
    return source.rare->literal_storage;
}

namespace {

ContinuationTask<std::unique_ptr<Expr>> clone_expr_async(const Expr& source,
                                 const TypeSubstitutions& types,
                                 const ValueSubstitutions& values) {
    enum class Phase { Left, Right, Third, Arguments, GenericArguments, Initializers };
    struct Frame {
        const Expr* source;
        Expr* destination;
        const ValueSubstitutions* values;
        Phase phase{Phase::Left};
        std::size_t index{};
        std::size_t designator{};
    };
    std::vector<Frame> pending;
    const ValueSubstitutions no_values;
    const auto enter = [&](const Expr& input, const ValueSubstitutions& bindings,
                           std::unique_ptr<Expr>& destination) -> ContinuationTask<void> {
        const Expr* node = &input;
        const auto* active_values = &bindings;
        if (input.kind == Expr::Kind::Name) {
            if (const auto found = bindings.find(name_key(input)); found != bindings.end()) {
                node = found->second;
                // Actual-value source is copied, not substituted recursively
                // through this declaration's value-parameter environment.
                active_values = &no_values;
            }
        }
        auto copy = std::make_unique<Expr>();
        copy->kind = node->kind;
        copy->location = node->location;
        copy->text = node->text;
        copy->name_context = node->name_context;
        if (node->name_context && types.nominal && node->name_context->value_binding.enumeration) {
            auto context = std::make_shared<NameLookupContext>(*node->name_context);
            context->value_binding.enumeration = types.nominal->substitute(context->value_binding.enumeration);
            copy->name_context = std::move(context);
        }
        if (node->kind == Expr::Kind::String && !types.nominal) (void)string_literal_storage(*node);
        if (const auto* from = std::as_const(node->rare).get()) {
            auto& to = copy->rare.edit();
            to.translation_context = from->translation_context;
            to.string_value = from->string_value;
            if (node->kind == Expr::Kind::String && !types.nominal) to.literal_storage = from->literal_storage;
            to.quote_fragments = from->quote_fragments;
            if (types.nominal)
                for (auto& fragment : to.quote_fragments)
                    instantiate_token_bindings(fragment, types, *active_values);
            to.known_vector_lane = from->known_vector_lane;
            to.evaluated_floating = from->evaluated_floating;
            to.evaluated_address = from->evaluated_address;
            to.object_relocations = from->object_relocations;
            to.instance_label = from->instance_label;
        }
        copy->evaluated_integer = node->evaluated_integer;
        copy->generic_visible_at_call = node->generic_visible_at_call;
        copy->runtime_staged = node->runtime_staged;
        if (node->type) copy->type = co_await clone_type_async(node->type, types, *active_values);
        if (node->rare->deferred_generic_signature)
            copy->rare.edit().deferred_generic_signature = co_await clone_type_async(node->rare->deferred_generic_signature, types, *active_values);
        destination = std::move(copy);
        pending.push_back({node, destination.get(), active_values});
        co_return;
    };
    std::unique_ptr<Expr> result;
    co_await enter(source, values, result);
    // Ordered frames preserve the recursive copier's exact field/substitution
    // order, including generic types before values and designators before leaves.
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto& node = *frame.source;
        auto& copy = *frame.destination;
        switch (frame.phase) {
        case Phase::Left:
            frame.phase = Phase::Right;
            if (node.left) co_await enter(*node.left, *frame.values, copy.left);
            break;
        case Phase::Right:
            frame.phase = Phase::Third;
            if (node.right) co_await enter(*node.right, *frame.values, copy.right);
            break;
        case Phase::Third:
            frame.phase = Phase::Arguments;
            if (node.third) co_await enter(*node.third, *frame.values, copy.third);
            break;
        case Phase::Arguments:
            if (frame.index == node.arguments.size()) {
                frame.phase = Phase::GenericArguments;
                frame.index = 0;
            } else {
                const auto index = frame.index++;
                copy.arguments.emplace_back();
                co_await enter(*node.arguments[index], *frame.values, copy.arguments.back());
            }
            break;
        case Phase::GenericArguments:
            if (frame.index == node.rare->generic_arguments.size()) {
                frame.phase = Phase::Initializers;
                frame.index = 0;
            } else {
                const auto& argument = node.rare->generic_arguments[frame.index++];
                copy.rare.edit().generic_arguments.emplace_back();
                auto& target = copy.rare.edit().generic_arguments.back();
                if (argument.type) target.type = co_await clone_type_async(argument.type, types, *frame.values);
                if (argument.value) co_await enter(*argument.value, *frame.values, target.value);
            }
            break;
        case Phase::Initializers:
            if (frame.index == node.initializer_entries.size()) {
                pending.pop_back();
                break;
            }
            const auto& entry = node.initializer_entries[frame.index];
            if (copy.initializer_entries.size() == frame.index) {
                copy.initializer_entries.emplace_back();
                copy.initializer_entries.back().location = entry.location;
                copy.initializer_entries.back().base = entry.base;
            }
            auto& target = copy.initializer_entries.back();
            if (frame.designator == entry.designators.size()) {
                ++frame.index;
                frame.designator = 0;
                if (entry.value) co_await enter(*entry.value, *frame.values, target.value);
            } else {
                const auto& designator = entry.designators[frame.designator++];
                target.designators.emplace_back();
                auto& copied = target.designators.back();
                copied.kind = designator.kind;
                copied.location = designator.location;
                copied.member = designator.member;
                copied.member_fresh = designator.member_fresh;
                const auto* frame_values = frame.values;
                if (designator.index) co_await enter(*designator.index, *frame_values, copied.index);
                if (designator.last_index) co_await enter(*designator.last_index, *frame_values, copied.last_index);
            }
            break;
        }
    }
    co_return result;
}

} // namespace

// Pure source-owner copying has one host pump per synchronous root. Mixed
// type/bound-expression/annotation edges await the task variants above rather
// than nesting these entry wrappers. No evaluator/provider or ABI query runs.
TypePtr clone_type(const TypePtr& source,
    const TypeSubstitutions& substitutions, const ValueSubstitutions& values) {
    return clone_type_async(source, substitutions, values).run();
}

std::unique_ptr<Expr> clone_expr(const Expr& source,
    const TypeSubstitutions& types, const ValueSubstitutions& values) {
    return clone_expr_async(source, types, values).run();
}

std::vector<Attribute> clone_attributes(
    const std::vector<Attribute>& source, const TypeSubstitutions& types,
    const ValueSubstitutions& values) {
    auto result = source;
    for (auto& attribute : result) {
        for (auto& binding : attribute.variadic_bindings)
            binding.type = clone_type(binding.type, types, values);
        if (attribute.expression_argument) {
            attribute.expression_argument = std::shared_ptr<Expr>(
                clone_expr(*attribute.expression_argument, types, values));
        }
    }
    return result;
}

// Copying a generic record keeps its own type parameters.
void keep_type_parameters(TypeSubstitutions& types, const RecordDecl& record) {
    for (const auto& parameter : record.generic_parameters) {
        if (parameter.value_type) continue;
        auto self = generic_type(parameter.name);
        self->rare.edit().generic_location = parameter.location;
        self->rare.edit().generic_binding = name_key(parameter).binding;
        types.insert_or_assign(name_key(parameter), std::move(self));
    }
}

RecordDecl instantiate_record(const RecordDecl& source, const TypeSubstitutions& outer_types,
                              const ValueSubstitutions& values) {
    std::optional<TypeSubstitutions> own_types;
    if (!source.generic_parameters.empty()) {
        own_types = outer_types;
        keep_type_parameters(*own_types, source);
    }
    const auto& types = own_types ? *own_types : outer_types;
    RecordDecl copy;
    copy.byte_order = source.byte_order;
    copy.location = source.location;
    copy.name = source.name;
    copy.is_union = source.is_union;
    copy.complete = source.complete;
    copy.nominal_identity = types.nominal->substitute(source.nominal_identity);
    copy.generic_parameters = source.generic_parameters;
    for (auto& parameter : copy.generic_parameters)
        parameter.value_type = clone_type(parameter.value_type, types, values);
    copy.generic_tag_owner = types.nominal->owner_of(source.generic_tag_owner);
    copy.attributes = clone_attributes(source.attributes, types, values);
    for (const auto& member : source.members)
        copy.members.push_back({member.location, member.name, clone_type(member.type, types, values),
            member.bit_width ? clone_expr(*member.bit_width, types, values) : nullptr,
            clone_attributes(member.attributes, types, values), member.fresh, member.embedded, member.name_location});
    return copy;
}

EnumDecl instantiate_enumeration(const EnumDecl& source, const TypeSubstitutions& types,
                                 const ValueSubstitutions& values) {
    EnumDecl copy;
    copy.location = source.location;
    copy.name = source.name;
    copy.local = source.local;
    copy.underlying = source.underlying;
    copy.captured_type_errors = source.captured_type_errors;
    copy.nominal_identity = types.nominal->substitute(source.nominal_identity);
    copy.attributes = clone_attributes(source.attributes, types, values);
    for (const auto& enumerator : source.enumerators) {
        auto binding = enumerator.binding;
        binding.enumeration = types.nominal->substitute(binding.enumeration);
        copy.enumerators.push_back({enumerator.location, enumerator.name,
            enumerator.initializer ? clone_expr(*enumerator.initializer, types, values) : nullptr,
            {}, std::move(binding)});
    }
    return copy;
}

namespace {

// A generic instance's constructed names denote the instance's block-scope
// types: substitute into the template's typedef and tag bindings and into the
// definitions they carry.
void instantiate_token_bindings(TokenSequence& tokens, const TypeSubstitutions& types,
                                const ValueSubstitutions& values) {
    std::unordered_map<const CarriedDefinitions*, std::shared_ptr<const CarriedDefinitions>> instances;
    const auto carried = [&](const std::shared_ptr<const CarriedDefinitions>& source)
        -> std::shared_ptr<const CarriedDefinitions> {
        if (!source) return {};
        auto& instance = instances[source.get()];
        if (!instance) {
            auto result = std::make_shared<CarriedDefinitions>();
            for (const auto& record : source->records)
                result->records.push_back(
                    std::make_shared<const RecordDecl>(instantiate_record(*record, types, values)));
            for (const auto& enumeration : source->enumerations)
                result->enumerations.push_back(
                    std::make_shared<const EnumDecl>(instantiate_enumeration(*enumeration, types, values)));
            instance = std::move(result);
        }
        return instance;
    };
    for (auto& token : tokens) {
        if (const auto alias = token.origin.alias_binding) {
            auto binding = std::make_shared<AliasBinding>(*alias);
            binding->definition = std::make_shared<const AliasDefinition>(
                clone_type(alias->definition->instantiate(), types, values), alias->definition->storage());
            binding->carried = carried(alias->carried);
            token.origin.alias_binding = std::move(binding);
        }
        if (const auto tag = token.origin.tag_binding) {
            auto binding = std::make_shared<TagBinding>(*tag);
            binding->type.identity = types.nominal->substitute(tag->type.identity);
            binding->carried = carried(tag->carried);
            token.origin.tag_binding = std::move(binding);
        }
    }
}

std::unique_ptr<VariableDecl> clone_variable(
    const VariableDecl& source, const TypeSubstitutions& types,
    const ValueSubstitutions& values) {
    auto result = std::make_unique<VariableDecl>();
    result->location = source.location;
    result->name = source.name;
    result->binding = source.binding;
    result->type = clone_type(source.type, types, values);
    if (source.dynamic_array_bound) {
        result->dynamic_array_bound =
            clone_expr(*source.dynamic_array_bound, types, values);
    }
    if (source.initializer) {
        result->initializer = clone_expr(*source.initializer, types, values);
    }
    result->storage_register = source.storage_register;
    result->storage_stack = source.storage_stack;
    result->storage_static = source.storage_static;
    result->attributes = clone_attributes(source.attributes, types, values);
    result->explicit_alignment = source.explicit_alignment;
    result->location_name = source.location_name;
    return result;
}

} // namespace

std::unique_ptr<Statement> clone_statement(
    const Statement& source, const TypeSubstitutions& types,
    const ValueSubstitutions& values) {
    enum class Phase { Statements, Payload, First, Second, Done };
    struct Frame {
        const Statement* source;
        Statement* destination;
        Phase phase{Phase::Statements};
        std::size_t index{};
    };
    std::vector<Frame> pending;
    const auto enter = [&](const Statement& input, std::unique_ptr<Statement>& destination) {
        auto copy = std::make_unique<Statement>();
        copy->kind = input.kind;
        copy->location = input.location;
        copy->scope_end = input.scope_end;
        copy->label_name = input.label_name;
        copy->label_location = input.label_location;
        copy->label_binding = input.label_binding;
        copy->label_fresh = input.label_fresh;
        copy->attributes = clone_attributes(input.attributes, types, values);
        copy->global_label = input.global_label;
        copy->assertion_message = input.assertion_message;
        destination = std::move(copy);
        pending.push_back({&input, destination.get()});
    };
    std::unique_ptr<Statement> result;
    enter(source, result);
    // This order is deliberately different from source validation: vector
    // children precede this node's declaration/expressions, then first/second.
    // Retain the old copier's nominal/value-substitution and diagnostic order.
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto& node = *frame.source;
        auto& copy = *frame.destination;
        switch (frame.phase) {
        case Phase::Statements:
            if (frame.index == node.statements.size()) frame.phase = Phase::Payload;
            else {
                const auto index = frame.index++;
                copy.statements.emplace_back();
                enter(*node.statements[index], copy.statements.back());
            }
            break;
        case Phase::Payload:
            if (node.declaration) copy.declaration = clone_variable(*node.declaration, types, values);
            if (node.expression) copy.expression = clone_expr(*node.expression, types, values);
            if (node.condition) copy.condition = clone_expr(*node.condition, types, values);
            for (const auto& increment : node.increments) copy.increments.push_back(clone_expr(*increment, types, values));
            frame.phase = Phase::First;
            break;
        case Phase::First:
            frame.phase = Phase::Second;
            if (node.first) enter(*node.first, copy.first);
            break;
        case Phase::Second:
            frame.phase = Phase::Done;
            if (node.second) enter(*node.second, copy.second);
            break;
        case Phase::Done:
            pending.pop_back();
            break;
        }
    }
    return result;
}

std::unique_ptr<Expr> copy_expression(const Expr& source) { return clone_expr(source); }

std::unique_ptr<FunctionDecl> copy_evaluation_declaration(const FunctionDecl& source) {
    auto result = std::make_unique<FunctionDecl>();
    result->location = source.location;
    result->name = source.name;
    result->binding = source.binding;
    result->fresh = source.fresh;
    result->source_namespace = source.source_namespace;
    result->source_unit = source.source_unit;
    result->imports = source.imports;
    result->translation_context = source.translation_context;
    result->return_type = clone_type(source.return_type);
    for (const auto& requirement : source.required_types)
        result->required_types.push_back({clone_type(requirement.type), clone_type(requirement.compatible_with),
            requirement.location, requirement.source_namespace, requirement.name, requirement.kind});
    result->parameters = source.parameters;
    for (auto& parameter : result->parameters) {
        parameter.type = clone_type(parameter.type);
        parameter.declared_array_type = clone_type(parameter.declared_array_type);
    }
    result->attributes = clone_attributes(source.attributes, {}, {});
    result->generic_parameters = source.generic_parameters;
    for (auto& parameter : result->generic_parameters) parameter.value_type = clone_type(parameter.value_type);
    result->generic_tag_owner = source.generic_tag_owner;
    result->header_types = source.header_types;
    result->function_scope = source.function_scope;
    for (const auto& assertion : source.deferred_static_assertions)
        result->deferred_static_assertions.push_back({assertion.location, assertion.source_namespace,
            assertion.condition ? clone_expr(*assertion.condition) : nullptr, assertion.message});
    result->result_location = source.result_location;
    if (source.body) result->body = clone_statement(*source.body, {}, {});
    result->linkage = source.linkage;
    result->variadic = source.variadic;
    result->inline_hint = source.inline_hint;
    result->invocation_specialization = source.invocation_specialization;
    result->generic_instance = source.generic_instance;
    return result;
}

std::unique_ptr<ObjectDecl> copy_evaluation_declaration(const ObjectDecl& source) {
    auto result = std::make_unique<ObjectDecl>();
    result->location = source.location;
    result->name = source.name;
    result->binding = source.binding;
    result->fresh = source.fresh;
    result->source_unit = source.source_unit;
    result->lexical_function = source.lexical_function;
    result->type = clone_type(source.type);
    result->attributes = clone_attributes(source.attributes, {}, {});
    if (source.initializer) result->initializer = clone_expr(*source.initializer);
    result->linkage = source.linkage;
    return result;
}

RecordDecl copy_evaluation_declaration(const RecordDecl& source) {
    RecordDecl result;
    result.byte_order = source.byte_order;
    result.location = source.location;
    result.name = source.name;
    result.is_union = source.is_union;
    result.complete = source.complete;
    result.nominal_identity = source.nominal_identity;
    result.generic_parameters = source.generic_parameters;
    for (auto& parameter : result.generic_parameters) parameter.value_type = clone_type(parameter.value_type);
    result.generic_tag_owner = source.generic_tag_owner;
    result.nominal_arguments = source.nominal_arguments;
    result.attributes = clone_attributes(source.attributes, {}, {});
    for (const auto& member : source.members)
        result.members.push_back({member.location, member.name, clone_type(member.type),
            member.bit_width ? clone_expr(*member.bit_width) : nullptr,
            clone_attributes(member.attributes, {}, {}), member.fresh, member.embedded, member.name_location});
    return result;
}

EnumDecl copy_evaluation_declaration(const EnumDecl& source) {
    EnumDecl result;
    result.location = source.location;
    result.name = source.name;
    result.local = source.local;
    result.underlying = source.underlying;
    result.captured_type_errors = source.captured_type_errors;
    result.nominal_identity = source.nominal_identity;
    result.attributes = clone_attributes(source.attributes, {}, {});
    for (const auto& item : source.enumerators)
        result.enumerators.push_back({item.location, item.name,
            item.initializer ? clone_expr(*item.initializer) : nullptr, item.value, item.binding});
    return result;
}

} // namespace cross
