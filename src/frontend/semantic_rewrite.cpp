// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_rewrite.hpp"
#include "common/floating_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

bool contains_layout_query(const Expr& expression) {
    std::vector<const Expr*> pending{&expression};
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        if (!node) continue;
        if (node->kind == Expr::Kind::Sizeof || node->kind == Expr::Kind::Alignof ||
            node->kind == Expr::Kind::Offsetof ||
            atomic_builtin(*node) == AtomicBuiltin::IsLockFree) return true;
        // LIFO insertion preserves the original source-order edge set, including
        // designator indices and generic actuals. This is a pure classification.
        for (auto entry = node->initializer_entries.rbegin(); entry != node->initializer_entries.rend(); ++entry) {
            pending.push_back(entry->value.get());
            for (auto designator = entry->designators.rbegin(); designator != entry->designators.rend(); ++designator)
                { pending.push_back(designator->last_index.get()); pending.push_back(designator->index.get()); }
        }
        for (auto argument = node->rare->generic_arguments.rbegin(); argument != node->rare->generic_arguments.rend(); ++argument)
            pending.push_back(argument->value.get());
        for (auto argument = node->arguments.rbegin(); argument != node->arguments.rend(); ++argument)
            pending.push_back(argument->get());
        pending.push_back(node->third.get());
        pending.push_back(node->right.get());
        pending.push_back(node->left.get());
    }
    return false;
}

bool contains_relocation_candidate(const Expr& expression,
                                   const Program& program,
                                   std::string_view source_namespace) {
    const auto object_named = [&](const Expr& name) -> const ObjectDecl* {
        const auto selected = value_namespace(program, nullptr, name, source_namespace);
        if (!selected) return nullptr;
        for (const auto* object : program.objects_named(*selected))
            if (object->compound_literal || !constant_object_error(program, *object)) return object;
        return nullptr;
    };
    // The type of the part of a constant object that `node` reads, with the
    // index operands on the way, or null when it reads no such part.
    const auto constant_part = [&](const auto& self, const Expr* node, std::vector<const Expr*>& indices) -> TypePtr {
        while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
        if (node->kind == Expr::Kind::Name) {
            const auto* object = object_named(*node);
            return object ? object->type : nullptr;
        }
        if (!node->left) return nullptr;
        if (node->kind == Expr::Kind::Binary && node->text == "member" && node->right &&
            node->right->kind == Expr::Kind::Name) {
            const auto type = self(self, node->left.get(), indices);
            const auto record = type && type->kind == Type::Kind::Record
                ? program.record_definition(type->nominal_key()) : nullptr;
            const auto lookup = record ? find_record_member(program, *record, member_name(*node->right)) : MemberLookup{};
            return lookup.member() ? lookup.member()->type : nullptr;
        }
        const bool index = node->kind == Expr::Kind::Binary && node->text == "index" && node->right;
        const bool offset = node->kind == Expr::Kind::Binary && (node->text == "+" || node->text == "-") && node->right;
        if (!index && !offset && !(node->kind == Expr::Kind::Unary && node->text == "*")) return nullptr;
        const auto type = self(self, node->left.get(), indices);
        if (!type || (type->kind != Type::Kind::Array && type->kind != Type::Kind::Pointer)) return nullptr;
        if (index || offset) indices.push_back(node->right.get());
        const auto element = type->kind == Type::Kind::Array ? qualified_element_type(type) : type->pointee;
        return offset ? pointer_type(element) : element;
    };
    // The base of a pointer-valued expression, in the forms whose type is plain.
    const auto pointer_base = [&](const auto& self, const Expr* node) -> const Expr* {
        while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
        switch (node->kind) {
        case Expr::Kind::String: return node;
        case Expr::Kind::Cast:
            if (!node->type || node->type->kind != Type::Kind::Pointer) return nullptr;
            if (node->left)
                if (const auto* base = self(self, node->left.get())) return base;
            return node;
        case Expr::Kind::Address: return node->type && node->type->kind == Type::Kind::Pointer ? node : nullptr;
        case Expr::Kind::Unary:
            if (node->text == "&") return node;
            break;
        case Expr::Kind::Binary:
            if ((node->text == "+" || node->text == "-") && node->left && node->right) {
                const auto* left = self(self, node->left.get());
                const auto* right = self(self, node->right.get());
                if (!right) return left;
                return node->text == "+" && !left ? right : nullptr;
            }
            break;
        case Expr::Kind::Name:
            if (const auto selected = value_namespace(program, nullptr, *node, source_namespace))
                for (const auto* object : program.objects_named(*selected))
                    if (object->type)
                        return object->type->kind == Type::Kind::Array || object->type->kind == Type::Kind::Pointer
                            ? node : nullptr;
            return nullptr;
        default: break;
        }
        std::vector<const Expr*> indices;
        const auto type = constant_part(constant_part, node, indices);
        return type && (type->kind == Type::Kind::Array || type->kind == Type::Kind::Pointer) ? node : nullptr;
    };
    std::vector<const Expr*> pending{&expression};
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        if (!node) continue;
        if (node->kind == Expr::Kind::AggregateInitializer) {
            for (const auto& entry : node->initializer_entries) pending.push_back(entry.value.get());
            continue;
        }
        // A comparison or a logical operation, or the difference of two
        // pointers, gives an integer that is never an address.
        if ((node->kind == Expr::Kind::Unary && node->text == "!") ||
            (node->kind == Expr::Kind::Binary &&
             (node->text == "==" || node->text == "!=" || node->text == "<" || node->text == "<=" ||
              node->text == ">" || node->text == ">=" || node->text == "&&" || node->text == "||" ||
              (node->text == "-" && node->left && node->right &&
               pointer_base(pointer_base, node->left.get()) &&
               pointer_base(pointer_base, node->right.get()))))) continue;
        // Unevaluated layout operands and already classified addresses are opaque.
        if (node->kind == Expr::Kind::Sizeof || node->kind == Expr::Kind::Alignof ||
            node->kind == Expr::Kind::Offsetof ||
            atomic_builtin(*node) == AtomicBuiltin::IsLockFree) continue;
        if (node->kind == Expr::Kind::Address && node->rare->evaluated_address) {
            if (node->rare->evaluated_address->kind != AddressConstant::Kind::Absolute) return true;
            continue;
        }
        if (node->kind == Expr::Kind::Unary && node->text == "&") return true;
        // A part read from a constant object, or from a compound literal's
        // static object, is its initial value, unless it is an array, which
        // designates its address.
        if ((node->kind == Expr::Kind::Binary && (node->text == "index" || node->text == "member")) ||
            (node->kind == Expr::Kind::Unary && node->text == "*")) {
            std::vector<const Expr*> indices;
            if (const auto type = constant_part(constant_part, node, indices); type && type->kind != Type::Kind::Array) {
                pending.insert(pending.end(), indices.begin(), indices.end());
                continue;
            }
        }
        if (node->kind == Expr::Kind::Name) {
            if (node->name_context && node->name_context->label_address) return true;
            const auto selected = value_namespace(program, nullptr, *node, source_namespace);
            if (selected && std::ranges::any_of(program.objects_named(*selected),
                    [](const auto* object) { return object->type && object->type->kind == Type::Kind::Array; }))
                return true;
        }
        // A cast function designator is its code address, like `&function`.
        if (node->kind == Expr::Kind::Cast && node->left) {
            const auto* operand = node->left.get();
            while (operand->kind == Expr::Kind::Parenthesized && operand->left) operand = operand->left.get();
            if (is_integer(node->type) && node->type->builtin != BuiltinType::Bool)
                if (const auto* base = pointer_base(pointer_base, operand); base && base->kind == Expr::Kind::String)
                    return true;
            const auto selected = operand->kind == Expr::Kind::Name
                ? value_namespace(program, nullptr, *operand, source_namespace) : std::nullopt;
            if (selected && !program.functions_named(*selected).empty()) return true;
        }
        for (auto argument = node->arguments.rbegin(); argument != node->arguments.rend(); ++argument)
            pending.push_back(argument->get());
        pending.push_back(node->third.get());
        pending.push_back(node->right.get());
        pending.push_back(node->left.get());
    }
    return false;
}

