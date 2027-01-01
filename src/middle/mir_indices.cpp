// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_indices.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_mul_div.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

std::optional<BinaryOperation> negated_integer_comparison(
    BinaryOperation operation);

// The exclusive unsigned bound of integer VALUE wherever BLOCK runs, from
// a mask and from the unsigned comparisons of branches whose taken edge
// dominates BLOCK; zero extensions keep the bound.
std::optional<UInt128> unsigned_bound_in_block(
    const ManagedFunction& function, const hir::Module& hir_module,
    const DominatorTree& dominance, BlockId block, ValueId value,
    bool use_operand_width) {
    // Zero extensions and reinterpretations between integers of one width
    // keep the unsigned value.
    const auto same_width_integers = [&](hir::TypeId left, hir::TypeId right) {
        return integer_type(hir_module, left) &&
               integer_type(hir_module, right) &&
               type_bits(hir_module, left) == type_bits(hir_module, right);
    };
    const auto unextended = [&](ValueId id) {
        while (function.values[id.value].kind == ValueKind::Cast &&
               function.values[id.value].operands.size() == 1 &&
               (function.values[id.value].cast == CastOperation::ZeroExtend ||
                (function.values[id.value].cast ==
                     CastOperation::Reinterpret &&
                 same_width_integers(
                     function.values[function.values[id.value].operands[0].value]
                         .type,
                     function.values[id.value].type)))) {
            id = function.values[id.value].operands[0];
        }
        return id;
    };
    const auto constant = [&](ValueId id) -> std::optional<UInt128> {
        const auto& candidate = function.values[id.value];
        if (candidate.kind != ValueKind::ConstantInteger) return std::nullopt;
        return UInt128{candidate.integer, candidate.integer_high};
    };
    const auto index = unextended(value);
    std::optional<UInt128> bound;
    const auto tighten = [&](UInt128 limit) {
        if (!bound || limit < *bound) bound = limit;
    };
    if (function.private_call_ranges) {
        const auto range = unsigned_bounds_on_entry(function, hir_module, dominance, block, index);
        if (range && range->second != ~std::uint64_t{0})
            tighten(UInt128{range->second + 1U, 0});
    }
    const auto& definition = function.values[index.value];
    if (definition.kind == ValueKind::Binary &&
        definition.binary == BinaryOperation::BitAnd &&
        definition.operands.size() == 2) {
        for (const auto operand : definition.operands) {
            if (const auto mask = constant(operand);
                mask && mask->high == 0 && mask->low != ~std::uint64_t{0}) {
                tighten(UInt128{mask->low + 1U, 0});
            }
        }
    }
    for (const auto& branch : function.blocks) {
        const auto& terminator = branch.terminator;
        if (terminator.kind != TerminatorKind::ConditionalBranch ||
            !terminator.value || terminator.successors.size() != 2 ||
            terminator.successors[0] == terminator.successors[1]) {
            continue;
        }
        const auto& comparison = function.values[terminator.value->value];
        if (comparison.kind != ValueKind::Binary ||
            comparison.operands.size() != 2) {
            continue;
        }
        for (const unsigned taken : {0U, 1U}) {
            const auto successor = terminator.successors[taken];
            if (function.blocks[successor.value].predecessors !=
                    std::vector<BlockId>{branch.id} ||
                !dominance.dominates(successor, block)) {
                continue;
            }
            // The relation that holds on this edge, as index < limit or
            // index <= limit.
            auto operation = comparison.binary;
            if (taken == 1) {
                const auto negated = negated_integer_comparison(operation);
                if (!negated) continue;
                operation = *negated;
            }
            const auto left = unextended(comparison.operands[0]);
            const auto right = unextended(comparison.operands[1]);
            ValueId limit_operand;
            bool inclusive{};
            if (left == index) {
                limit_operand = comparison.operands[1];
                inclusive = operation == BinaryOperation::UnsignedLessEqual;
                if (operation != BinaryOperation::UnsignedLess && !inclusive) {
                    continue;
                }
            } else if (right == index) {
                limit_operand = comparison.operands[0];
                inclusive = operation == BinaryOperation::UnsignedGreaterEqual;
                if (operation != BinaryOperation::UnsignedGreater && !inclusive) {
                    continue;
                }
            } else {
                continue;
            }
            auto limit = constant(limit_operand);
            if (!limit && use_operand_width && !inclusive) {
                // For x < y, the greatest possible unsigned y is already
                // an exclusive upper bound for x.
                const auto type = function.values[unextended(limit_operand).value].type;
                const auto bits = type_bits(hir_module, type);
                if (integer_type(hir_module, type) && bits < 128)
                    limit = subtract(range_modulus(bits), UInt128{1});
            }
            if (!limit || (inclusive && limit->high == ~std::uint64_t{0} &&
                           limit->low == ~std::uint64_t{0})) {
                continue;
            }
            tighten(inclusive ? add(*limit, UInt128{1}) : *limit);
        }
    }
    return bound;
}

