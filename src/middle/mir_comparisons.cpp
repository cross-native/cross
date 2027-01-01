// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_comparisons.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_if_conversion.hpp"
#include "middle/mir_mul_div.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool comparison(BinaryOperation operation) {
    return operation >= BinaryOperation::Equal;
}

UInt128 range_modulus(unsigned bits) { return shift_left(UInt128{1}, bits); }

namespace {

IntegerRange complement_range(IntegerRange range) {
    const auto modulus = range_modulus(range.bits);
    range.low = mask_to(add(range.low, range.length), range.bits);
    range.length = subtract(modulus, range.length);
    return range;
}

// The union of two ranges of one value, when it is one range.
std::optional<IntegerRange> union_range(IntegerRange left,
                                        IntegerRange right) {
    const auto modulus = range_modulus(left.bits);
    if (left.length == UInt128{}) return right;
    if (right.length == UInt128{}) return left;
    if (left.length == modulus || right.length == modulus) {
        left.length = modulus;
        return left;
    }
    // RIGHT relative to the start of LEFT.
    const auto start = mask_to(subtract(right.low, left.low), left.bits);
    const auto end = add(start, right.length);
    if (!(left.length < start)) {
        // RIGHT begins inside LEFT or just after it.
        left.length = !(end < modulus) ? modulus : std::max(left.length, end);
        return left;
    }
    // A gap follows LEFT; RIGHT must wrap around to reach LEFT's start.
    if (end < modulus) return std::nullopt;
    const auto overlap = subtract(end, modulus);
    right.length = add(subtract(modulus, start),
                       std::max(left.length, overlap));
    if (modulus < right.length) right.length = modulus;
    return right;
}

} // namespace

// The range of the value a comparison with a constant tests, looking
// through same-width reinterpretation and the addition or subtraction of a
// constant, as `(x - c) <u n` tests x.
std::optional<IntegerRange> comparison_range(const ManagedFunction& function,
                                             const hir::Module& hir_module,
                                             ValueId id) {
    const auto& compare = function.values[id.value];
    if (compare.kind != ValueKind::Binary || !comparison(compare.binary) ||
        compare.operands.size() != 2) {
        return std::nullopt;
    }
    const auto constant_of = [&](ValueId operand) -> std::optional<UInt128> {
        const auto& value = function.values[operand.value];
        if (value.kind != ValueKind::ConstantInteger) return std::nullopt;
        return UInt128{value.integer, value.integer_high};
    };
    auto operation = compare.binary;
    auto tested = compare.operands[0];
    auto constant = constant_of(compare.operands[1]);
    if (!constant) {
        // A constant on the left mirrors the order.
        constant = constant_of(compare.operands[0]);
        tested = compare.operands[1];
        if (!constant || constant_of(tested)) return std::nullopt;
        operation = swapped_comparison(operation);
    }
    const auto type = function.values[tested.value].type;
    const auto bits = type_bits(hir_module, type);
    if (!integer_type(hir_module, type) ||
        type == hir_module.builtin(BuiltinType::Bool) || bits == 0 ||
        bits > 64) {
        return std::nullopt;
    }
    const auto modulus = range_modulus(bits);
    const auto value = mask_to(*constant, bits);
    const auto sign = shift_left(UInt128{1}, bits - 1U);
    IntegerRange range{tested, bits, {}, {}};
    // Signed order is unsigned order with the sign bit flipped.
    bool flipped = false;
    auto bound = value;
    switch (operation) {
    case BinaryOperation::SignedLess:
    case BinaryOperation::SignedLessEqual:
    case BinaryOperation::SignedGreater:
    case BinaryOperation::SignedGreaterEqual:
        flipped = true;
        bound = mask_to(add(value, sign), bits);
        break;
    default: break;
    }
    switch (operation) {
    case BinaryOperation::Equal:
        range.low = value;
        range.length = UInt128{1};
        break;
    case BinaryOperation::NotEqual:
        range.low = mask_to(add(value, UInt128{1}), bits);
        range.length = subtract(modulus, UInt128{1});
        break;
    case BinaryOperation::SignedLess:
    case BinaryOperation::UnsignedLess:
        range.length = bound;
        break;
    case BinaryOperation::SignedLessEqual:
    case BinaryOperation::UnsignedLessEqual:
        range.length = add(bound, UInt128{1});
        break;
    case BinaryOperation::SignedGreater:
    case BinaryOperation::UnsignedGreater:
        range.low = add(bound, UInt128{1});
        range.length = subtract(subtract(modulus, bound), UInt128{1});
        break;
    case BinaryOperation::SignedGreaterEqual:
    case BinaryOperation::UnsignedGreaterEqual:
        range.low = bound;
        range.length = subtract(modulus, bound);
        break;
    default: return std::nullopt;
    }
    if (flipped) range.low = add(range.low, sign);
    range.low = mask_to(range.low, bits);
    if (range.length == UInt128{}) range.low = UInt128{};
    // x in R holds for x = y + c exactly when y is in R - c.
    while (true) {
        const auto& source = function.values[range.tested.value];
        const auto source_type = source.operands.size() == 1
            ? function.values[source.operands[0].value].type
            : hir::TypeId{};
        if (source.kind == ValueKind::Cast &&
            source.cast == CastOperation::Reinterpret &&
            source.operands.size() == 1 &&
            integer_type(hir_module, source_type) &&
            source_type != hir_module.builtin(BuiltinType::Bool) &&
            type_bits(hir_module, source_type) == bits) {
            range.tested = source.operands[0];
            continue;
        }
        if (source.kind != ValueKind::Binary || source.operands.size() != 2 ||
            (source.binary != BinaryOperation::Add &&
             source.binary != BinaryOperation::Subtract)) {
            break;
        }
        const auto right = constant_of(source.operands[1]);
        const auto left = source.binary == BinaryOperation::Add
            ? constant_of(source.operands[0])
            : std::nullopt;
        if (right && !constant_of(source.operands[0])) {
            range.low = source.binary == BinaryOperation::Add
                ? subtract(range.low, *right) : add(range.low, *right);
            range.tested = source.operands[0];
        } else if (left && !right) {
            range.low = subtract(range.low, *left);
            range.tested = source.operands[1];
        } else {
            break;
        }
        range.low = mask_to(range.low, bits);
    }
    return range;
}

// The values for which `a && b` (CONJUNCTION) or `a || b` holds when A
// and B test one integer against constants, when they form one range.
std::optional<IntegerRange> combined_range(const ManagedFunction& function,
                                           const hir::Module& hir_module,
                                           ValueId left, ValueId right,
                                           bool conjunction) {
    const auto first = comparison_range(function, hir_module, left);
    const auto second = comparison_range(function, hir_module, right);
    if (!first || !second || first->tested != second->tested ||
        first->bits != second->bits) {
        return std::nullopt;
    }
    if (!conjunction) return union_range(*first, *second);
    // `a && b` fails where either test fails.
    const auto failing =
        union_range(complement_range(*first), complement_range(*second));
    if (!failing) return std::nullopt;
    return complement_range(*failing);
}

