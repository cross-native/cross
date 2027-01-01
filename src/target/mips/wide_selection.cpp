// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

machine::Instruction MachineLowerer::shift_instruction(machine::TargetOpcodeId opcode,
                                       machine::Register to,
                                       machine::Register from,
                                       unsigned amount,
                                       SourceLocation location) const {
    auto result = target_instruction(opcode, location);
    result.operands = {register_operand(from),
                       immediate_operand(amount, 0, machine::i32)};
    result.uses = {from};
    result.defs = {to};
    return result;
}

// The value bits of one ABI piece of a 128-bit value, from its halves.
machine::Register MachineLowerer::wide_piece(const WidePair& halves, const ValuePiece& piece,
                             SourceLocation location,
                             std::vector<machine::Instruction>& code) {
    const auto offset = effective_piece_offset(
        piece, 128, subtarget_.target().data_layout.byte_order);
    if (piece.value_bits == 0 || piece.value_bits > 64 ||
        offset % 64 + piece.value_bits > 64) {
        diagnostics_.error(location,
                           "MIPS carries a 128-bit integer only in pieces "
                           "within its 64-bit halves");
        return halves.first;
    }
    auto source = offset < 64 ? halves.first : halves.second;
    if (offset % 64 != 0) {
        const auto shifted = create_integer_temporary(
            current_, machine::i64, location, "wide.piece");
        code.push_back(shift_instruction(Opcode::ShrU, shifted, source,
                                         offset % 64, location));
        source = shifted;
    }
    if (piece.value_bits == 64) return source;
    const auto narrow = create_integer_temporary(
        current_, {piece.value_bits}, location, "wide.piece");
    code.push_back(register_instruction(Opcode::Trunc, narrow, {source},
                                        location));
    return narrow;
}

machine::Register MachineLowerer::wide_piece(mir::ValueId id, const ValuePiece& piece,
                             SourceLocation location,
                             std::vector<machine::Instruction>& code) {
    if (subtarget_.has_feature(Feature::Mips3))
        return wide_piece(wide_halves(id, location), piece, location, code);
    const auto bits = type_bits(hir_, source_->values[id.value].type);
    const auto offset = effective_piece_offset(
        piece, bits, subtarget_.target().data_layout.byte_order);
    const auto& words = wide_registers_.at(id.value);
    if (piece.value_bits == 0 || offset % 32 + piece.value_bits > 32) {
        diagnostics_.error(location, "MIPS wide integer ABI piece exceeds a word");
        return words.front();
    }
    auto part = words[offset / 32];
    if (offset % 32 != 0) {
        const auto shifted = create_integer_temporary(current_, machine::i32,
                                                       location, "wide.piece");
        code.push_back(shift_instruction(Opcode::ShrU, shifted, part, offset % 32, location));
        part = shifted;
    }
    if (piece.value_bits == 32) return part;
    const auto narrow = create_integer_temporary(current_, {piece.value_bits},
                                                  location, "wide.piece");
    code.push_back(register_instruction(Opcode::Trunc, narrow, {part}, location));
    return narrow;
}

// The halves of a 128-bit value from registers holding its ABI pieces.
void MachineLowerer::compose_wide(const WidePair& halves,
                  const std::vector<std::pair<machine::Register,
                                              const ValuePiece*>>& pieces,
                  SourceLocation location,
                  std::vector<machine::Instruction>& code) {
    const auto order = subtarget_.target().data_layout.byte_order;
    for (const unsigned half : {0U, 1U}) {
        const auto target = half == 0 ? halves.first : halves.second;
        std::optional<machine::Register> value;
        for (const auto& [source, piece] : pieces) {
            const auto offset = effective_piece_offset(*piece, 128, order);
            if (offset / 64 != half) continue;
            auto part = source;
            if (part.mode.bits != 64) {
                const auto wide = create_integer_temporary(
                    current_, machine::i64, location, "wide.part");
                code.push_back(register_instruction(Opcode::Zext, wide,
                                                    {part}, location));
                part = wide;
            }
            if (offset % 64 != 0) {
                const auto shifted = create_integer_temporary(
                    current_, machine::i64, location, "wide.part");
                code.push_back(shift_instruction(Opcode::Shl, shifted, part,
                                                 offset % 64, location));
                part = shifted;
            }
            if (value) {
                const auto merged = create_integer_temporary(
                    current_, machine::i64, location, "wide.part");
                code.push_back(register_instruction(Opcode::Or, merged,
                                                    {*value, part}, location));
                part = merged;
            }
            value = part;
        }
        code.push_back(value ? copy_instruction(target, *value, location)
                             : constant_instruction(target, 0, location));
    }
}

