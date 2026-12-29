// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/machine_ir.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace cross::machine {
namespace {

void append_register(std::vector<Register>& registers, Register value) {
    if (std::find(registers.begin(), registers.end(), value) == registers.end()) {
        registers.push_back(value);
    }
}

bool physical(Register value) {
    return value.kind == RegisterKind::Physical && value.mode.valid();
}

struct SavedRegister {
    Register reg;
    std::int64_t address{};
    std::optional<StackSlotId> slot;
};

} // namespace

static ReturnPaths paths_to_exit(const Function& function, bool teardown) {
    return ReturnPaths(function.blocks, [&](const Block& block) {
        if (block.instructions.empty()) return true;
        const auto& last = block.instructions.back();
        switch (last.kind) {
        case InstructionKind::Return:
            return teardown || std::ranges::none_of(block.instructions, &Instruction::noreturn_call);
        case InstructionKind::IndirectBranch:
            return !last.exhaustive_targets || block.successors.empty();
        case InstructionKind::Branch:
        case InstructionKind::ConditionalBranch:
        case InstructionKind::Unreachable:
        case InstructionKind::Trap:
            return false;
        default:
            return true;
        }
    }, [](const Block& block) -> const auto& { return block.successors; });
}

bool may_return(const Function& function) {
    return paths_to_exit(function, true).contains(function.entry);
}

bool can_elide_saves(const CompilerOptions& options, const hir::Function& entity) {
    const auto special = [](const FunctionDecl* decl) {
        return decl && (decl->attribute("returns_twice") || decl->attribute("interrupt"));
    };
    return options.elide_noreturn_saves && options.unwind_model == UnwindModel::None &&
        !options.unwind_tables && !options.asynchronous_unwind_tables && !entity.naked &&
        !special(entity.definition) && std::ranges::none_of(entity.declarations, special);
}

ReturnPaths return_paths(const Function& function) {
    return paths_to_exit(function, false);
}

ReturnPaths save_paths(const Function& function) {
    return function.frame.elide_noreturn_saves ? return_paths(function) : ReturnPaths{};
}

std::vector<bool> virtual_writes(const Function& function, const ReturnPaths& paths) {
    // Keep assignments without a visible definition (e.g. after copy
    // elimination). Exclude a color only with evidence for every write.
    std::vector<bool> written(function.virtual_registers.size(), true);
    if (paths.all()) return written;
    std::vector<bool> seen(written.size());
    for (const auto& block : function.blocks) {
        const bool returns = paths.contains(block.id);
        for (const auto& instruction : block.instructions) {
            for (auto reg : instruction.defs) {
                if (reg.kind != RegisterKind::Virtual) continue;
                written[reg.id] = returns || (seen[reg.id] && written[reg.id]);
                seen[reg.id] = true;
            }
        }
    }
    return written;
}

Instruction frame_instruction(TargetOpcodeId opcode, FrameEffect effect,
                              SourceLocation location) {
    Instruction result;
    result.opcode = opcode;
    result.location = location;
    result.has_side_effects = true;
    append_register(result.uses, effect.base);
    switch (effect.operation) {
    case FrameOperation::AdjustStack:
        append_register(result.defs, effect.base);
        break;
    case FrameOperation::CopyBase:
        if (effect.destination) append_register(result.defs, *effect.destination);
        break;
    case FrameOperation::Save:
    case FrameOperation::Restore:
        result.may_store = effect.operation == FrameOperation::Save;
        result.may_load = effect.operation == FrameOperation::Restore;
        for (const auto& transfer : effect.transfers) {
            append_register(result.may_load ? result.defs : result.uses, transfer.reg);
        }
        if (effect.stack_delta != 0) append_register(result.defs, effect.base);
        break;
    }
    result.frame_effect = std::move(effect);
    return result;
}

