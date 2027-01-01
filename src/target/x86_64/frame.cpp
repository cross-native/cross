// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/frame.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/shrink_wrap.hpp"
#include "backend/native/unwind_records.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/assembly_format.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/tail_calls.hpp"
#include "target/x86_64/x87_stack.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

const RegisterView* register_mode_view(machine::Register reg) {
    for (const auto& view : register_views()) {
        if (view.storage_id == reg.id && view.bit_offset == 0 &&
            view.bits == reg.mode.bits) return &view;
    }
    return nullptr;
}

std::string_view simd_save_opcode(const RegisterView& view) {
    return view.bits == 512 || view.storage_id >= 32 ? "vmovdqu64"
         : view.bits == 256 ? "vmovdqu" : "movdqu";
}

// The incoming argument area begins one word above the hardware return
// address. A negative home needs that word too so it can join stack args.
std::int64_t variadic_home_reservation(const hir::Function& entity,
                                      const AbiEntry& abi, const CallLayout& layout) {
    auto first_offset = std::int64_t{0};
    const auto note_state = [&](AbiStateId id) {
        const auto state = variadic_state_value(abi.variadic_states[id.value],
                                               layout.named_cursors, layout.variadic_stack_offset);
        if (state.base == VariadicStateBase::IncomingArguments)
            first_offset = std::min(first_offset, state.offset);
    };
    for (const auto& binding : entity.variadic_bindings) {
        note_state(binding.state);
        for (const auto& field : binding.fields) note_state(field.state);
    }
    if (abi.variadic_home_base < 0) {
        const auto& bank = *abi_bank(abi, abi.variadic_home_bank);
        const auto named = abi_cursor_count(layout.named_cursors, bank.cursor);
        if (named < bank.arguments.size())
            first_offset = std::min(first_offset, std::int64_t{abi.variadic_home_base} +
                static_cast<std::int64_t>(named) * abi.variadic_home_stride);
    }
    // Keep the entry alignment and leave a word for the relocated address
    // immediately below the reservation.
    return (-first_offset + 15) & ~std::int64_t{15};
}

} // namespace

bool has_dynamic_stack(const machine::Function& function) {
    if (const auto& program = function.frame.program; program && program->addresses)
        return program->addresses->dynamic;
    return std::any_of(
        function.blocks.begin(), function.blocks.end(),
        [](const machine::Block& block) {
            return std::any_of(
                block.instructions.begin(), block.instructions.end(),
                [](const machine::Instruction& instruction) {
                    return instruction.opcode == Opcode::StackSave ||
                           instruction.opcode == Opcode::StackAllocate ||
                           instruction.opcode == Opcode::StackRestore;
                });
        });
}

bool has_over_aligned_slot(const machine::Function& function) {
    return std::any_of(
        function.stack_slots.begin(), function.stack_slots.end(),
        [](const machine::StackSlot& slot) { return slot.alignment > 16; });
}

namespace {

// A fixed page step and touch take at most eleven bytes. Three still
// cost less than the probe loop with its two saved scratch registers.
constexpr std::uint32_t short_probe_bytes = 3 * 4096;

bool short_probe(const CompilerOptions& options, ObjectFormat format) {
    return optimizing_for_size(options) && format == ObjectFormat::Elf && !options.unwind_records;
}

} // namespace

// A frame with dynamic allocations and an over-aligned local keeps the
// incoming stack pointer in a register that no boundary or hard-register
// object uses; the prologue saves and sets it.
void MachineLowerer::select_cfa_anchor() {
    if (!has_dynamic_stack(current_) || !has_over_aligned_slot(current_))
        return;
    std::unordered_set<std::uint16_t> unavailable;
    for (const auto& slot : current_.stack_slots) {
        if (!slot.hard_register) continue;
        if (const auto* view =
                machine_register_view(*slot.hard_register)) {
            unavailable.insert(view->storage_id);
        }
    }
    const auto exclude_boundary = [&](const ManualBoundary& boundary) {
        if (boundary.register_view) {
            unavailable.insert(boundary.register_view->storage_id);
        }
        for (const auto& piece : boundary.register_pieces) {
            if (piece.register_view) {
                unavailable.insert(piece.register_view->storage_id);
            }
        }
    };
    if (const auto* plan = manual_plans_.find(current_.source)) {
        for (const auto& parameter : plan->parameters) {
            exclude_boundary(parameter.input);
            exclude_boundary(parameter.output);
        }
        exclude_boundary(plan->result.output);
    } else if (const auto* abi =
                   abi_model(hir_.function(current_.source).abi)) {
        for (const auto& bank : abi->banks) {
            for (const auto& endpoint : bank.arguments) {
                if (const auto* view = find_register_view(endpoint)) {
                    unavailable.insert(view->storage_id);
                }
            }
            for (const auto& endpoint : bank.results) {
                if (const auto* view = find_register_view(endpoint)) {
                    unavailable.insert(view->storage_id);
                }
            }
        }
    }
    // An unwind can cross a call before the caller reloads its anchor.
    // Both the argument copies and the callee must leave it available.
    const bool unwind = options_.unwind_tables || options_.asynchronous_unwind_tables;
    const auto survives_calls = [&](const RegisterView& view) {
        for (const auto& block : current_.blocks) {
            for (const auto& inst : block.instructions) {
                if (inst.kind != machine::InstructionKind::Call) continue;
                const auto range = preserved_register_range(
                    hir_, dynamic_plans_, inst.direct_callee, inst.call_signature, view);
                if (range.begin != 0 || range.end < 64 ||
                    std::ranges::any_of(inst.uses, [&](machine::Register reg) {
                        return reg.kind == machine::RegisterKind::Physical && reg.id == view.storage_id;
                    })) return false;
            }
        }
        return true;
    };
    for (const auto candidate : {"r15", "r14", "r13", "r12", "rbx", "rdi", "rsi"}) {
        const auto* view = find_register_view(candidate);
        if (!view || unavailable.contains(view->storage_id) ||
            register_reserved(subtarget_.target(), options_, *abi_model(current_.abi), candidate)) continue;
        const bool preserved = survives_calls(*view);
        if (!preserved && unwind) continue;
        current_.frame.cfa_anchor_register = machine::PhysicalRegisterId{view->storage_id};
        temps_.select(current_, subtarget_, options_);
        current_.frame.calls_clobber_cfa_anchor = !preserved;
        return;
    }
    diagnostics_.error(
        current_.location,
        unwind ? "over-aligned VLA frame has no x86-64 CFA anchor that survives its calls"
               : "over-aligned VLA frame has no available reserved x86-64 CFA anchor register");
}

void MachineLowerer::overlay_variadic_layout(const ManualAbiPlan& manual,
                             const hir::FunctionSignature& signature,
                             SignatureLayout& layout) {
    const auto pieces = [&](const ManualBoundary& boundary, hir::TypeId type) {
        const auto bits = type_bits(hir_, type);
        const auto carrier = static_cast<std::uint16_t>(boundary.is_indirect() ? 64 : bits);
        const auto indirect = static_cast<std::uint16_t>(boundary.is_indirect() ? bits : 0);
        if (boundary.is_stack()) {
            return std::vector<ValuePiece>{{
                {LocationKind::Stack, {}, manual_caller_offset(manual, boundary)},
                0, carrier, carrier, indirect}};
        }
        auto result = manual_pieces(boundary, carrier);
        if (indirect) result.front().indirect_value_bits = indirect;
        return result;
    };
    for (const auto& parameter : manual.parameters) {
        const auto index = parameter.parameter_index;
        const auto& location = signature.parameters[index].physical_location;
        if (!location || *location == "auto") continue;
        auto& argument = layout.call.arguments[index];
        if (!retains_variadic_shadows(parameter.input, argument))
            argument.shadows.clear();
        argument.pieces = pieces(parameter.input, parameter.type);
        argument.indirect = parameter.input.is_indirect();
    }
    if (signature.result_location && *signature.result_location != "auto" &&
        !layout.results.empty()) {
        auto& result = layout.results.front();
        result.pieces = pieces(manual.result.output, manual.result.type);
        result.indirect = manual.result.output.is_indirect();
        result.indirect_result_reg = manual.result.indirect_result_register;
        result.stack_size = manual.result.output.is_stack()
            ? value_size(hir_, manual.result.type) : 0;
    }
    layout.call.outgoing_area_alignment =
        std::max(layout.call.outgoing_area_alignment,
                 static_cast<std::size_t>(manual.stack.outgoing_area_alignment));
    layout.call.outgoing_area_size = std::max(layout.call.outgoing_area_size,
        static_cast<std::size_t>(manual.stack.outgoing_area_size));
}

// The outgoing argument area of CALL by its manual or dynamic ABI plan
// or by its ABI model, whose layout LAYOUT then receives; no value when
// the call has no such classification, which DIAGNOSE reports.
std::optional<MachineLowerer::CallArea> MachineLowerer::call_outgoing_area(
    const machine::Instruction& call,
    std::optional<SignatureLayout>* layout, bool diagnose) {
    const auto callee = hir::call_signature(hir_, call.direct_callee,
                                            call.call_signature);
    if (!callee) return std::nullopt;
    const auto* manual = manual_plans_.find(call.direct_callee, call.call_signature);
    if (manual && !callee->variadic) {
        if (!manual->valid) {
            if (diagnose) {
                diagnostics_.error(
                    call.location,
                    "invalid manual ABI plan reached frame lowering");
            }
            return std::nullopt;
        }
        return CallArea{
            static_cast<std::size_t>(manual->stack.outgoing_area_size),
            static_cast<std::size_t>(
                manual->stack.outgoing_area_alignment)};
    }
    if (const auto* dynamic = call.direct_callee
            ? dynamic_plans_.find(*call.direct_callee)
            : nullptr) {
        if (layout) {
            layout->emplace();
            (*layout)->call = dynamic->call;
            if (dynamic->result) (*layout)->results = {*dynamic->result};
        }
        return CallArea{dynamic->call.outgoing_area_size,
                        dynamic->call.outgoing_area_alignment};
    }
    const auto* abi = abi_model(callee->abi);
    if (!abi) {
        if (diagnose) {
            diagnostics_.error(
                call.location,
                "x86-64 could not find a managed call ABI model");
        }
        return std::nullopt;
    }
    std::vector<AbiValue> arguments;
    arguments.reserve(call.call_argument_types.size());
    for (std::size_t index = 0; index < call.call_argument_types.size();
         ++index) {
        const bool fixed = index < callee->parameters.size();
        const bool direct = !fixed ||
            callee->parameters[index].mode == ParameterMode::In;
        arguments.push_back(abi_value_for(
            hir_, call.call_argument_types[index], *abi,
            direct ? ValueTransport::Direct
                   : ValueTransport::ByReference));
    }
    std::vector<AbiValue> results;
    if (!is_void(hir_, callee->result_type)) {
        results.push_back(abi_value_for(hir_, callee->result_type, *abi));
    }
    auto classified = callee->variadic
        ? classify_variadic_signature(*abi, arguments, results,
                                      callee->parameters.size(),
                                      subtarget_.abi_features())
        : classify_signature(*abi, arguments, results,
                             subtarget_.abi_features());
    if (!classified) {
        if (diagnose) {
            diagnostics_.error(
                call.location,
                "x86-64 could not classify a managed call interface");
        }
        return std::nullopt;
    }
    auto& placement = classified.layout;
    if (manual) {
        if (!manual->valid) return std::nullopt;
        overlay_variadic_layout(*manual, *callee, placement);
    }
    const CallArea area{placement.call.outgoing_area_size,
                        placement.call.outgoing_area_alignment};
    if (layout) *layout = std::move(placement);
    return area;
}

