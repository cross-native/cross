// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/backend.hpp"

#include "backend/native/function_cache.hpp"
#include "backend/native/function_jobs.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/call_interfaces.hpp"
#include "common/options.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/emission.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/frame.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/jump_tables.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/passes.hpp"
#include "target/aarch64/selection.hpp"
#include "target/aarch64/relaxation.hpp"
#include "target/aarch64/schedule.hpp"
#include "backend/native/partition.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_verifier.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/backend.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::aarch64 {
namespace {

// The copy is an ordinary fallthrough block of physical words. Relaxation
// must see its size, and may still need to expand the branch around it.
void duplicate_dispatch(machine::Function& function, const Subtarget& subtarget,
                        const CompilerOptions& options) {
    using I = aarch64::Instruction;
    const auto price = [&](const machine::Instruction& op) -> std::optional<unsigned> {
        const auto cost = [&](InstructionCostId instruction) { return 2 * subtarget.instruction_cost(instruction).issue; };
        switch (decode_opcode(op.opcode)) {
        case Opcode::DebugAnchor: return 0;
        case Opcode::Mov: return cost(I::Mov);
        case Opcode::And: case Opcode::AndImmediate: return cost(I::And);
        case Opcode::Add: case Opcode::AddImmediate: case Opcode::AddShifted:
        case Opcode::AddExtended: case Opcode::AddLow: return cost(I::Add);
        case Opcode::Adrp: return cost(I::Adrp);
        case Opcode::Adr: return cost(I::Adr);
        case Opcode::Ubfx: return cost(I::Ubfx);
        case Opcode::Sxtw: return cost(I::Sxtw);
        case Opcode::Uxtw: return cost(I::Mov);
        case Opcode::LoadU8: return cost(I::Ldrb);
        case Opcode::LoadU16: return cost(I::Ldrh);
        case Opcode::Load32: case Opcode::Load64:
            // Scalar, floating and vector loads share a mnemonic price.
            return cost(find_instruction_cost(subtarget.target(), "ldr").value_or(I::Ldr));
        case Opcode::LoadS32: return cost(I::Ldrsw);
        default: return std::nullopt;
        }
    };
    const native::DispatchPolicy policy{Opcode::B, Opcode::Br, 0, price};
    const auto sites = native::dispatch_copies(function, subtarget, options, policy);
    if (sites.empty()) return;
    using Kind = machine::InstructionKind;
    for (const auto site : sites) {
        auto& from = function.blocks[site.source.value];
        auto& tail = function.blocks[site.tail.value];
        if (tail.predecessors.size() <= 1 ||
            (from.successors.size() == 2 && from.successors[0] == from.successors[1])) continue;
        auto& code = from.instructions;
        machine::Block copy;
        copy.id = {static_cast<std::uint32_t>(function.blocks.size())};
        copy.location = tail.location;
        copy.instructions = tail.instructions;
        copy.successors = tail.successors;
        copy.reachable = true;
        copy.debug_phi_homes = tail.debug_phi_homes;
        if (code.back().kind == Kind::ConditionalBranch) {
            // select_condition ended the block with a conditional and B.
            // The conditional alone now reaches both successors.
            code.pop_back();
            code.back().kind = Kind::ConditionalBranch;
            code.back().operands.push_back(machine::BlockOperand{copy.id});
            std::swap(from.successors[0], from.successors[1]);
        } else {
            code.back().opcode = Opcode::None;
            code.back().operands.front() = machine::BlockOperand{copy.id};
        }
        from.redirect_successor(tail.id, copy.id);
        tail.count.reset();
        std::erase(tail.predecessors, from.id);
        const auto at = std::ranges::find(function.layout, from.id);
        function.layout.insert(at + 1, copy.id);
        function.blocks.push_back(std::move(copy));
    }
    // Relaxation rebuilds predecessor lists after placing branch islands.
}

// Plans the interface of each function that only direct calls of the group
// reach, outside the code that may reach it otherwise: an `in` parameter
// that its body does not read, which travels whole in registers, takes no
// piece, so its callers pass nothing for it; and the cell of an `out` or
// `inout` parameter of 32 or 64 bits that the body only copies in and out,
// and whose channel every caller only copies in just before the call and out
// just after it, comes back in a register: an `inout` one in the register it
// arrives in where calls change that register, the others in x0 beside no
// result, then x1-x7 and x9-x15.
bool plan_dynamic_interfaces(const mir::ManagedModule& managed, hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options) {
    if (!options.private_abi || !options.ipa_ra || !options.register_allocation) return false;
    // A function that a value other than a direct call names, or that a
    // tail transfer leaves or enters, keeps its layout.
    std::unordered_set<std::uint32_t> excluded;
    for (const auto& function : managed.functions) {
        for (const auto& value : function.values) {
            if (!value.callee) continue;
            if (value.kind != mir::ValueKind::Call) {
                excluded.insert(value.callee->value);
            } else if (value.must_tail) {
                excluded.insert(value.callee->value);
                excluded.insert(function.source.value);
            }
        }
    }
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> callers;
    for (std::size_t index = 0; index < managed.functions.size(); ++index) {
        for (const auto& value : managed.functions[index].values) {
            if (value.kind != mir::ValueKind::Call || !value.callee) continue;
            auto& list = callers[value.callee->value];
            if (std::find(list.begin(), list.end(), index) == list.end()) list.push_back(index);
        }
    }
    bool changed = false;
    for (const auto& function : managed.functions) {
        auto& entity = module.function(function.source);
        if (excluded.contains(function.source.value) ||
            entity.abi_contract != hir::AbiContract::Dynamic ||
            entity.linkage == Linkage::Global || entity.naked || entity.variadic ||
            entity.used || entity.retain || entity.weak || entity.alias_target ||
            entity.weakref_target || !function.labels.empty() ||
            std::any_of(function.values.begin(), function.values.end(),
                        [](const mir::ManagedValue& value) {
                            return value.kind == mir::ValueKind::MachineInstruction ||
                                   value.kind == mir::ValueKind::PatchValue;
                        })) {
            continue;
        }
        const auto* abi = abi_model(entity.abi);
        const auto layout = abi ? classify_function(module, entity, subtarget, *abi)
                                : std::optional<SignatureLayout>{};
        if (!layout || layout->call.arguments.size() != entity.parameters.size()) continue;
        // The values that something reads.
        std::unordered_set<std::uint32_t> read;
        const auto mark = [&](mir::ValueId id) { read.insert(id.value); };
        for (const auto& value : function.values) {
            for (const auto operand : value.operands) mark(operand);
            for (const auto& incoming : value.incoming) mark(incoming.value);
            for (const auto& argument : value.call_arguments) {
                if (argument.value) mark(*argument.value);
            }
        }
        for (const auto& block : function.blocks) {
            if (block.terminator.value) mark(*block.terminator.value);
        }
        std::vector<bool> unread(entity.parameters.size());
        for (std::size_t index = 0; index < unread.size(); ++index) {
            const auto& assignment = layout->call.arguments[index];
            unread[index] =
                entity.parameters[index].mode == ParameterMode::In &&
                !is_aggregate(module, entity.parameters[index].type) &&
                !assignment.indirect && !assignment.pieces.empty() &&
                std::all_of(assignment.pieces.begin(), assignment.pieces.end(),
                            [](const ValuePiece& piece) {
                                return piece.location.kind == LocationKind::Register;
                            }) &&
                std::none_of(function.values.begin(), function.values.end(),
                             [&](const mir::ManagedValue& value) {
                                 return value.kind == mir::ValueKind::Parameter &&
                                        value.parameter_index == index &&
                                        (read.contains(value.id.value) || value.slot ||
                                         value.parameter_byte_offset ||
                                         value.parameter_address || value.parameter_memory);
                             });
        }
        if (std::any_of(unread.begin(), unread.end(), [](bool skipped) { return skipped; })) {
            entity.dynamic_unread = std::move(unread);
            changed = true;
        }

        // Returned cells, beside a result in registers.
        std::unordered_set<std::string> delivered;
        bool results_in_registers = true;
        for (const auto& result : layout->results) {
            for (const auto& piece : result.pieces) {
                if (result.indirect || piece.location.kind != LocationKind::Register) {
                    results_in_registers = false;
                } else {
                    delivered.insert(piece.location.reg);
                }
            }
        }
        if (!results_in_registers) continue;
        const auto& calling = callers[function.source.value];
        std::vector<std::string> outputs(entity.parameters.size());
        std::vector<bool> returned(entity.parameters.size());
        for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
            const auto& parameter = entity.parameters[index];
            const auto& type = module.type(parameter.type);
            const bool inout = parameter.mode == ParameterMode::InOut;
            const auto& assignment = layout->call.arguments[index];
            if (parameter.mode == ParameterMode::In || !is_general_scalar(module, parameter.type) ||
                (type_bits(module, parameter.type) != 32 &&
                 type_bits(module, parameter.type) != 64) ||
                type.is_volatile || type.is_atomic ||
                (inout && (assignment.pieces.size() != 1 ||
                           assignment.pieces.front().location.kind != LocationKind::Register)) ||
                !mir::copies_cell_only(function, static_cast<std::uint32_t>(index), inout,
                                       parameter.type) ||
                !std::all_of(calling.begin(), calling.end(), [&](std::size_t caller) {
                    return mir::copies_channels_only(managed.functions[caller],
                                                     function.source, index, inout,
                                                     parameter.type);
                })) {
                continue;
            }
            returned[index] = true;
            // A register that calls preserve would come back restored.
            const auto& arrival = assignment.pieces.front().location.reg;
            if (inout &&
                std::find(abi->call_clobbers.begin(), abi->call_clobbers.end(), arrival) !=
                    abi->call_clobbers.end() &&
                delivered.insert(arrival).second) {
                outputs[index] = arrival;
            }
        }
        for (std::size_t index = 0; index < outputs.size(); ++index) {
            if (!returned[index] || !outputs[index].empty()) continue;
            for (const auto* name : {"x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x9",
                                     "x10", "x11", "x12", "x13", "x14", "x15"}) {
                if (delivered.insert(name).second) {
                    outputs[index] = name;
                    break;
                }
            }
        }
        if (std::any_of(outputs.begin(), outputs.end(),
                        [](const std::string& name) { return !name.empty(); })) {
            entity.dynamic_outputs = std::move(outputs);
            changed = true;
        }
    }
    return changed;
}

