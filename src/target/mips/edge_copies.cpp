// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_verifier.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// Serialize allocated PHIs while their original edges still describe
// simultaneous reads. A colored input on the rewritten edge names the
// register delivered by the program. Frame results are the edge stores.
// A computed jump carries one value to each of its possible PHI
// successors. Give each such edge a direct branch on which the normal
// parallel-copy pass can place that edge's unique program. The final
// indirect jump still accepts destinations outside this function.
void MachineLowerer::expose_indirect_phi_edges(machine::Function& function) {
    using Id = machine::BlockId;
    using Kind = machine::InstructionKind;
    const auto count = function.blocks.size();
    for (unsigned b = 0; b < count; ++b) {
        const Id root{b};
        auto& block = function.blocks[b];
        if (block.successors.size() < 2 || block.instructions.empty() ||
            block.instructions.back().kind != Kind::IndirectBranch) continue;
        std::vector<Id> tests, others;
        for (auto target : block.successors) {
            auto& output = std::ranges::any_of(function.blocks[target.value].instructions, phi_instruction)
                ? tests : others;
            if (std::ranges::find(output, target) == output.end()) output.push_back(target);
        }
        if (tests.empty()) continue;
        auto jump = std::move(block.instructions.back());
        block.instructions.pop_back();
        const auto dest = jump.uses.front();
        const auto retarget = [&](Id target, Id from) {
            auto& next = function.blocks[target.value];
            std::ranges::replace(next.predecessors, root, from);
            for (auto& phi : next.instructions) {
                if (!phi_instruction(phi)) continue;
                for (auto& operand : phi.operands) {
                    auto* edge = std::get_if<machine::BlockOperand>(&operand);
                    if (edge && edge->target == root) edge->target = from;
                }
            }
        };
        Id from = root;
        std::vector<Id> layout;
        for (auto target : tests) {
            const Id otherwise{static_cast<std::uint32_t>(function.blocks.size())};
            auto address = create_integer_temporary(function, dest.mode, jump.location, "phi.target");
            auto label = target_instruction(Opcode::LabelAddress, jump.location);
            label.inline_site = jump.inline_site;
            label.defs = {address};
            label.operands = {block_operand(target)};
            auto& pred = function.blocks[from.value];
            pred.instructions.push_back(std::move(label));
            auto branch = jump;
            branch.kind = Kind::ConditionalBranch;
            branch.condition_predicate = Opcode::CmpEq;
            branch.uses = {dest, address};
            branch.operands = {register_operand(dest), block_operand(target), block_operand(otherwise)};
            pred.instructions.push_back(std::move(branch));
            pred.successors = {target, otherwise};
            retarget(target, from);
            machine::Block tail;
            tail.id = otherwise;
            tail.location = jump.location;
            tail.reachable = pred.reachable;
            tail.cold = pred.cold;
            tail.origins = pred.origins;
            tail.predecessors = {from};
            function.blocks.push_back(std::move(tail));
            layout.push_back(otherwise);
            from = otherwise;
        }
        for (auto target : others) retarget(target, from);
        jump.operands = {register_operand(dest)};
        for (auto target : others) jump.operands.push_back(block_operand(target));
        function.blocks[from.value].instructions.push_back(std::move(jump));
        function.blocks[from.value].successors = std::move(others);
        const auto at = std::ranges::find(function.layout, root);
        if (at != function.layout.end()) function.layout.insert(at + 1, layout.begin(), layout.end());
    }
}

// Whether an access to some frame slot may need an address of its own.
// A realigned or growing frame has no layout before final selection,
// so bound it. Leave room for saves and for the cells that break cycles.
bool MachineLowerer::distant_slots(const machine::Function& function) const {
    std::int64_t placed = 0, bound = 0, area = 0;
    for (const auto& slot : function.stack_slots) {
        if (slot.elided) continue;
        bound += std::int64_t{slot.size} + slot.alignment;
        if (slot.frame_offset) placed = std::max(placed, *slot.frame_offset + std::int64_t{slot.size});
    }
    if (placed) return placed > INT16_MAX - 1024;
    machine::for_each_instruction(function, [&](const auto& value) {
        if (value.kind != machine::InstructionKind::Call) return;
        if (const auto site = classify_call_site(hir_, subtarget_, options_, value))
            area = std::max(area, static_cast<std::int64_t>(site->second.call.outgoing_area_size));
    });
    return bound + area > INT16_MAX - 1024;
}

