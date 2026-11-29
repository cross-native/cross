// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/shrink_wrap.hpp"

#include "common/control_flow.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <set>
#include <string>
#include <unordered_set>

namespace cross::machine {
namespace {

bool dense(const Function& function) {
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        if (function.blocks[index].id.value != index) return false;
    }
    return function.entry.value < function.blocks.size();
}

std::size_t block_capacity(const Function& function) {
    std::size_t result = 0;
    for (const auto& block : function.blocks) {
        result = std::max<std::size_t>(result, block.id.value + 1U);
    }
    return result;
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

std::vector<bool> reachable_from(const Function& function,
                                 std::uint32_t start) {
    std::vector<bool> seen(function.blocks.size());
    std::vector<std::uint32_t> pending{start};
    seen[start] = true;
    while (!pending.empty()) {
        const auto block = pending.back();
        pending.pop_back();
        for (const auto successor : function.blocks[block].successors) {
            if (successor.value < seen.size() && !seen[successor.value]) {
                seen[successor.value] = true;
                pending.push_back(successor.value);
            }
        }
    }
    return seen;
}

// A block dominates everything reachable from it and lies on no cycle exactly
// when its dominance frontier is empty: a frontier block is either reachable
// without passing it or the block itself, reached again. Marks the blocks
// with a nonempty frontier (Cooper, Harvey, and Kennedy's frontier walk).
std::vector<bool> frontier_blocks(const Function& function,
                                  const Dominance& tree) {
    std::vector<bool> result(function.blocks.size());
    for (const auto& block : function.blocks) {
        const auto idom = tree.immediate_dominator(block.id.value);
        if (!idom || block.predecessors.size() < 2) continue;
        for (const auto predecessor : block.predecessors) {
            if (!tree.reachable(predecessor.value)) continue;
            for (auto runner = predecessor.value; runner != *idom;
                 runner = *tree.immediate_dominator(runner)) {
                result[runner] = true;
            }
        }
    }
    return result;
}

// Requires dense blocks and an entry without predecessors.
bool valid_at(const Function& function, const Dominance& tree,
              const std::vector<bool>& frontier, std::uint32_t block) {
    return block != function.entry.value && tree.reachable(block) &&
           !frontier[block];
}

bool placeable(const Function& function) {
    return dense(function) &&
           function.blocks[function.entry.value].predecessors.empty();
}

bool names(const Register& reg, std::uint32_t virtual_id) {
    return reg.kind == RegisterKind::Virtual && reg.id == virtual_id;
}

} // namespace

std::vector<bool> frame_blocks(const Function& function,
                               const InstructionPredicate& is_phi) {
    std::vector<bool> result(block_capacity(function));
    std::unordered_set<std::uint32_t> framed;
    for (const auto physical : function.callee_saved_registers) {
        framed.insert(physical.value);
    }
    if (function.frame.program) {
        for (const auto& instruction : function.frame.program->prologue) {
            for (const auto& definition : instruction.defs) {
                framed.insert(definition.id);
            }
            if (instruction.frame_effect) {
                for (const auto& transfer :
                     instruction.frame_effect->transfers) {
                    framed.insert(transfer.reg.id);
                }
            }
        }
    }
    const auto in_frame = [&](const Register& reg) {
        if (reg.kind == RegisterKind::Physical) return framed.contains(reg.id);
        if (reg.id >= function.virtual_register_assignments.size()) {
            return true;
        }
        if (const auto& color = function.virtual_register_assignments[reg.id]) {
            return framed.contains(color->value);
        }
        return !rematerialized(function, reg.id);
    };
    const auto any_in_frame = [&](const std::vector<Register>& registers) {
        return std::any_of(registers.begin(), registers.end(), in_frame);
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (is_phi(instruction)) {
                const bool target = any_in_frame(instruction.defs);
                for (std::size_t index = 0;
                     index + 1 < instruction.operands.size(); index += 2) {
                    const auto* predecessor =
                        std::get_if<BlockOperand>(&instruction.operands[index]);
                    const auto* incoming = std::get_if<RegisterOperand>(
                        &instruction.operands[index + 1]);
                    if (predecessor &&
                        predecessor->target.value < result.size() &&
                        (target || !incoming || in_frame(incoming->value))) {
                        result[predecessor->target.value] = true;
                    }
                }
                continue;
            }
            const bool needs =
                instruction.kind == InstructionKind::Call ||
                any_in_frame(instruction.defs) ||
                any_in_frame(instruction.uses) ||
                any_in_frame(instruction.clobbers) ||
                any_in_frame(instruction.live_across_call) ||
                std::any_of(instruction.operands.begin(),
                            instruction.operands.end(),
                            [&](const Operand& operand) {
                                if (std::holds_alternative<StackSlotOperand>(
                                        operand)) {
                                    return true;
                                }
                                const auto* reg =
                                    std::get_if<RegisterOperand>(&operand);
                                return reg && in_frame(reg->value);
                            });
            if (needs) result[block.id.value] = true;
        }
    }
    return result;
}

