// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/function_backend.hpp"
#include "target/assembly_format.hpp"
#include "middle/mir_slp.hpp"

#include "backend/native/call_interfaces.hpp"
#include "backend/native/function_jobs.hpp"
#include "backend/native/interfaces.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/preservation.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_verifier.hpp"
#include "backend/native/symbols.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/options.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::native {

using namespace interfaces;

namespace {

void publish_interface(const AllocatedInterface& interface, bool summaries, CallInterface& entry) {
    entry.private_layout = interface.private_layout || !entry.constants.empty();
    entry.fallback = summaries ? "base-layout" : "disabled";
    entry.kept.insert(entry.kept.end(), interface.kept.begin(), interface.kept.end());
}

// A direct call of a summarized function changes only what the summary
// names; the registers it keeps in part keep their views.
void narrow_call_clobbers(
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

} // namespace

// Each job prints its function, or takes it from the cache if there is one.
struct FunctionBackend::PrintedFunctions {
    const FunctionCache* cache;
    DebugInfo& debug;
    std::vector<std::optional<FunctionResult>> results;
    std::vector<unsigned char> hits;
};

bool summarized(const hir::Function& entity, bool position_independent) {
    const auto special = [](const FunctionDecl* declaration) {
        return declaration && (declaration->attribute("returns_twice") ||
                               declaration->attribute("interrupt"));
    };
    return !entity.naked && !entity.weak && !special(entity.definition) &&
           std::none_of(entity.declarations.begin(), entity.declarations.end(), special) &&
           (entity.linkage != Linkage::Global || !position_independent);
}

std::vector<machine::PhysicalRegisterId> written_registers(const machine::Function& function, const RegisterFile& file,
                                                           const CallPreservation& own, const TargetFacts& facts) {
    std::vector<bool> written(file.units.size());
    const auto add = [&](std::uint32_t unit) {
        if (unit < written.size() && unit != facts.zero_register) written[unit] = true;
    };
    for (const auto unit : facts.call_scratch) add(unit);
    // A distant slot may need a different temporary when the usual
    // scratch registers are fixed or carry interface values.
    if (file.home_address) add(*file.home_address);
    const auto paths = machine::return_paths(function);
    // A call that never returns still takes the scratch registers.
    const bool returns = paths.contains(function.entry);
    const auto definitions = machine::virtual_writes(function, paths);
    for (std::size_t id = 0; id < function.virtual_register_assignments.size(); ++id) {
        const auto assignment = function.virtual_register_assignments[id];
        if (returns && assignment && definitions[id])
            file.each_unit(file.view(assignment->value, function.virtual_registers[id].bits), add);
    }
    bool floating_phis = false;
    for (const auto& block : function.blocks) {
        if (!returns || !paths.contains(block.id)) continue;
        for (const auto& instruction : block.instructions) {
            for (const auto& reg : instruction.defs) {
                if (reg.kind == machine::RegisterKind::Physical) file.each_unit(file.view(reg.id, reg.mode.bits), add);
                else if (instruction.opcode == facts.phi &&
                         reg.id < function.virtual_register_classes.size() &&
                         function.virtual_register_classes[reg.id] ==
                             machine::VirtualRegisterClass::Floating) {
                    floating_phis = true;
                }
            }
            for (const auto& reg : instruction.clobbers) {
                if (reg.kind == machine::RegisterKind::Physical) file.each_unit(file.view(reg.id, reg.mode.bits), add);
            }
        }
    }
    if (floating_phis) {
        for (std::uint32_t unit = 0; unit < file.units.size(); ++unit) {
            if (facts.floating(unit) && own.preserved_bits[unit] < file.units[unit].bits) add(unit);
        }
    }
    if (returns) {
        // A branch with link replaces the caller's value before the
        // callee saves its own return address.
        for (const auto saved : function.callee_saved_registers)
            if (saved.value != facts.link_register) written[saved.value] = false;
    }
    std::vector<machine::PhysicalRegisterId> result;
    for (std::uint32_t unit = 0; unit < written.size(); ++unit) {
        if (written[unit]) result.push_back({unit});
    }
    return result;
}

// --- Interfaces ---

void FunctionBackend::validate_interfaces(const hir::Module& hir_module, const Subtarget& subtarget,
                                          Diagnostics& diagnostics) const {
    for (const auto& function : hir_module.functions) {
        if (function.ownership == hir::BodyOwnership::Discarded) continue;
        const auto direct = [&](const auto& location) {
            return !location || *location == "auto" || facts_.unit(*location).has_value();
        };
        if (function.naked && ((function.result_location && !direct(function.result_location)) ||
            !std::ranges::all_of(function.parameters, [&](const auto& p) { return direct(p.physical_location); }))) {
            diagnostics.error(function.location, "a naked " + std::string(facts_.name) + " interface requires direct register endpoints");
            continue;
        }
        if ((function.naked || hir::manual_interface(function)) &&
            (!abi_model(function.abi, subtarget.target()) ||
             !classify_function(hir_module, function, subtarget, *abi_model(function.abi, subtarget.target())))) {
            diagnostics.error(function.location,
                              "invalid or overlapping " + std::string(facts_.name) + " manual register endpoints");
        }
    }
}

std::vector<std::optional<std::string>> FunctionBackend::abi_endpoint_registers(
    const hir::Module& module, const Subtarget& subtarget, const hir::Function& function) const {
    std::vector<std::optional<std::string>> placed(function.parameters.size() + 1);
    auto signature = hir::call_signature(module, function.id, {});
    const auto* abi = abi_model(function.abi, subtarget.target());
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

std::optional<unsigned> FunctionBackend::call_transport(const hir::Module& module, const Subtarget& subtarget,
                                                        const CompilerOptions&, const hir::Function& callee) const {
    const auto* abi = abi_model(callee.abi, subtarget.target());
    const auto layout = abi ? classify_function(module, callee, subtarget, *abi)
                            : std::optional<SignatureLayout>{};
    if (!layout) return std::nullopt;
    return transport_instructions(*abi, *layout);
}

// Plans the interface of each function that only direct calls of the group
// reach, outside the code that may reach it otherwise: an `in` parameter
// that its body does not read, which travels whole in registers, takes no
// piece, so its callers pass nothing for it; and the cell of an `out` or
// `inout` parameter of 32 or 64 bits that the body only copies in and out,
// and whose channel every caller only copies in just before the call and out
// just after it, comes back in a register: an `inout` one in the register it
// arrives in where calls change that register, the others in the target's
// registers for them beside no result.
bool FunctionBackend::plan_dynamic_interfaces(const mir::ManagedModule& managed, hir::Module& module,
                                              const Subtarget& subtarget, const CompilerOptions& options) const {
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
        const auto* abi = abi_model(entity.abi, subtarget.target());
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
                 type_bits(module, parameter.type) != (facts_.word_bits ? facts_.word_bits : module.address_bits)) ||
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
            if (inout && !register_reserved(subtarget.target(), options, *abi, arrival) &&
                std::find(abi->call_clobbers.begin(), abi->call_clobbers.end(), arrival) !=
                    abi->call_clobbers.end() &&
                delivered.insert(arrival).second) {
                outputs[index] = arrival;
            }
        }
        for (std::size_t index = 0; index < outputs.size(); ++index) {
            if (!returned[index] || !outputs[index].empty()) continue;
            for (const auto name : facts_.cell_registers) {
                if (!register_reserved(subtarget.target(), options, *abi, name) &&
                    delivered.insert(std::string(name)).second) {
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

// The alignment of a record argument once the frame has put its register
// words directly below the entry SP. Only whole words followed by an
// unbroken stack image have that layout; zero for any other argument.
static unsigned split_stack_alignment(const TargetFacts& facts, const AbiEntry& abi, const ArgumentAssignment& arg) {
    if (!facts.completes_split_records || !abi.writable_stack_arguments || abi.return_address_bytes ||
        arg.indirect || arg.value.transport != ValueTransport::Direct ||
        arg.value.mode.kind != ScalarKind::Aggregate || !arg.shadows.empty()) return 0;
    unsigned prefix = 0, bytes = 0;
    for (const auto& piece : arg.pieces) {
        if (piece.indirect_value_bits || piece.value_bit_offset != bytes * 8 || piece.value_bits % 8) return 0;
        if (piece.location.kind == LocationKind::Register) {
            if (prefix != bytes || piece.value_bits != facts.word_bits || piece.carrier_bits != facts.word_bits)
                return 0;
            prefix += facts.word_bits / 8;
        } else if (piece.location.stack_offset != bytes - prefix) return 0;
        bytes += piece.value_bits / 8;
    }
    // Each return steps over the register words. A copy of a few words
    // costs less.
    if (!prefix || bytes - prefix <= 4 * facts.word_bits / 8 || bytes * 8 != arg.value.mode.bits) return 0;
    return std::min(abi.stack_alignment, prefix & (0U - prefix));
}

bool FunctionBackend::prepare_managed(mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                                      const CompilerOptions& options, Diagnostics& diagnostics) const {
    check_data_base_calls(managed, module, subtarget, options, diagnostics);
    if (diagnostics.errors()) return false;
    if (options.emit == EmitKind::LlvmTextDebug || options.emit == EmitKind::GimpleTextDebug ||
        options.emit == EmitKind::GimpleRtlTextDebug) return diagnostics.errors() == 0;
    if (!settle_private_calls(managed, module, subtarget, options, diagnostics)) return false;
    bool changed = false;
    const auto classify = [&](const hir::Function& entity) {
        const auto* abi = abi_model(entity.abi, subtarget.target());
        auto layout = abi ? classify_function(module, entity, subtarget, *abi)
                          : std::optional<SignatureLayout>{};
        if (!layout) return layout;
        // Callers can provide an indirect argument copy with only the
        // stack's alignment. Materialize the parameter's own home if its
        // address escapes and its type requires more.
        for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
            auto& arg = layout->call.arguments[index];
            if (!arg.stack_object_alignment)
                arg.stack_object_alignment = split_stack_alignment(facts_, *abi, arg);
            if (arg.indirect && hir::natural_alignment(module, entity.parameters[index].type,
                                                       subtarget.target()).value_or(1) > abi->stack_alignment) {
                for (auto& piece : arg.pieces) piece.callee_copies = true;
            }
        }
        return layout;
    };
    const auto bank = [&](const ValuePiece& piece) {
        using Bank = mir::RecordPieceBank;
        const auto physical = facts_.unit(piece.location.reg);
        if (physical && facts_.floating(*physical)) return Bank::Floating;
        if (physical && facts_.transports(*physical)) return Bank::Integer;
        return Bank::Unsupported;
    };
    const auto call_layout = [&](const mir::ManagedValue& call) {
        const auto signature = hir::call_signature(module, call.callee, call.call_signature);
        const auto* abi = signature ? abi_model(signature->abi, subtarget.target()) : nullptr;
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
        const auto& cpu = function.processor(subtarget);
        // Sharing can leave just loads and stores of the software format
        // in a caller. Split those too, retaining its type at calls.
        if (const auto quad = four_word_float(module, cpu); quad &&
            std::ranges::any_of(function.values, [&](const auto& v) { return v.type == *quad; }))
            changed |= mir::expand_wide_integers(function, module, cpu, diagnostics, options, false, true);
        const auto layout = classify(module.function(function.source));
        const auto* result = layout && layout->results.size() == 1 &&
            module.type(function.result_type).kind == hir::Type::Kind::Record ? &layout->results.front() : nullptr;
        std::vector<mir::RecordRegisterPiece> returns;
        if (options.tree_sra) {
            if (result) returns = mir::record_register_pieces(module, subtarget, *result, bank);
            if (mir::scalarize_record_boundaries(function, module, cpu, options, returns, call_results,
                                                 call_arguments, false)) {
                mir::optimize_record_arguments(function, module, cpu, options, diagnostics);
                changed = true;
            }
        }
        // Only one hidden pointer to the entire record can replace a local.
        // In particular, keep returned register calls intact for sibling selection.
        // Unoptimized code leaves the local where a debugger finds it to the end.
        const bool indirect = options.register_allocation && result && result->indirect && result->pieces.size() == 1 &&
            result->pieces.front().value_bit_offset == 0 &&
            result->pieces.front().indirect_value_bits == type_bits(module, function.result_type);
        changed |= mir::lower_record_boundaries(function, module, cpu.target(),
                                                 managed.record_effects.get(), {}, indirect);
        if (layout)
            changed |= mir::lower_record_parameters(function, module, cpu, options,
                                                     layout->call.arguments, bank, {});
        changed = mir::pack_records(function, module, cpu, options, returns) || changed;
        changed |= mir::prepare_record_arguments(function, module, cpu, options, call_layout);
    }
    if (changed && !mir::verify(managed, module, diagnostics)) return false;
    (void)plan_dynamic_interfaces(managed, module, subtarget, options);
    return diagnostics.errors() == 0;
}

mir::AssemblyBundle FunctionBackend::emit_raw_assembly(const mir::RawModule&, const mir::ManagedModule& managed,
                                                       const hir::Module& module, const Subtarget& cpu,
                                                       const CompilerOptions& options, Diagnostics& diagnostics) const {
    mir::AssemblyBundle bundle;
    std::unordered_set<std::uint32_t> sites;
    for (const auto& function : managed.functions) {
        for (const auto& value : function.values) {
            if (value.kind != mir::ValueKind::PatchValue || !sites.insert(value.rare->patch_id).second) continue;
            if (options.emit == EmitKind::LlvmTextDebug) {
                diagnostics.error(value.location, "LLVM debug serialization cannot preserve a patch cell");
                continue;
            }
            if (!value.rare->patch_sink) continue;
            bundle.object_definitions.insert(value.rare->patch_sink->object.value);
            bundle.patch_relocations.push_back({*value.rare->patch_sink, patch_cell_label(value.rare->patch_id, assembly_local_prefix(cpu.object_format())) + ".end",
                                                type_bits(module, value.type) / 8});
        }
    }
    return bundle;
}

// --- Lowering ---

std::optional<SelectedFunction> FunctionBackend::select_body(
    const mir::ManagedFunction& function, std::span<const sample::BlockCount> counts, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options, Diagnostics& diagnostics) const {
    auto body = select_function(function, module, function.processor(subtarget), options, diagnostics);
    if (!body) return {};
    body->function.target_override = function.target_override;
    const auto predictions = mir::predict_branches(function, module);
    for (auto& block : body->function.blocks) {
        if (block.id.value < counts.size()) block.count = counts[block.id.value];
        if (block.id.value < predictions.size()) block.prediction = predictions[block.id.value];
    }
    return body;
}

machine::Module FunctionBackend::lower_machine(const mir::ManagedModule& managed_module,
                                               const hir::Module& hir_module, const Subtarget& subtarget,
                                               const CompilerOptions& options, Diagnostics& diagnostics) const {
    return lower_functions(managed_module, hir_module, subtarget, options, diagnostics);
}

std::optional<mir::ManagedAssembly> FunctionBackend::incremental_assembly(
    mir::ManagedModule& managed, hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, DebugInfo& debug, Diagnostics& diagnostics) const {
    std::optional<FunctionCache> cache;
    if (cacheable_functions(*this, managed, hir_module, subtarget, options, diagnostics)) {
        cache.emplace(hir_module, subtarget, options);
        if (!cache->active()) return {};
    } else if (shares_code(options) || !prints_functions_alone(managed, subtarget, options)) {
        return {};
    }
    DiagnosticBuffer messages;
    Diagnostics local(diagnostics, messages);
    const auto count = managed.functions.size();
    PrintedFunctions jobs{cache ? &*cache : nullptr, debug, std::vector<std::optional<FunctionResult>>(count),
                          std::vector<unsigned char>(count)};
    try {
        lower_functions(managed, hir_module, subtarget, options, local, &jobs);
    } catch (const UnmodeledCacheRead&) {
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
    if (cache) cache->report(jobs.hits);
    return result;
}

machine::Module FunctionBackend::lower_functions(const mir::ManagedModule& managed_module,
                                                 const hir::Module& hir_module, const Subtarget& subtarget,
                                                 const CompilerOptions& options, Diagnostics& diagnostics,
                                                 PrintedFunctions* printed) const {
    machine::Module result;
    const MachinePrinter printer(options, machine_names(), hir_module, diagnostics);
    printer.check(selected_passes());
    // Without a cache a job selects its function itself, so that no more
    // machine functions than workers exist at a time.
    const auto* cached = printed && printed->cache ? printed : nullptr;
    const bool alone = printed && !cached;
    std::vector<FunctionKey> keys;
    std::vector<SelectedFunction> selected;
    if (alone) {
        selected.resize(managed_module.functions.size());
    } else if (cached) {
        const auto count = managed_module.functions.size();
        keys.resize(count);
        std::vector<std::optional<SelectedFunction>> prepared(count);
        run_function_jobs(count, options.jobs, diagnostics, [&](std::size_t index, Diagnostics& local) {
            const auto& body = managed_module.functions[index];
            FunctionInputs inputs{body, hir_module, subtarget, options, nullptr, false,
                                          mir::sample_block_counts(managed_module, body, hir_module), {}};
            auto& key = keys[index];
            key = cached->cache->key(inputs);
            FunctionKey::ReadScope scope(key);
            prepared[index] = select_body(body, inputs.counts, hir_module, subtarget, options, local);
            if (scope.reads.outside) throw UnmodeledCacheRead{};
        });
        for (auto& body : prepared) {
            if (!body) return {};
            selected.push_back(std::move(*body));
        }
    } else {
        std::vector<std::optional<SelectedFunction>> bodies(managed_module.functions.size());
        run_function_jobs(bodies.size(), options.jobs, diagnostics, [&](std::size_t index, Diagnostics& local) {
            const auto& body = managed_module.functions[index];
            const auto counts = mir::sample_block_counts(managed_module, body, hir_module);
            bodies[index] = select_body(body, counts, hir_module, subtarget, options, local);
        });
        for (auto& body : bodies)
            if (body) selected.push_back(std::move(*body));
    }
    // With -fipa-ra a function that only direct calls reach is lowered
    // before its callers, and their calls of it change only the
    // registers its allocated body writes, instead of all those that
    // its ABI leaves to callees. Its contract is unchanged, so other
    // callers keep the ABI's assumptions.
    const bool summaries = options.ipa_ra && options.register_allocation;
    DirectCalls calls(selected.size());
    for (std::size_t i = 0; i < selected.size(); ++i)
        calls.define(alone ? managed_module.functions[i].source.value : selected[i].function.source.value, i);
    if (summaries && alone) {
        for (std::size_t i = 0; i < selected.size(); ++i) {
            const auto& body = managed_module.functions[i];
            for (const auto& block : body.blocks) {
                for (const auto id : block.values) {
                    const auto& value = body.values[id.value];
                    if (value.kind == mir::ValueKind::Call && value.callee) calls.call(i, value.callee->value);
                }
            }
        }
    } else if (summaries) {
        for (std::size_t i = 0; i < selected.size(); ++i) {
            machine::for_each_instruction(selected[i].function, [&](const auto& op) {
                if (op.kind == machine::InstructionKind::Call && op.direct_callee)
                    calls.call(i, op.direct_callee->value);
            });
        }
    }
    const auto work = calls.callee_first();
    const auto jobs = options.print_machine_after.empty() ? options.jobs : 1;
    if (!printed && options.call_interfaces) {
        for (const auto& body : selected)
            options.call_interfaces->functions.try_emplace(body.function.source.value);
    }

    // The units each summarized function's calls change, sorted.
    std::vector<std::optional<PrivateCallSummary>> summary(selected.size());
    std::vector<std::optional<machine::Function>> lowered(selected.size());
    const auto lower_one = [&](std::size_t position, Diagnostics& local,
                               AllocatedInterface& interface) {
        const MachinePrinter local_printer(options, machine_names(), hir_module, local);
        auto& function = selected[position];
        const auto& entity = hir_module.function(function.function.source);
        const auto& cpu = entity.processor(subtarget);
        const auto* abi = abi_model(entity.abi, cpu.target());
        const auto callee_summary = [&](hir::FunctionId callee) -> const PrivateCallSummary* {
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
        auto file = register_file(cpu, options, *abi);
        constrain_naked_registers(file, entity, function.result_registers, facts_);
        const auto own = preserved_by_function(file, cpu, options, hir_module, entity, facts_);
        FunctionLowering lowering{function, hir_module, entity, *abi, cpu, options, local_printer, local, file, own,
            [&](hir::FunctionId callee) {
                const auto* fact = callee_summary(callee);
                return fact ? fact->result_width : facts_.word_bits ? facts_.word_bits : hir_module.address_bits;
            }};
        const auto result_width = lower_function(lowering);
        if (!result_width) return;
        interface.private_layout = !entity.dynamic_unread.empty() || returns_cells(entity);
        if (summaries && summarized(entity, options.position_independent)) {
            auto& written = summary[position].emplace(PrivateCallSummary{
                written_registers(function.function, file, own, facts_), 0, static_cast<std::uint16_t>(*result_width)}).clobbers;
            // A returned cell's register changes even where no copy-out
            // assigns the cell.
            for (const auto& name : entity.dynamic_outputs) {
                if (const auto unit = name.empty() ? std::nullopt : facts_.unit(name)) {
                    written.push_back({*unit});
                }
            }
            std::ranges::sort(written, {}, &machine::PhysicalRegisterId::value);
            written.erase(std::unique(written.begin(), written.end()), written.end());
            if (printed || options.call_interfaces) {
                const auto layout = classify_function(hir_module, entity, cpu, *abi);
                for (const auto& name : abi->call_clobbers) {
                    const auto unit = facts_.unit(name);
                    if (!unit || file.reserved.contains(*unit) || own.preserved_bits[*unit] ||
                        (facts_.floating(*unit) && !cpu.supports_registry_feature("fp")) ||
                        std::ranges::binary_search(written, *unit, {}, &machine::PhysicalRegisterId::value) ||
                        (layout && layout_uses_register(*layout, name))) continue;
                    interface.kept.push_back(name);
                }
            }
        }
        lowered[position] = std::move(function.function);
    };
    const auto print_one = [&](std::size_t position, Diagnostics& local) -> std::optional<FunctionResult> {
        AllocatedInterface interface;
        lower_one(position, local, interface);
        if (!lowered[position]) return {};
        machine::Module module;
        module.functions.push_back(std::move(*lowered[position]));
        lowered[position].reset();
        auto emitted = finish_machine_pipeline(std::move(module), *this, managed_module,
            hir_module, subtarget, options, printed->debug, local);
        if (emitted.functions.size() != 1) return {};
        return FunctionResult{std::move(emitted.functions.front()), summary[position], std::move(interface)};
    };
    work.run(jobs, diagnostics, [&](std::size_t position, Diagnostics& local) {
        if (alone) {
            const auto& body = managed_module.functions[position];
            const auto counts = mir::sample_block_counts(managed_module, body, hir_module);
            auto function = select_body(body, counts, hir_module, subtarget, options, local);
            if (!function) return;
            selected[position] = std::move(*function);
            printed->results[position] = print_one(position, local);
            selected[position] = {};
            return;
        }
        const auto id = selected[position].function.source;
        if (!cached) {
            AllocatedInterface interface;
            lower_one(position, local, interface);
            if (lowered[position] && options.call_interfaces)
                publish_interface(interface, summaries, options.call_interfaces->functions.at(id.value));
            return;
        }

        auto& key = keys[position];
        std::map<std::uint32_t, std::optional<PrivateCallSummary>> callees;
        if (summaries) {
            // Use the same selected call edges and serial ranks that the
            // allocator uses when narrowing a call's clobbers.
            for (const auto& block : selected[position].function.blocks) {
                for (const auto& instruction : block.instructions) {
                    if (instruction.kind != machine::InstructionKind::Call || !instruction.direct_callee) continue;
                    const auto callee = instruction.direct_callee->value;
                    if (!key.functions.contains(callee)) throw UnmodeledCacheRead{};
                    auto& fact = callees[callee];
                    const auto found = calls.indices.find(callee);
                    if (found != calls.indices.end() && work.precedes(found->second, position))
                        fact = summary[found->second];
                }
            }
        }
        key.append(callees);
        auto& cached_result = printed->results[position];
        cached_result = cached->cache->evaluate(key, hir_module.function(id), local, printed->hits[position],
            [&](Diagnostics& fresh) { return print_one(position, fresh); });
        if (cached_result) summary[position] = cached_result->summary;
    });
    if (printed) return {};
    for (auto& function : lowered) {
        if (function) result.functions.push_back(std::move(*function));
    }
    return result;
}

void FunctionBackend::reserve_exchange_slot(machine::Function& function, const RegisterFile& file,
                                              const CallPreservation& own) const {
    bool exchanges = false;
    machine::for_each_instruction(function, [&](const auto& i) {
        exchanges |= i.opcode == facts_.phi &&
            function.virtual_register_classes[i.defs[0].id] == machine::VirtualRegisterClass::Floating;
    });
    if (!exchanges || std::ranges::any_of(function.stack_slots, [](const auto& s) { return s.name == "$phi.cycle"; }))
        return;
    DenseSet used(file.units.size());
    for (std::size_t id = 0; id < function.virtual_register_assignments.size(); ++id) {
        if (const auto reg = function.virtual_register_assignments[id])
            file.insert_units(used, file.view(reg->value, function.virtual_registers[id].bits));
    }
    for (unsigned unit = 0; unit < file.units.size(); ++unit) {
        if (!facts_.floating(unit) || file.reserved.contains(unit) || own.preserved_bits[unit]) continue;
        if (used.contains(unit)) continue;
        // The scratch search protects every part of a live view, even
        // if that register currently holds only a narrower value.
        if (file.part_bits && std::ranges::any_of(file.classes, [&](const auto& cls) {
            return std::ranges::any_of(cls.order, [&](auto color) {
                return color.first < unit && unit < color.first + color.count && used.contains(color.first);
            });
        })) continue;
        return;
    }
    machine::StackSlot slot;
    slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
    slot.kind = machine::StackSlotKind::Spill;
    slot.name = "$phi.cycle";
    slot.size = slot.alignment = 8;
    function.stack_slots.push_back(std::move(slot));
}

bool FunctionBackend::finish_allocation(machine::Function& function, RegisterFile& file,
    const hir::Function& entity, const AbiEntry& abi, const hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, Diagnostics& diagnostics, unsigned frame_base,
    machine::TargetOpcodeId exchange_xor, const SelectConstraints& constraints) const {
    const auto is_phi = [&](const machine::Instruction& i) { return i.opcode == facts_.phi; };
    function.register_part_bits = file.part_bits;
    if (entity.naked) {
        const auto layout = interfaces::classify_function(hir_module, entity, subtarget, abi);
        std::vector<std::uint32_t> results;
        for (const auto& result : layout->results) for (const auto& piece : result.pieces)
            if (const auto unit = facts_.unit(piece.location.reg)) results.push_back(*unit);
        constrain_naked_registers(file, entity, results, facts_);
    }
    if (function.frame.has_frame_pointer) file.reserved.insert(frame_base);
    const auto own =
        preserved_by_function(file, subtarget, options, hir_module, entity, facts_);
    AllocationVerification verification;
    verification.constraints = [&](const machine::Instruction& instruction) {
        return constraints(instruction);
    };
    if (!verify_allocation(function, file, own, is_phi, diagnostics, verification)) return false;
    erase_implicit_defs(function);
    // -g: where the variables are, from the liveness of the values
    // before their phis become copies, in the registers they take.
    if (!function.debug_states.empty()) {
        VariableLocations::Target target;
        target.is_phi = is_phi;
        target.reg = [this, &function](machine::Register value) -> std::optional<unsigned> {
            if (value.kind == machine::RegisterKind::Physical) return facts_.dwarf_register(value.id);
            const auto storage = machine::storage_register(function, value.id);
            return storage ? std::optional{facts_.dwarf_register(storage->value)} : std::nullopt;
        };
        target.home = [](machine::Register) -> std::optional<DebugLocation> {
            return std::nullopt;
        };
        VariableLocations(function, std::move(target)).resolve(function);
    }
    // Callers may already keep live values in the registers this
    // function's private clobber summary promised to preserve.
    if (options.ipa_ra && options.register_allocation &&
        summarized(entity, options.position_independent)) {
        const auto written = written_registers(function, file, own, facts_);
        for (const auto& unit : file.units) {
            const auto id = unit.id.value;
            if (own.preserved_bits[id] < unit.bits &&
                !std::ranges::binary_search(written, id, {}, &machine::PhysicalRegisterId::value))
                file.reserved.insert(id);
        }
    }
    // Three XORs exchange words when there is no free temporary.
    if (!materialize_phi_copies(function, file, own, is_phi,
            [&](machine::Register a, machine::Register b, const machine::Instruction& near) {
                std::vector<machine::Instruction> code;
                if (facts_.floating(a.id) || facts_.floating(b.id)) return code;
                a.mode = b.mode = file.units[a.id].bits == 64 ? machine::i64 : machine::i32;
                for (int step = 0; step < 3; ++step) {
                    machine::Instruction instruction;
                    instruction.opcode = exchange_xor;
                    instruction.location = near.location;
                    instruction.defs = {step == 1 ? b : a};
                    instruction.uses = {a, b};
                    instruction.operands = {machine::RegisterOperand{a}, machine::RegisterOperand{b}};
                    code.push_back(std::move(instruction));
                }
                return code;
            }, diagnostics)) return false;
    return true;
}


void FunctionBackend::assign_copy_registers(machine::Function& f, const RegisterFile& file,
    const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options,
    machine::TargetOpcodeId transfer, unsigned first, unsigned end) const {
    const auto copies = [&](const auto& b) {
        return std::ranges::find(b.instructions, transfer, &machine::Instruction::opcode) != b.instructions.end();
    };
    if (std::ranges::none_of(f.blocks, copies)) return;
    // finish_allocation has already reserved registers promised to
    // private callers. Do not introduce new saves or use part-time saves.
    const auto own = preserved_by_function(file, cpu, options, module, module.function(f.source), facts_);
    auto forbidden = file.reserved;
    const bool whole = !f.frame.regional() && f.frame.components.empty() &&
        (!f.frame.prologue_block || f.frame.prologue_block == f.entry);
    for (auto r = first; r < end; ++r) {
        if (own.preserved_bits[r] && (!whole ||
            std::ranges::find(f.callee_saved_registers, r, &machine::PhysicalRegisterId::value) ==
                f.callee_saved_registers.end())) forbidden.insert(r);
    }
    const auto live = unit_liveness(f, file.units.size(), [](const auto&) { return false; });
    for (auto& block : f.blocks) {
        if (!copies(block)) continue;
        auto out = live.blocks[live.index(block.id)].out;
        for (auto n = block.instructions.size(); n; --n) {
            auto& i = block.instructions[n - 1];
            if (i.opcode == transfer) {
                // A dead cursor can advance in place. Never change a
                // fixed input or advance the same cursor twice.
                unsigned update = 0;
                for (auto k : {0U, 1U}) {
                    const auto id = i.uses[k].id;
                    if (id >= first && id < end && !forbidden.contains(id) &&
                        !out.contains(id) && id != i.uses[1 - k].id) update |= 1U << k;
                }
                i.operands.push_back(immediate_operand(update));
                for (auto r = first; r < end; ++r) {
                    if (forbidden.contains(r) || out.contains(r) || r == i.uses[0].id ||
                        r == i.uses[1].id || r == i.defs.front().id) continue;
                    i.defs.push_back(hard_register(r, 32));
                }
                std::ranges::sort(i.defs, {}, &machine::Register::id);
                // These scratch registers and advancing cursors were not
                // writes when we settled locations. A dead register can
                // still describe a variable beyond this copy.
                if (!f.debug_states.empty()) {
                    for (const auto reg : i.defs)
                        end_register_locations(f, block.id, n, reg.id, &live);
                    for (auto k : {0U, 1U})
                        if (update & (1U << k))
                            end_register_locations(f, block.id, n, i.uses[k].id, &live);
                }
            }
            for (auto r : i.defs) out.erase(r.id);
            for (auto r : i.uses) out.insert(r.id);
        }
    }
}

} // namespace cross::native
