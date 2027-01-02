// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"

#include "common/workers.hpp"
#include "middle/mir_analysis.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"
#include "middle/mir.hpp"

#include <cstdint>
#include <utility>
#include <algorithm>
#include <cassert>
#include <limits>
#include <numeric>
#include <ranges>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::mir {

std::optional<std::pair<ValueId, ValueId>> match_previous_lane(
    const ManagedFunction& function, const hir::Module& module, const ManagedValue& value) {
    const auto& type = module.type(value.type);
    if (type.kind != hir::Type::Kind::Vector || type.scalable || type.lanes < 2) return {};
    const auto get = [&](ValueId id) -> const auto& { return function.values[id.value]; };
    const auto index = [&](ValueId id, std::uint64_t n) {
        const auto& i = get(id);
        return i.kind == ValueKind::ConstantInteger && !i.integer_high && i.integer == n;
    };
    const auto* part = &value;
    ValueId current;
    for (auto i = type.lanes; i--;) {
        if (i ? part->kind != ValueKind::InsertElement || !index(part->operands[1], i)
              : part->kind != ValueKind::Splat) return {};
        const auto& lane = get(part->operands[i ? 2 : 0]);
        if (lane.kind != ValueKind::ExtractElement || get(lane.operands[0]).type != value.type ||
            !index(lane.operands[1], i ? i - 1 : type.lanes - 1)) return {};
        if (!i) return std::pair{lane.operands[0], current};
        if (i == type.lanes - 1) current = lane.operands[0];
        else if (lane.operands[0] != current) return {};
        part = &get(part->operands[0]);
    }
    return {};
}

namespace {

unsigned scalar_integer_bits(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin)
        return 0;
    switch (type.builtin) {
    case BuiltinType::Bool:
    case BuiltinType::I8:
    case BuiltinType::U8:
        return 8;
    case BuiltinType::I16:
    case BuiltinType::U16:
        return 16;
    case BuiltinType::I32:
    case BuiltinType::U32:
        return 32;
    case BuiltinType::I64:
    case BuiltinType::U64:
        return 64;
    case BuiltinType::Iptr:
    case BuiltinType::Uptr:
        return module.address_bits;
    case BuiltinType::I128:
    case BuiltinType::U128:
        return 128;
    case BuiltinType::F32:
    case BuiltinType::F64:
    case BuiltinType::F80:
    case BuiltinType::F128:
    case BuiltinType::Fptr:
    case BuiltinType::Label:
    case BuiltinType::Void:
        return 0;
    }
    return 0;
}

void replace_value_uses(ManagedFunction& function, ValueId from,
                        ValueId to) {
    for (auto& value : function.values) {
        for (auto& operand : value.operands) {
            if (operand == from) operand = to;
        }
        for (auto& argument : value.call_arguments) {
            if (argument.value == from) argument.value = to;
        }
        for (auto& incoming : value.incoming) {
            if (incoming.value == from) incoming.value = to;
        }
    }
    for (auto& block : function.blocks) {
        if (block.terminator.value == from) block.terminator.value = to;
    }
    replace_debug_value(function, from, to);
}

void remove_values(ManagedFunction& function,
                   const std::unordered_set<std::uint32_t>& removed) {
    if (removed.empty()) return;
    preserve_debug_positions(function, [&](ValueId id) { return removed.contains(id.value); });
    for (auto& block : function.blocks) {
        std::erase_if(block.values, [&](ValueId value) {
            return removed.contains(value.value);
        });
    }
    compact_managed_values(function);
}

bool commute_masked_truncations(ManagedFunction& function,
                                const hir::Module& hir_module) {
    const UseLists uses(function);
    std::unordered_set<std::uint32_t> removed;
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t position = 0; position < block.values.size();
             ++position) {
            const auto truncate_id = block.values[position];
            const auto truncate = function.values[truncate_id.value];
            if (truncate.kind != ValueKind::Cast ||
                truncate.cast != CastOperation::Truncate ||
                truncate.operands.size() != 1 ||
                scalar_integer_bits(hir_module, truncate.type) == 0) {
                continue;
            }
            const auto and_id = truncate.operands.front();
            if (and_id.value >= function.values.size()) continue;
            const auto bit_and = function.values[and_id.value];
            const auto wide_bits =
                scalar_integer_bits(hir_module, bit_and.type);
            const auto narrow_bits =
                scalar_integer_bits(hir_module, truncate.type);
            if (bit_and.kind != ValueKind::Binary ||
                bit_and.binary != BinaryOperation::BitAnd ||
                bit_and.operands.size() != 2 || wide_bits <= narrow_bits) {
                continue;
            }

            std::optional<ValueId> narrow_mask;
            ValueId wide_value{};
            for (unsigned mask_index = 0; mask_index < 2; ++mask_index) {
                const auto extend_id = bit_and.operands[mask_index];
                if (extend_id.value >= function.values.size()) continue;
                const auto& extend = function.values[extend_id.value];
                if (extend.kind != ValueKind::Cast ||
                    extend.cast != CastOperation::ZeroExtend ||
                    extend.type != bit_and.type ||
                    extend.operands.size() != 1 ||
                    function.values[extend.operands.front().value].type !=
                        truncate.type) {
                    continue;
                }
                narrow_mask = extend.operands.front();
                wide_value = bit_and.operands[1U - mask_index];
                break;
            }
            if (!narrow_mask || wide_value.value >= function.values.size() ||
                function.values[wide_value.value].type != bit_and.type) {
                continue;
            }

            auto narrow = make_cast(function, hir_module, truncate.type,
                                    CastOperation::Truncate, wide_value);
            narrow.id = {
                static_cast<std::uint32_t>(function.values.size())};
            narrow.location = truncate.location;
            narrow.inline_site = truncate.inline_site;
            const auto narrow_id = narrow.id;
            function.values.push_back(std::move(narrow));

            auto& replacement = function.values[truncate_id.value];
            replacement.kind = ValueKind::Binary;
            replacement.binary = BinaryOperation::BitAnd;
            replacement.operands = {narrow_id, *narrow_mask};
            block.values.insert(
                block.values.begin() +
                    static_cast<std::ptrdiff_t>(position),
                narrow_id);
            ++position;
            if (uses.uses(and_id).size() == 1) {
                removed.insert(and_id.value);
            }
            changed = true;
        }
    }
    remove_values(function, removed);
    return changed;
}

bool narrow_single_use_integer_loads(ManagedFunction& function,
                                     hir::Module& hir_module,
                                     const TargetInfo& target) {
    const UseLists uses(function);
    const auto sole_user = [&](ValueId value, ValueId user) {
        const auto& value_uses = uses.uses(value);
        return value_uses.size() == 1 && value_uses.front().user &&
               *value_uses.front().user == user;
    };
    std::unordered_set<std::uint32_t> removed;
    bool changed = false;
    for (const auto& block : function.blocks) {
        // New address values are inserted in the load's defining block, which
        // can differ from the truncation's block. Iterate a stable copy here.
        const auto values = block.values;
        for (const auto truncate_id : values) {
            const auto truncate = function.values[truncate_id.value];
            if (truncate.kind != ValueKind::Cast ||
                truncate.cast != CastOperation::Truncate ||
                truncate.operands.size() != 1) {
                continue;
            }
            const auto target_bits =
                scalar_integer_bits(hir_module, truncate.type);
            auto load_id = truncate.operands.front();
            if (target_bits == 0 || load_id.value >= function.values.size()) {
                continue;
            }
            // A right shift by whole bytes that the truncation keeps inside
            // the loaded value selects bytes further from its low end.
            std::optional<ValueId> shift_id;
            unsigned shift_bytes = 0;
            if (const auto& shift = function.values[load_id.value];
                shift.kind == ValueKind::Binary &&
                (shift.binary == BinaryOperation::ShiftRightArithmetic ||
                 shift.binary == BinaryOperation::ShiftRightLogical) &&
                shift.operands.size() == 2 && sole_user(load_id, truncate_id)) {
                const auto& amount = function.values[shift.operands[1].value];
                if (amount.kind == ValueKind::ConstantInteger && amount.integer_high == 0 &&
                    amount.integer != 0 && amount.integer % 8U == 0 && amount.integer < 128U) {
                    shift_id = load_id;
                    shift_bytes = static_cast<unsigned>(amount.integer / 8U);
                    load_id = shift.operands[0];
                }
            }
            const auto load = function.values[load_id.value];
            const auto source_bits =
                scalar_integer_bits(hir_module, load.type);
            if ((load.kind != ValueKind::PointerLoad &&
                 load.kind != ValueKind::IndexedLoad) ||
                load.is_volatile_access || source_bits <= target_bits ||
                source_bits % 8U != 0 || target_bits % 8U != 0 ||
                target_bits + shift_bytes * 8U > source_bits ||
                !sole_user(load_id, shift_id.value_or(truncate_id))) {
                continue;
            }
            const auto source_bytes = source_bits / 8U;
            const auto target_bytes = target_bits / 8U;
            const auto byte_offset =
                target.data_layout.byte_order == ByteOrder::Big
                    ? source_bytes - target_bytes - shift_bytes
                    : shift_bytes;
            if (target_bytes == 0 || byte_offset % target_bytes != 0) {
                continue;
            }

            const auto load_block_id = uses.definition_block(load_id);
            if (!load_block_id) continue;
            auto& load_block = function.blocks[load_block_id->value];
            const auto load_position = std::find(
                load_block.values.begin(), load_block.values.end(), load_id);
            if (load_position == load_block.values.end()) continue;

            std::vector<ValueId> address_values;
            ValueId wide_address{};
            if (load.kind == ValueKind::IndexedLoad) {
                if (load.operands.size() != 2) continue;
                ManagedValue address;
                address.id = {
                    static_cast<std::uint32_t>(function.values.size())};
                address.location = load.location;
                address.inline_site = load.inline_site;
                address.type =
                    function.values[load.operands.front().value].type;
                address.kind = ValueKind::IndexedAddress;
                address.operands = load.operands;
                wide_address = address.id;
                function.values.push_back(std::move(address));
                address_values.push_back(wide_address);
            } else {
                if (load.operands.size() != 1) continue;
                wide_address = load.operands.front();
            }

            // A conversion for a volatile destination names the qualified type.
            const auto narrow_type = hir_module.unqualified(truncate.type);
            const auto narrow_pointer = hir_module.pointer_to(narrow_type);
            ManagedValue reinterpret;
            reinterpret.id = {
                static_cast<std::uint32_t>(function.values.size())};
            reinterpret.location = load.location;
            reinterpret.inline_site = load.inline_site;
            reinterpret.type = narrow_pointer;
            reinterpret.kind = ValueKind::Cast;
            reinterpret.cast = CastOperation::Reinterpret;
            reinterpret.operands = {wide_address};
            auto narrow_address = reinterpret.id;
            function.values.push_back(std::move(reinterpret));
            address_values.push_back(narrow_address);

            if (byte_offset != 0) {
                ManagedValue offset;
                offset.id = {
                    static_cast<std::uint32_t>(function.values.size())};
                offset.location = load.location;
                offset.inline_site = load.inline_site;
                offset.type = *hir_module.builtin(BuiltinType::Uptr);
                offset.kind = ValueKind::ConstantInteger;
                offset.integer = byte_offset / target_bytes;
                const auto offset_id = offset.id;
                function.values.push_back(std::move(offset));
                address_values.push_back(offset_id);

                ManagedValue address;
                address.id = {
                    static_cast<std::uint32_t>(function.values.size())};
                address.location = load.location;
                address.inline_site = load.inline_site;
                address.type = narrow_pointer;
                address.kind = ValueKind::IndexedAddress;
                address.operands = {narrow_address, offset_id};
                narrow_address = address.id;
                function.values.push_back(std::move(address));
                address_values.push_back(narrow_address);
            }

            const auto insertion = static_cast<std::size_t>(
                load_position - load_block.values.begin());
            load_block.values.insert(
                load_block.values.begin() +
                    static_cast<std::ptrdiff_t>(insertion),
                address_values.begin(), address_values.end());

            auto& replacement = function.values[load_id.value];
            replacement.kind = ValueKind::PointerLoad;
            replacement.type = narrow_type;
            replacement.operands = {narrow_address};
            if (replacement.access_offset) *replacement.access_offset += byte_offset;
            if (replacement.memory_alignment != 0 && byte_offset != 0) {
                replacement.memory_alignment = std::gcd(
                    replacement.memory_alignment, byte_offset);
            }
            replace_value_uses(function, truncate_id, load_id);
            removed.insert(truncate_id.value);
            if (shift_id) removed.insert(shift_id->value);
            changed = true;
        }
    }
    remove_values(function, removed);
    return changed;
}

unsigned leading_zeros(UInt128 value, unsigned bits) {
    unsigned count = 0;
    while (count < bits && !bit(value, bits - 1U - count)) ++count;
    return count;
}

// Bits which must be set and bits which may be set. The two masks also
// bound the unsigned value. Stop at cycles by limiting both path length
// and total visits, including the incoming edges of phis.
KnownBits known_bits(const ManagedFunction& function, const hir::Module& module,
                     ValueId id, unsigned depth, unsigned& budget) {
    using B = BinaryOperation;
    const auto& value = function.values[id.value];
    const auto bits = scalar_integer_bits(module, value.type);
    const auto all = mask_to(bit_not(UInt128{}), bits);
    const KnownBits unknown{{}, all};
    if (!bits || !budget || value.rare->patch_sink) return unknown;
    --budget;
    if (value.kind == ValueKind::ConstantInteger) {
        const auto n = mask_to({value.integer, value.integer_high}, bits);
        return {n, n};
    }
    if (module.type(value.type).builtin == BuiltinType::Bool) return {{}, {1}};
    if (!depth) return unknown;
    const auto read = [&](ValueId arg) {
        return known_bits(function, module, arg, depth - 1, budget);
    };
    const auto operand = [&](unsigned i) { return read(value.operands[i]); };
    const auto merge = [](KnownBits a, KnownBits b) -> KnownBits {
        return {bit_and(a.must, b.must), bit_or(a.may, b.may)};
    };
    switch (value.kind) {
    case ValueKind::Cast: {
        const auto from = scalar_integer_bits(module, function.values[value.operands[0].value].type);
        if (!from) return unknown;
        const auto source = operand(0);
        const auto convert = [&](UInt128 mask) {
            return fold_integer_cast(value.cast, mask, from, bits);
        };
        const auto low = convert(source.must), high = convert(source.may);
        if (low && high) return {*low, *high};
        return unknown;
    }
    case ValueKind::Select: {
        const auto first = operand(1);
        return merge(first, operand(2));
    }
    case ValueKind::Phi: {
        if (value.incoming.empty()) return unknown;
        KnownBits result{all, {}};
        for (const auto& edge : value.incoming) {
            if (!budget) return unknown;
            result = merge(result, read(edge.value));
            if (result.may == all && result.must == UInt128{}) break;
        }
        return result;
    }
    case ValueKind::Unary:
        if (value.unary == UnaryOperation::BitNot) {
            const auto a = operand(0);
            return {bit_xor(a.may, all), bit_xor(a.must, all)};
        }
        return unknown;
    case ValueKind::Binary: break;
    default: return unknown;
    }
    switch (value.binary) {
    case B::Add:
        // Doubling is a left shift, including at the sign bit.
        if (value.operands[0] == value.operands[1]) {
            const auto a = operand(0);
            return {mask_to(add(a.must, a.must), bits), mask_to(add(a.may, a.may), bits)};
        }
        return unknown;
    case B::BitAnd:
    case B::BitOr:
    case B::BitXor: {
        const auto a = operand(0);
        const auto b = operand(1);
        if (value.binary == B::BitAnd) return {bit_and(a.must, b.must), bit_and(a.may, b.may)};
        if (value.binary == B::BitOr) return {bit_or(a.must, b.must), bit_or(a.may, b.may)};
        return {bit_or(bit_and(a.must, bit_not(b.may)), bit_and(b.must, bit_not(a.may))),
                bit_or(bit_and(a.may, bit_not(b.must)), bit_and(b.may, bit_not(a.must)))};
    }
    case B::ShiftLeft:
    case B::ShiftRightArithmetic:
    case B::ShiftRightLogical: {
        const auto& count = function.values[value.operands[1].value];
        const auto a = operand(0);
        if (count.kind != ValueKind::ConstantInteger || count.rare->patch_sink ||
            count.integer_high || count.integer >= bits) {
            if (value.binary != B::ShiftRightLogical) return unknown;
            return {{}, mask_to(all, bits - leading_zeros(a.may, bits))};
        }
        const auto shift = [&](UInt128 n) {
            return fold_integer_binary(value.binary, n, {count.integer}, bits);
        };
        const auto low = shift(a.must), high = shift(a.may);
        if (low && high) return {*low, *high};
        return unknown;
    }
    case B::Multiply: {
        const auto& factor = function.values[value.operands[1].value];
        if (factor.kind != ValueKind::ConstantInteger || factor.rare->patch_sink) return unknown;
        const UInt128 n{factor.integer, factor.integer_high};
        if (n == UInt128{}) return {};
        // All multiples have the low zero bits of the factor.
        return {{}, bit_and(all, bit_not(subtract(bit_and(n, negate(n)), {1})))};
    }
    case B::UnsignedRemainder:
    case B::UnsignedDivide: {
        const auto a = operand(0);
        const auto b = operand(1);
        auto high = a.may;
        if (value.binary == B::UnsignedRemainder) {
            if (b.may != UInt128{}) high = std::min(high, subtract(b.may, {1}));
        } else if (b.must != UInt128{}) {
            high = shift_right(high, bits - 1U - leading_zeros(b.must, bits));
        }
        return {{}, mask_to(all, bits - leading_zeros(high, bits))};
    }
    default: return unknown;
    }
}

