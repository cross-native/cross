// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/frame.hpp"

#include "backend/native/shrink_wrap.hpp"
#include "backend/native/preservation.hpp"
#include "backend/native/unwind_records.hpp"
#include "backend/native/variable_locations.hpp"

#include "target/aarch64/final_words.hpp"

#include <algorithm>
#include <set>
#include <unordered_map>
#include <string>

namespace cross::aarch64 {
namespace {

using machine::FrameEffect;
using machine::FrameOperation;
using machine::FrameUpdate;
using machine::Register;

constexpr std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1U) & ~(alignment - 1U);
}

// Tail calls release the frame before transferring control.
bool makes_calls(const machine::Function& function, bool include_tails, const ReturnPaths& paths = {}) {
    return std::ranges::any_of(function.blocks, [&](const auto& block) {
        if (!paths.contains(block.id)) return false;
        return std::ranges::any_of(block.instructions, [&](const auto& instruction) {
            return instruction.opcode == Opcode::TlsDescriptor ||
                   (instruction.kind == machine::InstructionKind::Call &&
                    (include_tails || (!instruction.must_tail && !instruction.tail_transfer)));
        });
    });
}

unsigned access_bytes(const machine::Instruction& instruction) {
    if (instruction.kind == machine::InstructionKind::Copy && (instruction.may_load || instruction.may_store)) {
        const auto reg = instruction.defs.empty() ? instruction.uses.front() : instruction.defs.front();
        return scalar_access_bytes(reg);
    }
    return memory_access_bytes(decode_opcode(instruction.opcode));
}

class FrameLowering {
public:
    FrameLowering(SelectedFunction& selected, const AbiEntry& abi, const native::CallPreservation& own,
                  const CompilerOptions& options, Diagnostics& diagnostics)
        : selected_(selected), function_(selected.function), abi_(abi),
          options_(options), diagnostics_(diagnostics), own_(own) {}

