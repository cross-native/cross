// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>

namespace cross::mir {
namespace {

using Binary = BinaryOperation;
using Cast = CastOperation;

struct Format {
    unsigned bits;
    unsigned fraction;
    int bias;
    unsigned width() const { return bits == 80 ? 128 : bits; }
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
    case BuiltinType::F64: return Format{64, 52, 1023};
    case BuiltinType::Fptr: return module.address_bits == 32 ? Format{32, 23, 127} : Format{64, 52, 1023};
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

// Use the format's storage width for significands, u32 for exponents,
// and twice the storage width only for the exact product.
class Expansion {
public:
    Expansion(ManagedFunction& function, const hir::Module& module, bool soft_scalar,
              const Subtarget& subtarget, const CompilerOptions& options)
        : function_(function), module_(module), soft_scalar_(soft_scalar), subtarget_(subtarget),
          options_(options), environment_(options.floating_environment), encoding_(subtarget.nan_encoding()),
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
            return f && (soft_scalar_ || f->bits == 128);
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

    ValueId unlikely(ValueId condition) {
        ManagedValue v;
        v.kind = ValueKind::Intrinsic;
        v.intrinsic = IntrinsicOperation::Expect;
        v.type = bool_;
        v.integer = 0;
        v.operands = {condition};
        return emit(std::move(v));
    }

