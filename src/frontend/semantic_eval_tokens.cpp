// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/uint128.hpp"
#include "common/utf8.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/lexer.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

std::shared_ptr<const SyntaxContext> Evaluator::literal_context(const Expr& expression) {
    const auto source = expression.rare->translation_context ? expression.rare->translation_context
        : current_function_ ? current_function_->translation_context : nullptr;
    if (!source) return macro_context_;
    auto& cached = construction_contexts_[source.get()];
    if (!cached) {
        auto context = std::make_shared<SyntaxContext>(*source);
        context->kind = SyntaxContext::Kind::DefinitionSite;
        if (current_function_) context->definition = current_function_->location;
        context->expansion = macro_context_->expansion;
        context->invocation = macro_context_->invocation;
        cached = std::move(context);
    }
    if (!charge_input_context(cached, expression.location)) return {};
    return cached;
}

bool Evaluator::charge_input_context(const std::shared_ptr<const SyntaxContext>& context, SourceLocation location) {
    if (work_) work_->reads.repeatable = false;
    if (!context || !charged_contexts_.insert(context).second) return true;
    auto size = syntax_context_storage(*context);
    if (context->parse_environment &&
        !charged_environments_.insert(context->parse_environment).second)
        size -= syntax_environment_storage(*context->parse_environment);
    if (size > program_.evaluation_limits.bytes) {
        fail_resource(location, byte_limit_note, "translation-time syntax context byte budget exceeded");
        return false;
    }
    return charge_meta_bytes(static_cast<std::size_t>(size), location);
}

bool Evaluator::contains_tokens(const TypePtr& type) {
    return type && (type->kind == Type::Kind::Tokens ||
        type->kind == Type::Kind::SyntaxMatch ||
        type->kind == Type::Kind::Syntax ||
        type->kind == Type::Kind::Span ||
        type->kind == Type::Kind::Context ||
        type->kind == Type::Kind::TypeValue ||
        contains_tokens(type->pointee) || contains_tokens(type->element) ||
        (type->function && (contains_tokens(type->function->result) ||
            std::any_of(type->function->parameters.begin(), type->function->parameters.end(),
                [](const ParameterDecl& parameter) { return contains_tokens(parameter.type); }))));
}

std::optional<EvalValue> Evaluator::token_value(TokenSequence tokens, SourceLocation location,
                                    bool require_balanced) {
    // Explicit public-token projection may expose a lone delimiter for
    // later composition. Charge traversal/depth without making that value
    // a complete token tree; string parsing and tree indexing require one.
    if (!visit_token_trees(tokens, location, [](TokenTreeRange) { return true; },
                          require_balanced))
        return std::nullopt;
    EvalValue result{UInt128{}, tokens_type()};
    result.edit().tokens = std::make_shared<const TokenSequence>(std::move(tokens));
    return result;
}

std::optional<EvalValue> Evaluator::meta_count_value(std::size_t count,
    SourceLocation location, std::string_view operation) {
    const UInt128 value{count};
    if (!fits_unsigned(value, program_.address_bits)) {
        fail(location, std::string(operation) + " count exceeds target uptr capacity");
        return std::nullopt;
    }
    return EvalValue{value, builtin_type(BuiltinType::Uptr)};
}

std::optional<EvalValue> Evaluator::span_value(SyntaxSpan span, SourceLocation location) {
    if (!span.first.valid() || !span.last.valid()) {
        fail(location, "syntax span has no retained source location");
        return std::nullopt;
    }
    if (!charge_meta_bytes(syntax_span_storage_bytes, location)) return std::nullopt;
    EvalValue value{UInt128{}, span_type()};
    value.edit().syntax_span = std::move(span);
    return value;
}

std::optional<EvalValue> Evaluator::context_value(std::shared_ptr<const SyntaxContext> context,
                                     SourceLocation location) {
    if (!context) {
        fail(location, "syntax value has no retained lookup context");
        return std::nullopt;
    }
    if (!charge_meta_bytes(syntax_context_handle_storage_bytes, location))
        return std::nullopt;
    EvalValue value{UInt128{}, context_type()};
    value.edit().syntax_context = std::move(context);
    return value;
}