    bool run(bool& needs_scratch) {
        for (const auto& slot : function_.stack_slots) {
            if (!slot.elided && slot.kind != machine::StackSlotKind::IncomingArgument)
                alignment_ = std::max(alignment_, slot.alignment);
        }
        const auto stack_probe_interval = probe_interval(options_);
        const bool realign = alignment_ > 16;
        auto saves = saved_registers();
        const bool calls = makes_calls(function_, true);
        const bool non_tail_calls = makes_calls(function_, false);
        const bool extends_stack = non_tail_calls || function_.frame.dynamic_stack;
        const bool slots = std::any_of(function_.stack_slots.begin(), function_.stack_slots.end(),
                                       [](const machine::StackSlot& slot) {
                                           return !slot.elided &&
                                                  slot.kind != machine::StackSlotKind::IncomingArgument;
                                       });
        function_.frame.elide_incoming_saves =
            abi_.no_caller || (!realign && !function_.frame.dynamic_stack && function_.frame.elide_noreturn_saves &&
            !selected_.returns && !machine::may_return(function_));
        if (function_.frame.elide_incoming_saves) {
            saves.clear();
            function_.callee_saved_registers.clear();
            while (!function_.stack_slots.empty() &&
                   function_.stack_slots.back().kind == machine::StackSlotKind::CalleeSave) {
                function_.stack_slots.pop_back();
            }
        }
        auto locals = place_slots();
        const bool red_zone = abi_.interrupt.empty() && !calls && !realign && !function_.frame.dynamic_stack &&
            !function_.frame.cfa_anchor_register && saves.empty() && locals && locals <= 128 &&
            resolved_bool(options_, "m.red-zone");
        // Without a frame record (-fomit-frame-pointer), a function that
        // calls saves the link register with the registers it preserves.
        const bool record = realign || function_.frame.cfa_anchor_register || function_.frame.dynamic_stack ||
            (!red_zone && !options_.omit_frame_pointer && !function_.frame.elide_incoming_saves &&
             (calls || slots || !saves.empty()));
        if (!record && !function_.frame.elide_incoming_saves && non_tail_calls &&
            makes_calls(function_, false, machine::save_paths(function_))) {
            saves.insert(std::find_if(saves.begin(), saves.end(), [](auto reg) { return reg.id > link_register; }),
                         gpr(link_register, 64));
        }
        const bool ordered = options_.unwind_records && options_.unwind_records->stride;
        if (ordered) {
            const native::SaveOrder order(*options_.unwind_records, physical_register);
            std::stable_sort(saves.begin(), saves.end(), [&](auto a, auto b) {
                return order.rank(a.id) < order.rank(b.id);
            });
        }
        std::uint32_t save_bytes = 0;
        for (auto reg : saves) {
            const auto bytes = (reg.mode.bits + 7U) / 8U;
            save_bytes = align_up(save_bytes, bytes) + bytes;
        }
        const auto save_area = (record && !abi_.no_caller ? 16U : 0U) + align_up(save_bytes, 16U);
        const auto total = std::uint64_t{locals} + save_area;
        const auto slot_out_of_range = [](const machine::StackSlot& slot) {
            return !slot.elided && slot.kind != machine::StackSlotKind::IncomingArgument &&
                   slot.kind != machine::StackSlotKind::CalleeSave && slot.frame_offset &&
                   (*slot.frame_offset < 0 ||
                    static_cast<std::uint64_t>(*slot.frame_offset) + slot.size > max_frame_offset);
        };
        if (total + alignment_ - 16U > max_frame_offset || std::ranges::any_of(function_.stack_slots, slot_out_of_range) ||
            std::ranges::any_of(selected_.incoming_arguments, [&](const auto& incoming) {
                return total + incoming.second > max_frame_offset;
            })) {
            diagnostics_.error(function_.location, "the AArch64 frame exceeds the signed 32-bit offset range");
            return false;
        }
        if (red_zone) {
            for (auto& slot : function_.stack_slots)
                if (!slot.elided && slot.frame_offset && slot.kind != machine::StackSlotKind::IncomingArgument)
                    *slot.frame_offset -= static_cast<std::int32_t>(locals);
            locals = 0;
        }
        const auto size = red_zone ? 0U : static_cast<std::uint32_t>(total);
        // Dynamic frames use FP for fixed homes. A frame record below
        // them gives aligned loads and stores a scaled positive offset
        // instead of a signed nine-bit displacement. Leave outgoing
        // arguments at SP and probe the upper part before saving FP.
        std::uint32_t above = 0;
        if (function_.frame.dynamic_stack && !realign && !ordered &&
            !function_.frame.cfa_anchor_register && options_.register_allocation &&
            options_.optimize_for == OptimizationGoal::Speed && locals > 256 &&
            size <= 4 * stack_probe_interval) {
            const auto outgoing = selected_.outgoing_arguments
                ? align_up(function_.stack_slots[selected_.outgoing_arguments->value].size, 16U) : 0U;
            if (prefer_positive_offsets(locals, save_area, outgoing)) {
                above = locals - outgoing;
                locals = outgoing;
                for (auto& slot : function_.stack_slots)
                    if (!slot.elided && (slot.kind == machine::StackSlotKind::Local ||
                                         slot.kind == machine::StackSlotKind::Spill))
                        *slot.frame_offset += static_cast<std::int32_t>(save_area);
            }
        }
        function_.frame.local_size = locals;
        function_.frame.has_frame_pointer = record;
        machine::FrameProgram program;
        program.stack_pointer = gpr(stack_pointer, 64);
        program.stack_size = size;
        program.entry_alignment = 16;
        program.body_alignment = alignment_;
        const auto sp = program.stack_pointer;
        if (record) {
            const auto fp = gpr(frame_pointer, 64);
            const auto lr = gpr(link_register, 64);
            if (above) allocate_locals(program, above, false, true);
            machine::StackSlotId fp_slot, lr_slot;
            if (!abi_.no_caller) {
                fp_slot = save_slot(fp, locals);
                lr_slot = save_slot(lr, locals + 8U);
            }
            std::vector<std::pair<Register, machine::StackSlotId>> pieces;
            std::uint32_t save_offset = locals + 16U;
            for (auto reg : saves) {
                save_offset = align_up(save_offset, (reg.mode.bits + 7U) / 8U);
                pieces.emplace_back(reg, save_slot(reg, save_offset));
                save_offset += (reg.mode.bits + 7U) / 8U;
            }
            // stp x29, x30, [sp, #-S]!; mov x29, sp; the saves above them.
            if (!abi_.no_caller && save_area <= 512) {
                program.prologue.push_back(transfer(
                    FrameOperation::Save, -static_cast<std::int32_t>(save_area),
                    FrameUpdate::BeforeMemory, {{fp, 0, fp_slot}, {lr, 8, lr_slot}}));
            } else if (!abi_.no_caller) {
                adjust(program.prologue, -static_cast<std::int64_t>(save_area));
                program.prologue.push_back(transfer(FrameOperation::Save, 0, FrameUpdate::None,
                                                     {{fp, 0, fp_slot}, {lr, 8, lr_slot}}));
            }
            program.prologue.push_back(copy(fp, sp));
            auto groups = pairs(pieces, locals);
            for (const auto& group : groups) {
                program.prologue.push_back(transfer(FrameOperation::Save, 0, FrameUpdate::None, group));
            }
            if (realign) {
                // Touch every page the alignment mask could cross. The
                // frame record anchors the CFA throughout the adjustment.
                if (abi_.interrupt.empty() && alignment_ > stack_probe_interval)
                    allocate_locals(program, locals + alignment_ - 16U, true, extends_stack);
                program.target_stack_effects = true;
                auto& mask = program.prologue.emplace_back();
                mask.opcode = Opcode::AndImmediate;
                mask.defs = {sp};
                mask.uses = {fp};
                mask.operands = {machine::RegisterOperand{fp},
                    machine::ImmediateOperand{0ULL - alignment_, 0, machine::i64, false}};
                mask.has_side_effects = true;
                if (abi_.interrupt.empty()) {
                    auto& touch = program.prologue.emplace_back();
                    touch.opcode = Opcode::Load64;
                    touch.defs = {gpr(zero_register, 64)};
                    touch.uses = {sp};
                    touch.operands = {machine::RegisterOperand{sp},
                                      machine::ImmediateOperand{0, 0, machine::i64, false}};
                    touch.may_load = touch.has_side_effects = true;
                }
            }
            if (alignment_ > stack_probe_interval) adjust(program.prologue, -static_cast<std::int64_t>(locals));
            else allocate_locals(program, locals, save_area != 0, extends_stack);
            if (realign || function_.frame.dynamic_stack) program.epilogue.push_back(copy(sp, fp));
            else adjust(program.epilogue, locals);
            // Keep the remaining saves contiguous at every range boundary.
            if (ordered && options_.unwind_records->ranges) std::ranges::reverse(groups);
            for (const auto& group : groups) {
                program.epilogue.push_back(
                    transfer(FrameOperation::Restore, 0, FrameUpdate::None, group));
            }
            if (!abi_.no_caller && save_area <= 504) {
                program.epilogue.push_back(transfer(
                    FrameOperation::Restore, static_cast<std::int32_t>(save_area),
                    FrameUpdate::AfterMemory, {{fp, 0, fp_slot}, {lr, 8, lr_slot}}));
            } else if (!abi_.no_caller) {
                program.epilogue.push_back(transfer(FrameOperation::Restore, 0, FrameUpdate::None,
                                                     {{fp, 0, fp_slot}, {lr, 8, lr_slot}}));
                adjust(program.epilogue, save_area);
            }
            if (above) adjust(program.epilogue, above);
        } else if (!saves.empty()) {
            // Locals and spills can sit above the saves. Outgoing
            // arguments must stay at SP and ordered records pin the saves.
            // When LR is alone, a pair in the next bank can reach farther
            // without changing the size or alignment of the save area.
            const bool movable = locals && !ordered && !selected_.outgoing_arguments &&
                options_.register_allocation && options_.optimize_for != OptimizationGoal::Debug;
            const bool direct = movable && size <= 504 && (size <= 256 || direct_after_shift(save_area));
            if (direct && size > 255 && saves.size() >= 3 &&
                !pairable(saves[0], saves[1]) && pairable(saves[1], saves[2]) &&
                std::ranges::all_of(saves, [](Register reg) { return reg.mode.bits == 64; }))
                std::rotate(saves.begin(), saves.begin() + 1, saves.end());
            const bool pair = saves.size() >= 2 && pairable(saves[0], saves[1]);
            const bool combine = direct && size <= index_limit(saves.front(), pair);
            if (combine) {
                for (auto& slot : function_.stack_slots)
                    if (!slot.elided && (slot.kind == machine::StackSlotKind::Local ||
                                         slot.kind == machine::StackSlotKind::Spill))
                        *slot.frame_offset += static_cast<std::int32_t>(save_area);
            }
            const auto below = combine ? 0U : locals;
            const auto allocation = size - below;
            std::vector<std::pair<Register, machine::StackSlotId>> pieces;
            std::uint32_t save_offset = below;
            for (auto reg : saves) {
                save_offset = align_up(save_offset, (reg.mode.bits + 7U) / 8U);
                pieces.emplace_back(reg, save_slot(reg, save_offset));
                save_offset += (reg.mode.bits + 7U) / 8U;
            }
            auto groups = pairs(pieces, below);
            const bool indexed = groups.front().front().offset == 0 &&
                                 allocation <= index_limit(saves.front(), groups.front().size() == 2);
            if (indexed) {
                program.prologue.push_back(transfer(FrameOperation::Save, -static_cast<std::int32_t>(allocation),
                                                    FrameUpdate::BeforeMemory, groups.front()));
            } else {
                adjust(program.prologue, -static_cast<std::int64_t>(allocation));
            }
            for (std::size_t index = indexed ? 1U : 0U; index < groups.size(); ++index) {
                program.prologue.push_back(transfer(FrameOperation::Save, 0, FrameUpdate::None, groups[index]));
            }
            allocate_locals(program, below, save_area != 0, extends_stack);
            adjust(program.epilogue, below);
            if (indexed && ordered && options_.unwind_records->ranges)
                std::reverse(groups.begin() + 1, groups.end());
            for (std::size_t index = indexed ? 1U : 0U; index < groups.size(); ++index) {
                program.epilogue.push_back(transfer(FrameOperation::Restore, 0, FrameUpdate::None, groups[index]));
            }
            if (indexed) {
                program.epilogue.push_back(transfer(FrameOperation::Restore, static_cast<std::int32_t>(allocation),
                                                    FrameUpdate::AfterMemory, groups.front()));
            } else {
                adjust(program.epilogue, allocation);
            }
        } else if (locals != 0) {
            allocate_locals(program, locals, save_area != 0, extends_stack);
            if (!function_.frame.elide_incoming_saves) adjust(program.epilogue, locals);
        }
        for (const auto& [slot, offset] : selected_.incoming_arguments) {
            function_.stack_slots[slot.value].frame_offset =
                static_cast<std::int32_t>(size + offset);
        }
        if (abi_.no_caller) program.epilogue.clear();
        function_.frame.program = std::move(program);
        function_.frame.finalized = true;
        needs_scratch = mark_frame_accesses(function_, abi_, options_, diagnostics_);
        const auto scratch = access_scratch(function_);
        if (needs_scratch && !function_.frame.elide_incoming_saves && own_.preserved_bits[scratch] &&
            std::none_of(saves.begin(), saves.end(), [&](auto reg) { return reg.id == scratch; })) {
            const auto reg = gpr(scratch, own_.preserved_bits[scratch]);
            (void)save_slot(reg, 0);
            function_.callee_saved_registers.push_back({scratch});
            return run(needs_scratch);
        }
        return diagnostics_.errors() == 0;
    }

private:
    // Registers that the function's ABI preserves and its body writes; x29
    // among them only without a frame record, which saves it otherwise.
    std::vector<Register> saved_registers() const {
        std::vector<Register> result;
        const auto last = options_.omit_frame_pointer && alignment_ == 16 && !function_.frame.dynamic_stack
            ? frame_pointer : frame_pointer - 1U;
        for (const auto& slot : function_.stack_slots) {
            if (slot.kind == machine::StackSlotKind::CalleeSave && slot.saved_register &&
                (slot.saved_register->id <= last ||
                 (slot.saved_register->id >= first_vector && slot.saved_register->id < flags))) result.push_back(*slot.saved_register);
        }
        std::sort(result.begin(), result.end(), [](auto a, auto b) { return a.id < b.id; });
        return result;
    }