bool verify_frame_program(const Function& function, Diagnostics& diagnostics) {
    bool ok = true;
    const auto fail = [&](std::string_view message) {
        diagnostics.error(function.location, message);
        ok = false;
    };
    if (function.frame.elide_incoming_saves && may_return(function)) {
        fail("incoming frame saves cannot be elided with a reachable return or unknown exit");
    }
    if (!function.frame.program) return ok;
    const auto& program = *function.frame.program;
    if (!function.frame.finalized || !physical(program.stack_pointer) ||
        !std::has_single_bit(program.entry_alignment) ||
        !std::has_single_bit(program.body_alignment) ||
        program.entry_stack_residue >= program.entry_alignment ||
        (!program.target_stack_effects && program.body_alignment > program.entry_alignment)) {
        fail("fixed machine frame program has an invalid stack or alignment contract");
        return false;
    }
    // Saves inside blocks are checked on every path by invalid_components,
    // independently of whether the target manages the stack pointer.
    const auto separate = [&](PhysicalRegisterId reg) {
        return std::ranges::any_of(function.frame.components, [&](const FrameComponent& component) {
            return component.saved.id == reg.value;
        });
    };
    if (program.target_stack_effects) {
        // Check register effects and typed save/restore pairing even when
        // control flow or alignment prevents a linear displacement proof.
        std::unordered_set<std::uint32_t> saves;
        std::unordered_set<std::uint32_t> restores;
        for (const auto* region : {&program.prologue, &program.epilogue}) {
            for (const auto& inst : *region) {
                if (inst.kind != InstructionKind::Target || inst.opcode.empty() ||
                    !inst.has_side_effects || !std::ranges::all_of(inst.defs, physical) ||
                    !std::ranges::all_of(inst.uses, physical) ||
                    !std::ranges::all_of(inst.clobbers, physical)) {
                    fail("target frame program requires selected physical instructions");
                    continue;
                }
                if (!inst.frame_effect) continue;
                const auto& effect = *inst.frame_effect;
                const auto expected = frame_instruction(inst.opcode, effect, inst.location);
                if (inst.defs != expected.defs || inst.uses != expected.uses ||
                    inst.may_load != expected.may_load || inst.may_store != expected.may_store) {
                    fail("target frame register or memory effects disagree with its operation");
                }
                for (const auto& transfer : effect.transfers) {
                    const bool load = effect.operation == FrameOperation::Restore;
                    auto& slots = load ? restores : saves;
                    if (!transfer.slot || transfer.slot->value >= function.stack_slots.size()) {
                        fail("target frame transfer requires a typed stack slot");
                        continue;
                    }
                    const auto& slot = function.stack_slots[transfer.slot->value];
                    if (slot.elided || slot.saved_register != transfer.reg || !slot.frame_offset ||
                        slot.size * 8 != transfer.reg.mode.bits ||
                        (!load && region != &program.prologue) ||
                        !slots.insert(slot.id.value).second || (load && !saves.contains(slot.id.value))) {
                        fail("target frame transfer does not match its save slot");
                    }
                }
            }
        }
        if (!function.frame.elide_incoming_saves && saves != restores)
            fail("target frame program does not restore its incoming saves");
        for (const auto reg : function.callee_saved_registers) {
            if (!separate(reg) && std::ranges::none_of(saves, [&](auto id) {
                    return function.stack_slots[id].saved_register->id == reg.value;
                })) fail("target frame program omits a required incoming register save");
        }
        return ok;
    }
    std::unordered_map<std::uint32_t, std::int64_t> bases;
    bases.emplace(program.stack_pointer.id, 0);
    std::unordered_map<std::uint32_t, SavedRegister> saved;
    std::unordered_set<std::uint32_t> overwritten_bases;
    std::unordered_set<std::uint32_t> restored;
    const auto stack_offset = [&]() { return bases.at(program.stack_pointer.id); };
    const auto red_zone = program.addresses && program.addresses->red_zone_storage
        ? program.addresses->local.offset : 0;
    const auto slot_address = [&](const StackSlot& slot) -> std::optional<std::int64_t> {
        if (!slot.frame_offset) return std::nullopt;
        if (program.addresses && program.addresses->fixed_save_base &&
            slot.kind == StackSlotKind::CalleeSave && *slot.frame_offset < 0) {
            const auto base = bases.find(program.addresses->fixed_save_base->id);
            if (base == bases.end()) return std::nullopt;
            return base->second + *slot.frame_offset;
        }
        return *slot.frame_offset - static_cast<std::int64_t>(program.stack_size) + red_zone;
    };
    const auto adjust = [&](Register base, std::int32_t delta) {
        if (base != program.stack_pointer) {
            fail("frame writeback must update the declared stack pointer");
            return;
        }
        const auto next = stack_offset() + delta;
        if (next > 0 || next < -static_cast<std::int64_t>(program.stack_size)) {
            fail("machine frame stack adjustment escapes its fixed allocation");
        }
        for (const auto& [id, save] : saved) {
            if (!restored.contains(id) && save.address < next) {
                fail("machine frame releases an incoming register save before restoring it");
            }
        }
        bases[base.id] = next;
    };
    const auto execute = [&](const std::vector<Instruction>& instructions, bool entry) {
        for (const auto& instruction : instructions) {
            if (instruction.kind != InstructionKind::Target || instruction.opcode.empty() ||
                !instruction.frame_effect || !instruction.operands.empty()) {
                fail("machine frame program requires selected typed frame instructions");
                continue;
            }
            const auto& effect = *instruction.frame_effect;
            const auto expected = frame_instruction(instruction.opcode, effect, instruction.location);
            if (instruction.defs != expected.defs || instruction.uses != expected.uses ||
                instruction.may_load != expected.may_load ||
                instruction.may_store != expected.may_store || !instruction.has_side_effects) {
                fail("machine frame instruction register or memory effects disagree with its operation");
            }
            if (!physical(effect.base) || effect.base.mode != program.stack_pointer.mode ||
                !std::all_of(instruction.clobbers.begin(), instruction.clobbers.end(), physical)) {
                fail("machine frame instruction requires physical registers in valid modes");
                continue;
            }
            if (effect.operation == FrameOperation::AdjustStack) {
                if (effect.destination || !effect.transfers.empty() || effect.stack_delta == 0 ||
                    effect.update != FrameUpdate::None) {
                    fail("malformed machine frame stack adjustment");
                }
                adjust(effect.base, effect.stack_delta);
                continue;
            }
            if (effect.operation == FrameOperation::CopyBase) {
                if (!effect.destination || !physical(*effect.destination) ||
                    effect.destination->mode != effect.base.mode || effect.stack_delta != 0 ||
                    effect.update != FrameUpdate::None || !effect.transfers.empty()) {
                    fail("malformed machine frame base copy");
                    continue;
                }
                const auto found = bases.find(effect.base.id);
                if (found == bases.end()) {
                    fail("machine frame base copy reads an unknown stack origin");
                    continue;
                }
                if (*effect.destination == program.stack_pointer) {
                    const auto delta = found->second - stack_offset();
                    if (delta < INT32_MIN || delta > INT32_MAX) {
                        fail("machine frame base copy has an unrepresentable stack adjustment");
                    } else {
                        adjust(*effect.destination, static_cast<std::int32_t>(delta));
                    }
                } else {
                    if (entry && !function.frame.elide_incoming_saves &&
                        !saved.contains(effect.destination->id)) {
                        fail("machine frame overwrites an incoming base before saving it");
                    }
                    bases[effect.destination->id] = found->second;
                    overwritten_bases.insert(effect.destination->id);
                }
                continue;
            }
            const bool load = effect.operation == FrameOperation::Restore;
            if (effect.destination || effect.transfers.empty() ||
                ((effect.stack_delta == 0) != (effect.update == FrameUpdate::None)) ||
                (entry && load) || (!entry && !load)) {
                fail("malformed machine frame register transfer");
                continue;
            }
            if (effect.update == FrameUpdate::BeforeMemory) adjust(effect.base, effect.stack_delta);
            const auto base = bases.find(effect.base.id);
            if (base == bases.end()) {
                fail("machine frame transfer uses an unknown stack base");
                continue;
            }
            const auto origin = base->second;
            std::unordered_set<std::uint32_t> group;
            for (const auto& transfer : effect.transfers) {
                if (!physical(transfer.reg) || transfer.reg.mode.bits % 8 != 0 ||
                    transfer.reg.id == program.stack_pointer.id ||
                    !group.insert(transfer.reg.id).second ||
                    (effect.stack_delta != 0 && transfer.reg.id == effect.base.id)) {
                    fail("machine frame transfer has an invalid or overlapping register");
                    continue;
                }
                const auto bytes = static_cast<std::uint32_t>(transfer.reg.mode.bits / 8U);
                const auto address = origin + transfer.offset;
                const bool caller_link = program.caller_link_slot && transfer.slot == program.caller_link_slot;
                if (address < stack_offset() + red_zone || (address + bytes > 0 && !caller_link)) {
                    fail("machine frame transfer lies outside allocated stack storage");
                }
                if (!transfer.slot) {
                    fail("machine frame transfer requires a typed stack slot");
                } else {
                    if (transfer.slot->value >= function.stack_slots.size()) {
                        fail("machine frame transfer references an unknown stack slot");
                    } else {
                        const auto& slot = function.stack_slots[transfer.slot->value];
                        if (slot.elided || slot.size != bytes ||
                            slot.saved_register != transfer.reg || slot_address(slot) != address) {
                            fail("machine frame transfer size disagrees with its stack slot");
                        }
                    }
                }
                if (!load) {
                    if (overwritten_bases.contains(transfer.reg.id)) {
                        fail("machine frame saves a base after overwriting its incoming value");
                    }
                    for (const auto& [id, other] : saved) {
                        (void)id;
                        if (address < other.address + other.reg.mode.bits / 8 &&
                            other.address < address + bytes) {
                            fail("machine frame incoming register saves overlap");
                        }
                    }
                    for (const auto& slot : function.stack_slots) {
                        if (slot.elided || !slot.frame_offset || slot.hard_register ||
                            slot.kind == StackSlotKind::CalleeSave ||
                            slot.kind == StackSlotKind::IncomingArgument) continue;
                        const auto begin = *slot_address(slot);
                        if (address < begin + slot.size && begin < address + bytes) {
                            fail("machine frame incoming save overlaps live frame storage");
                        }
                    }
                    if (!saved.emplace(transfer.reg.id,
                                       SavedRegister{transfer.reg, address, transfer.slot}).second) {
                        fail("machine frame saves an incoming register more than once");
                    }
                } else {
                    const auto found = saved.find(transfer.reg.id);
                    if (found == saved.end() || found->second.reg != transfer.reg ||
                        found->second.address != address || found->second.slot != transfer.slot ||
                        !restored.insert(transfer.reg.id).second) {
                        fail("machine frame restore does not match its incoming register save");
                    }
                    bases.erase(transfer.reg.id);
                    overwritten_bases.erase(transfer.reg.id);
                }
            }
            if (effect.update == FrameUpdate::AfterMemory) adjust(effect.base, effect.stack_delta);
        }
    };
    execute(program.prologue, true);
    if (stack_offset() != -static_cast<std::int64_t>(program.stack_size) ||
        (static_cast<std::int64_t>(program.entry_stack_residue) + stack_offset()) %
                program.body_alignment != 0) {
        fail("machine frame prologue does not establish its declared body stack state");
    }
    for (const auto reg : function.callee_saved_registers) {
        if (!saved.contains(reg.value) && !separate(reg)) {
            fail("machine frame program omits a required incoming register save");
        }
    }
    if (function.frame.elide_incoming_saves) {
        if (!saved.empty() || !program.epilogue.empty()) {
            fail("elided non-returning frame contains incoming saves or an epilogue");
        }
        return ok;
    }
    execute(program.epilogue, false);
    if (stack_offset() != 0 || restored.size() != saved.size() || !overwritten_bases.empty()) {
        fail("machine frame epilogue does not restore its incoming stack and register state");
    }
    return ok;
}

} // namespace cross::machine
