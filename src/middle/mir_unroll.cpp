// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_unroll.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_if_conversion.hpp"
#include "middle/mir_inline.hpp"
#include "middle/mir_loop_vectorize.hpp"
#include "middle/mir_peel.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

struct SharedMaskedInduction {
    ValueId value;
    ValueId source;
    UInt128 reduced_mask;
    hir::TypeId type;
    SourceLocation location;
};

bool is_loop_index_view(const ManagedFunction& function,
                        const hir::Module& hir_module,
                        ValueId candidate, ValueId index) {
    std::unordered_set<std::uint32_t> visited;
    while (candidate != index) {
        if (candidate.value >= function.values.size() ||
            !visited.insert(candidate.value).second) {
            return false;
        }
        const auto& value = function.values[candidate.value];
        if (value.kind != ValueKind::Cast ||
            value.cast != CastOperation::Reinterpret ||
            value.operands.size() != 1 ||
            type_bits(hir_module, value.type) !=
                type_bits(hir_module,
                          function.values[value.operands.front().value].type)) {
            return false;
        }
        candidate = value.operands.front();
    }
    return true;
}

std::vector<SharedMaskedInduction> find_shared_masked_inductions(
    const ManagedFunction& function, const hir::Module& hir_module,
    const UnrollLoopPattern& pattern, unsigned factor) {
    std::vector<SharedMaskedInduction> result;
    if (factor < 2 || (factor & (factor - 1U)) != 0) return result;
    const UInt128 low_bits{factor - 1U};
    for (const auto id : pattern.body_values) {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Binary ||
            value.binary != BinaryOperation::BitAnd ||
            value.operands.size() != 2 ||
            !integer_type(hir_module, value.type)) {
            continue;
        }
        std::optional<ValueId> source;
        const ManagedValue* mask{};
        for (unsigned index = 0; index < 2; ++index) {
            const auto source_id = value.operands[index];
            const auto mask_id = value.operands[1U - index];
            const auto& candidate_mask = function.values[mask_id.value];
            if (is_loop_index_view(function, hir_module, source_id,
                                   pattern.index) &&
                candidate_mask.kind == ValueKind::ConstantInteger) {
                source = source_id;
                mask = &candidate_mask;
                break;
            }
        }
        if (!source || !mask) continue;
        const auto bits = type_bits(hir_module, value.type);
        const auto original_mask = mask_to(
            UInt128{mask->integer, mask->integer_high}, bits);
        if (bit_and(original_mask, low_bits) != low_bits) continue;
        const auto reduced_mask = mask_to(
            bit_and(original_mask, bit_not(low_bits)), bits);
        result.push_back(
            {id, *source, reduced_mask, value.type, value.location});
    }
    return result;
}

} // namespace

std::optional<UnrollLoopPattern> find_unrollable_loop(
    const ManagedFunction& function, const hir::Module& hir_module,
    const CanonicalLoop& loop, const std::vector<std::optional<BlockId>>& definitions,
    const TargetInfo* vector_target, bool signed_bound) {
    if (loop.blocks.size() < 2 ||
        std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const ManagedLabel& label) {
                        return loop.blocks.contains(label.block.value);
                    })) {
        return std::nullopt;
    }
    const auto& header = function.blocks[loop.header.value];
    const auto& terminator = header.terminator;
    if (terminator.kind != TerminatorKind::ConditionalBranch ||
        !terminator.value || terminator.successors.size() != 2 ||
        terminator.effect != header.effect) {
        return std::nullopt;
    }
    const auto& condition = function.values[terminator.value->value];
    if (condition.kind != ValueKind::Binary || condition.operands.size() != 2) {
        return std::nullopt;
    }
    const auto index = condition.operands[0];
    const auto bound = condition.operands[1];
    signed_bound &= condition.binary == BinaryOperation::SignedLess &&
                    function.values[bound.value].kind != ValueKind::ConstantInteger;
    if (!signed_bound && condition.binary != BinaryOperation::UnsignedLess) return std::nullopt;
    const auto& induction = function.values[index.value];
    if (induction.kind != ValueKind::Phi ||
        !integer_type(hir_module, induction.type)) {
        return std::nullopt;
    }
    const auto body_id = terminator.successors[0];
    const auto exit_id = terminator.successors[1];
    if (!loop.blocks.contains(body_id.value) ||
        loop.blocks.contains(exit_id.value) || body_id == loop.header) {
        return std::nullopt;
    }
    // Accept a single straight-line chain between the condition header and
    // its backedge. If-conversion commonly leaves a separate latch block for
    // the induction update, even though the machine loop has one body.
    std::vector<BlockId> body_blocks;
    std::vector<ValueId> body_values;
    std::unordered_set<std::uint32_t> visited;
    auto current = body_id;
    auto predecessor = loop.header;
    std::optional<BlockId> backedge;
    while (true) {
        if (current == loop.header ||
            !loop.blocks.contains(current.value) ||
            !visited.insert(current.value).second) {
            return std::nullopt;
        }
        const auto& block = function.blocks[current.value];
        if (block.predecessors.size() != 1 ||
            block.predecessors.front() != predecessor ||
            block.terminator.kind != TerminatorKind::Branch ||
            block.terminator.successors.size() != 1) {
            return std::nullopt;
        }
        body_blocks.push_back(current);
        body_values.insert(body_values.end(), block.values.begin(),
                           block.values.end());
        const auto successor = block.terminator.successors.front();
        if (successor == loop.header) {
            backedge = current;
            break;
        }
        predecessor = current;
        current = successor;
    }
    if (!backedge || body_blocks.size() + 1U != loop.blocks.size()) {
        return std::nullopt;
    }
    if (!definitions[bound.value] ||
        (loop.blocks.contains(definitions[bound.value]->value) &&
         function.values[bound.value].kind != ValueKind::ConstantInteger)) {
        return std::nullopt;
    }

    std::vector<ValueId> phis;
    std::vector<ValueId> header_values;
    for (const auto id : header.values) {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Phi) {
            if (value.incoming.size() != 2 ||
                !phi_value_from(value, loop.preheader) ||
                !phi_value_from(value, *backedge)) {
                return std::nullopt;
            }
            phis.push_back(id);
        } else if (id != *terminator.value) {
            if (!safely_speculatable_for_if_conversion(
                    value, function, hir_module)) {
                return std::nullopt;
            }
            header_values.push_back(id);
        }
    }
    const auto initial = phi_value_from(induction, loop.preheader);
    const auto next = phi_value_from(induction, *backedge);
    if (!initial || !next) return std::nullopt;
    const auto& initial_value = function.values[initial->value];
    const auto& next_value = function.values[next->value];
    if (initial_value.kind != ValueKind::ConstantInteger ||
        initial_value.integer != 0 || initial_value.integer_high != 0 ||
        next_value.kind != ValueKind::Binary ||
        next_value.binary != BinaryOperation::Add ||
        next_value.operands.size() != 2) {
        return std::nullopt;
    }
    std::optional<ValueId> step;
    if (next_value.operands[0] == index) step = next_value.operands[1];
    else if (next_value.operands[1] == index) step = next_value.operands[0];
    if (!step) return std::nullopt;
    const auto& step_value = function.values[step->value];
    if (step_value.kind != ValueKind::ConstantInteger ||
        step_value.integer != 1 || step_value.integer_high != 0) {
        return std::nullopt;
    }

    const std::unordered_set<std::uint32_t> phi_ids = [&] {
        std::unordered_set<std::uint32_t> result;
        for (const auto phi : phis) result.insert(phi.value);
        return result;
    }();
    const std::unordered_set<std::uint32_t> header_value_ids = [&] {
        std::unordered_set<std::uint32_t> result;
        for (const auto value : header_values) {
            for (const auto operand :
                 function.values[value.value].operands) {
                if (!definitions[operand.value]) return
                    std::unordered_set<std::uint32_t>{};
                const auto definition = *definitions[operand.value];
                if (definition == loop.header &&
                    !phi_ids.contains(operand.value) &&
                    !result.contains(operand.value)) {
                    return std::unordered_set<std::uint32_t>{};
                }
            }
            result.insert(value.value);
        }
        return result;
    }();
    if (header_value_ids.size() != header_values.size()) {
        return std::nullopt;
    }
    std::unordered_set<std::uint32_t> available = phi_ids;
    available.insert(header_value_ids.begin(), header_value_ids.end());
    for (const auto id : body_values) {
        const auto& value = function.values[id.value];
        const bool ordinary_read =
            !value.is_volatile_access &&
            (value.kind == ValueKind::Load ||
             value.kind == ValueKind::PointerLoad ||
             value.kind == ValueKind::IndexedLoad ||
             value.kind == ValueKind::GlobalLoad);
        // A straight-line, non-volatile pointer store can be cloned along
        // with the reads around it.  unroll_loop rebuilds one effect chain in
        // source iteration order, so this exposes memory-level parallelism
        // without reordering potentially aliasing accesses.  Keep atomics,
        // calls, stack management, and direct object/cell stores conservative
        // until their extra lifetime/ownership rules are represented here.
        const bool ordinary_store =
            !value.is_volatile_access &&
            value.kind == ValueKind::PointerStore;
        // A register operation can update shared state such as a
        // carry flag. Clone it on the effect chain in iteration order.
        const auto vector_op = [&] {
            if (!vector_target || value.kind != ValueKind::MachineInstruction ||
                !vector_type(hir_module, value.type)) return false;
            const auto& form = instruction_form(*vector_target, value.instruction_form);
            return !form.volatile_effect && !form.privileged &&
                form.control == InstructionControlEffect::None && !form.stack_delta &&
                !form.ordered_stack_delta && !form.ordered_stack_reset &&
                std::ranges::none_of(form.operands, &InstructionOperandEntry::allow_memory);
        };
        if ((is_effectful_value(value) &&
             !ordinary_read && !ordinary_store && !vector_op()) ||
            value.kind == ValueKind::Phi ||
            value.kind == ValueKind::Parameter ||
            value.kind == ValueKind::VariadicState ||
            value.kind == ValueKind::PatchValue) {
            return std::nullopt;
        }
        for (const auto operand : value.operands) {
            if (!definitions[operand.value]) return std::nullopt;
            const auto definition = *definitions[operand.value];
            if (definition == loop.header &&
                !phi_ids.contains(operand.value) &&
                !header_value_ids.contains(operand.value)) {
                return std::nullopt;
            }
            if (loop.blocks.contains(definition.value) &&
                definition != loop.header &&
                !available.contains(operand.value)) {
                return std::nullopt;
            }
        }
        available.insert(id.value);
    }
    return UnrollLoopPattern{loop, body_id, *backedge, exit_id,
                             std::move(body_blocks), std::move(body_values),
                             index, bound,
                             std::move(phis),
                             std::move(header_values), signed_bound};
}

