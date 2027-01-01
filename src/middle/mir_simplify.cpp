// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_simplify.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

bool vector_element_compatible(const hir::Module& module,
                               hir::TypeId left, hir::TypeId right) {
    if (unqualified_representation_compatible(module, left, right)) {
        return true;
    }
    // Integer arithmetic carries signedness and pointer-width intent in its
    // operation, not in the physical lane representation.  Same-width
    // integer elements can therefore share a packed expression; explicit
    // MIR casts remain in the cloned expression where the source required
    // one.  This is important for ordinary u64 expressions containing an
    // uptr induction on 64-bit targets.
    return integer_type(module, left) && integer_type(module, right) &&
           type_bits(module, left) == type_bits(module, right);
}

} // namespace

std::optional<UInt128> folded_integer_constant(
    const ManagedFunction& function, const hir::Module& hir_module,
    ValueId id);

// The integer whose value a conversion keeps: the operand of a zero or
// sign extension, or of a reinterpretation between integers of one width.
std::optional<ValueId> kept_integer(const ManagedFunction& function,
                                    const hir::Module& hir_module, ValueId id) {
    const auto& cast = function.values[id.value];
    if (cast.kind != ValueKind::Cast || cast.operands.size() != 1) return std::nullopt;
    const auto source = cast.operands[0];
    const auto from = function.values[source.value].type;
    if (!integer_type(hir_module, from) || !integer_type(hir_module, cast.type)) {
        return std::nullopt;
    }
    const auto from_bits = type_bits(hir_module, from);
    const auto to_bits = type_bits(hir_module, cast.type);
    if (from_bits == 0 || to_bits > 128) return std::nullopt;
    switch (cast.cast) {
    case CastOperation::ZeroExtend:
    case CastOperation::SignExtend:
        return from_bits < to_bits ? std::optional{source} : std::nullopt;
    case CastOperation::Reinterpret:
        return from_bits == to_bits ? std::optional{source} : std::nullopt;
    default: return std::nullopt;
    }
}

namespace {

// A test of a converted integer for equality with a constant tests the
// integer: `(i32)x == c` holds exactly when x equals c truncated to x's
// type, and never when no value of x converts to c, and `!(i32)x` tests x.
// The conversions are those that keep the value (kept_integer), also in
// chains. A test that no value passes folds; one of a `bool`, which holds
// only 0 and 1, narrows to the `bool` when nothing else reads the
// conversion, which then dies, and simplify_integer_operations reads it as
// the `bool` or its negation. Lineage: LLVM InstCombine
// foldICmpWithZextOrSext and the icmp-of-cast folds; GCC match.pd
// (cmp (convert @0) INTEGER_CST).
void narrow_converted_tests(ManagedFunction& function, const hir::Module& hir_module,
                            const Subtarget& subtarget, const CompilerOptions& options) {
    const auto boolean = [&](ValueId id) {
        const auto& type = hir_module.type(function.values[id.value].type);
        return type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::Bool;
    };
    std::vector<unsigned> readers(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            for (const auto operand : value.operands) ++readers[operand.value];
            for (const auto& argument : value.call_arguments) {
                if (argument.value) ++readers[argument.value->value];
            }
            for (const auto& incoming : value.incoming) ++readers[incoming.value.value];
        }
        if (block.terminator.value) ++readers[block.terminator.value->value];
    }
    const auto only_read = [&](ValueId id) {
        return id.value < readers.size() && readers[id.value] == 1;
    };
    // Whether BLOCK computes ID for one reader from nothing but `bool`s of one
    // type, by conversions and logical operations: `(i32)a & (i32)b`.
    const auto homes = value_definition_blocks(function);
    const auto logical = [&](auto& self, ValueId id, BlockId block, unsigned depth,
                             std::optional<hir::TypeId>& type) -> bool {
        for (auto at = id;; at = *kept_integer(function, hir_module, at)) {
            const auto& value = function.values[at.value];
            if (boolean(at)) {
                if (!type) type = value.type;
                return *type == value.type;
            }
            if (!only_read(at) || homes[at.value] != block) return false;
            if (kept_integer(function, hir_module, at)) continue;
            return depth != 0 && value.kind == ValueKind::Binary && !value.rare->patch_sink &&
                (value.binary == BinaryOperation::BitAnd || value.binary == BinaryOperation::BitOr ||
                 value.binary == BinaryOperation::BitXor) &&
                self(self, value.operands[0], block, depth - 1U, type) &&
                self(self, value.operands[1], block, depth - 1U, type);
        }
    };
    // The same operations on the `bool`s, placed at POSITION of BLOCK.
    const auto as_bool = [&](auto& self, ValueId id, ManagedBlock& block, std::size_t& position) -> ValueId {
        // A `bool` can itself be a view of another integer: stop there.
        while (const auto source = kept_integer(function, hir_module, id)) {
            if (boolean(id) && !boolean(*source)) break;
            id = *source;
        }
        if (boolean(id)) return id;
        auto narrow = function.values[id.value];
        for (auto& operand : narrow.operands) operand = self(self, operand, block, position);
        narrow.type = function.values[narrow.operands[0].value].type;
        id = narrow.id = {static_cast<std::uint32_t>(function.values.size())};
        function.values.push_back(std::move(narrow));
        block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position++), id);
        return id;
    };
    // Whether the opposite of ID costs nothing: BLOCK compares integers for
    // one reader, or joins such comparisons.
    const auto opposable = [&](auto& self, ValueId id, BlockId block, unsigned depth) -> bool {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Binary || value.rare->patch_sink ||
            (id.value < readers.size() && (!only_read(id) || homes[id.value] != block))) return false;
        if (comparison(value.binary))
            return integer_type(hir_module, function.values[value.operands[0].value].type) &&
                negated_integer_comparison(value.binary);
        return depth != 0 && boolean(id) &&
            (value.binary == BinaryOperation::BitAnd || value.binary == BinaryOperation::BitOr) &&
            self(self, value.operands[0], block, depth - 1U) && self(self, value.operands[1], block, depth - 1U);
    };
    const auto oppose = [&](auto& self, ValueId id, ManagedBlock& block, std::size_t& position) -> void {
        auto& value = function.values[id.value];
        if (comparison(value.binary)) {
            value.binary = *negated_integer_comparison(value.binary);
            return;
        }
        value.binary = value.binary == BinaryOperation::BitAnd ? BinaryOperation::BitOr : BinaryOperation::BitAnd;
        for (unsigned side = 0; side < 2; ++side) {
            auto operand = function.values[function.values[id.value].operands[side].value];
            const auto opposite = operand.id = {static_cast<std::uint32_t>(function.values.size())};
            function.values.push_back(std::move(operand));
            self(self, opposite, block, position);
            block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position++), opposite);
            function.values[id.value].operands[side] = opposite;
        }
    };
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size(); ++position) {
            const auto id = block.values[position];
            const auto& initial = function.values[id.value];
            // Subtracting a predicate from one or toggling its only bit
            // inverts the test before widening. Keep the old definition
            // intact for any debug locations that still describe it.
            if (initial.kind == ValueKind::Binary && !initial.rare->patch_sink &&
                (initial.binary == BinaryOperation::Subtract || initial.binary == BinaryOperation::BitXor)) {
                const unsigned lhs = initial.binary == BinaryOperation::Subtract ? 0 : 1;
                const auto& one = function.values[initial.operands[lhs].value];
                const auto cast = initial.operands[1 - lhs];
                const auto& widened = function.values[cast.value];
                if (one.kind == ValueKind::ConstantInteger && one.integer == 1 && !one.integer_high &&
                    !one.rare->patch_sink && widened.kind == ValueKind::Cast && !widened.rare->patch_sink &&
                    widened.cast == CastOperation::ZeroExtend && only_read(cast) &&
                    boolean(widened.operands[0]) && opposable(opposable, widened.operands[0], block.id, 0)) {
                    auto inverse = function.values[widened.operands[0].value];
                    const auto fresh = inverse.id = {static_cast<std::uint32_t>(function.values.size())};
                    inverse.binary = *negated_integer_comparison(inverse.binary);
                    auto& result = function.values[id.value];
                    result.kind = ValueKind::Cast;
                    result.cast = CastOperation::ZeroExtend;
                    result.operands = {fresh};
                    function.values.push_back(std::move(inverse));
                    block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position++), fresh);
                    continue;
                }
            }
            if (((initial.kind == ValueKind::Binary && comparison(initial.binary)) ||
                 (initial.kind == ValueKind::Unary && initial.unary == UnaryOperation::IsZero)) &&
                simplify_integer_test(function, hir_module, subtarget, options, block, position, readers))
                continue;
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero &&
                value.operands.size() == 1) {
                auto tested = value.operands[0];
                if (!only_read(tested)) continue;
                while (const auto source = kept_integer(function, hir_module, tested)) {
                    tested = *source;
                }
                std::optional<hir::TypeId> type;
                if (!boolean(tested) && logical(logical, tested, block.id, 4U, type))
                    tested = as_bool(as_bool, tested, block, position);
                if (!boolean(tested)) continue;
                function.values[id.value].operands[0] = tested;
                if (function.values[id.value].type == function.values[tested.value].type &&
                    !function.values[id.value].rare->patch_sink && !comparison(function.values[tested.value].binary) &&
                    opposable(opposable, tested, block.id, 4U)) {
                    auto opposite = function.values[tested.value];
                    opposite.id = id;
                    function.values[id.value] = std::move(opposite);
                    oppose(oppose, id, block, position);
                    continue;
                }
                auto& negation = function.values[id.value];
                // The negation of a comparison is the opposite one.
                const auto& test = function.values[tested.value];
                if (test.kind != ValueKind::Binary || !comparison(test.binary) || test.rare->patch_sink ||
                    negation.rare->patch_sink || negation.type != test.type || !only_read(tested) ||
                    !integer_type(hir_module, function.values[test.operands.front().value].type)) continue;
                if (const auto opposite = negated_integer_comparison(test.binary)) {
                    negation.kind = ValueKind::Binary;
                    negation.binary = *opposite;
                    negation.operands = test.operands;
                }
                continue;
            }
            if (value.kind != ValueKind::Binary || value.operands.size() != 2 ||
                (value.binary != BinaryOperation::Equal &&
                 value.binary != BinaryOperation::NotEqual)) {
                continue;
            }
            const unsigned side =
                function.values[value.operands[1].value].kind == ValueKind::ConstantInteger ? 1U
                : function.values[value.operands[0].value].kind == ValueKind::ConstantInteger
                    ? 0U : 2U;
            if (side == 2U) continue;
            const auto& constant = function.values[value.operands[side].value];
            auto tested = value.operands[1U - side];
            if (!integer_type(hir_module, function.values[tested.value].type)) continue;
            const bool single = only_read(tested);
            auto bits = type_bits(hir_module, function.values[tested.value].type);
            auto expected = mask_to(UInt128{constant.integer, constant.integer_high}, bits);
            bool narrowed = false;
            bool never = false;
            while (const auto source = kept_integer(function, hir_module, tested)) {
                const auto from_bits =
                    type_bits(hir_module, function.values[source->value].type);
                const auto low = mask_to(expected, from_bits);
                auto converted = low;
                if (function.values[tested.value].cast == CastOperation::SignExtend &&
                    bit(low, from_bits - 1U)) {
                    converted = mask_to(
                        bit_or(low, bit_not(mask_to(bit_not(UInt128{}), from_bits))), bits);
                }
                if (converted != expected || (boolean(*source) && UInt128{1} < low)) {
                    never = true;
                    break;
                }
                expected = low;
                bits = from_bits;
                tested = *source;
                narrowed = true;
            }
            std::optional<hir::TypeId> type;
            const bool joined = !never && single && !boolean(tested) && logical(logical, tested, block.id, 4U, type);
            if (never || (joined && UInt128{1} < expected)) {
                make_integer_constant(function.values[id.value],
                                      value.binary == BinaryOperation::NotEqual ? UInt128{1}
                                                                                : UInt128{});
                continue;
            }
            if (joined) {
                tested = as_bool(as_bool, tested, block, position);
                narrowed = true;
            }
            // A full register needs no narrow extension at the new comparison.
            if (!narrowed || !single || (!boolean(tested) && (bits < 32 ||
                bits >= type_bits(hir_module, function.values[value.operands[1U - side].value].type)))) continue;
            const auto& test = function.values[id.value];
            ManagedValue narrow;
            make_integer_constant(narrow, expected);
            narrow.id = {static_cast<std::uint32_t>(function.values.size())};
            narrow.type = function.values[tested.value].type;
            narrow.location = test.location;
            narrow.inline_site = test.inline_site;
            const auto narrow_id = narrow.id;
            function.values.push_back(std::move(narrow));
            function.values[id.value].operands = {tested, narrow_id};
            block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position),
                                narrow_id);
            ++position;
        }
    }
}