namespace {

// Whether the upper bits H of a run that starts at bit zero are all ones
// while the lower bits L are not all zero, `(x & H) == H && (x & L) != 0`,
// as for a NaN: the run exceeds H. A shift drops the bits above the run,
// for a constant and a mask less. A disjunction tests the opposite.
std::optional<MaskedComparison> full_field_comparison(
    const ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
    ValueId left, ValueId right, bool conjunction) {
    struct Field {
        ValueId tested;
        std::uint64_t mask{}, value{};
        unsigned bits{};
        bool equal{};
    };
    const auto field = [&](ValueId id) -> std::optional<Field> {
        auto range = comparison_range(function, module, id);
        if (!range || range->bits > subtarget.integer_register_bits()) return std::nullopt;
        if (!conjunction) *range = complement_range(*range);
        const bool equal = range->length == UInt128{1};
        if (!equal) *range = complement_range(*range);
        const auto& masked = function.values[range->tested.value];
        if (range->length != UInt128{1} || masked.kind != ValueKind::Binary ||
            masked.binary != BinaryOperation::BitAnd) return std::nullopt;
        for (const unsigned at : {1U, 0U}) {
            const auto& constant = function.values[masked.operands[at].value];
            if (constant.kind != ValueKind::ConstantInteger) continue;
            auto tested = masked.operands[1U - at];
            for (const auto* value = &function.values[tested.value];
                 value->kind == ValueKind::Cast && value->cast == CastOperation::Reinterpret &&
                 integer_type(module, function.values[value->operands.front().value].type);
                 value = &function.values[tested.value]) tested = value->operands.front();
            return Field{tested, mask_to(UInt128{constant.integer}, range->bits).low, range->low.low,
                         range->bits, equal};
        }
        return std::nullopt;
    };
    auto high = field(left), low = field(right);
    if (!high || !low) return std::nullopt;
    if (!high->equal) std::swap(high, low);
    const auto run = high->mask | low->mask;
    if (!high->equal || low->equal || high->value != high->mask || low->value || !low->mask ||
        !high->mask || high->tested != low->tested || (high->mask & low->mask) ||
        (low->mask & (low->mask + 1)) || (run & (run + 1)) ||
        !modular_multiply_type(module, function.values[high->tested.value].type)) return std::nullopt;
    const auto shift = high->bits - static_cast<unsigned>(std::popcount(run));
    return MaskedComparison{high->tested, BinaryOperation::ShiftLeft, UInt128{shift},
                            UInt128{high->mask << shift},
                            conjunction ? BinaryOperation::UnsignedGreater : BinaryOperation::UnsignedLessEqual};
}

} // namespace

// Two singleton sets differing in one bit are exactly the preimage of
// their common bits under AND, or of the larger one under OR of that bit.
// The complement handles a pair of exclusions.
std::optional<MaskedComparison> masked_comparison(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, ValueId left, ValueId right, bool conjunction) {
    if (const auto fields = full_field_comparison(function, module, subtarget, left, right, conjunction))
        return fields;
    const auto& costs = subtarget.target().cost_model;
    if (!costs.immediate_mask_test && !costs.immediate_bit_set) return std::nullopt;
    const auto singleton = [&](ValueId id, bool narrow) -> std::optional<IntegerRange> {
        auto range = comparison_range(function, module, id);
        if (!range) return std::nullopt;
        if (conjunction) *range = complement_range(*range);
        if (range->length != UInt128{1}) return std::nullopt;
        // A promoted comparison can share its input with a narrow truth
        // test even when the extension has other users.
        while (const auto from = narrow ? kept_integer(function, module, range->tested) : std::nullopt) {
            const auto type = function.values[from->value].type;
            const auto bits = type_bits(module, type);
            if (!bits || type == module.builtin(BuiltinType::Bool)) return std::nullopt;
            const auto low = mask_to(range->low, bits);
            if (fold_integer_cast(function.values[range->tested.value].cast,
                                  low, bits, range->bits) != range->low) return std::nullopt;
            range->tested = *from;
            range->low = low;
            range->bits = bits;
        }
        return range;
    };
    const auto operation = conjunction ? BinaryOperation::NotEqual : BinaryOperation::Equal;
    // The target that masks can compare a part of a register; those that set
    // the bit compare the promoted integer.
    for (const bool narrow : {true, false}) {
        if (narrow ? !costs.immediate_mask_test : !costs.immediate_bit_set) continue;
        const auto a = singleton(left, narrow);
        if (!a) continue;
        const auto b = singleton(right, narrow);
        if (!b || a->tested != b->tested) continue;
        const auto difference = a->low.low ^ b->low.low;
        if (!std::has_single_bit(difference)) continue;
        const auto mask = mask_to(UInt128{~difference}, a->bits);
        if (narrow && costs.immediate_mask_test(a->bits, mask.low))
            return MaskedComparison{a->tested, BinaryOperation::BitAnd, mask, bit_and(a->low, mask), operation};
        // A test against zero costs less than another constant.
        if (!narrow && a->low.low && b->low.low && costs.immediate_bit_set(a->bits, difference))
            return MaskedComparison{a->tested, BinaryOperation::BitOr, UInt128{difference},
                                    bit_or(a->low, UInt128{difference}), operation};
    }
    return std::nullopt;
}

RangeComparison emit_masked_comparison(
    ManagedFunction& function, const hir::Module& module, const MaskedComparison& test,
    SourceLocation location, std::optional<InlineSiteId> inline_site, std::vector<ValueId>& values) {
    auto type = function.values[test.tested.value].type;
    const auto append = [&](ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(function.values.size())};
        value.type = type;
        value.location = location;
        value.inline_site = inline_site;
        values.push_back(value.id);
        function.values.push_back(std::move(value));
        return values.back();
    };
    auto masked = test.tested;
    if (test.join == BinaryOperation::ShiftLeft) {
        // Order takes the unsigned type.
        const auto domain = *modular_multiply_type(module, type);
        if (domain != type) {
            auto view = make_cast(function, module, domain, CastOperation::Reinterpret, masked);
            type = domain;
            masked = append(std::move(view));
        }
    }
    if (test.join != BinaryOperation::ShiftLeft || test.operand != UInt128{}) {
        ManagedValue operand;
        make_integer_constant(operand, test.operand);
        const auto constant = append(std::move(operand));
        ManagedValue bits;
        bits.kind = ValueKind::Binary;
        bits.binary = test.join;
        bits.operands = {masked, constant};
        masked = append(std::move(bits));
    }
    ManagedValue expected;
    make_integer_constant(expected, test.expected);
    return {test.operation, masked, append(std::move(expected))};
}

// Whether BLOCK branches on TESTED being one integer: more such tests around a
// pair may all go into one table.
bool tests_equality(const ManagedFunction& function, const hir::Module& hir_module, BlockId block,
                    ValueId tested) {
    const auto& terminator = function.blocks[block.value].terminator;
    if (terminator.kind != TerminatorKind::ConditionalBranch || !terminator.value) return false;
    const auto range = comparison_range(function, hir_module, *terminator.value);
    return range && range->tested == tested &&
           (range->length == UInt128{1} || complement_range(*range).length == UInt128{1});
}

bool continues_equality_test(const ManagedFunction& function, const hir::Module& hir_module, BlockId block,
                             ValueId tested) {
    const auto& predecessors = function.blocks[block.value].predecessors;
    return predecessors.size() == 1 && tests_equality(function, hir_module, predecessors.front(), tested);
}

// Keep four or more equalities of the same integer for table selection.
// At size goals a single destination is better served by a range. Give
// up on proving this after 32 cases, even in a cyclic chain.
bool keep_equality_tests(const ManagedFunction& function, const hir::Module& hir_module, BlockId owner,
                         BlockId inner, BlockId target, BlockId common, bool size) {
    const auto& test = *function.blocks[owner.value].terminator.value;
    const auto range = comparison_range(function, hir_module, test);
    if (!range) return false;
    const auto equality = [&](BlockId block) { return tests_equality(function, hir_module, block, range->tested); };
    unsigned count = equality(owner) + equality(inner);
    if (count == 0) return false;
    bool uniform = size;
    for (auto at = owner; count < 4 && continues_equality_test(function, hir_module, at, range->tested); ++count) {
        uniform = false;
        at = function.blocks[at.value].predecessors.front();
    }
    for (auto at = target; count < (uniform ? 32U : 4U) && equality(at) &&
         function.blocks[at.value].predecessors.size() == 1; ++count) {
        const auto& next = function.blocks[at.value].terminator;
        const unsigned miss = function.values[next.value->value].binary == BinaryOperation::NotEqual ? 0 : 1;
        if (next.successors[1U - miss] != common) uniform = false;
        at = next.successors[miss];
    }
    return count >= (uniform ? 32U : 4U);
}

