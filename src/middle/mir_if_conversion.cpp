// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_if_conversion.hpp"
#include "common/floating_semantics.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_indices.hpp"
#include "middle/mir_mul_div.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_slots.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool if_conversion_scalar_type(const hir::Module& hir_module,
                               hir::TypeId type) {
    const auto bits = type_bits(hir_module, type);
    return bits != 0 && bits <= 64 &&
           (integer_type(hir_module, type) ||
            pointer_type(hir_module, type));
}

bool safely_speculatable_for_if_conversion(
    const ManagedValue& value, const ManagedFunction& function,
    const hir::Module& hir_module) {
    if (is_effectful_value(value) ||
        !if_conversion_scalar_type(hir_module, value.type)) {
        return false;
    }
    for (const auto operand : value.operands) {
        if (operand.value >= function.values.size() ||
            !if_conversion_scalar_type(
                hir_module, function.values[operand.value].type)) {
            return false;
        }
    }
    switch (value.kind) {
    case ValueKind::ConstantInteger:
    case ValueKind::SlotAddress:
    case ValueKind::GlobalAddress:
        return true;
    case ValueKind::IndexedAddress:
        return value.operands.size() == 2;
    case ValueKind::Select:
        return value.operands.size() == 3;
    case ValueKind::Unary:
        return value.operands.size() == 1;
    case ValueKind::Binary:
        if (value.operands.size() != 2) return false;
        switch (value.binary) {
        case BinaryOperation::SignedDivide:
        case BinaryOperation::UnsignedDivide:
        case BinaryOperation::SignedRemainder:
        case BinaryOperation::UnsignedRemainder:
            return false;
        default: return true;
        }
    case ValueKind::Cast:
        return value.operands.size() == 1;
    case ValueKind::Intrinsic:
        return value.intrinsic == IntrinsicOperation::Expect &&
               value.operands.size() == 1;
    default:
        return false;
    }
}

namespace {

// The same for an operation with a floating operand or result of at most 64
// bits that its function's behavior lets run where the source does not run
// it. A conversion to an integer is excluded: it is undefined out of range.
bool speculatable_floating_value(const ManagedValue& value,
                                 const ManagedFunction& function,
                                 const hir::Module& hir_module,
                                 const floating::Environment& environment) {
    const auto scalar = [&](hir::TypeId type) {
        const auto bits = type_bits(hir_module, type);
        return bits != 0 && bits <= 64 &&
               (floating_type(hir_module, type) ||
                integer_type(hir_module, type) ||
                pointer_type(hir_module, type));
    };
    const auto floating = [&](ValueId id) {
        return floating_type(hir_module, function.values[id.value].type);
    };
    if (is_effectful_value(value) || !scalar(value.type) ||
        std::any_of(value.operands.begin(), value.operands.end(),
                    [&](ValueId operand) {
                        return operand.value >= function.values.size() ||
                               !scalar(function.values[operand.value].type);
                    }) ||
        traps_where_speculated(value, function, hir_module, environment)) {
        return false;
    }
    switch (value.kind) {
    case ValueKind::ConstantFloating:
        return true;
    case ValueKind::Select:
        return value.operands.size() == 3 && floating_type(hir_module, value.type);
    case ValueKind::Unary:
        return value.operands.size() == 1 && floating(value.operands[0]);
    case ValueKind::Binary:
        return value.operands.size() == 2 && floating(value.operands[0]);
    case ValueKind::Cast:
        return value.operands.size() == 1 &&
               value.cast != CastOperation::FloatToSignedInteger &&
               value.cast != CastOperation::FloatToUnsignedInteger &&
               (floating(value.operands[0]) ||
                floating_type(hir_module, value.type));
    case ValueKind::Intrinsic:
        return floating_intrinsic_operation(value.intrinsic);
    default:
        return false;
    }
}

// Whether a load may run where the source does not run it: an ordinary load
// of a defined, ordinary global object, at an element its index provably
// stays within where BLOCK runs, whose address the object's alignment and
// the element size align as the load assumes.
bool dereferenceable_load(const ManagedValue& load,
                          const ManagedFunction& function,
                          const hir::Module& hir_module,
                          const TargetInfo& target,
                          const DominatorTree& dominance, BlockId block) {
    if (load.is_volatile_access) return false;
    const auto ordinary_object = [&](const ManagedValue& address) {
        if (address.kind != ValueKind::GlobalAddress || !address.object) {
            return false;
        }
        const auto& object = hir_module.object(*address.object);
        return object.definition && !object.weak && !object.alias_target &&
               !object.weakref_target && !object.fixed_address;
    };
    if (load.kind == ValueKind::GlobalLoad) {
        return load.object &&
               hir_module.object(*load.object).definition &&
               !hir_module.object(*load.object).weak &&
               !hir_module.object(*load.object).alias_target &&
               !hir_module.object(*load.object).weakref_target &&
               !hir_module.object(*load.object).fixed_address;
    }
    if (load.kind != ValueKind::PointerLoad || load.operands.size() != 1) {
        return false;
    }
    const auto& address = function.values[load.operands[0].value];
    if (address.kind != ValueKind::IndexedAddress ||
        address.operands.size() != 2) {
        return false;
    }
    auto object_address = address.operands[0];
    while (function.values[object_address.value].kind == ValueKind::Cast &&
           function.values[object_address.value].cast ==
               CastOperation::Reinterpret &&
           function.values[object_address.value].operands.size() == 1) {
        object_address = function.values[object_address.value].operands[0];
    }
    const auto& object = function.values[object_address.value];
    if (!ordinary_object(object)) return false;
    const auto& pointer = hir_module.type(address.type);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee) {
        return false;
    }
    const auto& storage = hir_module.object(*object.object);
    const auto stride = storage_size(hir_module, *pointer.pointee, target);
    const auto element = storage_size(hir_module, load.type, target);
    const auto size = storage_size(hir_module, storage.type, target);
    if (stride == 0 || element == 0 || element > stride || size < stride) {
        return false;
    }
    const auto alignment = assumed_alignment(function, hir_module, target, load);
    if (std::max<std::uint64_t>(storage_alignment(hir_module, storage.type, target),
                                storage.minimum_alignment) % alignment != 0 ||
        stride % alignment != 0) {
        return false;
    }
    const auto bound = unsigned_bound_in_block(function, hir_module, dominance,
                                               block, address.operands[1]);
    return bound && bound->high == 0 && bound->low <= size / stride;
}

unsigned if_conversion_cost(const ManagedValue& value,
                            const hir::Module& hir_module,
                            const CompilerOptions& options) {
    constexpr unsigned cost_scale = 100;
    const auto blended = [&](unsigned risc, unsigned cisc) {
        const auto balance = std::min(options.risc_cisc_balance, 100U);
        return risc * (100U - balance) + cisc * balance;
    };
    // A floating division or square root takes longer than any shipped
    // budget allows to speculate.
    const auto long_floating = cost_scale * 12U;
    switch (value.kind) {
    case ValueKind::Intrinsic:
        if (value.intrinsic == IntrinsicOperation::Sqrt) return long_floating;
        if (floating_intrinsic_operation(value.intrinsic)) return cost_scale;
        // These normally disappear into an immediate/addressing mode or are
        // pure metadata. Counting every MIR node equally used to make the
        // decision depend on front-end spelling instead of generated work.
        return 0;
    case ValueKind::ConstantInteger:
        // A CISC target commonly absorbs the literal into its consumer;
        // load/store RISCs more often need an explicit materialization.
        return blended(1U, 0U);
    case ValueKind::GlobalAddress:
        if (hir_module.object(*value.object).data_base) return cost_scale;
        [[fallthrough]];
    case ValueKind::SlotAddress:
        return blended(2U, 1U);
    case ValueKind::Cast:
        return value.cast == CastOperation::Reinterpret ? 0U : cost_scale;
    case ValueKind::Binary:
        if (value.binary == BinaryOperation::SignedDivide &&
            floating_type(hir_module, value.type)) {
            return long_floating;
        }
        if (value.binary == BinaryOperation::Multiply) {
            return blended(4U, 3U);
        }
        if (value.binary == BinaryOperation::ShiftLeft ||
            value.binary == BinaryOperation::ShiftRightArithmetic ||
            value.binary == BinaryOperation::ShiftRightLogical ||
            value.binary == BinaryOperation::RotateLeft ||
            value.binary == BinaryOperation::RotateRight) {
            return blended(1U, 2U);
        }
        return cost_scale;
    case ValueKind::Unary:
        return cost_scale;
    case ValueKind::PointerLoad:
    case ValueKind::GlobalLoad:
        return blended(2U, 1U);
    default:
        return std::max(1U, type_bits(hir_module, value.type) / 64U) *
               cost_scale;
    }
}

bool value_depends_on_ordinary_memory(
    const ManagedFunction& function, ValueId id,
    std::unordered_set<std::uint32_t>& visited) {
    if (id.value >= function.values.size() ||
        !visited.insert(id.value).second) {
        return false;
    }
    const auto& value = function.values[id.value];
    if (!value.is_volatile_access &&
        (value.kind == ValueKind::Load ||
         value.kind == ValueKind::PointerLoad ||
         value.kind == ValueKind::IndexedLoad ||
         value.kind == ValueKind::GlobalLoad)) {
        return true;
    }
    if (is_effectful_value(value) || value.kind == ValueKind::Call ||
        value.kind == ValueKind::PatchValue) {
        return false;
    }
    return std::any_of(
        value.operands.begin(), value.operands.end(),
        [&](ValueId operand) {
            return value_depends_on_ordinary_memory(
                function, operand, visited);
        });
}

bool unpredictable_memory_condition(const ManagedFunction& function,
                                     const hir::Module& hir_module,
                                     ValueId condition) {
    if (condition.value >= function.values.size()) return false;
    const auto& comparison = function.values[condition.value];
    if (comparison.kind != ValueKind::Binary ||
        comparison.operands.size() != 2) {
        return false;
    }
    // Unsigned comparison with the top-bit boundary is exactly a test of one
    // data bit.  Treat either polarity like a masked memory predicate: for
    // unprofiled data it has the same high-entropy character, while arbitrary
    // range comparisons (including binary-search bounds) remain ordinary.
    const auto top_bit_boundary = [&](ValueId literal, ValueId data) {
        if (literal.value >= function.values.size() ||
            data.value >= function.values.size()) {
            return false;
        }
        const auto& constant = function.values[literal.value];
        const auto bits = type_bits(
            hir_module, function.values[data.value].type);
        if (constant.kind != ValueKind::ConstantInteger ||
            constant.integer_high != 0 || bits == 0 || bits > 64 ||
            constant.integer != (std::uint64_t{1} << (bits - 1U))) {
            return false;
        }
        std::unordered_set<std::uint32_t> visited;
        return value_depends_on_ordinary_memory(
            function, data, visited);
    };
    switch (comparison.binary) {
    case BinaryOperation::UnsignedLess:
    case BinaryOperation::UnsignedGreaterEqual:
        if (top_bit_boundary(
                comparison.operands[1], comparison.operands[0])) {
            return true;
        }
        break;
    case BinaryOperation::UnsignedGreater:
    case BinaryOperation::UnsignedLessEqual:
        if (top_bit_boundary(
                comparison.operands[0], comparison.operands[1])) {
            return true;
        }
        break;
    default: break;
    }
    if (comparison.binary != BinaryOperation::Equal &&
        comparison.binary != BinaryOperation::NotEqual) {
        return false;
    }
    // Low bits of data compared with any constant, as the selectors of a
    // multiway `(x & 3) == 1` ladder are.
    const auto is_constant = [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::ConstantInteger;
    };
    std::optional<ValueId> masked;
    if (is_constant(comparison.operands[0])) masked = comparison.operands[1];
    else if (is_constant(comparison.operands[1])) masked = comparison.operands[0];
    if (!masked || masked->value >= function.values.size()) return false;
    const auto& bit_and = function.values[masked->value];
    if (bit_and.kind != ValueKind::Binary ||
        bit_and.binary != BinaryOperation::BitAnd ||
        bit_and.operands.size() != 2) {
        return false;
    }
    const auto is_nonzero_constant = [&](ValueId id) {
        const auto& value = function.values[id.value];
        return value.kind == ValueKind::ConstantInteger &&
               (value.integer != 0 || value.integer_high != 0);
    };
    std::optional<ValueId> data;
    if (is_nonzero_constant(bit_and.operands[0])) data = bit_and.operands[1];
    else if (is_nonzero_constant(bit_and.operands[1])) data = bit_and.operands[0];
    if (!data) return false;
    std::unordered_set<std::uint32_t> visited;
    return value_depends_on_ordinary_memory(function, *data, visited);
}