// Whether a call's arguments need more than 16-byte stack alignment,
// which realigns the frame through RBP.
bool MachineLowerer::outgoing_area_realigned() {
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Call) continue;
            const auto area =
                call_outgoing_area(instruction, nullptr, false);
            if (area && area->alignment > 16) return true;
        }
    }
    return false;
}

void MachineLowerer::select_sibling_calls(bool dynamic_stack) {
    for (auto& block : current_.blocks) {
        auto& code = block.instructions;
        for (std::size_t index = 0; index < code.size(); ++index) {
            auto& call = code[index];
            if (call.kind != machine::InstructionKind::Call || call.tail_transfer) continue;
            const auto failure = tail_call_failure(hir_, manual_plans_, dynamic_plans_, subtarget_,
                options_, dynamic_stack, current_, code, index);
            if (!failure.empty()) {
                if (call.must_tail)
                    diagnostics_.error(call.location, "x86-64 cannot satisfy musttail: " + std::string(failure));
                continue;
            }
            std::vector<std::uint64_t> offsets;
            for (const auto& operand : std::span(call.operands).subspan(1))
                if (const auto* offset = std::get_if<machine::ImmediateOperand>(&operand))
                    offsets.push_back(offset->value);
            const auto stores = sibling_stack_stores(code, index, std::move(offsets));
            for (const auto store : *stores) {
                auto& transport = code[store];
                transport.opcode = Opcode::IncomingStore;
            }
            for (auto& operand : std::span(call.operands).subspan(1))
                if (const auto* offset = std::get_if<machine::ImmediateOperand>(&operand))
                    operand = machine::AbiStackOperand{machine::AbiStackArea::Incoming,
                                                      static_cast<std::uint32_t>(offset->value)};
            call.tail_transfer = true;
            call.defs.clear();
            call.live_across_call.clear();
            auto terminal = std::move(code.back());
            terminal.uses.clear();
            terminal.operands.clear();
            code.resize(index + 1);
            code.push_back(std::move(terminal));
            break;
        }
    }
}

// Arithmetic already names spill homes. Expose the same operands on
// accesses and ABI copies before laying out the frame. Global
// relocations and all unselected operations still require their homes.
void MachineLowerer::select_x87_stack() {
    if (!options_.register_allocation || !current_.labels.empty() ||
        hir_.function(current_.source).naked || manual_plans_.find(current_.source) ||
        std::ranges::none_of(current_.virtual_registers, [](auto m) { return m.bits == 80; })) return;
    using Op = Opcode;
    std::vector<std::optional<machine::StackSlotId>> homes(current_.virtual_registers.size());
    for (const auto& slot : current_.stack_slots)
        if (slot.spill_for && !slot.elided) homes[slot.spill_for->value] = slot.id;
    const auto extended = [](machine::Register r) { return r.mode.bits == 80; };
    unsigned anchor = 0;
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& inst : block.instructions) {
            const auto op = inst.opcode;
            const bool access = op == Op::Fload || op == Op::Fstore ||
                op == Op::FpointerLoad || op == Op::FpointerStore ||
                op == Op::FindexedLoad || op == Op::FindexedStore ||
                op == Op::AbiLoad || op == Op::AbiStore;
            if ((access && (std::ranges::any_of(inst.uses, extended) ||
                            std::ranges::any_of(inst.defs, extended))) ||
                (op == Op::AbiMemoryCopy && inst.operands.size() > 7) ||
                op == Op::AbiX87Push || op == Op::AbiX87Pop) {
                SimdSelection selection(temps_, current_, subtarget_, options_, homes, inst, code);
                if (selection.storage_access(SymbolAddress::Rip, nullptr, false, anchor, diagnostics_) ||
                    selection.residual_scalar(false, false, diagnostics_)) continue;
            }
            code.push_back(std::move(inst));
        }
        block.instructions = std::move(code);
    }
    allocate_x87_stack(current_, homes);
    // The edge programs now implement these PHIs. A virtual use
    // left on the marker would unnecessarily retain its frame slot.
    for (auto& block : current_.blocks)
        std::erase_if(block.instructions, [](const auto& op) {
            return op.opcode == Op::Fphi && op.defs.front().mode.bits == 80;
        });
    std::vector<bool> extended_homes;
    for (auto mode : current_.virtual_registers) extended_homes.push_back(mode.bits == 80);
    elide_inactive_homes(extended_homes);
}

void MachineLowerer::elide_inactive_homes(const std::vector<bool>& candidates) {
    if (candidates.empty()) return;
    std::vector<bool> used(current_.virtual_registers.size());
    const auto mark = [&](machine::Register reg) {
        if (reg.kind == machine::RegisterKind::Virtual) used[reg.id] = true;
    };
    const auto mark_slot = [&](machine::StackSlotId id) {
        if (const auto owner = current_.stack_slots[id.value].spill_for)
            used[owner->value] = true;
    };
    machine::for_each_instruction(current_, [&](const machine::Instruction& instruction) {
        for (auto reg : instruction.defs) mark(reg);
        for (auto reg : instruction.uses) mark(reg);
        for (auto reg : instruction.live_across_call) mark(reg);
        for (const auto& operand : instruction.operands) {
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) mark(reg->value);
            if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) mark_slot(slot->slot);
        }
        if (instruction.parameter_slot) mark_slot(*instruction.parameter_slot);
        if (instruction.result_slot) mark_slot(*instruction.result_slot);
        for (const auto id : instruction.required_homes) used[id.value] = true;
    });
    for (auto& slot : current_.stack_slots) {
        if (slot.spill_for && slot.spill_for->value < candidates.size() &&
            candidates[slot.spill_for->value] && !used[slot.spill_for->value]) {
            slot.frame_offset.reset();
            slot.elided = true;
        }
    }
}

// If an early sibling exit leaves a volatile register alone, a
// shrink-wrapped frame can protect it from the other calls. Do not
// move a caller's save into a region that runs on every invocation.
void MachineLowerer::protect_private_calls() {
    if (!options_.ipa_ra || !options_.shrink_wrap || !options_.shrink_wrap_separate ||
        options_.optimize_for != OptimizationGoal::Speed || current_.frame.elide_incoming_saves ||
        options_.unwind_tables || options_.asynchronous_unwind_tables ||
        options_.unwind_model != UnwindModel::None || hard_register_boundaries_) return;
    const auto* plan = dynamic_plans_.find(current_.source);
    if (!plan) return;
    bool sibling = false;
    for (const auto& block : current_.blocks) {
        for (const auto& op : block.instructions) {
            if (op.kind != machine::InstructionKind::Call) continue;
            if (!op.direct_callee || !dynamic_plans_.find(*op.direct_callee)) return;
            sibling |= op.tail_transfer;
        }
    }
    if (!sibling) return;
    const auto push = find_instruction_cost(subtarget_.target(), "pushq");
    const auto pop = find_instruction_cost(subtarget_.target(), "popq");
    const auto move = subtarget_.instruction_cost(Instruction::Movq);
    if (!push || !pop || !move.available) return;
    const auto start = machine::place_prologue(current_, machine::frame_blocks(current_, phi_instruction, true));
    if (!start) return;
    const auto frequencies = native::estimated_block_frequencies(current_, 65536);
    if (frequencies[start->value] >= frequencies[current_.entry.value]) return;
    current_.frame.prologue_block = start;
    const auto framed = machine::framed_blocks(current_);
    current_.frame.prologue_block.reset();

    // Teardown precedes the sibling transfer. Neither its inputs
    // nor its own clobbers can be protected by the frame.
    const auto& entity = hir_.function(current_.source);
    auto exclude = fixed_contract_registers(*plan, entity);
    std::array<bool, 64> clobbered{};
    const auto note = [&](machine::Register reg) {
        if (const auto unit = register_unit(current_, reg); unit && *unit < exclude.size()) exclude[*unit] = true;
    };
    for (const auto& block : current_.blocks) {
        if (framed[block.id.value] && std::ranges::any_of(block.instructions,
            [](const auto& op) { return op.tail_transfer; })) return;
        const auto check = [&](const machine::Instruction& op) {
            if (framed[block.id.value]) {
                if (op.kind == machine::InstructionKind::Call)
                    for (auto reg : op.clobbers)
                        if (reg.kind == machine::RegisterKind::Physical && reg.id < clobbered.size())
                            clobbered[reg.id] = true;
                return;
            }
            for (auto reg : op.defs) note(reg);
            for (auto reg : op.uses) note(reg);
            for (auto reg : op.clobbers) note(reg);
            for (const auto& r : op.register_reservations)
                if (r.unit.value < exclude.size()) exclude[r.unit.value] = true;
        };
        for (const auto& op : block.instructions) check(op);
        for (const auto& edge : block.edge_programs)
            for (const auto& op : edge.instructions) check(op);
    }
    std::vector<std::uint32_t> saves;
    for (const auto& name : plan->clobbers) {
        const auto* view = find_register_view(name);
        if (view && view->register_class == RegisterClass::integer && clobbered[view->storage_id] &&
            !exclude[view->storage_id] &&
            !register_reserved(subtarget_.target(), options_, *abi_model(entity.abi), view->name))
            saves.push_back(view->storage_id);
    }
    // Caller colors are still unknown. Budget the whole set against
    // one store/load pair per invocation, even if more units survive.
    const auto pair = subtarget_.instruction_cost(*push).issue + subtarget_.instruction_cost(*pop).issue;
    if (frequencies[start->value] * saves.size() * pair < frequencies[current_.entry.value] * 2 * move.issue)
        for (const auto unit : saves) add_preserved_storage(unit);
}

