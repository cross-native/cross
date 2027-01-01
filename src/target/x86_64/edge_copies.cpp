// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/block_layout.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/floating_forms.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

// Integer phi moves have scalar forms up to a qword and a two-qword form
// for i128. Other byte widths belong to records held in frame homes.
bool block_phi_mode(machine::IntegerMode mode) {
    return mode.bits > 128 || !std::has_single_bit(mode.bits);
}

} // namespace

// The scalar phi copies of the edge from `predecessor` to `successor`,
// as (source, phi) pairs.
std::vector<std::pair<machine::Register, const machine::Instruction*>>
AssemblyEmitter::scalar_edge_copies(const machine::Function& function,
                   machine::BlockId predecessor,
                   machine::BlockId successor) const {
    std::vector<std::pair<machine::Register, const machine::Instruction*>>
        result;
    for (const auto& value : block(function, successor).instructions) {
        if (value.kind != machine::InstructionKind::Target ||
            (value.opcode != Opcode::Phi && value.opcode != Opcode::Fphi &&
             value.opcode != Opcode::Vphi)) {
            continue;
        }
        for (std::size_t index = 0;
             index + 1 < value.operands.size(); index += 2) {
            if (std::get<machine::BlockOperand>(value.operands[index])
                    .target != predecessor) {
                continue;
            }
            result.emplace_back(std::get<machine::RegisterOperand>(
                                    value.operands[index + 1]).value,
                                &value);
            break;
        }
    }
    return result;
}

// A phi copy that both edges of a conditional branch perform runs once
// before the branch, when no other copy of either edge reads its
// destination, the branch operands are in registers other than that
// destination, and one side of the copy is a register. The edges then
// skip it.
void AssemblyEmitter::hoist_shared_edge_copies(const machine::Function& function,
                              machine::BlockId predecessor,
                              const machine::Instruction& branch,
                              machine::BlockId truth,
                              machine::BlockId falsity,
                              std::vector<machine::Instruction>& code) {
    if (truth == falsity ||
        branch.condition_predicate == Opcode::VcmpNone ||
        branch.condition_predicate == Opcode::VtestNone) {
        return;
    }
    const auto& location = *copy_locations_;
    const auto in_register = [&](machine::Register reg) {
        return assigned_integer_register(function, reg) ||
               assigned_simd_register(function, reg);
    };
    if (!std::all_of(branch.uses.begin(), branch.uses.end(),
                     in_register)) {
        return;
    }
    const auto truth_copies =
        scalar_edge_copies(function, predecessor, truth);
    const auto falsity_copies =
        scalar_edge_copies(function, predecessor, falsity);
    const auto reads = [&](const auto& copies, const CopyLocation& target,
                           const machine::Instruction* phi) {
        return std::any_of(
            copies.begin(), copies.end(), [&](const auto& copy) {
                return copy.second != phi &&
                       location(copy.first) == target;
            });
    };
    for (const auto& [source, phi] : truth_copies) {
        const auto target = phi->defs.front();
        const bool scalar =
            (phi->opcode == Opcode::Phi ||
             (phi->opcode == Opcode::Fphi &&
              (target.mode.bits == 32 || target.mode.bits == 64))) &&
            target.mode.bits <= 64;
        if (!scalar || location(source) == location(target) ||
            (!in_register(source) && !in_register(target))) {
            continue;
        }
        const auto shared = std::find_if(
            falsity_copies.begin(), falsity_copies.end(),
            [&](const auto& copy) {
                return copy.second->opcode == phi->opcode &&
                       copy.second->defs.front().mode == target.mode &&
                       location(copy.first) == location(source) &&
                       location(copy.second->defs.front()) ==
                           location(target);
            });
        if (shared == falsity_copies.end() ||
            reads(truth_copies, location(target), phi) ||
            reads(falsity_copies, location(target), shared->second) ||
            std::any_of(branch.uses.begin(), branch.uses.end(),
                        [&](machine::Register use) {
                            return location(use) == location(target);
                        })) {
            continue;
        }
        append_direct_phi_copy(function, code, branch, source, target, decode_opcode(phi->opcode));
        hoisted_edge_copies_.insert({predecessor.value, target.id});
        hoisted_edge_copies_.insert(
            {predecessor.value, shared->second->defs.front().id});
    }
}

