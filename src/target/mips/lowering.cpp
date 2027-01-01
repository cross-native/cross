// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/call_interfaces.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/function_jobs.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

void MachineLowerer::schedule_bound_transfers(machine::Function& function, const BoundSchedule& plan) {
    const auto source = std::ranges::find(managed_.functions, function.source,
                                          &mir::ManagedFunction::source);
    if (source == managed_.functions.end()) return;
    source_ = &*source;
    const auto& entity = hir_.function(function.source);
    naked_ = entity.naked;
    traps_in_place_ = trap_order(options_, entity);
    schedule_allocated_instructions(function, &plan);
}

machine::Module MachineLowerer::run(const std::unordered_set<std::uint32_t>& branch_bases,
                    PrintedJobs* printed) {
    const auto count = managed_.functions.size();
    LoweringGroup group(branch_bases);
    group.positions.resize(hir_.functions.size(), count);
    group.ranks.resize(hir_.functions.size(), count);
    group.summaries.resize(hir_.functions.size());
    group_ = &group;
    for (std::size_t index = 0; index < count; ++index)
        group.positions[managed_.functions[index].source.value] = index;
    if (options_.ipa_modref) {
        group.effects = mir::infer_group_effects(managed_, hir_, subtarget_.target(), options_);
    }
    for (const auto& function : managed_.functions) {
        for (const auto& value : function.values) {
            if (value.kind == mir::ValueKind::Call && value.callee) {
                group.called.insert(value.callee->value);
            }
        }
    }
    std::vector<std::size_t> order;
    order.reserve(managed_.functions.size());
    if (options_.ipa_ra && options_.private_abi) {
        std::vector<unsigned char> state(managed_.functions.size());
        std::function<void(std::size_t)> visit =
            [&](std::size_t index) {
                if (state[index] != 0) return;
                state[index] = 1;
                for (const auto& value :
                     managed_.functions[index].values) {
                    if (value.kind != mir::ValueKind::Call ||
                        !value.callee) {
                        continue;
                    }
                    const auto callee = group.positions[value.callee->value];
                    if (callee != count && state[callee] == 0) visit(callee);
                }
                state[index] = 2;
                order.push_back(index);
            };
        for (std::size_t index = 0; index < managed_.functions.size();
             ++index) {
            visit(index);
        }
    } else {
        for (std::size_t index = 0; index < managed_.functions.size();
             ++index) {
            order.push_back(index);
        }
    }

    const auto jobs = options_.print_machine_after.empty() ? options_.jobs : 1;
    native::FunctionJobs work(order);
    for (std::size_t rank = 0; rank < count; ++rank)
        group.ranks[managed_.functions[order[rank]].source.value] = rank;
    if (!printed && options_.call_interfaces) {
        for (const auto& function : managed_.functions)
            options_.call_interfaces->functions.try_emplace(function.source.value);
    }
    if (jobs != 1 && options_.ipa_ra && options_.private_abi) {
        for (const auto index : order) {
            for (const auto& value : managed_.functions[index].values) {
                if (value.kind != mir::ValueKind::Call || !value.callee ||
                    !private_clobbers(hir_.function(*value.callee))) continue;
                const auto callee = group.positions[value.callee->value];
                if (callee != count) work.depend(index, callee);
            }
        }
    }

    if (printed) {
        work.run(jobs, diagnostics_, [&](std::size_t index, Diagnostics& local) {
            print_function(index, group, *printed, local);
        });
        group_ = nullptr;
        return {};
    }

    std::vector<machine::Function> lowered(count);
    const auto lower = [&](std::size_t index, Diagnostics& diagnostics) {
        if (&diagnostics == &diagnostics_ && !managed_.functions[index].target_override) {
            lowered[index] = lower_function(managed_.functions[index]);
            return;
        }
        const auto& cpu = managed_.functions[index].processor(subtarget_);
        FunctionPlan frame_plan(cpu);
        FunctionPlanner frame_lowering(managed_, hir_, cpu, options_, diagnostics, frame_plan);
        MachineLowerer worker(managed_, hir_, cpu, options_, diagnostics,
            [&](machine::Function& function) { return frame_lowering.lower_frame(function); });
        worker.group_ = &group;
        lowered[index] = worker.lower_function(managed_.functions[index]);
    };
    if (jobs == 1 || count < 2) {
        work.run(1, diagnostics_, lower);
    } else {
        std::optional<native::CallInterfaces> original_interfaces;
        if (options_.call_interfaces) original_interfaces = *options_.call_interfaces;
        DiagnosticBuffer pending;
        Diagnostics local(diagnostics_, pending);
        work.run(jobs, local, lower);
        if (local.errors()) {
            // Allocation can stop once an earlier function diagnosed an
            // invalid ABI. Reproduce that diagnostic path in serial order.
            std::ranges::fill(group.summaries, std::nullopt);
            if (original_interfaces)
                *options_.call_interfaces = std::move(*original_interfaces);
            work.run(1, diagnostics_, lower);
        } else {
            pending.replay(diagnostics_);
        }
    }
    group_ = nullptr;
    return {std::move(lowered)};
}

