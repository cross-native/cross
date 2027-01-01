// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_verifier.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"
#include "target/mips/scratch_registers.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

bool MachineLowerer::resolve_registry_ties(machine::Function& function) {
    std::vector<unsigned> reads;
    const auto used_once = [&](machine::Register source) {
        if (source.kind != machine::RegisterKind::Virtual) return false;
        if (reads.empty()) {
            reads.resize(function.virtual_registers.size());
            machine::for_each_instruction(function, [&](const machine::Instruction& op) {
                for (auto use : op.uses)
                    if (use.kind == machine::RegisterKind::Virtual) ++reads[use.id];
            });
        }
        return reads[source.id] == 1;
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            auto& value = block.instructions[i];
            if (value.ties.empty()) continue;
            const auto tie = value.ties.front();
            const auto dst = value.defs[tie.definition], src = value.uses[tie.use];
            const auto unit = [&](machine::Register r) {
                return r.kind == machine::RegisterKind::Physical ? machine::PhysicalRegisterId{r.id}
                                                                 : *machine::storage_register(function, r.id);
            };
            const auto* prior = i ? &block.instructions[i - 1] : nullptr;
            const bool prepared = prior && prior->kind == machine::InstructionKind::Copy &&
                prior->defs.size() == 1 && prior->defs.front() == src && prior->uses.size() == 1 &&
                prior->operands.empty() && !prior->source_parameter && !prior->frame_effect;
            const bool matched = unit(dst) == unit(src);
            // A fully coalesced staging copy writes no architectural
            // state. Keep its source live through the tied operation
            // so DWARF can describe the value up to the actual write.
            if (matched && (!prepared || unit(prior->uses.front()) != unit(src))) continue;
            const auto work = machine::Register::physical_register(unit(dst), dst.mode);
            const auto& form = subtarget_.target().instructions.at(
                std::get<machine::ImmediateOperand>(value.operands.front()).value);
            std::size_t pos = 1;
            for (const auto& field : form.operands) {
                if (field.role == InstructionOperandRole::InOut && field.allow_register) break;
                pos += field.allow_memory ? 2 : 1;
            }
            if (matched) {
                value.uses[tie.use] = prior->uses.front();
                value.operands[pos + 1] = machine::RegisterOperand{prior->uses.front()};
                changed = true;
                continue;
            }
            // If RA chose separate homes, move a private staging
            // copy straight to its only reader's tied destination.
            const bool retarget = prepared && used_once(src);
            value.operands[pos + 1] = machine::RegisterOperand{work};
            value.uses[tie.use] = work;
            if (retarget) {
                block.instructions[i - 1].defs.front() = work;
                changed = true;
                continue;
            }
            machine::Instruction copy;
            copy.kind = machine::InstructionKind::Copy;
            copy.location = value.location;
            copy.inline_site = value.inline_site;
            copy.defs = {work};
            copy.uses = {src};
            block.instructions.insert(block.instructions.begin() + static_cast<std::ptrdiff_t>(i++), std::move(copy));
            changed = true;
        }
    }
    return changed;
}

void MachineLowerer::select_storage_operands(machine::Function& function) {
    using Class = machine::VirtualRegisterClass;
    const auto file = register_file(function);
    for (std::uint32_t id = 0; id < function.virtual_register_homes.size(); ++id) {
        const auto home = machine::home_register(function, id);
        if (!home || function.virtual_register_assignments[id]) continue;
        const auto bits = function.virtual_registers[id].bits;
        const auto old = file.class_for(function.virtual_register_classes[id], bits);
        const auto bank = home->value >= fpr_physical_base ? Class::Floating : Class::Integer;
        const auto target = file.class_for(bank, bits);
        if (!old || !target || std::ranges::none_of(file.transfers, [&](const auto& move) {
                return move.from == *old && move.to == *target && move.bits >= bits;
            })) {
            diagnostics_.error(function.location, "MIPS spill register has no full-width bank transfer");
            continue;
        }
        function.virtual_register_classes[id] = bank;
        function.virtual_register_assignments[id] = *home;
        function.virtual_register_homes[id].reset();
    }
    for (auto& block : function.blocks) for (auto& insn : block.instructions) {
        const auto op = decode_opcode(insn.opcode);
        if (insn.kind == machine::InstructionKind::Call) {
            // Indirect ABI objects are addressed by the ordinary pointer
            // arguments. Name their backing cells on the call as well,
            // so the SSA memory uses and definitions have precise storage.
            for (const auto* values : {&insn.uses, &insn.defs}) for (auto r : *values) {
                if (r.kind != machine::RegisterKind::Virtual || function.virtual_register_classes[r.id] != Class::Memory ||
                    !aggregate_homes_.contains(r.id)) continue;
                const machine::Operand cell = machine::StackSlotOperand{aggregate_homes_.at(r.id), 0, r.mode};
                if (std::ranges::find(insn.operands, cell) == insn.operands.end()) insn.operands.push_back(cell);
            }
            continue;
        }
        if (op != Opcode::AggregateLoad && op != Opcode::AggregateStore && op != Opcode::AggregateIndexedLoad)
            continue;
        const auto cell = [&](machine::Register r) -> machine::Operand {
            return machine::StackSlotOperand{aggregate_homes_.at(r.id), 0, r.mode};
        };
        for (auto& operand : insn.operands) {
            const auto* r = std::get_if<machine::RegisterOperand>(&operand);
            if (r && r->value.kind == machine::RegisterKind::Virtual &&
                function.virtual_register_classes[r->value.id] == Class::Memory)
                operand = cell(r->value);
        }
        if (op != Opcode::AggregateStore) {
            const auto fields = op == Opcode::AggregateIndexedLoad ? 2 : 1;
            insn.operands.insert(insn.operands.end() - fields, cell(insn.defs.front()));
        }
    }
}