// Widens `zext(x + c)` to `zext(x) + c` where the bound a mask or a
// dominating branch proves for x keeps x + c from wrapping, so the constant
// can join an address displacement: `i < 64 ? t[i + 1] : ...` reads
// `t[zext(i)]` and the element after it. A signed sum does not overflow
// without -fwrapv: `sext(x + c)` and `sext(x - c)` widen where they only
// index addresses and that saves an instruction. Lineage: LLVM InstCombine on
// `zext(add nuw)`, which proves the no-wrap flag from ranges, and on
// `sext(add nsw)`.
bool widen_index_additions(ManagedFunction& function,
                           const hir::Module& hir_module,
                           const CompilerOptions& options,
                           unsigned selected_bits,
                           bool use_operand_width) {
    std::optional<DominatorTree> dominance;
    // A displacement takes the constant along with an indexed address, so a
    // sum that only the extension reads goes, as does an extension that
    // another index shares. A load/store target adds the base and the index
    // once for the constants of several addresses.
    const bool displaced = options.risc_cisc_balance > 50;
    std::optional<UseLists> uses;
    std::unordered_map<std::uint32_t, unsigned> extensions;
    std::map<std::pair<std::uint32_t, std::uint32_t>, unsigned> addresses;
    const auto variable_part = [&](const ManagedValue& extension) {
        const auto source = extension.operands[0];
        const auto& sum = function.values[source.value];
        return sum.kind == ValueKind::Binary &&
                       (sum.binary == BinaryOperation::Add || sum.binary == BinaryOperation::Subtract) &&
                       function.values[sum.operands[1].value].kind == ValueKind::ConstantInteger
                   ? sum.operands[0] : source;
    };
    const auto worthwhile = [&](ValueId id, ValueId sum, ValueId variable) {
        if (!uses) {
            uses.emplace(function);
            for (const auto& block : function.blocks) {
                for (const auto at : block.values) {
                    const auto& value = function.values[at.value];
                    if (value.kind == ValueKind::Cast && value.cast == CastOperation::SignExtend) {
                        ++extensions[variable_part(value).value];
                    } else if (value.kind == ValueKind::IndexedAddress || value.kind == ValueKind::IndexedLoad) {
                        const auto& index = function.values[value.operands[1].value];
                        if (index.kind == ValueKind::Cast && index.cast == CastOperation::SignExtend)
                            ++addresses[{value.operands[0].value, variable_part(index).value}];
                    }
                }
            }
        }
        return std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
            if (use.kind != UseKind::Operand || use.index != 1 || !use.user) return false;
            const auto& user = function.values[use.user->value];
            return (user.kind == ValueKind::IndexedAddress || user.kind == ValueKind::IndexedLoad) &&
                   (displaced || addresses[{user.operands[0].value, variable.value}] > 1);
        }) && (!displaced || uses->uses(sum).size() == 1 || extensions[variable.value] > 1);
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size();
             ++position) {
            const auto id = block.values[position];
            const auto& cast = function.values[id.value];
            const bool sign = cast.cast == CastOperation::SignExtend;
            if (cast.kind != ValueKind::Cast ||
                (!sign && cast.cast != CastOperation::ZeroExtend) ||
                cast.operands.size() != 1) {
                continue;
            }
            const auto& sum = function.values[cast.operands[0].value];
            const auto narrow = type_bits(hir_module, sum.type);
            const auto wide = type_bits(hir_module, cast.type);
            // After wide expansion a boundary cast may still join words.
            // Keep its addition in the narrow type if the target split it.
            const bool subtracts = sign && sum.binary == BinaryOperation::Subtract;
            if (wide > selected_bits || sum.kind != ValueKind::Binary ||
                (sum.binary != BinaryOperation::Add && !subtracts) ||
                sum.operands.size() != 2 ||
                unsigned_integer_type(hir_module, sum.type) == sign ||
                sum.type == hir_module.builtin(BuiltinType::Bool) ||
                narrow == 0 || narrow >= wide || wide > 64 || (sign && options.wrapv)) {
                continue;
            }
            const auto constant_side =
                function.values[sum.operands[1].value].kind ==
                        ValueKind::ConstantInteger
                    ? 1U
                    : !subtracts && function.values[sum.operands[0].value].kind ==
                              ValueKind::ConstantInteger
                          ? 0U
                          : 2U;
            if (constant_side == 2U) continue;
            const auto& constant = function.values[sum.operands[constant_side].value];
            auto addend = mask_to(UInt128{constant.integer,
                                          constant.integer_high},
                                  narrow);
            const auto variable = sum.operands[1U - constant_side];
            if (sign) {
                if (!worthwhile(id, sum.id, variable)) continue;
                const auto high = shift_left(UInt128{1}, narrow - 1U);
                addend = subtract(bit_xor(addend, high), high);
                addend = mask_to(subtracts ? negate(addend) : addend, wide);
            } else {
                if (!dominance) dominance.emplace(function);
                const auto bound = unsigned_bound_in_block(
                    function, hir_module, *dominance, block.id, variable,
                    use_operand_width);
                // Every value below the bound plus the addend fits the type.
                if (!bound || *bound == UInt128{} ||
                    range_modulus(narrow) <
                        add(subtract(*bound, UInt128{1}), addend) ||
                    range_modulus(narrow) ==
                        add(subtract(*bound, UInt128{1}), addend)) {
                    continue;
                }
            }
            auto extended = make_cast(function, hir_module, cast.type, cast.cast, variable);
            extended.id = {static_cast<std::uint32_t>(function.values.size())};
            extended.location = cast.location;
            extended.inline_site = cast.inline_site;
            extended.location.moved = cast.location.moved;
            ManagedValue offset;
            offset.id = {static_cast<std::uint32_t>(function.values.size() + 1U)};
            offset.location = cast.location;
            offset.inline_site = cast.inline_site;
            offset.location.moved = cast.location.moved;
            offset.type = cast.type;
            make_integer_constant(offset, addend);
            const auto extended_id = extended.id;
            const auto offset_id = offset.id;
            function.values.push_back(std::move(extended));
            function.values.push_back(std::move(offset));
            auto& rewritten = function.values[id.value];
            rewritten.kind = ValueKind::Binary;
            rewritten.binary = BinaryOperation::Add;
            rewritten.operands = {extended_id, offset_id};
            block.values.insert(block.values.begin() +
                                    static_cast<std::ptrdiff_t>(position),
                                {extended_id, offset_id});
            position += 2;
            changed = true;
        }
    }
    return changed;
}

