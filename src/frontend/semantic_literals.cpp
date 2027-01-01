// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_literals.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cross {

std::string literal_diagnostic(const Expr& node, std::string_view reason) {
    const std::string_view text = node.text;
    const bool floating = node.kind == Expr::Kind::Floating;
    const auto last = text.find_last_not_of(floating ? "fFlL" : "uUlL");
    if (last == text.npos || last + 1 == text.size()) return std::string(reason);
    const std::string suffix(text.substr(last + 1));
    if (suffix == (floating ? "f" : "u") || suffix == (floating ? "F" : "U")) return std::string(reason);
    if (floating)
        return "unsupported floating suffix '" + suffix + "', use f32, f64, f80, f128 or fptr";
    return "unsupported integer suffix '" + suffix + "', use a type suffix such as u32 or i64";
}

const ObjectDecl& lift_string_object(Program& program, std::unique_ptr<Expr> literal,
    std::string unit, std::shared_ptr<const FunctionScopeIdentity> scope) {
    auto object = std::make_unique<ObjectDecl>();
    object->location = literal->location;
    if (unit.empty() && literal->location.file) unit = literal->location.file->source_unit_at(literal->location.line);
    object->source_unit = std::move(unit);
    object->lexical_function = std::move(scope);
    object->name = "$string." + std::to_string(stable_hash(object->source_unit)) + '.' +
        std::to_string(program.literal_ordinals[object->source_unit]++);
    object->type = array_type(builtin_type(BuiltinType::U8, true),
                              static_cast<std::uint32_t>(literal->rare->string_value.size() + 1));
    object->initializer = std::move(literal);
    object->linkage = Linkage::Static;
    object->literal = true;
    program.objects.push_back(std::move(object));
    return *program.objects.back();
}

const ObjectDecl* emitted_string(Program& program, const StringLiteralStorage* literal,
                                 const FunctionScopeIdentity* scope) {
    if (!literal || !program.evaluation_constant_values) return nullptr;
    const auto& objects = program.evaluation_constant_values->strings;
    const auto it = objects.find({literal, scope});
    return it != objects.end() ? it->second : nullptr;
}

AddressConstant string_address(Program& program, const EvalValue& value) {
    const auto& storage = value.extra().literal;
    const auto* object = emitted_string(program, storage.get(), value.extra().literal_scope.get());
    if (!object) {
        auto literal = std::make_unique<Expr>();
        literal->kind = Expr::Kind::String;
        literal->location = storage->location;
        literal->text = storage->spelling;
        literal->rare.edit().string_value.assign(storage->bytes, 0, storage->bytes.size() - 1);
        literal->rare.edit().literal_storage = storage;
        object = &lift_string_object(program, std::move(literal), {}, value.extra().literal_scope);
        if (!program.evaluation_constant_values)
            program.evaluation_constant_values = std::make_shared<EvaluationConstantValues>();
        program.evaluation_constant_values->strings.emplace(std::pair{storage.get(), value.extra().literal_scope.get()}, object);
    }
    return {AddressConstant::Kind::Object, {}, object, nullptr, static_cast<std::int64_t>(value.extra().offset)};
}

FloatingSuffix floating_suffix(std::string_view text) {
    if (text.ends_with("f32")) return {BuiltinType::F32, 3};
    if (text.ends_with("f64")) return {BuiltinType::F64, 3};
    if (text.ends_with("f80")) return {BuiltinType::F80, 3};
    if (text.ends_with("f128")) return {BuiltinType::F128, 4};
    if (text.ends_with("fptr")) return {BuiltinType::Fptr, 4};
    // Before the exponent of a hexadecimal literal, f is a digit.
    const bool hexadecimal = text.starts_with("0x") || text.starts_with("0X");
    if ((text.ends_with('f') || text.ends_with('F')) &&
        (!hexadecimal || text.find_first_of("pP") != text.npos)) return {BuiltinType::F32, 1};
    return {};
}

floating::Format floating_format(BuiltinType type, unsigned address_bits) {
    switch (type) {
    case BuiltinType::F32: return floating::Format::Binary32;
    case BuiltinType::F80: return floating::Format::Extended80;
    case BuiltinType::F128: return floating::Format::Binary128;
    case BuiltinType::Fptr:
        return address_bits == 32 ? floating::Format::Binary32
                                  : floating::Format::Binary64;
    default: return floating::Format::Binary64;
    }
}

