// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_file.hpp"

namespace cross::native {

void DenseSet::unite(const DenseSet& other) {
    for (std::size_t i = 0; i < words_.size(); ++i) words_[i] |= other.words_[i];
}
void DenseSet::subtract(const DenseSet& other) {
    for (std::size_t i = 0; i < words_.size(); ++i) words_[i] &= ~other.words_[i];
}
void DenseSet::intersect(const DenseSet& other) {
    for (std::size_t i = 0; i < words_.size(); ++i) words_[i] &= other.words_[i];
}
bool DenseSet::intersects(const DenseSet& other) const {
    for (std::size_t i = 0; i < words_.size(); ++i) {
        if (words_[i] & other.words_[i]) return true;
    }
    return false;
}
std::size_t DenseSet::count() const {
    std::size_t result = 0;
    for (auto word : words_) result += static_cast<std::size_t>(std::popcount(word));
    return result;
}

MachineLiveness compute_liveness(const machine::Function& function, std::size_t identities,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi, bool include_call_inputs,
    bool debug_copies, machine::TargetOpcodeId debug_anchor, const RegisterFile* parts) {
    MachineLiveness result;
    result.size = identities;
    result.blocks.reserve(function.blocks.size());
    result.block_indices.reserve(function.blocks.size());
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        result.block_indices.emplace(function.blocks[b].id.value, b);
        result.blocks.emplace_back();
        auto& live = result.blocks.back();
        live.call_inputs = include_call_inputs;
        // Spill rewriting interleaves new temporaries with the original
        // definitions. Avoid inserting each into the middle of a long list.
        const auto& instructions = function.blocks[b].instructions;
        const bool dense = instructions.size() > 256 && identities / 64 <= instructions.size();
        DenseSet defined(dense ? identities : 0);
        const auto each = [&](machine::Register reg, auto visit) {
            if (auto id = identity(reg)) {
                if (parts) parts->each_unit(parts->view(reg.id, reg.mode.bits), visit);
                else visit(*id);
            }
        };
        for (const auto& instruction : instructions) {
            // Anchors describe when a debug location ends. They have
            // no physical writes, even if they carry a definition.
            if (!debug_anchor.empty() && instruction.opcode == debug_anchor) continue;
            const auto read = [&](machine::Register use) {
                each(use, [&](std::size_t id) {
                    if (!(dense ? defined.contains(id) : live.defs.contains(id))) live.uses.insert(id);
                });
            };
            if (!is_phi(instruction)) for (auto use : instruction.uses) read(use);
            if (include_call_inputs) for (auto use : instruction.live_across_call) read(use);
            for (const auto* writes : {&instruction.defs, &instruction.clobbers}) {
                for (auto def : *writes) {
                    each(def, [&](std::size_t id) {
                        if (dense) defined.insert(id);
                        else live.defs.insert(id);
                    });
                }
            }
        }
        if (dense) defined.each([&](std::size_t id) { live.defs.insert(id); });
    }
    solve_liveness(result, function, identity, is_phi, debug_copies);
    return result;
}

