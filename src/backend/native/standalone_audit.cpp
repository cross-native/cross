// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/standalone_audit.hpp"

#include "common/diagnostic.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"
#include "target/assembly_format.hpp"
#include "target/backend.hpp"

#include <algorithm>
#include <string>
#include <unordered_set>

namespace cross::native {

bool audit_standalone(const machine::Module& machine_module,
                      const hir::Module& hir_module,
                      const TargetBackend& backend, const Subtarget& subtarget,
                      Diagnostics& diagnostics) {
    bool valid = true;
    for (const auto& function : machine_module.functions) {
        std::unordered_set<std::uint32_t> patch_cells;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.patch) patch_cells.insert(instruction.patch->identity);
            }
        }
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto& operand : instruction.operands) {
                    const auto* symbol =
                        std::get_if<machine::SymbolOperand>(&operand);
                    if (!symbol ||
                        (symbol->patch_cell && patch_cells.contains(*symbol->patch_cell)) ||
                        (symbol->jump_table &&
                         *symbol->jump_table < function.jump_tables.size()) ||
                        backend.is_implicit_machine_symbol(*symbol, subtarget)) {
                        continue;
                    }
                    if (symbol->label && symbol->label->value < hir_module.labels.size()) {
                        const auto& label = hir_module.labels.at(symbol->label->value);
                        const auto expected = label.is_global ? label.link_symbol
                            : hir::local_label_symbol(hir_module, label, assembly_local_prefix(subtarget.object_format()));
                        if (symbol->is_function && symbol->function == label.owner &&
                            symbol->name == expected && (label.definition || label.is_global)) continue;
                    }
                    // A canonical reference usually names its declaration
                    // directly. Keep the spelling search for aliases and
                    // for target-generated operands with no source ID.
                    if (!symbol->label) {
                        if (symbol->is_function && symbol->function &&
                            symbol->function->value < hir_module.functions.size() &&
                            hir_module.functions[symbol->function->value].link_symbol == symbol->name) continue;
                        if (!symbol->is_function && symbol->object &&
                            symbol->object->value < hir_module.objects.size() &&
                            hir_module.objects[symbol->object->value].link_symbol == symbol->name) continue;
                    }
                    const bool declared_label = std::any_of(
                        hir_module.labels.begin(), hir_module.labels.end(),
                        [&](const hir::Label& candidate) {
                            return candidate.is_global &&
                                   candidate.link_symbol == symbol->name;
                        });
                    const bool declared = !symbol->label && (declared_label || (symbol->is_function
                        ? std::any_of(
                              hir_module.functions.begin(),
                              hir_module.functions.end(),
                              [&](const hir::Function& candidate) {
                                  return candidate.link_symbol == symbol->name;
                              })
                        : std::any_of(
                              hir_module.objects.begin(),
                              hir_module.objects.end(),
                              [&](const hir::Object& candidate) {
                                  return candidate.link_symbol == symbol->name;
                              })));
                    if (declared) continue;
                    diagnostics.error(
                        instruction.location,
                        "strictly-standalone native lowering introduced "
                        "undeclared " +
                            std::string(symbol->is_function ? "function '" :
                                                              "object '") +
                            symbol->name + "'");
                    valid = false;
                }
            }
        }
    }
    return valid;
}

} // namespace cross::native
