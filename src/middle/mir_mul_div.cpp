// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_mul_div.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_loop_vectorize.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

// The unsigned type of an integer type's width, in which the shifts and
// additions that replace a multiplication wrap exactly as it does. Narrow
// signed types are left alone: their registers hold extended values.
std::optional<hir::TypeId> modular_multiply_type(const hir::Module& module,
                                                 hir::TypeId id) {
    if (unsigned_integer_type(module, id)) return id;
    if (!integer_type(module, id)) return std::nullopt;
    switch (module.type(id).builtin) {
    case BuiltinType::I32: return module.builtin(BuiltinType::U32);
    case BuiltinType::I64: return module.builtin(BuiltinType::U64);
    case BuiltinType::Iptr: return module.builtin(BuiltinType::Uptr);
    default: return std::nullopt;
    }
}

// Values that lie on a path from a header PHI to its backedge input.
// Other PHIs end the walk; their next-iteration dependencies are not assumed.
std::unordered_set<std::uint32_t> recurrence_path_values(
    const ManagedFunction& function, const CanonicalLoop& loop, ValueId phi,
    ValueId update, const UseLists& uses) {
    std::unordered_map<std::uint32_t, bool> dependent;
    std::unordered_set<std::uint32_t> path;
    // A walk cut off by the depth limit leaves the cached answers of the
    // values above it incomplete, so the path is then unknown.
    bool truncated = false;
    const auto visit = [&](const auto& self, ValueId id,
                           unsigned depth) -> bool {
        if (id == phi) {
            path.insert(id.value);
            return true;
        }
        if (const auto found = dependent.find(id.value);
            found != dependent.end()) return found->second;
        const auto definition = uses.definition_block(id);
        if (!definition || !loop.blocks.contains(definition->value)) return false;
        if (depth >= 64) {
            truncated = true;
            return false;
        }
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Phi) return false;
        dependent[id.value] = false;
        bool carried = false;
        for (const auto operand : value.operands) {
            carried = self(self, operand, depth + 1U) || carried;
        }
        dependent[id.value] = carried;
        if (carried) path.insert(id.value);
        return carried;
    };
    (void)visit(visit, update, 0);
    if (truncated) path.clear();
    return path;
}

namespace {

// The operations a preset spends on one expanded multiplication: the
// RISC/CISC balance scales the budget, so a CISC target keeps its multiply
// unless a recurrence waits on it.
unsigned multiply_operation_budget(const CompilerOptions& options) {
    const auto risc_weight = 100U - std::min(options.risc_cisc_balance, 100U);
    const unsigned risc_budget =
        options.optimize_for == OptimizationGoal::Speed ? 5U : 2U;
    return risc_budget * risc_weight / 100U;
}

} // namespace

// The shifts and additions that replace a multiplication by `multiplier`
// (not 0, 1, or -1) at `bits` when the target's costs prefer them: on a
// loop recurrence (`carried`) at speed when their latency is lower,
// otherwise when they fit the operation budget and, at speed, cost less
// than the multiply's latency.
std::optional<MultiplyExpansion> plan_constant_multiplication(
    const Subtarget& subtarget, const CompilerOptions& options, unsigned bits,
    bool is_signed, std::uint64_t multiplier, bool carried) {
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    const auto operation_budget = multiply_operation_budget(options);
    if (operation_budget == 0 && !carried) return std::nullopt;

    // Non-adjacent signed digits minimize the number of shifted
    // addends. For example, 3*x becomes (x<<2)-x and 17*x becomes
    // (x<<4)+x. This is modular arithmetic: a digit at or above the
    // width vanishes, so the highest remaining digit may subtract.
    MultiplyExpansion expansion;
    auto& digits = expansion.digits;
    auto remaining = multiplier;
    for (unsigned shift = 0; remaining != 0 && shift < bits;
         ++shift, remaining >>= 1U) {
        if ((remaining & 1U) == 0) continue;
        const bool subtract = (remaining & 3U) == 3U;
        digits.push_back({shift, subtract});
        if (subtract) ++remaining;
        else --remaining;
    }
    std::reverse(digits.begin(), digits.end());
    // An adding digit leads; without one the first term is negated.
    const auto head = std::find_if(
        digits.begin(), digits.end(),
        [](const MultiplyExpansion::Digit& digit) { return !digit.subtract; });
    const bool negated = head == digits.end();
    expansion.negated = negated;
    if (!negated) std::rotate(digits.begin(), head, head + 1);
    unsigned cost = static_cast<unsigned>(digits.size() - 1U) +
                    (negated ? 1U : 0U);
    for (const auto digit : digits) {
        if (digit.shift != 0) ++cost;
    }
    const auto multiply_latency = [&] {
        return subtarget.integer_operation_cost(
            CostedIntegerOperation::Multiply,
            {bits, is_signed, options.peephole2 ? std::optional{multiplier} : std::nullopt});
    };
    bool latency_choice = false;
    if (speed && carried) {
        const IntegerOperationCostQuery query{bits, false};
        auto latency = std::optional<unsigned>{0};
        for (std::size_t index = 0; index < digits.size(); ++index) {
            const auto digit = digits[index];
            auto term = digit.shift == 0
                ? std::optional<unsigned>{0}
                : subtarget.integer_operation_cost(
                      CostedIntegerOperation::ShiftLeft,
                      {bits, false, digit.shift});
            if (!term || !latency) {
                latency.reset();
                break;
            }
            if (index == 0) {
                latency = *term;
                if (negated) {
                    const auto negate = subtarget.integer_operation_cost(
                        CostedIntegerOperation::Negate, query);
                    if (!negate) latency.reset();
                    else *latency += *negate;
                }
            } else {
                const auto combine = subtarget.integer_operation_cost(
                    digit.subtract ? CostedIntegerOperation::Subtract
                                   : CostedIntegerOperation::Add,
                    query);
                if (!combine) latency.reset();
                else *latency = std::max(*latency, *term) + *combine;
            }
        }
        const auto multiply = multiply_latency();
        // The CPU issues the operations issue_width at a time, so
        // their number also bounds the expansion's time.
        const auto width = std::max(1U, subtarget.issue_width());
        if (latency) {
            latency = std::max(*latency, (cost + width - 1U) / width);
        }
        latency_choice = latency && multiply && *latency < *multiply;
        if (latency && multiply && !latency_choice) return std::nullopt;
    }
    if (!latency_choice) {
        if (cost == 0 || cost > operation_budget) return std::nullopt;
        if (speed) {
            const auto multiply = multiply_latency();
            if (multiply && cost >= *multiply) return std::nullopt;
        }
    }
    expansion.operations = cost;
    return expansion;
}