class Backend final : public TargetBackend {
public:
    native::JumpTableCosts dispatch_costs(const Subtarget& subtarget,
                                         const CompilerOptions& options, unsigned) const override {
        return jump_table_costs(subtarget, options);
    }

    std::string_view architecture() const override { return "aarch64"; }

    native::MachineNames machine_names() const override {
        return aarch64::machine_names();
    }

    bool validate_hir(const hir::Module& hir_module, const Subtarget& subtarget,
                      const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (subtarget.object_format() != ObjectFormat::Elf) {
            diagnostics.command_error("AArch64 code generation supports ELF objects only");
        }
        if (options.code_model == CodeModel::Large && options.position_independent) {
            diagnostics.command_error("AArch64 -mcmodel=large is incompatible with -fpic/-fpie");
        }
        for (const auto& object : hir_module.objects) {
            if (object.is_thread_local && object.tls_model == "local-dynamic" &&
                (!object.definition || object.alias_target) && object.visibility == hir::SymbolVisibility::Default)
                diagnostics.error(object.location, "local-dynamic TLS needs a definition in this module or non-default visibility");
        }
        for (const auto& function : hir_module.functions) {
            if (function.ownership == hir::BodyOwnership::Discarded) continue;
            const bool defined = function.definition != nullptr;
            const auto hard_register = [](const auto& location) {
                return !location || *location == "auto" || physical_register(*location).has_value();
            };
            if (function.naked && ((function.result_location && !hard_register(function.result_location)) ||
                !std::ranges::all_of(function.parameters, [&](const auto& p) { return hard_register(p.physical_location); }))) {
                diagnostics.error(function.location, "a naked AArch64 interface requires direct register endpoints");
                continue;
            }
            if ((function.naked || hir::manual_interface(function)) &&
                (!abi_model(function.abi) ||
                 !classify_function(hir_module, function, subtarget, *abi_model(function.abi)))) {
                diagnostics.error(function.location,
                                  "invalid or overlapping AArch64 manual register endpoints");
            }
            if (!defined) continue;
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

    std::vector<std::optional<std::string>> abi_endpoint_registers(
        const hir::Module& module, const Subtarget& subtarget,
        const hir::Function& function) const override {
        std::vector<std::optional<std::string>> placed(function.parameters.size() + 1);
        auto signature = hir::call_signature(module, function.id, {});
        const auto* abi = abi_model(function.abi);
        if (!signature || !abi) return placed;
        // Redeclarations compare automatic placement with the definition's
        // explicit locations. Classify before the latter replace any pieces.
        for (auto& p : signature->parameters) p.physical_location.reset();
        signature->result_location.reset();
        const auto layout = classify_call(module, subtarget, *signature, *abi, {});
        if (!layout) return placed;
        const auto single = [&](const auto& assignment, hir::TypeId type) -> std::optional<std::string> {
            if (assignment.indirect || assignment.pieces.size() != 1 ||
                assignment.pieces.front().location.kind != LocationKind::Register) return {};
            const auto& name = assignment.pieces.front().location.reg;
            const auto* reg = find_register(subtarget.target(), name);
            if (!reg) return {};
            const auto bits = type_bits(module, type);
            const auto fp = is_floating(module, type);
            // The banks name x and v storage. Hard bindings need the
            // instruction view of the value (w, s or d, for example).
            for (const auto& view : subtarget.target().registers)
                if (view.storage == reg->storage && std::ranges::any_of(view.instruction_scalar_modes,
                    [&](const auto& mode) { return mode.bits == bits && mode.floating == fp; }))
                    return std::string(view.name);
            return name;
        };
        for (const auto& arg : layout.layout.call.arguments) {
            const auto i = arg.argument_index;
            if (i < function.parameters.size() && arg.shadows.empty() &&
                function.parameters[i].mode == ParameterMode::In)
                placed[i] = single(arg, function.parameters[i].type);
        }
        if (!layout.layout.results.empty()) placed.back() = single(layout.layout.results.front(), function.result_type);
        return placed;
    }

    mir::RawModule lower_raw(const hir::Module&, const Subtarget&, Diagnostics&) const override {
        return {};
    }

    std::optional<unsigned> call_transport(const hir::Module& module, const Subtarget& subtarget,
                                           const CompilerOptions&,
                                           const hir::Function& callee) const override {
        const auto* abi = abi_model(callee.abi);
        const auto layout = abi ? classify_function(module, callee, subtarget, *abi)
                                : std::optional<SignatureLayout>{};
        if (!layout) return std::nullopt;
        return transport_instructions(*abi, *layout);
    }

    mir::AssemblyBundle emit_raw_assembly(const mir::RawModule&, const mir::ManagedModule& managed,
                                          const hir::Module& module, const Subtarget&,
                                          const CompilerOptions& options, Diagnostics& diagnostics) const override {
        mir::AssemblyBundle bundle;
        std::unordered_set<std::uint32_t> sites;
        for (const auto& function : managed.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::PatchValue || !sites.insert(value.patch_id).second) continue;
                if (options.emit == EmitKind::LlvmTextDebug) {
                    diagnostics.error(value.location, "LLVM debug serialization cannot preserve an AArch64 patch cell");
                    continue;
                }
                if (!value.patch_sink) continue;
                bundle.object_definitions.insert(value.patch_sink->object.value);
                bundle.patch_relocations.push_back({*value.patch_sink, patch_cell_label(value.patch_id) + ".end",
                                                    type_bits(module, value.type) / 8});
            }
        }
        return bundle;
    }

