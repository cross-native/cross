// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "backend/native/call_interfaces.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/function_jobs.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "backend/native/private_registers.hpp"
#include "backend/native/register_file.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/backend.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"
#include "target/mips/scratch_registers.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

void publish_interface(const native::AllocatedInterface& allocated, native::CallInterface& entry) {
    entry.fallback = "base-layout";
    entry.private_layout = allocated.private_layout || !entry.constants.empty();
    entry.kept.insert(entry.kept.end(), allocated.kept.begin(), allocated.kept.end());
}

} // namespace detail

using namespace detail;

std::optional<unsigned> call_transport(const hir::Module& module, const hir::Function& callee,
                                       const Subtarget& subtarget,
                                       const CompilerOptions& options) {
    const auto* abi = managed_abi_model(module, callee, subtarget, options);
    const auto layout = abi ? classify_managed_interface(module, callee, subtarget, *abi)
                            : std::nullopt;
    if (!layout) return std::nullopt;
    auto cost = transport_instructions(*abi, *layout);
    if (options.optimize_for == OptimizationGoal::Speed &&
        pic_model(subtarget, options) == PicModel::Pic) {
        // select_calls loads a global target from the GOT. A local
        // target also needs the low part added to its page address.
        const machine::SymbolOperand symbol{callee.link_symbol, 0, true, std::nullopt, callee.id};
        cost += local_symbol(module, symbol) ? 2U : 1U;
        // Estimate one reload when the ABI leaves the caller to
        // restore the GOT base. The last call may not need it.
        if (abi_clobbers(*abi, "gp", true)) ++cost;
    }
    return cost;
}

std::optional<std::vector<std::string_view>> interface_registers(
    const mir::ManagedFunction& function, const hir::Module& module,
                                const Subtarget& subtarget, const CompilerOptions& options) {
    auto mask = own_scratch_mask(module, module.function(function.source), subtarget, options);
    for (const auto& block : function.blocks) for (const auto id : block.values) {
        const auto& value = function.values[id.value];
        if (value.kind != mir::ValueKind::Call) continue;
        const auto call = interface_call(value);
        mask |= call_scratch_mask(module, subtarget, options, call);
    }
    std::vector<std::string_view> result;
    for (unsigned i = 0; i < scratch_register_names.size(); ++i) if ((mask & (1U << i)) != 0) {
        result.push_back(scratch_register_names[i]);
    }
    return result;
}

static mir::RecordPieceBank record_piece_bank(const ValuePiece& piece, const Subtarget& subtarget);

bool lower_record_parameter_storage(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options) {
    const bool changed = mir::lower_record_parameter_storage(function, module, subtarget, options,
        [&](const hir::Function& entity) {
            const auto* abi = managed_abi_model(module, entity, subtarget, options);
            return abi ? classify_managed_interface(module, entity, subtarget, *abi)
                       : std::nullopt;
        }, [&](const ValuePiece& piece) { return record_piece_bank(piece, subtarget); });
    return mir::prepare_record_arguments(function, module, subtarget, options,
        [&](const mir::ManagedValue& call) -> std::optional<SignatureLayout> {
            machine::Instruction site;
            site.direct_callee = call.callee;
            site.call_signature = call.call_signature;
            for (const auto& argument : call.call_arguments)
                site.call_argument_types.push_back(argument.type);
            auto layout = classify_call_site(module, subtarget, options, site);
            if (!layout) return std::nullopt;
            return std::move(layout->second);
        }) || changed;
}

static mir::RecordPieceBank record_piece_bank(const ValuePiece& piece, const Subtarget& subtarget) {
    using Bank = mir::RecordPieceBank;
    if (gpr_id(piece.location.reg)) return Bank::Integer;
    if (fpr_id(piece.location.reg) && subtarget.has_feature(Feature::HardFloat) &&
        (piece.carrier_bits <= 32 || !subtarget.has_feature(Feature::SingleFloat)))
        return Bank::Floating;
    return Bank::Unsupported;
}

bool lower_register_record_values(mir::ManagedFunction& function, hir::Module& module,
                                  const Subtarget& subtarget, const CompilerOptions& options,
                                  Diagnostics& diagnostics) {
    if (!options.tree_sra) return false;
    const auto bank = [&](const ValuePiece& piece) { return record_piece_bank(piece, subtarget); };
    std::vector<mir::RecordRegisterPiece> returns;
    if (module.type(function.result_type).kind == hir::Type::Kind::Record) {
        const auto& entity = module.function(function.source);
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        const auto layout = abi ? classify_managed_interface(module, entity, subtarget, *abi) : std::nullopt;
        if (layout && layout->results.size() == 1)
            returns = mir::record_register_pieces(module, subtarget, layout->results.front(), bank);
    }
    const auto classify = [&](const mir::ManagedValue& call) {
        machine::Instruction site;
        site.direct_callee = call.callee;
        site.call_signature = call.call_signature;
        for (const auto& argument : call.call_arguments)
            site.call_argument_types.push_back(argument.type);
        return classify_call_site(module, subtarget, options, site);
    };
    const auto results = [&](const mir::ManagedValue& call) {
        const auto layout = classify(call);
        return layout && layout->second.results.size() == 1
            ? mir::record_register_pieces(module, subtarget, layout->second.results.front(), bank)
            : std::vector<mir::RecordRegisterPiece>{};
    };
    const auto arguments = [&](const mir::ManagedValue& call, std::size_t index) {
        const auto layout = classify(call);
        if (!layout || index >= layout->second.call.arguments.size())
            return std::vector<mir::RecordRegisterPiece>{};
        const auto& arg = layout->second.call.arguments[index];
        // Word extension follows the existing scalar argument placement.
        if (std::ranges::any_of(arg.pieces, [](const ValuePiece& piece) {
            return (piece.promotion != AbiExtensionKind::None || piece.extension != AbiExtensionKind::None) &&
                !std::has_single_bit(piece.carrier_bits);
        })) return std::vector<mir::RecordRegisterPiece>{};
        return mir::record_register_pieces(module, subtarget, arg, bank);
    };
    if (!mir::scalarize_record_boundaries(function, module, subtarget, options, returns, results, arguments, true)) return false;
    mir::optimize_record_arguments(function, module, subtarget, options, diagnostics);
    return true;
}

bool lower_register_record_arguments(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options,
                                     Diagnostics& diagnostics) {
    if (!options.tree_sra) return false;
    const auto pieces = [&](const mir::ManagedValue& call, std::size_t index) {
        machine::Instruction site;
        site.direct_callee = call.callee;
        site.call_signature = call.call_signature;
        for (const auto& argument : call.call_arguments)
            site.call_argument_types.push_back(argument.type);
        const auto classified = classify_call_site(module, subtarget, options, site);
        if (!classified || index >= classified->second.call.arguments.size())
            return std::vector<ValuePiece>{};
        const auto& assignment = classified->second.call.arguments[index];
        const auto bits = type_bits(module, call.call_arguments[index].type);
        if (assignment.indirect || !assignment.shadows.empty() ||
            std::none_of(assignment.pieces.begin(), assignment.pieces.end(),
                [](const ValuePiece& piece) { return piece.location.kind == LocationKind::Register; }) ||
            std::any_of(assignment.pieces.begin(), assignment.pieces.end(),
                [&](const ValuePiece& piece) {
                    return (piece.location.kind == LocationKind::Register && !gpr_id(piece.location.reg)) ||
                        piece.indirect_value_bits != 0 ||
                        piece.carrier_bits > subtarget.integer_register_bits() ||
                        piece.carrier_bits == 0 || piece.carrier_bits % 8 != 0 ||
                        (!std::has_single_bit(piece.carrier_bits) &&
                         (piece.extension == AbiExtensionKind::Sign ||
                          piece.location.kind == LocationKind::Stack)) ||
                        piece.value_bits == 0 || piece.value_bits > piece.carrier_bits ||
                        piece.value_bits % 8 != 0 || piece.value_bit_offset % 8 != 0 ||
                        piece.value_bit_offset + piece.value_bits > bits;
                })) return std::vector<ValuePiece>{};
        return assignment.pieces;
    };
    if (!mir::split_record_arguments(function, module, subtarget, pieces)) return false;
    mir::optimize_record_arguments(function, module, subtarget, options, diagnostics);
    return true;
}

