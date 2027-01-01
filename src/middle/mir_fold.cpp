// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_fold.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool constant_integer(const ManagedValue& value, UInt128 expected) {
    return value.kind == ValueKind::ConstantInteger &&
           UInt128{value.integer, value.integer_high} == expected;
}

void make_integer_constant(ManagedValue& value, UInt128 integer) {
    value.kind = ValueKind::ConstantInteger;
    value.integer = integer.low;
    value.integer_high = integer.high;
    value.operands.clear();
    value.incoming.clear();
}

bool fold_literal_cast(ManagedValue& value, const hir::Module& module,
                       CastOperation operation, const ManagedValue& input) {
    // A vector is a view of its bits, no integer constant itself.
    if (input.kind != ValueKind::ConstantInteger || vector_type(module, value.type)) return false;
    const auto folded = fold_integer_cast(
        operation, {input.integer, input.integer_high},
        type_bits(module, input.type), type_bits(module, value.type));
    if (!folded) return false;
    make_integer_constant(value, *folded);
    return true;
}

ManagedValue make_cast(const ManagedFunction& function, const hir::Module& module,
                       hir::TypeId type, CastOperation operation, ValueId operand) {
    ManagedValue value;
    value.type = type;
    const auto& input = function.values[operand.value];
    if (integer_type(module, type) && integer_type(module, input.type) &&
        fold_literal_cast(value, module, operation, input)) {
        return value;
    }
    value.kind = ValueKind::Cast;
    value.cast = operation;
    value.operands = {operand};
    return value;
}

// An integer conversion of a `source_bits`-wide constant.
std::optional<UInt128> fold_integer_cast(CastOperation cast, UInt128 value,
                                         unsigned source_bits,
                                         unsigned target_bits) {
    if (source_bits == 0 || target_bits == 0) return std::nullopt;
    value = mask_to(value, source_bits);
    if (cast == CastOperation::SignExtend && bit(value, source_bits - 1U)) {
        value = bit_or(value, bit_not(mask_to(bit_not(UInt128{}), source_bits)));
    } else if (cast != CastOperation::ZeroExtend &&
               cast != CastOperation::Truncate &&
               cast != CastOperation::Reinterpret &&
               cast != CastOperation::SignExtend) {
        return std::nullopt;
    }
    return mask_to(value, target_bits);
}

std::optional<UInt128> folded_integer_constant(
    const ManagedFunction& function, const hir::Module& hir_module,
    ValueId id) {
    if (id.value >= function.values.size()) return std::nullopt;
    const auto& value = function.values[id.value];
    const auto bits = type_bits(hir_module, value.type);
    if (bits == 0) return std::nullopt;
    if (value.kind == ValueKind::ConstantInteger) {
        return mask_to(UInt128{value.integer, value.integer_high}, bits);
    }
    if ((value.kind != ValueKind::Cast && value.kind != ValueKind::Unary) ||
        value.operands.size() != 1) {
        return std::nullopt;
    }
    const auto source_id = value.operands.front();
    if (source_id.value >= function.values.size()) return std::nullopt;
    const auto folded = folded_integer_constant(function, hir_module, source_id);
    if (!folded) return std::nullopt;
    if (value.kind == ValueKind::Unary) {
        if (value.unary == UnaryOperation::Negate)
            return mask_to(negate(*folded), bits);
        if (value.unary == UnaryOperation::BitNot)
            return mask_to(bit_not(*folded), bits);
        return *folded == UInt128{} ? UInt128{1} : UInt128{};
    }
    return fold_integer_cast(
        value.cast, *folded,
        type_bits(hir_module, function.values[source_id.value].type), bits);
}

