// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/backend.hpp"

#include "backend/native/call_interfaces.hpp"
#include "backend/native/control_flow.hpp"
#include "backend/native/function_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/preservation.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_verifier.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/backend.hpp"
#include "target/powerpc/emission.hpp"
#include "target/powerpc/final_words.hpp"
#include "target/powerpc/frame.hpp"
#include "target/powerpc/machine.hpp"
#include "target/powerpc/passes.hpp"
#include "target/powerpc/relaxation.hpp"
#include "target/powerpc/selection.hpp"
#include "target/subtarget.hpp"

#include <algorithm>

namespace cross::powerpc {
namespace {

class Backend final : public native::FunctionBackend {
public:
    Backend() : FunctionBackend(target_facts()) {}

    native::JumpTableCosts dispatch_costs(const Subtarget&, const CompilerOptions&, unsigned) const override {
        return table_costs();
    }

    std::string_view architecture() const override { return "powerpc"; }

    void function_directives(std::string& text, const Subtarget& cpu) const override {
        const auto name = cpu.has_feature("paired") ? "gekko" :
                          cpu.has_feature("fp-graphics") ? "750" : "ppc";
        text.insert(0, std::string(".machine push\n.machine ") + name + "\n");
        text += ".machine pop\n";
    }

    native::MachineNames machine_names() const override {
        return powerpc::machine_names();
    }

    bool is_implicit_machine_symbol(const machine::SymbolOperand& symbol, const Subtarget& subtarget) const override {
        return subtarget.object_format() == ObjectFormat::Elf && symbol.relocation == got_base &&
               symbol.name == "_GLOBAL_OFFSET_TABLE_";
    }

    bool validate_hir(const hir::Module& hir_module, const Subtarget& subtarget,
                      const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (subtarget.object_format() != ObjectFormat::Elf) {
            diagnostics.command_error("PowerPC code generation supports ELF objects only");
        }
        if (options.position_independent && !options.data_bases.empty())
            diagnostics.command_error("PowerPC position-independent code requires -mdata-bases=none");
        for (const auto& object : hir_module.objects) {
            if (!object.is_thread_local) continue;
            if (std::ranges::any_of(options.data_bases, [](const auto& base) { return base.base == "r2"; }))
                diagnostics.error(object.location, "PowerPC TLS needs r2 as the thread pointer, not a data base");
        }
        native::check_data_base_registers(hir_module, subtarget, options, diagnostics);
        validate_interfaces(hir_module, subtarget, diagnostics);
        return diagnostics.errors() == 0;
    }

protected:
    std::optional<SelectedFunction> select_function(const mir::ManagedFunction& function, const hir::Module& module,
                                                    const Subtarget& subtarget, const CompilerOptions& options,
                                                    Diagnostics& diagnostics) const override {
        return powerpc::select_function(function, module, subtarget, options, diagnostics);
    }

    native::RegisterFile register_file(const Subtarget& subtarget, const CompilerOptions& options,
                                       const AbiEntry& abi) const override {
        return allocation_register_file(subtarget, options, abi);
    }