namespace {

// The planner also sees the shared return that native return duplication
// may expose. Only consider the call immediately before that edge.
bool forwards_call_result(const mir::ManagedFunction& function,
                          const mir::ManagedBlock& block, mir::ValueId call,
                          bool is_void) {
    if (block.values.empty() || block.values.back() != call) return false;
    const auto& end = block.terminator;
    const auto forwards = [&](const mir::ManagedTerminator& term) {
        return term.kind == mir::TerminatorKind::Return &&
               (is_void ? !term.value : term.value == call);
    };
    if (forwards(end)) return true;
    if (end.kind != mir::TerminatorKind::Branch || end.successors.size() != 1) return false;
    const auto target = std::find_if(function.blocks.begin(), function.blocks.end(),
        [&](const mir::ManagedBlock& other) { return other.id == end.successors.front(); });
    if (target == function.blocks.end() ||
        target->terminator.kind != mir::TerminatorKind::Return) return false;
    if (target->values.empty()) return forwards(target->terminator);
    if (is_void || target->values.size() != 1 ||
        target->terminator.value != target->values.front()) return false;
    const auto& phi = function.values[target->values.front().value];
    return phi.kind == mir::ValueKind::Phi &&
           std::any_of(phi.incoming.begin(), phi.incoming.end(), [&](const auto& input) {
               return input.predecessor == block.id && input.value == call;
           });
}

// When the registered interface uses the same GPRs for plain words,
// keep its sign extension. A wider private carrier with unspecified
// high bits costs a shift by zero at each receiving end.
bool word_interface(const SignatureLayout& normal, const SignatureLayout& candidate) {
    if (normal.call.arguments.empty() && normal.results.empty()) return false;
    const auto word = [](const auto& a, const auto& b) {
        if (a.indirect || b.indirect || a.pieces.size() != 1 || b.pieces.size() != 1) return false;
        const auto& x = a.pieces.front();
        const auto& y = b.pieces.front();
        return x.location.kind == LocationKind::Register && y.location.kind == LocationKind::Register &&
               gpr_id(x.location.reg) && x.location.reg == y.location.reg &&
               x.value_bits == 32 && x.carrier_bits == 32 && x.extension == AbiExtensionKind::Sign &&
               y.value_bits == 32 && y.carrier_bits == 64 && y.extension == AbiExtensionKind::None;
    };
    return std::ranges::equal(normal.call.arguments, candidate.call.arguments, word) &&
           std::ranges::equal(normal.results, candidate.results, word);
}

// A call back to a function still being allocated has no summary.
// Narrow its clobber contract at the definition so callers need not
// save a whole floating bank across a recursive component.
std::vector<bool> pic_back_edges(const mir::ManagedModule& managed) {
    const auto count = managed.functions.size();
    native::DirectCalls graph(count);
    for (std::size_t i = 0; i < count; ++i) graph.define(managed.functions[i].source.value, i);
    for (std::size_t i = 0; i < count; ++i)
        for (const auto& call : managed.functions[i].values)
            if (call.kind == mir::ValueKind::Call && call.callee) graph.call(i, call.callee->value);
    const auto order = graph.callee_first();
    std::vector<bool> back_edge(count);
    for (std::size_t i = 0; i < count; ++i) {
        for (const auto& call : managed.functions[i].values) {
            if (call.kind != mir::ValueKind::Call || !call.callee) continue;
            const auto j = graph.indices.find(call.callee->value);
            if (j != graph.indices.end() && !order.precedes(j->second, i)) back_edge[j->second] = true;
        }
    }
    return back_edge;
}

bool single_call_before_void_return(const mir::ManagedFunction& body, const hir::Module& module) {
    bool found = false;
    for (const auto& block : body.blocks) {
        for (auto id : block.values) {
            const auto& value = body.values[id.value];
            if (value.kind != mir::ValueKind::Call) continue;
            if (found || value.must_tail || !forwards_call_result(body, block, id, true)) return false;
            if (value.callee && module.function(*value.callee).abi_contract != hir::AbiContract::Registered)
                return false;
            const auto signature = hir::call_signature(module, value.callee, value.call_signature);
            if (!signature || signature->abi != module.function(body.source).abi) return false;
            found = true;
        }
    }
    return found;
}

void choose_pic_interfaces(const mir::ManagedModule& managed, hir::Module& module,
                           const Subtarget& cpu, const CompilerOptions& options) {
    if (!options.private_abi || !options.ipa_ra || !options.register_allocation ||
        module.address_bits != 32) return;
    const auto pic = pic_model(cpu, options);
    const auto bits = cpu.integer_register_bits();
    const bool speed = options.optimize_for == OptimizationGoal::Speed &&
                       pic != PicModel::None && bits == 64;
    const bool size = pic == PicModel::Pic &&
        (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
    if (!speed && !size) return;

    const auto back_edge = size ? pic_back_edges(managed) : std::vector<bool>{};
    const auto aliases = mir::alias_targets(module);
    for (std::size_t i = 0; i < managed.functions.size(); ++i) {
        const auto& body = managed.functions[i];
        const bool recursive = size && back_edge[i];
        if (!recursive && !cpu.has_feature(Feature::Mips3)) continue;
        auto& e = module.function(body.source);
        if (!mir::private_direct_entry(e, aliases) || e.target_override || e.naked || hir::manual_interface(e))
            continue;
        if (speed) {
            // PIC keeps the private register order. Its callers still pass
            // canonical words, just as under a planned register assignment.
            for (std::size_t p = 0; p < e.parameters.size(); ++p) {
                const auto& param = e.parameters[p];
                if (param.mode != ParameterMode::In || type_bits(module, param.type) != 32 ||
                    is_floating(module, param.type) || is_aggregate(module, param.type) ||
                    is_vector(module, param.type)) continue;
                if (e.dynamic_promoted.empty()) e.dynamic_promoted.resize(e.parameters.size());
                e.dynamic_promoted[p] = true;
            }
        }
        // With abicalls the planner cannot pass a partial preservation
        // contract through a wrapper. A registered call on the way to a
        // void return can use its narrower preservation width, even if the
        // wrapper discards a result. Keep the same argument registers.
        // Changing result carriers can create new live ranges in callers.
        if (speed && !single_call_before_void_return(body, module)) continue;
        const auto* abi = abi_model(e.abi);
        const auto* candidate = managed_abi_model(module, e, cpu, options);
        if (!abi || !candidate || abi == candidate) continue;
        if (speed && preserved_integer_bits(*abi, bits) >= preserved_integer_bits(*candidate, bits))
            continue;
        const auto normal = base_interface(module, e, cpu, *abi);
        if (!normal) continue;
        const bool saves_bank = recursive && std::ranges::any_of(candidate->call_clobbers, [&](const auto& name) {
            return fpr_id(name) && abi_clobbers(*candidate, name, true) && !abi_clobbers(*abi, name, true);
        });
        const auto wide = base_interface(module, e, cpu, *candidate);
        if (saves_bank || (wide && word_interface(*normal, *wide))) e.dynamic_registered_abi = true;
    }
}

} // namespace

void adopt_tail_contracts(const mir::ManagedModule& managed, hir::Module& module,
                          const Subtarget& subtarget, const CompilerOptions& options) {
    choose_pic_interfaces(managed, module, subtarget, options);
    const unsigned register_bits = subtarget.has_feature(Feature::Mips3) ? 64U : 32U;
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& function : managed.functions) {
            auto& entity = module.function(function.source);
            const auto* own = managed_abi_model(module, entity, subtarget, options);
            if (!own) continue;
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::Call || !value.must_tail || !value.callee) continue;
                auto& callee = module.function(*value.callee);
                const auto* theirs = managed_abi_model(module, callee, subtarget, options);
                const bool fixed = own == abi_model(entity.abi);
                if (callee.naked || !theirs) continue;
                const bool fixed_callee = theirs == abi_model(callee.abi);
                if (fixed && fixed_callee) continue;
                const auto mine = classify_managed_interface(module, entity, subtarget, *own);
                const auto other = classify_managed_interface(module, callee, subtarget, *theirs);
                if (!mine || !other) continue;
                // A private bank can extend into saved registers. Placing
                // arguments there changes the caller's incoming values even
                // if the callee itself never writes those registers.
                const auto saved = [&](const ValuePiece& piece) {
                    return piece.location.kind == LocationKind::Register &&
                           !abi_clobbers(*own, piece.location.reg, false);
                };
                if (!fixed_callee && !callee.noreturn() &&
                    std::ranges::any_of(other->call.arguments, [&](const auto& argument) {
                        return std::ranges::any_of(argument.pieces, saved) ||
                               std::ranges::any_of(argument.shadows, saved);
                    })) {
                    callee.dynamic_registered_abi = true;
                    changed = true;
                    break;
                }
                if (!fixed && !fixed_callee) continue;
                const auto preserves = [&] {
                    return callee.noreturn() ||
                        (preserved_integer_bits(*theirs, register_bits) >= preserved_integer_bits(*own, register_bits) &&
                         std::ranges::none_of(theirs->call_clobbers, [&](const std::string& name) {
                             return abi_clobbers(*theirs, name, false) && !abi_clobbers(*own, name, false);
                         }));
                };
                if (fixed) {
                    // Without an allocated summary the entire private
                    // contract must fit the fixed caller's promises.
                    const bool exact = options.ipa_ra &&
                        summarized(callee, pic_model(subtarget, options) != PicModel::None);
                    if ((exact || preserves()) && std::ranges::equal(mine->results, other->results, [](const auto& a, const auto& b) {
                            return a.indirect == b.indirect && compatible_result_pieces(a.pieces, b.pieces);
                        })) continue;
                    callee.dynamic_registered_abi = true;
                    changed = true;
                    continue;
                }
                // The private caller keeps no more than its fixed callee and
                // offers it the incoming stack that it needs.
                if (preserves() && other->call.used_stack_size <= mine->call.used_stack_size) continue;
                entity.dynamic_registered_abi = true;
                changed = true;
                break;
            }
        }
    }
}

