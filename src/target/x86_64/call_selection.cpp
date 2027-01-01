// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/tail_transport.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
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
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// Constant argument `id` in a carrier, promoted as ABI piece `piece` says.
machine::ImmediateOperand MachineLowerer::argument_constant(mir::ValueId id, const ValuePiece& piece, machine::IntegerMode mode) const {
    const auto mask = [](unsigned bits) {
        return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
    };
    const auto bits = reg(id).mode.bits;
    const auto low = source_->values[id.value].integer & mask(bits);
    const bool negative = piece.promotion == AbiExtensionKind::Sign && (low >> (bits - 1U)) != 0;
    return std::get<machine::ImmediateOperand>(
        immediate_operand((negative ? low | ~mask(bits) : low) & mask(mode.bits), 0, mode));
}

// The register of MIR value `id` with the carrier bits above it filled
// as ABI piece `piece` promotes them, by an extension, or for a constant
// a promoted constant, that `code` receives before `user`.
machine::Register MachineLowerer::promote(mir::ValueId id, const ValuePiece& piece,
                          const machine::Instruction& user,
                          std::vector<machine::Instruction>& code) {
    const auto value = reg(id);
    if (piece.promotion == AbiExtensionKind::None ||
        value.kind != machine::RegisterKind::Virtual ||
        value.mode.bits >= piece.carrier_bits ||
        current_.virtual_register_classes[value.id] !=
            machine::VirtualRegisterClass::Integer) {
        return value;
    }
    const auto promoted =
        integer_temporary({piece.carrier_bits}, user.location);
    machine::Instruction instruction;
    if (source_->values[id.value].kind == mir::ValueKind::ConstantInteger) {
        instruction = target_instruction(Opcode::Constant, user.location);
        instruction.operands.push_back(argument_constant(id, piece, promoted.mode));
    } else {
        instruction = target_instruction(piece.promotion == AbiExtensionKind::Sign ? Opcode::Sext : Opcode::Zext,
                                         user.location);
        instruction.operands.push_back(register_operand(value));
        instruction.uses.push_back(value);
    }
    instruction.defs.push_back(promoted);
    instruction.inline_site = user.inline_site;
    code.push_back(std::move(instruction));
    return promoted;
}

// A call passes each argument that its ABI model promotes extended,
// also one that the model places beside manual endpoints.
void MachineLowerer::promote_call_arguments(const mir::ManagedValue& value,
                            machine::Instruction& call,
                            const std::optional<SignatureLayout>& layout,
                            std::vector<machine::Instruction>& code) {
    if (call.operands.size() != value.call_arguments.size() + 1U) return;
    std::vector<ValuePiece> pieces(value.call_arguments.size());
    const auto* manual = manual_plans_.find(call.direct_callee, call.call_signature);
    if (manual && !layout) {
        for (const auto& parameter : manual->parameters) {
            if (parameter.mode != ParameterMode::In ||
                parameter.parameter_index >= pieces.size()) {
                continue;
            }
            auto& piece = pieces[parameter.parameter_index];
            piece.promotion = parameter.input.promotion;
            piece.carrier_bits = parameter.input.carrier_bits;
        }
    } else {
        if (!layout ||
            layout->call.arguments.size() != value.call_arguments.size()) {
            return;
        }
        for (std::size_t index = 0; index < pieces.size(); ++index) {
            const auto& assignment = layout->call.arguments[index];
            if (!assignment.indirect && assignment.pieces.size() == 1) {
                pieces[index] = assignment.pieces.front();
            }
        }
    }
    for (std::size_t index = 0; index < value.call_arguments.size();
         ++index) {
        const auto& argument = value.call_arguments[index];
        if (!argument.value || argument.native_piece_count) continue;
        call.operands[index + 1U] = register_operand(
            promote(*argument.value, pieces[index], call, code));
    }
    call.uses.clear();
    for (const auto& operand : call.operands) {
        if (const auto* source =
                std::get_if<machine::RegisterOperand>(&operand)) {
            call.uses.push_back(source->value);
        }
    }
}

bool MachineLowerer::undefined(mir::ValueId id) const {
    return source_->values[id.value].kind == mir::ValueKind::Undefined;
}

// A return passes a result that its ABI model promotes extended; after
// a tail call the callee's own result stays.
void MachineLowerer::promote_result(const mir::ManagedTerminator& terminator,
                    machine::Instruction& result,
                    std::vector<machine::Instruction>& code) {
    if (terminator.kind != mir::TerminatorKind::Return ||
        !terminator.value || terminator.in_memory || undefined(*terminator.value) ||
        (!code.empty() && code.back().must_tail) ||
        manual_plans_.find(current_.source) ||
        dynamic_plans_.find(current_.source)) {
        return;
    }
    const auto assignment = classify_function_result(
        hir_, hir_.function(current_.source), subtarget_);
    if (!assignment || !*assignment || assignment->indirect ||
        assignment->pieces.size() != 1) {
        return;
    }
    const auto promoted = promote(*terminator.value,
                                  assignment->pieces.front(), result, code);
    result.uses = {promoted};
    result.operands = {register_operand(promoted)};
}

// A parameter or call result whose ABI piece its sender promotes
// arrives extended to its carrier: `instruction` then defines the
// carrier and the narrow value is the truncation returned, which
// fold_promoted_extensions() relies on. The truncation is free only in
// the carrier's register, so values in frame homes keep their form.
// Manual and dynamic boundaries promote nothing, and a musttail call
// keeps its form.
std::optional<machine::Instruction> MachineLowerer::receive_promoted(
    const mir::ManagedValue& value, machine::Instruction& instruction,
    const std::optional<SignatureLayout>& layout) {
    if ((value.kind != mir::ValueKind::Parameter &&
         value.kind != mir::ValueKind::Call) ||
        !options_.machine_combine || instruction.defs.size() != 1 ||
        !allocates_registers()) {
        return std::nullopt;
    }
    const ValuePiece* piece = nullptr;
    if (value.kind == mir::ValueKind::Parameter) {
        if (!own_layout_ || manual_plans_.find(current_.source) ||
            value.parameter_byte_offset ||
            value.parameter_address || value.parameter_memory ||
            value.parameter_index >= own_layout_->call.arguments.size()) {
            return std::nullopt;
        }
        const auto& argument =
            own_layout_->call.arguments[value.parameter_index];
        if (argument.indirect || argument.pieces.size() != 1) {
            return std::nullopt;
        }
        piece = &argument.pieces.front();
    } else {
        if (instruction.must_tail || instruction.result_slot ||
            !layout || layout->results.size() != 1 || layout->results.front().indirect ||
            layout->results.front().pieces.size() != 1) {
            return std::nullopt;
        }
        piece = &layout->results.front().pieces.front();
    }
    const auto narrow = instruction.defs.front();
    if (piece->promotion == AbiExtensionKind::None ||
        narrow.kind != machine::RegisterKind::Virtual ||
        current_.virtual_register_classes[narrow.id] !=
            machine::VirtualRegisterClass::Integer ||
        piece->value_bits != narrow.mode.bits ||
        piece->carrier_bits <= narrow.mode.bits || piece->carrier_bits > 64) {
        return std::nullopt;
    }
    const auto carrier =
        integer_temporary({piece->carrier_bits}, value.location);
    instruction.defs.front() = carrier;
    promoted_[narrow.id] = {carrier, piece->promotion};
    auto truncation = target_instruction(Opcode::Trunc, value.location);
    truncation.operands.push_back(register_operand(carrier));
    truncation.uses.push_back(carrier);
    truncation.defs.push_back(narrow);
    truncation.inline_site = value.inline_site;
    return truncation;
}

// The function's own result, by its dynamic plan or its ABI model; a
// manual plan places its outputs itself.
std::optional<ReturnAssignment> MachineLowerer::own_result() const {
    const auto& entity = hir_.function(current_.source);
    if (manual_plans_.find(current_.source) || is_void(hir_, entity.result_type)) {
        return std::nullopt;
    }
    if (const auto* dynamic = dynamic_plans_.find(current_.source);
        dynamic && dynamic->result) {
        return dynamic->result;
    }
    return classify_function_result(hir_, entity, subtarget_);
}

bool MachineLowerer::scalar_boundary_type(hir::TypeId type) const {
    return !is_aggregate(hir_, type) && !is_vector(hir_, type) &&
           type_bits(hir_, type) <= 64;
}