// A value whose top bit is clear converts to floating the same as a signed
// integer, which every target converts directly.
bool convert_nonnegative_integers_signed(ManagedFunction& function,
                                         const hir::Module& hir_module) {
    bool changed = false;
    for (auto& value : function.values) {
        if (value.kind != ValueKind::Cast ||
            value.cast != CastOperation::UnsignedIntegerToFloat ||
            value.operands.size() != 1 ||
            mir::known_leading_zeros(function, hir_module, value.operands[0]) == 0) {
            continue;
        }
        value.cast = CastOperation::SignedIntegerToFloat;
        changed = true;
    }
    return changed;
}

bool factor_zero_extended_bitwise_chains_impl(
    ManagedFunction& function, const hir::Module& hir_module) {
    struct Plan {
        BlockId block;
        ValueId root;
        ValueId inner;
        ValueId first_extend;
        ValueId second_extend;
        ValueId wide_base;
        ValueId first_narrow;
        ValueId second_narrow;
        hir::TypeId narrow_type;
        BinaryOperation operation{BinaryOperation::BitXor};
        SourceLocation location;
        bool direct{};
    };

    const UseLists uses(function);
    const auto zero_extension = [&](ValueId id, hir::TypeId wide_type)
        -> const ManagedValue* {
        if (id.value >= function.values.size()) return nullptr;
        const auto& value = function.values[id.value];
        return value.kind == ValueKind::Cast &&
                value.cast == CastOperation::ZeroExtend &&
                value.type == wide_type && value.operands.size() == 1 &&
                !value.effect_input && !value.effect_output
            ? &value
            : nullptr;
    };
    const auto bitwise = [](BinaryOperation operation) {
        return operation == BinaryOperation::BitAnd ||
            operation == BinaryOperation::BitOr ||
            operation == BinaryOperation::BitXor;
    };

    std::vector<Plan> plans;
    std::unordered_set<std::uint32_t> reserved;
    for (const auto& block : function.blocks) {
        for (const auto root_id : block.values) {
            const auto& root = function.values[root_id.value];
            if (root.kind != ValueKind::Binary || !bitwise(root.binary) ||
                root.operands.size() != 2 || root.effect_input ||
                root.effect_output || reserved.contains(root_id.value)) {
                continue;
            }
            const auto wide_bits =
                scalar_integer_bits(hir_module, root.type);
            if (wide_bits == 0) continue;

            const auto* left_extend =
                zero_extension(root.operands[0], root.type);
            const auto* right_extend =
                zero_extension(root.operands[1], root.type);
            if (left_extend && right_extend) {
                const auto first = left_extend->operands.front();
                const auto second = right_extend->operands.front();
                if (function.values[first.value].type !=
                        function.values[second.value].type ||
                    scalar_integer_bits(
                        hir_module, function.values[first.value].type) >=
                        wide_bits) {
                    continue;
                }
                plans.push_back(
                    {block.id, root_id, {}, root.operands[0],
                     root.operands[1], {}, first, second,
                     function.values[first.value].type, root.binary,
                     root.location, true});
                reserved.insert(root_id.value);
                reserved.insert(root.operands[0].value);
                reserved.insert(root.operands[1].value);
                continue;
            }

            for (unsigned outer_extend_index = 0;
                 outer_extend_index < 2; ++outer_extend_index) {
                const auto outer_extend_id =
                    root.operands[outer_extend_index];
                const auto inner_id =
                    root.operands[1U - outer_extend_index];
                const auto* outer_extend =
                    zero_extension(outer_extend_id, root.type);
                if (!outer_extend || inner_id.value >= function.values.size() ||
                    reserved.contains(inner_id.value)) {
                    continue;
                }
                const auto& inner = function.values[inner_id.value];
                if (inner.kind != ValueKind::Binary ||
                    inner.binary != root.binary || inner.type != root.type ||
                    inner.operands.size() != 2 || inner.effect_input ||
                    inner.effect_output || uses.uses(inner_id).size() != 1) {
                    continue;
                }
                for (unsigned inner_extend_index = 0;
                     inner_extend_index < 2; ++inner_extend_index) {
                    const auto inner_extend_id =
                        inner.operands[inner_extend_index];
                    const auto wide_base =
                        inner.operands[1U - inner_extend_index];
                    const auto* inner_extend =
                        zero_extension(inner_extend_id, root.type);
                    if (!inner_extend ||
                        zero_extension(wide_base, root.type) ||
                        reserved.contains(inner_extend_id.value)) {
                        continue;
                    }
                    const auto first = inner_extend->operands.front();
                    const auto second = outer_extend->operands.front();
                    const auto narrow_type =
                        function.values[first.value].type;
                    const auto narrow_bits =
                        scalar_integer_bits(hir_module, narrow_type);
                    if (function.values[second.value].type != narrow_type ||
                        function.values[wide_base.value].type != root.type ||
                        narrow_bits == 0 || narrow_bits >= wide_bits) {
                        continue;
                    }
                    plans.push_back(
                        {block.id, root_id, inner_id, inner_extend_id,
                         outer_extend_id, wide_base, first, second,
                         narrow_type, root.binary, root.location, false});
                    reserved.insert(root_id.value);
                    reserved.insert(inner_id.value);
                    reserved.insert(inner_extend_id.value);
                    reserved.insert(outer_extend_id.value);
                    inner_extend_index = 2;
                }
                if (!plans.empty() && plans.back().root == root_id) break;
            }
        }
    }
    if (plans.empty()) return false;

    std::unordered_set<std::uint32_t> removed;
    for (const auto& plan : plans) {
        auto& block = function.blocks[plan.block.value];
        const auto position =
            std::find(block.values.begin(), block.values.end(), plan.root);
        if (position == block.values.end()) continue;

        ManagedValue narrow;
        narrow.id = {
            static_cast<std::uint32_t>(function.values.size())};
        narrow.location = plan.location;
        narrow.location.moved = function.values[plan.root.value].location.moved;
        narrow.type = plan.narrow_type;
        narrow.kind = ValueKind::Binary;
        narrow.binary = plan.operation;
        narrow.operands = {plan.first_narrow, plan.second_narrow};
        const auto narrow_id = narrow.id;
        function.values.push_back(std::move(narrow));

        ManagedValue extend;
        extend.id = {
            static_cast<std::uint32_t>(function.values.size())};
        extend.location = plan.location;
        extend.location.moved = function.values[plan.root.value].location.moved;
        extend.type = function.values[plan.root.value].type;
        extend.kind = ValueKind::Cast;
        extend.cast = CastOperation::ZeroExtend;
        extend.operands = {narrow_id};
        const auto extend_id = extend.id;
        function.values.push_back(std::move(extend));

        const auto insertion = static_cast<std::size_t>(
            position - block.values.begin());
        block.values.insert(
            block.values.begin() + static_cast<std::ptrdiff_t>(insertion),
            {narrow_id, extend_id});
        auto& root = function.values[plan.root.value];
        if (plan.direct) {
            root.kind = ValueKind::Cast;
            root.cast = CastOperation::ZeroExtend;
            root.operands = {narrow_id};
            removed.insert(extend_id.value);
        } else {
            root.operands = {plan.wide_base, extend_id};
            removed.insert(plan.inner.value);
        }
        if (uses.uses(plan.first_extend).size() == 1) {
            removed.insert(plan.first_extend.value);
        }
        if (uses.uses(plan.second_extend).size() == 1) {
            removed.insert(plan.second_extend.value);
        }
    }
    remove_values(function, removed);
    return true;
}

// An operand that equals a value or its negation modulo a width of 2^N bits:
// the source of a conversion, of a mask that keeps the low N bits, of a
// negation, or of a difference from a multiple of the width.
struct ModularOperand {
    ValueId value;
    bool negated{};
    // What the value costs: nothing for a conversion, and a constant too for a difference.
    unsigned operations{1};
};

std::optional<ModularOperand> modular_operand(const ManagedFunction& function, const hir::Module& module,
                                              ValueId id, unsigned width) {
    const auto& value = function.values[id.value];
    if (value.rare->patch_sink || value.operands.empty()) return std::nullopt;
    const auto constant = [&](std::size_t index) -> std::optional<std::uint64_t> {
        const auto& operand = function.values[value.operands[index].value];
        if (operand.kind != ValueKind::ConstantInteger || operand.rare->patch_sink) return std::nullopt;
        return operand.integer;
    };
    const auto first = value.operands.front();
    if (value.kind == ValueKind::Cast &&
        (value.cast == CastOperation::ZeroExtend || value.cast == CastOperation::SignExtend ||
         value.cast == CastOperation::Truncate || value.cast == CastOperation::Reinterpret) &&
        scalar_integer_bits(module, function.values[first.value].type)) return ModularOperand{first, false, 0};
    if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::Negate) return ModularOperand{first, true};
    if (value.kind != ValueKind::Binary) return std::nullopt;
    if (value.binary == BinaryOperation::BitAnd) {
        const auto mask = constant(1);
        if (mask && (*mask & (width - 1U)) == width - 1U) return ModularOperand{first};
    } else if (value.binary == BinaryOperation::Add || value.binary == BinaryOperation::Subtract) {
        const auto by = constant(1);
        if (by && *by % width == 0) return ModularOperand{first};
    }
    if (value.binary == BinaryOperation::Subtract) {
        const auto from = constant(0);
        if (from && *from % width == 0) return ModularOperand{value.operands[1], true, 2};
    }
    return std::nullopt;
}

// A shift amount as VALUE or its negation modulo the width.
struct ModularAmount {
    ValueId value;
    bool negated{};
    // The innermost value that still equals the amount and has its width.
    ValueId same;
    // The operations that only the amount reads, above SAME and in all.
    unsigned above_same{};
    unsigned operations{};
};

ModularAmount modular_amount(const ManagedFunction& function, const hir::Module& module,
                             const UseLists& uses, ValueId id, unsigned width) {
    ModularAmount result{id, false, id};
    const auto bits = scalar_integer_bits(module, function.values[id.value].type);
    bool dies = true;
    while (const auto inner = modular_operand(function, module, result.value, width)) {
        dies = dies && uses.uses(result.value).size() == 1;
        if (dies && inner->operations) ++result.operations;
        result.value = inner->value;
        result.negated ^= inner->negated;
        if (!result.negated && scalar_integer_bits(module, function.values[result.value.value].type) == bits) {
            result.same = result.value;
            result.above_same = result.operations;
        }
    }
    return result;
}

std::optional<RotateMatch> match_rotate_impl(const ManagedFunction& function,
                                            const hir::Module& hir_module,
                                            const UseLists& uses, BlockId block,
                                            ValueId id) {
    const auto& combine = function.values[id.value];
    if (combine.kind != ValueKind::Binary || combine.operands.size() != 2 ||
        (combine.binary != BinaryOperation::BitOr && combine.binary != BinaryOperation::BitXor &&
         combine.binary != BinaryOperation::Add)) {
        return std::nullopt;
    }
    const auto first_id = combine.operands[0];
    const auto second_id = combine.operands[1];
    const auto& first = function.values[first_id.value];
    const auto& second = function.values[second_id.value];
    const bool left_first = first.kind == ValueKind::Binary && first.binary == BinaryOperation::ShiftLeft;
    const auto& left = left_first ? first : second;
    const auto& right = left_first ? second : first;
    if (left.kind != ValueKind::Binary || left.binary != BinaryOperation::ShiftLeft ||
        right.kind != ValueKind::Binary || right.binary != BinaryOperation::ShiftRightLogical ||
        left.operands[0] != right.operands[0] || left.type != right.type || left.type != combine.type ||
        uses.definition_block(first_id) != block || uses.definition_block(second_id) != block ||
        uses.uses(first_id).size() != 1 || uses.uses(second_id).size() != 1) {
        return std::nullopt;
    }

    // Keep the initial canonical form within the scalar modes every
    // current target can either select directly or cheaply legalize.
    // Wider and vector funnel shifts can be admitted once Machine IR
    // supports multi-instruction legalization before selection.
    const auto bits = scalar_integer_bits(hir_module, combine.type);
    if (bits != 32 && bits != 64) return std::nullopt;

    const auto constant = [&](ValueId amount) -> std::optional<std::uint64_t> {
        const auto& value = function.values[amount.value];
        if (value.kind != ValueKind::ConstantInteger || value.integer_high != 0 || value.rare->patch_sink)
            return std::nullopt;
        return value.integer;
    };
    const auto left_constant = constant(left.operands[1]);
    const auto right_constant = constant(right.operands[1]);
    if (left_constant && right_constant) {
        if (*left_constant > bits || *left_constant + *right_constant != bits) return std::nullopt;
        return RotateMatch{left_first ? BinaryOperation::RotateLeft : BinaryOperation::RotateRight,
                           left.operands[0], first.operands[1], 3};
    }

    const auto up = modular_amount(function, hir_module, uses, left.operands[1], bits);
    const auto down = modular_amount(function, hir_module, uses, right.operands[1], bits);
    if (up.value != down.value || up.negated == down.negated) return std::nullopt;
    const auto& direct = up.negated ? down : up;
    const auto& complement = up.negated ? up : down;
    // Both shifts by zero give the input twice, which only an OR joins to the
    // input. The width less the amount itself is then an invalid count.
    if (combine.binary != BinaryOperation::BitOr) {
        const auto& difference = function.values[(up.negated ? left : right).operands[1].value];
        if (difference.kind != ValueKind::Binary || difference.binary != BinaryOperation::Subtract ||
            constant(difference.operands[0]) != std::uint64_t{bits} ||
            difference.operands[1] != (up.negated ? right : left).operands[1]) return std::nullopt;
    }
    if (scalar_integer_bits(hir_module, function.values[direct.same.value].type) != bits) return std::nullopt;
    return RotateMatch{up.negated ? BinaryOperation::RotateRight : BinaryOperation::RotateLeft,
                       left.operands[0], direct.same, 3 + direct.above_same + complement.operations};
}

bool canonicalize_bitwise_operations_impl(ManagedFunction& function, const hir::Module& hir_module,
                                          const Subtarget& subtarget) {
    const UseLists uses(function);
    bool changed = false;
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto rotate = match_rotate_impl(function, hir_module, uses, block.id, id);
            if (!rotate) continue;
            // Without a rotation by a variable, the amounts are masked and one is negated.
            constexpr unsigned inline_cost = 6;
            if (function.values[rotate->amount.value].kind != ValueKind::ConstantInteger &&
                subtarget.bit_operation_cost(rotate->operation == BinaryOperation::RotateLeft
                                                 ? CostedBitOperation::RotateLeft : CostedBitOperation::RotateRight,
                                             scalar_integer_bits(hir_module, function.values[id.value].type))
                        .value_or(inline_cost) > rotate->replaced) continue;
            auto& combine = function.values[id.value];
            combine.binary = rotate->operation;
            combine.operands = {rotate->input, rotate->amount};
            changed = true;
        }
    }
    return changed;
}

// Whether the target reads operand INDEX of VALUE as a count modulo the
// width of the shifted word or doubleword.
bool modular_count(const hir::Module& module, const Subtarget& subtarget, const ManagedValue& value,
                   std::size_t index) {
    if (value.kind != ValueKind::Binary || index != 1) return false;
    const bool rotates = value.binary == BinaryOperation::RotateLeft || value.binary == BinaryOperation::RotateRight;
    const bool shifts = value.binary == BinaryOperation::ShiftLeft ||
        value.binary == BinaryOperation::ShiftRightLogical || value.binary == BinaryOperation::ShiftRightArithmetic;
    const auto bits = scalar_integer_bits(module, value.type);
    return (rotates || (shifts && subtarget.target().modular_shift_counts)) && (bits == 32 || bits == 64) &&
           bits <= subtarget.integer_register_bits();
}

bool recorded_use_matches(const ManagedFunction& function,
                          const ValueUse& use, ValueId from) {
    if (use.kind == UseKind::Terminator) {
        return use.block.value < function.blocks.size() &&
               function.blocks[use.block.value].terminator.value == from;
    }
    if (!use.user || use.user->value >= function.values.size()) return false;
    const auto& user = function.values[use.user->value];
    switch (use.kind) {
    case UseKind::Operand:
        return use.index < user.operands.size() &&
               user.operands[use.index] == from;
    case UseKind::CallArgument:
        return use.index < user.call_arguments.size() &&
               user.call_arguments[use.index].value == from;
    case UseKind::PhiIncoming:
        return use.index < user.incoming.size() &&
               user.incoming[use.index].value == from;
    case UseKind::Terminator: break;
    }
    return false;
}

