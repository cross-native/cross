// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/tls.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/target.hpp"
#include "target/x86_64/vector_operations.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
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

bool copy_into_fixed_register(const machine::Instruction& instruction) {
    return fixed_register_copy(instruction) ||
        (instruction.opcode == Opcode::ScalarMove &&
         instruction.defs.front().kind == machine::RegisterKind::Physical);
}

} // namespace

// Whether materializing the address of `symbol` takes a second register
// besides its destination: medium/large ELF PIC and COFF thread-local
// forms do.
bool MachineLowerer::symbol_address_scratch(const machine::SymbolOperand& symbol) const {
    const auto format = subtarget_.object_format();
    if (symbol.object && hir_.object(*symbol.object).is_thread_local) {
        return format == ObjectFormat::Coff;
    }
    return options_.position_independent &&
           format == ObjectFormat::Elf &&
           (options_.code_model == CodeModel::Medium ||
            options_.code_model == CodeModel::Large);
}

// A symbol address is formed in its own register, with R10/R11 as the
// address scratch where the code model needs one, and a home-resident
// result is staged through RAX.
void MachineLowerer::declare_symbol_address_scratch(machine::Instruction& instruction,
                                    const machine::SymbolOperand& symbol) {
    if (symbol_address_scratch(symbol)) {
        append_fixed_clobber(instruction, "r10", machine::i64);
        append_fixed_clobber(instruction, "r11", machine::i64);
    }
    declare_tls_descriptor(instruction, symbol);
    declare_home_staging(instruction);
}

// A global access is RIP-relative, or relative to the thread pointer in
// FS under local-exec. Other thread-local, PIC, and medium/large-model
// data address their symbol through R11, which itself may take R10 as
// its scratch.
void MachineLowerer::declare_symbol_access_scratch(machine::Instruction& instruction,
                                   const machine::SymbolOperand& symbol) {
    declare_tls_descriptor(instruction, symbol);
    const auto* object = symbol.object ? &hir_.object(*symbol.object) : nullptr;
    const bool thread = object && object->is_thread_local;
    if (thread && direct_thread_access(instruction) && subtarget_.object_format() == ObjectFormat::Elf &&
        native::elf_tls_model(*object, options_) == native::TlsModel::LocalExec) return;
    if (thread || options_.position_independent ||
        options_.code_model == CodeModel::Medium ||
        options_.code_model == CodeModel::Large) {
        append_fixed_clobber(instruction, "r11", machine::i64);
        if (symbol_address_scratch(symbol)) {
            append_fixed_clobber(instruction, "r10", machine::i64);
        }
    }
}

void MachineLowerer::declare_tls_descriptor(machine::Instruction& instruction, const machine::SymbolOperand& symbol) {
    if (subtarget_.object_format() != ObjectFormat::Elf || !symbol.object) return;
    const auto& object = hir_.object(*symbol.object);
    if (!object.is_thread_local || !native::uses_tls_descriptor(native::elf_tls_model(object, options_))) return;
    append_fixed_clobber(instruction, "rax", machine::i64);
    instruction.clobbers.push_back(machine::Register::physical_register(flags_storage, machine::i64));
    instruction.may_load = true;
}

// A local slot and a register exchange up to 64 bits directly.
void MachineLowerer::declare_slot_staging(machine::Instruction& instruction, machine::Register value) {
    if (value.mode.bits <= 64) {
        declare_home_staging(instruction);
        return;
    }
    append_fixed_clobber(instruction, "rax", machine::i64);
    append_fixed_clobber(instruction, "rdx", machine::i64);
}

// An instruction that stages home-resident values through `scratch`
// declares the registers its boundary preserves, so that preservation
// planning saves them; allocation handles the staging itself.
void MachineLowerer::declare_home_staging(
    machine::Instruction& instruction,
    std::initializer_list<std::string_view> scratch) {
    if (hir_.function(current_.source).naked) return;
    for (const auto name : scratch) {
        const auto* view = find_register_view(name);
        if (view && !current_function_may_clobber(*view)) {
            append_fixed_clobber(instruction, name, machine::i64);
        }
    }
}

