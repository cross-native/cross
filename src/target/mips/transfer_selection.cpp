// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include <limits>

namespace cross::mips::detail {

// Edge plans are keyed by source and CFG target: a conditional branch
// with both destinations out of line plans each of its edges.
std::uint64_t FunctionPlanner::edge_key(machine::BlockId source,
                              machine::BlockId target) {
    return std::uint64_t{source.value} << 32 | target.value;
}

std::string FunctionPlanner::label_prefix(const machine::Function& function) const {
    return ".Lcross.mips." + hir::label_stem(hir_.function(function.source));
}

std::string FunctionPlanner::block_label(const machine::Function& function,
                        machine::BlockId block) const {
    return label_prefix(function) + ".bb." + std::to_string(block.value);
}

bool FunctionPlanner::same_physical_assignment(const machine::Function& function,
                              machine::Register left,
                              machine::Register right) const {
    if (left == right) return true;
    const auto storage = [&](machine::Register value)
        -> std::optional<machine::PhysicalRegisterId> {
        if (value.kind == machine::RegisterKind::Physical) {
            return machine::PhysicalRegisterId{value.id};
        }
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= function.virtual_register_assignments.size()) {
            return std::nullopt;
        }
        return function.virtual_register_assignments[value.id];
    };
    const auto lhs = storage(left);
    const auto rhs = storage(right);
    return lhs && rhs && lhs == rhs;
}

// Whether a PHI copy from `source` to `target` moves nothing: they share
// a register or a home register, or neither has one and their homes
// share a cell.
bool FunctionPlanner::same_phi_location(const machine::Function& function, machine::Register source,
                       machine::Register target) const {
    if (same_physical_assignment(function, source, target) ||
        same_home_register(function, source, target)) {
        return true;
    }
    const auto home = [&](machine::Register value) -> const machine::StackSlot* {
        if (value.kind != machine::RegisterKind::Virtual ||
            function.virtual_register_assignments[value.id] ||
            machine::home_register(function, value.id))
            return nullptr;
        const auto* slot = spill_slot(function, value);
        return slot && !slot->elided && slot->frame_offset ? slot : nullptr;
    };
    const auto* left = home(source);
    const auto* right = home(target);
    return left && right && left->frame_offset == right->frame_offset;
}

bool FunctionPlanner::edge_has_phi_copies(const machine::Function& function,
                         machine::BlockId predecessor,
                         machine::BlockId successor) const {
    const auto* found = find_block(function, successor);
    if (!found) return false;
    for (const auto& phi : found->instructions) {
        if (phi.kind != machine::InstructionKind::Target ||
            phi.opcode != Opcode::Phi || phi.defs.empty()) {
            continue;
        }
        for (std::size_t index = 0;
             index + 1 < phi.operands.size(); index += 2) {
            const auto* incoming =
                std::get_if<machine::BlockOperand>(
                    &phi.operands[index]);
            const auto* source =
                std::get_if<machine::RegisterOperand>(
                    &phi.operands[index + 1]);
            if (!incoming || !source ||
                incoming->target != predecessor) {
                continue;
            }
            if (!same_phi_location(function, source->value, phi.defs.front())) {
                return true;
            }
            break;
        }
    }
    return false;
}

std::optional<AssignedPhiCopy> FunctionPlanner::single_assigned_gpr_phi_copy(
    const machine::Function& function,
    machine::BlockId predecessor,
    machine::BlockId successor) const {
    const auto* found = find_block(function, successor);
    if (!found) return std::nullopt;
    std::optional<AssignedPhiCopy> result;
    for (const auto& phi : found->instructions) {
        if (phi.kind != machine::InstructionKind::Target ||
            phi.opcode != Opcode::Phi || phi.defs.empty()) {
            continue;
        }
        for (std::size_t index = 0;
             index + 1 < phi.operands.size(); index += 2) {
            const auto* incoming = std::get_if<machine::BlockOperand>(
                &phi.operands[index]);
            const auto* source = std::get_if<machine::RegisterOperand>(
                &phi.operands[index + 1]);
            if (!incoming || !source ||
                incoming->target != predecessor) {
                continue;
            }
            const auto target = phi.defs.front();
            if (same_phi_location(function, source->value, target)) break;
            const bool scalar_integer =
                target.kind == machine::RegisterKind::Virtual &&
                target.id < function.virtual_register_classes.size() &&
                function.virtual_register_classes[target.id] ==
                    machine::VirtualRegisterClass::Integer &&
                target.mode.bits <= 64;
            const auto source_gpr = assigned_gpr(
                function, source->value);
            const auto target_gpr = assigned_gpr(function, target);
            if (!scalar_integer || !source_gpr || !target_gpr || result) {
                return std::nullopt;
            }
            result = AssignedPhiCopy{
                machine::Register::physical_register(*gpr_id(*source_gpr), source->value.mode),
                machine::Register::physical_register(*gpr_id(*target_gpr), target.mode)};
            break;
        }
    }
    return result;
}

std::string FunctionPlanner::numbered_label(const machine::Function& function,
                           std::uint32_t number) const {
    return label_prefix(function) + ".tmp." + std::to_string(number);
}

std::string FunctionPlanner::local_label(const machine::Function& function) {
    return numbered_label(function, plan_.next_label++);
}

std::string FunctionPlanner::resume_label(const machine::Function& function,
                         const SuccessorDelayEntry& entry) const {
    return entry.forward
        ? block_label(function, *entry.forward)
        : numbered_label(function, entry.resume_id);
}