void AssemblyEmitter::hoist_dead_edge_copies(const machine::Function& function,
                            machine::BlockId predecessor,
                            const machine::Instruction& branch,
                            machine::BlockId truth, machine::BlockId falsity,
                            std::vector<machine::Instruction>& code) {
    if (!options_.cprop_registers || truth == falsity ||
        has_property(branch.condition_predicate, OpcodeProperty::Vector) ||
        has_property(branch.condition_predicate, OpcodeProperty::Floating) ||
        !std::all_of(branch.uses.begin(), branch.uses.end(), [&](auto reg) {
            return (reg.kind == machine::RegisterKind::Physical &&
                    reg.id == flags_storage.value) || assigned_integer_register(function, reg);
        })) return;
    const auto& location = *copy_locations_;
    const auto true_copies = scalar_edge_copies(function, predecessor, truth);
    const auto false_copies = scalar_edge_copies(function, predecessor, falsity);
    const auto aliases = [&](machine::Register reg, CopyLocation target) {
        return location(reg) == target ||
            (reg.kind == machine::RegisterKind::Physical &&
             target.kind == CopyLocation::Kind::Physical && reg.id == target.id);
    };
    const auto try_edge = [&](const auto& copies, machine::BlockId other) {
        for (const auto& [source, phi] : copies) {
            const auto target = phi->defs.front();
            if (phi->opcode != Opcode::Phi || target.mode.bits > 64 ||
                !assigned_integer_register(function, source) ||
                !assigned_integer_register(function, target) ||
                location(source) == location(target) ||
                hoisted_edge_copies_.contains({predecessor.value, target.id})) continue;
            const auto destination = location(target);
            const auto already_written = [&](const auto& edge) {
                return std::any_of(edge.begin(), edge.end(), [&](const auto& copy) {
                    return location(copy.second->defs.front()) == destination &&
                        hoisted_edge_copies_.contains(
                            {predecessor.value, copy.second->defs.front().id});
                });
            };
            if (already_written(true_copies) || already_written(false_copies)) continue;
            const auto reads = [&](const auto& edge) {
                return std::any_of(edge.begin(), edge.end(), [&](const auto& copy) {
                    return aliases(copy.first, destination);
                });
            };
            if (reads(true_copies) || reads(false_copies) ||
                std::any_of(branch.uses.begin(), branch.uses.end(), [&](auto reg) {
                    return aliases(reg, destination);
                }) || std::any_of(branch.clobbers.begin(), branch.clobbers.end(), [&](auto reg) {
                    return aliases(reg, destination);
                })) continue;
            std::unordered_set<std::uint32_t> visited;
            const auto live = [&](auto&& self, machine::BlockId from,
                                  machine::BlockId to) -> bool {
                const auto edge = scalar_edge_copies(function, from, to);
                if (reads(edge)) return true;
                if (std::any_of(edge.begin(), edge.end(), [&](const auto& copy) {
                        return copy.second->defs.front().mode.bits >= 32 &&
                            aliases(copy.second->defs.front(), destination);
                    })) return false;
                // A cycle with no intervening definition is conservative.
                if (!visited.insert(to.value).second) return true;
                const auto& next = block(function, to);
                for (const auto& value : next.instructions) {
                    if (value.opcode == Opcode::Phi || value.opcode == Opcode::Fphi ||
                        value.opcode == Opcode::Vphi) continue;
                    if (std::any_of(value.uses.begin(), value.uses.end(), [&](auto reg) {
                            return aliases(reg, destination);
                        })) return true;
                    const auto writes = [&](const auto& regs) {
                        return std::any_of(regs.begin(), regs.end(), [&](auto reg) {
                            return reg.mode.bits >= 32 && aliases(reg, destination);
                        });
                    };
                    if (writes(value.defs)) return false;
                }
                for (const auto successor : next.successors)
                    if (self(self, to, successor)) return true;
                return false;
            };
            if (live(live, predecessor, other)) continue;
            append_direct_phi_copy(function, code, branch, source, target, Opcode::Phi);
            hoisted_edge_copies_.insert({predecessor.value, target.id});
        }
    };
    try_edge(true_copies, falsity);
    try_edge(false_copies, truth);
}

