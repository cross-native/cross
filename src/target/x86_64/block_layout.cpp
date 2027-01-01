// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/block_layout.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_transform.hpp"
#include "common/control_flow.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/symbols.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

machine::Instruction layout_step(const machine::Instruction& source, Opcode opcode) {
    machine::Instruction selected;
    selected.opcode = opcode;
    selected.location = source.location;
    selected.inline_site = source.inline_site;
    selected.take_debug_place(source);
    return selected;
}

machine::Instruction layout_branch(const machine::Instruction& source, machine::Operand target,
                                   machine::TargetOpcodeId condition) {
    auto selected = layout_step(source, condition.empty() ? Opcode::LayoutJump : Opcode::LayoutBranch);
    selected.operands = {std::move(target)};
    selected.condition_predicate = condition;
    if (!condition.empty())
        selected.uses = {machine::Register::physical_register(flags_storage, machine::i64)};
    selected.has_side_effects = true;
    return selected;
}

std::unordered_set<std::uint32_t> AssemblyEmitter::aligned_loop_headers(const machine::Function& function) const {
    std::unordered_set<std::uint32_t> loop_headers;
    if (options_.loop_alignment > 1) {
        // A block a later block branches back to starts a loop in the
        // layout. It is aligned when its padding runs once per entry:
        // it is the loop's header, or nothing falls through into it.
        std::unordered_map<std::uint32_t, std::size_t> layout_position;
        for (std::size_t index = 0; index < function.layout.size();
             ++index) {
            layout_position.emplace(function.layout[index].value, index);
        }
        static const std::vector<machine::BlockId> no_edges;
        const Dominance dominance(
            blocks_by_id_.size(), function.entry.value,
            [&](std::uint32_t id) -> const std::vector<machine::BlockId>& {
                return blocks_by_id_[id] ? blocks_by_id_[id]->successors
                                         : no_edges;
            },
            [&](std::uint32_t id) -> const std::vector<machine::BlockId>& {
                return blocks_by_id_[id] ? blocks_by_id_[id]->predecessors
                                         : no_edges;
            });
        const auto entered_by_fallthrough = [&](std::size_t index) {
            if (index == 0) return false;
            const auto& previous =
                block(function, function.layout[index - 1]);
            const auto target = function.layout[index];
            return (previous.instructions.empty() ||
                    previous.instructions.back().kind !=
                        machine::InstructionKind::IndirectBranch) &&
                   std::find(previous.successors.begin(),
                             previous.successors.end(),
                             target) != previous.successors.end();
        };
        for (std::size_t index = 0; index < function.layout.size();
             ++index) {
            const auto& source =
                block(function, function.layout[index]);
            for (const auto successor : source.successors) {
                const auto found =
                    layout_position.find(successor.value);
                if (found != layout_position.end() &&
                    found->second <= index &&
                    (dominance.dominates(successor.value,
                                         source.id.value) ||
                     !entered_by_fallthrough(found->second))) {
                    loop_headers.insert(successor.value);
                }
            }
        }
    }
    return loop_headers;
}

void AssemblyEmitter::select_empty_body_trap(machine::Function& function) {
    const auto emits_code = [](const machine::Instruction& value) {
        if (value.kind != machine::InstructionKind::Target || phi_instruction(value)) return false;
        switch (decode_opcode(value.opcode)) {
        case Opcode::AtomicCompilerFence: case Opcode::IntrinsicNoop: case Opcode::LifetimeStart:
        case Opcode::LifetimeEnd: case Opcode::SimdLiteralAnchor:
        case Opcode::SimdSwapLiteralAnchor: case Opcode::PatchFieldEnd: case Opcode::FrameLabels:
        case Opcode::FrameLabel: case Opcode::LateLabel: case Opcode::LayoutAlign:
        case Opcode::LayoutLabel: case Opcode::LayoutVexEncoding: case Opcode::LayoutStub:
            return false;
        default:
            return true;
        }
    };
    if (std::ranges::any_of(function.frame.program->prologue, emits_code)) return;
    for (const auto id : function.layout)
        if (std::ranges::any_of(function.blocks[id.value].instructions, emits_code)) return;
    auto& code = function.blocks[function.layout.back().value].instructions;
    auto trap = code.empty() ? machine::Instruction{} : layout_step(code.back(), Opcode::FrameTrap);
    trap.opcode = Opcode::FrameTrap;
    trap.has_side_effects = true;
    const auto at = !code.empty() && code.back().kind != machine::InstructionKind::Target
        ? std::prev(code.end()) : code.end();
    code.insert(at, std::move(trap));
}

bool AssemblyEmitter::uses_wide_vectors(const machine::Function& function) const {
    if (!processor().has_feature(Feature::Avx)) return false;
    for (std::size_t id = 0; id < function.virtual_register_classes.size(); ++id)
        if (function.virtual_register_classes[id] == machine::VirtualRegisterClass::Vector &&
            function.virtual_registers[id].bits > 128)
            return true;
    return false;
}

bool AssemblyEmitter::needs_upper_clear(const machine::Instruction& transfer,
                       std::optional<hir::FunctionId> callee) const {
    return std::ranges::none_of(transfer.uses, [](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Physical && reg.mode.bits > 128;
    }) && !preserves_upper_vector_bits(callee, transfer.call_signature);
}