// A short vector has an exact-width carrier at every memory and ABI
// boundary. Only lane operations see a full XMM value. The low views
// coalesce like the two-single view used by straight-line packing.
std::optional<machine::Instruction> MachineLowerer::select_short_vectors(
    const mir::ManagedValue& value, machine::Instruction& op,
    std::vector<machine::Instruction>& before) {
    using K = mir::ValueKind;
    if (value.kind != K::Binary && value.kind != K::Unary && value.kind != K::Splat &&
        value.kind != K::Cast && value.kind != K::ExtractElement && value.kind != K::InsertElement &&
        value.kind != K::Select)
        return std::nullopt;
    const bool small = short_vector(value.type);
    const bool from_small = !value.operands.empty() &&
        short_vector(source_->values[value.operands[0].value].type);
    if (!small && !from_small) return std::nullopt;
    // A selected half already defines the low 64 bits. Its immediate
    // selects the half and carries no lane metadata.
    if (op.opcode == Opcode::VwordHalf) return std::nullopt;
    const auto transfer = [&](machine::Register from, machine::Register to, hir::TypeId type) {
        auto view = target_instruction(Opcode::Vcast, value.location);
        view.inline_site = value.inline_site;
        view.uses = {from};
        view.operands = {register_operand(from), vector_metadata(type)};
        const auto clear_high = [&] {
            if (value.kind != K::Binary || (value.binary != mir::BinaryOperation::Add &&
                value.binary != mir::BinaryOperation::Subtract && value.binary != mir::BinaryOperation::Multiply))
                return false;
            // MOVQ and scalar SSE memory loads clear the high lanes.
            // Zero is safe for both operands of these operations.
            for (auto id : value.operands) {
                const auto* input = &source_->values[id.value];
                if (input->kind == K::Cast && input->cast == mir::CastOperation::Reinterpret)
                    input = &source_->values[input->operands.front().value];
                if (input->kind != K::PointerLoad && input->kind != K::IndexedLoad &&
                    input->kind != K::GlobalLoad) return false;
            }
            return true;
        };
        // Packed integer conversion can raise inexact for arbitrary
        // high integers. Give it the same replicated lanes as FP.
        if (value.kind == K::Cast && op.opcode == Opcode::VpermuteLanes)
            std::get<machine::ImmediateOperand>(view.operands.back()).high |= 1ULL << 32U;
        if (value.kind == K::ExtractElement || value.kind == K::InsertElement || clear_high() ||
            (value.kind == K::Cast && op.opcode == Opcode::Vcast) ||
            value.kind == K::Select || (value.kind == K::Unary && value.unary == mir::UnaryOperation::Negate))
            std::get<machine::ImmediateOperand>(view.operands.back()).high &= ~(1ULL << 32U);
        view.defs = {to};
        if (from.mode.bits == 16 || to.mode.bits == 16)
            append_fixed_clobber(view, "rax", machine::i64);
        return view;
    };
    if (op.opcode == Opcode::Vcast && (op.operands.size() == 2 ||
        (small && from_small && value.cast == mir::CastOperation::Reinterpret))) {
        op.operands.resize(1);
        op.opcode = op.defs.front().mode.bits == 16 ? Opcode::Reinterpret : Opcode::Freinterpret;
        return std::nullopt;
    }
    if (op.opcode == Opcode::Vcast && packed_word_extension(op, current_, subtarget_, options_))
        return std::nullopt;
    const auto temporary = [&] {
        return scalar_temporary(machine::i128, value.location, machine::VirtualRegisterClass::Vector);
    };
    for (const auto id : value.operands) {
        const auto type = source_->values[id.value].type;
        if (!short_vector(type)) continue;
        const auto source = reg(id);
        if (std::ranges::find(op.uses, source) == op.uses.end()) continue;
        const auto dest = temporary();
        before.push_back(transfer(source, dest, type));
        std::ranges::replace(op.uses, source, dest);
        for (auto& operand : op.operands)
            if (auto* r = std::get_if<machine::RegisterOperand>(&operand); r && r->value == source)
                r->value = dest;
    }
    if (!small) return std::nullopt;
    if (op.opcode == Opcode::Vconstant) {
        const auto lanes = op.operands.size() - 1;
        auto metadata = op.operands.back();
        op.operands.pop_back();
        const auto count = lanes * 128 / type_bits(hir_, value.type);
        for (unsigned i = 0; op.operands.size() < count; ++i) {
            const auto next = op.operands[i % lanes];
            op.operands.push_back(next);
        }
        op.operands.push_back(metadata);
    }
    const auto target = op.defs.front();
    op.defs.front() = temporary();
    const bool pair_product = op.opcode == Opcode::Vmul && target.mode.bits == 64 &&
        vector_shape(op).element_bits == 32 && !vector_shape(op).floating &&
        !subtarget_.has_feature(Feature::Sse41);
    if (!pair_product && op.opcode != Opcode::Vcast && op.opcode != Opcode::Vudiv &&
        op.opcode != Opcode::Vsrem && op.opcode != Opcode::Vurem &&
        (op.opcode != Opcode::Vsdiv || vector_is_floating(hir_, value.type))) {
        auto& shape = std::get<machine::ImmediateOperand>(op.operands.back());
        shape.high = (shape.high & ~0xffffffffULL) | (128 / shape.value);
    }
    return transfer(op.defs.front(), target, value.type);
}

bool MachineLowerer::register_boundary_type(hir::TypeId type) const {
    if (!is_vector(hir_, type)) return scalar_boundary_type(type);
    const auto bits = type_bits(hir_, type);
    return bits == 32 || bits == 64 || bits == 128 ||
           (bits == 256 && subtarget_.has_feature(Feature::Avx)) ||
           (bits == 512 && subtarget_.has_feature(Feature::Avx512f));
}

// One whole scalar or vector in a low register view.
std::optional<machine::Register> MachineLowerer::scalar_endpoint(
    const ValuePiece& piece, machine::Register value) const {
    if (piece.location.kind != LocationKind::Register ||
        value.kind != machine::RegisterKind::Virtual) return std::nullopt;
    const auto* view = find_register_view(piece.location.reg);
    if (!view || view->bit_offset != 0 ||
        (view->register_class != RegisterClass::integer &&
         view->register_class != RegisterClass::simd)) return std::nullopt;
    const bool extended = view->register_class == RegisterClass::integer &&
        piece.extension != AbiExtensionKind::None && view->bits >= piece.carrier_bits;
    if (value.mode.bits > (extended ? 64U : view->bits)) return std::nullopt;
    const auto bank = current_.virtual_register_classes[value.id];
    if (bank == machine::VirtualRegisterClass::Vector) {
        if (view->register_class != RegisterClass::simd || piece.value_bits != value.mode.bits ||
            view->storage_id >= 32) return std::nullopt;
        return machine::Register::physical_register({view->storage_id}, value.mode);
    }
    if (bank != machine::VirtualRegisterClass::Integer &&
        bank != machine::VirtualRegisterClass::Floating) return std::nullopt;
    const bool floating = bank == machine::VirtualRegisterClass::Floating;
    const bool same_bank = floating == (view->register_class == RegisterClass::simd);
    if (!same_bank && value.mode.bits != 32 && value.mode.bits != 64)
        return std::nullopt;
    return machine::Register::physical_register({view->storage_id}, value.mode);
}

machine::Instruction MachineLowerer::boundary_copy(
    machine::Register target, machine::Register source,
    const machine::Instruction& boundary, bool abi_transport) {
    machine::Instruction copy;
    copy.kind = machine::InstructionKind::Copy;
    copy.location = boundary.location;
    copy.inline_site = boundary.inline_site;
    copy.defs = {target};
    copy.uses = {source};
    if (abi_transport) for (auto reg : {target, source}) {
        if (reg.kind == machine::RegisterKind::Physical)
            copy.abi_copy_endpoints.push_back({reg.id});
    }
    return copy;
}

MachineLowerer::BoundaryAddress MachineLowerer::frame_address(machine::StackSlotId slot) {
    return {stack_operand(slot, machine::i8)};
}

MachineLowerer::BoundaryAddress MachineLowerer::boundary_snapshot(unsigned bits, SourceLocation location) {
    machine::StackSlot snapshot;
    snapshot.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
    snapshot.location = location;
    snapshot.size = (bits + 7U) / 8U;
    snapshot.alignment = 8;
    const auto address = frame_address(snapshot.id);
    current_.stack_slots.push_back(std::move(snapshot));
    return address;
}

MachineLowerer::BoundaryAddress MachineLowerer::abi_stack(machine::AbiStackArea area, std::size_t offset) {
    return {machine::AbiStackOperand{area, static_cast<std::uint32_t>(offset)}};
}

MachineLowerer::BoundaryAddress MachineLowerer::value_home(machine::Register value) {
    return {register_operand(value), 0, true};
}

MachineLowerer::BoundaryAddress MachineLowerer::value_address(machine::Register value) {
    if (current_.virtual_register_classes[value.id] ==
        machine::VirtualRegisterClass::Memory)
        return value_home(value);
    return {register_operand(value)};
}

unsigned MachineLowerer::boundary_capacity(const BoundaryAddress& address) const {
    auto extent = address.extent;
    auto offset = address.offset;
    if (const auto* slot = std::get_if<machine::StackSlotOperand>(&address.base)) {
        extent = current_.stack_slots[slot->slot.value].size;
        offset += slot->offset;
    } else if (address.value_home) {
        extent = mode_bytes(std::get<machine::RegisterOperand>(address.base).value.mode);
    }
    return offset >= 0 && static_cast<std::uint64_t>(offset) < extent
        ? extent - static_cast<unsigned>(offset) : 0;
}