// With `distant` slots beyond a displacement, their accesses form an
// address in $at. No copy may keep a value there.
bool MachineLowerer::materialize_phi_edges(machine::Function& function, bool distant) const {
    using R = machine::Register;
    using K = machine::InstructionKind;
    using Class = machine::VirtualRegisterClass;
    using Location = native::CopyLocation;
    using Slot = machine::StackSlotOperand;
    using Move = native::ParallelMove;
    struct Edge {
        machine::BlockId from;
        std::vector<machine::Instruction> code;
        std::vector<R> inputs;
    };
    if (std::ranges::none_of(function.blocks, [](const auto& b) {
            return std::ranges::any_of(b.instructions, phi_instruction);
        })) return false;
    const auto storage = [&](R r) -> std::optional<machine::PhysicalRegisterId> {
        if (r.kind == machine::RegisterKind::Physical) return machine::PhysicalRegisterId{r.id};
        return machine::storage_register(function, r.id);
    };
    const auto file = spill_register_file(function, false, false, machine::may_return(function));
    const auto own = native::call_preservation(file, subtarget_.target(), *abi_model(function.abi),
                                               pic_ != PicModel::None, physical_register_id);
    const auto& entity = hir_.function(function.source);
    const auto declared = [&](unsigned id) {
        return !naked_ || std::ranges::any_of(entity.clobbers, [&](const auto& name) {
            return physical_register_id(name) == machine::PhysicalRegisterId{id};
        });
    };
    const auto scratch_allowed = [&](unsigned unit, machine::IntegerMode mode) {
        const auto reg = R::physical_register({unit}, mode);
        const auto bits = register_units(subtarget_, function, reg);
        for (unsigned id = 0; id < file.units.size(); ++id) {
            if (!bits.test(id)) continue;
            const auto name = id >= fpr_physical_base ? fpr_name({id}) : gpr_name({id});
            if (!declared(id) || data_base_register({id}) ||
                register_reserved(subtarget_.target(), options_, *abi_model(function.abi), name) ||
                std::ranges::any_of(hard_slots_, [&](const auto& slot) { return slot.second.value == id; }))
                return false;
        }
        return true;
    };
    const auto live = native::virtual_liveness(function, phi_instruction);
    const auto framed = machine::framed_blocks(function);
    const auto states = machine::component_entry_states(function);
    const auto physical = native::unit_liveness(function, file.units.size(), phi_instruction);
    auto counts = profiled_edges(function);
    auto odds = native::estimated_edge_probabilities(function);
    auto frequencies = allocation_weights(function);
    const auto size = function.blocks.size();
    std::vector<std::optional<machine::StackSlotId>> homes(function.virtual_registers.size());
    for (const auto& slot : function.stack_slots)
        if (slot.spill_for && !slot.elided) homes[slot.spill_for->value] = slot.id;
    const auto supported = [&](R r) {
        if (r.kind != machine::RegisterKind::Virtual || r.id >= homes.size()) return false;
        if (function.virtual_register_classes[r.id] == Class::Memory) {
            return r.mode.bits >= 8 && r.mode.bits % 8 == 0 && homes[r.id] &&
                function.stack_slots[homes[r.id]->value].size >= r.mode.bits / 8U;
        }
        return (r.mode.bits <= 64 || (r.mode.bits == 128 &&
                (subtarget_.has_feature(Feature::Rsp) || subtarget_.has_feature(Feature::Mmi)))) &&
            (storage(r) || homes[r.id] || formed_value(function, r));
    };
    const auto location = [&](R r) -> Location {
        if (storage(r) || formed_value(function, r)) return r;
        const auto bits = function.virtual_register_classes[r.id] == Class::Memory || r.mode.bits == 128
            ? r.mode : r.mode.bits <= 32 ? machine::i32 : machine::i64;
        return Slot{*homes[r.id], 0, bits};
    };
    const auto same_slot = [&](Slot a, Slot b) {
        const auto color = function.stack_slots[a.slot.value].frame_color;
        return a.slot == b.slot || (color && color == function.stack_slots[b.slot.value].frame_color);
    };
    const auto same = [&](const Location& a, const Location& b) {
        if (a.index() != b.index()) return false;
        if (const auto* reg = std::get_if<R>(&a)) {
            const auto right = std::get<R>(b);
            return *reg == right || (reg->mode == right.mode && storage(*reg) && storage(*reg) == storage(right));
        }
        const auto x = std::get<Slot>(a), y = std::get<Slot>(b);
        return same_slot(x, y) && x.offset == y.offset && x.mode == y.mode;
    };
    const auto overlaps = [&](const Location& a, const Location& b) {
        if (a.index() != b.index()) return false;
        if (const auto* reg = std::get_if<R>(&a))
            return (register_units(subtarget_, function, *reg) &
                    register_units(subtarget_, function, std::get<R>(b))).any();
        const auto x = std::get<Slot>(a), y = std::get<Slot>(b);
        return same_slot(x, y) && x.offset < y.offset + y.mode.bits / 8 &&
            y.offset < x.offset + x.mode.bits / 8;
    };
    const auto add_cell = [&](machine::IntegerMode mode) {
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = machine::StackSlotKind::Spill;
        slot.location = function.location;
        slot.size = slot.alignment = mode.bits == 128 ? 16U : mode.bits <= 32 ? 4U : 8U;
        slot.name = "$phi.cycle";
        function.stack_slots.push_back(slot);
        return Slot{slot.id, 0, mode};
    };
    const auto edge_value = [&](R to) {
        const auto id = static_cast<std::uint32_t>(function.virtual_registers.size());
        function.virtual_registers.push_back(to.mode);
        function.virtual_register_classes.push_back(function.virtual_register_classes[to.id]);
        function.virtual_register_assignments.push_back(function.virtual_register_assignments[to.id]);
        if (const auto home = machine::home_register(function, to.id)) {
            function.virtual_register_homes.resize(id + 1);
            function.virtual_register_homes[id] = home;
        }
        function.rematerialized_immediates.push_back(std::nullopt);
        return R::virtual_register({id}, to.mode);
    };
    std::optional<unsigned> borrow;
    if (!distant && scratch_allowed(1, machine::i32)) borrow = 1;
    else if (!file.classes[0].order.empty()) borrow = file.classes[0].order.front().first;
    bool changed = false;
    for (std::size_t b = 0; b < size; ++b) {
        auto& target = function.blocks[b];
        std::vector<std::size_t> phis;
        bool eligible = target.reachable;
        for (std::size_t i = 0; i < target.instructions.size(); ++i) {
            const auto& phi = target.instructions[i];
            if (!phi_instruction(phi)) continue;
            phis.push_back(i);
            eligible &= phi.defs.size() == 1 && supported(phi.defs.front()) &&
                std::ranges::all_of(phi.uses, supported);
        }
        for (const auto from : target.predecessors) {
            const auto& pred = function.blocks[from.value];
            eligible &= !pred.instructions.empty() &&
                (pred.instructions.back().kind == K::Branch ||
                 pred.instructions.back().kind == K::ConditionalBranch ||
                 (pred.instructions.back().kind == K::IndirectBranch && pred.successors.size() == 1)) &&
                std::ranges::find(pred.successors, target.id) != pred.successors.end();
        }
        if (!eligible || phis.empty()) continue;
        if (!borrow && std::ranges::any_of(phis, [&](auto i) {
            return !storage(target.instructions[i].defs.front());
        })) continue;
        // Defer mutation of the CFG until every predecessor is planned.
        std::vector<Edge> edges;
        bool needed = false;
        for (const auto from : target.predecessors) {
            auto& edge = edges.emplace_back();
            edge.from = from;
            const auto& pred = function.blocks[from.value];
            const auto& near = pred.instructions.back();
            PhysicalSet unavailable;
            live.blocks[b].in.each([&](std::size_t id) {
                unavailable |= register_units(subtarget_, function, R::virtual_register(
                    {static_cast<std::uint32_t>(id)}, function.virtual_registers[id]));
            });
            physical.blocks[b].in.each([&](std::size_t unit) {
                unavailable.set(unit);
                if (paired_fprs(subtarget_) && unit >= fpr_physical_base) unavailable.set(unit | 1U);
            });
            std::vector<Move> moves, parallel;
            edge.inputs.resize(phis.size());
            for (std::size_t index = 0; index < phis.size(); ++index) {
                const auto i = phis[index];
                const auto& phi = target.instructions[i];
                const auto to = phi.defs.front();
                for (std::size_t j = 0; j < phi.operands.size(); j += 2) {
                    if (std::get<machine::BlockOperand>(phi.operands[j]).target != from) continue;
                    const auto src = std::get<machine::RegisterOperand>(phi.operands[j + 1]).value;
                    unavailable |= register_units(subtarget_, function, to);
                    auto dst = location(to);
                    if (same(dst, location(src))) {
                        parallel.push_back({dst, location(src)});
                        edge.inputs[index] = src;
                    } else {
                        if (storage(to)) dst = edge_value(to);
                        edge.inputs[index] = storage(to) ? std::get<R>(dst) : to;
                        if (function.virtual_register_classes[to.id] != Class::Memory) {
                            moves.push_back({dst, location(src)});
                        } else {
                            auto out = std::get<Slot>(dst), in = std::get<Slot>(location(src));
                            const auto alignment = std::min(function.stack_slots[out.slot.value].alignment,
                                                            function.stack_slots[in.slot.value].alignment);
                            for (unsigned left = to.mode.bits / 8U; left != 0;) {
                                const unsigned bytes = std::bit_floor(std::min({4U, alignment, left}));
                                in.mode = out.mode = machine::IntegerMode{static_cast<std::uint16_t>(bytes * 8U)};
                                moves.push_back({out, in});
                                in.offset += bytes;
                                out.offset += bytes;
                                left -= bytes;
                            }
                        }
                    }
                    break;
                }
            }
            needed |= !moves.empty();
            parallel.insert(parallel.end(), moves.begin(), moves.end());
            std::vector<Location> scratch_locations;
            native::ParallelCopyStorage copy_storage;
            copy_storage.reuse_dead_sources = true;
            copy_storage.unit_bytes = [&](R r) {
                if (r.id >= fpr_physical_base && r.id < fcc0.value)
                    return subtarget_.has_feature(Feature::Rsp) ? 16U : subtarget_.has_feature(Feature::Fp64) ? 8U : 4U;
                return subtarget_.has_feature(Feature::Mmi) ? 16U : subtarget_.has_feature(Feature::Mips3) ? 8U : 4U;
            };
            const auto temporary = [&](machine::IntegerMode mode, bool floating) -> std::optional<R> {
                auto busy = unavailable;
                for (const auto& m : moves)
                    if (const auto* r = std::get_if<R>(&m.from)) busy |= register_units(subtarget_, function, *r);
                const auto free = [&](unsigned unit, bool scratch) -> std::optional<R> {
                    const auto r = R::physical_register({unit}, mode);
                    const auto units = register_units(subtarget_, function, r);
                    if ((units & busy).any() || (distant && unit == 1)) return std::nullopt;
                    if (function.frame.program && own.preserved_bits[unit]) {
                        if (!framed[from.value]) return std::nullopt;
                        for (std::size_t index = 0; index < function.frame.components.size(); ++index) {
                            const auto& component = function.frame.components[index];
                            if (units.test(component.saved.id) &&
                                std::ranges::find(states[b], index) == states[b].end()) return std::nullopt;
                        }
                    }
                    if (scratch && (own.preserved_bits[unit] || !scratch_allowed(unit, mode)))
                        return std::nullopt;
                    return r;
                };
                // The usual expansion scratches are also free candidates
                // on an edge, subject to its fixed and live-through values.
                for (bool bank : {floating, !floating}) {
                    if (bank && mode.bits < 32) continue;
                    const auto cls = file.class_for(bank ? Class::Floating : Class::Integer, mode.bits);
                    if (!cls || (bank && !floating &&
                        std::ranges::none_of(file.transfers, [&](auto t) {
                            return t.from == 0 && t.bits >= mode.bits;
                        }))) continue;
                    if (mode.bits > 32 && bank != floating &&
                        !subtarget_.has_instruction(Instruction::Dmfc1)) continue;
                    if (auto r = free(bank ? fpr_physical_base + 2 : 1, true)) return r;
                    for (const auto c : file.classes[*cls].order)
                        if (auto r = free(c.first, false)) return r;
                }
                return std::nullopt;
            };
            const auto emit = [&](const Location& to, const Location& from_loc) {
                auto op = target_instruction(Opcode::MoveGpr, near.location);
                op.inline_site = near.inline_site;
                const auto* src = std::get_if<R>(&from_loc);
                const auto* dst = std::get_if<R>(&to);
                if (src && dst) {
                    op.defs = {*dst};
                    op.uses = {*src};
                    if (!storage(*src) || src->mode.bits == 128) {
                        op.kind = K::Copy;
                        op.opcode = {};
                    } else {
                        const bool fsrc = storage(*src)->value >= fpr_physical_base;
                        const bool fdst = storage(*dst)->value >= fpr_physical_base;
                        const bool wide = dst->mode.bits > 32;
                        op.opcode = fdst == fsrc ? (fdst ? (wide ? Opcode::MovD : Opcode::MovS) : Opcode::MoveGpr) :
                            fdst ? (wide ? Opcode::Dmtc1 : Opcode::Mtc1) : (wide ? Opcode::Dmfc1 : Opcode::Mfc1);
                    }
                } else {
                    const auto data = src ? *src : *dst;
                    const bool fpr = storage(data)->value >= fpr_physical_base;
                    op.opcode = dst ? (fpr ? Opcode::Fload : Opcode::LoadSigned)
                                    : (fpr ? Opcode::Fstore : Opcode::Store);
                    op.operands.push_back(std::get<Slot>(dst ? from_loc : to));
                    if (dst) {
                        op.defs = {*dst};
                        op.may_load = true;
                    } else {
                        op.uses = {*src};
                        op.operands.push_back(machine::RegisterOperand{*src});
                        op.has_side_effects = op.may_store = true;
                    }
                }
                edge.code.push_back(std::move(op));
            };
            const auto transfer = [&](const Location& to, const Location& src) {
                if (const auto* r = std::get_if<R>(&src); r && storage(*r)) {
                    emit(to, src);
                } else if (std::holds_alternative<R>(to)) {
                    emit(to, src);
                } else {
                    auto dst = std::get<Slot>(to);
                    auto part = src;
                    const bool split = dst.mode.bits == 128 ||
                        (dst.mode.bits == 64 && !subtarget_.has_feature(Feature::Mips3));
                    const auto width = split ? machine::i32 : dst.mode;
                    const unsigned words = split ? dst.mode.bits / 32 : 1;
                    dst.mode = width;
                    if (auto* mem = std::get_if<Slot>(&part)) mem->mode = width;
                    auto reg = temporary(width, false);
                    // When every register is occupied, borrow one for
                    // just this access and restore its full contents.
                    std::optional<Slot> saved;
                    const auto work = reg.value_or(R::physical_register({borrow.value_or(1)}, width));
                    const auto full = R::physical_register({work.id},
                        subtarget_.has_feature(Feature::Mips3) ? machine::i64 : machine::i32);
                    if (!reg) {
                        if (naked_) {
                            diagnostics_.error(near.location, "naked MIPS PHI transfer needs a declared register");
                            return;
                        }
                        saved = add_cell(full.mode);
                        scratch_locations.push_back(*saved);
                        copy_storage.borrowed.push_back(full);
                        emit(*saved, full);
                    } else {
                        scratch_locations.push_back(work);
                    }
                    for (unsigned w = 0; w < words; ++w) {
                        emit(work, part);
                        emit(dst, work);
                        dst.offset += 4;
                        if (auto* mem = std::get_if<Slot>(&part)) mem->offset += 4;
                    }
                    if (saved) emit(full, *saved);
                }
            };
            while (!moves.empty()) {
                const auto ready = std::ranges::find_if(moves, [&](const Move& m) {
                    return std::ranges::none_of(moves, [&](const Move& other) { return overlaps(m.to, other.from); });
                });
                if (ready != moves.end()) {
                    transfer(ready->to, ready->from);
                    moves.erase(ready);
                    continue;
                }
                const auto blocker = std::ranges::find_if(moves, [&](const Move& m) { return overlaps(moves.front().to, m.from); });
                const auto held = blocker->from;
                auto mode = std::visit([](const auto& p) { return p.mode; }, held);
                const auto* reg = std::get_if<R>(&held);
                // A frame home takes a word of a register that other
                // copies read as a byte or halfword. So does a cell: an
                // FPR is stored as a word, whose low half comes second
                // on a big-endian target.
                if (reg && mode.bits < 32) mode = machine::i32;
                if (reg) for (const auto& m : moves)
                    if (const auto* home = std::get_if<Slot>(&m.to); home && same(m.from, held))
                        mode = home->mode;
                auto scratch = temporary(mode, reg && storage(*reg)->value >= fpr_physical_base);
                // A doubleword in memory can be held in an FR=0 pair
                // even without a doubleword transfer between banks. It
                // can feed memory or an FPR directly on the way out.
                if (!scratch && !reg && mode.bits == 64 && paired_fprs(subtarget_) &&
                    std::ranges::find(function.virtual_register_classes, Class::Floating) !=
                        function.virtual_register_classes.end() &&
                    std::ranges::none_of(moves, [&](const auto& m) {
                        const auto* dst = std::get_if<R>(&m.to);
                        return same(m.from, held) && dst && storage(*dst)->value < fpr_physical_base;
                    })) scratch = temporary(mode, true);
                if (!scratch && naked_) {
                    diagnostics_.error(near.location, "naked MIPS PHI cycle needs a declared scratch register");
                    return false;
                }
                const Location spare = scratch ? Location{*scratch} : Location{add_cell(mode)};
                scratch_locations.push_back(spare);
                transfer(spare, held);
                for (auto& m : moves) if (same(m.from, held)) m.from = spare;
            }
            // Normalize only the selected transfer opcodes, using the
            // operands of the emitted edge program. A rematerialized
            // input has a distinct symbolic value instead of a color.
            const auto color = [&](R reg) {
                if (const auto unit = storage(reg)) return R::physical_register(*unit, reg.mode);
                return R::physical_register({lo_storage.value + 1 + reg.id}, reg.mode);
            };
            for (auto& move : parallel) {
                if (auto* source = std::get_if<R>(&move.from)) {
                    // A spill store reads a full machine word even
                    // when the incoming SSA view is a byte or halfword.
                    if (const auto* cell = std::get_if<Slot>(&move.to); cell && storage(*source))
                        source->mode = cell->mode;
                    *source = color(*source);
                }
                if (auto* to = std::get_if<R>(&move.to)) *to = color(*to);
            }
            std::vector<machine::Instruction> copies;
            for (const auto& op : edge.code) {
                auto copy = op;
                switch (decode_opcode(op.opcode)) {
                case Opcode::MoveGpr: case Opcode::MovS: case Opcode::MovD:
                case Opcode::Mtc1: case Opcode::Dmtc1: case Opcode::Mfc1: case Opcode::Dmfc1:
                case Opcode::Fload: case Opcode::LoadSigned: case Opcode::Fstore: case Opcode::Store:
                    copy.kind = K::Copy;
                    break;
                default: break;
                }
                for (auto* regs : {&copy.defs, &copy.uses})
                    for (auto& reg : *regs) reg = color(reg);
                // These move the whole word of a narrower value too.
                if (op.opcode == Opcode::MoveGpr || op.opcode == Opcode::Mtc1)
                    copy.uses.front().mode = copy.defs.front().mode;
                if ((op.opcode == Opcode::Store || op.opcode == Opcode::Fstore) &&
                    copy.operands.size() == 2 && copy.uses.size() == 1 &&
                    op.operands.back() == machine::Operand{machine::RegisterOperand{op.uses.front()}})
                    copy.operands.pop_back();
                if ((copy.may_load || copy.may_store) && copy.operands.size() == 1) {
                    const auto* field = std::get_if<Slot>(&copy.operands.front());
                    auto& regs = copy.may_load ? copy.defs : copy.uses;
                    if (field && regs.size() == 1) regs.front().mode = field->mode;
                }
                copies.push_back(std::move(copy));
            }
            if (!native::verify_parallel_copies(function, parallel, copies, {}, diagnostics_,
                                                scratch_locations, copy_storage)) return false;
        }
        if (!needed) continue;
        // If the other arm is already an empty bridge into this same
        // join, put the copy on that bridge and invert the destinations.
        // Both routes still reach the same PHI with their original bits.
        for (auto& direct : edges) {
            auto& pred = function.blocks[direct.from.value];
            if (direct.code.empty() || pred.successors.size() != 2) continue;
            const auto other = pred.successors.front() == target.id
                ? pred.successors.back() : pred.successors.front();
            auto& arm = function.blocks[other.value];
            if (arm.predecessors != std::vector{pred.id} || arm.successors != std::vector{target.id} ||
                arm.instructions.size() != 1 || arm.instructions.front().kind != K::Branch ||
                arm.cold != pred.cold || std::ranges::any_of(function.labels, [&](const auto& l) {
                    return l.block == other;
                })) continue;
            const auto bypass = std::ranges::find(edges, other, &Edge::from);
            if (bypass == edges.end() || !bypass->code.empty()) continue;
            const auto& layout = function.layout;
            const auto pos = std::ranges::find(layout, pred.id);
            if (layout.end() - pos < 3 || pos[1] != other || pos[2] != target.id) continue;
            auto& branch = pred.instructions.back();
            std::swap(branch.operands[1], branch.operands[2]);
            std::swap(pred.successors[0], pred.successors[1]);
            // The condition now selects the opposite route to the join.
            // Transfer the old direct-edge probability to the bridge.
            if (pred.prediction) std::swap(pred.prediction->truth, pred.prediction->falsity);
            for (auto& [dest, hits] : odds[pred.id.value])
                dest = dest == target.id.value ? other.value : target.id.value;
            arm.count.reset();
            if (pred.id.value < counts.size()) {
                for (auto& [dest, hits] : counts[pred.id.value]) {
                    if (dest == b) {
                        arm.count = sample::BlockCount{hits};
                        dest = other.value;
                    } else {
                        dest = target.id.value;
                    }
                }
                counts[other.value].clear();
                if (arm.count) counts[other.value].emplace_back(b, arm.count->executions);
            }
            // Undefined inputs have no entry in the phi. Move the
            // edge labels along with their values so the absent
            // input stays on the corresponding control path.
            for (const auto i : phis) {
                auto& operands = target.instructions[i].operands;
                if (operands.size() == 2 * target.predecessors.size()) continue;
                for (std::size_t j = 0; j < operands.size(); j += 2) {
                    auto& id = std::get<machine::BlockOperand>(operands[j]).target;
                    if (id == other) id = pred.id;
                    else if (id == pred.id) id = other;
                }
            }
            std::swap(direct.inputs, bypass->inputs);
            std::swap(direct.code, bypass->code);
        }
        const auto target_id = target.id;
        for (auto& edge : edges) {
            auto& pred = function.blocks[edge.from.value];
            auto incoming = edge.from;
            if (!edge.code.empty() && std::ranges::any_of(pred.successors,
                    [&](auto successor) { return successor != target_id; })) {
                incoming = {static_cast<std::uint32_t>(function.blocks.size())};
                auto& branch = pred.instructions.back();
                machine::Block split;
                split.id = incoming;
                split.location = branch.location;
                split.label = "phi.edge." + std::to_string(incoming.value);
                split.predecessors = {pred.id};
                split.successors = {target_id};
                split.cold = pred.cold || function.blocks[b].cold;
                split.reachable = true;
                if (pred.id.value < counts.size())
                    for (const auto& [id, hits] : counts[pred.id.value]) if (id == b) split.count = sample::BlockCount{hits};
                machine::Instruction jump;
                jump.kind = K::Branch;
                jump.location = branch.location;
                jump.inline_site = branch.inline_site;
                jump.operands = {machine::BlockOperand{target_id}};
                split.instructions = std::move(edge.code);
                split.instructions.push_back(std::move(jump));

                // Choose a fallthrough without breaking a more frequent
                // one. Keep the hot and cold layouts contiguous.
                auto& layout = function.layout;
                const auto weight = [&](machine::BlockId a, machine::BlockId dest) {
                    const auto& block = function.blocks[a.value];
                    if (std::ranges::find(block.successors, dest) == block.successors.end()) return 0.;
                    const auto hits = block.sampled_executions().value_or(frequencies[a.value]);
                    return static_cast<double>(hits) *
                        static_cast<double>(native::edge_probability(odds, a.value, dest.value)) / branch_certain;
                };
                const auto hits = weight(pred.id, target_id);
                const auto word = decode_opcode(split.instructions.front().opcode);
                const bool move_head = options_.delayed_branch &&
                    subtarget_.has_feature(Feature::BranchLikely) &&
                    (word == Opcode::MoveGpr || word == Opcode::MovS || word == Opcode::MovD);
                const bool annulled_move = move_head && split.instructions.size() == 2;
                const auto at = std::ranges::find(layout, pred.id);
                const bool can_keep_taken_slot = move_head && layout.end() - at >= 2 &&
                    at[1] != target_id && std::ranges::find(pred.successors, at[1]) != pred.successors.end();
                double best = -std::numeric_limits<double>::infinity();
                auto position = layout.end();
                unsigned best_adjacency = 0;
                for (std::size_t pos = 1; pos <= layout.size(); ++pos) {
                    const auto it = layout.begin() + static_cast<std::ptrdiff_t>(pos);
                    const auto prev = it[-1];
                    if (annulled_move && prev == pred.id && it != layout.end() && *it != target_id &&
                        std::ranges::find(pred.successors, *it) != pred.successors.end()) continue;
                    if (split.cold && it != layout.end() && !function.blocks[it->value].cold) continue;
                    if (!split.cold && function.blocks[prev.value].cold) continue;
                    // Preserve an existing fallthrough into the join when
                    // a different edge can carry its move in the slot.
                    // Even an unobserved edge can save a second branch.
                    if (annulled_move && it != layout.end() && prev != pred.id &&
                        std::ranges::find(function.blocks[prev.value].successors, *it) !=
                            function.blocks[prev.value].successors.end()) continue;
                    // An out-of-line split can issue its first move in
                    // the conditional slot while still falling into
                    // the join. Preserve that saving for multi-move
                    // PHI cycles as well as for a single move.
                    double score = prev == pred.id || can_keep_taken_slot ? hits : 0.;
                    if (it != layout.end()) {
                        score -= weight(prev, *it);
                        if (*it == target_id) score += hits;
                    }
                    // Prefer adjacency on a tie when a branch-likely
                    // slot can issue the other arm. Earlier ISAs can
                    // execute the taken move speculatively instead.
                    const unsigned adjacency = subtarget_.has_feature(Feature::BranchLikely)
                        ? (prev == pred.id ? 2U : 0U) + (it != layout.end() && *it == target_id ? 1U : 0U)
                        : 0U;
                    if (score > best || (score == best && adjacency >= best_adjacency)) {
                        best = score;
                        best_adjacency = adjacency;
                        position = it;
                    }
                }
                layout.insert(position, incoming);
                for (auto& operand : branch.operands)
                    if (auto* block = std::get_if<machine::BlockOperand>(&operand); block && block->target == target_id)
                        block->target = incoming;
                pred.redirect_successor(target_id, incoming);
                for (auto& [dest, probability] : odds[pred.id.value])
                    if (dest == target_id.value) dest = incoming.value;
                odds.push_back({{target_id.value, branch_certain}});
                frequencies.push_back(std::max<std::uint64_t>(1, apply_branch_probability(
                    frequencies[pred.id.value], native::edge_probability(odds, pred.id.value, incoming.value))));
                if (!counts.empty()) {
                    for (auto& [dest, count] : counts[pred.id.value]) {
                        (void)count;
                        if (dest == target_id.value) dest = incoming.value;
                    }
                    counts.emplace_back();
                    if (split.count) counts.back().emplace_back(target_id.value, split.count->executions);
                }
                std::ranges::replace(function.blocks[b].predecessors, edge.from, incoming);
                function.blocks.push_back(std::move(split));
            } else {
                pred.instructions.insert(pred.instructions.end() - 1, edge.code.begin(), edge.code.end());
            }
            for (std::size_t i = 0; i < phis.size(); ++i) {
                auto& phi = function.blocks[b].instructions[phis[i]];
                for (std::size_t j = 0; j < phi.operands.size(); j += 2) {
                    auto& block = std::get<machine::BlockOperand>(phi.operands[j]);
                    if (block.target != edge.from) continue;
                    block.target = incoming;
                    std::get<machine::RegisterOperand>(phi.operands[j + 1]).value = edge.inputs[i];

                    break;
                }
            }
        }
        for (const auto index : phis) {
            auto& phi = function.blocks[b].instructions[index];
            phi.uses.clear();
            for (std::size_t j = 1; j < phi.operands.size(); j += 2) {
                const auto use = std::get<machine::RegisterOperand>(phi.operands[j]).value;
                if (std::ranges::find(phi.uses, use) == phi.uses.end()) phi.uses.push_back(use);
            }
        }
        std::erase_if(function.blocks[b].instructions, [&](const auto& phi) {
            return phi_instruction(phi) && !storage(phi.defs.front());
        });
        changed = true;
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