// (x & m) < 2^k holds exactly when no bit of m at or above k is
// set in x. Signed order agrees with unsigned order on a nonnegative
// masked value. Compare endpoints in a wider domain so that <= MAX
// never turns into < 0 by wrapping the boundary.
void fold_masked_thresholds(ManagedFunction& function,
                            const hir::Module& module, bool removes_dead) {
    std::optional<UseLists> uses;
    for (auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.values.size(); ++i) {
            const auto id = block.values[i];
            const auto& test = function.values[id.value];
            if (test.kind != ValueKind::Binary || test.operands.size() != 2) {
                continue;
            }
            const auto op = test.binary;
            const bool less = op == BinaryOperation::UnsignedLess ||
                              op == BinaryOperation::SignedLess;
            const bool less_equal = op == BinaryOperation::UnsignedLessEqual ||
                                    op == BinaryOperation::SignedLessEqual;
            const bool greater = op == BinaryOperation::UnsignedGreater ||
                                 op == BinaryOperation::SignedGreater;
            const bool greater_equal =
                op == BinaryOperation::UnsignedGreaterEqual ||
                op == BinaryOperation::SignedGreaterEqual;
            if (!less && !less_equal && !greater && !greater_equal) continue;
            const bool signed_order = op == BinaryOperation::SignedLess ||
                op == BinaryOperation::SignedLessEqual ||
                op == BinaryOperation::SignedGreater ||
                op == BinaryOperation::SignedGreaterEqual;
            const bool reversed = function.values[test.operands[0].value].kind ==
                                  ValueKind::ConstantInteger;
            const auto tested = test.operands[reversed ? 1 : 0];
            const auto literal = test.operands[reversed ? 0 : 1];
            const auto& masked = function.values[tested.value];
            const auto& bound = function.values[literal.value];
            if (bound.kind != ValueKind::ConstantInteger ||
                masked.kind != ValueKind::Binary ||
                masked.binary != BinaryOperation::BitAnd ||
                masked.operands.size() != 2 ||
                !integer_type(module, masked.type)) continue;
            const auto bits = type_bits(module, masked.type);
            if (bits == 0 || bits > 128) continue;
            const bool mask_first = function.values[masked.operands[0].value]
                                        .kind == ValueKind::ConstantInteger;
            const auto& mask_value =
                function.values[masked.operands[mask_first ? 0 : 1].value];
            if (mask_value.kind != ValueKind::ConstantInteger) continue;
            const auto mask = mask_to(
                UInt128{mask_value.integer, mask_value.integer_high}, bits);
            if (signed_order && bit(mask, bits - 1U)) continue;
            const auto limit = mask_to(
                UInt128{bound.integer, bound.integer_high}, bits);
            const bool below = (less || less_equal) != reversed;
            const bool inclusive = less_equal || greater_equal;
            if ((signed_order && bit(limit, bits - 1U)) ||
                (limit == UInt128{} && below != inclusive)) {
                make_integer_constant(function.values[id.value],
                                      below ? UInt128{} : UInt128{1});
                continue;
            }
            if (mask < limit || (mask == limit && below == inclusive)) {
                make_integer_constant(function.values[id.value],
                                      below ? UInt128{1} : UInt128{});
                continue;
            }
            const auto low = below == inclusive ? limit
                : subtract(limit, UInt128{1});
            const auto boundary = add(low, UInt128{1});
            if (bit_and(boundary, low) != UInt128{}) continue;
            const auto high_mask = bit_and(mask, bit_not(low));
            auto data = tested;
            const auto emit = [&](ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                function.values.push_back(std::move(value));
                const auto added = function.values.back().id;
                block.values.insert(block.values.begin() +
                                    static_cast<std::ptrdiff_t>(i++), added);
                return added;
            };
            ManagedValue constant;
            constant.type = masked.type;
            constant.location = test.location;
            constant.inline_site = test.inline_site;
            if (high_mask != mask) {
                if (!removes_dead) continue;
                if (!uses) uses.emplace(function);
                if (tested.value >= uses->value_count() ||
                    uses->uses(tested).size() != 1) continue;
                auto narrowed = masked;
                const auto input = masked.operands[mask_first ? 1 : 0];
                make_integer_constant(constant, high_mask);
                narrowed.operands = {input, emit(constant)};
                data = emit(std::move(narrowed));
            }
            if (below) {
                auto& replacement = function.values[id.value];
                replacement.kind = ValueKind::Unary;
                replacement.unary = UnaryOperation::IsZero;
                replacement.operands = {data};
            } else {
                make_integer_constant(constant, {});
                const auto zero = emit(constant);
                auto& replacement = function.values[id.value];
                replacement.binary = BinaryOperation::NotEqual;
                replacement.operands = {data, zero};
            }
        }
    }
}

} // namespace

// The sign of x decides whether x >> (n - 1) or x & 2^(n - 1) is zero. If
// only tests read such a value, a signed comparison of x with zero needs
// neither the shift nor the mask. Lineage: LLVM foldICmpShrConstant and
// decomposeBitTestICmp; GCC match.pd (cmp (bit_and @0 sign) zero).
void fold_sign_tests(ManagedFunction& function, const hir::Module& module) {
    const auto signed_view = [&](hir::TypeId id) -> std::optional<hir::TypeId> {
        const auto& type = module.type(id);
        if (type.kind != hir::Type::Kind::Builtin) return std::nullopt;
        switch (type.builtin) {
        case BuiltinType::I32: case BuiltinType::I64: case BuiltinType::Iptr: return id;
        case BuiltinType::U32: return module.builtin(BuiltinType::I32);
        case BuiltinType::U64: return module.builtin(BuiltinType::I64);
        case BuiltinType::Uptr: return module.builtin(BuiltinType::Iptr);
        default: return std::nullopt;
        }
    };
    struct Test {
        ValueId tested;
        UInt128 constant;
        bool equal;
    };
    const auto test_of = [&](const ManagedValue& value) -> std::optional<Test> {
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero)
            return Test{value.operands[0], {}, true};
        if (value.kind != ValueKind::Binary || value.operands.size() != 2 ||
            (value.binary != BinaryOperation::Equal && value.binary != BinaryOperation::NotEqual))
            return std::nullopt;
        const auto& constant = function.values[value.operands[1].value];
        if (constant.kind != ValueKind::ConstantInteger) return std::nullopt;
        return Test{value.operands[0], UInt128{constant.integer, constant.integer_high},
                    value.binary == BinaryOperation::Equal};
    };
    std::optional<UseLists> uses;
    const auto only_tested = [&](const auto& self, ValueId id, unsigned depth) -> bool {
        if (!uses) uses.emplace(function);
        return depth < 4 && id.value < uses->value_count() &&
               std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
                   if (use.kind != UseKind::Operand || !use.user) return false;
                   const auto& user = function.values[use.user->value];
                   if (test_of(user)) return use.index == 0;
                   return kept_integer(function, module, user.id) && self(self, user.id, depth + 1);
               });
    };
    for (auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.values.size(); ++i) {
            const auto id = block.values[i];
            const auto test = test_of(function.values[id.value]);
            if (!test || function.values[id.value].rare->patch_sink) continue;
            auto tested = test->tested;
            bool converted = false;
            while (const auto from = kept_integer(function, module, tested)) {
                tested = *from;
                converted = true;
            }
            const auto& bits_value = function.values[tested.value];
            const auto domain = signed_view(bits_value.type);
            if (!domain || bits_value.kind != ValueKind::Binary || bits_value.rare->patch_sink) continue;
            const auto& literal = function.values[bits_value.operands[1].value];
            const auto bits = type_bits(module, bits_value.type);
            const auto sign = shift_left(UInt128{1}, bits - 1U);
            // The value where the sign is set.
            UInt128 set;
            if (bits_value.binary == BinaryOperation::BitAnd && constant_integer(literal, sign)) set = sign;
            else if (!constant_integer(literal, UInt128{bits - 1U})) continue;
            else if (bits_value.binary == BinaryOperation::ShiftRightLogical) set = UInt128{1};
            else if (bits_value.binary == BinaryOperation::ShiftRightArithmetic)
                set = mask_to(bit_not(UInt128{}), bits);
            else continue;
            const bool zero = test->constant == UInt128{};
            if (!zero && (test->constant != set || (converted && set != UInt128{1}))) continue;
            if (!only_tested(only_tested, tested, 0)) continue;
            const auto insert = [&](ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.location = function.values[id.value].location;
                value.inline_site = function.values[id.value].inline_site;
                const auto added = value.id;
                function.values.push_back(std::move(value));
                block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(i++), added);
                return added;
            };
            auto source = bits_value.operands[0];
            if (function.values[source.value].type != *domain)
                source = insert(make_cast(function, module, *domain, CastOperation::Reinterpret, source));
            ManagedValue origin;
            origin.type = *domain;
            make_integer_constant(origin, {});
            const auto bound = insert(std::move(origin));
            auto& result = function.values[id.value];
            result.kind = ValueKind::Binary;
            result.binary = zero == test->equal ? BinaryOperation::SignedGreaterEqual : BinaryOperation::SignedLess;
            result.operands = {source, bound};
        }
    }
}