bool valid_prologue_block(const Function& function, BlockId block) {
    if (!placeable(function) || block.value >= function.blocks.size()) {
        return false;
    }
    const auto tree = dominance(function);
    return valid_at(function, tree, frontier_blocks(function, tree),
                    block.value);
}

std::optional<BlockId> place_prologue(const Function& function,
                                      const std::vector<bool>& needs_frame) {
    if (!placeable(function)) return std::nullopt;
    const auto entry = function.entry.value;
    const auto tree = dominance(function);
    std::optional<std::uint32_t> block;
    for (std::uint32_t candidate = 0; candidate < function.blocks.size();
         ++candidate) {
        if (candidate >= needs_frame.size() || !needs_frame[candidate] ||
            !tree.reachable(candidate)) {
            continue;
        }
        if (!block) {
            block = candidate;
            continue;
        }
        while (!tree.dominates(*block, candidate)) {
            block = *tree.immediate_dominator(*block);
        }
    }
    if (!block) return std::nullopt;
    const auto frontier = frontier_blocks(function, tree);
    while (*block != entry && !valid_at(function, tree, frontier, *block)) {
        block = *tree.immediate_dominator(*block);
    }
    if (*block == entry) return std::nullopt;
    // Profitable only when some return runs without the prologue.
    const auto region = reachable_from(function, *block);
    for (std::uint32_t other = 0; other < region.size(); ++other) {
        const auto& instructions = function.blocks[other].instructions;
        if (!region[other] && tree.reachable(other) && !instructions.empty() &&
            instructions.back().kind == InstructionKind::Return) {
            return BlockId{*block};
        }
    }
    return std::nullopt;
}

std::vector<bool> framed_blocks(const Function& function) {
    std::vector<bool> result(block_capacity(function), true);
    if (!function.frame.prologue_block || !placeable(function) ||
        function.frame.prologue_block->value >= function.blocks.size()) {
        return result;
    }
    const auto from_entry = reachable_from(function, function.entry.value);
    const auto region =
        reachable_from(function, function.frame.prologue_block->value);
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        result[index] = region[index] || !from_entry[index];
    }
    return result;
}

