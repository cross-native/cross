// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "common/floating_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

struct EvalValue;

struct EvalBuffer {
    std::string data;
    // Each bit records initialized object representation; full-byte stores
    // set 0xff, while bit-field writes mark only the addressed field bits.
    std::vector<std::uint8_t> assigned;
    // Zero means raw byte storage; scalar tags record acquired leaf types.
    // 0xff retains aggregate-only storage such as padding or copied unions.
    std::vector<std::uint8_t> effective_type;
    struct TypedObject {
        std::size_t offset{};
        std::size_t length{};
        TypePtr type;
    };
    // Whole-record stores additionally retain nominal aggregate identity;
    // leaf tags alone cannot distinguish two records with identical fields.
    std::vector<TypedObject> typed_objects;
    // Active alternatives, ordered by the offset of the union object.
    std::vector<EvaluationUnionMember> active_members;
    struct PointerObject {
        std::size_t offset{};
        std::size_t length{};
        // Pointer and code-label representations are retained as typed values.
        std::shared_ptr<const EvalValue> value;
        // A self-referential object must not create an ownership cycle.
        std::weak_ptr<EvalBuffer> backing;
        bool has_backing{};
    };
    std::vector<PointerObject> pointers;
    bool alive{true};
    bool frozen{};
};

struct EvalMetaPointer {
    std::shared_ptr<const std::string> immutable;
    std::shared_ptr<EvalBuffer> mutable_buffer;
    std::size_t view_offset{};
    std::size_t view_length{};
    std::size_t position{};
    // A projected packed member can be accessed at its declared placement
    // alignment; changing pointee type drops this lvalue privilege.
    std::optional<std::size_t> access_alignment;
    // Access through a union member may reinterpret another active member's
    // representation; ordinary pointer casts do not inherit this permission.
    bool union_member_view{};
    std::vector<EvaluationUnionMember> union_path;
    // A pointer made with & must read an active alternative at each of
    // these projections. Later member accesses can still name a union.
    std::size_t indirect_unions{};
    // Mutability of the designated storage survives changes of pointer type.
    struct Range { std::size_t begin{}, end{}; };
    Range read_only_storage;
    void protect_view() {
        const auto end = view_offset + view_length;
        if (read_only_storage.begin > view_offset || read_only_storage.end < end)
            read_only_storage = {view_offset, end};
    }
    // The constant object whose value the backing holds: the pointer stays
    // that object's relocatable address.
    const ObjectDecl* constant_object{};
    struct BitField {
        unsigned width{};
        unsigned offset{};
        std::size_t bytes{}; // That hold the field.
        TypePtr owner;
        std::size_t owner_offset{};
    };
    std::optional<BitField> bit_field;
};

// The call a [[checker]] function inspects: what $::meta::call operations
// report. Argument types are value types, before parameter conversion or
// variadic promotion.
struct CallSiteValue {
    SourceLocation location;
    std::vector<TypePtr> argument_types;
    std::vector<SourceLocation> argument_locations;
    // The bytes of a string-literal argument, with its terminating zero.
    std::vector<std::optional<std::string>> argument_strings;
    std::vector<std::shared_ptr<const EvalValue>> constants;
    std::vector<std::shared_ptr<const FreshIdentifier>> bindings;
    std::vector<TypePtr> parameter_types;
    // Whether the callee takes unnamed arguments.
    bool variadic{};
    // The callee's canonical ABI.
    std::string abi;
};

struct EvalValueExtra {
    std::shared_ptr<const std::string> string{};
    std::shared_ptr<const StringLiteralStorage> literal;
    std::shared_ptr<const FunctionScopeIdentity> literal_scope;
    std::size_t offset{};
    std::optional<AddressConstant> address;
    // Target representation for this typed address's null value. Opaque meta
    // pointers use backing identity instead; zero is only the no-resolver fallback.
    UInt128 null_address{};
    // A code location is symbolic, never a fabricated target address.
    std::shared_ptr<const LabelAddressConstant> label_address;
    // A named function has not yet acquired its contextual pointer ABI.
    // Binding it to a typed cell/parameter/result consumes this distinction.
    bool function_designator{};
    // The entry selected by a designator conversion, independent of later casts.
    TypePtr entry_interface;
    // Immutable token storage is distinct from both strings and integers.
    std::shared_ptr<const TokenSequence> tokens;
    std::shared_ptr<const SyntaxMatchValue> syntax_match;
    std::shared_ptr<const SyntaxNode> syntax_node;
    std::optional<SyntaxSpan> syntax_span;
    std::shared_ptr<const SyntaxContext> syntax_context;
    // A `$::meta::type` value.
    TypePtr reflected;
    // A `$::meta::call` value.
    std::shared_ptr<const CallSiteValue> call_site;
    std::shared_ptr<const std::string> bytes;
    std::size_t byte_offset{};
    std::size_t byte_length{};
    // Mutable buffers are shared handles. Copying an EvalValue preserves
    // aliasing; freeze invalidates all copies through this shared state.
    std::shared_ptr<EvalBuffer> buffer;
    // Non-scalar values own a snapshot, rather than aliasing the lvalue
    // from which they were read. Local lvalues keep their own storage cell.
    std::shared_ptr<EvalBuffer> object;
    std::optional<EvalMetaPointer> meta_pointer;
};

