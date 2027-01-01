// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/record_constraints.hpp"
#include "frontend/semantic_clone.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

std::uint64_t stable_hash(std::string_view text);

void note_instance(Diagnostics& diagnostics, const FunctionDecl& function);

struct GenericArgumentKey {
    enum class Kind { Type, Integer, Address, Label } kind{Kind::Type};
    TypePtr type;
    UInt128 integer;
    AddressConstant address;
    LabelAddressConstant label;

    bool operator==(const GenericArgumentKey& other) const {
        return kind == other.kind &&
            ((!type && !other.type) || same_type(type, other.type)) &&
            integer == other.integer && address == other.address && label == other.label;
    }
};

struct FunctionBindings {
    std::vector<NameKey> locals;
    std::vector<std::pair<NameKey, TypePtr>> local_types;
};

struct FunctionLocalDeclarations {
    FunctionBindings bindings;
    std::vector<VariableDecl*> declarations;
    NameMap<VariableDecl*> named;
};

struct GenericExpansionState : FunctionBindings {
    enum class RecordPreparation { Preparing, Prepared, Failed };
    struct Instance {
        const FunctionDecl* generic{};
        std::vector<GenericArgumentKey> arguments;
        std::string name;
    };
    std::vector<Instance> instances;
    // Instances of generic records and unions, counted against the same budget.
    std::size_t record_instances{};
    // A newly published definition may complete an instance's member list.
    std::unordered_map<NominalTypeKey, std::uint64_t, NominalTypeKeyHash> incomplete_instances;
    // Records whose members' generic record uses have been instantiated.
    std::unordered_set<NominalTypeKey, NominalTypeKeyHash> member_records;
    struct PendingInterface {
        const FunctionDecl* left{};
        const FunctionDecl* right{};
    };
    std::vector<PendingInterface> pending_interfaces;
    std::size_t validated_declarations{};
    std::unordered_set<const FunctionDecl*> rewritten_functions;
    // Objects whose type bounds and initializer are rewritten (true) or
    // being rewritten (false).
    std::unordered_map<const ObjectDecl*, bool> prepared_objects;
    std::unordered_set<const Type*> resolving_queries;
    unsigned depth{};
    GenericPointerResolver pointer_resolver;
    GenericAbiCanonicalizer canonical_abi;
    const FunctionBindings* record_bindings{};
    const FunctionBindings& bindings() const { return record_bindings ? *record_bindings : *this; }
    std::unordered_map<const FunctionDecl*, std::shared_ptr<FunctionLocalDeclarations>> record_owners;
    // An invocation clone dies before this state. The next one can have its
    // address and must not find what was known about it.
    void forget(const FunctionDecl* clone) {
        rewritten_functions.erase(clone);
        record_owners.erase(clone);
    }
    std::unordered_map<NominalTypeKey, RecordPreparation, NominalTypeKeyHash> required_records;
    std::unordered_map<NominalTypeKey, RecordPreparation, NominalTypeKeyHash> required_record_alignments;
    // Shared by every record preparation of this expansion.
    RecordSourceProofs record_proofs;
    // Resolve nominal operators before a required expression can execute or
    // supply a generic argument. The resulting direct call follows the same
    // demand-driven preparation path as a written helper call.
    std::function<void(std::unique_ptr<Expr>&, const FunctionDecl*)> rewrite_operator;
    bool expansion_evaluation{};
    const FunctionDecl* invocation_owner{};
    std::optional<std::uint64_t> resource_epoch;
    bool resource_failed(const Program& program) const {
        return resource_epoch && *resource_epoch != program.evaluation_resource_errors;
    }
};

// Reentrant preparation selects the declaring scope and restores the requester's
// bindings, including any temporary prototype parameters.
struct ScopedGenericBindings {
    GenericExpansionState& state;
    FunctionBindings saved;
    const FunctionBindings* previous;
    explicit ScopedGenericBindings(GenericExpansionState& context, const FunctionBindings* bindings = nullptr)
        : state(context), saved(std::exchange(static_cast<FunctionBindings&>(context), {})),
          previous(std::exchange(context.record_bindings, bindings)) {}
    ~ScopedGenericBindings() {
        static_cast<FunctionBindings&>(state) = std::move(saved);
        state.record_bindings = previous;
    }
};

struct GenericResourceFrame {
    GenericExpansionState& state;
    std::optional<std::uint64_t> previous;
    GenericResourceFrame(GenericExpansionState& expansion, const Program& program)
        : state(expansion), previous(expansion.resource_epoch) {
        if (!previous) state.resource_epoch = program.evaluation_resource_errors;
    }
    ~GenericResourceFrame() { state.resource_epoch = previous; }
};

bool normalize_generic_callable_abis(TypePtr& type,
                                     const GenericExpansionState& state,
                                     Diagnostics& diagnostics,
                                     SourceLocation location);

TypePtr source_function_type(const FunctionDecl& function,
                             const TypeSubstitutions& type_names = {},
                             const ValueSubstitutions& values = {});

bool validate_generic_redeclarations(const Program& program,
                                     GenericExpansionState& state,
                                     Diagnostics& diagnostics);

EvaluationTask<void> rewrite_generic_type_bounds_async(TypePtr type, const FunctionDecl* caller, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling, SourceLocation location = {});

EvaluationTask<void> rewrite_generic_expr_async(std::unique_ptr<Expr>& expression,
    const FunctionDecl* caller, Program& program, Diagnostics& diagnostics,
    GenericExpansionState& state, std::string_view mangling);

const char* source_array_element_error(const TypePtr& type, const Program& program);

void collect_function_types(const FunctionDecl& function, FunctionBindings& state,
                            FunctionLocalDeclarations* declarations = nullptr);

EvaluationTask<bool> prepare_generic_layout_type_async(TypePtr type, EvaluationLayoutKind kind, Program& program,
    Diagnostics& diagnostics, GenericExpansionState& state, std::string_view mangling);

std::string type_requirement_error(const TypeRequirement& requirement);

EvaluationTask<void> rewrite_generic_function_async(FunctionDecl& function, Program& program,
                              Diagnostics& diagnostics,
                              GenericExpansionState& state,
                              std::string_view mangling);

// Starts an evaluation phase for its lifetime and another after it, so that
// the values constant objects take in it serve only its own evaluators.
struct EvaluationPhase {
    Program& program;
    explicit EvaluationPhase(Program& owner) : program(owner) { ++program.evaluation_phase; }
    ~EvaluationPhase() { ++program.evaluation_phase; }
};

bool expand_generics(Program& program, Diagnostics& diagnostics,
                     std::string_view mangling,
                     const GenericPointerResolver& pointer_resolver,
                     const GenericAbiCanonicalizer& canonical_abi);

} // namespace cross
