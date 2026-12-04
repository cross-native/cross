// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/emission.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/jump_tables.hpp"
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

void pad(machine::Block& block, std::size_t words, bool short_constant = false) {
    const auto padding = constant(gpr(1, 64), short_constant ? 42 : 0x123456789abcdef0ULL);
    const unsigned width = short_constant ? 1U : 4U;
    block.instructions.assign(words / width, padding);
    machine::Instruction nop;
    nop.opcode = Opcode::Nop;
    block.instructions.insert(block.instructions.end(), words % width, nop);
}

bool compact_table_widths(const Subtarget& subtarget, CompilerOptions options) {
    options.optimize_for = OptimizationGoal::Size;
    machine::Function function;
    function.blocks.resize(3);
    function.layout = {{0}, {1}, {2}};
    for (unsigned id = 0; id < function.blocks.size(); ++id) function.blocks[id].id = {id};
    machine::SymbolOperand label;
    label.jump_table = 0;
    machine::Instruction dispatch;
    dispatch.opcode = Opcode::JumpTableAnchor;
    dispatch.operands = {label};
    function.blocks[0].instructions.push_back(std::move(dispatch));
    machine::JumpTable table;
    // The first entry can point to a later block than the encoding's anchor.
    table.entries = {{2}, {1}};
    function.jump_tables.push_back(std::move(table));
    machine::Instruction nop;
    nop.opcode = Opcode::Nop;
    const auto check = [&](unsigned words, unsigned bytes, Opcode load) {
        function.blocks[1].instructions.resize(words, nop);
        const auto layout = compact_jump_table_layout(function, subtarget, options);
        return layout.size() == 1 && layout[0].bytes == bytes && layout[0].load == load &&
               layout[0].anchor == (bytes == 4 ? std::nullopt : std::optional{machine::BlockId{1}});
    };
    return check(255, 1, Opcode::LoadU8) && check(256, 2, Opcode::LoadU16) &&
           check(65535, 2, Opcode::LoadU16) && check(65536, 4, Opcode::LoadS32);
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
    if (shape == 1) {
        jump(function.blocks[0], 2);
        pad(function.blocks[1], count);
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
            pad(function.blocks[4], count);
            jump(function.blocks[4], 1);
            function.layout = {{0}, {4}, {1}, {2}};
        } else if (shape == 3) {
            pad(function.blocks[2], count);
            function.layout = {{0}, {2}, {1}};
        } else {
            pad(function.blocks[1], count, true);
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

machine::Function jump_fixture(bool backward, std::size_t padding) {
    machine::Function function;
    function.blocks.resize(3);
    function.layout = {{0}, {1}, {2}};
    for (unsigned id = 0; id < 3; ++id) {
        function.blocks[id].id = {id};
        function.blocks[id].reachable = true;
    }
    if (backward) {
        // Reach the source without introducing another B under test.
        const auto address = gpr(1, 64);
        machine::Instruction adr;
        adr.opcode = Opcode::Adr;
        adr.defs = {address};
        adr.operands = {label(2)};
        function.blocks[0].instructions.push_back(std::move(adr));
        machine::Instruction br;
        br.kind = machine::InstructionKind::IndirectBranch;
        br.uses = {address};
        br.operands = {reg(address), label(2)};
        function.blocks[0].instructions.push_back(std::move(br));
        function.blocks[0].successors = {{2}};
        jump(function.blocks[2], 1);
    } else {
        jump(function.blocks[0], 2);
        result(function.blocks[2], 0);
    }
    pad(function.blocks[1], padding);
    result(function.blocks[1], 0);
    return function;
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const bool far = std::string_view(argv[2]) == "far";
    Diagnostics diagnostics(std::cerr);
    CompilerOptions options;
    options.target = "aarch64-none-elf";
    options.abi = "x";
    const auto subtarget = resolve_subtarget(aarch64_target(), options, diagnostics);
    if (!subtarget) return 1;
    if (!compact_table_widths(*subtarget, options)) return 5;
    hir::Module hir;
    hir::Function entity;
    entity.id = {0};
    entity.abi = subtarget->abi_info().id;
    entity.linkage = Linkage::Global;
    hir.functions.push_back(entity);
    std::ofstream output(argv[1]);
    const auto emit = [&](machine::Function function, unsigned kind, unsigned shape,
                          unsigned added, std::int64_t jump_reach = 1 << 27) {
        const auto name = "relax_" + std::to_string(kind) + "_" + std::to_string(shape);
        hir.functions[0].link_symbol = name;
        hir.functions[0].unit_ordinal = kind * 4 + shape;
        function.symbol = name;
        function.abi = entity.abi;
        const auto expected = function.blocks.size() + added;
        select_final_words(function, false, diagnostics);
        relax_branches(function, jump_reach);
        if (function.blocks.size() != expected) return false;
        std::size_t islands = 0;
        for (const auto& block : function.blocks)
            islands += static_cast<std::size_t>(std::ranges::count_if(block.instructions, [](const auto& word) {
                return word.opcode == Opcode::LocalLabel;
            }));
        if (islands != (jump_reach < (1 << 27) && far ? 2U : 0U)) return false;
        const auto layout = function.layout;
        relax_branches(function, jump_reach);
        if (function.layout != layout) return false;
        machine::Module module;
        module.functions.push_back(std::move(function));
        if (!machine::verify(module, diagnostics)) return false;
        const auto assembly = emit_assembly(module, hir, *subtarget, options, diagnostics, nullptr);
        if (diagnostics.errors() || assembly.functions.size() != 1) return false;
        output << assembly.functions.front().text;
        return static_cast<bool>(output);
    };
    for (unsigned kind = 0; kind < 3; ++kind) for (unsigned shape = 0; shape < 4; ++shape) {
        const auto reach = kind == 2 ? 32768U : 1048576U;
        // B.cond, CBZ/CBNZ and TBZ/TBNZ are relative to their own PC.
        const auto fixed = shape == 1 ? (kind == 0 ? 12U : 8U) : shape == 2 ? 16U : 12U;
        const auto distance = shape == 1 ? reach + (far ? 4U : 0U) : reach - (far ? 0U : 4U);
        if (!emit(fixture(kind, shape, (distance - fixed) / 4), kind, shape,
                  far ? (shape == 2 ? 2U : 1U) : 0U)) return 3;
    }
    // Scale the jump reach so the fixture can exercise island placement
    // without representing more than 33 million final Machine IR words.
    constexpr unsigned jump_reach = 64;
    const auto forward = jump_reach - (far ? 0U : 4U);
    const auto backward = jump_reach + (far ? 4U : 0U);
    if (!emit(jump_fixture(false, (forward - 12) / 4), 3, 0, 0, jump_reach) ||
        !emit(jump_fixture(true, (backward - 8) / 4), 3, 1, 0, jump_reach) ||
        !emit(fixture(0, 2, (forward - 4) / 4), 3, 2, 0, jump_reach)) return 4;
    return 0;
}
