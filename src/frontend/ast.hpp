// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/builtin_type.hpp"
#include "common/byte_order.hpp"
#include "common/pointer_join.hpp"
#include "common/continuation_query.hpp"

#include "common/source.hpp"
#include "common/code_address.hpp"
#include "common/floating_semantics.hpp"
#include "common/rare.hpp"
#include "common/compact.hpp"
#include "common/uint128.hpp"
#include "frontend/token.hpp"
#include "frontend/name.hpp"
#include "frontend/nominal.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace cross {

struct Type;
struct Expr;
struct FunctionType;
using TypePtr = std::shared_ptr<Type>;

namespace detail {
class AstRelease;
using AstReleaseLink = OwnerReleaseLink;
} // namespace detail

struct Type {
    Type() = default;
    Type(const Type&) = default;
    Type(Type&&) = default;
    Type& operator=(const Type&) = default;
    Type& operator=(Type&&) = default;
    ~Type();
    enum class Kind {
        Builtin,
        Pointer,
        Generic,
        Typeof,
        Vector,
        Array,
        Record,
        Function,
        // Translation-only; never assigned a runtime layout or ABI channel.
        Tokens,
        SyntaxMatch,
        Syntax,
        Span,
        Context,
        Bytes,
        Buffer,
        // `$::meta::type`: a type reflected by translation-time code.
        TypeValue,
        // `$::meta::call`: a call that a [[checker]] function inspects.
        CallSite
    } kind{Kind::Builtin};
    BuiltinType builtin{BuiltinType::Void};
    TypePtr pointee;
    TypePtr element;
    std::shared_ptr<FunctionType> function;
    std::uint32_t lanes{};
    // Retained required source bound, never a VLA. Positive lanes caches its
    // resolved extent; the expression remains available for source validation.
    std::shared_ptr<const Expr> array_bound{};
    // A provisional lexical type used only while checking a translation-only
    // definition. This is neither a VLA nor a guessed extent, and never enters
    // runtime layout. Copies must retain the reason its inferred size is unknown.
    enum class ArrayExtentDependency { None, ExpansionContext };
    ArrayExtentDependency array_extent_dependency{ArrayExtentDependency::None};
    enum class VectorBoundUnit { Lanes, Bytes };
    VectorBoundUnit vector_bound_unit{VectorBoundUnit::Lanes};
    enum class VectorExtentDependency { None, ExpansionContext };
    VectorExtentDependency vector_extent_dependency{VectorExtentDependency::None};
    // Minimum alignment requested by `aligned` on a typedef of this type: the
    // largest resolved request, or zero. Requests whose required constant is
    // not resolved yet stay in `alignment_requests`. Values ignore both.
    unsigned alignment{};
    bool scalable{};
    std::string nominal_name;
    std::shared_ptr<const NominalTypeIdentity> nominal_identity{};
    // The arguments of a generic record or union use.
    std::shared_ptr<const NominalArguments> nominal_arguments{};
    [[nodiscard]] NominalTypeKey nominal_key() const {
        return {nominal_name, nominal_identity, nominal_arguments};
    }
    // An array whose first bound the source omits and nothing supplies.
    [[nodiscard]] bool omits_bound() const {
        return kind == Kind::Array && !lanes && !array_bound &&
            array_extent_dependency == ArrayExtentDependency::None;
    }
    bool is_union{};
    bool is_const{};
    bool is_volatile{};
    bool is_atomic{};
    bool is_restrict{};
    // Accesses through this type may alias incompatible effective types. Like
    // an alias, the attribute does not make a distinct type.
    bool may_alias{};
    std::optional<ByteOrder> byte_order;
    // Only pointer types carry an address-space number. Zero is the ordinary
    // generic address space; the source location supports target diagnostics.
    std::uint32_t address_space{};
    struct RareMembers {
        // A type query retains either its expression or a type name (element).
        std::shared_ptr<const Expr> typeof_operand;
        SourceLocation typeof_location;
        // A variable-length array's extent can be read from its lexical owner.
        std::shared_ptr<const Expr> extent_owner;
        // The use of a generic parameter.
        std::string generic_name;
        SourceLocation generic_location;
        ValueBinding generic_binding;
        // A written shared specifier is interpreted in each owning declarator,
        // unlike an already parsed type splice. Cleared when the header binds it.
        bool generic_header_view{};
        SourceLocation address_space_location;
        // Parser-only qualifier waiting for a grouped pointer declarator's `*`.
        std::optional<std::pair<std::uint32_t, SourceLocation>> pending_address_space;
        CapturedTypeErrors captured_errors;
        // Kept separately so copying a repaired tag declaration can rebind its
        // definition obligations without dropping qualifiers on this type use.
        std::shared_ptr<const CapturedTypeErrors> captured_tag_errors{};
        std::vector<std::shared_ptr<const Expr>> alignment_requests{};
        // Required source expression, retained through generic substitution. A
        // zero lane count means construction has not yet been resolved.
        std::shared_ptr<const Expr> vector_bound{};
    };
    Rare<RareMembers> rare;
private:
    friend class detail::AstRelease;
    friend class detail::OwnerRelease;
    mutable detail::AstReleaseLink teardown_;
};

// The error state of the tag that a type names, usually none.
inline void set_tag_errors(Type& type, std::shared_ptr<const CapturedTypeErrors> errors) {
    if (errors || type.rare.get()) type.rare.edit().captured_tag_errors = std::move(errors);
}

inline void clear_alignment_requests(Type& type) {
    if (auto* rare = type.rare.get()) rare->alignment_requests.clear();
}

inline NameKey generic_type_key(const Type& type) {
    NameKey key(type.rare->generic_name, type.rare->generic_location);
    key.bind(type.rare->generic_binding);
    return key;
}

TypePtr builtin_type(BuiltinType kind, bool is_const = false,
                     bool is_volatile = false, bool is_atomic = false);
TypePtr tokens_type();
TypePtr syntax_match_type();
TypePtr syntax_type();
TypePtr span_type();
TypePtr context_type();
// Copy a mutable type graph without sharing nested callable/element state.
// Preserve graph sharing inside the copy, including any recursive edges.
TypePtr copy_type(const TypePtr& type);
bool has_pending_type_bound(const TypePtr& type);
std::span<const std::string_view> core_keyword_names();
bool is_reserved_identifier(std::string_view name);
TypePtr bytes_type();
TypePtr buffer_type();
TypePtr type_value_type();
TypePtr call_site_type();
TypePtr pointer_type(TypePtr pointee, bool is_const = false,
                     bool is_volatile = false, bool is_atomic = false);
