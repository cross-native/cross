// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_description.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace cross::mips {

namespace detail {

double successor_load_wait(const LoadTiming& timing, std::span<const LoadReader> followers) {
    double wait = 0;
    for (const auto& reader : followers)
        wait += reader.probability * timing.wait(reader.reads);
    return wait;
}

// A conditional branch that ends `code` and reads the result of a load of
// one register in it: the load's index, and how many instructions that
// emit code stand between them beyond those that the load's latency needs
// (load_gap; negative while the branch waits). The delay-slot scan keeps
// them all where none is spare, and the planner after allocation counts
// them so (plan_allocated_region). This accounts for assigned branch
// operands and the explicit loads that feed them.
bool order_test(const machine::Instruction& word) {
    const auto opcode = decode_opcode(word.opcode);
    return opcode >= Opcode::Slt && opcode <= Opcode::Sltiu;
}

std::optional<BranchLoadGap> branch_load_gap(
    const Subtarget& subtarget, const machine::Function& function,
    const std::vector<machine::Instruction>& code) {
    if (code.empty() ||
        code.back().kind != machine::InstructionKind::ConditionalBranch) {
        return std::nullopt;
    }
    const auto color = [&](machine::Register value)
        -> std::optional<std::uint32_t> {
        if (value.kind == machine::RegisterKind::Physical) return value.id;
        if (value.id >= function.virtual_register_assignments.size() ||
            !function.virtual_register_assignments[value.id]) {
            return std::nullopt;
        }
        return function.virtual_register_assignments[value.id]->value;
    };
    std::vector<std::uint32_t> read;
    for (const auto use : code.back().uses) {
        const auto unit = color(use);
        if (!unit) return std::nullopt;
        if (*unit != 0) read.push_back(*unit);
    }
    int between = 0;
    for (auto index = code.size() - 1; index-- > 0;) {
        const auto& value = code[index];
        if (value.kind != machine::InstructionKind::Target &&
            value.kind != machine::InstructionKind::Copy) {
            return std::nullopt;
        }
        const bool feeds = std::any_of(
            value.defs.begin(), value.defs.end(), [&](machine::Register def) {
                const auto unit = color(def);
                return unit && std::find(read.begin(), read.end(), *unit) !=
                    read.end();
            });
        if (feeds && order_test(value)) {
            // The compare consumes its inputs before the transfer issues.
            // A save between compare and branch cannot cover that wait.
            read.clear();
            for (const auto use : value.uses) {
                const auto unit = color(use);
                if (!unit) return std::nullopt;
                if (*unit != 0) read.push_back(*unit);
            }
            between = 0;
            continue;
        }
        if (feeds) {
            const auto needed = value.may_load ? load_gap(subtarget, value, &function) : 0U;
            if (needed == 0 || !color(value.defs.front())) return std::nullopt;
            return BranchLoadGap{index, between - static_cast<int>(needed)};
        }
        const auto opcode = decode_opcode(value.opcode);
        if (!emits_nothing(function, value) && opcode != Opcode::LifetimeStart &&
            opcode != Opcode::LifetimeEnd && opcode != Opcode::IntrinsicNoop) {
            ++between;
        }
    }
    return std::nullopt;
}

} // namespace detail

} // namespace cross::mips
