// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/interfaces.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/literals.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"
#include "target/tail_transport.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

namespace {

// A word that LW loads from a stack piece is sign-canonical on MIPS III.
bool canonical_stack_word(const Subtarget& subtarget, const ValuePiece& piece, unsigned bits) {
    return piece.location.kind == LocationKind::Stack && bits == 32 &&
        piece.carrier_bits == 32 && subtarget.has_feature(Feature::Mips3);
}

bool abi_supplies_canonical_word(const Subtarget& subtarget, const ValuePiece& piece,
                                 unsigned bits) {
    return native::interfaces::supplies_signed_word(piece, bits) && subtarget.has_feature(Feature::Mips3);
}

// Whether a whole value of `bits` arrives in the form that
// canonicalize_integer_value() with `sign` gives it: a narrower value
// promoted to its carrier, which a MIPS III register holds
// sign-canonical when the carrier is a word that the ABI sign-extends
// or that LW loads.
bool abi_supplies_canonical(const Subtarget& subtarget, const ValuePiece& piece, unsigned bits,
                            bool sign) {
    if (abi_supplies_canonical_word(subtarget, piece, bits)) return true;
    return bits < 32 && piece.value_bits == bits &&
        piece.promotion == (sign ? AbiExtensionKind::Sign
                                 : AbiExtensionKind::Zero) &&
        (!subtarget.has_feature(Feature::Mips3) || piece.carrier_bits == 64 ||
         piece.extension == AbiExtensionKind::Sign ||
         piece.location.kind == LocationKind::Stack);
}

} // namespace

// The register of MIR value `id` with the carrier bits above it filled
// as its ABI piece promotes them.
machine::Register MachineLowerer::promote(mir::ValueId id, const ValuePiece& piece,
                          SourceLocation location) {
    const auto value = reg(id);
    // MIPS III keeps every word sign-extended.
    if (piece.promotion == AbiExtensionKind::None ||
        (piece.promotion == AbiExtensionKind::Sign && value.mode.bits == 32 &&
         subtarget_.has_feature(Feature::Mips3)) ||
        value.kind != machine::RegisterKind::Virtual ||
        value.mode.bits >= piece.carrier_bits ||
        value.id >= current_.virtual_register_classes.size() ||
        current_.virtual_register_classes[value.id] !=
            machine::VirtualRegisterClass::Integer) {
        return value;
    }
    const bool sign = piece.promotion == AbiExtensionKind::Sign;
    const auto promoted = create_integer_temporary(
        current_, {piece.carrier_bits}, location, "promoted");
    if (const auto& source = source_->values[id.value];
        source.kind == mir::ValueKind::ConstantInteger) {
        const auto low = source.integer &
            ((std::uint64_t{1} << value.mode.bits) - 1);
        const bool negative = sign && ((low >> (value.mode.bits - 1)) & 1U);
        auto result = target_instruction(Opcode::Constant, location);
        result.operands.push_back(immediate_operand(
            negative ? low | ~((std::uint64_t{1} << value.mode.bits) - 1) : low,
            0, promoted.mode, negative));
        result.defs.push_back(promoted);
        prelude_.push_back(std::move(result));
        return promoted;
    }
    prelude_.push_back(register_instruction(sign ? Opcode::Sext : Opcode::Zext,
                                            promoted, {value}, location));
    return promoted;
}

machine::Register MachineLowerer::abi_temporary(unsigned bits, bool floating, SourceLocation location) {
    auto value = create_integer_temporary(current_, {static_cast<std::uint16_t>(bits)},
                                          location, "abi.piece");
    if (floating) current_.virtual_register_classes[value.id] = machine::VirtualRegisterClass::Floating;
    return value;
}

// Publish a prepared carrier. Stack writes precede all fixed-register writes.
machine::Operand MachineLowerer::send_piece(machine::Register source, const ValuePiece& piece, bool result,
                            SourceLocation location, Instructions& stores, Instructions& copies) {
    if (piece.location.kind == LocationKind::Stack) {
        const auto mode = floating_argument(source) ? source.mode : machine::IntegerMode{piece.carrier_bits};
        const auto offset = immediate_operand(piece.location.stack_offset, 0, mode);
        auto store = target_instruction(result ? Opcode::IncomingStore : Opcode::OutgoingStore, location);
        store.may_store = store.has_side_effects = true;
        store.uses = {source};
        store.operands = {register_operand(source), offset};
        stores.push_back(std::move(store));
        return offset;
    }
    const auto fixed = machine::Register::physical_register(*physical_register_id(piece.location.reg), source.mode);
    if (fixed != source) {
        machine::Instruction copy;
        copy.kind = machine::InstructionKind::Copy;
        copy.location = location;
        copy.defs = {fixed};
        copy.uses = {source};
        copies.push_back(std::move(copy));
    }
    return register_operand(fixed);
}

void MachineLowerer::access_record(const RecordObject& object, unsigned at, machine::Register data, bool load,
                   bool unaligned, SourceLocation location, Instructions& code) {
    const bool fp = floating_argument(data);
    machine::Instruction insn;
    if (const auto* slot = std::get_if<machine::StackSlotOperand>(&object.base)) {
        insn = target_instruction(load ? (fp ? Opcode::Fload : Opcode::LoadUnsigned)
                                       : (fp ? Opcode::Fstore : Opcode::Store), location);
        auto field = *slot;
        field.offset += at;
        field.mode = data.mode;
        insn.operands = {field};
        const auto owner = current_.stack_slots[slot->slot.value].spill_for;
        if (load && owner && aggregate_homes_.contains(owner->value))
            insn.uses.push_back(machine::Register::virtual_register(*owner, current_.virtual_registers[owner->value]));
    } else {
        insn = target_instruction(load ? (unaligned ? Opcode::UnalignedLoadUnsigned :
                                          fp ? Opcode::FpointerLoad : Opcode::PointerLoadUnsigned)
                                       : (unaligned ? Opcode::UnalignedStore :
                                          fp ? Opcode::FpointerStore : Opcode::PointerStore), location);
        insn.operands = {object.base};
        insn.uses = {std::get<machine::RegisterOperand>(object.base).value};
    }
    if (load) insn.defs = {data};
    else {
        insn.uses.push_back(data);
        insn.operands.push_back(register_operand(data));
    }
    if (at && std::holds_alternative<machine::RegisterOperand>(object.base))
        insn.operands.push_back(immediate_operand(at, 0, machine::i32));
    insn.may_load = load || unaligned;
    insn.may_store = !load || unaligned;
    insn.has_side_effects = !load;
    insn.may_be_unaligned = data.mode.bits == 128 && (object.alignment < 16 || at % 16 != 0);
    if (unaligned) {
        insn.clobbers = {machine::Register::physical_register({1}, machine::i64)};
    }
    code.push_back(std::move(insn));
}

machine::Register MachineLowerer::record_cast(machine::Register value, unsigned bits, Opcode opcode,
                              SourceLocation location, Instructions& code, bool floating) {
    auto to = abi_temporary(bits, floating, location);
    code.push_back(register_instruction(opcode, to, {value}, location));
    return to;
}

machine::Register MachineLowerer::record_shift(machine::Register value, unsigned shift, Opcode opcode,
                               SourceLocation location, Instructions& code) {
    if (!shift) return value;
    auto to = abi_temporary(value.mode.bits, false, location);
    code.push_back(shift_instruction(opcode, to, value, shift, location));
    return to;
}

std::vector<ValuePiece> MachineLowerer::object_words(unsigned bits) const {
    return stack_words(bits, subtarget_.selected_integer_bits(), 0);
}