// Factor (x & c1) | (x & c2), or its AND/OR dual. Like GCC match.pd
// and LLVM tryFactorization, folding the constants adds no operation.
std::optional<FactoredBitwiseConstant> factored_bitwise_constant(
    const ManagedFunction& function, const hir::Module& module,
    BinaryOperation operation, ValueId left_id, ValueId right_id) {
    if (operation != BinaryOperation::BitOr &&
        operation != BinaryOperation::BitAnd) return std::nullopt;
    const auto inner = operation == BinaryOperation::BitOr
        ? BinaryOperation::BitAnd : BinaryOperation::BitOr;
    const auto& left = function.values[left_id.value];
    const auto& right = function.values[right_id.value];
    if (left.kind != ValueKind::Binary || right.kind != ValueKind::Binary ||
        left.binary != inner || right.binary != inner ||
        left.operands.size() != 2 || right.operands.size() != 2 ||
        left.type != right.type || !integer_type(module, left.type)) {
        return std::nullopt;
    }
    for (const unsigned a : {0U, 1U}) {
        for (const unsigned b : {0U, 1U}) {
            const auto& c1 = function.values[left.operands[a].value];
            const auto& c2 = function.values[right.operands[b].value];
            const auto variable = left.operands[1U - a];
            if (variable != right.operands[1U - b] ||
                function.values[variable.value].type != left.type ||
                c1.type != left.type || c2.type != left.type ||
                c1.kind != ValueKind::ConstantInteger ||
                c2.kind != ValueKind::ConstantInteger) continue;
            return FactoredBitwiseConstant{inner, variable,
                *fold_integer_binary(operation,
                    UInt128{c1.integer, c1.integer_high},
                    UInt128{c2.integer, c2.integer_high},
                    type_bits(module, left.type))};
        }
    }
    return std::nullopt;
}

namespace {

// Fold constant chains and distributive bitwise pairs. Shared inner values
// and constants keep their definitions for other users.
bool fold_bitwise_constants(ManagedFunction& function,
                                  const hir::Module& module) {
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size(); ++position) {
            const auto id = block.values[position];
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Binary || value.operands.size() != 2 ||
                !integer_type(module, value.type) ||
                (value.binary != BinaryOperation::BitAnd &&
                 value.binary != BinaryOperation::BitOr &&
                 value.binary != BinaryOperation::BitXor)) continue;
            if (const auto factored = factored_bitwise_constant(
                    function, module, value.binary,
                    value.operands[0], value.operands[1]);
                factored && function.values[factored->variable.value].type == value.type) {
                ManagedValue constant;
                constant.id = {static_cast<std::uint32_t>(function.values.size())};
                constant.type = value.type;
                constant.location = value.location;
                constant.inline_site = value.inline_site;
                make_integer_constant(constant, factored->constant);
                const auto constant_id = constant.id;
                function.values.push_back(std::move(constant));
                function.values[id.value].binary = factored->operation;
                function.values[id.value].operands = {factored->variable, constant_id};
                block.values.insert(block.values.begin() +
                    static_cast<std::ptrdiff_t>(position), constant_id);
                changed = true;
                continue;
            }
            for (const unsigned side : {0U, 1U}) {
                const auto& outer = function.values[value.operands[side].value];
                const auto& inner = function.values[value.operands[1U - side].value];
                if (outer.kind != ValueKind::ConstantInteger ||
                    inner.kind != ValueKind::Binary || inner.binary != value.binary ||
                    inner.type != value.type || inner.operands.size() != 2) continue;
                for (const unsigned nested_side : {0U, 1U}) {
                    const auto& nested = function.values[inner.operands[nested_side].value];
                    if (nested.kind != ValueKind::ConstantInteger) continue;
                    const auto folded = fold_integer_binary(
                        value.binary, UInt128{outer.integer, outer.integer_high},
                        UInt128{nested.integer, nested.integer_high},
                        type_bits(module, value.type));
                    const auto variable = inner.operands[1U - nested_side];
                    ManagedValue constant;
                    constant.id = {static_cast<std::uint32_t>(function.values.size())};
                    constant.type = value.type;
                    constant.location = value.location;
                    constant.inline_site = value.inline_site;
                    make_integer_constant(constant, *folded);
                    const auto constant_id = constant.id;
                    function.values.push_back(std::move(constant));
                    function.values[id.value].operands = {variable, constant_id};
                    block.values.insert(block.values.begin() +
                        static_cast<std::ptrdiff_t>(position), constant_id);
                    changed = true;
                    break;
                }
                // Insertion invalidates VALUE. Revisit this operation to
                // fold longer chains, then advance normally when it is flat.
                if (block.values[position] != id) break;
            }
        }
    }
    return changed;
}

} // namespace

// A vector constant used by an identity must have the same value in every lane.
const ManagedValue& scalar_or_splat_lane(const ManagedFunction& function,
                                         const ManagedValue& value) {
    return value.kind == ValueKind::Splat
        ? function.values[value.operands.front().value] : value;
}

// A byte dividend divided by a nonzero byte divisor has a byte quotient.
// Select each quotient bit from the high end. Testing the shifted
// remainder before shifting the divisor proves that every subtraction
// selected by the mask fits in a byte.
bool keep_packed_byte_division(ManagedFunction& function, const hir::Module& module,
                               const Subtarget& subtarget) {
    std::optional<UseLists> uses;
    std::unordered_set<std::uint32_t> removed;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        for (const auto id : block.values) {
            if (!rewritten.empty()) rewritten.push_back(id);
            const auto& root = function.values[id.value];
            const auto type = root.type;
            const auto& shape = module.type(type);
            if (root.kind != ValueKind::Cast || root.cast != CastOperation::Truncate ||
                shape.kind != hir::Type::Kind::Vector ||
                module.type(*shape.element).builtin != BuiltinType::U8) continue;
            const auto& division = function.values[root.operands.front().value];
            if (division.kind != ValueKind::Binary ||
                (division.binary != BinaryOperation::SignedDivide &&
                 division.binary != BinaryOperation::UnsignedDivide)) continue;
            using Operation = CostedVectorOperation;
            const auto packed = [&](Operation operation) {
                const auto sequence = subtarget.vector_operation(
                    {operation, 8, type_bits(module, type), false, true});
                return sequence && !sequence->empty();
            };
            if (!std::ranges::all_of(std::array{Operation::ShiftLeft, Operation::ShiftRightLogical,
                                              Operation::Compare, Operation::BitAnd,
                                              Operation::Add, Operation::Subtract}, packed)) continue;
            if (!uses) uses.emplace(function);
            const auto only_used_by = [&](ValueId value, ValueId user) {
                return std::ranges::all_of(uses->uses(value), [&](const ValueUse& use) {
                    return use.user == user;
                });
            };
            if (!only_used_by(division.id, id)) continue;
            const auto byte = *shape.element;
            const auto narrow = [&](ValueId value_id) -> std::optional<ValueId> {
                const auto& value = function.values[value_id.value];
                if (value.kind != ValueKind::Cast && value.kind != ValueKind::Splat)
                    return std::nullopt;
                const auto operand = value.operands.front();
                if (value.kind == ValueKind::Cast && value.cast == CastOperation::ZeroExtend &&
                    unqualified_representation_compatible(module, function.values[operand.value].type, type))
                    return operand;
                if (value.kind == ValueKind::Splat &&
                    integer_type(module, function.values[operand.value].type) &&
                    type_bits(module, function.values[operand.value].type) -
                        known_leading_zeros(function, module, operand) <= 8)
                    return operand;
                return std::nullopt;
            };
            const auto dividend = division.operands[0];
            const auto divisor = division.operands[1];
            if (!only_used_by(dividend, division.id) || !only_used_by(divisor, division.id)) continue;
            const auto left = narrow(dividend);
            const auto right = narrow(divisor);
            if (!left || !right) continue;
            const auto location = root.location;
            const auto inline_site = root.inline_site;
            removed.insert(division.id.value);
            removed.insert(dividend.value);
            removed.insert(divisor.value);

            if (rewritten.empty()) {
                const auto position = std::ranges::find(block.values, id);
                rewritten.insert(rewritten.end(), block.values.begin(), position);
            } else {
                rewritten.pop_back();
            }
            const auto emit = [&](ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.location = location;
                value.inline_site = inline_site;
                rewritten.push_back(value.id);
                function.values.push_back(std::move(value));
                return rewritten.back();
            };
            const auto splat = [&](ValueId scalar) {
                ManagedValue value;
                value.kind = ValueKind::Splat;
                value.type = type;
                value.operands = {scalar};
                return emit(std::move(value));
            };
            const auto byte_image = [&](ValueId operand) {
                const auto& source = function.values[operand.value];
                if (vector_type(module, source.type)) return operand;
                if (source.type == byte) return splat(operand);
                const auto op = type_bits(module, source.type) == 8
                    ? CastOperation::Reinterpret : CastOperation::Truncate;
                return splat(emit(make_cast(function, module, byte, op, operand)));
            };
            const auto binary = [&](BinaryOperation operation, ValueId a, ValueId b) {
                ManagedValue value;
                value.kind = ValueKind::Binary;
                value.type = type;
                value.binary = operation;
                value.operands = {a, b};
                return emit(std::move(value));
            };
            auto remainder = byte_image(*left);
            const auto denominator = byte_image(*right);
            ManagedValue zero;
            zero.type = byte;
            auto quotient = splat(emit(std::move(zero)));
            for (unsigned bit = 8; bit-- > 0;) {
                auto trial = remainder;
                std::optional<ValueId> shift;
                if (bit) {
                    ManagedValue amount;
                    amount.type = byte;
                    amount.integer = bit;
                    shift = splat(emit(std::move(amount)));
                    trial = binary(BinaryOperation::ShiftRightLogical, remainder, *shift);
                }
                const auto mask = binary(BinaryOperation::UnsignedGreaterEqual, trial, denominator);
                if (bit != 7) quotient = binary(BinaryOperation::Add, quotient, quotient);
                quotient = binary(BinaryOperation::Subtract, quotient, mask);
                if (shift) {
                    const auto product = binary(BinaryOperation::ShiftLeft, denominator, *shift);
                    const auto selected = binary(BinaryOperation::BitAnd, product, mask);
                    remainder = binary(BinaryOperation::Subtract, remainder, selected);
                }
            }
            auto& result = function.values[id.value];
            result.cast = CastOperation::Reinterpret;
            result.operands = {quotient};
            rewritten.push_back(id);
        }
        if (!rewritten.empty()) block.values = std::move(rewritten);
    }
    remove_replaced_values(function, removed);
    return !removed.empty();
}