machine::Instruction MachineLowerer::manual_memory_copy(
    const machine::Instruction& boundary, BoundaryAddress source,
    BoundaryAddress destination, unsigned bits) {
    if (bits == 80 && boundary_capacity(source) >= 16 &&
        boundary_capacity(destination) >= 16)
        bits = 128;
    return boundary_memory_copy(boundary, source, destination, bits);
}

machine::Register MachineLowerer::record_piece_extension(machine::Register carrier, const ValuePiece& piece,
                                         const machine::Instruction& boundary,
                                         std::vector<machine::Instruction>& code) {
    const auto extend = [&](AbiExtensionKind kind, unsigned bits) {
        if (kind == AbiExtensionKind::None || bits <= carrier.mode.bits) return;
        auto step = target_instruction(kind == AbiExtensionKind::Sign ? Opcode::Sext : Opcode::Zext,
                                       boundary.location);
        step.inline_site = boundary.inline_site;
        step.uses = {carrier};
        step.operands = {register_operand(carrier)};
        carrier = integer_temporary({static_cast<std::uint16_t>(bits)}, boundary.location);
        step.defs = {carrier};
        code.push_back(std::move(step));
    };
    if ((!std::has_single_bit(piece.value_bits) || !std::has_single_bit(piece.carrier_bits)) &&
        (piece.extension != AbiExtensionKind::None || piece.promotion != AbiExtensionKind::None)) {
        // The packed image is zero above the payload. Extend from the
        // model's exact sign bit, which may be inside a machine word.
        const auto fill = [&](unsigned bits, bool sign) {
            if (bits == 64) return;
            extend(AbiExtensionKind::Zero, 64);
            for (const auto opcode : {Opcode::ShlImm, sign ? Opcode::ShrSImm : Opcode::ShrUImm}) {
                auto step = target_instruction(opcode, boundary.location);
                step.inline_site = boundary.inline_site;
                step.uses = {carrier};
                step.operands = {register_operand(carrier), immediate_operand(64U - bits, 0, machine::i64)};
                carrier = integer_temporary(machine::i64, boundary.location);
                step.defs = {carrier};
                code.push_back(std::move(step));
            }
        };
        if (piece.promotion == AbiExtensionKind::Sign) {
            fill(piece.value_bits, true);
            if (piece.extension == AbiExtensionKind::Zero) fill(piece.carrier_bits, false);
        } else if (piece.extension == AbiExtensionKind::Sign && piece.value_bits == piece.carrier_bits) {
            fill(piece.carrier_bits, true);
        } else if (piece.extension != AbiExtensionKind::None) {
            extend(AbiExtensionKind::Zero, 64);
        } else if (piece.promotion == AbiExtensionKind::Zero) {
            extend(AbiExtensionKind::Zero, std::bit_ceil(piece.carrier_bits));
        }
        return carrier;
    }
    if (piece.extension == AbiExtensionKind::None) {
        extend(piece.promotion, piece.carrier_bits);
    } else if (piece.value_bits == piece.carrier_bits) {
        extend(piece.extension, 64);
    } else if (piece.promotion == AbiExtensionKind::Sign && piece.extension == AbiExtensionKind::Zero) {
        extend(piece.promotion, piece.carrier_bits);
        extend(piece.extension, 64);
    } else {
        // The only defined sign below the upper extension
        // is the one supplied by sign promotion.
        extend(piece.promotion == AbiExtensionKind::Sign ? AbiExtensionKind::Sign : AbiExtensionKind::Zero, 64);
    }
    return carrier;
}

machine::IntegerMode MachineLowerer::piece_mode(const ValuePiece& piece) {
    return {static_cast<std::uint16_t>(piece.value_bits == 80 ? 80 :
        std::bit_ceil((piece.value_bits + 7U) / 8U) * 8U)};
}

bool MachineLowerer::selectable_register_piece(const ValuePiece& piece) const {
    if (piece.location.kind != LocationKind::Register ||
        piece.value_bits == 0 || piece.value_bit_offset % 8U != 0)
        return false;
    const auto* view = find_register_view(piece.location.reg);
    if (!view) return false;
    switch (view->register_class) {
    case RegisterClass::integer:
        return piece.value_bits <= view->bits &&
            (view->bit_offset == 0 || (view->bit_offset == 8 && piece.value_bits == 8));
    case RegisterClass::simd:
        return piece.value_bits >= 8 && piece.value_bits <= view->bits &&
               std::has_single_bit(piece.value_bits);
    case RegisterClass::x87:
        return piece.value_bits == 80;
    case RegisterClass::mask:
        return subtarget_.has_feature(Feature::Avx512f) &&
            (piece.value_bits == 16 ||
             (piece.value_bits == 8 && subtarget_.has_feature(Feature::Avx512dq)) ||
             ((piece.value_bits == 32 || piece.value_bits == 64) &&
              subtarget_.has_feature(Feature::Avx512bw)));
    }
    return false;
}

machine::Register MachineLowerer::piece_endpoint(const ValuePiece& piece,
                                        machine::IntegerMode mode) {
    return machine::Register::physical_register(
        {find_register_view(piece.location.reg)->storage_id}, mode);
}

machine::Instruction MachineLowerer::boundary_access(
    const machine::Instruction& boundary, BoundaryAddress address,
    machine::Register reg, unsigned bits, bool load,
    const ValuePiece* piece) {
    auto access = target_instruction(load ? Opcode::AbiLoad : Opcode::AbiStore,
                                     boundary.location);
    access.inline_site = boundary.inline_site;
    add_boundary_address(access, std::move(address), "r11", load);
    access.operands.push_back(immediate_operand(bits, 0, machine::i32));
    if (piece) {
        if (reg.kind == machine::RegisterKind::Physical) access.abi_copy_endpoints.push_back({reg.id});
        const auto view = *machine_register_view_id(find_register_view(piece->location.reg));
        access.operands.push_back(immediate_operand(view.value, 0, machine::i16));
        if (load && (piece->extension != AbiExtensionKind::None ||
                     piece->promotion != AbiExtensionKind::None)) {
            access.operands.push_back(immediate_operand(piece->carrier_bits, 0, machine::i16));
            access.operands.push_back(immediate_operand(
                static_cast<unsigned>(piece->extension), 0, machine::i8));
            access.operands.push_back(immediate_operand(
                static_cast<unsigned>(piece->promotion), 0, machine::i8));
            access.clobbers.push_back(
                machine::Register::physical_register(flags_storage, machine::i64));
        }
    }
    if (load) access.defs.push_back(reg);
    else access.uses.push_back(reg);
    access.may_load = load;
    access.may_store = !load;
    // A fixed write must stay after the previous emitter scratch users.
    access.has_side_effects = !load || reg.kind == machine::RegisterKind::Physical;
    const bool odd = bits < 80 && !std::has_single_bit((bits + 7U) / 8U);
    if (odd) {
        access.clobbers.push_back(
            machine::Register::physical_register(flags_storage, machine::i64));
        if (!load && reg.kind == machine::RegisterKind::Physical)
            access.clobbers.push_back(reg);
    }
    if (reg.kind == machine::RegisterKind::Virtual ||
        (piece && bits < 32 && find_register_view(piece->location.reg)->register_class == RegisterClass::simd))
        append_fixed_clobber(access, "rax", machine::i64);
    if (load && odd) {
        if (const auto* pointer = std::get_if<machine::RegisterOperand>(&access.operands[0]);
            pointer && !std::get<machine::ImmediateOperand>(access.operands[2]).value) {
            append_fixed_clobber(access, "r11", machine::i64);
            append_fixed_clobber(access, "r10", machine::i64);
        }
    }
    return access;
}

void MachineLowerer::add_boundary_address(machine::Instruction& access,
                          BoundaryAddress address, std::string_view scratch,
                          bool reads_owner) {
    if (const auto* base = std::get_if<machine::RegisterOperand>(&address.base)) {
        if (!address.value_home || reads_owner) access.uses.push_back(base->value);
        if (!address.value_home && base->value.kind == machine::RegisterKind::Virtual)
            append_fixed_clobber(access, scratch, machine::i64);
    }
    if (const auto* stack = std::get_if<machine::AbiStackOperand>(&address.base);
        stack && stack->area == machine::AbiStackArea::Outgoing) {
        access.uses.push_back(machine::Register::physical_register(
            {find_register_view("rsp")->storage_id}, machine::i64));
    }
    access.operands.push_back(std::move(address.base));
    access.operands.push_back(immediate_operand(
        static_cast<std::uint64_t>(address.offset), 0, machine::i64, true));
    access.operands.push_back(immediate_operand(address.value_home, 0, machine::i8));
}

