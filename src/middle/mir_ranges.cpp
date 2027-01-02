// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"
#include "middle/mir_call_fields.hpp"
#include "common/workers.hpp"
#include "middle/mir_profile.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <functional>
#include <ranges>
#include <memory>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {
namespace {

// The values an integer of at most 64 bits may hold, as an unsigned and a
// signed interval that both contain each of them. Lineage: the limits of
// Go's prove pass; LLVM's ConstantRange and GCC's irange.
struct Bounds {
    unsigned bits{};
    std::uint64_t umin{};
    std::uint64_t umax{};
    std::int64_t smin{};
    std::int64_t smax{};
    friend bool operator==(const Bounds&, const Bounds&) = default;
};

std::uint64_t unsigned_max(unsigned bits) {
    return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
}

std::int64_t signed_max(unsigned bits) {
    return static_cast<std::int64_t>(unsigned_max(bits - 1U));
}

std::int64_t signed_min(unsigned bits) { return -signed_max(bits) - 1; }

std::int64_t as_signed(std::uint64_t value, unsigned bits) {
    value &= unsigned_max(bits);
    if (bits < 64 && ((value >> (bits - 1U)) & 1U) != 0) {
        value |= ~unsigned_max(bits);
    }
    return static_cast<std::int64_t>(value);
}

std::uint64_t as_unsigned(std::int64_t value, unsigned bits) {
    return static_cast<std::uint64_t>(value) & unsigned_max(bits);
}

Bounds full_bounds(unsigned bits) {
    return {bits, 0, unsigned_max(bits), signed_min(bits), signed_max(bits)};
}

Bounds exact_bounds(std::uint64_t value, unsigned bits) {
    value &= unsigned_max(bits);
    const auto signed_value = as_signed(value, bits);
    return {bits, value, value, signed_value, signed_value};
}

bool exact(const Bounds& bounds) { return bounds.umin == bounds.umax; }

// Tightens each interval by what the other implies; false when no value
// remains.
bool normalize(Bounds& bounds) {
    if (bounds.umin > bounds.umax || bounds.smin > bounds.smax) return false;
    const auto top = static_cast<std::uint64_t>(signed_max(bounds.bits));
    // Once either interval fixes the sign, both orders agree. Intersect
    // in that half and project the resulting endpoints into the other order.
    if (bounds.umax <= top) {
        bounds.smin = std::max(bounds.smin, static_cast<std::int64_t>(bounds.umin));
        bounds.smax = std::min(bounds.smax, static_cast<std::int64_t>(bounds.umax));
        bounds.umin = static_cast<std::uint64_t>(bounds.smin);
        bounds.umax = static_cast<std::uint64_t>(bounds.smax);
    } else if (bounds.umin > top) {
        bounds.smin = std::max(bounds.smin, as_signed(bounds.umin, bounds.bits));
        bounds.smax = std::min(bounds.smax, as_signed(bounds.umax, bounds.bits));
        bounds.umin = as_unsigned(bounds.smin, bounds.bits);
        bounds.umax = as_unsigned(bounds.smax, bounds.bits);
    } else if (bounds.smin >= 0) {
        bounds.umin = std::max(bounds.umin, static_cast<std::uint64_t>(bounds.smin));
        bounds.umax = static_cast<std::uint64_t>(bounds.smax);
        bounds.smin = static_cast<std::int64_t>(bounds.umin);
    } else if (bounds.smax < 0) {
        bounds.umin = as_unsigned(bounds.smin, bounds.bits);
        bounds.umax = std::min(bounds.umax, as_unsigned(bounds.smax, bounds.bits));
        bounds.smax = as_signed(bounds.umax, bounds.bits);
    }
    return bounds.smin <= bounds.smax && bounds.umin <= bounds.umax;
}

Bounds unsigned_bounds(unsigned bits, std::uint64_t low, std::uint64_t high) {
    auto result = full_bounds(bits);
    result.umin = low;
    result.umax = high;
    return normalize(result) ? result : full_bounds(bits);
}

Bounds signed_bounds(unsigned bits, std::int64_t low, std::int64_t high) {
    auto result = full_bounds(bits);
    result.smin = low;
    result.smax = high;
    return normalize(result) ? result : full_bounds(bits);
}

Bounds join(const Bounds& left, const Bounds& right) {
    return {left.bits, std::min(left.umin, right.umin),
            std::max(left.umax, right.umax), std::min(left.smin, right.smin),
            std::max(left.smax, right.smax)};
}

std::optional<Bounds> meet(Bounds left, const Bounds& right) {
    left.umin = std::max(left.umin, right.umin);
    left.umax = std::min(left.umax, right.umax);
    left.smin = std::max(left.smin, right.smin);
    left.smax = std::min(left.smax, right.smax);
    if (!normalize(left)) return std::nullopt;
    return left;
}

// The bounds without VALUE where it is one of their ends.
std::optional<Bounds> exclude(Bounds bounds, std::uint64_t value) {
    value &= unsigned_max(bounds.bits);
    const auto signed_value = as_signed(value, bounds.bits);
    if (bounds.umin == value) {
        if (bounds.umax == value) return std::nullopt;
        ++bounds.umin;
    } else if (bounds.umax == value) {
        --bounds.umax;
    }
    if (bounds.smin == signed_value) {
        if (bounds.smax == signed_value) return std::nullopt;
        ++bounds.smin;
    } else if (bounds.smax == signed_value) {
        --bounds.smax;
    }
    if (!normalize(bounds)) return std::nullopt;
    return bounds;
}

// All ones up to the highest one of VALUE.
std::uint64_t smear(std::uint64_t value) {
    for (unsigned shift = 1; shift < 64; shift <<= 1U) value |= value >> shift;
    return value;
}

// The result of &, | or ^. An interval fixes the bits above the highest one in
// which its ends differ.
Bounds bitwise_bounds(BinaryOperation operation, const Bounds& left, const Bounds& right, unsigned bits) {
    const auto open_left = smear(left.umin ^ left.umax), open_right = smear(right.umin ^ right.umax);
    // The bits that every value of a side has, and those that some may have.
    const auto all_left = left.umin & ~open_left, all_right = right.umin & ~open_right;
    const auto any_left = left.umin | open_left, any_right = right.umin | open_right;
    switch (operation) {
    case BinaryOperation::BitAnd:
        return unsigned_bounds(bits, all_left & all_right, std::min({any_left & any_right, left.umax, right.umax}));
    case BinaryOperation::BitOr:
        return unsigned_bounds(bits, std::max({all_left | all_right, left.umin, right.umin}), any_left | any_right);
    default: {
        const auto open = open_left | open_right, fixed = (left.umin ^ right.umin) & ~open;
        return unsigned_bounds(bits, fixed, fixed | open);
    }
    }
}

std::optional<std::int64_t> checked_add(std::int64_t left, std::int64_t right,
                                        unsigned bits) {
    if (right > 0 ? left > signed_max(bits) - right
                  : left < signed_min(bits) - right) {
        return std::nullopt;
    }
    return left + right;
}

std::optional<std::int64_t> checked_subtract(std::int64_t left,
                                             std::int64_t right,
                                             unsigned bits) {
    if (right < 0 ? left > signed_max(bits) + right
                  : left < signed_min(bits) + right) {
        return std::nullopt;
    }
    return left - right;
}

Bounds add_bounds(const Bounds& left, const Bounds& right, unsigned bits) {
    auto result = full_bounds(bits);
    const auto top = unsigned_max(bits);
    if (left.umax <= top - right.umax) {
        result.umin = left.umin + right.umin;
        result.umax = left.umax + right.umax;
    }
    const auto low = checked_add(left.smin, right.smin, bits);
    const auto high = checked_add(left.smax, right.smax, bits);
    if (low && high) {
        result.smin = *low;
        result.smax = *high;
    }
    return normalize(result) ? result : full_bounds(bits);
}

Bounds subtract_bounds(const Bounds& left, const Bounds& right,
                       unsigned bits) {
    auto result = full_bounds(bits);
    if (left.umin >= right.umax) {
        result.umin = left.umin - right.umax;
        result.umax = left.umax - right.umin;
    }
    const auto low = checked_subtract(left.smin, right.smax, bits);
    const auto high = checked_subtract(left.smax, right.smin, bits);
    if (low && high) {
        result.smin = *low;
        result.smax = *high;
    }
    return normalize(result) ? result : full_bounds(bits);
}

Bounds multiply_bounds(const Bounds& left, const Bounds& right,
                       unsigned bits) {
    const auto top = unsigned_max(bits);
    if (left.umax != 0 && right.umax > top / left.umax) {
        return full_bounds(bits);
    }
    return unsigned_bounds(bits, left.umin * right.umin,
                           left.umax * right.umax);
}

Bounds division_bounds(BinaryOperation operation, Bounds left, Bounds right) {
    const auto bits = left.bits;
    const auto full = full_bounds(bits);
    switch (operation) {
    case BinaryOperation::UnsignedDivide:
        // Division by zero is undefined: no value constrains it.
        return unsigned_bounds(
            bits, right.umax == 0 ? 0 : left.umin / right.umax,
            left.umax / std::max<std::uint64_t>(right.umin, 1));
    case BinaryOperation::UnsignedRemainder:
        if (right.umax == 0) return full;
        if (left.umax < right.umin) return left;
        return unsigned_bounds(bits, 0,
                               std::min(left.umax, right.umax - 1U));
    // A positive divisor keeps the order of the dividends, and a
    // larger one moves a quotient toward zero; a remainder has the
    // sign of its dividend and a smaller magnitude than the divisor.
    case BinaryOperation::SignedDivide:
        if (right.smin > 0) {
            return signed_bounds(
                bits, std::min(left.smin / right.smin, left.smin / right.smax),
                std::max(left.smax / right.smin, left.smax / right.smax));
        }
        return full;
    case BinaryOperation::SignedRemainder:
        if (right.smin > 0) {
            return signed_bounds(
                bits, std::min<std::int64_t>(0, std::max(left.smin, 1 - right.smax)),
                std::max<std::int64_t>(0, std::min(left.smax, right.smax - 1)));
        }
        return full;
    default: return full;
    }
}

bool comparison(BinaryOperation operation) {
    return operation >= BinaryOperation::Equal &&
           operation <= BinaryOperation::UnsignedGreaterEqual;
}

bool implies(BinaryOperation known, BinaryOperation query) {
    using B = BinaryOperation;
    if (known == query) return true;
    switch (known) {
    case B::Equal:
        return query == B::SignedLessEqual || query == B::SignedGreaterEqual ||
               query == B::UnsignedLessEqual ||
               query == B::UnsignedGreaterEqual;
    case B::SignedLess:
        return query == B::SignedLessEqual || query == B::NotEqual;
    case B::SignedGreater:
        return query == B::SignedGreaterEqual || query == B::NotEqual;
    case B::UnsignedLess:
        return query == B::UnsignedLessEqual || query == B::NotEqual;
    case B::UnsignedGreater:
        return query == B::UnsignedGreaterEqual || query == B::NotEqual;
    default: return false;
    }
}

std::optional<BinaryOperation> compose(BinaryOperation first,
                                       BinaryOperation second) {
    using B = BinaryOperation;
    if (first == B::Equal) return second;
    if (second == B::Equal) return first;
    // Order is transitive in one direction and one signedness. A strict
    // step makes the whole chain strict.
    if (first == B::NotEqual || second == B::NotEqual) return std::nullopt;
    if (implies(first, second)) return first;
    if (implies(second, first)) return second;
    return std::nullopt;
}

// Whether `left OPERATION right` holds for all, or for no, values in the
// bounds.
std::optional<bool> compare(BinaryOperation operation, const Bounds& left,
                            const Bounds& right) {
    using B = BinaryOperation;
    switch (operation) {
    case B::UnsignedLess:
        if (left.umax < right.umin) return true;
        if (left.umin >= right.umax) return false;
        return std::nullopt;
    case B::UnsignedLessEqual:
        if (left.umax <= right.umin) return true;
        if (left.umin > right.umax) return false;
        return std::nullopt;
    case B::SignedLess:
        if (left.smax < right.smin) return true;
        if (left.smin >= right.smax) return false;
        return std::nullopt;
    case B::SignedLessEqual:
        if (left.smax <= right.smin) return true;
        if (left.smin > right.smax) return false;
        return std::nullopt;
    case B::UnsignedGreater:
    case B::UnsignedGreaterEqual:
    case B::SignedGreater:
    case B::SignedGreaterEqual:
        return compare(swapped_comparison(operation), right, left);
    case B::Equal:
        if (exact(left) && exact(right) && left.umin == right.umin) {
            return true;
        }
        if (left.umax < right.umin || right.umax < left.umin ||
            left.smax < right.smin || right.smax < left.smin) {
            return false;
        }
        return std::nullopt;
    case B::NotEqual:
        if (const auto equal = compare(B::Equal, left, right)) return !*equal;
        return std::nullopt;
    default: return std::nullopt;
    }
}

bool add_or_subtract(const ManagedValue& value) {
    return value.kind == ValueKind::Binary &&
           (value.binary == BinaryOperation::Add || value.binary == BinaryOperation::Subtract);
}

unsigned range_integer_bits(const hir::Module& module, const hir::Type& type) {
    if (type.kind != hir::Type::Kind::Builtin) return 0;
    switch (type.builtin) {
    case BuiltinType::Bool:
    case BuiltinType::I8:
    case BuiltinType::U8: return 8;
    case BuiltinType::I16:
    case BuiltinType::U16: return 16;
    case BuiltinType::I32:
    case BuiltinType::U32: return 32;
    case BuiltinType::I64:
    case BuiltinType::U64: return 64;
    case BuiltinType::Iptr:
    case BuiltinType::Uptr:
        return module.address_bits <= 64 ? module.address_bits : 0;
    default: return 0;
    }
}

unsigned range_integer_bits(const hir::Module& module, hir::TypeId id) {
    return range_integer_bits(module, module.type(id));
}

using ArgumentBounds = std::unordered_map<std::uint32_t, Bounds>;
using ReturnBounds = std::vector<std::optional<Bounds>>;

} // namespace

struct PrivateCallRanges {
    std::vector<ArgumentBounds> arguments;
    ReturnBounds returns;
};

namespace {

class RangeContext;

struct EdgeFacts {
    using Fact = std::pair<ValueId, bool>;
    static constexpr std::size_t limit = 8;
    std::array<Fact, limit> facts;
    std::size_t count{};

    void assume(RangeContext& context) const;
};

std::optional<std::pair<ValueId, bool>> edge_fact(
    const ManagedFunction& function, BlockId predecessor, BlockId successor);
void assume_dominating_edges(RangeContext& context, const ManagedFunction& function,
                             const DominatorTree& dominators, BlockId block,
                             DominatingEdgeIndex* edges = nullptr);

// The bounds of integer values, at a point that facts about branch outcomes
// and the incoming values of phis on one path describe.
class RangeContext {
public:
    RangeContext(const ManagedFunction& function, const hir::Module& module,
                 const DominatorTree& dominators, bool incoming_edges = false)
        : RangeContext(function, module, dominators, function.private_call_ranges.get(),
                       incoming_edges) {}

    RangeContext(const ManagedFunction& function, const hir::Module& module,
                 const DominatorTree& dominators, const PrivateCallRanges* seeds,
                 bool incoming_edges = false)
        : RangeContext(function, module, dominators,
                       seeds ? &seeds->arguments[function.source.value] : nullptr,
                       seeds ? &seeds->returns : nullptr, incoming_edges) {}

    RangeContext(const ManagedFunction& function, const hir::Module& module,
                 const DominatorTree& dominators, const ArgumentBounds* arguments,
                 const ReturnBounds* returns, bool incoming_edges = false)
        : function_(function), module_(module), dominators_(dominators),
          bool_type_(module.builtin(BuiltinType::Bool)), arguments_(arguments),
          returns_(returns), incoming_edges_(incoming_edges) {}

    std::optional<Bounds> bounds(ValueId id) { return evaluate(id, 0); }

    // Independent paths through the same function share storage for the
    // names they revisit. Drop all assumptions and cached answers, including
    // the PHI backedge context, before seeding the next path.
    void reset_path() {
        known_.clear();
        chosen_.clear();
        relations_.clear();
        offset_facts_.clear();
        arithmetic_guard_.reset();
        short_circuit_budget_ = 0;
        plain_.reset();
        infeasible_ = false;
        // Several paths through one body revisit the same names. Keep
        // short-lived single-edge contexts sparse.
        if (indexed_.size() < function_.values.size()) indexed_.resize(function_.values.size());
        invalidate_bounds();
    }

    void seed(ValueId id, const Bounds& bounds) {
        known_[id.value] = bounds;
        invalidate_bounds();
    }

    // Recover operands of modular guards for relational arithmetic and array
    // checks. Feeding the extra intervals to ordinary scalar threading can
    // lengthen the hot path when a check on a cold path disappears.
    void use_modular_preimages() { modular_preimages_ = true; }

    std::optional<std::uint64_t> difference(ValueId left, ValueId right,
                                             unsigned depth = 0) {
        if (depth >= depth_limit) return std::nullopt;
        if (const auto found = chosen_.find(left.value); found != chosen_.end()) {
            return difference(found->second, right, depth + 1);
        }
        if (const auto found = chosen_.find(right.value); found != chosen_.end()) {
            return difference(left, found->second, depth + 1);
        }
        const auto l = bounds(left);
        const auto r = bounds(right);
        if (!l || !r || l->bits != r->bits) return std::nullopt;
        if (left == right) return 0;
        const auto& lv = function_.values[left.value];
        const auto& rv = function_.values[right.value];
        // Modular identities retain correlations that two intervals lose.
        if (rv.kind == ValueKind::Binary && rv.operands.size() == 2) {
            if (rv.binary == BinaryOperation::Subtract && rv.operands[0] == left) {
                const auto other = bounds(rv.operands[1]);
                return other ? std::optional{other->umax} : std::nullopt;
            }
            if (rv.binary == BinaryOperation::BitAnd) {
                for (unsigned side = 0; side != 2; ++side) {
                    if (rv.operands[side] != left) continue;
                    const auto mask = bounds(rv.operands[1U - side]);
                    if (mask && exact(*mask)) return ~mask->umin & unsigned_max(l->bits);
                }
            }
        }
        if (lv.kind == ValueKind::Binary && lv.operands.size() == 2) {
            for (unsigned side = 0; side != 2; ++side) {
                if (lv.operands[side] != right) continue;
                const auto other = bounds(lv.operands[1U - side]);
                if (!other) continue;
                if (lv.binary == BinaryOperation::Add || lv.binary == BinaryOperation::BitOr) {
                    return other->umax;
                }
            }
        }
        return subtract_bounds(*l, *r, l->bits).umax;
    }

    std::optional<bool> decide(ValueId condition) {
        if (infeasible_) return std::nullopt;
        // A test of the comparison's result can constrain that SSA value
        // directly, even when neither of its operands has a useful bound.
        if (const auto known = known_.find(condition.value); known != known_.end()) {
            if (known->second.umax == 0) return false;
            if (known->second.umin != 0) return true;
        }
        if (const auto known = decide_at(condition, 0)) return known;
        return offset_comparison(condition);
    }

    // A subscript and its guard may compare the same values in different
    // integer types. Strip conversions that preserve their unsigned value,
    // then query the relation in its original width.
    bool proves_order(ValueId condition) {
        if (decide(condition) == true) return true;
        const auto& value = function_.values[condition.value];
        using B = BinaryOperation;
        if (infeasible_ || !integer_comparison(value) ||
            (value.binary != B::UnsignedLess && value.binary != B::UnsignedLessEqual)) {
            return false;
        }
        const auto left = unsigned_origin(value.operands[0]);
        const auto right = unsigned_origin(value.operands[1]);
        if (left == right) return value.binary == B::UnsignedLessEqual;
        const auto l = bounds(left);
        const auto r = bounds(right);
        if (!l || !r || l->bits != r->bits) return false;
        if (related(value.binary, left, right) == true) return true;
        const auto delta = offset_bound(left, right, false);
        if (delta && *delta <= (value.binary == B::UnsignedLess ? -1 : 0)) return true;
        return l->smin >= 0 && r->smin >= 0 &&
               related(value.binary == B::UnsignedLess ? B::SignedLess : B::SignedLessEqual,
                       left, right) == true;
    }

    void assume_order(BinaryOperation op, ValueId left, ValueId right) {
        refine(op, left, right);
        // Eight dominating edges may each contribute several predicates.
        // Retain the nearest sixteen even in a block full of assumptions.
        if (relations_.size() == 16) relations_.erase(relations_.begin());
        relations_.push_back({left, op, right});
        arithmetic_guard_.reset();
    }

    void assume_marker(const ManagedValue& fact) {
        if (fact.operands.size() == 2) {
            if (fact.integer) {
                if (offset_facts_.size() == 16) offset_facts_.erase(offset_facts_.begin());
                offset_facts_.push_back({fact.operands[0], fact.binary, fact.operands[1], fact.integer});
            } else {
                assume_order(fact.binary, fact.operands[0], fact.operands[1]);
            }
        } else if (fact.operands.size() == 1) {
            const auto id = fact.operands.front();
            const auto b = bounds(id);
            if (!b) return;
            const auto limit = exact_bounds(fact.integer, b->bits);
            auto allowed = full_bounds(b->bits);
            using B = BinaryOperation;
            switch (fact.binary) {
            case B::UnsignedLess:
                if (!limit.umin) { infeasible_ = true; return; }
                allowed.umax = limit.umin - 1; break;
            case B::UnsignedLessEqual: allowed.umax = limit.umin; break;
            case B::UnsignedGreater:
                if (limit.umin == allowed.umax) { infeasible_ = true; return; }
                allowed.umin = limit.umin + 1; break;
            case B::UnsignedGreaterEqual: allowed.umin = limit.umin; break;
            case B::SignedLess:
                if (limit.smin == allowed.smin) { infeasible_ = true; return; }
                allowed.smax = limit.smin - 1; break;
            case B::SignedLessEqual: allowed.smax = limit.smin; break;
            case B::SignedGreater:
                if (limit.smin == allowed.smax) { infeasible_ = true; return; }
                allowed.smin = limit.smin + 1; break;
            case B::SignedGreaterEqual: allowed.smin = limit.smin; break;
            case B::Equal: allowed = limit; break;
            case B::NotEqual:
                if (auto narrowed = exclude(*b, limit.umin)) bound(id, *narrowed);
                else infeasible_ = true;
                return;
            default: return;
            }
            bound(id, allowed);
        }
    }

    // A dominating lo <= hi also orders the operands when their
    // individual intervals overlap. Signed hi - lo cannot wrap in a
    // defined execution unless the program requested wrapping arithmetic.
    bool nonnegative(ValueId id, bool wrap) {
        if (const auto range = bounds(id); range && range->smin >= 0) return true;
        const auto& v = function_.values[id.value];
        if (wrap || v.kind != ValueKind::Binary || v.binary != BinaryOperation::Subtract)
            return false;
        const auto type = module_.type(v.type).builtin;
        if (type != BuiltinType::I32 && type != BuiltinType::I64 && type != BuiltinType::Iptr)
            return false;
        return related(BinaryOperation::SignedLessEqual, v.operands[1], v.operands[0]) == true;
    }

