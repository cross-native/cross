// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <unordered_map>

namespace cross::mir {
namespace {

using B = BinaryOperation;
using C = CastOperation;
using K = ValueKind;
using detail::integer_bits;

std::uint64_t ones(unsigned bits) { return bits ? UINT64_MAX >> (64 - bits) : 0; }

std::optional<std::uint64_t> constant(const ManagedFunction& function, ValueId id) {
    const auto& value = function.values[id.value];
    if (value.kind != K::ConstantInteger || value.integer_high || value.rare->patch_sink) return std::nullopt;
    return value.integer;
}

// Appends the operations that replace ROOT to its block's new list of values.
class Emitter {
public:
    Emitter(ManagedFunction& function, const hir::Module& module, std::vector<ValueId>& to, ValueId root)
        : function_(function), module_(module), to_(to), location_(function.values[root.value].location),
          inline_site_(function.values[root.value].inline_site),
          moved_(function.values[root.value].moved_expression) {}

    hir::TypeId unsigned_type(unsigned bits) const {
        return *module_.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16
                                : bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
    }

    unsigned bits(ValueId id) const { return integer_bits(module_, function_.values[id.value].type); }

    // The low bits, zero-extended to a wider type.
    ValueId convert(ValueId value, hir::TypeId type) {
        if (function_.values[value.value].type == type) return value;
        const auto before = bits(value), after = integer_bits(module_, type);
        return append(make_cast(function_, module_, type, after < before ? C::Truncate
                                : after > before ? C::ZeroExtend : C::Reinterpret, value));
    }
    ValueId convert(ValueId value, unsigned bits) { return convert(value, unsigned_type(bits)); }

    ValueId binary(B operation, ValueId value, std::uint64_t number) {
        const auto type = function_.values[value.value].type;
        ManagedValue operand;
        operand.type = type;
        operand.integer = number;
        ManagedValue result;
        result.kind = K::Binary;
        result.type = type;
        result.binary = operation;
        result.operands = {value, append(std::move(operand))};
        return append(std::move(result));
    }

    // The bits of VALUE under NUMBER; the low word of a doubleword is a conversion.
    ValueId mask(ValueId value, std::uint64_t number) {
        if (bits(value) == 64 && number == ones(32)) return convert(convert(value, 32), 64);
        return binary(B::BitAnd, value, number);
    }

    ValueId byte_swap(ValueId value) {
        ManagedValue result;
        result.kind = K::Intrinsic;
        result.intrinsic = IntrinsicOperation::Bswap;
        result.type = function_.values[value.value].type;
        result.operands = {value};
        return append(std::move(result));
    }

private:
    ValueId append(ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
        value.location = location_;
        value.inline_site = inline_site_;
        value.moved_expression = moved_;
        function_.values.push_back(std::move(value));
        to_.push_back(function_.values.back().id);
        return to_.back();
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    std::vector<ValueId>& to_;
    SourceLocation location_;
    std::optional<InlineSiteId> inline_site_;
    bool moved_;
};

// Replaces the values that MATCH plans for, the later ones of a block first,
// so that the larger expressions win, by what EMIT forms.
template <typename Plan, typename Match, typename Emit>
bool replace_values(ManagedFunction& function, const hir::Module& module, const Match& match, const Emit& emit) {
    ValueReplacements replacements;
    for (auto& block : function.blocks) {
        std::vector<std::pair<ValueId, Plan>> plans;
        for (auto i = block.values.size(); i-- > 0;)
            if (auto plan = match(block.values[i])) plans.emplace_back(block.values[i], *plan);
        if (plans.empty()) continue;
        std::vector<ValueId> values;
        values.reserve(block.values.size() + 6 * plans.size());
        for (const auto id : block.values) {
            if (!plans.empty() && plans.back().first == id) {
                Emitter to(function, module, values, id);
                replacements.add(id, to.convert(emit(to, plans.back().second), function.values[id.value].type));
                plans.pop_back();
            }
            values.push_back(id);
        }
        block.values = std::move(values);
    }
    if (replacements.empty()) return false;
    replacements.apply(function);
    return true;
}

// The bytes of an integer from the lowest up, each as one of SOURCE's bytes,
// counted from 1, as zero, or as unknown.
struct Bytes {
    static constexpr std::uint8_t unknown = 0xff;
    ValueId source;
    unsigned count{};
    std::array<std::uint8_t, 8> from{};
};

// Shifts, byte masks, and joins that only move the bytes of one integer
// become a byte swap, a rotation or shift, and a mask, or fewer of them, where
// the target prices these below the operations that go away. Lineage: GCC's
// bswap pass, which likewise follows each byte, and LLVM's matchBSwapOrBitReverse.
class ByteMoves {
public:
    ByteMoves(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget)
        : function_(function), module_(module), subtarget_(subtarget), inside_(function.values.size()) {}

