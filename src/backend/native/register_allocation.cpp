// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/register_allocation.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/naked.hpp"
#include "backend/native/register_verifier.hpp"
#include "common/control_flow.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <tuple>
#include <bit>
#include <queue>
#include <ranges>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace cross::native {
namespace {
using machine::Register;
using machine::RegisterKind;
using machine::Instruction;
using machine::InstructionKind;
using Constraint = machine::OperandConstraint;
constexpr std::uint64_t entry_edge_weight = 16;
bool virtual_reg(Register reg) { return reg.kind == RegisterKind::Virtual; }

unsigned endpoint_rank(const AllocationValue& value, std::optional<std::uint16_t> unit = {}) {
    unsigned rank = 0;
    for (const auto& endpoint : value.ranked_endpoints)
        if (!unit || *unit == endpoint.unit) rank = std::max(rank, endpoint.priority);
    return rank;
}

std::optional<std::size_t> virtual_identity(Register reg) {
    return virtual_reg(reg) ? std::optional<std::size_t>(reg.id) : std::nullopt;
}
void unique(std::vector<std::uint32_t>& items) {
    std::sort(items.begin(), items.end());
    items.erase(std::unique(items.begin(), items.end()), items.end());
}

// Flow estimation indexes by block ID. During lowering the allocator
// can see a block list with gaps or with IDs out of order.
bool indexed_blocks(const machine::Function& function) {
    for (std::size_t b = 0; b < function.blocks.size(); ++b)
        if (function.blocks[b].id.value != b) return false;
    return true;
}

// How often values move between two homes.
using HomeCopies = std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t>;

// Homes in groups between whose members nothing moves.
class HomeGroups {
public:
    // Joins the homes that copies connect, the most frequent copies first,
    // unless two of a group may hold different values at once.
    template <typename Apart>
    HomeGroups(std::size_t count, const HomeCopies& copies, const Apart& apart) : first_(count) {
        std::iota(first_.begin(), first_.end(), 0);
        std::vector<std::pair<std::uint64_t, std::pair<std::uint32_t, std::uint32_t>>> order;
        for (const auto& [ends, weight] : copies) order.emplace_back(weight, ends);
        std::ranges::stable_sort(order, std::greater{}, [](const auto& copy) { return copy.first; });
        for (const auto& [weight, ends] : order) {
            const auto to = std::min(first_[ends.first], first_[ends.second]), from = std::max(first_[ends.first], first_[ends.second]);
            if (to == from || std::ranges::any_of((*this)[from], [&](auto a) {
                    return std::ranges::any_of((*this)[to], [&](auto b) { return apart(a, b); });
                })) continue;
            const auto moved = members_.extract(from);
            const auto added = moved ? moved.mapped() : std::vector{from};
            auto& group = members_.try_emplace(to, std::vector{to}).first->second;
            group.insert(group.end(), added.begin(), added.end());
            for (const auto id : added) first_[id] = to;
        }
    }
    [[nodiscard]] bool leads(std::uint32_t id) const { return first_[id] == id; }
    // The group of a home.
    [[nodiscard]] std::span<const std::uint32_t> operator[](std::uint32_t id) const {
        const auto found = members_.find(first_[id]);
        return found == members_.end() ? std::span(&first_[id], 1) : std::span<const std::uint32_t>(found->second);
    }

private:
    std::vector<std::uint32_t> first_;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> members_;
};

// Whether two values interfere. A target may list neighbors in any order.
class Interference {
public:
    explicit Interference(const AllocationProblem& problem) : problem_(problem), rows_(problem.values.size()) {}
    bool operator()(std::uint32_t a, std::uint32_t b) {
        auto& row = rows_[a];
        if (row.empty()) {
            row = problem_.values[a].neighbors;
            std::ranges::sort(row);
        }
        return std::ranges::binary_search(row, b);
    }

private:
    const AllocationProblem& problem_;
    std::vector<std::vector<std::uint32_t>> rows_;
};

// What the PHI edges move between two homes, weighted by loop depth. The
// blocks of MEMORY are those of FUNCTION.
HomeCopies phi_copies(const machine::Function& function, const machine::Function& memory,
    const InstructionPredicate& is_phi, const LivenessIdentity& home) {
    HomeCopies copies;
    std::unordered_map<std::uint32_t, unsigned> depths;
    for (const auto& block : memory.blocks) for (const auto& phi : block.instructions) {
        if (!is_phi(phi) || phi.defs.empty()) continue;
        const auto to = home(phi.defs.front());
        if (!to) continue;
        for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
            const auto from = home(std::get<machine::RegisterOperand>(phi.operands[i + 1]).value);
            if (!from || from == to) continue;
            if (depths.empty()) {
                const auto known = indexed_blocks(function) ? loop_depths(function) : std::vector<unsigned>(function.blocks.size());
                for (std::size_t b = 0; b < known.size(); ++b) depths.emplace(function.blocks[b].id.value, known[b]);
            }
            const auto depth = std::min({depths[block.id.value], depths[std::get<machine::BlockOperand>(phi.operands[i]).target.value], 10U});
            copies[std::minmax(static_cast<std::uint32_t>(*from), static_cast<std::uint32_t>(*to))] += std::uint64_t{1} << 3 * depth;
        }
    }
    return copies;
}

bool multiway_dispatch(const machine::Block& block) {
    return block.successors.size() > 1 && !block.instructions.empty() &&
        block.instructions.back().kind == InstructionKind::IndirectBranch;
}

struct LoopInfo {
    std::vector<std::uint64_t> weights;
    Dominance tree;

    bool dominates(std::size_t header, std::size_t block) const {
        const auto b = static_cast<std::uint32_t>(block);
        // Without a path from any root, the predecessor intersection stays universal.
        return !tree.reachable(b) || tree.dominates(static_cast<std::uint32_t>(header), b);
    }
};

Dominance allocation_dominance(const machine::Function& function, const MachineLiveness& live) {
    const auto root = static_cast<std::uint32_t>(function.blocks.size());
    std::vector<std::vector<machine::BlockId>> successors(root + 1), predecessors(root + 1);
    for (std::uint32_t b = 0; b < root; ++b) {
        const auto& block = function.blocks[b];
        // The entry and every predecessor-free block start with singleton sets.
        if (block.id == function.entry || block.predecessors.empty()) {
            successors[root].push_back({b});
            predecessors[b].push_back({root});
        } else {
            for (const auto id : block.predecessors) {
                const auto from = static_cast<std::uint32_t>(live.index(id));
                successors[from].push_back({b});
                predecessors[b].push_back({from});
            }
        }
    }
    return Dominance(successors.size(), root,
        [&](std::uint32_t b) -> const auto& { return successors[b]; },
        [&](std::uint32_t b) -> const auto& { return predecessors[b]; });
}

LoopInfo loops(const machine::Function& function, const MachineLiveness& live) {
    const auto count = function.blocks.size();
    LoopInfo result{std::vector<std::uint64_t>(count, 1), allocation_dominance(function, live)};
    std::vector<std::size_t> seen(count, count), pending;
    for (std::size_t header = 0; header < count; ++header) {
        for (auto predecessor : function.blocks[header].predecessors) {
            const auto b = live.index(predecessor);
            if (result.dominates(header, b)) pending.push_back(b);
        }
        if (pending.empty()) continue;
        const auto weight_member = [&](std::size_t b) {
            seen[b] = header;
            result.weights[b] = std::min<std::uint64_t>(1048576, result.weights[b] * 16);
        };
        weight_member(header);
        while (!pending.empty()) {
            const auto b = pending.back(); pending.pop_back();
            if (seen[b] == header) continue;
            weight_member(b);
            for (auto predecessor : function.blocks[b].predecessors) pending.push_back(live.index(predecessor));
        }
    }
    return result;
}
}

DenseSet required_allocation_homes(const machine::Function& function) {
    DenseSet result(function.virtual_registers.size());
    for (const auto& block : function.blocks)
        for (const auto& instruction : block.instructions)
            for (const auto id : instruction.required_homes) result.insert(id.value);
    return result;
}

static AllocationProblem allocation_problem(const machine::Function& function,
    const RegisterFile& file, const AllocationPolicy& policy,
    const std::vector<bool>& spilled, const std::vector<bool>& unspillable,
    std::span<const std::uint64_t> frequencies, const DenseSet* reloads) {
    AllocationProblem result;
    const auto count = function.virtual_registers.size();
    result.live = compute_liveness(function, count, [&](Register reg) -> std::optional<std::size_t> {
        if (!virtual_reg(reg) || (reg.id < spilled.size() && spilled[reg.id])) return std::nullopt;
        return reg.id;
    }, policy.is_phi);
    // Expand fixed operands to their units as we visit them. PHI
    // inputs already name their unit on the incoming edge.
    const auto physical = compute_liveness(function, file.units.size(),
        [](Register reg) -> std::optional<std::size_t> {
            return virtual_reg(reg) ? std::nullopt : std::optional<std::size_t>(reg.id);
        }, policy.is_phi, false, false, {}, file.part_bits ? &file : nullptr);
    const bool weighted = policy.priority == AllocationPriority::Weight;
    // At a hinted fork, uses at the same loop depth can differ greatly
    // in cost. Count enough entries to distinguish a rare arm from a join.
    const bool hinted = weighted && policy.price_loop_phi_copies && indexed_blocks(function) &&
        std::ranges::any_of(function.blocks, [](const auto& block) {
            return block.prediction && block.prediction->hinted;
        });
    const auto loop = [&]() -> LoopInfo {
        if (!frequencies.empty()) return {{}, allocation_dominance(function, result.live)};
        if (hinted) return {estimated_block_frequencies(function, 64), allocation_dominance(function, result.live)};
        return loops(function, result.live);
    }();
    const std::span<const std::uint64_t> weights = frequencies.empty() ? loop.weights : frequencies;
    const auto required_homes = required_allocation_homes(function);
    const bool stack_homes = policy.stack_home_interference;
    const bool price_phi_splits = !frequencies.empty() || hinted ||
        (weighted && policy.call_split && policy.dispatch_load_cost &&
         std::ranges::any_of(function.blocks, multiway_dispatch));
    std::vector<bool> uses_register(count), arrived(count);
    for (const auto& slot : function.stack_slots) if (slot.arrives && slot.spill_for) arrived[slot.spill_for->value] = true;
    result.values.resize(count);
    result.copies_of.resize(count);
    for (std::uint32_t id = 0; id < count; ++id) {
        auto& value = result.values[id];
        value.forbidden = file.reserved;
        value.unspillable = id < unspillable.size() && unspillable[id];
        if (required_homes.contains(id) || (id < spilled.size() && spilled[id])) continue;
        const auto cls = file.class_for(function.virtual_register_classes[id], function.virtual_registers[id].bits);
        if (policy.ranked_endpoints) value.ranked_endpoints = policy.ranked_endpoints(id);
        if (!cls) continue;
        value.candidates = file.classes[*cls].order;
        // With an empty primary palette a value can still occupy a register
        // in a transfer bank. Keep its live-range interference for that bank.
        uses_register[id] = !value.candidates.empty() || std::ranges::any_of(file.transfers, [&](const auto& transfer) {
            return transfer.from == *cls && transfer.bits >= function.virtual_registers[id].bits &&
                transfer.to < file.classes.size() && !file.classes[transfer.to].order.empty();
        });
    }
    const auto edge = [&](Register a, Register b) {
        if (a.kind == b.kind && a.id == b.id) return;
        if (virtual_reg(a) && virtual_reg(b)) {
            if (!stack_homes && (!uses_register[a.id] || !uses_register[b.id])) return;
            // A reload trial only unions the colors of the neighbors
            // of its proposed reloads. Record just those rows directly.
            if (reloads) {
                if (reloads->contains(a.id)) result.values[a.id].neighbors.push_back(b.id);
                if (reloads->contains(b.id)) result.values[b.id].neighbors.push_back(a.id);
                return;
            }
            // Record each interference only at the later value.
            result.values[std::max(a.id, b.id)].neighbors.push_back(std::min(a.id, b.id));
        } else {
            if (virtual_reg(a) && uses_register[a.id]) file.insert_units(result.values[a.id].forbidden, file.view(b.id, b.mode.bits));
            else if (virtual_reg(b) && uses_register[b.id]) file.insert_units(result.values[b.id].forbidden, file.view(a.id, a.mode.bits));
        }
    };
    using LinkSets = std::vector<std::unordered_set<std::uint32_t>>;
    LinkSets preferred, forward_phis, loop_phis;
    std::vector<std::optional<std::uint32_t>> low_bits(count);
    const auto same_class = [&](Register a, Register b) {
        return function.virtual_register_classes[a.id] == function.virtual_register_classes[b.id];
    };
    const auto link = [&](LinkSets& links, Register a, Register b) {
        if (!virtual_reg(a) || !virtual_reg(b) || a.id == b.id) return;
        if (links.empty()) links.resize(count);
        links[a.id].insert(b.id);
        links[b.id].insert(a.id);
    };
    using OperandKind = machine::AllocationOperand::Kind;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        for (const auto& instruction : function.blocks[b].instructions) {
            for (const auto& operand : instruction.allocation_operands) {
                const auto def = instruction.defs[operand.pair.definition];
                const auto use = instruction.uses[operand.pair.use];
                if (operand.kind == OperandKind::PreserveLowBits && virtual_reg(def) && virtual_reg(use))
                    low_bits[def.id] = use.id;
                if (operand.kind == OperandKind::Prefer || operand.kind == OperandKind::PreserveLowBits)
                    link(preferred, def, use);
            }
            if (!stack_homes || !policy.copy_affinities || !policy.is_phi(instruction)) continue;
            const auto target = instruction.defs.front();
            for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2) {
                const auto from = result.live.index(std::get<machine::BlockOperand>(instruction.operands[i]).target);
                const auto source = std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value;
                if (virtual_reg(target) && virtual_reg(source) && same_class(target, source)) {
                    link(preferred, target, source);
                    link(loop.dominates(b, from) ? loop_phis : forward_phis, target, source);
                }
            }
        }
    }
    const auto affinity = [&](Register a, Register b, bool backedge) {
        if (virtual_reg(a) && virtual_reg(b)) {
            if (!policy.copy_affinities) return;
            result.values[a.id].affinities.push_back(b.id);
            result.values[b.id].affinities.push_back(a.id);
            if (backedge) {
                result.values[a.id].backedges.push_back(b.id);
                result.values[b.id].backedges.push_back(a.id);
            }
        } else if (virtual_reg(a)) result.values[a.id].endpoints.push_back(static_cast<std::uint16_t>(b.id));
        else if (virtual_reg(b)) result.values[b.id].endpoints.push_back(static_cast<std::uint16_t>(a.id));
    };
    const auto fixed_unit = [&](Register reg) -> std::optional<std::size_t> {
        if (!virtual_reg(reg) && reg.id < file.units.size() && file.units[reg.id].bits) return reg.id;
        return std::nullopt;
    };
    const auto forbid = [&](std::size_t id, std::size_t unit) {
        if (result.reservations.empty())
            result.reservations.resize(count, DenseSet(file.units.size()));
        result.reservations[id].insert(unit);
        result.values[id].forbidden.insert(unit);
    };
    std::vector<unsigned> depths;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        const auto& block = function.blocks[b];
        // The arms of a dispatch are mutually exclusive. Dividing a
        // common input's price by its full length counts all those arms.
        // Hot loops in the arms still come first.
        if (!frequencies.empty() && multiway_dispatch(block)) {
            if (depths.empty()) depths = loop_depths(function);
            if (outruns_inner_loops(depths, frequencies, b))
                result.live.blocks[b].out.each([&](std::size_t id) {
                    auto& value = result.values[id];
                    if (policy.prioritize_spill_cost) value.dispatch_priority = true;
                    else value.arms = std::max(value.arms, block.successors.size());
                });
        }
        // A shared dispatch can use the same base on every iteration.
        // Density divides its one use by live points in all the arms.
        // Prefer it to shorter ranges if the load feeds the branch and
        // the base itself is carried unchanged around multiple backedges.
        if (weighted && policy.prioritize_dispatch_base && multiway_dispatch(block)) {
            const auto& jump = block.instructions.back();
            const auto backedges = std::ranges::count_if(block.predecessors, [&](auto pred) {
                return loop.dominates(b, result.live.index(pred));
            });
            if (backedges > 1 && jump.uses.size() == 1 && virtual_reg(jump.uses.front())) {
                const auto& live = result.live.blocks[b];
                for (const auto& op : block.instructions) {
                    if (!op.may_load || op.defs.size() != 1 || op.defs.front() != jump.uses.front()) continue;
                    for (auto reg : op.uses) {
                        if (virtual_reg(reg) && live.in.contains(reg.id) && live.out.contains(reg.id) &&
                            function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Integer)
                            result.values[reg.id].dispatch_priority = true;
                    }
                }
            }
        }
        std::map<std::size_t, std::vector<AllocationMove>> copies;
        const auto copy_endpoint = [](Register reg) -> CopyEndpoint {
            if (virtual_reg(reg)) return {reg.id, 0};
            return {std::nullopt, reg.id};
        };
        DenseSet physical_after(file.units.size());
        physical.blocks[b].out.each([&](std::size_t unit) { physical_after.insert(unit); });
        // Each incoming edge writes all of a block's PHI results at once,
        // so they need distinct locations even when nothing reads one.
        std::vector<Register> phi_defs;
        for (const auto& instruction : block.instructions) {
            if (!policy.is_phi(instruction)) continue;
            for (const auto def : instruction.defs) {
                for (const auto earlier : phi_defs) edge(def, earlier);
                phi_defs.push_back(def);
            }
        }
        std::vector<LiveSet> fixed_after;
        if (policy.track_fixed_operands) {
            fixed_after.resize(block.instructions.size());
            // A scratch clobber cannot stand in for an explicit transport write.
            walk_liveness(block, {}, fixed_unit, policy.is_phi,
                [&](std::size_t i, const LiveSet&, const LiveSet& after) { fixed_after[i] = after; }, false);
        }
        walk_liveness(block, result.live.blocks[b], virtual_identity, policy.is_phi,
            [&](std::size_t index, const LiveSet& before, const LiveSet& after) {
                const auto& instruction = block.instructions[index];
                const bool phi = policy.is_phi(instruction);
                if (instruction.kind == InstructionKind::ImplicitDef)
                    result.values[instruction.defs.front().id].unspillable = true;
                const auto constraints = policy.constraints ? policy.constraints(instruction) : InstructionConstraints{};
                for (const auto& [left, right] : constraints.distinct) edge(left, right);
                const bool copy = instruction.kind == InstructionKind::Copy;
                const auto source = copy && instruction.uses.size() == 1
                    ? std::optional<Register>(instruction.uses.front()) : std::nullopt;
                const auto charge = [&](Register reg, bool use, std::uint64_t split_use_weight) {
                    if (!virtual_reg(reg)) return;
                    auto& value = result.values[reg.id];
                    value.active = true;
                    // With flow weights a PHI input costs at most its incoming
                    // block's frequency, even when the join is hot.
                    const auto price = frequencies.empty() ? weights[b] : split_use_weight;
                    if (weighted) value.weight += hinted ? split_use_weight : price;
                    if (policy.prioritize_spill_cost) value.spill_cost += price;
                    if (use) {
                        ++value.uses;
                        if (weighted) {
                            value.use_weight += split_use_weight;
                            value.hottest_use = std::max(value.hottest_use, split_use_weight);
                        }
                    }
                };
                // An argument that stays in its stack slot costs its reads.
                for (auto reg : instruction.defs)
                    if (!virtual_reg(reg) || !arrived[reg.id]) charge(reg, false, weights[b]);
                    else result.values[reg.id].active = true;
                if (!phi || !price_phi_splits)
                    for (auto reg : instruction.uses) charge(reg, true, weights[b]);
                if (!reloads && (weighted || policy.prioritize_spill_cost))
                    before.each([&](std::size_t id) { ++result.values[id].length; });
                if (!phi) for (std::size_t i = 0; i < instruction.uses.size(); ++i) {
                    const auto left = instruction.uses[i];
                    for (std::size_t j = 0; j < i; ++j) {
                        const auto right = instruction.uses[j];
                        if (virtual_reg(left) && virtual_reg(right) &&
                            ((stack_homes && !same_class(left, right)) ||
                             low_bits[left.id] == right.id || low_bits[right.id] == left.id)) continue;
                        edge(left, right);
                    }
                }
                for (const auto& operand : instruction.allocation_operands) {
                    if (operand.kind != OperandKind::ReadAfterWrite) continue;
                    if (operand.when_dead) {
                        const auto input = instruction.uses[*operand.when_dead];
                        if (!virtual_reg(input) || after.contains(input.id)) continue;
                    }
                    edge(instruction.defs[operand.pair.definition], instruction.uses[operand.pair.use]);
                }
                auto across = after;
                auto fixed = policy.track_fixed_operands ? fixed_after[index] : LiveSet{};
                for (std::size_t i = 0; i < instruction.defs.size(); ++i) {
                    const auto def = instruction.defs[i];
                    for (std::size_t j = 0; j < i; ++j) {
                        const auto earlier = instruction.defs[j];
                        if (!stack_homes || !virtual_reg(def) || !virtual_reg(earlier)) edge(def, earlier);
                    }
                    (stack_homes && virtual_reg(def) ? across : after).each([&](std::size_t id) {
                        const auto other = Register::virtual_register({static_cast<std::uint32_t>(id)}, function.virtual_registers[id]);
                        if (def == other || (source && *source == other && !virtual_reg(def)) ||
                            (virtual_reg(def) && low_bits[def.id] == id) ||
                            (!stack_homes && constraints.same_bits && instruction.uses.size() == 1 &&
                             instruction.uses.front() == other)) return;
                        if (instruction.kind == InstructionKind::Call && !virtual_reg(def)) return;
                        edge(def, other);
                    });
                    if (policy.track_fixed_operands) {
                        if (virtual_reg(def)) {
                            // A copy of a bound register can stay there.
                            const auto same = policy.read_bound_registers && source ? fixed_unit(*source) : std::nullopt;
                            fixed.each([&](std::size_t unit) { if (unit != same) forbid(def.id, unit); });
                        } else if (const auto unit = fixed_unit(def)) {
                            auto preserved = source;
                            for (const auto& operand : instruction.allocation_operands) {
                                if (operand.kind == OperandKind::StorageCopy && operand.pair.definition == i)
                                    preserved = instruction.uses[operand.pair.use];
                            }
                            across.each([&](std::size_t id) {
                                if (!preserved || !virtual_reg(*preserved) || preserved->id != id)
                                    forbid(id, *unit);
                            });
                            fixed.erase(*unit);
                        }
                    }
                    if (virtual_reg(def)) {
                        across.erase(def.id);
                        physical_after.each([&](std::size_t unit) {
                            if (!source || virtual_reg(*source) || source->id != unit) result.values[def.id].forbidden.insert(unit);
                        });
                    }
                }
                if (policy.track_fixed_operands) for (const auto& tie : instruction.ties) {
                    const auto def = instruction.defs[tie.definition];
                    if (!virtual_reg(def)) continue;
                    for (std::size_t use = 0; use < instruction.uses.size(); ++use) {
                        const auto unit = fixed_unit(instruction.uses[use]);
                        if (unit && use != tie.use) forbid(def.id, *unit);
                    }
                }
                for (const auto& reservation : instruction.register_reservations) {
                    using Scope = machine::RegisterReservation::Scope;
                    const auto reserve = [&](std::size_t id) {
                        if (reservation.exempt && reservation.exempt->value == id) return;
                        forbid(id, reservation.unit.value);
                    };
                    const auto reserve_operands = [&](const std::vector<Register>& regs) {
                        for (const auto reg : regs) if (virtual_reg(reg)) reserve(reg.id);
                    };
                    switch (reservation.scope) {
                    case Scope::Across: across.each(reserve); break;
                    case Scope::Uses: reserve_operands(instruction.uses); break;
                    case Scope::Defs: reserve_operands(instruction.defs); break;
                    case Scope::PhiUses:
                    case Scope::PhiDefs:
                        for (const auto& sibling : block.instructions) {
                            if (policy.is_phi(sibling))
                                reserve_operands(reservation.scope == Scope::PhiUses ? sibling.uses : sibling.defs);
                        }
                        break;
                    }
                }
                for (const auto& effect : instruction.home_register_effects) {
                    auto& constraint = result.home_effects.emplace_back(
                        AllocationHomeEffect{effect.when_unassigned, DenseSet(file.units.size()), across});
                    for (const auto unit : effect.units) constraint.units.insert(unit.value);
                    for (const auto* regs : {&instruction.uses, &instruction.defs})
                        for (const auto reg : *regs) if (virtual_reg(reg)) constraint.affected.insert(reg.id);
                }
                if (instruction.kind == InstructionKind::Call) {
                    const auto call = result.calls.size();
                    result.calls.push_back({b, index, instruction_preservation(file, instruction)});
                    across.each([&](std::size_t id) {
                        result.values[id].calls.push_back(call);
                        if (weighted) result.values[id].call_weight += weights[b];
                        result.values[id].forbidden.unite(physical_after);
                    });
                } else {
                    for (auto clobber : instruction.clobbers) {
                        across.each([&](std::size_t id) { result.values[id].forbidden.insert(clobber.id); });
                        for (auto use : instruction.uses) {
                            if (virtual_reg(use)) result.values[use.id].forbidden.insert(clobber.id);
                        }
                    }
                }
                if (source && instruction.defs.size() == 1) affinity(instruction.defs.front(), *source, false);
                if (policy.preferred_uses && instruction.defs.size() == 1) {
                    for (const auto use : policy.preferred_uses(instruction)) {
                        affinity(instruction.defs.front(), instruction.uses[use], false);
                    }
                }
                if (policy.destructive) for (const auto tie : policy.destructive(instruction)) {
                    const auto def = instruction.defs[tie.definition];
                    const auto use = instruction.uses[tie.use];
                    if (virtual_reg(def) && virtual_reg(use)) {
                        result.values[def.id].destructive.push_back(use.id);
                        result.values[use.id].destructive.push_back(def.id);
                    } else {
                        affinity(def, use, false);
                    }
                }
                if (phi && !instruction.defs.empty()) {
                    const auto target = instruction.defs.front();
                    std::unordered_set<std::size_t> seen;
                    for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2) {
                        const auto predecessor = std::get<machine::BlockOperand>(instruction.operands[i]).target;
                        const auto incoming = std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value;
                        const auto from = result.live.index(predecessor);
                        // A PHI reads its initial input only on entry. Paying the
                        // inner loop rate can justify splits throughout the dispatch.
                        if (price_phi_splits) charge(incoming, true, std::min(weights[b], weights[from]));
                        affinity(target, incoming, loop.dominates(b, from));
                        if (policy.parallel_exchange_cost && target != incoming && seen.insert(from).second)
                            copies[from].push_back({copy_endpoint(incoming), copy_endpoint(target),
                                target.mode == incoming.mode ? target.mode.bits : 0U});
                    }
                }
                if (instruction.kind == InstructionKind::Scratch) {
                    for (auto successor : block.successors) {
                        for (const auto& successor_phi : function.blocks[result.live.index(successor)].instructions) {
                            if (!policy.is_phi(successor_phi)) break;
                            for (auto def : successor_phi.defs) edge(instruction.defs.front(), def);
                        }
                    }
                }
                for (const auto& constraint : instruction.constraints) {
                    const auto reg = (constraint.role == Constraint::Role::Def ? instruction.defs : instruction.uses)[constraint.index];
                    if (constraint.kind == Constraint::Kind::Early) {
                        for (auto use : instruction.uses) edge(reg, use);
                    } else if (virtual_reg(reg)) {
                        std::erase_if(result.values[reg.id].candidates, [&](auto color) {
                            if (constraint.kind == Constraint::Kind::Fixed) return color.first != constraint.unit.value;
                            auto outside = file.candidate_units(color);
                            outside.subtract(file.subsets[constraint.subset]);
                            return outside.count() != 0;
                        });
                    }
                }
                // Walk the fixed live range alongside the virtual ones.
                for (const auto* writes : {&instruction.defs, &instruction.clobbers})
                    for (auto reg : *writes) if (!virtual_reg(reg))
                        file.each_unit(file.view(reg.id, reg.mode.bits), [&](unsigned unit) { physical_after.erase(unit); });
                if (!phi) for (auto reg : instruction.uses) if (!virtual_reg(reg))
                    file.insert_units(physical_after, file.view(reg.id, reg.mode.bits));
            });
        for (auto& [from, moves] : copies) {
            const auto successors = function.blocks[from].successors.size();
            // Divide a branching block's weight across its arms. A loop
            // exit cannot execute more often than the block it reaches.
            const auto weight = std::max<std::uint64_t>(1,
                std::min(entry_edge_weight * weights[from] / successors,
                         entry_edge_weight * weights[b]));
            for (const auto& move : moves) for (const auto* end : {&move.source, &move.target}) {
                if (!end->value) continue;
                auto& groups = result.copies_of[*end->value];
                if (groups.empty() || groups.back() != result.copies.size())
                    groups.push_back(result.copies.size());
            }
            result.copy_edges.push_back({weight, successors > 1 && block.predecessors.size() > 1});
            result.copies.push_back(std::move(moves));
        }
    }
    // color_reload needs no ranking or affinities and is insensitive
    // to the order and multiplicity of interference edges.
    if (reloads) return result;
    // A computed jump can merge targets loaded by many handlers. The
    // table base and the stack cursor then have few uses in the jump
    // block itself. Count distinct blocks reading an address, ignoring
    // PHI copies that merely forward it through unrelated handlers.
    if (weighted && policy.prioritize_dispatch_base && policy.dispatch_load_cost &&
        !function.labels.empty() && !result.calls.empty()) {
        std::size_t width = 0;
        LiveSet carried;
        for (std::size_t b = 0; b < function.blocks.size(); ++b) {
            const auto& block = function.blocks[b];
            if (!multiway_dispatch(block)) continue;
            width = std::max(width, block.successors.size());
            carried.unite(result.live.blocks[b].out);
        }
        if (width) {
            struct Reads {
                std::size_t last{}, blocks{}, loads{};
            };
            std::vector<Reads> reads(count);
            for (std::size_t b = 0; b < function.blocks.size(); ++b) {
                for (const auto& op : function.blocks[b].instructions) {
                    if (policy.is_phi(op)) continue;
                    for (auto reg : op.uses) {
                        if (!virtual_reg(reg) || !carried.contains(reg.id)) continue;
                        auto& read = reads[reg.id];
                        if (read.last != b + 1) {
                            read.last = b + 1;
                            ++read.blocks;
                        }
                        if (op.may_load) ++read.loads;
                    }
                }
            }
            carried.each([&](std::size_t id) {
                if (reads[id].loads > 1 && 2 * reads[id].blocks >= width)
                    result.values[id].dispatch_priority = true;
            });
        }
    }
    // Visit lower neighbors in order. The reverse edges then arrive
    // already sorted and unique. For a dense row a bitmap walk examines
    // at most one word per edge and handles duplicates in the same pass.
    DenseSet marked(count);
    for (std::uint32_t id = 0; id < count; ++id) {
        auto& value = result.values[id];
        auto& row = value.neighbors;
        if (row.size() > 1 && row.size() >= (count + 63) / 64) {
            for (auto other : row) marked.insert(other);
            row.clear();
            marked.each([&](std::size_t other) {
                row.push_back(static_cast<std::uint32_t>(other));
                marked.erase(other);
            });
        } else unique(row);
        for (auto other : row) result.values[other].neighbors.push_back(id);
        unique(value.affinities); unique(value.backedges); unique(value.destructive);
        if (!preferred.empty()) {
            value.operand_affinities.assign(preferred[id].begin(), preferred[id].end());
            value.affinities.insert(value.affinities.end(), preferred[id].begin(), preferred[id].end());
        }
        if (!forward_phis.empty())
            value.forward_phis.assign(forward_phis[id].begin(), forward_phis[id].end());
        if (!loop_phis.empty())
            value.backedges.insert(value.backedges.end(), loop_phis[id].begin(), loop_phis[id].end());
        value.unspillable |= weighted && value.active && value.length <= 1 && !value.candidates.empty();
    }
    return result;
}

AllocationProblem build_allocation_problem(const machine::Function& function,
    const RegisterFile& file, const AllocationPolicy& policy,
    const std::vector<bool>& spilled, const std::vector<bool>& unspillable,
    std::span<const std::uint64_t> frequencies) {
    return allocation_problem(function, file, policy, spilled, unspillable, frequencies, nullptr);
}

static bool allow_call_split(const AllocationPolicy& policy, const AllocationValue& value) {
    return !policy.call_split || value.unspillable ||
           policy.call_split({value.uses, value.calls.size(), value.use_weight,
                              value.hottest_use, value.call_weight});
}

// A handler-local value priced out of splitting at loop depth may
// still benefit from a register that survives some of its calls.
static bool partial_split_candidate(const AllocationPolicy& policy, const AllocationValue& value) {
    // The degree allocator can also decline a split during its traffic
    // retry, after the initial test allowed it.
    return value.calls.size() > 1 &&
        (policy.priority == AllocationPriority::Degree || !allow_call_split(policy, value));
}