std::optional<EvalValue> parse_floating_value(const Expr& expression,
                                             unsigned address_bits) {
    if (expression.rare->evaluated_floating) {
        const auto& value = *expression.rare->evaluated_floating;
        return EvalValue{floating::Value{value.bits,
                floating_format(value.type, address_bits)},
            builtin_type(value.type)};
    }
    auto text = expression.text;
    const auto [type, length] = floating_suffix(text);
    text.resize(text.size() - length);
    const auto value = floating::parse(std::move(text),
                                      floating_format(type, address_bits));
    return value ? std::optional<EvalValue>{EvalValue{*value, builtin_type(type)}}
                 : std::nullopt;
}

std::optional<Arithmetic> arithmetic_type(const TypePtr& type, unsigned address_bits) {
    if (!type || type->kind != Type::Kind::Builtin) return std::nullopt;
    auto builtin = type->builtin;
    if (builtin == BuiltinType::Fptr)
        builtin = address_bits == 32 ? BuiltinType::F32 : BuiltinType::F64;
    switch (builtin) {
    case BuiltinType::Void: case BuiltinType::Label: return std::nullopt;
    case BuiltinType::F32: return Arithmetic{true, {}, floating::Format::Binary32, 1, 24};
    case BuiltinType::F64: return Arithmetic{true, {}, floating::Format::Binary64, 2, 53};
    case BuiltinType::F80: return Arithmetic{true, {}, floating::Format::Extended80, 3, 64};
    case BuiltinType::F128: return Arithmetic{true, {}, floating::Format::Binary128, 4, 113};
    default: return Arithmetic{false, evaluation_integer_type(type, address_bits)};
    }
}

// Whether converting the constant `value` to `target` keeps it.
bool constant_fits(const EvalValue& value, const Arithmetic& target, const Program& program) {
    const auto source = arithmetic_type(value.type, program.address_bits);
    if (!source) return false;
    if (!source->floating && !target.floating) {
        const auto bits = mask_to(value.integer, source->integer.bits);
        const auto converted = convert_integer(bits, source->integer, target.integer);
        return convert_integer(converted, target.integer, source->integer) == bits &&
            integer_negative(converted, target.integer) == integer_negative(bits, source->integer);
    }
    floating::ExceptionSet raised{};
    const auto inexact = floating::exception_set(floating::Exception::Inexact) |
        floating::exception_set(floating::Exception::Overflow) |
        floating::exception_set(floating::Exception::Underflow);
    if (!source->floating) {
        (void)floating::from_integer(mask_to(value.integer, source->integer.bits), source->integer.bits,
                                     source->integer.is_signed, target.format, &raised);
        return !(raised & inexact);
    }
    if (!value.floating) return false;
    if (target.floating) {
        (void)floating::convert(*value.floating, target.format, program.evaluation_layout.nan_encoding, &raised);
        return !(raised & inexact);
    }
    return floating::to_integer(*value.floating, target.integer.bits, target.integer.is_signed, &raised) &&
        !(raised & inexact);
}

// The value of an integer literal, or none when its type cannot represent
// it: a suffix names the type, and a literal without one or with `u` takes
// the first type of its list that represents it.
std::optional<Expr::IntegerConstant> integer_literal_constant(const Expr& expression, unsigned address_bits) {
    if (expression.evaluated_integer)
        return Expr::IntegerConstant{expression.evaluated_integer->value,
            expression.type ? expression.type->builtin : expression.evaluated_integer->type};
    std::string_view digits(expression.text);
    struct Suffix {
        std::string_view name;
        BuiltinType type;
        unsigned bits; // zero for the address width
        bool is_signed;
    };
    static constexpr Suffix suffixes[] = {
        {"iptr", BuiltinType::Iptr, 0, true}, {"uptr", BuiltinType::Uptr, 0, false},
        {"i128", BuiltinType::I128, 128, true}, {"u128", BuiltinType::U128, 128, false},
        {"i64", BuiltinType::I64, 64, true}, {"u64", BuiltinType::U64, 64, false},
        {"i32", BuiltinType::I32, 32, true}, {"u32", BuiltinType::U32, 32, false},
        {"i16", BuiltinType::I16, 16, true}, {"u16", BuiltinType::U16, 16, false},
        {"i8", BuiltinType::I8, 8, true}, {"u8", BuiltinType::U8, 8, false},
    };
    const auto suffix = std::ranges::find_if(suffixes, [&](const Suffix& candidate) {
        return digits.size() > candidate.name.size() && digits.ends_with(candidate.name);
    });
    const bool any_unsigned = suffix == std::end(suffixes) && digits.size() > 1 &&
        (digits.ends_with('u') || digits.ends_with('U'));
    if (suffix != std::end(suffixes)) digits.remove_suffix(suffix->name.size());
    else if (any_unsigned) digits.remove_suffix(1);
    std::string joined;
    if (digits.find('_') != std::string_view::npos) {
        std::ranges::copy_if(digits, std::back_inserter(joined), [](char digit) { return digit != '_'; });
        digits = joined;
    }
    unsigned base = 10;
    bool decimal = true;
    if (digits.starts_with("0x") || digits.starts_with("0X")) {
        base = 16;
        decimal = false;
        digits.remove_prefix(2);
    } else if (digits.starts_with("0b") || digits.starts_with("0B")) {
        base = 2;
        decimal = false;
        digits.remove_prefix(2);
    } else if (digits.size() > 1 && digits.front() == '0') {
        base = 8;
        decimal = false;
        digits.remove_prefix(1);
    }
    const auto parsed = parse_uint128(digits, base);
    if (!parsed) return std::nullopt;
    if (suffix != std::end(suffixes)) {
        const auto bits = suffix->bits ? suffix->bits : address_bits;
        if (suffix->is_signed ? !fits_signed_positive(*parsed, bits) : !fits_unsigned(*parsed, bits))
            return std::nullopt;
        return Expr::IntegerConstant{*parsed, suffix->type};
    }
    BuiltinType type;
    if (any_unsigned) type = fits_unsigned(*parsed, 32) ? BuiltinType::U32
                           : fits_unsigned(*parsed, 64) ? BuiltinType::U64 : BuiltinType::U128;
    else if (fits_signed_positive(*parsed, 32)) type = BuiltinType::I32;
    else if (!decimal && fits_unsigned(*parsed, 32)) type = BuiltinType::U32;
    else if (fits_signed_positive(*parsed, 64)) type = BuiltinType::I64;
    else if (!decimal && fits_unsigned(*parsed, 64)) type = BuiltinType::U64;
    else if (fits_signed_positive(*parsed, 128)) type = BuiltinType::I128;
    else if (!decimal) type = BuiltinType::U128;
    else return std::nullopt;
    return Expr::IntegerConstant{*parsed, type};
}