    bool run() {
        return replace_values<Plan>(function_, module_, [&](ValueId id) { return match(id); },
                                    [&](Emitter& to, const Plan& plan) { return emit(to, plan); });
    }

private:
    // The source's bytes from DROPPED up, swapped, moved by COUNT bytes, and
    // masked; a source narrower than the result keeps its own width until
    // the move.
    struct Plan {
        enum class Move { None, Left, Right, Rotate };
        ValueId source;
        unsigned width{};
        unsigned dropped{};
        unsigned bits{};
        bool swap{};
        Move move{};
        unsigned count{};
        std::uint64_t mask{};
        unsigned cost{};
    };

    static bool joins(const ManagedValue& value) {
        return value.kind == K::Binary &&
               (value.binary == B::BitOr || value.binary == B::BitXor || value.binary == B::Add);
    }

    // A join, or what narrows one.
    bool root(const ManagedValue& value) const {
        const auto* at = &value;
        for (unsigned i = 0; i < 3 && !joins(*at); ++i) {
            const bool narrows = at->kind == K::Cast ? at->cast == C::Truncate
                : at->kind == K::Binary && at->binary == B::BitAnd && constant(function_, at->operands[1]);
            if (!narrows || at->rare->patch_sink) return false;
            at = &function_.values[at->operands.front().value];
        }
        return joins(*at) && std::ranges::none_of(at->operands, [&](ValueId id) {
            const auto kind = function_.values[id.value].kind;
            return kind != K::Binary && kind != K::Cast && kind != K::Intrinsic;
        });
    }

    std::optional<Bytes> trace(ValueId id) {
        const auto& value = function_.values[id.value];
        const auto count = integer_bits(module_, value.type) / 8;
        if (!count) return std::nullopt;
        if (budget_) {
            --budget_;
            if (auto moved = operation(value, count)) return moved;
        }
        Bytes whole{id, count};
        for (unsigned i = 0; i < count; ++i) whole.from[i] = static_cast<std::uint8_t>(i + 1);
        return whole;
    }

    // The bytes that a value moves, or none where it computes others.
    std::optional<Bytes> operation(const ManagedValue& value, unsigned count) {
        if (value.rare->patch_sink || value.operands.empty()) return std::nullopt;
        if (value.kind == K::Intrinsic && value.intrinsic == IntrinsicOperation::Bswap) {
            auto x = trace(value.operands.front());
            if (x) std::reverse(x->from.begin(), x->from.begin() + count);
            return x;
        }
        if (value.kind == K::Cast) {
            if (value.cast != C::ZeroExtend && value.cast != C::SignExtend && value.cast != C::Truncate &&
                value.cast != C::Reinterpret) return std::nullopt;
            auto x = trace(value.operands.front());
            if (!x) return std::nullopt;
            const auto fill = value.cast == C::SignExtend && x->from[x->count - 1] ? Bytes::unknown : std::uint8_t{};
            for (auto i = std::min(count, x->count); i < 8; ++i) x->from[i] = i < count ? fill : std::uint8_t{};
            x->count = count;
            return x;
        }
        if (value.kind != K::Binary) return std::nullopt;
        if (joins(value)) {
            auto x = trace(value.operands[0]);
            const auto y = x ? trace(value.operands[1]) : std::nullopt;
            if (!y || x->source != y->source) return std::nullopt;
            for (unsigned i = 0; i < count; ++i) {
                if (x->from[i] && y->from[i] &&
                    (value.binary != B::BitOr || x->from[i] != y->from[i])) return std::nullopt;
                x->from[i] |= y->from[i];
            }
            return x;
        }
        const auto number = constant(function_, value.operands[1]);
        if (!number) return std::nullopt;
        if (value.binary == B::BitAnd) {
            for (unsigned i = 0; i < count; ++i)
                if (const auto byte = *number >> (8 * i) & 0xff; byte && byte != 0xff) return std::nullopt;
            auto x = trace(value.operands.front());
            if (!x) return std::nullopt;
            for (unsigned i = 0; i < count; ++i)
                if (!(*number >> (8 * i) & 0xff)) x->from[i] = 0;
            return x;
        }
        const bool left = value.binary == B::ShiftLeft || value.binary == B::RotateLeft;
        const bool turns = value.binary == B::RotateLeft || value.binary == B::RotateRight;
        if (!left && !turns && value.binary != B::ShiftRightLogical && value.binary != B::ShiftRightArithmetic)
            return std::nullopt;
        if (*number % 8 || (!turns && *number >= 8 * count)) return std::nullopt;
        const auto by = static_cast<unsigned>(*number / 8 % count);
        const auto x = trace(value.operands.front());
        if (!x) return std::nullopt;
        auto moved = *x;
        const auto fill = value.binary == B::ShiftRightArithmetic && x->from[count - 1] ? Bytes::unknown : std::uint8_t{};
        for (unsigned i = 0; i < count; ++i) {
            const auto at = left ? i + by : i + count - by;
            moved.from[at % count] = turns || (left ? at < count : at >= count) ? x->from[i] : fill;
        }
        return moved;
    }