namespace {

// The physical register a reference names, directly or through its
// assignment or home register.
std::optional<std::uint32_t> storage(const Function& function,
                                     const Register& reg) {
    if (reg.kind == RegisterKind::Physical) return reg.id;
    if (reg.kind == RegisterKind::Virtual) {
        if (const auto color = storage_register(function, reg.id)) return color->value;
    }
    return std::nullopt;
}

// Whether a reference of `bits` to `physical` reaches what the component
// keeps.
bool covers(const FrameComponent& component,
            std::optional<std::uint32_t> physical, unsigned bits) {
    return physical &&
        std::any_of(component.covers.begin(), component.covers.end(),
                    [&](const Register& cover) {
                        return cover.id == *physical && bits >= cover.mode.bits;
                    });
}

// The save or restore of `component` alone.
bool transfers(const Instruction& instruction, const FrameComponent& component,
               FrameOperation operation) {
    return instruction.frame_effect &&
        instruction.frame_effect->operation == operation &&
        instruction.frame_effect->transfers.size() == 1 &&
        instruction.frame_effect->transfers.front().reg == component.saved;
}

// How an instruction other than the component's own saves and restores
// touches its registers: reads one, writes one (a definition or a
// clobber), or changes one, a write or a call's preserved view narrower
// than what the function keeps.
struct Touch {
    bool reads{};
    bool writes{};
    bool changes{};
};

Touch touch(const Function& function, const Instruction& instruction,
            const FrameComponent& component) {
    Touch result;
    const auto names = [&](const Register& reg) {
        return covers(component, storage(function, reg), reg.mode.bits);
    };
    for (const auto& use : instruction.uses) result.reads = result.reads || names(use);
    // A value that lives across a call stays in its register up to the call
    // and from it on, or is stored and reloaded around it.
    for (const auto& live : instruction.live_across_call) {
        result.reads = result.reads || names(live);
    }
    for (const auto& operand : instruction.operands) {
        if (const auto* reg = std::get_if<RegisterOperand>(&operand)) {
            result.reads = result.reads || names(reg->value);
        }
    }
    for (const auto& definition : instruction.defs) {
        result.writes = result.writes || names(definition);
    }
    for (const auto& clobber : instruction.clobbers) {
        result.writes = result.writes || names(clobber);
    }
    result.changes = result.writes;
    for (const auto& view : instruction.call_preserved_views) {
        if (names(view) && view.mode.bits < component.kept_bits) {
            result.changes = true;
        }
    }
    return result;
}

bool own_transfer(const Instruction& instruction,
                  const FrameComponent& component) {
    return transfers(instruction, component, FrameOperation::Save) ||
        transfers(instruction, component, FrameOperation::Restore);
}

// Whether a value lives in the component's registers before instruction
// `stop` of `block`, given whether one lives there after the block.
bool live_before(const Function& function, const Block& block,
                 const FrameComponent& component, bool live, std::size_t stop) {
    for (auto index = block.instructions.size(); index-- > stop;) {
        const auto& instruction = block.instructions[index];
        if (own_transfer(instruction, component)) continue;
        const auto effect = touch(function, instruction, component);
        if (effect.writes) live = false;
        if (effect.reads) live = true;
    }
    return live;
}

// Whether a value lives in the component's registers at the end of each
// block, by position. A PHI reads and writes at the head of its block.
std::vector<bool> live_out(const Function& function,
                           const FrameComponent& component) {
    const auto count = function.blocks.size();
    std::vector<bool> in(count), out(count);
    for (bool changed = true; changed;) {
        changed = false;
        for (auto block = count; block-- > 0;) {
            bool after = false;
            for (const auto successor : function.blocks[block].successors) {
                after = after || (successor.value < count && in[successor.value]);
            }
            const bool before =
                live_before(function, function.blocks[block], component, after, 0);
            if (after != out[block] || before != in[block]) {
                out[block] = after;
                in[block] = before;
                changed = true;
            }
        }
    }
    return out;
}

// Reachable blocks in reverse postorder.
std::vector<std::uint32_t> reverse_postorder(const Function& function) {
    std::vector<std::uint32_t> order;
    std::vector<bool> seen(function.blocks.size());
    std::vector<std::pair<std::uint32_t, std::size_t>> stack{
        {function.entry.value, 0}};
    seen[function.entry.value] = true;
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = function.blocks[block].successors;
        if (next < successors.size()) {
            const auto successor = successors[next++].value;
            if (successor < seen.size() && !seen[successor]) {
                seen[successor] = true;
                stack.push_back({successor, 0});
            }
            continue;
        }
        order.push_back(block);
        stack.pop_back();
    }
    std::reverse(order.begin(), order.end());
    return order;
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
                    const FrameComponent& component,
                    const InstructionPredicate& is_phi,
                    const std::vector<std::uint64_t>& frequency,
                    std::uint64_t instruction_weight)
        : function_(function), tree_(tree), framed_(framed),
          frame_head_(frame_head), component_(component), is_phi_(is_phi),
          frequency_(frequency), instruction_weight_(instruction_weight) {}

    // The regions that cover every block needing the component, or nullopt
    // when they cannot.
    std::optional<std::vector<Region>> place() {
        const auto count = function_.blocks.size();
        const auto out = live_out(function_, component_);
        std::vector<bool> needs(count);
        bool any = false;
        for (std::uint32_t block = 0; block < count; ++block) {
            if (!tree_.reachable(block)) continue;
            const auto& value = function_.blocks[block];
            needs[block] = out[block] ||
                live_before(function_, value, component_, out[block], 0);
            for (const auto& instruction : value.instructions) {
                if (own_transfer(instruction, component_)) continue;
                const auto effect = touch(function_, instruction, component_);
                needs[block] = needs[block] || effect.reads || effect.changes;
            }
            any = any || needs[block];
        }
        if (!any) return std::nullopt;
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
                            [](const Instruction& instruction) {
                                return instruction.kind == InstructionKind::Call &&
                                    instruction.must_tail;
                            });
        }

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
        if (terminator.kind != InstructionKind::Return &&
            terminator.kind != InstructionKind::Branch &&
            terminator.kind != InstructionKind::ConditionalBranch) {
            return false;
        }
        const auto effect = touch(function_, terminator, component_);
        return !effect.reads && !effect.changes &&
            std::none_of(value.successors.begin(), value.successors.end(),
                         [&](BlockId successor) { return touching_phi[successor.value]; });
    }

    // Whether a PHI of `block` reads or writes what the component keeps.
    bool phi_touches(std::uint32_t block) const {
        const auto& instructions = function_.blocks[block].instructions;
        return std::any_of(instructions.begin(), instructions.end(),
                           [&](const Instruction& instruction) {
                               if (!is_phi_(instruction)) return false;
                               const auto effect = touch(function_, instruction, component_);
                               return effect.reads || effect.changes;
                           });
    }

    // The cheapest region for the group, preferring the lowest head at a tie.
    std::optional<Region> region_for(const std::vector<std::uint32_t>& group) const {
        auto head = group.front();
        for (const auto block : group) {
            while (!tree_.dominates(head, block)) head = *tree_.immediate_dominator(head);
        }

        const auto count = function_.blocks.size();
        std::vector<bool> in_slice(count), stays(count);
        std::vector<std::size_t> member_at(count, count);
        std::vector<std::uint32_t> members, reverse, expand;
        auto common = head;
        std::uint64_t exit_cost = 0;
        std::size_t entries = 0;
        bool forbidden = false;
        const auto contains = [&](std::uint32_t block) { return member_at[block] != count; };
        const auto add_member = [&](std::uint32_t block) {
            if (contains(block)) return;
            member_at[block] = members.size();
            members.push_back(block);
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
                if (stays[previous]) continue;
                stays[previous] = true;
                if (previous != block && contains(previous) && facts_[previous].restorable) {
                    exit_cost -= cost(previous);
                    expand.push_back(previous);
                }
            }
            for (const auto successor : facts_[block].entered) {
                if (successor != block && contains(successor)) --entries;
            }
            if (stays[block] || !facts_[block].restorable) expand.push_back(block);
            else exit_cost += cost(block);
        };
        const auto add_to_slice = [&](std::uint32_t block) {
            if (in_slice[block]) return;
            in_slice[block] = true;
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
                             [&](BlockId succ) { return member_at[succ.value] < best_size; })) {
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
    std::vector<BlockFacts> facts_;
    const Function& function_;
    const Dominance& tree_;
    const std::vector<bool>& framed_;
    std::uint32_t frame_head_;
    const FrameComponent& component_;
    const InstructionPredicate& is_phi_;
    const std::vector<std::uint64_t>& frequency_;
    std::uint64_t instruction_weight_;
};