// A sign generated by arithmetic on loaded data can change on every
// element. Do not look through arbitrary projections: e.g. a logical
// right shift can clear the sign even when its input is unpredictable.
bool computed_memory_sign(const ManagedFunction& function,
                          const hir::Module& hir_module, ValueId condition) {
    const auto& test = function.values[condition.value];
    if (test.kind != ValueKind::Binary) return false;
    unsigned side;
    switch (test.binary) {
    case BinaryOperation::SignedLess:
    case BinaryOperation::SignedGreaterEqual: side = 0; break;
    case BinaryOperation::SignedGreater:
    case BinaryOperation::SignedLessEqual: side = 1; break;
    default: return false;
    }
    const auto& zero = function.values[test.operands[1 - side].value];
    if (!constant_integer(zero, {}) &&
        !floating_zero(zero, type_bits(hir_module, zero.type))) return false;
    auto data = test.operands[side];
    while (function.values[data.value].kind == ValueKind::Cast) {
        const auto& cast = function.values[data.value];
        if (cast.cast != CastOperation::Reinterpret ||
            !unqualified_representation_compatible(
                hir_module, cast.type, function.values[cast.operands[0].value].type)) return false;
        data = cast.operands[0];
    }
    const auto& value = function.values[data.value];
    if (value.kind != ValueKind::Binary ||
        (value.binary != BinaryOperation::Add && value.binary != BinaryOperation::Subtract &&
         value.binary != BinaryOperation::Multiply && value.binary != BinaryOperation::BitXor))
        return false;
    std::unordered_set<std::uint32_t> visited;
    return value_depends_on_ordinary_memory(function, data, visited);
}

// Integer tests of an additive counter tend to repeat or alternate. Follow
// constant masks, shifts and offsets, including the wrapping of its update.
// A counter may itself supply another counter's step. A loaded step or a
// merge of unrelated values gives no such prediction.
bool counter_condition(const ManagedFunction& function, ValueId condition) {
    const auto& comparison = function.values[condition.value];
    if (comparison.kind != ValueKind::Binary || comparison.operands.size() != 2 ||
        comparison.binary < BinaryOperation::Equal) return false;
    const auto constant = [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::ConstantInteger;
    };
    const auto projection = [&](ValueId id) {
        for (;;) {
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Cast && value.operands.size() == 1 &&
                (value.cast == CastOperation::Truncate || value.cast == CastOperation::ZeroExtend ||
                 value.cast == CastOperation::SignExtend || value.cast == CastOperation::Reinterpret)) {
                id = value.operands[0];
            } else if (value.kind == ValueKind::Binary && value.operands.size() == 2 &&
                       constant(value.operands[1]) &&
                       (value.binary == BinaryOperation::BitAnd ||
                        value.binary == BinaryOperation::ShiftRightLogical)) {
                id = value.operands[0];
            } else {
                return id;
            }
        }
    };
    const auto counter = [&](const auto& self, ValueId id, unsigned depth) -> bool {
        if (depth > 8) return false;
        id = projection(id);
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Binary && value.binary == BinaryOperation::Add) {
            return std::ranges::all_of(value.operands, [&](ValueId operand) {
                return constant(operand) || self(self, operand, depth + 1);
            });
        }
        if (value.kind != ValueKind::Phi || value.incoming.size() != 2) return false;
        for (const auto& incoming : value.incoming) {
            const auto& update = function.values[projection(incoming.value).value];
            if (update.kind != ValueKind::Binary || update.binary != BinaryOperation::Add ||
                update.operands.size() != 2) continue;
            for (unsigned side : {0U, 1U}) {
                if (update.operands[side] != id) continue;
                const auto step = update.operands[1U - side];
                if (constant(step) || function.values[step.value].kind == ValueKind::Parameter ||
                    self(self, step, depth + 1)) return true;
            }
        }
        return false;
    };
    for (unsigned side : {0U, 1U}) {
        if (constant(comparison.operands[side]))
            return counter(counter, comparison.operands[1U - side], 0);
    }
    return false;
}

} // namespace

// Leaves BLOCK in place as an unreachable block without edges.
void disconnect_block(ManagedFunction& function, ManagedBlock& block) {
    block.predecessors.clear();
    function.effects[block.effect.value].incoming.clear();
    block.terminator.kind = TerminatorKind::Unreachable;
    block.terminator.value.reset();
    block.terminator.successors.clear();
    block.terminator.effect = block.effect;
}

// Absorbs MERGE into OWNER when OWNER branches only to MERGE, MERGE has no
// other predecessor, phi, or label, and records MERGE's effect phi in
// FORWARDED for the caller to forward.
void absorb_linear_successor(
    ManagedFunction& function, BlockId owner_id, BlockId merge_id,
    std::unordered_map<std::uint32_t, EffectId>& forwarded) {
    auto& owner = function.blocks[owner_id.value];
    auto& merge = function.blocks[merge_id.value];
    if (owner.terminator.kind != TerminatorKind::Branch ||
        owner.terminator.successors != std::vector<BlockId>{merge_id} ||
        merge.predecessors != std::vector<BlockId>{owner_id} ||
        merge_id == owner_id ||
        std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const ManagedLabel& label) {
                        return label.block == merge_id;
                    }) ||
        std::any_of(merge.values.begin(), merge.values.end(),
                    [&](ValueId id) {
                        return function.values[id.value].kind == ValueKind::Phi;
                    })) {
        return;
    }
    forwarded[merge.effect.value] = owner.terminator.effect;
    append_debug_bindings(function, owner, merge_id);
    owner.values.insert(owner.values.end(), merge.values.begin(),
                        merge.values.end());
    merge.values.clear();
    owner.terminator = merge.terminator;
    for (const auto successor_id : owner.terminator.successors) {
        auto& successor = function.blocks[successor_id.value];
        std::replace(successor.predecessors.begin(),
                     successor.predecessors.end(), merge_id, owner_id);
        auto& successor_effect = function.effects[successor.effect.value];
        for (auto& incoming : successor_effect.incoming) {
            if (incoming.predecessor == merge_id) incoming.predecessor = owner_id;
        }
        for (const auto id : successor.values) {
            auto& value = function.values[id.value];
            if (value.kind != ValueKind::Phi) continue;
            for (auto& incoming : value.incoming) {
                if (incoming.predecessor == merge_id) {
                    incoming.predecessor = owner_id;
                }
            }
        }
    }
    disconnect_block(function, merge);
}

// Only charge the part of the recurrence that changes. The index and
// the address of the containing record are common to all three paths.
std::optional<FieldLoadShape> carried_field_shape(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const ManagedBlock& latch, ValueId condition, ValueId x, ValueId y,
    const ManagedValue& load, ValueId carried, bool keep_pointer) {
    const auto& target = subtarget.target();
    const auto& order = function.values[condition.value];
    if (order.kind != ValueKind::Binary || !comparison(order.binary) ||
        latch.predecessors.size() != 1 || latch.effect != latch.terminator.effect) return {};
    const auto& guard = function.blocks[latch.predecessors.front().value];
    const auto a = constant_address_offset(function, module, target, x);
    const auto b = constant_address_offset(function, module, target, y);
    if (!a || !b || a->first != b->first || a->second.high || b->second.high) return {};
    const auto& base = function.values[a->first.value];
    const auto record = module.type(base.type).pointee;
    if (base.kind != ValueKind::IndexedAddress || !record || !module.type(*record).record ||
        module.record(*module.type(*record).record).is_union) return {};
    auto index = base.operands[1];
    while (function.values[index.value].kind == ValueKind::Cast)
        index = function.values[index.value].operands.front();
    const auto& input = function.values[index.value];
    if (index != carried && (keep_pointer || input.kind != ValueKind::Phi ||
        std::ranges::none_of(input.incoming, [&](const PhiIncoming& edge) {
            return edge.value == carried;
        }))) return {};

    // Both complete reads must fit in the record actually dereferenced
    // by the test. Its load also witnesses alignment on either outcome.
    const auto size = storage_size(module, *record, target);
    const auto width = storage_size(module, load.type, target);
    const auto align = assumed_alignment(function, module, target, load);
    if (!width || width > size || std::max(a->second.low, b->second.low) > size - width ||
        a->second.low % align != b->second.low % align) return {};
    const auto bits = type_bits(module, load.type);
    const auto load_cost = [&](unsigned size_bits) -> const InstructionCost* {
        const auto price = target.cost_model.integer_operation;
        if (!price) return nullptr;
        const auto path = price(subtarget, CostedIntegerOperation::Load, {size_bits, false, {}, true});
        if (path.size() != 1 || !subtarget.has_instruction(path.front())) return nullptr;
        return &subtarget.instruction_cost(path.front());
    };
    const auto* read = load_cost(bits);
    const auto select = subtarget.select_cost({bits});
    const auto address = subtarget.select_cost({type_bits(module, function.values[x.value].type)});
    if (!read || !select || !address) return {};
    for (const auto operand : order.operands) {
        const auto& key = function.values[operand.value];
        if (key.kind != ValueKind::PointerLoad || key.is_volatile_access ||
            key.effect_output != guard.terminator.effect || !integer_type(module, key.type)) continue;
        const auto field = constant_address_offset(function, module, target, key.operands.front());
        const auto bytes = storage_size(module, key.type, target);
        if (!field || field->first != base.id || field->second.high || bytes > size ||
            field->second.low > size - bytes || field->second.low % align != a->second.low % align ||
            assumed_alignment(function, module, target, key) % align) continue;
        const auto key_bits = type_bits(module, key.type);
        const auto* key_load = load_cost(key_bits);
        const auto compare = subtarget.integer_operation_cost(CostedIntegerOperation::CompareLess,
                                                              {key_bits, false, {}, true});
        if (!key_load || !compare) continue;
        const auto decision = key_load->latency + *compare;
        const auto transfer = target.cost_model.conditional_branch;
        const auto branch = transfer && subtarget.has_instruction(*transfer)
            ? subtarget.latency(*transfer) : 1U;
        const auto serial = decision + std::min(branch, *address) + read->latency;
        // Budget one pipelined load unit. Issue the key and each field
        // in turn. Only overlap with the test on wide machines. A live
        // pointer can select in parallel with the value.
        const auto ready = key_load->issue + read->issue + read->latency;
        const auto choice = keep_pointer ? std::max(*select, *address) : *select;
        if (subtarget.issue_width() >= 3 && choice <= options.if_conversion_limit &&
            std::max(decision, ready) + choice < serial) return FieldLoadShape::Values;
        return *address <= branch ? FieldLoadShape::Address : FieldLoadShape::Branch;
    }
    return {};
}

