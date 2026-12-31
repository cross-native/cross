// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/shrink_wrap.hpp"

#include "backend/native/machine_transform.hpp"
#include "common/control_flow.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <ranges>
#include <set>

namespace cross::native {
namespace {

using namespace machine;

bool dense(const Function& function) {
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        if (function.blocks[index].id.value != index) return false;
    }
    return function.entry.value < function.blocks.size();
}

Dominance dominance(const Function& function) {
    return Dominance(
        function.blocks.size(), function.entry.value,
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].successors;
        },
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].predecessors;
        });
}

bool placeable(const Function& function) {
    return dense(function) &&
           function.blocks[function.entry.value].predecessors.empty();
}

// The blocks of a component's region, the head that saves it, the blocks
// that restore it before their terminators, and the estimated runs of
// those saves and restores with the weight of their code.
struct Region {
    std::uint32_t head{};
    std::vector<std::uint32_t> members;
    std::vector<std::uint32_t> exits;
    std::uint64_t cost{};
};

class ComponentPlacer {
public:
    ComponentPlacer(const Function& function, const Dominance& tree,
                    const std::vector<bool>& framed, std::uint32_t frame_head,
                    const std::vector<FrameComponent>& components,
                    const ComponentRules& rules,
                    const std::vector<std::uint64_t>& frequency,
                    std::uint64_t instruction_weight)
        : function_(function), tree_(tree), framed_(framed),
          frame_head_(frame_head), components_(components), rules_(rules),
          frequency_(frequency), instruction_weight_(instruction_weight) {}