    // Frame offsets from sp for the outgoing area, then the spill homes and
    // locals by size; returns the 16-byte aligned size.
    std::uint32_t place_slots() {
        std::uint32_t offset = 0;
        if (selected_.outgoing_arguments) {
            auto& slot = function_.stack_slots[selected_.outgoing_arguments->value];
            slot.frame_offset = 0;
            offset = align_up(slot.size, 16);
        }
        std::vector<machine::StackSlotId> order;
        for (const auto& slot : function_.stack_slots) {
            if (slot.elided || slot.kind == machine::StackSlotKind::IncomingArgument ||
                slot.kind == machine::StackSlotKind::OutgoingArgument ||
                slot.kind == machine::StackSlotKind::CalleeSave) continue;
            order.push_back(slot.id);
        }
        // Small slots first, so scalars stay within scaled load offsets.
        const auto shapes = machine::frame_color_shapes(function_);
        const auto size = [&](machine::StackSlotId id) {
            const auto& slot = function_.stack_slots[id.value];
            return slot.frame_color ? shapes.at(*slot.frame_color).size : slot.size;
        };
        std::sort(order.begin(), order.end(), [&](auto left, auto right) {
            return size(left) != size(right) ? size(left) < size(right)
                                            : left.value < right.value;
        });
        const auto natural = align_up(machine::place_frame_slots(function_, order, offset), alignment_);
        if (natural <= 256) return natural;
        if (function_.frame.dynamic_stack) {
            // Dynamic frames access fixed locals down from FP. The last
            // 256 bytes are in reach of an unscaled load or store. Give
            // that space to the homes with the most accesses per byte.
            const auto roots = machine::frame_slot_alias_roots(function_, function_.stack_slots.size());
            std::vector<std::uint64_t> counts(roots.size());
            for (const auto& block : function_.blocks) for (const auto& inst : block.instructions) {
                if (!access_bytes(inst)) continue;
                for (const auto& operand : inst.operands)
                    if (const auto* at = std::get_if<machine::StackSlotOperand>(&operand))
                        ++counts[roots[at->slot.value]];
            }
            auto dense = order;
            std::ranges::reverse(dense);
            std::ranges::stable_sort(dense, std::ranges::less{}, [&](machine::StackSlotId id) {
                return counts[roots[id.value]] * 4096 / std::max(1U, size(id));
            });
            const auto packed = align_up(machine::place_frame_slots(function_, dense, offset), alignment_);
            if (packed <= natural + alignment_) return packed;
            return align_up(machine::place_frame_slots(function_, order, offset), alignment_);
        }

        // A large positive displacement must be a multiple of the transfer
        // width. Align the local when that makes its field directly reachable
        // within the same frame and keeps the other direct accesses in range.
        struct DirectAccess { machine::StackSlotOperand slot; unsigned bytes; };
        std::vector<DirectAccess> direct;
        std::vector<std::pair<machine::StackSlotId, unsigned>> original;
        const auto encodable = [&](const machine::StackSlotOperand& at, unsigned bytes) {
            const auto& slot = function_.stack_slots[at.slot.value];
            return encodable_memory_offset(std::int64_t{*slot.frame_offset} + at.offset, bytes);
        };
        for (const auto& block : function_.blocks) for (const auto& inst : block.instructions) {
            const auto bytes = access_bytes(inst);
            if (!bytes) continue;
            for (const auto& operand : inst.operands) {
                const auto* at = std::get_if<machine::StackSlotOperand>(&operand);
                if (!at) continue;
                auto& slot = function_.stack_slots[at->slot.value];
                if (!slot.frame_offset || slot.kind == machine::StackSlotKind::IncomingArgument) continue;
                if (encodable(*at, bytes)) direct.push_back({*at, bytes});
                else if (slot.kind == machine::StackSlotKind::Local && slot.alignment < bytes &&
                         at->offset % static_cast<int>(bytes) == 0) {
                    original.emplace_back(slot.id, slot.alignment);
                    slot.alignment = bytes;
                }
            }
        }
        if (original.empty()) return natural;
        const auto aligned = align_up(machine::place_frame_slots(function_, order, offset), alignment_);
        if (aligned <= natural && std::ranges::all_of(direct, [&](const auto& access) {
                return encodable(access.slot, access.bytes);
            })) return aligned;
        for (auto it = original.rbegin(); it != original.rend(); ++it)
            function_.stack_slots[it->first.value].alignment = it->second;
        (void)machine::place_frame_slots(function_, order, offset);
        return natural;
    }