machine::Instruction MachineLowerer::boundary_address(const machine::Instruction& boundary,
                                       BoundaryAddress address, machine::Register target) {
    auto operation = target_instruction(Opcode::AbiAddress, boundary.location);
    operation.inline_site = boundary.inline_site;
    // Passing the address of an indirect result takes its home before
    // the call defines its contents. An indirect argument reads them.
    const auto* base = std::get_if<machine::RegisterOperand>(&address.base);
    const bool output = address.value_home && base &&
        std::ranges::find(boundary.defs, base->value) != boundary.defs.end();
    add_boundary_address(operation, std::move(address), "r11", !output);
    if (target.kind == machine::RegisterKind::Virtual)
        append_fixed_clobber(operation, "rax", machine::i64);
    else
        operation.has_side_effects = true;
    operation.defs = {target};
    return operation;
}

machine::Register MachineLowerer::take_boundary_address(
    const machine::Instruction& boundary, BoundaryAddress address,
    std::vector<machine::Instruction>& code) {
    if (!address.value_home && address.offset == 0) {
        if (const auto* base = std::get_if<machine::RegisterOperand>(&address.base))
            return base->value;
    }
    const auto target = integer_temporary(machine::i64, boundary.location);
    code.push_back(boundary_address(boundary, address, target));
    return target;
}

void MachineLowerer::declare_record_copy_loop(machine::Instruction& instruction, unsigned bytes) {
    if (bytes <= large_record_copy_threshold) return;
    for (const auto* name : {"r8", "r9", "rax", "rdx"})
        append_fixed_clobber(instruction, name, machine::i64);
    append_fixed_clobber(instruction, "xmm0", machine::i128);
    instruction.clobbers.push_back(
        machine::Register::physical_register(flags_storage, machine::i64));
}

machine::Instruction MachineLowerer::boundary_memory_copy(
    const machine::Instruction& boundary, BoundaryAddress source,
    BoundaryAddress target, unsigned bits, bool extended_float) {
    const bool x87 = extended_float && bits == 80;
    auto copy = target_instruction(Opcode::AbiMemoryCopy, boundary.location);
    copy.inline_site = boundary.inline_site;
    add_boundary_address(copy, std::move(source), "r11");
    add_boundary_address(copy, std::move(target), "r10", false);
    const auto bytes = (bits + 7U) / 8U;
    declare_record_copy_loop(copy, bytes);
    copy.operands.push_back(immediate_operand(bytes, 0, machine::i32));
    if (x87) {
        copy.operands.push_back(immediate_operand(1, 0, machine::i8));
        append_fixed_clobber(copy, "st0", {80});
    } else {
        if (bytes >= 16) append_fixed_clobber(copy, "xmm0", {128});
        if (bytes % 16 != 0) append_fixed_clobber(copy, "rax", machine::i64);
    }
    copy.may_load = copy.may_store = copy.has_side_effects = true;
    return copy;
}

bool MachineLowerer::selectable_storage_pieces(const std::vector<ValuePiece>& pieces,
                               bool indirect) const {
    return std::ranges::all_of(pieces, [&](const ValuePiece& piece) {
        return piece.value_bit_offset % 8U == 0 &&
            (piece.location.kind == LocationKind::Stack || selectable_register_piece(piece)) &&
            (!indirect || ((piece.value_bits == 32 || piece.value_bits == 64) &&
                           piece.indirect_value_bits != 0));
    });
}

machine::Register MachineLowerer::receive_pointer(
    const machine::Instruction& boundary, BoundaryAddress home,
    std::vector<machine::Instruction>& code, unsigned bits) {
    const auto pointer = integer_temporary(machine::i64, boundary.location);
    code.push_back(boundary_access(boundary, std::move(home), pointer, bits, true));
    return pointer;
}

bool MachineLowerer::fixed_piece_access(const ValuePiece& piece) {
    const auto* view = find_register_view(piece.location.reg);
    return piece.value_bits > 64 || view->bit_offset != 0 ||
        view->register_class == RegisterClass::mask ||
        piece.extension != AbiExtensionKind::None ||
        piece.promotion != AbiExtensionKind::None;
}

std::optional<machine::StackSlotId> MachineLowerer::hidden_result_home(std::size_t index) const {
    const auto name = indirect_result_home_name(index);
    const auto found = std::ranges::find(current_.stack_slots, name,
                                        &machine::StackSlot::name);
    if (found == current_.stack_slots.end()) return std::nullopt;
    return found->id;
}

bool MachineLowerer::select_storage_parameter(const mir::ManagedValue& value,
                             const machine::Instruction& parameter,
                             std::vector<machine::Instruction>& code) {
    if (!explicit_entry_) return false;
    const auto& type = hir_.function(current_.source).parameters[value.parameter_index].type;
    const auto& argument = entry_arguments()->arguments[value.parameter_index];
    if (!selectable_storage_pieces(argument.pieces, argument.indirect)) return false;
    const auto first = code.size();
    const bool x87 = argument.value.mode.kind == ScalarKind::Floating &&
                     argument.value.mode.bits == 80;
    const auto capture_pointer = [&](const ValuePiece& piece, machine::Register target) {
        if (piece.location.kind == LocationKind::Stack) {
            code.push_back(boundary_access(parameter,
                abi_stack(machine::AbiStackArea::Incoming, piece.location.stack_offset),
                target, piece.value_bits, true));
        } else if (piece.value_bits == 64) {
            code.push_back(boundary_copy(target, piece_endpoint(piece, target.mode), parameter));
        } else {
            const auto home = boundary_snapshot(piece.value_bits, parameter.location);
            code.push_back(boundary_access(parameter, home,
                piece_endpoint(piece, piece_mode(piece)), piece.value_bits, false, &piece));
            code.push_back(boundary_access(parameter, home, target, piece.value_bits, true));
        }
    };
    if (value.parameter_byte_offset) {
        const auto offset = *value.parameter_byte_offset;
        const auto* piece = record_parameter_piece(argument.pieces, offset, 1, nullptr,
                                                   value.location);
        if (!piece || argument.indirect) return false;
        const auto target = parameter.defs.front();
        const auto delta = offset - piece->value_bit_offset / 8U;
        if (piece->location.kind == LocationKind::Register) {
            if (delta != 0) return false;
            const auto* view = find_register_view(piece->location.reg);
            const bool whole_vector = view->register_class == RegisterClass::simd &&
                view->bits >= 128 && target.mode.bits == 128 && piece->value_bits == 128;
            if ((target.mode.bits > 64 && !whole_vector) || view->bit_offset != 0 ||
                view->register_class == RegisterClass::mask) {
                code.push_back(boundary_access(parameter, value_home(target),
                    piece_endpoint(*piece, piece_mode(*piece)), piece->value_bits, false, piece));
                code.back().defs = parameter.defs;
            } else {
                code.push_back(boundary_copy(target, piece_endpoint(*piece, target.mode),
                                             parameter));
            }
        } else {
            const auto bits = std::min<unsigned>(target.mode.bits, piece->value_bits - delta * 8U);
            if (bits >= 128 && bits == target.mode.bits && is_vector(hir_, value.type)) {
                auto load = parameter;
                load.opcode = Opcode::IncomingLoad;
                load.operands = {immediate_operand(piece->location.stack_offset + delta, 0, machine::i64)};
                load.may_load = true;
                load.may_be_unaligned = argument.stack_alignment < 16;
                code.push_back(std::move(load));
            } else {
                code.push_back(boundary_access(parameter,
                    abi_stack(machine::AbiStackArea::Incoming, piece->location.stack_offset + delta),
                    target, bits, true));
            }
        }
        code.back().parameter_byte_offset = value.parameter_byte_offset;
        code.back().parameter_memory = value.parameter_memory;
    } else if (value.parameter_address) {
        const auto& piece = argument.pieces.front();
        if (argument.indirect) capture_pointer(piece, parameter.defs.front());
        else code.push_back(boundary_address(parameter,
            abi_stack(machine::AbiStackArea::Incoming, piece.location.stack_offset),
            parameter.defs.front()));
        code.back().parameter_address = true;
    } else {
        if (!parameter.parameter_slot &&
            (parameter.defs.empty() || (is_aggregate(hir_, type) &&
                                        !is_aggregate(hir_, value.type) &&
                                        argument.pieces.size() <= 1))) return false;
        const auto address = parameter.parameter_slot
            ? frame_address(*parameter.parameter_slot)
            : value_home(parameter.defs.front());
        for (const auto& piece : argument.pieces) {
            auto destination = address;
            destination.offset += piece.value_bit_offset / 8U;
            if (argument.indirect) {
                // A stack channel can be loaded into the address scratch
                // immediately before dereferencing it.
                const auto pointer = piece.location.kind == LocationKind::Stack
                    ? machine::Register::physical_register(
                          {temps_.unit(find_register_view("r11")->storage_id)}, machine::i64)
                    : integer_temporary(machine::i64, value.location);
                capture_pointer(piece, pointer);
                code.push_back(boundary_memory_copy(parameter, {register_operand(pointer)},
                                                    destination, piece.indirect_value_bits, x87));
            } else if (piece.location.kind == LocationKind::Register) {
                code.push_back(boundary_access(parameter, destination,
                    piece_endpoint(piece, piece_mode(piece)), piece.value_bits, false, &piece));
            } else {
                code.push_back(boundary_memory_copy(parameter,
                    abi_stack(machine::AbiStackArea::Incoming, piece.location.stack_offset),
                    destination, piece.value_bits, x87));
            }
        }
        if (!parameter.parameter_slot && !argument.pieces.empty())
            code.back().defs = parameter.defs;
    }
    if (!value.parameter_memory) {
        for (std::size_t index = first; index < code.size(); ++index)
            code[index].source_parameter = value.parameter_index;
    }
    return true;
}

