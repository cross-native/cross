// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/symbols.hpp"
#include "backend/native/debug_info.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <cstdint>

namespace cross::x86_64 {

// Whether an operand is the memory at a symbol's offset from the thread
// pointer, which the FS segment adds.
bool thread_relative(const machine::SymbolOperand& symbol) {
    return symbol.relocation.value == static_cast<std::uint16_t>(AddressRelocation::ThreadOffset);
}

// In a memory operand GOTTPOFF denotes the offset already loaded
// into the fixed address scratch by the preceding relocation.
bool initial_exec_memory(const machine::SymbolOperand& symbol) {
    return symbol.relocation.value == static_cast<std::uint16_t>(AddressRelocation::GotThreadOffset);
}

// A copy loop needs the full address for its cursor. LEA cannot
// include the thread pointer from the segment base.
bool direct_thread_access(const machine::Instruction& op) {
    if (op.opcode == Opcode::AggregateGlobalLoad)
        return representation_bytes(op.defs.front().mode) <= large_record_copy_threshold;
    if (op.opcode == Opcode::AggregateGlobalStore)
        return representation_bytes(op.uses.front().mode) <= large_record_copy_threshold;
    return op.opcode != Opcode::VglobalLoad && op.opcode != Opcode::VglobalStore;
}

} // namespace cross::x86_64