// Compose two unsigned affine maps when no other value reads either
// intermediate result. All arithmetic is modulo the original width.
bool fold_affine_integer_chains(ManagedFunction& function,
                                const hir::Module& hir_module) {
    struct ConstantOperand {
        ValueId input;
        UInt128 constant;
    };
    const auto with_constant = [&](ValueId id, hir::TypeId type,
                                   BinaryOperation operation) -> std::optional<ConstantOperand> {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Binary || value.binary != operation ||
            value.type != type || value.operands.size() != 2) {
            return std::nullopt;
        }
        for (unsigned side = 0; side != 2; ++side) {
            const auto& constant = function.values[value.operands[side].value];
            if (constant.kind == ValueKind::ConstantInteger) {
                return ConstantOperand{value.operands[1 - side],
                                       {constant.integer, constant.integer_high}};
            }
        }
        return std::nullopt;
    };
    std::optional<UseLists> uses;
    const auto read_only_by = [&](ValueId value, ValueId user) {
        if (!uses) uses.emplace(function);
        const auto& readers = uses->uses(value);
        return readers.size() == 1 && readers.front().user == user;
    };
    const auto append = [&](ManagedValue value) {
        const auto id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        value.id = id;
        function.values.push_back(std::move(value));
        return id;
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size(); ++position) {
            const auto id = block.values[position];
            const auto type = function.values[id.value].type;
            if (!unsigned_integer_type(hir_module, type)) continue;
            const auto offset = with_constant(id, type, BinaryOperation::Add);
            const auto factor = offset ? with_constant(
                offset->input, type, BinaryOperation::Multiply) : std::nullopt;
            const auto inner_offset = factor ? with_constant(
                factor->input, type, BinaryOperation::Add) : std::nullopt;
            const auto inner_factor = inner_offset ? with_constant(
                inner_offset->input, type, BinaryOperation::Multiply) : std::nullopt;
            if (!inner_factor || !read_only_by(offset->input, id) ||
                !read_only_by(factor->input, offset->input) ||
                !read_only_by(inner_offset->input, factor->input)) {
                continue;
            }

            const auto bits = type_bits(hir_module, type);
            const auto constant = [&](UInt128 integer) {
                ManagedValue value;
                value.location = function.values[id.value].location;
                value.inline_site = function.values[id.value].inline_site;
                value.type = type;
                make_integer_constant(value, mask_to(integer, bits));
                return append(std::move(value));
            };
            const auto scale = constant(multiply(factor->constant, inner_factor->constant));
            const auto bias = constant(add(multiply(factor->constant, inner_offset->constant),
                                           offset->constant));
            auto product = function.values[offset->input.value];
            product.operands = {inner_factor->input, scale};
            const auto result = append(std::move(product));
            function.values[id.value].operands = {result, bias};
            block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position),
                                {scale, bias, result});
            position += 3;
            uses.reset();
            changed = true;
        }
    }
    return changed;
}

namespace {

// The comparison of any BITS-bit integer with this constant on the right, if
// all of them give the same answer.
std::optional<bool> decided_by_extreme(BinaryOperation comparison, UInt128 constant, unsigned bits) {
    const auto unsigned_most = mask_to(bit_not(UInt128{}), bits);
    const auto signed_least = shift_left(UInt128{1}, bits - 1U);
    const auto signed_most = bit_xor(unsigned_most, signed_least);
    switch (comparison) {
    case BinaryOperation::UnsignedLess: return constant == UInt128{} ? std::optional{false} : std::nullopt;
    case BinaryOperation::UnsignedGreaterEqual: return constant == UInt128{} ? std::optional{true} : std::nullopt;
    case BinaryOperation::UnsignedGreater: return constant == unsigned_most ? std::optional{false} : std::nullopt;
    case BinaryOperation::UnsignedLessEqual: return constant == unsigned_most ? std::optional{true} : std::nullopt;
    case BinaryOperation::SignedLess: return constant == signed_least ? std::optional{false} : std::nullopt;
    case BinaryOperation::SignedGreaterEqual: return constant == signed_least ? std::optional{true} : std::nullopt;
    case BinaryOperation::SignedGreater: return constant == signed_most ? std::optional{false} : std::nullopt;
    case BinaryOperation::SignedLessEqual: return constant == signed_most ? std::optional{true} : std::nullopt;
    default: return std::nullopt;
    }
}

} // namespace