// Read or write a direct record piece. Subdivide memory-to-memory copies
// at the alignment of both objects, and keep a full FPR payload in its bank.
machine::Operand MachineLowerer::transfer_record(const RecordObject& object, const ValuePiece& piece,
                                 bool send, bool result, const AbiEntry* incoming,
                                 SourceLocation location, Instructions& code, Instructions& copies) {
    const unsigned start = piece.value_bit_offset / 8U;
    const unsigned bytes = piece.value_bits / 8U;
    const bool stack = piece.location.kind == LocationKind::Stack;
    const bool fp = !stack && fpr_id(piece.location.reg).has_value();
    const bool vector = fp && subtarget_.has_feature(Feature::Rsp) && piece.value_bits == 128;
    const unsigned word = std::bit_ceil(std::max(32U, unsigned(piece.carrier_bits)));
    const bool big = subtarget_.target().data_layout.byte_order == ByteOrder::Big;
    const auto stack_offset = incoming ? callee_stack_offset(piece, *incoming) : piece.location.stack_offset;
    machine::Register carrier;
    const auto marker = immediate_operand(piece.location.stack_offset, 0, machine::i32);
    if (!bytes || piece.value_bits % 8 || piece.value_bit_offset % 8 ||
        (!stack && (!physical_register_id(piece.location.reg) || piece.carrier_bits < piece.value_bits ||
                    piece.carrier_bits > (vector ? 128U : 64U) ||
                    (!fp && piece.carrier_bits > subtarget_.integer_register_bits())))) {
        diagnostics_.error(location, "MIPS aggregate ABI piece has an unsupported size or offset");
        return marker;
    }
    if (fp && !vector && (!subtarget_.has_feature(Feature::HardFloat) ||
                          (piece.carrier_bits > 32 && subtarget_.has_feature(Feature::SingleFloat)))) {
        diagnostics_.error(location, "MIPS aggregate ABI requires an unavailable floating register carrier");
        return marker;
    }
    // A paired FPR can be wider than a GPR. For an underaligned or
    // partial payload, assemble its bytes in an aligned frame word.
    if (fp && !vector && word > subtarget_.selected_integer_bits() &&
        (piece.value_bits != word || object.alignment < word / 8 || start % (word / 8))) {
        const auto stage = transfer_area(record_carrier_, "$abi.carrier", 0, word / 8, word / 8, location);
        auto fixed = machine::Register::physical_register(*physical_register_id(piece.location.reg),
                                                          {static_cast<std::uint16_t>(word)});
        auto data = abi_temporary(word, true, location);
        if (send) {
            if (bytes < word / 8) {
                auto zero = abi_temporary(32, false, location);
                code.push_back(constant_instruction(zero, 0, location));
                for (unsigned at = 0; at < word / 8; at += 4)
                    access_record(stage, at, zero, false, false, location, code);
            }
            copy_record(stage, 0, object, start, bytes, location, code);
            access_record(stage, 0, data, true, false, location, code);
            return send_piece(data, piece, result, location, code, copies);
        }
        code.push_back(copy_instruction(data, fixed, location));
        access_record(stage, 0, data, false, false, location, code);
        copy_record(object, start, stage, 0, bytes, location, code);
        return marker;
    }
    for (unsigned done = 0; done < bytes;) {
        const unsigned at = start + done;
        const bool whole_fp = vector || (fp && piece.value_bits == piece.carrier_bits && !done &&
                              (bytes == 4 || bytes == 8) && object.alignment >= bytes && at % bytes == 0);
        unsigned unit = whole_fp ? bytes :
            std::bit_floor(std::min(bytes - done, subtarget_.selected_integer_bits() / 8U));
        const bool native_unaligned = subtarget_.has_feature(Feature::UnalignedAccess);
        const bool unaligned = !native_unaligned && !stack && !fp && unit == bytes && unit >= 4 &&
            std::holds_alternative<machine::RegisterOperand>(object.base) &&
            !release6(subtarget_) && (object.alignment < unit || at % unit);
        if (!unaligned && !native_unaligned && !vector) {
            while (unit > 1 && (object.alignment < unit || at % unit ||
                   (stack && (stack_offset + done) % unit))) unit /= 2;
        }
        const unsigned bits = unit * 8U;
        const unsigned shift = stack ? 0 : big ? piece.carrier_bits - (done + unit) * 8U : done * 8U;
        auto lane = piece;
        lane.location.stack_offset += done;
        lane.value_bits = lane.carrier_bits = static_cast<std::uint16_t>(bits);
        if (send) {
            auto part = abi_temporary(bits, whole_fp, location);
            access_record(object, at, part, true, unaligned, location, code);
            if (stack) {
                send_piece(part, lane, result, location, code, copies);
            } else if (whole_fp) {
                carrier = part;
            } else {
                if (bits != word) {
                    // A shift to the top half discards the sign fill of
                    // a MIPS doubleword register's canonical low word.
                    const auto extend = bits == 32 && shift == 32 ? Opcode::Sext : Opcode::Zext;
                    part = record_cast(part, word, extend, location, code);
                }
                part = record_shift(part, shift, Opcode::Shl, location, code);
                if (done) {
                    auto joined = abi_temporary(word, false, location);
                    code.push_back(register_instruction(Opcode::Or, joined, {carrier, part}, location));
                    part = joined;
                }
                carrier = part;
            }
        } else {
            if (!done || stack) {
                carrier = abi_temporary(stack ? bits : fp ? piece.carrier_bits : word, fp, location);
                const auto first = code.size();
                receive_piece(carrier, stack ? lane : piece, false, incoming, location, code, true);
                if (stack && incoming) {
                    // This load belongs with the write of these bytes. Hoisting
                    // every word of a large record would fill the register file.
                    code[first].parameter_byte_offset = at;
                    code[first].parameter_memory = true;
                }
                if (fp && !whole_fp)
                    carrier = record_cast(carrier, word, Opcode::Freinterpret, location, code);
            }
            auto part = record_shift(carrier, shift, Opcode::ShrU, location, code);
            if (part.mode.bits != bits) part = record_cast(part, bits, Opcode::Trunc, location, code);
            access_record(object, at, part, false, unaligned, location, code);
        }
        done += unit;
    }
    if (!send || stack) return marker;
    carrier = argument_piece(register_operand(carrier), piece, word, false, location, code);
    return send_piece(carrier, piece, result, location, code, copies);
}

void MachineLowerer::interleave_transfers(Instructions& code, std::size_t first) const {
    if (subtarget_.has_feature(Feature::LoadInterlocks)) return;
    const auto pair = [&](std::size_t i) {
        const auto& load = code[i];
        const auto& store = code[i + 1];
        return load.may_load && !load.may_store && load.defs.size() == 1 &&
               store.may_store && !store.may_load && !store.uses.empty() &&
               store.uses.back() == load.defs.front() && store.defs.empty();
    };
    for (auto i = first; i + 3 < code.size(); ++i) {
        if (!pair(i) || !pair(i + 2)) continue;
        std::swap(code[i + 1], code[i + 2]);
        i += 3;
    }
}

unsigned MachineLowerer::record_alignment(hir::TypeId type) const {
    return std::max(1U, static_cast<unsigned>(
        hir::natural_alignment(hir_, type, subtarget_.target()).value_or(1)));
}

MachineLowerer::RecordObject MachineLowerer::result_object(machine::StackSlotId slot, hir::TypeId type) const {
    if (slot == result_pointer_home_)
        return {register_operand(result_pointers_.front()), record_alignment(type)};
    return frame_record(slot);
}

// Keep the base of a multi-access transfer live between its first and
// last dereference, including when unrelated values use frame homes.
MachineLowerer::RecordObject MachineLowerer::transfer_base(RecordObject object, unsigned bytes, SourceLocation location, Instructions& code) {
    if (const auto* reg = std::get_if<machine::RegisterOperand>(&object.base);
        reg && !options_.register_allocation && bytes > std::min(object.alignment, subtarget_.selected_integer_bits() / 8U)) {
        auto base = abi_temporary(reg->value.mode.bits, false, location);
        code.push_back(copy_instruction(base, reg->value, location));
        object.base = register_operand(base);
    }
    return object;
}

void MachineLowerer::copy_record(RecordObject to, unsigned dst, RecordObject from, unsigned src,
                 unsigned bytes, SourceLocation location, Instructions& code) {
    to = transfer_base(to, bytes, location, code);
    from = transfer_base(from, bytes, location, code);
    const auto first = code.size();
    for (unsigned done = 0; done < bytes;) {
        unsigned unit = std::bit_floor(std::min(bytes - done, subtarget_.selected_integer_bits() / 8U));
        if (!subtarget_.has_feature(Feature::UnalignedAccess)) {
            while (unit > to.alignment || unit > from.alignment ||
                   (src + done) % unit || (dst + done) % unit) unit /= 2;
        }
        auto data = abi_temporary(unit * 8U, false, location);
        access_record(from, src + done, data, true, false, location, code);
        access_record(to, dst + done, data, false, false, location, code);
        done += unit;
    }
    interleave_transfers(code, first);
}

machine::Operand MachineLowerer::send_pointer(const RecordObject& object, unsigned at, const ValuePiece& piece,
                              SourceLocation location, Instructions& code, Instructions& copies) {
    machine::Register pointer;
    if (const auto* slot = std::get_if<machine::StackSlotOperand>(&object.base)) {
        pointer = abi_temporary(hir_.address_bits, false, location);
        auto field = *slot;
        field.offset += at;
        auto address = target_instruction(Opcode::StackAddress, location);
        address.defs = {pointer};
        address.operands = {field};
        code.push_back(std::move(address));
    } else {
        pointer = std::get<machine::RegisterOperand>(object.base).value;
        if (at) {
            auto offset = abi_temporary(hir_.address_bits, false, location);
            auto address = register_instruction(Opcode::PointerOffset, offset, {pointer}, location);
            address.operands.push_back(immediate_operand(at, 0, machine::i32));
            code.push_back(std::move(address));
            pointer = offset;
        }
    }
    pointer = argument_piece(register_operand(pointer), piece, hir_.address_bits, false, location, code);
    return send_piece(pointer, piece, false, location, code, copies);
}

// All the caller-owned snapshots of one call share an area, reused by its successors.
MachineLowerer::RecordObject MachineLowerer::transfer_area(std::optional<machine::StackSlotId>& id, std::string_view name,
                           unsigned offset, unsigned size, unsigned alignment, SourceLocation location) {
    if (!id) {
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
        slot.kind = machine::StackSlotKind::Local;
        slot.location = location;
        slot.name = name;
        id = slot.id;
        current_.stack_slots.push_back(std::move(slot));
    }
    auto& area = current_.stack_slots[id->value];
    area.size = std::max(area.size, offset + size);
    area.alignment = std::max(area.alignment, alignment);
    return {machine::StackSlotOperand{area.id, static_cast<std::int32_t>(offset), machine::i8}, alignment};
}

MachineLowerer::RecordObject MachineLowerer::frame_record(machine::StackSlotId id) const {
    return {stack_operand(id, machine::i8), current_.stack_slots[id.value].alignment};
}

// Store memory pieces before writing fixed result registers.
bool MachineLowerer::place_result_pieces(const std::vector<machine::Register>& pieces,
                         const std::vector<ValuePiece>& layout,
                         machine::Instruction& returned,
                         std::vector<machine::Instruction>& code) const {
    if (layout.size() != pieces.size()) return false;
    std::vector<machine::Register> registers;
    std::vector<machine::Instruction> stores, copies;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto& piece = layout[i];
        machine::Instruction part;
        part.location = returned.location;
        part.inline_site = returned.inline_site;
        part.uses = {pieces[i]};
        if (piece.location.kind == LocationKind::Stack) {
            part.kind = machine::InstructionKind::Target;
            part.opcode = Opcode::IncomingStore;
            part.may_store = part.has_side_effects = true;
            part.operands = {register_operand(pieces[i]),
                immediate_operand(piece.location.stack_offset, 0, {piece.carrier_bits})};
            stores.push_back(std::move(part));
        } else {
            const auto reg = physical_register_id(piece.location.reg);
            if (!reg) return false;
            const auto fixed = machine::Register::physical_register(*reg, pieces[i].mode);
            registers.push_back(fixed);
            part.kind = machine::InstructionKind::Copy;
            part.defs = {fixed};
            copies.push_back(std::move(part));
        }
    }
    for (auto* group : {&stores, &copies})
        for (auto& part : *group) code.push_back(std::move(part));
    returned.uses = registers;
    returned.operands.clear();
    for (const auto value : registers) {
        returned.operands.push_back(register_operand(value));
    }
    returned.result_extension = machine::ExtensionKind::None;
    returned.result_composition = machine::ResultComposition::None;
    return true;
}