bool has_transfer(const std::vector<Instruction>& program, const Register& reg,
                  FrameOperation operation) {
    return std::any_of(program.begin(), program.end(), [&](const Instruction& item) {
        return item.frame_effect && item.frame_effect->operation == operation &&
            std::any_of(item.frame_effect->transfers.begin(),
                        item.frame_effect->transfers.end(),
                        [&](const FrameTransfer& transfer) { return transfer.reg == reg; });
    });
}

// The program's transfer of `reg` in `operation`, removed from the program
// and returned alone; the instruction goes when nothing else remains.
std::optional<Instruction> take_transfer(std::vector<Instruction>& program,
                                         const Register& reg,
                                         FrameOperation operation) {
    for (auto item = program.begin(); item != program.end(); ++item) {
        if (!item->frame_effect || item->frame_effect->operation != operation) continue;
        auto& transfers = item->frame_effect->transfers;
        const auto found = std::find_if(transfers.begin(), transfers.end(),
            [&](const FrameTransfer& transfer) { return transfer.reg == reg; });
        if (found == transfers.end()) continue;
        auto effect = *item->frame_effect;
        effect.transfers = {*found};
        auto single = frame_instruction(item->opcode, std::move(effect), item->location);
        transfers.erase(found);
        if (transfers.empty()) {
            program.erase(item);
        } else {
            *item = frame_instruction(item->opcode, *item->frame_effect, item->location);
        }
        return single;
    }
    return std::nullopt;
}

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
    std::vector<Register> candidates;
    for (const auto& instruction : function.frame.program->prologue) {
        if (!instruction.frame_effect ||
            instruction.frame_effect->operation != FrameOperation::Save) {
            continue;
        }
        for (const auto& transfer : instruction.frame_effect->transfers) {
            if (rules.separable({transfer.reg.id}) &&
                has_transfer(function.frame.program->epilogue, transfer.reg,
                             FrameOperation::Restore)) {
                candidates.push_back(transfer.reg);
            }
        }
    }
    bool changed = false;
    for (const auto& reg : candidates) {
        const std::uint16_t kept = rules.kept_bits ? rules.kept_bits({reg.id}) : 0;
        FrameComponent component{
            reg, kept != 0 && kept < reg.mode.bits ? kept : reg.mode.bits,
            rules.covers({reg.id})};
        ComponentPlacer placer(function, tree, framed, frame_head, component,
                               rules.is_phi, frequency, rules.instruction_weight);
        const auto regions = placer.place();
        if (!regions) continue;
        std::uint64_t cost = 0;
        for (const auto& region : *regions) cost += region.cost;
        if (cost >= whole) continue;
        auto& program = *function.frame.program;
        const auto save = take_transfer(program.prologue, reg, FrameOperation::Save);
        const auto restore = take_transfer(program.epilogue, reg, FrameOperation::Restore);
        for (const auto& region : *regions) {
            auto& instructions = function.blocks[region.head].instructions;
            auto position = instructions.begin();
            while (position != instructions.end() && rules.is_phi(*position)) ++position;
            auto placed = *save;
            if (position != instructions.end()) {
                placed.location = position->location;
                placed.inline_site = position->inline_site;
            }
            instructions.insert(position, std::move(placed));
        }
        for (const auto& region : *regions) {
            for (const auto block : region.exits) {
                auto& instructions = function.blocks[block].instructions;
                auto placed = *restore;
                placed.location = instructions.back().location;
                placed.inline_site = instructions.back().inline_site;
                instructions.insert(instructions.end() - 1, std::move(placed));
            }
        }
        function.frame.components.push_back(std::move(component));
        changed = true;
    }
    return changed;
}

