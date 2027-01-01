// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "common/control_flow.hpp"
#include "middle/mir_permutation.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/bit_operations.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <queue>
#include <ranges>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

bool MachineLowerer::scheduling_barrier(const machine::Instruction& instruction) const {
    // Incoming physical ABI endpoints all exist simultaneously at entry.
    // Keep their captures ahead of ordinary code so one allocated scratch
    // register cannot overwrite a later, not-yet-captured argument.
    if (parameter_instruction(instruction)) return true;
    if (instruction.opcode == Opcode::AddWithCarry || instruction.opcode == Opcode::SubWithBorrow)
        return true;
    if (instruction.kind != machine::InstructionKind::Target ||
        instruction.may_store ||
        instruction.has_side_effects || instruction.patch) {
        return true;
    }
    if (instruction.opcode == Opcode::Phi ||
        instruction.opcode == Opcode::Fphi ||
        instruction.opcode == Opcode::Vphi ||
        has_property(instruction.opcode, OpcodeProperty::Floating) ||
        division_or_high_product(instruction.opcode)) {
        return true;
    }
    return false;
}

unsigned MachineLowerer::volatile_integer_colors() const {
    const auto* abi = abi_model(current_.abi);
    return static_cast<unsigned>(std::ranges::count_if(ordinary_integer_names, [&](auto name) {
        return current_function_may_clobber(*find_register_view(name)) &&
            (!abi || !register_reserved(subtarget_.target(), options_, *abi, name));
    }));
}

std::optional<unsigned> MachineLowerer::scheduling_bank(machine::Register reg) const {
    if (reg.kind != machine::RegisterKind::Virtual) return std::nullopt;
    switch (current_.virtual_register_classes[reg.id]) {
    case machine::VirtualRegisterClass::Integer:
        if (reg.mode.bits <= 64) return 0;
        break;
    case machine::VirtualRegisterClass::Floating:
        if (reg.mode.bits <= 64) return 1;
        break;
    case machine::VirtualRegisterClass::Vector:
        return 1;
    default:
        break;
    }
    return std::nullopt;
}

