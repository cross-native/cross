// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/evaluation_task.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cross {

struct OwnedTypeSpelling {
    std::string identity;
    std::string mangling;
};

struct NominalInstantiation {
    std::shared_ptr<const GenericTagOwner> owner;
    std::shared_ptr<const FunctionScopeIdentity> function_scope{
        std::make_shared<const FunctionScopeIdentity>()};
    std::string serialization;
    std::unordered_map<const NominalTypeIdentity*, OwnedTypeSpelling> spellings;
    // The owners of the anonymous members of generic records that the
    // instance owns. Their copies stay generic, under a fresh owner.
    std::unordered_map<const GenericTagOwner*, std::shared_ptr<const GenericTagOwner>> nested_owners;
    mutable std::unordered_map<const NominalTypeIdentity*,
        std::shared_ptr<const NominalTypeIdentity>> identities;

    std::shared_ptr<const GenericTagOwner> owner_of(const std::shared_ptr<const GenericTagOwner>& source) const {
        const auto found = source ? nested_owners.find(source.get()) : nested_owners.end();
        return found == nested_owners.end() ? source : found->second;
    }

    std::shared_ptr<const NominalTypeIdentity> substitute(
        const std::shared_ptr<const NominalTypeIdentity>& source) const {
        if (!source || !owner || !source->generic_owner) return source;
        const auto nested = nested_owners.find(source->generic_owner.get());
        if (source->generic_owner != owner && nested == nested_owners.end()) return source;
        if (const auto found = identities.find(source.get()); found != identities.end())
            return found->second;
        auto identity = std::make_shared<NominalTypeIdentity>(*source);
        identity->generic_owner = nested == nested_owners.end() ? nullptr : nested->second;
        identity->function_scope = function_scope;
        identity->instance_key = serialization;
        if (const auto found = spellings.find(source.get()); found != spellings.end()) {
            identity->spelling = found->second.identity;
            identity->mangling_spelling = found->second.mangling;
        }
        identities.emplace(source.get(), identity);
        return identity;
    }
};

std::unordered_map<const NominalTypeIdentity*, OwnedTypeSpelling> owned_type_spellings(
    const Program& program, const std::shared_ptr<const GenericTagOwner>& owner, const std::string& instance,
    const std::string& mangled_instance);

struct TypeSubstitutions : NameMap<TypePtr> {
    std::shared_ptr<NominalInstantiation> nominal;
    Diagnostics* diagnostics{};
};

using ValueSubstitutions = NameMap<const Expr*>;

ContinuationTask<TypePtr> clone_type_async(const TypePtr& source,
    const TypeSubstitutions& substitutions = {}, const ValueSubstitutions& values = {});

std::shared_ptr<const StringLiteralStorage> string_literal_storage(const Expr& source);

TypePtr clone_type(const TypePtr& source,
    const TypeSubstitutions& substitutions = {}, const ValueSubstitutions& values = {});

std::unique_ptr<Expr> clone_expr(const Expr& source,
    const TypeSubstitutions& types = {}, const ValueSubstitutions& values = {});

std::vector<Attribute> clone_attributes(
    const std::vector<Attribute>& source, const TypeSubstitutions& types,
    const ValueSubstitutions& values);

void keep_type_parameters(TypeSubstitutions& types, const RecordDecl& record);

RecordDecl instantiate_record(const RecordDecl& source, const TypeSubstitutions& outer_types,
                              const ValueSubstitutions& values);

EnumDecl instantiate_enumeration(const EnumDecl& source, const TypeSubstitutions& types,
                                 const ValueSubstitutions& values);

std::unique_ptr<Statement> clone_statement(
    const Statement& source, const TypeSubstitutions& types = {},
    const ValueSubstitutions& values = {});

} // namespace cross