    machine::StackSlotId save_slot(const Register& reg, std::uint32_t offset) {
        for (auto& slot : function_.stack_slots) {
            if (slot.kind == machine::StackSlotKind::CalleeSave && slot.saved_register == reg) {
                slot.frame_offset = static_cast<std::int32_t>(offset);
                return slot.id;
            }
        }
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function_.stack_slots.size())};
        slot.kind = machine::StackSlotKind::CalleeSave;
        slot.size = (reg.mode.bits + 7U) / 8U;
        slot.alignment = slot.size;
        slot.frame_offset = static_cast<std::int32_t>(offset);
        slot.location = function_.location;
        slot.name = "$save." + register_name(reg.id, 64);
        slot.saved_register = reg;
        function_.stack_slots.push_back(std::move(slot));
        return function_.stack_slots.back().id;
    }

    static bool pairable(Register a, Register b) {
        return a.mode == b.mode && (a.id < first_vector) == (b.id < first_vector);
    }

    static unsigned index_limit(Register first, bool pair) {
        return pair ? 63U * (first.mode.bits / 8U) : 255U;
    }

    bool prefer_positive_offsets(unsigned locals, unsigned saves, unsigned outgoing) const {
        // Cover the extra probe and epilogue adjustment. Count losses
        // too, including unaligned fields that had fitted below FP.
        int gain = 0;
        for (const auto& block : function_.blocks) for (const auto& inst : block.instructions) {
            const auto bytes = access_bytes(inst);
            if (!bytes) continue;
            for (const auto& operand : inst.operands) {
                const auto* at = std::get_if<machine::StackSlotOperand>(&operand);
                if (!at) continue;
                const auto& slot = function_.stack_slots[at->slot.value];
                if (!slot.frame_offset || (slot.kind != machine::StackSlotKind::Local &&
                                           slot.kind != machine::StackSlotKind::Spill)) continue;
                const auto offset = std::int64_t{*slot.frame_offset} + at->offset;
                gain += encodable_memory_offset(offset + saves - outgoing, bytes) -
                        encodable_memory_offset(offset - locals, bytes);
            }
        }
        return gain > 2;
    }

    // Preserve unscaled accesses to packed fields that would otherwise
    // need a scratch register above the signed nine-bit range.
    bool direct_after_shift(std::uint32_t shift) const {
        for (const auto& block : function_.blocks) for (const auto& inst : block.instructions) {
            const auto bytes = access_bytes(inst);
            if (!bytes) continue;
            for (const auto& operand : inst.operands) {
                const auto* at = std::get_if<machine::StackSlotOperand>(&operand);
                if (!at) continue;
                const auto& slot = function_.stack_slots[at->slot.value];
                if (slot.kind != machine::StackSlotKind::Local || !slot.frame_offset) continue;
                const auto offset = std::int64_t{*slot.frame_offset} + at->offset;
                if (encodable_memory_offset(offset, bytes) &&
                    !encodable_memory_offset(offset + shift, bytes)) return false;
            }
        }
        return true;
    }

    // Save transfers in pairs of consecutive slots, offsets from the save
    // area's base.
    std::vector<std::vector<machine::FrameTransfer>> pairs(
        const std::vector<std::pair<Register, machine::StackSlotId>>& pieces, std::uint32_t base) const {
        std::vector<std::vector<machine::FrameTransfer>> result;
        for (std::size_t index = 0; index < pieces.size();) {
            const auto offset = [&](std::size_t item) {
                return *function_.stack_slots[pieces[item].second.value].frame_offset -
                    static_cast<std::int32_t>(base);
            };
            std::vector<machine::FrameTransfer> group{{pieces[index].first, offset(index), pieces[index].second}};
            const bool pair = index + 1 < pieces.size() && pairable(pieces[index].first, pieces[index + 1].first) &&
                offset(index + 1) == offset(index) + (pieces[index].first.mode.bits + 7) / 8 &&
                offset(index) % ((pieces[index].first.mode.bits + 7) / 8) == 0 &&
                offset(index) / ((pieces[index].first.mode.bits + 7) / 8) <= 63;
            if (pair) group.push_back({pieces[index + 1].first, offset(index + 1), pieces[index + 1].second});
            index += pair ? 2 : 1;
            result.push_back(std::move(group));
        }
        return result;
    }

    machine::Instruction transfer(FrameOperation operation, std::int32_t delta,
                                  FrameUpdate update,
                                  std::vector<machine::FrameTransfer> transfers) const {
        FrameEffect effect;
        effect.operation = operation;
        effect.base = gpr(stack_pointer, 64);
        effect.stack_delta = delta;
        effect.update = update;
        effect.transfers = std::move(transfers);
        const bool pair = effect.transfers.size() == 2;
        const auto opcode = operation == FrameOperation::Save
            ? (pair ? Opcode::FrameStp : Opcode::FrameStr)
            : (pair ? Opcode::FrameLdp : Opcode::FrameLdr);
        return machine::frame_instruction(machine_opcode(opcode), std::move(effect),
                                          function_.location);
    }

    machine::Instruction copy(const Register& destination, const Register& source) const {
        FrameEffect effect;
        effect.operation = FrameOperation::CopyBase;
        effect.base = source;
        effect.destination = destination;
        return machine::frame_instruction(machine_opcode(Opcode::FrameMov), std::move(effect),
                                          function_.location);
    }

    void allocate_locals(machine::FrameProgram& program, std::uint32_t locals,
                         bool touched_sp, bool extends_stack) const {
        // Leave at most a quarter of a probe interval untouched before another allocation.
        const auto stack_probe_interval = probe_interval(options_);
        const auto stack_probe_caller_allowance = stack_probe_interval / 4;
        const auto first_step = stack_probe_interval - stack_probe_caller_allowance;
        const auto tail_limit = extends_stack ? stack_probe_caller_allowance : stack_probe_interval;
        const auto gap = touched_sp ? 0U : stack_probe_caller_allowance;
        if (!abi_.interrupt.empty() || locals + gap <= tail_limit) {
            adjust(program.prologue, -static_cast<std::int64_t>(locals));
            return;
        }
        program.target_stack_effects = true;
        const auto sp = program.stack_pointer;
        const auto scratch = gpr(frame_scratch, 64);
        const auto nzcv = flags_register();
        const auto reg = [](Register value) { return machine::RegisterOperand{value}; };
        const auto imm = [](std::uint64_t value) { return machine::ImmediateOperand{value, 0, machine::i64, false}; };
        const auto word = [&](Opcode opcode, std::initializer_list<Register> defs,
                              std::initializer_list<Register> uses,
                              std::initializer_list<machine::Operand> operands) -> machine::Instruction& {
            auto& result = program.prologue.emplace_back();
            result.opcode = opcode;
            result.location = function_.location;
            result.defs = defs;
            result.uses = uses;
            result.operands = operands;
            result.has_side_effects = true;
            return result;
        };
        const auto touch = [&] {
            const auto zero = gpr(zero_register, 64);
            word(Opcode::Store64, {}, {sp}, {reg(zero), reg(sp), imm(0)}).may_store = true;
        };
        const auto step = [&](std::uint32_t bytes) {
            adjust(program.prologue, -static_cast<std::int64_t>(bytes));
            touch();
        };
        if (!touched_sp) {
            const auto bytes = std::min(locals, first_step);
            step(bytes);
            locals -= bytes;
        }
        auto rounded = locals & ~(stack_probe_interval - 1U);
        if (!extends_stack && rounded != 0 && locals == rounded) rounded -= stack_probe_interval;
        // IP0 may be an input or reserved by a custom ABI. The inline
        // sequence needs neither a temporary register nor condition flags.
        const auto has_scratch_input = [&](const machine::Block& block) {
            return std::ranges::any_of(block.instructions, [&](const machine::Instruction& instruction) {
                return std::ranges::any_of(instruction.uses, [&](Register value) {
                    return value.kind == machine::RegisterKind::Physical && value.id == scratch.id;
                });
            });
        };
        const auto& target = *target_for_triple(options_.target);
        if (rounded > 3 * stack_probe_interval &&
            !own_.preserved_bits[frame_scratch] && !own_.preserved_bits[flags] &&
            !register_reserved(target, options_, abi_, "x16") &&
            !register_reserved(target, options_, abi_, "nzcv") &&
            !std::ranges::any_of(function_.blocks, has_scratch_input)) {
            // Use the bottom of the loop as a constant CFA base when sp
            // is the frame base. Split the endpoint into encodable immediates.
            auto base = sp;
            for (auto remaining = rounded; remaining != 0;) {
                const auto bytes = arithmetic_immediate_part(remaining);
                word(Opcode::SubImmediate, {scratch}, {base}, {reg(base), imm(bytes)});
                base = scratch;
                remaining -= bytes;
            }
            word(Opcode::FrameProbeBegin, {}, {scratch}, {reg(scratch), imm(rounded)});
            word(Opcode::SubImmediate, {sp}, {sp}, {reg(sp), imm(stack_probe_interval)});
            touch();
            word(Opcode::Cmp, {nzcv}, {sp, scratch}, {reg(sp), reg(scratch)});
            word(Opcode::BCond, {}, {nzcv},
                 {imm(static_cast<unsigned>(Condition::Ne)), imm(stack_probe_label_bit)});
            auto& end = word(Opcode::FrameProbeEnd, {sp}, {sp}, {});
            end.frame_effect = FrameEffect{FrameOperation::AdjustStack, sp, std::nullopt,
                                           -static_cast<std::int32_t>(rounded), FrameUpdate::None, {}};
        } else {
            for (auto remaining = rounded; remaining != 0; remaining -= stack_probe_interval)
                step(stack_probe_interval);
        }
        const auto remainder = locals - rounded;
        if (remainder > tail_limit) step(remainder);
        else adjust(program.prologue, -static_cast<std::int64_t>(remainder));
    }

    // Keep each adjustment visible to unwind generation.
    void adjust(std::vector<machine::Instruction>& program, std::int64_t delta) const {
        auto remaining = static_cast<std::uint64_t>(delta < 0 ? -delta : delta);
        while (remaining != 0) {
            const auto part = arithmetic_immediate_part(remaining);
            remaining -= part;
            FrameEffect effect;
            effect.operation = FrameOperation::AdjustStack;
            effect.base = gpr(stack_pointer, 64);
            effect.stack_delta = delta < 0 ? -static_cast<std::int32_t>(part)
                                           : static_cast<std::int32_t>(part);
            const auto opcode = delta < 0 ? Opcode::FrameSub : Opcode::FrameAdd;
            program.push_back(machine::frame_instruction(machine_opcode(opcode),
                                                         std::move(effect), function_.location));
        }
    }


    unsigned alignment_{16};
    SelectedFunction& selected_;
    machine::Function& function_;
    const AbiEntry& abi_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const native::CallPreservation& own_;
};

} // namespace

