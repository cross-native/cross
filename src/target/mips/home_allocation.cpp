// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_allocation.hpp"
#include "common/control_flow.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/allocation.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"
#include "target/mips/scratch_registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

MachineLowerer::HomeAllocation MachineLowerer::build_home_allocation(machine::Function& function, const native::RegisterFile& file,
                                     bool separate_call_views) {
    HomeAllocation prepared;
    const auto count = function.virtual_registers.size();
    const auto& entity = hir_.function(function.source);
    const auto virtual_id = [&](const machine::Register& value)
        -> std::optional<std::uint32_t> {
        return value.kind == machine::RegisterKind::Virtual &&
                       value.id < count
            ? std::optional<std::uint32_t>{value.id}
            : std::nullopt;
    };
    const auto block_count = function.blocks.size();
    const auto* function_abi = managed_abi_model(
        hir_, entity, subtarget_, options_);
    const auto& function_layout = prepared.layout = function_abi
        ? classify_function_interface(entity, *function_abi)
        : std::optional<ManagedSignatureLayout>{};
    native::AllocationPolicy selection;
    selection.priority = native::AllocationPriority::Degree;
    selection.is_phi = phi_instruction;
    selection.constraints = [&](const machine::Instruction& instruction) {
        return allocation_constraints(function, instruction);
    };
    if (subtarget_.has_feature(Feature::Rsp)) selection.destructive = rsp_ties;
    selection.preferred_uses = [](const machine::Instruction& value) {
        std::vector<std::size_t> uses;
        for (auto tie : value.ties) uses.push_back(tie.use);
        return uses;
    };
    auto& problem = prepared.problem = native::build_allocation_problem(function, file, selection);
    const auto& liveness = problem.live;
    for (std::uint32_t id = 0; id < count; ++id) {
        // ABI and edge preferences below account for complete simultaneous
        // copies. A generic single-copy endpoint would count the same
        // register again, outside that parallel copy's pressure.
        problem.values[id].endpoints.clear();
        problem.values[id].active = file.class_for(function.virtual_register_classes[id],
                                                  function.virtual_registers[id].bits).has_value();
    }
    // Return definitions represent boundary state, not allocatable values.
    for (const auto& block : function.blocks) for (const auto& instruction : block.instructions) {
        if (instruction.kind == machine::InstructionKind::Return) for (auto def : instruction.defs) {
            if (auto id = virtual_id(def)) problem.values[*id].active = false;
        }
    }
    LiveSet incoming_endpoint_colors;
    std::unordered_map<std::uint32_t, unsigned>
        incoming_endpoint_uses;
    if (function_layout) {
        const auto append_endpoints = [&](const auto& pieces) {
            for (const auto& piece : pieces) {
                if (piece.location.kind != LocationKind::Register) {
                    continue;
                }
                if (const auto physical =
                        physical_register_id(piece.location.reg)) {
                    incoming_endpoint_colors.insert(physical->value);
                    ++incoming_endpoint_uses[physical->value];
                }
            }
        };
        for (const auto& assignment :
             function_layout->call.arguments) {
            append_endpoints(assignment.pieces);
            append_endpoints(assignment.shadows);
        }
        for (const auto& result : function_layout->results) {
            if (result.indirect) append_endpoints(result.pieces);
        }
    }
    std::unordered_set<std::uint32_t> phi_values;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Phi &&
                instruction.defs.size() == 1) {
                if (const auto id = virtual_id(instruction.defs.front())) {
                    phi_values.insert(*id);
                }
            }
        }
    }
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind == machine::InstructionKind::Copy && instruction.uses.size() == 1 &&
                instruction.uses.front().kind == machine::RegisterKind::Physical &&
                instruction.defs.size() == 1 && !instruction.has_side_effects) {
                if (const auto id = virtual_id(instruction.defs.front())) {
                    const auto source = instruction.uses.front().id;
                    problem.values[*id].endpoints.push_back(static_cast<std::uint16_t>(source));
                }
            }
            if (instruction.source_parameter && function_layout && instruction.defs.size() == 1 &&
                instruction.kind != machine::InstructionKind::Copy) {
                const auto& pieces = function_layout->call.arguments[*instruction.source_parameter].pieces;
                if (const auto id = virtual_id(instruction.defs.front());
                    id && pieces.size() == 1 && pieces.front().location.kind == LocationKind::Register) {
                    if (const auto reg = physical_register_id(pieces.front().location.reg)) {
                        problem.values[*id].endpoints.push_back(static_cast<std::uint16_t>(reg->value));
                    }
                }
            }
            if ((instruction.opcode == Opcode::Parameter ||
                 instruction.opcode == Opcode::Fparameter) &&
                function_abi) {
                for (const auto& definition : instruction.defs) {
                    const auto id = virtual_id(definition);
                    if (!id) continue;
                    // Parameter captures are emitted in source order. Keep
                    // destinations outside the endpoints actually live at
                    // this entry, not the ABI's entire possible bank. This
                    // leaves unused Cross channels available to allocation
                    // while preventing an early capture from destroying a
                    // later input.
                    if (function_layout) {
                        const auto scratch_forbidden = problem.values[*id].forbidden;
                        for (auto unit : incoming_endpoint_colors) problem.values[*id].forbidden.insert(unit);
                        const auto* parameter_index =
                            instruction.operands.empty()
                            ? nullptr
                            : std::get_if<machine::ImmediateOperand>(
                                  &instruction.operands.front());
                        if (parameter_index &&
                            parameter_index->value <
                                function_layout->call.arguments.size()) {
                            const auto& assignment =
                                function_layout->call.arguments[
                                    parameter_index->value];
                            const ValuePiece* preferred_piece = nullptr;
                            if (assignment.pieces.size() == 1) {
                                preferred_piece =
                                    &assignment.pieces.front();
                            } else if (
                                instruction.input_projection &&
                                parameter_index->value <
                                    entity.parameters.size()) {
                                const auto logical_bits = type_bits(
                                    hir_, entity.parameters[
                                              parameter_index->value]
                                              .type);
                                const auto projection_begin =
                                    static_cast<unsigned>(
                                        instruction.input_projection
                                            ->bit_offset);
                                const auto projection_end =
                                    projection_begin +
                                    static_cast<unsigned>(
                                        instruction.input_projection
                                            ->bit_width);
                                const auto selected = std::find_if(
                                    assignment.pieces.begin(),
                                    assignment.pieces.end(),
                                    [&](const ValuePiece& piece) {
                                        const auto piece_begin =
                                            effective_piece_offset(
                                                piece, logical_bits,
                                                subtarget_.target()
                                                    .data_layout
                                                    .byte_order);
                                        return projection_begin >=
                                                   piece_begin &&
                                            projection_end <=
                                                piece_begin +
                                                    piece.value_bits;
                                });
                                if (selected != assignment.pieces.end() &&
                                    definition.mode.bits <=
                                        selected->carrier_bits) {
                                    preferred_piece = &*selected;
                                }
                            }
                            if (parameter_index->value < entity.parameters.size() &&
                                memory_value(entity.parameters[parameter_index->value].type) &&
                                instruction.parameter_byte_offset) preferred_piece = nullptr;
                            if (preferred_piece &&
                                preferred_piece->location.kind ==
                                    LocationKind::Register) {
                                if (const auto physical =
                                        physical_register_id(
                                            preferred_piece->location
                                                .reg);
                                    physical &&
                                    incoming_endpoint_uses[
                                        physical->value] == 1) {
                                    // A scalar or projected parameter can
                                    // stay in the one ABI endpoint it
                                    // consumes. Endpoint uniqueness keeps
                                    // an early capture from destroying a
                                    // later argument or shadow.
                                    if (!scratch_forbidden.contains(physical->value)) {
                                        problem.values[*id].forbidden.erase(physical->value);
                                    }
                                    problem.values[*id].endpoints
                                        .push_back(static_cast<std::uint16_t>(physical->value));
                                }
                            }
                        }
                    } else {
                        for (const auto& bank : function_abi->banks) {
                            for (const auto& name : bank.arguments) {
                                if (const auto physical =
                                        physical_register_id(name)) {
                                    problem.values[*id].forbidden.insert(
                                        physical->value);
                                }
                            }
                        }
                    }
                }
                continue;
            }
            if (instruction.kind == machine::InstructionKind::Return) {
                if (!function_abi) continue;
                for (const auto& use : instruction.uses) {
                    const auto id = virtual_id(use);
                    if (!id) continue;
                    if (function_layout &&
                        function_layout->results.size() == 1 &&
                        function_layout->results.front().pieces.size() ==
                            1 &&
                        function_layout->results.front()
                                .pieces.front().location.kind ==
                            LocationKind::Register) {
                        if (const auto physical = physical_register_id(
                                function_layout->results.front()
                                    .pieces.front().location.reg)) {
                            problem.values[*id].endpoints.push_back(
                                static_cast<std::uint16_t>(physical->value));
                        }
                        continue;
                    }
                    for (const auto& bank : function_abi->banks) {
                        for (const auto& name : bank.results) {
                            if (const auto physical =
                                    physical_register_id(name)) {
                                problem.values[*id].forbidden.insert(
                                    physical->value);
                            }
                        }
                    }
                }
                continue;
            }
            // A copy's source prefers the fixed register it is copied
            // to, after the parameters' entry registers, except a
            // loop-carried PHI that is one of several pieces of a result,
            // whose color its incoming values decide.
            if (instruction.kind == machine::InstructionKind::Copy &&
                !instruction.has_side_effects && instruction.uses.size() == 1 &&
                instruction.defs.size() == 1 &&
                instruction.defs.front().kind == machine::RegisterKind::Physical) {
                const auto& returned = block.instructions.back();
                const bool piece = returned.kind == machine::InstructionKind::Return &&
                    returned.uses.size() > 1;
                if (const auto id = virtual_id(instruction.uses.front());
                    id && !(piece && phi_values.contains(*id))) {
                    problem.values[*id].endpoints.push_back(
                        static_cast<std::uint16_t>(instruction.defs.front().id));
                }
                continue;
            }
            if (instruction.kind != machine::InstructionKind::Call) {
                continue;
            }
            // Each result piece prefers its ABI register.
            if (instruction.result_composition ==
                machine::ResultComposition::Pieces) {
                const auto site = classify_call_site(
                    hir_, subtarget_, options_, instruction);
                if (site && site->second.results.size() == 1 &&
                    site->second.results.front().pieces.size() ==
                        instruction.defs.size()) {
                    const auto& pieces =
                        site->second.results.front().pieces;
                    for (std::size_t index = 0;
                         index < instruction.defs.size(); ++index) {
                        const auto id =
                            virtual_id(instruction.defs[index]);
                        const auto physical =
                            pieces[index].location.kind ==
                                    LocationKind::Register
                                ? physical_register_id(
                                      pieces[index].location.reg)
                                : std::nullopt;
                        if (id && physical) {
                            problem.values[*id].endpoints.push_back(
                                static_cast<std::uint16_t>(physical->value));
                        }
                    }
                }
            } else if (instruction.direct_callee &&
                       returns_cells(hir_.function(*instruction.direct_callee))) {
                // The result and each returned cell prefer the
                // registers they arrive in.
                const auto& callee = hir_.function(*instruction.direct_callee);
                std::vector<std::optional<machine::PhysicalRegisterId>> arrivals;
                if (!is_void(hir_, callee.result_type)) {
                    const auto site =
                        classify_call_site(hir_, subtarget_, options_, instruction);
                    arrivals.push_back(
                        site && site->second.results.size() == 1 &&
                                site->second.results.front().pieces.size() == 1
                            ? physical_register_id(
                                  site->second.results.front().pieces.front().location.reg)
                            : std::nullopt);
                }
                for (std::size_t index = 0; index < callee.parameters.size(); ++index) {
                    if (const auto name = planned_output(callee, index)) {
                        arrivals.push_back(physical_register_id(*name));
                    }
                }
                for (std::size_t index = 0;
                     index < arrivals.size() && index < instruction.defs.size(); ++index) {
                    const auto id = virtual_id(instruction.defs[index]);
                    if (id && arrivals[index]) {
                        problem.values[*id].endpoints.push_back(
                            static_cast<std::uint16_t>(arrivals[index]->value));
                    }
                }
            } else if (instruction.direct_callee &&
                instruction.defs.size() == 1) {
                const auto& callee =
                    hir_.function(*instruction.direct_callee);
                if (const auto* callee_abi = managed_abi_model(
                        hir_, callee, subtarget_, options_)) {
                    const auto layout = classify_function_interface(
                        callee, *callee_abi);
                    if (layout && layout->results.size() == 1 &&
                        layout->results.front().pieces.size() == 1 &&
                        layout->results.front()
                                .pieces.front().location.kind ==
                            LocationKind::Register) {
                        if (const auto id =
                                virtual_id(instruction.defs.front())) {
                            if (const auto physical = physical_register_id(
                                    layout->results.front()
                                        .pieces.front().location.reg)) {
                                problem.values[*id].endpoints.push_back(
                                    static_cast<std::uint16_t>(physical->value));
                            }
                        }
                    }
                }
            }
            if (instruction.fixed_arguments) continue;
            // Argument placement writes only the call's argument,
            // hidden-result, and count registers (besides emitter
            // scratches): first every multi-step placement in order,
            // then one parallel copy of the single-register arguments,
            // then the frame addresses that travel in registers, and
            // the call reads its target register last. So a source of
            // an argument avoids the registers that multi-step
            // placements write, and the target register avoids them all.
            const auto site = classify_call_site(hir_, subtarget_,
                                                 options_, instruction);
            LiveSet sequential;
            LiveSet copied;
            std::vector<std::optional<std::uint32_t>> single;
            if (site) {
                const auto& layout = site->second;
                const auto add = [&](LiveSet& set,
                                     const ValuePiece& piece) {
                    if (piece.location.kind != LocationKind::Register) {
                        return;
                    }
                    if (const auto physical =
                            physical_register_id(piece.location.reg)) {
                        set.insert(physical->value);
                    }
                };
                for (std::size_t index = 0;
                     index < layout.call.arguments.size() &&
                     index < instruction.call_argument_types.size();
                     ++index) {
                    const auto& assignment = layout.call.arguments[index];
                    const auto operands =
                        machine::call_argument_operands(instruction, index);
                    if (operands.count > 1 || register_record_argument(
                            hir_, function, instruction, index, assignment)) {
                        // Each word piece is its own operand: register
                        // pieces join the parallel copy, and stack
                        // pieces store their words.
                        for (std::size_t piece = 0;
                             piece < operands.count &&
                             piece < assignment.pieces.size();
                             ++piece) {
                            const auto& transport = assignment.pieces[piece];
                            add(copied, transport);
                            const auto physical =
                                transport.location.kind ==
                                        LocationKind::Register
                                    ? physical_register_id(
                                          transport.location.reg)
                                    : std::nullopt;
                            single.push_back(physical
                                ? std::optional<std::uint32_t>{
                                      physical->value}
                                : std::nullopt);
                        }
                        continue;
                    }
                    const auto* operand =
                        operands.first < instruction.operands.size()
                        ? std::get_if<machine::RegisterOperand>(
                              &instruction.operands[operands.first])
                        : nullptr;
                    if (operands.first < instruction.operands.size() &&
                        std::holds_alternative<machine::StackSlotOperand>(
                            instruction.operands[operands.first])) {
                        for (const auto& piece : assignment.pieces) {
                            add(copied, piece);
                        }
                        single.push_back(std::nullopt);
                        continue;
                    }
                    const auto type = instruction.call_argument_types[index];
                    const bool simple = operand &&
                        !memory_value(type) &&
                        single_register_argument(
                            assignment, is_floating(hir_, type),
                            type_bits(hir_, type),
                            operand->value.mode.bits, subtarget_);
                    for (const auto& piece : assignment.pieces) {
                        add(simple ? copied : sequential, piece);
                    }
                    for (const auto& piece : assignment.shadows) {
                        add(sequential, piece);
                    }
                    const auto physical = simple
                        ? physical_register_id(
                              assignment.pieces.front().location.reg)
                        : std::nullopt;
                    single.push_back(physical
                        ? std::optional<std::uint32_t>{physical->value}
                        : std::nullopt);
                }
                for (const auto& result : layout.results) {
                    if (!result.indirect) continue;
                    for (const auto& piece : result.pieces) {
                        add(sequential, piece);
                    }
                }
                for (const auto& hidden :
                     layout.call.implicit_register_values) {
                    if (const auto physical =
                            physical_register_id(hidden.reg)) {
                        sequential.insert(physical->value);
                    }
                }
            }
            const auto* target =
                std::get_if<machine::RegisterOperand>(
                    &instruction.operands.front());
            for (const auto& use : instruction.uses) {
                const auto id = virtual_id(use);
                if (!id) continue;
                if (!site) {
                    for (const auto& clobber : instruction.clobbers) {
                        if (clobber.kind ==
                            machine::RegisterKind::Physical) {
                            problem.values[*id].forbidden.insert(clobber.id);
                        }
                    }
                    continue;
                }
                for (auto unit : sequential) problem.values[*id].forbidden.insert(unit);
                if (target && target->value == use) {
                    for (auto unit : copied) problem.values[*id].forbidden.insert(unit);
                    continue;
                }
                // A value that ends at the call may be computed in the
                // one register its only argument travels in.
                std::optional<std::uint32_t> preferred;
                unsigned arguments = 0;
                for (std::size_t index = 0; index < single.size() &&
                     index + 1 < instruction.operands.size();
                     ++index) {
                    const auto* operand =
                        std::get_if<machine::RegisterOperand>(
                            &instruction.operands[index + 1]);
                    if (operand && operand->value == use) {
                        ++arguments;
                        preferred = single[index];
                    }
                }
                if (arguments == 1 && preferred) {
                    problem.values[*id].endpoints.push_back(
                        static_cast<std::uint16_t>(*preferred));
                }
            }
        }
    }
    // Argument setup and result capture use the scratches independently
    // of the callee's own clobbers, including in exact private summaries.
    std::vector<std::uint32_t> call_scratches;
    for (unsigned slot = 0; slot < scratch_register_names.size(); ++slot) {
        if (slot < 2U ? !low_scratch_colors_ : !scratch_colors_) continue;
        if (scratch_channels_ & (1U << slot)) call_scratches.push_back(staging_gpr(function, slot).value);
    }
    for (unsigned slot = 0; slot < 3; ++slot)
        if (floating_scratch_channels_ & (1U << slot)) call_scratches.push_back(floating_scratch(slot).value);
    for (const auto& call : problem.calls) {
        const auto& instruction = function.blocks[call.block].instructions[call.instruction];
        // One floating result is read from its register right after the
        // call, where no scratch is in use.
        const auto site = floating_scratch_channels_ && instruction.defs.size() == 1
            ? classify_call_site(hir_, subtarget_, options_, instruction) : std::nullopt;
        const auto result = site ? result_register(site->second) : std::nullopt;
        const auto from = result ? physical_register_id(*result) : std::nullopt;
        const bool direct = from && from->value >= fpr_physical_base;
        for (const auto scratch : call_scratches) {
            for (const auto* registers : {&instruction.uses, &instruction.defs}) {
                if (direct && registers == &instruction.defs && scratch >= fpr_physical_base) continue;
                for (const auto& value : *registers) if (const auto id = virtual_id(value)) {
                    problem.values[*id].forbidden.insert(scratch);
                }
            }
        }
    }
    for (const auto scratch : call_scratches) {
        for (auto& value : problem.values) if (!value.calls.empty()) {
            value.forbidden.insert(scratch);
        }
    }
    // An FR=0 double in an even color also occupies the odd register
    // above it.
    for (std::uint32_t id = 0; id < count; ++id) {
        if (function.virtual_register_classes[id] !=
                machine::VirtualRegisterClass::Floating ||
            !occupies_fpr_pair(subtarget_,
                               function.virtual_registers[id].bits)) {
            continue;
        }
        for (unsigned number = 0; number < 32; number += 2) {
            if (register_reserved(subtarget_.target(), options_, *abi_model(function.abi),
                                  fpr_name({fpr_physical_base + number + 1}))) {
                problem.values[id].forbidden.insert(fpr_physical_base + number);
            }
        }
    }

    std::vector<LiveSet> interference(count);
    std::vector<LiveSet> affinity(count);
    std::vector<LiveSet> backedge_affinity(count);
    const Dominance dominance(
        function.blocks.size(), function.entry.value,
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].successors;
        },
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].predecessors;
        });
    // Most rows need no extra conflicts. Search the allocator's
    // sorted vector until a delay slot or call view extends a row.
    const auto interferes = [&](std::uint32_t a, std::uint32_t b) {
        return interference[a].empty()
            ? std::ranges::binary_search(problem.values[a].neighbors, b)
            : interference[a].contains(b);
    };
    const auto add_conflict = [&](std::uint32_t a, std::uint32_t b) {
        auto& row = interference[a];
        if (row.empty()) {
            const auto& original = problem.values[a].neighbors;
            row.insert(original.begin(), original.end());
        }
        row.insert(b);
    };
    // A conditional branch whose own block offers nothing for its delay
    // slot and whose taken edge starts with a branch may run the first
    // operation of the block it falls through to in its slot, when that
    // operation's result is dead on the taken edge
    // (plan_fallthrough_delays). Its result then avoids the registers
    // of the values live on that edge.
    if (options_.delayed_branch) {
        const auto first_operation = [&](const machine::Block& block)
            -> const machine::Instruction* {
            for (const auto& instruction : block.instructions) {
                const auto opcode = decode_opcode(instruction.opcode);
                if (instruction.opcode == Opcode::Phi ||
                    (instruction.kind == machine::InstructionKind::Target &&
                     (opcode == Opcode::LifetimeStart ||
                      opcode == Opcode::LifetimeEnd ||
                      opcode == Opcode::IntrinsicNoop))) {
                    continue;
                }
                return &instruction;
            }
            return nullptr;
        };
        for (std::size_t at = 0; at + 1 < function.layout.size(); ++at) {
            const auto& branching = function.blocks[function.layout[at].value];
            if (branching.instructions.empty() ||
                branching.instructions.back().kind !=
                    machine::InstructionKind::ConditionalBranch ||
                !slot_needs_operation(branching)) {
                continue;
            }
            const auto next = function.layout[at + 1];
            std::optional<machine::BlockId> taken;
            bool falls = false;
            for (const auto successor : branching.successors) {
                if (successor == next) {
                    falls = true;
                } else {
                    taken = successor;
                }
            }
            if (!falls || !taken || taken->value >= block_count ||
                next.value >= block_count ||
                function.blocks[next.value].predecessors.size() != 1) {
                continue;
            }
            const auto* lent = first_operation(function.blocks[next.value]);
            const auto* target = first_operation(function.blocks[taken->value]);
            if (!lent || !target ||
                (target->kind != machine::InstructionKind::ConditionalBranch &&
                 target->kind != machine::InstructionKind::Branch) ||
                !carried_operation(function, *lent)) {
                continue;
            }
            const auto result = virtual_id(lent->defs.front());
            // A result that a PHI merges, such as an updated
            // accumulator, would need a copy in another register.
            if (!result || std::any_of(
                    function.blocks.begin(), function.blocks.end(),
                    [&](const machine::Block& block) {
                        return std::any_of(
                            block.instructions.begin(),
                            block.instructions.end(),
                            [&](const machine::Instruction& phi) {
                                return phi.opcode == Opcode::Phi &&
                                    std::find(phi.uses.begin(),
                                              phi.uses.end(),
                                              lent->defs.front()) !=
                                        phi.uses.end();
                            });
                    })) {
                continue;
            }
            LiveSet edge;
            liveness.blocks[liveness.index(*taken)].in.each([&](std::size_t id) {
                edge.insert(static_cast<std::uint32_t>(id));
            });
            for (const auto& phi : function.blocks[taken->value].instructions) {
                if (phi.opcode != Opcode::Phi) continue;
                for (std::size_t index = 0;
                     index + 1 < phi.operands.size(); index += 2) {
                    const auto* from = std::get_if<machine::BlockOperand>(
                        &phi.operands[index]);
                    const auto* value = std::get_if<machine::RegisterOperand>(
                        &phi.operands[index + 1]);
                    if (from && value && from->target == branching.id) {
                        if (const auto id = virtual_id(value->value)) {
                            edge.insert(*id);
                        }
                    }
                }
            }
            for (const auto other : edge) {
                if (other == *result || other >= count) continue;
                add_conflict(*result, other);
                add_conflict(other, *result);
            }
        }
    }
    // A copy that reinterprets integer bits costs nothing when both
    // values share a color.
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (!allocation_constraints(function, instruction).same_bits) continue;
            const auto source = virtual_id(instruction.uses.front());
            const auto target = virtual_id(instruction.defs.front());
            if (*source == *target ||
                interferes(*source, *target)) {
                continue;
            }
            if (separate_call_views &&
                std::ranges::any_of(problem.values[*source].calls, [&](auto call) {
                    return std::ranges::binary_search(problem.values[*target].calls, call);
                })) {
                add_conflict(*target, *source);
                add_conflict(*source, *target);
                continue;
            }
            affinity[*target].insert(*source);
            affinity[*source].insert(*target);
        }
    }
    // INS writes its result in place: its base costs a copy unless the
    // two share a color.
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (decode_opcode(instruction.opcode) != Opcode::Insert ||
                instruction.defs.size() != 1 || instruction.uses.empty()) {
                continue;
            }
            const auto base = virtual_id(instruction.uses.front());
            const auto target = virtual_id(instruction.defs.front());
            if (!base || !target || *base == *target ||
                interferes(*base, *target)) {
                continue;
            }
            affinity[*target].insert(*base);
            affinity[*base].insert(*target);
        }
    }
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Phi ||
                instruction.defs.size() != 1) {
                continue;
            }
            const auto target = virtual_id(instruction.defs.front());
            if (!target) continue;
            for (std::size_t index = 1;
                 index < instruction.operands.size(); index += 2) {
                const auto* predecessor =
                    std::get_if<machine::BlockOperand>(
                        &instruction.operands[index - 1]);
                const auto* incoming =
                    std::get_if<machine::RegisterOperand>(
                        &instruction.operands[index]);
                if (!incoming) continue;
                const auto source = virtual_id(incoming->value);
                if (!source || *source == *target ||
                    function.virtual_register_classes[*source] !=
                        function.virtual_register_classes[*target]) {
                    continue;
                }
                // An existing edge is a real overlap: the PHI result may
                // still be read after this incoming value is defined in
                // the predecessor.  Single-use of the incoming value is
                // not enough to prove coalescing safe.
                if (interferes(*source, *target)) continue;
                affinity[*target].insert(*source);
                affinity[*source].insert(*target);
                if (options_.cprop_registers && predecessor &&
                    predecessor->target.value < block_count &&
                    dominance.dominates(block.id.value,
                                        predecessor->target.value)) {
                    // Reserve a common color for a genuine loop-carried
                    // edge before unrelated ranges consume it. This is
                    // especially important for rotated loops, where a
                    // conditional critical edge cannot emit unconditional
                    // PHI moves in the latch itself.
                    backedge_affinity[*target].insert(*source);
                    backedge_affinity[*source].insert(*target);
                }
            }
        }
    }
    // Reserve a shared color when a loop update feeds another loop's
    // PHI. Keep PHI-to-PHI copies soft: reserving one of those colors can
    // exchange a copy on a cold edge for one on the loop's backedge.
    for (std::uint32_t id = 0; id < count; ++id) {
        if (backedge_affinity[id].empty()) continue;
        for (const auto other : affinity[id]) {
            if (other <= id || backedge_affinity[other].empty() ||
                backedge_affinity[id].contains(other)) continue;
            if (phi_values.contains(id) == phi_values.contains(other)) continue;
            const auto overlaps_partner = [&](auto value, auto partner) {
                return std::ranges::any_of(backedge_affinity[value], [&](auto member) {
                    return interferes(member, partner);
                });
            };
            if (overlaps_partner(id, other) || overlaps_partner(other, id)) continue;
            backedge_affinity[id].insert(other);
            backedge_affinity[other].insert(id);
        }
    }
    for (std::uint32_t id = 0; id < count; ++id) {
        auto& value = problem.values[id];
        // Eviction visits neighbors in set order. Recover that
        // order one row at a time instead of keeping two graphs.
        auto row = std::move(interference[id]);
        if (row.empty()) row.insert(value.neighbors.begin(), value.neighbors.end());
        value.neighbors.assign(row.begin(), row.end());
        value.affinities.assign(affinity[id].begin(), affinity[id].end());
        value.backedges.assign(backedge_affinity[id].begin(), backedge_affinity[id].end());
    }
    if (naked_) {
        coalesce_hard_registers(function, problem);
        std::vector<machine::PhysicalRegisterId> integer_colors, floating_colors;
        // A naked body colors temporaries only with the registers its
        // clobber contract declares and no hard-bound object owns;
        // expansion scratches take colors from the same set.
        for (const auto& name : entity.clobbers) {
            const auto physical = physical_register_id(name);
            if (!physical || physical->value <= 1 ||
                (release6(subtarget_) && name == release6_condition_fpr(subtarget_)) ||
                std::any_of(hard_slots_.begin(), hard_slots_.end(),
                            [&](const auto& hard) {
                                return hard.second == *physical;
                            })) {
                continue;
            }
            if (physical->value < fpr_physical_base) {
                integer_colors.push_back(*physical);
            } else {
                floating_colors.push_back(*physical);
            }
        }
        for (std::uint32_t id = 0; id < count; ++id) {
            auto& value = problem.values[id];
            const auto& colors = function.virtual_register_classes[id] == machine::VirtualRegisterClass::Floating
                ? floating_colors : integer_colors;
            const auto cls = file.class_for(function.virtual_register_classes[id], function.virtual_registers[id].bits);
            value.candidates.clear();
            if (cls) for (auto color : colors) {
                const auto first = static_cast<std::uint16_t>(color.value);
                if (first % 2U != 0 &&
                    ((*cls == 1 && !odd_fpr_colors_) ||
                     (*cls == 2 && !odd_double_fprs(subtarget_)))) continue;
                value.candidates.push_back({first, static_cast<std::uint16_t>(*cls == 2 && paired_fprs(subtarget_) ? 2 : 1)});
            }
        }
    }

    // Parallel copies: the moves of a PHI edge, of a piecewise return's
    // pieces, and of a call's register arguments and result pieces. A
    // color that closes a cycle among one copy's moves costs a move
    // through a scratch register each time the copy runs.
    using CopyEnd = native::CopyEndpoint;
    using CopyMove = native::AllocationMove;
    auto& copies = problem.copies;
    auto& copies_of = problem.copies_of;
    const auto add_copy = [&](std::vector<CopyMove> moves) {
        if (moves.size() < 2) return;
        for (const auto& move : moves) {
            for (const auto* end : {&move.source, &move.target}) {
                if (end->value &&
                    (copies_of[*end->value].empty() ||
                     copies_of[*end->value].back() != copies.size())) {
                    copies_of[*end->value].push_back(copies.size());
                }
            }
        }
        copies.push_back(std::move(moves));
    };
    const auto value_end = [&](machine::Register value)
        -> std::optional<CopyEnd> {
        if (const auto id = virtual_id(value)) return CopyEnd{*id, 0};
        return std::nullopt;
    };
    const auto physical_end = [&](const ValuePiece& piece)
        -> std::optional<CopyEnd> {
        if (piece.location.kind != LocationKind::Register) {
            return std::nullopt;
        }
        if (const auto physical = physical_register_id(piece.location.reg)) {
            return CopyEnd{std::nullopt, physical->value};
        }
        return std::nullopt;
    };
    for (const auto& block : function.blocks) {
        std::map<std::uint32_t, std::vector<CopyMove>> edges;
        // The copies that place a return's result form one parallel
        // copy.
        std::vector<CopyMove> placed;
        for (const auto& instruction : block.instructions) {
            if (instruction.kind == machine::InstructionKind::Copy &&
                !instruction.has_side_effects && instruction.uses.size() == 1 &&
                instruction.defs.size() == 1 &&
                instruction.defs.front().kind == machine::RegisterKind::Physical) {
                if (const auto source = value_end(instruction.uses.front())) {
                    placed.push_back(
                        {*source, CopyEnd{std::nullopt, instruction.defs.front().id}});
                }
                continue;
            }
            if (instruction.kind == machine::InstructionKind::Return) {
                if (placed.size() > 1) add_copy(std::move(placed));
                placed.clear();
                continue;
            }
            // The copies that place a call's arguments form one
            // parallel copy too.
            if (instruction.kind == machine::InstructionKind::Call &&
                placed.size() > 1) {
                add_copy(std::move(placed));
            }
            placed.clear();
            if (instruction.kind == machine::InstructionKind::Call) {
                const auto site = classify_call_site(
                    hir_, subtarget_, options_, instruction);
                if (!site) continue;
                std::vector<CopyMove> arguments;
                const auto& layout = site->second;
                for (std::size_t index = 0;
                     index < layout.call.arguments.size() &&
                     index < instruction.call_argument_types.size();
                     ++index) {
                    const auto& assignment = layout.call.arguments[index];
                    const auto operands =
                        machine::call_argument_operands(instruction, index);
                    const auto type = instruction.call_argument_types[index];
                    for (std::size_t piece = 0; piece < operands.count;
                         ++piece) {
                        const auto* operand =
                            std::get_if<machine::RegisterOperand>(
                                &instruction.operands[operands.first +
                                                      piece]);
                        if (!operand ||
                            (operands.count == 1 && !register_record_argument(
                                 hir_, function, instruction, index, assignment) &&
                             (memory_value(type) ||
                              !single_register_argument(
                                  assignment, is_floating(hir_, type),
                                  type_bits(hir_, type),
                                  operand->value.mode.bits,
                                  subtarget_))) ||
                            piece >= assignment.pieces.size()) {
                            continue;
                        }
                        const auto source = value_end(operand->value);
                        const auto target =
                            physical_end(assignment.pieces[piece]);
                        if (source && target) {
                            arguments.push_back({*source, *target});
                        }
                    }
                }
                add_copy(std::move(arguments));
                if (instruction.result_composition ==
                        machine::ResultComposition::Pieces &&
                    layout.results.size() == 1 &&
                    layout.results.front().pieces.size() ==
                        instruction.defs.size()) {
                    std::vector<CopyMove> results;
                    for (std::size_t index = 0;
                         index < instruction.defs.size(); ++index) {
                        const auto source = physical_end(
                            layout.results.front().pieces[index]);
                        const auto target =
                            value_end(instruction.defs[index]);
                        if (source && target) {
                            results.push_back({*source, *target});
                        }
                    }
                    add_copy(std::move(results));
                }
                continue;
            }
            if (instruction.opcode != Opcode::Phi ||
                instruction.defs.size() != 1) {
                continue;
            }
            const auto target = value_end(instruction.defs.front());
            if (!target) continue;
            for (std::size_t index = 0;
                 index + 1 < instruction.operands.size(); index += 2) {
                const auto* predecessor =
                    std::get_if<machine::BlockOperand>(
                        &instruction.operands[index]);
                const auto* incoming =
                    std::get_if<machine::RegisterOperand>(
                        &instruction.operands[index + 1]);
                const auto source =
                    incoming ? value_end(incoming->value) : std::nullopt;
                if (predecessor && source) {
                    edges[predecessor->target.value].push_back(
                        {*source, *target});
                }
            }
        }
        for (auto& [predecessor, moves] : edges) {
            add_copy(std::move(moves));
        }
    }
    return prepared;
}