void MachineLowerer::schedule_region(std::vector<machine::Instruction>& instructions,
                     std::size_t begin, std::size_t end,
                     machine::BlockId owner, const native::LiveSet& live_out,
                     bool favor_integer_copy, std::vector<RegionReads>& reads) {
    const auto count = end - begin;
    if (count < 2) return;
    std::unordered_map<std::uint32_t, std::uint32_t>
        backedge_phi_sources;
    if (options_.schedule_insns && options_.expensive_optimizations &&
        options_.optimize_for == OptimizationGoal::Speed) {
        const auto reaches_owner = [&](machine::BlockId start) {
            std::vector<machine::BlockId> pending{start};
            std::unordered_set<std::uint32_t> visited;
            while (!pending.empty()) {
                const auto block = pending.back();
                pending.pop_back();
                if (block == owner) return true;
                if (!visited.insert(block.value).second) continue;
                for (const auto successor :
                     current_.blocks.at(block.value).successors) {
                    pending.push_back(successor);
                }
            }
            return false;
        };
        for (const auto successor :
             current_.blocks.at(owner.value).successors) {
            if (!reaches_owner(successor)) continue;
            for (const auto& phi :
                 current_.blocks.at(successor.value).instructions) {
                if ((phi.opcode != Opcode::Phi &&
                     phi.opcode != Opcode::Fphi &&
                     phi.opcode != Opcode::Vphi) ||
                    phi.defs.size() != 1 ||
                    phi.defs.front().kind !=
                        machine::RegisterKind::Virtual) {
                    continue;
                }
                for (std::size_t operand = 0;
                     operand + 1 < phi.operands.size(); operand += 2) {
                    const auto* edge =
                        std::get_if<machine::BlockOperand>(
                            &phi.operands[operand]);
                    const auto* source =
                        std::get_if<machine::RegisterOperand>(
                            &phi.operands[operand + 1]);
                    if (edge && source && edge->target == owner &&
                        source->value.kind ==
                            machine::RegisterKind::Virtual) {
                        backedge_phi_sources.emplace(
                            source->value.id,
                            phi.defs.front().id);
                    }
                }
            }
        }
    }
    std::unordered_map<std::uint32_t, std::size_t> definition;
    for (std::size_t index = 0; index < count; ++index) {
        for (const auto& reg : instructions[begin + index].uses)
            if (reg.kind == machine::RegisterKind::Virtual) reads[reg.id] = {};
        for (const auto& reg : instructions[begin + index].defs) {
            if (reg.kind == machine::RegisterKind::Virtual) {
                reads[reg.id] = {};
                definition.emplace(reg.id, index);
            }
        }
    }
    std::vector<std::vector<std::size_t>> successors(count);
    std::vector<std::size_t> indegree(count);
    // Pressure changes on the last reading instruction, but a copy
    // bonus requires a single operand. Count repeated inputs both ways.
    const auto each_input = [&](std::size_t index, auto visit) {
        const auto& uses = instructions[begin + index].uses;
        for (std::size_t i = 0; i < uses.size(); ++i) {
            const auto reg = uses[i];
            if (reg.kind != machine::RegisterKind::Virtual) continue;
            const bool first = std::ranges::none_of(std::span(uses).first(i),
                [&](machine::Register other) {
                    return other.kind == reg.kind && other.id == reg.id;
                });
            visit(reg, reads[reg.id], first);
        }
    };
    for (std::size_t index = 0; index < count; ++index) {
        std::unordered_set<std::size_t> dependencies;
        each_input(index, [&](machine::Register reg, RegionReads& input, bool first) {
            ++input.uses;
            if (!first) return;
            ++input.readers;
            input.reader_xor ^= index;
            const auto found = definition.find(reg.id);
            if (found != definition.end() && found->second != index)
                dependencies.insert(found->second);
        });
        indegree[index] = dependencies.size();
        for (const auto dependency : dependencies) {
            successors[dependency].push_back(index);
        }
    }
    // Allocation normally coalesces a phi with its backedge update.  Add
    // the corresponding anti-dependencies before scheduling so the update
    // stays after every use of the current iteration's value, even though
    // those are distinct SSA names at this layer.  This permits ordinary
    // loads to join the scheduling region without sacrificing that
    // destructive-update coalescing.
    for (const auto& [update_value, phi_value] :
         backedge_phi_sources) {
        const auto update = definition.find(update_value);
        if (update == definition.end()) continue;
        // A zero-extended dword may share the PHI's register.
        std::unordered_set<std::uint32_t> current{phi_value};
        for (std::size_t index = 0; index < count; ++index) {
            const auto& value = instructions[begin + index];
            if (value.opcode == Opcode::Zext && value.defs.size() == 1 &&
                value.uses.size() == 1 &&
                value.uses.front().kind == machine::RegisterKind::Virtual &&
                value.uses.front().id == phi_value &&
                value.uses.front().mode.bits == 32 &&
                value.defs.front().mode.bits == 64 &&
                value.defs.front().kind == machine::RegisterKind::Virtual) {
                current.insert(value.defs.front().id);
            }
        }
        for (std::size_t index = 0; index < count; ++index) {
            if (index >= update->second ||
                std::none_of(
                    instructions[begin + index].uses.begin(),
                    instructions[begin + index].uses.end(),
                    [&](machine::Register use) {
                        return use.kind ==
                                   machine::RegisterKind::Virtual &&
                               current.contains(use.id);
                    }) ||
                std::find(successors[index].begin(),
                          successors[index].end(), update->second) !=
                    successors[index].end()) {
                continue;
            }
            successors[index].push_back(update->second);
            ++indegree[update->second];
        }
    }
    const auto estimated_latency = [&](const machine::Instruction& value) {
        // Model a cache hit as a multi-cycle operation so the list
        // scheduler starts independent loads before consuming either
        // result.  The exact hardware latency varies, but four cycles is
        // a useful dependency-ordering estimate on every supported
        // x86-64 tuning profile; a memory operand has no instruction of
        // its own to cost.
        if (value.may_load) return cache_hit_latency;
        if (value.opcode == Opcode::Mul) {
            const auto bits = value.defs.empty()
                ? 64U : value.defs.front().mode.bits;
            return subtarget_.latency(
                bits == 64 ? Instruction::Imulq
                : bits == 16 ? Instruction::Imulw : Instruction::Imull);
        }
        if (value.opcode == Opcode::LabelAddress ||
            value.opcode == Opcode::StackAddress ||
            value.opcode == Opcode::GlobalAddress ||
            value.opcode == Opcode::IndexedAddress) {
            return subtarget_.latency(Instruction::Leaq);
        }
        if (value.opcode == Opcode::HighBit) {
            const bool wide = value.uses.front().mode.bits == 64;
            return subtarget_.latency(wide ? Instruction::Bsrq : Instruction::Bsrl) +
                   subtarget_.latency(wide ? Instruction::Cmovneq : Instruction::Cmovnel);
        }
        if ((value.opcode == Opcode::Clz || value.opcode == Opcode::Ctz ||
             value.opcode == Opcode::Popcount) && !value.uses.empty()) {
            unsigned total{};
            for (const auto id : x86_64::bit_operation_instructions(
                     subtarget_,
                     value.opcode == Opcode::Clz
                         ? CostedBitOperation::CountLeadingZeros
                     : value.opcode == Opcode::Ctz
                         ? CostedBitOperation::CountTrailingZeros
                         : CostedBitOperation::PopulationCount,
                     value.uses.front().mode.bits)) {
                total += subtarget_.latency(id);
            }
            return std::max(total, 1U);
        }
        return 1U;
    };
    std::vector<unsigned> critical_height(count);
    for (std::size_t index = count; index-- > 0;) {
        unsigned successor_height{};
        for (const auto successor : successors[index]) {
            successor_height = std::max(successor_height,
                                        critical_height[successor]);
        }
        critical_height[index] =
            estimated_latency(instructions[begin + index]) +
            successor_height;
    }

    // For a masked select, schedule the false-value dependency chain
    // before the true chain when possible. Integer if-conversion normally
    // coalesces the false value with the result; finishing its flag-
    // clobbering arithmetic first lets late emission place TEST ahead of
    // a flag-preserving LEA chain and hide the flags-to-CMOV latency.
    std::vector<bool> prefer_early(count);
    if (options_.schedule_insns && options_.expensive_optimizations &&
        options_.optimize_for == OptimizationGoal::Speed) {
        // A definition carried from this block into a phi on a genuine
        // backedge is next-iteration setup.  Once its current-iteration
        // uses have completed, start it ahead of an independent latency
        // chain so address/count recurrences are ready at the next loop
        // entry.  Forward merge phis are deliberately excluded.
        for (std::size_t index = 0; index < count; ++index) {
            if (std::any_of(
                    instructions[begin + index].defs.begin(),
                    instructions[begin + index].defs.end(),
                    [&](machine::Register reg) {
                        return reg.kind ==
                                   machine::RegisterKind::Virtual &&
                               backedge_phi_sources.contains(reg.id);
                    })) {
                prefer_early[index] = true;
            }
        }
        for (std::size_t index = 0; index < count; ++index) {
            const auto& selection = instructions[begin + index];
            if (selection.opcode != Opcode::Select ||
                !has_property(selection.condition_predicate,
                              OpcodeProperty::Test) ||
                selection.uses.size() < 3) {
                continue;
            }
            const auto falsity = selection.uses.back();
            if (falsity.kind != machine::RegisterKind::Virtual) continue;
            const auto root = definition.find(falsity.id);
            if (root == definition.end()) continue;
            std::vector<std::size_t> pending{root->second};
            while (!pending.empty()) {
                const auto candidate = pending.back();
                pending.pop_back();
                if (candidate == index || prefer_early[candidate]) {
                    continue;
                }
                prefer_early[candidate] = true;
                for (const auto use :
                     instructions[begin + candidate].uses) {
                    if (use.kind != machine::RegisterKind::Virtual) {
                        continue;
                    }
                    const auto producer = definition.find(use.id);
                    if (producer != definition.end() &&
                        producer->second != index) {
                        pending.push_back(producer->second);
                    }
                }
            }
        }
    }

    std::vector<std::size_t> order;
    order.reserve(count);
    // A dependent cannot have issued yet. Walk only successors and
    // remember subgraphs already proved free of this source.
    std::vector<std::optional<machine::Register>> absent(count);
    std::vector<std::size_t> visited(count);
    std::size_t search{};
    std::vector<std::size_t> pending;
    const auto dependent_read = [&](std::size_t index, machine::Register source) {
        ++search;
        pending.clear();
        pending.push_back(index);
        for (std::size_t i = 0; i < pending.size(); ++i) {
            for (const auto next : successors[pending[i]]) {
                if (visited[next] == search || absent[next] == source) continue;
                visited[next] = search;
                const auto& uses = instructions[begin + next].uses;
                if (std::ranges::find(uses, source) != uses.end()) return true;
                pending.push_back(next);
            }
        }
        for (const auto node : pending)
            if (node != index) absent[node] = source;
        return false;
    };
    const bool compact_schedule =
        options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    // Whether every read of a register still to come lies in this
    // region: none in other blocks, PHIs included, or after the region.
    const auto dies_in_region = [&](machine::Register reg) {
        if (reg.kind != machine::RegisterKind::Virtual) return false;
        const auto found = block_reads_.find(reg.id);
        return found != block_reads_.end() &&
               reg.id < function_uses_.size() &&
               function_uses_[reg.id] == found->second.count &&
               found->second.last < end;
    };
    // Use the allocator's ordinary GPR and SIMD colors, leaving its
    // scratch registers free. Above that budget the original order's
    // peak bounds a region that already has pressure.
    BankPressure pressure{};
    auto live = live_out;
    live.each([&](std::size_t id) {
        const auto reg = machine::Register::virtual_register(
            {static_cast<std::uint32_t>(id)}, current_.virtual_registers[id]);
        if (const auto bank = scheduling_bank(reg)) ++pressure[*bank];
    });
    // Equal peaks can hide very different spill costs. Bound the
    // sustained excess only where even adding RAX, RCX and RBP to
    // the ordinary colors cannot cover all live integer values.
    const auto excess = [&] {
        constexpr unsigned capacity = ordinary_bank_colors[0] + 3;
        return pressure[0] > capacity ? pressure[0] - capacity : 0U;
    };
    std::uint64_t excess_budget{};
    auto limit = ordinary_bank_colors;
    const auto record_peak = [&] {
        for (std::size_t bank = 0; bank < limit.size(); ++bank)
            limit[bank] = std::max(limit[bank], pressure[bank]);
    };
    record_peak();
    for (std::size_t i = end; i > begin; --i) {
        const auto& instruction = instructions[i - 1];
        for (const auto reg : instruction.defs) {
            if (const auto bank = scheduling_bank(reg); bank && live.contains(reg.id)) {
                live.erase(reg.id);
                --pressure[*bank];
            }
        }
        for (const auto reg : instruction.uses) {
            if (const auto bank = scheduling_bank(reg); bank && !live.contains(reg.id)) {
                live.insert(reg.id);
                ++pressure[*bank];
            }
        }
        record_peak();
        if (i - 1 != begin) excess_budget += excess();
    }
    // Nodes with equal pressure changes and copy discounts keep the
    // same order at any pressure. Only compare their queue heads.
    using Delta = std::array<int, 2>;
    struct Ready {
        Delta delta;
        std::optional<unsigned> discount;
        // Higher score, then earlier original position. A new entry
        // supersedes the old one when an input becomes a last use.
        std::priority_queue<std::tuple<int, std::size_t, unsigned>> nodes;
    };
    std::vector<Ready> ready;
    std::vector<unsigned> revision(count);
    const auto enqueue = [&](std::size_t index) {
        const auto& candidate = instructions[begin + index];
        Delta delta{};
        each_input(index, [&](machine::Register reg, const RegionReads& input, bool first) {
            if (first && input.readers == 1 && !live_out.contains(reg.id))
                if (const auto bank = scheduling_bank(reg)) --delta[*bank];
        });
        for (const auto reg : candidate.defs) {
            if (const auto bank = scheduling_bank(reg); bank &&
                (live_out.contains(reg.id) || reads[reg.id].uses))
                ++delta[*bank];
        }
        std::optional<unsigned> discount;
        // Advance the longest remaining dependency chain, then use
        // last-use pressure as the tie breaker.  This is deliberately
        // a target-local heuristic: Machine IR itself carries no
        // architecture latency table.
        int score = static_cast<int>(
                        critical_height[index] *
                        (compact_schedule ? 2U : 8U)) -
                    static_cast<int>(candidate.defs.size()) *
                        (compact_schedule ? 2 : 1);
        const auto candidate_base =
            binary_base_opcode(candidate.opcode);
        const bool destructive_update =
            candidate.opcode == Opcode::Neg ||
            candidate.opcode == Opcode::Not ||
            candidate_base == Opcode::Add ||
            candidate_base == Opcode::Sub ||
            candidate_base == Opcode::Mul ||
            candidate_base == Opcode::And ||
            candidate_base == Opcode::Or ||
            candidate_base == Opcode::Xor ||
            candidate_base == Opcode::Shl ||
            candidate_base == Opcode::ShrS ||
            candidate_base == Opcode::ShrU ||
            candidate_base == Opcode::Rotl ||
            candidate_base == Opcode::Rotr;
        if (compact_schedule && destructive_update &&
            !candidate.defs.empty() && !candidate.uses.empty()) {
            const auto source = candidate.uses.front();
            if (source.kind == machine::RegisterKind::Virtual &&
                source.id < reads.size() &&
                reads[source.id].uses > 1) {
                // Keep the old value alive only until its other uses
                // have run.  The update can then coalesce with that
                // source instead of needing a temporary register and
                // an extra move in a two-address instruction set.
                score -= 32;
            }
        }
        if (!compact_schedule) {
            // Overwriting a source that later operations of the
            // region still read costs a copy, which running them
            // first avoids unless one of them needs this result.
            bool reusable_now = false;
            bool reusable_later = false;
            for (const auto& source : overwritten_sources(candidate)) {
                if (!dies_in_region(source)) continue;
                if (reads[source.id].uses <= 1) {
                    reusable_now = true;
                    continue;
                }
                reusable_later |= !dependent_read(index, source);
            }
            // Saving a destructive copy is secondary to releasing
            // a register when this bank has reached its capacity.
            const auto bank = candidate.defs.empty() ? std::nullopt
                : scheduling_bank(candidate.defs.front());
            if (reusable_later && !reusable_now) {
                score -= 32;
                if (bank && delta[*bank] <= 0) discount = *bank;
            }
        }
        if (prefer_early[index]) {
            // An early cursor advance keeps both addresses live,
            // forcing a copy at the backedge. Wait for the last
            // load or the store that ends the scheduling region.
            const auto advances_cursor = [&] {
                if ((candidate.opcode != Opcode::AddImm && candidate.opcode != Opcode::SubImm) ||
                    candidate.defs.size() != 1 || candidate.uses.size() != 1 ||
                    candidate.uses.front().kind != machine::RegisterKind::Virtual) return false;
                const auto source = candidate.uses.front();
                const auto phi = backedge_phi_sources.find(candidate.defs.front().id);
                if (phi == backedge_phi_sources.end() || phi->second != source.id) return false;
                const auto last = block_reads_.at(source.id).last;
                if (last <= begin + index || last > end) return false;
                const auto& access = instructions[last];
                return (access.opcode == Opcode::PointerLoad || access.opcode == Opcode::PointerStore) &&
                       !access.uses.empty() && access.uses.front() == source &&
                       (last == end || reads[source.id].readers > 1);
            };
            if (!advances_cursor()) score += 64;
        }
        for (const auto& use : candidate.uses) {
            if (use.kind == machine::RegisterKind::Virtual &&
                use.id < reads.size() &&
                reads[use.id].uses == 1 &&
                definition.contains(use.id)) {
                score += compact_schedule ? 16 : 4;
            }
        }
        if (candidate.opcode == Opcode::Constant ||
            candidate.opcode == Opcode::LabelAddress ||
            candidate.opcode == Opcode::StackAddress ||
            candidate.opcode == Opcode::GlobalAddress) {
            score -= 2;
        }
        auto group = std::ranges::find_if(ready, [&](const Ready& q) {
            return q.delta == delta && q.discount == discount;
        });
        if (group == ready.end()) {
            ready.push_back({delta, discount, {}});
            group = std::prev(ready.end());
        }
        group->nodes.emplace(score, count - index, ++revision[index]);
    };
    for (std::size_t index = 0; index < count; ++index)
        if (!indegree[index]) enqueue(index);
    while (order.size() != count) {
        std::optional<std::size_t> best;
        BankPressure best_pressure{};
        int best_score = std::numeric_limits<int>::min();
        for (auto& [delta, discount, nodes] : ready) {
            while (!nodes.empty()) {
                const auto& [score, position, stamp] = nodes.top();
                if (revision[count - position] == stamp) break;
                nodes.pop();
            }
            if (nodes.empty()) continue;
            const BankPressure next{pressure[0] + static_cast<unsigned>(delta[0]),
                                    pressure[1] + static_cast<unsigned>(delta[1])};
            if (next[0] > limit[0] || next[1] > limit[1]) continue;
            auto [score, position, stamp] = nodes.top();
            const auto index = count - position;
            if (discount && pressure[*discount] >= ordinary_bank_colors[*discount]) {
                // At capacity a copy only breaks a pressure-neutral tie.
                score += 32;
                if (!optimizing_for_size(options_) && (*discount != 0 || favor_integer_copy) &&
                    delta[*discount] == 0) --score;
            }
            if (!best || score > best_score || (score == best_score && index < *best)) {
                best = index;
                best_pressure = next;
                best_score = score;
            }
        }
        // A greedy prefix can make every ready instruction too
        // expensive. Keep the original order in that case.
        if (!best) return;
        pressure = best_pressure;
        if (options_.optimize_for == OptimizationGoal::Speed &&
            order.size() + 1 < count) {
            const auto cost = excess();
            if (cost > excess_budget) return;
            excess_budget -= cost;
        }
        ++revision[*best];
        order.push_back(*best);
        each_input(*best, [&](machine::Register, RegionReads& input, bool first) {
            --input.uses;
            if (!first) return;
            input.reader_xor ^= *best;
            --input.readers;
        });
        // XOR leaves the identity of the sole remaining reader.
        each_input(*best, [&](machine::Register, const RegionReads& input, bool first) {
            if (first && input.readers == 1 && !indegree[input.reader_xor])
                enqueue(input.reader_xor);
        });
        for (const auto successor : successors[*best])
            if (--indegree[successor] == 0) enqueue(successor);
    }
    bool changed = false;
    for (std::size_t index = 0; index < count; ++index) {
        changed = changed || order[index] != index;
    }
    if (!changed) return;
    std::vector<machine::Instruction> scheduled;
    scheduled.reserve(count);
    for (const auto index : order) {
        scheduled.push_back(std::move(instructions[begin + index]));
    }
    std::move(scheduled.begin(), scheduled.end(),
              instructions.begin() + static_cast<std::ptrdiff_t>(begin));
}

