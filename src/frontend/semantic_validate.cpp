// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_validate.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_rewrite.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/source_type_query.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"
#include "frontend/vector_constraints.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross {

namespace {

template<class TypeOf, class Constant>
EvaluationTask<std::optional<SourceExpressionIssue>> source_patch_sink_error_async(
    const Expr& call, const Program& program, const FunctionDecl* caller,
    const TypeOf& type_of, const Constant& constant) {
    if (!patch_intrinsic(call) || call.arguments.size() != 2) co_return std::nullopt;
    const Expr* root = call.arguments[1].get();
    while (root->left && (root->kind == Expr::Kind::Parenthesized ||
            (root->kind == Expr::Kind::Binary && (root->text == "member" || root->text == "index"))))
        root = root->left.get();
    const auto declaration = root->kind == Expr::Kind::Name
        ? source_object_declaration(*root, program, caller) : SourceObjectDeclaration{};
    const bool initialized = declaration.initializer != nullptr;
    if (initialized && (!declaration.type ||
            (declaration.type->kind != Type::Kind::Array && declaration.type->kind != Type::Kind::Record) ||
            declaration.initializer->kind != Expr::Kind::AggregateInitializer))
        co_return SourceExpressionIssue{call.arguments[1]->location,
            "$::patch address sink must designate an uninitialized static-duration subobject"};
    std::uint64_t offset{};
    bool deferred{};
    for (const Expr* selected = call.arguments[1].get(); selected; selected = selected->left.get()) {
        if (selected->kind == Expr::Kind::Parenthesized) continue;
        if (selected->kind != Expr::Kind::Binary || !selected->left || !selected->right ||
            (selected->text != "member" && selected->text != "index")) break;
        const auto base = type_of(*selected->left, false);
        if (!base || base->kind == Type::Kind::Generic) continue;
        std::uint64_t displacement{};
        if (selected->text == "index") {
            const auto probe = co_await constant(*selected->right);
            if (probe.needs_invocation_context) { deferred = true; continue; }
            if (!probe.value || integer_negative(probe.value->value,
                    evaluation_integer_type(builtin_type(probe.value->type), program.address_bits)))
                co_return SourceExpressionIssue{selected->right->location,
                    "$::patch array sink requires a nonnegative integer constant index"};
            if (base->kind == Type::Kind::Array && base->lanes &&
                (probe.value->value.high || probe.value->value.low >= base->lanes))
                co_return SourceExpressionIssue{selected->right->location, "$::patch array sink index is out of range"};
            if (!initialized) continue;
            const auto size = program.evaluation_size_of ? program.evaluation_size_of(base->element) : std::nullopt;
            if (!size || !*size || probe.value->value.high ||
                probe.value->value.low > std::numeric_limits<std::uint64_t>::max() / *size)
                co_return SourceExpressionIssue{selected->location, "$::patch array sink has unavailable or overflowing target layout"};
            displacement = probe.value->value.low * *size;
        } else {
            if (!initialized) continue;
            const auto member = program.evaluation_member_layout
                ? program.evaluation_member_layout(base, member_name(*selected->right)) : std::nullopt;
            if (!member)
                co_return SourceExpressionIssue{selected->location, "$::patch member sink has unavailable target layout"};
            displacement = member->offset;
        }
        if (displacement > std::numeric_limits<std::uint64_t>::max() - offset)
            co_return SourceExpressionIssue{selected->location, "$::patch address sink offset overflows target storage"};
        offset += displacement;
    }
    if (!initialized || deferred) co_return std::nullopt;
    // Initializer plans list explicit writes only. Omitted aggregate elements
    // remain available for a sink, including partial arrays and nested records.
    // Normalize designators on a private copy; no invocation value is cached.
    auto initializer = clone_expr(*declaration.initializer);
    std::vector<Expr*> pending{initializer.get()};
    while (!pending.empty()) {
        auto* list = pending.back();
        pending.pop_back();
        for (auto& entry : list->initializer_entries) {
            for (auto& designator : entry.designators) {
                for (auto* bound : designator.bounds()) {
                    if (!*bound) continue;
                    const auto proof = co_await constant(**bound);
                    if (proof.needs_invocation_context) { deferred = true; continue; }
                    if (!proof.value || integer_negative(proof.value->value,
                            evaluation_integer_type(builtin_type(proof.value->type), program.address_bits)))
                        co_return SourceExpressionIssue{designator.location,
                            "array initializer designator requires a nonnegative integer constant"};
                    (*bound)->evaluated_integer = proof.value;
                }
            }
            if (entry.value && entry.value->kind == Expr::Kind::AggregateInitializer)
                pending.push_back(entry.value.get());
        }
    }
    if (deferred) co_return std::nullopt;
    if (!program.evaluation_initializer_plan || !program.evaluation_size_of)
        co_return SourceExpressionIssue{call.location, "$::patch sink initializer requires target layout"};
    const auto plan = program.evaluation_initializer_plan(*initializer, declaration.type);
    if (!plan.valid) co_return SourceExpressionIssue{plan.error_location, plan.error_message};
    const auto size = program.evaluation_size_of(type_of(*call.arguments[1], false));
    if (!size || *size > std::numeric_limits<std::uint64_t>::max() - offset)
        co_return SourceExpressionIssue{call.location, "$::patch address sink has unavailable or overflowing target layout"};
    for (const auto& item : plan.items) {
        const auto item_size = program.evaluation_size_of(item.type);
        if (!item_size || *item_size > std::numeric_limits<std::uint64_t>::max() - item.layout.offset)
            co_return SourceExpressionIssue{call.location, "$::patch sink initializer has unavailable or overflowing target layout"};
        if (offset < item.layout.offset + *item_size && item.layout.offset < offset + *size)
            co_return SourceExpressionIssue{call.arguments[1]->location,
                "$::patch address sink must designate an uninitialized static-duration subobject"};
    }
    co_return std::nullopt;
}

template<class TypeOf, class Initializer>
EvaluationTask<std::optional<SourceExpressionIssue>> source_patch_initial_error_async(
    const Expr& call, const Program& program, SourcePatchOperand operand,
    const TypeOf& type_of, const Initializer& initializer, bool retain_constant = false) {
    if (!patch_intrinsic(call) || call.arguments.empty() || call.arguments.size() > 2)
        co_return std::nullopt;
    const auto& source = *call.arguments.front();
    const auto type = type_of(source, true);
    if (!type || type->kind == Type::Kind::Generic) co_return std::nullopt;
    std::vector<EvaluationPatchValueCapabilities> capabilities;
    if (operand.instruction && program.evaluation_patch_operand_capabilities) {
        capabilities = program.evaluation_patch_operand_capabilities(operand.instruction->left->text, operand.index,
            operand.instruction->arguments.size(), type);
        if (capabilities.empty())
            co_return SourceExpressionIssue{source.location,
                "selected target instruction has no patch field accepting exactly " + type_name(type)};
    } else if (!operand.instruction && program.evaluation_patch_value_capabilities) {
        const auto materializer = program.evaluation_patch_value_capabilities(type);
        if (!materializer)
            co_return SourceExpressionIssue{source.location,
                "selected target has no contiguous $::patch materializer for " + type_name(type)};
        capabilities.push_back(*materializer);
    }
    const bool checked_capabilities = !capabilities.empty();
    if (checked_capabilities && call.arguments.size() == 2) {
        // Keep candidates separate: one form's sink support cannot be combined
        // with another form's relocation support to invent a selectable form.
        std::erase_if(capabilities, [](const auto& form) { return !form.address_sink_type; });
        if (capabilities.empty())
            co_return SourceExpressionIssue{call.arguments[1]->location,
                operand.instruction ? "selected target instruction patch field does not support an address sink"
                    : "selected target does not support a $::patch address sink for this materializer"};
        const auto sink_type = type_of(*call.arguments[1], false);
        if (sink_type && sink_type->kind != Type::Kind::Generic) {
            const auto required = type_name(capabilities.front().address_sink_type);
            const bool one_type = std::all_of(capabilities.begin(), capabilities.end(), [&](const auto& form) {
                return same_type(form.address_sink_type, capabilities.front().address_sink_type);
            });
            std::erase_if(capabilities, [&](const auto& form) {
                return !same_type(sink_type, form.address_sink_type);
            });
            if (capabilities.empty())
                co_return SourceExpressionIssue{call.arguments[1]->location,
                    "$::patch address sink must designate a complete unqualified non-atomic " +
                        (one_type ? required : "target-registered patch-address") + " subobject"};
        }
    }
    const auto proof = co_await initializer(source, type);
    if (!proof.valid && !proof.needs_invocation_context)
        co_return SourceExpressionIssue{source.location,
            "$::patch initial requires a compile-time or link-time scalar value"};
    if ((proof.valid || proof.needs_invocation_context) && proof.symbolic && checked_capabilities) {
        std::erase_if(capabilities, [](const auto& form) { return !form.symbol_relocation; });
        if (capabilities.empty())
            co_return SourceExpressionIssue{source.location,
                operand.instruction ? "selected target instruction patch field cannot encode a symbol relocation"
                    : "selected target patch materializer cannot encode a symbol relocation"};
    }
    if (operand.facts) {
        operand.facts->kind = EvaluationInstructionOperand::Kind::Patch;
        operand.facts->type = type;
        operand.facts->integer = proof.integer;
        operand.facts->deferred = proof.needs_invocation_context;
        for (const auto& capability : capabilities)
            if (capability.instruction_form) operand.facts->patch_forms.push_back(*capability.instruction_form);
    }
    if (proof.valid && retain_constant)
        call.arguments.front()->evaluated_integer = proof.integer;
    co_return std::nullopt;
}

std::optional<SourceExpressionIssue> resolve_operand_name(
    const Subtarget& cpu, const Expr& call, std::size_t index, Expr& source) {
    const auto text = source.rare->string_value.empty() ? decode_string_literal(source.text)
        : std::optional<std::string>(source.rare->string_value);
    if (!text) return {};
    std::optional<unsigned> value;
    std::string_view type, suggestion;
    for (const auto* form : find_instruction_forms(cpu.target(), call.left->text)) {
        if (form->operands.size() != call.arguments.size() || !form->operands[index].allow_immediate ||
            cpu.form_conflict(*form)) continue;
        const auto field = cpu.operand_type_name(*form, index);
        if (field.empty()) continue;
        std::string_view near;
        if (const auto number = cpu.operand_value(field, *text, &near)) {
            if (value && *value != *number)
                return SourceExpressionIssue{source.location, "ambiguous operand name '" + *text + "'"};
            value = number;
        } else if (type.empty() || (!near.empty() && suggestion.empty())) {
            type = field;
            suggestion = near;
        }
    }
    if (value) {
        const auto location = source.location;
        source = Expr{};
        source.location = location;
        source.text = std::to_string(*value);
    } else if (!type.empty()) {
        auto message = "unknown name '" + *text + "' for operand type '" + std::string(type) + "'";
        if (!suggestion.empty()) message += ", did you mean '" + std::string(suggestion) + "'?";
        return SourceExpressionIssue{source.location, std::move(message)};
    }
    return {};
}

template<class TypeOf, class Lvalue, class Constant>
EvaluationTask<std::optional<SourceExpressionIssue>> source_instruction_error_async(
    const Expr& call, Program& program, const FunctionDecl* caller,
    const TypeOf& type_of, const Lvalue& lvalue, const Constant& constant,
    std::span<EvaluationInstructionOperand> operands, bool retain_constants = false, bool check_forms = true) {
    if (!source_instruction_call(call) || !program.evaluation_instruction_source) co_return std::nullopt;
    using Kind = EvaluationInstructionOperand::Kind;
    const auto value_bits = [&](const auto& self, const TypePtr& type) -> unsigned {
        if (!type) return 0;
        if (type->kind == Type::Kind::Pointer || is_label_type(type)) {
            const auto bytes = program.evaluation_size_of ? program.evaluation_size_of(type) : std::nullopt;
            return bytes && *bytes <= UINT_MAX / 8 ? static_cast<unsigned>(*bytes * 8) : 0;
        }
        if (type->kind == Type::Kind::Vector) {
            const auto element = self(self, type->element);
            return element && type->lanes <= UINT_MAX / element ? element * type->lanes : 0;
        }
        if (type->kind == Type::Kind::Builtin &&
            (type->builtin == BuiltinType::Iptr || type->builtin == BuiltinType::Uptr ||
             type->builtin == BuiltinType::Fptr)) return program.address_bits;
        return type_bits(type);
    };
    const auto register_fact = [&](const Expr& original) {
        EvaluationInstructionOperand::Memory::Register result;
        const Expr* expression = &original;
        while (expression->kind == Expr::Kind::Parenthesized && expression->left) expression = expression->left.get();
        result.type = type_of(*expression, false);
        result.bits = value_bits(value_bits, result.type);
        result.integer = is_integer(result.type);
        if (expression->kind == Expr::Kind::Name) {
            const auto object = source_object_declaration(*expression, program, caller);
            result.object = object.storage != SourceObjectStorage::NotObject;
            if (!object.location_name.empty() && object.location_name != "auto") result.fixed = object.location_name;
        }
        return result;
    };
    for (std::size_t i = 0; i < call.arguments.size(); ++i) {
        auto& facts = operands[i];
        if (facts.kind == Kind::Patch) continue; // Reuse the isolated initial proof.
        Expr* source = call.arguments[i].get();
        while (source->kind == Expr::Kind::Parenthesized && source->left) source = source->left.get();
        if (source->kind == Expr::Kind::String && program.instruction_subtarget) {
            if (auto issue = resolve_operand_name(*program.instruction_subtarget, call, i, *source))
                co_return issue;
        }
        facts.type = type_of(*source, false);
        facts.floating = is_floating(facts.type);
        facts.deferred = has_pending_type_bound(facts.type);
        facts.writable = lvalue(*source) && facts.type && !facts.type->is_const;
        facts.bits = value_bits(value_bits, facts.type);
        if (source->kind == Expr::Kind::Name) {
            if (source->text.starts_with("$::reg::")) {
                facts.kind = Kind::Register;
                facts.fixed_register = source->text.substr(8);
                facts.writable = (caller && caller->attribute("naked")) ||
                    !program.managed_read_only_register || !program.managed_read_only_register(facts.fixed_register);
                continue;
            }
            const auto object = source_object_declaration(*source, program, caller);
            if (object.storage != SourceObjectStorage::NotObject) {
                facts.kind = Kind::Register;
                if (!object.location_name.empty() && object.location_name != "auto")
                    facts.fixed_register = object.location_name;
                continue;
            }
            if (const auto label = resolve_label_constant(*source, caller, program)) {
                facts.kind = Kind::Label;
                facts.label_same_function = caller && label->owner &&
                    (label->owner == caller || (caller->function_scope &&
                        label->owner->function_scope == caller->function_scope));
                continue;
            }
        }
        if (source->kind == Expr::Kind::Name && facts.type && facts.type->kind == Type::Kind::Function) {
            facts.kind = Kind::Label;
            continue;
        }
        if (lvalue(*source)) {
            facts.kind = Kind::Memory;
            auto& memory = facts.memory;
            using Shape = EvaluationInstructionOperand::Memory::Shape;
            if (source->kind == Expr::Kind::Unary && source->text == "*" && source->left) {
                memory.shape = Shape::Dereference;
                memory.base = register_fact(*source->left);
            } else if (source->kind == Expr::Kind::Binary && source->text == "index" && source->left && source->right) {
                memory.shape = Shape::Index;
                memory.base = register_fact(*source->left);
                memory.index = register_fact(*source->right);
                if (!memory.index.object && is_integer(type_of(*source->right, true))) {
                    const auto proof = co_await constant(*source->right);
                    memory.constant_index = proof.value;
                    memory.index_deferred = proof.needs_invocation_context;
                    if (proof.value) {
                        const auto integer = evaluation_integer_type(builtin_type(proof.value->type), program.address_bits);
                        memory.constant_bits = integer.bits;
                        memory.constant_signed = integer.is_signed;
                        if (retain_constants) source->right->evaluated_integer = proof.value;
                    }
                }
            }
            if (memory.base.type && memory.base.type->kind == Type::Kind::Pointer && memory.base.type->pointee) {
                Expr size;
                size.kind = Expr::Kind::Sizeof;
                size.type = memory.base.type->pointee;
                size.location = source->location;
                const auto proof = co_await constant(size);
                memory.layout_deferred = proof.needs_invocation_context;
                if (proof.value && !proof.value->value.high) memory.element_bytes = proof.value->value.low;
            }
            facts.deferred = facts.deferred || memory.layout_deferred || memory.index_deferred;
            continue;
        }
        if (facts.type && facts.type->kind == Type::Kind::Generic) {
            facts.kind = Kind::Deferred;
            facts.deferred = true;
            continue;
        }
        facts.kind = Kind::Register;
        if (is_integer(facts.type)) {
            const auto proof = co_await constant(*source);
            facts.kind = Kind::Immediate;
            facts.integer = proof.value;
            facts.deferred = proof.needs_invocation_context;
            if (proof.value) {
                const auto integer = evaluation_integer_type(builtin_type(proof.value->type), program.address_bits);
                facts.integer_bits = integer.bits;
                facts.integer_signed = integer.is_signed;
                // Managed lowering encodes the proven immediate.
                if (retain_constants) source->evaluated_integer = proof.value;
            }
        }
    }
    if (check_forms)
        if (const auto reason = program.evaluation_instruction_source(call.left->text, operands))
            co_return SourceExpressionIssue{call.location, *reason};
    co_return std::nullopt;
}

template<class TypeOf, class Constant>
EvaluationTask<std::optional<SourceExpressionIssue>> source_control_intrinsic_error_async(
    const Expr& call, const TypeOf& type_of, const Constant& constant, bool retain_constant = false) {
    if (const auto* reason = control_intrinsic_arity_error(call))
        co_return SourceExpressionIssue{call.location, reason};
    switch (control_intrinsic(call)) {
    case ControlIntrinsic::VariadicNext:
    case ControlIntrinsic::VariadicCopy: {
        const auto& operand = *call.arguments.front();
        const auto cursor = type_of(operand, true);
        if (cursor && cursor->kind != Type::Kind::Generic &&
            (cursor->kind != Type::Kind::Pointer || !cursor->pointee ||
             cursor->pointee->kind == Type::Kind::Function))
            co_return SourceExpressionIssue{operand.location,
                call.left->text + " requires a variadic cursor pointer"};
        if (control_intrinsic(call) == ControlIntrinsic::VariadicCopy) break;
        const auto type = variadic_read_type(call.type);
        if (type->kind == Type::Kind::Generic) break;
        if (type->kind == Type::Kind::Builtin && (type->builtin == BuiltinType::F32 ||
                (is_integer(type) && type->builtin <= BuiltinType::U16)))
            co_return SourceExpressionIssue{call.location,
                "$::variadic_next cannot read " + type_name(type) + "; read " +
                (type->builtin == BuiltinType::F32 ? "f64" : "i32") + " after promotion"};
        if (is_void_type(type) || type->kind == Type::Kind::Array || type->kind == Type::Kind::Function)
            co_return SourceExpressionIssue{call.location,
                "$::variadic_next requires an argument value type"};
        break;
    }
    case ControlIntrinsic::Expect: {
        const auto& value = *call.arguments[0];
        const auto type = type_of(value, true);
        if (type && type->kind != Type::Kind::Generic && !is_integer(type))
            co_return SourceExpressionIssue{value.location,
                "$::expect requires a boolean, integer, or enumeration value"};
        const auto& expected = *call.arguments[1];
        const auto expected_type = type_of(expected, true);
        if (expected_type && expected_type->kind != Type::Kind::Generic && !is_integer(expected_type))
            co_return SourceExpressionIssue{expected.location, "$::expect requires an integer constant expectation"};
        const auto probe = co_await constant(expected);
        if (!probe.value && !probe.needs_invocation_context)
            co_return SourceExpressionIssue{expected.location, "$::expect requires an integer constant expectation"};
        if (retain_constant && probe.value) call.arguments[1]->evaluated_integer = probe.value;
        break;
    }
    case ControlIntrinsic::Assume: {
        const auto& condition = *call.arguments[0];
        const auto type = type_of(condition, true);
        if (type && type->kind != Type::Kind::Generic && !is_scalar(type))
            co_return SourceExpressionIssue{condition.location, "$::assume requires a scalar condition"};
        if (const auto violation = assumption_violation(condition, [&](const Expr& node) {
                const auto queried = type_of(node, false);
                return queried && queried->kind != Type::Kind::Array && queried->kind != Type::Kind::Function &&
                    (queried->is_volatile || queried->is_atomic);
            }))
            co_return SourceExpressionIssue{violation->expression->location, violation->message()};
        break;
    }
    default: break;
    }
    co_return std::nullopt;
}

// Portable source constraints do not execute an atomic access or ask a target
// to select its lock-free sequence. Pointer representation/address-space
// lowering stays with the ordinary resolved-model conversion path.
template<class TypeOf, class Constant>
EvaluationTask<std::optional<SourceExpressionIssue>> source_atomic_intrinsic_error_async(
    const Expr& call, const TypeOf& type_of, const Constant& constant, bool retain_constant = false) {
    const auto operation = atomic_builtin(call);
    if (operation == AtomicBuiltin::None) co_return std::nullopt;
    const auto& name = call.left->text;
    const bool fence = operation == AtomicBuiltin::ThreadFence || operation == AtomicBuiltin::SignalFence;
    const bool query = operation == AtomicBuiltin::IsLockFree;
    const auto count = fence || query ? 1U : operation == AtomicBuiltin::Load ? 2U
        : operation == AtomicBuiltin::CompareExchange ? 5U : 3U;
    if (call.arguments.size() + (query && call.type ? 1U : 0U) != count)
        co_return SourceExpressionIssue{call.location, name + (query ? " requires one type or expression"
            : fence ? " requires one memory-order argument" : " requires " + std::to_string(count) + " arguments")};
    if (query) {
        const auto type = atomic_query_type(call, type_of);
        if (type && type->kind != Type::Kind::Generic && !is_scalar(type))
            co_return SourceExpressionIssue{call.location,
                "$::atomic_is_lock_free requires a scalar type or expression"};
        co_return std::nullopt;
    }
    const auto order_index = fence ? 0U : operation == AtomicBuiltin::Load ? 1U
        : operation == AtomicBuiltin::CompareExchange ? 3U : 2U;
    const auto& order_source = *call.arguments[order_index];
    const auto order = parse_source_memory_order(order_source);
    const auto order_error = [](const Expr& source) {
        return SourceExpressionIssue{source.location,
            "expected one of $::memory::relaxed, acquire, release, acq_rel, or seq_cst"};
    };
    if (!order) co_return order_error(order_source);
    if (fence) co_return std::nullopt;
    if (operation == AtomicBuiltin::Load && (*order == MemoryOrder::Release || *order == MemoryOrder::AcqRel))
        co_return SourceExpressionIssue{order_source.location,
            "atomic load order must be relaxed, acquire, or seq_cst"};
    if (operation == AtomicBuiltin::Store && (*order == MemoryOrder::Acquire || *order == MemoryOrder::AcqRel))
        co_return SourceExpressionIssue{order_source.location,
            "atomic store order must be relaxed, release, or seq_cst"};
    if (operation == AtomicBuiltin::CompareExchange) {
        const auto& failure_source = *call.arguments[4];
        const auto failure = parse_source_memory_order(failure_source);
        if (!failure) co_return order_error(failure_source);
        if (!valid_atomic_failure_order(*order, *failure))
            co_return SourceExpressionIssue{failure_source.location,
                "compare-exchange failure order is invalid or stronger than success"};
    }
    const auto pointer = type_of(*call.arguments[0], true);
    if (!pointer || pointer->kind == Type::Kind::Generic) co_return std::nullopt;
    const auto object = pointer->kind == Type::Kind::Pointer ? pointer->pointee : TypePtr{};
    if (!object || !object->is_atomic ||
        (object->kind != Type::Kind::Generic &&
         object->kind != Type::Kind::Pointer && !is_integer(object) && !is_floating(object)))
        co_return SourceExpressionIssue{call.arguments[0]->location,
            name + " requires a pointer to an atomic-qualified scalar"};
    if (operation != AtomicBuiltin::Load && object->is_const)
        co_return SourceExpressionIssue{call.arguments[0]->location,
            name + " cannot modify a const atomic object"};
    if (operation == AtomicBuiltin::Load) co_return std::nullopt;
    const auto value = atomic_value_type(object);
    if (operation != AtomicBuiltin::Store && operation != AtomicBuiltin::Exchange &&
        operation != AtomicBuiltin::CompareExchange && value->kind != Type::Kind::Generic && !is_integer(value))
        co_return SourceExpressionIssue{call.arguments[0]->location,
            "atomic fetch arithmetic and bitwise operations require an integer object"};
    if (operation == AtomicBuiltin::CompareExchange) {
        const auto expected = type_of(*call.arguments[1], true);
        if (expected && expected->kind != Type::Kind::Generic) {
            if (expected->kind != Type::Kind::Pointer || !expected->pointee)
                co_return SourceExpressionIssue{call.arguments[1]->location,
                    "$::atomic_compare_exchange expected argument must be a pointer"};
            const auto& target = expected->pointee;
            if (target->is_const || target->is_atomic ||
                (value->kind != Type::Kind::Generic && target->kind != Type::Kind::Generic &&
                 !same_type(atomic_value_type(target), value)))
                co_return SourceExpressionIssue{call.arguments[1]->location,
                    "$::atomic_compare_exchange expected pointer has an incompatible type"};
        }
    }
    auto& input = *call.arguments[operation == AtomicBuiltin::CompareExchange ? 2 : 1];
    const auto incoming = type_of(input, true);
    if (!incoming || incoming->kind == Type::Kind::Generic || value->kind == Type::Kind::Generic)
        co_return std::nullopt;
    if (const auto* reason = source_value_error(incoming))
        co_return SourceExpressionIssue{input.location, std::string(reason) + " in atomic value argument"};
    if (!is_scalar(incoming) || is_label_type(incoming))
        co_return SourceExpressionIssue{input.location, "atomic value argument requires a convertible scalar value"};
    auto reason = source_conversion_error(incoming, value, SourceConversion::Implicit,
        source_function_designator(input, type_of));
    // A null pointer constant converts to every pointer type.
    if (const auto* zero = reason ? null_pointer_operand(input, incoming, value,
            [&](const Expr& operand) { return type_of(operand, true); }) : nullptr) {
        const auto probe = co_await constant(*zero);
        if (probe.needs_invocation_context || (probe.value && probe.value->value == UInt128{})) {
            if (retain_constant && probe.value && zero == &input) input.evaluated_integer = probe.value;
            reason.reset();
        }
    }
    if (reason) co_return SourceExpressionIssue{input.location, *reason + " in atomic value argument"};
    co_return std::nullopt;
}

// Source signatures are independent of execution: layout operands must reject
// malformed calls without constructing tokens, traversing trees, or evaluating
// an invocation context. Keep them identical to translation-only body checks.
class MetaIntrinsicArgumentValidator {
public:
    using TypeQuery = std::function<TypePtr(const Expr&)>;
    using Report = std::function<void(SourceLocation, std::string)>;
    MetaIntrinsicArgumentValidator(TypeQuery type, Report report)
        : type_(std::move(type)), report_(std::move(report)) {}
    bool valid() const { return valid_; }

