// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/target.hpp"
#include "common/diagnostic.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

inline constexpr unsigned large_record_copy_threshold = 8191;

enum class ScalarKind {
    Integer,
    Floating,
    Pointer,
    Pair,
    Aggregate,
    Array,
    Vector,
    Zero,
};

// ScalarMode describes the source value, not its ABI carrier. For example, a
// one-bit SysV parameter has a 32-bit carrier, while its mode remains i1.
struct ScalarMode {
    ScalarKind kind{ScalarKind::Integer};
    std::uint32_t bits{};

    static constexpr ScalarMode integer(std::uint32_t width) {
        return {ScalarKind::Integer, width};
    }
    static constexpr ScalarMode pointer(std::uint32_t width = 64) {
        return {ScalarKind::Pointer, width};
    }
    static constexpr ScalarMode floating(std::uint32_t width) {
        return {ScalarKind::Floating, width};
    }
    static constexpr ScalarMode pair(std::uint32_t width) {
        return {ScalarKind::Pair, width};
    }
    static constexpr ScalarMode aggregate(std::uint32_t width) {
        return {ScalarKind::Aggregate, width};
    }
    static constexpr ScalarMode array(std::uint32_t width) {
        return {ScalarKind::Array, width};
    }
    static constexpr ScalarMode vector(std::uint32_t width) {
        return {ScalarKind::Vector, width};
    }
    static constexpr ScalarMode zero() {
        return {ScalarKind::Zero, 0};
    }
};

enum class ValueTransport {
    Direct,
    // The ABI transports the address of a distinct caller-owned channel. This
    // is the representation used by automatic Cross out/inout parameters.
    ByReference,
};

struct AbiValue {
    ScalarMode mode;
    ValueTransport transport{ValueTransport::Direct};
    std::uint32_t alignment_bits{};
    std::uint32_t element_count{};
    // An element that stands for bit-fields is aligned wherever it lies.
    bool bits{};
    std::vector<AbiValue> elements;
    std::vector<std::uint32_t> element_offsets_bits;
    // An aggregate that is a union rather than a structure.
    bool union_value{};
    // A structure that a flexible array member ends.
    bool flexible_array{};
    ByteOrder byte_order{ByteOrder::Little};
    // A signed integer, which a Type promotion sign-extends.
    bool signed_integer{};

    AbiValue() = default;
    explicit AbiValue(
        ScalarMode value_mode,
        ValueTransport value_transport = ValueTransport::Direct)
        : mode(value_mode), transport(value_transport) {}
};

enum class LocationKind {
    Register,
    Stack,
};

struct Location {
    LocationKind kind{LocationKind::Register};
    std::string reg;

    // For a call argument, this is measured from the caller's RSP immediately
    // before `call`. At callee entry, add return_address_size.
    std::size_t stack_offset{};
};

struct ValuePiece {
    Location location;
    std::uint32_t value_bit_offset{};
    std::uint32_t value_bits{};
    std::uint32_t carrier_bits{};
    // Nonzero only for an indirect piece. It is the number of source-value
    // bits addressed by this pointer channel.
    std::uint32_t indirect_value_bits{};
    // Defined physical-register bits above carrier_bits. Stack pieces always
    // use None because memory stores only the carrier itself.
    AbiExtensionKind extension{AbiExtensionKind::None};
    // An indirect argument piece whose rule leaves the copy to the callee:
    // the caller may address the argument's own object, which the callee
    // must not modify. Otherwise the callee owns the memory it addresses.
    bool callee_copies{};
    // Defined carrier bits above value_bits, in a register or in memory.
    AbiExtensionKind promotion{AbiExtensionKind::None};
};

// The piece that carries bytes [byte, byte + bytes) of a record argument, in
// source address order. A miss is reported when `diagnostics` is given.
template<class Pieces>
const typename Pieces::value_type* record_parameter_piece(
    const Pieces& pieces, std::uint32_t byte, std::uint32_t bytes,
    Diagnostics* diagnostics, SourceLocation location) {
    const auto begin = std::uint64_t{byte} * 8U;
    const auto end = begin + std::uint64_t{bytes} * 8U;
    for (const auto& piece : pieces) {
        if (begin >= piece.value_bit_offset && end <=
            std::uint64_t{piece.value_bit_offset} + (piece.indirect_value_bits
                ? piece.indirect_value_bits : piece.value_bits)) return &piece;
    }
    if (diagnostics) {
        diagnostics->error(location, "internal error: record parameter capture has no ABI piece at byte " +
                                         std::to_string(byte));
    }
    return nullptr;
}

struct ArgumentAssignment {
    std::size_t argument_index{};
    AbiValue value;
    std::vector<ValuePiece> pieces;
    // Additional register views required only at a variadic boundary.  They
    // carry the same source bits and do not consume another model cursor.
    std::vector<ValuePiece> shadows;
    bool indirect{};

    // Guaranteed alignment of a complete, writable stack image starting
    // at the first piece, or zero if the callee cannot use it in place.
    unsigned stack_object_alignment{};

    // These describe the portion of the outgoing stack occupied by this
    // argument. They are zero when every piece is register-resident.
    std::size_t stack_size{};
    std::size_t stack_alignment{};
};

struct AbiCursorUsage {
    std::string cursor;
    std::size_t count{};
};

struct AbiImplicitRegisterValue {
    std::string reg;
    std::uint64_t value{};
    unsigned bits{};
};

struct CallLayout {
    std::vector<ArgumentAssignment> arguments;
    std::size_t argument_stack_base_size{};
    std::size_t register_spill_size{};

