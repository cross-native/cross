// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/branch_relaxation.hpp"

#include "backend/native/branch_layout.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <unordered_map>

namespace cross::native {
namespace {

using machine::Block;
using machine::BlockId;
using machine::Instruction;
using machine::InstructionKind;
using machine::Operand;
using Layout = BranchLayout<std::uint64_t>;

constexpr std::uint64_t block_label_bit = std::uint64_t{1} << 62;

std::uint64_t key(BlockId block) { return block_label_bit | block.value; }


std::optional<std::uint64_t> key(const Operand& target) {
    if (const auto* block = std::get_if<machine::BlockOperand>(&target)) return key(block->target);
    if (const auto* local = std::get_if<machine::ImmediateOperand>(&target)) return local->value;
    return std::nullopt;
}

machine::ImmediateOperand local_label(std::uint64_t id) { return {id, 0, machine::i64, false}; }

struct Site {
    std::size_t block;
    std::size_t index;
    Layout::Position pc;
};

class Relaxation {
public:
    Relaxation(machine::Function& function, const TargetFacts& facts, const BranchRelaxation& target)
        : function_(function), facts_(facts), target_(target) {
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            const auto id = function_.blocks[index].id.value;
            if (id >= indices_.size()) indices_.resize(id + 1U);
            indices_[id] = index;
        }
    }

    void run() {
        relax_branches([&] { return measure(); }, [&](const auto& sites) { expand(sites); });
        for (auto& block : function_.blocks) block.predecessors.clear();
        for (const auto& block : function_.blocks) for (auto successor : block.successors)
            at(successor).predecessors.push_back(block.id);
    }

private:
    // Relaxed branches carry the CFG destination as an extra operand on
    // their island label. Its unwind state can differ from the insertion
    // site.
    bool island_cfi(const Instruction& word) const {
        return word.opcode == facts_.label && word.operands.size() == 2;
    }

    Block& at(BlockId id) { return function_.blocks[indices_[id.value]]; }

    std::int64_t bytes(const Instruction& word) const {
        return !facts_.emits_word(word) ? 0 : target_.bytes ? target_.bytes(word) : 4;
    }

    std::int64_t prologue_bytes() const {
        std::int64_t result = 0;
        if (function_.frame.program && !function_.frame.prologue_block)
            for (const auto& word : function_.frame.program->prologue) result += bytes(word);
        return result;
    }

    std::vector<std::size_t> measure() {
        Layout layout;
        sites_.clear();
        std::array<std::int64_t, 2> offsets{prologue_bytes(), 0};
        for (std::size_t block_index = 0; block_index < function_.layout.size(); ++block_index) {
            const auto& block = at(function_.layout[block_index]);
            const unsigned part = block.cold;
            auto& offset = offsets[part];
            layout.bind(key(block.id), {part, offset});
            for (std::size_t index = 0; index < block.instructions.size(); ++index) {
                const auto& word = block.instructions[index];
                const Layout::Position pc{part, offset};
                if (word.opcode == facts_.label) {
                    const auto id = *key(word.operands[0]);
                    layout.bind(id, pc);
                    if (id & island_label_bit) next_island_ = std::max(next_island_, (id & ~island_label_bit) + 1);
                }
                const bool jump = word.opcode == facts_.jump;
                if (const auto limit = jump ? target_.jump_reach : target_.reach(word.opcode)) {
                    if (const auto target = key(word.operands[jump ? 0 : target_.target_index(word.opcode)])) {
                        layout.branch(sites_.size(), pc, *target, -limit, limit, jump);
                        sites_.push_back({block_index, index, pc});
                    }
                }
                offset += bytes(word);
            }
        }
        return layout.overflows();
    }

    BlockId trampoline(const Instruction& from, BlockId target, bool cold) {
        Block block;
        block.id = {static_cast<std::uint32_t>(indices_.size())};
        block.location = from.location;
        block.cold = cold;
        block.reachable = true;
        block.successors = {target};
        Instruction jump;
        jump.kind = InstructionKind::Branch;
        jump.opcode = facts_.jump;
        jump.location = from.location;
        jump.inline_site = from.inline_site;
        jump.operands = {machine::BlockOperand{target}};
        block.instructions.push_back(std::move(jump));
        const auto id = block.id;
        indices_.push_back(function_.blocks.size());
        function_.blocks.push_back(std::move(block));
        return id;
    }

    void relax_condition(const Site& site) {
        const auto id = function_.layout[site.block];
        auto& source = at(id);
        auto& code = source.instructions;
        auto& word = code[site.index];
        const auto target = target_.target_index(word.opcode);
        const auto taken = std::get<machine::BlockOperand>(word.operands[target]).target;
        const bool has_fallthrough = word.kind == InstructionKind::ConditionalBranch;
        const auto other = std::get<machine::BlockOperand>(
            has_fallthrough ? word.operands[target + 1] : code.back().operands[0]).target;
        const auto cold = source.cold;
        // Copy the origin before appending blocks can move their storage.
        const auto location = word.location;
        const auto inline_site = word.inline_site;
        Instruction origin;
        origin.location = location;
        origin.inline_site = inline_site;
        const auto first = trampoline(origin, taken, cold);
        const auto second = has_fallthrough ? other : trampoline(origin, other, cold);
        auto& branch = at(id).instructions[site.index];
        target_.invert(branch);
        branch.kind = InstructionKind::ConditionalBranch;
        branch.operands.resize(target + 1);
        branch.operands[target] = machine::BlockOperand{second};
        branch.operands.emplace_back(machine::BlockOperand{first});
        at(id).successors = {second, first};
        if (!has_fallthrough) at(id).instructions.pop_back();
        auto insert = function_.layout.insert(function_.layout.begin() + static_cast<std::ptrdiff_t>(site.block + 1), first);
        if (!has_fallthrough) function_.layout.insert(insert + 1, second);
    }

