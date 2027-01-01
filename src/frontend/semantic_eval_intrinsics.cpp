// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/source_type_query.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

// The contents of a string or `$::meta::bytes`, or an error saying `message`.
// A literal contributes all of its bytes, whatever pointer leads to it, and
// other storage those up to its first zero.
EvaluationTask<std::optional<std::string>> Evaluator::text_async(const std::optional<EvalValue>& value,
                                                      SourceLocation location, std::string message) {
    const auto reject = [&] {
        fail(location, std::move(message));
        return std::optional<std::string>{};
    };
    if (!value) co_return reject();
    const auto& data = value->extra();
    if (data.bytes) co_return data.bytes->substr(data.byte_offset, data.byte_length);
    const auto literal = [&](const std::string& bytes, std::size_t offset) {
        return offset < bytes.size() ? std::optional(bytes.substr(offset, bytes.size() - offset - 1)) : reject();
    };
    if (data.string) co_return literal(*data.string, data.offset);
    if (!value->type || value->type->kind != Type::Kind::Pointer || !value->type->pointee ||
        value->type->pointee->kind != Type::Kind::Builtin || value->type->pointee->builtin != BuiltinType::U8)
        co_return reject();
    auto pointer = value;
    if (data.address) {
        const auto* object = data.address->object;
        const auto storage = object && object->literal ? string_literal_storage(*object->initializer) : nullptr;
        if (storage) co_return literal(storage->bytes, static_cast<std::size_t>(data.address->addend));
        pointer = co_await constant_pointer_async(*value, location);
    }
    if (!pointer || !pointer->extra().meta_pointer) co_return reject();
    std::string text;
    while (true) {
        const auto byte = co_await read_meta_pointer_async(*pointer, location);
        if (!byte || !step(location)) co_return std::nullopt;
        if (byte->integer == UInt128{}) co_return text;
        text.push_back(static_cast<char>(byte->integer.low));
        pointer = co_await meta_pointer_offset_async(*pointer, EvalValue{UInt128{1}, builtin_type(BuiltinType::Uptr)},
                                                     false, location);
        if (!pointer) co_return std::nullopt;
    }
}

EvaluationTask<std::optional<EvalValue>> Evaluator::file_span_async(const Expr& expression) {
    const auto path = co_await expression_async(*expression.arguments[0]);
    if (!path) co_return std::nullopt;
    const auto text = co_await text_async(path, expression.arguments[0]->location,
                                          "$::meta::span requires a string or bytes path");
    if (!text) co_return std::nullopt;
    // Line 0 names the whole file, which has no column.
    SourceLocation position;
    for (std::size_t index = 1; index <= 2; ++index) {
        const auto& argument = *expression.arguments[index];
        const auto value = co_await expression_async(argument);
        if (!value) co_return std::nullopt;
        const bool whole_file = index == 2 && position.line == 0;
        if (!is_integer(value->type) || integer_negative(value->integer, integer_type(value->type)) ||
            !fits_unsigned(value->integer, std::numeric_limits<unsigned>::digits) ||
            (whole_file && value->integer != UInt128{})) {
            fail(argument.location, index == 1 ? "$::meta::span line must be a source line number or zero"
                                    : whole_file ? "$::meta::span column must be zero without a line"
                                                 : "$::meta::span column must be a source column number or zero");
            co_return std::nullopt;
        }
        (index == 1 ? position.line : position.column) = static_cast<unsigned>(value->integer.low);
    }
    if (!program_.evaluation_sources) {
        fail(expression.location, "source file names are unavailable in this evaluation");
        co_return std::nullopt;
    }
    if (!charge_meta_bytes(text->size(), expression.location)) co_return std::nullopt;
    position.file = program_.evaluation_sources->line_filename(std::string(*text));
    co_return span_value({position, position}, expression.location);
}

// An effect runs only while a file-scope $::eval item is evaluated, never
// in folding or another required evaluation.
EvaluationTask<std::optional<EvalValue>> Evaluator::io_write_async(const Expr& expression) {
    if (!effects_) {
        fail(expression.location, "$::io::write runs only while a file-scope $::eval item is evaluated");
        co_return std::nullopt;
    }
    if (expression.arguments.size() != 2) {
        fail(expression.location, "$::io::write requires an output name and bytes");
        co_return std::nullopt;
    }
    std::string parts[2];
    for (std::size_t at = 0; at < 2; ++at) {
        const auto value = co_await this->expression_async(*expression.arguments[at]);
        if (!value) co_return std::nullopt;
        auto text = co_await text_async(value, expression.arguments[at]->location,
                                        "$::io::write requires a translation-time string or $::meta::bytes");
        if (!text) co_return std::nullopt;
        parts[at] = std::move(*text);
    }
    if (!charge_meta_bytes(parts[1].size(), expression.location)) co_return std::nullopt;
    std::string error = "translation-time output is unavailable";
    if (!program_.evaluation_write || !program_.evaluation_write(parts[0], parts[1], error)) {
        fail(expression.arguments[0]->location, error);
        co_return std::nullopt;
    }
    co_return EvalValue{UInt128{}, builtin_type(BuiltinType::Void)};
}