// Read the low value bits of a classified incoming location. Copies
// stay in the carrier's register class until a bit transfer is needed.
void MachineLowerer::receive_piece(machine::Register to, const ValuePiece& piece, bool sign,
                   const AbiEntry* incoming, SourceLocation location,
                   std::vector<machine::Instruction>& code, bool bit_image) {
    const auto bits = to.mode.bits;
    const bool floating = current_.virtual_register_classes[to.id] ==
        machine::VirtualRegisterClass::Floating;
    const bool stack = piece.location.kind == LocationKind::Stack;
    const bool fp_carrier = stack ? floating : fpr_id(piece.location.reg).has_value();
    const bool normalize = !bit_image && !floating && !fp_carrier && bits < subtarget_.integer_register_bits() &&
        !abi_supplies_canonical(subtarget_, piece, bits, sign) &&
        !canonical_stack_word(subtarget_, piece, bits);
    auto raw = to;
    if (normalize || floating != fp_carrier) {
        raw = create_integer_temporary(current_, to.mode, location, "abi.piece");
        if (fp_carrier) current_.virtual_register_classes[raw.id] = machine::VirtualRegisterClass::Floating;
    }
    machine::Instruction capture;
    capture.location = location;
    capture.defs = {raw};
    if (stack) {
        capture.kind = machine::InstructionKind::Target;
        capture.opcode = incoming ? Opcode::IncomingLoad : Opcode::OutgoingLoad;
        capture.may_load = true;
        const auto offset = incoming ? callee_stack_offset(piece, *incoming) : piece.location.stack_offset;
        capture.operands = {immediate_operand(offset, 0,
            {piece.carrier_bits}, piece.extension == AbiExtensionKind::Sign)};
    } else {
        capture.kind = machine::InstructionKind::Copy;
        capture.uses = {machine::Register::physical_register(
            *physical_register_id(piece.location.reg), raw.mode)};
    }
    code.push_back(std::move(capture));
    if (floating != fp_carrier) {
        code.push_back(register_instruction(Opcode::Freinterpret, to, {raw}, location));
    } else if (normalize) {
        code.push_back(register_instruction(bits == 32 ? Opcode::Trunc :
            sign ? Opcode::Sext : Opcode::Zext, to, {raw}, location));
    }
}

// Join the pieces of a scalar in significance order. On a word CPU,
// the two words of a double enter its FPR pair independently.
void MachineLowerer::receive_scalar(machine::Register to, const std::vector<ValuePiece>& pieces, bool sign,
                    const AbiEntry* incoming, SourceLocation location,
                    std::vector<machine::Instruction>& code) {
    if (pieces.size() == 1) {
        receive_piece(to, pieces.front(), sign, incoming, location, code);
        return;
    }
    const bool floating = current_.virtual_register_classes[to.id] == machine::VirtualRegisterClass::Floating;
    const auto order = subtarget_.target().data_layout.byte_order;
    // Two aligned, packed stack words can be loaded as one doubleword.
    if (floating && to.mode.bits == 64 && pieces.size() == 2 && subtarget_.has_feature(Feature::Mips2)) {
        const auto& first = pieces[0].location.stack_offset < pieces[1].location.stack_offset ? pieces[0] : pieces[1];
        const auto& next = &first == &pieces[0] ? pieces[1] : pieces[0];
        if (first.location.kind == LocationKind::Stack && next.location.kind == LocationKind::Stack &&
            first.value_bits == 32 && first.carrier_bits == 32 &&
            next.value_bits == 32 && next.carrier_bits == 32 &&
            (incoming ? callee_stack_offset(first, *incoming) : first.location.stack_offset) % 8 == 0 &&
            next.location.stack_offset == first.location.stack_offset + 4 &&
            effective_piece_offset(first, 64, order) == (order == ByteOrder::Little ? 0 : 32) &&
            effective_piece_offset(next, 64, order) == (order == ByteOrder::Little ? 32 : 0)) {
            auto packed = first;
            packed.carrier_bits = packed.value_bits = 64;
            receive_piece(to, packed, sign, incoming, location, code);
            return;
        }
    }
    const auto word_bits = std::min<unsigned>(to.mode.bits, subtarget_.selected_integer_bits());
    const machine::IntegerMode mode{static_cast<std::uint16_t>(word_bits)};
    std::vector<std::optional<machine::Register>> words((to.mode.bits + word_bits - 1) / word_bits);
    for (const auto& piece : pieces) {
        const auto offset = effective_piece_offset(piece, to.mode.bits, subtarget_.target().data_layout.byte_order);
        const auto shift = offset % word_bits;
        if (offset >= to.mode.bits || shift + piece.value_bits > word_bits) {
            diagnostics_.error(location, "MIPS scalar ABI piece crosses a native word");
            return;
        }
        auto part = create_integer_temporary(current_, {piece.value_bits}, location, "abi.piece");
        receive_piece(part, piece, false, incoming, location, code);
        if (part.mode != mode) {
            auto extended = create_integer_temporary(current_, mode, location, "abi.part");
            code.push_back(register_instruction(shift && shift + piece.value_bits == word_bits ?
                Opcode::Reinterpret : Opcode::Zext, extended, {part}, location));
            part = extended;
        }
        if (shift) {
            auto shifted = create_integer_temporary(current_, mode, location, "abi.part");
            code.push_back(shift_instruction(Opcode::Shl, shifted, part, shift, location));
            part = shifted;
        }
        auto& word = words[offset / word_bits];
        if (word) {
            auto joined = create_integer_temporary(current_, mode, location, "abi.part");
            code.push_back(register_instruction(Opcode::Or, joined, {*word, part}, location));
            part = joined;
        }
        word = part;
    }
    for (auto& word : words) {
        if (word) continue;
        word = create_integer_temporary(current_, mode, location, "abi.zero");
        code.push_back(constant_instruction(*word, 0, location));
    }
    if (words.size() == 2) {
        code.push_back(register_instruction(Opcode::Freinterpret, to,
            {*words.front(), *words.back()}, location));
    } else if (floating) {
        code.push_back(register_instruction(Opcode::Freinterpret, to, {*words.front()}, location));
    } else {
        // Define the logical result with the final join.
        code.back().defs = {to};
    }
}

void MachineLowerer::select_variadic_saves(const hir::Function& entity, const AbiEntry& abi,
                           const SignatureLayout& layout, Instructions& code) {
    const auto save = [&](const AbiRegisterBank& bank, std::size_t index,
                          std::int64_t offset, bool incoming) {
        const auto& name = bank.arguments[index];
        const bool fp = fpr_id(name).has_value();
        if (fp && !subtarget_.has_feature(Feature::HardFloat)) return;
        const auto id = physical_register_id(name);
        if (!id) {
            diagnostics_.error(entity.location, "unknown MIPS variadic save register '" + name + "'");
            return;
        }
        const auto bits = fp && subtarget_.has_feature(Feature::SingleFloat) ? 32U : bank.register_bits;
        const auto reg = machine::Register::physical_register(*id, {static_cast<std::uint16_t>(bits)});
        if (!incoming) {
            // A single-only store still supplies the low word of the bank slot.
            if (bits < bank.register_bits && subtarget_.target().data_layout.byte_order == ByteOrder::Big)
                offset += (bank.register_bits - bits) / 8U;
            access_record(frame_record(*variadic_save_slot_), static_cast<unsigned>(offset), reg, false, false, entity.location, code);
            return;
        }
        auto store = target_instruction(Opcode::IncomingStore, entity.location);
        store.may_store = store.has_side_effects = true;
        store.operands = {register_operand(reg), immediate_operand(static_cast<std::uint64_t>(offset), 0, reg.mode)};
        store.uses = {reg};
        code.push_back(std::move(store));
    };
    const auto* home = abi_bank(abi, abi.variadic_home_bank);
    if (home && binds_variadic_kind(entity, abi, AbiVariadicStateKind::CursorAddress)) {
        const auto first = abi.variadic_home_base < 0 ?
            abi_cursor_count(layout.call.named_cursors, home->cursor) : 0U;
        for (std::size_t i = first; i < home->arguments.size(); ++i)
            save(*home, i, abi.variadic_home_base + std::int64_t(i) * abi.variadic_home_stride, true);
    }
    if (!variadic_save_slot_) return;
    for (const auto& name : abi.variadic_save_banks) {
        const auto* bank = abi_bank(abi, name);
        if (!bank) continue;
        const auto bytes = std::max(1U, bank->register_bits / 8U);
        const auto offset = variadic_save_bank_offset(abi, name);
        if (offset % bytes) {
            diagnostics_.error(entity.location, "MIPS variadic save bank '" + name +
                                                "' is not aligned to its register width");
            continue;
        }
        for (std::size_t i = 0; i < bank->arguments.size(); ++i)
            save(*bank, i, static_cast<std::int64_t>(offset + i * bytes), false);
    }
}

