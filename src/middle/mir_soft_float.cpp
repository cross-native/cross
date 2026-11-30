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
    UInt128 sign() const { return shift_left({1}, bits - 1); }
    UInt128 infinity() const { return shift_left({unsigned(2 * bias + 1)}, fraction); }
};

std::optional<Format> format(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin) return {};
    switch (type.builtin) {
    case BuiltinType::F32: return Format{32, 23, 127};
    case BuiltinType::F64: case BuiltinType::Fptr: return Format{64, 52, 1023};
    case BuiltinType::F128: return Format{128, 112, 16383};
    default: return {};
    }
}

// Emit integer SSA at the operation itself. All finite input significands
// normalize to bit 112. Packing rounds once, including at the normal /
// subnormal boundary. The wide-integer pass then splits these operations.
class Expansion {
public:
    Expansion(ManagedFunction& function, const hir::Module& module, bool soft_scalar,
              const floating::Environment& environment)
        : function_(function), module_(module), soft_scalar_(soft_scalar), environment_(environment),
          wide_(*module.builtin(BuiltinType::U128)),
          word_(*module.builtin(BuiltinType::U64)), count_(*module.builtin(BuiltinType::U32)),
          bool_(*module.builtin(BuiltinType::Bool)) {}

    void run(std::optional<floating::NanEncoding> folding, Diagnostics& diagnostics) {
        if (std::ranges::none_of(function_.values, [&](const auto& v) { return needs_expansion(v); })) return;
        // Fold source operations before expansion hides their floating
        // semantics behind integer sign, exponent and significand fields.
        if (folding) (void)fold_constants(function_, module_, environment_, *folding);
        for (auto& block : function_.blocks) {
            emitted_.clear();
            for (const auto id : block.values) {
                const auto& node = function_.values[id.value];
                if (needs_expansion(node)) {
                    const auto original = node;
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
                    }
                }
                emitted_.push_back(id);
            }
            block.values.swap(emitted_);
        }
    }

