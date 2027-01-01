// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/data_emitter.hpp"
#include "backend/native/debug_info.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
#include "middle/codegen_module.hpp"
#include "middle/mir_fit_cache.hpp"
#include "middle/mir_transform.hpp"
#include "model/model.hpp"
#include "target/subtarget.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <source_location>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace cross;

void require(bool condition, std::source_location at = std::source_location::current()) {
    if (!condition) {
        std::cerr << "target registration check failed at line " << at.line() << '\n';
        std::exit(1);
    }
}

CompilerOptions options_for(std::vector<std::string> arguments) {
    std::vector<char*> argv;
    for (auto& argument : arguments) argv.push_back(argument.data());
    Diagnostics diagnostics(std::cerr);
    CompilerOptions options;
    require(parse_cc_options(static_cast<int>(argv.size()), argv.data(), options, diagnostics));
    require(configure_models(options, diagnostics));
    return options;
}

Program parse_fixture(SourceManager& sources, const char* filename, const char* contents,
                      const CompilerOptions& options, Diagnostics& diagnostics) {
    const auto* source = sources.add(filename, contents);
    const auto address_bits = target_for_triple(options.target)->address_bits(options.target);
    Parser parser(Lexer(*source, diagnostics).lex(), diagnostics, {}, address_bits);
    auto program = parser.parse();
    program.address_bits = address_bits;
    require(expand_semantics(program, diagnostics, false, options.mangling, options.abi));
    return program;
}

void check_record_limit(const CompilerOptions& options, TargetInfo& target, const Subtarget& selected) {
    SourceManager sources;
    Diagnostics diagnostics(std::cerr);
    auto program = parse_fixture(sources, "record.x", R"(
        struct Pair { u32 x; u32 y; };
        global u32 first(in struct Pair value) { return value.x; }
    )", options, diagnostics);
    auto hir = hir::build(program, options, target, diagnostics);
    require(!diagnostics.errors());
    for (const unsigned limit : {7U, 8U}) {
        std::ostringstream errors;
        Diagnostics lowering(errors);
        target.record_transfer_limit_bytes = limit;
        (void)mir::lower_managed(hir, selected, options, lowering);
        require((lowering.errors() == 0) == (limit == 8));
        if (limit == 7) require(errors.str().find("7-byte limit") != std::string::npos);
    }
}

void check_mir_expansion() {
    const auto options = options_for({"cc", "-target", "x86_64-unknown-linux-gnu", "-S", "-O0"});
    auto target = *target_for_triple(options.target);
    Diagnostics diagnostics(std::cerr);
    const auto selected = resolve_subtarget(target, options, diagnostics);
    require(selected.has_value());
    SourceManager sources;
    auto program = parse_fixture(sources, "expansion.x", R"(
        typedef u128 Lanes [[ext_vector_type(2)]];
        global u64 lane_sum(in u64 seed) {
            Lanes v;
            v[0] = seed;
            v[1] = seed + 1u64;
            Lanes sum = v + v;
            return (u64)sum[1];
        }
        global f128 quad_sum(in f128 a, in f128 b) { return a + b; }
    )", options, diagnostics);

    const auto float_expansion = target.software_float_expansion;
    for (bool split_lanes : {true, false}) {
        for (bool expand_quad : {true, false}) {
            target.expand_wide_integer_vector_lanes = split_lanes;
            target.software_float_expansion = expand_quad ? float_expansion : nullptr;
            auto hir = hir::build(program, options, target, diagnostics);
            auto module = mir::lower_managed(hir, *selected, options, diagnostics);
            mir::optimize_after_inlining(module, hir, *selected, options, diagnostics, nullptr);
            require(!diagnostics.errors() && module.functions.size() == 2);
            bool wide_lane_add = false;
            bool quad_add = false;
            for (const auto& function : module.functions) {
                for (const auto& value : function.values) {
                    if (value.kind != mir::ValueKind::Binary || value.binary != mir::BinaryOperation::Add) continue;
                    const auto& type = hir.type(value.type);
                    if (type.kind == hir::Type::Kind::Vector && type.element &&
                        hir.type(*type.element).builtin == BuiltinType::U128) wide_lane_add = true;
                    if (type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::F128) quad_add = true;
                }
            }
            require(wide_lane_add == !split_lanes);
            require(quad_add == !expand_quad);
        }
    }
}

