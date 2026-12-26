// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/target.hpp"

namespace cross::arm {

enum class Operand : std::uint16_t {
    Condition, Always, Unconditional, Core, Pair, SinglePair, Single, Double, Immediate, Modified, Half,
    Shift, Rotation, Saturate, Asr, Lsl, Branch, Exchange, Address, Extra, Base, Multiple,
    List, FloatingAddress, Singles, Doubles, FloatingImmediate, Zero, Barrier, Status, Mask,
    Endian, Interrupts, Coprocessor, CoprocessorRegister, CoprocessorAddress, VfpSystem, Banked,
    WordLane, Fixed16, Fixed32,
};

std::optional<OperandType> operand_type(std::string_view name);
std::optional<unsigned> register_number(std::string_view name);

} // namespace cross::arm