bool plan_dynamic_interfaces(const mir::ManagedModule& managed, hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options) {
    // A planned body changes preserved registers without restoring them,
    // which would misdescribe its callers' frames to an unwinder.
    if (!options.private_abi || !options.ipa_ra || !options.register_allocation ||
        !subtarget.has_feature(Feature::Mips3) ||
        pic_model(subtarget, options) != PicModel::None || options.unwind_tables ||
        options.asynchronous_unwind_tables || options.unwind_model != UnwindModel::None) {
        return false;
    }

    const auto count = managed.functions.size();
    std::unordered_map<std::uint32_t, std::size_t> indices;
    for (std::size_t index = 0; index < count; ++index) {
        indices.emplace(managed.functions[index].source.value, index);
    }
    // The direct calls between definitions; a function whose address a
    // value names, or that a tail transfer leaves or enters, keeps its base
    // layout. Hard-bound objects and data bases keep their registers.
    std::vector<std::vector<std::size_t>> callees(count);
    std::vector<bool> excluded(count);
    std::unordered_set<std::string> fixed_registers;
    for (const auto& base : options.data_bases) fixed_registers.insert(base.base);
    for (const auto name : gpr_names) {
        if (register_reserved(subtarget.target(), options, subtarget.abi_info(), name)) {
            fixed_registers.emplace(name);
        }
    }
    // So does a function that code outside the group's direct calls may
    // reach: one kept for the linker or an assembler, a weak one, and one
    // that an alias or weak reference names.
    std::unordered_set<std::string> aliased;
    const auto alias = [&](const auto& entities) {
        for (const auto& entity : entities) {
            if (entity.alias_target) aliased.insert(*entity.alias_target);
            if (entity.weakref_target) aliased.insert(*entity.weakref_target);
        }
    };
    alias(module.functions);
    alias(module.objects);
    for (std::size_t index = 0; index < count; ++index) {
        const auto& entity = module.function(managed.functions[index].source);
        if (entity.used || entity.retain || entity.weak || entity.alias_target ||
            entity.weakref_target || aliased.contains(entity.link_symbol)) {
            excluded[index] = true;
        }
    }
    for (std::size_t index = 0; index < count; ++index) {
        const auto& function = managed.functions[index];
        for (const auto& value : function.values) {
            // Ordinary registry operands are SSA reads and writes. Only a
            // transfer or a fixed register can observe a changed interface.
            if (value.kind == mir::ValueKind::MachineInstruction) {
                const auto& form = instruction_form(subtarget.target(), value.instruction_form);
                const auto physical = [](std::string_view name) {
                    return physical_register_id(name).has_value();
                };
                if (form.control != InstructionControlEffect::None || form.stack_delta ||
                    std::ranges::any_of(form.implicit_reads, physical) ||
                    std::ranges::any_of(form.implicit_writes, physical) ||
                    std::ranges::any_of(form.operands, [](const auto& field) {
                        return !field.register_storage.empty();
                    })) excluded[index] = true;
            }
            if (value.kind == mir::ValueKind::PatchValue ||
                value.kind == mir::ValueKind::DynamicAlloca) {
                excluded[index] = true;
            }
            if (!value.callee) continue;
            const auto found = indices.find(value.callee->value);
            if (found == indices.end()) continue;
            if (value.kind != mir::ValueKind::Call) {
                excluded[found->second] = true;
                continue;
            }
            callees[index].push_back(found->second);
            if (value.must_tail) excluded[index] = excluded[found->second] = true;
        }
    }
    // Tarjan completes callees before their callers. A cycle needs an
    // interface whose preservation is known before any member is lowered.
    std::vector<bool> recursive(count);
    std::vector<int> number(count, -1);
    std::vector<int> low(count);
    std::vector<bool> stacked(count);
    std::vector<std::size_t> stack;
    std::vector<std::size_t> order;
    int next = 0;
    std::function<void(std::size_t)> connect = [&](std::size_t function) {
        number[function] = low[function] = next++;
        stack.push_back(function);
        stacked[function] = true;
        for (const auto callee : callees[function]) {
            if (callee == function) recursive[function] = true;
            if (number[callee] < 0) {
                connect(callee);
                low[function] = std::min(low[function], low[callee]);
            } else if (stacked[callee]) {
                low[function] = std::min(low[function], number[callee]);
            }
        }
        if (low[function] != number[function]) return;
        std::vector<std::size_t> component;
        std::size_t member = 0;
        do {
            member = stack.back();
            stack.pop_back();
            stacked[member] = false;
            component.push_back(member);
        } while (member != function);
        for (const auto entry : component) {
            if (component.size() > 1) recursive[entry] = true;
            order.push_back(entry);
        }
    };
    for (std::size_t index = 0; index < count; ++index) {
        if (number[index] < 0) connect(index);
    }

    // A private body reached only by fixed-ABI tail calls can use that
    // interface throughout. This lets the body keep its own saved registers
    // and leaves the tail callers free to jump without a bridge.
    std::vector<bool> fixed_tail_only(count, options.optimize_sibling_calls);
    if (options.optimize_sibling_calls) {
        for (const auto& function : managed.functions) {
            const auto& caller = module.function(function.source);
            for (const auto& block : function.blocks) {
                for (const auto id : block.values) {
                    const auto& value = function.values[id.value];
                    if (value.kind != mir::ValueKind::Call || !value.callee) continue;
                    const auto found = indices.find(value.callee->value);
                    if (found == indices.end() || !fixed_tail_only[found->second]) continue;
                    const auto& callee = module.function(*value.callee);
                    fixed_tail_only[found->second] =
                        caller.abi_contract == hir::AbiContract::Registered &&
                        !caller.naked && !caller.variadic && caller.abi == callee.abi &&
                        caller.result_type == callee.result_type &&
                        forwards_call_result(function, block, id, is_void(module, value.type));
                }
            }
        }
    }

    // The calls each function makes, and the calls that reach each one.
    const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                           options.optimize_for == OptimizationGoal::MinimumSize;
    const auto [calls_of, sites_of] = mir::CallPressure(managed, module, indices, size_goal);
    static constexpr std::array<std::string_view, 8> preserved_registers{
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7"};
    // Only the entry and its direct callers have to place this interface.
    // A local binding, including one in a naked body, reserves no register
    // in other functions. Keep model and data-base reservations everywhere.
    std::vector<std::unordered_set<std::string>> bound(count, fixed_registers);
    std::vector<std::vector<std::size_t>> callers(count);
    for (std::size_t index = 0; index < count; ++index) {
        for (const auto& slot : managed.functions[index].slots) {
            if (!slot.physical_location) continue;
            bound[index].insert(*slot.physical_location);
            for (const auto callee : callees[index])
                bound[callee].insert(*slot.physical_location);
        }
        for (const auto callee : callees[index]) {
            if (callers[callee].empty() || callers[callee].back() != index) {
                callers[callee].push_back(index);
            }
        }
    }

    // Keep the original callee-first estimate so we can price the fixed
    // callers once their callees' feasible interfaces are known.
    using PreservationChoice = native::PreservationChoice<preserved_registers.size()>;
    using RegisterMask = PreservationChoice::RegisterMask;
    using FixedCharge = PreservationChoice::FixedCharge;
    const auto spill_need = [](const mir::CallLiveness& site, bool leaf) {
        return leaf ? site.live - std::min(site.live, 6U) : site.live;
    };
    std::vector<PreservationChoice> choices(count);
    // A signature is shared by its direct calls until its plan changes.
    std::unordered_map<std::uint32_t, std::optional<ManagedSignatureLayout>> interfaces;
    const auto interface = [&](hir::FunctionId id) -> const std::optional<ManagedSignatureLayout>& {
        const auto [entry, inserted] = interfaces.try_emplace(id.value);
        if (inserted) {
            const auto& entity = module.function(id);
            if (const auto* abi = managed_abi_model(module, entity, subtarget, options)) {
                entry->second = classify_managed_interface(module, entity, subtarget, *abi);
            }
        }
        return entry->second;
    };

    // A returned channel is exclusive to one callee and parameter
    // (copies_channels_only). At a load, remember the preceding writer in
    // the block and look up its current plan only when pricing the use.
    struct Channel {
        hir::FunctionId callee;
        std::size_t parameter;
    };
    using Channels = std::unordered_map<std::uint32_t, Channel>;
    std::vector<std::optional<Channels>> channels_of(count);
    const auto channels_for = [&](std::size_t caller) -> const Channels& {
        auto& entry = channels_of[caller];
        if (entry) return *entry;
        auto& loads = entry.emplace();
        const auto& calling = managed.functions[caller];
        for (const auto& block : calling.blocks) {
            Channels last_write;
            for (const auto id : block.values) {
                const auto& value = calling.values[id.value];
                if (value.kind == mir::ValueKind::Load && value.slot) {
                    if (const auto found = last_write.find(value.slot->value);
                        found != last_write.end()) {
                        loads.emplace(id.value, found->second);
                    }
                }
                if (value.kind != mir::ValueKind::Call || !value.callee) continue;
                for (std::size_t parameter = 0; parameter < value.call_arguments.size(); ++parameter) {
                    if (const auto cell = value.call_arguments[parameter].cell) {
                        last_write.insert_or_assign(cell->value, Channel{*value.callee, parameter});
                    }
                }
            }
        }
        return loads;
    };

    bool changed = false;
    const auto plan = [&](std::size_t index, bool replan) {
        const auto& function = managed.functions[index];
        auto& entity = module.function(function.source);
        if (excluded[index] || entity.abi_contract != hir::AbiContract::Dynamic ||
            entity.naked || entity.variadic || returns_twice_or_interrupt(entity) ||
            entity.address_taken || entity.linkage == Linkage::Global ||
            std::ranges::any_of(function.labels, &mir::ManagedLabel::external) ||
            entity.result_location ||
            std::any_of(entity.parameters.begin(), entity.parameters.end(),
                        [](const hir::Parameter& parameter) {
                            return parameter.physical_location.has_value();
                        })) {
            return;
        }
        // Record pieces have already been selected for the private base
        // layout. Scalar boundaries can still use the resolved ABI.
        if ((recursive[index] ||
             (fixed_tail_only[index] && !sites_of[index].empty() && !calls_of[index].empty())) &&
            !is_aggregate(module, entity.result_type) &&
            std::none_of(entity.parameters.begin(), entity.parameters.end(),
                         [&](const hir::Parameter& parameter) {
                             return parameter.mode != ParameterMode::In ||
                                    is_aggregate(module, parameter.type);
                         })) {
            const auto* registered_abi = abi_model(entity.abi);
            if (registered_abi &&
                classify_managed_interface(module, entity, subtarget, *registered_abi)) {
                entity.dynamic_registered_abi = true;
                interfaces.erase(function.source.value);
                changed = true;
                return;
            }
        }
        if (recursive[index]) return;
        const auto& layout = interface(function.source);
        if (!layout || !layout->call.implicit_register_values.empty() ||
            layout->call.arguments.size() != entity.parameters.size()) {
            return;
        }

        // Each parameter that travels whole in one GPR may move; the others
        // keep their pieces, and so do indirect results.
        const auto& base_abi = *managed_abi_model(module, entity, subtarget, options);
        auto reserved = bound[index];
        reserved.insert(base_abi.reserved_registers.begin(), base_abi.reserved_registers.end());
        auto taken = reserved;
        const auto take = [&](const std::vector<ValuePiece>& pieces) {
            for (const auto& piece : pieces) {
                if (piece.location.kind == LocationKind::Register) {
                    taken.insert(piece.location.reg);
                }
            }
        };
        const auto parameters = entity.parameters.size();
        std::vector<bool> movable(parameters);
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            const auto& assignment = layout->call.arguments[parameter];
            const auto type = entity.parameters[parameter].type;
            const auto kind = module.type(type).kind;
            movable[parameter] =
                (kind == hir::Type::Kind::Pointer ||
                 (kind == hir::Type::Kind::Builtin && !is_floating(module, type))) &&
                assignment.pieces.size() == 1 && assignment.shadows.empty() &&
                !assignment.indirect &&
                assignment.pieces.front().location.kind == LocationKind::Register &&
                gpr_id(assignment.pieces.front().location.reg).has_value();
            if (!movable[parameter]) {
                take(assignment.pieces);
                take(assignment.shadows);
            }
        }
        for (const auto& result : layout->results) {
            if (result.indirect) take(result.pieces);
        }

        // A word cell of an `out` or `inout` parameter that the body only
        // copies in and out, and whose channel every caller only copies in
        // just before the call and out just after it, comes back in a
        // register, which spares the channel's stores and loads; the result,
        // if any, then travels in one GPR too. Such an `out` parameter takes
        // no register.
        std::vector<bool> returned(parameters);
        const auto word_type = [&](hir::TypeId type) {
            const auto& declared = module.type(type);
            return (declared.kind == hir::Type::Kind::Pointer ||
                    (declared.kind == hir::Type::Kind::Builtin && !is_floating(module, type))) &&
                   type_bits(module, type) == 32;
        };
        const bool word_result =
            is_void(module, entity.result_type) ||
            (word_type(entity.result_type) && layout->results.size() == 1 &&
             !layout->results.front().indirect && layout->results.front().pieces.size() == 1 &&
             layout->results.front().pieces.front().location.kind == LocationKind::Register &&
             gpr_id(layout->results.front().pieces.front().location.reg).has_value());
        const std::array<std::string_view, 12> output_registers{
            "v0", "v1", "a0", "a1", "a2", "a3", "t6", "t7", "t8", "t9", "t4", "t5"};
        // Ten of them stay free beside a compare-exchange's t4 and t5.
        std::size_t deliverable = 0;
        for (const auto name : output_registers) {
            if (!reserved.contains(std::string(name)) && name != "t4" && name != "t5") {
                ++deliverable;
            }
        }
        if (!is_void(module, entity.result_type) && deliverable > 0) --deliverable;
        // Calls that pass a 128-bit integer place their arguments apart.
        const bool wide_parameters =
            std::any_of(entity.parameters.begin(), entity.parameters.end(),
                        [&](const hir::Parameter& parameter) {
                            return module.type(parameter.type).kind == hir::Type::Kind::Builtin &&
                                   type_bits(module, parameter.type) > 64;
                        });
        for (std::size_t parameter = 0;
             module.address_bits == 32 && word_result && !wide_parameters &&
             parameter < parameters;
             ++parameter) {
            const auto& declared = entity.parameters[parameter];
            const auto& type = module.type(declared.type);
            const bool inout = declared.mode == ParameterMode::InOut;
            if (declared.mode == ParameterMode::In || !word_type(declared.type) ||
                type.is_volatile || type.is_atomic || (inout && !movable[parameter]) ||
                deliverable == 0 ||
                !mir::copies_cell_only(function, static_cast<std::uint32_t>(parameter),
                                       inout, declared.type) ||
                !std::all_of(callers[index].begin(), callers[index].end(),
                             [&](std::size_t caller) {
                                 return mir::copies_channels_only(
                                     managed.functions[caller], function.source,
                                     parameter, inout, declared.type);
                             })) {
                continue;
            }
            returned[parameter] = true;
            --deliverable;
            if (!inout) movable[parameter] = false;
        }

        // Where the body reads each parameter: after a call, as an argument
        // of a direct call, or as the returned value.
        std::vector<std::size_t> positions(function.blocks.size());
        std::unordered_map<std::uint32_t, std::size_t> block_index;
        for (std::size_t block = 0; block < function.blocks.size(); ++block) {
            block_index.emplace(function.blocks[block].id.value, block);
        }
        // Only a single-return naked interface or an exact summary
        // can keep volatile registers across a call.
        const auto opaque_call = [&](const mir::ManagedValue& value) {
            if (value.kind != mir::ValueKind::Call) return false;
            if (!value.callee || !managed.owns(*value.callee)) return true;
            const auto& callee = module.function(*value.callee);
            return !summarized(callee, false) && (!callee.naked || callee.returns_twice());
        };
        std::vector<bool> calls(function.blocks.size());
        bool compare_exchange = false;
        for (std::size_t block = 0; block < function.blocks.size(); ++block) {
            for (const auto id : function.blocks[block].values) {
                const auto& value = function.values[id.value];
                calls[block] = calls[block] || opaque_call(value);
                compare_exchange = compare_exchange ||
                    (value.kind == mir::ValueKind::Atomic &&
                     value.atomic == mir::AtomicOperation::CompareExchange);
            }
        }
        // The blocks that some path enters after a call.
        std::vector<bool> after_call(function.blocks.size());
        std::vector<std::size_t> work;
        const auto reach = [&](const mir::ManagedBlock& block) {
            for (const auto successor : block.terminator.successors) {
                const auto found = block_index.find(successor.value);
                if (found != block_index.end() && !after_call[found->second]) {
                    after_call[found->second] = true;
                    work.push_back(found->second);
                }
            }
        };
        for (std::size_t block = 0; block < function.blocks.size(); ++block) {
            if (calls[block]) reach(function.blocks[block]);
        }
        while (!work.empty()) {
            const auto block = work.back();
            work.pop_back();
            reach(function.blocks[block]);
        }

        struct Reads {
            bool any{};
            bool after_call{};
            bool returned{};
            std::optional<std::string> argument;
        };
        std::vector<Reads> reads(parameters);
        std::vector<std::optional<std::size_t>> parameter_of(function.values.size());
        bool unusual = false;
        for (const auto& block : function.blocks) {
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.kind != mir::ValueKind::Parameter ||
                    value.parameter_index >= parameters) {
                    continue;
                }
                if (!movable[value.parameter_index]) continue;
                if (parameter_of[id.value] || value.parameter_byte_offset ||
                    value.parameter_address || value.parameter_memory || value.slot ||
                    value.parameter_fields ||
                    std::any_of(parameter_of.begin(), parameter_of.end(),
                                [&](const std::optional<std::size_t>& other) {
                                    return other == value.parameter_index;
                                })) {
                    unusual = true;
                }
                parameter_of[id.value] = value.parameter_index;
            }
        }
        if (unusual) return;
        const auto read = [&](mir::ValueId operand, bool late) -> Reads* {
            if (operand.value >= parameter_of.size() || !parameter_of[operand.value]) {
                return nullptr;
            }
            auto& entry = reads[*parameter_of[operand.value]];
            entry.any = true;
            entry.after_call = entry.after_call || late;
            return &entry;
        };
        for (std::size_t block = 0; block < function.blocks.size(); ++block) {
            const auto& current = function.blocks[block];
            bool late = after_call[block];
            for (const auto id : current.values) {
                const auto& value = function.values[id.value];
                if (value.kind == mir::ValueKind::Phi) {
                    // A phi reads its incoming value at the end of the edge's
                    // predecessor.
                    for (const auto& incoming : value.incoming) {
                        const auto found = block_index.find(incoming.predecessor.value);
                        const bool at_end = found != block_index.end() &&
                            (calls[found->second] || after_call[found->second]);
                        (void)read(incoming.value, at_end);
                    }
                    continue;
                }
                for (const auto operand : value.operands) (void)read(operand, late);
                for (std::size_t argument = 0; argument < value.call_arguments.size();
                     ++argument) {
                    const auto& passed = value.call_arguments[argument];
                    if (!passed.value) continue;
                    auto* entry = read(*passed.value, late);
                    if (!entry || entry->argument || !value.callee ||
                        value.kind != mir::ValueKind::Call) {
                        continue;
                    }
                    // The register of a callee planned before this function,
                    // or of its base layout.
                    const auto& callee_layout = interface(*value.callee);
                    if (callee_layout && argument < callee_layout->call.arguments.size()) {
                        const auto& pieces = callee_layout->call.arguments[argument].pieces;
                        if (pieces.size() == 1 &&
                            pieces.front().location.kind == LocationKind::Register &&
                            gpr_id(pieces.front().location.reg)) {
                            entry->argument = pieces.front().location.reg;
                        }
                    }
                }
                if (opaque_call(value)) late = true;
            }
            if (current.terminator.value) {
                if (auto* entry = read(*current.terminator.value, late)) {
                    entry->returned = entry->returned ||
                        current.terminator.kind == mir::TerminatorKind::Return;
                }
            }
        }

        // A movable `in` parameter that the body does not read takes no
        // register, so its callers pass nothing.
        std::vector<bool> unread(parameters);
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            if (movable[parameter] && !reads[parameter].any &&
                entity.parameters[parameter].mode == ParameterMode::In) {
                unread[parameter] = true;
                movable[parameter] = false;
            }
        }

        // Balance the callee's saves against its callers' spills, as
        // save/restore pairs per run (per definition or site for size).
        std::unordered_set<std::string> callee_free;
        for (const auto callee : callees[index]) {
            const auto& planned_callee = module.function(managed.functions[callee].source);
            for (const auto& name : planned_callee.dynamic_free) callee_free.insert(name);
        }
        auto& choice = choices[index];
        if (!replan) {
            unsigned own_need = 0;
            for (const auto& call : calls_of[index]) {
                const auto found =
                    call.callee ? indices.find(call.callee->value) : indices.end();
                const bool wide = found == indices.end() ||
                    !summarized(module.function(*call.callee), false) ||
                    !calls_of[found->second].empty();
                if (wide) own_need = std::max(own_need, call.live);
            }
            RegisterMask unavailable;
            for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg)
                unavailable[reg] = callee_free.contains(std::string(preserved_registers[reg]));
            const bool leaf = calls_of[index].empty();
            choice.price(own_need, unavailable, sites_of[index],
                         [&](const auto& site) { return spill_need(site, leaf); });
            choice.kept = choice.choose(size_goal);
        }
        RegisterMask keep;
        for (std::size_t rank = 0; rank < choice.kept; ++rank) keep.set(choice.rank[rank]);
        std::vector<std::string> free;
        for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg) {
            if (!keep.test(reg)) free.emplace_back(preserved_registers[reg]);
        }
        // Parameters that outlive opaque calls take the free registers that
        // the planned callees leave alone, from the top.
        std::vector<std::string_view> parameter_preserved;
        for (auto name = free.rbegin(); name != free.rend(); ++name) {
            if (!callee_free.contains(*name)) parameter_preserved.push_back(*name);
        }

        // A read after an opaque call takes one of those registers, which
        // the function then changes without a save. The others take, in
        // turn, the register a call or the result needs, or the first free
        // one that allocation colors.
        std::vector<std::string_view> volatile_registers{
            "a0", "a1", "a2", "a3", "t6", "t7", "t8", "t9", "t4", "t5", "v1", "v0"};
        if (compare_exchange) {
            std::erase_if(volatile_registers, [](std::string_view name) {
                return name == "t4" || name == "t5";
            });
        }
        std::optional<std::string> result_register;
        if (layout->results.size() == 1 && !layout->results.front().indirect &&
            layout->results.front().pieces.size() == 1 &&
            layout->results.front().pieces.front().location.kind == LocationKind::Register &&
            gpr_id(layout->results.front().pieces.front().location.reg)) {
            result_register = layout->results.front().pieces.front().location.reg;
        }
        std::vector<std::string> planned(parameters);
        const auto claim = [&](std::size_t parameter, std::string_view name) {
            if (!planned[parameter].empty() || taken.contains(std::string(name))) return false;
            planned[parameter] = std::string(name);
            taken.insert(planned[parameter]);
            return true;
        };
        const auto first_free = [&](std::size_t parameter, const auto& names) {
            for (const auto name : names) {
                if (claim(parameter, name)) return;
            }
        };
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            if (!movable[parameter] || !reads[parameter].after_call) continue;
            first_free(parameter, parameter_preserved);
        }
        const auto volatile_register = [&](std::string_view name) {
            return std::find(volatile_registers.begin(), volatile_registers.end(), name) !=
                   volatile_registers.end();
        };
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            if (!movable[parameter] || reads[parameter].after_call) continue;
            if (reads[parameter].argument && volatile_register(*reads[parameter].argument)) {
                (void)claim(parameter, *reads[parameter].argument);
            }
            if (reads[parameter].returned && result_register &&
                volatile_register(*result_register)) {
                (void)claim(parameter, *result_register);
            }
        }
        // A caller's argument that a call just before delivers, as its
        // result or a returned cell, arrives in that callee's register; a
        // parameter that the body leaves to allocation takes the register
        // in which most of its callers' arguments arrive, unless another
        // parameter's argument arrives there too, which would then move.
        std::vector<std::map<std::string, unsigned>> arrivals(parameters);
        for (const auto& site : sites_of[index]) {
            const auto& calling = managed.functions[site.caller];
            const auto& call = calling.values[site.call.value];
            for (std::size_t argument = 0;
                 argument < parameters && argument < call.call_arguments.size(); ++argument) {
                const auto passed = call.call_arguments[argument].value;
                if (!passed) continue;
                const auto& source = calling.values[passed->value];
                if (source.kind == mir::ValueKind::Call && source.callee) {
                    const auto& producer = interface(*source.callee);
                    if (producer && producer->results.size() == 1 &&
                        !producer->results.front().indirect &&
                        producer->results.front().pieces.size() == 1 &&
                        producer->results.front().pieces.front().location.kind ==
                            LocationKind::Register) {
                        ++arrivals[argument][producer->results.front().pieces.front().location.reg];
                    }
                } else if (source.kind == mir::ValueKind::Load && source.slot) {
                    const auto& channels = channels_for(site.caller);
                    const auto found = channels.find(passed->value);
                    if (found == channels.end()) continue;
                    const auto& channel = found->second;
                    if (const auto reg = planned_output(module.function(channel.callee),
                                                        channel.parameter)) {
                        ++arrivals[argument][std::string(*reg)];
                    }
                }
            }
        }
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            if (!movable[parameter] || reads[parameter].after_call ||
                arrivals[parameter].empty()) {
                continue;
            }
            const auto most = std::max_element(
                arrivals[parameter].begin(), arrivals[parameter].end(),
                [](const auto& left, const auto& right) { return left.second < right.second; });
            const bool shared = std::any_of(
                arrivals.begin(), arrivals.end(), [&](const auto& other) {
                    return &other != &arrivals[parameter] && other.contains(most->first);
                });
            if (!shared && volatile_register(most->first)) (void)claim(parameter, most->first);
        }
        // Read parameters before unread ones, which still take a register
        // that their callers fill.
        for (const bool any : {true, false}) {
            for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
                if (movable[parameter] && reads[parameter].any == any) {
                    first_free(parameter, volatile_registers);
                }
            }
        }
        // Every movable parameter found a register (twenty GPRs cover the
        // signatures that the base layout keeps in registers).
        if (std::any_of(planned.begin(), planned.end(), [&](const std::string& name) {
                return name.empty() &&
                       movable[static_cast<std::size_t>(&name - planned.data())];
            })) {
            return;
        }
        // A returned `inout` cell leaves in the volatile register it came
        // in; the others take, in turn, v0 and v1 beside the result, then
        // the argument registers and the other temporaries.
        std::vector<std::string> outputs(parameters);
        auto delivered = reserved;
        if (result_register) delivered.insert(*result_register);
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            if (returned[parameter] &&
                entity.parameters[parameter].mode == ParameterMode::InOut &&
                volatile_register(planned[parameter]) &&
                delivered.insert(planned[parameter]).second) {
                outputs[parameter] = planned[parameter];
            }
        }
        for (std::size_t parameter = 0; parameter < parameters; ++parameter) {
            if (!returned[parameter] || !outputs[parameter].empty()) continue;
            for (const auto name : output_registers) {
                if ((compare_exchange && (name == "t4" || name == "t5")) ||
                    !delivered.insert(std::string(name)).second) {
                    continue;
                }
                outputs[parameter] = std::string(name);
                break;
            }
        }
        if (std::any_of(returned.begin(), returned.end(), [](bool cell) { return cell; })) {
            entity.dynamic_outputs = std::move(outputs);
        }
        if (std::any_of(unread.begin(), unread.end(), [](bool skipped) { return skipped; })) {
            entity.dynamic_unread = std::move(unread);
        }
        // Prefer a promoted narrow input when every path into the
        // callee already captures a promoted scalar. Put the promise in
        // the shared layout so each call still enforces it after lowering.
        for (std::size_t i = 0; i < parameters; ++i) {
            const auto& formal = entity.parameters[i];
            if (!movable[i] || formal.mode != ParameterMode::In || sites_of[index].empty()) continue;
            const auto bits = type_bits(module, formal.type);
            if (bits != 8 && bits != 16) continue;
            if (!std::ranges::all_of(sites_of[index], [&](const mir::CallSite& site) {
                const auto& caller = managed.functions[site.caller];
                const auto& args = caller.values[site.call.value].call_arguments;
                if (i >= args.size() || !args[i].value) return false;
                const auto* input = &caller.values[args[i].value->value];
                if (input->type != formal.type) return false;
                using enum mir::ValueKind;
                // A load through a qualified pointer can have a cast
                // removing the qualifier before the call.
                if (input->kind == Cast && input->operands.size() == 1) {
                    input = &caller.values[input->operands.front().value];
                    const auto& type = module.type(input->type);
                    if (type.kind != hir::Type::Kind::Builtin ||
                        type.builtin != module.type(formal.type).builtin) return false;
                }
                return input->kind == Parameter || input->kind == Call || input->kind == Load ||
                       input->kind == PointerLoad || input->kind == GlobalLoad || input->kind == IndexedLoad;
            })) continue;
            if (entity.dynamic_promoted.empty()) entity.dynamic_promoted.resize(parameters);
            entity.dynamic_promoted[i] = true;
        }
        entity.dynamic_registers = std::move(planned);
        entity.dynamic_free = std::move(free);
        interfaces.erase(function.source.value);
        changed = true;
    };
    for (const auto index : order) plan(index, false);

    // A save in a fixed function protects its caller's register for every
    // call site in that function. Track it once, even through a diamond of
    // planned calls. A planned function stops the charge where it keeps
    // the register itself; cycles already keep a fixed interface.
    using Claims = std::array<std::size_t, preserved_registers.size()>;
    struct FixedCaller {
        std::uint64_t runs{};
        std::size_t demand{};
        Claims claims{};
    };
    struct CallerPath {
        RegisterMask registers;
        Claims claims{};
    };
    std::vector<std::map<std::size_t, CallerPath>> fixed_callers(count);
    std::vector<FixedCaller> fixed(count);
    std::vector<std::vector<std::size_t>> planned_callees(count);
    std::vector<bool> planned(count);
    const auto entity_at = [&](std::size_t index) -> hir::Function& {
        return module.function(managed.functions[index].source);
    };
    for (std::size_t index = 0; index < count; ++index) {
        planned[index] = entity_at(index).dynamic_registers.has_value();
        for (const auto& call : calls_of[index]) {
            if (!call.callee || !call.returning) continue;
            const auto callee = indices.find(call.callee->value);
            if (callee != indices.end() && entity_at(callee->second).dynamic_registers &&
                std::ranges::find(planned_callees[index], callee->second) ==
                    planned_callees[index].end()) {
                planned_callees[index].push_back(callee->second);
            }
        }
        if (planned[index] || planned_callees[index].empty() || entity_at(index).naked) continue;
        const auto& entity = entity_at(index);
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        const auto file = native::build_register_file(
            subtarget.target(), options, *abi, physical_register_id);
        const auto own = native::call_preservation(
            file, subtarget.target(), *abi, false, physical_register_id);
        RegisterMask preserves;
        for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg) {
            const auto name = preserved_registers[reg];
            preserves[reg] = own.preserved_bits[gpr_id(name)->value] != 0 &&
                             std::ranges::find(entity.clobbers, name) == entity.clobbers.end();
        }
        if (preserves.none()) continue;
        auto& caller = fixed[index];
        caller.runs = mir::entry_runs(managed, module, managed.functions[index],
                                      sites_of[index], size_goal);
        for (const auto& call : calls_of[index]) {
            const auto callee = call.callee ? indices.find(call.callee->value) : indices.end();
            const bool leaf = callee != indices.end() && calls_of[callee->second].empty();
            caller.demand = std::max<std::size_t>(caller.demand, spill_need(call, leaf));
        }
        for (const auto callee : planned_callees[index]) {
            fixed_callers[callee][index].registers = preserves;
        }
    }

    bool replan = false;
    std::size_t visit = 0;
    for (auto current = order.rbegin(); current != order.rend(); ++current) {
        const auto index = *current;
        if (!planned[index] || fixed_callers[index].empty()) continue;
        ++visit;
        auto& choice = choices[index];
        std::vector<FixedCharge> charges;
        for (const auto& [caller, path] : fixed_callers[index]) {
            const auto& entry = fixed[caller];
            auto chargeable = path.registers;
            for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg) {
                if (entry.claims[reg] != path.claims[reg]) chargeable.reset(reg);
            }
            charges.push_back({chargeable, entry.runs,
                chargeable.count() - std::min(chargeable.count(), entry.demand)});
        }
        const auto kept = choice.choose(size_goal, charges);
        replan |= kept != choice.kept;
        choice.kept = kept;
        RegisterMask free;
        free.set();
        for (std::size_t rank = 0; rank < kept; ++rank) free.reset(choice.rank[rank]);
        for (const auto& [caller, path] : fixed_callers[index]) {
            const auto passed = path.registers & free;
            if (passed.none()) continue;
            auto& claims = fixed[caller].claims;
            // An earlier sibling shares the fixed caller's save. Its
            // descendants can still price it along that same path.
            Claims inherited{};
            for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg) {
                if (passed.test(reg) && claims[reg] == path.claims[reg]) {
                    claims[reg] = inherited[reg] = visit;
                }
            }
            for (const auto callee : planned_callees[index]) {
                auto& next_path = fixed_callers[callee][caller];
                next_path.registers |= passed;
                for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg) {
                    next_path.claims[reg] = std::max(next_path.claims[reg], inherited[reg]);
                }
            }
        }
    }

    if (replan) {
        interfaces.clear();
        // Parameter placement depends on the final free sets of both the
        // function and its callees. Rebuild those layouts in callee order.
        for (std::size_t index = 0; index < count; ++index) {
            if (!planned[index]) continue;
            auto& entity = entity_at(index);
            entity.dynamic_registers.reset();
            entity.dynamic_free.clear();
            entity.dynamic_outputs.clear();
            entity.dynamic_unread.clear();
            entity.dynamic_promoted.clear();
        }
        for (const auto index : order) {
            if (planned[index]) plan(index, true);
        }
    }

    // The pressure estimate above prices the allocator's choice of colors.
    // It cannot see that a body actually changes a particular free register,
    // through its calls. Price those registers individually and let
    // allocation report which clobbers would actually pass through.
    struct SaveCost {
        std::uint64_t cycles{};
        std::uint64_t bytes{};

        void add(std::uint64_t runs, unsigned issue, unsigned size) {
            cycles += runs * issue;
            bytes += size;
        }
    };
    using SaveCosts = std::array<SaveCost, preserved_registers.size()>;
    std::vector<SaveCosts> caller_costs(count), width_costs(count);
    const auto transfer_issue = [&](unsigned bits) {
        const auto store = bits > 32 ? Instruction::Sd : Instruction::Sw;
        const auto load = bits > 32 ? Instruction::Ld : Instruction::Lw;
        return subtarget.instruction_cost(store).issue +
               subtarget.instruction_cost(load).issue;
    };
    constexpr unsigned transfer_bytes = 2 * 4;
    const auto entry_runs = [&](std::size_t index) {
        if (size_goal) return std::uint64_t{0};
        const auto& body = managed.functions[index];
        if (const auto* record = mir::sample_record(managed, body, module)) {
            return record->entries();
        }
        std::uint64_t runs = 0;
        bool sampled = false;
        for (const auto& site : sites_of[index]) {
            const auto& caller = managed.functions[site.caller];
            const auto& call = caller.values[site.call.value];
            const auto measured = mir::sampled_call_count(managed, caller, call, module);
            sampled |= measured.has_value();
            runs += measured.value_or(site.frequency);
        }
        return sampled ? runs : std::max<std::uint64_t>(runs, 1);
    };
    std::vector<std::optional<RegisterMask>> call_writes(module.functions.size());
    const auto known_call_writes = [&](hir::FunctionId id) {
        auto& cached = call_writes[id.value];
        if (cached) return *cached;
        const auto& entity = module.function(id);
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        const auto& layout = interface(id);
        RegisterMask writes;
        for (std::size_t reg = 0; reg < writes.size(); ++reg) {
            const auto name = preserved_registers[reg];
            writes[reg] = (abi && abi_clobbers(*abi, name, false)) ||
                          std::ranges::find(entity.clobbers, name) != entity.clobbers.end() ||
                          (layout && layout_uses_register(*layout, name));
        }
        cached = writes;
        return writes;
    };
    for (std::size_t caller = 0; caller < count; ++caller) {
        if (planned_callees[caller].empty() || entity_at(caller).naked) continue;
        const auto& entity = entity_at(caller);
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        auto demand = fixed[caller].demand;
        if (planned[caller]) {
            for (const auto& call : calls_of[caller]) {
                const auto callee = call.callee ? indices.find(call.callee->value) : indices.end();
                const bool leaf = callee != indices.end() && calls_of[callee->second].empty();
                demand = std::max<std::size_t>(demand, spill_need(call, leaf));
            }
        }
        const auto runs = entry_runs(caller);
        RegisterMask already_clobbered;
        for (const auto& call : calls_of[caller]) {
            if (call.returning && call.callee) already_clobbered |= known_call_writes(*call.callee);
        }
        for (const auto callee : planned_callees[caller]) {
            if (calls_of[callee].empty()) continue;
            auto save_runs = runs;
            const auto target = managed.functions[callee].source;
            if (!size_goal && options.shrink_wrap &&
                mir::sample_record(managed, managed.functions[callee], module)) {
                // A sampled caller can save on the paths that reach the
                // clobber. Use matching counts on both sides before
                // moving such a save into a measured callee.
                std::uint64_t executions = 0;
                bool measured = true;
                const auto& calling = managed.functions[caller];
                for (const auto& call : calls_of[caller]) {
                    if (call.callee != target) continue;
                    const auto frequency = mir::sampled_call_count(
                        managed, calling, calling.values[call.call.value], module);
                    measured &= frequency.has_value();
                    executions += frequency.value_or(0);
                }
                if (measured) save_runs = std::min(save_runs, executions);
            }
            // Charge each caller once, even if it calls this callee more
            // than once. Colors needed for its own values are already paid.
            for (std::size_t reg = demand; reg < preserved_registers.size(); ++reg) {
                const auto name = preserved_registers[reg];
                const auto bits = gpr_preserved_view_bits(*abi, name, subtarget.integer_register_bits());
                if (already_clobbered.test(reg) || bits == 0 || abi_clobbers(*abi, name, false) ||
                    std::ranges::find(entity.clobbers, name) != entity.clobbers.end() ||
                    (planned[caller] && !planned_preserves(entity, name))) continue;
                caller_costs[callee][reg].add(save_runs, transfer_issue(bits), transfer_bytes);
                // A fixed doubleword contract must repair a narrow view.
                // Planned callers can pass that view on instead.
                if (!planned[caller] && bits > 32)
                    width_costs[callee][reg].add(save_runs, transfer_issue(bits), transfer_bytes);
            }
        }
    }
    for (const auto index : order) {
        if (!planned[index] || calls_of[index].empty()) continue;
        const auto& body = managed.functions[index];
        auto& entity = entity_at(index);
        const auto& layout = interface(body.source);
        if (!layout) continue;
        const auto runs = entry_runs(index);
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        const auto bits = preserved_integer_bits(*abi, subtarget.integer_register_bits());
        unsigned issue = transfer_issue(bits);
        unsigned bytes = transfer_bytes;
        const bool sibling_exit = options.optimize_sibling_calls && calls_of[index].size() == 1 &&
            std::ranges::any_of(body.blocks, [&](const auto& block) {
                const auto& call = calls_of[index].front();
                return forwards_call_result(body, block, call.call,
                                            is_void(module, body.values[call.call.value].type));
            });
        // Preserving a register changed by a sibling may need a frame
        // to hold the register and the function's return address.
        if (sibling_exit) {
            const auto adjust = module.address_bits > 32 ? Instruction::Daddiu : Instruction::Addiu;
            issue += 2 * subtarget.instruction_cost(adjust).issue;
            bytes += 8;
            issue += transfer_issue(module.address_bits);
            bytes += transfer_bytes;
        }
        // A word view suffices for narrow live ranges. Price each wider
        // range as a caller split, in the same order as the kept colors.
        const auto& choice = choices[index];
        for (const auto& site : sites_of[index]) {
            for (std::size_t rank = 0; rank < choice.kept && rank < site.wide; ++rank)
                width_costs[index][choice.rank[rank]].add(site.frequency, transfer_issue(bits), transfer_bytes);
        }
        for (std::size_t reg = 0; reg < preserved_registers.size(); ++reg) {
            const auto name = preserved_registers[reg];
            const bool kept = planned_preserves(entity, name);
            const auto cost = kept ? width_costs[index][reg] : caller_costs[index][reg];
            if (cost.bytes == 0 || (kept && bits <= 32) ||
                bound[index].contains(std::string(name)) ||
                std::ranges::find(abi->reserved_registers, name) != abi->reserved_registers.end() ||
                layout_uses_register(*layout, name) ||
                std::ranges::find(entity.clobbers, name) != entity.clobbers.end()) continue;
            if (size_goal ? cost.bytes > bytes
                          : std::pair(cost.cycles, cost.bytes) > std::pair(runs * issue, std::uint64_t{bytes})) {
                if (kept) entity.dynamic_keep_full.emplace_back(name);
                else entity.dynamic_save_if_written.emplace_back(name);
            }
        }
    }

    // Price local writes independently of the MIR estimate of how many
    // registers a body will need. Allocation will check actual writes and
    // the paths on which their saves would execute.
    const bool pairs = paired_fprs(subtarget);
    using Runs = __uint128_t;
    std::vector<std::array<Runs, 64>> exposure(count);
    std::vector<Runs> incoming(count);
    std::vector<Runs> entries(count);
    std::vector<bool> inlined(count);
    for (const auto& body : managed.functions)
        for (const auto& site : body.inline_sites)
            if (auto found = indices.find(site.callee.value); found != indices.end())
                inlined[found->second] = true;
    for (auto pos = order.rbegin(); pos != order.rend(); ++pos) {
        const auto caller = *pos;
        const auto& body = managed.functions[caller];
        const auto& entity = entity_at(caller);
        const auto* record = mir::sample_record(managed, body, module);
        // After inlining, a standalone record can include calls now
        // counted in their new parent. Use the remaining direct edges
        // for that copy and scale its outgoing frequencies accordingly.
        const Runs runs = size_goal ? 1 : record && !inlined[caller]
            ? Runs{record->entries()} * branch_certain
            : incoming[caller] ? incoming[caller] : branch_certain;
        entries[caller] = runs;
        if (planned_callees[caller].empty() || entity.naked) continue;
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        if (!abi) continue;
        const auto frequency = size_goal ? std::vector<std::uint64_t>{}
            : mir::block_frequencies(managed, body, module, branch_certain);
        for (const auto callee : planned_callees[caller]) {
            const auto target = managed.functions[callee].source;
            std::array<Runs, 64> splits{};
            std::bitset<64> occupied;
            for (const auto& call : calls_of[caller]) {
                if (!call.returning) continue;
                const bool reaches = call.callee == target;
                const Runs visits = size_goal ? 1 :
                    runs * frequency[call.block.value] / frequency[body.entry.value];
                if (reaches) incoming[callee] += visits;
                // Low registers used for the caller's own live ranges
                // already cost an incoming save. If this call also needs
                // one of them, count a split at its block frequency.
                const auto charge = [&](unsigned id, unsigned rank, unsigned demand) {
                    if (rank >= demand) return;
                    occupied.set(id);
                    // A loop invariant can be stored before the loop.
                    // Only its reload is due on every iteration.
                    if (reaches) splits[id] += (visits + std::min(visits, runs)) / 2;
                };
                const auto found = call.callee ? indices.find(call.callee->value) : indices.end();
                const bool leaf = found != indices.end() && calls_of[found->second].empty();
                for (unsigned i = 0; i < preserved_registers.size(); ++i)
                    charge(gpr_id(preserved_registers[i])->value, i, spill_need(call, leaf));
                unsigned rank = 0;
                if (subtarget.has_feature(Feature::HardFloat)) {
                    for (unsigned i = 0; i < fpr_names.size(); i += pairs ? 2 : 1) {
                        if (!abi_clobbers(*abi, fpr_names[i], false))
                            charge(fpr_physical_base + i, rank++, call.floating);
                    }
                }
            }
            for (unsigned id = 0; id < exposure[callee].size(); ++id) {
                const bool fp = id >= fpr_physical_base;
                if (fp ? (!subtarget.has_feature(Feature::HardFloat) || (pairs && id % 2))
                       : (id < 16 || id >= 24)) continue;
                const auto name = fp ? fpr_name({id}) : gpr_name({id});
                const auto keeps = [&](std::string_view unit) {
                    return !abi_clobbers(*abi, unit, false) &&
                        (!planned[caller] || planned_preserves(entity, unit)) &&
                        std::ranges::find(entity.clobbers, unit) == entity.clobbers.end();
                };
                if (!keeps(name) || (fp && pairs && !keeps(fpr_name({id + 1})))) continue;
                exposure[callee][id] += occupied.test(id) ? splits[id] : runs;
            }
        }
    }
    for (const auto index : order) {
        if (!planned[index]) continue;
        auto& entity = entity_at(index);
        const auto& layout = interface(entity.id);
        if (!layout) continue;
        const auto* abi = managed_abi_model(module, entity, subtarget, options);
        const auto excluded_register = [&](std::string_view name) {
            return bound[index].contains(std::string(name)) ||
                register_reserved(subtarget.target(), options, *abi, name) ||
                layout_uses_register(*layout, name) ||
                std::ranges::find(entity.clobbers, name) != entity.clobbers.end();
        };
        for (unsigned id = 0; id < exposure[index].size(); ++id) {
            const auto cost = exposure[index][id];
            if (!cost) continue;
            const bool fp = id >= fpr_physical_base;
            const auto name = fp ? fpr_name({id}) : gpr_name({id});
            if (excluded_register(name) || (fp && pairs && excluded_register(fpr_name({id + 1}))))
                continue;
            if (planned_preserves(entity, name)) {
                // A leaf's nominally spare colors cost nothing in the
                // across-call estimate. Let allocation see a cheaper
                // caller save if local pressure uses one after all.
                if (!calls_of[index].empty() || cost >= entries[index]) continue;
                entity.dynamic_free.emplace_back(name);
            }
            const auto budget = std::min<Runs>(cost * branch_certain /
                std::max<Runs>(1, entries[index]), std::numeric_limits<std::uint64_t>::max());
            if (budget) entity.dynamic_save_budget.emplace_back(name, budget);
        }
    }
    return changed;
}

