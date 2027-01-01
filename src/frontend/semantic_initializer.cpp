// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_initializer.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constants.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cross {

// Positions do not select initializer types; designator bounds need no evaluation.
EvaluationTask<EvaluationInitializerTypePlan> initializer_entry_types_async(
    Program& program, const Expr& source, const TypePtr& destination) {
    std::vector<const Expr*> indices;
    std::vector<const Expr*> pending{&source};
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        for (const auto& entry : node->initializer_entries) {
            for (const auto& designator : entry.designators)
                for (const auto* bound : designator.bounds()) if (*bound) indices.push_back(bound->get());
            if (entry.value && entry.value->kind == Expr::Kind::AggregateInitializer)
                pending.push_back(entry.value.get());
        }
    }
    co_return co_await program.evaluation_initializer_types.async(source, destination, indices);
}

// Whether a value of type `value` initializes a whole `destination`: the
// same type without the qualifiers of the object and its array elements. A
// destination array whose bound is omitted takes the value's bound.
bool same_initializer_type(const TypePtr& value, const TypePtr& destination) {
    if (!value || !destination) return false;
    const auto strip = [](TypePtr type) {
        type = clone_type(type);
        for (auto* level = type.get(); level; level = level->kind == Type::Kind::Array ? level->element.get() : nullptr)
            level->is_const = level->is_volatile = level->is_atomic = false;
        return type;
    };
    auto left = strip(value), right = strip(destination);
    if (left->kind == Type::Kind::Array && right->omits_bound()) {
        if (!left->lanes) return false;
        right->lanes = left->lanes;
    }
    return compare_source_types(left, right) != TypeComparison::Different;
}

// The type that an entry of a brace list for a `destination` initializes,
// or null; `cursor` holds the position of the next positional entry.
TypePtr initializer_entry_type(const Program& program, const TypePtr& destination,
                               const Expr::InitializerEntry& entry, std::size_t& cursor) {
    const auto* first = entry.designators.empty() ? nullptr : &entry.designators.front();
    std::size_t selected = cursor;
    if (first && first->kind == Expr::InitializerDesignator::Kind::Index && first->final_index() &&
        first->final_index()->evaluated_integer && first->final_index()->evaluated_integer->value.high == 0)
        selected = static_cast<std::size_t>(first->final_index()->evaluated_integer->value.low);
    else if (first && first->kind == Expr::InitializerDesignator::Kind::Member &&
             destination->kind == Type::Kind::Record)
        if (const auto record = program.record_definition(destination->nominal_key()))
            if (const auto position = designated_position(program, *record, first->member_name()))
                selected = *position;
    auto child = initializer_child_type(program, destination, first, selected);
    cursor = selected + 1;
    for (std::size_t index = first ? 1 : 0; child && index < entry.designators.size(); ++index)
        child = initializer_child_type(program, child, &entry.designators[index], 0);
    return child;
}

EvaluationTask<bool> normalize_initializer_indices_async(Expr& source,
    std::vector<const Expr*>& deferred, std::span<const std::pair<NameKey, TypePtr>> types,
    const SourceConstantQuery& constant, const SourceReport& report) {
    for (auto& entry : source.initializer_entries) {
        for (auto& designator : entry.designators) {
            for (auto* bound : designator.bounds()) {
                if (!*bound) continue;
                const auto probe = co_await constant(**bound, types, builtin_type(BuiltinType::Uptr));
                if (probe.needs_invocation_context) {
                    deferred.push_back(bound->get());
                    continue;
                }
                if (!probe.value) {
                    report(designator.location, "array initializer designator requires a nonnegative integer constant");
                    co_return false;
                }
                auto value = std::make_unique<Expr>();
                value->kind = Expr::Kind::Integer;
                value->location = (*bound)->location;
                value->type = builtin_type(probe.value->type);
                value->text = to_decimal(probe.value->value) + literal_suffix(value->type);
                value->evaluated_integer = probe.value;
                *bound = std::move(value);
            }
        }
        if (entry.value && entry.value->kind == Expr::Kind::AggregateInitializer &&
            !(co_await normalize_initializer_indices_async(*entry.value, deferred, types, constant, report)))
            co_return false;
    }
    co_return true;
}

bool complete_source_array_extent(const TypePtr& type, std::uint64_t count,
    Program& program, SourceLocation location, const SourceReport& report) {
    if (!count) report(location, "an omitted array bound requires a nonempty initializer");
    else if (count > std::numeric_limits<std::uint32_t>::max())
        report(location, "inferred array bound exceeds the language limit");
    else if (!fits_unsigned(UInt128{count}, program.address_bits))
        report(location, "inferred array bound exceeds the target uptr limit");
    else {
        if (type->lanes != count) program.change_constant_address_layout();
        type->lanes = static_cast<std::uint32_t>(count);
        type->array_extent_dependency = Type::ArrayExtentDependency::None;
        return true;
    }
    return false;
}