// A stack address has a one-byte displacement up to 127 and a four-byte one
// beyond. The storage with the most references per byte goes first where
// that shortens the code and costs at most one more stack unit.
std::uint32_t MachineLowerer::place_local_slots(const std::vector<machine::StackSlotId>& order,
                                std::uint32_t begin) {
    const auto end = machine::place_frame_slots(current_, order, begin);
    if (!options_.register_allocation || end <= 128 || has_dynamic_stack(current_)) return end;
    const auto& slots = current_.stack_slots;
    const auto storage = machine::frame_slot_alias_roots(current_, slots.size());
    const auto shapes = machine::frame_color_shapes(current_);
    std::vector<std::optional<machine::StackSlotId>> homes(current_.virtual_registers.size());
    for (const auto& slot : slots)
        if (slot.spill_for && !slot.elided) homes[slot.spill_for->value] = slot.id;
    std::vector<machine::StackSlotOperand> references;
    std::vector<std::uint64_t> counts(slots.size());
    const auto refer = [&](const machine::StackSlotOperand& slot) {
        if (!slots[slot.slot.value].frame_offset) return;
        references.push_back(slot);
        ++counts[storage[slot.slot.value]];
    };
    const auto refer_home = [&](machine::Register reg, bool saved) {
        if (reg.kind != machine::RegisterKind::Virtual || !homes[reg.id] ||
            (!saved && current_.virtual_register_assignments[reg.id])) return;
        refer({*homes[reg.id], 0});
    };
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& operand : instruction.operands)
                if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) refer(*slot);
            for (const auto reg : instruction.uses) refer_home(reg, false);
            for (const auto reg : instruction.defs) refer_home(reg, false);
            for (const auto reg : instruction.live_across_call) refer_home(reg, true);
        }
    }
    const auto displacement_bytes = [&] {
        std::size_t bytes = 0;
        for (const auto& reference : references) {
            const auto offset = std::int64_t{*slots[reference.slot.value].frame_offset} + reference.offset;
            bytes += offset == 0 ? 0 : std::in_range<std::int8_t>(offset) ? 1 : 4;
        }
        return bytes;
    };
    const auto before = displacement_bytes();
    const auto density = [&](machine::StackSlotId id) {
        const auto& slot = slots[id.value];
        const auto size = slot.frame_color ? shapes.at(*slot.frame_color).size : slot.size;
        return counts[storage[id.value]] * 4096 / std::max(1U, size);
    };
    auto dense = order;
    std::ranges::stable_sort(dense, std::ranges::greater{}, density);
    const auto reordered = machine::place_frame_slots(current_, dense, begin);
    if (reordered <= end + 16 && displacement_bytes() < before) return reordered;
    return machine::place_frame_slots(current_, order, begin);
}

// A spilled argument stays where the caller stored it, unless something
// else in the function touches the argument area. Values that share its
// home share that slot, which the callee owns. Until the frame is laid
// out, such a home counts its offset from the start of the area.
void MachineLowerer::keep_argument_homes() {
    const auto& entity = hir_.function(current_.source);
    if (!options_.register_allocation || current_.calls_returns_twice || entity.naked || entity.variadic ||
        manual_plans_.find(current_.source)) return;
    // A realigned frame has no fixed distance to that area.
    if (has_over_aligned_slot(current_) || outgoing_area_realigned() ||
        std::ranges::any_of(current_.virtual_registers, [](auto mode) { return mode.bits > 128; })) return;
    std::vector<unsigned> definitions(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) for (const auto& instruction : block.instructions) {
        for (const auto def : instruction.defs)
            if (def.kind == machine::RegisterKind::Virtual) ++definitions[def.id];
        if (instruction.opcode == Opcode::IncomingStore) return;
        // A record's bytes may be read, and only from here copied.
        const bool reads = instruction.opcode == Opcode::AbiLoad || instruction.opcode == Opcode::AbiMemoryCopy;
        for (std::size_t at = 0; at < instruction.operands.size(); ++at) {
            const auto* area = std::get_if<machine::AbiStackOperand>(&instruction.operands[at]);
            if (area && area->area == machine::AbiStackArea::Incoming && !(reads && at == 0)) return;
        }
    }
    const auto homes = spill_homes();
    std::unordered_map<std::uint32_t, std::vector<machine::StackSlot*>> sharing;
    for (auto& slot : current_.stack_slots)
        if (slot.frame_color && !slot.elided) sharing[*slot.frame_color].push_back(&slot);
    // The caller's slot holds the argument from the start. A home that
    // something else, such as an unused parameter, fills before the load
    // stays in the frame.
    std::vector<bool> filled(current_.stack_slots.size());
    const auto arrives = [&](const machine::Instruction& load) {
        if (load.opcode != Opcode::IncomingLoad || load.defs.size() != 1 || !load.uses.empty() ||
            load.operands.size() != 1) return false;
        const auto value = load.defs.front();
        const auto* from = std::get_if<machine::ImmediateOperand>(&load.operands.front());
        if (!from || value.kind != machine::RegisterKind::Virtual || definitions[value.id] != 1 ||
            machine::storage_register(current_, value.id) || !homes[value.id]) return false;
        auto& home = current_.stack_slots[homes[value.id]->value];
        if (home.elided || home.kind != machine::StackSlotKind::Spill || value.mode.bits > 64 ||
            value.mode != current_.virtual_registers[value.id]) return false;
        const auto together = home.frame_color ? sharing.at(*home.frame_color) : std::vector{&home};
        if (std::ranges::any_of(together, [&](const auto* slot) {
                return slot->kind != machine::StackSlotKind::Spill || filled[slot->id.value];
            })) return false;
        for (auto* slot : together) {
            slot->kind = machine::StackSlotKind::IncomingArgument;
            slot->frame_offset = static_cast<std::int32_t>(from->value);
        }
        home.arrives = true;
        return true;
    };
    std::erase_if(current_.blocks[current_.entry.value].instructions, [&](const machine::Instruction& instruction) {
        if (arrives(instruction)) return true;
        for (const auto def : instruction.defs)
            if (def.kind == machine::RegisterKind::Virtual && homes[def.id] &&
                !machine::storage_register(current_, def.id)) filled[homes[def.id]->value] = true;
        return false;
    });
}

void MachineLowerer::finalize_frame() {
    const bool dynamic_stack = has_dynamic_stack(current_);
    if (options_.optimize_sibling_calls) {
        (void)native::duplicate_tail_returns(current_,
            [](const auto& instruction) { return instruction.opcode == Opcode::Phi; },
            [&](auto left, auto right) { return same_storage(current_, left, right); },
            [&](const auto& code, std::size_t index) {
                return tail_call_failure(hir_, manual_plans_, dynamic_plans_, subtarget_,
                    options_, dynamic_stack, current_, code, index).empty();
            });
    }
    select_sibling_calls(dynamic_stack);
    keep_argument_homes();
    prepare_edge_programs();
    if (options_.reorder_blocks && options_.optimize_for == OptimizationGoal::Speed &&
        std::ranges::find(current_.virtual_register_classes, machine::VirtualRegisterClass::Vector) ==
            current_.virtual_register_classes.end())
        native::rotate_copy_free_latches(current_);
    std::size_t largest_outgoing = 0;
    std::size_t largest_outgoing_alignment = 16;
    bool has_call = false;
    for (const auto& block : current_.blocks) {
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const auto& instruction = block.instructions[index];
            if (instruction.kind != machine::InstructionKind::Call) continue;
            const bool tail = instruction.tail_transfer;
            has_call |= !tail;
            if (tail) continue;
            const auto area = call_outgoing_area(instruction, nullptr, true);
            if (!area) continue;
            largest_outgoing = std::max(largest_outgoing, area->size);
            largest_outgoing_alignment =
                std::max(largest_outgoing_alignment, area->alignment);
        }
    }
    current_.frame.outgoing_argument_size = static_cast<std::uint32_t>(
        largest_outgoing);
    current_.frame.outgoing_argument_alignment =
        static_cast<std::uint32_t>(largest_outgoing_alignment);
    const auto add_save_slot = [&](std::string name, unsigned bytes = 8) {
        machine::StackSlot save;
        save.id = {static_cast<std::uint32_t>(
            current_.stack_slots.size())};
        save.kind = machine::StackSlotKind::Spill;
        save.size = bytes;
        save.alignment = 8;
        save.location = current_.location;
        save.name = std::move(name);
        current_.stack_slots.push_back(std::move(save));
    };
    const auto& entry_abi = *abi_model(current_.abi);
    if (!entry_abi.interrupt.empty()) {
        bool x87 = false;
        bool simd = std::ranges::any_of(current_.callee_saved_registers, [](auto reg) {
            return canonical_storage_view(reg)->register_class == RegisterClass::simd;
        });
        for (const auto& block : current_.blocks) {
            for (const auto& op : block.instructions) {
                if (op.kind == machine::InstructionKind::Call) {
                    const auto kept = call_preserved_ranges(hir_, dynamic_plans_, op);
                    for (unsigned n = 48; n < 56; ++n) x87 |= !kept[n].contains({0, 80});
                }
                for (const auto& reg : op.defs)
                    x87 |= reg.mode.bits == 80;
            }
        }
        if (x87) add_save_slot("$interrupt.x87", 108);
        if (simd) add_save_slot("$interrupt.mxcsr");
    }
    if (has_call && options_.code_model == CodeModel::Large) {
        add_save_slot("$large.call.target");
    }
    std::unordered_set<std::uint32_t> call_live_homes;
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& reg : instruction.live_across_call) {
                call_live_homes.insert(reg.id);
            }
        }
    }
    for (auto& slot : current_.stack_slots) {
        if (slot.spill_for &&
            (current_.virtual_register_assignments
                 .at(slot.spill_for->value) ||
             current_.rematerialized_immediates
                 .at(slot.spill_for->value)) &&
            !call_live_homes.contains(slot.spill_for->value)) {
            slot.frame_offset.reset();
            slot.elided = true;
        }
    }
    elide_inactive_homes(shared_gpr_ranges_);
    select_x87_stack();
    if (has_call && !dynamic_stack) protect_private_calls();
    // Only surviving wide vector homes need a stronger stack contract.
    // An existing aligned frame already owns its anchor. A fixed frame
    // can acquire RBP here if the finished allocation and calls allow it.
    const auto wide_home = [&](const machine::StackSlot& slot) {
        return !slot.elided && slot.kind == machine::StackSlotKind::Spill &&
            (slot.size == 32 || slot.size == 64) &&
            ((slot.spill_for && current_.virtual_register_classes[slot.spill_for->value] ==
                                machine::VirtualRegisterClass::Vector) ||
             slot.name == "$edge.parallel");
    };
    if (std::ranges::any_of(current_.stack_slots, wide_home)) {
        const auto available = [&](const RegisterView& view) {
            if (hard_register_boundaries_ || manual_plans_.find(current_.source) ||
                parameter_storage_.used.contains(view.storage_id)) return false;
            const auto occupies = [&](machine::Register reg) {
                return register_unit(current_, reg) == view.storage_id;
            };
            return std::ranges::none_of(current_.blocks, [&](const auto& block) {
                return std::ranges::any_of(block.instructions, [&](const auto& op) {
                    if (op.kind == machine::InstructionKind::Call && !op.tail_transfer) {
                        const auto range = preserved_register_range(hir_, dynamic_plans_,
                            op.direct_callee, op.call_signature, view);
                        if (range.begin != 0 || range.end < view.bits) return true;
                    }
                    return std::ranges::any_of(op.uses, occupies) ||
                           std::ranges::any_of(op.defs, occupies) ||
                           std::ranges::any_of(op.clobbers, occupies);
                });
            });
        };
        bool aligned = has_over_aligned_slot(current_) || (!dynamic_stack && largest_outgoing_alignment > 16);
        if (!aligned && dynamic_stack) {
            // RBP already addresses the VLA. The realigned prologue also
            // needs an untouched register for the incoming caller's CFA.
            for (const auto name : {"r15", "r14", "r13", "r12", "rbx"}) {
                const auto& view = *find_register_view(name);
                if (!available(view)) continue;
                current_.frame.cfa_anchor_register = machine::PhysicalRegisterId{view.storage_id};
                aligned = true;
                break;
            }
        } else if (!aligned) {
            aligned = available(*find_register_view("rbp"));
        }
        if (aligned)
            for (auto& slot : current_.stack_slots)
                if (wide_home(slot)) slot.alignment = slot.size;
    }
    if (current_.frame.calls_clobber_cfa_anchor) add_save_slot("$dynamic.frame.anchor");
    const bool realigned_local_frame =
        (!entry_abi.interrupt.empty() && !entry_abi.entry_stack_residue) ||
        (!dynamic_stack && largest_outgoing_alignment > 16) ||
        std::any_of(
            current_.stack_slots.begin(), current_.stack_slots.end(),
            [](const machine::StackSlot& slot) {
                return !slot.elided && slot.alignment > 16;
            });
    std::uint32_t offset{};
    std::uint32_t static_alignment{};
    // A realigned RSP has no constant relation to the caller's CFA, and
    // Win64 unwind codes address saves at or above the frame register's
    // base. Use fixed-CFA move slots for frames that need this anchor.
    // Pushed slots are assigned after final stack alignment is known.
    const auto place_frame = [&](bool fixed_cfa_saves, bool push_gprs) {
        std::uint32_t pushed = 0;
        offset = current_.frame.outgoing_argument_size;
        static_alignment = 16;
        // Win64 codes reach 240 bytes below the frame register; the
        // vector homes go first so that alignment adds no padding.
        std::uint32_t fixed_cfa_distance = 0;
        for (const bool vector_home : {true, false}) {
            for (auto& slot : current_.stack_slots) {
                if (!fixed_cfa_saves ||
                    !slot.name.starts_with("$callee.save.") ||
                    (slot.alignment == 16) != vector_home) {
                    continue;
                }
                static_alignment =
                    std::max(static_alignment, slot.alignment);
                fixed_cfa_distance = align_up(
                    fixed_cfa_distance + slot.size, slot.alignment);
                slot.frame_offset =
                    -static_cast<std::int32_t>(fixed_cfa_distance);
            }
        }
        // Save homes remain a prefix; only ordinary homes fill holes.
        for (auto& slot : current_.stack_slots) {
            if (slot.elided || fixed_cfa_saves ||
                !slot.name.starts_with("$callee.save.")) continue;
            if (push_gprs && slot.size == 8 && slot.alignment == 8 &&
                canonical_storage_view({slot.saved_register->id})->register_class ==
                    RegisterClass::integer) {
                slot.frame_offset.reset();
                pushed += slot.size;
                continue;
            }
            static_alignment = std::max(static_alignment, slot.alignment);
            offset = align_up(offset, slot.alignment);
            slot.frame_offset = static_cast<std::int32_t>(offset);
            offset += slot.size;
        }
        std::vector<machine::StackSlotId> order;
        for (const auto& slot : current_.stack_slots) {
            if (slot.elided || slot.kind == machine::StackSlotKind::IncomingArgument ||
                slot.name.starts_with("$callee.save.")) continue;
            static_alignment = std::max(static_alignment, slot.alignment);
            order.push_back(slot.id);
        }
        offset = place_local_slots(order, offset);
        current_.frame.stack_alignment = dynamic_stack
            ? static_alignment
            : std::max(static_alignment,
                       current_.frame.outgoing_argument_alignment);
        current_.frame.local_size = offset;
        return pushed;
    };
    auto pushed = place_frame(realigned_local_frame,
                               !realigned_local_frame && !dynamic_stack);
    // Only the probe loop needs move slots. Direct page steps
    // start below the pushed registers and have ordinary CFA rules.
    const auto push_limit = short_probe(options_, subtarget_.object_format())
        ? short_probe_bytes - 8U : max_unprobed_frame_storage;
    if (pushed != 0 && offset + pushed > push_limit)
        pushed = place_frame(false, false);
    const bool coff =
        subtarget_.object_format() == ObjectFormat::Coff;
    current_.frame.has_frame_pointer =
        dynamic_stack || realigned_local_frame || current_.frame.stack_alignment > 16 ||
        !options_.omit_frame_pointer ||
        (coff && (current_.frame.local_size >= 4096 ||
                  ((options_.unwind_tables || options_.asynchronous_unwind_tables) &&
                   current_.frame.local_size > 4088)));
    if (coff && current_.frame.has_frame_pointer &&
        !realigned_local_frame && pushed == 0 && !current_.callee_saved_registers.empty() &&
        (options_.unwind_tables || options_.asynchronous_unwind_tables)) {
        place_frame(true, false);
    }
}