std::optional<mir::ManagedAssembly> incremental_managed_assembly(
    const TargetBackend& backend, mir::ManagedModule& managed, hir::Module& hir,
    const Subtarget& subtarget, const CompilerOptions& options, native::DebugInfo& debug,
    Diagnostics& diagnostics) {
    std::optional<FunctionCache> cache;
    if (native::cacheable_functions(backend, managed, hir, subtarget, options, diagnostics)) {
        cache.emplace(hir, subtarget, options);
        if (!cache->active()) return {};
    } else if (pic_model(subtarget, options) == PicModel::Pic ||
               !native::prints_functions_alone(managed, subtarget, options)) {
        // A far branch in PIC can need a GOT base, which changes other frames.
        return {};
    }
    const auto count = managed.functions.size();
    PrintedJobs jobs{backend, cache ? &*cache : nullptr, debug, std::vector<FunctionResult>(count),
                     std::vector<unsigned char>(count), std::vector<std::optional<machine::Function>>(count),
                     hazard_group(managed, subtarget)};
    DiagnosticBuffer buffer;
    Diagnostics local(diagnostics, buffer);
    try {
        MachineLowerer(managed, hir, subtarget, options, local, {}).run({}, &jobs);
    } catch (const UnmodeledCacheRead&) {
        return {};
    } catch (const RetryBranchBases&) {
        return {};
    }
    // The ordinary pipeline determines the order and suppression of messages.
    if (!buffer.empty()) return {};
    // A unit's pool users see the literals of those before them in module
    // order, as in ordinary emission. Their results are not kept.
    std::vector<std::size_t> pooled;
    machine::Module pool_module;
    mir::ManagedModule pool_bodies;
    for (std::size_t index = 0; index < count; ++index) {
        if (!jobs.pooled[index]) continue;
        pooled.push_back(index);
        pool_module.functions.push_back(std::move(*jobs.pooled[index]));
        pool_bodies.functions.push_back(managed.functions[index]);
        pool_bodies.definitions.insert(managed.functions[index].source.value);
    }
    if (!pooled.empty()) {
        auto emitted = native::finish_machine_pipeline(std::move(pool_module), backend, pool_bodies,
                                                       hir, subtarget, options, debug, local);
        if (!buffer.empty() || emitted.functions.size() != pooled.size()) return {};
        for (std::size_t i = 0; i < pooled.size(); ++i)
            jobs.functions[pooled[i]].assembly = std::move(emitted.functions[i]);
    }
    machine::Module empty;
    auto result = emit_managed_machine_assembly(empty, managed, hir, subtarget, options, diagnostics);
    for (auto& f : jobs.functions) {
        if (options.call_interfaces)
            publish_interface(f.interface, options.call_interfaces->functions[f.assembly.function.value]);
        result.functions.push_back(std::move(f.assembly));
    }
    if (cache) cache->report(jobs.hits);
    return result;
}