void solve_liveness(MachineLiveness& result, const machine::Function& function,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi, bool debug_copies) {
    std::vector<LiveSet> edge_uses(function.blocks.size());
    for (const auto& block : function.blocks) for (const auto& phi : block.instructions) {
        if (!is_phi(phi)) continue;
        for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
            const auto predecessor = std::get<machine::BlockOperand>(phi.operands[i]).target;
            const auto value = std::get<machine::RegisterOperand>(phi.operands[i + 1]).value;
            if (auto id = identity(value)) edge_uses[result.index(predecessor)].insert(*id);
        }
    }
    std::vector<std::vector<std::size_t>> predecessors(function.blocks.size()), successors(function.blocks.size());
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        for (auto successor : function.blocks[b].successors) {
            const auto target = result.index(successor);
            predecessors[target].push_back(b);
            successors[b].push_back(target);
        }
    }
    std::vector<std::size_t> order;
    // Solve successors first. In an acyclic region a predecessor then
    // reads its outgoing edges just once, including multiway dispatches.
    std::vector<bool> queued(function.blocks.size());
    std::vector<std::pair<std::size_t, std::size_t>> stack;
    for (std::size_t root = 0; root < function.blocks.size(); ++root) {
        if (queued[root]) continue;
        queued[root] = true;
        stack.emplace_back(root, 0);
        while (!stack.empty()) {
            auto& [b, at] = stack.back();
            if (at == successors[b].size()) {
                order.push_back(b);
                stack.pop_back();
            } else {
                const auto child = successors[b][at++];
                if (queued[child]) continue;
                queued[child] = true;
                stack.emplace_back(child, 0);
            }
        }
    }
    // Each round visits a block once, with all that the round before has
    // changed. Following every change at once passes single values around
    // the handlers of an interpreter, each of which jumps to all others.
    for (bool again = true; again;) {
        again = false;
        for (const auto b : order) {
            if (!queued[b]) continue;
            queued[b] = false;
            auto& live = result.blocks[b];
            auto out = edge_uses[b];
            out.unite_inputs(successors[b], [&](std::size_t successor) -> const LiveSet& {
                return result.blocks[successor].in;
            });
            if (debug_copies) {
                // A read under the successor's PHI name does not make that
                // name live around the loop through the predecessor's writes.
                const auto& copies = function.blocks[b].debug_phi_copies;
                for (const auto& copy : copies) out.erase(copy.first.value);
                for (const auto& copy : copies)
                    if (auto id = identity(copy.second)) out.insert(*id);
            }
            auto in = out;
            in.subtract(live.defs);
            in.unite(live.uses);
            const bool changed = in != live.in;
            live.in = std::move(in);
            live.out = std::move(out);
            if (changed) for (auto predecessor : predecessors[b]) queued[predecessor] = again = true;
        }
    }
}

MachineLiveness virtual_liveness(const machine::Function& function,
    const InstructionPredicate& is_phi, bool debug_copies) {
    return compute_liveness(function, function.virtual_registers.size(),
        [](machine::Register reg) -> std::optional<std::size_t> {
            if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
            return std::nullopt;
        }, is_phi, false, debug_copies);
}

MachineLiveness unit_liveness(const machine::Function& function, std::size_t units,
    const InstructionPredicate& is_phi, bool include_assignments, machine::TargetOpcodeId debug_anchor,
    bool include_call_inputs) {
    return compute_liveness(function, units,
        [&](machine::Register reg) -> std::optional<std::size_t> {
            if (reg.kind == machine::RegisterKind::Physical) return reg.id;
            if (include_assignments) {
                if (auto assigned = machine::storage_register(function, reg.id)) return assigned->value;
            }
            return std::nullopt;
        }, is_phi, include_call_inputs, false, debug_anchor);
}

void walk_liveness(const machine::Block& block, const BlockLiveness& live,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi,
    const std::function<void(std::size_t, const LiveSet&, const LiveSet&)>& visit,
    bool include_clobbers) {
    LiveSet after(live.out), before;
    for (std::size_t i = block.instructions.size(); i-- > 0;) {
        const auto& instruction = block.instructions[i];
        before = after;
        for (auto def : instruction.defs) if (auto id = identity(def)) before.erase(*id);
        if (include_clobbers)
            for (auto def : instruction.clobbers) if (auto id = identity(def)) before.erase(*id);
        if (!is_phi(instruction)) {
            for (auto use : instruction.uses) if (auto id = identity(use)) before.insert(*id);
        }
        if (live.call_inputs)
            for (auto use : instruction.live_across_call) if (auto id = identity(use)) before.insert(*id);
        visit(i, before, after);
        std::swap(after, before);
    }
}

} // namespace cross::native