void AssemblyEmitter::prepare_frames() {
    for (auto& function : module_.functions) {
        active_ = function.target_override;
        const auto& entity = hir_.function(function.source);
        if (entity.naked) {
            machine::FrameProgram program;
            const auto sp = machine::Register::physical_register({find_register_view("rsp")->storage_id}, machine::i64);
            program.stack_pointer = sp;
            program.addresses = machine::FrameAddresses{{sp, 0}, {sp, 0}, 0, function.frame.local_size + 8, false, {}};
            function.frame.local_size = 0;
            function.frame.program = std::move(program);
            function.frame.finalized = true;
            prepare_frame_body(function);
            continue;
        }
        prepare_frame(function);
        // A pushed save gets its offset only when the pushes are ordered.
        function.frame.finalized = true;
        if (!function.frame.program) continue;
        if (options_.combine_addresses && options_.fold_frame_offsets)
            native::fold_frame_offsets(function, Opcode::StackAddress, Opcode::AddImm, Opcode::SubImm,
                phi_instruction,
                [&](const machine::StackSlot& slot, std::int32_t old, std::int32_t offset) {
                    const auto& layout = *function.frame.program->addresses;
                    const auto before = std::int64_t{*slot.frame_offset} + old;
                    const auto after = std::int64_t{*slot.frame_offset} + offset;
                    // Crossing the red zone boundary changes how the slot is addressed.
                    const auto red = [&](std::int64_t n) { return n >= 0 && n < layout.red_zone_storage; };
                    return std::in_range<std::int32_t>(after) && red(before) == red(after) &&
                        std::in_range<std::int32_t>(after + layout.local.offset);
                });
        const bool shrink_wrap_candidate =
            !unwind_enabled() && options_.unwind_model == UnwindModel::None &&
            !function.frame.program->target_stack_effects &&
            !function.frame.program->addresses->dynamic &&
            function.frame.program->addresses->red_zone_storage == 0 &&
            !entity.variadic && !manual_plans_.find(function.source) &&
            !has_hard_registers(function);
        if (shrink_wrap_candidate && can_shrink_wrap(function, entity)) {
            auto needs = frame_uses(function);
            function.frame.prologue_block = machine::place_prologue(function, needs);
            if (options_.shrink_wrap_separate) {
                native::ComponentRules rules;
                rules.is_phi = phi_instruction;
                rules.is_tail = [](const auto& value) { return value.tail_transfer; };
                rules.separable = [](machine::PhysicalRegisterId) { return true; };
                rules.covers = [](machine::PhysicalRegisterId id) {
                    return std::vector{machine::FrameRegisterView{
                        machine::Register::physical_register(id, {1})}};
                };
                const bool size = options_.optimize_for == OptimizationGoal::Size ||
                                  options_.optimize_for == OptimizationGoal::MinimumSize;
                (void)native::wrap_frame_regions(function, std::move(needs), size, rules);
            }
        }
        prepare_frame_body(function);
    }
}

machine::Instruction AssemblyEmitter::frame_adjustment(machine::Register sp, std::int32_t delta,
                                               SourceLocation location) {
    machine::FrameEffect effect;
    effect.operation = machine::FrameOperation::AdjustStack;
    effect.base = sp;
    effect.stack_delta = delta;
    auto inst = machine::frame_instruction(Opcode::FrameAdjust, std::move(effect), location);
    inst.clobbers = {machine::Register::physical_register(flags_storage, machine::i64)};
    return inst;
}

machine::Instruction AssemblyEmitter::frame_copy(machine::Register source, machine::Register target,
                                        SourceLocation location) {
    machine::FrameEffect effect;
    effect.operation = machine::FrameOperation::CopyBase;
    effect.base = source;
    effect.destination = target;
    return machine::frame_instruction(Opcode::FrameCopy, std::move(effect), location);
}

machine::Instruction AssemblyEmitter::frame_transfer(const machine::StackSlot& slot,
                                            machine::Register base, std::int32_t offset,
                                            bool push_pop, bool load, SourceLocation location) {
    machine::FrameEffect effect;
    effect.operation = load ? machine::FrameOperation::Restore : machine::FrameOperation::Save;
    effect.base = base;
    effect.transfers.push_back({*slot.saved_register, offset, slot.id});
    if (push_pop) {
        effect.stack_delta = load ? 8 : -8;
        effect.update = load ? machine::FrameUpdate::AfterMemory : machine::FrameUpdate::BeforeMemory;
    }
    const auto opcode = push_pop ? (load ? Opcode::FramePop : Opcode::FramePush)
                                 : (load ? Opcode::FrameRestore : Opcode::FrameSave);
    return machine::frame_instruction(opcode, std::move(effect), location);
}

machine::Instruction AssemblyEmitter::frame_form(Opcode opcode, SourceLocation location,
                                        std::initializer_list<machine::Operand> operands,
                                        std::optional<machine::Register> destination,
                                        bool reads_memory, bool writes_memory,
                                        bool changes_flags, bool destructive) {
    machine::Instruction inst;
    inst.opcode = opcode;
    inst.location = location;
    inst.operands = operands;
    inst.has_side_effects = true;
    inst.may_load = reads_memory;
    inst.may_store = writes_memory;
    if (destination) inst.defs = {*destination};
    if (changes_flags)
        inst.clobbers = {machine::Register::physical_register(flags_storage, machine::i64)};
    for (std::size_t index = 0; index < inst.operands.size(); ++index) {
        const auto& operand = inst.operands[index];
        if (const auto* address = std::get_if<machine::FrameAddressOperand>(&operand)) {
            inst.uses.push_back(address->base);
        } else if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                   reg && (!destination || destructive || index + 1 != inst.operands.size())) {
            inst.uses.push_back(reg->value);
        }
    }
    return inst;
}

machine::Operand AssemblyEmitter::frame_number(std::int64_t value) {
    return immediate_operand(static_cast<std::uint64_t>(value), 0, machine::i64, true);
}