std::optional<UInt128> fold_integer_binary(BinaryOperation operation,
                                           UInt128 left, UInt128 right,
                                           unsigned bits) {
    if (bits == 0) return std::nullopt;
    left = mask_to(left, bits);
    right = mask_to(right, bits);
    const auto sign = shift_left(UInt128{1}, bits - 1U);
    // Flipping the sign bit makes unsigned order signed order.
    const auto ordered = [&](UInt128 value) { return bit_xor(value, sign); };
    const auto magnitude = [&](UInt128 value) {
        return bit(value, bits - 1U) ? mask_to(negate(value), bits) : value;
    };
    const auto amount = static_cast<unsigned>(right.low % bits);
    switch (operation) {
    case BinaryOperation::Add: return mask_to(add(left, right), bits);
    case BinaryOperation::Subtract: return mask_to(subtract(left, right), bits);
    case BinaryOperation::Multiply: return mask_to(multiply(left, right), bits);
    case BinaryOperation::BitAnd: return bit_and(left, right);
    case BinaryOperation::BitOr: return bit_or(left, right);
    case BinaryOperation::BitXor: return bit_xor(left, right);
    case BinaryOperation::ShiftLeft:
        return mask_to(shift_left(left, amount), bits);
    case BinaryOperation::ShiftRightLogical: return shift_right(left, amount);
    case BinaryOperation::ShiftRightArithmetic: {
        auto shifted = shift_right(left, amount);
        if (bit(left, bits - 1U)) {
            shifted = bit_or(shifted,
                             bit_and(mask_to(bit_not(UInt128{}), bits),
                                     bit_not(mask_to(bit_not(UInt128{}),
                                                     bits - amount))));
        }
        return shifted;
    }
    case BinaryOperation::RotateLeft:
        return amount == 0 ? left
                           : mask_to(bit_or(shift_left(left, amount),
                                            shift_right(left, bits - amount)),
                                     bits);
    case BinaryOperation::RotateRight:
        return amount == 0 ? left
                           : mask_to(bit_or(shift_right(left, amount),
                                            shift_left(left, bits - amount)),
                                     bits);
    case BinaryOperation::UnsignedDivide:
    case BinaryOperation::UnsignedRemainder: {
        if (right == UInt128{}) return std::nullopt;
        const auto [quotient, remainder] = divide(left, right);
        return operation == BinaryOperation::UnsignedDivide ? quotient
                                                            : remainder;
    }
    case BinaryOperation::SignedDivide:
    case BinaryOperation::SignedRemainder: {
        // Division by zero and the overflowing minimum / -1 stay.
        if (right == UInt128{} ||
            (left == sign && right == mask_to(bit_not(UInt128{}), bits))) {
            return std::nullopt;
        }
        auto [quotient, remainder] = divide(magnitude(left), magnitude(right));
        if (bit(left, bits - 1U) != bit(right, bits - 1U)) {
            quotient = negate(quotient);
        }
        if (bit(left, bits - 1U)) remainder = negate(remainder);
        return mask_to(operation == BinaryOperation::SignedDivide ? quotient
                                                                  : remainder,
                       bits);
    }
    case BinaryOperation::Equal: return UInt128{left == right ? 1U : 0U};
    case BinaryOperation::NotEqual: return UInt128{left == right ? 0U : 1U};
    case BinaryOperation::UnsignedLess: return UInt128{left < right ? 1U : 0U};
    case BinaryOperation::UnsignedLessEqual:
        return UInt128{right < left ? 0U : 1U};
    case BinaryOperation::UnsignedGreater:
        return UInt128{right < left ? 1U : 0U};
    case BinaryOperation::UnsignedGreaterEqual:
        return UInt128{left < right ? 0U : 1U};
    case BinaryOperation::SignedLess:
        return UInt128{ordered(left) < ordered(right) ? 1U : 0U};
    case BinaryOperation::SignedLessEqual:
        return UInt128{ordered(right) < ordered(left) ? 0U : 1U};
    case BinaryOperation::SignedGreater:
        return UInt128{ordered(right) < ordered(left) ? 1U : 0U};
    case BinaryOperation::SignedGreaterEqual:
        return UInt128{ordered(left) < ordered(right) ? 0U : 1U};
    default: return std::nullopt;
    }
}

namespace {

std::optional<floating::Format> floating_format(const hir::Module& module,
                                                hir::TypeId id) {
    if (!floating_type(module, id)) return std::nullopt;
    switch (type_bits(module, id)) {
    case 32: return floating::Format::Binary32;
    case 64: return floating::Format::Binary64;
    case 80: return floating::Format::Extended80;
    case 128: return floating::Format::Binary128;
    default: return std::nullopt;
    }
}

std::optional<floating::Value> floating_constant_value(
    const ManagedFunction& function, const hir::Module& module, ValueId id) {
    const auto& value = function.values[id.value];
    const auto format = floating_format(module, value.type);
    if (value.kind != ValueKind::ConstantFloating || !format) return std::nullopt;
    return floating::Value{UInt128{value.integer, value.integer_high}, *format};
}

void make_floating_constant(ManagedValue& value, floating::Value result) {
    value.kind = ValueKind::ConstantFloating;
    value.integer = result.bits.low;
    value.integer_high = result.bits.high;
    value.operands.clear();
}

} // namespace