namespace {
template<class Legal, class Assign>
void assign_partial_splits(const machine::Function& function, const CallPreservation& own,
    const AllocationPolicy& policy, const AllocationProblem& problem,
    std::span<const std::uint64_t> traffic, const LiveSet& dispatch,
    std::span<const std::uint32_t> order, Legal legal, Assign assign) {
    // Try unused volatile colors after the dispatch values have settled.
    // Charge just the calls that actually clobber the candidate.
    if (!traffic.empty() && policy.split_cost) for (auto id : order) {
        const auto& value = problem.values[id];
        if (!value.active || function.virtual_register_assignments[id] ||
            dispatch.contains(id) || !partial_split_candidate(policy, value)) continue;
        auto best = traffic[id];
        std::optional<RegisterCandidate> chosen;
        for (auto color : value.candidates) {
            if (color.count != 1 || own.preserved_bits[color.first] || !legal(id, color)) continue;
            const auto cost = policy.split_cost(id, color);
            if (cost >= best || !std::ranges::any_of(value.calls, [&](auto index) {
                    return problem.calls[index].preservation.preserves(color, function.virtual_registers[id].bits);
                })) continue;
            best = cost;
            chosen = color;
        }
        if (chosen) assign(id, *chosen);
    }
}

RegisterCandidate candidate_for(const AllocationValue& value, std::uint32_t first) {
    for (auto color : value.candidates) if (color.first == first) return color;
    return RegisterCandidate{static_cast<std::uint16_t>(first)};
}

enum class DegreeOrder { Endpoints, Density, Traffic };

// Home conflicts only add forbidden units. The degree and density
// orders survive each retry on the same interference graph.
struct DegreeTrial {
    struct Choice {
        std::uint64_t busy{}, saved{};
        std::uint8_t affinity{}, tied{};
        RegisterCandidate color{}; // A zero count records a spill.
        bool valid{};
    };
    std::vector<std::uint32_t> order;
    std::vector<Choice> choices;
};
struct DegreeTrials {
    DegreeTrial endpoints, density;
};

// What the values that hold a register weigh together.
struct Occupants {
    std::uint64_t weight{}, split_weight{};
    bool any{}, unspillable{}, unsplit{};
    void add(const Occupants& other) {
        weight += other.weight;
        split_weight += other.split_weight;
        any |= other.any;
        unspillable |= other.unspillable;
        unsplit |= other.unsplit;
    }
};

std::size_t color_degree(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy,
    const AllocationProblem& problem, DegreeTrials* trials, DegreeOrder priority = DegreeOrder::Endpoints,
    std::span<const std::uint64_t> traffic = {},
    std::span<const std::uint64_t> preserved_benefit = {}) {
    const auto count = problem.values.size();
    auto& assignments = function.virtual_register_assignments;
    // Naked functions may already have proven hard-register assignments.
    assignments.resize(count);
    const auto candidate = [&](std::uint32_t id, std::uint32_t first) {
        return candidate_for(problem.values[id], first);
    };
    // The whole view that each assigned value holds.
    std::vector<RegisterCandidate> views(count);
    for (std::uint32_t id = 0; id < count; ++id)
        if (assignments[id]) views[id] = candidate(id, assignments[id]->value);
    const auto save_units = policy.price_register_saves ? file.units.size() : 0;
    DenseSet fixed_saves(save_units), saves(save_units);
    std::vector<unsigned> holders(save_units);
    if (policy.price_register_saves) for (auto reg : function.callee_saved_registers) {
        fixed_saves.insert(reg.value);
        saves.insert(reg.value);
    }
    const auto update_saves = [&](RegisterCandidate color, bool add) {
        file.each_unit(color, [&](unsigned unit) {
            if (!own.preserved_bits[unit]) return;
            if (add) {
                ++holders[unit];
                saves.insert(unit);
            } else if (--holders[unit] == 0 && !fixed_saves.contains(unit)) {
                saves.erase(unit);
            }
        });
    };
    if (policy.price_register_saves) for (std::uint32_t id = 0; id < count; ++id)
        if (assignments[id]) update_saves(views[id], true);
    DenseSet rejected_saves(save_units);
    std::size_t changes = 0;
    const auto assign = [&](std::uint32_t id, std::optional<RegisterCandidate> color) {
        ++changes;
        if (policy.price_register_saves && assignments[id]) update_saves(views[id], false);
        if (policy.price_register_saves && color) update_saves(*color, true);
        if (color) views[id] = candidate(id, color->first);
        assignments[id] = color ? std::optional(machine::PhysicalRegisterId{color->first}) : std::nullopt;
    };
    const auto held = [&](std::uint32_t id, RegisterCandidate color) {
        return assignments[id] && file.overlaps(views[id], color);
    };
    const auto fresh_save_cost = [&](RegisterCandidate color) -> std::uint64_t {
        std::uint64_t cost = 0;
        if (policy.price_register_saves) file.each_unit(color, [&](unsigned unit) {
            if (own.preserved_bits[unit] && !saves.contains(unit))
                cost += policy.save_cost ? policy.save_cost(saves, static_cast<std::uint16_t>(unit)) : 1;
        });
        return cost;
    };
    const auto hard = [&](std::uint32_t id, RegisterCandidate color) {
        const auto& value = problem.values[id];
        if (!file.available(color) || file.intersects(value.forbidden, color) ||
            (policy.amortize_register_saves && file.intersects(rejected_saves, color))) return true;
        if (!allow_call_split(policy, value) &&
            problem.needs_call_split(id, color, function.virtual_registers[id].bits)) return true;
        if (!value.fresh_save_budget || policy.amortize_register_saves) return false;
        const auto cost = fresh_save_cost(color);
        return cost > 2 && cost >= *value.fresh_save_budget;
    };
    const auto split = [&](std::uint32_t id, RegisterCandidate color) {
        return problem.needs_call_split(id, color, function.virtual_registers[id].bits);
    };
    const auto conflict = [&](std::uint32_t id, RegisterCandidate color) {
        return std::any_of(problem.values[id].neighbors.begin(), problem.values[id].neighbors.end(),
                           [&](auto neighbor) { return held(neighbor, color); });
    };
    const auto edge_cost = [&](std::uint32_t id, RegisterCandidate color, bool weighted) {
        const auto color_of = [&](const CopyEndpoint& endpoint) -> std::optional<std::uint32_t> {
            if (!endpoint.value) return endpoint.physical;
            if (*endpoint.value == id) return color.first;
            if (const auto assigned = assignments[*endpoint.value]) return assigned->value;
            return std::nullopt;
        };
        std::uint64_t cost = 0;
        for (const auto copy : problem.copies_of[id]) {
            struct Move { std::uint32_t source, target; unsigned bits; };
            std::vector<Move> moves;
            for (const auto& move : problem.copies[copy]) {
                const auto source = color_of(move.source), target = color_of(move.target);
                if (source && target && *source != *target)
                    moves.push_back({*source, *target, move.bits});
            }
            const auto edge = copy < problem.copy_edges.size() ? problem.copy_edges[copy] : AllocationCopyEdge{};
            std::uint64_t moves_cost = edge.critical && !moves.empty();
            while (!moves.empty()) {
                const auto ready = std::ranges::find_if(moves, [&](const Move& move) {
                    return std::ranges::none_of(moves, [&](const Move& reader) {
                        return reader.source == move.target;
                    });
                });
                if (ready != moves.end()) {
                    ++moves_cost;
                    moves.erase(ready);
                    continue;
                }
                const auto first = moves.front();
                const auto partner = std::ranges::find_if(moves, [&](const Move& move) {
                    return move.source == first.target && move.target == first.source &&
                           move.bits == first.bits;
                });
                const auto exchange = partner != moves.end()
                    ? policy.parallel_exchange_cost(first.bits, first.source) : 0;
                if (exchange) {
                    moves_cost += exchange;
                    moves.erase(partner);
                    moves.erase(moves.begin());
                } else {
                    ++moves_cost;
                    // Represent the parked input with a temporary outside
                    // the copy graph's physical register set.
                    for (auto& move : moves)
                        if (move.source == first.target) move.source = UINT32_MAX;
                }
            }
            cost += moves_cost * (weighted ? edge.weight : 1);
        }
        return cost;
    };
    const auto closes_cycle = [&](std::uint32_t id, RegisterCandidate color) {
        const auto color_of = [&](const CopyEndpoint& end) -> std::optional<std::uint32_t> {
            if (!end.value) return end.physical;
            if (*end.value == id) return color.first;
            const auto assigned = assignments[*end.value];
            return assigned ? std::optional<std::uint32_t>{assigned->value} : std::nullopt;
        };
        for (auto copy : problem.copies_of[id]) {
            std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
            std::vector<bool> own_edges;
            for (const auto& move : problem.copies[copy]) {
                const auto from = color_of(move.source), to = color_of(move.target);
                if (!from || !to || *from == *to) continue;
                edges.emplace_back(*from, *to);
                own_edges.push_back(move.source.value == id || move.target.value == id);
            }
            for (std::size_t edge = 0; edge < edges.size(); ++edge) {
                if (!own_edges[edge]) continue;
                std::vector<std::uint32_t> pending{edges[edge].second};
                std::unordered_set<std::uint32_t> seen;
                while (!pending.empty()) {
                    const auto node = pending.back(); pending.pop_back();
                    if (node == edges[edge].first) return true;
                    if (!seen.insert(node).second) continue;
                    for (const auto& [from, to] : edges) if (from == node) pending.push_back(to);
                }
            }
        }
        return false;
    };
    const auto endpoint = [&](std::uint32_t id) {
        if (!problem.values[id].endpoints.empty()) return true;
        return std::any_of(problem.values[id].affinities.begin(), problem.values[id].affinities.end(),
            [&](auto other) { return !problem.values[other].endpoints.empty(); });
    };
    DegreeTrial local;
    const bool reuse = trials && priority != DegreeOrder::Traffic && traffic.empty() && preserved_benefit.empty();
    auto& trial = !reuse ? local : priority == DegreeOrder::Endpoints ? trials->endpoints : trials->density;
    auto& order = trial.order;
    const auto earlier = [&](auto a, auto b) {
        const auto& x = problem.values[a]; const auto& y = problem.values[b];
        if (x.active != y.active) return x.active;
        if (x.unspillable != y.unspillable) return x.unspillable;
        if (!preserved_benefit.empty() && preserved_benefit[a] != preserved_benefit[b])
            return preserved_benefit[a] > preserved_benefit[b];
        if (!traffic.empty() && traffic[a] != traffic[b]) return traffic[a] > traffic[b];
        if (endpoint_rank(x) != endpoint_rank(y)) return endpoint_rank(x) > endpoint_rank(y);
        if (x.rematerializable != y.rematerializable) return !x.rematerializable;
        if (endpoint(a) != endpoint(b)) return endpoint(a);
        if (priority == DegreeOrder::Density) {
            const auto left = static_cast<long double>(x.spill_cost) / static_cast<long double>(x.length + 1);
            const auto right = static_cast<long double>(y.spill_cost) / static_cast<long double>(y.length + 1);
            if (left != right) return left > right;
        }
        if (policy.prioritize_spill_cost && x.spill_cost != y.spill_cost)
            return x.spill_cost > y.spill_cost;
        if (x.neighbors.size() != y.neighbors.size()) return x.neighbors.size() > y.neighbors.size();
        if (x.uses != y.uses) return x.uses > y.uses;
        return a < b;
    };
    if (order.empty()) {
        order.resize(count);
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), earlier);
        if (reuse && !policy.evict && !policy.evict_splits && !policy.amortize_register_saves)
            trial.choices.resize(count);
    }
    std::vector<Occupants> covering, starting;
    std::vector<std::optional<std::uint64_t>> splits;
    std::vector<RegisterCandidate> preferred, split_colors;
    std::vector<const RegisterCandidate*> available(file.units.size());
    const auto eviction_limit = 4 * count + 64;
    std::size_t evictions = 0;
    const auto color_value = [&](std::uint32_t id, std::vector<std::uint32_t>& evicted) {
        const auto& value = problem.values[id];
        if (!value.active || assignments[id]) return;
        // Exclude decisions that reserve or move other colors, price
        // copies, or depend on a partner's own interference graph.
        // For a plain greedy choice only the occupied units, paid saves
        // and partner colors can change its ranking. More exclusions
        // cannot promote a different choice while the winner stays legal.
        DegreeTrial::Choice* record = nullptr;
        if (!trial.choices.empty() && value.backedges.empty() && value.ranked_endpoints.empty() &&
            value.calls.empty() && problem.copies_of[id].empty() &&
            value.affinities.size() <= 1 && value.destructive.size() <= 1) {
            std::uint64_t busy = 0, saved = 0;
            bool fits = true;
            const auto include = [&](std::uint64_t& mask, std::size_t unit) {
                if (unit < 64) mask |= std::uint64_t{1} << unit;
                else fits = false;
            };
            for (auto other : value.neighbors) if (assignments[other])
                file.each_unit(views[other], [&](unsigned unit) { include(busy, unit); });
            saves.each([&](std::size_t unit) { include(saved, unit); });
            const auto partner = [&](const auto& ids) -> std::uint8_t {
                if (ids.empty() || !assignments[ids.front()]) return 0;
                const auto first = views[ids.front()].first;
                if (first >= 64) fits = false;
                return static_cast<std::uint8_t>(first + 1);
            };
            const auto affinity = partner(value.affinities), tied = partner(value.destructive);
            if (fits) {
                auto& last = trial.choices[id];
                if (last.valid && last.busy == busy && last.saved == saved &&
                    last.affinity == affinity && last.tied == tied &&
                    (!last.color.count || !file.intersects(value.forbidden, last.color))) {
                    if (last.color.count) assign(id, last.color);
                    return;
                }
                last = {busy, saved, affinity, tied, {0, 0}, true};
                record = &last;
            }
        }
        // One walk over the neighbors answers for every color: which of
        // them cover each unit, and which start there.
        const auto settle = [&] {
            covering.assign(file.units.size(), {});
            starting.assign(file.units.size(), {});
            for (auto other : value.neighbors) if (assignments[other]) {
                const auto& neighbor = problem.values[other];
                const Occupants occupant{neighbor.weight, neighbor.split_weight, true,
                                         neighbor.unspillable, !neighbor.split_weight};
                file.each_unit(views[other], [&](unsigned unit) { covering[unit].add(occupant); });
                starting[views[other].first].add(occupant);
            }
        };
        settle();
        const auto occupants = [&](RegisterCandidate color) {
            auto result = covering[color.first];
            for (unsigned unit = color.first + 1U; unit < color.first + unsigned(color.count); ++unit)
                result.add(starting[unit]);
            return result;
        };
        const auto& colors = value.candidates;
        // The accesses with which calls split it in each color, if they do.
        splits.assign(file.units.size(), std::nullopt);
        if (!value.calls.empty()) for (auto color : colors) if (split(id, color))
            splits[color.first] = policy.split_cost ? policy.split_cost(id, color) : value.split_weight;
        // Take the first candidate for each starting unit exactly once.
        // The two palette walks below consume all remaining candidates.
        preferred.clear();
        for (auto it = colors.rbegin(); it != colors.rend(); ++it) available[it->first] = &*it;
        const auto append = [&](std::uint32_t first) {
            if (auto color = std::exchange(available[first], nullptr)) preferred.push_back(*color);
        };
        const auto append_affinity = [&](bool volatile_color) {
            for (auto other : value.affinities) {
                if (assignments[other] && splits[assignments[other]->value].has_value() == volatile_color) append(assignments[other]->value);
            }
        };
        // A partner's color comes before the endpoints of partners without
        // one, which may still take the color this value takes.
        for (auto first : value.endpoints) if (!splits[first]) append(first);
        append_affinity(false);
        for (auto other : value.affinities) {
            if (assignments[other]) continue;
            for (auto first : problem.values[other].endpoints) if (!splits[first]) append(first);
        }
        for (auto color : colors) if (!splits[color.first]) append(color.first);
        append_affinity(true);
        split_colors.clear();
        for (auto color : colors) if (splits[color.first]) split_colors.push_back(color);
        if (policy.split_cost)
            std::ranges::stable_sort(split_colors, {}, [&](auto color) { return *splits[color.first]; });
        for (auto color : split_colors) append(color.first);
        const auto splits_partner = [&](RegisterCandidate color) {
            return std::any_of(value.backedges.begin(), value.backedges.end(), [&](auto other) {
                return problem.values[other].active && !assignments[other] &&
                    std::find(value.neighbors.begin(), value.neighbors.end(), other) == value.neighbors.end() &&
                    (hard(other, color) || (split(other, color) && !splits[color.first]) || conflict(other, color));
            });
        };
        if (policy.price_register_saves || policy.encoding_cost || !problem.copies_of[id].empty() || !value.backedges.empty() ||
            !value.ranked_endpoints.empty() || !value.destructive.empty()) {
            const auto move_bytes = policy.copy_move_bytes ? policy.copy_move_bytes(id) : 0;
            const bool compare_splits = policy.cheaper_split && !value.calls.empty() &&
                std::ranges::any_of(split_colors, [&](auto color) {
                    return !hard(id, color) && !occupants(color).any && policy.cheaper_split(id, color);
                });
            const auto cost = [&](RegisterCandidate color) {
                const bool tied = std::any_of(value.destructive.begin(), value.destructive.end(),
                    [&](auto other) { return assignments[other] == machine::PhysicalRegisterId{color.first}; });
                const auto save_traffic = policy.price_register_saves
                    ? splits[color.first].value_or(0) + fresh_save_cost(color) : 0;
                const bool shares_affinity = policy.encoding_cost && std::any_of(
                    value.affinities.begin(), value.affinities.end(), [&](auto other) {
                        return assignments[other] == machine::PhysicalRegisterId{color.first};
                    });
                const auto edges = policy.parallel_exchange_cost ? edge_cost(id, color, !move_bytes) : 0;
                const auto encoding = policy.encoding_cost ? policy.encoding_cost(id, color) : 0U;
                const auto copies = move_bytes ? (edges + !tied) * move_bytes + save_traffic + encoding
                    : policy.parallel_exchange_cost ? edges + (!tied ? entry_edge_weight : 0)
                    : static_cast<std::uint64_t>(closes_cycle(id, color));
                // Prefer an intact volatile or already paid color. Only
                // a cheap call split can outrank opening another save.
                const auto rank = splits[color.first]
                    ? (compare_splits && policy.cheaper_split(id, color) ? 1 : 3)
                    : (compare_splits && fresh_save_cost(color) ? 2 : 0);
                return std::tuple{rank, -static_cast<std::int64_t>(endpoint_rank(value, color.first)),
                                  !move_bytes && !policy.parallel_exchange_cost && !tied, splits_partner(color),
                                  copies, !tied,
                                  save_traffic, !shares_affinity,
                                  encoding};
            };
            using Cost = decltype(cost(RegisterCandidate{}));
            if (policy.evict_splits && value.split_weight && !split_colors.empty() &&
                evictions < eviction_limit) {
                // The second eviction search needs the full original
                // ranking, even after the first removes neighbors.
                std::vector<std::pair<Cost, RegisterCandidate>> ranked;
                ranked.reserve(preferred.size());
                for (auto color : preferred) ranked.emplace_back(cost(color), color);
                std::stable_sort(ranked.begin(), ranked.end(), [](const auto& x, const auto& y) {
                    return x.first < y.first;
                });
                for (std::size_t i = 0; i < ranked.size(); ++i) preferred[i] = ranked[i].second;
            } else {
                // The first search chooses a free color, or the lightest
                // evictable occupants. Only ties use the stable cost order.
                std::optional<RegisterCandidate> best;
                std::optional<Cost> best_cost;
                std::pair<bool, std::uint64_t> weight{};
                for (auto color : preferred) {
                    const auto held_by = occupants(color);
                    if (held_by.any && (!policy.evict || evictions >= eviction_limit ||
                                        held_by.unspillable || held_by.weight >= value.weight)) continue;
                    const auto key = std::pair{held_by.any, held_by.weight};
                    if ((best && weight < key) || hard(id, color)) continue;
                    if (best && weight == key) {
                        if (!best_cost) best_cost = cost(*best);
                        const auto price = cost(color);
                        if (!(price < *best_cost)) continue;
                        best_cost = price;
                    } else {
                        best_cost.reset();
                    }
                    weight = key;
                    best = color;
                    // An intact, free color with no save or encoding cost
                    // cannot lose a tie unless a partner or endpoint can
                    // distinguish the remaining colors.
                    if (!held_by.any && !splits[color.first] &&
                        value.ranked_endpoints.empty() && value.backedges.empty() &&
                        problem.copies_of[id].empty() && value.destructive.empty() &&
                        (!policy.encoding_cost || (value.affinities.empty() && !policy.encoding_cost(id, color))) &&
                        !fresh_save_cost(color)) break;
                }
                if (!best) return;
                preferred.assign(1, *best);
            }
        }
        auto selected = std::find_if(preferred.begin(), preferred.end(), [&](auto color) { return !hard(id, color) && !occupants(color).any; });
        if (selected == preferred.end() && policy.evict && evictions < eviction_limit) {
            auto lightest = value.weight;
            for (auto at = preferred.begin(); at != preferred.end(); ++at) {
                const auto there = occupants(*at);
                if (there.any && !there.unspillable && there.weight < lightest && !hard(id, *at)) {
                    lightest = there.weight;
                    selected = at;
                }
            }
            if (selected != preferred.end()) {
                ++evictions;
                for (auto other : value.neighbors) if (held(other, *selected)) {
                    assign(other, std::nullopt); evicted.push_back(other);
                }
                settle();
            }
        }
        // A value that its color would split takes a color that its calls
        // split less, or not at all, from neighbors that also cross calls
        // and whose splits weigh less in total; they take other colors.
        if (selected != preferred.end() && policy.evict_splits && value.split_weight &&
            splits[selected->first] && evictions < eviction_limit) {
            auto lightest = *splits[selected->first];
            auto better = preferred.end();
            for (auto at = preferred.begin(); at != preferred.end(); ++at) {
                const auto split_accesses = splits[at->first].value_or(0);
                if (split_accesses >= lightest || hard(id, *at)) continue;
                const auto there = occupants(*at);
                const auto weight = split_accesses + there.split_weight;
                if (!there.unspillable && !there.unsplit && weight < lightest) {
                    lightest = weight;
                    better = at;
                }
            }
            if (better != preferred.end()) {
                ++evictions;
                for (auto other : value.neighbors) if (held(other, *better)) {
                    assign(other, std::nullopt); evicted.push_back(other);
                }
                selected = better;
            }
        }
        if (selected == preferred.end()) return;
        // A cold value can span a hot call without being used in its loop.
        // In the traffic trial, leave it in its home if saving and restoring
        // the register at every call costs more than its actual accesses.
        if (!traffic.empty() && !value.unspillable && splits[selected->first].value_or(0) > traffic[id]) return;
        if (record) record->color = *selected;
        assign(id, *selected);
        // Reserve a selected endpoint for the connected part of its copy
        // web before an unrelated range can take it.
        if (!splits[selected->first] && std::ranges::any_of(value.ranked_endpoints, [&](const auto& edge) {
                return edge.unit == selected->first && edge.reserve_affinities;
            })) {
            std::vector<std::uint32_t> connected{id};
            const auto reserve = [&](std::uint32_t other) {
                const auto& partner = problem.values[other];
                if (!partner.active || assignments[other] || hard(other, *selected) ||
                    std::ranges::find(partner.candidates, *selected) == partner.candidates.end() ||
                    endpoint_rank(partner, selected->first) != endpoint_rank(partner) ||
                    split(other, *selected) || conflict(other, *selected)) return;
                assign(other, *selected);
                connected.push_back(other);
            };
            for (std::size_t next = 0, backedge = 0; next < connected.size(); ++next) {
                // Close the loop-carried chains before following forward
                // copies, which may lead to an interfering recurrence.
                for (; backedge < connected.size(); ++backedge)
                    for (auto other : problem.values[connected[backedge]].backedges) reserve(other);
                const auto& partner = problem.values[connected[next]];
                for (auto other : partner.affinities)
                    if (!problem.values[other].backedges.empty()) reserve(other);
                for (auto other : partner.affinities) reserve(other);
                for (auto other : partner.destructive) reserve(other);
            }
        }
        for (auto other : value.backedges) {
            if (!problem.values[other].active || assignments[other] || hard(other, *selected) ||
                std::find(problem.values[other].candidates.begin(), problem.values[other].candidates.end(), *selected) == problem.values[other].candidates.end() ||
                (split(other, *selected) && !splits[selected->first]) ||
                std::find(value.neighbors.begin(), value.neighbors.end(), other) != value.neighbors.end() || conflict(other, *selected)) continue;
            assign(other, *selected);
        }
        // With such evictions, a loop partner colored earlier joins the color
        // where it can, so that their back edge needs no copy.
        if (policy.evict_splits) for (auto other : value.backedges) {
            if (!assignments[other] || assignments[other]->value == selected->first) continue;
            const auto current = candidate(other, assignments[other]->value);
            const auto& colors_of = problem.values[other].candidates;
            if (hard(other, *selected) ||
                std::find(colors_of.begin(), colors_of.end(), *selected) == colors_of.end() ||
                (split(other, *selected) && !split(other, current)) ||
                std::find(value.neighbors.begin(), value.neighbors.end(), other) != value.neighbors.end() ||
                conflict(other, *selected)) continue;
            assign(other, *selected);
        }
    };
    std::vector<std::uint32_t> pending;
    const auto color_chain = [&](std::uint32_t id) {
        pending.push_back(id);
        std::optional<std::uint32_t> previous;
        RegisterCandidate displaced;
        while (!pending.empty()) {
            const auto next = pending.back();
            pending.pop_back();
            const auto before = changes;
            const auto prior_evictions = evictions;
            const auto depth = pending.size();
            color_value(next, pending);
            // Two values can keep evicting each other when a color splits
            // them more often than their general split weights predict.
            // A single eviction and assignment followed by its exact
            // inverse restores both the coloring and the work list. Skip
            // whole periods only, preserving the last partial period.
            if (pending.size() == depth + 1 && changes == before + 2 &&
                evictions == prior_evictions + 1 && assignments[next]) {
                if (previous == pending.back() && views[next] == displaced)
                    evictions += (eviction_limit - evictions) / 2 * 2;
                previous = next;
                displaced = views[pending.back()];
            } else {
                previous.reset();
            }
        }
    };
    for (auto id : order) color_chain(id);
    if (policy.price_register_saves) {
        // A preserved unit with one holder can be released by recoloring
        // the holder and at most one interfering range.
        const auto copy_cost = [&](std::uint32_t id, RegisterCandidate color) {
            const auto& value = problem.values[id];
            const auto misses = [&](const auto& partners) {
                return std::ranges::count_if(partners, [&](auto partner) {
                    return assignments[partner] && assignments[partner]->value != color.first;
                });
            };
            return misses(value.affinities) + misses(value.destructive);
        };
        const auto can_move = [&](std::uint32_t id, RegisterCandidate from, RegisterCandidate to) {
            return from != to && from.count == 1 && to.count == 1 &&
                (!own.preserved_bits[to.first] || saves.contains(to.first)) &&
                endpoint_rank(problem.values[id], to.first) >= endpoint_rank(problem.values[id], from.first) &&
                !hard(id, to) && !split(id, to) && copy_cost(id, to) <= copy_cost(id, from);
        };
        for (auto id : order) {
            if (!assignments[id]) continue;
            const auto from = candidate(id, assignments[id]->value);
            if (from.count != 1 || holders[from.first] != 1 || fixed_saves.contains(from.first)) continue;
            for (auto to : problem.values[id].candidates) {
                if (!can_move(id, from, to)) continue;
                std::optional<std::uint32_t> blocker;
                bool multiple = false;
                for (auto neighbor : problem.values[id].neighbors) if (held(neighbor, to)) {
                    if (blocker) { multiple = true; break; }
                    blocker = neighbor;
                }
                if (multiple) continue;
                if (!blocker) { assign(id, to); break; }
                const auto old = candidate(*blocker, assignments[*blocker]->value);
                const auto& alternatives = problem.values[*blocker].candidates;
                const auto other = std::ranges::find_if(alternatives, [&](auto color) {
                    return color != from && can_move(*blocker, old, color) && !conflict(*blocker, color);
                });
                if (other == alternatives.end()) continue;
                assign(*blocker, *other);
                assign(id, to);
                break;
            }
        }
    }
    if (policy.encoding_cost && !policy.copy_move_bytes) {
        // A cheap encoding can be occupied by a range that gains less from
        // it. Swap single-unit colors without breaking existing copy ties.
        const auto can_move = [&](std::uint32_t id, RegisterCandidate from, RegisterCandidate to) {
            const auto& value = problem.values[id];
            const auto shares = [&](std::uint32_t other) { return held(other, from); };
            return endpoint_rank(value, from.first) == endpoint_rank(value, to.first) &&
                !hard(id, to) && !split(id, from) && !split(id, to) &&
                std::ranges::find(value.candidates, to) != value.candidates.end() &&
                !std::ranges::any_of(value.affinities, shares) &&
                !std::ranges::any_of(value.destructive, shares);
        };
        for (auto id : order) {
            if (!assignments[id]) continue;
            const auto from = candidate(id, assignments[id]->value);
            const auto before = policy.encoding_cost(id, from);
            if (from.count != 1 || !before) continue;
            for (auto to : problem.values[id].candidates) {
                const auto after = policy.encoding_cost(id, to);
                if (to.count != 1 || after >= before || !can_move(id, from, to)) continue;
                std::optional<std::uint32_t> blocker;
                bool multiple = false;
                for (auto neighbor : problem.values[id].neighbors) if (held(neighbor, to)) {
                    if (blocker) { multiple = true; break; }
                    blocker = neighbor;
                }
                if (multiple) continue;
                if (!blocker) {
                    if (fresh_save_cost(to)) continue;
                } else {
                    if (!can_move(*blocker, to, from) ||
                        after + policy.encoding_cost(*blocker, from) >= before + policy.encoding_cost(*blocker, to) ||
                        std::ranges::any_of(problem.values[*blocker].neighbors,
                            [&](auto neighbor) { return neighbor != id && held(neighbor, from); })) continue;
                    assign(*blocker, from);
                }
                assign(id, to);
                break;
            }
        }
    }
    if (policy.price_register_saves && policy.amortize_register_saves) {
        // Capacity paid for once can serve many nonoverlapping ranges.
        // Keep mandatory saves and those that remove their cost in spills.
        std::vector<std::uint64_t> benefits(file.units.size());
        DenseSet priced(file.units.size()), unpriced(file.units.size());
        for (const auto& value : problem.values) if (value.fresh_save_budget)
            for (auto color : value.candidates) file.each_unit(color, [&](unsigned unit) { priced.insert(unit); });
        for (const auto id : order) if (assignments[id]) {
            const auto color = candidate(id, assignments[id]->value);
            const auto& value = problem.values[id];
            file.each_unit(color, [&](unsigned unit) {
                if (!value.fresh_save_budget || value.unspillable)
                    unpriced.insert(unit);
                else
                    benefits[unit] += *value.fresh_save_budget;
            });
        }
        priced.subtract(unpriced);
        priced.subtract(fixed_saves);
        priced.each([&](std::size_t unit) {
            if (!own.preserved_bits[unit]) return;
            const auto cost = policy.save_cost ? policy.save_cost(saves, static_cast<std::uint16_t>(unit)) : 1U;
            const auto benefit = policy.save_benefit
                ? policy.save_benefit(assignments, static_cast<std::uint16_t>(unit), benefits[unit])
                : benefits[unit];
            if (cost > benefit) rejected_saves.insert(unit);
        });
        std::vector<std::uint32_t> withdrawn;
        for (const auto id : order) if (assignments[id] &&
                file.intersects(rejected_saves, candidate(id, assignments[id]->value))) {
            assign(id, std::nullopt);
            withdrawn.push_back(id);
        }
        for (auto id : withdrawn) color_chain(id);
    }
    return static_cast<std::size_t>(std::count_if(order.begin(), order.end(), [&](auto id) {
        return problem.values[id].active && !assignments[id];
    }));
}
}

bool AllocationProblem::needs_call_split(std::uint32_t id, RegisterCandidate color, unsigned bits) const {
    return std::any_of(values[id].calls.begin(), values[id].calls.end(), [&](auto call) {
        return !calls[call].preservation.preserves(color, bits);
    });
}

static std::size_t color_trials(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    DegreeTrials* trials);

// The joins that mostly forward a value that a loop carries without a
// register: J in H = phi(initial, J), J = phi(H, H, ..., update), where nothing
// else reads J in the loop and one home can hold both. In a register J loads H
// on every path that leaves it alone, and the header stores it again. Maps
// each such J with a register, also in chains, to its H. With `any`, as if no
// value had a register.
static std::vector<std::optional<std::uint32_t>> forwarding_joins(
    const machine::Function& function, const AllocationProblem& problem, const InstructionPredicate& is_phi,
    bool any = false) {
    const auto count = problem.values.size();
    const auto without = [&](std::uint32_t id) {
        return problem.values[id].active && (any || !function.virtual_register_assignments[id]);
    };
    std::vector<std::optional<std::uint32_t>> joins(count);
    const auto root = [&](std::uint32_t id) { return joins[id].value_or(id); };
    std::unordered_map<std::uint32_t, std::size_t> blocks;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) blocks.emplace(function.blocks[b].id.value, b);
    std::vector<unsigned> depths(function.blocks.size());
    if (indexed_blocks(function)) depths = loop_depths(function);
    for (bool changed = true; changed;) {
        changed = false;
        // The deepest edge on which a join feeds a value without a register,
        // and the deepest one to a value with a register.
        struct Feeds {
            std::optional<std::uint32_t> target;
            unsigned depth{}, others{}, uses{};
        };
        std::vector<Feeds> feeds(count);
        for (std::size_t b = 0; b < function.blocks.size(); ++b) for (const auto& phi : function.blocks[b].instructions) {
            if (!is_phi(phi)) continue;
            const auto target = phi.defs.front().id;
            const bool home = joins[target] || without(target);
            for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
                const auto use = std::get<machine::RegisterOperand>(phi.operands[i + 1]).value;
                if (!virtual_reg(use)) continue;
                auto& feed = feeds[use.id];
                const auto depth = 1 + std::min(depths[b], depths[blocks.at(std::get<machine::BlockOperand>(phi.operands[i]).target.value)]);
                ++feed.uses;
                if (!home) feed.others = std::max(feed.others, depth);
                else if (depth > feed.depth) feed.target = root(target), feed.depth = depth;
            }
        }
        for (const auto& block : function.blocks) for (const auto& phi : block.instructions) {
            if (!is_phi(phi)) continue;
            const auto join = phi.defs.front();
            const auto& feed = feeds[join.id];
            const auto target = feed.target;
            const auto& value = problem.values[join.id];
            if (!target || feed.depth <= feed.others || feed.uses != value.uses || (!any && without(join.id)) || *target == join.id ||
                joins[join.id] || !value.calls.empty() ||
                function.virtual_registers[*target] != join.mode ||
                function.virtual_register_classes[*target] != function.virtual_register_classes[join.id] ||
                std::ranges::find(value.neighbors, *target) != value.neighbors.end()) continue;
            const auto unchanged = std::ranges::count_if(phi.uses, [&](Register use) {
                return virtual_reg(use) && root(use.id) == *target;
            });
            if (static_cast<std::size_t>(unchanged) <= phi.uses.size() / 2) continue;
            joins[join.id] = target;
            changed = true;
        }
    }
    return joins;
}

// Such a join needs no register either.
static void withdraw_joins(machine::Function& function, const AllocationProblem& problem, const InstructionPredicate& is_phi) {
    const auto joins = forwarding_joins(function, problem, is_phi);
    for (std::uint32_t id = 0; id < joins.size(); ++id) if (joins[id]) function.virtual_register_assignments[id].reset();
}

