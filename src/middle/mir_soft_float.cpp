// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"

#include "common/diagnostic.hpp"

#include <algorithm>

namespace cross::mir {
namespace {

using Binary = BinaryOperation;
using Cast = CastOperation;

struct Format {
    unsigned bits;
    unsigned fraction;
    int bias;
    bool extended() const { return bits == 80; }
    unsigned logical_bits() const { return bits - extended(); }
    UInt128 sign() const { return shift_left({1}, logical_bits() - 1); }
    UInt128 infinity() const { return shift_left({unsigned(2 * bias + 1)}, fraction); }
};

std::optional<Format> format(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin) return {};
    switch (type.builtin) {
    case BuiltinType::F32: return Format{32, 23, 127};
    case BuiltinType::F64: case BuiltinType::Fptr: return Format{64, 52, 1023};
    case BuiltinType::F80: return Format{80, 63, 16383};
    case BuiltinType::F128: return Format{128, 112, 16383};
    default: return {};
    }
}

floating::Format ieee_format(Format f) {
    return f.bits == 32 ? floating::Format::Binary32 :
           f.bits == 64 ? floating::Format::Binary64 :
           f.bits == 80 ? floating::Format::Extended80 : floating::Format::Binary128;
}

// Expand operations in place with integer SSA. Products and quotients
// use normalized significands with the integer bit at bit 112. Packing
// rounds once, including at the normal/subnormal boundary.
class Expansion {
public:
    Expansion(ManagedFunction& function, const hir::Module& module, bool soft_scalar,
              const floating::Environment& environment, floating::NanEncoding encoding)
        : function_(function), module_(module), soft_scalar_(soft_scalar), environment_(environment), encoding_(encoding),
          wide_(*module.builtin(BuiltinType::U128)),
          word_(*module.builtin(BuiltinType::U64)), count_(*module.builtin(BuiltinType::U32)),
          bool_(*module.builtin(BuiltinType::Bool)) {}

    bool run(bool fold, Diagnostics& diagnostics) {
        if (std::ranges::none_of(function_.values, [&](const auto& v) { return needs_expansion(v); })) return false;
        // Fold source operations before expansion hides their floating
        // semantics behind integer sign, exponent and significand fields.
        if (fold) (void)fold_constants(function_, module_, environment_, encoding_);
        bool changed = false;
        const auto original_blocks = function_.blocks.size();
        for (unsigned index = 0; index < original_blocks; ++index) {
            block_ = {index};
            effect_ = function_.blocks[index].effect;
            auto old_effect = effect_;
            auto values = std::move(function_.blocks[index].values);
            auto terminator = function_.blocks[index].terminator;
            for (const auto id : values) {
                const auto original = function_.values[id.value];
                if (needs_expansion(original)) {
                    location_ = original.location;
                    site_ = original.inline_site;
                    if (traps_where_speculated(original, function_, module_, environment_)) {
                        diagnostics.error(location_, "software floating-point operation cannot implement "
                                                     "the enabled floating-point traps");
                    } else if (const auto replacement = expand(original)) {
                        auto& target = function_.values[id.value];
                        target.kind = ValueKind::Cast;
                        target.cast = Cast::Reinterpret;
                        target.operands = {*replacement};
                        changed = true;
                    }
                }
                auto& node = function_.values[id.value];
                if (node.effect_input == old_effect) node.effect_input = effect_;
                if (node.effect_output) {
                    auto& operation = function_.effects[node.effect_output->value];
                    if (operation.input == old_effect) operation.input = effect_;
                    old_effect = effect_ = *node.effect_output;
                }
                function_.blocks[block_.value].values.push_back(id);
            }
            if (block_.value != index) {
                for (const auto successor : terminator.successors) {
                    auto& next = function_.blocks[successor.value];
                    std::replace(next.predecessors.begin(), next.predecessors.end(), BlockId{index}, block_);
                    for (auto& edge : function_.effects[next.effect.value].incoming) {
                        if (edge.predecessor == BlockId{index}) edge = {block_, effect_};
                    }
                    for (const auto id : next.values) {
                        for (auto& edge : function_.values[id.value].incoming)
                            if (edge.predecessor == BlockId{index}) edge.predecessor = block_;
                    }
                }
                for (auto& binding : function_.debug_bindings) {
                    if (binding.block != BlockId{index} || binding.after.empty()) continue;
                    for (const auto& candidate : function_.blocks) {
                        if (std::ranges::find(candidate.values, binding.after.front()) != candidate.values.end()) {
                            binding.block = candidate.id;
                            break;
                        }
                    }
                }
            }
            if (terminator.effect == old_effect) terminator.effect = effect_;
            function_.blocks[block_.value].terminator = std::move(terminator);
        }
        return changed;
    }

private:
    hir::TypeId type(ValueId id) const { return function_.values[id.value].type; }

    bool fits_word(hir::TypeId id) const {
        const auto& t = module_.type(id);
        return t.kind == hir::Type::Kind::Builtin &&
            t.builtin != BuiltinType::I128 && t.builtin != BuiltinType::U128;
    }