TypePtr generic_type(std::string name, bool is_const = false,
                     bool is_volatile = false, bool is_atomic = false);
TypePtr vector_type(TypePtr element, std::uint32_t lanes, bool scalable = false,
                    bool is_const = false, bool is_volatile = false,
                    bool is_atomic = false);
TypePtr array_type(TypePtr element, std::uint32_t elements,
                   bool is_const = false, bool is_volatile = false);
TypePtr record_type(std::string name, bool is_union = false,
                    bool is_const = false, bool is_volatile = false);
TypePtr enum_type(std::string name, BuiltinType underlying,
                  bool is_const = false, bool is_volatile = false,
                  bool is_atomic = false);
std::string type_name(const TypePtr& type);
// Stable structural spelling supplied to model DSLs. Qualifiers and pointers
// are prefix-coded (K, V, P), so recipes can rewrite leaf type names without
// compiler-owned mangling decisions.
std::string canonical_type_name(const TypePtr& type,
                                TypeSpelling spelling = TypeSpelling::Mangling);
bool same_type(const TypePtr& left, const TypePtr& right);
bool has_context_dependent_type_bound(const TypePtr& type);
enum class TypeComparison { Different, Same, DeferredBound };
// Exact source identity, except for extents proven to need expansion context.
// All independently known qualifiers, nominal and callable contracts still match.
TypeComparison compare_source_types(const TypePtr& left, const TypePtr& right);
// Generic declaration comparison preserves the complete surrounding type and
// callable contract, deferring retained unresolved extents to used instances.
TypeComparison compare_generic_types(const TypePtr& left, const TypePtr& right);
// Pointee compatibility for qualification-preserving object/void conversions.
// Source validation may defer only an expansion-dependent extent comparison;
// execution and lowering require the strict boolean form below.
enum class PointeeCompatibility { Incompatible, Compatible, DeferredExtent };
PointeeCompatibility compare_pointee(const TypePtr& source, const TypePtr& destination,
                                     unsigned depth = 0, bool nested_qualification = true);
bool compatible_pointee(const TypePtr& source, const TypePtr& destination,
                        unsigned depth = 0, bool nested_qualification = true);
PointerJoinResult<TypePtr> common_pointer_type(const TypePtr& left, const TypePtr& right,
                                              const AddressSpaceJoin& spaces = {});
// Array/vector object qualifiers apply to their elements, not to a pointer
// used to reach the object. The returned type does not mutate the container.
TypePtr qualified_element_type(const TypePtr& container);
bool is_integer(const TypePtr& type);
bool is_floating(const TypePtr& type);
bool is_scalar(const TypePtr& type);
bool is_meta_type(const TypePtr& type);
bool is_vector(const TypePtr& type);
bool is_nominal(const TypePtr& type);
unsigned type_bits(const TypePtr& type);
struct StorageLayout {
    std::uint64_t size{};
    std::uint64_t alignment{1};
};
// An object of a type requesting `requested` alignment over its natural
// layout takes the larger alignment and rounds its size up to it, so array
// elements and members keep that alignment. Empty when the size overflows.
std::optional<StorageLayout> requested_storage(StorageLayout natural, std::uint64_t requested);

enum class Linkage { Group, Static, Global };
enum class ParameterMode { In, Out, InOut };

// The top-level const of an in parameter and the requested alignment of any
// parameter qualify its local cell, not the callable boundary. Preserve all
// nested and non-const qualifiers.
TypePtr callable_parameter_type(const TypePtr& type, ParameterMode mode);
// A copy of the type without its own requested (typedef) alignment.
TypePtr without_alignment(const TypePtr& type);
// A result's requested alignment qualifies only the object receiving the
// value; callable identity uses the result's base type.
TypePtr callable_result_type(const TypePtr& type);

struct Expr;
struct ObjectDecl;
struct FunctionDecl;
// A compile-time address names source entities until HIR assigns their IDs.
// Keeping declaration identity prevents substitution from rebinding a static
// object in the generic definition's namespace or source unit.
struct AddressConstant {
    enum class Kind { Absolute, Object, Function } kind{Kind::Absolute};
    UInt128 absolute;
    const ObjectDecl* object{};
    const FunctionDecl* function{};
    std::int64_t addend{};
    bool operator==(const AddressConstant&) const = default;
};
struct GenericParameter {
    std::string name;
    TypePtr value_type;
    SourceLocation location{};
    ValueBinding binding{};
};

struct Attribute {
    std::string name;
    std::vector<std::string> arguments;
    SourceLocation location;
    // Attached by the compiler, such as the registered ABI that an
    // address-taken function adopts; not written in the source.
    bool implied{};
    // Structured when an attribute argument is a required constant
    // expression. Other attributes retain their original token spelling.
    std::shared_ptr<Expr> expression_argument{};
    // Source types/binders survive generic substitution and required queries;
    // the selected target model validates each named state's exact interface.
    struct VariadicBinding {
        SourceLocation location;
        std::string name;
        TypePtr type;
        std::string state;
        ValueBinding binding{};
    };
    std::vector<VariadicBinding> variadic_bindings{};
    CompactVector<SourceLocation> argument_locations{};
};

struct StringLiteralStorage {
    SourceLocation location;
    std::string spelling;
    std::string bytes; // Includes the terminator.
};

struct Expr {
    Expr() = default;
    Expr(Expr&&) = default;
    Expr& operator=(Expr&&) = default;
    Expr(const Expr&) = delete;
    Expr& operator=(const Expr&) = delete;
    ~Expr();

    struct GenericArgument {
        TypePtr type;
        std::unique_ptr<Expr> value;
    };