namespace {

// Exchanges registers between values while the accesses to memory get
// cheaper. The colorings before take values in an order; whatever comes late
// keeps nothing even if it costs more than all that stand in its way.
class HomeExchange {
public:
    HomeExchange(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
                 const AllocationPolicy& policy, const AllocationProblem& problem,
                 const std::vector<std::optional<machine::PhysicalRegisterId>>& fixed)
        : function_(function), colors_(function.virtual_register_assignments), file_(file), own_(own), policy_(policy),
          problem_(problem), fixed_(fixed), interfere_(problem), values_(problem.values.size()), units_(file.units.size()) {
        bool dispatch = false;
        std::vector<Price> runs(function.blocks.size(), Price{1, 1});
        if (policy.exchange == AllocationPolicy::Exchange::Speed) {
            const auto flow = estimated_block_frequencies(function, 65536);
            const auto depth = loops(function, problem.live).weights;
            for (const auto& block : function.blocks)
                dispatch |= multiway_dispatch(block) && depth[block.id.value] > depth[function.entry.value];
            // The depth says nothing about the handlers of an interpreter.
            for (std::size_t b = 0; b < runs.size(); ++b)
                runs[b] = {static_cast<std::int64_t>(flow[b]), static_cast<std::int64_t>(dispatch ? flow[b] : depth[b])};
        }
        entry_ = runs[function.entry.value];
        for (const auto& call : problem.calls) calls_.push_back(2 * access * runs[call.block]);
        find_joins();
        price(runs, dispatch ? access * static_cast<std::int64_t>(policy.dispatch_load_cost) : 0);
    }

    void run() {
        for (unsigned round = 0; round < 4; ++round) {
            const bool admitted = admit(), divided = divide();
            if (!admitted && !divided) break;
        }
    }

private:
    // By the estimated flow and by loop depth alone. The first says little
    // about loops with several exits, the second nothing about branches.
    struct Price {
        std::int64_t flow{}, depth{};
        Price& operator+=(Price other) { flow += other.flow; depth += other.depth; return *this; }
        friend Price operator+(Price a, Price b) { return a += b; }
        friend Price operator-(Price a, Price b) { return {a.flow - b.flow, a.depth - b.depth}; }
        friend Price operator*(std::int64_t times, Price a) { return {times * a.flow, times * a.depth}; }
    };
    // In units of a copy between registers.
    static constexpr std::int64_t access = 2;
    static constexpr std::int64_t never = INT64_MAX / 65536;
    static constexpr std::uint32_t alone = UINT32_MAX;
    struct Link {
        Register other;
        Price runs;
    };
    struct Value {
        // What it costs in memory, and what it costs there in one home with
        // the joins that would forward it.
        Price memory, together;
        std::vector<Link> links;
        std::vector<std::uint32_t> joins;
        std::uint32_t group{alone};
        bool settled{};
        // The saves around calls in the color `priced`.
        Price saves;
        std::uint32_t priced{alone};
    };
    struct Blocking {
        Price loss;
        std::uint32_t count{}, last{};
    };

    void find_joins() {
        const auto joins = forwarding_joins(function_, problem_, policy_.is_phi, true);
        for (std::uint32_t id = 0; id < joins.size(); ++id) {
            if (!joins[id]) continue;
            auto root = *joins[id];
            for (std::size_t steps = 0; joins[root] && steps < joins.size(); ++steps) root = *joins[root];
            if (joins[root]) continue;
            values_[id].group = values_[root].group = root;
            values_[root].joins.push_back(id);
        }
        // A value that shares its home with them stays there.
        for (std::uint32_t id = 0; id < joins.size(); ++id)
            if (!values_[id].joins.empty() && !colors_[id]) settle(id);
    }
    void price(const std::vector<Price>& runs, std::int64_t delay) {
        const auto charge = [&](Register reg, Price cost, bool inside = false) {
            if (!virtual_reg(reg)) return;
            auto& value = values_[reg.id];
            value.memory += cost;
            if (value.group != alone && !inside) values_[value.group].together += cost;
        };
        const auto link = [&](Register to, Register from, Price times) {
            if (virtual_reg(to)) values_[to.id].links.push_back({from, times});
            if (virtual_reg(from)) values_[from.id].links.push_back({to, times});
        };
        for (const auto& block : function_.blocks) for (const auto& op : block.instructions) {
            const auto times = runs[block.id.value];
            if (policy_.is_phi(op)) {
                const auto to = op.defs.front();
                charge(to, access * times, true);
                for (std::size_t i = 0; i + 1 < op.operands.size(); i += 2) {
                    const auto use = std::get<machine::RegisterOperand>(op.operands[i + 1]).value;
                    if (use == to) continue;
                    const auto from = runs[std::get<machine::BlockOperand>(op.operands[i]).target.value];
                    const Price trips{std::min(times.flow, from.flow), std::min(times.depth, from.depth)};
                    const auto group = values_[to.id].group;
                    const bool inside = group != alone && virtual_reg(use) && values_[use.id].group == group;
                    const auto formation = virtual_reg(use) ? problem_.values[use.id].formation : std::nullopt;
                    charge(use, (formation ? *formation : access) * trips, inside);
                    if (group != alone && !inside) values_[group].together += access * trips;
                    link(to, use, trips);
                }
                continue;
            }
            const auto formation = [&](Register reg) {
                return virtual_reg(reg) ? problem_.values[reg.id].formation : std::nullopt;
            };
            for (const auto def : op.defs) if (!formation(def)) charge(def, access * times);
            const bool waits = op.may_load || op.kind == InstructionKind::ConditionalBranch;
            for (const auto use : op.uses)
                charge(use, (formation(use) ? *formation(use) : access + (waits ? delay : 0)) * times);
            if (op.kind == InstructionKind::Copy && !op.spill_value && op.defs.size() == 1 && op.uses.size() == 1)
                link(op.defs.front(), op.uses.front(), times);
        }
    }
    void settle(std::uint32_t id) {
        values_[id].settled = true;
        for (const auto join : values_[id].joins) values_[join].settled = true;
    }

    // An exchange must pay for the moves that it can add, and for what the
    // estimate does not know.
    [[nodiscard]] static bool pays(Price gain, Price loss) {
        return gain.flow > loss.flow + loss.flow / 2 && gain.depth >= loss.depth;
    }
    [[nodiscard]] bool waits(std::uint32_t id) const {
        return problem_.values[id].active && !colors_[id] && !fixed_[id] && !values_[id].settled;
    }
    [[nodiscard]] RegisterCandidate color(std::uint32_t id) const {
        return candidate_for(problem_.values[id], colors_[id]->value);
    }
    // The saves around the calls that change a color, and the longer
    // instructions that it needs, which count at size goals.
    [[nodiscard]] Price saves(std::uint32_t id, RegisterCandidate color) const {
        Price cost;
        for (const auto index : problem_.values[id].calls)
            if (!problem_.calls[index].preservation.preserves(color, function_.virtual_registers[id].bits)) cost += calls_[index];
        if (policy_.exchange == AllocationPolicy::Exchange::Size && policy_.encoding_cost)
            cost += std::int64_t{policy_.encoding_cost(id, color)} * Price{1, 1};
        return cost;
    }
    // The copies that a color makes unnecessary.
    [[nodiscard]] Price shared(std::uint32_t id, std::uint32_t color) const {
        Price saved;
        for (const auto& [other, runs] : values_[id].links)
            if (virtual_reg(other) ? colors_[other.id] && colors_[other.id]->value == color : other.id == color) saved += runs;
        return saved;
    }
    // What a value saves in its register, at least nothing.
    [[nodiscard]] Price kept(std::uint32_t id) {
        auto& value = values_[id];
        if (fixed_[id] || problem_.values[id].unspillable) return {never, never};
        if (value.priced != colors_[id]->value) {
            value.saves = saves(id, color(id));
            value.priced = colors_[id]->value;
        }
        auto saved = value.memory + shared(id, colors_[id]->value);
        if (!value.joins.empty()) {
            // The copies between the value and those joins end as well.
            saved = value.together;
            for (const auto& [other, runs] : value.links)
                if (virtual_reg(other) && values_[other.id].group == id && colors_[other.id] && colors_[other.id] != colors_[id])
                    saved = saved - runs;
        }
        saved = saved - value.saves;
        return {std::max<std::int64_t>(0, saved.flow), std::max<std::int64_t>(0, saved.depth)};
    }
    [[nodiscard]] Price gained(std::uint32_t id, RegisterCandidate color) const {
        const auto& value = problem_.values[id];
        if (!file_.available(color) || file_.intersects(value.forbidden, color)) return {};
        if (policy_.priority == AllocationPriority::Weight && !allow_call_split(policy_, value) &&
            problem_.needs_call_split(id, color, function_.virtual_registers[id].bits)) return {};
        auto cost = saves(id, color);
        file_.each_unit(color, [&](unsigned unit) {
            if (unit < own_.preserved_bits.size() && own_.preserved_bits[unit] && !taken_[unit]) cost += 2 * access * entry_;
        });
        return values_[id].memory - cost + shared(id, color.first);
    }
    // Which neighbors hold each unit, and what they save there together.
    void look(std::uint32_t id) {
        std::ranges::fill(units_, Blocking{});
        for (const auto other : problem_.values[id].neighbors) {
            if (!colors_[other]) continue;
            const auto cost = kept(other);
            file_.each_unit(color(other), [&](unsigned unit) {
                auto& at = units_[unit];
                at.loss += cost;
                ++at.count;
                at.last = other;
            });
        }
    }
    [[nodiscard]] std::vector<std::uint32_t> waiting() const {
        std::vector<std::uint32_t> order;
        for (std::uint32_t id = 0; id < colors_.size(); ++id) if (waits(id)) order.push_back(id);
        std::ranges::stable_sort(order, std::greater{}, [&](auto id) { return values_[id].memory.flow; });
        return order;
    }
    void put(std::uint32_t id, RegisterCandidate color) {
        colors_[id] = machine::PhysicalRegisterId{color.first};
        file_.each_unit(color, [&](unsigned unit) { taken_[unit] = true; });
    }
    // For good, if joins share its home then.
    void leave(std::uint32_t id) {
        colors_[id].reset();
        if (values_[id].joins.empty()) return;
        for (const auto join : values_[id].joins) colors_[join].reset();
        settle(id);
    }

    // One value takes the register of neighbors that cost less together.
    bool admit() {
        taken_.assign(file_.units.size(), false);
        for (std::uint32_t id = 0; id < colors_.size(); ++id)
            if (colors_[id] && problem_.values[id].active) put(id, color(id));
        bool changed = false;
        std::size_t budget = 4 * colors_.size();
        for (const auto first : waiting()) {
            // Those that leave look for another place, cheaper each time.
            std::vector<std::uint32_t> pending{first};
            while (!pending.empty() && budget) {
                --budget;
                const auto id = pending.back();
                pending.pop_back();
                look(id);
                std::optional<RegisterCandidate> best;
                std::int64_t most = 0;
                for (const auto candidate : problem_.values[id].candidates) {
                    const auto gain = gained(id, candidate);
                    if (gain.flow <= most) continue;
                    Price loss;
                    file_.each_unit(candidate, [&](unsigned unit) { loss += units_[unit].loss; });
                    if (!pays(gain, loss) || gain.flow - loss.flow <= most) continue;
                    most = gain.flow - loss.flow;
                    best = candidate;
                }
                if (!best) continue;
                changed = true;
                const auto start = static_cast<std::ptrdiff_t>(pending.size());
                for (const auto other : problem_.values[id].neighbors) {
                    if (!colors_[other] || !file_.overlaps(color(other), *best)) continue;
                    leave(other);
                    if (waits(other)) pending.push_back(other);
                }
                std::stable_sort(pending.begin() + start, pending.end(),
                                 [&](auto a, auto b) { return values_[a].memory.flow < values_[b].memory.flow; });
                put(id, *best);
            }
        }
        return changed;
    }

    // One value leaves its register to several that it alone keeps out and
    // that do not meet each other.
    bool divide() {
        struct Offer {
            Price gain;
            std::uint32_t id;
            RegisterCandidate color;
        };
        std::map<std::uint32_t, std::vector<Offer>> offers;
        for (const auto id : waiting()) {
            look(id);
            for (const auto candidate : problem_.values[id].candidates) {
                if (candidate.count != 1 || units_[candidate.first].count != 1) continue;
                const auto gain = gained(id, candidate);
                const auto holder = units_[candidate.first].last;
                if (!pays(gain, {}) || kept(holder).flow == never || color(holder).count != 1) continue;
                auto& list = offers[holder];
                if (list.empty() || list.back().id != id) list.push_back({gain, id, candidate});
                else if (list.back().gain.flow < gain.flow) list.back() = {gain, id, candidate};
            }
        }
        std::vector<std::uint32_t> holders;
        for (const auto& [holder, list] : offers) holders.push_back(holder);
        std::ranges::stable_sort(holders, {}, [&](auto id) { return kept(id).flow; });
        bool changed = false;
        for (const auto holder : holders) {
            if (!colors_[holder]) continue;
            Price total;
            std::vector<Offer> chosen;
            for (const auto& offer : offers[holder]) {
                if (!waits(offer.id) || offer.color != color(holder) ||
                    std::ranges::any_of(chosen, [&](const auto& other) { return interfere_(offer.id, other.id); }) ||
                    std::ranges::any_of(problem_.values[offer.id].neighbors, [&](auto other) {
                        return other != holder && colors_[other] && file_.overlaps(color(other), offer.color);
                    })) continue;
                chosen.push_back(offer);
                total += offer.gain;
            }
            if (chosen.empty() || !pays(total, kept(holder))) continue;
            leave(holder);
            for (const auto& offer : chosen) put(offer.id, offer.color);
            changed = true;
        }
        return changed;
    }

    machine::Function& function_;
    std::vector<std::optional<machine::PhysicalRegisterId>>& colors_;
    const RegisterFile& file_;
    const CallPreservation& own_;
    const AllocationPolicy& policy_;
    const AllocationProblem& problem_;
    // The colors from before, which stay.
    const std::vector<std::optional<machine::PhysicalRegisterId>>& fixed_;
    Interference interfere_;
    std::vector<Value> values_;
    std::vector<Price> calls_;
    std::vector<Blocking> units_;
    std::vector<bool> taken_;
    Price entry_;
};

} // namespace

static std::size_t color_values(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    DegreeTrials* trials) {
    auto& colors = function.virtual_register_assignments;
    const auto initial = colors;
    const auto uncolored = [&](std::uint32_t id) { return problem.values[id].active && !colors[id]; };
    const auto count = static_cast<std::uint32_t>(problem.values.size());
    auto remaining = color_trials(function, file, own, policy, problem, trials);
    if (!remaining || !policy.is_phi || function.calls_returns_twice) return remaining;
    // The others are colored again without the joins that need no register.
    std::optional<AllocationProblem> rest;
    for (unsigned round = 0; round < 4; ++round) {
        const auto joins = forwarding_joins(function, problem, policy.is_phi);
        if (std::ranges::none_of(joins, [](const auto& join) { return join.has_value(); })) break;
        if (!rest) rest = problem;
        for (std::uint32_t id = 0; id < count; ++id)
            if (joins[id]) rest->values[id].active = rest->values[*joins[id]].active = false;
        colors = initial;
        (void)color_trials(function, file, own, policy, *rest, nullptr);
    }
    withdraw_joins(function, problem, policy.is_phi);
    if (policy.exchange != AllocationPolicy::Exchange::None && indexed_blocks(function)) {
        HomeExchange(function, file, own, policy, problem, initial).run();
        if (policy.priority == AllocationPriority::Weight) {
            std::vector<std::uint32_t> order;
            for (std::uint32_t id = 0; id < count; ++id) if (problem.values[id].active) order.push_back(id);
            (void)mark_call_splits(function, problem, order);
        }
    }
    remaining = 0;
    for (std::uint32_t id = 0; id < count; ++id) remaining += uncolored(id);
    return remaining;
}

std::size_t color_registers(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem) {
    return color_values(function, file, own, policy, problem, nullptr);
}

void settle_home_register_effects(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, AllocationProblem& problem,
    std::optional<std::uint16_t> withdrawal_bank) {
    if (problem.home_effects.empty()) return;
    auto& assignments = function.virtual_register_assignments;
    const auto effects = std::exchange(problem.home_effects, {});
    for (auto& block : function.blocks)
        for (auto& instruction : block.instructions) instruction.home_register_effects.clear();

    const auto scan = [&](AllocationProblem& colors, bool withdraw) {
        bool changed = false;
        for (const auto& effect : effects) {
            if (!effect.triggers.empty() && std::ranges::all_of(effect.triggers,
                [&](auto id) { return assignments[id.value].has_value(); })) continue;
            effect.affected.each([&](std::size_t id) {
                if (!assignments[id]) return;
                auto& value = colors.values[id];
                const auto first = static_cast<std::uint16_t>(assignments[id]->value);
                const auto candidate = std::ranges::find(value.candidates, first, &RegisterCandidate::first);
                const auto color = candidate == value.candidates.end() ? RegisterCandidate{first} : *candidate;
                if (!file.intersects(effect.units, color)) return;
                changed = true;
                value.forbidden.unite(effect.units);
                if (withdraw) {
                    assignments[id].reset();
                } else {
                    // Keep copy partners eligible for the same replacement color.
                    for (const auto* partners : {&value.operand_affinities, &value.backedges})
                        for (auto partner : *partners) colors.values[partner].forbidden.unite(effect.units);
                }
            });
        }
        return changed;
    };
    DegreeTrials trials;
    for (unsigned round = 0; round < 4; ++round) {
        if (!scan(problem, false)) return;
        std::ranges::fill(assignments, std::nullopt);
        (void)color_values(function, file, own, policy, problem, &trials);
    }
    if (!scan(problem, true)) return;

    // Each withdrawal adds a forbidden unit. Home choices may activate
    // other effects, so keep withdrawing until the assignments are safe.
    // The rounds grow with the function: a large one keeps the last ones
    // in memory without coloring everything again.
    std::optional<AllocationProblem> bank;
    if (withdrawal_bank) {
        trials = {};
        bank = problem;
        for (std::size_t id = 0; id < bank->values.size(); ++id) {
            if (file.class_for(function.virtual_register_classes[id], function.virtual_registers[id].bits) ==
                withdrawal_bank) continue;
            auto& value = bank->values[id];
            value.active = false;
            value.candidates.clear();
        }
    }
    auto& retry = bank ? *bank : problem;
    auto colorings = 4 + 65536 / assignments.size();
    do {
        const auto previous = assignments;
        for (std::size_t id = 0; id < assignments.size(); ++id)
            if (retry.values[id].active) assignments[id].reset();
        (void)color_values(function, file, own, policy, retry, &trials);
        if (bank) for (std::size_t id = 0; id < assignments.size(); ++id)
            if (!retry.values[id].active) assignments[id] = previous[id];
    } while (scan(retry, true) && --colorings);
    while (!colorings && scan(retry, true)) {}
    withdraw_joins(function, problem, policy.is_phi);
    if (bank) for (std::size_t id = 0; id < assignments.size(); ++id)
        problem.values[id].forbidden = std::move(bank->values[id].forbidden);
}

std::vector<std::optional<std::uint32_t>> color_spill_homes(
    const machine::Function& function, const AllocationProblem& problem,
    std::vector<std::uint32_t> spill_order, std::uint32_t base, bool weight_edge_copies) {
    if (function.calls_returns_twice) {
        std::vector<std::optional<std::uint32_t>> separate(function.virtual_registers.size());
        for (const auto id : spill_order) separate[id] = base++;
        return separate;
    }
    std::sort(spill_order.begin(), spill_order.end(),
              [&](std::uint32_t left, std::uint32_t right) {
                  if (problem.values[left].neighbors.size() != problem.values[right].neighbors.size()) {
                      return problem.values[left].neighbors.size() >
                             problem.values[right].neighbors.size();
                  }
                  return function.virtual_registers[left].bits >
                         function.virtual_registers[right].bits;
              });
    std::vector<std::optional<std::uint32_t>> spill_colors(function.virtual_registers.size());
    std::vector<bool> spilled(function.virtual_registers.size());
    for (const auto id : spill_order) spilled[id] = true;
    HomeCopies traffic;
    for (std::size_t edge = 0; edge < problem.copies.size(); ++edge) for (const auto& move : problem.copies[edge])
        if (move.source.value && move.target.value && move.bits && *move.source.value != *move.target.value &&
            spilled[*move.source.value] && spilled[*move.target.value])
            traffic[std::minmax(*move.source.value, *move.target.value)] +=
                weight_edge_copies ? problem.copy_edges[edge].weight : 1;
    Interference interfere(problem);
    const HomeGroups groups(spilled.size(), traffic, [&](std::uint32_t a, std::uint32_t b) {
        return function.virtual_register_classes[a] != function.virtual_register_classes[b] || interfere(a, b);
    });
    // A parallel PHI copy between two homes needs both a load and a store.
    // The benefit of a home: the traffic, or for size the number, of the
    // copies that already have their other side in it.
    using Benefit = std::pair<std::uint64_t, unsigned>;
    const auto partners = [&](std::uint32_t id) {
        std::map<std::uint32_t, Benefit> matches;
        if (id >= problem.copies_of.size()) return matches;
        for (const auto edge : problem.copies_of[id]) {
            for (const auto& move : problem.copies[edge]) {
                const auto partner = move.source.value == id ? move.target.value :
                    move.target.value == id ? move.source.value : std::nullopt;
                if (!partner || !spill_colors[*partner] || !move.bits ||
                    function.virtual_register_classes[*partner] != function.virtual_register_classes[id])
                    continue;
                auto& [weight, copies] = matches[*spill_colors[*partner]];
                weight += weight_edge_copies ? problem.copy_edges[edge].weight : 1;
                ++copies;
            }
        }
        return matches;
    };
    for (const auto id : spill_order) {
        if (spill_colors[id]) continue;
        const auto group = groups[id];
        std::unordered_set<std::uint32_t> occupied;
        for (const auto member : group) for (const auto neighbor : problem.values[member].neighbors) {
            if (spill_colors[neighbor]) {
                occupied.insert(*spill_colors[neighbor]);
            }
        }
        std::uint32_t color = base;
        while (occupied.contains(color)) ++color;
        std::uint64_t best = 0;
        for (const auto& [home, benefit] : partners(id)) {
            if (benefit.first <= best || occupied.contains(home)) continue;
            color = home;
            best = benefit.first;
        }
        for (const auto member : group) spill_colors[member] = color;
    }
    // Move to another same-width home when the interference graph permits it
    // and this removes more than it introduces.
    for (const auto id : spill_order) {
        const auto original = *spill_colors[id];
        auto matches = partners(id);
        if (matches.empty()) continue;
        auto best = matches[original];
        for (const auto& [color, benefit] : matches) {
            if (benefit.first <= best.first || benefit.second < matches[original].second ||
                std::ranges::any_of(problem.values[id].neighbors, [&](auto other) {
                    return spill_colors[other] == color;
                })) continue;
            spill_colors[id] = color;
            best = benefit;
        }
    }
    return spill_colors;
}

// A join may forward the previous iteration's value on most edges and
// update it on others. Give the join the loop header's color if this
// moves the copies to fewer edges and reduces their weighted execution.
static void recolor_loop_phi_copies(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    std::vector<std::optional<RegisterCandidate>>& colors, const LiveSet& dispatch) {
    if (!indexed_blocks(function)) return;
    struct Copy {
        std::uint32_t destination, source;
    };
    struct Edge {
        std::uint32_t predecessor;
        std::vector<Copy> copies;
        bool supported{true};
    };
    std::vector<Edge> edges;
    const auto count = colors.size();
    std::vector<std::vector<std::size_t>> edges_of(count);
    std::vector<std::optional<std::uint32_t>> join_block(count);
    std::vector<bool> fixed(count);
    for (const auto& block : function.blocks) {
        if (std::ranges::any_of(block.instructions, policy.is_phi)) {
            for (const auto predecessor : block.predecessors) {
                const auto& from = function.blocks[problem.live.index(predecessor)];
                Edge edge{predecessor.value, {}, from.successors.size() == 1 &&
                    from.edge_programs.empty() && block.edge_programs.empty()};
                for (const auto& phi : block.instructions) {
                    if (!policy.is_phi(phi)) continue;
                    const auto destination = phi.defs.front();
                    for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
                        if (std::get<machine::BlockOperand>(phi.operands[i]).target != predecessor) continue;
                        const auto source = std::get<machine::RegisterOperand>(phi.operands[i + 1]).value;
                        if (virtual_reg(destination)) {
                            if (block.predecessors.size() > 1)
                                join_block[destination.id] = block.id.value;
                            edges_of[destination.id].push_back(edges.size());
                        }
                        if (virtual_reg(source) && source != destination)
                            edges_of[source.id].push_back(edges.size());
                        if (!virtual_reg(destination) || !virtual_reg(source) || destination.mode != source.mode ||
                            !colors[destination.id] || !colors[source.id] ||
                            colors[destination.id]->count != 1 || colors[source.id]->count != 1) {
                            edge.supported = false;
                        } else {
                            edge.copies.push_back({destination.id, source.id});
                        }
                        break;
                    }
                }
                edges.push_back(std::move(edge));
            }
        }
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != InstructionKind::Copy) continue;
            for (const auto* operands : {&instruction.defs, &instruction.uses})
                for (const auto reg : *operands)
                    if (virtual_reg(reg)) fixed[reg.id] = true;
        }
    }

    std::optional<std::vector<std::uint64_t>> frequency;
    for (std::uint32_t id = 0; id < count; ++id) {
        const auto& value = problem.values[id];
        if (!join_block[id] || fixed[id] || !colors[id] || colors[id]->count != 1 ||
            !value.destructive.empty() || !value.endpoints.empty() ||
            !value.ranked_endpoints.empty() || !value.operand_affinities.empty()) continue;
        const auto original = *colors[id];
        for (const auto partner : value.backedges) {
            if (!colors[partner]) continue;
            const auto color = *colors[partner];
            // A guard can separate two loop joins sharing a dispatch
            // value. The partner already pays for its preserved register.
            const bool carried = join_block[partner] && dispatch.contains(partner);
            if (color == original || color.count != 1 || (own.preserved_bits[color.first] && !carried) ||
                std::ranges::find(value.candidates, color) == value.candidates.end() ||
                file.intersects(value.forbidden, color) ||
                problem.needs_call_split(id, color, function.virtual_registers[id].bits) ||
                std::ranges::any_of(value.neighbors, [&](auto other) {
                    return colors[other] && file.overlaps(color, *colors[other]);
                })) continue;
            // Otherwise require the join itself to be the latch.
            const auto copies_to_header = [&](std::size_t index) {
                const auto& edge = edges[index];
                return edge.supported && edge.predecessor == *join_block[id] &&
                       std::ranges::any_of(edge.copies, [&](const Copy& copy) {
                           return copy.source == id && copy.destination == partner;
                       });
            };
            if (!carried && std::ranges::none_of(edges_of[id], copies_to_header)) continue;
            // Deleting a transfer cannot introduce a cycle. Adding
            // one can only close a cycle if the other transfers both
            // read its destination and write its source.
            const auto difference = [&](const Edge& edge) -> std::optional<int> {
                if (!edge.supported) return std::nullopt;
                int delta = 0;
                bool touches_candidate = false, reads = false, writes = false;
                for (const auto& copy : edge.copies) {
                    if (copy.source == copy.destination) continue;
                    const auto a = *colors[copy.destination], b = *colors[copy.source];
                    if (copy.source == id || copy.destination == id) {
                        if (touches_candidate) return std::nullopt;
                        touches_candidate = true;
                        const auto other = copy.source == id ? a : b;
                        delta += static_cast<int>(other != color) - static_cast<int>(other != original);
                    } else if (a != b) {
                        reads |= b == color || b == original;
                        writes |= a == color || a == original;
                    }
                }
                if ((reads || writes) && (!carried || !delta || (delta > 0 && reads && writes)))
                    return std::nullopt;
                return delta;
            };
            std::vector<std::pair<std::uint32_t, int>> traffic;
            int moves = 0;
            for (const auto index : edges_of[id]) {
                const auto& edge = edges[index];
                const auto delta = difference(edge);
                if (!delta) break;
                moves += *delta;
                traffic.emplace_back(edge.predecessor, *delta);
            }
            if (moves >= 0 || traffic.size() != edges_of[id].size()) continue;
            if (!frequency) frequency = estimated_block_frequencies(function, 1024);
            __int128_t weighted = 0;
            for (const auto& [from, delta] : traffic)
                weighted += static_cast<__int128_t>((*frequency)[from]) * delta;
            if (weighted >= 0) continue;
            colors[id] = color;
            function.virtual_register_assignments[id] = machine::PhysicalRegisterId{color.first};
            break;
        }
    }
}

// A join's arms can all get one color before its loop-carried consumer
// gets another. Recolor the already coalesced ranges together. Each move
// removes a PHI copy without breaking an existing copy or destructive tie.
static void coalesce_colored_copies(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    std::vector<std::optional<RegisterCandidate>>& colors, std::span<const std::uint64_t> weights = {}) {
    struct Move { std::uint32_t dst, src; std::uint64_t weight; };
    std::vector<Move> moves, copies, overwritten;
    const auto consider = [&](std::vector<Move>& list, Register dst, Register src, machine::BlockId block) {
        if (virtual_reg(dst) && virtual_reg(src) && colors[dst.id] && colors[src.id] &&
            colors[dst.id] != colors[src.id])
            list.push_back({dst.id, src.id, block.value < weights.size() ? weights[block.value] : 0});
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (policy.is_phi(instruction)) {
                for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2)
                    consider(moves, instruction.defs.front(),
                             std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value,
                             std::get<machine::BlockOperand>(instruction.operands[i]).target);
            } else if (instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
                       instruction.uses.size() == 1 && !instruction.may_load && !instruction.may_store &&
                       instruction.clobbers.empty()) {
                consider(copies, instruction.defs.front(), instruction.uses.front(), block.id);
            } else if (policy.destructive) {
                const auto ties = policy.destructive(instruction);
                const auto shared = [&](const machine::OperandTie& tie) {
                    const auto def = instruction.defs[tie.definition], use = instruction.uses[tie.use];
                    return virtual_reg(def) && virtual_reg(use) && colors[def.id] && colors[def.id] == colors[use.id];
                };
                if (std::ranges::none_of(ties, shared))
                    for (const auto& tie : ties)
                        consider(overwritten, instruction.defs[tie.definition], instruction.uses[tie.use], block.id);
            }
            // In one register such an extension emits nothing.
            for (const auto& operand : instruction.allocation_operands)
                if (operand.kind == machine::AllocationOperand::Kind::PreserveLowBits)
                    consider(copies, instruction.defs[operand.pair.definition], instruction.uses[operand.pair.use], block.id);
        }
    }
    // The copies that run most often choose first.
    if (!weights.empty())
        for (auto* list : {&moves, &copies, &overwritten})
            std::ranges::stable_sort(*list, std::greater{}, &Move::weight);
    // Resolve the joins first. Ordinary copies may then extend a web
    // without disconnecting any of its already coalesced edges.
    moves.insert(moves.end(), copies.begin(), copies.end());
    moves.insert(moves.end(), overwritten.begin(), overwritten.end());
    const bool compact = policy.priority == AllocationPriority::Weight &&
                         policy.copy_move_bytes && policy.encoding_cost;
    if (moves.empty() && !compact) return;
    std::vector<std::uint32_t> group(colors.size());
    std::vector<std::vector<std::uint32_t>> members(colors.size());
    for (std::uint32_t id = 0; id < group.size(); ++id) {
        group[id] = id;
        if (colors[id]) members[id].push_back(id);
    }
    const auto join = [&](std::uint32_t a, std::uint32_t b) {
        a = group[a];
        b = group[b];
        if (a == b) return;
        if (members[a].size() < members[b].size()) std::swap(a, b);
        for (auto id : members[b]) {
            group[id] = a;
            members[a].push_back(id);
        }
        members[b].clear();
    };
    for (std::uint32_t id = 0; id < colors.size(); ++id) {
        if (!colors[id]) continue;
        const auto& value = problem.values[id];
        for (auto ties : {&value.affinities, &value.destructive})
            for (auto other : *ties) if (colors[other] == colors[id]) join(id, other);
    }
    // Keep the calling convention's private clobber summary within the
    // palette already assigned to this function.
    DenseSet used_colors(file.units.size());
    for (const auto& color : colors) if (color) file.insert_units(used_colors, *color);
    // Values without a color make some instructions write scratch registers.
    std::vector<const AllocationHomeEffect*> scratches;
    for (const auto& effect : problem.home_effects)
        if (effect.triggers.empty() || std::ranges::any_of(effect.triggers, [&](auto id) { return !colors[id.value]; }))
            scratches.push_back(&effect);
    // Whether a web can take a color; with `leaving` after that web gives it up.
    const auto fits = [&](std::uint32_t from, RegisterCandidate color, std::optional<std::uint32_t> leaving = {}) {
        const auto old = *colors[from];
        if (old.count != color.count) return false;
        const auto& web = members[group[from]];
        for (auto id : web) {
            const auto& value = problem.values[id];
            if (std::ranges::find(value.endpoints, old.first) != value.endpoints.end() ||
                endpoint_rank(value, old.first) > endpoint_rank(value, color.first) ||
                std::ranges::find(value.candidates, color) == value.candidates.end() ||
                file.intersects(value.forbidden, color) ||
                (!leaving && problem.needs_call_split(id, color, function.virtual_registers[id].bits)) ||
                std::ranges::any_of(scratches, [&](const auto* effect) {
                    return effect->affected.contains(id) && file.intersects(effect->units, color);
                }) ||
                std::ranges::any_of(value.neighbors, [&](auto other) {
                    return colors[other] && file.overlaps(color, *colors[other]) &&
                        (!leaving || group[other] != *leaving);
                })) return false;
        }
        return true;
    };
    const auto paint = [&](std::uint32_t from, RegisterCandidate color) {
        for (auto id : members[group[from]]) {
            colors[id] = color;
            function.virtual_register_assignments[id] = machine::PhysicalRegisterId{color.first};
        }
    };
    // The weight of the calls that a web in this color must be saved around.
    const auto splits = [&](std::uint32_t from, RegisterCandidate color) {
        std::uint64_t sum = 0;
        for (auto id : members[group[from]]) {
            for (auto index : problem.values[id].calls) {
                const auto& call = problem.calls[index];
                if (call.preservation.preserves(color, function.virtual_registers[id].bits)) continue;
                const auto block = function.blocks[call.block].id.value;
                sum += block < weights.size() ? weights[block] : 1;
            }
        }
        return sum;
    };
    // An encoding choice applies to all the ranges that have to move
    // together, including both ends of an already eliminated copy.
    const auto bytes = [&](std::uint32_t web, RegisterCandidate color) {
        unsigned cost = 0;
        for (auto id : members[web]) cost += policy.encoding_cost(id, color);
        return cost;
    };
    // A third web that holds the color `from` needs to join `to` takes the
    // one that `from` gives up, if no more values are saved around calls.
    const auto exchange = [&](std::uint32_t from, RegisterCandidate color, bool shorten) {
        const auto old = *colors[from];
        std::optional<std::uint32_t> holder;
        for (auto id : members[group[from]]) {
            for (auto other : problem.values[id].neighbors) {
                if (!colors[other] || !file.overlaps(color, *colors[other])) continue;
                if (colors[other] != color || (holder && *holder != group[other])) return false;
                holder = group[other];
            }
        }
        if (!holder || !fits(from, color, holder) || !fits(*holder, old, group[from]) ||
            splits(from, color) + splits(*holder, old) > splits(from, old) + splits(*holder, color)) return false;
        if (shorten && bytes(group[from], color) + bytes(*holder, old) >=
                       bytes(group[from], old) + bytes(*holder, color)) return false;
        paint(from, color);
        paint(*holder, old);
        return true;
    };
    const auto merge = [&](const Move& move) {
        const auto [dst, src, weight] = move;
        if (colors[src] != colors[dst]) {
            if (fits(src, *colors[dst])) paint(src, *colors[dst]);
            else if (fits(dst, *colors[src])) paint(dst, *colors[src]);
            else {
                // Both existing colors can be blocked by unrelated ranges.
                // Test a common volatile color without opening a new save.
                const bool interfere = std::ranges::any_of(members[group[src]], [&](auto id) {
                    return std::ranges::any_of(problem.values[id].neighbors,
                        [&](auto other) { return group[other] == group[dst]; });
                });
                if (interfere) return false;
                const auto& candidates = problem.values[dst].candidates;
                const auto shared = std::ranges::find_if(candidates, [&](auto c) {
                    bool free = true;
                    file.each_unit(c, [&](unsigned unit) {
                        free &= used_colors.contains(unit) && !own.preserved_bits[unit];
                    });
                    return free && fits(src, c) && fits(dst, c);
                });
                if (shared != candidates.end()) {
                    paint(src, *shared);
                    paint(dst, *shared);
                } else if (!exchange(src, *colors[dst], false) && !exchange(dst, *colors[src], false)) {
                    return false;
                }
            }
        }
        join(src, dst);
        return true;
    };
    // A merged copy can free the color that an earlier one needed.
    for (std::size_t left = 0; left != moves.size();) {
        left = moves.size();
        std::erase_if(moves, merge);
    }
    // The original preference can lose to a short-lived neighbor
    // colored first. Revisit the whole web once its blockers are known.
    // Neither introduce a new save nor enlarge the clobber summary.
    if (!compact) return;
    for (std::uint32_t web = 0; web < members.size(); ++web) {
        if (members[web].empty() || colors[web]->count != 1) continue;
        const auto old = bytes(web, *colors[web]);
        if (!old) continue;
        for (auto color : problem.values[web].candidates) {
            if (color.count != 1 || !used_colors.contains(color.first) || bytes(web, color) >= old) continue;
            if (fits(web, color)) {
                paint(web, color);
                break;
            }
            if (exchange(web, color, true)) break;
        }
    }
}