// The register inputs that the emitted form of a scalar integer
// operation may overwrite with its result: the register input of a
// memory form, the left operand of SUB, an immediate logical operation,
// a shift, a rotate, NEG, or NOT, and either operand of a commutative
// register operation. LEA, IMUL's immediate form, RORX, and the BMI2
// shifts write another register instead.
std::vector<machine::Register> MachineLowerer::overwritten_sources(
    const machine::Instruction& value) const {
    if (value.kind != machine::InstructionKind::Target ||
        value.defs.size() != 1 || value.uses.empty() ||
        value.defs.front().mode.bits > 64 ||
        has_property(value.opcode, OpcodeProperty::Floating) ||
        has_property(value.opcode, OpcodeProperty::Vector)) {
        return {};
    }
    const auto opcode = value.opcode;
    const auto bits = value.defs.front().mode.bits;
    if (has_property(opcode, OpcodeProperty::Comparison) ||
        has_property(opcode, OpcodeProperty::Test)) {
        return {};
    }
    if (has_property(opcode, OpcodeProperty::Memory)) {
        return {value.uses.front()};
    }
    if (opcode == Opcode::Neg || opcode == Opcode::Not || opcode == Opcode::Bswap ||
        opcode == Opcode::Sub || opcode == Opcode::AndImm ||
        opcode == Opcode::OrImm || opcode == Opcode::XorImm ||
        opcode == Opcode::ShlImm || opcode == Opcode::ShrUImm ||
        opcode == Opcode::ShrSImm ||
        ((opcode == Opcode::AddImm || opcode == Opcode::SubImm) &&
         bits < 32)) {
        return {value.uses.front()};
    }
    if (opcode == Opcode::RotlImm || opcode == Opcode::RotrImm) {
        const bool rorx = options_.peephole2 && (bits == 32 || bits == 64) &&
            subtarget_.has_feature(Feature::Bmi2) &&
            subtarget_.has_instruction(bits == 64 ? Instruction::Rorxq
                                                  : Instruction::Rorxl);
        if (rorx) return {};
        return {value.uses.front()};
    }
    if (opcode == Opcode::Rotl || opcode == Opcode::Rotr ||
        ((opcode == Opcode::Shl || opcode == Opcode::ShrU ||
          opcode == Opcode::ShrS) &&
         (bits < 32 || !selects_bmi2_shifts(subtarget_)))) {
        return {value.uses.front()};
    }
    if ((opcode == Opcode::And || opcode == Opcode::Or ||
         opcode == Opcode::Xor || opcode == Opcode::Mul ||
         (opcode == Opcode::Add && bits < 32)) &&
        value.uses.size() == 2) {
        return {value.uses[0], value.uses[1]};
    }
    return {};
}