namespace {

// A scaled bit field can absorb the stride if moving its mask and
// combining its shifts costs no more than extracting the field.
struct MaskedOffset {
    ValueId source;
    int left{};
    std::uint64_t mask{};
};

std::optional<MaskedOffset> scaled_field(const ManagedFunction& function, const hir::Module& hir_module,
                                         const Subtarget& subtarget, const UseLists& uses,
                                         ValueId masked, unsigned power) {
    const auto instructions = subtarget.target().cost_model.shifted_mask;
    const auto constant = [&](ValueId id) -> std::optional<std::uint64_t> {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::ConstantInteger || value.integer_high || value.rare->patch_sink) return std::nullopt;
        return value.integer;
    };
    const auto& mask = function.values[masked.value];
    const auto bits = type_bits(hir_module, mask.type);
    if (mask.kind != ValueKind::Binary || mask.binary != BinaryOperation::BitAnd || mask.rare->patch_sink ||
        (bits != 32 && bits != 64) || bits > subtarget.integer_register_bits() || uses.uses(masked).size() != 1)
        return std::nullopt;
    const auto& shift = function.values[mask.operands[0].value];
    const auto kept = constant(mask.operands[1]);
    const bool up = shift.kind == ValueKind::Binary && shift.binary == BinaryOperation::ShiftLeft;
    const bool down = shift.kind == ValueKind::Binary && (shift.binary == BinaryOperation::ShiftRightLogical ||
                                                          shift.binary == BinaryOperation::ShiftRightArithmetic);
    const auto count = up || down ? constant(shift.operands[1]) : std::nullopt;
    // Keep the combined shift below the operand width. A larger count
    // could wrap back to zero on the target.
    if (!count || !*count || power >= bits || *count >= bits - (up ? power : 0U)) return std::nullopt;
    // The offset stays nonnegative, so either extension gives it.
    if (!kept || !*kept || shift.rare->patch_sink || uses.uses(shift.id).size() != 1 ||
        *kept >> (bits - 1U - power)) return std::nullopt;
    const auto by = up ? static_cast<int>(*count) : -static_cast<int>(*count);
    // A shift down that brings copies of the sign under the mask stays one.
    if (shift.binary == BinaryOperation::ShiftRightArithmetic && *kept >> (bits - *count)) return std::nullopt;
    const MaskedOffset result{shift.operands[0], by + static_cast<int>(power), *kept << power};
    if (instructions(subtarget, bits, result.left, result.mask) > instructions(subtarget, bits, by, *kept))
        return std::nullopt;
    return result;
}