// A selected expansion that writes a fixed register besides its own
// operands must advertise that register here.  Allocation then keeps
// unrelated values that are live across the expansion, as well as its
// own operands, out of the register the emitter is about to destroy.
void MachineLowerer::append_fixed_clobber(machine::Instruction& instruction,
                                 std::string_view name,
                                 machine::IntegerMode mode) {
    if (const auto* scratch = find_register_view(name)) {
        instruction.clobbers.push_back(
            machine::Register::physical_register(
                {scratch->storage_id}, mode));
    }
}

bool MachineLowerer::current_function_may_clobber(
    const RegisterView& candidate) const {
    return boundary_may_clobber(hir_, dynamic_plans_, current_.source,
                                candidate);
}

unsigned MachineLowerer::available_vector_bits() const {
    return subtarget_.has_feature(Feature::Avx512f) ? 512U
         : subtarget_.has_feature(Feature::Avx) ? 256U : 128U;
}

void MachineLowerer::diagnose_preservation_width(const RegisterView& view, unsigned bits) {
    diagnostics_.error(current_.location,
        "preserving register storage '" + std::string(view.storage_name) +
            "' across this call requires target feature '" +
            (bits > 256 ? "avx512f" : "avx") + "'");
}

void MachineLowerer::add_preserved_storage(std::uint32_t storage, unsigned required_bits) {
    if (current_.frame.elide_incoming_saves) return;
    const machine::PhysicalRegisterId physical{storage};
    const auto* view = canonical_storage_view(physical);
    if (!view) return;
    if (!register_feature_available(*view, subtarget_)) return;
    const auto range = preserved_register_range(
        hir_, dynamic_plans_, current_.source, std::nullopt, *view);
    unsigned save_bits = 64;
    if (view->register_class == RegisterClass::simd) {
        const auto available = subtarget_.has_feature(Feature::Avx512f) ? 512U
                             : subtarget_.has_feature(Feature::Avx) ? 256U : 128U;
        // Legacy SSE writes leave the upper lanes intact. If this
        // subtarget cannot save the whole promise, the emitter checks
        // that no VEX/EVEX write destroys those unsavable lanes.
        save_bits = !abi_model(current_.abi)->interrupt.empty() ? available
                  : required_bits != 0 ? required_bits
                  : range.end > available ? 128U : range.end;
        save_bits = save_bits > 256 ? 512 : save_bits > 128 ? 256 : 128;
        // Registers 16-31 need EVEX; short memory forms require AVX512VL.
        if (view->storage_id >= 32 && !subtarget_.has_feature(Feature::Avx512vl))
            save_bits = 512;
    }
    for (auto& save : current_.stack_slots) {
        if (!save.saved_register || save.saved_register->id != storage) continue;
        save.size = std::max(save.size, save_bits / 8U);
        save.saved_register->mode.bits = static_cast<std::uint16_t>(save.size * 8U);
        save.alignment = std::min(save.size, 16U);
        return;
    }
    current_.callee_saved_registers.push_back(physical);
    machine::StackSlot save;
    save.id = {static_cast<std::uint32_t>(
        current_.stack_slots.size())};
    save.kind = machine::StackSlotKind::CalleeSave;
    save.size = save_bits / 8U;
    save.saved_register = machine::Register::physical_register(
        physical, machine::IntegerMode{static_cast<std::uint16_t>(save.size * 8U)});
    save.alignment = std::min(save.size, 16U);
    save.location = current_.location;
    save.name = "$callee.save." + std::string(view->storage_name);
    current_.stack_slots.push_back(std::move(save));
}