void MachineLowerer::print_function(std::size_t index, LoweringGroup& group, PrintedJobs& jobs, Diagnostics& local) {
    const auto& body = managed_.functions[index];
    const auto& cpu = body.processor(subtarget_);
    const auto id = body.source.value;
    FunctionInputs inputs{body, hir_, cpu, options_,
                          group.effects ? &*group.effects : nullptr, group.called.contains(id),
                          mir::sample_block_counts(managed_, body, hir_), {}};
    for (const auto& v : body.values) {
        if (v.kind != mir::ValueKind::Call || !v.callee) continue;
        const auto callee = v.callee->value;
        auto [at, inserted] = inputs.callees.try_emplace(callee);
        if (inserted && group.ranks[callee] < group.ranks[id] &&
            private_clobbers(hir_.function(*v.callee)))
            at->second = group.summaries[callee];
    }
    auto trial = loop_load_pre_trial(body, inputs.effects);
    std::optional<FunctionInputs> trial_inputs;
    std::optional<native::FunctionKey> key;
    if (jobs.cache) key = jobs.cache->key(inputs);
    if (trial) {
        trial_inputs.emplace(FunctionInputs{*trial, hir_, cpu, options_,
            inputs.effects, inputs.called, mir::sample_block_counts(managed_, *trial, hir_),
            inputs.callees});
        if (key) {
            auto trial_key = jobs.cache->key(*trial_inputs);
            key->append(trial_key.bytes);
            key->functions.merge(trial_key.functions);
            key->objects.merge(trial_key.objects);
            key->labels.merge(trial_key.labels);
            key->signatures.merge(trial_key.signatures);
        }
    }
    const bool together = jobs.hazard_members.contains(id);
    const auto lower = [&](Diagnostics& fresh) -> std::optional<FunctionResult> {
            // Only this body is visible to frame planning and bound scheduling.
            mir::ManagedModule single;
            single.functions.push_back(body);
            single.definitions.insert(id);
            FunctionPlan plan(cpu);
            FunctionPlanner planner(single, inputs.hir, inputs.target, inputs.options, fresh, plan);
            MachineLowerer worker(single, inputs.hir, inputs.target, inputs.options, fresh,
                [&](machine::Function& function) { return planner.lower_frame(function); });
            worker.inputs_ = &inputs;
            auto function = worker.lower_function(single.functions.front(),
                                                  trial_inputs ? &*trial_inputs : nullptr);
            if (fresh.errors()) return {};
            FunctionPlan pinned(cpu);
            FunctionPlanner final_frames(single, inputs.hir, inputs.target, inputs.options, fresh, pinned);
            final_frames.select_final_frames_and_calls(function);
            if (pic_model(cpu, options_) == PicModel::Pic) {
                FunctionPlan probe_plan(cpu);
                FunctionPlanner probe(single, hir_, cpu, options_, fresh, probe_plan);
                MachineLowerer scheduler(single, hir_, cpu, options_, fresh, {});
                if (probe.requires_branch_base(function, [&](auto& candidate, const auto& bound) {
                        scheduler.schedule_bound_transfers(candidate, bound);
                    })) {
                    // A new GOT base can affect callee summaries and the
                    // following round's caller frames. Retry in group order.
                    throw RetryBranchBases{};
                }
                if (fresh.errors()) return {};
            }
            // Class hazard summaries need the actual incoming and
            // outgoing slots, which an isolated cache key cannot see.
            if (together) {
                jobs.pooled[index] = std::move(function);
                return FunctionResult{{}, std::move(worker.summary_), std::move(worker.allocated_interface_)};
            }
            std::optional<machine::Function> pooled;
            if (final_frames.shares_unit_literals(hir_.function(body.source))) pooled = function;
            machine::Module module;
            module.functions.push_back(std::move(function));
            auto assembly = native::finish_machine_pipeline(std::move(module), jobs.backend,
                single, inputs.hir, inputs.target, inputs.options, jobs.debug, fresh);
            if (fresh.errors()) return {};
            if (assembly.functions.size() != 1) throw UnmodeledCacheRead{};
            if (assembly.functions.front().unit_literals) jobs.pooled[index] = std::move(pooled);
            return FunctionResult{std::move(assembly.functions.front()), std::move(worker.summary_),
                                  std::move(worker.allocated_interface_)};
        };
    auto result = together || !key ? lower(local)
        : jobs.cache->evaluate(*key, hir_.function(body.source), local, jobs.hits[index], lower);
    if (result) {
        group.summaries[id] = result->summary;
        jobs.functions[index] = std::move(*result);
    }
}