namespace {

bool has_full_unroll_groups(const ManagedValue& bound, unsigned factor) {
    if (bound.kind != ValueKind::ConstantInteger || (!bound.integer && !bound.integer_high))
        return false;
    if (!bound.integer_high || std::has_single_bit(factor)) return bound.integer % factor == 0;
    return divide(UInt128{bound.integer, bound.integer_high}, UInt128{factor}).second == UInt128{};
}

bool unroll_loop(ManagedFunction& function,
                 const UnrollLoopPattern& pattern,
                 const hir::Module& hir_module,
                 const Subtarget& subtarget,
                 unsigned factor, const CompilerOptions& options,
                 bool reuse_limit, bool guard_group) {
    if (factor < 2) return false;
    const bool full_groups =
        has_full_unroll_groups(function.values[pattern.bound.value], factor);
    const bool rounding_mask = std::has_single_bit(factor);
    if (!rounding_mask && !full_groups) return false;
    // A negative bound rounds down and is still below the first index.
    reuse_limit &= !pattern.signed_bound;
    const auto& old_header = function.blocks[pattern.loop.header.value];
    const auto& old_body = function.blocks[pattern.body.value];
    const auto condition_id = *old_header.terminator.value;
    const auto condition_type = function.values[condition_id.value].type;
    const auto index_type = function.values[pattern.index.value].type;
    const auto definitions = value_definition_blocks(function);
    const auto induction_update = *phi_value_from(
        function.values[pattern.index.value], pattern.backedge);
    const auto shared_masked_patterns = find_shared_masked_inductions(
        function, hir_module, pattern, factor);

    struct AffineExitInduction {
        ValueId phi;
        ValueId initial;
        std::uint64_t step{};
        hir::TypeId type;
        SourceLocation location;
    };
    struct LaneAddress {
        std::uint64_t stride;
        std::optional<ValueId> base;
    };
    std::unordered_map<std::uint32_t, LaneAddress> lane_addresses;
    const auto& target = subtarget.target();
    const auto displacement = target.cost_model.base_displacement;
    const auto& constant_bound = function.values[pattern.bound.value];
    const auto address_bits = hir_module.address_bits;
    if (full_groups && constant_bound.integer_high == 0 && address_bits > 0 &&
        address_bits <= 64 && options.ivopts && options.combine_addresses &&
        displacement && options.optimize_for == OptimizationGoal::Speed) {
        const auto trips = constant_bound.integer;
        const UseLists uses(function);
        // An affine expression in the source index. Check each operation in
        // its original width so a lane never crosses a narrow wrap.
        struct AffineLane {
            std::uint64_t scale;
            std::uint64_t maximum;
        };
        std::unordered_map<std::uint32_t, std::optional<AffineLane>> known;
        const auto affine = [&](ValueId id, auto& self) -> std::optional<AffineLane> {
            if (id == pattern.index) return AffineLane{1, trips - 1};
            if (const auto found = known.find(id.value); found != known.end()) return found->second;
            const auto& value = function.values[id.value];
            const auto bits = type_bits(hir_module, value.type);
            if (!integer_type(hir_module, value.type) || bits == 0 || bits > 64) return std::nullopt;
            const auto value_bits = bits - unsigned(signed_type(hir_module, value.type));
            const auto limit = subtract(range_modulus(std::min(value_bits, address_bits - 1)), UInt128{1});
            std::optional<AffineLane> result;
            if (const auto constant = folded_integer_constant(function, hir_module, id)) {
                if (!(limit < *constant)) result = AffineLane{0, constant->low};
            } else if (value.kind == ValueKind::Cast && value.operands.size() == 1 &&
                       (value.cast == CastOperation::Reinterpret ||
                        value.cast == CastOperation::ZeroExtend ||
                        value.cast == CastOperation::SignExtend)) {
                result = self(value.operands[0], self);
                if (result && (limit < UInt128{result->maximum} ||
                    (value.cast == CastOperation::SignExtend &&
                     result->maximum >= (std::uint64_t{1} <<
                         (type_bits(hir_module, function.values[value.operands[0].value].type) - 1))))) {
                    result.reset();
                }
            } else if (value.kind == ValueKind::Binary && value.operands.size() == 2 &&
                       (value.binary == BinaryOperation::Add ||
                        value.binary == BinaryOperation::Multiply)) {
                const auto left = self(value.operands[0], self);
                const auto right = self(value.operands[1], self);
                if (left && right) {
                    if (value.binary == BinaryOperation::Add) {
                        const auto maximum = add(UInt128{left->maximum}, UInt128{right->maximum});
                        if (!(limit < maximum)) {
                            result = AffineLane{left->scale + right->scale, maximum.low};
                        }
                    } else if (left->scale == 0 || right->scale == 0) {
                        const auto maximum = multiply(UInt128{left->maximum}, UInt128{right->maximum});
                        if (!(limit < maximum)) {
                            result = AffineLane{left->scale * right->maximum +
                                                right->scale * left->maximum, maximum.low};
                        }
                    }
                }
            }
            known.emplace(id.value, result);
            return result;
        };
        for (const auto id : pattern.body_values) {
            const auto& address = function.values[id.value];
            if ((address.kind != ValueKind::IndexedAddress &&
                 address.kind != ValueKind::IndexedLoad) ||
                address.is_volatile_access || address.operands.size() != 2) continue;
            // Later lanes reuse the first address plus the index stride.
            // That stride cannot account for a changing base pointer.
            const auto base = definitions[address.operands[0].value];
            if (!base || pattern.loop.blocks.contains(base->value)) continue;
            const auto& pointer = hir_module.type(function.values[address.operands[0].value].type);
            if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee) continue;
            const auto element = storage_size(hir_module, *pointer.pointee, target);
            if (element == 0 || element > 8 || !std::has_single_bit(element) ||
                (!integer_type(hir_module, *pointer.pointee) &&
                 !floating_type(hir_module, *pointer.pointee))) continue;
            const auto lane = affine(address.operands[1], affine);
            if (!lane || lane->scale <= 1 || lane->scale > std::numeric_limits<std::int64_t>::max() /
                (element * (factor - 1))) continue;
            const auto byte_stride = lane->scale * element;
            const auto last = static_cast<std::int64_t>(byte_stride * (factor - 1));
            bool fits = true;
            for (unsigned iteration = 1; iteration < factor; ++iteration) {
                fits &= displacement(element, static_cast<std::int64_t>(byte_stride * iteration));
            }
            if (!fits) continue;
            const auto indexed = target.cost_model.indexed_displacement;
            if (indexed && indexed(byte_stride, last)) continue;
            if (address.kind == ValueKind::IndexedAddress &&
                (uses.uses(id).empty() || !std::ranges::all_of(uses.uses(id),
                    [&](const ValueUse& use) {
                        if (!use.user || use.kind != UseKind::Operand) return false;
                        const auto& access = function.values[use.user->value];
                        if (access.is_volatile_access || access.operands.empty() ||
                            access.operands.front() != id) return false;
                        if (access.kind == ValueKind::PointerLoad) {
                            return storage_size(hir_module, access.type, target) == element;
                        }
                        return access.kind == ValueKind::PointerStore &&
                            access.operands.size() == 2 && storage_size(
                                hir_module, function.values[access.operands[1].value].type,
                                target) == element;
                    }))) continue;
            lane_addresses.emplace(id.value, LaneAddress{lane->scale, {}});
        }
    }
    const auto affine_exit = [&]() -> std::optional<AffineExitInduction> {
        if (!options.ivopts ||
            !unsigned_integer_type(
                hir_module, function.values[pattern.index.value].type)) {
            return std::nullopt;
        }
        // The ordinary counter must exist solely to control this loop. Its
        // value after a normal exit is then exactly the bound, so both the
        // main unrolled loop and scalar cleanup can discard the recurrence.
        for (const auto& value : function.values) {
            const bool uses_index =
                std::find(value.operands.begin(), value.operands.end(),
                          pattern.index) != value.operands.end() ||
                std::any_of(
                    value.call_arguments.begin(), value.call_arguments.end(),
                    [&](const CallArgument& argument) {
                        return argument.value == pattern.index;
                    }) ||
                std::any_of(value.incoming.begin(), value.incoming.end(),
                            [&](const PhiIncoming& incoming) {
                                return incoming.value == pattern.index;
                            });
            if (uses_index && value.id != induction_update &&
                value.id != condition_id) {
                return std::nullopt;
            }
        }
        for (const auto& block : function.blocks) {
            if (block.terminator.value == pattern.index) {
                return std::nullopt;
            }
        }

        const auto index_bits = type_bits(
            hir_module, function.values[pattern.index.value].type);
        for (const auto candidate_id : pattern.phis) {
            if (candidate_id == pattern.index) continue;
            const auto& candidate = function.values[candidate_id.value];
            if (!unsigned_integer_type(hir_module, candidate.type) ||
                type_bits(hir_module, candidate.type) != index_bits) {
                continue;
            }
            const auto initial = phi_value_from(
                candidate, pattern.loop.preheader);
            const auto update_id = phi_value_from(
                candidate, pattern.backedge);
            if (!initial || !update_id) continue;
            const auto& update = function.values[update_id->value];
            if (update.kind != ValueKind::Binary ||
                update.binary != BinaryOperation::Add ||
                update.operands.size() != 2) {
                continue;
            }
            std::optional<ValueId> step_id;
            if (update.operands[0] == candidate_id) {
                step_id = update.operands[1];
            } else if (update.operands[1] == candidate_id) {
                step_id = update.operands[0];
            }
            if (!step_id) continue;
            const auto& step = function.values[step_id->value];
            if (step.kind != ValueKind::ConstantInteger ||
                step.integer_high != 0 || step.integer == 0 ||
                (step.integer & 1U) == 0) {
                continue;
            }
            return AffineExitInduction{
                candidate_id, *initial, step.integer, candidate.type,
                candidate.location};
        }
        return std::nullopt;
    }();