// Join the constants by which products, shifts, negations and sums scale one
// value: (x << 24) * k, x * 11 + x. One product replaces them where at least
// one of them is a product and it costs no more than all of them. Expansion
// into shifts and additions comes later. Skips integers below MINIMUM_BITS.
bool fold_constant_factors(ManagedFunction& function, const hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           unsigned minimum_bits) {
    using B = BinaryOperation;
    if (!options.tree_reassoc) return false;
    const auto constant = [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::ConstantInteger;
    };
    if (std::ranges::none_of(function.values, [&](const ManagedValue& v) {
            return v.kind == ValueKind::Binary && v.binary == B::Multiply && v.operands.size() == 2 &&
                   (constant(v.operands[0]) || constant(v.operands[1]));
        })) return false;
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    const UseLists uses(function);
    unsigned bits{};
    bool is_signed{};
    // A factor as the target computes it: the operations of the expansion
    // that a later pass may choose, or a multiplication.
    const auto price = [&](UInt128 factor) -> unsigned {
        factor = mask_to(factor, bits);
        if (factor == UInt128{} || factor == UInt128{1}) return 0;
        if (factor == mask_to(bit_not(UInt128{}), bits) ||
            bit_and(factor, subtract(factor, UInt128{1})) == UInt128{}) return 1;
        if (bits > 64) return 8;
        if (options.tree_slsr)
            if (const auto expansion = plan_constant_multiplication(subtarget, options, bits, is_signed,
                                                                    factor.low, false))
                return expansion->operations;
        if (!speed) return 1U + subtarget.integer_constant_materialization_cost({bits, factor.low, 0, is_signed});
        return subtarget.integer_operation_cost(CostedIntegerOperation::Multiply, {bits, is_signed, factor.low})
            .value_or(8);
    };
    struct Scaled {
        ValueId base;
        UInt128 factor{1};
        unsigned cost{}, steps{};
        bool product{};
    };
    // Signed arithmetic must not overflow, so the joined constant has to be
    // exact; its factors are, since the program computes with them.
    const auto exact = [&](UInt128 factor) {
        if (!is_signed) return true;
        const auto sign = shift_left(UInt128{1}, bits - 1U);
        return subtract(bit_xor(mask_to(factor, bits), sign), sign) == factor;
    };
    const auto extended = [&](UInt128 factor) {
        factor = mask_to(factor, bits);
        if (!is_signed) return factor;
        const auto sign = shift_left(UInt128{1}, bits - 1U);
        return subtract(bit_xor(factor, sign), sign);
    };
    const auto scaled = [&](const auto& self, ValueId id, bool root, unsigned depth) -> Scaled {
        const Scaled leaf{id};
        // A value with other readers stays, so nothing is saved.
        if (!depth || (!root && uses.uses(id).size() != 1)) return leaf;
        const auto& value = function.values[id.value];
        const auto joined = [&](Scaled inner, UInt128 factor, unsigned cost, bool product) {
            const auto total = multiply(inner.factor, factor);
            if (!exact(total)) return leaf;
            return Scaled{inner.base, extended(total), inner.cost + cost, inner.steps + 1, inner.product || product};
        };
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::Negate)
            return joined(self(self, value.operands[0], false, depth - 1), negate(UInt128{1}), 1, false);
        if (value.kind != ValueKind::Binary || value.operands.size() != 2) return leaf;
        const auto left = value.operands[0], right = value.operands[1];
        const auto literal = [&](ValueId operand) {
            const auto& c = function.values[operand.value];
            return UInt128{c.integer, c.integer_high};
        };
        switch (value.binary) {
        case B::Multiply: {
            if (constant(left) == constant(right)) return leaf;
            const auto factor = extended(literal(constant(right) ? right : left));
            return joined(self(self, constant(right) ? left : right, false, depth - 1), factor, price(factor), true);
        }
        case B::ShiftLeft: {
            if (!constant(right) || constant(left)) return leaf;
            const auto count = literal(right);
            if (!(count < UInt128{bits - is_signed})) return leaf;
            return joined(self(self, left, false, depth - 1),
                          shift_left(UInt128{1}, static_cast<unsigned>(count.low)), 1, false);
        }
        case B::Add:
        case B::Subtract: {
            if (value.binary == B::Subtract && constant(left) && literal(left) == UInt128{})
                return joined(self(self, right, false, depth - 1), negate(UInt128{1}), 1, false);
            if (constant(left) || constant(right)) return leaf;
            const auto a = self(self, left, false, depth - 1), b = self(self, right, false, depth - 1);
            if (a.base != b.base) return leaf;
            const auto total = value.binary == B::Add ? add(a.factor, b.factor) : subtract(a.factor, b.factor);
            if (!exact(total)) return leaf;
            return {a.base, extended(total), a.cost + b.cost + 1, a.steps + b.steps + 1, a.product || b.product};
        }
        default: return leaf;
        }
    };
    bool changed = false;
    std::unordered_set<std::uint32_t> removed;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto type = function.values[id.value].type;
            bits = integer_type(module, type) && type != module.builtin(BuiltinType::Bool)
                ? type_bits(module, type) : 0U;
            is_signed = bits && !options.wrapv && signed_type(module, type);
            const auto whole = bits && bits >= minimum_bits && (bits < 128 || !is_signed)
                ? scaled(scaled, id, true, 6U) : Scaled{};
            if (whole.steps < 2 || !whole.product || price(whole.factor) > whole.cost ||
                function.values[whole.base.value].type != type) {
                rewritten.push_back(id);
                continue;
            }
            const auto factor = mask_to(whole.factor, bits);
            changed = true;
            auto& result = function.values[id.value];
            if (factor == UInt128{1}) {
                replace_value_uses(function, id, whole.base);
                removed.insert(id.value);
                continue;
            }
            if (factor == UInt128{}) {
                make_integer_constant(result, {});
                rewritten.push_back(id);
                continue;
            }
            if (factor == mask_to(bit_not(UInt128{}), bits)) {
                result.kind = ValueKind::Unary;
                result.unary = UnaryOperation::Negate;
                result.operands = {whole.base};
                rewritten.push_back(id);
                continue;
            }
            const bool lone = bit_and(factor, subtract(factor, UInt128{1})) == UInt128{};
            ManagedValue literal;
            literal.id = {static_cast<std::uint32_t>(function.values.size())};
            literal.kind = ValueKind::ConstantInteger;
            literal.type = type;
            literal.location = result.location;
            literal.inline_site = result.inline_site;
            const auto amount = lone ? UInt128{count_trailing_zeros(factor, bits)} : factor;
            literal.integer = amount.low;
            literal.integer_high = amount.high;
            result.kind = ValueKind::Binary;
            result.binary = lone ? B::ShiftLeft : B::Multiply;
            result.operands = {whole.base, literal.id};
            rewritten.push_back(literal.id);
            rewritten.push_back(id);
            function.values.push_back(std::move(literal));
        }
        block.values = std::move(rewritten);
    }
    remove_replaced_values(function, removed);
    return changed;
}