machine::Instruction AssemblyEmitter::frame_align(machine::Register reg, std::uint32_t alignment,
                                         SourceLocation location) {
    return frame_form(Opcode::SimdAndq, location,
                      {frame_number(-static_cast<std::int64_t>(alignment)), register_operand(reg)},
                      reg, false, false, true, true);
}

machine::Instruction AssemblyEmitter::frame_label(Opcode opcode, FrameLabel label,
                                         SourceLocation location) {
    return frame_form(opcode, location, {frame_number(static_cast<unsigned>(label))});
}

machine::Instruction AssemblyEmitter::frame_jump(Opcode condition, FrameLabel label,
                                        SourceLocation location) {
    auto inst = frame_label(Opcode::FrameJump, label, location);
    inst.condition_predicate = condition;
    if (condition != Opcode::None)
        inst.uses = {machine::Register::physical_register(flags_storage, machine::i64)};
    return inst;
}

// Return the instruction at which RSP reaches the last page.
std::size_t AssemblyEmitter::append_frame_probe(std::vector<machine::Instruction>& code,
                                      FrameLabel probe, machine::Register next,
                                      machine::Register goal, SourceLocation location,
                                      bool reserve_labels) {
    const auto final = static_cast<FrameLabel>(static_cast<unsigned>(probe) + 1U);
    const auto sp = fixed_gpr("rsp", machine::i64);
    if (reserve_labels)
        code.push_back(frame_label(Opcode::FrameLabels, probe, location));
    code.push_back(frame_label(Opcode::FrameLabel, probe, location));
    code.push_back(frame_form(Opcode::FrameLea, location,
        {machine::FrameAddressOperand{sp, -4096}, register_operand(next)}, next));
    code.push_back(frame_form(Opcode::SimdCmpq, location,
        {register_operand(goal), register_operand(next)}, {}, false, false, true));
    code.push_back(frame_jump(Opcode::CmpUle, final, location));
    code.push_back(frame_form(Opcode::SimdMovq, location,
        {register_operand(next), register_operand(sp)}, sp));
    const auto touch = frame_form(Opcode::SimdTestb, location,
        {frame_number(0), machine::FrameAddressOperand{sp, 0}}, {}, true, false, true);
    code.push_back(touch);
    code.push_back(frame_jump(Opcode::None, probe, location));
    code.push_back(frame_label(Opcode::FrameLabel, final, location));
    const auto done = code.size();
    code.push_back(frame_form(Opcode::SimdMovq, location,
        {register_operand(goal), register_operand(sp)}, sp));
    code.push_back(touch);
    return done;
}

machine::FrameAddressOperand AssemblyEmitter::local_address(const machine::FrameProgram& program,
                                                   std::int32_t offset) {
    const auto& layout = *program.addresses;
    auto address = layout.local;
    if (layout.red_zone_storage != 0 &&
        (offset < 0 || static_cast<std::uint32_t>(offset) >= layout.red_zone_storage))
        address.offset = 0;
    address.offset += offset;
    return address;
}

std::int64_t AssemblyEmitter::variadic_home_reservation(const hir::Function& entity) const {
    if (entity.variadic_bindings.empty()) return 0;
    const auto layout = stable_function_layout(hir_, entity, processor());
    return x86_64::variadic_home_reservation(entity, *abi_model(entity.abi), layout->call);
}