FrameAddress frame_address(const machine::Function& function, const machine::StackSlot& slot) {
    const auto& frame = function.frame;
    const bool realign = frame.program->body_alignment > 16;
    const bool incoming = slot.kind == machine::StackSlotKind::IncomingArgument;
    const bool fixed = slot.kind != machine::StackSlotKind::OutgoingArgument;
    const bool fp = fixed && (frame.dynamic_stack || (realign && incoming));
    return {fp ? frame_pointer : stack_pointer,
            static_cast<std::int64_t>(slot.frame_offset.value_or(0)) - (fp ? frame.local_size : 0U),
            fp && realign && !incoming};
}

// The bytes a frame-slot access of `opcode` transfers; zero for an address.
unsigned memory_access_bytes(Opcode opcode) {
    switch (opcode) {
    case Opcode::LoadU8:
    case Opcode::LoadS8:
    case Opcode::Store8: return 1;
    case Opcode::LoadU16:
    case Opcode::LoadS16:
    case Opcode::Store16: return 2;
    case Opcode::Load32:
    case Opcode::LoadS32:
    case Opcode::Store32: return 4;
    case Opcode::Load64:
    case Opcode::Store64: return 8;
    case Opcode::VariadicSave128:
    case Opcode::Load128:
    case Opcode::Store128: return 16;
    default: return 0;
    }
}