namespace {

// A load on each arm of a diamond needs no speculation when the target
// can index the two offsets with the outcome of an earlier comparison.
bool select_field_loads(ManagedFunction& function, const hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options,
                         ManagedBlock& owner, ManagedBlock& left, ManagedBlock& right,
                         std::unordered_map<std::uint32_t, EffectId>& forwarded) {
    const auto indexed = subtarget.target().cost_model.indexed_displacement;
    if (!options.compare_select_fusion || !options.machine_combine ||
        !options.combine_addresses || !options.if_conversion_limit ||
        owner.predecessors.size() != 1 || !function.labels.empty()) return false;
    const auto condition = *owner.terminator.value;
    const auto& order = function.values[condition.value];
    const auto& guard = function.blocks[owner.predecessors.front().value].terminator;
    if (order.kind != ValueKind::Binary || order.binary != BinaryOperation::UnsignedLess ||
        guard.kind != TerminatorKind::ConditionalBranch || !guard.value) return false;
    const auto& test = function.values[guard.value->value];
    if (test.kind != ValueKind::Binary ||
        (test.binary != BinaryOperation::Equal && test.binary != BinaryOperation::NotEqual) ||
        guard.successors[test.binary == BinaryOperation::Equal ? 1 : 0] != owner.id ||
        !std::ranges::is_permutation(test.operands, order.operands)) return false;
    for (const auto* arm : {&left, &right}) {
        if (arm->predecessors.size() != 1 || arm->values.empty()) return false;
        for (const auto id : arm->values) {
            const auto& op = function.values[id.value];
            if (id == arm->values.back()) {
                if (op.kind != ValueKind::PointerLoad || op.is_volatile_access ||
                    !integer_type(module, op.type) || op.effect_input != arm->effect) return false;
            } else if (op.kind != ValueKind::IndexedAddress && op.kind != ValueKind::ConstantInteger &&
                       !(op.kind == ValueKind::Cast && op.cast == CastOperation::Reinterpret)) return false;
        }
    }
    const auto& a = function.values[left.values.back().value];
    const auto& b = function.values[right.values.back().value];
    const auto x = a.operands[0], y = b.operands[0];
    const auto pointer = function.values[x.value].type;
    if (a.type != b.type || a.memory_alignment != b.memory_alignment ||
        pointer != function.values[y.value].type) return false;
    const auto& target = subtarget.target();
    const auto low = constant_address_offset(function, module, target, x);
    const auto high = constant_address_offset(function, module, target, y);
    if (!low || !high || low->first != high->first || low->second.high || high->second.high ||
        high->second.low <= low->second.low)
        return false;
    const auto& base = module.type(function.values[low->first.value].type);
    const auto width = storage_size(module, a.type, target);
    if (!base.pointee || !width || !std::in_range<std::int32_t>(high->second.low) ||
        high->second.low + width > storage_size(module, *base.pointee, target) ||
        width * 8 > subtarget.selected_integer_bits()) return false;
    const auto cost = subtarget.select_cost({type_bits(module, pointer), false, false});
    if (!cost) return false;

    auto& join = function.blocks[left.terminator.successors.front().value];
    if (join.id == owner.id || join.id == left.id || join.id == right.id) return false;
    std::optional<ValueId> merged;
    for (const auto id : join.values) {
        const auto& phi = function.values[id.value];
        if (phi.kind != ValueKind::Phi) continue;
        for (const auto& edge : phi.incoming) {
            if (edge.predecessor == left.id && edge.value != a.id) return false;
            if (edge.predecessor == right.id && edge.value != b.id) return false;
        }
        merged = id;
    }
    if (!merged) return false;

    const auto shape = carried_field_shape(function, module, subtarget, options, owner,
                                           condition, x, y, a, *merged, false);
    if (shape == FieldLoadShape::Branch) return false;
    const bool values = shape == FieldLoadShape::Values;
    if (!values && (!indexed || *cost > options.if_conversion_limit ||
        !indexed(high->second.low - low->second.low, static_cast<std::int64_t>(high->second.low))))
        return false;
    ManagedValue choice;
    choice.id = {static_cast<std::uint32_t>(function.values.size())};
    choice.location = owner.terminator.location;
    choice.inline_site = owner.terminator.inline_site;
    choice.kind = ValueKind::Select;
    owner.values.insert(owner.values.end(), left.values.begin(), left.values.end() - 1);
    owner.values.insert(owner.values.end(), right.values.begin(), right.values.end() - 1);
    if (values) {
        choice.type = a.type;
        choice.operands = {condition, a.id, b.id};
        owner.values.insert(owner.values.end(), {a.id, b.id, choice.id});
        forwarded[right.effect.value] = left.terminator.effect;
        left.terminator.effect = right.terminator.effect;
        for (auto& edge : function.effects[join.effect.value].incoming)
            if (edge.predecessor == left.id) edge.effect = left.terminator.effect;
        for (const auto id : join.values)
            for (auto& edge : function.values[id.value].incoming)
                if (edge.predecessor == left.id) edge.value = choice.id;
    } else {
        choice.type = pointer;
        choice.operands = {condition, x, y};
        auto& load = function.values[a.id.value];
        load.operands[0] = choice.id;
        load.access_record.reset();
        load.access_offset.reset();
        load.type_classes = 0;
        owner.values.insert(owner.values.end(), {choice.id, load.id});
    }
    function.values.push_back(std::move(choice));
    left.values.clear();
    right.values.clear();
    std::erase(join.predecessors, right.id);
    auto& effects = function.effects[join.effect.value].incoming;
    std::erase_if(effects, [&](const auto& edge) { return edge.predecessor == right.id; });
    for (const auto id : join.values)
        erase_if(function.values[id.value].incoming,
                      [&](const auto& edge) { return edge.predecessor == right.id; });
    owner.terminator.kind = TerminatorKind::Branch;
    owner.terminator.value.reset();
    owner.terminator.successors = {left.id};
    disconnect_block(function, right);
    absorb_linear_successor(function, owner.id, left.id, forwarded);
    return true;
}

// Converts the diamond owned by OWNER_INDEX. Disconnected arms stay in place
// as unreachable blocks, and effects to be replaced are recorded in FORWARDED
// (from -> to); if_convert_diamonds applies both once at the end.
bool if_convert_one_diamond(ManagedFunction& function,
                            const hir::Module& hir_module,
                            const Subtarget& subtarget,
                            std::span<const sample::BlockCount> counts,
                            std::size_t owner_index, bool hoisted_constants,
                            bool price_size, bool packed_trial,
                            std::optional<DominatorTree>& dominance,
                            const CompilerOptions& options,
                            std::unordered_map<std::uint32_t, EffectId>& forwarded) {
    auto& owner = function.blocks[owner_index];
    if (owner.terminator.kind != TerminatorKind::ConditionalBranch ||
        !owner.terminator.value ||
        owner.terminator.successors.size() != 2 ||
        owner.terminator.successors[0] == owner.terminator.successors[1]) {
        return false;
    }
    const auto condition = *owner.terminator.value;
    if (condition.value >= function.values.size() ||
        function.values[condition.value].kind == ValueKind::MachineInstruction ||
        !integer_type(hir_module, function.values[condition.value].type)) {
        return false;
    }

    // Keep the final diamond of a dense `selector == 0`, `== 1`, ... ladder
    // as control flow.  Target lowering can then form one complete jump table
    // instead of seeing a shorter table followed by a select that computes
    // both remaining arms.  Ordinary isolated equality diamonds retain the
    // normal if-conversion profitability decision.
    const auto equality_test = [&](ValueId id)
        -> std::optional<std::pair<ValueId, std::uint64_t>> {
        if (id.value >= function.values.size()) return std::nullopt;
        const auto& comparison = function.values[id.value];
        if (comparison.kind != ValueKind::Binary ||
            comparison.binary != BinaryOperation::Equal ||
            comparison.operands.size() != 2) {
            return std::nullopt;
        }
        const auto match = [&](ValueId selector, ValueId literal)
            -> std::optional<std::pair<ValueId, std::uint64_t>> {
            if (literal.value >= function.values.size()) return std::nullopt;
            const auto& constant = function.values[literal.value];
            if (constant.kind != ValueKind::ConstantInteger ||
                constant.integer_high != 0) {
                return std::nullopt;
            }
            return std::pair{selector, constant.integer};
        };
        if (const auto result =
                match(comparison.operands[0], comparison.operands[1])) {
            return result;
        }
        return match(comparison.operands[1], comparison.operands[0]);
    };
    const auto dense_equality_tail = [&] {
        const auto final = equality_test(condition);
        if (!final) return false;
        auto selector = final->first;
        auto expected = final->second;
        auto current = owner.id;
        std::size_t length = 1;
        while (expected != 0) {
            const auto& block = function.blocks[current.value];
            if (block.predecessors.size() != 1) break;
            const auto predecessor_id = block.predecessors.front();
            const auto& predecessor =
                function.blocks[predecessor_id.value];
            if (predecessor.terminator.kind !=
                    TerminatorKind::ConditionalBranch ||
                !predecessor.terminator.value ||
                predecessor.terminator.successors.size() != 2 ||
                predecessor.terminator.successors[1] != current) {
                break;
            }
            const auto prior = equality_test(
                *predecessor.terminator.value);
            if (!prior || prior->first != selector ||
                expected == 0 || prior->second != expected - 1) {
                break;
            }
            expected = prior->second;
            current = predecessor_id;
            ++length;
        }
        return expected == 0 && length >= 4;
    };

    const auto truth_id = owner.terminator.successors[0];
    const auto falsity_id = owner.terminator.successors[1];
    auto& truth = function.blocks[truth_id.value];
    auto& falsity = function.blocks[falsity_id.value];
    // An arm runs in OWNER: pure operations, and loads OWNER may run.
    const auto pure_arm = [&](const ManagedBlock& arm) {
        return arm.predecessors.size() == 1 &&
               arm.predecessors.front() == owner.id &&
               std::none_of(
                   function.labels.begin(), function.labels.end(),
                   [&](const ManagedLabel& label) {
                       return label.block == arm.id;
                   }) &&
               std::all_of(arm.values.begin(), arm.values.end(), [&](ValueId id) {
                   const auto& value = function.values[id.value];
                   return value.kind == ValueKind::PointerLoad || value.kind == ValueKind::GlobalLoad ||
                          safely_speculatable_for_if_conversion(value, function, hir_module) ||
                          speculatable_floating_value(value, function, hir_module, options.floating_environment);
               }) &&
               std::all_of(arm.values.begin(), arm.values.end(), [&](ValueId id) {
                   const auto& value = function.values[id.value];
                   if (value.kind != ValueKind::PointerLoad && value.kind != ValueKind::GlobalLoad) return true;
                   if (price_size) return false;
                   if (!dominance) dominance.emplace(function);
                   return dereferenceable_load(value, function, hir_module, subtarget.target(), *dominance, owner.id);
               });
    };
    // A diamond has two arms. A triangle has one, which branches to the
    // other successor; that block then joins the arm and OWNER itself. Each
    // path enters the join from its source block.
    std::vector<ManagedBlock*> arms;
    auto truth_source = truth_id;
    auto falsity_source = falsity_id;
    const bool returns = truth.terminator.kind == TerminatorKind::Return &&
                         falsity.terminator.kind == TerminatorKind::Return;
    const auto branch = subtarget.target().cost_model.conditional_branch;
    const bool price_shared_join = options.optimize_for == OptimizationGoal::Speed;
    const auto branch_cost = branch && subtarget.has_instruction(*branch)
        ? subtarget.latency(*branch) : 0U;
    const bool joins = truth.terminator.kind == TerminatorKind::Branch &&
                       falsity.terminator.kind == TerminatorKind::Branch &&
                       truth.terminator.successors.size() == 1 &&
                       truth.terminator.successors == falsity.terminator.successors &&
                       (price_shared_join ||
                        function.blocks[truth.terminator.successors.front().value].predecessors.size() == 2);
    if (returns || joins) {
        arms = {&truth, &falsity};
    } else {
        for (const unsigned side : {0U, 1U}) {
            auto& arm = side == 0 ? truth : falsity;
            const auto join_id = side == 0 ? falsity_id : truth_id;
            const auto& join = function.blocks[join_id.value];
            if (arm.terminator.kind == TerminatorKind::Branch &&
                arm.terminator.successors == std::vector<BlockId>{join_id} &&
                (price_shared_join || join.predecessors.size() == 2) &&
                std::find(join.predecessors.begin(), join.predecessors.end(),
                          owner.id) != join.predecessors.end()) {
                arms = {&arm};
                (side == 0 ? falsity_source : truth_source) = owner.id;
                break;
            }
        }
        if (arms.empty()) return false;
    }
    if (joins && price_shared_join && select_field_loads(function, hir_module, subtarget,
            options, owner, truth, falsity, forwarded)) return true;
    if (std::any_of(arms.begin(), arms.end(), [&](const auto* arm) { return !pure_arm(*arm); }) ||
        (options.jump_tables && dense_equality_tail())) return false;
    // The loads of the arms join OWNER's effect chain, truth arm first; the
    // result is the effect at the end of the joined chain.
    const auto join_arm_effects = [&] {
        auto current = owner.terminator.effect;
        for (const auto* arm : arms) {
            forwarded[arm->effect.value] = current;
            current = arm->terminator.effect;
        }
        return current;
    };

    constexpr unsigned cost_scale = 100;
    // A select of TYPE costs the instructions the target adds for it. A
    // floating select needs a target that selects without a branch; an
    // integer one is lowered everywhere and costs one operation where the
    // target branches, but then removes no branch, so a preset's ordinary
    // budget does not pay for its arms. A comparison in OWNER of floating
    // values as wide as the selected ones may become the select's mask.
    struct ConditionalStep {
        ValueId base;
        BinaryOperation operation;
        bool on_true;
    };
    const auto conditional_step = [&](hir::TypeId type, ValueId yes, ValueId no)
        -> std::optional<ConditionalStep> {
        if (function.values[condition.value].type != hir_module.builtin(BuiltinType::Bool) ||
            !integer_type(hir_module, type) || type_bits(hir_module, type) > hir_module.address_bits ||
            subtarget.select_cost({type_bits(hir_module, type), false, false}))
            return std::nullopt;
        for (const bool on_true : {true, false}) {
            const auto base = on_true ? no : yes;
            const auto& step = function.values[(on_true ? yes : no).value];
            if (step.kind != ValueKind::Binary || step.type != type ||
                (step.binary != BinaryOperation::Add && step.binary != BinaryOperation::Subtract))
                continue;
            for (const unsigned side : {0U, 1U}) {
                if (side == 1 && step.binary == BinaryOperation::Subtract) break;
                if (step.operands[side] != base) continue;
                const auto& amount = function.values[step.operands[1U - side].value];
                if (amount.kind == ValueKind::ConstantInteger && amount.integer == 1 &&
                    amount.integer_high == 0)
                    return ConditionalStep{base, step.binary, on_true};
            }
        }
        return std::nullopt;
    };
    const auto emit_step = [&](ManagedValue& result, const ConditionalStep& step) {
        const auto append = [&](ManagedValue value) {
            value.id = {static_cast<std::uint32_t>(function.values.size())};
            const auto id = value.id;
            function.values.push_back(std::move(value));
            owner.values.push_back(id);
            return id;
        };
        auto amount = condition;
        if (!step.on_true) {
            ManagedValue inverted;
            inverted.location = result.location;
            inverted.inline_site = result.inline_site;
            inverted.type = function.values[amount.value].type;
            inverted.kind = ValueKind::Unary;
            inverted.unary = UnaryOperation::IsZero;
            inverted.operands = {amount};
            amount = append(std::move(inverted));
        }
        if (function.values[amount.value].type != result.type) {
            auto extended = make_cast(function, hir_module, result.type,
                                      CastOperation::ZeroExtend, amount);
            extended.location = result.location;
            extended.inline_site = result.inline_site;
            amount = append(std::move(extended));
        }
        result.kind = ValueKind::Binary;
        result.binary = step.operation;
        result.operands = {step.base, amount};
    };
    const auto& condition_value = function.values[condition.value];
    const auto tested_against_zero = [&](bool equality_only) -> std::optional<ValueId> {
        if (condition_value.kind == ValueKind::Unary &&
            condition_value.unary == UnaryOperation::IsZero) {
            return condition_value.operands.front();
        }
        if (condition_value.kind != ValueKind::Binary ||
            !comparison(condition_value.binary) ||
            (equality_only && condition_value.binary != BinaryOperation::Equal &&
             condition_value.binary != BinaryOperation::NotEqual)) return std::nullopt;
        for (unsigned side : {0U, 1U}) {
            const auto literal = condition_value.operands[side];
            if (constant_integer(function.values[literal.value], {}))
                return condition_value.operands[1U - side];
        }
        return std::nullopt;
    };
    // A one-bit branch can bypass the floating negation. A flags-based
    // select executes the test, negation and floating select on both paths.
    const auto can_skip_negation = [&](ValueId first, ValueId second) {
        const auto bit_branch = subtarget.target().cost_model.bit_test_branch;
        if (!bit_branch || !subtarget.has_instruction(*bit_branch) ||
            !options.compare_branch_fusion || !options.reorder_blocks ||
            options.optimize_for != OptimizationGoal::Speed || options.if_conversion_limit_explicit)
            return false;
        const auto negates = [&](ValueId changed, ValueId original) {
            const auto& value = function.values[changed.value];
            if (value.kind != ValueKind::Unary || value.unary != UnaryOperation::Negate ||
                value.operands.front() != original) return false;
            bool in_arm = false;
            for (const auto* arm : arms) {
                for (const auto id : arm->values) {
                    if (id == changed) in_arm = true;
                    else if (if_conversion_cost(function.values[id.value], hir_module, options)) return false;
                }
            }
            return in_arm;
        };
        if (!negates(first, second) && !negates(second, first)) return false;
        auto masked = tested_against_zero(true);
        while (masked && function.values[masked->value].type == hir_module.builtin(BuiltinType::Bool)) {
            const auto& predicate = function.values[masked->value];
            if (predicate.kind != ValueKind::Binary ||
                (predicate.binary != BinaryOperation::Equal && predicate.binary != BinaryOperation::NotEqual))
                break;
            const bool zero_left = constant_integer(function.values[predicate.operands[0].value], {});
            const bool zero_right = constant_integer(function.values[predicate.operands[1].value], {});
            if (zero_left == zero_right) break;
            masked = predicate.operands[zero_left ? 1U : 0U];
        }
        if (!masked) return false;
        const auto& mask = function.values[masked->value];
        if (mask.kind != ValueKind::Binary || mask.binary != BinaryOperation::BitAnd ||
            type_bits(hir_module, mask.type) > hir_module.address_bits) return false;
        return std::ranges::any_of(mask.operands, [&](ValueId id) {
            const auto& value = function.values[id.value];
            return value.kind == ValueKind::ConstantInteger &&
                   !value.integer_high && std::has_single_bit(value.integer);
        });
    };
    const auto selects_decrement = [&](ValueId arm, hir::TypeId type) {
        const auto tested = tested_against_zero(true);
        if (!tested) return false;
        const auto& step = function.values[arm.value];
        if (step.type != type || function.values[tested->value].type != type ||
            step.kind != ValueKind::Binary || step.operands.front() != *tested)
            return false;
        const auto& amount = function.values[step.operands[1].value];
        return (step.binary == BinaryOperation::Subtract && constant_integer(amount, 1)) ||
               (step.binary == BinaryOperation::Add &&
                constant_integer(amount, mask_to(bit_not(UInt128{}), type_bits(hir_module, type))));
    };
    const auto sign_adjustment = [&](ValueId first, ValueId second, hir::TypeId type)
        -> std::optional<std::uint64_t> {
        if (condition_value.kind != ValueKind::Binary ||
            (condition_value.binary != BinaryOperation::SignedLess &&
             condition_value.binary != BinaryOperation::SignedGreaterEqual) ||
            !constant_integer(function.values[condition_value.operands[1].value], {}))
            return std::nullopt;
        const auto tested = condition_value.operands[0];
        if ((first != tested && second != tested) ||
            std::find(owner.values.begin(), owner.values.end(), tested) == owner.values.end())
            return std::nullopt;
        const auto& producer = function.values[tested.value];
        if (producer.kind != ValueKind::Binary || producer.type != type ||
            (producer.binary != BinaryOperation::Add &&
             producer.binary != BinaryOperation::Subtract &&
             producer.binary != BinaryOperation::BitAnd &&
             producer.binary != BinaryOperation::BitOr &&
             producer.binary != BinaryOperation::BitXor)) return std::nullopt;
        const auto& adjusted = function.values[(first == tested ? second : first).value];
        if (adjusted.kind != ValueKind::Binary || adjusted.binary != BinaryOperation::Add)
            return std::nullopt;
        for (unsigned side : {0U, 1U}) {
            if (adjusted.operands[side] != tested) continue;
            const auto& offset = function.values[adjusted.operands[1U - side].value];
            if (offset.kind == ValueKind::ConstantInteger) return offset.integer;
        }
        return std::nullopt;
    };
    const auto local_condition = [&] {
        return std::find(owner.values.begin(), owner.values.end(), condition) != owner.values.end();
    };
    bool selects_branch = false;
    std::optional<std::pair<ValueId, ValueId>> size_selection;
    const auto select_cost =
        [&](hir::TypeId type, ValueId first, ValueId second) -> std::optional<unsigned> {
        const bool floating = floating_type(hir_module, type);
        const auto bits = type_bits(hir_module, type);
        if (bits == 0 || bits > 64 ||
            (!floating && !if_conversion_scalar_type(hir_module, type))) {
            return std::nullopt;
        }
        const bool ordered_extremum =
            floating && condition_value.kind == ValueKind::Binary &&
            (condition_value.binary == BinaryOperation::SignedLess ||
             condition_value.binary == BinaryOperation::SignedGreater) &&
            condition_value.operands.size() == 2 &&
            ((condition_value.operands[0] == first && condition_value.operands[1] == second) ||
             (condition_value.operands[0] == second && condition_value.operands[1] == first)) &&
            local_condition() &&
            exception_behavior(function, hir_module, options.floating_environment) ==
                floating::ExceptionBehavior::Ignore;
        if (price_size) {
            if (first == second) return 0U;
            const auto selected = std::pair{first, second};
            if (size_selection && *size_selection != selected) return std::nullopt;
            const SelectSizeQuery query{
                {bits, floating}, tested_against_zero(false).has_value(),
                arms.size() == 2,
                selects_decrement(first, type) || selects_decrement(second, type),
                sign_adjustment(first, second, type),
                ordered_extremum,
            };
            const auto delta = subtarget.target().cost_model.select_size_delta(
                subtarget, options, query);
            if (!delta || *delta > 0) return std::nullopt;
            size_selection = selected;
            return cost_scale;
        }
        const auto price = subtarget.target().cost_model.ordered_extremum_cost;
        if (ordered_extremum && options.compare_select_fusion && price) {
            if (const auto cost = price(bits)) return *cost * cost_scale;
        }
        if (floating && first != second && can_skip_negation(first, second))
            return std::nullopt;
        // The arm already pays for the arithmetic. Charge one word
        // for the predicate as a value, even without a conditional move.
        if (conditional_step(type, first, second)) return cost_scale;
        const auto& comparison = function.values[condition.value];
        const bool floating_comparison =
            floating && comparison.kind == ValueKind::Binary &&
            comparison.operands.size() == 2 &&
            floating_type(hir_module,
                          function.values[comparison.operands[0].value].type) &&
            type_bits(hir_module,
                      function.values[comparison.operands[0].value].type) ==
                bits && local_condition();
        auto cost = subtarget.select_cost({bits, floating, floating_comparison});
        // The vectorizer tests a private copy of this loop and only
        // keeps it when the whole map can be packed. A vector select
        // can be branchless even where the scalar choice needs a jump.
        if (!cost && packed_trial) {
            for (const auto& width : subtarget.vector_widths()) {
                if (width.bits <= bits || !width.supports(subtarget, floating, bits)) continue;
                const auto path = subtarget.vector_operation(
                    {CostedVectorOperation::Select, bits, width.bits, floating});
                if (path && !path->empty()) {
                    cost = static_cast<unsigned>(path->size());
                    break;
                }
            }
        }
        if (!cost && floating) return std::nullopt;
        if (!cost) selects_branch = true;
        // A low bit of a qword can index the two literal doubles directly.
        // The arm costs already account for the address and load.
        if (floating && bits == 64 && subtarget.target().cost_model.indexed_double_literal_select &&
            options.machine_combine && options.machine_dce && options.optimize_for == OptimizationGoal::Speed &&
            options.code_model != CodeModel::Medium && options.code_model != CodeModel::Large &&
            function.values[first.value].kind == ValueKind::ConstantFloating &&
            function.values[second.value].kind == ValueKind::ConstantFloating &&
            comparison.kind == ValueKind::Binary && comparison.operands.size() == 2 &&
            (comparison.binary == BinaryOperation::Equal || comparison.binary == BinaryOperation::NotEqual)) {
            const auto& mask = function.values[comparison.operands[0].value];
            const auto& zero = function.values[comparison.operands[1].value];
            if (zero.kind == ValueKind::ConstantInteger && !zero.integer && !zero.integer_high &&
                mask.kind == ValueKind::Binary && mask.binary == BinaryOperation::BitAnd &&
                mask.operands.size() == 2 && type_bits(hir_module, mask.type) == 64) {
                const auto& bit = function.values[mask.operands[1].value];
                if (bit.kind == ValueKind::ConstantInteger && !bit.integer_high &&
                    bit.integer <= 8 && std::has_single_bit(bit.integer)) return cost_scale;
            }
        }
        // A mask waits for the integer condition as well as both arms.
        // A predicted branch can start its chosen arm before the test resolves.
        // Two literals may instead select their bit patterns in an integer register.
        if (floating && !floating_comparison && cost && first != second &&
            options.expensive_optimizations && !options.if_conversion_limit_explicit &&
            subtarget.target().cost_model.scalar_select_mask &&
            (function.values[first.value].kind != ValueKind::ConstantFloating ||
             function.values[second.value].kind != ValueKind::ConstantFloating) &&
            counter_condition(function, condition)) {
            // Charge for materializing the predicate and for the serialized
            // mask-to-result latency on top of the unconditional work.
            return (1U + *cost + *cost) * cost_scale;
        }
        return cost.value_or(1U) * cost_scale;
    };
    // How often a sample profile saw each path. A triangle's join counts
    // both, so measure its arm against the owner.
    const auto observed_paths = [&]() -> std::optional<std::pair<std::uint64_t, std::uint64_t>> {
        if (counts.empty()) return std::nullopt;
        const auto& first = counts[arms.front()->id.value];
        const auto& other = counts[arms.size() == 2 ? falsity_id.value : owner.id.value];
        if (!first.observed || !other.observed || (!first.executions && !other.executions)) return std::nullopt;
        if (arms.size() == 2) return std::pair{first.executions, other.executions};
        if (first.executions > other.executions) return std::nullopt;
        return std::pair{first.executions, other.executions - first.executions};
    };
    const auto profitable = [&](unsigned cost, bool single_result) {
        const auto observed = observed_paths();
        const auto balanced = [](std::uint64_t a, std::uint64_t b, std::uint64_t ratio) {
            return std::min(a, b) > std::max(a, b) / ratio;
        };
        const unsigned limit = selects_branch && !options.if_conversion_limit_explicit
            ? 0U : options.if_conversion_limit * cost_scale;
        // Work of a path that hardly ever runs is cheaper behind its branch.
        if (cost <= limit) {
            if (cost <= cost_scale || price_size || options.if_conversion_limit_explicit) return true;
            if (observed) return balanced(observed->first, observed->second, 64);
            return hir_module.has_sample_profile || !expected_condition(function, condition);
        }
        if (cost > options.if_conversion_memory_limit * cost_scale ||
            ((price_size || selects_branch) && !options.if_conversion_memory_limit_explicit))
            return false;
        // Limit the sign heuristic to one result. Multiple selects keep
        // both sets of operands live and can force extra saves in a loop.
        // A sign already tested in another block can be correlated with
        // earlier branches and need a fresh mask from a saved boolean.
        if (!unpredictable_memory_condition(function, hir_module, condition) &&
            !(single_result && computed_memory_sign(function, hir_module, condition) &&
              local_condition()))
            return false;

        // At 8:1 or stronger, predicting the common path misses at most
        // once in nine. Prefer observed counts to static odds.
        if (observed) return balanced(observed->first, observed->second, 8);
        const auto odds = condition_probability(function, condition);
        return balanced(odds, branch_certain - odds, 8);
    };
    const auto arm_cost = [&](const ManagedBlock& arm) {
        unsigned result{};
        // Forwarded loads leave their addresses behind. An arm of which the
        // join reads nothing does nothing.
        const auto computed = [&](ValueId id) {
            for (; function.values[id.value].kind == ValueKind::Cast; id = function.values[id.value].operands.front())
                if (if_conversion_cost(function.values[id.value], hir_module, options)) break;
            return std::ranges::find(arm.values, id) != arm.values.end();
        };
        if (!(arm.terminator.value && computed(*arm.terminator.value)) &&
            std::ranges::none_of(arm.terminator.successors, [&](BlockId join) {
                return std::ranges::any_of(function.blocks[join.value].values, [&](ValueId id) {
                    return std::ranges::any_of(function.values[id.value].incoming, [&](const PhiIncoming& edge) {
                        return edge.predecessor == arm.id && computed(edge.value);
                    });
                });
            })) return result;
        for (const auto id : arm.values) {
            const auto& value = function.values[id.value];
            if (hoisted_constants && value.kind == ValueKind::ConstantInteger) continue;
            result += if_conversion_cost(value, hir_module, options);
            // A speculative address needs a separate scale operation when
            // the target cannot include the stride in its addressing mode.
            const auto indexed = subtarget.target().cost_model.indexed_displacement;
            if (indexed && options.optimize_for == OptimizationGoal::Speed &&
                value.kind == ValueKind::IndexedAddress &&
                function.values[value.operands[1].value].kind != ValueKind::ConstantInteger) {
                const auto& pointer = hir_module.type(value.type);
                const auto stride = pointer.pointee
                    ? storage_size(hir_module, *pointer.pointee, subtarget.target()) : 1U;
                if (stride && !indexed(stride, 0)) result += cost_scale;
            }
        }
        return result;
    };
    const auto disconnect = [&](ManagedBlock& arm) {
        disconnect_block(function, arm);
    };

    if (arms.size() == 2 &&
        truth.terminator.kind == TerminatorKind::Return &&
        falsity.terminator.kind == TerminatorKind::Return &&
        truth.terminator.successors.empty() &&
        falsity.terminator.successors.empty()) {
        if (truth.terminator.value.has_value() !=
            falsity.terminator.value.has_value()) {
            return false;
        }
        std::optional<ValueId> selected;
        if (truth.terminator.value) {
            const auto truth_value = *truth.terminator.value;
            const auto falsity_value = *falsity.terminator.value;
            const auto type = function.values[truth_value.value].type;
            const auto selection_cost = select_cost(type, truth_value, falsity_value);
            if (function.values[falsity_value.value].type != type ||
                !selection_cost ||
                !profitable(arm_cost(truth) + arm_cost(falsity) +
                            *selection_cost, true)) {
                return false;
            }
            ManagedValue value;
            value.location = owner.terminator.location;
            value.type = type;
            value.kind = ValueKind::Select;
            value.operands = {condition, truth_value, falsity_value};
            if (const auto step = conditional_step(type, truth_value, falsity_value))
                emit_step(value, *step);
            value.id = {static_cast<std::uint32_t>(function.values.size())};
            selected = value.id;
            function.values.push_back(std::move(value));
        }

        if (selected) {
            // As below, neither arm's statements run by themselves.
            for (const auto* arm : arms)
                for (const auto id : arm->values) function.values[id.value].location.moved = true;
            owner.values.insert(owner.values.end(), truth.values.begin(),
                                truth.values.end());
            owner.values.insert(owner.values.end(), falsity.values.begin(),
                                falsity.values.end());
            owner.values.push_back(*selected);
            owner.terminator.effect = join_arm_effects();
        }
        truth.values.clear();
        falsity.values.clear();
        owner.terminator.kind = TerminatorKind::Return;
        owner.terminator.value = selected;
        owner.terminator.successors.clear();
        disconnect(truth);
        disconnect(falsity);
        return true;
    }

    if (std::any_of(arms.begin(), arms.end(), [](const ManagedBlock* arm) {
            return arm->terminator.kind != TerminatorKind::Branch ||
                   arm->terminator.successors.size() != 1;
        }) ||
        arms.front()->terminator.successors !=
            arms.back()->terminator.successors) {
        return false;
    }

    const auto merge_id = arms.front()->terminator.successors.front();
    if (merge_id == owner.id ||
        std::any_of(arms.begin(), arms.end(), [&](const ManagedBlock* arm) {
            return arm->id == merge_id;
        })) {
        return false;
    }
    auto& merge = function.blocks[merge_id.value];
    const bool shared_join = merge.predecessors.size() > 2;
    if ((shared_join && !price_shared_join) ||
        std::find(merge.predecessors.begin(), merge.predecessors.end(),
                  truth_source) == merge.predecessors.end() ||
        std::find(merge.predecessors.begin(), merge.predecessors.end(),
                  falsity_source) == merge.predecessors.end()) {
        return false;
    }

    struct Selection {
        ValueId result;
        ValueId truth;
        ValueId falsity;
    };
    std::vector<Selection> selections;
    unsigned selections_cost{};
    unsigned distinct_selections{};
    bool steps_only = true;
    for (const auto id : merge.values) {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Phi) continue;
        if (value.incoming.size() != merge.predecessors.size()) return false;
        const auto truth_value = std::find_if(
            value.incoming.begin(), value.incoming.end(),
            [&](const PhiIncoming& incoming) {
                return incoming.predecessor == truth_source;
            });
        const auto falsity_value = std::find_if(
            value.incoming.begin(), value.incoming.end(),
            [&](const PhiIncoming& incoming) {
                return incoming.predecessor == falsity_source;
            });
        if (truth_value == value.incoming.end() ||
            falsity_value == value.incoming.end()) {
            return false;
        }
        if (truth_value->value != falsity_value->value &&
            !conditional_step(value.type, truth_value->value, falsity_value->value))
            steps_only = false;
        const auto selection_cost =
            select_cost(value.type, truth_value->value, falsity_value->value);
        if (!selection_cost) return false;
        // Phis with equal incoming values become one select once value
        // numbering merges them, and a phi of one value needs none.
        if (truth_value->value != falsity_value->value &&
            std::none_of(selections.begin(), selections.end(),
                         [&](const Selection& prior) {
                             return prior.truth == truth_value->value &&
                                    prior.falsity == falsity_value->value;
                         })) {
            selections_cost += *selection_cost;
            ++distinct_selections;
        }
        selections.push_back(
            {id, truth_value->value, falsity_value->value});
    }
    if (selections.empty()) return false;