machine::Operand AssemblyEmitter::phi_operand(const machine::Function& function, machine::Register value) const {
    if (const auto unit = register_unit(function, value)) {
        return register_operand(machine::Register::physical_register(
            {static_cast<std::uint32_t>(*unit)}, value.mode));
    }
    return stack_operand(function.stack_slots[spill_homes_[value.id]].id, value.mode);
}

machine::Operand AssemblyEmitter::phi_source(const machine::Function& function, machine::Register value,
                            Opcode phi) const {
    if (value.kind == machine::RegisterKind::Virtual && !register_unit(function, value)) {
        if (const auto* literal = rematerialized_immediate(function, value);
            literal && ((phi == Opcode::Fphi && value.mode.bits <= 64) ||
                        (phi == Opcode::Vphi && is_rematerialized_zero_vector(function, value)))) {
            return *literal;
        }
    }
    return phi_operand(function, value);
}

void AssemblyEmitter::append_direct_phi_copy(const machine::Function& function, std::vector<machine::Instruction>& code,
                            const machine::Instruction& branch, machine::Register source,
                            machine::Register target, Opcode phi) {
    auto from = phi_source(function, source, phi);
    const auto op = std::holds_alternative<machine::ImmediateOperand>(from)
        ? Opcode::PhiLiteral : Opcode::PhiMove;
    append_location_move(code, branch, op, from, phi_operand(function, target));
}

// A temporary has its own location in the parallel assignment. Allocate its
// frame home on first use, before frame layout, at the largest size requested.
machine::StackSlotOperand AssemblyEmitter::edge_home(machine::Function& function, std::string_view name,
                                           machine::IntegerMode mode) {
    auto slot = std::ranges::find(function.stack_slots, name, &machine::StackSlot::name);
    if (slot == function.stack_slots.end()) {
        auto& home = function.stack_slots.emplace_back();
        home.id = {static_cast<std::uint32_t>(function.stack_slots.size() - 1)};
        home.kind = machine::StackSlotKind::Spill;
        home.name = name;
        home.location = function.location;
        slot = std::prev(function.stack_slots.end());
    }
    slot->size = std::max(slot->size, mode_bytes(mode));
    slot->alignment = std::max(slot->alignment, mode_alignment(mode));
    return {slot->id, 0, mode};
}

// Only the staging operands in this short instruction sequence are
// virtual. Their IDs name preferred physical registers until the parallel
// assignment has selected noninterfering registers for this transfer.
std::vector<machine::Instruction> AssemblyEmitter::expand_phi_copy(const machine::Function& function, const PhiCopy& copy,
                                                   const machine::Instruction& branch) const {
    std::vector<machine::Instruction> code;
    const auto scratch = [](std::string_view name, machine::IntegerMode mode) {
        return register_operand(machine::Register::virtual_register({find_register_view(name)->storage_id}, mode));
    };
    const auto chunk = [](machine::Operand operand, unsigned offset, machine::IntegerMode mode) {
        if (auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) {
            slot->offset += static_cast<std::int32_t>(offset);
            slot->mode = mode;
        }
        return operand;
    };
    const auto move = [&](Opcode op, machine::Operand from, machine::Operand to) {
        append_location_move(code, branch, op, std::move(from), std::move(to));
    };
    const bool stack_source = std::holds_alternative<machine::StackSlotOperand>(copy.from);
    const bool stack_target = std::holds_alternative<machine::StackSlotOperand>(copy.to);
    const bool immediate = std::holds_alternative<machine::ImmediateOperand>(copy.from);
    if (copy.phi == Opcode::Fphi && copy.mode.bits == 80 && stack_source && stack_target &&
        options_.register_allocation && function.labels.empty()) {
        const auto top = register_operand(x87_top());
        move(Opcode::X87SlotLoad, copy.from, top);
        move(Opcode::X87SlotStore, top, copy.to);
        return code;
    }
    if (copy.phi == Opcode::Phi && copy.mode.bits == 128) {
        const auto lo = scratch("rax", machine::i64), hi = scratch("rdx", machine::i64);
        move(Opcode::PhiMove, chunk(copy.from, 0, machine::i64), lo);
        move(Opcode::PhiMove, chunk(copy.from, 8, machine::i64), hi);
        move(Opcode::PhiMove, lo, chunk(copy.to, 0, machine::i64));
        move(Opcode::PhiMove, hi, chunk(copy.to, 8, machine::i64));
        return code;
    }
    const auto simd_register = [](const machine::Operand& operand) {
        const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
        return reg && canonical_storage_view({reg->value.id})->register_class == RegisterClass::simd;
    };
    const bool vector = copy.phi == Opcode::Vphi;
    const auto bytes = representation_bytes(copy.mode);
    const auto limit = vector ? memory_vector_width(processor(), {machine::RegisterKind::Virtual, 0, copy.mode}) / 8U : 16U;
    for (unsigned offset = 0; offset < bytes;) {
        const auto size = std::min(limit, std::bit_floor(bytes - offset));
        const machine::IntegerMode width{static_cast<std::uint16_t>(size * 8)};
        const auto from = chunk(copy.from, offset, width), to = chunk(copy.to, offset, width);
        const bool packed = vector || size >= 16;
        const bool floating = copy.phi == Opcode::Fphi && copy.mode.bits <= 64;
        auto op = packed ? Opcode::PackedMove : Opcode::PhiMove;
        if (copy.phi == Opcode::Phi && (simd_register(from) || simd_register(to))) {
            // An integer cycle parked in an XMM register uses MOVD/Q.
            // Byte and word frame homes instead park in a GPR.
            op = Opcode::PhiBits;
        }
        const bool stage = stack_target && (immediate || stack_source);
        const auto dest = stage ? scratch(packed || floating ? (immediate && !vector ? "xmm2" : "xmm0") : "rax", width) : to;
        if (vector && immediate) {
            auto zero = layout_step(branch, Opcode::PackedZero);
            zero.defs = {std::get<machine::RegisterOperand>(dest).value};
            code.push_back(std::move(zero));
        } else {
            move(immediate ? Opcode::PhiLiteral : op, from, dest);
        }
        if (stage) move(op, dest, to);
        offset += size;
    }
    return code;
}

