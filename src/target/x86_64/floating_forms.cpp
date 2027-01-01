// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/floating_forms.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <array>

namespace cross::x86_64 {

machine::Register x87_top() {
    return machine::Register::physical_register({find_register_view("st0")->storage_id}, {80});
}

machine::Register vector_scratch(unsigned index, machine::IntegerMode width) {
    constexpr std::array names{"xmm0", "xmm1", "xmm2", "xmm3", "xmm4"};
    return machine::Register::physical_register({find_register_view(names[index])->storage_id}, width);
}

namespace {

bool x87_binary_arithmetic(machine::TargetOpcodeId opcode) {
    return opcode == Opcode::Fadd || opcode == Opcode::Fsub ||
           opcode == Opcode::Fmul || opcode == Opcode::Fdiv;
}

} // namespace

X87EnvironmentChanges x87_environment_changes(const machine::Instruction& operation,
                                              const Subtarget& subtarget,
                                              const CompilerOptions& options) {
    const auto op = operation.opcode;
    const bool extended_result =
        !operation.defs.empty() && operation.defs.front().mode.bits == 80;
    const bool arithmetic = extended_result && x87_binary_arithmetic(op);
    const bool narrowing = op == Opcode::Ftruncate && operation.uses.front().mode.bits == 80;
    const bool integer_conversion = extended_result &&
        ((op == Opcode::Sitofp && operation.uses.front().mode.bits == 128) ||
         (op == Opcode::Uitofp && operation.uses.front().mode.bits >= 64));
    return {
        subtarget.object_format() == ObjectFormat::Coff &&
            (arithmetic || (extended_result && op == Opcode::Fsqrt) || integer_conversion),
        options.floating_environment.flush_denormal_results && (arithmetic || narrowing),
    };
}

} // namespace cross::x86_64