machine::ImmediateOperand FunctionPlanner::control_immediate(std::int64_t value) {
    return {static_cast<std::uint64_t>(value), 0, machine::i32, value < 0};
}

Opcode FunctionPlanner::address_adjustment() const {
    return wide_addresses_ ? Opcode::LateDaddiu : Opcode::LateAddiu;
}

machine::Instruction FunctionPlanner::control_word(
    Opcode opcode, std::vector<machine::Register> defs,
    std::vector<machine::Register> uses,
    std::optional<machine::Operand> field) {
    machine::Instruction word;
    word.opcode = opcode;
    word.defs = std::move(defs);
    word.uses = std::move(uses);
    word.has_side_effects = true; // These words remain in their program.
    word.may_store = opcode == Opcode::LateSw || opcode == Opcode::LateSd;
    word.may_load = opcode == Opcode::LateLw || opcode == Opcode::LateLd;
    const auto operand = [&](machine::Register reg) {
        if (reg.id != hi_storage.value && reg.id != lo_storage.value)
            word.operands.emplace_back(machine::RegisterOperand{reg});
    };
    const bool link = opcode == Opcode::LateJal || opcode == Opcode::LateJalPic0 ||
                      opcode == Opcode::LateJalr;
    if (!link) for (const auto reg : word.defs) operand(reg);
    const auto address = field &&
        (std::holds_alternative<machine::FrameAddressOperand>(*field) ||
         (word.may_load && std::holds_alternative<machine::SymbolOperand>(*field)));
    for (const auto reg : std::span(word.uses).first(word.uses.size() - address)) operand(reg);
    if (field) word.operands.push_back(std::move(*field));
    return word;
}

bool FunctionPlanner::selected_call_transfer(Opcode opcode) {
    return opcode >= Opcode::LateJal && opcode <= Opcode::LateJr;
}

machine::Register FunctionPlanner::control_register(std::string_view name) const {
    return machine::Register::physical_register(*gpr_id(name),
                                                 wide_addresses_ ? machine::i64 : machine::i32);
}

LocalProgram FunctionPlanner::select_atomic(const machine::Function& function,
                                                            const machine::Instruction& value) {
    using R = machine::Register;
    LocalProgram program;
    program.code.resize(1);
    const auto op = decode_opcode(value.opcode);
    const auto sync = [&](unsigned block) {
        program.append(block, Opcode::Sync, {}, {}).has_side_effects = true;
    };
    if (op == Opcode::AtomicSignalFence) return program;
    if (op == Opcode::AtomicThreadFence) {
        sync(0);
        return program;
    }
    if (!subtarget_.has_feature(Feature::Llsc) || value.uses.empty()) {
        diagnostics_.error(value.location, "selected MIPS CPU has no LL/SC atomic lowering");
        return program;
    }
    const auto* metadata = value.operands.empty() ? nullptr :
        std::get_if<machine::ImmediateOperand>(&value.operands.back());
    if (!metadata || metadata->value != 32) {
        diagnostics_.error(value.location,
                           "the first MIPS LL/SC lowering supports 32-bit atomic objects only");
        return program;
    }
    const auto gpr = [](unsigned id) { return R::physical_register({id}, machine::i32); };
    const auto zero = gpr(0), old = gpr(9), result = gpr(10), operand = gpr(11);
    const auto address = R::physical_register({8}, value.uses.front().mode);
    const auto f0 = R::physical_register({fpr_physical_base}, machine::i32);
    const auto bits = [&](unsigned block, R dst, R src) {
        const auto fp = [&](R r) {
            return r.kind == machine::RegisterKind::Virtual &&
                function.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Floating;
        };
        if (fp(src)) {
            program.copy(block, f0, src);
            program.append(block, Opcode::Mfc1, {dst}, {f0});
        } else if (fp(dst)) {
            program.append(block, Opcode::Mtc1, {f0}, {src});
            program.copy(block, dst, f0);
        } else program.copy(block, dst, src);
    };
    const auto access = [&](unsigned block, Opcode opcode, R data, R base) {
        const bool load = opcode == Opcode::Ll || opcode == Opcode::PointerLoadUnsigned;
        const bool sc = opcode == Opcode::Sc;
        auto& word = program.append(block, opcode,
            load || sc ? std::vector<R>{data} : std::vector<R>{},
            load ? std::vector<R>{base} : std::vector<R>{base, data});
        word.may_load = load;
        word.may_store = !load;
        word.has_side_effects = true;
    };
    program.copy(0, address, value.uses.front());
    if (op == Opcode::AtomicLoad || op == Opcode::AtomicStore) {
        const bool load = op == Opcode::AtomicLoad;
        if (!load) bits(0, old, value.uses.at(1));
        sync(0);
        access(0, load ? Opcode::PointerLoadUnsigned : Opcode::PointerStore, old, address);
        sync(0);
        if (load && !value.defs.empty()) bits(0, value.defs.front(), old);
        return program;
    }
    const bool cas = op == Opcode::AtomicCompareExchange;
    program.code.resize(cas ? 4U : 2U);
    const auto expected = gpr(12), desired = gpr(13);
    const auto ptr = R::physical_register({11}, value.uses.at(1).mode);
    if (cas) {
        program.copy(0, ptr, value.uses[1]);
        access(0, Opcode::PointerLoadUnsigned, expected, ptr);
        bits(0, desired, value.uses.at(2));
    } else bits(0, operand, value.uses[1]);
    // Loongson retries at the leading SYNC and orders the failed exit.
    const bool sync_each_attempt = subtarget_.has_feature(Feature::FixLoongson3Llsc);
    sync(sync_each_attempt ? 1 : 0);
    access(1, Opcode::Ll, old, address);
    if (cas) {
        auto& mismatch = program.transfer(1, 2, Opcode::Bne, {old, expected});
        machine::Instruction copy;
        copy.opcode = Opcode::MoveGpr;
        copy.defs = {result};
        copy.uses = {desired};
        mismatch.delay_slot = std::make_shared<const machine::Instruction>(std::move(copy));
    } else if (op == Opcode::AtomicExchange) {
        program.copy(1, result, operand);
    } else {
        Opcode operation;
        switch (op) {
        case Opcode::AtomicFetchAdd: operation = Opcode::Add; break;
        case Opcode::AtomicFetchSub: operation = Opcode::Sub; break;
        case Opcode::AtomicFetchAnd: operation = Opcode::And; break;
        case Opcode::AtomicFetchOr: operation = Opcode::Or; break;
        case Opcode::AtomicFetchXor: operation = Opcode::Xor; break;
        default:
            switch (static_cast<mir::BinaryOperation>((metadata->high >> 16U) & 0xffU)) {
            case mir::BinaryOperation::Multiply: operation = Opcode::Mul; break;
            case mir::BinaryOperation::SignedDivide: operation = Opcode::Sdiv; break;
            case mir::BinaryOperation::UnsignedDivide: operation = Opcode::Udiv; break;
            case mir::BinaryOperation::SignedRemainder: operation = Opcode::Srem; break;
            case mir::BinaryOperation::UnsignedRemainder: operation = Opcode::Urem; break;
            case mir::BinaryOperation::ShiftLeft: operation = Opcode::Shl; break;
            case mir::BinaryOperation::ShiftRightArithmetic: operation = Opcode::ShrS; break;
            case mir::BinaryOperation::ShiftRightLogical: operation = Opcode::ShrU; break;
            default:
                diagnostics_.error(value.location, "MIPS LL/SC loop cannot lower this atomic update");
                return program;
            }
        }
        if (!release6(subtarget_) && (operation == Opcode::Mul ||
            (operation >= Opcode::Sdiv && operation <= Opcode::Urem))) {
            const bool multiply = operation == Opcode::Mul;
            const bool sign = operation == Opcode::Sdiv || operation == Opcode::Srem;
            const bool hi = operation == Opcode::Srem || operation == Opcode::Urem;
            program.append(1, multiply ? Opcode::MulStart : sign ? Opcode::DivStart : Opcode::DivuStart,
                           {}, {old, operand});
            program.append(1, hi ? Opcode::MoveFromHi : Opcode::MoveFromLo, {result}, {});
        } else {
            auto& arithmetic = program.append(1, operation, {result}, {old, operand});
            arithmetic.operands = {machine::RegisterOperand{old}, machine::RegisterOperand{operand}};
        }
    }
    access(1, Opcode::Sc, result, address);
    program.transfer(1, 1, subtarget_.has_feature(Feature::FixR10000) ? Opcode::Beql : Opcode::Beq,
                     {result, zero});
    if (cas) {
        program.append(1, Opcode::ImmediateOne, {result}, {});
        program.transfer(1, 3);
        if (sync_each_attempt) sync(2);
        access(2, Opcode::PointerStore, old, ptr);
        program.copy(2, result, zero);
        sync(3);
        program.copy(3, value.defs.front(), result);
    } else {
        sync(1);
        bits(1, value.defs.front(), old);
    }
    return program;
}

