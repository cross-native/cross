// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/source.hpp"
#include "common/rare.hpp"
#include "frontend/nominal.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace cross {

struct SyntaxNode;
struct PreparedSyntaxFragment;

enum class TokenKind {
    End, Identifier, BuiltinName, Integer, Floating, String, Character,
    Punctuator, StructuredSplice, PreparedFragment, Invalid,
};

// A grammar may consume the two characters of a lexical >> separately.
// Preserve their common source identity so a complete projection can recover
// the original token, while either terminal remains inspectable on its own.
struct SplitTokenSource {
    TokenKind kind;
    std::string spelling;
};

struct Token {
    TokenKind kind{TokenKind::Invalid};
    std::string_view text;
    SourceLocation location;
    std::shared_ptr<const SyntaxNode> splice;
    std::shared_ptr<const PreparedSyntaxFragment> prepared;
    struct Details {
        ValueBinding value_binding;
        std::shared_ptr<const std::string> value_spelling;
        std::shared_ptr<const FragmentNamespaceLookup> fragment_lookup;
        std::shared_ptr<const TagBinding> tag_binding;
        std::shared_ptr<const AliasBinding> alias_binding;
        LabelBinding label_binding;
        std::shared_ptr<const SplitTokenSource> split_source;
        std::size_t split_offset{};
    };
    Rare<Details> details;

    Token() = default;
    Token(TokenKind token_kind, std::string_view token_text, SourceLocation token_location)
        : kind(token_kind), text(token_text), location(token_location) {}

    [[nodiscard]] bool is(std::string_view spelling) const { return text == spelling; }
};

inline std::string identifier_binding_name(const Token& token) {
    const auto origin = token_origin(token.location);
    return origin.fresh ? fresh_identifier_name(*origin.fresh)
                        : std::string(token.text);
}

// Translation-time token values own spelling but retain structured provenance.
// Copying a token value never reparses it or changes its lexical identity.
struct MetaToken {
    TokenKind kind{TokenKind::Invalid};
    std::string text;
    TokenOrigin origin;
    std::shared_ptr<const SyntaxNode> splice;
    std::shared_ptr<const SplitTokenSource> split_source;
    std::size_t split_offset{};

    MetaToken() = default;
    explicit MetaToken(const Token& token)
        : kind(token.kind), text(token.text), origin(token_origin(token.location)),
          splice(token.splice), split_source(token.details->split_source), split_offset(token.details->split_offset) {
        if (token.details->value_binding.kind != ValueBinding::Kind::Unknown)
            origin.value_binding = token.details->value_binding;
        if (token.details->value_spelling) origin.value_spelling = token.details->value_spelling;
        if (token.details->fragment_lookup) origin.fragment_lookup = token.details->fragment_lookup;
        if (token.details->tag_binding) origin.tag_binding = token.details->tag_binding;
        if (token.details->alias_binding) origin.alias_binding = token.details->alias_binding;
        if (token.details->label_binding.kind != LabelBinding::Kind::Unknown || token.details->label_binding.scope)
            origin.label_binding = token.details->label_binding;
    }
};

using TokenSequence = std::vector<MetaToken>;

// Logical resource accounting includes the optional owned-splice handle and
// the lookup-policy word, parsed value-name/declaration and namespace-lookup
// handles, tag/enumerator declaration ancestry and optional span end anchor,
// independently of the host C++ object layout.
inline constexpr std::uint64_t meta_token_storage_bytes = 452;

inline std::uint64_t token_binding_storage(const Token& token) {
    const auto origin = token_origin(token.location);
    return tag_binding_storage(token.details->tag_binding ? token.details->tag_binding : origin.tag_binding) +
           tag_binding_storage(origin.tag_declaration_source) +
           alias_binding_storage(token.details->alias_binding ? token.details->alias_binding : origin.alias_binding) +
           function_label_storage(token.details->label_binding.scope ? token.details->label_binding.scope
                                                           : origin.label_binding.scope) +
           value_binding_storage(token.details->value_binding.kind != ValueBinding::Kind::Unknown
               ? token.details->value_binding : origin.value_binding,
               token.details->value_spelling ? token.details->value_spelling : origin.value_spelling) +
           (origin.declaration_source ? 96 + value_binding_storage(*origin.declaration_source, {}) : 0) +
           fragment_lookup_storage(token.details->fragment_lookup ? token.details->fragment_lookup : origin.fragment_lookup) +
           (origin.deferred_parameter_region ? 80 : 0);
}

} // namespace cross