// Select each managed parameter directly from its ABI pieces. Register
// reads precede anything that may overwrite another incoming register.
std::size_t MachineLowerer::select_parameter_copies(const hir::Function& entity, const AbiEntry& abi) {
    if (entity.naked) return 0;
    const auto layout = classify_function_interface(entity, abi);
    if (!layout) return 0;
    std::vector<machine::Instruction> captures, hidden;
    select_variadic_saves(entity, abi, *layout, captures);
    for (const auto& [piece, pointer] : tail_input_pointers_)
        receive_piece(pointer, piece, true, &abi, entity.location, hidden);
    for (const auto& [index, pointer] : manual_channels_)
        receive_scalar(pointer, layout->call.arguments[index].pieces, true, &abi, entity.location, hidden);
    for (const auto& [index, pointer] : manual_output_pointers_)
        receive_piece(pointer, *layout->manual_outputs[index], true, &abi, entity.location, hidden);
    std::map<std::size_t, machine::Register> addressed_inputs;
    for (std::size_t index = 0; index < layout->call.arguments.size(); ++index) {
        const auto& parameter = entity.parameters[index];
        const auto& assignment = layout->call.arguments[index];
        if (!assignment.indirect || !named_endpoint(parameter.physical_location)) continue;
        const auto& piece = assignment.pieces.front();
        const auto& output = layout->manual_outputs[index];
        if (output && output->indirect_value_bits && output->location.reg == piece.location.reg) {
            addressed_inputs.emplace(index, manual_output_pointers_.at(index));
        } else {
            const auto pointer = abi_temporary(hir_.address_bits, false, parameter.location);
            receive_piece(pointer, piece, true, &abi, parameter.location, hidden);
            addressed_inputs.emplace(index, pointer);
        }
    }
    for (std::size_t i = 0; i < result_pointers_.size(); ++i) {
        receive_piece(result_pointers_[i], layout->results.front().pieces[i], true, &abi, entity.location, hidden);
    }
    if (result_pointer_home_ && !current_.stack_slots[result_pointer_home_->value].elided)
        access_record(frame_record(*result_pointer_home_), 0, result_pointers_.front(),
                      false, false, entity.location, hidden);
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        for (auto& value : block.instructions) {
            if (value.opcode != Opcode::Parameter && value.opcode != Opcode::Fparameter) {
                code.push_back(std::move(value));
                continue;
            }
            const auto index = std::get<machine::ImmediateOperand>(value.operands.front()).value;
            const auto& parameter = entity.parameters[index];
            const auto& assignment = layout->call.arguments[index];
            std::vector<machine::Instruction> selected;
            if (parameter.mode == ParameterMode::Out && named_endpoint(parameter.physical_location))
                continue;
            const auto automatic_channel = manual_channels_.find(index);
            const auto manual_channel = addressed_inputs.find(index);
            if (automatic_channel != manual_channels_.end() || manual_channel != addressed_inputs.end()) {
                if (parameter.mode == ParameterMode::Out) continue;
                const auto pointer = automatic_channel != manual_channels_.end()
                    ? automatic_channel->second : manual_channel->second;
                const RecordObject object{register_operand(pointer), record_alignment(parameter.type)};
                if (memory_value(parameter.type)) {
                    const auto slot = value.parameter_slot ? *value.parameter_slot
                        : aggregate_homes_.at(value.defs.front().id);
                    copy_record(frame_record(slot), 0, object, 0,
                                storage_size(hir_, parameter.type, subtarget_.target()),
                                value.location, selected);
                    if (!value.parameter_slot && !selected.empty()) selected.back().defs = value.defs;
                } else {
                    unsigned offset = 0;
                    if (value.input_projection) {
                        const auto& projection = *value.input_projection;
                        offset = subtarget_.target().data_layout.byte_order == ByteOrder::Little
                            ? projection.bit_offset
                            : type_bits(hir_, parameter.type) - projection.bit_offset - projection.bit_width;
                        offset /= 8U;
                    }
                    access_record(object, offset, value.defs.front(), true, false, value.location, selected);
                    if (!value.input_projection && is_signed_integer(hir_, parameter.type))
                        selected.back().opcode = Opcode::PointerLoadSigned;
                }
            } else if (value.parameter_byte_offset && value.defs.size() == 1) {
                const auto at = *value.parameter_byte_offset;
                const auto* piece = record_parameter_piece(assignment.pieces, at, 1, &diagnostics_, value.location);
                if (!piece) continue;
                auto projected = *piece;
                if (projected.location.kind == LocationKind::Stack) {
                    projected.location.stack_offset += at - piece->value_bit_offset / 8U;
                    projected.value_bits = projected.carrier_bits = value.defs.front().mode.bits;
                }
                receive_piece(value.defs.front(), projected, false, &abi, value.location, selected);
            } else if (value.parameter_address) {
                const auto& first = assignment.pieces.front();
                if (assignment.indirect) {
                    receive_piece(value.defs.front(), first, true, &abi, value.location, selected);
                } else {
                    auto address = target_instruction(Opcode::IncomingAddress, value.location);
                    address.defs = value.defs;
                    address.operands = {immediate_operand(callee_stack_offset(first, abi), 0,
                                                          value.defs.front().mode)};
                    selected.push_back(std::move(address));
                }
                selected.back().parameter_address = true;
            } else if ((parameter.mode == ParameterMode::In || named_endpoint(parameter.physical_location)) &&
                       memory_value(parameter.type)) {
                const auto slot = value.parameter_slot ? *value.parameter_slot : aggregate_homes_.at(value.defs.front().id);
                const auto object = frame_record(slot);
                for (const auto& piece : assignment.pieces) {
                    if (!piece.indirect_value_bits) {
                        transfer_record(object, piece, false, false, &abi, value.location, selected, captures);
                    } else {
                        auto pointer = abi_temporary(piece.value_bits, false, value.location);
                        receive_piece(pointer, piece, true, &abi, value.location, selected);
                        copy_record(object, piece.value_bit_offset / 8U,
                                    {register_operand(pointer), record_alignment(parameter.type)}, 0,
                                    piece.indirect_value_bits / 8U, value.location, selected);
                    }
                }
                if (!value.parameter_slot && !selected.empty()) selected.back().defs = value.defs;
            } else {
                const auto to = value.defs.front();
                const bool pointer = parameter.mode != ParameterMode::In && !manual_endpoint(parameter, false);
                const auto bits = pointer ? hir_.address_bits : type_bits(hir_, parameter.type);
                const bool sign = !value.input_projection && (pointer ||
                    is_signed_integer(hir_, parameter.type) || is_address_value(hir_, parameter.type));
                if (assignment.pieces.empty() || std::any_of(assignment.pieces.begin(), assignment.pieces.end(),
                    [](const ValuePiece& piece) {
                        return piece.location.kind == LocationKind::Register &&
                            !physical_register_id(piece.location.reg);
                    })) {
                    diagnostics_.error(value.location, "MIPS scalar parameter has no usable ABI placement");
                    continue;
                }
                if (value.input_projection) {
                    const auto projection = *value.input_projection;
                    const auto piece = std::find_if(assignment.pieces.begin(), assignment.pieces.end(),
                        [&](const ValuePiece& p) {
                            return effective_piece_offset(p, bits, subtarget_.target().data_layout.byte_order) ==
                                projection.bit_offset && p.value_bits == projection.bit_width;
                        });
                    if (piece == assignment.pieces.end()) {
                        diagnostics_.error(value.location, "MIPS parameter word has no matching ABI piece");
                        continue;
                    }
                    receive_piece(to, *piece, false, &abi, value.location, selected);
                } else {
                    receive_scalar(to, assignment.pieces, sign, &abi, value.location, selected);
                }
                if (selected.empty()) continue;
                if (!value.input_projection) selected.back().source_parameter = static_cast<std::uint32_t>(index);
            }
            for (auto& part : selected) {
                if (value.parameter_byte_offset && !part.defs.empty()) {
                    part.parameter_byte_offset = value.parameter_byte_offset;
                    part.parameter_memory = value.parameter_memory;
                }
                part.take_debug_place(value);
                part.inline_site = value.inline_site;
                (part.kind == machine::InstructionKind::Copy ? captures : code).push_back(std::move(part));
            }
        }
        block.instructions = std::move(code);
    }
    auto& entry = current_.blocks[current_.entry.value].instructions;
    for (auto& part : hidden) {
        if (part.kind == machine::InstructionKind::Copy) captures.push_back(std::move(part));
    }
    // Conversions of incoming pointers must follow all fixed-register reads.
    auto pos = entry.begin();
    for (auto& part : hidden) {
        if (part.kind != machine::InstructionKind::Copy) pos = entry.insert(pos, std::move(part)) + 1;
    }
    entry.insert(entry.begin(), std::make_move_iterator(captures.begin()),
                 std::make_move_iterator(captures.end()));
    return captures.size();
}