// The unsigned comparison that holds exactly for the values in RANGE,
// which holds for some values but not all: the offset of the tested value
// from the start of RANGE `<=u` its span or, when the complement is
// shorter, the offset from the complement's start `>u` its span, in the
// unsigned type of the value's width. The operands are appended to VALUES.
std::optional<RangeComparison> emit_range_comparison(
    ManagedFunction& function, const hir::Module& hir_module,
    IntegerRange range, SourceLocation location,
    std::optional<InlineSiteId> inline_site, std::vector<ValueId>& values) {
    const auto modulus = range_modulus(range.bits);
    const auto domain = modular_multiply_type(
        hir_module, function.values[range.tested.value].type);
    if (range.length == UInt128{} || range.length == modulus || !domain ||
        type_bits(hir_module, *domain) != range.bits) {
        return std::nullopt;
    }
    const bool inside = !(subtract(modulus, range.length) < range.length);
    if (!inside) range = complement_range(range);
    const auto append = [&](ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(function.values.size())};
        value.type = *domain;
        value.location = location;
        value.inline_site = inline_site;
        values.push_back(value.id);
        function.values.push_back(std::move(value));
        return values.back();
    };
    const auto constant = [&](UInt128 integer) {
        ManagedValue value;
        make_integer_constant(value, integer);
        return append(std::move(value));
    };
    auto offset = range.tested;
    if (function.values[offset.value].type != *domain) {
        offset = append(make_cast(function, hir_module, *domain,
                                  CastOperation::Reinterpret, offset));
    }
    if (range.low != UInt128{}) {
        ManagedValue difference;
        difference.kind = ValueKind::Binary;
        difference.binary = BinaryOperation::Subtract;
        difference.operands = {offset, constant(range.low)};
        offset = append(std::move(difference));
    }
    const auto span = constant(subtract(range.length, UInt128{1}));
    return RangeComparison{inside ? BinaryOperation::UnsignedLessEqual
                                  : BinaryOperation::UnsignedGreater,
                           offset, span};
}

namespace {

struct EncodedTest {
    ValueId test;
    UInt128 no, yes;
};

// Follow a short chain of integer views. Evaluate both outcomes, so a
// truncation or mask cannot silently turn a non-boolean value into one.
std::optional<EncodedTest> encoded_test(const ManagedFunction& function,
                                        const hir::Module& module, ValueId id,
                                        unsigned depth = 0) {
    const auto& v = function.values[id.value];
    if (v.rare->patch_sink) return {};
    if (v.type == module.builtin(BuiltinType::Bool)) return EncodedTest{id, {}, UInt128{1}};
    if (depth == 8 || !integer_type(module, v.type)) return {};
    const auto literal = [&](ValueId input) -> std::optional<UInt128> {
        const auto& value = function.values[input.value];
        if (value.kind != ValueKind::ConstantInteger) return {};
        return UInt128{value.integer, value.integer_high};
    };
    if (v.kind == ValueKind::Select) {
        const auto a = literal(v.operands[1]), b = literal(v.operands[2]);
        if (a && b) return EncodedTest{v.operands[0], *b, *a};
        return {};
    }
    using B = BinaryOperation;
    const auto bits = type_bits(module, v.type);
    if (!bits || bits > 128) return {};
    const auto map = [&](ValueId input, auto convert) -> std::optional<EncodedTest> {
        const auto source = encoded_test(function, module, input, depth + 1);
        if (!source) return {};
        const auto no = convert(source->no), yes = convert(source->yes);
        if (!no || !yes) return {};
        return EncodedTest{source->test, *no, *yes};
    };
    if (v.kind == ValueKind::Cast) {
        const auto input = v.operands.front();
        const auto from = type_bits(module, function.values[input.value].type);
        return map(input, [&](UInt128 n) { return fold_integer_cast(v.cast, n, from, bits); });
    }
    if (v.kind == ValueKind::Unary && v.unary == UnaryOperation::Negate)
        return map(v.operands.front(), [&](UInt128 n) { return fold_integer_binary(B::Subtract, {}, n, bits); });
    if (v.kind != ValueKind::Binary ||
        (v.binary != B::BitAnd && v.binary != B::BitOr && v.binary != B::BitXor &&
         v.binary != B::ShiftLeft && v.binary != B::Subtract)) return {};
    auto input = v.operands[0];
    auto mask = literal(v.operands[1]);
    if (!mask && v.binary != B::ShiftLeft && v.binary != B::Subtract) {
        mask = literal(input);
        input = v.operands[1];
    }
    if (!mask) return {};
    return map(input, [&](UInt128 n) { return fold_integer_binary(v.binary, n, *mask, bits); });
}

// A sole user may immediately test this encoding and widen
// the answer again. Keep the last boolean in such a chain as
// the comparison, so a branch need not materialize its result.
std::pair<ValueId, BinaryOperation> boolean_user(
    const ManagedFunction& function, const hir::Module& hir_module,
    const UseLists& uses, ValueId id, UInt128 a, UInt128 b, BinaryOperation operation) {
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    auto result_id = id;
    auto answer = operation;
    for (auto at = id; at.value < uses.value_count() && uses.uses(at).size() == 1;) {
        const auto& use = uses.uses(at).front();
        if (use.kind != UseKind::Operand || !use.user) break;
        const auto& user = function.values[use.user->value];
        if (user.rare->patch_sink || use.index >= user.operands.size() ||
            user.operands[use.index] != at || !integer_type(hir_module, user.type)) break;
        if (user.kind == ValueKind::Cast) {
            const auto from = type_bits(hir_module, function.values[at.value].type);
            const auto to = type_bits(hir_module, user.type);
            const auto x = fold_integer_cast(user.cast, a, from, to);
            const auto y = fold_integer_cast(user.cast, b, from, to);
            if (!x || !y) break;
            a = *x;
            b = *y;
        } else if (user.kind == ValueKind::Unary && user.unary == UnaryOperation::IsZero) {
            a = UInt128{a == UInt128{}};
            b = UInt128{b == UInt128{}};
        } else if (user.kind == ValueKind::Binary &&
                   (user.binary == BinaryOperation::Equal || user.binary == BinaryOperation::NotEqual)) {
            const auto& constant = function.values[user.operands[1 - use.index].value];
            if (constant.kind != ValueKind::ConstantInteger) break;
            const bool equal = user.binary == BinaryOperation::Equal;
            a = UInt128{constant_integer(constant, a) == equal};
            b = UInt128{constant_integer(constant, b) == equal};
        } else break;
        if (a == b) break;
        at = user.id;
        if (user.type != boolean) continue;
        if (UInt128{1} < a || UInt128{1} < b) break;
        result_id = at;
        answer = a == UInt128{} ? operation
                                : *negated_integer_comparison(operation);
    }
    return {result_id, answer};
}

} // namespace

