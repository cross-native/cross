// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

#include <algorithm>
#include <bit>
#include <functional>
#include <iterator>
#include <optional>
#include <unordered_map>

namespace cross::native {

struct RegisterFile;

class DenseSet {
public:
    explicit DenseSet(std::size_t bits = 0) : words_((bits + 63) / 64) {}
    void insert(std::size_t bit) { words_[bit / 64] |= std::uint64_t{1} << (bit % 64); }
    void erase(std::size_t bit) { words_[bit / 64] &= ~(std::uint64_t{1} << (bit % 64)); }
    [[nodiscard]] bool contains(std::size_t bit) const {
        return bit / 64 < words_.size() && (words_[bit / 64] >> (bit % 64) & 1U);
    }
    void unite(const DenseSet& other);
    void subtract(const DenseSet& other);
    void intersect(const DenseSet& other);
    [[nodiscard]] bool intersects(const DenseSet& other) const;
    [[nodiscard]] std::size_t count() const;
    template <typename Visitor> void each(Visitor&& visitor) const {
        for (std::size_t index = 0; index < words_.size(); ++index) {
            auto word = words_[index];
            while (word) {
                visitor(index * 64 + static_cast<std::size_t>(std::countr_zero(word)));
                word &= word - 1;
            }
        }
    }
    friend bool operator==(const DenseSet&, const DenseSet&) = default;
private:
    std::vector<std::uint64_t> words_;
};

// Ordered identity sets keep block summaries and instruction walks sparse.
class LiveSet {
public:
    LiveSet() = default;
    void insert(std::size_t id) {
        if (items_.empty() || items_.back() < id) { items_.push_back(id); return; }
        const auto at = std::lower_bound(items_.begin(), items_.end(), id);
        if (at == items_.end() || *at != id) items_.insert(at, id);
    }
    void erase(std::size_t id) {
        const auto at = std::lower_bound(items_.begin(), items_.end(), id);
        if (at != items_.end() && *at == id) items_.erase(at);
    }
    [[nodiscard]] bool contains(std::size_t id) const {
        return std::binary_search(items_.begin(), items_.end(), id);
    }
    void unite(const LiveSet& other) {
        if (other.items_.empty()) return;
        if (items_.empty()) {
            items_ = other.items_;
            return;
        }
        std::vector<std::size_t> result;
        result.reserve(items_.size() + other.items_.size());
        std::set_union(items_.begin(), items_.end(), other.items_.begin(), other.items_.end(), std::back_inserter(result));
        items_ = std::move(result);
    }
    template <typename Blocks, typename GetSet>
    void unite_inputs(const Blocks& inputs, GetSet get) {
        if (inputs.size() <= 2) {
            for (auto block : inputs) unite(get(block));
            return;
        }
        // Interpreter dispatch repeats many of the same live values in
        // every handler. Avoid sorting a copy per edge when a bitmap of
        // the actual range fits in the space of the concatenated sets.
        auto count = items_.size();
        std::size_t highest = items_.empty() ? 0 : items_.back();
        for (auto block : inputs) {
            const auto& items = get(block).items_;
            count += items.size();
            if (!items.empty()) highest = std::max(highest, items.back());
        }
        if (highest / 64 < count) {
            DenseSet present(highest + 1);
            for (auto id : items_) present.insert(id);
            for (auto block : inputs)
                for (auto id : get(block).items_) present.insert(id);
            items_.clear();
            present.each([&](auto id) { items_.push_back(id); });
            return;
        }
        for (auto block : inputs) {
            const auto& items = get(block).items_;
            items_.insert(items_.end(), items.begin(), items.end());
        }
        std::sort(items_.begin(), items_.end());
        items_.erase(std::unique(items_.begin(), items_.end()), items_.end());
    }
    void subtract(const LiveSet& other) {
        if (items_.empty() || other.items_.empty()) return;
        std::vector<std::size_t> result;
        result.reserve(items_.size());
        std::set_difference(items_.begin(), items_.end(), other.items_.begin(), other.items_.end(), std::back_inserter(result));
        items_ = std::move(result);
    }
    friend bool operator==(const LiveSet&, const LiveSet&) = default;
    template <typename Visitor> void each(Visitor&& visitor) const {
        for (auto id : items_) visitor(id);
    }
private:
    std::vector<std::size_t> items_;
};

using InstructionPredicate = std::function<bool(const machine::Instruction&)>;
using LivenessIdentity = std::function<std::optional<std::size_t>(machine::Register)>;

struct BlockLiveness {
    LiveSet uses, defs, in, out;
    bool call_inputs{};
};

struct MachineLiveness {
    std::size_t size{};
    std::vector<BlockLiveness> blocks;
    std::unordered_map<std::uint32_t, std::size_t> block_indices;
    [[nodiscard]] std::size_t index(machine::BlockId block) const {
        return block_indices.at(block.value);
    }
};

// Propagate block summaries, including the reads on incoming PHI edges.
void solve_liveness(MachineLiveness& live, const machine::Function& function,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi, bool debug_copies = false);

// PHI operands are (predecessor, register) pairs. Their reads occur only on
// that predecessor edge, and PHI definitions occur together at block entry.
// Late rewrites can also count the allocator's call-split inputs as reads,
// which keeps their registers live across a call until its saves exist.
[[nodiscard]] MachineLiveness compute_liveness(const machine::Function& function,
    std::size_t identities, const LivenessIdentity& identity, const InstructionPredicate& is_phi,
    bool include_call_inputs = false, bool debug_copies = false, machine::TargetOpcodeId debug_anchor = {},
    const RegisterFile* parts = nullptr);
[[nodiscard]] MachineLiveness virtual_liveness(const machine::Function& function,
    const InstructionPredicate& is_phi, bool debug_copies = false);
[[nodiscard]] MachineLiveness unit_liveness(const machine::Function& function,
    std::size_t units, const InstructionPredicate& is_phi, bool include_assignments = false,
    machine::TargetOpcodeId debug_anchor = {}, bool include_call_inputs = false);

// Walk a block backwards; visit receives the sets before and after each
// instruction. This avoids retaining one dense set per program point.
void walk_liveness(const machine::Block& block, const BlockLiveness& live,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi,
    const std::function<void(std::size_t, const LiveSet&, const LiveSet&)>& visit,
    bool include_clobbers = true);

} // namespace cross::native
