// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_backend.hpp"
#include "backend/native/register_allocation.hpp"
#include "target/arm/encoding.hpp"

namespace cross::arm {

enum Condition : unsigned { Eq, Ne, Cs, Cc, Mi, Pl, Vs, Vc, Hi, Ls, Ge, Lt, Gt, Le, Al };
inline constexpr unsigned fp = 11, ip = 12, sp = 13, lr = 14, pc = 15, apsr = 80, fpscr = 81;

inline Op opcode(machine::TargetOpcodeId id) { return static_cast<Op>(id.value); }
inline machine::Register hard(unsigned unit, unsigned bits = 32) {
    return machine::Register::physical_register({unit}, {static_cast<std::uint16_t>(bits)});
}
inline bool floating(unsigned unit) { return unit >= 16 && unit < apsr; }
// Parallel copies between overlapping S, D and Q values are resolved
// in 32-bit pieces. There is no S spelling for either half of D16-D31.
inline bool high_lane(machine::Register r) {
    return floating(r.id) && r.id >= 48 && r.mode.bits == 32;
}
inline bool anchored(Op op) { return op >= Op::Relative && op <= Op::TlsDescriptor; }
inline unsigned address_bytes(Op op, bool t16) {
    if (op == Op::ThreadPointer) return t16 ? 18 : 4;
    const unsigned word = t16 ? 2 : 4;
    if (op == Op::TlsOffset) return word;
    if (op == Op::TlsDescriptor) return word + 4;
    return word * (op == Op::Relative ? 2 : 3);
}
inline bool memory(Op op) { return op >= Op::Ldr && op <= Op::Vstr; }
std::optional<std::uint32_t> unit(std::string_view name);
std::string name(machine::Register reg);
std::string_view mnemonic(machine::TargetOpcodeId id) noexcept;
Op access(bool load, unsigned bytes, bool sign = false);
const native::TargetFacts& facts();
native::RegisterFile register_file(const Subtarget&, const CompilerOptions&, const AbiEntry&);
std::optional<native::SelectedFunction> select(const mir::ManagedFunction&, const hir::Module&, const Subtarget&,
                                             const CompilerOptions&, Diagnostics&);
bool frame(native::FunctionLowering& lowering);
unsigned thumb_scratch(const Subtarget&, const CompilerOptions&);
inline bool thumb_commutes(Op op) {
    return op == Op::Adds || op == Op::Adcs || op == Op::Muls || op == Op::Ands || op == Op::Orrs || op == Op::Eors;
}
void schedule_values(machine::Function&, const Subtarget&, const native::RegisterFile&, const native::CallPreservation&);
void schedule_words(machine::Function&, const Subtarget&, bool rename);
void schedule_thumb1(machine::Function&, const native::RegisterFile&, bool speed);
void constrain_thumb1(machine::Function&, native::AllocationPolicy&);
void thumb_homes(machine::Function&, const native::RegisterFile&, OptimizationGoal, bool invariants, unsigned scratch,
                 bool fast_stack);
void thumb_transfers(machine::Function&, const std::vector<machine::Register>&);
void thumb1_words(machine::Function&, unsigned& label, const Subtarget&, const CompilerOptions&, Diagnostics&);
unsigned thumb1_max_bytes(const machine::Instruction&, bool pic);
bool thumb_link_branches(const machine::Function&, const Subtarget&, const CompilerOptions&);
void thumb1_branches(machine::Function&, unsigned scratch, bool pic, bool saved_link, bool compact);
void verify_thumb1(const machine::Function&, Diagnostics&);
// The form of an operation that sets N and Z for its result.
std::optional<Op> flag_setting(const machine::Instruction&, Encoding);
void prefer_narrow(native::AllocationPolicy&, const machine::Function&, OptimizationGoal);
void narrow_words(machine::Function&);
bool fold_operands(machine::Function&, const Subtarget&, bool speed, bool products);
std::optional<unsigned> predicate_condition(const machine::Instruction&);
void thumb_branches(machine::Function&, const CompilerOptions&);
void verify_thumb(const machine::Function&, Diagnostics&);
void predicate_arms(machine::Function&, const Subtarget&, const CompilerOptions&);
void final_words(machine::Function&, const Subtarget&, const CompilerOptions&, Diagnostics&, bool naked);
mir::ManagedAssembly emit(const machine::Module&, const hir::Module&, const Subtarget&, const CompilerOptions&,
                          Diagnostics&, native::DebugInfo*);
std::string table_name(const hir::Module&, const machine::Function&, std::size_t index);

} // namespace cross::arm