namespace {

bool runtime_only(const FunctionDecl& function) {
    return function.attribute("runtime_only") != nullptr;
}

} // namespace

void replace_eval_value(std::unique_ptr<Expr>& expression,
                        const EvalValue& value, Program* static_program) {
    if (value.extra().address) {
        auto result = std::make_unique<Expr>();
        result->kind = Expr::Kind::Address;
        result->location = expression->location;
        result->type = clone_type(value.type);
        result->rare.edit().evaluated_address = value.extra().address;
        expression = std::move(result);
        return;
    }
    if (value.extra().label_address) {
        expression = label_constant_expression(value.extra().label_address, expression->location);
        return;
    }
    auto replacement = std::make_unique<Expr>();
    replacement->location = expression->location;
    if (value.type && value.type->kind == Type::Kind::Builtin &&
        value.type->builtin == BuiltinType::Void) {
        replacement->kind = Expr::Kind::VoidValue;
        expression = std::move(replacement);
        return;
    }
    if (value.extra().object) {
        replacement->kind = Expr::Kind::ByteSequence;
        replacement->type = clone_type(value.type);
        replacement->rare.edit().string_value = value.extra().object->data;
        for (const auto& slot : value.extra().object->pointers) {
            if (slot.value->extra().address) replacement->rare.edit().object_relocations.push_back(
                {slot.offset, slot.length, clone_type(slot.value->type), *slot.value->extra().address});
            else if (static_program && slot.value->extra().literal) replacement->rare.edit().object_relocations.push_back(
                {slot.offset, slot.length, clone_type(slot.value->type), string_address(*static_program, *slot.value)});
            else if (slot.value->extra().label_address) replacement->rare.edit().object_relocations.push_back(
                {slot.offset, slot.length, clone_type(slot.value->type), *slot.value->extra().label_address});
            else if (const auto& pointer = slot.value->extra().meta_pointer; pointer && pointer->constant_object)
                replacement->rare.edit().object_relocations.push_back({slot.offset, slot.length, clone_type(slot.value->type),
                    AddressConstant{AddressConstant::Kind::Object, {}, pointer->constant_object, nullptr,
                        static_cast<std::int64_t>(pointer->view_offset + pointer->position)}});
        }
        expression = std::move(replacement);
        return;
    }
    if (value.floating) {
        replacement->kind = Expr::Kind::Floating;
        replacement->text = "0.0" + literal_suffix(value.type);
        replacement->rare.edit().evaluated_floating = Expr::FloatingConstant{
            value.floating->bits, value.type->builtin};
        expression = std::move(replacement);
        return;
    }
    replacement->kind = Expr::Kind::Integer;
    replacement->text =
        to_decimal(value.integer) + literal_suffix(value.type);
    replacement->evaluated_integer = Expr::IntegerConstant{
        value.integer, value.type->builtin};
    if (!value.type->nominal_key().empty() || is_label_type(value.type)) {
        replacement->type = clone_type(value.type);
    }
    expression = std::move(replacement);
}