// Selected instructions and calls may write fixed scratch registers that
// this function's registered boundary preserves. Save that difference
// once in the frame, independently of allocation and optimization. ABI
// clobbers describe the externally visible contract, not the emitter's
// scratch choices; do not widen them to conceal a preservation violation.
void MachineLowerer::preserve_boundary_contract() {
    if (current_.frame.elide_incoming_saves) return;
    if (temps_.changed) for (unsigned id = 0; id <= 20; ++id) {
        const auto unit = temps_.unit(id);
        if (unit != id && !current_function_may_clobber(*canonical_storage_view({unit})))
            add_preserved_storage(unit);
    }
    const auto paths = machine::save_paths(current_);
    // A hard-register object changes storage that the boundary may
    // preserve; the prologue saves it with the other preserved registers.
    // Adding a save appends a slot, so collect the registers first.
    std::vector<bool> written(current_.stack_slots.size(), paths.all());
    if (!paths.all()) for (const auto& block : current_.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& op : block.instructions) {
            if (op.opcode != Opcode::FixedStore) continue;
            const auto id = std::get<machine::StackSlotOperand>(op.operands.front()).slot;
            written[id.value] = true;
        }
    }
    std::vector<std::uint32_t> bound;
    for (std::size_t id = 0; id < current_.stack_slots.size(); ++id) {
        const auto& slot = current_.stack_slots[id];
        if (!slot.hard_register || !written[id]) continue;
        const auto* view = machine_register_view(*slot.hard_register);
        if (view && !find_register(subtarget_.target(), view->name)->managed_read_only() &&
            (view->register_class == RegisterClass::integer ||
             view->register_class == RegisterClass::simd) &&
            !current_function_may_clobber(*view)) {
            bound.push_back(view->storage_id);
        }
    }
    for (const auto storage : bound) add_preserved_storage(storage);
    // The realigned dynamic prologue pushes its CFA anchor itself.
    const auto anchor = current_.frame.cfa_anchor_register;
    std::unordered_map<std::uint32_t, unsigned> required;
    const bool hardware = !abi_model(current_.abi)->interrupt.empty();
    if (hardware && entry_arguments()) {
        for (const auto& input : entry_arguments()->arguments) {
            if (input.pieces.size() != 1 || input.pieces.front().location.kind != LocationKind::Register ||
                find_register_view(input.pieces.front().location.reg)->register_class != RegisterClass::integer) {
                diagnostics_.error(current_.location, "interrupt inputs require integer registers");
                return;
            }
            const auto* view = find_register_view(input.pieces.front().location.reg);
            if (!current_function_may_clobber(*view)) required.try_emplace(view->storage_id, 0U);
        }
    }
    for (const auto& block : current_.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& instruction : block.instructions) {
            auto writes = instruction.clobbers;
            if (hardware || copy_into_fixed_register(instruction) || instruction.opcode == Opcode::AbiLoad ||
                instruction.opcode == Opcode::AbiAddress || instruction.opcode == Opcode::AbiImmediate ||
                fixed_arithmetic(instruction.opcode) ||
                instruction.opcode == Opcode::StringCopy ||
                instruction.opcode == Opcode::StringFill || !instruction.ties.empty() ||
                !three_operand_shift(instruction.opcode).empty())
                writes.insert(writes.end(), instruction.defs.begin(), instruction.defs.end());
            for (const auto& clobber : writes) {
                if (clobber.kind !=
                    machine::RegisterKind::Physical) {
                    continue;
                }
                const machine::PhysicalRegisterId physical{clobber.id};
                const auto* view = canonical_storage_view(physical);
                const bool feature_available = view &&
                    register_feature_available(*view, subtarget_);
                if (!feature_available ||
                    (view->register_class != RegisterClass::integer &&
                     view->register_class != RegisterClass::simd) ||
                    (anchor && anchor->value == view->storage_id) ||
                    current_function_may_clobber(*view)) {
                    continue;
                }
                required.try_emplace(view->storage_id, 0U);
            }
        }
    }
    // A call may preserve a narrower view than this function promises.
    const auto& own_ranges = dynamic_plans_.preserved_ranges(hir_, current_.source);
    for (const auto& block : current_.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Call) continue;
            const auto callee_ranges = call_preserved_ranges(hir_, dynamic_plans_, instruction);
            if (subtarget_.has_feature(Feature::Avx512f)) {
                for (const auto& view : register_views()) {
                    if (view.register_class == RegisterClass::mask &&
                        !callee_ranges[view.storage_id].contains(own_ranges[view.storage_id])) {
                        required.try_emplace(view.storage_id, 64U);
                    }
                }
            }
            for (const auto* view : canonical_register_views()) {
                if (anchor && anchor->value == view->storage_id) continue;
                const auto own = own_ranges[view->storage_id];
                const auto callee = callee_ranges[view->storage_id];
                if (!callee.contains(own)) {
                    // If a legacy callee retains the upper lanes, saving
                    // only the changed prefix satisfies a wider promise.
                    const auto bits = callee.end >= own.end
                        ? std::min(own.end, callee.begin) : own.end;
                    if (hardware && !register_feature_available(*view, subtarget_)) continue;
                    if (!hardware && view->register_class == RegisterClass::simd &&
                        (!register_feature_available(*view, subtarget_) ||
                         bits > available_vector_bits())) {
                        diagnose_preservation_width(*view,
                            view->storage_id >= 32 ? 512U : bits);
                    }
                    auto& needed = required[view->storage_id];
                    needed = std::max(needed, bits);
                }
            }
        }
    }
    std::vector<std::uint32_t> ordered;
    for (const auto& [storage, bits] : required) ordered.push_back(storage);
    std::sort(ordered.begin(), ordered.end());
    if (!current_.frame.elide_incoming_saves) {
        for (const auto storage : ordered)
            add_preserved_storage(storage, required.at(storage));
    }
}

