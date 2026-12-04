// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/jump_tables.hpp"

#include <algorithm>
#include <deque>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace cross::native {
namespace {

using machine::BlockId;

constexpr std::size_t no_case = std::numeric_limits<std::size_t>::max();
// The longest ladder searched for runs, and the most entries of a table.
constexpr std::size_t maximum_ladder = 2048;
constexpr std::uint64_t maximum_entries = std::uint64_t{1} << 16;
// Under a speed goal a table holds at most this many entries per case, the
// default of GCC's jump-table-max-growth-ratio-for-speed.
constexpr std::uint64_t speed_growth = 8;

struct Ladder {
    std::vector<std::size_t> blocks;
    std::vector<EqualityBranch> tests;
};

// A table over the run [first, last] of a ladder: the ladder position of
// each entry's case, or no_case for the fallback.
struct Plan {
    std::size_t first{};
    std::size_t last{};
    std::uint64_t base{};
    std::vector<std::size_t> entries;
    std::size_t cases{};
    bool bounded{true};
};

class Former {
public:
    Former(machine::Function& function, const JumpTablePolicy& policy)
        : function_(function), policy_(policy) {}

    bool run() {
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            if (function_.blocks[index].id.value != index) return false;
        }
        count_users();
        phis_.assign(function_.blocks.size(), -1);
        unreachable_.assign(function_.blocks.size(), -1);
        std::deque<std::size_t> heads;
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            heads.push_back(index);
        }
        bool changed = false;
        while (!heads.empty()) {
            const auto head = heads.front();
            heads.pop_front();
            if (consumed_.contains(head) || (!forced_.contains(head) && continuation(head))) {
                continue;
            }
            const auto ladder = ladder_from(head);
            if (ladder.blocks.size() < 2) continue;
            // A ladder longer than the search continues as another one.
            if (ladder.blocks.size() == maximum_ladder) {
                const auto next = ladder.tests.back().falsity.value;
                forced_.insert(next);
                heads.push_back(next);
            }
            const auto plan = best_plan(ladder);
            if (!plan) continue;
            rewrite(ladder, *plan);
            changed = true;
            // What remains of the ladder before and after the run.
            if (plan->first != 0) heads.push_back(ladder.blocks.front());
            if (plan->last + 1 < ladder.blocks.size()) {
                heads.push_back(ladder.blocks[plan->last + 1]);
            }
        }
        return changed;
    }