// Check whether the integer operands of each instruction have colors
// before comparing spill costs. Floating operands have their own palette
// and may have an integer home.
bool MachineLowerer::scratch_values_colored(const machine::Function& function) const {
    const auto& colors = function.virtual_register_assignments;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            for (const auto* list : {&value.uses, &value.defs}) {
                for (const auto& operand : *list) {
                    if (operand.kind ==
                            machine::RegisterKind::Virtual &&
                        operand.id < colors.size() &&
                        function.virtual_register_classes[operand.id] ==
                            machine::VirtualRegisterClass::Integer &&
                        colorable_value(function, operand.id) &&
                        !colors[operand.id]) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

// The registers that spill code may write, in blocks that can return or
// in those that cannot.
native::RegisterFile MachineLowerer::spill_register_file(const machine::Function& function, bool scratch_temporaries,
                                         bool local_splits, bool returns) const {
    auto file = register_file(function);
    const auto emitter_scratch = [&](std::uint32_t unit) {
        return is_scalar_staging(function, {unit}) ||
            (unit >= fpr_physical_base && unit < fpr_physical_base + 6);
    };
    auto& integer_order = file.classes[0].order;
    for (unsigned i = 0; i < 4; ++i) {
        const native::RegisterCandidate color{
            static_cast<std::uint16_t>(staging_gpr(function, i).value)};
        if ((scratch_temporaries || local_splits) && (scratch_channels_ & (1U << i)) != 0 &&
            std::find(integer_order.begin(), integer_order.end(), color) ==
                integer_order.end()) {
            integer_order.push_back(color);
        }
    }
    if (local_splits) {
        const std::uint16_t count = paired_fprs(subtarget_) ? 2 : 1;
        for (const auto offset : {0U, 2U, 4U}) {
            const auto unit = static_cast<std::uint16_t>(fpr_physical_base + offset);
            file.classes[1].order.push_back({unit});
            file.classes[2].order.push_back({unit, count});
        }
    }
    auto own = native::call_preservation(
        file, subtarget_.target(), *abi_model(function.abi),
        pic_ != PicModel::None, physical_register_id);
    const auto& entity = hir_.function(function.source);
    unpreserve_planned(entity, file, function, own,
                       hir_.address_bits == 32);
    // A function whose callers read its exact clobbers may write only
    // the registers it already writes, and the scratches. They do not
    // see what code writes that cannot return.
    const bool exact = returns &&
        private_clobbers(entity) && (inputs_ ? inputs_->called : group_ && group_->called.contains(entity.id.value));
    const auto written = exact ? clobbered_registers(function, true, true, machine::return_paths(function))
                               : std::unordered_set<std::uint32_t>{};
    const auto& saved = function.callee_saved_registers;
    for (auto& cls : file.classes) {
        std::erase_if(cls.order, [&](auto color) {
            if (!file.available(color)) return true;
            for (unsigned i = 0; i < color.count; ++i) {
                const auto unit = static_cast<std::uint32_t>(color.first + i);
                const bool preserved = own.preserved_bits[unit] != 0;
                if (preserved &&
                    std::ranges::find(saved, save_register_identity({unit})) == saved.end())
                    return true;
                if (exact && !preserved && !written.contains(color.first) &&
                    !emitter_scratch(unit)) return true;
            }
            return false;
        });
    }
    return file;
}

void MachineLowerer::color_home_slots(machine::Function& function) const {
    std::vector<std::optional<machine::StackSlotId>> homes(function.virtual_registers.size());
    for (const auto& slot : function.stack_slots) if (!slot.elided && slot.spill_for) homes[slot.spill_for->value] = slot.id;
    for (const auto& block : function.blocks) for (const auto& instruction : block.instructions) {
        for (const auto& operand : instruction.operands) {
            const auto* slot = std::get_if<machine::StackSlotOperand>(&operand);
            if (!slot) continue;
            const auto owner = function.stack_slots[slot->slot.value].spill_for;
            if (owner && function.virtual_register_classes[owner->value] == machine::VirtualRegisterClass::Memory)
                homes[owner->value].reset();
        }
    }
    // Fixed parameter homes also serve full-body DWARF locations.
    for (const auto& block : function.blocks) for (const auto& instruction : block.instructions) {
        if (block.id != function.entry ||
            (!instruction.source_parameter && instruction.opcode != Opcode::Parameter && instruction.opcode != Opcode::Fparameter))
            continue;
        if (instruction.may_store && !instruction.operands.empty()) {
            if (const auto* slot = std::get_if<machine::StackSlotOperand>(&instruction.operands.front()))
                if (const auto owner = function.stack_slots[slot->slot.value].spill_for)
                    homes[owner->value].reset();
        }
        for (auto def : instruction.defs) {
            if (def.kind == machine::RegisterKind::Virtual) homes[def.id].reset();
        }
    }
    const auto home = [&](machine::Register value) -> std::optional<machine::Register> {
        if (value.kind != machine::RegisterKind::Virtual || !homes[value.id]) return std::nullopt;
        return machine::Register::virtual_register({homes[value.id]->value}, machine::i64);
    };
    machine::Function memory;
    memory.entry = function.entry;
    memory.virtual_registers.assign(function.stack_slots.size(), machine::i64);
    std::vector<bool> used(function.stack_slots.size());
    for (const auto& original : function.blocks) {
        machine::Block block;
        block.id = original.id; block.successors = original.successors;
        for (const auto& instruction : original.instructions) {
            machine::Instruction access;
            access.opcode = instruction.opcode;
            const auto append = [&](const auto& values, auto& output) {
                for (auto value : values) if (auto reg = home(value)) { output.push_back(*reg); used[reg->id] = true; }
            };
            append(instruction.defs, access.defs);
            if (phi_instruction(instruction)) {
                for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2) {
                    if (auto reg = home(std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value)) {
                        access.operands.push_back(instruction.operands[i]);
                        access.operands.emplace_back(machine::RegisterOperand{*reg});
                        access.uses.push_back(*reg); used[reg->id] = true;
                    }
                }
            } else append(instruction.uses, access.uses);
            for (const auto& operand : instruction.operands) {
                const auto* slot = std::get_if<machine::StackSlotOperand>(&operand);
                if (!slot || function.stack_slots[slot->slot.value].kind !=
                                 machine::StackSlotKind::Spill) {
                    continue;
                }
                const auto owner = function.stack_slots[slot->slot.value].spill_for;
                if (owner && !homes[owner->value]) continue;
                const auto reg = machine::Register::virtual_register(
                    {slot->slot.value}, machine::i64);
                used[reg.id] = true;
                if (instruction.may_load) access.uses.push_back(reg);
                if (instruction.may_store) access.defs.push_back(reg);
            }
            block.instructions.push_back(std::move(access));
        }
        memory.blocks.push_back(std::move(block));
    }
    native::color_home_slots(function, memory, used, phi_instruction, true);
}

} // namespace detail

} // namespace cross::mips