bool MachineLowerer::word_quad_load(const mir::ManagedValue& value) const {
    using K = mir::ValueKind;
    if (value.kind != K::Load && value.kind != K::PointerLoad &&
        value.kind != K::GlobalLoad && value.kind != K::IndexedLoad) return false;
    const auto& type = hir_.type(value.type);
    return type.kind == hir::Type::Kind::Vector && type.lanes == 4 &&
           type.element && type_bits(hir_, *type.element) == 16;
}

bool MachineLowerer::short_vector(hir::TypeId type) const {
    return is_vector(hir_, type) && type_bits(hir_, type) <= 64 &&
           selected_vector_width(type_bits(hir_, type));
}

bool MachineLowerer::register_vector(hir::TypeId type) const {
    return is_vector(hir_, type) && !short_vector(type);
}

bool MachineLowerer::scalar_vector_load(const mir::ManagedValue& value) const {
    return is_vector(hir_, value.type) &&
           current_.virtual_register_classes[reg(value.id).id] == machine::VirtualRegisterClass::Floating;
}

void MachineLowerer::create_registers(const mir::ManagedFunction& source,
                      const std::unordered_set<std::uint32_t>& word_loads) {
    value_registers_.assign(source.values.size(), std::nullopt);
    for (const auto& value : source.values) {
        if (!has_result(value)) continue;
        const auto mode = mode_for(hir_, value.type);
        if (!mode.valid()) {
            diagnostics_.error(value.location,
                               "managed value has no x86-64 machine mode");
            continue;
        }
        const machine::VirtualRegisterId id{
            static_cast<std::uint32_t>(current_.virtual_registers.size())};
        current_.virtual_registers.push_back(mode);
        current_.virtual_register_assignments.push_back(std::nullopt);
        current_.rematerialized_immediates.push_back(std::nullopt);
        current_.virtual_register_classes.push_back(
            word_loads.contains(value.id.value) ? machine::VirtualRegisterClass::Floating
                : is_aggregate(hir_, value.type)
                ? machine::VirtualRegisterClass::Memory
                : is_vector(hir_, value.type)
                ? (mode.bits == 16 ? machine::VirtualRegisterClass::Integer :
                   mode.bits <= 64 ? machine::VirtualRegisterClass::Floating :
                   machine::VirtualRegisterClass::Vector)
                : is_floating(hir_, value.type)
                ? (mode.bits <= 64
                       ? machine::VirtualRegisterClass::Floating
                       : machine::VirtualRegisterClass::Memory)
                : (mode.bits <= 64
                       ? machine::VirtualRegisterClass::Integer
                       : machine::VirtualRegisterClass::Memory));
        value_registers_[value.id.value] = id;
    }
}