bool mark_frame_accesses(machine::Function& function, const AbiEntry& abi,
    const CompilerOptions& options, Diagnostics& diagnostics) {
    const auto scratch = gpr(access_scratch(function), 64);
    std::vector<std::optional<machine::StackSlotId>> homes(function.virtual_registers.size());
    for (const auto& slot : function.stack_slots) if (slot.spill_for) homes[slot.spill_for->value] = slot.id;
    bool far = false;
    for (auto& block : function.blocks) for (auto& instruction : block.instructions) {
        const auto check = [&](const machine::StackSlotOperand& stack, unsigned bytes, bool predicted = false) {
            const auto& slot = function.stack_slots[stack.slot.value];
            const auto at = frame_address(function, slot);
            if (!at.mask_base && encodable_memory_offset(at.offset + stack.offset, bytes)) return;
            far = true;
            if (std::find(instruction.clobbers.begin(), instruction.clobbers.end(), scratch) != instruction.clobbers.end()) return;
            if (!predicted && scratch.id == frame_scratch &&
                register_reserved(*target_for_triple(options.target), options, abi, "x16")) {
                diagnostics.error(instruction.location, "large AArch64 frame access requires reserved register x16");
            }
            instruction.clobbers.push_back(scratch);
        };
        const auto bytes = access_bytes(instruction);
        if (bytes) for (const auto& operand : instruction.operands) {
            if (const auto* stack = std::get_if<machine::StackSlotOperand>(&operand)) check(*stack, bytes);
        }
        if (instruction.opcode == Opcode::Phi) {
            for (const auto* regs : {&instruction.defs, &instruction.uses}) for (auto reg : *regs) {
                if (reg.kind == machine::RegisterKind::Virtual && !function.virtual_register_assignments[reg.id] && homes[reg.id])
                    check({*homes[reg.id], 0, reg.mode}, (reg.mode.bits + 7U) / 8U, true);
            }
            for (const auto& slot : function.stack_slots) if (slot.name == "$phi.cycle") check({slot.id, 0, machine::i8}, 1, true);
        }
    }
    return far;
}