void MachineLowerer::compose_wide(mir::ValueId id,
                  const std::vector<std::pair<machine::Register, const ValuePiece*>>& pieces,
                  SourceLocation location, std::vector<machine::Instruction>& code) {
    if (subtarget_.has_feature(Feature::Mips3)) {
        compose_wide(wide_halves(id, location), pieces, location, code);
        return;
    }
    const auto bits = type_bits(hir_, source_->values[id.value].type);
    const auto order = subtarget_.target().data_layout.byte_order;
    const auto& words = wide_registers_.at(id.value);
    for (unsigned word = 0; word < words.size(); ++word) {
        std::optional<machine::Register> joined;
        for (const auto& [source, piece] : pieces) {
            const auto offset = effective_piece_offset(*piece, bits, order);
            if (offset / 32 != word) continue;
            if (piece->value_bits == 0 || offset % 32 + piece->value_bits > 32) {
                diagnostics_.error(location, "MIPS wide integer ABI piece exceeds a word");
                continue;
            }
            auto part = source;
            if (part.mode.bits != 32) {
                const auto extended = create_integer_temporary(current_, machine::i32,
                                                                location, "wide.part");
                code.push_back(register_instruction(Opcode::Zext, extended, {part}, location));
                part = extended;
            }
            if (offset % 32 != 0) {
                const auto shifted = create_integer_temporary(current_, machine::i32,
                                                               location, "wide.part");
                code.push_back(shift_instruction(Opcode::Shl, shifted, part, offset % 32, location));
                part = shifted;
            }
            if (joined) {
                const auto merged = create_integer_temporary(current_, machine::i32,
                                                              location, "wide.part");
                code.push_back(register_instruction(Opcode::Or, merged, {*joined, part}, location));
                part = merged;
            }
            joined = part;
        }
        code.push_back(joined ? copy_instruction(words[word], *joined, location)
                              : constant_instruction(words[word], 0, location));
    }
}

// Whether a transport of a 128-bit integer has direct pieces only.
bool MachineLowerer::direct_wide_pieces(const std::vector<ValuePiece>& pieces, bool indirect,
                        SourceLocation location) {
    if (!indirect && pieces.size() >= 2) return true;
    diagnostics_.error(location,
                       "MIPS passes and returns 128-bit integers only as "
                       "register or stack pieces");
    return false;
}