void recolor_copies(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
                    const AllocationPolicy& policy, const AllocationProblem& problem,
                    std::span<const std::uint64_t> weights) {
    std::vector<std::optional<RegisterCandidate>> colors(problem.values.size());
    for (std::uint32_t id = 0; id < colors.size(); ++id)
        if (const auto assigned = function.virtual_register_assignments[id])
            colors[id] = candidate_for(problem.values[id], assigned->value);
    coalesce_colored_copies(function, file, own, policy, problem, colors, weights);
}

static LiveSet dispatch_values(const machine::Function& function, const AllocationProblem& problem) {
    LiveSet dispatch;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        const auto& block = function.blocks[b];
        if (!multiway_dispatch(block)) continue;
        dispatch.unite(problem.live.blocks[b].out);
    }
    return dispatch;
}

// If state mostly forwarded through joins needs more registers than
// survive calls, counting all the inputs as reads on every trip can
// displace the cursor or counter. Check each dispatch separately.
static bool forwarded_dispatch_pressure(const machine::Function& function, const RegisterFile& file,
    const AllocationPolicy& policy, const AllocationProblem& problem) {
    std::vector<std::size_t> forwarded(problem.values.size());
    for (const auto& block : function.blocks) for (const auto& op : block.instructions)
        if (policy.is_phi(op)) for (auto reg : op.uses)
            if (virtual_reg(reg)) ++forwarded[reg.id];
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        if (!multiway_dispatch(function.blocks[b])) continue;
        DenseSet preserved(file.units.size());
        std::size_t carried = 0;
        problem.live.blocks[b].out.each([&](std::size_t index) {
            const auto id = static_cast<std::uint32_t>(index);
            const auto& value = problem.values[id];
            if (value.calls.empty() || forwarded[id] <= value.uses / 2 ||
                function.virtual_register_classes[id] != machine::VirtualRegisterClass::Integer) return;
            ++carried;
            for (auto color : value.candidates)
                if (file.available(color) && !file.intersects(value.forbidden, color) &&
                    !problem.needs_call_split(id, color, function.virtual_registers[id].bits))
                    file.each_unit(color, [&](unsigned unit) { preserved.insert(unit); });
        });
        if (carried > preserved.count()) return true;
    }
    return false;
}

static std::size_t color_weighted(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    std::span<const std::uint64_t> traffic, std::span<const std::uint64_t> benefit,
    std::span<const std::uint64_t> frequency, const LiveSet& dispatch, std::vector<std::uint32_t>& order);

// A group of values can keep an entire frame on a call-free dispatch
// path even when each individual preserved color looks nearly free.
// Try volatile colors for the group without displacing any neighbors.
// Keep the original allocation if any value fails its split screen.
static void split_dispatch_path(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationProblem& problem,
    const AllocationPolicy& policy, std::span<const std::uint64_t> frequency) {
    const auto count = function.blocks.size();
    std::vector<bool> clear(count, true);
    for (const auto& call : problem.calls) clear[call.block] = false;
    const ReturnPaths returns(function.blocks, [&](const auto& block) {
        return clear[block.id.value] && !block.instructions.empty() &&
               block.instructions.back().kind == InstructionKind::Return;
    }, [&](const auto& block) {
        return clear[block.id.value] ? std::span(block.successors) : std::span<const machine::BlockId>{};
    });
    if (!returns.contains(function.entry)) return;
    // A single unit must identify a color and every neighbor exactly.
    for (const auto& value : problem.values)
        if (std::ranges::any_of(value.candidates, [](auto color) { return color.count != 1; })) return;

    // The loop-depth screen overcharges the retry too. Price reads
    // and clobbering calls with the same corrected frequencies.
    std::vector<CallSplitCosts> usage(problem.values.size());
    for (const auto& block : function.blocks) {
        for (const auto& op : block.instructions) for (auto reg : op.uses) {
            if (!virtual_reg(reg)) continue;
            auto& use = usage[reg.id];
            ++use.uses;
            use.use_weight += frequency[block.id.value];
            use.hottest_use = std::max(use.hottest_use, frequency[block.id.value]);
        }
    }
    auto trial = function.virtual_register_assignments;
    DenseSet saved(file.units.size());
    std::uint64_t cost = 0, benefit = 0;
    std::vector<std::optional<std::uint32_t>> pending(problem.calls.size());
    const auto change = [&](Register reg) {
        if (!virtual_reg(reg) || !trial[reg.id]) return true;
        const auto old = static_cast<std::uint16_t>(trial[reg.id]->value);
        if (!own.preserved_bits[old]) return true;
        const auto& value = problem.values[reg.id];
        const auto price = policy.call_save_prices(saved, old);
        std::optional<RegisterCandidate> best;
        std::uint64_t least = UINT64_MAX;
        const auto paired = [&](std::size_t index) {
            const auto other = pending[index];
            return other && function.virtual_registers[*other] == reg.mode &&
                   function.virtual_register_classes[*other] == function.virtual_register_classes[reg.id];
        };
        for (auto color : value.candidates) {
            if (own.preserved_bits[color.first] || !file.available(color) ||
                file.intersects(value.forbidden, color) ||
                std::ranges::any_of(value.neighbors, [&](auto id) {
                    return trial[id] && trial[id]->value == color.first;
                })) continue;
            auto use = usage[reg.id];
            std::uint64_t extra = 0;
            for (auto index : value.calls) {
                const auto& call = problem.calls[index];
                if (call.preservation.preserves(color, reg.mode.bits)) continue;
                ++use.calls;
                use.call_weight += frequency[call.block];
                extra += frequency[call.block] * (paired(index) ? price.paired_split : price.split);
            }
            if (extra >= least || (use.calls && policy.call_split && !policy.call_split(use))) continue;
            least = extra;
            best = color;
        }
        if (!best) return false;
        for (auto index : value.calls) {
            if (problem.calls[index].preservation.preserves(*best, reg.mode.bits)) continue;
            if (paired(index)) pending[index].reset();
            else pending[index] = reg.id;
        }
        trial[reg.id] = machine::PhysicalRegisterId{best->first};
        cost += least;
        if (!benefit) benefit = price.link;
        if (!saved.contains(old)) benefit += price.save;
        saved.insert(old);
        return true;
    };

    std::vector<machine::BlockId> work{function.entry};
    while (!work.empty()) {
        const auto id = work.back();
        work.pop_back();
        if (!clear[id.value] || !returns.contains(id)) continue;
        clear[id.value] = false;
        const auto& block = function.blocks[id.value];
        for (const auto& op : block.instructions)
            for (const auto* regs : {&op.defs, &op.uses})
                if (!std::ranges::all_of(*regs, change)) return;
        work.insert(work.end(), block.successors.begin(), block.successors.end());
    }
    if (cost < benefit * frequency[function.entry.value])
        function.virtual_register_assignments = std::move(trial);
}

static std::size_t color_trials(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    DegreeTrials* trials) {
    const bool by_weight = policy.priority == AllocationPriority::Weight;
    if (!by_weight && !policy.prioritize_spill_cost)
        return color_degree(function, file, own, policy, problem, trials);
    LiveSet dispatch;
    if (by_weight && policy.dispatch_load_cost) dispatch = dispatch_values(function, problem);
    auto& assignments = function.virtual_register_assignments;
    const auto initial = assignments;
    std::vector<std::uint32_t> order_ids;
    std::vector<std::uint64_t> weights;
    bool retry_path = false;
    if (by_weight && policy.call_save_prices && !problem.calls.empty() && indexed_blocks(function)) {
        auto estimate = frame_frequencies(function, 65536);
        weights = std::move(estimate.runs);
        retry_path = estimate.retry;
    }
    const auto uncolored = by_weight
        ? color_weighted(function, file, own, policy, problem, {}, {}, weights, dispatch, order_ids)
        : color_degree(function, file, own, policy, problem, trials);
    const auto finish = [&](std::size_t remaining) {
        if (!remaining && retry_path)
            split_dispatch_path(function, file, own, problem, policy, weights);
        if (by_weight) (void)mark_call_splits(function, problem, order_ids);
        return remaining;
    };
    if (by_weight && uncolored && policy.copy_move_bytes && policy.encoding_cost) {
        // Once a spill is necessary, give a long range credit for the
        // static bytes it can save, not the trips through its loop.
        // Count the definition and reads in move units, plus the spread
        // in encoding costs. Use the same length bias as the degree trial.
        std::vector<std::uint64_t> density(problem.values.size());
        for (auto id : order_ids) {
            const auto& value = problem.values[id];
            std::uint64_t benefit = value.uses + 1;
            if (const auto move = policy.copy_move_bytes(id)) {
                unsigned extra = 0;
                for (auto color : value.candidates)
                    extra = std::max(extra, policy.encoding_cost(id, color));
                benefit += extra / move;
            }
            density[id] = benefit * 65536 / (value.length + 16);
        }
        return finish(color_weighted(function, file, own, policy, problem, {}, density, weights, dispatch, order_ids));
    }
    const auto spilled_dispatch = [&] {
        bool spilled = false;
        dispatch.each([&](std::size_t id) {
            if (!assignments[id] && !problem.values[id].calls.empty()) spilled = true;
        });
        return spilled;
    };
    // A complete coloring can still spill at a loop call. A split
    // priced above a pair per call warrants the same traffic retry as
    // an ordinary home, even if every value got a register.
    const auto costly_split = [&] {
        if (by_weight || !policy.split_cost || policy.copy_move_bytes || problem.calls.empty()) return false;
        for (std::uint32_t id = 0; id < problem.values.size(); ++id) {
            const auto& value = problem.values[id];
            if (!value.active || value.calls.empty() || !assignments[id]) continue;
            const auto color = candidate_for(value, assignments[id]->value);
            if (policy.split_cost(id, color) > 2 * value.calls.size()) return true;
        }
        return false;
    };
    if ((uncolored || costly_split()) && (!by_weight || spilled_dispatch())) {
        // In a multiway dispatch, loop depth alone charges every handler
        // as often as the shared header. Price uses and clobbers with
        // the same flow estimate, including profile data when available.
        std::vector<std::uint64_t> degree_traffic;
        bool crowded_dispatch = false;
        const auto flow_price = [&](std::uint32_t id, RegisterCandidate color) {
            std::uint64_t sum = 0;
            for (auto index : problem.values[id].calls) {
                const auto& call = problem.calls[index];
                if (!call.preservation.preserves(color, function.virtual_registers[id].bits))
                    sum += 2 * weights[call.block];
            }
            return sum;
        };
        const auto split_price = [&](std::uint32_t id, RegisterCandidate color) -> std::uint64_t {
            if (policy.split_cost) return policy.split_cost(id, color);
            return by_weight ? flow_price(id, color) : problem.values[id].split_weight;
        };
        // When register classes occupy disjoint banks, a retry can improve
        // one without replacing the allocation of another.
        std::vector<std::size_t> banks(problem.values.size());
        std::vector<std::optional<std::size_t>> unit_bank(file.units.size());
        bool disjoint = true;
        for (std::uint32_t id = 0; id < problem.values.size(); ++id) {
            if (!problem.values[id].active) continue;
            banks[id] = file.class_for(function.virtual_register_classes[id],
                function.virtual_registers[id].bits).value_or(file.classes.size());
            for (auto color : problem.values[id].candidates) file.each_unit(color, [&](unsigned unit) {
                if (unit_bank[unit] && *unit_bank[unit] != banks[id]) disjoint = false;
                unit_bank[unit] = banks[id];
            });
        }
        if (by_weight && !disjoint) return finish(uncolored);
        if (!disjoint) std::ranges::fill(banks, 0);
        struct SpillCost {
            std::uint64_t weighted{}, accesses{};
            std::size_t saves{};
            std::uint64_t frame_bytes{};
        };
        std::vector<std::uint64_t> traffic;
        const auto estimate = [&] {
            if (!indexed_blocks(function)) return false;
            if (!by_weight) {
                degree_traffic = std::move(traffic);
                crowded_dispatch = forwarded_dispatch_pressure(function, file, policy, problem);
            }
            if (!by_weight || weights.empty()) weights = estimated_block_frequencies(function, 65536);
            traffic.assign(problem.values.size(), 0);
            for (const auto& block : function.blocks) for (const auto& op : block.instructions) {
                const auto visits = weights[block.id.value];
                for (auto reg : op.defs) if (virtual_reg(reg)) traffic[reg.id] += visits;
                if (crowded_dispatch && policy.is_phi(op)) {
                    // Only one arm supplies the value on each visit. A predecessor
                    // can branch elsewhere, so bound the combined input traffic
                    // by the frequency of the join, preserving relative weights.
                    const auto incoming = [&](std::size_t i) {
                        return weights[std::get<machine::BlockOperand>(op.operands[i]).target.value];
                    };
                    std::uint64_t total = 0;
                    for (std::size_t i = 0; i < op.operands.size(); i += 2) total += incoming(i);
                    for (std::size_t i = 0; i < op.operands.size(); i += 2) {
                        const auto reg = std::get<machine::RegisterOperand>(op.operands[i + 1]).value;
                        if (!virtual_reg(reg) || reg == op.defs.front()) continue;
                        auto count = incoming(i);
                        if (total > visits)
                            count = static_cast<std::uint64_t>(static_cast<__uint128_t>(count) * visits / total);
                        traffic[reg.id] += count;
                    }
                } else {
                    for (auto reg : op.uses) if (virtual_reg(reg)) traffic[reg.id] += visits;
                }
            }
            return true;
        };
        if (by_weight && !estimate()) return finish(uncolored);
        const auto cost = [&] {
            std::vector<SpillCost> costs(disjoint ? file.classes.size() + 1 : 1);
            DenseSet saved(file.units.size());
            std::vector<std::vector<std::uint32_t>> homes(costs.size());
            for (std::uint32_t id = 0; id < problem.values.size(); ++id) {
                const auto& value = problem.values[id];
                if (!value.active) continue;
                auto& [weighted, accesses, saves, frame_bytes] = costs[banks[id]];
                if (!assignments[id]) {
                    if (policy.frame_cost_unit && !value.rematerializable)
                        homes[banks[id]].push_back(id);
                    weighted += traffic.empty() ? value.spill_cost : traffic[id];
                    accesses += value.uses + 1;
                    continue;
                }
                const auto color = std::ranges::find(value.candidates, assignments[id]->value,
                                                     &RegisterCandidate::first);
                if (color == value.candidates.end()) continue;
                if (problem.needs_call_split(id, *color, function.virtual_registers[id].bits)) {
                    if (policy.frame_cost_unit) homes[banks[id]].push_back(id);
                    weighted += degree_traffic.empty() ? split_price(id, *color) : flow_price(id, *color);
                    accesses += 2 * value.calls.size();
                }
                file.each_unit(*color, [&](unsigned unit) {
                    if (own.preserved_bits[unit] && !saved.contains(unit)) {
                        saved.insert(unit);
                        ++saves;
                        frame_bytes += (own.preserved_bits[unit] + 7U) / 8U;
                    }
                });
            }
            for (std::size_t bank = 0; bank < homes.size(); ++bank) {
                if (homes[bank].empty()) continue;
                const auto colors = color_spill_homes(function, problem, homes[bank], 0, !policy.copy_move_bytes);
                std::vector<unsigned> sizes;
                for (const auto id : homes[bank]) {
                    const auto color = *colors[id];
                    if (color >= sizes.size()) sizes.resize(color + 1);
                    sizes[color] = std::max(sizes[color], (function.virtual_registers[id].bits + 7U) / 8U);
                }
                for (const auto bytes : sizes) costs[bank].frame_bytes += bytes;
            }
            return costs;
        };
        const auto price = [&](const SpillCost& trial) {
            const auto unit = policy.frame_cost_unit;
            const auto scale = degree_traffic.empty() ? 1U : 65536U;
            return trial.weighted + (unit ? scale * ((trial.frame_bytes + unit - 1) / unit) : 0);
        };
        auto best = cost();
        std::vector<bool> memory_bank(best.size());
        const auto retry = [&](DegreeOrder order, std::span<const std::uint64_t> benefit = {}) {
            auto previous = std::exchange(assignments, initial);
            auto trial_order = order_ids;
            if (by_weight) {
                auto trial_policy = policy;
                trial_policy.split_cost = split_price;
                (void)color_weighted(function, file, own, trial_policy, problem, traffic, benefit,
                                     weights, dispatch, trial_order);
            } else if (crowded_dispatch) {
                auto trial_policy = policy;
                // A value used on every trip may cross calls in many rare
                // handlers. Compare their weighted save/restore cost with
                // its weighted uses instead of vetoing by static counts.
                trial_policy.call_split = {};
                trial_policy.split_cost = flow_price;
                (void)color_degree(function, file, own, trial_policy, problem, trials, order, traffic, benefit);
            } else
                (void)color_degree(function, file, own, policy, problem, trials, order,
                                   degree_traffic.empty() ? traffic : degree_traffic, benefit);
            auto trial = cost();
            for (std::size_t bank = 0; bank < best.size(); ++bank) {
                const auto& old = best[bank];
                const auto& next = trial[bank];
                if (price(next) < price(old) && next.saves <= old.saves &&
                    (order == DegreeOrder::Traffic ? memory_bank[bank] : next.accesses <= old.accesses)) {
                    best[bank] = next;
                    if (by_weight) order_ids = trial_order;
                } else {
                    for (std::size_t id = 0; id < banks.size(); ++id)
                        if (banks[id] == bank) assignments[id] = previous[id];
                }
            }
        };
        const auto price_dependencies = [&](bool flow) {
            const auto dependency = flow ? policy.dispatch_load_cost : 1U;
            std::vector<std::size_t> defined(flow ? traffic.size() : 0, function.blocks.size());
            for (std::size_t b = 0; b < function.blocks.size(); ++b) {
                for (const auto& instruction : function.blocks[b].instructions) {
                    if (flow) for (auto def : instruction.defs) {
                        if (virtual_reg(def) && partial_split_candidate(policy, problem.values[def.id]))
                            defined[def.id] = b;
                    }
                    // A dispatch value may merge before the block that
                    // jumps. Charge a store for each changing incoming
                    // edge. The ordinary price includes one definition.
                    if (!crowded_dispatch && policy.is_phi(instruction) && instruction.defs.size() == 1 &&
                        virtual_reg(instruction.defs[0]) && dispatch.contains(instruction.defs[0].id)) {
                        const auto dest = instruction.defs[0];
                        bool first = true;
                        for (const auto source : instruction.uses) {
                            if (source == dest) continue;
                            if (!first) traffic[dest.id] += weights[b];
                            first = false;
                        }
                    }
                    if (!instruction.may_load && instruction.kind != InstructionKind::ConditionalBranch) continue;
                    for (auto reg : instruction.uses) {
                        if (!virtual_reg(reg) || function.virtual_register_classes[reg.id] !=
                            machine::VirtualRegisterClass::Integer) continue;
                        // A reload here also delays resolving an address or branch.
                        traffic[reg.id] += dependency * weights[b];
                        // An address carried through a dispatch serializes
                        // the handler's load. For partial split candidates
                        // defined here, a spill adds a store-to-load
                        // dependency in the same block.
                        if (instruction.may_load && (dispatch.contains(reg.id) ||
                            (flow && defined[reg.id] == b)))
                            traffic[reg.id] += dependency * weights[b];
                        if (instruction.may_load && weights[b] > 1) memory_bank[banks[reg.id]] = true;
                    }
                }
            }
        };
        const auto price_dispatch = [&] {
            if (!degree_traffic.empty()) return true;
            if (!estimate()) return false;
            price_dependencies(true);
            return true;
        };
        if (!by_weight) retry(DegreeOrder::Density);
        // A spilled value can cost more bytes than the hot value that
        // displaced it. Try static costs ahead of endpoint and depth ranks.
        if (!by_weight && disjoint && policy.copy_move_bytes) {
            for (std::size_t id = 0; id < problem.values.size(); ++id) {
                const auto& value = problem.values[id];
                if (value.active && !assignments[id] && value.fresh_save_budget.value_or(0))
                    memory_bank[banks[id]] = true;
            }
            if (std::ranges::any_of(memory_bank, [](bool enabled) { return enabled; })) {
                traffic.reserve(problem.values.size());
                for (const auto& value : problem.values)
                    traffic.push_back(value.fresh_save_budget.value_or(0));
                best = cost();
                retry(DegreeOrder::Traffic);
                // A long range can displace several cheaper temporaries.
                // Rank by bytes per live instruction, scoring the result
                // at the full spill and split prices.
                std::vector<std::uint64_t> density(traffic.size());
                for (std::size_t id = 0; id < traffic.size(); ++id)
                    density[id] = traffic[id] * 65536 / (problem.values[id].length + 16);
                retry(DegreeOrder::Traffic, density);
            }
        }
        // ABI affinities can keep cold values in registers across a whole
        // loop. At speed, try paying more cold accesses to remove hot ones.
        if (disjoint && !policy.copy_move_bytes && std::ranges::any_of(best, [](const auto& bank) {
                return bank.weighted > bank.accesses;
            })) {
            if (!by_weight) {
                traffic.reserve(problem.values.size());
                for (const auto& value : problem.values) traffic.push_back(value.spill_cost);
                weights = loops(function, problem.live).weights;
                dispatch = dispatch_values(function, problem);
            }
            price_dependencies(by_weight);
            if (std::ranges::any_of(memory_bank, [](bool enabled) { return enabled; })) {
                best = cost();
                retry(DegreeOrder::Traffic);
                // A long range can displace several non-overlapping
                // temporaries even if each costs less on its own. Look
                // for repeated spills of definitions in a loop block.
                const auto spills_locals = [&] {
                    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
                        if (weights[b] <= 1) continue;
                        unsigned spills = 0;
                        for (const auto& op : function.blocks[b].instructions) {
                            if (policy.is_phi(op)) continue;
                            for (const auto def : op.defs) {
                                if (!virtual_reg(def) || assignments[def.id] || !memory_bank[banks[def.id]]) continue;
                                const auto& value = problem.values[def.id];
                                if (value.uses && !value.rematerializable && value.calls.empty() &&
                                    value.backedges.empty() && ++spills == 2) return true;
                            }
                        }
                    }
                    return false;
                };
                if (!by_weight && !policy.dispatch_load_cost && spills_locals()) {
                    // Discount traffic by lifetime, with a bias of 128
                    // instructions so that a very short range does not
                    // outrank a frequently used loop variable on length
                    // alone. Score the result at the full traffic price.
                    std::vector<std::uint64_t> density(traffic.size());
                    for (std::size_t id = 0; id < traffic.size(); ++id)
                        density[id] = traffic[id] * 65536 / (problem.values[id].length + 128);
                    retry(DegreeOrder::Traffic, density);
                }
                // Values live through a dispatch compete for registers
                // preserved by calls in the handlers. The benefit of
                // keeping one in a preserved register is capped by its
                // cheapest legal split. Try that order before coloring
                // shorter ranges. Still score the complete allocation
                // at its actual spill and split prices.
                if ((by_weight || policy.split_cost) && spilled_dispatch()) {
                    std::vector<std::uint64_t> benefit(traffic.size());
                    bool cheaper_split = false;
                    dispatch.each([&](std::size_t index) {
                        const auto id = static_cast<std::uint32_t>(index);
                        const auto& value = problem.values[id];
                        if (value.calls.empty() || (by_weight && value.uses < 2)) return;
                        auto& saving = benefit[id];
                        saving = traffic[id];
                        if (by_weight && !allow_call_split(policy, value)) return;
                        for (auto color : value.candidates) {
                            if (!file.available(color) || file.intersects(value.forbidden, color) ||
                                !problem.needs_call_split(id, color, function.virtual_registers[id].bits)) continue;
                            saving = std::min(saving, split_price(id, color));
                        }
                        if (saving < traffic[id]) cheaper_split = true;
                    });
                    if (cheaper_split) {
                        // Keep the depth-based order, but compare both colorings
                        // at the estimated frequency of each handler and call.
                        if (!by_weight && policy.dispatch_load_cost && price_dispatch()) best = cost();
                        retry(DegreeOrder::Traffic, benefit);
                    }
                }
            }
            if (!by_weight && policy.dispatch_load_cost && spilled_dispatch() && price_dispatch()) {
                // Rank by flow if the cursor spills or the joins alone
                // can exhaust the registers preserved across calls.
                const auto spilled_address = [&](const machine::Block& block) {
                    if (!multiway_dispatch(block)) return false;
                    for (const auto& op : block.instructions) {
                        if (!op.may_load) continue;
                        for (auto reg : op.uses)
                            if (virtual_reg(reg) && !assignments[reg.id] && problem.values[reg.id].active &&
                                function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Integer)
                                return true;
                    }
                    return false;
                };
                if (crowded_dispatch || std::ranges::any_of(function.blocks, spilled_address)) {
                    best = cost();
                    retry(DegreeOrder::Traffic, traffic);
                }

                // Try unused colors at the same flow prices.
                auto split_policy = policy;
                split_policy.split_cost = flow_price;
                std::vector<std::uint32_t> order;
                for (std::uint32_t id = 0; id < problem.values.size(); ++id)
                    if (!assignments[id] && partial_split_candidate(policy, problem.values[id])) order.push_back(id);
                std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return traffic[a] > traffic[b]; });
                const auto legal = [&](std::uint32_t id, RegisterCandidate color) {
                    const auto& value = problem.values[id];
                    return file.available(color) && !file.intersects(value.forbidden, color) &&
                        std::ranges::none_of(value.neighbors, [&](auto n) {
                            return assignments[n] && file.overlaps(
                                candidate_for(problem.values[n], assignments[n]->value), color);
                        });
                };
                const auto assign = [&](std::uint32_t id, RegisterCandidate color) {
                    assignments[id] = machine::PhysicalRegisterId{color.first};
                };
                assign_partial_splits(function, own, split_policy, problem, traffic, dispatch, order, legal, assign);
            }
        }
        // A PHI can still name a stack home after spill rewriting.
        // Count only ranges that participated in this coloring round.
        std::size_t remaining = 0;
        if (by_weight) {
            for (auto id : order_ids) remaining += !assignments[id];
        } else {
            for (std::size_t id = 0; id < assignments.size(); ++id)
                remaining += problem.values[id].active && !assignments[id];
        }
        return finish(remaining);
    }
    return finish(uncolored);
}

