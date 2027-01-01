// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/control_flow.hpp"

#include "backend/native/machine_transform.hpp"

#include <algorithm>
#include <list>

namespace cross::native {

using machine::Instruction;

// Names every block names[id], its position in the function. Removed blocks
// lead to the block that replaces them.
static void rename_blocks(machine::Function& function, const std::vector<std::uint32_t>& names) {
    const auto rename = [&](machine::BlockId& id) { id.value = names[id.value]; };
    for (auto& block : function.blocks) {
        rename(block.id);
        std::ranges::for_each(block.successors, rename);
        block.predecessors.clear();
        for (auto& instruction : block.instructions) {
            for (auto& operand : instruction.operands) {
                if (auto* target = std::get_if<machine::BlockOperand>(&operand)) rename(target->target);
            }
        }
    }
    for (const auto& block : function.blocks) {
        for (const auto successor : block.successors) {
            function.blocks[successor.value].predecessors.push_back(block.id);
        }
    }
    std::ranges::for_each(function.layout, rename);
    for (auto& label : function.labels) rename(label.block);
    for (auto& table : function.jump_tables) {
        std::ranges::for_each(table.entries, rename);
        rename(table.fallback);
    }
    rename(function.entry);
    if (function.frame.prologue_block) rename(*function.frame.prologue_block);
    std::ranges::for_each(function.frame.other_prologues, rename);
    std::ranges::for_each(function.frame.early_epilogues, rename);
}

void number_blocks(machine::Function& function) {
    std::uint32_t limit = 0;
    for (const auto& block : function.blocks) limit = std::max(limit, block.id.value + 1U);
    std::vector<std::uint32_t> names(limit);
    std::uint32_t next = 0;
    for (const auto& block : function.blocks) names[block.id.value] = next++;
    rename_blocks(function, names);
}

bool thread_jumps(machine::Function& function) {
    const auto count = function.blocks.size();
    std::uint32_t limit = 0;
    for (const auto& block : function.blocks) limit = std::max(limit, block.id.value + 1U);
    std::vector<bool> named(limit);
    for (const auto& label : function.labels) named[label.block.value] = true;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target) continue;
            for (const auto& operand : instruction.operands) {
                if (const auto* target = std::get_if<machine::BlockOperand>(&operand)) {
                    named[target->target.value] = true;
                }
            }
        }
    }
    std::vector<std::optional<std::uint32_t>> forward(limit);
    bool any = false;
    for (const auto& block : function.blocks) {
        if (block.id == function.entry || block.instructions.size() != 1 ||
            block.instructions.front().kind != machine::InstructionKind::Branch ||
            named[block.id.value]) {
            continue;
        }
        const auto target = std::get<machine::BlockOperand>(block.instructions.front().operands.front()).target;
        if (target == block.id) continue;
        forward[block.id.value] = target.value;
        any = true;
    }
    // The layout passes index blocks by id.
    bool dense = true;
    for (std::size_t index = 0; index < count; ++index) dense = dense && function.blocks[index].id.value == index;
    if (!any && dense) return false;
    // A cycle of jumps keeps its blocks.
    const auto resolve = [&](std::uint32_t id) {
        auto current = id;
        for (std::size_t step = 0; step <= count; ++step) {
            if (current >= limit || !forward[current]) return current;
            current = *forward[current];
        }
        return id;
    };
    std::vector<bool> removed(limit);
    for (std::uint32_t id = 0; id < limit; ++id) {
        removed[id] = forward[id].has_value() && resolve(id) != id;
    }
    std::erase_if(function.blocks, [&](const machine::Block& block) { return removed[block.id.value]; });
    std::erase_if(function.layout, [&](machine::BlockId id) { return removed[id.value]; });
    std::vector<std::uint32_t> names(limit);
    std::uint32_t next = 0;
    for (const auto& block : function.blocks) names[block.id.value] = next++;
    for (std::uint32_t id = 0; id < limit; ++id) {
        if (removed[id]) names[id] = names[resolve(id)];
    }
    rename_blocks(function, names);
    return true;
}

namespace {

void copy_branch_test(machine::Function& function, machine::Block& from,
                      const machine::Block& tested) {
    from.instructions.pop_back();
    from.instructions.insert(from.instructions.end(),
                             tested.instructions.begin(), tested.instructions.end());
    from.successors = tested.successors;
    auto& predecessors = function.blocks[tested.id.value].predecessors;
    if (const auto found = std::ranges::find(predecessors, from.id);
        found != predecessors.end()) predecessors.erase(found);
    for (const auto target : from.successors)
        function.blocks[target.value].predecessors.push_back(from.id);
}

} // namespace