// Scalarized records and wide integers pass one operand per ABI piece.
// Wide results define one register per piece, composed after the call.
void MachineLowerer::lower_piece_call(const mir::ManagedValue& value,
                     machine::Instruction& call) {
    const auto location = value.location;
    const auto site = classify_call_site(hir_, subtarget_, options_, call);
    if (!site || site->second.call.arguments.size() !=
                     value.call_arguments.size()) {
        diagnostics_.error(location,
                           "MIPS cannot classify a call with 128-bit "
                           "integers");
        return;
    }
    const auto& layout = site->second;
    std::vector<machine::Operand> operands{call.operands.front()};
    std::vector<std::uint16_t> counts;
    std::vector<machine::Instruction> code;
    std::size_t ordinary = value.call_signature ? 1U : 0U;
    for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
        const auto& argument = value.call_arguments[index];
        const auto& operand = call.operands[index + 1];
        const auto first = ordinary;
        if (argument.value) ordinary += std::max(1U, argument.native_piece_count);
        if (argument.native_piece_count) {
            const auto& pieces = layout.call.arguments[index].pieces;
            for (unsigned part = 0; part < argument.native_piece_count; ++part) {
                auto source = reg(value.operands[first + part]);
                const auto& piece = pieces[part];
                const auto native_bits = subtarget_.integer_register_bits();
                if (piece.carrier_bits < native_bits && piece.extension != AbiExtensionKind::None &&
                    !(piece.carrier_bits == 32 && piece.extension == AbiExtensionKind::Sign)) {
                    const auto extended = create_integer_temporary(
                        current_, {static_cast<std::uint16_t>(native_bits)}, location, "record.piece");
                    code.push_back(register_instruction(
                        piece.extension == AbiExtensionKind::Sign ? Opcode::Sext : Opcode::Zext,
                        extended, {source}, location));
                    source = extended;
                }
                operands.push_back(register_operand(source));
            }
            counts.push_back(static_cast<std::uint16_t>(argument.native_piece_count));
            continue;
        }
        if (!argument.value ||
            !wide_integer(source_->values[argument.value->value].type)) {
            operands.push_back(operand);
            counts.push_back(1);
            continue;
        }
        const auto& assignment = layout.call.arguments[index];
        if (!direct_wide_pieces(assignment.pieces, assignment.indirect,
                                location)) {
            return;
        }
        for (const auto& piece : assignment.pieces) {
            operands.push_back(
                register_operand(wide_piece(*argument.value, piece, location, code)));
        }
        counts.push_back(static_cast<std::uint16_t>(assignment.pieces.size()));
    }
    call.operands = std::move(operands);
    call.uses.clear();
    for (const auto& operand : call.operands) {
        if (const auto* source = std::get_if<machine::RegisterOperand>(&operand))
            call.uses.push_back(source->value);
    }
    call.call_argument_pieces = std::move(counts);
    for (auto& instruction : code) prelude_.push_back(std::move(instruction));
    if (!has_result(value)) return;
    if (!wide_integer(value.type)) {
        if (call.must_tail && is_aggregate(hir_, value.type)) return;
        call.defs.push_back(reg(value.id));
        return;
    }
    if (layout.results.size() != 1) return;
    const auto& assignment = layout.results.front();
    const auto signature = hir::call_signature(hir_, value.callee, value.call_signature);
    if (call.must_tail && assignment.indirect) return;
    const bool addressed = assignment.indirect && signature && named_endpoint(signature->result_location);
    const auto memory = addressed ? object_words(type_bits(hir_, value.type)) : std::vector<ValuePiece>{};
    const auto& transport = addressed ? memory : assignment.pieces;
    if (!direct_wide_pieces(transport, assignment.indirect && !addressed, location)) return;
    if (call.must_tail) {
        // The tail callee delivers each result piece to our caller.
        // Frame selection checks that our ABI promises the same placement.
        for (const auto& piece : transport) {
            if (piece.location.kind == LocationKind::Register) {
                call.defs.push_back(machine::Register::physical_register(
                    *physical_register_id(piece.location.reg), {piece.value_bits}));
            }
        }
        return;
    }
    std::vector<std::pair<machine::Register, const ValuePiece*>> pieces;
    for (const auto& piece : transport) {
        const auto target = create_integer_temporary(
            current_, {piece.value_bits}, location, "call.result.piece");
        call.defs.push_back(target);
        pieces.emplace_back(target, &piece);
    }
    call.result_composition = machine::ResultComposition::Pieces;
    std::vector<machine::Instruction> composition;
    compose_wide(value.id, pieces, location,
                 composition);
    for (auto& instruction : composition)
        postlude_.push_back(std::move(instruction));
}

