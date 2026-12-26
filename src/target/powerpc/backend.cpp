// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/backend.hpp"

#include "backend/native/call_interfaces.hpp"
#include "backend/native/function_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/preservation.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_verifier.hpp"
#include "backend/native/variable_locations.hpp"
#include "backend/native/tls.hpp"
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
            if (native::uses_tls_descriptor(native::elf_tls_model(object, options)))
                diagnostics.error(object.location, "PowerPC TLS supports only local-exec and initial-exec");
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

    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        auto& selected = lowering.selected;
        auto& function = selected.function;
        const auto& entity = lowering.entity;
        const auto& options = lowering.options;
        auto& file = lowering.file;
        optimize_selected(lowering);
        native::widen_integer_registers(function);
        if (needs_fp(function)) file.reserved.insert(frame_pointer);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || entity.naked;
        policy.track_fixed_operands = entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        const bool speed = options.optimize_for == OptimizationGoal::Speed;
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
        policy.keep_region_reloads = speed;
        if (speed && !function.jump_tables.empty()) {
            const auto& cpu = lowering.subtarget;
            const auto load = cpu.instruction_cost(*find_instruction_cost(cpu.target(), "lwz"));
            policy.dispatch_load_cost = load.latency / std::max(1U, load.issue);
        }
        // Compare a save and restore at each call with a home reloaded at each use.
        policy.call_split = [speed](const native::CallSplitCosts& costs) {
            return speed ? costs.use_weight + costs.hottest_use >= 2 * costs.call_weight
                         : costs.uses + 1 >= 2 * costs.calls;
        };
        native::place_implicit_defs(function, policy.is_phi);
        auto original = selected;
        for (;;) {
            if (!native::allocate_registers(function, file, lowering.own, policy, lowering.diagnostics).valid)
                return std::nullopt;
            reserve_exchange_slot(function, file, lowering.own);
            lowering.printer.print(native::MachinePoint::Allocation, function);
            bool scratch = false;
            if (!finalize_frame(selected, entity, lowering.abi, options.optimize_for, lowering.diagnostics, scratch))
                return std::nullopt;
            if (!scratch || file.reserved.contains(frame_scratch)) break;
            file.reserved.insert(frame_scratch);
            selected = std::move(original);
        }
        return 32;
    }