    bool needs_expansion(const ManagedValue& v) const {
        if (v.operands.empty() || (v.kind != ValueKind::Binary && v.kind != ValueKind::Unary &&
            v.kind != ValueKind::Select && v.kind != ValueKind::Intrinsic &&
            (v.kind != ValueKind::Cast || v.cast == Cast::Reinterpret))) return false;
        if (v.kind == ValueKind::Intrinsic && v.intrinsic != IntrinsicOperation::Sqrt &&
            v.intrinsic != IntrinsicOperation::Fabs &&
            v.intrinsic != IntrinsicOperation::Copysign && v.intrinsic != IntrinsicOperation::Fmin &&
            v.intrinsic != IntrinsicOperation::Fmax) return false;
        const auto software = [&](hir::TypeId id) {
            const auto f = format(module_, id);
            return f && ((soft_scalar_ && !f->extended()) || f->bits == 128);
        };
        return software(v.type) || software(type(v.operands.front()));
    }

    ValueId emit(ManagedValue node) {
        node.id = {static_cast<std::uint32_t>(function_.values.size())};
        node.location = location_;
        node.inline_site = site_;
        const auto id = node.id;
        function_.blocks[block_.value].values.push_back(id);
        function_.values.push_back(std::move(node));
        return id;
    }
    BlockId new_block() {
        const BlockId id{static_cast<std::uint32_t>(function_.blocks.size())};
        const EffectId effect{static_cast<std::uint32_t>(function_.effects.size())};
        function_.effects.push_back({effect, location_, EffectKind::Phi, {}, {}, {}});
        function_.blocks.push_back({id, location_, {}, {}, {}, effect});
        return id;
    }

    void branch(std::optional<ValueId> condition, std::vector<BlockId> successors) {
        function_.blocks[block_.value].terminator = {
            condition ? TerminatorKind::ConditionalBranch : TerminatorKind::Branch,
            location_, condition, successors, effect_, site_};
        for (const auto id : successors) {
            auto& next = function_.blocks[id.value];
            next.predecessors.push_back(block_);
            function_.effects[next.effect.value].incoming.push_back({block_, effect_});
        }
    }

    void enter(BlockId block) {
        block_ = block;
        effect_ = function_.blocks[block_.value].effect;
    }

    ValueId phi(hir::TypeId type, std::vector<PhiIncoming> incoming) {
        ManagedValue value;
        value.kind = ValueKind::Phi;
        value.type = type;
        value.incoming = std::move(incoming);
        return emit(std::move(value));
    }

    template<class Compute>
    ValueId uncommon(ValueId condition, ValueId ordinary, Compute compute) {
        const auto head = block_;
        const auto slow = new_block();
        const auto done = new_block();
        branch(condition, {slow, done});
        enter(slow);
        const auto value = compute();
        const auto tail = block_;
        branch({}, {done});
        enter(done);
        return phi(type(value), {{head, ordinary}, {tail, value}});
    }

