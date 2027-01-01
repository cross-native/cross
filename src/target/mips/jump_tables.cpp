// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/jump_tables.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mips {

// What a jump table costs against the ladder it replaces. A ladder
// test is the constant and BNE, whose delay slot takes the next test's
// constant. The dispatch is SLTIU and BEQ, whose delay slot takes the
// table's high part; SLL, ADDU, the entry's load, and JR and its delay
// slot; under PIC the GOT page load and the add of $gp,
// and under the large code model the whole address and a doubleword
// entry. Without load interlocks the load delays JR by one instruction.
native::JumpTableCosts jump_table_costs(
    const Subtarget& subtarget, const CompilerOptions& options, unsigned address_bits) {
    using mips::Instruction;
    const bool wide = address_bits > 32;
    const bool gp_relative = pic_model(subtarget, options) == PicModel::Pic;
    const bool large = wide && options.code_model == CodeModel::Large;
    const auto cost = [&](std::initializer_list<Instruction> instructions) {
        native::SequenceCost result;
        for (const auto instruction : instructions) {
            result.cycles += subtarget.latency(instruction);
            result.bytes += 4;
        }
        return result;
    };
    const auto add = wide ? Instruction::Daddu : Instruction::Addu;
    const auto shift = wide ? Instruction::Dsll : Instruction::Sll;
    native::JumpTableCosts costs;
    costs.step = cost({Instruction::Addiu, Instruction::Bne});
    costs.range_check = cost({Instruction::Sltiu, Instruction::Beq});
    native::SequenceCost address;
    if (gp_relative) {
        address = cost({wide ? Instruction::Ld : Instruction::Lw,
                        Instruction::Lw, add});
    } else if (large) {
        address = cost({Instruction::Lui, Instruction::Daddiu, Instruction::Dsll,
                        Instruction::Daddiu, Instruction::Dsll, Instruction::Daddiu,
                        Instruction::Ld});
    } else {
        address = cost({Instruction::Lui, Instruction::Lw});
    }
    const auto rest = cost({shift, add, Instruction::Jr, Instruction::Sll});
    const auto delay = subtarget.has_feature(Feature::LoadInterlocks)
        ? native::SequenceCost{} : cost({Instruction::Sll});
    costs.dispatch = {costs.range_check.cycles + address.cycles + rest.cycles + delay.cycles,
                      costs.range_check.bytes + address.bytes + rest.bytes + delay.bytes};
    costs.rebase = cost({Instruction::Addiu});
    costs.landing = cost({Instruction::B, Instruction::Sll});
    costs.entry_bytes = large && !gp_relative ? 8U : 4U;
    costs.lookup = {address.cycles + subtarget.latency(add) + subtarget.latency(shift),
                    address.bytes + 8};
    costs.bit_test = cost({Instruction::Srlv, Instruction::Andi});
    return costs;
}

