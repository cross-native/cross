// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/backend.hpp"

#include "common/options.hpp"
#include "middle/mir_transform.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/emission.hpp"
#include "target/aarch64/frame.hpp"
#include "target/aarch64/jump_tables.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/passes.hpp"
#include "target/aarch64/selection.hpp"
#include "target/aarch64/relaxation.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_verifier.hpp"
#include "target/backend.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <string>

namespace cross::aarch64 {
namespace {

bool manual_location(const std::optional<std::string>& location) {
    return location && *location != "auto";
}

class Backend final : public TargetBackend {
public:
    std::string_view architecture() const override { return "aarch64"; }

    native::MachineNames machine_names() const override {
        return aarch64::machine_names();
    }

    bool validate_hir(const hir::Module& hir_module, const Subtarget& subtarget,
                      const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (subtarget.object_format() != ObjectFormat::Elf) {
            diagnostics.command_error("AArch64 code generation supports ELF objects only");
        }
        if (options.code_model != CodeModel::Small) {
            diagnostics.command_error("AArch64 code generation supports only the small code model");
        }
        for (const auto& function : hir_module.functions) {
            if (function.ownership == hir::BodyOwnership::Discarded) continue;
            const bool defined = function.definition != nullptr;
            if (function.naked) {
                diagnostics.error(function.location,
                                  "AArch64 code generation does not yet support naked functions");
                continue;
            }
            if (!defined) continue;
            if (manual_location(function.result_location) ||
                std::any_of(function.parameters.begin(), function.parameters.end(),
                            [](const hir::Parameter& parameter) {
                                return manual_location(parameter.physical_location);
                            })) {
                diagnostics.error(function.location,
                                  "AArch64 code generation does not yet support manual register "
                                  "endpoints; use a registered ABI");
            }
            const auto interrupt = [](const FunctionDecl* declaration) {
                return declaration && declaration->attribute("interrupt");
            };
            if (interrupt(function.definition) ||
                std::any_of(function.declarations.begin(), function.declarations.end(),
                            interrupt)) {
                diagnostics.error(function.location,
                                  "AArch64 has no registered interrupt ABI");
            }
        }
        return diagnostics.errors() == 0;
    }

    mir::RawModule lower_raw(const hir::Module&, const Subtarget&, Diagnostics&) const override {
        return {};
    }

    mir::AssemblyBundle emit_raw_assembly(const mir::RawModule&, const mir::ManagedModule&,
                                          const hir::Module&, const Subtarget&,
                                          const CompilerOptions&, Diagnostics&) const override {
        return {};
    }

    bool prepare_managed(mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                         const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (options.emit == EmitKind::LlvmTextDebug || options.emit == EmitKind::GimpleTextDebug ||
            options.emit == EmitKind::GimpleRtlTextDebug) return diagnostics.errors() == 0;
        bool changed = false;
        for (auto& function : managed.functions) {
            const auto& entity = module.function(function.source);
            const auto* abi = abi_model(entity.abi);
            const auto layout = abi ? classify_function(module, entity, subtarget, *abi)
                                    : std::optional<SignatureLayout>{};
            if (layout) changed = mir::lower_record_parameters(function, module, subtarget, options,
                                                              layout->call.arguments) || changed;
        }
        return (!changed || mir::verify(managed, module, diagnostics)) && diagnostics.errors() == 0;
    }