    enum class Kind {
        Integer, Floating, String, Character, Name, Unary, Binary, Assign,
        Conditional, Call, Parenthesized, Cast,
        // `(type){ entries }`: an unnamed object of `type`, initialized by
        // the brace list in `left`.
        CompoundLiteral, Sizeof, Alignof,
        // `$::offsetof`: the record in `type`; its member designator is the
        // designator list of one initializer entry without a value.
        Offsetof,
        AggregateInitializer, Address, Quote, ByteSequence,
        // Internal result of successfully evaluating a void expression.
        // It has no scalar bits and no source-token spelling.
        VoidValue,
    } kind{Kind::Integer};
    // Whether a generic declaration was visible when this call or explicit
    // generic function-address application was parsed.
    // Semantic expansion must not turn a later/group-only definition into an
    // implicit declaration.
    bool generic_visible_at_call{};
    // The operand of a removed `$::runtime`: translation-time evaluation
    // rejects it, and no call inside it is entered or folded.
    bool runtime_staged{};
    std::shared_ptr<const NameLookupContext> name_context;
    struct InitializerDesignator {
        enum class Kind { Member, Index } kind{Kind::Member};
        SourceLocation location;
        std::string member;
        std::unique_ptr<Expr> index;
        std::unique_ptr<Expr> last_index;
        auto bounds() { return std::array{&index, &last_index}; }
        auto bounds() const { return std::array{&index, &last_index}; }
        const Expr* final_index() const { return last_index ? last_index.get() : index.get(); }
        std::shared_ptr<const FreshIdentifier> member_fresh;
        [[nodiscard]] MemberName member_name() const { return {member, member_fresh}; }
    };
    struct InitializerEntry {
        SourceLocation location;
        std::vector<InitializerDesignator> designators;
        std::unique_ptr<Expr> value;
        // Set by semantic analysis: the first entry, without a designator,
        // whose value has the list's own type and initializes it as a whole.
        bool base{};
    };
    SourceLocation location;
    std::string text;
    struct IntegerConstant {
        UInt128 value;
        BuiltinType type;
    };
    std::optional<IntegerConstant> evaluated_integer;
    struct FloatingConstant {
        UInt128 bits;
        BuiltinType type;
    };
    struct ObjectRelocation {
        std::uint64_t offset{};
        std::uint64_t length{};
        TypePtr type;
        std::variant<AddressConstant, LabelAddressConstant> address;
    };
    // A source type operand retained for casts and type-form sizeof.  Keeping
    // this structured avoids reparsing a textual type in HIR/MIR lowering.
    TypePtr type;
    std::unique_ptr<Expr> left;
    std::unique_ptr<Expr> right;
    std::unique_ptr<Expr> third;
    CompactVector<std::unique_ptr<Expr>> arguments;
    CompactVector<InitializerEntry> initializer_entries;
    struct RareMembers {
        // Token constructors retain their lexical site, including block imports
        // and syntax activations. The evaluator supplies the expansion identity.
        std::shared_ptr<const SyntaxContext> translation_context;
        std::string string_value;
        std::shared_ptr<const StringLiteralStorage> literal_storage;
        // Known index of a fixed-vector subscript, for the assignment proof.
        std::optional<std::uint32_t> known_vector_lane;
        std::optional<FloatingConstant> evaluated_floating;
        std::optional<AddressConstant> evaluated_address;
        // Evaluated object images retain symbolic addresses, never host pointer bits.
        std::vector<ObjectRelocation> object_relocations;
        // Source-only callable view for a generic designator whose actual extent
        // or value argument needs expansion context. Never a concrete instance.
        TypePtr deferred_generic_signature;
        // Quote literals alternate with token-valued unquotes in arguments.
        // Literal token sequences retain definition spans separately from splices.
        // A `$::meta::parse` or `$::meta::token` call instead keeps the block-scope
        // typedef and tag names visible there, bound as a quote binds them.
        std::vector<TokenSequence> quote_fragments;
        std::vector<GenericArgument> generic_arguments;
        // The label named by `name<arguments>::label` in that generic instance.
        std::string instance_label;
    };
    // Reading an expression can find its literal's storage or its lane.
    mutable Rare<RareMembers> rare;
private:
    friend class detail::AstRelease;
    friend class detail::OwnerRelease;
    mutable detail::AstReleaseLink teardown_;
};

// Generic arguments to be changed in place.
inline std::span<Expr::GenericArgument> generic_arguments(Expr& expression) {
    auto* rare = expression.rare.get();
    return rare ? std::span(rare->generic_arguments) : std::span<Expr::GenericArgument>();
}

inline NameKey name_key(const Expr& expression) {
    NameKey result(expression.text, expression.location);
    result.bind(expression.name_context ? expression.name_context->value_binding
                                       : token_origin(expression.location).value_binding);
    return result;
}

inline NameUse::NameUse(const Expr& expression)
    : spelling(expression.text), location(expression.location),
      context(expression.name_context.get()) {
    const auto* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
    spelling = node->text;
    location = node->location;
    context = node->name_context.get();
}

inline void bind_exact_name(Expr& expression, std::string name) {
    expression.text = std::move(name);
    auto context = std::make_shared<NameLookupContext>();
    context->kind = NameLookupContext::Kind::Exact;
    expression.name_context = std::move(context);
}

// Braces may enclose an initializer that is one expression: a scalar's value
// (`{ 5u32 }`) or the string literal of a u8 array (`{ "abc" }`). `value` is
// the initializer that applies in place of `source`: the enclosed one, or
// `source` itself. Malformed braces leave it null with `error` set, unless a
// parse error already left the entry without a value.
struct UnbracedInitializer {
    const Expr* value{};
    SourceLocation error_location;
    const char* error{};
};
UnbracedInitializer unbrace_initializer(const Expr& source, bool scalar, bool byte_array);
UnbracedInitializer unbrace_initializer(const Expr& source, const TypePtr& destination);

// The operand of a cast to `void *`: the cast is a null pointer constant when
// the operand is a source-constant integer zero.
Expr* void_pointer_cast_operand(const Expr& expression);
// Whether source validation retained the zero proof that makes `expression`
// a null pointer constant cast to `void *`.
bool proven_null_pointer_cast(const Expr& expression);

struct VariableDecl {
    SourceLocation location;
    std::string name;
    ValueBinding binding;
    TypePtr type;
    // Present only when the outermost array bound is evaluated at block
    // entry. A zero lane count on `type` marks that dynamic outer bound.
    std::unique_ptr<Expr> dynamic_array_bound;
    std::unique_ptr<Expr> initializer;
    bool storage_register{};
    bool storage_stack{};
    bool storage_static{};
    std::vector<Attribute> attributes;
    unsigned explicit_alignment{1};
    std::optional<std::string> location_name;
};