const PrivateCallSummary* MachineLowerer::earlier_summary(const hir::Function& callee) const {
    if (inputs_) {
        const auto entry = inputs_->callees.find(callee.id.value);
        if (entry == inputs_->callees.end()) throw UnmodeledCacheRead{};
        return entry->second ? &*entry->second : nullptr;
    }
    if (!private_clobbers(callee) ||
        group_->ranks[callee.id.value] >= group_->ranks[source_->source.value]) return nullptr;
    const auto& summary = group_->summaries[callee.id.value];
    return summary ? &*summary : nullptr;
}

bool MachineLowerer::summarized(const hir::Function& entity) const {
    return detail::summarized(entity, pic_ != PicModel::None);
}

std::optional<mir::ManagedFunction> MachineLowerer::loop_load_pre_trial(
    const mir::ManagedFunction& source, const mir::GroupEffects* effects) const {
    if (!managed_.probe_functions.empty()) return std::nullopt;
    return mir::trial_loop_load_pre(source, hir_, subtarget_, options_, effects);
}

machine::Function MachineLowerer::lower_function(const mir::ManagedFunction& source,
                                 const FunctionInputs* trial_inputs) {
    std::optional<mir::ManagedFunction> trial;
    if (!inputs_) {
        const auto* effects = group_->effects ? &*group_->effects : nullptr;
        trial = loop_load_pre_trial(source, effects);
    }
    const auto* alternative = trial_inputs ? &trial_inputs->body : trial ? &*trial : nullptr;
    const auto lower = [&]() {
        if (!alternative) return lower_function_body(source);
        auto& summary = inputs_ ? summary_ : group_->summaries[source.source.value];
        if (!options_.print_machine_after.empty()) {
            // Diagnostics describe the winning pipeline once. Pricing must
            // not change when the user requests a machine pass listing.
            auto quiet = options_;
            quiet.print_machine_after.clear();
            DiagnosticBuffer pending;
            Diagnostics local(diagnostics_, pending);
            FunctionPlan plan(subtarget_);
            FunctionPlanner frames(managed_, hir_, subtarget_, quiet, local, plan);
            MachineLowerer probe(managed_, hir_, subtarget_, quiet, local,
                [&](machine::Function& f) { return frames.lower_frame(f); });
            probe.group_ = group_;
            auto saved = summary;
            const auto base = probe.lower_function_body(source);
            const bool use = pending.empty() &&
                probe.price_loop_load_pre(base, *alternative, nullptr).has_value();
            summary = std::move(saved);
            return lower_function_body(use ? *alternative : source);
        }
        auto baseline = lower_function_body(source);
        if (!diagnostics_.errors()) {
            auto saved = summary;
            if (auto chosen = price_loop_load_pre(baseline, *alternative, trial_inputs))
                return std::move(*chosen);
            summary = std::move(saved);
        }
        return baseline;
    };
    auto baseline = lower();
    if (inputs_) {
        allocated_interface_ = allocated_interface(baseline, summary_);
    } else if (options_.call_interfaces) {
        publish_interface(allocated_interface(baseline, group_->summaries[source.source.value]),
                          options_.call_interfaces->functions.at(source.source.value));
    }
    return baseline;
}

