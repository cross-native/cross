// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_vector_unit.hpp"
#include "common/floating_semantics.hpp"
#include "common/sample_profile.hpp"
#include "common/workers.hpp"
#include "middle/abi_value.hpp"
#include "middle/data_ir.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_build_support.hpp"
#include "middle/mir_call_fields.hpp"
#include "middle/mir_call_optimization.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_counters.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_if_conversion.hpp"
#include "middle/mir_indices.hpp"
#include "middle/mir_induction.hpp"
#include "middle/mir_invariant.hpp"
#include "middle/mir_loop_bases.hpp"
#include "middle/mir_loop_memory.hpp"
#include "middle/mir_loop_rotation.hpp"
#include "middle/mir_loop_vectorize.hpp"
#include "middle/mir_motion.hpp"
#include "middle/mir_mul_div.hpp"
#include "middle/mir_object_bounds.hpp"
#include "middle/mir_pass.hpp"
#include "middle/mir_peel.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_scan.hpp"
#include "middle/mir_share.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_slp_group.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "middle/mir_unroll.hpp"
#include "middle/mir_vector.hpp"
#include "middle/mir_vector_lowering.hpp"
#include "middle/mir_verify.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

// With CROSS_VERIFY_MIR=1 every pass is followed by the verifier, and the
// first one that leaves an invalid function is named.
static PassObserver pass_checks(const hir::Module& hir_module, Diagnostics& diagnostics) {
    const auto* verify = std::getenv("CROSS_VERIFY_MIR");
    if (!verify || std::string_view(verify) != "1") return {};
    return [&hir_module, &diagnostics](PassId pass, const ManagedFunction& function, const PassResult&) {
        if (diagnostics.errors() || verify_function(function, hir_module, diagnostics)) return;
        diagnostics.note(function.location, "after the pass '" + std::string(pass_name(pass)) + "'");
    };
}