    ValueId literal(hir::TypeId type, UInt128 bits) {
        ManagedValue v;
        v.kind = ValueKind::ConstantInteger;
        v.type = type;
        v.integer = bits.low;
        v.integer_high = bits.high;
        return emit(std::move(v));
    }
    ValueId c(UInt128 bits) { return literal(wide_, bits); }
    ValueId n(std::int64_t value) { return literal(count_, {static_cast<std::uint32_t>(value)}); }
    ValueId op(Binary b, ValueId x, ValueId y) {
        ManagedValue v;
        v.kind = ValueKind::Binary;
        v.binary = b;
        v.type = b >= Binary::Equal ? bool_ : type(x);
        v.operands = {x, y};
        return emit(std::move(v));
    }
    ValueId add(ValueId x, ValueId y) { return op(Binary::Add, x, y); }
    ValueId sub(ValueId x, ValueId y) { return op(Binary::Subtract, x, y); }
    ValueId mul(ValueId x, ValueId y) { return op(Binary::Multiply, x, y); }
    ValueId band(ValueId x, ValueId y) { return op(Binary::BitAnd, x, y); }
    ValueId bor(ValueId x, ValueId y) { return op(Binary::BitOr, x, y); }
    ValueId eq(ValueId x, ValueId y) { return op(Binary::Equal, x, y); }
    ValueId ne(ValueId x, ValueId y) { return op(Binary::NotEqual, x, y); }
    ValueId lt(ValueId x, ValueId y) { return op(Binary::UnsignedLess, x, y); }
    ValueId shl(ValueId x, ValueId y) { return op(Binary::ShiftLeft, x, cast(Cast::ZeroExtend, type(x), y)); }
    ValueId shr(ValueId x, ValueId y) { return op(Binary::ShiftRightLogical, x, cast(Cast::ZeroExtend, type(x), y)); }
    ValueId cast(Cast kind, hir::TypeId to, ValueId x) {
        if (to == type(x)) return x;
        ManagedValue v;
        v.kind = ValueKind::Cast;
        v.cast = kind;
        v.type = to;
        v.operands = {x};
        return emit(std::move(v));
    }
    ValueId choose(ValueId cond, ValueId x, ValueId y) {
        ManagedValue v;
        v.kind = ValueKind::Select;
        v.type = type(x);
        v.operands = {cond, x, y};
        return emit(std::move(v));
    }
    ValueId clz(ValueId x) {
        ManagedValue v;
        v.kind = ValueKind::Intrinsic;
        v.intrinsic = IntrinsicOperation::Clz;
        v.type = count_;
        v.operands = {x};
        return emit(std::move(v));
    }
    ValueId flag(ValueId condition) { return cast(Cast::ZeroExtend, wide_, condition); }
    hir::TypeId storage(Format f) const {
        return f.bits == 32 ? count_ : f.bits == 64 ? word_ : wide_;
    }
    ValueId raw(ValueId x, Format f) {
        const auto bits = cast(Cast::ZeroExtend, wide_, cast(Cast::Reinterpret, storage(f), x));
        if (!f.extended()) return bits;
        // Extended80 stores its integer bit explicitly. The expansion uses
        // contiguous IEEE fields with an implicit integer bit.
        const auto low = fraction(bits, 63);
        const auto high = shr(bits, n(1));
        return bor(low, band(high, c(UInt128{0x8000000000000000ULL, 0x7fff})));
    }
    ValueId encode(ValueId x, Format f) {
        if (f.extended()) {
            const auto exponent = band(x, c(f.infinity()));
            const auto nonzero = flag(ne(exponent, c(0)));
            const auto explicit_bit = shl(nonzero, n(63));
            const auto low = bor(fraction(x, 63), explicit_bit);
            const auto high = band(x, c(bit_or(f.infinity(), f.sign())));
            x = bor(low, shl(high, n(1)));
        }
        return cast(Cast::Truncate, storage(f), x);
    }
    ValueId fraction(ValueId x, unsigned bits) {
        return band(x, c(mask_to(bit_not({}), bits)));
    }
    ValueId jam(ValueId x, ValueId shift) {
        // All discarded bits collapse to one at or beyond the word width.
        const auto in_range = lt(shift, n(127));
        shift = choose(in_range, shift, n(127));
        const auto q = shr(x, shift);
        ManagedValue trailing;
        trailing.kind = ValueKind::Intrinsic;
        trailing.intrinsic = IntrinsicOperation::Ctz;
        trailing.type = count_;
        trailing.operands = {x};
        return bor(q, flag(lt(emit(std::move(trailing)), shift)));
    }

    struct Number {
        ValueId raw, magnitude, sign;
        Format format;
    };
    Number decode(ValueId x, Format f) {
        return {x, fraction(x, f.logical_bits() - 1), band(x, c(f.sign())), f};
    }
    ValueId is_nan(const Number& x) { return lt(c(x.format.infinity()), x.magnitude); }
    ValueId is_inf(const Number& x) { return eq(c(x.format.infinity()), x.magnitude); }
    ValueId is_zero(const Number& x) { return eq(x.magnitude, c(0)); }

    struct Normal { ValueId significand, exponent; };
    ValueId exponent_field(const Number& x, Format f) {
        return cast(Cast::Truncate, count_, shr(x.magnitude, n(f.fraction)));
    }

    Normal unpack(const Number& x, Format f) {
        const auto field = exponent_field(x, f);
        const auto subnormal = eq(field, n(0));
        const auto tail = fraction(x.magnitude, f.fraction);
        const auto zero = c(0);
        const auto sig = bor(tail, choose(subnormal, zero, c(shift_left({1}, f.fraction))));
        const auto biased = choose(subnormal, n(1), field);
        return {sig, sub(biased, n(f.bias))};
    }
    Normal normalize(Normal x, Format f) {
        const auto leading = clz(x.significand);
        const auto distance = sub(leading, n(127 - f.fraction));
        return {shl(x.significand, distance), sub(x.exponent, distance)};
    }

    template<class Compute>
    Normal uncommon_normal(ValueId condition, Normal ordinary, Compute compute) {
        const auto head = block_;
        const auto slow = new_block();
        const auto done = new_block();
        branch(condition, {slow, done});
        enter(slow);
        const auto adjusted = compute();
        branch({}, {done});
        enter(done);
        return {phi(wide_, {{head, ordinary.significand}, {slow, adjusted.significand}}),
                phi(count_, {{head, ordinary.exponent}, {slow, adjusted.exponent}})};
    }

    Normal normalize_if_subnormal(Normal x, Format f) {
        const auto integer_bit = band(x.significand, c(shift_left({1}, f.fraction)));
        const auto subnormal = eq(integer_bit, c(0));
        return uncommon_normal(subnormal, x, [&] { return normalize(x, f); });
    }

    // extended has two rounding bits (guard, sticky) and an explicit integer bit.
    ValueId round(ValueId extended, ValueId field, Format f) {
        const auto low = cast(Cast::Truncate, count_, extended);
        const auto guard = shr(low, n(2));
        const auto odd = band(guard, n(1));
        const auto increment = cast(Cast::ZeroExtend, wide_, add(n(1), odd));
        const auto incremented = add(extended, increment);
        const auto retained = shr(incremented, n(2));
        const auto wide_field = cast(Cast::ZeroExtend, wide_, field);
        const auto exponent = shl(wide_field, n(f.fraction));
        return add(exponent, retained);
    }