bool cloneable_rotated_guard_value(const ManagedValue& value) {
    if (value.effect_input || value.effect_output || value.slot ||
        value.callee || value.label || value.object || value.rare->patch_sink ||
        value.is_volatile_access || !value.call_arguments.empty() ||
        !value.incoming.empty()) {
        return false;
    }
    switch (value.kind) {
    case ValueKind::Unary:
    case ValueKind::Binary:
    case ValueKind::Cast:
    case ValueKind::Select:
    case ValueKind::Splat:
    case ValueKind::ExtractElement:
    case ValueKind::InsertElement:
        return true;
    case ValueKind::Intrinsic:
        return value.intrinsic == IntrinsicOperation::Expect ||
               bit_intrinsic_operation(value.intrinsic);
    default: return false;
    }
}

// Whether the guard operations, in evaluation order, fold an operation to a
// constant or to one of its operands when the header phis take the constant
// values in `known`. `condition`, when given, receives the last operation's
// constant, if it folds to one.
bool static_first_test(const ManagedFunction& function,
                       const hir::Module& hir_module,
                       std::span<const ValueId> guard,
                       std::unordered_map<std::uint32_t, UInt128> known,
                       std::optional<UInt128>* condition = nullptr) {
    const auto constant = [&](ValueId id) -> std::optional<UInt128> {
        if (const auto found = known.find(id.value); found != known.end()) {
            return found->second;
        }
        const auto& value = function.values[id.value];
        const auto bits = scalar_integer_bits(hir_module, value.type);
        if (value.kind != ValueKind::ConstantInteger || bits == 0) {
            return std::nullopt;
        }
        return mask_to(UInt128{value.integer, value.integer_high}, bits);
    };
    bool folds = false;
    for (const auto id : guard) {
        const auto& value = function.values[id.value];
        const auto bits = scalar_integer_bits(hir_module, value.type);
        if (bits == 0 || value.operands.empty()) continue;
        const auto source_bits = scalar_integer_bits(
            hir_module, function.values[value.operands[0].value].type);
        std::optional<UInt128> result;
        if (value.kind == ValueKind::Cast && value.operands.size() == 1) {
            if (const auto source = constant(value.operands[0])) {
                result = fold_integer_cast(value.cast, *source, source_bits, bits);
            }
        } else if (value.kind == ValueKind::Binary &&
                   value.operands.size() == 2) {
            const auto left = constant(value.operands[0]);
            const auto right = constant(value.operands[1]);
            const bool comparison =
                value.binary >= BinaryOperation::Equal &&
                value.binary <= BinaryOperation::UnsignedGreaterEqual;
            if (left && right) {
                result = fold_integer_binary(value.binary, *left, *right,
                                             comparison ? source_bits : bits);
            } else if (right && *right == UInt128{}) {
                // x + 0, x - 0, x | 0, x ^ 0, and shifts by zero.
                switch (value.binary) {
                case BinaryOperation::Add:
                case BinaryOperation::Subtract:
                case BinaryOperation::BitOr:
                case BinaryOperation::BitXor:
                case BinaryOperation::ShiftLeft:
                case BinaryOperation::ShiftRightArithmetic:
                case BinaryOperation::ShiftRightLogical:
                case BinaryOperation::RotateLeft:
                case BinaryOperation::RotateRight: folds = true; break;
                default: break;
                }
            } else if (left && *left == UInt128{} &&
                       (value.binary == BinaryOperation::Add ||
                        value.binary == BinaryOperation::BitOr ||
                        value.binary == BinaryOperation::BitXor)) {
                folds = true;
            }
        }
        if (result) {
            known[id.value] = *result;
            folds = true;
        }
    }
    if (condition && !guard.empty()) {
        if (const auto found = known.find(guard.back().value);
            found != known.end()) {
            *condition = found->second;
        }
    }
    return folds;
}

bool rotate_one_guarded_loop(ManagedFunction& function,
                             const hir::Module& hir_module,
                             const NaturalLoop& loop,
                             const DominatorTree& dominators,
                             const UseLists& uses, bool size_goal,
                             const floating::Environment& environment,
                             bool load_scheduling, DominatingEdgeIndex& edges,
                             const RotationPrice& price) {
    if (loop.latches.size() != 1 ||
        loop.header.value >= function.blocks.size()) {
        return false;
    }
    const auto header_id = loop.header;
    // Scalar remainders can have several entries, from the size and
    // dependence checks and from the packed loop. Keep their join at
    // the original header. Only the latch edge moves to the body.
    const auto& head = function.blocks[header_id.value];
    const bool tail = head.copies_priced && !size_goal && !load_scheduling &&
                      loop.blocks.size() == 2 && head.predecessors.size() > 2;
    if (!loop.preheader && !tail) return false;
    const auto latch_id = loop.latches.front();
    if ((loop.preheader && loop.preheader->value >= function.blocks.size()) ||
        latch_id.value >= function.blocks.size() || latch_id == header_id) {
        return false;
    }

    const auto header_snapshot = function.blocks[header_id.value];
    const auto latch_snapshot = function.blocks[latch_id.value];
    const bool has_header_effect = header_snapshot.terminator.effect != header_snapshot.effect;
    if ((!tail && (header_snapshot.predecessors.size() != 2 ||
                   std::count(header_snapshot.predecessors.begin(),
                              header_snapshot.predecessors.end(), *loop.preheader) != 1)) ||
        std::count(header_snapshot.predecessors.begin(),
                   header_snapshot.predecessors.end(), latch_id) != 1 ||
        header_snapshot.terminator.kind !=
            TerminatorKind::ConditionalBranch ||
        !header_snapshot.terminator.value ||
        header_snapshot.terminator.successors.size() != 2 ||
        header_snapshot.terminator.successors[0] ==
            header_snapshot.terminator.successors[1] ||
        has_header_effect != load_scheduling ||
        latch_snapshot.terminator.kind != TerminatorKind::Branch ||
        latch_snapshot.terminator.successors.size() != 1 ||
        latch_snapshot.terminator.successors.front() != header_id) {
        return false;
    }

    std::optional<BlockId> body_id;
    std::optional<BlockId> exit_id;
    for (const auto successor : header_snapshot.terminator.successors) {
        if (loop.blocks.contains(successor.value)) body_id = successor;
        else exit_id = successor;
    }
    if (!body_id || !exit_id || *body_id == header_id ||
        *exit_id == loop.preheader ||
        body_id->value >= function.blocks.size() ||
        exit_id->value >= function.blocks.size()) {
        return false;
    }
    const auto body_snapshot = function.blocks[body_id->value];
    const auto exit_snapshot = function.blocks[exit_id->value];
    const auto valid_values = [&](const ManagedBlock& block) {
        return std::all_of(block.values.begin(), block.values.end(),
                           [&](ValueId id) {
                               return id.value < function.values.size();
                           });
    };
    // A guard of the loop's own may leave for the exit too; the exit's phis
    // then carry every value the loop passes out, and the latch's edge
    // extends them.
    const bool shared_exit = exit_snapshot.predecessors.size() > 1;
    if (!valid_values(header_snapshot) || !valid_values(body_snapshot) ||
        !valid_values(exit_snapshot) ||
        header_snapshot.terminator.value->value >= function.values.size() ||
        body_snapshot.predecessors != std::vector<BlockId>{header_id} ||
        std::count(exit_snapshot.predecessors.begin(), exit_snapshot.predecessors.end(),
                   header_id) != 1 ||
        std::any_of(body_snapshot.values.begin(), body_snapshot.values.end(),
                    [&](ValueId id) {
                        return function.values[id.value].kind ==
                               ValueKind::Phi;
                    }) ||
        (!shared_exit &&
         std::any_of(exit_snapshot.values.begin(), exit_snapshot.values.end(),
                     [&](ValueId id) {
                         return function.values[id.value].kind ==
                                ValueKind::Phi;
                     }))) {
        return false;
    }

    // A secondary exit would need a distinct live-out/effect repair. Keep the
    // first implementation deliberately single-exit so every use outside the
    // loop is dominated by the one repaired exit block.
    bool writes_memory = false;
    for (const auto member : loop.blocks) {
        if (member >= function.blocks.size()) return false;
        const auto& block = function.blocks[member];
        if (load_scheduling) {
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                // Calls can lengthen live ranges in the new layout.
                if (value.kind == ValueKind::Call || value.kind == ValueKind::Atomic ||
                    value.is_volatile_access) {
                    return false;
                }
                writes_memory |= value.kind == ValueKind::Store ||
                                 value.kind == ValueKind::GlobalStore ||
                                 value.kind == ValueKind::PointerStore;
            }
        }
        for (const auto successor : block.terminator.successors) {
            if (loop.blocks.contains(successor.value)) continue;
            if (member != header_id.value || successor != *exit_id) {
                return false;
            }
        }
    }
    if (load_scheduling && !writes_memory) return false;
    if (std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const ManagedLabel& label) {
                        return loop.blocks.contains(label.block.value) ||
                               label.block == *exit_id;
                    })) {
        return false;
    }

    if (header_snapshot.effect.value >= function.effects.size() ||
        body_snapshot.effect.value >= function.effects.size() ||
        exit_snapshot.effect.value >= function.effects.size()) {
        return false;
    }
    const auto& header_effect =
        function.effects[header_snapshot.effect.value];
    const auto& body_effect = function.effects[body_snapshot.effect.value];
    const auto& exit_effect = function.effects[exit_snapshot.effect.value];
    if (header_effect.kind != EffectKind::Phi ||
        body_effect.kind != EffectKind::Phi ||
        exit_effect.kind != EffectKind::Phi) {
        return false;
    }

    std::optional<ValueId> reload;
    for (const auto id : header_snapshot.values) {
        const auto& value = function.values[id.value];
        // Rotation need not repeat every header computation on the latch.
        // A strict exception is observable even for an unused result.
        if (traps_in_place(value, function, hir_module, environment)) return false;
        if (!value.effect_input && !value.effect_output) continue;
        if (!load_scheduling || size_goal || reload || value.is_volatile_access ||
            value.effect_input != header_snapshot.effect ||
            value.effect_output != header_snapshot.terminator.effect ||
            scalar_integer_bits(hir_module, value.type) == 0) {
            return false;
        }
        switch (value.kind) {
        case ValueKind::Load:
        case ValueKind::GlobalLoad:
        case ValueKind::PointerLoad:
        case ValueKind::IndexedLoad:
            reload = id;
            break;
        default: return false;
        }
    }
    if (load_scheduling && !reload) return false;
    struct StatePhi {
        ValueId header;
        std::optional<ValueId> initial;
        ValueId carried;
        ValueId body;
        ValueId exit;
        hir::TypeId type;
        SourceLocation location;
    };
    std::vector<StatePhi> states;
    std::unordered_map<std::uint32_t, std::size_t> state_index;
    for (const auto id : header_snapshot.values) {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Phi) continue;
        if (value.incoming.size() != header_snapshot.predecessors.size()) return false;
        std::optional<ValueId> initial;
        std::optional<ValueId> carried;
        for (const auto& incoming : value.incoming) {
            if (incoming.value.value >= function.values.size()) return false;
            if (incoming.predecessor == loop.preheader) initial = incoming.value;
            else if (incoming.predecessor == latch_id) carried = incoming.value;
        }
        if ((!tail && !initial) || !carried) return false;
        state_index.emplace(id.value, states.size());
        states.push_back({id, initial, *carried, {}, {}, value.type,
                          value.location});
    }
    if (states.empty() && !reload) return false;

    std::unordered_map<std::uint32_t, bool> dependency;
    const auto needs_clone = [&](auto&& self, ValueId id) -> bool {
        if (id.value >= function.values.size()) return true;
        if (id == reload || state_index.contains(id.value)) return true;
        const auto definition = uses.definition_block(id);
        if (!definition || *definition != header_id) return false;
        auto [it, inserted] = dependency.try_emplace(id.value, false);
        if (!inserted) return it->second;
        auto& cached = it->second;
        const auto& value = function.values[id.value];
        for (const auto operand : value.operands) {
            if (self(self, operand)) {
                cached = true;
                break;
            }
        }
        return cached;
    };
    // Advancing an address for the next load cannot fill that load's delay.
    // Keep pointer-walk tests in their existing loop and layout.
    if (reload && std::any_of(function.values[reload->value].operands.begin(),
                             function.values[reload->value].operands.end(),
                             [&](ValueId id) { return needs_clone(needs_clone, id); })) {
        return false;
    }
    const auto condition_id = *header_snapshot.terminator.value;
    if (!needs_clone(needs_clone, condition_id)) return false;

    // Header-derived values used in the old body were recomputed on every
    // visit to the header. A load can merge its two copies at the body
    // entry. Other derived values and live-outs would need more PHIs.
    bool body_reads_reload = false;
    for (const auto id : header_snapshot.values) {
        if (state_index.contains(id.value) ||
            !needs_clone(needs_clone, id)) {
            continue;
        }
        for (const auto& use : uses.uses(id)) {
            if (use.block == header_id) continue;
            if (id != reload || !loop.blocks.contains(use.block.value) ||
                !recorded_use_matches(function, use, id)) {
                return false;
            }
            body_reads_reload = true;
        }
    }
    for (const auto& state : states) {
        const auto definition = uses.definition_block(state.carried);
        if (definition && *definition == header_id &&
            !state_index.contains(state.carried.value) &&
            needs_clone(needs_clone, state.carried)) {
            return false;
        }
    }

    std::vector<ValueId> guard_clone_order;
    std::unordered_set<std::uint32_t> guard_seen;
    const auto collect_guard = [&](auto&& self, ValueId id) -> bool {
        if (id.value >= function.values.size()) return false;
        if (!needs_clone(needs_clone, id) ||
            state_index.contains(id.value)) {
            return true;
        }
        const auto definition = uses.definition_block(id);
        if (!definition || *definition != header_id ||
            (id != reload && !cloneable_rotated_guard_value(function.values[id.value]))) {
            return false;
        }
        if (!guard_seen.insert(id.value).second) return true;
        for (const auto operand : function.values[id.value].operands) {
            if (!self(self, operand)) return false;
        }
        guard_clone_order.push_back(id);
        return true;
    };
    if (!collect_guard(collect_guard, condition_id)) return false;
    // Only duplicate a small test that uses the reload. The second copy
    // lets the scheduler overlap the load latency with the latch's work.
    if (reload && (!guard_seen.contains(reload->value) ||
                   guard_clone_order.size() > 4)) {
        return false;
    }
    std::unordered_map<std::uint32_t, UInt128> entry;
    for (const auto& state : states) {
        if (!state.initial) continue;
        const auto& initial = function.values[state.initial->value];
        const auto bits = scalar_integer_bits(hir_module, initial.type);
        if (initial.kind == ValueKind::ConstantInteger && bits != 0) {
            entry.emplace(state.header.value,
                          mask_to(UInt128{initial.integer,
                                          initial.integer_high},
                                  bits));
        }
    }
    std::optional<UInt128> first_test;
    bool specializes = static_first_test(
        function, hir_module, guard_clone_order, std::move(entry), &first_test);
    // A first test that the branches before the loop decide, such as a
    // guard of the loop's own, leaves the copy nothing to test: the body
    // runs first.
    const bool continue_on_true =
        loop.blocks.contains(header_snapshot.terminator.successors[0].value);
    const bool entered = !tail && !reload && !first_test &&
        (header_snapshot.entered ||
         first_test_continues(function, hir_module, dominators, *loop.preheader, header_id,
                              condition_id, !continue_on_true, &edges));
    if (entered) {
        first_test = continue_on_true ? UInt128{1} : UInt128{};
        specializes = true;
    }
    // At a size goal the first test must disappear. For an inner or
    // compact speed loop whose guard survives, require the caller to
    // price the copied predicate and the state it carries.
    if (tail) {
        // Testing the updated counter directly allows the decrement to
        // supply the branch flags. A separate limit still needs a compare.
        const auto& test = function.values[condition_id.value];
        if (guard_clone_order.size() != 1 || test.kind != ValueKind::Binary ||
            test.binary != BinaryOperation::NotEqual || !state_index.contains(test.operands[0].value))
            return false;
        const auto& limit = function.values[test.operands[1].value];
        if (limit.kind != ValueKind::ConstantInteger || limit.integer || limit.integer_high) return false;
    } else if (size_goal) {
        if (!first_test) return false;
    } else if ((loop.parent || *body_id == latch_id) && !specializes && !reload) {
        if (!price) return false;
        unsigned live_outs = 0, carried_copies = 0;
        for (const auto& state : states) {
            live_outs += std::ranges::any_of(uses.uses(state.header), [&](const ValueUse& use) {
                return !loop.blocks.contains(use.block.value);
            });
            carried_copies += state.carried != state.header &&
                              state_index.contains(state.carried.value);
        }
        if (!price(loop, guard_clone_order, live_outs, carried_copies)) return false;
    }

    // Validate the immutable use-list coordinates before allocating any new
    // values. Appending PHIs cannot invalidate these coordinates, so all
    // rewrites below are then non-failing and the transform is transactional
    // for every rejected input.
    for (const auto& state : states) {
        for (const auto& use : uses.uses(state.header)) {
            if (use.block != header_id &&
                !recorded_use_matches(function, use, state.header)) {
                return false;
            }
            // A shared exit's phis read the states the loop passes out.
            if (shared_exit && use.block != header_id &&
                !loop.blocks.contains(use.block.value) &&
                (use.kind != UseKind::PhiIncoming || use.block != *exit_id ||
                 function.values[use.user->value].incoming[use.index].predecessor !=
                     header_id)) {
                return false;
            }
        }
    }
    std::vector<ValueId> exit_phis;
    for (const auto id : exit_snapshot.values) {
        const auto& phi = function.values[id.value];
        if (phi.kind != ValueKind::Phi) continue;
        const auto from = std::find_if(phi.incoming.begin(), phi.incoming.end(),
                                       [&](const PhiIncoming& incoming) {
                                           return incoming.predecessor == header_id;
                                       });
        if (from == phi.incoming.end()) return false;
        const auto definition = uses.definition_block(from->value);
        if (!state_index.contains(from->value.value) && definition &&
            loop.blocks.contains(definition->value)) {
            return false;
        }
        exit_phis.push_back(id);
    }

    const auto first_body_phi = function.values.size();
    for (std::size_t index = 0; index < states.size(); ++index) {
        states[index].body = ValueId{static_cast<std::uint32_t>(
            first_body_phi + index)};
    }
    const auto first_exit_phi = first_body_phi + states.size();
    for (std::size_t index = 0; index < states.size(); ++index) {
        states[index].exit = ValueId{static_cast<std::uint32_t>(
            first_exit_phi + index)};
    }
    const auto map_carried = [&](ValueId value) {
        const auto found = state_index.find(value.value);
        return found == state_index.end() ? value
                                          : states[found->second].body;
    };

    for (const auto& state : states) {
        ManagedValue phi;
        phi.id = state.body;
        phi.location = state.location;
        phi.type = state.type;
        phi.kind = ValueKind::Phi;
        phi.incoming = {{header_id, state.header},
                        {latch_id, map_carried(state.carried)}};
        function.values.push_back(std::move(phi));
    }
    for (const auto& state : states) {
        if (shared_exit) break;
        ManagedValue phi;
        phi.id = state.exit;
        phi.location = state.location;
        phi.type = state.type;
        phi.kind = ValueKind::Phi;
        phi.incoming = {{header_id, state.header},
                        {latch_id, map_carried(state.carried)}};
        function.values.push_back(std::move(phi));
    }
    for (const auto id : exit_phis) {
        auto& phi = function.values[id.value];
        const auto from = std::find_if(phi.incoming.begin(), phi.incoming.end(),
                                       [&](const PhiIncoming& incoming) {
                                           return incoming.predecessor == header_id;
                                       })->value;
        const auto state = state_index.find(from.value);
        phi.incoming.push_back(
            {latch_id, state == state_index.end() ? from
                                                  : map_carried(states[state->second].carried)});
    }

    // The use list predates the new PHIs, which is exactly what scoped
    // replacement needs: initial guard uses remain on the old state, body
    // uses receive the rotated recurrence, and live-outs receive exit PHIs.
    // A shared exit's phis keep the header's edge.
    for (const auto& state : states) {
        for (const auto& use : uses.uses(state.header)) {
            if (use.block == header_id) continue;
            const bool inside = loop.blocks.contains(use.block.value);
            if (!inside && shared_exit) continue;
            rewrite_recorded_use(function, use, state.header,
                                 inside ? state.body : state.exit);
        }
    }

    // A binding in the body or beyond the loop needs the same version
    // of the recurrence as an ordinary use there. Only the first guard
    // still sees the initial value.
    for (auto& binding : function.debug_bindings) {
        if (!binding.value || binding.block == header_id) continue;
        const auto found = state_index.find(binding.value->value);
        if (found == state_index.end()) {
            // A cast or other expression of the old recurrence now
            // describes only the first guard. A debug-only use cannot
            // justify a new body phi. A reload may already need one.
            if (binding.value == reload) {
                if (!body_reads_reload || !loop.blocks.contains(binding.block.value))
                    binding.value.reset();
            } else if (needs_clone(needs_clone, *binding.value)) {
                binding.value.reset();
            }
            continue;
        }
        const auto& state = states[found->second];
        if (loop.blocks.contains(binding.block.value)) binding.value = state.body;
        else if (!shared_exit) binding.value = state.exit;
        else binding.value.reset();
    }

    std::vector<ValueId> rotated_values;
    std::unordered_map<std::uint32_t, ValueId> cloned_guard;
    const auto remap_guard_operand = [&](ValueId operand) {
        const auto state = state_index.find(operand.value);
        if (state != state_index.end()) {
            return map_carried(states[state->second].carried);
        }
        const auto clone = cloned_guard.find(operand.value);
        return clone == cloned_guard.end() ? operand : clone->second;
    };
    auto latch_final_effect = latch_snapshot.terminator.effect;
    for (const auto source_id : guard_clone_order) {
        auto clone = function.values[source_id.value];
        clone.id = ValueId{
            static_cast<std::uint32_t>(function.values.size())};
        for (auto& operand : clone.operands) {
            operand = remap_guard_operand(operand);
        }
        if (source_id == reload) {
            // The cloned load follows the old latch effects, just as the
            // original load followed the back edge into the header.
            const EffectId output{
                static_cast<std::uint32_t>(function.effects.size())};
            function.effects.push_back({output, clone.location, EffectKind::Operation,
                                        latch_final_effect, clone.id, {}});
            clone.effect_input = latch_final_effect;
            clone.effect_output = output;
            latch_final_effect = output;
        }
        const auto clone_id = clone.id;
        function.values.push_back(std::move(clone));
        rotated_values.push_back(clone_id);
        cloned_guard.emplace(source_id.value, clone_id);
    }
    const auto rotated_condition = remap_guard_operand(condition_id);

    auto& mutable_header = function.blocks[header_id.value];
    std::erase(mutable_header.predecessors, latch_id);
    for (const auto& state : states) {
        auto& phi = function.values[state.header.value];
        erase_if(phi.incoming, [&](const PhiIncoming& incoming) {
            return incoming.predecessor == latch_id;
        });
    }
    auto& mutable_header_effect =
        function.effects[mutable_header.effect.value];
    std::erase_if(
        mutable_header_effect.incoming,
        [&](const EffectIncoming& incoming) {
            return incoming.predecessor == latch_id;
        });

    auto& mutable_latch = function.blocks[latch_id.value];
    mutable_latch.probes.insert(mutable_latch.probes.end(),
                                header_snapshot.probes.begin(), header_snapshot.probes.end());
    mutable_latch.values.insert(mutable_latch.values.end(),
                                rotated_values.begin(),
                                rotated_values.end());
    // The next guard observes the carried state. In particular, the
    // header can be the only remaining assignment after forwarding
    // blocks have disappeared. Do not let the initial state leak out.
    copy_debug_bindings(function, header_id, mutable_latch,
                        mutable_latch.values.size() - rotated_values.size(),
                        [&](ValueId id) -> std::optional<ValueId> {
        if (uses.definition_block(id) == header_id &&
            !state_index.contains(id.value) && !cloned_guard.contains(id.value))
            return {};
        return remap_guard_operand(id);
    });
    mutable_latch.terminator = {
        TerminatorKind::ConditionalBranch,
        header_snapshot.terminator.location,
        rotated_condition,
        header_snapshot.terminator.successors,
        latch_final_effect,
        header_snapshot.terminator.inline_site};

    auto& mutable_body = function.blocks[body_id->value];
    mutable_body.predecessors.push_back(latch_id);
    std::vector<ValueId> body_values;
    body_values.reserve(states.size() + body_reads_reload + mutable_body.values.size());
    for (const auto& state : states) body_values.push_back(state.body);
    if (body_reads_reload) {
        const auto& load = function.values[reload->value];
        ManagedValue phi;
        phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        phi.location = load.location;
        phi.type = load.type;
        phi.kind = ValueKind::Phi;
        phi.incoming = {{header_id, *reload}, {latch_id, cloned_guard.at(reload->value)}};
        for (const auto& use : uses.uses(*reload)) {
            if (use.block != header_id) {
                rewrite_recorded_use(function, use, *reload, phi.id);
            }
        }
        for (auto& binding : function.debug_bindings)
            if (binding.block != header_id && binding.value == reload)
                binding.value = phi.id;
        body_values.push_back(phi.id);
        function.values.push_back(std::move(phi));
    }
    body_values.insert(body_values.end(), mutable_body.values.begin(),
                       mutable_body.values.end());
    mutable_body.values = std::move(body_values);

    auto& mutable_exit = function.blocks[exit_id->value];
    mutable_exit.predecessors.push_back(latch_id);
    std::vector<ValueId> exit_values;
    exit_values.reserve(states.size() + mutable_exit.values.size());
    for (const auto& state : states) {
        if (!shared_exit) exit_values.push_back(state.exit);
    }
    exit_values.insert(exit_values.end(), mutable_exit.values.begin(),
                       mutable_exit.values.end());
    mutable_exit.values = std::move(exit_values);

    function.effects[mutable_body.effect.value].incoming.push_back(
        {latch_id, latch_final_effect});
    function.effects[mutable_exit.effect.value].incoming.push_back(
        {latch_id, latch_final_effect});
    if (entered) {
        ManagedValue decided;
        decided.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        decided.location = header_snapshot.terminator.location;
        decided.type = function.values[condition_id.value].type;
        decided.kind = ValueKind::ConstantInteger;
        decided.integer = first_test->low;
        const auto decided_id = decided.id;
        function.values.push_back(std::move(decided));
        auto& guard = function.blocks[header_id.value];
        guard.values.push_back(decided_id);
        guard.terminator.value = decided_id;
    }
    return true;
}