void MachineLowerer::verify_registers(const machine::Function& function) {
    if (naked_) {
        for (const auto& block : function.blocks) for (const auto& insn : block.instructions) {
            for (const auto* values : {&insn.uses, &insn.defs}) {
                for (auto reg : *values) {
                    if (reg.kind != machine::RegisterKind::Virtual || machine::storage_register(function, reg.id) ||
                        function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Memory) continue;
                    diagnostics_.error(insn.location, "a naked function value needs a register; "
                        "declare more registers in its clobber contract");
                    return;
                }
            }
        }
    }
    auto file = register_file(function);
    const auto add = [&](std::size_t cls, std::uint32_t id, std::uint16_t count = 1) {
        const native::RegisterCandidate candidate{static_cast<std::uint16_t>(id), count};
        auto& order = file.classes[cls].order;
        if (std::find(order.begin(), order.end(), candidate) == order.end()) order.push_back(candidate);
    };
    for (unsigned slot = 0; slot < 4; ++slot) add(0, staging_gpr(function, slot).value);
    for (const auto offset : {0U, 2U, 4U}) {
        add(1, fpr_physical_base + offset);
        add(2, fpr_physical_base + offset, paired_fprs(subtarget_) ? 2 : 1);
    }
    const auto& entity = hir_.function(function.source);
    if (naked_) {
        for (const auto& name : entity.clobbers) if (auto id = physical_register_id(name)) {
            if (id->value < fpr_physical_base) add(0, id->value);
            else { add(1, id->value); if (!paired_fprs(subtarget_) || id->value % 2U == 0) add(2, id->value, paired_fprs(subtarget_) ? 2 : 1); }
        }
        for (const auto& [slot, id] : hard_slots_) {
            file.reserved.erase(id.value);
            if (id.value < fpr_physical_base) add(0, id.value);
            else { add(1, id.value); if (!paired_fprs(subtarget_) || id.value % 2U == 0) add(2, id.value, paired_fprs(subtarget_) ? 2 : 1); }
        }
    }
    auto own = native::call_preservation(file, subtarget_.target(), *abi_model(function.abi), pic_ != PicModel::None, physical_register_id);
    unpreserve_planned(entity, file, function, own, hir_.address_bits == 32);
    own.preserved_bits[29] = 0;
    if (!frame_pointer_free(function)) own.preserved_bits[30] = 0;
    for (const auto& name : entity.clobbers) if (auto id = physical_register_id(name)) own.preserved_bits[id->value] = 0;
    if (naked_) std::fill(own.preserved_bits.begin(), own.preserved_bits.end(), 0);
    native::AllocationVerification verification;
    verification.constraints = [&](const machine::Instruction& instruction) {
        auto result = allocation_constraints(function, instruction);
        // A value that lives in the other bank keeps its bits on the way there and back.
        if (instruction.kind == machine::InstructionKind::Target && bank_transfer(decode_opcode(instruction.opcode)))
            result.same_bits = true;
        return result;
    };
    verification.physical_span = [&](machine::Register reg) {
        const bool pair = reg.id >= fpr_physical_base && reg.id < fcc0.value &&
            reg.id % 2U == 0 && occupies_fpr_pair(subtarget_, reg.mode.bits);
        return native::RegisterCandidate{static_cast<std::uint16_t>(reg.id),
                                         static_cast<std::uint16_t>(pair ? 2 : 1)};
    };
    verification.registerless = [&](machine::Register reg) {
        return function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Memory && reg.mode == machine::i1;
    };
    (void)native::verify_allocation(function, file, own, phi_instruction, diagnostics_, verification);
}

