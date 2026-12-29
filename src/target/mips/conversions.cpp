// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/conversions.hpp"

#include "middle/mir.hpp"

#include <utility>

namespace cross::mips {
namespace {

using namespace mir;
using B = BinaryOperation;
using C = CastOperation;

unsigned scalar_bits(const hir::Module& hir, hir::TypeId type) {
    switch (hir.type(type).builtin) {
    case BuiltinType::I8: case BuiltinType::U8: return 8;
    case BuiltinType::I16: case BuiltinType::U16: return 16;
    case BuiltinType::I32: case BuiltinType::U32: case BuiltinType::F32: return 32;
    case BuiltinType::I64: case BuiltinType::U64: case BuiltinType::F64: return 64;
    case BuiltinType::Iptr: case BuiltinType::Uptr: case BuiltinType::Fptr: return hir.address_bits;
    default: return 0;
    }
}

struct FloatFormat {
    unsigned width, fraction, bias;
    std::uint64_t power(unsigned exponent) const {
        return (std::uint64_t{bias} + exponent) << fraction;
    }
    std::uint64_t sign() const { return std::uint64_t{1} << (width - 1); }
    std::uint64_t unit() const { return std::uint64_t{1} << fraction; }
};

class ConversionExpansion {
public:
    ConversionExpansion(ManagedFunction& function, const hir::Module& hir, const Subtarget& subtarget)
        : function_(function), hir_(hir), subtarget_(subtarget),
          boolean_(type(BuiltinType::Bool)), u32_(type(BuiltinType::U32)), u64_(type(BuiltinType::U64)),
          i32_(type(BuiltinType::I32)), i64_(type(BuiltinType::I64)), f64_(type(BuiltinType::F64)) {}

    bool run() {
        bool changed = false;
        for (auto& block : function_.blocks) {
            std::vector<ValueId> values;
            values.reserve(block.values.size());
            output_ = &values;
            for (const auto id : block.values) {
                if (function_.values[id.value].kind == ValueKind::Cast) {
                    const auto original = function_.values[id.value];
                    location_ = original.location;
                    inline_site_ = original.inline_site;
                    if (expand(original)) {
                        // Keep the original definition for the uses and for debug bindings.
                        auto result = std::move(function_.values.back());
                        function_.values.pop_back();
                        values.pop_back();
                        result.id = id;
                        result.effect_input = original.effect_input;
                        result.effect_output = original.effect_output;
                        function_.values[id.value] = std::move(result);
                        changed = true;
                    }
                }
                values.push_back(id);
            }
            block.values = std::move(values);
        }
        return changed;
    }

private:
    hir::TypeId type(BuiltinType kind) const { return *hir_.builtin(kind); }
    ValueId add(ManagedValue value) {
        const ValueId id{static_cast<std::uint32_t>(function_.values.size())};
        value.id = id;
        value.location = location_;
        value.inline_site = inline_site_;
        function_.values.push_back(std::move(value));
        output_->push_back(id);
        return id;
    }
    hir::TypeId type_of(ValueId id) const { return function_.values[id.value].type; }
    ValueId cast(C op, hir::TypeId type, ValueId operand) {
        return add({.operands = {operand}, .type = type, .kind = ValueKind::Cast, .cast = op});
    }
    // An expansion computes in plain types. The value it replaces can have a
    // qualified one, which the phis that read it repeat.
    ValueId as(hir::TypeId type, ValueId value) {
        return type_of(value) == type ? value : cast(C::Reinterpret, type, value);
    }
    ValueId constant(hir::TypeId type, std::uint64_t bits) {
        return add({.integer = bits, .type = type, .kind = ValueKind::ConstantInteger});
    }
    ValueId floating(hir::TypeId type, std::uint64_t bits) {
        return add({.integer = bits, .type = type, .kind = ValueKind::ConstantFloating});
    }
    ValueId binary(B op, hir::TypeId type, ValueId left, ValueId right) {
        return add({.operands = {left, right}, .type = type, .kind = ValueKind::Binary, .binary = op});
    }
    ValueId bin(B op, ValueId left, ValueId right) {
        return binary(op, type_of(left), left, right);
    }
    ValueId imm(B op, ValueId left, std::uint64_t right) {
        return bin(op, left, constant(type_of(left), right));
    }
    ValueId test(B op, ValueId left, std::uint64_t right) {
        return binary(op, boolean_, left, constant(type_of(left), right));
    }
    ValueId select(ValueId condition, ValueId yes, ValueId no) {
        return add({.operands = {condition, yes, no},
                    .type = type_of(yes), .kind = ValueKind::Select});
    }