void AssemblyEmitter::prepare_frame(machine::Function& function) {
    temps_.select(function, processor(), options_);
    using namespace machine;
    using enum FrameUnwindKind;
    const auto& frame = function.frame;
    const auto& entity = hir_.function(function.source);
    const auto sp = fixed_gpr("rsp", i64);
    const auto fp = fixed_gpr("rbp", i64);
    const auto r10 = temps_(fixed_gpr("r10", i64));
    const auto r11 = temps_(fixed_gpr("r11", i64));
    const bool dynamic = has_dynamic_stack(function);
    const auto& abi = *abi_model(function.abi);
    const bool hardware = abi.interrupt_return == InterruptReturn::Iretq;
    const auto return_bytes = abi.return_address_bytes;
    const auto residue = abi.entry_stack_residue.value_or((16U - return_bytes) % 16U);
    const bool realigned = frame.stack_alignment > 16 || (hardware && !abi.entry_stack_residue);
    const bool anchored = realigned && dynamic;
    const bool fp_save = frame.has_frame_pointer && !abi.no_caller &&
        (!frame.elide_incoming_saves || dynamic || realigned);
    const auto anchor = anchored && frame.cfa_anchor_register
        ? Register::physical_register(*frame.cfa_anchor_register, i64) : fp;
    const auto prefix = fixed_cfa_save_size(function);
    const auto home_space = variadic_home_reservation(entity);
    const bool biased_saves = realigned || prefix != 0;
    const bool seh = format_ == ObjectFormat::Coff && unwind_enabled() && !options_.unwind_records;
    const bool cfi = describe_frame_with_cfi() || options_.unwind_records;
    if (home_space != 0 && seh) {
        diagnostics_.error(entity.location,
            "Win64 unwind cannot describe a return address relocated for a callee variadic home");
        return;
    }
    if (home_space != 0 &&
        home_space + frame.local_size + prefix + frame.stack_alignment +
            8 * (static_cast<std::int64_t>(function.callee_saved_registers.size()) + 3) > INT32_MAX) {
        diagnostics_.error(entity.location, "callee variadic home exceeds the x86-64 frame displacement");
        return;
    }
    const auto home = static_cast<std::int32_t>(home_space);
    if (anchored && options_.unwind_records) {
        diagnostics_.error(function.location, "unwind records cannot describe the anchored CFA of a realigned VLA frame");
        return;
    }
    if (anchored && !frame.cfa_anchor_register) {
        diagnostics_.error(function.location,
            "over-aligned VLA frame has no selected x86-64 CFA anchor register");
        return;
    }
    if (frame.stack_alignment > (std::uint32_t{1} << 31U)) {
        diagnostics_.error(function.location,
            "x86-64 stack alignment exceeds the encodable frame realignment mask");
        return;
    }
    if (seh && prefix > 240) {
        diagnostics_.error(function.location,
            "Win64 unwind cannot describe a frame-register offset greater than 240 bytes");
        return;
    }

    std::vector<StackSlotId> pushed_saves, move_saves;
    for (const auto reg : function.callee_saved_registers) {
        const auto slot = std::ranges::find_if(function.stack_slots, [&](const StackSlot& item) {
            return item.saved_register && item.saved_register->id == reg.value;
        });
        if (slot == function.stack_slots.end()) {
            diagnostics_.error(function.location, "x86-64 frame register has no typed save slot");
            continue;
        }
        (slot->frame_offset ? move_saves : pushed_saves).push_back(slot->id);
    }
    if (options_.unwind_records && options_.unwind_records->stride) {
        const native::SaveOrder order(*options_.unwind_records, unwind_register, true);
        std::stable_sort(pushed_saves.begin(), pushed_saves.end(), [&](auto a, auto b) {
            return order.rank(frame_dwarf_reg(*function.stack_slots[a.value].saved_register)) <
                   order.rank(frame_dwarf_reg(*function.stack_slots[b.value].saved_register));
        });
    }
    const auto add_save = [&](Register reg, std::int32_t offset, std::string name) {
        StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = StackSlotKind::CalleeSave;
        slot.saved_register = reg;
        slot.size = slot.alignment = 8;
        slot.frame_offset = offset;
        slot.location = function.location;
        slot.name = std::move(name);
        const auto id = slot.id;
        function.stack_slots.push_back(std::move(slot));
        return id;
    };

    // Fill a word of call alignment padding with a push and pop.
    // Choose an unused preserved register, so even sibling calls
    // can restore it without overwriting an argument or result.
    if (!hardware && optimizing_for_size(options_) && options_.peephole2 &&
        format_ == ObjectFormat::Elf && !options_.unwind_records &&
        !dynamic && !realigned && !prefix && !home && !frame.elide_incoming_saves &&
        !frame.local_size && (pushed_saves.size() + fp_save) % 2 == 0 && has_calls(function)) {
        for (const auto name : {"rbx", "rbp", "r12", "r13", "r14", "r15"}) {
            const auto reg = fixed_gpr(name, i64);
            if ((fp_save && reg == fp) ||
                std::ranges::any_of(function.stack_slots, [&](const auto& slot) {
                    return slot.saved_register && slot.saved_register->id == reg.id;
                }) || boundary_may_clobber(hir_, dynamic_plans_, function.source,
                                           *canonical_storage_view({reg.id})) ||
                register_reserved(processor().target(), options_, *abi_model(function.abi), name))
                continue;
            pushed_saves.push_back(add_save(reg, 0, "call alignment"));
            break;
        }
    }
    const auto pushed = static_cast<std::uint32_t>(pushed_saves.size() * 8U);
    const auto fp_bytes = fp_save ? 8U : 0U;
    const auto anchor_bytes = anchored && !abi.no_caller ? 8U : 0U;
    const bool call = has_calls(function);
    const auto storage = frame.local_size;
    const auto fixed = pushed + fp_bytes;
    const auto bias = (16U - residue) % 16U;
    const auto span = storage != 0 || call ? align_up(storage + fixed + bias, 16U) - bias - fixed : 0U;
    const bool red_zone = !hardware && use_red_zone(function, entity, span);
    const auto local = red_zone ? 0U : realigned ? storage : span;
    // RBP addresses the locals of a dynamic frame, so RSP alone can take
    // the alignment that outgoing arguments need.
    const auto call_alignment = dynamic && frame.outgoing_argument_alignment > std::max(16U, frame.stack_alignment)
        ? frame.outgoing_argument_alignment : 0U;
    const bool probe = !hardware &&
        static_cast<std::uint64_t>(local) + prefix + call_alignment +
            (realigned ? frame.stack_alignment - 1U : 0U) >= 4096U;

    FrameProgram program;
    program.stack_pointer = sp;
    const auto home_bytes = static_cast<std::uint32_t>(home);
    program.stack_size = local + fixed + prefix + home_bytes +
        2 * anchor_bytes + (realigned ? frame.stack_alignment - 8U : 0U);
    program.entry_alignment = 16;
    program.entry_stack_residue = residue;
    program.body_alignment = realigned ? frame.stack_alignment
        : program.stack_size % 16U == residue ? 16U : 8U;
    program.target_stack_effects = hardware || realigned || call_alignment || probe || home != 0 ||
        (fp_save && frame.elide_incoming_saves);
    program.addresses = FrameAddresses{
        {dynamic ? fp : sp, dynamic && !anchored ? -static_cast<std::int32_t>(local + prefix) :
            red_zone ? -static_cast<std::int32_t>(span) : 0},
        {anchored ? anchor : frame.has_frame_pointer ? fp : sp,
            home + (frame.has_frame_pointer ? static_cast<std::int32_t>(fp_bytes + anchor_bytes)
                                                 : static_cast<std::int32_t>(local + pushed))},
        red_zone ? storage : 0U,
        program.stack_size + (red_zone ? span : 0U) + return_bytes,
        dynamic,
        prefix != 0 ? std::optional(anchor) : std::nullopt,
    };

    auto unwind = frame_cfi(function);
    auto cfi_state = unwind.entry();
    auto* code = &program.prologue;
    const auto place = [&](machine::Instruction inst, bool describe = true) -> machine::Instruction& {
        if (cfi && describe && inst.frame_effect) {
            auto after = unwind.after(cfi_state, *inst.frame_effect);
            inst.frame_unwind = unwind.changes(cfi_state, after);
            cfi_state = std::move(after);
        }
        code->push_back(std::move(inst));
        return code->back();
    };
    const auto record_cfa = [&](machine::Instruction& inst, Register base, std::int64_t offset) {
        if (!cfi) return;
        auto after = cfi_state;
        after.cfa_register = frame_dwarf_reg(base);
        after.cfa_offset = offset;
        for (const auto& record : unwind.changes(cfi_state, after))
            inst.frame_unwind.push_back(record);
        cfi_state = std::move(after);
    };
    const auto seh_record = [&](FrameUnwindRecord record) {
        if (!seh) return;
        auto& records = code->empty() ? program.entry_unwind : code->back().frame_unwind;
        records.push_back(record);
    };
    const auto adjust = [&](std::int32_t delta) {
        if (delta == 0) return;
        place(frame_adjustment(sp, delta, function.location));
    };
    const auto transfer = [&](const StackSlot& slot, Register base,
                              std::int32_t offset, bool push_pop, bool load, bool describe = true) {
        place(frame_transfer(slot, base, offset, push_pop, load, function.location), describe);
    };
    // Memory push/pop leaves every argument and result register intact.
    // POP addresses its memory operand after incrementing RSP.
    const auto move_return_address = [&](bool restore) {
        FrameEffect effect;
        effect.operation = FrameOperation::AdjustStack;
        effect.base = sp;
        effect.stack_delta = restore ? 8 : -8;
        auto move = frame_form(restore ? Opcode::FramePopMemory : Opcode::FramePushMemory,
            function.location, {FrameAddressOperand{sp, home - 8}}, sp, true, true);
        move.uses = {sp};
        auto& inst = place(std::move(move));
        if (cfi) {
            auto after = unwind.after(cfi_state, effect);
            native::FrameCfi::apply(after, restore ? FrameUnwindRecord{Restore, 16}
                                                  : FrameUnwindRecord{Offset, 16, -home - 8});
            inst.frame_unwind = unwind.changes(cfi_state, after);
            cfi_state = std::move(after);
        }
    };
    if (hardware) place(frame_form(Opcode::FrameCld, function.location, {}, {}, false, false, true));
    if (home != 0) {
        if (home < 4096) {
            adjust(8 - home);
        } else {
            const auto first = add_save(r10, -8, "$frame.home.r10");
            const auto second = add_save(r11, -16, "$frame.home.r11");
            transfer(function.stack_slots[first.value], sp, 0, true, false);
            transfer(function.stack_slots[second.value], sp, 0, true, false);
            auto& goal = place(frame_form(Opcode::FrameLea, function.location,
                {FrameAddressOperand{sp, 24 - home}, register_operand(r11)}, r11));
            record_cfa(goal, r11, home);
            const auto done = append_frame_probe(*code, FrameLabel::HomeProbe, r10, r11,
                                                 function.location);
            cfi_state.stack_offset = home_bytes;
            record_cfa((*code)[done], sp, home);
            transfer(function.stack_slots[second.value], sp, home - 24, false, true);
            transfer(function.stack_slots[first.value], sp, home - 16, false, true);
        }
        move_return_address(false);
    }

    std::optional<StackSlotId> fp_slot;
    std::optional<StackSlotId> anchor_slot;
    if (fp_save) {
        // A realignment separates this incoming save from the local RSP
        // origin. Record its fixed displacement from the entry RSP.
        const auto offset = realigned ? -8 : static_cast<std::int32_t>(program.stack_size) - home - 8;
        fp_slot = add_save(fp, offset, "$frame.rbp");
        transfer(function.stack_slots[fp_slot->value], sp, 0, true, false);
        seh_record({SehPush, 6});
    }
    if (frame.has_frame_pointer) {
        place(frame_copy(sp, fp, function.location));
        if (!biased_saves && pushed == 0) seh_record({SehFrame, 6});
    }
    if (anchor_bytes) {
        anchor_slot = add_save(anchor, -16, "$frame.cfa.anchor");
        transfer(function.stack_slots[anchor_slot->value], sp, 0, true, false);
        seh_record({SehPush, frame_dwarf_reg(anchor)});
    }
    if (anchored) {
        auto& inst = place(frame_copy(sp, anchor, function.location));
        record_cfa(inst, anchor, fp_bytes + anchor_bytes + return_bytes + home_bytes);
    }

    const auto push_pop = [&](StackSlotId id, bool load) {
        const auto& slot = function.stack_slots[id.value];
        transfer(slot, sp, 0, true, load);
        if (!load) seh_record({SehPush, frame_dwarf_reg(*slot.saved_register)});
    };
    for (std::size_t index = 0; index < pushed_saves.size(); ++index) {
        const auto used = static_cast<std::uint32_t>((index + 1U) * 8U);
        // Slot coordinates share the local origin, below RSP in a red-zone frame.
        function.stack_slots[pushed_saves[index].value].frame_offset =
            static_cast<std::int32_t>((red_zone ? span : local) + pushed - used);
        push_pop(pushed_saves[index], false);
    }
    const auto save_restore = [&](StackSlotId id, bool load) {
        const auto& slot = function.stack_slots[id.value];
        const auto reg = *slot.saved_register;
        const auto* view = register_mode_view(reg);
        const bool simd = view->register_class == RegisterClass::simd;
        if (seh && simd && view->storage_id >= 32) {
            diagnostics_.error(function.location,
                "Win64 unwind cannot describe callee-saved register '" +
                std::string(view->name) + "'");
            return;
        }
        const auto offset = *slot.frame_offset;
        const auto address = offset < 0 ? FrameAddressOperand{anchor, offset}
                                        : local_address(program, offset);
        transfer(slot, address.base, address.offset, false, load);
        if (!load) {
            seh_record({simd ? SehSaveXmm : SehSave, frame_dwarf_reg(reg),
                        offset < 0 ? static_cast<std::int64_t>(prefix) + offset : offset});
        }
    };
    const bool anchored_seh = biased_saves || (seh && probe);
    if (anchored_seh) {
        adjust(-static_cast<std::int32_t>(prefix));
        if (prefix != 0) seh_record({SehAllocate, 0, prefix});
        if (biased_saves) {
            seh_record({SehFrame, frame_dwarf_reg(anchor), prefix});
            for (const auto id : move_saves) save_restore(id, false);
        }
        // The frame register and fixed homes describe the caller before
        // RSP makes a variable number of steps through the probe loop.
        seh_record({SehEndPrologue});
    }

    if (probe && !realigned && !prefix && !dynamic && local <= short_probe_bytes &&
        short_probe(options_, format_)) {
        for (auto remaining = local; remaining;) {
            const auto step = std::min(remaining, 4096U);
            adjust(-static_cast<std::int32_t>(step));
            place(frame_form(Opcode::SimdTestb, function.location,
                {frame_number(0), machine::FrameAddressOperand{sp, 0}}, {}, true, false, true));
            remaining -= step;
        }
    } else if (probe) {
        const auto frame_prefix = prefix + anchor_bytes;
        const auto scratch_base = frame.has_frame_pointer ? fp : sp;
        const auto scratch_offset = [&](std::uint32_t word) {
            return frame.has_frame_pointer ? -static_cast<std::int32_t>(frame_prefix + word)
                                           : static_cast<std::int32_t>(local - word);
        };
        const auto first = add_save(r10, scratch_offset(8), "$frame.probe.r10");
        const auto second = add_save(r11, scratch_offset(16), "$frame.probe.r11");
        const bool stack_cfa = !frame.has_frame_pointer;
        const auto probe_save = [&](StackSlotId slot, Register scratch, unsigned word) {
            transfer(function.stack_slots[slot.value], sp, 0, true, false, false);
            if (stack_cfa) record_cfa(code->back(), sp, word + return_bytes + home_bytes);
            const auto reg = frame_dwarf_reg(scratch);
            const bool already_saved = std::ranges::any_of(cfi_state.saves, [&](const auto& save) {
                return save.first == reg;
            });
            const bool describe = cfi && !already_saved &&
                !frame.elide_incoming_saves &&
                (format_ == ObjectFormat::MachO ||
                 !boundary_may_clobber(hir_, dynamic_plans_, function.source,
                                       *canonical_storage_view({scratch.id})));
            if (describe) {
                const auto displacement = -static_cast<std::int64_t>(frame_prefix + word +
                    fp_bytes + return_bytes + home_bytes);
                code->back().frame_unwind.push_back({Offset, reg, displacement});
                cfi_state.saves.emplace_back(reg, displacement);
            }
            return describe;
        };
        const bool describe_r10 = probe_save(first, r10, 8);
        const bool describe_r11 = probe_save(second, r11, 16);
        auto& goal = place(frame_form(Opcode::FrameLea, function.location,
            {FrameAddressOperand{scratch_base, frame.has_frame_pointer
                ? -static_cast<std::int32_t>(local + frame_prefix)
                : 16 - static_cast<std::int32_t>(local)}, register_operand(r11)}, r11));
        if (stack_cfa) record_cfa(goal, r11, local + return_bytes + home_bytes);
        if (realigned) place(frame_align(r11, frame.stack_alignment, function.location));
        const auto done = append_frame_probe(*code, FrameLabel::StaticProbe, r10, r11,
                                             function.location);
        cfi_state.stack_offset = local + return_bytes + fp_bytes + prefix + home_bytes;
        if (cfi && stack_cfa) {
            const FrameUnwindRecord cfa{Cfa, 7, local + return_bytes + home_bytes};
            (*code)[done].frame_unwind.push_back(cfa);
            native::FrameCfi::apply(cfi_state, cfa);
        }
        const auto probe_restore = [&](StackSlotId slot, unsigned word, Register scratch, bool describe) {
            transfer(function.stack_slots[slot.value], scratch_base, scratch_offset(word),
                     false, true, false);
            if (!describe) return;
            const FrameUnwindRecord record{Restore, frame_dwarf_reg(scratch)};
            code->back().frame_unwind.push_back(record);
            native::FrameCfi::apply(cfi_state, record);
        };
        probe_restore(first, 8, r10, describe_r10);
        probe_restore(second, 16, r11, describe_r11);
    } else if (realigned) {
        if (local != 0) adjust(-static_cast<std::int32_t>(local + anchor_bytes));
        place(frame_align(sp, frame.stack_alignment, function.location));
    } else if (local != 0) {
        adjust(-static_cast<std::int32_t>(local));
        if (!anchored_seh) seh_record({SehAllocate, 0, local});
    }

    if (anchored) {
        place(frame_copy(sp, fp, function.location), false);
    }
    if (anchored && frame.calls_clobber_cfa_anchor) {
        const auto slot = named_slot_offset(function, "$dynamic.frame.anchor");
        if (!slot) {
            diagnostics_.error(function.location, "realigned dynamic frame has no anchor spill slot");
            return;
        }
        const auto address = local_address(program, *slot);
        auto& save = place(frame_form(Opcode::SimdMovq, function.location,
            {register_operand(anchor), address}, {}, false, true));
        if (cfi) {
            // Calls can reuse the anchor before the caller reloads it.
            // The fixed slot remains reachable through the aligned RBP.
            auto after = cfi_state;
            after.anchor_home = std::pair{frame_dwarf_reg(address.base), address.offset};
            save.frame_unwind = unwind.changes(cfi_state, after);
            cfi_state = std::move(after);
        }
    }
    if (call_alignment) place(frame_align(sp, call_alignment, function.location));
    // The SEH frame offset is measured from the final fixed RSP.
    // For a larger fixed allocation, the unwind codes can use RSP alone.
    const auto seh_frame_offset = local + pushed;
    if (frame.has_frame_pointer && pushed != 0 &&
        seh_frame_offset <= 240U && seh_frame_offset % 16U == 0)
        seh_record({SehFrame, 6, seh_frame_offset});
    if (!biased_saves) {
        for (const auto id : move_saves) save_restore(id, false);
    }
    if (!anchored_seh) seh_record({SehEndPrologue});

    const auto environment = [&](bool load) {
        if (!hardware) return;
        const auto save = [&](std::string_view name, Opcode store, Opcode restore) {
            if (auto slot = named_slot_offset(function, name))
                place(frame_form(load ? restore : store, function.location,
                                 {local_address(program, *slot)}, {}, load, !load));
        };
        save("$interrupt.x87", Opcode::FrameSaveX87, Opcode::FrameRestoreX87);
        save("$interrupt.mxcsr", Opcode::FrameSaveMxcsr, Opcode::FrameRestoreMxcsr);
    };
    environment(false);
    if (hardware && !entity.parameters.empty()) {
        const auto layout = stable_function_layout(hir_, entity, processor());
        for (std::size_t i = 0; i < entity.parameters.size(); ++i) {
            const auto& piece = layout->call.arguments[i].pieces.front();
            const auto dest = fixed_gpr(piece.location.reg, i64);
            auto address = program.addresses->return_address;
            if (i == 0 && abi.error_code) address.offset += 8;
            place(frame_form(i == 0 ? Opcode::FrameLea : Opcode::SimdMovq, function.location,
                             {address, register_operand(dest)}, dest, i != 0));
        }
    }
    code = &program.epilogue;
    environment(true);
    for (auto id = move_saves.rbegin(); id != move_saves.rend(); ++id) save_restore(*id, true);
    if (realigned || dynamic) {
        place(frame_copy(anchor, sp, function.location));
    } else {
        adjust(static_cast<std::int32_t>(local + prefix));
    }
    for (auto id = pushed_saves.rbegin(); id != pushed_saves.rend(); ++id) push_pop(*id, true);
    if (anchor_slot)
        transfer(function.stack_slots[anchor_slot->value], sp, 0, true, true);
    if (fp_slot)
        transfer(function.stack_slots[fp_slot->value], sp, 0, true, true);
    if (home != 0) {
        move_return_address(true);
        adjust(home - 8);
    }
    if (frame.elide_incoming_saves) program.epilogue.clear();
    if (cfi) plan_unsaved_registers(function, program, fp_save);
    for (auto& slot : function.stack_slots)
        if (slot.kind == StackSlotKind::IncomingArgument) *slot.frame_offset += static_cast<std::int32_t>(program.addresses->stack_usage);
    function.frame.program = std::move(program);
}

