// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"

#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace cross {

using SyntaxEntityId = SyntaxContext::EntityId;
using SyntaxBinding = SyntaxContext::Binding;
struct SyntaxMatchValue;
struct SyntaxNode;

namespace detail {
class SyntaxRelease;
using SyntaxReleaseLink = OwnerReleaseLink;
} // namespace detail

struct SyntaxSpan {
    SourceLocation first;
    SourceLocation last;
};

// Logical evaluator accounting, independent of host/target runtime layout.
inline constexpr std::uint64_t syntax_span_storage_bytes = 64;
inline constexpr std::uint64_t syntax_context_handle_storage_bytes = 32;
inline constexpr std::uint64_t syntax_match_storage_bytes = 192;
inline constexpr std::uint64_t syntax_field_storage_bytes = 128;

enum class SyntaxProduction {
    None, Declaration, FunctionHeader, FunctionDefinition, TypeName,
    DeclarationSpecifiers, DeclarationSpecifier, TypeQualifier, TypeSpecifier,
    ScalarType, StructOrUnionSpecifier, EnumSpecifier, TypedefName, TargetScalarBuiltinName,
    Declarator, AbstractDeclarator, DirectDeclarator, PointerPart,
    FunctionSuffix, ParameterList, ParameterDeclaration, ParameterMode,
    Location, ObjectLocation, ResultLocation, GenericParameterList, GenericParameter,
    InitDeclaratorList, InitDeclarator, MemberDeclaration, MemberDeclarator, Enumerator,
    AttributeSpecifier, Attribute, AttributeName, BalancedTokenSequence,
    BalancedTokenTree, BalancedTokens, QualifiedName, NamespaceName,
    Statement, UnattributedStatement, CompoundStatement, UsingDeclaration,
    LabeledStatement, SelectionStatement, IterationStatement, JumpStatement,
    ExpressionStatement, StaticAssertDeclaration, ForInitializer,
    DeclarationWithoutFinalSemicolon, ArraySuffix,
    Initializer, InitializerEntry, Designator,
    Expression, ConstantExpression, AssignmentExpression, AssignmentOperator, ConditionalExpression,
    LogicalOrExpression, LogicalAndExpression, InclusiveOrExpression,
    ExclusiveOrExpression, AndExpression, EqualityExpression,
    RelationalExpression, ShiftExpression, AdditiveExpression,
    MultiplicativeExpression, CastExpression, UnaryExpression,
    PostfixExpression, PrimaryExpression, ArgumentList, GenericArguments, GenericArgument,
    BuiltinName, Literal, EmbedExpression, QuoteExpression,
    GlobalLabelDeclaration, QualifiedLabelName, QualifiedFunctionName, CompoundLiteral, Count,
};
std::string_view syntax_production_name(SyntaxProduction production);

enum class SyntaxParseCategory {
    None, Expression, Statement, Type, Declaration,
    FunctionHeader, FunctionDeclaration, FunctionDefinition,
};
std::optional<SyntaxParseCategory> syntax_parse_category(std::string_view name);
std::uint64_t syntax_environment_storage(const SyntaxParseEnvironment& environment);
bool syntax_environment_same_lookup(const SyntaxParseEnvironment& left, const SyntaxParseEnvironment& right);
std::uint64_t syntax_context_storage(const SyntaxContext& context);