    std::optional<unsigned> swap_cost(unsigned bits) const {
        if (const auto cost = subtarget_.bit_operation_cost(CostedBitOperation::ByteSwap, bits)) return cost;
        if (bits <= subtarget_.integer_register_bits()) return std::nullopt;
        const auto half = swap_cost(bits / 2);
        return half ? std::optional{2 * *half} : std::nullopt;
    }

    // Two shifts and a join at most.
    unsigned rotate_cost(unsigned bits) const {
        unsigned cost = 3;
        for (const auto operation : {CostedBitOperation::RotateLeft, CostedBitOperation::RotateRight})
            if (const auto native = subtarget_.bit_operation_cost(operation, bits)) cost = std::min(cost, *native);
        return cost;
    }

    // The cheapest moves that give BYTES. The halves of an integer wider than
    // a register are apart by now: it can only be swapped, or lose one half.
    std::optional<Plan> cheapest(const Bytes& bytes) const {
        const auto n = bytes.count;
        const auto registers = subtarget_.integer_register_bits() / 8;
        const auto width = integer_bits(module_, function_.values[bytes.source.value].type) / 8;
        const std::span from(bytes.from.data(), n);
        const auto high = std::ranges::max(from);
        if (!high || high == Bytes::unknown) return std::nullopt;
        std::optional<Plan> best;
        const auto consider = [&](const Plan& plan) {
            if (!best || plan.cost < best->cost) best = plan;
        };
        if (width > 1 && width < n) {
            // All of a narrow source in one piece.
            const auto first = std::ranges::find_if(from, [](auto byte) { return byte != 0; });
            const auto start = static_cast<unsigned>(first - from.begin());
            for (const bool swap : {false, true}) {
                bool matches = start + width <= n;
                for (unsigned i = 0; matches && i < n; ++i) {
                    const auto at = i - start;
                    matches = from[i] == (i < start || at >= width ? 0U : swap ? width - at : at + 1);
                }
                const auto swapped = swap ? swap_cost(8 * width) : std::optional{0U};
                if (matches && swapped && (n <= registers || !start))
                    consider({bytes.source, 8 * n, 0, 8 * width, swap, start ? Plan::Move::Left : Plan::Move::None,
                              start, 0, *swapped + 1 + (start != 0)});
            }
        }
        unsigned dropped = 0;
        if (high > n) {
            dropped = 8;
            for (const auto byte : from)
                if (byte) dropped = std::min(dropped, byte - 1U);
            if (high - dropped > n || (width > registers && dropped != registers)) return best;
        }
        for (const bool swap : {false, true}) {
            const auto swapped = swap ? swap_cost(8 * n) : std::optional{0U};
            if (!swapped) continue;
            for (unsigned up = 0; up < (n > registers ? 1 : n); ++up) {
                // What the bytes are after the swap and a rotation left.
                bool matches = true, low_zero = true, high_zero = true;
                unsigned zeros = 0;
                for (unsigned i = 0; matches && i < n; ++i) {
                    const auto at = (i + n - up) % n;
                    matches = !from[i] || from[i] == dropped + (swap ? n - at : at + 1);
                    if (from[i]) (i < up ? low_zero : high_zero) = false;
                    else ++zeros;
                }
                if (!matches || (zeros && n > registers)) continue;
                Plan plan{bytes.source, 8 * n, dropped, 8 * n, swap, Plan::Move::None, 0, 0,
                          *swapped + (dropped != 0) + (width < n)};
                if (up && low_zero) {
                    plan.move = Plan::Move::Left;
                    plan.count = up;
                    zeros -= up;
                    ++plan.cost;
                } else if (up && high_zero) {
                    plan.move = Plan::Move::Right;
                    plan.count = n - up;
                    zeros -= n - up;
                    ++plan.cost;
                } else if (up) {
                    plan.move = Plan::Move::Rotate;
                    plan.count = up;
                    plan.cost += rotate_cost(8 * n);
                }
                if (zeros) {
                    for (unsigned i = 0; i < n; ++i)
                        if (from[i]) plan.mask |= std::uint64_t{0xff} << (8 * i);
                    ++plan.cost;
                }
                consider(plan);
            }
        }
        return best;
    }

