// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "middle/mir.hpp"
#include "target/abi_lowering.hpp"

#include <algorithm>
#include <string_view>
#include <vector>

namespace cross {

// A naked jump has no call sequence to fill a hidden register such as
// the System V vector count or the integer copy of a Win64 FP argument.
inline std::string_view naked_tail_hidden_input(const CallLayout& call) {
    if (!call.implicit_register_values.empty()) return call.implicit_register_values.front().reg;
    for (const auto& arg : call.arguments)
        if (!arg.shadows.empty()) return arg.shadows.front().location.reg;
    return {};
}

// Stack offsets in a classified interface are measured from the same
// caller-owned area only if the return-address layout also agrees.
inline std::string_view tail_stack_failure(
    const AbiEntry& caller, const CallLayout& incoming, std::size_t caller_pop,
    const AbiEntry& callee, const CallLayout& outgoing, std::size_t callee_pop) {
    if (caller.return_address_bytes != callee.return_address_bytes)
        return "caller and callee return-address layouts differ";
    if (caller_pop != callee_pop)
        return "caller and callee stack cleanup differ";
    if (outgoing.outgoing_area_alignment == 0 ||
        incoming.outgoing_area_alignment % outgoing.outgoing_area_alignment != 0)
        return "caller and callee stack alignments are incompatible";
    // Alignment rounds the frame allocation, not the part owned by the
    // callee. An external caller can put locals immediately after the
    // last argument or the mandatory linkage and home area.
    if (outgoing.used_stack_size > incoming.used_stack_size)
        return "the callee requires more incoming stack space than the caller provides";
    return {};
}

template<typename SameRegister>
bool same_tail_location(const Location& left, const Location& right, SameRegister same_register) {
    return left.kind == right.kind &&
        (left.kind == LocationKind::Stack ? left.stack_offset == right.stack_offset
                                         : same_register(left.reg, right.reg));
}

template<typename SameRegister>
bool same_tail_piece(const ValuePiece& left, const ValuePiece& right, SameRegister same_register) {
    return same_tail_location(left.location, right.location, same_register) &&
        left.value_bit_offset == right.value_bit_offset &&
        left.value_bits == right.value_bits && left.carrier_bits == right.carrier_bits &&
        left.indirect_value_bits == right.indirect_value_bits &&
        left.promotion == right.promotion && left.extension == right.extension;
}

// Hidden result pointers are inputs that can be moved. The object each
// pointer describes, and any register returning that pointer, are outputs.
template<typename SameRegister, typename SamePiece>
bool compatible_tail_result(
    const ReturnAssignment& left, const ReturnAssignment& right,
    SameRegister same_register, SamePiece same_piece, bool allow_extra_address = false) {
    if (!left || !right || left.indirect != right.indirect) return false;
    const auto& required = left.indirect_result_reg;
    const auto& returned = right.indirect_result_reg;
    if (required != returned && !(allow_extra_address && required.empty()) &&
        (required.empty() || returned.empty() || !same_register(required, returned))) return false;
    return std::ranges::equal(left.pieces, right.pieces, [&](const auto& a, const auto& b) {
        if (!left.indirect) return same_piece(a, b);
        return a.value_bit_offset == b.value_bit_offset &&
               a.indirect_value_bits == b.indirect_value_bits && a.value_bits == b.value_bits;
    });
}

template<typename SameRegister, typename SamePiece>
bool compatible_tail_results(
    const std::vector<ReturnAssignment>& caller, const std::vector<ReturnAssignment>& callee,
    SameRegister same_register, SamePiece same_piece, bool allow_extra_address = false) {
    return std::ranges::equal(caller, callee, [&](const auto& left, const auto& right) {
        return compatible_tail_result(left, right, same_register, same_piece, allow_extra_address);
    });
}

// Read through the temporary used by a located argument, or the entry
// parameter's immutable cell. Escaped or multiply assigned cells do not
// prove that the original incoming register still holds the required value.
inline const mir::ManagedValue* tail_entry_parameter(
    const mir::ManagedFunction& function, const mir::CallArgument& argument) {
    const auto stored = [&](mir::SlotId slot) -> const mir::ManagedValue* {
        const mir::ManagedValue* result = nullptr;
        for (const auto& value : function.values) {
            if (value.slot != slot) continue;
            if (value.kind == mir::ValueKind::SlotAddress) return nullptr;
            if (value.kind != mir::ValueKind::Store) continue;
            if (result) return nullptr;
            result = &function.values[value.operands.front().value];
        }
        return result;
    };
    const auto* value = argument.value ? &function.values[argument.value->value]
        : argument.cell ? stored(*argument.cell) : nullptr;
    for (std::size_t depth = 0; value && depth != function.values.size(); ++depth) {
        if (value->kind == mir::ValueKind::Parameter)
            return value->parameter_byte_offset || value->parameter_address || value->parameter_memory
                ? nullptr : value;
        if (value->kind != mir::ValueKind::Load || !value->slot || value->is_volatile_access)
            return nullptr;
        value = stored(*value->slot);
    }
    return nullptr;
}

struct TailCopyBuffer {
    std::size_t bytes;
    std::size_t alignment;
    bool taken{};
};

struct TailCopyLocation {
    // If present, use this incoming by-address copy, otherwise a stack offset.
    std::optional<std::size_t> buffer;
    std::size_t stack_offset{};
};

class TailCopyStorage {
public:
    TailCopyStorage(const CallLayout& incoming, const CallLayout& outgoing)
        : size_(incoming.used_stack_size), alignment_(incoming.outgoing_area_alignment),
          next_(outgoing.used_stack_size) {}

    void reserve_through(std::size_t end) { next_ = std::max(next_, end); }

    std::optional<TailCopyLocation> take(std::size_t bytes, std::size_t alignment) {
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < buffers.size(); ++i) {
            const auto& buffer = buffers[i];
            if (!buffer.taken && buffer.bytes >= bytes && buffer.alignment % alignment == 0 &&
                (!best || buffer.bytes < buffers[*best].bytes)) best = i;
        }
        if (best) {
            buffers[*best].taken = true;
            return TailCopyLocation{best};
        }
        const auto padding = (alignment - next_ % alignment) % alignment;
        if (!alignment_ || alignment_ % alignment || next_ > size_ ||
            padding > size_ - next_ || bytes > size_ - next_ - padding) return std::nullopt;
        const auto offset = next_ + padding;
        next_ = offset + bytes;
        return TailCopyLocation{std::nullopt, offset};
    }

    std::vector<TailCopyBuffer> buffers;

private:
    std::size_t size_;
    std::size_t alignment_;
    std::size_t next_;
};

} // namespace cross