machine::Instruction MachineLowerer::lower_word_boundary(const mir::ManagedValue& value) {
    using mir::ValueKind;
    const auto location = value.location;
    std::vector<machine::Instruction> code;
    const auto words = [&](mir::ValueId id) -> const std::vector<machine::Register>& {
        return wide_registers_.at(id.value);
    };
    const auto copy = [&](machine::Register to, machine::Register from) {
        code.push_back(copy_instruction(to, from, location));
    };
    const auto zero = [&](machine::Register to) {
        code.push_back(constant_instruction(to, 0, location));
    };
    switch (value.kind) {
    case ValueKind::Parameter: {
        const auto layout = own_interface_layout(current_);
        const auto* assignment = layout && value.parameter_index < layout->call.arguments.size()
            ? &layout->call.arguments[value.parameter_index] : nullptr;
        if (!assignment) break;
        const auto& parameter = hir_.function(current_.source).parameters[value.parameter_index];
        const bool channel = manual_channels_.contains(value.parameter_index) ||
            (assignment->indirect && named_endpoint(parameter.physical_location));
        if (parameter.mode == ParameterMode::Out && hir::manual_interface(hir_.function(current_.source)))
            break;
        const auto bits = type_bits(hir_, value.type);
        const auto memory = channel ? object_words(bits) : std::vector<ValuePiece>{};
        const auto& transport = channel ? memory : assignment->pieces;
        if (!direct_wide_pieces(transport, assignment->indirect && !channel, location)) break;
        std::vector<std::pair<machine::Register, const ValuePiece*>> pieces;
        for (const auto& piece : transport) {
            const auto target = create_integer_temporary(current_, {piece.value_bits},
                                                           location, "parameter.piece");
            auto capture = target_instruction(Opcode::Parameter, location);
            capture.operands = {immediate_operand(value.parameter_index, 0, machine::i32)};
            capture.defs = {target};
            capture.input_projection = machine::ValueProjection{
                static_cast<std::uint16_t>(effective_piece_offset(piece,
                    type_bits(hir_, value.type), subtarget_.target().data_layout.byte_order)),
                piece.value_bits};
            code.push_back(std::move(capture));
            pieces.emplace_back(target, &piece);
        }
        compose_wide(value.id, pieces, location, code);
        break;
    }
    case ValueKind::PatchValue: {
        auto patch = target_instruction(Opcode::Patch, location);
        patch.operands = {immediate_operand(value.integer, value.integer_high, machine::i64)};
        patch.defs = words(value.id);
        patch.patch = machine::PatchSite{value.rare->patch_id, 64, value.rare->patch_sink};
        patch.has_side_effects = true;
        return patch;
    }
    case ValueKind::ConstantFloating:
    case ValueKind::ConstantInteger:
        for (unsigned i = 0; i < words(value.id).size(); ++i)
            code.push_back(constant_instruction(words(value.id)[i],
                ((i < 2 ? value.integer : value.integer_high) >> (32 * (i % 2))) & 0xffffffffU,
                location));
        break;
    case ValueKind::Cast: {
        const auto source_id = value.operands.front();
        const auto source_type = source_->values[source_id.value].type;
        const bool from_wide = wide_integer(source_type);
        const bool to_wide = wide_integer(value.type);
        if (value.cast == mir::CastOperation::Reinterpret && in_fpr(source_type)) {
            const auto source = reg(source_id);
            for (unsigned i = 0; i < words(value.id).size(); ++i) {
                auto extract = register_instruction(Opcode::Freinterpret, words(value.id)[i],
                                                     {source}, location);
                extract.input_projection = machine::ValueProjection{
                    static_cast<std::uint16_t>(i * 32), 32};
                code.push_back(std::move(extract));
            }
        } else if (value.cast == mir::CastOperation::Reinterpret && in_fpr(value.type)) {
            const auto& parts = words(source_id);
            code.push_back(register_instruction(Opcode::Freinterpret, reg(value.id),
                                                 {parts[0], parts[1]}, location));
        } else if (from_wide && to_wide) {
            const auto& from = words(source_id);
            const auto& to = words(value.id);
            for (unsigned i = 0; i < to.size(); ++i) {
                if (i < from.size()) copy(to[i], from[i]);
                else if (value.cast == mir::CastOperation::SignExtend)
                    code.push_back(shift_instruction(Opcode::ShrS, to[i], from.back(), 31, location));
                else zero(to[i]);
            }
        } else if (from_wide) {
            const auto target = reg(value.id);
            const auto low = words(source_id).front();
            code.push_back(target.mode.bits == 32 ? copy_instruction(target, low, location)
                : register_instruction(Opcode::Trunc, target, {low}, location));
        } else {
            const auto source = reg(source_id);
            const auto& to = words(value.id);
            const bool sign = value.cast == mir::CastOperation::SignExtend;
            code.push_back(source.mode.bits == 32 ? copy_instruction(to[0], source, location)
                : register_instruction(sign ? Opcode::Sext : Opcode::Zext, to[0], {source}, location));
            for (unsigned i = 1; i < to.size(); ++i) {
                if (sign) code.push_back(shift_instruction(Opcode::ShrS, to[i], to[0], 31, location));
                else zero(to[i]);
            }
        }
        break;
    }
    case ValueKind::Binary: {
        const auto& left = words(value.operands[0]);
        const auto& to = words(value.id);
        if (value.binary == mir::BinaryOperation::BitOr ||
            value.binary == mir::BinaryOperation::BitAnd ||
            value.binary == mir::BinaryOperation::BitXor) {
            const auto& right = words(value.operands[1]);
            for (unsigned i = 0; i < to.size(); ++i) {
                const bool lzero = zero_registers_.contains(left[i].id);
                const bool rzero = zero_registers_.contains(right[i].id);
                if ((lzero || rzero) && value.binary == mir::BinaryOperation::BitAnd) zero(to[i]);
                else if (lzero || rzero) copy(to[i], lzero ? right[i] : left[i]);
                else code.push_back(register_instruction(integer_binary_opcode(value.binary),
                                                           to[i], {left[i], right[i]}, location));
            }
            break;
        }
        const auto& count = source_->values[value.operands[1].value];
        if (count.kind != ValueKind::ConstantInteger ||
            (value.binary != mir::BinaryOperation::ShiftLeft &&
             value.binary != mir::BinaryOperation::ShiftRightLogical &&
             value.binary != mir::BinaryOperation::ShiftRightArithmetic)) {
            diagnostics_.error(location, "MIPS selection met unexpanded wide integer arithmetic");
            break;
        }
        const auto amount = static_cast<unsigned>(count.integer % (32 * to.size()));
        const bool is_left = value.binary == mir::BinaryOperation::ShiftLeft;
        const bool sign = value.binary == mir::BinaryOperation::ShiftRightArithmetic;
        const auto whole = amount / 32;
        const auto rest = amount % 32;
        for (unsigned i = 0; i < to.size(); ++i) {
            const int from = static_cast<int>(i) + (is_left ? -static_cast<int>(whole)
                                                                          : static_cast<int>(whole));
            if (from < 0 || from >= static_cast<int>(left.size())) {
                if (sign) code.push_back(shift_instruction(Opcode::ShrS, to[i], left.back(), 31, location));
                else zero(to[i]);
                continue;
            }
            if (rest == 0) { copy(to[i], left[static_cast<unsigned>(from)]); continue; }
            const auto near = create_integer_temporary(current_, machine::i32, location, "wide.shift");
            code.push_back(shift_instruction(is_left ? Opcode::Shl
                : sign && from == static_cast<int>(left.size()) - 1 ? Opcode::ShrS : Opcode::ShrU,
                near, left[static_cast<unsigned>(from)], rest, location));
            const int across = from + (is_left ? -1 : 1);
            if (across < 0 || across >= static_cast<int>(left.size())) copy(to[i], near);
            else {
                const auto far = create_integer_temporary(current_, machine::i32, location, "wide.shift");
                code.push_back(shift_instruction(is_left ? Opcode::ShrU : Opcode::Shl,
                                                 far, left[static_cast<unsigned>(across)], 32 - rest, location));
                code.push_back(register_instruction(Opcode::Or, to[i], {near, far}, location));
            }
        }
        break;
    }
    default:
        diagnostics_.error(location, "MIPS selection met an unexpanded wide integer boundary");
        break;
    }
    if (code.empty()) return target_instruction(Opcode::Invalid, location);
    for (unsigned i = 0; i + 1 < code.size(); ++i) prelude_.push_back(std::move(code[i]));
    return std::move(code.back());
}