void MachineLowerer::schedule_blocks() {
    if (!options_.schedule_insns) return;
    // A fresh preserved color needs a save and a restore. When these
    // colors dominate the ordinary bank, a possible one-move saving
    // does not justify disturbing pressure-neutral integer live ranges.
    const bool favor_integer_copy = volatile_integer_colors() * 2 > ordinary_bank_colors[0];
    function_uses_.assign(current_.virtual_registers.size(), 0);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& reg : instruction.uses) {
                if (reg.kind == machine::RegisterKind::Virtual &&
                    reg.id < function_uses_.size()) {
                    ++function_uses_[reg.id];
                }
            }
        }
    }
    const auto identity = [&](machine::Register reg) -> std::optional<std::size_t> {
        if (scheduling_bank(reg)) return reg.id;
        return std::nullopt;
    };
    const auto liveness = native::compute_liveness(
        current_, current_.virtual_registers.size(), identity, phi_instruction);
    std::vector<RegionReads> region_reads(current_.virtual_registers.size());
    for (auto& block : current_.blocks) {
        block_reads_.clear();
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            // A PHI reads its inputs on the edges into the block.
            const auto opcode = block.instructions[index].opcode;
            if (opcode == Opcode::Phi || opcode == Opcode::Fphi ||
                opcode == Opcode::Vphi) {
                continue;
            }
            for (const auto& reg : block.instructions[index].uses) {
                if (reg.kind != machine::RegisterKind::Virtual) continue;
                auto& reads = block_reads_[reg.id];
                ++reads.count;
                reads.last = index;
            }
        }
        std::vector<std::pair<std::size_t, std::size_t>> regions;
        for (std::size_t begin = 0; begin < block.instructions.size();) {
            if (scheduling_barrier(block.instructions[begin])) {
                ++begin;
                continue;
            }
            auto end = begin + 1;
            while (end < block.instructions.size() &&
                   !scheduling_barrier(block.instructions[end])) {
                ++end;
            }
            if (end - begin > 1) regions.emplace_back(begin, end);
            begin = end;
        }
        if (regions.empty()) continue;
        std::vector<native::LiveSet> exits(regions.size());
        auto next_region = regions.size();
        native::walk_liveness(block, liveness.blocks[liveness.index(block.id)],
            identity, phi_instruction, [&](std::size_t i, const auto&, const auto& after) {
                if (next_region != 0 && i + 1 == regions[next_region - 1].second)
                    exits[--next_region] = after;
            });
        for (std::size_t i = 0; i < regions.size(); ++i) {
            const auto [begin, end] = regions[i];
            schedule_region(block.instructions, begin, end, block.id, exits[i],
                            favor_integer_copy, region_reads);
        }
        // A store ends a scheduling region. Place an independent
        // cursor advance after the store through its old address so
        // the backedge can reuse the register of the incoming phi.
        auto& code = block.instructions;
        for (std::size_t i = 1; i < code.size(); ++i) {
            const auto& store = code[i];
            if (store.opcode != Opcode::PointerStore || store.uses.size() != 2 ||
                store.patch || store.uses[0].kind != machine::RegisterKind::Virtual) continue;
            for (auto j = i; j != 0; ) {
                const auto& step = code[--j];
                if ((step.opcode != Opcode::AddImm && step.opcode != Opcode::SubImm) ||
                    step.defs.size() != 1 || step.uses.size() != 1 ||
                    step.defs[0].kind != machine::RegisterKind::Virtual ||
                    step.defs[0].mode != machine::i64 || scheduling_barrier(step) ||
                    step.defs[0] == store.uses[0] || step.defs[0] == store.uses[1]) break;
                if (step.uses[0] != store.uses[0]) continue;
                if (std::ranges::any_of(code, [&](const auto& phi) {
                        return phi.opcode == Opcode::Phi && phi.defs.front() == store.uses[0];
                    })) {
                    const auto at = code.begin() + static_cast<std::ptrdiff_t>(i);
                    std::rotate(code.begin() + static_cast<std::ptrdiff_t>(j), at, at + 1);
                }
                break;
            }
        }
    }
}