struct MaskedIndex {
    MaskedOffset first;
    std::optional<MaskedOffset> second;
    BinaryOperation operation{};
    std::optional<ValueId> extension;
};

std::optional<MaskedIndex> shifted_and_masked_index(const ManagedFunction& function, const hir::Module& hir_module,
                                                   const Subtarget& subtarget, const UseLists& uses,
                                                   ValueId index, unsigned power) {
    if (!subtarget.target().cost_model.shifted_mask || uses.uses(index).size() != 1) return std::nullopt;
    std::optional<ValueId> extension;
    if (const auto& cast = function.values[index.value]; cast.kind == ValueKind::Cast && !cast.rare->patch_sink &&
        (cast.cast == CastOperation::ZeroExtend || cast.cast == CastOperation::SignExtend ||
         cast.cast == CastOperation::Reinterpret)) {
        extension = index;
        index = cast.operands.front();
    }
    const auto field = [&](ValueId id) { return scaled_field(function, hir_module, subtarget, uses, id, power); };
    const auto& value = function.values[index.value];
    // Scaling distributes over bitwise joins. Both offsets keep their
    // sign bit clear, so the extension can still follow the join.
    if (value.kind == ValueKind::Binary &&
        (value.binary == BinaryOperation::BitOr || value.binary == BinaryOperation::BitXor)) {
        if (value.rare->patch_sink || uses.uses(index).size() != 1) return std::nullopt;
        const auto first = field(value.operands[0]);
        if (!first) return std::nullopt;
        const auto second = field(value.operands[1]);
        if (!second) return std::nullopt;
        return MaskedIndex{*first, second, value.binary, extension};
    }
    if (const auto single = field(index)) return MaskedIndex{*single, std::nullopt, {}, extension};
    return std::nullopt;
}

} // namespace