struct Statement {
    Statement() = default;
    Statement(Statement&&) = default;
    Statement& operator=(Statement&&) = default;
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    ~Statement();
    enum class Kind {
        Compound, DeclarationList, Declaration, Expression, Return, If, Switch, Case, Default,
        While, DoWhile, For, Break, Continue, Label, Goto, StaticAssert, Empty,
    } kind{Kind::Empty};
    SourceLocation location;
    SourceLocation scope_end;
    std::vector<std::unique_ptr<Statement>> statements;
    // DeclarationList is ordered, like Compound, but introduces no scope.
    std::unique_ptr<VariableDecl> declaration;
    std::unique_ptr<Expr> expression;
    std::unique_ptr<Expr> condition;
    // The increment clause of a for statement, evaluated left to right.
    std::vector<std::unique_ptr<Expr>> increments;
    std::unique_ptr<Statement> first;
    std::unique_ptr<Statement> second;
    std::string assertion_message;
    std::string label_name;
    SourceLocation label_location;
    LabelBinding label_binding;
    std::shared_ptr<const FreshIdentifier> label_fresh;
    std::vector<Attribute> attributes;
    bool global_label{};
private:
    // Detached owned statements only; never part of source identity/layout.
    Statement* teardown_next_{};
};

// `_`, which can only discard the result of an `out` argument.
inline bool discard_expression(const Expr& expression) {
    return expression.kind == Expr::Kind::Name && expression.text == "_";
}

// The source form of a mandatory tail return is a call, allowing only
// redundant parentheses around it. This does not establish ABI legality.
inline const Expr* returned_call(const Statement& statement) {
    if (statement.kind != Statement::Kind::Return) return nullptr;
    const auto* expression = statement.expression.get();
    while (expression && expression->kind == Expr::Kind::Parenthesized && expression->left)
        expression = expression->left.get();
    return expression && expression->kind == Expr::Kind::Call ? expression : nullptr;
}

struct ParameterDecl {
    SourceLocation location;
    std::string name;
    TypePtr type;
    ParameterMode mode{ParameterMode::In};
    bool explicit_mode{};
    std::optional<std::string> location_name;
    // Written array parameters adjust to pointers only after the complete
    // declarator. Keep their source type for required-bound validation.
    TypePtr declared_array_type;
    ValueBinding binding{};
    // Written without a name, or with [[maybe_unused]]: exempt from
    // -Wunused-parameter.
    bool unnamed{};
    bool maybe_unused{};
};

// Source-level callable identity. Names and source locations aid diagnostics;
// parameter modes, types, endpoints, variadicness, ABI, clobbers, and cleanup
// ownership determine compatibility.
struct FunctionType {
    FunctionType() = default;
    FunctionType(const FunctionType&) = default;
    FunctionType(FunctionType&&) = default;
    FunctionType& operator=(const FunctionType&) = default;
    FunctionType& operator=(FunctionType&&) = default;
    ~FunctionType();
    TypePtr result;
    std::vector<ParameterDecl> parameters;
    bool variadic{};
    std::string abi;
    std::optional<std::string> result_location;
    std::vector<std::string> clobbers;
    std::optional<std::string> stack_cleanup;
};

TypePtr function_type(TypePtr result, std::vector<ParameterDecl> parameters,
                      bool variadic = false, std::string abi = {});

struct StaticAssertDecl {
    SourceLocation location;
    std::string source_namespace;
    std::unique_ptr<Expr> condition;
    std::string message;
    // A declaration-time block assertion may inspect local types, never local
    // runtime values. Retain the concrete lexical owner without borrowing AST.
    std::shared_ptr<const FunctionScopeIdentity> lexical_function{};
    std::vector<std::pair<NameKey, TypePtr>> local_types{};
};

// A file- or namespace-scope `$::eval(expression);` item, run for its
// effects after the declarations are complete.
struct EvalItem {
    SourceLocation location;
    std::string source_namespace;
    std::unique_ptr<Expr> expression;
};

struct TypeRequirement {
    TypePtr type;
    TypePtr compatible_with;
    SourceLocation location;
    std::string source_namespace;
    std::string name;
    enum class Kind { Alias, AlignedAlias, GenericInterface } kind{Kind::Alias};
};

struct FunctionDecl {
    using GenericParameter = cross::GenericParameter;

    SourceLocation location;
    // The declared name, where diagnostics about the function point.
    SourceLocation name_location;
    std::string name;
    ValueBinding binding;
    std::shared_ptr<const FreshIdentifier> fresh;
    std::string source_namespace;
    std::string source_unit;
    std::vector<std::string> imports;
    TypePtr return_type;
    // Definition context for quotation performed by an ordinary evaluated helper.
    std::shared_ptr<const SyntaxContext> translation_context;
    std::vector<ParameterDecl> parameters;
    std::vector<Attribute> attributes;
    std::vector<GenericParameter> generic_parameters;
    std::shared_ptr<const GenericTagOwner> generic_tag_owner{};
    // Records and enumerations defined by a generic header, in definition order.
    std::vector<NominalTypeKey> header_types;
    std::shared_ptr<const FunctionScopeIdentity> function_scope{
        std::make_shared<const FunctionScopeIdentity>()};
    std::vector<StaticAssertDecl> deferred_static_assertions;
    // Typedefs have no runtime declaration, but their type constraints must
    // survive even when the alias is never used.
    std::vector<TypeRequirement> required_types;
    std::optional<std::string> result_location;
    std::unique_ptr<Statement> body;
    Linkage linkage{Linkage::Group};
    bool variadic{};
    bool inline_hint{};
    // Created while preparing an invocation, not an emitted-use obligation.
    // Surviving runtime references promote it through the ordinary call graph.
    bool invocation_specialization{};
    // Shared by copies of a concrete instance. Preserve the first request
    // even after the call has been rewritten to an internal symbol.
    struct GenericInstance {
        SourceLocation request;
        std::string spelling;
    };
    std::shared_ptr<const GenericInstance> generic_instance{};
    // For a function-pointer adapter, the function it calls: the adapter's
    // address is that function's address at the adapter's interface.
    const FunctionDecl* adapted_function{};

    [[nodiscard]] bool definition() const { return body != nullptr; }
    [[nodiscard]] const Attribute* attribute(std::string_view name) const;
    [[nodiscard]] bool has_meta_signature() const;
};

struct ObjectDecl {
    SourceLocation location;
    // The declared name, where diagnostics about the object point.
    SourceLocation name_location;
    std::string name;
    ValueBinding binding;
    std::shared_ptr<const FreshIdentifier> fresh;
    std::string source_unit;
    // Lifting a block static changes storage, not its lexical function (or
    // concrete generic instance). Resolve this identity in the owning Program;
    // do not borrow an AST pointer across expansion snapshots or helper erasure.
    std::shared_ptr<const FunctionScopeIdentity> lexical_function;
    TypePtr type;
    std::vector<Attribute> attributes;
    std::unique_ptr<Expr> initializer;
    Linkage linkage{Linkage::Group};
    // A constant the compiler created for a literal.
    bool literal{};
    // The unnamed object of a compound literal outside a function body. No
    // code runs before static initialization, so it holds its initializer.
    bool compound_literal{};
};