static std::size_t color_weighted(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, const AllocationProblem& problem,
    std::span<const std::uint64_t> traffic, std::span<const std::uint64_t> benefit,
    std::span<const std::uint64_t> frequency, const LiveSet& dispatch, std::vector<std::uint32_t>& order) {
    const auto count = problem.values.size();
    function.virtual_register_assignments.assign(count, std::nullopt);
    std::vector<std::optional<RegisterCandidate>> assigned(count);
    std::vector<DenseSet> blocked(count, DenseSet(file.units.size()));
    order.clear();
    for (std::uint32_t id = 0; id < count; ++id) {
        if (problem.values[id].active && !problem.values[id].candidates.empty()) order.push_back(id);
    }
    std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
        const auto& x = problem.values[a]; const auto& y = problem.values[b];
        if (x.unspillable != y.unspillable) return x.unspillable;
        if (endpoint_rank(x) != endpoint_rank(y)) return endpoint_rank(x) > endpoint_rank(y);
        if (x.dispatch_priority != y.dispatch_priority) return x.dispatch_priority;
        if (!benefit.empty() && benefit[a] != benefit[b]) return benefit[a] > benefit[b];
        if (!traffic.empty() && traffic[a] != traffic[b]) return traffic[a] > traffic[b];
        // A dispatch can span all the handlers in a loop. Its hot
        // state is expensive to spill even when its lifetime is long.
        if (policy.prioritize_spill_cost && x.spill_cost != y.spill_cost)
            return x.spill_cost > y.spill_cost;
        const auto wx = static_cast<long double>(x.weight) / static_cast<long double>(x.length / x.arms + 1);
        const auto wy = static_cast<long double>(y.weight) / static_cast<long double>(y.length / y.arms + 1);
        return wx != wy ? wx > wy : x.neighbors.size() > y.neighbors.size();
    });
    DenseSet saves(file.units.size());
    // A save for a range defined on a cold path can itself move there.
    // Cap its estimated frequency at the frequency of the definition.
    const bool price_splits = policy.call_save_prices && function.entry.value < frequency.size();
    std::vector<std::uint64_t> save_runs;
    if (price_splits) {
        save_runs.assign(count, frequency[function.entry.value]);
        for (std::size_t b = 0; b < function.blocks.size(); ++b)
            for (const auto& op : function.blocks[b].instructions)
                for (auto def : op.defs) if (virtual_reg(def))
                    save_runs[def.id] = std::min(save_runs[def.id], frequency[b]);
    }
    // Estimate pairs of adjacent splits before assigning stack offsets.
    std::vector<std::optional<std::uint32_t>> pending(price_splits ? problem.calls.size() : 0);
    const auto pairs = [&](std::size_t call, std::uint32_t id) {
        const auto other = pending[call];
        return other && function.virtual_registers[*other] == function.virtual_registers[id] &&
               function.virtual_register_classes[*other] == function.virtual_register_classes[id];
    };
    const auto available_color = [&](std::uint32_t id, RegisterCandidate color) {
        return file.available(color) && !file.intersects(problem.values[id].forbidden, color) &&
            !file.intersects(blocked[id], color);
    };
    const auto legal = [&](std::uint32_t id, RegisterCandidate color) {
        const auto& candidates = problem.values[id].candidates;
        return available_color(id, color) && std::ranges::find(candidates, color) != candidates.end();
    };
    const auto assign = [&](std::uint32_t id, RegisterCandidate color) {
        assigned[id] = color;
        function.virtual_register_assignments[id] = machine::PhysicalRegisterId{color.first};
        if (price_splits) for (auto call : problem.values[id].calls) {
            if (problem.calls[call].preservation.preserves(color, function.virtual_registers[id].bits)) continue;
            if (pairs(call, id)) pending[call].reset();
            else pending[call] = id;
        }
        for (auto neighbor : problem.values[id].neighbors) file.insert_units(blocked[neighbor], color);
        file.each_unit(color, [&](unsigned unit) {
            if (own.preserved_bits[unit]) saves.insert(unit);
        });
    };
    std::vector<unsigned> wanted(file.units.size());
    for (auto id : order) {
        const auto& value = problem.values[id];
        if (assigned[id]) continue;
        // Taking a register that a neighbor still without one wants costs a copy.
        std::ranges::fill(wanted, 0U);
        if (policy.leave_wanted_registers) for (auto neighbor : value.neighbors) {
            if (assigned[neighbor] || !problem.values[neighbor].active) continue;
            for (auto unit : problem.values[neighbor].endpoints) {
                const auto color = candidate_for(problem.values[neighbor], unit);
                if (legal(neighbor, color) &&
                    !problem.needs_call_split(neighbor, color, function.virtual_registers[neighbor].bits)) ++wanted[unit];
            }
        }
        const auto rank = [&](RegisterCandidate color) {
            const bool split = problem.needs_call_split(id, color, function.virtual_registers[id].bits);
            std::uint64_t affinity_cost = 2, backedge_cost = 0, partner_splits = 0;
            const bool allowed = !split || allow_call_split(policy, value);
            const auto endpoint = [&](std::uint32_t of) {
                return std::ranges::find(problem.values[of].endpoints, color.first) != problem.values[of].endpoints.end();
            };
            if (endpoint(id)) affinity_cost = 0;
            for (auto partner : value.affinities) {
                if (assigned[partner] == color) affinity_cost = 0;
                // The partner of a copy will take its own fixed register, such
                // as a parameter's, where it can. A value that a loop carries
                // would keep it from the argument of a call.
                else if (affinity_cost && !assigned[partner] && value.backedges.empty() &&
                         problem.values[partner].backedges.empty() && endpoint(partner) && legal(partner, color) &&
                         !problem.needs_call_split(partner, color, function.virtual_registers[partner].bits))
                    affinity_cost = 1;
            }
            const bool tied = std::any_of(value.destructive.begin(), value.destructive.end(),
                [&](auto partner) { return assigned[partner] == color; });
            for (auto partner : value.backedges) {
                const bool open = legal(partner, color);
                if (assigned[partner] && assigned[partner] != color) ++backedge_cost;
                // A partner that takes this color would cross its calls in
                // it, or cannot take it because they do.
                else if (!assigned[partner] &&
                         (open ? problem.needs_call_split(partner, color, function.virtual_registers[partner].bits)
                               : !problem.values[partner].calls.empty())) {
                    ++partner_splits;
                } else if (!assigned[partner] && !open) {
                    ++backedge_cost;
                } else if (!assigned[partner] && policy.price_loop_phi_copies && problem.calls.empty() &&
                           value.endpoints.empty() && value.backedges.size() == 1) {
                    // A short update can choose a register for both ranges
                    // before its loop join gets to prefer the return copy.
                    const auto& endpoints = problem.values[partner].endpoints;
                    if (endpoints.size() == 1 && endpoints.front() == color.first) affinity_cost = 0;
                }
            }
            unsigned save = 0;
            file.each_unit(color, [&](unsigned unit) {
                if (own.preserved_bits[unit] && !saves.contains(unit)) {
                    save += policy.save_cost ? policy.save_cost(saves, static_cast<std::uint16_t>(unit)) : 1;
                }
            });
            // At size the target prices copies, saves and the form
            // selected by this register in bytes. At speed the form
            // only distinguishes otherwise equivalent colors.
            const auto encoding = policy.encoding_cost ? policy.encoding_cost(id, color) : 0U;
            // What a copy joins with this value may want the register as well.
            auto claims = wanted[color.first];
            for (const auto* list : {&value.affinities, &value.backedges})
                for (auto partner : *list)
                    if (claims && !assigned[partner] && endpoint(partner) && legal(partner, color)) --claims;
            const auto move = policy.copy_move_bytes ? policy.copy_move_bytes(id) : 0U;
            const auto bytes = move ? (backedge_cost + !tied + claims) * move + affinity_cost * move / 2 +
                                       save + encoding : 0;
            return std::tuple{!allowed, split, -static_cast<std::int64_t>(endpoint_rank(value, color.first)),
                              bytes, !tied, partner_splits, affinity_cost, backedge_cost, save, claims, encoding};
        };
        using Rank = decltype(rank(RegisterCandidate{}));
        // A range without partners cannot improve its affinity or tie
        // cost. All remaining prices are nonnegative, and the first
        // equally ranked candidate wins.
        const bool alone = value.affinities.empty() && value.endpoints.empty() && value.backedges.empty();
        const Rank minimum{false, false, -static_cast<std::int64_t>(endpoint_rank(value)),
                           0, value.destructive.empty(), 0, alone ? 2 : 0, 0, 0, 0, 0};
        std::optional<std::pair<RegisterCandidate, Rank>> best;
        for (auto color : value.candidates) {
            if (!available_color(id, color)) continue;
            const auto cost = rank(color);
            if (std::get<0>(cost) || (best && cost >= best->second)) continue;
            best = std::pair{color, cost};
            if (cost == minimum) break;
        }
        if (!best) continue;
        // Only displace a fresh save. Keep intact volatile colors and
        // registers already saved by the function ahead of any split.
        const auto unit = best->first.first;
        const auto bits = function.virtual_registers[id].bits;
        if (price_splits && !value.calls.empty() && own.preserved_bits[unit] && !saves.contains(unit) &&
            !problem.needs_call_split(id, best->first, bits) && allow_call_split(policy, value)) {
            const auto price = policy.call_save_prices(saves, unit);
            const auto limit = save_runs[id] * price.save;
            auto least = limit;
            for (auto color : value.candidates) {
                if (own.preserved_bits[color.first] || !legal(id, color)) continue;
                std::uint64_t cost = 0;
                for (auto index : value.calls) {
                    const auto& call = problem.calls[index];
                    if (call.preservation.preserves(color, bits)) continue;
                    const auto runs = frequency[call.block];
                    if (runs >= save_runs[id]) { cost = limit; break; }
                    cost += runs * (pairs(index, id) ? price.paired_split : price.split);
                    if (cost >= limit) break;
                }
                if (cost >= limit || cost > least) continue;
                const auto preference = rank(color);
                if (cost < least || preference < best->second) {
                    least = cost;
                    best = std::pair{color, preference};
                }
            }
        }
        const auto color = best->first;
        assign(id, color);
        for (auto partner : value.backedges) {
            if (assigned[partner] || !legal(partner, color)) continue;
            assign(partner, color);
            // A short latch can color the join before the common update.
            // Keep that update with its sole loop partner before a local
            // range on one arm can separate them on every returning arm.
            if (!policy.price_loop_phi_copies || traffic.empty()) continue;
            for (auto source : problem.values[partner].backedges) {
                const auto& input = problem.values[source];
                if (assigned[source] || !dispatch.contains(source) || input.backedges.size() != 1 ||
                    !input.endpoints.empty() || !input.ranked_endpoints.empty() ||
                    !input.destructive.empty() || !legal(source, color) ||
                    problem.needs_call_split(source, color, function.virtual_registers[source].bits)) continue;
                assign(source, color);
            }
        }
    }

    assign_partial_splits(function, own, policy, problem, traffic, dispatch, order, legal, assign);
    if (policy.coalesce_colored_copies)
        coalesce_colored_copies(function, file, own, policy, problem, assigned);
    if (policy.price_loop_phi_copies)
        recolor_loop_phi_copies(function, file, own, policy, problem, assigned, dispatch);
    std::size_t uncolored = 0;
    for (auto id : order) if (!assigned[id]) ++uncolored;
    return uncolored;
}

DenseSet mark_call_splits(machine::Function& function, const AllocationProblem& problem,
    std::span<const std::uint32_t> order) {
    DenseSet homes(problem.values.size());
    for (const auto& call : problem.calls) function.blocks[call.block].instructions[call.instruction].live_across_call.clear();
    const auto count = order.empty() ? problem.values.size() : order.size();
    for (std::size_t i = 0; i < count; ++i) {
        const auto id = order.empty() ? static_cast<std::uint32_t>(i) : order[i];
        const auto assigned = function.virtual_register_assignments[id];
        const auto& value = problem.values[id];
        RegisterCandidate color;
        if (assigned) {
            const auto found = std::find_if(value.candidates.begin(), value.candidates.end(), [&](auto candidate) {
                return candidate.first == assigned->value;
            });
            if (found == value.candidates.end()) continue;
            color = *found;
        } else if (const auto home = machine::home_register(function, id)) {
            color = RegisterCandidate{static_cast<std::uint16_t>(home->value)};
        } else {
            continue;
        }
        for (auto call_index : value.calls) {
            const auto& call = problem.calls[call_index];
            if (call.preservation.preserves(color, function.virtual_registers[id].bits)) continue;
            function.blocks[call.block].instructions[call.instruction].live_across_call.push_back(
                Register::virtual_register({id}, function.virtual_registers[id]));
            homes.insert(id);
        }
    }
    return homes;
}

// Availability is a must property. Start above the solution so that
// a store outside a loop can reach a call through every backedge.
template<class Step>
static std::vector<DenseSet> available_homes(const machine::Function& function,
        std::size_t size, const DenseSet& all, Step step) {
    const auto count = function.blocks.size();
    const DenseSet none(size);
    std::vector<DenseSet> in(count, none);
    if (indexed_blocks(function)) {
        std::vector<DenseSet> out(count, all);
        const auto order = machine::reverse_postorder(function);
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto b : order) {
                const auto& block = function.blocks[b];
                if (block.predecessors.empty() || block.id == function.entry) in[b] = none;
                else in[b] = out[block.predecessors.front().value];
                for (auto pred : block.predecessors) in[b].intersect(out[pred.value]);
                auto valid = in[b];
                for (const auto& i : block.instructions) step(i, valid);
                if (valid == out[b]) continue;
                out[b] = std::move(valid);
                changed = true;
            }
        }
    }
    return in;
}

std::vector<Register> saved_values(const machine::Function& function, const Instruction& call) {
    std::vector<Register> values;
    for (const auto value : call.live_across_call) {
        const auto storage = machine::storage_register(function, value.id);
        const auto shared = std::ranges::find_if(values, [&](Register other) {
            return storage && machine::storage_register(function, other.id) == storage;
        });
        if (shared == values.end()) values.push_back(value);
        else if (shared->mode.bits < value.mode.bits) *shared = value;
    }
    return values;
}

SavedCalls saved_calls(const machine::Function& function) {
    SavedCalls result;
    if (function.calls_returns_twice) return result;
    // Only repeated splits can save anything. Keep one bit per such
    // value, independent of the total number of registers.
    std::unordered_map<std::uint32_t, unsigned> keys;
    unsigned count = 0;
    machine::for_each_instruction(function, [&](const Instruction& op) {
        for (auto r : op.live_across_call) {
            const auto [it, first] = keys.emplace(r.id, UINT32_MAX);
            if (!first && it->second == UINT32_MAX) it->second = count++;
        }
    });
    if (!count) return result;
    DenseSet all(count);
    for (unsigned i = 0; i < count; ++i) all.insert(i);
    const auto step = [&](const Instruction& op, DenseSet& valid) {
        for (auto r : op.defs) if (virtual_reg(r)) {
            const auto it = keys.find(r.id);
            if (it != keys.end() && it->second != UINT32_MAX) valid.erase(it->second);
        }
        for (auto r : op.live_across_call)
            if (auto key = keys.at(r.id); key != UINT32_MAX) valid.insert(key);
    };
    auto in = available_homes(function, count, all, step);
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        for (const auto& op : function.blocks[b].instructions) {
            for (auto r : op.live_across_call)
                if (in[b].contains(keys.at(r.id))) result[&op].insert(r.id);
            step(op, in[b]);
        }
    }
    return result;
}

// The values a call splits that the block's next call splits again and
// that nothing reads in between, the next call included.
CallHomeSet kept_in_home(
    const machine::Function& function, const machine::Block& block,
    std::size_t call_index) {
    CallHomeSet kept;
    const auto& call = block.instructions[call_index];
    std::size_t next = call_index + 1;
    while (next < block.instructions.size() &&
           block.instructions[next].kind !=
               machine::InstructionKind::Call) {
        ++next;
    }
    if (next == block.instructions.size()) return kept;
    const auto& following = block.instructions[next];
    for (const auto value : call.live_across_call) {
        if (std::find(following.live_across_call.begin(),
                      following.live_across_call.end(),
                      value) != following.live_across_call.end()) {
            kept.insert(value.id);
        }
    }
    // A read of the value, of another one in its register, or of its color,
    // which a copy into that register that emits nothing may have left it in,
    // as for an argument.
    const auto read = [&](machine::Register value) {
        auto held = std::optional{machine::PhysicalRegisterId{value.id}};
        if (value.kind == machine::RegisterKind::Virtual) {
            kept.erase(value.id);
            held = machine::storage_register(function, value.id);
        }
        if (held) std::erase_if(kept, [&](std::uint32_t id) { return machine::storage_register(function, id) == held; });
    };
    for (std::size_t index = call_index + 1; index <= next; ++index) {
        const auto& between = block.instructions[index];
        for (const auto use : between.uses) read(use);
        for (const auto& operand : between.operands) {
            if (const auto* reg =
                    std::get_if<machine::RegisterOperand>(&operand)) {
                read(reg->value);
            }
        }
    }
    return kept;
}

CallSplitRecipes::CallSplitRecipes(const machine::Function& function, const InstructionPredicate& eligible) {
    machine::for_each_instruction(function, [&](const Instruction& instruction) {
        if (instruction.defs.size() == 1 && virtual_reg(instruction.defs.front()) && eligible(instruction))
            recipes_.emplace(instruction.defs.front().id, instruction);
    });
}

std::optional<Instruction> CallSplitRecipes::restore(
    std::uint32_t id, Register destination, const Instruction& call) const {
    const auto recipe = recipes_.find(id);
    if (recipe == recipes_.end()) return std::nullopt;
    auto restore = recipe->second;
    restore.defs = {destination};
    restore.location = call.location;
    restore.inline_site = call.inline_site;
    restore.take_debug_place(call);
    return restore;
}

std::size_t color_home_registers(machine::Function& function, const RegisterFile& file,
    const AllocationProblem& problem, const HomeRegisterPolicy& policy) {
    const auto count = static_cast<std::uint32_t>(problem.values.size());
    auto& homes = function.virtual_register_homes;
    homes.assign(function.virtual_registers.size(), std::nullopt);
    std::vector<std::uint64_t> frame(count);
    std::vector<bool> eligible(count);
    for (std::uint32_t id = 0; id < count; ++id) {
        if (!problem.values[id].active || function.virtual_register_assignments[id]) continue;
        if (const auto cost = policy.frame_cost(id)) frame[id] = *cost, eligible[id] = true;
    }
    // Values that PHI edges connect share a home where they can, or else
    // each looks for its own.
    Interference interfere(problem);
    const HomeGroups joined(count, phi_copies(function, function, policy.is_phi, virtual_identity), [&](std::uint32_t a, std::uint32_t b) {
        return !eligible[a] || !eligible[b] || function.virtual_registers[a] != function.virtual_registers[b] ||
            function.virtual_register_classes[a] != function.virtual_register_classes[b] || interfere(a, b);
    });
    // The register a neighbor holds as its color or its home.
    const auto held = [&](std::uint32_t other) -> std::optional<RegisterCandidate> {
        if (const auto color = function.virtual_register_assignments[other]) {
            for (auto candidate : problem.values[other].candidates) if (candidate.first == color->value) return candidate;
            return RegisterCandidate{static_cast<std::uint16_t>(color->value)};
        }
        if (const auto home = homes[other]) return RegisterCandidate{static_cast<std::uint16_t>(home->value)};
        return std::nullopt;
    };
    std::size_t taken = 0;
    const auto find_home = [&](std::span<const std::uint32_t> group) {
        const auto bits = function.virtual_registers[group.front()].bits;
        const auto cls = file.class_for(function.virtual_register_classes[group.front()], bits);
        if (!cls) return false;
        std::uint64_t in_frame = 0;
        for (const auto id : group) in_frame += frame[id];
        std::optional<std::pair<RegisterCandidate, std::uint64_t>> best;
        for (const auto& transfer : file.transfers) {
            if (transfer.from != *cls || bits > transfer.bits || transfer.to >= file.classes.size()) continue;
            for (const auto candidate : file.classes[transfer.to].order) {
                if (candidate.count != 1 || !file.available(candidate) || std::ranges::any_of(group, [&](auto id) {
                        const auto& value = problem.values[id];
                        return file.intersects(value.forbidden, candidate) || std::ranges::any_of(value.neighbors, [&](auto other) {
                            const auto holds = held(other);
                            return holds && file.overlaps(*holds, candidate);
                        });
                    })) continue;
                std::optional<std::uint64_t> cost = 0;
                for (const auto id : group) {
                    const auto part = policy.register_cost(id, candidate, transfer);
                    if (!part) cost.reset();
                    if (!cost) break;
                    *cost += *part;
                }
                if (cost && *cost < in_frame && (!best || *cost < best->second)) best.emplace(candidate, *cost);
            }
        }
        if (!best) return false;
        for (const auto id : group) {
            homes[id] = machine::PhysicalRegisterId{best->first.first};
            if (policy.taken) policy.taken(id, best->first);
            ++taken;
        }
        return true;
    };
    std::vector<std::pair<std::uint64_t, std::uint32_t>> groups, single;
    for (std::uint32_t id = 0; id < count; ++id) if (eligible[id] && joined.leads(id)) {
        std::uint64_t cost = 0;
        for (const auto member : joined[id]) cost += frame[member];
        groups.emplace_back(cost, id);
    }
    const auto dearest = [](auto& list) { std::ranges::stable_sort(list, std::greater{}, [](const auto& entry) { return entry.first; }); };
    dearest(groups);
    for (const auto& [cost, id] : groups)
        if (!find_home(joined[id]) && joined[id].size() > 1) for (const auto member : joined[id]) single.emplace_back(frame[member], member);
    dearest(single);
    for (const auto& [cost, id] : single) find_home({&id, 1});
    return taken;
}

// PHI edges always name registers. Elsewhere a spill can be explicit
// in the operand stream, or implicit in an unallocated virtual register.
template<class Access>
static void color_homes_from(machine::Function& function, const machine::Function& memory,
    const std::vector<bool>& used, const InstructionPredicate& is_phi, bool phi_copies_by_value,
    const LivenessIdentity& slot_of, Access access) {
    for (auto& slot : function.stack_slots) {
        if (slot.kind == machine::StackSlotKind::Spill) slot.frame_color.reset();
    }
    if (function.calls_returns_twice) return;
    MachineLiveness live;
    live.size = used.size();
    live.blocks.resize(memory.blocks.size());
    std::vector<std::size_t> defs, uses;
    const auto collect = [&](const Instruction& instruction) {
        defs.clear();
        uses.clear();
        if (is_phi(instruction)) {
            for (auto reg : instruction.defs) if (auto id = slot_of(reg)) defs.push_back(*id);
        } else access(instruction, defs, uses);
    };
    for (std::size_t b = 0; b < memory.blocks.size(); ++b) {
        const auto& block = memory.blocks[b];
        live.block_indices.emplace(block.id.value, b);
        auto& summary = live.blocks[b];
        const bool dense = used.size() / 64 <= block.instructions.size();
        DenseSet defined(dense ? used.size() : 0);
        for (const auto& instruction : block.instructions) {
            collect(instruction);
            for (auto use : uses)
                if (!(dense ? defined.contains(use) : summary.defs.contains(use))) summary.uses.insert(use);
            for (auto def : defs) {
                if (dense) defined.insert(def);
                else summary.defs.insert(def);
            }
        }
        if (dense) defined.each([&](auto id) { summary.defs.insert(id); });
    }
    solve_liveness(live, memory, slot_of, is_phi);
    const auto copies = phi_copies(function, memory, is_phi, slot_of);
    std::vector<bool> copied(used.size());
    for (const auto& [ends, weight] : copies) copied[ends.first] = copied[ends.second] = true;

    // A group takes its lowest member's turn. Only a home in a PHI
    // copy can take a color before a lower-numbered neighbor.
    std::vector<std::vector<std::uint32_t>> neighbors(used.size());
    const auto conflict = [&](std::size_t a, std::size_t b) {
        if (a == b) return;
        if (a < b) std::swap(a, b);
        neighbors[a].push_back(static_cast<std::uint32_t>(b));
        if (copied[a]) neighbors[b].push_back(static_cast<std::uint32_t>(a));
    };
    const auto together = [&](const std::vector<std::size_t>& ids) {
        for (std::size_t i = 0; i < ids.size(); ++i)
            for (std::size_t j = 0; j < i; ++j) conflict(ids[i], ids[j]);
    };
    for (std::size_t b = 0; b < memory.blocks.size(); ++b) {
        // Every incoming edge writes all of a block's PHI results at once,
        // so they interfere even when one of them is never read.
        std::vector<std::size_t> joined;
        for (const auto& instruction : memory.blocks[b].instructions) {
            if (is_phi(instruction)) for (auto def : instruction.defs)
                if (auto id = slot_of(def)) joined.push_back(*id);
        }
        together(joined);
        // The copies of each edge form one parallel copy. Ordered by value,
        // a PHI's result shares no cell with a value that another PHI of
        // the block takes; its own incoming value may share one, which then
        // moves nowhere.
        std::vector<std::pair<std::vector<std::size_t>, std::vector<std::size_t>>> phis;
        for (const auto& instruction : memory.blocks[b].instructions) {
            if (!phi_copies_by_value || !is_phi(instruction)) continue;
            auto& [outputs, sources] = phis.emplace_back();
            for (auto def : instruction.defs) if (auto id = slot_of(def)) outputs.push_back(*id);
            for (const auto& operand : instruction.operands) {
                if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand))
                    if (auto id = slot_of(reg->value)) sources.push_back(*id);
            }
        }
        for (std::size_t i = 0; i < phis.size(); ++i) for (std::size_t j = 0; j < phis.size(); ++j) {
            if (i == j) continue;
            for (auto def : phis[i].first) for (auto source : phis[j].second) conflict(def, source);
        }
        auto after = live.blocks[b].out;
        for (const auto& instruction : std::views::reverse(memory.blocks[b].instructions)) {
            collect(instruction);
            for (auto def : defs) after.each([&](std::size_t other) { conflict(def, other); });
            for (auto def : defs) after.erase(def);
            for (auto use : uses) after.insert(use);
            // A call given both addresses can read one home while it writes another.
            defs.insert(defs.end(), uses.begin(), uses.end());
            together(defs);
        }
    }
    // Few rows are asked for a member, those of the values that PHIs copy.
    std::vector<bool> sorted(used.size());
    const auto conflicts = [&](std::uint32_t a, std::uint32_t b) {
        if (!sorted[a]) std::ranges::sort(neighbors[a]);
        sorted[a] = true;
        return std::ranges::binary_search(neighbors[a], b);
    };
    const auto shares = [&](const machine::StackSlot& slot) {
        return slot.kind == machine::StackSlotKind::Spill && slot.name != "$phi.cycle" && !slot.elided && used[slot.id.value];
    };
    const HomeGroups groups(used.size(), copies, [&](std::uint32_t a, std::uint32_t b) {
        const auto &x = function.stack_slots[a], &y = function.stack_slots[b];
        return !shares(x) || !shares(y) || x.size != y.size || x.alignment != y.alignment || conflicts(a, b);
    });
    std::vector<std::size_t> colors, blocked(used.size());
    // Locals keep their colors; homes take colors above them.
    const auto base = machine::next_frame_color(function);
    for (std::uint32_t id = 0; id < used.size(); ++id) {
        const auto& slot = function.stack_slots[id];
        if (!groups.leads(id) || !shares(slot)) continue;
        for (const auto member : groups[id]) for (const auto other : neighbors[member]) {
            if (auto color = function.stack_slots[other].frame_color; color && *color >= base)
                blocked[*color - base] = slot.id.value + 1U;
        }
        std::size_t color = 0;
        while (color < colors.size() && (blocked[color] == slot.id.value + 1U ||
                slot.size != function.stack_slots[colors[color]].size ||
                slot.alignment != function.stack_slots[colors[color]].alignment)) ++color;
        if (color == colors.size()) colors.push_back(slot.id.value);
        for (const auto member : groups[id]) function.stack_slots[member].frame_color = static_cast<std::uint32_t>(base + color);
    }
}

void color_home_slots(machine::Function& function, const machine::Function& memory,
    const std::vector<bool>& used, const InstructionPredicate& is_phi, bool phi_copies_by_value,
    const LivenessIdentity& home) {
    const LivenessIdentity slot_of = home ? home : virtual_identity;
    color_homes_from(function, memory, used, is_phi, phi_copies_by_value, slot_of,
        [&](const Instruction& instruction, auto& defs, auto& uses) {
            for (auto reg : instruction.defs) if (auto id = slot_of(reg)) defs.push_back(*id);
            for (auto reg : instruction.uses) if (auto id = slot_of(reg)) uses.push_back(*id);
        });
}

void add_callee_save(machine::Function& function, Register saved, std::string name) {
    machine::StackSlot slot;
    slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
    slot.kind = machine::StackSlotKind::CalleeSave;
    slot.size = (saved.mode.bits + 7U) / 8U;
    slot.alignment = std::min(std::bit_ceil(slot.size), 16U);
    slot.saved_register = saved;
    slot.location = function.location;
    slot.name = std::move(name);
    function.stack_slots.push_back(std::move(slot));
    function.callee_saved_registers.push_back({saved.id});
}

namespace {
// Both allocators split live ranges after coloring. The spill-rewriting
// allocator also uses these operations to introduce its short reloads.
class RangeSplits {
public:
    RangeSplits(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
                const AllocationPolicy& policy)
        : function_(function), file_(file), own_(own), policy_(policy) {}

    void split_homes(const AllocationProblem& colored, HomeLoanCosts costs) {
        direct_ = &colored;
        costs_ = costs;
        next_block_ = static_cast<std::uint32_t>(function_.blocks.size());
        const auto count = function_.virtual_registers.size();
        spilled_.resize(count);
        unspillable_.resize(count);
        const auto required = required_allocation_homes(function_);
        for (std::uint32_t id = 0; id < count; ++id) {
            const auto& value = colored.values[id];
            unspillable_[id] = !value.active || value.unspillable || value.candidates.empty() ||
                required.contains(id) || machine::home_register(function_, id) ||
                function_.virtual_register_classes[id] != machine::VirtualRegisterClass::Integer ||
                function_.rematerialized_immediates[id] ||
                (id < function_.rematerialized_definitions.size() && function_.rematerialized_definitions[id]);
        }
        bool wanted = policy_.loop_constants;
        for (unsigned id = 0; id < count && !wanted; ++id)
            wanted = !unspillable_[id] && (!function_.virtual_register_assignments[id] ||
                                           (!costs_.deferred_call_reloads && !colored.values[id].calls.empty()));
        if (wanted) split_loops();
    }

    void split_loops() {
        if (!policy_.lending_phi.empty() && !function_.calls_returns_twice &&
            function_.labels.empty() && indexed_blocks(function_))
            // Registers that are free without a sleeping value come last.
            for (const bool spare : {false, true}) for (unsigned n = 0; n < 4 && lend_registers(spare); ++n) {}
    }
    void materialize_splits();
protected:
    bool is_phi(const Instruction& instruction) const { return policy_.is_phi(instruction); }
    std::size_t index_of(machine::BlockId id) const {
        if (id.value < function_.blocks.size() && function_.blocks[id.value].id == id) return id.value;
        for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
            if (function_.blocks[index].id == id) return index;
        }
        return function_.blocks.size();
    }

    bool has_phi(const machine::Block& block) {
        return !block.instructions.empty() && is_phi(block.instructions.front());
    }

    // The position of the `occurrence`-th entry equal to `id`.
    template <typename Items, typename Match>
    static std::optional<std::size_t> nth(const Items& items, std::size_t occurrence, Match match) {
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (match(items[index]) && occurrence-- == 0) return index;
        }
        return std::nullopt;
    }

    // How many entries before `position` of a block's predecessors equal
    // the one at `position`.
    static std::size_t occurrence(const machine::Block& block, std::size_t position) {
        return static_cast<std::size_t>(std::count(block.predecessors.begin(),
                                                   block.predecessors.begin() +
                                                       static_cast<std::ptrdiff_t>(position),
                                                   block.predecessors[position]));
    }

    // Gives the edge from a conditional branch into predecessor `slot` of a
    // block a block of its own, and returns its index.
    std::size_t split_edge(std::size_t target, std::size_t slot) {
        const auto predecessor_id = function_.blocks[target].predecessors[slot];
        const auto predecessor = index_of(predecessor_id);
        const auto& terminator = function_.blocks[predecessor].instructions.back();
        const auto target_id = function_.blocks[target].id;
        const auto nth_edge = occurrence(function_.blocks[target], slot);
        machine::Block edge;
        edge.id = {next_block_++};
        edge.location = terminator.location;
        edge.label = "edge." + std::to_string(edge.id.value);
        edge.reachable = true;
        edge.predecessors = {predecessor_id};
        edge.successors = {target_id};
        Instruction branch;
        branch.kind = machine::InstructionKind::Branch;
        // This transfer and its PHI copies follow a completed test.
        // Attributing them to the test can stop there one iteration late.
        if (terminator.inline_site || terminator.location.inline_origin) branch.location = terminator.location;
        branch.inline_site = terminator.inline_site;
        branch.operands.emplace_back(machine::BlockOperand{target_id});
        edge.instructions.push_back(std::move(branch));
        // Retarget the edge in the predecessor, the target's
        // predecessors, and its PHIs.
        auto& from = function_.blocks[predecessor];
        auto& last = from.instructions.back();
        if (const auto position = nth(last.operands, nth_edge, [&](const machine::Operand& operand) {
                const auto* block = std::get_if<machine::BlockOperand>(&operand);
                return block && block->target == target_id;
            })) {
            std::get<machine::BlockOperand>(last.operands[*position]).target = edge.id;
        }
        // Carry the branch hint to the new edge. A degenerate
        // conditional can have two occurrences of the same target.
        if (from.successors.size() == 2 && from.successors[0] == from.successors[1]) {
            from.successors[nth_edge] = edge.id;
            from.prediction.reset();
        } else {
            from.redirect_successor(target_id, edge.id);
        }
        auto& into = function_.blocks[target];
        into.predecessors[slot] = edge.id;
        for (auto& instruction : into.instructions) {
            if (!is_phi(instruction)) break;
            if (const auto position = nth(instruction.operands, nth_edge, [&](const machine::Operand& operand) {
                    const auto* block = std::get_if<machine::BlockOperand>(&operand);
                    return block && block->target == predecessor_id;
                })) {
                std::get<machine::BlockOperand>(instruction.operands[*position]).target = edge.id;
            }
        }
        const auto after = std::find(function_.layout.begin(), function_.layout.end(), predecessor_id);
        function_.layout.insert(after == function_.layout.end() ? after : after + 1, edge.id);
        function_.blocks.push_back(std::move(edge));
        return function_.blocks.size() - 1;
    }

    std::uint32_t next_block_{};
    machine::StackSlotId home(Register value) {
        if (value.id >= homes_.size()) homes_.resize(value.id + 1);
        if (homes_[value.id]) return *homes_[value.id];
        if (const auto found = arrivals_.find(value.id); found != arrivals_.end()) return *(homes_[value.id] = found->second);
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function_.stack_slots.size())};
        slot.kind = machine::StackSlotKind::Spill;
        slot.size = std::bit_ceil(static_cast<unsigned>((value.mode.bits + 7) / 8));
        slot.alignment = std::min(slot.size, 16U);
        slot.location = function_.location;
        slot.name = "$v" + std::to_string(value.id);
        slot.spill_for = machine::VirtualRegisterId{value.id};
        function_.stack_slots.push_back(slot);
        homes_[value.id] = slot.id;
        return slot.id;
    }
    Register fresh(Register model) {
        const auto id = static_cast<std::uint32_t>(function_.virtual_registers.size());
        const auto kind = function_.virtual_register_classes[model.id];
        function_.virtual_registers.push_back(model.mode);
        function_.virtual_register_classes.push_back(kind);
        function_.virtual_register_assignments.push_back(std::nullopt);
        function_.rematerialized_immediates.push_back(std::nullopt);
        spilled_.push_back(false);
        unspillable_.push_back(true);
        return Register::virtual_register({id}, model.mode);
    }
    Instruction access(bool load, Register reg, Register owner, const Instruction& near) {
        Instruction result;
        result.kind = InstructionKind::Copy;
        result.location = near.location;
        result.inline_site = near.inline_site;
        const auto place = home(owner);
        result.spill_value = function_.stack_slots[place.value].spill_for;
        result.operands.emplace_back(machine::StackSlotOperand{place, 0, reg.mode});
        (load ? result.defs : result.uses).push_back(reg);
        result.may_load = load;
        result.may_store = !load;
        result.has_side_effects = !load;
        return result;
    }
    static void replace(Instruction& instruction, Register from, Register to, bool definition) {
        auto& registers = definition ? instruction.defs : instruction.uses;
        std::replace(registers.begin(), registers.end(), from, to);
        for (auto& operand : instruction.operands) {
            if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && reg->value == from) reg->value = to;
            if (auto* address = std::get_if<machine::FrameAddressOperand>(&operand); address && address->base == from)
                address->base = to;
        }
    }
    // A home operand is an uncolored SSA name. A waiting value defines
    // that name once, then copies it back on each live exit.
    const AllocationProblem* direct_{};
    // An instruction that forms a constant costs one.
    HomeLoanCosts costs_{2, 2, 2};
    std::map<std::uint32_t, Register> waiting_;

    Instruction transfer(bool load, Register value, Register owner, const Instruction& near) {
        if (!direct_) return access(load, value, owner, near);
        const auto other = value == owner ? waiting_.at(owner.id) : owner;
        Instruction copy;
        copy.kind = InstructionKind::Copy;
        copy.location = near.location;
        copy.inline_site = near.inline_site;
        copy.defs = {load ? value : other};
        copy.uses = {load ? other : value};
        return copy;
    }
    bool restores(const Instruction& i, Register reg) const {
        if (i.kind != InstructionKind::Copy) return false;
        if (!direct_) return i.may_load && i.spill_value == machine::VirtualRegisterId{reg.id};
        auto found = waiting_.find(reg.id);
        return found != waiting_.end() && i.uses.size() == 1 && i.uses.front() == found->second;
    }
    unsigned reload_model(unsigned id) const {
        const auto it = models_.find(id);
        return it == models_.end() ? id : it->second;
    }
    // STEPS form the value in several instructions that write one register.
    bool color_reload(const AllocationProblem&, unsigned, const DenseSet&, const DenseSet* occupied = nullptr,
                      std::span<const Instruction> steps = {});
    bool lend_registers(bool spare);
    // Loans that found no register, by value and loop header. Constants
    // count down from the last number.
    std::set<std::pair<std::uint32_t, std::uint32_t>> refused_loans_;
    std::vector<std::vector<Instruction>> constants_;
    std::unordered_multimap<std::size_t, std::uint32_t> constant_index_;
    // The names of constants that left a loop, with one that the problem knows.
    std::unordered_map<std::uint32_t, std::uint32_t> models_;
    // Whether an instruction only forms a value that it can form anywhere.
    bool repeatable(const Instruction& i) const {
        return policy_.is_rematerializable && i.defs.size() == 1 && virtual_reg(i.defs[0]) && i.clobbers.empty() && !i.patch &&
            !i.may_load && !i.may_store && !i.has_side_effects && policy_.is_rematerializable(i);
    }
    void separate_definitions(std::uint32_t id, const MachineLiveness& live);
    machine::Function& function_;
    const RegisterFile& file_;
    const CallPreservation& own_;
    const AllocationPolicy& policy_;
    std::vector<bool> spilled_, unspillable_;
    std::vector<std::optional<machine::StackSlotId>> homes_;
    // The incoming argument slots that are homes from the start.
    std::unordered_map<std::uint32_t, machine::StackSlotId> arrivals_;
};