    ValueId pack_normalized(ValueId extended, ValueId exponent, Format f) {
        const auto biased = add(exponent, n(f.bias));
        const auto field = sub(biased, n(1));
        const auto tiny = op(Binary::SignedLess, field, n(0));
        const auto adjusted = uncommon(tiny, extended, [&] {
            return jam(extended, sub(n(0), field));
        });
        auto finite = round(adjusted, choose(tiny, n(0), field), f);
        if (environment_.flush_denormal_results) {
            const auto subnormal = lt(finite, c(shift_left({1}, f.fraction)));
            finite = choose(subnormal, c(0), finite);
        }
        const auto overflow = op(Binary::SignedGreater, exponent, n(f.bias));
        return choose(overflow, c(f.infinity()), finite);
    }

    ValueId jam_constant(ValueId x, unsigned count) {
        const auto kept = shr(x, n(count));
        const auto dropped = fraction(x, count);
        return bor(kept, flag(ne(dropped, c(0))));
    }

    ValueId product(const Normal& a, const Normal& b, Format f) {
        const auto al = fraction(a.significand, 64), bl = fraction(b.significand, 64);
        const auto ah = shr(a.significand, n(64)), bh = shr(b.significand, n(64));
        const auto ll = mul(al, bl);
        const auto lh = mul(al, bh), hl = mul(ah, bl);
        const auto lh_low = fraction(lh, 64);
        const auto cross = add(lh_low, fraction(hl, 64));
        const auto middle = add(cross, shr(ll, n(64)));
        const auto hh = mul(ah, bh);
        const auto high = add(hh, shr(middle, n(64)));
        const auto lh_high = shr(lh, n(64));
        const auto carries = add(lh_high, shr(hl, n(64)));
        const auto upper = add(high, carries);
        // The binary point is at bit 224. Retain bits 108 and above and jam
        // the lower words into the sticky bit.
        const auto top = shl(upper, n(20));
        const auto middle_low = fraction(middle, 64);
        const auto leading = bor(top, shr(middle_low, n(44)));
        const auto middle_rest = fraction(middle, 44);
        const auto below = bor(middle_rest, fraction(ll, 64));
        const auto sticky = ne(below, c(0));
        const auto significand = bor(leading, flag(sticky));
        return pack_product(significand, add(a.exponent, b.exponent), f);
    }

    ValueId quotient(const Normal& a, const Normal& b, Format f) {
        const auto smaller = lt(a.significand, b.significand);
        const auto dividend = choose(smaller, shl(a.significand, n(1)), a.significand);
        const auto initial = sub(dividend, b.significand);
        const auto one = c(1);
        const auto enough_bits = c(shift_left({1}, 116));
        // Four radix-2^29 digits put the integer bit at bit 116. Dividing
        // the leading 64 numerator bits by the leading 35 divisor bits
        // overestimates a digit by at most one.
        const auto divisor = cast(Cast::Truncate, word_, shr(b.significand, n(78)));
        const auto head = block_;
        const auto loop = new_block();
        const auto done = new_block();
        branch({}, {loop});
        enter(loop);
        const auto quotient = phi(wide_, {{head, one}});
        const auto remainder = phi(wide_, {{head, initial}});
        const auto numerator = cast(Cast::Truncate, word_, shr(remainder, n(49)));
        const auto estimate = cast(Cast::ZeroExtend, wide_, op(Binary::UnsignedDivide, numerator, divisor));
        const auto scaled = shl(remainder, n(29));
        const auto residual = sub(scaled, mul(estimate, b.significand));
        const auto borrow = op(Binary::SignedLess, residual, c(0));
        const auto rem = choose(borrow, add(residual, b.significand), residual);
        const auto shifted = shl(quotient, n(29));
        const auto q = bor(shifted, sub(estimate, flag(borrow)));
        function_.values[quotient.value].incoming.push_back({loop, q});
        function_.values[remainder.value].incoming.push_back({loop, rem});
        branch(lt(q, enough_bits), {loop, done});
        enter(done);
        const auto difference = sub(a.exponent, b.exponent);
        const auto exponent = sub(difference, cast(Cast::ZeroExtend, count_, smaller));
        const auto extended = jam_constant(bor(q, flag(ne(rem, c(0)))), 114 - f.fraction);
        return pack_normalized(extended, exponent, f);
    }

    // A product with its binary point at bit 116 may be in [2, 4).
    ValueId pack_product(ValueId significand, ValueId exponent, Format f) {
        const auto below_two = lt(significand, c(shift_left({1}, 117)));
        exponent = add(exponent, cast(Cast::ZeroExtend, count_, eq(below_two, literal(bool_, 0))));
        const auto high = choose(below_two, shl(significand, n(1)), significand);
        return pack_normalized(jam_constant(high, 115 - f.fraction), exponent, f);
    }

