// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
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

void check_record_limit(const CompilerOptions& options, TargetInfo& target, const Subtarget& selected) {
    SourceManager sources;
    const auto* source = sources.add("record.x", R"(
        struct Pair { u32 x; u32 y; };
        global u32 first(in struct Pair value) { return value.x; }
    )");
    Diagnostics diagnostics(std::cerr);
    Parser parser(Lexer(*source, diagnostics).lex(), diagnostics, {}, 64);
    auto program = parser.parse();
    program.address_bits = 64;
    require(expand_semantics(program, diagnostics, false, "default", options.abi));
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
    check_aarch64(false);
    check_aarch64(true);
    for (auto triple : {"mips-unknown-elf", "mips64el-unknown-elf"}) {
        const auto& target = *cross::target_for_triple(triple);
        require(target.record_transfer_limit_bytes == 8191);
        require(target.supports_sample_capture && target.supports_assembler_small_data && target.reusable_native_fit_results);
        require(!target.descriptor_tls && !target.expand_wide_integer_vector_lanes && !target.software_float_expansion);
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