// Removes legal forwarding blocks in the order of a cleanup that compacts and
// restarts its scan after each removal: always the lowest-numbered legal block
// next. Removals are applied in place and compacted once by the caller. A
// removal can change the legality only of the removed block's predecessors, its
// destination, and the definitions of values its own values used, so only those
// blocks are examined again; every other rejected block stays rejected.
class ForwardingSweep {
public:
    explicit ForwardingSweep(ManagedFunction& function)
        : function_(function), labeled_(function.blocks.size()),
          removed_(function.blocks.size()),
          definitions_(function.values.size()),
          other_uses_(function.values.size()),
          phi_users_(function.values.size()) {
        for (const auto& label : function.labels)
            if (label.block.value < labeled_.size())
                labeled_[label.block.value] = true;
        // The same uses as UseLists: values listed in blocks and terminators.
        for (const auto& block : function.blocks) {
            pending_.insert(block.id.value);
            for (const auto id : block.values) {
                if (id.value >= function.values.size())
                    continue;
                definitions_[id.value] = block.id;
                const auto& value = function.values[id.value];
                for (const auto operand : value.operands)
                    count_use(operand, true);
                for (const auto& argument : value.call_arguments)
                    if (argument.value)
                        count_use(*argument.value, true);
                for (const auto& incoming : value.incoming)
                    if (incoming.value.value < phi_users_.size())
                        phi_users_[incoming.value.value].push_back(id);
            }
            if (block.terminator.value)
                count_use(*block.terminator.value, true);
        }
    }

    // Removes up to `limit` blocks and returns how many were removed.
    std::size_t run(std::size_t limit) {
        std::size_t count = 0;
        while (count < limit && !pending_.empty()) {
            const BlockId id{*pending_.begin()};
            pending_.erase(pending_.begin());
            if (removed_[id.value])
                continue;
            Translation translated;
            if (!legal(function_.blocks[id.value], translated))
                continue;
            remove(id, translated);
            ++count;
        }
        return count;
    }

private:
    using Translation =
        std::unordered_map<std::uint32_t,
                           std::unordered_map<std::uint32_t, ValueId>>;

    void count_use(ValueId id, bool add) {
        if (id.value >= other_uses_.size())
            return;
        if (add)
            ++other_uses_[id.value];
        else
            --other_uses_[id.value];
    }

    void revisit(ValueId id) {
        if (id.value < definitions_.size() && definitions_[id.value])
            pending_.insert(definitions_[id.value]->value);
    }

    // Every use of `id` is an incoming value of a `target` phi on the edge
    // from `forwarding`. Users in removed blocks no longer exist; a listed
    // user that no longer names `id` is stale.
    bool only_forwarded(ValueId id, BlockId forwarding,
                        const ManagedBlock& target) const {
        if (other_uses_[id.value] != 0)
            return false;
        for (const auto user : phi_users_[id.value]) {
            const auto owner = definitions_[user.value];
            if (owner && removed_[owner->value])
                continue;
            const auto& phi = function_.values[user.value];
            bool member = false;
            for (const auto& edge : phi.incoming) {
                if (edge.value != id)
                    continue;
                if (!member) {
                    if (phi.kind != ValueKind::Phi ||
                        std::find(target.values.begin(), target.values.end(),
                                  user) == target.values.end())
                        return false;
                    member = true;
                }
                if (edge.predecessor != forwarding)
                    return false;
            }
        }
        return true;
    }

    bool legal(const ManagedBlock& forwarding, Translation& translated) const {
        const auto& function = function_;
        if (forwarding.id == function.entry ||
            forwarding.terminator.kind != TerminatorKind::Branch ||
            forwarding.terminator.successors.size() != 1 ||
            forwarding.predecessors.empty() || labeled_[forwarding.id.value] ||
            !std::all_of(forwarding.values.begin(), forwarding.values.end(),
                         [&](ValueId id) {
                             const auto kind = function.values[id.value].kind;
                             return kind == ValueKind::Phi ||
                                    kind == ValueKind::LifetimeStart ||
                                    kind == ValueKind::LifetimeEnd;
                         })) {
            return false;
        }

        const auto destination = forwarding.terminator.successors.front();
        if (destination == forwarding.id ||
            destination.value >= function.blocks.size()) {
            return false;
        }
        const auto& target = function.blocks[destination.value];
        if (std::find(target.predecessors.begin(), target.predecessors.end(),
                      forwarding.id) == target.predecessors.end() ||
            std::any_of(
                forwarding.predecessors.begin(), forwarding.predecessors.end(),
                [&](BlockId predecessor) {
                    return std::find(target.predecessors.begin(),
                                     target.predecessors.end(),
                                     predecessor) != target.predecessors.end();
                })) {
            return false;
        }

        // Translate values crossing the forwarding block before changing the
        // CFG. A phi may be discarded only when every use is a destination
        // phi on the edge being replaced.
        for (const auto id : forwarding.values) {
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Phi)
                continue;
            auto& incoming = translated[id.value];
            for (const auto& edge : value.incoming) {
                if (!incoming.emplace(edge.predecessor.value, edge.value)
                         .second)
                    return false;
            }
            if (incoming.size() != forwarding.predecessors.size() ||
                std::any_of(forwarding.predecessors.begin(),
                            forwarding.predecessors.end(),
                            [&](BlockId predecessor) {
                                return !incoming.contains(predecessor.value);
                            }) ||
                !only_forwarded(id, forwarding.id, target))
                return false;
        }

        const auto target_effect_id = target.effect;
        if (target_effect_id.value >= function.effects.size())
            return false;
        const auto& target_effect = function.effects[target_effect_id.value];
        if (std::count_if(target_effect.incoming.begin(),
                          target_effect.incoming.end(),
                          [&](const EffectIncoming& incoming) {
                              return incoming.predecessor == forwarding.id;
                          }) != 1) {
            return false;
        }