// The public, versioned tree is independent of typed AST/HIR. Every node
// owns its lexical identity and remains immutable after construction.
struct SyntaxNode {
    SyntaxNode() = default;
    SyntaxNode(const SyntaxNode&) = default;
    SyntaxNode(SyntaxNode&&) = default;
    SyntaxNode& operator=(const SyntaxNode&) = default;
    SyntaxNode& operator=(SyntaxNode&&) = default;
    ~SyntaxNode();
    enum class Kind { Token, Group, Core, Extension, Macro, Deferred } kind{Kind::Token};
    SyntaxProduction production{SyntaxProduction::None};
    // Internal category-aware splice alternative of primary_expression.
    // This distinguishes it from a normal literal/builtin primary child.
    bool structured_splice{};
    // Expected grammar slot for an opaque extension/macro/deferred node.
    // It is not exposed as a core production by the public query API.
    SyntaxProduction slot_production{SyntaxProduction::None};
    SyntaxParseCategory deferred_category{SyntaxParseCategory::None};
    TokenSequence tokens;
    std::vector<std::shared_ptr<const SyntaxNode>> children;
    // Sorted child indices supplied as complete structured fragments. These
    // private edge boundaries preserve the original public child/root identity
    // without wrapping or mutating the retained node. Textual projection ignores
    // them; ordinary materialization must not flatten them into adjacent source.
    std::vector<std::size_t> splice_children;
    SyntaxSpan span;
    std::shared_ptr<const SyntaxContext> context;
    std::optional<SyntaxEntityId> definition;
    std::shared_ptr<const SyntaxMatchValue> match;
private:
    friend class detail::SyntaxRelease;
    friend class detail::OwnerRelease;
    mutable detail::SyntaxReleaseLink teardown_;
};

TokenSequence syntax_node_tokens(const SyntaxNode& node);
// Unlike the explicit textual projection above, this retains nested splice
// boundaries when a parsed public tree is inserted into another quote.
TokenSequence syntax_node_fragments(const SyntaxNode& node);
bool syntax_expression_node(const SyntaxNode& node);
bool syntax_statement_node(const SyntaxNode& node);
bool syntax_compound_node(const SyntaxNode& node);
bool syntax_declaration_node(const SyntaxNode& node);
bool syntax_function_header_node(const SyntaxNode& node);
bool syntax_function_definition_node(const SyntaxNode& node);
bool syntax_type_node(const SyntaxNode& node);
std::optional<SyntaxEntityId> syntax_resolve_entity(
    const SyntaxNode& node, std::string_view name, Diagnostics& diagnostics,
    SourceLocation location);
std::size_t syntax_node_count(const SyntaxNode& node);
std::uint64_t syntax_node_storage(const SyntaxNode& node,
    std::uint64_t stop_after = std::numeric_limits<std::uint64_t>::max());
enum class SyntaxTreeValidationError { None, Shape, DepthLimit, WorkLimit };
bool syntax_validate_node(const SyntaxNode& node, std::string& error,
    EvaluationLimits limits = {}, std::uint64_t* work = nullptr,
    SyntaxTreeValidationError* failure = nullptr);
std::shared_ptr<const SyntaxNode> syntax_replace_child(
    const SyntaxNode& parent, std::size_t index,
    std::shared_ptr<const SyntaxNode> replacement, std::string& error,
    EvaluationLimits limits = {}, std::uint64_t* work = nullptr,
    SyntaxTreeValidationError* failure = nullptr);

// Public match records are translation-only, not runtime records or typed HIR.
struct SyntaxMatchValue {
    SyntaxMatchValue() = default;
    SyntaxMatchValue(const SyntaxMatchValue&) = default;
    SyntaxMatchValue(SyntaxMatchValue&&) = default;
    SyntaxMatchValue& operator=(const SyntaxMatchValue&) = default;
    SyntaxMatchValue& operator=(SyntaxMatchValue&&) = default;
    ~SyntaxMatchValue();
    struct Field {
        enum class Kind { Primitive, RawGroup, Parsed, Nested };
        std::string name;
        TokenSequence tokens;
        std::shared_ptr<const SyntaxNode> node;
        std::vector<std::shared_ptr<const SyntaxMatchValue>> records;
        Kind kind{Kind::Primitive};
        SyntaxSpan span;
    };
    TokenSequence input;
    std::vector<Field> fields;
    std::optional<std::string> variant;
    std::vector<std::string> variant_labels;
    SyntaxSpan span;
    std::shared_ptr<const SyntaxContext> context;
private:
    friend class detail::SyntaxRelease;
    friend class detail::OwnerRelease;
    mutable detail::SyntaxReleaseLink teardown_;
};