    ValueId literal(hir::TypeId type, UInt128 bits) {
        ManagedValue v;
        v.kind = ValueKind::ConstantInteger;
        v.type = type;
        v.integer = bits.low;
        v.integer_high = bits.high;
        return emit(std::move(v));
    }
    ValueId c(UInt128 bits) { return literal(work_, bits); }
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
        return emit(make_cast(function_, module_, to, kind, x));
    }
    ValueId choose(ValueId cond, ValueId x, ValueId y) {
        ManagedValue v;
        v.kind = ValueKind::Select;
        v.type = type(x);
        v.operands = {cond, x, y};
        return emit(std::move(v));
    }
    // On cores without a leading-zero instruction, halve the search
    // distance each time. Scan only the first nonempty word of a pair.
    ValueId clz(ValueId x) {
        if (!subtarget_.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32)) {
            const auto width = hir::type_bits(module_, type(x));
            if (width > 32) {
                const auto half = integer(width / 2);
                const auto top = resize(half, shr(x, n(width / 2)));
                const auto low = resize(half, x);
                const auto empty = eq(top, literal(half, 0));
                const auto zero = n(0);
                const auto offset = choose(empty, n(width / 2), zero);
                return add(offset, clz(choose(empty, low, top)));
            }
            const auto head = block_;
            const auto loop = new_block();
            const auto done = new_block();
            const auto zero = n(0);
            const auto half = n(16);
            branch({}, {loop});
            enter(loop);
            const auto word = phi(count_, {{head, x}});
            const auto zeros = phi(count_, {{head, zero}});
            const auto step = phi(count_, {{head, half}});
            const auto distance = sub(n(32), step);
            const auto empty = eq(shr(word, distance), zero);
            const auto shift = choose(empty, step, zero);
            const auto moved = shl(word, shift);
            const auto count = add(zeros, shift);
            const auto next = shr(step, n(1));
            function_.values[word.value].incoming.push_back({loop, moved});
            function_.values[zeros.value].incoming.push_back({loop, count});
            function_.values[step.value].incoming.push_back({loop, next});
            branch(ne(next, zero), {loop, done});
            enter(done);
            return add(count, resize(count_, eq(moved, zero)));
        }
        ManagedValue v;
        v.kind = ValueKind::Intrinsic;
        v.intrinsic = IntrinsicOperation::Clz;
        v.type = count_;
        v.operands = {x};
        return emit(std::move(v));
    }
    ValueId flag(ValueId condition) { return cast(Cast::ZeroExtend, work_, condition); }
    hir::TypeId storage(Format f) const {
        return f.bits == 32 ? count_ : f.bits == 64 ? word_ : wide_;
    }
    hir::TypeId integer(unsigned bits) const {
        return bits <= 32 ? count_ : bits <= 64 ? word_ : wide_;
    }
    ValueId resize(hir::TypeId to, ValueId x) {
        const auto bits = hir::type_bits(module_, type(x));
        const auto dest = hir::type_bits(module_, to);
        return cast(bits < dest ? Cast::ZeroExtend : bits > dest ? Cast::Truncate : Cast::Reinterpret, to, x);
    }
    ValueId fraction(ValueId x, unsigned bits) {
        return band(x, literal(type(x), mask_to(bit_not({}), bits)));
    }
    ValueId align(hir::TypeId to, ValueId x, unsigned count) {
        const auto value = resize(to, x);
        return shl(value, n(count));
    }
    ValueId signed_bit(ValueId negative, Format f) {
        const auto sign = c(f.sign());
        return choose(negative, sign, c(0));
    }
    ValueId bit_at(unsigned position) { return c(shift_left({1}, position)); }
    ValueId raw(ValueId x, Format f) {
        const auto bits = cast(Cast::Reinterpret, storage(f), x);
        if (!f.extended()) return bits;
        // Keep contiguous fields internally, omitting the x87 integer bit.
        const auto low = fraction(bits, 63);
        const auto high = shr(bits, n(1));
        return bor(low, band(high, c(UInt128{0x8000000000000000ULL, 0x7fff})));
    }
    ValueId encode(ValueId x, Format f) {
        if (!f.extended()) return x;
        const auto exponent = band(x, c(f.infinity()));
        const auto nonzero = flag(ne(exponent, c(0)));
        const auto explicit_bit = shl(nonzero, n(63));
        const auto low = bor(fraction(x, 63), explicit_bit);
        const auto high = band(x, c(bit_or(f.infinity(), f.sign())));
        return bor(low, shl(high, n(1)));
    }
    ValueId jam(ValueId x, ValueId shift) {
        const auto kept = shr(x, shift);
        const auto discarded = ne(shl(kept, shift), x);
        return bor(kept, flag(discarded));
    }
    ValueId jam_constant(ValueId x, unsigned count) {
        const auto kept = resize(work_, shr(x, n(count)));
        const auto dropped = fraction(x, count);
        return bor(kept, flag(ne(dropped, literal(type(x), 0))));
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
    ValueId exponent_field(ValueId magnitude, Format f) {
        return resize(count_, shr(magnitude, n(f.fraction)));
    }

    template<class Compute>
    Normal uncommon_normal(ValueId condition, Normal ordinary, Compute compute) {
        const auto head = block_;
        const auto slow = new_block();
        const auto done = new_block();
        branch(unlikely(condition), {slow, done});
        enter(slow);
        const auto adjusted = compute();
        const auto tail = block_;
        branch({}, {done});
        enter(done);
        return {phi(work_, {{head, ordinary.significand}, {tail, adjusted.significand}}),
                phi(count_, {{head, ordinary.exponent}, {tail, adjusted.exponent}})};
    }

    Normal unpack(ValueId magnitude, Format f) {
        const auto field = exponent_field(magnitude, f);
        const auto subnormal = eq(field, n(0));
        const auto biased = choose(subnormal, n(1), field);
        const auto base = sub(biased, n(1));
        const auto sig = sub(magnitude, align(work_, base, f.fraction));
        return {sig, biased};
    }

    // Nonzero finite argument, with a biased (possibly negative) exponent.
    Normal normalized(ValueId magnitude, ValueId field, Format f) {
        const auto tail = fraction(magnitude, f.fraction);
        const auto sig = bor(tail, bit_at(f.fraction));
        return uncommon_normal(eq(field, n(0)), {sig, field}, [&] {
            const auto zeros = clz(tail);
            const auto distance = sub(zeros, n(f.width() - 1 - f.fraction));
            return Normal{shl(tail, distance), sub(n(1), distance)};
        });
    }

    // The explicit integer bit contributes one unit to the exponent.
    // Add half an ulp minus one, plus the retained low bit for ties.
    ValueId round(ValueId sig, ValueId field, Format f, unsigned drop = 2) {
        const auto low = resize(count_, sig);
        const auto kept = shr(low, n(drop));
        const auto odd = band(kept, n(1));
        const auto increment = add(odd, n((1U << (drop - 1)) - 1));
        const auto incremented = add(sig, resize(work_, increment));
        const auto retained = shr(incremented, n(drop));
        const auto exponent = align(work_, field, f.fraction);
        return add(exponent, retained);
    }

    ValueId flush(ValueId magnitude, Format f) {
        if (!environment_.flush_denormal_results) return magnitude;
        const auto subnormal = lt(magnitude, bit_at(f.fraction));
        return choose(subnormal, c(0), magnitude);
    }

    ValueId pack(ValueId sig, ValueId field, Format f) {
        // One unsigned test covers both ends of the exponent range.
        const auto outside = op(Binary::UnsignedGreaterEqual, field, n(2 * f.bias));
        const auto adjusted = uncommon_normal(outside, {sig, field}, [&] {
            const auto distance = sub(n(0), field);
            const auto limit = n(f.fraction + 3);
            const auto shift = choose(lt(distance, limit), distance, limit);
            const auto tiny = jam(sig, shift);
            if (options_.finite_math_only) return Normal{tiny, n(0)};
            const auto overflow = op(Binary::SignedGreater, field, n(0));
            const auto inf = n(2 * f.bias + 1);
            return Normal{choose(overflow, c(0), tiny), choose(overflow, inf, n(0))};
        });
        return flush(round(adjusted.significand, adjusted.exponent, f), f);
    }

    ValueId product(const Normal& a, const Normal& b, Format f) {
        ValueId sig;
        if (f.width() <= 64) {
            const auto full = integer(2 * f.width());
            const auto left = resize(full, a.significand);
            const auto right = resize(full, b.significand);
            sig = jam_constant(mul(left, right), f.fraction - 3);
        } else {
            const auto left = shl(a.significand, n(112 - f.fraction));
            const auto right = shl(b.significand, n(112 - f.fraction));
            sig = wide_product(left, right);
        }
        const auto biased = add(a.exponent, b.exponent);
        const auto field = sub(biased, n(f.bias + 1));
        if (f.width() == 128) {
            // The limb product has its binary point at bit 116. A select
            // of two constant shifts avoids a variable shift of a pair.
            const auto large = op(Binary::UnsignedGreaterEqual, sig, bit_at(117));
            const auto high = choose(large, sig, shl(sig, n(1)));
            const auto extended = jam_constant(high, 115 - f.fraction);
            return pack(extended, add(field, resize(count_, large)), f);
        }
        const auto large = resize(count_, shr(sig, n(f.fraction + 4)));
        // In [1,2), discard one bit. In [2,4), discard two.
        const auto high = shr(sig, large);
        const auto sticky = band(sig, c(1));
        const auto low = bor(sticky, band(high, c(1)));
        const auto extended = bor(shr(high, n(1)), low);
        return pack(extended, add(field, large), f);
    }

    ValueId wide_product(ValueId a, ValueId b) {
        const auto al = fraction(a, 64), bl = fraction(b, 64);
        const auto ah = shr(a, n(64)), bh = shr(b, n(64));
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
        return bor(leading, flag(sticky));
    }

    ValueId quotient(const Normal& a, const Normal& b, Format f) {
        const auto smaller = lt(a.significand, b.significand);
        const auto twice = shl(a.significand, n(1));
        const auto dividend = choose(smaller, twice, a.significand);
        const auto difference = sub(a.exponent, b.exponent);
        const auto biased = add(difference, n(f.bias - 1));
        const auto field = sub(biased, resize(count_, smaller));
        const auto width = std::min(64U, subtarget_.selected_integer_bits());
        IntegerOperationCostQuery query{width, false};
        query.native_only = true;
        const bool divide = subtarget_.integer_operation_cost(CostedIntegerOperation::Divide, query).has_value();
        if (divide && 2 * f.fraction + 3 <= width) {
            const auto numerator = align(word_, dividend, f.fraction + 1);
            const auto denominator = resize(word_, b.significand);
            const auto q = op(Binary::UnsignedDivide, numerator, denominator);
            const auto rem = sub(numerator, mul(denominator, q));
            const auto kept = align(work_, q, 1);
            const auto sticky = flag(ne(rem, literal(word_, 0)));
            return pack(bor(kept, sticky), field, f);
        }
        // A digit estimate uses at most half the hardware divide width
        // minus one bit. The truncated divisor has at least one more
        // significant bit than the digit, so one correction suffices.
        const auto max_digit = divide ? width / 2 - 1 : 1U;
        const auto steps = (f.fraction + max_digit) / max_digit;
        const auto digit = (f.fraction + steps) / steps;
        const auto total = digit * steps;
        const auto discard = f.fraction + 1 + digit - width;
        const auto div_type = integer(width);
        const auto divisor = divide ? resize(div_type, shr(b.significand, n(discard))) : b.significand;
        const auto initial = sub(dividend, b.significand);
        const auto one = c(1);
        const auto enough_bits = bit_at(total);
        const auto head = block_;
        const auto loop = new_block();
        const auto done = new_block();
        branch({}, {loop});
        enter(loop);
        const auto quotient = phi(work_, {{head, one}});
        const auto remainder = phi(work_, {{head, initial}});
        const auto scaled = shl(remainder, n(digit));
        const auto shifted = shl(quotient, n(digit));
        ValueId q, rem;
        if (divide) {
            const auto numerator = discard >= digit ? shr(remainder, n(discard - digit))
                                                    : shl(remainder, n(digit - discard));
            const auto top = resize(div_type, numerator);
            const auto estimate = resize(work_, op(Binary::UnsignedDivide, top, divisor));
            // Even when the product wraps, the residual fits in a signed word.
            const auto residual = sub(scaled, mul(estimate, b.significand));
            const auto borrow = op(Binary::SignedLess, residual, c(0));
            rem = choose(borrow, add(residual, b.significand), residual);
            q = bor(shifted, sub(estimate, flag(borrow)));
        } else {
            const auto trial = sub(scaled, divisor);
            const auto borrow = op(Binary::ShiftRightArithmetic, trial, c(f.width() - 1));
            rem = add(trial, band(divisor, borrow));
            const auto next = bor(shifted, one);
            q = add(next, borrow);
        }
        function_.values[quotient.value].incoming.push_back({loop, q});
        function_.values[remainder.value].incoming.push_back({loop, rem});
        branch(lt(q, enough_bits), {loop, done});
        enter(done);
        const auto sticky = flag(ne(rem, c(0)));
        const auto kept = total == f.fraction + 1 ? shl(q, n(1))
                        : total == f.fraction + 2 ? q : jam_constant(q, total - f.fraction - 2);
        return pack(bor(kept, sticky), field, f);
    }

    ValueId compare(Binary operation, const Number& a, const Number& b) {
        const auto ordered = [&](ValueId result) {
            if (options_.finite_math_only) return result;
            if (a.format.width() <= 64) {
                const auto inf = c(a.format.infinity());
                const auto first = sub(inf, a.magnitude);
                const auto either = bor(first, sub(inf, b.magnitude));
                return band(result, op(Binary::SignedGreaterEqual, either, c(0)));
            }
            const auto first = is_nan(a);
            const auto unordered = bor(first, is_nan(b));
            return band(result, eq(unordered, literal(bool_, 0)));
        };
        if (operation == Binary::Equal || operation == Binary::NotEqual) {
            const auto combined = bor(a.magnitude, b.magnitude);
            const auto zeros = eq(combined, c(0));
            const auto equal = ordered(bor(eq(a.raw, b.raw), zeros));
            return operation == Binary::Equal ? equal : eq(equal, literal(bool_, 0));
        }
        const bool reverse = operation == Binary::SignedGreater || operation == Binary::SignedGreaterEqual;
        const bool inclusive = operation == Binary::SignedLessEqual || operation == Binary::SignedGreaterEqual;
        const auto key = [&](const Number& x) {
            const auto width = x.format.width();
            const auto aligned = shl(x.raw, n(width - x.format.logical_bits()));
            const auto mask = op(Binary::ShiftRightArithmetic, aligned, c(width - 1));
            // Masking off the sign avoids a doubleword shift of a pair.
            const auto complement = width == 128 ? fraction(mask, width - 1) : shr(mask, n(1));
            const auto inverted = op(Binary::BitXor, aligned, complement);
            if (width == 128) return inverted;
            // A negative key is -magnitude, including for negative zero.
            return sub(inverted, mask);
        };
        const auto lhs = key(reverse ? b : a);
        const auto rhs = key(reverse ? a : b);
        const auto predicate = inclusive ? Binary::SignedLessEqual : Binary::SignedLess;
        const auto less = op(predicate, lhs, rhs);
        if (a.format.width() == 128) {
            const auto mag = bor(a.magnitude, b.magnitude);
            const auto zeros = eq(mag, c(0));
            return ordered(choose(zeros, literal(bool_, inclusive), less));
        }
        return ordered(less);
    }

    ValueId align_addend(ValueId sig, ValueId gap, Format f) {
        if (f.width() < 128) return jam(sig, gap);
        // A variable shift and its sticky test each cross a limb.
        // Equal exponents need neither, including exact cancellation.
        const auto head = block_;
        const auto align = new_block();
        const auto done = new_block();
        branch(ne(gap, n(0)), {align, done});
        enter(align);
        const auto shifted = jam(sig, gap);
        branch({}, {done});
        enter(done);
        return phi(work_, {{head, sig}, {align, shifted}});
    }

    ValueId sum(const Number& a, const Number& b, ValueId bsign, Format f) {
        const auto swap = lt(a.magnitude, b.magnitude);
        const auto sign = choose(swap, bsign, a.sign);
        const auto large = choose(swap, b.magnitude, a.magnitude);
        const auto small = choose(swap, a.magnitude, b.magnitude);
        const auto lhs = unpack(large, f);
        const auto rhs = unpack(small, f);
        const auto gap = sub(lhs.exponent, rhs.exponent);
        const auto far = lt(n(f.fraction + 2), gap);
        const auto head = block_;
        const auto done = new_block();
        const auto near = new_block();
        const auto dominant = bor(large, sign);
        branch(far, {done, near});
        enter(near);
        const auto l = shl(lhs.significand, n(3));
        const auto unshifted = shl(rhs.significand, n(3));
        const auto r = align_addend(unshifted, gap, f);
        const auto same = eq(a.sign, bsign);
        const auto total = add(l, r);
        const auto magnitude = choose(same, total, sub(l, r));
        const auto point = f.fraction + 3;
        const auto biased = sub(lhs.exponent, n(1));
        const auto carry = resize(count_, shr(magnitude, n(point + 1)));
        const auto shortfall = lt(magnitude, bit_at(point));
        const auto normalized = uncommon_normal(shortfall, {magnitude, biased}, [&] {
            const auto zeros = clz(magnitude);
            const auto leading = sub(zeros, n(f.width() - 1 - point));
            const auto distance = choose(lt(leading, biased), leading, biased);
            return Normal{shl(magnitude, distance), sub(biased, distance)};
        });
        const auto raised = normalized.significand;
        ValueId extended;
        if (f.width() == 128) {
            // Place the binary point above four low bits. The sticky
            // bit stays below the guard even after a left shift.
            const auto carried = ne(carry, n(0));
            extended = choose(carried, raised, shl(raised, n(1)));
        } else {
            const auto sticky = band(raised, c(1));
            extended = bor(shr(raised, carry), sticky);
        }
        const auto field = add(normalized.exponent, carry);
        auto packed = round(extended, field, f, f.width() == 128 ? 4 : 3);
        if (!options_.finite_math_only) {
            const auto overflow = lt(n(2 * f.bias - 1), field);
            packed = choose(overflow, c(f.infinity()), packed);
        }
        const auto vanished = eq(magnitude, c(0));
        const auto zero = options_.signed_zeros ? band(a.sign, bsign) : c(0);
        const auto result = choose(vanished, zero, bor(sign, flush(packed, f)));
        const auto tail = block_;
        branch({}, {done});
        enter(done);
        return phi(work_, {{head, dominant}, {tail, result}});
    }

    floating::NanPropagation propagation(Format f) const {
        return encoding_.propagation[static_cast<unsigned>(ieee_format(f))];
    }
    ValueId default_nan(Format f) {
        const auto bits = floating::nan(ieee_format(f), encoding_).bits;
        if (!f.extended()) return c(bits);
        return c(bit_or(f.infinity(), UInt128{1ULL << 62, encoding_.negative_default ? 0x4000U : 0U}));
    }
    bool default_only(Format f) const {
        return propagation(f) == floating::NanPropagation::Default ||
               propagation(f) == floating::NanPropagation::Unimplemented;
    }
    ValueId propagate(const Number& a, const Number& b, Format f, ValueId otherwise) {
        const auto a_nan = is_nan(a);
        const auto b_nan = is_nan(b);
        const auto either = bor(a_nan, b_nan);
        if (default_only(f)) return choose(either, default_nan(f), otherwise);
        const auto quiet = bit_at(f.fraction - 1);
        auto take_a = a_nan;
        if (propagation(f) == floating::NanPropagation::FirstSignaling) {
            const auto zero = c(0);
            const auto a_quiet = ne(band(a.raw, quiet), zero);
            const auto b_signaling = eq(band(b.raw, quiet), zero);
            const auto prefer_b = band(b_nan, band(a_quiet, b_signaling));
            take_a = band(a_nan, eq(prefer_b, literal(bool_, 0)));
        } else if (propagation(f) == floating::NanPropagation::LargerSignificand) {
            const auto greater = lt(b.magnitude, a.magnitude);
            const auto tie = eq(a.magnitude, b.magnitude);
            take_a = bor(greater, band(tie, eq(a.sign, c(0))));
        }
        const auto selected = choose(take_a, a.raw, b.raw);
        return choose(either, bor(selected, quiet), otherwise);
    }

    ValueId arithmetic(Binary operation, const Number& a, const Number& b, Format f) {
        const bool multiply = operation == Binary::Multiply;
        const bool divide = operation == Binary::SignedDivide || operation == Binary::UnsignedDivide;
        const auto bsign = operation == Binary::Subtract ? op(Binary::BitXor, b.sign, c(f.sign())) : b.sign;
        if (!multiply && !divide && options_.finite_math_only) return sum(a, b, bsign, f);
        const auto sign = op(Binary::BitXor, a.sign, bsign);
        const auto special = [&](const Number& x) {
            if (options_.finite_math_only) return is_zero(x);
            if (f.width() == 128) {
                // The exponent fits in the upper word. Avoid a borrow
                // chain and a wide comparison with infinity minus one.
                const auto field = exponent_field(x.magnitude, f);
                const auto full = eq(field, n(2 * f.bias + 1));
                return multiply || divide ? bor(full, is_zero(x)) : full;
            }
            const auto inf = c(f.infinity());
            if (!multiply && !divide) return op(Binary::UnsignedGreaterEqual, x.magnitude, inf);
            const auto one = c(1);
            const auto val = sub(x.magnitude, one);
            return op(Binary::UnsignedGreaterEqual, val, sub(inf, one));
        };
        ValueId exceptional_input;
        if (f.width() == 32 && !options_.finite_math_only) {
            // In [0, infinity), both differences have a clear sign bit.
            const auto limit = c(subtract(f.infinity(), {1}));
            const auto left = sub(limit, a.magnitude);
            auto bad = bor(left, sub(limit, b.magnitude));
            if (multiply || divide) {
                const auto one = c(1);
                bad = bor(bad, sub(a.magnitude, one));
                bad = bor(bad, sub(b.magnitude, one));
            }
            exceptional_input = op(Binary::SignedLess, bad, c(0));
        } else {
            const auto first = special(a);
            exceptional_input = bor(first, special(b));
        }
        const auto exceptional = new_block();
        const auto finite = new_block();
        const auto done = new_block();
        branch(unlikely(exceptional_input), {exceptional, finite});

        enter(exceptional);
        auto selected = sign;
        if (!options_.finite_math_only) {
            const auto inf = c(f.infinity());
            const auto nan = default_nan(f);
            const auto a_inf = is_inf(a);
            const auto b_inf = is_inf(b);
            if (multiply || divide) {
                const auto a_zero = is_zero(a);
                const auto b_zero = is_zero(b);
                const auto high = bor(a_inf, multiply ? b_inf : b_zero);
                const auto low = bor(a_zero, multiply ? b_zero : b_inf);
                const auto regular = choose(high, bor(sign, inf), sign);
                selected = choose(band(high, low), nan, regular);
            } else {
                const auto infinities = band(a_inf, b_inf);
                const auto invalid = band(infinities, ne(a.sign, bsign));
                const auto infinity = bor(inf, choose(a_inf, a.sign, bsign));
                selected = choose(invalid, nan, infinity);
            }
            selected = propagate(a, b, f, selected);
        }
        branch({}, {done});

        enter(finite);
        ValueId result;
        if (multiply || divide) {
            const auto x = normalized(a.magnitude, exponent_field(a.magnitude, f), f);
            const auto y = normalized(b.magnitude, exponent_field(b.magnitude, f), f);
            const auto mag = multiply ? product(x, y, f) : quotient(x, y, f);
            result = bor(sign, mag);
        } else {
            result = sum(a, b, bsign, f);
        }
        const auto regular_end = block_;
        branch({}, {done});
        enter(done);
        return phi(work_, {{regular_end, result}, {exceptional, selected}});
    }

    ValueId square_root(const Number& a, Format f) {
        const auto zero = is_zero(a);
        const auto special = options_.finite_math_only ? zero
            : bor(zero, op(Binary::UnsignedGreaterEqual, a.raw, c(f.infinity())));
        const auto exceptional = new_block();
        const auto finite = new_block();
        const auto done = new_block();
        branch(unlikely(special), {exceptional, finite});
        enter(exceptional);
        auto selected = a.raw;
        if (!options_.finite_math_only) {
            const auto nan = default_nan(f);
            const auto quieted = default_only(f) ? nan : bor(a.raw, bit_at(f.fraction - 1));
            const auto kept = bor(zero, eq(a.sign, c(0)));
            const auto other = choose(kept, a.raw, nan);
            selected = choose(is_nan(a), quieted, other);
        }
        branch({}, {done});
        enter(finite);
        auto x = normalized(a.magnitude, exponent_field(a.magnitude, f), f);
        x.exponent = sub(x.exponent, n(f.bias));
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
        const auto stream = shl(mantissa, n(f.width() - f.fraction));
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
        const auto partial = bor(scaled, shr(input, n(f.width() - 2)));
        const auto trial = bor(shl(root, n(2)), one);
        const auto residual = sub(partial, trial);
        // The residual fits in the signed loop type. Read its sign bit
        // directly even when the loop type is split into two registers.
        const auto sign = cast(Cast::Truncate, count_, shr(residual, n(f.width() - 1)));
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
        branch({}, {done});

        enter(done);
        return phi(work_, {{exceptional, selected}, {finish, packed}});
    }

    ValueId from_integer(ValueId input, bool signed_input, Format f) {
        const auto bits = hir::type_bits(module_, type(input));
        const auto width = std::max(32U, bits);
        const auto t = integer(width);
        const auto x = bits == width ? resize(t, input)
            : cast(signed_input ? Cast::SignExtend : Cast::ZeroExtend, t, input);
        const auto zero = literal(t, 0);
        const auto negative = signed_input ? op(Binary::SignedLess, x, zero) : literal(bool_, 0);
        const auto mag = signed_input ? choose(negative, sub(zero, x), x) : x;
        const auto leading = clz(mag);
        const auto top = shl(mag, leading);
        const auto field = sub(n(f.bias + int(width) - 2), leading);
        ValueId result;
        if (bits - unsigned(signed_input) <= f.fraction + 1) {
            const auto sig = width <= f.fraction + 1
                ? align(work_, top, f.fraction + 1 - width)
                : resize(work_, shr(top, n(width - 1 - f.fraction)));
            result = add(sig, align(work_, field, f.fraction));
        } else {
            // Rounding the largest u128 to binary32 can carry into infinity.
            const auto drop = width - 1 - f.fraction;
            if (drop < 32 && width == f.width()) {
                const auto kept = shr(top, n(drop));
                const auto odd = band(kept, c(1));
                const auto low = fraction(top, drop);
                const auto threshold = sub(bit_at(drop - 1), odd);
                const auto up = op(Binary::UnsignedLess, threshold, low);
                const auto rounded = add(kept, flag(up));
                result = add(rounded, align(work_, field, f.fraction));
            } else {
                const auto extended = jam_constant(top, drop - 2);
                result = round(extended, field, f);
            }
        }
        const auto sign = signed_input && width == f.width() && !f.extended()
            ? band(x, c(f.sign())) : signed_bit(negative, f);
        const auto nonzero = bor(sign, result);
        const auto empty = eq(mag, zero);
        return encode(choose(empty, c(0), nonzero), f);
    }

    ValueId to_integer(const Number& a, hir::TypeId to, bool signed_result) {
        const auto f = a.format;
        const auto width = std::max(f.width(), hir::type_bits(module_, to));
        const auto t = integer(width);
        const auto field = exponent_field(a.magnitude, f);
        const auto tail = fraction(a.raw, f.fraction);
        const auto significand = bor(tail, bit_at(f.fraction));
        const auto aligned = align(t, significand, width - 1 - f.fraction);
        const auto shifted = shr(aligned, sub(n(int(width) + f.bias - 1), field));
        const auto below_one = lt(field, n(f.bias));
        const auto zero = literal(t, 0);
        auto result = choose(below_one, zero, shifted);
        if (signed_result) {
            const auto negative = ne(a.sign, c(0));
            result = choose(negative, sub(zero, result), result);
        }
        return resize(to, result);
    }

    ValueId convert(const Number& a, Format to) {
        const auto from = a.format;
        if (from.bits == to.bits) return encode(a.raw, to);
        const auto negative = ne(a.sign, c(0));
        const auto nan_input = is_nan(a);
        const auto infinite = is_inf(a);
        const auto zero = is_zero(a);
        const auto payload = fraction(a.raw, from.fraction);
        const bool widen = from.fraction < to.fraction;
        ValueId finite;
        if (widen) {
            if (from.bias == to.bias) {
                work_ = storage(to);
                const auto mag = resize(work_, a.magnitude);
                finite = flush(shl(mag, n(to.fraction - from.fraction)), to);
            } else {
                const auto x = normalized(a.magnitude, exponent_field(a.magnitude, from), from);
                const auto field = add(x.exponent, n(to.bias - from.bias - 1));
                work_ = storage(to);
                const auto exponent = align(work_, field, to.fraction);
                const auto sig = align(work_, x.significand, to.fraction - from.fraction);
                const auto packed = add(exponent, sig);
                finite = choose(zero, c(0), packed);
            }
        } else {
            const auto x = unpack(a.magnitude, from);
            const auto field = add(x.exponent, n(to.bias - from.bias - 1));
            work_ = storage(to);
            const auto sig = jam_constant(x.significand, from.fraction - to.fraction - 2);
            finite = pack(sig, field, to);
        }
        const auto sign = signed_bit(negative, to);
        auto result = bor(sign, finite);
        if (!options_.finite_math_only) {
            const auto inf = bor(sign, c(to.infinity()));
            result = choose(infinite, inf, result);
            auto nan = default_nan(to);
            if (!default_only(to)) {
                const auto moved = widen ? align(work_, payload, to.fraction - from.fraction)
                                         : resize(work_, shr(payload, n(from.fraction - to.fraction)));
                const auto quiet = bor(inf, bit_at(to.fraction - 1));
                nan = bor(quiet, moved);
            }
            result = choose(nan_input, nan, result);
        }
        return encode(result, to);
    }

    std::optional<ValueId> expand(const ManagedValue& v) {
        const auto input = v.operands.front();
        const auto from = format(module_, type(input)), to = format(module_, v.type);
        work_ = storage(from ? *from : *to);
        if (v.kind == ValueKind::Cast && !from && to &&
            (v.cast == Cast::SignedIntegerToFloat || v.cast == Cast::UnsignedIntegerToFloat))
            return from_integer(input, v.cast == Cast::SignedIntegerToFloat, *to);
        if (v.kind == ValueKind::Select && to) {
            const auto first = cast(Cast::Reinterpret, work_, v.operands[1]);
            const auto second = cast(Cast::Reinterpret, work_, v.operands[2]);
            return choose(input, first, second);
        }
        if (!from) return {};
        const auto a = decode(raw(input, *from), *from);
        if (v.kind == ValueKind::Cast) {
            if (v.cast == Cast::FloatToSignedInteger || v.cast == Cast::FloatToUnsignedInteger)
                return to_integer(a, v.type, v.cast == Cast::FloatToSignedInteger);
            if (to) return convert(a, *to);
            return {};
        }
        if (v.kind == ValueKind::Unary) {
            if (v.unary == UnaryOperation::IsZero) return is_zero(a);
            return encode(op(Binary::BitXor, a.raw, c(from->sign())), *from);
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Fabs)
            return encode(a.magnitude, *from);
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Sqrt)
            return encode(square_root(a, *from), *from);
        if (v.operands.size() != 2) return {};
        const auto b = decode(raw(v.operands[1], *from), *from);
        if (v.kind == ValueKind::Binary) {
            if (v.binary >= Binary::Equal) return compare(v.binary, a, b);
            return encode(arithmetic(v.binary, a, b, *from), *from);
        }
        if (v.kind == ValueKind::Intrinsic &&
            (v.intrinsic == IntrinsicOperation::Fmin || v.intrinsic == IntrinsicOperation::Fmax)) {
            auto keep = compare(v.intrinsic == IntrinsicOperation::Fmin
                ? Binary::SignedLessEqual : Binary::SignedGreaterEqual, a, b);
            if (!options_.finite_math_only) {
                const auto right_nan = is_nan(b);
                const auto left_number = op(Binary::UnsignedLessEqual, a.magnitude, c(from->infinity()));
                keep = band(left_number, bor(right_nan, keep));
            }
            return encode(choose(keep, a.raw, b.raw), *from);
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Copysign)
            return encode(bor(a.magnitude, b.sign), *from);
        return {};
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    bool soft_scalar_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    const floating::Environment& environment_;
    floating::NanEncoding encoding_;
    hir::TypeId wide_, word_, count_, bool_, work_;
    SourceLocation location_;
    std::optional<InlineSiteId> site_;
    BlockId block_;
    EffectId effect_;
};

} // namespace

bool expand_software_floating(ManagedFunction& function, const hir::Module& module, bool soft_scalar,
                              const Subtarget& subtarget, const CompilerOptions& options, Diagnostics& diagnostics) {
    return Expansion(function, module, soft_scalar, subtarget, options).run(options.tree_ccp, diagnostics);
}

} // namespace cross::mir