    // The regions that cover every block needing the component, or nullopt
    // when they cannot.
    std::optional<std::vector<Region>> place(std::vector<bool> needs = {}) {
        const auto count = function_.blocks.size();
        whole_frame_ = !needs.empty();
        needs.resize(count);
        for (const auto& component : components_) {
            if (rules_.call_clobbers_only) {
                for (const auto& block : function_.blocks) {
                    for (const auto& instruction : block.instructions) {
                        const auto effect = component_touch(function_, instruction, component);
                        if (effect.reads || (effect.changes && instruction.kind != InstructionKind::Call))
                            return std::nullopt;
                    }
                }
            }
            const auto out = component_live_out(function_, component);
            for (std::uint32_t block = 0; block < count; ++block) {
                if (!tree_.reachable(block) || needs[block]) continue;
                const auto& value = function_.blocks[block];
                needs[block] = out[block] ||
                    component_live_before(function_, value, component, out[block], 0) ||
                    std::ranges::any_of(value.instructions, [&](const auto& instruction) {
                        if (own_component_transfer(instruction, component)) return false;
                        const auto effect = component_touch(function_, instruction, component);
                        return effect.reads || effect.changes;
                    });
            }
        }
        if (std::ranges::none_of(needs, [](bool needed) { return needed; }))
            return std::nullopt;
        // A PHI's copies run at the end of its block's predecessors.
        std::vector<bool> touching_phi(count);
        for (std::uint32_t block = 0; block < count; ++block) {
            touching_phi[block] = phi_touches(block);
            if (!touching_phi[block]) continue;
            for (const auto predecessor : function_.blocks[block].predecessors) {
                if (predecessor.value < count && tree_.reachable(predecessor.value)) {
                    needs[predecessor.value] = true;
                }
            }
        }
        // Blocks joined by an edge share a region.
        std::vector<std::uint32_t> parent(count);
        for (std::uint32_t block = 0; block < count; ++block) parent[block] = block;
        const auto find = [&](std::uint32_t block) {
            while (parent[block] != block) block = parent[block] = parent[parent[block]];
            return block;
        };
        for (std::uint32_t block = 0; block < count; ++block) {
            if (!needs[block]) continue;
            for (const auto successor : function_.blocks[block].successors) {
                if (successor.value < count && needs[successor.value]) {
                    parent[find(block)] = find(successor.value);
                }
            }
        }
        std::vector<std::vector<std::uint32_t>> groups;
        std::vector<std::optional<std::size_t>> group_of(count);
        for (std::uint32_t block = 0; block < count; ++block) {
            if (!needs[block]) continue;
            const auto root = find(block);
            if (!group_of[root]) {
                group_of[root] = groups.size();
                groups.emplace_back();
            }
            groups[*group_of[root]].push_back(block);
        }
        facts_.resize(count);
        for (std::uint32_t block = 0; block < count; ++block) {
            if (!tree_.reachable(block)) continue;
            const auto& value = function_.blocks[block];
            auto& facts = facts_[block];
            for (const auto pred : value.predecessors) {
                if (!tree_.reachable(pred.value)) continue;
                ++facts.predecessors;
                facts.back_edge |= tree_.dominates(block, pred.value);
                // Count each entry from the predecessor lists in both
                // directions. A branch can list the same target twice.
                facts_[pred.value].entered.push_back(block);
            }
            facts.restorable = restorable(block, touching_phi);
            facts.forbidden =
                (value.successors.empty() && !value.instructions.empty() &&
                 value.instructions.back().kind == InstructionKind::Return &&
                 !facts.restorable) ||
                std::any_of(value.instructions.begin(), value.instructions.end(),
                            [&](const Instruction& instruction) {
                                return instruction.kind == InstructionKind::Call &&
                                    (instruction.must_tail ||
                                     (rules_.is_tail && rules_.is_tail(instruction)));
                            });
        }
        scratch_.resize(count);
        if (groups.size() > 1) compute_cost_bounds();

        std::vector<Region> regions;
        for (const auto& group : groups) {
            auto region = region_for(group);
            if (!region) return std::nullopt;
            regions.push_back(std::move(*region));
        }
        if (regions.size() == 1) return regions;

        // The first two owners of any block give its earliest overlapping pair.
        // Keep the original group indices so merges preserve the pair order.
        using Pair = std::pair<std::size_t, std::size_t>;
        std::vector<std::set<std::size_t>> owners(count);
        std::multiset<Pair> overlaps;
        const auto first_pair = [](const auto& indices) -> Pair {
            return {*indices.begin(), *std::next(indices.begin())};
        };
        const auto update = [&](std::size_t index, bool insert) {
            for (const auto block : regions[index].members) {
                auto& indices = owners[block];
                if (indices.size() >= 2) overlaps.erase(overlaps.find(first_pair(indices)));
                if (insert) indices.insert(index);
                else indices.erase(index);
                if (indices.size() >= 2) overlaps.insert(first_pair(indices));
            }
        };
        for (std::size_t index = 0; index < regions.size(); ++index) update(index, true);
        while (!overlaps.empty()) {
            const auto [left, right] = *overlaps.begin();
            groups[left].insert(groups[left].end(), groups[right].begin(), groups[right].end());
            auto region = region_for(groups[left]);
            if (!region) return std::nullopt;
            update(left, false);
            update(right, false);
            regions[right].members.clear();
            regions[left] = std::move(*region);
            update(left, true);
        }
        std::erase_if(regions, [](const Region& region) { return region.members.empty(); });
        return regions;
    }

private:
    // Whether the component may be restored before `block`'s terminator,
    // which, like the PHI copies after it, leaves the component alone.
    bool restorable(std::uint32_t block, const std::vector<bool>& touching_phi) const {
        const auto& value = function_.blocks[block];
        if (value.instructions.empty()) return false;
        const auto& terminator = value.instructions.back();
        // A stack adjustment can change flags. Edge programs and
        // conditional branches must still see the original state.
        if (whole_frame_ && (terminator.kind == InstructionKind::ConditionalBranch ||
                             !value.edge_programs.empty())) return false;
        if (terminator.kind != InstructionKind::Return &&
            terminator.kind != InstructionKind::Branch &&
            terminator.kind != InstructionKind::ConditionalBranch) {
            return false;
        }
        return !touches(terminator) &&
            std::none_of(value.successors.begin(), value.successors.end(),
                         [&](BlockId successor) { return touching_phi[successor.value]; });
    }

    // Whether a PHI of `block` reads or writes what the component keeps.
    bool phi_touches(std::uint32_t block) const {
        const auto& instructions = function_.blocks[block].instructions;
        return std::any_of(instructions.begin(), instructions.end(),
                           [&](const Instruction& instruction) {
                               return rules_.is_phi(instruction) && touches(instruction);
                           });
    }

    bool touches(const Instruction& instruction) const {
        return std::ranges::any_of(components_, [&](const FrameComponent& component) {
            const auto effect = component_touch(function_, instruction, component);
            return effect.reads || effect.changes;
        });
    }

