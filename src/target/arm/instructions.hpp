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
    Quad, VectorLane, Scalar16, Scalar32, VectorLeft, VectorRight, VectorIndex, VectorFull, Structure,
    VectorTable, VectorConstant, WordLane, Fixed16, Fixed32,
    ItCondition, Then, Outside, BranchCondition, ItState, Low, Tied, ThumbRegister, CoreSp, Sp, Lr, Pc,
    ThumbModified, ThumbShift, Right, Words7, Words8, Jump8, Jump11, Jump19, Jump24, CompareBranch,
    Adr8, Adr12, LowAddress, LowIndex, Stack, PcLiteral, LowBase, LowList, StackList, ThumbList,
    ThumbAddress, ThumbUpdate, ThumbIndex, ThumbLiteral, ThumbUser, Dual, Exclusive, Table, Special, SpecialMask,
};

std::optional<unsigned> thumb_modified(std::uint32_t value);
std::optional<OperandType> operand_type(std::string_view name);
std::optional<unsigned> register_number(std::string_view name);

} // namespace cross::arm