    // ROOT and the values that only it reads, above SOURCE.
    std::vector<ValueId> removed(ValueId root, ValueId source) {
        if (!uses_) uses_.emplace(function_);
        std::vector<ValueId> gone{root};
        std::unordered_map<std::uint32_t, std::size_t> read;
        for (std::size_t i = 0; i < gone.size(); ++i) {
            for (const auto operand : function_.values[gone[i].value].operands) {
                const auto kind = function_.values[operand.value].kind;
                if (operand != source && (kind == K::Binary || kind == K::Cast || kind == K::Intrinsic) &&
                    ++read[operand.value] == uses_->uses(operand).size()) gone.push_back(operand);
            }
        }
        return gone;
    }

    std::optional<Plan> match(ValueId id) {
        const auto& value = function_.values[id.value];
        if (inside_[id.value] || !root(value)) return std::nullopt;
        budget_ = 64;
        const auto count = integer_bits(module_, value.type) / 8;
        const auto bytes = count > 1 ? operation(value, count) : std::nullopt;
        const auto plan = bytes ? cheapest(*bytes) : std::nullopt;
        if (!plan) return std::nullopt;
        const auto gone = removed(id, plan->source);
        const auto cost = std::ranges::count_if(gone, [&](ValueId operation) {
            return function_.values[operation.value].kind != K::Cast;
        });
        if (plan->cost >= static_cast<std::size_t>(cost)) return std::nullopt;
        for (const auto part : gone) inside_[part.value] = true;
        return plan;
    }

    static ValueId emit(Emitter& to, const Plan& plan) {
        auto value = plan.source;
        if (plan.dropped)
            value = to.binary(B::ShiftRightLogical, to.convert(value, to.bits(value)), 8 * plan.dropped);
        value = to.convert(value, plan.bits);
        if (plan.swap) value = to.byte_swap(value);
        value = to.convert(value, plan.width);
        if (plan.move != Plan::Move::None)
            value = to.binary(plan.move == Plan::Move::Left ? B::ShiftLeft : plan.move == Plan::Move::Right
                              ? B::ShiftRightLogical : B::RotateLeft, value, 8 * plan.count);
        return plan.mask ? to.mask(value, plan.mask) : value;
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    const Subtarget& subtarget_;
    std::vector<bool> inside_;
    std::optional<UseLists> uses_;
    unsigned budget_{};
};

// The bits of an integer from the lowest up: constants, or bits of SOURCE or
// their complements.
struct Bits {
    static constexpr std::uint8_t zero = 0, one = 1, plain = 2, inverse = plain + 64;
    static bool copies(std::uint8_t bit) { return bit >= plain; }
    static std::uint8_t flipped(std::uint8_t bit) {
        return static_cast<std::uint8_t>(bit < plain ? 1 - bit : bit < inverse ? bit + 64 : bit - 64);
    }
    std::optional<ValueId> source;
    unsigned count{};
    std::array<std::uint8_t, 64> from{};
};

// Masks, constants, shifts and joins that only copy, flip, set or clear bits
// of one integer become one shift, one mask and one constant at most. An
// update of a bit field in place is then an operation on the whole word, and
// a row of them is one. Lineage: LLVM's SimplifyDemandedBits and GCC's
// bit-field merging in store-merging.
class BitForms {
public:
    BitForms(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget)
        : function_(function), module_(module), subtarget_(subtarget), inside_(function.values.size()) {}

    bool run() {
        // An operand from a block that stands later counts as a source.
        for (const auto& block : function_.blocks) for (const auto id : block.values) {
            const auto& value = function_.values[id.value];
            const auto width = bitwise(value) ? bits(id) : 0;
            if (!width || width > subtarget_.integer_register_bits()) continue;
            if (const auto form = operation(value, width); form && cheapest(*form)) forms_.emplace(id.value, *form);
        }
        return !forms_.empty() &&
            replace_values<Plan>(function_, module_, [&](ValueId id) { return match(id); },
                                 [&](Emitter& to, const Plan& plan) { return emit(to, plan); });
    }

private:
    // SOURCE's bits LEFT places up, or down where that is negative, where
    // MASK keeps them in WIDTH bits, then set and flipped.
    struct Plan {
        ValueId source;
        unsigned width{};
        int left{};
        std::uint64_t mask{};
        std::uint64_t set{};
        std::uint64_t flip{};
        unsigned cost{};
    };

    unsigned bits(ValueId id) const { return integer_bits(module_, function_.values[id.value].type); }

    static bool bitwise(const ManagedValue& value) {
        if (value.rare->patch_sink) return false;
        if (value.kind == K::Unary) return value.unary == UnaryOperation::BitNot;
        if (value.kind == K::Cast)
            return value.cast == C::ZeroExtend || value.cast == C::SignExtend || value.cast == C::Truncate ||
                value.cast == C::Reinterpret;
        if (value.kind != K::Binary) return false;
        switch (value.binary) {
        case B::BitAnd: case B::BitOr: case B::BitXor: case B::Add: case B::ShiftLeft:
        case B::ShiftRightLogical: case B::ShiftRightArithmetic: case B::RotateLeft: case B::RotateRight:
            return true;
        default: return false;
        }
    }

