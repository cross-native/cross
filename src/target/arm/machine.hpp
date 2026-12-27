// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_backend.hpp"

namespace cross::arm {

enum class Op : std::uint16_t {
    None,
#define X(id, name) id,
#include "target/arm/opcodes.def"
#undef X
    Count
};

enum Condition : unsigned { Eq, Ne, Cs, Cc, Mi, Pl, Vs, Vc, Hi, Ls, Ge, Lt, Gt, Le, Al };
inline constexpr unsigned fp = 11, ip = 12, sp = 13, lr = 14, pc = 15, apsr = 48, fpscr = 49;

inline Op opcode(machine::TargetOpcodeId id) { return static_cast<Op>(id.value); }
inline machine::Register hard(unsigned unit, unsigned bits = 32) {
    return machine::Register::physical_register({unit}, {static_cast<std::uint16_t>(bits)});
}
inline bool floating(unsigned unit) { return unit >= 16 && unit < 48; }
inline bool memory(Op op) { return op >= Op::Ldr && op <= Op::Vstr; }
inline bool fits(Op op, std::int64_t n) {
    if (op == Op::Vldr || op == Op::Vstr) return n % 4 == 0 && n >= -1020 && n <= 1020;
    const int bound = op == Op::Ldrh || op == Op::Ldrsb || op == Op::Ldrsh || op == Op::Strh ? 255 : 4095;
    return n >= -bound && n <= bound;
}
bool modified(std::uint32_t n);
std::optional<std::uint32_t> unit(std::string_view name);
std::string name(machine::Register reg);
std::string_view mnemonic(machine::TargetOpcodeId id) noexcept;
Op access(bool load, unsigned bytes, bool sign = false);
const native::TargetFacts& facts();
native::RegisterFile register_file(const Subtarget&, const CompilerOptions&, const AbiEntry&);
std::optional<native::SelectedFunction> select(const mir::ManagedFunction&, const hir::Module&, const Subtarget&,
                                             const CompilerOptions&, Diagnostics&);
bool frame(native::FunctionLowering& lowering);
bool fold_operands(machine::Function&, const Subtarget&);
void predicate_arms(machine::Function&, const Subtarget&, const CompilerOptions&);
void final_words(machine::Function&, const Subtarget&, const CompilerOptions&, Diagnostics&);
mir::ManagedAssembly emit(const machine::Module&, const hir::Module&, const Subtarget&, const CompilerOptions&,
                          Diagnostics&, native::DebugInfo*);
std::string table_name(const hir::Module&, const machine::Function&, std::size_t index);

} // namespace cross::arm