    const BlockId header_id{
        static_cast<std::uint32_t>(function.blocks.size())};
    const BlockId body_id{header_id.value + 1U};
    const BlockId exit_id{header_id.value + 2U};
    ManagedBlock header;
    header.id = header_id;
    header.location = old_header.location;
    header.predecessors = {pattern.loop.preheader, body_id};
    ManagedBlock body;
    body.id = body_id;
    body.location = old_body.location;
    body.predecessors = {header_id};
    ManagedBlock exit;
    exit.id = exit_id;
    exit.location = old_header.location;
    exit.predecessors = {header_id};

    const auto add_phi_effect = [&](SourceLocation location,
                                    std::vector<EffectIncoming> incoming) {
        const EffectId id{
            static_cast<std::uint32_t>(function.effects.size())};
        ManagedEffect effect;
        effect.id = id;
        effect.location = location;
        effect.kind = EffectKind::Phi;
        effect.incoming = std::move(incoming);
        function.effects.push_back(std::move(effect));
        return id;
    };
    const auto preheader_effect =
        function.blocks[pattern.loop.preheader.value].terminator.effect;
    const auto header_effect = add_phi_effect(
        header.location, {{pattern.loop.preheader, preheader_effect}});
    const auto body_effect = add_phi_effect(
        body.location, {{header_id, header_effect}});
    const auto exit_effect = add_phi_effect(
        exit.location, {{header_id, header_effect}});
    header.effect = header_effect;
    body.effect = body_effect;
    exit.effect = exit_effect;

    const auto append_value = [&](std::vector<ValueId>& destination,
                                  ManagedValue value) {
        const ValueId id{
            static_cast<std::uint32_t>(function.values.size())};
        value.id = id;
        function.values.push_back(std::move(value));
        destination.push_back(id);
        return id;
    };
    auto& preheader_values =
        function.blocks[pattern.loop.preheader.value].values;
    auto bound = pattern.bound;
    if (pattern.loop.blocks.contains(definitions[bound.value]->value)) {
        auto literal = function.values[bound.value];
        bound = append_value(preheader_values, std::move(literal));
    }
    ManagedValue factor_value;
    factor_value.location = header.location;
    factor_value.type = index_type;
    factor_value.kind = ValueKind::ConstantInteger;
    factor_value.integer = factor;
    const auto factor_id =
        append_value(preheader_values, std::move(factor_value));
    std::vector<ValueId> induction_offsets(factor + 1U);
    induction_offsets[factor] = factor_id;
    for (unsigned offset = 1; offset < factor; ++offset) {
        ManagedValue offset_value;
        offset_value.location = header.location;
        offset_value.type = index_type;
        offset_value.kind = ValueKind::ConstantInteger;
        offset_value.integer = offset;
        induction_offsets[offset] =
            append_value(preheader_values, std::move(offset_value));
    }
    std::optional<ValueId> mask_id;
    if (rounding_mask) {
        ManagedValue mask_value;
        mask_value.location = header.location;
        mask_value.type = index_type;
        mask_value.kind = ValueKind::ConstantInteger;
        const auto index_bits = type_bits(hir_module, index_type);
        const auto mask = mask_to(bit_not(UInt128{factor - 1U}), index_bits);
        mask_value.integer = mask.low;
        mask_value.integer_high = mask.high;
        mask_id = append_value(preheader_values, std::move(mask_value));
    }

