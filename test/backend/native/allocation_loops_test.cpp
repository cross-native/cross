// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/register_allocation.hpp"

#include <iostream>

using namespace cross;

namespace {
auto reg(std::uint32_t id) { return machine::Register::virtual_register({id}, machine::i64); }

void connect(machine::Function& f, unsigned from, unsigned to) {
    f.blocks[from].successors.push_back(f.blocks[to].id);
    f.blocks[to].predecessors.push_back(f.blocks[from].id);
}

bool disconnected_loops() {
    constexpr unsigned count = 10;
    machine::Function f;
    f.blocks.resize(count);
    for (unsigned b = 0; b < count; ++b) f.blocks[b].id = {10 + 2 * b};
    f.entry = f.blocks[2].id;
    // Both entry 2 and predecessor-free block 0 reach the loop at 1.
    // The path from 0 to 4 bypasses 1, so 4 -> 1 is a forward PHI input.
    connect(f, 0, 2);
    connect(f, 2, 1);
    connect(f, 1, 3);
    connect(f, 3, 1);
    connect(f, 3, 1);
    connect(f, 3, 4);
    connect(f, 0, 4);
    connect(f, 4, 1);
    // A cycle with no root feeds block 3 and, through its tail, the entry.
    connect(f, 5, 6);
    connect(f, 6, 5);
    connect(f, 6, 3);
    connect(f, 6, 7);
    connect(f, 7, 2);
    // Only the predecessor-free root reaches the loop at 8.
    connect(f, 0, 8);
    connect(f, 8, 9);
    connect(f, 9, 8);

    f.virtual_registers.assign(2 * count, machine::i64);
    f.virtual_register_classes.assign(2 * count, machine::VirtualRegisterClass::Integer);
    for (unsigned b = 0; b < count; ++b) {
        auto& phi = f.blocks[b].instructions.emplace_back();
        phi.defs = {reg(b)};
        for (auto pred : f.blocks[b].predecessors) {
            const auto source = reg(count + (pred.value - 10) / 2);
            phi.opcode = 1;
            phi.uses.push_back(source);
            phi.operands.emplace_back(machine::BlockOperand{pred});
            phi.operands.emplace_back(machine::RegisterOperand{source});
        }
        f.blocks[b].instructions.emplace_back().defs = {reg(count + b)};
    }
    native::AllocationPolicy policy;
    policy.is_phi = [](const machine::Instruction& i) { return i.opcode.value == 1; };
    const native::RegisterFile file;
    const auto problem = native::build_allocation_problem(f, file, policy);
    const std::uint64_t weights[] = {1, 16, 16, 256, 1, 1048576, 1048576, 256, 16, 16};
    const std::vector<unsigned> backedges[] = {{}, {3}, {7}, {6}, {}, {6}, {5}, {6}, {9}, {}};
    for (unsigned b = 0; b < count; ++b) {
        std::vector<std::uint32_t> inputs;
        for (auto pred : backedges[b]) inputs.push_back(count + pred);
        if (problem.values[b].weight != weights[b] || problem.values[b].backedges != inputs) {
            std::cerr << "wrong loop weight or PHI backedge at block " << b << '\n';
            return false;
        }
    }
    return true;
}

// Each self-loop has one member. Its entry edge comes from a later block.
bool reverse_loop_chain() {
    constexpr unsigned count = 12000;
    machine::Function f;
    f.blocks.resize(count);
    f.virtual_registers.assign(count, machine::i64);
    f.virtual_register_classes.assign(count, machine::VirtualRegisterClass::Integer);
    for (unsigned b = 0; b < count; ++b) {
        f.blocks[b].id = {b};
        f.blocks[b].instructions.emplace_back().defs = {reg(b)};
        connect(f, b, b);
        if (b) connect(f, b, b - 1);
    }
    f.entry = f.blocks.back().id;
    native::AllocationPolicy policy;
    policy.is_phi = [](const machine::Instruction&) { return false; };
    const native::RegisterFile file;
    const auto problem = native::build_allocation_problem(f, file, policy);
    for (const auto& value : problem.values) {
        if (value.weight != 16) {
            std::cerr << "wrong self-loop weight\n";
            return false;
        }
    }
    return true;
}
}

int main() { return disconnected_loops() && reverse_loop_chain() ? 0 : 1; }