EvaluationTask<bool> prepare_inferred_array_async(VariableDecl& declaration, Program& program,
    std::span<const std::pair<NameKey, TypePtr>> types, const SourceConstantQuery& constant,
    const SourceReport& report, bool invocation) {
    const auto& type = declaration.type;
    if (!type || type->kind != Type::Kind::Array || type->lanes || type->array_bound ||
        declaration.dynamic_array_bound || !declaration.initializer) co_return true;
    const auto unbraced = unbrace_initializer(*declaration.initializer, type);
    if (!unbraced.value) {
        if (unbraced.error) report(unbraced.error_location, unbraced.error);
        co_return false;
    }
    const auto& source = *unbraced.value;
    if (source.kind == Expr::Kind::String && type->element && type->element->kind == Type::Kind::Builtin &&
        type->element->builtin == BuiltinType::U8) {
        const auto text = source.rare->string_value.empty() ? decode_string_literal(source.text)
            : std::optional<std::string>(source.rare->string_value);
        if (!text) { report(source.location, "invalid string initializer"); co_return false; }
        co_return complete_source_array_extent(type, text->size() + 1, program, source.location, report);
    }
    if (declaration.storage_static && source.kind != Expr::Kind::AggregateInitializer &&
        type->element && type->element->kind == Type::Kind::Builtin &&
        type->element->builtin == BuiltinType::U8) {
        // An inferred static byte extent is a dependency of later local types,
        // just like a brace-list extent. Query its length in the same isolated
        // source-proof context; never execute the static declaration or expose
        // a runtime storage cell. The ordinary initializer check still enforces
        // the exact bytes-to-u8-array conversion.
        Expr length;
        length.kind = Expr::Kind::Call;
        length.location = source.location;
        length.left = std::make_unique<Expr>();
        length.left->kind = Expr::Kind::Name;
        length.left->location = source.location;
        length.left->text = "$::meta::len";
        length.arguments.push_back(clone_expr(source));
        const auto probe = co_await constant(length, types, builtin_type(BuiltinType::Uptr));
        if (probe.needs_invocation_context) {
            type->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
            co_return true;
        }
        if (!probe.value || probe.value->value.high) {
            report(source.location, "static byte array requires a target-sized translation-time byte count");
            co_return false;
        }
        co_return complete_source_array_extent(type, probe.value->value.low,
            program, source.location, report);
    }
    // Other forms retain their dedicated source checks; they are not brace-list
    // extent inference.
    if (source.kind != Expr::Kind::AggregateInitializer) co_return true;
    NormalizedInitializer normalized{clone_expr(source), {}};
    GenericExpansionState local_types;
    local_types.local_types.assign(types.begin(), types.end());
    const auto type_of = [&](const Expr& value) {
        return infer_generic_actual(value, nullptr, program, local_types, false);
    };
    mark_initializer_bases(*normalized.source, type, program, type_of);
    if (const auto extent = initializer_base_extent(*normalized.source, type, type_of))
        co_return complete_source_array_extent(type, *extent, program, source.location, report);
    if (!(co_await normalize_initializer_indices_async(*normalized.source, normalized.deferred_indices,
            types, constant, report))) co_return false;
    if (!program.evaluation_initializer_types) {
        report(source.location, "target initializer type selection is unavailable during source validation");
        co_return false;
    }
    const auto plan = co_await program.evaluation_initializer_types.async(*normalized.source, type, normalized.deferred_indices);
    if (!plan.valid) {
        report(plan.error_location.file ? plan.error_location : source.location,
            plan.error_message.empty() ? "invalid aggregate initializer" : plan.error_message);
        co_return false;
    }
    if (plan.outer_extent_deferred) type->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
    else if (!complete_source_array_extent(type, plan.minimum_elements, program, source.location, report))
        co_return false;
    // An invocation owns this declaration graph. Keep normalized designators
    // for the later source/layout pass and execution instead of running their
    // context-sensitive name construction a second time.
    if (invocation) declaration.initializer = std::move(normalized.source);
    co_return true;
}