    bool intrinsic(const Expr& call) {
        if (!call.left || call.left->kind != Expr::Kind::Name) return false;
        const auto& name = call.left->text;
        if (!name.starts_with("$::meta::") && !name.starts_with("$::syntax::") &&
            name != "$::io::write") return false;
        using A = Argument;
        if (name == "$::io::write") arguments(call, {A::StringOrBytes, A::StringOrBytes});
        else if (name == "$::syntax::input" || name == "$::syntax::span") arguments(call, {A::Match});
        else if (name == "$::syntax::context") arguments(call, {A::MatchOrNode});
        else if (name == "$::syntax::error" || name == "$::syntax::warning" || name == "$::syntax::note" ||
                 name == "$::meta::error" || name == "$::meta::warning" || name == "$::meta::note")
            arguments(call, {A::Span, A::StringOrBytes});
        else if (name == "$::meta::argument_count" || name == "$::meta::parameter_count" ||
                 name == "$::meta::call_span" || name == "$::meta::is_variadic") arguments(call, {A::Call});
        else if (name == "$::meta::argument_type" || name == "$::meta::parameter_type" ||
                 name == "$::meta::argument_span" || name == "$::meta::argument_string" ||
                 name == "$::meta::argument" || name == "$::meta::argument_is_constant" ||
                 name == "$::meta::argument_integer" || name == "$::meta::argument_float")
            arguments(call, {A::Call, A::Integer});
        else if (name == "$::meta::abi_type") arguments(call, {A::Call, A::String});
        else if (name == "$::syntax::capture" || name == "$::syntax::node" || name == "$::syntax::count" ||
                 name == "$::syntax::is_variant" || name == "$::syntax::capture_span")
            arguments(call, {A::Match, A::String});
        else if (name == "$::syntax::at") arguments(call, {A::Match, A::String, A::Integer});
        else if (name == "$::meta::tokens" || name == "$::meta::node_span" ||
                 name == "$::meta::child_count" || name == "$::meta::extension_match") arguments(call, {A::Node});
        else if (name == "$::meta::child") arguments(call, {A::Node, A::Integer});
        else if (name == "$::meta::replace_child") arguments(call, {A::Node, A::Integer, A::Node});
        else if (name == "$::meta::is_kind") arguments(call, {A::TokensOrNode, A::String});
        else if (name == "$::meta::span" && call.arguments.size() == 3)
            arguments(call, {A::StringOrBytes, A::Integer, A::Integer});
        else if (name == "$::meta::spelling" || name == "$::meta::children" ||
                 name == "$::meta::delimiter" || name == "$::meta::span") arguments(call, {A::Tokens});
        else if (name == "$::meta::is_production" || name == "$::meta::is_extension")
            arguments(call, {A::Node, A::String});
        else if (name == "$::meta::token" || name == "$::meta::group") {
            const auto contents = name == "$::meta::token" ? A::StringOrBytes : A::Tokens;
            if (call.arguments.size() == 3) arguments(call, {A::String, contents, A::Span});
            else arguments(call, {A::String, contents});
        }
        else if (name == "$::meta::call_site") arguments(call, {A::Tokens});
        else if (name == "$::meta::gensym") arguments(call, {A::String});
        else if (name == "$::meta::parse") {
            if (call.arguments.size() == 1) arguments(call, {A::StringOrBytes});
            else arguments(call, {A::String, A::Tokens, A::Context});
        } else if (name == "$::meta::len") arguments(call, {A::Sequence});
        else if (name == "$::meta::at") arguments(call, {A::Sequence, A::Integer});
        else if (name == "$::meta::slice") arguments(call, {A::Sequence, A::Integer, A::Integer});
        else if (name == "$::meta::concat") {
            arguments(call, {A::Sequence, A::Sequence});
            if (valid_ && type(*call.arguments[0])->kind != type(*call.arguments[1])->kind)
                error(call.location, "$::meta::concat requires values of the same sequence type");
        } else if (name == "$::meta::data") arguments(call, {A::BytesOrBuffer});
        else if (name == "$::meta::alloc") arguments(call, {A::Integer});
        else if (name == "$::meta::cap") arguments(call, {A::Buffer});
        else if (name == "$::meta::freeze") arguments(call, {A::Buffer, A::Integer});
        else if (name == "$::meta::type") arguments(call, {A::Tokens});
        else if (name == "$::meta::same_type") arguments(call, {A::Type, A::Type});
        else if (name == "$::meta::is_type_kind") arguments(call, {A::Type, A::String});
        else if (name == "$::meta::member_name" || name == "$::meta::member_type" ||
                 name == "$::meta::member_offset" || name == "$::meta::member_bit_offset" ||
                 name == "$::meta::member_bit_width" || name == "$::meta::enumerator_name")
            arguments(call, {A::Type, A::Integer});
        else if (reflection_result_type(name)) arguments(call, {A::Type});
        else error(call.location, "unknown translation-only operation '" + name + "'");
        return true;
    }

private:
    enum class Argument {
        Tokens, Node, Match, Span, Context, Buffer, Integer, String,
        Sequence, BytesOrBuffer, MatchOrNode, TokensOrNode, StringOrBytes, Type, Call,
    };