    auto speculative_cost = selections_cost;
    for (const auto* arm : arms) speculative_cost += arm_cost(*arm);
    if (!profitable(speculative_cost, distinct_selections == 1)) return false;
    // A merged or compound predicate cannot feed the selects directly
    // from a comparison. On targets with expensive boolean materialization,
    // keep a branch when the selects alone cost more than both transfers.
    const auto& test = function.values[condition.value];
    const bool compound = test.kind == ValueKind::Phi ||
        (test.kind == ValueKind::Binary &&
         (test.binary == BinaryOperation::BitOr || test.binary == BinaryOperation::BitAnd));
    if (compound && !steps_only && selections_cost > 2 * cost_scale &&
        options.optimize_for == OptimizationGoal::Speed &&
        !options.if_conversion_limit_explicit && !options.if_conversion_memory_limit_explicit &&
        subtarget.integer_operation_instructions(
            CostedIntegerOperation::CompareGreaterEqualResult, {32, false}).value_or(0) > 2) {
        return false;
    }
    // A zero branch on the reused counter needs no flags-producing test.
    // Compare its transfer and weighted arm work with the test, select
    // and speculative work paid on both paths.
    if (!selects_branch && selections_cost && !steps_only &&
        speculative_cost > selections_cost && branch_cost &&
        subtarget.target().cost_model.cheaper_zero_branch &&
        options.optimize_for == OptimizationGoal::Speed &&
        options.compare_branch_fusion && options.reorder_blocks &&
        !options.if_conversion_limit_explicit && !options.if_conversion_memory_limit_explicit) {
        if (const auto odds = loop_exit_retest_probability(function, owner.id)) {
            const auto truth_cost = truth_source != owner.id ? arm_cost(truth) : 0U;
            const auto falsity_cost = falsity_source != owner.id ? arm_cost(falsity) : 0U;
            const auto cold_odds = std::min(*odds, branch_certain - *odds);
            const auto cold_cost = *odds < branch_certain / 2 ? truth_cost : falsity_cost;
            const auto hot_cost = truth_cost + falsity_cost - cold_cost;
            if (cold_cost > hot_cost && cold_odds < branch_certain / 2) {
                const auto transfer = branch_cost * cost_scale;
                const auto extra_transfer = hot_cost ? transfer
                    : apply_branch_probability(transfer, cold_odds);
                const auto branchy = transfer + hot_cost + extra_transfer +
                    apply_branch_probability(cold_cost - hot_cost, cold_odds);
                if (branchy < speculative_cost + cost_scale) return false;
            }
        }
    }
    // A partial diamond still enters the shared join. Charge its selects
    // against the removed branch, and keep the ordinary speculation budget.
    // A boolean-valued increment pays for one predicate operation even
    // on targets without an explicit branch latency in the model.
    // Selecting a compared value and its index can share one test and
    // replace both a transfer and an incoming copy at the join.
    const bool pair = shared_join && options.compare_select_fusion && selections.size() == 2 &&
        condition_value.kind == ValueKind::Binary && comparison(condition_value.binary) &&
        std::ranges::any_of(selections, [&](const Selection& s) {
            return s.truth == condition_value.operands[0] && s.falsity == condition_value.operands[1] &&
                   function.values[s.truth.value].kind == ValueKind::PointerLoad &&
                   function.values[s.falsity.value].kind == ValueKind::PointerLoad;
        });
    const auto shared_join_budget = pair ? std::max(1U, branch_cost) + 1 :
                                    steps_only || packed_trial ? std::max(1U, branch_cost) : branch_cost;
    if (shared_join && (selects_branch || shared_join_budget == 0 ||
        selections_cost > shared_join_budget * cost_scale)) return false;