PhiEdgeProgram FunctionPlanner::select_phi_edge_program(
    const machine::Function& function, const BlockTransfers& layout,
    machine::BlockId predecessor, machine::BlockId successor,
    std::optional<machine::Instruction> transfer) {
    PhiEdgeProgram program;
    const auto* found = find_block(function, successor);
    if (edge_has_phi_copies(function, predecessor, successor)) {
        diagnostics_.error(found->location, "MIPS PHI reached emission without an edge program");
        return program;
    }
    // A jump into a block of one operation of its own part runs that
    // operation in its delay slot and continues to the block's successor.
    std::optional<ForwardedOperation> forwarded;
    if (options_.delayed_branch && transfer && transfer->kind == machine::InstructionKind::Branch &&
        std::get<machine::BlockOperand>(transfer->operands.front()).target == successor &&
        plan_.framed[predecessor.value] == plan_.framed[successor.value] &&
        found->cold == find_block(function, predecessor)->cold) {
        forwarded = layout.block(successor).phi_forward;
    }
    if (transfer) {
        machine::Instruction slot;
        slot.opcode = Opcode::Nop;
        if (forwarded) {
            transfer->operands.front() = machine::BlockOperand{forwarded->target};
            slot = found->instructions[forwarded->instruction];
            program.forwarded = true;
        }
        auto selected = transfer->kind == machine::InstructionKind::Return
            ? control_word(Opcode::LateJr, {}, {control_register("ra")})
            : select_layout_jump(function, predecessor,
                                 std::get<machine::BlockOperand>(transfer->operands.front()).target);
        selected.location = transfer->location;
        selected.inline_site = transfer->inline_site;
        *transfer = std::move(selected);
        transfer->delay_slot = std::make_shared<const machine::Instruction>(std::move(slot));
        program.transfer = std::move(transfer);
    }
    return program;
}

machine::Instruction FunctionPlanner::select_layout_jump(
    const machine::Function& function, machine::BlockId from, machine::BlockId to,
    const SuccessorDelayEntry* resume) const {
    const auto destination = resume ? resume->forward.value_or(resume->successor) : to;
    const auto cross_part = function.blocks[from.value].cold != function.blocks[destination.value].cold;
    machine::SymbolOperand label;
    label.name = resume ? resume_label(function, *resume) : block_label(function, to);
    if (cross_part) label = relocated(std::move(label), MipsRelocation::Jump26);
    return control_word(cross_part ? Opcode::LateJ : Opcode::LateB, {}, {}, std::move(label));
}

