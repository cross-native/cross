// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_liveness.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/literals.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/select_operations.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

bool MachineLowerer::bundle_fixed_delay_slots(machine::Function& function) const {
    using Kind = machine::InstructionKind;
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t i = 0; i < code.size(); ++i) {
            auto& transfer = code[i];
            if (transfer.delay_slot) continue;
            // With the filler disabled, computed jumps, conditional
            // branches, and ordinary calls carry a NOP.
            bool empty = !options_.delayed_branch &&
                (transfer.kind == Kind::IndirectBranch || transfer.kind == Kind::ConditionalBranch);
            if (!options_.delayed_branch && transfer.kind == Kind::Call) {
                const auto next = after_call(block, i);
                empty = !transfer.direct_callee ||
                    (!options_.optimize_sibling_calls && !transfer.must_tail) ||
                    next >= code.size() || code[next].kind != Kind::Return;
            }
            if (empty) {
                machine::Instruction nop;
                nop.opcode = Opcode::Nop;
                nop.location = transfer.location;
                nop.inline_site = transfer.inline_site;
                transfer.delay_slot = std::make_shared<const machine::Instruction>(std::move(nop));
                changed = true;
            }
        }
        // Once the reload has moved into the body, this return emits
        // its own epilogue in every layout. The release is its slot.
        const auto epilogue = block_epilogue(block);
        if (!epilogue.empty() && epilogue.back().opcode == Opcode::FrameAdjust &&
            std::ranges::any_of(code, [](const auto& value) {
                return in_frame_region(value, machine::FrameRegion::BodyRestore);
            })) {
            const auto release = code.end() - 2;
            code.back().delay_slot =
                std::make_shared<const machine::Instruction>(std::move(*release));
            code.erase(release);
            changed = true;
        }
    }
    return changed;
}

// Scheduling runs before final word selection. Expose the exact temporary
// definitions of each floating constant while a nearby spill store may
// still move across it, even when that GPR is outside the allocation order.
bool MachineLowerer::describe_constant_temporaries(machine::Function& function) const {
    bool changed = false;
    std::vector<machine::Instruction> words;
    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            if (value.opcode != Opcode::Fconstant) continue;
            words.clear();
            if (!split_materialization(function, value, words, false)) continue;
            const auto def = value.defs.front();
            const auto result = def.kind == machine::RegisterKind::Physical
                ? std::optional<machine::PhysicalRegisterId>{{def.id}}
                : machine::storage_register(function, def.id);
            for (const auto& word : words) {
                for (const auto reg : word.defs) {
                    if (reg.kind != machine::RegisterKind::Physical ||
                        (result && reg.id == result->value) ||
                        std::ranges::any_of(value.clobbers, [&](auto clobber) {
                            return clobber.kind == machine::RegisterKind::Physical && clobber.id == reg.id;
                        })) continue;
                    value.clobbers.push_back(reg);
                    changed = true;
                }
            }
        }
    }
    return changed;
}

// A destination step can fill the load-use gap of a merge copy.
// Rebase both stores to keep exactly the original bytes and their order.
bool MachineLowerer::schedule_merge_copy_step(const machine::Function& function,
                              std::vector<machine::Instruction>& words,
                              std::size_t load, std::size_t store) const {
    using Kind = machine::InstructionKind;
    if (store + 2 >= words.size()) return false;
    const bool wide = words[load].opcode == Opcode::MemoryLdr;
    auto& left = words[store];
    auto& right = words[store + 1];
    if (left.opcode != (wide ? Opcode::MemorySdl : Opcode::MemorySwl) ||
        right.opcode != (wide ? Opcode::MemorySdr : Opcode::MemorySwr) ||
        left.uses.size() != 2 || right.uses != left.uses ||
        left.operands.size() != 1 || right.operands.size() != 1) return false;
    const auto units = [&](const auto& registers) {
        return register_units(subtarget_, function, registers);
    };
    const auto base = units(left.uses.front());
    const auto data = units(left.uses.back());
    if (base.none() || data != units(words[load].defs.front()) ||
        (base & data).any()) return false;
    const auto in_place_step = [&](const auto& word, const PhysicalSet& reg) {
        return word.opcode == Opcode::PointerOffset && word.operands.size() == 2 &&
            word.defs.size() == 1 && word.uses.size() == 1 && word.clobbers.empty() &&
            units(word.defs.front()) == reg && units(word.uses.front()) == reg &&
            assigned_gpr(function, word.defs.front());
    };
    auto step_index = store + 2;
    // The two cursors may advance in either order. The source advance
    // stays where it was, after both loads, and can still fill a slot.
    const auto source = units(words[load].uses.front());
    if ((source & (base | data)).none() && in_place_step(words[step_index], source)) ++step_index;
    if (step_index == words.size()) return false;
    auto& step = words[step_index];
    if (!in_place_step(step, base)) return false;
    const auto* amount = std::get_if<machine::ImmediateOperand>(&step.operands[1]);
    const auto* left_offset = std::get_if<machine::ImmediateOperand>(&left.operands.front());
    const auto* right_offset = std::get_if<machine::ImmediateOperand>(&right.operands.front());
    if (!amount || !left_offset || !right_offset) return false;
    const auto delta = static_cast<std::int64_t>(amount->value);
    const auto add = step.defs.front().mode.bits == 64 ? Instruction::Daddiu : Instruction::Addiu;
    const auto cost = subtarget_.instruction_cost(add);
    if (delta == 0 || !std::in_range<std::int16_t>(delta) || cost.issue != 1 || cost.latency != 1)
        return false;
    const auto displacement = [delta](const machine::ImmediateOperand& operand) {
        return static_cast<std::int64_t>(operand.value) - delta;
    };
    const auto l = displacement(*left_offset);
    const auto r = displacement(*right_offset);
    if (!std::in_range<std::int16_t>(l) || !std::in_range<std::int16_t>(r)) return false;
    // If the step could have filled the exit slot, moving it may just
    // replace the interlock with a NOP. A test that reads the new base
    // needs the step in the body anyway.
    auto after = step_index + 1;
    while (after < words.size() && emits_nothing(function, words[after])) ++after;
    if (after == words.size() || words[after].kind == Kind::Branch ||
        (words[after].kind == Kind::ConditionalBranch &&
         (units(words[after].uses) & base).none())) return false;
    left.uses.front() = right.uses.front() = step.defs.front();
    left.operands.front() = immediate_operand(static_cast<std::uint64_t>(l), 0, machine::i32, l < 0);
    right.operands.front() = immediate_operand(static_cast<std::uint64_t>(r), 0, machine::i32, r < 0);
    std::rotate(words.begin() + static_cast<std::ptrdiff_t>(store),
                words.begin() + static_cast<std::ptrdiff_t>(step_index),
                words.begin() + static_cast<std::ptrdiff_t>(step_index + 1));
    return true;
}