// An element index `x >> s`, where the element size is 2^k with k <= s,
// is the byte offset `x >> (s - k)` when the k bits below bit s of x are
// clear: `tab16[(m & 0x3f0000) >> 16]` reads byte `(m & 0x3f0000) >> 15`.
// Likewise `x << s`, as wide as an address, is the byte offset `x << (s + k)`.
// A mask m after the shift moves with it: `tab16[x >> 8 & 63]` reads byte
// `x >> 7 & 126`. It applies where the target pays for scaling an index and
// the shift, or its zero extension to the index width, has no other use, so
// the scale's shift goes and nothing is added.
bool fold_shifted_index_scales(ManagedFunction& function, const hir::Module& hir_module,
                               const Subtarget& subtarget, const CompilerOptions& options,
                               const BytePointers& byte_pointers) {
    const auto& costs = subtarget.target().cost_model;
    const auto risc_weight = 100U - std::min(options.risc_cisc_balance, 100U);
    const auto scaling = [&](std::uint64_t scale, unsigned bytes) {
        return costs.indexed_address ? costs.indexed_address(subtarget, scale, bytes)
                                     : ((scale != 1 ? 2U : 1U) * risc_weight + 99U) / 100U;
    };
    const UseLists uses(function);
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto& source = function.values[id.value];
            const auto* pointer = source.kind == ValueKind::IndexedAddress &&
                                          source.operands.size() == 2
                ? &hir_module.type(source.type)
                : nullptr;
            const auto size = pointer && pointer->kind == hir::Type::Kind::Pointer &&
                                      pointer->pointee
                ? storage_size(hir_module, *pointer->pointee, subtarget.target())
                : 0U;
            if (size <= 1 || !std::has_single_bit(size) ||
                scaling(size, static_cast<unsigned>(size)) <=
                    scaling(1, static_cast<unsigned>(size))) {
                rewritten.push_back(id);
                continue;
            }
            const auto index_id = source.operands[1];
            const auto& index = function.values[index_id.value];
            const auto location = source.location;
            const auto inline_site = source.inline_site;
            const bool moved = source.location.moved;
            const auto bytes_type = byte_pointers.at(pointer->address_space);
            const auto element_base = source.operands[0];
            const auto append = [&](ManagedValue value) {
                value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                value.location = location;
                value.inline_site = inline_site;
                value.location.moved = moved;
                const auto appended = value.id;
                function.values.push_back(std::move(value));
                rewritten.push_back(appended);
                return appended;
            };
            const auto address_at = [&](ValueId offset) {
                ManagedValue base;
                base.kind = ValueKind::Cast;
                base.cast = CastOperation::Reinterpret;
                base.type = bytes_type;
                base.operands = {element_base};
                ManagedValue address;
                address.kind = ValueKind::IndexedAddress;
                address.type = bytes_type;
                address.operands = {append(std::move(base)), offset};
                const auto byte_address = append(std::move(address));
                auto& replacement = function.values[id.value];
                replacement.kind = ValueKind::Cast;
                replacement.cast = CastOperation::Reinterpret;
                replacement.operands = {byte_address};
                rewritten.push_back(id);
                changed = true;
            };
            const auto power = static_cast<unsigned>(std::countr_zero(size));
            if (const auto masked = shifted_and_masked_index(function, hir_module, subtarget, uses, index_id, power)) {
                const auto type = function.values[masked->first.source.value].type;
                const auto apply = [&](BinaryOperation operation, ValueId value, std::uint64_t number) {
                    ManagedValue literal;
                    literal.kind = ValueKind::ConstantInteger;
                    literal.type = type;
                    literal.integer = number;
                    ManagedValue result;
                    result.kind = ValueKind::Binary;
                    result.binary = operation;
                    result.type = type;
                    result.operands = {value, append(std::move(literal))};
                    return append(std::move(result));
                };
                const auto scale = [&](const MaskedOffset& field) {
                    auto offset = field.source;
                    if (field.left > 0)
                        offset = apply(BinaryOperation::ShiftLeft, offset, static_cast<unsigned>(field.left));
                    else if (field.left < 0)
                        offset = apply(BinaryOperation::ShiftRightLogical, offset, static_cast<unsigned>(-field.left));
                    return apply(BinaryOperation::BitAnd, offset, field.mask);
                };
                auto offset = scale(masked->first);
                if (masked->second) {
                    const auto other = scale(*masked->second);
                    ManagedValue join;
                    join.kind = ValueKind::Binary;
                    join.binary = masked->operation;
                    join.type = type;
                    join.operands = {offset, other};
                    offset = append(std::move(join));
                }
                if (masked->extension) {
                    auto extension = function.values[masked->extension->value];
                    extension.operands = {offset};
                    offset = append(std::move(extension));
                }
                address_at(offset);
                continue;
            }
            const bool converted = index.kind == ValueKind::Cast && index.operands.size() == 1;
            const bool widened = converted && index.cast == CastOperation::ZeroExtend;
            const auto shift_id = widened || (converted && index.cast == CastOperation::Reinterpret)
                ? index.operands[0] : index_id;
            const auto& shift = function.values[shift_id.value];
            const auto bits = type_bits(hir_module, shift.type);
            const bool left = shift.binary == BinaryOperation::ShiftLeft && !widened &&
                              bits == hir_module.address_bits && type_bits(hir_module, index.type) == bits;
            const auto amount = shift.kind == ValueKind::Binary &&
                    (left || (shift.binary == BinaryOperation::ShiftRightLogical &&
                              (widened || shift_id == index_id))) &&
                    shift.operands.size() == 2 && bits != 0 && bits <= 128 &&
                    uses.uses(index_id).size() == 1 && uses.uses(shift_id).size() == 1
                ? folded_integer_constant(function, hir_module, shift.operands[1])
                : std::nullopt;
            // When the shift equals the scale, the offset is x itself; the
            // address extends it like the index only if the index is unsigned
            // or zero-extended to a wider type.
            const bool nonnegative = unsigned_integer_type(hir_module, index.type) ||
                (widened && type_bits(hir_module, index.type) > bits);
            if (!amount || amount->high != 0 || amount->low >= bits - (left ? power : 0U) ||
                (!left && (amount->low < power || (amount->low == power && !nonnegative) ||
                           bit_and(known_bits(function, hir_module, shift.operands[0]).may,
                                   shift_left(mask_to(bit_not(UInt128{}), power),
                                              static_cast<unsigned>(amount->low) - power)) != UInt128{}))) {
                rewritten.push_back(id);
                continue;
            }
            auto shorter = shift;
            auto extension = index;
            auto offset = shorter.operands[0];
            if (left || amount->low != power) {
                ManagedValue count;
                count.kind = ValueKind::ConstantInteger;
                count.type = function.values[shorter.operands[1].value].type;
                count.integer = left ? amount->low + power : amount->low - power;
                shorter.operands = {offset, append(std::move(count))};
                offset = append(std::move(shorter));
            }
            if (widened) {
                extension.operands = {offset};
                offset = append(std::move(extension));
            }
            address_at(offset);
        }
        block.values = std::move(rewritten);
    }
    return changed;
}