class Allocator : private RangeSplits {
public:
    Allocator(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
              const AllocationPolicy& policy, Diagnostics& diagnostics)
        : RangeSplits(function, file, own, policy), diagnostics_(diagnostics) {}
    AllocationResult run();
private:
    // A conditional edge into a block with PHIs gets a block of its own,
    // where the edge's copies go.
    bool split_critical_edges() {
        for (const auto& block : function_.blocks) next_block_ = std::max(next_block_, block.id.value + 1U);
        for (std::size_t target = 0; target < function_.blocks.size(); ++target) {
            if (!has_phi(function_.blocks[target])) continue;
            for (std::size_t slot = 0; slot < function_.blocks[target].predecessors.size(); ++slot) {
                const auto predecessor = index_of(function_.blocks[target].predecessors[slot]);
                const auto& terminator = function_.blocks[predecessor].instructions.back();
                if (terminator.kind == machine::InstructionKind::IndirectBranch) {
                    diagnostics_.error(terminator.location,
                                       "register allocation does not support a "
                                       "computed goto to a block that merges values");
                    return false;
                }
                if (terminator.kind == machine::InstructionKind::ConditionalBranch) split_edge(target, slot);
            }
        }
        return true;
    }

    void rewrite_spills(const std::vector<bool>& newly_spilled);
    enum class ReloadScope { Block, Paths, Parts, Assigned };
    void keep_region_reloads(ReloadScope, const AllocationProblem&);
    void advance_reloads();
    void hoist_reloads(const AllocationProblem& original);
    std::unordered_set<std::uint32_t> reusable_spills_;
    void add_phi_scratches();
    void finish();
    void color_homes();
    void find_arguments();
    void find_arrivals();
    Diagnostics& diagnostics_;
    // Names that a rewritten definition writes in front of its store.
    std::vector<bool> spill_results_;
    // The instructions that form a value, the inputs of the last one first.
    std::unordered_map<std::uint32_t, std::vector<Instruction>> recipes_;
    std::unordered_set<std::uint32_t> phi_scratch_blocks_;
    AllocationResult result_;
    // The values the function receives. Unoptimized code gives each a home
    // of its own, so that a debugger finds them to the end.
    std::vector<std::uint32_t> arguments_;
};

void Allocator::rewrite_spills(const std::vector<bool>& newly_spilled) {
    // A copy may take only the low bits of a value. Its home holds all of
    // them, and where the low ones lie depends on the byte order.
    const auto whole = [](Register reg, Register owner) {
        reg.mode = owner.mode;
        return reg;
    };
    const auto selected = [&](Register reg) { return virtual_reg(reg) && reg.id < newly_spilled.size() && newly_spilled[reg.id]; };
    std::unordered_set<std::uint32_t> inputs;
    for (auto& block : function_.blocks) {
        std::vector<Instruction> code;
        auto size = block.instructions.size();
        for (const auto& instruction : block.instructions) {
            if (is_phi(instruction)) continue;
            size += static_cast<std::size_t>(std::ranges::count_if(instruction.uses, selected));
            size += static_cast<std::size_t>(std::ranges::count_if(instruction.defs, selected));
        }
        code.reserve(size);
        std::vector<Register> uses, defs;
        std::vector<Instruction> stores;
        for (auto& instruction : block.instructions) {
            if (is_phi(instruction)) { code.push_back(std::move(instruction)); continue; }
            if (instruction.defs.size() == 1 && selected(instruction.defs.front()) &&
                (recipes_.contains(instruction.defs.front().id) || arrivals_.contains(instruction.defs.front().id))) continue;
            if (instruction.kind == InstructionKind::Copy && instruction.defs.size() == 1 && instruction.uses.size() == 1) {
                const auto to = instruction.defs[0], source = instruction.uses[0];
                if (selected(to) && (!virtual_reg(source) || (!selected(source) && to.mode == source.mode &&
                        function_.virtual_register_classes[to.id] == function_.virtual_register_classes[source.id]))) {
                    code.push_back(access(false, whole(instruction.uses[0], instruction.defs[0]), instruction.defs[0], instruction));
                    code.back().take_debug_place(instruction);
                    continue;
                }
                if (selected(instruction.uses[0]) && !virtual_reg(instruction.defs[0])) {
                    const auto use = instruction.uses[0];
                    const auto dest = instruction.defs[0];
                    const auto recipe = recipes_.find(use.id);
                    if (recipe == recipes_.end()) {
                        code.push_back(access(true, whole(dest, use), use, instruction));
                        code.back().take_debug_place(instruction);
                        continue;
                    }
                    // A reserved argument register is writable here, but a
                    // fresh reload cannot take its color. Earlier arguments
                    // may already occupy every other register in the class.
                    if (file_.reserved.contains(dest.id) && dest.mode == use.mode &&
                        recipe->second.size() == 1 && recipe->second.front().uses.empty() &&
                        recipe->second.front().defs.front() == use) {
                        const auto cls = file_.class_for(function_.virtual_register_classes[use.id], use.mode.bits);
                        if (cls && std::ranges::any_of(file_.classes[*cls].order, [&](RegisterCandidate c) {
                                return c.count == 1 && c.first == dest.id;
                            })) {
                            auto form = recipe->second.front();
                            replace(form, use, dest, true);
                            form.location = instruction.location;
                            form.inline_site = instruction.inline_site;
                            form.take_debug_place(instruction);
                            code.push_back(std::move(form));
                            continue;
                        }
                    }
                }
            }
            uses.clear();
            for (auto use : instruction.uses) if (selected(use) && std::find(uses.begin(), uses.end(), use) == uses.end()) uses.push_back(use);
            for (auto use : uses) {
                const auto reload = fresh(use);
                if (const auto recipe = recipes_.find(use.id); recipe != recipes_.end()) {
                    auto steps = recipe->second;
                    for (std::size_t i = 0; i < steps.size(); ++i) {
                        const auto formed = steps[i].defs.front();
                        const auto copy = i + 1 == steps.size() ? reload : fresh(formed);
                        if (i + 1 != steps.size()) inputs.insert(formed.id);
                        replace(steps[i], formed, copy, true);
                        for (std::size_t j = i + 1; j < steps.size(); ++j) replace(steps[j], formed, copy, false);
                        steps[i].location = instruction.location;
                        steps[i].inline_site = instruction.inline_site;
                        // The recipe can predate assignments between
                        // the original definition and this use.
                        steps[i].take_debug_place(instruction);
                        code.push_back(std::move(steps[i]));
                    }
                } else code.push_back(access(true, reload, use, instruction));
                replace(instruction, use, reload, false);
            }
            stores.clear();
            defs = instruction.defs;
            for (auto def : defs) if (selected(def)) {
                const auto temporary = fresh(def);
                spill_results_.resize(temporary.id + 1);
                spill_results_[temporary.id] = true;
                replace(instruction, def, temporary, true);
                stores.push_back(access(false, temporary, def, instruction));
                // A spill after a definition holds the state of the
                // following instruction. If the definition disappears,
                // the spill must not stop on its row with the new value.
                auto& save = stores.back();
                if (!save.inline_site && !save.location.inline_origin) save.location = {};
            }
            code.push_back(std::move(instruction));
            code.insert(code.end(), std::make_move_iterator(stores.begin()), std::make_move_iterator(stores.end()));
        }
        block.instructions = std::move(code);
    }
    if (!inputs.empty()) {
        // The first formation of an input can have lost its last reader.
        machine::for_each_instruction(function_, [&](const Instruction& instruction) {
            for (const auto use : instruction.uses) if (virtual_reg(use)) inputs.erase(use.id);
        });
        for (auto& block : function_.blocks) std::erase_if(block.instructions, [&](const Instruction& instruction) {
            return instruction.defs.size() == 1 && virtual_reg(instruction.defs.front()) &&
                   inputs.contains(instruction.defs.front().id);
        });
    }
    add_phi_scratches();
}

// A longer reload range must fit alongside every existing assignment.
// Avoid opening a new preserved register for the sake of one load.
bool RangeSplits::color_reload(const AllocationProblem& problem, unsigned id, const DenseSet& opened,
                               const DenseSet* occupied, std::span<const Instruction> steps) {
    const auto model = reload_model(id);
    const auto& range = problem.values[model];
    if (!range.calls.empty() && !policy_.split_reload_regions) return false;
    auto& colors = function_.virtual_register_assignments;
    auto busy = range.forbidden;
    if (occupied) busy.unite(*occupied);
    else for (const auto other : range.neighbors) {
        if (!colors[other]) continue;
        for (const auto candidate : problem.values[other].candidates)
            if (candidate.first == colors[other]->value) file_.insert_units(busy, candidate);
    }
    for (const auto color : range.candidates) {
        if (color.count != 1 || !file_.available(color) || file_.intersects(busy, color) ||
            problem.needs_call_split(model, color, function_.virtual_registers[id].bits) ||
            (own_.preserved_bits[color.first] && !opened.contains(color.first)) ||
            std::ranges::any_of(steps, [&](const Instruction& step) {
                const auto& value = problem.values[step.defs[0].id];
                return std::ranges::find(value.candidates, color.first, &RegisterCandidate::first) == value.candidates.end() ||
                    file_.intersects(value.forbidden, color);
            })) continue;
        colors[id] = machine::PhysicalRegisterId{color.first};
        return true;
    }
    return false;
}

// First try a common color for all reads in a block, then across blocks.
// When no single color fits, split at pressure on each path. The old
// range ends for free there: its value already has a home. Only erase
// transfers, so even a rarely taken path pays no extra border traffic.
void Allocator::keep_region_reloads(ReloadScope scope, const AllocationProblem& original) {
    const bool across_blocks = scope != ReloadScope::Block;
    const bool same_register = scope == ReloadScope::Assigned;
    const bool parts = scope == ReloadScope::Parts || same_register;
    struct ReloadGroup {
        std::vector<std::size_t> blocks;
        Register first;
        std::unordered_set<std::uint32_t> redundant;
        std::size_t block;
        // Global extent for grouping trials, local extent for conflicts.
        std::size_t begin{}, end{};
        std::size_t start{}, last_read{};
        DenseSet busy{};
    };
    using Available = std::unordered_map<std::uint32_t, std::size_t>;
    std::vector<ReloadGroup> groups;
    std::unordered_map<std::uint32_t, Available> outgoing;
    for (std::size_t index = 0; index < function_.blocks.size(); ++index) {
        const auto& block = function_.blocks[index];
        Available current;
        // A common reload must reach every incoming edge. A predecessor
        // not yet visited, including a backedge, supplies no facts.
        if (across_blocks && block.id != function_.entry && !block.predecessors.empty() &&
            std::ranges::none_of(function_.labels, [&](const auto& label) { return label.block == block.id; })) {
            const auto first = outgoing.find(block.predecessors.front().value);
            if (first != outgoing.end()) current = first->second;
            for (const auto pred : block.predecessors) {
                const auto path = outgoing.find(pred.value);
                if (path == outgoing.end()) { current.clear(); break; }
                std::erase_if(current, [&](const auto& item) {
                    const auto same = path->second.find(item.first);
                    return same == path->second.end() || same->second != item.second;
                });
            }
        }
        for (const auto& instruction : block.instructions) {
            if (is_phi(instruction))
                for (auto def : instruction.defs) if (virtual_reg(def)) current.erase(def.id);
            if (!current.empty() && parts) {
                // A reload can start a new range on just the high-pressure
                // path. Keep the old one on the other outgoing paths.
                const auto& assigned = function_.virtual_register_assignments;
                const bool call = instruction.kind == InstructionKind::Call;
                const auto preserved = call ? instruction_preservation(file_, instruction) : CallPreservation{};
                std::erase_if(current, [&](const auto& item) {
                    if (instruction.spill_value && instruction.may_load &&
                        instruction.spill_value->value == item.first) return false;
                    const auto first = groups[item.second].first;
                    if (!assigned[first.id]) return true;
                    const auto color = file_.view(assigned[first.id]->value, first.mode.bits);
                    if (call && (same_register || !preserved.preserves(color, first.mode.bits))) return true;
                    for (const auto* regs : {&instruction.defs, &instruction.clobbers}) for (auto r : *regs) {
                        if (virtual_reg(r) && !assigned[r.id]) continue;
                        const auto unit = virtual_reg(r) ? assigned[r.id]->value : r.id;
                        if (file_.overlaps(color, file_.view(unit, r.mode.bits))) return true;
                    }
                    return false;
                });
            } else if (instruction.kind == InstructionKind::Call) current.clear();
            const auto owner = instruction.spill_value;
            if (!owner || (!parts && !reusable_spills_.contains(owner->value))) continue;
            if (instruction.may_store) {
                current.erase(owner->value);
                // A copy into a home can store an existing value directly.
                // Only a fresh spill temporary has its own local definition
                // and can be recolored with this group of reloads.
                if (parts && instruction.uses.size() == 1 && virtual_reg(instruction.uses.front()) &&
                    instruction.uses.front().id < spill_results_.size() && spill_results_[instruction.uses.front().id]) {
                    current[owner->value] = groups.size();
                    groups.push_back({{}, instruction.uses.front(), {}, index});
                }
            }
            if (!instruction.may_load || instruction.defs.size() != 1 ||
                !virtual_reg(instruction.defs.front())) continue;
            const auto reg = instruction.defs.front();
            const auto found = current.find(owner->value);
            const auto& assigned = function_.virtual_register_assignments;
            if (found == current.end() || reg.mode != groups[found->second].first.mode ||
                (same_register && (!assigned[reg.id] || assigned[reg.id] != assigned[groups[found->second].first.id]))) {
                current[owner->value] = groups.size();
                groups.push_back({{}, reg, {}, index});
            } else {
                auto& group = groups[found->second];
                if (group.blocks.empty() || group.blocks.back() != index) group.blocks.push_back(index);
                group.redundant.insert(reg.id);
            }
        }
        if (across_blocks && block.edge_programs.empty())
            outgoing.emplace(block.id.value, std::move(current));
    }
    std::erase_if(groups, [](const auto& group) { return group.redundant.empty(); });
    if (groups.empty()) return;
    // Each virtual reload has a fresh register and belongs to one group.
    std::vector<ReloadGroup*> members(original.values.size());
    for (auto& group : groups) {
        members[group.first.id] = &group;
        for (const auto id : group.redundant) members[id] = &group;
    }
    std::size_t position = 0;
    if (!same_register) machine::for_each_instruction(function_, [&](const Instruction& instruction) {
        ++position;
        for (const auto* registers : {&instruction.defs, &instruction.uses}) {
            for (const auto reg : *registers) {
                if (!virtual_reg(reg) || !members[reg.id]) continue;
                auto& group = *members[reg.id];
                if (!group.begin) group.begin = position;
                group.end = position;
            }
        }
    });
    // A previous pass may have extended a reload into later blocks.
    // Redirect those reads too when the reload itself goes away.
    if (parts) for (std::size_t b = 0; b < function_.blocks.size(); ++b) {
        for (const auto& op : function_.blocks[b].instructions) for (auto use : op.uses) {
            if (!virtual_reg(use)) continue;
            auto* group = members[use.id];
            if (group && use.id != group->first.id && group->blocks.back() != b)
                group->blocks.push_back(b);
        }
    }
    // Rewrite all groups of a round in one pass over their blocks.
    std::vector<const ReloadGroup*> merged(original.values.size());
    const auto merge = [&](machine::Function& function, const std::vector<ReloadGroup*>& round) {
        std::vector<std::size_t> blocks;
        for (const auto* group : round) {
            for (const auto id : group->redundant) merged[id] = group;
            blocks.insert(blocks.end(), group->blocks.begin(), group->blocks.end());
        }
        std::ranges::sort(blocks);
        blocks.erase(std::unique(blocks.begin(), blocks.end()), blocks.end());
        const auto redundant = [&](Register reg) { return virtual_reg(reg) && merged[reg.id]; };
        for (const auto index : blocks) {
            auto& instructions = function.blocks[index].instructions;
            std::erase_if(instructions, [&](const Instruction& instruction) {
                return instruction.may_load && instruction.defs.size() == 1 && redundant(instruction.defs.front());
            });
            for (auto& instruction : instructions) {
                if (std::ranges::none_of(instruction.uses, redundant)) continue;
                const auto uses = instruction.uses;
                for (const auto use : uses)
                    if (redundant(use)) replace(instruction, use, merged[use.id]->first, false);
            }
        }
        for (const auto* group : round)
            for (const auto id : group->redundant) merged[id] = nullptr;
    };
    // The path walk checked for clobbers between each pair of
    // equal assignments. Their uses keep the same physical register,
    // so no interference graph or recoloring trial is needed.
    if (same_register) {
        std::vector<ReloadGroup*> all;
        for (auto& group : groups) all.push_back(&group);
        merge(function_, all);
        return;
    }
    // Groups that never meet share a trial. Take the lowest free round, so
    // that there are only as many trials as groups overlap at one place.
    using Range = std::pair<std::size_t, std::size_t>;
    std::priority_queue<Range, std::vector<Range>, std::greater<>> ends;
    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> vacant;
    std::vector<std::vector<ReloadGroup*>> rounds;
    for (auto& group : groups) {
        for (; !ends.empty() && ends.top().first < group.begin; ends.pop()) vacant.push(ends.top().second);
        if (vacant.empty()) {
            vacant.push(rounds.size());
            rounds.emplace_back();
        }
        rounds[vacant.top()].push_back(&group);
        ends.emplace(group.end, vacant.top());
        vacant.pop();
    }
    auto& colors = function_.virtual_register_assignments;
    // Prove some trials impossible without rebuilding interference. A
    // merged reload conflicts with values live at its first load and with
    // definitions before its last local read. Only count assignments no
    // trial can change. Ignore live-outs, PHI reads and possible aliases.
    if (rounds.size() > 1) {
        const auto fixed = [&](std::size_t id, auto visit) {
            if (!colors[id] || members[id]) return;
            for (auto candidate : original.values[id].candidates)
                if (candidate.first == colors[id]->value) file_.each_unit(candidate, visit);
        };
        std::vector<std::size_t> next(file_.units.size());
        auto first = groups.begin();
        while (first != groups.end()) {
            const auto b = first->block;
            const auto& block = function_.blocks[b];
            std::ranges::fill(next, block.instructions.size());
            walk_liveness(block, {}, virtual_identity, policy_.is_phi,
                [&](std::size_t i, const LiveSet&, const LiveSet& after) {
                    const auto& ins = block.instructions[i];
                    if (!is_phi(ins)) for (auto use : ins.uses) {
                        if (!virtual_reg(use)) continue;
                        auto* group = members[use.id];
                        if (group && group->block == b && !group->last_read) group->last_read = i;
                    }
                    for (auto def : ins.defs) {
                        if (!virtual_reg(def)) continue;
                        if (!members[def.id]) {
                            if (!ins.allocation_operands.empty() ||
                                (ins.uses.size() == 1 && policy_.constraints && policy_.constraints(ins).same_bits)) continue;
                            fixed(def.id, [&](unsigned unit) { next[unit] = i; });
                            continue;
                        }
                        auto& group = *members[def.id];
                        if (def != group.first) continue;
                        group.start = i;
                        group.busy = DenseSet(next.size());
                        after.each([&](std::size_t id) {
                            fixed(id, [&](unsigned unit) { group.busy.insert(unit); });
                        });
                        for (std::size_t unit = 0; unit < next.size(); ++unit)
                            if (next[unit] < group.last_read) group.busy.insert(unit);
                    }
                });
            while (first != groups.end() && first->block == b) ++first;
        }
    }
    // Using an opened preserved register costs no additional prologue
    // or epilogue access. Never open one for a reload.
    DenseSet opened(file_.units.size());
    if (policy_.price_loop_spills)
        for (const auto color : colors) if (color) opened.insert(color->value);
    const auto paid = [&](RegisterCandidate candidate) {
        return candidate.count == 1 && file_.available(candidate) &&
               (!own_.preserved_bits[candidate.first] || opened.contains(candidate.first));
    };
    // Merging adds constraints to the first reload, so its original
    // candidates include every color the trial can choose.
    const auto possible = [&](const ReloadGroup* group) {
        return std::ranges::any_of(original.values[group->first.id].candidates, [&](auto candidate) {
            return paid(candidate) && !group->busy.contains(candidate.first);
        });
    };
    // A trial rebuilds the interference of the whole function. Bound them
    // where hundreds of ranges overlap in one huge block.
    auto trials = std::max<std::size_t>(8, (std::size_t{1} << 18) / (position + 1));
    if (policy_.reload_trials) trials = std::min<std::size_t>(trials, policy_.reload_trials);
    if (parts) trials = 1;
    for (const auto& round : rounds) {
        if (rounds.size() > 1 && std::ranges::none_of(round, possible)) continue;
        if (!trials--) break;
        auto trial = function_;
        merge(trial, round);
        DenseSet reloads(trial.virtual_registers.size());
        for (const auto* item : round) reloads.insert(reload_model(item->first.id));
        const auto problem = allocation_problem(trial, file_, policy_, spilled_, unspillable_, {}, &reloads);
        std::vector<ReloadGroup*> accepted;
        for (auto* item : round) {
            auto& group = *item;
            if (!color_reload(problem, group.first.id, opened)) continue;
            accepted.push_back(item);
            // The accepted color now stays live across later reloads.
            for (auto* later = item + 1; later != groups.data() + groups.size(); ++later) {
                if (later->block != group.block || later->start >= group.last_read) break;
                later->busy.insert(colors[group.first.id]->value);
            }
        }
        merge(function_, accepted);
    }
}

// In a chain of consumers with reloaded operands, the same scratch
// register often forces the next load to wait for the previous use.
// Speculate one instruction of overlap and try the free colors.
void Allocator::advance_reloads() {
    struct Window { unsigned block, use, end; };
    std::vector<Window> windows;
    const auto reload = [](const Instruction& i) {
        return i.spill_value && i.may_load && i.kind == InstructionKind::Copy &&
               i.defs.size() == 1 && virtual_reg(i.defs.front());
    };
    for (unsigned b = 0; b < function_.blocks.size(); ++b) {
        const auto& code = function_.blocks[b].instructions;
        for (unsigned n = 1; n + 2 < code.size(); ++n) {
            const auto& op = code[n];
            if (!reload(code[n - 1]) || !reload(code[n + 1]) ||
                op.kind != InstructionKind::Target || op.has_side_effects || op.may_trap ||
                op.may_store || op.may_load || op.is_volatile_access || op.local_program || op.patch ||
                op.frame_effect || !op.frame_unwind.empty() || op.call_probe || op.delay_slot ||
                std::ranges::find(op.uses, code[n - 1].defs.front()) == op.uses.end()) continue;
            unsigned end = n + 2;
            while (end < code.size() && reload(code[end])) ++end;
            windows.push_back({b, n, end});
        }
    }
    if (windows.empty()) return;
    auto trial = function_;
    for (auto [b, n, end] : windows) {
        auto& c = trial.blocks[b].instructions;
        std::rotate(c.begin() + n, c.begin() + n + 1, c.begin() + end);
    }
    const auto problem = build_allocation_problem(trial, file_, policy_, spilled_, unspillable_);
    DenseSet opened(file_.units.size());
    for (auto c : function_.virtual_register_assignments) if (c) opened.insert(c->value);
    for (auto [b, n, end] : windows) {
        auto& c = function_.blocks[b].instructions;
        for (unsigned j = n + 1; j < end; ++j) {
            const auto id = c[j].defs.front().id;
            if (!color_reload(problem, id, opened)) break;
            std::swap(c[j - 1], c[j]);
        }
    }
}

// An invariant spilled for the surrounding region can still fit across
// an inner loop. Try extending the reloads together, after coloring:
// other values keep their assignments and a failed trial incurs no spill.
void Allocator::hoist_reloads(const AllocationProblem& original) {
    const auto& blocks = function_.blocks;
    const auto count = blocks.size();
    auto loops = natural_loops(count,
        [&](unsigned b) -> const auto& { return blocks[b].successors; },
        [&](unsigned b) -> const auto& { return blocks[b].predecessors; },
        allocation_dominance(function_, original.live));
    if (loops.empty()) return;
    // Give the innermost loop first choice of a short live range.
    std::stable_sort(loops.begin(), loops.end(), [](const auto& a, const auto& b) { return a.size < b.size; });
    std::vector<std::optional<unsigned>> to(function_.virtual_registers.size());
    std::vector<unsigned> candidates;
    for (const auto& loop : loops) {
        const auto& header = blocks[loop.header];
        if (header.predecessors.size() != 2 || header.id == function_.entry) continue;
        auto pred = header.predecessors.front().value;
        if (loop.members[pred]) pred = header.predecessors.back().value;
        const auto& before = blocks[pred];
        if (loop.members[pred] || before.successors.size() != 1 || before.instructions.empty() ||
            before.instructions.back().kind != InstructionKind::Branch || !before.edge_programs.empty()) continue;
        std::vector<unsigned> members;
        std::unordered_set<unsigned> written;
        // Spilled PHIs write their homes on the incoming edges, without
        // an explicit store. Only speculate reads of private spill slots.
        bool barrier = false;
        for (unsigned b = 0; b < count; ++b) {
            if (!loop.members[b]) continue;
            members.push_back(b);
            if (!blocks[b].edge_programs.empty()) barrier = true;
            for (const auto& i : blocks[b].instructions) {
                if (i.kind == InstructionKind::Call) barrier = true;
                if (i.spill_value && i.may_store) written.insert(i.spill_value->value);
                if (is_phi(i)) for (auto r : i.defs) if (virtual_reg(r)) written.insert(r.id);
            }
        }
        if (barrier) continue;
        for (auto b : members) for (const auto& i : blocks[b].instructions) {
            if (!i.spill_value || !i.may_load || i.kind != InstructionKind::Copy ||
                i.defs.size() != 1 || !virtual_reg(i.defs[0]) || written.contains(i.spill_value->value)) continue;
            const auto id = i.defs[0].id;
            if (to[id]) continue;
            to[id] = pred;
            candidates.push_back(id);
        }
    }
    if (candidates.empty()) return;
    const auto apply = [&](machine::Function& f) {
        std::vector<std::pair<unsigned, Instruction>> staged;
        for (auto& block : f.blocks)
            std::erase_if(block.instructions, [&](const Instruction& i) {
                if (!i.spill_value || !i.may_load || i.defs.size() != 1 || !virtual_reg(i.defs[0])) return false;
                const auto dest = to[i.defs[0].id];
                if (!dest) return false;
                staged.emplace_back(*dest, i);
                return true;
            });
        for (auto& [b, load] : staged) {
            auto& code = f.blocks[b].instructions;
            // The reload now precedes even the first loop test.
            load.location = {};
            load.inline_site = code.back().inline_site;
            load.take_debug_place(code.back());
            code.insert(code.end() - 1, std::move(load));
        }
    };
    auto trial = function_;
    apply(trial);
    const auto problem = build_allocation_problem(trial, file_, policy_, spilled_, unspillable_);
    DenseSet opened(file_.units.size());
    for (auto c : function_.virtual_register_assignments) if (c) opened.insert(c->value);
    bool changed = false;
    for (auto id : candidates) {
        if (color_reload(problem, id, opened)) changed = true;
        else to[id].reset();
    }
    if (changed) apply(function_);
}

// Names the reloads of a value apart, with PHIs where they meet the
// original or one another. All of them keep its register.
void RangeSplits::separate_definitions(std::uint32_t id, const MachineLiveness& live) {
    const auto original = Register::virtual_register({id}, function_.virtual_registers[id]);
    const auto count = function_.blocks.size();
    const auto name = [&] {
        const auto result = fresh(original);
        function_.virtual_register_assignments[result.id] = function_.virtual_register_assignments[id];
        return result;
    };
    std::vector<std::optional<Register>> last(count), entry(count);
    std::unordered_set<std::uint32_t> names{id};
    for (std::size_t b = 0; b < count; ++b) for (auto& i : function_.blocks[b].instructions) {
        if (std::ranges::find(i.defs, original) == i.defs.end()) continue;
        last[b] = original;
        if (!restores(i, original)) continue;
        last[b] = name();
        names.insert(last[b]->id);
        if (!direct_) {
            homes_.resize(std::max<std::size_t>(homes_.size(), last[b]->id + 1));
            homes_[last[b]->id] = homes_[id];
        }
        replace(i, original, *last[b], true);
    }
    std::vector<bool> joined(count);
    const auto order = machine::reverse_postorder(function_);
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto b : order) {
            const auto& block = function_.blocks[b];
            if (joined[b] || !live.blocks[live.index(block.id)].in.contains(id)) continue;
            std::optional<Register> value;
            for (const auto pred : block.predecessors) {
                const auto& found = last[pred.value] ? last[pred.value] : entry[pred.value];
                if (!found || found == value) continue;
                if (value) joined[b] = true;
                value = found;
            }
            if (joined[b]) value = name();
            if (value == entry[b]) continue;
            entry[b] = value;
            changed = true;
        }
    }
    // What the variables hold follows the names.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> bindings;
    const auto rebind = [&](std::uint32_t state, Register to) {
        const auto [found, added] = bindings.emplace(std::pair{state, to.id}, state);
        if (!added) return found->second;
        auto values = function_.debug_states[state - 1];
        bool changed = false;
        for (auto& binding : values) if (binding.value == original) {
            binding.value = to;
            changed = true;
        }
        if (changed) {
            function_.debug_states.push_back(std::move(values));
            if (!function_.debug_origins.empty()) function_.debug_origins.push_back(function_.debug_origins[state - 1]);
            found->second = static_cast<std::uint32_t>(function_.debug_states.size());
        }
        return found->second;
    };
    for (std::size_t b = 0; b < count; ++b) {
        auto& block = function_.blocks[b];
        auto current = entry[b];
        for (auto& i : block.instructions) {
            if (i.debug_state && current && *current != original) i.debug_state = rebind(i.debug_state, *current);
            if (is_phi(i)) {
                for (std::size_t n = 0; n + 1 < i.operands.size(); n += 2) {
                    auto& use = std::get<machine::RegisterOperand>(i.operands[n + 1]).value;
                    if (use != original) continue;
                    const auto pred = index_of(std::get<machine::BlockOperand>(i.operands[n]).target);
                    use = *(last[pred] ? last[pred] : entry[pred]);
                }
                i.uses.clear();
                for (std::size_t n = 1; n < i.operands.size(); n += 2)
                    i.uses.push_back(std::get<machine::RegisterOperand>(i.operands[n]).value);
            } else if (current && *current != original) {
                replace(i, original, *current, false);
                std::ranges::replace(i.live_across_call, original, *current);
            }
            for (auto def : i.defs) if (virtual_reg(def) && names.contains(def.id)) current = def;
        }
    }
    for (std::size_t b = 0; b < count; ++b) if (joined[b]) {
        auto& block = function_.blocks[b];
        Instruction phi;
        phi.kind = InstructionKind::Target;
        phi.opcode = policy_.lending_phi;
        phi.location = block.instructions.front().location;
        phi.inline_site = block.instructions.front().inline_site;
        for (const auto pred : block.predecessors) {
            const auto from = last[pred.value] ? *last[pred.value] : entry[pred.value].value_or(original);
            phi.operands.emplace_back(machine::BlockOperand{pred});
            phi.operands.emplace_back(machine::RegisterOperand{from});
            phi.uses.push_back(from);
        }
        phi.defs = {*entry[b]};
        block.instructions.insert(block.instructions.begin(), std::move(phi));
    }
}

// Recipes that form the same constant have the same key.
static std::size_t recipe_key(const std::vector<Instruction>& recipe) {
    std::size_t key = 0;
    const auto mix = [&](std::size_t part) { key = key * 0x100000001b3U + part; };
    for (const auto& step : recipe) {
        mix(step.opcode.value);
        for (const auto& operand : step.operands) {
            if (const auto* immediate = std::get_if<machine::ImmediateOperand>(&operand)) {
                mix(static_cast<std::size_t>(immediate->value));
                mix(static_cast<std::size_t>(immediate->high));
            } else if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand)) {
                mix(std::hash<std::string>{}(symbol->name));
                mix(static_cast<std::size_t>(symbol->addend));
            }
        }
    }
    return key;
}