    struct SharedMaskedState {
        ValueId source;
        hir::TypeId type;
        SourceLocation location;
        ValueId mask;
        std::vector<ValueId> offsets;
        std::optional<ValueId> base;
    };
    std::unordered_map<std::uint32_t, SharedMaskedState>
        shared_masked_inductions;
    for (const auto& pattern_value : shared_masked_patterns) {
        ManagedValue shared_mask;
        shared_mask.location = pattern_value.location;
        shared_mask.type = pattern_value.type;
        shared_mask.kind = ValueKind::ConstantInteger;
        shared_mask.integer = pattern_value.reduced_mask.low;
        shared_mask.integer_high = pattern_value.reduced_mask.high;
        const auto shared_mask_id =
            append_value(preheader_values, std::move(shared_mask));
        std::vector<ValueId> offsets(factor);
        for (unsigned offset = 1; offset < factor; ++offset) {
            ManagedValue offset_value;
            offset_value.location = pattern_value.location;
            offset_value.type = pattern_value.type;
            offset_value.kind = ValueKind::ConstantInteger;
            offset_value.integer = offset;
            offsets[offset] =
                append_value(preheader_values, std::move(offset_value));
        }
        shared_masked_inductions.emplace(
            pattern_value.value.value,
            SharedMaskedState{pattern_value.source, pattern_value.type,
                              pattern_value.location, shared_mask_id,
                              std::move(offsets), std::nullopt});
    }

    ManagedValue limit_value;
    limit_value.location = header.location;
    limit_value.type = index_type;
    const auto& trip_bound = function.values[bound.value];
    if (trip_bound.kind == ValueKind::ConstantInteger) {
        limit_value.kind = ValueKind::ConstantInteger;
        limit_value.integer = full_groups ? trip_bound.integer
            : trip_bound.integer & function.values[mask_id->value].integer;
        limit_value.integer_high = trip_bound.integer_high;
    } else {
        limit_value.kind = ValueKind::Binary;
        limit_value.binary = BinaryOperation::BitAnd;
        limit_value.operands = {bound, *mask_id};
    }
    const auto unrolled_limit =
        append_value(preheader_values, std::move(limit_value));

    std::optional<ValueId> affine_main_limit;
    std::optional<ValueId> affine_full_limit;
    if (affine_exit) {
        ManagedValue step;
        step.location = affine_exit->location;
        step.type = affine_exit->type;
        step.kind = ValueKind::ConstantInteger;
        step.integer = affine_exit->step;
        const auto step_id =
            append_value(preheader_values, std::move(step));

        const auto as_affine_type = [&](ValueId source) {
            if (function.values[source.value].type == affine_exit->type) {
                return source;
            }
            auto cast = make_cast(function, hir_module, affine_exit->type,
                                  CastOperation::Reinterpret, source);
            cast.location = affine_exit->location;
            return append_value(preheader_values, std::move(cast));
        };
        const auto form_limit = [&](ValueId source) {
            ManagedValue scale;
            scale.location = affine_exit->location;
            scale.type = affine_exit->type;
            scale.kind = ValueKind::Binary;
            scale.binary = BinaryOperation::Multiply;
            scale.operands = {as_affine_type(source), step_id};
            const auto scaled =
                append_value(preheader_values, std::move(scale));

            ManagedValue limit;
            limit.location = affine_exit->location;
            limit.type = affine_exit->type;
            limit.kind = ValueKind::Binary;
            limit.binary = BinaryOperation::Add;
            limit.operands = {affine_exit->initial, scaled};
            return append_value(preheader_values, std::move(limit));
        };
        affine_main_limit = form_limit(unrolled_limit);
        if (!full_groups) affine_full_limit = form_limit(bound);
    }

    // Share the original loop's literals across the clones and cleanup
    // when loop-invariant motion is enabled.
    std::unordered_map<std::uint32_t, ValueId> invariant_values;
    if (options.move_loop_invariants) {
        for (const auto original : pattern.body_values) {
            const auto& source = function.values[original.value];
            if (source.kind != ValueKind::ConstantInteger &&
                source.kind != ValueKind::ConstantFloating) {
                continue;
            }
            auto clone = source;
            clone.id = {};
            invariant_values.emplace(
                original.value,
                append_value(preheader_values, std::move(clone)));
        }
        for (const auto [original, replacement] : invariant_values) {
            replace_value_uses(function, ValueId{original}, replacement);
        }
    }
    std::unordered_map<std::uint32_t, ValueId> state;
    std::unordered_map<std::uint32_t, ValueId> new_phis;
    for (const auto original : pattern.phis) {
        auto phi = function.values[original.value];
        const auto initial = *phi_value_from(phi, pattern.loop.preheader);
        phi.id = {};
        phi.incoming = {
            {pattern.loop.preheader, initial},
            {body_id, ValueId{}}};
        const auto id = append_value(header.values, std::move(phi));
        state.emplace(original.value, id);
        new_phis.emplace(original.value, id);
    }

    struct AffineUnrollRecurrence {
        ValueId phi;
        std::vector<ValueId> offsets;
    };
    std::unordered_map<std::uint32_t, AffineUnrollRecurrence>
        affine_updates;
    if (options.ivopts) {
        for (const auto original : pattern.phis) {
            if (original == pattern.index) continue;
            const auto& phi = function.values[original.value];
            if (!unsigned_integer_type(hir_module, phi.type)) continue;
            const auto update_id = phi_value_from(phi, pattern.backedge);
            if (!update_id) continue;
            const auto& update = function.values[update_id->value];
            if (update.kind != ValueKind::Binary ||
                update.binary != BinaryOperation::Add ||
                update.operands.size() != 2) {
                continue;
            }
            std::optional<ValueId> step_id;
            if (update.operands[0] == original) {
                step_id = update.operands[1];
            } else if (update.operands[1] == original) {
                step_id = update.operands[0];
            }
            if (!step_id) continue;
            const auto& step = function.values[step_id->value];
            const auto bits = type_bits(hir_module, phi.type);
            if (step.kind != ValueKind::ConstantInteger || bits == 0 ||
                bits > 64 || step.integer_high != 0) {
                continue;
            }
            // Appending offsets grows function.values, which invalidates
            // the phi/update/step references above; copy what the loop
            // needs first.
            const auto offset_location = update.location;
            const auto offset_type = phi.type;
            const auto step_integer = step.integer;
            std::vector<ValueId> offsets(factor + 1U);
            for (unsigned iteration = 1; iteration <= factor; ++iteration) {
                ManagedValue offset;
                offset.location = offset_location;
                offset.type = offset_type;
                offset.kind = ValueKind::ConstantInteger;
                offset.integer = mask_to(
                    multiply(UInt128{step_integer}, UInt128{iteration}),
                    bits).low;
                offsets[iteration] =
                    append_value(preheader_values, std::move(offset));
            }
            affine_updates.emplace(
                update_id->value,
                AffineUnrollRecurrence{original, std::move(offsets)});
        }
    }
    const auto index = state.at(pattern.index.value);
    const auto test_induction = affine_exit ? affine_exit->phi : pattern.index;
    ManagedValue guard;
    guard.location = header.location;
    guard.type = condition_type;
    guard.kind = ValueKind::Binary;
    guard.binary = affine_exit ? BinaryOperation::NotEqual : pattern.signed_bound ? BinaryOperation::SignedLess
                                                            : BinaryOperation::UnsignedLess;
    guard.operands = {state.at(test_induction.value),
                      affine_exit ? *affine_main_limit : unrolled_limit};
    const auto guard_id = append_value(header.values, std::move(guard));