void MachineLowerer::select_staging_registers(const mir::ManagedFunction& source, const AbiEntry& abi) {
    const auto& entity = hir_.function(source.source);
    const auto unavailable = [&](unsigned id) {
        return hard_units_.test(id) || data_base_register({id}) ||
            register_reserved(subtarget_.target(), options_, abi, gpr_name({id}));
    };
    const auto preserved = [&](unsigned id) {
        const auto name = gpr_name({id});
        return entity.dynamic_registers ? planned_preserves(entity, name) :
            !abi_clobbers(abi, name, pic_ != PicModel::None) &&
            std::ranges::find(entity.clobbers, name) == entity.clobbers.end();
    };
    RegisterUnits occupied = hard_units_;
    const auto include = [&](const ManagedSignatureLayout& layout) {
        for (unsigned id = 2; id <= 25; ++id) {
            if (interface_uses_gpr(layout, gpr_name({id}))) occupied.set(id);
        }
    };
    bool compare_exchange = false;
    for (const auto& block : source.blocks) for (const auto id : block.values) {
        const auto& value = source.values[id.value];
        compare_exchange |= value.kind == mir::ValueKind::Atomic &&
            value.atomic == mir::AtomicOperation::CompareExchange;
        if (value.kind != mir::ValueKind::Call) continue;
        const auto call = interface_call(value);
        const auto site = classify_call_site(hir_, subtarget_, options_, call);
        if (!site) continue;
        const auto& [callee_abi, layout] = *site;
        include(layout);
        if (value.callee) for (const auto& name : hir_.function(*value.callee).dynamic_outputs) {
            if (const auto reg = gpr_id(name)) occupied.set(reg->value);
        }
        const auto* registered = value.callee ? abi_model(hir_.function(*value.callee).abi)
                                              : callee_abi;
        if (!value.must_tail)
            current_.frame.outgoing_argument_alignment = std::max(
                current_.frame.outgoing_argument_alignment,
                interface_stack_alignment(layout, *callee_abi, registered));
    }
    if (const auto layout = classify_managed_interface(hir_, entity, subtarget_, abi)) {
        include(*layout);
    }
    for (const auto& name : entity.dynamic_outputs) {
        if (const auto reg = gpr_id(name)) occupied.set(reg->value);
    }
    if (entity.variadic) for (const auto& bank : abi.banks) {
        if (!variadic_saves_bank(abi, bank)) continue;
        for (const auto& name : bank.arguments) {
            if (const auto reg = gpr_id(name)) occupied.set(reg->value);
        }
    }

    std::array<machine::PhysicalRegisterId, 6> staging{};
    const unsigned count = compare_exchange ? staging.size() : 4U;
    // Avoid the PIC transfer register and the frame's special registers.
    constexpr std::array alternatives{
        14U, 15U, 24U, 12U, 13U, 2U, 3U, 4U, 5U, 6U, 7U,
        16U, 17U, 18U, 19U, 20U, 21U, 22U, 23U};
    unsigned required = 0;
    unsigned endpoints = 0;
    for (unsigned slot = 0; slot < count; ++slot) {
        const auto id = 8U + slot;
        if (unavailable(id) || preserved(id)) ++required;
        else if (occupied.test(id)) ++endpoints;
    }
    // Boundary copies can handle overlapping endpoints. Free those
    // endpoints for coloring only if the whole palette fits without
    // adding callee saves.
    const bool free_endpoints = options_.register_allocation && endpoints &&
        std::ranges::count_if(alternatives, [&](unsigned id) {
            return (id < 8 || id >= 8 + count) &&
                !occupied.test(id) && !unavailable(id) && !preserved(id);
        }) >= required + endpoints;
    if (!required && !free_endpoints) return;
    RegisterUnits selected;
    const auto take = [&](unsigned slot, unsigned id) {
        staging[slot] = {id};
        selected.set(id);
    };
    for (unsigned slot = 0; slot < count; ++slot) {
        const auto id = 8U + slot;
        if (!unavailable(id) && !preserved(id) &&
            (!free_endpoints || !occupied.test(id))) take(slot, id);
    }
    for (unsigned slot = 0; slot < count; ++slot) {
        if (staging[slot].value) continue;
        const auto free = [&](unsigned id) {
            return !occupied.test(id) && !selected.test(id) && !unavailable(id);
        };
        auto next = std::ranges::find_if(alternatives, [&](unsigned id) {
            return free(id) && !preserved(id);
        });
        const auto usual = 8U + slot;
        if (next != alternatives.end()) {
            take(slot, *next);
        } else if (free(usual)) {
            take(slot, usual);
        } else if (next = std::ranges::find_if(alternatives, free); next != alternatives.end()) {
            take(slot, *next);
        } else {
            // Very wide interfaces still use the overlap handling of the
            // boundary copies. A reservation cannot be used that way.
            const auto id = 8U + slot;
            if (unavailable(id) || selected.test(id)) {
                diagnostics_.error(source.location,
                    "MIPS interface and register reservations leave no register for expansion staging");
                staging[slot] = {id};
            } else {
                take(slot, id);
            }
        }
    }
    bool dedicated = false;
    for (unsigned slot = 0; slot < count; ++slot) {
        dedicated |= staging[slot].value != 8U + slot;
        if (preserved(staging[slot].value)) {
            save_register(current_, staging[slot]);
            dedicated = true;
        }
    }
    if (dedicated) current_.expansion_registers = staging;
}

} // namespace detail

} // namespace cross::mips