// The allocated body scheduler sees one opaque unaligned load. Once
// selection exposes its final merge word, a colored integer move can
// separate that word from an immediate consumer.
bool MachineLowerer::schedule_merge_load_gaps(const machine::Function& function,
                              const machine::Block& block,
                              std::vector<machine::Instruction>& words) const {
    const auto fallthrough_condition = [&]() -> PhysicalSet {
        // A final move cannot go into the following branch's slot if
        // that branch reads the register it defines.
        if (words.back().kind != machine::InstructionKind::Branch ||
            words.back().delay_slot || block.successors.size() != 1 ||
            !block.edge_programs.empty()) return {};
        auto next = std::ranges::find(function.layout, block.id);
        if (next == function.layout.end() || ++next == function.layout.end() ||
            *next != block.successors.front()) return {};
        const auto& successor = function.blocks[next->value];
        if (block.cold != successor.cold || successor.instructions.empty()) return {};
        const auto& branch = successor.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch) return {};
        const auto framed = machine::framed_blocks(function);
        if (framed[block.id.value] != framed[next->value]) return {};
        return register_units(subtarget_, function, branch.uses);
    };
    std::optional<PhysicalSet> condition_units;
    bool changed = false;
    for (std::size_t at = 0; at + 2 < words.size(); ++at) {
        const auto opcode = words[at].opcode;
        if (opcode != Opcode::MemoryLwr && opcode != Opcode::MemoryLdr) continue;
        const auto load = opcode == Opcode::MemoryLwr ? Instruction::Lwr : Instruction::Ldr;
        if (subtarget_.latency(load) < 2 || words[at].defs.size() != 1) continue;
        const auto loaded = register_units(subtarget_, function, words[at].defs);
        if (loaded.none()) continue;
        auto consumer = at + 1;
        while (consumer < words.size() && emits_nothing(function, words[consumer])) ++consumer;
        if (consumer == words.size() ||
            (register_units(subtarget_, function, words[consumer].uses) & loaded).none()) continue;
        if (consumer == at + 1 && schedule_merge_copy_step(function, words, at, consumer)) {
            changed = true;
            continue;
        }
        PhysicalSet reads;
        PhysicalSet writes = loaded;
        const auto limit = std::min(words.size(), at + 12);
        for (auto next = at + 1; next < limit; ++next) {
            const auto& word = words[next];
            if (allocated_barrier(function, word, false)) break;
            const auto uses = register_units(subtarget_, function, word.uses);
            const auto defs = register_units(subtarget_, function, word.defs) |
                register_units(subtarget_, function, word.clobbers);
            const auto* offset = word.opcode == Opcode::PointerOffset &&
                word.operands.size() == 2
                ? std::get_if<machine::ImmediateOperand>(&word.operands[1])
                : nullptr;
            const bool move = word.opcode == Opcode::MoveGpr ||
                word.kind == machine::InstructionKind::Copy ||
                (offset && std::in_range<std::int16_t>(
                               static_cast<std::int64_t>(offset->value)));
            if (move && next > consumer && word.clobbers.empty() &&
                word.defs.size() == 1 && word.uses.size() == 1 &&
                assigned_gpr(function, word.defs.front()) &&
                assigned_gpr(function, word.uses.front()) &&
                word.defs.front().mode.bits <= subtarget_.selected_integer_bits() &&
                word.uses.front().mode.bits <= subtarget_.selected_integer_bits() &&
                (uses & writes).none() && (defs & (reads | writes)).none() &&
                !emits_nothing(function, word)) {
                const bool body_work_follows = std::ranges::any_of(
                    words.begin() + static_cast<std::ptrdiff_t>(next + 1),
                    words.begin() + static_cast<std::ptrdiff_t>(limit),
                    [&](const auto& later) {
                        return later.kind == machine::InstructionKind::Target &&
                            !emits_nothing(function, later);
                    });
                if (!body_work_follows && !condition_units) {
                    condition_units = fallthrough_condition();
                }
                if (!body_work_follows && (defs & *condition_units).none()) break;
                std::rotate(words.begin() + static_cast<std::ptrdiff_t>(at + 1),
                            words.begin() + static_cast<std::ptrdiff_t>(next),
                            words.begin() + static_cast<std::ptrdiff_t>(next + 1));
                changed = true;
                break;
            }
            reads |= uses;
            writes |= defs;
        }
    }
    return changed;
}

bool MachineLowerer::split_allocated_materializations(machine::Function& function) const {
    // Diagnosed interfaces can have no carrier for a result. Their
    // storage operands were never formed, so there is nothing to split.
    if (diagnostics_.errors()) return false;
    // Match the original per-word timing where the slot planner can
    // move these integer constants.
    const bool count_integer_words = (options_.schedule_insns2 || options_.delayed_branch) &&
        options_.register_allocation && !naked_ && !has_hazard_forms(function);
    const bool fill_merge_gaps = count_integer_words && options_.schedule_insns2 &&
        options_.optimize_for == OptimizationGoal::Speed;
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> words;
        words.reserve(block.instructions.size());
        for (auto& instruction : block.instructions) {
            if (!split_aggregate_copy(function, instruction, words) &&
                !split_select(function, instruction, words) &&
                !split_unaligned(function, instruction, words) &&
                !split_materialization(function, instruction, words, count_integer_words))
                words.push_back(std::move(instruction));
            else
                changed = true;
        }
        if (fill_merge_gaps) {
            changed = schedule_merge_load_gaps(function, block, words) || changed;
        }
        block.instructions = std::move(words);
    }
    return changed;
}

