// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/source_type_query.hpp"
#include "frontend/token_tree.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

bool has_attribute(const std::vector<Attribute>& attributes, std::string_view name);

// Reachability of the closing brace, before any optimization or evaluation
// can erase a source path. TypedWarnings records known selector values.
class FunctionEnd {
public:
    FunctionEnd(Program& program, const FunctionDecl& function)
        : program_(program), function_(&function) {}

    void constant(const Expr& expr, const EvalValue& value);

    void selector_type(const Expr& selector, const TypePtr& type);

    // A write can reach a raw exit after the name has gone out of scope.
    // A later binding of the same register can overwrite it on the way.
    struct RegisterFlow {
        struct Write {
            std::string_view reg;
            std::size_t local;
        };
        std::unordered_map<const Expr*, Write> writes;
        std::unordered_set<std::size_t> observed;
    };

    bool reaches_end(const Statement& body, RegisterFlow* registers = nullptr);

private:
    std::optional<UInt128> constant(const Expr& expr) const;

    std::optional<bool> truth(const Expr& expr) const;

    bool stops(const Expr* expr);

    bool indirect_target(const Statement& label);

    Program& program_;
    const FunctionDecl* function_;
    std::unordered_map<const Expr*, UInt128> constants_;
    std::unordered_map<const Expr*, IntegerType> selector_types_;
    std::optional<std::unordered_set<const Statement*>> addressed_labels_;
};

// The source checks that read the written program before generic
// instantiation: [[fallthrough]] placement, which is a constraint, and the
// warnings about unused names, namespace shadowing, implicit fall-through, and
// unreachable statements.
class SourceWarnings {
public:
    SourceWarnings(Program& program, Diagnostics& diagnostics)
        : program_(program), diagnostics_(diagnostics) {}

    void run();

private:
    struct Report {
        SourceLocation location;
        Warning warning;
        std::string message;
        std::optional<std::pair<SourceLocation, std::string>> note;
    };

    void warn(SourceLocation location, Warning warning, std::string message,
              std::optional<std::pair<SourceLocation, std::string>> note = {});

    void report();

    // --- Fall-through ---

    enum class Exit { Falls, Jumps, Intentional };
    struct Completion {
        Exit exit{Exit::Falls};
        // The statement that may complete normally.
        const Statement* falls{};
    };

    static bool breaks(const Statement& statement);

    static bool own_default(const Statement& statement);

    Completion completion(const Statement& statement, bool mark = true);

    // --- Unreachable statements ---

    static bool entered(const Statement& statement);

    static bool runs(const Statement& statement);

    void unreachable(const Statement& block);

    void switches(const Statement& statement);

    // --- Unused names ---

    struct Local {
        NameKey key;
        SourceLocation location;
        std::string name;
        bool parameter{};
        bool exempt{};
        bool used{};
        bool assigned{};
        std::string_view reg{};
    };

    void declare(Local local, const TypePtr& type);

    void use(const Expr& expression, const Expr* write);

    void namespace_shadow(const Expr& expression, const FunctionDecl* caller,
                          std::string_view name_space = {});

    void reference(const Expr& expression, std::string_view name_space,
                   const std::vector<std::string>& imports, const std::string& unit);

    const Expr* written_name(const Expr* target, bool update);

    void expressions(const Expr* root, bool discarded = false);

    void type_expressions(const TypePtr& type);

    void close_scope();

    void check_locals(const FunctionDecl& function);

    void statement(const Statement& node);

    void names(const FunctionDecl& function);

    void file_scope_references();

    bool aliased(const std::string& name, const std::vector<Attribute>& attributes) const;

    void static_functions();

    void static_objects();

    Program& program_;
    Diagnostics& diagnostics_;
    const FunctionDecl* function_{};
    bool library_{};
    bool namespace_shadow_{};
    bool track_references_{};
    std::vector<Report> reports_;
    std::vector<const Statement*> fallthroughs_;
    std::unordered_set<const Statement*> valid_fallthroughs_;
    std::vector<Local> locals_;
    FunctionEnd::RegisterFlow registers_;
    GenericExpansionState types_;
    std::vector<std::vector<std::size_t>> scopes_;
    std::set<std::tuple<std::string, std::string, const FreshIdentifier*>> referenced_;
    std::set<std::string> alias_targets_;
};

bool validate_check_attributes(Program& program, Diagnostics& diagnostics);

// One evaluator per [[checker]] function for a whole program, suspended
// between the calls it checks, so that each function the checker calls is
// prepared and validated once.
struct CheckerEvaluators {
    std::vector<std::pair<const FunctionDecl*, std::unique_ptr<Evaluator>>> evaluators;
    // Expansions can themselves contain direct calls. Keep the active
    // expanders until their replacement bodies have been visited.
    std::unordered_map<const FunctionDecl*, std::vector<const FunctionDecl*>> active;
};

