// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace cross { struct OperandType; }

namespace cross::powerpc {

// The operand types of PowerPC `instruction` model entries, by
// OperandType::id.
enum class OperandTypeId : std::uint16_t {
    Gpr,
    // A general register whose field value 0 stands for the number zero.
    Base,
    Fpr,
    // A floating-point register that holds two single-precision values.
    Paired,
    ConditionField,
    ConditionBit,
    Immediate,
    // Halfwords that take the relocation operators. The high one, which an
    // instruction shifts left, also takes its value as a negative number.
    Signed16,
    SignedHigh16,
    Unsigned16,
    // 1 through 32, encoded modulo 32.
    ByteCount,
    // D(rA) with 16-bit and 12-bit displacements. The update forms need a
    // base other than r0.
    Memory16,
    Memory16Update,
    Memory12,
    Memory12Update,
    // Branch targets: words from the instruction, or from address zero.
    Branch26,
    Branch16,
    Absolute26,
    Absolute16,
};

[[nodiscard]] std::optional<OperandType> operand_type(std::string_view name);

} // namespace cross::powerpc
