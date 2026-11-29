// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/relaxation.hpp"

#include "backend/native/branch_layout.hpp"
#include "target/aarch64/final_words.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <unordered_map>

namespace cross::aarch64 {
namespace {

using machine::Block;
using machine::BlockId;
using machine::Instruction;
using machine::InstructionKind;
using machine::Operand;
using Layout = native::BranchLayout<std::uint64_t>;

constexpr std::uint64_t block_label_bit = std::uint64_t{1} << 62;

std::uint64_t key(BlockId block) { return block_label_bit | block.value; }

// Relaxed branches carry the CFG destination as an extra operand on
// their island label. Its unwind state can differ from the insertion site.
bool island_cfi(const Instruction& word) {
    return word.opcode == Opcode::LocalLabel && word.operands.size() == 2;
}

std::optional<std::uint64_t> key(const Operand& target) {
    if (const auto* block = std::get_if<machine::BlockOperand>(&target)) return key(block->target);
    if (const auto* local = std::get_if<machine::ImmediateOperand>(&target)) return local->value;
    return std::nullopt;
}

std::size_t target_index(Opcode opcode) {
    switch (opcode) {
    case Opcode::B: return 0;
    case Opcode::Tbz:
    case Opcode::Tbnz: return 2;
    default: return 1;
    }
}

std::int64_t reach(Opcode opcode, std::int64_t jump_reach) {
    switch (opcode) {
    case Opcode::B: return jump_reach;
    case Opcode::BCond:
    case Opcode::Cbz:
    case Opcode::Cbnz: return 1 << 20;
    case Opcode::Tbz:
    case Opcode::Tbnz: return 1 << 15;
    default: return 0;
    }
}

machine::ImmediateOperand local_label(std::uint64_t id) { return {id, 0, machine::i64, false}; }

void invert_branch(Instruction& word) {
    switch (decode_opcode(word.opcode)) {
    case Opcode::BCond: std::get<machine::ImmediateOperand>(word.operands[0]).value ^= 1U; break;
    case Opcode::Cbz: word.opcode = Opcode::Cbnz; break;
    case Opcode::Cbnz: word.opcode = Opcode::Cbz; break;
    case Opcode::Tbz: word.opcode = Opcode::Tbnz; break;
    case Opcode::Tbnz: word.opcode = Opcode::Tbz; break;
    default: break;
    }
}

struct Site {
    std::size_t block;
    std::size_t index;
    Layout::Position pc;
};

class Relaxation {
public:
    Relaxation(machine::Function& function, std::int64_t jump_reach)
        : function_(function), jump_reach_(jump_reach) {
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            const auto id = function_.blocks[index].id.value;
            if (id >= indices_.size()) indices_.resize(id + 1U);
            indices_[id] = index;
        }
    }

    void run() {
        native::relax_branches([&] { return measure(); }, [&](const auto& sites) { expand(sites); });
        for (auto& block : function_.blocks) block.predecessors.clear();
        for (const auto& block : function_.blocks) for (auto successor : block.successors)
            at(successor).predecessors.push_back(block.id);
    }

private:
    Block& at(BlockId id) { return function_.blocks[indices_[id.value]]; }

    std::int64_t prologue_bytes() const {
        return function_.frame.program && !function_.frame.prologue_block
            ? 4 * std::ranges::count_if(function_.frame.program->prologue, emits_word) : 0;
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
                const auto opcode = decode_opcode(word.opcode);
                const Layout::Position pc{part, offset};
                if (opcode == Opcode::LocalLabel) {
                    const auto id = *key(word.operands[0]);
                    layout.bind(id, pc);
                    if (id & island_label_bit) next_island_ = std::max(next_island_, (id & ~island_label_bit) + 1);
                }
                if (const auto limit = reach(opcode, jump_reach_)) {
                    if (const auto target = key(word.operands[target_index(opcode)])) {
                        layout.branch(sites_.size(), pc, *target, -limit, limit, opcode == Opcode::B);
                        sites_.push_back({block_index, index, pc});
                    }
                }
                if (emits_word(word)) offset += 4;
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
        jump.opcode = Opcode::B;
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
        const auto target = target_index(decode_opcode(word.opcode));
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
        invert_branch(branch);
        branch.kind = InstructionKind::ConditionalBranch;
        branch.operands.resize(target + 1);
        branch.operands[target] = machine::BlockOperand{second};
        branch.operands.push_back(machine::BlockOperand{first});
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
                if (word.opcode == Opcode::LocalLabel && key(word.operands[0]) == target) {
                    position = offset;
                    break;
                }
                if (emits_word(word)) offset += 4;
            }
            if (position) break;
        }
        const auto cut = site.pc.offset + (*position > site.pc.offset ? jump_reach_ / 2 : -jump_reach_ / 2);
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
            source.operands.insert(source.operands.begin(), island);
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
                    if (code[index].kind == InstructionKind::ConditionalBranch && code[index].opcode == Opcode::B)
                        --index;
                    // A jump island reached from the body needs body CFI,
                    // even when its cut lands partway through a frame exit.
                    while (index != 0) {
                        const auto& previous = code[index - 1];
                        if (previous.opcode != Opcode::DebugExit &&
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
                    words[0].opcode = words[2].opcode = Opcode::B;
                    words[1].opcode = words[3].opcode = Opcode::LocalLabel;
                    words[0].operands = {resume};
                    words[1].operands = {island};
                    words[2].operands = {destination};
                    words[3].operands = {resume};
                    if (state) {
                        words[1].operands.push_back(machine::BlockOperand{*state});
                        words[3].operands.push_back(island);
                    }
                    code.insert(code.begin() + static_cast<std::ptrdiff_t>(index), std::make_move_iterator(words.begin()),
                                std::make_move_iterator(words.end()));
                    return;
                }
                if (emits_word(code[index])) offset += 4;
            }
        }
    }

    void expand(const std::vector<std::size_t>& overflows) {
        bool conditional = false;
        // Rewrite from the end so earlier block indices stay valid.
        for (const auto index : std::views::reverse(overflows)) {
            const auto& site = sites_[index];
            const auto& word = at(function_.layout[site.block]).instructions[site.index];
            if (word.opcode == Opcode::B) continue;
            relax_condition(site);
            conditional = true;
        }
        if (!conditional) relax_jump(sites_[overflows.front()]);
    }

    machine::Function& function_;
    std::int64_t jump_reach_;
    std::vector<std::size_t> indices_;
    std::vector<Site> sites_;
    std::unordered_map<std::uint64_t, BlockId> island_states_;
    std::uint64_t next_island_{};
};

} // namespace

void relax_branches(machine::Function& function, std::int64_t jump_reach) {
    Relaxation(function, jump_reach).run();
}

} // namespace cross::aarch64