    for (const auto* arm : arms) {
        const auto values = arm->values;
        // Both arms now run speculatively. Neither executes its
        // source assignments until the select has chosen a result.
        for (auto id : values) function.values[id.value].location.moved = true;
        owner.values.insert(owner.values.end(), values.begin(), values.end());
    }
    owner.terminator.effect = join_arm_effects();
    std::unordered_set<std::uint32_t> selected_ids;
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    const auto constant_bool = [&](ValueId id, std::uint64_t truth_value) {
        const auto& candidate = function.values[id.value];
        return candidate.kind == ValueKind::ConstantInteger &&
               candidate.integer == truth_value && candidate.integer_high == 0;
    };
    for (const auto& selection : selections) {
        auto selected = selection.result;
        if (shared_join) {
            auto value = function.values[selected.value];
            value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            selected = value.id;
            function.values.push_back(std::move(value));
            auto& incoming = function.values[selection.result.value].incoming;
            erase_if(incoming, [&](const PhiIncoming& edge) {
                return edge.predecessor == truth_source || edge.predecessor == falsity_source;
            });
            incoming.push_back({owner.id, selected});
        }
        auto value = function.values[selected.value];
        value.incoming.clear();
        // A merge that a later statement needs is now made at the test.
        value.location.moved |= value.location.line != owner.terminator.location.line;
        // A boolean chosen against false or true is the condition's and or
        // or: `a && b` and `a || b` as values.
        if (boolean && value.type == *boolean &&
            function.values[condition.value].type == *boolean &&
            (constant_bool(selection.falsity, 0) ||
             constant_bool(selection.truth, 1))) {
            const bool conjunction = constant_bool(selection.falsity, 0);
            value.kind = ValueKind::Binary;
            value.binary = conjunction ? BinaryOperation::BitAnd
                                       : BinaryOperation::BitOr;
            value.operands = {condition, conjunction ? selection.truth
                                                     : selection.falsity};
        } else if (const auto step = conditional_step(value.type, selection.truth, selection.falsity)) {
            emit_step(value, *step);
        } else {
            value.kind = ValueKind::Select;
            value.operands = {condition, selection.truth, selection.falsity};
        }
        function.values[selected.value] = std::move(value);
        owner.values.push_back(selected);
        if (!shared_join) selected_ids.insert(selected.value);
    }
    std::erase_if(merge.values, [&](ValueId id) {
        return selected_ids.contains(id.value);
    });
    for (auto* arm : arms) {
        // A removed arm can still carry an assignment for which no
        // result is selected, such as an immediately overwritten sum.
        forward_debug_bindings(function, arm->id, merge_id);
        arm->values.clear();
    }