    ValueId compare(Binary operation, const Number& a, const Number& b) {
        const auto a_nan = is_nan(a);
        const auto unordered = bor(a_nan, is_nan(b));
        const auto ordered = eq(unordered, literal(bool_, 0));
        const auto magnitudes = bor(a.magnitude, b.magnitude);
        const auto zeros = eq(magnitudes, c(0));
        if (operation == Binary::Equal || operation == Binary::NotEqual) {
            const auto equal = band(ordered, bor(eq(a.raw, b.raw), zeros));
            return operation == Binary::Equal ? equal : eq(equal, literal(bool_, 0));
        }
        const bool reverse = operation == Binary::SignedGreater || operation == Binary::SignedGreaterEqual;
        const bool inclusive = operation == Binary::SignedLessEqual || operation == Binary::SignedGreaterEqual;
        const auto key = [&](const Number& x) {
            const auto mask = c(mask_to(bit_not({}), x.format.logical_bits() - 1));
            const auto aligned = shl(x.raw, n(128 - x.format.logical_bits()));
            const auto sign_mask = op(Binary::ShiftRightArithmetic, aligned, c(127));
            return op(Binary::BitXor, x.raw, band(sign_mask, mask));
        };
        const auto lhs = key(reverse ? b : a);
        const auto rhs = key(reverse ? a : b);
        // The sign is at the top of binary128, and at a lower position in
        // narrower formats' zero-extended keys.
        const auto predicate = a.format.bits == 128
            ? (inclusive ? Binary::SignedLessEqual : Binary::SignedLess)
            : (inclusive ? Binary::UnsignedLessEqual : Binary::UnsignedLess);
        const auto flip = a.format.bits == 128 ? c(0) : c(a.format.sign());
        const auto left = op(Binary::BitXor, lhs, flip);
        const auto in_order = op(predicate, left, op(Binary::BitXor, rhs, flip));
        return band(ordered, choose(zeros, literal(bool_, inclusive), in_order));
    }

    ValueId sum(const Number& a, const Number& b, ValueId bsign, Format f) {
        const auto swap = lt(a.magnitude, b.magnitude);
        const auto sign = choose(swap, bsign, a.sign);
        const auto large = choose(swap, b.magnitude, a.magnitude);
        const auto small = choose(swap, a.magnitude, b.magnitude);
        const auto lhs = unpack({large, large, sign, f}, f);
        const auto rhs = unpack({small, small, sign, f}, f);
        const auto exp = lhs.exponent;
        const auto gap = sub(exp, rhs.exponent);
        // Even below a power of two, a smaller operand this far away is
        // below halfway to the nearest representable neighbor.
        const auto near = lt(gap, n(f.fraction + 3));
        return uncommon(near, bor(large, sign), [&] {
            const auto l = shl(lhs.significand, n(3));
            const auto unshifted = shl(rhs.significand, n(3));
            const auto r = uncommon(ne(gap, n(0)), unshifted, [&] { return jam(unshifted, gap); });
            const auto same = eq(a.sign, bsign);
            const auto total = add(l, r);
            const auto magnitude = choose(same, total, sub(l, r));

            // Cancellation can move the leading bit left of its nominal
            // position. Stop shifting at the minimum exponent.
            const auto point = f.fraction + 3;
            const auto biased = add(exp, n(f.bias - 1));
            const auto carry_bit = band(magnitude, c(shift_left({1}, point + 1)));
            const auto carry = ne(carry_bit, c(0));
            const auto carried = cast(Cast::ZeroExtend, count_, carry);
            const auto shortfall = lt(magnitude, c(shift_left({1}, point)));
            const auto normalized = uncommon_normal(band(shortfall, ne(biased, n(0))), {magnitude, biased}, [&] {
                const auto zeros = clz(magnitude);
                const auto leading = sub(zeros, n(127 - point));
                const auto distance = choose(lt(leading, biased), leading, biased);
                return Normal{shl(magnitude, distance), sub(biased, distance)};
            });
            const auto raised = normalized.significand;
            const auto extended = jam_constant(choose(carry, raised, shl(raised, n(1))), 2);
            auto packed = round(extended, add(normalized.exponent, carried), f);
            const auto final_exponent = add(biased, carried);
            const auto overflow = op(Binary::SignedGreater, final_exponent, n(2 * f.bias - 1));
            const auto vanished = eq(magnitude, c(0));
            const auto zero = c(0);
            packed = choose(vanished, zero, choose(overflow, c(f.infinity()), packed));
            if (environment_.flush_denormal_results) {
                const auto subnormal = lt(packed, c(shift_left({1}, f.fraction)));
                packed = choose(subnormal, c(0), packed);
            }
            const auto keep_sign = bor(same, ne(magnitude, c(0)));
            return bor(choose(keep_sign, sign, c(0)), packed);
        });
    }

