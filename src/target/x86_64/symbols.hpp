// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/instructions.hpp"

namespace cross::x86_64 {

enum class SymbolAddress {
    Rip, Absolute, GotRip, MachOGot, ElfGot, ElfGotOffset, ElfPltOffset,
    ElfInitialExec, ElfLocalExec, ElfTlsDescriptor, CoffTls, CoffFarTls,
};

enum class ThreadSegment { Fs, Gs };

bool thread_relative(const machine::SymbolOperand& symbol);

bool initial_exec_memory(const machine::SymbolOperand& symbol);

bool direct_thread_access(const machine::Instruction& op);

} // namespace cross::x86_64