    TypePtr type(const Expr& expression) { return type_(expression); }
    void error(SourceLocation location, std::string message) {
        if (valid_) report_(location, std::move(message));
        valid_ = false;
    }

    bool accepts(Argument expected, const TypePtr& actual) const {
        if (!actual) return false;
        switch (expected) {
        case Argument::Tokens: return actual->kind == Type::Kind::Tokens;
        case Argument::Node: return actual->kind == Type::Kind::Syntax;
        case Argument::Match: return actual->kind == Type::Kind::SyntaxMatch;
        case Argument::Span: return actual->kind == Type::Kind::Span;
        case Argument::Context: return actual->kind == Type::Kind::Context;
        case Argument::Buffer: return actual->kind == Type::Kind::Buffer;
        case Argument::Integer: return is_integer(actual);
        case Argument::String: return actual->kind == Type::Kind::Pointer && actual->pointee &&
            actual->pointee->kind == Type::Kind::Builtin && actual->pointee->builtin == BuiltinType::U8;
        case Argument::StringOrBytes: return actual->kind == Type::Kind::Bytes || accepts(Argument::String, actual);
        case Argument::Sequence: return actual->kind == Type::Kind::Tokens || actual->kind == Type::Kind::Bytes;
        case Argument::BytesOrBuffer: return actual->kind == Type::Kind::Bytes || actual->kind == Type::Kind::Buffer;
        case Argument::MatchOrNode: return actual->kind == Type::Kind::SyntaxMatch || actual->kind == Type::Kind::Syntax;
        case Argument::TokensOrNode: return actual->kind == Type::Kind::Tokens || actual->kind == Type::Kind::Syntax;
        case Argument::Type: return actual->kind == Type::Kind::TypeValue;
        case Argument::Call: return actual->kind == Type::Kind::CallSite;
        }
        return false;
    }

    void arguments(const Expr& call, std::initializer_list<Argument> expected) {
        if (call.arguments.size() != expected.size()) {
            error(call.location, "invalid argument count for translation-only operation '" + call.left->text + "'");
            return;
        }
        std::size_t index{};
        for (const auto argument : expected) {
            const auto& value = *call.arguments[index++];
            if (!accepts(argument, type(value))) {
                error(value.location, "incompatible argument type for translation-only operation '" + call.left->text + "'");
                return;
            }
        }
    }

    TypeQuery type_;
    Report report_;
    bool valid_{true};
};

} // namespace

bool label_matches(const Statement& candidate, const NameKey& key, const LabelBinding& binding) {
    if (binding.scope && binding.scope != candidate.label_binding.scope) return false;
    if (binding.kind == LabelBinding::Kind::Reference &&
        binding.declaration != candidate.label_binding.declaration) return false;
    const auto location = candidate.label_location.valid() ? candidate.label_location : candidate.location;
    return candidate.global_label || NameKey(candidate.label_name, location) == key;
}

namespace {

class SourceTypeValidator {
public:
    using Report = std::function<void(SourceLocation, EvaluationError)>;
    using Constant = SourceConstantQuery;
    using Probe = std::function<EvaluationTask<SourceConstantProbe>(const Expr&,
        std::span<const std::pair<NameKey, TypePtr>>)>;
    using CaseValue = std::function<void(const Statement&, Expr::IntegerConstant)>;
    using InitializerValue = std::function<void(const VariableDecl&, PreparedObjectInitializer)>;
    using StaticInitializer = std::function<EvaluationTask<SourceInitializerProbe>(const Expr&,
        std::span<const std::pair<NameKey, TypePtr>>, const TypePtr&)>;
    SourceTypeValidator(Program& program, const FunctionDecl& function, Report report, Constant constant,
                        Probe probe, CaseValue case_value, InitializerValue initializer_value,
                        StaticInitializer static_initializer, SourceValidationPhase phase,
                        std::function<void(const Expr&)> projection)
        : program_(program), function_(function), report_(std::move(report)),
          constant_(std::move(constant)), probe_(std::move(probe)), case_value_(std::move(case_value)),
          initializer_value_(std::move(initializer_value)), static_initializer_(std::move(static_initializer)),
          projection_(std::move(projection)), phase_(phase) {}

    EvaluationTask<bool> run_async() {
        for (const auto& attribute : function_.attributes)
            if (const auto message = function_attribute_error(attribute)) {
                error(attribute.location, *message);
                co_return false;
            }
        if (const auto message = function_attribute_conflict(function_)) {
            error(function_.location, *message);
            co_return false;
        }
        if (!function_.body) co_return true;
        // Direct goto has a function-wide namespace, including forward labels.
        // Retain actual bindings: a relocated use must not select an unrelated
        // destination label merely because its spelling is the same.
        std::vector<const Statement*> pending{function_.body.get()};
        while (!pending.empty()) {
            const auto* node = pending.back();
            pending.pop_back();
            // This source-shape contract is independent of execution and
            // generic substitution. A helper or template must not erase it.
            if (const auto* attribute = malformed_tail_return(*node)) {
                error(attribute->location, "musttail requires returning a call expression directly");
                co_return false;
            }
            if (function_.generic_parameters.empty() && node->kind == Statement::Kind::Label) {
                const auto location = node->label_location.valid() ? node->label_location : node->location;
                const NameKey key(node->label_name, location);
                auto& declarations = labels_[node->label_name];
                if (std::any_of(declarations.begin(), declarations.end(), [&](const Statement* previous) {
                        return node->global_label || previous->global_label ||
                            label_matches(*previous, key, node->label_binding);
                    })) {
                    error(location, "duplicate label '" + node->label_name + "'");
                    co_return false;
                }
                if (node->global_label && evaluation_only(function_)) {
                    error(location, "cannot export a code label from a translation-only function");
                    co_return false;
                }
                if (node->global_label && function_.linkage != Linkage::Global) {
                    error(location, "a global label definition requires a global stable-ABI function");
                    co_return false;
                }
                declarations.push_back(node);
            }
            // Visit source order so duplicate diagnostics point at the later
            // definition, independently of block/loop nesting.
            if (node->second) pending.push_back(node->second.get());
            if (node->first) pending.push_back(node->first.get());
            for (auto child = node->statements.rbegin(); child != node->statements.rend(); ++child)
                pending.push_back(child->get());
        }
        if (!function_.generic_parameters.empty()) co_return true;
        for (const auto& parameter : function_.parameters)
            types_.local_types.emplace_back(name_key(parameter), parameter.type);
        for (const auto& attribute : function_.attributes)
            for (const auto& binding : attribute.variadic_bindings)
                types_.local_types.emplace_back(name_key(binding), binding.type);
        co_await statement(*function_.body);
        co_return valid_;
    }

private:
    void error(SourceLocation location, EvaluationError message) {
        if (valid_) report_(location, std::move(message));
        valid_ = false;
    }

    // Types are memoized for the current lexical state; every change of the
    // local bindings, and every outermost expression, discards them.
    TypePtr type(const Expr& expression, bool decay = true) {
        return infer_generic_actual(expression, &function_, program_, types_, decay, &types_memo_);
    }

    void forget_types() {
        if (!types_memo_.types.empty()) types_memo_ = {};
    }

    void check_register_write(const Expr& destination) {
        if (register_locals_.empty()) return;
        const auto* root = &destination;
        while (root->kind == Expr::Kind::Parenthesized && root->left) root = root->left.get();
        if (root->kind != Expr::Kind::Name) return;
        const auto found = register_locals_.find(name_key(*root));
        if (found != register_locals_.end() && !found->second.empty())
            error(root->location, "cannot write read-only register '" + std::string(found->second) + "'");
    }

    // A register object, including a lane of a register vector, has no address.
    bool register_designator(const Expr& expression) {
        const auto* root = &expression;
        while (root->kind == Expr::Kind::Parenthesized && root->left) root = root->left.get();
        if (root->kind == Expr::Kind::Binary && root->text == "index" && root->left) {
            const auto* base = root->left.get();
            while (base->kind == Expr::Kind::Parenthesized && base->left) base = base->left.get();
            if (const auto vector = type(*base); vector && vector->kind == Type::Kind::Vector)
                root = base;
        }
        return root->kind == Expr::Kind::Name && register_locals_.contains(name_key(*root));
    }

    bool object_lvalue(const Expr& expression) {
        return source_object_lvalue(expression,
            [&](const Expr& operand) { return type(operand); },
            [&](const Expr& name) {
                return std::any_of(types_.local_types.begin(), types_.local_types.end(),
                    [&](const auto& local) { return local.first == name_key(name); }) ||
                    resolve_object(program_, &function_, name);
            });
    }

    bool intrinsic(const Expr& call) {
        MetaIntrinsicArgumentValidator validator(
            [&](const Expr& operand) { return type(operand); },
            [&](SourceLocation location, std::string message) { error(location, std::move(message)); });
        return validator.intrinsic(call);
    }

    EvaluationTask<void> conversion(const Expr& value, const TypePtr& destination, std::string_view context,
                                    SourceConversion kind = SourceConversion::Implicit,
                                    bool compound = false) {
        // `(void)value` discards a value of any type.
        if (kind == SourceConversion::Explicit && is_void_type(destination)) co_return;
        const auto source = type(value);
        if (is_meta_type(source) || is_meta_type(destination)) {
            if (value.kind == Expr::Kind::Quote && !is_meta_type(destination))
                error(value.location, "quote cannot enter runtime expressions");
            else if (!conditional_meta_type(source, destination))
                error(value.location, "incompatible meta value in " + std::string(context));
            co_return;
        }
        record_conversion(source, destination, value.location, context);
        // A compound assignment first computes its underlying operator; its
        // RHS is not independently assignment-converted to the destination.
        if (!valid_ || compound) co_return;
        auto reason = source_conversion_error(source, destination, kind,
            source_function_designator(value, [&](const Expr& operand, bool decay) { return type(operand, decay); }),
            &program_);
        if (!reason) co_return;
        // A null pointer constant converts to every pointer type, implicitly
        // or by a cast. A proof that needs an invocation context is repeated
        // there.
        if (const auto* zero = null_pointer_operand(value, source, destination,
                [&](const Expr& operand) { return type(operand); })) {
            const auto probe = co_await probe_(*zero, types_.local_types);
            if (probe.needs_invocation_context || (probe.value && probe.value->value == UInt128{})) co_return;
        }
        error(value.location, *reason + " in " + std::string(context));
    }

    void record_conversion(const TypePtr& source, const TypePtr& destination,
                           SourceLocation location, std::string_view context) {
        if (incompatible_records(source, destination))
            error(location, "a record value requires the same nominal record type in " + std::string(context));
    }

    void complete_initializer_array(const TypePtr& destination, std::uint64_t count,
                                    SourceLocation location) {
        complete_source_array_extent(destination, count, program_, location,
            [&](SourceLocation at, std::string message) { error(at, std::move(message)); });
    }

    // A declaration or compound literal (`literal`) completes an omitted
    // outer bound from its initializer. An `entry` of a brace list may give
    // an array the value of an array of its type.
    EvaluationTask<void> initializer(const Expr& source, const TypePtr& destination,
                                     const VariableDecl* declaration = nullptr, bool static_storage = false,
                                     bool literal = false, bool entry = false) {
        if (!valid_ || !destination) co_return;
        if (const auto unbraced = unbrace_initializer(source, destination); unbraced.value != &source) {
            if (unbraced.value) co_await initializer(*unbraced.value, destination, declaration, static_storage, literal);
            else if (unbraced.error) error(unbraced.error_location, unbraced.error);
            else valid_ = false;
            co_return;
        }
        const bool inferred = ((declaration && !declaration->dynamic_array_bound) || literal) &&
            destination->kind == Type::Kind::Array && !destination->lanes && !destination->array_bound;
        if (source.kind == Expr::Kind::String && destination->kind == Type::Kind::Array &&
            destination->element && destination->element->kind == Type::Kind::Builtin &&
            destination->element->builtin == BuiltinType::U8) {
            const auto text = source.rare->string_value.empty() ? decode_string_literal(source.text)
                : std::optional<std::string>(source.rare->string_value);
            if (!text || (destination->lanes && text->size() >= destination->lanes))
                error(source.location, "string initializer does not fit in the u8 array");
            if (valid_ && inferred) complete_initializer_array(destination, text->size() + 1, source.location);
            if (valid_ && declaration)
                initializer_value_(*declaration, {clone_expr(source), destination, {}});
            co_return;
        }
        if (source.kind != Expr::Kind::AggregateInitializer) {
            if (destination->kind == Type::Kind::Array) {
                const auto actual = type(source, false);
                if (!entry) error(source.location, "aggregate initializer requires a brace list");
                else if (actual && actual->kind != Type::Kind::Generic && !same_initializer_type(actual, destination))
                    error(source.location, "aggregate initializer requires a brace list or an array of type '" +
                        type_name(destination) + "', not '" + type_name(actual) + "'");
                co_return;
            }
            co_await conversion(source, destination, "local initializer");
            if (valid_ && static_storage) {
                const auto proof = co_await static_initializer_(source, types_.local_types, destination);
                if (!proof.valid && !proof.needs_invocation_context)
                    error(source.location, "static initializer requires a compile-time or link-time value");
            }
            co_return;
        }
        auto normalized = clone_expr(source);
        // Memoized types of the clone's nodes must not outlive it: a later
        // node can reuse a freed node's address.
        struct Forget { SourceTypeValidator& validator; ~Forget() { validator.forget_types(); } } forget{*this};
        const auto type_of = [&](const Expr& value) { return type(value, false); };
        mark_initializer_bases(*normalized, destination, program_, type_of);
        if (const auto issue = initializer_base_error(*normalized, destination, program_, type_of)) {
            error(issue->first, issue->second);
            co_return;
        }
        if (const auto issue = initializer_elision_error(*normalized, destination, program_, type_of)) {
            error(issue->first, issue->second);
            co_return;
        }
        // The base gives an omitted bound.
        bool infer = inferred;
        if (const auto extent = inferred ? initializer_base_extent(*normalized, destination, type_of) : std::nullopt) {
            complete_initializer_array(destination, *extent, source.location);
            infer = false;
        }
        std::vector<const Expr*> deferred_indices;
        if (!(co_await normalize_initializer_indices_async(*normalized, deferred_indices, types_.local_types,
                constant_, [&](SourceLocation at, std::string message) { error(at, std::move(message)); }))) co_return;
        if (!deferred_indices.empty() ||
            (phase_ == SourceValidationPhase::Definition && evaluation_only(function_))) {
            if (!program_.evaluation_initializer_types) {
                error(source.location, "target initializer type selection is unavailable during source validation");
                co_return;
            }
            const auto plan = co_await program_.evaluation_initializer_types.async(*normalized, destination, deferred_indices);
            if (!plan.valid) {
                error(plan.error_location.file ? plan.error_location : source.location,
                    plan.error_message.empty() ? "invalid aggregate initializer" : plan.error_message);
                co_return;
            }
            for (const auto& [value, type] : plan.items)
                co_await initializer(*value, type, nullptr, static_storage, false, true);
            if (valid_ && infer) {
                if (plan.outer_extent_deferred)
                    destination->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
                else complete_initializer_array(destination, plan.minimum_elements, source.location);
            }
            co_return;
        }
        if (!program_.evaluation_initializer_plan) {
            error(source.location, "target initializer layout is unavailable during source validation");
            co_return;
        }
        auto plan = co_await program_.evaluation_initializer_plan.async(*normalized, destination);
        if (!plan.valid) {
            error(plan.error_location.file ? plan.error_location : source.location,
                plan.error_message.empty() ? "invalid aggregate initializer" : plan.error_message);
            co_return;
        }
        for (const auto& item : plan.items)
            co_await initializer(*item.expression, item.type, nullptr, static_storage, false, true);
        if (valid_ && infer) complete_initializer_array(destination, plan.minimum_elements, source.location);
        if (valid_ && declaration)
            initializer_value_(*declaration, {std::move(normalized), destination, std::move(plan)});
    }

