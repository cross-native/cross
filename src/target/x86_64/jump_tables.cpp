// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/jump_tables.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_liveness.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// A fixed-address small ELF image can name an object or table with
// a signed disp32 and no base.
bool absolute_indexed_address(const Subtarget& subtarget, const CompilerOptions& options) {
    return options.code_model == CodeModel::Small && !options.position_independent &&
        subtarget.object_format() == ObjectFormat::Elf;
}

JumpTableForm jump_table_form(const Subtarget& subtarget, const CompilerOptions& options) {
    if (!options.fold_memory_operands || !absolute_indexed_address(subtarget, options))
        return JumpTableForm::Relative;
    return options.optimize_for == OptimizationGoal::Speed ? JumpTableForm::Qword : JumpTableForm::Dword;
}

DispatchScratch dispatch_scratch(JumpTableForm form, const machine::JumpTable& table, unsigned bits, bool shared) {
    const bool wide_bias = bits == 64 && !std::in_range<std::int32_t>(static_cast<std::int64_t>(table.base));
    return {form == JumpTableForm::Relative || wide_bias, shared && (table.base || form != JumpTableForm::Qword)};
}

native::JumpTableCosts jump_table_costs(const Subtarget& subtarget, const CompilerOptions& options) {
    const auto latency = [&](std::string_view name) {
        const auto id = find_instruction_cost(subtarget.target(), name);
        return id ? subtarget.latency(*id) : 1U;
    };
    const auto check = subtarget.latency(Instruction::Cmpq) + latency("ja");
    const auto jump = latency("jmp");
    // Compare with an imm8 and a mix of short and near branches. The
    // table uses a RIP-relative LEA and signed word displacements.
    native::JumpTableCosts costs;
    costs.step = {subtarget.latency(Instruction::Cmpl) + latency("je"), 6};
    costs.range_check = {check, 6};
    costs.dispatch = {check + subtarget.latency(Instruction::Leaq) + cache_hit_latency +
                      latency("movslq") + subtarget.latency(Instruction::Addq) + jump,
                      6 + 7 + 4 + 3 + 2};
    costs.rebase = {subtarget.latency(Instruction::Subq), 4};
    costs.landing = {jump, 2};
    costs.entry_bytes = 4;
    if (const auto form = jump_table_form(subtarget, options); form != JumpTableForm::Relative) {
        const bool qword = form == JumpTableForm::Qword;
        costs.dispatch = {check + cache_hit_latency + jump, qword ? 6U + 7 : 6 + 7 + 2};
        costs.entry_bytes = qword ? 8 : 4;
    }
    costs.duplicated_copy_bytes = 3;
    costs.lookup = absolute_indexed_address(subtarget, options)
        ? native::SequenceCost{cache_hit_latency, 8}
        : native::SequenceCost{cache_hit_latency + subtarget.latency(Instruction::Leaq), 11};
    costs.bit_test = {subtarget.latency(Instruction::Shrl) + latency("andl"), 5};
    return costs;
}