    const auto resolve = [&](ValueId operand,
                             const std::unordered_map<std::uint32_t, ValueId>&
                                 iteration) -> std::optional<ValueId> {
        if (const auto found = iteration.find(operand.value);
            found != iteration.end()) {
            return found->second;
        }
        if (const auto found = state.find(operand.value);
            found != state.end()) {
            return found->second;
        }
        if (const auto found = invariant_values.find(operand.value);
            found != invariant_values.end()) {
            return found->second;
        }
        if (operand.value >= definitions.size()) return operand;
        if (!definitions[operand.value] ||
            pattern.loop.blocks.contains(
                definitions[operand.value]->value)) {
            return std::nullopt;
        }
        return operand;
    };
    const auto append_header_values =
        [&](std::vector<ValueId>& destination) {
            for (const auto original : pattern.header_values) {
                auto clone = function.values[original.value];
                clone.id = {};
                for (auto& operand : clone.operands) {
                    const auto replacement = resolve(operand, {});
                    if (!replacement) return false;
                    operand = *replacement;
                }
                state[original.value] =
                    append_value(destination, std::move(clone));
            }
            return true;
        };
    if (!append_header_values(header.values)) return false;
    const auto copy_header_bindings = [&](const ManagedBlock& destination, std::size_t first) {
        copy_debug_bindings(function, pattern.loop.header, destination, first,
                            [&](ValueId id) { return resolve(id, {}); });
    };
    copy_header_bindings(header, 0);
    auto current_effect = body_effect;
    const auto append_body_value = [&](ManagedValue value) {
        const bool effectful = is_effectful_value(value);
        if (effectful) {
            value.effect_input = current_effect;
            value.effect_output = EffectId{
                static_cast<std::uint32_t>(function.effects.size())};
        }
        const auto id = append_value(body.values, std::move(value));
        if (effectful) {
            ManagedEffect effect;
            effect.id = *function.values[id.value].effect_output;
            effect.location = function.values[id.value].location;
            effect.kind = EffectKind::Operation;
            effect.input = current_effect;
            effect.operation = id;
            function.effects.push_back(std::move(effect));
            current_effect = *function.values[id.value].effect_output;
        }
        return id;
    };
    for (unsigned iteration_number = 0;
         iteration_number < factor; ++iteration_number) {
        std::unordered_map<std::uint32_t, ValueId> iteration;
        std::optional<ValueId> next_index;
        auto first = body.values.size();
        for (const auto original : pattern.body_values) {
            if (invariant_values.contains(original.value)) continue;
            if (const auto found =
                    shared_masked_inductions.find(original.value);
                found != shared_masked_inductions.end()) {
                auto& shared = found->second;
                ManagedValue derived;
                derived.location = shared.location;
                derived.type = shared.type;
                derived.kind = ValueKind::Binary;
                if (iteration_number == 0) {
                    const auto source = resolve(shared.source, iteration);
                    if (!source) return false;
                    derived.binary = BinaryOperation::BitAnd;
                    derived.operands = {*source, shared.mask};
                } else {
                    if (!shared.base) return false;
                    derived.binary = BinaryOperation::Add;
                    derived.operands = {
                        *shared.base, shared.offsets[iteration_number]};
                }
                const auto id = append_body_value(std::move(derived));
                if (iteration_number == 0) shared.base = id;
                iteration.emplace(original.value, id);
                continue;
            }
            if (const auto found = affine_updates.find(original.value);
                found != affine_updates.end()) {
                ManagedValue next;
                next.location = function.values[original.value].location;
                next.type = function.values[found->second.phi.value].type;
                next.kind = ValueKind::Binary;
                next.binary = BinaryOperation::Add;
                next.operands = {
                    new_phis.at(found->second.phi.value),
                    found->second.offsets[iteration_number + 1U]};
                const auto id = iteration_number == 0
                    ? append_value(header.values, std::move(next))
                    : append_body_value(std::move(next));
                iteration.emplace(original.value, id);
                continue;
            }
            if (original == induction_update) {
                // Express every cloned induction value relative to the
                // loop-header phi rather than as a chain of +1 updates.
                // Keep the definition at the original update point so the
                // old induction dies first; target address folding can then
                // turn i+1/i+2/i+3 into displacements and coalesce i+N with
                // the backedge phi.
                ManagedValue next_index_value;
                next_index_value.location = body.location;
                next_index_value.type = index_type;
                next_index_value.kind = ValueKind::Binary;
                next_index_value.binary = BinaryOperation::Add;
                next_index_value.operands = {
                    index, induction_offsets[iteration_number + 1U]};
                next_index =
                    append_body_value(std::move(next_index_value));
                iteration.emplace(induction_update.value, *next_index);
                continue;
            }
            auto clone = function.values[original.value];
            clone.id = {};
            for (auto& operand : clone.operands) {
                const auto replacement = resolve(operand, iteration);
                if (!replacement) return false;
                operand = *replacement;
            }
            if (const auto found = lane_addresses.find(original.value);
                found != lane_addresses.end()) {
                auto& lanes = found->second;
                if (iteration_number == 0 && clone.kind == ValueKind::IndexedLoad) {
                    auto anchor = clone;
                    anchor.kind = ValueKind::IndexedAddress;
                    anchor.type = function.values[clone.operands[0].value].type;
                    anchor.effect_input.reset();
                    anchor.effect_output.reset();
                    lanes.base = append_body_value(std::move(anchor));
                    clone.kind = ValueKind::PointerLoad;
                    clone.operands = {*lanes.base};
                } else if (iteration_number != 0) {
                    ManagedValue offset;
                    offset.kind = ValueKind::ConstantInteger;
                    offset.type = function.values[clone.operands[1].value].type;
                    offset.location = clone.location;
                    offset.inline_site = clone.inline_site;
                    offset.integer = iteration_number * lanes.stride;
                    const auto lane = append_body_value(std::move(offset));
                    clone.operands = {*lanes.base, lane};
                }
                const bool remembers_base = iteration_number == 0 &&
                    clone.kind == ValueKind::IndexedAddress;
                const auto id = append_body_value(std::move(clone));
                if (remembers_base) lanes.base = id;
                iteration.emplace(original.value, id);
                continue;
            }
            const auto id = append_body_value(std::move(clone));
            iteration.emplace(original.value, id);
        }
        if (!next_index) return false;
        for (const auto source : pattern.body_blocks) {
            first = copy_debug_bindings(function, source, body, first,
                                       [&](ValueId id) { return resolve(id, iteration); });
        }
        auto next_state = state;
        for (const auto original : pattern.phis) {
            const auto incoming = *phi_value_from(
                function.values[original.value], pattern.backedge);
            const auto replacement = resolve(incoming, iteration);
            if (!replacement) return false;
            next_state[original.value] = *replacement;
        }
        state = std::move(next_state);
        if (iteration_number + 1U < factor) {
            for (const auto original : pattern.header_values) {
                state.erase(original.value);
            }
            const auto start = body.values.size();
            if (!append_header_values(body.values)) return false;
            copy_header_bindings(body, start);
        }
    }
    for (const auto original : pattern.phis) {
        function.values[new_phis.at(original.value).value]
            .incoming[1].value = state.at(original.value);
    }

    header.terminator.kind = TerminatorKind::ConditionalBranch;
    header.terminator.location = header.location;
    header.terminator.value = guard_id;
    header.terminator.successors = {body_id, exit_id};
    header.terminator.effect = header_effect;
    body.terminator.kind = TerminatorKind::Branch;
    body.terminator.location = body.location;
    body.terminator.successors = {header_id};
    body.terminator.effect = current_effect;
    exit.terminator.kind = TerminatorKind::Branch;
    exit.terminator.location = exit.location;
    exit.terminator.successors = {pattern.loop.header};
    exit.terminator.effect = exit_effect;
    function.effects[header_effect.value].incoming.push_back(
        {body_id, current_effect});