void simplify_integer_operations(ManagedFunction& function,
                                 const hir::Module& hir_module,
                                 const Subtarget& subtarget,
                                 const CompilerOptions& options, bool size_goal) {
    const auto& target = subtarget.target();
    std::unordered_set<std::uint32_t> removed;
    ValueReplacements replacements;
    // A replacement keeps the replaced value's type, which branches, phis,
    // and returns read exactly: the value of TYPE that ID reinterprets
    // through casts that change only top-level qualifiers, such as the
    // `const bool` of a local that a bool test reads.
    const auto of_type = [&](ValueId id,
                             hir::TypeId type) -> std::optional<ValueId> {
        while (function.values[id.value].type != type) {
            const auto& cast = function.values[id.value];
            if (cast.kind != ValueKind::Cast ||
                cast.cast != CastOperation::Reinterpret ||
                cast.operands.size() != 1 ||
                !unqualified_representation_compatible(
                    hir_module, function.values[cast.operands[0].value].type,
                    cast.type)) {
                return std::nullopt;
            }
            id = cast.operands[0];
        }
        return id;
    };
    const auto boolean = [&](hir::TypeId type) {
        return hir_module.type(type).kind == hir::Type::Kind::Builtin &&
               hir_module.type(type).builtin == BuiltinType::Bool;
    };
    narrow_converted_tests(function, hir_module, subtarget, options);
    fold_constant_additions(function, hir_module, subtarget, options);
    (void)fold_bitwise_constants(function, hir_module);
    // What ID negates or complements.
    const auto negation_of = [&](ValueId id) -> std::optional<ValueId> {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::Negate) return value.operands[0];
        if (value.kind == ValueKind::Binary && value.binary == BinaryOperation::Subtract &&
            constant_integer(function.values[value.operands[0].value], {})) return value.operands[1];
        return std::nullopt;
    };
    const auto complement_of = [&](ValueId id) -> std::optional<ValueId> {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::BitNot) return value.operands[0];
        if (value.kind == ValueKind::Binary && value.binary == BinaryOperation::BitXor &&
            constant_integer(function.values[value.operands[1].value],
                             mask_to(bit_not(UInt128{}), type_bits(hir_module, value.type)))) return value.operands[0];
        return std::nullopt;
    };
    std::vector<unsigned> readers(function.values.size());
    for (const auto& value : function.values)
        for (const auto operand : value.operands) ++readers[operand.value];
    // The operand that an OPERATION combines with ID.
    const auto partner = [&](ValueId source, BinaryOperation operation, ValueId id) -> std::optional<ValueId> {
        const auto& value = function.values[source.value];
        if (value.kind != ValueKind::Binary || value.binary != operation) return std::nullopt;
        if (value.operands[0] == id) return value.operands[1];
        return value.operands[1] == id ? std::optional{value.operands[0]} : std::nullopt;
    };
    for (auto& value : function.values) {
        replacements.rewrite(value);
        // What became constant on the way decides its readers at once.
        if (fold_constant_operation(value, function, hir_module)) continue;
        if (value.kind == ValueKind::InsertElement) {
            const auto& extract = function.values[value.operands[2].value];
            if (extract.kind == ValueKind::ExtractElement &&
                extract.operands[0] == value.operands[0] &&
                extract.operands[1] == value.operands[1]) {
                replacements.add(value.id, value.operands[0]);
                removed.insert(value.id.value);
            }
            continue;
        }
        // A test for zero does not distinguish the nonzero arms of
        // a selection, including a second selection of either sign.
        const ManagedValue* tested = nullptr;
        bool unequal = false;
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero) {
            tested = &function.values[value.operands[0].value];
        } else if (value.kind == ValueKind::Binary &&
                   (value.binary == BinaryOperation::Equal || value.binary == BinaryOperation::NotEqual)) {
            const auto& a = function.values[value.operands[0].value];
            const auto& b = function.values[value.operands[1].value];
            unequal = value.binary == BinaryOperation::NotEqual;
            if (constant_integer(b, {})) tested = &a;
            else if (constant_integer(a, {})) tested = &b;
        }
        if (tested && tested->kind == ValueKind::Select && integer_type(hir_module, tested->type)) {
            const auto nonzero = [&](ValueId id) {
                const auto& v = function.values[id.value];
                return v.kind == ValueKind::ConstantInteger && !constant_integer(v, {});
            };
            const auto known_nonzero = [&](ValueId id) {
                const auto& v = function.values[id.value];
                return nonzero(id) || (v.kind == ValueKind::Select &&
                       nonzero(v.operands[1]) && nonzero(v.operands[2]));
            };
            const auto yes = tested->operands[1], no = tested->operands[2];
            if (known_nonzero(yes) && known_nonzero(no)) {
                make_integer_constant(value, UInt128{unequal ? 1U : 0U});
                continue;
            }
            const bool yes_zero = constant_integer(function.values[yes.value], {});
            if ((yes_zero && known_nonzero(no)) ||
                (constant_integer(function.values[no.value], {}) && known_nonzero(yes))) {
                const auto condition = tested->operands[0];
                if (yes_zero == unequal) {
                    value.kind = ValueKind::Unary;
                    value.unary = UnaryOperation::IsZero;
                    value.operands = {condition};
                    continue;
                }
                if (const auto kept = of_type(condition, value.type)) {
                    replacements.add(value.id, *kept);
                    removed.insert(value.id.value);
                    continue;
                }
            }
        }
        // The negation of a negated `bool` is the `bool`.
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero &&
            value.operands.size() == 1) {
            const auto& negated = function.values[value.operands[0].value];
            if (negated.kind != ValueKind::Unary || negated.unary != UnaryOperation::IsZero ||
                negated.operands.size() != 1 ||
                !boolean(function.values[negated.operands[0].value].type)) {
                continue;
            }
            if (const auto kept = of_type(negated.operands[0], value.type);
                kept && *kept != value.id) {
                replacements.add(value.id, *kept);
                removed.insert(value.id.value);
            }
            continue;
        }
        if (value.kind == ValueKind::Unary && value.unary != UnaryOperation::IsZero &&
            integer_type(hir_module, value.type) && !boolean(value.type)) {
            const auto operand = value.operands[0];
            const auto inner = value.unary == UnaryOperation::Negate ? negation_of(operand) : complement_of(operand);
            if (const auto kept = inner ? of_type(*inner, value.type) : std::nullopt; kept && *kept != value.id) {
                replacements.add(value.id, *kept);
                removed.insert(value.id.value);
                continue;
            }
            // A constant on the left would need a register.
            const auto& difference = function.values[operand.value];
            if (value.unary == UnaryOperation::Negate && difference.kind == ValueKind::Binary &&
                difference.binary == BinaryOperation::Subtract && readers[operand.value] == 1 &&
                function.values[difference.operands[1].value].kind != ValueKind::ConstantInteger) {
                const auto left = difference.operands[0], right = difference.operands[1];
                value.kind = ValueKind::Binary;
                value.binary = BinaryOperation::Subtract;
                value.operands = {right, left};
            }
        }
        if (value.kind != ValueKind::Binary || value.operands.size() != 2) {
            continue;
        }
        // Later passes and selection look for a constant on the right.
        const auto left_kind = function.values[value.operands[0].value].kind;
        const auto right_kind = function.values[value.operands[1].value].kind;
        if ((left_kind == ValueKind::ConstantInteger || left_kind == ValueKind::ConstantFloating) &&
            right_kind != ValueKind::ConstantInteger && right_kind != ValueKind::ConstantFloating &&
            !value.rare->patch_sink) {
            const auto operation = value.binary;
            const bool commutes = left_kind == ValueKind::ConstantInteger &&
                (operation == BinaryOperation::Add || operation == BinaryOperation::Multiply ||
                 operation == BinaryOperation::BitAnd || operation == BinaryOperation::BitOr ||
                 operation == BinaryOperation::BitXor);
            if (commutes || comparison(operation)) {
                std::swap(value.operands[0], value.operands[1]);
                value.binary = swapped_comparison(operation);
            }
        }
        const auto left_id = value.operands[0];
        const auto right_id = value.operands[1];
        const auto& left = function.values[left_id.value];
        const auto& right = function.values[right_id.value];
        if (floating_type(hir_module, left.type) ||
            floating_type(hir_module, right.type) ||
            vector_floating_type(hir_module, left.type) ||
            vector_floating_type(hir_module, right.type)) {
            continue;
        }
        const bool packed = vector_integer_type(hir_module, left.type);
        // Addresses at constant offsets from one base are equal when their
        // offsets agree modulo the address width.
        if ((value.binary == BinaryOperation::Equal ||
             value.binary == BinaryOperation::NotEqual) &&
            hir_module.type(left.type).kind == hir::Type::Kind::Pointer) {
            const auto first = constant_address_offset(function, hir_module, target, left_id);
            const auto second = constant_address_offset(function, hir_module, target, right_id);
            if (first && second && first->first == second->first) {
                const auto bits = type_bits(hir_module, left.type);
                const bool equal = mask_to(first->second, bits) ==
                                   mask_to(second->second, bits);
                make_integer_constant(
                    value, equal == (value.binary == BinaryOperation::Equal)
                               ? UInt128{1}
                               : UInt128{});
                continue;
            }
        }
        if (!packed && left_id == right_id) {
            std::optional<bool> folded;
            switch (value.binary) {
            case BinaryOperation::Equal:
            case BinaryOperation::SignedLessEqual:
            case BinaryOperation::SignedGreaterEqual:
            case BinaryOperation::UnsignedLessEqual:
            case BinaryOperation::UnsignedGreaterEqual:
                folded = true;
                break;
            case BinaryOperation::NotEqual:
            case BinaryOperation::SignedLess:
            case BinaryOperation::SignedGreater:
            case BinaryOperation::UnsignedLess:
            case BinaryOperation::UnsignedGreater:
                folded = false;
                break;
            default: break;
            }
            if (folded) {
                make_integer_constant(value, *folded ? UInt128{1}
                                                     : UInt128{});
                continue;
            }
        }

        const auto element = packed ? *hir_module.type(left.type).element : left.type;
        const auto bits = type_bits(hir_module, element);
        const auto& left_constant = scalar_or_splat_lane(function, left);
        const auto& right_constant = scalar_or_splat_lane(function, right);
        const auto all_ones = mask_to(bit_not(UInt128{}), bits);
        std::optional<ValueId> replacement;
        std::optional<UInt128> constant;
        const bool scalar = !packed && integer_type(hir_module, left.type) && !boolean(left.type);
        const bool complements = scalar && (complement_of(left_id) == right_id || complement_of(right_id) == left_id);
        if (scalar && comparison(value.binary) && right.kind == ValueKind::ConstantInteger) {
            if (const auto known = decided_by_extreme(value.binary, mask_to(UInt128{right.integer, right.integer_high}, bits), bits)) {
                make_integer_constant(value, *known ? UInt128{1} : UInt128{});
                continue;
            }
        }
        // Operands that cancel, absorb or complete each other. Integers wrap,
        // so an overflow on the way does not change the result.
        switch (value.binary) {
        case BinaryOperation::Add:
            if (constant_integer(left_constant, {})) replacement = right_id;
            else if (constant_integer(right_constant, {})) replacement = left_id;
            else if (!scalar) break;
            else if (complements) constant = all_ones;
            else if (left.kind == ValueKind::Binary && left.binary == BinaryOperation::Subtract &&
                     left.operands[1] == right_id) replacement = left.operands[0];
            else if (right.kind == ValueKind::Binary && right.binary == BinaryOperation::Subtract &&
                     right.operands[1] == left_id) replacement = right.operands[0];
            else if (const auto minus = negation_of(right_id)) {
                if (*minus == left_id) constant = UInt128{};
                else {
                    value.binary = BinaryOperation::Subtract;
                    value.operands[1] = *minus;
                }
            } else if (const auto taken = negation_of(left_id)) {
                if (*taken == right_id) constant = UInt128{};
                else {
                    value.binary = BinaryOperation::Subtract;
                    value.operands = {right_id, *taken};
                }
            }
            break;
        case BinaryOperation::Subtract:
            if (constant_integer(right_constant, {})) replacement = left_id;
            else if (!scalar) break;
            else if (left_id == right_id) constant = UInt128{};
            else if (const auto other = partner(left_id, BinaryOperation::Add, right_id)) replacement = *other;
            else if (const auto subtrahend = partner(right_id, BinaryOperation::Add, left_id);
                     subtrahend && readers[right_id.value] == 1 && !value.rare->patch_sink && !right.rare->patch_sink) {
                value.kind = ValueKind::Unary;
                value.unary = UnaryOperation::Negate;
                value.operands = {*subtrahend};
                continue;
            } else if (right.kind == ValueKind::Binary && right.binary == BinaryOperation::Subtract &&
                     right.operands[0] == left_id) replacement = right.operands[1];
            else if (const auto minus = negation_of(right_id)) {
                if (constant_integer(left_constant, {})) replacement = *minus;
                else {
                    value.binary = BinaryOperation::Add;
                    value.operands[1] = *minus;
                }
            }
            break;
        case BinaryOperation::Multiply:
            if (constant_integer(left_constant, {1})) replacement = right_id;
            else if (constant_integer(right_constant, {1})) replacement = left_id;
            else if (constant_integer(left_constant, {})) replacement = left_id;
            else if (constant_integer(right_constant, {})) replacement = right_id;
            break;
        case BinaryOperation::SignedDivide:
        case BinaryOperation::UnsignedDivide:
            if (packed && constant_integer(right_constant, {1})) replacement = left_id;
            [[fallthrough]];
        case BinaryOperation::UnsignedRemainder:
            if (scalar && value.binary != BinaryOperation::SignedDivide &&
                right.kind == ValueKind::ConstantInteger && !right.rare->patch_sink &&
                known_bits(function, hir_module, left_id).may < UInt128{right.integer, right.integer_high}) {
                if (value.binary == BinaryOperation::UnsignedRemainder) replacement = left_id;
                else constant = UInt128{};
            }
            break;
        case BinaryOperation::BitAnd:
            if (constant_integer(left_constant, all_ones) || left_id == right_id) replacement = right_id;
            else if (constant_integer(right_constant, all_ones)) replacement = left_id;
            else if (constant_integer(left_constant, {})) replacement = left_id;
            else if (constant_integer(right_constant, {})) replacement = right_id;
            else if (complements) constant = UInt128{};
            else if (partner(right_id, BinaryOperation::BitOr, left_id)) replacement = left_id;
            else if (partner(left_id, BinaryOperation::BitOr, right_id)) replacement = right_id;
            else if (scalar && right.kind == ValueKind::ConstantInteger && !right.rare->patch_sink) {
                const auto facts = known_bits(function, hir_module, left_id);
                const auto mask = UInt128{right.integer, right.integer_high};
                const auto kept = bit_and(facts.may, mask);
                if (kept == bit_and(facts.must, mask)) constant = kept;
                else if (kept == facts.may) replacement = left_id;
            } else if (scalar && left.kind == ValueKind::Binary && right.kind == ValueKind::Binary &&
                       (left.binary == BinaryOperation::ShiftLeft || right.binary == BinaryOperation::ShiftLeft)) {
                const auto a = known_bits(function, hir_module, left_id);
                const auto b = known_bits(function, hir_module, right_id);
                if (bit_and(a.may, b.may) == UInt128{}) constant = UInt128{};
            }
            break;
        case BinaryOperation::BitOr:
            if (constant_integer(left_constant, all_ones)) replacement = left_id;
            else if (constant_integer(right_constant, all_ones) || left_id == right_id) replacement = right_id;
            else if (complements) constant = all_ones;
            else if (partner(right_id, BinaryOperation::BitAnd, left_id)) replacement = left_id;
            else if (partner(left_id, BinaryOperation::BitAnd, right_id)) replacement = right_id;
            else if (scalar && right.kind == ValueKind::ConstantInteger && !right.rare->patch_sink &&
                     (right.integer || right.integer_high) && (left.kind == ValueKind::Cast || left.kind == ValueKind::Binary)) {
                const auto facts = known_bits(function, hir_module, left_id);
                const auto mask = UInt128{right.integer, right.integer_high};
                const auto set = bit_or(facts.must, mask);
                if (set == bit_or(facts.may, mask)) constant = set;
                else if (set == facts.must) replacement = left_id;
            }
            if (replacement || constant) break;
            [[fallthrough]];
        case BinaryOperation::BitXor:
            if (constant_integer(left_constant, {})) replacement = right_id;
            else if (constant_integer(right_constant, {})) replacement = left_id;
            else if (value.binary == BinaryOperation::BitOr || packed) break;
            else if (left_id == right_id) constant = UInt128{};
            else if (complements) constant = all_ones;
            else if (const auto other = partner(left_id, BinaryOperation::BitXor, right_id)) replacement = *other;
            else if (const auto rest = partner(right_id, BinaryOperation::BitXor, left_id)) replacement = *rest;
            break;
        case BinaryOperation::ShiftLeft:
        case BinaryOperation::ShiftRightArithmetic:
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::RotateLeft:
        case BinaryOperation::RotateRight:
            if (constant_integer(right_constant, {}) || constant_integer(left_constant, {}) ||
                (value.binary != BinaryOperation::ShiftLeft && value.binary != BinaryOperation::ShiftRightLogical &&
                 constant_integer(left_constant, all_ones))) replacement = left_id;
            else if (scalar && right.kind == ValueKind::ConstantInteger && !right.rare->patch_sink &&
                     right.integer < bits && !right.integer_high &&
                     (left.kind == ValueKind::Cast || left.kind == ValueKind::Binary) &&
                     value.binary != BinaryOperation::RotateLeft && value.binary != BinaryOperation::RotateRight) {
                // The bits on which the masks disagree all leave the word.
                const auto facts = known_bits(function, hir_module, left_id);
                const auto varying = bit_xor(facts.must, facts.may);
                const auto amount = static_cast<unsigned>(right.integer);
                if ((value.binary == BinaryOperation::ShiftLeft
                        ? mask_to(varying, bits - amount) : shift_right(varying, amount)) == UInt128{})
                    constant = fold_integer_binary(value.binary, facts.must, {amount}, bits);
            }
            break;
        case BinaryOperation::NotEqual:
        case BinaryOperation::Equal: {
            // A `bool` equal to 1 or unequal to 0 is the `bool`; equal to 0
            // or unequal to 1, its negation.
            if (!boolean(left.type) ||
                (!constant_integer(right_constant, {}) && !constant_integer(right_constant, {1}))) {
                break;
            }
            if (constant_integer(right_constant, {}) == (value.binary == BinaryOperation::NotEqual)) {
                replacement = left_id;
                break;
            }
            if (left.kind == ValueKind::Binary && comparison(left.binary) &&
                readers[left_id.value] == 1 && !left.rare->patch_sink && !value.rare->patch_sink &&
                integer_type(hir_module, function.values[left.operands[0].value].type)) {
                if (const auto opposite = negated_integer_comparison(left.binary)) {
                    value.binary = *opposite;
                    value.operands = left.operands;
                    continue;
                }
            }
            value.kind = ValueKind::Unary;
            value.unary = UnaryOperation::IsZero;
            value.operands = {left_id};
            continue;
        }
        default: break;
        }
        if (constant && integer_type(hir_module, value.type)) {
            make_integer_constant(value, mask_to(*constant, type_bits(hir_module, value.type)));
            continue;
        }
        if (replacement) replacement = of_type(*replacement, value.type);
        if (!replacement || *replacement == value.id) continue;
        replacements.add(value.id, *replacement);
        removed.insert(value.id.value);
    }
    replacements.apply(function);
    remove_replaced_values(function, removed);
    simplify_demanded_bits(function, hir_module);
    fold_masked_thresholds(function, hir_module, options.tree_dce);
    fold_sign_tests(function, hir_module);
    fold_quotient_comparisons(function, hir_module, size_goal, subtarget, options);
    fold_range_tests(function, hir_module, subtarget);
}

