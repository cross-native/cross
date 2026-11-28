// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/machine_liveness.hpp"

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
    const LivenessIdentity& identity, const InstructionPredicate& is_phi) {
    MachineLiveness result;
    result.size = identities;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        result.block_indices.emplace(function.blocks[b].id.value, b);
        result.blocks.emplace_back();
        auto& live = result.blocks.back();
        for (const auto& instruction : function.blocks[b].instructions) {
            if (!is_phi(instruction)) {
                for (auto use : instruction.uses) {
                    if (auto id = identity(use); id && !live.defs.contains(*id)) live.uses.insert(*id);
                }
            }
            for (const auto* writes : {&instruction.defs, &instruction.clobbers}) {
                for (auto def : *writes) {
                    if (auto id = identity(def)) live.defs.insert(*id);
                }
            }
        }
    }
    std::vector<LiveSet> edge_uses(function.blocks.size());
    for (const auto& block : function.blocks) for (const auto& phi : block.instructions) {
        if (!is_phi(phi)) continue;
        for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
            const auto predecessor = std::get<machine::BlockOperand>(phi.operands[i]).target;
            const auto value = std::get<machine::RegisterOperand>(phi.operands[i + 1]).value;
            if (auto id = identity(value)) edge_uses[result.index(predecessor)].insert(*id);
        }
    }
    std::vector<std::vector<std::size_t>> predecessors(function.blocks.size());
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        for (auto successor : function.blocks[b].successors) predecessors[result.index(successor)].push_back(b);
    }
    std::vector<std::size_t> pending;
    std::vector<bool> queued(function.blocks.size(), true);
    for (std::size_t b = 0; b < function.blocks.size(); ++b) pending.push_back(b);
    while (!pending.empty()) {
        const auto b = pending.back(); pending.pop_back(); queued[b] = false;
        auto& live = result.blocks[b];
        auto out = edge_uses[b];
        for (auto successor : function.blocks[b].successors) out.unite(result.blocks[result.index(successor)].in);
        auto in = out;
        in.subtract(live.defs);
        in.unite(live.uses);
        const bool changed = in != live.in;
        live.in = std::move(in);
        live.out = std::move(out);
        if (changed) for (auto predecessor : predecessors[b]) if (!queued[predecessor]) {
            queued[predecessor] = true; pending.push_back(predecessor);
        }
    }
    return result;
}

MachineLiveness virtual_liveness(const machine::Function& function,
    const InstructionPredicate& is_phi) {
    return compute_liveness(function, function.virtual_registers.size(),
        [](machine::Register reg) -> std::optional<std::size_t> {
            if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
            return std::nullopt;
        }, is_phi);
}

MachineLiveness unit_liveness(const machine::Function& function, std::size_t units,
    const InstructionPredicate& is_phi, bool include_assignments) {
    return compute_liveness(function, units,
        [&](machine::Register reg) -> std::optional<std::size_t> {
            if (reg.kind == machine::RegisterKind::Physical) return reg.id;
            if (include_assignments) {
                if (auto assigned = machine::storage_register(function, reg.id)) return assigned->value;
            }
            return std::nullopt;
        }, is_phi);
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
        visit(i, before, after);
        std::swap(after, before);
    }
}

} // namespace cross::native