const CallLayout* MachineLowerer::entry_arguments() const {
    if (const auto* plan = dynamic_plans_.find(current_.source))
        return &plan->call;
    return own_layout_ ? &own_layout_->call : nullptr;
}

bool MachineLowerer::explicit_entry() const {
    return entry_arguments() && !manual_plans_.find(current_.source);
}

bool MachineLowerer::vector_parameter(const machine::Instruction& op) const {
    return op.source_parameter && own_layout_ &&
           *op.source_parameter < own_layout_->call.arguments.size() &&
           own_layout_->call.arguments[*op.source_parameter].value.mode.kind == ScalarKind::Vector;
}

void MachineLowerer::select_parameter(const mir::ManagedValue& value,
                      machine::Instruction& instruction) {
    if (!explicit_entry_ || instruction.defs.size() != 1 ||
        !register_boundary_type(value.type) || value.parameter_byte_offset ||
        value.parameter_memory || value.parameter_address) return;
    const auto& argument = entry_arguments()->arguments[value.parameter_index];
    if (argument.indirect || argument.pieces.size() != 1) return;
    const auto& piece = argument.pieces.front();
    const auto target = instruction.defs.front();
    if (piece.value_bit_offset != 0 || target.mode.bits > piece.carrier_bits)
        return;
    if (piece.location.kind == LocationKind::Stack) {
        instruction.opcode = Opcode::IncomingLoad;
        instruction.may_be_unaligned = is_vector(hir_, value.type) && argument.stack_alignment < 16;
        instruction.operands = {immediate_operand(piece.location.stack_offset,
                                                   0, machine::i64)};
        instruction.may_load = true;
    } else if (const auto endpoint = scalar_endpoint(piece, target)) {
        instruction = boundary_copy(target, *endpoint, instruction);
    } else {
        return;
    }
    instruction.source_parameter = value.parameter_index;
}

std::optional<machine::Instruction> MachineLowerer::select_call_result(
    const mir::ManagedValue& value, machine::Instruction& call,
    const std::optional<SignatureLayout>& layout) {
    if (call.defs.size() != 1 || call.must_tail || call.result_slot ||
        !register_boundary_type(value.type))
        return std::nullopt;
    if (!layout || layout->results.size() != 1) return std::nullopt;
    const auto& result = layout->results.front();
    if (result.indirect || result.stack_size != 0 || result.pieces.size() != 1)
        return std::nullopt;
    const auto& piece = result.pieces.front();
    const auto target = call.defs.front();
    if (piece.value_bit_offset != 0 || target.mode.bits > piece.carrier_bits)
        return std::nullopt;
    const auto endpoint = scalar_endpoint(piece, target);
    if (!endpoint) return std::nullopt;
    call.defs = {*endpoint};
    return boundary_copy(target, *endpoint, call);
}

bool MachineLowerer::selectable_storage_result(const machine::Instruction& call,
                              const ReturnAssignment& result) const {
    return selectable_storage_pieces(result.pieces, result.indirect) &&
        (!result.pieces.empty() || call.result_slot) &&
        (call.result_slot || (call.defs.size() == 1 &&
         call.defs.front().kind == machine::RegisterKind::Virtual));
}

MachineLowerer::BoundaryAddress MachineLowerer::delivery_address(const machine::Instruction& call,
                                 std::vector<machine::Instruction>& code) {
    if (!call.result_slot) return value_home(call.defs.front());
    auto address = frame_address(*call.result_slot);
    if (call.result_slot == result_pointer_home_)
        return {register_operand(receive_pointer(call, address, code,
            own_result()->pieces.front().value_bits))};
    return address;
}

void MachineLowerer::select_storage_call_result(machine::Instruction& call,
                               const ReturnAssignment& result,
                               std::vector<machine::Instruction>& code) {
    if (result.indirect) {
        if (call.result_slot && call.result_slot == result_pointer_home_ && call.fixed_arguments) {
            const auto own = own_result();
            call.forwards_result = own && compatible_tail_result(*own, result, same_tail_register,
                [](const auto& a, const auto& b) { return same_tail_piece(a, b, same_tail_register); }, true);
        }
        if (!result.indirect_result_reg.empty()) {
            const auto* view = find_register_view(result.indirect_result_reg);
            call.defs.push_back(machine::Register::physical_register(
                {view->storage_id}, machine::i64));
        }
        call.result_slot.reset();
        return;
    }
    const auto* manual = manual_plans_.find(call.direct_callee, call.call_signature);
    if (manual && manual->x87.result) {
        const auto home = delivery_address(call, code);
        auto pop = manual_x87_access(call, home, manual->result.type, 1, false);
        if (!call.result_slot) pop.defs = call.defs;
        call.defs = {x87_endpoint(0)};
        call.result_slot.reset();
        code.push_back(std::move(pop));
        return;
    }
    if (x87_results(result.pieces)) {
        const auto home = delivery_address(call, code);
        const auto outputs = call.defs;
        call.defs.clear();
        unsigned depth = static_cast<unsigned>(result.pieces.size());
        for (const auto& piece : result.pieces) {
            auto to = home;
            to.offset += piece.value_bit_offset / 8U;
            call.defs.push_back(piece_endpoint(piece, {80}));
            code.push_back(manual_x87_access(call, to, *hir_.builtin(BuiltinType::F80), depth--, false));
        }
        if (!call.result_slot) code.back().defs = outputs;
        call.result_slot.reset();
        return;
    }
    const bool x87 = result.mode.kind == ScalarKind::Floating && result.mode.bits == 80;
    const bool pointer_delivery = call.result_slot && call.result_slot == result_pointer_home_;
    if (!pointer_delivery) {
        const auto home = delivery_address(call, code);
        const auto target = !call.result_slot ? std::optional{call.defs.front()} : std::nullopt;
        if (target) call.defs.clear();
        for (const auto& piece : result.pieces) {
            if (piece.location.kind != LocationKind::Register) continue;
            const auto endpoint = piece_endpoint(piece, piece_mode(piece));
            call.defs.push_back(endpoint);
            auto destination = home;
            destination.offset = piece.value_bit_offset / 8U;
            code.push_back(boundary_access(call, destination, endpoint, piece.value_bits, false, &piece));
        }
        if (target) {
            for (const auto& piece : result.pieces) {
                if (piece.location.kind != LocationKind::Stack) continue;
                auto destination = home;
                destination.offset = piece.value_bit_offset / 8U;
                code.push_back(boundary_memory_copy(call,
                    abi_stack(machine::AbiStackArea::Outgoing, piece.location.stack_offset),
                    destination, piece.value_bits, x87));
            }
            code.back().defs.push_back(*target);
        }
    } else {
        std::vector<std::pair<const ValuePiece*, machine::Register>> captured;
        std::vector<std::pair<const ValuePiece*, BoundaryAddress>> wide;
        for (const auto& piece : result.pieces) {
            if (piece.location.kind != LocationKind::Register) continue;
            if (fixed_piece_access(piece)) {
                const auto home = boundary_snapshot(piece.value_bits, call.location);
                const auto endpoint = piece_endpoint(piece, piece_mode(piece));
                call.defs.push_back(endpoint);
                code.push_back(boundary_access(call, home, endpoint, piece.value_bits, false, &piece));
                wide.emplace_back(&piece, home);
                continue;
            }
            const auto target = integer_temporary(piece_mode(piece), call.location);
            const auto endpoint = piece_endpoint(piece, target.mode);
            call.defs.push_back(endpoint);
            code.push_back(boundary_copy(target, endpoint, call));
            captured.emplace_back(&piece, target);
        }
        auto address = delivery_address(call, code);
        for (const auto& [piece, value] : captured) {
            address.offset = piece->value_bit_offset / 8U;
            code.push_back(boundary_access(call, address, value, piece->value_bits, false));
        }
        for (const auto& [piece, home] : wide) {
            address.offset = piece->value_bit_offset / 8U;
            code.push_back(boundary_memory_copy(call, home, address, piece->value_bits, x87));
        }
    }
    std::optional<BoundaryAddress> destination;
    for (const auto& piece : result.pieces) {
        if (!call.result_slot || piece.location.kind != LocationKind::Stack) continue;
        if (!destination) destination = delivery_address(call, code);
        destination->offset = piece.value_bit_offset / 8U;
        code.push_back(boundary_memory_copy(call,
            abi_stack(machine::AbiStackArea::Outgoing, piece.location.stack_offset),
            *destination, piece.value_bits, x87));
    }
    call.result_slot.reset();
}