    std::optional<Bits> form(ValueId id) const {
        if (const auto known = forms_.find(id.value); known != forms_.end()) return known->second;
        Bits whole{id, bits(id)};
        if (!whole.count) return std::nullopt;
        const auto number = constant(function_, id);
        if (number) whole.source.reset();
        for (unsigned i = 0; i < whole.count; ++i)
            whole.from[i] = static_cast<std::uint8_t>(number ? *number >> i & 1 : Bits::plain + i);
        return whole;
    }

    // The bits of a value, or none if it combines bits of two integers or two of one.
    std::optional<Bits> operation(const ManagedValue& value, unsigned count) const {
        auto x = form(value.operands.front());
        if (!x) return std::nullopt;
        if (value.kind == K::Unary) {
            for (unsigned i = 0; i < count; ++i) x->from[i] = Bits::flipped(x->from[i]);
            return x;
        }
        if (value.kind == K::Cast) {
            const auto fill = value.cast == C::SignExtend ? x->from[x->count - 1] : Bits::zero;
            for (auto i = x->count; i < count; ++i) x->from[i] = fill;
            x->count = count;
            return x;
        }
        const auto y = form(value.operands[1]);
        if (!y) return std::nullopt;
        const auto operation = value.binary;
        if (operation == B::BitAnd || operation == B::BitOr || operation == B::BitXor || operation == B::Add) {
            if (x->source && y->source && *x->source != *y->source) return std::nullopt;
            for (unsigned i = 0; i < count; ++i) {
                const auto a = x->from[i], b = y->from[i];
                auto& bit = x->from[i];
                if (operation == B::Add && a && b) return std::nullopt;
                if (operation == B::BitAnd) {
                    if (!a || !b || a == Bits::flipped(b)) bit = Bits::zero;
                    else if (a == Bits::one) bit = b;
                    else if (b != Bits::one && a != b) return std::nullopt;
                } else if (operation == B::BitXor) {
                    if (b < Bits::plain) bit = b ? Bits::flipped(a) : a;
                    else if (a < Bits::plain) bit = a ? Bits::flipped(b) : b;
                    else if (a == b) bit = Bits::zero;
                    else if (a == Bits::flipped(b)) bit = Bits::one;
                    else return std::nullopt;
                } else {
                    if (a == Bits::one || b == Bits::one || (a && a == Bits::flipped(b))) bit = Bits::one;
                    else if (!a) bit = b;
                    else if (b && a != b) return std::nullopt;
                }
            }
            if (!x->source) x->source = y->source;
            return x;
        }
        const auto number = constant(function_, value.operands[1]);
        const bool turns = operation == B::RotateLeft || operation == B::RotateRight;
        if (!number || (!turns && *number >= count)) return std::nullopt;
        const bool left = operation == B::ShiftLeft || operation == B::RotateLeft;
        const auto by = static_cast<unsigned>(*number % count);
        const auto fill = operation == B::ShiftRightArithmetic ? x->from[count - 1] : Bits::zero;
        auto moved = *x;
        for (unsigned i = 0; i < count; ++i) {
            const auto at = left ? i + by : i + count - by;
            moved.from[at % count] = turns || (left ? at < count : at >= count) ? x->from[i] : fill;
        }
        return moved;
    }

    unsigned masking(unsigned width, int left, std::uint64_t mask) const {
        const auto query = subtarget_.target().cost_model.shifted_mask;
        return query ? query(subtarget_, width, left, mask) : (left != 0) + (mask != ones(width));
    }
    // An immediate that sets or flips bits, or a constant in a register.
    unsigned constant_operation(unsigned width, std::uint64_t number) const {
        return number ? std::max(1U, subtarget_.integer_constant_materialization_cost({width, number, 0, false})) : 0;
    }

    std::optional<Plan> cheapest(const Bits& form) const {
        if (!form.source) return std::nullopt;
        Plan plan{*form.source, form.count};
        std::optional<int> left;
        std::uint64_t copied = 0;
        for (unsigned i = 0; i < form.count; ++i) {
            const auto bit = form.from[i];
            const auto at = std::uint64_t{1} << i;
            if (!Bits::copies(bit)) {
                if (bit == Bits::one) plan.set |= at;
                continue;
            }
            const auto from = static_cast<int>(i) - (bit - (bit < Bits::inverse ? Bits::plain : Bits::inverse));
            if (left && *left != from) return std::nullopt;
            left = from;
            copied |= at;
            if (bit >= Bits::inverse) plan.flip |= at;
        }
        if (!left) return std::nullopt;
        plan.left = *left;
        const auto width = bits(plan.source);
        const auto all = ones(form.count);
        const auto reach = (plan.left >= 0 ? ones(width) << plan.left : ones(width) >> -plan.left) & all;
        // Bits that are set need no clearing first if all the others stay.
        const bool clears = reach & ~(copied | plan.set);
        plan.mask = clears ? copied : all;
        if (plan.flip && (clears || !(plan.set & reach))) {
            plan.flip |= plan.set;
            plan.set = 0;
        }
        plan.cost = masking(form.count, plan.left, plan.mask) + constant_operation(form.count, plan.set) +
            constant_operation(form.count, plan.flip);
        return plan;
    }