namespace {

// The low bits up to the highest one of DEMANDED: the bits of an addition,
// subtraction, multiplication, or negation that those result bits read.
UInt128 low_demanded_bits(UInt128 demanded) {
    UInt128 result;
    for (unsigned index = 128; index-- > 0;) {
        if (bit(demanded, index)) {
            return mask_to(bit_not(UInt128{}), index + 1U);
        }
    }
    return result;
}

// Native arithmetic is modular. When every reader needs at most the
// low N bits, carry the register value past an N-bit assignment. For
// a recurrence keep a word PHI fed directly by the arithmetic. A read
// of the narrow value still sees its truncation, including at loop exit.
bool carry_low_bits(ManagedFunction& function, const hir::Module& module, const Subtarget& cpu,
                    std::span<const unsigned> widths, std::span<const UInt128> demanded) {
    using K = ValueKind;
    using C = CastOperation;
    ValueReplacements replacements;
    std::optional<UseLists> uses;
    std::vector<ValueId> changed;
    const auto append = [&](ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        function.values.push_back(std::move(value));
        return function.values.back().id;
    };
    const auto original = widths.size();
    for (std::size_t i = 0; i < original; ++i) {
        const auto& cast = function.values[i];
        if (cast.kind != K::Cast || (cast.cast != C::SignExtend && cast.cast != C::ZeroExtend) ||
            (widths[i] != 32 && widths[i] != cpu.integer_register_bits()) || cast.rare->patch_sink ||
            demanded[i] == UInt128{}) continue;
        const auto input = cast.operands.front();
        const auto width = widths[input.value];
        if ((width != 8 && width != 16) || mask_to(demanded[i], width) != demanded[i]) continue;
        // A cut of an integer of another type or width: convert that one. Where
        // a word has to be widened, one of the extensions is free: the zero
        // extension if the target describes the other one's instruction.
        if (const auto& cut = function.values[input.value];
            cut.kind == K::Cast && cut.cast == C::Truncate && !cut.rare->patch_sink) {
            const auto source = cut.operands.front();
            const auto from = widths[source.value];
            const auto extends = [&](unsigned bits) {
                return cpu.integer_operation_cost(CostedIntegerOperation::SignExtend, {bits, true}).has_value();
            };
            if (from >= 32 && function.values[source.value].type != cast.type &&
                (from >= widths[i] || extends(32) || extends(8))) {
                auto& whole = function.values[i];
                whole.cast = from == widths[i] ? C::Reinterpret : from > widths[i] ? C::Truncate
                             : extends(32) ? C::ZeroExtend : C::SignExtend;
                whole.operands = {source};
                changed.push_back(whole.id);
                continue;
            }
        }
        if (cast.cast == C::SignExtend &&
            !cpu.integer_operation_cost(CostedIntegerOperation::SignExtend, {width, true, {}, true})) continue;
        const auto& cut = function.values[input.value];
        if (cut.rare->patch_sink) continue;
        const auto id = cast.id;
        const auto type = cast.type;
        const auto uncut = [&](const ManagedValue& value) {
            return value.kind == K::Cast && value.cast == C::Truncate && !value.rare->patch_sink &&
                   function.values[value.operands.front().value].type == type;
        };
        if (uncut(cut)) {
            replacements.add(id, cut.operands.front());
        } else if (cut.kind == K::Phi && !cut.incoming.empty()) {
            // An unsigned subregister PHI can require another mask on
            // each backedge. Only carry it at a full register width.
            if (cast.cast == C::ZeroExtend && widths[i] < cpu.integer_register_bits()) continue;
            if (!uses) uses.emplace(function);
            const auto block = uses->definition_block(input);
            if (!block) continue;
            bool arithmetic = false;
            const bool valid = std::ranges::all_of(cut.incoming, [&](const PhiIncoming& edge) {
                const auto& from = function.values[edge.value.value];
                if (from.kind == K::ConstantInteger && !from.rare->patch_sink) return true;
                if (!uncut(from)) return false;
                arithmetic |= function.values[from.operands.front().value].kind == K::Binary;
                return true;
            });
            if (!valid || !arithmetic) continue;
            auto phi = cut;
            phi.type = type;
            const auto operation = cast.cast;
            for (auto& edge : phi.incoming) {
                const auto& from = function.values[edge.value.value];
                if (from.kind != K::ConstantInteger) {
                    edge.value = from.operands.front();
                    continue;
                }
                auto literal = make_cast(function, module, type, operation, edge.value);
                literal.location = from.location;
                literal.inline_site = from.inline_site;
                edge.value = append(std::move(literal));
                function.blocks[edge.predecessor.value].values.push_back(edge.value);
            }
            const auto wide = append(std::move(phi));
            auto& values = function.blocks[block->value].values;
            *std::ranges::find(values, input) = wide;
            const auto first = std::ranges::find_if(values, [&](ValueId v) {
                return function.values[v.value].kind != K::Phi;
            });
            values.insert(first, input);
            auto& narrow = function.values[input.value];
            narrow.kind = K::Cast;
            narrow.incoming.clear();
            narrow.cast = C::Truncate;
            narrow.operands = {wide};
            replacements.add(id, wide);
        } else continue;
        changed.push_back(id);
    }
    if (changed.empty()) return false;
    // A partial result no longer describes all the source variable's bits.
    if (!function.debug_bindings.empty()) {
        if (!uses) uses.emplace(function);
        std::vector<bool> affected(original);
        while (!changed.empty()) {
            const auto id = changed.back();
            changed.pop_back();
            if (affected[id.value]) continue;
            affected[id.value] = true;
            for (const auto& use : uses->uses(id)) {
                if (!use.user || use.user->value >= original) continue;
                const auto u = use.user->value;
                if (demanded[u] != mask_to(bit_not(UInt128{}), widths[u])) changed.push_back(*use.user);
            }
        }
        discard_debug_values(function, [&](ValueId id) { return id.value < original && affected[id.value]; });
    }
    replacements.apply(function);
    return true;
}

} // namespace