void AssemblyEmitter::select_call_transfer(const machine::Function& function, const machine::Instruction& call,
                          const std::vector<std::optional<machine::StackSlotId>>& homes,
                          std::vector<machine::Instruction>& code, bool in_frame, bool wide) {
    if (!call.fixed_arguments) {
        diagnostics_.error(call.location, "x86-64 cannot select the call transport");
        return;
    }
    if (wide && needs_upper_clear(call, call.direct_callee))
        code.push_back(layout_step(call, Opcode::LayoutVzeroupper));
    if (call.tail_transfer && in_frame)
        code.push_back(layout_step(call, Opcode::LayoutFrameExit));

    auto operand = call.operands.front();
    auto op = Opcode::CallDirect;
    if (call.direct_callee && call.must_tail && call.tail_transfer && options_.code_model == CodeModel::Large) {
        operand = register_operand(call.uses.front());
        op = Opcode::CallIndirect;
    } else if (call.direct_callee) {
        if (!call.tail_transfer && options_.code_model == CodeModel::Large) {
            const auto cell = std::ranges::find(function.stack_slots, "$large.call.target",
                                                &machine::StackSlot::name);
            if (cell == function.stack_slots.end()) {
                diagnostics_.error(call.location, "large-code-model call has no addressable target slot");
                return;
            }
            operand = machine::StackSlotOperand{cell->id, 0, machine::i64};
            op = Opcode::CallIndirect;
        } else if (externally_preemptible(hir_.function(*call.direct_callee))) {
            op = options_.use_plt ? Opcode::CallPlt : Opcode::CallGot;
        }
    } else {
        const auto target = std::get<machine::RegisterOperand>(operand).value;
        if (const auto physical = register_unit(function, target)) {
            operand = register_operand(machine::Register::physical_register(
                {static_cast<std::uint32_t>(*physical)}, machine::i64));
        } else {
            operand = machine::StackSlotOperand{*homes[target.id], 0, machine::i64};
        }
        op = Opcode::CallIndirect;
    }
    if (call.tail_transfer)
        op = op == Opcode::CallDirect ? Opcode::TailDirect : op == Opcode::CallPlt ? Opcode::TailPlt :
             op == Opcode::CallGot ? Opcode::TailGot : Opcode::TailIndirect;
    auto& transfer = code.emplace_back(layout_step(call, op));
    transfer.operands.push_back(std::move(operand));
    if (const auto* reg = std::get_if<machine::RegisterOperand>(&transfer.operands.front()))
        transfer.uses = {reg->value};
    transfer.may_load = op == Opcode::CallGot || op == Opcode::TailGot ||
        std::holds_alternative<machine::StackSlotOperand>(transfer.operands.front());
    transfer.has_side_effects = true;
}

// Whether the copies of one edge follow the branch although the block of
// the other edge comes next: this one repeats the loop, or skips work.
bool AssemblyEmitter::continues_loop(const machine::Function& function, machine::BlockId source,
                    machine::BlockId copied, machine::BlockId work,
                    std::span<const unsigned> depths) const {
    if (depths.empty() || depths[source.value] == 0 || depths[copied.value] != depths[source.value]) return false;
    if (depths[work.value] != depths[source.value]) return depths[work.value] < depths[source.value];
    const auto& successors = block(function, work).successors;
    if (std::ranges::find(successors, copied) == successors.end()) return false;
    return std::ranges::any_of(scalar_edge_copies(function, source, copied), [&](const auto& copy) {
        const auto target = copy.second->defs.front();
        return copy.second->opcode == Opcode::Phi && target.mode.bits >= 32 &&
               target.mode.bits <= 64 && !same_physical_assignment(function, copy.first, target);
    });
}

void AssemblyEmitter::select_return_transfer(const machine::Function& function, const machine::Instruction& transfer,
                            std::vector<machine::Instruction>& code, bool in_frame, bool wide) {
    if (transfer.result_slot || transfer.returned_memory_alignment ||
        std::ranges::any_of(transfer.uses, [](machine::Register reg) {
            return reg.kind != machine::RegisterKind::Physical;
        })) {
        diagnostics_.error(transfer.location, "x86-64 cannot select the automatic return transport");
        return;
    }
    if (wide && needs_upper_clear(transfer, function.source))
        code.push_back(layout_step(transfer, Opcode::LayoutVzeroupper));
    if (in_frame) code.push_back(layout_step(transfer, Opcode::LayoutFrameExit));
    auto& ret = code.emplace_back(layout_step(transfer, Opcode::LayoutReturn));
    ret.operands = transfer.operands;
    ret.uses = transfer.uses;
    if (abi_model(function.abi)->error_code)
        ret.clobbers.push_back(machine::Register::physical_register(flags_storage, machine::i64));
    ret.has_side_effects = true;
}

std::string_view AssemblyEmitter::form_mnemonic(machine::TargetOpcodeId op) {
    switch (decode_opcode(op)) {
#define SIMD_FORM(name, spelling, assembly, operands) case Opcode::name: return assembly;
#include "target/x86_64/simd_forms.def"
#undef SIMD_FORM
    default: return {};
    }
}