machine::Module lower_managed_machine(
    const mir::ManagedModule& managed, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    Diagnostics& diagnostics) {
    const auto lower = [&](const std::unordered_set<std::uint32_t>& branch_bases) {
        FunctionPlan frame_plan(subtarget);
        FunctionPlanner frame_lowering(managed, hir_module, subtarget, options, diagnostics, frame_plan);
        auto module = MachineLowerer(managed, hir_module, subtarget, options, diagnostics,
            [&](machine::Function& function) { return frame_lowering.lower_frame(function); }).run(branch_bases);
        if (diagnostics.errors() == 0) {
            FunctionPlan pinned_plan(subtarget);
            FunctionPlanner pinned_frames(managed, hir_module, subtarget, options, diagnostics, pinned_plan);
            std::vector<std::size_t> order(module.functions.size());
            std::iota(order.begin(), order.end(), 0);
            native::FunctionJobs(order).run(options.jobs, diagnostics,
                [&](std::size_t index, Diagnostics& local) {
                    auto& function = module.functions[index];
                    if (&local == &diagnostics && !hir_module.function(function.source).target_override) {
                        pinned_frames.select_final_frames_and_calls(function);
                    } else {
                        const auto& cpu = hir_module.function(function.source).processor(subtarget);
                        FunctionPlan plan(cpu);
                        FunctionPlanner planner(managed, hir_module, cpu, options, local, plan);
                        planner.select_final_frames_and_calls(function);
                    }
                });
        }
        return module;
    };
    std::unordered_set<std::uint32_t> bases;
    for (;;) {
        auto module = lower(bases);
        if (diagnostics.errors() || pic_model(subtarget, options) != PicModel::Pic) return module;
        // A far edge may be a leaf's first GOT read or require a reload
        // after a call. Include these resources in ordinary frame layout.
        MachineLowerer scheduler(managed, hir_module, subtarget, options, diagnostics, {});
        FunctionPlan plan(subtarget);
        FunctionPlanner probe(managed, hir_module, subtarget, options, diagnostics, plan);
        const auto needed = probe.probe_branch_bases(module, [&](auto& function, const auto& bound) {
            scheduler.schedule_bound_transfers(function, bound);
        });
        if (needed.empty() || diagnostics.errors()) return module;
        bases.insert(needed.begin(), needed.end());
    }
}