    void object_type(const TypePtr& type, SourceLocation location, bool array_element = false) {
        if (!type) return;
        if ((type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Void) ||
            type->kind == Type::Kind::Function) {
            error(location, array_element ? "array element requires an object type"
                                          : "local declaration requires an object type");
        } else if (type->kind == Type::Kind::Array) {
            object_type(type->element, location, true);
        } else if (array_element && type->kind == Type::Kind::Vector && type->scalable) {
            error(location, "an array element cannot have scalable-vector type");
        } else if (type->kind == Type::Kind::Record && !program_.record_definition(type->nominal_key())) {
            error(location, "local object requires a complete record type");
        }
        // Pointers may refer to incomplete/void/function types. This is source
        // object legality, not a layout query or an attempt to allocate storage.
    }

    EvaluationTask<void> expression_async(const Expr& node, bool potentially_evaluated = true,
                    bool ordinary_name = true, SourcePatchOperand patch_operand = {},
                    bool direct_callee = false, SourceExpressionUse use = SourceExpressionUse::Value) {
        if (!valid_ || use == SourceExpressionUse::Discard) co_return;
        struct Depth {
            unsigned& value;
            ~Depth() { --value; }
        } depth{++expression_depth_};
        if (expression_depth_ == 1) forget_types();
        if (const auto issue = source_staging_intrinsic_error(node,
                [&](const Expr& operand) { return type(operand); })) {
            error(issue->location, issue->message);
            co_return;
        }
        if (const auto issue = source_patch_intrinsic_error(node, program_, &function_,
                [&](const Expr& operand, bool decay) { return type(operand, decay); })) {
            error(issue->location, issue->message);
            co_return;
        }
        if (ordinary_name) {
            if (const auto reason = source_name_error(node, program_, &function_,
                    [&](const Expr& operand) { return type(operand, false); }, direct_callee)) {
                error(node.location, *reason);
                co_return;
            }
        }
        if (const auto* reason = source_literal_error(node, program_.address_bits)) {
            error(node.location, literal_diagnostic(node, reason));
            co_return;
        }
        // A label type remains usable in an unevaluated layout query, but a
        // value cannot name code that will disappear before runtime lowering.
        // Check every branch before execution/erasure, not just selected ones.
        // A direct raw label operand is a target-owned control-flow resource,
        // not an address value. Only transparent parentheses keep that role;
        // casts and other value operations lose the instruction operand slot.
        if (potentially_evaluated && !patch_operand.instruction && node.kind == Expr::Kind::Name &&
            is_label_type(type(node)) &&
            ((node.name_context && node.name_context->label_address) || !object_lvalue(node))) {
            if (const auto address = resolve_label_constant(node, &function_, program_)) {
                if (const auto* reason = label_address_error(*address)) {
                    error(node.location, reason);
                    co_return;
                }
            }
        }
        const bool evaluated_children = potentially_evaluated &&
            node.kind != Expr::Kind::Sizeof && node.kind != Expr::Kind::Alignof &&
            atomic_builtin(node) != AtomicBuiltin::IsLockFree;
        if (node.left) (co_await expression_async(*node.left, evaluated_children, ordinary_name,
            node.kind == Expr::Kind::Parenthesized ? patch_operand : SourcePatchOperand{},
            node.kind == Expr::Kind::Call || (direct_callee && node.kind == Expr::Kind::Parenthesized),
            source_left_use(node, use)));
        const bool member = node.kind == Expr::Kind::Binary &&
            (node.text == "member" || node.text == "pointer_member");
        if (phase_ == SourceValidationPhase::Invocation &&
            (member || (node.kind == Expr::Kind::Binary && node.text == "index"))) projection_(node);
        if (node.right && !member) (co_await expression_async(*node.right, evaluated_children, ordinary_name));
        if (node.third) (co_await expression_async(*node.third, evaluated_children, ordinary_name));
        std::vector<EvaluationInstructionOperand> instruction_operands(source_instruction_call(node) ? node.arguments.size() : 0);
        for (std::size_t index = 0; index < node.arguments.size(); ++index) {
            const auto& argument = node.arguments[index];
            (co_await expression_async(*argument, evaluated_children,
                ordinary_name && source_argument_names(node, *argument),
                {source_instruction_call(node) ? &node : nullptr, index,
                    source_instruction_call(node) ? &instruction_operands[index] : nullptr}, false,
                source_argument_use(node, index, [&](const Expr& operand) { return type(operand); })));
        }
        std::vector<const Expr*> initializer_children;
        visit_initializer_children(node, [&](const Expr& child) { initializer_children.push_back(&child); });
        for (const auto* child : initializer_children) {
            (co_await expression_async(*child, evaluated_children, ordinary_name));
            if (is_meta_type(type(*child)))
                error(child->location, "meta values cannot initialize runtime aggregate members");
        }
        if (!valid_) co_return;
        if (source_instruction_call(node)) {
            if (const auto issue = co_await source_instruction_error_async(node, program_, &function_,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); },
                    [&](const Expr& operand) { return object_lvalue(operand); },
                    [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                        co_return co_await constant_(operand, types_.local_types, {});
                    }, instruction_operands, !evaluation_only(function_) && phase_ == SourceValidationPhase::Definition,
                    evaluation_only(function_) || phase_ == SourceValidationPhase::Invocation)) error(issue->location, issue->message);
            co_return;
        }
        if (patch_intrinsic(node)) {
            if (const auto issue = co_await source_patch_sink_error_async(node, program_, &function_,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); },
                    [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                        co_return co_await constant_(operand, types_.local_types, {});
                    }))
                error(issue->location, issue->message);
            if (valid_)
                if (const auto issue = co_await source_patch_initial_error_async(node, program_, patch_operand,
                        [&](const Expr& operand, bool decay) { return type(operand, decay); },
                        [&](const Expr& operand, const TypePtr& destination) -> EvaluationTask<SourceInitializerProbe> {
                            co_return co_await static_initializer_(operand, types_.local_types, destination);
                        }, !evaluation_only(function_)))
                    error(issue->location, issue->message);
            co_return;
        }
        if (control_intrinsic(node) != ControlIntrinsic::None) {
            if (const auto issue = co_await source_control_intrinsic_error_async(node,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); },
                    [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                        // Await here so the temporary destination type remains
                        // alive while the nested required probe is suspended.
                        co_return co_await constant_(operand, types_.local_types, {});
                    },
                    !evaluation_only(function_)))
                error(issue->location, issue->message);
            co_return;
        }
        if (floating_intrinsic(node) != FloatingIntrinsic::None) {
            if (const auto issue = source_floating_intrinsic_error(node,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); }))
                error(issue->location, issue->message);
            co_return;
        }
        if (memory_intrinsic(node) != MemoryIntrinsic::None) {
            if (const auto issue = source_memory_intrinsic_error(node,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); }))
                error(issue->location, issue->message);
            co_return;
        }
        if (bit_intrinsic(node) != BitIntrinsic::None) {
            if (const auto issue = source_bit_intrinsic_error(node,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); }))
                error(issue->location, issue->message);
            co_return;
        }
        if (atomic_builtin(node) != AtomicBuiltin::None) {
            if (const auto issue = co_await source_atomic_intrinsic_error_async(node,
                    [&](const Expr& operand, bool decay) { return type(operand, decay); },
                    [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                        co_return co_await probe_(operand, types_.local_types);
                    },
                    !evaluation_only(function_)))
                error(issue->location, issue->message);
            co_return;
        }
        if (const auto* reason = source_meta_expression_error(node,
                [&](const Expr& operand, bool decay) { return type(operand, decay); })) {
            error(node.location, reason);
            co_return;
        }
        if (node.left && (node.kind == Expr::Kind::Assign ||
            (node.kind == Expr::Kind::Unary && (node.text == "++" || node.text == "--" ||
                                                node.text == "post++" || node.text == "post--"))))
            check_register_write(*node.left);
        if (const auto issue = source_object_expression_error(node, program_,
                [&](const Expr& operand, bool decay) { return type(operand, decay); },
                [&](const Expr& operand) { return object_lvalue(operand); }, use)) {
            error(issue->location, issue->message);
            co_return;
        }
        if (node.kind == Expr::Kind::Unary && node.text == "&" && node.left &&
            register_designator(*node.left)) {
            error(node.location, "a register object has no address");
            co_return;
        }
        if (node.kind == Expr::Kind::Binary && node.text == "index" && node.left && node.right) {
            const auto base = type(*node.left);
            if (base && base->kind == Type::Kind::Vector && !base->scalable) {
                const auto probe = co_await probe_(*node.right, types_.local_types);
                const auto& value = probe.value;
                if (value && (integer_negative(value->value,
                        evaluation_integer_type(builtin_type(value->type), program_.address_bits)) ||
                        value->value.high != 0 || value->value.low >=
                            (base->lanes ? base->lanes : std::numeric_limits<std::uint32_t>::max())))
                    error(node.right->location, "fixed-vector lane index is out of range");
                else if (phase_ == SourceValidationPhase::Definition && (value || node.rare->known_vector_lane))
                    node.rare.edit().known_vector_lane = value ? std::optional(static_cast<std::uint32_t>(value->value.low))
                                                               : std::nullopt;
            }
        }
        if (!valid_) co_return;
        if (node.kind == Expr::Kind::Quote) {
            if (const auto* argument = invalid_unquote_argument(node,
                    [&](const Expr& operand) { return type(operand); }))
                error(argument->location, "$::unquote requires a token value or syntax node");
        } else if (node.kind == Expr::Kind::Sizeof || node.kind == Expr::Kind::Alignof) {
            const auto queried = node.type ? node.type : node.left ? type(*node.left, false) : nullptr;
            if (const auto* reason = source_layout_query_error(node, queried, program_,
                         [&](const Expr& operand) { return type(operand, false); }))
                error(node.location, reason);
        } else if (node.kind == Expr::Kind::Offsetof) {
            if (const auto issue = source_offsetof_error(node, program_)) error(issue->location, issue->message);
        } else if (node.kind == Expr::Kind::Cast && node.left) {
            co_await conversion(*node.left, node.type, "cast", SourceConversion::Explicit);
        } else if (node.kind == Expr::Kind::CompoundLiteral && node.type && node.left) {
            object_type(node.type, node.location);
            co_await initializer(*node.left, node.type, nullptr, false, true);
        } else if (node.kind == Expr::Kind::Assign && node.left && node.right) {
            const auto destination = type(*node.left, false);
            co_await conversion(*node.right, destination, "assignment", SourceConversion::Implicit, node.text != "=");
        } else if (node.kind == Expr::Kind::Conditional && node.left && node.right && node.third) {
            const auto selector = type(*node.left), yes = type(*node.right), no = type(*node.third);
            if (selector && !is_scalar(selector) && !vector_conditional(selector, yes, no))
                error(node.location, (is_meta_type(selector) || is_meta_type(yes) || is_meta_type(no))
                    ? "conditional meta selector must be scalar" : "conditional selector must be scalar");
        } else if (node.kind == Expr::Kind::Call && !intrinsic(node)) {
            if (staging_intrinsic(node) != StagingIntrinsic::None || patch_intrinsic(node)) co_return;
            auto signature = node.left ? type(*node.left) : nullptr;
            if (signature && signature->kind == Type::Kind::Pointer) signature = signature->pointee;
            if (signature && signature->kind != Type::Kind::Function) {
                error(node.location, "called expression does not have a function type");
                co_return;
            }
            const auto* callable = signature && signature->kind == Type::Kind::Function
                ? signature->function.get() : nullptr;
            if (callable) {
                const bool meta_interface = is_meta_type(callable->result) ||
                    std::any_of(callable->parameters.begin(), callable->parameters.end(),
                        [](const ParameterDecl& parameter) { return is_meta_type(parameter.type); });
                if (node.arguments.size() < callable->parameters.size() ||
                    (!callable->variadic && node.arguments.size() != callable->parameters.size()))
                    error(node.location, meta_interface ? "meta helper call has an invalid argument count"
                        : "function call requires " + std::to_string(callable->parameters.size()) +
                            (callable->variadic ? " or more" : "") + " arguments");
                for (std::size_t index = 0; index < node.arguments.size(); ++index) {
                    if (index < callable->parameters.size()) {
                        const auto& argument = *node.arguments[index];
                        const auto& parameter = callable->parameters[index];
                        if (parameter.mode == ParameterMode::Out && discard_expression(argument)) continue;
                        const auto actual = type(argument, false);
                        // Out arguments supply no input value, so even their
                        // record type need not match the parameter cell.
                        if (parameter.mode != ParameterMode::Out || is_meta_type(actual) || is_meta_type(parameter.type))
                            co_await conversion(argument, parameter.type, "call argument");
                        if (parameter.mode != ParameterMode::In && actual &&
                            actual->kind != Type::Kind::Generic && !is_meta_type(actual)) {
                            check_register_write(argument);
                            if (actual->is_const || actual->kind == Type::Kind::Array ||
                                actual->kind == Type::Kind::Function || !object_lvalue(argument)) {
                                if (valid_) error(argument.location, result_argument_error(parameter.mode));
                            } else {
                                record_conversion(parameter.type, actual, argument.location, "parameter copy-out");
                                if (valid_)
                                    if (const auto reason = source_conversion_error(parameter.type, actual,
                                            SourceConversion::Implicit, false, &program_))
                                        error(argument.location, *reason + " in parameter copy-out");
                            }
                        }
                    } else {
                        const auto actual = type(*node.arguments[index]);
                        if (is_meta_type(actual))
                            error(node.arguments[index]->location, "meta values cannot enter variadic arguments");
                        else if (const auto* reason = source_value_error(actual))
                            error(node.arguments[index]->location, std::string(reason) + " in variadic argument");
                    }
                }
            } else {
                for (const auto& argument : node.arguments)
                    if (is_meta_type(type(*argument)))
                        error(argument->location, "meta argument requires a visible typed helper interface");
            }
        }
        if (valid_) {
            bool deferred{};
            if (const auto* reason = co_await source_operator_error_async(node, program_,
                    [&](const Expr& operand) { return type(operand); },
                    [&](Expr& operand) -> EvaluationTask<bool> {
                        auto probe = co_await probe_(operand, types_.local_types);
                        deferred = probe.needs_invocation_context;
                        auto& value = probe.value;
                        if (value && value->value != UInt128{}) value.reset();
                        operand.evaluated_integer = value;
                        co_return value.has_value();
                    }))
                if (!deferred) error(node.location, reason);
        }
        if (valid_) co_await lane_scalar_async(node);
    }

    // A scalar beside a vector takes the type of the lanes, so it must be
    // known to keep its value there, whatever the sign of an integer. A
    // shift count only selects the shift.
    EvaluationTask<void> lane_scalar_async(const Expr& node) {
        const bool conditional = node.kind == Expr::Kind::Conditional;
        const bool compound = node.kind == Expr::Kind::Assign && node.text != "=";
        if ((!conditional && !compound && node.kind != Expr::Kind::Binary) || node.text == "index" ||
            node.text == "member" || node.text == "pointer_member") co_return;
        const auto* first = conditional ? node.right.get() : node.left.get();
        const auto* second = conditional ? node.third.get() : node.right.get();
        if (!first || !second) co_return;
        const auto left = type(*first), right = type(*second);
        if (is_vector(left) == is_vector(right) ||
            (is_vector(left) && (node.text.starts_with("<<") || node.text.starts_with(">>")))) co_return;
        const auto& scalar = is_vector(left) ? *second : *first;
        const auto& from = is_vector(left) ? right : left;
        const auto& element = (is_vector(left) ? left : right)->element;
        const auto source = arithmetic_type(from, program_.address_bits);
        const auto lane = arithmetic_type(element, program_.address_bits);
        if (!source || !lane) co_return;
        const auto bits = source->integer.bits - source->integer.is_signed;
        if (source->floating ? lane->floating && source->rank <= lane->rank
                : lane->floating ? bits <= lane->precision : source->integer.bits <= lane->integer.bits) co_return;
        std::optional<EvalValue> value;
        if (!source->floating) {
            const auto probe = co_await probe_(scalar, types_.local_types);
            if (probe.needs_invocation_context) co_return;
            if (probe.value) value = EvalValue{probe.value->value, builtin_type(probe.value->type)};
        } else if (lane->floating) {
            const auto* literal = &scalar;
            while (literal->left && (literal->kind == Expr::Kind::Parenthesized ||
                   (literal->kind == Expr::Kind::Unary && (literal->text == "-" || literal->text == "+"))))
                literal = literal->left.get();
            if (literal->kind == Expr::Kind::Floating) value = parse_floating_value(*literal, program_.address_bits);
        }
        auto other = *lane;
        other.integer.is_signed = !other.integer.is_signed;
        if (value && (constant_fits(*value, *lane, program_) || constant_fits(*value, other, program_))) co_return;
        const auto name = type_name(element);
        error(scalar.location, "a scalar of type '" + type_name(from) + "' may not keep its value in lanes of type '" +
            name + "'; cast it to '" + name + "'");
    }

    bool invocation_dependent_case(const Expr& node) {
        if (!evaluation_only(function_)) return false;
        std::vector<const Expr*> pending{&node};
        while (!pending.empty()) {
            const auto& current = *pending.back();
            pending.pop_back();
            if (current.kind == Expr::Kind::Name &&
                std::any_of(types_.local_types.begin(), types_.local_types.end(),
                    [&](const auto& local) { return local.first == name_key(current); })) return true;
            if (current.kind == Expr::Kind::Sizeof || current.kind == Expr::Kind::Alignof ||
                atomic_builtin(current) == AtomicBuiltin::IsLockFree) {
                // Layout operands do not read their cells. A VLA's sizeof is
                // the exception: its captured extent belongs to this invocation.
                if (current.kind == Expr::Kind::Sizeof) {
                    auto queried = current.type ? current.type
                        : current.left ? type(*current.left, false) : TypePtr{};
                    for (; queried && queried->kind == Type::Kind::Array; queried = queried->element)
                        if (queried->lanes == 0 &&
                            queried->array_extent_dependency != Type::ArrayExtentDependency::ExpansionContext)
                            return true;
                }
                continue;
            }
            // Preserve the original preorder and opaque layout edges. This is
            // dependency classification, not execution or a cached source proof.
            for (auto argument = current.rare->generic_arguments.rbegin(); argument != current.rare->generic_arguments.rend(); ++argument)
                if (argument->value) pending.push_back(argument->value.get());
            for (auto argument = current.arguments.rbegin(); argument != current.arguments.rend(); ++argument)
                pending.push_back(argument->get());
            if (current.third) pending.push_back(current.third.get());
            if (current.right) pending.push_back(current.right.get());
            if (current.left) pending.push_back(current.left.get());
        }
        return false;
    }

    EvaluationTask<void> case_label(Statement& node) {
        if (!valid_ || !node.expression || switches_.empty()) co_return;
        const auto label = type(*node.expression);
        if (label && !is_integer(label)) {
            error(node.location, "case requires an integer constant expression");
            co_return;
        }
        const auto named = named_enumeration(*node.expression, [&](const Expr& value) { return type(value); });
        // The definition/invocation timing of translation-only dependent cases
        // is still a language-design question. Preserve the existing reached
        // evaluator path; do not impose a new definition-time restriction here.
        if (invocation_dependent_case(*node.expression)) co_return;
        const auto probe = co_await constant_(*node.expression, types_.local_types, {});
        if (probe.needs_invocation_context) co_return;
        const auto& value = probe.value;
        if (!value) {
            error(node.location, "case requires a translation-time integer constant");
            co_return;
        }
        auto& owner = switches_.back();
        if (owner.type.bits != 0) {
            const auto from = evaluation_integer_type(builtin_type(value->type), program_.address_bits);
            const auto converted = convert_integer(value->value, from, owner.type);
            if (convert_integer(converted, owner.type, from) != value->value ||
                integer_negative(converted, owner.type) != integer_negative(value->value, from)) {
                error(node.location, "case value is not representable in the promoted selector type");
                co_return;
            }
            if (std::find(owner.values.begin(), owner.values.end(), converted) != owner.values.end()) {
                error(node.location, "duplicate case value in switch");
                co_return;
            }
            owner.values.push_back(converted);
        }
        // Selection precedes block storage, so retain type-only lexical results
        // in the evaluator's invocation context. Only runtime cases are folded
        // in the AST; translation-only source may run in another expansion.
        case_value_(node, *value);
        if (!evaluation_only(function_))
            // A value of an enumeration keeps its type for -Wenum-conversion.
            replace_eval_value(node.expression, EvalValue{value->value,
                named && named->builtin == value->type ? named : builtin_type(value->type)});
    }

    bool direct_goto(const Expr& target) {
        if (target.kind != Expr::Kind::Name || target.text.find("::") != std::string::npos ||
            (target.name_context && target.name_context->label_address)) return false;
        const auto binding = resolved_label_binding(NameUse(target));
        const NameKey key(target.text, target.location);
        const auto found = labels_.find(target.text);
        if (found != labels_.end()) {
            for (const auto* candidate : found->second)
                if (label_matches(*candidate, key, binding)) return true;
        }
        if (binding.kind == LabelBinding::Kind::Reference)
            error(target.location, "goto target does not name a visible label in its retained source binding");
        return false;
    }

    EvaluationTask<void> statement(Statement& node) {
        if (!valid_) co_return;
        // Control ownership is source legality, not an execution effect.
        // Check it even in unused helpers and untaken branches that disappear
        // before runtime lowering. Case/default bind to the nearest switch;
        // a nested loop does not create a new switch-label namespace.
        if (node.kind == Statement::Kind::Break && loop_depth_ == 0 && switches_.empty())
            error(node.location, "break has no enclosing loop or switch");
        if (node.kind == Statement::Kind::Continue && loop_depth_ == 0)
            error(node.location, "continue has no enclosing loop");
        if (node.kind == Statement::Kind::Case || node.kind == Statement::Kind::Default) {
            if (switches_.empty()) {
                error(node.location, "case/default has no enclosing switch");
            } else if (node.kind == Statement::Kind::Default) {
                if (switches_.back().has_default) error(node.location, "duplicate default label in switch");
                switches_.back().has_default = true;
            }
            if (!switches_.empty() && variable_arrays_.size() > switches_.back().variable_arrays)
                error(node.location, std::string(node.kind == Statement::Kind::Case ? "case" : "default") +
                    " label would enter the scope of variable-length array '" +
                    variable_arrays_[switches_.back().variable_arrays]->name + "'");
        }
        if (!valid_) co_return;
        const auto saved = types_.local_types.size();
        const auto saved_arrays = variable_arrays_.size();
        const bool scoped = node.kind == Statement::Kind::Compound || node.kind == Statement::Kind::For;
        if (node.kind == Statement::Kind::For && node.first) co_await statement(*node.first);
        if (node.declaration) {
            auto& declaration = *node.declaration;
            if (contains_meta_type(declaration.type) && !is_meta_type(declaration.type))
                error(declaration.location, "meta values cannot have runtime local storage");
            object_type(declaration.type, declaration.location);
            // Complete inferred extents in this validation's lexical types, not
            // in a shared AST that may be reused by another expansion/model.
            const auto destination = clone_type(declaration.type);
            types_.local_types.emplace_back(name_key(declaration), destination);
            forget_types();
            if (declaration.storage_register) {
                if (destination && (destination->kind == Type::Kind::Array ||
                                    destination->kind == Type::Kind::Record))
                    error(declaration.location,
                          "an aggregate object cannot be bound to a machine register");
                std::string_view read_only;
                if (declaration.location_name && !function_.attribute("naked") &&
                    program_.managed_read_only_register && program_.managed_read_only_register(*declaration.location_name)) {
                    read_only = *declaration.location_name;
                    if (declaration.initializer)
                        error(declaration.location, "cannot write read-only register '" + std::string(read_only) + "'");
                }
                register_locals_.emplace(name_key(declaration), read_only);
            }
            if (is_meta_type(declaration.type) &&
                (declaration.type->is_volatile || declaration.type->is_atomic ||
                 declaration.storage_static || declaration.storage_register || declaration.storage_stack ||
                 declaration.location_name || std::any_of(declaration.attributes.begin(), declaration.attributes.end(),
                     [](const Attribute& attribute) { return attribute.name != "maybe_unused"; })))
                error(declaration.location,
                    "meta cells require automatic translation-only storage without runtime qualifiers");
            // Local alignment is a required source constraint, not an effect
            // of entering this block or retaining a runtime function. Resolve
            // it with this lexical environment before meta-helper erasure.
            for (const auto& attribute : declaration.attributes) {
                if (attribute.name != "aligned" || !valid_) continue;
                if (attribute.arguments.size() != 1 || !attribute.expression_argument) {
                    error(attribute.location, "aligned on a local object requires one integer argument");
                    break;
                }
                co_await expression_async(*attribute.expression_argument);
                if (!valid_) break;
                const auto probe = co_await constant_(*attribute.expression_argument, types_.local_types, {});
                if (probe.needs_invocation_context) continue;
                const auto& value = probe.value;
                if (!value) {
                    error(attribute.location, "aligned argument must be an integer constant");
                    break;
                }
                const auto alignment = alignment_value(*value);
                if (!alignment) {
                    error(attribute.location,
                        "aligned argument must be a positive power-of-two integer constant");
                    break;
                }
                if (!evaluation_only(function_))
                    declaration.explicit_alignment = std::max(declaration.explicit_alignment, *alignment);
            }
            if (declaration.dynamic_array_bound) {
                co_await expression_async(*declaration.dynamic_array_bound);
                const auto bound = type(*declaration.dynamic_array_bound);
                if (bound && !is_integer(bound))
                    error(declaration.location, "array bound must have an integer type");
            }
            if (declaration.initializer) {
                co_await expression_async(*declaration.initializer);
                const auto source = type(*declaration.initializer);
                const bool static_bytes = declaration.storage_static && source && destination &&
                    source->kind == Type::Kind::Bytes && destination->kind == Type::Kind::Array &&
                    destination->element && destination->element->kind == Type::Kind::Builtin &&
                    destination->element->builtin == BuiltinType::U8;
                if (!static_bytes) co_await initializer(*declaration.initializer, destination,
                    &declaration, declaration.storage_static);
                else {
                    const auto proof = co_await static_initializer_(*declaration.initializer,
                        types_.local_types, destination);
                    if (!proof.valid && !proof.needs_invocation_context)
                        error(declaration.initializer->location, "static byte array requires a translation-time byte value");
                    else if (proof.needs_invocation_context && !destination->lanes)
                        destination->array_extent_dependency = Type::ArrayExtentDependency::ExpansionContext;
                }
            }
        }
        if (node.expression) {
            // A bare local label wins over ordinary expression lookup.
            const bool direct = node.kind == Statement::Kind::Goto && direct_goto(*node.expression);
            if (!direct) {
                co_await expression_async(*node.expression);
                if (valid_ && node.kind == Statement::Kind::Goto && !is_label_type(type(*node.expression))) {
                    const auto target = type(*node.expression, false);
                    if (!target || target->kind != Type::Kind::Function || !function_.attribute("naked"))
                        error(node.expression->location, target && target->kind == Type::Kind::Function
                            ? "goto to a function requires a naked body; use [[musttail]] in managed code"
                            : "goto target does not name a visible label or label-valued expression");
                }
            }
        }
        if (node.declaration && node.declaration->dynamic_array_bound)
            variable_arrays_.push_back(node.declaration.get());
        if (node.kind == Statement::Kind::Case) co_await case_label(node);
        if (node.kind == Statement::Kind::StaticAssert && node.expression) {
            const auto condition = type(*node.expression);
            if (condition && !is_integer(condition) && !is_floating(condition))
                error(node.expression->location,
                    "$::static_assert condition must have a scalar arithmetic type");
        }
        if (node.kind == Statement::Kind::Return) {
            if (node.expression) {
                const auto source = type(*node.expression);
                // Void forwarding has no value. All other source/target void
                // mismatches are invalid even when this return never executes.
                if (source && function_.return_type && source->kind != Type::Kind::Generic &&
                    is_void_type(source) != is_void_type(function_.return_type))
                    error(node.location, is_void_type(function_.return_type)
                        ? "void function cannot return a value"
                        : "non-void function cannot return a void expression");
                if (valid_) co_await conversion(*node.expression, function_.return_type, "return");
            }
            else if (is_meta_type(function_.return_type)) error(node.location, "meta helper must return a value");
            else if (function_.return_type && !(function_.return_type->kind == Type::Kind::Builtin &&
                     function_.return_type->builtin == BuiltinType::Void))
                error(node.location, "non-void function must return a value");
        }
        if (node.condition) {
            co_await expression_async(*node.condition);
            const auto condition = type(*node.condition);
            if (condition && (node.kind == Statement::Kind::Switch ? !is_integer(condition) : !is_scalar(condition)))
                error(node.condition->location, node.kind == Statement::Kind::Switch
                    ? "switch condition must have an integer type" : "condition must be scalar");
        }
        for (const auto& increment : node.increments) co_await expression_async(*increment);
        const bool loop = node.kind == Statement::Kind::While ||
            node.kind == Statement::Kind::DoWhile || node.kind == Statement::Kind::For;
        if (loop) ++loop_depth_;
        if (node.kind == Statement::Kind::Switch) {
            const auto selector = node.condition ? type(*node.condition) : TypePtr{};
            switches_.push_back({selector ? promote_integer(evaluation_integer_type(selector, program_.address_bits))
                                         : IntegerType{}, false, {}, variable_arrays_.size()});
        }
        for (const auto& child : node.statements) co_await statement(*child);
        if (node.first && node.kind != Statement::Kind::For) co_await statement(*node.first);
        if (node.second) co_await statement(*node.second);
        if (node.kind == Statement::Kind::Switch) switches_.pop_back();
        if (loop) --loop_depth_;
        if (scoped) {
            types_.local_types.resize(saved);
            variable_arrays_.resize(saved_arrays);
        }
        forget_types();
    }

    Program& program_;
    const FunctionDecl& function_;
    Report report_;
    Constant constant_;
    Probe probe_;
    CaseValue case_value_;
    InitializerValue initializer_value_;
    StaticInitializer static_initializer_;
    std::function<void(const Expr&)> projection_;
    GenericExpansionState types_;
    SourceTypeMemo types_memo_;
    unsigned expression_depth_{};
    // The binding name is present only for read-only views.
    NameMap<std::string_view> register_locals_;
    std::unordered_map<std::string, std::vector<const Statement*>> labels_;
    unsigned loop_depth_{};
    struct Switch {
        IntegerType type;
        bool has_default{};
        std::vector<UInt128> values;
        // The variable-length arrays in scope at the switch statement.
        std::size_t variable_arrays{};
    };
    std::vector<Switch> switches_;
    // The variable-length arrays in scope, in declaration order.
    std::vector<const VariableDecl*> variable_arrays_;
    bool valid_{true};
    SourceValidationPhase phase_;
};

} // namespace