        for (const auto predecessor : forwarding.predecessors) {
            if (predecessor.value >= function.blocks.size())
                return false;
            const auto& owner = function.blocks[predecessor.value];
            if (std::count(owner.terminator.successors.begin(),
                           owner.terminator.successors.end(),
                           forwarding.id) != 1)
                return false;
        }
        return true;
    }

    void remove(BlockId forwarding_id, const Translation& translated) {
        auto& function = function_;
        const auto destination =
            function.blocks[forwarding_id.value].terminator.successors.front();
        const auto old_predecessors =
            function.blocks[forwarding_id.value].predecessors;
        for (const auto predecessor : old_predecessors) {
            auto& successors =
                function.blocks[predecessor.value].terminator.successors;
            std::replace(successors.begin(), successors.end(), forwarding_id,
                         destination);
        }

        auto& mutable_target = function.blocks[destination.value];
        forward_debug_bindings(function, forwarding_id, destination);
        const auto predecessor_position =
            std::find(mutable_target.predecessors.begin(),
                      mutable_target.predecessors.end(), forwarding_id);
        const auto predecessor_offset = static_cast<std::size_t>(
            predecessor_position - mutable_target.predecessors.begin());
        mutable_target.predecessors.erase(predecessor_position);
        mutable_target.predecessors.insert(
            mutable_target.predecessors.begin() +
                static_cast<std::ptrdiff_t>(predecessor_offset),
            old_predecessors.begin(), old_predecessors.end());

        auto& mutable_effect = function.effects[mutable_target.effect.value];
        const auto effect_position = std::find_if(
            mutable_effect.incoming.begin(), mutable_effect.incoming.end(),
            [&](const EffectIncoming& incoming) {
                return incoming.predecessor == forwarding_id;
            });
        const auto effect_offset = static_cast<std::size_t>(
            effect_position - mutable_effect.incoming.begin());
        mutable_effect.incoming.erase(effect_position);
        std::vector<EffectIncoming> replacement_effects;
        replacement_effects.reserve(old_predecessors.size());
        for (const auto predecessor : old_predecessors) {
            replacement_effects.push_back(
                {predecessor,
                 function.blocks[predecessor.value].terminator.effect});
        }
        mutable_effect.incoming.insert(
            mutable_effect.incoming.begin() +
                static_cast<std::ptrdiff_t>(effect_offset),
            replacement_effects.begin(), replacement_effects.end());

        for (const auto id : mutable_target.values) {
            auto& phi = function.values[id.value];
            if (phi.kind != ValueKind::Phi)
                continue;
            const auto incoming =
                std::find_if(phi.incoming.begin(), phi.incoming.end(),
                             [&](const PhiIncoming& edge) {
                                 return edge.predecessor == forwarding_id;
                             });
            if (incoming == phi.incoming.end())
                continue;
            const auto incoming_offset =
                static_cast<std::size_t>(incoming - phi.incoming.begin());
            const auto incoming_value = incoming->value;
            phi.incoming.erase(incoming);
            std::vector<PhiIncoming> replacements;
            replacements.reserve(old_predecessors.size());
            for (const auto predecessor : old_predecessors) {
                auto value = incoming_value;
                if (const auto found = translated.find(incoming_value.value);
                    found != translated.end()) {
                    value = found->second.at(predecessor.value);
                }
                replacements.push_back({predecessor, value});
                if (value.value < phi_users_.size())
                    phi_users_[value.value].push_back(id);
            }
            phi.incoming.insert(
                phi.incoming.begin() +
                    static_cast<std::ptrdiff_t>(incoming_offset),
                replacements.begin(), replacements.end());
        }

        move_lifetime_ends(forwarding_id, destination);

        // The forwarding block is now unreachable and its values are gone.
        removed_[forwarding_id.value] = true;
        const auto& forwarding = function.blocks[forwarding_id.value];
        for (const auto id : forwarding.values) {
            const auto& value = function.values[id.value];
            for (const auto operand : value.operands) {
                count_use(operand, false);
                revisit(operand);
            }
            for (const auto& argument : value.call_arguments) {
                if (!argument.value)
                    continue;
                count_use(*argument.value, false);
                revisit(*argument.value);
            }
            for (const auto& incoming : value.incoming)
                revisit(incoming.value);
        }
        if (forwarding.terminator.value) {
            count_use(*forwarding.terminator.value, false);
            revisit(*forwarding.terminator.value);
        }
        for (const auto predecessor : old_predecessors)
            pending_.insert(predecessor.value);
        pending_.insert(destination.value);
    }

    // The ends of lifetimes in the forwarding block move to the start of its
    // destination. A path that enters it with one of those objects alive
    // has created the object, unless a jump bypassed its creation, and such
    // objects never share (ManagedSlot::distinct). Lifetime starts, which
    // would start objects on other paths too, go.
    void move_lifetime_ends(BlockId forwarding_id, BlockId destination) {
        auto& function = function_;
        auto& forwarding = function.blocks[forwarding_id.value];
        std::vector<ValueId> ends;
        for (const auto id : forwarding.values) {
            if (function.values[id.value].kind == ValueKind::LifetimeEnd) ends.push_back(id);
        }
        if (ends.empty()) return;
        std::erase_if(forwarding.values, [&](ValueId id) {
            return function.values[id.value].kind == ValueKind::LifetimeEnd;
        });
        auto& target = function.blocks[destination.value];
        const auto entry = target.effect;
        auto previous = entry;
        for (const auto id : ends) {
            auto& end = function.values[id.value];
            end.effect_input = previous;
            function.effects[end.effect_output->value].input = previous;
            previous = *end.effect_output;
            definitions_[id.value] = destination;
        }
        const auto next = std::find_if(target.values.begin(), target.values.end(), [&](ValueId id) {
            return function.values[id.value].effect_input == entry;
        });
        if (next != target.values.end()) {
            auto& value = function.values[next->value];
            value.effect_input = previous;
            function.effects[value.effect_output->value].input = previous;
        } else if (target.terminator.effect == entry) {
            target.terminator.effect = previous;
            for (const auto successor : target.terminator.successors) {
                for (auto& incoming : function.effects[function.blocks[successor.value].effect.value].incoming) {
                    if (incoming.predecessor == destination && incoming.effect == entry) incoming.effect = previous;
                }
            }
        }
        const auto first = std::find_if(target.values.begin(), target.values.end(), [&](ValueId id) {
            return function.values[id.value].kind != ValueKind::Phi;
        });
        target.values.insert(first, ends.begin(), ends.end());
    }

    ManagedFunction& function_;
    std::vector<bool> labeled_;
    std::vector<bool> removed_;
    std::vector<std::optional<BlockId>> definitions_;
    // Operand, call-argument, and terminator uses by values still present.
    std::vector<std::uint32_t> other_uses_;
    // Values naming each value as a phi input, possibly stale or repeated.
    std::vector<std::vector<ValueId>> phi_users_;
    std::set<std::uint32_t> pending_;
};

} // namespace

void rewrite_recorded_use(ManagedFunction& function, const ValueUse& use,
                          ValueId from, ValueId to) {
    assert(recorded_use_matches(function, use, from));
    (void)from;
    if (use.kind == UseKind::Terminator) {
        function.blocks[use.block.value].terminator.value = to;
        return;
    }
    auto& user = function.values[use.user->value];
    switch (use.kind) {
    case UseKind::Operand: user.operands[use.index] = to; return;
    case UseKind::CallArgument:
        user.call_arguments[use.index].value = to;
        return;
    case UseKind::PhiIncoming: user.incoming[use.index].value = to; return;
    case UseKind::Terminator: return;
    }
}


KnownBits known_bits(const ManagedFunction& function, const hir::Module& module,
                     ValueId value, unsigned depth) {
    unsigned budget = depth > 6 ? 256 : 32;
    return known_bits(function, module, value, depth, budget);
}

unsigned known_leading_zeros(const ManagedFunction& function,
                             const hir::Module& hir_module, ValueId value) {
    const auto bits = scalar_integer_bits(hir_module, function.values[value.value].type);
    return leading_zeros(known_bits(function, hir_module, value, 12).may, bits);
}

std::optional<RotateMatch> match_rotate(const ManagedFunction& function,
                                       const hir::Module& module,
                                       const UseLists& uses, BlockId block,
                                       ValueId id) {
    return match_rotate_impl(function, module, uses, block, id);
}

bool canonicalize_bitwise_operations(ManagedFunction& function, const hir::Module& hir_module,
                                     const Subtarget& subtarget) {
    return canonicalize_bitwise_operations_impl(function, hir_module, subtarget);
}

bool simplify_shift_counts(ManagedFunction& function, const hir::Module& hir_module, const Subtarget& subtarget) {
    // The value that a count becomes, negated or not, if that saves anything.
    const auto reduce = [&](ValueId count, unsigned width, const UseLists* uses)
        -> std::optional<std::pair<ValueId, bool>> {
        auto result = count;
        bool negated = false;
        unsigned saved = 0;
        while (const auto inner = modular_operand(function, hir_module, result, width)) {
            if (uses && result != count && uses->uses(result).size() != 1) break;
            result = inner->value;
            negated ^= inner->negated;
            saved += inner->operations;
        }
        return saved > static_cast<unsigned>(negated) ? std::optional{std::pair{result, negated}} : std::nullopt;
    };
    std::vector<ValueId> counts;
    for (const auto& block : function.blocks)
        for (const auto id : block.values)
            if (const auto& value = function.values[id.value]; modular_count(hir_module, subtarget, value, 1) &&
                reduce(value.operands[1], scalar_integer_bits(hir_module, value.type), nullptr))
                counts.push_back(value.operands[1]);
    if (counts.empty()) return false;
    std::ranges::sort(counts, {}, &ValueId::value);
    counts.erase(std::unique(counts.begin(), counts.end()), counts.end());

    const UseLists uses(function);
    bool changed = false;
    for (const auto count : counts) {
        const auto width = scalar_integer_bits(hir_module, function.values[count.value].type);
        const auto& readers = uses.uses(count);
        if (!std::ranges::all_of(readers, [&](const ValueUse& use) {
                if (use.kind != UseKind::Operand) return false;
                const auto& user = function.values[use.user->value];
                return modular_count(hir_module, subtarget, user, use.index) &&
                       scalar_integer_bits(hir_module, user.type) == width;
            })) continue;
        const auto reduced = reduce(count, width, &uses);
        if (!reduced) continue;
        auto result = reduced->first;
        const bool negated = reduced->second;
        const auto block = uses.definition_block(count);
        auto& values = function.blocks[block->value].values;
        auto at = std::ranges::find(values, count) - values.begin();
        const auto type = function.values[count.value].type;
        const auto insert = [&](ManagedValue value) {
            value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            value.location = function.values[count.value].location;
            value.inline_site = function.values[count.value].inline_site;
            value.location.moved = function.values[count.value].location.moved;
            function.values.push_back(std::move(value));
            values.insert(values.begin() + at++, function.values.back().id);
            return function.values.back().id;
        };
        const auto negate = [&] {
            ManagedValue negation;
            negation.kind = ValueKind::Unary;
            negation.unary = UnaryOperation::Negate;
            negation.type = function.values[result.value].type;
            negation.operands = {result};
            result = insert(std::move(negation));
        };
        const auto from = function.values[result.value].type;
        const auto bits = scalar_integer_bits(hir_module, from);
        // A word can be negated before its extension, which may cost nothing then.
        const bool first = negated && bits == 32;
        if (first) negate();
        if (from != type)
            result = insert(make_cast(function, hir_module, type,
                                      bits < width ? CastOperation::ZeroExtend : bits > width
                                          ? CastOperation::Truncate : CastOperation::Reinterpret, result));
        if (negated && !first) negate();
        for (const auto& use : readers) function.values[use.user->value].operands[1] = result;
        changed = true;
    }
    return changed;
}

bool narrow_bitwise_values(ManagedFunction& function,
                           hir::Module& hir_module,
                           const TargetInfo& target) {
    const bool factored =
        factor_zero_extended_bitwise_chains_impl(function, hir_module);
    const bool commuted =
        commute_masked_truncations(function, hir_module);
    const bool narrowed =
        narrow_single_use_integer_loads(function, hir_module, target);
    const bool converted =
        convert_nonnegative_integers_signed(function, hir_module);
    return factored || commuted || narrowed || converted;
}

bool eliminate_redundant_bit_masks(ManagedFunction& function, const hir::Module& module,
                                   unsigned register_bits) {
    const auto bits_of = [&](ValueId id) {
        return scalar_integer_bits(module, function.values[id.value].type);
    };
    // A sign width of N says that every bit above bit N-1 is a copy
    // of that bit, even when its value is unknown. Start with all
    // zero and sign-copy facts and lose them only on evidence from an
    // input. This proves the invariant around a PHI cycle without
    // assuming anything about an incoming value from outside the loop.
    struct Facts {
        UInt128 possible{};
        unsigned sign{1};
    };
    std::optional<UseLists> uses;
    std::vector<Facts> known;
    const auto solve = [&] {
        if (!uses) uses.emplace(function);
        known.resize(function.values.size());
        std::vector<ValueId> work;
        std::vector<bool> pending(known.size());
        const auto enqueue = [&](ValueId id) {
            if (pending[id.value] || !bits_of(id)) return;
            pending[id.value] = true;
            work.push_back(id);
        };
        for (auto b = function.blocks.rbegin(); b != function.blocks.rend(); ++b)
            for (auto i = b->values.rbegin(); i != b->values.rend(); ++i) enqueue(*i);
        while (!work.empty()) {
            const auto id = work.back();
            work.pop_back();
            pending[id.value] = false;
            const auto& value = function.values[id.value];
            const auto bits = bits_of(id);
            const auto all = mask_to(bit_not(UInt128{}), bits);
            Facts next{all, bits};
            const auto input = [&](unsigned i) { return known[value.operands[i].value]; };
            const auto join = [](Facts a, Facts b) {
                return Facts{bit_or(a.possible, b.possible), std::max(a.sign, b.sign)};
            };
            if (value.kind == ValueKind::ConstantInteger) {
                next.possible = {value.integer, value.integer_high};
                while (next.sign > 1 && bit(next.possible, next.sign - 1) == bit(next.possible, next.sign - 2))
                    --next.sign;
            } else if (value.kind == ValueKind::Cast && value.operands.size() == 1 &&
                       bits_of(value.operands[0]) != 0) {
                const auto width = bits_of(value.operands[0]);
                if (value.cast == CastOperation::Truncate || value.cast == CastOperation::Reinterpret) {
                    next = input(0);
                } else if (value.cast == CastOperation::ZeroExtend) {
                    next = {input(0).possible, width + 1};
                } else if (value.cast == CastOperation::SignExtend) {
                    next = input(0);
                    if (bit(next.possible, width - 1))
                        next.possible = bit_or(next.possible, bit_not(mask_to(all, width)));
                }
            } else if (value.kind == ValueKind::Binary && value.operands.size() == 2 &&
                       bits_of(value.operands[0]) == bits) {
                switch (value.binary) {
                case BinaryOperation::BitAnd:
                case BinaryOperation::BitOr:
                case BinaryOperation::BitXor:
                    next = join(input(0), input(1));
                    if (value.binary == BinaryOperation::BitAnd)
                        next.possible = bit_and(input(0).possible, input(1).possible);
                    break;
                case BinaryOperation::ShiftLeft:
                case BinaryOperation::ShiftRightLogical:
                case BinaryOperation::ShiftRightArithmetic: {
                    const auto& amount = function.values[value.operands[1].value];
                    if (amount.kind != ValueKind::ConstantInteger || amount.integer_high || amount.integer >= bits) break;
                    const auto shift = static_cast<unsigned>(amount.integer);
                    const auto source = input(0);
                    next.possible = value.binary == BinaryOperation::ShiftLeft
                        ? shift_left(source.possible, shift) : shift_right(source.possible, shift);
                    if (value.binary == BinaryOperation::ShiftRightArithmetic) {
                        next.sign = std::max(source.sign, shift + 1) - shift;
                        if (bit(source.possible, bits - 1))
                            next.possible = bit_or(next.possible, bit_not(shift_right(all, shift)));
                    }
                    break;
                }
                default: break;
                }
            } else if (value.kind == ValueKind::Select && value.operands.size() == 3) {
                next = join(input(1), input(2));
            } else if (value.kind == ValueKind::Phi && !value.incoming.empty()) {
                next = {};
                for (const auto& incoming : value.incoming) next = join(next, known[incoming.value.value]);
            }
            next.possible = bit_and(next.possible, all);
            next.sign = std::min(next.sign, bits);
            auto& old = known[id.value];
            if (old.possible == next.possible && old.sign == next.sign) continue;
            old = next;
            for (const auto& use : uses->uses(id))
                if (use.user) enqueue(*use.user);
        }
    };
    const auto facts = [&](ValueId id) {
        if (known.empty()) solve();
        return known[id.value];
    };
    ValueReplacements replacements;
    bool changed = false;
    // A comparison of two narrow integers needs neither extension.
    const auto compared_narrow = [&](ValueId extension, unsigned narrow) {
        if (!uses) uses.emplace(function);
        const auto& readers = uses->uses(extension);
        return !readers.empty() && std::ranges::all_of(readers, [&](const ValueUse& use) {
            if (use.kind != UseKind::Operand) return false;
            const auto& test = function.values[use.user->value];
            if (test.kind != ValueKind::Binary || !is_comparison(test.binary)) return false;
            const auto& other = function.values[test.operands[1U - use.index].value];
            return other.kind == ValueKind::Cast && other.cast == CastOperation::ZeroExtend &&
                   bits_of(other.operands.front()) == narrow;
        });
    };
    for (auto& value : function.values) {
        // An extension of the low bits of a value that has no others.
        if (value.kind == ValueKind::Cast && !value.rare->patch_sink &&
            (value.cast == CastOperation::ZeroExtend || value.cast == CastOperation::SignExtend)) {
            const auto& cut = function.values[value.operands.front().value];
            const auto bits = bits_of(value.id), narrow = bits_of(cut.id);
            if (cut.kind != ValueKind::Cast || cut.cast != CastOperation::Truncate || cut.rare->patch_sink ||
                !bits || !narrow || !bits_of(cut.operands.front())) continue;
            const auto source = cut.operands.front();
            const bool sign = value.cast == CastOperation::SignExtend;
            const auto low = mask_to(bit_not(UInt128{}), narrow - sign);
            const auto input = facts(source);
            if (bit_and(input.possible, bit_not(low)) != UInt128{} && !(sign && input.sign <= narrow)) continue;
            if (compared_narrow(value.id, narrow)) continue;
            if (function.values[source.value].type == value.type) {
                replacements.add(value.id, source);
                continue;
            }
            value.cast = bits_of(source) < bits ? value.cast
                         : bits_of(source) > bits ? CastOperation::Truncate : CastOperation::Reinterpret;
            value.operands = {source};
            changed = true;
            continue;
        }
        if (value.kind != ValueKind::Binary || value.binary != BinaryOperation::BitAnd ||
            value.operands.size() != 2 || bits_of(value.id) == 0) continue;
        for (unsigned side = 0; side < 2; ++side) {
            const auto& mask = function.values[value.operands[side].value];
            if (mask.kind != ValueKind::ConstantInteger) continue;
            const auto source = value.operands[1U - side];
            if (bit_and(facts(source).possible, bit_not(UInt128{mask.integer, mask.integer_high})) == UInt128{}) {
                replacements.add(value.id, source);
                break;
            }
        }
    }
    replacements.apply(function);
    if (!replacements.empty()) {
        changed = true;
        uses.reset();
    }
    // A value without a sign is above zero unless it is zero. Equality reads
    // neither carry nor sign, and an extension before it tells nothing more.
    for (auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.values.size(); ++i) {
            using B = BinaryOperation;
            const auto id = block.values[i];
            const auto& test = function.values[id.value];
            if (test.kind != ValueKind::Binary || !is_comparison(test.binary) || test.rare->patch_sink) continue;
            const bool less = test.binary == B::SignedLess || test.binary == B::UnsignedLess;
            const bool at_most = test.binary == B::SignedLessEqual || test.binary == B::UnsignedLessEqual;
            const bool above = test.binary == B::SignedGreater || test.binary == B::UnsignedGreater;
            const bool at_least = test.binary == B::SignedGreaterEqual || test.binary == B::UnsignedGreaterEqual;
            const auto& bound = function.values[test.operands[1].value];
            if ((!less && !at_most && !above && !at_least) || bound.kind != ValueKind::ConstantInteger ||
                bound.integer_high || bound.integer != (less || at_least ? 1U : 0U)) continue;
            auto source = test.operands[0];
            const auto bits = bits_of(source);
            const bool sign = test.binary == B::SignedLess || test.binary == B::SignedLessEqual ||
                              test.binary == B::SignedGreater || test.binary == B::SignedGreaterEqual;
            if (!bits || bits > register_bits || (sign && bit(facts(source).possible, bits - 1))) continue;
            if (!uses) uses.emplace(function);
            const auto& extension = function.values[source.value];
            if (extension.kind == ValueKind::Cast && extension.cast == CastOperation::ZeroExtend &&
                bits_of(extension.operands.front()) && uses->uses(source).size() == 1)
                source = extension.operands.front();
            changed = true;
            if (less || at_most) {
                auto& result = function.values[id.value];
                result.kind = ValueKind::Unary;
                result.unary = UnaryOperation::IsZero;
                result.operands = {source};
                continue;
            }
            auto zero = bound;
            zero.id = {static_cast<std::uint32_t>(function.values.size())};
            zero.type = function.values[source.value].type;
            zero.integer = 0;
            zero.location = test.location;
            zero.inline_site = test.inline_site;
            auto& result = function.values[id.value];
            result.binary = B::NotEqual;
            result.operands = {source, zero.id};
            block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(i++), zero.id);
            function.values.push_back(std::move(zero));
        }
    }
    return changed;
}