std::optional<machine::Function> MachineLowerer::price_loop_load_pre(
    const machine::Function& baseline, const mir::ManagedFunction& trial,
    const FunctionInputs* trial_inputs) {
    DiagnosticBuffer pending;
    Diagnostics local(diagnostics_, pending);
    FunctionPlan frame_plan(subtarget_);
    FunctionPlanner frames(managed_, hir_, subtarget_, options_, local, frame_plan);
    MachineLowerer worker(managed_, hir_, subtarget_, options_, local,
        [&](machine::Function& function) { return frames.lower_frame(function); });
    worker.group_ = group_;
    worker.inputs_ = trial_inputs;
    auto candidate = worker.lower_function_body(trial);

    const auto spills = [](const machine::Function& function) {
        return std::ranges::count_if(function.stack_slots, [](const machine::StackSlot& slot) {
            return !slot.elided && slot.kind == machine::StackSlotKind::Spill;
        });
    };
    if (!pending.empty() || spills(candidate) > spills(baseline) ||
        candidate.frame.local_size > baseline.frame.local_size ||
        std::ranges::any_of(candidate.callee_saved_registers, [&](auto saved) {
            return std::ranges::find(baseline.callee_saved_registers, saved) ==
                baseline.callee_saved_registers.end();
        })) return std::nullopt;

    // The pad either refreshes a shared latch or enters a read-only
    // cycle. Both alternatives use the original loop's edge frequencies.
    const auto& pad = trial.blocks.back();
    const auto destination = pad.terminator.successors.front();
    const bool entry_read = trial.blocks[destination.value].terminator.kind ==
                            mir::TerminatorKind::ConditionalBranch;
    const auto head = entry_read ? destination : trial.blocks[destination.value].terminator.successors.front();
    const mir::DominatorTree dom(trial);
    const mir::LoopForest forest(trial, dom);
    std::vector<unsigned char> region(trial.blocks.size());
    for (const auto& loop : forest.loops()) {
        if (loop.header == head)
            for (auto b : loop.blocks) region[b] = 1;
    }
    std::vector<mir::BlockId> pending_blocks{destination};
    if (entry_read) {
        for (auto p : trial.blocks[head.value].predecessors)
            if (region[p.value]) pending_blocks.push_back(p);
    }
    while (!pending_blocks.empty()) {
        const auto b = pending_blocks.back();
        pending_blocks.pop_back();
        if (b == pad.id || region[b.value] != 1) continue;
        region[b.value] = trial.blocks[b.value].terminator.successors.size() == 2 ? 3 : 2;
        if (b != head)
            for (auto pred : trial.blocks[b.value].predecessors) pending_blocks.push_back(pred);
    }
    // Reuse the original counts. Giving an edge block the source
    // position of the latch can otherwise reweight the entire loop.
    auto runs = native::estimated_block_frequencies(baseline, allocation_unit());
    const auto odds = native::estimated_edge_probabilities(baseline);
    std::uint64_t refreshes = 0;
    for (auto pred : pad.predecessors) {
        if (pred.value >= runs.size()) return {};
        // The baseline may already have a machine PHI edge to the latch.
        bool found = false;
        for (const auto& [to, probability] : odds[pred.value]) {
            const auto& next = baseline.blocks[to].successors;
            if (to != destination.value && (to < pad.id.value || next.size() != 1 ||
                                             next.front().value != destination.value))
                continue;
            refreshes += apply_branch_probability(runs[pred.value], probability);
            found = true;
        }
        if (!found) return {};
    }
    runs.resize(region.size());
    runs[pad.id.value] = refreshes;
    if (entry_read) {
        // The predecessor issues the read even on its bypass edge.
        // Also price the dedicated loop entry and any displaced slot work.
        region[pad.id.value] = 1;
        region[pad.predecessors.front().value] = 1;
    }
    const auto cost = [&](const machine::Function& function, bool split) {
        FunctionPlan plan(subtarget_);
        FunctionPlanner planner(managed_, hir_, subtarget_, options_, local, plan);
        const auto count = split ? region.size() : region.size() - 1;
        return planner.loop_load_pre_cost(function, std::span(region).first(count), runs, head.value,
                                          entry_read, [&](auto& body, const auto& bound) {
            worker.schedule_bound_transfers(body, bound);
        });
    };
    const auto before = cost(baseline, false);
    const auto after = cost(candidate, true);
    if (!pending.empty() || !before || !after || after->loop >= before->loop ||
        after->words > before->words || after->paths.size() != before->paths.size()) return {};
    for (const auto& [path, old] : before->paths) {
        const auto match = after->paths.find(path);
        if (match == after->paths.end() || match->second.second >= old.first) return {};
    }
    if (trial_inputs) summary_ = std::move(worker.summary_);
    return candidate;
}