// Warnings and call checkers that need the types of expressions. A
// function is read after source validation and before translation-time
// calls are folded, so a constant is one the source writes and each call
// keeps its arguments.
class TypedWarnings {
public:
    TypedWarnings(Program& program, Diagnostics& diagnostics, const FunctionDecl& function,
                  CheckerEvaluators& checkers)
        : program_(program), diagnostics_(diagnostics), function_(function), checkers_(checkers) {}

    static bool cast_warnings(const Diagnostics& diagnostics);

    static bool wanted(Program& program, const Diagnostics& diagnostics);

    EvaluationTask<void> run_async();

    EvaluationTask<void> root_async(const Expr& expression, const TypePtr& destination = {},
                                   std::vector<std::pair<NameKey, TypePtr>> locals = {});

    EvaluationTask<void> root_casts_async(const Expr& expression, bool has_null_proofs,
                                          std::vector<std::pair<NameKey, TypePtr>> locals = {});

private:
    static bool conversions(const Diagnostics& diagnostics);

    TypePtr type(const Expr& expression, bool decay = true);

    void forget() { memo_ = {}; }

    void warn(Warning warning, SourceLocation location, const std::string& message);

    bool local(const Expr& name) const;

    // --- Constants ---

    bool written_constant(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> constant_async(const Expr& expression,
                                                       const TypePtr& destination = {});

    // --- Arithmetic types ---

    std::optional<Arithmetic> arithmetic(const TypePtr& type) const;

    static bool holds(IntegerType destination, IntegerType source);

    static std::optional<Warning> unsafe_type(const Arithmetic& source, const Arithmetic& target);

    bool constant_fits(const EvalValue& value, const Arithmetic& target) const;

    EvaluationTask<std::optional<Warning>> unsafe_async(const Expr& expression, const Arithmetic& target);

    EvaluationTask<void> missing_fields_async(const Expr& list, const TypePtr& destination);

    // --- -Wconversion, -Wsign-conversion, -Wfloat-conversion ---

    EvaluationTask<void> conversion_async(const Expr& value, const TypePtr& destination);

    void constant_conversion(const EvalValue& constant, const Arithmetic& source, const Arithmetic& target,
                             SourceLocation location, const std::string& from, const std::string& to);

    // --- -Wenum-conversion ---

    static bool enumeration(const TypePtr& type);

    bool belongs(const Expr& expression, const TypePtr& wanted);

    EvaluationTask<bool> stands_for_async(const Expr& expression, const TypePtr& wanted);

    EvaluationTask<void> enumeration_async(const Expr& value, const TypePtr& wanted);

    static std::string operand_name(const TypePtr& type);

    EvaluationTask<void> enumeration_comparison_async(const Expr& left, const Expr& right, SourceLocation location);

    // --- Explicit casts ---

    static bool non_address_integer(const TypePtr& type);

    EvaluationTask<bool> null_integer_async(const Expr& operand);

    static bool generic_carrier_cast(const FunctionType& from, const FunctionType& to);

    EvaluationTask<void> cast_async(const Expr& node);

    // --- -Wsign-compare ---

    EvaluationTask<bool> nonnegative_async(const Expr& expression);

    EvaluationTask<void> comparison_async(const Expr& node);

    // --- -Warray-bounds ---

    static const Expr& unparenthesized(const Expr& expression);

    EvaluationTask<void> subscript_async(const Expr& node, bool addressed);

    EvaluationTask<bool> unselected_async(const Expr& condition, bool taken);

    // --- Call checkers ---

    EvaluationTask<void> call_async(const Expr& call);

    EvaluationTask<std::shared_ptr<CallSiteValue>> call_site_async(const Expr& call, const FunctionDecl& callee);

    EvaluationTask<std::shared_ptr<const TokenSequence>> run_checker_async(const FunctionDecl& checker, std::shared_ptr<const CallSiteValue> site,
                                           std::optional<Warning> warning);

    EvaluationTask<void> expand_async(const Expr& call, const FunctionDecl& callee,
                                      const FunctionDecl& expander, const CallSiteValue& site,
                                      const TokenSequence& tokens);

    // --- Traversal ---

    EvaluationTask<void> expression_async(const Expr& node);

    EvaluationTask<void> statement_async(const Statement& node);

    Program& program_;
    Diagnostics& diagnostics_;
    const FunctionDecl& function_;
    CheckerEvaluators& checkers_;
    // The operand of the `&` that the walk entered last.
    const Expr* addressed_{};
    // Within a branch that a constant condition does not select.
    bool unselected_{};
    // The types that the enclosing switches select on.
    std::vector<TypePtr> selectors_;
    std::uint64_t resources_{program_.evaluation_resource_errors};
    bool library_{};
    bool has_null_proofs_{};
    GenericExpansionState types_;
    SourceTypeMemo memo_;
    std::optional<FunctionEnd> end_;
};

} // namespace cross