// An address of the result object that only returns read needs no
// instruction: such a return leaves the record where it is.
bool MachineLowerer::returned_in_place(const mir::ManagedValue& value) const {
    if (value.kind != mir::ValueKind::SlotAddress || !result_pointer_home_ ||
        !source_->slots[value.slot->value].result)
        return false;
    for (const auto& other : source_->values) {
        if (std::find(other.operands.begin(), other.operands.end(), value.id) !=
            other.operands.end())
            return false;
    }
    return std::all_of(source_->blocks.begin(), source_->blocks.end(),
                       [&](const mir::ManagedBlock& block) {
                           return block.terminator.value != value.id ||
                                  (block.terminator.kind == mir::TerminatorKind::Return &&
                                   block.terminator.in_memory);
                       });
}

// The machine slot of a record that a call delivers into or a return
// returns: the home of the hidden pointer for the result object that
// the caller's memory holds.
machine::StackSlotId MachineLowerer::record_slot(mir::SlotId slot) const {
    return result_pointer_home_ && source_->slots[slot.value].result
        ? *result_pointer_home_ : machine::StackSlotId{slot.value};
}

// Whether the function's ABI returns its record through one hidden
// pointer to all of it, which then addresses the result object.
bool MachineLowerer::whole_indirect_result(const mir::ManagedFunction& source) const {
    const auto& entity = hir_.function(source.source);
    if (!is_aggregate(hir_, entity.result_type) ||
        manual_plans_.find(source.source)) return false;
    std::optional<ReturnAssignment> result;
    if (const auto* dynamic = dynamic_plans_.find(source.source); dynamic && dynamic->result)
        result = *dynamic->result;
    else
        result = classify_function_result(hir_, entity, subtarget_);
    return result && *result && result->indirect && result->pieces.size() == 1 &&
           result->pieces.front().value_bit_offset == 0 &&
           result->pieces.front().indirect_value_bits == type_bits(hir_, entity.result_type);
}

// A callee may use aligned stores for wide vector members.
// Strengthen the result buffer without changing the record layout.
unsigned MachineLowerer::vector_boundary(const AbiValue& value) const {
    if (value.mode.kind == ScalarKind::Vector) {
        if (value.mode.bits == 512 && subtarget_.has_feature(Feature::Avx512f)) return 64;
        if (value.mode.bits == 256 && subtarget_.has_feature(Feature::Avx)) return 32;
    }
    unsigned alignment = 1;
    for (const auto& member : value.elements)
        alignment = std::max(alignment, vector_boundary(member));
    return alignment;
}