// An address of an element whose size is no power of two multiplies its
// index by that size. Where the target's costs expand an ordinary
// multiplication by the size into shifts and additions, the address becomes
// the byte address of that expansion; elsewhere the target keeps scaling it,
// also when it does not price its multiply, which its addressing may fuse
// with the addition of the base.
bool expand_address_scales(ManagedFunction& function, const hir::Module& hir_module,
                           const Subtarget& subtarget,
                           const CompilerOptions& options,
                           const BytePointers& byte_pointers) {
    const auto bits = hir_module.address_bits;
    const auto domain = hir_module.builtin(BuiltinType::Uptr);
    const auto byte = hir_module.builtin(BuiltinType::U8);
    if (bits == 0 || bits > 64 || !domain || !byte ||
        !subtarget.integer_operation_cost(CostedIntegerOperation::Multiply,
                                          {bits, false})) {
        return false;
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto source = function.values[id.value];
            const auto* pointer = source.kind == ValueKind::IndexedAddress &&
                                          source.operands.size() == 2
                ? &hir_module.type(source.type)
                : nullptr;
            const auto size = pointer && pointer->kind == hir::Type::Kind::Pointer &&
                                      pointer->pointee
                ? storage_size(hir_module, *pointer->pointee, subtarget.target())
                : 0U;
            const auto expansion =
                size > 1 && !std::has_single_bit(size) &&
                        !folded_integer_constant(function, hir_module,
                                                 source.operands[1])
                    ? plan_constant_multiplication(subtarget, options, bits,
                                                   false, size, false)
                    : std::nullopt;
            if (!expansion) {
                rewritten.push_back(id);
                continue;
            }
            const auto address_space = pointer->address_space;
            const auto append = [&](ManagedValue value) {
                value.id = ValueId{
                    static_cast<std::uint32_t>(function.values.size())};
                value.location = source.location;
                value.inline_site = source.inline_site;
                value.location.moved = source.location.moved;
                const auto appended = value.id;
                function.values.push_back(std::move(value));
                rewritten.push_back(appended);
                return appended;
            };
            const auto cast = [&](ValueId operand, hir::TypeId type) {
                ManagedValue value;
                value.kind = ValueKind::Cast;
                value.cast = CastOperation::Reinterpret;
                value.type = type;
                value.operands = {operand};
                return append(std::move(value));
            };
            auto index = source.operands[1];
            if (function.values[index.value].type != *domain) {
                index = cast(index, *domain);
            }
            const auto product = emit_multiply_expansion(
                *expansion, index,
                [&](ManagedValue value, bool) {
                    value.type = *domain;
                    return append(std::move(value));
                },
                [&](unsigned shift) {
                    ManagedValue amount;
                    amount.kind = ValueKind::ConstantInteger;
                    amount.type = *domain;
                    amount.integer = shift;
                    return append(std::move(amount));
                });
            const auto bytes_type = byte_pointers.at(address_space);
            ManagedValue address;
            address.kind = ValueKind::IndexedAddress;
            address.type = bytes_type;
            address.operands = {cast(source.operands[0], bytes_type), product};
            const auto byte_address = append(std::move(address));
            auto& replacement = function.values[id.value];
            replacement.kind = ValueKind::Cast;
            replacement.cast = CastOperation::Reinterpret;
            replacement.operands = {byte_address};
            rewritten.push_back(id);
            changed = true;
        }
        block.values = std::move(rewritten);
    }
    return changed;
}