struct EnumDecl {
    struct Enumerator {
        SourceLocation location;
        std::string name;
        std::unique_ptr<Expr> initializer;
        std::optional<Expr::IntegerConstant> value;
        ValueBinding binding{};
    };

    SourceLocation location;
    std::string name;
    BuiltinType underlying{BuiltinType::I32};
    std::vector<Attribute> attributes;
    std::vector<Enumerator> enumerators;
    std::shared_ptr<const NominalTypeIdentity> nominal_identity{};
    std::shared_ptr<const CapturedTypeErrors> captured_type_errors{};
    // Lexical enumerator scope is independent of whether the tag has a private
    // identity: an anonymous file-scope enumeration also has such an identity.
    bool local{};
    // Brought by generated code like a carried record (see RecordDecl).
    bool carried{};
    // Repeats another source unit's definition of the same type in the group;
    // that definition is the type's, this one only binds its enumerators.
    bool repeated{};
    [[nodiscard]] NominalTypeKey nominal_key() const { return {name, nominal_identity}; }
};

struct RecordMemberDecl {
    SourceLocation location;
    std::string name;
    TypePtr type;
    std::unique_ptr<Expr> bit_width;
    std::vector<Attribute> attributes;
    std::shared_ptr<const FreshIdentifier> fresh;
    // An embedded record or union: named by its tag or typedef name, or, when
    // anonymous, with an empty name and a private identity.
    bool embedded{};
    SourceLocation name_location{};
    [[nodiscard]] MemberName member_name() const { return {name, fresh}; }
    // An array without a bound, which ends a structure: its elements follow
    // the other members and are not part of the structure.
    [[nodiscard]] bool flexible() const { return type && type->omits_bound(); }
    // Initializers fill every member except an unnamed bit-field and a
    // flexible array.
    [[nodiscard]] bool initialized() const { return (!name.empty() || embedded) && !flexible(); }
};

struct RecordDecl {
    std::optional<ByteOrder> byte_order;
    SourceLocation location;
    std::string name;
    bool is_union{};
    bool complete{};
    std::vector<Attribute> attributes;
    std::vector<RecordMemberDecl> members;
    std::shared_ptr<const NominalTypeIdentity> nominal_identity{};
    // Nonempty for a generic record or union, which is not a type itself.
    std::vector<GenericParameter> generic_parameters;
    // Owns the anonymous records and unions its member list defines; each
    // instance has its own copies.
    std::shared_ptr<const GenericTagOwner> generic_tag_owner{};
    // The normalized arguments of an instance of a generic record or union.
    std::shared_ptr<const NominalArguments> nominal_arguments{};
    // A copy that generated code brought from the helper defining the record;
    // the program may also hold the original.
    bool carried{};
    // Repeats another source unit's definition of the same type in the group,
    // which alone enters the program.
    bool repeated{};
    [[nodiscard]] NominalTypeKey nominal_key() const { return {name, nominal_identity, nominal_arguments}; }
    [[nodiscard]] const Attribute* attribute(std::string_view name) const;
    [[nodiscard]] bool has_flexible_array() const { return !members.empty() && members.back().flexible(); }
};

TypePtr record_type(const RecordDecl& declaration);
bool byte_order_scalar(const Type& type);
TypePtr inherit_byte_order(const TypePtr& type, std::optional<ByteOrder> order);
TypePtr enum_type(const EnumDecl& declaration);

struct GlobalLabelDecl {
    SourceLocation location;
    std::string qualified_name;
    std::shared_ptr<const FreshIdentifier> owner_fresh;
    std::shared_ptr<const FreshIdentifier> label_fresh;
    std::vector<Attribute> attributes;
};

struct EvaluationLimits {
    std::uint64_t bytes{16 * 1024 * 1024};
    std::uint64_t memory{64 * 1024 * 1024};
    std::uint64_t steps{1000000};
    unsigned depth{256};
    std::uint64_t generic_instances{4096};
    unsigned generic_depth{128};
    // The step budget of an opportunistic attempt, which then defers to
    // run time.
    std::uint64_t opportunistic_steps{100000};
};

using EvaluationByteOrder = ByteOrder;

struct EvaluationLayout {
    EvaluationByteOrder byte_order{EvaluationByteOrder::Little};
    unsigned natural_alignment_limit{1};
    unsigned f80_storage_bytes{10};
    unsigned f80_alignment{1};
    CodeAddressRepresentation code_addresses{CodeAddressRepresentation::Opaque};
    // Signed +, -, *, and << wrap modulo 2^N, as at runtime (-fwrapv).
    bool wrap_signed{};
    // The profile's floating environment and the target's NaN encoding, as
    // at runtime.
    floating::Environment floating_environment{};
    floating::NanEncoding nan_encoding{};
    // The loader may replace default-visible global definitions.
    bool interpose_globals{};
};

struct EvaluationMemberLayout {
    std::uint64_t offset{};
    unsigned alignment{1};
    std::optional<unsigned> bit_width;
    unsigned bit_offset{};
    unsigned unit_bytes{};
};

// A part of an aggregate value that its destination takes: `size` bytes at
// `offset` in both objects, or with `mask`, the bits it selects of the
// `size`-byte unit there, read as an integer in target byte order; repeated
// `count` times, `stride` bytes apart.
struct InitializerValueRegion {
    std::uint64_t offset{};
    std::uint64_t size{};
    std::optional<UInt128> mask;
    std::uint64_t count{1};
    std::uint64_t stride{};
};

// A union member selected at a byte offset in an evaluated object.
struct EvaluationUnionMember {
    std::size_t offset{}, size{};
    TypePtr owner, member;
};

struct EvaluationInitializerItem {
    const Expr* expression{};
    TypePtr type;
    EvaluationMemberLayout layout;
    // An aggregate initialized from a value, `expression`: the value supplies
    // `regions` of the object at `layout.offset`. A u8 array's string with
    // `regions` supplies only those.
    bool whole{};
    std::vector<InitializerValueRegion> regions{};
    // A later entry replaces the whole destination; the value stores nothing.
    bool replaced{};
    std::vector<EvaluationUnionMember> unions{};
};