void MachineLowerer::create_stack_slots(const mir::ManagedFunction& source) {
    result_pointer_home_.reset();
    selected_result_homes_.clear();
    const bool whole_result =
        std::any_of(source.slots.begin(), source.slots.end(),
                    [](const mir::ManagedSlot& slot) { return slot.result; }) &&
        whole_indirect_result(source);
    // The number of saved registers can shift a local array by a word.
    // Keep consecutive YMM accesses within cache lines regardless of
    // which callee-saved registers happen to be allocated.
    std::unordered_set<unsigned> wide_arrays;
    if (!source.slots.empty() && subtarget_.has_feature(Feature::Avx) &&
        options_.optimize_for == OptimizationGoal::Speed && !hir_.function(source.source).naked) {
        std::optional<mir::AccessAnalysis> accesses;
        for (const auto& block : source.blocks) for (auto id : block.values) {
            const auto& load = source.values[id.value];
            if (load.kind != mir::ValueKind::PointerLoad || !is_vector(hir_, load.type) ||
                type_bits(hir_, load.type) != 256) continue;
            if (!accesses) accesses.emplace(source, hir_, subtarget_.target());
            const auto a = accesses->access(load);
            if (a && a->address.base == mir::MemoryAddress::Base::Slot && a->address.offset % 32 == 0)
                wide_arrays.insert(a->address.id);
        }
    }
    for (const auto& slot : source.slots) {
        machine::StackSlot target;
        target.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
        target.kind = machine::StackSlotKind::Local;
        target.size = storage_size(hir_, slot.type);
        // A frame slot keeps the natural alignment that a typedef request
        // may lower for the type's other objects.
        target.alignment = std::max({storage_alignment(hir_, slot.type),
            static_cast<unsigned>(hir::natural_alignment(hir_, slot.type, x86_64_target()).value_or(1)),
            slot.minimum_alignment});
        if (wide_arrays.contains(slot.id.value) && hir_.type(slot.type).kind == hir::Type::Kind::Array &&
            !slot.physical_location && !slot.result && !slot.rounded_alignment)
            target.alignment = std::max(target.alignment, 32U);
        if (target.size == 0) {
            diagnostics_.error(slot.location,
                               "managed stack object has no fixed x86-64 storage size");
        }
        target.location = slot.location;
        target.name = slot.name;
        if (slot.result && whole_result) {
            // The result object is the caller's memory, at the address
            // that the hidden pointer's home holds.
            target.size = 1;
            target.alignment = 1;
            target.elided = !slot.declared;
        }
        if (slot.physical_location) {
            const auto* view =
                find_register_view(*slot.physical_location);
            target.hard_register = machine_register_view_id(view);
            if (view && !target.hard_register) {
                diagnostics_.error(
                    slot.location,
                    "x86-64 register-view table exceeds the Machine IR "
                    "identity limit");
            }
        }
        current_.stack_slots.push_back(std::move(target));
    }
    if (hir_.function(source.source).naked) return;
    hard_register_saves_.clear();
    std::unordered_set<std::string> hard_storage;
    for (const auto& slot : source.slots) {
        if (!slot.physical_location ||
            find_register(subtarget_.target(), *slot.physical_location)->managed_read_only()) continue;
        const auto* view =
            find_register_view(*slot.physical_location);
        if (!view ||
            !hard_storage.insert(
                std::string(view->storage_name)).second) {
            continue;
        }
        machine::StackSlot save;
        save.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        save.kind = machine::StackSlotKind::Spill;
        save.size = view->register_class == RegisterClass::simd ? 16 : 8;
        save.alignment = save.size;
        save.location = slot.location;
        save.name = "$hard.call." + std::string(view->storage_name);
        const auto mode = machine::IntegerMode{static_cast<std::uint16_t>(save.size * 8U)};
        hard_register_saves_.emplace_back(
            machine::Register::physical_register({view->storage_id}, mode), save.id);
        current_.stack_slots.push_back(std::move(save));
    }
    const auto& entity = hir_.function(source.source);
    if (entity.variadic && !entity.variadic_bindings.empty()) {
        if (const auto* abi = abi_model(entity.abi)) {
            const auto bytes = variadic_save_area_size(*abi);
            if (bytes != 0) {
                machine::StackSlot save;
                save.id = {
                    static_cast<std::uint32_t>(
                        current_.stack_slots.size())};
                save.kind = machine::StackSlotKind::Local;
                save.size = static_cast<std::uint32_t>(bytes);
                save.alignment = abi->variadic_save_alignment;
                save.location = source.location;
                save.name = "$variadic.save";
                current_.stack_slots.push_back(std::move(save));
            }
        }
    }
    const auto* manual = manual_plans_.find(source.source);
    const auto* dynamic = dynamic_plans_.find(source.source);
    std::optional<ReturnAssignment> managed_result;
    if (!manual) {
        if (dynamic && dynamic->result) {
            managed_result = *dynamic->result;
        } else {
            managed_result = classify_function_result(
                hir_, entity, subtarget_);
        }
    }
    if (managed_result && *managed_result && managed_result->indirect) {
        const auto* abi = abi_model(entity.abi);
        const auto address_bytes = static_cast<std::uint32_t>(
            abi ? (abi->address_bits + 7U) / 8U : 8U);
        for (std::size_t index = 0;
             index < managed_result->pieces.size(); ++index) {
            machine::StackSlot result_pointer;
            result_pointer.id = {
                static_cast<std::uint32_t>(
                    current_.stack_slots.size())};
            result_pointer.kind = machine::StackSlotKind::Local;
            result_pointer.size = address_bytes;
            result_pointer.alignment = address_bytes;
            result_pointer.location = source.location;
            result_pointer.name = indirect_result_home_name(index);
            if (!selectable_storage_pieces(managed_result->pieces, true)) {
                diagnostics_.error(entity.location,
                    "x86-64 cannot select the automatic indirect result channel");
                break;
            }
            selected_result_homes_.push_back(result_pointer.id);
            if (whole_result && index == 0) {
                result_pointer_home_ = result_pointer.id;
                for (const auto& slot : source.slots) {
                    if (slot.result && slot.declared)
                        current_.stack_slots[slot.id.value].address_home = result_pointer.id;
                }
            }
            current_.stack_slots.push_back(std::move(result_pointer));
        }
    }
    if (manual && manual->result.present &&
        manual->result.output.is_indirect()) {
        machine::StackSlot result_pointer;
        result_pointer.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        result_pointer.kind = machine::StackSlotKind::Local;
        result_pointer.size = 8;
        result_pointer.alignment = 8;
        result_pointer.location = source.location;
        result_pointer.name = "$manualresultptr";
        current_.stack_slots.push_back(std::move(result_pointer));
    }
    for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
        if (manual) {
            const auto& parameter = manual->parameters[index];
            const std::array boundaries{
                std::pair{parameter.input.is_indirect(),
                          "$paraminptr."},
                std::pair{parameter.output.is_indirect() &&
                          !manual_shared_address(parameter), "$paramoutptr."},
            };
            for (const auto& [needed, prefix] : boundaries) {
                if (!needed) continue;
                machine::StackSlot manual_pointer;
                manual_pointer.id = {
                    static_cast<std::uint32_t>(
                        current_.stack_slots.size())};
                manual_pointer.kind = machine::StackSlotKind::Local;
                manual_pointer.size = 8;
                manual_pointer.alignment = 8;
                manual_pointer.location =
                    entity.parameters[index].location;
                manual_pointer.name =
                    std::string(prefix) + std::to_string(index);
                current_.stack_slots.push_back(
                    std::move(manual_pointer));
            }
        }
    }
    const auto first_spill = current_.stack_slots.size();
    for (std::size_t index = 0; index < current_.virtual_registers.size();
         ++index) {
        const auto mode = current_.virtual_registers[index];
        machine::StackSlot spill;
        spill.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        spill.kind = machine::StackSlotKind::Spill;
        spill.size = mode_bytes(mode);
        spill.alignment = mode_alignment(mode);
        spill.location = source.location;
        spill.name = "$v" + std::to_string(index);
        spill.spill_for = machine::VirtualRegisterId{
            static_cast<std::uint32_t>(index)};
        current_.stack_slots.push_back(std::move(spill));
    }
    // The callee may store a whole vector into an indirect result.
    // Before slot forwarding that buffer is the call's value home.
    if (!subtarget_.has_feature(Feature::Avx)) return;
    for (const auto& v : source.values) {
        if (v.kind != mir::ValueKind::Call || (!v.slot && !has_result(v))) continue;
        const auto callee = hir::call_signature(hir_, v.callee, v.call_signature);
        if (!callee || !is_aggregate(hir_, callee->result_type)) continue;
        const auto* abi = abi_model(callee->abi);
        if (!abi) continue;
        if (v.slot && record_slot(*v.slot) == result_pointer_home_) continue;
        auto& slot = current_.stack_slots[v.slot ? record_slot(*v.slot).value : first_spill + reg(v.id).id];
        const auto result = abi_value_for(hir_, callee->result_type, *abi);
        slot.alignment = std::max(slot.alignment, vector_boundary(result));
    }
}

