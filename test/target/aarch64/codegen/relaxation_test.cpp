// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/emission.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/relaxation.hpp"
#include "target/aarch64/target.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>

using namespace cross;
using namespace cross::aarch64;

machine::Operand imm(std::uint64_t value) {
    return machine::ImmediateOperand{value, 0, machine::i64, false};
}
machine::Operand label(unsigned id) { return machine::BlockOperand{{id}}; }
machine::Operand reg(machine::Register value) { return machine::RegisterOperand{value}; }

machine::Instruction constant(machine::Register to, std::uint64_t value) {
    machine::Instruction instruction;
    instruction.opcode = machine_opcode(Opcode::MovImmediate);
    instruction.defs = {to};
    instruction.operands = {imm(value)};
    return instruction;
}
void jump(machine::Block& block, unsigned to) {
    machine::Instruction instruction;
    instruction.kind = machine::InstructionKind::Branch;
    instruction.operands = {label(to)};
    block.instructions.push_back(std::move(instruction));
    block.successors = {{to}};
}
void result(machine::Block& block, unsigned value) {
    block.instructions.push_back(constant(gpr(0, 32), value));
    machine::Instruction instruction;
    instruction.kind = machine::InstructionKind::Return;
    instruction.uses = {gpr(0, 32)};
    block.instructions.push_back(std::move(instruction));
}

machine::Function fixture(unsigned kind, unsigned shape, std::size_t count) {
    machine::Function function;
    function.source = {0};
    function.entry = {0};
    function.blocks.resize(5);
    for (unsigned id = 0; id < 5; ++id) {
        function.blocks[id].id = {id};
        function.blocks[id].reachable = true;
    }
    machine::Instruction condition;
    condition.kind = machine::InstructionKind::ConditionalBranch;
    if (kind == 0) {
        machine::Instruction compare;
        compare.opcode = machine_opcode(Opcode::CmpImmediate);
        compare.defs = {flags_register()};
        compare.uses = {gpr(0, 64)};
        compare.operands = {reg(gpr(0, 64)), imm(0)};
        function.blocks[shape == 1 ? 2 : 0].instructions.push_back(std::move(compare));
        condition.operands = {imm(static_cast<unsigned>(Condition::Eq))};
        condition.uses = {flags_register()};
    } else {
        condition.condition_predicate = machine_opcode(kind == 1 ? Opcode::BranchZero : Opcode::BranchBit);
        condition.uses = {gpr(0, 64)};
        condition.operands = {reg(gpr(0, 64))};
        if (kind == 2) condition.operands.push_back(imm(40));
        condition.operands.push_back(imm(0));
    }
    const auto padding = constant(gpr(1, 64), 0x123456789abcdef0ULL);
    if (shape == 1) {
        jump(function.blocks[0], 2);
        function.blocks[1].instructions.assign(count, padding);
        result(function.blocks[1], 0);
        condition.operands.push_back(label(1));
        condition.operands.push_back(label(3));
        function.blocks[2].instructions.push_back(std::move(condition));
        function.blocks[2].successors = {{1}, {3}};
        result(function.blocks[3], 1);
        function.layout = {{0}, {1}, {2}, {3}};
    } else {
        condition.operands.push_back(label(2));
        condition.operands.push_back(label(1));
        function.blocks[0].instructions.push_back(std::move(condition));
        function.blocks[0].successors = {{2}, {1}};
        if (shape == 2) {
            function.blocks[4].instructions.assign(count, padding);
            jump(function.blocks[4], 1);
            function.layout = {{0}, {4}, {1}, {2}};
        } else if (shape == 3) {
            function.blocks[2].instructions.assign(count, padding);
            function.layout = {{0}, {2}, {1}};
        } else {
            function.blocks[1].instructions.assign(count, padding);
            function.layout = {{0}, {1}, {2}};
        }
        result(function.blocks[1], 1);
        result(function.blocks[2], 0);
    }
    std::erase_if(function.blocks, [&](const machine::Block& block) {
        return std::find(function.layout.begin(), function.layout.end(), block.id) == function.layout.end();
    });
    return function;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    Diagnostics diagnostics(std::cerr);
    CompilerOptions options;
    options.target = "aarch64-none-elf";
    options.abi = "x";
    const auto subtarget = resolve_subtarget(aarch64_target(), options, diagnostics);
    if (!subtarget) return 1;
    hir::Module hir;
    hir::Function entity;
    entity.id = {0};
    entity.abi = subtarget->abi_info().id;
    entity.linkage = Linkage::Global;
    hir.functions.push_back(entity);
    std::ofstream output(argv[1]);
    for (unsigned kind = 0; kind < 3; ++kind) for (unsigned shape = 0; shape < 4; ++shape) {
        const auto name = "relax_" + std::to_string(kind) + "_" + std::to_string(shape);
        hir.functions[0].link_symbol = name;
        hir.functions[0].unit_ordinal = kind * 4 + shape;
        auto near = fixture(kind, shape, 8);
        const auto near_blocks = near.blocks.size();
        relax_branches(near);
        if (near.blocks.size() != near_blocks) return 3;
        auto function = fixture(kind, shape, (kind == 2 ? 32768U : 1048576U) / 16U + 8U);
        function.symbol = name;
        function.abi = entity.abi;
        const auto expected = function.blocks.size() + (shape == 2 ? 2U : 1U);
        relax_branches(function);
        if (function.blocks.size() != expected) return 4;
        const auto layout = function.layout;
        relax_branches(function);
        if (function.blocks.size() != expected || function.layout != layout) return 5;
        machine::Module module;
        module.functions.push_back(std::move(function));
        if (!machine::verify(module, diagnostics)) return 8;
        const auto assembly = emit_assembly(module, hir, *subtarget, options, diagnostics, nullptr);
        if (diagnostics.errors() || assembly.functions.size() != 1) return 6;
        output << assembly.functions.front().text;
    }
    return output ? 0 : 7;
}