FrameExit FunctionPlanner::select_frame_exit(
    std::span<const machine::Instruction> epilogue, const machine::Instruction& value) const {
    FrameExit result;
    auto& transfer = result.transfer;
    transfer = control_word(Opcode::LateJr, {}, {control_register("ra")});
    transfer.location = value.location;
    transfer.inline_site = value.inline_site;
    result.restores = epilogue;
    if (value.delay_slot && value.delay_slot->frame_effect) {
        transfer.delay_slot = value.delay_slot;
    } else if (!epilogue.empty() && epilogue.back().opcode == Opcode::FrameAdjust &&
               std::in_range<std::int16_t>(epilogue.back().frame_effect->stack_delta)) {
        result.restores = epilogue.first(epilogue.size() - 1);
        transfer.delay_slot = std::make_shared<const machine::Instruction>(epilogue.back());
    } else {
        machine::Instruction nop;
        nop.opcode = Opcode::Nop;
        transfer.delay_slot = std::make_shared<const machine::Instruction>(std::move(nop));
    }
    return result;
}

void FunctionPlanner::place_return_link_reloads(const machine::Function& function,
                                                BlockTransfers& layout) {
    using Kind = machine::InstructionKind;
    if (!options_.schedule_insns2 || !options_.delayed_branch ||
        options_.optimize_for != OptimizationGoal::Speed || release6(subtarget_) ||
        pic_ != PicModel::None || plan_.dynamic_stack || pinned_frame(function) ||
        !function.frame.program || frame_motion_barrier(function)) return;

    std::vector<bool> emitted(function.blocks.size());
    std::array<unsigned, 2> shared{};
    for (auto id : layout.emitted_blocks) {
        emitted[id.value] = true;
        const auto route = layout.block(id).return_route;
        if (route == ReturnRoute::SharedJump || route == ReturnRoute::SharedFallthrough)
            ++shared[function.blocks[id.value].cold];
    }
    const auto last_word = [&](const machine::Block& block, std::size_t end) {
        const auto& plan = layout.block(block.id);
        while (end != 0) {
            const auto index = --end;
            const auto& word = block.instructions[index];
            if (!plan.moved.contains(index) && !phi_instruction(word) &&
                !frame_schedule_silent(function, word)) return std::optional{index};
        }
        return std::optional<std::size_t>{};
    };
    const auto independent = [&](const machine::Instruction& word) {
        if (word.frame_effect && word.frame_effect->transfers.size() != 1) return false;
        return independent_of_ra_reload(function, word);
    };
    const auto available = [&](machine::BlockId id, std::size_t at) {
        const auto& plan = layout.block(id);
        return !plan.early_link_reload && (!plan.resume || plan.resume->instruction < at);
    };

    std::array<unsigned, 2> extra_words{};
    for (auto id : layout.emitted_blocks) {
        auto& plan = layout.blocks[id.value];
        const auto& block = function.blocks[id.value];
        const auto& code = block.instructions;
        FrameExit* exit = nullptr;
        if (plan.return_route == ReturnRoute::InlineFrame) {
            exit = &*plan.epilogue;
        } else if (plan.return_route == ReturnRoute::SharedFallthrough && shared[block.cold] == 1) {
            exit = &*layout.shared_epilogues[block.cold];
        }
        if (!exit || exit->restores.size() != 1 || plan.resume ||
            exit->transfer.delay_slot->opcode != Opcode::FrameAdjust) continue;
        const auto& link = exit->restores.front();
        if (link.opcode != Opcode::FrameRestore || link.defs.size() != 1 ||
            link.defs.front().id != 31 || link.frame_effect->base.id != 29 ||
            load_gap(subtarget_, link, &function) != 1) continue;

        const auto saves_cycle = [&](const machine::Instruction* first,
                                     const machine::Instruction* slot = nullptr) {
            const auto cost = [&](bool early) {
                LoadTiming timing(subtarget_, function);
                if (early) timing.issue(&link);
                timing.issue(first, true);
                if (slot) timing.issue(slot, true);
                if (!early) timing.issue(&link);
                timing.issue(&exit->transfer);
                timing.issue(exit->transfer.delay_slot.get());
                return timing.cycles() + timing.wait(register_units(subtarget_, function, code.back().uses));
            };
            return cost(true) < cost(false);
        };
        const auto body = last_word(block, code.size() - block_epilogue(block).size() - 1);
        if (body) {
            const auto& word = code[*body];
            if (available(id, *body) && independent(word) && saves_cycle(&word)) {
                plan.early_link_reload = {*body, &link};
                exit->restores = {};
            }
            continue;
        }
        if (id == function.entry || id == function.frame.prologue_block ||
            labeled_block(function, id)) continue;

        // An empty return can share its release after every incoming
        // jump has covered the link load with real work or the jump itself.
        std::vector<std::pair<machine::BlockId, std::size_t>> placements;
        bool all_edges = true;
        for (const auto pred_id : block.predecessors) {
            const auto& pred = function.blocks[pred_id.value];
            if (!pred.reachable) continue;
            const auto& in = pred.instructions;
            const auto& edge = layout.block(pred_id);
            all_edges = false;
            if (!emitted[pred_id.value] || !plan_.framed[pred_id.value] ||
                pred.cold != block.cold || in.empty() || in.back().kind != Kind::Branch ||
                pred.successors.size() != 1 || edge.returns_on_edge ||
                edge_has_phi_copies(function, pred_id, id)) break;
            const auto end = in.size() - 1;
            const auto* slot = edge.branch_slot == BranchSlot::Ordinary ? in.back().delay_slot.get() : nullptr;
            if (edge.edge_jump && !edge.edge_jump->successor_slot && available(pred_id, end) &&
                (!slot || slot->opcode == Opcode::Nop || independent(*slot))) {
                const auto* word = slot ? slot : edge.edge_jump->transfer.delay_slot.get();
                if (!saves_cycle(&edge.edge_jump->ordinary, word)) break;
                placements.emplace_back(pred_id, end);
            } else if (!edge.edge_jump && edge.fallthrough) {
                if (slot && slot->opcode != Opcode::Nop) {
                    if (!available(pred_id, end) || !independent(*slot) || !saves_cycle(slot)) break;
                    placements.emplace_back(pred_id, end);
                } else {
                    const auto at = last_word(pred, end);
                    if (!at || !available(pred_id, *at) || !independent(in[*at]) || !saves_cycle(&in[*at])) break;
                    placements.emplace_back(pred_id, *at);
                }
            } else break;
            all_edges = true;
        }
        if (!all_edges || placements.empty()) continue;
        const auto growth = placements.size() - 1;
        if (extra_words[block.cold] + growth > 8) continue;
        extra_words[block.cold] += growth;
        for (const auto& [source, index] : placements)
            layout.blocks[source.value].early_link_reload = {index, &link};
        exit->restores = {};
    }
}