void MachineLowerer::select_record_returns(const hir::Function& entity) {
    if (!memory_value(entity.result_type)) return;
    const auto layout = own_interface_layout(current_);
    if (!layout || layout->results.size() != 1) return;
    const auto& assignment = layout->results.front();
    for (auto& block : current_.blocks) {
        if (block.instructions.empty() || block.instructions.back().kind != machine::InstructionKind::Return)
            continue;
        auto& ret = block.instructions.back();
        const bool in_place = ret.result_slot && ret.result_slot == result_pointer_home_;
        if (!ret.result_slot && ret.uses.empty()) continue;
        if (!ret.result_slot && !ret.returned_memory_alignment &&
            ret.uses.front().kind == machine::RegisterKind::Physical) continue;
        const auto object = ret.result_slot ? result_object(*ret.result_slot, entity.result_type)
            : ret.returned_memory_alignment ? RecordObject{ret.operands.front(), ret.returned_memory_alignment}
            : frame_record(aggregate_homes_.at(ret.uses.front().id));
        // Manual outputs are already in their registers. Keep them
        // live through the transfer of the record itself.
        std::vector<machine::Register> cells;
        if (hir::manual_interface(entity)) {
            const auto first = ret.result_slot ? 0U : 1U;
            cells.assign(ret.uses.begin() + first, ret.uses.end());
        }
        machine::Instruction* forwarded = nullptr;
        if (in_place && assignment.indirect && !hir::manual_interface(entity) &&
            block.instructions.size() >= 2) {
            auto& call = block.instructions[block.instructions.size() - 2];
            if (call.kind == machine::InstructionKind::Call && call.result_slot == ret.result_slot &&
                call.direct_callee && call.defs.empty() && !hir::manual_interface(hir_.function(*call.direct_callee))) {
                const auto site = classify_call_site(hir_, subtarget_, options_, call);
                const auto same = [](std::string_view a, std::string_view b) {
                    return physical_register_id(a) == physical_register_id(b);
                };
                if (site && site->second.results.size() == 1 &&
                    compatible_tail_result(assignment, site->second.results.front(), same,
                        [&](const auto& a, const auto& b) { return same_tail_piece(a, b, same); }, true)) {
                    call.forwards_result = true;
                    forwarded = &call;
                }
            }
        }
        ret.result_slot.reset();
        ret.returned_memory_alignment = 0;
        ret.operands.clear();
        ret.uses.clear();
        Instructions code, copies;
        for (std::size_t i = 0; i < assignment.pieces.size(); ++i) {
            const auto& piece = assignment.pieces[i];
            machine::Operand endpoint;
            if (assignment.indirect) {
                const auto pointer = result_pointers_[i];
                if (!in_place) copy_record({register_operand(pointer), record_alignment(entity.result_type)}, 0,
                    object, piece.value_bit_offset / 8U, piece.indirect_value_bits / 8U, ret.location, code);
                if (i || assignment.indirect_result_reg.empty()) continue;
                auto result = piece;
                result.location = {LocationKind::Register, assignment.indirect_result_reg};
                if (forwarded) {
                    // Read the address returned by the call, so the
                    // incoming pointer need not live across it.
                    const auto reg = machine::Register::physical_register(
                        *physical_register_id(result.location.reg), pointer.mode);
                    forwarded->defs.push_back(reg);
                    endpoint = register_operand(reg);
                } else {
                    endpoint = send_piece(pointer, result, true, ret.location, code, copies);
                }
            } else {
                endpoint = transfer_record(object, piece, true, true, nullptr, ret.location, code, copies);
            }
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&endpoint)) {
                ret.operands.push_back(endpoint);
                ret.uses.push_back(reg->value);
            }
        }
        ret.uses.insert(ret.uses.end(), cells.begin(), cells.end());
        for (auto& copy : copies) code.push_back(std::move(copy));
        for (auto& part : code) {
            part.inline_site = ret.inline_site;
            part.take_debug_place(ret);
        }
        block.instructions.insert(block.instructions.end() - 1, std::make_move_iterator(code.begin()),
                                  std::make_move_iterator(code.end()));
    }
}

bool MachineLowerer::uses_stack_result(const ReturnAssignment& result) {
    return !result.indirect && std::ranges::any_of(result.pieces, [](const auto& piece) {
        return piece.location.kind == LocationKind::Stack;
    });
}

// Calls define their ABI result registers. Read all of them before any
// conversion, including the extra result channels of a planned function.
void MachineLowerer::select_call_results(const ManualCallSites& cells) {
    const auto& caller = hir_.function(current_.source);
    const auto own = own_interface_layout(current_);
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            auto& call = block.instructions[i];
            const auto manual = cells.find({block.id.value, i});
            if (call.kind != machine::InstructionKind::Call ||
                (manual == cells.end() && !call.result_slot && (call.defs.empty() ||
                 call.defs.front().kind != machine::RegisterKind::Virtual))) {
                code.push_back(std::move(call));
                continue;
            }
            const auto callee = hir::call_signature(hir_, call.direct_callee, call.call_signature);
            const auto site = classify_call_site(hir_, subtarget_, options_, call);
            if (!site || !callee) {
                code.push_back(std::move(call));
                continue;
            }
            const auto& results = site->second.results;
            if (call.must_tail && !results.empty() && uses_stack_result(results.front())) {
                call.defs.clear();
                call.result_slot.reset();
                call.result_composition = machine::ResultComposition::None;
                code.push_back(std::move(call));
                continue;
            }
            const bool indirect = !results.empty() && results.front().indirect;
            if (!results.empty() && (results.size() != 1 ||
                (indirect && manual == cells.end()) ||
                results.front().pieces.empty() ||
                std::any_of(results.front().pieces.begin(), results.front().pieces.end(),
                    [](const ValuePiece& piece) {
                        return piece.location.kind == LocationKind::Register &&
                               !physical_register_id(piece.location.reg);
                    }))) {
                code.push_back(std::move(call));
                continue;
            }
            std::vector<machine::Instruction> after;
            const bool addressed_scalar = manual != cells.end() && manual->second.addressed_result;
            std::size_t definitions = indirect && !addressed_scalar ? call.defs.size() : 0;
            const auto memory_defs = std::span(call.defs).first(definitions);
            std::vector<machine::Register> fixed(memory_defs.begin(), memory_defs.end());
            if (addressed_scalar) {
                const auto object = frame_record(*manual->second.addressed_result);
                if (call.result_composition == machine::ResultComposition::Pieces) {
                    for (const auto& word : object_words(type_bits(hir_, callee->result_type)))
                        access_record(object, static_cast<unsigned>(word.location.stack_offset), call.defs[definitions++],
                                      true, false, call.location, after);
                } else {
                    access_record(object, 0, call.defs[definitions++], true, false, call.location, after);
                    if (is_signed_integer(hir_, callee->result_type))
                        after.back().opcode = Opcode::LoadSigned;
                }
            }
            if (!results.empty() && !indirect) {
                const auto& pieces = results.front().pieces;
                if (memory_value(callee->result_type) &&
                    call.result_composition != machine::ResultComposition::Pieces) {
                    const auto object = call.result_slot ? result_object(*call.result_slot, callee->result_type)
                        : frame_record(aggregate_homes_.at(call.defs.front().id));
                    for (const auto& piece : pieces)
                        transfer_record(object, piece, false, true, nullptr, call.location, after, after);
                    if (!call.result_slot && !after.empty()) after.back().defs = {call.defs[definitions++]};
                    call.result_slot.reset();
                } else if (call.result_composition == machine::ResultComposition::Pieces) {
                    if (call.defs.size() < pieces.size()) {
                        diagnostics_.error(call.location, "MIPS call result disagrees with its ABI pieces");
                        return;
                    }
                    for (const auto& piece : pieces)
                        receive_piece(call.defs[definitions++], piece, false, nullptr, call.location, after);
                } else {
                    const bool sign = is_signed_integer(hir_, callee->result_type) ||
                                      is_address_value(hir_, callee->result_type);
                    const auto destination = call.defs[definitions++];
                    const auto* entity = call.direct_callee ? &hir_.function(*call.direct_callee) : nullptr;
                    const auto* summary = entity && callee->result_type == entity->result_type &&
                            (destination.mode.bits == 8 || destination.mode.bits == 16) &&
                            pieces.size() == 1 && pieces.front().location.kind == LocationKind::Register &&
                            pieces.front().location.reg == "v0" &&
                            pieces.front().value_bit_offset == 0 &&
                            pieces.front().value_bits == destination.mode.bits &&
                            private_clobbers(*entity)
                        ? earlier_summary(*entity) : nullptr;
                    if (summary && summary->result_width <= destination.mode.bits) {
                        receive_piece(destination, pieces.front(), false, nullptr, call.location, after,
                                      /*bit_image=*/true);
                    } else {
                        receive_scalar(destination, pieces, sign, nullptr, call.location, after);
                    }
                    if (!after.empty()) call_result_types_.emplace(call.defs.front().id, callee->result_type);
                }
            }
            {
                const auto* entity = call.direct_callee ? &hir_.function(*call.direct_callee) : nullptr;
                for (std::size_t index = 0; index < callee->parameters.size(); ++index) {
                    const auto channel = entity ? planned_output(*entity, index) : std::nullopt;
                    if (!channel) continue;
                    const auto reg = physical_register_id(*channel);
                    if (!reg || definitions >= call.defs.size()) {
                        diagnostics_.error(call.location, "MIPS returned cell has no ABI register");
                        return;
                    }
                    machine::Instruction copy;
                    copy.location = call.location;
                    copy.kind = machine::InstructionKind::Copy;
                    copy.defs = {call.defs[definitions++]};
                    copy.uses = {machine::Register::physical_register(*reg, copy.defs.front().mode)};
                    after.push_back(std::move(copy));
                }
            }
            if (manual != cells.end()) {
                for (const auto& [slot, piece] : manual->second.outputs)
                    transfer_record(frame_record(slot), piece, false, true, nullptr,
                                    call.location, after, after);
            }
            if (definitions != call.defs.size()) {
                diagnostics_.error(call.location, "MIPS scalar call result has no ABI channel");
                return;
            }
            std::stable_partition(after.begin(), after.end(), [](const auto& part) {
                return part.kind == machine::InstructionKind::Copy;
            });
            for (auto& part : after) {
                part.inline_site = call.inline_site;
                part.take_debug_place(call);
                if (part.kind == machine::InstructionKind::Copy) fixed.push_back(part.uses.front());
            }
            const bool stack_result = std::any_of(after.begin(), after.end(), [](const auto& part) {
                return part.opcode == Opcode::OutgoingLoad;
            });
            // A result forwarded through identical registers stays there,
            // whether frame lowering subsequently chooses a sibling call
            // or an ordinary call and return.
            if (!stack_result && i + 1 < block.instructions.size() && own && results.size() == 1 &&
                own->results.size() == 1 && !own->results.front().indirect &&
                caller.result_type == callee->result_type && call.defs.size() == 1 &&
                block.instructions[i + 1].kind == machine::InstructionKind::Return &&
                block.instructions[i + 1].uses == call.defs &&
                block.instructions[i + 1].result_extension == machine::ExtensionKind::None &&
                compatible_result_pieces(own->results.front().pieces, results.front().pieces)) {
                auto& returned = block.instructions[i + 1];
                returned.uses = fixed;
                returned.operands.clear();
                for (const auto reg : fixed) returned.operands.push_back(register_operand(reg));
                after.clear();
            }
            call.defs = std::move(fixed);
            call.result_composition = machine::ResultComposition::None;
            code.push_back(std::move(call));
            for (auto& part : after) code.push_back(std::move(part));
        }
        block.instructions = std::move(code);
    }
}