VariadicStateValue MachineLowerer::resolve_variadic_state(const mir::ManagedValue& value) const {
    const auto& state = abi_model(current_.abi)->variadic_states[value.variadic_state.value];
    return variadic_state_value(state, own_layout_->call.named_cursors,
                                own_layout_->call.variadic_stack_offset);
}

std::optional<machine::Instruction> MachineLowerer::variadic_immediate_store(
    const mir::ManagedValue& store, const mir::ManagedValue& data,
    machine::StackSlotOperand address) {
    if (data.kind != mir::ValueKind::VariadicState) return std::nullopt;
    const auto state = resolve_variadic_state(data);
    const auto bits = address.mode.bits;
    if (state.base != VariadicStateBase::None || bits > 64 ||
        (bits == 64 && !std::in_range<std::int32_t>(state.offset)))
        return std::nullopt;

    const auto opcode = bits == 8 ? Opcode::SimdMovb :
        bits == 16 ? Opcode::SimdMovw : bits == 32 ? Opcode::SimdMovl : Opcode::SimdMovq;
    auto result = target_instruction(opcode, store.location);
    const auto mask = bits == 64 ? ~std::uint64_t{} : (std::uint64_t{1} << bits) - 1;
    result.operands = {immediate_operand(static_cast<std::uint64_t>(state.offset) & mask,
                                          0, address.mode, bits == 64),
                       address};
    result.may_store = result.has_side_effects = true;
    return result;
}