    bool prepare_managed(mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                         const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (options.emit == EmitKind::LlvmTextDebug || options.emit == EmitKind::GimpleTextDebug ||
            options.emit == EmitKind::GimpleRtlTextDebug) return diagnostics.errors() == 0;
        // A dynamic function to which every call passes the same constant
        // reads the constant instead of the parameter, which the cleanup
        // folds into its body; its own calls may then pass constants in
        // turn, and its interface drops the parameter.
        for (unsigned round = 0; options.private_abi && options.ipa_ra && round < 4 &&
                                 native::propagate_call_constants(managed, module, options.call_interfaces.get());
             ++round) {
            CompilerOptions cleanup_options = options;
            cleanup_options.inline_functions = false;
            cleanup_options.inline_unit_limit = 0;
            cleanup_options.ipa_cp_clone = false;
            mir::optimize(managed, module, subtarget, cleanup_options, diagnostics);
            if (!mir::verify(managed, module, diagnostics)) return false;
        }
        bool changed = false;
        const auto classify = [&](const hir::Function& entity) {
            const auto* abi = abi_model(entity.abi);
            auto layout = abi ? classify_function(module, entity, subtarget, *abi)
                              : std::optional<SignatureLayout>{};
            if (!layout) return layout;
            // AAPCS64 callers can provide an indirect argument copy with
            // only 16-byte alignment. Materialize the parameter's own home
            // if its address escapes and its type requires more.
            for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
                auto& arg = layout->call.arguments[index];
                if (arg.indirect && hir::natural_alignment(module, entity.parameters[index].type,
                                                           subtarget.target()).value_or(1) > 16) {
                    for (auto& piece : arg.pieces) piece.callee_copies = true;
                }
            }
            return layout;
        };
        const auto bank = [](const ValuePiece& piece) {
            using Bank = mir::RecordPieceBank;
            const auto physical = physical_register(piece.location.reg);
            if (physical && vector_register(*physical)) return Bank::Floating;
            if (physical && *physical < stack_pointer) return Bank::Integer;
            return Bank::Unsupported;
        };
        const auto call_layout = [&](const mir::ManagedValue& call) {
            const auto signature = hir::call_signature(module, call.callee, call.call_signature);
            const auto* abi = signature ? abi_model(signature->abi) : nullptr;
            if (!abi) return std::optional<SignatureLayout>{};
            std::vector<hir::TypeId> actual;
            for (const auto& argument : call.call_arguments) actual.push_back(argument.type);
            auto layout = classify_call(module, subtarget, *signature, *abi, actual);
            if (layout && call.callee) apply_dynamic_plan(module, module.function(*call.callee), layout.layout);
            return layout ? std::optional{std::move(layout.layout)} : std::nullopt;
        };
        const auto call_results = [&](const mir::ManagedValue& call) {
            const auto layout = call_layout(call);
            return layout && layout->results.size() == 1
                ? mir::record_register_pieces(module, subtarget, layout->results.front(), bank)
                : std::vector<mir::RecordRegisterPiece>{};
        };
        const auto call_arguments = [&](const mir::ManagedValue& call, std::size_t index) {
            const auto layout = call_layout(call);
            return layout && index < layout->call.arguments.size()
                ? mir::record_register_pieces(module, subtarget, layout->call.arguments[index], bank)
                : std::vector<mir::RecordRegisterPiece>{};
        };
        for (auto& function : managed.functions) {
            if (options.tree_sra) {
                std::vector<mir::RecordRegisterPiece> returns;
                if (module.type(function.result_type).kind == hir::Type::Kind::Record) {
                    const auto layout = classify(module.function(function.source));
                    if (layout && layout->results.size() == 1)
                        returns = mir::record_register_pieces(module, subtarget, layout->results.front(), bank);
                }
                if (mir::scalarize_record_boundaries(function, module, subtarget, returns, call_results,
                                                     call_arguments)) {
                    mir::optimize_record_arguments(function, module, subtarget, options, diagnostics);
                    changed = true;
                }
            }
            changed = mir::lower_record_parameter_storage(function, module, subtarget, options,
                                                          classify, bank) || changed;
        }
        if (changed && !mir::verify(managed, module, diagnostics)) return false;
        (void)plan_dynamic_interfaces(managed, module, subtarget, options);
        return diagnostics.errors() == 0;
    }

    machine::Module lower_machine(const mir::ManagedModule& managed_module,
                                  const hir::Module& hir_module, const Subtarget& subtarget,
                                  const CompilerOptions& options,
                                  Diagnostics& diagnostics) const override {
        return lower_functions(managed_module, hir_module, subtarget, options, diagnostics);
    }

    std::optional<mir::ManagedAssembly> incremental_assembly(
        mir::ManagedModule& managed, hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo& debug, Diagnostics& diagnostics) const override {
        if (!native::cacheable_functions(*this, managed, hir_module, subtarget, options, diagnostics)) return {};
        native::FunctionCache cache(hir_module, subtarget, options);
        if (!cache.active()) return {};
        DiagnosticBuffer messages;
        Diagnostics local(diagnostics, messages);
        const auto count = managed.functions.size();
        CachedFunctions jobs{cache, debug, std::vector<std::optional<native::FunctionResult>>(count),
                             std::vector<unsigned char>(count)};
        try {
            lower_functions(managed, hir_module, subtarget, options, local, &jobs);
        } catch (const native::UnmodeledCacheRead&) {
            return {};
        }
        if (!messages.empty() || std::ranges::any_of(jobs.results, [](const auto& f) { return !f; })) return {};

        const bool summaries = options.ipa_ra && options.register_allocation;
        mir::ManagedAssembly result;
        for (auto& function : jobs.results) {
            if (options.call_interfaces)
                publish_interface(function->interface, summaries,
                    options.call_interfaces->functions[function->assembly.function.value]);
            result.functions.push_back(std::move(function->assembly));
        }
        cache.report(jobs.hits);
        return result;
    }