    // With a long conversion, each unsigned word is itself a small signed
    // long. Otherwise a double's mantissa can encode the whole word exactly.
    ValueId unsigned_word_as_double(ValueId word) {
        const auto extended = cast(C::ZeroExtend, u64_, word);
        if (has_long_conversion(subtarget_))
            return cast(C::SignedIntegerToFloat, f64_, cast(C::Reinterpret, i64_, extended));
        const auto image = imm(B::BitOr, extended, 0x4330000000000000ULL);
        const auto value = cast(C::Reinterpret, f64_, image);
        return bin(B::Subtract, value, floating(f64_, 0x4330000000000000ULL));
    }

    ValueId compose_double(ValueId input, bool signed_input) {
        const auto low = cast(C::Truncate, u32_, input);
        const auto shifted = imm(B::ShiftRightLogical, input, 32);
        const auto high = cast(C::Truncate, signed_input ? i32_ : u32_, shifted);
        const auto upper = signed_input ? cast(C::SignedIntegerToFloat, f64_, high)
                                        : unsigned_word_as_double(high);
        const auto scaled = bin(B::Multiply, upper, floating(f64_, 0x41f0000000000000ULL));
        return bin(B::Add, scaled, unsigned_word_as_double(low));
    }

    ValueId to_single_with_words(ValueId input, hir::TypeId result, bool signed_input) {
        const auto bits = cast(C::Reinterpret, u64_, input);
        const auto negative = signed_input ? test(B::UnsignedGreaterEqual, bits, 1ULL << 63)
                                           : constant(boolean_, 0);
        const auto zero = constant(u64_, 0);
        const auto magnitude = signed_input ? select(negative, bin(B::Subtract, zero, bits), bits) : bits;
        const auto leading = add({.operands = {magnitude}, .type = u64_, .kind = ValueKind::Intrinsic,
                                  .intrinsic = IntrinsicOperation::Clz});
        // Preserve 31 bits and the sticky bit needed for single precision.
        const auto fits = test(B::UnsignedLess, leading, 33);
        const auto shift = select(fits, bin(B::Subtract, constant(u64_, 33), leading), zero);
        const auto reduced = bin(B::ShiftRightLogical, magnitude, shift);
        const auto lost = binary(B::NotEqual, boolean_, bin(B::ShiftLeft, reduced, shift), magnitude);
        const auto jammed = bin(B::BitOr, reduced, cast(C::ZeroExtend, u64_, lost));
        auto word = cast(C::Truncate, i32_, jammed);
        if (signed_input)
            word = select(negative, bin(B::Subtract, constant(i32_, 0), word), word);
        const auto rounded = cast(C::SignedIntegerToFloat, result, word);
        const auto scale = imm(B::ShiftLeft, cast(C::Truncate, u32_, shift), 23);
        return cast(C::Reinterpret, result, bin(B::Add, cast(C::Reinterpret, u32_, rounded), scale));
    }