void materialize_eval_value(std::unique_ptr<Expr>& expression, const EvalValue& value,
                            Diagnostics& diagnostics, bool required, Program* static_program) {
    if (value.extra().object) {
        for (const auto& slot : value.extra().object->pointers) {
            if (static_program && slot.value->extra().literal) continue;
            if (slot.value->extra().meta_pointer && slot.value->extra().meta_pointer->constant_object) continue;
            if (slot.value->extra().meta_pointer || slot.value->extra().string || (!slot.value->extra().address && !slot.value->extra().label_address)) {
                if (required) diagnostics.error(expression->location,
                    "a translation-time pointer cannot escape inside an evaluated object");
                return;
            }
        }
    }
    replace_eval_value(expression, value, static_program);
}

void replace_required_integer(std::unique_ptr<Expr>& expression,
    const EvalValue& value, unsigned address_bits) {
    replace_eval_value(expression, value);
    // The model receives a canonical mathematical spelling, not the source
    // spelling or the unsigned encoding of a negative signed value.
    auto width = type_bits(value.type);
    if (value.type->builtin == BuiltinType::Iptr ||
        value.type->builtin == BuiltinType::Uptr) width = address_bits;
    if (signed_integer_type(value.type) && bit(value.integer, width - 1)) {
        expression->text = "-" + to_decimal(mask_to(negate(value.integer), width)) +
                           literal_suffix(value.type);
    }
}

EvaluationTask<bool> rewrite_required_integer_async(std::unique_ptr<Expr>& expression,
                              const FunctionDecl* caller, Program& program,
                              Diagnostics& diagnostics,
                              const TypePtr& destination) {
    Evaluator evaluator(program, diagnostics, caller);
    GenericExpansionState lexical;
    if (caller) collect_function_types(*caller, lexical);
    const auto value = co_await evaluator.required_integer_with_types_async(
        *expression, lexical.local_types, destination);
    if (!value) {
        evaluator.diagnose(expression->location);
        co_return false;
    }
    replace_required_integer(expression, *value, program.address_bits);
    co_return true;
}

EvaluationTask<bool> rewrite_required_scalar_initializer_async(std::unique_ptr<Expr>& expression,
                               const FunctionDecl* caller, Program& program,
                               Diagnostics& diagnostics,
                               TypePtr destination,
                               const LayoutQuery* size_of,
                               const LayoutQuery* align_of,
                               std::string_view source_namespace) {
    Evaluator evaluator(program, diagnostics, caller,
                        std::string(source_namespace), size_of, align_of);
    const auto value = co_await evaluator.required_scalar_initializer_async(*expression, destination);
    if (!value) {
        evaluator.diagnose(expression->location);
        co_return false;
    }
    replace_eval_value(expression, *value);
    co_return true;
}

// Integer expressions in pointer initializers are required constants too.
// Preserve their integer type/value here: Data IR applies the destination
// address space's null encoding, and rejects nonzero implicit conversions.
EvaluationTask<bool> fold_pointer_integer_initializer_async(std::unique_ptr<Expr>& expression,
                                      Program& program, Diagnostics& diagnostics,
                                      const FunctionDecl* caller,
                                      std::string_view source_namespace,
                                      const LayoutQuery* size_of,
                                      const LayoutQuery* align_of) {
    Evaluator evaluator(program, diagnostics, caller, std::string(source_namespace),
                        size_of, align_of);
    const bool pending_layout = contains_layout_query(*expression) &&
        ((!size_of && !program.evaluation_size_of) ||
         (!align_of && !program.evaluation_align_of));
    if (!evaluator.integer_expression(*expression)) {
        // A pointer derived from an integer is a translation-time value whose
        // address bits initialize the object, and a pointer read from a
        // constant object keeps its relocatable address. Address expressions
        // and values that do not fold are left to static data lowering.
        if (pending_layout || contains_relocation_candidate(*expression, program, source_namespace))
            co_return false;
        const auto pointer = co_await evaluator.required_static_pointer_async(*expression);
        if (!pointer) {
            // An integer converted to a pointer is never relocatable.
            const Expr* source = expression.get();
            while (source->left && (source->kind == Expr::Kind::Parenthesized ||
                   (source->kind == Expr::Kind::Cast && source->type &&
                    source->type->kind == Type::Kind::Pointer)))
                source = source->left.get();
            if (evaluator.resource_exhausted() ||
                (source != expression.get() && evaluator.integer_expression(*source)))
                evaluator.diagnose(expression->location);
            co_return false;
        }
        auto replacement = std::make_unique<Expr>();
        replacement->kind = Expr::Kind::Address;
        replacement->location = expression->location;
        replacement->type = clone_type(pointer->type);
        replacement->rare.edit().evaluated_address = pointer->extra().address;
        expression = std::move(replacement);
        co_return true;
    }
    if (pending_layout) co_return true;
    const auto value = co_await evaluator.required_integer_async(*expression);
    if (value) replace_eval_value(expression, *value);
    else evaluator.diagnose(expression->location);
    co_return true;
}