void MachineLowerer::cluster_shared_compare_selects() {
    if (!options_.compare_select_fusion || !options_.schedule_insns ||
        options_.optimize_for != OptimizationGoal::Speed) {
        return;
    }
    for (auto& block : current_.blocks) {
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t later = 1; later < block.instructions.size();
                 ++later) {
                const auto& last = block.instructions[later];
                if (last.opcode != Opcode::Select ||
                    last.condition_predicate.empty()) {
                    continue;
                }
                if (later < 2) continue;
                for (std::size_t earlier = later - 1; earlier-- > 0;) {
                    const auto& first = block.instructions[earlier];
                    if (!same_fused_select_condition(first, last) ||
                        first.defs.size() != 1 ||
                        first.defs.front().kind !=
                            machine::RegisterKind::Virtual) {
                        continue;
                    }
                    const auto result = first.defs.front();
                    const bool safe = std::all_of(
                        block.instructions.begin() +
                            static_cast<std::ptrdiff_t>(earlier + 1),
                        block.instructions.begin() +
                            static_cast<std::ptrdiff_t>(later),
                        [&](const machine::Instruction& instruction) {
                            if (instruction.kind !=
                                    machine::InstructionKind::Target ||
                                instruction.opcode == Opcode::Select ||
                                instruction.patch ||
                                instruction.has_side_effects ||
                                instruction.may_load ||
                                instruction.may_store ||
                                !instruction.clobbers.empty() ||
                                !instruction.live_across_call.empty()) {
                                return false;
                            }
                            const auto virtual_register =
                                [](machine::Register value) {
                                    return value.kind ==
                                           machine::RegisterKind::Virtual;
                                };
                            return std::all_of(instruction.defs.begin(),
                                               instruction.defs.end(),
                                               virtual_register) &&
                                   std::all_of(instruction.uses.begin(),
                                               instruction.uses.end(),
                                               virtual_register) &&
                                   std::find(instruction.uses.begin(),
                                             instruction.uses.end(),
                                             result) ==
                                       instruction.uses.end();
                        });
                    if (!safe) continue;

                    auto selection = std::move(block.instructions[earlier]);
                    block.instructions.erase(
                        block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(earlier));
                    block.instructions.insert(
                        block.instructions.begin() +
                            static_cast<std::ptrdiff_t>(later - 1),
                        std::move(selection));
                    changed = true;
                    break;
                }
                if (changed) break;
            }
        }
    }
}

// A block entered only from a branch at its predecessor's end joins that
// predecessor, so scheduling and flag reuse see both as one block.
void MachineLowerer::merge_linear_blocks() {
    if (!options_.machine_combine) return;
    (void)native::merge_linear_blocks(
        current_,
        [](const machine::Instruction& value) {
            return value.opcode == Opcode::Phi || value.opcode == Opcode::Fphi ||
                   value.opcode == Opcode::Vphi;
        },
        [&](machine::BlockId block) {
            return std::any_of(
                current_.labels.begin(), current_.labels.end(),
                [&](const machine::Function::LocalLabel& label) {
                    return label.block == block;
                });
        });
}