EvaluationTask<void> normalize_automatic_array_bound_async(VariableDecl& declaration, const FunctionDecl* caller,
    Program& program, Diagnostics& diagnostics,
    std::span<const std::pair<NameKey, TypePtr>> local_types) {
    if (!declaration.dynamic_array_bound || !declaration.type ||
        declaration.type->kind != Type::Kind::Array ||
        !source_constant_candidate(*declaration.dynamic_array_bound)) co_return;
    // Parsing cannot classify generic values, enums or target layout queries.
    // Resolve a now-constant extent before following assertions snapshot its
    // type. Visible helpers may prove a constant independently of optional
    // call folding; runtime caller cells remain type-only. ProbeDefinition
    // suppresses nonconstant diagnostics but reports resource exhaustion.
    const auto source_namespace = caller ? caller->source_namespace : std::string{};
    const auto value = co_await evaluate_target_integer_constant_async(program,
        *declaration.dynamic_array_bound, diagnostics, program.evaluation_size_of,
        program.evaluation_align_of, source_namespace, caller, local_types,
        EvaluationIntegerContext::ProbeDefinition);
    if (!value) co_return;
    // The successful isolated proof is already typed. Check that one result,
    // rather than executing the same bound again under a second evaluator.
    const auto bound = fixed_array_bound_value(*value, program.address_bits);
    if (!bound) {
        diagnostics.error(declaration.dynamic_array_bound->location,
            "fixed array bound must be a positive integer representable in 32 bits");
        co_return;
    }
    declaration.type = clone_type(declaration.type);
    declaration.type->lanes = *bound;
    declaration.dynamic_array_bound.reset();
}

// `type_of` gives the type of a base, which gives the bound.
void infer_initializer_array_bound(TypePtr& type, const Expr* initializer,
                                   Diagnostics& diagnostics,
                                   const std::function<TypePtr(const Expr&)>& type_of) {
    if (!type || type->kind != Type::Kind::Array || type->lanes != 0 || type->array_bound ||
        !initializer) {
        return;
    }
    initializer = unbrace_initializer(*initializer, type).value;
    if (initializer && initializer->kind == Expr::Kind::String && type->element &&
        type->element->kind == Type::Kind::Builtin && type->element->builtin == BuiltinType::U8) {
        type->lanes = static_cast<std::uint32_t>(initializer->rare->string_value.size() + 1);
        return;
    }
    if (!initializer || initializer->kind != Expr::Kind::AggregateInitializer) return;
    if (const auto extent = initializer_base_extent(*initializer, type, [&](const Expr& value) {
            return value.kind == Expr::Kind::ByteSequence ? value.type : type_of ? type_of(value) : TypePtr{};
        })) {
        if (*extent >= std::numeric_limits<std::uint32_t>::max())
            diagnostics.error(initializer->location, "inferred array bound exceeds the language limit");
        else type->lanes = static_cast<std::uint32_t>(*extent);
        return;
    }
    std::uint64_t cursor{};
    std::uint64_t count{};
    for (const auto& entry : initializer->initializer_entries) {
        std::uint64_t selected = cursor;
        if (!entry.designators.empty() &&
            entry.designators.front().kind ==
                Expr::InitializerDesignator::Kind::Index &&
            entry.designators.front().index) {
            const Expr* index = entry.designators.front().final_index();
            while (index->kind == Expr::Kind::Parenthesized && index->left) {
                index = index->left.get();
            }
            if (!index->evaluated_integer ||
                index->evaluated_integer->value.high != 0) {
                diagnostics.error(
                    entry.location,
                    "array initializer designator requires a nonnegative integer constant");
                continue;
            }
            selected = index->evaluated_integer->value.low;
        }
        if (selected >= std::numeric_limits<std::uint32_t>::max()) {
            diagnostics.error(entry.location,
                              "inferred array bound exceeds the language limit");
            continue;
        }
        cursor = selected + 1;
        count = std::max(count, cursor);
    }
    if (count == 0) {
        diagnostics.error(initializer->location,
                          "an omitted array bound requires a nonempty initializer");
        return;
    }
    type->lanes = static_cast<std::uint32_t>(count);
}

TypePtr initializer_child_type(const Program& program, const TypePtr& parent,
                               const Expr::InitializerDesignator* designator,
                               std::size_t position) {
    if (!parent) return {};
    if (parent->kind == Type::Kind::Array || parent->kind == Type::Kind::Vector) {
        if (designator && designator->kind !=
                              Expr::InitializerDesignator::Kind::Index) {
            return {};
        }
        return parent->element;
    }
    if (parent->kind != Type::Kind::Record) return {};
    const auto record = program.record_definition(parent->nominal_key());
    if (!record) return {};
    if (designator) {
        if (designator->kind !=
            Expr::InitializerDesignator::Kind::Member) {
            return {};
        }
        const auto lookup = find_record_member(program, *record, designator->member_name());
        return lookup.member() ? lookup.member()->type : TypePtr{};
    }
    std::size_t index{};
    for (const auto& member : record->members) {
        if (!member.initialized()) continue;
        if (index++ == position) return member.type;
    }
    return {};
}

} // namespace cross