// The named value cell and the source-language object have disjoint
// storage. Interleave loads with earlier stores when two registers are
// available. Each side is accessed in ascending address order.
bool MachineLowerer::split_aggregate_copy(const machine::Function& function, const machine::Instruction& op,
                          std::vector<machine::Instruction>& words) const {
    const bool indexed = op.opcode == Opcode::AggregateIndexedLoad;
    const bool storing = op.opcode == Opcode::AggregateStore;
    if (!indexed && !storing && op.opcode != Opcode::AggregateLoad) return false;
    using R = machine::Register;
    const auto field = op.operands.size() - (indexed ? 2U : 1U);
    const auto home = std::get<machine::StackSlotOperand>(op.operands[field - 1]);
    const unsigned bytes = home.mode.bits / 8U;
    if (!bytes) return true;
    const auto address_mode = hir_.address_bits > 32 ? machine::i64 : machine::i32;
    const auto t0 = R::physical_register(staging_gpr(function, 0), address_mode);
    const auto* slot = std::get_if<machine::StackSlotOperand>(&op.operands.front());
    const auto* symbol = std::get_if<machine::SymbolOperand>(&op.operands.front());
    R base;
    if (indexed || symbol) {
        base = t0;
        auto address = target_instruction(indexed ? Opcode::IndexedAddress : Opcode::GlobalAddress,
                                          op.location);
        address.inline_site = op.inline_site;
        address.take_debug_place(op);
        address.defs = {base};
        address.clobbers = op.clobbers;
        if (indexed) {
            address.uses = {op.uses[0], op.uses[1]};
            address.operands = {register_operand(op.uses[0]), register_operand(op.uses[1]),
                                op.operands.back()};
        } else {
            address.operands = {*symbol};
        }
        if (!split_materialization(function, address, words, false))
            words.push_back(std::move(address));
    } else if (!slot) {
        base = op.uses.front();
    }
    unsigned alignment = static_cast<unsigned>(std::get<machine::ImmediateOperand>(
        op.operands[field]).value);
    alignment = std::min(alignment, subtarget_.has_feature(Feature::Mips3) && bytes >= 8 ? 8U : 4U);
    const auto offset = [&](const machine::StackSlotOperand& cell) -> std::int64_t {
        const auto& storage = function.stack_slots[cell.slot.value];
        if (!storage.frame_offset) alignment = std::min(alignment, storage.alignment);
        return cell.offset + storage.frame_offset.value_or(0);
    };
    const auto at_home = offset(home);
    const auto at_object = slot ? offset(*slot) : 0;
    const auto base_color = slot ? std::nullopt : assigned_gpr(function, base);
    // Forming a distant frame address needs one of the two staging
    // registers. Finish each store before the next load can claim it.
    const auto direct = [bytes](std::int64_t start) {
        return std::in_range<std::int16_t>(start) &&
               std::in_range<std::int16_t>(start + bytes - 1);
    };
    const bool staged = base_color == gpr_name(staging_gpr(function, 0));
    const bool near_home = function.stack_slots[home.slot.value].frame_offset && direct(at_home);
    const bool pair = !staged && base_color != "at" && near_home &&
                      (!slot || function.stack_slots[slot->slot.value].frame_offset) &&
                      direct(at_object);
    // A distant store of $at borrows the first staging register
    // for its address. If that holds the source base, carry the
    // data in the second staging register and leave $at free.
    const auto first = !storing && staged && !near_home
        ? staging_gpr(function, 1) : machine::PhysicalRegisterId{1};
    bool second = base_color == "at";
    std::optional<machine::Instruction> pending;
    for (unsigned done = 0; done < bytes;) {
        unsigned size = alignment;
        while (size > 1 && (size > bytes - done || (at_home + done) % size ||
                            (at_object + done) % size)) size /= 2;
        const machine::IntegerMode mode{static_cast<std::uint16_t>(size * 8)};
        const auto reg = R::physical_register(second ? staging_gpr(function, 0) : first, mode);
        const auto access = [&](bool load) {
            const auto* cell = (load == storing) ? &home : slot;
            auto insn = target_instruction(cell ? (load ? Opcode::LoadUnsigned : Opcode::Store)
                                                : (load ? Opcode::PointerLoadUnsigned : Opcode::PointerStore),
                                           op.location);
            insn.take_debug_place(op);
            insn.inline_site = op.inline_site;
            insn.may_trap = op.may_trap;
            insn.has_side_effects = op.has_side_effects;
            insn.may_load = load;
            insn.may_store = !load;
            if (cell) {
                auto operand = *cell;
                operand.mode = mode;
                operand.offset += done;
                insn.operands.push_back(operand);
            } else {
                insn.uses.push_back(base);
                insn.operands.push_back(register_operand(base));
            }
            if (load) insn.defs.push_back(reg);
            else {
                insn.uses.push_back(reg);
                insn.operands.push_back(register_operand(reg));
            }
            if (!cell) insn.operands.push_back(immediate_operand(done, 0, address_mode));
            return insn;
        };
        words.push_back(access(true));
        if (pending) words.push_back(std::move(*pending));
        pending = access(false);
        if (pair) second = !second;
        else {
            words.push_back(std::move(*pending));
            pending.reset();
        }
        done += size;
    }
    if (pending) words.push_back(std::move(*pending));
    return true;
}

bool MachineLowerer::split_select(const machine::Function& function, const machine::Instruction& value,
                  std::vector<machine::Instruction>& words) const {
    const auto op = decode_opcode(value.opcode);
    const bool boolean = floating_predicate(op);
    const bool floating = op == Opcode::Fselect;
    if (!boolean && !floating && op != Opcode::Select) return false;
    const auto dst = value.defs.front();
    const auto bits = dst.mode.bits;
    const bool fused = !value.condition_predicate.empty();
    const bool r6 = release6(subtarget_);
    const auto forms = conditional_select_instructions(subtarget_,
        boolean ? SelectCostQuery{32, true, true} : SelectCostQuery{bits, floating, fused});
    if (forms.empty()) return false;

    using R = machine::Register;
    const auto physical = [&](R reg) {
        return reg.kind == machine::RegisterKind::Physical ? reg :
            R::physical_register(machine::storage_register(function, reg.id).value(), reg.mode);
    };
    const auto word = [&](Opcode opcode, R result, std::vector<R> uses) -> machine::Instruction& {
        auto& insn = words.emplace_back(target_instruction(opcode, value.location));
        insn.inline_site = value.inline_site;
        insn.take_debug_place(value);
        insn.defs = {result};
        insn.uses = std::move(uses);
        return insn;
    };
    const auto zero = R::physical_register({0}, machine::i32);
    auto condition = value.uses.front();
    bool positive = true;
    if (boolean || fused) {
        auto compare = select_float_condition(subtarget_, value);
        if (fused) {
            compare.condition_predicate = value.condition_predicate;
            compare.uses.resize(2);
            compare.operands.resize(2);
        }
        compare.take_debug_place(value);
        condition = compare.defs.front();
        positive = compare.condition_predicate != Opcode::FcmpNe;
        words.push_back(std::move(compare));
    }
    if (boolean) {
        if (r6) {
            word(Opcode::Mfc1, physical(dst), {condition});
            auto& last = word(positive ? Opcode::Andi : Opcode::Addiu, dst, {physical(dst)});
            last.operands.push_back(immediate_operand(1, 0, machine::i32, false));
        } else {
            word(Opcode::ImmediateOne, physical(dst), {});
            word(positive ? Opcode::Movf : Opcode::Movt, dst, {zero, condition, physical(dst)});
        }
        return true;
    }
    const auto yes = value.uses[value.uses.size() - 2];
    const auto no = value.uses.back();
    const auto result = physical(dst);
    if (floating && r6) {
        if (!fused) {
            condition = R::physical_register(release6_condition_register(subtarget_), dst.mode);
            word(Opcode::Mtc1, condition, {value.uses.front()});
        }
        word(bits == 32 ? Opcode::SelS : Opcode::SelD, condition,
             {positive ? no : yes, positive ? yes : no, condition});
        word(bits == 32 ? Opcode::MovS : Opcode::MovD, dst, {condition});
        return true;
    }
    const auto scratch = [&] {
        const auto reg = expansion_scratch(function, value, machine::VirtualRegisterClass::Integer, 0);
        return R::physical_register(reg.value_or(machine::PhysicalRegisterId{1}), dst.mode);
    };
    if (r6) {
        const auto temp = scratch();
        word(Opcode::Seleqz, temp, {no, condition});
        word(Opcode::Selnez, result, {yes, condition});
        word(Opcode::MemoryOr, dst, {result, temp});
        return true;
    }
    const bool keeps_yes = result.id == physical(yes).id && result.id != physical(no).id;
    const auto from = keeps_yes ? no : yes;
    const auto retained = keeps_yes ? yes : no;
    const auto move = floating ? (bits == 32 ? Opcode::MovS : Opcode::MovD) : Opcode::MoveGpr;
    const auto work = !floating && result.id == physical(condition).id &&
        result.id != physical(retained).id ? scratch() : result;
    if (work.id != physical(retained).id) word(move, work, {retained});
    if (floating && work.id == physical(from).id) return true;
    const bool when_true = positive != keeps_yes;
    Opcode conditional;
    if (!floating) conditional = when_true ? Opcode::Movn : Opcode::Movz;
    else if (bits == 32) conditional = fused ? (when_true ? Opcode::MovtS : Opcode::MovfS)
                                             : (when_true ? Opcode::MovnS : Opcode::MovzS);
    else conditional = fused ? (when_true ? Opcode::MovtD : Opcode::MovfD)
                             : (when_true ? Opcode::MovnD : Opcode::MovzD);
    word(conditional, work.id == result.id ? dst : work, {from, condition,
        work.id == physical(retained).id ? retained : work});
    if (work.id != result.id) word(move, dst, {work});
    return true;
}