// An integer constant that a loop materializes on every pass moves to
// the loop's preheader while the loop's values leave it a register,
// unless every read overwrites it, which keeps a copy in the loop.
void MachineLowerer::hoist_loop_constants() {
    if (!options_.move_loop_invariants || !allocates_registers()) return;
    const auto phi = [](const machine::Instruction& value) {
        return value.opcode == Opcode::Phi || value.opcode == Opcode::Fphi ||
               value.opcode == Opcode::Vphi;
    };
    // AVX conversions copy unused upper lanes from an independent
    // operand. Give loop motion and coloring a zero it can keep there.
    const auto conversion = [](const machine::Instruction& op) {
        if (op.opcode != Opcode::Sitofp && op.opcode != Opcode::Uitofp) return false;
        const auto bits = op.uses.front().mode.bits;
        return (bits == 32 || (bits == 64 && op.opcode == Opcode::Sitofp)) &&
               (op.defs.front().mode.bits == 32 || op.defs.front().mode.bits == 64);
    };
    if (subtarget_.has_feature(Feature::Avx) && options_.optimize_for == OptimizationGoal::Speed &&
        std::ranges::any_of(current_.blocks, [&](const auto& b) {
            return std::ranges::any_of(b.instructions, conversion);
        })) {
        const auto depths = native::loop_depths(current_);
        for (auto& block : current_.blocks) {
            if (!depths[block.id.value] || !std::ranges::any_of(block.instructions, conversion)) continue;
            std::vector<machine::Instruction> code;
            code.reserve(block.instructions.size());
            for (auto& op : block.instructions) {
                if (conversion(op)) {
                    auto zero = target_instruction(Opcode::ScalarClearFloat, op.location);
                    zero.take_debug_place(op);
                    zero.inline_site = op.inline_site;
                    const auto reg = scalar_temporary(machine::i32, op.location,
                                                      machine::VirtualRegisterClass::Floating);
                    zero.defs = {reg};
                    code.push_back(std::move(zero));
                    op.uses.push_back(reg);
                    op.operands.push_back(register_operand(reg));
                }
                code.push_back(std::move(op));
            }
            block.instructions = std::move(code);
        }
    }
    std::vector<bool> kept_read(current_.virtual_registers.size());
    std::unordered_set<unsigned> indices;
    for (const auto& block : current_.blocks) {
        for (const auto& value : block.instructions) {
            if (phi(value)) continue;
            if (value.opcode == Opcode::VshuffleBytes || value.opcode == Opcode::VpermuteLanes)
                for (auto input : value.uses)
                    if (input.kind == machine::RegisterKind::Virtual) indices.insert(input.id);
            const auto overwritten = overwritten_sources(value);
            for (const auto& use : value.uses) {
                if (use.kind != machine::RegisterKind::Virtual ||
                    use.id >= kept_read.size()) {
                    continue;
                }
                if (overwritten.size() != 1 || overwritten.front() != use) {
                    kept_read[use.id] = true;
                }
            }
        }
    }
    native::LoopConstantPolicy policy;
    policy.is_constant = [&](const machine::Instruction& value) {
        if (value.opcode == Opcode::Vconstant && value.defs.size() == 1 &&
            options_.optimize_for == OptimizationGoal::Speed && indices.contains(value.defs.front().id))
            return true;
        return (value.opcode == Opcode::Constant || value.opcode == Opcode::ScalarClearFloat) &&
               value.defs.size() == 1 && value.defs.front().mode.bits <= 64 && value.clobbers.empty() &&
               value.defs.front().kind == machine::RegisterKind::Virtual &&
               value.defs.front().id < kept_read.size() &&
               kept_read[value.defs.front().id];
    };
    policy.is_phi = phi;
    policy.bank = [&](const machine::Register& value) -> std::optional<unsigned> {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= current_.virtual_register_classes.size()) {
            return std::nullopt;
        }
        switch (current_.virtual_register_classes[value.id]) {
        case machine::VirtualRegisterClass::Integer:
            if (value.mode.bits <= 64) return 0U;
            return std::nullopt;
        case machine::VirtualRegisterClass::Floating:
        case machine::VirtualRegisterClass::Vector:
            return 1U;
        default:
            return std::nullopt;
        }
    };
    // Twelve general and thirteen SSE colors, with headroom for the
    // registers that expansions stage through.
    policy.capacity = {9U, 11U};
    policy.colors.assign(ordinary_bank_colors.begin(), ordinary_bank_colors.end());
    if (options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize) {
        // Extending a materialization to the preheader saves no bytes
        // if it introduces a preserved register with a push and pop.
        policy.colors[0] = volatile_integer_colors();
        policy.capacity[0] = policy.colors[0] > 3 ? policy.colors[0] - 3 : 0;
    }
    (void)native::hoist_loop_constants(current_, policy);
}

void MachineLowerer::schedule_block_layout() {
    if (!options_.reorder_blocks) return;
    // Forming chains can move a conditional fallthrough anywhere in
    // the function. A guarded arm may then execute work on its bypass
    // or require an out-of-line PHI copy. Its two transfers alone
    // describe the cost only when neither transformation can intervene.
    const bool price_guarded_arms =
        options_.optimize_for == OptimizationGoal::Speed &&
        !(options_.schedule_insns2 && options_.expensive_optimizations) &&
        std::ranges::none_of(current_.blocks, [](const auto& block) {
            return std::ranges::any_of(block.instructions, phi_instruction);
        });
    // An unweighted chain of guards otherwise falls through into
    // each early return. Keep testing on the straight path when
    // only this branch can enter the next test.
    const auto continue_guards = [&](const machine::Block& block, const EdgeCounts& odds)
        -> std::optional<machine::BlockId> {
        using Kind = machine::InstructionKind;
        if (options_.optimize_for != OptimizationGoal::Speed || block.successors.size() != 2 ||
            block.sampled_executions() || block.instructions.empty() ||
            block.instructions.back().kind != Kind::ConditionalBranch ||
            native::edge_probability(odds, block.id.value, block.successors[0].value) != branch_certain / 2)
            return std::nullopt;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& exit = current_.blocks[block.successors[i].value];
            const auto& next = current_.blocks[block.successors[1 - i].value];
            const auto& code = exit.instructions;
            if ((code.size() == 2 || (code.size() == 3 && fixed_register_copy(code[1]))) &&
                code.front().opcode == Opcode::Constant && code.back().kind == Kind::Return &&
                next.predecessors.size() == 1 &&
                !next.cold && !next.instructions.empty() &&
                next.instructions.back().kind == Kind::ConditionalBranch)
                return next.id;
        }
        return std::nullopt;
    };
    const bool naked = hir_.function(current_.source).naked;
    const native::DispatchPaths dispatches(current_, native::dispatch_budget(current_, subtarget_, options_), phi_instruction);
    (void)native::schedule_block_layout(current_, options_.optimize_for, {
        .keeps_place = [&](machine::BlockId block) {
            return naked && std::any_of(
                current_.labels.begin(), current_.labels.end(),
                [&](const machine::Function::LocalLabel& label) {
                    return label.block == block;
                });
        },
        .preferred_fallthrough = continue_guards,
        .price_guarded_arms = price_guarded_arms,
        .dispatches = &dispatches,
    });
    rotate_guarded_loop_paths();
}