void check_indexed_lowering() {
    const auto options = options_for({"cc", "-target", "x86_64-unknown-linux-gnu", "-S", "-O2"});
    auto target = *target_for_triple(options.target);
    Diagnostics diagnostics(std::cerr);
    const auto selected = resolve_subtarget(target, options, diagnostics);
    require(selected.has_value());
    SourceManager sources;
    auto program = parse_fixture(sources, "indexed.x", R"(
        global f64 offset(in u64 bits, in f64 x) {
            return x + ((bits & 2u64) != 0u64 ? 0.75 : -0.5);
        }
        global void next(in u64 *out_value, in u32 i, in u32 count) {
            if (i < count) *out_value = (u64)(i + 1u32);
        }
    )", options, diagnostics);
    const auto indexed_displacement = target.cost_model.indexed_displacement;
    for (bool literal_load : {false, true}) {
        target.cost_model.indexed_double_literal_select = literal_load;
        for (bool displacement : {false, true}) {
            target.cost_model.indexed_displacement = displacement ? indexed_displacement : nullptr;
            auto hir = hir::build(program, options, target, diagnostics);
            auto module = mir::lower_managed(hir, *selected, options, diagnostics);
            mir::optimize(module, hir, *selected, options, diagnostics);
            require(!diagnostics.errors() && module.functions.size() == 2);
            bool selects_literal = false;
            bool wide_index_add = false;
            for (const auto& function : module.functions) {
                for (const auto& block : function.blocks) {
                    for (auto id : block.values) {
                        const auto& value = function.values[id.value];
                        if (value.kind == mir::ValueKind::Select && value.type == hir.builtin(BuiltinType::F64))
                            selects_literal = true;
                        if (value.kind == mir::ValueKind::Binary && value.binary == mir::BinaryOperation::Add &&
                            value.type == hir.builtin(BuiltinType::U64)) wide_index_add = true;
                    }
                }
            }
            require(selects_literal == literal_load);
            require(wide_index_add == displacement);
        }
    }
}

void check_zero_branch_cost() {
    const auto options = options_for({"cc", "-target", "aarch64-none-elf", "-S", "-O2", "-fno-eval-calls"});
    auto target = *target_for_triple(options.target);
    Diagnostics diagnostics(std::cerr);
    const auto selected = resolve_subtarget(target, options, diagnostics);
    require(selected.has_value());
    SourceManager sources;
    auto program = parse_fixture(sources, "countdown.x", R"(
        global u32 hash(in u32 value, in uptr count) {
            u32 step = 5;
            for (uptr i = 0; i < count; ++i) {
                value = (value ^ (value >> 3)) + step;
                step += 9;
            }
            return value;
        }
    )", options, diagnostics);
    for (bool cheaper : {false, true}) {
        target.cost_model.cheaper_zero_branch = cheaper;
        target.cost_model.equality_branch = !cheaper;
        auto hir = hir::build(program, options, target, diagnostics);
        auto module = mir::lower_managed(hir, *selected, options, diagnostics);
        mir::optimize(module, hir, *selected, options, diagnostics);
        require(!diagnostics.errors() && module.functions.size() == 1);
        const auto& function = module.functions.front();
        bool countdown = false;
        for (const auto& block : function.blocks) {
            for (auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.kind != mir::ValueKind::Binary || value.binary != mir::BinaryOperation::Subtract) continue;
                const auto& induction = function.values[value.operands[0].value];
                const auto& step = function.values[value.operands[1].value];
                if (induction.kind == mir::ValueKind::Phi && step.kind == mir::ValueKind::ConstantInteger &&
                    step.integer > 1) countdown = true;
            }
        }
        require(countdown == cheaper);
    }
}

void check_tls() {
    const auto options = options_for({"cc", "-target", "x86_64-unknown-linux-gnu", "-S", "-g"});
    auto target = *target_for_triple(options.target);
    Diagnostics diagnostics(std::cerr);
    const auto selected = resolve_subtarget(target, options, diagnostics);
    require(selected.has_value());
    SourceManager sources;
    auto program = parse_fixture(sources, "tls.x", R"(
        [[thread_local, tls_model("local-dynamic"), link_name("example_tls")]]
        global i32 value = 1;
    )", options, diagnostics);
    auto hir = hir::build(program, options, target, diagnostics);
    const auto data = data::lower(hir, *selected, diagnostics);
    const mir::ManagedModule managed;
    const auto dtprel = target.dwarf_dtprel;
    for (bool descriptors : {true, false}) {
        target.descriptor_tls = descriptors;
        const auto assembly = native::emit_module_assembly({hir, data, managed}, {},
                                                           *selected, options, diagnostics);
        require(assembly.find("example_tls:") != assembly.npos);
        require((assembly.find(".Lcross.tls.0:") != assembly.npos) == descriptors);
        for (bool locations : {true, false}) {
            target.dwarf_dtprel = locations ? dtprel : nullptr;
            native::DebugFiles files(options, false, false);
            native::DebugInfo debug(options, hir, managed, program, *selected, files);
            const auto debug_assembly = debug.finish(assembly);
            require(debug_assembly.find(".debug_info") != debug_assembly.npos);
            require((debug_assembly.find("example_tls@DTPOFF") != debug_assembly.npos) == locations);
        }
    }
    require(!diagnostics.errors());
}

