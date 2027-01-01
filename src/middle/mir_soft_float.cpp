// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"
#include "middle/mir_share.hpp"
#include "middle/mir_float_scale.hpp"
#include "middle/mir_shared_float.hpp"

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cstdlib>

namespace cross::mir {
// When a high product must itself be built from halfwords and
// normalization needs a search, prefer short, low-pressure sequences.
bool prefer_small_arithmetic(const Subtarget& cpu) {
    return cpu.selected_integer_bits() == 32 &&
           !cpu.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32) &&
           !cpu.integer_operation_cost(CostedIntegerOperation::MultiplyHigh, {32, false, {}, true});
}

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

bool arithmetic(const ManagedValue& v) {
    using Op = IntrinsicOperation;
    if (v.operands.empty() || (v.kind != ValueKind::Binary && v.kind != ValueKind::Unary &&
        v.kind != ValueKind::Select && v.kind != ValueKind::Intrinsic &&
        (v.kind != ValueKind::Cast || v.cast == Cast::Reinterpret))) return false;
    if (v.kind == ValueKind::Intrinsic && v.intrinsic != Op::Sqrt && v.intrinsic != Op::Fabs &&
        v.intrinsic != Op::Copysign && v.intrinsic != Op::Fmin && v.intrinsic != Op::Fmax) return false;
    return true;
}