std::vector<std::vector<std::size_t>> component_entry_states(
    const Function& function) {
    std::vector<std::vector<std::size_t>> result(block_capacity(function));
    const auto& components = function.frame.components;
    if (components.empty() || !placeable(function)) return result;
    std::vector<std::optional<std::vector<bool>>> state(function.blocks.size());
    state[function.entry.value] = std::vector<bool>(components.size());
    for (const auto block : reverse_postorder(function)) {
        if (!state[block]) continue;
        auto saved = *state[block];
        for (std::size_t index = 0; index < components.size(); ++index) {
            if (saved[index]) result[block].push_back(index);
        }
        for (const auto& instruction : function.blocks[block].instructions) {
            for (std::size_t index = 0; index < components.size(); ++index) {
                if (transfers(instruction, components[index], FrameOperation::Save)) {
                    saved[index] = true;
                } else if (transfers(instruction, components[index],
                                     FrameOperation::Restore)) {
                    saved[index] = false;
                }
            }
        }
        for (const auto successor : function.blocks[block].successors) {
            if (successor.value < state.size() && !state[successor.value]) {
                state[successor.value] = saved;
            }
        }
    }
    return result;
}

std::string invalid_components(const Function& function) {
    const auto& components = function.frame.components;
    const auto component_of = [&](const Instruction& instruction)
        -> std::optional<std::size_t> {
        for (std::size_t index = 0; index < components.size(); ++index) {
            if (own_transfer(instruction, components[index])) return index;
        }
        return std::nullopt;
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (!instruction.frame_effect ||
                instruction.frame_effect->region != FrameRegion::Component) continue;
            if (!component_of(instruction)) {
                return "frame instructions inside blocks must save or restore one "
                       "separately wrapped register";
            }
            const auto expected = frame_instruction(
                instruction.opcode, *instruction.frame_effect, instruction.location);
            const auto& transfer = instruction.frame_effect->transfers.front();
            const auto* slot = transfer.slot &&
                    transfer.slot->value < function.stack_slots.size()
                ? &function.stack_slots[transfer.slot->value] : nullptr;
            if (instruction.defs != expected.defs || instruction.uses != expected.uses ||
                instruction.may_load != expected.may_load ||
                instruction.may_store != expected.may_store ||
                !instruction.has_side_effects ||
                instruction.frame_effect->stack_delta != 0 || !slot ||
                slot->kind != StackSlotKind::CalleeSave ||
                slot->saved_register != transfer.reg || !slot->frame_offset ||
                *slot->frame_offset != transfer.offset) {
                return "a separately wrapped save or restore disagrees with its "
                       "register's save slot";
            }
        }
    }
    if (components.empty()) return {};
    if (!placeable(function) || !function.frame.program) {
        return "separately wrapped registers need a frame program and densely "
               "numbered blocks";
    }
    for (const auto* code : {&function.frame.program->prologue,
                             &function.frame.program->epilogue}) {
        for (const auto& instruction : *code) {
            if (!instruction.frame_effect) continue;
            for (const auto& transfer : instruction.frame_effect->transfers) {
                for (const auto& component : components) {
                    if (covers(component, transfer.reg.id, transfer.reg.mode.bits)) {
                        return "the frame program transfers a separately wrapped register";
                    }
                }
            }
        }
    }
    const auto count = function.blocks.size();
    const auto framed = framed_blocks(function);
    const auto order = reverse_postorder(function);
    for (const auto& component : components) {
        const auto out = live_out(function, component);
        std::vector<std::int8_t> state(count, -1);
        state[function.entry.value] = 0;
        for (const auto block : order) {
            const auto& value = function.blocks[block];
            bool saved = state[block] > 0;
            for (std::size_t index = 0; index < value.instructions.size(); ++index) {
                const auto& instruction = value.instructions[index];
                if (transfers(instruction, component, FrameOperation::Save)) {
                    if (saved || !framed[block]) {
                        return "a separately wrapped register is saved twice or "
                               "outside the frame";
                    }
                    saved = true;
                    continue;
                }
                if (transfers(instruction, component, FrameOperation::Restore)) {
                    if (!saved || live_before(function, value, component, out[block],
                                              index + 1)) {
                        return "a separately wrapped register is restored while "
                               "not saved or while a value lives in it";
                    }
                    saved = false;
                    continue;
                }
                const auto effect = touch(function, instruction, component);
                if ((effect.reads || effect.changes) && !saved) {
                    return "code in block " + std::to_string(block) +
                        " reads or changes separately wrapped register " +
                        std::to_string(component.saved.id) +
                        " outside the blocks that save it";
                }
                if (saved && (instruction.kind == InstructionKind::Return ||
                              (instruction.kind == InstructionKind::Call &&
                               instruction.must_tail))) {
                    return "a return or tail call leaves a separately wrapped "
                           "register unrestored";
                }
            }
            for (const auto successor : value.successors) {
                if (successor.value >= count) continue;
                auto& next = state[successor.value];
                if (next < 0) {
                    next = saved ? 1 : 0;
                } else if ((next > 0) != saved) {
                    return "paths disagree whether a separately wrapped register "
                           "is saved";
                }
            }
        }
    }
    return {};
}