    if (full_groups || (guard_group && !affine_exit)) {
        // Test subsequent groups on the latch. A nonzero exact multiple
        // always enters the first group and exits from its latch.
        if (full_groups) {
            header.terminator.kind = TerminatorKind::Branch;
            header.terminator.value.reset();
            header.terminator.successors = {body_id};
            exit.predecessors = {body_id};
            function.effects[exit_effect.value].incoming = {{body_id, current_effect}};
        } else {
            ManagedValue enough = function.values[guard_id.value];
            enough.binary = pattern.signed_bound ? BinaryOperation::SignedGreaterEqual
                                                 : BinaryOperation::UnsignedGreaterEqual;
            enough.operands = {bound, factor_id};
            header.terminator.value = append_value(preheader_values, std::move(enough));
            exit.predecessors.push_back(body_id);
            function.effects[exit_effect.value].incoming.push_back({body_id, current_effect});
        }
        auto& next_group = function.values[guard_id.value];
        next_group.binary = BinaryOperation::NotEqual;
        next_group.operands.front() = state.at(test_induction.value);
        std::erase(header.values, guard_id);
        body.values.insert(body.values.begin(), header.values.begin(), header.values.end());
        body.values.push_back(guard_id);
        header.values.clear();
        for (const auto original : pattern.phis) {
            auto& main_phi = function.values[new_phis.at(original.value).value];
            main_phi.incoming[0].predecessor = header_id;
            const auto last = state.at(original.value);
            if (full_groups) {
                new_phis.at(original.value) = last;
            } else {
                auto merged = main_phi;
                merged.incoming[1].value = last;
                new_phis.at(original.value) = append_value(exit.values, std::move(merged));
            }
        }
        body.predecessors = {header_id, body_id};
        header.predecessors = {pattern.loop.preheader};
        body.terminator.kind = TerminatorKind::ConditionalBranch;
        body.terminator.value = guard_id;
        body.terminator.successors = {body_id, exit_id};
        function.effects[header_effect.value].incoming.pop_back();
        function.effects[body_effect.value].incoming.push_back({body_id, current_effect});
        for (auto& binding : function.debug_bindings) {
            if (binding.block == header_id) binding.block = body_id;
        }
        reuse_limit = false;
    }

    auto& preheader = function.blocks[pattern.loop.preheader.value];
    std::replace(preheader.terminator.successors.begin(),
                 preheader.terminator.successors.end(),
                 pattern.loop.header, header_id);
    auto& original_header = function.blocks[pattern.loop.header.value];
    std::replace(original_header.predecessors.begin(),
                 original_header.predecessors.end(),
                 pattern.loop.preheader, exit_id);
    for (const auto original : pattern.phis) {
        auto& phi = function.values[original.value];
        for (auto& incoming : phi.incoming) {
            if (incoming.predecessor != pattern.loop.preheader) continue;
            incoming.predecessor = exit_id;
            // Reuse the known final index where possible so the grouped
            // index can die at the exit.
            incoming.value = (full_groups || affine_exit || reuse_limit) &&
                    original == pattern.index
                ? unrolled_limit
                : new_phis.at(original.value);
        }
    }
    auto& original_condition = function.values[condition_id.value];
    if (full_groups) {
        // The grouped index has reached the constant bound. Retain the
        // old header's exit values for its users and discard the tail edge.
        original_condition.kind = ValueKind::ConstantInteger;
        original_condition.integer = 0;
        original_condition.integer_high = 0;
        original_condition.operands.clear();
    } else if (affine_exit) {
        original_condition.binary = BinaryOperation::NotEqual;
        original_condition.operands = {
            affine_exit->phi, *affine_full_limit};
    }
    auto& original_effect =
        function.effects[original_header.effect.value];
    for (auto& incoming : original_effect.incoming) {
        if (incoming.predecessor == pattern.loop.preheader) {
            incoming.predecessor = exit_id;
            incoming.effect = exit_effect;
        }
    }
    for (const auto block : pattern.body_blocks) {
        std::erase_if(
            function.blocks[block.value].values,
            [&](ValueId id) {
                return invariant_values.contains(id.value);
            });
    }

    function.blocks.push_back(std::move(header));
    function.blocks.push_back(std::move(body));
    function.blocks.push_back(std::move(exit));
    return true;
}

} // namespace

bool ordinary_load_kind(ValueKind kind) {
    return kind == ValueKind::Load || kind == ValueKind::GlobalLoad ||
           kind == ValueKind::IndexedLoad || kind == ValueKind::PointerLoad;
}

namespace {

unsigned ordered_unroll_latency(const ManagedFunction& function,
                                const hir::Module& module,
                                const Subtarget& subtarget,
                                const CompilerOptions& options,
                                const UnrollLoopPattern& loop) {
    if (floating_reassociation(options) || !subtarget.target().cost_model.vector_operation)
        return 0;
    // Price an ordered sum through its carried additions and subtractions.
    // General floating feedback also has work on its recurrence, but can
    // gain from clustering the other operations around that feedback.
    constexpr auto unsupported = std::numeric_limits<unsigned>::max();
    const auto latency = [&](const ManagedValue& value) {
        if (!floating_type(module, value.type)) return unsupported;
        if (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret)
            return 0U;
        if (value.kind != ValueKind::Binary ||
            (value.binary != BinaryOperation::Add && value.binary != BinaryOperation::Subtract))
            return unsupported;
        const auto operation = value.binary == BinaryOperation::Add
            ? CostedVectorOperation::Add : CostedVectorOperation::Subtract;
        const auto bits = type_bits(module, value.type);
        const auto instructions = subtarget.vector_operation({operation, bits, bits, true});
        if (!instructions || instructions->empty()) return unsupported;
        unsigned cycles = 0;
        for (const auto instruction : *instructions)
            cycles += subtarget.instruction_cost(instruction).latency;
        return cycles;
    };
    unsigned longest = 0;
    for (const auto phi : loop.phis) {
        if (!floating_type(module, function.values[phi.value].type)) continue;
        std::unordered_map<std::uint32_t, unsigned> path{{phi.value, 0}};
        const auto extend = [&](ValueId id) {
            const auto& value = function.values[id.value];
            std::optional<unsigned> preceding;
            for (const auto operand : value.operands) {
                if (const auto it = path.find(operand.value); it != path.end())
                    preceding = std::max(preceding.value_or(0U), it->second);
            }
            if (!preceding) return;
            const auto cycles = latency(value);
            path.emplace(id.value, *preceding == unsupported || cycles == unsupported
                ? unsupported : *preceding + cycles);
        };
        std::ranges::for_each(loop.header_values, extend);
        std::ranges::for_each(loop.body_values, extend);
        const auto incoming = *phi_value_from(function.values[phi.value], loop.backedge);
        if (const auto it = path.find(incoming.value);
            it != path.end() && it->second != unsupported) {
            longest = std::max(longest, it->second);
        }
    }
    return longest;
}

unsigned unroll_load_pair_saving(const ManagedFunction& function,
                                 const hir::Module& module,
                                 const Subtarget& subtarget,
                                 const CompilerOptions& options,
                                 const UnrollLoopPattern& loop) {
    unsigned saving = 0;
    for (const auto id : loop.body_values) {
        const auto& load = function.values[id.value];
        const ManagedValue* address = nullptr;
        if (load.kind == ValueKind::IndexedLoad) {
            address = &load;
        } else if (load.kind == ValueKind::PointerLoad) {
            const auto& pointer = function.values[load.operands.front().value];
            if (pointer.kind == ValueKind::IndexedAddress) address = &pointer;
        }
        if (!address) continue;
        auto index = address->operands[1];
        const auto& indexed = function.values[index.value];
        if (indexed.kind == ValueKind::Cast && indexed.cast == CastOperation::ZeroExtend)
            index = indexed.operands.front();
        if (!is_loop_index_view(function, module, index, loop.index)) continue;
        const auto& base = module.type(function.values[address->operands.front().value].type);
        if (!base.pointee || *base.pointee != load.type) continue;
        const auto bytes = type_bits(module, load.type) / 8;
        const auto alignment = load.memory_alignment ? load.memory_alignment
            : access_alignment(module, load.type, subtarget.target());
        MemoryAccessCostQuery query{bytes, alignment};
        const auto single = subtarget.memory_access_instructions(options, query);
        query.count = 2;
        const auto pair = subtarget.memory_access_instructions(options, query);
        if (pair && pair < 2 * single) saving += 2 * single - pair;
    }
    return saving;
}

} // namespace