    void compute_cost_bounds() {
        const auto infinity = std::numeric_limits<std::uint64_t>::max();
        const auto count = function_.blocks.size();
        minimum_save_.assign(count, infinity);
        std::vector<std::uint32_t> pending{function_.entry.value};
        while (!pending.empty()) {
            const auto block = pending.back();
            pending.pop_back();
            auto& minimum = minimum_save_[block];
            if (block == frame_head_) minimum = infinity;
            if (framed_[block] && !facts_[block].back_edge) minimum = std::min(minimum, cost(block));
            for (const auto child : tree_.children(block)) {
                minimum_save_[child] = minimum;
                pending.push_back(child);
            }
        }

        // A flow into a block must cross the region's restores before
        // reaching a return or a block the region cannot contain. Cap a
        // restorable block's flow by the price of its restore. Any feasible
        // flow gives a lower bound, so use only forward edges in reverse
        // postorder and route once in each direction.
        std::vector<std::uint32_t> order;
        std::vector<std::size_t> position(count, count);
        std::vector<std::pair<std::uint32_t, std::size_t>> walk{{frame_head_, 0}};
        position[frame_head_] = 0;
        while (!walk.empty()) {
            auto& [block, next] = walk.back();
            const auto& succs = function_.blocks[block].successors;
            if (next == succs.size()) {
                order.push_back(block);
                walk.pop_back();
            } else {
                const auto succ = succs[next++].value;
                if (position[succ] != count) continue;
                position[succ] = 0;
                walk.emplace_back(succ, 0);
            }
        }
        std::reverse(order.begin(), order.end());
        for (std::size_t at = 0; at < order.size(); ++at) position[order[at]] = at;

        struct Edge {
            std::uint32_t block;
            std::uint64_t flow{};
        };
        std::vector<std::vector<Edge>> edges(count);
        std::vector<std::uint64_t> capacity(count);
        std::vector<bool> sink(count);
        for (auto block : order | std::views::reverse) {
            const auto& value = function_.blocks[block];
            sink[block] = facts_[block].forbidden ||
                (value.successors.empty() && !value.instructions.empty() &&
                 value.instructions.back().kind == InstructionKind::Return);
            auto& limit = capacity[block];
            if (sink[block]) {
                limit = facts_[block].forbidden ? infinity : cost(block);
                continue;
            }
            for (const auto succ : value.successors) {
                if (position[succ.value] <= position[block]) continue;
                edges[block].push_back({succ.value});
                limit += std::min(infinity - limit, capacity[succ.value]);
            }
            if (facts_[block].restorable) limit = std::min(limit, cost(block));
        }

        std::vector<std::uint64_t> received(count);
        received[frame_head_] = capacity[frame_head_];
        for (const auto block : order) {
            auto available = received[block];
            for (auto& edge : edges[block]) {
                edge.flow = std::min(available, capacity[edge.block] - received[edge.block]);
                received[edge.block] += edge.flow;
                available -= edge.flow;
            }
        }
        // Some flow can strand at a join whose capacity another path used.
        // Propagate just the flow that made it to a sink back to its sources.
        minimum_restore_.resize(count);
        std::vector<std::uint64_t> delivered(count);
        for (auto block : order | std::views::reverse) {
            auto total = sink[block] ? received[block] : 0;
            for (const auto& edge : edges[block]) {
                const auto kept = std::min(edge.flow, delivered[edge.block]);
                delivered[edge.block] -= kept;
                total += kept;
            }
            minimum_restore_[block] = delivered[block] = total;
        }
    }