struct SyntaxFunctionId { std::uint32_t value{}; };
// Invocation-local context attachment copies only changed immutable paths,
// preserving sharing and all existing lookup contexts.
std::shared_ptr<const SyntaxMatchValue> syntax_attach_context(
    std::shared_ptr<const SyntaxMatchValue> match,
    std::shared_ptr<const SyntaxContext> context);
enum class SyntaxKind { Item, Statement, Expression, Rule, Bundle };
struct SyntaxActivation {
    std::string name;
    std::optional<std::string> alias;
    SourceLocation location;
};
struct SyntaxParsedFragment {
    std::size_t end{};
    std::shared_ptr<const SyntaxNode> node;
};
struct SyntaxPatternElement {
    enum class Kind { Terminal, Ident, Name, Literal, Paren, Bracket, Block, Group,
                      TokensUntil, FunctionRaw, Expr, Statement, Type, Declaration,
                      FunctionHeader, FunctionDeclaration, FunctionDefinition,
                      Rule, Optional, Repeat0, Repeat1, Separated0, Separated1,
                      Choice } kind;
    struct Alternative {
        std::string label;
        std::vector<SyntaxPatternElement> pattern;
    };
    std::string field;
    MetaToken terminal;
    std::string rule_name;
    std::vector<SyntaxPatternElement> pattern;
    std::vector<Alternative> alternatives;
    SourceLocation location;
    std::optional<SyntaxEntityId> resolved_rule{};
};
struct SyntaxDefinition {
    SyntaxEntityId id;
    SyntaxKind kind;
    std::string name;
    std::string prefix;
    std::string expander;
    std::vector<SyntaxPatternElement> pattern;
    std::vector<SyntaxActivation> uses;
    SourceLocation location;
    std::string name_space;
    std::vector<std::vector<std::string>> imports;
    bool rules_bound{};
    std::optional<SyntaxFunctionId> bound_expander{};
};