    // How far up a value moves another one, if it is a shift by a constant.
    std::optional<int> displacement(ValueId id) const {
        const auto& value = function_.values[id.value];
        if (value.kind != K::Binary || (value.binary != B::ShiftLeft && value.binary != B::ShiftRightLogical)) return std::nullopt;
        const auto number = constant(function_, value.operands[1]);
        if (!number || *number >= bits(id)) return std::nullopt;
        return value.binary == B::ShiftLeft ? static_cast<int>(*number) : -static_cast<int>(*number);
    }

    // Whether PLAN takes less than ROOT and the values that only it reads,
    // which GONE then names. One instruction can shift and mask.
    bool pays(const Plan& plan, ValueId root, std::vector<ValueId>& gone) {
        if (!uses_) uses_.emplace(function_);
        gone = {root};
        std::unordered_map<std::uint32_t, std::size_t> read;
        std::vector<ValueId> masked;
        unsigned cost = 0;
        for (std::size_t i = 0; i < gone.size(); ++i) {
            const auto& value = function_.values[gone[i].value];
            for (const auto operand : value.operands)
                if (operand != plan.source && bitwise(function_.values[operand.value]) &&
                    ++read[operand.value] == uses_->uses(operand).size()) gone.push_back(operand);
            if (value.kind == K::Cast || std::ranges::find(masked, value.id) != masked.end()) continue;
            const auto number = value.kind == K::Binary ? constant(function_, value.operands[1]) : std::nullopt;
            const auto width = bits(value.id);
            if (number && value.binary == B::BitAnd) {
                const auto from = value.operands[0];
                const auto moved = from != plan.source && uses_->uses(from).size() == 1 ? displacement(from) : std::nullopt;
                if (moved) masked.push_back(value.operands[0]);
                cost += masking(width, moved.value_or(0), *number & ones(width));
            } else if (number && (value.binary == B::BitOr || value.binary == B::BitXor)) {
                cost += constant_operation(width, *number & ones(width));
            } else {
                ++cost;
            }
        }
        return plan.cost < cost;
    }

    std::optional<Plan> match(ValueId id) {
        const auto form = forms_.find(id.value);
        if (form == forms_.end() || inside_[id.value] || function_.values[id.value].kind == K::Cast) return std::nullopt;
        const auto plan = cheapest(form->second);
        if (!plan || bits(plan->source) > subtarget_.integer_register_bits()) return std::nullopt;
        std::vector<ValueId> gone;
        if (!pays(*plan, id, gone)) return std::nullopt;
        for (const auto part : gone) inside_[part.value] = true;
        return plan;
    }

    static ValueId emit(Emitter& to, const Plan& plan) {
        auto value = plan.source;
        if (plan.left < 0) value = to.binary(B::ShiftRightLogical, to.convert(value, std::max(plan.width, to.bits(value))),
                                             static_cast<unsigned>(-plan.left));
        value = to.convert(value, plan.width);
        if (plan.left > 0) value = to.binary(B::ShiftLeft, value, static_cast<unsigned>(plan.left));
        if (plan.mask != ones(plan.width)) value = to.mask(value, plan.mask);
        if (plan.set) value = to.binary(B::BitOr, value, plan.set);
        return plan.flip ? to.binary(B::BitXor, value, plan.flip) : value;
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    const Subtarget& subtarget_;
    std::unordered_map<std::uint32_t, Bits> forms_;
    std::vector<bool> inside_;
    std::optional<UseLists> uses_;
};

// A shift, a mask, and another shift of one integer become one shift and one
// mask, and the test of a bit read as 0 or 1 moves that bit, where the target
// takes fewer instructions for them.
class BitMoves {
public:
    BitMoves(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget)
        : function_(function), module_(module), subtarget_(subtarget), inside_(function.values.size()) {}

    bool run() {
        return replace_values<Field>(function_, module_, [&](ValueId id) { return match(id); },
                                     [&](Emitter& to, const Field& field) { return emit(to, field); });
    }

private:
    // SOURCE's bits LEFT places up, or down where that is negative, where
    // MASK keeps them in a result of BITS bits; or copies of the one bit left.
    struct Field {
        ValueId source;
        unsigned bits{};
        int left{};
        std::uint64_t mask{};
        bool copies{};
        // The bits that an arithmetic shift filled with a sign.
        std::uint64_t signs{};
        // The instructions as written, and the operations among them.
        unsigned cost{};
        unsigned operations{};
    };