// An ABI boundary or one of the forms that join and split 128-bit values
// around it: everything else MIR has split into halves.
machine::Instruction MachineLowerer::lower_wide(const mir::ManagedValue& value) {
    if (!subtarget_.has_feature(Feature::Mips3)) return lower_word_boundary(value);
    using mir::ValueKind;
    std::vector<machine::Instruction> code;
    const auto location = value.location;
    const auto halves = [&](mir::ValueId id) { return wide_halves(id, location); };
    const auto unexpanded = [&] {
        diagnostics_.error(location,
                           "MIPS selection met an unexpanded 128-bit integer "
                           "operation");
    };
    switch (value.kind) {
    case ValueKind::Parameter:
        return lower_word_boundary(value);
    case ValueKind::ConstantFloating:
    case ValueKind::ConstantInteger: {
        const auto [low, high] = halves(value.id);
        code.push_back(constant_instruction(low, value.integer, location));
        code.push_back(constant_instruction(high, value.integer_high, location));
        break;
    }
    case ValueKind::Cast: {
        const auto source_id = value.operands.front();
        const bool from_wide = wide_integer(source_->values[source_id.value].type);
        if (value.cast == mir::CastOperation::Truncate && from_wide) {
            const auto low = halves(source_id).first;
            const auto target = reg(value.id);
            code.push_back(target.mode.bits == 64
                               ? copy_instruction(target, low, location)
                               : register_instruction(Opcode::Trunc, target,
                                                      {low}, location));
        } else if (value.cast == mir::CastOperation::Reinterpret && from_wide) {
            const auto [low, high] = halves(source_id);
            const auto [to_low, to_high] = halves(value.id);
            code.push_back(copy_instruction(to_low, low, location));
            code.push_back(copy_instruction(to_high, high, location));
        } else if ((value.cast == mir::CastOperation::ZeroExtend ||
                    value.cast == mir::CastOperation::SignExtend) &&
                   !from_wide) {
            const auto source = reg(source_id);
            const auto [low, high] = halves(value.id);
            const bool sign = value.cast == mir::CastOperation::SignExtend;
            code.push_back(source.mode.bits == 64
                               ? copy_instruction(low, source, location)
                               : register_instruction(sign ? Opcode::Sext
                                                           : Opcode::Zext,
                                                      low, {source}, location));
            code.push_back(sign ? shift_instruction(Opcode::ShrS, high, low, 63,
                                                    location)
                                : constant_instruction(high, 0, location));
        } else {
            unexpanded();
        }
        break;
    }
    case ValueKind::Binary: {
        const auto [left_low, left_high] = halves(value.operands[0]);
        const auto [low, high] = halves(value.id);
        if (value.binary == mir::BinaryOperation::BitAnd ||
            value.binary == mir::BinaryOperation::BitOr ||
            value.binary == mir::BinaryOperation::BitXor) {
            const auto [right_low, right_high] = halves(value.operands[1]);
            const auto opcode = integer_binary_opcode(value.binary);
            // A zero half, as joining halves makes, needs no operation.
            const auto half = [&](machine::Register target,
                                  machine::Register left,
                                  machine::Register right) {
                const bool left_zero = zero_registers_.contains(left.id);
                const bool right_zero = zero_registers_.contains(right.id);
                if ((left_zero || right_zero) &&
                    value.binary == mir::BinaryOperation::BitAnd) {
                    code.push_back(constant_instruction(target, 0, location));
                } else if (left_zero || right_zero) {
                    code.push_back(copy_instruction(
                        target, left_zero ? right : left, location));
                } else {
                    code.push_back(register_instruction(
                        opcode, target, {left, right}, location));
                }
            };
            half(low, left_low, right_low);
            half(high, left_high, right_high);
            break;
        }
        const auto& count = source_->values[value.operands[1].value];
        if (count.kind != ValueKind::ConstantInteger ||
            (value.binary != mir::BinaryOperation::ShiftLeft &&
             value.binary != mir::BinaryOperation::ShiftRightLogical &&
             value.binary != mir::BinaryOperation::ShiftRightArithmetic)) {
            unexpanded();
            break;
        }
        const auto amount = static_cast<unsigned>(count.integer % 128U);
        const bool left = value.binary == mir::BinaryOperation::ShiftLeft;
        const auto opcode = left ? Opcode::Shl
            : value.binary == mir::BinaryOperation::ShiftRightLogical
                ? Opcode::ShrU : Opcode::ShrS;
        // The half that keeps bits, and the one they leave.
        const auto from = left ? left_low : left_high;
        const auto other = left ? left_high : left_low;
        const auto near = left ? high : low;
        const auto far = left ? low : high;
        if (amount == 0) {
            code.push_back(copy_instruction(low, left_low, location));
            code.push_back(copy_instruction(high, left_high, location));
        } else if (amount >= 64) {
            code.push_back(amount == 64
                               ? copy_instruction(near, from, location)
                               : shift_instruction(opcode, near, from,
                                                   amount - 64, location));
            code.push_back(opcode == Opcode::ShrS
                               ? shift_instruction(Opcode::ShrS, far, from, 63,
                                                   location)
                               : constant_instruction(far, 0, location));
        } else {
            const auto moved = create_integer_temporary(
                current_, machine::i64, location, "wide.shift");
            const auto kept = create_integer_temporary(
                current_, machine::i64, location, "wide.shift");
            code.push_back(shift_instruction(left ? Opcode::ShrU : Opcode::Shl,
                                             moved, from, 64 - amount,
                                             location));
            code.push_back(shift_instruction(left ? Opcode::Shl : Opcode::ShrU,
                                             kept, other, amount, location));
            code.push_back(register_instruction(Opcode::Or, near,
                                                {kept, moved}, location));
            code.push_back(shift_instruction(opcode, far, from, amount,
                                             location));
        }
        break;
    }
    case ValueKind::Phi:
        for (const bool high : {false, true}) {
            auto result = target_instruction(Opcode::Phi, location);
            for (const auto& incoming : value.incoming) {
                const auto pair = halves(incoming.value);
                const auto source = high ? pair.second : pair.first;
                result.operands.push_back(
                    block_operand({incoming.predecessor.value}));
                result.operands.push_back(register_operand(source));
                result.uses.push_back(source);
            }
            const auto target = halves(value.id);
            result.defs.push_back(high ? target.second : target.first);
            code.push_back(std::move(result));
        }
        break;
    case ValueKind::Select: {
        const auto condition = reg(value.operands[0]);
        const auto truth = halves(value.operands[1]);
        const auto falsity = halves(value.operands[2]);
        const auto target = halves(value.id);
        code.push_back(register_instruction(Opcode::Select, target.first,
                                            {condition, truth.first,
                                             falsity.first},
                                            location));
        code.push_back(register_instruction(Opcode::Select, target.second,
                                            {condition, truth.second,
                                             falsity.second},
                                            location));
        break;
    }
    default:
        unexpanded();
        break;
    }
    if (code.empty()) {
        auto invalid = target_instruction(Opcode::Invalid, location);
        return invalid;
    }
    for (std::size_t index = 0; index + 1 < code.size(); ++index)
        prelude_.push_back(std::move(code[index]));
    return std::move(code.back());
}

} // namespace detail

} // namespace cross::mips