void FunctionPlanner::select_transfer_templates(const machine::Function& function,
                                               BlockTransfers& layout) {
    using Kind = machine::InstructionKind;
    const auto active = plan_.frame_active;
    for (const auto id : layout.emitted_blocks) {
        plan_.frame_active = plan_.framed[id.value];
        const auto& block = function.blocks[id.value];
        if (block.instructions.empty()) continue;
        auto& plan = layout.blocks[id.value];
        const auto& exit = block.instructions.back();
        const auto next = layout_successor(function, id);
        const auto fallthrough = [&](std::string label) {
            machine::SymbolOperand target;
            target.name = std::move(label);
            plan.fallthrough = control_word(Opcode::LateFallthrough, {}, {}, std::move(target));
        };
        const auto select_phi = [&](machine::BlockId target,
                                    std::optional<machine::BlockId> destination, bool returns = false) {
            std::optional<machine::Instruction> transfer;
            if (destination || returns) {
                auto& jump = transfer.emplace();
                jump.kind = returns ? Kind::Return : Kind::Branch;
                if (destination) jump.operands.push_back(machine::BlockOperand{*destination});
                if (returns) jump.uses = {machine::Register::physical_register({31}, machine::i32)};
                jump.location = exit.location;
                jump.inline_site = exit.inline_site;
            }
            layout.phi_edges.emplace(edge_key(id, target),
                select_phi_edge_program(function, layout, id, target, std::move(transfer)));
        };
        std::optional<machine::BlockId> jump;
        if (exit.kind == Kind::Branch) {
            const auto target = std::get<machine::BlockOperand>(exit.operands.front()).target;
            const bool copies = edge_has_phi_copies(function, id, target);
            if (next != target && !copies) jump = target;
            const auto* slot = plan.branch_slot == BranchSlot::Ordinary ? exit.delay_slot.get() : nullptr;
            const bool filled = slot && slot->opcode != Opcode::Nop;
            const auto* returned = inlined_return(function, id, target, filled);
            if (returned) {
                plan.returns_on_edge = true;
                plan.return_edge_copies = copies;
                plan.edge_result = result_copy(function.blocks[target.value]);
                plan.exit_word = control_word(Opcode::LateJr, {}, {control_register("ra")});
            } else if (!copies && next == target) {
                fallthrough(block_label(function, target));
            }
            if (copies) {
                select_phi(target, !returned && next != target && !slot
                    ? std::optional{target} : std::nullopt, returned != nullptr);
            }
        } else if (exit.kind == Kind::ConditionalBranch) {
            const auto yes = std::get<machine::BlockOperand>(exit.operands[1]).target;
            const auto no = std::get<machine::BlockOperand>(exit.operands[2]).target;
            const bool yes_copies = edge_has_phi_copies(function, id, yes);
            const bool no_copies = edge_has_phi_copies(function, id, no);
            const auto& branch = plan.condition_branch ? *plan.condition_branch : exit;
            const bool encoded = branch.condition_predicate == Opcode::Machine;
            const auto select = [&](bool truth, bool likely,
                                    const SuccessorDelayEntry* resume, bool stub) {
                ConditionalTransfer selected;
                auto& word = selected.word;
                word.kind = Kind::ConditionalBranch;
                const auto test = decode_opcode(branch.condition_predicate);
                word.condition_predicate = truth ? test : invert_branch(test);
                word.uses = branch.uses;
                selected.likely = likely;
                selected.successor_slot = resume != nullptr;
                const auto other = truth ? no : yes;
                if (other == yes ? yes_copies : no_copies) selected.after_slot = other;
                auto target = truth ? yes : no;
                machine::SymbolOperand label;
                if (resume) {
                    target = resume->forward.value_or(resume->successor);
                    label.name = resume_label(function, *resume);
                } else if (stub) {
                    selected.copy_stub = yes;
                } else {
                    for (std::size_t step = 0; step < function.blocks.size(); ++step) {
                        const auto following = falls_into_successor(function, layout, target);
                        if (!following) break;
                        target = *following;
                    }
                    label.name = block_label(function, target);
                }
                if (!selected.copy_stub && block.cold != function.blocks[target.value].cold) {
                    diagnostics_.error(exit.location,
                        "internal error: MIPS conditional branch into the other part of a split function");
                }
                word.operands.emplace_back(std::move(label));
                if (encoded) {
                    word.location = branch.location;
                    word.operands.push_back(branch.operands.front());
                    word.operands.insert(word.operands.end(), branch.operands.begin() + 3,
                                         branch.operands.end());
                }
                return selected;
            };
            const bool truth = encoded ||
                (yes_copies == no_copies ? yes_copies || next != yes : !yes_copies);
            const auto* taken = plan.branch_slot == BranchSlot::Successor
                ? layout.edge(id, truth ? yes : no) : nullptr;
            plan.primary = select(truth, taken && !taken->speculative, taken,
                                  yes_copies && (encoded || no_copies));
            if (plan.phi_slot) plan.phi_branch = select(next == no, plan.inspect_likely_phi, nullptr, false);
            if (encoded ? !no_copies && (next != no || yes_copies)
                        : next != yes && next != no && !yes_copies && !no_copies)
                jump = no;
            if (next && (*next == yes || *next == no) && !yes_copies && !no_copies)
                fallthrough(block_label(function, *next));
            if (yes_copies) {
                const bool falls_through = !encoded && ((!no_copies && next == yes) ||
                    falls_through_to(function, layout, id, yes));
                select_phi(yes, falls_through ? std::nullopt : std::optional{yes});
            }
            if (no_copies && no != yes) {
                auto destination = no;
                if (yes_copies) {
                    for (std::size_t n = 0; n < function.blocks.size(); ++n) {
                        const auto following = falls_into_successor(function, layout, destination);
                        if (!following) break;
                        destination = *following;
                    }
                }
                select_phi(no, yes_copies || (next != no && !falls_through_to(function, layout, id, no))
                    ? std::optional{destination} : std::nullopt);
            }
        } else if (exit.kind == Kind::IndirectBranch) {
            for (std::size_t n = 1; n < exit.operands.size(); ++n) {
                const auto* target = std::get_if<machine::BlockOperand>(&exit.operands[n]);
                if (target && edge_has_phi_copies(function, id, target->target)) {
                    diagnostics_.error(exit.location, "computed MIPS branch has an unselected PHI edge");
                }
            }
            if (const auto* symbol = std::get_if<machine::SymbolOperand>(&exit.operands.front())) {
                plan.exit_word = control_word(Opcode::LateJ, {}, {}, *symbol);
            } else {
                const auto target = control_register(gpr_operand(function, exit.uses.front()));
                plan.exit_word = control_word(Opcode::LateJr, {}, {target});
            }
        } else if (exit.kind == Kind::Return) {
            const bool tail = std::ranges::any_of(block.instructions, &machine::Instruction::tail_transfer);
            if (!tail) {
                const bool inline_frame = (exit.delay_slot && exit.delay_slot->frame_effect) ||
                    duplicate_epilogue(function, id);
                if (inline_frame || !direct_return()) {
                    plan.epilogue = select_frame_exit(
                        plan_.pinned_frame ? std::span{function.frame.program->epilogue} : block_epilogue(block),
                        exit);
                }
                if (inline_frame) {
                    plan.return_route = ReturnRoute::InlineFrame;
                } else if (direct_return()) {
                    plan.exit_word = control_word(Opcode::LateJr, {}, {control_register("ra")});
                } else {
                    layout.shared_epilogues[block.cold] = *plan.epilogue;
                    auto label = label_prefix(function) + ".return" + (block.cold ? ".cold" : "");
                    if (last_in_layout(function, id)) {
                        plan.return_route = ReturnRoute::SharedFallthrough;
                        fallthrough(std::move(label));
                    } else {
                        plan.return_route = ReturnRoute::SharedJump;
                        machine::SymbolOperand target;
                        target.name = std::move(label);
                        plan.exit_word = control_word(Opcode::LateB, {}, {},
                                                        std::move(target));
                    }
                }
            }
        }
        if (jump) {
            EdgeJump edge;
            const auto* resume = layout.edge(id, *jump);
            edge.ordinary = select_layout_jump(function, id, *jump);
            edge.transfer = resume ? select_layout_jump(function, id, *jump, resume) : edge.ordinary;
            edge.transfer.location = exit.location;
            edge.transfer.inline_site = exit.inline_site;
            machine::Instruction slot;
            slot.opcode = Opcode::Nop;
            if (resume) {
                edge.successor_slot = true;
                const auto& donor = function.blocks[resume->successor.value]
                                        .instructions[resume->instruction];
                if (!resume->fused_compare) {
                    slot = donor;
                } else {
                    slot = layout.block(resume->successor).before_exit.front();
                }
            }
            edge.transfer.delay_slot = std::make_shared<const machine::Instruction>(std::move(slot));
            plan.edge_jump = std::move(edge);
        }
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const auto& compare = block.instructions[index];
            const auto opcode = decode_opcode(compare.opcode);
            if (opcode >= Opcode::AtomicLoad && opcode <= Opcode::AtomicSignalFence) {
                plan.programs.emplace(index, select_atomic(function, compare));
                continue;
            }
            if (compare.opcode == Opcode::Fmin || compare.opcode == Opcode::Fmax) {
                auto& program = plan.programs[index];
                program.code.resize(5);
                const auto left = compare.uses.front(), right = compare.uses.back();
                const auto dst = compare.defs.front();
                const auto condition = machine::Register::physical_register(release6(subtarget_)
                    ? release6_condition_register(subtarget_) : fcc0,
                    release6(subtarget_) ? left.mode : machine::i1);
                // The unordered test on the right still runs when the left
                // is NaN so a signaling NaN raises invalid on either input.
                program.append(0, Opcode::UnorderedCondition, {condition}, {left, left});
                program.transfer(0, 2, Opcode::BranchFloatTrue, {condition});
                const bool min = compare.opcode == Opcode::Fmin;
                program.append(0, Opcode::OrderedLessCondition, {condition},
                               {min ? right : left, min ? left : right});
                program.transfer(0, 3, Opcode::BranchFloatFalse, {condition});
                program.copy(1, dst, right);
                program.transfer(1, 4);
                program.append(2, Opcode::UnorderedCondition, {condition}, {right, right});
                program.transfer(2, 1);
                program.copy(3, dst, left);
                continue;
            }
            if (compare.opcode == Opcode::Uitofp && compare.uses.front().mode.bits == 32 &&
                assigned_gpr(function, compare.uses.front())) {
                auto& program = plan.programs[index];
                program.code.resize(3);
                const auto dst = compare.defs.front();
                const auto gpr = [](unsigned id) {
                    return machine::Register::physical_register({id}, machine::i32);
                };
                const auto t0 = gpr(8), t1 = gpr(9);
                const auto fp = [](unsigned id, machine::IntegerMode mode) {
                    return machine::Register::physical_register({fpr_physical_base + id}, mode);
                };
                const auto f0 = fp(0, machine::i32), f2 = fp(2, dst.mode), f4 = fp(4, dst.mode);
                program.copy(0, t0, compare.uses.front());
                auto& branch = program.transfer(0, 1, Opcode::Bgez, {t0});
                machine::Instruction shift;
                shift.opcode = Opcode::MemorySrl;
                shift.defs = {t1};
                shift.uses = {t0};
                shift.operands.emplace_back(machine::ImmediateOperand{1, 0, machine::i32});
                branch.delay_slot = std::make_shared<const machine::Instruction>(std::move(shift));
                program.append(0, Opcode::Andi, {t0}, {t0}).operands.emplace_back(
                    machine::ImmediateOperand{1, 0, machine::i32});
                if (dst.mode.bits == 32) program.append(0, Opcode::MemoryOr, {t0}, {t1, t0});
                else {
                    program.append(0, Opcode::Mtc1, {fp(4, machine::i32)}, {t0});
                    program.copy(0, t0, t1);
                }
                for (const auto arm : {0U, 1U}) {
                    program.append(arm, Opcode::Mtc1, {f0}, {t0});
                    program.append(arm, Opcode::CvtWord, {f2}, {f0});
                }
                program.append(0, Opcode::Fadd, {f2}, {f2, f2});
                if (dst.mode.bits > 32) {
                    program.append(0, Opcode::CvtWord, {f4}, {fp(4, machine::i32)});
                    program.append(0, Opcode::Fadd, {f2}, {f2, f4});
                }
                program.transfer(0, 2);
                program.copy(2, dst, f2);
                continue;
            }
            if (compare.opcode == Opcode::Select || compare.opcode == Opcode::Fselect) {
                auto& diamond = plan.programs[index];
                diamond.code.resize(3);
                const auto zero = machine::Register::physical_register({0}, machine::i32);
                diamond.transfer(0, 1, Opcode::Beq, {compare.uses.front(), zero});
                for (;;) {
                    const auto& value = block.instructions[index];
                    diamond.copy(0, value.defs.front(), value.uses[1]);
                    diamond.copy(1, value.defs.front(), value.uses[2]);
                    if (!options_.compare_select_fusion || compare.opcode != Opcode::Select ||
                        index + 1 == block.instructions.size()) break;
                    const auto& following = block.instructions[index + 1];
                    if (following.opcode != Opcode::Select ||
                        following.uses.front() != compare.uses.front()) break;
                    ++index;
                    ++diamond.consumed;
                }
                diamond.transfer(0, 2);
                continue;
            }
            if (compare.kind != Kind::Target || compare.uses.empty() || compare.defs.empty() ||
                !floating_predicate(decode_opcode(compare.opcode))) continue;
            ConditionMaterialization materialization;
            materialization.compare = select_float_condition(subtarget_, compare);
            const auto destination = gpr_operand(function, compare.defs.front());
            const auto result = machine::Register::physical_register(*gpr_id(destination), machine::i32);
            machine::Instruction one;
            one.opcode = Opcode::ImmediateOne;
            one.defs = {result};
            machine::Instruction zero;
            zero.opcode = Opcode::MoveGpr;
            zero.defs = {result};
            zero.uses = {machine::Register::physical_register({0}, machine::i32)};
            materialization.likely = selects_branch_likely();
            const bool truth = compare.opcode != Opcode::FcmpNe;
            auto& branch = materialization.branch.emplace();
            branch.kind = Kind::ConditionalBranch;
            branch.opcode = truth != materialization.likely
                ? Opcode::BranchFloatTrue : Opcode::BranchFloatFalse;
            branch.uses = materialization.compare.defs;
            if (materialization.likely) {
                materialization.before = std::move(one);
                branch.delay_slot =
                    std::make_shared<const machine::Instruction>(std::move(zero));
            } else {
                branch.delay_slot =
                    std::make_shared<const machine::Instruction>(std::move(one));
                materialization.after = std::move(zero);
            }
            plan.conditions.emplace(index, std::move(materialization));
        }
    }
    plan_.frame_active = active;
}