void check_x86(const std::filesystem::path& cache_dir) {
    const auto options = options_for({"cc", "-target", "x86_64-unknown-linux-gnu", "-march=x86-64+avx",
                                      "-fwhole-program", "-fincremental-cache=" + cache_dir.string()});
    auto target = *target_for_triple(options.target);
    Diagnostics diagnostics(std::cerr);
    const auto selected = resolve_subtarget(target, options, diagnostics);
    require(selected.has_value());
    require(target.record_transfer_limit_bytes == max_record_transfer_bytes);
    require(target.expand_wide_integer_vector_lanes && target.descriptor_tls);
    require(!target.supports_sample_capture && !target.supports_assembler_small_data);
    require(target.cost_model.indexed_double_literal_select && !target.cost_model.cheaper_zero_branch);
    require(target.cost_model.indexed_displacement(1, 1) && target.cost_model.indexed_displacement(8, 32));
    require(!target.cost_model.indexed_displacement(16, 32));
    require(target.dwarf_dtprel(8, "x") == "\t.8byte x@DTPOFF\n");
    require(target.software_float_expansion(*selected, false) == SoftwareFloatExpansion::None);
    require(target.software_float_expansion(*selected, true) == SoftwareFloatExpansion::Binary128);

    // The same CPU can form 256-bit floating groups but only 128-bit integer indices.
    require(mir::preferred_vector_bits(*selected, options, true, 32) == 256);
    require(mir::preferred_vector_bits(*selected, options, false, 32) == 128);
    target.native_vector_widths = {{256, {}, {}}};
    require(mir::preferred_vector_bits(*selected, options, false, 32) == 256);
    check_record_limit(options, target, *selected);

    require(target.reusable_native_fit_results);
#ifdef __linux__
    const auto root = cache_dir / "cross-cache-v1";
    std::filesystem::remove_all(root);
    for (bool reusable : {false, true}) {
        target.reusable_native_fit_results = reusable;
        mir::FitCache cache(options, *selected, {}, {}, {});
        require(std::filesystem::exists(root) == reusable);
    }
#endif
}

void check_aarch64(bool fp) {
    const auto options = options_for({"cc", "-target", "aarch64-none-elf", fp ? "-mfp" : "-mno-fp"});
    const auto& target = *target_for_triple(options.target);
    Diagnostics diagnostics(std::cerr);
    const auto selected = resolve_subtarget(target, options, diagnostics);
    require(selected.has_value());
    require(target.expand_wide_integer_vector_lanes && target.descriptor_tls && target.reusable_native_fit_results);
    require(!target.supports_sample_capture && !target.cost_model.indexed_double_literal_select);
    require(!target.cost_model.indexed_displacement && target.cost_model.cheaper_zero_branch);
    require(target.dwarf_dtprel(8, "x") == "\t.reloc ., R_AARCH64_TLS_DTPREL64, x\n\t.8byte 0\n");
    for (bool native : {false, true}) {
        require(target.software_float_expansion(*selected, native) ==
                (fp ? SoftwareFloatExpansion::Binary128 : SoftwareFloatExpansion::Binary32_64_128));
    }
}
} // namespace

int main(int argc, char** argv) {
    require(argc == 2);
    check_x86(argv[1]);
    check_mir_expansion();
    check_indexed_lowering();
    check_zero_branch_cost();
    check_tls();
    check_aarch64(false);
    check_aarch64(true);
    for (auto triple : {"mips-unknown-elf", "mips64el-unknown-elf"}) {
        const auto& target = *cross::target_for_triple(triple);
        require(target.record_transfer_limit_bytes == 8191);
        require(target.supports_sample_capture && target.supports_assembler_small_data && target.reusable_native_fit_results);
        require(!target.descriptor_tls && !target.expand_wide_integer_vector_lanes && target.software_float_expansion);
        require(target.dwarf_dtprel(4, "x") == "\t.dtprelword x+32768\n");
        require(target.dwarf_dtprel(8, "x") == "\t.dtpreldword x+32768\n");
    }
    cross::TargetInfo unregistered;
    unregistered.architecture = "test-isa";
    require(cross::baseline_registry_feature(&unregistered, "base"));
    require(cross::baseline_registry_feature(&unregistered, "test-isa"));
    require(!cross::baseline_registry_feature(&unregistered, "x86-64"));
    require(!unregistered.reusable_native_fit_results && !unregistered.supports_sample_capture &&
            !unregistered.dwarf_dtprel && !unregistered.supports_assembler_small_data);
}