struct EvalValue {
    UInt128 integer{};
    TypePtr type;
    std::optional<floating::Value> floating;

    // Integer and floating values travel through the evaluator inline.
    // Only the other value kinds carry storage, provenance or meta handles.
    const EvalValueExtra& extra() const {
        static const EvalValueExtra empty;
        return extra_ ? *extra_ : empty;
    }
    EvalValueExtra& edit() {
        if (!extra_) extra_ = std::make_unique<EvalValueExtra>();
        return *extra_;
    }

    EvalValue(const EvalValue& other)
        : integer(other.integer), type(other.type), floating(other.floating),
          extra_(other.extra_ ? std::make_unique<EvalValueExtra>(*other.extra_) : nullptr) {}
    EvalValue(EvalValue&&) noexcept = default;
    EvalValue& operator=(const EvalValue& other) { return *this = EvalValue(other); }
    EvalValue& operator=(EvalValue&&) noexcept = default;

    EvalValue() = default;
    EvalValue(UInt128 integer_value, TypePtr value_type)
        : integer(integer_value), type(std::move(value_type)) {}
    EvalValue(UInt128 integer_value, TypePtr value_type,
              std::shared_ptr<const std::string> string_value, std::size_t string_offset = 0)
        : EvalValue(integer_value, std::move(value_type)) {
        auto& data = edit();
        data.string = std::move(string_value);
        data.offset = string_offset;
    }
    EvalValue(floating::Value floating_value, TypePtr value_type)
        : type(std::move(value_type)), floating(floating_value) {}

    [[nodiscard]] bool integer_scalar() const {
        return !extra_ && !floating && is_integer(type);
    }
    [[nodiscard]] bool pointer() const {
        return (extra_ && (extra_->string || extra_->address || extra_->meta_pointer)) ||
            (type && type->kind == Type::Kind::Pointer);
    }
    [[nodiscard]] bool truthy() const {
        if (extra_) {
            if (extra_->meta_pointer || extra_->string) return true;
            if (extra_->address) return extra_->address->kind != AddressConstant::Kind::Absolute ||
                extra_->address->absolute != extra_->null_address;
        }
        return floating ? floating::nonzero(*floating) : integer != UInt128{};
    }

private:
    std::unique_ptr<EvalValueExtra> extra_;
};

struct EvaluationConstantValues {
    std::map<std::pair<const StringLiteralStorage*, const FunctionScopeIdentity*>, const ObjectDecl*> strings;
    struct Work {
        ExpansionConstantReads reads;
        // Whether nested objects were already paid for in this publication.
        std::unordered_map<const ObjectDecl*, bool> warm;
        // Source validation is paid for on the first call in an evaluator.
        std::unordered_map<const FunctionDecl*, bool> calls;
        std::uint64_t steps{};
        std::size_t memory{};
        unsigned peak_depth{};
    };
    struct Value {
        EvalValue value;
        // The evaluation phase that last used the value.
        std::uint64_t phase{};
        // A value of literals alone, which outlives its phase.
        bool literal{};
        std::unique_ptr<Work> work{};
    };
    // Only names that some saved computation observed need a revision.
    std::unordered_map<std::string, std::uint64_t> revisions;
    // Only values whose pointers are relocatable. Literals survive a change
    // of phase; expansion computations can survive an unrelated publication.
    std::unordered_map<const ObjectDecl*, Value> values;
    std::uint64_t phase{};
    // The objects whose initializers some evaluator is evaluating.
    std::unordered_set<const ObjectDecl*> active;
};

} // namespace cross
