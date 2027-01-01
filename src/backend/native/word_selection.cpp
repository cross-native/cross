// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/word_selection.hpp"

#include "middle/shrink_wrap.hpp"

#include <algorithm>
#include <iterator>

namespace cross::native {

using machine::BlockId;
using machine::InstructionKind;

void WordSelector::run() {
    std::vector<machine::Block*> blocks;
    for (auto& block : function_.blocks) {
        if (block.id.value >= blocks.size()) blocks.resize(block.id.value + 1U);
        blocks[block.id.value] = &block;
    }
    const auto framed = machine::framed_blocks(function_);
    bool has_words = function_.frame.program && !function_.frame.program->prologue.empty();
    for (std::size_t index = 0; index < function_.layout.size(); ++index) {
        auto& block = *blocks[function_.layout[index].value];
        const auto next = index + 1 < function_.layout.size() &&
            blocks[function_.layout[index + 1].value]->cold == block.cold
            ? std::optional(function_.layout[index + 1]) : std::nullopt;
        framed_ = framed[block.id.value];
        select_block(block, next);
        if (function_.frame.begins_at(block.id)) {
            const auto& prologue = function_.frame.program->prologue;
            block.instructions.insert(block.instructions.begin(), prologue.begin(), prologue.end());
            for (std::size_t at = 0; at < prologue.size(); ++at) {
                auto& word = block.instructions[at];
                word.frame_effect->region = machine::FrameRegion::Prologue;
                word.debug_continuation = true;
            }
        }
        has_words = has_words || std::ranges::any_of(block.instructions, facts_.emits_word);
    }
    if (!has_words && !function_.layout.empty()) {
        auto& code = blocks[function_.layout.back().value]->instructions;
        // A body with no words ends in an empty block or unreachable.
        if (code.empty()) {
            code.emplace_back();
            code.back().debug_continuation = true;
        }
        trap(code.back());
    }
}

void WordSelector::select_block(machine::Block& block, std::optional<BlockId> next) {
    tail_transfer_ = false;
    bool expanded = false;
    auto& code = block.instructions;
    for (std::size_t index = 0; index < code.size(); ++index) {
        auto& instruction = code[index];
        near_ = &instruction;
        keep_ = true;
        if (index + 1 == code.size() && function_.frame.ends_at(block.id))
            epilogue(instruction);
        select(instruction, block, next);
        if (!expanded && extra_.empty() && keep_) continue;
        if (!expanded && !keep_ && extra_.size() == 1) {
            instruction = std::move(extra_.front());
            extra_.clear();
            continue;
        }
        if (!expanded && index + 1 == code.size()) {
            // A return can be the only expansion in a long block.
            auto last = std::move(instruction);
            code.pop_back();
            code.reserve(code.size() + extra_.size() + keep_);
            code.insert(code.end(), std::make_move_iterator(extra_.begin()),
                        std::make_move_iterator(extra_.end()));
            extra_.clear();
            if (keep_) code.push_back(std::move(last));
            return;
        }
        if (!expanded) {
            expanded = true;
            const auto exits = function_.frame.program ? function_.frame.program->epilogue.size() : 0;
            words_.reserve(code.size() + extra_.size() + exits);
            words_.insert(words_.end(), std::make_move_iterator(code.begin()),
                          std::make_move_iterator(code.begin() + static_cast<std::ptrdiff_t>(index)));
        }
        words_.insert(words_.end(), std::make_move_iterator(extra_.begin()),
                      std::make_move_iterator(extra_.end()));
        extra_.clear();
        if (keep_) words_.push_back(std::move(instruction));
    }
    if (expanded) {
        code.swap(words_);
        words_.clear();
    }
}

machine::Instruction& WordSelector::word(machine::TargetOpcodeId opcode, std::initializer_list<Register> defs,
                                         std::initializer_list<Register> uses,
                                         std::initializer_list<machine::Operand> operands) {
    auto& instruction = extra_.emplace_back();
    instruction.opcode = opcode;
    instruction.location = near_->location;
    instruction.inline_site = near_->inline_site;
    // Until the last word has run, the instruction has no effect to show.
    instruction.debug_continuation = true;
    instruction.take_debug_place(*near_);
    instruction.defs = defs;
    instruction.uses = uses;
    instruction.operands = operands;
    return instruction;
}

void WordSelector::debug_anchor(machine::TargetOpcodeId opcode) {
    if (!debug_) return;
    auto& anchor = word(opcode, {}, {}, {});
    anchor.debug_continuation = false;
    // A sibling transfer has no returning call clobbers.
    if (opcode == facts_.debug_exit && near_->tail_transfer) return;
    anchor.defs = near_->defs;
    anchor.clobbers = near_->clobbers;
}

void WordSelector::select_condition(Instruction& instruction, machine::Block& block, std::optional<BlockId> next) {
    const auto falsity = std::get<machine::BlockOperand>(instruction.operands.back());
    instruction.operands.pop_back();
    const auto truth = std::get<machine::BlockOperand>(instruction.operands.back());
    instruction.operands.pop_back();
    const bool inverted = next == truth.target;
    const auto taken = inverted ? falsity : truth;
    const auto other = inverted ? truth : falsity;
    branch(instruction, inverted);
    instruction.operands.emplace_back(taken);
    instruction.condition_predicate = {};
    if (next == other.target) {
        instruction.operands.emplace_back(other);
        block.successors = {taken.target, other.target};
        return;
    }
    const auto location = instruction.location;
    const auto inline_site = instruction.inline_site;
    instruction.kind = InstructionKind::Target;
    extra_.push_back(std::move(instruction));
    instruction = {};
    instruction.kind = InstructionKind::ConditionalBranch;
    instruction.opcode = facts_.jump;
    instruction.location = location;
    instruction.inline_site = inline_site;
    instruction.debug_continuation = true;
    instruction.operands = {other, taken};
    block.successors = {other.target, taken.target};
}

void WordSelector::epilogue(Instruction& instruction) {
    if (!function_.frame.program) return;
    debug_anchor(facts_.debug_exit);
    if (debug_) instruction.debug_continuation = true;
    if (!framed_) return;
    // Keep the frame template for the shared stack-state verifier.
    for (const auto& effect : function_.frame.program->epilogue) {
        auto& word = extra_.emplace_back(effect);
        word.frame_effect->region = machine::FrameRegion::Epilogue;
        word.debug_continuation = true;
    }
}

void WordSelector::select(Instruction& instruction, machine::Block& block, std::optional<BlockId> next) {
    switch (instruction.kind) {
    case InstructionKind::Target: select_target(instruction); return;
    case InstructionKind::Copy: copy(instruction); return;
    case InstructionKind::Branch:
        if (std::get<machine::BlockOperand>(instruction.operands[0]).target != next)
            instruction.opcode = facts_.jump;
        return;
    case InstructionKind::ConditionalBranch: select_condition(instruction, block, next); return;
    case InstructionKind::IndirectBranch:
        instruction.opcode = std::holds_alternative<machine::SymbolOperand>(instruction.operands.front())
            ? facts_.jump : facts_.jump_register;
        return;
    case InstructionKind::Call: {
        const bool direct = std::holds_alternative<machine::SymbolOperand>(instruction.operands.front());
        if (instruction.must_tail || instruction.tail_transfer) {
            if (!direct) protect_tail_target(instruction);
            epilogue(instruction);
            instruction.opcode = direct ? facts_.jump : facts_.jump_register;
            tail_transfer_ = true;
            return;
        }
        instruction.opcode = direct ? facts_.call : facts_.call_register;
        if (instruction.operands.size() == 2) {
            const auto released = std::get<machine::ImmediateOperand>(instruction.operands[1]).value;
            instruction.operands.resize(1);
            extra_.push_back(instruction);
            reclaim_arguments(released);
            keep_ = false;
        }
        return;
    }
    case InstructionKind::Return:
        if (tail_transfer_) return;
        epilogue(instruction);
        if (!instruction.operands.empty()) {
            release_arguments(std::get<machine::ImmediateOperand>(instruction.operands[0]).value);
            instruction.operands.clear();
        }
        instruction.opcode = facts_.leave;
        return;
    case InstructionKind::Trap: trap(instruction); return;
    case InstructionKind::Unreachable: return;
    case InstructionKind::ImplicitDef:
    case InstructionKind::Scratch:
        diagnostics_.error(instruction.location, "unmaterialized allocation scratch");
        return;
    }
}

} // namespace cross::native