// In a join/test/body chain, let the body's direct edge to the join fall
// through. Retain the loop test as the conditional back edge.
void MachineLowerer::rotate_guarded_loop_paths() {
    if (options_.optimize_for != OptimizationGoal::Speed || !options_.schedule_insns2 ||
        !options_.expensive_optimizations || !options_.cprop_registers ||
        !current_.labels.empty() || current_.layout.size() < 5) return;

    const auto issue = [&](std::string_view mnemonic) {
        const auto id = find_instruction_cost(subtarget_.target(), mnemonic);
        return id ? subtarget_.instruction_cost(*id).issue : 1U;
    };
    const auto jump_cost = issue("jmp");
    const auto lea_cost = issue("leal");
    auto& layout = current_.layout;
    const auto& blocks = current_.blocks;
    std::vector<unsigned> depths;
    std::optional<Dominance> dominance;
    EdgeCounts probabilities;
    for (std::size_t index = 1; index + 3 < layout.size(); ++index) {
        const auto& before = blocks[layout[index - 1].value];
        const auto& join = blocks[layout[index].value];
        const auto& test = blocks[layout[index + 1].value];
        const auto& body = blocks[layout[index + 2].value];
        const auto& detour = blocks[layout[index + 3].value];
        using Kind = machine::InstructionKind;
        const auto terminates = [](const auto& block, Kind kind) {
            return !block.instructions.empty() && block.instructions.back().kind == kind;
        };
        if (!terminates(join, Kind::Branch) || join.successors.front() != test.id ||
            !terminates(test, Kind::ConditionalBranch) || test.successors.size() != 2 ||
            !terminates(body, Kind::ConditionalBranch) || body.successors.size() != 2 ||
            body.predecessors.size() != 1 || body.predecessors.front() != test.id ||
            std::ranges::find(body.successors, join.id) == body.successors.end() ||
            std::ranges::find(body.successors, detour.id) == body.successors.end() ||
            detour.predecessors.size() != 1 || detour.predecessors.front() != body.id ||
            detour.instructions.empty() || join.predecessors.size() < 2 ||
            !std::ranges::any_of(join.instructions, phi_instruction)) continue;
        if (!before.reachable || before.cold || join.cold || test.cold || body.cold ||
            detour.cold || join.id == current_.entry) continue;

        // Count only a known nontrapping address adjustment that the
        // cross-block scheduler can bring from the bypassed successor.
        const auto& prefix = detour.instructions.front();
        const auto op = prefix.opcode;
        if ((op != Opcode::AddImm && op != Opcode::SubImm) || prefix.defs.size() != 1 ||
            prefix.defs.front().mode != machine::i32 || scheduling_barrier(prefix) ||
            !safely_speculatable_across_branch(prefix)) continue;

        if (!dominance) {
            depths = native::loop_depths(current_);
            dominance.emplace(blocks.size(), current_.entry.value,
                [&](std::uint32_t id) -> const auto& { return blocks[id].successors; },
                [&](std::uint32_t id) -> const auto& { return blocks[id].predecessors; });
            probabilities = native::estimated_edge_probabilities(current_);
        }
        const auto exit = test.successors[test.successors[0] == body.id ? 1 : 0];
        if (depths[test.id.value] == 0 || depths[join.id.value] != depths[test.id.value] ||
            depths[body.id.value] != depths[test.id.value] ||
            depths[detour.id.value] != depths[test.id.value] ||
            depths[exit.value] >= depths[test.id.value]) continue;

        const auto odds = [&](const auto& from, machine::BlockId to) {
            return native::edge_probability(probabilities, from.id.value, to.value);
        };
        const auto short_odds = odds(body, join.id);
        if (short_odds < branch_certain / 2) continue;
        const auto enters_body = odds(test, body.id);
        const auto short_path = apply_branch_probability(enters_body, short_odds);
        // Bound the lost fallthrough by the detour's entry flow.
        // Following the old fallthrough requires taking the detour
        // again after reaching the join, even if it nests a loop.
        std::uint64_t lost_join = 0;
        if (std::ranges::find(before.successors, join.id) != before.successors.end()) {
            if (!terminates(before, Kind::Branch) || !dominance->dominates(detour.id.value, before.id.value))
                continue;
            lost_join = apply_branch_probability(enters_body, odds(body, detour.id));
        }
        const auto lost_exit = odds(test, exit);
        if (short_path * (jump_cost + lea_cost) <= (lost_join + lost_exit) * jump_cost) continue;
        const auto first = layout.begin() + static_cast<std::ptrdiff_t>(index);
        std::rotate(first, first + 2, first + 3);
        index += 2;
    }
}

bool MachineLowerer::safely_speculatable_across_branch(
    const machine::Instruction& instruction) {
    if (instruction.kind != machine::InstructionKind::Target ||
        instruction.may_load || instruction.may_store ||
        instruction.has_side_effects || instruction.may_trap ||
        instruction.patch) {
        return false;
    }
    const auto& opcode = instruction.opcode;
    const auto base = binary_base_opcode(opcode);
    return opcode == Opcode::Constant || opcode == Opcode::Expect ||
           opcode == Opcode::IntrinsicNoop || base == Opcode::Add ||
           base == Opcode::Sub || base == Opcode::Mul ||
           base == Opcode::And || base == Opcode::Or ||
           base == Opcode::Xor || base == Opcode::Shl ||
           base == Opcode::ShrS || base == Opcode::ShrU ||
           opcode == Opcode::Neg || opcode == Opcode::Not ||
           opcode == Opcode::Iszero ||
           has_property(base, OpcodeProperty::Comparison) ||
           opcode == Opcode::Sext || opcode == Opcode::Zext ||
           opcode == Opcode::Trunc || opcode == Opcode::Reinterpret ||
           opcode == Opcode::LabelAddress ||
           opcode == Opcode::StackAddress ||
           opcode == Opcode::GlobalAddress ||
           opcode == Opcode::IndexedAddress;
}