void clear_known_bits(ManagedModule& module, const hir::Module& hir, const Subtarget& subtarget,
                      const CompilerOptions& options) {
    if (!options.tree_bit_ccp) return;
    run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
        auto& function = module.functions[index];
        if (!eliminate_redundant_bit_masks(function, hir, function.processor(subtarget).integer_register_bits())) return;
        remove_dead_values(function, hir, options.floating_environment);
        refresh_debug_bindings(function);
    });
}

bool factor_zero_extended_bitwise_chains(
    ManagedFunction& function, const hir::Module& hir_module) {
    return factor_zero_extended_bitwise_chains_impl(function, hir_module);
}

void ValueReplacements::add(ValueId from, ValueId to) {
    to = resolve(to);
    if (to != from) targets_[from.value] = to;
}

ValueId ValueReplacements::resolve(ValueId id) {
    auto target = id;
    for (auto found = targets_.find(target.value); found != targets_.end();
         found = targets_.find(target.value))
        target = found->second;
    for (auto found = targets_.find(id.value); found != targets_.end();
         found = targets_.find(id.value)) {
        id = found->second;
        found->second = target;
    }
    return target;
}

void ValueReplacements::rewrite(ManagedValue& value) {
    if (targets_.empty()) return;
    for (auto& operand : value.operands) operand = resolve(operand);
    for (auto& argument : value.call_arguments)
        if (argument.value) argument.value = resolve(*argument.value);
    for (auto& incoming : value.incoming) incoming.value = resolve(incoming.value);
}

void ValueReplacements::apply(ManagedFunction& function) {
    if (targets_.empty()) return;
    for (auto& value : function.values) rewrite(value);
    for (auto& block : function.blocks)
        if (block.terminator.value) block.terminator.value = resolve(*block.terminator.value);
    for (auto& binding : function.debug_bindings)
        if (binding.value) binding.value = resolve(*binding.value);
}

std::vector<BlockId> definition_order(const ManagedFunction& function) {
    std::vector<BlockId> order;
    std::vector<bool> seen(function.blocks.size());
    std::vector<std::pair<BlockId, std::size_t>> stack{{function.entry, 0}};
    seen[function.entry.value] = true;
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = function.blocks[block.value].terminator.successors;
        if (next < successors.size()) {
            const auto successor = successors[next++];
            if (!seen[successor.value]) {
                seen[successor.value] = true;
                stack.push_back({successor, 0});
            }
            continue;
        }
        order.push_back(block);
        stack.pop_back();
    }
    std::ranges::reverse(order);
    for (const auto& block : function.blocks)
        if (!seen[block.id.value]) order.push_back(block.id);
    return order;
}

void compact_managed_values(ManagedFunction& function) {
    auto& values = function.values;
    std::vector<std::optional<ValueId>> remap(values.size());
    for (const auto& block : function.blocks)
        for (const auto id : block.values) remap[id.value] = id;

    // Keep value order. The destination never passes the source, so
    // operands can stay in their original allocations throughout.
    std::size_t kept = 0;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (!remap[index]) continue;
        const ValueId id{static_cast<std::uint32_t>(kept)};
        remap[index] = id;
        if (kept != index) values[kept] = std::move(values[index]);
        values[kept++].id = id;
    }
    values.resize(kept);
    if (values.capacity() > kept + kept / 2) values.shrink_to_fit();
    if (kept == remap.size()) {
        remap_debug_values(function, remap);
        return;
    }
    const auto map = [&](ValueId id) {
        return *remap[id.value];
    };
    for (auto& value : values) {
        for (auto& operand : value.operands) operand = map(operand);
        for (auto& argument : value.call_arguments) {
            if (argument.value) argument.value = map(*argument.value);
        }
        for (auto& incoming : value.incoming) {
            incoming.value = map(incoming.value);
        }
    }
    for (auto& effect : function.effects) {
        if (effect.operation) effect.operation = map(*effect.operation);
    }
    for (auto& block : function.blocks) {
        for (auto& value : block.values) value = map(value);
        if (block.terminator.value) {
            block.terminator.value = map(*block.terminator.value);
        }
    }
    for (auto& parameter : function.parameters) parameter = map(parameter);
    remap_debug_values(function, remap);
}

bool same_operation(const ManagedValue& a, const ManagedValue& b) {
    return a.kind == b.kind && a.type == b.type && a.integer == b.integer && a.integer_high == b.integer_high &&
        a.slot == b.slot && a.object == b.object && a.callee == b.callee && a.call_signature == b.call_signature &&
        a.label == b.label && a.unary == b.unary && a.binary == b.binary && a.cast == b.cast &&
        a.intrinsic == b.intrinsic && a.memory_alignment == b.memory_alignment && a.bound == b.bound &&
        a.rare->lanes16 == b.rare->lanes16 && a.rare->lanes24 == b.rare->lanes24;
}

// Compare complete blocks before promotion, allowing only block-local
// renaming. A cell has the same identity on every path, even if different
// definitions reach it. A value defined outside must be the same SSA value.
static bool same_dispatch_block(const ManagedFunction& f, const hir::Module& module,
                                const UseLists& uses, const ManagedBlock& a, const ManagedBlock& b) {
    if (a.values.size() != b.values.size() || a.terminator.kind != b.terminator.kind ||
        a.terminator.successors != b.terminator.successors || !a.probes.empty() ||
        !b.probes.empty() || b.id == f.entry || a.id == f.entry ||
        a.terminator.inline_site != b.terminator.inline_site) return false;
    std::unordered_map<std::uint32_t, ValueId> renamed;
    const auto same = [&](ValueId left, ValueId right) {
        const auto it = renamed.find(left.value);
        return it == renamed.end() ? left == right && uses.definition_block(left) != a.id &&
                                     uses.definition_block(right) != b.id
                                   : it->second == right;
    };
    for (std::size_t i = 0; i < a.values.size(); ++i) {
        const auto& x = f.values[a.values[i].value];
        const auto& y = f.values[b.values[i].value];
        if (!same_operation(x, y) || x.type_classes != y.type_classes ||
            x.access_record != y.access_record || x.access_offset != y.access_offset ||
            x.access_begin != y.access_begin || x.access_end != y.access_end ||
            x.rare->patch_sink || y.rare->patch_sink || x.rare->patch_id || y.rare->patch_id || x.call_probe || y.call_probe ||
            x.is_volatile_access || y.is_volatile_access || x.bit_field_region || y.bit_field_region ||
            x.lane_access || y.lane_access || x.inline_site != y.inline_site ||
            !std::ranges::equal(x.operands, y.operands, same) ||
            std::ranges::any_of(uses.uses(x.id), [&](const ValueUse& use) {
                return use.block != a.id || use.kind == UseKind::PhiIncoming;
            }) || std::ranges::any_of(uses.uses(y.id), [&](const ValueUse& use) {
                return use.block != b.id || use.kind == UseKind::PhiIncoming;
            })) return false;
        switch (x.kind) {
        case ValueKind::ConstantInteger: case ValueKind::GlobalAddress:
        case ValueKind::IndexedAddress: case ValueKind::IndexedLoad:
        case ValueKind::Unary: case ValueKind::Binary: case ValueKind::Cast:
        case ValueKind::Load: case ValueKind::Store: case ValueKind::PointerLoad:
            break;
        case ValueKind::Call:
            if (!x.callee || x.callee != y.callee || x.must_tail || y.must_tail ||
                module.function(*x.callee).returns_twice() ||
                !std::ranges::equal(x.call_arguments, y.call_arguments,
                    [&](const CallArgument& l, const CallArgument& r) {
                        return l.type == r.type && l.value && r.value && !l.cell && !r.cell &&
                            !l.unnamed && !r.unnamed && !l.in_memory && !r.in_memory &&
                            !l.native_piece_count && !r.native_piece_count && same(*l.value, *r.value);
                    })) return false;
            break;
        default:
            return false;
        }
        renamed.emplace(x.id.value, y.id);
    }
    return !a.terminator.value || same(*a.terminator.value, *b.terminator.value);
}

// Share a common fetch, then the identical call arms leading to it. Leave
// labeled blocks and joins requiring different incoming values alone.
static bool merge_dispatch_tails(ManagedFunction& f, const hir::Module& module,
                                 std::span<const BlockId> branches) {
    const UseLists uses(f);
    std::vector<bool> labeled(f.blocks.size());
    for (const auto& label : f.labels) labeled[label.block.value] = true;
    const auto mergeable = [&](const ManagedBlock& into, const ManagedBlock& from) {
        return !labeled[into.id.value] && !labeled[from.id.value] &&
            same_dispatch_block(f, module, uses, into, from);
    };
    auto& dispatch = f.blocks[branches.front().value];
    for (const auto id : branches.subspan(1))
        if (!mergeable(dispatch, f.blocks[id.value])) return false;
    const auto redirect = [&](ManagedBlock& into, const ManagedBlock& from) {
        for (const auto pred : from.predecessors) {
            auto& term = f.blocks[pred.value].terminator;
            std::ranges::replace(term.successors, from.id, into.id);
            if (std::ranges::find(into.predecessors, pred) != into.predecessors.end()) continue;
            into.predecessors.push_back(pred);
            f.effects[into.effect.value].incoming.push_back({pred, term.effect});
        }
    };
    for (const auto id : branches.subspan(1)) redirect(dispatch, f.blocks[id.value]);
    std::optional<BlockId> call;
    for (const auto pred : dispatch.predecessors) {
        const auto& arm = f.blocks[pred.value];
        if (arm.terminator.kind != TerminatorKind::Branch ||
            !std::ranges::any_of(arm.values, [&](ValueId id) {
                return f.values[id.value].kind == ValueKind::Call;
            })) continue;
        if (!call) call = pred;
        else if (mergeable(f.blocks[call->value], arm)) redirect(f.blocks[call->value], arm);
    }
    prune_unreachable_blocks(f);
    return true;
}

// The value of a local label names the instruction at the target, so the
// indirect edges cannot run different phi copies. Join the dispatches while
// locals still have cells. Promotion can then put copies on the direct edges.
bool join_indirect_branches(ManagedFunction& function, hir::Module& module,
                            const CompilerOptions& options) {
    if (function.labels.empty() || module.function(function.source).naked ||
        std::ranges::any_of(function.labels, [&](const ManagedLabel& label) {
            return label.external || module.label(label.label).is_global;
        })) return false;
    std::vector<BlockId> branches;
    for (const auto& block : function.blocks)
        if (block.terminator.kind == TerminatorKind::IndirectBranch)
            branches.push_back(block.id);
    if (branches.size() < 2) return false;
    const auto& first = function.blocks[branches.front().value];
    const auto& targets = first.terminator.successors;
    if (targets.empty() || std::ranges::any_of(branches, [&](auto id) {
            return function.blocks[id.value].terminator.successors != targets;
        })) return false;
    bool mixed = false;
    for (const auto id : targets) {
        const auto& target = function.blocks[id.value];
        mixed |= target.predecessors.size() != branches.size();
        if (id == function.entry ||
            std::ranges::any_of(target.values, [&](ValueId v) {
                return function.values[v.value].kind == ValueKind::Phi;
            })) return false;
    }
    // A direct edge (including fallthrough between handlers) can bring
    // another value to a target. Give the label its own entry below, so
    // promotion can place the copies after the indirect jump. Keeping
    // locals in registers pays even with a single shared dispatch site.
    if (!mixed && options.tree_tail_merge) {
        if (options.tree_dce) remove_dead_values(function, module, options.floating_environment);
        if (merge_dispatch_tails(function, module, branches)) return true;
    }

    // A target read from a const table keeps the qualifier, one from a
    // variable has none. The join has one type.
    const auto type_of = [&](BlockId id) { return function.values[function.blocks[id.value].terminator.value->value].type; };
    if (std::ranges::any_of(branches, [&](auto id) { return type_of(id) != type_of(branches.front()); })) {
        for (const auto id : branches) {
            const auto plain = module.unqualified(type_of(id));
            if (type_of(id) == plain) continue;
            auto& block = function.blocks[id.value];
            ManagedValue cast;
            cast.id = {static_cast<std::uint32_t>(function.values.size())};
            cast.kind = ValueKind::Cast;
            cast.cast = CastOperation::Reinterpret;
            cast.type = plain;
            cast.location = block.terminator.location;
            cast.operands = {*block.terminator.value};
            block.values.push_back(cast.id);
            block.terminator.value = cast.id;
            function.values.push_back(std::move(cast));
        }
    }

    ManagedBlock join;
    join.id = {static_cast<std::uint32_t>(function.blocks.size())};
    join.location = first.terminator.location;
    join.predecessors = branches;
    join.terminator = first.terminator;
    ManagedValue address;
    address.id = {static_cast<std::uint32_t>(function.values.size())};
    address.kind = ValueKind::Phi;
    address.type = function.values[first.terminator.value->value].type;
    address.location = join.location;
    join.values = {address.id};
    join.terminator.value = address.id;
    ManagedEffect effect;
    effect.id = {static_cast<std::uint32_t>(function.effects.size())};
    effect.kind = EffectKind::Phi;
    effect.location = join.location;
    join.effect = join.terminator.effect = effect.id;
    for (const auto id : branches) {
        auto& term = function.blocks[id.value].terminator;
        address.incoming.push_back({id, *term.value});
        effect.incoming.push_back({id, term.effect});
        term.kind = TerminatorKind::Branch;
        term.value.reset();
        term.successors = {join.id};
    }
    const auto dispatch = join.id;
    for (const auto id : join.terminator.successors) {
        auto& target = function.blocks[id.value];
        auto& incoming = function.effects[target.effect.value].incoming;
        if (target.predecessors.size() == branches.size()) {
            target.predecessors = {dispatch};
            incoming = {{dispatch, effect.id}};
            continue;
        }
        const auto redirected = [&](BlockId pred) {
            const auto& term = function.blocks[pred.value].terminator;
            return term.kind == TerminatorKind::Branch && term.successors.front() == dispatch;
        };
        std::erase_if(target.predecessors, redirected);
        std::erase_if(incoming, [&](auto edge) { return redirected(edge.predecessor); });
        target.predecessors.push_back(dispatch);
        incoming.push_back({dispatch, effect.id});
    }
    function.blocks.push_back(std::move(join));
    function.effects.push_back(std::move(effect));
    function.values.push_back(std::move(address));
    if (mixed) for (auto& label : function.labels) {
        const auto& preds = function.blocks[label.block.value].predecessors;
        if (preds.size() > 1 && std::ranges::find(preds, dispatch) != preds.end())
            label.block = insert_edge_block(function, dispatch, label.block);
    }
    return true;
}