// Folds the conjunction or disjunction of two tests of one integer against
// constants into one test when the values for which it holds form one
// circular range: `x < -C || x > C` becomes `(unsigned)(x + C) > 2C`.
// Lineage: GCC fold_range_test and reassoc optimize_range_tests, LLVM
// InstCombine foldAndOrOfICmpsUsingRanges.
void fold_range_tests(ManagedFunction& function, const hir::Module& hir_module,
                      const Subtarget& subtarget) {
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    if (!boolean) return;
    std::optional<UseLists> uses;
    for (std::size_t block_index = 0; block_index < function.blocks.size();
         ++block_index) {
        for (std::size_t position = 0;
             position < function.blocks[block_index].values.size();
             ++position) {
            const auto id = function.blocks[block_index].values[position];
            const auto combine = function.values[id.value];
            if (combine.kind != ValueKind::Binary ||
                (combine.binary != BinaryOperation::BitOr &&
                 combine.binary != BinaryOperation::BitAnd) ||
                combine.operands.size() != 2 || combine.rare->patch_sink ||
                !integer_type(hir_module, combine.type) ||
                combine.operands[0] == combine.operands[1]) {
                continue;
            }
            // Each input encodes a predicate as two integer constants.
            // Combining them must have one result on all three failing
            // (AND) or passing (OR) combinations, including the high bits.
            const auto left = encoded_test(function, hir_module, combine.operands[0]);
            if (!left) continue;
            const auto right = encoded_test(function, hir_module, combine.operands[1]);
            if (!right || left->test == right->test) continue;
            const auto join = [&](UInt128 a, UInt128 b) {
                return combine.binary == BinaryOperation::BitAnd ? bit_and(a, b) : bit_or(a, b);
            };
            const auto no = join(left->no, right->no);
            const auto yes = join(left->yes, right->yes);
            const auto mixed = join(left->yes, right->no);
            if (no == yes || mixed != join(left->no, right->yes) ||
                (mixed != no && mixed != yes)) continue;
            const auto folded = combined_range(
                function, hir_module, left->test, right->test, mixed == no);
            const auto masked = folded ? std::nullopt : masked_comparison(
                function, hir_module, subtarget, left->test, right->test, mixed == no);
            if (!folded && !masked) continue;
            if (!uses) uses.emplace(function);
            const auto single = [&](ValueId value) {
                return value.value < uses->value_count() && uses->uses(value).size() == 1;
            };
            if (!single(left->test) || !single(right->test) ||
                !single(combine.operands[0]) || !single(combine.operands[1])) continue;
            if (folded && (folded->length == UInt128{} ||
                           folded->length == range_modulus(folded->bits))) {
                make_integer_constant(function.values[id.value],
                                      folded->length == UInt128{} ? no : yes);
                continue;
            }
            std::vector<ValueId> inserted;
            const auto comparison = masked ? emit_masked_comparison(
                function, hir_module, *masked, combine.location, combine.inline_site, inserted)
                : emit_range_comparison(
                function, hir_module, *folded, combine.location,
                combine.inline_site, inserted);
            if (!comparison) continue;
            const auto [result_id, answer] = boolean_user(
                function, hir_module, *uses, id, no, yes, comparison->operation);
            if (result_id != id || combine.type == *boolean) {
                auto& result = function.values[result_id.value];
                result.kind = ValueKind::Binary;
                result.binary = answer;
                result.operands = {comparison->offset, comparison->span};
            } else {
                auto predicate = combine;
                predicate.type = *boolean;
                predicate.binary = comparison->operation;
                predicate.operands = {comparison->offset, comparison->span};
                const auto append = [&](ManagedValue value) {
                    value.id = {static_cast<std::uint32_t>(function.values.size())};
                    inserted.push_back(value.id);
                    function.values.push_back(std::move(value));
                    return inserted.back();
                };
                const auto test = append(std::move(predicate));
                if (no == UInt128{} && yes == UInt128{1}) {
                    auto& result = function.values[id.value];
                    result.kind = ValueKind::Cast;
                    result.cast = CastOperation::ZeroExtend;
                    result.operands = {test};
                } else {
                    auto arm = combine;
                    make_integer_constant(arm, yes);
                    const auto truth = append(arm);
                    make_integer_constant(arm, no);
                    const auto falsity = append(arm);
                    auto& result = function.values[id.value];
                    result.kind = ValueKind::Select;
                    result.operands = {test, truth, falsity};
                }
            }
            auto& values = function.blocks[block_index].values;
            values.insert(values.begin() + static_cast<std::ptrdiff_t>(position),
                          inserted.begin(), inserted.end());
            position += inserted.size();
        }
    }
}

namespace {

// The dividends whose truncated quotient by DIVISOR lies in RANGE, a
// circular range of quotients: one circular range, since a positive
// divisor keeps the order of the dividends (signed order for a signed
// division). Ranges are intersected with the quotients that occur, so a
// test in the other order also maps.
std::optional<IntegerRange> quotient_preimage(IntegerRange range,
                                              ValueId dividend,
                                              std::uint64_t divisor,
                                              bool is_signed) {
    const auto bits = range.bits;
    const auto modulus = range_modulus(bits);
    if (bits == 0 || bits > 64 || divisor == 0 ||
        (is_signed && (divisor >> (bits - 1U)) != 0)) {
        return std::nullopt;
    }
    const auto all = mask_to(bit_not(UInt128{}), bits).low;
    const auto sign = std::uint64_t{1} << (bits - 1U);
    // Signed order is unsigned order with the sign bit flipped.
    const auto flip = is_signed ? sign : 0U;
    const auto as_signed = [&](std::uint64_t ordered) {
        auto raw = ordered ^ sign;
        if (bits < 64 && (raw & sign) != 0) raw |= ~all;
        return static_cast<std::int64_t>(raw);
    };
    const auto ordered = [&](std::int64_t value) {
        return (static_cast<std::uint64_t>(value) & all) ^ sign;
    };
    const auto divide = static_cast<std::int64_t>(divisor);
    const auto smin = as_signed(0);
    const auto smax = as_signed(all);
    const auto quotient_low = is_signed ? ordered(smin / divide) : 0U;
    const auto quotient_high =
        is_signed ? ordered(smax / divide) : all / divisor;
    IntegerRange result{dividend, bits, {}, {}};
    if (range.length == UInt128{} || range.length == modulus) {
        result.length = range.length;
        return result;
    }
    // A range that wraps in the order maps through its complement.
    auto low = (range.low.low ^ flip) & all;
    const bool wraps = modulus < add(UInt128{low}, range.length);
    if (wraps) {
        range = complement_range(range);
        low = (range.low.low ^ flip) & all;
    }
    const auto first = std::max(low, quotient_low);
    const auto last =
        std::min(low + (range.length.low - 1U), quotient_high);
    if (first <= last) {
        std::uint64_t from;
        std::uint64_t to;
        if (!is_signed) {
            from = first * divisor;
            to = last == quotient_high ? all : (last + 1U) * divisor - 1U;
        } else {
            const auto quotient_first = as_signed(first);
            const auto quotient_last = as_signed(last);
            from = first == quotient_low ? ordered(smin)
                 : quotient_first > 0 ? ordered(quotient_first * divide)
                                      : ordered(quotient_first * divide -
                                                (divide - 1));
            to = last == quotient_high ? ordered(smax)
               : quotient_last >= 0 ? ordered(quotient_last * divide +
                                              (divide - 1))
                                    : ordered(quotient_last * divide);
        }
        result.low = UInt128{(from ^ flip) & all};
        result.length = add(UInt128{to - from}, UInt128{1});
    }
    return wraps ? complement_range(result) : result;
}

} // namespace

