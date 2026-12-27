// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/partition.hpp"

#include "common/control_flow.hpp"

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cross::native {

bool may_partition(const machine::Function& function, const hir::Function& entity) {
    if (entity.naked || entity.section || entity.mergeable ||
        entity.temperature == hir::FunctionTemperature::Cold) {
        return false;
    }
    return std::ranges::none_of(function.blocks, [](const machine::Block& block) {
        return std::ranges::any_of(block.instructions, [](const machine::Instruction& value) {
            return value.patch.has_value();
        });
    });
}

// A join stays in the main part if even one ordinary path reaches it.
static std::vector<bool> hinted_cold_blocks(const machine::Function& function, const PartitionPolicy& policy) {
    if (std::ranges::none_of(function.blocks, [](const auto& block) {
            return block.prediction && block.prediction->hinted;
        })) return {};
    std::vector<bool> cold(function.blocks.size(), true);
    std::vector<machine::BlockId> pending{function.entry};
    cold[function.entry.value] = false;
    while (!pending.empty()) {
        const auto& block = function.blocks[pending.back().value];
        pending.pop_back();
        std::optional<std::uint32_t> unlikely;
        // Late CFG edits can replace one or both targets.
        if (const auto& p = block.prediction; p && p->hinted && block.successors.size() == 2 &&
            std::ranges::find(block.successors, machine::BlockId{p->truth}) != block.successors.end() &&
            std::ranges::find(block.successors, machine::BlockId{p->falsity}) != block.successors.end())
            unlikely = p->taken < branch_certain / 2 ? p->truth : p->falsity;
        for (const auto next : block.successors) {
            if (next.value == unlikely || !cold[next.value]) continue;
            cold[next.value] = false;
            pending.push_back(next);
        }
    }
    // Even a seldom-taken loop exit can run on every invocation.
    const auto runs = estimated_block_frequencies(function, branch_certain);
    for (const auto& block : function.blocks) {
        const auto id = block.id.value;
        if (cold[id] && (runs[id] > branch_certain / 8 || (policy.stays && policy.stays(block.id))))
            cold[id] = false;
    }
    return cold;
}

static std::vector<bool> sampled_cold_blocks(const machine::Function& function, const PartitionPolicy& policy,
                                             const std::vector<std::optional<std::uint64_t>>& known) {
    const auto count = function.blocks.size();
    const auto counts = infer_block_counts(
        count,
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].successors;
        },
        known);
    // Flow subtraction can leave a small positive remainder on a block
    // with no samples of its own. Require enough traffic at the entrance
    // and on both sides of the block to treat that remainder as zero.
    constexpr std::uint64_t precision_denominator = 100000;
    const auto entry_precision = counts[function.entry.value] / precision_denominator;
    const auto is_cold = [&](std::uint32_t id) {
        const auto& sample = function.blocks[id].count;
        if (sample && sample->unprofiled) return false;
        const auto executions = counts[id];
        if (executions == 0) return true;
        const auto& block = function.blocks[id];
        if (executions > entry_precision || (block.count && block.count->observed)) return false;
        const auto supports_zero = [&](machine::BlockId neighbor) {
            return counts[neighbor.value] / precision_denominator >= executions;
        };
        return std::ranges::any_of(block.predecessors, supports_zero) &&
               std::ranges::any_of(block.successors, supports_zero);
    };
    std::vector<bool> cold(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        cold[block] = block != function.entry.value && is_cold(block) &&
            !(policy.stays && policy.stays({block}));
    }
    if (std::ranges::none_of(cold, [](bool part) { return part; })) return cold;
    std::vector<std::vector<std::uint32_t>> successors(count);
    std::vector<sample::BlockCount> samples(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        for (const auto next : function.blocks[block].successors)
            successors[block].push_back(next.value);
        const auto& sample = function.blocks[block].count;
        samples[block] = {counts[block], sample && sample->observed};
        if (sample && !sample->observed)
            samples[block].executions = std::max(counts[block], sample->partition_hint);
    }
    // Keep paths carrying a substantial share of the entry traffic. The
    // hottest block supplies a floor when the entry is poorly sampled, as
    // in a process entered once that performs its work in a loop.
    const auto inferred = sample::conserve_block_counts(function.entry.value, successors, samples);
    const auto entry = std::max(counts[function.entry.value], inferred[function.entry.value]);
    const auto fraction = [](std::uint64_t executions, std::uint64_t denominator) {
        return executions / denominator + (executions % denominator != 0);
    };
    auto warm = std::max({std::uint64_t{1}, fraction(entry, 16),
                          fraction(std::ranges::max(inferred), 32)});
    if (entry > 1) warm = std::min(warm, entry);
    std::vector<std::uint64_t> measured;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (!cold[block] || inferred[block] < warm) continue;
        if (inferred[block] < entry) {
            // At the lower cutoff, require support from samples and inline
            // hints: sharing unknown edges can give an error path false flow.
            if (measured.empty()) {
                auto anchors = samples;
                for (std::size_t id = 0; id < count; ++id) {
                    const auto& sample = function.blocks[id].count;
                    if (!anchors[id].observed) anchors[id].executions = sample ? sample->partition_hint : 0;
                }
                measured = sample::conserve_block_counts(function.entry.value, successors, anchors);
            }
            if (measured[block] < warm) continue;
        }
        cold[block] = false;
    }

    return cold;
}

