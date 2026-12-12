// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// AArch64 Machine IR vocabulary: opcodes, physical register numbers, and
// condition codes, shared by selection, register allocation, frame lowering,
// and the assembly printer.

#include "middle/machine_ir.hpp"
#include "backend/native/machine_print.hpp"
#include "backend/native/register_file.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace cross { class Subtarget; }

namespace cross::aarch64 {

bool own_section(const hir::Function& entity, const CompilerOptions& options);
[[nodiscard]] native::RegisterFile allocation_register_file(const Subtarget& subtarget,
    const CompilerOptions& options, const AbiEntry& abi);
void constrain_naked_registers(native::RegisterFile& file, const hir::Function& entity,
                               std::span<const std::uint32_t> results);
bool naked_writable(const hir::Function& entity, std::span<const std::uint32_t> results, std::uint32_t unit);
[[nodiscard]] native::CallPreservation function_preservation(const native::RegisterFile& file,
    const Subtarget& subtarget, const CompilerOptions& options, const hir::Module& module,
    const hir::Function& entity);
[[nodiscard]] native::CallPreservation preservation(const native::RegisterFile& file,
    const Subtarget& subtarget, const CompilerOptions& options, const AbiEntry& abi);

[[nodiscard]] std::string patch_cell_label(std::uint32_t identity);

enum class Extend : std::uint8_t { Uxtb, Uxth, Uxtw, Sxtb, Sxth, Sxtw };

enum class Opcode : std::uint16_t {
    None,
#define X(name, spelling) name,
#include "target/aarch64/machine_opcodes.def"
#undef X
    Count,
};

[[nodiscard]] constexpr machine::TargetOpcodeId machine_opcode(Opcode opcode) {
    return {static_cast<std::uint32_t>(opcode)};
}
[[nodiscard]] Opcode decode_opcode(machine::TargetOpcodeId opcode) noexcept;
[[nodiscard]] std::string_view opcode_name(machine::TargetOpcodeId opcode) noexcept;
// Opcode names and the register names of register_name, with nzcv.
[[nodiscard]] native::MachineNames machine_names();

// Physical storage: x0-x30 are 0-30, sp is 31, v0-v31 are 32-63, NZCV is
// 64, and the zero register, which reads as zero and discards writes, 65.
inline constexpr std::uint32_t frame_pointer = 29;
inline constexpr std::uint32_t link_register = 30;
inline constexpr std::uint32_t stack_pointer = 31;
inline constexpr std::uint32_t first_vector = 32;
inline constexpr std::uint32_t flags = 64;
inline constexpr std::uint32_t zero_register = 65;

// A general register, sp, the zero register, or a SIMD and floating-point
// register as a value of `bits`.
[[nodiscard]] machine::Register gpr(std::uint32_t number, unsigned bits);
// Whether `number` is one of the SIMD and floating-point registers v0-v31.
[[nodiscard]] constexpr bool vector_register(std::uint32_t number) {
    return number >= first_vector && number < flags;
}
[[nodiscard]] machine::Register flags_register();
// The storage a model register name gives: x0-x30 and their w views, sp,
// the views of v0-v31, and nzcv; none for other names.
[[nodiscard]] std::optional<std::uint32_t> physical_register(std::string_view name);
// The assembler spelling of a general register or sp as a value of `bits`.
[[nodiscard]] std::string register_name(std::uint32_t number, unsigned bits);
// The DWARF number of a general register or sp.
[[nodiscard]] constexpr unsigned dwarf_register(std::uint32_t number) {
    return number < first_vector ? number : 64U + (number - first_vector);
}

// Condition codes in their encoding order.
enum class Condition : std::uint8_t { Eq, Ne, Hs, Lo, Mi, Pl, Vs, Vc, Hi, Ls, Ge, Lt, Gt, Le };
[[nodiscard]] constexpr Condition invert(Condition condition) {
    return static_cast<Condition>(static_cast<unsigned>(condition) ^ 1U);
}
// The condition that holds with the operands exchanged.
[[nodiscard]] constexpr Condition swapped(Condition condition) {
    switch (condition) {
    case Condition::Lt: return Condition::Gt;
    case Condition::Gt: return Condition::Lt;
    case Condition::Le: return Condition::Ge;
    case Condition::Ge: return Condition::Le;
    case Condition::Lo: return Condition::Hi;
    case Condition::Hi: return Condition::Lo;
    case Condition::Ls: return Condition::Hs;
    case Condition::Hs: return Condition::Ls;
    default: return condition;
    }
}

[[nodiscard]] std::string_view condition_name(Condition condition);
// The b.cond mnemonic of the selection contract: b.cs and b.cc for hs and
// lo, which are their aliases.
[[nodiscard]] std::string_view branch_mnemonic(Condition condition);

// Whether `value` of `bits` (32 or 64) is a logical immediate.
[[nodiscard]] bool logical_immediate(std::uint64_t value, unsigned bits);
// One logical immediate or one wide move for each non-fill halfword.
[[nodiscard]] unsigned constant_instructions(std::uint64_t value, unsigned bits);
// An add or subtract immediate holds 12 bits, optionally shifted by 12.
inline constexpr std::uint32_t max_arithmetic_immediate = 0xfff000U;

// The next encodable part of an address or stack adjustment.
[[nodiscard]] constexpr std::uint32_t arithmetic_immediate_part(std::uint64_t magnitude) {
    if (magnitude > max_arithmetic_immediate) return max_arithmetic_immediate;
    return static_cast<std::uint32_t>(magnitude > 0xfffU ? magnitude & ~std::uint64_t{0xfff} : magnitude);
}

// Whether `value` fits an add or subtract immediate: 12 bits, optionally
// shifted left by 12.
[[nodiscard]] constexpr bool arithmetic_immediate(std::uint64_t value) {
    return value <= 0xfffU || ((value & 0xfffU) == 0 && value <= max_arithmetic_immediate);
}

} // namespace cross::aarch64