// Owns expansion functions and target evaluation facts for one primary input.
// Parsing replacements is deliberately left to Parser at bounded positions.
class SyntaxExecution {
public:
    using FunctionId = SyntaxFunctionId;
    SyntaxExecution(SourceManager& sources, Diagnostics& diagnostics,
                    unsigned address_bits, LayoutQuery size_of, LayoutQuery align_of,
                    EvaluationLimits limits, EvaluationLayout layout,
                    EvaluationLayoutInstaller install_evaluation = {},
                    std::string mangling = {}, GenericAbiCanonicalizer canonical_abi = {},
                    bool parser_expansion = true);
    std::vector<Token> prepare(const SourceFile& source);
    bool validate_functions();
    ContinuationTask<bool> validate_functions_async();
    void publish_local_type(const VariableDecl& local);
    void publish_declarations(Program& program,
        std::span<const RecordDecl> pending_records = {},
        std::span<const EnumDecl> pending_enumerations = {});
    const FunctionDecl* define_function(const std::vector<Token>& tokens, std::size_t& index, std::string_view name_space,
                          const std::vector<std::string>& imports,
                          const std::vector<SyntaxBinding>& bindings,
                          std::shared_ptr<const SyntaxParseEnvironment> environment = {});
    ContinuationTask<const FunctionDecl*> define_function_async(
        const std::vector<Token>& tokens, std::size_t& index, std::string name_space,
        std::vector<std::string> imports, std::vector<SyntaxBinding> bindings,
        std::shared_ptr<const SyntaxParseEnvironment> environment = {});
    std::optional<FunctionId> find_function(std::string_view name, std::string_view name_space,
                                          const std::vector<std::vector<std::string>>& imports,
                                          bool syntax_expander) const;
    struct Output {
        std::vector<Token> tokens;
        SourceLocation location;
    };
    std::optional<Output> expand(FunctionId function, TokenSequence input,
        std::shared_ptr<const SyntaxMatchValue> match, SourceLocation invocation,
        std::string_view name_space, const std::vector<std::string>& imports,
        const std::vector<SyntaxBinding>& bindings,
        std::shared_ptr<const SyntaxParseEnvironment> environment = {},
        const SyntaxDefinition* owner = nullptr,
        const std::vector<TokenIdentity>& import_declarations = {});
    ContinuationTask<std::optional<Output>> expand_async(FunctionId function, TokenSequence input,
        std::shared_ptr<const SyntaxMatchValue> match, SourceLocation invocation,
        std::string name_space, std::vector<std::string> imports,
        std::vector<SyntaxBinding> bindings,
        std::shared_ptr<const SyntaxParseEnvironment> environment = {},
        const SyntaxDefinition* owner = nullptr,
        std::vector<TokenIdentity> import_declarations = {});
    bool begin_replacement(SourceLocation location);
    void end_replacement();
    bool begin_fragment(SourceLocation location, std::size_t copied_tokens);
    void end_fragment();
    void tree_limit_error(SourceLocation location);
    void resource_error(SourceLocation location, std::string_view message, std::string_view note = {});
    void resource_note(SourceLocation location, std::string_view message);
    std::uint64_t resource_errors() const { return declarations_.evaluation_resource_errors; }
    bool parser_expansion() const { return parser_expansion_; }
    bool work(SourceLocation location, std::uint64_t amount = 1);
    std::shared_ptr<const SyntaxContext> call_context(SourceLocation location,
        std::string_view name_space, const std::vector<std::string>& imports,
        const std::vector<SyntaxBinding>& bindings,
        std::shared_ptr<const SyntaxParseEnvironment> environment = {},
        const std::vector<TokenIdentity>& import_declarations = {}) const;
    std::shared_ptr<const SyntaxNode> parse_tokens(SyntaxParseCategory category,
        const TokenSequence& input, std::shared_ptr<const SyntaxContext> context,
        SourceLocation location);
    ContinuationTask<std::shared_ptr<const SyntaxNode>> parse_tokens_async(SyntaxParseCategory category,
        const TokenSequence& input, std::shared_ptr<const SyntaxContext> context,
        SourceLocation location);
    // The type that tokens name for `$::meta::type`, or null. Unlike a parse in
    // an explicit context, every token keeps its own lexical context.
    ContinuationTask<TypePtr> parse_type_async(const TokenSequence& input,
        std::shared_ptr<const SyntaxContext> context, SourceLocation location);
    std::optional<Output> materialize_node(const SyntaxNode& node, SourceLocation location,
        SyntaxParseCategory deferred_category = SyntaxParseCategory::None);
    const EvaluationLimits& limits() const { return limits_; }
    std::optional<MetaToken> terminal(std::string_view quoted, SourceLocation location);
private:
    struct ExpansionInputToken {
        MetaToken token;
        bool operator==(const ExpansionInputToken&) const;
    };
    struct ExpansionSignature {
        std::uint32_t function{};
        std::string name_space;
        std::vector<std::string> imports;
        std::vector<SyntaxBinding> bindings;
        std::vector<TokenIdentity> import_declarations;
        std::shared_ptr<const SyntaxParseEnvironment> environment;
        std::size_t published_functions{}, published_objects{}, published_records{}, published_enumerations{};
        std::uint64_t storage{};
        std::vector<ExpansionInputToken> input;
        bool operator==(const ExpansionSignature&) const;
    };
    struct Function {
        FunctionDecl declaration;
        bool syntax_expander{};
        std::vector<SyntaxBinding> bindings;
        std::shared_ptr<const SyntaxParseEnvironment> environment;
    };
    SourceManager& sources_;
    Diagnostics& diagnostics_;
    unsigned address_bits_;
    LayoutQuery size_of_, align_of_;
    EvaluationLimits limits_;
    EvaluationLayout layout_;
    std::vector<Function> functions_;
    bool parser_expansion_;
    Program declarations_;
    std::unique_ptr<ExpansionSemantics> semantics_;
    std::unordered_set<const FunctionDecl*> published_functions_;
    std::unordered_set<const ObjectDecl*> published_objects_;
    // A macro runs while its caller's body is still being parsed. Its local
    // bindings can supply types, never runtime values, to reflection.
    std::unordered_map<const ValuePlacementIdentity*, TypePtr> local_types_;
    std::unordered_map<NominalTypeKey, bool, NominalTypeKeyHash> published_records_;
    std::unordered_set<NominalTypeKey, NominalTypeKeyHash> published_enumerations_;
    std::uint64_t work_{};
    std::uint64_t expansion_signature_storage_{};
    unsigned depth_{};
    unsigned fragment_depth_{};
    std::vector<std::optional<ExpansionSignature>> active_expansions_;
};

