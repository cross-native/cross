// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/operands.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// Values that are only moved take the register bank of what moves
// them. A floating constant that only stores read is stored from a
// general register, which needs no FPU transfer; a load whose only
// reader reinterprets it in the other bank loads straight into that
// bank, and a store of a value reinterpreted from the other bank stores
// its source. At a size goal, floating constants that only one PHI
// reads merge as their bits in a general register, transferred once
// after the merge: each edge loads its constant's bits, where a delay
// slot can take it, instead of every constant needing a transfer and a
// register and every edge a copy.
bool MachineLowerer::select_floating_banks(machine::Function& function) {
    const auto virtual_id = [&](const machine::Register& value)
        -> std::optional<std::uint32_t> {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= function.virtual_registers.size()) {
            return std::nullopt;
        }
        return value.id;
    };
    const auto floating = [&](const machine::Register& value) {
        const auto id = virtual_id(value);
        return id && function.virtual_register_classes[*id] ==
            machine::VirtualRegisterClass::Floating;
    };
    const auto integer = [&](const machine::Register& value) {
        const auto id = virtual_id(value);
        return id && function.virtual_register_classes[*id] ==
            machine::VirtualRegisterClass::Integer;
    };
    // Only widths that fit a GPR can move into the integer bank.
    const auto pair = [&](const machine::Register& value) {
        return value.mode.bits > 64 ||
            (value.mode.bits > 32 &&
             !subtarget_.has_feature(Feature::Mips3));
    };
    // A value held whole by one register of either bank.
    const auto whole = [&](const machine::Register& value) {
        return (value.mode.bits == 32 || value.mode.bits == 64) &&
            !pair(value) && colorable_floating(subtarget_, value.mode.bits);
    };
    struct Site {
        std::size_t block{};
        std::size_t index{};
    };
    // Each value's definition, number of reads, and last reader.
    std::vector<std::optional<Site>> definition;
    std::vector<std::optional<Site>> reader;
    std::vector<unsigned> uses;
    const auto survey = [&] {
        const auto count = function.virtual_registers.size();
        definition.assign(count, std::nullopt);
        reader.assign(count, std::nullopt);
        uses.assign(count, 0U);
        for (std::size_t block = 0; block < function.blocks.size();
             ++block) {
            const auto& instructions = function.blocks[block].instructions;
            for (std::size_t index = 0; index < instructions.size();
                 ++index) {
                const auto& value = instructions[index];
                for (const auto& def : value.defs) {
                    if (const auto id = virtual_id(def)) {
                        definition[*id] = Site{block, index};
                    }
                }
                for (const auto* list : {&value.uses,
                                         &value.live_across_call}) {
                    for (const auto& use : *list) {
                        if (const auto id = virtual_id(use)) {
                            ++uses[*id];
                            reader[*id] = Site{block, index};
                        }
                    }
                }
            }
        }
    };
    const auto at = [&](const Site& site) -> machine::Instruction& {
        return function.blocks[site.block].instructions[site.index];
    };

    bool changed = false;
    // Values that only stores read can stay in their producer's bank.
    survey();
    std::vector<unsigned> stored(function.virtual_registers.size());
    std::vector<bool> volatile_store(stored.size());
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (const auto index = stored_value(value)) {
                if (const auto id = virtual_id(value.uses[*index])) {
                    ++stored[*id];
                    // Volatile accesses deliberately have no alias facts.
                    volatile_store[*id] = volatile_store[*id] || !value.memory;
                }
            }
        }
    }
    struct StoredPiece {
        machine::Register value;
        unsigned offset{};
    };
    std::vector<std::vector<StoredPiece>> split(stored.size());
    std::vector<std::optional<machine::Register>> retyped(
        function.virtual_registers.size());
    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            if (value.kind != machine::InstructionKind::Target ||
                value.defs.size() != 1 || !virtual_id(value.defs.front())) {
                continue;
            }
            const auto id = value.defs.front().id;
            if (uses[id] == 0 || stored[id] != uses[id]) continue;
            const auto opcode = decode_opcode(value.opcode);
            if (opcode == Opcode::Fptosi && !value.patch &&
                integer(value.defs.front()) &&
                value.defs.front().mode == machine::i32 &&
                value.uses.size() == 1 && floating(value.uses.front()) &&
                subtarget_.has_feature(Feature::Mips2)) {
                const auto replacement = create_floating_temporary(
                    function, value.location, "stored.word");
                value.opcode = Opcode::FtruncateInt;
                value.defs = {replacement};
                retyped[id] = replacement;
                changed = true;
                continue;
            }
            if (!floating(value.defs.front())) continue;
            if (opcode == Opcode::Fconstant) {
                if (!whole(value.defs.front())) continue;
            } else if (opcode == Opcode::Freinterpret && value.uses.size() == 2 &&
                       value.defs.front().mode.bits == 64 && !volatile_store[id] &&
                       std::all_of(value.uses.begin(), value.uses.end(), [&](auto word) {
                           return integer(word) && word.mode.bits == 32;
                       })) {
                const bool little = subtarget_.target().data_layout.byte_order == ByteOrder::Little;
                split[id] = {{value.uses[0], little ? 0U : 4U}, {value.uses[1], little ? 4U : 0U}};
                changed = true;
                continue;
            } else continue;
            const auto replacement = create_integer_temporary(
                function, value.defs.front().mode, value.location,
                "stored.bits");
            value.opcode = Opcode::Constant;
            value.defs = {replacement};
            retyped[id] = replacement;
            changed = true;
        }
    }
    if (changed) {
        for (auto& block : function.blocks) {
            std::vector<machine::Instruction> rewritten;
            for (auto& value : block.instructions) {
                const auto def = value.defs.size() == 1
                    ? virtual_id(value.defs.front()) : std::nullopt;
                if (def && *def < split.size() && !split[*def].empty()) {
                    continue;
                }
                const auto index = stored_value(value);
                const auto id = index ? virtual_id(value.uses[*index]) : std::nullopt;
                if (id && *id < split.size() && !split[*id].empty()) {
                    for (const auto& piece : split[*id]) {
                        auto store = value;
                        store.opcode = *other_bank(decode_opcode(value.opcode));
                        replace_store_use(store, *index, piece.value);
                        if (auto* slot = std::get_if<machine::StackSlotOperand>(&store.operands.front())) {
                            slot->offset += static_cast<std::int32_t>(piece.offset);
                            slot->mode = machine::i32;
                        } else if (auto* symbol = std::get_if<machine::SymbolOperand>(&store.operands.front())) {
                            symbol->addend += piece.offset;
                        } else if (auto* low = std::get_if<machine::SymbolOperand>(&store.operands.back())) {
                            low->addend += piece.offset;
                        } else if (auto* offset = std::get_if<machine::ImmediateOperand>(&store.operands.back())) {
                            offset->value += piece.offset;
                        } else {
                            store.operands.push_back(immediate_operand(piece.offset, 0, machine::i32));
                        }
                        if (store.memory) {
                            store.memory->address.offset += static_cast<std::int64_t>(piece.offset);
                            store.memory->size = 4;
                            if (store.memory->record_offset)
                                *store.memory->record_offset += piece.offset;
                        }
                        rewritten.push_back(std::move(store));
                    }
                    continue;
                }
                if (id && *id < retyped.size() && retyped[*id]) {
                    value.opcode = *other_bank(decode_opcode(value.opcode));
                    replace_store_use(value, *index, *retyped[*id]);
                }
                rewritten.push_back(std::move(value));
            }
            block.instructions = std::move(rewritten);
        }
    }

    // Reinterpretations between the banks next to a load or store.
    survey();
    std::vector<std::vector<bool>> erased(function.blocks.size());
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        erased[block].assign(function.blocks[block].instructions.size(),
                             false);
    }
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        auto& instructions = function.blocks[block].instructions;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            auto& reinterpret = instructions[index];
            if (reinterpret.kind != machine::InstructionKind::Target ||
                decode_opcode(reinterpret.opcode) != Opcode::Freinterpret ||
                reinterpret.uses.size() != 1 ||
                reinterpret.defs.size() != 1) {
                continue;
            }
            const auto source = reinterpret.uses.front();
            const auto target = reinterpret.defs.front();
            const auto source_id = virtual_id(source);
            const auto target_id = virtual_id(target);
            if (!source_id || !target_id || !whole(source) ||
                source.mode.bits != target.mode.bits ||
                floating(source) == floating(target) ||
                !(floating(source) || integer(source)) ||
                !(floating(target) || integer(target))) {
                continue;
            }
            // A load whose only reader is this reinterpretation.
            if (const auto site = definition[*source_id];
                site && uses[*source_id] == 1) {
                auto& load = at(*site);
                const auto opcode = other_bank(decode_opcode(load.opcode));
                if (load.kind == machine::InstructionKind::Target &&
                    load.may_load && !load.may_store &&
                    !load.has_side_effects && !load.patch &&
                    load.defs.size() == 1 && opcode &&
                    (*opcode == Opcode::Fload ||
                     *opcode == Opcode::FpointerLoad ||
                     *opcode == Opcode::FindexedLoad ||
                     *opcode == Opcode::FglobalLoad) ==
                        floating(target)) {
                    load.opcode = *opcode;
                    load.defs = {target};
                    erased[block][index] = true;
                    changed = true;
                    continue;
                }
            }
            // A store that is the only reader of this reinterpretation.
            if (uses[*target_id] != 1 || !reader[*target_id]) continue;
            auto& store = at(*reader[*target_id]);
            const auto stored_index = stored_value(store);
            if (!stored_index || store.uses[*stored_index] != target) {
                continue;
            }
            store.opcode = *other_bank(decode_opcode(store.opcode));
            replace_store_use(store, *stored_index, source);
            erased[block][index] = true;
            changed = true;
        }
    }
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        auto& instructions = function.blocks[block].instructions;
        std::size_t kept = 0;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            if (erased[block][index]) continue;
            if (kept != index) {
                instructions[kept] = std::move(instructions[index]);
            }
            ++kept;
        }
        instructions.resize(kept);
    }

    // PHIs of floating constants that nothing else reads.
    if (options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize) {
        survey();
        // Each block's transfers, which go behind its PHIs last: the
        // survey's positions hold until then.
        std::vector<std::vector<machine::Instruction>> transfers(function.blocks.size());
        for (std::size_t block = 0; block < function.blocks.size(); ++block) {
            for (auto& phi : function.blocks[block].instructions) {
                if (!phi_instruction(phi)) break;
                if (phi.defs.size() != 1 || !floating(phi.defs.front()) ||
                    !whole(phi.defs.front()) || phi.uses.empty()) {
                    continue;
                }
                std::unordered_map<std::uint32_t, unsigned> reads;
                for (const auto& use : phi.uses) {
                    if (const auto id = virtual_id(use)) ++reads[*id];
                }
                const bool constants = std::all_of(
                    phi.uses.begin(), phi.uses.end(),
                    [&](const machine::Register& use) {
                        const auto id = virtual_id(use);
                        if (!id || !definition[*id] ||
                            uses[*id] != reads[*id]) {
                            return false;
                        }
                        const auto& constant = at(*definition[*id]);
                        return constant.kind ==
                                   machine::InstructionKind::Target &&
                            decode_opcode(constant.opcode) ==
                                Opcode::Fconstant &&
                            constant.defs.size() == 1 &&
                            !constant.operands.empty() &&
                            constant.defs.front().mode ==
                                phi.defs.front().mode;
                    });
                if (!constants) continue;
                std::unordered_map<std::uint32_t, machine::Register> bits;
                for (const auto& [id, count] : reads) {
                    (void)count;
                    auto& constant = at(*definition[id]);
                    const auto replacement = create_integer_temporary(
                        function, constant.defs.front().mode,
                        constant.location, "phi.bits");
                    constant.opcode = Opcode::Constant;
                    constant.defs = {replacement};
                    bits.emplace(id, replacement);
                }
                for (auto& use : phi.uses) use = bits.at(use.id);
                for (auto& operand : phi.operands) {
                    auto* reg =
                        std::get_if<machine::RegisterOperand>(&operand);
                    if (reg && reg->value.kind ==
                                   machine::RegisterKind::Virtual &&
                        bits.contains(reg->value.id)) {
                        reg->value = bits.at(reg->value.id);
                    }
                }
                const auto merged = create_integer_temporary(
                    function, phi.defs.front().mode, phi.location,
                    "phi.bits");
                auto transfer = target_instruction(Opcode::Freinterpret,
                                                   phi.location);
                transfer.inline_site = phi.inline_site;
                transfer.uses = {merged};
                transfer.defs = {phi.defs.front()};
                phi.defs = {merged};
                transfers[block].push_back(std::move(transfer));
                changed = true;
            }
        }
        for (std::size_t block = 0; block < function.blocks.size(); ++block) {
            auto& instructions = function.blocks[block].instructions;
            instructions.insert(std::ranges::find_if_not(instructions, phi_instruction),
                                std::make_move_iterator(transfers[block].begin()),
                                std::make_move_iterator(transfers[block].end()));
        }
    }

    return changed;
}

