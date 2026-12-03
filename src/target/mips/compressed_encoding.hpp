// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/elf.hpp"

#include <cstdint>
#include <vector>

namespace cross::mips::compressed {

enum class Register : std::uint8_t {
    None, Gpr, Fpr, Zero, Compact, Store, Stack, Global, Return, Pc, Split,
    PairFirst, MoveSource, Nonzero, PairSecond, Fpr64, Cp0, Cp1, Cp2, Fcc, TiedGpr,
    DspAccumulator,
};

enum class Field : std::uint8_t {
    None, Unsigned, Signed, WordShift, MicroShift, MicroByte, MicroLi, MicroAnd,
    MicroAdd, MicroStack, Branch, PcAddress,
    ExtendBranch, ExtendPcAddress, Jump, Exchange, FrameSave, FrameRestore,
    RegisterList, PcRelative, Index, OneBased, Length,
};

struct Operand {
    Register reg{};
    Field field{};
    unsigned bits{};
    unsigned scale{};
    bool memory{};
};

enum class Slot : std::uint8_t { None, Either, Short, Long };

struct Encoding {
    IsaMode mode{};
    std::vector<Operand> operands;
    unsigned size{};
    Slot slot{};
    bool wide{};
    bool extended{};
};

} // namespace cross::mips::compressed