bool MachineLowerer::floating_argument(machine::Register value) const {
    return value.kind == machine::RegisterKind::Physical
        ? value.id >= fpr_physical_base
        : current_.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Floating;
}

// Obtain the value of one classified piece in its carrier's bank.
// Legalized doublewords supply their word operands separately.
machine::Register MachineLowerer::argument_piece(const machine::Operand& operand, const ValuePiece& piece,
                                 unsigned bits, bool extract, SourceLocation location,
                                 std::vector<machine::Instruction>& code) {
    machine::Register source;
    if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
        source = reg->value;
    } else {
        source = abi_temporary(hir_.address_bits, false, location);
        auto address = target_instruction(Opcode::StackAddress, location);
        address.operands = {operand};
        address.defs = {source};
        code.push_back(std::move(address));
    }
    const bool stack = piece.location.kind == LocationKind::Stack;
    if (!stack && source.kind == machine::RegisterKind::Physical &&
        source.id == physical_register_id(piece.location.reg)->value) return source;

    const auto convert = [&](machine::TargetOpcodeId opcode, unsigned width, bool fp = false) {
        const auto to = abi_temporary(width, fp, location);
        code.push_back(register_instruction(opcode, to, {source}, location));
        source = to;
    };
    if (extract) {
        const auto shift = effective_piece_offset(piece, bits, subtarget_.target().data_layout.byte_order);
        // A word CPU transfers a double as two words. An FR=0
        // double occupies a pair even on a doubleword CPU. An FR=1
        // double occupies one register, so shift its 64-bit image.
        const bool word_transfer = !subtarget_.has_feature(Feature::Mips3) || paired_fprs(subtarget_);
        if (word_transfer && floating_argument(source) && source.mode.bits == 64 && piece.value_bits == 32) {
            convert(Opcode::Freinterpret, 32);
            code.back().input_projection = machine::ValueProjection{static_cast<std::uint16_t>(shift), 32};
        } else {
            if (floating_argument(source)) convert(Opcode::Freinterpret, source.mode.bits);
            if (shift) {
                const auto part = abi_temporary(source.mode.bits, false, location);
                code.push_back(shift_instruction(Opcode::ShrU, part, source, shift, location));
                source = part;
            }
            if (source.mode.bits != piece.value_bits) convert(Opcode::Trunc, piece.value_bits);
        }
    }
    const bool fp_carrier = !stack && fpr_id(piece.location.reg).has_value();
    if (!stack && fp_carrier != floating_argument(source)) {
        convert(Opcode::Freinterpret, source.mode.bits, fp_carrier);
    }
    if (floating_argument(source)) return source;
    const bool signed_word = piece.promotion == AbiExtensionKind::Sign &&
        source.mode.bits == 32 && subtarget_.has_feature(Feature::Mips3);
    if (!signed_word && piece.promotion != AbiExtensionKind::None &&
        source.mode.bits < piece.carrier_bits) {
        convert(piece.promotion == AbiExtensionKind::Sign ? Opcode::Sext : Opcode::Zext, piece.carrier_bits);
    }
    if (!stack && piece.extension != AbiExtensionKind::None &&
        piece.carrier_bits < subtarget_.integer_register_bits() &&
        !(piece.carrier_bits == 32 && piece.extension == AbiExtensionKind::Sign)) {
        if (source.mode.bits != piece.carrier_bits) convert(Opcode::Trunc, piece.carrier_bits);
        convert(piece.extension == AbiExtensionKind::Sign ? Opcode::Sext : Opcode::Zext,
                subtarget_.integer_register_bits());
    }
    return source;
}

// Select the register reads and memory writes of a classified call together.
// Preparations and stack stores precede every write of a fixed register.
machine::Register MachineLowerer::tail_input_pointer(const ValuePiece& piece, SourceLocation location) {
    for (const auto& [saved, pointer] : tail_input_pointers_) {
        if (same_tail_location(saved.location, piece.location, [](auto a, auto b) {
            return physical_register_id(a) == physical_register_id(b);
        })) return pointer;
    }
    const auto pointer = abi_temporary(hir_.address_bits, false, location);
    tail_input_pointers_.emplace_back(piece, pointer);
    return pointer;
}