    // The greatest possible quotient, when it is zero or one.
    std::optional<unsigned> small_quotient(ValueId x, ValueId n, bool sign) {
        const auto& value = function_.values[x.value];
        using B = BinaryOperation;
        const bool sum = value.kind == ValueKind::Binary && value.binary == B::Add;
        if (sum && !no_wrap(value, sign)) return std::nullopt;
        const auto a = bounds(x);
        const auto b = bounds(n);
        if (!a || !b || a->bits != b->bits || infeasible_ ||
            (sign && a->smin < 0))
            return std::nullopt;
        const auto less = sign ? B::SignedLess : B::UnsignedLess;
        const auto below = [&](ValueId left, ValueId right, bool strict) {
            const auto op = strict ? less : (sign ? B::SignedLessEqual : B::UnsignedLessEqual);
            const auto l = bounds(left);
            const auto r = bounds(right);
            if (!l || !r || l->bits != r->bits) return false;
            if (const auto answer = compare(op, *l, *r)) return *answer;
            if (left == right) return !strict;
            if (related(op, left, right) == true) return true;
            if (cast_order(op, left, right) == true) return true;
            const auto delta = offset_bound(left, right, sign);
            return delta && *delta <= (strict ? -1 : 0);
        };
        if (below(x, n, true)) return 0;
        if (sign ? b->smin <= 0 : b->umin == 0) return std::nullopt;
        // Division in the proof avoids forming 2*n in the operand width.
        if (a->umax / 2 < b->umin || below(x, n, false)) return 1;
        // x <= n + c suffices whenever c is smaller than every n.
        if (const auto d = offset_bound(x, n, sign);
            d && (*d <= 0 || static_cast<std::uint64_t>(*d) < b->umin)) return 1;
        if (sum) {
            const auto l = value.operands[0], r = value.operands[1];
            if ((below(l, n, true) && below(r, n, false)) ||
                (below(r, n, true) && below(l, n, false))) return 1;
            // Unequal offsets can cancel, e.g. a <= n+1 and b <= n-2.
            const auto dl = offset_bound(l, n, sign);
            const auto dr = offset_bound(r, n, sign);
            if (dl && dr) {
                const auto combined = checked_add(*dl, *dr, 64);
                if (combined && *combined < 0) return 1;
            }
        }
        // An explicit dominating upper bound may already name twice n.
        for (const auto& fact : relations_) {
            for (const auto id : {fact.left, fact.right}) {
                const auto& v = function_.values[id.value];
                if (v.kind != ValueKind::Binary || v.operands.size() != 2 ||
                    v.operands[0] != n || integer_bits(v.type) != b->bits) continue;
                const auto& other = function_.values[v.operands[1].value];
                if ((v.binary == B::Add && v.operands[1] == n) ||
                    (other.kind == ValueKind::ConstantInteger &&
                     ((v.binary == B::ShiftLeft && other.integer == 1) ||
                      (v.binary == B::Multiply && other.integer == 2)))) {
                    // The unsigned bit pattern of a wrapped double is still
                    // at most the mathematical double. Signed order needs
                    // the actual RHS to be nonnegative as well.
                    if (below(x, id, true)) return 1;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<bool> offset_comparison(ValueId id) {
        const auto& v = function_.values[id.value];
        if (!integer_comparison(v)) return std::nullopt;
        using B = BinaryOperation;
        auto op = v.binary;
        auto l = v.operands[0], r = v.operands[1];
        if (op == B::Equal || op == B::NotEqual) {
            for (bool sign : {false, true}) {
                const auto forward = offset_bound(l, r, sign);
                const auto backward = offset_bound(r, l, sign);
                if ((forward && *forward < 0) || (backward && *backward < 0)) return op == B::NotEqual;
                if (forward && *forward == 0 && backward && *backward == 0) return op == B::Equal;
            }
            return std::nullopt;
        }
        if (op == B::SignedGreater || op == B::UnsignedGreater ||
            op == B::SignedGreaterEqual || op == B::UnsignedGreaterEqual) {
            op = swapped_comparison(op);
            std::swap(l, r);
        }
        const bool sign = op == B::SignedLess || op == B::SignedLessEqual;
        const bool strict = op == B::SignedLess || op == B::UnsignedLess;
        const auto offset = offset_bound(l, r, sign);
        if (offset && *offset <= (strict ? -1 : 0)) return true;
        const auto reverse = offset_bound(r, l, sign);
        if (reverse && *reverse <= (strict ? 0 : -1)) return false;
        return std::nullopt;
    }

    // CONDITION is TRUTH from here on.
    void assume(ValueId condition, bool truth) {
        invalidate_bounds();
        short_circuit_budget_ = 8;
        assume_at(condition, truth, 0);
    }

    // ID holds a value within NARROWED from here on.
    void bound(ValueId id, const Bounds& narrowed) {
        invalidate_bounds();
        restrict(id, narrowed, 0);
    }

    // The path enters PHI's block from the predecessor that passes INCOMING.
    void choose(ValueId phi, ValueId incoming) {
        invalidate_bounds();
        chosen_[phi.value] = incoming;
    }

    // The first comparison of two addresses based on one array can
    // use an ordering of their indices when the byte offsets cannot wrap.
    bool distinct_elements(ValueId a, ValueId b) {
        const auto initial = [&](ValueId id) -> const ManagedValue& {
            const auto found = chosen_.find(id.value);
            return function_.values[found == chosen_.end() ? id.value : found->second.value];
        };
        const auto& x = initial(a);
        const auto& y = initial(b);
        if (x.kind != ValueKind::IndexedAddress || y.kind != ValueKind::IndexedAddress ||
            x.type != y.type || x.operands.front() != y.operands.front()) return false;
        const auto& pointer = module_.type(x.type);
        if (!pointer.pointee) return false;
        const auto bits = range_integer_bits(module_, module_.type(*pointer.pointee));
        if (!bits || !module_.address_bits || module_.address_bits > 64) return false;
        const auto left = x.operands[1];
        const auto right = y.operands[1];
        const auto l = bounds(left);
        const auto r = bounds(right);
        const auto limit = unsigned_max(module_.address_bits) / (bits / 8);
        return l && r && l->umax <= limit && r->umax <= limit &&
               related(BinaryOperation::NotEqual, left, right) == true;
    }

    // Whether the facts contradict each other: the path cannot run.
    [[nodiscard]] bool infeasible() const { return infeasible_; }

private:
    static constexpr unsigned depth_limit = 16;

    ValueId unsigned_origin(ValueId id) {
        for (unsigned depth = 0; depth < depth_limit; ++depth) {
            const auto& value = function_.values[id.value];
            if (value.kind != ValueKind::Cast || value.operands.size() != 1) break;
            const auto source = value.operands.front();
            const auto from = bounds(source);
            if (!from) break;
            if (value.cast == CastOperation::ZeroExtend ||
                (value.cast == CastOperation::SignExtend && from->smin >= 0) ||
                (value.cast == CastOperation::Reinterpret &&
                 from->bits == integer_bits(value.type))) {
                id = source;
            } else {
                break;
            }
        }
        return id;
    }

    struct Relation {
        ValueId left;
        BinaryOperation operation;
        ValueId right;
    };

    // Pointers compare as unsigned addresses.
    unsigned integer_bits(hir::TypeId id) const {
        const auto& type = module_.type(id);
        if (type.kind != hir::Type::Kind::Pointer) return range_integer_bits(module_, type);
        const auto bits = hir::pointer_bits(module_, type.address_space);
        return bits <= 64 ? bits : 0;
    }

    Bounds type_bounds(hir::TypeId type, unsigned bits) const {
        return bool_type_ && type == *bool_type_ ? Bounds{bits, 0, 1, 0, 1} : full_bounds(bits);
    }

    // A path can refine several guards in sequence. Invalidate earlier
    // answers while retaining the storage for the SSA names it revisits.
    void invalidate_bounds() {
        if (++generation_ == 0) {
            memo_.clear();
            indexed_.clear();
        }
    }

    std::optional<Bounds> evaluate(ValueId id, unsigned depth) {
        if (const auto found = chosen_.find(id.value); found != chosen_.end()) {
            if (depth >= depth_limit) return std::nullopt;
            auto result = evaluate(found->second, depth + 1);
            if (!result) return std::nullopt;
            if (const auto known = known_.find(id.value);
                known != known_.end()) {
                if (const auto narrowed = meet(*result, known->second)) {
                    return narrowed;
                }
                infeasible_ = true;
            }
            return result;
        }
        // Recursive queries can rehash the table, but references stay
        // valid. A new path changes the bounds, never the SSA type.
        auto& memo = id.value < indexed_.size() ? indexed_[id.value] : memo_[id.value];
        if (memo.bounds.bits && memo.generation == generation_) return memo.bounds;
        const auto& value = function_.values[id.value];
        const auto bits = memo.bounds.bits ? memo.bounds.bits : integer_bits(value.type);
        if (bits == 0) return std::nullopt;
        // A depth-limited query must still install the type bounds. Only
        // a previous exact answer can stand for the constant itself.
        if (value.kind == ValueKind::ConstantInteger && depth < depth_limit &&
            memo.bounds.bits && exact(memo.bounds)) {
            memo.generation = generation_;
            return memo.bounds;
        }
        auto result = depth < depth_limit ? compute(id, bits, depth, memo) : type_bounds(value.type, bits);
        // Arithmetic already returns normalized bounds of the operation's
        // width. Only bool occupies a strict subset of its storage type.
        if (result.bits != bits || (bool_type_ && value.type == *bool_type_)) {
            if (const auto narrowed = meet(result, type_bounds(value.type, bits))) result = *narrowed;
        }
        if (const auto known = known_.find(id.value); known != known_.end()) {
            if (const auto narrowed = meet(result, known->second)) {
                result = *narrowed;
            } else {
                infeasible_ = true;
                result = known->second;
            }
        }
        memo.generation = generation_;
        memo.bounds = result;
        return result;
    }

    Bounds operand_bounds(ValueId id, unsigned depth) {
        if (auto result = evaluate(id, depth + 1)) return *result;
        const auto bits = integer_bits(function_.values[id.value].type);
        return full_bounds(bits == 0 ? 64U : bits);
    }

    std::optional<BlockId> phi_successor(ValueId phi, BlockId predecessor) const {
        for (const auto successor : function_.blocks[predecessor.value].terminator.successors) {
            const auto& values = function_.blocks[successor.value].values;
            if (std::ranges::find(values, phi) != values.end()) return successor;
        }
        return std::nullopt;
    }

    std::optional<Bounds> incoming_bounds(ValueId phi, const PhiIncoming& incoming,
                                          unsigned depth) {
        const auto successor = phi_successor(phi, incoming.predecessor);
        if (incoming_edges_ && successor) {
            // The input describes this edge's traversal. Facts at the PHI's
            // uses need not hold then, including across a loop backedge.
            RangeContext edge(function_, module_, dominators_, arguments_, returns_);
            assume_dominating_edges(edge, function_, dominators_, incoming.predecessor);
            if (const auto fact = edge_fact(function_, incoming.predecessor, *successor))
                edge.assume(fact->first, fact->second);
            const auto result = edge.evaluate(incoming.value, depth + 1);
            if (edge.infeasible()) return std::nullopt;
            return result;
        }
        // A backedge supplies a value from an earlier iteration. This
        // context's local facts describe the current one.
        return successor && dominators_.dominates(*successor, incoming.predecessor)
            ? without_facts().operand_bounds(incoming.value, depth)
            : operand_bounds(incoming.value, depth);
    }

    // A context without this one's facts.
    RangeContext& without_facts() {
        if (known_.empty() && relations_.empty() && offset_facts_.empty() && chosen_.empty()) {
            return *this;
        }
        if (!plain_) {
            plain_ = std::make_unique<RangeContext>(function_, module_,
                                                    dominators_, arguments_,
                                                    returns_, incoming_edges_);
        }
        return *plain_;
    }

    struct Memo {
        std::uint64_t generation{};
        Bounds bounds;
        bool active{};
    };

    Bounds compute(ValueId id, unsigned bits, unsigned depth, Memo& memo) {
        const auto& value = function_.values[id.value];
        const auto full = full_bounds(bits);
        const auto operand = [&](std::size_t index) {
            return operand_bounds(value.operands[index], depth);
        };
        switch (value.kind) {
        case ValueKind::ConstantInteger: return exact_bounds(value.integer, bits);
        case ValueKind::Parameter:
            if (arguments_ && !value.parameter_byte_offset && !value.parameter_address &&
                !value.parameter_memory && !value.parameter_fields && !value.slot) {
                const auto found = arguments_->find(value.parameter_index);
                if (found != arguments_->end() && found->second.bits == bits) return found->second;
            }
            return full;
        case ValueKind::Call:
            if (returns_ && value.callee && value.callee->value < returns_->size() && !value.slot) {
                const auto& result = (*returns_)[value.callee->value];
                if (result && result->bits == bits) return *result;
            }
            return full;
        case ValueKind::Cast: {
            if (value.operands.size() != 1) return full;
            const auto source_bits = integer_bits(
                function_.values[value.operands[0].value].type);
            if (source_bits == 0) return full;
            const auto source = operand(0);
            switch (value.cast) {
            case CastOperation::ZeroExtend:
                return source_bits <= bits
                    ? unsigned_bounds(bits, source.umin, source.umax) : full;
            case CastOperation::SignExtend:
                return source_bits <= bits
                    ? signed_bounds(bits, source.smin, source.smax) : full;
            case CastOperation::Truncate:
                if (source.umax <= unsigned_max(bits)) {
                    return unsigned_bounds(bits, source.umin, source.umax);
                }
                if (source.smin >= signed_min(bits) &&
                    source.smax <= signed_max(bits)) {
                    return signed_bounds(bits, source.smin, source.smax);
                }
                return full;
            case CastOperation::Reinterpret:
                if (source_bits != bits) return full;
                return source;
            default: return full;
            }
        }
        case ValueKind::Unary: {
            if (value.operands.size() != 1) return full;
            if (value.unary == UnaryOperation::IsZero) {
                const auto source = operand(0);
                if (source.umin > 0) return exact_bounds(0, bits);
                if (source.umax == 0) return exact_bounds(1, bits);
                return {bits, 0, 1, 0, 1};
            }
            const auto source = operand(0);
            if (source.bits != bits) return full;
            if (value.unary == UnaryOperation::BitNot) {
                auto result = full;
                result.umin = ~source.umax & unsigned_max(bits);
                result.umax = ~source.umin & unsigned_max(bits);
                result.smin = ~source.smax;
                result.smax = ~source.smin;
                return normalize(result) ? result : full;
            }
            if (source.smin == signed_min(bits)) return full;
            return signed_bounds(bits, -source.smax, -source.smin);
        }
        case ValueKind::Binary: {
            if (value.operands.size() != 2) return full;
            if (comparison(value.binary)) {
                if (const auto truth = decide_at(id, depth + 1)) {
                    return exact_bounds(*truth ? 1U : 0U, bits);
                }
                return {bits, 0, 1, 0, 1};
            }
            const auto left = operand(0);
            const auto right = operand(1);
            if (left.bits != bits) return full;
            switch (value.binary) {
            case BinaryOperation::Add:
                return right.bits == bits ? add_bounds(left, right, bits) : full;
            case BinaryOperation::Subtract:
                return right.bits == bits ? subtract_bounds(left, right, bits)
                                          : full;
            case BinaryOperation::Multiply:
                return right.bits == bits ? multiply_bounds(left, right, bits)
                                          : full;
            case BinaryOperation::UnsignedDivide:
            case BinaryOperation::UnsignedRemainder:
            case BinaryOperation::SignedDivide:
            case BinaryOperation::SignedRemainder:
                return division_bounds(value.binary, left, right);
            case BinaryOperation::BitAnd: case BinaryOperation::BitOr: case BinaryOperation::BitXor:
                return bitwise_bounds(value.binary, left, right, bits);
            case BinaryOperation::ShiftLeft:
                if (right.umax >= bits) return full;
                if (left.umax > (unsigned_max(bits) >> right.umax)) return full;
                return unsigned_bounds(bits, left.umin << right.umin,
                                       left.umax << right.umax);
            case BinaryOperation::ShiftRightLogical:
                if (right.umax >= bits) return full;
                return unsigned_bounds(bits, left.umin >> right.umax,
                                       left.umax >> right.umin);
            case BinaryOperation::ShiftRightArithmetic:
                if (right.umax >= bits) return full;
                return signed_bounds(
                    bits,
                    std::min(left.smin >> right.umin, left.smin >> right.umax),
                    std::max(left.smax >> right.umin, left.smax >> right.umax));
            default: return full;
            }
        }
        case ValueKind::Select: {
            if (value.operands.size() != 3) return full;
            if (const auto truth = decide_at(value.operands[0], depth + 1)) {
                return operand(*truth ? 1 : 2);
            }
            if (incoming_edges_) {
                std::optional<Bounds> result;
                for (const auto truth : {true, false}) {
                    RangeContext arm(function_, module_, dominators_, arguments_, returns_);
                    arm.assume(value.operands[0], truth);
                    const auto next = arm.operand_bounds(value.operands[truth ? 1 : 2], depth);
                    if (arm.infeasible()) continue;
                    if (next.bits != bits) return full;
                    result = result ? join(*result, next) : next;
                }
                return result.value_or(full);
            }
            const auto left = operand(1);
            const auto right = operand(2);
            return left.bits == bits && right.bits == bits ? join(left, right)
                                                           : full;
        }
        case ValueKind::Phi: {
            if (memo.active) return full;
            memo.active = true;
            std::optional<Bounds> result;
            for (const auto& incoming : value.incoming) {
                const auto next = incoming_bounds(id, incoming, depth);
                if (!next) continue;
                if (next->bits != bits) {
                    result = full;
                    break;
                }
                result = result ? join(*result, *next) : *next;
            }
            memo.active = false;
            return result.value_or(full);
        }
        case ValueKind::Intrinsic:
            if (value.operands.size() == 1 &&
                (value.intrinsic == IntrinsicOperation::Clz ||
                 value.intrinsic == IntrinsicOperation::Ctz ||
                 value.intrinsic == IntrinsicOperation::Popcount)) {
                const auto source_bits = integer_bits(
                    function_.values[value.operands[0].value].type);
                return source_bits == 0 ? full
                                        : unsigned_bounds(bits, 0, source_bits);
            }
            if (value.intrinsic == IntrinsicOperation::Expect &&
                !value.operands.empty()) {
                const auto source = operand(0);
                return source.bits == bits ? source : full;
            }
            return full;
        default: return full;
        }
    }

    bool integer_comparison(const ManagedValue& value) const {
        return value.kind == ValueKind::Binary && comparison(value.binary) &&
               value.operands.size() == 2 &&
               integer_bits(function_.values[value.operands[0].value].type) !=
                   0 &&
               integer_bits(function_.values[value.operands[1].value].type) !=
                   0;
    }

    bool boolean(const ManagedValue& value) const {
        return bool_type_ && value.type == *bool_type_;
    }

    // Equal extensions preserve order. A pair of zero extensions compares
    // the narrower unsigned values even when the promoted comparison is signed.
    std::optional<bool> cast_order(BinaryOperation op, ValueId left, ValueId right) {
        using B = BinaryOperation;
        const auto& a = function_.values[left.value];
        const auto& b = function_.values[right.value];
        if (a.kind != ValueKind::Cast || b.kind != ValueKind::Cast || a.cast != b.cast ||
            a.operands.size() != 1 || b.operands.size() != 1) return std::nullopt;
        if (a.cast != CastOperation::ZeroExtend && a.cast != CastOperation::SignExtend &&
            a.cast != CastOperation::Reinterpret) return std::nullopt;
        left = a.operands.front();
        right = b.operands.front();
        const auto bits = integer_bits(function_.values[left.value].type);
        if (!bits || bits != integer_bits(function_.values[right.value].type)) return std::nullopt;
        if (a.cast == CastOperation::ZeroExtend) {
            if (op == B::SignedLess) op = B::UnsignedLess;
            if (op == B::SignedLessEqual) op = B::UnsignedLessEqual;
        }
        if (const auto result = related(op, left, right)) return result;
        const auto delta = offset_bound(left, right, op == B::SignedLess || op == B::SignedLessEqual);
        if (delta && *delta <= (op == B::SignedLess || op == B::UnsignedLess ? -1 : 0)) return true;
        return std::nullopt;
    }

    bool arithmetic(ValueId id) const {
        return add_or_subtract(function_.values[id.value]);
    }

    bool no_wrap(const ManagedValue& v, bool sign) {
        const auto left = v.operands[0], right = v.operands[1];
        const auto fits = [&] {
            const auto a = bounds(left);
            const auto b = bounds(right);
            if (!a || !b || a->bits != b->bits || a->bits != integer_bits(v.type)) return false;
            if (v.binary == BinaryOperation::Add) {
                return sign ? checked_add(a->smin, b->smin, a->bits).has_value() &&
                              checked_add(a->smax, b->smax, a->bits).has_value()
                            : a->umax <= unsigned_max(a->bits) - b->umax;
            }
            return sign ? checked_subtract(a->smin, b->smax, a->bits).has_value() &&
                          checked_subtract(a->smax, b->smin, a->bits).has_value()
                        : a->umin >= b->umax;
        };
        if (fits()) return true;
        // A later guard can tighten the limit in an earlier a < limit.
        // Reapply just the retained comparisons touching either operand,
        // once, before discarding a mathematical sum or difference.
        bool touched = false;
        for (const auto& fact : relations_) {
            if (fact.left == left || fact.left == right || fact.right == left || fact.right == right) {
                refine(fact.operation, fact.left, fact.right);
                touched = true;
            }
        }
        return touched && !infeasible_ && fits();
    }

    // Each edge proves a <= b + offset in mathematical integers. Bound
    // both the number of names (two per dominating test plus operands)
    // and transitive rounds: threading asks again on each candidate path.
    std::optional<std::int64_t> offset_bound(ValueId left, ValueId right, bool sign) {
        if (offset_facts_.empty() && !arithmetic(left) && !arithmetic(right)) {
            // Equality tests query both directions and signs. All use the
            // same retained guards until another comparison is assumed.
            if (!arithmetic_guard_.has_value()) {
                arithmetic_guard_ = std::ranges::any_of(relations_, [&](const Relation& fact) {
                    return arithmetic(fact.left) || arithmetic(fact.right);
                });
            }
            if (!*arithmetic_guard_) return std::nullopt;
        }
        const auto bits = integer_bits(function_.values[left.value].type);
        if (!bits || bits != integer_bits(function_.values[right.value].type)) return std::nullopt;
        constexpr unsigned limit = 24;
        std::array<ValueId, limit> names;
        unsigned count = 0;
        const auto index = [&](ValueId v) {
            const auto end = names.begin() + count;
            const auto at = std::find(names.begin(), end, v);
            if (at != end) return static_cast<unsigned>(at - names.begin());
            if (count == limit) return limit;
            names[count] = v;
            return count++;
        };
        struct Edge { unsigned a, b; std::int64_t delta; };
        std::array<Edge, limit * 5> edges;
        unsigned used = 0;
        const auto edge = [&](ValueId a, ValueId b, std::int64_t delta) {
            const auto i = index(a);
            const auto j = index(b);
            if (i < limit && j < limit && used < edges.size()) edges[used++] = {i, j, delta};
        };
        const auto from = index(left);
        const auto to = index(right);
        using B = BinaryOperation;
        const auto lt = sign ? B::SignedLess : B::UnsignedLess;
        const auto le = sign ? B::SignedLessEqual : B::UnsignedLessEqual;
        for (const auto& fact : relations_) {
            if (integer_bits(function_.values[fact.left.value].type) != bits ||
                integer_bits(function_.values[fact.right.value].type) != bits) continue;
            if (implies(fact.operation, le)) edge(fact.left, fact.right, fact.operation == lt ? -1 : 0);
            const auto reverse = swapped_comparison(fact.operation);
            if (implies(reverse, le)) edge(fact.right, fact.left, reverse == lt ? -1 : 0);
        }
        for (const auto& fact : offset_facts_) {
            const auto b = bounds(fact.base);
            if (!b || b->bits != bits) continue;
            const auto d = as_signed(fact.offset, bits);
            // The marker compares against a modular sum. Admit its
            // mathematical offset only if it fits in this ordering.
            if (sign) {
                if (!checked_add(b->smin, d, bits) || !checked_add(b->smax, d, bits)) continue;
            } else {
                const bool fits = d < 0 ? b->umin >= 0 - static_cast<std::uint64_t>(d)
                                        : b->umax <= unsigned_max(bits) - static_cast<std::uint64_t>(d);
                if (!fits) continue;
            }
            if (implies(fact.op, le)) {
                if (auto bound = checked_add(d, fact.op == lt ? -1 : 0, 64))
                    edge(fact.left, fact.base, *bound);
            } else if (const auto reverse = swapped_comparison(fact.op); implies(reverse, le)) {
                if (auto bound = checked_subtract(reverse == lt ? -1 : 0, d, 64))
                    edge(fact.base, fact.left, *bound);
            }
        }
        for (unsigned i = 0; i < count; ++i) {
            const auto id = names[i];
            if (!arithmetic(id)) continue;
            const auto& v = function_.values[id.value];
            if (!no_wrap(v, sign)) continue;
            const bool add = v.binary == B::Add;
            for (unsigned side = 0; side < (add ? 2U : 1U); ++side) {
                const auto base = v.operands[side];
                const auto other = *bounds(v.operands[1 - side]);
                if (!sign && other.umax > static_cast<std::uint64_t>(INT64_MAX)) continue;
                const auto lo = sign ? other.smin : static_cast<std::int64_t>(other.umin);
                const auto hi = sign ? other.smax : static_cast<std::int64_t>(other.umax);
                edge(add ? id : base, add ? base : id, hi);
                if (lo != INT64_MIN) edge(add ? base : id, add ? id : base, -lo);
            }
        }
        std::array<std::optional<std::int64_t>, limit> distances{};
        distances[from] = 0;
        for (unsigned round = 0; round < 8; ++round) {
            bool changed = false;
            for (const auto& [a, b, delta] : std::span(edges).first(used)) {
                if (!distances[a]) continue;
                const auto d = checked_add(*distances[a], delta, 64);
                if (d && (!distances[b] || *d < *distances[b])) {
                    distances[b] = d;
                    changed = true;
                }
            }
            if (!changed) break;
        }
        return distances[to];
    }

    std::optional<bool> related(BinaryOperation operation, ValueId left,
                                ValueId right) const {
        const auto opposite = negated_comparison(operation);
        bool has_left = false;
        bool has_right = false;
        for (const auto& relation : relations_) {
            has_left |= relation.left == left || relation.right == left;
            has_right |= relation.left == right || relation.right == right;
            auto known = relation.operation;
            if (relation.left == right && relation.right == left) {
                known = swapped_comparison(known);
            } else if (relation.left != left || relation.right != right) {
                continue;
            }
            if (implies(known, operation)) return true;
            if (implies(known, opposite)) return false;
        }
        if (!has_left || !has_right || relations_.size() < 2) return std::nullopt;

        // Walk only facts connected to the queried value, at most as many
        // steps as the path search. Keep the operation in the state so a
        // weak path can be reconsidered if another path proves strict order.
        struct Step {
            ValueId value;
            BinaryOperation operation;
        };
        std::array<Step, 8> reached{{{left, BinaryOperation::Equal}}};
        std::size_t count = 1;
        for (std::size_t index = 0; index < count; ++index) {
            const auto step = reached[index];
            for (const auto& relation : relations_) {
                auto next = relation.right;
                auto known = relation.operation;
                if (relation.right == step.value) {
                    next = relation.left;
                    known = swapped_comparison(known);
                } else if (relation.left != step.value) {
                    continue;
                }
                if (next == left) continue;
                const auto combined = compose(step.operation, known);
                if (!combined) continue;
                if (next == right) {
                    if (implies(*combined, operation)) return true;
                    if (implies(*combined, opposite)) return false;
                    continue;
                }
                const auto end = reached.begin() + count;
                if (count < reached.size() &&
                    std::none_of(reached.begin(), end, [&](const Step& seen) {
                        return seen.value == next && seen.operation == *combined;
                    })) {
                    reached[count++] = {next, *combined};
                }
            }
        }
        return std::nullopt;
    }

    std::optional<bool> decide_at(ValueId id, unsigned depth) {
        if (depth > depth_limit) return std::nullopt;
        if (const auto found = chosen_.find(id.value); found != chosen_.end()) {
            return decide_at(found->second, depth + 1);
        }
        const auto& value = function_.values[id.value];
        if (value.kind == ValueKind::ConstantInteger) {
            return (value.integer | value.integer_high) != 0;
        }
        if (integer_comparison(value)) {
            if (const auto truth =
                    related(value.binary, value.operands[0], value.operands[1])) {
                return truth;
            }
            const auto left = evaluate(value.operands[0], depth + 1);
            const auto right = evaluate(value.operands[1], depth + 1);
            if (!left || !right || left->bits != right->bits) {
                return std::nullopt;
            }
            return compare(value.binary, *left, *right);
        }
        if (value.kind == ValueKind::Binary && boolean(value) &&
            value.operands.size() == 2 &&
            (value.binary == BinaryOperation::BitAnd ||
             value.binary == BinaryOperation::BitOr ||
             value.binary == BinaryOperation::BitXor)) {
            const auto left = decide_at(value.operands[0], depth + 1);
            const auto right = decide_at(value.operands[1], depth + 1);
            switch (value.binary) {
            case BinaryOperation::BitAnd:
                if ((left && !*left) || (right && !*right)) return false;
                if (left && right) return true;
                return std::nullopt;
            case BinaryOperation::BitOr:
                if ((left && *left) || (right && *right)) return true;
                if (left && right) return false;
                return std::nullopt;
            default:
                if (left && right) return *left != *right;
                return std::nullopt;
            }
        }
        const auto bounds = evaluate(id, depth + 1);
        if (!bounds) return std::nullopt;
        if (bounds->umin > 0) return true;
        if (bounds->umax == 0) return false;
        return std::nullopt;
    }

    // The value ID holds a value within NARROWED from here on; so do the
    // values it reinterprets, extends, or offsets by a constant.
    void restrict(ValueId id, const Bounds& narrowed, unsigned depth) {
        if (const auto found = chosen_.find(id.value); found != chosen_.end()) {
            const auto current = evaluate(id, 0);
            if (!current || current->bits != narrowed.bits) return;
            const auto met = meet(*current, narrowed);
            if (!met) {
                infeasible_ = true;
                return;
            }
            known_[id.value] = *met;
            invalidate_bounds();
            if (depth < 4) restrict(found->second, *met, depth + 1);
            return;
        }
        const auto current = evaluate(id, 0);
        if (!current || current->bits != narrowed.bits) return;
        const auto met = meet(*current, narrowed);
        if (!met) {
            infeasible_ = true;
            return;
        }
        const auto& value = function_.values[id.value];
        if (value.kind == ValueKind::ConstantInteger) return;
        known_[id.value] = *met;
        invalidate_bounds();
        if (depth >= 4 || value.operands.empty()) return;
        const auto source = value.operands[0];
        const auto source_bits =
            integer_bits(function_.values[source.value].type);
        if (source_bits == 0) return;
        if (value.kind == ValueKind::Cast && value.operands.size() == 1) {
            if (value.cast == CastOperation::ZeroExtend &&
                source_bits <= met->bits) {
                if (met->umin > unsigned_max(source_bits)) {
                    infeasible_ = true;
                    return;
                }
                restrict(source,
                         unsigned_bounds(source_bits, met->umin,
                                         std::min(met->umax,
                                                  unsigned_max(source_bits))),
                         depth + 1);
            } else if (value.cast == CastOperation::SignExtend &&
                       source_bits <= met->bits) {
                const auto low = std::max(met->smin, signed_min(source_bits));
                const auto high = std::min(met->smax, signed_max(source_bits));
                if (low > high) {
                    infeasible_ = true;
                    return;
                }
                restrict(source, signed_bounds(source_bits, low, high),
                         depth + 1);
            } else if (value.cast == CastOperation::Reinterpret &&
                       source_bits == met->bits) {
                restrict(source, *met, depth + 1);
            }
            return;
        }
        // Each operand is at most its bitwise OR in unsigned order. A
        // shared sign test on (a | b) thus makes both operands nonnegative.
        if (value.kind == ValueKind::Binary && value.binary == BinaryOperation::BitOr &&
            value.operands.size() == 2 && met->umax < unsigned_max(met->bits)) {
            for (const auto part : value.operands) {
                if (integer_bits(function_.values[part.value].type) == met->bits)
                    restrict(part, unsigned_bounds(met->bits, 0, met->umax), depth + 1);
            }
            return;
        }
        if (value.kind != ValueKind::Binary || value.operands.size() != 2 ||
            (value.binary != BinaryOperation::Add &&
             value.binary != BinaryOperation::Subtract) ||
            source_bits != met->bits) {
            return;
        }
        // Invert x +/- c modulo the width when the unsigned preimage is
        // contiguous. In signed order use non-wrapping endpoints.
        const auto& addend = function_.values[value.operands[1].value];
        if (addend.kind != ValueKind::ConstantInteger) return;
        const auto bits = met->bits;
        const auto constant = addend.integer & unsigned_max(bits);
        const auto base = evaluate(source, 0);
        if (!base) return;
        const bool add = value.binary == BinaryOperation::Add;
        auto result = full_bounds(bits);
        const auto top = unsigned_max(bits);
        if (add ? base->umax <= top - constant : base->umin >= constant) {
            result.umin = add ? (met->umin > constant ? met->umin - constant : 0U)
                              : std::min(met->umin, top - constant) + constant;
            result.umax = add ? (met->umax > constant ? met->umax - constant : 0U)
                              : std::min(met->umax, top - constant) + constant;
        } else if (modular_preimages_) {
            const auto offset = add ? -constant : constant;
            const auto lo = (met->umin + offset) & top;
            const auto hi = (met->umax + offset) & top;
            if (lo <= hi) {
                result.umin = lo;
                result.umax = hi;
            }
        }
        const auto signed_constant = as_signed(constant, bits);
        const auto low = add ? checked_add(base->smin, signed_constant, bits)
                             : checked_subtract(base->smin, signed_constant, bits);
        const auto high = add ? checked_add(base->smax, signed_constant, bits)
                              : checked_subtract(base->smax, signed_constant, bits);
        if (low && high) {
            const auto from = add ? checked_subtract(met->smin, signed_constant, bits)
                                  : checked_add(met->smin, signed_constant, bits);
            const auto to = add ? checked_subtract(met->smax, signed_constant, bits)
                                : checked_add(met->smax, signed_constant, bits);
            if (from && to) {
                result.smin = *from;
                result.smax = *to;
            }
        }
        if (normalize(result)) restrict(source, result, depth + 1);
    }

    void refine(BinaryOperation operation, ValueId left_id, ValueId right_id) {
        using B = BinaryOperation;
        switch (operation) {
        case B::UnsignedGreater:
        case B::UnsignedGreaterEqual:
        case B::SignedGreater:
        case B::SignedGreaterEqual:
            refine(swapped_comparison(operation), right_id, left_id);
            return;
        default: break;
        }
        const auto left_bounds = evaluate(left_id, 0);
        const auto right_bounds = evaluate(right_id, 0);
        if (!left_bounds || !right_bounds ||
            left_bounds->bits != right_bounds->bits) {
            return;
        }
        auto left = *left_bounds;
        auto right = *right_bounds;
        const auto bits = left.bits;
        switch (operation) {
        case B::UnsignedLess:
            if (right.umax == 0 || left.umin == unsigned_max(bits)) {
                infeasible_ = true;
                return;
            }
            left.umax = std::min(left.umax, right.umax - 1U);
            right.umin = std::max(right.umin, left.umin + 1U);
            break;
        case B::UnsignedLessEqual:
            left.umax = std::min(left.umax, right.umax);
            right.umin = std::max(right.umin, left.umin);
            break;
        case B::SignedLess:
            if (right.smax == signed_min(bits) ||
                left.smin == signed_max(bits)) {
                infeasible_ = true;
                return;
            }
            left.smax = std::min(left.smax, right.smax - 1);
            right.smin = std::max(right.smin, left.smin + 1);
            break;
        case B::SignedLessEqual:
            left.smax = std::min(left.smax, right.smax);
            right.smin = std::max(right.smin, left.smin);
            break;
        case B::Equal: {
            const auto both = meet(left, right);
            if (!both) {
                infeasible_ = true;
                return;
            }
            left = right = *both;
            break;
        }
        case B::NotEqual: {
            if (exact(right)) {
                const auto narrowed = exclude(left, right.umin);
                if (!narrowed) {
                    infeasible_ = true;
                    return;
                }
                left = *narrowed;
            }
            if (exact(*left_bounds)) {
                const auto narrowed = exclude(right, left_bounds->umin);
                if (!narrowed) {
                    infeasible_ = true;
                    return;
                }
                right = *narrowed;
            }
            break;
        }
        default: return;
        }
        if (!normalize(left) || !normalize(right)) {
            infeasible_ = true;
            return;
        }
        restrict(left_id, left, 0);
        restrict(right_id, right, 0);
    }

    // Before wide legalization, && and || can still have a boolean PHI.
    // The short-circuit arm passes a constant. If it contradicts TRUTH,
    // the other arm and the edge entering it must both have executed.
    bool assume_short_circuit(const ManagedValue& phi, bool truth, unsigned depth) {
        if (!short_circuit_budget_ || phi.incoming.size() != 2) return false;
        for (unsigned side = 0; side < 2; ++side) {
            const auto stop = phi.incoming[side];
            const auto next = phi.incoming[1 - side];
            const auto& constant = function_.values[stop.value.value];
            if (constant.kind != ValueKind::ConstantInteger ||
                ((constant.integer | constant.integer_high) != 0) == truth) continue;
            const auto& rhs = function_.blocks[next.predecessor.value];
            if (rhs.predecessors.size() != 1 || rhs.predecessors.front() != stop.predecessor ||
                rhs.terminator.kind != TerminatorKind::Branch || rhs.terminator.successors.size() != 1) continue;
            const auto merge = rhs.terminator.successors.front();
            const auto& bypass = function_.blocks[stop.predecessor.value].terminator.successors;
            if (merge == stop.predecessor || !dominators_.dominates(stop.predecessor, merge) ||
                std::ranges::find(bypass, merge) == bypass.end()) continue;
            if (const auto edge = edge_fact(function_, stop.predecessor, next.predecessor)) {
                --short_circuit_budget_;
                assume_at(edge->first, edge->second, depth + 1);
                assume_at(next.value, truth, depth + 1);
                return true;
            }
        }
        return false;
    }

    void assume_at(ValueId id, bool truth, unsigned depth) {
        if (depth > 8) return;
        // Source truth conversion often compares an existing boolean to
        // zero. Strip such tests without consuming the PHI or edge budget.
        for (unsigned i = 0; i < 4; ++i) {
            const auto& test = function_.values[id.value];
            if (test.kind != ValueKind::Binary || test.operands.size() != 2 ||
                (test.binary != BinaryOperation::Equal && test.binary != BinaryOperation::NotEqual))
                break;
            const auto& zero = function_.values[test.operands[1].value];
            if (!boolean(function_.values[test.operands[0].value]) ||
                zero.kind != ValueKind::ConstantInteger || zero.integer || zero.integer_high) break;
            truth = truth != (test.binary == BinaryOperation::Equal);
            id = test.operands[0];
        }
        if (const auto found = chosen_.find(id.value); found != chosen_.end()) {
            assume_at(found->second, truth, depth + 1);
            return;
        }
        const auto& value = function_.values[id.value];
        if (value.kind == ValueKind::ConstantInteger) {
            if (((value.integer | value.integer_high) != 0) != truth) {
                infeasible_ = true;
            }
            return;
        }
        if (value.kind == ValueKind::Phi && boolean(value) && assume_short_circuit(value, truth, depth))
            return;
        if (integer_comparison(value)) {
            const auto operation = truth ? value.binary : negated_comparison(value.binary);
            assume_order(operation, value.operands[0], value.operands[1]);
            return;
        }
        if (value.kind == ValueKind::Binary && boolean(value) &&
            value.operands.size() == 2) {
            if ((value.binary == BinaryOperation::BitAnd && truth) ||
                (value.binary == BinaryOperation::BitOr && !truth)) {
                assume_at(value.operands[0], truth, depth + 1);
                assume_at(value.operands[1], truth, depth + 1);
                return;
            }
        }
        if (value.kind == ValueKind::Unary &&
            value.unary == UnaryOperation::IsZero && value.operands.size() == 1) {
            restrict_zero(value.operands[0], truth);
            return;
        }
        if (value.kind == ValueKind::Cast && value.operands.size() == 1 &&
            (value.cast == CastOperation::ZeroExtend ||
             value.cast == CastOperation::SignExtend ||
             value.cast == CastOperation::Reinterpret)) {
            assume_at(value.operands[0], truth, depth + 1);
        }
        restrict_zero(id, !truth);
    }

    // Value ID is zero, or nonzero.
    void restrict_zero(ValueId id, bool zero) {
        const auto current = evaluate(id, 0);
        if (!current) return;
        if (zero) {
            restrict(id, exact_bounds(0, current->bits), 0);
            return;
        }
        if (const auto narrowed = exclude(*current, 0)) {
            restrict(id, *narrowed, 0);
        } else {
            infeasible_ = true;
        }
    }

    const ManagedFunction& function_;
    const hir::Module& module_;
    const DominatorTree& dominators_;
    std::optional<hir::TypeId> bool_type_;
    const ArgumentBounds* arguments_;
    const ReturnBounds* returns_;
    bool incoming_edges_;
    bool modular_preimages_{};
    std::unordered_map<std::uint32_t, Bounds> known_;
    std::unordered_map<std::uint32_t, ValueId> chosen_;
    std::vector<Relation> relations_;
    std::optional<bool> arithmetic_guard_;
    struct OffsetFact { ValueId left; BinaryOperation op; ValueId base; std::uint64_t offset; };
    std::vector<OffsetFact> offset_facts_;
    // One shared bound across both recursive arms of a boolean expression.
    unsigned short_circuit_budget_{};
    std::uint64_t generation_{};
    std::unordered_map<std::uint32_t, Memo> memo_;
    std::vector<Memo> indexed_;
    bool infeasible_{};
    std::unique_ptr<RangeContext> plain_;

public:
    // Paths through nearby branches often share their outer guards.
    // A threading path starts without phi choices or offset guards.
    // The last assume() invalidates memoized bounds. Only the constraints
    // on the preceding edges can carry over to that final query.
    struct Prefix {
        std::array<EdgeFacts::Fact, EdgeFacts::limit - 1> facts;
        std::size_t count{};
        decltype(known_) known;
        decltype(relations_) relations;
        bool infeasible;
    };

    void seed(const EdgeFacts& path, std::vector<Prefix>& prefixes) {
        reset_path();
        if (path.count < 4) return path.assume(*this);
        const auto& facts = path.facts;
        const auto saved = std::ranges::find_if(prefixes, [&](const Prefix& prefix) {
            return prefix.count == path.count - 1 &&
                   std::equal(prefix.facts.begin(), prefix.facts.begin() + prefix.count, facts.begin() + 1);
        });
        if (saved != prefixes.end()) {
            known_ = saved->known;
            relations_ = saved->relations;
            infeasible_ = saved->infeasible;
        } else {
            for (auto i = path.count; i > 1; --i) assume(facts[i - 1].first, facts[i - 1].second);
            // A backedge may have seeded a separate context whose answers
            // depend on the remaining recursion depth. Recompute such paths.
            if (!plain_ && offset_facts_.empty() && chosen_.empty()) {
                // Keep a bounded window of recent paths, independent of CFG size.
                if (prefixes.size() == 4) prefixes.erase(prefixes.begin());
                auto& prefix = prefixes.emplace_back();
                prefix.count = path.count - 1;
                std::copy_n(facts.begin() + 1, prefix.count, prefix.facts.begin());
                prefix.known = known_;
                prefix.relations = relations_;
                prefix.infeasible = infeasible_;
            }
        }
        assume(facts.front().first, facts.front().second);
    }
};

// The outcome of the conditional branch that ends PREDECESSOR on its edge to
// SUCCESSOR, when the edge is the branch's only one to SUCCESSOR.
std::optional<std::pair<ValueId, bool>> edge_fact(
    const ManagedFunction& function, BlockId predecessor, BlockId successor) {
    const auto& terminator = function.blocks[predecessor.value].terminator;
    if (terminator.kind != TerminatorKind::ConditionalBranch ||
        !terminator.value || terminator.successors.size() != 2 ||
        terminator.successors[0] == terminator.successors[1]) {
        return std::nullopt;
    }
    if (terminator.successors[0] == successor) {
        return std::pair{*terminator.value, true};
    }
    if (terminator.successors[1] == successor) {
        return std::pair{*terminator.value, false};
    }
    return std::nullopt;
}

// The facts of the branch edges that every path to BLOCK takes: the edge
// into each dominator, BLOCK included, that is its only predecessor's. The
// nearest eight count, so that a chain of tests costs linear time.
EdgeFacts dominating_edges(const ManagedFunction& function, const DominatorTree& dominators,
                           BlockId block, DominatingEdgeIndex* edges) {
    EdgeFacts path;
    auto& [facts, count] = path;
    std::vector<BlockId> skipped;
    std::optional<BlockId> at = block;
    while (at && count < facts.size()) {
        const auto& predecessors = function.blocks[at->value].predecessors;
        const auto fact = predecessors.size() == 1
            ? edge_fact(function, predecessors.front(), *at) : std::nullopt;
        if (fact) {
            facts[count++] = *fact;
            for (const auto id : skipped) (*edges)[id.value] = at;
            skipped.clear();
        } else if (edges) {
            skipped.push_back(*at);
            if (const auto next = edges->find(at->value); next != edges->end()) {
                at = next->second;
                continue;
            }
        }
        at = dominators.immediate_dominator(*at);
    }
    for (const auto id : skipped) (*edges)[id.value] = std::nullopt;
    return path;
}

void EdgeFacts::assume(RangeContext& context) const {
    for (auto i = count; i > 0; --i) context.assume(facts[i - 1].first, facts[i - 1].second);
}

void assume_dominating_edges(RangeContext& context, const ManagedFunction& function,
                             const DominatorTree& dominators, BlockId block,
                             DominatingEdgeIndex* edges) {
    dominating_edges(function, dominators, block, edges).assume(context);
}

// Subscript lowering puts the failing branch in a dedicated block. The
// marker belongs to the trap, since value numbering can share its comparison
// with ordinary code and CFG cleanup can move the branch.
std::optional<ValueId> array_check(const ManagedFunction& function, BlockId id) {
    const auto& term = function.blocks[id.value].terminator;
    if (term.kind != TerminatorKind::ConditionalBranch || !term.value ||
        term.successors.size() != 2) return std::nullopt;
    const auto& trap = function.blocks[term.successors[1].value];
    if (trap.terminator.kind != TerminatorKind::Trap || trap.values.size() != 1 ||
        !function.values[trap.values.front().value].array_bounds_trap) {
        return std::nullopt;
    }
    return term.value;
}

void remove_array_check(ManagedFunction& function, BlockId id) {
    auto& term = function.blocks[id.value].terminator;
    auto& trap = function.blocks[term.successors[1].value];
    std::erase(trap.predecessors, id);
    std::erase_if(function.effects[trap.effect.value].incoming,
                  [&](const EffectIncoming& incoming) { return incoming.predecessor == id; });
    term.kind = TerminatorKind::Branch;
    term.value.reset();
    term.successors.resize(1);
}

ValueId append_value(ManagedFunction& function, ManagedValue value) {
    value.id = {static_cast<std::uint32_t>(function.values.size())};
    const auto id = value.id;
    function.values.push_back(std::move(value));
    return id;
}

struct BoundsLoop {
    BlockId preheader;
    BlockId header;
    BlockId body;
    ValueId index;
    ValueId initial;
    ValueId bound;
    unsigned bits;
    std::uint64_t step;
    bool signed_order;
    bool descending;
    bool inclusive;
};

std::optional<BoundsLoop> bounds_loop(const ManagedFunction& function,
                                     const hir::Module& module,
                                     const NaturalLoop& natural) {
    if (!natural.preheader || natural.latches.size() != 1) return std::nullopt;
    const auto& term = function.blocks[natural.header.value].terminator;
    if (term.kind != TerminatorKind::ConditionalBranch || !term.value) return std::nullopt;
    const bool continues = natural.blocks.contains(term.successors[0].value);
    if (natural.blocks.contains(term.successors[1].value) == continues) return std::nullopt;

    const auto& test = function.values[term.value->value];
    if (test.kind != ValueKind::Binary || test.operands.size() != 2) return std::nullopt;
    auto order = continues ? test.binary : negated_comparison(test.binary);
    auto index = test.operands[0];
    auto bound = test.operands[1];
    const auto& header_values = function.blocks[natural.header.value].values;
    auto is_phi = [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::Phi &&
               std::ranges::find(header_values, id) != header_values.end();
    };
    if (!is_phi(index)) {
        std::swap(index, bound);
        order = swapped_comparison(order);
        if (!is_phi(index)) return std::nullopt;
    }
    using B = BinaryOperation;
    const bool descending = order == B::SignedGreater || order == B::SignedGreaterEqual ||
                            order == B::UnsignedGreater || order == B::UnsignedGreaterEqual;
    if (!descending && order != B::SignedLess && order != B::SignedLessEqual &&
        order != B::UnsignedLess && order != B::UnsignedLessEqual) return std::nullopt;
    const bool signed_order = order == B::SignedLess || order == B::SignedLessEqual ||
                              order == B::SignedGreater || order == B::SignedGreaterEqual;
    const bool inclusive = order == B::SignedLessEqual || order == B::UnsignedLessEqual ||
                           order == B::SignedGreaterEqual || order == B::UnsignedGreaterEqual;

    const auto& phi = function.values[index.value];
    const auto bits = range_integer_bits(module, phi.type);
    if (bits == 0 || bits > 64 ||
        range_integer_bits(module, function.values[bound.value].type) != bits ||
        phi.incoming.size() != 2) return std::nullopt;
    const auto initial = std::ranges::find(phi.incoming, *natural.preheader, &PhiIncoming::predecessor);
    const auto carried = std::ranges::find(phi.incoming, natural.latches.front(),
                                           &PhiIncoming::predecessor);
    if (initial == phi.incoming.end() || carried == phi.incoming.end()) return std::nullopt;
    const auto& next = function.values[carried->value.value];
    if (next.kind != ValueKind::Binary || next.operands.size() != 2 ||
        (next.binary != B::Add && next.binary != B::Subtract) ||
        range_integer_bits(module, next.type) != bits) return std::nullopt;
    auto offset = next.operands[1];
    if (next.operands[0] != index) {
        if (next.binary != B::Add || next.operands[1] != index) return std::nullopt;
        offset = next.operands[0];
    }
    const auto& amount = function.values[offset.value];
    if (amount.kind != ValueKind::ConstantInteger) return std::nullopt;
    auto step = amount.integer & unsigned_max(bits);
    if (descending != (next.binary == B::Subtract)) step = -step & unsigned_max(bits);
    if (step == 0 || step > static_cast<std::uint64_t>(signed_max(bits))) return std::nullopt;
    const auto body = term.successors[continues ? 0 : 1];
    if (function.blocks[body.value].predecessors != std::vector{natural.header}) return std::nullopt;
    return BoundsLoop{*natural.preheader, natural.header, body, index, initial->value,
                      bound, bits, step, signed_order, descending, inclusive};
}

// The continuing edge bounds the current induction value. If every taken
// step also fits, its initial value bounds the opposite end on every visit.
bool assume_induction_order(RangeContext& context, const ManagedFunction& function,
                            const hir::Module& module, const DominatorTree& dom,
                            const NaturalLoop& natural, BlockId block, DominatingEdgeIndex& edges) {
    const auto loop = bounds_loop(function, module, natural);
    if (!loop || !dom.dominates(loop->body, block)) return false;
    const auto margin = loop->step - (loop->inclusive ? 0 : 1);
    if (margin) {
        RangeContext entry(function, module, dom);
        assume_dominating_edges(entry, function, dom, loop->preheader, &edges);
        const auto bound = entry.bounds(loop->bound);
        if (!bound || entry.infeasible()) return false;
        const auto top = unsigned_max(loop->bits);
        const auto sign_bit = std::uint64_t{1} << (loop->bits - 1);
        const auto low = loop->signed_order ? as_unsigned(bound->smin, loop->bits) ^ sign_bit : bound->umin;
        const auto high = loop->signed_order ? as_unsigned(bound->smax, loop->bits) ^ sign_bit : bound->umax;
        if (loop->descending ? low < margin : high > top - margin) return false;
    }
    const auto le = loop->signed_order ? BinaryOperation::SignedLessEqual : BinaryOperation::UnsignedLessEqual;
    context.assume_order(le, loop->descending ? loop->index : loop->initial,
                         loop->descending ? loop->initial : loop->index);
    return true;
}

// Build a guard with only constants, casts and integer comparisons. Temps
// live in the value table until committed, so the existing range evaluator
// can price and prove the same expression that would run at the preheader.
class BoundsGuard {
public:
    BoundsGuard(ManagedFunction& function, const hir::Module& module, const UseLists& uses,
                const DominatorTree& dom, const BoundsLoop& loop)
        : function_(function), module_(module), uses_(uses), dom_(dom), loop_(loop),
          context_(function, module, dom), start_(function.values.size()),
          location_(function.blocks[loop.preheader.value].location),
          bool_type_(*module.builtin(BuiltinType::Bool)) {
        context_.use_modular_preimages();
        assume_dominating_edges(context_, function, dom, loop.preheader);
    }

    ~BoundsGuard() { if (!committed_) function_.values.resize(start_); }

    bool add_check(ValueId id) {
        using B = BinaryOperation;
        const auto check = function_.values[id.value];
        if (check.kind != ValueKind::Binary ||
            (check.binary != B::UnsignedLess && check.binary != B::UnsignedLessEqual) ||
            check.operands.size() != 2) return false;
        const auto index = check.operands[0];
        const auto type = function_.values[index.value].type;
        const auto width = range_integer_bits(module_, type);
        auto base = index;
        while (base != loop_.index) {
            const auto& cast = function_.values[base.value];
            if (cast.kind != ValueKind::Cast || cast.operands.size() != 1) return false;
            const auto from = range_integer_bits(module_, function_.values[cast.operands[0].value].type);
            const auto to = range_integer_bits(module_, cast.type);
            if (!(cast.cast == CastOperation::Reinterpret && from == to) &&
                !(cast.cast == CastOperation::ZeroExtend && from < to) &&
                !(cast.cast == CastOperation::SignExtend && from < to && loop_.signed_order)) {
                return false;
            }
            base = cast.operands[0];
        }
        if (width < loop_.bits || width > 64) return false;
        const auto initial = available(loop_.initial);
        const auto bound = available(loop_.bound);
        const auto limit = available(check.operands[1]);
        if (!initial || !bound || !limit) return false;
        const auto iv_type = function_.values[loop_.index.value].type;

        // The initial value starts on the safe side of the range. The
        // continuing test keeps the other endpoint on the safe side.
        if (loop_.signed_order) {
            if (loop_.descending) {
                require(B::SignedGreaterEqual, *bound,
                        constant(iv_type, loop_.inclusive ? 0 : unsigned_max(loop_.bits)));
            } else {
                require(B::SignedGreaterEqual, *initial, constant(iv_type, 0));
            }
        }

        const auto upper = loop_.descending ? *initial : *bound;
        const auto upper_wide = widen(upper, type);
        const bool strict = check.binary == B::UnsignedLess &&
                            (loop_.descending || loop_.inclusive);
        require(strict ? B::UnsignedLess : B::UnsignedLessEqual, upper_wide, *limit);

        // Comparing the endpoints is insufficient if the update can wrap
        // and re-enter the range on the opposite side of the machine limit.
        const auto margin = loop_.step - (loop_.inclusive ? 0 : 1);
        if (margin == 0) return true;
        if (loop_.descending) {
            // The signed lower endpoint is at least zero on every entered
            // iteration, and a step of at most signed_max cannot underflow.
            if (!loop_.signed_order)
                require(B::UnsignedGreaterEqual, *bound, constant(iv_type, margin));
        } else {
            const auto max = loop_.signed_order
                ? static_cast<std::uint64_t>(signed_max(loop_.bits))
                : unsigned_max(loop_.bits);
            const auto extent = context_.bounds(*limit);
            if (!extent || extent->umax > max - margin)
                require(loop_.signed_order ? B::SignedLessEqual : B::UnsignedLessEqual,
                        *bound, constant(iv_type, max - margin));
        }
        return true;
    }

    [[nodiscard]] std::size_t tests() const { return pending_.size(); }
    [[nodiscard]] bool impossible() const { return impossible_; }

    ValueId commit() {
        // Only materialize expressions of the predicates that remain.
        auto& values = function_.blocks[loop_.preheader.value].values;
        std::unordered_set<std::uint32_t> kept;
        const auto keep = [&](auto&& self, ValueId id) -> void {
            if (id.value < start_ || !kept.insert(id.value).second) return;
            for (const auto operand : function_.values[id.value].operands) self(self, operand);
            values.push_back(id);
        };
        for (const auto test : pending_) keep(keep, test);
        auto guard = pending_.front();
        for (const auto test : std::span(pending_).subspan(1)) {
            guard = binary(BinaryOperation::BitAnd, guard, test);
            values.push_back(guard);
        }
        committed_ = true;
        return guard;
    }

private:
    std::optional<ValueId> available(ValueId id, unsigned depth = 0) {
        if (depth == 16) return std::nullopt;
        const auto owner = uses_.definition_block(id);
        if (owner && dom_.dominates(*owner, loop_.preheader)) return id;
        const auto value = function_.values[id.value];
        if (value.kind == ValueKind::ConstantInteger) return constant(value.type, value.integer);
        if (value.kind != ValueKind::Cast || value.operands.size() != 1) return std::nullopt;
        switch (value.cast) {
        case CastOperation::ZeroExtend: case CastOperation::SignExtend:
        case CastOperation::Reinterpret: case CastOperation::Truncate: break;
        default: return std::nullopt;
        }
        if (range_integer_bits(module_, value.type) > 64 || value.effect_output) return std::nullopt;
        const auto operand = available(value.operands.front(), depth + 1);
        if (!operand) return std::nullopt;
        return convert(value.cast, *operand, value.type);
    }

    ValueId constant(hir::TypeId type, std::uint64_t integer) {
        for (const auto id : generated_) {
            const auto& value = function_.values[id.value];
            if (value.kind == ValueKind::ConstantInteger && value.type == type &&
                value.integer == integer) return id;
        }
        ManagedValue value;
        value.location = location_;
        value.type = type;
        value.integer = integer;
        const auto id = append_value(function_, std::move(value));
        generated_.push_back(id);
        return id;
    }

    ValueId widen(ValueId id, hir::TypeId type) {
        const auto source = function_.values[id.value].type;
        if (source == type) return id;
        // On an entered, accepted iteration the relevant endpoints are
        // nonnegative in the loop's order. Sign extension also keeps a
        // negative signed endpoint from passing a small unsigned extent.
        const auto cast = range_integer_bits(module_, source) == range_integer_bits(module_, type) ? CastOperation::Reinterpret
                        : loop_.signed_order ? CastOperation::SignExtend : CastOperation::ZeroExtend;
        return convert(cast, id, type);
    }

    ValueId convert(CastOperation cast, ValueId id, hir::TypeId type) {
        for (const auto existing : generated_) {
            const auto& value = function_.values[existing.value];
            if (value.kind == ValueKind::Cast && value.type == type &&
                value.cast == cast && value.operands.front() == id) return existing;
        }
        auto conversion = make_cast(function_, module_, type, cast, id);
        conversion.location = location_;
        const auto result = append_value(function_, std::move(conversion));
        generated_.push_back(result);
        return result;
    }

    ValueId binary(BinaryOperation operation, ValueId left, ValueId right) {
        ManagedValue result;
        result.location = location_;
        result.type = bool_type_;
        result.kind = ValueKind::Binary;
        result.binary = operation;
        result.operands = {left, right};
        return append_value(function_, std::move(result));
    }

    void require(BinaryOperation operation, ValueId left, ValueId right) {
        for (const auto id : pending_) {
            const auto& test = function_.values[id.value];
            if (test.binary == operation && test.operands[0] == left &&
                test.operands[1] == right) return;
        }
        const auto id = binary(operation, left, right);
        if (context_.proves_order(id)) return;
        impossible_ |= context_.decide(id) == false;
        pending_.push_back(id);
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    const UseLists& uses_;
    const DominatorTree& dom_;
    const BoundsLoop& loop_;
    RangeContext context_;
    std::size_t start_;
    SourceLocation location_;
    hir::TypeId bool_type_;
    std::vector<ValueId> generated_;
    std::vector<ValueId> pending_;
    bool impossible_{};
    bool committed_{};
};

struct BoundsVersion {
    std::vector<BlockId> blocks;
    std::vector<BlockId> checks;
    BlockId exit;
    std::vector<BlockId> exiting;
    std::vector<ValueId> live_outs;
};

std::optional<BoundsVersion> plan_bounds_version(const ManagedFunction& function,
                                                 const NaturalLoop& natural,
                                                 const BoundsLoop& loop,
                                                 const UseLists& uses,
                                                 const DominatorTree& dom,
                                                 unsigned budget) {
    BoundsVersion plan;
    if (std::ranges::any_of(function.labels, [&](const ManagedLabel& label) {
            return natural.blocks.contains(label.block.value);
        })) return std::nullopt;
    std::optional<BlockId> exit;
    for (const auto& block : function.blocks) {
        if (!natural.blocks.contains(block.id.value)) continue;
        plan.blocks.push_back(block.id);
        const bool check = array_check(function, block.id).has_value();
        if (check) plan.checks.push_back(block.id);
        if (block.terminator.kind != TerminatorKind::Branch &&
            block.terminator.kind != TerminatorKind::ConditionalBranch) return std::nullopt;
        if (block.terminator.kind == TerminatorKind::ConditionalBranch && !check) {
            if (budget == 0) return std::nullopt;
            --budget;
        }
        for (std::size_t i = 0; i < block.terminator.successors.size(); ++i) {
            const auto target = block.terminator.successors[i];
            if (natural.blocks.contains(target.value)) continue;
            if (check && i == 1) continue;
            if (exit && *exit != target) return std::nullopt;
            exit = target;
            if (std::ranges::find(plan.exiting, block.id) == plan.exiting.end())
                plan.exiting.push_back(block.id);
        }
        for (const auto id : block.values) {
            switch (function.values[id.value].kind) {
            case ValueKind::ConstantInteger: case ValueKind::ConstantFloating: case ValueKind::Phi:
                continue;
            case ValueKind::PatchValue: case ValueKind::VariadicState: case ValueKind::MachineInstruction:
            case ValueKind::DynamicStackSave: case ValueKind::DynamicAlloca: case ValueKind::DynamicStackRestore:
            case ValueKind::ReturnAddress: case ValueKind::StackAddress:
                return std::nullopt;
            default:
                if (budget == 0) return std::nullopt;
                --budget;
                break;
            }
        }
    }
    if (!exit || plan.checks.empty()) return std::nullopt;
    plan.exit = *exit;
    const auto all_loop_predecessors =
        function.blocks[exit->value].predecessors.size() == plan.exiting.size();
    for (const auto block : plan.blocks) {
        for (const auto id : function.blocks[block.value].values) {
            for (const auto& use : uses.uses(id)) {
                if (natural.blocks.contains(use.block.value)) continue;
                // UseLists places a phi read on its predecessor edge.
                // Reads on the copied exit edges are added with those edges.
                if (!all_loop_predecessors || !dom.dominates(*exit, use.block) ||
                    std::ranges::any_of(plan.exiting, [&](BlockId from) {
                        return !dom.dominates(block, from);
                    })) return std::nullopt;
                plan.live_outs.push_back(id);
                break;
            }
        }
    }
    // A top-tested loop can have a break to its normal exit, but never
    // enter its body except through the successful header test.
    if (std::ranges::any_of(plan.checks, [&](BlockId check) {
            return !dom.dominates(loop.body, check);
        })) return std::nullopt;
    return plan;
}

BlockId append_edge_block(ManagedFunction& function, BlockId from, BlockId to) {
    const auto& predecessor = function.blocks[from.value];
    const BlockId id{static_cast<std::uint32_t>(function.blocks.size())};
    const EffectId effect{static_cast<std::uint32_t>(function.effects.size())};
    const auto location = predecessor.terminator.location;
    function.effects.push_back({effect, location, EffectKind::Phi, {}, {},
                                {{from, predecessor.terminator.effect}}});
    function.blocks.push_back({id, location, {}, {from},
                               {TerminatorKind::Branch, location, {}, {to}, effect}, effect});
    return id;
}

void version_bounds_loop(ManagedFunction& function, const BoundsLoop& loop,
                         const BoundsVersion& plan, const UseLists& uses, ValueId guard) {
    const auto slow = append_edge_block(function, loop.preheader, loop.header);
    const auto fast = append_edge_block(function, loop.preheader, loop.header);
    const auto entry_effect = function.blocks[loop.preheader.value].terminator.effect;
    const auto slow_effect = function.blocks[slow.value].effect;
    const auto fast_effect = function.blocks[fast.value].effect;

    // Allocate IDs before copying any backedges or phi arguments.
    std::unordered_map<std::uint32_t, BlockId> blocks{{loop.preheader.value, fast}};
    std::unordered_map<std::uint32_t, ValueId> values;
    std::unordered_map<std::uint32_t, EffectId> effects{{entry_effect.value, fast_effect}};
    auto next_block = static_cast<std::uint32_t>(function.blocks.size());
    auto next_value = static_cast<std::uint32_t>(function.values.size());
    auto next_effect = static_cast<std::uint32_t>(function.effects.size());
    std::vector<EffectId> copied_effects;
    const auto reserve_effect = [&](EffectId id) {
        effects.emplace(id.value, EffectId{next_effect++});
        copied_effects.push_back(id);
    };
    for (const auto id : plan.blocks) {
        blocks.emplace(id.value, BlockId{next_block++});
        const auto& block = function.blocks[id.value];
        reserve_effect(block.effect);
        for (const auto value_id : block.values) {
            values.emplace(value_id.value, ValueId{next_value++});
            if (const auto effect = function.values[value_id.value].effect_output)
                reserve_effect(*effect);
        }
    }
    const auto map_block = [&](BlockId id) {
        const auto found = blocks.find(id.value);
        return found == blocks.end() ? id : found->second;
    };
    const auto map_value = [&](ValueId id) {
        const auto found = values.find(id.value);
        return found == values.end() ? id : found->second;
    };
    const auto map_effect = [&](EffectId id) {
        const auto found = effects.find(id.value);
        return found == effects.end() ? id : found->second;
    };
    for (const auto id : copied_effects) {
        auto effect = function.effects[id.value];
        effect.id = map_effect(id);
        if (effect.input) effect.input = map_effect(*effect.input);
        if (effect.operation) effect.operation = map_value(*effect.operation);
        for (auto& incoming : effect.incoming) {
            incoming.predecessor = map_block(incoming.predecessor);
            incoming.effect = map_effect(incoming.effect);
        }
        function.effects.push_back(std::move(effect));
    }
    for (const auto id : plan.blocks) {
        auto block = function.blocks[id.value];
        block.id = map_block(id);
        block.effect = map_effect(block.effect);
        for (auto& value_id : block.values) {
            auto value = function.values[value_id.value];
            value.id = value_id = map_value(value.id);
            for (auto& operand : value.operands) operand = map_value(operand);
            for (auto& argument : value.call_arguments)
                if (argument.value) argument.value = map_value(*argument.value);
            for (auto& incoming : value.incoming) {
                incoming.predecessor = map_block(incoming.predecessor);
                incoming.value = map_value(incoming.value);
            }
            if (value.effect_input) value.effect_input = map_effect(*value.effect_input);
            if (value.effect_output) value.effect_output = map_effect(*value.effect_output);
            function.values.push_back(std::move(value));
        }
        for (auto& predecessor : block.predecessors) predecessor = map_block(predecessor);
        auto& term = block.terminator;
        if (term.value) term.value = map_value(*term.value);
        term.effect = map_effect(term.effect);
        for (auto& successor : term.successors) successor = map_block(successor);
        if (std::ranges::find(plan.checks, id) != plan.checks.end()) {
            term.kind = TerminatorKind::Branch;
            term.value.reset();
            term.successors.resize(1);
        }
        copy_debug_bindings(function, id, block, 0, map_value);
        function.blocks.push_back(std::move(block));
    }

    auto& preheader = function.blocks[loop.preheader.value].terminator;
    preheader.kind = TerminatorKind::ConditionalBranch;
    preheader.value = guard;
    preheader.successors = {fast, slow};
    function.blocks[fast.value].terminator.successors = {map_block(loop.header)};
    auto& header = function.blocks[loop.header.value];
    std::ranges::replace(header.predecessors, loop.preheader, slow);
    for (auto& incoming : function.effects[header.effect.value].incoming)
        if (incoming.predecessor == loop.preheader) incoming = {slow, slow_effect};
    for (const auto id : header.values)
        for (auto& incoming : function.values[id.value].incoming)
            if (incoming.predecessor == loop.preheader) incoming.predecessor = slow;

    // Dedicated exit edges keep the hot loop in the form consumed by the
    // vectorizer. The original exit joins the values and effects of both.
    std::unordered_map<std::uint32_t, BlockId> exits;
    for (const auto from : plan.exiting) {
        const auto copy = map_block(from);
        const auto edge = append_edge_block(function, copy, plan.exit);
        auto& successors = function.blocks[copy.value].terminator.successors;
        std::ranges::replace(successors, plan.exit, edge);
        exits.emplace(from.value, edge);
        auto& exit = function.blocks[plan.exit.value];
        exit.predecessors.push_back(edge);
        function.effects[exit.effect.value].incoming.push_back(
            {edge, function.blocks[edge.value].terminator.effect});
        for (const auto id : exit.values) {
            auto& incoming = function.values[id.value].incoming;
            const auto original = std::ranges::find(incoming, from, &PhiIncoming::predecessor);
            if (original != incoming.end()) incoming.push_back({edge, map_value(original->value)});
        }
    }
    auto& exit = function.blocks[plan.exit.value];
    for (const auto id : plan.live_outs) {
        ManagedValue phi;
        phi.kind = ValueKind::Phi;
        phi.location = exit.location;
        phi.type = function.values[id.value].type;
        for (const auto from : plan.exiting) {
            phi.incoming.push_back({from, id});
            phi.incoming.push_back({exits.at(from.value), map_value(id)});
        }
        const auto merged = append_value(function, std::move(phi));
        exit.values.insert(exit.values.begin(), merged);
        for (const auto& use : uses.uses(id)) {
            if (use.block != loop.preheader && blocks.contains(use.block.value)) continue;
            if (use.kind == UseKind::Terminator) {
                function.blocks[use.block.value].terminator.value = merged;
                continue;
            }
            auto& user = function.values[use.user->value];
            switch (use.kind) {
            case UseKind::Operand: user.operands[use.index] = merged; break;
            case UseKind::CallArgument: user.call_arguments[use.index].value = merged; break;
            case UseKind::PhiIncoming: user.incoming[use.index].value = merged; break;
            case UseKind::Terminator: break;
            }
        }
    }
    // A source value defined in the old loop is unavailable after a fast
    // exit. Bindings inside either loop have already been projected.
    for (auto& binding : function.debug_bindings) {
        if (binding.value && values.contains(binding.value->value) &&
            !blocks.contains(binding.block.value)) binding.value.reset();
    }
}

bool prove_array_checks(ManagedFunction& function, const hir::Module& module) {
    const DominatorTree dom(function);
    DominatingEdgeIndex edges;
    std::vector<BlockId> proved;
    std::vector<BlockId> unresolved;
    for (const auto& block : function.blocks) {
        const auto check = array_check(function, block.id);
        if (!check || !dom.reachable(block.id)) continue;
        RangeContext context(function, module, dom);
        context.use_modular_preimages();
        assume_dominating_edges(context, function, dom, block.id, &edges);
        (context.proves_order(*check) ? proved : unresolved).push_back(block.id);
    }
    if (!unresolved.empty()) {
        const LoopForest forest(function, dom);
        const UseLists uses(function);
        for (const auto block : unresolved) {
            auto innermost = forest.innermost_loop(block);
            while (innermost) {
                const auto& natural = forest.loops()[*innermost];
                innermost = natural.parent;
                const auto loop = bounds_loop(function, module, natural);
                if (!loop || !dom.dominates(loop->body, block)) continue;
                BoundsGuard guard(function, module, uses, dom, *loop);
                if (!guard.add_check(*array_check(function, block)) || guard.tests() != 0) continue;
                proved.push_back(block);
                break;
            }
        }
    }
    for (const auto block : proved) remove_array_check(function, block);
    if (!proved.empty()) prune_unreachable_blocks(function);
    return !proved.empty();
}

bool version_array_checks(ManagedFunction& function, const hir::Module& module,
                          const CompilerOptions& options) {
    if (options.optimize_for != OptimizationGoal::Speed || options.peel_limit == 0)
        return false;
    bool changed = false;
    std::unordered_set<std::uint32_t> tried;
    for (bool retry = true; retry;) {
        retry = false;
        const DominatorTree dom(function);
        const LoopForest forest(function, dom);
        const UseLists uses(function);
        for (const auto& natural : forest.loops()) {
            if (!natural.children.empty() || !tried.insert(natural.header.value).second) continue;
            const auto loop = bounds_loop(function, module, natural);
            if (!loop) continue;
            // Reuse the complete-peel copy budget. The guard must amortize
            // within the first few iterations through the check sites.
            const auto plan = plan_bounds_version(function, natural, *loop, uses, dom,
                                                  options.peel_limit);
            if (!plan) continue;
            BoundsGuard guard(function, module, uses, dom, *loop);
            if (!std::ranges::all_of(plan->checks, [&](BlockId check) {
                    return guard.add_check(*array_check(function, check));
                }) || guard.impossible() || guard.tests() == 0 ||
                guard.tests() > 2 * plan->checks.size()) continue;
            const auto condition = guard.commit();
            version_bounds_loop(function, *loop, *plan, uses, condition);
            changed = retry = true;
            break;
        }
    }
    return changed;
}

// A jump-threading path: the edge from SOURCE's successor SUCCESSOR runs
// BLOCKS, whose branches the path decides, and continues at TARGET.
struct ThreadPath {
    BlockId source;
    std::size_t successor{};
    std::vector<BlockId> blocks;
    BlockId target;
};

class JumpThreader {
    // A thread starts a new CFG and a new index. Even without a CFG
    // change, binding a result can change the operands of a saved guard.
    class EntryRanges {
    public:
        EntryRanges(const ManagedFunction& function, const hir::Module& module,
                    const DominatorTree& dominators)
            : function_(function), dominators_(dominators), context_(function, module, dominators) {}

        RangeContext& at(BlockId block) {
            context_.seed(dominating_edges(function_, dominators_, block, &edges_), prefixes_);
            return context_;
        }
        void invalidate_prefixes() { prefixes_.clear(); }
    private:
        const ManagedFunction& function_;
        const DominatorTree& dominators_;
        RangeContext context_;
        DominatingEdgeIndex edges_;
        std::vector<RangeContext::Prefix> prefixes_;
    };

public:
    JumpThreader(ManagedFunction& function, const hir::Module& module,
                 unsigned limit)
        : function_(function), module_(module), limit_(limit) {}

    struct Costs {
        const ManagedModule& module;
        const Subtarget& subtarget;
        const CompilerOptions& options;
        std::vector<std::uint64_t> frequency;
    };

    bool run(Costs costs) {
        bool changed = false;
        // Each thread removes a decided branch from one path; the bound
        // keeps a function from growing without end.
        for (unsigned threads = 0; threads <= 32; ++threads) {
            const DominatorTree dominators(function_);
            EntryRanges ranges(function_, module_, dominators);
            if (fold_decided_branches(dominators, ranges)) changed = true;
            if (threads == 32) break;
            const LoopForest loops(function_, dominators);
            const UseLists uses(function_);
            costs.frequency.clear();
            const auto path = find(dominators, loops, uses, costs, ranges);
            if (!path) {
                changed |= specialize_returns(dominators, uses, costs, ranges);
                break;
            }
            apply(*path, Copy::Path,
                  kept_values(*path, uses, costs.options.floating_environment).values);
            prune_unreachable_blocks(function_);
            changed = true;
        }
        return changed;
    }

    // Keep the backedges and their effects in place. An entry copy gets
    // exactly the PHI and effect inputs of the original incoming edge.
    std::optional<BlockId> copy_entry_test(const NaturalLoop& loop, BlockId test, ManagedFunction& trial) {
        const auto can_copy = [&](BlockId id) {
            const auto& block = function_.blocks[id.value];
            return duplicable(block) && std::ranges::all_of(block.values, [&](ValueId v) {
                const auto& op = function_.values[v.value];
                if (!op.effect_input) return true;
                return !op.partial_update_read && !op.copy_out_read &&
                       (op.kind == ValueKind::Load || op.kind == ValueKind::GlobalLoad ||
                        op.kind == ValueKind::PointerLoad || op.kind == ValueKind::IndexedLoad);
            });
        };
        if (!can_copy(loop.header) || (test != loop.header && !can_copy(test))) return {};
        trial = function_;
        JumpThreader threader(trial, module_, limit_);
        auto entry = *loop.preheader;
        if (test != loop.header) {
            const BlockId guard{static_cast<std::uint32_t>(trial.blocks.size())};
            threader.apply({entry, 0, {loop.header}, test}, Copy::Decided);
            entry = guard;
        }
        const BlockId copy{static_cast<std::uint32_t>(trial.blocks.size())};
        threader.apply({entry, 0, {test}, {}}, Copy::Branch);
        return copy;
    }

    // After rotation, the latch tests the trip bound and the header tests
    // an invariant. A predecessor of the latch may already know the latter.
    bool thread_latches(Costs costs) {
        bool changed = false;
        for (unsigned n = 0; n < 32; ++n) {
            const DominatorTree dominators(function_);
            const LoopForest forest(function_, dominators);
            if (forest.loops().empty()) break;
            const UseLists uses(function_);
            if (!thread_one_latch(dominators, forest, uses)) {
                costs.frequency.clear();
                if (!reducible_control_flow(function_, dominators)) break;
                if (!thread_boolean_header(dominators, forest, uses, costs)) {
                    if (costs.options.optimize_for == OptimizationGoal::Size ||
                        costs.options.optimize_for == OptimizationGoal::MinimumSize) break;
                    for (const auto& loop : forest.loops()) {
                        for (auto id : function_.blocks[loop.header.value].values) {
                            const auto& v = function_.values[id.value];
                            if (v.kind == ValueKind::Phi && range_integer_bits(module_, v.type) &&
                                thread_state(loop, dominators, id, costs)) return true;
                        }
                    }
                    break;
                }
            }
            changed = true;
        }
        return changed;
    }

private:
    struct StateTest {
        BlockId block;
        // Continue to the next test on this edge. Without a constant the
        // other edge is an exit which must survive in every copy.
        unsigned next;
        std::optional<std::uint64_t> equal;
        unsigned match;
    };

    // Switches are still equality ladders here. Walk past trip tests,
    // including tests of the state itself, but never past a fork in the
    // loop body on a different value.
    std::vector<StateTest> dispatch(const NaturalLoop& loop, ValueId state) const {
        std::vector<StateTest> tests;
        unsigned cases = 0;
        auto at = loop.header;
        for (;;) {
            const auto& block = function_.blocks[at.value];
            const auto& term = block.terminator;
            if (term.kind != TerminatorKind::ConditionalBranch || !term.value ||
                term.successors[0] == term.successors[1]) break;
            const auto inside = [&](unsigned side) {
                return loop.blocks.contains(term.successors[side].value);
            };
            const auto& check = function_.values[term.value->value];
            std::optional<std::uint64_t> equal;
            const unsigned match = check.binary == BinaryOperation::NotEqual;
            if (check.kind == ValueKind::Binary && (match || check.binary == BinaryOperation::Equal)) {
                const auto side = check.operands[1] == state ? 1U : 0U;
                const auto& literal = function_.values[check.operands[1 - side].value];
                if (check.operands[side] == state && literal.kind == ValueKind::ConstantInteger)
                    equal = literal.integer;
            }
            unsigned next = 1 - match;
            if (inside(0) != inside(1) && !cases) {
                next = inside(0) ? 0 : 1;
            } else {
                if (!equal) break;
                if (++cases > 8) return {};
            }
            if (tests.size() == 12 || labeled(at) || !duplicable(block) ||
                std::ranges::any_of(tests, [&](const auto& t) { return t.block == at; })) return {};
            tests.push_back({at, next, equal, match});
            at = term.successors[next];
            if (!inside(next) || function_.blocks[at.value].predecessors.size() != 1) break;
        }
        if (cases < 3) return {};
        return tests;
    }

    struct StatePath {
        struct Step {
            BlockId block;
            unsigned edge;
            bool decided;
        };
        std::uint64_t state;
        std::vector<BlockId> sources;
        std::vector<Step> steps;
    };

    // Walk backwards through unconditional joins, choosing PHI arguments
    // on their own edges. A case which leaves the state alone is itself
    // proof of its value if its equality edge dominates the assignment.
    bool thread_state(const NaturalLoop& loop, const DominatorTree& dom,
                      ValueId state, Costs& costs) {
        const auto tests = dispatch(loop, state);
        if (tests.empty()) return false;
        std::vector<StatePath> paths;
        std::vector<BlockId> suffix;
        unsigned edges = 0;
        const auto on_path = [&](BlockId id) {
            return std::ranges::find(suffix, id) != suffix.end() ||
                std::ranges::any_of(tests, [&](const auto& t) { return t.block == id; });
        };
        const auto collect = [&](auto&& self, BlockId join, ValueId value) -> void {
            const auto& block = function_.blocks[join.value];
            if (suffix.size() > 4 || edges > 24 || block.predecessors.size() > 32) return;
            const auto& incoming = function_.values[value.value];
            const bool choose = incoming.kind == ValueKind::Phi &&
                                std::ranges::find(block.values, value) != block.values.end();
            for (const auto source : block.predecessors) {
                if (on_path(source)) continue;
                const auto& from = function_.blocks[source.value];
                const auto& term = from.terminator;
                if (term.kind != TerminatorKind::Branch &&
                    (term.kind != TerminatorKind::ConditionalBranch ||
                     term.successors[0] == term.successors[1])) continue;
                auto argument = value;
                if (choose) {
                    const auto arg = std::ranges::find(incoming.incoming, source, &PhiIncoming::predecessor);
                    if (arg == incoming.incoming.end()) continue;
                    argument = arg->value;
                }
                const auto& v = function_.values[argument.value];
                std::optional<std::uint64_t> constant;
                if (v.kind == ValueKind::ConstantInteger) {
                    constant = v.integer;
                } else if (argument == state) {
                    for (const auto& test : tests) {
                        if (!test.equal || test.next == test.match) continue;
                        const auto entry = function_.blocks[test.block.value].terminator.successors[test.match];
                        if (function_.blocks[entry.value].predecessors.size() == 1 &&
                            dom.dominates(entry, source)) constant = test.equal;
                    }
                } else if (v.kind == ValueKind::Phi && loop.blocks.contains(source.value) &&
                           term.kind == TerminatorKind::Branch && !labeled(source) && duplicable(from)) {
                    suffix.push_back(source);
                    self(self, source, argument);
                    suffix.pop_back();
                }
                if (!constant) continue;
                if (++edges > 24) return;
                // The rest of the path is determined by this join (all
                // intervening edges are unconditional) and the new state.
                const auto group = std::ranges::find_if(paths, [&](const StatePath& path) {
                    return path.state == *constant && path.steps.front().block == join;
                });
                if (group != paths.end()) {
                    group->sources.push_back(source);
                    continue;
                }
                StatePath path{*constant, {source}, {}};
                for (auto id : std::views::reverse(suffix)) path.steps.push_back({id, 0, false});
                for (const auto& test : tests) {
                    auto side = test.next;
                    if (test.equal) side = *test.equal == *constant ? test.match : 1 - test.match;
                    path.steps.push_back({test.block, side, test.equal.has_value()});
                    if (side != test.next) break;
                }
                paths.push_back(std::move(path));
            }
        };
        collect(collect, loop.header, state);
        if (paths.size() < 2 || edges > 24) return false;

        // Charge the copied prefix once per group. Allow two instructions
        // per decided test, capped by a range check and indexed dispatch.
        // Weigh that saving by visits per function entry.
        if (costs.frequency.empty())
            costs.frequency = block_frequencies(costs.module, function_, module_, 1U << 20);
        std::uint64_t growth = 0;
        UInt128 benefit{};
        unsigned copies = 0;
        for (const auto& path : paths) {
            unsigned saved = 0, branches = 0;
            std::vector<ValueId> copied;
            for (const auto& step : path.steps) {
                if (++copies > 192) return false;
                const auto& block = function_.blocks[step.block.value];
                if (step.decided) ++saved;
                else if (block.terminator.kind == TerminatorKind::ConditionalBranch) ++branches;
                for (auto id : block.values) {
                    const auto kind = function_.values[id.value].kind;
                    if (kind != ValueKind::Phi && kind != ValueKind::ConstantInteger &&
                        !(step.decided && block.terminator.value == id)) copied.push_back(id);
                }
            }
            const auto charge = branches + estimated_sequence_instructions(
                function_, module_, costs.subtarget, costs.options, copied);
            const auto credit = std::min(saved * 2, 4U);
            if (charge > limit_ * credit) return false;
            growth += charge;
            const auto bound = costs.frequency[path.steps.front().block.value];
            std::uint64_t visits = 0;
            for (auto source : path.sources)
                visits += std::min(bound - visits, costs.frequency[source.value]);
            benefit = add(benefit, multiply(visits, credit * limit_));
        }
        // One static budget per transition, even on profiled hot loops.
        if (growth > 24ULL * limit_ || benefit == UInt128{} ||
            benefit < multiply(growth, costs.frequency[function_.entry.value])) return false;

        // Plan before changing dominance. Copy a block at a time so the
        // usual SSA updater also repairs loop-carried arguments and the
        // effects and PHIs on each surviving exit.
        for (const auto& path : paths) {
            auto from = path.sources.front();
            auto others = std::span(path.sources).subspan(1);
            const auto first = path.steps.front().block;
            std::size_t edge = function_.blocks[from.value].terminator.successors.front() != first;
            for (const auto& step : path.steps) {
                const auto target = function_.blocks[step.block.value].terminator.successors[step.edge];
                BlockId clone{static_cast<std::uint32_t>(function_.blocks.size())};
                apply({from, edge, {step.block}, target},
                      step.decided ? Copy::Decided : Copy::Branch, {}, others);
                others = {};
                from = clone;
                edge = step.decided ? 0 : step.edge;
            }
        }
        prune_unreachable_blocks(function_);
        return true;
    }

    bool thread_one_latch(const DominatorTree& dom, const LoopForest& forest,
                          const UseLists& uses) {
        for (const auto& loop : forest.loops()) {
            for (const auto back : loop.latches) {
                if (thread_backedge(dom, loop, uses, back)) return true;
            }
        }
        return false;
    }

    // `moved` is a latch that only the threaded edge enters: its copy takes
    // its place, and the header's phis move to the block behind the test.
    // Nothing but the test reads `tested`.
    bool fits_loop_thread(const NaturalLoop& loop, std::span<const BlockId> blocks,
                          const std::unordered_set<std::uint32_t>& tested,
                          const UseLists& uses, std::optional<BlockId> moved) const {
        std::size_t cost = 0;
        for (const auto id : blocks) {
            const auto& block = function_.blocks[id.value];
            if (labeled(id) || !duplicable(block)) return false;
            if (id == moved) continue;
            // The copied trip-test branch.
            if (id != blocks.back() && block.terminator.kind == TerminatorKind::ConditionalBranch) ++cost;
            for (const auto value : block.values) {
                const auto kind = function_.values[value.value].kind;
                if (kind == ValueKind::ConstantInteger || kind == ValueKind::ConstantFloating ||
                    tested.contains(value.value) ||
                    (kind == ValueKind::Phi && moved && id == loop.header && loop.latches.size() == 1))
                    continue;
                if (kind != ValueKind::Phi) ++cost;
                // A use beyond the copies needs their value merged with
                // the original. An existing phi can take another input.
                const auto& reads = uses.uses(value);
                if (std::any_of(reads.begin(), reads.end(), [&](const ValueUse& use) {
                    return use.kind != UseKind::PhiIncoming &&
                           std::find(blocks.begin(), blocks.end(), use.block) == blocks.end();
                })) ++cost;
                if (cost > limit_) return false;
            }
        }
        return true;
    }

    bool thread_backedge(const DominatorTree& dom, const NaturalLoop& loop,
                         const UseLists& uses, BlockId back) {
        // A top-tested loop has a jump from its latch to the bound
        // test. Rotation puts the bound test in the latch itself, or an
        // earlier thread leaves a jump past it to a header's own test.
        const bool top = function_.blocks[back.value].terminator.kind == TerminatorKind::Branch;
        if (top && thread_invariant(dom, loop, uses, back, {}, loop.header)) return true;
        const auto trip = top ? loop.header : back;
        const auto& bound = function_.blocks[trip.value].terminator;
        if (bound.kind != TerminatorKind::ConditionalBranch) return false;
        const std::size_t side = loop.blocks.contains(bound.successors[0].value) ? 0 : 1;
        if (!loop.blocks.contains(bound.successors[side].value) ||
            loop.blocks.contains(bound.successors[1 - side].value)) return false;
        const auto guard = bound.successors[side];
        return guard != trip && thread_invariant(dom, loop, uses, back, trip, guard);
    }

    // Leads an edge into the latch `back` through copies of it, of the
    // bound test `trip`, and of `guard`, to the successor of `guard` that
    // the edge's source has already passed in this pass.
    bool thread_invariant(const DominatorTree& dom, const NaturalLoop& loop, const UseLists& uses,
                          BlockId back, std::optional<BlockId> trip, BlockId guard) {
        const auto& latch = function_.blocks[back.value];
        const auto& test = function_.blocks[guard.value].terminator;
        if (guard == back || latch.predecessors.empty() ||
            test.kind != TerminatorKind::ConditionalBranch || !test.value ||
            test.successors[0] == test.successors[1]) return false;
        const auto moved = latch.predecessors.size() == 1 ? std::optional(back) : std::nullopt;
        // The outcome holds in the next pass when the guard computes it
        // from values of an earlier block alone.
        const auto invariant = [&](auto&& self, ValueId id, unsigned depth) -> bool {
            const auto owner = uses.definition_block(id);
            const auto& value = function_.values[id.value];
            if (!owner) return false;
            if ((dom.dominates(*owner, loop.header) && *owner != loop.header) ||
                value.kind == ValueKind::ConstantInteger) return true;
            return depth && *owner == guard &&
                (value.kind == ValueKind::Binary || value.kind == ValueKind::Unary ||
                 value.kind == ValueKind::Cast) &&
                std::ranges::all_of(value.operands, [&](ValueId operand) {
                    return self(self, operand, depth - 1);
                });
        };
        if (!invariant(invariant, *test.value, 3)) return false;
        std::unordered_set<std::uint32_t> tested;
        const auto only_tested = [&](auto&& self, ValueId id) -> void {
            if (uses.definition_block(id) != guard || function_.values[id.value].kind == ValueKind::Phi ||
                !std::ranges::all_of(uses.uses(id), [&](const ValueUse& use) {
                    return use.kind == UseKind::Terminator ? use.block == guard
                                                           : use.user && tested.contains(use.user->value);
                })) return;
            tested.insert(id.value);
            for (const auto operand : function_.values[id.value].operands) self(self, operand);
        };
        only_tested(only_tested, *test.value);
        std::vector<BlockId> blocks{back};
        if (trip && *trip != back) blocks.push_back(*trip);
        blocks.push_back(guard);
        if (!fits_loop_thread(loop, blocks, tested, uses, moved)) return false;
        for (const auto source : latch.predecessors) {
            if (std::find(blocks.begin(), blocks.end(), source) != blocks.end()) continue;
            const auto& term = function_.blocks[source.value].terminator;
            if (term.kind != TerminatorKind::Branch &&
                (term.kind != TerminatorKind::ConditionalBranch ||
                 term.successors[0] == term.successors[1])) continue;
            for (const auto target : test.successors) {
                // The outcome of this edge dominates SOURCE. Only an
                // invariant SSA predicate also holds in the next pass.
                if (!loop.blocks.contains(target.value) ||
                    function_.blocks[target.value].predecessors.size() != 1 ||
                    !dom.dominates(target, source)) continue;
                auto from = source;
                std::size_t edge = term.successors[0] == back ? 0 : 1;
                for (const auto block : blocks) {
                    const BlockId clone{static_cast<std::uint32_t>(function_.blocks.size())};
                    const auto& successors = function_.blocks[block.value].terminator.successors;
                    const std::size_t next = block == trip && successors[0] != guard;
                    apply({from, edge, {block}, target},
                          block == guard ? Copy::Decided : Copy::Branch);
                    from = clone;
                    edge = next;
                }
                if (moved) prune_unreachable_blocks(function_);
                return true;
            }
        }
        return false;
    }

    // A decided branch also fixes the boolean read by its stores,
    // conversions, and outgoing phi arguments on this continuation.
    void bind_truth(BlockId block_id, ValueId predicate, bool truth, BlockId target,
                    bool fold_branch) {
        auto& block = function_.blocks[block_id.value];
        const ValueId constant{static_cast<std::uint32_t>(function_.values.size())};
        const auto bool_type = module_.builtin(BuiltinType::Bool);
        bool used = fold_branch;
        if (function_.values[predicate.value].type == bool_type) {
            const auto bind = [&](ValueId& operand) {
                if (operand == predicate) {
                    operand = constant;
                    used = true;
                }
            };
            for (const auto id : block.values) {
                auto& value = function_.values[id.value];
                for (auto& operand : value.operands) bind(operand);
                for (auto& argument : value.call_arguments)
                    if (argument.value) bind(*argument.value);
            }
            for (const auto id : function_.blocks[target.value].values)
                for (auto& incoming : function_.values[id.value].incoming)
                    if (incoming.predecessor == block_id) bind(incoming.value);
        }
        if (!used) return;
        ManagedValue value;
        value.location = function_.values[predicate.value].location;
        value.type = *bool_type;
        value.kind = ValueKind::ConstantInteger;
        value.integer = truth;
        const auto id = append_value(std::move(value));
        const auto first = std::ranges::find_if(block.values, [&](ValueId v) {
            return function_.values[v.value].kind != ValueKind::Phi;
        });
        block.values.insert(first, id);
        if (fold_branch) block.terminator.value = id;
    }

    // Replaces a condition that the facts of the edges dominating its
    // branch decide with a constant, which branch folding then removes.
    bool fold_decided_branches(const DominatorTree& dominators, EntryRanges& ranges) {
        bool changed = false;
        const auto bool_type = module_.builtin(BuiltinType::Bool);
        if (!bool_type) return false;
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            const BlockId block{static_cast<std::uint32_t>(index)};
            const auto& terminator = function_.blocks[index].terminator;
            if (!dominators.reachable(block) ||
                terminator.kind != TerminatorKind::ConditionalBranch ||
                !terminator.value || terminator.successors.size() != 2 ||
                terminator.successors[0] == terminator.successors[1] ||
                function_.values[terminator.value->value].kind ==
                    ValueKind::ConstantInteger) {
                continue;
            }
            const auto truth = ranges.at(block).decide(*terminator.value);
            if (!truth) continue;
            bind_truth(block, *terminator.value, *truth,
                       terminator.successors[*truth ? 0 : 1], true);
            ranges.invalidate_prefixes();
            changed = true;
        }
        return changed;
    }

    bool labeled(BlockId block) const {
        return std::any_of(function_.labels.begin(), function_.labels.end(),
                           [&](const ManagedLabel& label) {
                               return label.block == block;
                           });
    }

    // Whether the block's values may be copied onto a path: no call,
    // atomic, volatile access, dynamic-stack operation, machine
    // instruction, or other value with an identity of its own, and no
    // effect from another block.
    bool duplicable(const ManagedBlock& block) const {
        std::unordered_set<std::uint32_t> effects;
        const auto has_effect = [&](EffectId id) {
            return id == block.effect || effects.contains(id.value);
        };
        for (const auto id : block.values) {
            const auto& value = function_.values[id.value];
            if (value.is_volatile_access || value.rare->patch_sink ||
                !value.call_arguments.empty()) {
                return false;
            }
            switch (value.kind) {
            case ValueKind::Phi:
            case ValueKind::ConstantInteger:
            case ValueKind::ConstantFloating:
            case ValueKind::FunctionAddress:
            case ValueKind::SlotAddress:
            case ValueKind::GlobalAddress:
            case ValueKind::IndexedAddress:
            case ValueKind::Unary:
            case ValueKind::Binary:
            case ValueKind::Cast:
            case ValueKind::Select:
            case ValueKind::Splat:
            case ValueKind::ExtractElement:
            case ValueKind::InsertElement:
            case ValueKind::Load:
            case ValueKind::Store:
            case ValueKind::PointerLoad:
            case ValueKind::PointerStore:
            case ValueKind::IndexedLoad:
            case ValueKind::GlobalLoad:
            case ValueKind::GlobalStore:
            case ValueKind::LifetimeStart:
            case ValueKind::LifetimeEnd:
                break;
            case ValueKind::Intrinsic:
                if (value.intrinsic == IntrinsicOperation::Expect ||
                    floating_intrinsic_operation(value.intrinsic) ||
                    bit_intrinsic_operation(value.intrinsic)) {
                    break;
                }
                return false;
            default: return false;
            }
            if (value.effect_input && !has_effect(*value.effect_input)) {
                return false;
            }
            if (value.effect_output) effects.insert(value.effect_output->value);
        }
        return has_effect(block.terminator.effect);
    }

    // Whether BLOCK heads a natural loop that contains MEMBER.
    static bool loop_contains(const LoopForest& loops, BlockId header,
                              BlockId member) {
        return std::any_of(loops.loops().begin(), loops.loops().end(),
                           [&](const NaturalLoop& loop) {
                               return loop.header == header &&
                                      loop.blocks.contains(member.value);
                           });
    }

    static bool header(const LoopForest& loops, BlockId block) {
        return std::any_of(loops.loops().begin(), loops.loops().end(),
                           [&](const NaturalLoop& loop) {
                               return loop.header == block;
                           });
    }

    // A shortcut may leave any number of enclosing loops. It must still
    // reach every enclosing header of its target through the original entry.
    static bool enters_loop(const LoopForest& loops, BlockId source, BlockId target) {
        return std::ranges::any_of(loops.loops(), [&](const NaturalLoop& loop) {
            return loop.blocks.contains(target.value) && !loop.blocks.contains(source.value);
        });
    }

    struct KeptValues {
        std::unordered_set<std::uint32_t> values;
        // The values read after the path, which the original blocks and the
        // copies then pass in new phis.
        unsigned merged{};
    };

    // The operations that copies of the path's blocks keep: stores and the
    // operations whose values a later block, a phi of the target, or another
    // kept operation reads. Lifetime markers are effects too: each copy must
    // start and end the same objects as its original on that path. The
    // conditions of the decided branches, and what only they read, are not
    // copied.
    KeptValues kept_values(const ThreadPath& path, const UseLists& uses,
                           const floating::Environment& environment) const {
        std::unordered_set<std::uint32_t> blocks;
        for (const auto block : path.blocks) blocks.insert(block.value);
        const auto on_path = [&](ValueId id) {
            const auto definition = uses.definition_block(id);
            return definition && blocks.contains(definition->value);
        };
        // The value each phi of a path block takes on the path's edge.
        std::unordered_map<std::uint32_t, ValueId> chosen;
        for (std::size_t index = 0; index < path.blocks.size(); ++index) {
            const auto previous =
                index == 0 ? path.source : path.blocks[index - 1];
            for (const auto id :
                 function_.blocks[path.blocks[index].value].values) {
                for (const auto& incoming : function_.values[id.value].incoming) {
                    if (incoming.predecessor == previous) {
                        chosen.emplace(id.value, incoming.value);
                    }
                }
            }
        }
        std::unordered_set<std::uint32_t> kept;
        std::vector<ValueId> pending;
        const auto keep = [&](ValueId id) {
            if (on_path(id) && kept.insert(id.value).second) {
                pending.push_back(id);
            }
        };
        unsigned merged{};
        for (const auto block : path.blocks) {
            for (const auto id : function_.blocks[block.value].values) {
                // Strict floating operations can raise without an effect edge.
                const auto& value = function_.values[id.value];
                if (value.effect_output || traps_in_place(value, function_, module_, environment)) {
                    keep(id);
                }
                const auto& value_uses = uses.uses(id);
                if (std::any_of(value_uses.begin(), value_uses.end(),
                                [&](const ValueUse& use) {
                                    return !blocks.contains(use.block.value);
                                })) {
                    keep(id);
                    // The edge around a phi passes the value the phi took.
                    if (function_.values[id.value].kind != ValueKind::Phi) ++merged;
                }
            }
        }
        // The target's phis take what they take from the last block from
        // the last copy as well.
        for (const auto id : function_.blocks[path.target.value].values) {
            const auto& value = function_.values[id.value];
            if (value.kind != ValueKind::Phi) continue;
            for (const auto& incoming : value.incoming) {
                if (incoming.predecessor == path.blocks.back()) {
                    keep(incoming.value);
                }
            }
        }
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            const auto& value = function_.values[id.value];
            if (value.kind == ValueKind::Phi) {
                if (const auto found = chosen.find(id.value);
                    found != chosen.end()) {
                    keep(found->second);
                }
                continue;
            }
            for (const auto operand : value.operands) keep(operand);
        }
        return {std::move(kept), merged};
    }

    // Scale the target's duplication budget by the fraction of visits to the
    // join that take this continuation. Use block counts to bound edge heat.
    bool pays_for_copy(std::uint64_t growth, BlockId source, BlockId join, BlockId target,
                       Costs& costs) const {
        if (!growth) return true;
        if (growth > limit_ || costs.options.optimize_for == OptimizationGoal::Size ||
            costs.options.optimize_for == OptimizationGoal::MinimumSize) return false;
        if (costs.frequency.empty())
            costs.frequency = block_frequencies(costs.module, function_, module_, 1U << 20);
        const auto runs = std::min({costs.frequency[source.value], costs.frequency[join.value],
                                    costs.frequency[target.value]});
        return profitable_thread_growth(growth, runs, costs.frequency[join.value],
                                        costs.subtarget, costs.options);
    }

    // Split a loop-carried boolean test between its entry and latch. The
    // one continuing successor becomes the header; a dedicated edge from
    // the entry copy supplies its preheader even when the loop has other exits.
    bool thread_boolean_header(const DominatorTree& dom, const LoopForest& loops,
                               const UseLists& uses, Costs& costs) {
        for (const auto& loop : loops.loops()) {
            if (!loop.preheader || loop.latches.size() != 1) continue;
            const auto header = loop.header;
            const auto& block = function_.blocks[header.value];
            const auto& term = block.terminator;
            if (term.kind != TerminatorKind::ConditionalBranch || !term.value ||
                term.effect != block.effect || block.predecessors.size() != 2 || labeled(header)) continue;
            const auto side = loop.blocks.contains(term.successors[0].value) ? 0U : 1U;
            const auto body = term.successors[side];
            if (body == header || labeled(body) || !loop.blocks.contains(body.value) ||
                loop.blocks.contains(term.successors[1 - side].value) ||
                function_.blocks[body.value].predecessors != std::vector<BlockId>{header}) continue;
            auto tested = *term.value;
            bool inverted = false;
            const auto& test = function_.values[tested.value];
            if (test.kind == ValueKind::Unary && test.unary == UnaryOperation::IsZero) {
                tested = test.operands[0];
                inverted = true;
            } else if (test.kind == ValueKind::Binary && test.operands.size() == 2 &&
                       (test.binary == BinaryOperation::Equal || test.binary == BinaryOperation::NotEqual)) {
                const auto& zero = function_.values[test.operands[1].value];
                if (zero.kind != ValueKind::ConstantInteger || zero.integer || zero.integer_high) continue;
                tested = test.operands[0];
                inverted = test.binary == BinaryOperation::Equal;
            }
            const auto& phi = function_.values[tested.value];
            if (phi.kind != ValueKind::Phi || uses.definition_block(tested) != header ||
                std::ranges::any_of(block.values, [&](ValueId id) {
                    const auto kind = function_.values[id.value].kind;
                    return id != term.value && kind != ValueKind::Phi && kind != ValueKind::ConstantInteger;
                })) continue;
            if (std::ranges::any_of(uses.uses(tested), [&](const ValueUse& use) {
                    if (use.block == header) return false;
                    if (!use.user || !uses.uses(*use.user).empty()) return true;
                    const auto& user = function_.values[use.user->value];
                    return user.effect_output ||
                           (user.kind != ValueKind::Unary && user.kind != ValueKind::Binary &&
                            user.kind != ValueKind::Cast);
                })) continue;
            const auto incoming = [&](BlockId pred) -> std::optional<ValueId> {
                for (const auto& edge : phi.incoming) {
                    if (edge.predecessor != pred) continue;
                    auto id = edge.value;
                    while (function_.values[id.value].kind == ValueKind::Cast) {
                        const auto& cast = function_.values[id.value];
                        if (cast.cast != CastOperation::ZeroExtend && cast.cast != CastOperation::SignExtend)
                            return {};
                        id = cast.operands.front();
                    }
                    if (function_.values[id.value].type == module_.builtin(BuiltinType::Bool)) return id;
                }
                return {};
            };
            const auto entry = *loop.preheader;
            const auto back = loop.latches.front();
            const auto initial = incoming(entry), carried = incoming(back);
            if (!initial || !carried || uses.definition_block(*carried) == header) continue;
            const auto& producer = function_.values[carried->value];
            const auto owner = uses.definition_block(*carried);
            if (!owner || !loop.blocks.contains(owner->value) || !dom.dominates(*owner, back) ||
                producer.kind != ValueKind::Binary || !comparison(producer.binary) ||
                producer.effect_input || producer.effect_output) continue;
            const auto type = function_.values[producer.operands[0].value].type;
            if (!range_integer_bits(module_, type) &&
                module_.type(type).kind != hir::Type::Kind::Pointer) continue;
            if (!pays_for_copy(1, back, header, body, costs)) continue;
            const BlockId clone{static_cast<std::uint32_t>(function_.blocks.size())};
            apply({entry, 0, {header}, body}, Copy::Branch);
            for (const auto& [at, predicate] : {std::pair{clone, *initial}, std::pair{header, *carried}}) {
                auto& branch = function_.blocks[at.value].terminator;
                branch.value = predicate;
                if (inverted) std::swap(branch.successors[0], branch.successors[1]);
            }
            // Keep the comparison with its consuming terminator. The next
            // induction step can occupy a separate block from the loads.
            // Read its operands after apply has repaired loop-carried SSA.
            auto comparison_value = function_.values[carried->value];
            const auto local = append_value(std::move(comparison_value));
            auto& latch_test = function_.blocks[header.value];
            latch_test.values.push_back(local);
            latch_test.terminator.value = local;
            insert_edge_block(function_, clone, body);
            return true;
        }
        return false;
    }

    // A return has no branch to bypass. If every incoming path knows the
    // returned comparison, merge the constants instead of carrying the
    // predicate out of the loop. Effects in the return block remain shared.
    bool specialize_returns(const DominatorTree& dom, const UseLists& uses, Costs& costs,
                            EntryRanges& ranges) {
        if (!limit_) return false;
        bool changed = false;
        for (auto& block : function_.blocks) {
            if (block.terminator.kind != TerminatorKind::Return || !block.terminator.value ||
                block.predecessors.size() < 2 || !dom.reachable(block.id) || labeled(block.id)) continue;
            auto tested = *block.terminator.value;
            while (function_.values[tested.value].kind == ValueKind::Cast) {
                const auto& cast = function_.values[tested.value];
                if (cast.cast != CastOperation::ZeroExtend && cast.cast != CastOperation::SignExtend) break;
                tested = cast.operands.front();
            }
            const auto& predicate = function_.values[tested.value];
            if (predicate.kind != ValueKind::Binary || !comparison(predicate.binary) ||
                predicate.type != module_.builtin(BuiltinType::Bool)) continue;
            const auto owner = uses.definition_block(tested);
            if (!owner || *owner == block.id || !dom.dominates(*owner, block.id)) continue;
            std::vector<std::pair<BlockId, bool>> outcomes;
            for (const auto from : block.predecessors) {
                auto& context = ranges.at(from);
                if (const auto fact = edge_fact(function_, from, block.id))
                    context.assume(fact->first, fact->second);
                const auto truth = context.decide(tested);
                if (!truth || context.infeasible()) break;
                outcomes.emplace_back(from, *truth);
            }
            if (outcomes.size() != block.predecessors.size()) continue;
            const auto mixed = std::ranges::any_of(outcomes, [&](const auto& edge) {
                return edge.second != outcomes.front().second;
            });
            if (!mixed) continue;
            const auto type = function_.values[block.terminator.value->value].type;
            const auto bits = range_integer_bits(module_, type);
            if (!bits) continue;
            const auto growth = costs.subtarget.integer_constant_materialization_cost({bits, 0, 0, false}) +
                                costs.subtarget.integer_constant_materialization_cost({bits, 1, 0, false});
            if (!pays_for_copy(growth + 1, *owner, function_.entry, *owner, costs)) continue;
            ManagedValue phi;
            phi.kind = ValueKind::Phi;
            phi.location = block.terminator.location;
            phi.type = type;
            std::array<ValueId, 2> constants;
            for (unsigned i = 0; i < constants.size(); ++i) {
                ManagedValue literal;
                literal.kind = ValueKind::ConstantInteger;
                literal.location = phi.location;
                literal.location.moved = true;
                literal.type = type;
                literal.integer = i;
                constants[i] = append_value(std::move(literal));
                function_.blocks[function_.entry.value].values.push_back(constants[i]);
            }
            for (const auto& [from, outcome] : outcomes) phi.incoming.push_back({from, constants[outcome]});
            const auto result = append_value(std::move(phi));
            block.values.insert(block.values.begin(), result);
            block.terminator.value = result;
            ranges.invalidate_prefixes();
            changed = true;
        }
        return changed;
    }

    bool affordable(const ThreadPath& path, const UseLists& uses, Costs& costs, bool exit, bool reducible) const {
        const auto kept = kept_values(path, uses, costs.options.floating_environment);
        std::vector<ValueId> copied;
        for (const auto block : path.blocks) {
            for (const auto id : function_.blocks[block.value].values) {
                if (!kept.values.contains(id.value)) continue;
                const auto kind = function_.values[id.value].kind;
                if (kind != ValueKind::Phi && kind != ValueKind::ConstantInteger &&
                    kind != ValueKind::ConstantFloating) copied.push_back(id);
            }
        }
        if (copied.size() + kept.merged > limit_) return false;
        const bool size = costs.options.optimize_for == OptimizationGoal::Size ||
                          costs.options.optimize_for == OptimizationGoal::MinimumSize;
        // Across a loop exit even an empty copy adds an incoming edge. The
        // exit can then need its phi moves or a jump on two separate arms.
        if (size && exit) return false;
        const bool passes = std::ranges::any_of(kept.values, [&](std::uint32_t id) {
            return function_.values[id].kind == ValueKind::Phi;
        });
        // The block frequencies know nothing of a loop with several entries.
        // A phi read beyond the path can cost moves on every way round it.
        if (!reducible) return copied.empty() && !kept.merged && !passes;
        if (copied.empty() && kept.merged == 0) return true;
        if (size) return false;

        if (!exit) return true;
        const auto growth = kept.merged + estimated_sequence_instructions(
            function_, module_, costs.subtarget, costs.options, copied);
        return pays_for_copy(growth, path.source, path.blocks.front(), path.target, costs);
    }

    // The longest path from an edge into a join that decides a branch,
    // leaves loop entries intact, and fits the duplication budget.
    std::optional<ThreadPath> explore(BlockId source, std::size_t successor,
                                      const DominatorTree& dominators,
                                      const LoopForest& loops,
                                      const UseLists& uses, Costs& costs,
                                      EntryRanges& ranges, bool reducible) const {
        const auto first = function_.blocks[source.value].terminator.successors[successor];
        RangeContext* context = nullptr;
        std::vector<std::pair<ValueId, ValueId>> choices;
        std::optional<ThreadPath> best;
        ThreadPath path{source, successor, {}, first};
        const auto visited = [&](BlockId id) {
            return std::ranges::find(path.blocks, id) != path.blocks.end();
        };
        auto previous = source;
        auto current = first;
        for (unsigned steps = 0; steps < 8; ++steps) {
            const auto& block = function_.blocks[current.value];
            // The facts at the source would tell of the last visit to a
            // block that dominates it, not of the one on the path.
            if (current == function_.entry || visited(current) || labeled(current) ||
                dominators.dominates(current, previous) || dominators.dominates(current, source) ||
                !duplicable(block)) {
                break;
            }
            bool entered = true;
            for (const auto id : block.values) {
                const auto& value = function_.values[id.value];
                if (value.kind != ValueKind::Phi) continue;
                const auto incoming = std::find_if(
                    value.incoming.begin(), value.incoming.end(),
                    [&](const PhiIncoming& edge) {
                        return edge.predecessor == previous;
                    });
                if (incoming == value.incoming.end()) {
                    entered = false;
                    break;
                }
                if (context) context->choose(id, incoming->value);
                else choices.emplace_back(id, incoming->value);
            }
            if (!entered) break;
            path.blocks.push_back(current);
            const auto& terminator = block.terminator;
            std::optional<BlockId> next;
            bool decided = false;
            if (terminator.kind == TerminatorKind::Branch &&
                terminator.successors.size() == 1) {
                next = terminator.successors.front();
            } else if (terminator.kind == TerminatorKind::ConditionalBranch &&
                       terminator.value && terminator.successors.size() == 2 &&
                       terminator.successors[0] != terminator.successors[1]) {
                // Paths ending in a return, a backedge or an uncopyable
                // block cannot bypass a test. Seed the range context only
                // once a conditional survives the path checks.
                if (!context) {
                    context = &ranges.at(source);
                    if (const auto fact = edge_fact(function_, source, first))
                        context->assume(fact->first, fact->second);
                    for (const auto& [phi, input] : choices) context->choose(phi, input);
                }
                const auto truth = context->decide(*terminator.value);
                if (!truth || context->infeasible()) break;
                next = terminator.successors[*truth ? 0U : 1U];
                decided = true;
            } else {
                break;
            }
            // A copied loop header leaves its loop: entering the loop's body
            // from a copy would give the loop a second entry.
            if (header(loops, current) && loop_contains(loops, current, *next)) {
                break;
            }
            if (decided && *next != source && !visited(*next) &&
                !header(loops, *next) && !enters_loop(loops, source, *next)) {
                path.target = *next;
                const bool exit = loops.innermost_loop(source) != loops.innermost_loop(*next);
                if (affordable(path, uses, costs, exit, reducible)) best = path;
            }
            previous = current;
            current = *next;
        }
        return best;
    }

    // Whether the target leads back to a block of the path without passing the
    // block that dominates the first of them, as only a loop with several
    // entries allows. A block of the path may read what an earlier one
    // computed, which the threaded edge skips.
    bool reenters(const ThreadPath& path, const DominatorTree& dominators) const {
        const auto gate = dominators.immediate_dominator(path.blocks.front());
        if (!gate) return true;
        std::vector<bool> seen(function_.blocks.size());
        seen[gate->value] = true;
        std::vector<BlockId> pending{path.target};
        while (!pending.empty()) {
            const auto at = pending.back();
            pending.pop_back();
            if (seen[at.value]) continue;
            seen[at.value] = true;
            if (std::ranges::find(path.blocks, at) != path.blocks.end()) return true;
            const auto& next = function_.blocks[at.value].terminator.successors;
            pending.insert(pending.end(), next.begin(), next.end());
        }
        return false;
    }

    std::optional<ThreadPath> find(const DominatorTree& dominators,
                                   const LoopForest& loops,
                                   const UseLists& uses, Costs& costs, EntryRanges& ranges) const {
        const bool reducible = reducible_control_flow(function_, dominators);
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            const BlockId source{static_cast<std::uint32_t>(index)};
            const auto& terminator = function_.blocks[index].terminator;
            if (!dominators.reachable(source) ||
                (terminator.kind != TerminatorKind::Branch &&
                 terminator.kind != TerminatorKind::ConditionalBranch) ||
                (terminator.successors.size() == 2 &&
                 terminator.successors[0] == terminator.successors[1])) {
                continue;
            }
            for (std::size_t successor = 0;
                 successor < terminator.successors.size(); ++successor) {
                const auto first = terminator.successors[successor];
                if (function_.blocks[first.value].predecessors.size() < 2 ||
                    dominators.dominates(first, source)) {
                    continue;
                }
                if (auto path =
                        explore(source, successor, dominators, loops, uses, costs, ranges, reducible);
                    path && (reducible || !reenters(*path, dominators))) {
                    return path;
                }
            }
        }
        return std::nullopt;
    }

    ValueId append_value(ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(function_.values.size())};
        const auto id = value.id;
        function_.values.push_back(std::move(value));
        return id;
    }

    EffectId append_effect(ManagedEffect effect) {
        effect.id = {static_cast<std::uint32_t>(function_.effects.size())};
        const auto id = effect.id;
        function_.effects.push_back(std::move(effect));
        return id;
    }

    enum class Copy { Path, Branch, Decided };

    // For a single block, others can enter the same copy when their
    // decisions agree. Keep each edge's own data and effect arguments.
    void apply(const ThreadPath& path, Copy mode,
               const std::unordered_set<std::uint32_t>& kept = {},
               std::span<const BlockId> others = {}) {
        std::unordered_map<std::uint32_t, ValueId> copies;
        const auto copied = [&](ValueId id) {
            const auto found = copies.find(id.value);
            return found == copies.end() ? id : found->second;
        };
        std::unordered_set<std::uint32_t> omitted;
        std::vector<BlockId> clones;
        auto previous = path.source;
        auto previous_effect = function_.blocks[path.source.value].terminator.effect;
        for (std::size_t index = 0; index < path.blocks.size(); ++index) {
            const auto original = path.blocks[index];
            const auto from =
                index == 0 ? path.source : path.blocks[index - 1];
            ManagedBlock clone;
            clone.id = {static_cast<std::uint32_t>(function_.blocks.size())};
            clone.location = function_.blocks[original.value].location;
            clone.probes = function_.blocks[original.value].probes;
            clone.predecessors = {previous};
            ManagedEffect entry;
            entry.location = clone.location;
            entry.kind = EffectKind::Phi;
            entry.incoming = {{previous, previous_effect}};
            for (auto other : others) {
                clone.predecessors.push_back(other);
                entry.incoming.push_back({other, function_.blocks[other.value].terminator.effect});
            }
            clone.effect = append_effect(std::move(entry));
            std::unordered_map<std::uint32_t, EffectId> effects{
                {function_.blocks[original.value].effect.value, clone.effect}};
            const auto values = function_.blocks[original.value].values;
            for (const auto id : values) {
                auto value = function_.values[id.value];
                if (value.kind == ValueKind::Phi && mode != Copy::Path) {
                    // Loop phis read their operands on the incoming edge,
                    // including values from the previous pass.
                    erase_if(value.incoming, [&](const PhiIncoming& edge) {
                        return edge.predecessor != from &&
                            std::ranges::find(others, edge.predecessor) == others.end();
                    });
                    for (auto& edge : value.incoming)
                        if (edge.predecessor == from) edge.predecessor = previous;
                } else if (value.kind == ValueKind::Phi) {
                    for (const auto& incoming : value.incoming) {
                        if (incoming.predecessor == from) {
                            copies[id.value] = copied(incoming.value);
                        }
                    }
                    continue;
                }
                if (mode == Copy::Path && !kept.contains(id.value)) {
                    if (!function_.debug_bindings.empty()) omitted.insert(id.value);
                    continue;
                }
                for (auto& operand : value.operands) operand = copied(operand);
                if (value.effect_input) {
                    value.effect_input = effects.at(value.effect_input->value);
                }
                const auto output = value.effect_output;
                const auto copy = append_value(std::move(value));
                if (output) {
                    ManagedEffect effect;
                    effect.location = function_.values[copy.value].location;
                    effect.kind = EffectKind::Operation;
                    effect.input = function_.values[copy.value].effect_input;
                    effect.operation = copy;
                    const auto produced = append_effect(std::move(effect));
                    function_.values[copy.value].effect_output = produced;
                    effects[output->value] = produced;
                }
                clone.values.push_back(copy);
                copies[id.value] = copy;
            }
            copy_debug_bindings(function_, original, clone, 0, [&](ValueId id) -> std::optional<ValueId> {
                if (omitted.contains(id.value)) return {};
                return copied(id);
            });
            const auto& terminator = function_.blocks[original.value].terminator;
            clone.terminator.kind = TerminatorKind::Branch;
            clone.terminator.location = terminator.location;
            clone.terminator.inline_site = terminator.inline_site;
            clone.terminator.effect = effects.at(terminator.effect.value);
            if (mode == Copy::Branch) {
                clone.terminator.kind = terminator.kind;
                if (terminator.value) clone.terminator.value = copied(*terminator.value);
                clone.terminator.successors = terminator.successors;
            }
            previous = clone.id;
            previous_effect = clone.terminator.effect;
            clones.push_back(clone.id);
            function_.blocks.push_back(std::move(clone));
        }
        for (std::size_t index = 0; index + 1 < clones.size(); ++index) {
            function_.blocks[clones[index].value].terminator.successors = {
                clones[index + 1]};
        }
        if (mode != Copy::Branch)
            function_.blocks[clones.back().value].terminator.successors = {path.target};

        // The source's edge enters the copies instead.
        const auto first = path.blocks.front();
        function_.blocks[path.source.value].terminator.successors[path.successor] =
            clones.front();
        auto& entered = function_.blocks[first.value];
        for (auto other : others)
            std::ranges::replace(function_.blocks[other.value].terminator.successors, first, clones.front());
        const auto redirected = [&](BlockId pred) {
            return pred == path.source || std::ranges::find(others, pred) != others.end();
        };
        std::erase_if(entered.predecessors, redirected);
        std::erase_if(function_.effects[entered.effect.value].incoming,
                      [&](const EffectIncoming& incoming) {
                          return redirected(incoming.predecessor);
                      });
        for (const auto id : entered.values) {
            auto& value = function_.values[id.value];
            if (value.kind != ValueKind::Phi) continue;
            erase_if(value.incoming, [&](const PhiIncoming& incoming) {
                return redirected(incoming.predecessor);
            });
        }

        // The target gains the last copy as a predecessor.
        const auto last = path.blocks.back();
        for (const auto successor : function_.blocks[clones.back().value].terminator.successors) {
            auto& target = function_.blocks[successor.value];
            target.predecessors.push_back(clones.back());
            function_.effects[target.effect.value].incoming.push_back(
                {clones.back(), function_.blocks[clones.back().value].terminator.effect});
            for (const auto id : target.values) {
                auto& value = function_.values[id.value];
                if (value.kind != ValueKind::Phi) continue;
                const auto incoming = std::find_if(
                    value.incoming.begin(), value.incoming.end(),
                    [&](const PhiIncoming& edge) { return edge.predecessor == last; });
                if (incoming != value.incoming.end()) {
                    value.incoming.push_back({clones.back(), copied(incoming->value)});
                }
            }
        }

        // Values of the path read beyond it now arrive from the original
        // blocks or from their copies.
        std::unordered_set<std::uint32_t> path_blocks;
        for (const auto block : path.blocks) path_blocks.insert(block.value);
        for (const auto block : clones) path_blocks.insert(block.value);
        const auto reachable = reachable_blocks();
        std::unordered_set<std::uint32_t> bound;
        for (const auto& binding : function_.debug_bindings)
            if (binding.value) bound.insert(binding.value->value);
        std::vector<std::pair<BlockId, ValueId>> literals;
        for (std::size_t index = 0; index < path.blocks.size(); ++index) {
            const auto original = path.blocks[index];
            for (const auto id : function_.blocks[original.value].values) {
                const auto copy = copies.find(id.value);
                std::unordered_map<std::uint32_t, ValueId> starts;
                if (copy != copies.end() && !repair(id, original, copy->second, clones[index], path_blocks,
                                                    reachable, mode != Copy::Path, starts))
                    literals.emplace_back(original, id);
                else if (bound.contains(id.value))
                    rebind(id, original, copy == copies.end() ? std::nullopt : std::optional{copy->second},
                           clones[index], reachable, starts);
            }
        }
        // The entry forms a literal for the readers on both ways.
        auto& entry = function_.blocks[function_.entry.value].values;
        for (const auto& [block, id] : literals) {
            if (block == function_.entry) continue;
            std::erase(function_.blocks[block.value].values, id);
            entry.insert(std::ranges::find_if(entry, [&](ValueId value) {
                return function_.values[value.value].kind != ValueKind::Parameter;
            }), id);
        }
        if (mode == Copy::Path) {
            for (std::size_t i = 0; i < clones.size(); ++i) {
                const auto& term = function_.blocks[path.blocks[i].value].terminator;
                if (term.kind != TerminatorKind::ConditionalBranch) continue;
                const auto predicate = copied(*term.value);
                if (function_.values[predicate.value].kind == ValueKind::ConstantInteger) continue;
                const auto next = i + 1 == clones.size() ? path.target : path.blocks[i + 1];
                const auto successor = function_.blocks[clones[i].value].terminator.successors[0];
                bind_truth(clones[i], predicate, term.successors[0] == next, successor, false);
            }
        }
    }

    std::vector<bool> reachable_blocks() const {
        std::vector<bool> reachable(function_.blocks.size());
        std::vector<BlockId> pending{function_.entry};
        while (!pending.empty()) {
            const auto block = pending.back();
            pending.pop_back();
            if (reachable[block.value]) continue;
            reachable[block.value] = true;
            for (const auto successor :
                 function_.blocks[block.value].terminator.successors) {
                pending.push_back(successor);
            }
        }
        return reachable;
    }

    // Rewrites the uses of ORIGINAL outside the path and its copies to the
    // value that reaches them, ORIGINAL from its block or COPY from the
    // copy of it, with phis where both arrive (an SSA updater as in LLVM's
    // SSAUpdater). Returns whether that is done: equal literals need no
    // merge, and the immediate of an instruction form has to stay one.
    bool repair(ValueId original, BlockId block, ValueId copy, BlockId clone,
                const std::unordered_set<std::uint32_t>& path_blocks,
                const std::vector<bool>& reachable, bool loop_copy,
                std::unordered_map<std::uint32_t, ValueId>& at_start) {
        struct Use {
            BlockId block;
            std::optional<ValueId> user;
            UseKind kind;
            std::size_t index;
        };
        std::vector<Use> outside;
        for (const auto& candidate : function_.blocks) {
            const bool inside = path_blocks.contains(candidate.id.value);
            if (inside && !loop_copy) continue;
            for (const auto id : candidate.values) {
                const auto& value = function_.values[id.value];
                if (inside && value.kind != ValueKind::Phi) continue;
                for (std::size_t index = 0; index < value.operands.size(); ++index) {
                    if (value.operands[index] == original) {
                        outside.push_back({candidate.id, id, UseKind::Operand, index});
                    }
                }
                for (std::size_t index = 0; index < value.call_arguments.size();
                     ++index) {
                    if (value.call_arguments[index].value == original) {
                        outside.push_back(
                            {candidate.id, id, UseKind::CallArgument, index});
                    }
                }
                for (std::size_t index = 0; index < value.incoming.size(); ++index) {
                    if (value.incoming[index].value == original) {
                        outside.push_back(
                            {candidate.id, id, UseKind::PhiIncoming, index});
                    }
                }
            }
            if (!inside && candidate.terminator.value == original) {
                outside.push_back({candidate.id, std::nullopt, UseKind::Terminator, 0});
            }
        }
        if (outside.empty()) return true;
        const auto kind = function_.values[original.value].kind;
        if (kind == ValueKind::ConstantInteger || kind == ValueKind::ConstantFloating) return false;
        const auto type = function_.values[original.value].type;
        const auto location = function_.values[original.value].location;
        std::function<ValueId(BlockId)> start;
        const auto end = [&](BlockId at) {
            if (at == block) return original;
            if (at == clone) return copy;
            return start(at);
        };
        start = [&](BlockId at) -> ValueId {
            if (const auto found = at_start.find(at.value); found != at_start.end()) {
                return found->second;
            }
            std::vector<BlockId> live;
            for (const auto predecessor : function_.blocks[at.value].predecessors) {
                if (reachable[predecessor.value]) live.push_back(predecessor);
            }
            // A cycle of reachable blocks has a block with several
            // predecessors, whose phi ends the walk; a placeholder here
            // would leak into the values a cycle computes.
            if (live.size() == 1) {
                const auto value = end(live.front());
                at_start[at.value] = value;
                return value;
            }
            if (live.empty()) return original;
            ManagedValue phi;
            phi.location = location;
            phi.type = type;
            phi.kind = ValueKind::Phi;
            const auto id = append_value(std::move(phi));
            auto& values = function_.blocks[at.value].values;
            values.insert(values.begin(), id);
            at_start[at.value] = id;
            std::vector<PhiIncoming> incoming;
            for (const auto predecessor : function_.blocks[at.value].predecessors) {
                incoming.push_back(
                    {predecessor,
                     reachable[predecessor.value] ? end(predecessor) : original});
            }
            function_.values[id.value].incoming = std::move(incoming);
            return id;
        };
        for (const auto& use : outside) {
            if (use.kind == UseKind::PhiIncoming) {
                const auto predecessor =
                    function_.values[use.user->value].incoming[use.index].predecessor;
                const auto value =
                    reachable[predecessor.value] ? end(predecessor) : original;
                function_.values[use.user->value].incoming[use.index].value = value;
                continue;
            }
            const auto value = start(use.block);
            switch (use.kind) {
            case UseKind::Operand:
                function_.values[use.user->value].operands[use.index] = value;
                break;
            case UseKind::CallArgument:
                function_.values[use.user->value].call_arguments[use.index].value =
                    value;
                break;
            case UseKind::Terminator:
                function_.blocks[use.block.value].terminator.value = value;
                break;
            case UseKind::PhiIncoming: break;
            }
        }
        return true;
    }

    // Bindings of ORIGINAL elsewhere name what reaches them on every path:
    // ORIGINAL, its COPY, or a phi that a use needed (`starts`), and nothing
    // where those differ. Debug uses never create phis.
    void rebind(ValueId original, BlockId block, std::optional<ValueId> copy, BlockId clone,
                const std::vector<bool>& reachable,
                const std::unordered_map<std::uint32_t, ValueId>& starts) {
        using Version = std::optional<ValueId>;
        std::vector<std::optional<Version>> versions(function_.blocks.size());
        versions[block.value] = original;
        versions[clone.value] = copy;
        std::vector<BlockId> pending{block, clone};
        while (!pending.empty()) {
            const auto from = pending.back();
            pending.pop_back();
            for (const auto at : function_.blocks[from.value].terminator.successors) {
                if (at == block || at == clone) continue;
                std::optional<Version> version;
                if (const auto found = starts.find(at.value); found != starts.end()) version = found->second;
                else for (const auto predecessor : function_.blocks[at.value].predecessors) {
                    const auto& incoming = versions[predecessor.value];
                    if (!reachable[predecessor.value] || !incoming) continue;
                    if (!version) version = incoming;
                    else if (*version != *incoming) version = Version{};
                }
                if (version == versions[at.value]) continue;
                versions[at.value] = version;
                pending.push_back(at);
            }
        }
        for (auto& binding : function_.debug_bindings)
            if (binding.value == original && binding.block != clone && versions[binding.block.value])
                binding.value = *versions[binding.block.value];
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    unsigned limit_;
};

} // namespace

std::optional<std::uint64_t> unsigned_difference_upper_bound(
    const ManagedFunction& function, const hir::Module& module,
    const DominatorTree& dominators, ValueId left, ValueId right,
    std::span<const std::pair<ValueId, ValueId>> equalities) {
    RangeContext context(function, module, dominators);
    for (const auto& [value, equal] : equalities) context.choose(value, equal);
    return context.difference(left, right);
}

bool optimize_array_bounds(ManagedFunction& function, const hir::Module& module,
                           const CompilerOptions& options) {
    if (std::ranges::none_of(function.values, &ManagedValue::array_bounds_trap)) return false;
    const bool proved = prove_array_checks(function, module);
    const bool versioned = version_array_checks(function, module, options);
    return proved || versioned;
}

bool profitable_thread_growth(std::uint64_t instructions, std::uint64_t runs,
                              std::uint64_t entries, const Subtarget& subtarget,
                              const CompilerOptions& options) {
    if (!instructions) return true;
    if (instructions > options.thread_jumps_limit || !runs ||
        options.optimize_for == OptimizationGoal::Size ||
        options.optimize_for == OptimizationGoal::MinimumSize) return false;
    const auto branch = subtarget.target().cost_model.conditional_branch;
    const auto issue = branch && subtarget.has_instruction(*branch)
        ? std::max(1U, subtarget.instruction_cost(*branch).issue) : 1U;
    const auto budget = multiply(runs, std::uint64_t{options.thread_jumps_limit} * issue);
    return !(budget < multiply(entries, instructions));
}

std::optional<BlockId> copy_loop_entry_test(ManagedFunction& function, const hir::Module& module,
                                            const NaturalLoop& loop, BlockId test, ManagedFunction& trial) {
    return JumpThreader(function, module, 0).copy_entry_test(loop, test, trial);
}

bool thread_decided_branches(ManagedFunction& function,
                             const ManagedModule& module, const hir::Module& hir_module,
                             const Subtarget& subtarget, const CompilerOptions& options) {
    return JumpThreader(function, hir_module, options.thread_jumps_limit)
        .run({module, subtarget, options, {}});
}

bool fold_decided_branches(ManagedFunction& function, const ManagedModule& module, const hir::Module& hir_module,
                           const Subtarget& subtarget, const CompilerOptions& options) {
    return JumpThreader(function, hir_module, 0).run({module, subtarget, options, {}});
}

bool thread_loop_latches(ManagedFunction& function, const ManagedModule& module,
                         const hir::Module& hir_module, const Subtarget& subtarget,
                         const CompilerOptions& options) {
    return JumpThreader(function, hir_module, options.thread_jumps_limit)
        .thread_latches({module, subtarget, options, {}});
}

void seed_private_call_ranges(ManagedModule& module, const hir::Module& hir_module, unsigned jobs) {
    struct FunctionInfo {
        ManagedFunction* body{};
        std::vector<hir::FunctionId> callees;
        std::vector<std::pair<std::size_t, ValueId>> parameters;
        std::optional<DominatorTree> dominators;
        DominatingEdgeIndex edges;
        bool private_entry{};
    };
    std::vector<FunctionInfo> functions(hir_module.functions.size());
    std::vector<bool> directly_called(functions.size()), tail_called(functions.size());
    const auto aliases = alias_targets(hir_module);
    for (auto& body : module.functions) {
        auto& info = functions[body.source.value];
        const auto& entity = hir_module.function(body.source);
        info.body = &body;
        info.private_entry = private_direct_entry(entity, aliases) && !entity.naked &&
            body.labels.empty() && std::ranges::none_of(body.values, [](const auto& value) {
                return value.kind == ValueKind::PatchValue;
            });
        for (const auto& block : body.blocks) {
            for (const auto id : block.values) {
                const auto& call = body.values[id.value];
                if (call.kind != ValueKind::Call || !call.callee || !module.owns(*call.callee)) continue;
                info.callees.push_back(*call.callee);
                directly_called[call.callee->value] = true;
                if (call.must_tail) tail_called[call.callee->value] = true;
            }
        }
    }
    const auto components = strongly_connected_components(functions.size(), [&](auto id) -> const auto& {
        return functions[id].callees;
    });
    for (const auto& body : module.functions) {
        auto& info = functions[body.source.value];
        if (!info.private_entry || !directly_called[body.source.value] || tail_called[body.source.value] ||
            std::ranges::any_of(info.callees, [&](auto callee) {
                return components[callee.value] == components[body.source.value];
            })) {
            info.private_entry = false;
            continue;
        }
        const auto& entity = hir_module.function(body.source);
        for (std::size_t i = 0; i < std::min(entity.parameters.size(), body.parameters.size()); ++i) {
            const auto id = body.parameters[i];
            const auto& value = body.values[id.value];
            if (entity.parameters[i].mode == ParameterMode::In &&
                value.kind == ValueKind::Parameter && range_integer_bits(hir_module, value.type) &&
                !value.parameter_byte_offset && !value.parameter_address &&
                !value.parameter_memory && !value.parameter_fields && !value.slot)
                info.parameters.emplace_back(i, id);
        }
    }

    // What a body's returns and calls showed when it was last looked at.
    struct Found {
        std::optional<Bounds> result;
        std::vector<std::tuple<std::uint32_t, std::uint32_t, Bounds>> inputs;
    };
    std::vector<Found> found(functions.size());
    std::vector<FunctionInfo*> bodies;
    for (auto& info : functions) {
        if (info.body && (info.private_entry || std::ranges::any_of(info.callees, [&](auto callee) {
            return functions[callee.value].private_entry;
        }))) {
            info.dominators.emplace(*info.body);
            bodies.push_back(&info);
        }
    }
    auto pending = bodies;
    std::vector<ArgumentBounds> arguments(functions.size());
    ReturnBounds returns(functions.size());
    // Start at unknown and narrow using the previous round's facts. Every
    // round is conservative, even if the round budget leaves a chain open.
    for (unsigned round = 0; round != 8; ++round) {
        run_jobs(pending.size(), jobs, [&](std::size_t index) {
            auto& info = *pending[index];
            const auto& body = *info.body;
            const auto owner = body.source.value;
            const auto& dom = *info.dominators;
            const auto return_bits = range_integer_bits(hir_module, body.result_type);
            const bool structured = body.labels.empty();
            auto& [result, inputs] = found[owner];
            result.reset();
            inputs.clear();
            for (const auto& block : body.blocks) {
                if (structured && !dom.reachable(block.id)) continue;
                const auto& term = block.terminator;
                const bool returns_integer = info.private_entry && return_bits &&
                    term.kind == TerminatorKind::Return && term.value && !term.in_memory;
                std::optional<RangeContext> context;
                const auto where = [&]() -> RangeContext& {
                    if (!context) {
                        context.emplace(body, hir_module, dom, &arguments[owner], &returns, structured);
                        if (structured) assume_dominating_edges(*context, body, dom, block.id, &info.edges);
                    }
                    return *context;
                };
                if (returns_integer) {
                    auto bound = where().bounds(*term.value).value_or(full_bounds(return_bits));
                    if (bound.bits != return_bits || where().infeasible()) bound = full_bounds(return_bits);
                    result = result ? join(*result, bound) : bound;
                }
                for (const auto id : block.values) {
                    const auto& call = body.values[id.value];
                    if (call.kind != ValueKind::Call || !call.callee) continue;
                    const auto& callee = functions[call.callee->value];
                    if (!callee.private_entry) continue;
                    for (const auto& [place, parameter] : callee.parameters) {
                        const auto type = callee.body->values[parameter.value].type;
                        const auto bits = range_integer_bits(hir_module, type);
                        auto bounds = full_bounds(bits);
                        if (place < call.call_arguments.size()) {
                            const auto& argument = call.call_arguments[place];
                            if (argument.value && !argument.in_memory && !argument.cell &&
                                body.values[argument.value->value].type == type)
                                bounds = where().bounds(*argument.value).value_or(bounds);
                        }
                        inputs.emplace_back(call.callee->value,
                            callee.body->values[parameter.value].parameter_index, bounds);
                    }
                }
            }
        });
        std::vector<ArgumentBounds> next_arguments(functions.size());
        ReturnBounds next_returns(functions.size());
        for (const auto* info : bodies) {
            const auto owner = info->body->source.value;
            next_returns[owner] = found[owner].result;
            for (const auto& [callee, formal, bounds] : found[owner].inputs) {
                const auto [incoming, fresh] = next_arguments[callee].try_emplace(formal, bounds);
                if (!fresh) incoming->second = join(incoming->second, bounds);
            }
        }
        for (auto& inputs : next_arguments) {
            std::erase_if(inputs, [](const auto& entry) {
                return entry.second == full_bounds(entry.second.bits);
            });
        }
        for (auto& result : next_returns)
            if (result && *result == full_bounds(result->bits)) result.reset();
        // Only new facts about its parameters or callees change a body's.
        pending.clear();
        for (auto* info : bodies) {
            const auto owner = info->body->source.value;
            if (arguments[owner] != next_arguments[owner] ||
                std::ranges::any_of(info->callees, [&](auto callee) {
                    return returns[callee.value] != next_returns[callee.value];
                })) pending.push_back(info);
        }
        const bool changed = arguments != next_arguments || returns != next_returns;
        arguments = std::move(next_arguments);
        returns = std::move(next_returns);
        if (!changed) break;
    }

    const auto seeds = std::make_shared<const PrivateCallRanges>(
        PrivateCallRanges{std::move(arguments), std::move(returns)});
    for (const auto& info : functions) {
        if (!info.dominators || !info.body->labels.empty()) continue;
        if (!seeds->arguments[info.body->source.value].empty() ||
            std::ranges::any_of(info.callees, [&](auto callee) {
                return seeds->returns[callee.value].has_value();
            })) {
            info.body->private_call_ranges = seeds;
        }
    }
}

// Compare the modeled native result paths. For a legalized multiword
// divide, one word divide is a conservative speed hurdle for the sequence.
bool profitable_small_quotient(const Subtarget& target, const CompilerOptions& options,
                               unsigned bits, bool sign, bool quotient, unsigned maximum) {
    if (!maximum && !quotient) return true; // Reuse an existing SSA value.
    const auto native = std::min(std::max(bits, 32U), target.selected_integer_bits());
    const auto words = (bits + native - 1) / native;
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    const auto& costs = target.target().cost_model;
    const auto bytes = std::max(1U, costs.inline_instruction_bytes);
    const auto price = [&](CostedIntegerOperation op, bool signed_operands) -> std::optional<unsigned> {
        const IntegerOperationCostQuery query{native, signed_operands, {}, true};
        if (!size) return target.integer_operation_cost(op, query);
        const auto count = target.integer_operation_instructions(op, query);
        return count ? std::optional{*count * bytes} : std::nullopt;
    };
    using O = CostedIntegerOperation;
    const auto divide = price(O::Divide, sign);
    if (!divide) return false;
    if (!maximum) return (size ? bytes : target.integer_constant_materialization_cost({bits, 0})) <= *divide;
    const auto cmp = price(quotient ? O::CompareGreaterEqualResult : O::CompareLess, false);
    if (!cmp) return false;
    unsigned cost = *cmp;
    if (!quotient) {
        const auto sub = price(O::Subtract, false);
        if (!sub) return false;
        const SelectCostQuery query{bits};
        const auto branch = costs.conditional_branch;
        const auto transfer = branch && target.has_instruction(*branch) ? target.latency(*branch) : 2U;
        const auto select = size && costs.select ? costs.select(target, query).size() : 0;
        cost += *sub + static_cast<unsigned>(size ? std::max<std::size_t>(1, select) * bytes
                             : target.select_cost(query).value_or(transfer));
    }
    // Require a strict saving for a multi-instruction replacement. The
    // estimate precedes immediate fitting, register allocation and layout.
    return cost * words < *divide;
}

bool simplify_relational_ranges(ManagedFunction& function, const hir::Module& module,
                                FunctionAnalysisManager& analyses, const Subtarget& subtarget,
                                const CompilerOptions& options, RangeOperations operations) {
    using B = BinaryOperation;
    const auto division = [](const ManagedValue& v) {
        return v.kind == ValueKind::Binary && v.binary >= B::SignedDivide &&
               v.binary <= B::UnsignedRemainder && v.operands.size() == 2;
    };
    const auto selected_division = [&](const ManagedValue& v) {
        if (operations == RangeOperations::WideDivisions) return range_integer_bits(module, v.type) == 64;
        return operations != RangeOperations::ConstantDivisions ||
               function.values[v.operands[1].value].kind == ValueKind::ConstantInteger;
    };
    if (operations != RangeOperations::Scalar &&
        std::ranges::none_of(function.values, [&](const ManagedValue& v) {
            return division(v) && selected_division(v);
        })) return false;
    const auto arithmetic = [&](ValueId id) {
        return add_or_subtract(function.values[id.value]);
    };
    struct Query { ValueId id; std::uint32_t markers; unsigned bits; };
    struct BlockQueries { BlockId block; std::size_t first, last; };
    std::vector<BlockQueries> blocks;
    std::vector<Query> queries;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> assumptions;
    bool arithmetic_test = false;
    bool division_or_phi = false;
    for (const auto& block : function.blocks) {
        const auto first = queries.size();
        std::uint32_t markers = 0;
        for (const auto id : block.values) {
            const auto& v = function.values[id.value];
            if (v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::Assume &&
                !v.operands.empty()) {
                assumptions[block.id.value].push_back(id);
                ++markers;
                continue;
            }
            if (v.kind != ValueKind::Binary || v.operands.size() != 2) continue;
            const bool div = division(v);
            if (div) {
                if (!selected_division(v)) continue;
            } else if (operations != RangeOperations::Scalar || !comparison(v.binary)) {
                continue;
            }
            const auto l = v.operands[0], r = v.operands[1];
            const auto bits = range_integer_bits(module, function.values[l.value].type);
            if (!bits || bits != range_integer_bits(module, function.values[r.value].type)) continue;
            division_or_phi |= div || function.values[l.value].kind == ValueKind::Phi ||
                               function.values[r.value].kind == ValueKind::Phi;
            arithmetic_test |= !div && (arithmetic(l) || arithmetic(r));
            queries.push_back({id, markers, bits});
        }
        if (first != queries.size()) blocks.push_back({block.id, first, queries.size()});
    }
    // Plain orders already go through branch threading. An offset proof
    // needs arithmetic in the query or a guard, an assumption, or an
    // induction fact. Avoid constructing CFG analyses for other functions.
    if (blocks.empty() || (!arithmetic_test && !division_or_phi && assumptions.empty())) return false;
    const auto& dom = analyses.dominators();
    // Index the nearest strict dominator with an assumption once. Facts in
    // the query block itself are consumed in instruction order.
    std::vector<std::optional<BlockId>> enclosing;
    if (!assumptions.empty()) {
        enclosing.resize(function.blocks.size());
        std::vector<BlockId> pending{function.entry};
        while (!pending.empty()) {
            const auto block = pending.back();
            pending.pop_back();
            const auto outer = assumptions.contains(block.value) ? block : enclosing[block.value];
            for (const auto child : dom.children(block)) {
                enclosing[child.value] = outer;
                pending.push_back(child);
            }
        }
    }
    struct Rewrite { BlockId block; ValueId id; unsigned maximum; };
    std::vector<Rewrite> divisions;
    // Tests of x - low against a constant whose outcome only depends on
    // whether x reaches `low`, and whether they hold from there on.
    struct Offset { BlockId block; ValueId id, x; std::uint64_t low; bool above; };
    std::vector<Offset> offsets;
    std::vector<ValueId> nonnegative_divisions;
    std::vector<std::pair<ValueId, bool>> tests;
    DominatingEdgeIndex edges;
    RangeContext context(function, module, dom);
    context.use_modular_preimages();
    for (const auto& [bid, first, last] : blocks) {
        if (!dom.reachable(bid)) continue;
        const auto& block = function.blocks[bid.value];
        bool seeded = false;
        bool local_fact = false;
        std::uint32_t applied = 0;
        const auto assume_entry = [&](std::uint32_t seen) {
            if (!seeded) {
                context.reset_path();
                seeded = true;
                std::vector<ValueId> facts;
                auto outer = enclosing.empty() ? std::nullopt : enclosing[block.id.value];
                while (outer && facts.size() < 16) {
                    const auto& markers = assumptions.at(outer->value);
                    for (auto it = markers.rbegin(); it != markers.rend() && facts.size() < 16; ++it)
                        facts.push_back(*it);
                    outer = enclosing[outer->value];
                }
                for (auto it = facts.rbegin(); it != facts.rend(); ++it)
                    context.assume_marker(function.values[it->value]);
                local_fact = !facts.empty();
                assume_dominating_edges(context, function, dom, block.id, &edges);
            }
            // A marker applies in program order. Building the facts when a
            // consumer first needs them also skips trailing assumptions.
            if (applied < seen) {
                const auto& markers = assumptions.at(bid.value);
                while (applied < seen) {
                    context.assume_marker(function.values[markers[applied].value]);
                    ++applied;
                }
                local_fact = true;
            }
        };
        bool checked_loop = false;
        for (const auto& [id, markers, bits] : std::span(queries).subspan(first, last - first)) {
            const auto& v = function.values[id.value];
            const bool div = division(v);
            const auto l = v.operands[0], r = v.operands[1];
            if (!div && assumptions.empty()) {
                const auto lk = function.values[l.value].kind, rk = function.values[r.value].kind;
                if (!arithmetic(l) && !arithmetic(r) && lk != ValueKind::Phi && rk != ValueKind::Phi &&
                    ((!arithmetic_test && !local_fact) || block.predecessors.empty() ||
                     lk == ValueKind::ConstantInteger || rk == ValueKind::ConstantInteger)) continue;
            }
            assume_entry(markers);
            if (!checked_loop && function.blocks.size() > 1 &&
                (div || function.values[l.value].kind == ValueKind::Phi ||
                 function.values[r.value].kind == ValueKind::Phi)) {
                checked_loop = true;
                const auto& loops = analyses.loops();
                for (auto nest = loops.innermost_loop(block.id); nest;) {
                    const auto& natural = loops.loops()[*nest];
                    nest = natural.parent;
                    local_fact |= assume_induction_order(context, function, module, dom, natural, block.id, edges);
                }
            }
            if (!div) {
                const auto answer = local_fact ? context.decide(id) : context.offset_comparison(id);
                if (context.infeasible()) continue;
                if (answer) {
                    tests.emplace_back(id, *answer);
                    continue;
                }
                const auto& difference = function.values[l.value];
                const auto& limit = function.values[r.value];
                if (!arithmetic(l) || limit.kind != ValueKind::ConstantInteger || v.binary < B::UnsignedLess ||
                    v.binary > B::UnsignedGreaterEqual) continue;
                const auto& step = function.values[difference.operands[1].value];
                if (step.kind != ValueKind::ConstantInteger || !step.integer) continue;
                const auto space = std::uint64_t{UINT64_MAX} >> (64 - bits);
                const auto low = difference.binary == B::Subtract ? step.integer & space : (0 - step.integer) & space;
                // x - low <= most, with x - low above it when it wraps.
                const bool strict = v.binary == B::UnsignedLess || v.binary == B::UnsignedGreaterEqual;
                if (strict && !limit.integer) continue;
                const auto most = limit.integer - strict;
                const auto x = context.bounds(difference.operands[0]);
                if (!x || context.infeasible() || x->umax < low || x->umax - low > most || space - low < most) continue;
                const bool above = v.binary == B::UnsignedLess || v.binary == B::UnsignedLessEqual;
                if (x->umin >= low) tests.emplace_back(id, above);
                else offsets.push_back({bid, id, difference.operands[0], low, above});
                continue;
            }
            const bool sign = v.binary == B::SignedDivide || v.binary == B::SignedRemainder;
            const bool quotient = v.binary == B::SignedDivide || v.binary == B::UnsignedDivide;
            const auto maximum = context.small_quotient(l, r, sign);
            const auto& divisor = function.values[r.value];
            if (sign && quotient && options.div_by_constant && bits >= 32 &&
                (!maximum || *maximum != 0) &&
                (divisor.kind == ValueKind::ConstantInteger || divisor.kind == ValueKind::Cast)) {
                // Before word splitting a literal may still be extended
                // from a narrower type. Check its value after conversion.
                const auto d = context.bounds(r);
                if (d && d->smin > 1 && d->smin == d->smax && std::has_single_bit(d->umin) &&
                    context.nonnegative(l, options.wrapv) && !context.infeasible()) {
                    nonnegative_divisions.push_back(id);
                    continue;
                }
            }
            if (!maximum || context.infeasible()) continue;
            if (*maximum && divisor.kind == ValueKind::ConstantInteger &&
                std::has_single_bit(divisor.integer)) continue;
            if (profitable_small_quotient(subtarget, options, bits, sign, quotient, *maximum))
                divisions.push_back({block.id, id, *maximum});
        }
    }
    // Reuse the ordinary power-of-two lowering, including word splitting.
    for (const auto id : nonnegative_divisions)
        function.values[id.value].binary = B::UnsignedDivide;
    for (const auto& [id, truth] : tests) {
        auto& value = function.values[id.value];
        value.kind = ValueKind::ConstantInteger;
        value.integer = truth;
        value.integer_high = 0;
        value.operands.clear();
    }
    for (const auto& [block, id, x, low, above] : offsets) {
        auto bound = function.values[function.values[id.value].operands[1].value];
        bound.integer = low == 1 ? 0 : low;
        const auto limit = append_value(function, std::move(bound));
        auto& values = function.blocks[block.value].values;
        values.insert(std::ranges::find(values, id), limit);
        auto& test = function.values[id.value];
        test.binary = low == 1 ? (above ? B::NotEqual : B::Equal) : (above ? B::UnsignedGreaterEqual : B::UnsignedLess);
        test.operands = {x, limit};
    }
    ValueReplacements replacements;
    bool removed = false;
    for (const auto& [block, id, maximum] : divisions) {
        const auto source = function.values[id.value];
        const auto x = source.operands[0];
        const bool quotient = source.binary == B::SignedDivide || source.binary == B::UnsignedDivide;
        if (!maximum) {
            if (quotient) {
                auto& v = function.values[id.value];
                v.kind = ValueKind::ConstantInteger;
                v.integer = v.integer_high = 0;
                v.operands.clear();
            } else {
                replacements.add(id, x);
                std::erase(function.blocks[block.value].values, id);
                removed = true;
            }
            continue;
        }
        auto& values = function.blocks[block.value].values;
        auto pos = std::ranges::find(values, id);
        auto test = source;
        test.binary = quotient ? B::UnsignedGreaterEqual : B::UnsignedLess;
        test.type = *module.builtin(BuiltinType::Bool);
        const auto condition = append_value(function, std::move(test));
        pos = values.insert(pos, condition) + 1;
        if (quotient) {
            auto& v = function.values[id.value];
            v.kind = ValueKind::Cast;
            v.cast = range_integer_bits(module, v.type) == 8 ? CastOperation::Reinterpret
                                                            : CastOperation::ZeroExtend;
            v.operands = {condition};
        } else {
            auto diff = source;
            diff.binary = B::Subtract;
            const auto sub = append_value(function, std::move(diff));
            values.insert(pos, sub);
            auto& v = function.values[id.value];
            v.kind = ValueKind::Select;
            v.operands = {condition, x, sub};
        }
    }
    replacements.apply(function);
    if (removed) compact_managed_values(function);
    return !tests.empty() || !offsets.empty() || !divisions.empty() || !nonnegative_divisions.empty();
}

// A peeled exit can get the same count from different computations.
// Use each predecessor's own edge facts before folding a following test.
bool fold_tested_joins(ManagedFunction& function, const hir::Module& module,
                       const Subtarget& subtarget) {
    const DominatorTree dom(function);
    RangeContext ranges(function, module, dom, true);
    std::optional<UseLists> uses;
    bool changed = false;
    for (const auto& block : function.blocks) {
        if (!dom.reachable(block.id) || block.predecessors.size() < 2 ||
            block.terminator.kind != TerminatorKind::ConditionalBranch) continue;
        const auto& test = function.values[block.terminator.value->value];
        if (test.kind != ValueKind::Binary || !comparison(test.binary)) continue;
        for (unsigned i = 0; i < 2; ++i) {
            auto& phi = function.values[test.operands[i].value];
            if (phi.kind != ValueKind::Phi ||
                function.values[test.operands[1 - i].value].kind != ValueKind::ConstantInteger ||
                std::ranges::find(block.values, phi.id) == block.values.end() ||
                std::ranges::any_of(phi.incoming, [&](const auto& input) {
                    return dom.dominates(block.id, input.predecessor);
                })) continue;
            const auto count = ranges.bounds(phi.id);
            if (!count || ranges.infeasible() || !exact(*count) ||
                subtarget.integer_constant_materialization_cost({count->bits, count->umin, 0, false}) > 1)
                continue;
            // Branch simplification already handles a lone test. The
            // extra fold pays when the count itself is still needed.
            if (!uses) uses.emplace(function);
            if (uses->uses(phi.id).size() < 2) continue;
            phi.kind = ValueKind::ConstantInteger;
            phi.integer = count->umin;
            phi.integer_high = 0;
            phi.incoming.clear();
            changed = true;
        }
    }
    return changed;
}

bool fold_integer_ranges(ManagedFunction& function, const hir::Module& hir_module,
                         const DominatorTree& dom, bool fold_conditions) {
    ValueReplacements replacements;
    std::vector<std::pair<ValueId, bool>> constants;
    DominatingEdgeIndex edges;
    RangeContext seeded(function, hir_module, dom, true);
    RangeContext local(function, hir_module, dom, nullptr, true);
    for (const auto& block : function.blocks) {
        if (!dom.reachable(block.id)) continue;
        bool entered = false, entered_local = false;
        const auto where = [&](bool use_seeds) -> RangeContext& {
            auto& context = use_seeds ? seeded : local;
            auto& ready = use_seeds ? entered : entered_local;
            if (!ready) {
                context.reset_path();
                assume_dominating_edges(context, function, dom, block.id, &edges);
                ready = true;
            }
            return context;
        };
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (fold_conditions && value.kind == ValueKind::Select && value.operands.size() == 3) {
                const auto condition = value.operands[0];
                const auto truth = where(true).decide(condition);
                if (truth && !where(true).infeasible() && !where(false).decide(condition))
                    replacements.add(id, value.operands[*truth ? 1 : 2]);
            } else if (fold_conditions &&
                       ((value.kind == ValueKind::Binary && comparison(value.binary)) ||
                        (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero))) {
                const auto truth = where(true).decide(id);
                if (truth && !where(true).infeasible() && !where(false).decide(id))
                    constants.emplace_back(id, *truth);
            } else if (value.kind == ValueKind::Binary && value.binary == BinaryOperation::BitAnd &&
                       value.operands.size() == 2 && range_integer_bits(hir_module, value.type)) {
                for (unsigned i = 0; i != 2; ++i) {
                    const auto& mask = function.values[value.operands[i].value];
                    if (mask.kind != ValueKind::ConstantInteger) continue;
                    const auto source = value.operands[1 - i];
                    const auto known = where(true).bounds(source);
                    if (!known || where(true).infeasible() || (smear(known->umax) & ~mask.integer)) continue;
                    const auto plain = where(false).bounds(source);
                    if (plain && !(smear(plain->umax) & ~mask.integer)) continue;
                    replacements.add(id, source);
                    break;
                }
            }
        }
    }
    for (const auto& [id, truth] : constants) {
        auto& value = function.values[id.value];
        value.kind = ValueKind::ConstantInteger;
        value.integer = truth;
        value.integer_high = 0;
        value.operands.clear();
    }
    replacements.apply(function);
    return !constants.empty() || !replacements.empty();
}

// Evaluate a small private helper at this call's integer constants.
// The ordinary IPA range joins all callers, including calls with other
// shift counts. Snapshot before any function can change in parallel.
std::optional<std::uint64_t> borrowed_result_maximum(
    const ManagedModule& managed, const hir::Module& module, const GroupEffects& effects,
    const ManagedFunction& caller, const ManagedValue& call) {
    if (!range_integer_bits(module, call.type) ||
        std::ranges::none_of(call.call_arguments, [&](const CallArgument& a) {
            return a.value && caller.values[a.value->value].kind == ValueKind::ConstantInteger;
        })) return std::nullopt;
    if (!call.callee || !effects.functions[call.callee->value].known || call.slot)
        return std::nullopt;
    const auto& entity = module.function(*call.callee);
    if (entity.effects || entity.naked || entity.result_type != call.type ||
        hir::manual_interface(entity)) return std::nullopt;
    const auto* body = managed.find(*call.callee);
    if (!body || body->blocks.size() != 1 || body->values.size() > 128 || !body->labels.empty()) return std::nullopt;
    const auto& block = body->blocks.front();
    const auto& term = block.terminator;
    if (term.kind != TerminatorKind::Return || !term.value || term.in_memory) return std::nullopt;
    ArgumentBounds args;
    for (std::size_t i = 0; i < body->parameters.size() && i < entity.parameters.size() &&
         i < call.call_arguments.size(); ++i) {
        const auto& formal = body->values[body->parameters[i].value];
        const auto& arg = call.call_arguments[i];
        const auto bits = range_integer_bits(module, formal.type);
        if (formal.kind != ValueKind::Parameter || !bits || entity.parameters[i].mode != ParameterMode::In || !arg.value ||
            arg.in_memory || arg.cell || formal.parameter_memory || formal.parameter_address ||
            formal.parameter_fields || formal.parameter_byte_offset || formal.slot) continue;
        const auto& actual = caller.values[arg.value->value];
        if (actual.type != formal.type) continue;
        if (actual.kind == ValueKind::ConstantInteger && !actual.object)
            args.emplace(formal.parameter_index, exact_bounds(actual.integer, bits));
    }
    if (args.empty()) return std::nullopt;
    DominatorTree dom(*body);
    RangeContext context(*body, module, dom, &args, nullptr);
    for (const auto id : block.values) {
        const auto& op = body->values[id.value];
        if (op.kind == ValueKind::PatchValue) return std::nullopt;
        if (op.kind == ValueKind::Binary && op.binary == BinaryOperation::BitAnd) {
            const auto left = context.bounds(op.operands.front());
            const auto right = context.bounds(op.operands.back());
            if (left && right && exact(*left) && exact(*right) && left->bits == right->bits)
                context.seed(id, exact_bounds(left->umin & right->umin, left->bits));
        }
    }
    const auto range = context.bounds(*term.value);
    if (!range || range->bits != range_integer_bits(module, call.type) ||
        range->umax == unsigned_max(range->bits)) return std::nullopt;
    return range->umax;
}

std::optional<std::pair<std::uint64_t, std::uint64_t>> borrowed_index_bounds(
    const ManagedFunction& function, const hir::Module& module, const DominatorTree& dom,
    BlockId block, ValueId index, const BorrowedFields& fields) {
    RangeContext context(function, module, dom);
    for (const auto& [id, maximum] : fields.results[function.source.value]) {
        const auto bits = range_integer_bits(module, function.values[id.value].type);
        context.seed(id, unsigned_bounds(bits, 0, maximum));
    }
    assume_dominating_edges(context, function, dom, block);
    const auto bounds = context.bounds(index);
    if (!bounds || context.infeasible()) return std::nullopt;
    return std::pair{bounds->umin, bounds->umax};
}

bool drop_final_releases(ManagedFunction& function) {
    if (std::ranges::none_of(function.values, [](const auto& v) { return v.kind == ValueKind::DynamicStackRestore; })) return false;
    const auto observes = [&](ValueId id) {
        const auto& value = function.values[id.value];
        // A local can be bound to the stack pointer.
        if (value.slot && function.slots[value.slot->value].physical_location) return true;
        switch (value.kind) {
        case ValueKind::Call: case ValueKind::MachineInstruction: case ValueKind::StackAddress:
        case ValueKind::DynamicStackSave: case ValueKind::DynamicAlloca: return true;
        default: return false;
        }
    };
    // Blocks from which nothing on the way out sees the stack pointer.
    const auto count = function.blocks.size();
    std::vector<bool> quiet(count);
    std::unordered_set<std::uint32_t> removed;
    for (bool changed = true; changed;) {
        changed = false;
        for (auto b = count; b-- > 0;) {
            const auto& block = function.blocks[b];
            const auto kind = block.terminator.kind;
            if (quiet[b] || kind == TerminatorKind::None || kind == TerminatorKind::IndirectBranch ||
                !std::ranges::all_of(block.terminator.successors, [&](BlockId to) { return quiet[to.value]; })) continue;
            auto at = block.values.size();
            for (; at > 0 && !observes(block.values[at - 1]); --at)
                if (function.values[block.values[at - 1].value].kind == ValueKind::DynamicStackRestore)
                    removed.insert(block.values[at - 1].value);
            if (at == 0) quiet[b] = changed = true;
        }
    }
    if (removed.empty()) return false;
    std::vector<bool> read(function.values.size());
    for (const auto& block : function.blocks) for (const auto id : block.values) {
        const auto& value = function.values[id.value];
        if (removed.contains(id.value)) continue;
        for (const auto use : value.operands) read[use.value] = true;
        for (const auto& edge : value.incoming) read[edge.value.value] = true;
    }
    for (const auto& block : function.blocks) for (const auto id : block.values)
        if (function.values[id.value].kind == ValueKind::DynamicStackSave && !read[id.value]) removed.insert(id.value);
    remove_effectful_values(function, removed);
    return true;
}

bool bound_dynamic_allocations(ManagedFunction& function, const hir::Module& module) {
    if (std::ranges::none_of(function.values, [](const auto& v) { return v.kind == ValueKind::DynamicAlloca; })) return false;
    // More than any target treats in a special way.
    constexpr std::uint64_t limit = 65536;
    const DominatorTree dom(function);
    DominatingEdgeIndex edges;
    bool changed = false;
    for (const auto& block : function.blocks) {
        std::optional<RangeContext> ranges;
        std::size_t seen = 0;
        for (const auto id : block.values) {
            auto& v = function.values[id.value];
            if (v.kind != ValueKind::DynamicAlloca) continue;
            if (!dom.reachable(block.id)) break;
            if (!ranges) {
                ranges.emplace(function, module, dom);
                ranges->use_modular_preimages();
                assume_dominating_edges(*ranges, function, dom, block.id, &edges);
            }
            while (block.values[seen] != id) {
                const auto& fact = function.values[block.values[seen++].value];
                if (fact.kind == ValueKind::Intrinsic && fact.intrinsic == IntrinsicOperation::Assume)
                    ranges->assume_marker(fact);
            }
            const auto bytes = ranges->bounds(v.operands.front());
            if (!bytes || ranges->infeasible() || bytes->umax > limit || bytes->umax == v.integer) continue;
            v.integer = bytes->umax;
            changed = true;
        }
    }
    return changed;
}

std::unordered_map<std::uint32_t, ShiftWord> wide_shift_words(
    const ManagedFunction& function, const hir::Module& module) {
    using B = BinaryOperation;
    std::unordered_map<std::uint32_t, ShiftWord> words;
    std::optional<DominatorTree> dom;
    DominatingEdgeIndex edges;
    for (const auto& block : function.blocks) {
        std::optional<RangeContext> ranges;
        std::size_t seen = 0;
        for (const auto id : block.values) {
            const auto& v = function.values[id.value];
            if (v.kind != ValueKind::Binary ||
                (v.binary != B::ShiftLeft && v.binary != B::ShiftRightLogical &&
                 v.binary != B::ShiftRightArithmetic) || range_integer_bits(module, v.type) != 64 ||
                function.values[v.operands[1].value].kind == ValueKind::ConstantInteger) continue;
            if (!dom) dom.emplace(function);
            if (!dom->reachable(block.id)) break;
            if (!ranges) {
                ranges.emplace(function, module, *dom);
                assume_dominating_edges(*ranges, function, *dom, block.id, &edges);
            }
            // Only earlier markers apply at this shift.
            while (block.values[seen] != id) {
                const auto& fact = function.values[block.values[seen++].value];
                if (fact.kind == ValueKind::Intrinsic && fact.intrinsic == IntrinsicOperation::Assume)
                    ranges->assume_marker(fact);
            }
            const auto n = ranges->bounds(v.operands[1]);
            if (!n || ranges->infeasible() || n->umax >= 64) continue;
            if (n->umax < 32) words.emplace(id.value, ShiftWord::First);
            else if (n->umin >= 32) words.emplace(id.value, ShiftWord::Second);
        }
    }
    return words;
}

// A local query during folding, before a dominator tree is available.
// Use the same signed and unsigned intervals as the path-sensitive proof.
static std::optional<bool> known_integer_test(const ManagedFunction& function,
                                              const hir::Module& module, ValueId input,
                                              BinaryOperation operation, UInt128 constant) {
    using B = BinaryOperation;
    const auto& v = function.values[input.value];
    const auto bits = range_integer_bits(module, v.type);
    if (!bits || v.rare->patch_sink) return {};
    auto bounds = full_bounds(bits);
    if (v.kind == ValueKind::Binary && v.binary >= B::SignedDivide && v.binary <= B::UnsignedRemainder) {
        const auto& divisor = function.values[v.operands[1].value];
        if (divisor.kind != ValueKind::ConstantInteger || divisor.rare->patch_sink) return {};
        bounds = division_bounds(v.binary, bounds, exact_bounds(divisor.integer, bits));
    } else {
        const auto masks = known_bits(function, module, input);
        if (operation == B::Equal || operation == B::NotEqual) {
            if ((constant.low & ~masks.may.low) || (~constant.low & masks.must.low))
                return operation == B::NotEqual;
        }
        const auto sign = std::uint64_t{1} << (bits - 1);
        bounds.umin = masks.must.low;
        bounds.umax = masks.may.low;
        bounds.smin = as_signed(bounds.umin | (bounds.umax & sign), bits);
        bounds.smax = as_signed((bounds.umax & ~sign) | (bounds.umin & sign), bits);
    }
    return compare(operation, bounds, exact_bounds(constant.low, bits));
}

// Pull an integer test back through a single-use operation. Do not keep
// its inputs alive past another use, or change a shared constant in place.
bool simplify_integer_test(ManagedFunction& function, const hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           ManagedBlock& block, std::size_t& position, std::span<const unsigned> readers) {
    using B = BinaryOperation;
    const auto id = block.values[position];
    const auto& test = function.values[id.value];
    const bool zero = test.kind == ValueKind::Unary;
    const auto get = [&](ValueId v) -> const ManagedValue& { return function.values[v.value]; };
    auto x = test.operands[0];
    auto y = zero ? x : test.operands[1];
    auto op = zero ? B::Equal : test.binary;
    if (get(x).kind == ValueKind::ConstantInteger && !zero) {
        std::swap(x, y);
        op = swapped_comparison(op);
    }
    const auto& a = get(x);
    const auto& b = get(y);
    if (a.kind != ValueKind::Binary && a.kind != ValueKind::Unary && a.kind != ValueKind::Cast &&
        a.kind != ValueKind::Select && (zero || b.kind != ValueKind::Binary)) return false;
    const auto bits = range_integer_bits(module, a.type);
    if (!bits || a.type != b.type || test.rare->patch_sink || a.rare->patch_sink || b.rare->patch_sink)
        return false;
    const bool equality = op == B::Equal || op == B::NotEqual;
    const auto single = [&](ValueId v) {
        return options.tree_dce && v.value < readers.size() && readers[v.value] == 1;
    };
    const auto compare_with = [&](ValueId left, ValueId right) {
        if (get(left).type != get(right).type) return false;
        auto& result = function.values[id.value];
        result.kind = ValueKind::Binary;
        result.binary = op;
        result.operands = {left, right};
        return true;
    };
    const auto literal = [&](ValueId left, std::uint64_t n) {
        if (!zero && b.kind == ValueKind::ConstantInteger && b.integer == n && b.type == get(left).type)
            return compare_with(left, y);
        ManagedValue c;
        c.kind = ValueKind::ConstantInteger;
        c.id = {static_cast<std::uint32_t>(function.values.size())};
        c.integer = n;
        c.type = get(left).type;
        c.location = test.location;
        c.inline_site = test.inline_site;
        const auto fresh = c.id;
        function.values.push_back(std::move(c));
        block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position++), fresh);
        return compare_with(left, fresh);
    };
    const auto truth = [&](bool yes) {
        auto& result = function.values[id.value];
        result.kind = ValueKind::ConstantInteger;
        result.integer = yes;
        result.integer_high = 0;
        result.operands.clear();
        return true;
    };
    if (module.type(a.type).builtin == BuiltinType::Bool) return false;
    if (!zero && b.kind != ValueKind::ConstantInteger) {
        // Clearing bits cannot increase an unsigned value. Setting them
        // cannot decrease it. Division and remainder never exceed the dividend.
        if (op >= B::UnsignedLess) {
            for (const auto side : {x, y}) {
                const auto& u = get(side);
                if (u.kind != ValueKind::Binary) continue;
                const auto v = side == x ? y : x;
                const bool mask = u.binary == B::BitAnd || u.binary == B::BitOr;
                if (!mask && u.binary != B::UnsignedDivide && u.binary != B::UnsignedRemainder) continue;
                if (u.operands[0] != v && !(mask && u.operands[1] == v)) continue;
                // Limit this proof to a closed expression. Removing a guard
                // on a shared loop value can change the live ranges around
                // its other uses, even when the comparison is redundant.
                if (!single(side) || v.value >= readers.size() || readers[v.value] != 2) continue;
                const auto order = (side == x) != (u.binary == B::BitOr) ? op : swapped_comparison(op);
                if (order == B::UnsignedLessEqual || order == B::UnsignedGreater)
                    return truth(order == B::UnsignedLessEqual);
            }
        }
        if (a.kind == ValueKind::Unary && b.kind == ValueKind::Unary &&
            a.unary == b.unary && single(x) && single(y)) {
            if (a.unary == UnaryOperation::BitNot)
                return compare_with(b.operands[0], a.operands[0]);
            if (equality && a.unary == UnaryOperation::Negate)
                return compare_with(a.operands[0], b.operands[0]);
        }
        if (!equality) return false;
        // Cancellation in either operand, including a common subtrahend.
        for (const auto side : {x, y}) {
            const auto other = side == x ? y : x;
            const auto& u = get(side);
            const auto& v = get(other);
            if (u.kind != ValueKind::Binary ||
                (u.binary != B::Add && u.binary != B::Subtract && u.binary != B::BitXor) ||
                !single(side)) continue;
            for (unsigned i = 0; i < 2; ++i) {
                if (u.operands[i] == other && (i == 0 || u.binary != B::Subtract))
                    return literal(u.operands[1 - i], 0);
                if (v.kind != ValueKind::Binary || v.binary != u.binary || !single(other)) continue;
                for (unsigned j = 0; j < 2; ++j) {
                    if (u.binary == B::Subtract && i != j) continue;
                    const auto& p = get(u.operands[i]);
                    const auto& q = get(v.operands[j]);
                    if (p.id == q.id || (p.kind == ValueKind::ConstantInteger && q.kind == p.kind &&
                        !p.rare->patch_sink && !q.rare->patch_sink && p.integer == q.integer))
                        return compare_with(u.operands[1 - i], v.operands[1 - j]);
                }
            }
        }
        return false;
    }

    const auto mask = unsigned_max(bits);
    const auto k = zero ? 0 : b.integer & mask;
    if (a.kind == ValueKind::Cast &&
        (a.cast == CastOperation::ZeroExtend || a.cast == CastOperation::SignExtend) &&
        module.type(get(a.operands[0]).type).builtin == BuiltinType::Bool) {
        const auto no = compare(op, exact_bounds(0, bits), exact_bounds(k, bits));
        const auto yes = compare(op, exact_bounds(1, bits), exact_bounds(k, bits));
        if (!no || !yes) return false;
        if (no == yes) return truth(*yes);
        if (!single(x)) return false;
        const auto source = a.operands[0];
        const auto& predicate = get(source);
        // Invert before leaving a dead extension as a second reader.
        if (!*yes && single(source) && predicate.kind == ValueKind::Binary && comparison(predicate.binary) &&
            !predicate.rare->patch_sink && range_integer_bits(module, get(predicate.operands[0]).type)) {
            op = negated_comparison(predicate.binary);
            return compare_with(predicate.operands[0], predicate.operands[1]);
        }
        if (equality) return false;
        op = *yes ? B::NotEqual : B::Equal;
        return literal(source, 0);
    }
    if (a.kind == ValueKind::Select || a.kind == ValueKind::Cast ||
        (a.kind == ValueKind::Binary && ((a.binary >= B::Multiply && a.binary <= B::ShiftRightLogical) ||
         (a.binary == B::Add && a.operands[0] == a.operands[1])))) {
        if (const auto decided = known_integer_test(function, module, x, op, {k}))
            return truth(*decided);
    }
    if (!single(x)) return false;
    // A complement reverses signed as well as unsigned order.
    const auto fold = [&](ValueId base, std::uint64_t n) {
        n &= mask;
        const auto cost = [&](std::uint64_t value) {
            return subtarget.integer_constant_materialization_cost({bits, value, 0, false});
        };
        if (n && n != k) {
            const auto immediate = [&](std::uint64_t value) {
                return subtarget.integer_operation_instructions(CostedIntegerOperation::CompareLess,
                    {bits, op >= B::SignedLess && op <= B::SignedGreaterEqual, value, true}) == 1;
            };
            if (cost(n) > std::max(1U, cost(k)) || (!immediate(n) && immediate(k))) return false;
        }
        return literal(base, n);
    };
    if (a.kind == ValueKind::Unary) {
        if (a.unary == UnaryOperation::BitNot) {
            op = swapped_comparison(op);
            return fold(a.operands[0], ~k);
        }
        if (equality && a.unary == UnaryOperation::Negate) return fold(a.operands[0], -k);
        return false;
    }
    if (a.kind != ValueKind::Binary || !equality) return false;
    const auto left = a.operands[0], right = a.operands[1];
    if (!k && (a.binary == B::Subtract || a.binary == B::BitXor)) {
        // Leave shared bit fields together. Pulling both fields into
        // the comparison can extend two live ranges past other readers
        // and prevent reuse of an existing XOR.
        const auto shared_field = [&](ValueId operand) {
            const auto& field = get(operand);
            return !single(operand) && field.kind == ValueKind::Binary &&
                   (field.binary == B::BitAnd || field.binary == B::BitOr || field.binary == B::BitXor);
        };
        if (a.binary == B::BitXor && shared_field(left) && shared_field(right)) return false;
        return compare_with(left, right);
    }
    const bool reverse = get(left).kind == ValueKind::ConstantInteger;
    const auto base = reverse ? right : left;
    const auto& c = get(reverse ? left : right);
    if (c.kind != ValueKind::ConstantInteger || c.rare->patch_sink) return false;
    switch (a.binary) {
    case B::BitXor: return fold(base, k ^ c.integer);
    case B::Add: return options.fold_constant_additions && fold(base, k - c.integer);
    case B::Subtract: return options.fold_constant_additions &&
        fold(base, reverse ? c.integer - k : c.integer + k);
    case B::Multiply:
        // An odd factor is a unit modulo 2^bits.
        return (c.integer & 1) && fold(base, k * odd_inverse(c.integer));
    default: return false;
    }
}