// Where a register holds half of an integer, an order with a constant whose
// low word is zero depends on the high word alone: x < 0, x < 2^32, and
// x > 2^32 - 1 as x >= 2^32. A test for zero reads both at once.
bool compare_high_words(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget) {
    if (subtarget.integer_register_bits() != 32) return false;
    using B = BinaryOperation;
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.values.size(); ++i) {
            const auto id = block.values[i];
            const auto& test = function.values[id.value];
            if (test.kind != ValueKind::Binary || !comparison(test.binary) || test.rare->patch_sink) continue;
            const auto tested = test.operands[0];
            const auto& constant = function.values[test.operands[1].value];
            const auto type = function.values[tested.value].type;
            if (constant.kind != ValueKind::ConstantInteger || !integer_type(module, type) ||
                type_bits(module, type) != 64) continue;
            const auto order = half_test(test.binary, UInt128{constant.integer}, 32);
            if (!order) continue;
            const auto insert = [&](ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.location = function.values[id.value].location;
                value.location.moved = function.values[id.value].location.moved;
                value.inline_site = function.values[id.value].inline_site;
                const auto added = value.id;
                function.values.push_back(std::move(value));
                block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(i++), added);
                return added;
            };
            ManagedValue count;
            count.type = type;
            make_integer_constant(count, UInt128{32});
            ManagedValue shift;
            shift.kind = ValueKind::Binary;
            shift.binary = B::ShiftRightLogical;
            shift.type = type;
            shift.operands = {tested, insert(std::move(count))};
            const bool sign = order->operation == B::SignedLess || order->operation == B::SignedGreaterEqual;
            const auto word = *module.builtin(sign ? BuiltinType::I32 : BuiltinType::U32);
            const auto half = insert(std::move(shift));
            auto left = insert(make_cast(function, module, word, CastOperation::Truncate, half));
            if (order->both) {
                ManagedValue both;
                both.kind = ValueKind::Binary;
                both.binary = B::BitOr;
                both.type = word;
                both.operands = {insert(make_cast(function, module, word, CastOperation::Truncate, tested)), left};
                left = insert(std::move(both));
            }
            ManagedValue limit;
            limit.type = word;
            make_integer_constant(limit, order->bound);
            const auto right = insert(std::move(limit));
            auto& result = function.values[id.value];
            result.binary = order->operation;
            result.operands = {left, right};
            changed = true;
        }
    }
    return changed;
}