    machine::Module lower_machine(const mir::ManagedModule& managed_module,
                                  const hir::Module& hir_module, const Subtarget& subtarget,
                                  const CompilerOptions& options,
                                  Diagnostics& diagnostics) const override {
        machine::Module result;
        const native::MachinePrinter printer(options, machine_names(), hir_module, diagnostics);
        printer.check(selected_passes());
        auto selected = select_module(managed_module, hir_module, subtarget, options, diagnostics);
        for (auto& function : selected) {
            const auto& entity = hir_module.function(function.function.source);
            const auto* abi = abi_model(entity.abi);
            auto file = allocation_register_file(subtarget, options, *abi);
            const auto colors = [&](std::size_t index) {
                return static_cast<unsigned>(std::count_if(
                    file.classes[index].order.begin(), file.classes[index].order.end(),
                    [&](const auto& candidate) { return !file.reserved.contains(candidate.first); }));
            };
            optimize_selected(function.function, hir_module, subtarget, options,
                              {colors(0), colors(1)}, printer);
            native::AllocationPolicy policy;
            policy.enabled = options.register_allocation;
            policy.is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
            if (options.rematerialize) policy.is_rematerializable = [](const machine::Instruction& instruction) {
                return instruction.opcode == Opcode::MovImmediate || instruction.opcode == Opcode::Adrp ||
                       instruction.opcode == Opcode::AdrpGot || instruction.opcode == Opcode::Adr ||
                       instruction.opcode == Opcode::FmovImmediate;
            };
            policy.call_split = [](std::size_t uses, std::size_t calls) { return uses + 1 >= 2 * calls; };
            // A lane insertion and a multiply-add copy their vector into
            // the result before they read the other operands, which must
            // therefore live elsewhere.
            policy.constraints = [](const machine::Instruction& instruction) {
                native::InstructionConstraints result;
                const auto opcode = decode_opcode(instruction.opcode);
                if (opcode == Opcode::VectorInsertLane) {
                    result.distinct.emplace_back(instruction.defs.front(), instruction.uses[1]);
                } else if (opcode == Opcode::VectorFmla || opcode == Opcode::VectorFmls ||
                           opcode == Opcode::VectorMla || opcode == Opcode::VectorMls) {
                    result.distinct.emplace_back(instruction.defs.front(), instruction.uses[1]);
                    result.distinct.emplace_back(instruction.defs.front(), instruction.uses[2]);
                }
                return result;
            };
            policy.preferred_uses = [](const machine::Instruction& instruction) -> std::vector<std::size_t> {
                switch (decode_opcode(instruction.opcode)) {
                case Opcode::VectorInsert:
                case Opcode::VectorInsertLane:
                case Opcode::VectorFmla:
                case Opcode::VectorFmls:
                case Opcode::VectorMla:
                case Opcode::VectorMls: return {0};
                case Opcode::VectorSelect: return {0, 1, 2};
                default: return {};
                }
            };
            policy.save_cost = [](const native::DenseSet& saved, std::uint16_t unit) {
                return (unit > 0 && saved.contains(unit - 1U)) || saved.contains(unit + 1U) ? 0U : 1U;
            };
            const auto own = function_preservation(file, subtarget, options, entity);
            std::uint64_t upper_frame = 32;
            for (const auto& slot : function.function.stack_slots) upper_frame += slot.size + slot.alignment;
            for (auto mode : function.function.virtual_registers) upper_frame += (mode.bits + 7U) / 8U + 16U;
            for (auto bits : own.preserved_bits) upper_frame += (bits + 7U) / 8U + 16U;
            std::uint32_t incoming_offset = 0;
            for (const auto& incoming : function.incoming_arguments) incoming_offset = std::max(incoming_offset, incoming.second);
            upper_frame += incoming_offset;
            if (upper_frame > 4095) file.reserved.insert(frame_scratch);
            std::optional<SelectedFunction> original;
            if (!file.reserved.contains(frame_scratch)) original = function;
            if (!native::allocate_registers(function.function, file, own, policy, diagnostics).valid) continue;
            printer.print(native::MachinePoint::Allocation, function.function);
            if (!finalize_frame(function, entity, *abi, own, options, diagnostics)) continue;
            const auto far = [&](const machine::Instruction& instruction) {
                return std::find(instruction.clobbers.begin(), instruction.clobbers.end(), gpr(frame_scratch, 64)) != instruction.clobbers.end();
            };
            const bool needs_scratch = std::any_of(function.function.blocks.begin(), function.function.blocks.end(), [&](const auto& block) {
                return std::any_of(block.instructions.begin(), block.instructions.end(), far);
            });
            if (needs_scratch && !file.reserved.contains(frame_scratch)) {
                function = std::move(*original);
                file.reserved.insert(frame_scratch);
                if (!native::allocate_registers(function.function, file, own, policy, diagnostics).valid) continue;
                printer.print(native::MachinePoint::Allocation, function.function);
                if (!finalize_frame(function, entity, *abi, own, options, diagnostics)) continue;
            }
            result.functions.push_back(std::move(function.function));
        }
        return result;
    }