    // The cheapest region for the group, preferring the lowest head at a tie.
    std::optional<Region> region_for(const std::vector<std::uint32_t>& group) {
        auto head = group.front();
        for (const auto block : group) {
            while (!tree_.dominates(head, block)) head = *tree_.immediate_dominator(head);
        }

        ++generation_;
        std::vector<std::uint32_t> members, reverse, expand;
        auto common = head;
        std::uint64_t exit_cost = 0;
        std::uint64_t restore_bound = 0;
        std::size_t entries = 0;
        bool forbidden = false;
        const auto contains = [&](std::uint32_t block) { return scratch_[block].member == generation_; };
        const auto add_member = [&](std::uint32_t block) {
            if (contains(block)) return;
            auto& state = scratch_[block];
            state.member = generation_;
            state.index = members.size();
            members.push_back(block);
            if (!minimum_restore_.empty()) restore_bound = std::max(restore_bound, minimum_restore_[block]);
            while (!tree_.dominates(common, block)) common = *tree_.immediate_dominator(common);
            forbidden |= facts_[block].forbidden;

            // Count edges entering from outside and the restores at members
            // that have no successor inside. A new inside successor may also
            // force the rest of its predecessor's successors into the region.
            const auto& value = function_.blocks[block];
            for (const auto pred : value.predecessors) {
                const auto previous = pred.value;
                if (!tree_.reachable(previous)) continue;
                if (!contains(previous)) ++entries;
                if (scratch_[previous].stays == generation_) continue;
                scratch_[previous].stays = generation_;
                if (previous != block && contains(previous) && facts_[previous].restorable) {
                    exit_cost -= cost(previous);
                    expand.push_back(previous);
                }
            }
            for (const auto successor : facts_[block].entered) {
                if (successor != block && contains(successor)) --entries;
            }
            if (state.stays == generation_ || !facts_[block].restorable) expand.push_back(block);
            else exit_cost += cost(block);
        };
        const auto add_to_slice = [&](std::uint32_t block) {
            if (scratch_[block].slice == generation_) return;
            scratch_[block].slice = generation_;
            reverse.push_back(block);
            add_member(block);
        };
        for (const auto block : group) add_to_slice(block);

        std::optional<Region> best;
        std::size_t best_size = 0;
        for (;;) {
            // Every dominated block is reachable from the head along a
            // dominated path. Only the old head can have predecessors that
            // enter its subtree, so resume the reverse slice there as we climb.
            while (!reverse.empty()) {
                const auto block = reverse.back();
                reverse.pop_back();
                for (const auto pred : function_.blocks[block].predecessors) {
                    if (tree_.dominates(head, pred.value)) add_to_slice(pred.value);
                }
            }
            // Successor closure is monotone as the slice grows. Keep forced
            // members even outside the current subtree, and reject this head
            // until it dominates all of them.
            while (!expand.empty()) {
                const auto block = expand.back();
                expand.pop_back();
                for (const auto succ : function_.blocks[block].successors) add_member(succ.value);
            }
            if (forbidden) break;
            const auto& facts = facts_[head];
            const auto total = cost(head) + exit_cost;
            if (framed_[head] && !facts.back_edge && tree_.dominates(head, common) &&
                entries == facts.predecessors && (!best || total < best->cost)) {
                best = Region{head, {}, {}, total};
                best_size = members.size();
            }
            const auto parent = tree_.immediate_dominator(head);
            if (head == frame_head_ || !parent) break;
            if (best && !minimum_save_.empty()) {
                const auto save = minimum_save_[*parent];
                if (save >= best->cost || restore_bound >= best->cost - save) break;
            }
            reverse.push_back(head);
            head = *parent;
        }
        if (!best) return std::nullopt;
        members.resize(best_size);
        std::sort(members.begin(), members.end());
        for (const auto block : members) {
            if (facts_[block].restorable &&
                std::none_of(function_.blocks[block].successors.begin(),
                             function_.blocks[block].successors.end(),
                             [&](BlockId succ) {
                                 return contains(succ.value) && scratch_[succ.value].index < best_size;
                             })) {
                best->exits.push_back(block);
            }
        }
        best->members = std::move(members);
        return best;
    }

    std::uint64_t cost(std::uint32_t block) const {
        return (block < frequency_.size() ? frequency_[block] : 1U) + instruction_weight_;
    }

    struct BlockFacts {
        std::vector<std::uint32_t> entered;
        std::size_t predecessors{};
        bool back_edge{};
        bool restorable{};
        bool forbidden{};
    };
    struct BlockState {
        std::size_t member{}, slice{}, stays{}, index{};
    };
    std::vector<BlockFacts> facts_;
    std::vector<BlockState> scratch_;
    std::size_t generation_{};
    bool whole_frame_{};
    std::vector<std::uint64_t> minimum_save_, minimum_restore_;
    const Function& function_;
    const Dominance& tree_;
    const std::vector<bool>& framed_;
    std::uint32_t frame_head_;
    const std::vector<FrameComponent>& components_;
    const ComponentRules& rules_;
    const std::vector<std::uint64_t>& frequency_;
    std::uint64_t instruction_weight_;
};

} // namespace