private:
    // An exchange of floating registers on an edge needs a third one. If every
    // register that this function may write is in use, it goes through memory.
    static void reserve_exchange_slot(machine::Function& function, const native::RegisterFile& file,
                                      const native::CallPreservation& own) {
        bool exchanges = false;
        machine::for_each_instruction(function, [&](const auto& i) {
            exchanges |= i.opcode == Opcode::Phi &&
                function.virtual_register_classes[i.defs[0].id] == machine::VirtualRegisterClass::Floating;
        });
        native::DenseSet used(file.units.size());
        for (const auto assignment : function.virtual_register_assignments) if (assignment) used.insert(assignment->value);
        for (unsigned unit = 32; unit < 64; ++unit)
            if (!used.contains(unit) && !file.reserved.contains(unit) && !own.preserved_bits[unit]) exchanges = false;
        if (!exchanges || std::ranges::any_of(function.stack_slots, [](const auto& s) { return s.name == "$phi.cycle"; }))
            return;
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = machine::StackSlotKind::Spill;
        slot.name = "$phi.cycle";
        slot.size = slot.alignment = 8;
        function.stack_slots.push_back(std::move(slot));
    }

    static native::InstructionConstraints allocation_constraints(const machine::Function& body,
                                                                const machine::Instruction& instruction) {
        native::InstructionConstraints result;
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
                          const Subtarget& subtarget, const CompilerOptions& options,
                          Diagnostics& diagnostics) const override {
        const auto is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
        for (auto& function : module.functions) {
            const auto* abi = native::interfaces::abi_model(function.abi, subtarget.target());
            auto file = allocation_register_file(subtarget, options, *abi);
            const auto& entity = hir_module.function(function.source);
            if (entity.naked) {
                const auto layout = native::interfaces::classify_function(hir_module, entity, subtarget, *abi);
                std::vector<std::uint32_t> results;
                for (const auto& result : layout->results) for (const auto& piece : result.pieces)
                    if (const auto unit = physical_register(piece.location.reg)) results.push_back(*unit);
                native::constrain_naked_registers(file, entity, results, target_facts());
            }
            if (function.frame.has_frame_pointer) file.reserved.insert(frame_pointer);
            const auto own =
                native::preserved_by_function(file, subtarget, options, hir_module, entity, target_facts());
            native::AllocationVerification verification;
            verification.constraints = [&](const machine::Instruction& instruction) {
                return allocation_constraints(function, instruction);
            };
            if (!native::verify_allocation(function, file, own, is_phi, diagnostics, verification)) return false;
            native::erase_implicit_defs(function);
            // -g: where the variables are, from the liveness of the values
            // before their phis become copies, in the registers they take.
            if (!function.debug_states.empty()) {
                native::VariableLocations::Target target;
                target.is_phi = is_phi;
                target.reg = [&function](machine::Register value) -> std::optional<unsigned> {
                    if (value.kind == machine::RegisterKind::Physical) return dwarf_register(value.id);
                    if (value.id >= function.virtual_register_assignments.size() ||
                        !function.virtual_register_assignments[value.id])
                        return std::nullopt;
                    return dwarf_register(function.virtual_register_assignments[value.id]->value);
                };
                target.home = [](machine::Register) -> std::optional<native::DebugLocation> {
                    return std::nullopt;
                };
                native::VariableLocations(function, std::move(target)).resolve(function);
            }
            // Callers may already keep live values in the registers this
            // function's private clobber summary promised to preserve.
            if (options.ipa_ra && options.register_allocation &&
                native::summarized(entity, options.position_independent)) {
                const auto written = native::written_registers(function, file, own, target_facts());
                for (const auto& unit : file.units) {
                    const auto id = unit.id.value;
                    if (own.preserved_bits[id] < unit.bits &&
                        !std::ranges::binary_search(written, id, {}, &machine::PhysicalRegisterId::value))
                        file.reserved.insert(id);
                }
            }
            // Three XORs exchange words when there is no free temporary.
            if (!native::materialize_phi_copies(function, file, own, is_phi,
                    [](machine::Register a, machine::Register b, const machine::Instruction& near) {
                        std::vector<machine::Instruction> code;
                        if (floating(a.id) || floating(b.id)) return code;
                        a.mode = b.mode = machine::i32;
                        for (int step = 0; step < 3; ++step) {
                            machine::Instruction instruction;
                            instruction.opcode = Opcode::Xor;
                            instruction.location = near.location;
                            instruction.defs = {step == 1 ? b : a};
                            instruction.uses = {a, b};
                            instruction.operands = {machine::RegisterOperand{a}, machine::RegisterOperand{b}};
                            code.push_back(std::move(instruction));
                        }
                        return code;
                    }, diagnostics, machine_opcode(Opcode::Xor))) return false;
            optimize_allocated(function, options);
            native::settle_resolved_locations(function);
            native::physicalize_registers(function);
            if (options.cprop_registers && options.register_allocation) elide_copies(function);
            if (options.crossjumping && options.register_allocation && !entity.naked)
                share_tails(function, options.optimize_for == OptimizationGoal::Speed);
            select_final_words(function, subtarget, options.debug_info.has_value(), diagnostics,
                               abi->back_chain.has_value());
            if (diagnostics.errors()) return false;
            if (options.peephole2 && options.register_allocation) fold_updates(function);
            if (options.machine_combine) reuse_integer_flags(function);
            if (options.machine_combine && options.optimize_for == OptimizationGoal::Speed)
                branch_on_outcomes(function);
            if (options.schedule_insns2 && options.optimize_for == OptimizationGoal::Speed && !entity.naked)
                schedule_words(function, subtarget);
        }
        if (options.crossjumping && options.register_allocation)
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
