// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "common/bit_field.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/relocation_addend.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/parser.hpp"
#include "frontend/record_constraints.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

class Evaluator {
    enum class Preparation { Unprepared, Preparing, Ready, Deferred, Invalid };
    struct PreparedRecord {
        std::shared_ptr<RecordDecl> definition;
        Preparation alignment{Preparation::Unprepared};
        Preparation complete{Preparation::Unprepared};
    };
    using RecordViews = std::unordered_map<NominalTypeKey, PreparedRecord, NominalTypeKeyHash>;
public:
    enum class ResourceReporting { Required, Speculative };
    void resource_reporting(ResourceReporting reporting) { resource_reporting_ = reporting; }
    void check_call(std::optional<Warning> warning);
    // Makes this evaluator run a file-scope $::eval item, whose effects run.
    void allow_effects() { effects_ = true; }

    Evaluator(Program& program, Diagnostics& reporter,
              const FunctionDecl* current_function = nullptr,
              std::string current_namespace = {},
              const LayoutQuery* size_of_query = nullptr,
              const LayoutQuery* align_of_query = nullptr,
              const GenericPointerResolver* pointer_resolver = nullptr,
              std::shared_ptr<const SyntaxContext> macro_context = {},
              SyntaxParseCallback syntax_parse = {},
              std::shared_ptr<const SyntaxContext> call_context = {})
        : program_(program), diagnostics_(reporter),
          current_function_(current_function),
          current_namespace_(std::move(current_namespace)),
          size_of_(size_of_query ? size_of_query :
              (program.evaluation_size_of ? &program.evaluation_size_of : nullptr)),
          align_of_(align_of_query ? align_of_query :
              (program.evaluation_align_of ? &program.evaluation_align_of : nullptr)),
          pointer_resolver_(pointer_resolver ? pointer_resolver :
              (program.evaluation_pointer_resolver ? &program.evaluation_pointer_resolver : nullptr)),
          procedural_(macro_context != nullptr), macro_context_(std::move(macro_context)),
          syntax_parse_(std::move(syntax_parse)), call_context_(std::move(call_context)) {
        install();
    }

    ~Evaluator() {
        if (installed_) uninstall();
    }

    void suspend();
    void resume(std::shared_ptr<const SyntaxContext> context);

    void install();

    void uninstall();

    void reset_record_views();

    Evaluator(const Evaluator&) = delete;
    Evaluator& operator=(const Evaluator&) = delete;

    bool charge_input_tokens(const TokenSequence& tokens, SourceLocation location);

    bool charge_input_node(const SyntaxNode& node, SourceLocation location);

    bool charge_input_match(const SyntaxMatchValue& match, SourceLocation location);