BlockId join_predecessors(ManagedFunction& function, BlockId header, std::span<const BlockId> members) {
    const auto joins = [&](BlockId block) { return std::ranges::find(members, block) != members.end(); };
    const BlockId id{static_cast<std::uint32_t>(function.blocks.size())};
    ManagedBlock join;
    join.id = id;
    join.location = function.blocks[members.front().value].terminator.location;
    ManagedEffect effect;
    effect.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
    effect.location = join.location;
    effect.kind = EffectKind::Phi;
    auto& incoming_effects = function.effects[function.blocks[header.value].effect.value].incoming;
    for (const auto& incoming : incoming_effects)
        if (joins(incoming.predecessor)) effect.incoming.push_back(incoming);
    std::erase_if(incoming_effects, [&](const EffectIncoming& incoming) { return joins(incoming.predecessor); });
    incoming_effects.push_back({id, effect.id});
    for (const auto value : function.blocks[header.value].values) {
        if (function.values[value.value].kind != ValueKind::Phi) continue;
        auto merged = function.values[value.value];
        erase_if(merged.incoming, [&](const PhiIncoming& incoming) { return !joins(incoming.predecessor); });
        auto carried = merged.incoming.front().value;
        if (!std::ranges::all_of(merged.incoming, [&](const PhiIncoming& incoming) {
                return incoming.value == carried;
            })) {
            carried = merged.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            join.values.push_back(carried);
            function.values.push_back(std::move(merged));
        }
        auto& incoming = function.values[value.value].incoming;
        erase_if(incoming, [&](const PhiIncoming& from) { return joins(from.predecessor); });
        incoming.push_back({id, carried});
    }
    auto& entries = function.blocks[header.value].predecessors;
    std::ranges::copy_if(entries, std::back_inserter(join.predecessors), joins);
    std::erase_if(entries, joins);
    entries.push_back(id);
    for (const auto member : members)
        std::ranges::replace(function.blocks[member.value].terminator.successors, header, id);
    join.effect = effect.id;
    join.terminator = {TerminatorKind::Branch, join.location, std::nullopt, {header}, effect.id};
    function.effects.push_back(std::move(effect));
    function.blocks.push_back(std::move(join));
    return id;
}

bool sink_header_values(ManagedFunction& function, const hir::Module& module,
                        const floating::Environment& environment) {
    const DominatorTree dominators(function);
    const LoopForest loops(function, dominators);
    if (loops.loops().empty()) return false;
    const UseLists uses(function);
    std::vector<std::optional<BlockId>> moved(function.values.size());
    bool changed = false;
    for (const auto& loop : loops.loops()) {
        const auto header = loop.header;
        const auto& branch = function.blocks[header.value].terminator;
        if (branch.kind != TerminatorKind::ConditionalBranch || branch.successors[0] == branch.successors[1] ||
            loop.blocks.contains(branch.successors[0].value) == loop.blocks.contains(branch.successors[1].value)) continue;
        const auto values = function.blocks[header.value].values;
        for (auto at = values.rbegin(); at != values.rend(); ++at) {
            const auto id = *at;
            const auto& value = function.values[id.value];
            // Arithmetic stays: its flags may decide the test, and its operands
            // would live longer. The step of a pointer stays with the access
            // that can take it.
            if ((value.kind != ValueKind::IndexedAddress && value.kind != ValueKind::Cast) || value.rare->patch_sink ||
                uses.uses(id).empty() || traps_in_place(value, function, module, environment) ||
                std::ranges::any_of(uses.uses(id), [&](const ValueUse& use) {
                    return use.user && function.values[use.user->value].kind == ValueKind::Phi &&
                        std::ranges::find(values, *use.user) != values.end();
                })) continue;
            // The low half of a wide counter costs nothing: the readers on
            // either side take their own.
            if (value.kind == ValueKind::Cast && value.cast == CastOperation::Truncate) {
                for (const auto successor : std::vector(branch.successors)) {
                    if (function.blocks[successor.value].predecessors.size() != 1 || successor == header) continue;
                    std::optional<ValueId> copy;
                    for (const auto& use : uses.uses(id)) {
                        const auto block = use.user && moved[use.user->value] ? *moved[use.user->value] : use.block;
                        if (!dominators.dominates(successor, block) ||
                            (use.kind == UseKind::PhiIncoming && block == successor)) continue;
                        if (!copy) {
                            auto low = function.values[id.value];
                            copy = low.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                            low.location.moved = true;
                            function.values.push_back(std::move(low));
                            auto& into = function.blocks[successor.value].values;
                            into.insert(std::ranges::find_if(into, [&](ValueId other) {
                                return function.values[other.value].kind != ValueKind::Phi;
                            }), *copy);
                        }
                        rewrite_recorded_use(function, use, id, *copy);
                        changed = true;
                    }
                }
                continue;
            }
            const auto next = std::ranges::find_if(branch.successors, [&](BlockId successor) {
                return function.blocks[successor.value].predecessors.size() == 1 && successor != header &&
                    std::ranges::all_of(uses.uses(id), [&](const ValueUse& use) {
                        const auto block = use.user && moved[use.user->value] ? *moved[use.user->value] : use.block;
                        return dominators.dominates(successor, block) && !(use.kind == UseKind::PhiIncoming && block == successor);
                    });
            });
            if (next == branch.successors.end()) continue;
            std::erase(function.blocks[header.value].values, id);
            auto& into = function.blocks[next->value].values;
            into.insert(std::ranges::find_if(into, [&](ValueId other) {
                return function.values[other.value].kind != ValueKind::Phi;
            }), id);
            moved[id.value] = *next;
            function.values[id.value].location.moved = true;
            changed = true;
        }
    }
    return changed;
}

bool rotate_guarded_loops(ManagedFunction& function,
                          const hir::Module& hir_module, bool size_goal,
                          const floating::Environment& environment,
                          bool load_scheduling, const RotationPrice& price) {
    // A rotation preserves dominance: every entry still goes through the
    // old header, and the new latch edges shortcut paths through it. Its
    // new loop has a conditional latch and cannot itself rotate again.
    const auto budget = function.blocks.size();
    std::size_t rotations = 0;
    while (rotations < budget) {
        const DominatorTree dominators(function);
        const LoopForest loops(function, dominators);
        const UseLists uses(function);
        DominatingEdgeIndex edges;
        const auto before = rotations;
        // Unreachable predecessors can carry reads without SSA dominance.
        const bool reachable = std::all_of(function.blocks.begin(), function.blocks.end(),
            [&](const auto& block) { return dominators.reachable(block.id); });
        bool rejected = false;
        std::optional<BlockId> previous_header, previous_exit;
        for (const auto& loop : loops.loops()) {
            // Continue through independent loops in dominance order. An
            // earlier loop cannot gain a use of a later header's values.
            // Any new operands reaching the later loop are defined outside
            // it. Both kinds of use-list query thus retain their answers.
            const bool isolated = !loop.parent && loop.children.empty();
            if (previous_header && (!isolated || !loop.preheader ||
                !dominators.dominates(*previous_header, *loop.preheader) ||
                !dominators.dominates(*previous_exit, *loop.preheader))) break;
            if (!rotate_one_guarded_loop(function, hir_module, loop, dominators, uses,
                                         size_goal, environment, load_scheduling, edges, price)) {
                if (previous_header) break;
                rejected = true;
                continue;
            }
            ++rotations;
            // Revisit earlier rejections and overlapping loops in their
            // original priority order after an edit.
            if (rejected || !isolated || !reachable || rotations == budget) break;
            previous_header = loop.header;
            for (const auto next : function.blocks[loop.header.value].terminator.successors)
                if (!loop.blocks.contains(next.value)) previous_exit = next;
        }
        if (before == rotations) break;
    }
    return rotations != 0;
}

bool merge_label_entries(ManagedFunction& function) {
    std::vector<bool> labeled(function.blocks.size()), external(function.blocks.size());
    for (const auto& label : function.labels) {
        labeled[label.block.value] = true;
        if (label.external) external[label.block.value] = true;
    }
    bool changed = false;
    for (auto& target : function.blocks) {
        if (target.id == function.entry || target.predecessors.empty() ||
            std::ranges::any_of(target.values, [&](ValueId id) {
                return function.values[id.value].kind == ValueKind::Phi;
            })) continue;
        std::optional<BlockId> dispatch;
        if (!std::ranges::all_of(target.predecessors, [&](BlockId id) {
                const auto& entry = function.blocks[id.value];
                if (!labeled[id.value] || external[id.value] || id == target.id || id == function.entry ||
                    !entry.values.empty() || entry.predecessors.size() != 1 ||
                    function.blocks[entry.predecessors.front().value].terminator.kind != TerminatorKind::IndirectBranch)
                    return false;
                if (!dispatch) dispatch = entry.predecessors.front();
                return *dispatch == entry.predecessors.front();
            })) continue;
        const auto entry = [&](BlockId id) {
            return std::ranges::find(target.predecessors, id) != target.predecessors.end();
        };
        auto& jump = function.blocks[dispatch->value].terminator;
        *std::ranges::find_if(jump.successors, entry) = target.id;
        std::erase_if(jump.successors, entry);
        for (auto& label : function.labels) if (entry(label.block)) label.block = target.id;
        for (const auto id : target.predecessors) function.blocks[id.value].predecessors.clear();
        target.predecessors = {*dispatch};
        function.effects[target.effect.value].incoming = {{*dispatch, jump.effect}};
        labeled[target.id.value] = true;
        changed = true;
    }
    if (changed) prune_unreachable_blocks(function);
    return changed;
}

bool eliminate_forwarding_blocks(ManagedFunction& function) {
    // The first removal sees the function as given, unreachable blocks
    // included, and compaction then drops every unreachable block. After
    // that a removal detaches only its own block, so the rest share one
    // compaction.
    if (ForwardingSweep(function).run(1) == 0)
        return false;
    prune_unreachable_blocks(function);
    if (ForwardingSweep(function).run(std::numeric_limits<std::size_t>::max()) != 0)
        prune_unreachable_blocks(function);
    return true;
}

namespace {

// Whether the header tests a counter that each of several latches steps
// alike, with a plain branch back.
bool shares_counter(const ManagedFunction& function, const NaturalLoop& loop) {
    const auto& test = function.blocks[loop.header.value].terminator;
    if (loop.latches.size() < 2 || test.kind != TerminatorKind::ConditionalBranch) return false;
    const auto latch = [&](BlockId block) { return std::ranges::find(loop.latches, block) != loop.latches.end(); };
    if (!std::ranges::all_of(loop.latches, [&](BlockId block) {
            const auto& branch = function.blocks[block.value].terminator;
            return branch.kind != TerminatorKind::IndirectBranch &&
                   std::ranges::count(branch.successors, loop.header) == 1;
        })) return false;
    return std::ranges::any_of(function.values[test.value->value].operands, [&](ValueId id) {
        const auto& counter = function.values[id.value];
        if (counter.kind != ValueKind::Phi) return false;
        std::optional<ValueId> next;
        for (const auto& incoming : counter.incoming) {
            if (!latch(incoming.predecessor)) continue;
            if (next && *next != incoming.value) return false;
            next = incoming.value;
        }
        return next.has_value();
    });
}

// `while (n-- > 0)` steps its counter beside the test, which reads the old
// value, so both stay live. Steps that only the passes read, and code after
// the test that a copy can serve, move into the body, to its end if only
// the next pass reads them. BEFORE_USES moves those that the body reads too.
bool sink_header_steps(ManagedFunction& function, const hir::Module& module,
                       const floating::Environment& environment, const NaturalLoop& loop,
                       const DominatorTree& dominators, const UseLists& uses, bool before_uses) {
    const auto header = loop.header;
    const auto& test = function.blocks[header.value].terminator;
    if (test.kind != TerminatorKind::ConditionalBranch || test.successors[0] == test.successors[1]) return false;
    const bool first = loop.blocks.contains(test.successors[0].value);
    const auto body = test.successors[first ? 0 : 1];
    const auto exit = test.successors[first ? 1 : 0];
    const auto entered_from_test = [&](BlockId block) {
        return function.blocks[block.value].predecessors.size() == 1 &&
               std::ranges::none_of(function.labels, [&](const ManagedLabel& label) { return label.block == block; });
    };
    if (body == header || !loop.blocks.contains(body.value) || loop.blocks.contains(exit.value) ||
        !entered_from_test(body)) return false;
    const auto fixed = [&](ValueId id) {
        const auto block = uses.definition_block(id);
        return function.values[id.value].kind == ValueKind::ConstantInteger ||
               !block || !loop.blocks.contains(block->value);
    };
    const auto carried = [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::Phi && uses.definition_block(id) == header;
    };
    std::vector<std::pair<ValueId, bool>> steps;
    std::vector<std::pair<ValueId, ValueUse>> copied;
    for (const auto id : function.blocks[header.value].values) {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Binary || scalar_integer_bits(module, value.type) == 0 ||
            (value.binary != BinaryOperation::Add && value.binary != BinaryOperation::Subtract) ||
            !carried(value.operands[0]) || !fixed(value.operands[1]) ||
            traps_in_place(value, function, module, environment)) continue;
        std::vector<ValueUse> after;
        bool read = false;
        const bool moves = std::ranges::all_of(uses.uses(id), [&](const ValueUse& use) {
            if (dominators.dominates(body, use.block)) {
                read |= use.kind != UseKind::PhiIncoming || uses.definition_block(*use.user) != header;
                return true;
            }
            if (!entered_from_test(exit) || !dominators.dominates(exit, use.block)) return false;
            after.push_back(use);
            return true;
        });
        // Several latches share no end.
        read |= loop.latches.size() != 1;
        if (!moves || (read && !before_uses)) continue;
        steps.emplace_back(id, read);
        for (const auto& use : after) copied.emplace_back(id, use);
    }
    if (steps.empty()) return false;
    const auto place = [&](BlockId block, ValueId id) {
        auto& values = function.blocks[block.value].values;
        const auto at = std::ranges::find_if(values, [&](ValueId other) {
            return function.values[other.value].kind != ValueKind::Phi;
        });
        values.insert(at, id);
    };
    for (const auto& [id, read] : steps | std::views::reverse) {
        std::erase(function.blocks[header.value].values, id);
        if (read) place(body, id);
        else function.blocks[loop.latches.front().value].values.push_back(id);
        std::optional<ValueId> copy;
        for (const auto& [step, use] : copied) {
            if (step != id) continue;
            if (!copy) {
                auto value = function.values[id.value];
                copy = value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                function.values.push_back(std::move(value));
                place(exit, *copy);
            }
            switch (use.kind) {
            case UseKind::Operand: function.values[use.user->value].operands[use.index] = *copy; break;
            case UseKind::CallArgument: function.values[use.user->value].call_arguments[use.index].value = copy; break;
            case UseKind::PhiIncoming: function.values[use.user->value].incoming[use.index].value = *copy; break;
            case UseKind::Terminator: function.blocks[use.block.value].terminator.value = copy; break;
            }
        }
        // The variable takes the step on both sides of the test. No register
        // holds it in the body before the step.
        const auto rebind = [&](const DebugBinding& source, BlockId block, std::optional<ValueId> value) {
            auto binding = source;
            binding.block = block;
            binding.value = value;
            binding.after.clear();
            if (value) binding.after.push_back(*value);
            binding.before.clear();
            function.debug_bindings.push_back(std::move(binding));
        };
        for (std::size_t index = 0, count = function.debug_bindings.size(); index < count; ++index) {
            const auto binding = function.debug_bindings[index];
            if (binding.value != id || binding.block != header) continue;
            rebind(binding, exit, copy);
            if (!read) rebind(binding, loop.latches.front(), id);
            auto& moved = function.debug_bindings[index];
            moved.block = body;
            moved.before.clear();
            moved.after.clear();
            if (read) moved.after.push_back(id);
            else moved.value.reset();
        }
    }
    return true;
}

} // namespace