void shrink_wrap_frame(machine::Function& function, const hir::Function& entity,
                       const hir::Module& hir, const native::CallPreservation& own,
                       const CompilerOptions& options) {
    const auto special = [](const FunctionDecl* decl) {
        return decl && decl->attribute("returns_twice");
    };
    const auto& program = *function.frame.program;
    if (!options.shrink_wrap || options.unwind_tables || options.asynchronous_unwind_tables ||
        options.unwind_model != UnwindModel::None ||
        function.frame.dynamic_stack || function.frame.elide_incoming_saves ||
        program.target_stack_effects || program.prologue.empty() || special(entity.definition) ||
        std::ranges::any_of(entity.declarations, special) ||
        !machine::may_return(function) ||
        std::ranges::any_of(function.labels, [&](const auto& label) {
            return hir.labels.at(label.label.value).is_global;
        }) ||
        std::ranges::any_of(function.blocks, [](const machine::Block& block) {
            return !block.instructions.empty() &&
                block.instructions.back().kind == machine::InstructionKind::IndirectBranch &&
                !block.instructions.back().exhaustive_targets;
        })) return;

    const auto is_phi = [](const machine::Instruction&) { return false; };
    // All ABI copies are explicit at this point, including PHI edge copies.
    function.frame.prologue_block =
        machine::place_prologue(function, machine::frame_blocks(function, is_phi, true));

    if (!options.shrink_wrap_separate) return;
    // Retain the lowest save if removing it could exceed the probe bound.
    std::optional<std::uint32_t> anchor;
    const auto stack_probe_interval = probe_interval(options);
    const auto stack_probe_caller_allowance = stack_probe_interval / 4;
    if (program.stack_size > stack_probe_interval - stack_probe_caller_allowance ||
        (program.stack_size > stack_probe_caller_allowance && makes_calls(function, false))) {
        const auto save = std::ranges::find_if(program.prologue, [](const auto& instruction) {
            return instruction.frame_effect && instruction.frame_effect->operation == FrameOperation::Save;
        });
        if (save != program.prologue.end()) anchor = save->frame_effect->transfers.front().reg.id;
    }
    native::ComponentRules rules;
    rules.separable = [&](machine::PhysicalRegisterId reg) {
        return reg.value != anchor && reg.value != link_register &&
            !(reg.value == frame_pointer && function.frame.has_frame_pointer) &&
            std::ranges::find(function.callee_saved_registers, reg) !=
                function.callee_saved_registers.end();
    };
    rules.covers = [](machine::PhysicalRegisterId reg) {
        return std::vector{machine::FrameRegisterView{Register::physical_register(reg, {1})}};
    };
    rules.kept_bits = [&](machine::PhysicalRegisterId reg) {
        return own.preserved_bits[reg.value];
    };
    rules.is_phi = is_phi;
    rules.is_tail = [](const machine::Instruction& instruction) {
        return instruction.tail_transfer;
    };
    rules.prepare_transfer = [&](machine::Instruction& word) {
        auto& effect = *word.frame_effect;
        word.debug_continuation = true;
        // The frame program addresses the save area before allocating locals
        // and after releasing them. Body transfers address the assigned slot.
        for (auto& piece : effect.transfers) {
            piece.offset = *function.stack_slots[piece.slot->value].frame_offset;
        }
        const auto& first = effect.transfers.front();
        const auto scale = first.reg.mode.bits / 8;
        const auto reach = effect.transfers.size() == 2 ? 63 : 4095;
        return first.offset % scale == 0 && first.offset / scale <= reach;
    };
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    const bool separate = native::wrap_components_separately(function, size, rules);
    // The probe anchor moves with the whole frame. Its live ranges
    // must now constrain the placement like any other saved register.
    anchor.reset();
    (void)native::wrap_frame_regions(function, machine::frame_blocks(function, is_phi, true), size, rules);
    if (!separate || function.debug_states.empty()) return;

    // Locations have already been resolved. A separate restore can bring
    // the caller's register back well before the ordinary frame exit.
    for (const auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            const auto& effect = block.instructions[i].frame_effect;
            if (!effect || effect->operation != FrameOperation::Restore) continue;
            for (const auto& piece : effect->transfers)
                native::end_register_locations(function, block.id, i + 1, piece.reg.id);
        }
    }
}