    std::span<const native::MachinePassInfo> selected_passes() const override { return powerpc::selected_passes(); }
    bool shares_code(const CompilerOptions& options) const override { return shares_epilogues(options); }

    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        auto& selected = lowering.selected;
        auto& function = selected.function;
        const auto& entity = lowering.entity;
        const auto& options = lowering.options;
        auto& file = lowering.file;
        optimize_selected(lowering);
        native::widen_integer_registers(function);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || entity.naked;
        policy.track_fixed_operands = policy.read_bound_registers = entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        policy.leave_wanted_registers = options.register_allocation;
        const bool speed = options.optimize_for == OptimizationGoal::Speed;
        policy.fewer_saves = !speed;
        policy.price_loop_phi_copies = options.register_allocation && options.cprop_registers && speed && !entity.naked;
        policy.preferred_uses = [](const auto& i) -> std::vector<std::size_t> {
            if (i.opcode == Opcode::Rlwimi) return {1};
            return {};
        };
        policy.is_phi = [](const auto& i) { return i.opcode == Opcode::Phi; };
        policy.constraints = [&](const auto& i) { return allocation_constraints(function, i); };
        if (options.rematerialize) {
            policy.is_rematerializable = [&](const auto& i) {
                // The low half of a symbol's address, not an increment.
                if (i.opcode == Opcode::Addi) return !std::holds_alternative<machine::ImmediateOperand>(i.operands.back());
                if (i.opcode != Opcode::StackAddress) return i.opcode == Opcode::MovImmediate || i.opcode == Opcode::Lis;
                const auto& at = std::get<machine::StackSlotOperand>(i.operands.front());
                return !at.offset && function.stack_slots[at.slot.value].kind == machine::StackSlotKind::Local;
            };
            policy.rematerialize_across_calls = [](const auto&, const native::CallSplitCosts& costs) {
                return costs.uses == 1;
            };
            const auto& cpu = lowering.subtarget;
            const auto add = cpu.instruction_cost(*find_instruction_cost(cpu.target(), "addi"));
            const auto load = cpu.instruction_cost(*find_instruction_cost(cpu.target(), "lwz"));
            if (options.register_allocation && !entity.naked) policy.address_recipes = !speed ? native::AddressRecipes::Fewer
                : 2 * std::max(add.issue, add.latency) < std::max(load.issue, load.latency)
                    ? native::AddressRecipes::Always : native::AddressRecipes::FewerExecuted;
        }
        const bool size = options.optimize_for == OptimizationGoal::Size ||
                          options.optimize_for == OptimizationGoal::MinimumSize;
        if (options.register_allocation && !entity.naked)
            policy.exchange = size ? native::AllocationPolicy::Exchange::Size : native::AllocationPolicy::Exchange::Speed;
        policy.keep_region_reloads = speed ||
            (size && options.peephole2 && options.register_allocation && !entity.naked);
        if (speed && options.register_allocation && !entity.naked) {
            policy.lending_phi = Opcode::Phi;
            policy.loop_constants = options.move_loop_invariants;
            const auto& cpu = lowering.subtarget;
            const auto load = cpu.instruction_cost(*find_instruction_cost(cpu.target(), "lwz"));
            policy.split_reload_regions = load.latency > load.issue;
        }
        if (speed && !function.jump_tables.empty()) {
            const auto& cpu = lowering.subtarget;
            const auto load = cpu.instruction_cost(*find_instruction_cost(cpu.target(), "lwz"));
            policy.dispatch_load_cost = load.latency / std::max(1U, load.issue);
            // PowerPC already prices loop copies and hinted forks.
            // Reorder ranges for the dispatch trial only.
            policy.price_loop_spills = options.register_allocation && !entity.naked && load.latency > load.issue;
        }
        // Compare a save and restore at each call with a home reloaded at each use.
        policy.call_split = [speed](const native::CallSplitCosts& costs) {
            return speed ? costs.use_weight + costs.hottest_use >= 2 * costs.call_weight
                         : costs.uses + 1 >= 2 * costs.calls;
        };
        if (!plan_frame_registers(function, file, lowering.diagnostics)) return std::nullopt;
        native::place_implicit_defs(function, policy.is_phi);
        unsigned scalar_saves = 0;
        if (speed) for (const auto& cache : lowering.subtarget.caches()) {
            if (cache.level == 1 && cache.kind == CacheKind::Instruction)
                scalar_saves = static_cast<unsigned>(cache.line / 4);
        }
        auto original = selected;
        bool scratch = false;
        for (;;) {
            if (!native::allocate_registers(function, file, lowering.own, policy, lowering.diagnostics).valid)
                return std::nullopt;
            reserve_exchange_slot(function, file, lowering.own);
            lowering.printer.print(native::MachinePoint::Allocation, function);
            if (!finalize_frame(selected, entity, lowering.abi, lowering.own, scalar_saves,
                                lowering.diagnostics, scratch))
                return std::nullopt;
            const auto address = frame_scratch(function);
            if (!scratch || file.reserved.contains(address)) break;
            file.reserved.insert(address);
            selected = std::move(original);
        }
        return 32;
    }

private:
    static native::InstructionConstraints allocation_constraints(const machine::Function& body,
                                                                const machine::Instruction& instruction) {
        native::InstructionConstraints result;
        if (instruction.opcode == Opcode::WordCopy)
            for (auto base : instruction.uses) result.distinct.emplace_back(instruction.defs.front(), base);
        // GPR copies of byte, halfword and word values use the
        // same register. Source and result may both stay live.
        const auto word = [&](machine::Register r) {
            return r.kind == machine::RegisterKind::Virtual && r.mode.bits <= 32 &&
                body.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Integer;
        };
        if (instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
            instruction.uses.size() == 1 && !instruction.may_load && !instruction.may_store &&
            word(instruction.defs[0]) && word(instruction.uses[0])) result.same_bits = true;
        const auto opcode = decode_opcode(instruction.opcode);
        if ((opcode == Opcode::Builtin || opcode == Opcode::Rlwimi) && !instruction.ties.empty()) {
            const auto& tie = instruction.ties.front();
            for (std::size_t index = 0; index < instruction.uses.size(); ++index) {
                if (index != tie.use)
                    result.distinct.emplace_back(instruction.defs[tie.definition], instruction.uses[index]);
            }
        }
        return result;
    }