EvaluationTask<std::optional<EvalValue>> Evaluator::intrinsic_call_expression_async(const Expr& expression) {
    if (const auto issue = source_patch_intrinsic_error(expression, program_, current_function_,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
        fail(issue->location, issue->message);
        co_return std::nullopt;
    }
    if (patch_intrinsic(expression)) {
        fail(expression.location, "$::patch is not permitted during translation-time evaluation");
        co_return std::nullopt;
    }
    if (const auto issue = source_staging_intrinsic_error(expression,
            [&](const Expr& operand) { return expression_type(operand); })) {
        fail(issue->location, issue->message);
        co_return std::nullopt;
    }
    // Keep recursive tree transforms off the much larger scalar/byte
    // intrinsic frame. The token overload of is_kind has its own handler.
    const auto& name = expression.left->text;
    if (control_intrinsic(expression) == ControlIntrinsic::ReturnAddress ||
        control_intrinsic(expression) == ControlIntrinsic::StackAddress ||
        control_intrinsic(expression) == ControlIntrinsic::VariadicStart ||
        control_intrinsic(expression) == ControlIntrinsic::VariadicNext ||
        control_intrinsic(expression) == ControlIntrinsic::VariadicCopy) {
        if (!(co_await validate_control_intrinsic_async(expression))) co_return std::nullopt;
        fail(expression.location, name + " is not permitted during translation-time evaluation");
        co_return std::nullopt;
    }
    if (control_intrinsic(expression) == ControlIntrinsic::Expect) {
        // The expectation is only a frequency hint.
        if (!(co_await validate_control_intrinsic_async(expression))) co_return std::nullopt;
        co_return (co_await this->expression_async(*expression.arguments.front()));
    }
    if (const auto operation = floating_intrinsic(name); operation != FloatingIntrinsic::None) {
        if (const auto issue = source_floating_intrinsic_error(expression,
                [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
            fail(issue->location, issue->message);
            co_return std::nullopt;
        }
        std::vector<EvalValue> operands;
        for (const auto& argument : expression.arguments) {
            auto value = co_await this->expression_async(*argument);
            if (!value) co_return std::nullopt;
            if (!value->floating) {
                fail(argument->location, name + " requires floating operands");
                co_return std::nullopt;
            }
            operands.push_back(std::move(*value));
        }
        const auto& x = *operands.front().floating;
        const auto encoding = program_.evaluation_layout.nan_encoding;
        floating::ExceptionSet raised{};
        auto result =
            operation == FloatingIntrinsic::Sqrt ? floating::square_root(x, encoding, &raised)
            : operation == FloatingIntrinsic::Fabs ? floating::absolute(x)
            : operation == FloatingIntrinsic::Copysign ? floating::copy_sign(x, *operands[1].floating)
            : operation == FloatingIntrinsic::Fmin ? floating::min_num(x, *operands[1].floating, encoding, &raised)
                                                    : floating::max_num(x, *operands[1].floating, encoding, &raised);
        // No result flushes: a square root is never denormal, and the
        // others copy an operand.
        if (!floating_environment_permits(raised, nullptr, expression.location)) co_return std::nullopt;
        co_return EvalValue{result, builtin_type(operands.front().type->builtin)};
    }
    if (memory_intrinsic(name) != MemoryIntrinsic::None)
        co_return co_await memory_intrinsic_async(expression);
    if (const auto operation = bit_intrinsic(name); operation != BitIntrinsic::None) {
        if (const auto issue = source_bit_intrinsic_error(expression,
                [&](const Expr& operand, bool decay) { return expression_type(operand, decay); })) {
            fail(issue->location, issue->message);
            co_return std::nullopt;
        }
        std::vector<EvalValue> operands;
        for (const auto& argument : expression.arguments) {
            auto value = co_await this->expression_async(*argument);
            if (!value || value->pointer() || value->floating) co_return std::nullopt;
            if (!is_integer(value->type) || value->type->builtin == BuiltinType::Bool) {
                fail(argument->location, name + " requires integer operands");
                co_return std::nullopt;
            }
            operands.push_back(std::move(*value));
        }
        const auto bits = integer_type(operands.front().type).bits;
        const auto x = mask_to(operands.front().integer, bits);
        const auto count = [&](unsigned value) {
            return EvalValue{UInt128{value}, builtin_type(BuiltinType::U32)};
        };
        switch (operation) {
        case BitIntrinsic::Clz: co_return count(count_leading_zeros(x, bits));
        case BitIntrinsic::Ctz: co_return count(count_trailing_zeros(x, bits));
        case BitIntrinsic::Popcount: co_return count(population_count(x, bits));
        default: break;
        }
        const auto type = atomic_value_type(operands.front().type);
        if (operation == BitIntrinsic::Bswap) co_return EvalValue{byte_swap(x, bits), type};
        auto amount = rotate_amount(operands[1].integer, integer_type(operands[1].type), bits);
        if (operation == BitIntrinsic::Rotr) amount = (bits - amount) % bits;
        co_return EvalValue{rotate_left(x, amount, bits), type};
    }
    if (atomic_builtin(name) == AtomicBuiltin::IsLockFree) {
        if (!(co_await validate_unevaluated_constraints_async(expression))) co_return std::nullopt;
        const auto type = atomic_query_type(expression,
            [&](const Expr& operand, bool decay) { return expression_type(operand, decay); });
        std::optional<bool> value;
        if (type && program_.evaluation_atomic_is_lock_free)
            value = co_await program_.evaluation_atomic_is_lock_free.async(type);
        if (!value) {
            fail(expression.location, "target capability is unavailable for this atomic query");
            co_return std::nullopt;
        }
        co_return EvalValue{UInt128{*value ? 1U : 0U}, builtin_type(BuiltinType::Bool)};
    }
    if (atomic_builtin(name) != AtomicBuiltin::None && atomic_builtin(name) != AtomicBuiltin::IsLockFree) {
        fail(expression.location, "atomic operations are not permitted during translation-time evaluation");
        co_return std::nullopt;
    }
    if (name == "$::io::write") co_return co_await io_write_async(expression);
    if (name == "$::meta::span" && expression.arguments.size() == 3)
        co_return co_await file_span_async(expression);
    const bool token_kind = name == "$::meta::is_kind" &&
        !expression.arguments.empty() && expression_type(*expression.arguments[0]) &&
        expression_type(*expression.arguments[0])->kind == Type::Kind::Tokens;
    const bool inspect = token_kind || name == "$::meta::spelling" || name == "$::meta::children" ||
                         name == "$::meta::delimiter" || name == "$::meta::span";
    if (!procedural_ && (name.starts_with("$::syntax::") ||
        (name == "$::meta::parse" && (!effects_ || expression.arguments.size() != 1)) ||
        name == "$::meta::call_site" || name == "$::meta::gensym" ||
        name == "$::meta::token" || name == "$::meta::group" ||
        name == "$::meta::tokens" || name == "$::meta::node_span" || name == "$::meta::child_count" ||
        name == "$::meta::child" || (name == "$::meta::is_kind" && !token_kind) || name == "$::meta::is_production" ||
        name == "$::meta::is_extension" || name == "$::meta::replace_child" ||
        name == "$::meta::extension_match" ||
        (!effects_ && (inspect || name == "$::meta::error" || name == "$::meta::warning" || name == "$::meta::note")) ||
        name == "$::meta::type" || name == "$::meta::type_tokens")) {
        fail_context(expression.location);
        co_return std::nullopt;
    }
    if (inspect) co_return co_await inspect_token_async(expression);
    if (reflection_result_type(name)) co_return (co_await reflection_call_async(expression));
    if (call_reflection_result_type(name)) co_return (co_await call_reflection_async(expression));
    if (procedural_ && (name == "$::meta::tokens" ||
        name == "$::meta::node_span" || name == "$::meta::child_count" ||
        name == "$::meta::child" || name == "$::meta::is_kind" ||
        name == "$::meta::is_production" || name == "$::meta::is_extension" ||
        name == "$::meta::replace_child" || name == "$::meta::extension_match"))
        co_return (co_await syntax_node_intrinsic_call_async(expression));
    co_return (co_await other_intrinsic_call_async(expression));
}

EvaluationTask<std::optional<EvalValue>> Evaluator::syntax_node_intrinsic_call_async(const Expr& expression) {
    const auto& name = expression.left->text;
    const auto count = name == "$::meta::tokens" || name == "$::meta::node_span" ||
        name == "$::meta::child_count" || name == "$::meta::extension_match" ? 1U :
        name == "$::meta::replace_child" ? 3U : 2U;
    if (expression.arguments.size() != count) {
        fail(expression.location, name + " requires " + std::to_string(count) + " arguments");
        co_return std::nullopt;
    }
    auto source = (co_await this->expression_async(*expression.arguments[0]));
    if (!source || !source->extra().syntax_node) {
        fail(expression.location, name + " requires a syntax node");
        co_return std::nullopt;
    }
    const auto& node = *source->extra().syntax_node;
    if (name == "$::meta::extension_match") {
        if (node.kind != SyntaxNode::Kind::Extension || !node.definition || !node.match) {
            fail(expression.location, "$::meta::extension_match requires an extension node");
            co_return std::nullopt;
        }
        EvalValue value{UInt128{}, syntax_match_type()};
        value.edit().syntax_match = node.match;
        co_return value;
    }
    if (name == "$::meta::node_span") co_return span_value(node.span, expression.location);
    if (name == "$::meta::tokens") {
        TokenSequence result;
        const auto flattened = syntax_node_tokens(node);
        if (!append_tokens(result, flattened, expression.location)) co_return std::nullopt;
        co_return token_value(std::move(result), expression.location);
    }
    if (name == "$::meta::child_count")
        co_return meta_count_value(node.children.size(), expression.location, name);
    auto argument = (co_await this->expression_async(*expression.arguments[1]));
    if (!argument) co_return std::nullopt;
    if (name == "$::meta::replace_child") {
        if (is_integer(argument->type) &&
            integer_negative(argument->integer, integer_type(argument->type))) {
            fail(expression.location, "syntax child index is out of range");
            co_return std::nullopt;
        }
        if (!is_integer(argument->type) || argument->integer.high != 0 ||
            argument->integer.low > std::numeric_limits<std::size_t>::max()) {
            fail(expression.arguments[1]->location,
                 "$::meta::replace_child requires an integer child index");
            co_return std::nullopt;
        }
        auto replacement = (co_await this->expression_async(*expression.arguments[2]));
        if (!replacement || !replacement->extra().syntax_node) {
            fail(expression.arguments[2]->location,
                 "$::meta::replace_child requires a syntax replacement node");
            co_return std::nullopt;
        }
        std::string error;
        auto limits = program_.evaluation_limits;
        limits.steps = step_limit() - std::min(steps_, step_limit());
        std::uint64_t validation_work{};
        SyntaxTreeValidationError failure{};
        auto replaced = syntax_replace_child(node,
            static_cast<std::size_t>(argument->integer.low),
            replacement->extra().syntax_node, error, limits, &validation_work, &failure);
        steps_ += validation_work;
        if (!replaced) {
            if (failure == SyntaxTreeValidationError::DepthLimit)
                fail_resource(expression.location, depth_limit_note, std::move(error));
            else if (failure == SyntaxTreeValidationError::WorkLimit)
                fail_resource(expression.location, step_limit_note, std::move(error));
            else fail(expression.location, std::move(error));
            co_return std::nullopt;
        }
        const auto memory_remaining = program_.evaluation_limits.memory -
            std::min<std::uint64_t>(program_.evaluation_limits.memory, meta_bytes_ + token_bytes_);
        const auto storage = syntax_node_storage(*replaced,
            std::min(program_.evaluation_limits.bytes, memory_remaining));
        if (storage > program_.evaluation_limits.bytes ||
            storage > std::numeric_limits<std::size_t>::max() ||
            !charge_meta_bytes(static_cast<std::size_t>(storage), expression.location)) {
            if (storage > program_.evaluation_limits.bytes ||
                storage > std::numeric_limits<std::size_t>::max())
                fail_resource(expression.location, byte_limit_note,
                     "public syntax replacement exceeds translation-time storage budget");
            co_return std::nullopt;
        }
        EvalValue value{UInt128{}, syntax_type()};
        value.edit().syntax_node = std::move(replaced);
        co_return value;
    }
    if (name == "$::meta::child") {
        if (!is_integer(argument->type) ||
            integer_negative(argument->integer, integer_type(argument->type)) ||
            argument->integer.high != 0 ||
            argument->integer.low >= node.children.size()) {
            fail(expression.location, "syntax child index is out of range");
            co_return std::nullopt;
        }
        EvalValue value{UInt128{}, syntax_type()};
        value.edit().syntax_node = node.children[static_cast<std::size_t>(argument->integer.low)];
        co_return value;
    }
    const auto text = co_await text_async(argument, expression.location, name + " requires a translation-time string");
    if (!text) co_return std::nullopt;
    const std::string_view written = *text;
    if (name == "$::meta::is_extension") {
        const auto resolved = syntax_resolve_entity(node, written, diagnostics_,
            expression.arguments[1]->location);
        if (!resolved) co_return std::nullopt;
        co_return EvalValue{UInt128{node.kind == SyntaxNode::Kind::Extension &&
            node.definition && *node.definition == *resolved},
            builtin_type(BuiltinType::Bool)};
    }
    if (name == "$::meta::is_production") {
        bool known = false;
        for (std::size_t at = 1; at < static_cast<std::size_t>(SyntaxProduction::Count); ++at)
            if (syntax_production_name(static_cast<SyntaxProduction>(at)) == written) {
                known = true;
                break;
            }
        if (!known) {
            fail(expression.location,
                "unknown public syntax production '" + std::string(written) + "'");
            co_return std::nullopt;
        }
        co_return EvalValue{UInt128{node.kind == SyntaxNode::Kind::Core &&
            syntax_production_name(node.production) == written}, builtin_type(BuiltinType::Bool)};
    }
    static constexpr std::pair<std::string_view, SyntaxNode::Kind> kinds[] = {
        {"token", SyntaxNode::Kind::Token}, {"group", SyntaxNode::Kind::Group},
        {"core", SyntaxNode::Kind::Core}, {"extension", SyntaxNode::Kind::Extension},
        {"macro", SyntaxNode::Kind::Macro}, {"deferred", SyntaxNode::Kind::Deferred}};
    const auto found = std::find_if(std::begin(kinds), std::end(kinds),
        [&](const auto& kind) { return kind.first == written; });
    if (found == std::end(kinds)) {
        fail(expression.location, "unknown public syntax node kind '" + std::string(written) + "'");
        co_return std::nullopt;
    }
    co_return EvalValue{UInt128{node.kind == found->second}, builtin_type(BuiltinType::Bool)};
}

// Type reflection: queries of `$::meta::type` values.
std::string_view Evaluator::reflected_kind(const TypePtr& type) {
    switch (type->kind) {
    case Type::Kind::Pointer: return "pointer";
    case Type::Kind::Array: return "array";
    case Type::Kind::Vector: return "vector";
    case Type::Kind::Function: return "function";
    case Type::Kind::Record: return type->is_union ? "union" : "struct";
    case Type::Kind::Builtin:
        if (type->builtin == BuiltinType::Void) return "void";
        if (type->builtin == BuiltinType::Bool) return "bool";
        if (type->builtin == BuiltinType::Label) return "label";
        if (!type->nominal_key().empty()) return "enum";
        return is_floating(type) ? "floating" : "integer";
    default: return {};
    }
}

// Array extents that a type keeps as required expressions are fixed, so
// that equal types compare the same.
EvaluationTask<bool> Evaluator::resolve_reflected_bounds_async(const TypePtr& type, SourceLocation location) {
    std::vector<TypePtr> pending{type};
    std::unordered_set<const Type*> seen;
    while (!pending.empty()) {
        auto node = std::move(pending.back());
        pending.pop_back();
        if (!node || !seen.insert(node.get()).second) continue;
        // A generic record use selects its instance in this declaration view.
        if (node->kind == Type::Kind::Record && node->nominal_arguments) {
            const auto prepare = program_.evaluation_prepare_type;
            if (!prepare || !(co_await prepare.async(node, EvaluationLayoutKind::Complete)) ||
                !node->nominal_arguments->normalized) {
                fail(location, "generic record arguments could not be resolved");
                co_return false;
            }
        }
        if (node->kind == Type::Kind::Array && !node->lanes && node->array_bound) {
            const auto bound = co_await required_integer_async(*node->array_bound);
            const auto lanes = bound ? fixed_array_bound_value({bound->integer, bound->type->builtin},
                                                               program_.address_bits) : std::nullopt;
            if (!lanes) {
                if (bound) fail(location, "array bound must be a positive integer constant");
                co_return false;
            }
            node->lanes = *lanes;
        }
        pending.push_back(node->pointee);
        pending.push_back(node->element);
        if (node->function) {
            pending.push_back(node->function->result);
            for (const auto& parameter : node->function->parameters) pending.push_back(parameter.type);
        }
    }
    co_return true;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::call_reflection_async(const Expr& expression) {
    const auto& name = expression.left->text;
    const auto location = expression.location;
    auto subject = co_await this->expression_async(*expression.arguments[0]);
    if (!subject) co_return std::nullopt;
    if (!subject->extra().call_site) {
        fail(expression.arguments[0]->location, name + " requires a $::meta::call value");
        co_return std::nullopt;
    }
    const auto call = subject->extra().call_site;
    const auto reflected = [&](TypePtr type) -> std::optional<EvalValue> {
        if (!charge_meta_bytes(64, location)) return std::nullopt;
        EvalValue result{UInt128{}, type_value_type()};
        result.edit().reflected = std::move(type);
        return result;
    };
    if (name == "$::meta::argument_count")
        co_return meta_count_value(call->argument_types.size(), location, name);
    if (name == "$::meta::parameter_count")
        co_return meta_count_value(call->parameter_types.size(), location, name);
    if (name == "$::meta::call_span") co_return span_value({call->location, call->location}, location);
    if (name == "$::meta::is_variadic")
        co_return EvalValue{UInt128{call->variadic ? 1U : 0U}, builtin_type(BuiltinType::Bool)};
    if (name == "$::meta::abi_type") {
        auto selector = co_await this->expression_async(*expression.arguments[1]);
        const auto type_name = co_await text_async(selector, expression.arguments[1]->location,
            name + " requires a translation-time type-name string");
        if (!type_name) co_return std::nullopt;
        const auto kind = program_.abi_named_type
            ? program_.abi_named_type(call->abi, *type_name) : std::nullopt;
        co_return reflected(builtin_type(kind.value_or(BuiltinType::Void)));
    }
    const bool parameter = name == "$::meta::parameter_type";
    const auto count = parameter ? call->parameter_types.size() : call->argument_types.size();
    const auto index = co_await this->expression_async(*expression.arguments[1]);
    if (!index || !is_integer(index->type) ||
        integer_negative(index->integer, integer_type(index->type)) ||
        index->integer.high != 0 || index->integer.low >= count) {
        fail(expression.arguments[1]->location, name + " index is out of range");
        co_return std::nullopt;
    }
    const auto at = static_cast<std::size_t>(index->integer.low);
    if (parameter) co_return reflected(call->parameter_types[at]);
    if (name == "$::meta::argument_type") co_return reflected(call->argument_types[at]);
    if (name == "$::meta::argument_span")
        co_return span_value({call->argument_locations[at], call->argument_locations[at]}, location);
    if (name == "$::meta::argument") {
        if (call->bindings.empty()) {
            fail(location, "argument tokens require a call expander");
            co_return std::nullopt;
        }
        MetaToken token;
        token.kind = TokenKind::Identifier;
        token.text = call->bindings[at]->prefix;
        token.origin = {call->argument_locations[at], {}, macro_context_, {}, 0, {}, call->bindings[at]};
        co_return token_value({token}, location);
    }
    if (name == "$::meta::argument_is_constant")
        co_return EvalValue{UInt128{call->constants[at] ? 1U : 0U}, builtin_type(BuiltinType::Bool)};
    if (name == "$::meta::argument_integer" || name == "$::meta::argument_float") {
        const auto& value = call->constants[at];
        if (!value || is_integer(value->type) != (name == "$::meta::argument_integer")) {
            fail(location, name + " requires a constant argument of the corresponding arithmetic kind");
            co_return std::nullopt;
        }
        co_return co_await convert_async(*value, call_reflection_result_type(name), location, true);
    }
    // $::meta::argument_string: empty unless the argument is a string literal.
    const auto& text = call->argument_strings[at];
    const auto size = text ? text->size() : 0;
    if (!step(location, size) || !charge_meta_bytes(size, location)) co_return std::nullopt;
    EvalValue result{UInt128{}, bytes_type()};
    result.edit().bytes = std::make_shared<const std::string>(text.value_or(std::string()));
    result.edit().byte_length = size;
    co_return result;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::reflection_call_async(const Expr& expression) {
    const auto& name = expression.left->text;
    const auto location = expression.location;
    if (!procedural_ || !macro_context_) {
        fail_context(location);
        co_return std::nullopt;
    }
    const auto reflected = [&](TypePtr type) -> EvaluationTask<std::optional<EvalValue>> {
        if (!type || !(co_await resolve_reflected_bounds_async(type, location)) ||
            !charge_meta_bytes(64, location)) co_return std::nullopt;
        EvalValue result{UInt128{}, type_value_type()};
        result.edit().reflected = std::move(type);
        co_return result;
    };
    const auto boolean = [](bool value) {
        return EvalValue{UInt128{value ? 1U : 0U}, builtin_type(BuiltinType::Bool)};
    };
    const auto width = [](std::uint64_t value) {
        return EvalValue{UInt128{value}, builtin_type(BuiltinType::U32)};
    };
    const auto identifier = [&](std::string spelling, std::shared_ptr<const SyntaxContext> context,
                                std::shared_ptr<const FreshIdentifier> fresh) {
        const auto source = macro_context_->invocation;
        MetaToken token;
        token.kind = TokenKind::Identifier;
        token.text = std::move(spelling);
        token.origin = {token_origin(source).span, {}, std::move(context), {}, 0, {}, std::move(fresh)};
        token.origin.span_end = token_origin(source).last_span();
        return token;
    };
    if (name == "$::meta::type") {
        auto input = co_await this->expression_async(*expression.arguments[0]);
        if (!input) co_return std::nullopt;
        TypePtr type;
        if (input->extra().tokens && !input->extra().tokens->empty() && program_.evaluation_parse_type)
            type = co_await program_.evaluation_parse_type.async(*input->extra().tokens, call_context_, location);
        if (!type || contains_meta_type(type)) {
            fail(location, "$::meta::type requires tokens that name a type");
            co_return std::nullopt;
        }
        co_return co_await reflected(std::move(type));
    }
    auto subject = co_await this->expression_async(*expression.arguments[0]);
    if (!subject) co_return std::nullopt;
    if (!subject->extra().reflected) {
        fail(expression.arguments[0]->location, name + " requires a $::meta::type value");
        co_return std::nullopt;
    }
    const auto type = subject->extra().reflected;
    const auto kind = reflected_kind(type);
    if (name == "$::meta::same_type") {
        auto other = co_await this->expression_async(*expression.arguments[1]);
        if (!other || !other->extra().reflected) {
            fail(expression.arguments[1]->location, name + " requires a $::meta::type value");
            co_return std::nullopt;
        }
        co_return boolean(same_type(without_alignment(type), without_alignment(other->extra().reflected)));
    }
    if (name == "$::meta::is_type_kind") {
        auto selector = co_await this->expression_async(*expression.arguments[1]);
        const auto text = co_await text_async(selector, expression.arguments[1]->location,
            name + " requires a translation-time kind string");
        if (!text) co_return std::nullopt;
        const std::string_view written = *text;
        static constexpr std::string_view kinds[] = {"void", "bool", "integer", "floating",
            "pointer", "array", "struct", "union", "enum", "vector", "function", "label"};
        if (std::find(std::begin(kinds), std::end(kinds), written) == std::end(kinds)) {
            fail(expression.arguments[1]->location, "unknown type kind '" + std::string(written) + "'");
            co_return std::nullopt;
        }
        co_return boolean(kind == written);
    }
    if (name == "$::meta::type_spelling") {
        const auto spelling = type_name(type);
        if (!charge_meta_bytes(spelling.size(), location)) co_return std::nullopt;
        EvalValue result{UInt128{}, bytes_type()};
        result.edit().bytes = std::make_shared<const std::string>(spelling);
        result.edit().byte_length = spelling.size();
        co_return result;
    }
    if (name == "$::meta::type_tokens") {
        // One identifier bound to the type itself, as a quoted alias is.
        std::string spelling;
        for (const auto ch : type_name(type))
            spelling.push_back(std::isalnum(static_cast<unsigned char>(ch)) != 0 ? ch : '_');
        if (spelling.empty() || std::isdigit(static_cast<unsigned char>(spelling.front())) != 0 ||
            is_reserved_identifier(spelling) || spelling == "_")
            spelling.insert(spelling.begin(), '_');
        if (!charge_meta_bytes(96 + 2 * spelling.size(), location)) co_return std::nullopt;
        auto token = identifier(spelling, macro_context_, {});
        token.origin.alias_binding = std::make_shared<const AliasBinding>(AliasBinding{
            AliasBinding::Role::Use, spelling,
            std::make_shared<const AliasDefinition>(type, 32 + spelling.size()), nullptr, nullptr});
        TokenSequence result;
        if (!append_tokens(result, {token}, location)) co_return std::nullopt;
        co_return token_value(std::move(result), location);
    }
    if (name == "$::meta::size" || name == "$::meta::align") {
        const bool size = name == "$::meta::size";
        const auto* query = size ? size_of_ : align_of_;
        std::optional<std::uint64_t> value;
        if (query && !contains_meta_type(type) && !invalid_layout_query_type(type, program_, size))
            value = co_await query->async(type);
        if (!value || !*value) {
            fail(location, name + " requires a complete object type");
            co_return std::nullopt;
        }
        co_return meta_count_value(*value, location, name);
    }
    if (name == "$::meta::bits" || name == "$::meta::is_signed") {
        const bool scalar = kind == "bool" || kind == "integer" || kind == "floating" ||
            kind == "pointer" || kind == "enum";
        if (!scalar) {
            fail(location, name + " requires a scalar or enumeration type");
            co_return std::nullopt;
        }
        if (kind == "floating") {
            const auto format = floating_format(type->builtin, program_.address_bits);
            if (name == "$::meta::is_signed") co_return boolean(true);
            co_return width(format == floating::Format::Binary32 ? 32
                : format == floating::Format::Binary64 ? 64
                : format == floating::Format::Extended80 ? 80 : 128);
        }
        const auto integer = evaluation_integer_type(type, program_.address_bits);
        if (name == "$::meta::is_signed") co_return boolean(kind != "pointer" && integer.is_signed);
        co_return width(integer.bits);
    }
    if (name == "$::meta::element" || name == "$::meta::count") {
        const bool element = name == "$::meta::element";
        if (kind == "array" || kind == "vector") {
            if (element) co_return co_await reflected(qualified_element_type(type));
            if (type->omits_bound()) co_return meta_count_value(0, location, name);
            std::uint64_t lanes = type->lanes;
            if (!lanes && !type->scalable && size_of_) {
                const auto whole = co_await size_of_->async(type);
                const auto part = co_await size_of_->async(type->element);
                if (whole && part && *part) lanes = *whole / *part;
            }
            if (!lanes || type->scalable) {
                fail(location, name + " requires a fixed array or vector length");
                co_return std::nullopt;
            }
            co_return meta_count_value(lanes, location, name);
        }
        if (kind == "pointer")
            co_return element ? co_await reflected(type->pointee) : meta_count_value(1, location, name);
        if (kind == "enum")
            co_return element ? co_await reflected(builtin_type(type->builtin)) : meta_count_value(0, location, name);
        fail(location, name + " requires an array, vector, pointer, or enumeration type");
        co_return std::nullopt;
    }
    const bool enumerators = name == "$::meta::enumerator_count" || name == "$::meta::enumerator_name";
    const EnumDecl* enumeration{};
    std::shared_ptr<const RecordDecl> record;
    if (enumerators) {
        for (const auto& candidate : program_.enumerations)
            if (kind == "enum" && candidate.nominal_key() == type->nominal_key()) enumeration = &candidate;
        if (!enumeration) {
            fail(location, name + " requires an enumeration type");
            co_return std::nullopt;
        }
    } else {
        if (kind != "struct" && kind != "union") {
            fail(location, name + " requires a record or union type");
            co_return std::nullopt;
        }
        record = program_.record_definition(type->nominal_key());
        if (!record) {
            fail(location, name + " requires a complete record or union type");
            co_return std::nullopt;
        }
    }
    const auto count = enumerators ? enumeration->enumerators.size() : record->members.size();
    if (name == "$::meta::member_count" || name == "$::meta::enumerator_count")
        co_return meta_count_value(count, location, name);
    const auto index = co_await this->expression_async(*expression.arguments[1]);
    if (!index || !is_integer(index->type) ||
        integer_negative(index->integer, integer_type(index->type)) ||
        index->integer.high != 0 || index->integer.low >= count) {
        fail(expression.arguments[1]->location, name + " index is out of range");
        co_return std::nullopt;
    }
    const auto at = static_cast<std::size_t>(index->integer.low);
    TokenSequence names;
    if (enumerators) {
        // An enumerator is looked up where the reflected type was named.
        const auto& spelling = enumeration->enumerators[at].name;
        const auto component = spelling.rfind("::");
        if (!charge_input_context(call_context_, location)) co_return std::nullopt;
        auto token = identifier(spelling.substr(component == std::string::npos ? 0 : component + 2),
                                call_context_, {});
        token.origin.lookup_mode = TokenOrigin::LookupMode::Invocation;
        if (!append_tokens(names, {token}, location)) co_return std::nullopt;
        co_return token_value(std::move(names), location);
    }
    const auto& member = record->members[at];
    if (name == "$::meta::member_name") {
        if (!member.name.empty() &&
            !append_tokens(names, {identifier(member.name, macro_context_, member.fresh)}, location))
            co_return std::nullopt;
        co_return token_value(std::move(names), location);
    }
    if (name == "$::meta::member_type") co_return co_await reflected(clone_type(member.type));
    std::optional<EvaluationMemberLayout> layout;
    if (program_.evaluation_member_layout)
        layout = co_await program_.evaluation_member_layout.async(type, member.member_name());
    if (!layout) {
        fail(location, "target layout is unavailable for this translation-time query");
        co_return std::nullopt;
    }
    if (name == "$::meta::member_offset") co_return meta_count_value(layout->offset, location, name);
    if (name == "$::meta::member_bit_width") co_return width(layout->bit_width.value_or(0));
    co_return width(layout->bit_width ? layout->bit_offset : 0);
}

EvaluationTask<std::optional<EvalValue>> Evaluator::other_intrinsic_call_async(const Expr& expression) {
    if (expression.left->text == "$::syntax::error" ||
        expression.left->text == "$::syntax::warning" ||
        expression.left->text == "$::syntax::note" ||
        expression.left->text == "$::meta::error" || expression.left->text == "$::meta::warning" ||
        expression.left->text == "$::meta::note") {
        const auto& name = expression.left->text;
        if (expression.arguments.size() != 2) {
            fail(expression.location, "syntax diagnostic requires a span and string message");
            co_return std::nullopt;
        }
        auto span = (co_await this->expression_async(*expression.arguments[0]));
        if (!span) co_return std::nullopt;
        auto message = (co_await this->expression_async(*expression.arguments[1]));
        if (!message) co_return std::nullopt;
        const auto contents = co_await text_async(span->extra().syntax_span ? message : std::nullopt,
            expression.location, "syntax diagnostic requires a span and string message");
        if (!contents) co_return std::nullopt;
        const std::string_view text = *contents;
        if (!charge_meta_bytes(32 + text.size(), expression.location)) co_return std::nullopt;
        if (name == "$::syntax::error" || name == "$::meta::error") {
            fail(span->extra().syntax_span->first, std::string(text));
            co_return std::nullopt;
        }
        if (checking_ || effects_) {
            // Only call checkers can select a warning category.
            if (name == "$::syntax::note" || name == "$::meta::note")
                diagnostics_.note(span->extra().syntax_span->first, text);
            else if (checker_warning_)
                diagnostics_.warning(*checker_warning_, span->extra().syntax_span->first, text);
            else
                diagnostics_.warning(span->extra().syntax_span->first, text);
            co_return EvalValue{UInt128{}, builtin_type(BuiltinType::Void)};
        }
        diagnostics_.report(name == "$::syntax::warning" || name == "$::meta::warning" ? DiagnosticLevel::Warning
            : DiagnosticLevel::Note, span->extra().syntax_span->first, text);
        for (auto frame = call_stack_.rbegin(); frame != call_stack_.rend(); ++frame)
            diagnostics_.note(frame->location, "while evaluating call to '" + frame->function + "'");
        diagnostics_.note(macro_context_->definition, "expansion function is defined here");
        diagnostics_.note(macro_context_->invocation, "while executing this expansion");
        co_return EvalValue{UInt128{}, builtin_type(BuiltinType::Void)};
    }
    if (expression.left->text == "$::meta::token" || expression.left->text == "$::meta::group")
        co_return (co_await construct_tokens_async(expression));
    if (expression.left->text.starts_with("$::syntax::")) {
        const auto& name = expression.left->text;
        const bool context = name == "$::syntax::context";
        const auto count = name == "$::syntax::input" || name == "$::syntax::span" || context ? 1U
            : name == "$::syntax::capture" || name == "$::syntax::node" ||
              name == "$::syntax::count" ||
              name == "$::syntax::is_variant" || name == "$::syntax::capture_span" ? 2U
            : name == "$::syntax::at" ? 3U : 0U;
        if (!procedural_ || count == 0 || expression.arguments.size() != count) {
            fail(expression.location, "unsupported syntax operation or invalid argument count: " + name);
            co_return std::nullopt;
        }
        auto match = (co_await this->expression_async(*expression.arguments[0]));
        if (context) {
            if (match && match->extra().syntax_match)
                co_return context_value(match->extra().syntax_match->context, expression.location);
            if (match && match->extra().syntax_node)
                co_return context_value(match->extra().syntax_node->context, expression.location);
            fail(expression.location, "$::syntax::context requires a syntax match or node");
            co_return std::nullopt;
        }
        if (!match || !match->extra().syntax_match) {
            fail(expression.location, "syntax operation requires a syntax match");
            co_return std::nullopt;
        }
        if (count == 1) {
            if (name == "$::syntax::span") co_return span_value(match->extra().syntax_match->span, expression.location);
            TokenSequence output;
            if (!append_tokens(output, match->extra().syntax_match->input, expression.location)) co_return std::nullopt;
            co_return token_value(std::move(output), expression.location);
        }
        auto field = (co_await this->expression_async(*expression.arguments[1]));
        const auto text = co_await text_async(field, expression.location, "syntax field must be a translation-time string");
        if (!text) co_return std::nullopt;
        const std::string_view written = *text;
        if (name == "$::syntax::is_variant") {
            if (!match->extra().syntax_match->variant ||
                std::find(match->extra().syntax_match->variant_labels.begin(),
                          match->extra().syntax_match->variant_labels.end(), written) ==
                    match->extra().syntax_match->variant_labels.end()) {
                fail(expression.location, "syntax choice has no variant named '" + std::string(written) + "'");
                co_return std::nullopt;
            }
            co_return EvalValue{UInt128{*match->extra().syntax_match->variant == written ? 1U : 0U},
                             builtin_type(BuiltinType::Bool)};
        }
        const auto found = std::find_if(match->extra().syntax_match->fields.begin(), match->extra().syntax_match->fields.end(),
            [&](const SyntaxMatchValue::Field& candidate) { return candidate.name == written; });
        if (found == match->extra().syntax_match->fields.end()) {
            fail(expression.location, "syntax match has no field named '" + std::string(written) + "'");
            co_return std::nullopt;
        }
        if (name == "$::syntax::capture_span") co_return span_value(found->span, expression.location);
        if (name == "$::syntax::capture") {
            if (found->kind != SyntaxMatchValue::Field::Kind::Primitive &&
                found->kind != SyntaxMatchValue::Field::Kind::RawGroup) {
                fail(expression.location, "syntax capture requires a primitive token field");
                co_return std::nullopt;
            }
            TokenSequence output;
            if (!append_tokens(output, found->tokens, expression.location)) co_return std::nullopt;
            co_return token_value(std::move(output), expression.location);
        }
        if (name == "$::syntax::node") {
            if (!found->node) {
                fail(expression.location, "syntax node requires a parsed or raw-group capture field");
                co_return std::nullopt;
            }
            EvalValue value{UInt128{}, syntax_type()};
            value.edit().syntax_node = found->node;
            co_return value;
        }
        if (found->kind != SyntaxMatchValue::Field::Kind::Nested) {
            fail(expression.location, "syntax count/at requires a nested record field");
            co_return std::nullopt;
        }
        if (name == "$::syntax::count")
            co_return meta_count_value(found->records.size(), expression.location, name);
        auto index = (co_await this->expression_async(*expression.arguments[2]));
        if (!index || !is_integer(index->type) ||
            integer_negative(index->integer, integer_type(index->type)) ||
            index->integer.high != 0 ||
            index->integer.low >= found->records.size()) {
            fail(expression.location, "syntax record index is out of range");
            co_return std::nullopt;
        }
        EvalValue value{UInt128{}, syntax_match_type()};
        value.edit().syntax_match = found->records[static_cast<std::size_t>(index->integer.low)];
        co_return value;
    }
    if (procedural_ && expression.left->text == "$::meta::call_site") {
        if (expression.arguments.size() != 1U) {
            fail(expression.location, "$::meta::call_site requires one token value");
            co_return std::nullopt;
        }
        const auto& argument = *expression.arguments.front();
        auto value = (co_await this->expression_async(argument));
        if (!value || !value->extra().tokens || value->extra().tokens->size() != 1U ||
            value->extra().tokens->front().kind != TokenKind::Identifier) {
            fail(argument.location, "$::meta::call_site requires exactly one identifier token");
            co_return std::nullopt;
        }
        if (!call_context_) {
            fail(expression.location, "$::meta::call_site has no invocation context");
            co_return std::nullopt;
        }
        if (!charge_input_context(call_context_, expression.location)) co_return std::nullopt;
        auto token = value->extra().tokens->front();
        token.origin.context = call_context_;
        token.origin.lookup_mode = TokenOrigin::LookupMode::Invocation;
        token.origin.value_binding = {};
        token.origin.declaration_source.reset();
        token.origin.value_spelling.reset();
        token.origin.fragment_lookup.reset();
        token.origin.value_context_captured = false;
        token.origin.deferred_parameter_region.reset();
        token.origin.label_binding = {};
        token.origin.tag_binding.reset();
        token.origin.alias_binding.reset();
        TokenSequence result;
        if (!append_tokens(result, {token}, expression.location)) co_return std::nullopt;
        co_return token_value(std::move(result), expression.location);
    }
    if (procedural_ && expression.left->text == "$::meta::gensym") {
        if (expression.arguments.size() != 1U) {
            fail(expression.location, "$::meta::gensym requires one string prefix");
            co_return std::nullopt;
        }
        const auto& argument = *expression.arguments.front();
        auto value = (co_await this->expression_async(argument));
        const auto text = co_await text_async(value, argument.location,
            "$::meta::gensym requires a translation-time string prefix");
        if (!text) co_return std::nullopt;
        const std::string_view written = *text;
        // Any string is accepted: each character that cannot appear in an
        // identifier, including a whole UTF-8 sequence, becomes `_`.
        std::string prefix;
        for (std::size_t index = 0; index < written.size(); ++index) {
            const auto ch = static_cast<unsigned char>(written[index]);
            if (std::isalnum(ch) != 0 || ch == '_') {
                prefix.push_back(static_cast<char>(ch));
                continue;
            }
            prefix.push_back('_');
            if (ch >= 0xC0)
                while (index + 1 < written.size() &&
                       (static_cast<unsigned char>(written[index + 1]) & 0xC0) == 0x80)
                    ++index;
        }
        if (prefix.empty() || std::isdigit(static_cast<unsigned char>(prefix.front())) != 0 ||
            is_reserved_identifier(prefix) || prefix == "_")
            prefix.insert(prefix.begin(), '_');
        const auto source = macro_context_->invocation;
        auto fresh = std::make_shared<FreshIdentifier>();
        fresh->expansion = macro_context_->expansion;
        fresh->ordinal = ++fresh_ordinal_;
        fresh->prefix = std::string(prefix);
        fresh->source_unit = source.file ? source.file->source_unit_at(source.line) : std::string{};
        if (!charge_meta_bytes(64 + fresh->prefix.size() + fresh->source_unit.size(),
                               expression.location)) co_return std::nullopt;
        MetaToken token;
        token.kind = TokenKind::Identifier;
        token.text = std::string(prefix);
        token.origin = {token_origin(source).span, {}, macro_context_, {}, 0, {}, fresh};
        token.origin.span_end = token_origin(source).last_span();
        TokenSequence result;
        if (!append_tokens(result, {token}, expression.location)) co_return std::nullopt;
        co_return token_value(std::move(result), expression.location);
    }
    if (expression.left->text == "$::meta::parse") {
        if (expression.arguments.size() == 3U) {
            auto category = (co_await this->expression_async(*expression.arguments[0]));
            auto input = (co_await this->expression_async(*expression.arguments[1]));
            auto context = (co_await this->expression_async(*expression.arguments[2]));
            const bool complete = input && input->extra().tokens && context && context->extra().syntax_context;
            const auto text = co_await text_async(complete ? category : std::nullopt, expression.location,
                "$::meta::parse requires a category string, tokens, and context");
            if (!text) co_return std::nullopt;
            const std::string_view written = *text;
            const auto selected = syntax_parse_category(written);
            if (!selected) {
                fail(expression.arguments[0]->location, "invalid public syntax parse category: '" + std::string(written) + "'");
                co_return std::nullopt;
            }
            if (!syntax_parse_) {
                fail(expression.location, "public syntax parsing is unavailable in this translation context");
                co_return std::nullopt;
            }
            auto node = co_await syntax_parse_.async(*selected, *input->extra().tokens,
                context->extra().syntax_context, expression.location);
            if (!node) {
                fail(expression.location, "$::meta::parse could not recognize complete bounded input for '" + std::string(written) + "'");
                co_return std::nullopt;
            }
            const auto storage = syntax_node_storage(*node, program_.evaluation_limits.memory);
            if (storage > program_.evaluation_limits.bytes) {
                fail_resource(expression.location, byte_limit_note, "public syntax parse output byte budget exceeded");
                co_return std::nullopt;
            }
            if (!charge_meta_bytes(static_cast<std::size_t>(storage), expression.location)) co_return std::nullopt;
            EvalValue value{UInt128{}, syntax_type()};
            value.edit().syntax_node = std::move(node);
            co_return value;
        }
        if (expression.arguments.size() != 1U) {
            fail(expression.location, "$::meta::parse requires one string or bytes argument");
            co_return std::nullopt;
        }
        const auto& argument = *expression.arguments.front();
        auto value = (co_await this->expression_async(argument));
        const auto text = co_await text_async(value, argument.location,
            "$::meta::parse requires a translation-time string or bytes");
        if (!text) co_return std::nullopt;
        auto part = parse_tokens(*text, argument.location, expression);
        if (!part) co_return std::nullopt;
        co_return token_value(std::move(*part), expression.location, true);
    }
    const auto& name = expression.left->text;
    const auto byte_budget = static_cast<std::size_t>(program_.evaluation_limits.bytes);
    if (name == "$::embed") {
        const auto identity = token_origin(expression.left->location).embed;
        if (expression.arguments.size() != 1 || !identity || !identity->snapshot ||
            expression.arguments.front()->kind != Expr::Kind::String) {
            fail(expression.location, "$::embed requires one identified string-literal path");
            co_return std::nullopt;
        }
        auto& snapshot = *identity->snapshot;
        if (!snapshot.bytes) {
            std::ifstream input(snapshot.path, std::ios::binary | std::ios::ate);
            if (!input) {
                fail(expression.location, "cannot read embedded asset '" + identity->written_path + "'");
                co_return std::nullopt;
            }
            const auto end = input.tellg();
            if (end < 0 || static_cast<std::uint64_t>(end) > byte_budget ||
                !fits_unsigned(UInt128{static_cast<std::uint64_t>(end)}, program_.address_bits)) {
                const auto reason = "embedded asset exceeds the target uptr or " +
                    std::to_string(byte_budget) + "-byte limit";
                if (end >= 0) fail_resource(expression.location, byte_limit_note, reason);
                else fail(expression.location, reason);
                co_return std::nullopt;
            }
            std::string data(static_cast<std::size_t>(end), '\0');
            input.seekg(0);
            if (!input || (!data.empty() && !input.read(data.data(),
                    static_cast<std::streamsize>(data.size())))) {
                fail(expression.location, "cannot read embedded asset '" + identity->written_path + "'");
                co_return std::nullopt;
            }
            snapshot.bytes = std::make_shared<const std::string>(std::move(data));
        }
        if (work_) work_->reads.repeatable = false;
        if (counted_asset_backings_.insert(snapshot.bytes.get()).second &&
            !charge_meta_bytes(snapshot.bytes->size(), expression.location))
            co_return std::nullopt;
        EvalValue value{UInt128{}, bytes_type()};
        value.edit().bytes = snapshot.bytes;
        value.edit().byte_length = value.extra().bytes->size();
        co_return value;
    }
    if (name == "$::meta::len" || name == "$::meta::at" ||
        name == "$::meta::slice" || name == "$::meta::concat") {
        const auto count = name == "$::meta::len" ? 1U
            : name == "$::meta::at" || name == "$::meta::concat" ? 2U : 3U;
        if (expression.arguments.size() != count) {
            fail(expression.location, name + " requires " + std::to_string(count) + " arguments");
            co_return std::nullopt;
        }
        auto source = (co_await this->expression_async(*expression.arguments[0]));
        if (!source || (!source->extra().bytes && !source->extra().tokens)) {
            fail(expression.arguments[0]->location,
                 name + " requires $::meta::bytes or $::meta::tokens");
            co_return std::nullopt;
        }
        if (source->extra().tokens) {
            const auto trees = token_trees(*source->extra().tokens,
                expression.arguments[0]->location);
            if (!trees) co_return std::nullopt;
            if (name == "$::meta::len")
                co_return meta_count_value(trees->size(), expression.location, name);
            if (name == "$::meta::concat") {
                auto second = (co_await this->expression_async(*expression.arguments[1]));
                if (!second || !second->extra().tokens) {
                    fail(expression.arguments[1]->location,
                         "$::meta::concat requires token values");
                    co_return std::nullopt;
                }
                TokenSequence result;
                if (!append_tokens(result, *source->extra().tokens, expression.location) ||
                    !append_tokens(result, *second->extra().tokens, expression.location))
                    co_return std::nullopt;
                co_return token_value(std::move(result), expression.location);
            }
            const auto index = (co_await this->expression_async(*expression.arguments[1]));
            if (!index || !is_integer(index->type) ||
                integer_negative(index->integer, integer_type(index->type)) ||
                index->integer.high != 0 || index->integer.low > trees->size()) {
                fail(expression.arguments[1]->location,
                     name + " index is outside the token sequence");
                co_return std::nullopt;
            }
            const auto offset = static_cast<std::size_t>(index->integer.low);
            std::size_t end = offset + 1;
            if (name == "$::meta::slice") {
                const auto length = (co_await this->expression_async(*expression.arguments[2]));
                if (!length || !is_integer(length->type) ||
                    integer_negative(length->integer, integer_type(length->type)) ||
                    length->integer.high != 0 ||
                    length->integer.low > trees->size() - offset) {
                    fail(expression.arguments[2]->location,
                         "$::meta::slice length is outside the token sequence");
                    co_return std::nullopt;
                }
                end = offset + static_cast<std::size_t>(length->integer.low);
            } else if (offset == trees->size()) {
                fail(expression.arguments[1]->location,
                     "$::meta::at index is outside the token sequence");
                co_return std::nullopt;
            }
            TokenSequence result;
            if (offset != end) {
                const auto begin_token = (*trees)[offset].first;
                const auto end_token = (*trees)[end - 1].second;
                TokenSequence selected(source->extra().tokens->begin() +
                    static_cast<std::ptrdiff_t>(begin_token),
                    source->extra().tokens->begin() + static_cast<std::ptrdiff_t>(end_token));
                if (!append_tokens(result, selected, expression.location))
                    co_return std::nullopt;
            }
            co_return token_value(std::move(result), expression.location);
        }
        if (name == "$::meta::len")
            co_return meta_count_value(source->extra().byte_length, expression.location, name);
        if (name == "$::meta::concat") {
            auto second = (co_await this->expression_async(*expression.arguments[1]));
            if (!second || !second->extra().bytes) {
                fail(expression.arguments[1]->location, name + " requires $::meta::bytes");
                co_return std::nullopt;
            }
            if (second->extra().byte_length > byte_budget - source->extra().byte_length ||
                !fits_unsigned(UInt128{source->extra().byte_length + second->extra().byte_length},
                               program_.address_bits)) {
                fail_resource(expression.location, byte_limit_note, "concatenated bytes exceed the target uptr or " +
                    std::to_string(byte_budget) + "-byte limit");
                co_return std::nullopt;
            }
            if (!charge_meta_bytes(source->extra().byte_length + second->extra().byte_length,
                                   expression.location)) co_return std::nullopt;
            auto result = std::make_shared<std::string>();
            result->reserve(source->extra().byte_length + second->extra().byte_length);
            result->append(*source->extra().bytes, source->extra().byte_offset, source->extra().byte_length);
            result->append(*second->extra().bytes, second->extra().byte_offset, second->extra().byte_length);
            EvalValue value{UInt128{}, bytes_type()};
            value.edit().bytes = std::move(result);
            value.edit().byte_length = value.extra().bytes->size();
            co_return value;
        }
        const auto index = (co_await this->expression_async(*expression.arguments[1]));
        if (!index || !is_integer(index->type) ||
            integer_negative(index->integer, integer_type(index->type)) ||
            index->integer.high != 0 || index->integer.low > source->extra().byte_length) {
            fail(expression.arguments[1]->location, name + " index is outside the byte sequence");
            co_return std::nullopt;
        }
        const auto offset = static_cast<std::size_t>(index->integer.low);
        if (name == "$::meta::at") {
            if (offset == source->extra().byte_length) {
                fail(expression.arguments[1]->location, "$::meta::at index is outside the byte sequence");
                co_return std::nullopt;
            }
            co_return EvalValue{UInt128{static_cast<unsigned char>(
                (*source->extra().bytes)[source->extra().byte_offset + offset])}, builtin_type(BuiltinType::U8)};
        }
        const auto length = (co_await this->expression_async(*expression.arguments[2]));
        if (!length || !is_integer(length->type) ||
            integer_negative(length->integer, integer_type(length->type)) ||
            length->integer.high != 0 ||
            length->integer.low > source->extra().byte_length - offset) {
            fail(expression.arguments[2]->location, "$::meta::slice length is outside the byte sequence");
            co_return std::nullopt;
        }
        source->edit().byte_offset += offset;
        source->edit().byte_length = static_cast<std::size_t>(length->integer.low);
        co_return source;
    }
    if (name == "$::meta::alloc" || name == "$::meta::cap" ||
        name == "$::meta::freeze") {
        const auto count = name == "$::meta::freeze" ? 2U : 1U;
        if (expression.arguments.size() != count) {
            fail(expression.location, name + " requires " +
                std::to_string(count) + " arguments");
            co_return std::nullopt;
        }
        if (name == "$::meta::alloc") {
            auto capacity = (co_await this->expression_async(*expression.arguments[0]));
            if (!capacity || !is_integer(capacity->type) ||
                integer_negative(capacity->integer,
                                 integer_type(capacity->type)) ||
                !fits_unsigned(capacity->integer, program_.address_bits) ||
                capacity->integer.high != 0 ||
                capacity->integer.low > byte_budget) {
                const auto reason = "$::meta::alloc capacity exceeds target uptr or " +
                    std::to_string(byte_budget) + " bytes";
                const auto location = expression.arguments[0]->location;
                if (capacity && is_integer(capacity->type) &&
                    !integer_negative(capacity->integer, integer_type(capacity->type)) &&
                    (capacity->integer.high != 0 || capacity->integer.low > byte_budget))
                    fail_resource(location, byte_limit_note, reason);
                else fail(location, reason);
                co_return std::nullopt;
            }
            if (!charge_meta_bytes(
                    static_cast<std::size_t>(capacity->integer.low) * 3,
                    expression.location)) co_return std::nullopt;
            auto storage = std::make_shared<EvalBuffer>();
            storage->data.resize(static_cast<std::size_t>(capacity->integer.low));
            storage->assigned.resize(storage->data.size());
            storage->effective_type.resize(storage->data.size());
            EvalValue result{UInt128{}, buffer_type()};
            result.edit().buffer = std::move(storage);
            co_return result;
        }
        auto handle = (co_await this->expression_async(*expression.arguments[0]));
        if (!handle || !handle->extra().buffer || handle->extra().buffer->frozen) {
            fail(expression.arguments[0]->location,
                "$::meta::buffer handle is invalid or was used after freeze");
            co_return std::nullopt;
        }
        if (name == "$::meta::cap")
            co_return meta_count_value(handle->extra().buffer->data.size(), expression.location, name);
        auto length = (co_await this->expression_async(*expression.arguments[1]));
        if (!length || !is_integer(length->type) ||
            integer_negative(length->integer, integer_type(length->type)) ||
            length->integer.high != 0 ||
            length->integer.low > handle->extra().buffer->data.size()) {
            fail(expression.arguments[1]->location,
                "$::meta::freeze length exceeds buffer capacity");
            co_return std::nullopt;
        }
        const auto count_bytes = static_cast<std::size_t>(length->integer.low);
        for (const auto& slot : handle->extra().buffer->pointers) {
            if (slot.offset < count_bytes) {
                fail(expression.location, slot.value->extra().label_address
                    ? "opaque code label representation cannot be frozen as bytes"
                    : "opaque translation-time pointer representation cannot be frozen as bytes");
                co_return std::nullopt;
            }
        }
        if (std::find_if(handle->extra().buffer->assigned.begin(),
                         handle->extra().buffer->assigned.begin() +
                             static_cast<std::ptrdiff_t>(count_bytes),
                         [](std::uint8_t bits) { return bits != 0xffU; }) !=
            handle->extra().buffer->assigned.begin() +
                static_cast<std::ptrdiff_t>(count_bytes)) {
            fail(expression.arguments[1]->location,
                "$::meta::freeze requires every prefix byte to be assigned");
            co_return std::nullopt;
        }
        if (!charge_meta_bytes(count_bytes, expression.location))
            co_return std::nullopt;
        auto storage = std::make_shared<const std::string>(
            handle->extra().buffer->data.substr(0, count_bytes));
        handle->extra().buffer->frozen = true;
        EvalValue result{UInt128{}, bytes_type()};
        result.edit().bytes = std::move(storage);
        result.edit().byte_length = count_bytes;
        co_return result;
    }
    if (name == "$::meta::data") {
        if (expression.arguments.size() != 1U) {
            fail(expression.location, "$::meta::data requires one meta-byte value");
            co_return std::nullopt;
        }
        auto source = (co_await this->expression_async(*expression.arguments.front()));
        if (!source || (!source->extra().bytes && !source->extra().buffer) ||
            (source->extra().buffer && source->extra().buffer->frozen)) {
            fail(expression.arguments.front()->location,
                "$::meta::data requires live bytes or buffer storage");
            co_return std::nullopt;
        }
        EvalValue result{UInt128{}, pointer_type(builtin_type(BuiltinType::U8,
            source->extra().bytes != nullptr))};
        EvalMetaPointer pointer;
        if (source->extra().bytes) {
            pointer.immutable = source->extra().bytes;
            pointer.view_offset = source->extra().byte_offset;
            pointer.view_length = source->extra().byte_length;
        } else {
            pointer.mutable_buffer = source->extra().buffer;
            pointer.view_length = source->extra().buffer->data.size();
        }
        result.edit().meta_pointer = std::move(pointer);
        co_return result;
    }
    if (name.starts_with("$::meta::")) {
        fail(expression.location, name + " is not implemented for byte evaluation");
        co_return std::nullopt;
    }
    if (expression.left->text == "$::eval") {
        if (expression.arguments.size() != 1) {
            fail(expression.location,
                 "$::eval requires exactly one expression");
            co_return std::nullopt;
        }
        co_return (co_await this->expression_async(*expression.arguments.front()));
    }
    if (expression.left->text == "$::runtime") {
        fail(expression.location,
             "$::runtime is invalid where a translation-time value is required");
        co_return std::nullopt;
    }
    fail(expression.location, "call has no visible translation-time implementation");
    co_return std::nullopt;
}

} // namespace cross