Opcode AssemblyEmitter::frame_move_opcode(machine::IntegerMode mode) {
    switch (mode.bits) {
    case 8: return Opcode::SimdMovb;
    case 16: return Opcode::SimdMovw;
    case 32: return Opcode::SimdMovl;
    default: return Opcode::SimdMovq;
    }
}

machine::Operand AssemblyEmitter::frame_value(const machine::Function& function, machine::Register value) {
    if (const auto color = function.virtual_register_assignments[value.id])
        return register_operand(machine::Register::physical_register(*color, value.mode));
    return local_address(*function.frame.program, vreg_offset(function, value));
}

void AssemblyEmitter::select_stack_operation(machine::Function& function, const machine::Instruction& value,
                            bool framed, std::vector<machine::Instruction>& code) {
    using namespace machine;
    const auto location = value.location;
    const auto sp = fixed_gpr("rsp", i64);
    const auto rax = fixed_gpr("rax", i64);
    const auto first = code.size();
    const auto publish = [&](Register result, Operand source, bool address = false) {
        const auto target = frame_value(function, result);
        const auto* reg = std::get_if<RegisterOperand>(&target);
        const bool general = reg && canonical_storage_view({reg->value.id})->register_class == RegisterClass::integer;
        if (!general && std::holds_alternative<FrameAddressOperand>(source)) {
            code.push_back(frame_form(address ? Opcode::FrameLea : Opcode::SimdMovq, location,
                {source, register_operand(rax)}, rax, !address));
            source = register_operand(rax);
            address = false;
        }
        code.push_back(frame_form(address ? Opcode::FrameLea : Opcode::SimdMovq, location, {source, target},
            reg ? std::optional(reg->value) : std::nullopt,
            !address && std::holds_alternative<FrameAddressOperand>(source), !reg));
        code.back().defs.push_back(result);
    };
    const auto stage = [&](Register source, Register work) {
        const auto from = frame_value(function, source);
        if (const auto* reg = std::get_if<RegisterOperand>(&from); reg && reg->value == work)
            return false;
        code.push_back(frame_form(frame_move_opcode(work.mode), location,
            {from, register_operand(work)}, work, std::holds_alternative<FrameAddressOperand>(from)));
        code.back().uses.push_back(source);
        return true;
    };
    if (value.opcode == Opcode::StackRestore) {
        const auto mark = frame_value(function, value.uses.front());
        code.push_back(frame_form(Opcode::SimdMovq, location, {mark, register_operand(sp)}, sp,
                                  std::holds_alternative<FrameAddressOperand>(mark)));
        code.back().uses.push_back(value.uses.front());
    } else if (value.opcode != Opcode::StackAllocate) {
        auto return_address = framed ? function.frame.program->addresses->return_address
                                     : FrameAddressOperand{sp, 0};
        if (framed && value.opcode == Opcode::ReturnAddress)
            return_address.offset -= static_cast<std::int32_t>(
                variadic_home_reservation(hir_.function(function.source)));
        publish(value.defs.front(), value.opcode == Opcode::ReturnAddress ? Operand{return_address}
                                                                          : register_operand(sp));
    } else {
        const auto most = std::get<ImmediateOperand>(value.operands[1]).value;
        const auto known = std::max<std::uint64_t>(16U, function.frame.outgoing_argument_alignment);
        const auto alignment = std::max<std::uint64_t>(known, std::get<ImmediateOperand>(value.operands[2]).value);
        // The outgoing argument area stays at RSP, below the new object.
        const std::uint64_t outgoing = function.frame.outgoing_argument_size;
        const auto offset = (outgoing + alignment - 1U) & ~(alignment - 1U);
        const auto gap = offset - outgoing;
        const bool rounds = gap || alignment > known ||
            std::get<ImmediateOperand>(value.operands[3]).value < alignment;
        const auto subtract = [&](Operand amount, Register from) {
            const bool load = std::holds_alternative<FrameAddressOperand>(amount);
            code.push_back(frame_form(Opcode::SimdSubq, location, {std::move(amount), register_operand(from)},
                                      from, load, false, true, true));
        };
        const bool hardware = !abi_model(function.abi)->interrupt.empty();
        // One touch reaches a page, and no stack ends in the first one.
        if (most && most <= 4096) {
            const auto touch = [&] {
                if (hardware) return;
                code.push_back(frame_form(Opcode::SimdTestb, location,
                    {frame_number(0), FrameAddressOperand{sp, 0}}, {}, true, false, true));
            };
            subtract(frame_value(function, value.uses.front()), sp);
            code.back().uses.push_back(value.uses.front());
            if (((most + gap + 15U) & ~15U) + alignment - 16U > 4096) touch();
            if (gap) subtract(frame_number(static_cast<std::int64_t>(gap)), sp);
            if (rounds) code.push_back(frame_align(sp, static_cast<std::uint32_t>(alignment), location));
            touch();
        } else {
            const auto rcx = fixed_gpr("rcx", i64);
            const auto rdx = fixed_gpr("rdx", i64);
            stage(value.uses.front(), rcx);
            code.push_back(frame_label(Opcode::FrameLabels, FrameLabel::VlaOverflow, location));
            code.push_back(frame_form(Opcode::SimdMovq, location,
                {register_operand(sp), register_operand(rdx)}, rdx));
            subtract(register_operand(rcx), rdx);
            code.push_back(frame_jump(Opcode::FrameCarry, FrameLabel::VlaOverflow, location));
            if (gap) {
                subtract(frame_number(static_cast<std::int64_t>(gap)), rdx);
                code.push_back(frame_jump(Opcode::FrameCarry, FrameLabel::VlaOverflow, location));
            }
            if (rounds) code.push_back(frame_align(rdx, static_cast<std::uint32_t>(alignment), location));
            if (hardware)
                code.push_back(frame_form(Opcode::SimdMovq, location,
                    {register_operand(rdx), register_operand(sp)}, sp));
            else append_frame_probe(code, FrameLabel::VlaProbe, rax, rdx, location, false);
            code.push_back(frame_jump(Opcode::None, FrameLabel::VlaReady, location));
            code.push_back(frame_label(Opcode::FrameLabel, FrameLabel::VlaOverflow, location));
            code.push_back(frame_form(Opcode::FrameTrap, location, {}));
            code.push_back(frame_label(Opcode::FrameLabel, FrameLabel::VlaReady, location));
        }
        if (offset) publish(value.defs.front(), FrameAddressOperand{sp, static_cast<std::int32_t>(offset)}, true);
        else publish(value.defs.front(), register_operand(sp));
    }
    for (auto index = first; index < code.size(); ++index) {
        code[index].inline_site = value.inline_site;
        code[index].take_debug_place(value);
    }
}