machine::Function MachineLowerer::lower_function_body(const mir::ManagedFunction& source) {
    current_ = {};
    forwarded_results_.clear();
    source_ = &source;
    address_uses_ = mir::address_use_counts(source);
    const auto& entity = hir_.function(source.source);
    traps_in_place_ = trap_order(options_, entity);
    current_.source = source.source;
    current_.needs_branch_base = group_ && group_->branch_bases.contains(source.source.value);
    current_.source_entry = source.entry;
    current_.location = source.location;
    current_.symbol = entity.link_symbol;
    const auto* abi = managed_abi_model(hir_, entity, subtarget_, options_);
    current_.abi = abi ? abi->id : entity.abi;
    current_.entry = {source.entry.value};
    const auto* registered = abi_model(entity.abi);
    current_.frame.stack_alignment = registered
        ? registered->stack_alignment : subtarget_.abi_info().stack_alignment;
    if (abi && registered && abi != registered) {
        if (const auto layout = classify_managed_interface(hir_, entity, subtarget_, *abi)) {
            current_.frame.stack_alignment = interface_stack_alignment(*layout, *abi, registered);
        }
    }
    current_.frame.outgoing_argument_alignment =
        current_.frame.stack_alignment;
    current_.frame.has_frame_pointer = !entity.naked;
    naked_ = entity.naked;
    binds_data_base_ = naked_ && std::ranges::any_of(source.slots, [&](const mir::ManagedSlot& slot) {
        const auto id = slot.physical_location ? physical_register_id(*slot.physical_location) : std::nullopt;
        return id && data_base_register(*id);
    });
    record_captures_ = mir::record_result_captures(source);
    hard_slots_.clear();
    hard_units_.reset();
    hard_widths_.clear();
    find_exact_signs(source);
    create_registers(source);
    variadic_save_slot_.reset();
    create_stack_slots(source);
    check_hard_pairs(source);
    if (abi && !naked_) select_staging_registers(source, *abi);
    result_pointers_.clear();
    tail_input_pointers_.clear();
    aggregate_homes_.clear();
    argument_copies_.reset();
    record_carrier_.reset();
    scalar_result_home_.reset();
    for (const auto& slot : current_.stack_slots) {
        if (slot.spill_for && current_.virtual_register_classes[slot.spill_for->value] ==
                              machine::VirtualRegisterClass::Memory)
            aggregate_homes_.emplace(slot.spill_for->value, slot.id);
    }
    if (const auto layout = own_interface_layout(current_); layout && !layout->results.empty() &&
        layout->results.front().indirect) {
        for (const auto& piece : layout->results.front().pieces)
            result_pointers_.push_back(abi_temporary(piece.value_bits, false, source.location));
    }
    prepare_returned_cells(source);
    if (!naked_) {
        machine::share_frame_slots(
            current_, mir::slot_conflicts(source, hir_, options_.stack_reuse));
    }
    native::DebugBindingSelection debug(hir_, subtarget_.target(), options_, source, current_);
    debug_selection_ = debug.active() ? &debug : nullptr;
    lower_blocks(source);
    expose_indirect_phi_edges(current_);
    call_result_types_.clear();
    select_record_returns(entity);
    if (current_.frame.outgoing_argument_alignment > current_.frame.stack_alignment &&
        std::ranges::none_of(source.values, [](const mir::ManagedValue& value) {
            return value.kind == mir::ValueKind::DynamicAlloca || value.kind == mir::ValueKind::DynamicStackSave ||
                value.kind == mir::ValueKind::DynamicStackRestore;
        })) {
        current_.frame.cfa_anchor_register = find_frame_anchor(entity, true);
        current_.frame.realign_outgoing_arguments = current_.frame.cfa_anchor_register.has_value();
    }
    ManualCallSites manual_calls;
    select_call_arguments(manual_calls);
    select_call_results(manual_calls);
    const auto entry_copies = abi ? select_parameter_copies(entity, *abi) : 0;
    debug_selection_ = nullptr;
    const auto debug_layout = debug.active() ? own_interface_layout(current_) : std::nullopt;
    debug.finish(hir_, subtarget_.target(),
                 [&](mir::ValueId value) -> std::optional<machine::Register> {
                     if (value.value >= value_registers_.size() ||
                         !value_registers_[value.value])
                         return std::nullopt;
                     return reg(value);
                 }, [&](unsigned parameter, std::uint64_t bytes) -> std::optional<machine::Register> {
                     const auto* piece = native::debug_entry_piece(
                         debug_layout ? &debug_layout->call : nullptr, parameter, bytes);
                     if (!piece) return {};
                     const auto id = physical_register_id(piece->location.reg);
                     if (!id) return {};
                     return machine::Register::physical_register(
                         *id, machine::IntegerMode{piece->carrier_bits});
                 });
    for (const auto& label : source.labels) {
        current_.labels.push_back({label.label, {label.block.value}});
    }
    preserve_hilo(current_, entry_copies);
    select_frame_anchor(entity);
    odd_fpr_colors_ = permits_odd_fpr_colors(current_);
    current_.frame.elide_noreturn_saves = machine::can_elide_saves(options_, entity);
    current_.frame.elide_incoming_saves = abi_model(entity.abi)->no_caller ||
        (current_.frame.elide_noreturn_saves &&
         !mir::has_reachable_return(source) && !machine::may_return(current_));
    optimize_machine_function(entry_copies);
    return std::move(current_);
}

} // namespace detail

} // namespace cross::mips