// PUSH imm8 sign extends to 64 bits. Keep the complete value a
// dword MOV would have written, including the cleared upper half.
// PUSH and POP leave flags intact and must not touch a red-zone slot.
unsigned AssemblyEmitter::stack_move_bytes(const machine::Function& function, const machine::Instruction& op) const {
    if ((op.opcode != Opcode::SimdMovl && op.opcode != Opcode::SimdMovq) ||
        !options_.peephole2 || !optimizing_for_size(options_) || format_ != ObjectFormat::Elf ||
        op.operands.size() != 2 || op.patch || op.may_load || op.may_store ||
        !function.frame.program || !function.frame.program->addresses ||
        function.frame.program->addresses->red_zone_storage || options_.unwind_records ||
        hir_.function(function.source).naked) return 0;
    const auto* target = std::get_if<machine::RegisterOperand>(&op.operands[1]);
    const auto* dst = target ? selected_view(function, target->value) : nullptr;
    if (!dst || dst->register_class != RegisterClass::integer || dst->storage_name == "rsp") return 0;
    if (const auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands[0])) {
        if (imm->value <= 127 || (op.opcode == Opcode::SimdMovq && imm->value >= UINT64_MAX - 127))
            return dst->encoding_number < 8 ? 3U : 4U;
        return 0;
    }
    if (op.opcode != Opcode::SimdMovq || dst->encoding_number >= 8) return 0;
    const auto* source = std::get_if<machine::RegisterOperand>(&op.operands[0]);
    const auto* src = source ? selected_view(function, source->value) : nullptr;
    return src && src->register_class == RegisterClass::integer &&
        src->encoding_number < 8 && src->storage_name != "rsp" ? 2U : 0U;
}

// The bytes that the epilogue takes before a return.
unsigned AssemblyEmitter::epilogue_bytes(const machine::Function& function) const {
    unsigned bytes = 0;
    if (!function.frame.program) return bytes;
    for (const auto& op : function.frame.program->epilogue) {
        switch (decode_opcode(op.opcode)) {
        case Opcode::FramePop:
            bytes += 1U + (canonical_storage_view(
                {op.frame_effect->transfers.front().reg.id})->encoding_number >= 8);
            break;
        case Opcode::FrameAdjust:
            bytes += std::in_range<std::int8_t>(op.frame_effect->stack_delta) ? 4U : 7U;
            break;
        case Opcode::FrameCopy:
        case Opcode::FrameRestore:
            bytes += 3;
            break;
        default:
            break;
        }
    }
    return bytes;
}