bool canonicalize_loops(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                        const floating::Environment& environment, const LoopForest& forest,
                        const DominatorTree& dominators, bool preheaders) {
    bool changed = false;
    // Where arithmetic sets flags, one instruction can step a counter and
    // test its old value, unless a branch on zero needs no flags.
    const auto& costs = subtarget.target().cost_model;
    const bool fused = !costs.equality_branch && !costs.count_register;
    std::optional<UseLists> uses;
    if (!fused || costs.cheaper_zero_branch) for (const auto& loop : forest.loops()) {
        if (!uses) uses.emplace(function);
        if (!sink_header_steps(function, module, environment, loop, dominators, *uses, !fused)) continue;
        uses.reset();
        changed = true;
    }
    for (const auto& loop : forest.loops()) {
        if (!shares_counter(function, loop)) continue;
        (void)join_predecessors(function, loop.header, loop.latches);
        changed = true;
    }
    // Invariant values need a block that every way into the loop passes.
    if (preheaders) for (const auto& loop : forest.loops()) {
        if (loop.preheader || dominators.root(loop.header)) continue;
        std::vector<BlockId> outside;
        for (const auto from : function.blocks[loop.header.value].predecessors)
            if (!loop.blocks.contains(from.value) && from.value < dominators.block_count()) outside.push_back(from);
        if (outside.empty() || std::ranges::any_of(outside, [&](BlockId from) {
                const auto kind = function.blocks[from.value].terminator.kind;
                return kind != TerminatorKind::Branch && kind != TerminatorKind::ConditionalBranch;
            })) continue;
        (void)join_predecessors(function, loop.header, outside);
        changed = true;
    }
    if (changed) refresh_debug_bindings(function);
    return changed;
}

namespace {

// Whether BLOCK follows the last of several comparisons of one value with
// constants, which may become a table while the blocks stay apart.
bool continues_equality_tests(const ManagedFunction& function, const ManagedBlock& block) {
    const auto tested = [&](BlockId id) -> std::optional<ValueId> {
        const auto& terminator = function.blocks[id.value].terminator;
        if (terminator.kind != TerminatorKind::ConditionalBranch) return std::nullopt;
        const auto& test = function.values[terminator.value->value];
        if (test.kind != ValueKind::Binary || test.binary != BinaryOperation::Equal ||
            function.values[test.operands[1].value].kind != ValueKind::ConstantInteger) return std::nullopt;
        return test.operands[0];
    };
    auto at = block.id;
    std::optional<ValueId> value;
    unsigned count = 0;
    // An unreachable block may follow itself.
    for (std::size_t steps = 0; steps < function.blocks.size(); ++steps) {
        const auto& predecessors = function.blocks[at.value].predecessors;
        if (predecessors.size() != 1) return false;
        const auto before = predecessors.front();
        if (function.blocks[before.value].terminator.kind == TerminatorKind::ConditionalBranch) {
            const auto found = tested(before);
            if (!found || (value && *found != *value)) return false;
            value = found;
            if (++count == 2) return true;
        }
        at = before;
    }
    return false;
}

} // namespace

bool merge_block_chains(ManagedFunction& function, ChainMerge merge,
                        std::span<const ManagedBlock> region) {
    const auto inside = [&](BlockId id) {
        return region.empty() || (id.value >= region.front().id.value && id.value <= region.back().id.value);
    };
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    // Merging keeps the dominance between the blocks that remain.
    std::optional<DominatorTree> dominators;
    const auto kept = [&](const ManagedBlock& block) {
        if (merge == ChainMerge::Tests)
            return !block.values.empty() || block.terminator.kind != TerminatorKind::ConditionalBranch;
        if (merge == ChainMerge::Returns)
            return block.terminator.kind != TerminatorKind::Return || continues_equality_tests(function, block);
        if (merge == ChainMerge::All) return false;
        if (!dominators) dominators.emplace(function);
        return std::ranges::any_of(block.terminator.successors, [&](BlockId next) {
            return dominators->dominates(next, block.id);
        });
    };
    std::vector<bool> merged(function.blocks.size());
    ValueReplacements replacements;
    std::unordered_map<std::uint32_t, EffectId> forwarded;
    for (auto& head : function.blocks) {
        while (inside(head.id) && !merged[head.id.value] &&
               head.terminator.kind == TerminatorKind::Branch &&
               head.terminator.successors.size() == 1) {
            const auto next_id = head.terminator.successors.front();
            auto& next = function.blocks[next_id.value];
            if (!inside(next_id) || next_id == head.id || next_id == function.entry ||
                labeled[next_id.value] || next.predecessors.size() != 1 || kept(next)) {
                break;
            }
            append_debug_bindings(function, head, next_id);
            for (const auto id : next.values) {
                const auto& value = function.values[id.value];
                if (value.kind == ValueKind::Phi) {
                    replacements.add(id, value.incoming.front().value);
                } else {
                    head.values.push_back(id);
                }
            }
            forwarded.emplace(next.effect.value, head.terminator.effect);
            head.probes.insert(head.probes.end(), next.probes.begin(), next.probes.end());
            head.terminator = next.terminator;
            for (const auto successor : head.terminator.successors) {
                auto& block = function.blocks[successor.value];
                std::replace(block.predecessors.begin(), block.predecessors.end(),
                             next_id, head.id);
                for (auto& incoming : function.effects[block.effect.value].incoming) {
                    if (incoming.predecessor == next_id) incoming.predecessor = head.id;
                }
                for (const auto id : block.values) {
                    for (auto& incoming : function.values[id.value].incoming) {
                        if (incoming.predecessor == next_id) {
                            incoming.predecessor = head.id;
                        }
                    }
                }
            }
            next.values.clear();
            next.predecessors.clear();
            next.terminator.kind = TerminatorKind::Unreachable;
            next.terminator.value.reset();
            next.terminator.successors.clear();
            merged[next_id.value] = true;
        }
    }
    if (forwarded.empty()) return false;
    const auto resolve = [&](EffectId effect) {
        for (auto found = forwarded.find(effect.value); found != forwarded.end();
             found = forwarded.find(effect.value)) {
            effect = found->second;
        }
        return effect;
    };
    for (auto& value : function.values) {
        if (value.effect_input) value.effect_input = resolve(*value.effect_input);
    }
    for (auto& effect : function.effects) {
        if (effect.input) effect.input = resolve(*effect.input);
        for (auto& incoming : effect.incoming) incoming.effect = resolve(incoming.effect);
    }
    for (auto& block : function.blocks) {
        block.terminator.effect = resolve(block.terminator.effect);
    }
    replacements.apply(function);
    prune_unreachable_blocks(function);
    return true;
}

bool split_joined_tests(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                        const floating::Environment& environment, FunctionAnalysisManager& analyses) {
    const auto boolean = module.builtin(BuiltinType::Bool);
    const auto joins = [&](ValueId id) {
        const auto& value = function.values[id.value];
        return value.kind == ValueKind::Binary && value.type == boolean &&
               (value.binary == BinaryOperation::BitAnd || value.binary == BinaryOperation::BitOr);
    };
    if (std::ranges::none_of(function.blocks, [&](const ManagedBlock& block) {
            return block.terminator.kind == TerminatorKind::ConditionalBranch && block.terminator.value &&
                   joins(*block.terminator.value);
        })) return false;
    const bool branches = !subtarget.select_cost({32, false, false});
    const auto& uses = analyses.uses();
    const auto& forest = analyses.loops();
    const auto count = function.blocks.size();
    std::vector<BlockId> origins; // Of the new blocks.
    // How much of ID its loop does not change: nothing, one test, or all.
    enum Fixed { None, Part, All };
    const auto fixed = [&](const auto& self, const NaturalLoop& loop, ValueId id, unsigned depth) -> Fixed {
        const auto& value = function.values[id.value];
        const auto home = uses.definition_block(id);
        if (value.kind == ValueKind::ConstantInteger || (home && !loop.blocks.contains(home->value))) return All;
        if (!depth || value.kind != ValueKind::Binary || value.type != boolean) return None;
        const auto left = self(self, loop, value.operands[0], depth - 1);
        const auto right = self(self, loop, value.operands[1], depth - 1);
        if (left == All && right == All) return All;
        return joins(id) && (left != None || right != None) ? Part : None;
    };
    const auto test = [&](ValueId id) {
        const auto& value = function.values[id.value];
        return value.kind == ValueKind::Binary && is_comparison(value.binary);
    };
    // Whether a block that tests ID computes it, if nothing else reads it. A
    // comparison from outside the loop comes along unless that would keep two
    // registers instead of one.
    const auto moves = [&](ValueId id, bool local) {
        return uses.uses(id).size() == 1 && (test(id) || joins(id)) &&
            (local || (test(id) && std::ranges::any_of(function.values[id.value].operands, [&](ValueId operand) {
                return function.values[operand.value].kind == ValueKind::ConstantInteger;
            })));
    };
    bool changed = false;
    for (std::uint32_t index = 0; index < function.blocks.size(); ++index) {
        for (;;) {
            const auto& block = function.blocks[index];
            const auto& end = block.terminator;
            const auto local = [&](ValueId id) {
                return std::ranges::find(function.blocks[index].values, id) != function.blocks[index].values.end();
            };
            if (end.kind != TerminatorKind::ConditionalBranch || !end.value || !joins(*end.value) ||
                end.successors[0] == end.successors[1] || uses.uses(*end.value).size() != 1 || !local(*end.value)) break;
            const auto joined = *end.value;
            const auto operation = function.values[joined.value].binary;
            auto first = function.values[joined.value].operands[0];
            auto second = function.values[joined.value].operands[1];
            const auto loop = forest.innermost_loop(index < count ? BlockId{index} : origins[index - count]);
            const auto left = loop ? fixed(fixed, forest.loops()[*loop], first, 3U) : None;
            const auto right = loop ? fixed(fixed, forest.loops()[*loop], second, 3U) : None;
            if (!branches && (left == right && left != Part)) break;
            // What is fixed comes first unless the other test usually decides,
            // as one for equality does.
            const auto decides = [&](ValueId id) {
                return test(id) && function.values[id.value].binary ==
                    (operation == BinaryOperation::BitAnd ? BinaryOperation::Equal : BinaryOperation::NotEqual);
            };
            if (left == All && right != All ? decides(second)
                                            : right == All && left != All ? !decides(first) : left > right)
                std::swap(first, second);
            const bool here = local(second), follows = moves(second, here);
            // The tests that only the second part reads, before what reads them.
            std::vector<ValueId> tree;
            const auto gather = [&](const auto& self, ValueId id) -> bool {
                if (test(id) && traps_in_place(function.values[id.value], function, module, environment)) return false;
                if (joins(id))
                    for (const auto operand : function.values[id.value].operands)
                        if (moves(operand, local(operand)) && !self(self, operand)) return false;
                tree.push_back(id);
                return true;
            };
            if ((here && !follows && function.values[second.value].kind != ValueKind::Phi) ||
                (follows && !gather(gather, second))) break;
            const unsigned side = operation == BinaryOperation::BitAnd ? 0U : 1U;
            const auto open = end.successors[side], common = end.successors[1U - side];
            const auto next = insert_edge_block(function, block.id, open);
            origins.push_back(index < count ? BlockId{index} : origins[index - count]);
            auto& follow = function.blocks[next.value];
            follow.terminator.kind = TerminatorKind::ConditionalBranch;
            follow.terminator.value = second;
            follow.terminator.successors = side == 0U ? std::vector{open, common} : std::vector{common, open};
            auto& lead = function.blocks[index];
            lead.terminator.value = first;
            std::erase(lead.values, joined);
            const auto move = [&](ValueId id, ManagedBlock& to) {
                std::erase(function.blocks[uses.definition_block(id)->value].values, id);
                std::erase(function.blocks[index].values, id);
                to.values.push_back(id);
            };
            for (const auto id : tree) move(id, follow);
            if (!local(first) && moves(first, false)) move(first, lead);
            // Both blocks reach the common end with the same values.
            auto& join = function.blocks[common.value];
            join.predecessors.push_back(next);
            function.effects[join.effect.value].incoming.push_back({next, follow.terminator.effect});
            for (const auto id : join.values) {
                auto& phi = function.values[id.value];
                if (phi.kind != ValueKind::Phi) continue;
                auto incoming = *std::ranges::find(phi.incoming, lead.id, &PhiIncoming::predecessor);
                incoming.predecessor = next;
                phi.incoming.push_back(incoming);
            }
            changed = true;
        }
    }
    if (changed) compact_managed_values(function);
    return changed;
}

bool repeat_comparisons(ManagedFunction& function, const hir::Module& module, const TargetInfo& target,
                        const floating::Environment& environment, FunctionAnalysisManager& analyses) {
    const bool flags = !target.cost_model.equality_branch;
    const auto boolean = module.builtin(BuiltinType::Bool);
    const auto& uses = analyses.uses();
    const std::function<bool(const ValueUse&, unsigned)> reads_flags = [&](const ValueUse& use, unsigned depth) {
        if (use.kind == UseKind::Terminator)
            return function.blocks[use.block.value].terminator.kind == TerminatorKind::ConditionalBranch;
        if (use.kind != UseKind::Operand || !flags) return false;
        const auto& reader = function.values[use.user->value];
        if (reader.kind == ValueKind::Select) return use.index == 0;
        const bool logic = reader.type == boolean &&
            (reader.kind == ValueKind::Binary
                 ? reader.binary == BinaryOperation::BitAnd || reader.binary == BinaryOperation::BitOr
                 : reader.kind == ValueKind::Unary && reader.unary == UnaryOperation::IsZero);
        const auto& next = uses.uses(reader.id);
        return logic && depth < 4 && !next.empty() && std::ranges::all_of(next, [&](const ValueUse& other) {
            return other.block == use.block && reads_flags(other, depth + 1);
        });
    };
    std::vector<unsigned> depths;
    const auto depth = [&](BlockId block) {
        if (depths.empty()) {
            depths.resize(function.blocks.size());
            for (const auto& loop : analyses.loops().loops())
                for (const auto member : loop.blocks) ++depths[member];
        }
        return depths[block.value];
    };
    std::vector<std::pair<ValueId, BlockId>> copies;
    for (std::uint32_t index = 0; index < uses.value_count(); ++index) {
        const auto& test = function.values[index];
        if (test.kind != ValueKind::Binary || !is_comparison(test.binary) || test.type != boolean ||
            traps_in_place(test, function, module, environment)) continue;
        if (!flags && test.binary != BinaryOperation::Equal && test.binary != BinaryOperation::NotEqual &&
            !hir::is_floating(module, function.values[test.operands.front().value].type)) continue;
        const auto home = uses.definition_block(test.id);
        const auto& readers = uses.uses(test.id);
        if (!home || std::ranges::all_of(readers, [&](const ValueUse& use) { return use.block == *home; }) ||
            !std::ranges::all_of(readers, [&](const ValueUse& use) {
                return reads_flags(use, 0) && depth(use.block) <= depth(*home);
            })) continue;
        for (const auto& use : readers) {
            const std::pair copy{test.id, use.block};
            if (use.block != *home && std::ranges::find(copies, copy) == copies.end()) copies.push_back(copy);
        }
    }
    for (const auto& [test, at] : copies) {
        const ValueId id{static_cast<std::uint32_t>(function.values.size())};
        auto copy = function.values[test.value];
        copy.id = id;
        function.values.push_back(std::move(copy));
        auto& block = function.blocks[at.value];
        auto first = block.values.end();
        for (auto place = block.values.begin(); place != block.values.end(); ++place) {
            auto& reader = function.values[place->value];
            if (reader.kind == ValueKind::Phi || std::ranges::find(reader.operands, test) == reader.operands.end())
                continue;
            std::ranges::replace(reader.operands, test, id);
            if (first == block.values.end()) first = place;
        }
        block.values.insert(first, id);
        if (block.terminator.value == test) block.terminator.value = id;
    }
    return !copies.empty();
}

// Gives the edge from `from` to `to`, which `from` takes once, a block of
// its own, last in function order, that branches to `to`, whose phis and
// effect merge then read the new block where they read `from`. Returns the
// block.
BlockId insert_edge_block(ManagedFunction& function, BlockId from, BlockId to) {
    const BlockId id{static_cast<std::uint32_t>(function.blocks.size())};
    const EffectId effect{static_cast<std::uint32_t>(function.effects.size())};
    auto& source = function.blocks[from.value];
    ManagedEffect merge;
    merge.id = effect;
    merge.location = source.terminator.location;
    merge.kind = EffectKind::Phi;
    merge.incoming = {{from, source.terminator.effect}};
    ManagedBlock block;
    block.id = id;
    block.location = source.terminator.location;
    block.predecessors = {from};
    block.effect = effect;
    block.terminator.kind = TerminatorKind::Branch;
    block.terminator.location = source.terminator.location;
    block.terminator.successors = {to};
    block.terminator.effect = effect;
    block.terminator.inline_site = source.terminator.inline_site;
    std::replace(source.terminator.successors.begin(),
                 source.terminator.successors.end(), to, id);
    auto& target = function.blocks[to.value];
    std::replace(target.predecessors.begin(), target.predecessors.end(), from, id);
    for (auto& incoming : function.effects[target.effect.value].incoming) {
        if (incoming.predecessor == from) incoming = {id, effect};
    }
    for (const auto value : target.values) {
        for (auto& incoming : function.values[value.value].incoming) {
            if (incoming.predecessor == from) incoming.predecessor = id;
        }
    }
    function.effects.push_back(std::move(merge));
    function.blocks.push_back(std::move(block));
    return id;
}

} // namespace cross::mir