// The large code model leaves a direct callee's address in a frame slot
// before the arguments take their registers.
machine::Instruction MachineLowerer::prepare_call(const machine::Instruction& call) {
    auto prepare = target_instruction(Opcode::PrepareCall, call.location);
    prepare.inline_site = call.inline_site;
    prepare.has_side_effects = true;
    auto symbol = std::get<machine::SymbolOperand>(call.operands.front());
    symbol.function = call.direct_callee;
    prepare.operands.push_back(std::move(symbol));
    append_fixed_clobber(prepare, "r10", machine::i64);
    append_fixed_clobber(prepare, "r11", machine::i64);
    return prepare;
}

void MachineLowerer::select_hard_register_transfers(
    const machine::Instruction& call, std::vector<machine::Instruction>& code,
    bool load) {
    if (!hard_register_boundaries_) return;
    for (const auto& [reg, slot] : hard_register_saves_) {
        auto transfer = boundary_access(call, frame_address(slot), reg, reg.mode.bits, load);
        transfer.has_side_effects = true;
        code.push_back(std::move(transfer));
    }
}

void MachineLowerer::select_call_arguments(const mir::ManagedValue& value, machine::Instruction& call,
                           const std::optional<SignatureLayout>& layout,
                           std::vector<machine::Instruction>& code,
                           const TailArguments* tail) {
    if (!layout) return;
    const auto stack_area = tail ? machine::AbiStackArea::Incoming
                                 : machine::AbiStackArea::Outgoing;
    for (const auto& hidden : layout->call.implicit_register_values) {
        const auto* view = find_register_view(hidden.reg);
        if (!view || view->register_class != RegisterClass::integer ||
            hidden.bits < 8 || hidden.bits > view->bits ||
            !std::has_single_bit(hidden.bits)) return;
    }
    const auto* result = layout->results.empty() ? nullptr : &layout->results.front();
    const auto* manual = manual_plans_.find(call.direct_callee, call.call_signature);
    const auto manual_x87_input = [&](std::size_t index) {
        return manual && index < manual->parameters.size() &&
               manual->parameters[index].input.is_x87();
    };
    const bool storage_result = call.result_slot ||
        (!call.must_tail && !call.defs.empty() &&
         call.defs.front().kind == machine::RegisterKind::Virtual);
    if (!tail && (storage_result || (result && result->indirect)) &&
        (!result || (!selectable_storage_result(call, *result) &&
                    !(manual && manual->x87.result)))) return;
    const auto& arguments = layout->call.arguments;
    std::vector<std::optional<machine::Register>> endpoints;
    std::vector<machine::Instruction> shadows;
    std::vector<bool> storage_arguments(arguments.size());
    bool records = false;
    endpoints.reserve(arguments.size());
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& argument = arguments[index];
        if (value.call_arguments[index].native_piece_count) {
            endpoints.push_back(std::nullopt);
            records = storage_arguments[index] = true;
            continue;
        }
        if (manual_x87_input(index)) {
            records = true;
            endpoints.push_back(std::nullopt);
            continue;
        }
        const auto* source = std::get_if<machine::RegisterOperand>(
            &call.operands[index + 1]);
        const bool reference = argument.value.transport == ValueTransport::ByReference;
        const auto* cell = std::get_if<machine::StackSlotOperand>(&call.operands[index + 1]);
        if (!source && !cell) return;
        const auto scalar_channel = [&](const ValuePiece& piece) {
            return piece.value_bit_offset == 0 &&
                source->value.mode.bits <= piece.carrier_bits &&
                (piece.location.kind == LocationKind::Stack ||
                 scalar_endpoint(piece, source->value).has_value());
        };
        const bool from_storage = argument.indirect || !source ||
            (!reference && !register_boundary_type(call.call_argument_types[index])) ||
            (index < call.call_memory_alignments.size() && call.call_memory_alignments[index]) ||
            argument.pieces.size() != 1 || !scalar_channel(argument.pieces.front()) ||
            (argument.pieces.front().location.kind == LocationKind::Register &&
             argument.pieces.front().extension != AbiExtensionKind::None &&
             argument.pieces.front().carrier_bits < 64 &&
             (source->value.mode.bits != argument.pieces.front().carrier_bits ||
              current_.virtual_register_classes[source->value.id] !=
                  machine::VirtualRegisterClass::Integer)) ||
            std::ranges::any_of(argument.shadows, [&](const ValuePiece& piece) {
                return piece.location.kind != LocationKind::Register ||
                    piece.extension != AbiExtensionKind::None || !scalar_channel(piece);
            });
        if (from_storage) {
            if (!selectable_storage_pieces(argument.pieces, argument.indirect) ||
                !selectable_storage_pieces(argument.shadows, argument.indirect)) return;
            endpoints.push_back(std::nullopt);
            records = storage_arguments[index] = true;
            continue;
        }
        const auto& piece = argument.pieces.front();
        auto carrier = source->value;
        for (const auto& shadow : argument.shadows)
            shadows.push_back(boundary_copy(*scalar_endpoint(shadow, carrier), carrier, call));
        if (piece.location.kind == LocationKind::Stack) {
            endpoints.push_back(std::nullopt);
            continue;
        }
        if (piece.extension != AbiExtensionKind::None &&
            piece.carrier_bits < 64) {
            carrier.mode = machine::i64;
        }
        const auto endpoint = scalar_endpoint(piece, carrier);
        if (!endpoint) return;
        endpoints.push_back(endpoint);
    }

    if (!tail) select_hard_register_transfers(call, code, false);

    // Widening and stack stores may need scratch. Both must complete
    // before the first write to an ABI argument register.
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& endpoint = endpoints[index];
        if (!endpoint) continue;
        auto& operand = call.operands[index + 1];
        const auto source = std::get<machine::RegisterOperand>(operand).value;
        if (source.mode == endpoint->mode) continue;
        const auto& piece = arguments[index].pieces.front();
        const auto opcode = piece.extension == AbiExtensionKind::Sign
            ? Opcode::Sext : Opcode::Zext;
        auto extend = target_instruction(opcode, call.location);
        extend.inline_site = call.inline_site;
        extend.uses = {source};
        extend.operands = {register_operand(source)};
        const auto extended = integer_temporary(endpoint->mode, call.location);
        extend.defs = {extended};
        code.push_back(std::move(extend));
        operand = register_operand(extended);
    }

    const bool address_target =
        !tail && call.direct_callee && options_.code_model == CodeModel::Large;
    const auto rsp = machine::Register::physical_register(
        {find_register_view("rsp")->storage_id}, machine::i64);
    if (address_target) code.push_back(prepare_call(call));

    const auto stack_store = [&](machine::Register source, std::size_t offset) {
        auto store = target_instruction(tail ? Opcode::IncomingStore : Opcode::OutgoingStore, call.location);
        store.inline_site = call.inline_site;
        store.uses = {source, rsp};
        store.operands = {register_operand(source), immediate_operand(offset, 0, machine::i64)};
        store.may_store = true;
        store.has_side_effects = true;
        code.push_back(std::move(store));
    };
    // A constant formed right before its store becomes the store's operand
    // after allocation and needs no register.
    const auto stored_value = [&](std::size_t index, machine::Register source) {
        const auto id = value.call_arguments[index].value;
        if (!id || source.mode.bits > 64 || !options_.machine_combine || options_.optimize_for != OptimizationGoal::Speed ||
            source_->values[id->value].kind != mir::ValueKind::ConstantInteger ||
            source_->values[id->value].rare->patch_sink) return source;
        const auto constant = argument_constant(*id, arguments[index].pieces.front(), source.mode);
        if (source.mode.bits == 64 && !std::in_range<std::int32_t>(static_cast<std::int64_t>(constant.value))) return source;
        auto form = target_instruction(Opcode::Constant, call.location);
        form.inline_site = call.inline_site;
        form.operands = {constant};
        form.defs = {integer_temporary(source.mode, call.location)};
        code.push_back(std::move(form));
        return code.back().defs.front();
    };
    struct LocatedPiece {
        const ValuePiece* piece;
        std::optional<machine::Register> source;
        std::optional<BoundaryAddress> memory;
        bool address{};
    };
    std::vector<std::vector<LocatedPiece>> pieces_at_call;
    const auto prepare_piece = [&](const ValuePiece& piece, BoundaryAddress address,
                                   bool indirect, auto& placed, bool x87 = false) {
        address.offset += piece.value_bit_offset / 8U;
        std::optional<machine::Register> carrier;
        std::optional<BoundaryAddress> source_memory;
        if (indirect) {
            if (tail) {
                const auto found = tail->buffers.find(&piece);
                if (found != tail->buffers.end()) {
                    code.push_back(boundary_memory_copy(call, address, found->second,
                                                       piece.indirect_value_bits, x87));
                    address = found->second;
                }
            }
            const auto* view = piece.location.kind == LocationKind::Register
                ? find_register_view(piece.location.reg) : nullptr;
            if ((!view || view->register_class == RegisterClass::integer) &&
                (address.value_home || std::holds_alternative<machine::StackSlotOperand>(address.base)))
                source_memory = address;
            else {
                carrier = take_boundary_address(call, address, code);
                if (piece.value_bits < carrier->mode.bits) {
                    auto truncate = target_instruction(Opcode::Trunc, call.location);
                    truncate.operands = {register_operand(*carrier)};
                    truncate.uses = {*carrier};
                    carrier = integer_temporary(piece_mode(piece), call.location);
                    truncate.defs = {*carrier};
                    code.push_back(std::move(truncate));
                }
            }
        } else if (piece.location.kind == LocationKind::Register &&
                   (fixed_piece_access(piece) || address.value_home ||
                    std::holds_alternative<machine::StackSlotOperand>(address.base))) {
            if (!address.value_home &&
                std::holds_alternative<machine::RegisterOperand>(address.base)) {
                const auto home = boundary_snapshot(piece.value_bits, call.location);
                code.push_back(boundary_memory_copy(call, address, home, piece.value_bits, x87));
                address = home;
            }
            source_memory = address;
        } else if (piece.location.kind == LocationKind::Register) {
            carrier = integer_temporary(piece_mode(piece), call.location);
            code.push_back(boundary_access(call, address, *carrier, piece.value_bits, true));
        } else {
            code.push_back(boundary_memory_copy(call, address,
                abi_stack(stack_area, piece.location.stack_offset), piece.value_bits, x87));
        }
        placed.push_back({&piece, carrier, source_memory, indirect});
    };
    if (records) {
        pieces_at_call.resize(arguments.size());
        std::size_t input = value.call_signature ? 1 : 0;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const auto& argument = arguments[index];
            const auto& original = value.call_arguments[index];
            if (original.native_piece_count) {
                if (is_vector(hir_, original.type)) {
                    const auto& piece = argument.pieces.front();
                    auto offset = piece.location.stack_offset;
                    for (unsigned n = 0; n < original.native_piece_count; ++n) {
                        const auto part = reg(value.operands[input++]);
                        stack_store(part, offset);
                        offset += mode_bytes(part.mode);
                    }
                    pieces_at_call[index].push_back({&piece, {}, {}, false});
                    continue;
                }
                for (const auto& piece : argument.pieces) {
                    const auto carrier = record_piece_extension(reg(value.operands[input++]), piece, call, code);
                    pieces_at_call[index].push_back({&piece, carrier, {}, false});
                }
                continue;
            }
            input += original.value.has_value();
            if (!storage_arguments[index]) continue;
            const auto& operand = call.operands[index + 1];
            if (std::holds_alternative<machine::StackSlotOperand>(operand)) {
                const auto& pieces = argument.pieces;
                if (argument.value.transport != ValueTransport::ByReference) {
                    const bool x87 = argument.value.mode.kind == ScalarKind::Floating &&
                                     argument.value.mode.bits == 80;
                    for (const auto& piece : pieces)
                        prepare_piece(piece, {operand}, argument.indirect,
                                      pieces_at_call[index], x87);
                    for (const auto& shadow : argument.shadows)
                        prepare_piece(shadow, {operand}, argument.indirect,
                                      pieces_at_call[index], x87);
                } else if (!argument.indirect && pieces.size() == 1 &&
                    pieces.front().value_bits == 64) {
                    prepare_piece(pieces.front(), {operand}, true,
                                  pieces_at_call[index]);
                    for (const auto& shadow : argument.shadows)
                        prepare_piece(shadow, {operand}, true, pieces_at_call[index]);
                } else {
                    const auto pointer = take_boundary_address(call, {operand}, code);
                    for (const auto& piece : pieces)
                        prepare_piece(piece, value_home(pointer), argument.indirect,
                                      pieces_at_call[index]);
                    for (const auto& shadow : argument.shadows)
                        prepare_piece(shadow, value_home(pointer), argument.indirect,
                                      pieces_at_call[index]);
                }
                continue;
            }
            const auto source = std::get<machine::RegisterOperand>(operand).value;
            const bool address_operand = index < call.call_memory_alignments.size() &&
                                         call.call_memory_alignments[index] != 0;
            // MIR has already made a value snapshot when the caller owns the copy.
            auto address = address_operand ? value_address(source) : value_home(source);
            if (tail && address_operand) {
                const auto bits = type_bits(hir_, original.type);
                const auto home = boundary_snapshot(bits, call.location);
                code.push_back(boundary_memory_copy(call, address, home, bits));
                address = home;
            }
            const bool x87 = argument.value.mode.kind == ScalarKind::Floating &&
                             argument.value.mode.bits == 80;
            for (const auto& piece : argument.pieces) {
                if (original.prepared && !argument.indirect && piece.location.kind == LocationKind::Stack)
                    pieces_at_call[index].push_back({&piece, {}, {}, false});
                else
                    prepare_piece(piece, address, argument.indirect, pieces_at_call[index], x87);
            }
            for (const auto& piece : argument.shadows)
                prepare_piece(piece, address, argument.indirect, pieces_at_call[index], x87);
        }
    }
    std::vector<LocatedPiece> hidden_pointers;
    if (result && result->indirect) {
        if (tail) {
            for (std::size_t i = 0; i < result->pieces.size(); ++i) {
                const auto& piece = result->pieces[i];
                const auto pointer = receive_pointer(call, tail->result_pointers[i], code, piece.value_bits);
                hidden_pointers.push_back({&piece, pointer, {}, false});
            }
        } else {
            const auto delivery = delivery_address(call, code);
            for (const auto& piece : result->pieces)
                prepare_piece(piece, delivery, true, hidden_pointers);
        }
    }

    call.uses.clear();
    if (const auto* target =
            std::get_if<machine::RegisterOperand>(&call.operands.front())) {
        call.uses.push_back(target->value);
    }
    const auto publish_piece = [&](const LocatedPiece& located, bool registers)
        -> machine::Operand {
        const auto& piece = *located.piece;
        if (piece.location.kind == LocationKind::Register) {
            const auto endpoint = piece_endpoint(piece,
                located.source ? located.source->mode : piece_mode(piece));
            if (registers) {
                if (tail && tail->untouched.contains(&piece)) {
                    call.uses.push_back(endpoint);
                    return register_operand(endpoint);
                }
                if (located.address && located.memory) {
                    code.push_back(boundary_address(call, *located.memory, endpoint));
                    code.back().abi_copy_endpoints.push_back({endpoint.id});
                } else if (located.memory) {
                    code.push_back(boundary_access(call, *located.memory, endpoint,
                                                  piece.value_bits, true, &piece));
                } else {
                    code.push_back(boundary_copy(endpoint, *located.source, call));
                }
                call.uses.push_back(endpoint);
            }
            return register_operand(endpoint);
        }
        auto address = abi_stack(stack_area, piece.location.stack_offset);
        if (!registers && located.address && located.memory) {
            const auto scratch = machine::Register::physical_register(
                {find_register_view("rax")->storage_id}, piece_mode(piece));
            code.push_back(boundary_address(call, *located.memory, scratch));
            code.push_back(boundary_access(call, address, scratch, piece.value_bits, false));
        } else if (!registers && located.source) {
            code.push_back(boundary_access(call, address, *located.source,
                                          located.source->mode.bits, false));
        }
        return address.base;
    };
    for (const bool registers : {false, true}) {
        for (const auto& piece : hidden_pointers) (void)publish_piece(piece, registers);
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (manual_x87_input(index)) continue;
            if (storage_arguments[index]) {
                for (const auto& piece : pieces_at_call[index])
                    (void)publish_piece(piece, registers);
                continue;
            }
            const auto& endpoint = endpoints[index];
            if (endpoint.has_value() != registers) continue;
            auto& operand = call.operands[index + 1];
            const auto source = std::get<machine::RegisterOperand>(operand).value;
            const auto& piece = arguments[index].pieces.front();
            if (endpoint) {
                if (!tail || !tail->untouched.contains(&piece))
                    code.push_back(boundary_copy(*endpoint, source, call));
                operand = register_operand(*endpoint);
                call.uses.push_back(*endpoint);
            } else if (tail) {
                const auto address = abi_stack(stack_area, piece.location.stack_offset);
                if (source.mode.bits >= 128) stack_store(source, piece.location.stack_offset);
                else code.push_back(boundary_access(call, address, source, source.mode.bits, false));
                operand = address.base;
            } else {
                const auto offset = immediate_operand(piece.location.stack_offset,
                                                      0, machine::i64);
                stack_store(stored_value(index, source), piece.location.stack_offset);
                operand = offset;
            }
        }
    }
    if (records) {
        auto operands = std::vector<machine::Operand>{call.operands.front()};
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const auto pieces = std::span(pieces_at_call[index]).first(
                storage_arguments[index] ? arguments[index].pieces.size() : 0);
            if (manual_x87_input(index)) {
                const auto& endpoint = *manual->parameters[index].input.register_view;
                call.call_argument_pieces.push_back(1);
                operands.push_back(register_operand(manual_register(endpoint, 80)));
                continue;
            }
            if (pieces.empty() || (arguments[index].value.transport == ValueTransport::ByReference &&
                std::holds_alternative<machine::StackSlotOperand>(call.operands[index + 1]))) {
                call.call_argument_pieces.push_back(1);
                operands.push_back(call.operands[index + 1]);
                continue;
            }
            call.call_argument_pieces.push_back(static_cast<std::uint16_t>(pieces.size()));
            for (const auto& located : pieces) {
                const auto& piece = *located.piece;
                if (piece.location.kind == LocationKind::Register)
                    operands.push_back(register_operand(piece_endpoint(piece,
                        located.source ? located.source->mode : piece_mode(piece))));
                else
                    operands.push_back(abi_stack(stack_area, piece.location.stack_offset).base);
            }
        }
        if (manual) {
            for (unsigned position = manual->x87.input_depth; position != 0; --position) {
                const auto index = *manual->x87.inputs[position - 1];
                code.push_back(manual_x87_access(call, manual_operand_home(call.operands[index + 1]),
                    manual->parameters[index].type, manual->x87.input_depth - position + 1, true));
                call.uses.push_back(x87_endpoint(position - 1));
            }
        }
        call.operands = std::move(operands);
    }
    for (auto& shadow : shadows) {
        call.uses.push_back(shadow.defs.front());
        code.push_back(std::move(shadow));
    }
    for (const auto& hidden : layout->call.implicit_register_values) {
        const auto* view = find_register_view(hidden.reg);
        const auto mode = machine::IntegerMode{static_cast<std::uint16_t>(hidden.bits)};
        const auto endpoint = machine::Register::physical_register({view->storage_id}, mode);
        auto immediate = target_instruction(Opcode::AbiImmediate, call.location);
        immediate.inline_site = call.inline_site;
        immediate.defs = {endpoint};
        immediate.abi_copy_endpoints.push_back({endpoint.id});
        immediate.operands = {immediate_operand(hidden.value, 0, mode),
            immediate_operand(machine_register_view_id(view)->value, 0, machine::i16)};
        immediate.has_side_effects = true;
        code.push_back(std::move(immediate));
        call.uses.push_back(endpoint);
    }
    if (layout->call.outgoing_area_size != 0) call.uses.push_back(rsp);
    call.fixed_arguments = true;
}

