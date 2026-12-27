// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/target_facts.hpp"
#include "common/diagnostic.hpp"
#include "middle/machine_ir.hpp"

#include <initializer_list>
#include <optional>
#include <vector>

namespace cross::native {

// Turns an allocated function into its final words, of which each prints as
// one instruction: places the frame's entries and exits, resolves frame
// slots, and branches only where the next block of the layout does not
// follow. A target derives its selector from it and supplies the words of
// its own instructions.
class WordSelector {
public:
    WordSelector(machine::Function& function, const TargetFacts& facts, bool debug, Diagnostics& diagnostics)
        : function_(function), facts_(facts), debug_(debug), diagnostics_(diagnostics) {}
    virtual ~WordSelector() = default;
    WordSelector(const WordSelector&) = delete;
    WordSelector& operator=(const WordSelector&) = delete;

    void run();

protected:
    using Instruction = machine::Instruction;
    using Register = machine::Register;

    // --- What the target supplies ---

    // Makes `instruction` a word, after those that word() adds, or clears
    // keep_ where these replace it.
    virtual void select_target(Instruction& instruction) = 0;
    virtual void copy(Instruction& instruction) = 0;
    virtual void trap(Instruction& instruction) = 0;
    // Move an indirect destination out of the registers the epilogue restores.
    virtual void protect_tail_target(Instruction&) {}
    // Makes a conditional branch a word, whose destination follows its
    // operands; an inverted one goes there where its condition fails.
    virtual void branch(Instruction& instruction, bool inverted) = 0;
    // Takes back the argument area that a callee has released, and releases
    // the function's own before it returns.
    virtual void reclaim_arguments(std::uint64_t bytes) = 0;
    virtual void release_arguments(std::uint64_t bytes) = 0;

    // --- What it uses ---

    Instruction& word(machine::TargetOpcodeId opcode, std::initializer_list<Register> defs,
                      std::initializer_list<Register> uses, std::initializer_list<machine::Operand> operands);
    // With -g, what the variables hold where the instruction's words begin.
    void debug_anchor() { debug_anchor(facts_.debug_anchor); }

    machine::Function& function_;
    const TargetFacts& facts_;
    bool debug_;
    Diagnostics& diagnostics_;
    // The words before the instruction being selected, and whether it stays.
    std::vector<Instruction> extra_;
    bool keep_{};

private:
    void select_block(machine::Block& block, std::optional<machine::BlockId> next);
    void select(Instruction& instruction, machine::Block& block, std::optional<machine::BlockId> next);
    void select_condition(Instruction& instruction, machine::Block& block, std::optional<machine::BlockId> next);
    void debug_anchor(machine::TargetOpcodeId opcode);
    void epilogue(Instruction& instruction);

    bool framed_{};
    const Instruction* near_{};
    std::vector<Instruction> words_;
    bool tail_transfer_{};
};

} // namespace cross::native