private:
    // The virtual registers an instruction reads, once each.
    std::vector<std::uint32_t> reads(const machine::Instruction& instruction) const {
        std::vector<std::uint32_t> result;
        const auto note = [&](machine::Register reg) {
            if (reg.kind == machine::RegisterKind::Virtual &&
                reg.id < function_.virtual_registers.size() &&
                std::find(result.begin(), result.end(), reg.id) == result.end()) {
                result.push_back(reg.id);
            }
        };
        for (const auto use : instruction.uses) note(use);
        for (const auto live : instruction.live_across_call) note(live);
        for (const auto& operand : instruction.operands) {
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                note(reg->value);
            }
        }
        return result;
    }

    void count_users() {
        users_.assign(function_.virtual_registers.size(), 0);
        for (const auto& block : function_.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto id : reads(instruction)) ++users_[id];
            }
        }
    }

    bool has_phi(BlockId id) const {
        const auto compute = [&] {
            const auto& block = function_.blocks[id.value];
            return std::any_of(block.instructions.begin(), block.instructions.end(),
                               [&](const machine::Instruction& instruction) {
                                   return policy_.is_phi(instruction);
                               });
        };
        if (id.value >= phis_.size()) return compute();
        auto& known = phis_[id.value];
        if (known < 0) known = compute() ? 1 : 0;
        return known != 0;
    }

    unsigned fallback_copy_bytes(BlockId id) const {
        return policy_.costs.duplicated_copy_bytes *
            static_cast<unsigned>(std::ranges::count_if(function_.blocks[id.value].instructions, policy_.is_phi));
    }

    bool emits_nothing(const machine::Instruction& instruction) const {
        return policy_.emits_nothing && policy_.emits_nothing(instruction);
    }

    // A fallback that only reaches `unreachable` makes every other selector
    // value undefined, so its table needs no range check.
    bool unreachable(BlockId id) const {
        const auto compute = [&] {
            const auto& block = function_.blocks[id.value];
            return !block.instructions.empty() &&
                   block.instructions.back().kind == machine::InstructionKind::Unreachable &&
                   std::all_of(block.instructions.begin(), block.instructions.end() - 1,
                               [&](const machine::Instruction& instruction) {
                                   return emits_nothing(instruction);
                               });
        };
        if (id.value >= unreachable_.size()) return compute();
        auto& known = unreachable_[id.value];
        if (known < 0) known = compute() ? 1 : 0;
        return known != 0;
    }

    std::optional<EqualityBranch> test_of(std::size_t index) const {
        const auto& block = function_.blocks[index];
        if (block.instructions.empty()) return std::nullopt;
        auto test = policy_.equality_branch(block);
        if (!test || test->truth == test->falsity || test->bits() == 0 || test->bits() > 64 ||
            test->truth.value >= function_.blocks.size() ||
            test->falsity.value >= function_.blocks.size() ||
            std::any_of(test->test.begin(), test->test.end(), [&](std::size_t at) {
                return at + 1 >= block.instructions.size();
            })) {
            return std::nullopt;
        }
        return test;
    }

    // Whether the test's instructions define only registers that nothing
    // but they and the block's terminator reads.
    bool local_test(const machine::Block& block, const EqualityBranch& test) const {
        std::unordered_map<std::uint32_t, unsigned> local;
        const auto note = [&](const machine::Instruction& instruction) {
            for (const auto id : reads(instruction)) ++local[id];
        };
        for (const auto at : test.test) note(block.instructions[at]);
        note(block.instructions.back());
        for (const auto at : test.test) {
            for (const auto definition : block.instructions[at].defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < users_.size() &&
                    users_[definition.id] != local[definition.id]) {
                    return false;
                }
            }
        }
        return true;
    }

    // Whether a block that continues a ladder from `predecessor` holds
    // only its test, so that a table can take it.
    bool removable(const machine::Block& block, BlockId predecessor,
                   const EqualityBranch& test) const {
        if (block.predecessors.size() != 1 || block.predecessors.front() != predecessor ||
            (policy_.is_addressable && policy_.is_addressable(block.id))) {
            return false;
        }
        for (std::size_t at = 0; at + 1 < block.instructions.size(); ++at) {
            if (std::find(test.test.begin(), test.test.end(), at) == test.test.end() &&
                !emits_nothing(block.instructions[at])) {
                return false;
            }
        }
        return local_test(block, test);
    }

    // Whether a ladder reaches the block from the one before it.
    bool continuation(std::size_t index) const {
        const auto& block = function_.blocks[index];
        if (block.predecessors.size() != 1) return false;
        const auto predecessor = block.predecessors.front().value;
        if (predecessor >= function_.blocks.size() || consumed_.contains(predecessor)) {
            return false;
        }
        const auto previous = test_of(predecessor);
        const auto own = test_of(index);
        return previous && own && previous->falsity == block.id &&
               previous->selector == own->selector && previous->bits() == own->bits() &&
               removable(block, block.predecessors.front(), *own);
    }

    Ladder ladder_from(std::size_t head) const {
        Ladder ladder;
        auto test = test_of(head);
        if (!test) return ladder;
        ladder.blocks.push_back(head);
        ladder.tests.push_back(std::move(*test));
        std::unordered_set<std::size_t> visited{head};
        while (ladder.blocks.size() < maximum_ladder) {
            const auto next = ladder.tests.back().falsity.value;
            if (consumed_.contains(next) || visited.contains(next)) break;
            auto following = test_of(next);
            if (!following || following->selector != ladder.tests.front().selector ||
                following->bits() != ladder.tests.front().bits() ||
                !removable(function_.blocks[next],
                           function_.blocks[ladder.blocks.back()].id, *following)) {
                break;
            }
            visited.insert(next);
            ladder.blocks.push_back(next);
            ladder.tests.push_back(std::move(*following));
        }
        return ladder;
    }

    std::optional<Plan> best_plan(const Ladder& ladder) const {
        if (policy_.benchmarked_minimum) {
            std::optional<Plan> best;
            for (std::size_t first = 0; first < ladder.tests.size(); ++first) {
                if (ladder.tests[first].value != 0) continue;
                auto last = first;
                while (last + 1 < ladder.tests.size() &&
                       ladder.tests[last + 1].value == ladder.tests[last].value + 1) {
                    ++last;
                }
                auto plan = benchmarked_plan(ladder, first, last);
                if (plan && (!best || plan->cases > best->cases)) best = std::move(plan);
            }
            return best;
        }
        return costed_plan(ladder);
    }

    // Whether no destination of the run is one of the blocks it removes.
    bool leaves_run(const Ladder& ladder, std::size_t first, std::size_t last) const {
        const std::unordered_set<std::size_t> removed(
            ladder.blocks.begin() + static_cast<std::ptrdiff_t>(first + 1),
            ladder.blocks.begin() + static_cast<std::ptrdiff_t>(last + 1));
        const auto inside = [&](BlockId id) { return removed.contains(id.value); };
        if (inside(ladder.tests[last].falsity)) return false;
        for (auto at = first; at <= last; ++at) {
            if (inside(ladder.tests[at].truth)) return false;
        }
        return true;
    }

    // The largest selector value the target knows at the run's first block.
    std::optional<std::uint64_t> maximum(const Ladder& ladder, std::size_t first) const {
        if (!policy_.selector_maximum) return std::nullopt;
        return policy_.selector_maximum(function_.blocks[ladder.blocks[first]],
                                        ladder.tests[first].selector);
    }

    std::optional<Plan> benchmarked_plan(const Ladder& ladder, std::size_t first,
                                         std::size_t last) const {
        const auto count = last - first + 1;
        if (count < *policy_.benchmarked_minimum || !leaves_run(ladder, first, last)) {
            return std::nullopt;
        }
        const auto fallback = ladder.tests[last].falsity;
        std::unordered_set<std::uint32_t> destinations;
        for (auto at = first; at <= last; ++at) {
            const auto truth = ladder.tests[at].truth;
            if (!destinations.insert(truth.value).second || has_phi(truth)) return std::nullopt;
        }
        if (!destinations.insert(fallback.value).second || has_phi(fallback)) return std::nullopt;
        Plan plan;
        plan.first = first;
        plan.last = last;
        plan.cases = count;
        for (auto at = first; at <= last; ++at) plan.entries.push_back(at);
        const auto bound = maximum(ladder, first);
        plan.bounded = !unreachable(fallback) && !(bound && *bound <= count);
        if (!plan.bounded) plan.entries.push_back(no_case);
        return plan;
    }

    // The run and layout whose table saves the most over its tests. Each
    // run grows by one test at a time; the first test of a value decides
    // it. The values lie in whichever order, unsigned or signed, puts them
    // closer, and from a zero base when that saves the subtraction. A
    // table that a mask or an undefined default bounds needs no range
    // check, and holds the fallback in an entry past the cases.
    std::optional<Plan> costed_plan(const Ladder& ladder) const {
        const auto bits = ladder.tests.front().bits();
        const std::uint64_t mask = bits >= 64 ? ~std::uint64_t{0}
                                              : (std::uint64_t{1} << bits) - 1U;
        const auto extend = [&](std::uint64_t value) {
            if (bits >= 64 || ((value >> (bits - 1U)) & 1U) == 0) {
                return static_cast<std::int64_t>(value);
            }
            return static_cast<std::int64_t>(value | ~mask);
        };
        struct Choice {
            std::size_t first{};
            std::size_t last{};
            std::uint64_t base{};
            std::uint64_t span{};
            std::size_t cases{};
            bool bounded{};
            double saving{};
        };
        std::optional<Choice> best;
        const auto count = ladder.tests.size();
        const auto selector_copies = policy_.selector_copy_bytes
            ? policy_.selector_copy_bytes(ladder.tests.front().selector) : 0U;
        for (std::size_t first = 0; first + 1 < count; ++first) {
            // No later run has more cases. Even a dense table with free
            // landings, a zero base and no range check must beat the best.
            const auto remaining = count - first;
            if (best && policy_.costs.step.bytes >= policy_.costs.entry_bytes) {
                const auto upper = cost_saving(remaining, remaining, false, false, 0);
                if (!upper || *upper < best->saving ||
                    (*upper == best->saving && remaining <= best->cases)) break;
            }
            const auto bound = maximum(ladder, first);
            std::unordered_set<std::uint64_t> seen;
            auto smallest = ~std::uint64_t{0};
            std::uint64_t largest = 0;
            auto signed_smallest = std::numeric_limits<std::int64_t>::max();
            auto signed_largest = std::numeric_limits<std::int64_t>::min();
            unsigned landings = 0;
            for (auto last = first; last < count; ++last) {
                const auto value = ladder.tests[last].value & mask;
                const auto truth = ladder.tests[last].truth;
                if (seen.insert(value).second) {
                    smallest = std::min(smallest, value);
                    largest = std::max(largest, value);
                    signed_smallest = std::min(signed_smallest, extend(value));
                    signed_largest = std::max(signed_largest, extend(value));
                    landings += has_phi(truth) ? 1U : 0U;
                } else if (has_phi(truth)) {
                    // A dead edge into a block that merges values would
                    // drop one of its inputs, here and in longer runs.
                    break;
                }
                if (seen.size() < 2) continue;
                const auto fallback = ladder.tests[last].falsity;
                const auto unsigned_range = largest - smallest;
                const auto signed_range = static_cast<std::uint64_t>(signed_largest) -
                                          static_cast<std::uint64_t>(signed_smallest);
                std::pair<std::uint64_t, std::uint64_t> layouts[2];
                std::size_t layout_count = 1;
                if (signed_range < unsigned_range) {
                    layouts[0] = {static_cast<std::uint64_t>(signed_smallest) & mask,
                                  signed_range + 1U};
                } else {
                    layouts[0] = {smallest, unsigned_range + 1U};
                    if (smallest != 0) layouts[layout_count++] = {0, largest + 1U};
                }
                for (std::size_t layout = 0; layout < layout_count; ++layout) {
                    const auto [base, span] = layouts[layout];
                    if (span == 0 || span > maximum_entries) continue;
                    const bool bounded =
                        !unreachable(fallback) && !(base == 0 && bound && *bound <= span);
                    const auto entries = span + (bounded ? 0U : 1U);
                    const bool fallback_landing = entries > seen.size() && has_phi(fallback);
                    const auto table_landings = landings + (fallback_landing ? 1U : 0U);
                    const auto copies = bounded && fallback_landing && policy_.costs.duplicated_copy_bytes
                        ? fallback_copy_bytes(fallback) : 0U;
                    const auto saving = cost_saving(seen.size(), entries, base != 0, bounded,
                                                    table_landings, copies + selector_copies);
                    if (saving && (!best || *saving > best->saving ||
                                   (*saving == best->saving && seen.size() > best->cases))) {
                        best = Choice{first, last, base, span, seen.size(), bounded, *saving};
                    }
                }
            }
        }
        if (!best || !leaves_run(ladder, best->first, best->last)) return std::nullopt;
        Plan plan;
        plan.first = best->first;
        plan.last = best->last;
        plan.base = best->base;
        plan.cases = best->cases;
        plan.bounded = best->bounded;
        plan.entries.assign(best->span, no_case);
        // An earlier test of a value overrides a later one.
        for (auto at = best->last + 1; at-- > best->first;) {
            plan.entries[((ladder.tests[at].value & mask) - best->base) & mask] = at;
        }
        if (!plan.bounded) plan.entries.push_back(no_case);
        return plan;
    }

    // What a table saves over the tests it replaces in the goal's measure,
    // or none when it does not pay.
    std::optional<double> cost_saving(std::size_t cases, std::uint64_t entries, bool rebase,
                                      bool bounded, unsigned landings, unsigned copy_bytes = 0) const {
        const auto& costs = policy_.costs;
        const auto tests = static_cast<double>(cases);
        double table = 0;
        double ladder = 0;
        if (policy_.goal == OptimizationGoal::Size ||
            policy_.goal == OptimizationGoal::MinimumSize) {
            table = static_cast<double>(costs.dispatch.bytes) -
                    (bounded ? 0.0 : costs.range_check.bytes) +
                    (rebase ? costs.rebase.bytes : 0.0) +
                    static_cast<double>(entries) * costs.entry_bytes +
                    static_cast<double>(landings) * costs.landing.bytes + copy_bytes;
            ladder = tests * costs.step.bytes;
        } else {
            if (entries > speed_growth * cases) return std::nullopt;
            // A uniformly chosen case costs the ladder (n + 1) / 2 tests.
            table = static_cast<double>(costs.dispatch.cycles) -
                    (bounded ? 0.0 : costs.range_check.cycles) +
                    (rebase ? costs.rebase.cycles : 0.0) +
                    static_cast<double>(landings) * costs.landing.cycles / tests;
            ladder = static_cast<double>(costs.step.cycles) * (tests + 1.0) / 2.0;
        }
        if (table > ladder) return std::nullopt;
        return ladder - table;
    }

    void rewrite(const Ladder& ladder, const Plan& plan) {
        const auto root_index = ladder.blocks[plan.first];
        const auto root = function_.blocks[root_index].id;
        const auto fallback = ladder.tests[plan.last].falsity;
        const auto selector = ladder.tests[plan.first].selector;
        std::vector<bool> live(plan.last + 1);
        for (const auto at : plan.entries) {
            if (at != no_case) live[at] = true;
        }
        // Landing blocks for the edges into destinations that merge values.
        struct Landing {
            BlockId id;
            BlockId target;
        };
        std::vector<Landing> landings;
        std::unordered_map<std::size_t, BlockId> case_landings;
        std::optional<BlockId> fallback_landing;
        auto next_id = static_cast<std::uint32_t>(function_.blocks.size());
        for (auto at = plan.first; at <= plan.last; ++at) {
            const auto truth = ladder.tests[at].truth;
            if (live[at] && has_phi(truth)) {
                case_landings.emplace(at, BlockId{next_id});
                landings.push_back({BlockId{next_id++}, truth});
            }
        }
        const bool fallback_entries =
            std::find(plan.entries.begin(), plan.entries.end(), no_case) != plan.entries.end();
        if (fallback_entries && has_phi(fallback)) {
            fallback_landing = BlockId{next_id};
            landings.push_back({BlockId{next_id++}, fallback});
        }

        machine::JumpTable table;
        table.base = plan.base;
        table.fallback = fallback;
        table.bounded = plan.bounded;
        for (const auto at : plan.entries) {
            if (at == no_case) {
                table.entries.push_back(fallback_landing.value_or(fallback));
                continue;
            }
            const auto landing = case_landings.find(at);
            table.entries.push_back(landing != case_landings.end() ? landing->second
                                                                   : ladder.tests[at].truth);
        }
        std::vector<BlockId> successors;
        std::unordered_set<std::uint32_t> seen_successors;
        const auto add_successor = [&](BlockId id) {
            if (seen_successors.insert(id.value).second) {
                successors.push_back(id);
            }
        };
        for (const auto entry : table.entries) add_successor(entry);
        if (plan.bounded) add_successor(fallback);

        // The new source of each edge the run's blocks had, or none when the
        // edge goes away: a case edge comes from the table, through its
        // landing block if it has one, and the fallback edge from the range
        // check, or from the table's fallback entry.
        std::unordered_map<std::uint32_t, std::size_t> positions;
        for (auto at = plan.first; at <= plan.last; ++at) {
            positions.emplace(function_.blocks[ladder.blocks[at]].id.value, at);
        }
        const auto new_source = [&](BlockId source,
                                    BlockId destination) -> std::optional<BlockId> {
            const auto at = positions.at(source.value);
            if (destination == ladder.tests[at].truth) {
                if (!live[at]) return std::nullopt;
                const auto landing = case_landings.find(at);
                return landing != case_landings.end() ? landing->second : root;
            }
            if (!plan.bounded && fallback_landing) return *fallback_landing;
            return root;
        };
        std::vector<BlockId> destinations;
        std::unordered_set<std::uint32_t> seen_destinations;
        for (auto at = plan.first; at <= plan.last; ++at) {
            if (seen_destinations.insert(ladder.tests[at].truth.value).second) {
                destinations.push_back(ladder.tests[at].truth);
            }
        }
        if (!seen_destinations.contains(fallback.value)) {
            destinations.push_back(fallback);
        }
        for (const auto destination : destinations) {
            auto& block = function_.blocks[destination.value];
            std::vector<BlockId> predecessors;
            for (const auto predecessor : block.predecessors) {
                auto source = std::optional<BlockId>{predecessor};
                if (positions.contains(predecessor.value)) {
                    source = new_source(predecessor, destination);
                }
                if (source && std::find(predecessors.begin(), predecessors.end(), *source) ==
                                  predecessors.end()) {
                    predecessors.push_back(*source);
                }
            }
            block.predecessors = std::move(predecessors);
            for (auto& instruction : block.instructions) {
                if (!policy_.is_phi(instruction)) continue;
                std::optional<std::size_t> fallthrough;
                for (std::size_t operand = 0; operand + 1 < instruction.operands.size();
                     operand += 2) {
                    auto* edge = std::get_if<machine::BlockOperand>(&instruction.operands[operand]);
                    if (!edge || !positions.contains(edge->target.value)) continue;
                    if (destination == fallback &&
                        positions.at(edge->target.value) == plan.last) {
                        fallthrough = operand;
                    }
                    if (const auto source = new_source(edge->target, destination)) {
                        edge->target = *source;
                    }
                }
                // The range check and the table's fallback entries both reach
                // the fallback with the values of the edge they replace.
                if (destination == fallback && plan.bounded && fallback_landing && fallthrough) {
                    const auto value = instruction.operands[*fallthrough + 1];
                    instruction.operands.push_back(machine::BlockOperand{*fallback_landing});
                    instruction.operands.push_back(value);
                    if (const auto* reg = std::get_if<machine::RegisterOperand>(&value)) {
                        instruction.uses.push_back(reg->value);
                    }
                }
            }
            if (destination == fallback && plan.bounded && fallback_landing) {
                block.predecessors.push_back(*fallback_landing);
            }
        }

        auto& head = function_.blocks[root_index];
        if (local_test(head, ladder.tests[plan.first])) {
            auto erased = ladder.tests[plan.first].test;
            std::sort(erased.rbegin(), erased.rend());
            for (const auto at : erased) {
                head.instructions.erase(head.instructions.begin() + static_cast<std::ptrdiff_t>(at));
            }
        }
        auto& terminator = head.instructions.back();
        machine::Instruction dispatch;
        dispatch.kind = machine::InstructionKind::IndirectBranch;
        dispatch.exhaustive_targets = true;
        dispatch.location = terminator.location;
        dispatch.inline_site = terminator.inline_site;
        dispatch.uses = {selector};
        dispatch.operands.push_back(machine::RegisterOperand{selector});
        dispatch.operands.push_back(machine::ImmediateOperand{
            static_cast<std::uint64_t>(function_.jump_tables.size()), 0, machine::i32, false});
        for (const auto successor : successors) {
            dispatch.operands.push_back(machine::BlockOperand{successor});
        }
        terminator = std::move(dispatch);
        head.successors = successors;
        consumed_.insert(root_index);

        for (auto at = plan.first + 1; at <= plan.last; ++at) {
            auto& obsolete = function_.blocks[ladder.blocks[at]];
            machine::Instruction unreachable;
            unreachable.kind = machine::InstructionKind::Unreachable;
            unreachable.location = obsolete.location;
            obsolete.instructions = {std::move(unreachable)};
            obsolete.predecessors.clear();
            obsolete.successors.clear();
            obsolete.reachable = false;
            consumed_.insert(ladder.blocks[at]);
        }

        for (const auto& landing : landings) {
            machine::Block block;
            block.id = landing.id;
            block.location = function_.blocks[landing.target.value].location;
            block.label = "jump.landing." + std::to_string(landing.id.value);
            block.reachable = true;
            block.predecessors = {root};
            block.successors = {landing.target};
            machine::Instruction branch;
            branch.kind = machine::InstructionKind::Branch;
            branch.location = block.location;
            branch.operands.push_back(machine::BlockOperand{landing.target});
            block.instructions.push_back(std::move(branch));
            function_.blocks.push_back(std::move(block));
            if (!function_.layout.empty()) function_.layout.push_back(landing.id);
            consumed_.insert(landing.id.value);
        }
        function_.jump_tables.push_back(std::move(table));
    }

    machine::Function& function_;
    const JumpTablePolicy& policy_;
    std::vector<unsigned> users_;
    // Whether each original block has PHIs, and whether it only reaches
    // `unreachable`, once asked; -1 before.
    mutable std::vector<signed char> phis_;
    mutable std::vector<signed char> unreachable_;
    std::unordered_set<std::size_t> consumed_;
    std::unordered_set<std::size_t> forced_;
};

} // namespace

bool form_jump_tables(machine::Function& function, const JumpTablePolicy& policy) {
    if (!policy.equality_branch || !policy.is_phi) return false;
    return Former(function, policy).run();
}

std::optional<std::size_t> jump_table_index(const machine::Instruction& instruction) {
    if (instruction.kind != machine::InstructionKind::IndirectBranch ||
        instruction.operands.size() < 2) {
        return std::nullopt;
    }
    const auto* index = std::get_if<machine::ImmediateOperand>(&instruction.operands[1]);
    if (!index) return std::nullopt;
    return static_cast<std::size_t>(index->value);
}

} // namespace cross::native