// Removes masking, setting, and offsetting that no user observes. A
// backward pass over the SSA graph, through phis, finds which bits of each
// integer value its users read; an operand then skips a bitwise operation
// with a constant, or the addition or subtraction of a constant, that
// leaves those bits unchanged: `(x + 16384) & 16383` reads `x & 16383`,
// and a 16-bit counter `(h + t) & 65535` whose users read only its low 16
// bits carries `h + t`. Lineage: LLVM SimplifyDemandedBits and BDCE.
bool simplify_demanded_bits(ManagedFunction& function, const hir::Module& hir_module,
                            const Subtarget* native) {
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    const auto count = function.values.size();
    std::vector<unsigned> widths(count);
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto type = function.values[id.value].type;
            const auto bits = type_bits(hir_module, type);
            if (integer_type(hir_module, type) && type != boolean &&
                bits != 0 && bits <= 128) {
                widths[id.value] = bits;
            }
        }
    }
    const auto all_bits = [&](ValueId id) {
        return mask_to(bit_not(UInt128{}), widths[id.value]);
    };
    // The narrowing below adds shift amounts, which `widths` lacks.
    const auto constant_of = [&](ValueId id) -> std::optional<UInt128> {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::ConstantInteger) return std::nullopt;
        const auto bits = id.value < count ? widths[id.value]
                                           : type_bits(hir_module, value.type);
        return mask_to(UInt128{value.integer, value.integer_high},
                       std::max(bits, 1U));
    };
    const auto shift_amount = [&](const ManagedValue& value)
        -> std::optional<unsigned> {
        const auto amount = constant_of(value.operands[1]);
        if (!amount || amount->high != 0 ||
            amount->low >= widths[value.id.value]) {
            return std::nullopt;
        }
        return static_cast<unsigned>(amount->low);
    };
    // The bits of operand INDEX that VALUE reads when its users read
    // DEMANDED of it, or no value when VALUE reads the whole operand.
    const auto operand_demand =
        [&](const ManagedValue& value, std::size_t index,
            UInt128 demanded) -> std::optional<UInt128> {
        const auto operand = value.operands[index];
        if (widths[value.id.value] == 0 || widths[operand.value] == 0) {
            return std::nullopt;
        }
        const auto width = widths[value.id.value];
        const auto mask = mask_to(bit_not(UInt128{}), width);
        switch (value.kind) {
        case ValueKind::Phi:
            return demanded;
        case ValueKind::Select:
            return index == 0 ? std::nullopt : std::optional(demanded);
        case ValueKind::Unary:
            if (value.unary == UnaryOperation::Negate) {
                return low_demanded_bits(demanded);
            }
            if (value.unary == UnaryOperation::BitNot) return demanded;
            return std::nullopt;
        case ValueKind::Cast: {
            const auto source = widths[operand.value];
            const auto source_mask = mask_to(bit_not(UInt128{}), source);
            switch (value.cast) {
            case CastOperation::Truncate:
            case CastOperation::Reinterpret:
            case CastOperation::ZeroExtend:
                return bit_and(demanded, source_mask);
            case CastOperation::SignExtend: {
                auto result = bit_and(demanded, source_mask);
                if (bit_and(demanded, bit_not(source_mask)) != UInt128{}) {
                    result = bit_or(result, shift_left(UInt128{1},
                                                       source - 1U));
                }
                return result;
            }
            default: return std::nullopt;
            }
        }
        case ValueKind::Binary:
            break;
        default: return std::nullopt;
        }
        if (value.operands.size() != 2 ||
            widths[value.operands[0].value] != width) {
            return std::nullopt;
        }
        const auto other = constant_of(value.operands[1U - index]);
        switch (value.binary) {
        case BinaryOperation::Add:
        case BinaryOperation::Subtract:
        case BinaryOperation::Multiply:
            return low_demanded_bits(demanded);
        case BinaryOperation::BitAnd:
            return other ? bit_and(demanded, *other) : demanded;
        case BinaryOperation::BitOr:
            return other ? bit_and(demanded, bit_not(*other)) : demanded;
        case BinaryOperation::BitXor:
            return demanded;
        case BinaryOperation::ShiftLeft:
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic: {
            const auto amount = shift_amount(value);
            if (index != 0 || !amount) return std::nullopt;
            if (value.binary == BinaryOperation::ShiftLeft) {
                return shift_right(demanded, *amount);
            }
            auto result = bit_and(shift_left(demanded, *amount), mask);
            if (value.binary == BinaryOperation::ShiftRightArithmetic &&
                *amount != 0 &&
                shift_right(demanded, width - *amount) != UInt128{}) {
                result = bit_or(result, shift_left(UInt128{1}, width - 1U));
            }
            return result;
        }
        default: return std::nullopt;
        }
    };

    std::vector<UInt128> demanded(count);
    std::vector<ValueId> work;
    const auto demand = [&](ValueId id, UInt128 bits) {
        if (id.value >= count || widths[id.value] == 0) return;
        const auto merged = bit_or(demanded[id.value],
                                   bit_and(bits, all_bits(id)));
        if (merged == demanded[id.value]) return;
        demanded[id.value] = merged;
        work.push_back(id);
    };
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            for (std::size_t index = 0; index < value.operands.size();
                 ++index) {
                // Users whose reads depend on their own demand propagate
                // once they are demanded.
                if (!operand_demand(value, index, all_bits(id))) {
                    demand(value.operands[index], bit_not(UInt128{}));
                }
            }
            for (const auto& argument : value.call_arguments) {
                if (argument.value) demand(*argument.value, bit_not(UInt128{}));
            }
        }
        if (block.terminator.value) {
            demand(*block.terminator.value, bit_not(UInt128{}));
        }
    }
    while (!work.empty()) {
        const auto id = work.back();
        work.pop_back();
        const auto& value = function.values[id.value];
        for (std::size_t index = 0; index < value.operands.size(); ++index) {
            if (const auto bits =
                    operand_demand(value, index, demanded[id.value])) {
                demand(value.operands[index], *bits);
            }
        }
        if (value.kind == ValueKind::Phi) {
            for (const auto& incoming : value.incoming) {
                demand(incoming.value, demanded[id.value]);
            }
        }
    }

    if (native) return carry_low_bits(function, hir_module, *native, widths, demanded);

    // Signed arithmetic may not overflow in GIMPLE serialized without
    // -fwrapv, so only unsigned values skip their masks.
    const auto skipped = [&](ValueId id, UInt128 bits) -> std::optional<ValueId> {
        if (widths[id.value] == 0 ||
            !unsigned_integer_type(hir_module, function.values[id.value].type)) {
            return std::nullopt;
        }
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Binary || value.operands.size() != 2) {
            return std::nullopt;
        }
        const auto right = constant_of(value.operands[1]);
        const auto left = constant_of(value.operands[0]);
        if (left && right) return std::nullopt;
        const auto variable = right ? value.operands[0] : value.operands[1];
        const auto constant = right ? right : left;
        if (!constant) return std::nullopt;
        switch (value.binary) {
        case BinaryOperation::BitAnd:
            if (bit_and(bits, bit_not(*constant)) == UInt128{}) return variable;
            break;
        case BinaryOperation::BitOr:
        case BinaryOperation::BitXor:
            if (bit_and(bits, *constant) == UInt128{}) return variable;
            break;
        case BinaryOperation::Add:
            if (bit_and(*constant, low_demanded_bits(bits)) == UInt128{}) {
                return variable;
            }
            break;
        case BinaryOperation::Subtract:
            if (right &&
                bit_and(*constant, low_demanded_bits(bits)) == UInt128{}) {
                return variable;
            }
            break;
        default: break;
        }
        return std::nullopt;
    };
    std::vector<ValueId> changed;
    const auto partial = [&](ValueId id) {
        return widths[id.value] && demanded[id.value] != all_bits(id);
    };
    bool simplified = false;
    const auto bypass = [&](ValueId user, ValueId& operand, UInt128 bits) {
        const auto old = operand;
        while (const auto next = skipped(operand, bits)) operand = *next;
        if (operand == old) return;
        simplified = true;
        if (partial(user)) changed.push_back(user);
    };
    const auto signed_arithmetic = [&](const ManagedValue& value) {
        if (!signed_type(hir_module, value.type)) return false;
        return (value.kind == ValueKind::Binary &&
                (value.binary == BinaryOperation::Add ||
                 value.binary == BinaryOperation::Subtract ||
                 value.binary == BinaryOperation::Multiply ||
                 value.binary == BinaryOperation::ShiftLeft)) ||
               (value.kind == ValueKind::Unary &&
                value.unary == UnaryOperation::Negate) ||
               value.kind == ValueKind::Cast || value.kind == ValueKind::Phi;
    };
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            auto& value = function.values[id.value];
            if (signed_arithmetic(value)) continue;
            for (std::size_t index = 0; index < value.operands.size();
                 ++index) {
                const auto bits =
                    operand_demand(value, index, demanded[id.value]);
                if (bits) {
                    bypass(id, value.operands[index], *bits);
                }
            }
            if (value.kind == ValueKind::Phi) {
                for (auto& incoming : value.incoming) {
                    bypass(id, incoming.value, demanded[id.value]);
                }
            }
        }
    }

    // A truncated right shift by c whose users read only bits below
    // `width - c` truncates first: those bits of trunc(x >> c) are the bits
    // of trunc(x) >> c, so `(u32)(x >> 16)` read through its low 16 bits
    // reads only the low word of x. The shift must have no other user.
    const UseLists uses(function);
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size();
             ++position) {
            const auto id = block.values[position];
            const auto& value = function.values[id.value];
            if (id.value >= count || value.kind != ValueKind::Cast ||
                value.cast != CastOperation::Truncate ||
                value.operands.size() != 1) {
                continue;
            }
            const auto shift_id = value.operands.front();
            const auto& shift = function.values[shift_id.value];
            const auto width = widths[id.value];
            if (shift_id.value >= count || shift.kind != ValueKind::Binary ||
                (shift.binary != BinaryOperation::ShiftRightLogical &&
                 shift.binary != BinaryOperation::ShiftRightArithmetic) ||
                shift.operands.size() != 2 ||
                uses.uses(shift_id).size() != 1 || width == 0 ||
                widths[shift_id.value] <= width) {
                continue;
            }
            const auto amount = shift_amount(shift);
            if (!amount || *amount == 0 || *amount >= width ||
                demanded[id.value] == UInt128{} ||
                bit_and(demanded[id.value],
                        bit_not(mask_to(bit_not(UInt128{}),
                                        width - *amount))) != UInt128{}) {
                continue;
            }
            const auto append = [&](ManagedValue added) {
                added.id = {static_cast<std::uint32_t>(function.values.size())};
                added.type = function.values[id.value].type;
                added.location = function.values[id.value].location;
                added.inline_site = function.values[id.value].inline_site;
                added.location.moved = function.values[id.value].location.moved;
                function.values.push_back(std::move(added));
                return function.values.back().id;
            };
            const auto narrow = append(make_cast(function, hir_module, value.type,
                CastOperation::Truncate, shift.operands.front()));
            ManagedValue constant;
            make_integer_constant(constant, UInt128{*amount});
            const auto distance = append(std::move(constant));
            auto& rewritten = function.values[id.value];
            rewritten.kind = ValueKind::Binary;
            rewritten.binary =
                unsigned_integer_type(hir_module, rewritten.type)
                ? BinaryOperation::ShiftRightLogical
                : BinaryOperation::ShiftRightArithmetic;
            rewritten.operands = {narrow, distance};
            simplified = true;
            changed.push_back(id);
            block.values.insert(
                block.values.begin() + static_cast<std::ptrdiff_t>(position),
                {narrow, distance});
            position += 2;
        }
    }
    // The bits outside the demand can change at each dependent operation,
    // including across a PHI. A fully demanded result restores equality.
    if (!changed.empty() && !function.debug_bindings.empty()) {
        std::vector<bool> affected(count);
        while (!changed.empty()) {
            const auto id = changed.back();
            changed.pop_back();
            if (affected[id.value]) continue;
            affected[id.value] = true;
            for (const auto& use : uses.uses(id))
                if (use.user && partial(*use.user)) changed.push_back(*use.user);
        }
        discard_debug_values(function, [&](ValueId id) { return affected[id.value]; });
    }
    return simplified;
}