// The bytes of an instruction, estimated from its operands. Branches
// count as short ones; the assembler does the exact relaxation.
unsigned AssemblyEmitter::instruction_bytes(const machine::Function& function, const machine::Instruction& op) const {
    using K = machine::InstructionKind;
    if (op.kind == K::Call) return op.direct_callee ? 5 : 3;
    if (op.kind == K::ConditionalBranch) return 2;
    if (op.kind != K::Target || op.opcode == Opcode::IntrinsicNoop || phi_instruction(op) ||
        op.opcode == Opcode::LifetimeStart || op.opcode == Opcode::LifetimeEnd) return 0;
    if (op.opcode == Opcode::LayoutReturn) return op.operands.empty() ? 1 : 3;
    if (op.opcode == Opcode::LayoutFrameExit) return epilogue_bytes(function);
    if (const auto bytes = stack_move_bytes(function, op)) return bytes;
    const auto name = form_mnemonic(op.opcode);
    // Opcode with its mandatory prefixes and ModRM, then REX, SIB,
    // displacement and immediate.
    unsigned size = 2, address = 0, displacement = 0, bits = 32;
    bool rex = false, simd = false, indexed = false;
    const auto offset_bytes = [](std::int64_t offset, unsigned base) {
        return offset == 0 && (base & 7U) != 5 ? 0U : std::in_range<std::int8_t>(offset) ? 1U : 4U;
    };
    const auto number = [&](machine::Register reg) -> std::optional<unsigned> {
        const auto unit = register_unit(function, reg);
        const auto* view = unit ? canonical_storage_view({static_cast<std::uint32_t>(*unit)}) : nullptr;
        if (!view) return std::nullopt;
        simd |= view->register_class == RegisterClass::simd;
        const bool integer = view->register_class == RegisterClass::integer;
        rex |= view->encoding_number >= 8 || (integer && reg.mode.bits == 8 && view->encoding_number >= 4);
        return view->encoding_number;
    };
    std::optional<std::uint64_t> literal;
    std::vector<std::uint64_t> trailing;
    std::vector<machine::Register> registers;
    for (const auto& operand : op.operands) {
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
            (void)number(reg->value);
            registers.push_back(reg->value);
        } else if (const auto* value = std::get_if<machine::ImmediateOperand>(&operand)) {
            if (registers.empty() && &operand == &op.operands.front()) literal = value->value;
            else trailing.push_back(value->value);
        } else if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) {
            if (!function.frame.program || !function.frame.program->addresses) {
                address = displacement = 1;
                continue;
            }
            const auto place = local_address(*function.frame.program,
                function.stack_slots[slot->slot.value].frame_offset.value_or(0) + slot->offset);
            const auto base = number(place.base).value_or(4);
            address = (base & 7U) == 4;
            displacement = offset_bytes(place.offset, base);
        } else if (const auto* place = std::get_if<machine::FrameAddressOperand>(&operand)) {
            const auto base = number(place->base).value_or(0);
            const auto at = static_cast<std::size_t>(&operand - op.operands.data());
            indexed = at + 2 < op.operands.size() &&
                std::holds_alternative<machine::RegisterOperand>(op.operands[at + 1]) &&
                std::holds_alternative<machine::ImmediateOperand>(op.operands[at + 2]);
            address = indexed || (base & 7U) == 4;
            displacement = offset_bytes(place->offset, base);
        } else if (std::holds_alternative<machine::AbiStackOperand>(operand)) {
            address = displacement = 1;
        } else {
            const auto* symbol = std::get_if<machine::SymbolOperand>(&operand);
            address = symbol && thread_relative(*symbol) ? 2 : 0;
            displacement = 4;
        }
    }
    if (literal && (op.opcode == Opcode::ScalarLealIndexed || op.opcode == Opcode::ScalarLeaqIndexed))
        return 7U + (rex || op.opcode == Opcode::ScalarLeaqIndexed);
    if (!registers.empty() && registers.back().mode.bits) bits = registers.back().mode.bits;
    const bool raw = displacement == 0 && address == 0 && (op.may_load || op.may_store || lea_form(op.opcode) ||
        op.opcode == Opcode::ScalarIndexedPointer);
    if (raw && !registers.empty()) {
        // Base, index, scale and displacement are separate operands.
        const bool lea = !op.may_load && !op.may_store;
        indexed = trailing.size() == 2 || lea || op.opcode == Opcode::ScalarIndexedLoad ||
            op.opcode == Opcode::ScalarIndexedStore;
        const auto first = op.opcode == Opcode::ScalarPointerLoad || op.opcode == Opcode::ScalarPointerStore ||
            op.opcode == Opcode::ScalarIndexedLoad || op.opcode == Opcode::ScalarIndexedStore || lea ||
            literal || registers.size() == 1 ? 0U : 1U;
        const auto base = number(registers[first]).value_or(0);
        const std::size_t at = indexed ? 1 : 0;
        displacement = offset_bytes(at < trailing.size() ? static_cast<std::int64_t>(trailing[at]) : 0, base);
        address = indexed || (base & 7U) == 4;
        if (op.opcode == Opcode::ScalarPointerLoad || op.opcode == Opcode::ScalarIndexedLoad)
            bits = op.defs.empty() ? 32 : op.defs.front().mode.bits;
        else if (op.opcode == Opcode::ScalarPointerStore) bits = registers.size() > 1 ? registers[1].mode.bits : bits;
        else if (op.opcode == Opcode::ScalarIndexedStore) bits = registers.size() > 2 ? registers[2].mode.bits : bits;
        else if (!literal && first) bits = registers.front().mode.bits;
    } else if (!indexed && !literal && !trailing.empty()) {
        literal = trailing.front();
    }
    // A reload has just the slot as operand. Its register is a definition.
    if (op.opcode == Opcode::SpillRestore || op.opcode == Opcode::PackedReload)
        bits = op.defs.front().mode.bits;
    if (op.opcode == Opcode::SpillSave || op.opcode == Opcode::PackedSpill)
        bits = op.uses.front().mode.bits;
    for (const auto reg : op.defs) if (reg.mode.bits <= 64) (void)number(reg);
    if (simd) {
        size += name.ends_with("ps") || name.ends_with("comiss") ? 1U : 2U;
    } else {
        const bool narrow_load = (op.opcode == Opcode::ScalarPointerLoad || op.opcode == Opcode::ScalarIndexedLoad) && bits < 32;
        const bool extends = narrow_load || (name.size() > 3 && name.starts_with("mov") && (name[3] == 's' || name[3] == 'z') && name != "movslq");
        size += extends || (name.starts_with("imul") && !literal) || name.starts_with("set") || name.starts_with("cmov") ||
            name.starts_with("b");
        rex |= (name.empty() ? bits == 64 : name.ends_with('q') && !name.starts_with("movz")) ||
            (op.opcode == Opcode::ScalarIndexedPointer);
        size += !extends && (name.empty() ? bits == 16 : name.ends_with('w'));
    }
    if (literal) {
        const bool move = integer_move_form(op.opcode) || op.opcode == Opcode::PhiLiteral;
        const bool shift = name.starts_with("sh") || name.starts_with("sa") || name.starts_with("ro");
        if (shift) size += *literal != 1;
        else if (name == "movabsq") size += 7;
        else if (name.ends_with('b')) size += 1;
        else if (move) size += (name.ends_with('w') ? 2U : 4U) - (!op.may_store && !name.ends_with('q'));
        else size += std::in_range<std::int8_t>(static_cast<std::int64_t>(*literal)) ||
            (*literal >> 7U) == 0x1FFFFFF ? 1U : name.ends_with('w') ? 2U : 4U;
    }
    if ((op.opcode == Opcode::ScalarXchgl || op.opcode == Opcode::ScalarXchgq) &&
        registers.size() == 2 && !op.may_store && !op.may_load)
        return 1U + rex;
    if (op.opcode == Opcode::DividendSign) return bits == 64 ? 2 : 1;
    return size + rex + address + displacement;
}