    ValueId arithmetic(Binary op, const Number& a, const Number& b, Format f) {
        const auto inf = c(f.infinity());
        const auto quiet = c(shift_left({1}, f.fraction - 1));
        const auto nan = c(floating::nan(ieee_format(f), encoding_).bits);
        const bool multiply = op == Binary::Multiply;
        const bool divide = op == Binary::SignedDivide || op == Binary::UnsignedDivide;
        const auto bsign = op == Binary::Subtract ? this->op(Binary::BitXor, b.sign, c(f.sign())) : b.sign;

        const auto a_special = has_max_exponent(a, f);
        auto special = bor(a_special, has_max_exponent(b, f));
        if (multiply || divide) {
            const auto a_zero = is_zero(a);
            special = bor(special, bor(a_zero, is_zero(b)));
        }
        const auto finite = new_block();
        const auto exceptional = new_block();
        const auto done = new_block();
        branch(special, {exceptional, finite});

        enter(finite);
        ValueId result;
        if (multiply || divide) {
            auto x = normalize_if_subnormal(unpack(a, f), f);
            auto y = normalize_if_subnormal(unpack(b, f), f);
            x.significand = shl(x.significand, n(112 - f.fraction));
            y.significand = shl(y.significand, n(112 - f.fraction));
            const auto mag = multiply ? product(x, y, f) : quotient(x, y, f);
            result = bor(this->op(Binary::BitXor, a.sign, b.sign), mag);
        } else {
            result = sum(a, b, bsign, f);
        }
        const auto regular_end = block_;
        branch({}, {done});

        enter(exceptional);
        ValueId selected;
        if (multiply || divide) {
            const auto sign = this->op(Binary::BitXor, a.sign, b.sign);
            const auto a_inf = is_inf(a);
            const auto put_inf = bor(a_inf, multiply ? is_inf(b) : is_zero(b));
            // Infinity times zero, zero divided by zero, or infinity
            // divided by infinity.
            const auto first = multiply ? is_inf(a) : is_zero(a);
            const auto first_pair = band(first, is_zero(b));
            const auto second = multiply ? is_inf(b) : is_inf(a);
            const auto second_pair = band(second, multiply ? is_zero(a) : is_inf(b));
            const auto invalid = bor(first_pair, second_pair);
            selected = choose(invalid, nan, bor(sign, choose(put_inf, inf, c(0))));
        } else {
            const auto a_inf = is_inf(a);
            const auto infinities = band(a_inf, is_inf(b));
            const auto invalid = band(infinities, ne(a.sign, bsign));
            selected = choose(invalid, nan, bor(inf, choose(is_inf(a), a.sign, bsign)));
        }
        const auto a_nan = is_nan(a);
        auto take_b = eq(a_nan, literal(bool_, 0));
        if (encoding_.propagation[static_cast<unsigned>(ieee_format(f))] == floating::NanPropagation::FirstSignaling) {
            const auto b_nan = is_nan(b);
            const auto a_bit = band(a.raw, quiet);
            const auto a_quiet = ne(a_bit, c(0));
            const auto b_bit = band(b.raw, quiet);
            const auto b_signaling = eq(b_bit, c(0));
            take_b = band(b_nan, bor(take_b, band(a_quiet, b_signaling)));
        }
        const auto first_nan = is_nan(a);
        const auto any_nan = bor(first_nan, is_nan(b));
        selected = choose(any_nan, bor(choose(take_b, b.raw, a.raw), quiet), selected);
        branch({}, {done});

        enter(done);
        return phi(wide_, {{regular_end, result}, {exceptional, selected}});
    }

    ValueId has_max_exponent(const Number& x, Format f) {
        const auto exponent = band(x.raw, c(f.infinity()));
        return eq(exponent, c(f.infinity()));
    }