// A comparison of a quotient by a positive constant with a constant tests
// a range of the dividend, so it no longer waits for the division: an
// unsigned `x / 10 != 0` is `x >u 9`, and a signed `x / 10 == 0` is
// `x + 9 <=u 18`. A dividend that is itself such a quotient is tested in
// turn, so `x / 10 / 10 != 0` is `x >u 99`. A comparison with zero, which
// branches test at no cost, one that needs an offset, and any under a size
// goal replace only one whose quotient nothing else reads, so that the
// fold adds no operation and keeps no further value live; without dead
// value elimination (REMOVES_DEAD) no quotient dies. A signed
// remainder by a power of two that nothing else reads, compared with a
// constant for equality, tests the dividend's low bits and, for a nonzero
// constant, its sign. Lineage: LLVM InstCombine foldICmpDivConstant and
// foldICmpSRemConstant; GCC match.pd range tests of X / C1 op C2.
void fold_quotient_comparisons(ManagedFunction& function,
                               const hir::Module& hir_module, bool size_goal,
                               const Subtarget& subtarget, const CompilerOptions& options) {
    const bool removes_dead = options.tree_dce;
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    if (!boolean) return;
    std::optional<UseLists> uses;
    std::vector<std::size_t> readers;
    const auto single_use = [&](ValueId id) {
        if (!uses) uses.emplace(function);
        if (!readers.empty()) return readers[id.value] == 1;
        return uses->uses(id).size() == 1;
    };
    // Only comparisons change, and none of the new expressions divides.
    // The original list still finds every division sharing a dividend
    // in fold_divisibility. Keep the counts for dies_with up to date
    // without walking the whole function after each rewrite.
    const auto update_uses = [&](const ManagedValue& before, std::span<const ValueId> inserted) {
        if (!uses) return;
        const bool first = readers.empty();
        readers.resize(function.values.size());
        if (first) {
            for (std::uint32_t i = 0; i < uses->value_count(); ++i)
                readers[i] = uses->uses({i}).size();
        }
        for (const auto input : before.operands) --readers[input.value];
        const auto count = [&](ValueId id) {
            for (const auto input : function.values[id.value].operands) ++readers[input.value];
        };
        count(before.id);
        for (const auto id : inserted) count(id);
    };
    // Whether the values from the tested operand of COMPARE down to TESTED,
    // through the views and constant offsets that comparison_range looks
    // through, have no other use, so that they die with the comparison.
    const auto dies_with = [&](const ManagedValue& compare, ValueId tested) {
        if (!removes_dead) return false;
        const auto constant = [&](ValueId operand) {
            return function.values[operand.value].kind ==
                   ValueKind::ConstantInteger;
        };
        auto at = constant(compare.operands[1]) ? compare.operands[0]
                                                : compare.operands[1];
        for (unsigned depth = 0; depth < 64; ++depth) {
            if (!single_use(at)) return false;
            if (at == tested) return true;
            const auto& value = function.values[at.value];
            if (value.kind == ValueKind::Cast && value.operands.size() == 1) {
                at = value.operands[0];
            } else if (value.kind == ValueKind::Binary &&
                       value.operands.size() == 2) {
                at = constant(value.operands[1]) ? value.operands[0]
                                                 : value.operands[1];
            } else {
                return false;
            }
        }
        return false;
    };
    // The positive constant that ID divides by, with its signedness and
    // dividend, at the width of the division.
    struct Division {
        ValueId dividend;
        std::uint64_t divisor{};
        bool is_signed{};
        bool remainder{};
    };
    const auto division_of = [&](ValueId id) -> std::optional<Division> {
        const auto& value = function.values[id.value];
        const bool quotient = value.binary == BinaryOperation::SignedDivide ||
                              value.binary == BinaryOperation::UnsignedDivide;
        if (value.kind != ValueKind::Binary || value.operands.size() != 2 ||
            (!quotient && value.binary != BinaryOperation::SignedRemainder &&
             value.binary != BinaryOperation::UnsignedRemainder)) {
            return std::nullopt;
        }
        const auto bits = type_bits(hir_module, value.type);
        const auto divisor =
            folded_integer_constant(function, hir_module, value.operands[1]);
        if (!integer_type(hir_module, value.type) || value.type == *boolean ||
            bits == 0 || bits > 64 || !divisor || divisor->high != 0 ||
            divisor->low == 0 ||
            type_bits(hir_module, function.values[value.operands[0].value].type) !=
                bits) {
            return std::nullopt;
        }
        return Division{value.operands[0], divisor->low,
                        value.binary == BinaryOperation::SignedDivide ||
                            value.binary == BinaryOperation::SignedRemainder,
                        !quotient};
    };
    for (std::size_t block_index = 0; block_index < function.blocks.size();
         ++block_index) {
        for (std::size_t position = 0;
             position < function.blocks[block_index].values.size();
             ++position) {
            const auto id = function.blocks[block_index].values[position];
            const auto compare = function.values[id.value];
            if (compare.kind != ValueKind::Binary || !comparison(compare.binary) ||
                compare.operands.size() != 2 || compare.type != *boolean) {
                continue;
            }
            const auto range = comparison_range(function, hir_module, id);
            if (!range) continue;
            const auto division = division_of(range->tested);
            if (!division) {
                // An offset range touching either end of signed or unsigned
                // order needs only one comparison, even across wraparound.
                using B = BinaryOperation;
                if (!options.fold_constant_additions || !removes_dead ||
                    compare.binary < B::SignedLess || range->length == UInt128{} ||
                    range->length == range_modulus(range->bits)) continue;
                const auto& input = function.values[compare.operands[0].value];
                if (input.kind != ValueKind::Binary || input.id == range->tested ||
                    input.rare->patch_sink || compare.rare->patch_sink ||
                    (input.binary != B::Add && input.binary != B::Subtract) ||
                    input.operands[0] != range->tested) continue;
                const auto sign = shift_left(UInt128{1}, range->bits - 1);
                const auto end = mask_to(add(range->low, range->length), range->bits);
                const auto low = range->low;
                B relation;
                auto bound = end;
                if (low == UInt128{}) relation = B::UnsignedLess;
                else if (low == sign) relation = B::SignedLess;
                else if (end == UInt128{} || end == sign) {
                    relation = end == UInt128{} ? B::UnsignedGreaterEqual : B::SignedGreaterEqual;
                    bound = low;
                } else continue;
                if (!single_use(input.id) || subtarget.integer_constant_materialization_cost(
                        {range->bits, bound.low, 0, false}) > 1) continue;
                ManagedValue literal;
                literal.type = function.values[range->tested.value].type;
                literal.location = compare.location;
                literal.inline_site = compare.inline_site;
                make_integer_constant(literal, bound);
                const ValueId fresh{static_cast<std::uint32_t>(function.values.size())};
                literal.id = fresh;
                function.values.push_back(std::move(literal));
                auto& test = function.values[id.value];
                test.binary = relation;
                test.operands = {range->tested, fresh};
                update_uses(compare, std::span{&fresh, 1});
                auto& values = function.blocks[block_index].values;
                values.insert(values.begin() + static_cast<std::ptrdiff_t>(position++), fresh);
                continue;
            }
            std::vector<ValueId> inserted;
            auto& values = function.blocks[block_index].values;
            if (division->remainder) {
                // Only equality, of the remainder itself.
                const bool equal = compare.binary == BinaryOperation::Equal;
                const auto bits = range->bits;
                const auto divisor = division->divisor;
                const auto tested = compare.operands[0] == range->tested
                                        ? compare.operands[1]
                                        : compare.operands[0];
                const auto constant =
                    folded_integer_constant(function, hir_module, tested);
                if (!constant || (!equal && compare.binary != BinaryOperation::NotEqual) ||
                    (compare.operands[0] != range->tested &&
                     compare.operands[1] != range->tested) ||
                    !dies_with(compare, range->tested)) {
                    continue;
                }
                const auto all = mask_to(bit_not(UInt128{}), bits).low;
                const auto sign = std::uint64_t{1} << (bits - 1U);
                const auto value = constant->low & all;
                if (!division->is_signed || !std::has_single_bit(divisor) ||
                    (divisor & sign) != 0 || divisor < 2) {
                    if (!size_goal && options.div_by_constant && bits >= 32 &&
                        fold_divisibility(function, hir_module, subtarget, options, *uses,
                                          compare, range->tested, divisor, bits, value, inserted)) {
                        update_uses(compare, inserted);
                        values.insert(values.begin() + static_cast<std::ptrdiff_t>(position),
                                      inserted.begin(), inserted.end());
                        position += inserted.size();
                    }
                    continue;
                }
                // A nonzero remainder has the sign of the dividend.
                const auto magnitude = (value & sign) != 0 ? ((~value + 1U) & all)
                                                           : value;
                if (value != 0 && magnitude >= divisor) {
                    make_integer_constant(function.values[id.value],
                                          equal ? UInt128{} : UInt128{1});
                    update_uses(compare, inserted);
                    continue;
                }
                const auto mask = value == 0 ? divisor - 1U
                                             : sign | (divisor - 1U);
                const auto type = function.values[range->tested.value].type;
                const auto append = [&](ManagedValue appended) {
                    appended.id = {static_cast<std::uint32_t>(function.values.size())};
                    appended.type = type;
                    appended.location = compare.location;
                    appended.inline_site = compare.inline_site;
                    inserted.push_back(appended.id);
                    function.values.push_back(std::move(appended));
                    return inserted.back();
                };
                ManagedValue mask_constant;
                make_integer_constant(mask_constant, UInt128{mask});
                const auto mask_id = append(std::move(mask_constant));
                ManagedValue masked;
                masked.kind = ValueKind::Binary;
                masked.binary = BinaryOperation::BitAnd;
                masked.operands = {division->dividend, mask_id};
                const auto masked_id = append(std::move(masked));
                ManagedValue expected;
                make_integer_constant(expected, UInt128{value & mask});
                const auto expected_id = append(std::move(expected));
                auto& rewritten = function.values[id.value];
                rewritten.operands = {masked_id, expected_id};
            } else {
                const auto preimage =
                    quotient_preimage(*range, division->dividend,
                                      division->divisor, division->is_signed);
                if (!preimage) continue;
                const auto modulus = range_modulus(preimage->bits);
                if (preimage->length == UInt128{} ||
                    preimage->length == modulus) {
                    make_integer_constant(function.values[id.value],
                                          preimage->length == UInt128{}
                                              ? UInt128{} : UInt128{1});
                    update_uses(compare, inserted);
                    continue;
                }
                // The shorter of the range and its complement, as
                // emit_range_comparison tests it, needs an offset unless
                // it starts at zero.
                const bool inside =
                    !(subtract(modulus, preimage->length) < preimage->length);
                const auto tested =
                    inside ? *preimage : complement_range(*preimage);
                const auto constant = folded_integer_constant(
                    function, hir_module,
                    function.values[compare.operands[1].value].kind ==
                            ValueKind::ConstantInteger
                        ? compare.operands[1] : compare.operands[0]);
                const bool zero_test = constant && *constant == UInt128{};
                if ((tested.low != UInt128{} || size_goal || zero_test) &&
                    !dies_with(compare, range->tested)) {
                    continue;
                }
                const auto emitted = emit_range_comparison(
                    function, hir_module, *preimage, compare.location,
                    compare.inline_site, inserted);
                if (!emitted) continue;
                auto& rewritten = function.values[id.value];
                rewritten.binary = emitted->operation;
                rewritten.operands = {emitted->offset, emitted->span};
            }
            update_uses(compare, inserted);
            values.insert(values.begin() + static_cast<std::ptrdiff_t>(position),
                          inserted.begin(), inserted.end());
            // Test the rewritten comparison again; each fold moves it to an
            // earlier definition, so this ends.
            position += inserted.size() - 1U;
        }
    }
}