std::optional<EvalValue> parse_integer_value(const Expr& expression, unsigned address_bits) {
    const auto value = integer_literal_constant(expression, address_bits);
    if (!value) return std::nullopt;
    return EvalValue{value->value, expression.evaluated_integer && expression.type
        ? clone_type(expression.type) : builtin_type(value->type)};
}

// Gives an array the bound of its brace list where no entry needs evaluation,
// so that generic calls, which come first, deduce from a complete type.
void complete_listed_array(const TypePtr& type, const Expr* initializer, const FunctionDecl* owner,
                           Program& program, const GenericExpansionState& state) {
    if (!type || type->kind != Type::Kind::Array || type->lanes || type->array_bound || !initializer) return;
    const auto* list = unbrace_initializer(*initializer, type).value;
    if (!list) return;
    const bool bytes = type->element->kind == Type::Kind::Builtin && type->element->builtin == BuiltinType::U8;
    if (list->kind == Expr::Kind::String && bytes)
        if (const auto text = list->rare->string_value.empty() ? decode_string_literal(list->text)
                                                        : std::optional<std::string>(list->rare->string_value))
            type->lanes = static_cast<std::uint32_t>(text->size() + 1);
    if (list->kind != Expr::Kind::AggregateInitializer) return;
    std::uint64_t cursor{};
    std::uint64_t count{};
    for (const auto& entry : list->initializer_entries) {
        if (!entry.value) return;
        if (!entry.designators.empty()) {
            const auto& designator = entry.designators.front();
            const auto* index = designator.index ? designator.final_index() : nullptr;
            while (index && index->kind == Expr::Kind::Parenthesized) index = index->left.get();
            const auto value = index && index->kind == Expr::Kind::Integer
                ? parse_integer_value(*index, program.address_bits) : std::nullopt;
            if (!value || value->integer.high) return;
            cursor = value->integer.low;
        } else if (!count && entry.value->kind != Expr::Kind::AggregateInitializer &&
                   (bytes || entry.value->kind != Expr::Kind::String)) {
            // A first value of an array type is the base of the list. A call
            // has none; a generic one has no type yet.
            const auto value = infer_generic_actual(*entry.value, owner, program, state, false);
            if (value ? !is_scalar(value) && !is_vector(value) && value->kind != Type::Kind::Record &&
                            value->kind != Type::Kind::Function
                      : bytes || entry.value->kind != Expr::Kind::Call) return;
        }
        if (cursor >= std::numeric_limits<std::uint32_t>::max()) return;
        count = std::max(count, ++cursor);
    }
    type->lanes = static_cast<std::uint32_t>(count);
}