    ValueId to_float(ValueId input, hir::TypeId result, FloatFormat format, bool signed_input) {
        const auto limit = long_conversion_limit(subtarget_, true);
        if (!has_long_conversion(subtarget_)) {
            if (subtarget_.has_feature(Feature::SingleFloat))
                return to_single_with_words(input, result, signed_input);
            if (format.width == 64) return as(result, compose_double(input, signed_input));
            // Make the intermediate double exact. At this magnitude an
            // 11-bit sticky reduction is well below the single's rounding bit.
            const auto bits = cast(C::Reinterpret, u64_, input);
            const auto offset = signed_input ? imm(B::Add, bits, 1ULL << 53) : bits;
            const auto large = test(B::UnsignedGreaterEqual, offset, signed_input ? 1ULL << 54 : 1ULL << 53);
            const auto dropped = test(B::NotEqual, imm(B::BitAnd, bits, 2047), 0);
            const auto sticky = imm(B::ShiftLeft, cast(C::ZeroExtend, u64_, dropped), 11);
            const auto jammed = bin(B::BitOr, imm(B::BitAnd, bits, ~2047ULL), sticky);
            return cast(C::FloatTruncate, result, compose_double(select(large, jammed, bits), signed_input));
        }
        if (format.width == 64 && limit != 63) return as(result, compose_double(input, signed_input));

        // Convert once at the destination precision. Large inputs shift
        // down with a sticky low bit below the rounding position. Scaling
        // the rounded normal result back by the same power of two is exact.
        const unsigned amount = limit == 63 ? 1 : 64 - limit;
        const auto bits = cast(C::Reinterpret, u64_, input);
        const auto offset = signed_input ? imm(B::Add, bits, 1ULL << limit) : bits;
        const auto large = test(B::UnsignedGreaterEqual, offset, 1ULL << (limit + signed_input));
        const auto dropped = test(B::NotEqual, imm(B::BitAnd, bits, (1ULL << amount) - 1), 0);
        const auto shifted = imm(signed_input ? B::ShiftRightArithmetic : B::ShiftRightLogical, input, amount);
        const auto jammed = bin(B::BitOr, shifted, cast(C::ZeroExtend, type_of(input), dropped));
        const auto narrow = cast(C::Reinterpret, i64_, select(large, jammed, input));
        const auto rounded = cast(C::SignedIntegerToFloat, result, narrow);
        const auto raw_type = format.width == 32 ? u32_ : u64_;
        const auto scaled = constant(raw_type, amount);
        const auto adjustment = imm(B::ShiftLeft,
            select(large, scaled, constant(raw_type, 0)), format.fraction);
        if (prefer_integer_rescaling(subtarget_, format.width == 32)) {
            const auto image = bin(B::Add, cast(C::Reinterpret, raw_type, rounded), adjustment);
            return cast(C::Reinterpret, result, image);
        }
        const auto scale = cast(C::Reinterpret, result, imm(B::Add, adjustment, format.power(0)));
        return bin(B::Multiply, rounded, scale);
    }

    ValueId from_long(ValueId source, hir::TypeId result, FloatFormat format, bool signed_result) {
        const auto limit = long_conversion_limit(subtarget_, false);
        const auto raw_type = format.width == 32 ? u32_ : u64_;
        const auto raw = cast(C::Reinterpret, raw_type, source);
        if (limit == 63) {
            // The upper unsigned half has exponent 63 and every value is
            // an even integer. Halve it by changing the exponent, and
            // restore the low zero bit after TRUNC.L.
            const auto upper = test(B::Equal, imm(B::ShiftRightLogical, raw, format.fraction),
                                    format.bias + 63);
            const auto bias = imm(B::ShiftLeft, cast(C::ZeroExtend, raw_type, upper), format.fraction);
            const auto adjusted = cast(C::Reinterpret, type_of(source), bin(B::Subtract, raw, bias));
            const auto integer = cast(C::FloatToSignedInteger, i64_, adjusted);
            const auto value = cast(C::Reinterpret, result, integer);
            return bin(B::ShiftLeft, value, cast(C::ZeroExtend, u32_, upper));
        }

        const auto magnitude = imm(B::BitAnd, raw, format.sign() - 1);
        const auto negative = test(B::UnsignedGreaterEqual, raw, format.sign());
        const auto exponent = imm(B::ShiftRightLogical, magnitude, format.fraction);
        const auto large = test(B::UnsignedGreaterEqual, magnitude, format.power(limit));
        // For signed conversion, +2^63 is invalid but -2^63 is exact.
        // Builder calls stay out of one argument list: argument evaluation
        // order would otherwise depend on the host compiler.
        ValueId upper;
        if (signed_result) {
            const auto negative_fits = test(B::UnsignedLessEqual, magnitude, format.power(63));
            upper = select(negative, negative_fits, test(B::UnsignedLess, magnitude, format.power(63)));
        } else {
            const auto never = constant(boolean_, 0);
            upper = select(negative, never, test(B::UnsignedLess, magnitude, format.power(64)));
        }
        const auto use_bits = bin(B::BitAnd, large, upper);
        const auto point = format.bias + format.fraction;
        const bool native_long = has_long_conversion(subtarget_);
        const auto signed_type = native_long ? i64_ : i32_;
        if (limit > format.fraction) {
            // A large valid input is integral. Rebase its exponent so that
            // the entire significand is an integer within the hardware range.
            const auto rebased = imm(B::Subtract, exponent, point);
            const auto shift = select(use_bits, rebased, constant(raw_type, 0));
            const auto adjusted = bin(B::Subtract, raw, imm(B::ShiftLeft, shift, format.fraction));
            const auto input = cast(C::Reinterpret, type_of(source), adjusted);
            auto converted = cast(C::FloatToSignedInteger, signed_type, input);
            if (!native_long) converted = cast(C::SignExtend, i64_, converted);
            return bin(B::ShiftLeft, cast(C::Reinterpret, result, converted), shift);
        }

        const auto mantissa = imm(B::BitOr, imm(B::BitAnd, raw, format.unit() - 1), format.unit());
        const auto significand = format.width == 32 ? cast(C::ZeroExtend, u64_, mantissa) : mantissa;
        const auto left = imm(B::BitAnd, imm(B::Subtract, exponent, point), 63);
        auto integer = bin(B::ShiftLeft, significand, left);
        auto witness = constant(raw_type, 0);
        if (limit < format.fraction) {
            const auto right = imm(B::BitAnd, bin(B::Subtract, constant(raw_type, point), exponent), 63);
            const auto small = test(B::UnsignedLess, exponent, point);
            const auto truncated = bin(B::ShiftRightLogical, significand, right);
            integer = select(small, truncated, integer);
            const auto discarded = binary(B::NotEqual, boolean_, bin(B::ShiftLeft, truncated, right), significand);
            const auto inexact = bin(B::BitAnd, small, discarded);
            witness = select(inexact, constant(raw_type, std::uint64_t{format.bias - 1} << format.fraction), witness);
        }
        if (signed_result) integer = select(negative, bin(B::Subtract, constant(u64_, 0), integer), integer);
        const auto input = cast(C::Reinterpret, type_of(source), select(use_bits, witness, raw));
        auto converted = cast(C::FloatToSignedInteger, signed_type, input);
        if (!native_long) converted = cast(C::SignExtend, i64_, converted);
        return cast(C::Reinterpret, result, select(use_bits, integer, cast(C::Reinterpret, u64_, converted)));
    }

