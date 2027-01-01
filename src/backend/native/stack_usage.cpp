// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/stack_usage.hpp"

#include "backend/native/debug_info.hpp"

#include <algorithm>
#include <vector>

namespace cross::native {

std::string stack_usage_report(const hir::Module& module,
                               const CompilerOptions& options,
                               std::span<const mir::FunctionAssembly> functions,
                               const std::unordered_map<std::uint32_t, mir::StackUsage>& naked_stack, Diagnostics& diagnostics) {
    std::vector<const mir::FunctionAssembly*> order;
    for (const auto& function : functions) order.push_back(&function);
    std::ranges::sort(order, [&](const auto* left, const auto* right) {
        return hir::emitted_before(module, left->function, right->function);
    });
    std::string report;
    for (const auto* function : order) {
        const auto& entity = module.function(function->function);
        const auto place = written_location(entity.location);
        if (place.valid()) {
            report += mapped_source_path(options, *place.file) + ':' +
                      std::to_string(place.line) + ':' +
                      std::to_string(place.column) + ':';
        }
        auto usage = function->stack;
        if (const auto it = naked_stack.find(function->function.value); it != naked_stack.end()) {
            usage.bytes += it->second.bytes;
            usage.dynamic |= it->second.dynamic;
        }
        const auto limit = resolved_unsigned(options, "w.frame-larger-than");
        if (usage.bytes > limit || (usage.dynamic && limit < UINT32_MAX)) {
            const auto size = usage.dynamic ? std::string("dynamic size") : std::to_string(usage.bytes) + " bytes";
            diagnostics.report(DiagnosticLevel::Warning, entity.location,
                "stack frame of '" + entity.link_symbol + "' has " + size +
                " [-Wframe-larger-than=" + std::to_string(limit) + "]");
        }
        report += entity.link_symbol + '\t' + std::to_string(usage.bytes) +
                  (usage.dynamic ? "\tdynamic\n" : "\tstatic\n");
    }
    return report;
}

} // namespace cross::native