EvaluationTask<bool> Evaluator::validate_source_body_async(const FunctionDecl& original,
    SourceValidationPhase phase) {
    if (!(co_await validate_generic_definitions_async())) co_return false;
    auto definition = phase == SourceValidationPhase::Definition && evaluation_only(original)
        ? copy_evaluation_declaration(original) : nullptr;
    const auto& function = definition ? *definition : original;
    const auto previous_phase = validation_phase_;
    validation_phase_ = phase;
    if (phase == SourceValidationPhase::Definition) reset_record_views();
    const auto* previous_function = current_function_;
    auto previous_namespace = std::move(current_namespace_);
    current_function_ = &function;
    current_namespace_ = function.source_namespace;
    if (!(co_await prepare_bound_types_async(function, phase))) {
        validation_phase_ = previous_phase;
        current_function_ = previous_function;
        current_namespace_ = std::move(previous_namespace);
        co_return false;
    }
    // Required constraints share capabilities/resources through isolated
    // probes. A missing invocation context is not an invented constant.
    SourceTypeValidator validator(program_, function,
        [&](SourceLocation at, EvaluationError message) { fail(at, std::move(message)); },
        [&](const Expr& source, std::span<const std::pair<NameKey, TypePtr>> types,
            const TypePtr& destination)
            -> EvaluationTask<SourceConstantProbe> {
            SourceConstantProbe result;
            result.value = co_await probe_integer_async(source, types,
                phase == SourceValidationPhase::Definition ? &result.needs_invocation_context : nullptr,
                true, destination);
            co_return result;
        },
        [&](const Expr& source, std::span<const std::pair<NameKey, TypePtr>> types)
            -> EvaluationTask<SourceConstantProbe> {
            SourceConstantProbe result;
            result.value = co_await probe_integer_async(source, types,
                phase == SourceValidationPhase::Definition ? &result.needs_invocation_context : nullptr);
            co_return result;
        },
        [&](const Statement& source, Expr::IntegerConstant value) {
            if (phase == SourceValidationPhase::Invocation) validated_cases_[&source] = value;
        },
        [&](const VariableDecl& declaration, PreparedObjectInitializer value) {
            if (phase == SourceValidationPhase::Invocation)
                validated_initializers_[&declaration] = std::move(value);
        },
        [&](const Expr& source, std::span<const std::pair<NameKey, TypePtr>> types,
            const TypePtr& destination) -> EvaluationTask<SourceInitializerProbe> {
            co_return co_await probe_initializer_async(source, types, destination,
                phase == SourceValidationPhase::Definition);
        }, phase, [&](const Expr& node) {
            // Only retain nodes in the concrete, validated function body.
            // Temporary expressions used by probes can reuse addresses.
            projections_.try_emplace(&node);
        });
    const bool valid = co_await validator.run_async();
    if (valid && phase == SourceValidationPhase::Definition && !resource_exhausted_ && !context_unavailable_) {
        // Only context-free definition proofs may survive helper erasure.
        // Deferred expressions stay intact; invocation preparation never
        // publishes its record copies into the source declaration table.
        for (const auto& [key, view] : *record_views_) {
            if (!key.identity || key.identity->function_scope != function.function_scope) continue;
            const auto position = program_.record_index.declaration(program_, key);
            if (position && program_.records[*position].complete)
                program_.records[*position] = copy_evaluation_declaration(*view.definition);
        }
    }
    validation_phase_ = previous_phase;
    current_function_ = previous_function;
    current_namespace_ = std::move(previous_namespace);
    co_return valid && !resource_exhausted_ && !context_unavailable_;
}