namespace detail {

// The assembler label of a function's jump table, which its dispatch
// addresses and the emitter defines.
std::string jump_table_label(const hir::Module& module,
                             const machine::Function& function,
                             std::size_t index) {
    return ".Lcross.mips." + hir::label_stem(module.function(function.source)) +
           ".jump.table." + std::to_string(index);
}

// The first selected data base that admits compiler constants as large as
// a jump table, whose sections then hold it.
const DataBaseOptions* jump_table_data_base(const CompilerOptions& options,
                                            std::uint64_t bytes) {
    for (const auto& base : options.data_bases) {
        if (base.literal && base.max_size >= bytes) return &base;
    }
    return nullptr;
}

// Ladders of equality branches on one register become jump tables
// where that pays (native::form_jump_tables), and each table dispatch
// then becomes explicit instructions (expand_jump_table).
bool MachineLowerer::form_jump_tables(machine::Function& function) {
    if (!options_.jump_tables || naked_) return false;
    // The constants and the simple definitions that bound a selector.
    struct Definition {
        Opcode opcode{};
        std::optional<std::uint64_t> immediate;
        unsigned operand_bits{};
    };
    std::unordered_map<std::uint32_t, Definition> definitions;
    std::vector<unsigned> readers(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            for (const auto use : value.uses) {
                if (use.kind == machine::RegisterKind::Virtual && use.id < readers.size()) {
                    ++readers[use.id];
                }
            }
            if (value.kind != machine::InstructionKind::Target || value.defs.size() != 1 ||
                value.defs.front().kind != machine::RegisterKind::Virtual) {
                continue;
            }
            Definition definition{decode_opcode(value.opcode), {},
                                  value.uses.empty() ? 0U : value.uses.front().mode.bits};
            if (!value.operands.empty()) {
                if (const auto* immediate =
                        std::get_if<machine::ImmediateOperand>(&value.operands.back());
                    immediate && immediate->high == 0) {
                    definition.immediate = immediate->value;
                }
            }
            definitions.emplace(value.defs.front().id, definition);
        }
    }
    const auto constant = [&](machine::Register value) -> std::optional<std::uint64_t> {
        if (value.kind != machine::RegisterKind::Virtual) return std::nullopt;
        const auto found = definitions.find(value.id);
        if (found == definitions.end() || found->second.opcode != Opcode::Constant) {
            return std::nullopt;
        }
        return found->second.immediate;
    };
    native::JumpTablePolicy policy;
    policy.equality_branch = [&](const machine::Block& block)
        -> std::optional<native::EqualityBranch> {
        const auto& branch = block.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.operands.size() < 3) {
            return std::nullopt;
        }
        const auto* truth = std::get_if<machine::BlockOperand>(&branch.operands[1]);
        const auto* falsity = std::get_if<machine::BlockOperand>(&branch.operands[2]);
        if (!truth || !falsity) return std::nullopt;
        native::EqualityBranch result;
        Opcode predicate{};
        const std::vector<machine::Register>* compared = nullptr;
        const machine::ImmediateOperand* immediate = nullptr;
        if (!branch.condition_predicate.empty()) {
            predicate = decode_opcode(branch.condition_predicate);
            compared = &branch.uses;
            immediate = branch.operands.size() == 4
                ? std::get_if<machine::ImmediateOperand>(&branch.operands[3]) : nullptr;
        } else if (branch.uses.size() == 1) {
            for (std::size_t index = 0; index + 1 < block.instructions.size(); ++index) {
                const auto& comparison = block.instructions[index];
                if (comparison.defs.size() != 1 ||
                    comparison.defs.front() != branch.uses.front()) {
                    continue;
                }
                if (comparison.kind != machine::InstructionKind::Target ||
                    comparison.has_side_effects) {
                    return std::nullopt;
                }
                predicate = decode_opcode(comparison.opcode);
                compared = &comparison.uses;
                immediate = comparison.operands.size() == 2
                    ? std::get_if<machine::ImmediateOperand>(&comparison.operands[1])
                    : nullptr;
                result.test.push_back(index);
                break;
            }
        }
        if (!compared || (predicate != Opcode::CmpEq && predicate != Opcode::CmpNe)) {
            return std::nullopt;
        }
        std::uint64_t value{};
        if (immediate) {
            if (compared->size() != 1 || immediate->high != 0) return std::nullopt;
            result.selector = compared->front();
            value = immediate->value;
        } else {
            if (compared->size() != 2) return std::nullopt;
            auto materialized = (*compared)[1];
            result.selector = (*compared)[0];
            auto known = constant(materialized);
            if (!known) {
                std::swap(materialized, result.selector);
                known = constant(materialized);
            }
            if (!known) return std::nullopt;
            value = *known;
            // Its materialization in this block goes with the test.
            for (std::size_t index = 0; index + 1 < block.instructions.size(); ++index) {
                const auto& definition = block.instructions[index];
                if (definition.defs.size() == 1 && definition.defs.front() == materialized) {
                    result.test.push_back(index);
                }
            }
        }
        // So does a constant that nothing reads, which a comparison
        // with zero leaves behind.
        for (std::size_t index = 0; index + 1 < block.instructions.size(); ++index) {
            const auto& unread = block.instructions[index];
            if (decode_opcode(unread.opcode) == Opcode::Constant && unread.defs.size() == 1 &&
                unread.defs.front().kind == machine::RegisterKind::Virtual &&
                unread.defs.front().id < readers.size() && readers[unread.defs.front().id] == 0 &&
                std::find(result.test.begin(), result.test.end(), index) == result.test.end()) {
                result.test.push_back(index);
            }
        }
        const auto bits = result.selector.mode.bits;
        if (result.selector.kind != machine::RegisterKind::Virtual ||
            (bits != 32 && bits != 64) ||
            (bits == 64 && !subtarget_.has_feature(Feature::Mips3))) {
            return std::nullopt;
        }
        result.value = bits == 64 ? value : value & 0xffffffffU;
        const bool equal = predicate == Opcode::CmpEq;
        result.truth = equal ? truth->target : falsity->target;
        result.falsity = equal ? falsity->target : truth->target;
        return result;
    };
    policy.emits_nothing = [](const machine::Instruction& value) {
        const auto opcode = decode_opcode(value.opcode);
        return value.kind == machine::InstructionKind::Target &&
               (opcode == Opcode::LifetimeStart || opcode == Opcode::LifetimeEnd ||
                opcode == Opcode::IntrinsicNoop);
    };
    policy.is_phi = phi_instruction;
    policy.is_addressable = [&](machine::BlockId block) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const machine::Function::LocalLabel& label) {
                               return label.block == block;
                           });
    };
    // A mask, a zero extension, or a right shift bounds a selector.
    policy.selector_maximum = [&](const machine::Block&, machine::Register selector)
        -> std::optional<std::uint64_t> {
        const auto found = definitions.find(selector.id);
        if (selector.kind != machine::RegisterKind::Virtual ||
            found == definitions.end()) {
            return std::nullopt;
        }
        const auto& definition = found->second;
        const auto ones = [](unsigned bits) {
            return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
        };
        switch (definition.opcode) {
        case Opcode::And: return definition.immediate;
        case Opcode::Zext:
            if (definition.operand_bits == 0 || definition.operand_bits >= selector.mode.bits) {
                return std::nullopt;
            }
            return ones(definition.operand_bits);
        case Opcode::ShrU:
            if (!definition.immediate || *definition.immediate == 0 ||
                *definition.immediate >= definition.operand_bits) {
                return std::nullopt;
            }
            return ones(definition.operand_bits - static_cast<unsigned>(*definition.immediate));
        default: return std::nullopt;
        }
    };
    policy.goal = options_.optimize_for;
    policy.costs = jump_table_costs(subtarget_, options_, hir_.address_bits);
    policy.max_padded_entries_per_case = 2;
    if (!native::form_jump_tables(function, policy)) return false;
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        if (function.blocks[index].instructions.empty()) continue;
        if (const auto table =
                native::jump_table_index(function.blocks[index].instructions.back())) {
            expand_jump_table(function, index, *table);
        }
    }
    return true;
}