    owner.terminator.kind = TerminatorKind::Branch;
    owner.terminator.value.reset();
    owner.terminator.successors = {merge_id};
    const auto replaced = [&](BlockId source) {
        return source == truth_source || source == falsity_source;
    };
    std::erase_if(merge.predecessors, replaced);
    merge.predecessors.push_back(owner.id);
    auto& merge_effect = function.effects[merge.effect.value];
    std::erase_if(merge_effect.incoming, [&](const EffectIncoming& edge) {
        return replaced(edge.predecessor);
    });
    merge_effect.incoming.push_back({owner.id, owner.terminator.effect});

    for (auto* arm : arms) disconnect(*arm);

    // The converted diamond leaves OWNER branching to a single-predecessor
    // merge. Fold that linear edge immediately. Besides removing a redundant
    // jump, this keeps chains of source-level `if` statements in one MIR loop
    // body so the loop vectorizer can see nested selects as a single packed
    // expression.
    if (!shared_join) absorb_linear_successor(function, owner.id, merge_id, forwarded);
    return true;
}

struct BitwiseTest {
    ValueId tested;
    BinaryOperation comparison;
};

// Normalize integer sign/zero tests without looking through width changes.
std::optional<BitwiseTest> bitwise_test(const ManagedFunction& function,
                                      const hir::Module& module, ValueId id) {
    const auto& value = function.values[id.value];
    if (value.kind == ValueKind::Unary &&
        value.unary == UnaryOperation::IsZero && value.operands.size() == 1 &&
        integer_type(module, function.values[value.operands[0].value].type)) {
        return BitwiseTest{value.operands[0], BinaryOperation::Equal};
    }
    if (value.kind != ValueKind::Binary || value.operands.size() != 2) {
        return std::nullopt;
    }
    for (const unsigned side : {0U, 1U}) {
        if (!constant_integer(function.values[value.operands[side].value], {}))
            continue;
        const auto tested = value.operands[1U - side];
        if (!integer_type(module, function.values[tested.value].type)) continue;
        auto operation = value.binary;
        if (side == 0) {
            if (operation == BinaryOperation::SignedGreater)
                operation = BinaryOperation::SignedLess;
            else if (operation == BinaryOperation::SignedLessEqual)
                operation = BinaryOperation::SignedGreaterEqual;
            else if (operation != BinaryOperation::Equal &&
                     operation != BinaryOperation::NotEqual)
                continue;
        }
        if (operation == BinaryOperation::Equal ||
            operation == BinaryOperation::NotEqual ||
            operation == BinaryOperation::SignedLess ||
            operation == BinaryOperation::SignedGreaterEqual) {
            return BitwiseTest{tested, operation};
        }
    }
    return std::nullopt;
}

// GCC match.pd/fold_truth_andor_1 and LLVM foldAndOrOfICmps use these
// identities: zero tests merge with OR, sign tests with OR or AND.
std::optional<BinaryOperation> combined_bitwise_test(
    const ManagedFunction& function,
    const std::optional<BitwiseTest>& left,
    const std::optional<BitwiseTest>& right, bool conjunction) {
    if (!left || !right || left->comparison != right->comparison ||
        function.values[left->tested.value].type !=
            function.values[right->tested.value].type) {
        return std::nullopt;
    }
    switch (left->comparison) {
    case BinaryOperation::Equal:
        if (conjunction) return BinaryOperation::BitOr;
        break;
    case BinaryOperation::NotEqual:
        if (!conjunction) return BinaryOperation::BitOr;
        break;
    case BinaryOperation::SignedLess:
        return conjunction ? BinaryOperation::BitAnd : BinaryOperation::BitOr;
    case BinaryOperation::SignedGreaterEqual:
        return conjunction ? BinaryOperation::BitOr : BinaryOperation::BitAnd;
    default: break;
    }
    return std::nullopt;
}