    ValueId square_root(const Number& a, Format f) {
        const auto zero = is_zero(a);
        const auto zero_or_max = bor(zero, has_max_exponent(a, f));
        const auto special = bor(zero_or_max, ne(a.sign, c(0)));
        const auto exceptional = new_block();
        const auto finite = new_block();
        const auto done = new_block();
        branch(special, {exceptional, finite});

        enter(exceptional);
        const auto nan = c(floating::nan(ieee_format(f), encoding_).bits);
        const auto quiet = c(shift_left({1}, f.fraction - 1));
        const auto nan_input = is_nan(a);
        const auto quieted = bor(a.raw, quiet);
        const auto zero_input = is_zero(a);
        const auto kept = bor(zero_input, eq(a.sign, c(0)));
        const auto selected = choose(nan_input, quieted, choose(kept, a.raw, nan));
        branch({}, {done});

        enter(finite);
        const auto input_field = exponent_field(a, f);
        const auto tail = fraction(a.magnitude, f.fraction);
        const auto subnormal = eq(input_field, n(0));
        const auto x = uncommon_normal(subnormal,
            {bor(tail, c(shift_left({1}, f.fraction))), sub(input_field, n(f.bias))},
            [&] { return normalize({tail, n(1 - f.bias)}, f); });
        const auto integer = storage(f);
        const auto low_bit = band(x.exponent, n(1));
        const auto odd = ne(low_bit, n(0));
        const auto significand = cast(Cast::Truncate, integer, x.significand);
        const auto mantissa = choose(odd, shl(significand, n(1)), significand);
        const auto one = literal(integer, 1);
        // The radicand is mantissa * 2^fraction. Its first pair gives
        // a root digit of one. Stream the remaining pairs, then zero bits.
        const auto leading = cast(Cast::Truncate, count_, shr(mantissa, n(f.fraction)));
        const auto initial = cast(Cast::ZeroExtend, integer, sub(leading, n(1)));
        const auto stream = shl(mantissa, n(f.bits - f.fraction));
        const auto digits = n(f.fraction);
        const auto head = block_;
        const auto loop = new_block();
        const auto finish = new_block();
        branch({}, {loop});
        enter(loop);
        const auto root = phi(integer, {{head, one}});
        const auto remainder = phi(integer, {{head, initial}});
        const auto input = phi(integer, {{head, stream}});
        const auto count = phi(count_, {{head, digits}});
        const auto scaled = shl(remainder, n(2));
        const auto partial = bor(scaled, shr(input, n(f.bits - 2)));
        const auto trial = bor(shl(root, n(2)), one);
        const auto residual = sub(partial, trial);
        // The residual fits in the signed loop type. Read its sign bit
        // directly even when the loop type is split into two registers.
        const auto sign = cast(Cast::Truncate, count_, shr(residual, n(f.bits - 1)));
        const auto keep = eq(sign, n(0));
        const auto rest = choose(keep, residual, partial);
        const auto digit = cast(Cast::ZeroExtend, integer, keep);
        const auto next = bor(shl(root, n(1)), digit);
        const auto shifted = shl(input, n(2));
        const auto left = sub(count, n(1));
        function_.values[root.value].incoming.push_back({loop, next});
        function_.values[remainder.value].incoming.push_back({loop, rest});
        function_.values[input.value].incoming.push_back({loop, shifted});
        function_.values[count.value].incoming.push_back({loop, left});
        branch(ne(left, n(0)), {loop, finish});

        enter(finish);
        // (root + 1/2)^2 = root^2 + root + 1/4, so an integer
        // remainder rounds up exactly when it exceeds root. Every
        // nonzero finite square root in these formats is normal.
        const auto rounded = add(next, cast(Cast::ZeroExtend, integer, lt(next, rest)));
        const auto exponent = op(Binary::ShiftRightArithmetic, x.exponent, n(1));
        const auto field = add(exponent, n(f.bias - 1));
        const auto wide_field = cast(Cast::ZeroExtend, integer, field);
        const auto packed = add(rounded, shl(wide_field, n(f.fraction)));
        const auto result = cast(Cast::ZeroExtend, wide_, packed);
        branch({}, {done});

        enter(done);
        return phi(wide_, {{exceptional, selected}, {finish, result}});
    }