// Orders the chains of blocks that fall into each other so that few of
// the branches between them need a rel32. TARGET names the block that
// starts at each block's address.
void AssemblyEmitter::place_chains(const machine::Function& function, const std::vector<machine::BlockId>& target,
                  std::vector<machine::BlockId>& order) const {
    struct Branch {
        machine::BlockId from, to;
        unsigned extra;
    };
    std::vector<unsigned> bytes(target.size()), chain(target.size());
    std::vector<std::vector<machine::BlockId>> chains;
    std::vector<Branch> branches;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto id = order[i];
        const auto& block = function.blocks[id.value];
        if (chains.empty() || !std::ranges::any_of(function.blocks[order[i - 1].value].successors,
                                                   [&](auto next) { return target[next.value] == id; }))
            chains.emplace_back();
        chain[id.value] = static_cast<unsigned>(chains.size() - 1);
        chains.back().push_back(id);
        for (const auto& op : block.instructions) bytes[id.value] += instruction_bytes(function, op);
        for (const auto& program : block.edge_programs)
            for (const auto& op : program.instructions) bytes[id.value] += instruction_bytes(function, op);
        if (block.instructions.empty() ||
            block.instructions.back().kind == machine::InstructionKind::IndirectBranch) continue;
        bool falls = false;
        for (const auto next : block.successors) {
            const auto to = target[next.value];
            if (i + 1 < order.size() && order[i + 1] == to) falls = true;
            else branches.push_back({id, to, block.successors.size() == 1 ? 3U : 4U});
        }
        if (!falls && !block.successors.empty()) bytes[id.value] += 2;
    }
    if (chains.size() < 3) return;
    // Internal distances never change. Price one starting address per chain.
    std::vector<std::int64_t> within(target.size()), length(chains.size()), offset(chains.size());
    for (const auto id : order) {
        auto& size = length[chain[id.value]];
        within[id.value] = size;
        size += bytes[id.value];
    }
    std::erase_if(branches, [&](const Branch& b) { return chain[b.from.value] == chain[b.to.value]; });
    const auto price = [&](const std::vector<unsigned>& layout) {
        std::int64_t position = 0;
        for (const auto part : layout) {
            offset[part] = position;
            position += length[part];
        }
        unsigned total = 0;
        for (const auto& [from, to, extra] : branches) {
            const auto target_pc = offset[chain[to.value]] + within[to.value];
            const auto end_pc = offset[chain[from.value]] + within[from.value] + bytes[from.value];
            if (!std::in_range<std::int8_t>(target_pc - end_pc)) total += extra;
        }
        return total;
    };
    std::vector<std::vector<unsigned>> links(chains.size());
    for (const auto& branch : branches) {
        const auto a = chain[branch.from.value], b = chain[branch.to.value];
        links[a].push_back(b);
        links[b].push_back(a);
    }
    std::vector<unsigned> seen(chains.size(), 0);
    std::vector<unsigned> layout(chains.size());
    std::iota(layout.begin(), layout.end(), 0U);
    auto best = price(layout);
    // A chain may contain most of the function. Flatten the layout
    // once, outside the budgeted search over chains and branches.
    const auto finish = [&] {
        order.clear();
        for (const auto part : layout)
            order.insert(order.end(), chains[part].begin(), chains[part].end());
    };
    std::size_t budget = std::size_t{1} << 22;
    const auto work = chains.size() + branches.size();
    for (bool improved = true; improved && best;) {
        improved = false;
        std::ranges::fill(seen, 0);
        for (unsigned moved = 1; moved < chains.size(); ++moved) {
            if (links[moved].empty()) continue;
            if (budget < work) return finish();
            budget -= work;
            std::vector<unsigned> rest;
            rest.reserve(layout.size());
            for (const auto part : layout) if (part != moved) rest.push_back(part);
            std::vector<unsigned> choice;
            for (const auto beside : links[moved]) {
                if (seen[beside] == moved) continue;
                seen[beside] = moved;
                const auto at = std::ranges::find(rest, beside);
                for (const std::ptrdiff_t side : {1, 0}) {
                    if (!side && beside == 0) continue;
                    if (budget < work) return finish();
                    budget -= work;
                    auto trial = rest;
                    trial.insert(trial.begin() + (at - rest.begin()) + side, moved);
                    if (const auto cost = price(trial); cost < best) {
                        best = cost;
                        choice = std::move(trial);
                    }
                }
            }
            if (choice.empty()) continue;
            layout = std::move(choice);
            improved = true;
        }
    }
    finish();
}