void MachineLowerer::select_call_arguments(ManualCallSites& cells) {
    const auto& caller = hir_.function(current_.source);
    const auto own = std::ranges::any_of(source_->values, &mir::ManagedValue::must_tail)
        ? own_interface_layout(current_) : std::nullopt;
    std::unordered_map<std::uint32_t, machine::StackSlotOperand> frames;
    for (const auto& block : current_.blocks) for (const auto& value : block.instructions) {
        if (value.opcode == Opcode::StackAddress && value.defs.size() == 1)
            frames.emplace(value.defs.front().id, std::get<machine::StackSlotOperand>(value.operands.front()));
    }
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        for (auto& call : block.instructions) {
            if (call.kind != machine::InstructionKind::Call) {
                code.push_back(std::move(call));
                continue;
            }
            const auto signature = hir::call_signature(hir_, call.direct_callee, call.call_signature);
            const auto site = classify_call_site(hir_, subtarget_, options_, call);
            if (!signature || !site || call.operands.empty() ||
                (call.call_argument_types.empty() &&
                 !(call.must_tail && !call.direct_callee) &&
                 site->second.call.implicit_register_values.empty() &&
                 (site->second.results.empty() || !site->second.results.front().indirect))) {
                code.push_back(std::move(call));
                continue;
            }
            const auto& arguments = site->second.call.arguments;
            const auto* callee = call.direct_callee ? &hir_.function(*call.direct_callee) : nullptr;
            const auto manual_cell = [&](std::size_t index) {
                return !site->second.manual_outputs.empty() && index < signature->parameters.size() &&
                    named_endpoint(signature->parameters[index].physical_location);
            };
            const auto skip = [&](std::size_t index) {
                return (callee && planned_unread(*callee, index)) ||
                    ((manual_cell(index) || (callee && planned_output(*callee, index))) &&
                     signature->parameters[index].mode == ParameterMode::Out);
            };
            bool supported = arguments.size() == call.call_argument_types.size();
            for (std::size_t i = 0; supported && i < arguments.size(); ++i) {
                if (skip(i)) continue;
                const auto& assignment = arguments[i];
                const auto range = machine::call_argument_operands(call, i);
                const bool by_reference = i < signature->parameters.size() &&
                    signature->parameters[i].mode != ParameterMode::In;
                const bool from_record = manual_cell(i) ||
                    (!call.call_memory_alignments.empty() && call.call_memory_alignments[i]) ||
                    register_record_argument(hir_, current_, call, i, assignment);
                const auto* input = std::get_if<machine::RegisterOperand>(&call.operands[range.first]);
                const bool home = input && input->value.kind == machine::RegisterKind::Virtual &&
                    aggregate_homes_.contains(input->value.id);
                supported = (home || from_record || by_reference || (!memory_value(call.call_argument_types[i]) &&
                    (!is_vector(hir_, call.call_argument_types[i]) || in_fpr(call.call_argument_types[i])))) &&
                    (!assignment.indirect || from_record || home) && !assignment.pieces.empty() &&
                    (range.count == 1 || range.count == assignment.pieces.size());
                for (std::size_t j = 0; supported && j < assignment.pieces.size(); ++j) {
                    const auto& piece = assignment.pieces[j];
                    const auto& op = call.operands[range.first + (range.count == 1 ? 0 : j)];
                    const auto* reg = std::get_if<machine::RegisterOperand>(&op);
                    supported = (piece.location.kind == LocationKind::Stack || physical_register_id(piece.location.reg)) &&
                        (reg || std::holds_alternative<machine::StackSlotOperand>(op));
                    if (reg && !home && !floating_argument(reg->value) && reg->value.mode.bits > subtarget_.selected_integer_bits())
                        supported = false;
                }
            }
            if (!supported) {
                diagnostics_.error(call.location, "MIPS call has an unsupported ABI argument carrier");
                code.push_back(std::move(call));
                continue;
            }
            const auto location = call.location;
            const auto first = code.size();
            std::vector<machine::Instruction> stores, copies;
            std::vector<machine::Operand> operands{call.operands.front()};
            std::vector<std::uint16_t> counts;
            std::vector<machine::Register> extra_inputs;
            unsigned snapshot_size = 0;
            ManualCallCells returned;
            const auto reject = [&](std::string_view condition) {
                diagnostics_.error(location, "MIPS cannot satisfy musttail: " + std::string(condition));
            };
            std::optional<TailCopyStorage> storage;
            std::vector<const ValuePiece*> incoming_buffers;
            const mir::ManagedValue* managed_tail = nullptr;
            if (call.must_tail && own) {
                const auto& source_block = source_->blocks[block.id.value];
                const auto tail_id = std::ranges::find_if(source_block.values, [&](auto id) {
                    return source_->values[id.value].must_tail;
                });
                managed_tail = &source_->values[tail_id->value];

                storage.emplace(own->call, site->second.call);
                for (const auto& output : own->manual_outputs)
                    if (output && output->location.kind == LocationKind::Stack && !output->indirect_value_bits)
                        storage->reserve_through(output->location.stack_offset + (output->value_bits + 7U) / 8U);
                for (const auto& arg : own->call.arguments) {
                    if (!arg.indirect || caller.parameters[arg.argument_index].mode != ParameterMode::In) continue;
                    for (const auto& piece : arg.pieces) {
                        if (piece.callee_copies) continue;
                        storage->buffers.push_back({(piece.indirect_value_bits + 7U) / 8U,
                            std::max(1U, arg.value.alignment_bits / 8U)});
                        incoming_buffers.push_back(&piece);
                    }
                }
                if (!call.direct_callee) {
                    const auto t9 = machine::Register::physical_register({25}, {hir_.address_bits});
                    if (layout_uses_register(site->second, "t9")) {
                        reject("the callee also uses the indirect target register for an ABI endpoint");
                    } else {
                        const auto input = std::get<machine::RegisterOperand>(operands.front()).value;
                        copies.push_back(copy_instruction(t9, input, location));
                        operands.front() = register_operand(t9);
                    }
                }
            }
            if (call.must_tail && !site->second.results.empty() && site->second.results.front().indirect) {
                const auto& pieces = site->second.results.front().pieces;
                if (pieces.size() != result_pointers_.size()) {
                    reject("caller and callee result locations are incompatible");
                } else {
                    for (std::size_t i = 0; i < pieces.size(); ++i) {
                        const auto op = send_piece(result_pointers_[i], pieces[i], false, location, stores, copies);
                        if (const auto* reg = std::get_if<machine::RegisterOperand>(&op))
                            extra_inputs.push_back(reg->value);
                    }
                }
                call.result_slot.reset();
                call.defs.clear();
            } else if (!site->second.results.empty() && site->second.results.front().indirect) {
                if (!memory_value(signature->result_type)) {
                    const auto bytes = storage_size(hir_, signature->result_type, subtarget_.target());
                    const auto alignment = record_alignment(signature->result_type);
                    const auto home = transfer_area(scalar_result_home_, "$abi.result", 0, bytes, alignment, location);
                    returned.addressed_result = std::get<machine::StackSlotOperand>(home.base).slot;
                }
                const auto object = returned.addressed_result ? frame_record(*returned.addressed_result)
                    : call.result_slot ? result_object(*call.result_slot, signature->result_type)
                    : frame_record(aggregate_homes_.at(call.defs.front().id));
                for (const auto& piece : site->second.results.front().pieces) {
                    auto op = send_pointer(object, piece.value_bit_offset / 8U, piece, location, stores, copies);
                    if (const auto* reg = std::get_if<machine::RegisterOperand>(&op))
                        extra_inputs.push_back(reg->value);
                }
                call.result_slot.reset();
            }
            for (std::size_t i = 0; i < arguments.size(); ++i) {
                const auto range = machine::call_argument_operands(call, i);
                const auto& pieces = arguments[i].pieces;
                std::optional<RecordObject> record, forwarded_channel;
                const bool forwarding_cell = call.must_tail && i < signature->parameters.size() &&
                    signature->parameters[i].mode != ParameterMode::In &&
                    std::holds_alternative<machine::StackSlotOperand>(call.operands[range.first]);
                if (forwarding_cell) {
                    const auto slot = std::get<machine::StackSlotOperand>(call.operands[range.first]).slot;
                    record = frame_record(slot);
                    const auto index = *source_->slots[slot.value].source_parameter;
                    const auto& in = own->manual_outputs[index];
                    const auto* out = site->second.manual_outputs.empty() || !site->second.manual_outputs[i]
                        ? nullptr : &*site->second.manual_outputs[i];
                    if (const auto found = manual_channels_.find(index); found != manual_channels_.end()) {
                        forwarded_channel = RecordObject{register_operand(found->second), record->alignment};
                    } else if (in && in->indirect_value_bits) {
                        forwarded_channel = RecordObject{register_operand(manual_output_pointers_.at(index)), record->alignment};
                    }
                    if (!out || out->indirect_value_bits) {
                        if (!forwarded_channel) {
                            reject("caller and callee parameter output channels are incompatible");
                        } else {
                            if (signature->parameters[i].mode == ParameterMode::InOut)
                                copy_record(*forwarded_channel, 0, *record, 0,
                                            storage_size(hir_, call.call_argument_types[i], subtarget_.target()),
                                            location, stores);
                            if (out && (pieces.empty() || !pieces.front().indirect_value_bits ||
                                !same_tail_location(pieces.front().location, out->location, std::equal_to<>{}))) {
                                const auto op = send_pointer(*forwarded_channel, 0, *out, location, stores, copies);
                                if (const auto* reg = std::get_if<machine::RegisterOperand>(&op))
                                    extra_inputs.push_back(reg->value);
                            }
                        }
                    } else if (!in || !same_tail_piece(*in, *out, std::equal_to<>{})) {
                        reject("caller and callee parameter output channels are incompatible");
                    }
                } else if (call.must_tail && manual_cell(i) &&
                           signature->parameters[i].mode != ParameterMode::In) {
                    // The automatic caller has already published an inout
                    // value through its forwarded pointer.
                    const auto& out = site->second.manual_outputs[i];
                    if (!out || !out->indirect_value_bits) {
                        reject("caller and callee parameter output channels are incompatible");
                    } else {
                        const auto pointer = std::get<machine::RegisterOperand>(call.operands[range.first]).value;
                        forwarded_channel = RecordObject{register_operand(pointer), record_alignment(call.call_argument_types[i])};
                        record = forwarded_channel;
                        if (pieces.empty() || !pieces.front().indirect_value_bits ||
                            !same_tail_location(pieces.front().location, out->location, std::equal_to<>{})) {
                            const auto op = send_pointer(*forwarded_channel, 0, *out, location, stores, copies);
                            if (const auto* reg = std::get_if<machine::RegisterOperand>(&op))
                                extra_inputs.push_back(reg->value);
                        }
                    }
                } else if (manual_cell(i)) {
                    const auto slot = std::get<machine::StackSlotOperand>(call.operands[range.first]).slot;
                    record = frame_record(slot);
                    if (const auto& output = site->second.manual_outputs[i]) {
                        if (!output->indirect_value_bits) {
                            returned.outputs.emplace_back(slot, *output);
                        } else if (pieces.empty() || !pieces.front().indirect_value_bits ||
                                   pieces.front().location.reg != output->location.reg) {
                            const auto op = send_pointer(*record, 0, *output, location, stores, copies);
                            extra_inputs.push_back(std::get<machine::RegisterOperand>(op).value);
                        }
                    }
                }
                if (skip(i)) {
                    operands.push_back(immediate_operand(0, 0, machine::i32));
                    counts.push_back(1);
                    continue;
                }
                if (!record && !call.call_memory_alignments.empty() && call.call_memory_alignments[i]) {
                    const auto source = std::get<machine::RegisterOperand>(call.operands[range.first]).value;
                    record = RecordObject{register_operand(source), call.call_memory_alignments[i]};
                    if (const auto it = frames.find(source.id); it != frames.end()) {
                        record->base = it->second;
                    } else {
                        record = transfer_base(*record, type_bits(hir_, call.call_argument_types[i]) / 8U,
                                               location, stores);
                    }
                }
                if (!record) {
                    const auto* reg = std::get_if<machine::RegisterOperand>(&call.operands[range.first]);
                    if (reg && reg->value.kind == machine::RegisterKind::Virtual &&
                        aggregate_homes_.contains(reg->value.id)) record = frame_record(aggregate_homes_.at(reg->value.id));
                }
                const bool prepared = call.debug_call &&
                    source_->values[call.debug_call->value].call_arguments[i].prepared;
                const auto start = stores.size();
                counts.push_back(static_cast<std::uint16_t>(pieces.size()));
                const auto publish = [&](const ValuePiece& piece, std::size_t j) -> machine::Operand {
                    if (managed_tail && piece.location.kind == LocationKind::Register &&
                        !piece.indirect_value_bits && pieces.size() == 1 && arguments[i].shadows.empty() &&
                        i < signature->parameters.size() && signature->parameters[i].mode == ParameterMode::In) {
                        const auto unit = physical_register_id(piece.location.reg);
                        const auto same_register = [&](std::string_view a, std::string_view b) {
                            return physical_register_id(a) == physical_register_id(b);
                        };
                        const auto* source = tail_entry_parameter(*source_, managed_tail->call_arguments[i]);
                        const bool custom = callee && managed_fully_custom(hir_, *callee);
                        const auto declared = [&](const auto& names) {
                            return std::ranges::any_of(names, [&](const auto& name) {
                                return same_register(name, piece.location.reg);
                            });
                        };
                        const bool written = (custom ? manual_writes(subtarget_, hir_, *callee).test(unit->value)
                                                     : abi_clobbers(*site->first, piece.location.reg, false)) ||
                            declared(signature->clobbers) || std::ranges::any_of(site->second.results, [&](const auto& result) {
                                return std::ranges::any_of(result.pieces, [&](const auto& p) {
                                    return p.location.kind == LocationKind::Register &&
                                        same_register(p.location.reg, piece.location.reg);
                                });
                            });
                        if (!written && source && source->parameter_index < own->call.arguments.size()) {
                            const auto& incoming = own->call.arguments[source->parameter_index];
                            if (!incoming.indirect && incoming.pieces.size() == 1 &&
                                same_tail_piece(incoming.pieces.front(), piece, same_register)) {
                                std::erase_if(call.clobbers, [&](const auto& reg) { return reg.id == unit->value; });
                                const auto bits = custom ? subtarget_.integer_register_bits()
                                    : gpr_preserved_view_bits(*site->first, piece.location.reg,
                                                              subtarget_.integer_register_bits());
                                if (unit->value < fpr_physical_base && bits < subtarget_.integer_register_bits())
                                    call.call_preserved_views.push_back(machine::Register::physical_register(
                                        *unit, {static_cast<std::uint16_t>(bits)}));
                                return register_operand(machine::Register::physical_register(*unit, {piece.value_bits}));
                            }
                        }
                    }
                    const auto& op = call.operands[range.first + (range.count == 1 ? 0 : j)];
                    const auto bits = i < signature->parameters.size() && signature->parameters[i].mode != ParameterMode::In &&
                        !manual_endpoint(signature->parameters[i], true)
                        ? hir_.address_bits : type_bits(hir_, call.call_argument_types[i]);
                    if (forwarded_channel && !manual_cell(i))
                        return send_pointer(*forwarded_channel, 0, piece, location, stores, copies);
                    if (prepared && !piece.indirect_value_bits && piece.location.kind == LocationKind::Stack)
                        return immediate_operand(piece.location.stack_offset, 0, machine::i32);
                    if (record && piece.indirect_value_bits) {
                        auto object = *record;
                        unsigned at = piece.value_bit_offset / 8U;
                        if (call.must_tail) {
                            const auto* out = site->second.manual_outputs.empty() || !site->second.manual_outputs[i]
                                ? nullptr : &*site->second.manual_outputs[i];
                            if (forwarded_channel && out && same_tail_location(piece.location, out->location, std::equal_to<>{}))
                                return send_pointer(*forwarded_channel, 0, piece, location, stores, copies);
                            const auto bytes = (piece.indirect_value_bits + 7U) / 8U;
                            const auto alignment = record_alignment(call.call_argument_types[i]);
                            const auto target = storage ? storage->take(bytes, alignment) : std::nullopt;
                            if (target) {
                                machine::Register pointer;
                                if (target->buffer) {
                                    pointer = tail_input_pointer(*incoming_buffers[*target->buffer], location);
                                } else {
                                    pointer = abi_temporary(hir_.address_bits, false, location);
                                    auto address = target_instruction(Opcode::IncomingAddress, location);
                                    address.defs = {pointer};
                                    address.operands = {immediate_operand(target->stack_offset +
                                        site->first->return_address_bytes, 0, pointer.mode)};
                                    stores.push_back(std::move(address));
                                }
                                const RecordObject snapshot{register_operand(pointer), alignment};
                                copy_record(snapshot, 0, object, at, bytes, location, stores);
                                object = snapshot;
                                at = 0;
                            } else {
                                reject("a by-address argument has no surviving copy storage");
                            }
                        } else if (!piece.callee_copies && !prepared && !manual_cell(i)) {
                            const auto alignment = record_alignment(call.call_argument_types[i]);
                            snapshot_size = ((snapshot_size + alignment - 1U) / alignment) * alignment;
                            const auto bytes = piece.indirect_value_bits / 8U;
                            auto snapshot = transfer_area(argument_copies_, "$argument.copies", snapshot_size, bytes, alignment, location);
                            copy_record(snapshot, 0, object, at, bytes, location, stores);
                            object = snapshot;
                            at = 0;
                            snapshot_size += bytes;
                        } else if (const auto* slot = std::get_if<machine::StackSlotOperand>(&object.base)) {
                            const auto owner = current_.stack_slots[slot->slot.value].spill_for;
                            if (owner) extra_inputs.push_back(machine::Register::virtual_register(
                                *owner, current_.virtual_registers[owner->value]));
                        }
                        return send_pointer(object, at, piece, location, stores, copies);
                    }
                    if (record) {
                        if (manual_cell(i) && piece.location.kind == LocationKind::Register &&
                            pieces.size() == 1 && !memory_value(call.call_argument_types[i])) {
                            const auto type = call.call_argument_types[i];
                            auto data = cell_temporary(type, location);
                            access_record(*record, 0, data, true, false, location, stores);
                            if (is_signed_integer(hir_, type)) stores.back().opcode = Opcode::LoadSigned;
                            data = argument_piece(register_operand(data), piece, bits, false, location, stores);
                            return send_piece(data, piece, false, location, stores, copies);
                        }
                        return transfer_record(*record, piece, true, false, nullptr, location, stores, copies);
                    }
                    const bool extract = range.count == 1 &&
                        !register_record_argument(hir_, current_, call, i, arguments[i]) &&
                        (pieces.size() > 1 || piece.value_bits < bits);
                    const auto source = argument_piece(op, piece, bits, extract, location, code);
                    return send_piece(source, piece, false, location, stores, copies);
                };
                for (std::size_t j = 0; j < pieces.size(); ++j) {
                    const auto& piece = pieces[j];
                    const auto before = copies.size();
                    const auto endpoint = publish(piece, j);
                    operands.push_back(endpoint);
                    if (arguments[i].shadows.empty() || piece.location.kind != LocationKind::Register)
                        continue;
                    // A shadow carries the prepared bits, including an indirect
                    // pointer to the same caller-owned snapshot.
                    const auto carrier = copies.size() == before
                        ? std::get<machine::RegisterOperand>(endpoint).value : copies.back().uses.front();
                    for (const auto& shadow : arguments[i].shadows) {
                        if (piece.value_bit_offset != shadow.value_bit_offset || piece.value_bits != shadow.value_bits)
                            continue;
                        if (!physical_register_id(shadow.location.reg)) {
                            diagnostics_.error(location, "unknown MIPS variadic shadow register");
                            continue;
                        }
                        const auto source = argument_piece(register_operand(carrier), shadow,
                                                           carrier.mode.bits, false, location, stores);
                        extra_inputs.push_back(std::get<machine::RegisterOperand>(
                            send_piece(source, shadow, false, location, stores, copies)).value);
                    }
                }
                if (record && !arguments[i].indirect) interleave_transfers(stores, start);
            }
            for (const auto& hidden : site->second.call.implicit_register_values) {
                const auto physical = gpr_id(hidden.reg);
                if (!physical) {
                    diagnostics_.error(location, "MIPS variadic count requires a general register");
                    continue;
                }
                const auto count = abi_temporary(hidden.bits, false, location);
                code.push_back(constant_instruction(count, hidden.value, location));
                ValuePiece piece;
                piece.location.reg = hidden.reg;
                piece.value_bits = piece.carrier_bits = count.mode.bits;
                extra_inputs.push_back(std::get<machine::RegisterOperand>(
                    send_piece(count, piece, false, location, stores, copies)).value);
            }
            if (call.must_tail)
                std::stable_partition(stores.begin(), stores.end(), [](const auto& part) {
                    return part.opcode != Opcode::OutgoingStore;
                });
            for (auto* group : {&stores, &copies}) for (auto& part : *group) {
                code.push_back(std::move(part));
            }
            for (std::size_t k = first; k < code.size(); ++k) {
                code[k].inline_site = call.inline_site;
                code[k].take_debug_place(call);
            }
            call.fixed_arguments = true;
            call.operands = std::move(operands);
            call.call_argument_pieces = std::move(counts);
            if (call.must_tail) {
                for (auto reg : call.uses)
                    if (reg.kind == machine::RegisterKind::Physical) extra_inputs.push_back(reg);
            }
            call.uses = std::move(extra_inputs);
            for (const auto& op : call.operands)
                if (const auto* reg = std::get_if<machine::RegisterOperand>(&op)) call.uses.push_back(reg->value);
            if (returned.addressed_result || !returned.outputs.empty())
                cells.emplace(std::pair{block.id.value, code.size()}, std::move(returned));
            code.push_back(std::move(call));
        }
        block.instructions = std::move(code);
    }
}