private:
    hir::TypeId type(ValueId id) const { return function_.values[id.value].type; }

    bool needs_expansion(const ManagedValue& v) const {
        if (v.operands.empty() || (v.kind != ValueKind::Binary && v.kind != ValueKind::Unary &&
            v.kind != ValueKind::Select && v.kind != ValueKind::Intrinsic &&
            (v.kind != ValueKind::Cast || v.cast == Cast::Reinterpret))) return false;
        if (v.kind == ValueKind::Intrinsic && v.intrinsic != IntrinsicOperation::Fabs &&
            v.intrinsic != IntrinsicOperation::Copysign && v.intrinsic != IntrinsicOperation::Fmin &&
            v.intrinsic != IntrinsicOperation::Fmax) return false;
        const auto software = [&](hir::TypeId id) {
            const auto f = format(module_, id);
            return f && (soft_scalar_ || f->bits == 128);
        };
        return software(v.type) || software(type(v.operands.front()));
    }

    ValueId emit(ManagedValue node) {
        node.id = {static_cast<std::uint32_t>(function_.values.size())};
        node.location = location_;
        node.inline_site = site_;
        emitted_.push_back(node.id);
        function_.values.push_back(std::move(node));
        return emitted_.back();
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
        return cast(Cast::ZeroExtend, wide_, cast(Cast::Reinterpret, storage(f), x));
    }
    ValueId fraction(ValueId x, unsigned bits) {
        return band(x, c(mask_to(bit_not({}), bits)));
    }
    ValueId jam(ValueId x, ValueId shift) {
        const auto over = op(Binary::UnsignedGreaterEqual, shift, n(128));
        const auto q = choose(over, c(0), shr(x, shift));
        return bor(q, flag(ne(shl(q, shift), x)));
    }

    struct Number {
        ValueId raw, magnitude, sign, nan, inf, zero;
    };
    Number decode(ValueId x, Format f) {
        const auto magnitude = fraction(x, f.bits - 1);
        const auto inf = c(f.infinity());
        return {x, magnitude, band(x, c(f.sign())), lt(inf, magnitude),
                eq(inf, magnitude), eq(magnitude, c(0))};
    }

    struct Normal { ValueId significand, exponent; };
    Normal normalize(const Number& x, Format f) {
        const auto field = cast(Cast::Truncate, count_, shr(x.magnitude, n(f.fraction)));
        const auto subnormal = eq(field, n(0));
        const auto sig = bor(fraction(x.raw, f.fraction),
                             choose(subnormal, c(0), c(shift_left({1}, f.fraction))));
        const auto leading = clz(sig);
        return {shr(shl(sig, leading), n(15)),
                sub(sub(choose(subnormal, n(1), field), n(f.bias)),
                    sub(leading, n(127 - f.fraction)))};
    }

    // magnitude * 2^scale. The low bit may include discarded sticky bits.
    ValueId pack(ValueId magnitude, ValueId scale, Format f) {
        const auto leading = clz(magnitude);
        const auto exponent = add(scale, sub(n(127), leading));
        const auto biased = add(exponent, n(f.bias));
        const auto tiny = op(Binary::SignedLess, biased, n(1));
        const auto extra = choose(tiny, sub(n(1), biased), n(0));
        const auto extended = jam(shl(magnitude, leading), add(n(125 - f.fraction), extra));
        const auto retained = shr(extended, n(2));
        const auto residue = band(extended, c(3));
        const auto up = bor(lt(c(2), residue), band(eq(residue, c(2)), ne(band(retained, c(1)), c(0))));
        const auto field = shl(cast(Cast::ZeroExtend, wide_, choose(tiny, n(0), sub(biased, n(1)))),
                               n(f.fraction));
        auto finite = add(field, add(retained, flag(up)));
        if (environment_.flush_denormal_results)
            finite = choose(lt(finite, c(shift_left({1}, f.fraction))), c(0), finite);
        const auto overflow = op(Binary::SignedGreater, exponent, n(f.bias));
        return choose(eq(magnitude, c(0)), c(0), choose(overflow, c(f.infinity()), finite));
    }

    ValueId product(const Normal& a, const Normal& b, Format f) {
        const auto al = fraction(a.significand, 56), bl = fraction(b.significand, 56);
        const auto ah = shr(a.significand, n(56)), bh = shr(b.significand, n(56));
        const auto low = mul(al, bl);
        const auto mid = add(add(mul(ah, bl), mul(al, bh)), shr(low, n(56)));
        const auto high = add(mul(ah, bh), shr(mid, n(56)));
        const auto leading = bor(shl(high, n(4)), shr(fraction(mid, 56), n(52)));
        const auto sticky = ne(bor(fraction(mid, 52), fraction(low, 56)), c(0));
        return pack(bor(leading, flag(sticky)), sub(add(a.exponent, b.exponent), n(116)), f);
    }

    ValueId quotient(const Normal& a, const Normal& b, Format f) {
        const auto first = op(Binary::UnsignedGreaterEqual, a.significand, b.significand);
        auto q = flag(first);
        auto rem = choose(first, sub(a.significand, b.significand), a.significand);
        // Four radix-2^29 digits. Dividing the leading 64 numerator bits by
        // the leading 35 divisor bits overestimates a digit by at most one.
        const auto divisor = cast(Cast::Truncate, word_, shr(b.significand, n(78)));
        // The finite computation also runs for a zero divisor.
        const auto safe = choose(eq(divisor, literal(word_, 0)), literal(word_, 1), divisor);
        for (unsigned digit = 0; digit < 4; ++digit) {
            const auto numerator = cast(Cast::Truncate, word_, shr(rem, n(49)));
            const auto estimate = cast(Cast::ZeroExtend, wide_, op(Binary::UnsignedDivide, numerator, safe));
            const auto residual = sub(shl(rem, n(29)), mul(estimate, b.significand));
            const auto borrow = op(Binary::SignedLess, residual, c(0));
            rem = choose(borrow, add(residual, b.significand), residual);
            q = bor(shl(q, n(29)), sub(estimate, flag(borrow)));
        }
        return pack(bor(q, flag(ne(rem, c(0)))), sub(sub(a.exponent, b.exponent), n(116)), f);
    }

    ValueId compare(Binary operation, const Number& a, const Number& b) {
        const auto unordered = bor(a.nan, b.nan);
        const auto equal = bor(eq(a.raw, b.raw), band(a.zero, b.zero));
        if (operation == Binary::Equal) return choose(unordered, literal(bool_, 0), equal);
        if (operation == Binary::NotEqual) return bor(unordered, eq(equal, literal(bool_, 0)));
        const bool reverse = operation == Binary::SignedGreater || operation == Binary::SignedGreaterEqual;
        const auto& l = reverse ? b : a;
        const auto& r = reverse ? a : b;
        const auto negative = ne(l.sign, c(0));
        auto less = choose(ne(l.sign, r.sign), negative,
                           choose(negative, lt(r.magnitude, l.magnitude), lt(l.magnitude, r.magnitude)));
        less = choose(equal, literal(bool_, operation == Binary::SignedLessEqual ||
                                             operation == Binary::SignedGreaterEqual), less);
        return choose(unordered, literal(bool_, 0), less);
    }

    ValueId arithmetic(Binary op, const Number& a, const Number& b, Format f) {
        const auto x = normalize(a, f), y = normalize(b, f);
        const auto inf = c(f.infinity());
        const auto quiet = c(shift_left({1}, f.fraction - 1));
        const auto nan = bor(inf, quiet);
        auto sign = this->op(Binary::BitXor, a.sign, b.sign);
        ValueId result;
        if (op == Binary::Multiply) {
            result = choose(bor(a.zero, b.zero), c(0), product(x, y, f));
            result = bor(sign, choose(bor(a.inf, b.inf), inf, result));
            result = choose(bor(band(a.inf, b.zero), band(b.inf, a.zero)), nan, result);
        } else if (op == Binary::SignedDivide || op == Binary::UnsignedDivide) {
            result = choose(bor(a.zero, b.inf), c(0), quotient(x, y, f));
            result = bor(sign, choose(bor(a.inf, b.zero), inf, result));
            result = choose(bor(band(a.zero, b.zero), band(a.inf, b.inf)), nan, result);
        } else {
            const auto bsign = op == Binary::Subtract ? this->op(Binary::BitXor, b.sign, c(f.sign())) : b.sign;
            const auto swap = lt(a.magnitude, b.magnitude);
            const auto exp = choose(swap, y.exponent, x.exponent);
            const auto large = shl(choose(swap, y.significand, x.significand), n(3));
            const auto small = jam(shl(choose(swap, x.significand, y.significand), n(3)),
                                   sub(exp, choose(swap, x.exponent, y.exponent)));
            const auto same = eq(a.sign, bsign);
            const auto mag = choose(same, add(large, small), sub(large, small));
            sign = choose(swap, bsign, a.sign);
            result = bor(choose(bor(same, ne(mag, c(0))), sign, c(0)), pack(mag, sub(exp, n(115)), f));
            result = choose(bor(a.inf, b.inf), bor(inf, sign), result);
            result = choose(band(band(a.inf, b.inf), ne(a.sign, bsign)), nan, result);
        }
        // AArch64 propagates the first signaling NaN, then the first quiet NaN.
        const auto take_b = band(b.nan, bor(eq(a.nan, literal(bool_, 0)),
            band(ne(band(a.raw, quiet), c(0)), eq(band(b.raw, quiet), c(0)))));
        return choose(bor(a.nan, b.nan), bor(choose(take_b, b.raw, a.raw), quiet), result);
    }

    std::optional<ValueId> expand(const ManagedValue& v) {
        const auto input = v.operands.front();
        const auto from = format(module_, type(input)), to = format(module_, v.type);
        if (v.kind == ValueKind::Cast && !from && to &&
            (v.cast == Cast::SignedIntegerToFloat || v.cast == Cast::UnsignedIntegerToFloat)) {
            const bool signed_input = v.cast == Cast::SignedIntegerToFloat;
            const auto x = cast(signed_input ? Cast::SignExtend : Cast::ZeroExtend, wide_, input);
            const auto negative = signed_input ? op(Binary::SignedLess, x, c(0)) : literal(bool_, 0);
            const auto mag = choose(negative, sub(c(0), x), x);
            return cast(Cast::Truncate, storage(*to),
                        bor(choose(negative, c(to->sign()), c(0)), pack(mag, n(0), *to)));
        }
        if (v.kind == ValueKind::Select && to) {
            return cast(Cast::Truncate, storage(*to),
                        choose(input, raw(v.operands[1], *to), raw(v.operands[2], *to)));
        }
        if (!from) return {};
        const auto a = decode(raw(input, *from), *from);
        if (v.kind == ValueKind::Cast) {
            const auto normalized = normalize(a, *from);
            if (v.cast == Cast::FloatToSignedInteger || v.cast == Cast::FloatToUnsignedInteger) {
                const auto distance = sub(normalized.exponent, n(112));
                auto mag = choose(op(Binary::SignedLess, distance, n(0)),
                                  shr(normalized.significand, sub(n(0), distance)),
                                  shl(normalized.significand, distance));
                mag = choose(op(Binary::SignedLess, normalized.exponent, n(0)), c(0), mag);
                return cast(Cast::Truncate, v.type, choose(ne(a.sign, c(0)), sub(c(0), mag), mag));
            }
            if (!to) return {};
            auto payload = fraction(a.raw, from->fraction);
            payload = from->fraction > to->fraction ? shr(payload, n(from->fraction - to->fraction))
                                                    : shl(payload, n(to->fraction - from->fraction));
            const auto nan = bor(c(bit_or(to->infinity(), shift_left({1}, to->fraction - 1))), payload);
            const auto finite = pack(normalized.significand, sub(normalized.exponent, n(112)), *to);
            const auto result = choose(a.nan, nan, choose(a.inf, c(to->infinity()), finite));
            return cast(Cast::Truncate, storage(*to), bor(choose(eq(a.sign, c(0)), c(0), c(to->sign())), result));
        }
        if (v.kind == ValueKind::Unary) {
            if (v.unary == UnaryOperation::IsZero) return a.zero;
            return cast(Cast::Truncate, storage(*from), op(Binary::BitXor, a.raw, c(from->sign())));
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Fabs)
            return cast(Cast::Truncate, storage(*from), a.magnitude);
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
            return cast(Cast::Truncate, storage(*from), choose(bor(b.nan, keep), a.raw, b.raw));
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Copysign)
            return cast(Cast::Truncate, storage(*from), bor(a.magnitude, b.sign));
        return {};
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    bool soft_scalar_;
    const floating::Environment& environment_;
    hir::TypeId wide_, word_, count_, bool_;
    SourceLocation location_;
    std::optional<InlineSiteId> site_;
    std::vector<ValueId> emitted_;
};

} // namespace

void expand_software_floating(ManagedFunction& function, const hir::Module& module, bool soft_scalar,
                              const floating::Environment& environment, std::optional<floating::NanEncoding> folding,
                              Diagnostics& diagnostics) {
    Expansion(function, module, soft_scalar, environment).run(folding, diagnostics);
}

} // namespace cross::mir