// An empty block still owns its PHI names and debug bindings. Put its
// label at its successor's PC, keeping the CFG and edge copies intact.
std::vector<machine::BlockId> AssemblyEmitter::compact_layout(machine::Function& function,
                                            const std::unordered_set<std::uint32_t>& aligned) const {
    using Id = machine::BlockId;
    using K = machine::InstructionKind;
    // Static partitioning must not leave an extra jump on a hot path.
    // Size placement can reorder whole chains across a section boundary.
    if (!options_.reorder_blocks || function.layout.size() < 2 ||
        ((hir_.has_sample_profile || optimizing_for_size(options_)) &&
         std::ranges::any_of(function.blocks, &machine::Block::cold)))
        return {};
    std::vector<bool> pinned(function.blocks.size());
    for (const auto& block : function.blocks)
        pinned[block.id.value] = block.cold || block.id == function.entry ||
            function.frame.begins_at(block.id) || function.frame.ends_at(block.id);
    for (const auto& label : function.labels) pinned[label.block.value] = true;
    std::vector<Id> target(function.blocks.size());
    for (const auto& block : function.blocks) {
        const auto& code = block.instructions;
        auto& to = target[block.id.value];
        to = block.id;
        if (!pinned[block.id.value] && !aligned.contains(block.id.value) && !code.empty() &&
            block.edge_programs.empty() && code.back().kind == K::Branch &&
            std::all_of(code.begin(), code.end() - 1, [](const auto& op) {
                return phi_instruction(op) || op.opcode == Opcode::IntrinsicNoop ||
                    op.opcode == Opcode::LifetimeStart || op.opcode == Opcode::LifetimeEnd;
            })) {
            const auto next = block.successors.front();
            if (!pinned[next.value] && !aligned.contains(next.value)) to = next;
        }
    }
    // Compress paths, leaving a real self jump in a cycle of empty blocks.
    std::vector<bool> seen(target.size());
    std::vector<Id> path;
    for (const auto start : function.layout) {
        Id end = start;
        path.clear();
        while (target[end.value] != end && !seen[end.value]) {
            seen[end.value] = true;
            path.push_back(end);
            end = target[end.value];
        }
        if (target[end.value] != end) {
            if (std::ranges::find(path, end) != path.end()) target[end.value] = end;
            else end = target[end.value];
        }
        for (const auto id : path) target[id.value] = end;
    }
    std::vector<std::vector<Id>> labels(target.size());
    std::vector<Id> order;
    for (const auto id : function.layout) {
        const auto dest = target[id.value];
        if (id == dest) order.push_back(id);
        else labels[dest.value].push_back(id);
    }
    if (optimizing_for_size(options_)) {
        if (function.labels.empty())
            order = native::fewest_jumps(order, [&](Id id) {
                const auto& block = function.blocks[id.value];
                std::vector<Id> next;
                if (block.instructions.empty() || block.instructions.back().kind == K::IndirectBranch) return next;
                for (const auto successor : block.successors) next.push_back(target[successor.value]);
                return next;
            });
        place_chains(function, target, order);
    }
    function.layout.clear();
    for (auto id : order) {
        const auto& group = labels[id.value];
        function.layout.insert(function.layout.end(), group.begin(), group.end());
        function.layout.push_back(id);
    }
    return target;
}

bool AssemblyEmitter::share_allocated_tails(machine::Function& function, bool wide) {
    if (!options_.crossjumping || !abi_model(function.abi)->interrupt.empty() ||
        (options_.optimize_for != OptimizationGoal::Size &&
         options_.optimize_for != OptimizationGoal::MinimumSize) ||
        !function.frame.program || function.frame.program->addresses->dynamic ||
        std::ranges::any_of(function.blocks, &machine::Block::cold)) return false;

    // Win64 requires an ADD or a frame-register LEA to release the stack.
    if (format_ == ObjectFormat::Coff &&
        std::ranges::any_of(function.frame.program->epilogue, [](const auto& op) {
            return op.opcode == Opcode::FrameCopy;
        })) return false;
    const auto bytes = epilogue_bytes(function);
    // A branch to a return tail may require the full rel32 encoding.
    constexpr unsigned jump_bytes = 5;
    auto framed = machine::framed_blocks(function);
    std::vector<machine::BlockId> exits;
    for (const auto& block : function.blocks) {
        const auto& code = block.instructions;
        if (block.reachable && framed[block.id.value] && !code.empty() &&
            code.back().kind == machine::InstructionKind::Return &&
            !std::ranges::any_of(code, &machine::Instruction::tail_transfer))
            exits.push_back(block.id);
    }
    for (const auto id : exits) {
        auto& code = function.blocks[id.value].instructions;
        auto transfer = std::move(code.back());
        code.pop_back();
        select_return_transfer(function, transfer, code, true, wide);
        code.push_back(std::move(transfer));
    }

    native::CrossjumpPolicy policy;
    policy.is_phi = phi_instruction;
    policy.eligible = [&](const auto& op) {
        using K = machine::InstructionKind;
        if (op.kind == K::Scratch || op.source_parameter || op.opcode == Opcode::LateLabel ||
            op.opcode == Opcode::RelocLabel) return false;
        return op.kind != K::ConditionalBranch || !flags_condition(op.condition_predicate).empty();
    };
    policy.condition_is_pure = [](const auto& op) { return !flags_condition(op.condition_predicate).empty(); };
    policy.instruction_cost = [&](const auto& op) {
        if (op.opcode == Opcode::LayoutFrameExit) return bytes;
        if (op.opcode == Opcode::LayoutReturn) return op.operands.empty() ? 1U : 3U;
        return instruction_bytes(function, op);
    };
    policy.jump_cost = jump_bytes;
    return native::crossjump_final_tails(function, std::move(policy), std::move(framed));
}