    std::optional<EvalValue> expression(const Expr& source);
    std::optional<EvalValue> call(const FunctionDecl& function,
        const std::vector<EvalValue>& arguments, SourceLocation location);
    EvaluationTask<std::optional<EvalValue>> call_values_async(const FunctionDecl& function,
        std::vector<EvalValue> arguments, SourceLocation location);
    std::optional<EvalValue> required_integer_with_types(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> types, const TypePtr& destination = {});
    std::optional<EvalValue> required_scalar_with_types(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> types);
    std::optional<EvalValue> required_integer(const Expr& source, const TypePtr& destination = {});
    std::optional<EvalValue> required_scalar(const Expr& source);
    std::optional<bool> required_truth(const EvalValue& value, SourceLocation location);
    bool validate_required_tree(const Expr& source);
    EvaluationTask<TypePtr> unevaluated_type_async(const Expr& operand,
        std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<std::optional<EvalValue>> required_integer_with_types_async(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> local_types, const TypePtr& destination = {});

    EvaluationTask<std::optional<EvalValue>> required_scalar_with_types_async(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<std::optional<EvalValue>> required_value_with_types_async(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> local_types, bool scalar, const TypePtr& destination = {});

    void push_source_types(std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<std::optional<EvalValue>> generic_value_with_types_async(const Expr& source,
        const TypePtr& destination, std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<EvaluationGenericValueResult> generic_value_requirement_async(const Expr& source,
        const TypePtr& destination, Diagnostics& diagnostics, const FunctionDecl* caller,
        std::span<const std::pair<NameKey, TypePtr>> local_types, EvaluationIntegerContext context);

    EvaluationTask<std::optional<Expr::IntegerConstant>> probe_integer_async(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> local_types, bool* needs_context = nullptr,
        bool required = false, const TypePtr& destination = {});

    template<class Value, class Operation>
    EvaluationTask<std::optional<Value>> isolated_source_probe_async(bool* needs_context,
        bool required, const Operation& operation, bool optional_definition = false) {
        if (resource_exhausted_ || context_unavailable_) co_return std::nullopt;
        // Values stay isolated, but a nested source proof is part of the same
        // logical evaluation. Carry capabilities, construction identity, budgets
        // and ancestry across the suspension, but never the caller's value cells.
        std::ostringstream output;
        Diagnostics quiet(output);
        Evaluator probe(program_, quiet, current_function_, current_namespace_, size_of_, align_of_,
            pointer_resolver_, macro_context_, syntax_parse_, call_context_);
        probe.record_views_ = record_views_;
        probe.layout_scope_ = layout_scope_;
        program_.evaluation_layout_scope = layout_scope_;
        probe.inherited_record_query_ = inherited_record_query_;
        probe.validation_phase_ = validation_phase_;
        probe.generic_definitions_validated_ = generic_definitions_validated_;
        probe.depth_ = depth_;
        probe.steps_ = steps_;
        probe.meta_bytes_ = meta_bytes_;
        probe.token_bytes_ = token_bytes_;
        probe.counted_asset_backings_ = counted_asset_backings_;
        probe.construction_contexts_ = construction_contexts_;
        probe.charged_contexts_ = charged_contexts_;
        probe.charged_environments_ = charged_environments_;
        probe.fresh_ordinal_ = fresh_ordinal_;
        probe.call_stack_ = call_stack_;
        probe.resource_reporting_ = resource_reporting_;
        const auto value = co_await operation(probe);
        // Successful source probes may validate newly instantiated generic
        // bodies. Retain those definition proofs, never execution values, so
        // nested validation does not revisit every suffix of the same set.
        if (value)
            generic_definitions_validated_.insert(probe.generic_definitions_validated_.begin(),
                probe.generic_definitions_validated_.end());
        steps_ = probe.steps_;
        meta_bytes_ = probe.meta_bytes_;
        token_bytes_ = probe.token_bytes_;
        counted_asset_backings_ = std::move(probe.counted_asset_backings_);
        construction_contexts_ = std::move(probe.construction_contexts_);
        charged_contexts_ = std::move(probe.charged_contexts_);
        charged_environments_ = std::move(probe.charged_environments_);
        fresh_ordinal_ = probe.fresh_ordinal_;
        if (!value && probe.context_unavailable_ && !probe.resource_exhausted_) {
            if (optional_definition) co_return std::nullopt;
            if (needs_context && !procedural_ && current_function_ && evaluation_only(*current_function_)) {
                *needs_context = true;
                co_return std::nullopt;
            } else context_unavailable_ = true;
        }
        if (probe.resource_exhausted_ || (!value && (required || probe.context_unavailable_))) {
            resource_exhausted_ = resource_exhausted_ || probe.resource_exhausted_;
            if (!failure_reason_) {
                failure_location_ = probe.failure_location_;
                failure_reason_ = std::move(probe.failure_reason_);
                failure_trace_ = std::move(probe.failure_trace_);
            }
            co_return std::nullopt;
        }
        co_return value;
    }

    EvaluationTask<SourceInitializerProbe> probe_initializer_async(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> types, const TypePtr& destination, bool defer_context);

    bool integer_expression(const Expr& source);

    // A source proof can retain a link-time value without inventing its bits.
    // Keep this separate from EvalValue: ordinary evaluation still cannot inspect
    // emitted addresses, and source checking creates neither storage nor relocations.
    struct StaticValue {
        std::optional<EvalValue> value;
        TypePtr type;
        TypePtr address_type;
        RelocationAddend addend{};
    };

    bool static_addend_offset(RelocationAddend& base, RelocationAddend offset,
                              std::uint64_t scale, bool addition, SourceLocation location);

    EvaluationTask<bool> static_address_offset_async(StaticValue& base, RelocationAddend offset,
                               std::uint64_t scale, bool addition, SourceLocation location);

    EvaluationTask<std::optional<StaticValue>> static_designator_async(
        const Expr& source, bool* known_symbolic = nullptr);

    EvaluationTask<std::optional<StaticValue>> static_conversion_async(StaticValue value, TypePtr destination,
                                                SourceLocation location, bool explicit_cast = false);

    EvaluationTask<std::optional<StaticValue>> static_value_async(const Expr& source, bool* known_symbolic = nullptr);

    EvaluationTask<bool> static_initializer_async(const Expr& source, const TypePtr& destination,
                                                   bool* symbolic = nullptr,
                                                   std::optional<Expr::IntegerConstant>* integer = nullptr);

    EvaluationTask<bool> static_initializer_conversions_async(const Expr& source, const TypePtr& destination,
        std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<bool> static_conversions_async(const Expr& source, const TypePtr& destination,
                                                  bool in_list = false);

    std::unique_ptr<Expr> required_pointer(const Expr& source, const TypePtr& destination);

    EvaluationTask<std::unique_ptr<Expr>> required_pointer_async(const Expr& source, const TypePtr& destination);

    std::unique_ptr<Expr> required_label(const Expr& source);

    EvaluationTask<std::unique_ptr<Expr>> required_label_async(const Expr& source);

    EvaluationTask<std::optional<EvalValue>> required_integer_async(const Expr& source,
                                             const TypePtr& destination = {});

    EvaluationTask<std::optional<EvalValue>> required_static_pointer_async(const Expr& source);

    static void relocate_constant_view(EvalValue& value);

    EvaluationTask<std::optional<EvalValue>> required_object_async(const Expr& source, const TypePtr& type);

    std::optional<EvalValue> required_floating(const Expr& source,
                                               const TypePtr& destination);

    EvaluationTask<std::optional<EvalValue>> required_scalar_initializer_async(const Expr& source,
                                               const TypePtr& destination);

    EvaluationTask<std::optional<EvalValue>> required_scalar_async(const Expr& source);

    EvaluationTask<std::optional<EvalValue>> required_item_async(const Expr& source);

    EvaluationTask<std::optional<std::string>> required_bytes_async(const Expr& source,
        std::span<const std::pair<NameKey, TypePtr>> local_types = {});


    bool validate_source_body(const FunctionDecl& function);

    const FunctionDecl* record_owner(const NominalTypeKey& key);

    EvaluationTask<Preparation> prepare_record_attributes_async(std::vector<Attribute>& attributes,
        std::string_view subject, std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<void> complete_initializer_extent_async(const TypePtr& type);

    struct LayoutBindings {
        Evaluator& evaluator;
        const FunctionDecl* owner;
        LayoutBindings* previous;
        FunctionBindings storage;
        LayoutBindings(Evaluator& context, const FunctionDecl* function)
            : evaluator(context), owner(function), previous(context.layout_bindings_) {
            if (!previous || previous->owner != function) {
                if (function) collect_function_types(*function, storage);
                context.layout_bindings_ = this;
            }
        }
        ~LayoutBindings() { evaluator.layout_bindings_ = previous; }
    };

    EvaluationTask<Preparation> prepare_layout_async(const TypePtr& type, EvaluationLayoutKind kind);

    EvaluationTask<Preparation> prepare_vector_extent_async(const TypePtr& type,
        std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<Preparation> prepare_alignment_requests_async(const TypePtr& type,
        std::span<const std::pair<NameKey, TypePtr>> local_types);

    EvaluationTask<bool> prepare_bound_types_async(const FunctionDecl& function, SourceValidationPhase phase);

    EvaluationTask<bool> validate_generic_definitions_async();

    EvaluationTask<bool> validate_source_body_async(const FunctionDecl& original,
        SourceValidationPhase phase = SourceValidationPhase::Definition);

    bool resource_exhausted() const { return resource_exhausted_; }

    void diagnose(SourceLocation fallback) const;

    void diagnose(Diagnostics& diagnostics, SourceLocation fallback) const;

    struct EvaluatedCallArgument {
        std::optional<EvalValue> input;
        std::optional<EvalValue> destination;
        SourceLocation location;
    };

    struct PreparedCall {
        const FunctionDecl* function{};
        std::vector<EvaluatedCallArgument> arguments;
        SourceLocation location;
    };

    EvaluationTask<std::optional<EvalValue>> call_async(const FunctionDecl& source,
                                  const std::vector<EvaluatedCallArgument>& arguments,
                                  SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> call_frame_async(const FunctionDecl& source,
                                  const std::vector<EvaluatedCallArgument>& arguments,
                                  SourceLocation location, std::shared_ptr<PreparedCall>& tail);

    std::optional<EvalValue> integer_literal(const Expr& expression);

    // Charge the source step when the operand is reached. A leaf can supply
    // its value directly; other operands resume their operation on the pump.
    struct ExpressionOperand {
        Evaluator& evaluator;
        const Expr& root;
        std::optional<EvalValue> value;
        std::optional<EvaluationTask<std::optional<EvalValue>>> task;

        bool await_ready() {
            auto& e = evaluator;
            const Expr* node = &root;
            for (;;) {
                if (e.resource_exhausted_ || e.context_unavailable_ || !e.step(node->location)) return true;
                if (node->runtime_staged) {
                    e.fail(node->location,
                           "the operand of $::runtime is invalid where a translation-time value is required");
                    return true;
                }
                if (node->kind != Expr::Kind::Parenthesized) break;
                node = node->left.get();
                if (!node) return true;
            }
            const auto& expression = *node;
            switch (expression.kind) {
            case Expr::Kind::Integer:
                value = e.integer_literal(expression);
                if (!value) e.fail(expression.location, literal_diagnostic(expression, unrepresentable_integer_literal));
                return true;
            case Expr::Kind::Name:
                if (const auto* cell = e.lookup_mutable(expression)) {
                    if (!cell->storage && !cell->value.extra().object) {
                        if (e.readable_cell(*cell, expression.location)) value.emplace(cell->value);
                        return true;
                    }
                    task.emplace(e.read_cell_async(*cell, expression.location));
                } else {
                    task.emplace(e.lookup_nonlocal_async(expression));
                }
                break;
            case Expr::Kind::Unary:
                task.emplace(e.unary_async(expression));
                break;
            case Expr::Kind::Binary:
                if ((expression.text == "member" || expression.text == "index") &&
                    e.read_local_projection(expression, value)) return true;
                task.emplace(e.binary_async(expression, expression.text, *expression.left, *expression.right));
                break;
            case Expr::Kind::Assign:
                if (!expression.left || !expression.right) return true;
                task.emplace(e.assign_async(expression, expression.text, *expression.left, *expression.right));
                break;
            case Expr::Kind::Call:
                task.emplace(e.call_expression_async(expression));
                break;
            default:
                task.emplace(e.other_expression_async(expression));
                break;
            }
            return false;
        }
        template<class Parent>
        void await_suspend(std::coroutine_handle<Parent> parent) { task->await_suspend(parent); }
        std::optional<EvalValue> await_resume() {
            return task ? task->await_resume() : std::move(value);
        }
        std::optional<EvalValue> run() && {
            return await_ready() ? std::move(value) : std::move(*task).run();
        }
    };

    ExpressionOperand expression_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> other_expression_async(const Expr& expression);

private:
    std::shared_ptr<const SyntaxContext> literal_context(const Expr& expression);

    bool charge_input_context(const std::shared_ptr<const SyntaxContext>& context, SourceLocation location);

    static bool contains_tokens(const TypePtr& type);

    std::optional<EvalValue> token_value(TokenSequence tokens, SourceLocation location,
                                        bool require_balanced = false);

    std::optional<EvalValue> meta_count_value(std::size_t count,
        SourceLocation location, std::string_view operation);

    std::optional<EvalValue> span_value(SyntaxSpan span, SourceLocation location);

    std::optional<EvalValue> context_value(std::shared_ptr<const SyntaxContext> context,
                                         SourceLocation location);

    template<class Complete>
    bool visit_token_trees(const TokenSequence& tokens, SourceLocation location, Complete&& complete,
                           bool require_balanced = true);

    std::optional<std::vector<std::pair<std::size_t, std::size_t>>>
    token_trees(const TokenSequence& tokens, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> inspect_token_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> construct_tokens_async(const Expr& expression);

    bool append_tokens(TokenSequence& result, const TokenSequence& part, SourceLocation location);

    bool charge_meta_bytes(std::size_t size, SourceLocation location);

    std::optional<TokenSequence> parse_tokens(std::string_view text, SourceLocation location,
                                            const Expr& construction,
                                            std::string_view operation = "$::meta::parse");

    const FunctionDecl* direct_function(const Expr& expression);

    std::unique_ptr<Expr> value_expression(const EvalValue& value, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> resolve_pointer_async(std::unique_ptr<Expr> source,
                                            const TypePtr& destination);

    EvaluationTask<std::unique_ptr<Expr>> address_designator_async(const Expr& node);

    struct Cell {
        EvalValue value;
        bool initialized{};
        bool read_only{};
        bool type_only{};
        std::shared_ptr<EvalBuffer> storage;
        Cell() = default;
        Cell(EvalValue initial, bool assigned, bool immutable, bool unavailable = false)
            : value(std::move(initial)), initialized(assigned), read_only(immutable), type_only(unavailable) {}
    };

    // Exact local uses borrow the binding already retained by the source.
    // Like NameKey, they compare placement, expansion mark and fresh identity.
    struct PlacedLocal {
        const ValuePlacementIdentity* placement;
        ExpansionId mark;
        const FreshIdentifier* fresh;

        bool operator==(const NameKey& name) const {
            return !name.uses_spelling() && name.binding.placement.get() == placement &&
                name.context == mark && name.fresh.get() == fresh;
        }
    };
    struct CellNameHash {
        using is_transparent = void;
        std::size_t operator()(const NameKey& name) const {
            if (name.uses_spelling()) return NameKeyHash{}(name);
            return std::hash<const ValuePlacementIdentity*>{}(name.binding.placement.get());
        }
        std::size_t operator()(PlacedLocal name) const {
            return std::hash<const ValuePlacementIdentity*>{}(name.placement);
        }
    };

    // A block activation: its cells and the objects of the compound literals
    // evaluated in it, each named by the literal's location.
    struct Scope : std::unordered_map<NameKey, Cell, CellNameHash, std::equal_to<>> {
        std::vector<std::pair<SourceLocation, EvalValue>> literals;
    };

    void pop_scope();

    const RecordMemberDecl* selected_record_member(
        const Expr& expression, TypePtr* owner_type = nullptr);

    EvaluationTask<bool> validate_control_intrinsic_async(const Expr& node);

    EvaluationTask<bool> validate_patch_constraints_async(const Expr& node, SourcePatchOperand patch_operand);

    EvaluationTask<bool> validate_atomic_intrinsic_async(const Expr& node);

    EvaluationTask<bool> validate_constant_lane_index_async(const Expr& node);

    EvaluationTask<std::optional<Expr::IntegerConstant>> null_integer_async(const Expr& source);

    EvaluationTask<bool> retain_null_integer_async(Expr& source);

    EvaluationTask<std::optional<std::string>> conversion_error_async(const Expr& source,
        const TypePtr& from, const TypePtr& destination, SourceConversion kind = SourceConversion::Implicit);

    EvaluationTask<std::optional<std::string>> expression_conversion_error_async(const Expr& node);

    TypePtr call_signature(const Expr& node);

    EvaluationTask<bool> validate_call_arguments_async(const Expr& node, const FunctionType& signature);

    EvaluationTask<bool> validate_unevaluated_constraints_async(const Expr& node, bool ordinary_names = true,
                                                               SourcePatchOperand patch_operand = {},
                                                               bool direct_callee = false,
                                                               SourceExpressionUse use = SourceExpressionUse::Value);

    EvaluationTask<bool> validate_required_tree_async(const Expr& node, bool direct_callee = false,
                                                     SourceExpressionUse use = SourceExpressionUse::Value);

    bool macro_convertible(const TypePtr& from, const TypePtr& to, bool explicit_cast = false,
                                   bool direct_function = false);

    EvaluationTask<bool> macro_convertible_expression_async(const Expr& source, const TypePtr& destination,
                                      bool explicit_cast = false);

    bool translation_lvalue(const Expr& node);

    bool object_designator(const Expr& node);


    bool meta_pointer_source(const Expr& source);

    template<class TypeOf>
    TypePtr expression_type_step(const Expr& expression, bool decay, const TypeOf& type_of);

    // A projection depends on its base's type, never on the index's
    // value. Retain the exact cell type so a different specialization,
    // shadowing declaration or VLA extent must classify afresh.
    struct ProjectionType {
        TypePtr owner;
        TypePtr result[2];
    };

    TypePtr expression_type(const Expr& expression, bool decay = true);

    TypePtr projection_type(const Expr& expression, bool decay);

    TypePtr classify_expression(const Expr& expression, bool decay);

    IntegerType integer_type(const TypePtr& type) const;

    const TypePtr& integer_value_type(BuiltinType kind);

    static BuiltinType integer_kind(IntegerType type);

    static TypePtr builtin_integer(IntegerType type);

    static BuiltinType arithmetic_integer_kind(IntegerType shape,
            const TypePtr& left, IntegerType lhs, const TypePtr& right, IntegerType rhs);

    TypePtr arithmetic_integer_result(IntegerType shape,
                                      const TypePtr& left,
                                      const TypePtr& right) const;

    TypePtr common_floating_type(const TypePtr& left,
                                  const TypePtr& right) const;

    static EvalValue object_pointer(const EvalValue& value, bool read_only = false);

    bool flat_code_addresses(SourceLocation location);

    bool known_truth(const EvalValue& value, SourceLocation location);

    bool address_truth_known(const EvalValue& value, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> new_object_async(TypePtr type, SourceLocation location,
                                       bool initialized = false, bool provides_storage = false);

    EvaluationTask<EvalValue> vector_lane_pointer_async(const EvalValue& value, std::size_t lane) const;

    TypePtr vector_operation_type(const TypePtr& left, const TypePtr& right,
                                   std::string_view operation) const;

    TypePtr vector_mask_type(const TypePtr& type) const;

    EvaluationTask<std::optional<EvalValue>> vector_binary_values_async(std::string_view operation,
        const EvalValue& left, const EvalValue& right, SourceLocation location);

    EvaluationTask<std::unique_ptr<Expr>> normalized_object_initializer_async(const Expr& source,
                                                                             const TypePtr& type);

    EvaluationTask<std::optional<EvalValue>> initialize_object_async(const Expr& initializer,
                                               const TypePtr& type,
                                               const PreparedObjectInitializer* prepared = nullptr,
                                               bool provides_storage = false);

    EvaluationTask<bool> copy_initializer_value_async(EvalValue& object, const EvaluationInitializerItem& item,
                                                      std::optional<EvalValue> prepared = {});

    EvaluationTask<std::optional<std::uint64_t>> embedded_offset_async(const EmbeddedConversion& conversion,
                                                                       TypePtr outer);

    EvaluationTask<std::optional<EvalValue>> embedded_conversion_async(EvalValue value,
        const EmbeddedConversion& conversion, const TypePtr& type, SourceLocation location);

    struct AddressContext {
        std::optional<std::uint64_t> revision;
        std::size_t records, objects, functions, views;
        bool operator==(const AddressContext&) const = default;
    };

    AddressContext address_context() const;

    bool convert_plain_pointer(EvalValue& value, const TypePtr& type, bool explicit_cast);

    EvaluationTask<std::optional<EvalValue>> convert_async(EvalValue value, const TypePtr& type,
                                     SourceLocation location, bool explicit_cast = false);

    std::optional<EvalValue> calculate(IntegerOperation operation, const EvalValue& left,
                                       const EvalValue& right, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> calculate_floating_async(std::string_view operation,
                                                EvalValue left, EvalValue right,
                                                SourceLocation location);

    bool floating_environment_permits(floating::ExceptionSet raised,
                                      floating::Value* result, SourceLocation location);

    bool floating_truth_permitted(const EvalValue& value, SourceLocation location);

    struct Flow {
        enum Kind { Normal, Return, Break, Continue, Failed } kind{Normal};
        std::optional<EvalValue> value;
        SourceLocation return_location;
        // A Return that transfers to this call in place of the frame.
        std::shared_ptr<PreparedCall> tail;

        Flow() = default;
        Flow(Kind flow_kind, std::optional<EvalValue> flow_value = {}, SourceLocation at = {})
            : kind(flow_kind), value(std::move(flow_value)), return_location(at) {}
    };

    struct CallFrame {
        std::string function;
        SourceLocation location;
        // The initializer of the constant object `function` names.
        bool initializer{};
    };

    void fail(SourceLocation location, EvaluationError reason);

    void mark_resource_exhausted();

    void fail_resource(SourceLocation location, std::string_view note, std::string reason);

    void fail_context(SourceLocation location);

    std::uint64_t step_limit() const;

    bool step(SourceLocation location, std::uint64_t amount = 1);

    template<class Key>
    Cell* lookup_cell(const Key& key);

    Cell* lookup_mutable(const Expr& expression);

    bool translation_cell(const Cell& cell, SourceLocation location);

    bool readable_cell(const Cell& cell, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> read_cell_async(const Cell& cell, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> initial_value_async(const ObjectDecl& object, const Expr& initializer,
                                                                 SourceLocation location);

    static bool literal_constant(const ObjectDecl& object);

    static bool unprepared_syntax(const Expr& root);

    using ConstantWork = EvaluationConstantValues::Work;

    bool reuse_published_value(const ConstantWork& work, const EvaluationConstantValues& cache,
                              std::uint64_t last_read) const;

    void include_constant_work(const ConstantWork* nested, bool cold);

    bool may_interpose(Linkage linkage) const;

    static bool default_visibility(const Attribute* visibility);

    bool interposable(const ObjectDecl& object) const;

    bool interposable(const FunctionDecl& function) const;

    EvaluationTask<const EvalValue*> constant_value_async(const ObjectDecl& object, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> constant_view_async(const ObjectDecl& object, std::int64_t offset,
                                                                 TypePtr type, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> constant_pointer_async(const EvalValue& pointer, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> lookup_nonlocal_async(const Expr& expression);

    static bool byte_meta_type(BuiltinType type);

    static bool meta_scalar_type(const TypePtr& type);

    static bool meta_object_type(const TypePtr& type);

    static bool meta_leaf_const(const TypePtr& type);

    static bool meta_volatile_or_atomic(const TypePtr& type);

    static bool compatible_meta_type(BuiltinType stored, BuiltinType access);

    std::size_t meta_scalar_size(const EvalValue& value) const;

    static BitFieldByte field_byte(const EvalMetaPointer::BitField& field, std::size_t lane);

    UInt128 convert_meta_bit_field(UInt128 bits, const EvalValue& base) const;

    // Share completed natural layouts between projections and the
    // effective-type walk. A proof recording source dependencies must
    // still observe every lookup through the program.
    struct RecordLayout {
        std::size_t size, alignment;
        bool may_alias;
        std::unordered_map<MemberName, EvaluationMemberLayout, MemberNameHash> members;
    };

    const RecordLayout* record_layout(const TypePtr& type) const;

    EvaluationTask<std::optional<std::size_t>> meta_object_size_async(TypePtr type) const;

    EvaluationTask<std::optional<std::size_t>> meta_object_alignment_async(TypePtr type) const;

    static bool same_meta_object_type(const TypePtr& left, const TypePtr& right);

    struct MetaProjectionQuery {
        enum class Kind { Subobject, EffectiveTag } kind{Kind::Subobject};
        TypePtr requested;
        std::size_t length{};
        bool qualified_pointer_read{};
        std::uint8_t tag{};
        const EvalBuffer* storage{};
        std::size_t absolute{};
    };

    EvaluationTask<bool> meta_projection_matches_async(TypePtr owner, std::size_t offset,
                                  const MetaProjectionQuery& query) const;

    EvaluationTask<bool> meta_record_subobject_async(const TypePtr& owner, std::size_t offset,
                               const TypePtr& requested, std::size_t length,
                               bool qualified_pointer_read = false, const EvalBuffer* storage = nullptr,
                               std::size_t absolute = 0) const;

    bool may_alias(const TypePtr& type) const;

    static auto union_position(auto& members, const EvaluationUnionMember& selected) {
        auto at = std::ranges::lower_bound(members, selected.offset, {}, &EvaluationUnionMember::offset);
        while (at != members.end() && at->offset == selected.offset &&
               at->owner->nominal_key() != selected.owner->nominal_key()) ++at;
        return at;
    }

    bool activate_union_member(EvalBuffer& storage, const EvaluationUnionMember& selected,
                               SourceLocation location);

    bool copy_union_members(EvalBuffer& destination, std::size_t at, const EvalBuffer& source,
                            std::size_t start, std::size_t size, SourceLocation location,
                            std::span<const EvaluationUnionMember> enclosing = {}, bool copy_tags = false);

    TypePtr active_union_type(const EvalBuffer& storage, const TypePtr& owner, std::size_t offset) const;

    EvaluationTask<bool> check_union_read_async(const EvalValue& base, SourceLocation location);

    EvaluationTask<bool> meta_record_effective_access_async(const EvalValue& base,
                                      SourceLocation location, bool write = false, bool* declared_record = nullptr);

    EvaluationTask<bool> register_meta_record_async(EvalBuffer& storage, std::size_t offset,
                              TypePtr type, SourceLocation location);

    EvaluationTask<bool> meta_bit_field_record_view_async(const EvalMetaPointer& pointer) const;

    EvaluationTask<bool> meta_object_accepts_tag_at_async(const TypePtr& type, std::size_t offset,
                                    std::uint8_t tag) const;

    EvaluationTask<bool> stamp_meta_object_types_async(EvalBuffer& storage, TypePtr type,
                                 std::size_t offset, SourceLocation location, bool raw_bytes = false,
                                                const std::uint8_t* original_tags = nullptr);

    enum class MetaObjectAccess { CheckAggregate, RetainedSubobject };

    EvaluationTask<bool> initialized_meta_output_async(const EvalValue& value,
                                                       SourceLocation location);

    EvaluationTask<bool> validate_meta_object_value_async(const EvalValue& base, SourceLocation location);

    bool live_meta_pointer(const EvalValue& value, SourceLocation location);

    bool scalar_meta_pointer(const EvalValue& value, SourceLocation location);

    EvaluationTask<bool> sized_meta_pointer_async(const EvalValue& value, SourceLocation location);

    EvaluationTask<std::optional<std::size_t>> meta_access_index_async(const EvalValue& base,
                                                  SourceLocation location,
                                                  bool write = false);

    EvaluationTask<std::optional<EvalValue>> decay_meta_array_async(EvalValue base,
                                              SourceLocation location);

    // Prepared for one concrete record view. Never keep a pointer into
    // the program's growable declaration vector, or a storage address.
    struct MemberProjection {
        TypePtr owner;
        TypePtr pointer;
        TypePtr declared;
        EvaluationMemberLayout layout;
        // A flexible array has no size: it extends to the end of the view.
        std::size_t record_size{}, record_alignment{}, size{}, alignment{};
    };

    EvaluationTask<std::optional<EvalValue>> meta_member_pointer_async(
        const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> meta_member_step_async(
        EvalValue base, const RecordMemberDecl* member, SourceLocation location,
        MemberProjection* cached = nullptr);

    std::optional<EvalValue> project_member(EvalValue base, const MemberProjection& projection, SourceLocation location);

    EvaluationTask<TypePtr> compound_literal_type_async(TypePtr type, const Expr& initializer);

    EvaluationTask<std::optional<EvalValue>> compound_literal_async(TypePtr type, const Expr& initializer);

    EvaluationTask<std::optional<EvalValue>> compound_literal_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> meta_designator_pointer_async(const Expr& source);

    EvaluationTask<std::optional<EvalValue>> meta_vector_lane_pointer_async(const Expr& source);

    EvaluationTask<std::optional<EvalValue>> meta_pointer_offset_async(EvalValue base,
                                                 const EvalValue& index,
                                                 bool subtract,
                                                 SourceLocation location);

    // Where a pointer points, which comparison uses instead of an emitted
    // address: a position in an object, a function, a string literal, or
    // translation-time storage, or an absolute address.
    struct AddressPlace {
        enum class Kind { Absolute, Object, Function, String, Storage } kind{Kind::Absolute};
        UInt128 absolute;
        bool null{};
        const ObjectDecl* object{};
        const FunctionDecl* function{};
        TypePtr entry_interface;
        const void* backing{};
        std::uint64_t offset{};
        // The extent of a string literal or translation-time storage.
        std::uint64_t size{};
    };

    std::optional<AddressPlace> address_place(const EvalValue& value, SourceLocation location);

    const ObjectDecl& object_definition(const ObjectDecl& object) const;

    bool place_may_be_null(const AddressPlace& place) const;
    bool place_may_share(const AddressPlace& place) const;

    std::string place_name(const AddressPlace& place) const;
    std::string weak_null_error(const AddressPlace& place) const;

    bool same_function_place(const AddressPlace& left, const AddressPlace& right) const;

    bool same_place(const AddressPlace& left, const AddressPlace& right) const;

    EvaluationTask<std::optional<std::int64_t>> array_distance_async(TypePtr type, const TypePtr& element,
                                                                     std::uint64_t from, std::uint64_t to);

    EvaluationTask<std::optional<EvalValue>> compare_addresses_async(const EvalValue& left, const EvalValue& right,
        std::string_view operation, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> compare_meta_pointers_async(const EvalValue& left,
                                                   const EvalValue& right,
                                                   std::string_view operation,
                                                   SourceLocation location);

    std::optional<std::size_t> local_index(const Expr& index);

    bool read_integer(const EvalBuffer& storage, std::size_t offset, const TypePtr& type,
                      std::size_t size, std::optional<EvalValue>& result) const;

    bool read_local_projection(const Expr& expression, std::optional<EvalValue>& result);

    EvaluationTask<std::optional<EvalValue>> read_meta_pointer_async(const EvalValue& base,
        SourceLocation location, MetaObjectAccess access = MetaObjectAccess::CheckAggregate);

    std::optional<EvalValue> read_string_byte(const EvalValue& pointer, UInt128 index,
                                             SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> unary_async(const Expr& expression);

    enum class OperandShape { Builtin, Vector, Other, Unknown };

    static OperandShape operand_shape(const TypePtr& type);

    OperandShape operand_shape(const Expr& operand, unsigned depth);

    bool vector_operand(const Expr& operand);

    EvaluationTask<std::optional<EvalValue>> binary_async(const Expr& expression, std::string_view operation,
                                                           const Expr& lhs, const Expr& rhs);

    EvaluationTask<std::optional<EvalValue>> scalar_binary_values_async(std::string_view operation,
        const EvalValue& left, const EvalValue& right, SourceLocation location);

    std::optional<EvalValue> integer_binary_value(std::string_view operation,
        const EvalValue& left, const EvalValue& right, SourceLocation location);

    bool writable_meta_range(const EvalMetaPointer& pointer, std::size_t size, SourceLocation location);

    bool meta_write_target(const EvalValue& pointer, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> memory_intrinsic_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> store_meta_pointer_async(std::optional<EvalValue> pointer,
                                                std::optional<EvalValue> source,
                                                SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> assign_async(const Expr& expression, std::string_view operation,
                                  const Expr& left, const Expr& right,
                                  std::optional<EvalValue>* previous_value = nullptr);

    EvaluationTask<std::optional<EvalValue>> call_expression_async(const Expr& expression);

    EvaluationTask<std::optional<PreparedCall>> prepare_call_async(const Expr& expression);

    EvaluationTask<std::optional<std::string>> text_async(const std::optional<EvalValue>& value,
                                                          SourceLocation location, std::string message);

    EvaluationTask<std::optional<EvalValue>> file_span_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> io_write_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> intrinsic_call_expression_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> syntax_node_intrinsic_call_async(const Expr& expression);

    static std::string_view reflected_kind(const TypePtr& type);

    EvaluationTask<bool> resolve_reflected_bounds_async(const TypePtr& type, SourceLocation location);

    EvaluationTask<std::optional<EvalValue>> call_reflection_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> reflection_call_async(const Expr& expression);

    EvaluationTask<std::optional<EvalValue>> other_intrinsic_call_async(const Expr& expression);

    EvaluationTask<Flow> loop_iterations_async(const Statement& loop, bool after_body = false);

    void skipped_declaration(const Statement& node);

    EvaluationTask<Flow> switch_statement_async(const Statement& statement);

    EvaluationTask<Flow> statement_async(const Statement& statement);

    Program& program_;
    Diagnostics& diagnostics_;
    const unsigned diagnostics_at_entry_{diagnostics_.errors()};
    EvaluationIntegerQuery previous_integer_query_;
    EvaluationGenericValueQuery previous_generic_query_;
    std::function<std::shared_ptr<const RecordDecl>(const NominalTypeKey&)>
        previous_record_query_, inherited_record_query_;
    ContinuationQuery<bool(const TypePtr&, EvaluationLayoutKind)> previous_layout_preparation_;
    LayoutBindings* layout_bindings_{};
    std::shared_ptr<RecordViews> record_views_{std::make_shared<RecordViews>()};
    RecordSourceProofs record_source_proofs_;
    std::shared_ptr<const EvaluationLayoutScopeIdentity> layout_scope_{
        std::make_shared<EvaluationLayoutScopeIdentity>()}, previous_layout_scope_;
    std::unordered_set<const Type*> preparing_type_bounds_;
    SourceValidationPhase validation_phase_{SourceValidationPhase::Definition};
    const FunctionDecl* current_function_{};
    std::string current_namespace_;
    const LayoutQuery* size_of_{};
    const LayoutQuery* align_of_{};
    const GenericPointerResolver* pointer_resolver_{};
    bool procedural_{};
    // Whether this evaluator's queries are installed in the program.
    bool installed_{};
    // Running a [[checker]] function: its warnings report under its warning.
    bool checking_{};
    std::optional<Warning> checker_warning_;
    // Evaluating a file-scope $::eval item, whose effects may run.
    bool effects_{};
    std::unordered_set<const FunctionDecl*> source_validated_;
    // Prepared aliases, expression type operands and retained proofs belong to
    // this evaluator's enclosing expansion, never the published declaration.
    std::unordered_map<const FunctionDecl*, std::unique_ptr<FunctionDecl>> invocation_functions_;
    std::unordered_set<const FunctionDecl*> generic_definitions_validated_;
    std::unordered_map<const Statement*, Expr::IntegerConstant> validated_cases_;
    std::unordered_map<const VariableDecl*, PreparedObjectInitializer> validated_initializers_;
    std::shared_ptr<const SyntaxContext> macro_context_;
    std::unordered_map<const SyntaxContext*, std::shared_ptr<const SyntaxContext>> construction_contexts_;
    SyntaxParseCallback syntax_parse_;
    std::shared_ptr<const SyntaxContext> call_context_;
    // Retain charged identities: a discarded probe result must not let pointer
    // reuse make a later, distinct context appear already accounted for.
    std::unordered_set<std::shared_ptr<const SyntaxContext>> charged_contexts_;
    std::unordered_set<std::shared_ptr<const SyntaxParseEnvironment>> charged_environments_;
    std::size_t token_bytes_{};
    std::size_t meta_bytes_{};
    std::uint64_t fresh_ordinal_{};
    std::unordered_set<const std::string*> counted_asset_backings_;
    std::vector<Scope> scopes_;
    std::vector<std::pair<SourceLocation, EvalValue>> translation_literals_;
    std::size_t frame_base_{};
    std::uint64_t steps_{};
    unsigned depth_{};
    bool budget_diagnosed_{};
    bool resource_exhausted_{};
    ResourceReporting resource_reporting_{ResourceReporting::Required};
    bool context_unavailable_{};
    SourceLocation failure_location_;
    std::optional<EvaluationError> failure_reason_;
    std::vector<CallFrame> call_stack_;
    std::vector<CallFrame> failure_trace_;
    // The values of the constant objects this evaluator has read in the
    // evaluation phase `constant_phase_` that the program cannot share.
    std::unordered_map<const ObjectDecl*, EvalValue> constant_values_;
    std::uint64_t constant_phase_{};
    EvaluationConstantValues::Work* work_{};
    struct Projection {
        ProjectionType types;
        MemberProjection member;
        TypePtr local, declared;
    };
    std::unordered_map<const Expr*, Projection> projections_;
    std::unordered_map<NominalTypeKey, RecordLayout, NominalTypeKeyHash> record_layouts_;
    std::optional<AddressContext> plain_addresses_;
    std::unordered_map<std::uint32_t, UInt128> null_addresses_;
    std::unordered_map<std::string, std::optional<Expr::IntegerConstant>> integer_literals_;
    mutable std::array<IntegerType, static_cast<std::size_t>(BuiltinType::Uptr) + 1> integer_shapes_{};
    std::array<TypePtr, static_cast<std::size_t>(BuiltinType::Label) + 1> integer_value_types_{};
    // The storage of the record value read last, which an assignment from
    // an lvalue compares with its destination.
    struct RecordRead {
        const void* storage{};
        std::size_t offset{};
        std::size_t size{};
    };
    std::optional<RecordRead> record_read_;
};

} // namespace cross