bool reduce_constant_multiplications(ManagedFunction& function,
                                     const hir::Module& hir_module,
                                     const Subtarget& subtarget,
                                     const CompilerOptions& options,
                                     std::span<const CanonicalLoop> loops,
                                     const UseLists& uses) {
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    const auto operation_budget = multiply_operation_budget(options);
    const auto& model = subtarget.target().cost_model;
    const bool joint = model.long_product && model.long_product(subtarget);
    std::unordered_set<std::uint32_t> carried;
    if (speed) {
        for (const auto& loop : loops) {
            for (const auto phi_id : function.blocks[loop.header.value].values) {
                const auto& phi = function.values[phi_id.value];
                if (phi.kind != ValueKind::Phi) continue;
                for (const auto& incoming : phi.incoming) {
                    if (!loop.blocks.contains(incoming.predecessor.value)) {
                        continue;
                    }
                    const auto path = recurrence_path_values(
                        function, loop, phi_id, incoming.value, uses);
                    carried.insert(path.begin(), path.end());
                }
            }
        }
    }
    if (operation_budget == 0 && carried.empty()) return false;

    bool changed = false;
    std::unordered_set<std::uint32_t> removed;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        // For size, require two products in this block to share setup.
        // A constant used by just one switch arm can otherwise require a
        // new live register and save/restore for a single fused word.
        std::map<std::pair<unsigned, std::uint64_t>, unsigned> factors;
        if (!speed && subtarget.target().cost_model.multiply_add) {
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.kind != ValueKind::Binary || value.binary != BinaryOperation::Multiply) continue;
                for (const auto op : value.operands) {
                    const auto& literal = function.values[op.value];
                    if (literal.kind == ValueKind::ConstantInteger && literal.integer_high == 0)
                        ++factors[{type_bits(hir_module, value.type), literal.integer}];
                }
            }
        }
        const auto append = [&](ManagedValue value) {
            value.id = {
                static_cast<std::uint32_t>(function.values.size())};
            const auto id = value.id;
            function.values.push_back(std::move(value));
            rewritten.push_back(id);
            return id;
        };

        for (const auto id : block.values) {
            const auto source = function.values[id.value];
            const auto domain =
                source.kind == ValueKind::Binary &&
                        source.binary == BinaryOperation::Multiply &&
                        source.operands.size() == 2
                    ? modular_multiply_type(hir_module, source.type)
                    : std::nullopt;
            if (!domain || (operation_budget == 0 &&
                            !carried.contains(id.value))) {
                rewritten.push_back(id);
                continue;
            }
            const auto bits = type_bits(hir_module, source.type);
            if (bits == 0 || bits > 64) {
                rewritten.push_back(id);
                continue;
            }
            const auto left = source.operands[0];
            const auto right = source.operands[1];
            const auto left_constant = folded_integer_constant(
                function, hir_module, left);
            const auto right_constant = folded_integer_constant(
                function, hir_module, right);
            if (left_constant.has_value() == right_constant.has_value()) {
                rewritten.push_back(id);
                continue;
            }
            const auto literal = left_constant ? left : right;
            const auto variable = left_constant ? right : left;
            const auto constant = left_constant ? *left_constant
                                                : *right_constant;
            if (constant.high != 0) {
                rewritten.push_back(id);
                continue;
            }
            const auto mask = bits == 64
                ? std::numeric_limits<std::uint64_t>::max()
                : (std::uint64_t{1} << bits) - 1U;
            const auto multiplier = constant.low & mask;
            if (multiplier == 0) {
                replace_value_uses(function, id, literal);
                removed.insert(id.value);
                changed = true;
                continue;
            }
            if (multiplier == 1) {
                replace_value_uses(function, id, variable);
                removed.insert(id.value);
                changed = true;
                continue;
            }
            if (multiplier == mask) {
                auto& replacement = function.values[id.value];
                replacement.kind = ValueKind::Unary;
                replacement.unary = UnaryOperation::Negate;
                replacement.operands = {variable};
                replacement.incoming.clear();
                rewritten.push_back(id);
                changed = true;
                continue;
            }

            const auto expansion = plan_constant_multiplication(
                subtarget, options, bits,
                !unsigned_integer_type(hir_module, source.type), multiplier,
                speed && carried.contains(id.value));
            // The instruction that forms the upper word of this product
            // gives the lower one too.
            if (expansion && joint && std::ranges::any_of(uses.uses(variable), [&](const auto& use) {
                    if (!use.user || use.block != block.id) return false;
                    const auto& other = function.values[use.user->value];
                    return other.kind == ValueKind::Binary && use.index < 2 &&
                           (other.binary == BinaryOperation::UnsignedMultiplyHigh ||
                            other.binary == BinaryOperation::SignedMultiplyHigh) &&
                           type_bits(hir_module, other.type) == bits &&
                           folded_integer_constant(function, hir_module, other.operands[1 - use.index]) == constant;
                })) {
                rewritten.push_back(id);
                continue;
            }
            // A loop can reuse the multiplier in a register. MADD or MSUB
            // replaces the product and its only consuming addition/subtraction.
            const auto& users = uses.uses(id);
            std::optional<InstructionCostId> fused;
            if (users.size() == 1 && users.front().user && users.front().block == block.id &&
                users.front().kind == UseKind::Operand) {
                const auto& user = function.values[users.front().user->value];
                if (user.kind == ValueKind::Binary && user.binary == BinaryOperation::Add)
                    fused = subtarget.target().cost_model.multiply_add;
                if (user.kind == ValueKind::Binary && user.binary == BinaryOperation::Subtract && users.front().index == 1)
                    fused = subtarget.target().cost_model.multiply_subtract;
            }
            const bool compact = !speed && fused && fused == subtarget.target().cost_model.multiply_add &&
                factors[{bits, multiplier}] >= 2 &&
                subtarget.integer_constant_materialization_cost({bits, multiplier, 0, false}) == 1;
            if (expansion && (speed || compact) && options.machine_combine && fused &&
                subtarget.has_instruction(*fused) && (bits == 32 || bits == 64) &&
                expansion->digits.size() >= 2 &&
                subtarget.instruction_cost(*fused).issue < expansion->digits.size() + 1 &&
                std::any_of(loops.begin(), loops.end(), [&](const CanonicalLoop& loop) {
                    return loop.blocks.contains(block.id.value);
                })) {
                rewritten.push_back(id);
                continue;
            }
            if (!expansion) {
                rewritten.push_back(id);
                continue;
            }

            // A single shift by a positive multiplier has the signed
            // product's exact domain. Preserve that proof for address uses.
            if (speed && options.ivopts && !options.wrapv && bits == 32 &&
                hir_module.address_bits > bits && subtarget.target().cost_model.indexed_address &&
                std::has_single_bit(multiplier) && multiplier < (1U << 31) &&
                signed_type(hir_module, source.type) &&
                function.values[variable.value].kind == ValueKind::Phi &&
                std::ranges::any_of(users, [&](const ValueUse& use) {
                    return use.user && function.values[use.user->value].kind == ValueKind::Cast &&
                           function.values[use.user->value].cast == CastOperation::SignExtend;
                })) {
                auto& product = function.values[id.value];
                product.binary = BinaryOperation::ShiftLeft;
                ManagedValue amount;
                amount.type = source.type;
                amount.location = source.location;
                amount.location.moved = source.location.moved;
                amount.integer = static_cast<unsigned>(std::countr_zero(multiplier));
                const auto count = append(std::move(amount));
                function.values[id.value].operands = {variable, count};
                rewritten.push_back(id);
                changed = true;
                continue;
            }

            // Operations are in the unsigned domain type; the last one, or
            // a reinterpretation of it, takes over the multiplication's
            // identity.
            const bool reinterpreted = *domain != source.type;
            const auto emit = [&](ManagedValue value, bool last) {
                value.location = source.location;
                value.inline_site = source.inline_site;
                // Expanding a hoisted multiplication into shifts and
                // additions does not put them back in the loop.
                value.location.moved = source.location.moved;
                if (!last || reinterpreted) {
                    value.type = *domain;
                    return append(std::move(value));
                }
                auto& replacement = function.values[id.value];
                replacement.kind = value.kind;
                replacement.binary = value.binary;
                replacement.unary = value.unary;
                replacement.operands = std::move(value.operands);
                replacement.incoming.clear();
                return id;
            };
            auto operand = variable;
            if (reinterpreted) {
                ManagedValue value;
                value.kind = ValueKind::Cast;
                value.cast = CastOperation::Reinterpret;
                value.operands = {variable};
                operand = emit(std::move(value), false);
            }
            const auto combined = emit_multiply_expansion(
                *expansion, operand, emit, [&](unsigned shift) {
                    ManagedValue amount;
                    amount.location = source.location;
                    amount.inline_site = source.inline_site;
                    amount.location.moved = source.location.moved;
                    amount.type = *domain;
                    amount.kind = ValueKind::ConstantInteger;
                    amount.integer = shift;
                    return append(std::move(amount));
                });
            if (reinterpreted) {
                auto& replacement = function.values[id.value];
                replacement.kind = ValueKind::Cast;
                replacement.cast = CastOperation::Reinterpret;
                replacement.operands = {combined};
                replacement.incoming.clear();
            }
            rewritten.push_back(id);
            changed = true;
        }
        block.values = std::move(rewritten);
    }
    remove_replaced_values(function, removed);
    return changed;
}