machine::Instruction MachineLowerer::select_variadic_state(const mir::ManagedValue& value) {
    const auto resolved = resolve_variadic_state(value);
    const auto target = reg(value.id);
    if (resolved.base == VariadicStateBase::None) {
        auto constant = target_instruction(Opcode::Constant, value.location);
        constant.defs = {target};
        constant.operands = {immediate_operand(
            static_cast<std::uint64_t>(resolved.offset), 0, target.mode, true)};
        return constant;
    }

    BoundaryAddress address;
    if (resolved.base == VariadicStateBase::IncomingArguments) {
        if (!std::in_range<std::int32_t>(resolved.offset)) {
            diagnostics_.error(value.location, "variadic state offset exceeds an x86-64 stack displacement");
        }
        address = abi_stack(machine::AbiStackArea::Incoming, 0);
        address.offset = resolved.offset;
    } else {
        const auto home = std::ranges::find(current_.stack_slots, "$variadic.save",
                                           &machine::StackSlot::name);
        if (home == current_.stack_slots.end()) {
            diagnostics_.error(value.location,
                "variadic register-save state has no native save area");
            return target_instruction(Opcode::Constant, value.location);
        }
        address = frame_address(home->id);
        address.offset = resolved.offset;
    }
    auto lea = target_instruction(Opcode::AbiAddress, value.location);
    add_boundary_address(lea, std::move(address), "r11");
    append_fixed_clobber(lea, "rax", machine::i64);
    lea.defs = {target};
    return lea;
}

} // namespace cross::x86_64