    unsigned bits(ValueId id) const { return integer_bits(module_, function_.values[id.value].type); }

    // Where the source's bits can be.
    std::uint64_t reach(const Field& field) const {
        const auto from = ones(bits(field.source));
        return ((field.left >= 0 ? from << field.left : from >> -field.left) & ones(field.bits)) | field.signs;
    }

    unsigned cost(const Field& field) const {
        const auto query = subtarget_.target().cost_model.shifted_mask;
        const bool masks = field.mask != reach(field);
        return query(subtarget_, field.bits, field.left, masks ? field.mask : ones(field.bits));
    }

    bool only_use(ValueId id) {
        if (!uses_) uses_.emplace(function_);
        return uses_->uses(id).size() == 1;
    }

    Field whole(ValueId id) const { return {id, bits(id), 0, ones(bits(id))}; }

    // The integer that ID only gives another type of its size.
    ValueId viewed(ValueId id) {
        while (function_.values[id.value].kind == K::Cast) {
            const auto from = function_.values[id.value].operands.front();
            if (!bits(from) || bits(from) != bits(id) || function_.values[id.value].rare->patch_sink || !only_use(id)) break;
            id = from;
        }
        return id;
    }

    // What an operand of a larger field is.
    Field part(ValueId operand) {
        const auto id = viewed(operand);
        if (combines(function_.values[id.value]) && only_use(id))
            if (const auto found = field(id)) return *found;
        return whole(operand);
    }

    static bool combines(const ManagedValue& value) {
        return value.kind == K::Binary
            ? value.binary == B::BitAnd || value.binary == B::ShiftLeft || value.binary == B::ShiftRightLogical ||
                  value.binary == B::ShiftRightArithmetic
            : value.kind == K::Cast && value.cast == C::ZeroExtend;
    }

    std::optional<Field> field(ValueId id) {
        const auto& value = function_.values[id.value];
        const auto width = bits(id);
        if (value.rare->patch_sink || (width != 32 && width != 64) || width > subtarget_.integer_register_bits())
            return std::nullopt;
        if (value.kind == K::Cast) {
            const auto low = low_part(value, width);
            return low ? low : tested_bit(value, width);
        }
        const auto number = constant(function_, value.operands[1]);
        if (!number) return std::nullopt;
        auto result = part(value.operands[0]);
        if (value.binary == B::BitAnd) return masked(result, *number, width);
        ++result.operations;
        if (*number >= width) return std::nullopt;
        const auto by = static_cast<int>(*number);
        if (value.binary == B::ShiftLeft) {
            result.mask = result.mask << by & ones(width);
            result.signs = result.signs << by & ones(width);
            result.left += by;
        } else {
            const bool fills = value.binary == B::ShiftRightArithmetic && (result.mask | result.signs) >> (width - 1U);
            result.mask >>= by;
            result.signs = result.signs >> by | (fills ? ones(width) & ~(ones(width) >> by) : 0);
            result.left -= by;
        }
        if (!result.mask) return std::nullopt;
        ++result.cost;
        return result;
    }

    std::optional<Field> masked(Field field, std::uint64_t mask, unsigned width) const {
        // A logical shift and its mask can be one instruction already.
        const bool shift = !field.signs && field.mask == reach(field);
        field.bits = width;
        field.mask &= mask;
        field.signs &= mask;
        if (!field.mask) return std::nullopt;
        field.cost += subtarget_.target().cost_model.shifted_mask(subtarget_, width, 0, mask);
        if (shift) field.cost = std::min(field.cost, cost(field));
        ++field.operations;
        return field;
    }

    // The low bits of an integer, cut off and extended with zeros.
    std::optional<Field> low_part(const ManagedValue& value, unsigned width) {
        const auto narrow = value.operands.front();
        const auto& cut = function_.values[narrow.value];
        if (cut.kind != K::Cast || cut.cast != C::Truncate || cut.rare->patch_sink || !only_use(narrow) ||
            bits(cut.operands.front()) > subtarget_.integer_register_bits()) return std::nullopt;
        return masked(part(cut.operands.front()), ones(bits(narrow)), width);
    }