// Replaces x / d by x * (1 / d) when 1 / d is exact, finite, and normal, so
// that d is a power of two: both have the same exact value, hence the same
// rounded result and exceptions, and neither constant is a denormal
// operand. This holds in every floating environment.
bool reduce_floating_divisions(ManagedFunction& function,
                               const hir::Module& hir_module) {
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto& candidate = function.values[id.value];
            const auto divisor =
                candidate.kind == ValueKind::Binary &&
                        candidate.binary == BinaryOperation::SignedDivide &&
                        candidate.operands.size() == 2 &&
                        floating_type(hir_module, candidate.type)
                    ? floating_constant_value(function, hir_module,
                                              candidate.operands[1])
                    : std::nullopt;
            if (divisor && !floating::is_nan(*divisor) &&
                floating::nonzero(*divisor)) {
                floating::ExceptionSet raised{};
                const auto one = floating::from_integer(
                    UInt128{1}, 2, false, divisor->format);
                const auto reciprocal = floating::binary(
                    floating::Operation::Divide, one, *divisor,
                    divisor->format, floating::NanEncoding{},
                    &raised);
                if (raised == 0 && floating::nonzero(reciprocal)) {
                    ManagedValue constant;
                    constant.id = ValueId{
                        static_cast<std::uint32_t>(function.values.size())};
                    constant.location = candidate.location;
                    constant.inline_site = candidate.inline_site;
                    constant.type =
                        function.values[candidate.operands[1].value].type;
                    make_floating_constant(constant, reciprocal);
                    rewritten.push_back(constant.id);
                    function.values.push_back(std::move(constant));
                    auto& division = function.values[id.value];
                    division.binary = BinaryOperation::Multiply;
                    division.operands[1] = rewritten.back();
                    changed = true;
                }
            }
            rewritten.push_back(id);
        }
        block.values = std::move(rewritten);
    }
    return changed;
}

// Replaces x * 2 by x + x, which has the same value, NaN, and exceptions in
// every floating environment and needs neither the constant nor a multiplier.
bool reduce_floating_doublings(ManagedFunction& function, const hir::Module& module) {
    bool changed = false;
    for (auto& value : function.values) {
        if (value.kind != ValueKind::Binary || value.binary != BinaryOperation::Multiply ||
            value.operands.size() != 2) continue;
        const bool packed = vector_floating_type(module, value.type);
        const auto format = floating_format(module, packed ? *module.type(value.type).element : value.type);
        if (!format) continue;
        const auto two = floating::from_integer(UInt128{2}, 3, false, *format).bits;
        for (const unsigned i : {1U, 0U}) {
            const auto& factor = scalar_or_splat_lane(function, function.values[value.operands[i].value]);
            if (factor.kind != ValueKind::ConstantFloating ||
                UInt128{factor.integer, factor.integer_high} != two) continue;
            value.binary = BinaryOperation::Add;
            value.operands[i] = value.operands[1 - i];
            changed = true;
            break;
        }
    }
    return changed;
}

bool floating_zero(const ManagedValue& value, unsigned bits) {
    if (value.kind != ValueKind::ConstantFloating) return false;
    if (bits == 32) return (value.integer & 0x7fffffffU) == 0;
    if (bits == 64) {
        return (value.integer & 0x7fffffffffffffffULL) == 0;
    }
    if (bits == 80) {
        return value.integer == 0 &&
               (value.integer_high & 0x7fffU) == 0;
    }
    if (bits == 128) {
        return value.integer == 0 &&
               (value.integer_high & 0x7fffffffffffffffULL) == 0;
    }
    return false;
}

bool floating_one(const ManagedValue& value, unsigned bits) {
    if (value.kind != ValueKind::ConstantFloating) return false;
    if (bits == 32) {
        return value.integer_high == 0 &&
               value.integer == 0x3f800000U;
    }
    if (bits == 64) {
        return value.integer_high == 0 &&
               value.integer == 0x3ff0000000000000ULL;
    }
    if (bits == 80) {
        return value.integer == 0x8000000000000000ULL &&
               value.integer_high == 0x3fffU;
    }
    if (bits == 128) {
        return value.integer == 0 &&
               value.integer_high == 0x3fff000000000000ULL;
    }
    return false;
}

// These operations are exact, but a subnormal input can still trap or
// flush, and even a quiet NaN can raise Unimplemented on a legacy FPU.
bool permits_floating_identity(const ManagedFunction& function, const hir::Module& module,
                               hir::TypeId element, const floating::Environment& environment,
                               const floating::NanEncoding& encoding) {
    using floating::Exception;
    const auto operand = floating::exception_set(Exception::DenormalOperand);
    if (environment.flush_denormal_results && !(environment.traps & operand)) return false;
    if (exception_behavior(function, module, environment) == floating::ExceptionBehavior::Ignore)
        return true;
    const auto format = *floating_format(module, element);
    return !(environment.traps & (operand | floating::exception_set(Exception::Invalid) |
                                  floating::exception_set(Exception::Underflow))) &&
           encoding.propagation[static_cast<unsigned>(format)] != floating::NanPropagation::Unimplemented;
}