const RecordMemberDecl* Evaluator::selected_record_member(
    const Expr& expression, TypePtr* owner_type) {
    return source_record_member(expression, program_,
        [&](const Expr& operand) { return expression_type(operand, false); }, owner_type);
}

EvaluationTask<bool> Evaluator::validate_control_intrinsic_async(const Expr& node) {
    if (control_intrinsic(node) == ControlIntrinsic::None) co_return true;
    std::vector<std::pair<NameKey, TypePtr>> locals;
    for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
        for (const auto& [name, cell] : scopes_[scope])
            locals.emplace_back(name, cell.value.type);
    if (const auto issue = co_await source_control_intrinsic_error_async(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
            [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                SourceConstantProbe result;
                result.value = co_await probe_integer_async(operand, locals, nullptr, true);
                co_return result;
            })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    co_return !resource_exhausted_ && !context_unavailable_;
}

EvaluationTask<bool> Evaluator::validate_patch_constraints_async(const Expr& node, SourcePatchOperand patch_operand) {
    if (!patch_intrinsic(node) || node.arguments.empty() || node.arguments.size() > 2) co_return true;
    std::vector<std::pair<NameKey, TypePtr>> locals;
    for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
        for (const auto& [name, cell] : scopes_[scope])
            locals.emplace_back(name, cell.value.type);
    if (const auto issue = co_await source_patch_sink_error_async(node, program_, current_function_,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
            [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                SourceConstantProbe result;
                result.value = co_await probe_integer_async(operand, locals, nullptr, true);
                co_return result;
            })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (const auto issue = co_await source_patch_initial_error_async(node, program_, patch_operand,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
            [&](const Expr& operand, const TypePtr& destination) -> EvaluationTask<SourceInitializerProbe> {
                co_return co_await probe_initializer_async(operand, locals, destination, false);
            })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    co_return !resource_exhausted_ && !context_unavailable_;
}

EvaluationTask<bool> Evaluator::validate_atomic_intrinsic_async(const Expr& node) {
    if (atomic_builtin(node) == AtomicBuiltin::None) co_return true;
    std::vector<std::pair<NameKey, TypePtr>> locals;
    for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
        for (const auto& [name, cell] : scopes_[scope])
            locals.emplace_back(name, cell.value.type);
    if (const auto issue = co_await source_atomic_intrinsic_error_async(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
            [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                SourceConstantProbe result;
                result.value = co_await probe_integer_async(operand, locals);
                co_return result;
            })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    co_return !resource_exhausted_ && !context_unavailable_;
}

// Required folding must not discard malformed syntax in an untaken arm.
// This validates the scalar expression boundary without executing calls
// or arithmetic (division by zero in a short-circuited arm is permitted).
EvaluationTask<bool> Evaluator::validate_constant_lane_index_async(const Expr& node) {
    if (node.kind != Expr::Kind::Binary || node.text != "index" ||
        !node.left || !node.right) co_return true;
    const auto base = expression_type(*node.left);
    if (!base || base->kind != Type::Kind::Vector || base->scalable) co_return true;
    std::vector<std::pair<NameKey, TypePtr>> locals;
    for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
        for (const auto& [name, cell] : scopes_[scope])
            locals.emplace_back(name, cell.value.type);
    const auto value = co_await probe_integer_async(*node.right, locals);
    if (resource_exhausted_ || context_unavailable_) co_return false;
    if (!value || (!integer_negative(value->value,
            evaluation_integer_type(builtin_type(value->type), program_.address_bits)) &&
            value->value.high == 0 && value->value.low <
                (base->lanes ? base->lanes : std::numeric_limits<std::uint32_t>::max()))) co_return true;
    fail(node.right->location, "fixed-vector lane index is out of range");
    co_return false;
}

EvaluationTask<std::optional<Expr::IntegerConstant>> Evaluator::null_integer_async(const Expr& source) {
    std::vector<std::pair<NameKey, TypePtr>> locals;
    for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
        for (const auto& [name, cell] : scopes_[scope])
            locals.emplace_back(name, cell.value.type);
    const auto value = co_await probe_integer_async(source, locals);
    if (value && value->value == UInt128{}) co_return value;
    co_return std::nullopt;
}

EvaluationTask<bool> Evaluator::retain_null_integer_async(Expr& source) {
    source.evaluated_integer = (co_await null_integer_async(source));
    co_return source.evaluated_integer.has_value();
}

// The conversion of `source`, of type `from`, to `destination`; a null
// pointer constant converts to every pointer type.
EvaluationTask<std::optional<std::string>> Evaluator::conversion_error_async(const Expr& source,
    const TypePtr& from, const TypePtr& destination, SourceConversion kind) {
    auto reason = source_conversion_error(from, destination, kind,
        source_function_designator(source, [&](const Expr& node, bool decay) {
            return expression_type(node, decay);
        }), &program_);
    if (const auto* zero = reason ? null_pointer_operand(source, from, destination,
            [&](const Expr& operand) { return expression_type(operand); }) : nullptr)
        if ((co_await null_integer_async(*zero)).has_value()) reason.reset();
    co_return reason;
}

// Source conversion constraints of a cast or a plain assignment.
EvaluationTask<std::optional<std::string>> Evaluator::expression_conversion_error_async(const Expr& node) {
    if (node.kind == Expr::Kind::Cast && node.left)
        co_return co_await conversion_error_async(*node.left, expression_type(*node.left), node.type,
            SourceConversion::Explicit);
    if (node.kind == Expr::Kind::Assign && node.text == "=" && node.left && node.right)
        co_return co_await conversion_error_async(*node.right, expression_type(*node.right),
            expression_type(*node.left, false));
    co_return std::nullopt;
}

TypePtr Evaluator::call_signature(const Expr& node) {
    auto type = node.left ? expression_type(*node.left) : TypePtr{};
    if (type && type->kind == Type::Kind::Pointer) type = type->pointee;
    return type && type->kind == Type::Kind::Function && type->function ? type : TypePtr{};
}

EvaluationTask<bool> Evaluator::validate_call_arguments_async(const Expr& node, const FunctionType& signature) {
    if (node.arguments.size() < signature.parameters.size() ||
        (!signature.variadic && node.arguments.size() != signature.parameters.size())) {
        fail(node.location, "function call has an invalid argument count");
        co_return false;
    }
    for (std::size_t index = 0; index < node.arguments.size(); ++index) {
        const auto& argument = *node.arguments[index];
        const auto from = expression_type(argument);
        if (index >= signature.parameters.size()) {
            if (is_meta_type(from)) {
                fail(argument.location, "meta values cannot enter variadic arguments");
                co_return false;
            }
            if (const auto* reason = source_value_error(from)) {
                fail(argument.location, std::string(reason) + " in variadic argument");
                co_return false;
            }
            continue;
        }
        const auto& parameter = signature.parameters[index];
        const auto& to = parameter.type;
        if (parameter.mode != ParameterMode::Out)
            if (const auto* reason = source_value_error(from)) {
                fail(argument.location, std::string(reason) + " in call argument");
                co_return false;
            }
        const auto pointer_compatible = [&]() -> EvaluationTask<bool> {
            if (!from || !to || from->kind != Type::Kind::Pointer ||
                to->kind != Type::Kind::Pointer || !from->pointee || !to->pointee)
                co_return false;
            if (!address_space_convertible(from->address_space, to->address_space)) co_return false;
            if (pointer_resolver_ && direct_function(argument))
                co_return (co_await resolve_pointer_async(clone_expr(argument), to)).has_value();
            co_return compare_pointee(from->pointee, to->pointee) != PointeeCompatibility::Incompatible;
        };
        bool compatible = from && to &&
            (((is_integer(from) || is_floating(from)) &&
              (is_integer(to) || is_floating(to))) ||
             (is_meta_type(from) && from->kind == to->kind) ||
             (from->kind == Type::Kind::Pointer && to->kind == Type::Kind::Builtin &&
              to->builtin == BuiltinType::Bool) ||
             compare_source_types(callable_parameter_type(from, parameter.mode),
                       callable_parameter_type(to, parameter.mode)) != TypeComparison::Different);
        if (!compatible && from && to) compatible = co_await pointer_compatible();
        if (!compatible && from && to)
            if (const auto* zero = null_pointer_operand(argument, from, to,
                    [&](const Expr& operand) { return expression_type(operand); }))
                compatible = (co_await null_integer_async(*zero)).has_value();
        if (!compatible && from && to)
            compatible = is_vector(to) && !to->scalable &&
                ((is_vector(from) && !from->scalable && compatible_vector_shape(from, to) &&
                  (is_integer(from->element) || is_floating(from->element))) ||
                 is_integer(from) || is_floating(from));
        if (resource_exhausted_ || context_unavailable_) co_return false;
        // An out actual supplies no input value. Its source expression
        // still has to be valid; a modifiable lvalue also receives copy-out.
        if (!compatible && (parameter.mode != ParameterMode::Out ||
                            is_meta_type(from) || is_meta_type(to))) {
            const auto reason = implicit_address_conversion_error(from, to);
            fail(argument.location, reason ? *reason + " in call argument"
                : "unsupported or incompatible argument type in required expression");
            co_return false;
        }
        const auto object = expression_type(argument, false);
        if (parameter.mode != ParameterMode::In && object && object->kind != Type::Kind::Generic &&
            !is_meta_type(object) && (object->is_const || object->kind == Type::Kind::Array ||
            object->kind == Type::Kind::Function || !translation_lvalue(argument))) {
            fail(argument.location, result_argument_error(parameter.mode));
            co_return false;
        }
        if (parameter.mode != ParameterMode::In && object && !object->is_const &&
            object->kind != Type::Kind::Array && object->kind != Type::Kind::Function &&
            translation_lvalue(argument)) {
            if ((to->kind == Type::Kind::Record || object->kind == Type::Kind::Record) &&
                (to->kind != object->kind || to->is_union != object->is_union ||
                 to->nominal_key() != object->nominal_key())) {
                fail(argument.location, "a record value requires the same nominal record type in parameter copy-out");
                co_return false;
            }
            if (const auto reason = source_conversion_error(to, object, SourceConversion::Implicit,
                    false, &program_)) {
                fail(argument.location, *reason + " in parameter copy-out");
                co_return false;
            }
        }
    }
    co_return true;
}

EvaluationTask<bool> Evaluator::validate_unevaluated_constraints_async(const Expr& node, bool ordinary_names,
                                                           SourcePatchOperand patch_operand,
                                                           bool direct_callee,
                                                           SourceExpressionUse use) {
    if (use == SourceExpressionUse::Discard) co_return true;
    if (const auto* reason = source_literal_error(node, program_.address_bits)) {
        fail(node.location, literal_diagnostic(node, reason));
        co_return false;
    }
    if (const auto issue = source_patch_intrinsic_error(node, program_, current_function_,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (const auto issue = source_staging_intrinsic_error(node,
            [&](const Expr& operand) { return expression_type(operand); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (ordinary_names) {
        if (const auto reason = source_name_error(node, program_, current_function_,
                [&](const Expr& operand) { return expression_type(operand, false); }, direct_callee)) {
            fail(node.location, *reason);
            co_return false;
        }
    }
    if (const auto* reason = source_meta_expression_error(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(node.location, reason);
        co_return false;
    }
    if (const auto issue = source_object_expression_error(node, program_,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
            [&](const Expr& operand) { return translation_lvalue(operand); }, use)) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (!(co_await validate_constant_lane_index_async(node))) co_return false;
    if (const auto reason = co_await expression_conversion_error_async(node)) {
        fail(node.location, *reason);
        co_return false;
    }
    if (const auto* reason = co_await source_operator_error_async(node, program_,
            [&](const Expr& operand) { return expression_type(operand); },
            [&](Expr& operand) -> EvaluationTask<bool> {
                co_return co_await retain_null_integer_async(operand);
            })) {
        fail(node.location, reason);
        co_return false;
    }
    if (resource_exhausted_ || context_unavailable_) co_return false;
    if (node.left && !(co_await validate_unevaluated_constraints_async(*node.left, ordinary_names,
            node.kind == Expr::Kind::Parenthesized ? patch_operand : SourcePatchOperand{},
            node.kind == Expr::Kind::Call || (direct_callee && node.kind == Expr::Kind::Parenthesized),
            source_left_use(node, use)))) co_return false;
    const bool member = node.kind == Expr::Kind::Binary &&
        (node.text == "member" || node.text == "pointer_member");
    if (node.right && !member && !(co_await validate_unevaluated_constraints_async(*node.right, ordinary_names))) co_return false;
    if (node.third && !(co_await validate_unevaluated_constraints_async(*node.third, ordinary_names))) co_return false;
    std::vector<EvaluationInstructionOperand> instruction_operands(source_instruction_call(node) ? node.arguments.size() : 0);
    for (std::size_t index = 0; index < node.arguments.size(); ++index) {
        const auto& argument = node.arguments[index];
        if (!(co_await validate_unevaluated_constraints_async(*argument,
                ordinary_names && source_argument_names(node, *argument),
                {source_instruction_call(node) ? &node : nullptr, index,
                    source_instruction_call(node) ? &instruction_operands[index] : nullptr}, false,
                source_argument_use(node, index, [&](const Expr& operand) { return expression_type(operand); })))) co_return false;
    }
    for (const auto& entry : node.initializer_entries)
        if (entry.value && !(co_await validate_unevaluated_constraints_async(*entry.value, ordinary_names))) co_return false;
    if (node.kind == Expr::Kind::Quote) {
        if (const auto* argument = invalid_unquote_argument(node,
                [&](const Expr& operand) { return expression_type(operand); })) {
            fail(argument->location, "$::unquote requires a token value or syntax node");
            co_return false;
        }
    } else if (node.kind == Expr::Kind::Sizeof || node.kind == Expr::Kind::Alignof) {
        const auto queried = node.type ? node.type
            : node.left ? expression_type(*node.left, false) : nullptr;
        if (const auto* reason = source_layout_query_error(node, queried, program_,
                [&](const Expr& operand) { return expression_type(operand, false); })) {
            fail(node.location, reason);
            co_return false;
        }
        if (!queried) {
            fail(node.location, "layout query has an unresolved expression type");
            co_return false;
        }
    } else if (node.kind == Expr::Kind::Offsetof) {
        if (const auto issue = source_offsetof_error(node, program_)) {
            fail(issue->location, issue->message);
            co_return false;
        }
    }
    if (!(co_await validate_control_intrinsic_async(node))) co_return false;
    if (const auto issue = source_floating_intrinsic_error(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (const auto issue = source_bit_intrinsic_error(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (const auto issue = source_memory_intrinsic_error(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (!(co_await validate_atomic_intrinsic_async(node))) co_return false;
    if (!(co_await validate_patch_constraints_async(node, patch_operand))) co_return false;
    if (source_instruction_call(node)) {
        std::vector<std::pair<NameKey, TypePtr>> locals;
        for (std::size_t scope = frame_base_; scope < scopes_.size(); ++scope)
            for (const auto& [name, cell] : scopes_[scope]) locals.emplace_back(name, cell.value.type);
        if (const auto issue = co_await source_instruction_error_async(node, program_, current_function_,
                [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
                [&](const Expr& operand) { return translation_lvalue(operand); },
                [&](const Expr& operand) -> EvaluationTask<SourceConstantProbe> {
                    SourceConstantProbe result;
                    result.value = co_await probe_integer_async(operand, locals, nullptr, true);
                    co_return result;
                }, instruction_operands)) {
            fail(issue->location, issue->message);
            co_return false;
        }
        co_return !resource_exhausted_ && !context_unavailable_;
    }
    if (node.kind == Expr::Kind::Call) {
        MetaIntrinsicArgumentValidator validator(
            [&](const Expr& operand) { return expression_type(operand); },
            [&](SourceLocation location, std::string message) { fail(location, std::move(message)); });
        if (validator.intrinsic(node) && !validator.valid()) co_return false;
    }
    if (node.kind == Expr::Kind::Call && node.left &&
        !(node.left->kind == Expr::Kind::Name && node.left->text.starts_with("$::"))) {
        const auto signature = call_signature(node);
        if (!signature) {
            fail(node.location, "called expression does not have a function type");
            co_return false;
        }
        if (!(co_await validate_call_arguments_async(node, *signature->function))) co_return false;
    }
    co_return true;
}

EvaluationTask<bool> Evaluator::validate_required_tree_async(const Expr& node, bool direct_callee,
                                                 SourceExpressionUse use) {
    if (use == SourceExpressionUse::Discard) co_return true;
    if (const auto* reason = source_literal_error(node, program_.address_bits)) {
        fail(node.location, literal_diagnostic(node, reason));
        co_return false;
    }
    // The other rules concern names and operations.
    if (use == SourceExpressionUse::Value &&
        (node.kind == Expr::Kind::Integer || node.kind == Expr::Kind::Floating))
        co_return !resource_exhausted_ && !context_unavailable_;
    if (const auto issue = source_patch_intrinsic_error(node, program_, current_function_,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (const auto issue = source_staging_intrinsic_error(node,
            [&](const Expr& operand) { return expression_type(operand); })) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (const auto reason = source_name_error(node, program_, current_function_,
            [&](const Expr& operand) { return expression_type(operand, false); }, direct_callee)) {
        fail(node.location, *reason);
        co_return false;
    }
    if (const auto* reason = source_meta_expression_error(node,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(node.location, reason);
        co_return false;
    }
    if (const auto issue = source_object_expression_error(node, program_,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); },
            [&](const Expr& operand) { return translation_lvalue(operand); }, use)) {
        fail(issue->location, issue->message);
        co_return false;
    }
    if (!(co_await validate_constant_lane_index_async(node))) co_return false;
    if (const auto reason = co_await expression_conversion_error_async(node)) {
        fail(node.location, *reason);
        co_return false;
    }
    if (const auto* reason = co_await source_operator_error_async(node, program_,
            [&](const Expr& operand) { return expression_type(operand); },
            [&](Expr& operand) -> EvaluationTask<bool> {
                co_return co_await retain_null_integer_async(operand);
            })) {
        fail(node.location, reason);
        co_return false;
    }
    if (resource_exhausted_ || context_unavailable_) co_return false;
    if (node.kind == Expr::Kind::Quote) {
        for (const auto& argument : node.arguments)
            if (!(co_await validate_required_tree_async(*argument))) co_return false;
        if (const auto* argument = invalid_unquote_argument(node,
                [&](const Expr& operand) { return expression_type(operand); })) {
            fail(argument->location, "$::unquote requires a token value or syntax node");
            co_return false;
        }
        co_return true;
    }
    if (node.kind == Expr::Kind::Sizeof ||
        node.kind == Expr::Kind::Alignof) {
        if (node.left && !(co_await validate_unevaluated_constraints_async(*node.left, true, {}, false,
                SourceExpressionUse::Designator))) co_return false;
        const auto queried = node.type ? node.type
            : node.left ? expression_type(*node.left, false) : nullptr;
        if (queried && (queried->kind == Type::Kind::Bytes ||
                        queried->kind == Type::Kind::Buffer)) {
            fail(node.location, type_name(queried) + " has no runtime size or alignment");
            co_return false;
        }
        if (procedural_) {
            const auto type = node.type ? node.type
                : node.left ? expression_type(*node.left, false) : nullptr;
            if (!type || contains_tokens(type)) {
                fail(node.location, "layout query requires a runtime object type, not translation-only meta values");
                co_return false;
            }
        }
        if (const auto* reason = source_layout_query_error(node, queried, program_,
                [&](const Expr& operand) { return expression_type(operand, false); })) {
            fail(node.location, reason);
            co_return false;
        }
        if (node.type) co_return true;
        if (!node.left || !expression_type(*node.left)) {
            fail(node.location,
                 "layout query has an unresolved expression type");
            co_return false;
        }
        co_return true;
    }
    if (node.kind == Expr::Kind::Offsetof) {
        if (const auto issue = source_offsetof_error(node, program_)) {
            fail(issue->location, issue->message);
            co_return false;
        }
        for (const auto& designator : node.initializer_entries.front().designators)
            for (const auto* bound : designator.bounds())
                    if (*bound && !(co_await validate_required_tree_async(**bound))) co_return false;
        co_return true;
    }
    if (node.kind == Expr::Kind::Name && is_label_type(expression_type(node)) &&
        ((node.name_context && node.name_context->label_address) || !translation_lvalue(node))) {
        if (const auto address = resolve_label_constant(node, current_function_, program_, nullptr,
                [&](SourceLocation at) { return step(at); })) {
            if (const auto* reason = label_address_error(*address)) {
                fail(node.location, reason);
                co_return false;
            }
        }
    }
    if (control_intrinsic(node) != ControlIntrinsic::None || atomic_builtin(node) != AtomicBuiltin::None ||
        floating_intrinsic(node) != FloatingIntrinsic::None || bit_intrinsic(node) != BitIntrinsic::None ||
        memory_intrinsic(node) != MemoryIntrinsic::None ||
        patch_intrinsic(node) || source_instruction_call(node))
        co_return co_await validate_unevaluated_constraints_async(node, true, {}, false, use);
    if (node.kind == Expr::Kind::Call) {
        if (!node.left || node.left->kind != Expr::Kind::Name ||
            (!node.left->text.starts_with("$::") && !direct_function(*node.left))) {
            // Type-check even an unselected call without executing its
            // callee. The evaluator's call entry enforces the stage rule.
            const auto signature = call_signature(node);
            if (!signature) {
                fail(node.location, node.left && expression_type(*node.left)
                    ? "called expression does not have a function type"
                    : "required expression has an unresolved call or invalid argument count");
                co_return false;
            }
            if (!(co_await validate_required_tree_async(*node.left, true))) co_return false;
            for (std::size_t index = 0; index < node.arguments.size(); ++index)
                if (!(co_await validate_required_tree_async(*node.arguments[index], false,
                        source_argument_use(node, index,
                            [&](const Expr& operand) { return expression_type(operand); })))) co_return false;
            co_return (co_await validate_call_arguments_async(node, *signature->function));
        }
        const auto& name = node.left->text;
        if (name.starts_with("$::syntax::") || name == "$::meta::error" ||
            name == "$::meta::warning" || name == "$::meta::note") {
            const bool diagnostic = name == "$::syntax::error" ||
                name == "$::syntax::warning" || name == "$::syntax::note" ||
                name == "$::meta::error" || name == "$::meta::warning" || name == "$::meta::note";
            const bool context = name == "$::syntax::context";
            const auto count = name == "$::syntax::input" || name == "$::syntax::span" || context ? 1U
                : name == "$::syntax::capture" || name == "$::syntax::node" ||
                  name == "$::syntax::count" ||
                  name == "$::syntax::is_variant" || name == "$::syntax::capture_span" || diagnostic ? 2U
                : name == "$::syntax::at" ? 3U : 0U;
            if (count == 0 || node.arguments.size() != count) {
                fail(node.location, "unsupported syntax operation or invalid argument count: " + name);
                co_return false;
            }
            for (const auto& argument : node.arguments)
                if (!(co_await validate_required_tree_async(*argument))) co_return false;
            const auto first = expression_type(*node.arguments[0]);
            const auto field = count > 1 ? expression_type(*node.arguments[1]) : nullptr;
            const bool valid_first = first && (context
                ? first->kind == Type::Kind::SyntaxMatch || first->kind == Type::Kind::Syntax
                : first->kind == (diagnostic ? Type::Kind::Span : Type::Kind::SyntaxMatch));
            const bool bytes = diagnostic && field && field->kind == Type::Kind::Bytes;
            if (!valid_first ||
                (count > 1 && !bytes && (!field || field->kind != Type::Kind::Pointer || !field->pointee ||
                              field->pointee->builtin != BuiltinType::U8)) ||
                (count > 2 && !is_integer(expression_type(*node.arguments[2])))) {
                fail(node.location, context ? "$::syntax::context requires a syntax match or node"
                    : diagnostic ? "syntax diagnostic requires a span and string message"
                    : "syntax operation requires a match, string field, and integer index as applicable");
                co_return false;
            }
            co_return true;
        }
        if (name == "$::meta::tokens" || name == "$::meta::node_span" || name == "$::meta::child_count" ||
            name == "$::meta::child" || name == "$::meta::is_kind" ||
            name == "$::meta::is_production" || name == "$::meta::is_extension" ||
            name == "$::meta::replace_child" ||
            name == "$::meta::extension_match") {
            const auto count = name == "$::meta::tokens" || name == "$::meta::node_span" ||
                name == "$::meta::child_count" || name == "$::meta::extension_match" ? 1U :
                name == "$::meta::replace_child" ? 3U : 2U;
            if (node.arguments.size() != count) {
                fail(node.location, "unsupported syntax-tree operation or invalid argument count: " + name);
                co_return false;
            }
            for (const auto& argument : node.arguments)
                if (!(co_await validate_required_tree_async(*argument))) co_return false;
            const auto first = expression_type(*node.arguments[0]);
            if (!first || (first->kind != Type::Kind::Syntax &&
                !(name == "$::meta::is_kind" && first->kind == Type::Kind::Tokens))) {
                fail(node.arguments[0]->location, name + (name == "$::meta::is_kind"
                    ? " requires $::meta::syntax or $::meta::tokens" : " requires $::meta::syntax"));
                co_return false;
            }
            if (count >= 2) {
                const auto second = expression_type(*node.arguments[1]);
                const bool integer = name == "$::meta::child" ||
                    name == "$::meta::replace_child";
                const bool string = second && second->kind == Type::Kind::Pointer &&
                    second->pointee && second->pointee->kind == Type::Kind::Builtin &&
                    second->pointee->builtin == BuiltinType::U8;
                if (!second || (integer ? !is_integer(second) : !string)) {
                    fail(node.arguments[1]->location, name +
                        (integer ? " requires an integer child index" : " requires a string name"));
                    co_return false;
                }
            }
            if (count == 3) {
                const auto third = expression_type(*node.arguments[2]);
                if (!third || third->kind != Type::Kind::Syntax) {
                    fail(node.arguments[2]->location,
                        "$::meta::replace_child requires a syntax replacement node");
                    co_return false;
                }
            }
            co_return true;
        }
        if (name == "$::meta::token" || name == "$::meta::group") {
            if (node.arguments.size() != 2 && node.arguments.size() != 3) {
                fail(node.location, name + " requires two arguments and an optional source span");
                co_return false;
            }
            for (std::size_t at = 0; at < node.arguments.size(); ++at) {
                const auto& argument = *node.arguments[at];
                if (!(co_await validate_required_tree_async(argument))) co_return false;
                const auto type = expression_type(argument);
                const bool string = type && type->kind == Type::Kind::Pointer && type->pointee &&
                    type->pointee->kind == Type::Kind::Builtin && type->pointee->builtin == BuiltinType::U8;
                const bool valid = at == 0 ? string : at == 2 ? type && type->kind == Type::Kind::Span
                    : name == "$::meta::group" ? type && type->kind == Type::Kind::Tokens
                    : string || (type && type->kind == Type::Kind::Bytes);
                if (!valid) {
                    fail(argument.location, "incompatible argument type for " + name);
                    co_return false;
                }
            }
            co_return true;
        }
        if (name == "$::meta::spelling" || name == "$::meta::children" ||
            name == "$::meta::delimiter" || (name == "$::meta::span" && node.arguments.size() != 3)) {
            if (node.arguments.size() != 1) {
                fail(node.location, name + " requires one token value");
                co_return false;
            }
            const auto& argument = *node.arguments.front();
            if (!(co_await validate_required_tree_async(argument))) co_return false;
            const auto type = expression_type(argument);
            if (!type || type->kind != Type::Kind::Tokens) {
                fail(argument.location, name + " requires $::meta::tokens");
                co_return false;
            }
            co_return true;
        }
        if (name == "$::io::write") {
            if (node.arguments.size() != 2) {
                fail(node.location, "$::io::write requires an output name and bytes");
                co_return false;
            }
            for (const auto& argument : node.arguments) {
                if (!(co_await validate_required_tree_async(*argument))) co_return false;
                const auto type = expression_type(*argument);
                const bool string = type && type->kind == Type::Kind::Pointer && type->pointee &&
                    type->pointee->kind == Type::Kind::Builtin && type->pointee->builtin == BuiltinType::U8;
                if (!string && !(type && type->kind == Type::Kind::Bytes)) {
                    fail(argument->location, "$::io::write requires a translation-time string or $::meta::bytes");
                    co_return false;
                }
            }
            co_return true;
        }
        if (name == "$::embed") {
            if (node.arguments.size() != 1 ||
                node.arguments.front()->kind != Expr::Kind::String ||
                !token_origin(node.left->location).embed) {
                fail(node.location, "$::embed requires one identified string-literal path");
                co_return false;
            }
            co_return true;
        }
        if (name == "$::meta::call_site") {
            if (node.arguments.size() != 1U) {
                fail(node.location, "$::meta::call_site requires one token value");
                co_return false;
            }
            const auto& argument = *node.arguments.front();
            if (!(co_await validate_required_tree_async(argument))) co_return false;
            const auto type = expression_type(argument);
            if (!type || type->kind != Type::Kind::Tokens) {
                fail(argument.location, "$::meta::call_site requires one identifier token value");
                co_return false;
            }
            co_return true;
        }
        if (name == "$::meta::gensym") {
            if (node.arguments.size() != 1U) {
                fail(node.location, "$::meta::gensym requires one string prefix");
                co_return false;
            }
            const auto& argument = *node.arguments.front();
            if (!(co_await validate_required_tree_async(argument))) co_return false;
            const auto type = expression_type(argument);
            if (!type || type->kind != Type::Kind::Pointer ||
                !type->pointee || type->pointee->kind != Type::Kind::Builtin ||
                type->pointee->builtin != BuiltinType::U8) {
                fail(argument.location, "$::meta::gensym requires a translation-time string prefix");
                co_return false;
            }
            co_return true;
        }
        if (name == "$::meta::len" || name == "$::meta::at" ||
            name == "$::meta::slice" || name == "$::meta::concat") {
            const auto count = name == "$::meta::len" ? 1U
                : name == "$::meta::at" || name == "$::meta::concat" ? 2U : 3U;
            if (node.arguments.size() != count) {
                fail(node.location, name + " requires " + std::to_string(count) + " arguments");
                co_return false;
            }
            if (!(co_await validate_required_tree_async(*node.arguments.front()))) co_return false;
            const auto sequence = expression_type(*node.arguments.front());
            if (!sequence || (sequence->kind != Type::Kind::Bytes &&
                              sequence->kind != Type::Kind::Tokens)) {
                fail(node.arguments.front()->location,
                    name + " requires $::meta::bytes or $::meta::tokens");
                co_return false;
            }
            for (std::size_t index = 1; index < count; ++index) {
                const auto& argument = *node.arguments[index];
                if (!(co_await validate_required_tree_async(argument))) co_return false;
                const auto type = expression_type(argument);
                const bool sequence_argument = name == "$::meta::concat";
                if (!type || (sequence_argument
                        ? type->kind != sequence->kind : !is_integer(type))) {
                    fail(argument.location, name +
                        (sequence_argument ? (sequence->kind == Type::Kind::Tokens
                                ? " requires token values"
                                : " requires two values of the same meta-sequence type")
                                           : " requires an integer index"));
                    co_return false;
                }
            }
            co_return true;
        }
        if (name == "$::meta::alloc" || name == "$::meta::cap" ||
            name == "$::meta::freeze") {
            const auto count = name == "$::meta::freeze" ? 2U : 1U;
            if (node.arguments.size() != count) {
                fail(node.location, name + " requires " +
                    std::to_string(count) + " arguments");
                co_return false;
            }
            for (std::size_t index = 0; index < count; ++index) {
                const auto& argument = *node.arguments[index];
                if (!(co_await validate_required_tree_async(argument))) co_return false;
                const auto type = expression_type(argument);
                const bool integer = name == "$::meta::alloc" || index == 1;
                if (!type || (integer ? !is_integer(type)
                                      : type->kind != Type::Kind::Buffer)) {
                    fail(argument.location, name +
                        (integer ? " requires an integer capacity or length"
                                 : " requires $::meta::buffer"));
                    co_return false;
                }
            }
            co_return true;
        }
        if (name == "$::meta::data") {
            if (node.arguments.size() != 1U ||
                !(co_await validate_required_tree_async(*node.arguments.front()))) {
                fail(node.location, "$::meta::data requires one meta-byte value");
                co_return false;
            }
            const auto type = expression_type(*node.arguments.front());
            if (!type || (type->kind != Type::Kind::Bytes &&
                          type->kind != Type::Kind::Buffer)) {
                fail(node.arguments.front()->location,
                    "$::meta::data requires $::meta::bytes or $::meta::buffer");
                co_return false;
            }
            co_return true;
        }
        if (name == "$::meta::span" || reflection_result_type(name)) {
            for (const auto& argument : node.arguments)
                if (!(co_await validate_required_tree_async(*argument))) co_return false;
            bool valid = true;
            MetaIntrinsicArgumentValidator validator(
                [&](const Expr& operand) { return expression_type(operand); },
                [&](SourceLocation location, std::string message) {
                    fail(location, std::move(message));
                    valid = false;
                });
            (void)validator.intrinsic(node);
            co_return valid;
        }
        if (name.starts_with("$::meta::") &&
            name != "$::meta::parse") {
            fail(node.location, name + " is not implemented for byte evaluation");
            co_return false;
        }
        if (node.left->text == "$::meta::parse") {
            if (node.arguments.size() != 1U && node.arguments.size() != 3U) {
                fail(node.location, "$::meta::parse requires a string or category, tokens, and context");
                co_return false;
            }
            for (std::size_t at = 0; at < node.arguments.size(); ++at) {
                const auto& argument = node.arguments[at];
                if (!(co_await validate_required_tree_async(*argument))) co_return false;
                const auto type = expression_type(*argument);
                const bool string = type && type->kind == Type::Kind::Pointer &&
                    type->pointee && type->pointee->kind == Type::Kind::Builtin &&
                    type->pointee->builtin == BuiltinType::U8;
                const bool bytes = node.arguments.size() == 1U && type && type->kind == Type::Kind::Bytes;
                if (at == 0 ? !string && !bytes : !type || type->kind !=
                    (at == 1 ? Type::Kind::Tokens : Type::Kind::Context)) {
                    fail(argument->location, node.arguments.size() == 1U
                        ? "$::meta::parse requires a translation-time string or bytes"
                        : "$::meta::parse requires a string or category string, tokens, and context");
                    co_return false;
                }
            }
            co_return true;
        }
        if (node.left->text == "$::runtime") {
            // Only evaluating it is invalid, which the evaluator reports;
            // an unselected occurrence just has to be well formed.
            co_return (co_await validate_unevaluated_constraints_async(*node.arguments.front()));
        }
        if (node.left->text == "$::eval") {
            if (node.arguments.size() != 1) {
                fail(node.location, "$::eval requires exactly one expression");
                co_return false;
            }
            co_return (co_await validate_required_tree_async(*node.arguments.front()));
        }
        const auto* function = resolve_function(program_, current_function_, *node.left,
                                                 [](const FunctionDecl&) { return true; });
        if (!function) {
            fail(node.location, "required expression has an unresolved call or invalid argument count");
            co_return false;
        }
        for (std::size_t index = 0; index < node.arguments.size(); ++index)
            if (!(co_await validate_required_tree_async(*node.arguments[index], false,
                    source_argument_use(node, index,
                        [&](const Expr& operand) { return expression_type(operand); })))) co_return false;
        if (no_caller(program_, *function)) {
            fail(node.location, "cannot call entry function '" + function->name + "'");
            co_return false;
        }
        if (function->attribute("interrupt") && !evaluation_only(*function)) {
            fail(node.location, "cannot directly call interrupt function '" + function->name + "'");
            co_return false;
        }
        const auto signature = source_function_type(*function);
        co_return (co_await validate_call_arguments_async(node, *signature->function));
    }
    if (node.kind == Expr::Kind::CompoundLiteral) {
        // The initializer plan is checked when the object is created.
        const auto entries = [&](const auto& self, const Expr& list) -> EvaluationTask<bool> {
            for (const auto& entry : list.initializer_entries) {
                for (const auto& designator : entry.designators)
                    for (const auto* bound : designator.bounds())
                            if (*bound && !(co_await validate_required_tree_async(**bound))) co_return false;
                if (!entry.value) continue;
                if (entry.value->kind == Expr::Kind::AggregateInitializer) {
                    if (!(co_await self(self, *entry.value))) co_return false;
                } else if (!(co_await validate_required_tree_async(*entry.value))) co_return false;
            }
            co_return true;
        };
        co_return node.type && node.left && (co_await entries(entries, *node.left));
    }
    if (node.left && !(co_await validate_required_tree_async(*node.left,
            direct_callee && node.kind == Expr::Kind::Parenthesized, source_left_use(node, use)))) co_return false;
    const bool member = node.kind == Expr::Kind::Binary &&
        (node.text == "member" || node.text == "pointer_member");
    if (node.right && !member && !(co_await validate_required_tree_async(*node.right))) co_return false;
    if (node.third && !(co_await validate_required_tree_async(*node.third))) co_return false;
    // A well-formed grouping has its already-validated child's type/use.
    // Reclassifying every parent would scan all suffixes of a deep chain.
    if (node.kind == Expr::Kind::Parenthesized && node.left) co_return true;
    if (node.kind == Expr::Kind::Integer) co_return (co_await expression_async(node)).has_value();
    if (node.kind == Expr::Kind::Floating) co_return (co_await expression_async(node)).has_value();
    if (node.kind == Expr::Kind::Character) co_return (co_await expression_async(node)).has_value();
    if (node.kind == Expr::Kind::String) {
        if (decode_string_literal(node.text)) co_return true;
        fail(node.location, "invalid string in required expression");
        co_return false;
    }
    if (node.kind == Expr::Kind::Conditional) {
        const auto condition = expression_type(*node.left);
        const auto yes = expression_type(*node.right);
        const auto no = expression_type(*node.third);
        if (is_label_type(yes) || is_label_type(no)) {
            if (is_label_type(yes) && is_label_type(no) && is_scalar(condition)) co_return true;
            fail(node.location, "conditional label operands must both have label type and a scalar selector");
            co_return false;
        }
        if (is_meta_type(yes) || is_meta_type(no)) {
            if (!conditional_meta_type(yes, no)) {
                fail(node.location, "conditional meta operands must have the same type");
                co_return false;
            }
            if (is_scalar(condition)) co_return true;
            fail(node.location, "conditional meta selector must be scalar");
            co_return false;
        }
    }
    if (!expression_type(node)) {
        fail(node.location, "unresolved name or unsupported type in required constant expression");
        co_return false;
    }
    if (procedural_ && node.kind == Expr::Kind::Cast && node.left &&
        !(co_await macro_convertible_expression_async(*node.left, node.type, true))) {
        fail(node.location, "unsupported conversion in procedural macro");
        co_return false;
    }
    const bool pointer_unary = pointer_resolver_ && node.kind == Expr::Kind::Unary &&
        node.left && !is_meta_type(expression_type(*node.left)) &&
        (node.text == "&" || (node.text == "*" &&
            expression_type(*node.left)->kind == Type::Kind::Pointer) ||
         ((node.text == "++" || node.text == "--" || node.text == "post++" || node.text == "post--") &&
          expression_type(*node.left)->kind == Type::Kind::Pointer && meta_pointer_source(*node.left)));
    const bool vector_unary = node.kind == Expr::Kind::Unary && node.left &&
        is_vector(expression_type(*node.left)) &&
        (node.text == "+" || node.text == "-" || node.text == "!" ||
         (node.text == "~" && is_integer(expression_type(*node.left)->element)));
    const bool pointer_truth = node.kind == Expr::Kind::Unary && node.text == "!" &&
        node.left && expression_type(*node.left)->kind == Type::Kind::Pointer;
    if (node.kind == Expr::Kind::Unary && !pointer_unary && !vector_unary && !pointer_truth &&
        (!node.left ||
         !(is_integer(expression_type(*node.left)) ||
           is_floating(expression_type(*node.left))) ||
         (is_floating(expression_type(*node.left))
              ? node.text != "+" && node.text != "-" && node.text != "!" &&
                node.text != "++" && node.text != "--" &&
                node.text != "post++" && node.text != "post--"
              : node.text != "+" && node.text != "-" && node.text != "!" &&
                node.text != "~" && node.text != "++" && node.text != "--" &&
                node.text != "post++" && node.text != "post--"))) {
        fail(node.location, "unsupported unary operand in required scalar expression");
        co_return false;
    }
    const bool modifying = node.kind == Expr::Kind::Assign ||
        (node.kind == Expr::Kind::Unary &&
         (node.text == "++" || node.text == "--" || node.text.starts_with("post")));
    if (modifying) {
        const auto destination = node.left ? expression_type(*node.left, false) : nullptr;
        const bool procedural_assignment = procedural_ && node.kind == Expr::Kind::Assign &&
            node.text == "=" && destination &&
            node.right && (co_await macro_convertible_expression_async(*node.right, destination));
        const bool label_assignment = node.kind == Expr::Kind::Assign && node.text == "=" &&
            is_label_type(destination) && node.right && is_label_type(expression_type(*node.right));
        if (procedural_ && node.kind == Expr::Kind::Assign && node.right &&
            !(co_await macro_convertible_expression_async(*node.right, destination))) {
            fail(node.location, "incompatible assignment type in procedural macro");
            co_return false;
        }
        if (!node.left || !translation_lvalue(*node.left) ||
            (node.right && !procedural_assignment && !label_assignment && !(is_integer(expression_type(*node.right)) ||
                             is_floating(expression_type(*node.right))))) {
            fail(node.location, "unsupported assignment in required scalar expression");
            co_return false;
        }
        bool read_only = destination && destination->is_const;
        if (const auto* cell = lookup_mutable(*node.left)) {
            read_only = read_only || cell->read_only;
        } else if (current_function_) {
            for (const auto& parameter : current_function_->parameters)
                if (name_key(parameter) == name_key(*node.left))
                    read_only = read_only || parameter.type->is_const;
        }
        if (read_only) {
            fail(node.location, "cannot write a const cell");
            co_return false;
        }
    }
    if (node.kind == Expr::Kind::Binary || node.kind == Expr::Kind::Conditional) {
        if (member && (pointer_resolver_ ||
                       (selected_record_member(node) && node.left &&
                        meta_pointer_source(*node.left))))
            co_return true;
        const auto left = node.left ? expression_type(*node.left) : nullptr;
        const auto right = node.right ? expression_type(*node.right) : nullptr;
        const bool indexing = node.kind == Expr::Kind::Binary && node.text == "index";
        const bool label_comparison = node.kind == Expr::Kind::Binary &&
            (node.text == "==" || node.text == "!=") && is_label_type(left) && is_label_type(right);
        const bool null_comparison = node.kind == Expr::Kind::Binary &&
            (node.text == "==" || node.text == "!=") && left && right &&
            ((left->kind == Type::Kind::Pointer && is_integer(right)) ||
             (right->kind == Type::Kind::Pointer && is_integer(left)));
        const bool scalar = left && right &&
            (is_integer(left) || is_floating(left)) &&
            (is_integer(right) || is_floating(right));
        const bool logical = node.kind == Expr::Kind::Binary && (node.text == "&&" || node.text == "||") &&
            is_scalar(left) && is_scalar(right);
        const bool floating_operands = scalar &&
            (is_floating(left) || is_floating(right));
        const bool floating_operator = node.kind == Expr::Kind::Conditional ||
            node.text == "+" || node.text == "-" || node.text == "*" ||
            node.text == "/" || node.text == "==" || node.text == "!=" ||
            node.text == "<" || node.text == "<=" || node.text == ">" ||
            node.text == ">=" || node.text == "&&" || node.text == "||";
        const auto result_type = expression_type(node);
        const bool vector_operation = node.kind == Expr::Kind::Binary &&
            (is_vector(left) || is_vector(right)) &&
            vector_operation_type(left, right, node.text) != nullptr;
        const bool value_conditional = node.kind == Expr::Kind::Conditional && result_type &&
            (is_scalar(result_type) || result_type->kind == Type::Kind::Record || is_vector(result_type)) && left &&
            (is_integer(left) || is_floating(left) || left->kind == Type::Kind::Pointer);
        const bool object_pointer = result_type &&
            result_type->kind == Type::Kind::Pointer &&
            result_type->pointee &&
            meta_object_type(result_type->pointee);
        const bool pointer_operation = pointer_resolver_ && result_type &&
            result_type->kind == Type::Kind::Pointer &&
            (node.kind == Expr::Kind::Conditional || node.text == "+" || node.text == "-");
        const bool meta_pointer_operation = object_pointer &&
            node.kind == Expr::Kind::Binary &&
            (node.text == "+" || node.text == "-") &&
            ((node.left && meta_pointer_source(*node.left)) ||
             (node.right && meta_pointer_source(*node.right)));
        // Evaluation decides which addresses compare.
        const bool pointer_pair = node.kind == Expr::Kind::Binary &&
            left && right && left->kind == Type::Kind::Pointer &&
            right->kind == Type::Kind::Pointer &&
            (node.text == "-" || node.text == "==" || node.text == "!=" ||
             node.text == "<" || node.text == "<=" ||
             node.text == ">" || node.text == ">=");
        if (indexing ? (!left || (left->kind != Type::Kind::Pointer &&
                                 left->kind != Type::Kind::Array &&
                                 left->kind != Type::Kind::Vector) ||
                        !right || !is_integer(right))
                     : (!pointer_operation && !meta_pointer_operation &&
                        !logical && !pointer_pair && !vector_operation && !value_conditional && !label_comparison && !null_comparison &&
                        (!scalar || (floating_operands && !floating_operator)))) {
            fail(node.location, "unsupported operation in required scalar expression");
            co_return false;
        }
        if (node.kind == Expr::Kind::Conditional &&
            (!node.third || !expression_type(*node.third))) {
            fail(node.location, "unresolved conditional operand in required expression");
            co_return false;
        }
    }
    co_return true;
}

} // namespace cross