void AssemblyEmitter::select_block_transfer(machine::Function& function, const machine::Block& owner,
                           const machine::Instruction& transfer, std::optional<machine::BlockId> next,
                           const std::vector<std::optional<machine::StackSlotId>>& homes,
                           std::span<const unsigned> depths, const native::DispatchPaths& dispatches,
                           std::vector<machine::Instruction>& code,
                           std::vector<DeferredEdgeStub>& stubs, unsigned& next_label,
                           bool in_frame, bool wide) {
    const auto copy_edge = [&](std::optional<machine::BlockId> target) {
        if (const auto* program = edge_program(function, owner.id, target))
            code.insert(code.end(), program->instructions.begin(), program->instructions.end());
    };
    const auto jump = [&](machine::BlockId target) {
        code.push_back(layout_branch(transfer, machine::BlockOperand{target}));
    };
    const auto branch_to = [&](const machine::Operand& target, machine::TargetOpcodeId predicate) {
        // Unordered operands set both ZF and PF.
        if (predicate == Opcode::FlagsFloatNe) {
            code.push_back(layout_branch(transfer, target, Opcode::FlagsNe));
            code.push_back(layout_branch(transfer, target, Opcode::FlagsParity));
        } else if (predicate == Opcode::FlagsFloatEq) {
            const auto skip = immediate_operand(next_label++, 0, machine::i64);
            code.push_back(layout_branch(transfer, skip, Opcode::FlagsParity));
            code.push_back(layout_branch(transfer, target, Opcode::FlagsEq));
            code.emplace_back(layout_step(transfer, Opcode::LayoutLabel)).operands = {skip};
        } else {
            code.push_back(layout_branch(transfer, target, predicate));
        }
    };
    const auto branch = [&](machine::BlockId target, machine::TargetOpcodeId predicate) {
        branch_to(machine::BlockOperand{target}, predicate);
    };
    const auto fallthrough_or_jump = [&](machine::BlockId target) {
        if (target != next) jump(target);
    };
    const auto stub = [&](machine::BlockId target) {
        const auto found = std::ranges::find_if(stubs, [&](const auto& edge) {
            return edge.predecessor == owner.id && edge.successor == target;
        });
        if (found != stubs.end()) return found->block;
        const machine::BlockId id{static_cast<std::uint32_t>(function.blocks.size() + stubs.size())};
        stubs.push_back({id, owner.id, target});
        return id;
    };
    switch (transfer.kind) {
    case machine::InstructionKind::Return:
        if (code.empty() || code.back().opcode != Opcode::LayoutReturn)
            select_return_transfer(function, transfer, code, in_frame, wide);
        return;
    case machine::InstructionKind::Trap:
        code.push_back(layout_step(transfer, Opcode::FrameTrap));
        code.back().has_side_effects = true;
        return;
    case machine::InstructionKind::Branch:
        copy_edge(owner.successors.front());
        if (function.frame.ends_at(owner.id)) code.push_back(layout_step(transfer, Opcode::LayoutFrameExit));
        if (transfer.opcode == Opcode::EntryJump) jump(owner.successors.front());
        else fallthrough_or_jump(owner.successors.front());
        return;
    case machine::InstructionKind::IndirectBranch: {
        if (const auto index = native::jump_table_index(transfer)) {
            auto& table = function.jump_tables[*index];
            const auto edge_target = [&](machine::BlockId target) {
                return edge_requires_copies(function, owner.id, target) ? stub(target) : target;
            };
            for (auto& target : table.entries) target = edge_target(target);
            if (table.bounded) table.fallback = edge_target(table.fallback);
            SimdSelection(temps_, function, processor(), options_, homes, transfer, code)
                .layout_dispatch(table, static_cast<std::uint32_t>(*index));
        } else {
            auto& indirect = code.emplace_back(layout_step(transfer, Opcode::LayoutJumpIndirect));
            const auto address = machine::Register::physical_register(
                {static_cast<std::uint32_t>(*register_unit(function, transfer.uses.front()))}, machine::i64);
            indirect.operands = {register_operand(address)};
            indirect.uses = {address};
            indirect.has_side_effects = true;
        }
        return;
    }
    case machine::InstructionKind::ConditionalBranch:
        break;
    default:
        return;
    }

    const auto truth = owner.successors[0];
    const auto falsity = owner.successors[1];
    if (transfer.fixed_form) {
        auto selected = layout_step(transfer, Opcode::Builtin);
        selected.fixed_form = transfer.fixed_form;
        selected.operands = {machine::BlockOperand{edge_requires_copies(function, owner.id, truth) ? stub(truth) : truth}};
        selected.uses = transfer.uses;
        selected.has_side_effects = true;
        code.push_back(std::move(selected));
        copy_edge(falsity);
        fallthrough_or_jump(falsity);
        return;
    }
    const bool speculative_advance = transfer.condition_predicate == Opcode::FlagsBackedgeEq ||
                                     transfer.condition_predicate == Opcode::FlagsBackedgeUlt;
    copy_edge(std::nullopt);
    const auto true_pred = transfer.condition_predicate;
    const auto false_pred = inverse_flags(true_pred);
    if (speculative_advance && !edge_requires_copies(function, owner.id, truth)) {
        branch(truth, true_pred);
        copy_edge(falsity);
        fallthrough_or_jump(falsity);
        return;
    }

    const bool truth_copies = edge_requires_copies(function, owner.id, truth);
    const bool falsity_copies = edge_requires_copies(function, owner.id, falsity);
    if (truth != falsity) {
        if (!truth_copies && !falsity_copies) {
            // If neither arm falls through, a copy of a dispatch can take
            // the place of the second jump. Else let the cold path pay
            // for that jump, which static partitioning introduced.
            const bool truth_last = dispatches.ends(owner.id) ? !dispatches.copied(owner.id, falsity)
                : !hir_.has_sample_profile && block(function, truth).cold && !block(function, falsity).cold;
            if (next == truth || (next != falsity && truth_last)) {
                branch(falsity, false_pred);
                fallthrough_or_jump(truth);
            } else {
                branch(truth, true_pred);
                fallthrough_or_jump(falsity);
            }
            return;
        }
        // Keep a copy-free fallthrough unless inlining the other edge
        // avoids a round trip in a loop.
        if (!truth_copies && falsity_copies) {
            if (next == truth && !continues_loop(function, owner.id, falsity, truth, depths))
                branch(stub(falsity), false_pred);
            else {
                branch(truth, true_pred);
                copy_edge(falsity);
                fallthrough_or_jump(falsity);
            }
            return;
        }
        if (truth_copies && !falsity_copies) {
            if (next == falsity && !continues_loop(function, owner.id, truth, falsity, depths))
                branch(stub(truth), true_pred);
            else {
                branch(falsity, false_pred);
                copy_edge(truth);
                fallthrough_or_jump(truth);
            }
            return;
        }
    }
    const bool true_fallthrough = next == truth && truth != falsity;
    const auto label = immediate_operand(next_label++, 0, machine::i64);
    branch_to(label, true_fallthrough ? true_pred : false_pred);
    const auto first = true_fallthrough ? falsity : truth;
    const auto second = true_fallthrough ? truth : falsity;
    copy_edge(first);
    fallthrough_or_jump(first);
    code.emplace_back(layout_step(transfer, Opcode::LayoutLabel)).operands = {label};
    copy_edge(second);
    fallthrough_or_jump(second);
}