struct EvaluationInitializerPlan {
    std::vector<EvaluationInitializerItem> items;
    // Required outer extent when the destination array has an omitted/runtime bound.
    std::uint64_t minimum_elements{};
    bool valid{true};
    SourceLocation error_location;
    std::string error_message;
};

struct EvaluationInitializerTypePlan {
    std::vector<std::pair<const Expr*, TypePtr>> items;
    std::uint64_t minimum_elements{};
    bool outer_extent_deferred{};
    bool valid{true};
    SourceLocation error_location;
    std::string error_message;
};

struct RelocationAddend;

struct EvaluationInstructionFormId {
    std::size_t value{};
    friend bool operator==(EvaluationInstructionFormId, EvaluationInstructionFormId) = default;
};

struct EvaluationPatchValueCapabilities {
    // Null means no sink. The target supplies the exact required source type;
    // source validation does not assume an integer or a native address width.
    TypePtr address_sink_type;
    bool symbol_relocation{};
    std::optional<EvaluationInstructionFormId> instruction_form{};
};

// Source facts only: no physical allocation, emitted address, or ABI transport.
// Form IDs belong to the selected target's instruction registry.
struct EvaluationInstructionOperand {
    enum class Kind { Invalid, Register, Memory, Label, Immediate, Patch, Deferred } kind{Kind::Invalid};
    TypePtr type;
    unsigned bits{};
    std::string fixed_register;
    bool floating{};
    bool writable{};
    bool deferred{};
    std::optional<Expr::IntegerConstant> integer;
    unsigned integer_bits{};
    bool integer_signed{};
    std::vector<EvaluationInstructionFormId> patch_forms;
    bool label_same_function{};
    struct Memory {
        enum class Shape { Other, Dereference, Index } shape{Shape::Other};
        struct Register {
            TypePtr type;
            unsigned bits{};
            std::string fixed;
            bool object{};
            bool integer{};
        } base, index;
        std::optional<Expr::IntegerConstant> constant_index;
        unsigned constant_bits{};
        bool constant_signed{};
        bool index_deferred{};
        std::optional<std::uint64_t> element_bytes;
        bool layout_deferred{};
    } memory;
};

class Diagnostics;
using EvaluationLayoutQuery = ContinuationQuery<std::optional<std::uint64_t>(const TypePtr&)>;
enum class EvaluationIntegerContext {
    Definition,       // No expansion capabilities; every failure diagnoses.
    ProbeDefinition,  // Optional context-free proof; only resource failure escapes.
    StagedDefinition, // Still no capabilities; missing context is a typed outcome.
    CallerInvocation, // Explicitly borrow capabilities for a real lexical owner.
};
enum class EvaluationLayoutKind { Complete, Alignment };

// Host-only ownership of one evaluator's prepared private record graph. Nested
// invocation proofs may share it; definition-only probes and fresh invocations
// must not. This has no source representation, runtime layout or ABI channel.
struct EvaluationLayoutScopeIdentity final {};
struct EvaluationIntegerResult {
    enum class Status { Value, ContextUnavailable, Invalid } status{Status::Invalid};
    std::optional<Expr::IntegerConstant> value;
};
using EvaluationIntegerQuery = ContinuationQuery<EvaluationIntegerResult(
    const Expr&, Diagnostics&, const EvaluationLayoutQuery&, const EvaluationLayoutQuery&,
    std::string_view, const FunctionDecl*, std::span<const std::pair<NameKey, TypePtr>>,
    EvaluationIntegerContext)>;

struct EvaluationGenericValueResult {
    using Status = EvaluationIntegerResult::Status;
    Status status{Status::Invalid};
    // A normalized typed integer, symbolic address or label, never meta storage.
    std::unique_ptr<Expr> value;
};
using EvaluationGenericValueQuery = ContinuationQuery<EvaluationGenericValueResult(
    const Expr&, const TypePtr&, Diagnostics&, const FunctionDecl*,
    std::span<const std::pair<NameKey, TypePtr>>, EvaluationIntegerContext)>;
using EvaluationPointerQuery = ContinuationQuery<bool(std::unique_ptr<Expr>&,
    const TypePtr&, const FunctionDecl*, std::span<const NameKey>)>;

struct Program;

// Index published positions, so vector growth and in-place completion do not
// invalidate earlier entries. Erasure resets the index.
class RecordSourceIndex {
public:
    const RecordDecl* definition(const Program& program, const NominalTypeKey& key);
    std::optional<std::size_t> declaration(const Program& program, const NominalTypeKey& key);
    std::span<const std::size_t> owned(const Program& program, const GenericTagOwner& owner);
    std::span<const std::size_t> local(const Program& program, const FunctionScopeIdentity* scope);
private:
    void extend(const Program& program);
    const Program* program_{};
    std::size_t indexed_{};
    std::unordered_map<NominalTypeKey, std::vector<std::size_t>, NominalTypeKeyHash> declarations_;
    std::unordered_map<const GenericTagOwner*, std::vector<std::size_t>> owners_;
    std::unordered_map<const FunctionScopeIdentity*, std::vector<std::size_t>> scopes_;
};

// The values of constant objects that the evaluators of one evaluation phase
// share; defined by the evaluator.
struct EvaluationConstantValues;

// Successful and unsuccessful qualified lookups both matter: publishing a
// nearer declaration can change which entity an initializer selects.
struct ExpansionConstantReads {
    std::unordered_set<std::string> names;
    bool repeatable{true};
};

// Declarations keep their spelling once published. Appends extend the index in
// source order. Callers that erase declarations reset the affected index.
template<class Decl>
class SourceNameIndex {
public:
    std::span<Decl* const> named(
        const std::vector<std::unique_ptr<Decl>>& declarations, std::string_view name) {
        for (; indexed_ < declarations.size(); ++indexed_) {
            auto* declaration = declarations[indexed_].get();
            names_[declaration->name].push_back(declaration);
        }
        const auto found = names_.find(name);
        if (found == names_.end()) return {};
        return found->second;
    }

private:
    std::size_t indexed_{};
    std::unordered_map<std::string_view, std::vector<Decl*>> names_;
};

class FunctionSourceIndex : public SourceNameIndex<FunctionDecl> {
public:
    std::span<FunctionDecl* const> invocation_specializations(const Program& program);
private:
    std::size_t indexed_{};
    std::vector<FunctionDecl*> specializations_;
};