namespace {

// A new virtual register of `original`'s mode and class, with a copy of its
// spill home.
Register copy_register(Function& function, Register original) {
    const auto copy = Register::virtual_register(
        {static_cast<std::uint32_t>(function.virtual_registers.size())},
        original.mode);
    function.virtual_registers.push_back(original.mode);
    function.virtual_register_classes.push_back(
        function.virtual_register_classes[original.id]);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    const auto home = std::find_if(
        function.stack_slots.begin(), function.stack_slots.end(),
        [&](const StackSlot& slot) {
            return slot.spill_for && slot.spill_for->value == original.id;
        });
    if (home != function.stack_slots.end()) {
        StackSlot slot = *home;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.name = "$v" + std::to_string(copy.id);
        slot.spill_for = VirtualRegisterId{copy.id};
        slot.frame_offset.reset();
        slot.frame_color.reset();
        slot.elided = false;
        function.stack_slots.push_back(std::move(slot));
    }
    return copy;
}

} // namespace

bool split_entry_parameters(Function& function,
                            const InstructionPredicate& splittable,
                            const InstructionPredicate& is_phi) {
    if (!placeable(function)) return false;
    const auto entry = function.entry.value;
    const auto& head = function.blocks[entry];
    const auto is_call = [](const Instruction& instruction) {
        return instruction.kind == InstructionKind::Call;
    };
    if (head.instructions.empty() ||
        head.instructions.back().kind != InstructionKind::ConditionalBranch ||
        std::any_of(head.instructions.begin(), head.instructions.end(),
                    is_call)) {
        return false;
    }
    const auto tree = dominance(function);
    // A successor entered only from the entry owns the blocks it dominates.
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> owner(function.blocks.size(), none);
    for (const auto successor : head.successors) {
        if (successor.value >= function.blocks.size() ||
            function.blocks[successor.value].predecessors.size() != 1) {
            continue;
        }
        for (std::uint32_t block = 0; block < owner.size(); ++block) {
            if (tree.dominates(successor.value, block)) {
                owner[block] = successor.value;
            }
        }
    }
    // Shrink-wrapping can avoid the frame on some path only if every call
    // lies below one successor; values cross calls only there.
    std::optional<std::uint32_t> calls;
    for (const auto& block : function.blocks) {
        if (!std::any_of(block.instructions.begin(), block.instructions.end(),
                         is_call)) {
            continue;
        }
        if (owner[block.id.value] == none ||
            (calls && *calls != owner[block.id.value])) {
            return false;
        }
        calls = owner[block.id.value];
    }
    if (!calls) return false;
    const auto below = [&](std::uint32_t block) {
        return block < owner.size() && owner[block] == *calls;
    };

    std::vector<Register> parameters;
    for (const auto& instruction : head.instructions) {
        if (splittable(instruction) && instruction.defs.size() == 1 &&
            instruction.defs.front().kind == RegisterKind::Virtual) {
            parameters.push_back(instruction.defs.front());
        }
    }
    bool changed = false;
    for (const auto parameter : parameters) {
        // Every use outside the entry must lie below one successor, since a
        // use in a join would keep the original live across the calls. A
        // PHI reads its incoming value at the end of the predecessor.
        std::vector<bool> used(function.blocks.size());
        std::vector<bool> phi_used(function.blocks.size());
        bool joined = false;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (is_phi(instruction)) {
                    for (std::size_t index = 0;
                         index + 1 < instruction.operands.size(); index += 2) {
                        const auto* predecessor = std::get_if<BlockOperand>(
                            &instruction.operands[index]);
                        const auto* incoming = std::get_if<RegisterOperand>(
                            &instruction.operands[index + 1]);
                        if (!incoming ||
                            !names(incoming->value, parameter.id)) {
                            continue;
                        }
                        if (!predecessor ||
                            predecessor->target.value >= owner.size()) {
                            joined = true;
                        } else if (predecessor->target.value != entry) {
                            joined = joined ||
                                owner[predecessor->target.value] == none;
                            phi_used[predecessor->target.value] = true;
                        }
                    }
                    continue;
                }
                if (block.id.value == entry ||
                    std::none_of(instruction.uses.begin(),
                                 instruction.uses.end(),
                                 [&](const Register& use) {
                                     return names(use, parameter.id);
                                 })) {
                    continue;
                }
                joined = joined || owner[block.id.value] == none;
                used[block.id.value] = true;
            }
        }
        if (joined) continue;

        // Liveness below the calling successor, propagated backward from the
        // uses; nothing there redefines the parameter.
        std::vector<bool> live_out(function.blocks.size());
        std::vector<bool> live_in(function.blocks.size());
        std::vector<std::uint32_t> pending;
        for (std::uint32_t block = 0; block < function.blocks.size(); ++block) {
            live_out[block] = phi_used[block];
            live_in[block] = used[block] || phi_used[block];
            if (live_in[block]) pending.push_back(block);
        }
        while (!pending.empty()) {
            const auto block = pending.back();
            pending.pop_back();
            for (const auto predecessor : function.blocks[block].predecessors) {
                if (!below(predecessor.value) || live_out[predecessor.value]) {
                    continue;
                }
                live_out[predecessor.value] = true;
                if (!live_in[predecessor.value]) {
                    live_in[predecessor.value] = true;
                    pending.push_back(predecessor.value);
                }
            }
        }
        bool crosses = false;
        for (std::uint32_t block = 0;
             block < function.blocks.size() && !crosses; ++block) {
            if (!below(block)) continue;
            bool live = live_out[block];
            const auto& instructions = function.blocks[block].instructions;
            for (auto item = instructions.rbegin();
                 item != instructions.rend() && !crosses; ++item) {
                if (is_call(*item) && live) crosses = true;
                if (!is_phi(*item) &&
                    std::any_of(item->uses.begin(), item->uses.end(),
                                [&](const Register& use) {
                                    return names(use, parameter.id);
                                })) {
                    live = true;
                }
            }
        }
        if (!crosses) continue;

        const auto copy = copy_register(function, parameter);

        const auto rename = [&](Register& reg) {
            if (names(reg, parameter.id)) reg = copy;
        };
        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                if (is_phi(instruction)) {
                    instruction.uses.clear();
                    for (std::size_t index = 0;
                         index + 1 < instruction.operands.size(); index += 2) {
                        const auto* predecessor = std::get_if<BlockOperand>(
                            &instruction.operands[index]);
                        auto* incoming = std::get_if<RegisterOperand>(
                            &instruction.operands[index + 1]);
                        if (!incoming) continue;
                        if (predecessor && below(predecessor->target.value)) {
                            rename(incoming->value);
                        }
                        instruction.uses.push_back(incoming->value);
                    }
                    continue;
                }
                if (!below(block.id.value)) continue;
                for (auto& use : instruction.uses) rename(use);
                for (auto& live : instruction.live_across_call) rename(live);
                for (auto& operand : instruction.operands) {
                    if (auto* reg = std::get_if<RegisterOperand>(&operand)) {
                        rename(reg->value);
                    }
                }
            }
        }
        auto& top = function.blocks[*calls].instructions;
        auto position = top.begin();
        while (position != top.end() && is_phi(*position)) ++position;
        Instruction move;
        move.kind = InstructionKind::Copy;
        move.location = position != top.end() ? position->location
                                              : function.location;
        if (position != top.end()) move.inline_site = position->inline_site;
        move.defs.push_back(copy);
        move.uses.push_back(parameter);
        top.insert(position, std::move(move));
        changed = true;
    }
    return changed;
}

