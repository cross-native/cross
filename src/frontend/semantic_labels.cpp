// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lookup.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

bool is_label_type(const TypePtr& type) {
    return type && type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Label;
}

bool evaluation_only(const FunctionDecl& function) {
    return function.attribute("eval_only") || function.has_meta_signature();
}

const char* label_address_error(const LabelAddressConstant& address) {
    // Type lookup may recognize a label in a translation-only body, but no
    // address value may survive erasure of that body. Do not retain a source
    // owner/declaration handle that can never become an emitted HIR label.
    if (!address.owner) return nullptr;
    if (evaluation_only(*address.owner))
        return "cannot take a code label address of a translation-only function";
    if (address.owner->attribute("always_inline"))
        return "taking a label address conflicts with always_inline on its owner";
    return nullptr;
}

std::unique_ptr<Expr> label_constant_expression(
    std::shared_ptr<const LabelAddressConstant> address, SourceLocation location) {
    auto result = std::make_unique<Expr>();
    result->kind = Expr::Kind::Name;
    result->location = location;
    result->type = builtin_type(BuiltinType::Label);
    result->text = !address->global_name.empty() ? address->global_name
        : address->owner->name + "::" + address->definition->label_name;
    auto context = std::make_shared<NameLookupContext>();
    context->kind = NameLookupContext::Kind::Exact;
    context->label_address = std::move(address);
    result->name_context = std::move(context);
    return result;
}

std::shared_ptr<const LabelAddressConstant> resolve_label_constant(
    const Expr& source, const FunctionDecl* caller, Program& program,
    std::string* error, const std::function<bool(SourceLocation)>& work) {
    const Expr* value = &source;
    while (value->kind == Expr::Kind::Parenthesized && value->left) value = value->left.get();
    const auto reject = [&](std::string_view message) -> std::shared_ptr<const LabelAddressConstant> {
        if (error) *error = message;
        return {};
    };
    if (value->kind != Expr::Kind::Name)
        return reject("generic label argument requires a visible label address constant");
    if (value->name_context && value->name_context->label_address) return value->name_context->label_address;
    const auto separator = value->text.rfind("::");
    if (separator == std::string::npos &&
        ((value->name_context && value->name_context->kind == NameLookupContext::Kind::Local) ||
         value_namespace(program, caller, NameUse(*value)))) {
        // A value argument is an expression, not the direct-goto name slot.
        // An ordinary value must not silently turn into a same-spelled label.
        // Generic label parameters have already been substituted with their
        // normalized qualified address before this point.
        return reject(
            "generic label argument requires a visible label address constant; "
            "an ordinary value name cannot select a same-spelled label");
    }
    const auto owner_name = separator == std::string::npos
        ? caller ? caller->name : std::string{}
        : value->text.substr(0, separator);
    const auto label_name = separator == std::string::npos
        ? value->text : value->text.substr(separator + 2);
    NameUse owner_use(*value);
    owner_use.spelling = owner_name;
    NameLookupContext current_owner;
    if (separator == std::string::npos) {
        // The implicit owner is already a selected function, not a relative
        // name to look up again under the argument's lexical namespace.
        current_owner.kind = NameLookupContext::Kind::Exact;
        owner_use.context = &current_owner;
    }
    const auto* owner = resolve_function(
        program, caller, owner_use,
        [](const FunctionDecl& candidate) { return candidate.body != nullptr; });
    if (!owner) {
        owner = resolve_function(
            program, caller, owner_use,
            [](const FunctionDecl&) { return true; });
    }
    if (separator == std::string::npos && caller && evaluation_only(*caller)) {
        // Macro/expander definitions are not runtime callable entries. Their
        // own labels still have a source type in unevaluated queries. Retain
        // this lexical owner; label_address_error forbids exposing its value.
        owner = caller;
    }
    if (!owner || label_name.empty()) {
        return reject("generic label argument does not name a visible function label");
    }
    const auto qualified = owner->name + "::" + label_name;
    const bool declared = std::any_of(
        program.global_labels.begin(), program.global_labels.end(),
        [&](const GlobalLabelDecl& label) {
            return label.qualified_name == qualified;
        });
    auto address = std::make_shared<LabelAddressConstant>();
    address->owner = owner;
    const auto location = value->name_context && value->name_context->last_component_location.valid()
        ? value->name_context->last_component_location : value->location;
    const NameKey key(label_name, location);
    const auto binding = resolved_label_binding(NameUse(*value));
    std::vector<const Statement*> pending;
    if (owner->body) pending.push_back(owner->body.get());
    std::uint64_t ordinal = 0;
    while (!pending.empty()) {
        const auto* statement = pending.back();
        pending.pop_back();
        if (work && !work(statement->location)) return {};
        if (statement->kind == Statement::Kind::Label) {
            ++ordinal;
            const NameKey candidate(statement->label_name, statement->label_location);
            const bool matches = statement->global_label || candidate == key ||
                (separator != std::string::npos && !candidate.context.value && candidate.fresh == key.fresh);
            const bool bound =
                (!binding.scope || binding.scope == statement->label_binding.scope) &&
                (binding.kind != LabelBinding::Kind::Reference ||
                 binding.declaration == statement->label_binding.declaration);
            if (statement->label_name == label_name && matches && bound) {
                address->definition = statement;
                address->ordinal = ordinal;
                if (statement->global_label) address->global_name = qualified;
                break;
            }
        }
        if (statement->second) pending.push_back(statement->second.get());
        if (statement->first) pending.push_back(statement->first.get());
        for (auto at = statement->statements.rbegin(); at != statement->statements.rend(); ++at)
            pending.push_back(at->get());
    }
    if (!address->definition && declared && !binding.scope &&
        binding.kind == LabelBinding::Kind::Unknown) address->global_name = qualified;
    if ((!address->definition && address->global_name.empty()) || !owner->generic_parameters.empty()) {
        return reject("generic label argument requires a visible label in a concrete function");
    }
    return address;
}

// An explicit uptr conversion of a function label is a code-address
// relocation, like `(uptr)&function`. Resolve the label while its lexical
// owner is known; every other label use, and an unavailable label address,
// keeps its evaluated meaning and diagnostics.
void bind_label_conversions(std::unique_ptr<Expr>& root, const FunctionDecl* owner,
                            Program& program) {
    std::vector<Expr*> pending{root.get()};
    while (!pending.empty()) {
        auto* node = pending.back();
        pending.pop_back();
        if (!node || node->kind == Expr::Kind::Sizeof || node->kind == Expr::Kind::Alignof ||
            node->kind == Expr::Kind::Offsetof) continue;
        if (node->kind == Expr::Kind::Cast && node->left && node->type &&
            node->type->kind == Type::Kind::Builtin && node->type->builtin == BuiltinType::Uptr) {
            auto* operand = &node->left;
            while ((*operand)->kind == Expr::Kind::Parenthesized && (*operand)->left)
                operand = &(*operand)->left;
            if ((*operand)->kind == Expr::Kind::Name)
                if (auto address = resolve_label_constant(**operand, owner, program);
                    address && !label_address_error(*address)) {
                    *operand = label_constant_expression(std::move(address), (*operand)->location);
                    continue;
                }
        }
        for (auto& argument : node->arguments) pending.push_back(argument.get());
        pending.push_back(node->third.get());
        pending.push_back(node->right.get());
        pending.push_back(node->left.get());
    }
}

} // namespace cross