void AssemblyEmitter::place_edge_stubs(machine::Function& function, const std::vector<DeferredEdgeStub>& stubs) {
    for (const auto& edge : stubs) {
        auto& from = function.blocks[edge.predecessor.value];
        auto& to = function.blocks[edge.successor.value];
        auto& transfer = from.instructions.back();
        for (auto& successor : from.successors)
            if (successor == edge.successor) successor = edge.block;
        for (auto& operand : transfer.operands)
            if (auto* target = std::get_if<machine::BlockOperand>(&operand);
                target && target->target == edge.successor)
                target->target = edge.block;
        for (auto& predecessor : to.predecessors)
            if (predecessor == edge.predecessor) predecessor = edge.block;
        for (auto& phi : to.instructions) {
            if (!phi_instruction(phi)) continue;
            for (auto& operand : phi.operands)
                if (auto* predecessor = std::get_if<machine::BlockOperand>(&operand);
                    predecessor && predecessor->target == edge.predecessor)
                    predecessor->target = edge.block;
        }
        machine::Block block;
        block.id = edge.block;
        block.location = transfer.location;
        block.label = "edge.stub";
        block.predecessors = {edge.predecessor};
        block.successors = {edge.successor};
        block.cold = from.cold;
        block.reachable = from.reachable;
        const auto program = std::ranges::find(from.edge_programs, edge.successor, &machine::EdgeProgram::target);
        block.instructions.push_back(layout_step(transfer, Opcode::LayoutStub));
        block.instructions.insert(block.instructions.end(),
            std::make_move_iterator(program->instructions.begin()),
            std::make_move_iterator(program->instructions.end()));
        from.edge_programs.erase(program);
        block.instructions.push_back(layout_branch(transfer, machine::BlockOperand{edge.successor}));
        auto& end = block.instructions.emplace_back(transfer);
        end.kind = machine::InstructionKind::Branch;
        end.opcode = {};
        end.operands = {machine::BlockOperand{edge.successor}};
        end.uses.clear();
        end.clobbers.clear();
        end.condition_predicate = {};
        const auto at = block.cold ? function.layout.end() :
            std::ranges::find_if(function.layout, [&](auto id) { return function.blocks[id.value].cold; });
        function.layout.insert(at, block.id);
        function.blocks.push_back(std::move(block));
    }
    for (auto& block : function.blocks) block.edge_programs.clear();
}

bool AssemblyEmitter::edge_requires_copies(const machine::Function& function, machine::BlockId from,
                          machine::BlockId to) const {
    return edge_program(function, from, to) != nullptr;
}

} // namespace cross::x86_64