namespace {

// Division and remainder by an integer constant through a fixed-point
// reciprocal: Granlund and Montgomery, "Division by Invariant Integers using
// Multiplication" (PLDI 1994), with GCC's choice of the smallest multiplier.
unsigned bit_width(UInt128 value) {
    return value.high != 0
        ? 64U + static_cast<unsigned>(std::bit_width(value.high))
        : static_cast<unsigned>(std::bit_width(value.low));
}

unsigned trailing_zeros(UInt128 value) {
    return value.low != 0
        ? static_cast<unsigned>(std::countr_zero(value.low))
        : 64U + static_cast<unsigned>(std::countr_zero(value.high));
}

} // namespace

bool power_of_two(UInt128 value) {
    return bit_width(value) == trailing_zeros(value) + 1U;
}

namespace {

struct Reciprocal {
    UInt128 multiplier;
    unsigned shift{};
};

// The multiplier m < 2^(bits + 1) and the shift s with
// floor(x / divisor) == floor(m * x / 2^(bits + s)) for 0 <= x < 2^precision.
// Requires 1 < divisor < 2^bits, 0 < precision <= bits, and
// bits + ceil(log2(divisor)) < 128.
Reciprocal choose_reciprocal(UInt128 divisor, unsigned bits,
                             unsigned precision) {
    const auto log = bit_width(subtract(divisor, UInt128{1}));
    const auto scale = shift_left(UInt128{1}, bits + log);
    auto low = divide(scale, divisor).first;
    auto high = divide(add(scale, shift_left(UInt128{1},
                                              bits + log - precision)),
                       divisor).first;
    auto shift = log;
    for (; shift > 0; --shift) {
        const auto next_low = shift_right(low, 1);
        const auto next_high = shift_right(high, 1);
        if (!(next_low < next_high)) break;
        low = next_low;
        high = next_high;
    }
    return {high, shift};
}

} // namespace

