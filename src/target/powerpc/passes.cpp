// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/passes.hpp"

#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_transform.hpp"
#include "target/powerpc/machine.hpp"

#include <algorithm>

namespace cross::powerpc {

std::string table_label(const hir::Module& module, const machine::Function& function, std::size_t index) {
    return ".Lcross.ppc." + hir::label_stem(module.function(function.source)) + ".jump.table." + std::to_string(index);
}

namespace {

using machine::InstructionKind;
using native::block_operand;
using native::immediate_operand;
using native::register_operand;

std::optional<native::EqualityBranch> equality_branch(const machine::Block& block) {
    const auto& code = block.instructions;
    if (code.size() < 2 || code.back().kind != InstructionKind::ConditionalBranch) return {};
    const auto& cmp = code[code.size() - 2];
    if ((cmp.opcode != Opcode::Cmpwi && cmp.opcode != Opcode::Cmplwi) || cmp.uses[0].mode.bits != 32 ||
        cmp.uses[0].kind != machine::RegisterKind::Virtual) return {};
    const auto& operands = code.back().operands;
    const auto condition = std::get<machine::ImmediateOperand>(operands[0]).value;
    if ((condition & 3) != 2) return {};
    const auto yes = std::get<machine::BlockOperand>(operands[condition == 2 ? 1 : 2]).target;
    const auto no = std::get<machine::BlockOperand>(operands[condition == 2 ? 2 : 1]).target;
    const auto n = std::get<machine::ImmediateOperand>(cmp.operands[1]).value;
    return native::EqualityBranch{cmp.uses[0], static_cast<std::uint32_t>(n), yes, no, {code.size() - 2}};
}

// The range check and the indirect jump have different successors. The
// shared pass has already split off landing blocks for edges with PHIs.
void expand_table(machine::Function& f, const hir::Module& module, std::size_t at, std::size_t index) {
    const auto& table = f.jump_tables[index];
    auto& head = f.blocks[at];
    auto dispatch = std::move(head.instructions.back());
    head.instructions.pop_back();
    const auto selector = dispatch.uses.front();
    auto* block = &head;
    const auto make = [&](Opcode op, machine::Register to, std::initializer_list<machine::Register> uses,
                          std::initializer_list<machine::Operand> operands) -> machine::Instruction& {
        auto& i = block->instructions.emplace_back();
        i.opcode = op;
        i.location = dispatch.location;
        i.inline_site = dispatch.inline_site;
        i.defs = {to};
        i.uses = uses;
        i.operands = operands;
        return i;
    };
    const auto temp = [&] { return native::clone_register(f, selector); };
    auto key = selector;
    if (table.base) {
        key = temp();
        const auto delta = static_cast<std::int32_t>(-table.base);
        if (fits(delta)) {
            make(Opcode::Addi, key, {selector},
                 {register_operand(selector), immediate_operand(static_cast<std::uint64_t>(delta))});
        } else {
            const auto base = temp();
            make(Opcode::MovImmediate, base, {}, {immediate_operand(table.base)});
            make(Opcode::Sub, key, {selector, base}, {register_operand(selector), register_operand(base)});
        }
    }
    std::vector<machine::BlockId> destinations;
    for (auto entry : table.entries)
        if (std::ranges::find(destinations, entry) == destinations.end()) destinations.push_back(entry);
    if (table.bounded) {
        const auto bound = temp();
        make(Opcode::MovImmediate, bound, {}, {immediate_operand(table.entries.size())});
        make(Opcode::Cmplw, cr(), {key, bound}, {register_operand(key), register_operand(bound)});
        machine::Block body;
        body.id = {static_cast<unsigned>(f.blocks.size())};
        body.location = head.location;
        body.reachable = true;
        body.predecessors = {head.id};
        body.successors = destinations;
        for (auto id : destinations) {
            auto& preds = f.blocks[id.value].predecessors;
            if (id == table.fallback) preds.push_back(body.id);
            else std::ranges::replace(preds, head.id, body.id);
        }
        auto& check = head.instructions.emplace_back();
        check.kind = InstructionKind::ConditionalBranch;
        check.location = dispatch.location;
        check.uses = {cr()};
        check.operands = {immediate_operand(4), block_operand(table.fallback.value), block_operand(body.id.value)};
        head.successors = {table.fallback, body.id};
        f.layout.insert(std::ranges::find(f.layout, head.id) + 1, body.id);
        block = &f.blocks.emplace_back(std::move(body));
    }
    machine::SymbolOperand symbol;
    symbol.name = table_label(module, f, index);
    symbol.jump_table = static_cast<unsigned>(index);
    const auto high = temp();
    const auto base = temp();
    const auto offset = temp();
    const auto entry = temp();
    make(Opcode::Lis, high, {}, {symbol});
    make(Opcode::Addi, base, {high}, {register_operand(high), symbol});
    make(Opcode::Rlwinm, offset, {key},
         {register_operand(key), immediate_operand(2), immediate_operand(0), immediate_operand(29)});
    make(Opcode::Lwz, entry, {base, offset}, {register_operand(base), register_operand(offset)}).may_load = true;
    make(Opcode::Mtctr, hard(ctr), {entry}, {register_operand(entry)});
    dispatch.uses = {hard(ctr)};
    dispatch.operands = {register_operand(hard(ctr))};
    for (auto id : destinations) dispatch.operands.push_back(block_operand(id.value));
    block->instructions.push_back(std::move(dispatch));
}

enum class Pass {
    PropagateCopies, EliminateRedundantExpressions, EliminateRedundantLoads, EliminateDeadDefinitions, FormJumpTables
};
using Stage = native::MachineStage;
constexpr native::MachinePassInfo pass_infos[] = {
    {Pass::PropagateCopies, Stage::Canonicalization, "propagate-copies"},
    {Pass::EliminateRedundantExpressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::EliminateRedundantLoads, Stage::Canonicalization, "eliminate-redundant-loads"},
    {Pass::EliminateDeadDefinitions, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::FormJumpTables, Stage::ControlFlow, "form-jump-tables"},
};

} // namespace

std::span<const native::MachinePassInfo> selected_passes() { return pass_infos; }

void optimize_selected(native::FunctionLowering& lowering) {
    const auto& options = lowering.options;
    auto& function = lowering.selected.function;
    native::MachineFunctionPassManager passes;
    passes.add(pass_infos[0], [&](machine::Function& f) {
        return options.cprop_registers && native::propagate_word_copies(f, Opcode::Phi);
    });
    const auto pure = [](const machine::Instruction& i) {
        const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
        return i.kind == machine::InstructionKind::Target && i.opcode != Opcode::Phi && !i.has_side_effects &&
               !i.may_store && i.defs.size() == 1 && virt(i.defs[0]) && i.clobbers.empty() &&
               std::ranges::all_of(i.uses, virt);
    };
    passes.add(pass_infos[1], [&](machine::Function& f) {
        return options.machine_cse && native::eliminate_redundant_expressions(f, [&](const auto& i) {
            return !i.may_load && pure(i);
        });
    });
    passes.add(pass_infos[2], [&](machine::Function& f) {
        return options.machine_cse && native::eliminate_redundant_loads(f, [&](const auto& i) {
            return i.may_load && pure(i);
        });
    });
    passes.add(pass_infos[3], [&](machine::Function& f) {
        return options.register_allocation && native::eliminate_dead_definitions(f, {}, true);
    });
    passes.add(pass_infos[4], [&](machine::Function& f) {
        if (!options.jump_tables || lowering.entity.naked) return false;
        native::JumpTablePolicy policy;
        policy.goal = options.optimize_for;
        policy.costs = table_costs();
        policy.equality_branch = equality_branch;
        policy.is_phi = [](const auto& i) { return i.opcode == Opcode::Phi; };
        policy.is_addressable = [&](auto id) {
            return std::ranges::any_of(f.labels, [&](const auto& label) { return label.block == id; });
        };
        if (!native::form_jump_tables(f, policy)) return false;
        for (std::size_t at = 0; at < f.blocks.size(); ++at) {
            const auto& code = f.blocks[at].instructions;
            if (code.empty()) continue;
            if (auto table = native::jump_table_index(code.back())) expand_table(f, lowering.module, at, *table);
        }
        return true;
    });
    (void)passes.run(function, lowering.printer);

    // A zero RA field substitutes zero for r0. Constrain only that input.
    for (auto& block : function.blocks) for (auto& i : block.instructions) {
        const auto op = decode_opcode(i.opcode);
        if (op != Opcode::Addi && op != Opcode::Addis && op != Opcode::PatchLoad && !memory(op)) continue;
        const std::uint16_t base = i.may_store ? 1 : 0;
        if (base >= i.uses.size()) continue;
        using C = machine::OperandConstraint;
        i.constraints.push_back({C::Role::Use, base, C::Kind::Subset, 1, {}});
    }
}

void optimize_allocated(machine::Function& function, const CompilerOptions& options) {
    if (!options.register_allocation) return;
    if (options.reorder_blocks) (void)native::schedule_block_layout(function, options.optimize_for);
}

} // namespace cross::powerpc