    // Without doubles, a half-integer near 2^23 has no representable
    // fraction below one half. Truncate its significand in a GPR and
    // convert 0.25 to raise Inexact. Leave exceptional inputs to CVT.W.S.
    ValueId mips1_single_word(ValueId source, hir::TypeId result, bool signed_result) {
        const auto raw = cast(C::Reinterpret, u32_, source);
        const auto exponent = imm(B::BitAnd, imm(B::ShiftRightLogical, raw, 23), 255);
        const auto significand = imm(B::BitOr, imm(B::BitAnd, raw, 0x7fffff), 0x800000);
        const auto drop = imm(B::BitAnd, bin(B::Subtract, constant(u32_, 150), exponent), 31);
        const auto whole = bin(B::ShiftRightLogical, significand, drop);
        const auto fraction = binary(B::NotEqual, boolean_, bin(B::ShiftLeft, whole, drop), significand);
        const auto small = test(B::UnsignedLess, imm(B::Subtract, exponent, 127), 23);
        const auto truncate = bin(B::BitAnd, small, fraction);
        const auto below_one = test(B::UnsignedLess, imm(B::Subtract, exponent, 1), 126);
        const auto negative = test(B::UnsignedGreaterEqual, raw, 0x80000000);
        const auto zero = constant(u32_, 0);
        const auto magnitude = select(truncate, whole, zero);
        auto adjustment = select(negative, bin(B::Subtract, zero, magnitude), magnitude);
        const auto inexact = bin(B::BitOr, below_one, truncate);
        auto prepared = select(inexact, constant(u32_, 0x3e800000), raw);
        if (!signed_result && scalar_bits(hir_, result) == 32) {
            // The upper unsigned half contains only integral values.
            const auto upper = test(B::Equal, imm(B::ShiftRightLogical, raw, 23), 158);
            adjustment = select(upper, imm(B::ShiftLeft, significand, 8), adjustment);
            prepared = select(upper, zero, prepared);
        }
        const auto input = cast(C::Reinterpret, type_of(source), prepared);
        const auto converted = cast(C::FloatToSignedInteger, i32_, input);
        const auto sum = bin(B::Add, adjustment, cast(C::Reinterpret, u32_, converted));
        return cast(scalar_bits(hir_, result) == 32 ? C::Reinterpret : C::Truncate, result, sum);
    }