bool duplicate_tests(machine::Function& function, TestPlacement placement, const BranchTests& tests) {
    const bool nested_entry = placement != TestPlacement::Fallthrough;
    std::vector<std::optional<machine::BlockId>> following;
    if (nested_entry) {
        following.resize(function.blocks.size());
        for (std::size_t i = 1; i < function.layout.size(); ++i)
            following[function.layout[i - 1].value] = function.layout[i];
    }
    std::vector<unsigned> depths;
    bool changed = false;
    for (std::size_t index = 0; index + 1 < function.layout.size(); ++index) {
        auto& from = function.blocks[function.layout[index].value];
        if (from.instructions.empty() || from.instructions.back().kind != machine::InstructionKind::Branch) {
            continue;
        }
        const auto tested_id = std::get<machine::BlockOperand>(from.instructions.back().operands.front()).target;
        const auto& tested = function.blocks[tested_id.value];
        if (tested_id == from.id || tested.instructions.empty() || tested.instructions.size() > 2 ||
            tested.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            !std::all_of(tested.instructions.begin(), tested.instructions.end() - 1, tests.is_comparison)) {
            continue;
        }
        const auto next = function.layout[index + 1];
        const auto& targets = tested.successors;
        if (targets.size() != 2 || targets[0] == targets[1] || next == tested_id ||
            std::find(targets.begin(), targets.end(), tested_id) != targets.end()) {
            continue;
        }
        const bool separate = std::ranges::find(targets, next) == targets.end();
        if (separate != nested_entry) continue;
        if (nested_entry) {
            const auto direct = following[tested_id.value];
            if (placement == TestPlacement::NestedEntry && tested.instructions.size() != 1) continue;
            if (!direct || std::ranges::find(targets, *direct) == targets.end()) continue;
            // Reserve the extra code for repeated entries to a deeper loop.
            if (depths.empty()) depths = loop_depths(function);
            if (!depths[from.id.value] || depths[tested_id.value] <= depths[from.id.value]) continue;
        }
        copy_branch_test(function, from, tested);
        // Without a fallthrough the clone costs at most the old B plus
        // the test. Branch directly to the original layout's fallthrough.
        if (nested_entry) {
            auto& ops = from.instructions.back().operands;
            if (std::get<machine::BlockOperand>(ops.back()).target == following[tested_id.value]) {
                tests.invert(from.instructions.back());
                std::swap(ops[ops.size() - 2], ops.back());
                std::swap(from.successors[0], from.successors[1]);
            }
        }
        changed = true;
    }
    return changed;
}

void gain_fallthroughs(machine::Function& function, const DispatchPaths* dispatches) {
    using Kind = machine::InstructionKind;
    using Order = std::list<machine::BlockId>;
    Order order(function.layout.begin(), function.layout.end());
    std::vector<Order::iterator> positions(function.blocks.size(), order.end());
    for (auto it = order.begin(); it != order.end(); ++it) positions[it->value] = it;
    const auto jumps = [&](machine::BlockId id) {
        const auto& code = function.blocks[id.value].instructions;
        return !code.empty() && (code.back().kind == Kind::Branch || code.back().kind == Kind::ConditionalBranch);
    };
    const auto falls = [&](Order::iterator from) {
        const auto to = std::next(from);
        return to != order.end() && jumps(*from) &&
            std::ranges::find(function.blocks[from->value].successors, *to) != function.blocks[from->value].successors.end();
    };
    std::optional<EdgeCounts> odds;
    for (const auto id : function.layout) {
        const auto at = positions[id.value];
        const auto& block = function.blocks[id.value];
        if (!jumps(id) || falls(at) || (dispatches && dispatches->ends(id))) continue;
        std::optional<std::pair<Order::iterator, Order::iterator>> run;
        std::uint64_t likely = 0;
        for (const auto next : block.successors) {
            const auto first = positions[next.value];
            if (first == order.end() || first == order.begin() || falls(std::prev(first)) ||
                function.blocks[next.value].cold != block.cold) continue;
            auto last = first;
            while (last != at && falls(last)) ++last;
            if (last == at) continue;
            if (block.successors.size() > 1 && !odds) odds = estimated_edge_probabilities(function);
            const auto weight = block.successors.size() > 1 ? edge_probability(*odds, id.value, next.value) : 1;
            if (run && weight <= likely) continue;
            run.emplace(first, std::next(last));
            likely = weight;
        }
        if (run) order.splice(std::next(at), order, run->first, run->second);
    }
    function.layout.assign(order.begin(), order.end());
}