bool partition_cold_blocks(machine::Function& function, const PartitionPolicy& policy) {
    const auto count = function.blocks.size();
    std::vector<std::optional<std::uint64_t>> known(count);
    bool profiled = false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
        known[block] = function.blocks[block].sampled_executions();
        profiled = profiled || known[block].has_value();
    }
    if (function.entry.value >= count) return false;
    auto cold = profiled ? sampled_cold_blocks(function, policy, known) : hinted_cold_blocks(function, policy);
    if (std::ranges::none_of(cold, [](bool part) { return part; })) return false;
    // Cold blocks connected by edges form regions. One that holds no more
    // instructions than the jumps needed to reach it stays. A conditional
    // branch that reaches the other part itself grows by about as much. For
    // a static hint charge the return jump too. Splitting a short update
    // can otherwise lose the join's useful delay slot.
    std::vector<std::uint32_t> region(count);
    for (std::uint32_t block = 0; block < count; ++block) region[block] = block;
    const auto find = [&](std::uint32_t block) {
        while (region[block] != block) block = region[block] = region[region[block]];
        return block;
    };
    for (std::uint32_t block = 0; block < count; ++block) {
        if (!cold[block]) continue;
        for (const auto successor : function.blocks[block].successors) {
            if (successor.value < count && cold[successor.value]) {
                region[find(successor.value)] = find(block);
            }
        }
    }
    std::vector<std::size_t> size(count);
    std::vector<std::size_t> crossings(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        if (!cold[block]) continue;
        const auto& value = function.blocks[block];
        size[find(block)] += static_cast<std::size_t>(std::ranges::count_if(
            value.instructions, [&](const machine::Instruction& instruction) {
                // A copy that allocation made an identity has no code either.
                const bool coalesced = instruction.kind == machine::InstructionKind::Copy &&
                    instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
                    instruction.defs.front().kind == machine::RegisterKind::Physical &&
                    instruction.uses.front().kind == machine::RegisterKind::Physical &&
                    instruction.defs.front().id == instruction.uses.front().id;
                return !coalesced && instruction.kind != machine::InstructionKind::Unreachable &&
                    !(policy.is_phi && policy.is_phi(instruction)) &&
                    !(policy.emits_nothing && policy.emits_nothing(instruction));
            }));
        const auto entries = static_cast<std::size_t>(std::ranges::count_if(
            value.predecessors, [&](machine::BlockId from) { return from.value < count && !cold[from.value]; }));
        crossings[find(block)] += policy.long_conditional_branches ? entries : std::min<std::size_t>(entries, 1);
        if (!profiled && std::ranges::any_of(value.successors, [&](machine::BlockId to) {
                return to.value < count && !cold[to.value];
            })) {
            ++crossings[find(block)];
        }
    }
    for (std::uint32_t block = 0; block < count; ++block) {
        cold[block] = cold[block] &&
            size[find(block)] > crossings[find(block)] * policy.jump_size;
    }
    // Each part pairs its first halves of relocations with second halves
    // against the same symbol; blocks only leave the cold part, so this
    // settles.
    if (policy.first_half && policy.second_half) {
        struct Half {
            std::uint32_t block{};
            const machine::SymbolOperand* symbol{};
            bool first{};
        };
        std::vector<Half> halves;
        for (const auto id : function.layout) {
            if (id.value >= count) continue;
            for (const auto& value : function.blocks[id.value].instructions) {
                if (const auto* symbol = policy.first_half(value))
                    halves.push_back({id.value, symbol, true});
                if (const auto* symbol = policy.second_half(value))
                    halves.push_back({id.value, symbol, false});
            }
        }
        for (bool changed = !halves.empty(); changed;) {
            changed = false;
            for (const auto& half : halves) {
                if (!half.first) continue;
                const bool in_cold = cold[half.block];
                const bool paired = std::ranges::any_of(halves, [&](const Half& other) {
                    return !other.first && cold[other.block] == in_cold &&
                           *other.symbol == *half.symbol;
                });
                if (paired) continue;
                if (in_cold) {
                    cold[half.block] = false;
                    changed = true;
                    continue;
                }
                const auto partner = std::ranges::find_if(halves, [&](const Half& other) {
                    return !other.first && cold[other.block] && *other.symbol == *half.symbol;
                });
                if (partner != halves.end()) {
                    cold[partner->block] = false;
                    changed = true;
                }
            }
        }
    }
    if (std::ranges::none_of(cold, [](bool part) { return part; })) return false;

    std::vector<machine::BlockId> hot_layout;
    std::vector<machine::BlockId> cold_layout;
    for (const auto id : function.layout) {
        (cold[id.value] ? cold_layout : hot_layout).push_back(id);
    }
    for (auto& block : function.blocks) block.cold = cold[block.id.value];

    // Puts a block that jumps to `to` on the edge from `from`, in the cold
    // part or the hot one.
    const auto split_edge = [&](machine::BlockId from, machine::BlockId to, bool part) {
        const machine::BlockId id{static_cast<std::uint32_t>(function.blocks.size())};
        auto& source = function.blocks[from.value];
        auto& terminator = source.instructions.back();
        machine::Block block;
        block.id = id;
        block.location = terminator.location;
        block.predecessors = {from};
        block.successors = {to};
        block.count = sample::BlockCount{};
        block.cold = part;
        block.reachable = true;
        machine::Instruction jump;
        jump.kind = machine::InstructionKind::Branch;
        jump.location = terminator.location;
        jump.inline_site = terminator.inline_site;
        jump.operands = {machine::BlockOperand{to}};
        block.instructions.push_back(std::move(jump));
        // Physical copies that already stand on the edge move along.
        if (const auto copies = std::ranges::find(source.edge_programs, to, &machine::EdgeProgram::target);
            copies != source.edge_programs.end()) {
            block.edge_programs.push_back(std::move(*copies));
            source.edge_programs.erase(copies);
        }
        for (auto& operand : terminator.operands) {
            auto* target = std::get_if<machine::BlockOperand>(&operand);
            if (target && target->target == to) target->target = id;
        }
        std::ranges::replace(source.successors, to, id);
        auto& destination = function.blocks[to.value];
        std::ranges::replace(destination.predecessors, from, id);
        for (auto& value : destination.instructions) {
            if (!policy.is_phi || !policy.is_phi(value)) continue;
            for (auto& operand : value.operands) {
                auto* incoming = std::get_if<machine::BlockOperand>(&operand);
                if (incoming && incoming->target == from) incoming->target = id;
            }
        }
        auto& layout = part ? cold_layout : hot_layout;
        auto position = layout.end();
        // If the conditional has no fallthrough, put its cross-part jump
        // there. This saves a second transfer and its delay slot on MIPS.
        if (policy.jump_size > 1 && part == cold[from.value] &&
            terminator.kind == machine::InstructionKind::ConditionalBranch) {
            const auto predecessor = std::ranges::find(layout, from);
            if (predecessor != layout.end()) {
                const auto next = predecessor + 1;
                if (next != layout.end() &&
                    std::ranges::find(source.successors, *next) == source.successors.end()) {
                    position = next;
                }
            }
        }
        layout.insert(position, id);
        function.blocks.push_back(std::move(block));
        return id;
    };
    // Conditional branches of one part into a block without PHIs of the
    // other share its jump.
    std::unordered_map<std::uint32_t, machine::BlockId> shared[2];
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].instructions.empty()) continue;
        const auto kind = function.blocks[block].instructions.back().kind;
        if (kind != machine::InstructionKind::Branch &&
            kind != machine::InstructionKind::ConditionalBranch) {
            continue;
        }
        auto targets = function.blocks[block].successors;
        std::ranges::sort(targets, {}, &machine::BlockId::value);
        targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
        for (auto target : targets) {
            if (target.value >= count || cold[target.value] == cold[block]) continue;
            const bool merges = std::ranges::any_of(
                function.blocks[target.value].instructions,
                [&](const machine::Instruction& value) {
                    return policy.is_phi && policy.is_phi(value);
                });
            if (!cold[block] && merges) target = split_edge({block}, target, true);
            if (kind != machine::InstructionKind::ConditionalBranch ||
                policy.long_conditional_branches) {
                continue;
            }
            auto& jumps = shared[cold[block] ? 1 : 0];
            const auto found = merges ? jumps.end() : jumps.find(target.value);
            if (found == jumps.end()) {
                const auto jump = split_edge({block}, target, cold[block]);
                if (!merges) jumps.emplace(target.value, jump);
                continue;
            }
            // Joins the existing jump block's edge.
            auto& source = function.blocks[block];
            for (auto& operand : source.instructions.back().operands) {
                auto* to = std::get_if<machine::BlockOperand>(&operand);
                if (to && to->target == target) to->target = found->second;
            }
            std::ranges::replace(source.successors, target, found->second);
            auto& destination = function.blocks[target.value];
            std::erase(destination.predecessors, machine::BlockId{block});
            function.blocks[found->second.value].predecessors.push_back({block});
        }
    }
    function.layout = std::move(hot_layout);
    function.layout.insert(function.layout.end(), cold_layout.begin(), cold_layout.end());
    return true;
}

} // namespace cross::native