struct Program {
    using RequiredType = TypeRequirement;
    struct EnumerationPosition {
        std::size_t declaration{};
        std::size_t enumerator{};
    };
    class EnumeratorIndex {
    public:
        std::span<const EnumerationPosition> named(const Program& program, std::string_view name);
        std::span<const std::size_t> owned(const Program& program, const GenericTagOwner& owner);
        std::optional<EnumerationPosition> bound(const Program& program, const ValueBinding& binding);

    private:
        void extend(const Program& program);
        std::size_t indexed_{};
        std::unordered_map<std::string_view, std::vector<EnumerationPosition>> names_;
        std::unordered_map<ValueBinding, EnumerationPosition, ValueBindingHash> bindings_;
        std::unordered_map<const GenericTagOwner*, std::vector<std::size_t>> owners_;
    };
    unsigned address_bits{64};
    EvaluationLimits evaluation_limits;
    // Owns file names retained by spans, including spans on generated tokens.
    SourceManager* evaluation_sources{};
    EvaluationLayout evaluation_layout;
    // Dynamically scoped required-value bridge. Layout may reenter evaluation;
    // the active evaluator retains invocation capabilities and shared budgets,
    // while the requesting declaration supplies lexical ownership and types only.
    EvaluationIntegerQuery evaluation_required_integer;
    EvaluationGenericValueQuery evaluation_generic_value;
    // The values of the constant objects that evaluators have read in the
    // current evaluation phase. A pass after which an initializer may
    // evaluate differently starts a new phase: publishing declarations to an
    // expansion view, which can complete a type or change what a name means,
    // and a lifting pass, which changes how initializers spell addresses.
    std::shared_ptr<EvaluationConstantValues> evaluation_constant_values;
    std::uint64_t evaluation_phase{};
    ExpansionConstantReads* expansion_constant_reads{};
    void observe_constant_name(std::string_view name) const {
        if (expansion_constant_reads) expansion_constant_reads->names.emplace(name);
    }
    void published_constant_name(const std::string& name);
    // Published layout can be reused during the final source-evaluation pass.
    // A private record view ends reuse for the rest of that pass.
    std::optional<std::uint64_t> constant_address_layout_revision;
    bool invalid_constant_address_context{};
    // The generic instances with valid bodies, for the evaluators of one pass.
    std::unordered_set<const FunctionDecl*>* validated_definitions{};
    // Arrays whose omitted bound became known since the shared context was
    // built. It takes their types without being built again.
    std::vector<const ObjectDecl*> completed_arrays;
    void change_constant_address_layout() {
        if (constant_address_layout_revision) ++*constant_address_layout_revision;
    }
    // Monotonic typed failure sequence, not a work budget or a sticky failure.
    // Expansion parsing and semantic preparation share this channel while the
    // failing evaluator/matcher retains its precise diagnostic and ancestry.
    std::uint64_t evaluation_resource_errors{};
    // Semantic service supplied by the resolved model. An empty spelling means
    // that model's default callable ABI, not a compiler-owned default profile.
    std::function<std::optional<std::string>(std::string_view)> canonical_callable_abi;
    // The ABI with which the runtime calls the entries of the profile's
    // [[constructor]] and [[destructor]] tables (empty: the compilation's);
    // unset when the profile names no such table.
    std::optional<std::string> constructor_abi;
    std::optional<std::string> destructor_abi;
    // Installed only while semantic instantiation is active. A reached target
    // layout dependency may need its required expressions prepared first.
    ContinuationQuery<bool(const TypePtr&, EvaluationLayoutKind)> evaluation_prepare_type;
    ContinuationQuery<bool(FunctionDecl&)> evaluation_prepare_function;
    // Binds the operators and instantiates the generics of a constant
    // object's initializer before an evaluator reads the object; false
    // when that fails or the object is being prepared.
    ContinuationQuery<bool(ObjectDecl&)> evaluation_prepare_object;
    ContinuationQuery<bool(std::unique_ptr<Expr>&, const FunctionDecl*,
        std::span<const std::pair<NameKey, TypePtr>>)> evaluation_prepare_expression;
    // Optional demand-driven preparation for early expansion evaluation. The
    // active position keeps later enumerators unavailable to an initializer.
    ContinuationQuery<bool(EnumerationPosition)> evaluation_prepare_enumerator;
    std::optional<EnumerationPosition> evaluation_enumerator_position;
    // Installed after semantic declarations are available; the target owns
    // nominal layout even when evaluation precedes final HIR lowering.
    EvaluationLayoutQuery evaluation_size_of;
    EvaluationLayoutQuery evaluation_align_of;
    // Target capability, not an atomic access. Installed with layout queries
    // for both early expansion and ordinary required evaluation.
    ContinuationQuery<std::optional<bool>(const TypePtr&)>
        evaluation_atomic_is_lock_free;
    // Generic value materializers only. A complete direct machine operand is
    // governed by its selected instruction field, not this capability query.
    std::function<std::optional<EvaluationPatchValueCapabilities>(const TypePtr&)>
        evaluation_patch_value_capabilities;
    // Representability of a proven mathematical symbolic displacement. The
    // source checker must not infer this range from the pointer or host width.
    std::function<bool(const RelocationAddend&)> evaluation_relocation_addend;
    // Registry-owned source-type legality, including unused expansion bodies.
    std::function<std::optional<std::string>(std::uint32_t)> evaluation_address_space_type_error;
    // Necessary candidate-form check; final selection must also validate all
    // the other operands using target-owned register/memory constraints.
    std::function<std::vector<EvaluationPatchValueCapabilities>(
        std::string_view, std::size_t, std::size_t, const TypePtr&)>
        evaluation_patch_operand_capabilities;
    std::function<std::optional<std::string>(std::string_view,
        std::span<const EvaluationInstructionOperand>)> evaluation_instruction_source;
    // Optional target spellings for constant instruction fields.
    std::function<std::optional<unsigned>(std::string_view, std::size_t, std::string_view)>
        named_instruction_immediate;
    std::function<bool(std::string_view)> managed_read_only_register;
    std::function<std::string_view(std::string_view)> register_storage;
    // Control effects known before overload resolution.
    struct InstructionFlow {
        bool stops{};
        bool exits{};
        std::optional<std::size_t> label;
    };
    std::function<InstructionFlow(std::string_view, std::size_t)> instruction_flow;
    ContinuationQuery<std::optional<EvaluationMemberLayout>(
        const TypePtr&, const MemberName&)> evaluation_member_layout;
    // `$::meta::type`: the type that tokens name, each token looked up in its
    // own context over the environment of the given call site; null if none.
    ContinuationQuery<TypePtr(const TokenSequence&, std::shared_ptr<const SyntaxContext>,
        SourceLocation)> evaluation_parse_type;
    ContinuationQuery<EvaluationInitializerPlan(const Expr&, const TypePtr&)>
        evaluation_initializer_plan;
    ContinuationQuery<EvaluationInitializerTypePlan(const Expr&, const TypePtr&,
        std::span<const Expr* const>)> evaluation_initializer_types;
    // An active evaluator may supply a private prepared view of an existing
    // nominal definition. Null means no override, not an incomplete record.
    // This is lookup only: preparing values/publishing declarations is separate.
    // Providers retain returned views for their scope; consumers that keep
    // descriptor pointers beyond a query must retain the returned ownership.
    std::function<std::shared_ptr<const RecordDecl>(const NominalTypeKey&)>
        evaluation_record_definition;
    std::shared_ptr<const RecordDecl> record_definition(const NominalTypeKey& key) const;
    // Resolve only the required facts in private evaluator state. False means
    // the active evaluator owns the failure (including unavailable context).
    ContinuationQuery<bool(const TypePtr&, EvaluationLayoutKind)> evaluation_prepare_layout;
    std::shared_ptr<const EvaluationLayoutScopeIdentity> evaluation_layout_scope;
    EvaluationPointerQuery evaluation_pointer_resolver;
    std::vector<RecordDecl> records;
    // Code that erases or reorders records resets their position index.
    mutable RecordSourceIndex record_index;
    // These owners undergo source validation before erasure. Their local
    // records are laid out on demand, not forced by the eager runtime pass.
    std::vector<std::shared_ptr<const FunctionScopeIdentity>> translation_only_record_scopes;
    std::vector<EnumDecl> enumerations;
    mutable EnumeratorIndex enumerator_index;
    std::vector<StaticAssertDecl> static_assertions;
    std::vector<EvalItem> eval_items;
    // Writes the bytes of $::io::write to the output `name`; false with
    // `error` set when the command declares no such output.
    std::function<bool(std::string_view name, std::string_view bytes, std::string& error)>
        evaluation_write;
    std::vector<RequiredType> required_types;
    std::vector<GlobalLabelDecl> global_labels;
    std::vector<std::unique_ptr<FunctionDecl>> functions;
    // Source-only helpers remain available to required layout/value proofs
    // after runtime rewriting. They are not callable runtime symbols and are
    // excluded from runtime HIR, string lifting, inlining and code emission.
    std::vector<std::unique_ptr<FunctionDecl>> evaluation_definitions;
    // Lexical owners of local types in macro/expander definitions. These owned
    // snapshots are not ordinary callable symbols and never enter runtime HIR.
    std::vector<std::unique_ptr<FunctionDecl>> expansion_definitions;
    std::vector<std::unique_ptr<ObjectDecl>> objects;
    // How many declarations a unit has made known to its macros.
    struct Published { std::size_t functions{}, objects{}, records{}, enumerations{}; } published{};
    mutable FunctionSourceIndex function_index;
    mutable SourceNameIndex<FunctionDecl> evaluation_definition_index;
    mutable SourceNameIndex<ObjectDecl> object_index;
    std::span<FunctionDecl* const> functions_named(std::string_view name) const {
        observe_constant_name(name);
        return function_index.named(functions, name);
    }
    std::span<FunctionDecl* const> evaluation_definitions_named(std::string_view name) const {
        return evaluation_definition_index.named(evaluation_definitions, name);
    }
    std::span<ObjectDecl* const> objects_named(std::string_view name) const {
        observe_constant_name(name);
        return object_index.named(objects, name);
    }
    // Source-unit identities in command-line order; they order emission.
    std::vector<std::string> source_units;
    // Next ordinal of a lifted literal object in each source unit, so that
    // its internal name does not depend on other units.
    std::unordered_map<std::string, std::uint64_t> literal_ordinals;
    // The scalar type that the named ABI's model names `name` (a `type.name`
    // property), for $::meta::abi_type. Supplied by the selected target.
    std::function<std::optional<BuiltinType>(std::string_view abi, std::string_view name)>
        abi_named_type;
    // The source unit of the call checkers shipped with the compiler, when a
    // declaration names one; empty otherwise.
    std::string checker_library_unit;
    std::shared_ptr<const FreshIdentifier> checker_library_namespace;
};