void MachineLowerer::form_dense_jump_tables() {
    if (!options_.jump_tables ||
        options_.code_model != CodeModel::Small) {
        return;
    }
    // Prefer scratch registers that do not displace values kept
    // across calls or require new saves in the enclosing function.
    const auto* abi = abi_model(current_.abi);
    std::array<const RegisterView*, 2> scratch{};
    std::size_t count = 0;
    for (const bool clobbered : {true, false}) {
        for (const auto name : ordinary_integer_names) {
            const auto* view = find_register_view(name);
            if (!view || current_function_may_clobber(*view) != clobbered ||
                (abi && register_reserved(subtarget_.target(), options_, *abi, name))) continue;
            scratch[count++] = view;
            if (count == scratch.size()) break;
        }
        if (count == scratch.size()) break;
    }
    if (count < scratch.size()) return;
    native::JumpTablePolicy policy;
    policy.equality_branch = [](const machine::Block& block)
        -> std::optional<native::EqualityBranch> {
        const auto& terminator = block.instructions.back();
        if (terminator.kind !=
                machine::InstructionKind::ConditionalBranch ||
            terminator.operands.size() < 4 || terminator.patch) {
            return std::nullopt;
        }
        const auto* truth = std::get_if<machine::BlockOperand>(
            &terminator.operands[1]);
        const auto* falsity = std::get_if<machine::BlockOperand>(
            &terminator.operands[2]);
        const machine::ImmediateOperand* constant = nullptr;
        std::vector<std::size_t> test;
        if (terminator.condition_predicate == Opcode::CmpEqImm &&
            terminator.uses.size() == 1) {
            constant = std::get_if<machine::ImmediateOperand>(&terminator.operands.back());
        } else if (terminator.condition_predicate == Opcode::CmpEq &&
                   terminator.uses.size() == 2 && block.instructions.size() >= 2) {
            // The compare has no imm64 form. Include the materialized
            // right operand in the test. The planner checks its users
            // before removing it.
            const auto index = block.instructions.size() - 2;
            const auto& value = block.instructions[index];
            const auto right = terminator.uses.back();
            if (value.opcode == Opcode::Constant && !value.patch &&
                !value.has_side_effects && value.defs.size() == 1 &&
                right.kind == machine::RegisterKind::Virtual &&
                value.defs.front() == right && right != terminator.uses.front() &&
                right.mode.bits == 64 && value.operands.size() == 1) {
                constant = std::get_if<machine::ImmediateOperand>(&value.operands.front());
                test.push_back(index);
            }
        }
        if (!truth || !falsity || !constant || constant->high != 0) {
            return std::nullopt;
        }
        const auto selector = terminator.uses.front();
        const auto bits = selector.mode.bits;
        return native::EqualityBranch{
            selector,
            bits >= 64 ? constant->value
                       : constant->value &
                             ((std::uint64_t{1} << bits) - 1U),
            truth->target, falsity->target, std::move(test)};
    };
    policy.emits_nothing = [](const machine::Instruction& instruction) {
        return instruction.kind == machine::InstructionKind::Target &&
            (instruction.opcode == Opcode::LifetimeStart ||
             instruction.opcode == Opcode::LifetimeEnd ||
             instruction.opcode == Opcode::IntrinsicNoop);
    };
    policy.is_phi = [](const machine::Instruction& instruction) {
        return instruction.opcode == Opcode::Phi ||
            instruction.opcode == Opcode::Fphi ||
            instruction.opcode == Opcode::Vphi;
    };
    policy.is_addressable = [&](machine::BlockId block) {
        return source_ && std::any_of(
            source_->labels.begin(), source_->labels.end(),
            [&](const mir::ManagedLabel& label) {
                return label.block.value == block.value;
            });
    };
    // A mask in the ladder's first block bounds the selector.
    policy.selector_maximum = [](const machine::Block& root,
                                 machine::Register selector)
        -> std::optional<std::uint64_t> {
        const auto definition = std::find_if(
            root.instructions.begin(), root.instructions.end() - 1,
            [&](const machine::Instruction& instruction) {
                return instruction.defs.size() == 1 &&
                       instruction.defs.front() == selector;
            });
        if (definition == root.instructions.end() - 1 ||
            definition->opcode != Opcode::AndImm ||
            definition->operands.empty()) {
            return std::nullopt;
        }
        const auto* mask = std::get_if<machine::ImmediateOperand>(
            &definition->operands.back());
        if (!mask || mask->high != 0) return std::nullopt;
        return mask->value;
    };
    policy.goal = options_.optimize_for;
    policy.costs = jump_table_costs(subtarget_, options_);
    if (!native::form_jump_tables(current_, policy)) return;

    // A selector used only by this jump may still be live around
    // a backedge. Only a dead selector can hold the table offset.
    const auto paths = machine::save_paths(current_);
    const auto live = native::virtual_liveness(current_, policy.is_phi);
    for (auto& block : current_.blocks) {
        if (block.instructions.empty()) continue;
        auto& jump = block.instructions.back();
        const auto table = native::jump_table_index(jump);
        if (!table || !jump.clobbers.empty()) continue;
        const auto selector = jump.uses.front();
        const auto clobber = [&](const RegisterView& view) {
            jump.clobbers.push_back(machine::Register::physical_register(
                {view.storage_id}, machine::i64));
            if (paths.contains(block.id) && !current_function_may_clobber(view))
                add_preserved_storage(view.storage_id);
        };
        const bool shared = selector.kind != machine::RegisterKind::Virtual ||
            live.blocks[live.index(block.id)].out.contains(selector.id);
        const auto needs = dispatch_scratch(jump_table_form(subtarget_, options_),
                                            current_.jump_tables[*table], selector.mode.bits, shared);
        if (needs.base) clobber(*scratch[0]);
        if (needs.copy) clobber(*scratch[needs.base]);
    }
}

void AssemblyEmitter::emit_jump_tables(const machine::Function& function, bool in_code) {
    const auto form = jump_table_form(processor(), options_);
    if (!emitted_tables_.empty()) output_ << (form == JumpTableForm::Qword ? ".p2align 3\n" : ".p2align 2\n");
    for (const auto index : emitted_tables_) {
        const auto label = jump_table_label(function, index);
        if (in_code) output_ << ".data_region jt32\n";
        output_ << label << ":\n";
        for (const auto target : function.jump_tables[index].entries)
            output_ << (form == JumpTableForm::Qword ? "\t.quad " : "\t.long ") << block_label(function, target)
                    << (form == JumpTableForm::Relative ? "-" + label : std::string{}) << '\n';
        if (in_code) output_ << ".end_data_region\n";
    }
}

} // namespace cross::x86_64