EvaluationTask<void> fold_relocation_offsets_async(std::unique_ptr<Expr>& expression,
                             Program& program, Diagnostics& diagnostics,
                             const LayoutQuery& size_of, const LayoutQuery& align_of,
                             std::string_view source_namespace,
                             const FunctionDecl* caller, bool designator) {
    if (!expression) co_return;
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    if (expression->kind == Expr::Kind::AggregateInitializer) {
        for (auto& entry : expression->initializer_entries) {
            co_await fold_relocation_offsets_async(entry.value, program, diagnostics,
                size_of, align_of, source_namespace, caller);
            if (stopped()) co_return;
        }
        co_return;
    }
    const bool left_designator = (expression->kind == Expr::Kind::Unary && expression->text == "&") ||
        (designator && (expression->kind == Expr::Kind::Parenthesized ||
                        (expression->kind == Expr::Kind::Binary &&
                         (expression->text == "member" || expression->text == "index"))));
    co_await fold_relocation_offsets_async(expression->left, program, diagnostics,
        size_of, align_of, source_namespace, caller, left_designator);
    if (stopped()) co_return;
    co_await fold_relocation_offsets_async(expression->right, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    co_await fold_relocation_offsets_async(expression->third, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    for (auto& argument : expression->arguments) {
        co_await fold_relocation_offsets_async(argument, program, diagnostics,
            size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    if (expression->kind != Expr::Kind::Binary) co_return;
    const auto fold_integer = [&](std::unique_ptr<Expr>& operand) -> EvaluationTask<void> {
        Evaluator evaluator(program, diagnostics, caller, std::string(source_namespace),
            &size_of, &align_of);
        const auto value = co_await evaluator.required_integer_async(*operand);
        if (value) replace_eval_value(operand, *value);
        else evaluator.diagnose(operand->location);
    };
    if (expression->text == "index" && expression->left && expression->right &&
        (designator || contains_relocation_candidate(*expression->left, program, source_namespace))) {
        co_await fold_integer(expression->right);
    } else if ((expression->text == "+" || expression->text == "-") &&
               expression->left && expression->right) {
        if (contains_relocation_candidate(*expression->left, program, source_namespace) &&
            !contains_relocation_candidate(*expression->right, program, source_namespace)) {
            co_await fold_integer(expression->right);
        } else if (expression->text == "+" &&
                   contains_relocation_candidate(*expression->right, program, source_namespace) &&
                   !contains_relocation_candidate(*expression->left, program, source_namespace)) {
            co_await fold_integer(expression->left);
        }
    }
}

namespace {

EvaluationTask<void> fold_patch_initial_offsets_async(std::unique_ptr<Expr>& expression,
                                Program& program, Diagnostics& diagnostics,
                                const LayoutQuery& size_of, const LayoutQuery& align_of,
                                std::string_view source_namespace,
                                const FunctionDecl* caller = nullptr) {
    if (!expression) co_return;
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    co_await fold_patch_initial_offsets_async(expression->left, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    co_await fold_patch_initial_offsets_async(expression->right, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    co_await fold_patch_initial_offsets_async(expression->third, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    for (auto& argument : expression->arguments) {
        co_await fold_patch_initial_offsets_async(argument, program, diagnostics,
            size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    for (auto& entry : expression->initializer_entries) {
        co_await fold_patch_initial_offsets_async(entry.value, program, diagnostics,
            size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    if (expression->kind == Expr::Kind::Call && expression->left &&
        expression->left->kind == Expr::Kind::Name && expression->left->text == "$::patch" &&
        !expression->arguments.empty() && expression->arguments.front() &&
        contains_relocation_candidate(*expression->arguments.front(), program, source_namespace)) {
        co_await fold_relocation_offsets_async(expression->arguments.front(), program, diagnostics,
            size_of, align_of, source_namespace, caller);
    }
}

} // namespace

EvaluationTask<void> fold_patch_initial_offsets_async(Statement& statement, Program& program,
                                Diagnostics& diagnostics,
                                const LayoutQuery& size_of, const LayoutQuery& align_of,
                                std::string_view source_namespace,
                                const FunctionDecl* caller) {
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    for (auto& child : statement.statements) {
        co_await fold_patch_initial_offsets_async(*child, program, diagnostics,
            size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    if (statement.declaration) {
        co_await fold_patch_initial_offsets_async(statement.declaration->dynamic_array_bound,
            program, diagnostics, size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
        co_await fold_patch_initial_offsets_async(statement.declaration->initializer,
            program, diagnostics, size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    co_await fold_patch_initial_offsets_async(statement.expression, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    co_await fold_patch_initial_offsets_async(statement.condition, program, diagnostics,
        size_of, align_of, source_namespace, caller);
    if (stopped()) co_return;
    for (auto& increment : statement.increments) {
        co_await fold_patch_initial_offsets_async(increment, program, diagnostics,
            size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    if (statement.first) {
        co_await fold_patch_initial_offsets_async(*statement.first, program, diagnostics,
            size_of, align_of, source_namespace, caller);
        if (stopped()) co_return;
    }
    if (statement.second)
        co_await fold_patch_initial_offsets_async(*statement.second, program, diagnostics,
            size_of, align_of, source_namespace, caller);
}

namespace {

EvaluationTask<void> rewrite_patch_sink_indices_async(std::unique_ptr<Expr>& expression,
                                const FunctionDecl* caller,
                                Program& program,
                                Diagnostics& diagnostics) {
    if (!expression) co_return;
    const auto epoch = program.evaluation_resource_errors;
    if (expression->kind == Expr::Kind::Parenthesized) {
        co_await rewrite_patch_sink_indices_async(expression->left, caller, program,
                                   diagnostics);
        co_return;
    }
    if (expression->kind != Expr::Kind::Binary) co_return;
    if (expression->text == "member") {
        co_await rewrite_patch_sink_indices_async(expression->left, caller, program,
                                   diagnostics);
        co_return;
    }
    if (expression->text != "index") co_return;
    co_await rewrite_patch_sink_indices_async(expression->left, caller, program,
                               diagnostics);
    if (program.evaluation_resource_errors != epoch) co_return;
    if (expression->right) {
        if (contains_layout_query(*expression->right)) co_return;
        (void)(co_await rewrite_required_integer_async(
            expression->right, caller, program, diagnostics,
            builtin_type(BuiltinType::Uptr)));
    }
}

} // namespace

EvaluationTask<void> rewrite_eval_expr_async(std::unique_ptr<Expr>& expression,
                       FunctionDecl* caller, Program& program,
                       Diagnostics& diagnostics,
                       bool opportunistic,
                       bool required_context,
                       bool runtime_context,
                       EvalCallRewrite call_rewrite) {
    if (!expression) co_return;
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    runtime_context = runtime_context || expression->runtime_staged;

    if (expression->kind == Expr::Kind::Sizeof || expression->kind == Expr::Kind::Alignof ||
        expression->kind == Expr::Kind::Offsetof ||
        atomic_builtin(*expression) == AtomicBuiltin::IsLockFree) {
        // Resolve known queries while translation-only declarations still
        // exist. Never rewrite/execute the unevaluated operand's calls. Local
        // or dynamic object queries not yet known here remain for typed HIR.
        Evaluator evaluator(program, diagnostics, caller);
        // Resolved local binder identities distinguish shadowed declarations.
        // Supply their types (never cell values) while eval-only callees still
        // exist, so a mixed local/call operand can be typed before erasure.
        GenericExpansionState query_scope;
        if (caller) collect_function_types(*caller, query_scope);
        if (const auto value = co_await evaluator.required_integer_with_types_async(*expression, query_scope.local_types))
            replace_eval_value(expression, *value);
        else if (stopped() || expression->kind == Expr::Kind::Offsetof)
            evaluator.diagnose(expression->location);
        else if (expression->kind == Expr::Kind::Sizeof && expression->left &&
                 expression->left->kind != Expr::Kind::Name) {
            // A pointer to a VLA retains the original array's extent. HIR
            // already knows how to read that count from a named array.
            const auto type = infer_generic_actual(*expression->left, caller, program, query_scope, false);
            if (type && type->rare->extent_owner) expression->left = clone_expr(*type->rare->extent_owner);
        }
        co_return;
    }

    if (expression->kind == Expr::Kind::Quote) {
        diagnostics.error(expression->location, "$::quote cannot enter runtime expressions");
        co_return;
    }

    if (expression->kind == Expr::Kind::Call && expression->left &&
        expression->left->kind == Expr::Kind::Name &&
        expression->left->text == "$::patch" &&
        !expression->arguments.empty() && expression->arguments.size() <= 2) {
        if (expression->arguments.size() == 2)
            co_await rewrite_patch_sink_indices_async(expression->arguments[1], caller, program,
                                       diagnostics);
        if (stopped()) co_return;
        auto& initial = expression->arguments.front();
        // The initial is a required constant, not an opportunistic runtime
        // fold. Evaluate it as a whole so casts/arithmetic, generic layout
        // queries and untaken arms retain their ordinary constant semantics.
        // Symbolic address initials retain their relocation representation.
        if (!contains_relocation_candidate(*initial, program,
                caller ? caller->source_namespace : std::string_view{}) &&
            (!contains_layout_query(*initial) || program.evaluation_size_of)) {
            Evaluator evaluator(program, diagnostics, caller);
            if (const auto value = co_await evaluator.required_integer_async(*initial)) {
                replace_eval_value(initial, *value);
                co_return;
            }
            if (stopped()) {
                evaluator.diagnose(initial->location);
                co_return;
            }
        }
    }

    if (expression->kind == Expr::Kind::AggregateInitializer) {
        for (auto& entry : expression->initializer_entries) {
            for (auto& designator : entry.designators) {
                for (auto* bound : designator.bounds()) {
                    if (*bound) {
                        (void)(co_await rewrite_required_integer_async(
                            *bound, caller, program, diagnostics,
                            builtin_type(BuiltinType::Uptr)));
                        if (stopped()) co_return;
                    }
                }
            }
            co_await rewrite_eval_expr_async(entry.value, caller, program, diagnostics,
                              opportunistic, required_context,
                              runtime_context);
            if (stopped()) co_return;
        }
        co_return;
    }

    const auto direct_builtin_call = [&](std::string_view name) {
        return expression->kind == Expr::Kind::Call &&
               expression->left &&
               expression->left->kind == Expr::Kind::Name &&
               expression->left->text == name;
    };

    // A runtime wrapper is a staging barrier for its complete operand. Remove
    // the marker before HIR construction, but deliberately do not fold the
    // enclosed expression in this pass. The operand keeps the barrier, so an
    // enclosing call, or a later evaluation of this body, cannot enter it.
    if (direct_builtin_call("$::runtime")) {
        if (expression->arguments.size() != 1) {
            diagnostics.error(expression->location,
                              "$::runtime requires exactly one expression");
            co_return;
        }
        // A required expression keeps the marker: evaluation rejects it if
        // the selected path reaches it.
        if (required_context) co_return;
        expression = std::move(expression->arguments.front());
        expression->runtime_staged = true;
        co_await rewrite_eval_expr_async(expression, caller, program, diagnostics, false,
                          false, true, call_rewrite);
        co_return;
    }

    // Forced evaluation owns the complete operand. The evaluator recursively
    // interprets visible ordinary functions, so nested calls need no separate
    // source rewrite first.
    if (direct_builtin_call("$::eval")) {
        if (runtime_context) {
            diagnostics.error(
                expression->location,
                "$::eval cannot appear inside a $::runtime expression");
            co_return;
        }
        if (expression->arguments.size() != 1) {
            diagnostics.error(expression->location,
                              "$::eval requires exactly one expression");
            co_return;
        }
        Evaluator evaluator(program, diagnostics, caller);
        auto value = co_await evaluator.expression_async(*expression->arguments.front());
        if (!value) {
            evaluator.diagnose(expression->location);
            co_return;
        }
        if (value->extra().literal) {
            value->edit().address = string_address(program, *value);
            replace_eval_value(expression, *value);
            co_return;
        }
        if (value->pointer()) {
            diagnostics.error(
                expression->location,
                "a translation-time pointer cannot escape through $::eval");
            co_return;
        }
        if (value->extra().bytes || value->extra().buffer) {
            diagnostics.error(expression->location,
                "meta byte values cannot enter runtime expressions");
            co_return;
        }
        materialize_eval_value(expression, *value, diagnostics, true, &program);
        co_return;
    }

    if (expression->kind == Expr::Kind::Call && expression->left &&
        expression->left->kind == Expr::Kind::Name &&
        (expression->left->text == "$::embed" ||
         expression->left->text == "$::meta::len" ||
         expression->left->text == "$::meta::at" ||
         expression->left->text == "$::meta::slice" ||
         expression->left->text == "$::meta::concat" ||
         expression->left->text == "$::meta::data" ||
         expression->left->text == "$::meta::alloc" ||
         expression->left->text == "$::meta::cap" ||
         expression->left->text == "$::meta::freeze")) {
        Evaluator evaluator(program, diagnostics, caller);
        const auto value = co_await evaluator.required_scalar_async(*expression);
        if (!value) evaluator.diagnose(expression->location);
        else if (value->pointer()) diagnostics.error(expression->location, "a translation-time pointer cannot escape");
        else replace_eval_value(expression, *value);
        co_return;
    }

    if (expression->left) {
        co_await rewrite_eval_expr_async(expression->left, caller, program, diagnostics,
                          opportunistic, required_context, runtime_context,
                          expression->kind == Expr::Kind::Parenthesized
                              ? call_rewrite : EvalCallRewrite::Fold);
        if (stopped()) co_return;
    }
    if (expression->right) {
        co_await rewrite_eval_expr_async(expression->right, caller, program, diagnostics,
                          opportunistic, required_context, runtime_context);
        if (stopped()) co_return;
    }
    if (expression->third) {
        co_await rewrite_eval_expr_async(expression->third, caller, program, diagnostics,
                          opportunistic, required_context, runtime_context);
        if (stopped()) co_return;
    }
    for (auto& argument : expression->arguments) {
        co_await rewrite_eval_expr_async(argument, caller, program, diagnostics,
                          opportunistic, required_context, runtime_context);
        if (stopped()) co_return;
    }
    if (expression->kind != Expr::Kind::Call || !expression->left ||
        expression->left->kind != Expr::Kind::Name) {
        co_return;
    }

    const auto candidates = function_candidates(program, caller, *expression->left);
    auto* function = candidates(
        [](const FunctionDecl& candidate) {
            return candidate.body != nullptr &&
                   candidate.attribute("macro") == nullptr;
        });
    auto* required_declaration = candidates(
        [](const FunctionDecl& candidate) {
            return evaluation_only(candidate);
        });
    if (runtime_context) {
        if (required_declaration) {
            diagnostics.error(
                expression->location,
                "eval-only function '" + required_declaration->name +
                    "' cannot be called inside $::runtime");
        }
        co_return;
    }
    const bool required =
        (function && evaluation_only(*function)) ||
        required_declaration != nullptr || required_context;
    if ((function && runtime_only(*function) && !required) ||
        (!function && !required) ||
        ((!opportunistic || call_rewrite == EvalCallRewrite::PreserveRoot) && !required)) {
        co_return;
    }

    // Optional folding is a fresh speculative sandbox. Its exhaustion cannot
    // publish a mandatory failure event or abort the surviving runtime call.
    // Required evaluations retain the original diagnostic/resource channel.
    std::ostringstream speculative_output;
    Diagnostics speculative_diagnostics(speculative_output);
    Evaluator evaluator(program, required ? diagnostics : speculative_diagnostics, caller);
    if (!required) evaluator.resource_reporting(Evaluator::ResourceReporting::Speculative);
    auto value = co_await evaluator.expression_async(*expression);
    if (!value) {
        if (required) evaluator.diagnose(expression->location);
        co_return;
    }
    if (value->pointer()) {
        if (required && value->extra().literal) {
            value->edit().address = string_address(program, *value);
            replace_eval_value(expression, *value);
        } else if (required) {
            diagnostics.error(
                expression->location,
                "an evaluation-only call cannot return a translation-time "
                "pointer");
        }
        co_return;
    }
    if (value->extra().bytes || value->extra().buffer) {
        diagnostics.error(expression->location,
            "meta byte values cannot enter runtime expressions");
        co_return;
    }
    materialize_eval_value(expression, *value, diagnostics, required, required ? &program : nullptr);
}

EvaluationTask<void> fold_static_initializer_async(Expr& initializer, TypePtr type,
                             Program& program, Diagnostics& diagnostics,
                             const LayoutQuery* size_of,
                             const LayoutQuery* align_of,
                             std::string_view source_namespace,
                             const FunctionDecl* caller) {
    if (!type ||
        initializer.kind != Expr::Kind::AggregateInitializer) {
        co_return;
    }
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    std::size_t cursor{};
    for (auto& entry : initializer.initializer_entries) {
        if (stopped()) co_return;
        const auto* first = entry.designators.empty()
                                ? nullptr
                                : &entry.designators.front();
        std::size_t selected = cursor;
        if (first && first->kind ==
                         Expr::InitializerDesignator::Kind::Index &&
            first->final_index() &&
            first->final_index()->evaluated_integer &&
            first->final_index()->evaluated_integer->value.high == 0) {
            selected = static_cast<std::size_t>(
                first->final_index()->evaluated_integer->value.low);
        } else if (first && first->kind ==
                                Expr::InitializerDesignator::Kind::Member &&
                   type->kind == Type::Kind::Record) {
            if (const auto record = program.record_definition(type->nominal_key()))
                if (const auto position = designated_position(program, *record, first->member_name()))
                    selected = *position;
        }
        // A base, or a u8 array's leading string, has the list's own type.
        const bool string_base = &entry == &initializer.initializer_entries.front() && !first && entry.value &&
            entry.value->kind == Expr::Kind::String && type->kind == Type::Kind::Array && type->element &&
            type->element->kind == Type::Kind::Builtin && type->element->builtin == BuiltinType::U8;
        auto destination = entry.base || string_base ? type : initializer_child_type(program, type, first, selected);
        cursor = selected + 1;
        for (std::size_t index = first ? 1 : 0;
             destination && index < entry.designators.size(); ++index) {
            destination = initializer_child_type(
                program, destination, &entry.designators[index], 0);
        }
        if (!destination || !entry.value) continue;
        if (const auto unbraced = unbrace_initializer(*entry.value, destination);
            unbraced.value != entry.value.get()) {
            if (!unbraced.value) {
                if (unbraced.error) diagnostics.error(unbraced.error_location, unbraced.error);
                continue;
            }
            auto enclosed = std::move(entry.value->initializer_entries.front().value);
            entry.value = std::move(enclosed);
        }
        const bool byte_string = entry.value->kind == Expr::Kind::String &&
            destination->kind == Type::Kind::Array && destination->element &&
            destination->element->kind == Type::Kind::Builtin && destination->element->builtin == BuiltinType::U8;
        if (entry.value->kind == Expr::Kind::AggregateInitializer) {
            co_await fold_static_initializer_async(*entry.value, destination, program,
                                    diagnostics, size_of, align_of,
                                    source_namespace, caller);
        } else if ((destination->kind == Type::Kind::Record || destination->kind == Type::Kind::Vector ||
                    destination->kind == Type::Kind::Array) && !byte_string &&
                   entry.value->kind != Expr::Kind::ByteSequence) {
            // An aggregate value is the image of a translation-time value.
            Evaluator evaluator(program, diagnostics, caller, std::string(source_namespace), size_of, align_of);
            const auto value = co_await evaluator.required_object_async(*entry.value, destination);
            if (!value) evaluator.diagnose(entry.value->location);
            else materialize_eval_value(entry.value, *value, diagnostics, true, &program);
        } else if (is_label_type(destination)) {
            Evaluator evaluator(program, diagnostics, caller,
                                std::string(source_namespace), size_of, align_of);
            auto label = co_await evaluator.required_label_async(*entry.value);
            if (label) entry.value = std::move(label);
            else evaluator.diagnose(entry.value->location);
        } else if (destination->kind == Type::Kind::Pointer) {
            (void)(co_await fold_pointer_integer_initializer_async(entry.value, program, diagnostics,
                caller, source_namespace, size_of, align_of));
        } else if (is_integer(destination) && destination->builtin != BuiltinType::Bool) {
            bind_label_conversions(entry.value, caller, program);
            if (contains_relocation_candidate(*entry.value, program,
                                              source_namespace)) continue;
            const bool target_dependent =
                contains_layout_query(*entry.value);
            if (target_dependent && ((!size_of && !program.evaluation_size_of) ||
                                     (!align_of && !program.evaluation_align_of))) continue;
            if (!target_dependent) {
                (void)(co_await rewrite_required_integer_async(entry.value, caller, program,
                                               diagnostics));
                continue;
            }
            Evaluator evaluator(program, diagnostics, caller,
                                std::string(source_namespace), size_of,
                                align_of);
            const auto value = co_await evaluator.required_integer_async(*entry.value);
            if (!value) {
                evaluator.diagnose(entry.value->location);
                continue;
            }
            replace_eval_value(entry.value, *value);
        } else if (is_floating(destination) || (is_integer(destination) && destination->builtin == BuiltinType::Bool)) {
            if (!contains_layout_query(*entry.value) ||
                ((size_of || program.evaluation_size_of) &&
                 (align_of || program.evaluation_align_of))) {
                (void)(co_await rewrite_required_scalar_initializer_async(entry.value, caller,
                    program, diagnostics, destination, size_of, align_of,
                    source_namespace));
            }
        }
    }
}

EvaluationTask<void> rewrite_eval_statement_async(Statement& statement, FunctionDecl* caller,
                            Program& program, Diagnostics& diagnostics,
                            bool opportunistic) {
    const auto epoch = program.evaluation_resource_errors;
    const auto stopped = [&] { return program.evaluation_resource_errors != epoch; };
    for (auto& child : statement.statements) {
        co_await rewrite_eval_statement_async(*child, caller, program, diagnostics,
                               opportunistic);
        if (stopped()) co_return;
    }
    if (statement.declaration) {
        if (statement.declaration->dynamic_array_bound) {
            co_await rewrite_eval_expr_async(statement.declaration->dynamic_array_bound,
                              caller, program, diagnostics, opportunistic);
            if (stopped()) co_return;
        }
        if (statement.declaration->initializer) {
            co_await rewrite_eval_expr_async(statement.declaration->initializer, caller,
                              program, diagnostics, opportunistic);
            if (stopped()) co_return;
            if (!statement.declaration->dynamic_array_bound) {
                std::optional<GenericExpansionState> scope;
                infer_initializer_array_bound(
                    statement.declaration->type,
                    statement.declaration->initializer.get(), diagnostics, [&](const Expr& value) {
                        if (!scope) {
                            scope.emplace();
                            if (caller) collect_function_types(*caller, *scope);
                        }
                        return infer_generic_actual(value, caller, program, *scope, false);
                    });
            }
        }
    }
    if (statement.expression) {
        // A mandatory tail transfer must keep its returned call until ABI
        // lowering. Its operands may still fold, and explicit/implicit
        // required evaluation keeps its normal checks and diagnostics.
        const bool musttail = statement.kind == Statement::Kind::Return &&
            std::any_of(statement.attributes.begin(), statement.attributes.end(),
                [](const Attribute& attribute) { return attribute.name == "musttail"; });
        co_await rewrite_eval_expr_async(statement.expression, caller, program, diagnostics,
                          opportunistic, false, false,
                          musttail ? EvalCallRewrite::PreserveRoot : EvalCallRewrite::Fold);
        if (stopped()) co_return;
        if (statement.kind == Statement::Kind::Case) {
            Evaluator evaluator(program, diagnostics, caller);
            const auto value = co_await evaluator.expression_async(*statement.expression);
            if (stopped()) co_return;
            if (!value || value->pointer() || !is_integer(value->type)) {
                diagnostics.error(statement.location,
                    "case requires a translation-time integer constant");
            } else {
                replace_eval_value(statement.expression, *value);
            }
        }
    }
    if (statement.condition) {
        co_await rewrite_eval_expr_async(statement.condition, caller, program, diagnostics,
                          opportunistic);
        if (stopped()) co_return;
    }
    for (auto& increment : statement.increments) {
        co_await rewrite_eval_expr_async(increment, caller, program, diagnostics,
                          opportunistic);
        if (stopped()) co_return;
    }
    if (statement.first) {
        co_await rewrite_eval_statement_async(*statement.first, caller, program, diagnostics,
                               opportunistic);
        if (stopped()) co_return;
    }
    if (statement.second) {
        co_await rewrite_eval_statement_async(*statement.second, caller, program, diagnostics,
                               opportunistic);
        if (stopped()) co_return;
    }
}

} // namespace cross
