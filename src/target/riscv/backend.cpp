// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/backend.hpp"

#include "backend/native/call_interfaces.hpp"
#include "backend/native/control_flow.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/riscv/emission.hpp"
#include "target/riscv/machine.hpp"

namespace cross::riscv {
namespace {

native::InstructionConstraints constraints(const machine::Instruction& i) {
    native::InstructionConstraints result;
    // A truncation can leave high bits in a register that will not
    // survive a spill of the narrower result.
    result.same_bits = i.kind == machine::InstructionKind::Copy && !i.may_load && !i.may_store &&
        i.defs.size() == 1 && i.uses.size() == 1 && i.defs[0].mode == i.uses[0].mode &&
        i.defs[0].kind == machine::RegisterKind::Virtual && i.uses[0].kind == machine::RegisterKind::Virtual;
    if (i.opcode == Opcode::SoftMultiply || i.opcode == Opcode::SoftDivide || i.opcode == Opcode::Atomic)
        for (auto d : i.defs) for (auto u : i.uses) result.distinct.emplace_back(d, u);
    return result;
}

class Backend final : public native::FunctionBackend {
public:
    Backend() : FunctionBackend(facts(0)) {}
    std::string_view architecture() const override { return "riscv"; }
    native::MachineNames machine_names() const override {
        return {mnemonic, [](machine::PhysicalRegisterId id, machine::IntegerMode) { return reg_name(id.value); }};
    }
    native::JumpTableCosts dispatch_costs(const Subtarget&, const CompilerOptions&, unsigned bits) const override {
        return table_costs(bits);
    }
    bool validate_hir(const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options,
                      Diagnostics& diagnostics) const override {
        const auto unsupported = [](const AbiEntry& abi, const Subtarget& processor) -> std::string_view {
            if (abi.elf_abi_tag == "single" && !processor.has_feature("f"))
                return "the single-float ABI requires the F extension";
            if (abi.elf_abi_tag == "double" && !processor.has_feature("d"))
                return "the double-float ABI requires the D extension";
            if (processor.has_feature("e") && abi.interrupt.empty() && abi.elf_abi_tag != "embedded")
                return "the reduced RISC-V register set requires the ilp32e ABI";
            return {};
        };
        if (const auto reason = unsupported(cpu.abi_info(), cpu); !reason.empty()) {
            diagnostics.command_error(std::string(reason));
            return false;
        }
        for (const auto& f : module.functions) {
            const auto* abi = native::interfaces::abi_model(f.abi, cpu.target());
            if (!abi) continue;
            if (const auto reason = unsupported(*abi, f.processor(cpu)); !reason.empty())
                diagnostics.error(f.location, std::string(reason));
        }
        native::check_data_base_registers(module, cpu, options, diagnostics);
        validate_interfaces(module, cpu, diagnostics);
        return diagnostics.errors() == 0;
    }

private:
    std::optional<native::SelectedFunction> select_function(const mir::ManagedFunction& function,
        const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options, Diagnostics& d) const override {
        return riscv::select(function, module, cpu, options, d);
    }
    native::RegisterFile register_file(const Subtarget& cpu, const CompilerOptions& options,
                                       const AbiEntry& abi) const override {
        return registers(cpu, options, abi);
    }
    std::span<const native::MachinePassInfo> selected_passes() const override { return {}; }
    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        const auto& options = lowering.options;
        auto& f = lowering.selected.function;
        native::widen_integer_registers(f);
        if (options.cprop_registers) (void)native::propagate_word_copies(f, Opcode::Phi);
        if (options.register_allocation) (void)native::eliminate_dead_definitions(f, {}, true);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || lowering.entity.naked;
        policy.track_fixed_operands = lowering.entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        policy.leave_wanted_registers = options.register_allocation;
        policy.is_phi = [](const auto& i) { return i.opcode == Opcode::Phi; };
        policy.constraints = constraints;
        if (options.rematerialize) policy.is_rematerializable = [](const auto& i) {
            return i.opcode == Opcode::Constant || i.opcode == Opcode::Address || i.opcode == Opcode::High;
        };
        native::place_implicit_defs(f, policy.is_phi);
        if (!allocate(lowering, policy)) return {};
        if (options.machine_cse && options.register_allocation && !lowering.entity.naked && !f.calls_returns_twice)
            (void)native::reuse_held_constants(f, {
                [](const auto& i) { return i.opcode == Opcode::Constant || i.opcode == Opcode::High ||
                                           i.opcode == Opcode::Address || i.opcode == Opcode::StackAddress; },
                policy.is_phi,
                [&](machine::Register r, const auto& visit) {
                    if (r.kind == machine::RegisterKind::Physical) visit(r.id);
                    else if (const auto id = machine::storage_register(f, r.id)) visit(id->value);
                }});
        return lowering.module.address_bits;
    }

