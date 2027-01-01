// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"
#include "backend/native/machine_print.hpp"
#include "backend/native/register_file.hpp"
#include "backend/native/target_facts.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace cross { class Subtarget; }

namespace cross::powerpc {

[[nodiscard]] native::RegisterFile allocation_register_file(const Subtarget& subtarget,
    const CompilerOptions& options, const AbiEntry& abi);

enum class Opcode : std::uint16_t {
    None,
#define X(name, spelling) name,
#include "target/powerpc/machine_opcodes.def"
#undef X
    Count,
};

[[nodiscard]] constexpr machine::TargetOpcodeId machine_opcode(Opcode opcode) {
    return {static_cast<std::uint32_t>(opcode)};
}

[[nodiscard]] Opcode decode_opcode(machine::TargetOpcodeId opcode) noexcept;
[[nodiscard]] std::string_view opcode_name(machine::TargetOpcodeId opcode) noexcept;
[[nodiscard]] native::MachineNames machine_names();
[[nodiscard]] const native::TargetFacts& target_facts();
[[nodiscard]] std::optional<std::uint32_t> physical_register(std::string_view name);
[[nodiscard]] std::string register_name(std::uint32_t unit);
[[nodiscard]] unsigned dwarf_register(std::uint32_t unit);

inline constexpr machine::TargetRelocationId got_base{1}, plt_call{2};
void insert_got_base(machine::Function& function, machine::Register base);
inline constexpr unsigned stack_pointer = 1, frame_pointer = 31, flags = 64, link_register = 72, ctr = 73, ca = 74;
constexpr bool floating(unsigned unit) { return unit >= 32 && unit < 64; }
constexpr bool fits(std::int64_t offset) { return offset >= -32768 && offset <= 32767; }
constexpr bool quantized(Opcode op) { return op == Opcode::PsqL || op == Opcode::PsqSt; }
constexpr bool fits(Opcode op, std::int64_t offset) {
    return quantized(op) ? offset >= -2048 && offset <= 2047 : fits(offset);
}
// The pair uses the extra 32 bits of the physical register. Only its
// first 64 bits are call-preserved; the payload in memory is eight bytes.
constexpr unsigned pair_bits = 96;
std::optional<unsigned> float_gqr(const Subtarget& subtarget);
std::optional<unsigned> integer_gqr(const Subtarget& subtarget, bool read, unsigned bits, bool sign, int scale = 0);
inline machine::Register hard(unsigned unit, unsigned bits = 32) {
    return machine::Register::physical_register({unit}, {static_cast<std::uint16_t>(bits)});
}
inline machine::Register cr() { return hard(flags, 4); }
inline bool data_register(machine::Register r) {
    return r.kind == machine::RegisterKind::Physical && (r.id == 2 || r.id == 13);
}
inline bool memory(Opcode opcode) { return opcode >= Opcode::Lbz && opcode <= Opcode::PsqSt; }
// These accesses have only the indexed form.
inline bool indexed_memory(Opcode opcode) {
    return (opcode >= Opcode::Lhbrx && opcode <= Opcode::Stwbrx) || opcode == Opcode::Stfiwx;
}
Opcode access(bool load, bool fp, unsigned bytes);

} // namespace cross::powerpc
