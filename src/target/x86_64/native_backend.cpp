// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/function_jobs.hpp"
#include "backend/native/machine_pass.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_vector_lowering.hpp"
#include "middle/naked.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/vector_forms.hpp"
#include "target/x86_64/vector_operations.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

enum class LoweringPass : std::uint16_t {
    HoistParameterCaptures,
    SplitWideRegisterPairs,
    WidenDwordHighProducts,
    FoldShiftedTruncations,
    PropagateCopiesInitial,
    FoldSplatConstants,
    FoldVectorQwordMultiplyImmediates,
    HoistVectorQwordMultiplyHighHalves,
    FoldVectorShiftImmediates,
    RecognizeVectorByteSwaps,
    HoistVectorByteSwapMasks,
    FuseVectorReductions,
    NarrowComparisons,
    ExtendConvertedIntegers,
    FoldNarrowLoads,
    SelectBinaryImmediates,
    CombineMachineImmediates,
    EliminateRedundantExpressions,
    EliminateRedundantLoadsEarly,
    FuseScalarDivisionResults,
    PropagateCopiesLate,
    FuseCompareSelects,
    FuseBorrowSelects,
    FuseCompareFloatSelects,
    FoldFloatSelectConstants,
    FoldInvertedMasks,
    FuseVectorSignSelects,
    FuseCompareBranches,
    HoistVectorComparisonSignMasks,
    FormDenseJumpTables,
    FoldMaskedZeroTests,
    FoldIndexedAddresses,
    EliminateRedundantLoadsLate,
    FoldScalarMemoryOperands,
    FoldFloatMemoryOperands,
    FoldVectorMemoryOperands,
    FoldVectorLaneMemory,
    FoldPromotedExtensions,
    EliminateDeadValues,
    LocalizeSymbolAddresses,
    MergeLinearBlocks,
    HoistLoopConstants,
    ScheduleBlockLayout,
    ScheduleAcrossBlocks,
    ScheduleBlocks,
    ClusterSharedCompareSelects,
    ReuseArithmeticFlags,
    SplitEntryParameters,
    SelectRematerialization,
    SelectCfaAnchor,
    SelectFixedScalarOperands,
    SelectOperandHomes,
    ResolveFixedScalarMemory,
    AllocateRegisters,
    EliminateIdentityCopies,
    FoldPhiFlagBranches,
    PreserveBoundaryContract,
    MaterializeCallSaves,
    MaterializeScalarSpills,
    MaterializeSimdOperands,
    FinalizeFrame,
};

const RegisterView* comparison_opmask(
    const Subtarget& subtarget, const CompilerOptions& options, AbiId id,
    const PreservedRegisterRanges& preserved) {
    const auto& abi = *abi_model(id);
    for (const auto& view : register_views()) {
        if (view.register_class == RegisterClass::mask &&
            view.encoding_number != 0 &&
            preserved[view.storage_id].begin == preserved[view.storage_id].end &&
            !register_reserved(subtarget.target(), options, abi, view.name))
            return &view;
    }
    return nullptr;
}

ParameterStoragePlan parameter_storage_plan(
    const hir::Module& hir_module, const hir::Function& entity, const CallLayout* layout);

} // namespace

machine::Module MachineLowerer::run(const mir::ManagedFunction* only) {
    if (only && only->target_override && only->target_override != &subtarget_)
        return MachineLowerer(managed_, hir_, manual_plans_, dynamic_plans_,
                              *only->target_override, options_, diagnostics_).run(only);
    if (only) {
        machine::Module result;
        if (auto body = lower_function(*only)) result.functions.push_back(std::move(*body));
        return result;
    }
    const auto jobs = options_.print_machine_after.empty() ? options_.jobs : 1;
    std::vector<std::optional<machine::Function>> lowered(managed_.functions.size());
    native::run_function_jobs(lowered.size(), jobs, diagnostics_,
        [&](std::size_t index, Diagnostics& local) {
            const auto& function = managed_.functions[index];
            if (&local == &diagnostics_ && !function.target_override) {
                lowered[index] = lower_function(function);
            } else {
                MachineLowerer worker(managed_, hir_, manual_plans_, dynamic_plans_,
                                      function.processor(subtarget_), options_, local);
                lowered[index] = worker.lower_function(function);
            }
        });
    machine::Module result;
    result.functions.reserve(lowered.size());
    for (auto& function : lowered)
        if (function) result.functions.push_back(std::move(*function));
    return result;
}