std::optional<BinaryOperation> negated_integer_comparison(
    BinaryOperation operation);

namespace {

// Computes `condition ? when_true : when_false` for integer constants of
// which one is zero and the other one, a power of two, or all ones, as the
// extended condition or its negation, shifted or negated. Emitted values are
// appended to the function and to `emitted`.
std::optional<ValueId> conditional_constant(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget* offsets, std::vector<ValueId>& emitted,
    ValueId condition, hir::TypeId type, const ManagedValue& when_true,
    const ManagedValue& when_false, SourceLocation location) {
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    const auto bits = type_bits(hir_module, type);
    if (!boolean || function.values[condition.value].type != *boolean ||
        !integer_type(hir_module, type) || bits == 0 ||
        when_true.kind != ValueKind::ConstantInteger ||
        when_false.kind != ValueKind::ConstantInteger ||
        when_true.type != type || when_false.type != type) {
        return std::nullopt;
    }
    const auto truth = mask_to(UInt128{when_true.integer, when_true.integer_high}, bits);
    const auto falsity = mask_to(UInt128{when_false.integer, when_false.integer_high}, bits);
    // Distinct literal definitions can agree, as in x || true. Both
    // constants are available after merging the arms. Leave evaluation
    // of the condition to ordinary dead-value elimination.
    if (truth == falsity) return when_true.id;
    const auto all_ones = mask_to(bit_not(UInt128{}), bits);
    const auto shape = [&](UInt128 value) {
        return value != UInt128{} && (power_of_two(value) || value == all_ones);
    };
    // Given `offsets`, the subtarget, where it branches to select, constants
    // that differ by a power of two (or by one, downward) are the false one
    // plus the scaled condition. Wide arithmetic has already been split,
    // so only introduce an add the target can still select.
    bool invert = truth == UInt128{};
    auto magnitude = invert ? falsity : truth;
    std::optional<UInt128> base;
    if ((invert ? truth : falsity) != UInt128{} && type != *boolean && offsets &&
        bits <= offsets->selected_integer_bits() && !offsets->select_cost({bits, false, false, true})) {
        invert = false;
        magnitude = mask_to(subtract(truth, falsity), bits);
        base = falsity;
    }
    if ((!base && (invert ? truth : falsity) != UInt128{}) || !shape(magnitude) ||
        (type == *boolean && magnitude != UInt128{1})) {
        return std::nullopt;
    }
    const auto emit = [&](ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        value.location = location;
        emitted.push_back(value.id);
        function.values.push_back(std::move(value));
        return emitted.back();
    };
    auto result = condition;
    if (invert) {
        const auto source = function.values[condition.value];
        const auto inverse =
            source.kind == ValueKind::Binary && source.operands.size() == 2 &&
                    (integer_type(hir_module,
                                  function.values[source.operands[0].value].type) ||
                     pointer_type(hir_module,
                                  function.values[source.operands[0].value].type))
                ? negated_integer_comparison(source.binary)
                : std::nullopt;
        ManagedValue negation;
        negation.type = *boolean;
        if (inverse) {
            negation.kind = ValueKind::Binary;
            negation.binary = *inverse;
            negation.operands = source.operands;
        } else {
            negation.kind = ValueKind::Unary;
            negation.unary = UnaryOperation::IsZero;
            negation.operands = {condition};
        }
        result = emit(std::move(negation));
    }
    if (type != *boolean) {
        result = emit(make_cast(function, hir_module, type, CastOperation::ZeroExtend, result));
    }
    if (magnitude == all_ones) {
        ManagedValue negation;
        negation.type = type;
        negation.kind = ValueKind::Unary;
        negation.unary = UnaryOperation::Negate;
        negation.operands = {result};
        result = emit(std::move(negation));
    } else if (magnitude != UInt128{1}) {
        ManagedValue amount;
        amount.type = type;
        amount.kind = ValueKind::ConstantInteger;
        amount.integer = magnitude.high != 0
            ? 64U + static_cast<unsigned>(std::countr_zero(magnitude.high))
            : static_cast<unsigned>(std::countr_zero(magnitude.low));
        ManagedValue shift;
        shift.type = type;
        shift.kind = ValueKind::Binary;
        shift.binary = BinaryOperation::ShiftLeft;
        shift.operands = {result, emit(std::move(amount))};
        result = emit(std::move(shift));
    }
    if (!base) return result;
    ManagedValue constant;
    constant.type = type;
    constant.kind = ValueKind::ConstantInteger;
    constant.integer = base->low;
    constant.integer_high = base->high;
    ManagedValue sum;
    sum.type = type;
    sum.kind = ValueKind::Binary;
    sum.binary = BinaryOperation::Add;
    sum.operands = {result, emit(std::move(constant))};
    return emit(std::move(sum));
}

// Computes `condition ? when_true : when_false` where one is zero or one and
// the other a second test of the integer that CONDITION compares with a
// constant, when all of it holds for one range, `c >= 'a' && c <= 'z'`, or
// for two integers that differ in one bit, `c == 'a' || c == 'A'`.
std::optional<ValueId> conditional_range(
    ManagedFunction& function, const hir::Module& hir_module, const Subtarget& subtarget,
    std::vector<ValueId>& emitted, BlockId owner, ValueId condition, ValueId when_true, ValueId when_false,
    SourceLocation location) {
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    const auto literal = [&](ValueId id) -> std::optional<bool> {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::ConstantInteger || value.integer > 1 || value.integer_high) return std::nullopt;
        return value.integer == 1;
    };
    const auto truth = literal(when_true), falsity = literal(when_false);
    if (!boolean || truth.has_value() == falsity.has_value()) return std::nullopt;
    auto second_id = truth ? when_false : when_true;
    const auto type = function.values[second_id.value].type;
    if (type != *boolean) {
        const auto& extension = function.values[second_id.value];
        if (extension.kind != ValueKind::Cast || extension.cast != CastOperation::ZeroExtend) return std::nullopt;
        second_id = extension.operands.front();
    }
    const auto first = comparison_range(function, hir_module, condition);
    const auto second = comparison_range(function, hir_module, second_id);
    if (!first || !second || first->bits != second->bits) return std::nullopt;
    // The integers whose result is the literal, and those the second test decides.
    const bool holds = truth ? *truth : *falsity;
    const auto apart = truth ? *first : complement_range(*first);
    const auto inline_site = function.values[second_id.value].inline_site;
    std::optional<IntegerRange> range;
    std::optional<RangeComparison> comparison;
    if (first->tested != second->tested) {
        const auto fields = truth.has_value() == holds
            ? full_field_comparison(function, hir_module, subtarget, condition, second_id, !holds) : std::nullopt;
        if (!fields) return std::nullopt;
        comparison = emit_masked_comparison(function, hir_module, *fields, location, inline_site, emitted);
    } else if ((range = union_range(apart, holds ? *second : complement_range(*second)))) {
        if (!holds) range = complement_range(*range);
        const bool always = range->length == range_modulus(range->bits);
        if (always || range->length == UInt128{}) {
            ManagedValue known;
            known.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            known.type = type;
            known.location = location;
            known.inline_site = inline_site;
            make_integer_constant(known, UInt128{always});
            emitted.push_back(known.id);
            function.values.push_back(std::move(known));
            return emitted.back();
        }
        comparison = emit_range_comparison(function, hir_module, *range, location, inline_site, emitted);
    } else if (truth.has_value() == holds) {
        if (const auto masked = masked_comparison(function, hir_module, subtarget, condition, second_id, !holds);
            masked && !continues_equality_test(function, hir_module, owner, first->tested))
            comparison = emit_masked_comparison(function, hir_module, *masked, location, inline_site, emitted);
    }
    if (!comparison) return std::nullopt;
    const auto emit = [&](ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        value.location = location;
        value.inline_site = inline_site;
        emitted.push_back(value.id);
        function.values.push_back(std::move(value));
        return emitted.back();
    };
    ManagedValue test;
    test.type = *boolean;
    test.kind = ValueKind::Binary;
    test.binary = comparison->operation;
    test.operands = {comparison->offset, comparison->span};
    const auto result = emit(std::move(test));
    return type == *boolean ? result
                            : emit(make_cast(function, hir_module, type, CastOperation::ZeroExtend, result));
}

} // namespace