void MachineLowerer::schedule_across_blocks() {
    if (!options_.schedule_insns2 || current_.layout.size() < 2) {
        return;
    }
    const auto has_addressable_label = [&](machine::BlockId id) {
        return source_ && std::any_of(
            source_->labels.begin(), source_->labels.end(),
            [&](const mir::ManagedLabel& label) {
                return label.block.value == id.value;
            });
    };
    // Work pulled across a branch that leaves a loop would run on every
    // iteration instead of once.
    const auto depths = native::loop_depths(current_);
    native::LiveSet speculated;
    std::optional<EdgeCounts> probabilities;
    const auto issue = [&](std::string_view mnemonic) {
        const auto id = find_instruction_cost(subtarget_.target(), mnemonic);
        return id ? subtarget_.instruction_cost(*id).issue : 1U;
    };
    const auto prefix_cost = [&](const machine::Instruction& op) {
        const auto opcode = binary_base_opcode(op.opcode);
        if (opcode == Opcode::Expect || opcode == Opcode::IntrinsicNoop ||
            opcode == Opcode::Reinterpret || opcode == Opcode::Trunc) return 0U;
        const bool test = has_property(opcode, OpcodeProperty::Test);
        if ((test || has_property(opcode, OpcodeProperty::Comparison)) && !op.uses.empty()) {
            const auto bits = op.uses.front().mode.bits;
            const auto compare = test
                ? issue(bits == 8 ? "testb" : bits == 16 ? "testw" : bits == 32 ? "testl" : "testq")
                : issue(bits == 8 ? "cmpb" : bits == 16 ? "cmpw" : bits == 32 ? "cmpl" : "cmpq");
            return compare + issue("setne");
        }
        if (opcode == Opcode::Mul) return issue("imulq");
        if (opcode == Opcode::IndexedAddress) {
            const auto scale = std::get<machine::ImmediateOperand>(op.operands[2]).value;
            // A stride outside the SIB scales needs at least one
            // more instruction before the address can be formed.
            if (scale > 8 || !std::has_single_bit(scale))
                return issue("leaq") + std::min(issue("leaq"), issue("imulq"));
        }
        if (opcode == Opcode::IndexedAddress || opcode == Opcode::GlobalAddress ||
            opcode == Opcode::StackAddress || opcode == Opcode::LabelAddress) return issue("leaq");
        return issue("addq");
    };
    // Walk traces backward so a pure prefix pulled across a linear edge
    // can immediately become the candidate prefix for its predecessor.
    for (std::size_t tail = current_.layout.size(); tail-- > 1;) {
        const auto index = tail - 1;
        auto& predecessor =
            current_.blocks.at(current_.layout[index].value);
        auto& successor =
            current_.blocks.at(current_.layout[index + 1].value);
        if (predecessor.id == successor.id ||
            predecessor.instructions.empty() ||
            successor.instructions.empty() ||
            successor.predecessors.size() != 1 ||
            successor.predecessors.front() != predecessor.id ||
            has_addressable_label(successor.id)) {
            continue;
        }
        const auto kind = predecessor.instructions.back().kind;
        const bool linear =
            kind == machine::InstructionKind::Branch &&
            predecessor.successors.size() == 1 &&
            predecessor.successors.front() == successor.id;
        const bool speculate =
            !linear && options_.expensive_optimizations &&
            options_.optimize_for == OptimizationGoal::Speed &&
            kind == machine::InstructionKind::ConditionalBranch &&
            std::find(predecessor.successors.begin(),
                      predecessor.successors.end(), successor.id) !=
                predecessor.successors.end() &&
            depths[successor.id.value] >= depths[predecessor.id.value];
        if (!linear && !speculate) continue;

        // One branch can hide at most one branch issue slot. Charge
        // the entire speculative prefix on the path that bypasses it.
        std::uint64_t cost = 0;
        const auto fits = [&](const machine::Instruction& op) {
            // An independent constant starts no input dependency
            // earlier and can separate a load from its folded test.
            if (op.opcode == Opcode::Constant) return false;
            // A multi-instruction producer can delay the branch
            // longer than the issue slot we are trying to hide.
            const auto issue_cost = prefix_cost(op);
            if (issue_cost > issue("jne")) return false;
            cost += issue_cost;
            if (!cost) return true;
            if (!probabilities) probabilities = native::estimated_edge_probabilities(current_);
            const auto chance = native::edge_probability(*probabilities, predecessor.id.value, successor.id.value);
            return (branch_certain - chance) * cost < chance * issue("jne");
        };
        std::vector<std::size_t> candidates;
        for (std::size_t scan = 0;
             scan < successor.instructions.size(); ++scan) {
            const auto& candidate = successor.instructions[scan];
            // Lifetime markers emit no code and carry no SSA register.
            // Leave them on their original edge, but permit independent
            // arithmetic after them to join the preceding trace region.
            if (candidate.opcode == Opcode::LifetimeStart ||
                candidate.opcode == Opcode::LifetimeEnd) {
                continue;
            }
            if (scheduling_barrier(candidate) ||
                (speculate &&
                 (!safely_speculatable_across_branch(candidate) ||
                  !fits(candidate) ||
                  std::ranges::any_of(candidate.defs, [&](auto reg) {
                      return reg.kind == machine::RegisterKind::Virtual && speculated.contains(reg.id);
                  })))) {
                break;
            }
            candidates.push_back(scan);
            // The next backward step can cross another guard. Avoid
            // paying for the same speculative result on a second exit.
            if (speculate) {
                for (const auto reg : candidate.defs)
                    if (reg.kind == machine::RegisterKind::Virtual) speculated.insert(reg.id);
                if (candidates.size() == 4) break;
            }
        }
        if (candidates.empty()) continue;

        std::vector<machine::Instruction> moved;
        moved.reserve(candidates.size());
        for (const auto candidate : candidates) {
            moved.push_back(
                std::move(successor.instructions[candidate]));
        }
        for (auto candidate = candidates.rbegin();
             candidate != candidates.rend(); ++candidate) {
            successor.instructions.erase(
                successor.instructions.begin() +
                static_cast<std::ptrdiff_t>(*candidate));
        }
        predecessor.instructions.insert(
            predecessor.instructions.end() - 1,
            std::make_move_iterator(moved.begin()),
            std::make_move_iterator(moved.end()));
    }
}

} // namespace cross::x86_64
