// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "common/workers.hpp"
#include "model/model.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const std::string_view expected = argv[1];
    cross::Diagnostics diagnostics(std::cerr);
    cross::CompilerOptions options;
    if (!cross::parse_cc_options(argc - 1, argv + 1, options, diagnostics) ||
        !cross::configure_models(options, diagnostics)) return 1;
    const auto& registry = cross::model_registry();
    for (const auto* target : cross::all_targets()) {
        const bool loaded = expected == "all" || expected == target->architecture;
        if ((registry.find_cpu(target->architecture, "generic") != nullptr) != loaded ||
            std::any_of(registry.abis().begin(), registry.abis().end(),
                        [&](const auto& abi) { return abi.architecture == target->architecture; }) != loaded ||
            (target->instruction_model &&
             ((registry.instruction_table(target->architecture) != nullptr) != loaded))) {
            std::cerr << "unexpected loaded architecture: " << target->architecture << '\n';
            return 1;
        }
    }
    for (const auto& entry : registry.cpus()) {
        if (expected != "all" && entry.architecture != expected) return 1;
    }
    for (const auto& entry : registry.abis()) {
        if (expected != "all" && entry.architecture != expected) return 1;
    }
    if (!registry.find_profile("switch") || !registry.find_profile("vr4300-o32") ||
        !registry.find_profile("x86_64-elf") || !registry.find_mangling("itanium")) return 1;

    // Workers can request the same instruction and spelling for the first
    // time. The returned pointers have to agree and remain stable.
    if (const auto* table = registry.instruction_table(expected)) {
        if (!table->size()) return 1;
        std::array<const cross::ModelInstruction*, 16> rows{};
        std::array<const cross::InstructionTable::X86Form*, 16> groups{};
        cross::run_jobs(rows.size(), 4, [&](std::size_t i) {
            rows[i] = &table->entry(table->size() - 1);
            if (expected == "x86-64") groups[i] = table->x86_forms("mov").data();
        });
        if (rows.front()->name.empty() || (expected == "x86-64" && !groups.front())) return 1;
        for (std::size_t i = 1; i < rows.size(); ++i)
            if (rows[i] != rows.front() || groups[i] != groups.front()) return 1;
    }

    // Reconfiguration can add an architecture without duplicating entries or
    // changing the identity of a previously resolved ABI.
    const auto old_abi = registry.abis().front().id;
    const auto old_name = registry.abis().front().canonical_name;
    options.print_targets = true;
    if (!cross::configure_models(options, diagnostics) ||
        !registry.find_cpu("mips", "generic") ||
        !registry.find_cpu("aarch64", "generic") ||
        registry.find_abi(old_abi)->canonical_name != old_name) return 1;
    return 0;
}