void FunctionPlanner::select_local_labels(const machine::Function& function, BlockTransfers& layout) {
    using namespace machine;
    using enum Opcode;
    const auto symbol = [](std::string name) {
        SymbolOperand operand;
        operand.name = std::move(name);
        return operand;
    };
    const auto label = [&](const SymbolOperand& name) {
        return control_word(LateLabel, {}, {}, name);
    };
    std::array<bool, 2> return_address_lost{};
    for (const auto id : layout.emitted_blocks) {
        auto& plan = layout.blocks[id.value];
        if (plan.resume) plan.resume_name = resume_label(function, *plan.resume);
        const auto& code = function.blocks[id.value].instructions;
        for (std::size_t i = 0; i < code.size(); ++i) {
            const auto& value = code[i];
            if (is_frame_entry(value) || in_frame_region(value, FrameRegion::Epilogue) ||
                plan.moved.contains(i) ||
                (plan.resume && plan.resume->instruction == i && plan.resume->elide_original &&
                 !plan.resume->fused_compare && !plan.resume->forward)) continue;
            if (value.local_program && value.kind == InstructionKind::Call) {
                auto& call = plan.calls.emplace(i, *value.local_program).first->second;
                for (auto& word : call) {
                    if (!selected_call_transfer(decode_opcode(word.opcode))) continue;
                    // Only the scheduler's donor or a pinned SP release can
                    // occupy the transfer slot. Target loads stay before it.
                    if (!word.delay_slot) {
                        word.delay_slot = value.delay_slot ? value.delay_slot :
                            std::make_shared<const machine::Instruction>(control_word(LateNop));
                    }
                    const auto cold = function.blocks[id.value].cold;
                    if (function.frame.elide_incoming_saves && !value.tail_transfer &&
                        !std::exchange(return_address_lost[cold], true)) {
                        word.frame_unwind.push_back({FrameUnwindKind::Undefined, 31});
                    }
                }
            } else if (value.opcode == Machine && machine_form(value).delay_slot &&
                       machine_form(value).control != InstructionControlEffect::None) {
                auto& words = plan.programs[i].selected;
                words.push_back(value);
                const auto label_id = std::get<ImmediateOperand>(value.operands.back()).value;
                words.push_back(control_word(static_cast<Opcode>(label_id)));
            } else if (value.local_program && value.kind == InstructionKind::Target) {
                auto& program = plan.programs[i].selected;
                std::vector<SymbolOperand> labels;
                for (const auto& word : *value.local_program) {
                    if (word.opcode == LateLabel) labels.push_back(symbol(local_label(function)));
                }
                for (auto word : *value.local_program) {
                    if (!word.operands.empty()) {
                        if (const auto* target = std::get_if<BlockOperand>(&word.operands.back()))
                            word.operands.back() = labels[target->target.value];
                    }
                    program.push_back(std::move(word));
                }
            } else if (const auto selected = plan.programs.find(i); selected != plan.programs.end()) {
                auto& program = selected->second;
                std::vector<SymbolOperand> labels(program.code.size());
                for (std::size_t at = 1; at < labels.size(); ++at)
                    labels[at] = symbol(local_label(function));
                for (std::size_t at = 0; at < program.code.size(); ++at) {
                    if (at) program.selected.push_back(label(labels[at]));
                    for (auto& word : program.code[at]) {
                        if (word.kind == InstructionKind::Branch || word.kind == InstructionKind::ConditionalBranch) {
                            const auto target = std::get<BlockOperand>(word.operands.front()).target;
                            word.operands.front() = labels[target.value];
                            if (word.kind == InstructionKind::Branch) {
                                word.kind = InstructionKind::Target;
                                word.opcode = LateB;
                            }
                        }
                        program.selected.push_back(std::move(word));
                    }
                }
                program.code.clear();
                i += program.consumed - 1;
            } else if (value.opcode == Patch && value.patch && value.patch->field_bits <= 64 &&
                       !value.defs.empty() && !value.operands.empty() &&
                       plan_.emitted_patch_cells.insert(value.patch->identity).second) {
                const auto bytes = std::max(1U, (value.patch->field_bits + 7U) / 8U);
                const auto after = symbol(local_label(function));
                const auto end = symbol(".Lcross.patch.value." + std::to_string(value.patch->identity) + ".end");
                auto& program = plan.programs[i].selected;
                auto branch = control_word(LateB, {}, {}, after);
                branch.delay_slot = std::make_shared<const machine::Instruction>(control_word(LateNop));
                program.push_back(std::move(branch));
                program.push_back(control_word(LateAlign, {}, {}, control_immediate(std::countr_zero(std::bit_ceil(bytes)))));
                constexpr std::array<Opcode, 4> data{LateData8, LateData16, LateData32, LateData64};
                const auto field = bytes == 1 ? 0U : bytes == 2 ? 1U : bytes == 4 ? 2U : 3U;
                program.push_back(control_word(data[field], {}, {}, value.operands.front()));
                program.push_back(label(end));
                program.push_back(control_word(LateAlign, {}, {}, control_immediate(2)));
                program.push_back(label(after));
            } else if (const auto entry = plan.conditions.find(i); entry != plan.conditions.end()) {
                auto done = symbol(local_label(function));
                entry->second.branch->operands.emplace_back(done);
                entry->second.label = label(done);
            }
        }
        if (plan.primary && plan.primary->copy_stub) {
            plan.primary->word.operands.front() = symbol(local_label(function));
        }
    }
}

} // namespace cross::mips::detail