mir::ManagedAssembly emit_managed_machine_assembly(
    machine::Module& module, const mir::ManagedModule& managed,
    const hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, Diagnostics& diagnostics,
    native::DebugInfo* debug) {
    FunctionPlan plan(subtarget);
    return FunctionPlanner(managed, hir_module, subtarget, options, diagnostics, plan, debug)
        .run(module, [&](Diagnostics& local) -> BoundScheduler {
            return [&, diagnostics = &local](auto& function, const auto& bound) {
                const auto& cpu = hir_module.function(function.source).processor(subtarget);
                MachineLowerer scheduler(managed, hir_module, cpu, options, *diagnostics, {});
                scheduler.schedule_bound_transfers(function, bound);
            };
        });
}

PicModel pic_model(const Subtarget& subtarget, const CompilerOptions& options) {
    if (!subtarget.has_feature(Feature::AbiCalls) && !options.position_independent) {
        return PicModel::None;
    }
    return !subtarget.has_feature(Feature::Shared) && subtarget.abi_info().address_bits <= 32
               ? PicModel::Executable
               : PicModel::Pic;
}

ElfAbiTag elf_abi_tag(const AbiEntry& abi) {
    return abi.elf_abi_tag == "eabi32" ? ElfAbiTag::Eabi32
                                       : ElfAbiTag::Default;
}

native::MachineNames machine_names() {
    return {opcode_name, [](machine::PhysicalRegisterId id, machine::IntegerMode) {
                if (id == hi_storage) return std::string("hi");
                if (id == lo_storage) return std::string("lo");
                const auto gpr = gpr_name(id);
                return id == fcc0 ? std::string{"fcc0"} : std::string(gpr.empty() ? fpr_name(id) : gpr);
            }, mips_relocation_name};
}

} // namespace cross::mips