    ValueId mips1_word(ValueId source, hir::TypeId result, unsigned bits, bool signed_result) {
        if (bits == 32 && subtarget_.has_feature(Feature::SingleFloat))
            return mips1_single_word(source, result, signed_result);
        const auto input = bits == 32 ? cast(C::FloatExtend, f64_, source) : source;
        auto raw = cast(C::Reinterpret, u64_, input);
        std::optional<ValueId> upper_word;
        if (!signed_result && scalar_bits(hir_, result) == 32) {
            const auto offset_raw = imm(B::Subtract, raw, 0x41e0000000000000ULL);
            upper_word = test(B::UnsignedLess, offset_raw, 0x0010000000000000ULL);
            const auto bias = constant(u64_, 0x41e0000000000000ULL);
            const auto upper = cast(C::Reinterpret, f64_, select(*upper_word, raw, bias));
            const auto adjusted = bin(B::Subtract, upper, floating(f64_, 0x41e0000000000000ULL));
            raw = select(*upper_word, cast(C::Reinterpret, u64_, adjusted), raw);
        }

        // CVT.W rounds to nearest in the default environment. For a
        // nonintegral normal, retain a tiny fraction below one half so
        // CVT.W returns the truncation and still raises Inexact. Zero,
        // denormals, NaNs and infinities keep their instruction behavior.
        const auto magnitude = imm(B::BitAnd, raw, 0x7fffffffffffffffULL);
        const auto exponent = imm(B::ShiftRightLogical, magnitude, 52);
        const auto drop = imm(B::BitAnd, bin(B::Subtract, constant(u64_, 1023 + 52), exponent), 63);
        const auto cleared = bin(B::ShiftLeft, bin(B::ShiftRightLogical, raw, drop), drop);
        const auto fraction = binary(B::NotEqual, boolean_, cleared, raw);
        const auto scrubbed = bin(B::BitOr, cleared, cast(C::ZeroExtend, u64_, fraction));
        const auto within_word = test(B::UnsignedLess, imm(B::Subtract, exponent, 1023), 32);
        const auto below_one = test(B::UnsignedLess, imm(B::Subtract, exponent, 1), 1022);
        const auto prepared = select(within_word, scrubbed,
            select(below_one, constant(u64_, 0x3fd0000000000000ULL), raw));
        const auto converted = cast(C::FloatToSignedInteger, i32_, cast(C::Reinterpret, f64_, prepared));
        if (upper_word) {
            const auto flag = imm(B::ShiftLeft, cast(C::ZeroExtend, u32_, *upper_word), 31);
            return as(result, bin(B::BitOr, cast(C::Reinterpret, u32_, converted), flag));
        }
        const auto output_bits = scalar_bits(hir_, result);
        return cast(output_bits == 32 ? C::Reinterpret : C::Truncate, result, converted);
    }

    std::optional<ValueId> expand(const ManagedValue& value) {
        const auto source = value.operands.front();
        const auto source_bits = scalar_bits(hir_, type_of(source));
        const auto result_bits = scalar_bits(hir_, value.type);
        const auto format = [](unsigned bits) {
            return bits == 32 ? FloatFormat{32, 23, 127} : FloatFormat{64, 52, 1023};
        };
        if ((value.cast == C::SignedIntegerToFloat || value.cast == C::UnsignedIntegerToFloat) &&
            subtarget_.has_feature(Feature::Mips3) && source_bits == 64 &&
            (result_bits == 32 || result_bits == 64)) {
            const bool sign = value.cast == C::SignedIntegerToFloat;
            if (!sign || long_conversion_limit(subtarget_, true) < 63)
                return to_float(source, value.type, format(result_bits), sign);
        }
        if ((value.cast == C::FloatToSignedInteger || value.cast == C::FloatToUnsignedInteger) &&
            (source_bits == 32 || source_bits == 64)) {
            const bool sign = value.cast == C::FloatToSignedInteger;
            if (!subtarget_.has_feature(Feature::Mips2) && result_bits && result_bits <= 32)
                return mips1_word(source, value.type, source_bits, sign);
            if (subtarget_.has_feature(Feature::Mips3) && result_bits == 64 &&
                (!sign || long_conversion_limit(subtarget_, false) < 63))
                return from_long(source, value.type, format(source_bits), sign);
        }
        return std::nullopt;
    }

    ManagedFunction& function_;
    const hir::Module& hir_;
    const Subtarget& subtarget_;
    hir::TypeId boolean_, u32_, u64_, i32_, i64_, f64_;
    SourceLocation location_;
    std::optional<InlineSiteId> inline_site_;
    std::vector<ValueId>* output_{};
};

} // namespace

bool expand_scalar_conversions(mir::ManagedFunction& function, const hir::Module& hir,
                               const Subtarget& subtarget) {
    if (!subtarget.has_feature(Feature::HardFloat) ||
        (subtarget.has_feature(Feature::Mips2) && !subtarget.has_feature(Feature::Mips3))) return false;
    return ConversionExpansion(function, hir, subtarget).run();
}

} // namespace cross::mips