    bool allocate(native::FunctionLowering& lowering, const native::AllocationPolicy& policy) const {
        auto& selected = lowering.selected;
        auto& f = selected.function;
        auto& file = lowering.file;
        auto busy = file.reserved;
        machine::for_each_instruction(f, [&](const auto& i) {
            for (const auto* list : {&i.defs, &i.uses}) for (const auto r : *list)
                if (r.kind == machine::RegisterKind::Physical) busy.insert(r.id);
        });
        if (f.frame.dynamic_stack || f.frame.cfa_anchor_register) {
            unsigned id = fp;
            while (id < 32 && (busy.contains(id) || !lowering.own.preserved_bits[id])) ++id;
            if (id == 32) {
                lowering.diagnostics.error(f.location, "no available RISC-V frame pointer");
                return false;
            }
            f.frame.cfa_anchor_register = machine::PhysicalRegisterId{id};
            file.reserved.insert(id);
        }
        auto original = selected;
        for (;;) {
            if (!native::allocate_registers(f, file, lowering.own, policy, lowering.diagnostics).valid) return false;
            reserve_exchange_slot(f, file, lowering.own);
            bool scratch{};
            if (!plan_frame(lowering, scratch)) return false;
            if (!scratch || f.expansion_registers) break;
            unsigned id = 5;
            while (id < 32 && (busy.contains(id) || lowering.own.preserved_bits[id])) ++id;
            // Interrupt entry saves ra above the ordinary frame.
            if (!lowering.abi.interrupt.empty()) id = ra;
            if (id == 32) {
                lowering.diagnostics.error(f.location, "no temporary for a large RISC-V frame");
                return false;
            }
            selected = std::move(original);
            file.reserved.insert(id);
            file.home_address = id;
            f.expansion_registers.emplace().front().value = id;
        }
        lowering.printer.print(native::MachinePoint::Allocation, f);
        return true;
    }

    bool finalize_machine(machine::Module& module, const hir::Module& hir_module,
                          const Subtarget& base_cpu, const CompilerOptions& options, Diagnostics& d) const override {
        if (!machine::verify(module, d)) return false;
        for (auto& f : module.functions) {
            const auto& entity = hir_module.function(f.source);
            const auto& cpu = entity.processor(base_cpu);
            const auto* abi = native::interfaces::abi_model(f.abi, cpu.target());
            auto file = registers(cpu, options, *abi);
            if (f.expansion_registers) {
                const auto scratch = f.expansion_registers->front().value;
                file.home_address = scratch;
                file.reserved.insert(scratch);
            }
            if (!finish_allocation(f, file, entity, *abi, hir_module, cpu, options, d, base(f), Opcode::Xor,
                                   constraints)) return false;
            native::settle_resolved_locations(f);
            native::physicalize_registers(f);
            if (options.reorder_blocks && !entity.naked) native::gain_fallthroughs(f);
            final_words(f, facts(hir_module.address_bits, cpu.has_feature("e")), options.debug_info.has_value(), d);
        }
        return d.errors() == 0;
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

} // namespace cross::riscv