bool MachineLowerer::x87_results(const std::vector<ValuePiece>& pieces) {
    if (pieces.size() < 2 || pieces.size() > 8) return false;
    unsigned position = 0;
    for (const auto& piece : pieces)
        if (piece.location.kind != LocationKind::Register ||
            piece_endpoint(piece, piece_mode(piece)) != x87_endpoint(position++)) return false;
    return true;
}

// An undefined result has no home. Nothing reads it, but the caller pops
// the x87 stack.
void MachineLowerer::place_storage_result(machine::Instruction& result, bool undefined,
                         std::vector<machine::Instruction>& code) {
    if ((!result.result_slot && result.uses.empty()) ||
        (!result.uses.empty() && result.uses.front().kind == machine::RegisterKind::Physical))
        return;
    const auto assignment = own_result();
    if (!assignment || !selectable_storage_pieces(assignment->pieces, assignment->indirect)) return;
    const auto address = result.result_slot ? frame_address(*result.result_slot)
        : result.returned_memory_alignment ? value_address(result.uses.front())
                                           : value_home(result.uses.front());
    const bool in_place = result.result_slot && result.result_slot == result_pointer_home_;
    const bool x87 = assignment->mode.kind == ScalarKind::Floating &&
                     assignment->mode.bits == 80;
    const bool unread = undefined && !x87;
    std::vector<machine::Instruction> loads;
    std::vector<machine::Instruction> copies;
    result.uses.clear();
    result.operands.clear();
    result.result_slot.reset();
    result.returned_memory_alignment = 0;
    const auto publish = [&](machine::Register endpoint, machine::Register value) {
        copies.push_back(boundary_copy(endpoint, value, result));
        result.uses.push_back(endpoint);
        result.operands.push_back(register_operand(endpoint));
    };
    if (!assignment->indirect && x87_results(assignment->pieces)) {
        unsigned depth = 0;
        for (auto it = assignment->pieces.rbegin(); it != assignment->pieces.rend(); ++it) {
            auto from = address;
            from.offset += it->value_bit_offset / 8U;
            code.push_back(manual_x87_access(result, from, *hir_.builtin(BuiltinType::F80), ++depth, true));
            result.uses.push_back(x87_endpoint(depth - 1));
        }
        return;
    }
    if (assignment->indirect) {
        for (std::size_t index = 0; !in_place && !unread && index < assignment->pieces.size(); ++index) {
            const auto& piece = assignment->pieces[index];
            const auto pointer = receive_pointer(result,
                frame_address(*hidden_result_home(index)), code, piece.value_bits);
            auto from = address;
            from.offset += piece.value_bit_offset / 8U;
            code.push_back(boundary_memory_copy(result, from, {register_operand(pointer)},
                                                piece.indirect_value_bits, x87));
        }
        if (!assignment->indirect_result_reg.empty()) {
            const auto* view = find_register_view(assignment->indirect_result_reg);
            const auto endpoint = machine::Register::physical_register(
                {view->storage_id}, machine::i64);
            // An immediately returned call already put our address in
            // its result register. Keep it there even for a normal call.
            if (!in_place || code.empty() || !code.back().forwards_result ||
                code.back().defs.size() != 1 || code.back().defs.front() != endpoint)
                loads.push_back(boundary_access(result, frame_address(*hidden_result_home(0)),
                                                endpoint, assignment->pieces.front().value_bits, true));
            result.uses.push_back(endpoint);
            result.operands.push_back(register_operand(endpoint));
        }
    } else if (!unread) {
        for (const auto& piece : assignment->pieces) {
            auto from = address;
            from.offset += piece.value_bit_offset / 8U;
            if (piece.location.kind == LocationKind::Stack) {
                code.push_back(boundary_memory_copy(result, from,
                    abi_stack(machine::AbiStackArea::Incoming, piece.location.stack_offset),
                    piece.value_bits, x87));
            } else if (fixed_piece_access(piece) || from.value_home ||
                       std::holds_alternative<machine::StackSlotOperand>(from.base)) {
                if (!from.value_home &&
                    std::holds_alternative<machine::RegisterOperand>(from.base)) {
                    const auto home = boundary_snapshot(piece.value_bits, result.location);
                    code.push_back(boundary_memory_copy(result, from, home, piece.value_bits, x87));
                    from = home;
                }
                const auto endpoint = piece_endpoint(piece, piece_mode(piece));
                loads.push_back(boundary_access(result, from, endpoint, piece.value_bits, true, &piece));
                result.uses.push_back(endpoint);
                result.operands.push_back(register_operand(endpoint));
            } else {
                const auto carrier = integer_temporary(piece_mode(piece), result.location);
                code.push_back(boundary_access(result, from, carrier, piece.value_bits, true));
                publish(piece_endpoint(piece, carrier.mode), carrier);
            }
        }
    }
    std::move(loads.begin(), loads.end(), std::back_inserter(code));
    std::move(copies.begin(), copies.end(), std::back_inserter(code));
}