bool floating_identity(BinaryOperation operation, unsigned position,
                       const ManagedValue& constant, unsigned bits) {
    switch (operation) {
    case BinaryOperation::Add:
    case BinaryOperation::Subtract:
        return (position || operation == BinaryOperation::Add) && floating_zero(constant, bits) &&
               bit({constant.integer, constant.integer_high}, bits - 1) == (operation == BinaryOperation::Add);
    case BinaryOperation::Multiply:
    case BinaryOperation::SignedDivide:
        return (position || operation == BinaryOperation::Multiply) && floating_one(constant, bits);
    default: return false;
    }
}

namespace {

// Extending an arithmetic result and converting it back changes no bits
// apart from the explicit sign operation. A raw signaling NaN is different:
// conversion quiets it, but negation and absolute value need not.
bool narrow_floating_sign(ManagedValue& result, const ManagedFunction& function,
                          const hir::Module& module, const floating::Environment& environment) {
    if (result.kind != ValueKind::Cast || result.cast != CastOperation::FloatTruncate ||
        result.operands.size() != 1 || environment.flush_denormal_results ||
        traps_where_speculated(result, function, module, environment)) return false;
    const auto& sign = function.values[result.operands.front().value];
    if (!(sign.kind == ValueKind::Intrinsic && sign.intrinsic == IntrinsicOperation::Fabs) &&
        !(sign.kind == ValueKind::Unary && sign.unary == UnaryOperation::Negate)) return false;
    const auto& extend = function.values[sign.operands.front().value];
    if (extend.kind != ValueKind::Cast || extend.cast != CastOperation::FloatExtend) return false;
    const auto& input = function.values[extend.operands.front().value];
    if (input.type != result.type || !floating_type(module, input.type) ||
        type_bits(module, input.type) != 32 || type_bits(module, extend.type) != 64) return false;
    if (!(input.kind == ValueKind::Intrinsic && input.intrinsic == IntrinsicOperation::Sqrt) &&
        !(input.kind == ValueKind::Binary &&
          (input.binary == BinaryOperation::Add || input.binary == BinaryOperation::Subtract ||
           input.binary == BinaryOperation::Multiply || input.binary == BinaryOperation::SignedDivide)))
        return false;
    result.kind = sign.kind;
    result.cast = CastOperation::Reinterpret;
    result.intrinsic = sign.intrinsic;
    result.unary = sign.unary;
    result.operands.front() = input.id;
    return true;
}

} // namespace

bool fold_floating_identities(ManagedFunction& function, const hir::Module& module,
                              const floating::Environment& environment,
                              const floating::NanEncoding& encoding) {
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed;
    for (auto& value : function.values) {
        if (value.kind != ValueKind::Binary || value.operands.size() != 2) continue;
        const bool packed = vector_floating_type(module, value.type);
        if (!packed && !floating_type(module, value.type)) continue;
        const auto element = packed ? *module.type(value.type).element : value.type;
        replacements.rewrite(value);
        for (unsigned i : {1U, 0U}) {
            const auto& operand = function.values[value.operands[i].value];
            if (!floating_identity(value.binary, i, scalar_or_splat_lane(function, operand),
                                   type_bits(module, element)) ||
                !permits_floating_identity(function, module, element, environment, encoding)) continue;
            replacements.add(value.id, value.operands[1 - i]);
            removed.insert(value.id.value);
            break;
        }
    }
    if (!removed.empty()) {
        replacements.apply(function);
        remove_replaced_values(function, removed);
    }
    bool changed = !removed.empty();
    for (auto& value : function.values)
        changed |= narrow_floating_sign(value, function, module, environment);
    return changed;
}

