// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/symbols.hpp"

namespace cross::native {

bool own_section(const hir::Function& entity, const CompilerOptions& options) {
    return options.function_sections || entity.retain || entity.mergeable ||
           entity.temperature != hir::FunctionTemperature::Normal;
}

bool preemptible(const hir::Function& entity, const CompilerOptions& options) {
    if (entity.linkage == Linkage::Static) return false;
    if (!entity.definition) return true;
    if (entity.linkage != Linkage::Global || options.pie) return false;
    return options.semantic_interposition;
}

bool preemptible(const hir::Object& entity, const CompilerOptions& options) {
    if (entity.linkage == Linkage::Static || options.direct_external_data) return false;
    if (!entity.definition) return true;
    if (entity.linkage != Linkage::Global || options.pie) return false;
    return options.semantic_interposition;
}

bool reaches_through_got(const hir::Module& module, const CompilerOptions& options,
                         const machine::SymbolOperand& symbol) {
    if (!options.position_independent) return false;
    if (symbol.label && !module.labels.at(symbol.label->value).is_global) return false;
    if (symbol.function) return preemptible(module.function(*symbol.function), options);
    if (symbol.object) return preemptible(module.object(*symbol.object), options);
    return false;
}

std::string patch_cell_label(std::uint32_t identity, std::string_view prefix) {
    return std::string(prefix) + "cross.patch.value." + std::to_string(identity);
}

} // namespace cross::native