UnrollPrice price_unroll(const ManagedFunction& function, const hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options,
                         const UnrollLoopPattern& loop,
                         std::span<const sample::BlockCount> counts,
                         const DominatorTree& dom, bool nested) {
    const auto& costs = subtarget.target().cost_model;
    // Shared literals do not add work to each copy.
    std::vector<ValueId> copies;
    for (const auto id : loop.body_values) {
        const auto kind = function.values[id.value].kind;
        if (!options.move_loop_invariants ||
            (kind != ValueKind::ConstantInteger && kind != ValueKind::ConstantFloating))
            copies.push_back(id);
    }
    auto insns = estimated_instructions(function, module, subtarget, options, {}, copies);
    if (options.peephole2 && costs.bit_operation && std::ranges::any_of(copies, [&](ValueId id) {
            const auto& value = function.values[id.value];
            return value.kind == ValueKind::Binary && value.binary == BinaryOperation::BitOr;
        })) {
        const UseLists uses(function);
        for (const auto id : copies) {
            const auto block = uses.definition_block(id);
            if (!block) continue;
            const auto rotate = match_rotate(function, module, uses, *block, id);
            if (!rotate) continue;
            const auto operation = rotate->operation == BinaryOperation::RotateLeft
                ? CostedBitOperation::RotateLeft : CostedBitOperation::RotateRight;
            const auto bits = type_bits(module, function.values[id.value].type);
            const auto lowered = costs.bit_operation(subtarget, operation, bits);
            if (lowered.empty() || !std::ranges::all_of(lowered, [&](InstructionCostId instruction) {
                    return subtarget.has_instruction(instruction);
                })) continue;
            if (rotate->replaced > lowered.size())
                insns -= std::min(insns, rotate->replaced - lowered.size());
        }
    }
    const auto branch = costs.conditional_branch
        ? std::max(1U, subtarget.instruction_cost(*costs.conditional_branch).issue) : 1U;
    const auto& bound = function.values[loop.bound.value];
    const bool exact = bound.kind == ValueKind::ConstantInteger;
    // The static header frequency counts backedges; use two such groups
    // as the horizon for paying a runtime entry and scalar remainder.
    unsigned trips = 2U * static_loop_iterations;
    bool estimated = true;
    std::optional<std::pair<unsigned, unsigned>> short_trips;
    if (exact) {
        estimated = false;
        trips = bound.integer_high ? 65536U : static_cast<unsigned>(std::min<std::uint64_t>(bound.integer, 65536U));
    } else if (const auto bounds = unsigned_bounds_on_entry(function, module, dom, loop.loop.preheader, loop.bound);
               bounds && bounds->second < 2 * trips) {
        short_trips = {static_cast<unsigned>(bounds->first), static_cast<unsigned>(bounds->second)};
        trips = (short_trips->first + short_trips->second) / 2;
        estimated = false;
    } else if (const auto range = loop.signed_bound
                   ? signed_bounds_on_entry(function, module, dom, loop.loop.preheader, loop.bound) : std::nullopt;
               range && range->second < 2 * static_cast<std::int64_t>(trips)) {
        // A signed bound that is known to be small mostly counts a few.
        trips = 0;
    }
    if (!exact && !counts.empty()) {
        const auto entries = counts[loop.loop.preheader.value].executions;
        if (entries) {
            const auto observed = counts[loop.body.value].executions / entries;
            const auto sampled = static_cast<unsigned>(std::min<std::uint64_t>(observed, 65536U));
            trips = short_trips ? std::clamp(sampled, short_trips->first, short_trips->second) : sampled;
            // The sample supplies an average, not a distribution within the range.
            short_trips.reset();
            estimated = false;
        }
    }

    // Follow the address operand through the body and its header phis. A
    // load on a recurrence cannot overlap the preceding iteration's load.
    std::unordered_set<std::uint32_t> loaded;
    const auto depends = [&](const ManagedValue& v) {
        return std::ranges::any_of(v.operands, [&](ValueId id) { return loaded.contains(id.value); });
    };
    for (const auto id : loop.body_values) {
        const auto& v = function.values[id.value];
        if (ordinary_load_kind(v.kind) || depends(v)) loaded.insert(id.value);
    }
    std::unordered_set<std::uint32_t> carried;
    for (const auto id : loop.phis) {
        const auto next = *phi_value_from(function.values[id.value], loop.backedge);
        if (loaded.contains(next.value)) carried.insert(id.value);
    }
    auto serial = carried;
    loaded = std::move(carried);
    unsigned independent = 0;
    unsigned indirect = 0;
    for (const auto id : loop.body_values) {
        const auto& v = function.values[id.value];
        const bool dependent = depends(v);
        const bool carried_address = std::ranges::any_of(
            v.operands, [&](ValueId operand) { return serial.contains(operand.value); });
        if (carried_address) serial.insert(id.value);
        if (ordinary_load_kind(v.kind)) {
            if (!dependent) ++independent;
            if (dependent && !carried_address) ++indirect;
        }
        if (ordinary_load_kind(v.kind) || dependent) loaded.insert(id.value);
    }
    const auto width = std::max(1U, subtarget.issue_width());
    auto [budget, fetch] = loop_instruction_budget(subtarget, options);
    // When only the exiting test consumes the induction update, one
    // increment per group suffices.
    const auto next = *phi_value_from(function.values[loop.index.value], loop.backedge);
    const auto uses_index = [&](ValueId id) {
        const auto& v = function.values[id.value];
        return id != next && std::ranges::find(v.operands, loop.index) != v.operands.end();
    };
    const unsigned step = !std::ranges::any_of(loop.body_values, uses_index) &&
                          !std::ranges::any_of(loop.header_values, uses_index);
    const auto body = static_cast<unsigned>(std::max<std::size_t>(insns, 1U + step)) - step;
    // Admitting one copy of a larger body still requires it to earn its
    // issue and fetch cost. Keep the cache ceiling for further copies.
    budget = std::max(budget, std::min(4U * budget, body));
    // Use the upper end of the static trip estimate when protecting a
    // hoisted contribution in a nested loop at the expensive setting.
    const unsigned guard_trips = estimated && nested && options.expensive_optimizations
        ? 2U * trips : trips;
    const auto latency = ordered_unroll_latency(function, module, subtarget, options, loop);
    const auto pair_saving = latency ? unroll_load_pair_saving(function, module, subtarget, options, loop) : 0U;
    // Compare the ordered chain against a group with priced load pairing.
    // Without that alternative the scalar estimates may omit folded
    // memory operands and spuriously favor a completely rolled loop.
    const auto ordered_slots = pair_saving ? latency * width : 0U;
    return {body, branch + 1U + step, std::min(independent, width - 1U), budget, trips, exact,
            fetch, nested ? static_loop_iterations : 1U, width, indirect, branch + 1U, guard_trips,
            ordered_slots, pair_saving, short_trips};
}