    // With no register available to clobber, hop about half a B reach at
    // a time. The guard preserves the original fallthrough at the cut,
    // including cuts inside very large basic blocks.
    void relax_jump(const Site& site) {
        auto& source = at(function_.layout[site.block]).instructions[site.index];
        const auto destination = source.operands[0];
        const auto target = *key(destination);
        std::int64_t offset = site.pc.part ? 0 : prologue_bytes();
        std::optional<std::int64_t> position;
        for (const auto id : function_.layout) {
            const auto& block = at(id);
            if (block.cold != site.pc.part) continue;
            if (key(id) == target) position = offset;
            if (position) break;
            for (const auto& word : block.instructions) {
                if (word.opcode == facts_.label && key(word.operands[0]) == target) {
                    position = offset;
                    break;
                }
                offset += bytes(word);
            }
            if (position) break;
        }
        const auto hop = target_.jump_reach / 2;
        const auto cut = site.pc.offset + (*position > site.pc.offset ? hop : -hop);
        const auto island = local_label(island_label_bit | next_island_++);
        const auto resume = local_label(island_label_bit | next_island_++);
        std::optional<BlockId> state;
        if (function_.frame.prologue_block || !function_.frame.components.empty()) {
            if (const auto* block = std::get_if<machine::BlockOperand>(&destination)) {
                state = block->target;
            } else if (const auto found = island_states_.find(target); found != island_states_.end()) {
                state = found->second;
            }
            if (state) island_states_.emplace(island.value, *state);
        }
        if (std::holds_alternative<machine::BlockOperand>(destination) &&
            source.kind != InstructionKind::Target)
            source.operands.emplace(source.operands.begin(), island);
        else
            source.operands[0] = island;
        offset = site.pc.part ? 0 : prologue_bytes();
        for (const auto id : function_.layout) {
            auto& block = at(id);
            if (block.cold != site.pc.part) continue;
            auto& code = block.instructions;
            for (std::size_t index = 0; index < code.size(); ++index) {
                if (offset >= cut) {
                    // Keep a two-word conditional transfer contiguous.
                    if (code[index].kind == InstructionKind::ConditionalBranch && code[index].opcode == facts_.jump)
                        --index;
                    // A jump island reached from the body needs body CFI,
                    // even when its cut lands partway through a frame exit.
                    while (index != 0) {
                        const auto& previous = code[index - 1];
                        if (previous.opcode != facts_.debug_exit &&
                            (!previous.frame_effect || previous.frame_effect->region != machine::FrameRegion::Epilogue))
                            break;
                        --index;
                    }
                    // Keep an existing CFI island and its guard together.
                    if (island_cfi(code[index])) {
                        index -= std::holds_alternative<machine::BlockOperand>(code[index].operands[1])
                            ? 1U : 3U;
                    } else if (index != 0 && island_cfi(code[index - 1]) &&
                               std::holds_alternative<machine::BlockOperand>(code[index - 1].operands[1])) {
                        index -= 2;
                    }
                    std::array<Instruction, 4> words;
                    for (auto& word : words) word.debug_continuation = true;
                    words[0].opcode = words[2].opcode = facts_.jump;
                    words[1].opcode = words[3].opcode = facts_.label;
                    words[0].operands = {resume};
                    words[1].operands = {island};
                    words[2].operands = {destination};
                    words[3].operands = {resume};
                    if (state) {
                        words[1].operands.emplace_back(machine::BlockOperand{*state});
                        words[3].operands.emplace_back(island);
                    }
                    code.insert(code.begin() + static_cast<std::ptrdiff_t>(index), std::make_move_iterator(words.begin()),
                                std::make_move_iterator(words.end()));
                    return;
                }
                offset += bytes(code[index]);
            }
        }
    }

    void expand(const std::vector<std::size_t>& overflows) {
        bool conditional = false;
        // Rewrite from the end so earlier block indices stay valid.
        for (const auto index : std::views::reverse(overflows)) {
            const auto& site = sites_[index];
            const auto& word = at(function_.layout[site.block]).instructions[site.index];
            if (word.opcode == facts_.jump) continue;
            relax_condition(site);
            conditional = true;
        }
        if (!conditional) relax_jump(sites_[overflows.front()]);
    }

    machine::Function& function_;
    const TargetFacts& facts_;
    const BranchRelaxation& target_;
    std::vector<std::size_t> indices_;
    std::vector<Site> sites_;
    std::unordered_map<std::uint64_t, BlockId> island_states_;
    std::uint64_t next_island_{};
};

} // namespace

void relax_branches(machine::Function& function, const TargetFacts& facts, const BranchRelaxation& target) {
    Relaxation(function, facts, target).run();
}

} // namespace cross::native