// A negation leaves the factors of a product or quotient and the operands
// of a sum: -x * -y is x * y, a + -p is a - p, and a + -x * y is a - x * y.
// Each result and exception is that of the source operation; only a NaN may
// keep the sign that its operand had before the negation.
bool fold_floating_signs(ManagedFunction& function, const hir::Module& module) {
    const auto floating = [&](const ManagedValue& value) {
        return floating_type(module, value.type) || vector_floating_type(module, value.type);
    };
    const auto negation = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Unary && value.unary == UnaryOperation::Negate && floating(value);
    };
    if (std::ranges::none_of(function.values, negation)) return false;
    const UseLists uses(function);
    std::unordered_set<std::uint32_t> flipped;
    bool changed = false;
    // A conversion between qualified types of one format.
    const auto copied = [&](const ManagedValue& value) {
        if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret) return false;
        const auto& source = function.values[value.operands.front().value];
        return floating(value) && floating(source) && type_bits(module, value.type) == type_bits(module, source.type);
    };
    const auto negated = [&](ValueId operand) -> std::optional<ValueId> {
        while (copied(function.values[operand.value])) operand = function.values[operand.value].operands.front();
        const auto& value = function.values[operand.value];
        return negation(value) ? std::optional(value.operands.front()) : std::nullopt;
    };
    const auto positive = [&](ValueId& operand) {
        const auto source = negated(operand);
        if (source) operand = *source;
        changed |= source.has_value();
        return source.has_value();
    };
    // The value whose negation `operand` is, once its only user takes the
    // negation over.
    const auto opposite = [&](ValueId& operand) {
        if (positive(operand)) return true;
        std::vector<ValueId> path{operand};
        while (copied(function.values[path.back().value]))
            path.push_back(function.values[path.back().value].operands.front());
        auto& product = function.values[path.back().value];
        if (product.kind != ValueKind::Binary ||
            (product.binary != BinaryOperation::Multiply && product.binary != BinaryOperation::SignedDivide) ||
            std::ranges::any_of(path, [&](ValueId id) { return uses.uses(id).size() != 1; }) ||
            !(positive(product.operands[0]) || positive(product.operands[1]))) return false;
        for (const auto id : path) flipped.insert(id.value);
        return true;
    };
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            auto& value = function.values[id.value];
            if (value.kind != ValueKind::Binary || !floating(value)) continue;
            auto& left = value.operands[0];
            auto& right = value.operands[1];
            switch (value.binary) {
            case BinaryOperation::Multiply:
            case BinaryOperation::SignedDivide:
                if (negated(left) && negated(right)) (void)(positive(left) && positive(right));
                break;
            case BinaryOperation::Add:
                if (opposite(right)) {
                    value.binary = BinaryOperation::Subtract;
                } else if (opposite(left)) {
                    std::swap(left, right);
                    value.binary = BinaryOperation::Subtract;
                }
                break;
            case BinaryOperation::Subtract:
                if (opposite(right)) value.binary = BinaryOperation::Add;
                break;
            default: break;
            }
        }
    }
    if (!flipped.empty())
        discard_debug_values(function, [&](ValueId id) { return flipped.contains(id.value); });
    return changed;
}

void simplify_floating_math(ManagedFunction& function,
                            const hir::Module& hir_module,
                            const CompilerOptions& options,
                            const floating::NanEncoding& encoding) {
    std::unordered_set<std::uint32_t> removed;
    ValueReplacements replacements;
    for (auto& value : function.values) {
        replacements.rewrite(value);
        if (value.kind != ValueKind::Binary || value.operands.size() != 2) {
            continue;
        }
        const auto left_id = value.operands[0];
        const auto right_id = value.operands[1];
        const auto& left = function.values[left_id.value];
        const auto& right = function.values[right_id.value];
        const bool packed = vector_floating_type(hir_module, left.type);
        // An identity replaces the operation by a value computed without
        // it, which `maytrap` and `strict` do not allow where the
        // environment traps what it may raise.
        if ((!packed && !floating_type(hir_module, left.type)) ||
            left.type != right.type ||
            traps_where_speculated(value, function, hir_module,
                                   options.floating_environment)) {
            continue;
        }
        if (!packed && options.finite_math_only && left_id == right_id) {
            std::optional<bool> folded;
            switch (value.binary) {
            case BinaryOperation::Equal:
            case BinaryOperation::SignedLessEqual:
            case BinaryOperation::SignedGreaterEqual:
                folded = true;
                break;
            case BinaryOperation::NotEqual:
            case BinaryOperation::SignedLess:
            case BinaryOperation::SignedGreater:
                folded = false;
                break;
            default: break;
            }
            if (folded) {
                value.kind = ValueKind::ConstantInteger;
                value.integer = *folded ? 1U : 0U;
                value.integer_high = 0;
                value.operands.clear();
                continue;
            }
        }
        if (packed ? !vector_floating_type(hir_module, value.type)
                   : !floating_type(hir_module, value.type)) continue;
        const auto element = packed ? *hir_module.type(value.type).element : value.type;
        if (!permits_floating_identity(function, hir_module, element,
                                       options.floating_environment, encoding)) continue;
        const auto bits = type_bits(hir_module, element);
        const auto& left_constant = scalar_or_splat_lane(function, left);
        const auto& right_constant = scalar_or_splat_lane(function, right);
        std::optional<ValueId> replacement;
        switch (value.binary) {
        case BinaryOperation::Add:
            if (!options.signed_zeros) {
                if (floating_zero(left_constant, bits)) replacement = right_id;
                else if (floating_zero(right_constant, bits)) replacement = left_id;
            }
            break;
        case BinaryOperation::Subtract:
            if (!options.signed_zeros && floating_zero(right_constant, bits)) {
                replacement = left_id;
            }
            break;
        case BinaryOperation::Multiply:
            if (options.finite_math_only && !options.signed_zeros &&
                       floating_zero(left_constant, bits)) {
                replacement = left_id;
            } else if (options.finite_math_only && !options.signed_zeros &&
                       floating_zero(right_constant, bits)) {
                replacement = right_id;
            }
            break;
        default: break;
        }
        if (!replacement || *replacement == value.id) continue;
        replacements.add(value.id, *replacement);
        removed.insert(value.id.value);
    }
    replacements.apply(function);
    remove_replaced_values(function, removed);
}