bool MachineLowerer::split_unaligned(const machine::Function& function, const machine::Instruction& op,
                     std::vector<machine::Instruction>& words) const {
    using R = machine::Register;
    const auto opcode = decode_opcode(op.opcode);
    const bool load = opcode == Opcode::UnalignedLoadSigned || opcode == Opcode::UnalignedLoadUnsigned;
    if ((!load && opcode != Opcode::UnalignedStore) || op.patch || op.uses.empty() ||
        (load && result_definitions(op) != 1)) return false;
    const auto data = load ? op.defs.front() : op.uses.back();
    const auto base = op.uses.front();
    if (!assigned_gpr(function, base)) return false;
    const auto storage = data.kind == machine::RegisterKind::Physical
        ? std::optional<machine::PhysicalRegisterId>{{data.id}} : machine::storage_register(function, data.id);
    if (!storage) return false;
    const bool floating = storage->value >= fpr_physical_base;
    const auto field = std::get_if<machine::ImmediateOperand>(&op.operands.back());
    const auto offset = field ? static_cast<std::int64_t>(field->value) : 0;
    const auto little = subtarget_.target().data_layout.byte_order == ByteOrder::Little;
    const auto bytes = (data.mode.bits + 7U) / 8U;
    if (bytes > 8 || !std::in_range<std::int16_t>(offset) ||
        !std::in_range<std::int16_t>(offset + bytes - 1)) return false;
    const auto color = [&](R r) {
        return r.kind == machine::RegisterKind::Physical ? r.id :
            machine::storage_register(function, r.id)->value;
    };
    const auto reg = [&](R r) { return R::physical_register({color(r)}, r.mode); };
    std::vector<unsigned> taken{color(base), color(data)};
    unsigned next_scratch = 0;
    const auto scratch = [&](machine::IntegerMode mode) {
        if (naked_) return R::physical_register(staging_gpr(function, op, next_scratch++), mode);
        for (const auto unit : {1U, staging_gpr(function, 1).value, staging_gpr(function, 2).value,
                                 staging_gpr(function, 3).value, staging_gpr(function, 0).value}) {
            if (std::ranges::find(taken, unit) != taken.end()) continue;
            taken.push_back(unit);
            return R::physical_register({unit}, mode);
        }
        return R{};
    };
    const auto append = [&](Opcode word, std::vector<R> defs, std::vector<R> uses,
                            std::optional<std::int64_t> imm = {}) {
        auto insn = target_instruction(word, op.location);
        insn.take_debug_place(op);
        insn.inline_site = op.inline_site;
        insn.defs = std::move(defs);
        insn.uses = std::move(uses);
        if (imm) insn.operands = {immediate_operand(
            static_cast<std::uint64_t>(*imm), 0, machine::i32, *imm < 0)};
        insn.may_load = word == Opcode::MemoryLb || word == Opcode::MemoryLbu ||
                        word == Opcode::MemoryLwl || word == Opcode::MemoryLwr ||
                        word == Opcode::MemoryLdl || word == Opcode::MemoryLdr;
        insn.may_store = word == Opcode::MemorySb || word == Opcode::MemorySwl ||
                         word == Opcode::MemorySwr || word == Opcode::MemorySdl ||
                         word == Opcode::MemorySdr;
        insn.has_side_effects = insn.may_store || (insn.may_load && op.has_side_effects);
        words.push_back(std::move(insn));
    };
    const auto merge_width = floating ? floating_merge_width(data.mode.bits, load) : 0;
    const auto merge = [&](R image, R result, unsigned width, std::int64_t at) {
        const auto left = at + (little ? width - 1 : 0);
        const auto right = at + (little ? 0 : width - 1);
        if (load) {
            append(width == 4 ? Opcode::MemoryLwl : Opcode::MemoryLdl, {image}, {base}, left);
            append(width == 4 ? Opcode::MemoryLwr : Opcode::MemoryLdr, {result}, {base, image}, right);
        } else {
            append(width == 4 ? Opcode::MemorySwl : Opcode::MemorySdl, {}, {base, image}, left);
            append(width == 4 ? Opcode::MemorySwr : Opcode::MemorySdr, {}, {base, image}, right);
        }
    };
    if (merge_width != 0) {
        const auto image = scratch(merge_width == 4 ? machine::i32 : machine::i64);
        if (merge_width == bytes) {
            if (!load) append(bytes == 4 ? Opcode::Mfc1 : Opcode::Dmfc1, {image}, {data});
            merge(image, image, bytes, offset);
            if (load) append(bytes == 4 ? Opcode::Mtc1 : Opcode::Dmtc1, {data}, {image});
        } else {
            const auto low = R::physical_register(*storage, machine::i32);
            const auto low_at = offset + (little ? 0 : 4);
            const auto high_at = offset + (little ? 4 : 0);
            if (!load) append(Opcode::Mfc1, {image}, {low});
            merge(image, image, 4, low_at);
            if (load) append(Opcode::Mtc1, {low}, {image});
            else append(Opcode::Mfc1High, {image}, {data});
            merge(image, image, 4, high_at);
            if (load) append(Opcode::Mtc1High, {data}, {image, low});
        }
    } else if (floating || release6(subtarget_)) {
        // Copy each potentially misaligned byte through the aligned cell.
        // The original access fixes the external side-effect order.
        const auto cell = std::ranges::find(function.stack_slots, "$aggregate.carrier", &machine::StackSlot::name);
        if (cell == function.stack_slots.end() || cell->elided || cell->size < bytes) return false;
        const auto byte = naked_ ? scratch(machine::i32) : R::physical_register({1}, machine::i32);
        const auto stack = [&](Opcode word, R value, unsigned displacement, machine::IntegerMode mode, bool read) {
            auto insn = target_instruction(word, op.location);
            insn.take_debug_place(op);
            insn.inline_site = op.inline_site;
            insn.operands = {machine::StackSlotOperand{cell->id, static_cast<std::int32_t>(displacement), mode}};
            if (read) {
                insn.defs = {value};
                insn.may_load = true;
            } else {
                insn.uses = {value};
                insn.operands.push_back(register_operand(value));
                insn.has_side_effects = insn.may_store = true;
            }
            words.push_back(std::move(insn));
        };
        const auto aligned = [&](bool read) {
            if (floating && bytes == 8 && !subtarget_.has_feature(Feature::Mips2)) {
                for (unsigned half = 0; half < 2; ++half) {
                    const auto r = R::physical_register({storage->value + half}, machine::i32);
                    stack(read ? Opcode::Fload : Opcode::Fstore, r,
                          4 * (little ? half : 1 - half), machine::i32, read);
                }
            } else {
                const auto word = floating ? (read ? Opcode::Fload : Opcode::Fstore) :
                    !read ? Opcode::Store : opcode == Opcode::UnalignedLoadSigned ?
                    Opcode::LoadSigned : Opcode::LoadUnsigned;
                stack(word, data, 0, data.mode, read);
            }
        };
        if (!load) aligned(false);
        for (unsigned i = 0; i < bytes; ++i) {
            if (load) {
                append(Opcode::MemoryLbu, {byte}, {base}, offset + i);
                stack(Opcode::Store, byte, i, machine::i8, false);
            } else {
                stack(Opcode::LoadUnsigned, byte, i, machine::i8, true);
                append(Opcode::MemorySb, {}, {base, byte}, offset + i);
            }
        }
        if (load) aligned(true);
    } else if (bytes == 1) {
        if (load) append(opcode == Opcode::UnalignedLoadSigned ? Opcode::MemoryLb : Opcode::MemoryLbu,
                         {data}, {base}, offset);
        else append(Opcode::MemorySb, {}, {base, data}, offset);
    } else if (bytes == 2) {
        const auto upper = little ? 1 : 0;
        const auto first = scratch(data.mode);
        if (load) {
            const auto second = scratch(data.mode);
            append(opcode == Opcode::UnalignedLoadSigned ? Opcode::MemoryLb : Opcode::MemoryLbu,
                   {first}, {base}, offset + upper);
            append(Opcode::MemoryLbu, {second}, {base}, offset + 1 - upper);
            append(Opcode::Sll, {first}, {first}, 8);
            append(Opcode::MemoryOr, {data}, {first, second});
        } else {
            append(Opcode::MemorySb, {}, {base, data}, offset + 1 - upper);
            append(Opcode::MemorySrl, {first}, {data}, 8);
            append(Opcode::MemorySb, {}, {base, first}, offset + upper);
        }
    } else {
        if (load) {
            const bool alias = color(data) == color(base);
            const auto merged = alias ? scratch(data.mode) : reg(data);
            merge(merged, alias ? merged : data, bytes, offset);
            if (alias) append(Opcode::MoveGpr, {data}, {merged});
        } else {
            merge(data, data, bytes, offset);
        }
    }
    return true;
}