// A test of `(x >> c) & m` against zero tests `x & (m << c)`, for an
// arithmetic shift when the mask reads no copy of the sign. The shift
// disappears when every user of it is such a mask and the shifted masks
// cost no more than the masks to materialize, as an immediate or one
// instruction a loop can hoist.
bool fold_shifted_mask_tests(ManagedFunction& function,
                             const hir::Module& hir_module,
                             const Subtarget& subtarget) {
    const UseLists uses(function);
    const auto zero_test = [&](const ValueUse& use) {
        if (!use.user || use.kind != UseKind::Operand) return false;
        const auto& test = function.values[use.user->value];
        if (test.kind != ValueKind::Binary || test.operands.size() != 2 ||
            (test.binary != BinaryOperation::Equal &&
             test.binary != BinaryOperation::NotEqual)) {
            return false;
        }
        const auto other = test.operands[0] == test.operands[1]
            ? std::optional<ValueId>{}
            : std::optional<ValueId>{use.index == 0 ? test.operands[1]
                                                    : test.operands[0]};
        if (!other) return false;
        const auto constant =
            folded_integer_constant(function, hir_module, *other);
        return constant && constant->low == 0 && constant->high == 0;
    };
    struct Fold {
        ValueId shift;
        ValueId source;
        UInt128 mask;
    };
    const auto fold_of = [&](ValueId id) -> std::optional<Fold> {
        const auto& mask = function.values[id.value];
        const auto bits = type_bits(hir_module, mask.type);
        if (id.value >= uses.value_count() ||
            mask.kind != ValueKind::Binary ||
            mask.binary != BinaryOperation::BitAnd ||
            mask.operands.size() != 2 || bits == 0 || bits > 64 ||
            uses.uses(id).empty() ||
            !std::all_of(uses.uses(id).begin(), uses.uses(id).end(),
                         zero_test)) {
            return std::nullopt;
        }
        std::optional<UInt128> constant;
        std::optional<ValueId> shift_id;
        for (unsigned side = 0; side < 2 && !constant; ++side) {
            constant = folded_integer_constant(function, hir_module,
                                               mask.operands[side]);
            if (constant) shift_id = mask.operands[1U - side];
        }
        if (!constant || !shift_id) return std::nullopt;
        const auto& shift = function.values[shift_id->value];
        const bool arithmetic = shift.kind == ValueKind::Binary &&
            shift.binary == BinaryOperation::ShiftRightArithmetic;
        const auto amount = shift.kind == ValueKind::Binary &&
                (shift.binary == BinaryOperation::ShiftRightLogical ||
                 arithmetic) &&
                shift.operands.size() == 2 && shift.type == mask.type
            ? folded_integer_constant(function, hir_module,
                                      shift.operands[1])
            : std::nullopt;
        if (!amount || amount->high != 0 || amount->low == 0 ||
            amount->low >= bits) {
            return std::nullopt;
        }
        const auto count = static_cast<unsigned>(amount->low);
        // The bits a logical shift moved in stay clear; an arithmetic shift
        // fills them with copies of the sign.
        const auto kept = mask_to(*constant, bits - count);
        const auto shifted = mask_to(shift_left(kept, count), bits);
        if ((shifted.low == 0 && shifted.high == 0) ||
            (arithmetic && kept != mask_to(*constant, bits)) ||
            subtarget.integer_constant_materialization_cost(
                {bits, shifted.low, shifted.high, false}) > 1) {
            return std::nullopt;
        }
        return Fold{*shift_id, shift.operands[0], shifted};
    };
    std::unordered_set<std::uint32_t> folded;
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto fold = fold_of(id);
            // Dead users, such as a mask demanded bits bypassed, go away.
            const auto shift_folds = [&] {
                const auto& users = uses.uses(fold->shift);
                return std::all_of(
                    users.begin(), users.end(), [&](const ValueUse& use) {
                        if (!use.user || use.kind != UseKind::Operand) {
                            return false;
                        }
                        const auto user = *use.user;
                        return folded.contains(user.value) ||
                               (uses.uses(user).empty() &&
                                !is_effectful_value(
                                    function.values[user.value])) ||
                               fold_of(user);
                    });
            };
            if (!fold || !shift_folds()) {
                rewritten.push_back(id);
                continue;
            }
            const auto& mask = function.values[id.value];
            ManagedValue wide;
            wide.kind = ValueKind::ConstantInteger;
            wide.type = mask.type;
            wide.location = mask.location;
            wide.inline_site = mask.inline_site;
            wide.location.moved = mask.location.moved;
            wide.integer = fold->mask.low;
            wide.integer_high = fold->mask.high;
            wide.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            const auto wide_id = wide.id;
            function.values.push_back(std::move(wide));
            function.values[id.value].operands = {fold->source, wide_id};
            folded.insert(id.value);
            rewritten.push_back(wide_id);
            rewritten.push_back(id);
            changed = true;
        }
        block.values = std::move(rewritten);
    }
    return changed;
}

} // namespace cross::mir
