// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/atomic.hpp"

#include "target/aarch64/machine.hpp"

#include <algorithm>
#include <iterator>

namespace cross::aarch64 {
namespace {

using machine::Block;
using machine::BlockId;
using machine::Instruction;
using machine::Register;

machine::Operand imm(std::uint64_t value) {
    return machine::ImmediateOperand{value, 0, machine::i64, false};
}
machine::Operand reg(Register value) { return machine::RegisterOperand{value}; }
machine::Operand label(BlockId value) { return machine::BlockOperand{value}; }

struct Expansion {
    const Instruction& source;
    Block* block{};

    Instruction& instruction(Opcode opcode, std::initializer_list<Register> defs,
                             std::initializer_list<Register> uses,
                             std::initializer_list<machine::Operand> operands) {
        Instruction value;
        value.opcode = machine_opcode(opcode);
        value.defs = defs;
        value.uses = uses;
        value.operands = operands;
        value.location = source.location;
        value.inline_site = source.inline_site;
        block->instructions.push_back(std::move(value));
        return block->instructions.back();
    }
    void copy(Register to, Register from) {
        instruction(Opcode::None, {to}, {from}, {}).kind = machine::InstructionKind::Copy;
    }
    void constant(Register to, unsigned value) {
        instruction(Opcode::MovImmediate, {to}, {}, {imm(value)});
    }
    void branch(BlockId target) {
        instruction(Opcode::None, {}, {}, {label(target)}).kind = machine::InstructionKind::Branch;
        block->successors = {target};
    }
    void conditional(Condition condition, BlockId truth, BlockId falsity) {
        instruction(Opcode::None, {}, {flags_register()},
                    {imm(static_cast<unsigned>(condition)), label(truth), label(falsity)}).kind =
            machine::InstructionKind::ConditionalBranch;
        block->successors = {truth, falsity};
    }
    void compare_zero(Register value) {
        instruction(Opcode::CmpImmediate, {flags_register()}, {value}, {reg(value), imm(0)});
    }
    void binary(Opcode opcode, Register to, Register a, Register b) {
        instruction(opcode, {to}, {a, b}, {reg(a), reg(b)});
    }
};

} // namespace

void expand_atomics(machine::Function& function, const Subtarget& subtarget,
                    const CompilerOptions& options, const AbiEntry& abi,
                    Diagnostics& diagnostics) {
    if (std::none_of(function.blocks.begin(), function.blocks.end(), [](const Block& block) {
            return std::any_of(block.instructions.begin(), block.instructions.end(),
                [](const Instruction& value) { return value.opcode == Opcode::AtomicRmw; });
        })) return;
    const auto file = allocation_register_file(subtarget, options, abi);
    std::vector<unsigned> scratch;
    for (unsigned unit : {9U, 10U, 11U, 12U, 13U, 14U, 15U, 17U, 8U,
                          0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 18U, 19U, 20U,
                          21U, 22U, 23U, 24U, 25U, 26U, 27U, 28U}) {
        if (!file.reserved.contains(unit)) scratch.push_back(unit);
    }
    std::uint32_t next = 0;
    for (const auto& block : function.blocks) next = std::max(next, block.id.value + 1U);
    bool changed = false;
    const bool lse = subtarget.has_feature("lse");
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        auto& before = function.blocks[index];
        const auto found = std::find_if(before.instructions.begin(), before.instructions.end(),
            [](const Instruction& value) { return value.opcode == Opcode::AtomicRmw; });
        if (found == before.instructions.end()) continue;
        const auto source = *found;
        const auto before_id = before.id;
        const auto metadata = [&](unsigned at) {
            return std::get<machine::ImmediateOperand>(source.operands[at]).value;
        };
        const auto operation = static_cast<mir::AtomicOperation>(metadata(0));
        const auto bits = static_cast<unsigned>(metadata(1));
        const auto order = static_cast<MemoryOrder>(metadata(2));
        const auto failure = static_cast<MemoryOrder>(metadata(3));
        const auto binary = static_cast<mir::BinaryOperation>(metadata(4));
        const bool cas = operation == mir::AtomicOperation::CompareExchange;
        if (scratch.size() < (cas ? 6U : 5U)) {
            diagnostics.error(source.location, "AArch64 atomic loop has too few unreserved general registers");
            return;
        }
        // Physical temporaries keep spills outside the exclusive region, including
        // when the atomic object and spill homes share a reservation granule.
        const auto address = gpr(scratch[0], 64);
        const auto rhs = gpr(scratch[1], bits);
        const auto old = gpr(scratch[2], bits);
        const auto updated = gpr(scratch[3], bits);
        const auto status = gpr(scratch[4], 32);
        const auto expected_address = gpr(scratch[cas ? 5 : 0], 64);
        Block loop, write, failed, done;
        loop.id = {next++};
        write.id = {next++};
        failed.id = {next++};
        done.id = {next++};
        for (auto* block : {&loop, &write, &failed, &done}) {
            block->location = source.location;
            block->reachable = true;
        }
        done.instructions.assign(std::make_move_iterator(found + 1),
                                 std::make_move_iterator(before.instructions.end()));
        before.instructions.erase(found, before.instructions.end());
        done.successors = std::move(before.successors);
        done.origins = before.origins;
        for (auto& block : function.blocks) for (auto& value : block.instructions) {
            if (value.opcode != Opcode::Phi) continue;
            for (auto& operand : value.operands) {
                if (auto* incoming = std::get_if<machine::BlockOperand>(&operand);
                    incoming && incoming->target == before.id) incoming->target = done.id;
            }
        }
        // A self-edge's PHIs may be in the suffix being moved.
        for (auto& value : done.instructions) if (value.opcode == Opcode::Phi) {
            for (auto& operand : value.operands) if (auto* incoming = std::get_if<machine::BlockOperand>(&operand);
                incoming && incoming->target == before.id) incoming->target = done.id;
        }
        Expansion out{source, &before};
        out.copy(address, source.uses[0]);
        out.copy(rhs, source.uses[cas ? 2 : 1]);
        if (cas) {
            out.copy(expected_address, source.uses[1]);
            const auto opcode = bits == 8 ? Opcode::LoadU8 : bits == 16 ? Opcode::LoadU16 :
                                bits == 32 ? Opcode::Load32 : Opcode::Load64;
            out.instruction(opcode, {updated}, {expected_address}, {reg(expected_address), imm(0)}).may_load = true;
        }
        if (cas && lse) {
            out.copy(old, updated);
            auto& swap = out.instruction(Opcode::Cas, {old}, {old, rhs, address},
                {reg(rhs), reg(address), imm(bits), imm(acquire(order) || acquire(failure)), imm(release(order))});
            swap.may_load = swap.may_store = swap.has_side_effects = true;
            out.binary(Opcode::Cmp, flags_register(), old, updated);
            out.conditional(Condition::Ne, failed.id, write.id);
            out.block = &write;
            out.constant(status, 1);
            out.branch(done.id);
        } else {
            out.branch(loop.id);
            out.block = &loop;
            auto& load = out.instruction(Opcode::LoadExclusive, {old}, {address},
                {reg(address), imm(acquire(order) || (cas && acquire(failure)))});
            load.may_load = load.has_side_effects = true;
            if (cas) {
                out.binary(Opcode::Cmp, flags_register(), old, updated);
                out.conditional(Condition::Ne, failed.id, write.id);
                out.block = &write;
            } else if (operation == mir::AtomicOperation::Exchange) {
                out.copy(updated, rhs);
            } else {
                auto opcode = operation == mir::AtomicOperation::FetchAdd ? Opcode::Add :
                              operation == mir::AtomicOperation::FetchSub ? Opcode::Sub :
                              operation == mir::AtomicOperation::FetchAnd ? Opcode::And :
                              operation == mir::AtomicOperation::FetchOr ? Opcode::Orr :
                              operation == mir::AtomicOperation::FetchXor ? Opcode::Eor :
                              binary == mir::BinaryOperation::Multiply ? Opcode::Mul :
                              binary == mir::BinaryOperation::SignedDivide || binary == mir::BinaryOperation::SignedRemainder ? Opcode::Sdiv :
                              binary == mir::BinaryOperation::UnsignedDivide || binary == mir::BinaryOperation::UnsignedRemainder ? Opcode::Udiv :
                              binary == mir::BinaryOperation::ShiftLeft ? Opcode::Lslv :
                              binary == mir::BinaryOperation::ShiftRightArithmetic ? Opcode::Asrv : Opcode::Lsrv;
                out.binary(opcode, updated, old, rhs);
                if (binary == mir::BinaryOperation::SignedRemainder || binary == mir::BinaryOperation::UnsignedRemainder) {
                    out.instruction(Opcode::Msub, {updated}, {updated, rhs, old}, {reg(updated), reg(rhs), reg(old)});
                }
            }
            auto& store = out.instruction(Opcode::StoreExclusive, {status}, {cas ? rhs : updated, address},
                {reg(cas ? rhs : updated), reg(address), imm(bits), imm(release(order))});
            store.may_store = store.has_side_effects = true;
            out.compare_zero(status);
            out.conditional(Condition::Ne, loop.id, done.id);
        }
        if (cas) {
            // Materialize the boolean on each edge before joining.
            auto success = Block{};
            success.id = {next++};
            success.location = source.location;
            success.reachable = true;
            if (!lse) {
                out.block->successors.back() = success.id;
                std::get<machine::BlockOperand>(out.block->instructions.back().operands[2]).target = success.id;
                out.block = &success;
                out.constant(status, 1);
                out.branch(done.id);
            }
            out.block = &failed;
            if (!lse) out.instruction(Opcode::ClearExclusive, {}, {}, {}).has_side_effects = true;
            const auto opcode = bits == 8 ? Opcode::Store8 : bits == 16 ? Opcode::Store16 :
                                bits == 32 ? Opcode::Store32 : Opcode::Store64;
            auto& save = out.instruction(opcode, {}, {old, expected_address}, {reg(old), reg(expected_address), imm(0)});
            save.may_store = save.has_side_effects = true;
            out.constant(status, 0);
            out.branch(done.id);
            if (!lse) function.blocks.push_back(std::move(success));
        }
        Instruction capture;
        capture.kind = machine::InstructionKind::Copy;
        capture.location = source.location;
        capture.inline_site = source.inline_site;
        capture.defs = source.defs;
        auto captured = cas ? status : old;
        captured.mode = source.defs.front().mode;
        capture.uses = {captured};
        done.instructions.insert(done.instructions.begin(), std::move(capture));
        const auto position = std::find(function.layout.begin(), function.layout.end(), before_id);
        std::vector<BlockId> layout;
        if (!cas || !lse) layout.push_back(loop.id);
        if (cas) {
            layout.push_back(write.id);
            if (!lse) layout.push_back(function.blocks.back().id);
            layout.push_back(failed.id);
        }
        layout.push_back(done.id);
        function.layout.insert(position + 1, layout.begin(), layout.end());
        if (!cas || !lse) function.blocks.push_back(std::move(loop));
        if (cas) {
            function.blocks.push_back(std::move(write));
            function.blocks.push_back(std::move(failed));
        }
        function.blocks.push_back(std::move(done));
        changed = true;
    }
    if (!changed) return;
    for (auto& block : function.blocks) block.predecessors.clear();
    for (const auto& block : function.blocks) for (auto target : block.successors) {
        const auto successor = std::find_if(function.blocks.begin(), function.blocks.end(),
            [&](const Block& value) { return value.id == target; });
        successor->predecessors.push_back(block.id);
    }
}

} // namespace cross::aarch64