private:
    struct CachedFunctions {
        const native::FunctionCache& cache;
        native::DebugInfo& debug;
        std::vector<std::optional<native::FunctionResult>> results;
        std::vector<unsigned char> hits;
    };

    static void publish_interface(const native::AllocatedInterface& interface, bool summaries,
                                  native::CallInterface& entry) {
        entry.private_layout = interface.private_layout || !entry.constants.empty();
        entry.fallback = summaries ? "base-layout" : "disabled";
        entry.kept.insert(entry.kept.end(), interface.kept.begin(), interface.kept.end());
    }

    machine::Module lower_functions(const mir::ManagedModule& managed_module,
                                    const hir::Module& hir_module, const Subtarget& subtarget,
                                    const CompilerOptions& options, Diagnostics& diagnostics,
                                    CachedFunctions* cached = nullptr) const {
        machine::Module result;
        const native::MachinePrinter printer(options, machine_names(), hir_module, diagnostics);
        printer.check(selected_passes());
        std::vector<native::FunctionKey> keys;
        std::vector<SelectedFunction> selected;
        if (cached) {
            const auto count = managed_module.functions.size();
            keys.resize(count);
            std::vector<std::optional<SelectedFunction>> prepared(count);
            native::run_function_jobs(count, options.jobs, diagnostics, [&](std::size_t index, Diagnostics& local) {
                const auto& body = managed_module.functions[index];
                native::FunctionInputs inputs{body, hir_module, subtarget, options, nullptr, false,
                                              mir::sample_block_counts(managed_module, body, hir_module), {}};
                auto& key = keys[index];
                key = cached->cache.key(inputs);
                native::FunctionKey::ReadScope scope(key);
                prepared[index] = select_function(body, inputs.counts, hir_module, subtarget, options, local);
                if (scope.reads.outside) throw native::UnmodeledCacheRead{};
            });
            for (auto& body : prepared) {
                if (!body) return {};
                selected.push_back(std::move(*body));
            }
        } else {
            selected = select_module(managed_module, hir_module, subtarget, options, diagnostics);
        }
        // With -fipa-ra a function that only direct calls reach is lowered
        // before its callers, and their calls of it change only the
        // registers its allocated body writes, instead of all those that
        // its ABI leaves to callees. Its contract is unchanged, so other
        // callers keep the ABI's assumptions.
        const bool summaries = options.ipa_ra && options.register_allocation;
        native::DirectCalls calls(selected.size());
        for (std::size_t i = 0; i < selected.size(); ++i)
            calls.define(selected[i].function.source.value, i);
        if (summaries) {
            for (std::size_t i = 0; i < selected.size(); ++i) {
                machine::for_each_instruction(selected[i].function, [&](const auto& op) {
                    if (op.kind == machine::InstructionKind::Call && op.direct_callee)
                        calls.call(i, op.direct_callee->value);
                });
            }
        }
        const auto work = calls.callee_first();
        const auto jobs = options.print_machine_after.empty() ? options.jobs : 1;
        if (!cached && options.call_interfaces) {
            for (const auto& body : selected)
                options.call_interfaces->functions.try_emplace(body.function.source.value);
        }

        // The units each summarized function's calls change, sorted.
        std::vector<std::optional<native::PrivateCallSummary>> summary(selected.size());
        std::vector<std::optional<machine::Function>> lowered(selected.size());
        const auto lower_one = [&](std::size_t position, Diagnostics& local,
                                   native::AllocatedInterface& interface) {
            const native::MachinePrinter local_printer(options, machine_names(), hir_module, local);
            auto& function = selected[position];
            const auto& entity = hir_module.function(function.function.source);
            const auto* abi = abi_model(entity.abi);
            const auto callee_summary = [&](hir::FunctionId callee) -> const native::PrivateCallSummary* {
                if (!summaries) return nullptr;
                const auto found = calls.indices.find(callee.value);
                if (found == calls.indices.end() || !work.precedes(found->second, position)) return nullptr;
                const auto& fact = summary[found->second];
                return fact ? &*fact : nullptr;
            };
            if (summaries) {
                narrow_call_clobbers(function.function, [&](hir::FunctionId callee) {
                    const auto* fact = callee_summary(callee);
                    return fact ? &fact->clobbers : nullptr;
                });
            }
            auto file = allocation_register_file(subtarget, options, *abi);
            constrain_naked_registers(file, entity, function.result_registers);
            const auto own = function_preservation(file, subtarget, options, hir_module, entity);
            const auto result_width = optimize_selected(function.function, hir_module, subtarget, options,
                file, own, local_printer, [&](hir::FunctionId callee) {
                    const auto* fact = callee_summary(callee);
                    return fact ? fact->result_width : 64U;
                });
            native::AllocationPolicy policy;
            policy.enabled = options.register_allocation || entity.naked;
            policy.track_fixed_operands = entity.naked;
            policy.coalesce_colored_copies = options.register_allocation;
            policy.price_loop_phi_copies = options.register_allocation && options.cprop_registers &&
                                          options.optimize_for == OptimizationGoal::Speed && !entity.naked;
            policy.is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
            // Seed a packed loop's copy webs from its ABI registers. Without
            // reserving the web, a hot backedge can acquire its default color
            // before the parameter or return copy has a chance to choose it.
            std::unordered_map<std::uint32_t, std::vector<native::RankedEndpoint>> endpoints;
            const auto packed = [](const machine::Instruction& instruction) {
                const auto opcode = decode_opcode(instruction.opcode);
                return (opcode >= Opcode::VectorAdd && opcode <= Opcode::VectorFaddp) ||
                       opcode == Opcode::VectorSelect || opcode == Opcode::VectorExtremum;
            };
            auto& body = function.function;
            body.frame.elide_noreturn_saves = machine::can_elide_saves(options, entity);
            if (options.optimize_for == OptimizationGoal::Speed && !entity.naked &&
                std::ranges::any_of(body.blocks, [&](const machine::Block& block) {
                    return std::ranges::any_of(block.instructions, packed);
                })) {
                const auto depths = native::loop_depths(body);
                const auto packed_loops = std::ranges::count_if(body.blocks, [&](const machine::Block& block) {
                    return depths[block.id.value] != 0 && std::ranges::any_of(block.instructions, packed);
                });
                if (packed_loops != 0) {
                    const auto memory_blocks = std::ranges::count_if(body.blocks, [](const machine::Block& block) {
                        return std::ranges::any_of(block.instructions, [](const machine::Instruction& instruction) {
                            return instruction.may_load || instruction.may_store;
                        });
                    });
                    const bool direct_entry = packed_loops == 1 && memory_blocks == 1;
                    using K = machine::RegisterKind;
                    using Endpoint = native::RankedEndpoint;
                    std::vector<std::pair<std::uint32_t, Endpoint>> seeds;
                    std::vector<std::vector<std::uint32_t>> partners(body.virtual_registers.size());
                    const auto link = [&](machine::Register a, machine::Register b) {
                        if (a.kind != K::Virtual || b.kind != K::Virtual || a.mode != b.mode) return;
                        partners[a.id].push_back(b.id);
                        partners[b.id].push_back(a.id);
                    };
                    for (const auto& block : body.blocks) {
                        const bool returns = !block.instructions.empty() &&
                            block.instructions.back().kind == machine::InstructionKind::Return;
                        for (const auto& instruction : block.instructions) {
                            if (instruction.opcode == Opcode::Phi) {
                                for (std::size_t i = 1; i < instruction.operands.size(); i += 2) {
                                    link(instruction.defs.front(),
                                         std::get<machine::RegisterOperand>(instruction.operands[i]).value);
                                }
                                continue;
                            }
                            if (instruction.kind != machine::InstructionKind::Copy ||
                                instruction.defs.size() != 1 || instruction.uses.size() != 1) continue;
                            const auto to = instruction.defs.front();
                            const auto from = instruction.uses.front();
                            link(to, from);
                            if (direct_entry && block.id == body.entry && from.kind == K::Physical && to.kind == K::Virtual) {
                                seeds.emplace_back(to.id, Endpoint{static_cast<std::uint16_t>(from.id), 1});
                            }
                            if (returns && to.kind == K::Physical && from.kind == K::Virtual &&
                                vector_register(to.id) && from.mode.bits <= 64) {
                                seeds.emplace_back(from.id, Endpoint{static_cast<std::uint16_t>(to.id), 2});
                            }
                        }
                    }
                    for (const auto& [seed, endpoint] : seeds) {
                        std::vector<std::uint32_t> pending{seed};
                        while (!pending.empty()) {
                            const auto id = pending.back();
                            pending.pop_back();
                            auto& choices = endpoints[id];
                            if (std::ranges::any_of(choices, [&](const Endpoint& choice) {
                                    return choice.unit == endpoint.unit && choice.priority == endpoint.priority;
                                })) continue;
                            choices.push_back(endpoint);
                            pending.insert(pending.end(), partners[id].begin(), partners[id].end());
                        }
                    }
                }
            }
            // A parameter returned in its incoming register can satisfy both
            // copies with one color. Give that agreement priority over a
            // different argument competing for the result register.
            if (options.optimize_for == OptimizationGoal::Speed && !entity.naked && body.entry.value < body.blocks.size()) {
                using K = machine::RegisterKind;
                std::unordered_map<unsigned, unsigned> incoming;
                for (const auto& i : body.blocks[body.entry.value].instructions) {
                    if (i.kind != machine::InstructionKind::Copy || i.uses.size() != 1 || i.defs.size() != 1 ||
                        i.uses[0].kind != K::Physical || i.defs[0].kind != K::Virtual) break;
                    incoming.emplace(i.defs[0].id, i.uses[0].id);
                }
                for (const auto& block : body.blocks) {
                    if (block.instructions.empty() || block.instructions.back().kind != machine::InstructionKind::Return)
                        continue;
                    for (const auto& i : block.instructions) {
                        if (i.kind != machine::InstructionKind::Copy || i.uses.size() != 1 || i.defs.size() != 1 ||
                            i.uses[0].kind != K::Virtual || i.defs[0].kind != K::Physical) continue;
                        const auto arg = incoming.find(i.uses[0].id);
                        if (arg != incoming.end() && arg->second == i.defs[0].id)
                            endpoints[arg->first].push_back({static_cast<std::uint16_t>(arg->second), 3});
                    }
                }
            }
            if (options.optimize_for == OptimizationGoal::Speed && options.register_allocation &&
                options.cprop_registers && options.schedule_insns && !entity.naked) {
                prefer_call_recurrences(body, endpoints);
            }
            // Keep structure results together near the start of the
            // volatile palette. Leave its first register to short-lived
            // temporaries, which get first pick in the allocator.
            if (options.register_allocation && options.tree_slp_vectorize) {
                for (const auto& block : body.blocks) for (const auto& i : block.instructions) {
                    if (i.opcode != Opcode::VectorLoadColumns) continue;
                    std::array<std::uint16_t, 4> run;
                    unsigned length = 0;
                    bool first = true;
                    auto priority = static_cast<unsigned>(file.classes[1].order.size());
                    for (auto color : file.classes[1].order) {
                        if (!file.available(color) || own.preserved_bits[color.first]) {
                            length = 0;
                            continue;
                        }
                        if (first) {
                            first = false;
                            continue;
                        }
                        run[length++] = color.first;
                        if (length != i.defs.size()) continue;
                        for (unsigned k = 0; k < length; ++k)
                            endpoints[i.defs[k].id].push_back({run[k], priority});
                        --priority;
                        length = 0;
                    }
                }
            }
            if (!endpoints.empty())
                policy.ranked_endpoints = [&](std::uint32_t id) {
                    const auto found = endpoints.find(id);
                    return found != endpoints.end() ? found->second : std::vector<native::RankedEndpoint>{};
                };
            const bool size = options.optimize_for == OptimizationGoal::Size ||
                              options.optimize_for == OptimizationGoal::MinimumSize;
            bool frame_recipes = false;
            if (options.rematerialize) {
                const auto load = subtarget.instruction_cost(
                    find_instruction_cost(subtarget.target(), "ldr").value_or(Instruction::Ldr));
                const auto form = subtarget.instruction_cost(body.frame.dynamic_stack ? Instruction::Sub : Instruction::Add);
                frame_recipes = options.register_allocation && !entity.naked && form.available && load.available &&
                    (size || std::max(form.issue, form.latency) <= std::max(load.issue, load.latency));
                policy.is_rematerializable = [&](const machine::Instruction& instruction) {
                    if (instruction.opcode == Opcode::StackAddress) {
                        const auto& at = std::get<machine::StackSlotOperand>(instruction.operands.front());
                        return frame_recipes && !at.offset && body.stack_slots[at.slot.value].kind == machine::StackSlotKind::Local;
                    }
                    return instruction.opcode == Opcode::MovImmediate || instruction.opcode == Opcode::Adrp ||
                           instruction.opcode == Opcode::AdrpGot || instruction.opcode == Opcode::Adr ||
                           instruction.opcode == Opcode::FmovImmediate;
                };
                // Keep frequent reads eligible for a preserved register.
                // For size, move only a single formation without cloning it.
                if (frame_recipes) policy.rematerialize_across_calls = [size](
                    const machine::Instruction& recipe, const native::CallSplitCosts& costs) {
                    return recipe.opcode == Opcode::StackAddress &&
                           (size ? costs.uses == 1 : costs.use_weight <= costs.call_weight);
                };
            }
            policy.keep_region_reloads = options.optimize_for == OptimizationGoal::Speed;
            policy.prioritize_dispatch_base = options.register_allocation && !entity.naked &&
                                              options.optimize_for == OptimizationGoal::Speed;
            if (policy.prioritize_dispatch_base) {
                const auto load = subtarget.instruction_cost(
                    find_instruction_cost(subtarget.target(), "ldr").value_or(Instruction::Ldr));
                if (load.available) policy.dispatch_load_cost = load.latency / std::max(1U, load.issue);
                const auto store = subtarget.instruction_cost(
                    find_instruction_cost(subtarget.target(), "str").value_or(Instruction::Str));
                if (options.shrink_wrap && options.shrink_wrap_separate && load.available && store.available) {
                    // A caller may read a reload immediately. Restores in
                    // the epilogue only occupy issue slots. Discount the
                    // second transfer, allowing for imperfect pairing.
                    const unsigned save = store.issue + load.issue;
                    const unsigned split = store.issue + std::max(load.issue, reload_latency(subtarget, load.latency));
                    const bool link = options.omit_frame_pointer && !body.frame.dynamic_stack &&
                                      !body.frame.cfa_anchor_register;
                    policy.call_save_prices = [&, save, split, link](const native::DenseSet& saved, std::uint16_t unit) {
                        const auto bits = own.preserved_bits[unit];
                        const bool vector = vector_register(unit);
                        unsigned count = link && !vector && bits == 64;
                        saved.each([&](std::size_t other) {
                            if (own.preserved_bits[other] == bits &&
                                vector_register(static_cast<std::uint32_t>(other)) == vector)
                                ++count;
                        });
                        return native::CallSavePrices{count % 2 ? save : 4 * save, 4 * split,
                                                      options.peephole2 ? split : 4 * split,
                                                      link ? 4 * save : 0U};
                    };
                }
            }
            // Compare saves and restores at calls with reloads at reads.
            policy.call_split = [size](const native::CallSplitCosts& costs) {
                return size ? costs.uses + 1 >= 2 * costs.calls
                            : costs.use_weight + costs.hottest_use >= 2 * costs.call_weight;
            };
            policy.constraints = [&](const machine::Instruction& instruction) {
                return allocation_constraints(body, instruction);
            };
            policy.destructive = [](const machine::Instruction& instruction) -> std::vector<machine::OperandTie> {
                if (instruction.opcode == Opcode::VectorLoadThree) return {{1, 0}};
                return {};
            };
            policy.preferred_uses = [](const machine::Instruction& instruction) -> std::vector<std::size_t> {
                switch (decode_opcode(instruction.opcode)) {
                case Opcode::Bfi:
                case Opcode::VectorLd1Lane:
                case Opcode::VectorInsert:
                case Opcode::VectorInsertLane:
                case Opcode::VectorFmla:
                case Opcode::VectorFmls:
                case Opcode::VectorSmlal:
                case Opcode::VectorUmlal:
                case Opcode::VectorSmlsl:
                case Opcode::VectorUmlsl:
                case Opcode::VectorMla:
                case Opcode::VectorMls:
                case Opcode::VectorFmlaElement:
                case Opcode::VectorFmlsElement: return {0};
                // VectorSelect can overwrite any input. Preserve their own
                // copy affinities when assigning the destination.
                default: return {};
                }
            };
            policy.save_cost = [](const native::DenseSet& saved, std::uint16_t unit) {
                return (unit > 0 && saved.contains(unit - 1U)) || saved.contains(unit + 1U) ? 0U : 1U;
            };
            // Check the actual spills and saves before excluding IP0 or
            // withdrawing frame recipes. Each decision can change once.
            std::optional<SelectedFunction> original;
            if (frame_recipes || !file.reserved.contains(frame_scratch)) original = function;
            if (hir::fully_custom(hir_module, entity) &&
                std::ranges::none_of(entity.clobbers, [](std::string_view name) {
                    return physical_register(name) == flags;
                })) {
                machine::for_each_instruction(function.function, [&](const auto& instruction) {
                    const auto writes_flags = [](const auto& registers) {
                        return std::ranges::find(registers, flags_register()) != registers.end();
                    };
                    if (writes_flags(instruction.defs) || writes_flags(instruction.clobbers))
                        local.error(instruction.location, "AArch64 manual function must declare an NZCV clobber");
                });
                if (local.errors()) return;
            }
            const auto allocate = [&] {
                native::place_implicit_defs(function.function, policy.is_phi);
                return native::allocate_registers(function.function, file, own, policy, local).valid;
            };
            for (;;) {
                if (!allocate()) return;
                local_printer.print(native::MachinePoint::Allocation, function.function);
                bool needs_scratch = false;
                if (!finalize_frame(function, entity, *abi, own, options, local, needs_scratch)) return;
                // Price a local address as one instruction only while the
                // finished frame guarantees that for every local.
                const bool expensive = frame_recipes && (body.frame.local_size > 4095 ||
                    (body.frame.dynamic_stack && body.frame.program->body_alignment > 16));
                const bool reserve = needs_scratch && !file.reserved.contains(frame_scratch);
                if (!expensive && !reserve) break;
                if (expensive) frame_recipes = false;
                if (reserve) file.reserved.insert(frame_scratch);
                if (frame_recipes || !file.reserved.contains(frame_scratch)) function = *original;
                else function = std::move(*original);
            }
            if (options.combine_addresses && options.fold_frame_offsets)
                native::fold_frame_offsets(function.function, Opcode::StackAddress,
                    Opcode::AddImmediate, Opcode::SubImmediate, policy.is_phi,
                    [&](const machine::StackSlot& slot, std::int32_t, std::int32_t offset) {
                        const auto at = frame_address(function.function, slot);
                        return arithmetic_immediate(static_cast<std::uint64_t>(std::abs(at.offset + offset)));
                    });
            interface.private_layout = !entity.dynamic_unread.empty() || returns_cells(entity);
            if (summaries && summarized(entity, options.position_independent)) {
                auto& written = summary[position].emplace(native::PrivateCallSummary{
                    written_registers(function.function, file, own), 0, static_cast<std::uint16_t>(result_width)}).clobbers;
                // A returned cell's register changes even where no copy-out
                // assigns the cell.
                for (const auto& name : entity.dynamic_outputs) {
                    if (const auto unit = name.empty() ? std::nullopt : physical_register(name)) {
                        written.push_back({*unit});
                    }
                }
                std::ranges::sort(written, {}, &machine::PhysicalRegisterId::value);
                written.erase(std::unique(written.begin(), written.end()), written.end());
                if (cached || options.call_interfaces) {
                    const auto layout = classify_function(hir_module, entity, subtarget, *abi);
                    for (const auto& name : abi->call_clobbers) {
                        const auto unit = physical_register(name);
                        if (!unit || file.reserved.contains(*unit) || own.preserved_bits[*unit] ||
                            (vector_register(*unit) && !subtarget.supports_registry_feature("fp")) ||
                            std::ranges::binary_search(written, *unit, {}, &machine::PhysicalRegisterId::value) ||
                            (layout && layout_uses_register(*layout, name))) continue;
                        interface.kept.push_back(name);
                    }
                }
            }
            lowered[position] = std::move(function.function);
        };
        work.run(jobs, diagnostics, [&](std::size_t position, Diagnostics& local) {
            const auto id = selected[position].function.source;
            if (!cached) {
                native::AllocatedInterface interface;
                lower_one(position, local, interface);
                if (lowered[position] && options.call_interfaces)
                    publish_interface(interface, summaries, options.call_interfaces->functions.at(id.value));
                return;
            }

            auto& key = keys[position];
            std::map<std::uint32_t, std::optional<native::PrivateCallSummary>> callees;
            if (summaries) {
                // Use the same selected call edges and serial ranks that the
                // allocator uses when narrowing a call's clobbers.
                for (const auto& block : selected[position].function.blocks) {
                    for (const auto& instruction : block.instructions) {
                        if (instruction.kind != machine::InstructionKind::Call || !instruction.direct_callee) continue;
                        const auto callee = instruction.direct_callee->value;
                        if (!key.functions.contains(callee)) throw native::UnmodeledCacheRead{};
                        auto& fact = callees[callee];
                        const auto found = calls.indices.find(callee);
                        if (found != calls.indices.end() && work.precedes(found->second, position))
                            fact = summary[found->second];
                    }
                }
            }
            key.append(callees);
            auto& result = cached->results[position];
            result = cached->cache.evaluate(key, hir_module.function(id), local, cached->hits[position],
                [&](Diagnostics& fresh) -> std::optional<native::FunctionResult> {
                    native::AllocatedInterface interface;
                    lower_one(position, fresh, interface);
                    if (!lowered[position]) return {};
                    machine::Module module;
                    module.functions.push_back(std::move(*lowered[position]));
                    auto emitted = native::finish_machine_pipeline(std::move(module), *this, managed_module,
                        hir_module, subtarget, options, cached->debug, fresh);
                    if (emitted.functions.size() != 1) return {};
                    return native::FunctionResult{std::move(emitted.functions.front()), summary[position],
                                                  std::move(interface)};
                });
            if (result) summary[position] = result->summary;
        });
        if (cached) return {};
        for (auto& function : lowered) {
            if (function) result.functions.push_back(std::move(*function));
        }
        return result;
    }

    // Whether direct calls of a function defined here may keep what its
    // allocated body leaves unchanged: one that returns once and is not
    // weak or naked, and that no other definition may replace, since it is
    // static or the code is not position-independent.
    static bool summarized(const hir::Function& entity, bool position_independent) {
        const auto special = [](const FunctionDecl* declaration) {
            return declaration && (declaration->attribute("returns_twice") ||
                                   declaration->attribute("interrupt"));
        };
        return !entity.naked && !entity.weak && !special(entity.definition) &&
               std::none_of(entity.declarations.begin(), entity.declarations.end(), special) &&
               (entity.linkage != Linkage::Global || !position_independent);
    }

    // The units that a call of the allocated `function` may change: what
    // its body writes and what its own calls change, less the registers its
    // frame saves, and always the registers that a branch veneer (x16,
    // x17), the call itself (x30), and the flags take. A cycle of floating
    // PHI copies may go through any vector register the function's contract
    // lets it write, since the copies are lowered after this.
    static std::vector<machine::PhysicalRegisterId> written_registers(const machine::Function& function,
                                                        const native::RegisterFile& file,
                                                        const native::CallPreservation& own) {
        std::vector<bool> written(flags + 1U);
        const auto add = [&](std::uint32_t unit) {
            if (unit < written.size()) written[unit] = true;
        };
        for (const auto unit : {16U, 17U, 30U, flags}) add(unit);
        const auto paths = machine::return_paths(function);
        // A call that never returns still takes the veneer, link and flags registers.
        if (!paths.contains(function.entry)) return {{16U}, {17U}, {30U}, {flags}};
        const auto definitions = machine::virtual_writes(function, paths);
        for (std::size_t id = 0; id < function.virtual_register_assignments.size(); ++id) {
            const auto assignment = function.virtual_register_assignments[id];
            if (assignment && definitions[id]) add(assignment->value);
        }
        bool floating_phis = false;
        for (const auto& block : function.blocks) {
            if (!paths.contains(block.id)) continue;
            for (const auto& instruction : block.instructions) {
                for (const auto& reg : instruction.defs) {
                    if (reg.kind == machine::RegisterKind::Physical) add(reg.id);
                    else if (instruction.opcode == Opcode::Phi &&
                             reg.id < function.virtual_register_classes.size() &&
                             function.virtual_register_classes[reg.id] ==
                                 machine::VirtualRegisterClass::Floating) {
                        floating_phis = true;
                    }
                }
                for (const auto& reg : instruction.clobbers) {
                    if (reg.kind == machine::RegisterKind::Physical) add(reg.id);
                }
            }
        }
        if (floating_phis) {
            for (std::uint32_t unit = first_vector; unit < flags; ++unit) {
                if (unit < own.preserved_bits.size() && unit < file.units.size() &&
                    own.preserved_bits[unit] < file.units[unit].bits) {
                    add(unit);
                }
            }
        }
        for (const auto saved : function.callee_saved_registers) {
            if (saved.value < written.size()) written[saved.value] = false;
        }
        std::vector<machine::PhysicalRegisterId> result;
        for (std::uint32_t unit = 0; unit < written.size(); ++unit) {
            if (written[unit]) result.push_back({unit});
        }
        return result;
    }

    // A direct call of a summarized function changes only what the summary
    // names; the registers it keeps in part keep their views.
    static void narrow_call_clobbers(
        machine::Function& function,
        const std::function<const std::vector<machine::PhysicalRegisterId>*(hir::FunctionId)>& summary) {
        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                if (instruction.kind != machine::InstructionKind::Call ||
                    !instruction.direct_callee) {
                    continue;
                }
                const auto* written = summary(*instruction.direct_callee);
                if (!written) continue;
                std::erase_if(instruction.clobbers, [&](const machine::Register& reg) {
                    return reg.kind == machine::RegisterKind::Physical &&
                           !std::ranges::binary_search(*written, reg.id, {}, &machine::PhysicalRegisterId::value);
                });
            }
        }
    }

    // FP-only A64 can load and store Q registers. A general Q-to-Q move
    // requires SIMD. Route surviving copies (including PHI copies) through
    // the same aligned slot as integer representation transfers.
    static void lower_quad_copies(machine::Function& function) {
        const auto slot = std::ranges::find(function.stack_slots, "$quad.transfer", &machine::StackSlot::name);
        if (slot == function.stack_slots.end()) return;
        const machine::StackSlotOperand memory{slot->id, 0, {128}};
        for (auto& block : function.blocks) {
            std::vector<machine::Instruction> code;
            for (auto& inst : block.instructions) {
                if (inst.kind == machine::InstructionKind::Copy && inst.defs.size() == 1 &&
                    inst.uses.size() == 1 && inst.operands.empty() && inst.defs[0].mode.bits == 128) {
                    auto save = inst;
                    save.kind = machine::InstructionKind::Target;
                    save.opcode = Opcode::Store128;
                    save.operands = {machine::RegisterOperand{inst.uses[0]}, memory};
                    save.defs.clear();
                    save.may_store = true;
                    code.push_back(std::move(save));
                    inst.kind = machine::InstructionKind::Target;
                    inst.opcode = Opcode::Load128;
                    inst.operands = {memory};
                    inst.uses.clear();
                    inst.may_load = true;
                }
                code.push_back(std::move(inst));
            }
            block.instructions.swap(code);
        }
    }

    // A lane insertion and a multiply-add copy their vector into
    // the result before they read the other operands, which must
    // therefore live elsewhere.
    static native::InstructionConstraints allocation_constraints(const machine::Function& body,
                                                                const machine::Instruction& instruction) {
        native::InstructionConstraints result;
        // GPR copies of byte, halfword and word values use the
        // same W register. Source and result may both stay live.
        const auto word = [&](machine::Register r) {
            return r.kind == machine::RegisterKind::Virtual && r.mode.bits <= 32 &&
                body.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Integer;
        };
        if (instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
            instruction.uses.size() == 1 && !instruction.may_load && !instruction.may_store &&
            word(instruction.defs[0]) && word(instruction.uses[0])) result.same_bits = true;
        const auto opcode = decode_opcode(instruction.opcode);
        if (opcode == Opcode::Builtin && !instruction.ties.empty()) {
            const auto& tie = instruction.ties.front();
            for (std::size_t index = 0; index < instruction.uses.size(); ++index) {
                if (index != tie.use)
                    result.distinct.emplace_back(instruction.defs[tie.definition], instruction.uses[index]);
            }
        } else if (opcode == Opcode::VectorLoadColumns || opcode == Opcode::VectorLoadRows) {
            for (unsigned j = 1; j < instruction.defs.size(); ++j)
                for (unsigned k = 0; k < j; ++k)
                    result.distinct.emplace_back(instruction.defs[j], instruction.defs[k]);
        } else if (opcode == Opcode::VectorInsertLane || opcode == Opcode::Bfi) {
            result.distinct.emplace_back(instruction.defs.front(), instruction.uses[1]);
        } else if (opcode == Opcode::VectorFmla || opcode == Opcode::VectorFmls ||
                   opcode == Opcode::VectorMla || opcode == Opcode::VectorMls ||
                   opcode == Opcode::VectorSmlal || opcode == Opcode::VectorUmlal ||
                   opcode == Opcode::VectorSmlsl || opcode == Opcode::VectorUmlsl ||
                   opcode == Opcode::VectorFmlaElement || opcode == Opcode::VectorFmlsElement) {
            result.distinct.emplace_back(instruction.defs.front(), instruction.uses[1]);
            result.distinct.emplace_back(instruction.defs.front(), instruction.uses[2]);
        }
        return result;
    }

    // Blocks that end alike share one tail, and with it the instructions
    // that tear the frame down, where that saves more than a jump. A speed
    // goal shares only what rarely runs.
    static void share_tails(machine::Function& function, bool speed) {
        const auto framed = machine::framed_blocks(function);
        const auto teardown = function.frame.program ? function.frame.program->epilogue.size() : 0U;
        native::CrossjumpPolicy policy;
        policy.is_phi = [](const machine::Instruction& value) { return value.opcode == Opcode::Phi; };
        policy.eligible = [](const machine::Instruction& value) {
            return value.kind != machine::InstructionKind::Scratch && value.opcode != Opcode::Builtin;
        };
        // The return of a block outside a shrink-wrapped frame is one word.
        policy.shares = [&](machine::BlockId id) { return id.value >= framed.size() || framed[id.value]; };
        policy.instruction_cost = [&](const machine::Instruction& value) {
            if (value.kind == machine::InstructionKind::Return) return static_cast<unsigned>(1U + teardown);
            // A tail call takes the return's word; a jump may fall through.
            return value.kind == machine::InstructionKind::Branch || value.tail_transfer || value.must_tail ? 0U : 1U;
        };
        policy.condition_is_pure = [](const machine::Instruction&) { return true; };
        if (speed) {
            // An instruction less is worth a jump in one of 32 calls.
            policy.frequencies = native::estimated_block_frequencies(function, 65536);
            const auto entries = policy.frequencies[function.entry.value];
            policy.pays = [entries](unsigned cost, std::uint64_t runs) { return runs * 32 <= entries * cost; };
        }
        (void)native::crossjump_allocated_tails(function, policy);
    }

    bool finalize_machine(machine::Module& module, const hir::Module& hir_module,
                          const Subtarget& subtarget, const CompilerOptions& options,
                          Diagnostics& diagnostics) const override {
        const auto is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
        for (auto& function : module.functions) {
            auto file = allocation_register_file(subtarget, options, *abi_model(function.abi));
            const auto& entity = hir_module.function(function.source);
            if (entity.naked) {
                const auto layout = classify_function(hir_module, entity, subtarget, *abi_model(entity.abi));
                constrain_naked_registers(file, entity, result_registers(*layout));
            }
            const auto own = function_preservation(file, subtarget, options, hir_module, entity);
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
            if (options.ipa_ra && options.register_allocation && summarized(entity, options.position_independent)) {
                const auto written = written_registers(function, file, own);
                for (const auto& unit : file.units) {
                    const auto id = unit.id.value;
                    if (own.preserved_bits[id] < unit.bits &&
                        !std::ranges::binary_search(written, id, {}, &machine::PhysicalRegisterId::value))
                        file.reserved.insert(id);
                }
            }
            // When there is no free temporary, three EORs exchange a GPR pair.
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
                    }, diagnostics, machine_opcode(Opcode::Eor))) return false;
            if (!subtarget.has_feature("simd")) lower_quad_copies(function);
            (void)mark_frame_accesses(function, *abi_model(function.abi), options, diagnostics);
            optimize_allocated(function, options, subtarget);
            native::settle_resolved_locations(function);
            native::physicalize_registers(function);
            shrink_wrap_frame(function, hir_module.function(function.source),
                              hir_module, own, options);
            if (options.cprop_registers && options.register_allocation) elide_redundant_copies(function);
            if (options.crossjumping && options.register_allocation && !entity.naked)
                share_tails(function, options.optimize_for == OptimizationGoal::Speed);
            // -freorder-blocks-and-partition: B reaches the other part, so a
            // conditional branch goes there through one.
            if (options.reorder_blocks_and_partition &&
                subtarget.object_format() == ObjectFormat::Elf &&
                native::may_partition(function, hir_module.function(function.source))) {
                native::PartitionPolicy policy;
                policy.stays = [&](machine::BlockId block) {
                    return std::ranges::any_of(function.labels, [&](const auto& label) {
                        return label.block == block;
                    });
                };
                (void)native::partition_cold_blocks(function, policy);
            }
            select_final_words(function, options.debug_info.has_value(), diagnostics, options.code_model);
            if (diagnostics.errors()) return false;
            if (options.machine_combine) reuse_integer_flags(function);
            duplicate_dispatch(function, subtarget, options);
            if (options.schedule_insns2 && options.optimize_for == OptimizationGoal::Speed &&
                !entity.naked)
                schedule_words(function, subtarget, options);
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
                if (instruction.kind == machine::InstructionKind::Copy ||
                    (instruction.kind == machine::InstructionKind::Target &&
                     (opcode == Opcode::None || opcode == Opcode::Phi || opcode == Opcode::AtomicRmw ||
                      opcode == Opcode::MovImmediate || opcode == Opcode::StackAddress ||
                      opcode == Opcode::ReadStackPointer || opcode == Opcode::StackSave ||
                      opcode == Opcode::StackRestore || opcode == Opcode::StackAllocate ||
                      opcode == Opcode::VectorConstant || opcode == Opcode::ScalarPoolConstant ||
                      opcode == Opcode::VectorSelect))) {
                    diagnostics.error(instruction.location,
                                      "AArch64 Machine IR contains an unselected opcode '" +
                                          std::string(opcode_name(instruction.opcode)) + "'");
                    valid = false;
                }
                const bool frame = opcode >= Opcode::FrameAdd && opcode <= Opcode::FrameProbeEnd;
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
