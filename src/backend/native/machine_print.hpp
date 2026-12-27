// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/machine_pass.hpp"
#include "middle/machine_ir.hpp"

#include <cstdint>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross {
class Diagnostics;
struct CompilerOptions;

namespace hir {
class Module;
}

namespace native {

// A target's spellings of Machine IR identities: an opcode's name in its
// opcode table, empty for none, and the assembler name of physical storage
// read at a width.
struct MachineNames {
    std::string_view (*opcode)(machine::TargetOpcodeId) noexcept {};
    std::string (*physical_register)(machine::PhysicalRegisterId,
                                     machine::IntegerMode) {};
    std::string_view (*relocation)(machine::TargetRelocationId) {};
};

// Writes `function` as text; `module` names its types and callees.
void print_machine_function(std::ostream& out,
                            const machine::Function& function,
                            const MachineNames& names,
                            const hir::Module& module);

// The points of every target's pipeline that --print-machine-after names
// besides the target's passes: after instruction selection, after register
// allocation, and as the assembly emitter receives a function.
enum class MachinePoint : std::uint8_t { Selection, Allocation, Final };

// Prints functions to standard error where --print-machine-after asks. As
// a pipeline's observer it prints the selection point before the first
// pass, a requested pass after it runs, and the allocation point after the
// last register-allocation pass.
class MachinePrinter final : public MachinePassObserver {
public:
    MachinePrinter(const CompilerOptions& options, MachineNames names,
                   const hir::Module& module, Diagnostics& diagnostics);

    void print(MachinePoint point, const machine::Function& function) const;
    // Reports each requested name that is neither `all`, a point, nor one
    // of `passes`.
    void check(std::span<const MachinePassInfo> passes) const;

    [[nodiscard]] bool active() const override { return !requests_.empty(); }
    void begin(std::span<const MachinePassInfo> passes,
               const machine::Function& function) const override;
    void after(const MachinePassInfo& pass, const machine::Function& function,
               bool changed, bool stage_ends) const override;

private:
    [[nodiscard]] bool requested(std::string_view name) const;
    void print(std::string_view name, const machine::Function& function,
               bool changed) const;

    const std::vector<std::string>& requests_;
    MachineNames names_;
    const hir::Module& module_;
    Diagnostics& diagnostics_;
};

} // namespace native
} // namespace cross