// Diagnoses the first value of an automatic interface that its ABI
// model cannot place. Manual interfaces and private dynamic plans place
// their values themselves.
bool MachineLowerer::placeable(const hir::FunctionSignature& signature,
               const std::vector<hir::TypeId>& argument_types,
               SourceLocation location, bool definition) {
    const auto* abi = abi_model(signature.abi);
    if (!abi) return true;
    std::vector<AbiValue> arguments;
    arguments.reserve(argument_types.size());
    for (std::size_t index = 0; index < argument_types.size(); ++index) {
        const bool direct = index >= signature.parameters.size() ||
            signature.parameters[index].mode == ParameterMode::In;
        arguments.push_back(abi_value_for(
            hir_, argument_types[index], *abi,
            direct ? ValueTransport::Direct
                   : ValueTransport::ByReference));
    }
    std::vector<AbiValue> results;
    if (!is_void(hir_, signature.result_type)) {
        results.push_back(abi_value_for(hir_, signature.result_type, *abi));
    }
    const auto classified = signature.variadic
        ? classify_variadic_signature(
              *abi, arguments, results, signature.parameters.size(),
              subtarget_.abi_features())
        : classify_signature(*abi, arguments, results,
                             subtarget_.abi_features());
    if (classified) return true;
    const auto index = classified.error_value;
    std::string value = "the result";
    auto type = signature.result_type;
    if (!classified.error_in_results) {
        type = argument_types[index];
        if (definition) {
            location = signature.parameters[index].location;
            value = "parameter '" + signature.parameters[index].name + "'";
        } else {
            value = "argument " + std::to_string(index + 1);
        }
    }
    diagnostics_.error(location, "ABI '" + abi->canonical_name +
                                     "' cannot place " + value +
                                     " of type '" +
                                     hir::type_name(hir_, type) + "'");
    return false;
}

bool MachineLowerer::interfaces_placeable(const mir::ManagedFunction& source) {
    const auto& entity = hir_.function(source.source);
    bool valid = true;
    if (!manual_plans_.find(entity.id) && !dynamic_plans_.find(entity.id)) {
        const auto signature =
            hir::call_signature(hir_, entity.id, std::nullopt);
        std::vector<hir::TypeId> types;
        for (const auto& parameter : signature->parameters) {
            types.push_back(parameter.type);
        }
        valid = placeable(*signature, types, entity.location, true);
    }
    for (const auto& value : source.values) {
        if (value.kind != mir::ValueKind::Call ||
            (value.callee && dynamic_plans_.find(*value.callee))) {
            continue;
        }
        const auto signature =
            hir::call_signature(hir_, value.callee, value.call_signature);
        if (!signature || (!signature->variadic &&
            manual_plans_.find(value.callee, value.call_signature))) continue;
        std::vector<hir::TypeId> types;
        for (const auto& argument : value.call_arguments) {
            types.push_back(argument.type);
        }
        valid = placeable(*signature, types, value.location, false) &&
                valid;
    }
    return valid;
}

