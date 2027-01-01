// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_backend.hpp"
#include "backend/native/register_allocation.hpp"

namespace cross::riscv {

enum Test : unsigned { Eq, Ne, Lt, Ge, Ltu, Geu };

enum class Opcode : std::uint16_t {
    None,
#define X(name, spelling) name,
#include "target/riscv/machine_opcodes.def"
#undef X
    Count
};

constexpr machine::TargetOpcodeId machine_opcode(Opcode op) { return {static_cast<unsigned>(op)}; }
constexpr Opcode decode(machine::TargetOpcodeId op) { return static_cast<Opcode>(op.value); }
constexpr bool fits(std::int64_t n) { return n >= -2048 && n < 2048; }
// For an out-of-range frame displacement, leave the low part on
// the access. When two signed immediates suffice, use addi alone.
constexpr std::int64_t frame_bias(std::int64_t offset) {
    const auto edge = offset < 0 ? -2048 : 2047;
    return fits(offset - edge) ? edge : (offset + 2048) & ~std::int64_t{4095};
}
constexpr bool memory(Opcode op) { return op >= Opcode::Flw && op <= Opcode::Sd; }
constexpr unsigned sp = 2, fp = 8, ra = 1;

std::string_view mnemonic(machine::TargetOpcodeId op) noexcept;
std::string reg_name(unsigned unit);
std::optional<unsigned> unit(std::string_view name);
Opcode access(bool load, unsigned bytes, bool sign = true);
inline Opcode fp_access(bool load, unsigned bytes) {
    return load ? (bytes == 4 ? Opcode::Flw : Opcode::Fld) : (bytes == 4 ? Opcode::Fsw : Opcode::Fsd);
}
const native::TargetFacts& facts(unsigned bits, bool embedded = false);
native::RegisterFile registers(const Subtarget&, const CompilerOptions&, const AbiEntry&);
bool relative_tables(unsigned bits, const CompilerOptions&);
native::JumpTableCosts table_costs(unsigned bits, const CompilerOptions&);
std::string table_label(const hir::Module&, const machine::Function&, std::size_t);
std::optional<native::SelectedFunction> select(const mir::ManagedFunction&, const hir::Module&,
                                               const Subtarget&, const CompilerOptions&, Diagnostics&);
bool plan_frame(native::FunctionLowering&, bool&);
void final_words(machine::Function&, const native::TargetFacts&, bool debug, Diagnostics&);
void schedule_words(machine::Function&, const Subtarget&, bool floating);
// Makes every branch of final words reach its destination.
void relax_branches(machine::Function&, std::int64_t jump_reach = 1 << 20);
inline unsigned base(const machine::Function& f) {
    return f.frame.cfa_anchor_register ? f.frame.cfa_anchor_register->value : fp;
}
inline unsigned slot_base(const machine::Function& f, const machine::StackSlot& slot) {
    return f.frame.has_frame_pointer && slot.kind != machine::StackSlotKind::OutgoingArgument ? base(f) : sp;
}

} // namespace cross::riscv
