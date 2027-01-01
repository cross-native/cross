// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <vector>

namespace cross::x86_64 {

// Storage that a parallel phi copy reads or writes. Unallocated values with
// one frame color share a home, so copy ordering must treat them as one
// location. An unallocated rematerialized immediate reads no storage.
struct CopyLocation {
    enum class Kind : std::uint8_t { Temporary, Fixed, Physical, Frame, Value };
    Kind kind{};
    std::uint32_t id{};
    friend bool operator==(const CopyLocation&, const CopyLocation&) = default;
};

class CopyLocations {
public:
    explicit CopyLocations(const machine::Function& function)
        : function_(function), colors_(function.virtual_registers.size()) {
        for (const auto& slot : function.stack_slots) {
            if (slot.spill_for && slot.frame_color &&
                slot.spill_for->value < colors_.size() &&
                !colors_[slot.spill_for->value]) {
                colors_[slot.spill_for->value] = slot.frame_color;
            }
        }
    }

    CopyLocation operator()(machine::Register value,
                            bool temporary = false) const {
        using Kind = CopyLocation::Kind;
        if (temporary) return {Kind::Temporary};
        if (value.kind != machine::RegisterKind::Virtual) {
            return {Kind::Fixed, value.id};
        }
        const auto id = value.id;
        if (id < function_.virtual_register_assignments.size() &&
            function_.virtual_register_assignments[id]) {
            return {Kind::Physical,
                    function_.virtual_register_assignments[id]->value};
        }
        const bool rematerialized =
            id < function_.rematerialized_immediates.size() &&
            function_.rematerialized_immediates[id];
        if (id < colors_.size() && colors_[id] && !rematerialized) {
            return {Kind::Frame, *colors_[id]};
        }
        return {Kind::Value, id};
    }

private:
    const machine::Function& function_;
    std::vector<std::optional<std::uint32_t>> colors_;
};

bool fixed_register_copy(const machine::Instruction& instruction);

bool same_storage(const machine::Function& function, machine::Register left,
                  machine::Register right);

bool operands_intact(const CopyLocations& locations, const machine::Instruction& first,
                     const machine::Instruction& second);

template <typename Eligible>
auto find_contractions(const machine::Function& function, Opcode add, Opcode multiply,
                       const Eligible& eligible, unsigned arity = 2) {
    std::unordered_map<const machine::Instruction*, const machine::Instruction*> matches;
    const CopyLocations locations(function);
    const auto reads = allocated_value_reads(function);

    std::optional<native::MachineLiveness> liveness;
    for (const auto& block : function.blocks) {
        std::unordered_map<std::uint32_t, const machine::Instruction*> products;
        std::vector<native::LiveSet> live_after;
        const auto product_is_dead = [&](const machine::Instruction& product,
                                         const machine::Instruction& sum) {
            const auto unit = register_unit(function, product.defs.front());
            if (!unit) return true;
            if (std::any_of(&product + 1, &sum, [&](const auto& between) {
                    return reads_unit(function, between, *unit);
                }) || std::ranges::any_of(sum.uses, [&](auto operand) {
                    return operand != product.defs.front() && register_unit(function, operand) == unit;
                })) return false;
            if (register_unit(function, sum.defs.front()) == unit) return true;
            if (live_after.empty()) {
                const auto storage = [&](auto reg) { return register_unit(function, reg); };
                if (!liveness)
                    liveness = native::compute_liveness(
                        function, flags_storage.value + 1, storage, phi_instruction);
                live_after.resize(block.instructions.size());
                native::walk_liveness(block, liveness->blocks[liveness->index(block.id)],
                    storage, phi_instruction, [&](std::size_t i, const auto&, const auto& after) {
                        if (block.instructions[i].opcode == add) live_after[i] = after;
                    });
            }
            const auto index = static_cast<std::size_t>(&sum - block.instructions.data());
            return !live_after[index].contains(*unit);
        };
        for (const auto& value : block.instructions) {
            if (value.opcode == add && value.uses.size() == arity && eligible(value)) {
                for (const auto use : value.uses) {
                    if (use.kind != machine::RegisterKind::Virtual || reads[use.id] != 1) continue;
                    const auto product = products.find(use.id);
                    if (product != products.end() && operands_intact(locations, *product->second, value) &&
                        product_is_dead(*product->second, value)) {
                        matches.emplace(&value, product->second);
                        break;
                    }
                }
            }
            if (value.opcode == multiply && value.uses.size() == arity && value.defs.size() == 1 &&
                value.defs.front().kind == machine::RegisterKind::Virtual && eligible(value))
                products.emplace(value.defs.front().id, &value);
        }
    }
    return matches;
}

void preserve_slot_access(const machine::Instruction& original, machine::Instruction& word);

void append_location_move(std::vector<machine::Instruction>& code,
                            const machine::Instruction& branch,
                            Opcode opcode, machine::Operand source, machine::Operand target);

} // namespace cross::x86_64