bool expands(const ManagedFunction& function, const hir::Module& module, SoftwareFloatExpansion mode, const ManagedValue& v) {
    if (!arithmetic(v)) return false;
    const auto software = [&](hir::TypeId id) {
        const auto f = format(module, id);
        return f && software_float_width(mode, f->bits);
    };
    return software(v.type) || software(function.values[v.operands.front().value].type);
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
    Expansion(ManagedFunction& function, const hir::Module& module, SoftwareFloatExpansion mode,
              const Subtarget& subtarget, const CompilerOptions& options)
        : function_(function), module_(module), mode_(mode), subtarget_(subtarget),
          options_(options), environment_(options.floating_environment), encoding_(subtarget.nan_encoding()),
          wide_(*module.builtin(BuiltinType::U128)),
          word_(*module.builtin(BuiltinType::U64)), count_(*module.builtin(BuiltinType::U32)),
          bool_(*module.builtin(BuiltinType::Bool)) {}

    bool run(bool fold, Diagnostics& diagnostics) {
        if (std::ranges::none_of(function_.values, [&](const auto& v) { return needs_expansion(v); })) return false;
        // Fold source operations before expansion hides their floating
        // semantics behind integer sign, exponent and significand fields.
        if (fold) (void)fold_constants(function_, module_, environment_, encoding_);
        facts_.resize(function_.values.size());
        for (const auto& v : function_.values) {
            if (v.kind != ValueKind::Binary ||
                (v.binary != Binary::Add && v.binary != Binary::Subtract)) continue;
            for (const auto id : v.operands) {
                const auto& input = function_.values[id.value];
                if (input.kind == ValueKind::Binary && input.binary == Binary::Multiply)
                    facts_[id.value].addend = true;
            }
        }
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
                if (const auto f = format(module_, original.type); f && f->bits <= 64 &&
                    !facts_[id.value].addend)
                    facts_[id.value] = properties(original, *f);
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

    // Build the common tail before expanding its callers. The integer
    // signature transports the significand (three extra bits) and exponent.
    void rounding_body(Format f) {
        location_ = function_.location;
        enter(function_.entry);
        work_ = storage(f);
        const auto result = pack(function_.parameters[0], function_.parameters[1], f, 3);
        function_.blocks[block_.value].terminator = {
            TerminatorKind::Return, location_, result, {}, effect_, {}};
    }

    void share_with(std::optional<hir::FunctionId> addition, std::optional<hir::FunctionId> rounding,
                    Diagnostics& diagnostics) {
        addition_ = addition;
        rounding_ = rounding;
        run(false, diagnostics);
        chain_effects(function_);
    }

private:
    ValueId call(hir::FunctionId id, ValueId a, ValueId b) {
        ManagedValue v;
        v.kind = ValueKind::Call;
        v.callee = id;
        v.type = module_.function(id).result_type;
        v.operands = {a, b};
        for (auto arg : v.operands) v.call_arguments.push_back({arg, {}, type(arg), false});
        return emit(std::move(v));
    }

    hir::TypeId type(ValueId id) const { return function_.values[id.value].type; }

    bool needs_expansion(const ManagedValue& v) const { return expands(function_, module_, mode_, v); }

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
    ValueId clz(ValueId x, std::optional<ValueId>* normalized = nullptr) {
        if (!subtarget_.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32)) {
            const auto width = hir::type_bits(module_, type(x));
            if (width > 32) {
                const auto half = integer(width / 2);
                const auto top = resize(half, shr(x, n(width / 2)));
                const auto low = resize(half, x);
                const auto empty = eq(top, literal(half, 0));
                const auto zero = n(0);
                const auto offset = choose(empty, n(width / 2), zero);
                const auto first = choose(empty, low, top);
                if (normalized && width == 64 && fast_routine()) {
                    // Search the first nonempty limb only. The low
                    // word is zero if the upper half was empty.
                    std::optional<ValueId> leading;
                    const auto count = clz(first, &leading);
                    const auto last = choose(empty, zero, low);
                    const auto lower = shl(last, count);
                    const auto distance = sub(n(31), count);
                    const auto extra = shr(shr(last, n(1)), distance);
                    const auto upper = bor(*leading, extra);
                    const auto high = align(word_, upper, 32);
                    *normalized = bor(high, resize(word_, lower));
                    return add(offset, count);
                }
                return add(offset, clz(first));
            }
            // Keep the shifted word and count together. A
            // signed positive test also stops immediately for zero,
            // which the conversion handles separately.
            if (normalized && halfwords_ && width == 32) {
                auto initial = x;
                auto offset = n(0);
                if (options_.optimize_for == OptimizationGoal::Speed) {
                    for (const auto step : {16U, 8U}) {
                        const auto head = block_, shift = new_block(), done = new_block();
                        branch(lt(initial, n(1U << (32 - step))), {shift, done});
                        enter(shift);
                        const auto shifted = shl(initial, n(step));
                        const auto advanced = add(offset, n(step));
                        branch({}, {done});
                        enter(done);
                        initial = phi(count_, {{head, initial}, {shift, shifted}});
                        offset = phi(count_, {{head, offset}, {shift, advanced}});
                    }
                }
                const auto start = block_, test = new_block(), step = new_block(), done = new_block();
                const auto zero = n(0);
                branch({}, {test});
                enter(test);
                const auto word = phi(count_, {{start, initial}});
                const auto count = phi(count_, {{start, offset}});
                branch(op(Binary::SignedGreater, word, zero), {step, done});
                enter(step);
                const auto moved = shl(word, n(1));
                const auto next = add(count, n(1));
                function_.values[word.value].incoming.push_back({step, moved});
                function_.values[count.value].incoming.push_back({step, next});
                branch({}, {test});
                enter(done);
                *normalized = word;
                return count;
            }
            // Integer conversion needs the shifted word too, and
            // selects zero separately. Keep the result of the search.
            if (normalized && options_.optimize_for == OptimizationGoal::Speed) {
                const auto zero = n(0);
                auto word = x;
                auto zeros = zero;
                for (unsigned step : {16U, 8U, 4U, 2U, 1U}) {
                    const auto empty = lt(word, n(1U << (32 - step)));
                    if (fast_routine()) {
                        // Skip both updates if the top group is
                        // nonzero. All shifts have immediate counts.
                        const auto head = block_;
                        const auto shift = new_block();
                        const auto done = new_block();
                        branch(unlikely(empty), {shift, done});
                        enter(shift);
                        const auto shifted = shl(word, n(step));
                        const auto advanced = add(zeros, n(step));
                        branch({}, {done});
                        enter(done);
                        word = phi(count_, {{head, word}, {shift, shifted}});
                        zeros = phi(count_, {{head, zeros}, {shift, advanced}});
                        continue;
                    }
                    const auto shift = choose(empty, n(step), zero);
                    word = shl(word, shift);
                    zeros = add(zeros, shift);
                }
                *normalized = word;
                return zeros;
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
            if (normalized) {
                *normalized = moved;
                return count;
            }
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
        // A single pair shift can produce its own sticky bit. Split
        // at the limb boundary so no word shift has a count of 32.
        if (type(x) == word_ && work_ == word_ && halfwords_) {
            const auto lo = resize(count_, x), hi = resize(count_, shr(x, n(32)));
            const auto near = new_block(), far = new_block(), done = new_block();
            branch(lt(shift, n(32)), {near, far});
            enter(near);
            const auto complement = sub(n(31), shift);
            const auto dropped = shl(shl(lo, n(1)), complement);
            const auto spill = shl(shl(hi, n(1)), complement);
            const auto lower = bor(shr(lo, shift), spill);
            const auto upper = align(word_, shr(hi, shift), 32);
            const auto joined = bor(upper, resize(word_, lower));
            branch({}, {done});
            enter(far);
            const auto rest = sub(shift, n(32));
            const auto last = resize(word_, shr(hi, rest));
            const auto lower_bits = shl(hi, n(1));
            const auto lost = bor(lo, shl(lower_bits, sub(n(31), rest)));
            branch({}, {done});
            enter(done);
            const auto kept = phi(word_, {{near, joined}, {far, last}});
            const auto tail = phi(count_, {{near, dropped}, {far, lost}});
            return bor(kept, flag(ne(tail, n(0))));
        }
        const auto kept = shr(x, shift);
        const auto discarded = ne(shl(kept, shift), x);
        return bor(kept, flag(discarded));
    }
    ValueId jam_constant(ValueId x, unsigned count) {
        const auto kept = resize(work_, shr(x, n(count)));
        const auto dropped = fraction(x, count);
        return bor(kept, flag(ne(dropped, literal(type(x), 0))));
    }

    // Record facts before replacing the floating definitions by bit casts.
    // Each property is independent. In particular fabs can still produce a
    // NaN, and an integer conversion can still produce a zero.
    struct Facts {
        bool finite{}, no_subnormal{}, clear_sign{}, addend{};
        OptionalId<ValueId> magnitude{}, sign{}, integer{};
        bool signed_input{};
    };
    Facts properties(const ManagedValue& v, Format f) const {
        if (v.kind == ValueKind::ConstantFloating) {
            const auto field = (v.integer & f.infinity().low) >> f.fraction;
            const auto mag = v.integer & (f.sign().low - 1);
            return {field != unsigned(2 * f.bias + 1), field != 0 || mag == 0, !(v.integer & f.sign().low)};
        }
        if (v.kind == ValueKind::Cast &&
            (v.cast == Cast::UnsignedIntegerToFloat || v.cast == Cast::SignedIntegerToFloat)) {
            const auto input = v.operands[0];
            const auto bits = hir::type_bits(module_, type(input));
            const bool sign = v.cast == Cast::SignedIntegerToFloat;
            // Rounding a u128 to f32 can overflow. A zero top bit rules it out.
            const auto high_zero = known_leading_zeros(function_, module_, input) != 0;
            Facts facts{f.bits != 32 || bits < 128 || sign || high_zero, true, !sign || high_zero};
            facts.integer = input;
            facts.signed_input = sign;
            return facts;
        }
        if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Fabs) {
            const auto& x = facts_[v.operands[0].value];
            return {x.finite, x.no_subnormal, true};
        }
        return {};
    }

    struct Number {
        ValueId raw, magnitude, sign;
        Format format;
        Facts facts;
    };
    Number decode(ValueId id, Format f) {
        const auto x = raw(id, f);
        const auto facts = facts_[id.value];
        if (facts.sign) return {x, *facts.magnitude, *facts.sign, f, facts};
        if (facts.clear_sign) return {x, x, c(0), f, facts};
        return {x, fraction(x, f.logical_bits() - 1), band(x, c(f.sign())), f, facts};
    }
    ValueId is_nan(const Number& x) {
        return x.facts.finite ? literal(bool_, 0) : lt(c(x.format.infinity()), x.magnitude);
    }
    ValueId is_inf(const Number& x) {
        return x.facts.finite ? literal(bool_, 0) : eq(c(x.format.infinity()), x.magnitude);
    }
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
    Normal normalized(ValueId magnitude, ValueId field, Format f, bool nonzero = false) {
        // For a single word, subtract the exponent less one. On the
        // subnormal edge the whole magnitude is already the fraction.
        // Keep the low limbs untouched for multiword significands.
        const auto tail = f.width() == 32 ? magnitude : fraction(magnitude, f.fraction);
        ValueId sig;
        if (f.width() == 32) {
            const auto base = sub(field, n(1));
            sig = sub(magnitude, shl(base, n(f.fraction)));
        } else {
            sig = bor(tail, bit_at(f.fraction));
        }
        return uncommon_normal(eq(field, n(0)), {sig, field}, [&] {
            // With no CLZ, keep the rare normalization out of the way.
            // Move the binary point and exponent together. The loop is
            // entered only for a nonzero subnormal significand.
            if (nonzero && !subtarget_.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32)) {
                const auto head = block_;
                const auto loop = new_block();
                const auto done = new_block();
                const auto one = n(1);
                const auto hidden = bit_at(f.fraction);
                branch({}, {loop});
                enter(loop);
                const auto part = phi(work_, {{head, tail}});
                const auto exp = phi(count_, {{head, one}});
                const auto raised = shl(part, one);
                const auto reduced = sub(exp, one);
                function_.values[part.value].incoming.push_back({loop, raised});
                function_.values[exp.value].incoming.push_back({loop, reduced});
                branch(lt(raised, hidden), {loop, done});
                enter(done);
                return Normal{raised, reduced};
            }
            const auto zeros = clz(tail);
            const auto distance = sub(zeros, n(f.width() - 1 - f.fraction));
            return Normal{shl(tail, distance), sub(n(1), distance)};
        });
    }

    Normal nonzero_operand(const Number& x) {
        const auto f = x.format;
        const auto field = exponent_field(x.magnitude, f);
        if (!x.facts.no_subnormal) return normalized(x.magnitude, field, f, f.width() <= 64);
        const auto tail = fraction(x.magnitude, f.fraction);
        return {bor(tail, bit_at(f.fraction)), field};
    }

    // The explicit integer bit contributes one unit to the exponent.
    // Add half an ulp minus one, plus the retained low bit for ties.
    ValueId round(ValueId sig, ValueId field, Format f, unsigned drop = 2,
                  std::optional<ValueId> sign = {}) {
        const auto low = resize(count_, sig);
        const auto kept = shr(low, n(drop));
        const auto odd = band(kept, n(1));
        const auto increment = add(odd, n((1U << (drop - 1)) - 1));
        const auto incremented = add(sig, resize(work_, increment));
        const auto retained = shr(incremented, n(drop));
        const auto exponent = align(work_, field, f.fraction);
        return add(sign ? bor(*sign, exponent) : exponent, retained);
    }

    ValueId flush(ValueId magnitude, Format f) {
        if (!environment_.flush_denormal_results) return magnitude;
        const auto subnormal = lt(magnitude, bit_at(f.fraction));
        return choose(subnormal, c(0), magnitude);
    }

    ValueId pack(ValueId sig, ValueId field, Format f, unsigned drop = 2) {
        if (rounding_) {
            if (drop == 2) sig = shl(sig, n(1));
            return call(*rounding_, sig, field);
        }
        // One unsigned test covers both ends of the exponent range.
        const auto outside = op(Binary::UnsignedGreaterEqual, field, n(2 * f.bias));
        const auto adjusted = uncommon_normal(outside, {sig, field}, [&] {
            const auto distance = sub(n(0), field);
            const auto limit = n(f.fraction + drop + 1);
            const auto shift = choose(lt(distance, limit), distance, limit);
            const auto tiny = jam(sig, shift);
            if (options_.finite_math_only) return Normal{tiny, n(0)};
            const auto overflow = op(Binary::SignedGreater, field, n(0));
            const auto inf = n(2 * f.bias + 1);
            return Normal{choose(overflow, c(0), tiny), choose(overflow, inf, n(0))};
        });
        return flush(round(adjusted.significand, adjusted.exponent, f, drop), f);
    }

    // A possible carry moves the point by just one bit. A select of
    // adjacent pairs avoids a general doubleword shift on 32-bit cores.
    ValueId shift_carry(ValueId sig, ValueId carry, Format f) {
        ValueId high;
        if (f.width() > subtarget_.selected_integer_bits()) {
            const auto shifted = shr(sig, n(1));
            high = choose(ne(carry, n(0)), shifted, sig);
        } else {
            high = shr(sig, carry);
        }
        return bor(high, band(sig, c(1)));
    }

    // Return the leading word or pair, with the discarded bits
    // collected separately. All partial products fit in a word.
    ValueId limb_product(ValueId x, ValueId y, Format f, ValueId& sticky) {
        if (f.bits == 32) {
            // Two 8 by 16 cross products and a carry fit in one word.
            const auto xl = fraction(x, 16), yl = fraction(y, 16);
            const auto lo = mul(xl, yl);
            const auto xh = shr(x, n(16)), yh = shr(y, n(16));
            const auto first = mul(xh, yl);
            const auto cross = add(first, mul(xl, yh));
            const auto upper = mul(xh, yh);
            const auto partial = add(shl(upper, n(16)), cross);
            const auto hi = add(partial, shr(lo, n(16)));
            sticky = fraction(lo, 16);
            return hi;
        }
        // Four products of 14-bit limbs plus the previous carry fit
        // in 30 bits. Column three begins at bit 42, two bits below
        // the sticky position. Only the last four columns survive.
        const auto digit = [&](ValueId v, unsigned col) {
            if (col) v = shr(v, n(col * 14));
            return fraction(resize(count_, v), 14);
        };
        ValueId a[4], b[4], carry{}, tail{}, result{};
        for (unsigned col = 0; col < 7; ++col) {
            if (col < 4) {
                a[col] = digit(x, col);
                b[col] = digit(y, col);
            }
            auto sum = carry;
            for (unsigned i = col > 3 ? col - 3 : 0; i <= std::min(col, 3U); ++i) {
                const auto term = mul(a[i], b[col - i]);
                sum = !col ? term : add(sum, term);
            }
            if (col < 6) carry = shr(sum, n(14));
            if (col < 4) {
                const auto low = fraction(sum, col == 3 ? 2 : 14);
                tail = col ? bor(tail, low) : low;
            }
            if (col == 3) {
                const auto low = fraction(sum, 14);
                result = resize(word_, shr(low, n(2)));
            }
            if (col > 3) {
                const auto part = col == 6 ? sum : fraction(sum, 14);
                result = bor(result, align(word_, part, col * 14 - 44));
            }
        }
        sticky = tail;
        return result;
    }

    ValueId product(const Normal& a, const Normal& b, Format f) {
        ValueId sig;
        if (f.bits <= 64 && halfwords_) {
            ValueId tail;
            const auto top = limb_product(a.significand, b.significand, f, tail);
            const auto drop = f.bits == 32 ? 4U : 5U;
            const auto more = bor(tail, fraction(resize(count_, top), drop));
            const auto kept = shr(top, n(drop));
            sig = bor(kept, flag(ne(more, n(0))));
        } else if (f.width() <= 64) {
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
        const auto extended = shift_carry(sig, large, f);
        return pack(extended, add(field, large), f, 3);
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

    // Approximate 1 / d for d in [1, 2). The top three fraction bits
    // select a four-bit reciprocal of the midpoint, in sixteenths.
    // A product step uses the high half of a word, or of a halfword
    // when only the low product is native.
    ValueId reciprocal(ValueId divisor, unsigned bits) {
        const auto leading = shr(divisor, n(bits - 6));
        const auto index = band(leading, n(28));
        const auto table = shr(n(0x899abcdf), index);
        const auto seed = band(table, n(15));
        auto r = shl(seed, n(bits - 4));
        // d has bits-1 fraction bits, r has bits. Each Newton step
        // r*(2-d*r) squares the relative error (initially <= 11/128).
        // Round the inner product down and bias the last result low.
        for (unsigned i = 0; i < (bits == 32 ? 3U : 2U); ++i) {
            if (bits == 32) {
                const auto dr = op(Binary::UnsignedMultiplyHigh, divisor, r);
                const auto error = sub(n(0), dr);
                const auto high = op(Binary::UnsignedMultiplyHigh, r, error);
                r = shl(high, n(1));
            } else {
                const auto shift = n(16);
                const auto dr = shr(mul(divisor, r), shift);
                const auto error = sub(n(65536), dr);
                const auto high = shr(mul(r, error), shift);
                r = shl(high, n(1));
            }
        }
        return sub(r, n(8));
    }

    // Keep the leading word of the divisor and the same binary point
    // in the remainder. The biased reciprocal is low by less than
    // 2^-25 (2^-10 with halfwords), including the truncated divisor.
    // Dropping the remainder's low bits costs less than 2^(1-bits)
    // before scaling. Thus the estimate is exact or one too small.
    ValueId reciprocal_quotient(ValueId dividend, ValueId divisor, ValueId field, Format f) {
        const bool high = subtarget_.integer_operation_cost(CostedIntegerOperation::MultiplyHigh,
                                                            {32, false, {}, true}).has_value();
        const auto bits = high ? 32U : 16U;
        const auto top = [&](ValueId x) {
            return bits > f.fraction + 1 ? shl(x, n(bits - 1 - f.fraction))
                                        : resize(count_, shr(x, n(f.fraction + 1 - bits)));
        };
        const auto inverse = reciprocal(top(divisor), bits);
        const auto digit = f.bits == 32 ? (high ? 24U : 8U) : (high ? 18U : 9U);
        const auto total = f.bits == 32 ? 24U : 54U;
        const bool single = digit == total;
        const auto initial = single ? dividend : sub(dividend, divisor);
        const auto one = c(1);
        const auto limit = bit_at(total);
        const auto head = block_;
        if (!single) {
            const auto loop = new_block();
            branch({}, {loop});
            enter(loop);
        }
        const auto r = single ? initial : phi(work_, {{head, initial}});
        const auto q = single ? one : phi(work_, {{head, one}});
        // The initial dividend can be nearly four. Leave one more
        // high bit when estimating the entire quotient in one step.
        const auto numerator = single ? shl(r, n(bits - f.fraction - 2)) : top(r);
        const auto product = high ? op(Binary::UnsignedMultiplyHigh, numerator, inverse)
                                  : mul(numerator, inverse);
        const auto point = single ? 30U : 31U;
        const auto estimate = resize(work_, shr(product, n(point - digit)));
        // Subtract modulo the working width. The exact residual is
        // below twice the divisor, so no high product is needed here.
        const auto scaled = shl(r, n(digit));
        const auto residual = sub(scaled, mul(estimate, divisor));
        const auto low = op(Binary::UnsignedGreaterEqual, residual, divisor);
        const auto adjusted = choose(low, sub(residual, divisor), residual);
        const auto combined = single ? estimate : bor(shl(q, n(digit)), estimate);
        const auto next = add(combined, flag(low));
        if (!single) {
            function_.values[r.value].incoming.push_back({block_, adjusted});
            function_.values[q.value].incoming.push_back({block_, next});
            const auto done = new_block();
            branch(lt(next, limit), {block_, done});
            enter(done);
        }
        const auto sticky = flag(ne(adjusted, c(0)));
        const auto kept = f.bits == 32 ? shl(next, n(1)) : next;
        return pack(bor(kept, sticky), field, f);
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
        const bool small = options_.optimize_for == OptimizationGoal::Size ||
                           options_.optimize_for == OptimizationGoal::MinimumSize;
        if (!divide && f.width() <= 64 && !(small && halfwords_))
            return reciprocal_quotient(dividend, b.significand, field, f);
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
        } else if (small && f.bits == 32 && halfwords_) {
            const auto trial = sub(scaled, divisor);
            const auto take = new_block(), next = new_block();
            branch(op(Binary::SignedLess, trial, c(0)), {next, take});
            enter(take);
            const auto advanced = add(shifted, one);
            branch({}, {next});
            enter(next);
            rem = phi(work_, {{loop, scaled}, {take, trial}});
            q = phi(work_, {{loop, shifted}, {take, advanced}});
        } else {
            const auto trial = sub(scaled, divisor);
            const auto borrow = op(Binary::ShiftRightArithmetic, trial, c(f.width() - 1));
            rem = add(trial, band(divisor, borrow));
            const auto next = bor(shifted, one);
            q = add(next, borrow);
        }
        function_.values[quotient.value].incoming.push_back({block_, q});
        function_.values[remainder.value].incoming.push_back({block_, rem});
        branch(lt(q, enough_bits), {loop, done});
        enter(done);
        const auto sticky = flag(ne(rem, c(0)));
        const auto kept = total == f.fraction + 1 ? shl(q, n(1))
                        : total == f.fraction + 2 ? q : jam_constant(q, total - f.fraction - 2);
        return pack(bor(kept, sticky), field, f);
    }

    ValueId compare(Binary operation, const Number& a, const Number& b, bool minmax = false) {
        // Min and max have their own NaN selection after the comparison.
        const bool check = !options_.finite_math_only && !minmax && !(a.facts.finite && b.facts.finite);
        const auto ordered = [&](ValueId result) {
            if (!check) return result;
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
            if (width == 32) {
                if (x.facts.clear_sign) return x.raw;
                const auto negative = op(Binary::SignedLess, x.raw, c(0));
                return choose(negative, sub(c(x.format.sign()), x.raw), x.raw);
            }
            const auto aligned = shl(x.raw, n(width - x.format.logical_bits()));
            const auto mask = op(Binary::ShiftRightArithmetic, aligned, c(width - 1));
            // Masking off the sign avoids a doubleword shift of a pair.
            const auto complement = width == 128 ? fraction(mask, width - 1) : shr(mask, n(1));
            const auto inverted = op(Binary::BitXor, aligned, complement);
            if (width == 128) return inverted;
            // A negative key is -magnitude, including for negative zero.
            return sub(inverted, mask);
        };
        const auto head = block_;
        BlockId done{};
        ValueId unordered{};
        if (check && a.format.width() == 32) {
            // Compare the larger unsigned magnitude with infinity. Drop
            // the sign on the left so the limit is a single shifted byte.
            const auto x = shl(a.raw, n(1));
            const auto y = shl(b.raw, n(1));
            const auto large = choose(lt(x, y), y, x);
            const auto nan = lt(c(shift_left(a.format.infinity(), 1)), large);
            done = new_block();
            const auto regular = new_block();
            unordered = literal(bool_, 0);
            branch(nan, {done, regular});
            enter(regular);
        }
        const auto lhs = key(reverse ? b : a);
        const auto rhs = key(reverse ? a : b);
        const auto predicate = inclusive ? Binary::SignedLessEqual : Binary::SignedLess;
        const auto less = op(predicate, lhs, rhs);
        if (check && a.format.width() == 32) {
            const auto regular = block_;
            branch({}, {done});
            enter(done);
            return phi(bool_, {{head, unordered}, {regular, less}});
        }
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

    // On a short register bank, put each alternative on its own edge.
    // In particular, do not carry both original operands across a fast
    // path that may yet need the general implementation.
    ValueId short_sum(const Number& a, const Number& b, ValueId bsign, Format f) {
        const auto head = block_;
        const auto swap = new_block(), ordered = new_block();
        const auto right = bor(b.magnitude, bsign);
        branch(lt(a.magnitude, b.magnitude), {swap, ordered});
        enter(swap);
        branch({}, {ordered});
        enter(ordered);
        const auto x = phi(work_, {{head, a.raw}, {swap, right}});
        const auto y = phi(work_, {{head, right}, {swap, a.raw}});
        const auto sign = band(x, c(f.sign()));
        const auto signs = op(Binary::BitXor, x, y);
        const auto minus = op(Binary::SignedLess, signs, c(0));
        const auto lhs = unpack(fraction(x, f.bits - 1), f);
        const auto rhs = unpack(fraction(y, f.bits - 1), f);
        const auto gap = sub(lhs.exponent, rhs.exponent);
        const auto done = new_block(), near = new_block();
        const auto early = flush(fraction(x, f.bits - 1), f);
        const auto dominant = bor(early, sign);
        branch(lt(n(f.fraction + 2), gap), {done, near});
        enter(near);
        const auto l = shl(lhs.significand, n(3));
        const auto r = align_addend(shl(rhs.significand, n(3)), gap, f);
        const auto base = sub(lhs.exponent, n(1));
        const auto plus = new_block(), subtract = new_block(), finish = new_block();
        branch(minus, {subtract, plus});
        enter(plus);
        const auto sum = add(l, r);
        const auto carry = resize(count_, shr(sum, n(f.fraction + 4)));
        const auto kept = shift_carry(sum, carry, f);
        const auto raised = add(base, carry);
        branch({}, {finish});

        enter(subtract);
        const auto diff = sub(l, r);
        const auto zero = c(0);
        const auto loop = new_block(), lift = new_block();
        branch(unlikely(eq(diff, zero)), {done, loop});
        enter(loop);
        const auto sig = phi(work_, {{subtract, diff}});
        const auto exp = phi(count_, {{subtract, base}});
        const auto small = lt(sig, bit_at(f.fraction + 3));
        branch(unlikely(band(small, ne(exp, n(0)))), {lift, finish});
        enter(lift);
        const auto more = shl(sig, n(1));
        const auto less = sub(exp, n(1));
        function_.values[sig.value].incoming.push_back({lift, more});
        function_.values[exp.value].incoming.push_back({lift, less});
        branch({}, {loop});

        enter(finish);
        const auto value = phi(work_, {{plus, kept}, {loop, sig}});
        const auto field = phi(count_, {{plus, raised}, {loop, exp}});
        ValueId mag;
        if (rounding_) {
            mag = pack(value, field, f, 3);
        } else {
            mag = round(value, field, f, 3);
            if (!options_.finite_math_only) {
                const auto overflow = lt(n(2 * f.bias - 1), field);
                mag = choose(overflow, c(f.infinity()), mag);
            }
            mag = flush(mag, f);
        }
        const auto rounded = bor(sign, mag);
        branch({}, {done});
        enter(done);
        return phi(work_, {{ordered, dominant}, {subtract, zero}, {finish, rounded}});
    }

    ValueId sum(const Number& a, const Number& b, ValueId bsign, Format f) {
        if (f.bits <= 64 && halfwords_) return short_sum(a, b, bsign, f);
        const bool like = bsign == b.sign &&
            (a.raw == b.raw || (a.facts.clear_sign && b.facts.clear_sign));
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
        const auto magnitude = like ? total : choose(same, total, sub(l, r));
        const auto point = f.fraction + 3;
        const auto biased = sub(lhs.exponent, n(1));
        const auto carry = resize(count_, shr(magnitude, n(point + 1)));
        const auto shortfall = lt(magnitude, bit_at(point));
        // Like signs cannot cancel. Two subnormals already have the
        // smallest exponent, so they need no left normalization either.
        BlockId cancelled{};
        ValueId zero{};
        const auto normalize = [&] {
            if (f.width() <= 64) {
                // A zero can only occur on this edge. Return it before
                // the leading-zero search and the rounding steps.
                cancelled = block_;
                zero = options_.signed_zeros ? band(a.sign, bsign) : c(0);
                const auto nonzero = new_block();
                branch(eq(magnitude, c(0)), {done, nonzero});
                enter(nonzero);
            }
            const auto zeros = clz(magnitude);
            const auto leading = sub(zeros, n(f.width() - 1 - point));
            const auto distance = choose(lt(leading, biased), leading, biased);
            return Normal{shl(magnitude, distance), sub(biased, distance)};
        };
        const Normal ordinary{magnitude, biased};
        const auto normalized = like ? ordinary : uncommon_normal(shortfall, ordinary, normalize);
        const auto raised = normalized.significand;
        ValueId extended;
        if (f.width() == 128) {
            // Place the binary point above four low bits. The sticky
            // bit stays below the guard even after a left shift.
            const auto carried = ne(carry, n(0));
            extended = choose(carried, raised, shl(raised, n(1)));
        } else {
            extended = shift_carry(raised, carry, f);
        }
        const auto field = add(normalized.exponent, carry);
        auto packed = round(extended, field, f, f.width() == 128 ? 4 : 3);
        if (!options_.finite_math_only) {
            const auto overflow = lt(n(2 * f.bias - 1), field);
            packed = choose(overflow, c(f.infinity()), packed);
        }
        ValueId result;
        if (f.width() == 128 && !like) {
            const auto vanished = eq(magnitude, c(0));
            zero = options_.signed_zeros ? band(a.sign, bsign) : c(0);
            result = choose(vanished, zero, bor(sign, flush(packed, f)));
        } else {
            result = bor(sign, flush(packed, f));
        }
        const auto tail = block_;
        branch({}, {done});
        enter(done);
        if (f.width() <= 64 && !like)
            return phi(work_, {{head, dominant}, {cancelled, zero}, {tail, result}});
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

    bool fast_routine() const {
        return options_.optimize_for == OptimizationGoal::Speed &&
               shared_operation(module_.function(function_.source));
    }

    ValueId arithmetic(const ManagedValue& v, const Number& a, const Number& b, Format f) {
        if (addition_ && v.binary == Binary::Subtract) {
            // NaN propagation observes the original sign and payload.
            const auto sign = c(f.sign());
            auto mask = sign;
            if (!options_.finite_math_only && !default_only(f)) {
                const auto nan = is_nan(b);
                mask = choose(nan, c(0), sign);
            }
            const auto changed = op(Binary::BitXor, b.raw, mask);
            const auto rhs = cast(Cast::Reinterpret, v.type, changed);
            return cast(Cast::Reinterpret, work_, call(*addition_, v.operands[0], rhs));
        }
        const auto operation = v.binary;
        const bool multiply = operation == Binary::Multiply;
        const bool divide = operation == Binary::SignedDivide || operation == Binary::UnsignedDivide;
        const auto bsign = operation == Binary::Subtract ? op(Binary::BitXor, b.sign, c(f.sign())) : b.sign;
        const bool finite_inputs = options_.finite_math_only || (a.facts.finite && b.facts.finite);
        if (!multiply && !divide && finite_inputs) return sum(a, b, bsign, f);
        const auto sign = op(Binary::BitXor, a.sign, bsign);
        // Bypass classification and normalization as a unit, but
        // keep a single copy of the long division and rounding code.
        const bool direct = divide && !f.extended() && fast_routine();
        BlockId normal{}, joined{};
        Normal dividend{}, divisor{};
        if (direct) {
            const auto slow = new_block();
            joined = new_block();
            const auto ex = normal_exponent(a.raw, f, slow);
            const auto ey = normal_exponent(b.raw, f, slow);
            const auto hidden = bit_at(f.fraction);
            dividend = {bor(fraction(a.raw, f.fraction), hidden), ex};
            divisor = {bor(fraction(b.raw, f.fraction), hidden), ey};
            normal = block_;
            branch({}, {joined});
            enter(slow);
        }
        const auto special = [&](const Number& x) {
            if (options_.finite_math_only || x.facts.finite)
                return multiply || divide ? is_zero(x) : literal(bool_, 0);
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
        if (f.width() == 32 && !options_.finite_math_only && !a.facts.finite && !b.facts.finite) {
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
            exceptional_input = a.raw == b.raw ? first : bor(first, special(b));
        }
        const auto exceptional = new_block();
        const auto finite = new_block();
        const auto done = new_block();
        branch(unlikely(exceptional_input), {exceptional, finite});

        enter(exceptional);
        auto selected = sign;
        if (!options_.finite_math_only && !(finite_inputs && multiply)) {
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
        // A following sum needs the sign and the *rounded* magnitude.
        // Split exceptional values on their own edge, preserving the
        // actual NaN sign. The finite path already has the two parts.
        auto& output = facts_[v.id.value];
        const bool parts = f.width() <= 64 && output.addend;
        const auto special_mag = parts ? fraction(selected, f.logical_bits() - 1) : selected;
        const auto special_sign = parts ? band(selected, c(f.sign())) : selected;
        branch({}, {done});

        enter(finite);
        ValueId result;
        if (multiply || divide) {
            auto x = nonzero_operand(a);
            auto y = a.raw == b.raw ? x : nonzero_operand(b);
            if (direct) {
                const auto last = block_;
                branch({}, {joined});
                enter(joined);
                // Only the difference of exponents is used, so both
                // fields on the direct edge can stay one less.
                const auto merge = [&](Normal fast, Normal other) {
                    return Normal{phi(work_, {{normal, fast.significand}, {last, other.significand}}),
                                  phi(count_, {{normal, fast.exponent}, {last, other.exponent}})};
                };
                x = merge(dividend, x);
                y = merge(divisor, y);
            }
            const auto mag = multiply ? product(x, y, f) : quotient(x, y, f);
            result = parts ? mag : bor(sign, mag);
        } else {
            result = sum(a, b, bsign, f);
        }
        const auto regular_end = block_;
        branch({}, {done});
        enter(done);
        const auto merged = phi(work_, {{regular_end, result}, {exceptional, special_mag}});
        if (!parts) return merged;
        output.magnitude = merged;
        output.sign = phi(work_, {{regular_end, sign}, {exceptional, special_sign}});
        return bor(merged, *output.sign);
    }

    // A shared body can afford different control flow for ordinary
    // operands. Only the slow path needs the original NaN payloads.
    void divert(ValueId condition, BlockId slow) {
        const auto next = new_block();
        branch(unlikely(condition), {slow, next});
        enter(next);
    }

    ValueId top_word(ValueId raw, Format f) {
        if (f.width() == 32) return raw;
        return resize(count_, shr(raw, n(f.width() - 32)));
    }

    ValueId normal_exponent(ValueId raw, Format f, BlockId slow) {
        const auto top = top_word(raw, f);
        const auto mag = shl(top, n(1));
        const auto field = shr(mag, n(f.fraction + 33 - f.width()));
        const auto base = sub(field, n(1));
        divert(op(Binary::UnsignedGreaterEqual, base, n(2 * f.bias)), slow);
        return base;
    }

    // Put the leading bit at the top. A split high product will
    // shift both factors down one bit for accumulation headroom.
    ValueId significand(ValueId x, Format f) {
        const auto aligned = shl(x, n(f.width() - 1 - f.fraction));
        return bor(aligned, c(f.sign()));
    }

    ValueId high_product(ValueId x, ValueId y, Format f, ValueId& sticky) {
        if (f.width() == 64 && subtarget_.integer_register_bits() == 32) {
            const auto xl = fraction(x, 32);
            const auto yl = fraction(y, 32);
            const auto xh = shr(x, n(32));
            const auto yh = shr(y, n(32));
            const auto low = mul(xl, yl);
            const auto first = mul(xh, yl);
            const auto second = mul(yh, xl);
            const auto cross = add(first, second);
            const auto middle = add(cross, shr(low, n(32)));
            const auto bottom = resize(count_, low);
            sticky = bor(bottom, resize(count_, middle));
            const auto high = mul(xh, yh);
            return add(high, shr(middle, n(32)));
        }
        const auto full = integer(2 * f.width());
        const auto a = resize(full, x);
        const auto b = resize(full, y);
        const auto product = mul(a, b);
        sticky = resize(work_, product);
        return resize(work_, shr(product, n(f.width())));
    }

    // Discarded bits occupy a whole word. Adding just less than half
    // rounds down at the midpoint, unless the retained bit is odd.
    ValueId round_words(ValueId bits, ValueId residue, ValueId prefix) {
        const auto packed = work_ == count_ ? add(bits, prefix) : bits;
        const auto low = resize(count_, bits);
        const auto odd = band(low, n(1));
        const auto partial = add(residue, n(0x7fffffff));
        const auto sum = add(partial, odd);
        const auto wrapped = lt(partial, residue);
        const auto wrap = bor(wrapped, lt(sum, partial));
        const auto increment = resize(work_, resize(count_, wrap));
        return add(packed, work_ == count_ ? increment : bor(prefix, increment));
    }

    ValueId single_product(ValueId x, ValueId y, ValueId prefix, Format f) {
        // Place the leading product bit at 54 or 55. In the upper
        // interval the low product is already the whole residue.
        // Keeping the implicit bit in the mask lets a single byte
        // clear discard the sign and the upper exponent bits.
        const auto a = resize(word_, significand(x, f));
        const auto tail_bits = fraction(y, 24);
        const auto b = resize(word_, bor(tail_bits, n(1 << 23)));
        const auto product = mul(a, b);
        const auto high = resize(count_, shr(product, n(32)));
        const auto low = resize(count_, product);
        const auto upper = new_block();
        const auto lower = new_block();
        const auto merge = new_block();
        branch(lt(high, n(1 << 23)), {lower, upper});
        enter(upper);
        const auto raised = add(prefix, n(1 << 23));
        branch({}, {merge});
        enter(lower);
        const auto shifted = shl(product, n(1));
        const auto head = resize(count_, shr(shifted, n(32)));
        const auto tail = resize(count_, shifted);
        branch({}, {merge});
        enter(merge);
        const auto value = phi(count_, {{upper, high}, {lower, head}});
        const auto residue = phi(count_, {{upper, low}, {lower, tail}});
        const auto field = phi(count_, {{upper, raised}, {lower, prefix}});
        return round_words(value, residue, field);
    }

    ValueId word_product(ValueId x, ValueId y, ValueId prefix, Format f) {
        // The leading words have 21 bits. Both cross products plus
        // the carry of the low product fit in one doubleword.
        const auto xl = fraction(x, 32), yl = fraction(y, 32);
        const auto leading = [&](ValueId v) {
            const auto hi = top_word(v, f);
            const auto fraction_bits = band(hi, n(0xfffff));
            return resize(work_, bor(fraction_bits, n(0x100000)));
        };
        const auto xh = leading(x), yh = leading(y);
        const auto first = mul(xl, yl);
        const auto left = mul(xh, yl);
        const auto second = add(left, shr(first, n(32)));
        const auto middle = add(mul(yh, xl), second);
        const auto upper_product = mul(xh, yh);
        const auto top = add(upper_product, shr(middle, n(32)));
        const auto bottom = resize(count_, first);
        const auto center = resize(count_, middle);
        // Only the leading bit and the presence of lower bits matter.
        const auto rest = shr(bottom, n(1));
        const auto sticky = bor(rest, band(bottom, n(1)));
        // Bit 105 of the full product (bit 9 of its top word)
        // chooses how many bits to bring up from the middle word.
        const auto upper = new_block();
        const auto lower = new_block();
        const auto merge = new_block();
        const auto head_word = top_word(top, f);
        branch(lt(head_word, n(1 << 9)), {lower, upper});
        const auto normalized = [&](unsigned shift, ValueId field) {
            const auto head = shl(top, n(shift));
            const auto bits = bor(head, resize(work_, shr(center, n(32 - shift))));
            const auto residue = bor(shl(center, n(shift)), sticky);
            return round_words(bits, residue, align(work_, field, 52));
        };
        enter(lower);
        const auto a = normalized(12, prefix);
        branch({}, {merge});
        enter(upper);
        const auto b = normalized(11, add(prefix, n(1)));
        branch({}, {merge});
        enter(merge);
        return phi(work_, {{lower, a}, {upper, b}});
    }

    ValueId normal_product(ValueId x, ValueId y, ValueId ex, ValueId ey, Format f, BlockId slow) {
        const auto fields = add(ex, ey);
        const auto base = sub(fields, n(f.bias + 1));
        // Leave room for normalization and the last rounding carry.
        divert(op(Binary::UnsignedGreaterEqual, base, n(2 * f.bias - 1)), slow);
        const auto signs = op(Binary::BitXor, x, y);
        const auto sign = band(signs, c(f.sign()));
        const bool limbs = f.bits <= 64 && halfwords_;
        const auto prepare = [&](ValueId value) {
            if (!limbs) return significand(value, f);
            const auto tail = fraction(value, f.fraction);
            return bor(tail, bit_at(f.fraction));
        };
        const auto a = prepare(x), b = prepare(y);
        if (f.width() == 128) {
            const auto left = shr(a, n(15));
            const auto right = shr(b, n(15));
            const auto high = wide_product(left, right);
            const auto carry = resize(count_, shr(high, n(117)));
            const auto below = eq(carry, n(0));
            const auto sig = choose(below, shl(high, n(1)), high);
            return round(sig, add(base, carry), f, 117 - f.fraction, sign);
        }
        const bool split = f.width() > subtarget_.integer_register_bits();
        const auto left = split && !limbs ? shr(a, n(1)) : a;
        const auto right = split && !limbs ? shr(b, n(1)) : b;
        ValueId low;
        const auto high = limbs ? limb_product(left, right, f, low) : high_product(left, right, f, low);
        const auto point = f.width() - 1 - 2 * unsigned(split);
        const auto carry = shr(high, n(point));
        const auto prefix = bor(sign, align(work_, base, f.fraction));
        const auto upper = new_block();
        const auto lower = new_block();
        const auto merge = new_block();
        branch(eq(carry, c(0)), {lower, upper});
        // Round before shifting. A nonzero low half breaks a tie
        // just like an odd retained bit. Even in the upper interval
        // the product of the two largest significands leaves room
        // in the high half for the rounding increment.
        const auto rounded = [&](unsigned drop, ValueId start) {
            const auto half = 1U << (drop - 1);
            const auto odd = resize(type(low), high);
            const auto parity = band(odd, literal(type(low), {2 * half}));
            const auto rest = bor(low, parity);
            const auto exact_even = eq(rest, literal(type(low), 0));
            const auto down = n(half - 1);
            const auto bias = choose(exact_even, down, n(half));
            const auto value = add(high, resize(work_, bias));
            return add(start, shr(value, n(drop)));
        };
        enter(lower);
        const auto lo = rounded(point - f.fraction - 1, prefix);
        branch({}, {merge});
        enter(upper);
        const auto hi = rounded(point - f.fraction, add(prefix, bit_at(f.fraction)));
        branch({}, {merge});
        enter(merge);
        return phi(work_, {{lower, lo}, {upper, hi}});
    }

    // Add a signed, aligned significand directly to the encoding of the
    // larger operand. While the exponent stays put, the encoding is
    // already the truncated result, including its sign. Keep the next
    // 32 bits separately for rounding. A gap below 32 makes this exact.
    ValueId normal_sum(ValueId x, ValueId y, Format f, BlockId slow) {
        const auto ax = top_word(x, f);
        const auto by = top_word(y, f);
        const auto left = shl(ax, n(1));
        const auto right = shl(by, n(1));
        const auto done = new_block();
        const auto tiny = new_block();
        const bool words = f.bits == 64 && subtarget_.target().select_pair_arithmetic;
        const auto shift = f.fraction + 33 - f.width();
        ValueId limit, large, small, pair;
        if (words) {
            limit = n(unsigned(2 * f.bias) << shift);
            // Check both fields before exchanging the operands. The
            // original values may die at the swap. Reserve enough
            // headroom for a cancellation of up to 53 positions.
            const auto floor = n((f.fraction + 2) << shift);
            const auto range = sub(limit, floor);
            const auto outside = [&](ValueId a) {
                return op(Binary::UnsignedGreaterEqual, sub(a, floor), range);
            };
            divert(outside(left), tiny);
            divert(outside(right), tiny);
            const auto magnitude = fraction(x, 63);
            const auto swap = lt(magnitude, fraction(y, 63));
            const auto start = block_;
            const auto exchange = new_block();
            const auto ordered = new_block();
            branch(swap, {exchange, ordered});
            enter(exchange);
            branch({}, {ordered});
            enter(ordered);
            large = phi(work_, {{start, x}, {exchange, y}});
            small = phi(work_, {{start, y}, {exchange, x}});
            const auto upper = top_word(large, f);
            pair = op(Binary::BitXor, upper, top_word(small, f));
        } else {
            const auto swap = lt(left, right);
            large = choose(swap, y, x);
            pair = op(Binary::BitXor, x, y);
            small = op(Binary::BitXor, pair, large);
        }
        const auto high = top_word(large, f);
        const auto low = top_word(small, f);
        const auto major = shl(high, n(1));
        const auto minor = shl(low, n(1));
        if (!words) {
            limit = n(unsigned(2 * f.bias) << shift);
            divert(op(Binary::UnsignedGreaterEqual, major, limit), slow);
            divert(lt(minor, n(1U << shift)), tiny);
            if (f.width() != 32) divert(eq(left, right), slow);
        }
        const auto exponent_high = shr(major, n(shift));
        const auto gap = sub(exponent_high, shr(minor, n(shift)));
        auto distant = block_;
        if (!words) {
            const auto close = new_block();
            branch(lt(n(f.fraction + 2), gap), {done, close});
            enter(close);
            if (f.width() > 32) divert(lt(n(31), gap), slow);
        }
        const auto hidden = bit_at(f.fraction);
        const auto significand = bor(fraction(small, f.fraction), hidden);
        const auto signs = words ? pair : top_word(pair, f);
        const auto minus = op(Binary::SignedLess, signs, n(0));
        ValueId term;
        if (words) {
            const auto start = block_;
            const auto negative = new_block();
            const auto ready = new_block();
            branch(minus, {negative, ready});
            enter(negative);
            const auto negated = sub(c(0), significand);
            branch({}, {ready});
            enter(ready);
            term = phi(work_, {{start, significand}, {negative, negated}});
        } else {
            term = choose(minus, sub(c(0), significand), significand);
        }
        const auto fraction_bits = resize(count_, term);
        ValueId upper, tail;
        const auto align_near = [&] {
            const auto complement = sub(n(31), gap);
            if (f.width() == 64 && subtarget_.integer_register_bits() == 32) {
                // A gap smaller than a limb has an exact residue, even
                // at zero where two left shifts discard the entire word.
                const auto head_word = top_word(term, f);
                const auto hi = op(Binary::ShiftRightArithmetic, head_word, gap);
                const auto lo = shr(fraction_bits, gap);
                const auto left_shifted = shl(head_word, n(1));
                const auto merged = bor(lo, shl(left_shifted, complement));
                const auto aligned = align(work_, hi, 32);
                upper = bor(aligned, resize(work_, merged));
            } else {
                upper = op(Binary::ShiftRightArithmetic, term, resize(work_, gap));
            }
            const auto top = shl(fraction_bits, n(1));
            tail = shl(top, complement);
        };
        if (words) {
            const auto near = new_block();
            const auto far = new_block();
            const auto aligned = new_block();
            branch(unlikely(lt(n(31), gap)), {far, near});
            enter(near);
            align_near();
            branch({}, {aligned});
            enter(far);
            distant = block_;
            const auto within = new_block();
            branch(lt(n(f.fraction + 2), gap), {done, within});
            enter(within);
            // At gaps 32 through 54 the sign fills the upper word.
            // Shift the former high word into the lower one. Keep the
            // next word and a sticky bit for anything below it.
            const auto rest = sub(gap, n(32));
            const auto complement = sub(n(31), rest);
            const auto head_word = top_word(term, f);
            const auto sign = op(Binary::ShiftRightArithmetic, head_word, n(31));
            const auto lo = op(Binary::ShiftRightArithmetic, head_word, rest);
            const auto extended = align(work_, sign, 32);
            const auto far_upper = bor(extended, resize(work_, lo));
            const auto bottom = shl(shl(fraction_bits, n(1)), complement);
            const auto sticky = resize(count_, ne(bottom, n(0)));
            const auto leading = shl(shl(head_word, n(1)), complement);
            const auto guard = bor(leading, shr(fraction_bits, rest));
            const auto far_tail = bor(guard, sticky);
            branch({}, {aligned});
            enter(aligned);
            upper = phi(work_, {{near, upper}, {within, far_upper}});
            tail = phi(count_, {{near, tail}, {within, far_tail}});
        } else {
            align_near();
        }
        const auto truncated = add(large, upper);
        const auto different = op(Binary::BitXor, top_word(truncated, f), high);
        const auto regular = block_;
        const auto normalize = new_block();
        const auto finish = new_block();
        const auto unit = n(1U << (f.fraction + 32 - f.width()));
        branch(lt(different, unit), {finish, normalize});
        enter(normalize);
        const auto carry = new_block();
        const auto cancel = new_block();
        const auto part = fraction(truncated, f.fraction);
        branch(minus, {cancel, carry});

        enter(carry);
        // The two fractions can carry again. Average the sum with
        // the encoding of the next power, rounding down. The latter
        // has no low bits, so shifting both halves first is exact.
        const auto base = shr(large, n(f.fraction));
        const auto next = add(base, c(1));
        const auto half = shl(next, n(f.fraction - 1));
        const auto smaller = add(half, shr(truncated, n(1)));
        const auto bottom = resize(count_, part);
        const auto guard = shl(bottom, n(31));
        auto rest = bor(guard, shr(tail, n(1)));
        if (words) rest = bor(rest, band(tail, n(1)));
        branch({}, {finish});

        enter(cancel);
        // Only the first shift can bring in a nonzero bit. Deeper
        // cancellation requires a gap of zero or one. The operands
        // are normal, so a zero here is an exact cancellation.
        const auto zero = c(0);
        const auto digit = resize(work_, shr(tail, n(31)));
        const auto twice = shl(part, n(1));
        const auto initial = bor(twice, digit);
        const auto test = new_block();
        branch(unlikely(eq(initial, zero)), {done, test});
        enter(test);
        // Leave enough room for every possible shift. Near underflow
        // use the general path with full subnormal and flush handling.
        const auto prefix = sub(truncated, part);
        if (!words) {
            const auto field_word = top_word(prefix, f);
            const auto field = band(field_word, n(unsigned(2 * f.bias + 1) << (shift - 1)));
            divert(lt(field, n((f.fraction + 1) << (shift - 1))), slow);
        }
        const auto shifted = shl(tail, n(1));
        const auto base_field = sub(prefix, hidden);
        ValueId raised;
        if (f.width() == 32 && subtarget_.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32)) {
            const auto zeros = clz(initial);
            const auto extra = sub(zeros, n(31 - f.fraction));
            const auto correction = shl(extra, n(f.fraction));
            const auto field = sub(base_field, correction);
            raised = add(field, shl(initial, extra));
        } else {
            const auto check = new_block();
            const auto lift = new_block();
            const auto normalized = new_block();
            const auto start = block_;
            branch({}, {check});
            enter(check);
            const auto mantissa = phi(work_, {{start, initial}});
            const auto exponent = phi(work_, {{start, base_field}});
            branch(unlikely(lt(mantissa, hidden)), {lift, normalized});
            enter(lift);
            const auto larger = shl(mantissa, n(1));
            const auto lower = sub(exponent, hidden);
            function_.values[mantissa.value].incoming.push_back({lift, larger});
            function_.values[exponent.value].incoming.push_back({lift, lower});
            branch({}, {check});
            enter(normalized);
            raised = add(mantissa, exponent);
        }
        const auto raise = block_;
        branch({}, {finish});

        enter(finish);
        const auto bits = phi(work_, {{regular, truncated}, {carry, smaller}, {raise, raised}});
        const auto residue = phi(count_, {{regular, tail}, {carry, rest}, {raise, shifted}});
        ValueId result;
        if (f.bits <= 64 && subtarget_.target().select_pair_arithmetic) {
            result = round_words(bits, residue, c(0));
        } else {
            const auto bottom_word = resize(count_, bits);
            const auto odd = band(bottom_word, n(1));
            const auto tie = eq(residue, n(1U << 31));
            const auto up = choose(tie, odd, shr(residue, n(31)));
            result = add(bits, resize(work_, up));
        }
        branch({}, {done});

        // The smaller operand is often exactly zero. A second zero
        // retains a minus sign only when both inputs were negative.
        enter(tiny);
        auto a = large, b = small;
        if (words) {
            const auto exchange = lt(left, right);
            a = choose(exchange, y, x);
            b = choose(exchange, x, y);
            const auto head = top_word(a, f);
            divert(op(Binary::UnsignedGreaterEqual, shl(head, n(1)), limit), slow);
        }
        const auto minor_bits = fraction(b, f.logical_bits() - 1);
        divert(ne(minor_bits, c(0)), slow);
        const auto major_bits = fraction(a, f.logical_bits() - 1);
        auto other = a;
        if (environment_.flush_denormal_results) {
            auto mag = major;
            if (words) {
                const auto head = top_word(a, f);
                mag = shl(head, n(1));
            }
            const auto subnormal = lt(mag, n(1U << shift));
            other = choose(subnormal, band(a, c(f.sign())), a);
        }
        const auto both = band(a, b);
        const auto unchanged = choose(eq(major_bits, c(0)), both, other);
        const auto early = block_;
        branch({}, {done});
        enter(done);
        return phi(work_, {{early, unchanged}, {distant, large}, {cancel, zero}, {finish, result}});
    }

    ValueId normal_compare(Binary operation, ValueId x, ValueId y, Format f, BlockId slow) {
        const auto a = top_word(x, f);
        const auto b = top_word(y, f);
        const auto left = shl(a, n(1));
        const auto right = shl(b, n(1));
        // Equal leading magnitudes include opposite signed zeros. Only
        // this case needs the lower limbs of a wide operand.
        divert(eq(left, right), slow);
        if (operation == Binary::Equal || operation == Binary::NotEqual)
            return literal(bool_, operation == Binary::NotEqual);
        if (!options_.finite_math_only) {
            const auto limit = n(unsigned(2 * f.bias + 1) << (f.fraction + 33 - f.width()));
            divert(op(Binary::UnsignedGreaterEqual, left, limit), slow);
            divert(op(Binary::UnsignedGreaterEqual, right, limit), slow);
        }
        const bool reverse = operation == Binary::SignedGreater || operation == Binary::SignedGreaterEqual;
        const auto ordered = op(Binary::SignedLess, reverse ? b : a, reverse ? a : b);
        const auto both = band(a, b);
        const auto negative = shr(both, n(31));
        const auto result = op(Binary::BitXor, resize(count_, ordered), negative);
        return resize(bool_, result);
    }

    // An exact zero is common in sparse products. Only the other
    // exponent can invalidate it.
    ValueId shared_product(ValueId x, ValueId y, Format f, BlockId slow) {
        const auto first = new_block();
        const auto second = new_block();
        const auto done = new_block();
        const auto checked = [&](ValueId raw, BlockId other) {
            const auto shift = f.fraction + 33 - f.width();
            const auto top = top_word(raw, f);
            const auto mag = shl(top, n(1));
            const auto diff = sub(mag, n(1U << shift));
            const auto limit = n(unsigned(2 * f.bias) << shift);
            divert(op(Binary::UnsignedGreaterEqual, diff, limit), other);
            return shr(mag, n(shift));
        };
        ValueId value;
        const bool words = f.bits <= 64 && subtarget_.target().select_pair_arithmetic && !halfwords_;
        if (words) {
            // The middle quarter of the exponent range leaves room for
            // both normalization and rounding. Check both factors with
            // one test. Other normal exponents rejoin the same product.
            const auto common = new_block();
            const auto check = new_block();
            const auto a = top_word(x, f), b = top_word(y, f);
            const auto start = n(0x30000000);
            const auto ax = sub(a, start);
            const auto combined = bor(ax, sub(b, start));
            const auto outside = band(combined, n(0x60000000));
            branch(unlikely(ne(outside, n(0))), {check, common});
            enter(check);
            // A zero in either factor makes the XOR supply both
            // the sign and the full magnitude of the other operand.
            const auto other = new_block();
            const auto left = shl(x, n(1));
            branch(unlikely(ne(left, c(0))), {other, first});
            enter(other);
            const auto right = shl(y, n(1));
            branch(unlikely(ne(right, c(0))), {second, first});
            enter(second);
            const auto ex = checked(x, slow);
            const auto ey = checked(y, slow);
            const auto total = add(ex, ey);
            const auto base = sub(total, n(f.bias + 1));
            divert(op(Binary::UnsignedGreaterEqual, base, n(2 * f.bias - 1)), slow);
            branch({}, {common});
            enter(common);
            // With the exponent sum in range, add the signs as its
            // next bit. Packing drops the carry of two negative signs.
            const auto shift = n(f.fraction + 32 - f.width());
            const auto first_field = shr(a, shift);
            const auto fields = add(first_field, shr(b, shift));
            const auto prefix = sub(fields, n(f.bias + 1));
            value = f.bits == 32 ? single_product(x, y, shl(prefix, shift), f)
                                 : word_product(x, y, prefix, f);
        } else {
            const auto ex = checked(x, first);
            const auto ey = checked(y, second);
            value = normal_product(x, y, ex, ey, f, slow);
        }
        const auto normal = block_;
        branch({}, {done});

        enter(first);
        ValueId signs;
        if (words) {
            signs = op(Binary::BitXor, x, y);
        } else {
            const auto left = fraction(x, f.logical_bits() - 1);
            divert(ne(left, c(0)), slow);
        }
        if (!options_.finite_math_only) {
            const auto high = top_word(words ? signs : y, f);
            const auto limit = n(unsigned(2 * f.bias + 1) << (f.fraction + 33 - f.width()));
            divert(op(Binary::UnsignedGreaterEqual, shl(high, n(1)), limit), slow);
        }
        if (!words) {
            const auto zero = new_block();
            branch({}, {zero});
            enter(second);
            const auto right = fraction(y, f.logical_bits() - 1);
            branch(unlikely(ne(right, c(0))), {slow, zero});
            enter(zero);
            signs = op(Binary::BitXor, x, y);
        }
        const auto from_zero = block_;
        const auto sign = band(signs, c(f.sign()));
        branch({}, {done});
        enter(done);
        return phi(work_, {{normal, value}, {from_zero, sign}});
    }

    ValueId shared_binary(const ManagedValue& v, Format f) {
        const auto x = raw(v.operands[0], f);
        const auto y = raw(v.operands[1], f);
        const auto slow = new_block();
        const auto done = new_block();
        ValueId result;
        if (is_comparison(v.binary)) {
            result = normal_compare(v.binary, x, y, f, slow);
        } else if (v.binary == Binary::Multiply) {
            result = shared_product(x, y, f, slow);
        } else {
            const auto right = v.binary == Binary::Subtract ? op(Binary::BitXor, y, c(f.sign())) : y;
            result = normal_sum(x, right, f, slow);
        }
        const auto ordinary = block_;
        branch({}, {done});
        enter(slow);
        const auto a = decode(v.operands[0], f);
        const auto b = decode(v.operands[1], f);
        const auto special = is_comparison(v.binary) ? compare(v.binary, a, b) : arithmetic(v, a, b, f);
        const auto last = block_;
        branch({}, {done});
        enter(done);
        return phi(type(result), {{ordinary, result}, {last, special}});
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

    std::optional<ValueId> scaled_integer(ValueId a, ValueId b, Format f) {
        const auto& source = facts_[a.value];
        if (!source.integer) return {};
        const auto input = *source.integer;
        const auto scale = integer_scale(hir::type_bits(module_, type(input)), function_.values[b.value]);
        if (!scale) return {};
        const auto value = cast(source.signed_input ? Cast::SignExtend : Cast::ZeroExtend, count_, input);
        const auto product = mul(value, n(scale->factor));
        const auto result = from_integer(product, source.signed_input, f, scale->shift, scale->precision);
        // Flip the sign last to preserve negative zero.
        return scale->negative ? op(Binary::BitXor, result, c(f.sign())) : result;
    }

    ValueId from_integer(ValueId input, bool signed_input, Format f, int scale = 0, unsigned precision = 0) {
        const auto bits = hir::type_bits(module_, type(input));
        const auto width = std::max(32U, bits);
        const auto t = integer(width);
        const auto x = bits == width ? resize(t, input)
            : cast(signed_input ? Cast::SignExtend : Cast::ZeroExtend, t, input);
        const auto zero = literal(t, 0);
        const auto negative = signed_input ? op(Binary::SignedLess, x, zero) : literal(bool_, 0);
        const auto mag = signed_input ? choose(negative, sub(zero, x), x) : x;
        std::optional<ValueId> shifted;
        const auto leading = clz(mag, &shifted);
        const auto top = shifted ? *shifted : shl(mag, leading);
        const auto field = sub(n(f.bias + int(width) - 2 + scale), leading);
        ValueId result;
        if ((precision ? precision : bits) - unsigned(signed_input) <= f.fraction + 1) {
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
        // Truncation only needs as many leading bits as the result
        // can hold. Discard the trailing limbs before a variable shift.
        const auto bits = hir::type_bits(module_, to);
        if ((fast_routine() || (f.bits == 64 && halfwords_)) && std::max(32U, bits) <= f.fraction + 1 && !f.extended()) {
            const auto width = std::max(bits, 32U);
            const auto t = integer(width);
            const auto field = exponent_field(a.magnitude, f);
            const auto leading = shr(a.raw, n(f.fraction + 1 - width));
            const auto hidden = literal(t, shift_left({1}, width - 1));
            const auto sig = bor(resize(t, leading), hidden);
            const auto count = sub(n(f.bias + int(width) - 1), field);
            const auto distance = band(count, n(width - 1));
            auto value = shr(sig, distance);
            const auto zero = literal(t, 0);
            if (signed_result) {
                const auto negative = ne(a.sign, c(0));
                value = choose(negative, sub(zero, value), value);
            }
            const auto result = choose(lt(count, n(width)), value, zero);
            return resize(to, result);
        }
        const auto width = std::max(f.width(), bits);
        const auto t = integer(width);
        const auto field = exponent_field(a.magnitude, f);
        const auto tail = fraction(a.raw, f.fraction);
        const auto significand = bor(tail, bit_at(f.fraction));
        const auto aligned = align(t, significand, width - 1 - f.fraction);
        if (halfwords_ && f.bits == 32 && bits == 64) {
            const auto head = block_, shift = new_block(), done = new_block();
            const auto zero = literal(t, 0);
            branch(lt(field, n(f.bias)), {done, shift});
            enter(shift);
            const auto part = shr(aligned, sub(n(int(width) + f.bias - 1), field));
            if (!signed_result) {
                branch({}, {done});
                enter(done);
                return resize(to, phi(t, {{head, zero}, {shift, part}}));
            }
            const auto negate = new_block();
            branch(eq(a.sign, c(0)), {done, negate});
            enter(negate);
            const auto negative = sub(zero, part);
            branch({}, {done});
            enter(done);
            return resize(to, phi(t, {{head, zero}, {shift, part}, {negate, negative}}));
        }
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

    ValueId normal_conversion(const Number& a, Format to) {
        const auto from = a.format;
        const auto field = exponent_field(a.magnitude, from);
        const bool widen = from.fraction < to.fraction;
        const auto delta = std::abs(to.bias - from.bias);
        const auto first = n(widen ? 1 : delta + 1);
        const auto limit = n(2 * std::min(from.bias, to.bias));
        const auto slow = new_block();
        const auto done = new_block();
        divert(op(Binary::UnsignedGreaterEqual, sub(field, first), limit), slow);
        const auto dest = storage(to);
        ValueId normal;
        if (widen) {
            // Shift the entire magnitude and adjust its exponent in
            // place. Every ordinary input is exactly representable.
            const auto mag = align(dest, a.magnitude, to.fraction - from.fraction);
            const auto sign = align(dest, a.sign, to.width() - from.width());
            const auto bias = align(dest, n(delta), to.fraction);
            normal = bor(sign, add(mag, bias));
        } else {
            // A carry out of the retained fraction increments the new
            // exponent, including a carry into infinity.
            const auto drop = from.fraction - to.fraction;
            const auto truncated = shr(a.magnitude, n(drop));
            const auto odd = band(truncated, c(1));
            const auto tail = fraction(a.raw, drop);
            const auto threshold = sub(bit_at(drop - 1), odd);
            const auto up = resize(dest, lt(threshold, tail));
            const auto bias = align(dest, n(delta), to.fraction);
            const auto mag = sub(resize(dest, truncated), bias);
            const auto sign = shr(a.sign, n(from.width() - to.width()));
            const auto packed = bor(mag, resize(dest, sign));
            normal = add(packed, up);
        }
        const auto head = block_;
        branch({}, {done});
        enter(slow);
        // Zero needs only the sign transfer, even when narrowing.
        const auto from_zero = new_block();
        const auto other = new_block();
        branch(eq(a.magnitude, c(0)), {from_zero, other});
        enter(from_zero);
        const auto zero = widen ? align(dest, a.sign, to.width() - from.width())
                                : resize(dest, shr(a.sign, n(from.width() - to.width())));
        branch({}, {done});
        enter(other);
        const auto special = convert(a, to);
        const auto last = block_;
        branch({}, {done});
        enter(done);
        return phi(dest, {{head, normal}, {from_zero, zero}, {last, special}});
    }

    // Widen a single word exactly. The low 3 bits go to the bottom
    // limb, the sign and the adjustment of the bias stay in the top
    // limb. For a subnormal move the hidden bit up one step at a time.
    ValueId widen_single(const Number& a, Format to) {
        const auto from = a.format;
        const auto step = n(1U << (to.fraction - 32));
        const auto prefix = bor(a.sign, n(unsigned(to.bias - from.bias) << (to.fraction - 32)));
        const auto zero = c(0);
        const auto regular = block_;
        const auto loop = new_block(), lift = new_block(), done = new_block();
        const auto special = new_block();
        const auto inf = c(from.infinity());
        const auto predecessor = sub(a.magnitude, c(1));
        const auto finite = lt(predecessor, sub(inf, c(1)));
        branch(finite, {loop, special});
        enter(special);
        const auto is_zero = eq(a.magnitude, zero);
        const auto high = choose(is_zero, a.sign, bor(a.sign, n(0x7ff00000)));
        const auto nan = floating::nan(ieee_format(to), encoding_).bits;
        const auto payload = lt(inf, a.magnitude);
        const auto selected = choose(payload, n(static_cast<unsigned>(nan.low >> 32)), high);
        branch({}, {done});

        enter(loop);
        const auto value = phi(count_, {{regular, a.magnitude}});
        const auto bias = phi(count_, {{regular, prefix}});
        branch(unlikely(lt(value, bit_at(from.fraction))), {lift, done});
        enter(lift);
        const auto next = shl(value, n(1));
        const auto reduced = sub(bias, step);
        function_.values[value.value].incoming.push_back({lift, next});
        function_.values[bias.value].incoming.push_back({lift, reduced});
        branch({}, {loop});

        enter(done);
        const auto bits = phi(count_, {{special, zero}, {loop, value}});
        const auto head = phi(count_, {{special, selected}, {loop, bias}});
        const auto upper = add(head, shr(bits, n(3)));
        const auto top = align(word_, upper, 32);
        return bor(top, resize(word_, shl(bits, n(29))));
    }

    ValueId convert(const Number& a, Format to) {
        const auto from = a.format;
        if (from.bits == to.bits) return encode(a.raw, to);
        if (halfwords_ && from.bits == 32 && to.bits == 64 && default_only(to))
            return widen_single(a, to);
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
        if (v.kind == ValueKind::Binary && !from->extended() &&
            (is_comparison(v.binary) || v.binary == Binary::Add || v.binary == Binary::Subtract ||
             v.binary == Binary::Multiply) && fast_routine())
            return shared_binary(v, *from);
        if (v.kind == ValueKind::Binary && v.binary == Binary::Multiply && from->bits == 32 &&
            options_.optimize_for == OptimizationGoal::Speed && resolved_bool(options_, "f.share-operations")) {
            if (const auto scaled = scaled_integer(input, v.operands[1], *from)) return scaled;
            if (const auto scaled = scaled_integer(v.operands[1], input, *from)) return scaled;
        }
        const auto a = decode(input, *from);
        if (v.kind == ValueKind::Cast) {
            if (v.cast == Cast::FloatToSignedInteger || v.cast == Cast::FloatToUnsignedInteger)
                return to_integer(a, v.type, v.cast == Cast::FloatToSignedInteger);
            if (to && !from->extended() && !to->extended() && from->bits != to->bits && fast_routine())
                return normal_conversion(a, *to);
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
        const auto b = input == v.operands[1] ? a : decode(v.operands[1], *from);
        if (v.kind == ValueKind::Binary) {
            if (v.binary >= Binary::Equal) return compare(v.binary, a, b);
            return encode(arithmetic(v, a, b, *from), *from);
        }
        if (v.kind == ValueKind::Intrinsic &&
            (v.intrinsic == IntrinsicOperation::Fmin || v.intrinsic == IntrinsicOperation::Fmax)) {
            auto keep = compare(v.intrinsic == IntrinsicOperation::Fmin
                ? Binary::SignedLessEqual : Binary::SignedGreaterEqual, a, b, true);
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
    SoftwareFloatExpansion mode_;
    const Subtarget& subtarget_;
    const bool halfwords_{prefer_small_arithmetic(subtarget_)};
    const CompilerOptions& options_;
    const floating::Environment& environment_;
    floating::NanEncoding encoding_;
    std::optional<hir::FunctionId> addition_, rounding_;
    std::vector<Facts> facts_;
    hir::TypeId wide_, word_, count_, bool_, work_;
    SourceLocation location_;
    std::optional<InlineSiteId> site_;
    BlockId block_;
    EffectId effect_;
};

} // namespace

void combine_arithmetic(ManagedModule& module, const hir::Module& hir, const SharedArithmetic& group,
                        const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics) {
    const auto mode = cpu.target().software_float_expansion(cpu, true);
    const auto expand = [&](std::size_t index) {
        return Expansion(module.functions[index], hir, mode, cpu, options);
    };
    if (group.add && group.subtract)
        expand(*group.subtract).share_with(module.functions[*group.add].source, {}, diagnostics);
    if (group.pack) {
        const auto f = *format(hir, module.functions[*group.multiply].result_type);
        expand(*group.pack).rounding_body(f);
        const auto pack = module.functions[*group.pack].source;
        for (const auto index : {group.multiply, group.divide, group.add ? group.add : group.subtract})
            if (index) expand(*index).share_with({}, pack, diagnostics);
    }
}

std::size_t software_float_instructions(const ManagedFunction& function, const hir::Module& module,
                                        const Subtarget& subtarget, const ManagedValue& v) {
    // Pricing visits every value. Only query the processor's software
    // formats for an operation that actually involves floating point.
    const auto query = subtarget.target().software_float_expansion;
    if (!query || !arithmetic(v)) return 0;
    const auto from = format(module, function.values[v.operands.front().value].type);
    const auto to = format(module, v.type);
    if (!from && !to) return 0;
    const auto mode = query(subtarget, true);
    if ((!from || !software_float_width(mode, from->bits)) &&
        (!to || !software_float_width(mode, to->bits))) return 0;
    // Sizes at -Os, averaged over the targets with 32-bit registers for
    // the first two formats and over those with 64-bit registers for f128.
    const auto pick = [&](std::size_t single, std::size_t twice, std::size_t quad) {
        const auto bits = std::max(from ? from->bits : 0U, to ? to->bits : 0U);
        return bits <= 32 ? single : bits <= 64 ? twice : subtarget.selected_integer_bits() == 64 ? quad : 3 * quad;
    };
    if (v.kind == ValueKind::Binary && prefer_small_arithmetic(subtarget)) {
        switch (v.binary) {
        case Binary::Add: case Binary::Subtract: return pick(190, 345, 270);
        case Binary::Multiply: return pick(235, 490, 290);
        case Binary::SignedDivide: case Binary::UnsignedDivide: return pick(220, 390, 320);
        default: break;
        }
    }
    if (v.kind == ValueKind::Cast) return from && to ? pick(50, 60, 75) : pick(25, 35, 40);
    if (v.kind == ValueKind::Intrinsic)
        return v.intrinsic == IntrinsicOperation::Sqrt ? pick(150, 300, 400)
            : v.intrinsic == IntrinsicOperation::Fmin || v.intrinsic == IntrinsicOperation::Fmax ? pick(30, 45, 60)
            : pick(1, 2, 2);
    if (v.kind != ValueKind::Binary) return pick(1, 2, 2);
    switch (v.binary) {
    case Binary::Add: case Binary::Subtract: return pick(115, 220, 270);
    case Binary::Multiply: return pick(115, 230, 290);
    case Binary::SignedDivide: case Binary::UnsignedDivide: return pick(140, 265, 320);
    default: return pick(20, 35, 50);
    }
}

bool expand_software_floating(ManagedFunction& function, const hir::Module& module, SoftwareFloatExpansion mode,
                              const Subtarget& subtarget, const CompilerOptions& options, Diagnostics& diagnostics) {
    return Expansion(function, module, mode, subtarget, options).run(options.tree_ccp, diagnostics);
}

} // namespace cross::mir