    // High-water mark before final call-frame rounding. On Microsoft this
    // includes the mandatory shadow space.
    std::size_t used_stack_size{};
    std::size_t outgoing_area_size{};
    std::size_t outgoing_area_alignment{16};

    // Filled for variadic classifications. `named_cursors` and
    // `variadic_stack_offset` describe the callee-visible state immediately
    // after the fixed prefix; `cursors` and hidden values describe the whole
    // call site after unnamed arguments have also been placed.
    std::vector<AbiCursorUsage> named_cursors;
    std::vector<AbiCursorUsage> cursors;
    std::size_t variadic_stack_offset{};
    std::vector<AbiImplicitRegisterValue> implicit_register_values;
};

enum class ClassificationError {
    None,
    UnsupportedAbi,
    InvalidScalarMode,
    SizeOverflow,
};

struct ClassificationResult {
    CallLayout layout;
    ClassificationError error{ClassificationError::None};
    std::size_t error_argument{};

    explicit constexpr operator bool() const {
        return error == ClassificationError::None;
    }
};

using AbiFeatureSet = std::span<const std::string>;

// Parameter definitions and call sites deliberately have separate entry
// points even though their placement is symmetric. Stack offsets returned for
// parameters use the caller-relative convention documented by Location.
ClassificationResult classify_parameters(const AbiEntry& abi,
                                         std::span<const AbiValue> parameters,
                                         AbiFeatureSet features = {});
ClassificationResult classify_call_arguments(const AbiEntry& abi,
                                              std::span<const AbiValue> arguments,
                                              AbiFeatureSet features = {});

struct ReturnAssignment {
    std::size_t result_index{};
    AbiValue value;
    ScalarMode mode;
    std::vector<ValuePiece> pieces;
    bool indirect{};
    // Some ABIs also return the result-area pointer. Empty means that only the
    // hidden incoming channel is observable.
    std::string indirect_result_reg;
    std::size_t stack_size{};
    std::size_t stack_alignment{};
    ClassificationError error{ClassificationError::None};

    explicit constexpr operator bool() const {
        return error == ClassificationError::None;
    }
};

ReturnAssignment classify_return(const AbiEntry& abi,
                                 const AbiValue& value,
                                 AbiFeatureSet features = {});

struct SignatureLayout {
    CallLayout call;
    std::vector<ReturnAssignment> results;
};

// Whether an argument or result of a classified interface travels in the
// register `name`.
bool layout_uses_register(const SignatureLayout& layout, std::string_view name);

struct SignatureClassificationResult {
    SignatureLayout layout;
    ClassificationError error{ClassificationError::None};
    std::size_t error_value{};
    bool error_in_results{};

    explicit constexpr operator bool() const {
        return error == ClassificationError::None;
    }
};

// Classifies the complete signature in one pass. This is required by ABIs
// whose stack-result and argument-spill areas share a frame or whose hidden
// result channel consumes an ordinary argument-bank cursor.
SignatureClassificationResult classify_signature(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::span<const AbiValue> results,
    AbiFeatureSet features = {});

// Classifies a variadic call or definition prefix.  `fixed_argument_count`
// splits the named prefix from unnamed actuals and activates only declarative
// variadic effects from the selected ABI model.
SignatureClassificationResult classify_variadic_signature(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::span<const AbiValue> results, std::size_t fixed_argument_count,
    AbiFeatureSet features = {});

ClassificationResult classify_variadic_call_arguments(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::size_t fixed_argument_count,
    AbiFeatureSet features = {});

std::size_t abi_cursor_count(std::span<const AbiCursorUsage> cursors,
                             std::string_view cursor);

// The area of `variadic_save_banks` holds the banks in list order with one
// `register_bits` slot per argument register. The offset of a bank not in the
// list is the size of the area.
std::size_t variadic_save_bank_offset(const AbiEntry& abi,
                                      std::string_view bank);
std::size_t variadic_save_area_size(const AbiEntry& abi);

enum class VariadicStateBase {
    // The value itself (`cursor_offset`).
    None,
    // An offset from the incoming stack arguments, measured like a caller
    // stack Location.
    IncomingArguments,
    // An offset into the area of `variadic_save_banks`.
    SaveArea,
};

struct VariadicStateValue {
    VariadicStateBase base{VariadicStateBase::None};
    // Negative below the incoming arguments (a callee home area).
    std::int64_t offset{};
};

// Resolves a `variadic_state` of a definition from the classification of
// its named prefix.
VariadicStateValue variadic_state_value(
    const AbiVariadicState& state,
    std::span<const AbiCursorUsage> named_cursors,
    std::size_t variadic_stack_offset);

// The low bits of a general register that a call under `abi` preserves when
// its call_clobbers omit the register: no more than the narrowest
// "integer" bank carries, on a CPU whose registers have `register_bits`.
unsigned preserved_integer_bits(const AbiEntry& abi, unsigned register_bits);

// The instructions that pass the arguments and results of a call as
// `layout` places them under `abi`: one for a piece in a register of its
// value's class, two for a piece on the stack or a scalar in a register of
// another class (a store and a load, or a transfer at each end), and one
// more for the address of a result returned in memory.
unsigned transport_instructions(const AbiEntry& abi, const SignatureLayout& layout);

constexpr std::size_t callee_stack_offset(const ValuePiece& piece,
                                          const AbiEntry& abi) {
    return piece.location.stack_offset + abi.return_address_bytes;
}

} // namespace cross