// A value that a loop never mentions keeps its register all through it, while
// values of the loop live in memory. Let such a sleeping value lend its
// register: its home, written once, gives it back behind the loop. What the
// loop only reads then loads once in front of it, and what the loop forms and
// uses up needs no memory. Other values keep their registers, and what finds
// none stays where it was. Lineage: LLVM's region splitting, GCC's
// -fira-region.
bool RangeSplits::lend_registers(bool spare) {
    const auto count = function_.blocks.size();
    // The transfers of each spilled value, and where every value is named.
    struct Traffic { std::vector<std::pair<unsigned, Register>> loads, stores; bool other{}; };
    std::map<std::uint32_t, Traffic> spills;
    std::vector<std::vector<unsigned>> mentions(function_.virtual_registers.size()), splits(mentions.size());
    std::vector<std::optional<unsigned>> definition(mentions.size());
    const auto mention = [&](Register reg, unsigned b) {
        if (!virtual_reg(reg)) return;
        auto& list = mentions[reg.id];
        if (list.empty() || list.back() != b) list.push_back(b);
    };
    // Where the loops form each constant, some in two steps.
    struct Formation { unsigned block; Register value; std::optional<Register> first; };
    std::map<std::uint32_t, std::vector<Formation>> formations;
    const auto same = [](const std::vector<Instruction>& a, const std::vector<Instruction>& b) {
        return std::ranges::equal(a, b, [](const auto& x, const auto& y) {
            return x.opcode == y.opcode && x.defs[0].mode == y.defs[0].mode &&
                std::ranges::equal(x.operands, y.operands, [](const auto& s, const auto& t) {
                    return s == t || (std::holds_alternative<machine::RegisterOperand>(s) && std::holds_alternative<machine::RegisterOperand>(t));
                });
        });
    };
    if (policy_.loop_constants) for (unsigned b = 0; b < count; ++b) {
        const auto& code = function_.blocks[b].instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            if (!code[n].uses.empty() || !repeatable(code[n])) continue;
            std::vector recipe{code[n]};
            Formation formed{b, code[n].defs[0], {}};
            // Without a color each read forms the value for itself.
            if (direct_ && !function_.virtual_register_assignments[formed.value.id]) continue;
            if (!direct_ && n + 1 < code.size() && code[n + 1].uses == code[n].defs && unspillable_[code[n].defs[0].id] && repeatable(code[n + 1])) {
                formed.first = formed.value;
                formed.value = code[++n].defs[0];
                recipe.push_back(code[n]);
            }
            const auto key = recipe_key(recipe);
            const auto [first, last] = constant_index_.equal_range(key);
            const auto known = std::find_if(first, last, [&](const auto& entry) { return same(recipe, constants_[entry.second]); });
            const auto number = known == last ? static_cast<std::uint32_t>(constants_.size()) : known->second;
            if (known == last) {
                constant_index_.emplace(key, number);
                constants_.push_back(std::move(recipe));
            }
            formations[number].push_back(formed);
        }
    }
    const auto& colors = function_.virtual_register_assignments;
    const auto in_home = [&](Register r) {
        return virtual_reg(r) && !colors[r.id] && !unspillable_[r.id];
    };
    std::vector<bool> joins(mentions.size()), joined(mentions.size());
    for (unsigned b = 0; b < count; ++b) for (const auto& i : function_.blocks[b].instructions) {
        for (auto r : i.defs) {
            mention(r, b);
            if (virtual_reg(r)) definition[r.id] = b;
        }
        for (auto r : i.live_across_call) splits[r.id].push_back(b);
        if (is_phi(i)) {
            for (std::size_t n = 0; n + 1 < i.operands.size(); n += 2) {
                const auto use = std::get<machine::RegisterOperand>(i.operands[n + 1]).value;
                mention(use, static_cast<unsigned>(index_of(std::get<machine::BlockOperand>(i.operands[n]).target)));
                mention(use, b);
                if (virtual_reg(use)) joined[use.id] = true;
            }
            for (auto r : i.defs) if (virtual_reg(r)) joins[r.id] = true;
        } else for (auto r : i.uses) mention(r, b);
        if (direct_) {
            for (auto r : i.defs) if (in_home(r)) spills[r.id].stores.emplace_back(b, r);
            // A PHI reads its operands on the incoming edges. Leave the
            // copies at those edges alone when renaming a loop's reads.
            if (!is_phi(i)) for (auto r : i.uses)
                if (in_home(r)) spills[r.id].loads.emplace_back(b, r);
            continue;
        }
        const auto& regs = i.may_load ? i.defs : i.uses;
        const bool transfer = i.kind == InstructionKind::Copy && i.spill_value && i.may_load != i.may_store &&
            regs.size() == 1 && virtual_reg(regs.front());
        if (transfer) (i.may_load ? spills[i.spill_value->value].loads : spills[i.spill_value->value].stores).emplace_back(b, regs.front());
        else for (const auto& operand : i.operands)
            if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand))
                if (const auto owner = function_.stack_slots[slot->slot.value].spill_for) {
                    spills[owner->value].other = true;
                    if (i.may_store) spills[owner->value].stores.emplace_back(b, Register{});
                }
    }
    std::erase_if(spills, [](const auto& item) { return item.second.loads.empty(); });
    if (spills.empty() && formations.empty() && std::ranges::all_of(splits, &std::vector<unsigned>::empty)) return false;
    const auto live = virtual_liveness(function_, policy_.is_phi);
    auto loops = natural_loops(count,
        [&](unsigned b) -> const auto& { return function_.blocks[b].successors; },
        [&](unsigned b) -> const auto& { return function_.blocks[b].predecessors; },
        allocation_dominance(function_, live));
    if (loops.empty()) return false;
    const auto runs = frame_frequencies(function_, 65536).runs;
    // Outer loops before inner ones. A value with a home sleeps only once, so
    // an unrolled loop comes before the passes it leaves over.
    std::vector<std::uint64_t> reads(count), heat(count);
    if (direct_) {
        for (const auto& [owner, traffic] : spills) for (const auto& load : traffic.loads) reads[load.first] += runs[load.first];
        for (const auto& loop : loops) for (unsigned b = 0; b < count; ++b) if (loop.members[b]) heat[loop.header] += reads[b];
    }
    std::ranges::stable_sort(loops, std::greater{}, [&](const auto& loop) { return std::pair{loop.size, heat[loop.header]}; });

    struct Loan {
        std::uint32_t owner;
        unsigned loop;
        bool local;
        std::uint32_t value;
        std::uint64_t gain;
        bool taken;
        // For a constant, what forms it and where the loop does.
        std::vector<Instruction> recipe{};
        std::vector<Formation> places{};
        std::optional<machine::PhysicalRegisterId> color{};
    };
    // A value that returned from its home behind calls in the loop saves that too.
    struct Sleep { std::uint32_t value; unsigned loop; std::int64_t cost; bool used; };
    // A value that sleeps in a loop wakes up behind each way out, on an edge
    // of its own where other ways join: predecessor `slot` of the block.
    struct Exit { unsigned block; std::optional<std::size_t> slot; std::uint64_t runs; std::optional<std::size_t> edge; };
    struct Border {
        unsigned before;
        std::vector<Exit> exits;
        std::optional<std::size_t> entry;
        std::size_t preheader() const { return entry.value_or(before); }
    };
    std::vector<Loan> loans;
    std::vector<Sleep> sleeps;
    // Whether a loop has values that could lend besides those that offer to.
    std::vector<bool> more(loops.size());
    std::vector<std::optional<Border>> borders(loops.size());
    const auto first_code = [&](const machine::Block& block) {
        return std::find_if_not(block.instructions.begin(), block.instructions.end(),
                                [&](const auto& i) { return is_phi(i); }) - block.instructions.begin();
    };
    // A loan takes over the names that its transfers move, so none of them can
    // sleep in a loop further in.
    std::unordered_set<std::uint32_t> placed, renamed;
    for (unsigned l = 0; l < loops.size(); ++l) {
        const auto& loop = loops[l];
        const auto& header = function_.blocks[loop.header];
        std::optional<unsigned> before;
        unsigned entries = 0;
        for (auto pred : header.predecessors) if (!loop.members[pred.value]) { before = pred.value; ++entries; }
        if (header.id == function_.entry || entries != 1) continue;
        const auto& front = function_.blocks[*before];
        if (front.instructions.empty()) continue;
        const auto kind = front.instructions.back().kind;
        const bool conditional = direct_ && front.successors.size() == 2 &&
            front.successors[0] != front.successors[1] && kind == InstructionKind::ConditionalBranch;
        if (!conditional && (front.successors.size() != 1 || kind != InstructionKind::Branch)) continue;
        Border border{*before, {}, {}};
        bool simple = true;
        for (unsigned b = 0; b < count && simple; ++b) if (loop.members[b])
            for (auto to : function_.blocks[b].successors) if (!loop.members[to.value]) {
                const auto& exit = function_.blocks[to.value];
                Exit out{to.value, {}, std::min(runs[to.value], runs[*before]), {}};
                if (exit.predecessors.size() != 1) {
                    simple = function_.blocks[b].instructions.back().kind == InstructionKind::ConditionalBranch &&
                        function_.blocks[b].successors[0] != function_.blocks[b].successors[1];
                    out.slot = std::ranges::find(exit.predecessors, function_.blocks[b].id) - exit.predecessors.begin();
                    out.runs = std::min(out.runs, runs[b]);
                }
                simple &= out.slot || first_code(exit) == 0;
                border.exits.push_back(out);
            }
        if (!simple) continue;
        const auto within = [&](std::uint32_t id) {
            const auto inside = [&](unsigned b) { return loop.members[b] != 0; };
            return std::ranges::all_of(mentions[id], inside) && std::ranges::all_of(splits[id], inside);
        };
        std::vector<Loan> wanted;
        for (const auto& [owner, traffic] : spills) {
            // A value with a color only sleeps in another loop.
            if (colors[owner] || placed.contains(owner) || refused_loans_.contains({owner, header.id.value})) continue;
            const auto inside = [&](const auto& access) { return loop.members[access.first] != 0; };
            if (!std::ranges::any_of(traffic.loads, inside)) continue;
            std::uint64_t cycles = 0;
            bool whole = true;
            for (const auto& access : traffic.loads) if (inside(access)) {
                cycles += runs[access.first] * costs_.read;
                if (!direct_) whole &= within(access.second.id);
            }
            if (!whole) continue;
            const bool written = joins[owner] ? loop.members[*definition[owner]] : std::ranges::any_of(traffic.stores, inside);
            // A PHI stores its value on each way in.
            const bool stored = joins[owner] ? !direct_ && traffic.stores.empty() :
                traffic.stores.size() == 1 && within(traffic.stores.front().second.id);
            const bool local = written && stored && !traffic.other && within(owner) && std::ranges::all_of(traffic.loads, inside);
            if (written && !local) continue;
            if (local) cycles += runs[joins[owner] ? *definition[owner] : traffic.stores.front().first] * costs_.store;
            else if (cycles <= runs[*before] * costs_.load) continue;
            else cycles -= runs[*before] * costs_.load;
            wanted.push_back({owner, l, local, 0, cycles, true});
        }
        const auto formed_here = [&](const Formation& f) {
            return loop.members[f.block] && !joined[f.value.id] && within(f.value.id) && (!direct_ || splits[f.value.id].empty());
        };
        for (const auto& [number, places] : formations) {
            const auto owner = UINT32_MAX - number;
            if (placed.contains(owner) || refused_loans_.contains({owner, header.id.value})) continue;
            std::uint64_t cycles = 0;
            std::vector<Formation> here;
            std::ranges::copy_if(places, std::back_inserter(here), formed_here);
            for (const auto& place : here) cycles += runs[place.block];
            if (cycles <= runs[*before]) continue;
            const auto& recipe = constants_[number];
            const auto steps = policy_.recipe_instructions ? policy_.recipe_instructions(recipe.back()) + (recipe.size() - 1) : recipe.size();
            // A single instruction often fills a slot behind a branch or a load.
            const auto gain = direct_ && steps == 1 ? (cycles - runs[*before]) / 4 : (cycles - runs[*before]) * steps;
            wanted.push_back({owner, l, false, 0, gain, true, recipe, std::move(here)});
        }
        std::vector<Sleep> sleeping;
        // A coalesced register can carry several live views. Splitting
        // those names independently loses the proof that they agree,
        // and a narrow restore could overwrite a wider one.
        DenseSet shared;
        const auto& incoming = live.blocks[live.index(header.id)].in;
        if (direct_) {
            DenseSet seen(file_.units.size());
            shared = DenseSet(file_.units.size());
            incoming.each([&](std::size_t id) {
                const auto storage = machine::storage_register(function_, static_cast<std::uint32_t>(id));
                if (!storage) return;
                const auto view = file_.view(storage->value, function_.virtual_registers[id].bits);
                if (file_.intersects(seen, view)) file_.insert_units(shared, view);
                file_.insert_units(seen, view);
            });
        }
        incoming.each([&](std::size_t index) {
            const auto id = static_cast<std::uint32_t>(index);
            // A split at a call outside the loop still needs the
            // original name and its home. Inside, keep the value in
            // memory across all calls, right up to the loop exits.
            if (direct_ && (waiting_.contains(id) ||
                std::ranges::any_of(splits[id], [&](unsigned b) { return !loop.members[b]; }) ||
                std::ranges::any_of(sleeps, [&](const auto& s) { return s.value == id; }))) return;
            if (!colors[id] || unspillable_[id] || !definition[id] || renamed.contains(id) ||
                refused_loans_.contains({id, header.id.value})) return;
            const auto view = file_.view(colors[id]->value, function_.virtual_registers[id].bits);
            if (view.count != 1 || (direct_ && file_.intersects(shared, view)) ||
                std::ranges::any_of(mentions[id], [&](unsigned b) { return loop.members[b]; }) ||
                std::ranges::any_of(sleeps, [&](const auto& s) { return s.value == id && loops[s.loop].members[loop.header]; })) return;
            // Each way into the loop leads out of it once.
            std::uint64_t reloads = 0;
            for (const auto& exit : border.exits)
                if (live.blocks[live.index(function_.blocks[exit.block].id)].in.contains(id)) reloads += exit.runs;
            auto cost = static_cast<std::int64_t>(std::min(runs[*definition[id]], runs[*before]) * costs_.store +
                                                  std::min(reloads, runs[*before]) * costs_.load);
            if (!costs_.deferred_call_reloads) for (auto b : splits[id]) if (loop.members[b])
                cost -= static_cast<std::int64_t>(runs[b] * costs_.load);
            sleeping.push_back({id, l, cost, true});
        });
        std::ranges::stable_sort(wanted, std::greater{}, &Loan::gain);
        std::ranges::stable_sort(sleeping, {}, &Sleep::cost);
        std::size_t lent = 0;
        while (lent < sleeping.size() && (sleeping[lent].cost < 0 ||
               (lent < wanted.size() && std::cmp_greater(wanted[lent].gain, sleeping[lent].cost)))) ++lent;
        more[l] = lent < sleeping.size();
        sleeping.resize(lent);
        // Short ranges can share a register.
        const auto most = 4 * lent + (spare ? 8 : 0);
        if (wanted.size() > most) wanted.resize(most);
        for (auto& loan : wanted) {
            // A step before the last keeps its result in the same register.
            if (!direct_) for (std::size_t n = 0; n < loan.recipe.size(); ++n) {
                const auto formed = loan.recipe[n].defs[0], name = fresh(formed);
                replace(loan.recipe[n], formed, name, true);
                if (n + 1 < loan.recipe.size()) replace(loan.recipe[n + 1], formed, name, false);
                loan.value = name.id;
            }
            if (direct_ && !loan.recipe.empty()) loan.value = loan.places.front().value.id;
            else if (direct_ || loan.local) loan.value = loan.owner;
            else if (loan.recipe.empty())
                loan.value = fresh(Register::virtual_register({loan.owner}, function_.virtual_registers[loan.owner])).id;
            placed.insert(loan.owner);
            if (!direct_ && loan.recipe.empty()) {
                const auto& traffic = spills.at(loan.owner);
                for (const auto* accesses : {&traffic.loads, &traffic.stores})
                    for (const auto& [block, reg] : *accesses) if (loop.members[block] && virtual_reg(reg)) renamed.insert(reg.id);
            }
        }
        if (wanted.empty() && sleeping.empty()) continue;
        borders[l] = std::move(border);
        loans.insert(loans.end(), wanted.begin(), wanted.end());
        sleeps.insert(sleeps.end(), sleeping.begin(), sleeping.end());
    }
    if (sleeps.empty() && loans.empty()) return false;
    std::ranges::stable_sort(loans, std::greater{}, &Loan::gain);

    const auto apply = [&](machine::Function& f) {
        std::unordered_map<std::uint32_t, std::uint32_t> names;
        std::unordered_set<std::uint32_t> formed;
        for (const auto& loan : loans) if (loan.taken) for (const auto& place : loan.places) {
            names[place.value.id] = loan.value;
            formed.insert(place.value.id);
            if (place.first) formed.insert(place.first->id);
        }
        if (!formed.empty()) for (auto& block : f.blocks) std::erase_if(block.instructions, [&](const Instruction& i) {
            return i.defs.size() == 1 && virtual_reg(i.defs[0]) && formed.contains(i.defs[0].id);
        });
        for (const auto& loan : loans) if (loan.taken && loan.recipe.empty()) {
            const auto& loop = loops[loan.loop];
            if (direct_) {
                if (!loan.local) for (unsigned b = 0; b < count; ++b) if (loop.members[b]) {
                    const auto mode = f.virtual_registers[loan.owner];
                    for (auto& i : f.blocks[b].instructions) if (!is_phi(i))
                        replace(i, Register::virtual_register({loan.owner}, mode),
                                Register::virtual_register({loan.value}, mode), false);
                }
                continue;
            }
            for (unsigned b = 0; b < count; ++b) if (loop.members[b])
                std::erase_if(f.blocks[b].instructions, [&](const Instruction& i) {
                    if (i.kind != InstructionKind::Copy || !i.spill_value || i.spill_value->value != loan.owner) return false;
                    const auto reg = i.may_load ? i.defs.front() : i.uses.front();
                    if (!virtual_reg(reg)) return false;
                    names[reg.id] = loan.value;
                    return true;
                });
        }
        if (!names.empty()) for (auto& block : f.blocks) for (auto& i : block.instructions)
            for (const bool defs : {false, true}) {
                const auto regs = defs ? i.defs : i.uses;
                for (auto reg : regs) if (virtual_reg(reg)) if (const auto to = names.find(reg.id); to != names.end())
                    replace(i, reg, Register::virtual_register({to->second}, reg.mode), defs);
            }
        const auto whole = [&](std::uint32_t id) { return Register::virtual_register({id}, function_.virtual_registers[id]); };
        for (const auto& s : sleeps) if (s.used && !splits[s.value].empty())
            for (unsigned b = 0; b < count; ++b) if (loops[s.loop].members[b])
                for (auto& i : f.blocks[b].instructions) std::erase(i.live_across_call, whole(s.value));
        std::map<std::uint32_t, std::uint64_t> stores;
        for (const auto& s : sleeps) if (s.used) stores[s.value] += runs[borders[s.loop]->before];
        for (const auto& s : sleeps) if (s.used && stores[s.value] < runs[*definition[s.value]]) {
            auto& code = f.blocks[borders[s.loop]->preheader()].instructions;
            code.insert(code.end() - 1, transfer(false, whole(s.value), whole(s.value), code.back()));
        }
        for (const auto& [id, total] : stores) if (total >= runs[*definition[id]]) {
            auto& block = f.blocks[*definition[id]];
            auto at = std::ranges::find_if(block.instructions, [&](const auto& i) {
                return std::ranges::find(i.defs, id, [](Register r) { return virtual_reg(r) ? r.id : UINT32_MAX; }) != i.defs.end();
            });
            const auto near = *at;
            if (is_phi(near)) at = block.instructions.begin() + first_code(block);
            else ++at;
            block.instructions.insert(at, transfer(false, whole(id), whole(id), near));
        }
        for (const auto& loan : loans) if (loan.taken && !loan.local) {
            auto& code = f.blocks[borders[loan.loop]->preheader()].instructions;
            if (loan.recipe.empty()) code.insert(code.end() - 1, transfer(true, whole(loan.value), whole(loan.owner), code.back()));
            for (auto step : loan.recipe) {
                step.location = code.back().location;
                step.inline_site = code.back().inline_site;
                step.debug_state = 0;
                code.insert(code.end() - 1, std::move(step));
            }
        }
        for (const auto& s : sleeps) if (s.used) for (const auto& exit : borders[s.loop]->exits) {
            if (!live.blocks[live.index(function_.blocks[exit.block].id)].in.contains(s.value)) continue;
            auto& code = f.blocks[exit.edge.value_or(exit.block)].instructions;
            code.insert(code.begin(), transfer(true, whole(s.value), whole(s.value), code.front()));
        }
    };
    auto& assigned = function_.virtual_register_assignments;
    DenseSet opened(file_.units.size());
    // The home allocator may already have saved its preserved registers.
    // A color written only on paths that never return is not open.
    if (direct_) {
        const auto written = machine::virtual_writes(function_, machine::save_paths(function_));
        for (unsigned id = 0; id < colors.size(); ++id)
            if (colors[id] && written[id]) opened.insert(colors[id]->value);
    } else for (const auto color : colors) if (color) opened.insert(color->value);
    // A home operand already has a range covering all its uses, with
    // fixed registers, scratch units and calls excluded by the target.
    // Restrict that range to the loop. Reserve a color for the entire
    // loop, including the PHI inputs on the way in. No interference
    // graph or trial copy of the function is needed in this case.
    std::vector<DenseSet> occupied;
    // A constant had a register for a moment only, so its range says nothing
    // about the rest of the loop. Its own registers count unless nothing
    // else in the loop uses them.
    std::vector<DenseSet> fixed(loops.size());
    std::vector<std::map<unsigned, std::set<std::uint32_t>>> holders(loops.size());
    if (direct_) {
        occupied.resize(loops.size());
        for (unsigned l = 0; l < loops.size(); ++l) if (borders[l]) {
            const auto& loop = loops[l];
            auto& busy = occupied[l];
            busy = DenseSet(file_.units.size());
            const auto reserve = [&](std::uint32_t id) {
                if (const auto unit = machine::storage_register(function_, id)) {
                    const auto view = file_.view(unit->value, function_.virtual_registers[id].bits);
                    file_.insert_units(busy, view);
                    if (!formations.empty()) file_.each_unit(view, [&](unsigned u) { holders[l][u].insert(id); });
                }
            };
            if (!formations.empty()) {
                fixed[l] = DenseSet(file_.units.size());
                for (unsigned b = 0; b < count; ++b) if (loop.members[b]) for (const auto& op : function_.blocks[b].instructions) {
                    for (const auto* regs : {&op.defs, &op.uses, &op.clobbers}) for (auto r : *regs)
                        if (r.kind == RegisterKind::Physical) file_.insert_units(fixed[l], file_.view(r.id, r.mode.bits));
                    // Around calls the target may use what the callee keeps.
                    if (op.kind == InstructionKind::Call) {
                        const auto kept = instruction_preservation(file_, op);
                        for (unsigned u = 0; u < file_.units.size(); ++u)
                            if (!own_.preserved_bits[u] || kept.preserved_bits[u] < own_.preserved_bits[u]) fixed[l].insert(u);
                    }
                }
            }
            live.blocks[live.index(function_.blocks[loop.header].id)].in.each([&](std::size_t id) {
                if (std::ranges::none_of(sleeps, [&](const auto& s) {
                    return s.value == id && loops[s.loop].members[loop.header];
                })) reserve(static_cast<std::uint32_t>(id));
            });
            for (unsigned b = 0; b < count; ++b) if (loop.members[b])
                for (const auto& op : function_.blocks[b].instructions) {
                    for (auto r : op.defs) if (virtual_reg(r)) reserve(r.id);
                    for (auto r : op.uses) if (virtual_reg(r)) reserve(r.id);
                }
        }
    }

    // Only split an edge on which a transfer actually remains.
    std::optional<std::tuple<std::vector<machine::Block>, std::vector<machine::BlockId>, std::uint32_t>> before;
    const auto prepare = [&] {
        const auto enter = [&](unsigned l) {
            auto& border = *borders[l];
            const auto& front = function_.blocks[border.before];
            if (front.successors.size() == 1 || border.entry) return;
            const auto header = loops[l].header;
            const auto& preds = function_.blocks[header].predecessors;
            border.entry = split_edge(header,
                static_cast<std::size_t>(std::ranges::find(preds, front.id) - preds.begin()));
        };
        if (direct_) {
            for (const auto& loan : loans) if (loan.taken && !loan.local) enter(loan.loop);
            for (const auto& s : sleeps) if (s.used && runs[borders[s.loop]->before] < runs[*definition[s.value]])
                enter(s.loop);
        }
        for (const auto& s : sleeps) if (s.used) for (auto& exit : borders[s.loop]->exits) if (exit.slot && !exit.edge) {
            if (direct_ && !live.blocks[live.index(function_.blocks[exit.block].id)].in.contains(s.value)) continue;
            if (!direct_ && !before) before.emplace(function_.blocks, function_.layout, next_block_);
            exit.edge = split_edge(exit.block, *exit.slot);
        }
        for (const auto& s : sleeps) if (s.used) {
            const auto reg = Register::virtual_register({s.value}, function_.virtual_registers[s.value]);
            if (direct_) {
                const auto name = fresh(reg);
                waiting_.emplace(s.value, name);
                (void)home(name);
            } else (void)home(reg);
        }
    };
    if (!direct_) prepare();
    // What finds no register returns to memory with its transfers, which
    // need registers of their own: settle the rest around them.
    std::vector<machine::Block> settled;
    for (bool again = true; again;) {
        again = false;
        std::optional<AllocationProblem> problem;
        if (!direct_) {
            auto trial = function_;
            apply(trial);
            auto spilled = spilled_;
            for (const auto& loan : loans) if (loan.taken) {
                if (loan.local) spilled[loan.owner] = false;
                assigned[loan.value].reset();
            }
            problem = build_allocation_problem(trial, file_, policy_, spilled, unspillable_);
            settled = std::move(trial.blocks);
        }
        for (auto& loan : loans) if (loan.taken) {
            const auto id = loan.value;
            const auto color = colors[id];
            auto busy = direct_ ? occupied[loan.loop] : DenseSet{};
            if (direct_ && !loan.recipe.empty()) {
                const auto own = [&](std::uint32_t other) {
                    return std::ranges::any_of(loan.places, [&](const auto& place) { return place.value.id == other; });
                };
                for (const auto& [unit, ids] : holders[loan.loop]) if (std::ranges::all_of(ids, own)) busy.erase(unit);
                busy.unite(fixed[loan.loop]);
            }
            const bool found = color_reload(direct_ ? *direct_ : *problem, id, opened, direct_ ? &busy : nullptr,
                                            direct_ ? std::span<const Instruction>{} : loan.recipe);
            loan.color = colors[id];
            if (direct_) assigned[id] = color;
            if (!found) {
                loan.taken = false;
                again = !direct_;
            } else if (direct_) {
                const auto view = file_.view(loan.color->value, function_.virtual_registers[id].bits);
                for (unsigned l = 0; l < loops.size(); ++l) if (borders[l] &&
                    (loops[l].members[loops[loan.loop].header] || loops[loan.loop].members[loops[l].header])) {
                    file_.insert_units(occupied[l], view);
                    if (!formations.empty()) file_.each_unit(view, [&](unsigned u) { holders[l][u].insert(UINT32_MAX); });
                }
            }
        }
        // A sleeping value wakes up again for less than its register saves.
        for (auto& s : sleeps) if (s.used) {
            const auto view = file_.view(colors[s.value]->value, function_.virtual_registers[s.value].bits);
            const auto uses = [&](const Loan& loan) {
                return loan.taken && loops[s.loop].members[loops[loan.loop].header] &&
                    file_.overlaps(file_.view(loan.color->value, function_.virtual_registers[loan.value].bits), view);
            };
            std::uint64_t gain = 0;
            for (const auto& loan : loans) if (uses(loan)) gain += loan.gain;
            if (std::cmp_greater(gain, s.cost)) continue;
            s.used = false;
            again = !direct_;
            for (auto& loan : loans) if (uses(loan)) {
                loan.taken = false;
                if (!direct_) assigned[loan.value].reset();
            }
        }
        if (std::ranges::none_of(sleeps, &Sleep::used) && std::ranges::none_of(loans, &Loan::taken)) break;
    }
    // An inner loop may have what an outer one lacks. A register that no loan
    // could take makes room for the next offer.
    const auto refuse = [&](std::uint32_t value, unsigned l) {
        return refused_loans_.emplace(value, function_.blocks[loops[l].header].id.value).second;
    };
    std::vector<bool> retry(loops.size());
    for (const auto& s : sleeps) if (!s.used && more[s.loop] && refuse(s.value, s.loop)) retry[s.loop] = true;
    for (const auto& loan : loans) if (!loan.taken && !retry[loan.loop]) refuse(loan.owner, loan.loop);
    if (std::ranges::none_of(sleeps, &Sleep::used) && std::ranges::none_of(loans, &Loan::taken)) {
        if (before) std::tie(function_.blocks, function_.layout, next_block_) = std::move(*before);
        return true;
    }
    if (direct_) {
        prepare();
        for (auto& loan : loans) if (loan.taken) {
            if (!loan.local) {
                const auto name = fresh(Register::virtual_register({loan.value}, function_.virtual_registers[loan.value]));
                if (!loan.recipe.empty()) {
                    replace(loan.recipe[0], loan.recipe[0].defs[0], name, true);
                    models_.emplace(name.id, models_.contains(loan.value) ? models_.at(loan.value) : loan.value);
                }
                loan.value = name.id;
            }
            assigned[loan.value] = loan.color;
        }
        apply(function_);
        if (std::ranges::none_of(sleeps, &Sleep::used)) return true;
    } else function_.blocks = std::move(settled);
    for (const auto& loan : loans) if (loan.taken) {
        if (loan.local) spilled_[loan.owner] = false;
        for (const auto& step : loan.recipe) assigned[step.defs[0].id] = assigned[loan.value];
    }
    // Between two such loops nothing may read the value.
    const auto after = virtual_liveness(function_, policy_.is_phi);
    for (auto& block : function_.blocks) {
        std::vector<bool> dead(block.instructions.size());
        walk_liveness(block, after.blocks[after.index(block.id)], virtual_identity, policy_.is_phi,
            [&](std::size_t i, const LiveSet&, const LiveSet& out) {
                const auto& load = block.instructions[i];
                dead[i] = load.defs.size() == 1 && virtual_reg(load.defs.front()) &&
                    restores(load, load.defs.front()) && !out.contains(load.defs.front().id);
            });
        std::size_t index = 0;
        std::erase_if(block.instructions, [&](const auto&) { return dead[index++]; });
    }
    std::set<std::uint32_t> woken;
    for (const auto& s : sleeps) if (s.used && woken.insert(s.value).second) separate_definitions(s.value, after);
    return true;
}

void Allocator::add_phi_scratches() {
    std::vector<std::pair<machine::BlockId, Register>> requests;
    unsigned widest = 0;
    for (const auto& block : function_.blocks) {
        for (const auto& phi : block.instructions) {
            if (!is_phi(phi)) continue;
            // A register-only cycle can share an edge with a spilled PHI.
            widest = std::max(widest, static_cast<unsigned>(phi.defs.front().mode.bits));
            const bool memory = std::any_of(phi.defs.begin(), phi.defs.end(), [&](auto reg) { return spilled_[reg.id]; }) ||
                std::any_of(phi.uses.begin(), phi.uses.end(), [&](auto reg) { return virtual_reg(reg) && spilled_[reg.id]; });
            if (!memory) continue;
            for (auto use : phi.uses) if (virtual_reg(use) && spilled_[use.id]) (void)home(use);
            for (auto def : phi.defs) if (spilled_[def.id]) (void)home(def);
            for (auto predecessor : block.predecessors) {
                if (phi_scratch_blocks_.insert(predecessor.value).second) requests.emplace_back(predecessor, phi.defs.front());
            }
        }
    }
    for (const auto& [predecessor, model] : requests) {
        auto& from = function_.blocks[index_of(predecessor)];
        Instruction scratch;
        scratch.kind = InstructionKind::Scratch;
        scratch.location = from.location;
        scratch.defs = {fresh(model)};
        scratch.constraints.push_back({Constraint::Role::Def, 0, Constraint::Kind::Early, 0, {}});
        from.instructions.insert(from.instructions.end() - 1, std::move(scratch));
    }
    if (!phi_scratch_blocks_.empty() && std::none_of(function_.stack_slots.begin(), function_.stack_slots.end(),
        [](const auto& slot) { return slot.name == "$phi.cycle"; })) {
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function_.stack_slots.size())};
        slot.kind = machine::StackSlotKind::Spill;
        slot.name = "$phi.cycle";
        // PHI elimination moves overlapping registers one part at a time.
        if (file_.part_bits) widest = std::min<unsigned>(widest, file_.part_bits);
        slot.size = std::max(std::min(16U, function_.frame.stack_alignment), std::bit_ceil((widest + 7) / 8));
        slot.alignment = std::min(slot.size, 16U);
        function_.stack_slots.push_back(std::move(slot));
    }
}