bool MachineLowerer::split_materialization(const machine::Function& function,
                           const machine::Instruction& value,
                           std::vector<machine::Instruction>& words,
                           bool count_integer_words) const {
    using R = machine::Register;
    using I = Instruction;
    if (value.kind != machine::InstructionKind::Target ||
        result_definitions(value) != 1 ||
        (value.operands.empty() && value.opcode != Opcode::Freinterpret &&
         value.opcode != Opcode::Fptosi &&
         value.opcode != Opcode::Fptoui) || emits_nothing(function, value)) {
        return false;
    }
    const auto opcode = decode_opcode(value.opcode);
    const auto target = value.defs.front();
    const auto target_gpr = assigned_gpr(function, target);
    const auto fixed = [](std::uint32_t reg, machine::IntegerMode mode) {
        return R::physical_register({reg}, mode);
    };
    const auto zero = fixed(0, machine::i32);
    const auto staging = [&](unsigned slot) { return staging_gpr(function, value, slot).value; };
    const auto scratch = fixed(staging(0), subtarget_.has_feature(Feature::Mips3)
                                     ? machine::i64 : machine::i32);
    const auto first = words.size();
    const auto append = [&](Opcode op, R destination,
                            std::vector<R> sources,
                            std::vector<machine::Operand> operands = {}) {
        auto part = target_instruction(op, value.location);
        part.inline_site = value.inline_site;
        part.defs = {destination};
        part.uses = std::move(sources);
        part.operands = std::move(operands);
        part.take_debug_place(value);
        words.push_back(std::move(part));
    };
    const auto append_immediate = [&](Opcode op, R dest,
                                      std::vector<R> uses, std::int64_t imm) {
        append(op, dest, std::move(uses),
               {machine::ImmediateOperand{static_cast<std::uint64_t>(imm), 0,
                                          machine::i32, imm < 0}});
    };
    const auto integer = [&](R dest, std::uint64_t bits) {
        immediate_parts(bits, dest.mode.bits, [&](I inst, bool reads_dest,
                                                  std::int64_t imm) {
            if (inst == I::Li) {
                const auto word = static_cast<std::uint32_t>(imm);
                if (imm >= -32768 && imm <= 32767) {
                    append_immediate(Opcode::Addiu, dest, {zero}, imm);
                } else if (word <= 0xffffU) {
                    append_immediate(Opcode::Ori, dest, {zero}, word);
                } else {
                    append_immediate(Opcode::Lui, dest, {}, word >> 16U);
                    if (word & 0xffffU) {
                        const auto low = count_integer_words && opcode == Opcode::Constant
                            ? Opcode::Ori : Opcode::OriLow;
                        append_immediate(low, dest, {dest}, word & 0xffffU);
                    }
                }
                return;
            }
            const auto part =
                inst == I::Ori ? Opcode::Ori :
                inst == I::Addiu ? Opcode::Addiu :
                inst == I::Dsll ? Opcode::Dsll :
                inst == I::Dsll32 ? Opcode::Dsll32 :
                inst == I::Dsrl ? Opcode::Dsrl :
                inst == I::Dsrl32 ? Opcode::Dsrl32 :
                inst == I::Dahi ? Opcode::Dahi : Opcode::Dati;
            append_immediate(part, dest, {reads_dest ? dest : zero}, imm);
        }, has_upper_immediates(subtarget_));
    };
    if ((opcode == Opcode::Fptosi || opcode == Opcode::Fptoui) && target_gpr &&
        value.uses.size() == 1 && (opcode == Opcode::Fptosi || target.mode.bits < 32) &&
        (target.mode.bits <= 32 || has_long_conversion(subtarget_))) {
        const auto src = value.uses.front();
        const auto storage = src.kind == machine::RegisterKind::Physical
            ? std::optional<machine::PhysicalRegisterId>{{src.id}}
            : function.virtual_register_assignments[src.id];
        if (!storage || storage->value < fpr_physical_base) return false;
        const bool wide = target.mode.bits > 32;
        const auto floating = expansion_scratch(function, value, machine::VirtualRegisterClass::Floating, 0);
        const auto word = fixed(floating ? floating->value : fpr_physical_base + 2, wide ? machine::i64 : machine::i32);
        append(Opcode::FtruncateInt, word, {src});
        words.back().has_side_effects = value.has_side_effects;
        append(wide ? Opcode::Dmfc1 : Opcode::Mfc1, target, {word});
        if (target.mode.bits < 32) {
            if (opcode == Opcode::Fptoui || selects_sign_extension(subtarget_)) {
                append(opcode == Opcode::Fptoui ? Opcode::Trunc : Opcode::Sext, target,
                       {target}, {register_operand(target)});
            } else {
                const auto shift = target.mode.bits == 16 ? 16 : 24;
                append_immediate(Opcode::Sll, target, {target}, shift);
                append_immediate(Opcode::Sra, target, {target}, shift);
            }
        }
    } else if (opcode == Opcode::Freinterpret && value.uses.size() == 2 &&
               target.mode.bits == 64 && !fpr_words_through_memory(subtarget_)) {
        const auto destination = target.kind == machine::RegisterKind::Physical
            ? std::optional<machine::PhysicalRegisterId>{{target.id}}
            : machine::storage_register(function, target.id);
        if (!destination || destination->value < fpr_physical_base ||
            !assigned_gpr(function, value.uses[0]) ||
            !assigned_gpr(function, value.uses[1])) return false;
        // The high-half write preserves the low half produced by MTC1.
        const auto low_half = fixed(destination->value, machine::i32);
        append(Opcode::Mtc1, low_half, {value.uses[0]});
        append(Opcode::Mtc1High, target, {value.uses[1], low_half});
    } else if (opcode == Opcode::FnegSign && value.uses.size() == 1 &&
        (target.mode.bits == 32 || subtarget_.has_feature(Feature::Mips3))) {
        const auto fp_color = [&](R reg) {
            if (reg.kind == machine::RegisterKind::Physical) return reg.id >= fpr_physical_base;
            const auto assigned = function.virtual_register_assignments[reg.id];
            return assigned && assigned->value >= fpr_physical_base;
        };
        if (!fp_color(target) || !fp_color(value.uses.front())) return false;
        const bool wide = target.mode.bits == 64;
        const auto bits = fixed(staging(0), target.mode), mask = fixed(staging(1), target.mode);
        append(wide ? Opcode::Dmfc1 : Opcode::Mfc1, bits, value.uses);
        append_immediate(Opcode::Lui, mask, {}, 0x8000);
        if (wide) append_immediate(Opcode::Dsll32, mask, {mask}, 0);
        append(Opcode::XorWord, bits, {bits, mask});
        append(wide ? Opcode::Dmtc1 : Opcode::Mtc1, target, {bits});
    } else if (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge &&
        target_gpr && value.operands.size() == 2 &&
        std::ranges::all_of(value.uses, [&](R reg) { return assigned_gpr(function, reg).has_value(); })) {
        const auto* imm = std::get_if<machine::ImmediateOperand>(&value.operands.back());
        if (opcode == Opcode::CmpEq || opcode == Opcode::CmpNe) {
            const auto number = imm ? std::optional{static_cast<std::int64_t>(imm->value)}
                                    : std::nullopt;
            const bool includes_zero = std::ranges::any_of(value.uses, [](R reg) {
                return reg.kind == machine::RegisterKind::Physical && reg.id == 0;
            });
            if (octeon_equality(subtarget_, opcode == Opcode::CmpEq, includes_zero, number))
                return false;
        }
        const auto emit = [&](Opcode part, R dest, std::vector<R> uses,
                              std::optional<std::int64_t> field) {
            if (field)
                append_immediate(part, dest, std::move(uses), *field);
            else
                append(part, dest, std::move(uses));
        };
        if (!comparison_parts(opcode, imm, target, value.uses.front(),
                              imm ? R{} : value.uses.back(), emit)) return false;
        // Single-word predicates already have their slot handling.
        if (words.size() == first + 1) {
            words.pop_back();
            return false;
        }
    } else if ((opcode == Opcode::Zext || opcode == Opcode::Sext) &&
               target_gpr && assigned_gpr(function, value.uses.front())) {
        const auto source = value.uses.front();
        if (opcode == Opcode::Zext && source.mode.bits == 32 &&
            subtarget_.has_feature(Feature::Mips3)) {
            append_immediate(Opcode::Dsll32, target, {source}, 0);
            append_immediate(Opcode::Dsrl32, target, {target}, 0);
        } else if (opcode == Opcode::Sext && (source.mode.bits == 16 || source.mode.bits <= 8) &&
                   !selects_sign_extension(subtarget_)) {
            const auto amount = source.mode.bits == 16 ? 16 : 24;
            append_immediate(Opcode::Sll, target, {source}, amount);
            append_immediate(Opcode::Sra, target, {target}, amount);
        } else {
            return false;
        }
    } else if (opcode == Opcode::Constant || opcode == Opcode::Fconstant) {
        const auto& imm = std::get<machine::ImmediateOperand>(value.operands.front());
        if (opcode == Opcode::Constant) {
            if (!target_gpr || imm.high != 0 ||
                single_instruction_constant(imm.value, imm.high, target.mode.bits) ||
                prefer_integer_literal(options_, hir_.address_bits, imm)) {
                return false;
            }
            integer(target, imm.value);
        } else {
            const auto color = target.kind == machine::RegisterKind::Physical ?
                std::optional<machine::PhysicalRegisterId>{{target.id}} : machine::storage_register(function, target.id);
            if (!color || (imm.value == 0 && imm.high == 0)) return false;
            const bool pair = target.mode.bits == 64 && !subtarget_.has_feature(Feature::Mips3);
            const bool pool = prefer_float_literal(options_, subtarget_, hir_.address_bits, imm) ||
                (pair && fpr_words_through_memory(subtarget_));
            if (color->value >= fpr_physical_base && pool) {
                const auto address = fixed(staging(0), {static_cast<std::uint16_t>(hir_.address_bits)});
                auto base = address;
                auto load = Opcode::FloadPoolLo;
                if (options_.code_model == CodeModel::Tiny && !literal_data_base(options_)) {
                    append(Opcode::FloadPoolPc, target, {}, {imm});
                    words.back().may_load = true;
                    words.back().result_extension = value.result_extension;
                    words.back().result_composition = value.result_composition;
                    return true;
                }
                if (const auto* data = literal_data_base(options_)) {
                    const auto unit = gpr_id(data->base);
                    if (!unit) return false;
                    base = fixed(unit->value, address.mode);
                    load = Opcode::FloadPoolGp;
                } else if (pic_ == PicModel::Pic) {
                    const bool wide = hir_.address_bits == 64;
                    append(wide ? Opcode::LoadGotPage : Opcode::LoadGot, address,
                           {fixed(28, address.mode)}, {imm});
                    words.back().may_load = true;
                    if (wide) load = Opcode::FloadPoolGot;
                } else if (hir_.address_bits == 64 && options_.code_model == CodeModel::Large) {
                    append(Opcode::LuiHighest, address, {}, {imm});
                    append(Opcode::AddHigher, address, {address}, {imm});
                    append_immediate(Opcode::Dsll, address, {address}, 16);
                    append(Opcode::AddHi, address, {address}, {imm});
                    append_immediate(Opcode::Dsll, address, {address}, 16);
                    append(Opcode::AddLo, address, {address}, {imm});
                    load = Opcode::FloadPool;
                } else {
                    append(Opcode::LuiHi, address, {}, {imm});
                }
                if (imm.mode.bits == 64 && !subtarget_.has_feature(Feature::Mips2)) {
                    const auto little = subtarget_.target().data_layout.byte_order == ByteOrder::Little;
                    for (unsigned word = 0; word < 2; ++word) {
                        const auto fp = fixed(color->value + (little ? word : 1 - word), machine::i32);
                        append(load, fp, {base}, {imm, immediate_operand(4 * word, 0, machine::i32)});
                        words.back().may_load = true;
                    }
                } else {
                    append(load, target, {base}, {imm});
                    words.back().may_load = true;
                }
            } else if (pair) {
                if (color->value < fpr_physical_base) return false;
                const auto low = fixed(staging(0), machine::i32), high = fixed(staging(1), machine::i32);
                integer(low, static_cast<std::uint32_t>(imm.value));
                integer(high, static_cast<std::uint32_t>(imm.value >> 32));
                const auto even = fixed(color->value, machine::i32);
                append(Opcode::Mtc1, even, {low});
                append(Opcode::Mtc1High, target, {high, even});
            } else if (color->value < fpr_physical_base) {
                integer(fixed(color->value, target.mode), imm.value);
            } else {
                integer(fixed(scratch.id, target.mode), imm.value);
                append(target.mode.bits <= 32 ? Opcode::Mtc1 : Opcode::Dmtc1,
                       target, {fixed(scratch.id, target.mode)});
            }
        }
    } else if ((opcode == Opcode::GlobalAddress || opcode == Opcode::LabelAddress) &&
               target_gpr) {
        const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
        if (symbol && (object_data_base(hir_, options_, *symbol) ||
                       thread_local_object(hir_, *symbol) ||
                       pcrel_object(subtarget_, options_, hir_, *symbol))) {
            return false;
        }
        const auto wide = hir_.address_bits > 32;
        const auto& operand = value.operands.front();
        if (symbol ? got_symbol(pic_, hir_, *symbol) : pic_ == PicModel::Pic) {
            const bool local = !symbol || local_symbol(hir_, *symbol);
            if (!local && (symbol->addend < -32768 || symbol->addend > 32767))
                return false;
            auto got = operand;
            if (!local) std::get<machine::SymbolOperand>(got).addend = 0;
            append(wide ? (local ? Opcode::LoadGotPage : Opcode::LoadGotDisp)
                        : Opcode::LoadGot,
                   target, {fixed(28, target.mode)}, {std::move(got)});
            words.back().may_load = true;
            if (local) {
                if (!symbol || !symbol->jump_table)
                    append(wide ? Opcode::AddGotOfst : Opcode::AddLo,
                           target, {target}, {operand});
            } else if (symbol->addend) {
                // A non-local GOT entry has already applied all relocations.
                append_immediate(wide ? Opcode::Daddiu : Opcode::Addiu,
                                 target, {target}, symbol->addend);
            }
        } else if (low_addresses(subtarget_, options_)) {
            append(Opcode::AddLo, target, {fixed(0, target.mode)}, {operand});
        } else {
            if (wide && options_.code_model == CodeModel::Large) {
                append(Opcode::LuiHighest, target, {}, {operand});
                append(Opcode::AddHigher, target, {target}, {operand});
                append_immediate(Opcode::Dsll, target, {target}, 16);
                append(Opcode::AddHi, target, {target}, {operand});
                append_immediate(Opcode::Dsll, target, {target}, 16);
            } else {
                append(Opcode::LuiHi, target, {}, {operand});
            }
            append(Opcode::AddLo, target, {target}, {operand});
        }
    } else {
        return false;
    }

    // Only the last word defines the original virtual value. The earlier
    // words use its physical storage without defining that value early.
    const auto colored = [&](R reg) {
        if (reg.id != target.id || reg.kind != target.kind ||
            reg.kind != machine::RegisterKind::Virtual) return reg;
        return fixed(machine::storage_register(function, reg.id)->value, reg.mode);
    };
    for (auto i = first; i < words.size(); ++i) {
        auto& word = words[i];
        for (auto& reg : word.uses) reg = colored(reg);
        if (i + 1 < words.size()) word.defs.front() = colored(word.defs.front());
    }
    words.back().result_extension = value.result_extension;
    words.back().result_composition = value.result_composition;
    return true;
}