// A member of a record or union found directly or, failing that, through its
// embedded members, breadth first: `members` leads from the record's own
// member to the found one and `owners` keeps the definitions holding them.
// Two candidates at the shallowest depth make the lookup ambiguous.
struct MemberLookup {
    std::vector<const RecordMemberDecl*> members;
    std::vector<std::shared_ptr<const RecordDecl>> owners;
    bool ambiguous{};
    [[nodiscard]] const RecordMemberDecl* member() const {
        return ambiguous || members.empty() ? nullptr : members.back();
    }
};
MemberLookup find_record_member(const Program& program, const RecordDecl& record,
                                const MemberName& name);
// The embedded members leading from the record `outer` to an embedded member
// of type `inner` (qualifiers aside) at the shallowest depth that has one.
MemberLookup find_embedded_type(const Program& program, const TypePtr& outer,
                                const TypePtr& inner);
// The record that holds the member `lookup` found from an object of type
// `owner`, qualified by the owner and by each embedded member on the way.
TypePtr member_lookup_owner(const TypePtr& owner, const MemberLookup& lookup);
TypePtr member_storage_type(const Program& program, const TypePtr& type,
                            std::optional<ByteOrder> order);
std::optional<ByteOrder> record_byte_order(const RecordDecl& record, const TypePtr& view);
// A pointer conversion between a record and a type embedded in it: `path`
// leads from the outer record to the embedded member, and `downward` marks
// the explicit conversion from the embedded type back to the outer record.
struct EmbeddedConversion {
    MemberLookup path;
    bool downward{};
};
std::optional<EmbeddedConversion> embedded_pointer_conversion(const Program& program,
    const TypePtr& source, const TypePtr& destination, bool explicit_cast);
// Null when the destination pointee keeps the qualifiers the conversion
// yields: the source pointee's and, upward, those of each embedded member.
const char* embedded_conversion_qualifier_error(const EmbeddedConversion& conversion,
    const TypePtr& source, const TypePtr& destination);

std::string encode_link_name(std::string_view qualified_name, bool label = false,
                             std::string_view mangling_name = "default");
std::optional<std::string> decode_string_literal(std::string_view text);
std::optional<std::uint32_t> decode_character_literal(std::string_view text);

} // namespace cross