// A value in a volatile register returns from its home behind each call.
// The first calls on each path store it there, or one store in front of
// them all, as outside a loop, where that runs clearly less often.
void RangeSplits::materialize_splits() {
    const auto& colors = function_.virtual_register_assignments;
    const auto saved = [&](const Instruction& call) { return saved_values(function_, call); };
    struct Save {
        std::uint32_t value{};
        std::uint64_t cost{};
        std::vector<std::uint32_t> calls;
        std::optional<std::uint32_t> definition, early;
    };
    std::map<std::uint32_t, Save> saves; // by home
    machine::for_each_instruction(function_, [&](const Instruction& i) {
        if (i.kind == InstructionKind::Call) for (auto value : saved(i)) {
            const auto slot = home(value);
            saves[slot.value].value = function_.stack_slots[slot.value].spill_for->value;
        }
    });
    if (saves.empty()) return;
    // Follows the homes that hold their values.
    const auto step = [&](const Instruction& i, DenseSet& valid) {
        for (auto def : i.defs)
            if (virtual_reg(def) && def.id < homes_.size() && homes_[def.id]) valid.erase(homes_[def.id]->value);
        if (i.kind == InstructionKind::Copy && i.spill_value && !i.operands.empty())
            if (const auto* slot = std::get_if<machine::StackSlotOperand>(&i.operands.front())) valid.insert(slot->slot.value);
        for (auto def : i.defs) if (virtual_reg(def) && arrivals_.contains(def.id)) valid.insert(home(def).value);
        if (i.kind == InstructionKind::Call) for (auto value : saved(i)) valid.insert(home(value).value);
    };
    const auto count = function_.blocks.size();
    DenseSet all(function_.stack_slots.size());
    for (const auto& [slot, save] : saves) all.insert(slot);
    auto in = available_homes(function_, function_.stack_slots.size(), all, step);
    std::vector<std::uint64_t> runs(count, 1);
    if (indexed_blocks(function_) && !policy_.fewer_saves) runs = frame_frequencies(function_, 65536).runs;
    for (std::uint32_t b = 0; b < count; ++b) {
        auto valid = in[b];
        for (const auto& i : function_.blocks[b].instructions) {
            for (auto def : i.defs) if (virtual_reg(def) && def.id < homes_.size() && homes_[def.id])
                if (const auto save = saves.find(homes_[def.id]->value); save != saves.end() && save->second.value == def.id)
                    save->second.definition = b;
            if (i.kind == InstructionKind::Call) for (auto value : saved(i))
                if (const auto slot = home(value).value; !valid.contains(slot)) {
                    saves.at(slot).cost += runs[b];
                    saves.at(slot).calls.push_back(b);
                }
            step(i, valid);
        }
    }
    std::vector<std::vector<Register>> early(count);
    if (indexed_blocks(function_)) {
        std::optional<Dominance> tree;
        for (auto& [slot, save] : saves) if (save.definition && (save.calls.size() > 1 || save.cost > runs[function_.entry.value])) {
            if (!tree) tree.emplace(count, function_.entry.value, [&](std::uint32_t b) -> const auto& { return function_.blocks[b].successors; },
                [&](std::uint32_t b) -> const auto& { return function_.blocks[b].predecessors; });
            std::optional<std::uint32_t> at = save.calls.front();
            for (auto b : save.calls) while (at && !tree->dominates(*at, b)) at = tree->immediate_dominator(*at);
            auto best = at;
            while (at && at != save.definition) {
                at = tree->immediate_dominator(*at);
                if (at && runs[*at] < runs[*best]) best = at;
            }
            if (!at || save.cost < 2 * runs[*best]) continue;
            save.early = best;
            if (best != save.definition) early[*best].push_back(Register::virtual_register({save.value}, function_.virtual_registers[save.value]));
        }
    }
    const auto transfer = [&](bool load, Register value, const Instruction& near) {
        return access(load, Register::physical_register(*colors[value.id], value.mode), value, near);
    };
    for (std::size_t b = 0; b < count; ++b) {
        auto& valid = in[b];
        std::vector<Instruction> code, formed;
        for (auto value : early[b]) formed.push_back(transfer(false, value, function_.blocks[b].instructions.front()));
        // Reloads that nothing has read yet.
        std::map<std::uint32_t, std::size_t> idle;
        std::vector<std::size_t> dead;
        for (auto& i : function_.blocks[b].instructions) {
            if (!is_phi(i)) {
                std::ranges::move(formed, std::back_inserter(code));
                formed.clear();
            }
            const auto near = i;
            // The next call can itself read a split value, in
            // particular as its indirect destination.
            std::erase_if(idle, [&](const auto& load) {
                return std::ranges::any_of(near.uses, [&](Register use) {
                    const auto unit = virtual_reg(use) ? colors[use.id] : std::optional{machine::PhysicalRegisterId{use.id}};
                    const auto& mode = function_.virtual_registers[load.first];
                    return unit && file_.overlaps(file_.view(unit->value, use.mode.bits), file_.view(colors[load.first]->value, mode.bits));
                });
            });
            std::vector<Register> values;
            if (i.kind == InstructionKind::Call) values = saved(i);
            for (auto value : values) {
                const auto slot = home(value).value;
                if (const auto load = idle.find(value.id); load != idle.end()) dead.push_back(load->second);
                else if (!valid.contains(slot) && !saves.at(slot).early) code.push_back(transfer(false, value, near));
            }
            step(near, valid);
            code.push_back(std::move(i));
            for (auto def : near.defs) if (virtual_reg(def) && def.id < homes_.size() && homes_[def.id])
                if (const auto save = saves.find(homes_[def.id]->value); save != saves.end() && save->second.early == b && save->second.value == def.id)
                    (is_phi(near) ? formed : code).push_back(transfer(false, def, near));
            for (auto value : values) {
                idle[value.id] = code.size();
                code.push_back(transfer(true, value, near));
            }
        }
        std::ranges::sort(dead, std::greater{});
        for (auto at : dead) code.erase(code.begin() + static_cast<std::ptrdiff_t>(at));
        function_.blocks[b].instructions = std::move(code);
    }
}

void Allocator::color_homes() {
    const auto home_slot = [&](Register reg) -> std::optional<std::size_t> {
        if (!virtual_reg(reg) || function_.virtual_register_assignments[reg.id] ||
            reg.id >= homes_.size() || !homes_[reg.id]) return std::nullopt;
        return homes_[reg.id]->value;
    };
    std::vector<bool> used(function_.stack_slots.size());
    const auto spills = [&](const Instruction& instruction, auto visit) {
        for (const auto& operand : instruction.operands) {
            const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
            if (stack && function_.stack_slots[stack->slot.value].kind == machine::StackSlotKind::Spill)
                visit(stack->slot.value);
        }
    };
    for (const auto& block : function_.blocks) for (const auto& instruction : block.instructions) {
        if (is_phi(instruction)) {
            for (auto def : instruction.defs) if (auto slot = home_slot(def)) used[*slot] = true;
            for (std::size_t i = 1; i < instruction.operands.size(); i += 2)
                if (auto slot = home_slot(std::get<machine::RegisterOperand>(instruction.operands[i]).value))
                    used[*slot] = true;
        } else spills(instruction, [&](auto slot) { used[slot] = true; });
    }
    for (auto& slot : function_.stack_slots) {
        if (slot.kind == machine::StackSlotKind::Spill && slot.name != "$phi.cycle") slot.elided = !used[slot.id.value];
    }
    color_homes_from(function_, function_, used, policy_.is_phi, false, home_slot,
        [&](const Instruction& instruction, auto& defs, auto& uses) {
            spills(instruction, [&](auto slot) {
                if (instruction.may_load) uses.push_back(slot);
                if (instruction.may_store) defs.push_back(slot);
            });
        });
    for (const auto id : arguments_)
        if (id < homes_.size() && homes_[id]) function_.stack_slots[homes_[id]->value].frame_color.reset();
}

void Allocator::find_arguments() {
    const auto entry = std::ranges::find(function_.blocks, function_.entry, &machine::Block::id);
    if (entry == function_.blocks.end()) return;
    std::vector<unsigned> reads(function_.virtual_registers.size());
    machine::for_each_instruction(function_, [&](const Instruction& instruction) {
        for (const auto use : instruction.uses) if (virtual_reg(use)) ++reads[use.id];
    });
    // A word of a wider argument is a copy of the incoming register.
    const auto received = [&](Register reg) {
        return !virtual_reg(reg) || (reads[reg.id] == 1 && std::ranges::find(arguments_, reg.id) != arguments_.end());
    };
    for (const auto& instruction : entry->instructions) {
        if (instruction.kind == InstructionKind::Call) break;
        if (instruction.defs.size() != 1 || !virtual_reg(instruction.defs.front())) continue;
        const bool incoming = instruction.kind == InstructionKind::Copy
            ? instruction.uses.size() == 1 && received(instruction.uses.front())
            : instruction.may_load && std::ranges::any_of(instruction.operands, [&](const auto& operand) {
                  const auto* slot = std::get_if<machine::StackSlotOperand>(&operand);
                  return slot && function_.stack_slots[slot->slot.value].kind == machine::StackSlotKind::IncomingArgument;
              });
        if (incoming) arguments_.push_back(instruction.defs.front().id);
    }
}

// A value that one load brings from its argument slot has a home there.
void Allocator::find_arrivals() {
    std::vector<unsigned> definitions(function_.virtual_registers.size());
    machine::for_each_instruction(function_, [&](const Instruction& i) {
        for (const auto def : i.defs) if (virtual_reg(def)) ++definitions[def.id];
    });
    machine::for_each_instruction(function_, [&](const Instruction& i) {
        if (!i.may_load || i.defs.size() != 1 || !i.uses.empty() || i.operands.size() != 1 || !virtual_reg(i.defs[0])) return;
        const auto* from = std::get_if<machine::StackSlotOperand>(&i.operands[0]);
        if (!from || from->offset) return;
        const auto value = i.defs[0];
        auto& slot = function_.stack_slots[from->slot.value];
        if (!slot.arrives || slot.spill_for || definitions[value.id] != 1 || value.mode != from->mode ||
            value.mode != function_.virtual_registers[value.id] || value.mode.bits != slot.size * 8) return;
        slot.spill_for = machine::VirtualRegisterId{value.id};
        arrivals_.emplace(value.id, slot.id);
    });
}

void Allocator::finish() {
    auto kept = own_;
    for (std::size_t unit = 0; unit < file_.units.size(); ++unit) kept.preserved_bits[unit] = file_.units[unit].bits;
    const auto physical = [&](Register reg) -> std::optional<std::uint32_t> {
        if (!virtual_reg(reg)) return reg.id;
        if (function_.virtual_register_assignments[reg.id]) return function_.virtual_register_assignments[reg.id]->value;
        return std::nullopt;
    };
    const auto paths = machine::save_paths(function_);
    for (const auto& block : function_.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& instruction : block.instructions) {
            if (instruction.kind == InstructionKind::Call) {
                const auto call = instruction_preservation(file_, instruction);
                for (std::size_t unit = 0; unit < kept.preserved_bits.size(); ++unit) {
                    kept.preserved_bits[unit] = std::min(kept.preserved_bits[unit], call.preserved_bits[unit]);
                }
                continue;
            }
            const bool noop = instruction.kind == InstructionKind::Copy && instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
                physical(instruction.defs.front()) == physical(instruction.uses.front());
            if (noop) continue;
            for (const auto* registers : {&instruction.defs, &instruction.clobbers}) for (auto reg : *registers) {
                if (auto unit = physical(reg); unit && *unit < file_.units.size()) {
                    file_.each_unit(file_.view(*unit, reg.mode.bits), [&](unsigned id) { kept.preserved_bits[id] = 0; });
                }
            }
        }
    }
    function_.callee_saved_registers.clear();
    const auto saves = own_.required_saves(kept);
    for (std::size_t unit = 0; unit < file_.units.size(); ++unit) {
        const auto bits = own_.preserved_bits[unit];
        if (saves.contains(unit)) {
            add_callee_save(function_, Register::physical_register({static_cast<std::uint32_t>(unit)}, {bits}));
            kept.preserved_bits[unit] = bits;
        }
    }
    color_homes();
}

// In a flat loop, spending a register on a short update often
// coalesces the return copy. Reprice paths when mutually exclusive
// arms or an inner loop compete with that update. Two natural loop
// headers in one strongly connected component imply nesting.
static bool competing_paths(const machine::Function& function) {
    const auto& blocks = function.blocks;
    if (std::ranges::any_of(blocks, multiway_dispatch)) return true;
    const auto successors = [&](std::uint32_t b) -> const auto& { return blocks[b].successors; };
    const Dominance tree(blocks.size(), function.entry.value, successors,
        [&](std::uint32_t b) -> const auto& { return blocks[b].predecessors; });
    const auto components = strongly_connected_components(blocks.size(), successors);
    std::vector<bool> seen(blocks.size());
    for (const auto& block : blocks) {
        const auto b = block.id.value;
        if (!tree.reachable(b) || std::ranges::none_of(block.predecessors, [&](auto pred) {
                return tree.reachable(pred.value) && tree.dominates(b, pred.value);
            })) continue;
        if (seen[components[b]]) return true;
        seen[components[b]] = true;
    }
    return false;
}

AllocationResult Allocator::run() {
    if (!split_critical_edges()) { result_.valid = false; return result_; }
    find_arrivals();
    const auto initial = function_.virtual_registers.size();
    spilled_.assign(initial, false); unspillable_.assign(initial, false);
    std::unordered_set<std::uint32_t> phi_inputs;
    for (const auto& block : function_.blocks) for (const auto& instruction : block.instructions) {
        if (instruction.kind == InstructionKind::ImplicitDef)
            unspillable_[instruction.defs.front().id] = true;
        if (is_phi(instruction)) for (auto use : instruction.uses) if (virtual_reg(use)) phi_inputs.insert(use.id);
    }
    if (policy_.is_rematerializable) machine::for_each_instruction(function_, [&](const Instruction& instruction) {
        if (std::ranges::none_of(instruction.uses, virtual_reg) && repeatable(instruction) &&
            !phi_inputs.contains(instruction.defs[0].id))
            recipes_.emplace(instruction.defs[0].id, std::vector{instruction});
    });
    if (policy_.is_rematerializable && policy_.address_recipes != AddressRecipes::None) {
        std::vector<std::vector<Instruction>> pairs;
        machine::for_each_instruction(function_, [&](const Instruction& instruction) {
            if (instruction.uses.size() != 1 || !virtual_reg(instruction.uses[0]) || !repeatable(instruction) ||
                phi_inputs.contains(instruction.defs[0].id)) return;
            const auto input = recipes_.find(instruction.uses[0].id);
            if (input != recipes_.end()) pairs.push_back({input->second.front(), instruction});
        });
        for (auto& pair : pairs) recipes_.emplace(pair.back().defs[0].id, std::move(pair));
    }
    // How often recipes are formed and read, from the static estimate: the
    // weights of the allocation know loops but no cold paths in them.
    std::unordered_map<std::uint32_t, std::pair<std::uint64_t, std::uint64_t>> recipe_runs;
    const auto runs = [&](std::uint32_t id) {
        if (recipe_runs.empty()) {
            const auto frequencies = estimated_block_frequencies(function_, 65536);
            const auto priced = [&](Register reg) {
                const auto recipe = virtual_reg(reg) ? recipes_.find(reg.id) : recipes_.end();
                return recipe != recipes_.end() && (recipe->second.size() > 1 || policy_.recipe_instructions);
            };
            for (const auto& block : function_.blocks) for (const auto& instruction : block.instructions) {
                for (const auto def : instruction.defs) if (priced(def)) recipe_runs[def.id].first += frequencies[block.id.value];
                for (const auto use : instruction.uses) if (priced(use)) recipe_runs[use.id].second += frequencies[block.id.value];
            }
        }
        return recipe_runs[id];
    };
    // One more instruction at each read, three fewer where the value is formed.
    const auto keep_pair = [&](std::uint32_t id, std::size_t reads) {
        if (policy_.address_recipes == AddressRecipes::Fewer) return reads <= 3;
        if (policy_.address_recipes == AddressRecipes::Always) return true;
        const auto [formed, read] = runs(id);
        return read <= 3 * formed;
    };
    // A single selected instruction may expand into several words.
    // Repeating it at each read saves its formation and a store but
    // replaces each reload with the entire expansion.
    const auto keep_recipe = [&](std::uint32_t id, std::size_t reads, const auto& recipe) {
        if (recipe.size() > 1) return keep_pair(id, reads);
        if (!policy_.recipe_instructions) return true;
        const auto words = policy_.recipe_instructions(recipe.front());
        if (words <= 1) return true;
        const auto [formed, read] = runs(id);
        return read * (words - 1) <= formed * (words + 1);
    };
    if (!policy_.enabled) {
        find_arguments();
        for (std::size_t i = 0; i < initial; ++i) spilled_[i] = !unspillable_[i];
        rewrite_spills(spilled_);
    } else if (!arrivals_.empty()) {
        // An argument that nothing reads stays where the caller left it.
        std::vector<bool> read(initial);
        machine::for_each_instruction(function_, [&](const Instruction& i) {
            for (const auto use : i.uses) if (virtual_reg(use)) read[use.id] = true;
        });
        for (const auto& [id, slot] : arrivals_) if (!read[id]) spilled_[id] = true;
        rewrite_spills(spilled_);
    }
    // A call on a cold arm should pay for its own split, not a spill
    // in the header. The CFG stays fixed during spill rewriting.
    std::vector<std::uint64_t> frequencies;
    bool schedule_reloads = false;
    bool reuse_locals = policy_.priority == AllocationPriority::Weight && policy_.copy_move_bytes;
    if (policy_.price_loop_spills && indexed_blocks(function_)) {
        bool cycle = false, calls = false;
        for (const auto& block : function_.blocks) {
            for (auto to : block.successors) cycle |= to.value <= block.id.value;
            for (const auto& op : block.instructions) calls |= op.kind == InstructionKind::Call;
        }
        // A leaf has no split around a call to make its spilled
        // operands eligible for reuse. Try keeping them locally too.
        reuse_locals = cycle || !calls;
        schedule_reloads = policy_.schedule_reloads && !calls;
        if (cycle && calls && competing_paths(function_))
            frequencies = estimated_block_frequencies(function_, 65536);
    }
    for (std::size_t round = 0; round <= initial + 1; ++round) {
        auto problem = build_allocation_problem(function_, file_, policy_, spilled_, unspillable_, frequencies);
        for (const auto& [id, recipe] : recipes_)
            problem.values[id].formation = policy_.recipe_instructions && recipe.size() == 1
                ? policy_.recipe_instructions(recipe.front()) : 2U;
        // Split cheap ranges before committing any neighbors to memory.
        // Rebuild interference with the short ranges at the reads.
        if (!round && policy_.enabled && policy_.rematerialize_across_calls) {
            bool changed = false;
            for (const auto& [id, recipe] : recipes_) {
                const auto& value = problem.values[id];
                if (value.calls.empty() || !policy_.rematerialize_across_calls(recipe.back(),
                    {value.uses, value.calls.size(), value.use_weight, value.hottest_use, value.call_weight})) continue;
                // At speed two instructions move only to reads that run no more often.
                if (recipe.size() > 1 && policy_.address_recipes != AddressRecipes::Fewer) {
                    const auto [formed, read] = runs(id);
                    if (read > formed) continue;
                }
                spilled_[id] = changed = true;
            }
            if (changed) {
                rewrite_spills(spilled_);
                continue;
            }
        }
        const auto uncolored = color_registers(function_, file_, own_, policy_, problem);
        if (!uncolored) {
            if (!reusable_spills_.empty()) {
                keep_region_reloads(ReloadScope::Block, problem);
                keep_region_reloads(ReloadScope::Paths, problem);
            }
            if (!homes_.empty() && !function_.calls_returns_twice) {
                if (policy_.split_reload_regions)
                    keep_region_reloads(ReloadScope::Parts, problem);
                else if (policy_.reload_trials && !frequencies.empty())
                    keep_region_reloads(ReloadScope::Assigned, problem);
            }
            if (policy_.price_loop_spills && !homes_.empty() && !function_.calls_returns_twice &&
                function_.labels.empty() && indexed_blocks(function_))
                hoist_reloads(problem);
            problem = {};
            split_loops();
            if (schedule_reloads && !homes_.empty()) advance_reloads();
            materialize_splits();
            finish();
            return result_;
        }
        std::vector<bool> newly_spilled(spilled_.size());
        bool progress = false;
        for (std::size_t id = 0; id < problem.values.size(); ++id) {
            const auto& value = problem.values[id];
            if (!value.active || value.candidates.empty() || function_.virtual_register_assignments[id]) continue;
            if (unspillable_[id]) {
                diagnostics_.error(function_.location, "register constraints leave too few registers for an instruction");
                result_.valid = false; return result_;
            }
            if (const auto recipe = recipes_.find(static_cast<std::uint32_t>(id));
                recipe != recipes_.end() && !keep_recipe(recipe->first, value.uses, recipe->second))
                recipes_.erase(recipe);
            if (policy_.keep_region_reloads && (!value.calls.empty() || (reuse_locals && value.uses > 1)))
                reusable_spills_.insert(static_cast<std::uint32_t>(id));
            spilled_[id] = newly_spilled[id] = true;
            progress = true;
        }
        if (!progress) break;
        problem = {};
        rewrite_spills(newly_spilled);
    }
    diagnostics_.error(function_.location, "register allocation did not converge");
    result_.valid = false;
    return result_;
}
} // namespace

void lend_home_registers(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
    const AllocationPolicy& policy, const AllocationProblem& colored, HomeLoanCosts costs) {
    RangeSplits(function, file, own, policy).split_homes(colored, costs);
}

AllocationResult allocate_registers(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, Diagnostics& diagnostics) {
    if (policy.read_bound_registers) read_bound_registers(function, file, policy.is_phi);
    return Allocator(function, file, own, policy, diagnostics).run();
}

// Adjacent parts of a wide register that move one after the other move at once.
// Reading a register whose parts were written separately can stall.
static void join_part_copies(const RegisterFile& file, std::vector<Instruction>& code) {
    const auto pair = [&](Register& low, Register high) {
        const auto count = static_cast<std::uint16_t>(low.mode.bits / file.part_bits);
        if (low.mode != high.mode || high.id != low.id + count) return false;
        low.mode.bits *= 2;
        const RegisterCandidate whole{static_cast<std::uint16_t>(low.id), static_cast<std::uint16_t>(2 * count)};
        return std::ranges::any_of(file.classes, [&](const auto& cls) {
            return std::ranges::find(cls.order, whole) != cls.order.end();
        });
    };
    const auto join = [&](Instruction low, const Instruction& high) -> std::optional<Instruction> {
        if (low.defs.size() != high.defs.size() || low.uses.size() != high.uses.size() ||
            low.operands.size() != high.operands.size() ||
            (!low.defs.empty() && !pair(low.defs[0], high.defs[0])) ||
            (!low.uses.empty() && !pair(low.uses[0], high.uses[0]))) return std::nullopt;
        if (low.operands.empty()) return low;
        auto& home = std::get<machine::StackSlotOperand>(low.operands[0]);
        const auto& next = std::get<machine::StackSlotOperand>(high.operands[0]);
        if (home.slot != next.slot || next.offset != home.offset + home.mode.bits / 8 || home.mode.bits >= 64) return std::nullopt;
        home.mode.bits *= 2;
        return low;
    };
    for (std::size_t i = 0; i + 1 < code.size();) {
        auto whole = join(code[i], code[i + 1]);
        if (!whole) whole = join(code[i + 1], code[i]);
        if (!whole) {
            ++i;
            continue;
        }
        code[i] = std::move(*whole);
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        if (i) --i;
    }
}

bool materialize_phi_copies(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const InstructionPredicate& is_phi, const RegisterSwap& swap,
    Diagnostics& diagnostics) {
    const auto same_location = [&](const CopyLocation& a, const CopyLocation& b) {
        if (a.index() != b.index()) return false;
        if (const auto* reg = std::get_if<Register>(&a)) return reg->id == std::get<Register>(b).id;
        const auto& left = std::get<machine::StackSlotOperand>(a);
        const auto& right = std::get<machine::StackSlotOperand>(b);
        return *function.stack_slots[left.slot.value].frame_offset + left.offset ==
               *function.stack_slots[right.slot.value].frame_offset + right.offset;
    };
    std::vector<std::optional<machine::StackSlotId>> homes(function.virtual_registers.size());
    std::unordered_map<std::uint32_t, std::size_t> blocks;
    for (const auto& slot : function.stack_slots) if (slot.spill_for) homes[slot.spill_for->value] = slot.id;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) blocks.emplace(function.blocks[b].id.value, b);
    const auto holds = [](const RegisterClass& cls, Register reg) {
        return std::ranges::any_of(cls.order, [&](RegisterCandidate candidate) { return candidate.first == reg.id; });
    };
    // A register that block `from`'s copies `edge` may use as a temporary:
    // outside the values live after it and the copies' locations, and one
    // the function may write, preferring the class of `like`.
    std::optional<MachineLiveness> units;
    const auto free_register = [&](std::size_t from, const std::vector<ParallelMove>& edge,
                                   Register like, std::optional<Register> scratch) -> std::optional<Register> {
        if (!units) units = unit_liveness(function, file.units.size(), is_phi, true);
        DenseSet busy(file.units.size());
        units->blocks[from].out.each([&](std::size_t unit) { busy.insert(unit); });
        // Unit liveness records the start of each live assignment. Keep
        // the other parts of a possible wide assignment busy too.
        if (file.part_bits) for (const auto& cls : file.classes) for (auto color : cls.order)
            if (busy.contains(color.first)) file.insert_units(busy, color);
        for (const auto& move : edge) {
            for (const auto* place : {&move.to, &move.from}) {
                if (const auto* reg = std::get_if<Register>(place)) busy.insert(reg->id);
            }
        }
        if (scratch) {
            busy.insert(scratch->id);
            if (file.home_address) busy.insert(*file.home_address);
        }
        DenseSet saved(file.units.size());
        for (const auto unit : function.callee_saved_registers) saved.insert(unit.value);
        std::vector<const RegisterClass*> classes;
        for (const auto& cls : file.classes) {
            if (holds(cls, like)) classes.insert(classes.begin(), &cls);
            else if (file.copies_between_classes) classes.push_back(&cls);
        }
        for (const auto* cls : classes) for (const auto candidate : cls->order) {
            if (candidate.count != 1 || busy.contains(candidate.first) || !file.available(candidate) ||
                file.units[candidate.first].bits < like.mode.bits ||
                (own.preserved_bits[candidate.first] && !saved.contains(candidate.first))) continue;
            return Register::physical_register({candidate.first}, like.mode);
        }
        return std::nullopt;
    };
    const auto location = [&](Register reg) -> CopyLocation {
        if (!virtual_reg(reg)) return reg;
        if (auto color = function.virtual_register_assignments[reg.id]) return Register::physical_register(*color, reg.mode);
        return machine::StackSlotOperand{*homes[reg.id], 0, reg.mode};
    };
    for (auto& block : function.blocks) {
        if (std::none_of(block.instructions.begin(), block.instructions.end(), is_phi)) continue;
        for (auto predecessor : block.predecessors) {
            auto& from = function.blocks[blocks.at(predecessor.value)];
            std::vector<ParallelMove> moves;
            for (const auto& phi : block.instructions) {
                if (!is_phi(phi)) continue;
                for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
                    if (std::get<machine::BlockOperand>(phi.operands[i]).target == predecessor) {
                        auto to = location(phi.defs.front());
                        auto source = location(std::get<machine::RegisterOperand>(phi.operands[i + 1]).value);
                        // A single and one half of a double may exchange
                        // places. Resolve their parallel copy in units.
                        const auto bits = phi.defs.front().mode.bits;
                        if (!file.part_bits || bits <= file.part_bits) moves.push_back({to, source});
                        else {
                            const auto part = [&](CopyLocation loc, unsigned lane) {
                                if (auto* reg = std::get_if<Register>(&loc)) reg->id += lane;
                                else std::get<machine::StackSlotOperand>(loc).offset += lane * (file.part_bits / 8U);
                                std::visit([&](auto& value) { value.mode = {file.part_bits}; }, loc);
                                return loc;
                            };
                            for (unsigned n = 0; n < bits / file.part_bits; ++n)
                                moves.push_back({part(to, n), part(source, n)});
                        }
                    }
                }
            }
            const auto parallel = moves;
            std::erase_if(moves, [&](const auto& move) { return same_location(move.to, move.from); });
            std::optional<Register> scratch;
            for (const auto& instruction : from.instructions) {
                if (instruction.kind == InstructionKind::Scratch) scratch = std::get<Register>(location(instruction.defs.front()));
            }
            const auto temporary = std::find_if(function.stack_slots.begin(), function.stack_slots.end(),
                [](const auto& slot) { return slot.name == "$phi.cycle"; });
            std::vector<Instruction> code;
            std::vector<ParallelSwap> swaps;
            std::vector<CopyLocation> temporaries;
            const auto& near = from.instructions.back();
            const auto append = [&](const CopyLocation& to, const CopyLocation& source) {
                Instruction copy;
                copy.kind = InstructionKind::Copy;
                copy.location = near.location;
                copy.inline_site = near.inline_site;
                if (const auto* reg = std::get_if<Register>(&to)) copy.defs.push_back(*reg);
                else { copy.operands.emplace_back(std::get<machine::StackSlotOperand>(to)); copy.may_store = true; copy.has_side_effects = true; }
                if (const auto* reg = std::get_if<Register>(&source)) copy.uses.push_back(*reg);
                else { copy.operands.emplace_back(std::get<machine::StackSlotOperand>(source)); copy.may_load = true; }
                code.push_back(std::move(copy));
            };
            const auto transfer = [&](const CopyLocation& to, const CopyLocation& source) {
                if (std::holds_alternative<machine::StackSlotOperand>(to) &&
                    std::holds_alternative<machine::StackSlotOperand>(source)) {
                    // An edge shares one scratch across all its PHIs. A
                    // vector can be wider than the scalar register chosen
                    // for the first spill. Copy it in register-sized parts.
                    auto work = *scratch;
                    auto src = std::get<machine::StackSlotOperand>(source);
                    auto dst = std::get<machine::StackSlotOperand>(to);
                    const auto width = file.units[work.id].bits;
                    while (src.mode.bits > width && dst.mode.bits > width) {
                        work.mode = {width};
                        append(work, machine::StackSlotOperand{src.slot, src.offset, work.mode});
                        append(machine::StackSlotOperand{dst.slot, dst.offset, work.mode}, work);
                        src.mode.bits -= width;
                        dst.mode.bits -= width;
                        src.offset += width / 8U;
                        dst.offset += width / 8U;
                    }
                    work.mode = src.mode;
                    append(work, src);
                    work.mode = dst.mode;
                    append(dst, work);
                } else append(to, source);
            };
            while (!moves.empty()) {
                auto ready = std::find_if(moves.begin(), moves.end(), [&](const auto& move) {
                    return std::none_of(moves.begin(), moves.end(), [&](const auto& other) {
                        return &move != &other && same_location(move.to, other.from);
                    });
                });
                if (ready != moves.end()) {
                    transfer(ready->to, ready->from);
                    moves.erase(ready);
                    continue;
                }
                // Only disjoint cycles are left. The scratch can hold the value
                // that a cycle overwrites first, unless another of its moves
                // goes through it.
                auto first = moves.begin();
                bool scratch_free = scratch && std::ranges::none_of(moves, [&](const auto& move) {
                    return same_location(move.to, *scratch) || same_location(move.from, *scratch);
                });
                if (scratch_free) {
                    const auto writer = [&](const CopyLocation& place) {
                        return std::ranges::find_if(moves, [&](const auto& move) { return same_location(move.to, place); });
                    };
                    const auto direct = [&](const CopyLocation& place) {
                        const auto* reg = std::get_if<Register>(&place);
                        return reg && !file.copy_only.contains(reg->id);
                    };
                    const auto memory = [](const CopyLocation& place) { return std::holds_alternative<machine::StackSlotOperand>(place); };
                    std::vector<decltype(first)> through;
                    auto move = first;
                    do {
                        if ((memory(move->to) && !direct(move->from)) || (memory(move->from) && !direct(move->to))) through.push_back(move);
                        move = writer(move->from);
                    } while (move != first);
                    if (through.size() == 1) first = writer(through.front()->from);
                    scratch_free = through.size() < 2;
                }
                auto saved = first->to;
                machine::IntegerMode mode{};
                for (const auto& move : moves) {
                    if (!same_location(move.from, saved)) continue;
                    const auto reader = std::visit([](const auto& place) { return place.mode; }, move.from);
                    if (reader.bits > mode.bits) mode = reader;
                }
                std::visit([&](auto& place) { place.mode = mode; }, saved);
                std::optional<CopyLocation> temp;
                const auto* held = std::get_if<Register>(&saved);
                if (scratch_free && file.units[scratch->id].bits >= mode.bits && (file.copies_between_classes || !held ||
                    std::ranges::any_of(file.classes, [&](const auto& cls) { return holds(cls, *scratch) && holds(cls, *held); })))
                    temp = Register::physical_register({scratch->id}, mode);
                else if (auto reg = free_register(blocks.at(predecessor.value), parallel,
                             held ? *held : Register::physical_register({scratch->id}, mode), scratch)) temp = *reg;
                // Use independent copies through a free register when possible.
                // Without one the target can still exchange a pair in place.
                std::vector<Instruction> instructions;
                if (!scratch && !temp && swap) {
                    instructions = swap(std::get<Register>(first->to), std::get<Register>(first->from), near);
                }
                if (!instructions.empty()) {
                    const auto a = std::get<Register>(first->to), b = std::get<Register>(first->from);
                    auto left_reg = a, right_reg = b;
                    left_reg.mode = right_reg.mode = instructions.front().defs.front().mode;
                    swaps.push_back({code.size(), instructions.size(), left_reg, right_reg, instructions.front().opcode});
                    code.insert(code.end(), std::make_move_iterator(instructions.begin()), std::make_move_iterator(instructions.end()));
                    const auto left = first->to, right = first->from;
                    moves.erase(first);
                    for (auto& move : moves) {
                        const auto read_mode = std::visit([](const auto& place) { return place.mode; }, move.from);
                        if (same_location(move.from, left)) move.from = right;
                        else if (same_location(move.from, right)) move.from = left;
                        std::visit([&](auto& place) { place.mode = read_mode; }, move.from);
                    }
                    std::erase_if(moves, [&](const auto& move) { return same_location(move.to, move.from); });
                } else {
                    if (!temp && temporary != function.stack_slots.end()) {
                        temp = machine::StackSlotOperand{temporary->id, 0, mode};
                    }
                    if (!temp) {
                        diagnostics.error(near.location, "a parallel copy cycle has no free register");
                        return false;
                    }
                    auto prior = std::ranges::find_if(temporaries, [&](const auto& place) {
                        return same_location(place, *temp);
                    });
                    if (prior == temporaries.end()) temporaries.push_back(*temp);
                    else std::visit([&](auto& place) {
                        place.mode.bits = std::max(place.mode.bits, mode.bits);
                    }, *prior);
                    transfer(*temp, saved);
                    for (auto& move : moves) if (same_location(move.from, saved)) {
                        auto read = *temp;
                        const auto read_mode = std::visit([](const auto& place) { return place.mode; }, move.from);
                        std::visit([&](auto& place) { place.mode = read_mode; }, read);
                        move.from = read;
                    }
                }
            }
            if (scratch && std::ranges::none_of(temporaries, [&](const auto& place) { return same_location(place, *scratch); }))
                temporaries.push_back(*scratch);
            ParallelCopyStorage storage;
            if (file.part_bits) {
                storage.unit_bytes = [&](Register) { return file.part_bits / 8U; };
                if (swaps.empty()) join_part_copies(file, code);
            }
            if (!verify_parallel_copies(function, parallel, code, swaps, diagnostics, temporaries, storage)) return false;
            // The code of the next block can follow without a branch later.
            for (auto& copy : code) copy.take_debug_place(near);
            std::erase_if(from.instructions, [](const auto& instruction) { return instruction.kind == InstructionKind::Scratch; });
            from.instructions.insert(from.instructions.end() - 1, std::make_move_iterator(code.begin()), std::make_move_iterator(code.end()));
        }
        std::erase_if(block.instructions, is_phi);
    }
    return true;
}

void physicalize_registers(machine::Function& function) {
    const auto physical = [&](Register& reg) {
        if (virtual_reg(reg)) {
            reg.kind = RegisterKind::Physical;
            reg.id = function.virtual_register_assignments[reg.id]->value;
        }
    };
    for (auto& block : function.blocks) for (auto& instruction : block.instructions) {
        for (auto* registers : {&instruction.defs, &instruction.uses, &instruction.clobbers}) for (auto& reg : *registers) physical(reg);
        for (auto& operand : instruction.operands) if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) physical(reg->value);
        instruction.live_across_call.clear();
    }
}

} // namespace cross::native