std::optional<LaneReciprocal> lane_reciprocal(std::uint64_t divisor, unsigned bits) {
    if (divisor <= 1 || bits > 32) return {};
    const auto r = choose_reciprocal(UInt128{divisor}, bits, bits);
    if (bit_width(r.multiplier) > bits) return {};
    return LaneReciprocal{r.multiplier.low, r.shift};
}

namespace {

struct ConstantDivision {
    ValueId dividend;
    // The divisor's bit pattern at the operation width.
    UInt128 divisor;
    unsigned bits{};
    // The dividend is below 2^precision; less than `bits` proves it
    // nonnegative.
    unsigned precision{};
    bool is_signed{};
    // The target selects these multiply-high operations at this width.
    bool unsigned_multiply_high{};
    bool signed_multiply_high{};
};

// Builds a replacement sequence before a division, or only counts its
// operations and materialized constants when it has no function.
class DivisionSequence {
public:
    DivisionSequence(ManagedFunction* function, std::vector<ValueId>* values,
                     const ManagedValue& division, unsigned bits,
                     hir::TypeId boolean, const Subtarget& subtarget,
                     bool is_signed)
        : function_(function), values_(values),
          location_(division.location), type_(division.type), bits_(bits),
          boolean_(boolean), subtarget_(subtarget), is_signed_(is_signed) {}

    unsigned multiplies{};
    unsigned operations{};
    unsigned constant_cost{};

    // Shift amounts and other small literals are instruction immediates on
    // every target and are not priced.
    ValueId constant(UInt128 value, bool materialized = true) {
        value = mask_to(value, bits_);
        if (materialized) {
            constant_cost += subtarget_.integer_constant_materialization_cost(
                {bits_, value.low, value.high, is_signed_});
        }
        ManagedValue result;
        result.kind = ValueKind::ConstantInteger;
        result.integer = value.low;
        result.integer_high = value.high;
        return append(std::move(result), type_);
    }

    ValueId binary(BinaryOperation operation, ValueId left, ValueId right) {
        if (operation == BinaryOperation::Multiply ||
            operation == BinaryOperation::UnsignedMultiplyHigh ||
            operation == BinaryOperation::SignedMultiplyHigh) {
            ++multiplies;
        } else {
            ++operations;
        }
        ManagedValue result;
        result.kind = ValueKind::Binary;
        result.binary = operation;
        result.operands = {left, right};
        return append(std::move(result), operation >= BinaryOperation::Equal
                                             ? boolean_
                                             : type_);
    }

    ValueId shift(BinaryOperation operation, ValueId value, unsigned amount) {
        if (amount == 0) return value;
        return binary(operation, value, constant(amount, false));
    }

    ValueId negate(ValueId value) {
        ++operations;
        ManagedValue result;
        result.kind = ValueKind::Unary;
        result.unary = UnaryOperation::Negate;
        result.operands = {value};
        return append(std::move(result), type_);
    }

    ValueId widen(ValueId truth) {
        ++operations;
        ManagedValue result;
        result.kind = ValueKind::Cast;
        result.cast = CastOperation::ZeroExtend;
        result.operands = {truth};
        return append(std::move(result), type_);
    }

private:
    ValueId append(ManagedValue value, hir::TypeId type) {
        if (!function_) return {};
        const ValueId id{static_cast<std::uint32_t>(function_->values.size())};
        value.id = id;
        value.location = location_;
        value.type = type;
        function_->values.push_back(std::move(value));
        values_->push_back(id);
        return id;
    }