// A conditional transfer needs one word if either edge falls through, and
// two otherwise. Moving a block changes three adjacencies. Preserve every
// existing fallthrough (a conditional may use its other arm) and gain one.
void improve_fallthroughs(machine::Function& function, bool speed, const BranchTests& tests) {
    if (function.layout.size() < 3 || !function.labels.empty()) return;
    using Order = std::list<machine::BlockId>;
    Order order(function.layout.begin(), function.layout.end());
    std::vector<Order::iterator> positions(function.blocks.size(), order.end());
    for (auto it = order.begin(); it != order.end(); ++it) positions[it->value] = it;
    const auto successor = [&](Order::iterator from, Order::iterator to) {
        if (from == order.end() || to == order.end()) return false;
        const auto& edges = function.blocks[from->value].successors;
        return std::ranges::find(edges, *to) != edges.end();
    };
    const auto explicit_exit = [&](Order::iterator it) {
        const auto& block = function.blocks[it->value];
        if (block.instructions.empty()) return false;
        const auto kind = block.instructions.back().kind;
        return kind == machine::InstructionKind::Branch || kind == machine::InstructionKind::ConditionalBranch ||
               block.successors.empty();
    };
    const auto move_before = [&](Order::iterator item, Order::iterator dest) {
        if (item == order.begin() || dest == order.begin() || item == dest || std::next(item) == dest) return false;
        const auto before_item = std::prev(item);
        const auto after_item = std::next(item);
        const auto before_dest = std::prev(dest);
        if (!explicit_exit(before_item) || !explicit_exit(item) || !explicit_exit(before_dest)) return false;
        if ((successor(before_item, item) && !successor(before_item, after_item)) ||
            (successor(item, after_item) && !successor(item, dest)) ||
            (successor(before_dest, dest) && !successor(before_dest, item))) return false;
        order.splice(dest, order, item);
        return true;
    };
    for (const auto& block : function.blocks) {
        const auto at = positions[block.id.value];
        if (at == order.end() || !explicit_exit(at) || successor(at, std::next(at))) continue;
        for (const auto id : block.successors) {
            const auto target = positions[id.value];
            if (target != order.end() && at != target && (move_before(at, target) || move_before(target, std::next(at)))) break;
        }
    }

    // Give a detached two-block loop a falling-through entry. Its test
    // stays at the latch and a copy guards the new entry. A group test that
    // fits in one or two words repays the one saved jump on every entry.
    if (speed) for (auto& incoming : function.blocks) {
        const auto entry = positions[incoming.id.value];
        if (entry == order.end() || incoming.successors.size() != 1 ||
            incoming.instructions.empty() ||
            incoming.instructions.back().kind != machine::InstructionKind::Branch ||
            incoming.instructions.back().patch) continue;
        const auto header = positions[incoming.successors.front().value];
        if (header == order.end() || header == order.begin() || header == entry) continue;
        const auto body = std::prev(header);
        const auto next = std::next(entry);
        if (body == order.begin() || body == entry || next == body ||
            !explicit_exit(std::prev(body)) || successor(std::prev(body), body)) continue;
        const auto& work = function.blocks[body->value];
        const auto& test = function.blocks[header->value];
        if (test.predecessors.size() != 2 || work.predecessors.size() != 1 ||
            work.predecessors.front() != *header || work.successors.size() != 1 ||
            work.successors.front() != *header || test.successors.size() != 2 ||
            !successor(header, body) || successor(header, header) || successor(header, entry) ||
            test.instructions.empty() || test.instructions.size() > 2 ||
            test.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            test.instructions.back().patch ||
            !std::all_of(test.instructions.begin(), test.instructions.end() - 1,
                [&](const Instruction& i) { return !i.patch && tests.is_comparison(i); }) ||
            test.cold != incoming.cold || work.cold != incoming.cold) continue;
        const auto after = std::next(header);
        if (successor(header, after) && !successor(header, next)) continue;
        order.splice(next, order, body, after);
        copy_branch_test(function, incoming, test);
    }

    // A stranded conditional exit can fall through into the next loop
    // if the loop's entry test precedes its body. Copy the test onto the
    // back edge so both entry and iteration keep one conditional transfer.
    if (speed) for (const auto& incoming : function.blocks) {
        const auto entry = positions[incoming.id.value];
        if (entry == order.end() || incoming.instructions.empty() ||
            incoming.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            incoming.instructions.back().patch || !incoming.edge_programs.empty()) continue;
        const auto next = std::next(entry);
        if (successor(entry, next)) continue;
        for (const auto id : incoming.successors) {
            const auto header = positions[id.value];
            if (header == order.end() || header == order.begin()) continue;
            const auto exit = std::next(header);
            const auto& test = function.blocks[id.value];
            if (test.successors.size() != 2 || !successor(header, exit) ||
                !test.edge_programs.empty() || test.instructions.empty() || test.instructions.size() > 2 ||
                test.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
                std::ranges::any_of(test.instructions, [](const Instruction& i) {
                    return i.patch || i.local_program;
                }) || !std::all_of(test.instructions.begin(), test.instructions.end() - 1,
                    [&](const Instruction& i) { return tests.is_comparison(i) && !i.may_trap; })) continue;
            const auto start = test.successors.front() == *exit ? test.successors.back() : test.successors.front();
            const auto body = positions[start.value];
            if (body == order.end() || body == order.begin() ||
                !explicit_exit(std::prev(body)) || successor(std::prev(body), body)) continue;
            auto at = body;
            auto pred = id;
            while (at != header && at != order.end()) {
                const auto& block = function.blocks[at->value];
                const auto following = std::next(at);
                if (block.predecessors.size() != 1 || block.predecessors.front() != pred ||
                    block.successors.size() != 1 || !successor(at, following) ||
                    !block.edge_programs.empty() || block.instructions.empty() ||
                    block.instructions.back().kind != machine::InstructionKind::Branch ||
                    block.instructions.back().patch) break;
                pred = *at;
                at = following;
            }
            if (at != header || pred == id) continue;
            auto end = std::next(exit);
            while (successor(std::prev(end), end)) ++end;
            if (!explicit_exit(std::prev(end)) || std::any_of(body, end, [&](machine::BlockId bb) {
                    return bb == incoming.id || (next != order.end() && bb == *next) ||
                           function.blocks[bb.value].cold != incoming.cold;
                })) continue;
            order.splice(exit, order, body, header);
            order.splice(next, order, header, end);
            copy_branch_test(function, function.blocks[pred.value], test);
            break;
        }
    }

    // A two-exit loop can lay out its entry, header, body, latch, and exit
    // in that order if the latch takes a copy of a single-instruction
    // header test. That test replaces the entry's jump and leaves each
    // iteration's path length unchanged. Carry along the exit's existing
    // fallthroughs so the rotation never creates a jump outside the loop.
    if (speed) for (auto& latch : function.blocks) {
        const auto at = positions[latch.id.value];
        if (at == order.end() || at == order.begin() || latch.predecessors.size() != 1 ||
            latch.successors.size() != 1 || latch.instructions.empty() ||
            latch.instructions.back().kind != machine::InstructionKind::Branch) continue;
        const auto header = positions[latch.successors.front().value];
        if (header == order.end() || std::next(at) != header) continue;
        const auto body = std::next(header);
        if (body == order.end() || *body != latch.predecessors.front()) continue;
        const auto exit = std::next(body);
        if (exit == order.end()) continue;
        const auto& test = function.blocks[header->value];
        const auto& work = function.blocks[body->value];
        if (test.predecessors.size() != 2 || test.successors.size() != 2 ||
            test.instructions.size() != 1 ||
            test.instructions.front().kind != machine::InstructionKind::ConditionalBranch ||
            !successor(header, body) || !successor(header, exit) ||
            work.predecessors.size() != 1 || work.predecessors.front() != *header ||
            work.successors.size() != 2 ||
            work.instructions.empty() ||
            work.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            !successor(body, at) || !successor(body, exit)) continue;
        const auto entry_id = test.predecessors.front() == latch.id
            ? test.predecessors.back() : test.predecessors.front();
        const auto entry = positions[entry_id.value];
        const auto& incoming = function.blocks[entry_id.value];
        if (entry == order.end() || incoming.successors.size() != 1 ||
            incoming.instructions.empty() ||
            incoming.instructions.back().kind != machine::InstructionKind::Branch ||
            entry == exit) continue;
        auto end = std::next(exit);
        while (successor(std::prev(end), end)) ++end;
        if (std::any_of(at, end, [&](machine::BlockId id) {
                return function.blocks[id.value].cold != incoming.cold;
            })) continue;
        // The entry can itself end the run when this loop is nested.
        // Detach it if its predecessor can fall through to its other arm.
        if (std::next(entry) == end) {
            const auto prior = std::prev(entry);
            const auto& code = function.blocks[prior->value].instructions;
            if (!successor(prior, end) || function.blocks[end->value].cold != incoming.cold ||
                code.empty() || code.back().kind != machine::InstructionKind::ConditionalBranch) continue;
            order.splice(header, order, entry);
        }
        order.splice(exit, order, at);
        if (const auto next = std::next(entry); next != header)
            order.splice(next, order, header, end);
        copy_branch_test(function, latch, test);
    }
    function.layout.assign(order.begin(), order.end());
}

} // namespace cross::native
