// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/relaxation.hpp"

#include "target/aarch64/machine.hpp"

#include <algorithm>
#include <unordered_map>

namespace cross::aarch64 {
namespace {

// Upper bounds include the remaining constant and frame-address pseudos.
// Their overestimate can only relax an additional branch near its limit.
std::uint64_t size_bound(const machine::Instruction& instruction,
                         const machine::Function& function) {
    using machine::InstructionKind;
    if (instruction.kind == InstructionKind::Unreachable) return 0;
    if (instruction.kind == InstructionKind::ConditionalBranch) return 8;
    if (instruction.kind == InstructionKind::Return ||
        (instruction.kind == InstructionKind::Call && instruction.must_tail)) {
        std::uint64_t size = 4;
        if (function.frame.program) for (const auto& effect : function.frame.program->epilogue) {
            size += effect.opcode == Opcode::FrameAdjust ? 8U : 4U;
        }
        return size;
    }
    if (instruction.kind == InstructionKind::Copy) {
        if (instruction.may_load || instruction.may_store) return 12;
        return instruction.defs.front().id == instruction.uses.front().id ? 0U : 4U;
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::MovImmediate: return 16;
    case Opcode::StackAddress:
    case Opcode::FrameAdjust: return 8;
    default: break;
    }
    if (instruction.may_load || instruction.may_store) return 12;
    return 4;
}

std::size_t truth_index(const machine::Instruction& instruction) {
    return instruction.condition_predicate == Opcode::BranchZero ? 2U :
           instruction.condition_predicate == Opcode::BranchBit ? 3U : 1U;
}

machine::BlockId target(const machine::Instruction& instruction, std::size_t index) {
    return std::get<machine::BlockOperand>(instruction.operands[index]).target;
}

} // namespace

void relax_branches(machine::Function& function) {
    using machine::Block;
    using machine::BlockId;
    std::uint32_t next_id = 0;
    for (const auto& block : function.blocks) next_id = std::max(next_id, block.id.value + 1U);
    bool changed = true;
    while (changed) {
        changed = false;
        std::unordered_map<std::uint32_t, std::size_t> indices;
        for (std::size_t index = 0; index < function.blocks.size(); ++index) indices.emplace(function.blocks[index].id.value, index);
        std::unordered_map<std::uint32_t, std::int64_t> offsets;
        std::int64_t offset = 0;
        for (auto id : function.layout) {
            offsets[id.value] = offset;
            for (const auto& instruction : function.blocks[indices.at(id.value)].instructions)
                offset += static_cast<std::int64_t>(size_bound(instruction, function));
        }
        std::vector<Block> added;
        std::vector<BlockId> layout;
        for (std::size_t index = 0; index < function.layout.size(); ++index) {
            const auto id = function.layout[index];
            auto& block = function.blocks[indices.at(id.value)];
            const auto next = index + 1 < function.layout.size()
                ? std::optional<BlockId>(function.layout[index + 1]) : std::nullopt;
            layout.push_back(id);
            auto at = offsets.at(id.value);
            for (auto& instruction : block.instructions) {
                if (instruction.kind != machine::InstructionKind::ConditionalBranch) {
                    at += static_cast<std::int64_t>(size_bound(instruction, function));
                    continue;
                }
                const auto truth = truth_index(instruction);
                const auto falsity = truth + 1;
                const auto taken = next && *next == target(instruction, truth) ? falsity : truth;
                const auto distance = offsets.at(target(instruction, taken).value) - at;
                at += static_cast<std::int64_t>(size_bound(instruction, function));
                const auto reach = instruction.condition_predicate == Opcode::BranchBit ? 32768 : 1048576;
                if (distance >= -reach && distance < reach) continue;
                // When neither edge falls through, route both through nearby
                // blocks so changing the layout cannot expose another far edge.
                const bool falls_through = next &&
                    (*next == target(instruction, truth) || *next == target(instruction, falsity));
                for (auto edge : {truth, falsity}) {
                    if (falls_through && edge != taken) continue;
                    const auto destination = target(instruction, edge);
                    Block trampoline;
                    trampoline.id = {next_id++};
                    trampoline.location = instruction.location;
                    // It follows its branch, in that branch's part.
                    trampoline.cold = block.cold;
                    trampoline.reachable = true;
                    trampoline.successors = {destination};
                    machine::Instruction jump;
                    jump.kind = machine::InstructionKind::Branch;
                    jump.location = instruction.location;
                    jump.inline_site = instruction.inline_site;
                    jump.operands = {machine::BlockOperand{destination}};
                    trampoline.instructions.push_back(std::move(jump));
                    std::get<machine::BlockOperand>(instruction.operands[edge]).target = trampoline.id;
                    for (auto& successor : block.successors) if (successor == destination) successor = trampoline.id;
                    layout.push_back(trampoline.id);
                    added.push_back(std::move(trampoline));
                }
                changed = true;
            }
        }
        if (changed) {
            function.layout = std::move(layout);
            function.blocks.insert(function.blocks.end(), std::make_move_iterator(added.begin()),
                                   std::make_move_iterator(added.end()));
        }
    }
    for (auto& block : function.blocks) block.predecessors.clear();
    std::unordered_map<std::uint32_t, std::size_t> indices;
    for (std::size_t index = 0; index < function.blocks.size(); ++index) indices.emplace(function.blocks[index].id.value, index);
    for (const auto& block : function.blocks) for (auto successor : block.successors)
        function.blocks[indices.at(successor.value)].predecessors.push_back(block.id);
}

} // namespace cross::aarch64
