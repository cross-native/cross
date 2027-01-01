// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/semantic_generics.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

std::string namespace_prefix(std::string_view name);

FunctionDecl* lexical_function(Program& program, const std::shared_ptr<const FunctionScopeIdentity>& scope);

FunctionDecl* object_lexical_function(Program& program, const ObjectDecl& object);

FunctionDecl* assertion_lexical_function(Program& program, const StaticAssertDecl& assertion);

const char* constant_object_error(const Program& program, const ObjectDecl& object);

std::string lookup_source_unit(NameUse name, const FunctionDecl* caller);

std::optional<std::string> value_namespace(
    const Program& program, const FunctionDecl* caller, NameUse name,
    std::string_view fallback_namespace = {});

const ObjectDecl* resolve_object(const Program& program,
                                const FunctionDecl* caller, NameUse name);

// Resolve the namespace and linkage once when a call needs both a
// declaration and a definition. The spans last until the next declaration.
inline auto function_candidates(Program& program, const FunctionDecl* caller, NameUse name) {
    const auto selected = value_namespace(program, caller, name);
    std::array<std::span<FunctionDecl* const>, 2> candidates{};
    if (selected)
        candidates = {program.functions_named(*selected), program.evaluation_definitions_named(*selected)};
    return [candidates, unit = selected ? lookup_source_unit(name, caller) : std::string{}]
           (const auto& predicate) -> FunctionDecl* {
        FunctionDecl* shared = nullptr;
        for (const auto declarations : candidates) {
            for (auto* candidate : declarations) {
                if (!predicate(*candidate)) continue;
                if (candidate->linkage == Linkage::Static) {
                    if (unit.empty() || candidate->source_unit == unit) return candidate;
                } else if (!shared) {
                    shared = candidate;
                }
            }
        }
        return shared;
    };
}

template <typename Predicate>
FunctionDecl* resolve_function(Program& program, const FunctionDecl* caller,
                               NameUse name, Predicate predicate) {
    return function_candidates(program, caller, name)(predicate);
}

bool install_operator_bindings(Program& program, Diagnostics& diagnostics,
                               GenericExpansionState& state);

enum class SourceMemberIssue { None, NotMember, UnknownType, NotPointer, NotRecord, IncompleteRecord, MissingMember,
    AmbiguousMember };

template<class TypeOf>
const RecordMemberDecl* source_record_member(const Expr& expression, const Program& program,
                                             const TypeOf& type_of, TypePtr* owner_type = nullptr,
                                             SourceMemberIssue* issue = nullptr) {
    const auto reject = [&](SourceMemberIssue reason) -> const RecordMemberDecl* {
        if (issue) *issue = reason;
        return nullptr;
    };
    const auto* selected = &expression;
    while (selected->kind == Expr::Kind::Parenthesized && selected->left)
        selected = selected->left.get();
    if (selected->kind != Expr::Kind::Binary ||
        (selected->text != "member" && selected->text != "pointer_member") ||
        !selected->left || !selected->right || selected->right->kind != Expr::Kind::Name)
        return reject(SourceMemberIssue::NotMember);
    auto owner = type_of(*selected->left);
    if (!owner || owner->kind == Type::Kind::Generic) return reject(SourceMemberIssue::UnknownType);
    if (selected->text == "pointer_member") {
        if (owner->kind == Type::Kind::Array) owner = qualified_element_type(owner);
        else if (owner->kind == Type::Kind::Pointer) owner = owner->pointee;
        else return reject(SourceMemberIssue::NotPointer);
    }
    if (!owner || owner->kind == Type::Kind::Generic) return reject(SourceMemberIssue::UnknownType);
    if (owner->kind != Type::Kind::Record) return reject(SourceMemberIssue::NotRecord);
    const auto record = program.record_definition(owner->nominal_key());
    if (!record) return reject(SourceMemberIssue::IncompleteRecord);
    const auto lookup = find_record_member(program, *record, member_name(*selected->right));
    if (lookup.ambiguous) return reject(SourceMemberIssue::AmbiguousMember);
    if (!lookup.member()) return reject(SourceMemberIssue::MissingMember);
    if (issue) *issue = SourceMemberIssue::None;
    if (owner_type) *owner_type = member_lookup_owner(owner, lookup);
    return lookup.member();
}

std::optional<std::size_t> designated_position(const Program& program, const RecordDecl& record,
                                               const MemberName& name);

struct OperatorBinding {
    std::string token;
    std::vector<TypePtr> parameters;
    const FunctionDecl* function{};

    bool matches(std::string_view spelling, const std::vector<TypePtr>& operands) const {
        return token == spelling && parameters.size() == operands.size() &&
            std::equal(parameters.begin(), parameters.end(), operands.begin(),
                [](const TypePtr& left, const TypePtr& right) { return same_type(left, right); });
    }

    bool same_function(const FunctionDecl& candidate) const {
        return function->name == candidate.name && function->linkage == candidate.linkage &&
            (function->linkage != Linkage::Static || function->source_unit == candidate.source_unit);
    }
};

std::optional<unsigned> operator_arity(std::string_view token,
                                      unsigned parameter_count);

struct ResolvedEnumerator {
    const EnumDecl* enumeration{};
    const EnumDecl::Enumerator* enumerator{};
};

std::optional<ResolvedEnumerator> resolve_enumerator(
    const Program& program, const FunctionDecl* caller,
    std::string_view current_namespace, NameUse name);

// The value of `true` or `false` where no object, function or enumerator of
// the program takes the name. Callers have looked at local names.
std::optional<bool> predeclared_constant(Program& program, const FunctionDecl* caller,
                                         std::string_view current_namespace, NameUse name);

class OperatorBinder {
public:
    OperatorBinder(Program& program, Diagnostics& diagnostics)
        : program_(program), diagnostics_(diagnostics) {}

    bool refresh(const GenericExpansionState& state);

    void rewrite(std::unique_ptr<Expr>& expression, const FunctionDecl* caller,
                 const GenericExpansionState& state);

private:
    Program& program_;
    Diagnostics& diagnostics_;
    std::size_t next_function_{};
    std::vector<OperatorBinding> bindings_;
};

} // namespace cross