    ManagedFunction* function_;
    std::vector<ValueId>* values_;
    SourceLocation location_;
    hir::TypeId type_;
    unsigned bits_;
    hir::TypeId boolean_;
    const Subtarget& subtarget_;
    bool is_signed_;
};

// floor(dividend / magnitude) for a nonnegative dividend.
std::optional<ValueId> unsigned_quotient(DivisionSequence& sequence,
                                         const ConstantDivision& division,
                                         UInt128 magnitude) {
    const auto x = division.dividend;
    const auto bits = division.bits;
    const auto precision = division.precision;
    if (magnitude == UInt128{1}) return x;
    if (bit_width(magnitude) > precision) {
        return sequence.constant({}, false);
    }
    if (power_of_two(magnitude)) {
        return sequence.shift(BinaryOperation::ShiftRightLogical, x,
                              trailing_zeros(magnitude));
    }
    if (bit_width(magnitude) == bits) {
        // Above 2^(bits-1) the quotient is zero or one.
        return sequence.widen(sequence.binary(
            BinaryOperation::UnsignedGreaterEqual, x,
            sequence.constant(magnitude)));
    }
    const auto log = bit_width(subtract(magnitude, UInt128{1}));
    if (precision < bits && precision + log < 128) {
        // A narrow dividend admits an ordinary multiply whose full product
        // still fits the operation width.
        const auto reciprocal = choose_reciprocal(magnitude, precision,
                                                  precision);
        if (bit_width(reciprocal.multiplier) + precision <= bits &&
            precision + reciprocal.shift < bits) {
            return sequence.shift(
                BinaryOperation::ShiftRightLogical,
                sequence.binary(BinaryOperation::Multiply, x,
                                sequence.constant(reciprocal.multiplier)),
                precision + reciprocal.shift);
        }
    }
    if (!division.unsigned_multiply_high || bits + log >= 128) {
        return std::nullopt;
    }
    auto reciprocal = choose_reciprocal(magnitude, bits, precision);
    if (bit_width(reciprocal.multiplier) <= bits) {
        return sequence.shift(
            BinaryOperation::ShiftRightLogical,
            sequence.binary(BinaryOperation::UnsignedMultiplyHigh, x,
                            sequence.constant(reciprocal.multiplier)),
            reciprocal.shift);
    }
    if (const auto zeros = trailing_zeros(magnitude); zeros != 0) {
        // Dividing out the even factor first leaves a narrower dividend
        // whose multiplier fits the operation width.
        reciprocal = choose_reciprocal(shift_right(magnitude, zeros), bits,
                                       precision - zeros);
        if (bit_width(reciprocal.multiplier) > bits) return std::nullopt;
        const auto shifted = sequence.shift(
            BinaryOperation::ShiftRightLogical, x, zeros);
        return sequence.shift(
            BinaryOperation::ShiftRightLogical,
            sequence.binary(BinaryOperation::UnsignedMultiplyHigh, shifted,
                            sequence.constant(reciprocal.multiplier)),
            reciprocal.shift);
    }
    if (reciprocal.shift == 0) return std::nullopt;
    // The multiplier needs bits + 1 bits: add its implicit top bit back as
    // the dividend through an overflow-free average.
    const auto high = sequence.binary(
        BinaryOperation::UnsignedMultiplyHigh, x,
        sequence.constant(reciprocal.multiplier));
    const auto half = sequence.shift(
        BinaryOperation::ShiftRightLogical,
        sequence.binary(BinaryOperation::Subtract, x, high), 1);
    return sequence.shift(BinaryOperation::ShiftRightLogical,
                          sequence.binary(BinaryOperation::Add, half, high),
                          reciprocal.shift - 1);
}

std::optional<ValueId> unsigned_remainder(DivisionSequence& sequence,
                                          const ConstantDivision& division,
                                          UInt128 magnitude) {
    const auto x = division.dividend;
    const auto bits = division.bits;
    if (magnitude == UInt128{1}) return sequence.constant({}, false);
    if (bit_width(magnitude) > division.precision) return x;
    if (power_of_two(magnitude)) {
        return sequence.binary(
            BinaryOperation::BitAnd, x,
            sequence.constant(subtract(magnitude, UInt128{1})));
    }
    if (bit_width(magnitude) == bits) {
        const auto divisor = sequence.constant(magnitude);
        const auto quotient = sequence.widen(sequence.binary(
            BinaryOperation::UnsignedGreaterEqual, x, divisor));
        return sequence.binary(
            BinaryOperation::Subtract, x,
            sequence.binary(BinaryOperation::BitAnd,
                            sequence.negate(quotient), divisor));
    }
    const auto quotient = unsigned_quotient(sequence, division, magnitude);
    if (!quotient) return std::nullopt;
    return sequence.binary(
        BinaryOperation::Subtract, x,
        sequence.binary(BinaryOperation::Multiply, *quotient,
                        sequence.constant(magnitude)));
}

// 2^power - 1 for a negative dividend and zero otherwise, so that the
// arithmetic shift by `power` rounds toward zero.
ValueId rounding_bias(DivisionSequence& sequence, ValueId x, unsigned bits,
                      unsigned power) {
    if (power == 1) {
        return sequence.shift(BinaryOperation::ShiftRightLogical, x,
                              bits - 1);
    }
    return sequence.shift(
        BinaryOperation::ShiftRightLogical,
        sequence.shift(BinaryOperation::ShiftRightArithmetic, x, bits - 1),
        bits - power);
}

UInt128 signed_magnitude(const ConstantDivision& division) {
    return bit(division.divisor, division.bits - 1)
        ? mask_to(negate(division.divisor), division.bits)
        : division.divisor;
}

std::optional<ValueId> signed_quotient(DivisionSequence& sequence,
                                       const ConstantDivision& division) {
    const auto x = division.dividend;
    const auto bits = division.bits;
    const bool negative = bit(division.divisor, bits - 1);
    const auto magnitude = signed_magnitude(division);
    if (division.precision < bits) {
        const auto quotient = unsigned_quotient(sequence, division, magnitude);
        if (!quotient || !negative) return quotient;
        return sequence.negate(*quotient);
    }
    if (magnitude == UInt128{1}) return negative ? sequence.negate(x) : x;
    if (power_of_two(magnitude)) {
        const auto power = trailing_zeros(magnitude);
        if (power + 1 == bits) {
            // Only the most negative value itself has a nonzero quotient.
            return sequence.widen(sequence.binary(
                BinaryOperation::Equal, x,
                sequence.constant(division.divisor)));
        }
        const auto quotient = sequence.shift(
            BinaryOperation::ShiftRightArithmetic,
            sequence.binary(BinaryOperation::Add, x,
                            rounding_bias(sequence, x, bits, power)),
            power);
        return negative ? sequence.negate(quotient) : quotient;
    }
    if (!division.signed_multiply_high || bits > 64) return std::nullopt;
    const auto reciprocal = choose_reciprocal(magnitude, bits, bits - 1);
    if (bit_width(reciprocal.multiplier) > bits) return std::nullopt;
    auto product = sequence.binary(
        BinaryOperation::SignedMultiplyHigh, x,
        sequence.constant(reciprocal.multiplier));
    // A multiplier with its top bit set reads as m - 2^bits.
    if (bit(reciprocal.multiplier, bits - 1)) {
        product = sequence.binary(BinaryOperation::Add, product, x);
    }
    const auto shifted = sequence.shift(BinaryOperation::ShiftRightArithmetic,
                                        product, reciprocal.shift);
    const auto sign = sequence.shift(BinaryOperation::ShiftRightArithmetic,
                                     x, bits - 1);
    return negative
        ? sequence.binary(BinaryOperation::Subtract, sign, shifted)
        : sequence.binary(BinaryOperation::Subtract, shifted, sign);
}

std::optional<ValueId> signed_remainder(DivisionSequence& sequence,
                                        const ConstantDivision& division) {
    const auto x = division.dividend;
    const auto bits = division.bits;
    const auto magnitude = signed_magnitude(division);
    // The remainder takes the dividend's sign, so only |divisor| matters.
    if (division.precision < bits) {
        return unsigned_remainder(sequence, division, magnitude);
    }
    if (magnitude == UInt128{1}) return sequence.constant({}, false);
    if (power_of_two(magnitude)) {
        const auto power = trailing_zeros(magnitude);
        if (power + 1 == bits) {
            const auto quotient = sequence.widen(sequence.binary(
                BinaryOperation::Equal, x,
                sequence.constant(division.divisor)));
            return sequence.binary(
                BinaryOperation::BitAnd, x,
                sequence.binary(BinaryOperation::Subtract, quotient,
                                sequence.constant(UInt128{1}, false)));
        }
        const auto rounded = sequence.binary(
            BinaryOperation::Add, x, rounding_bias(sequence, x, bits, power));
        return sequence.binary(
            BinaryOperation::Subtract, x,
            sequence.binary(BinaryOperation::BitAnd, rounded,
                            sequence.constant(negate(magnitude))));
    }
    const auto quotient = signed_quotient(sequence, division);
    if (!quotient) return std::nullopt;
    return sequence.binary(
        BinaryOperation::Subtract, x,
        sequence.binary(BinaryOperation::Multiply, *quotient,
                        sequence.constant(division.divisor)));
}

// An upper bound on the significant bits of an integer value: a zero
// extension, a constant mask, or a constant logical right shift clears the
// high bits.
unsigned significant_bits(const ManagedFunction& function,
                          const hir::Module& hir_module, ValueId id,
                          unsigned bits) {
    const auto& value = function.values[id.value];
    if (value.kind == ValueKind::Cast &&
        value.cast == CastOperation::ZeroExtend &&
        value.operands.size() == 1) {
        const auto source = type_bits(
            hir_module, function.values[value.operands.front().value].type);
        if (source != 0) return std::min(source, bits);
    }
    if (value.kind != ValueKind::Binary || value.operands.size() != 2) {
        return bits;
    }
    if (value.binary == BinaryOperation::BitAnd) {
        for (const auto operand : value.operands) {
            if (const auto mask =
                    folded_integer_constant(function, hir_module, operand)) {
                return std::min(bits, bit_width(mask_to(*mask, bits)));
            }
        }
    }
    if (value.binary == BinaryOperation::ShiftRightLogical) {
        const auto amount = folded_integer_constant(function, hir_module,
                                                    value.operands[1]);
        if (amount && amount->high == 0 && amount->low < bits) {
            return bits - static_cast<unsigned>(amount->low);
        }
    }
    return bits;
}

} // namespace