std::vector<machine::Instruction> AssemblyEmitter::lower_edge_copies(machine::Function& function,
                                                     machine::BlockId predecessor,
                                                     machine::BlockId successor,
                                                     const machine::Instruction& branch,
                                                     std::optional<native::MachineLiveness>& live) {
    std::vector<machine::Instruction> code;
    std::vector<PhiCopy> copies;
    native::LiveSet written;
    const auto& location = *copy_locations_;
    for (const auto& [source, phi] : scalar_edge_copies(function, predecessor, successor)) {
        const auto target = phi->defs.front();
        const auto key = [&](machine::Register value) {
            if (const auto unit = register_unit(function, value))
                return CopyLocation{CopyLocation::Kind::Physical, static_cast<std::uint32_t>(*unit)};
            return location(value);
        };
        const auto src = key(source), dst = key(target);
        if (src == dst || hoisted_edge_copies_.contains({predecessor.value, target.id})) {
            if (const auto unit = register_unit(function, target)) written.insert(*unit);
            continue;
        }
        const auto op = decode_opcode(phi->opcode);
        auto& copy = copies.emplace_back(PhiCopy{phi_source(function, source, op), phi_operand(function, target),
                                                  src, dst, target.mode, op, {}});
        copy.moves = expand_phi_copy(function, copy, branch);
    }
    if (copies.empty()) return code;
    const auto& entity = hir_.function(function.source);

    // Only live-through registers and completed results survive every
    // remaining transfer. Pending sources (including a parked cycle) also
    // exclude their registers until their last reader has run.
    if (!live) live = native::unit_liveness(function, flags_storage.value + 1, phi_instruction, true);
    written.unite(live->blocks[live->index(successor)].in);
    const auto blocked = [&](std::uint32_t id) {
        return written.contains(id) || std::ranges::any_of(copies, [&](const PhiCopy& copy) {
            const auto* source = std::get_if<machine::RegisterOperand>(&copy.from);
            return source && source->value.id == id;
        });
    };
    const unsigned simd_width = processor().has_feature(Feature::Avx512f) ? 512
                              : processor().has_feature(Feature::Avx) ? 256 : 128;
    const auto choose = [&](bool simd, const RegisterView* preferred, const native::LiveSet& occupied, bool borrow) -> const RegisterView* {
        const auto available = [&](const RegisterView* reg) {
            if (!reg || occupied.contains(reg->storage_id) || (simd ? reg->register_class != RegisterClass::simd || reg->storage_id >= 32
                              : reg->register_class != RegisterClass::integer) ||
                reg->storage_name == "rsp" || reg->storage_name == "rbp" ||
                function.frame.cfa_anchor_register == machine::PhysicalRegisterId{reg->storage_id} ||
                register_reserved(processor().target(), options_, *abi_model(function.abi), reg->storage_name) ||
                std::ranges::any_of(function.stack_slots, [&](const auto& slot) {
                    return slot.hard_register && machine_register_view(*slot.hard_register)->storage_id == reg->storage_id;
                })) return false;
            // A naked body has no frame in which to park a borrowed
            // register, even if an edge happens to precede a stack switch.
            if (entity.naked)
                return !borrow && !blocked(reg->storage_id) &&
                    std::ranges::any_of(entity.clobbers, [&](const auto& name) {
                        const auto* view = find_register_view(name);
                        return view && view->storage_id == reg->storage_id;
                    });
            return borrow || (!blocked(reg->storage_id) &&
                (([&] {
                     const auto range = preserved_register_range(hir_, dynamic_plans_, function.source, std::nullopt, *reg);
                     return range.begin == range.end || range.begin >= (simd ? simd_width : 64U);
                 }()) ||
                 std::ranges::any_of(function.stack_slots, [&](const auto& slot) {
                     return slot.saved_register && slot.saved_register->id == reg->storage_id &&
                            slot.size * 8 >= (simd ? simd_width : 64U);
                 })));
        };
        if (available(preferred)) return preferred;
        for (const auto* reg : canonical_register_views()) {
            if (available(reg)) return reg;
        }
        return nullptr;
    };
    const auto move = [&](Opcode op, machine::Operand from, machine::Operand to) {
        append_location_move(code, branch, op, std::move(from), std::move(to));
    };
    const auto emit = [&](std::vector<machine::Instruction> moves) {
        native::LiveSet occupied;
        std::vector<std::pair<machine::RegisterOperand, machine::StackSlotOperand>> borrowed;
        std::unordered_map<std::uint32_t, std::uint32_t> assignments;
        for (const auto& step : moves) {
            for (const auto def : step.defs) {
                if (def.kind != machine::RegisterKind::Virtual || assignments.contains(def.id)) continue;
                const auto* preferred = canonical_storage_view({def.id});
                const bool simd = preferred->register_class == RegisterClass::simd;
                auto* reg = choose(simd, preferred, occupied, false);
                if (!reg) {
                    reg = choose(simd, preferred, occupied, true);
                    if (!reg) {
                        diagnostics_.error(branch.location, "no unreserved register for machine phi transfer");
                        return;
                    }
                    const machine::RegisterOperand full{machine::Register::physical_register({reg->storage_id},
                        {static_cast<std::uint16_t>(simd ? simd_width : 64)})};
                    const auto slot = edge_home(function, "$edge.scratch." + std::string(preferred->name), full.value.mode);
                    move(simd ? Opcode::PackedMove : Opcode::PhiMove, full, slot);
                    borrowed.emplace_back(full, slot);
                }
                occupied.insert(reg->storage_id);
                assignments.emplace(def.id, reg->storage_id);
            }
        }
        const auto assign = [&](machine::Register& reg) {
            if (reg.kind == machine::RegisterKind::Virtual)
                reg = machine::Register::physical_register({assignments.at(reg.id)}, reg.mode);
        };
        for (auto& step : moves) {
            for (auto& def : step.defs) assign(def);
            for (auto& use : step.uses) assign(use);
            for (auto& op : step.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&op)) assign(reg->value);
            }
            code.push_back(std::move(step));
        }
        for (const auto& [reg, slot] : borrowed)
            move(reg.value.mode.bits > 64 ? Opcode::PackedMove : Opcode::PhiMove, slot, reg);
    };

    while (!copies.empty()) {
        auto ready = copies.end();
        for (auto it = copies.begin(); it != copies.end(); ++it) {
            if (std::ranges::any_of(copies, [&](const PhiCopy& reader) { return reader.source == it->target; }))
                continue;
            if (ready == copies.end()) ready = it;
            // Prefer consuming a pending source before reassigning a
            // staging register. A live-through or completed result cannot
            // be freed by reordering and is handled by scratch selection.
            if (std::ranges::none_of(it->moves, [&](const auto& step) {
                return std::ranges::any_of(step.defs, [&](auto reg) {
                    return reg.kind == machine::RegisterKind::Virtual && !written.contains(reg.id) && blocked(reg.id);
                });
            })) {
                ready = it;
                break;
            }
        }
        if (ready != copies.end()) {
            emit(std::move(ready->moves));
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&ready->to)) written.insert(reg->value.id);
            copies.erase(ready);
            continue;
        }

        // With no sinks, the remaining moves form disjoint cycles. A
        // register swap needs no scratch. Otherwise redirect the readers
        // of one location to an explicit register or frame temporary.
        auto& first = copies.front();
        const auto reader = std::ranges::find(copies, first.target, &PhiCopy::source);
        if (first.phi == Opcode::Phi && reader->phi == Opcode::Phi &&
            first.mode == machine::i64 && reader->mode == machine::i64 &&
            reader->target == first.source && std::holds_alternative<machine::RegisterOperand>(first.from) &&
            std::holds_alternative<machine::RegisterOperand>(first.to)) {
            move(Opcode::PhiExchange, first.from, first.to);
            written.insert(std::get<machine::RegisterOperand>(first.from).value.id);
            written.insert(std::get<machine::RegisterOperand>(first.to).value.id);
            copies.erase(reader);
            copies.erase(copies.begin());
            continue;
        }
        auto save = *reader;
        // Integer register cycles can park the full GPR in an XMM
        // register. MOVD/Q also serves 32- and 64-bit frame homes.
        const bool integer = save.phi == Opcode::Phi;
        const bool xmm_cycle = !integer || (save.mode.bits >= 32 ||
            (std::holds_alternative<machine::RegisterOperand>(save.from) &&
             std::holds_alternative<machine::RegisterOperand>(save.to)));
        const auto* scratch = save.mode.bits <= 64 && !block_phi_mode(save.mode)
            ? choose(xmm_cycle, find_register_view(xmm_cycle ? "xmm2" : "rax"), {}, false) : nullptr;
        if (scratch && integer && xmm_cycle && std::holds_alternative<machine::RegisterOperand>(save.from)) {
            save.mode = machine::i64;
            std::get<machine::RegisterOperand>(save.from).value.mode = save.mode;
        }
        if (scratch) {
            save.to = register_operand(machine::Register::physical_register({scratch->storage_id}, save.mode));
            save.target = {CopyLocation::Kind::Physical, scratch->storage_id};
        } else if (entity.naked) {
            diagnostics_.error(branch.location, "naked register cycle requires another clobbered register");
            return code;
        } else {
            save.to = edge_home(function, "$edge.parallel", save.mode);
            save.target = {CopyLocation::Kind::Temporary};
        }
        emit(expand_phi_copy(function, save, branch));
        for (auto& copy : copies) {
            if (copy.source == save.source) {
                copy.from = save.to;
                if (scratch && integer && xmm_cycle && std::holds_alternative<machine::RegisterOperand>(copy.to)) {
                    copy.mode = machine::i64;
                    std::get<machine::RegisterOperand>(copy.to).value.mode = copy.mode;
                }
                copy.source = save.target;
                copy.moves = expand_phi_copy(function, copy, branch);
            }
        }
    }
    return code;
}

const machine::EdgeProgram* AssemblyEmitter::edge_program(const machine::Function& function,
                                         machine::BlockId source,
                                         std::optional<machine::BlockId> target) const {
    const auto& programs = block(function, source).edge_programs;
    const auto found = std::ranges::find(programs, target, &machine::EdgeProgram::target);
    return found == programs.end() ? nullptr : &*found;
}

void MachineLowerer::prepare_edge_programs() {
    if (std::ranges::none_of(current_.blocks, [](const auto& block) {
            return std::ranges::any_of(block.instructions, phi_instruction);
        })) return;
    machine::Module module;
    AssemblyEmitter emitter(module, hir_, manual_plans_, dynamic_plans_, subtarget_, options_, diagnostics_);
    emitter.plan_edge_programs(current_);
}

} // namespace cross::x86_64