std::optional<std::pair<std::uint64_t, std::uint64_t>> unsigned_bounds_on_entry(
    const ManagedFunction& function, const hir::Module& module,
    const DominatorTree& dominators, BlockId block, ValueId value) {
    RangeContext context(function, module, dominators);
    assume_dominating_edges(context, function, dominators, block);
    if (const auto bounds = context.bounds(value)) return std::pair{bounds->umin, bounds->umax};
    return std::nullopt;
}

std::optional<std::pair<std::int64_t, std::int64_t>> signed_bounds_on_entry(
    const ManagedFunction& function, const hir::Module& module,
    const DominatorTree& dominators, BlockId block, ValueId value) {
    RangeContext context(function, module, dominators);
    assume_dominating_edges(context, function, dominators, block);
    if (const auto bounds = context.bounds(value)) return std::pair{bounds->smin, bounds->smax};
    return std::nullopt;
}

std::optional<unsigned> range_bounded_passes(
    const ManagedFunction& function, const hir::Module& hir_module,
    const DominatorTree& dominators, BlockId preheader, BlockId header,
    BlockId latch, ValueId test, bool exit_on_true, unsigned limit,
    DominatingEdgeIndex& edges) {
    // Each header phi with the value it enters with and the one the latch
    // passes back.
    struct Recurrence {
        ValueId phi;
        ValueId entry;
        ValueId next;
    };
    std::vector<Recurrence> recurrences;
    for (const auto id : function.blocks[header.value].values) {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Phi) continue;
        std::optional<ValueId> entry;
        std::optional<ValueId> next;
        for (const auto& incoming : value.incoming) {
            if (incoming.predecessor == preheader) entry = incoming.value;
            if (incoming.predecessor == latch) next = incoming.value;
        }
        if (entry && next) recurrences.push_back({id, *entry, *next});
    }
    // The bounds of the phis in the current pass, first from the facts that
    // hold where the loop is entered.
    std::vector<std::pair<ValueId, Bounds>> bounds;
    {
        RangeContext context(function, hir_module, dominators);
        assume_dominating_edges(context, function, dominators, preheader, &edges);
        for (const auto& recurrence : recurrences) {
            if (const auto entered = context.bounds(recurrence.entry)) {
                bounds.emplace_back(recurrence.phi, *entered);
            }
        }
    }
    for (unsigned pass = 0; pass < limit; ++pass) {
        RangeContext context(function, hir_module, dominators);
        for (const auto& [phi, phi_bounds] : bounds) context.bound(phi, phi_bounds);
        if (context.infeasible()) return std::nullopt;
        const auto decided = context.decide(test);
        if (decided == exit_on_true) return pass + 1U;
        // The passes that continue satisfy the test's other outcome.
        if (!decided) context.assume(test, !exit_on_true);
        if (context.infeasible()) return pass + 1U;
        std::vector<std::pair<ValueId, Bounds>> next;
        for (const auto& recurrence : recurrences) {
            if (const auto passed = context.bounds(recurrence.next)) {
                next.emplace_back(recurrence.phi, *passed);
            }
        }
        bounds = std::move(next);
    }
    return std::nullopt;
}

bool first_test_continues(const ManagedFunction& function,
                          const hir::Module& hir_module,
                          const DominatorTree& dominators, BlockId preheader,
                          BlockId header, ValueId test, bool exit_on_true,
                          DominatingEdgeIndex* edges) {
    RangeContext context(function, hir_module, dominators);
    assume_dominating_edges(context, function, dominators, preheader, edges);
    for (const auto id : function.blocks[header.value].values) {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Phi) continue;
        for (const auto& incoming : value.incoming) {
            if (incoming.predecessor == preheader) context.choose(id, incoming.value);
        }
    }
    const auto decided = context.decide(test);
    if (decided) return !context.infeasible() && *decided != exit_on_true;
    const auto& condition = function.values[test.value];
    return condition.kind == ValueKind::Binary &&
           condition.binary == (exit_on_true ? BinaryOperation::Equal : BinaryOperation::NotEqual) &&
           context.distinct_elements(condition.operands[0], condition.operands[1]) &&
           !context.infeasible();
}

} // namespace cross::mir