    bool finalize_machine(machine::Module& module, const hir::Module& hir_module,
                          const Subtarget& subtarget, const CompilerOptions& options,
                          Diagnostics& diagnostics) const override {
        const auto is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
        for (auto& function : module.functions) {
            const auto file = allocation_register_file(subtarget, options, *abi_model(function.abi));
            const auto own = function_preservation(file, subtarget, options, hir_module.function(function.source));
            if (!native::verify_allocation(function, file, own, is_phi, diagnostics)) return false;
            // Three eor exchange general registers; a cycle of floating ones
            // goes through a free register.
            if (!native::materialize_phi_copies(function, file, own, is_phi,
                    [](machine::Register a, machine::Register b, const machine::Instruction& near) {
                        std::vector<machine::Instruction> code;
                        if (vector_register(a.id) || vector_register(b.id)) return code;
                        a.mode = b.mode = machine::i64;
                        for (int step = 0; step < 3; ++step) {
                            machine::Instruction instruction;
                            instruction.opcode = Opcode::Eor;
                            instruction.location = near.location;
                            instruction.defs = {step == 1 ? b : a};
                            instruction.uses = {a, b};
                            instruction.operands = {machine::RegisterOperand{a}, machine::RegisterOperand{b}};
                            code.push_back(std::move(instruction));
                        }
                        return code;
                    }, diagnostics)) return false;
            (void)mark_frame_accesses(function, *abi_model(function.abi), options, diagnostics);
            optimize_allocated(function, options);
            native::physicalize_registers(function);
            relax_branches(function);
        }
        return diagnostics.errors() == 0;
    }

    bool verify_machine(const machine::Module& module, const Subtarget&, const CompilerOptions&,
                        Diagnostics& diagnostics) const override {
        bool valid = true;
        for (const auto& function : module.functions) {
            const auto allocated = [&](const machine::Register& value) {
                return value.kind == machine::RegisterKind::Physical ||
                       (value.id < function.virtual_register_assignments.size() &&
                        function.virtual_register_assignments[value.id]);
            };
            if (!function.frame.program ||
                function.frame.program->stack_pointer != gpr(stack_pointer, 64)) {
                diagnostics.error(function.location,
                                  "AArch64 frame program must use sp in the address mode");
                valid = false;
            }
            machine::for_each_instruction(function, [&](const machine::Instruction& instruction) {
                const auto opcode = decode_opcode(instruction.opcode);
                if (instruction.kind == machine::InstructionKind::Target &&
                    (opcode == Opcode::None || opcode == Opcode::Phi || opcode == Opcode::AtomicRmw)) {
                    diagnostics.error(instruction.location,
                                      "AArch64 Machine IR contains an unselected opcode '" +
                                          std::string(opcode_name(instruction.opcode)) + "'");
                    valid = false;
                }
                const bool frame = opcode == Opcode::FrameAdjust || opcode == Opcode::FrameCopy ||
                                   opcode == Opcode::FrameSave || opcode == Opcode::FrameRestore;
                if (frame != instruction.frame_effect.has_value()) {
                    diagnostics.error(instruction.location,
                                      "AArch64 frame opcode and effects disagree");
                    valid = false;
                }
                for (const auto* registers :
                     {&instruction.defs, &instruction.uses, &instruction.clobbers}) {
                    if (!std::all_of(registers->begin(), registers->end(), allocated)) {
                        diagnostics.error(instruction.location,
                                          "AArch64 instruction keeps an unallocated register");
                        valid = false;
                        return;
                    }
                }
            });
        }
        return valid;
    }

    mir::ManagedAssembly emit_machine_assembly(machine::Module& machine_module,
                                               const mir::ManagedModule&,
                                               const hir::Module& hir_module,
                                               const Subtarget& subtarget,
                                               const CompilerOptions& options,
                                               Diagnostics& diagnostics) const override {
        return emit_assembly(machine_module, hir_module, subtarget, options, diagnostics, nullptr);
    }

    mir::ManagedAssembly emit_machine_assembly_with_debug(
        machine::Module& machine_module, const mir::ManagedModule&,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo& debug,
        Diagnostics& diagnostics) const override {
        return emit_assembly(machine_module, hir_module, subtarget, options, diagnostics, &debug);
    }
};

} // namespace

const TargetBackend& backend() {
    static const Backend result;
    return result;
}

} // namespace cross::aarch64