void complete_listed_arrays(Program& program, const GenericExpansionState& state, std::size_t first) {
    for (auto index = first; index < program.objects.size(); ++index) {
        const auto& object = *program.objects[index];
        FunctionDecl context;
        context.source_namespace = namespace_prefix(object.name);
        context.source_unit = object.source_unit;
        const auto* owner = object_lexical_function(program, object);
        complete_listed_array(object.type, object.initializer.get(), owner ? owner : &context, program, state);
    }
}

// Every context that reads a literal, evaluated or not, rejects one that
// names no value.
const char* source_literal_error(const Expr& node, unsigned address_bits) {
    if (node.kind == Expr::Kind::Integer && !integer_literal_constant(node, address_bits))
        return unrepresentable_integer_literal;
    if (node.kind == Expr::Kind::Floating && !parse_floating_value(node, address_bits))
        return invalid_floating_literal;
    return nullptr;
}

TypePtr source_string_type(const Expr& expression, bool decay) {
    const auto element = builtin_type(BuiltinType::U8, true);
    if (decay) return pointer_type(element);
    const auto text = expression.rare->string_value.empty() ? decode_string_literal(expression.text)
        : std::optional<std::string>(expression.rare->string_value);
    if (!text || text->size() >= std::numeric_limits<std::uint32_t>::max()) return {};
    return array_type(element, static_cast<std::uint32_t>(text->size() + 1));
}

// Reject source-invalid queries without requesting target layout or evaluating
// operands. Array extents may still be pending (or captured VLAs); their eventual
// sizes remain the responsibility of the existing target/evaluator query path.
bool invalid_layout_query_type(const TypePtr& type, const Program& program,
                               bool size_query, bool array_element) {
    if (!type) return false;
    if (type->kind == Type::Kind::Function ||
        (type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Void)) return true;
    if (type->kind == Type::Kind::Vector && type->scalable) return size_query || array_element;
    if (type->kind == Type::Kind::Array)
        return invalid_layout_query_type(type->element, program, size_query, true);
    if (type->kind == Type::Kind::Record)
        return !program.record_definition(type->nominal_key());
    // In particular, pointers do not require a complete or fixed-size pointee.
    return false;
}

bool signed_integer_type(const TypePtr& type) {
    if (!type || type->kind != Type::Kind::Builtin) return false;
    return type->builtin == BuiltinType::I8 ||
           type->builtin == BuiltinType::I16 ||
           type->builtin == BuiltinType::I32 ||
           type->builtin == BuiltinType::I64 ||
           type->builtin == BuiltinType::I128 ||
           type->builtin == BuiltinType::Iptr;
}

IntegerType evaluation_integer_type(const TypePtr& type, unsigned address_bits) {
    auto bits = type_bits(type);
    if (type && (type->kind == Type::Kind::Pointer ||
        (type->kind == Type::Kind::Builtin &&
         (type->builtin == BuiltinType::Iptr || type->builtin == BuiltinType::Uptr ||
          type->builtin == BuiltinType::Label))))
        bits = address_bits;
    return {bits, signed_integer_type(type),
            type && type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Bool};
}

std::optional<std::uint32_t> fixed_array_bound_value(Expr::IntegerConstant value, unsigned address_bits) {
    const auto integer = evaluation_integer_type(builtin_type(value.type), address_bits);
    if (integer_negative(value.value, integer) || value.value.high || !value.value.low ||
        value.value.low > std::numeric_limits<std::uint32_t>::max()) return {};
    return static_cast<std::uint32_t>(value.value.low);
}

std::string literal_suffix(const TypePtr& type) {
    if (!type || type->kind != Type::Kind::Builtin) return "u128";
    switch (type->builtin) {
    case BuiltinType::I8: return "i8";
    case BuiltinType::U8: return "u8";
    case BuiltinType::I16: return "i16";
    case BuiltinType::U16: return "u16";
    case BuiltinType::I32: return "i32";
    case BuiltinType::U32: return "u32";
    case BuiltinType::I64: return "i64";
    case BuiltinType::U64: return "u64";
    case BuiltinType::I128: return "i128";
    case BuiltinType::U128: return "u128";
    case BuiltinType::Iptr: return "iptr";
    case BuiltinType::Uptr: return "uptr";
    case BuiltinType::Bool: return "u8";
    default: return "u128";
    }
}

const Expr* first_unrepresentable_literal(const Expr& root, unsigned address_bits) {
    const Expr* found = nullptr;
    visit_source_expressions(&root, [&](const Expr& node) {
        if (!found && source_literal_error(node, address_bits)) found = &node;
    });
    return found;
}

void validate_numeric_literal(const Expr& node, unsigned address_bits, Diagnostics& diagnostics) {
    if (const auto* reason = source_literal_error(node, address_bits))
        diagnostics.error(node.location, literal_diagnostic(node, reason));
}

} // namespace cross
