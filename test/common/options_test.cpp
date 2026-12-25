// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/options.hpp"
#include "model/model.hpp"
#include "target/mips/target.hpp"
#include "target/subtarget.hpp"
#include "target/x86_64/target.hpp"

#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::optional<cross::CompilerOptions> parse(
    std::vector<std::string> arguments, std::string* error = nullptr) {
    std::vector<char*> argv;
    argv.reserve(arguments.size());
    for (auto& argument : arguments) argv.push_back(argument.data());
    std::ostringstream errors;
    cross::Diagnostics diagnostics(errors);
    cross::CompilerOptions options;
    const bool valid = cross::parse_cc_options(
                           static_cast<int>(argv.size()), argv.data(),
                           options, diagnostics) &&
                       cross::configure_models(options, diagnostics);
    if (error) *error = errors.str();
    if (!valid) return std::nullopt;
    return options;
}

bool expect(bool condition, const char* message) {
    if (condition) return true;
    std::cerr << message << '\n';
    return false;
}

} // namespace

int main() {
    bool ok = true;
    const auto frames = parse({"cc", "-O2"});
    const auto retained = parse({"cc", "-fno-elide-noreturn-saves", "-O3"});
    const auto unwind = parse({"cc", "-funwind-model=platform", "-funwind-tables"});
    const auto debug_frames = parse({"cc", "-Og"});
    ok = expect(frames && frames->elide_noreturn_saves &&
                frames->unwind_model == cross::UnwindModel::None &&
                !frames->unwind_tables && !frames->asynchronous_unwind_tables &&
                retained && !retained->elide_noreturn_saves &&
                unwind && unwind->unwind_model == cross::UnwindModel::Platform && unwind->unwind_tables &&
                debug_frames && !debug_frames->elide_noreturn_saves,
                "frame option defaults, presets, or overrides failed") && ok;
    // NAME=PATH inputs, -o NAME=FILE outputs, and -o FILE as object output.
    const auto grouped = parse({"cc", "app=a.x", "./b=c.x", "lib=d.x", "-o", "table=t.h",
                                "-otext=x.txt", "-o", "out.o"});
    ok = expect(grouped && grouped->inputs.size() == 3 &&
                    grouped->inputs[1] == "./b=c.x" && grouped->inputs[2] == "d.x" &&
                    grouped->input_groups == std::vector<std::string>{"app", "", "lib"} &&
                    grouped->named_outputs.size() == 2 &&
                    grouped->named_outputs[1].first == "text" &&
                    grouped->named_outputs[1].second == "x.txt" &&
                    grouped->output == "out.o" && grouped->emit == cross::EmitKind::Object,
                "groups or named outputs did not parse") && ok;
    const auto script = parse({"cc", "a.x", "-o", "table=t.h"});
    ok = expect(script && !script->output && script->emit == cross::EmitKind::Link,
                "a declared output selected object output") && ok;
    std::string output_error;
    ok = expect(!parse({"cc", "a.x", "-o", "t=1", "-o", "t=2"}, &output_error) &&
                    output_error.find("output 't' is declared twice") != std::string::npos &&
                    !parse({"cc", "app="}, &output_error) &&
                    output_error.find("missing input after 'app='") != std::string::npos,
                "duplicate output or empty grouped input was accepted") && ok;
    const auto gimple = parse({"cc", "-emit-gimple"});
    const auto gimple_rtl = parse({"cc", "-emit-gimple=rtl"});
    ok = expect(gimple &&
                    gimple->emit == cross::EmitKind::GimpleTextDebug &&
                    gimple_rtl &&
                    gimple_rtl->emit == cross::EmitKind::GimpleRtlTextDebug,
                "GIMPLE output modes did not parse") &&
         ok;

    const auto o0 = parse({"cc", "-O0"});
    ok = expect(o0 && !o0->tree_ccp && !o0->tree_copy_prop &&
                    !o0->tree_dce && !o0->tree_dse && !o0->tree_fre &&
                    !o0->tree_tail_merge &&
                    !o0->inline_functions && !o0->ipa_ra && !o0->ipa_vrp &&
                    !o0->ipa_pure_const &&
                    !o0->ipa_reference_addressable &&
                    !o0->private_abi && !o0->ipa_cp_clone &&
                    !o0->omit_frame_pointer &&
                    !o0->fast_math && !o0->finite_math_only &&
                    o0->signed_zeros &&
                    !o0->machine_combine && !o0->machine_cse &&
                    !o0->tree_slsr && !o0->tree_loop_rotate &&
                    !o0->div_by_constant &&
                    !o0->expensive_optimizations &&
                    !o0->register_allocation &&
                    o0->inline_unit_limit == 36 && o0->inline_hot_limit == 0,
                "O0 does not match its model-defined baseline") &&
         ok;

    const auto og = parse({"cc", "-Og"});
    ok = expect(og && og->tree_ccp && og->tree_copy_prop && og->tree_dce &&
                    og->tree_fre && og->div_by_constant &&
                    og->register_allocation && og->omit_frame_pointer &&
                    og->machine_combine && og->machine_dce &&
                    !og->inline_functions && !og->inline_functions_called_once &&
                    !og->tree_dse && !og->move_loop_invariants && !og->tree_sink &&
                    !og->optimize_sibling_calls && !og->schedule_insns2 &&
                    !og->machine_cse,
                "Og preset does not preserve debuggable policy") &&
         ok;
    const auto o1 = parse({"cc", "-O1"});
    ok = expect(o1 && o1->register_allocation && o1->tree_dse && o1->inline_functions &&
                    o1->move_loop_invariants && o1->tree_sink && !o1->schedule_insns2,
                "O1 preset does not resolve to the model-defined passes") &&
         ok;
    const auto no_sink = parse({"cc", "-fno-tree-sink", "-O3"});
    ok = expect(no_sink && !no_sink->tree_sink,
                "-fno-tree-sink did not override O3") &&
         ok;

    const auto o2 = parse({"cc", "-O2"});
    ok = expect(o2 && o2->tree_ccp && o2->tree_copy_prop &&
                    o2->tree_dce && o2->tree_dse && o2->tree_fre &&
                    o2->tree_tail_merge &&
                    o2->inline_functions && o2->tree_bit_ccp &&
                    o2->tree_reassoc && o2->tree_slsr &&
                    o2->div_by_constant &&
                    o2->tree_loop_rotate && o2->ipa_ra && o2->ipa_vrp &&
                    o2->ipa_pure_const &&
                    o2->ipa_reference_addressable &&
                    o2->private_abi && !o2->ipa_cp_clone &&
                    o2->inline_unit_limit == 48 &&
                    o2->inline_growth_outside_loops == 40 &&
                    o2->inline_unit_growth == 30U &&
                    o2->inline_hot_limit == 72 &&
                    o2->inline_large_function == 2700 &&
                    o2->ccp_rounds == 2 &&
                    o2->machine_combine && o2->machine_cse &&
                    o2->machine_load_cse && o2->machine_dce &&
                    !o2->expensive_optimizations &&
                    o2->register_allocation && o2->schedule_insns &&
                    o2->schedule_insns2 && o2->thread_jumps &&
                    o2->thread_jumps_limit == 6 && o2->size_loop_growth == 0,
                "O2 preset does not resolve to the model-defined passes") &&
         ok;

    // Size goals rotate loops and thread jumps within their budgets, and
    // -Os alone spends instructions on loops.
    const auto os = parse({"cc", "-Os"});
    const auto oz = parse({"cc", "-Oz"});
    const auto oz_growth = parse({"cc", "-fsize-loop-growth=3", "-Oz",
                                  "-fthread-jumps-limit=2"});
    ok = expect(os && oz && oz_growth && os->inline_hot_limit == 0 &&
                    oz->inline_hot_limit == 0 && os->tree_loop_rotate &&
                    oz->tree_loop_rotate && os->thread_jumps &&
                    os->thread_jumps_limit == 0 && os->size_loop_growth == 2 &&
                    oz->thread_jumps_limit == 0 && oz->size_loop_growth == 0 &&
                    oz_growth->size_loop_growth == 3 &&
                    oz_growth->thread_jumps_limit == 2,
                "size presets do not resolve their loop and threading budgets") &&
         ok;

    const auto o3_override = parse(
        {"cc", "-fno-inline", "-fno-tree-dce", "-O3",
         "-fno-tree-dse", "-fno-tree-tail-merge", "-fno-ipa-ra",
         "-fno-ipa-vrp", "-fno-ipa-pure-const", "-fno-ipa-reference-addressable",
         "-fno-tree-reassoc", "-fno-tree-slsr", "-fno-tree-loop-rotate",
         "-fno-div-by-constant", "-fno-expensive-optimizations"});
    ok = expect(o3_override && o3_override->tree_ccp &&
                    o3_override->tree_bit_ccp &&
                    !o3_override->tree_dce &&
                    !o3_override->tree_dse &&
                    !o3_override->tree_tail_merge &&
                    !o3_override->inline_functions &&
                    !o3_override->ipa_ra && !o3_override->ipa_vrp &&
                    !o3_override->ipa_pure_const &&
                    !o3_override->ipa_reference_addressable &&
                    !o3_override->tree_reassoc &&
                    !o3_override->tree_slsr &&
                    !o3_override->div_by_constant &&
                    !o3_override->tree_loop_rotate &&
                    o3_override->private_abi &&
                    o3_override->ipa_cp_clone &&
                    !o3_override->expensive_optimizations,
                "explicit negative pass options did not override O3") &&
         ok;

    const auto reverse_order = parse(
        {"cc", "-O3", "-fno-inline-functions",
         "-fno-tree-dce", "-fno-tree-dse", "-fno-ipa-ra",
         "-fno-ipa-pure-const"});
    ok = expect(
             reverse_order && o3_override &&
                 reverse_order->tree_ccp == o3_override->tree_ccp &&
                 reverse_order->tree_dce == o3_override->tree_dce &&
                 reverse_order->tree_dse == o3_override->tree_dse &&
                 reverse_order->inline_functions ==
                     o3_override->inline_functions &&
                 reverse_order->ipa_ra == o3_override->ipa_ra &&
                 reverse_order->ipa_pure_const ==
                     o3_override->ipa_pure_const &&
                 reverse_order->private_abi == o3_override->private_abi &&
                 reverse_order->ipa_cp_clone ==
                     o3_override->ipa_cp_clone,
             "direct pass overrides depend on their position relative to O3") &&
         ok;

    const auto explicit_o0 = parse(
        {"cc", "-O0", "-finline-functions", "-ftree-ccp",
         "-fno-tree-bit-ccp", "-finline-limit=17", "-fmachine-cse",
         "-fregister-allocation", "-fccp-rounds=4",
         "-funroll-factor=3", "-ftree-reassoc",
         "-ftree-loop-rotate", "-fexpensive-optimizations"});
    ok = expect(explicit_o0 && explicit_o0->inline_functions &&
                    explicit_o0->tree_ccp &&
                    !explicit_o0->tree_bit_ccp &&
                    explicit_o0->inline_unit_limit == 17 &&
                    explicit_o0->machine_cse &&
                    explicit_o0->register_allocation &&
                    explicit_o0->tree_reassoc &&
                    explicit_o0->tree_loop_rotate &&
                    explicit_o0->expensive_optimizations &&
                    !explicit_o0->tree_fre &&
                    explicit_o0->ccp_rounds == 4 &&
                    explicit_o0->unroll_factor == 3,
                "direct optimization controls are gated by O0") &&
         ok;

    // Sample-profile hot calls inline within the preset's hot limit; the
    // option overrides it.
    const auto hot_o3 = parse({"cc", "-O3"});
    const auto hot_explicit = parse({"cc", "-finline-hot-limit=40", "-O2"});
    ok = expect(hot_o3 && hot_explicit && hot_o3->inline_hot_limit == 160 &&
                    hot_explicit->inline_hot_limit == 40,
                "-finline-hot-limit does not resolve its presets and overrides") &&
         ok;
    const auto unranked = parse({"cc", "-fno-inline-unit-growth", "-O3"});
    const auto no_growth = parse({"cc", "-finline-unit-growth=0", "-O2"});
    ok = expect(unranked && !unranked->inline_unit_growth && no_growth && no_growth->inline_unit_growth == 0U,
                "-fno-inline-unit-growth does not unset the budget") && ok;

    const auto peel_o2 = parse({"cc", "-O2"});
    const auto peel_o3 = parse({"cc", "-O3"});
    const auto peel_times = parse({"cc", "-fpeel-times=17", "-O3"});
    ok = expect(peel_o2 && peel_o3 && peel_times &&
                    peel_o2->peel_limit == 72 && peel_o2->peel_times == 16 &&
                    peel_o3->peel_limit == 192 && peel_o3->peel_times == 16 &&
                    peel_times->peel_limit == 192 &&
                    peel_times->peel_times == 17,
                "peeling presets or an explicit -fpeel-times did not resolve") &&
         ok;

    for (const auto* level : {"-O0", "-Og", "-O1", "-O2", "-O3", "-Os", "-Oz"}) {
        const auto preset = parse({"cc", level});
        const bool enabled = std::string(level) != "-O0" && std::string(level) != "-Og";
        const auto before = parse({"cc", "-fno-inline-functions-called-once", level});
        const auto after = parse({"cc", level, "-fno-inline-functions-called-once"});
        const auto forced = parse({"cc", "-finline-functions-called-once", level});
        const auto ordinary_off = parse({"cc", "-fno-inline-functions", level});
        const auto all_off = parse({"cc", "-fno-inline", level});
        ok = expect(preset && before && after && forced && ordinary_off && all_off &&
                        preset->inline_functions_called_once == enabled &&
                        !before->inline_functions_called_once &&
                        !after->inline_functions_called_once &&
                        forced->inline_functions_called_once &&
                        !ordinary_off->inline_functions &&
                        ordinary_off->inline_functions_called_once == enabled &&
                        !all_off->inline_functions && !all_off->inline_functions_called_once,
                    "called-once presets or independent overrides failed") && ok;
    }

    const auto inline_alias = parse({"cc", "-finline", "-O0"});
    ok = expect(inline_alias && inline_alias->inline_functions,
                "-finline no longer enables ordinary inlining") && ok;

    const auto mips_policy = parse(
        {"cc", "-O2", "-mprofile=vr4300-o32"});
    const auto mips1_policy = parse(
        {"cc", "-O2", "-mprofile=r3000-o32"});
    const auto x86_policy = parse(
        {"cc", "-O2", "-mprofile=x86_64-elf"});
    const auto custom_policy = parse(
        {"cc", "-O2", "-mprofile=vr4300-o32",
         "-mrisc-cisc-balance=37", "-fno-machine-cse"});
    ok = expect(mips_policy && mips1_policy && x86_policy && custom_policy &&
                    mips_policy->risc_cisc_balance == 0 &&
                    x86_policy->risc_cisc_balance == 100 &&
                    custom_policy->risc_cisc_balance == 37 &&
                    !custom_policy->machine_cse &&
                    custom_policy->machine_load_cse,
                "target policy or independent machine-pass override did not resolve") &&
         ok;

    std::ostringstream mips_cost_errors;
    cross::Diagnostics mips_cost_diagnostics(mips_cost_errors);
    const auto mips_selected = mips_policy
        ? cross::resolve_subtarget(
              cross::mips_target(), *mips_policy, mips_cost_diagnostics)
        : std::nullopt;
    ok = expect(
             mips_selected &&
                 mips_selected->integer_constant_materialization_cost(
                     {32, 1664525, 0, false}) == 2 &&
                 mips_selected->integer_constant_materialization_cost(
                     {32, 65536, 0, false}) == 1 &&
                 mips_selected->integer_constant_materialization_cost(
                     {32, 0xffff8000U, 0, true}) == 1 &&
                 mips_selected->integer_constant_materialization_cost(
                     {64, 0x100000000ULL, 0, false}) == 2 &&
                 mips_selected->integer_constant_materialization_cost(
                     {64, 0x100000001ULL, 0, false}) == 3 &&
                 mips_selected->integer_constant_materialization_cost(
                     {64, 0x0000ffffffff0000ULL, 0, false}) == 3 &&
                 mips_selected->integer_constant_materialization_cost(
                     {64, 0xffffffffffff8000ULL, 0, true}) == 1,
             "MIPS integer materialization costs do not match ISA forms") &&
         ok;

    std::ostringstream mips1_cost_errors;
    cross::Diagnostics mips1_cost_diagnostics(mips1_cost_errors);
    const auto mips1_selected = mips1_policy
        ? cross::resolve_subtarget(
              cross::mips_target(), *mips1_policy,
              mips1_cost_diagnostics)
        : std::nullopt;
    ok = expect(
             mips1_selected &&
                 mips1_selected->integer_constant_materialization_cost(
                     {64, 0x000000010019660dULL, 0, false}) == 3 &&
                 mips1_selected->integer_constant_materialization_cost(
                     {64, 0xffff800000010000ULL, 0, false}) == 2,
             "pre-MIPS-III pair materialization costs do not match word forms") &&
         ok;

    const auto fast_then_granular = parse(
        {"cc", "-ffast-math", "-fno-finite-math-only",
         "-fsigned-zeros"});
    ok = expect(fast_then_granular && fast_then_granular->fast_math &&
                    !fast_then_granular->finite_math_only &&
                    fast_then_granular->signed_zeros &&
                    fast_then_granular->fp_contract ==
                        cross::FpContractMode::Fast,
                "granular floating controls did not override fast-math") &&
         ok;

    const auto granular_then_fast = parse(
        {"cc", "-fno-finite-math-only", "-fsigned-zeros",
         "-ffast-math"});
    ok = expect(granular_then_fast && granular_then_fast->fast_math &&
                    granular_then_fast->finite_math_only &&
                    !granular_then_fast->signed_zeros &&
                    granular_then_fast->fp_contract ==
                        cross::FpContractMode::Fast,
                "fast-math did not expand at its command-line position") &&
         ok;

    const auto strict_again = parse({"cc", "-ffast-math",
                                      "-fno-fast-math"});
    ok = expect(strict_again && !strict_again->fast_math &&
                    !strict_again->finite_math_only &&
                    strict_again->signed_zeros &&
                    strict_again->fp_contract ==
                        cross::FpContractMode::Off,
                "negative fast-math did not restore granular defaults") &&
         ok;

    const auto explicit_contract = parse(
        {"cc", "-ffast-math", "-ffp-contract=off"});
    ok = expect(explicit_contract && explicit_contract->fast_math &&
                    explicit_contract->fp_contract ==
                        cross::FpContractMode::Off,
                "explicit contraction policy did not override fast-math") &&
         ok;

    const auto tuned = parse(
        {"cc", "-march=x86-64", "-mtune=znver3", "-mavx512f"});
    ok = expect(tuned && tuned->cpu == "x86-64" &&
                    tuned->tune == "znver3" &&
                    cross::resolved_bool(*tuned, "m.avx") &&
                    cross::resolved_bool(*tuned, "m.avx2") &&
                    cross::resolved_bool(*tuned, "m.avx512f"),
                "target option resolution did not separate arch and tune") &&
         ok;

    const auto target_policies = parse(
        {"cc", "-target", "x86_64-unknown-linux-gnu", "-mred-zone",
         "-mprefer-vector-width=256"});
    ok = expect(target_policies &&
                    cross::resolved_bool(*target_policies, "m.red-zone") &&
                    cross::resolved_text(
                        *target_policies, "m.prefer-vector-width") == "256",
                "x86-64 stack/vector target policies did not resolve") &&
         ok;

    const auto full_vector = parse({"cc", "-mavx512bw"});
    ok = expect(full_vector &&
                    cross::resolved_bool(*full_vector, "m.avx") &&
                    cross::resolved_bool(*full_vector, "m.avx2") &&
                    cross::resolved_bool(*full_vector, "m.f16c") &&
                    cross::resolved_bool(*full_vector, "m.fma") &&
                    cross::resolved_bool(*full_vector, "m.avx512f") &&
                    cross::resolved_bool(*full_vector, "m.avx512bw"),
                "target feature prerequisites were not expanded") &&
         ok;

    const auto& x86_target = cross::x86_64_target();
    using PatchAddress = cross::PatchAddressRepresentation;
    ok = expect(cross::InstructionOperandEntry{}.patch_address == PatchAddress::Unavailable &&
                    cross::PatchValueMaterializerEntry{}.patch_address == PatchAddress::Unavailable &&
                    cross::patch_address_storage_bytes(PatchAddress::Unavailable, 64) == 0 &&
                    cross::patch_address_storage_bytes(PatchAddress::FlatUptr, 32) == 4 &&
                    cross::patch_address_storage_bytes(PatchAddress::FlatUptr, 64) == 8 &&
                    cross::patch_address_storage_bytes(PatchAddress::FlatUptr, 128) == 0,
                "patch addresses must be explicit and preserve the resolved width") && ok;
    const auto* patch_instruction = cross::find_instruction(x86_target, "$::_movabs");
    ok = expect(patch_instruction && patch_instruction->operands.size() == 2 &&
                    patch_instruction->operands[1].patch_address == PatchAddress::FlatUptr &&
                    cross::patch_operand_accepts_type(patch_instruction->operands[1], "u64", 64) &&
                    cross::patch_operand_accepts_type(patch_instruction->operands[1], "i64", 64) &&
                    cross::patch_operand_accepts_type(patch_instruction->operands[1], "uptr", 64) &&
                    !cross::patch_operand_accepts_type(patch_instruction->operands[1], "uptr", 32) &&
                    !cross::patch_operand_accepts_type(patch_instruction->operands[1], "f64", 64) &&
                    !cross::patch_operand_accepts_type(patch_instruction->operands[0], "u64", 64),
                "patch-field types ignored exact type, operand, or model width") && ok;
    const auto* feature_table = cross::subtarget_table_for(x86_target);
    bool feature_ids_match = feature_table &&
        feature_table->features.size() == static_cast<std::size_t>(
            cross::x86_64::Feature::Count);
    if (feature_ids_match) {
        for (std::size_t index = 0; index < feature_table->features.size();
             ++index) {
            if (feature_table->features[index].name !=
                cross::x86_64::feature_name(
                    static_cast<cross::x86_64::Feature>(index))) {
                feature_ids_match = false;
                break;
            }
        }
    }
    ok = expect(feature_ids_match,
                "typed x86 feature IDs diverged from the target table") &&
         ok;

    std::ostringstream subtarget_errors;
    cross::Diagnostics subtarget_diagnostics(subtarget_errors);
    const auto selected = full_vector
        ? cross::resolve_subtarget(
              x86_target, *full_vector, subtarget_diagnostics)
        : std::nullopt;
    ok = expect(selected &&
                    selected->has_feature(cross::x86_64::Feature::Avx) &&
                    selected->has_feature(cross::x86_64::Feature::Avx2) &&
                    selected->has_feature(
                        cross::x86_64::Feature::Avx512bw) &&
                    selected->feature_name(
                        cross::x86_64::Feature::Avx2) == "avx2" &&
                    selected->integer_constant_materialization_cost(
                        {32, 1664525, 0, false}) == 1 &&
                    selected->integer_constant_materialization_cost(
                        {64, 0x100000000ULL, 0, false}) == 2,
                "typed target feature/cost queries did not match resolution") &&
         ok;
    ok = expect(selected && selected->supports_registry_feature("") &&
                    selected->supports_registry_feature("base") &&
                    selected->supports_registry_feature(x86_target.architecture) &&
                    selected->supports_registry_feature("avx2") &&
                    !selected->supports_registry_feature("not-a-registered-feature"),
                "registry baseline and selected-feature requirements diverged") && ok;

    const auto architecture_level = parse({"cc", "-march=x86-64-v4"});
    ok = expect(architecture_level &&
                    architecture_level->cpu == "x86-64-v4" &&
                    cross::resolved_bool(*architecture_level, "m.avx2") &&
                    cross::resolved_bool(*architecture_level, "m.avx512f") &&
                    cross::resolved_bool(*architecture_level, "m.avx512dq") &&
                    cross::resolved_bool(*architecture_level, "m.avx512cd") &&
                    cross::resolved_bool(*architecture_level, "m.avx512bw") &&
                    cross::resolved_bool(*architecture_level, "m.avx512vl"),
                "x86-64-v4 architecture level did not expand its ISA set") &&
         ok;

    const auto disabled_baseline =
        parse({"cc", "-march=haswell", "-mno-avx"});
    ok = expect(disabled_baseline &&
                    !cross::resolved_bool(*disabled_baseline, "m.avx") &&
                    !cross::resolved_bool(*disabled_baseline, "m.avx2") &&
                    !cross::resolved_bool(*disabled_baseline, "m.f16c") &&
                    !cross::resolved_bool(*disabled_baseline, "m.fma") &&
                    cross::resolved_bool(*disabled_baseline, "m.bmi2"),
                "disabling a prerequisite did not disable CPU dependents") &&
         ok;
    const auto disabled_selected = disabled_baseline
        ? cross::resolve_subtarget(x86_target, *disabled_baseline, subtarget_diagnostics)
        : std::nullopt;
    ok = expect(disabled_selected &&
                    disabled_selected->supports_registry_feature(x86_target.architecture) &&
                    !disabled_selected->supports_registry_feature("avx") &&
                    !disabled_selected->supports_registry_feature("avx2"),
                "registry requirements ignored explicit feature disablement") && ok;

    const auto disabled_transitive_baseline =
        parse({"cc", "-march=haswell", "-mno-sse4.2"});
    ok = expect(disabled_transitive_baseline &&
                    !cross::resolved_bool(
                        *disabled_transitive_baseline, "m.sse4.2") &&
                    !cross::resolved_bool(
                        *disabled_transitive_baseline, "m.avx") &&
                    !cross::resolved_bool(
                        *disabled_transitive_baseline, "m.f16c") &&
                    !cross::resolved_bool(
                        *disabled_transitive_baseline, "m.fma") &&
                    !cross::resolved_bool(
                        *disabled_transitive_baseline, "m.avx2") &&
                    !cross::resolved_bool(
                        *disabled_transitive_baseline, "m.avx512f"),
                "transitively disabling a CPU prerequisite did not converge") &&
         ok;

    std::string transitive_conflict_error;
    const auto transitive_conflict = parse(
        {"cc", "-mavx2", "-mno-sse4.2"},
        &transitive_conflict_error);
    ok = expect(!transitive_conflict &&
                    transitive_conflict_error.find(
                        "requires '-msse4.2'") != std::string::npos,
                "transitive target-feature contradiction lacks a diagnostic") &&
         ok;

    const auto avx512_lengths = parse({"cc", "-mavx512vl"});
    ok = expect(avx512_lengths &&
                    cross::resolved_bool(*avx512_lengths, "m.avx") &&
                    cross::resolved_bool(*avx512_lengths, "m.avx2") &&
                    cross::resolved_bool(*avx512_lengths, "m.avx512f") &&
                    cross::resolved_bool(*avx512_lengths, "m.avx512vl") &&
                    !cross::resolved_bool(*avx512_lengths, "m.avx512bw"),
                "independent AVX-512 subset prerequisites were not resolved") &&
         ok;

    std::string feature_conflict_error;
    const auto feature_conflict = parse(
        {"cc", "-mavx2", "-mno-avx"}, &feature_conflict_error);
    ok = expect(!feature_conflict &&
                    feature_conflict_error.find(
                        "requires '-mavx'") != std::string::npos,
                "contradictory target extensions lack a dependency diagnostic") &&
         ok;

    std::string fma_conflict_error;
    const auto fma_conflict = parse(
        {"cc", "-mfma", "-mno-avx"}, &fma_conflict_error);
    ok = expect(!fma_conflict &&
                    fma_conflict_error.find(
                        "requires '-mavx'") != std::string::npos,
                "FMA prerequisite contradiction lacks a diagnostic") &&
         ok;

    std::string invalid_error;
    const auto invalid = parse({"cc", "-mnot-a-feature"}, &invalid_error);
    ok = expect(!invalid &&
                    invalid_error.find("unknown compiler option") !=
                        std::string::npos,
                "unknown target option was silently accepted") &&
         ok;

    std::string retired_error;
    const auto retired = parse({"cc", "-fipa-sra"}, &retired_error);
    ok = expect(!retired &&
                    retired_error.find("use '-fprivate-abi'") !=
                        std::string::npos,
                "retired private-ABI spelling lacks a migration diagnostic") &&
         ok;

    std::string suggestion_error;
    const auto typo = parse({"cc", "-ftree-dcee"}, &suggestion_error);
    ok = expect(!typo &&
                    suggestion_error.find("did you mean '-ftree-dce'") !=
                        std::string::npos,
                "unknown optimization option lacks a useful suggestion") &&
         ok;

    std::string alignment_error;
    const auto bad_alignment =
        parse({"cc", "-falign-functions=24"}, &alignment_error);
    ok = expect(!bad_alignment &&
                    alignment_error.find("power of two") != std::string::npos,
                "invalid target alignment was silently rounded") &&
         ok;

    std::string builtin_error;
    const auto builtin = parse({"cc", "-fno-builtin"}, &builtin_error);
    ok = expect(!builtin &&
                    builtin_error.find("no implicit library builtins") !=
                        std::string::npos,
                "runtime compatibility option lacks a standalone diagnostic") &&
         ok;

    std::string freestanding_error;
    const auto freestanding = parse({"cc", "-ffreestanding"}, &freestanding_error);
    ok = expect(!freestanding &&
                    freestanding_error.find("always freestanding") !=
                        std::string::npos,
                "-ffreestanding lacks a standalone diagnostic") &&
         ok;

    for (const char* linker_option : {"-e", "-Lpath", "-lname", "-nostdlib",
                                      "-nostartfiles", "-nodefaultlibs"}) {
        std::string link_error;
        const auto link = parse({"cc", "-S", linker_option, "start", "a.x"},
                                &link_error);
        ok = expect(!link && link_error.find("cc does not link") !=
                                 std::string::npos,
                    (std::string(linker_option) +
                     " lacks a linker-option diagnostic")
                        .c_str()) &&
             ok;
    }

    // --print-machine-after lists accumulate; target pass names are checked
    // once the target's passes are known.
    const auto printed = parse({"cc", "-S", "a.x", "--print-machine-after=selection,any-pass",
                                "--print-machine-after=final"});
    std::string print_error;
    ok = expect(printed && printed->print_machine_after ==
                               std::vector<std::string>{"selection", "any-pass", "final"} &&
                    !parse({"cc", "-S", "a.x", "--print-machine-after=a,,b"}, &print_error) &&
                    print_error.find("missing pass name in '--print-machine-after=a,,b'") !=
                        std::string::npos &&
                    !parse({"cc", "a.x", "--print-machine-after=final"}, &print_error) &&
                    print_error.find("--print-machine-after requires -S or -c") !=
                        std::string::npos,
                "--print-machine-after did not parse") &&
         ok;
    return ok ? 0 : 1;
}