// Write |d| = odd * 2^s. The matching x are c + q * |d| for a
// contiguous interval [-below, above] of quotients. Multiply by the
// inverse of odd modulo 2^bits, then translate the first match to zero.
// Rotating right by s puts any nonzero low bits above the largest
// possible index. All arithmetic here and in the test is unsigned.
bool fold_divisibility(ManagedFunction& function, const hir::Module& module,
                       const Subtarget& subtarget, const CompilerOptions& options,
                       const UseLists& uses, const ManagedValue& compare,
                       ValueId remainder, std::uint64_t divisor, unsigned bits,
                       std::uint64_t expected, std::vector<ValueId>& inserted) {
    using B = BinaryOperation;
    auto source = function.values[remainder.value];
    const bool sign = source.binary == B::SignedRemainder;
    const auto top = std::uint64_t{1} << (bits - 1);
    const auto mask = top + (top - 1);
    const auto d = sign && (divisor & top) ? -divisor & mask : divisor;
    const bool negative = sign && (expected & top);
    const auto c = negative ? -expected & mask : expected;
    const bool equal = compare.binary == B::Equal;
    if (c >= d) {
        make_integer_constant(function.values[compare.id.value], UInt128{!equal});
        return true;
    }
    if (std::has_single_bit(d)) return false;
    const auto type = modular_multiply_type(module, source.type);
    if (!type) return false;
    const auto x = source.operands[0];
    // Keep the shared reciprocal when a quotient also needs it.
    for (const auto& use : uses.uses(x)) {
        if (!use.user) continue;
        const auto& other = function.values[use.user->value];
        if (other.kind == ValueKind::Binary &&
            other.binary == (sign ? B::SignedDivide : B::UnsignedDivide) &&
            other.operands[0] == x &&
            folded_integer_constant(function, module, other.operands[1]) == UInt128{divisor})
            return false;
    }
    const auto shift = static_cast<unsigned>(std::countr_zero(d));
    const auto inverse = odd_inverse(d >> shift) & mask;
    const auto below = sign && (negative || !c) ? (top - c) / d : 0;
    const auto above = negative ? 0 : ((sign ? top - 1 : mask) - c) / d;
    const auto bias = ((below << shift) - expected * inverse) & mask;
    const auto limit = below + above;

    // The final comparison replaces the equality. Charge the low product,
    // optional offset and rotate against both remainder implementations.
    using O = CostedIntegerOperation;
    const auto mul = subtarget.integer_operation_cost(O::Multiply, {bits, false, inverse, true});
    if (!mul) return false;
    const auto rotate = shift ? subtarget.bit_operation_cost(CostedBitOperation::RotateRight, bits) : 0U;
    if (!rotate) return false;
    const auto materialize = [&](std::uint64_t value) {
        return subtarget.integer_constant_materialization_cost({bits, value, 0, false});
    };
    const auto weight = 100U - std::min(options.risc_cisc_balance, 100U);
    const auto price = (*mul + *rotate + (bias != 0)) * 100U +
        (materialize(inverse) + (bias ? materialize(bias) : 0) + materialize(limit)) * weight;
    const IntegerOperationCostQuery query{bits, sign};
    if (const auto divide = subtarget.integer_operation_cost(O::Divide, {bits, sign, {}, true});
        divide && price >= *divide * 100U + materialize(divisor) * weight) return false;
    const auto high = subtarget.integer_operation_cost(O::MultiplyHigh, query);
    const ConstantDivision division{x, UInt128{divisor}, bits,
        significant_bits(function, module, x, bits), sign,
        subtarget.integer_operation_cost(O::MultiplyHigh, {bits, false}).has_value(),
        sign && high.has_value()};
    DivisionSequence estimate(nullptr, nullptr, source, bits, compare.type, subtarget, sign);
    const auto result = sign ? signed_remainder(estimate, division)
                             : unsigned_remainder(estimate, division, division.divisor);
    if (result) {
        unsigned cost = estimate.operations;
        if (estimate.multiplies) {
            // Only the last product (q * d) is a low multiply. It may
            // turn into shifts and adds, losing its constant load too.
            const auto factor = division.precision < bits ? d : divisor;
            const auto expansion = options.tree_slsr
                ? plan_constant_multiplication(subtarget, options, bits, sign, factor, false)
                : std::nullopt;
            if (expansion) {
                cost += expansion->operations;
                estimate.constant_cost -= subtarget.integer_constant_materialization_cost(
                    {bits, factor, 0, sign});
            } else {
                cost += subtarget.integer_operation_cost(
                    O::Multiply, {bits, sign, factor, true}).value_or(*mul);
            }
            cost += (estimate.multiplies - 1) * high.value_or(0);
        }
        if (price >= cost * 100U + estimate.constant_cost * weight) return false;
    }

    auto input = x;
    if (function.values[x.value].type != *type) {
        auto cast = make_cast(function, module, *type, CastOperation::Reinterpret, x);
        cast.id = {static_cast<std::uint32_t>(function.values.size())};
        cast.location = compare.location;
        cast.inline_site = compare.inline_site;
        input = cast.id;
        inserted.push_back(input);
        function.values.push_back(std::move(cast));
    }
    source.type = *type;
    DivisionSequence sequence(&function, &inserted, source, bits, compare.type, subtarget, false);
    auto index = sequence.binary(B::Multiply, input, sequence.constant(inverse));
    if (bias) index = sequence.binary(B::Add, index, sequence.constant(bias));
    index = sequence.shift(B::RotateRight, index, shift);
    const auto bound = sequence.constant(limit);
    auto& rewritten = function.values[compare.id.value];
    rewritten.binary = equal ? B::UnsignedLessEqual : B::UnsignedGreater;
    rewritten.operands = {index, bound};
    return true;
}