std::optional<machine::Function> MachineLowerer::lower_function(const mir::ManagedFunction& original) {
    auto narrowed = options_.machine_combine
        ? mir::narrow_vector_expressions(original, hir_, 16) : std::nullopt;
    if (narrowed && options_.vector_combine)
        (void)mir::combine_vector_fills(*narrowed, hir_);
    const auto& source = narrowed ? *narrowed : original;
    current_ = {};
    shared_gpr_ranges_.clear();
    software_float_returns_.clear();
    source_ = &source;
    constant_lanes_.clear();
    priced_permutations_ = false;
    resident_permutations_.clear();
    address_uses_ = mir::address_use_counts(source);
    if (std::ranges::any_of(source.values, [&](const mir::ManagedValue& value) {
            const auto& t = hir_.type(value.type);
            return t.kind == hir::Type::Kind::Builtin && t.builtin == BuiltinType::F128;
        })) {
        for (const auto& block : source.blocks) {
            const auto& term = block.terminator;
            if (term.kind != mir::TerminatorKind::Return || !term.value) continue;
            const auto& result = hir_.type(source.values[term.value->value].type);
            if (result.kind == hir::Type::Kind::Builtin &&
                (result.builtin == BuiltinType::I128 || result.builtin == BuiltinType::U128))
                software_float_returns_.insert(term.value->value);
        }
    }
    if (!interfaces_placeable(source)) return std::nullopt;
    const auto& entity = hir_.function(source.source);
    local_packs_.clear();
    narrow_conversions_.clear();
    std::optional<mir::UseLists> word_uses;
    std::unordered_set<std::uint32_t> word_loads;
    const auto unsupported_vector = std::find_if(
        source.values.begin(), source.values.end(),
        [&](const mir::ManagedValue& value) {
            if (!is_vector(hir_, value.type)) return false;
            const auto bits = type_bits(hir_, value.type);
            if (value.kind == mir::ValueKind::Cast && value.cast == mir::CastOperation::FloatToSignedInteger) {
                if (!word_uses) word_uses.emplace(source);
                if (narrow_conversion(value.id, *word_uses)) narrow_conversions_.insert(value.id.value);
            }
            if (bits == 256 && value.kind == mir::ValueKind::Intrinsic && options_.machine_combine &&
                value.intrinsic >= mir::IntrinsicOperation::TruncateLanes &&
                value.intrinsic <= mir::IntrinsicOperation::RoundShiftNarrow) {
                if (!word_uses) word_uses.emplace(source);
                local_pack(value, *word_uses);
            }
            if (selected_vector_width(bits)) return false;
            // A narrow input lives in the low half of an XMM
            // register. Every user must consume it by widening.
            using K = mir::ValueKind;
            const auto lanes = hir_.type(value.type).lanes;
            const bool load = value.kind == K::PointerLoad || value.kind == K::IndexedLoad ||
                              value.kind == K::Load || value.kind == K::GlobalLoad;
            // Non-register parameters, call results and their staging
            // loads travel as records. Arithmetic was split in MIR.
            const bool transfer = value.kind == K::Parameter || value.kind == K::Call || load;
            if (options_.optimize_for != OptimizationGoal::Speed || bits != 64 ||
                (lanes != 2 && lanes != 4 && lanes != 8) || (!load && !word_half(value))) return !transfer;
            if (!word_uses) word_uses.emplace(source);
            const auto& users = word_uses->uses(value.id);
            if (users.empty() || !std::ranges::all_of(users, [&](const mir::ValueUse& use) {
                if (!use.user) return false;
                const auto& cast = source.values[use.user->value];
                const auto& to = hir_.type(cast.type);
                return cast.kind == mir::ValueKind::Cast && (cast.cast == mir::CastOperation::SignExtend ||
                       cast.cast == mir::CastOperation::ZeroExtend) && to.kind == hir::Type::Kind::Vector &&
                       to.lanes == lanes && to.element &&
                       (type_bits(hir_, *to.element) == 128 / lanes ||
                        (lanes == 8 && type_bits(hir_, *to.element) == 32 &&
                         subtarget_.has_feature(Feature::Avx2) && preferred_vector_width(options_) >= 256));
            })) return !transfer;
            word_loads.insert(value.id.value);
            return false;
        });
    if (unsupported_vector != source.values.end()) {
        diagnostics_.error(
            unsupported_vector->location,
            "x86-64 native lowering supports only 128-, 256-, or 512-bit "
            "fixed-vector values (got " +
                std::to_string(type_bits(hir_, unsupported_vector->type)) +
                " bits)");
        return std::nullopt;
    }
    current_.source = source.source;
    current_.target_override = source.target_override;
    current_.source_entry = source.entry;
    current_.location = source.location;
    current_.symbol = entity.link_symbol;
    current_.abi = entity.abi;
    temps_.select(current_, subtarget_, options_);
    comparison_mask_ = subtarget_.has_feature(Feature::Avx512f)
        ? comparison_opmask(subtarget_, options_, current_.abi,
                            dynamic_plans_.preserved_ranges(hir_, entity.id))
        : nullptr;
    current_.entry = {source.entry.value};
    current_.frame.elide_noreturn_saves = machine::can_elide_saves(options_, entity) &&
        !manual_plans_.find(entity.id);
    current_.frame.elide_incoming_saves = abi_model(entity.abi)->no_caller ||
        (current_.frame.elide_noreturn_saves &&
         !mir::has_reachable_return(source));
    promoted_.clear();
    implied_masks_.clear();
    tail_input_homes_.clear();
    own_layout_ = entity.variadic ||
        (!manual_plans_.find(entity.id) && !dynamic_plans_.find(entity.id))
        ? stable_function_layout(hir_, entity, subtarget_) : std::nullopt;
    const auto manual_layout = !entry_arguments() && manual_plans_.find(entity.id)
        ? stable_function_layout(hir_, entity, subtarget_) : std::nullopt;
    parameter_storage_ = parameter_storage_plan(hir_, entity,
        manual_layout ? &manual_layout->call : entry_arguments());
    explicit_entry_ = explicit_entry();
    dynamic_stack_ = std::any_of(source.values.begin(), source.values.end(),
        [](const mir::ManagedValue& value) {
            return value.kind == mir::ValueKind::DynamicStackSave ||
                   value.kind == mir::ValueKind::DynamicAlloca ||
                   value.kind == mir::ValueKind::DynamicStackRestore;
        });
    create_registers(source, word_loads);
    create_stack_slots(source);
    hard_register_boundaries_ = std::any_of(
        current_.stack_slots.begin(), current_.stack_slots.end(),
        [](const machine::StackSlot& slot) { return slot.hard_register.has_value(); });
    if (!entity.naked) {
        machine::share_frame_slots(current_, mir::slot_conflicts(source, hir_, options_.stack_reuse));
    }
    native::DebugBindingSelection debug(hir_, subtarget_.target(), options_, source, current_);
    debug_selection_ = debug.active() ? &debug : nullptr;
    lower_blocks(source);
    if (!entity.naked) select_manual_boundaries();
    debug_selection_ = nullptr;
    debug.finish(hir_, subtarget_.target(),
                 [&](mir::ValueId value) -> std::optional<machine::Register> {
                     if (value.value >= value_registers_.size() ||
                         !value_registers_[value.value])
                         return std::nullopt;
                     return reg(value);
                 }, [&](unsigned parameter, std::uint64_t bytes) -> std::optional<machine::Register> {
                     const auto* piece = native::debug_entry_piece(entry_arguments(), parameter, bytes);
                     if (!piece) return {};
                     return piece_endpoint(*piece, piece_mode(*piece));
                 });
    for (const auto& label : source.labels) {
        current_.labels.push_back(
            {label.label, {label.block.value}});
    }

    if (entity.naked) {
        const auto held = mir::naked_exit_registers(source, subtarget_.target());
        for (const auto& block : source.blocks) {
            const auto keep = [&](std::string_view name) {
                const auto* view = find_register_view(name);
                if (view->register_class == RegisterClass::integer || view->register_class == RegisterClass::simd)
                    current_.blocks[block.id.value].instructions.back().uses.push_back(
                        machine::Register::physical_register({view->storage_id}, {view->bits}));
            };
            for (const auto name : held[block.id.value]) keep(name);
            const auto& end = block.terminator;
            if (!end.successors.empty() || !end.value) continue;
            // A function that the body jumps to reads its arguments.
            const auto& address = source.values[end.value->value];
            if (address.kind == mir::ValueKind::FunctionAddress)
                for (const auto& name : naked_interface(hir_, subtarget_, hir_.function(*address.callee)).registers)
                    if (name) keep(*name);
        }
        propagate_machine_copies();
        select_binary_immediates();
        fold_constant_index_addresses(native::DenseSet(current_.virtual_registers.size()));
        fuse_compare_branches();
        eliminate_dead_machine_values();
        select_fixed_scalar_operands();
        allocate_naked();
        return std::move(current_);
    }

    native::MachineFunctionPassManager passes;
    using PassMethod = void (MachineLowerer::*)();
    const auto add = [&](LoweringPass id, native::MachineStage stage,
                         std::string_view name, PassMethod method) {
        passes.add(
            {{id}, stage, name, id == LoweringPass::AllocateRegisters},
            [this, method](machine::Function&) {
                (this->*method)();
                return true;
            });
    };
    using Stage = native::MachineStage;
    add(LoweringPass::HoistParameterCaptures, Stage::Legalization,
        "hoist-parameter-captures",
        &MachineLowerer::hoist_parameter_captures);
    add(LoweringPass::PropagateCopiesInitial, Stage::Canonicalization,
        "propagate-copies", &MachineLowerer::propagate_machine_copies);
    add(LoweringPass::FoldSplatConstants, Stage::InstructionCombining,
        "fold-splat-constants", &MachineLowerer::fold_splat_constants);
    add(LoweringPass::FoldVectorQwordMultiplyImmediates,
        Stage::InstructionCombining, "fold-vector-multiply-immediates",
        &MachineLowerer::fold_vector_qword_multiply_immediates);
    add(LoweringPass::HoistVectorQwordMultiplyHighHalves,
        Stage::InstructionCombining, "hoist-vector-multiply-halves",
        &MachineLowerer::hoist_vector_qword_multiply_high_halves);
    add(LoweringPass::FoldVectorShiftImmediates,
        Stage::InstructionCombining, "fold-vector-shift-immediates",
        &MachineLowerer::fold_vector_shift_immediates);
    add(LoweringPass::RecognizeVectorByteSwaps,
        Stage::InstructionCombining, "recognize-vector-byte-swaps",
        &MachineLowerer::recognize_vector_byte_swaps);
    add(LoweringPass::HoistVectorByteSwapMasks,
        Stage::InstructionCombining, "hoist-vector-byte-swap-masks",
        &MachineLowerer::hoist_vector_byte_swap_masks);
    add(LoweringPass::FuseVectorReductions, Stage::InstructionCombining,
        "fuse-vector-reductions",
        &MachineLowerer::fuse_vector_reductions);
    add(LoweringPass::ExtendConvertedIntegers,
        Stage::InstructionCombining, "extend-converted-integers",
        &MachineLowerer::extend_converted_integers);
    add(LoweringPass::NarrowComparisons, Stage::InstructionCombining,
        "narrow-comparisons", &MachineLowerer::narrow_comparisons);
    add(LoweringPass::SelectBinaryImmediates, Stage::Legalization,
        "select-binary-immediates",
        &MachineLowerer::select_binary_immediates);
    add(LoweringPass::SplitWideRegisterPairs, Stage::Legalization,
        "split-wide-register-pairs", &MachineLowerer::split_wide_register_pairs);
    add(LoweringPass::WidenDwordHighProducts, Stage::InstructionCombining,
        "widen-dword-high-products", &MachineLowerer::widen_dword_high_products);
    add(LoweringPass::FoldShiftedTruncations, Stage::InstructionCombining,
        "fold-shifted-truncations", &MachineLowerer::fold_shifted_truncations);
    add(LoweringPass::CombineMachineImmediates,
        Stage::InstructionCombining, "combine-machine-immediates",
        &MachineLowerer::combine_machine_immediates);
    add(LoweringPass::EliminateRedundantExpressions,
        Stage::Canonicalization, "eliminate-redundant-expressions",
        &MachineLowerer::eliminate_redundant_machine_expressions);
    add(LoweringPass::EliminateRedundantLoadsEarly,
        Stage::Canonicalization, "eliminate-redundant-loads-early",
        &MachineLowerer::eliminate_redundant_machine_loads);
    add(LoweringPass::FuseScalarDivisionResults,
        Stage::InstructionCombining, "fuse-scalar-division-results",
        &MachineLowerer::fuse_scalar_division_results);
    add(LoweringPass::PropagateCopiesLate, Stage::Canonicalization,
        "propagate-copies-late",
        &MachineLowerer::propagate_machine_copies);
    add(LoweringPass::FuseCompareSelects, Stage::InstructionCombining,
        "fuse-compare-selects", &MachineLowerer::fuse_compare_selects);
    add(LoweringPass::FuseBorrowSelects, Stage::InstructionCombining,
        "fuse-borrow-selects", &MachineLowerer::fuse_borrow_selects);
    add(LoweringPass::FuseCompareFloatSelects,
        Stage::InstructionCombining, "fuse-compare-float-selects",
        &MachineLowerer::fuse_compare_float_selects);
    add(LoweringPass::FoldFloatSelectConstants,
        Stage::InstructionCombining, "fold-float-select-constants",
        &MachineLowerer::fold_float_select_constants);
    add(LoweringPass::FoldInvertedMasks, Stage::InstructionCombining,
        "fold-inverted-masks", &MachineLowerer::fold_inverted_masks);
    add(LoweringPass::FuseVectorSignSelects,
        Stage::InstructionCombining, "fuse-vector-sign-selects",
        &MachineLowerer::fuse_vector_selects);
    add(LoweringPass::FoldMaskedZeroTests, Stage::InstructionCombining,
        "fold-masked-zero-tests", &MachineLowerer::fold_masked_zero_tests);
    add(LoweringPass::FuseCompareBranches, Stage::InstructionCombining,
        "fuse-compare-branches",
        &MachineLowerer::fuse_compare_branches);
    add(LoweringPass::HoistVectorComparisonSignMasks,
        Stage::InstructionCombining,
        "hoist-vector-comparison-sign-masks",
        &MachineLowerer::hoist_vector_comparison_sign_masks);
    add(LoweringPass::FormDenseJumpTables, Stage::ControlFlow,
        "form-dense-jump-tables", &MachineLowerer::form_dense_jump_tables);
    add(LoweringPass::FoldIndexedAddresses, Stage::InstructionCombining,
        "fold-indexed-addresses",
        &MachineLowerer::fold_indexed_memory_addresses);
    // Address folding exposes equivalent pointer/indexed load forms.
    add(LoweringPass::EliminateRedundantLoadsLate,
        Stage::Canonicalization, "eliminate-redundant-loads-late",
        &MachineLowerer::eliminate_redundant_machine_loads);
    add(LoweringPass::FoldNarrowLoads, Stage::InstructionCombining,
        "fold-narrow-loads", &MachineLowerer::fold_narrow_loads);
    add(LoweringPass::FoldScalarMemoryOperands,
        Stage::InstructionCombining, "fold-scalar-memory-operands",
        &MachineLowerer::fold_scalar_memory_operands);
    add(LoweringPass::FoldFloatMemoryOperands,
        Stage::InstructionCombining, "fold-float-memory-operands",
        &MachineLowerer::fold_float_memory_operands);
    add(LoweringPass::FoldVectorMemoryOperands,
        Stage::InstructionCombining, "fold-vector-memory-operands",
        &MachineLowerer::fold_vector_memory_operands);
    add(LoweringPass::FoldVectorLaneMemory,
        Stage::InstructionCombining, "fold-vector-lane-memory",
        &MachineLowerer::fold_vector_lane_memory);
    add(LoweringPass::FoldPromotedExtensions,
        Stage::InstructionCombining, "fold-promoted-extensions",
        &MachineLowerer::fold_promoted_extensions);
    // Remove dead setup before liveness so it cannot create spills or
    // callee-saved obligations.
    add(LoweringPass::EliminateDeadValues, Stage::Canonicalization,
        "eliminate-dead-machine-values",
        &MachineLowerer::eliminate_dead_machine_values);
    add(LoweringPass::LocalizeSymbolAddresses,
        Stage::InstructionCombining, "localize-symbol-addresses",
        &MachineLowerer::localize_symbol_addresses);
    add(LoweringPass::MergeLinearBlocks, Stage::ControlFlow,
        "merge-linear-blocks", &MachineLowerer::merge_linear_blocks);
    add(LoweringPass::HoistLoopConstants, Stage::Scheduling,
        "hoist-loop-constants", &MachineLowerer::hoist_loop_constants);
    add(LoweringPass::ScheduleBlockLayout, Stage::Scheduling,
        "schedule-block-layout", &MachineLowerer::schedule_block_layout);
    add(LoweringPass::ScheduleAcrossBlocks, Stage::Scheduling,
        "schedule-across-blocks", &MachineLowerer::schedule_across_blocks);
    add(LoweringPass::ScheduleBlocks, Stage::Scheduling,
        "schedule-blocks", &MachineLowerer::schedule_blocks);
    add(LoweringPass::ClusterSharedCompareSelects, Stage::Scheduling,
        "cluster-shared-compare-selects",
        &MachineLowerer::cluster_shared_compare_selects);
    add(LoweringPass::ReuseArithmeticFlags, Stage::InstructionCombining,
        "reuse-arithmetic-flags", &MachineLowerer::reuse_arithmetic_flags);
    add(LoweringPass::SplitEntryParameters, Stage::RegisterAllocation,
        "split-entry-parameters",
        &MachineLowerer::split_entry_parameters);
    add(LoweringPass::SelectRematerialization,
        Stage::RegisterAllocation, "select-rematerialization",
        &MachineLowerer::select_rematerialization);
    add(LoweringPass::SelectCfaAnchor, Stage::RegisterAllocation,
        "select-cfa-anchor", &MachineLowerer::select_cfa_anchor);
    add(LoweringPass::SelectFixedScalarOperands, Stage::Legalization,
        "select-fixed-scalar-operands", &MachineLowerer::select_fixed_scalar_operands);
    add(LoweringPass::SelectOperandHomes, Stage::Legalization,
        "select-operand-homes", &MachineLowerer::select_operand_homes);
    add(LoweringPass::AllocateRegisters, Stage::RegisterAllocation,
        "allocate-registers", &MachineLowerer::allocate_registers);
    add(LoweringPass::EliminateIdentityCopies, Stage::RegisterAllocation,
        "eliminate-identity-copies",
        &MachineLowerer::eliminate_identity_copies);
    add(LoweringPass::FoldPhiFlagBranches, Stage::RegisterAllocation,
        "fold-phi-flag-branches", &MachineLowerer::fold_phi_flag_branches);
    add(LoweringPass::ResolveFixedScalarMemory, Stage::RegisterAllocation,
        "resolve-fixed-scalar-memory", &MachineLowerer::resolve_fixed_scalar_memory);
    add(LoweringPass::PreserveBoundaryContract,
        Stage::RegisterAllocation, "preserve-boundary-contract",
        &MachineLowerer::preserve_boundary_contract);
    add(LoweringPass::MaterializeScalarSpills, Stage::RegisterAllocation,
        "materialize-scalar-spills", &MachineLowerer::materialize_scalar_spills);
    add(LoweringPass::MaterializeCallSaves, Stage::RegisterAllocation,
        "materialize-call-saves", &MachineLowerer::materialize_call_saves);
    add(LoweringPass::MaterializeSimdOperands, Stage::RegisterAllocation,
        "materialize-simd-operands", &MachineLowerer::materialize_simd_operands);
    add(LoweringPass::FinalizeFrame, Stage::FrameFinalization,
        "finalize-frame", &MachineLowerer::finalize_frame);
    (void)passes.run(current_, native::MachinePrinter(
                                   options_, machine_names(), hir_, diagnostics_), diagnostics_, phi_instruction);
    source_ = nullptr;
    return std::move(current_);
}