bool MachineLowerer::select_value_banks(machine::Function& function) {
    if (!options_.machine_combine && !naked_) return false;
    bool changed = !naked_ && select_floating_banks(function);

    // An integer store of zero reads $zero, even with a constrained
    // register palette. A multi-register value still needs its pieces.
    std::vector<bool> zero(function.virtual_registers.size());
    for (const auto& block : function.blocks) for (const auto& value : block.instructions) {
        if (value.kind != machine::InstructionKind::Target || value.opcode != Opcode::Constant ||
            value.patch || value.defs.size() != 1 || value.operands.empty()) continue;
        const auto reg = value.defs.front();
        const auto* bits = std::get_if<machine::ImmediateOperand>(&value.operands.front());
        if (reg.kind == machine::RegisterKind::Virtual && reg.mode.bits <= subtarget_.integer_register_bits() &&
            bits && bits->value == 0 && bits->high == 0) zero[reg.id] = true;
    }
    for (auto& block : function.blocks) for (auto& value : block.instructions) {
        const auto index = stored_value(value);
        if (!index || (value.opcode != Opcode::Store && value.opcode != Opcode::PointerStore &&
                       value.opcode != Opcode::GlobalStore)) continue;
        const auto source = value.uses[*index];
        if (source.kind != machine::RegisterKind::Virtual || !zero[source.id]) continue;
        replace_store_use(value, *index, machine::Register::physical_register({0}, source.mode));
        changed = true;
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