bool combine_branch_conditions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, std::size_t owner_index,
    const CompilerOptions& options,
    std::unordered_map<std::uint32_t, EffectId>& forwarded,
    CombinedTests tests, std::optional<LoopForest>* loops = nullptr) {
    const bool conditions = tests == CombinedTests::All;
    const auto& owner = function.blocks[owner_index];
    const auto boolean = hir_module.builtin(BuiltinType::Bool);
    if (owner.terminator.kind != TerminatorKind::ConditionalBranch ||
        !owner.terminator.value || owner.terminator.successors.size() != 2 ||
        owner.terminator.successors[0] == owner.terminator.successors[1] ||
        !boolean ||
        function.values[owner.terminator.value->value].kind == ValueKind::MachineInstruction ||
        function.values[owner.terminator.value->value].type != *boolean) {
        return false;
    }
    const auto labeled = [&](BlockId id) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const ManagedLabel& label) {
                               return label.block == id;
                           });
    };
    constexpr unsigned cost_scale = 100;
    std::optional<DominatorTree> dominance;
    // Side 0 combines `a && b` (the second test on the true edge), side 1
    // `a || b` (on the false edge).
    for (const unsigned side : {0U, 1U}) {
        const auto owner_id = function.blocks[owner_index].id;
        const auto inner_id = function.blocks[owner_index].terminator.successors[side];
        const auto common_id =
            function.blocks[owner_index].terminator.successors[1U - side];
        const auto& inner = function.blocks[inner_id.value];
        if (inner_id == owner_id ||
            inner.predecessors != std::vector<BlockId>{owner_id} ||
            labeled(inner_id) ||
            inner.terminator.kind != TerminatorKind::ConditionalBranch ||
            !inner.terminator.value || inner.terminator.successors.size() != 2 ||
            inner.terminator.successors[1U - side] != common_id ||
            function.values[inner.terminator.value->value].kind == ValueKind::MachineInstruction ||
            function.values[inner.terminator.value->value].type != *boolean) {
            continue;
        }
        const auto target_id = inner.terminator.successors[side];
        const auto& target = function.blocks[target_id.value];
        if (target_id == common_id || target_id == owner_id ||
            target_id == inner_id ||
            std::find(target.predecessors.begin(), target.predecessors.end(),
                      owner_id) != target.predecessors.end()) {
            continue;
        }
        const auto& common = function.blocks[common_id.value];
        const bool distinguishes = std::any_of(
            common.values.begin(), common.values.end(), [&](ValueId id) {
                const auto& phi = function.values[id.value];
                if (phi.kind != ValueKind::Phi) return false;
                const auto from = [&](BlockId predecessor)
                    -> std::optional<ValueId> {
                    for (const auto& incoming : phi.incoming) {
                        if (incoming.predecessor == predecessor) {
                            return incoming.value;
                        }
                    }
                    return std::nullopt;
                };
                return from(owner_id) != from(inner_id);
            });
        if (distinguishes) continue;
        if (tests == CombinedTests::LateRanges &&
            keep_equality_tests(function, hir_module, owner_id, inner_id, target_id, common_id,
                                options.optimize_for == OptimizationGoal::Size ||
                                options.optimize_for == OptimizationGoal::MinimumSize)) continue;
        const auto range = options.tree_reassoc && tests != CombinedTests::Bits
            ? combined_range(function, hir_module,
                             *function.blocks[owner_index].terminator.value,
                             *inner.terminator.value, side == 0)
            : std::nullopt;
        // The combined tests hold for some values but not all.
        const bool range_test =
            range && range->length != UInt128{} &&
            range->length != range_modulus(range->bits) &&
            modular_multiply_type(hir_module,
                                  function.values[range->tested.value].type);
        auto masked = options.tree_reassoc && tests != CombinedTests::Bits && !range_test ? masked_comparison(
            function, hir_module, subtarget,
            *owner.terminator.value, *inner.terminator.value, side == 0) : std::nullopt;
        if (masked) {
            const auto tested = comparison_range(function, hir_module, *owner.terminator.value)->tested;
            if (continues_equality_test(function, hir_module, owner_id, tested) ||
                tests_equality(function, hir_module, target_id, tested)) masked.reset();
        }
        const bool ranges = tests == CombinedTests::Ranges || tests == CombinedTests::LateRanges;
        if (ranges && !range_test && !masked) continue;
        const auto first_test = bitwise_test(
            function, hir_module, *owner.terminator.value);
        const auto second_test = bitwise_test(
            function, hir_module, *inner.terminator.value);
        const auto bitwise = !ranges ? combined_bitwise_test(
            function, first_test, second_test, side == 0)
            : std::nullopt;
        const auto factored = bitwise ? factored_bitwise_constant(
            function, hir_module, *bitwise,
            first_test->tested, second_test->tested) : std::nullopt;
        // A factored mask, or one comparison of both fields, replaces the
        // second operand's operation only if that operation and its
        // comparison will actually become dead.
        bool replaces_comparisons = false;
        std::optional<ValueId> replaced;
        if (bitwise && options.tree_dce) {
            const UseLists uses(function);
            replaces_comparisons = uses.uses(*owner.terminator.value).size() == 1 &&
                uses.uses(*inner.terminator.value).size() == 1;
            if (factored && replaces_comparisons && uses.uses(second_test->tested).size() == 1)
                replaced = second_test->tested;
        }
        if (masked && masked->join == BinaryOperation::ShiftLeft && options.tree_dce) {
            const auto field = comparison_range(function, hir_module, *inner.terminator.value)->tested;
            const UseLists uses(function);
            if (uses.uses(*inner.terminator.value).size() == 1 && uses.uses(field).size() == 1) replaced = field;
        }
        unsigned cost = cost_scale;
        // The second block's work besides its comparison and constants.
        unsigned other_cost = 0;
        bool speculatable = true;
        for (const auto id : inner.values) {
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Phi) {
                speculatable = false;
            } else if (value.kind == ValueKind::PointerLoad ||
                       value.kind == ValueKind::GlobalLoad) {
                if (!dominance) dominance.emplace(function);
                speculatable = dereferenceable_load(
                    value, function, hir_module, subtarget.target(),
                    *dominance, owner_id);
            } else {
                speculatable = safely_speculatable_for_if_conversion(
                                   value, function, hir_module) ||
                               speculatable_floating_value(
                                   value, function, hir_module,
                                   options.floating_environment);
            }
            if (!speculatable) break;
            const auto value_cost =
                if_conversion_cost(value, hir_module, options);
            cost += value_cost;
            if (id != *inner.terminator.value &&
                value.kind != ValueKind::ConstantInteger &&
                id != replaced) {
                other_cost += value_cost;
            }
        }
        if (!speculatable) continue;
        // Without a branchless select, the combined condition rarely
        // becomes one branch. Keep the target's normal speculation budget.
        const bool branchless =
            subtarget.select_cost({32, false, false}).has_value();
        unsigned limit = branchless || options.if_conversion_limit_explicit
            ? options.if_conversion_limit * cost_scale : 0U;
        if ((branchless || options.if_conversion_memory_limit_explicit) &&
            unpredictable_memory_condition(function, hir_module,
                                           *inner.terminator.value)) {
            limit = std::max(limit,
                             options.if_conversion_memory_limit * cost_scale);
        }
        // A bitwise test pays with the removed branch only when its
        // operands need no extra work, after factoring a common mask.
        // Otherwise charge the entire combination to the normal budget.
        const bool cheap_bitwise = replaces_comparisons && other_cost == 0;
        if (tests == CombinedTests::Bits && !cheap_bitwise) continue;
        // At the fused compare/branch end of the cost scale a predictable
        // loop exit buys no budget for materializing two flags and testing
        // their combination. Keep single-test folds and explicit budgets.
        const auto balance = std::min(100U, options.risc_cisc_balance);
        if (conditions && balance && !range_test && !masked && !bitwise &&
            !options.if_conversion_limit_explicit && !options.if_conversion_memory_limit_explicit &&
            cost <= limit && limit <= options.if_conversion_limit * cost_scale) {
            if (!*loops) {
                if (!dominance) dominance.emplace(function);
                loops->emplace(function, *dominance);
            }
            if (const auto loop = (*loops)->innermost_loop(owner_id)) {
                const auto& members = (*loops)->loops()[*loop].blocks;
                if (members.contains(common_id.value) != members.contains(target_id.value))
                    limit = limit * (100U - balance) / 100U;
            }
        }
        if (range_test || masked ? other_cost > (conditions ? limit : 0U)
                       : !cheap_bitwise && cost > limit) {
            continue;
        }

        std::vector<ValueId> emitted;
        ManagedValue combined;
        combined.type = *boolean;
        combined.kind = ValueKind::Binary;
        if (range_test || masked) {
            const auto comparison = masked ? emit_masked_comparison(
                function, hir_module, *masked, inner.terminator.location, inner.terminator.inline_site, emitted)
                : emit_range_comparison(
                function, hir_module, *range, inner.terminator.location,
                inner.terminator.inline_site, emitted);
            combined.binary = comparison->operation;
            combined.operands = {comparison->offset, comparison->span};
        } else if (bitwise) {
            ManagedValue bits;
            bits.id = {static_cast<std::uint32_t>(function.values.size())};
            bits.type = function.values[first_test->tested.value].type;
            bits.kind = ValueKind::Binary;
            bits.binary = factored ? factored->operation : *bitwise;
            bits.operands = {first_test->tested, second_test->tested};
            if (factored) {
                ManagedValue mask;
                mask.id = bits.id;
                mask.type = bits.type;
                mask.location = inner.terminator.location;
                mask.inline_site = inner.terminator.inline_site;
                make_integer_constant(mask, factored->constant);
                const auto mask_id = mask.id;
                function.values.push_back(std::move(mask));
                emitted.push_back(mask_id);
                bits.id = {static_cast<std::uint32_t>(function.values.size())};
                bits.operands = {factored->variable, mask_id};
            }
            bits.location = inner.terminator.location;
            bits.inline_site = inner.terminator.inline_site;
            const auto bits_id = bits.id;
            function.values.push_back(std::move(bits));
            emitted.push_back(bits_id);
            ManagedValue zero;
            zero.id = {static_cast<std::uint32_t>(function.values.size())};
            zero.type = function.values[bits_id.value].type;
            zero.location = inner.terminator.location;
            zero.inline_site = inner.terminator.inline_site;
            make_integer_constant(zero, {});
            const auto zero_id = zero.id;
            function.values.push_back(std::move(zero));
            emitted.push_back(zero_id);
            combined.binary = first_test->comparison;
            combined.operands = {bits_id, zero_id};
        } else {
            combined.binary = side == 0 ? BinaryOperation::BitAnd
                                        : BinaryOperation::BitOr;
            combined.operands = {*function.blocks[owner_index].terminator.value,
                                 *inner.terminator.value};
        }
        combined.id = {static_cast<std::uint32_t>(function.values.size())};
        combined.location = inner.terminator.location;
        combined.inline_site = inner.terminator.inline_site;
        const auto combined_id = combined.id;
        function.values.push_back(std::move(combined));
        emitted.push_back(combined_id);

        auto& merged = function.blocks[owner_index];
        auto& dead = function.blocks[inner_id.value];
        const auto old_effect = merged.terminator.effect;
        merged.values.insert(merged.values.end(), dead.values.begin(),
                             dead.values.end());
        merged.values.insert(merged.values.end(), emitted.begin(),
                             emitted.end());
        join_debug_tests(function, owner_id, inner_id, target_id);
        dead.values.clear();
        forwarded[dead.effect.value] = old_effect;
        merged.terminator.effect = dead.terminator.effect;
        merged.terminator.value = combined_id;
        merged.terminator.successors[side] = target_id;

        auto& next = function.blocks[target_id.value];
        std::replace(next.predecessors.begin(), next.predecessors.end(),
                     inner_id, owner_id);
        for (auto& incoming : function.effects[next.effect.value].incoming) {
            if (incoming.predecessor == inner_id) incoming.predecessor = owner_id;
        }
        for (const auto id : next.values) {
            for (auto& incoming : function.values[id.value].incoming) {
                if (incoming.predecessor == inner_id) {
                    incoming.predecessor = owner_id;
                }
            }
        }
        auto& join = function.blocks[common_id.value];
        std::erase(join.predecessors, inner_id);
        auto& join_effect = function.effects[join.effect.value];
        std::erase_if(join_effect.incoming, [&](const EffectIncoming& incoming) {
            return incoming.predecessor == inner_id;
        });
        for (auto& incoming : join_effect.incoming) {
            if (incoming.predecessor == owner_id) {
                incoming.effect = merged.terminator.effect;
            }
        }
        for (const auto id : join.values) {
            erase_if(function.values[id.value].incoming,
                          [&](const PhiIncoming& incoming) {
                              return incoming.predecessor == inner_id;
                          });
        }
        disconnect_block(function, dead);
        return true;
    }
    return false;
}

} // namespace