bool check_naked_writes(const SelectedFunction& selected, const hir::Function& entity, Diagnostics& diagnostics) {
    const bool memory = std::ranges::find(entity.clobbers, "memory") != entity.clobbers.end();
    std::set<std::uint32_t> seen;
    std::string missing;
    SourceLocation first;
    bool valid = true;
    const auto add = [&](SourceLocation location, const std::string& name) {
        if (missing.empty()) first = location;
        else missing += ", ";
        missing += '"' + name + '"';
    };
    bool store = false;
    machine::for_each_instruction(selected.function, [&](const auto& instruction) {
        if (!memory && !store && instruction.may_store && !instruction.spill_value) {
            add(instruction.location, "memory");
            store = true;
        }
        for (const auto* regs : {&instruction.defs, &instruction.clobbers}) {
            for (auto reg : *regs) {
                if (reg.kind != machine::RegisterKind::Physical || reg.id == zero_register ||
                    native::naked_writable(entity, selected.result_registers, reg.id, target_facts()) ||
                    !seen.insert(reg.id).second) continue;
                const auto name = machine_names().physical_register({reg.id}, reg.mode);
                if (reg.id == frame_pointer) {
                    diagnostics.error(instruction.location, "AArch64 naked function cannot write the frame pointer '" +
                                      name + "'");
                    valid = false;
                } else {
                    add(instruction.location, name);
                }
            }
        }
    });
    if (!missing.empty()) {
        diagnostics.error(first, "AArch64 naked function needs clobber(" + missing + ")");
        valid = false;
    }
    return valid;
}

bool finalize_frame(SelectedFunction& selected, const hir::Function& entity, const AbiEntry& abi, const native::CallPreservation& own,
                    const CompilerOptions& options, Diagnostics& diagnostics, bool& needs_scratch) {
    needs_scratch = false;
    if (entity.naked) {
        auto& function = selected.function;
        if (!check_naked_writes(selected, entity, diagnostics)) return false;
        const bool valid = !function.frame.dynamic_stack &&
            std::ranges::all_of(function.stack_slots, [](const auto& slot) { return slot.elided; });
        if (!valid)
            diagnostics.error(entity.location, "AArch64 naked function requires a stack slot or a spill");
        function.frame.has_frame_pointer = false;
        function.frame.finalized = true;
        auto& program = function.frame.program.emplace();
        program.stack_pointer = gpr(stack_pointer, 64);
        program.entry_alignment = program.body_alignment = 16;
        return valid;
    }
    return FrameLowering(selected, abi, own, options, diagnostics).run(needs_scratch);
}

} // namespace cross::aarch64