// A result that one general or SSE register carries leaves through a
// copy to that register, which the return then reads.
void MachineLowerer::place_result(const mir::ManagedTerminator& terminator,
                  machine::Instruction& result,
                  std::vector<machine::Instruction>& code) {
    if (terminator.kind != mir::TerminatorKind::Return ||
        !terminator.value || terminator.in_memory ||
        result.uses.size() != 1) {
        return;
    }
    const auto source = result.uses.front();
    if (source.kind != machine::RegisterKind::Virtual ||
        (source.mode.bits > 64 &&
         (current_.virtual_register_classes[source.id] != machine::VirtualRegisterClass::Vector ||
          !register_boundary_type(hir_.function(current_.source).result_type)))) {
        return;
    }
    const auto assignment = own_result();
    if (!assignment || !*assignment || assignment->indirect ||
        assignment->stack_size != 0 || assignment->pieces.size() != 1) {
        return;
    }
    const auto& piece = assignment->pieces.front();
    if (piece.location.kind != LocationKind::Register ||
        (piece.extension != AbiExtensionKind::None &&
         piece.carrier_bits < 64)) {
        return;
    }
    const auto destination = scalar_endpoint(piece, source);
    if (!destination) return;
    if (undefined(*terminator.value)) {
        // Nothing reads the result. A return that names the register
        // would keep it live from the entry.
        result.uses.clear();
        result.operands.clear();
        return;
    }
    code.push_back(boundary_copy(*destination, source, result));
    result.uses = {*destination};
    result.operands = {register_operand(*destination)};
}

} // namespace cross::x86_64