    bool finalize_machine(machine::Module& module, const hir::Module& hir_module,
                          const Subtarget& base, const CompilerOptions& options,
                          Diagnostics& diagnostics) const override {
        if (!machine::verify(module, diagnostics)) return false;
        for (auto& function : module.functions) {
            const auto& subtarget = hir_module.function(function.source).processor(base);
            const auto* abi = native::interfaces::abi_model(function.abi, subtarget.target());
            auto file = allocation_register_file(subtarget, options, *abi);
            const auto& entity = hir_module.function(function.source);
            file.home_address = frame_scratch(function);
            if (!finish_allocation(function, file, entity, *abi, hir_module, subtarget, options, diagnostics,
                                   frame_base(function), Opcode::Xor, [&](const auto& i) {
                                       return allocation_constraints(function, i);
                                   })) return false;
            optimize_allocated(function, options);
            native::settle_resolved_locations(function);
            native::physicalize_registers(function);
            if (options.cprop_registers && options.register_allocation) elide_copies(function);
            const bool speed = options.optimize_for == OptimizationGoal::Speed;
            if (options.crossjumping && options.register_allocation && !entity.naked) {
                share_tails(function, speed);
                if (speed && options.reorder_blocks) native::gain_fallthroughs(function);
            }
            assign_copy_registers(function, file, hir_module, subtarget, options, Opcode::WordCopy, 14, 32);
            select_final_words(function, subtarget, options.debug_info.has_value(), diagnostics, *abi);
            if (diagnostics.errors()) return false;
            if (options.peephole2 && options.register_allocation) fold_updates(function);
            if (options.machine_combine) reuse_integer_flags(function);
            if (options.machine_combine && options.optimize_for == OptimizationGoal::Speed)
                branch_on_outcomes(function);
            if (options.schedule_insns2 && options.optimize_for == OptimizationGoal::Speed && !entity.naked)
                schedule_words(function, subtarget);
        }
        share_epilogues(module, hir_module, options);
        for (auto& function : module.functions) relax_branches(function);
        return diagnostics.errors() == 0;
    }

    bool verify_machine(const machine::Module& module, const Subtarget&, const CompilerOptions&,
                        Diagnostics& diagnostics) const override {
        for (const auto& f : module.functions) {
            if (!f.frame.finalized || !f.frame.program || f.frame.program->stack_pointer != hard(stack_pointer)) {
                diagnostics.error(f.location, "PowerPC frame program must use r1");
                return false;
            }
        }
        return true;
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

} // namespace cross::powerpc