// Copyable lexical state; the stable declaration registry is shared by
// bounded replacement parsers, which cannot add registrations.
class SyntaxState {
public:
    explicit SyntaxState(std::shared_ptr<SyntaxExecution> execution);
    SyntaxState(const SyntaxState& snapshot, std::shared_ptr<SyntaxExecution> execution);
    void push_scope();
    void pop_scope();
    void import(std::string name);
    std::vector<SyntaxBinding> bindings() const;
    const std::vector<std::vector<std::string>>& imports() const { return imports_; }
    std::optional<SyntaxEntityId> resolve(std::string_view name,
        std::string_view name_space, SourceLocation location,
        Diagnostics& diagnostics) const;
    bool declare(const std::vector<Token>& tokens, std::size_t& index,
                 std::string_view name_space, Diagnostics& diagnostics);
    bool activate(std::span<const SyntaxActivation> entries, std::string_view name_space,
                  Diagnostics& diagnostics);
    const SyntaxDefinition* selected(const Token& token, bool item) const;
    struct Match {
        std::shared_ptr<const SyntaxMatchValue> value;
        std::size_t end{};
        SyntaxExecution::FunctionId expander;
    };
    enum class MatchMode { Required, Probe };
    using ParseFragment = ContinuationQuery<std::optional<SyntaxParsedFragment>(
        SyntaxPatternElement::Kind, std::size_t)>;
    std::optional<Match> match(const SyntaxDefinition& definition,
        const std::vector<Token>& tokens, std::size_t begin, Diagnostics& diagnostics,
        const ParseFragment& parse_fragment = {},
        const std::function<std::shared_ptr<const SyntaxContext>(SourceLocation)>& capture_context = {},
        MatchMode mode = MatchMode::Required) const;
    ContinuationTask<std::optional<Match>> match_async(const SyntaxDefinition& definition,
        const std::vector<Token>& tokens, std::size_t begin, Diagnostics& diagnostics,
        ParseFragment parse_fragment = {},
        std::function<std::shared_ptr<const SyntaxContext>(SourceLocation)> capture_context = {},
        MatchMode mode = MatchMode::Required) const;
    const std::shared_ptr<SyntaxExecution>& execution() const { return execution_; }
private:
    std::optional<SyntaxEntityId> lookup(std::string_view name, std::string_view name_space,
        const std::vector<std::vector<std::string>>& imports, SourceLocation location,
        Diagnostics& diagnostics) const;
    std::shared_ptr<SyntaxExecution> execution_;
    std::shared_ptr<std::vector<SyntaxDefinition>> definitions_;
    std::size_t visible_definitions_{};
    std::vector<std::vector<std::string>> imports_{{}};
    std::vector<std::vector<SyntaxBinding>> scopes_{{}};
};

} // namespace cross