    // (x & 2^N) != 0, or the sign x < 0, as an integer.
    std::optional<Field> tested_bit(const ManagedValue& value, unsigned width) {
        const auto test_id = value.operands.front();
        const auto& test = function_.values[test_id.value];
        if (test.kind != K::Binary || (test.binary != B::NotEqual && test.binary != B::SignedLess) ||
            test.rare->patch_sink || constant(function_, test.operands[1]) != 0) return std::nullopt;
        auto tested = test.operands[0];
        const auto from = bits(tested);
        if (!from || from > subtarget_.integer_register_bits()) return std::nullopt;
        auto number = std::optional{std::uint64_t{1} << (from - 1U)};
        if (test.binary == B::NotEqual) {
            const auto& mask = function_.values[tested.value];
            if (mask.kind != K::Binary || mask.binary != B::BitAnd || mask.rare->patch_sink) return std::nullopt;
            number = constant(function_, mask.operands[1]);
            tested = mask.operands[0];
        }
        if (!number || !std::has_single_bit(*number) || !only_use(test_id)) return std::nullopt;
        auto result = from >= 32 ? part(tested) : whole(tested);
        if (!(result.mask & *number)) return std::nullopt;
        result.bits = width;
        result.left -= std::countr_zero(*number);
        result.mask = 1;
        result.signs = 0;
        // As many instructions as an ordered comparison, and what forms the mask.
        result.cost += subtarget_.integer_operation_instructions(
                           CostedIntegerOperation::CompareGreaterEqualResult, {32, false}).value_or(3);
        if (test.binary == B::NotEqual)
            result.cost += subtarget_.target().cost_model.shifted_mask(subtarget_, from, 0, *number) - 1U;
        result.operations += 2;
        return result;
    }

    std::optional<Field> match(ValueId id) {
        const auto& value = function_.values[id.value];
        if (inside_[id.value]) return std::nullopt;
        const bool negates = value.kind == K::Unary && value.unary == UnaryOperation::Negate;
        if (!negates && !combines(value)) return std::nullopt;
        if (value.kind == K::Binary && value.binary == B::BitAnd && bits(id) == 64 && !value.rare->patch_sink &&
            subtarget_.integer_register_bits() == 64 && constant(function_, value.operands[1]) == ones(32))
            return Field{value.operands[0], 64, 0, ones(32)};
        const auto& inner = function_.values[viewed(value.operands.front()).value];
        const bool masks = value.kind == K::Binary && value.binary == B::BitAnd;
        if (value.kind != K::Cast && !masks && !combines(inner)) return std::nullopt;
        std::optional<Field> found;
        unsigned fresh = 0;
        if (negates) {
            const auto width = bits(id);
            found = width == 32 || width == 64 ? std::optional{part(inner.id)} : std::nullopt;
            if (!found || found->source == inner.id || found->mask != 1 || found->signs || found->bits != width ||
                bits(found->source) > width) return std::nullopt;
            found->copies = true;
            // A signed extraction, or shifts up to the sign and back down.
            fresh = std::min(cost(*found), 1U + (static_cast<unsigned>(-found->left) != width - 1U));
            ++found->cost;
            ++found->operations;
        } else {
            found = field(id);
            if (!found) return std::nullopt;
            fresh = cost(*found);
            // The mask need not clear bits that the source leaves clear.
            if (fresh > 1 && found->mask != reach(*found)) {
                auto tight = *found;
                const auto from = ones(bits(found->source) - known_leading_zeros(function_, module_, found->source));
                tight.mask &= found->left >= 0 ? from << found->left : from >> -found->left;
                if (tight.mask && cost(tight) < fresh) {
                    fresh = cost(tight);
                    found = tight;
                    ++found->operations;
                }
            }
        }
        if (!found || found->signs || found->operations < 2 || fresh >= found->cost) return std::nullopt;
        // Everything between has one reader.
        for (auto at = id; at != found->source; at = function_.values[at.value].operands.front()) inside_[at.value] = true;
        return found;
    }

    ValueId emit(Emitter& to, const Field& field) const {
        auto value = field.source;
        if (field.copies) {
            const auto up = field.bits - 1U - static_cast<unsigned>(-field.left);
            value = to.convert(value, field.bits);
            if (up) value = to.binary(B::ShiftLeft, value, up);
            return to.binary(B::ShiftRightArithmetic, value, field.bits - 1U);
        }
        if (field.left < 0) {
            value = to.convert(value, std::max(to.bits(value), 32U));
            value = to.binary(B::ShiftRightLogical, value, static_cast<unsigned>(-field.left));
        }
        value = to.convert(value, field.bits);
        if (field.left > 0) value = to.binary(B::ShiftLeft, value, static_cast<unsigned>(field.left));
        return field.mask != reach(field) ? to.mask(value, field.mask) : value;
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    const Subtarget& subtarget_;
    std::vector<bool> inside_;
    std::optional<UseLists> uses_;
};

} // namespace

bool simplify_byte_moves(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget) {
    return ByteMoves{function, module, subtarget}.run();
}

bool simplify_bit_moves(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                        const CompilerOptions& options) {
    const bool formed = options.tree_ccp && options.tree_bit_ccp && BitForms{function, module, subtarget}.run();
    return (subtarget.target().cost_model.shifted_mask && BitMoves{function, module, subtarget}.run()) || formed;
}

} // namespace cross::mir