void unroll_loops(ManagedFunction& function,
                  const hir::Module& hir_module,
                  const CompilerOptions& options,
                  const Subtarget& subtarget,
                  const LoopForest& forest, const DominatorTree& dom,
                  std::span<const sample::BlockCount> counts, std::uint64_t growth_threshold) {
    const auto& loops = forest.canonical_loops();
    if (options.unroll_factor < 2 || loops.empty()) return;
    const bool native_vectors =
        preferred_vector_bits(subtarget, options, false, 32) != 0;
    unsigned load_latency = 0;
    if (const auto describe = subtarget.target().cost_model.register_pressure;
        describe && subtarget.in_order() && subtarget.issue_width() > 1 && !subtarget.schedule().empty() &&
        std::ranges::any_of(function.values, [](const auto& v) { return v.kind == ValueKind::MachineInstruction; })) {
        const auto regs = describe(subtarget, options, loop_register_query(function, hir_module, subtarget, options));
        if (regs.floating.vector_bits && regs.floating.loop_load_interlock)
            load_latency = 1 + regs.floating.loop_load_interlock;
    }
    std::vector<CompletePeel> remainders;
    bool fold_exits = false;
    const auto initial_blocks = function.blocks.size();
    const auto initial_values = function.values.size();
    // Pricing after a clone rebuilds dominance. A pressure trial also
    // copies the whole body and recomputes liveness. Charge the current
    // body size, including any earlier clones, against a linear budget.
    auto work = std::max<std::size_t>(131072, 64 * function.values.size());
    auto definitions = value_definition_blocks(function);
    for (const auto& loop : loops) {
        if (function.blocks[loop.header.value].copies_priced) continue;
        const auto pattern =
            find_unrollable_loop(function, hir_module, loop, definitions,
                                 load_latency ? &subtarget.target() : nullptr,
                                 options.optimize_for == OptimizationGoal::Speed);
        if (!pattern || pattern->body_values.empty() || pattern->body_values.size() > 48) continue;
        if (!counts.empty() && std::max(counts[pattern->body.value].executions,
                                        counts[loop.preheader.value].executions) < growth_threshold) continue;
        if (function.values.size() > work) break;
        work -= function.values.size();
        // Earlier clones can introduce new predecessors on this path.
        std::optional<DominatorTree> updated;
        if (function.blocks.size() != initial_blocks) updated.emplace(function);
        const auto inner = forest.innermost_loop(loop.header);
        auto price = price_unroll(function, hir_module, subtarget, options, *pattern, counts,
                                        updated ? *updated : dom, inner && forest.loops()[*inner].parent);
        unsigned factor = options.unroll_factor;
        if (load_latency) {
            // Measure the longest vector path from an independent load
            // to a store. A carried value supplies no extra parallelism.
            std::unordered_map<std::uint32_t, unsigned> ready;
            unsigned memory = 0, arithmetic = 0;
            for (const auto id : pattern->body_values) {
                const auto& v = function.values[id.value];
                unsigned start = 0;
                for (auto input : v.operands)
                    if (auto it = ready.find(input.value); it != ready.end())
                        start = std::max(start, it->second);
                if (ordinary_load_kind(v.kind) && vector_type(hir_module, v.type)) {
                    ready[id.value] = load_latency;
                    ++memory;
                } else if (v.kind == ValueKind::MachineInstruction && vector_type(hir_module, v.type)) {
                    if (start) ready[id.value] = start + subtarget.latency(
                        subtarget.target().form_instructions.at(v.instruction_form.value));
                    ++arithmetic;
                } else if (v.kind == ValueKind::PointerStore && start) {
                    ++memory;
                    price.chain = std::max(price.chain, start + 1);
                }
            }
            if (arithmetic && price.chain) {
                price.interval = std::max({memory, arithmetic, (price.body + price.issue - 1) / price.issue});
                const auto needed = (price.chain + price.interval - 1) / price.interval;
                factor = std::min(factor, std::bit_ceil(needed));
            } else price.chain = 0;
        }
        // A source vector wider than a native instruction already supplies
        // independent groups of lanes in each iteration. Count those groups
        // toward the interleave factor before cloning the loop and its tail.
        unsigned groups = 1;
        for (const auto id : pattern->body_values) {
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Binary) continue;
            const auto& type = hir_module.type(value.type);
            if (type.kind != hir::Type::Kind::Vector || !type.element) continue;
            const auto native = preferred_vector_bits(
                subtarget, options, floating_type(hir_module, *type.element),
                type_bits(hir_module, *type.element));
            if (native) {
                const auto bits = type_bits(hir_module, value.type);
                groups = std::max(groups, bits / native + (bits % native != 0));
            }
        }
        const auto ceiling = factor / groups;
        factor = std::bit_floor(ceiling);
        const auto guard_group = [&](unsigned lanes) {
            const auto indexed = subtarget.target().cost_model.indexed_displacement;
            const bool folded_scale = options.machine_combine && options.combine_addresses &&
                options.optimize_for == OptimizationGoal::Speed && indexed && indexed(lanes, 0);
            return options.peel_loops && price.guard_group(lanes, folded_scale);
        };
        const auto pays = [&](unsigned lanes) {
            return price.pays(lanes, guard_group(lanes));
        };
        while (factor >= 2 && !pays(factor)) factor /= 2;
        unsigned exact_factor = 0;
        if (price.exact && options.optimize_for == OptimizationGoal::Speed &&
            subtarget.target().cost_model.cheaper_zero_branch) {
            const auto& bound = function.values[pattern->bound.value];
            // A full group can count down to zero with no rounded entry
            // or cleanup. Price it against the incumbent over the same
            // exact trip count, including any remainder of the incumbent.
            if (!bound.integer_high && bound.integer == price.trips &&
                find_shared_masked_inductions(function, hir_module, *pattern, factor).empty()) {
                for (auto lanes = ceiling; lanes > std::max(factor, 2U); --lanes) {
                    if (std::has_single_bit(lanes) || !has_full_unroll_groups(bound, lanes) ||
                        !price.pays_exact(lanes, std::max(factor, 1U))) continue;
                    exact_factor = lanes;
                    break;
                }
            }
        }
        const auto first_factor = exact_factor ? exact_factor : factor;
        if (first_factor < 2) continue;
        // Memory loops can keep their address recurrences when the main
        // loop index has no consumers past its exit.
        const bool reuse_limit = native_vectors && std::ranges::any_of(pattern->body_values, [&](ValueId id) {
            const auto kind = function.values[id.value].kind;
            return ordinary_load_kind(kind) || kind == ValueKind::PointerStore;
        });
        const auto accept_remainder = [&](unsigned selected_factor) {
            if (has_full_unroll_groups(function.values[pattern->bound.value], selected_factor)) {
                fold_exits = true;
                return;
            }
            if (options.peel_loops && selected_factor == 2 &&
                function.blocks[pattern->exit.value].predecessors.size() == 1 &&
                is_comparison(function.values[function.blocks[pattern->loop.header.value]
                                                  .terminator.value->value].binary) &&
                function.values[function.blocks[pattern->loop.header.value].terminator.value->value].binary !=
                    BinaryOperation::NotEqual) {
                const BlockId entry{
                    static_cast<std::uint32_t>(function.blocks.size() - 1U)};
                // The scalar tail takes zero or one pass at factor two.
                auto blocks = pattern->body_blocks;
                const auto header = pattern->loop.header;
                blocks.insert(blocks.begin(), header);
                remainders.push_back({header, entry, pattern->backedge, header,
                                      pattern->exit, std::move(blocks), 1, true, false, {}});
            }
        };
        if (!options.unroll_register_pressure) {
            if (unroll_loop(function, *pattern, hir_module, subtarget, first_factor, options,
                            reuse_limit, guard_group(first_factor))) {
                accept_remainder(first_factor);
            }
            definitions = value_definition_blocks(function);
            continue;
        }
        // Cost the actual clones, including hoisted invariants and the
        // rounded bound, before accepting the larger live ranges.
        for (auto selected = first_factor; selected >= 2;
             selected = selected == exact_factor ? factor : selected / 2) {
            if (selected != exact_factor && !pays(selected)) continue;
            if (selected != first_factor) {
                if (function.values.size() > work) break;
                work -= function.values.size();
            }
            auto candidate = function;
            const BlockId header{
                static_cast<std::uint32_t>(function.blocks.size())};
            const BlockId body{header.value + 1U};
            if (!unroll_loop(candidate, *pattern, hir_module, subtarget, selected, options,
                             reuse_limit, guard_group(selected))) break;
            const std::array blocks{header, body};
            if (loop_pressure_fits(candidate, hir_module, subtarget, options,
                                   blocks, 0, false)) {
                function = std::move(candidate);
                accept_remainder(selected);
                definitions = value_definition_blocks(function);
                break;
            }
        }
    }
    peel_single_iteration_remainders(function, hir_module, remainders);
    if (fold_exits) (void)fold_constant_branches(function);
    // Clones, abandoned ones too, leave values that no block lists.
    if (function.values.size() != initial_values) compact_managed_values(function);
}

} // namespace cross::mir