bool wrap_components_separately(Function& function,
                                const std::vector<std::uint64_t>& frequency,
                                const ComponentRules& rules) {
    if (!placeable(function) || !function.frame.program ||
        function.frame.elide_incoming_saves) {
        return false;
    }
    const auto count = function.blocks.size();
    const auto tree = dominance(function);
    const auto framed = framed_blocks(function);
    const auto weight = [&](std::uint32_t block) -> std::uint64_t {
        return block < frequency.size() ? frequency[block] : 1U;
    };
    const auto frame_head = function.frame.prologue_block
        ? function.frame.prologue_block->value : function.entry.value;
    // The program saves each component once per frame and restores it at
    // every return the frame reaches, with one instruction each.
    std::uint64_t whole = weight(frame_head) + 2U * rules.instruction_weight;
    for (std::uint32_t block = 0; block < count && !rules.size; ++block) {
        const auto& instructions = function.blocks[block].instructions;
        if (tree.reachable(block) && framed[block] && !instructions.empty() &&
            instructions.back().kind == InstructionKind::Return) {
            whole += weight(block);
        }
    }
    if (rules.size) whole += 1;
    auto& program = *function.frame.program;
    bool changed = false;
    for (auto save_it = program.prologue.begin(); save_it != program.prologue.end();) {
        const auto& save_effect = save_it->frame_effect;
        if (!save_effect || save_effect->operation != FrameOperation::Save ||
            save_effect->update != FrameUpdate::None ||
            save_effect->transfers.empty() ||
            !std::ranges::all_of(save_effect->transfers, [&](const FrameTransfer& piece) {
                return rules.separable({piece.reg.id});
            })) {
            ++save_it;
            continue;
        }
        const auto restore_it = std::ranges::find_if(program.epilogue, [&](const Instruction& item) {
            return item.frame_effect && item.frame_effect->operation == FrameOperation::Restore &&
                item.frame_effect->update == FrameUpdate::None &&
                item.frame_effect->transfers == save_effect->transfers;
        });
        if (restore_it == program.epilogue.end()) {
            ++save_it;
            continue;
        }
        auto save = *save_it;
        auto restore = *restore_it;
        if (rules.prepare_transfer &&
            (!rules.prepare_transfer(save) || !rules.prepare_transfer(restore))) {
            ++save_it;
            continue;
        }
        std::vector<FrameComponent> components;
        for (const auto& piece : save_effect->transfers) {
            const auto& reg = piece.reg;
            const std::uint16_t kept = rules.kept_bits ? rules.kept_bits({reg.id}) : 0;
            components.push_back({reg, kept != 0 && kept < reg.mode.bits ? kept : reg.mode.bits,
                                  rules.covers({reg.id})});
        }
        ComponentPlacer placer(function, tree, framed, frame_head, components,
                               rules, frequency, rules.instruction_weight);
        const auto regions = placer.place();
        if (!regions) {
            ++save_it;
            continue;
        }
        std::uint64_t cost = 0;
        for (const auto& region : *regions) cost += region.cost;
        if (cost >= whole) {
            ++save_it;
            continue;
        }
        save_it = program.prologue.erase(save_it);
        program.epilogue.erase(restore_it);
        for (const auto& region : *regions) {
            auto& instructions = function.blocks[region.head].instructions;
            auto position = instructions.begin();
            while (position != instructions.end() && rules.is_phi(*position)) ++position;
            auto placed = save;
            if (position != instructions.end()) {
                placed.location = position->location;
                placed.inline_site = position->inline_site;
            }
            instructions.insert(position, std::move(placed));
        }
        for (const auto& region : *regions) {
            for (const auto block : region.exits) {
                auto& instructions = function.blocks[block].instructions;
                auto placed = restore;
                placed.location = instructions.back().location;
                placed.inline_site = instructions.back().inline_site;
                instructions.insert(instructions.end() - 1, std::move(placed));
            }
        }
        auto& wrapped = function.frame.components;
        wrapped.insert(wrapped.end(), std::make_move_iterator(components.begin()),
                       std::make_move_iterator(components.end()));
        changed = true;
    }
    return changed;
}