void MachineLowerer::rematerialize_call_constants(const mir::ManagedValue& value, machine::Instruction& call) {
    // An integer constant takes a fresh register at each call, so it
    // occupies no register across the calls that pass it. The constants
    // come before every copy, since a home's store would pass through
    // scratch registers that an ABI may pass arguments in.
    if (!options_.rematerialize || call.operands.size() != value.call_arguments.size() + 1) return;
    for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
        auto* reg_operand = std::get_if<machine::RegisterOperand>(&call.operands[index + 1]);
        if (!reg_operand || !value.call_arguments[index].value) continue;
        auto& operand = *reg_operand;
        const auto argument = *value.call_arguments[index].value;
        const auto& passed = source_->values[argument.value];
        if (passed.kind != mir::ValueKind::ConstantInteger ||
            operand.value != reg(argument) ||
            current_.virtual_register_classes[operand.value.id] !=
                machine::VirtualRegisterClass::Integer ||
            !single_instruction_constant(passed.integer, passed.integer_high,
                                         operand.value.mode.bits)) {
            continue;
        }
        const auto fresh = create_integer_temporary(current_, {operand.value.mode.bits},
                                                    value.location, "argument");
        auto constant = target_instruction(Opcode::Constant, value.location);
        constant.operands.push_back(immediate_operand(
            passed.integer, passed.integer_high, fresh.mode,
            is_signed_integer(hir_, passed.type)));
        constant.defs.push_back(fresh);
        prelude_.push_back(std::move(constant));
        operand.value = fresh;
    }
    call.uses.clear();
    for (const auto& operand : call.operands)
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) call.uses.push_back(reg->value);
}

void MachineLowerer::promote_call_arguments(const mir::ManagedValue& value,
                            machine::Instruction& call) {
    const auto narrow = [](const machine::Operand& operand) {
        const auto* source = std::get_if<machine::RegisterOperand>(&operand);
        return source && source->value.mode.bits < 32;
    };
    if (std::none_of(call.operands.begin() + 1, call.operands.end(), narrow)) return;
    const auto site = classify_call_site(hir_, subtarget_, options_, call);
    if (!site || site->second.call.arguments.size() != value.call_arguments.size() ||
        call.operands.size() != value.call_arguments.size() + 1) {
        return;
    }
    for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
        const auto& assignment = site->second.call.arguments[index];
        const auto& argument = value.call_arguments[index];
        auto* operand = std::get_if<machine::RegisterOperand>(&call.operands[index + 1]);
        if (!operand || !argument.value || assignment.indirect ||
            assignment.pieces.size() != 1) {
            continue;
        }
        operand->value = promote(*argument.value, assignment.pieces.front(), value.location);
    }
    call.uses.clear();
    for (const auto& operand : call.operands) {
        if (const auto* source = std::get_if<machine::RegisterOperand>(&operand))
            call.uses.push_back(source->value);
    }
}

} // namespace detail

} // namespace cross::mips