// Threading consecutive tests of the same condition can leave a
// compare-exchange behind empty blocks. After CFG cleanup its two
// results are PHIs with opposite choices on the same edges.
const ManagedValue* exchanged_pair(const ManagedFunction& function, const ManagedBlock& join) {
    if (join.predecessors.size() != 2) return nullptr;
    const ManagedValue* first = nullptr;
    for (const auto id : join.values) {
        const auto& phi = function.values[id.value];
        if (phi.kind != ValueKind::Phi || phi.incoming.size() != 2) continue;
        if (!first) {
            first = &phi;
            continue;
        }
        const auto& x = first->incoming;
        const auto& y = phi.incoming;
        const unsigned same = x[0].predecessor == y[0].predecessor ? 0U : 1U;
        if (x[0].value != x[1].value && x[0].value == y[1 - same].value &&
            x[1].value == y[same].value) return first;
        return nullptr;
    }
    return nullptr;
}

// OWNERS, when given, limits the conversions to diamonds and branch pairs
// that those blocks own.
bool if_convert_diamonds(
    ManagedFunction& function, const ManagedModule& managed, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const std::unordered_set<std::uint32_t>* owners,
    bool hoisted_constants, bool price_size, bool packed_trial) {
    std::vector<sample::BlockCount> counts;
    if (managed.sample_profile && options.if_conversion_memory_limit > options.if_conversion_limit &&
        (options.if_conversion_memory_limit_explicit || subtarget.select_cost({32, false, false})) &&
        sample_record(managed, function, hir_module)) {
        counts = sample_block_counts(managed, function, hir_module, true);
    }
    // Converting a diamond can expose another one at the same owner (its
    // absorbed merge ends in a branch) or at an earlier block (an enclosing
    // diamond whose arm was this one), so sweep until nothing changes.
    std::unordered_map<std::uint32_t, EffectId> forwarded;
    bool changed = false;
    std::optional<DominatorTree> dominance;
    std::optional<LoopForest> loops;
    for (bool converted = true; converted;) {
        converted = false;
        for (std::size_t index = 0; index < function.blocks.size(); ++index) {
            if (owners && !owners->contains(static_cast<std::uint32_t>(index))) {
                continue;
            }
            while (if_convert_one_diamond(function, hir_module, subtarget,
                                          counts, index, hoisted_constants, price_size,
                                          packed_trial, dominance, options, forwarded) ||
                   (!price_size && combine_branch_conditions(
                       function, hir_module, subtarget, index, options, forwarded, CombinedTests::All, &loops))) {
                loops.reset();
                dominance.reset();
                converted = changed = true;
            }
        }
    }
    if (changed) {
        forward_effects(function, forwarded);
        eliminate_unreachable_blocks(function);
    }
    return changed;
}

namespace {

// Two arms compute the same reads from one varying input. Sink the
// entire sequence, including its address arithmetic, without speculating
// any part of either arm. A group needs just one selection.
bool sink_load_choice(ManagedFunction& function, const hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options,
                      ManagedBlock& join, const UseLists& uses,
                      ValueReplacements& replacements,
                      std::unordered_set<std::uint32_t>& removed,
                      std::unordered_set<std::uint32_t>& owners) {
    auto& left = function.blocks[join.predecessors[0].value];
    auto& right = function.blocks[join.predecessors[1].value];
    if (left.id == right.id || left.terminator.kind != TerminatorKind::Branch ||
        right.terminator.kind != TerminatorKind::Branch ||
        left.predecessors.size() != 1 || left.predecessors != right.predecessors ||
        left.values.empty() || left.values.size() != right.values.size()) return false;
    const auto& owner = function.blocks[left.predecessors.front().value];
    if (owner.id == join.id || owner.terminator.kind != TerminatorKind::ConditionalBranch ||
        std::ranges::any_of(function.labels, [&](const ManagedLabel& label) {
            return label.block == left.id || label.block == right.id || label.block == join.id;
        })) return false;

    std::optional<std::pair<ValueId, ValueId>> choice;
    std::unordered_map<std::uint32_t, ValueId> paired;
    unsigned loads = 0;
    for (std::size_t i = 0; i < left.values.size(); ++i) {
        const auto& a = function.values[left.values[i].value];
        const auto& b = function.values[right.values[i].value];
        if (a.kind != b.kind || a.type != b.type || a.operands.size() != b.operands.size() ||
            a.is_volatile_access || b.is_volatile_access)
            return false;
        switch (a.kind) {
        case ValueKind::PointerLoad: case ValueKind::IndexedLoad:
            if (module.type(a.type).is_atomic || a.memory_alignment != b.memory_alignment ||
                a.bit_field_region || b.bit_field_region ||
                a.lane_access || b.lane_access || a.partial_update_read || b.partial_update_read ||
                a.copy_out_read || b.copy_out_read ||
                (!if_conversion_scalar_type(module, a.type) && !floating_type(module, a.type))) return false;
            ++loads;
            break;
        case ValueKind::IndexedAddress: break;
        case ValueKind::Cast:
            if (a.cast != b.cast || (a.cast != CastOperation::Reinterpret &&
                a.cast != CastOperation::SignExtend && a.cast != CastOperation::ZeroExtend)) return false;
            break;
        case ValueKind::ConstantInteger:
            if (a.integer != b.integer || a.integer_high != b.integer_high) return false;
            break;
        default: return false;
        }
        for (std::size_t j = 0; j < a.operands.size(); ++j) {
            const auto x = a.operands[j], y = b.operands[j];
            if (x == y) continue;
            if (const auto at = paired.find(x.value); at != paired.end()) {
                if (at->second != y) return false;
                continue;
            }
            if (uses.definition_block(x) == left.id || uses.definition_block(y) == right.id ||
                (choice && *choice != std::pair{x, y}))
                return false;
            choice = std::pair{x, y};
        }
        paired.emplace(a.id.value, b.id);
    }
    if (!choice || !loads) return false;
    const auto [x, y] = *choice;
    const auto type = function.values[x.value].type;
    if (type != function.values[y.value].type || !if_conversion_scalar_type(module, type)) return false;
    const auto price = subtarget.select_cost({type_bits(module, type)});
    const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                           options.optimize_for == OptimizationGoal::MinimumSize;
    if (!size_goal && (!price || *price > options.if_conversion_limit)) return false;

    std::vector<std::pair<ValueId, ValueId>> results;
    for (const auto id : join.values) {
        const auto& phi = function.values[id.value];
        if (phi.kind != ValueKind::Phi) continue;
        if (phi.incoming.size() != 2) return false;
        const auto n = phi.incoming.front().predecessor == left.id ? 0U : 1U;
        const auto a = phi.incoming[n].value, b = phi.incoming[1 - n].value;
        const auto found = paired.find(a.value);
        if (found == paired.end() || found->second != b) return false;
        results.emplace_back(id, a);
    }
    if (results.empty()) return false;
    for (const auto* arm : {&left, &right}) {
        for (const auto id : arm->values) {
            for (const auto& use : uses.uses(id)) {
                if (use.block != arm->id || !use.user ||
                    (use.kind == UseKind::PhiIncoming && uses.definition_block(*use.user) != join.id))
                    return false;
            }
        }
    }
    ManagedValue phi;
    phi.id = {static_cast<std::uint32_t>(function.values.size())};
    phi.kind = ValueKind::Phi;
    phi.type = type;
    phi.location = owner.terminator.location;
    phi.inline_site = owner.terminator.inline_site;
    phi.incoming = {{left.id, x}, {right.id, y}};
    join.values.insert(join.values.begin(), phi.id);
    function.values.push_back(phi);
    for (const auto& [id, value] : results) {
        replacements.add(id, value);
        removed.insert(id.value);
    }
    for (const auto id : right.values) removed.insert(id.value);
    while (!left.values.empty()) {
        const auto id = left.values.back();
        auto& value = function.values[id.value];
        // The same input can also occur unchanged in both arms.
        const auto& other = function.values[paired.at(id.value).value];
        for (std::size_t i = 0; i < value.operands.size(); ++i)
            if (value.operands[i] == x && other.operands[i] == y) value.operands[i] = phi.id;
        // No alias information unique to one path survives the choice.
        value.type_classes = 0;
        value.access_record.reset();
        value.access_offset.reset();
        value.access_begin = value.access_end = 0;
        move_to_block_start(function, id, left.id, join.id);
    }
    owners.insert(owner.id.value);
    return true;
}

} // namespace

bool sink_load_choices(ManagedFunction& function, const ManagedModule& managed,
                       const hir::Module& module, const Subtarget& subtarget,
                       const CompilerOptions& options, bool convert, bool price_size) {
    if (module.function(function.source).naked) return false;
    std::optional<UseLists> uses;
    std::vector<bool> reachable;
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed, owners;
    for (auto& block : function.blocks) {
        if (block.predecessors.size() != 2 || block.values.empty() ||
            function.values[block.values.front().value].kind != ValueKind::Phi) continue;
        if (!uses) {
            uses.emplace(function);
            reachable = mir_reachable_blocks(function);
        }
        if (!reachable[block.id.value]) continue;
        sink_load_choice(function, module, subtarget, options, block, *uses, replacements, removed, owners);
    }
    if (owners.empty()) return false;
    replacements.apply(function);
    remove_effectful_values(function, removed);
    if (convert) if_convert_diamonds(function, managed, module, subtarget, options, &owners, false, price_size);
    return true;
}

// Combines only such tests, whether or not a preset converts branches.
bool combine_tests(ManagedFunction& function,
                   const hir::Module& hir_module,
                   const Subtarget& subtarget,
                   const CompilerOptions& options, CombinedTests tests) {
    std::unordered_map<std::uint32_t, EffectId> forwarded;
    bool changed = false;
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        while (combine_branch_conditions(function, hir_module, subtarget,
                                         index, options, forwarded, tests)) {
            changed = true;
        }
    }
    if (changed) {
        forward_effects(function, forwarded);
        eliminate_unreachable_blocks(function);
    }
    return changed;
}

} // namespace cross::mir