template<class Complete>
bool Evaluator::visit_token_trees(const TokenSequence& tokens, SourceLocation location, Complete&& complete,
                       bool require_balanced) {
    const auto error = scan_token_trees(tokens, program_.evaluation_limits.depth,
        require_balanced ? TokenTreeBalance::Required : TokenTreeBalance::Fragments,
        {[&](std::size_t) { return step(location); },
         // Preserve logical high-water accounting, independently of the
         // host vector's capacity or the typed stack element's sizeof.
         [&] { return charge_meta_bytes(16, location); },
         [&](TokenTreeRange range) { return complete(range); }});
    if (error == TokenTreeScanError::DepthLimit)
        fail_resource(location, depth_limit_note, "translation-time token-tree nesting depth exceeded");
    else if (error == TokenTreeScanError::UnmatchedDelimiter ||
             error == TokenTreeScanError::UnterminatedGroup)
        fail(location, "token sequence requires balanced token groups");
    return error == TokenTreeScanError::None;
}

std::optional<std::vector<std::pair<std::size_t, std::size_t>>>
Evaluator::token_trees(const TokenSequence& tokens, SourceLocation location) {
    std::vector<std::pair<std::size_t, std::size_t>> trees;
    if (!visit_token_trees(tokens, location, [&](TokenTreeRange range) {
        if (!charge_meta_bytes(16, location)) return false;
        trees.emplace_back(range.begin, range.end);
        return true;
    })) return std::nullopt;
    return trees;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::inspect_token_async(const Expr& expression) {
    const auto& name = expression.left->text;
    const auto count = name == "$::meta::is_kind" ? 2U : 1U;
    if (expression.arguments.size() != count) {
        fail(expression.location, name + " has an invalid argument count");
        co_return std::nullopt;
    }
    auto value = (co_await this->expression_async(*expression.arguments[0]));
    if (!value || !value->extra().tokens) {
        fail(expression.location, name + " requires $::meta::tokens");
        co_return std::nullopt;
    }
    std::optional<TokenTreeRange> one;
    bool multiple{};
    if (!visit_token_trees(*value->extra().tokens, expression.location, [&](TokenTreeRange range) {
        if (one) multiple = true;
        else one = range;
        return true;
    })) co_return std::nullopt;
    if (!one || multiple) {
        fail(expression.location, name + " requires exactly one token-tree element");
        co_return std::nullopt;
    }
    const auto& first = (*value->extra().tokens)[one->begin];
    const bool group = one->delimiter != TokenDelimiter::None;
    if (name == "$::meta::is_kind") {
        auto kind = (co_await this->expression_async(*expression.arguments[1]));
        const auto text = co_await text_async(kind, expression.location, name + " requires a translation-time kind string");
        if (!text) co_return std::nullopt;
        const std::string_view written = *text;
        bool matches{};
        if (written == "group") matches = group;
        else {
            const auto found = meta_lexical_kind(written);
            if (!found) {
                fail(expression.location, "unknown token-tree kind '" + std::string(written) + "'");
                co_return std::nullopt;
            }
            matches = !group && first.kind == *found;
        }
        co_return EvalValue{UInt128{matches}, builtin_type(BuiltinType::Bool)};
    }
    if (name == "$::meta::span") {
        if (first.kind == TokenKind::StructuredSplice && first.splice)
            co_return span_value(first.splice->span, expression.location);
        co_return span_value({first.origin.span, (*value->extra().tokens)[one->end - 1].origin.last_span()},
                          expression.location);
    }
    if (name == "$::meta::spelling") {
        if (group || first.kind == TokenKind::StructuredSplice) {
            fail(expression.location, "$::meta::spelling requires a lexical leaf, not a group or splice");
            co_return std::nullopt;
        }
        if (first.text.size() > program_.evaluation_limits.bytes ||
            !fits_unsigned(UInt128{first.text.size()}, program_.address_bits)) {
            fail_resource(expression.location, byte_limit_note, "token spelling exceeds target uptr or byte capacity");
            co_return std::nullopt;
        }
        if (!step(expression.location, first.text.size()) ||
            !charge_meta_bytes(first.text.size(), expression.location)) co_return std::nullopt;
        EvalValue result{UInt128{}, bytes_type()};
        result.edit().bytes = std::make_shared<const std::string>(first.text);
        result.edit().byte_length = first.text.size();
        co_return result;
    }
    if (!group) {
        fail(expression.location, name + " requires a balanced group");
        co_return std::nullopt;
    }
    if (name == "$::meta::children") {
        TokenSequence result;
        const TokenSequence children(value->extra().tokens->begin() + static_cast<std::ptrdiff_t>(one->begin + 1),
                                     value->extra().tokens->begin() + static_cast<std::ptrdiff_t>(one->end - 1));
        if (!append_tokens(result, children, expression.location)) co_return std::nullopt;
        co_return token_value(std::move(result), expression.location, true);
    }
    std::string_view delimiter;
    switch (one->delimiter) {
    case TokenDelimiter::Parenthesis: delimiter = "()"; break;
    case TokenDelimiter::Bracket: delimiter = "[]"; break;
    case TokenDelimiter::Brace: delimiter = "{}"; break;
    case TokenDelimiter::Attribute: delimiter = "[[]]"; break;
    case TokenDelimiter::None: break;
    }
    if (!charge_meta_bytes(delimiter.size() + 1, expression.location)) co_return std::nullopt;
    auto text = std::make_shared<std::string>(delimiter);
    text->push_back('\0');
    co_return EvalValue{UInt128{}, pointer_type(builtin_type(BuiltinType::U8, true)), std::move(text)};
}

EvaluationTask<std::optional<EvalValue>> Evaluator::construct_tokens_async(const Expr& expression) {
    const auto& name = expression.left->text;
    const bool group = name == "$::meta::group";
    if (!procedural_ || (expression.arguments.size() != 2 && expression.arguments.size() != 3)) {
        fail(expression.location, name + " requires two arguments and an optional source span");
        co_return std::nullopt;
    }
    auto selector = (co_await this->expression_async(*expression.arguments[0]));
    auto contents = (co_await this->expression_async(*expression.arguments[1]));
    const auto selected = co_await text_async(contents ? selector : std::nullopt, expression.location,
        name + " requires a translation-time selector string and contents");
    if (!selected) co_return std::nullopt;
    const std::string_view written = *selected;
    const auto invocation = token_origin(macro_context_->invocation);
    SyntaxSpan span{invocation.span, invocation.last_span()};
    if (expression.arguments.size() == 3) {
        auto supplied = (co_await this->expression_async(*expression.arguments[2]));
        if (!supplied || !supplied->extra().syntax_span) {
            fail(expression.arguments[2]->location, name + " requires a source span as its third argument");
            co_return std::nullopt;
        }
        span = *supplied->extra().syntax_span;
    }
    if (!group) {
        const auto kind = meta_lexical_kind(written);
        if (!kind || *kind == TokenKind::StructuredSplice) {
            fail(expression.arguments[0]->location, "$::meta::token requires a lexical leaf kind");
            co_return std::nullopt;
        }
        const auto text = co_await text_async(contents, expression.arguments[1]->location,
            "$::meta::token text must be a translation-time string or bytes");
        if (!text) co_return std::nullopt;
        auto result = parse_tokens(*text, expression.arguments[1]->location, expression, name);
        if (!result) co_return std::nullopt;
        if (result->size() != 1 || result->front().kind != *kind || result->front().text != *text) {
            fail(expression.arguments[1]->location,
                 "$::meta::token text must spell exactly one leaf of the requested kind, without trivia");
            co_return std::nullopt;
        }
        if (*kind == TokenKind::Punctuator &&
            (text == "(" || text == ")" || text == "[" || text == "]" ||
             text == "{" || text == "}" || text == "[[" || text == "]]")) {
            fail(expression.arguments[1]->location, "$::meta::token cannot construct group delimiters");
            co_return std::nullopt;
        }
        result->front().origin.span = span.first;
        result->front().origin.span_end = span.last;
        co_return token_value(std::move(*result), expression.location, true);
    }
    if (written != "()" && written != "[]" && written != "{}" && written != "[[]]") {
        fail(expression.arguments[0]->location, "$::meta::group requires one of (), [], {}, or [[]]");
        co_return std::nullopt;
    }
    if (!contents->extra().tokens) {
        fail(expression.arguments[1]->location, "$::meta::group contents must be tokens");
        co_return std::nullopt;
    }
    if (!visit_token_trees(*contents->extra().tokens, expression.location, [](TokenTreeRange) { return true; }))
        co_return std::nullopt;
    const auto context = literal_context(expression);
    if (!context) co_return std::nullopt;
    MetaToken open, close;
    open.kind = close.kind = TokenKind::Punctuator;
    open.text = written.substr(0, written.size() / 2);
    close.text = written.substr(written.size() / 2);
    open.origin = close.origin = {span.first, {}, context, {}, 0, {}};
    open.origin.span_end = close.origin.span_end = span.last;
    TokenSequence result;
    if (!append_tokens(result, {open}, expression.location) ||
        !append_tokens(result, *contents->extra().tokens, expression.location) ||
        !append_tokens(result, {close}, expression.location)) co_return std::nullopt;
    co_return token_value(std::move(result), expression.location, true);
}

bool Evaluator::append_tokens(TokenSequence& result, const TokenSequence& part, SourceLocation location) {
    // Charge materialized output, including intermediate copies, so a
    // bounded loop cannot grow token storage exponentially without limit.
    const auto budget = static_cast<std::size_t>(program_.evaluation_limits.bytes);
    // Logical metadata charge, not sizeof(MetaToken): resource decisions
    // must not depend on the host C++ library's string/pointer layout.
    for (const auto& token : part) {
        const auto metadata_cost = meta_token_storage_bytes + origin_binding_storage(token.origin);
        if (token.text.size() > budget - token_bytes_ ||
            metadata_cost > budget - token_bytes_ - token.text.size()) {
            fail_resource(location, byte_limit_note, "translation-time token construction budget exceeded " +
                std::to_string(budget) + " bytes");
            return false;
        }
        const auto memory_budget = static_cast<std::size_t>(program_.evaluation_limits.memory);
        if (token.text.size() + metadata_cost >
            memory_budget - meta_bytes_ - token_bytes_) {
            fail_resource(location, memory_limit_note, "translation-time meta memory budget exceeded " +
                std::to_string(memory_budget) + " bytes");
            return false;
        }
        token_bytes_ += token.text.size() + metadata_cost;
    }
    result.insert(result.end(), part.begin(), part.end());
    return true;
}

bool Evaluator::charge_meta_bytes(std::size_t size, SourceLocation location) {
    const auto budget = static_cast<std::size_t>(program_.evaluation_limits.memory);
    if (meta_bytes_ > budget - token_bytes_ ||
        size > budget - token_bytes_ - meta_bytes_) {
        fail_resource(location, memory_limit_note, "translation-time meta memory budget exceeded " +
            std::to_string(budget) + " bytes");
        return false;
    }
    meta_bytes_ += size;
    return true;
}

std::optional<TokenSequence> Evaluator::parse_tokens(std::string_view text, SourceLocation location,
                                        const Expr& construction,
                                        std::string_view operation) {
    // Lex at the string boundary without retaining pointers into this
    // temporary source. Diagnostics belong to the actual macro expression.
    // Even whitespace/comments require scanning, and the temporary source
    // owns a copy. Charge both before invoking the lexer.
    if (text.size() > program_.evaluation_limits.bytes ||
        !fits_unsigned(UInt128{text.size()}, program_.address_bits)) {
        fail_resource(location, byte_limit_note, std::string(operation) + " input exceeds target uptr or byte capacity");
        return std::nullopt;
    }
    if (!step(location, text.size()) || !charge_meta_bytes(text.size(), location))
        return std::nullopt;
    if (text.find('\0') != std::string_view::npos) {
        fail(location, std::string(operation) + " string contains a zero byte");
        return std::nullopt;
    }
    // The byte overload is exact-length UTF-8, not a C string or a stream.
    // Apply the same validity rule to both overloads, including trivia and
    // literal contents that the lexical scanner otherwise treats opaquely.
    if (invalid_utf8_offset(text) != std::string_view::npos) {
        fail(location, std::string(operation) + " input is not valid UTF-8");
        return std::nullopt;
    }
    SourceFile source("<meta::parse>", std::string(text));
    std::ostringstream output;
    Diagnostics diagnostics(output);
    const auto tokens = Lexer(source, diagnostics).lex();
    if (diagnostics.errors() != 0) {
        fail(location, std::string(operation) + " could not tokenize its string");
        return std::nullopt;
    }
    TokenSequence result;
    // An item can inspect lexical tokens without expanding them. In
    // the absence of an invocation their source is the parse expression.
    const auto origin = token_origin(procedural_ ? macro_context_->invocation : construction.location);
    const auto context = procedural_ ? literal_context(construction) : construction.rare->translation_context;
    if (procedural_ && !context) return std::nullopt;
    for (const auto& token : tokens) {
        if (token.kind == TokenKind::End) break;
        MetaToken value(token);
        value.origin = {origin.span, {}, context, {}, 0, {}};
        value.origin.span_end = origin.last_span();
        // The construction site's block-scope typedefs and tags bind names
        // as they do in a quote there.
        if (value.kind == TokenKind::Identifier && !construction.rare->quote_fragments.empty()) {
            const bool tag = !result.empty() && (result.back().text == "struct" ||
                result.back().text == "union" || result.back().text == "enum");
            for (const auto& bound : construction.rare->quote_fragments.front()) {
                if (bound.text != value.text) continue;
                if (tag && bound.origin.tag_binding) value.origin.tag_binding = bound.origin.tag_binding;
                else if (!tag && bound.origin.alias_binding)
                    value.origin.alias_binding = bound.origin.alias_binding;
            }
        }
        if (!append_tokens(result, {value}, location)) return std::nullopt;
    }
    return result;
}

std::optional<TokenSequence> evaluate_procedural_body(
    const FunctionDecl& macro, const TokenSequence& input, unsigned address_bits,
    const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::shared_ptr<const SyntaxContext> macro_context, Diagnostics& diagnostics,
    EvaluationLimits limits, EvaluationLayout layout, const SyntaxParseCallback& parse,
    std::shared_ptr<const SyntaxContext> call_context, Program* declarations) {
    return evaluate_procedural_body_async(macro, input, address_bits,
        size_of, align_of, std::move(macro_context), diagnostics, limits, layout, parse,
        std::move(call_context), declarations).run();
}

ContinuationTask<std::optional<TokenSequence>> evaluate_procedural_body_async(
    const FunctionDecl& macro, TokenSequence input, unsigned address_bits,
    LayoutQuery size_of, LayoutQuery align_of,
    std::shared_ptr<const SyntaxContext> macro_context, Diagnostics& diagnostics,
    EvaluationLimits limits, EvaluationLayout layout, SyntaxParseCallback parse,
    std::shared_ptr<const SyntaxContext> call_context, Program* declarations) {
    Program empty;
    Program& context = declarations ? *declarations : empty;
    context.address_bits = address_bits;
    context.evaluation_limits = limits;
    context.evaluation_layout = layout;
    const auto invocation = macro_context->invocation;
    Evaluator evaluator(context, diagnostics, &macro, macro.source_namespace,
                        &size_of, &align_of, nullptr, std::move(macro_context), parse,
                        std::move(call_context));
    if (!evaluator.charge_input_tokens(input, invocation)) {
        evaluator.diagnose(invocation);
        co_return std::nullopt;
    }
    EvalValue argument{UInt128{}, tokens_type()};
    argument.edit().tokens = std::make_shared<const TokenSequence>(std::move(input));
    const auto result = co_await evaluator.call_values_async(macro, {argument}, invocation);
    if (!result || !result->extra().tokens) {
        evaluator.diagnose(invocation);
        co_return std::nullopt;
    }
    co_return *result->extra().tokens;
}

std::optional<TokenSequence> evaluate_syntax_body(
    const FunctionDecl& function, std::shared_ptr<const SyntaxMatchValue> input,
    unsigned address_bits, const LayoutQuery& size_of, const LayoutQuery& align_of,
    std::shared_ptr<const SyntaxContext> macro_context, Diagnostics& diagnostics,
    EvaluationLimits limits, EvaluationLayout layout, const SyntaxParseCallback& parse,
    std::shared_ptr<const SyntaxContext> call_context, Program* declarations) {
    return evaluate_syntax_body_async(function, std::move(input), address_bits,
        size_of, align_of, std::move(macro_context), diagnostics, limits, layout, parse,
        std::move(call_context), declarations).run();
}

ContinuationTask<std::optional<TokenSequence>> evaluate_syntax_body_async(
    const FunctionDecl& function, std::shared_ptr<const SyntaxMatchValue> input,
    unsigned address_bits, LayoutQuery size_of, LayoutQuery align_of,
    std::shared_ptr<const SyntaxContext> macro_context, Diagnostics& diagnostics,
    EvaluationLimits limits, EvaluationLayout layout, SyntaxParseCallback parse,
    std::shared_ptr<const SyntaxContext> call_context, Program* declarations) {
    Program empty;
    Program& context = declarations ? *declarations : empty;
    context.address_bits = address_bits;
    context.evaluation_limits = limits;
    context.evaluation_layout = layout;
    const auto invocation = macro_context->invocation;
    Evaluator evaluator(context, diagnostics, &function, function.source_namespace,
                        &size_of, &align_of, nullptr, std::move(macro_context), parse,
                        std::move(call_context));
    if (!input || !evaluator.charge_input_match(*input, invocation)) {
        evaluator.diagnose(invocation);
        co_return std::nullopt;
    }
    EvalValue argument{UInt128{}, syntax_match_type()};
    argument.edit().syntax_match = std::move(input);
    const auto result = co_await evaluator.call_values_async(function, {argument}, invocation);
    if (!result || !result->extra().tokens) {
        evaluator.diagnose(invocation);
        co_return std::nullopt;
    }
    co_return *result->extra().tokens;
}

} // namespace cross