machine::Instruction AssemblyEmitter::reload_cfa_anchor(const machine::Function& function, const machine::Instruction& call) {
    const auto anchor = machine::Register::physical_register(*function.frame.cfa_anchor_register, machine::i64);
    const auto slot = std::ranges::find(function.stack_slots, "$dynamic.frame.anchor", &machine::StackSlot::name);
    auto load = frame_form(Opcode::SimdMovq, call.location,
        {local_address(*function.frame.program, *slot->frame_offset), register_operand(anchor)}, anchor, true);
    load.inline_site = call.inline_site;
    load.take_debug_place(call);
    return load;
}

void AssemblyEmitter::prepare_frame_body(machine::Function& function) {
    index_storage(function);
    const auto framed = machine::framed_blocks(function);
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& value : block.instructions) {
            if (value.opcode == Opcode::StackSave || value.opcode == Opcode::StackRestore ||
                value.opcode == Opcode::StackAllocate || value.opcode == Opcode::ReadStackPointer ||
                value.opcode == Opcode::ReturnAddress) {
                select_stack_operation(function, value, framed[block.id.value], code);
                continue;
            }
            const bool call = value.kind == machine::InstructionKind::Call && !value.tail_transfer;
            code.push_back(std::move(value));
            if (call && function.frame.calls_clobber_cfa_anchor && function.frame.stack_alignment > 16)
                code.push_back(reload_cfa_anchor(function, code.back()));
        }
        block.instructions = std::move(code);
    }
}

bool AssemblyEmitter::describe_frame_with_cfi() const {
    return (unwind_enabled() && !options_.unwind_records && assembly_uses_dwarf_cfi(format_)) ||
           (options_.debug_info && options_.debug_info->frames);
}

// Shrink-wrapping moves only the fixed frame program. Entry work that
// uses the frame (incoming stack pieces, output pointers, indirect
// results) keeps it at function entry, as do externally visible labels.
bool AssemblyEmitter::can_shrink_wrap(const machine::Function& function,
                     const hir::Function& entity) const {
    if (!options_.shrink_wrap || function.frame.elide_incoming_saves ||
        function.frame.program->prologue.empty() ||
        returns_twice_or_interrupt(entity) ||
        automatic_interface_uses_stack(entity) ||
        std::any_of(entity.parameters.begin(), entity.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    }) ||
        std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const machine::Function::LocalLabel& label) {
                        return hir_.labels.at(label.label.value).is_global;
                    })) {
        return false;
    }
    std::optional<ReturnAssignment> result;
    if (const auto* dynamic = dynamic_plans_.find(function.source);
        dynamic && dynamic->result) {
        result = *dynamic->result;
    } else {
        result = classify_function_result(hir_, entity, processor());
    }
    return !(result && *result && result->indirect);
}

// Edge scratch saves and cycle homes also need a framed predecessor.
std::vector<bool> AssemblyEmitter::frame_uses(const machine::Function& function) const {
    auto result = machine::frame_blocks(function, phi_instruction, true);
    for (const auto& block : function.blocks) {
        for (const auto& edge : block.edge_programs) {
            for (const auto& move : edge.instructions) {
                if (move.may_load || move.may_store || std::ranges::any_of(move.defs, [&](auto reg) {
                        return std::ranges::find(function.callee_saved_registers,
                            machine::PhysicalRegisterId{reg.id}) != function.callee_saved_registers.end();
                    })) {
                    result[block.id.value] = true;
                }
            }
        }
        for (const auto& instruction : block.instructions) {
            if (resolves_tls_descriptor(instruction)) result[block.id.value] = true;
            if (!phi_instruction(instruction) ||
                (instruction.opcode != Opcode::Vphi &&
                 instruction.defs.front().mode.bits <= 64)) {
                continue;
            }
            for (const auto& operand : instruction.operands) {
                if (const auto* predecessor =
                        std::get_if<machine::BlockOperand>(&operand);
                    predecessor &&
                    predecessor->target.value < result.size()) {
                    result[predecessor->target.value] = true;
                }
            }
        }
    }
    return result;
}

void AssemblyEmitter::emit_frame_instruction(const machine::Function& function,
                            const machine::Instruction& value) {
    emit_target(function, value);
    emit_frame_unwind(value.frame_unwind);
}

void AssemblyEmitter::emit_frame_unwind(std::span<const machine::FrameUnwindRecord> records) {
    const auto unwind = frame_cfi(*active_function_);
    for (const auto& record : records) {
        if (!records_ || cfi_) unwind.emit(output_, record);
        unwind.replay(cfi_state_, record);
    }
}

void AssemblyEmitter::emit_frame_program_instruction(const machine::Instruction& value) {
    const auto& effect = *value.frame_effect;
    const auto base = register_name(canonical_storage_view({effect.base.id})->storage_name, 64);
    switch (decode_opcode(value.opcode)) {
    case Opcode::FrameAdjust:
        instruction(effect.stack_delta < 0 ? "subq" : "addq",
                    "$" + std::to_string(std::abs(effect.stack_delta)) + ", " + base);
        break;
    case Opcode::FrameCopy:
        instruction("movq", base + ", " + register_name(
            canonical_storage_view({effect.destination->id})->storage_name, 64));
        break;
    case Opcode::FramePush:
    case Opcode::FramePop:
        instruction(value.opcode == Opcode::FramePush ? "pushq" : "popq",
                    register_name(canonical_storage_view({effect.transfers.front().reg.id})->storage_name, 64));
        break;
    case Opcode::FrameSave:
    case Opcode::FrameRestore:
        for (const auto& transfer : effect.transfers) {
            const auto* view = register_mode_view(transfer.reg);
            const bool load = effect.operation == machine::FrameOperation::Restore;
            const auto reg = "%" + std::string(view->name);
            const auto address = std::to_string(transfer.offset) + "(" + base + ")";
            const auto& program = *active_function_->frame.program;
            const bool aligned_xmm = view->register_class == RegisterClass::simd &&
                view->bits == 128 && view->encoding_number < 16 &&
                effect.base == program.stack_pointer && transfer.offset % 16 == 0 &&
                program.body_alignment >= 16 && !program.target_stack_effects &&
                std::ranges::any_of(program.prologue, [&](const auto& inst) {
                    return inst.opcode == Opcode::FramePush &&
                        (!active_function_->frame.has_frame_pointer ||
                         inst.frame_effect->transfers.front().reg != fixed_gpr("rbp", machine::i64));
                });
            instruction(view->register_class == RegisterClass::mask
                            ? (processor().has_feature(Feature::Avx512bw) ? "kmovq" : "kmovw")
                            : view->register_class != RegisterClass::simd ? "movq"
                            : aligned_xmm ? "movaps" : simd_save_opcode(*view),
                        load ? address + ", " + reg : reg + ", " + address);
        }
        break;
    default:
        diagnostics_.error(value.location, "invalid selected x86-64 frame instruction");
        break;
    }
}

bool AssemblyEmitter::unwind_enabled() const {
    return options_.unwind_tables ||
        options_.asynchronous_unwind_tables;
}

// The DWARF number of a general or SSE register.
std::optional<unsigned> AssemblyEmitter::dwarf_register(std::string_view storage) {
    for (unsigned index = 0; index < std::size(dwarf_general_); ++index)
        if (storage == dwarf_general_[index]) return index;
    if (storage.size() == 2 && storage[0] == 'k' && storage[1] >= '0' && storage[1] <= '7')
        return 118U + static_cast<unsigned>(storage[1] - '0');
    if ((storage.starts_with("xmm") || storage.starts_with("ymm") ||
         storage.starts_with("zmm")) && storage.size() > 3) {
        unsigned number{};
        const auto digits = storage.substr(3);
        const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), number);
        if (parsed.ec == std::errc{} && parsed.ptr == digits.data() + digits.size() && number < 32)
            return number < 16 ? 17 + number : 67 + number - 16;
    }
    return std::nullopt;
}

std::optional<unsigned> AssemblyEmitter::unwind_register(std::string_view name) {
    const auto* view = find_register_view(name);
    if (!view) return {};
    return dwarf_register(view->register_class == RegisterClass::simd ? view->name : view->storage_name);
}

unsigned AssemblyEmitter::frame_dwarf_reg(machine::Register reg) {
    const auto* view = canonical_storage_view({reg.id});
    return *dwarf_register(view->register_class == RegisterClass::simd
                               ? view->name : view->storage_name);
}

// Frame programs are described in DWARF register numbers, printed with
// their assembler names.
native::FrameCfi AssemblyEmitter::frame_cfi(const machine::Function& function) {
    return {7, abi_model(function.abi)->return_address_bytes,
            [](machine::Register reg) {
                return frame_dwarf_reg(reg);
            },
            [](unsigned reg) {
                return "%" + (reg < std::size(dwarf_general_)
                                  ? std::string(dwarf_general_[reg])
                                  : reg >= 118 ? "k" + std::to_string(reg - 118)
                                  : reg == 16 ? "rip" : "xmm" + std::to_string(
                                        reg >= 67 ? reg - 67 + 16 : reg - 17));
            }};
}

// A function that never returns and skips its incoming saves loses the
// incoming values of the preserved registers it overwrites.
void AssemblyEmitter::plan_unsaved_registers(const machine::Function& function,
                           machine::FrameProgram& program, bool saved_fp) {
    if (abi_model(function.abi)->no_caller) {
        program.entry_unwind.push_back({machine::FrameUnwindKind::CfaOffset, 0, 0});
        program.entry_unwind.push_back({machine::FrameUnwindKind::Undefined, 16});
        return;
    }
    if (!function.frame.elide_incoming_saves) return;
    std::set<unsigned> lost;
    const auto add = [&](std::uint32_t storage) {
        const auto* view = canonical_storage_view({storage});
        if (!view || view->storage_name == "rsp" || !register_feature_available(*view, processor()) ||
            boundary_may_clobber(hir_, dynamic_plans_, function.source, *view))
            return;
        if (const auto number = dwarf_register(
                view->register_class == RegisterClass::simd ? view->name
                                                            : view->storage_name))
            lost.insert(*number);
    };
    for (const auto& assignment : function.virtual_register_assignments)
        if (assignment) add(assignment->value);
    machine::for_each_instruction(function, [&](const machine::Instruction& value) {
        for (const auto& reg : value.defs)
            if (reg.kind == machine::RegisterKind::Physical) add(reg.id);
        for (const auto& reg : value.clobbers)
            if (reg.kind == machine::RegisterKind::Physical) add(reg.id);
    });
    if (function.frame.has_frame_pointer && !saved_fp)
        add(find_register_view("rbp")->storage_id);
    for (const auto number : lost)
        program.entry_unwind.push_back({machine::FrameUnwindKind::Undefined, number});
}

// A frame-program function describes each block with the entry state
// or, once its prologue has run, the body state.
void AssemblyEmitter::cfi_enter_block(const machine::Function& function, machine::BlockId id) {
    if (!cfi_ && !records_) return;
    const auto state = framed_[id.value] && !function.frame.begins_at(id)
        ? cfi_body_ : frame_cfi(function).entry();
    if (cfi_) frame_cfi(function).transition(output_, cfi_state_, state);
    else cfi_state_ = state;
}

} // namespace cross::x86_64