bool wrap_components_separately(Function& function, bool size, ComponentRules rules) {
    constexpr std::uint64_t run = 1024;
    const auto frequency = size
        ? std::vector<std::uint64_t>(function.blocks.size(), 1U)
        : estimated_block_frequencies(function, run);
    rules.size = size;
    rules.instruction_weight = size ? 0 : run / 4U;
    return wrap_components_separately(function, frequency, rules);
}

bool wrap_frame_regions(Function& function, std::vector<bool> needs,
                        bool size, const ComponentRules& rules) {
    auto& frame = function.frame;
    if (!placeable(function) || !frame.program || frame.program->prologue.empty() ||
        frame.program->epilogue.empty() || frame.dynamic_stack || frame.elide_incoming_saves ||
        frame.program->entry_alignment < frame.program->body_alignment ||
        needs[function.entry.value]) return false;

    // A local address can escape its defining block. Unlike a call
    // split, a spill without a register home can also outlive the region.
    for (const auto& slot : function.stack_slots) {
        if (slot.elided) continue;
        if (slot.kind == StackSlotKind::Local ||
            (slot.kind == StackSlotKind::Spill &&
             (!slot.spill_for || !storage_register(function, slot.spill_for->value)))) return false;
    }
    // So can the address of the outgoing arguments.
    const auto& sp = frame.program->stack_pointer;
    for (const auto& block : function.blocks)
        for (const auto& op : block.instructions)
            if (op.kind != InstructionKind::Call && !op.frame_effect && !op.may_load && !op.defs.empty() &&
                std::ranges::any_of(op.uses, [&](const Register& reg) { return reg.kind == sp.kind && reg.id == sp.id; }))
                return false;

    const auto count = function.blocks.size();
    const auto tree = dominance(function);
    const auto framed = framed_blocks(function);
    const auto head = frame.prologue_block.value_or(function.entry).value;
    const auto& program = *frame.program;
    // Include live-through blocks. Restoring in a gap between two
    // uses would replace a local value with the caller's register.
    std::vector<FrameComponent> saved;
    for (const auto& save : program.prologue) {
        if (!save.frame_effect) continue;
        for (const auto& piece : save.frame_effect->transfers) {
            const PhysicalRegisterId id{piece.reg.id};
            if (!rules.separable(id)) continue;
            const auto kept = rules.kept_bits ? rules.kept_bits(id) : 0;
            saved.push_back({piece.reg, static_cast<std::uint16_t>(kept ? kept : piece.reg.mode.bits),
                             rules.covers(id)});
        }
    }
    if (!frame.components.empty()) {
        const auto nested = component_entry_states(function);
        for (std::size_t i = 0; i < count; ++i) if (!nested[i].empty()) needs[i] = true;
    }
    for (std::uint32_t i = 0; i < count; ++i) if (!tree.reachable(i)) needs[i] = false;

    constexpr std::uint64_t run = 1024;
    const auto frequency = frame_frequencies(function, run).runs;
    const auto weight = size ? 0U : run / 16;
    ComponentPlacer placer(function, tree, framed, head, saved, rules, frequency, weight);
    const auto regions = placer.place(std::move(needs));
    if (!regions) return false;

    // At size goals assume one shared return epilogue. Do not trade
    // it for multiple copies or add an extra setup.
    std::uint64_t whole = frequency[head] + 2 * weight;
    for (const auto& block : function.blocks) {
        if (tree.reachable(block.id.value) && framed[block.id.value] && !block.instructions.empty() &&
            block.instructions.back().kind == InstructionKind::Return)
            whole += frequency[block.id.value];
    }
    std::uint64_t cost = 0;
    std::vector<BlockId> starts, ends;
    std::size_t exits = 0;
    for (const auto& region : *regions) {
        if (region.head == head) return false;
        starts.push_back({region.head});
        cost += region.cost;
        exits += region.exits.size();
        for (auto exit : region.exits) {
            if (function.blocks[exit].instructions.back().kind != InstructionKind::Return)
                ends.push_back({exit});
        }
    }
    if (cost >= whole || (size && (exits > 1 || starts.size() > 1)) ||
        (starts.size() == 1 && ends.empty())) return false;
    frame.prologue_block = starts.front();
    frame.other_prologues.assign(starts.begin() + 1, starts.end());
    frame.early_epilogues = std::move(ends);
    return true;
}

} // namespace cross::native