bool split_call_arguments(Function& function,
                          const InstructionPredicate& splittable) {
    if (function.entry.value >= function.blocks.size()) return false;
    const auto entry = function.entry.value;
    const auto& head = function.blocks[entry].instructions;
    const auto first_call = std::find_if(
        head.begin(), head.end(), [](const Instruction& instruction) {
            return instruction.kind == InstructionKind::Call;
        });
    if (first_call == head.end()) return false;
    auto call = static_cast<std::size_t>(first_call - head.begin());
    std::vector<Register> parameters;
    for (std::size_t index = 0; index < call; ++index) {
        const auto& instruction = head[index];
        if (splittable(instruction) && instruction.defs.size() == 1 &&
            instruction.defs.front().kind == RegisterKind::Virtual) {
            parameters.push_back(instruction.defs.front());
        }
    }
    // PHI operands are register operands as well as uses.
    const auto reads = [](const Instruction& instruction, std::uint32_t id) {
        return std::any_of(instruction.uses.begin(), instruction.uses.end(),
                           [&](const Register& use) { return names(use, id); });
    };
    bool changed = false;
    for (const auto parameter : parameters) {
        auto& instructions = function.blocks[entry].instructions;
        if (!reads(instructions[call], parameter.id)) continue;
        bool later = false;
        for (const auto& block : function.blocks) {
            const std::size_t from = block.id.value == entry ? call + 1 : 0;
            for (std::size_t index = from;
                 index < block.instructions.size() && !later; ++index) {
                later = reads(block.instructions[index], parameter.id);
            }
        }
        if (!later) continue;
        // The entry dominates every block, so the copy reaches every use
        // after the call; the call itself keeps reading the original.
        const auto copy = copy_register(function, parameter);
        const auto rename = [&](Register& reg) {
            if (names(reg, parameter.id)) reg = copy;
        };
        for (auto& block : function.blocks) {
            const std::size_t from = block.id.value == entry ? call : 0;
            for (std::size_t index = from; index < block.instructions.size();
                 ++index) {
                auto& instruction = block.instructions[index];
                for (auto& live : instruction.live_across_call) rename(live);
                if (block.id.value == entry && index == call) continue;
                for (auto& use : instruction.uses) rename(use);
                for (auto& operand : instruction.operands) {
                    if (auto* reg = std::get_if<RegisterOperand>(&operand)) {
                        rename(reg->value);
                    }
                }
            }
        }
        auto& entry_instructions = function.blocks[entry].instructions;
        Instruction move;
        move.kind = InstructionKind::Copy;
        move.location = entry_instructions[call].location;
        move.inline_site = entry_instructions[call].inline_site;
        move.defs.push_back(copy);
        move.uses.push_back(parameter);
        entry_instructions.insert(
            entry_instructions.begin() + static_cast<std::ptrdiff_t>(call),
            std::move(move));
        ++call;
        changed = true;
    }
    return changed;
}

} // namespace cross::machine