namespace {

// A shared step and its input may both need registers until the
// combined add. Charge the extra lifetime against volatile GPRs only.
// Do not extend through a call, or into an unpriced predecessor.
class AdditionRoom {
public:
    AdditionRoom(const ManagedFunction& function, const hir::Module& module,
                 const Subtarget& subtarget, const CompilerOptions& options)
        : function_(function), budget_(function, module, subtarget, options, 0, std::nullopt, true),
          live_(block_liveness(function)), capacity_(budget_.volatile_capacity(0)) {}

    bool extend(const ManagedBlock& block, std::size_t to, ValueId base) {
        if (block.id != block_) measure(block);
        const auto read = last_.find(base.value);
        if (read == last_.end()) return false;
        if (read->second >= to) return true;
        // A final argument use ends before the call clobbers its registers.
        if (function_.values[block.values[read->second].value].kind == ValueKind::Call) return false;
        const auto cost = budget_.weight(base)[0];
        if (!cost) return false;
        for (auto i = read->second + 1; i <= to; ++i)
            if (free_[i] < cost) return false;
        // Later folds pay for earlier extensions, but need only pay
        // once for a base shared between several sums.
        for (auto i = read->second + 1; i <= to; ++i) free_[i] -= cost;
        read->second = to;
        return true;
    }

private:
    void measure(const ManagedBlock& block) {
        block_ = block.id;
        last_.clear();
        free_.resize(block.values.size());
        unsigned held = 0;
        const auto read = [&](ValueId id, std::size_t at) {
            const auto kind = function_.values[id.value].kind;
            if (kind == ValueKind::ConstantInteger || kind == ValueKind::ConstantFloating) return;
            if (last_.emplace(id.value, at).second) held += budget_.weight(id)[0];
        };
        for (auto id : live_.live_out[block.id.value]) read(ValueId{id}, block.values.size());
        if (block.terminator.value) read(*block.terminator.value, block.values.size());
        for (auto i = block.values.size(); i-- > 0;) {
            const auto id = block.values[i];
            const auto& op = function_.values[id.value];
            if (last_.contains(id.value)) held -= budget_.weight(id)[0];
            if (op.kind != ValueKind::Phi) {
                for (auto arg : op.operands) read(arg, i);
                for (const auto& arg : op.call_arguments)
                    if (arg.value) read(*arg.value, i);
            }
            free_[i] = op.kind == ValueKind::Call || held >= capacity_ ? 0 : capacity_ - held;
        }
    }

    const ManagedFunction& function_;
    RegisterBudget budget_;
    BlockLiveness live_;
    unsigned capacity_;
    std::optional<BlockId> block_;
    std::unordered_map<std::uint32_t, std::size_t> last_;
    std::vector<unsigned> free_;
};

} // namespace

// Bypass a constant step without changing its other users. IndexedAddress
// counts elements, so only combine steps of the same pointer type.
void fold_constant_additions(ManagedFunction& function, const hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             unsigned minimum_bits) {
    if (!options.fold_constant_additions) return;
    struct Step {
        ValueId base;
        UInt128 offset;
        bool negative{};
    };
    const auto step = [&](const ManagedValue& op) -> std::optional<Step> {
        if (op.kind == ValueKind::Unary && integer_type(module, op.type)) {
            if (op.unary == UnaryOperation::Negate) return Step{op.operands[0], {}, true};
            if (op.unary == UnaryOperation::BitNot) return Step{op.operands[0], bit_not(UInt128{}), true};
        }
        const bool indexed = op.kind == ValueKind::IndexedAddress;
        if (!indexed && (op.kind != ValueKind::Binary ||
            (op.binary != BinaryOperation::Add && op.binary != BinaryOperation::Subtract) ||
            !integer_type(module, op.type))) return std::nullopt;
        const auto left = op.operands[0], right = op.operands[1];
        if (const auto c = folded_integer_constant(function, module, right))
            return Step{left, !indexed && op.binary == BinaryOperation::Subtract ? negate(*c) : *c};
        if (!indexed) {
            if (const auto c = folded_integer_constant(function, module, left))
                return Step{right, *c, op.binary == BinaryOperation::Subtract};
        }
        return std::nullopt;
    };
    std::optional<AdditionRoom> room;
    std::optional<UseLists> uses;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        for (std::size_t pos = 0; pos < block.values.size(); ++pos) {
            const auto id = block.values[pos];
            if (!rewritten.empty()) rewritten.push_back(id);
            const auto& op = function.values[id.value];
            if (minimum_bits && (op.kind != ValueKind::Binary ||
                                 type_bits(module, op.type) < minimum_bits)) continue;
            const auto outer = step(op);
            if (!outer) continue;
            const bool indexed = op.kind == ValueKind::IndexedAddress;
            const auto type = op.type;
            const auto bits = type_bits(module, type);
            auto input = outer->base;
            while (function.values[input.value].kind == ValueKind::Cast) {
                const auto& cast = function.values[input.value];
                const auto from = function.values[cast.operands.front().value].type;
                if (cast.cast != CastOperation::Reinterpret ||
                    !vector_element_compatible(module, from, type)) break;
                input = cast.operands.front();
            }
            const auto& previous = function.values[input.value];
            if (indexed != (previous.kind == ValueKind::IndexedAddress) ||
                !vector_element_compatible(module, previous.type, type)) continue;
            const auto inner = step(previous);
            if (!inner) continue;
            // Each step is either x+c or c-x. Compose the signs as well as
            // the offsets before choosing the final operation.
            const bool negative = inner->negative != outer->negative;
            const auto sum = mask_to(outer->negative ? subtract(outer->offset, inner->offset)
                                                     : add(outer->offset, inner->offset), bits);
            // A shared step stays live. Keeping its base live too can
            // force edge copies when the step feeds a phi (for example
            // after peeling a loop with early exits).
            if (!uses) uses.emplace(function);
            bool shared = false, feeds_phi = false;
            for (auto part = outer->base;; part = function.values[part.value].operands.front()) {
                const auto& readers = uses->uses(part);
                shared |= readers.size() > 1;
                feeds_phi |= std::ranges::any_of(readers, [](const ValueUse& use) {
                    return use.kind == UseKind::PhiIncoming;
                });
                if (part == input) break;
            }
            // Even cancellation can extend a loop counter's lifetime.
            // A parameter used outside the entry block may live in a
            // spill slot. Keep the shared step there rather than risk
            // a reload for every address derived from it.
            // Folding c - (x + d) may reuse the price of materializing c.
            // Otherwise, introduce a constant minuend only if it is native.
            if (negative && sum != UInt128{} &&
                subtarget.integer_operation_instructions(CostedIntegerOperation::Subtract,
                    {bits, false, sum.low, true}) != 1) {
                if (!outer->negative || outer->offset == UInt128{} || op.kind != ValueKind::Binary ||
                    subtarget.integer_constant_materialization_cost({bits, sum.low, sum.high, false}) >
                    subtarget.integer_constant_materialization_cost(
                        {bits, outer->offset.low, outer->offset.high, false})) continue;
            }
            if (shared && (negative || inner->negative || feeds_phi ||
                (function.values[inner->base.value].kind == ValueKind::Parameter &&
                 uses->definition_block(inner->base) != block.id))) continue;
            if (shared && sum != UInt128{}) {
                // Don't add a constant materialization. Price an indexed
                // step in bytes, even though the MIR counts elements.
                const auto scale = indexed ? storage_size(module, *module.type(type).pointee,
                                                           subtarget.target()) : 1;
                const auto bytes = convert_integer(multiply(sum, UInt128{scale}), {bits, true}, {64});
                if (subtarget.integer_operation_instructions(
                        CostedIntegerOperation::Add, {bits, false, bytes.low, true}) != 1) continue;
            }

            if (shared) {
                if (!room) room.emplace(function, module, subtarget, options);
                if (!room->extend(block, pos, inner->base)) continue;
            }

            if (!negative && sum == UInt128{}) {
                auto& root = function.values[id.value];
                root.kind = ValueKind::Cast;
                root.cast = CastOperation::Reinterpret;
                root.operands = {inner->base};
                continue;
            }
            if (rewritten.empty()) {
                const auto at = std::ranges::find(block.values, id);
                rewritten.insert(rewritten.end(), block.values.begin(), at);
            } else {
                rewritten.pop_back();
            }
            const auto emit = [&](ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.location = function.values[id.value].location;
                value.inline_site = function.values[id.value].inline_site;
                rewritten.push_back(value.id);
                function.values.push_back(std::move(value));
                return rewritten.back();
            };
            // Even two defined signed steps may have an unrepresentable
            // sum. Do the combined addition in the unsigned domain.
            auto domain = indexed ? function.values[op.operands[1].value].type : type;
            if (!indexed && signed_type(module, type))
                domain = *module.builtin(bits == 128 ? BuiltinType::U128 : bits == 64 ? BuiltinType::U64 :
                                         bits == 32 ? BuiltinType::U32 : bits == 16 ? BuiltinType::U16 :
                                         BuiltinType::U8);
            auto base = inner->base;
            if (!indexed && function.values[base.value].type != domain)
                base = emit(make_cast(function, module, domain, CastOperation::Reinterpret, base));
            ManagedValue constant;
            constant.type = domain;
            make_integer_constant(constant, sum);
            const auto offset = emit(std::move(constant));
            const auto operation = negative ? BinaryOperation::Subtract : BinaryOperation::Add;
            const auto left = negative ? offset : base;
            const auto right = negative ? base : offset;
            if (!indexed && domain != type) {
                ManagedValue addition;
                addition.kind = ValueKind::Binary;
                addition.binary = operation;
                addition.type = domain;
                addition.operands = {left, right};
                const auto result = emit(std::move(addition));
                auto& root = function.values[id.value];
                root.kind = ValueKind::Cast;
                root.cast = CastOperation::Reinterpret;
                root.operands = {result};
            } else {
                auto& root = function.values[id.value];
                if (!indexed) root.kind = ValueKind::Binary;
                root.binary = operation;
                root.operands = {left, right};
            }
            rewritten.push_back(id);
        }
        if (!rewritten.empty()) block.values = std::move(rewritten);
    }
}

} // namespace cross::mir