void optimize_after_inlining(ManagedModule& module, hir::Module& hir_context,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             Diagnostics& diagnostics, const data::Module* data_module,
                             NativeTables* tables) {
    const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                           options.optimize_for == OptimizationGoal::MinimumSize;
    const auto checked = pass_checks(hir_context, diagnostics);

    // Use one name within a function for each string the ELF data
    // emitter already shares. Equal addresses can then meet at a join
    // and otherwise identical error exits can share their stores.
    if (size_goal && options.merge_constants && data_module && subtarget.object_format() == ObjectFormat::Elf) {
        using Key = std::tuple<std::uint32_t, std::uint32_t, std::string_view>;
        for (auto& function : module.functions) {
            std::map<Key, hir::ObjectId> strings;
            for (auto& value : function.values) {
                if (value.kind != ValueKind::GlobalAddress || !value.object) continue;
                const auto* object = data_module->find(*value.object);
                if (!object || !object->string_literal) continue;
                const auto& entity = hir_context.object(*value.object);
                const Key key{entity.unit_index, entity.type.value, *object->string_literal};
                value.object = strings.try_emplace(key, *value.object).first->second;
            }
        }
    }

    // Scalar cells are a source-language ownership device, not a mandate for
    // machine stack traffic. Promote eligible cells before the remaining SSA
    // passes so loops, the allocator, and target selection see their values.
    if (promotes_slots(options)) {
        FunctionPassManager promotion(options);
        if (options.register_allocation && options.tree_copy_prop)
            promotion.add(PassId::TailMerging, [&](ManagedFunction& function, FunctionAnalysisManager&) {
                return join_indirect_branches(function, hir_context, options)
                    ? PassResult::changed_cfg() : PassResult::unchanged();
            });
        promotion.add(
            PassId::PromoteScalarSlots,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                promote_scalar_slots(function, hir_context);
                return PassResult::changed_values();
            });
        std::optional<FitCache::Passes> reuse;
        if (module.fit_cache)
            reuse.emplace(*module.fit_cache, hir_context, nullptr, "promotion", !data_module);
        (void)promotion.run(module, checked, options.jobs, reuse ? &*reuse : nullptr);
    }
    if (options.object_bounds_trap)
        for (auto& function : module.functions)
            if (!module.settled(function) && decide_object_tests(function, hir_context, subtarget.target()))
                (void)fold_constant_branches(function);
    if (tables && size_goal && options.store_merging && options.tree_dce)
        for (auto& function : module.functions)
            if (!module.settled(function))
                copy_initializer_images(function, hir_context, tables->data, function.processor(subtarget), options);

    // Before widening, peeling or if-conversion hides the shift register.
    if (tables && options.optimize_crc)
        lower_crc_loops(module, hir_context, *tables, subtarget, options);
    std::optional<ConstantObjects> constant_objects;
    if (options.tree_ccp && data_module)
        constant_objects.emplace(hir_context, *data_module, options);
    if (constant_objects && options.whole_program && options.ipa_reference_addressable)
        fold_private_object_reads(module, hir_context, *constant_objects, subtarget.target());
    const auto bind_calls = [&](ManagedFunction& function) {
        const auto& cpu = function.processor(subtarget);
        return options.tree_ccp && has_indirect_calls(function) &&
            !bind_known_calls(function, hir_context, cpu.target(),
                              constant_objects ? &*constant_objects : nullptr).empty();
    };
    const auto propagate_constants = [&](ManagedFunction& function) {
        const auto& cpu = function.processor(subtarget);
        const auto fold = [&] {
            return fold_constants(function, hir_context, options.floating_environment,
                                  cpu.nan_encoding());
        };
        bool changed = fold();
        if (constant_objects && fold_constant_object_reads(
                                    function, hir_context, *constant_objects, cpu.target())) {
            (void)fold();
            changed = true;
        }
        return bind_calls(function) || changed;
    };
    const auto decide_constant_branches = [&](ManagedFunction& function) {
        if (options.tree_copy_prop) propagate_trivial_copies(function, hir_context);
        if (!options.tree_ccp) return;
        (void)propagate_constants(function);
        if (fold_constant_branches(function) && options.tree_copy_prop) {
            propagate_trivial_copies(function, hir_context);
            (void)propagate_constants(function);
        }
    };
    for (auto& function : module.functions) {
        const auto& cpu = function.processor(subtarget);
        if (module.settled(function) || !has_memory_intrinsics(function)) continue;
        // Inlining and slot promotion may have exposed a count or a base
        // address. Expand before the memory and loop passes price the result.
        decide_constant_branches(function);
        std::vector<sample::BlockCount> counts;
        if (module.sample_profile && !size_goal) {
            if (!sample_record(module, function, hir_context)) {
                // The sampling run never observed this function.
                counts.resize(function.blocks.size());
            } else {
                // The final numbering belongs to the finished MIR. Number
                // this sampling view without changing later passes' inputs.
                counts = sample_block_counts(module, function, hir_context, true);
            }
        }
        if (expand_memory_intrinsics(function, hir_context, cpu, options,
                                     MemoryExpansion::Codegen, counts))
            refresh_debug_bindings(function);
    }

    // Record copies move register-wide units instead of record values,
    // before the passes that forward and remove the units, and before any
    // pass forwards a record, which the order of their units relies on.
    if (options.tree_sra) {
        for (auto& function : module.functions) {
            const auto& cpu = function.processor(subtarget);
            if (module.settled(function)) continue;
            // Neither a constant choice nor a record that nothing reads
            // leaves one to join.
            if (joins_records(function, hir_context)) {
                decide_constant_branches(function);
                if (options.tree_cfg_cleanup) (void)merge_block_chains(function, ChainMerge::Returns);
                if (options.tree_dse) eliminate_dead_stores(function);
                if (options.tree_dce)
                    remove_dead_values(function, hir_context, options.floating_environment);
            }
            const bool copies = copy_records_by_units(function, module, hir_context, cpu, options);
            refresh_debug_bindings(function);
            if (copies && options.tree_fre) {
                const auto room = call_register_room(function, hir_context, cpu, options);
                (void)forward_memory_values(function, hir_context, cpu, nullptr,
                                            &room);
                refresh_debug_bindings(function);
            }
            const bool scalars = recover_scalar_slots(function, hir_context, cpu, options);
            if (scalarize_local_records(function, hir_context, cpu) || scalars) {
                refresh_debug_bindings(function);
                promote_scalar_slots(function, hir_context);
                refresh_debug_bindings(function);
            }
        }
    }
    const bool native = options.emit == EmitKind::Assembly || options.emit == EmitKind::Object ||
                        options.emit == EmitKind::Link;
    const bool lower_vectors = native && subtarget.target().select_vector &&
        std::ranges::any_of(hir_context.types, [](const auto& type) {
            return type.kind == hir::Type::Kind::Vector && !type.scalable;
        });
    // Integers wider than the target selects become pairs of halves at
    // every level, before the passes that optimize the halves.
    for (auto& function : module.functions) {
        const auto& cpu = function.processor(subtarget);
        if (module.settled(function)) continue;
        const auto float_expansion = cpu.target().software_float_expansion
            ? cpu.target().software_float_expansion(cpu, native) : SoftwareFloatExpansion::None;
        if (options.tree_ccp && cpu.selected_integer_bits() < 64) {
            FunctionAnalysisManager analyses(function);
            (void)simplify_relational_ranges(function, hir_context, analyses, cpu, options,
                                             RangeOperations::WideDivisions);
        }
        // Preserve reciprocal multiplication before word expansion hides
        // doubleword divisions from scalar strength reduction.
        if (cpu.selected_integer_bits() < 64 && options.div_by_constant) {
            (void)reduce_constant_divisions(function, hir_context, cpu, options,
                                             cpu.selected_integer_bits() + 1);
            refresh_debug_bindings(function);
        }
        if (native && cpu.target().expand_wide_integer_vector_lanes)
            expand_wide_vector_lanes(function, hir_context, cpu.target().data_layout.byte_order);
        if (lower_vectors)
            lower_fixed_vectors(function, hir_context, cpu, options);
        if (float_expansion != SoftwareFloatExpansion::None && (options.tree_ccp || options.tree_pre) &&
            std::ranges::any_of(function.values, [&](const ManagedValue& value) {
                return value.kind == ValueKind::Binary && floating_type(hir_context, value.type) &&
                       software_float_width(float_expansion, type_bits(hir_context, value.type));
            })) {
            if (options.tree_ccp) {
                (void)propagate_constants(function);
                fold_floating_identities(function, hir_context, options.floating_environment,
                                         cpu.nan_encoding());
            }
            if (options.tree_pre)
                distribute_floating_operations(function, module, hir_context, cpu, options);
            // A call of a routine no longer leaves a loop.
            if (options.move_loop_invariants) {
                const DominatorTree dominators(function);
                const LoopForest forest(function, dominators);
                (void)move_loop_invariants(function, module, hir_context, cpu, options, forest.canonical_loops());
            }
        }
    }

    // Collect uses after inlining and strength reduction. The routines join
    // their callers for expansion, but never the search for operations.
    if (native && resolved_bool(options, "f.share-operations"))
        share_operations(module, hir_context, subtarget, options, diagnostics);

    for (auto& function : module.functions) {
        if (module.settled(function)) continue;
        const auto& cpu = function.processor(subtarget);
        const auto float_expansion = cpu.target().software_float_expansion
            ? cpu.target().software_float_expansion(cpu, native) : SoftwareFloatExpansion::None;
        const bool software_float = float_expansion != SoftwareFloatExpansion::None &&
            expand_software_floating(function, hir_context, float_expansion, cpu, options, diagnostics);
        // Combine whole constants before splitting a wide add into halves and a carry,
        // and test a sign while one operation masks it. Operands that cancel are
        // harder to see in the halves; doublewords are common on word targets.
        if (options.tree_ccp) {
            if (cpu.selected_integer_bits() < 64)
                simplify_integer_operations(function, hir_context, cpu, options, size_goal);
            else
                fold_constant_additions(function, hir_context, cpu, options,
                                         cpu.selected_integer_bits() + 1);
            fold_sign_tests(function, hir_context);
        }
        (void)fold_constant_factors(function, hir_context, cpu, options, cpu.selected_integer_bits() + 1);
        // Keep wide reductions whole until the loop planner has seen
        // them. After expansion each update would be two phis and a carry.
        const auto word = cpu.selected_integer_bits();
        if (native && options.tree_loop_vectorize && options.optimize_for == OptimizationGoal::Speed &&
            word < 64 && preferred_vector_bits(cpu, options, false, 64) >= 128 &&
            std::ranges::any_of(function.values, [&](const auto& v) {
                return v.kind == ValueKind::Phi && integer_type(hir_context, v.type) &&
                       type_bits(hir_context, v.type) == 64;
            })) {
            auto trial = function;
            if (options.tree_ccp) {
                (void)fold_constants(trial, hir_context, options.floating_environment, cpu.nan_encoding());
                simplify_integer_operations(trial, hir_context, cpu, options, false);
            }
            decide_constant_branches(trial);
            if (options.tree_cfg_cleanup) (void)merge_block_chains(trial);
            if (options.tree_dce) remove_dead_values(trial, hir_context, options.floating_environment);
            FunctionAnalysisManager analyses(trial);
            if (vectorize_loop_maps(trial, hir_context, cpu, options,
                                    analyses.loops().canonical_loops(), analyses.uses(), module, true)) {
                (void)fold_constant_branches(trial);
                function = std::move(trial);
            }
        }
        (void)expand_wide_integers(function, hir_context, cpu, diagnostics, options, software_float);
        refresh_debug_bindings(function);
    }

    // A naked function has no frame: the scalar cells of its inlined
    // helpers and its dead temporaries disappear at every level.
    run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
        auto& function = module.functions[index];
        const auto& cpu = function.processor(subtarget);
        if (!hir_context.function(function.source).naked) return;
        if (cpu.target().instruction_model && cpu.target().instruction_model->fixed_operands)
            thread_boolean_phi_branches(function, module, hir_context, cpu, options);
        if (!options.tree_copy_prop) {
            promote_scalar_slots(function, hir_context);
            propagate_trivial_copies(function, hir_context);
        }
        if (!options.tree_ccp) {
            (void)fold_constants(function, hir_context,
                                 options.floating_environment,
                                 cpu.nan_encoding());
            simplify_integer_operations(function, hir_context, cpu, options, size_goal);
        }
        if (!options.tree_dce) {
            eliminate_dead_values(function, hir_context,
                                  options.floating_environment);
        }
    });

    // This is the one module pass in the early scalar pipeline: it reaches a
    // fixed point over the call graph and therefore intentionally brackets
    // the per-function pass managers.
    if (options.ipa_pure_const) {
        const auto removable = infer_removable_functions(module, hir_context, options);
        run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
            auto& function = module.functions[index];
            eliminate_dead_removable_calls(function, removable);
            refresh_debug_bindings(function);
        });
    }

    // What the calls of the group's functions may write and which pointers
    // they keep, for the memory passes of the pipeline.
    auto group_effects_table = [&] {
        if (!options.ipa_modref) return GroupEffects{};
        auto observation = module.fit_cache
            ? FitCache::Observation(*module.fit_cache, data_module ? "effects" : "cleanup-effects",
                                    module, hir_context)
            : FitCache::Observation{};
        return infer_group_effects(module, hir_context, subtarget.target(), options);
    }();
    const GroupEffects* group_effects = options.ipa_modref ? &group_effects_table : nullptr;

    const auto& hir_module = hir_context;
    BytePointers byte_pointers;
    if (options.tree_fre || options.tree_slsr) {
        std::set<std::uint32_t> spaces{0};
        for (const auto& type : hir_module.types) {
            if (type.kind == hir::Type::Kind::Pointer) spaces.insert(type.address_space);
        }
        const auto byte = *hir_module.builtin(BuiltinType::U8);
        for (const auto space : spaces)
            byte_pointers.emplace(space, hir_context.pointer_to(byte, space));
    }
    const auto number = [&](ManagedFunction& function) {
        const auto& cpu = function.processor(subtarget);
        eliminate_fully_redundant_expressions(function, hir_module, cpu, options, byte_pointers);
    };
    // Forwarded values can make later operations and tests constant.
    const auto forward_memory = [&](ManagedFunction& function) {
        const auto& cpu = function.processor(subtarget);
        const auto room = call_register_room(function, hir_module, cpu, options);
        if (!forward_memory_values(function, hir_module, cpu, group_effects, &room,
                                   &options.floating_environment)) return PassResult::unchanged();
        (void)bind_calls(function);
        return options.tree_ccp && propagate_constants(function) && fold_constant_branches(function)
            ? PassResult::changed_cfg() : PassResult::changed_values();
    };
    // They can also make operations and tests equal.
    const auto forward = [&](ManagedFunction& function) {
        const auto result = forward_memory(function);
        if (result.changed) number(function);
        return result;
    };

    FunctionPassManager pipeline(options);
    BorrowedFields borrowers;
    if (options.tree_sra && group_effects) {
        borrowers = borrowed_fields(module, hir_module, subtarget, *group_effects);
        pipeline.add(
            PassId::PromoteScalarSlots,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return promote_call_fields(function, module, hir_module, cpu, options,
                                           *group_effects, borrowers)
                    ? PassResult::changed_values() : PassResult::unchanged();
            });
    }
    if (options.tree_dse) {
        pipeline.add(
            PassId::DeadStoreElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                eliminate_dead_stores(function);
                (void)eliminate_overwritten_stores(function, hir_module, cpu.target(), group_effects);
                return PassResult::changed_values();
            });
    }
    if (options.tree_copy_prop) {
        pipeline.add(
            PassId::CopyPropagation,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                propagate_trivial_copies(function, hir_module);
                return PassResult::changed_values();
            });
    }
    if (options.tree_ccp) {
        const auto rounds = std::max(1U, options.ccp_rounds);
        for (unsigned round = 0; round < rounds; ++round) {
            pipeline.add(
                PassId::ConstantFolding,
                [&](ManagedFunction& function, FunctionAnalysisManager&) {
                    return propagate_constants(function) ? PassResult::changed_values()
                                                         : PassResult::unchanged();
                });
        }
        pipeline.add(
            PassId::IntegerSimplification,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                simplify_integer_operations(function, hir_module, cpu, options, size_goal);
                return PassResult::changed_values();
            });
        pipeline.add(
            PassId::BranchFolding,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool changed = fold_constant_branches(function);
                if (changed && options.tree_copy_prop) {
                    propagate_trivial_copies(function, hir_module);
                    // Removing an edge makes single-input PHIs constant.
                    (void)fold_constants(function, hir_module,
                                         options.floating_environment,
                                         cpu.nan_encoding());
                }
                return changed ? PassResult::changed_cfg()
                               : PassResult::unchanged();
            });
    }
    if (options.thread_jumps) {
        pipeline.add(
            PassId::BranchThreading,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool changed = thread_boolean_phi_branches(function, module, hir_module, cpu, options);
                if (changed && options.tree_copy_prop) {
                    propagate_trivial_copies(function, hir_module);
                }
                // A predecessor's phi that kept one value now branches on
                // a constant.
                if (changed) (void)fold_constant_branches(function);
                return changed ? PassResult::changed_cfg()
                               : PassResult::unchanged();
            });
    }
    // A diamond arm that reloads what its branch condition read is pure
    // once the load is forwarded, so forward memory before conditional
    // replacement and if-conversion as well, after value numbering has made
    // the arm's address the one the condition read.
    if (options.tree_fre) {
        pipeline.add(
            PassId::RedundantExpressionElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                step_integer_addresses(function, hir_module, cpu, byte_pointers, analyses.uses());
                eliminate_fully_redundant_expressions(
                    function, hir_module, cpu,
                    options, byte_pointers, options.ipa_pure_const ? &group_effects_table : nullptr);
                return PassResult::changed_values();
            });
        // Threading needs the shared predicates of identical tests.
        pipeline.add(
            PassId::MemoryValueForwarding,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                return forward(function);
            });
    }
    // An early return leaves an empty block before the rest, which hides that
    // both sides of its test return. The tests before may decide that one, and
    // a select between the values would no longer see them.
    if (options.tree_cfg_cleanup) {
        pipeline.add(PassId::ForwardingBlockElimination, [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const auto& cpu = function.processor(subtarget);
            if (!merge_block_chains(function, ChainMerge::Returns)) return PassResult::unchanged();
            if (options.thread_jumps && fold_decided_branches(function, module, hir_module, cpu, options)) {
                (void)fold_constant_branches(function);
                if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                (void)merge_block_chains(function, ChainMerge::Returns);
            }
            return PassResult::changed_cfg();
        });
    }
    if (options.tree_ccp) {
        pipeline.add(
            PassId::ConditionalReplacement,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                if (!replace_conditional_constants(function, hir_module, cpu, options, false))
                    return PassResult::unchanged();
                // The tests that it combined no longer count as readers.
                if (options.tree_dce) eliminate_dead_values(function, hir_module, options.floating_environment);
                return PassResult::changed_cfg();
            });
    }
    const auto* select_setting = find_resolved_option(options, "f.if-conversion");
    const bool explicit_if_conversion = select_setting &&
        (select_setting->origin == OptionOrigin::Profile ||
         select_setting->origin == OptionOrigin::CommandLine);
    const bool price_size_selects = size_goal && native &&
        !explicit_if_conversion && subtarget.target().cost_model.select_size_delta;
    const bool if_conversion = options.if_conversion &&
        (!size_goal || price_size_selects || explicit_if_conversion);
    if (if_conversion) {
        pipeline.add(
            PassId::IfConversion,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool changed = if_convert_diamonds(
                    function, module, hir_module, cpu, options, nullptr,
                    false, price_size_selects);
                if (changed && options.tree_copy_prop) {
                    propagate_trivial_copies(function, hir_module);
                }
                return changed ? PassResult::changed_cfg()
                               : PassResult::unchanged();
            });
        if (!price_size_selects) {
            pipeline.add(
                PassId::SelectFactoring,
                [](ManagedFunction& function, FunctionAnalysisManager&) {
                    factor_common_select_addends(function);
                    return PassResult::changed_values();
                });
        }
    }
    if ((!if_conversion || price_size_selects) && options.tree_reassoc) {
        pipeline.add(
            PassId::RangeTestCombining,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return combine_tests(function, hir_module, cpu,
                                     options, CombinedTests::Ranges)
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    const auto* switches = options.tree_switch_conversion || options.bit_tests ? tables : nullptr;
    if (options.ipa_vrp || switches) {
        // Expose the normalized call operands and return selects before
        // solving the group. Keep the seeds through the later range queries.
        std::optional<FitCache::Passes> prefix;
        if (module.fit_cache)
            prefix.emplace(*module.fit_cache, hir_module, group_effects, "scalar-prefix", !data_module, &borrowers);
        (void)pipeline.run(module, checked, options.jobs, prefix ? &*prefix : nullptr);
        pipeline = FunctionPassManager(options);
    }
    // A thread through the join may bypass its constant default input.
    // Build the tables serially while every incoming edge is still visible.
    if (switches) {
        convert_switches(module, hir_context, switches->data, subtarget, options, switches->costs);
        if (group_effects) {
            group_effects_table.named_objects.resize(hir_context.objects.size());
            group_effects_table.private_objects.resize(hir_context.objects.size());
        }
    }
    if (options.ipa_vrp) {
        seed_private_call_ranges(module, hir_module, options.jobs);
        pipeline.add(PassId::IntegerSimplification,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                if (!function.private_call_ranges ||
                    !fold_integer_ranges(function, hir_module, analyses.dominators(), options.tree_ccp))
                    return PassResult::unchanged();
                if (options.tree_ccp) {
                    (void)propagate_constants(function);
                    if (fold_constant_branches(function)) return PassResult::changed_cfg();
                }
                return PassResult::changed_values();
            });
    }
    // After if-conversion, so that only the branches selects do not replace
    // remain: value bounds decide some of them on every path to them, others
    // on the path from one edge.
    if (options.thread_jumps) {
        pipeline.add(
            PassId::BranchThreading,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                if (!thread_decided_branches(function, module, hir_module, cpu, options)) {
                    return PassResult::unchanged();
                }
                (void)fold_constant_branches(function);
                if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                return PassResult::changed_cfg();
            });
    }
    if (options.tree_ccp) {
        pipeline.add(PassId::IntegerSimplification,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                if (!simplify_relational_ranges(function, hir_module, analyses,
                                                cpu, options)) return PassResult::unchanged();
                if (!fold_constant_branches(function)) return PassResult::changed_values();
                if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                return PassResult::changed_cfg();
            });
    }
    // Once value bounds have decided the branches they can, two constants
    // that a branch chooses and that differ by a power of two become
    // arithmetic where the target branches to select, which LICM can hoist.
    if (options.tree_ccp) {
        pipeline.add(
            PassId::ConditionalReplacement,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return replace_conditional_constants(function, hir_module, cpu, options, true)
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    // Preserve complete diamonds until if-conversion has had the opportunity
    // to form semantic selects. Forwarding one empty arm first would turn a
    // diamond into a triangle and hide the target-independent conversion.
    // An arm of two blocks, which a decided branch leaves, hides it as well.
    if (options.tree_cfg_cleanup) {
        pipeline.add(
            PassId::ForwardingBlockElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const bool idle = options.tree_dce && remove_idle_code(function, hir_module, options);
                const bool forwarded = eliminate_forwarding_blocks(function) || idle;
                return merge_block_chains(function, ChainMerge::KeepLatches) || forwarded
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
        pipeline.add(
            PassId::LoopCanonicalization,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                const auto& loops = analyses.loops();
                const auto& dom = analyses.dominators();
                return canonicalize_loops(function, hir_module, cpu, options.floating_environment, loops, dom,
                                          options.move_loop_invariants &&
                                              options.optimize_for == OptimizationGoal::Speed)
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    if (options.tree_fre) {
        pipeline.add(
            PassId::RedundantExpressionElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                number(function);
                return PassResult::changed_values();
            });
        pipeline.add(
            PassId::MemoryValueForwarding,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                return forward_memory(function);
            });
    }
    // Forwarding leaves the stores whose every load it replaced.
    if (options.tree_dse && options.tree_fre) {
        pipeline.add(
            PassId::DeadStoreElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                eliminate_dead_stores(function);
                (void)eliminate_overwritten_stores(function, hir_module, cpu.target(), group_effects);
                return PassResult::changed_values();
            });
    }
    if (options.ivopts) {
        pipeline.add(
            PassId::InductionCoalescing,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                coalesce_equivalent_inductions(
                    function, hir_module,
                    analyses.loops().canonical_loops(), true,
                    options.optimize_for == OptimizationGoal::Size ||
                        options.optimize_for ==
                            OptimizationGoal::MinimumSize);
                return PassResult::changed_values();
            });
    }
    if (options.move_loop_invariants) {
        pipeline.add(
            PassId::LoopInvariantMotion,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                const bool cfg = move_loop_invariants(
                    function, module, hir_module, cpu, options,
                    analyses.loops().canonical_loops(), group_effects);
                if (options.ivopts && options.combine_addresses &&
                    options.optimize_for == OptimizationGoal::Speed) {
                    if (cfg) {
                        const DominatorTree dominators(function);
                        const LoopForest forest(function, dominators);
                        factor_loop_address_bases(
                            function, hir_module, cpu, options, forest, dominators);
                    } else {
                        factor_loop_address_bases(function, hir_module, cpu, options,
                                                  analyses.loops(), analyses.dominators());
                    }
                }
                return cfg ? PassResult::changed_cfg() : PassResult::changed_values();
            });
    }
    if ((options.bounds_trap || options.object_bounds_trap) && (options.tree_copy_prop || options.tree_ccp)) {
        pipeline.add(
            PassId::ArrayBounds,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                if (!optimize_array_bounds(function, hir_module, options))
                    return PassResult::unchanged();
                (void)merge_block_chains(function);
                if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                return PassResult::changed_cfg();
            });
    }
    // Two choices share an ordering comparison. With delayed branches,
    // the arms can already do useful work in the transfer slots.
    const bool order_pairs = options.compare_select_fusion && subtarget.target().cost_model.branch_words == 1;
    if (options.if_conversion && options.optimize_for == OptimizationGoal::Speed &&
        (order_pairs || subtarget.target().cost_model.conditional_branch)) {
        pipeline.add(PassId::IfConversion, [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
            const auto& cpu = function.processor(subtarget);
            const auto range_join = [&](const ManagedBlock& join) {
                if (!subtarget.target().cost_model.conditional_branch ||
                    join.predecessors.size() < 3 || !options.move_loop_invariants) return false;
                // A range join chooses a value or one of two constant bounds.
                // Its literals can be hoisted. Keep equality dispatch intact.
                return std::any_of(join.values.begin(), join.values.end(), [&](ValueId id) {
                    const auto& phi = function.values[id.value];
                    return phi.kind == ValueKind::Phi && phi.incoming.size() == 3 &&
                        std::count_if(phi.incoming.begin(), phi.incoming.end(), [&](const PhiIncoming& edge) {
                            return folded_integer_constant(function, hir_module, edge.value).has_value();
                        }) == 2;
                });
            };
            // Revisit the branches immediately above newly exposed joins.
            std::unordered_set<std::uint32_t> owners;
            for (const auto& join : function.blocks) {
                const auto* pair = order_pairs ? exchanged_pair(function, join) : nullptr;
                if (pair && (!integer_type(hir_module, pair->type) ||
                             !cpu.select_cost({type_bits(hir_module, pair->type)}))) continue;
                if ((!pair && !range_join(join)) || !analyses.loops().innermost_loop(join.id)) continue;
                const auto add_owner = [&](BlockId id) {
                    const auto& term = function.blocks[id.value].terminator;
                    if (term.kind != TerminatorKind::ConditionalBranch || !term.value) return;
                    const auto& test = function.values[term.value->value];
                    if (test.kind != ValueKind::Binary || !comparison(test.binary) ||
                        test.binary == BinaryOperation::Equal || test.binary == BinaryOperation::NotEqual) return;
                    if (pair) {
                        const auto x = pair->incoming[0].value;
                        const auto y = pair->incoming[1].value;
                        if (!(test.operands[0] == x && test.operands[1] == y) &&
                            !(test.operands[0] == y && test.operands[1] == x)) return;
                    }
                    owners.insert(id.value);
                };
                for (const auto pred : join.predecessors) {
                    const auto& arm = function.blocks[pred.value];
                    add_owner(pred);
                    if (!pair || arm.terminator.kind == TerminatorKind::Branch)
                        for (const auto owner : arm.predecessors) add_owner(owner);
                }
            }
            if (owners.empty() || !if_convert_diamonds(function, module, hir_module, cpu, options, &owners,
                                                        !options.if_conversion_limit_explicit))
                return PassResult::unchanged();
            if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
            return PassResult::changed_cfg();
        });
    }
    if (options.tree_loop_distribute_patterns) {
        pipeline.add_serial(
            PassId::ZeroScan,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                if (size_goal || hir_module.function(function.source).temperature == hir::FunctionTemperature::Cold)
                    return PassResult::unchanged();
                const auto& loops = analyses.loops().canonical_loops();
                if (loops.empty()) return PassResult::unchanged();
                const auto& uses = analyses.uses();
                const auto definitions = value_definition_blocks(function);
                bool changed = false;
                for (const auto& loop : loops) {
                    const auto scan = find_zero_scan(function, hir_module, loop, definitions, uses);
                    if (scan) changed |= widen_zero_scan(function, hir_context, cpu, options, *scan);
                }
                return changed ? PassResult::changed_cfg() : PassResult::unchanged();
            });
        pipeline.add_serial(
            PassId::LoopFill,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                const auto& loops = analyses.loops().canonical_loops();
                if (loops.empty() || !form_loop_fills(function, hir_context, cpu, options,
                                                       loops, analyses.uses()))
                    return PassResult::unchanged();
                (void)expand_memory_intrinsics(function, hir_context, cpu, options);
                propagate_trivial_copies(function, hir_module);
                (void)merge_block_chains(function);
                if (options.tree_ccp) (void)propagate_constants(function);
                return PassResult::changed_cfg();
            });
    }
    if (options.tree_loop_vectorize && if_conversion && !price_size_selects) {
        pipeline.add(
            PassId::IfConversion,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return if_convert_vectorizable_loops(function, module, hir_module,
                                                     cpu, options)
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    if (options.tree_loop_vectorize || options.tree_early_exit_vectorize) {
        pipeline.add_serial(
            PassId::MemoryVectorization,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                bool outputs = false;
                const auto vectors = !cpu.vector_widths().empty();
                if ((vectors || options.tree_early_exit_vectorize) && options.optimize_for == OptimizationGoal::Speed) {
                    while ((vectors && options.tree_loop_vectorize &&
                           (vectorize_interleaved_loops(function, hir_context, cpu, options,
                               analyses.loops().canonical_loops(), analyses.uses(), &module) ||
                           vectorize_output_loops(function, hir_context, cpu, options,
                               analyses.loops().canonical_loops(), analyses.dominators(), analyses.uses()))) ||
                           vectorize_loop_maps(function, hir_context, cpu, options,
                               analyses.loops().canonical_loops(), analyses.uses(), module)) {
                        // A constant count can rule out the scalar remainder.
                        (void)fold_constant_branches(function);
                        analyses.invalidate(PreservedAnalyses::none());
                        outputs = true;
                    }
                }
                return (options.tree_loop_vectorize && vectorize_memory_loops(function, hir_context, cpu,
                                               options, analyses.loops().canonical_loops())) || outputs
                    ? PassResult::changed_cfg() : PassResult::unchanged();
            });
    }
    // After vectorization, which keeps its loops, and before unrolling, which
    // would hide a loop's trip count. Folding then makes each pass's
    // induction values constant, and the later value numbering and memory
    // forwarding see the accesses at constant offsets.
    const bool packing = options.peel_loops && options.peel_limit &&
        options.tree_slp_vectorize && options.tree_ccp && options.tree_dce &&
        options.optimize_for == OptimizationGoal::Speed &&
        options.floating_environment.behavior == floating::ExceptionBehavior::Ignore;
    const auto* width = packing ? slp_width(subtarget) : nullptr;
    const auto pack_peels = [&](const ManagedFunction& f) {
        return packing && f.target_override ? slp_width(*f.target_override) : width;
    };
    const auto growth_entry_threshold =
        (options.peel_loops || options.unroll_loops) && options.optimize_for == OptimizationGoal::Speed
        ? sample_working_set_count(module, 990) : 0;
    const auto peel = [&, pack_peels](ManagedFunction& function, ScalarPeelPhase phase) {
        const auto& cpu = function.processor(subtarget);
        if (!peel_loops_completely(
                function, module, hir_module, cpu, options,
                constant_objects ? &*constant_objects : nullptr, byte_pointers,
                pack_peels(function), phase, growth_entry_threshold)) {
            return PassResult::unchanged();
        }
        if (options.tree_ccp) {
            // Code after the loop reads values of the last pass,
            // which folding visits later.
            for (unsigned round = 0;
                 round < std::max(1U, options.ccp_rounds); ++round) {
                bool folded = fold_constants(
                    function, hir_module, options.floating_environment,
                    cpu.nan_encoding());
                if (constant_objects &&
                    fold_constant_object_reads(function, hir_module,
                                               *constant_objects,
                                               cpu.target())) {
                    folded = true;
                }
                if (!folded) break;
            }
            simplify_integer_operations(function, hir_module, cpu, options, size_goal);
            (void)fold_constant_branches(function);
        }
        if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
        // The passes form one straight-line chain of blocks.
        (void)merge_block_chains(function);
        if (options.tree_ccp && options.tree_dce && options.optimize_for == OptimizationGoal::Speed &&
            fold_tested_joins(function, hir_module, cpu)) {
            (void)fold_constants(function, hir_module, options.floating_environment, cpu.nan_encoding());
            (void)fold_constant_branches(function);
        }
        return PassResult::changed_cfg();
    };
    if (options.peel_loops) {
        pipeline.add(PassId::CompleteLoopPeeling,
            [peel, pack_peels](ManagedFunction& function, FunctionAnalysisManager&) {
                return peel(function, pack_peels(function) ? ScalarPeelPhase::BeforePacking : ScalarPeelPhase::Only);
            });
    }
    if (packing && (width || std::ranges::any_of(module.functions, pack_peels))) {
        pipeline.add_serial(PassId::PackedLoopPeeling,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                if (!pack_peels(function)) return PassResult::unchanged();
                bool changed = false;
                for (;;) {
                    const auto& dominators = analyses.dominators();
                    const auto& forest = analyses.loops();
                    if (!peel_packed_loop(function, hir_context, cpu, options,
                            constant_objects ? &*constant_objects : nullptr,
                            byte_pointers, forest, dominators, native)) break;
                    analyses.invalidate(PreservedAnalyses::none());
                    changed = true;
                }
                return changed ? PassResult::changed_cfg() : PassResult::unchanged();
            });
        pipeline.add(PassId::CompleteLoopPeeling,
            [peel, pack_peels](ManagedFunction& function, FunctionAnalysisManager&) {
                return pack_peels(function) ? peel(function, ScalarPeelPhase::AfterPacking) : PassResult::unchanged();
            });
    }
    // Preserve vectorizable reductions before expanding scalar bodies. The
    // unroller then handles dependency-heavy scalar loops and vector cleanup
    // tails without hiding the canonical reduction shape from vectorization.
    if (options.unroll_loops) {
        pipeline.add(
            PassId::LoopUnrolling,
            [&, growth_entry_threshold](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                // Copies only cost a cold function its place in the cache,
                // and so they do one that the sampling run never observed.
                if (hir_module.function(function.source).temperature == hir::FunctionTemperature::Cold)
                    return PassResult::unchanged();
                const auto& forest = analyses.loops();
                if (!forest.canonical_loops().empty()) {
                    const auto& dominators = analyses.dominators();
                    const auto counts = sample_block_counts(module, function, hir_module);
                    if (module.sample_profile && counts.empty()) return PassResult::unchanged();
                    unroll_loops(function, hir_module, options, cpu, forest, dominators, counts,
                                 growth_entry_threshold);
                }
                return PassResult::changed_cfg();
            });
    }
    if (options.tree_reassoc) {
        pipeline.add(
            PassId::UnitRecurrenceReassociation,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                return reassociate_unit_recurrence_adds(
                           function, hir_module,
                           analyses.loops().canonical_loops(),
                           analyses.uses())
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
        pipeline.add(
            PassId::RecurrenceRebalancing,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                return rebalance_unsigned_add_recurrences(
                           function, hir_module, options, analyses.uses())
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    // Every level: the target lowers only the bit operations this leaves.
    // After value numbering and LICM have shared and hoisted the operations,
    // before the second rounds, which share and hoist their sequences.
    pipeline.add(
        PassId::BitOperationLowering,
        [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const auto& cpu = function.processor(subtarget);
            return lower_bit_operations(function, hir_module, cpu)
                ? PassResult::changed_values()
                : PassResult::unchanged();
        });
    // After vectorization, so loop shapes keep their divisions; before LICM,
    // which hoists a reciprocal's materialization, value numbering, which
    // shares the quotient of a division and a remainder, and SLSR, which
    // rewrites the remainder's constant multiply.
    if (options.div_by_constant) {
        pipeline.add(
            PassId::DivisionByConstant,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                // Unrolled digits and other constant divisors can acquire a
                // small dividend only after the loop has been expanded.
                const bool ranged = options.tree_ccp && simplify_relational_ranges(
                    function, hir_module, analyses, cpu, options,
                    RangeOperations::ConstantDivisions);
                const bool floating =
                    reduce_floating_divisions(function, hir_module);
                return reduce_constant_divisions(function, hir_module,
                                                 cpu, options) ||
                               floating || ranged
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    // Before loop-invariant motion, which can guard a loop whose header no
    // longer loads and move the loads that only its body reads.
    if (options.tree_pre) {
        pipeline.add(
            PassId::PartialRedundancyElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                bool changed = forward_indexed_phi_loads(function, module, hir_module, cpu, options);
                changed |= distribute_floating_operations(function, module, hir_module, cpu, options);
                return promote_loop_loads(function, module, hir_module, cpu, options,
                                          group_effects) || changed
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    if (options.move_loop_invariants) {
        pipeline.add(
            PassId::LoopInvariantMotion,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                return move_loop_invariants(
                           function, module, hir_module, cpu, options,
                           analyses.loops().canonical_loops(), group_effects)
                    ? PassResult::changed_cfg()
                    : PassResult::changed_values();
            });
    }
    // LICM can place equivalent constants and derived expressions from
    // distinct branch arms in one preheader. Run local value numbering again
    // there so size-oriented code does not reserve and save separate
    // registers for identical loop-invariant bounds.
    if (options.tree_fre) {
        pipeline.add(
            PassId::RedundantExpressionElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                number(function);
                return PassResult::changed_values();
            });
        // Peeled and unrolled copies access memory at constant offsets, and
        // the values that forwarding gives their loads may make operations
        // of different copies equal.
        pipeline.add(
            PassId::MemoryValueForwarding,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                return forward(function);
            });
    }
    // The copies of a store to one place overwrite each other.
    if (options.tree_dse) {
        pipeline.add(
            PassId::DeadStoreElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return eliminate_overwritten_stores(function, hir_module, cpu.target(), group_effects)
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    // After forwarding has made peeled loads of stored constants constant
    // leaves; invariant leaves then pack once in a loop's preheader.
    if (options.tree_slp_vectorize) {
        pipeline.add_serial(
            PassId::SlpVectorization,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                if (!vectorize_slp(function, hir_context, cpu, analyses.loops(), options, native)) {
                    return PassResult::unchanged();
                }
                if (options.move_loop_invariants &&
                    move_loop_invariants(function, module, hir_context, cpu, options,
                                         analyses.loops().canonical_loops(),
                                         group_effects)) {
                    return PassResult::changed_cfg();
                }
                return PassResult::changed_values();
            });
    }
    if (options.tree_ccp) {
        pipeline.add(
            PassId::IntegerSimplification,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                simplify_integer_operations(function, hir_module, cpu, options, size_goal);
                const auto indexed_displacement = cpu.target().cost_model.indexed_displacement;
                if (widen_index_additions(function, hir_module, options, cpu.selected_integer_bits(),
                                          indexed_displacement && indexed_displacement(1, 1)) &&
                    options.tree_fre) {
                    // The widened operand is often extended already.
                    eliminate_fully_redundant_expressions(
                        function, hir_module, cpu,
                        options, byte_pointers);
                }
                (void)fold_constant_factors(function, hir_module, cpu, options);
                if (options.tree_copy_prop) {
                    propagate_trivial_copies(function, hir_module);
                }
                return PassResult::changed_values();
            });
    }
    if (options.tree_slsr) {
        pipeline.add(
            PassId::StraightLineStrengthReduction,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                return reduce_constant_multiplications(
                           function, hir_module, cpu, options,
                           analyses.loops().canonical_loops(), analyses.uses())
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    if (options.tree_reassoc) {
        pipeline.add(
            PassId::RecurrenceRebalancing,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                return rebalance_recurrence_expressions(
                           function, hir_module, cpu, options,
                           analyses.loops().canonical_loops())
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    if (options.tree_bit_ccp) {
        pipeline.add_serial(
            PassId::BitwiseValueNarrowing,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return narrow_bitwise_values(
                           function, hir_context, cpu.target())
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    // Keep shift/or forms visible to loop and SLP vectorization. Scalar
    // survivors become target-independent rotates only after those passes,
    // and -fpeephole2 remains independent from -ftree-ccp.
    if (options.peephole2) {
        pipeline.add(
            PassId::BitwiseCanonicalization,
            [&](ManagedFunction& function,
                FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool moved = simplify_byte_moves(function, hir_module, cpu);
                if (!canonicalize_bitwise_operations(function, hir_module, cpu) && !moved)
                    return PassResult::unchanged();
                // What they replaced no longer counts as a reader.
                if (options.tree_dce) eliminate_dead_values(function, hir_module, options.floating_environment);
                return PassResult::changed_values();
            });
        pipeline.add(
            PassId::BitwiseCanonicalization,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool tests = fold_shifted_mask_tests(function, hir_module, cpu);
                return simplify_bit_moves(function, hir_module, cpu, options) || tests
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
        // Lowers the rotations that canonicalization formed on a target
        // without them.
        pipeline.add(
            PassId::BitOperationLowering,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return lower_bit_operations(function, hir_module, cpu)
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    // Simplification and loop transforms can expose equivalent recurrences
    // after the first induction pass. Canonicalize them while SSA IDs are
    // still sparse; final DCE performs the safe global compaction.
    if (options.ivopts) {
        pipeline.add(
            PassId::UnitInductionExitSelection,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                return select_unit_induction_exits(
                           function, hir_module,
                           analyses.loops().canonical_loops())
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
        pipeline.add(
            PassId::InductionCoalescing,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                coalesce_equivalent_inductions(
                    function, hir_module,
                    analyses.loops().canonical_loops(), false,
                    options.optimize_for == OptimizationGoal::Size ||
                        options.optimize_for ==
                            OptimizationGoal::MinimumSize);
                return PassResult::changed_values();
            });
        pipeline.add(
            PassId::AddressInductionStrengthReduction,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                const auto blocks = function.blocks.size();
                bool changed = rebase_fixed_columns(function, hir_module, analyses.loops(), cpu, byte_pointers);
                changed |= reduce_affine_address_inductions(
                    function, hir_module, cpu, options, analyses.loops(), byte_pointers);
                if (function.blocks.size() != blocks) return PassResult::changed_cfg();
                return changed ? PassResult::changed_values()
                               : PassResult::unchanged();
            });
        // After the address recurrences, which may leave an index that
        // only counts passes.
        pipeline.add(
            PassId::UnitInductionExitSelection,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                const auto blocks = function.blocks.size();
                if (!test_counters_for_equality(function, hir_module, cpu, options, analyses.loops()))
                    return PassResult::unchanged();
                return function.blocks.size() != blocks ? PassResult::changed_cfg() : PassResult::changed_values();
            });
        pipeline.add(
            PassId::UnitInductionExitSelection,
            [&](ManagedFunction& function,
                FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                // Flags of the subtraction tell zero, or a branch does.
                const auto& costs = cpu.target().cost_model;
                const bool down = count_passes_down(
                           function, hir_module, analyses.loops().canonical_loops(),
                           native && options.compare_branch_fusion &&
                               (costs.cheaper_zero_branch || !costs.equality_branch),
                           options.floating_environment);
                const bool walking = native &&
                    count_byte_walks(function, hir_module, cpu, options, analyses.loops());
                return walking ? PassResult::changed_cfg() :
                       down ? PassResult::changed_values() : PassResult::unchanged();
            });
    }
    // After vectorization and the induction passes, which match neighboring
    // elements by index; value numbering then shares their common address.
    if (options.tree_reassoc) {
        pipeline.add(
            PassId::AddressIndexSplitting,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                if (!split_constant_address_indices(function, hir_module,
                                                    options)) {
                    return PassResult::unchanged();
                }
                if (options.tree_fre) {
                    eliminate_fully_redundant_expressions(
                        function, hir_module, cpu,
                        options, byte_pointers);
                }
                // The indices it replaced no longer count as readers.
                if (options.tree_dce) eliminate_dead_values(function, hir_module, options.floating_environment);
                return PassResult::changed_values();
            });
    }
    // The first pass through a loop now has blocks of its own, whose values and
    // loads the code around it may know, and a load that every pass makes can
    // leave the loop.
    const auto settle_loops = [&](ManagedFunction& function, const Subtarget& cpu) {
        if (options.tree_fre) {
            number(function);
            (void)forward(function);
            if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
        }
        if (options.move_loop_invariants) {
            const DominatorTree dominators(function);
            const LoopForest forest(function, dominators);
            (void)move_loop_invariants(function, module, hir_module, cpu, options,
                                       forest.canonical_loops(), group_effects);
        }
    };
    // An exit that reads what the loop's test loaded knows it by its address.
    if (options.tree_loop_rotate) {
        pipeline.add(
            PassId::LoopRotation,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                // Every accepted copy serves a surviving exit read. Rebuild
                // loop information after each change, within the original
                // block budget just as for guarded rotation.
                bool changed = false;
                for (auto left = function.blocks.size(); left > 0; --left) {
                    if (!copy_loaded_loop_test(function, module, hir_module, cpu, options,
                                               byte_pointers, group_effects)) break;
                    changed = true;
                }
                if (!changed) return PassResult::unchanged();
                simplify_rotated_loop(function, hir_module, cpu, options, size_goal);
                settle_loops(function, cpu);
                return PassResult::changed_cfg();
            });
    }
    // After the address recurrences, which take the sums they can step.
    if (options.ivopts && !size_goal) {
        pipeline.add(
            PassId::AddressInductionStrengthReduction,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                if (!bias_loop_bases(function, module, hir_module, cpu, options, analyses.loops(), analyses.dominators()))
                    return PassResult::unchanged();
                if (options.tree_fre)
                    eliminate_fully_redundant_expressions(function, hir_module, cpu, options, byte_pointers);
                if (options.tree_dce) eliminate_dead_values(function, hir_module, options.floating_environment);
                return PassResult::changed_values();
            });
    }
    // After the address recurrences and splitting, which see the scaled
    // addresses that remain, outside loops or on indices they do not take.
    if (options.tree_slsr) {
        pipeline.add(
            PassId::StraightLineStrengthReduction,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool folded = fold_shifted_index_scales(
                    function, hir_module, cpu, options, byte_pointers);
                const bool expanded = expand_address_scales(
                    function, hir_module, cpu, options, byte_pointers);
                if (!folded && !expanded) return PassResult::unchanged();
                if (options.tree_fre) {
                    eliminate_fully_redundant_expressions(
                        function, hir_module, cpu,
                        options, byte_pointers);
                }
                return PassResult::changed_values();
            });
    }
    // Then the branches' common expressions, the address expansions among
    // them, move up one level per round, value numbering sharing each.
    if (options.code_hoisting && options.tree_fre) {
        pipeline.add(
            PassId::CodeHoisting,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                bool changed = false;
                for (unsigned round = 0; round < 8; ++round) {
                    if (!hoist_successor_expressions(function, hir_module, cpu,
                                                     options)) {
                        break;
                    }
                    eliminate_fully_redundant_expressions(
                        function, hir_module, cpu, options, byte_pointers);
                    changed = true;
                }
                return changed ? PassResult::changed_values() : PassResult::unchanged();
            });
    }
    // Keep canonical top-tested loops available to vectorization, unrolling,
    // LICM, and induction selection. Rotate only their surviving scalar CFGs
    // late, when a bottom test removes the repeated header transfer without
    // hiding those higher-level loop shapes.
    if (options.tree_loop_rotate || options.thread_jumps) {
        pipeline.add(
            PassId::LoopRotation,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                bool changed = false, sunk = false;
                if (options.tree_loop_rotate) {
                    const auto price = [&](const NaturalLoop& loop, std::span<const ValueId> guard,
                                           unsigned live_outs, unsigned carried_copies) {
                        return profitable_loop_rotation(function, module, hir_module, cpu, options,
                                                        loop, guard, live_outs, carried_copies);
                    };
                    sunk = sink_header_values(function, hir_module, options.floating_environment);
                    changed |= rotate_guarded_loops(function, hir_module, size_goal,
                                                    options.floating_environment, false, price);
                    if (changed) simplify_rotated_loop(function, hir_module, cpu, options, size_goal);
                }
                // A test in front of a loop decides others on the way around it.
                if (options.thread_jumps) {
                    const bool latches = options.thread_jumps_limit &&
                        thread_loop_latches(function, module, hir_module, cpu, options);
                    const bool decided = thread_decided_branches(function, module, hir_module, cpu, options);
                    if (decided) (void)fold_constant_branches(function);
                    if (latches || decided) {
                        if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                        if (options.tree_ccp) (void)propagate_constants(function);
                        if (options.tree_cfg_cleanup) (void)merge_block_chains(function);
                        changed = true;
                    }
                }
                if (!changed) return sunk ? PassResult::changed_values() : PassResult::unchanged();
                settle_loops(function, cpu);
                return PassResult::changed_cfg();
            });
    }
    // Rotation places the exits of guarded loops after their bodies, where
    // stores to fixed locations can leave for the exit edges.
    if (options.move_loop_invariants) {
        pipeline.add(
            PassId::LoopInvariantMotion,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const bool promoted = promote_loop_stores(module, function, hir_module,
                                                          cpu, options, group_effects);
                const bool sunk = sink_loop_stores(function, hir_module, cpu.target(),
                                                  options);
                return promoted || sunk ? PassResult::changed_cfg()
                                        : PassResult::unchanged();
            });
    }
    if (options.tree_ccp || options.finite_math_only || !options.signed_zeros) {
        pipeline.add(
            PassId::FloatingSimplification,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                const auto encoding = cpu.nan_encoding();
                if (options.tree_ccp) {
                    (void)fold_floating_signs(function, hir_module);
                    fold_floating_identities(function, hir_module, options.floating_environment, encoding);
                    // Rows of products are packed by now. A fused operation
                    // takes the product.
                    if (!floating_contraction(options)) reduce_floating_doublings(function, hir_module);
                }
                if (options.finite_math_only || !options.signed_zeros)
                    simplify_floating_math(function, hir_module, options, encoding);
                // The halves of 64-bit integers have joined by now.
                bool crossed = false;
                for (auto& value : function.values) crossed |= uncross_cast(value, function, hir_module);
                if (crossed && options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                return PassResult::changed_values();
            });
    }
    if (options.tree_cfg_cleanup) {
        pipeline.add(
            PassId::ForwardingBlockElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const bool idle = options.tree_dce && remove_idle_code(function, hir_module, options);
                return eliminate_forwarding_blocks(function) || idle
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    // The remaining load diamonds can now share a selected address.
    if (options.tree_sink && (if_conversion || size_goal)) {
        pipeline.add(PassId::CodeSinking, [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const auto& cpu = function.processor(subtarget);
            return sink_load_choices(function, module, hir_module, cpu, options, if_conversion,
                                     price_size_selects) ? PassResult::changed_cfg() : PassResult::unchanged();
        });
    }
    // Sink stores first so that a value only a moved store reads can follow it.
    if (options.tree_sink) {
        pipeline.add(
            PassId::CodeSinking,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return sink_partially_dead_stores(function, hir_module, cpu, options,
                                                  group_effects)
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
        pipeline.add(
            PassId::CodeSinking,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                return sink_code(function, hir_module, cpu.target(),
                                 options.floating_environment, group_effects)
                    ? PassResult::changed_values()
                    : PassResult::unchanged();
            });
    }
    if (options.tree_tail_merge &&
        (options.optimize_for == OptimizationGoal::Size ||
         options.optimize_for == OptimizationGoal::MinimumSize)) {
        pipeline.add(
            PassId::TailMerging,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                return sink_common_tails(function, hir_module, function.processor(subtarget), options, group_effects)
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }
    if (options.tree_dce) {
        pipeline.add(
            PassId::DeadCodeElimination,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                eliminate_dead_values(function, hir_module,
                                      options.floating_environment);
                if (!size_goal && options.tree_reassoc && options.tree_slsr &&
                    fold_affine_integer_chains(function, hir_module)) {
                    eliminate_dead_values(function, hir_module,
                                          options.floating_environment);
                }
                return PassResult::changed_values();
            });
    }

    if (options.thread_jumps && options.tree_dce && !size_goal) {
        pipeline.add(PassId::BranchThreading,
            [&](ManagedFunction& function, FunctionAnalysisManager&) {
                const auto& cpu = function.processor(subtarget);
                bool changed = false;
                while (thread_boolean_phi_branch_once(function, module, hir_module, cpu,
                                                      options, /*move_phis=*/true)) {
                    changed = true;
                    if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
                }
                if (!changed) return PassResult::unchanged();
                eliminate_dead_values(function, hir_module, options.floating_environment);
                if (options.tree_cfg_cleanup) (void)eliminate_forwarding_blocks(function);
                return PassResult::changed_cfg();
            });
    }

    // The paths that are apart since the loops changed shape can choose
    // constants or test bits of one word. Only now does nothing dead hide it.
    pipeline.add(PassId::BranchFolding,
        [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const auto& cpu = function.processor(subtarget);
            bool changed = false;
            if (options.thread_jumps && options.tree_copy_prop &&
                thread_boolean_phi_branches(function, module, hir_module, cpu, options)) {
                propagate_trivial_copies(function, hir_module);
                (void)fold_constant_branches(function);
                changed = true;
            }
            if (options.tree_ccp) changed |= replace_conditional_constants(function, hir_module, cpu, options, false);
            if (options.tree_reassoc)
                changed |= combine_tests(function, hir_module, cpu, options, CombinedTests::LateRanges);
            if (if_conversion && options.tree_reassoc)
                changed |= combine_tests(function, hir_module, cpu, options, CombinedTests::Bits);
            if (!changed) return PassResult::unchanged();
            if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
            if (options.tree_ccp) (void)propagate_constants(function);
            if (options.tree_dce) eliminate_dead_values(function, hir_module, options.floating_environment);
            if (options.tree_cfg_cleanup) (void)eliminate_forwarding_blocks(function);
            if (options.tree_sink && sink_code(function, hir_module, cpu.target(),
                                               options.floating_environment, group_effects) && options.tree_dce)
                eliminate_dead_values(function, hir_module, options.floating_environment);
            return PassResult::changed_cfg();
        });
    if (options.tree_cfg_cleanup) {
        pipeline.add(
            PassId::ForwardingBlockElimination,
            [&, native](ManagedFunction& function, FunctionAnalysisManager&) {
                // The serializers name a block after its one label.
                const bool merged = native && merge_label_entries(function);
                const bool idle = options.tree_dce && remove_idle_code(function, hir_module, options);
                const bool forwarded = eliminate_forwarding_blocks(function) || merged || idle;
                return merge_block_chains(function, ChainMerge::Tests) || forwarded
                    ? PassResult::changed_cfg()
                    : PassResult::unchanged();
            });
    }

    // Sinking stores can expose a counter carried through memory.
    if (options.tree_loop_distribute_patterns && options.optimize_for == OptimizationGoal::Speed &&
        (native || options.emit == EmitKind::LlvmTextDebug)) {
        pipeline.add(PassId::ShiftCount, [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
            const auto& cpu = function.processor(subtarget);
            const auto& loops = analyses.loops().canonical_loops();
            if (loops.empty() || !fold_shift_counts(function, hir_module, cpu, loops, analyses.uses()))
                return PassResult::unchanged();
            eliminate_unreachable_blocks(function);
            eliminate_dead_values(function, hir_module, options.floating_environment);
            if (options.tree_cfg_cleanup) (void)merge_block_chains(function);
            return PassResult::changed_cfg();
        });
    }

    if (native && options.compare_branch_fusion) {
        pipeline.add(PassId::BranchFolding,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                if (!split_joined_tests(function, hir_module, cpu, options.floating_environment, analyses))
                    return PassResult::unchanged();
                // Work for the second test alone can follow it.
                if (options.tree_sink && sink_code(function, hir_module, cpu.target(), options.floating_environment,
                                                   group_effects) && options.tree_dce)
                    eliminate_dead_values(function, hir_module, options.floating_environment);
                return PassResult::changed_cfg();
            });
        pipeline.add(PassId::BranchFolding,
            [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
                const auto& cpu = function.processor(subtarget);
                const bool repeated = repeat_comparisons(function, hir_module, cpu.target(),
                                                         options.floating_environment, analyses);
                if (repeated) {
                    if (options.tree_dce)
                        eliminate_dead_values(function, hir_module, options.floating_environment);
                    analyses.invalidate(PreservedAnalyses::none());
                }
                return expose_floating_branch_conditions(function, hir_module, analyses) || repeated
                    ? PassResult::changed_cfg() : PassResult::unchanged();
            });
    }
    if (native && options.tree_bit_ccp && options.tree_dce) {
        pipeline.add(PassId::BitwiseValueNarrowing, [&](ManagedFunction& function, FunctionAnalysisManager&) {
            if (!std::ranges::any_of(function.values, [&](const ManagedValue& v) {
                    if (v.kind != ValueKind::Cast ||
                        (v.cast != CastOperation::ZeroExtend && v.cast != CastOperation::SignExtend)) return false;
                    const auto& input = function.values[v.operands.front().value];
                    return input.kind == ValueKind::Phi ||
                           (input.kind == ValueKind::Cast && input.cast == CastOperation::Truncate);
                }) || !simplify_demanded_bits(function, hir_module, &function.processor(subtarget))) return PassResult::unchanged();
            eliminate_dead_values(function, hir_module, options.floating_environment);
            return PassResult::changed_values();
        });
    }
    if (native && options.tree_bit_ccp) {
        pipeline.add(PassId::BitwiseValueNarrowing, [&](ManagedFunction& function, FunctionAnalysisManager&) {
            return compare_high_words(function, hir_module, function.processor(subtarget))
                ? PassResult::changed_values() : PassResult::unchanged();
        });
    }
    if (native && options.peephole2) {
        pipeline.add(PassId::ShiftCount, [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const auto& cpu = function.processor(subtarget);
            if (!simplify_shift_counts(function, hir_module, cpu)) return PassResult::unchanged();
            if (options.tree_dce) eliminate_dead_values(function, hir_module, options.floating_environment);
            return PassResult::changed_values();
        });
    }
    if (native && options.tree_ccp) {
        pipeline.add(PassId::DynamicStack, [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const bool released = drop_final_releases(function);
            return bound_dynamic_allocations(function, hir_module) || released
                ? PassResult::changed_values() : PassResult::unchanged();
        });
    }
    // No later pass looks for a loop's latch, so it joins the body. With
    // delayed branches the backend chooses which latches do.
    if (native && options.tree_cfg_cleanup && subtarget.target().cost_model.branch_words == 1) {
        pipeline.add(PassId::ForwardingBlockElimination, [](ManagedFunction& function, FunctionAnalysisManager&) {
            return merge_block_chains(function) ? PassResult::changed_cfg() : PassResult::unchanged();
        });
    }

    std::optional<FitCache::Passes> reuse;
    if (module.fit_cache)
        reuse.emplace(*module.fit_cache, hir_module, group_effects,
                      options.ipa_vrp ? "scalar-ranges" : "scalar", !data_module, &borrowers);
    (void)pipeline.run(module, checked, options.jobs, reuse ? &*reuse : nullptr);
    if (options.ipa_vrp)
        for (auto& function : module.functions) function.private_call_ranges.reset();
    // Register allocation needs a path from the entry to every block.
    if (native)
        for (auto& function : module.functions)
            if (!module.settled(function) && (!options.tree_cfg_cleanup || !function.labels.empty()))
                eliminate_unreachable_blocks(function);

    if (native && options.store_merging) {
        for (auto& function : module.functions) {
            const auto& cpu = function.processor(subtarget);
            if (module.settled(function)) continue;
            const bool loads = options.tree_dce && merge_loads(function, hir_context, cpu, options);
            if (loads) eliminate_dead_values(function, hir_context, options.floating_environment);
            const bool stores = merge_stores(function, hir_context, cpu, options);
            if (stores && options.tree_dce)
                eliminate_dead_values(function, hir_context, options.floating_environment);
            if (loads || stores) refresh_debug_bindings(function);
        }
    }

    // Unrolling can expose a complete lane-by-lane fill after the
    // initial vector lowering pass.
    if (native && options.vector_combine && options.tree_dce) {
        for (auto& function : module.functions) {
            const auto& cpu = function.processor(subtarget);
            if (cpu.vector_widths().empty()) continue;
            const bool filled = combine_vector_fills(function, hir_context);
            const bool listed = combine_lane_lists(function, hir_context, cpu, options);
            if (!shift_bytes_in_words(function, hir_context, cpu) && !listed && !filled) continue;
            eliminate_dead_values(function, hir_context, options.floating_environment);
            refresh_debug_bindings(function);
        }
    }

    // Cost observations reuse the ordinary scalar passes. Only the
    // candidate gets the packs, independently of the scalar cache.
    if (native && size_goal && options.tree_slp_vectorize && module.allow_constant_store_packs &&
        subtarget.target().cost_model.constant_store_pack_saving) {
        for (auto& function : module.functions) {
            const auto& cpu = function.processor(subtarget);
            if (!vectorize_constant_stores_for_size(function, hir_context, cpu, options)) continue;
            module.has_constant_store_packs = true;
            if (options.tree_dce)
                eliminate_dead_values(function, hir_context, options.floating_environment);
            refresh_debug_bindings(function);
        }
    }
    const bool byte_vectors = preferred_vector_bits(subtarget, options, false, 8) >= 64;
    const auto packs_bytes = [&](const ManagedFunction& f) {
        return f.target_override ? preferred_vector_bits(*f.target_override, options, false, 8) >= 64 : byte_vectors;
    };
    if (byte_vectors || std::ranges::any_of(module.functions, packs_bytes)) {
        run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
            auto& function = module.functions[index];
            if (packs_bytes(function) && keep_packed_byte_division(function, hir_context, function.processor(subtarget)))
                refresh_debug_bindings(function);
        });
    }
    if (native && subtarget.target().select_vector && !subtarget.target().native_vector_widths.empty()) {
        if (constant_objects) fold_vector_objects(module, hir_context, subtarget, *constant_objects);
        for (auto& function : module.functions) {
            const auto& cpu = function.processor(subtarget);
            if (packed_vector_unit(cpu))
                lower_packed_vectors(function, hir_context, cpu, options);
        }
        place_vector_constants(module, hir_context, subtarget, options);
    }
    if (!options.tree_dce)
        for (auto& function : module.functions) compact_managed_values(function);
    module.record_effects = group_effects && options.tree_sra
        ? std::make_shared<GroupEffects>(std::move(group_effects_table)) : nullptr;
}

void optimize(ManagedModule& module, hir::Module& hir_context,
              const Subtarget& subtarget, const CompilerOptions& options,
              Diagnostics& diagnostics, const data::Module* data_module,
              const CallTransport& call_transport, InlineBudgetUsage* usage,
              NativeTables* tables) {
    inline_calls(module, hir_context, subtarget, options, diagnostics, data_module,
                 call_transport, usage);
    optimize_after_inlining(module, hir_context, subtarget, options, diagnostics, data_module, tables);
}

} // namespace cross::mir