namespace {

// Whether two addresses are equal, where their names settle it: those of one
// object or function, or null and what no linker may leave undefined.
std::optional<bool> known_address_equality(const hir::Module& module, const ManagedValue& left,
                                           const ManagedValue& right) {
    const auto null = [&](const ManagedValue& value) {
        return value.kind == ValueKind::ConstantInteger && !value.integer && !value.integer_high;
    };
    const auto placed = [](const auto& entity) {
        return !entity.weak && !entity.alias_target && !entity.weakref_target && !entity.fixed_address;
    };
    const auto defined = [&](const ManagedValue& value) {
        return value.kind == ValueKind::FunctionAddress ? placed(module.function(*value.callee))
            : value.kind == ValueKind::GlobalAddress ? placed(module.object(*value.object))
            : value.kind == ValueKind::SlotAddress;
    };
    if (null(right) ? defined(left) : null(left) && defined(right)) return false;
    if (left.kind != right.kind) return std::nullopt;
    if ((left.kind == ValueKind::FunctionAddress && left.callee == right.callee) ||
        (left.kind == ValueKind::GlobalAddress && left.object == right.object) ||
        (left.kind == ValueKind::SlotAddress && left.slot == right.slot)) return true;
    return std::nullopt;
}

// Folds a floating operation on constants with the evaluator that
// translation-time evaluation uses, so that the constant is the run-time
// value. The operation stays when the environment traps an exception it
// raises, when both operands are NaNs (selection may commute an instruction
// whose NaN result follows operand order), and, under flushing, when its
// result is tiny: targets detect tininess before or after rounding.
bool fold_floating_operation(ManagedValue& value,
                             const ManagedFunction& function,
                             const hir::Module& hir_module,
                             const floating::Environment& environment,
                             floating::NanEncoding encoding) {
    using floating::Exception;
    floating::ExceptionSet raised{};
    const auto exact = [&] {
        return !(environment.flush_denormal_results &&
                 (raised & floating::exception_set(Exception::Underflow))) &&
               !floating::trap(environment, raised);
    };
    const auto fold_floating = [&](floating::Value result) {
        if (!exact()) return false;
        make_floating_constant(value, result);
        return true;
    };
    const auto fold_integer = [&](UInt128 result) {
        if (!exact()) return false;
        value.kind = ValueKind::ConstantInteger;
        value.integer = result.low;
        value.integer_high = result.high;
        value.operands.clear();
        return true;
    };
    const auto operand = [&](std::size_t index) {
        return index < value.operands.size()
            ? floating_constant_value(function, hir_module,
                                      value.operands[index])
            : std::nullopt;
    };
    const auto format = floating_format(hir_module, value.type);
    const auto bits = type_bits(hir_module, value.type);
    switch (value.kind) {
    case ValueKind::Unary: {
        const auto x = operand(0);
        if (value.unary != UnaryOperation::IsZero || !x) return false;
        // The truth value is a quiet comparison with zero.
        (void)floating::compare(floating::Comparison::NotEqual, *x,
                                floating::Value{UInt128{}, x->format},
                                encoding, &raised);
        return fold_integer(UInt128{floating::nonzero(*x) ? 0U : 1U});
    }
    case ValueKind::Binary: {
        const auto x = operand(0);
        const auto y = operand(1);
        if (!x || !y || x->format != y->format) return false;
        std::optional<floating::Comparison> comparison;
        std::optional<floating::Operation> arithmetic;
        switch (value.binary) {
        case BinaryOperation::Add: arithmetic = floating::Operation::Add; break;
        case BinaryOperation::Subtract:
            arithmetic = floating::Operation::Subtract;
            break;
        case BinaryOperation::Multiply:
            arithmetic = floating::Operation::Multiply;
            break;
        case BinaryOperation::SignedDivide:
            arithmetic = floating::Operation::Divide;
            break;
        case BinaryOperation::Equal:
            comparison = floating::Comparison::Equal;
            break;
        case BinaryOperation::NotEqual:
            comparison = floating::Comparison::NotEqual;
            break;
        case BinaryOperation::SignedLess:
            comparison = floating::Comparison::Less;
            break;
        case BinaryOperation::SignedLessEqual:
            comparison = floating::Comparison::LessEqual;
            break;
        case BinaryOperation::SignedGreater:
            comparison = floating::Comparison::Greater;
            break;
        case BinaryOperation::SignedGreaterEqual:
            comparison = floating::Comparison::GreaterEqual;
            break;
        default: return false;
        }
        if (comparison) {
            return fold_integer(UInt128{
                floating::compare(*comparison, *x, *y, encoding, &raised)
                    ? 1U : 0U});
        }
        if (format != x->format ||
            (floating::is_nan(*x) && floating::is_nan(*y))) {
            return false;
        }
        return fold_floating(floating::binary(*arithmetic, *x, *y, *format,
                                              encoding, &raised));
    }
    case ValueKind::Cast: {
        if (value.operands.size() != 1) return false;
        const auto& source = function.values[value.operands[0].value];
        const auto source_bits = type_bits(hir_module, source.type);
        const auto x = operand(0);
        switch (value.cast) {
        case CastOperation::FloatExtend:
        case CastOperation::FloatTruncate:
            if (!x || !format) return false;
            return fold_floating(
                floating::convert(*x, *format, encoding, &raised));
        case CastOperation::SignedIntegerToFloat:
        case CastOperation::UnsignedIntegerToFloat:
            if (source.kind != ValueKind::ConstantInteger || !format ||
                !integer_type(hir_module, source.type)) {
                return false;
            }
            return fold_floating(floating::from_integer(
                UInt128{source.integer, source.integer_high}, source_bits,
                value.cast == CastOperation::SignedIntegerToFloat, *format,
                &raised));
        case CastOperation::FloatToSignedInteger:
        case CastOperation::FloatToUnsignedInteger: {
            const auto& target = hir_module.type(value.type);
            if (!x || !integer_type(hir_module, value.type) ||
                target.builtin == BuiltinType::Bool) {
                return false;
            }
            const auto integer = floating::to_integer(
                *x, bits,
                value.cast == CastOperation::FloatToSignedInteger, &raised);
            return integer && fold_integer(mask_to(*integer, bits));
        }
        case CastOperation::Reinterpret:
            // Bit-preserving views between floating and integer types.
            if (bits != source_bits) return false;
            if (x && integer_type(hir_module, value.type)) {
                return fold_integer(mask_to(x->bits, bits));
            }
            if (format && (x || source.kind == ValueKind::ConstantInteger)) {
                make_floating_constant(
                    value, floating::Value{
                               mask_to(UInt128{source.integer,
                                               source.integer_high},
                                       bits),
                               *format});
                return true;
            }
            return false;
        default: return false;
        }
    }
    case ValueKind::Intrinsic: {
        const auto x = operand(0);
        if (!x || !format || x->format != *format) return false;
        switch (value.intrinsic) {
        case IntrinsicOperation::Sqrt:
            return fold_floating(floating::square_root(*x, encoding, &raised));
        // Sign operations and minNum/maxNum copy operand bits, NaNs
        // included, at run time too.
        case IntrinsicOperation::Fabs:
            make_floating_constant(value, floating::absolute(*x));
            return true;
        case IntrinsicOperation::Copysign:
        case IntrinsicOperation::Fmin:
        case IntrinsicOperation::Fmax: {
            const auto y = operand(1);
            if (!y || y->format != x->format) return false;
            if (value.intrinsic == IntrinsicOperation::Copysign) {
                make_floating_constant(value, floating::copy_sign(*x, *y));
                return true;
            }
            const auto result =
                value.intrinsic == IntrinsicOperation::Fmin
                    ? floating::min_num(*x, *y, encoding, &raised)
                    : floating::max_num(*x, *y, encoding, &raised);
            if (!exact()) return false;
            make_floating_constant(value, result);
            return true;
        }
        default: return false;
        }
    }
    default: return false;
    }
}

} // namespace