    std::optional<ValueId> expand(const ManagedValue& v) {
        const auto input = v.operands.front();
        const auto from = format(module_, type(input)), to = format(module_, v.type);
        if (v.kind == ValueKind::Cast && !from && to &&
            (v.cast == Cast::SignedIntegerToFloat || v.cast == Cast::UnsignedIntegerToFloat)) {
            const bool signed_input = v.cast == Cast::SignedIntegerToFloat;
            if (to->bits == 128 && fits_word(type(input))) {
                const auto x = cast(signed_input ? Cast::SignExtend : Cast::ZeroExtend, word_, input);
                const auto negative = signed_input ? op(Binary::SignedLess, x, literal(word_, 0)) : literal(bool_, 0);
                const auto magnitude = choose(negative, sub(literal(word_, 0), x), x);
                const auto count = clz(magnitude);
                const auto sig = cast(Cast::ZeroExtend, wide_, shl(magnitude, count));
                const auto exp = cast(Cast::ZeroExtend, wide_, sub(n(to->bias + 62), count));
                const auto exponent_bits = shl(exp, n(112));
                const auto packed = add(exponent_bits, shl(sig, n(49)));
                const auto zero = eq(magnitude, literal(word_, 0));
                const auto nonzero = choose(zero, c(0), packed);
                const auto sign = c(to->sign());
                return bor(choose(negative, sign, c(0)), nonzero);
            }
            const auto x = cast(signed_input ? Cast::SignExtend : Cast::ZeroExtend, wide_, input);
            const auto negative = signed_input ? op(Binary::SignedLess, x, c(0)) : literal(bool_, 0);
            const auto mag = choose(negative, sub(c(0), x), x);
            const auto leading = clz(mag);
            const auto exponent = sub(n(127), leading);
            const auto extended = jam_constant(shl(mag, leading), 125 - to->fraction);
            const auto rounded = to->bits == 128
                ? round(extended, add(exponent, n(to->bias - 1)), *to)
                : pack_normalized(extended, exponent, *to);
            const auto zero = eq(mag, c(0));
            const auto magnitude = choose(zero, c(0), rounded);
            const auto sign = c(to->sign());
            return encode(bor(choose(negative, sign, c(0)), magnitude), *to);
        }
        if (v.kind == ValueKind::Select && to) {
            const auto first = raw(v.operands[1], *to);
            return cast(Cast::Truncate, storage(*to), choose(input, first, raw(v.operands[2], *to)));
        }
        if (!from) return {};
        const auto a = decode(raw(input, *from), *from);
        if (v.kind == ValueKind::Cast) {
            if (v.cast == Cast::FloatToSignedInteger || v.cast == Cast::FloatToUnsignedInteger) {
                // Valid integer results have exponents from 0 through
                // 127. Align the integer bit first so truncation always shifts
                // to the right, including results above 2^112.
                const auto field = exponent_field(a, *from);
                const auto exponent = sub(field, n(from->bias));
                const auto tail = fraction(a.raw, from->fraction);
                const auto significand = bor(tail, c(shift_left({1}, from->fraction)));
                const auto aligned = shl(significand, n(127 - from->fraction));
                const auto shifted = shr(aligned, sub(n(127), exponent));
                const auto below_one = op(Binary::SignedLess, exponent, n(0));
                auto result = choose(below_one, c(0), shifted);
                if (v.cast == Cast::FloatToSignedInteger) {
                    const auto negative = ne(a.sign, c(0));
                    result = choose(negative, sub(c(0), result), result);
                }
                return cast(Cast::Truncate, v.type, result);
            }
            if (!to) return {};
            const auto fields = unpack(a, *from);
            auto payload = fraction(a.raw, from->fraction);
            payload = from->fraction > to->fraction ? shr(payload, n(from->fraction - to->fraction))
                                                    : shl(payload, n(to->fraction - from->fraction));
            const auto nan = bor(c(bit_or(to->infinity(), shift_left({1}, to->fraction - 1))), payload);
            ValueId finite;
            if (from->bias == to->bias && from->fraction < to->fraction) {
                finite = shl(a.magnitude, n(to->fraction - from->fraction));
                if (environment_.flush_denormal_results) {
                    const auto subnormal = lt(finite, c(shift_left({1}, to->fraction)));
                    finite = choose(subnormal, c(0), finite);
                }
            } else if (from->bias < to->bias && from->fraction < to->fraction) {
                const auto sig = cast(Cast::Truncate, word_, fields.significand);
                const auto zeros = clz(sig);
                const auto distance = sub(zeros, n(63 - from->fraction));
                const auto normal = cast(Cast::ZeroExtend, wide_, shl(sig, distance));
                const auto field = sub(add(fields.exponent, n(to->bias - 1)), distance);
                const auto wide_field = cast(Cast::ZeroExtend, wide_, field);
                const auto exponent_bits = shl(wide_field, n(to->fraction));
                finite = add(exponent_bits, shl(normal, n(to->fraction - from->fraction)));
                const auto zero = is_zero(a);
                finite = choose(zero, c(0), finite);
            } else {
                const auto aligned = jam_constant(shl(fields.significand, n(125 - from->fraction)),
                                                  123 - to->fraction);
                finite = pack_normalized(aligned, fields.exponent, *to);
            }
            const auto nan_input = is_nan(a);
            const auto infinite = is_inf(a);
            const auto result = choose(nan_input, nan, choose(infinite, c(to->infinity()), finite));
            const auto positive = eq(a.sign, c(0));
            const auto zero = c(0);
            return encode(bor(choose(positive, zero, c(to->sign())), result), *to);
        }
        if (v.kind == ValueKind::Unary) {
            if (v.unary == UnaryOperation::IsZero) return is_zero(a);
            return cast(Cast::Truncate, storage(*from), op(Binary::BitXor, a.raw, c(from->sign())));
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Fabs)
            return cast(Cast::Truncate, storage(*from), a.magnitude);
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Sqrt)
            return cast(Cast::Truncate, storage(*from), square_root(a, *from));
        if (v.operands.size() != 2) return {};
        const auto b = decode(raw(v.operands[1], *from), *from);
        if (v.kind == ValueKind::Binary) {
            if (v.binary >= Binary::Equal) return compare(v.binary, a, b);
            return cast(Cast::Truncate, storage(*from), arithmetic(v.binary, a, b, *from));
        }
        if (v.kind == ValueKind::Intrinsic &&
            (v.intrinsic == IntrinsicOperation::Fmin || v.intrinsic == IntrinsicOperation::Fmax)) {
            const auto keep = compare(v.intrinsic == IntrinsicOperation::Fmin
                ? Binary::SignedLessEqual : Binary::SignedGreaterEqual, a, b);
            return cast(Cast::Truncate, storage(*from), choose(bor(is_nan(b), keep), a.raw, b.raw));
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Copysign)
            return cast(Cast::Truncate, storage(*from), bor(a.magnitude, b.sign));
        return {};
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    bool soft_scalar_;
    const floating::Environment& environment_;
    floating::NanEncoding encoding_;
    hir::TypeId wide_, word_, count_, bool_;
    SourceLocation location_;
    std::optional<InlineSiteId> site_;
    BlockId block_;
    EffectId effect_;
};

} // namespace

bool expand_software_floating(ManagedFunction& function, const hir::Module& module, bool soft_scalar,
                              const floating::Environment& environment, floating::NanEncoding encoding,
                              bool fold, Diagnostics& diagnostics) {
    return Expansion(function, module, soft_scalar, environment, encoding).run(fold, diagnostics);
}

} // namespace cross::mir