namespace {

ParameterStoragePlan parameter_storage_plan(
    const hir::Module& hir_module, const hir::Function& entity, const CallLayout* layout) {
    ParameterStoragePlan result;
    result.direct.resize(entity.parameters.size());
    result.scratch_free_capture.resize(entity.parameters.size());
    if (!layout) return result;
    const auto& locations = layout->arguments;
    // Without a manual interface an `out`/`inout` parameter is captured as
    // its transport pointer, like an `in` pointer.
    const bool pointer_transport = !hir::manual_interface(entity);
    for (std::size_t index = 0; index < locations.size(); ++index) {
        const auto& location = locations[index];
        for (const auto& piece : location.pieces) {
            if (piece.location.kind != LocationKind::Register) continue;
            if (const auto* view = find_register_view(piece.location.reg)) {
                result.used.insert(view->storage_id);
            }
        }
        if (index >= entity.parameters.size() ||
            (entity.parameters[index].mode != ParameterMode::In &&
             !pointer_transport) ||
            location.indirect) {
            continue;
        }
        // A record's pieces are captured separately, as integers, and never
        // assembled.
        const bool record = entity.parameters[index].mode == ParameterMode::In &&
            is_aggregate(hir_module, entity.parameters[index].type);
        if (location.pieces.size() != 1 ||
            location.pieces.front().location.kind != LocationKind::Register) {
            continue;
        }
        if (const auto* view =
                find_register_view(location.pieces.front().location.reg);
            view && (!record || view->register_class == RegisterClass::integer)) {
            result.direct[index] = view->storage_id;
        }
    }
    for (std::size_t index = 0;
         index < locations.size() && index < entity.parameters.size();
         ++index) {
        const auto& location = locations[index];
        const auto& parameter = entity.parameters[index];
        const bool all_registers = !location.pieces.empty() &&
            std::all_of(
                location.pieces.begin(), location.pieces.end(),
                [](const ValuePiece& piece) {
                    return piece.location.kind == LocationKind::Register;
                });
        // Captures from registers write their final home or color without a
        // temporary: an odd-sized record piece is stored from its dead
        // endpoint itself. Manual output channels dereference a pointer
        // through R10.
        const bool pointer = parameter.mode != ParameterMode::In;
        const bool scratch_free =
            (!pointer || pointer_transport) && !location.indirect &&
            all_registers;
        result.scratch_free_capture[index] = scratch_free;
        result.needs_capture_scratch |= !scratch_free;
    }
    return result;
}

} // namespace