// A table dispatch becomes a range check in its block, an unsigned
// comparison of the rebased selector that branches to the fallback,
// and in a block of its own the load of the entry at the scaled index
// and JR. The table's address is a `lui %hi`, placed before the check
// where it can fill the branch's delay slot, and the load's `%lo`;
// under PIC the base is the GOT page and the load applies its offset.
// The .gpword entries are relative to _gp and add $gp. Under the large
// code model the base is the whole
// address. Entries are words, which LW sign-extends to the sym32
// addresses of 64-bit code, except under the large code model. A
// table without a range check dispatches in its block.
void MachineLowerer::expand_jump_table(machine::Function& function, std::size_t block_index,
                       std::size_t table_index) {
    const auto table = function.jump_tables[table_index];
    auto dispatch = std::move(function.blocks[block_index].instructions.back());
    function.blocks[block_index].instructions.pop_back();
    const auto root = function.blocks[block_index].id;
    const auto selector = dispatch.uses.front();
    const auto location = dispatch.location;
    const machine::IntegerMode address_mode{static_cast<std::uint16_t>(hir_.address_bits)};
    const bool gp_relative = pic_ == PicModel::Pic;
    const bool large = hir_.address_bits > 32 && options_.code_model == CodeModel::Large;
    const bool absolute = !gp_relative && !large;
    const unsigned entry_bits = large && !gp_relative ? 64U : 32U;
    const auto make = [&](Opcode opcode, std::vector<machine::Operand> operands,
                          std::vector<machine::Register> uses,
                          std::optional<machine::Register> definition) {
        auto result = target_instruction(opcode, location);
        result.inline_site = dispatch.inline_site;
        result.operands = std::move(operands);
        result.uses = std::move(uses);
        if (definition) result.defs = {*definition};
        return result;
    };
    std::vector<machine::Instruction> head;
    auto index = selector;
    if (table.base != 0) {
        const auto bits = selector.mode.bits;
        const auto mask = bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
        const auto negated = (std::uint64_t{0} - table.base) & mask;
        const auto offset = bits >= 64 || ((negated >> (bits - 1U)) & 1U) == 0
            ? static_cast<std::int64_t>(negated)
            : static_cast<std::int64_t>(negated | ~mask);
        index = create_integer_temporary(function, selector.mode, location, "jump.index");
        if (offset >= -32768 && offset <= 32767) {
            head.push_back(make(Opcode::Add,
                                {register_operand(selector),
                                 machine::ImmediateOperand{static_cast<std::uint64_t>(offset),
                                                           0, selector.mode, true}},
                                {selector}, index));
        } else {
            const auto base =
                create_integer_temporary(function, selector.mode, location, "jump.base");
            head.push_back(make(Opcode::Constant,
                                {machine::ImmediateOperand{table.base, 0, selector.mode, false}},
                                {}, base));
            head.push_back(make(Opcode::Sub,
                                {register_operand(selector), register_operand(base)},
                                {selector, base}, index));
        }
    }
    machine::SymbolOperand symbol;
    symbol.name = jump_table_label(hir_, function, table_index);
    symbol.jump_table = static_cast<std::uint32_t>(table_index);
    // A table in a data base is one load off its register: `%gp_rel`.
    const auto* data_base =
        absolute ? jump_table_data_base(options_, table.entries.size() * entry_bits / 8U)
                 : nullptr;
    auto base = data_base
        ? machine::Register::physical_register(*gpr_id(data_base->base), address_mode)
        : create_integer_temporary(function, address_mode, location, "jump.table");
    if (absolute && !data_base) head.push_back(make(Opcode::GlobalHigh, {symbol}, {}, base));

    std::vector<machine::BlockId> destinations;
    for (const auto entry : table.entries) {
        if (std::find(destinations.begin(), destinations.end(), entry) == destinations.end()) {
            destinations.push_back(entry);
        }
    }
    auto dispatch_index = block_index;
    if (table.bounded) {
        const machine::BlockId dispatch_id{static_cast<std::uint32_t>(function.blocks.size())};
        const auto entries = static_cast<std::uint64_t>(table.entries.size());
        machine::Instruction check;
        check.kind = machine::InstructionKind::ConditionalBranch;
        check.location = location;
        check.inline_site = dispatch.inline_site;
        check.condition_predicate = Opcode::CmpUlt;
        check.operands = {register_operand(index), block_operand(dispatch_id),
                          block_operand(table.fallback)};
        check.uses = {index};
        if (entries <= 32767) {
            check.operands.push_back(machine::ImmediateOperand{entries, 0, index.mode, false});
        } else {
            const auto limit =
                create_integer_temporary(function, index.mode, location, "jump.limit");
            head.push_back(make(Opcode::Constant,
                                {machine::ImmediateOperand{entries, 0, index.mode, false}},
                                {}, limit));
            check.uses.push_back(limit);
        }
        head.push_back(std::move(check));
        machine::Block block;
        block.id = dispatch_id;
        block.location = function.blocks[block_index].location;
        block.label = "jump.dispatch." + std::to_string(dispatch_id.value);
        block.reachable = true;
        block.predecessors = {root};
        block.successors = destinations;
        for (const auto destination : destinations) {
            auto& predecessors = function.blocks[destination.value].predecessors;
            if (destination == table.fallback) {
                predecessors.push_back(dispatch_id);
            } else {
                std::replace(predecessors.begin(), predecessors.end(), root, dispatch_id);
            }
        }
        function.blocks[block_index].successors = {dispatch_id, table.fallback};
        function.blocks.push_back(std::move(block));
        const auto at = std::find(function.layout.begin(), function.layout.end(), root);
        if (at != function.layout.end()) function.layout.insert(at + 1, dispatch_id);
        dispatch_index = function.blocks.size() - 1;
    }
    auto& root_block = function.blocks[block_index];
    for (auto& instruction : head) root_block.instructions.push_back(std::move(instruction));

    std::vector<machine::Instruction> body;
    const auto scaled = create_integer_temporary(function, index.mode, location, "jump.offset");
    body.push_back(make(Opcode::Shl,
                        {register_operand(index),
                         machine::ImmediateOperand{entry_bits == 64 ? 3U : 2U, 0, machine::i32, false}},
                        {index}, scaled));
    if (!absolute) body.push_back(make(Opcode::GlobalAddress, {symbol}, {}, base));
    const auto address = create_integer_temporary(function, address_mode, location, "jump.entry");
    body.push_back(make(Opcode::Add, {register_operand(base), register_operand(scaled)},
                        {base, scaled}, address));
    auto target = create_integer_temporary(
        function, machine::IntegerMode{static_cast<std::uint16_t>(entry_bits)}, location,
        "jump.target");
    auto load = make(Opcode::PointerLoadSigned,
                     {register_operand(address),
                      absolute || gp_relative ? machine::Operand{symbol}
                               : machine::Operand{machine::ImmediateOperand{0, 0, machine::i32, true}}},
                     {address}, target);
    load.may_load = true;
    body.push_back(std::move(load));
    if (gp_relative) {
        const auto relative = target;
        target = create_integer_temporary(function, address_mode, location, "jump.target");
        const auto gp = machine::Register::physical_register(*gpr_id("gp"), address_mode);
        body.push_back(make(Opcode::Add, {register_operand(gp), register_operand(relative)},
                            {gp, relative}, target));
    }
    machine::Instruction jump;
    jump.kind = machine::InstructionKind::IndirectBranch;
    jump.exhaustive_targets = dispatch.exhaustive_targets;
    jump.location = location;
    jump.inline_site = dispatch.inline_site;
    jump.operands.push_back(register_operand(target));
    jump.uses = {target};
    for (const auto destination : destinations) {
        jump.operands.push_back(block_operand(destination));
    }
    body.push_back(std::move(jump));
    auto& dispatch_block = function.blocks[dispatch_index];
    for (auto& instruction : body) dispatch_block.instructions.push_back(std::move(instruction));
}

} // namespace detail

} // namespace cross::mips