// Give formed reads short allocated ranges so ordinary scheduling can
// move the formation or its consumer. Available recipes live only until
// their physical register is overwritten; no value crosses a block edge.
bool MachineLowerer::materialize_slot_operands(machine::Function& function) const {
    if ((!options_.schedule_insns2 && !options_.delayed_branch) || !options_.rematerialize || naked_)
        return false;
    std::unordered_map<std::uint32_t, machine::Instruction> recipes;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (value.defs.size() == 1 && formed_value(function, value.defs[0]))
                recipes.emplace(value.defs[0].id, value);
        }
    }
    if (recipes.empty()) return false;
    const native::LivenessIdentity storage = [&](machine::Register reg)
        -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Physical) return reg.id;
        if (const auto color = machine::storage_register(function, reg.id)) return color->value;
        return std::nullopt;
    };
    const auto liveness = native::compute_liveness(function, 64, storage,
                                                   phi_instruction);
    // A call's clobbers kill physical liveness, but a split value must
    // still reach the store that precedes that call.
    const auto virtual_live = native::virtual_liveness(function, phi_instruction);
    auto colors = allocatable_gprs(function);
    const auto file = register_file(function);
    auto own = native::call_preservation(file, subtarget_.target(),
        *abi_model(function.abi), pic_ != PicModel::None, physical_register_id);
    unpreserve_planned(hir_.function(function.source), file, function, own,
                      hir_.address_bits == 32);
    std::erase_if(colors, [&](auto color) {
        return own.preserved_bits[color.value] != 0 &&
            std::find(function.callee_saved_registers.begin(),
                      function.callee_saved_registers.end(), color) ==
                function.callee_saved_registers.end();
    });
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<native::LiveSet> occupied(block.instructions.size());
        native::walk_liveness(block, liveness.blocks[liveness.index(block.id)],
            storage, phi_instruction,
            [&](std::size_t index, const auto& before, const auto& after) {
                occupied[index] = before;
                occupied[index].unite(after);
                for (const auto* list : {&block.instructions[index].defs,
                                        &block.instructions[index].clobbers}) {
                    for (const auto reg : *list)
                        if (const auto id = storage(reg)) occupied[index].insert(*id);
                }
            });
        native::walk_liveness(block, virtual_live.blocks[virtual_live.index(block.id)],
            [](machine::Register reg) -> std::optional<std::size_t> {
                if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
                return std::nullopt;
            }, phi_instruction,
            [&](std::size_t index, const auto& before, const auto& after) {
                for (const auto* live : {&before, &after}) {
                    live->each([&](std::size_t id) {
                        if (const auto assigned = machine::storage_register(
                                function, static_cast<std::uint32_t>(id)))
                            occupied[index].insert(assigned->value);
                    });
                }
            });
        struct Available {
            machine::Instruction recipe;
            machine::Register value;
        };
        std::vector<Available> available;
        std::vector<machine::Instruction> instructions;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            auto value = block.instructions[index];
            // Materialize repeated target inputs here. The spill pass
            // handles remaining recipes, including boundary operands.
            if ((value.kind == machine::InstructionKind::Target &&
                 !phi_instruction(value) && value.opcode != Opcode::Machine &&
                 !value.patch)) {
                for (auto& use : value.uses) {
                    const auto found = recipes.find(use.id);
                    if (use.kind != machine::RegisterKind::Virtual ||
                        found == recipes.end()) continue;
                    auto recipe = found->second;
                    const auto old = use;
                    if (recipe.opcode == Opcode::Constant) {
                        const auto& immediate = std::get<machine::ImmediateOperand>(recipe.operands[0]);
                        const auto word = static_cast<std::int32_t>(immediate.value);
                        if (immediate.high != 0 ||
                            word_instructions(static_cast<std::uint32_t>(word)) != 1 ||
                            (old.mode.bits > 32 && static_cast<std::int64_t>(immediate.value) != word))
                            continue;
                    }
                    std::optional<machine::SymbolOperand> folded;
                    // Preserve the folded absolute addressing form.
                    if (recipe.opcode == Opcode::GlobalAddress &&
                        use == value.uses.front() && displacement_access(value, subtarget_)) {
                        auto symbol = std::get<machine::SymbolOperand>(recipe.operands[0]);
                        if (!object_data_base(hir_, options_, symbol)) {
                            if (value.operands.size() > 1) {
                                const auto* offset = std::get_if<machine::ImmediateOperand>(&value.operands.back());
                                if (!offset) continue;
                                symbol.addend += static_cast<std::int64_t>(offset->value);
                            }
                            recipe.opcode = Opcode::GlobalHigh;
                            recipe.operands = {symbol};
                            folded = symbol;
                        }
                    }
                    if (recipe.opcode == Opcode::GlobalAddress) continue;
                    // An instruction may overwrite a held value as it reads
                    // it, unless its encoding keeps the two registers apart.
                    const auto apart = allocation_constraints(function, value).distinct;
                    const auto clashes = [&](machine::Register held) {
                        const auto shares = [&](machine::Register reg) { return storage(reg) == storage(held); };
                        return std::ranges::any_of(value.clobbers, shares) || std::ranges::any_of(apart, [&](const auto& pair) {
                            return (pair.first == old && shares(pair.second)) || (pair.second == old && shares(pair.first));
                        });
                    };
                    const auto cached = std::find_if(available.begin(), available.end(),
                        [&](const Available& entry) {
                            return entry.recipe.opcode == recipe.opcode &&
                                entry.recipe.operands == recipe.operands &&
                                entry.value.mode == old.mode && !clashes(entry.value);
                        });
                    if (cached != available.end()) {
                        use = cached->value;
                    } else {
                        auto color = colors.end();
                        std::size_t longest = 0;
                        for (auto candidate = colors.begin(); candidate != colors.end(); ++candidate) {
                            if (occupied[index].contains(candidate->value)) continue;
                            auto end = index + 1;
                            while (end < occupied.size() &&
                                   !occupied[end].contains(candidate->value)) ++end;
                            if (color == colors.end() || end > longest) {
                                color = candidate;
                                longest = end;
                            }
                        }
                        if (color == colors.end()) continue;
                        std::erase_if(available, [&](const auto& entry) {
                            return storage(entry.value) == color->value;
                        });
                        const auto id = static_cast<std::uint32_t>(function.virtual_registers.size());
                        use = machine::Register::virtual_register({id}, old.mode);
                        function.virtual_registers.push_back(old.mode);
                        function.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
                        function.virtual_register_assignments.push_back(*color);
                        function.rematerialized_immediates.push_back(std::nullopt);
                        recipe.defs = {use};
                        recipe.clobbers.clear();
                        // This materialization can be far from the
                        // definition. It serves the current use.
                        recipe.take_debug_place(value);
                        recipe.location = value.location;
                        recipe.inline_site = value.inline_site;
                        instructions.push_back(recipe);
                        available.push_back({recipe, use});
                    }
                    occupied[index].insert(*storage(use));
                    if (folded) {
                        if (value.operands.size() == 1) value.operands.push_back(*folded);
                        else value.operands.back() = *folded;
                    }
                    for (auto& operand : value.operands) {
                        if (auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                            reg && reg->value == old) reg->value = use;
                    }
                    changed = true;
                }
            }
            std::erase_if(available, [&](const Available& entry) {
                for (const auto* list : {&value.defs, &value.clobbers})
                    for (const auto reg : *list)
                        if (storage(reg) == storage(entry.value)) return true;
                if (value.kind == machine::InstructionKind::Call) {
                    return std::none_of(value.call_preserved_views.begin(),
                        value.call_preserved_views.end(), [&](machine::Register view) {
                            return storage(view) == storage(entry.value) &&
                                view.mode.bits >= entry.value.mode.bits;
                        });
                }
                return false;
            });
            instructions.push_back(std::move(value));
        }
        block.instructions = std::move(instructions);
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