// Replaces a select, or the phis of a branch whose arms hold only
// constants, that chooses a zero or a power of two (or all ones) by a
// condition with the extended condition, and a second test of the same
// integer in an arm with one range test. This removes the branch but
// speculates nothing, so it is independent of if-conversion budgets.
bool replace_conditional_constants(ManagedFunction& function,
                                   const hir::Module& hir_module,
                                   const Subtarget& subtarget,
                                   const CompilerOptions& options, bool scaled) {
    const auto* offsets = scaled ? &subtarget : nullptr;
    bool changed = false;
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto select = function.values[id.value];
            if (select.kind == ValueKind::Select && select.operands.size() == 3) {
                auto result = conditional_constant(
                    function, hir_module, offsets, rewritten, select.operands[0],
                    select.type, function.values[select.operands[1].value],
                    function.values[select.operands[2].value], select.location);
                if (!result && options.tree_reassoc)
                    result = conditional_range(function, hir_module, subtarget, rewritten, block.id, select.operands[0],
                                               select.operands[1], select.operands[2], select.location);
                if (result) {
                    replacements.add(id, *result);
                    removed.insert(id.value);
                    changed = true;
                    continue;
                }
            }
            rewritten.push_back(id);
        }
        block.values = std::move(rewritten);
    }

    std::unordered_map<std::uint32_t, EffectId> forwarded;
    const auto labeled = [&](BlockId id) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const ManagedLabel& label) {
                               return label.block == id;
                           });
    };
    // A converted owner that absorbed its merge can end in another branch of
    // the same shape, so it is examined again.
    const auto convert = [&](std::size_t index) {
        const auto owner_id = function.blocks[index].id;
        const auto& owner = function.blocks[index];
        if (owner.terminator.kind != TerminatorKind::ConditionalBranch ||
            !owner.terminator.value ||
            owner.terminator.successors.size() != 2) {
            return false;
        }
        const auto condition = *owner.terminator.value;
        // An arm holds only constants, or integer comparisons and the masks
        // they test, and has the owner as its only predecessor. Each side
        // reaches its destination through an arm or directly.
        const auto arm = [&](BlockId id) {
            const auto& block = function.blocks[id.value];
            return id != owner_id &&
                   block.predecessors == std::vector<BlockId>{owner_id} &&
                   !labeled(id) &&
                   std::all_of(block.values.begin(), block.values.end(), [&](ValueId value_id) {
                       const auto& value = function.values[value_id.value];
                       return value.kind == ValueKind::ConstantInteger ||
                              (value.kind == ValueKind::Cast && value.cast == CastOperation::ZeroExtend) ||
                              (value.kind == ValueKind::Binary && !value.rare->patch_sink &&
                               (comparison(value.binary) || (value.binary == BinaryOperation::BitAnd &&
                                function.values[value.operands.back().value].kind == ValueKind::ConstantInteger)) &&
                               integer_type(hir_module, function.values[value.operands.front().value].type));
                   });
        };
        const auto choose = [&](std::vector<ValueId>& emitted, ValueId t, ValueId f, SourceLocation location)
            -> std::optional<ValueId> {
            if (t == f) return t;
            if (const auto result = conditional_constant(
                    function, hir_module, offsets, emitted, condition, function.values[t.value].type,
                    function.values[t.value], function.values[f.value], location)) return result;
            if (!options.tree_reassoc) return std::nullopt;
            return conditional_range(function, hir_module, subtarget, emitted, owner_id, condition, t, f, location);
        };
        std::array<BlockId, 2> via{};
        std::array<std::optional<BlockId>, 2> destination;
        bool returns = true;
        for (std::size_t side = 0; side < 2; ++side) {
            const auto target = owner.terminator.successors[side];
            const auto& block = function.blocks[target.value];
            const bool is_arm = arm(target);
            returns = returns && is_arm &&
                      block.terminator.kind == TerminatorKind::Return;
            if (is_arm && block.terminator.kind == TerminatorKind::Branch &&
                block.terminator.successors.size() == 1) {
                via[side] = target;
                destination[side] = block.terminator.successors.front();
            } else {
                via[side] = owner_id;
                destination[side] = target;
            }
        }
        std::vector<ValueId> emitted;
        if (returns) {
            const auto& truth = function.blocks[owner.terminator.successors[0].value];
            const auto& falsity = function.blocks[owner.terminator.successors[1].value];
            if (truth.terminator.value.has_value() !=
                falsity.terminator.value.has_value()) {
                return false;
            }
            std::optional<ValueId> result;
            if (truth.terminator.value) {
                result = choose(emitted, *truth.terminator.value, *falsity.terminator.value, owner.terminator.location);
                if (!result) return false;
            }
            auto& mutable_owner = function.blocks[index];
            for (const auto side : {0U, 1U}) {
                auto& arm_block =
                    function.blocks[mutable_owner.terminator.successors[side].value];
                for (const auto id : arm_block.values) function.values[id.value].location.moved = true;
                mutable_owner.values.insert(mutable_owner.values.end(),
                                            arm_block.values.begin(),
                                            arm_block.values.end());
                arm_block.values.clear();
            }
            mutable_owner.values.insert(mutable_owner.values.end(),
                                        emitted.begin(), emitted.end());
            const auto arms = mutable_owner.terminator.successors;
            mutable_owner.terminator.kind = TerminatorKind::Return;
            mutable_owner.terminator.value = result;
            mutable_owner.terminator.successors.clear();
            for (const auto arm_id : arms) {
                disconnect_block(function, function.blocks[arm_id.value]);
            }
            return true;
        }
        if (destination[0] != destination[1] || via[0] == via[1] ||
            *destination[0] == owner_id) {
            return false;
        }
        const auto merge_id = *destination[0];
        const auto& merge = function.blocks[merge_id.value];
        if (std::find(merge.predecessors.begin(), merge.predecessors.end(),
                      via[0]) == merge.predecessors.end() ||
            std::find(merge.predecessors.begin(), merge.predecessors.end(),
                      via[1]) == merge.predecessors.end()) {
            return false;
        }
        if (merge.predecessors.size() != 2) {
            // Other paths join here as well, but these two may pass the same values.
            const auto passes = [&](const ManagedValue& phi, BlockId from) -> const ManagedValue* {
                const auto edge = std::ranges::find(phi.incoming, from, &PhiIncoming::predecessor);
                return edge == phi.incoming.end() ? nullptr : &function.values[edge->value.value];
            };
            if (!std::ranges::all_of(merge.values, [&](ValueId id) {
                    const auto& phi = function.values[id.value];
                    if (phi.kind != ValueKind::Phi) return true;
                    const auto* first = passes(phi, via[0]);
                    const auto* second = passes(phi, via[1]);
                    return first && second && (first == second ||
                        (first->kind == ValueKind::ConstantInteger && second->kind == ValueKind::ConstantInteger &&
                         first->integer == second->integer && first->integer_high == second->integer_high));
                })) return false;
            keep_successor(function, function.blocks[index], via[1] == owner_id);
            return true;
        }
        bool convertible = true;
        std::vector<std::pair<ValueId, ValueId>> results;
        for (const auto phi_id : merge.values) {
            const auto& phi = function.values[phi_id.value];
            if (phi.kind != ValueKind::Phi) continue;
            std::array<std::optional<ValueId>, 2> incoming;
            for (const auto& edge : phi.incoming) {
                for (std::size_t side = 0; side < 2; ++side) {
                    if (edge.predecessor == via[side]) incoming[side] = edge.value;
                }
            }
            if (!incoming[0] || !incoming[1]) {
                convertible = false;
                break;
            }
            const auto result = choose(emitted, *incoming[0], *incoming[1], phi.location);
            if (!result) {
                convertible = false;
                break;
            }
            results.push_back({phi_id, *result});
        }
        if (!convertible) {
            // Drop the unused values emitted for earlier phis.
            function.values.resize(function.values.size() - emitted.size());
            return false;
        }
        auto& mutable_owner = function.blocks[index];
        for (const auto side : {0U, 1U}) {
            if (via[side] == owner_id) continue;
            auto& arm_block = function.blocks[via[side].value];
            forward_debug_bindings(function, arm_block.id, merge_id);
            for (const auto id : arm_block.values) function.values[id.value].location.moved = true;
            mutable_owner.values.insert(mutable_owner.values.end(),
                                        arm_block.values.begin(),
                                        arm_block.values.end());
            arm_block.values.clear();
        }
        mutable_owner.values.insert(mutable_owner.values.end(), emitted.begin(),
                                    emitted.end());
        auto& mutable_merge = function.blocks[merge_id.value];
        for (const auto& [phi, result] : results) {
            replacements.add(phi, result);
            removed.insert(phi.value);
        }
        std::erase_if(mutable_merge.values, [&](ValueId id) {
            return removed.contains(id.value);
        });
        for (const auto side : {0U, 1U}) {
            if (via[side] != owner_id) {
                disconnect_block(function, function.blocks[via[side].value]);
            }
        }
        mutable_owner.terminator.kind = TerminatorKind::Branch;
        mutable_owner.terminator.value.reset();
        mutable_owner.terminator.successors = {merge_id};
        mutable_merge.predecessors = {owner_id};
        function.effects[mutable_merge.effect.value].incoming = {
            {owner_id, mutable_owner.terminator.effect}};
        absorb_linear_successor(function, owner_id, merge_id, forwarded);
        return true;
    };
    // An inner arm can become a test that its owner combines.
    for (bool converted = true; converted;) {
        converted = false;
        for (std::size_t index = 0; index < function.blocks.size(); ++index)
            while (convert(index)) changed = converted = true;
    }
    if (!changed) return false;
    forward_effects(function, forwarded);
    replacements.apply(function);
    remove_replaced_values(function, removed);
    eliminate_unreachable_blocks(function);
    return true;
}

std::optional<BinaryOperation> negated_integer_comparison(
    BinaryOperation operation) {
    switch (operation) {
    case BinaryOperation::Equal: return BinaryOperation::NotEqual;
    case BinaryOperation::NotEqual: return BinaryOperation::Equal;
    case BinaryOperation::SignedLess:
        return BinaryOperation::SignedGreaterEqual;
    case BinaryOperation::SignedLessEqual:
        return BinaryOperation::SignedGreater;
    case BinaryOperation::SignedGreater:
        return BinaryOperation::SignedLessEqual;
    case BinaryOperation::SignedGreaterEqual:
        return BinaryOperation::SignedLess;
    case BinaryOperation::UnsignedLess:
        return BinaryOperation::UnsignedGreaterEqual;
    case BinaryOperation::UnsignedLessEqual:
        return BinaryOperation::UnsignedGreater;
    case BinaryOperation::UnsignedGreater:
        return BinaryOperation::UnsignedLessEqual;
    case BinaryOperation::UnsignedGreaterEqual:
        return BinaryOperation::UnsignedLess;
    default: return std::nullopt;
    }
}

} // namespace cross::mir