machine::Module lower_managed_machine(const mir::ManagedModule& managed,
                                      const hir::Module& hir_module,
                                      const ManualAbiPlans& manual_plans,
                                      const DynamicAbiPlans& dynamic_plans,
                                      const Subtarget& subtarget,
                                      const CompilerOptions& options,
                                      Diagnostics& diagnostics,
                                      const mir::ManagedFunction* only) {
    auto result = MachineLowerer(
        managed, hir_module, manual_plans, dynamic_plans, subtarget, options,
        diagnostics).run(only);
    if (diagnostics.errors() == 0) {
        AssemblyEmitter emitter(result, hir_module, manual_plans, dynamic_plans, subtarget,
                                options, diagnostics);
        emitter.prepare_frames();
        if (diagnostics.errors() != 0) return result;
        emitter.partition_functions();
        emitter.select_block_instructions();
        emitter.prepare_control();
    }
    return result;
}

bool reads_record_argument(const hir::Module& hir_module, const Subtarget& subtarget,
                           const mir::ManagedValue& call, std::size_t index) {
    return record_argument_in_memory(hir_module, subtarget, call, index);
}

mir::ManagedAssembly emit_managed_machine_assembly(machine::Module& module,
                                          const hir::Module& hir_module,
                                          const ManualAbiPlans& manual_plans,
                                          const DynamicAbiPlans& dynamic_plans,
                                          const Subtarget& subtarget,
                                          const CompilerOptions& options,
                                          Diagnostics& diagnostics,
                                          native::DebugInfo* debug) {
    return AssemblyEmitter(
        module, hir_module, manual_plans, dynamic_plans, subtarget, options,
        diagnostics, debug).run();
}

} // namespace cross::x86_64