namespace {

// At size, compare with the static footprint of an inline division loop
// where the target supplies one. At speed compare the target's latencies,
// charging materialized constants by the RISC weight of the cost blend.
bool profitable_division_sequence(const DivisionSequence& sequence,
                                  const ConstantDivision& division,
                                  const Subtarget& subtarget,
                                  const CompilerOptions& options) {
    if (options.optimize_for == OptimizationGoal::Size ||
        options.optimize_for == OptimizationGoal::MinimumSize) {
        if (sequence.multiplies == 0 && sequence.operations <= 1) return true;
        const IntegerOperationCostQuery query{division.bits, division.is_signed};
        if (division.bits != subtarget.selected_integer_bits() ||
            subtarget.integer_operation_cost(CostedIntegerOperation::Divide,
                                             {division.bits, division.is_signed, {}, true})) return false;
        const auto size = subtarget.integer_operation_instructions(CostedIntegerOperation::Divide, query);
        const auto product = subtarget.integer_operation_instructions(CostedIntegerOperation::MultiplyHigh, query);
        return size && product &&
               sequence.multiplies * *product + sequence.operations + sequence.constant_cost <= *size;
    }
    const IntegerOperationCostQuery query{division.bits, division.is_signed};
    // A width without a divide instruction is a software loop.
    const auto divide = subtarget.integer_operation_cost(
        CostedIntegerOperation::Divide, {division.bits, division.is_signed, {}, true});
    if (!divide) return true;
    const auto multiply = subtarget.integer_operation_cost(
        CostedIntegerOperation::MultiplyHigh, query);
    if (sequence.multiplies != 0 && !multiply) return false;
    const auto risc_weight = 100U - std::min(options.risc_cisc_balance, 100U);
    const auto replacement =
        (sequence.multiplies * multiply.value_or(0) + sequence.operations) *
            100U +
        sequence.constant_cost * risc_weight;
    const auto original =
        *divide * 100U +
        subtarget.integer_constant_materialization_cost(
            {division.bits, division.divisor.low, division.divisor.high,
             division.is_signed}) *
            risc_weight;
    return replacement < original;
}

} // namespace

bool reduce_constant_divisions(ManagedFunction& function,
                               const hir::Module& hir_module,
                               const Subtarget& subtarget,
                               const CompilerOptions& options,
                               unsigned minimum_bits) {
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    if (!boolean) return false;
    bool changed = false;
    std::unordered_set<std::uint32_t> removed;
    ValueReplacements replacements;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto& candidate = function.values[id.value];
            const bool quotient =
                candidate.binary == BinaryOperation::SignedDivide ||
                candidate.binary == BinaryOperation::UnsignedDivide;
            const bool is_signed =
                candidate.binary == BinaryOperation::SignedDivide ||
                candidate.binary == BinaryOperation::SignedRemainder;
            const auto bits = type_bits(hir_module, candidate.type);
            if (candidate.kind != ValueKind::Binary ||
                candidate.operands.size() != 2 ||
                (!quotient &&
                 candidate.binary != BinaryOperation::SignedRemainder &&
                 candidate.binary != BinaryOperation::UnsignedRemainder) ||
                !integer_type(hir_module, candidate.type) || bits < minimum_bits ||
                type_bits(hir_module,
                          function.values[candidate.operands[0].value]
                              .type) != bits) {
                rewritten.push_back(id);
                continue;
            }
            const auto divisor = folded_integer_constant(
                function, hir_module, candidate.operands[1]);
            if (!divisor || mask_to(*divisor, bits) == UInt128{}) {
                rewritten.push_back(id);
                continue;
            }
            // Appending the sequence below invalidates `candidate`.
            const auto source = candidate;
            const ConstantDivision division{
                source.operands[0], mask_to(*divisor, bits), bits,
                significant_bits(function, hir_module, source.operands[0],
                                 bits),
                is_signed,
                subtarget
                    .integer_operation_cost(CostedIntegerOperation::MultiplyHigh,
                                            {bits, false})
                    .has_value(),
                subtarget
                    .integer_operation_cost(CostedIntegerOperation::MultiplyHigh,
                                            {bits, true})
                    .has_value()};
            const auto build = [&](DivisionSequence& sequence) {
                if (is_signed) {
                    return quotient ? signed_quotient(sequence, division)
                                    : signed_remainder(sequence, division);
                }
                return quotient
                    ? unsigned_quotient(sequence, division, division.divisor)
                    : unsigned_remainder(sequence, division, division.divisor);
            };
            DivisionSequence estimate(nullptr, nullptr, source, bits,
                                      *boolean, subtarget, is_signed);
            if (!build(estimate) ||
                !profitable_division_sequence(estimate, division, subtarget,
                                              options)) {
                rewritten.push_back(id);
                continue;
            }
            const auto first = function.values.size();
            DivisionSequence sequence(&function, &rewritten, source, bits,
                                      *boolean, subtarget, is_signed);
            const auto result = *build(sequence);
            if (result.value >= first &&
                result.value + 1 == function.values.size()) {
                // The last new operation takes over the division's identity.
                auto final_value = std::move(function.values.back());
                function.values.pop_back();
                rewritten.pop_back();
                final_value.id = id;
                function.values[id.value] = std::move(final_value);
                rewritten.push_back(id);
            } else {
                replacements.add(id, result);
                removed.insert(id.value);
            }
            changed = true;
        }
        block.values = std::move(rewritten);
    }
    replacements.apply(function);
    remove_replaced_values(function, removed);
    return changed;
}

} // namespace cross::mir