// Folds an integer operation, cast or selection whose operands decide it.
bool fold_constant_operation(ManagedValue& value, const ManagedFunction& function,
                                    const hir::Module& hir_module) {
    if (value.kind == ValueKind::Unary && value.operands.size() == 1) {
        const auto& operand = function.values[value.operands[0].value];
        if (operand.kind == ValueKind::ConstantFloating &&
            value.unary == UnaryOperation::Negate) {
            const auto bits = type_bits(hir_module, value.type);
            if (bits != 32 && bits != 64 && bits != 80 && bits != 128) {
                return false;
            }
            const auto folded = bit_xor(
                UInt128{operand.integer, operand.integer_high},
                shift_left(UInt128{1}, bits - 1U));
            value.integer = folded.low;
            value.integer_high = folded.high;
            value.kind = ValueKind::ConstantFloating;
            value.operands.clear();
            return true;
        }
        if (operand.kind != ValueKind::ConstantInteger) return false;
        const auto bits = type_bits(hir_module, value.type);
        const UInt128 input{operand.integer, operand.integer_high};
        UInt128 folded;
        if (value.unary == UnaryOperation::Negate) {
            folded = mask_to(negate(input), bits);
        } else if (value.unary == UnaryOperation::BitNot) {
            folded = mask_to(bit_not(input), bits);
        } else {
            folded = input == UInt128{} ? UInt128{1} : UInt128{};
        }
        value.integer = folded.low;
        value.integer_high = folded.high;
        value.kind = ValueKind::ConstantInteger;
        value.operands.clear();
        return true;
    } else if (value.kind == ValueKind::Cast &&
               value.operands.size() == 1) {
        const auto& operand = function.values[value.operands[0].value];
        if (!floating_type(hir_module, value.type) &&
            fold_literal_cast(value, hir_module, value.cast, operand)) return true;
    } else if (value.kind == ValueKind::Binary &&
               value.operands.size() == 2) {
        const auto& left = function.values[value.operands[0].value];
        const auto& right = function.values[value.operands[1].value];
        if (value.binary == BinaryOperation::Equal || value.binary == BinaryOperation::NotEqual) {
            if (const auto equal = known_address_equality(hir_module, left, right)) {
                value.integer = *equal == (value.binary == BinaryOperation::Equal);
                value.kind = ValueKind::ConstantInteger;
                value.operands.clear();
                return true;
            }
        }
        if (left.kind != ValueKind::ConstantInteger ||
            right.kind != ValueKind::ConstantInteger) {
            return false;
        }
        const auto bits = comparison(value.binary)
            ? type_bits(hir_module, left.type)
            : type_bits(hir_module, value.type);
        const auto folded = fold_integer_binary(
            value.binary, UInt128{left.integer, left.integer_high},
            UInt128{right.integer, right.integer_high}, bits);
        if (!folded) return false;
        value.integer = folded->low;
        value.integer_high = folded->high;
        value.kind = ValueKind::ConstantInteger;
        value.operands.clear();
        return true;
    } else if (value.kind == ValueKind::Select &&
               value.operands.size() == 3) {
        const auto& condition = function.values[value.operands[0].value];
        if (condition.kind != ValueKind::ConstantInteger) return false;
        const auto selected = value.operands[
            condition.integer || condition.integer_high ? 1 : 2];
        const auto& operand = function.values[selected.value];
        if (operand.kind == ValueKind::ConstantInteger ||
            operand.kind == ValueKind::ConstantFloating) {
            value.kind = operand.kind;
            value.integer = operand.integer;
            value.integer_high = operand.integer_high;
            value.operands.clear();
        } else {
            value.kind = ValueKind::Cast;
            value.cast = CastOperation::Reinterpret;
            value.operands = {selected};
        }
        return true;
    } else if (value.kind == ValueKind::Intrinsic &&
               bit_intrinsic_operation(value.intrinsic) &&
               value.operands.size() == 1) {
        const auto& operand = function.values[value.operands[0].value];
        if (operand.kind != ValueKind::ConstantInteger) return false;
        const auto bits = type_bits(hir_module, operand.type);
        const auto input = mask_to(
            UInt128{operand.integer, operand.integer_high}, bits);
        const auto folded =
            value.intrinsic == IntrinsicOperation::Bswap
                ? byte_swap(input, bits)
            : value.intrinsic == IntrinsicOperation::Clz
                ? UInt128{count_leading_zeros(input, bits)}
            : value.intrinsic == IntrinsicOperation::Ctz
                ? UInt128{count_trailing_zeros(input, bits)}
                : UInt128{population_count(input, bits)};
        value.integer = folded.low;
        value.integer_high = folded.high;
        value.kind = ValueKind::ConstantInteger;
        value.operands.clear();
        return true;
    }
    return false;
}

bool fold_constants(ManagedFunction& function,
                    const hir::Module& hir_module,
                    const floating::Environment& environment,
                    floating::NanEncoding encoding) {
    bool changed = false;
    for (auto& value : function.values) {
        if (fold_floating_operation(value, function, hir_module, environment,
                                    encoding)) {
            changed = true;
            continue;
        }
        changed |= fold_constant_operation(value, function, hir_module);
    }
    return changed;
}

} // namespace cross::mir
