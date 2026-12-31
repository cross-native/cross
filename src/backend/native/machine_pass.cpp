// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pass.hpp"

#include "backend/native/variable_locations.hpp"
#include "common/control_flow.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>

namespace cross::native {

bool verify_machine_pass(const machine::Function& function, PhiPredicate is_phi,
                         bool ssa, Diagnostics& diagnostics, OperandPredicate operands) {
    using namespace machine;
    if (!machine::verify_structure(function, diagnostics)) return false;
    const auto fail = [&](SourceLocation location, std::string message) {
        diagnostics.error(location, message);
        return false;
    };
    struct Definition {
        BlockId block;
        std::size_t index;
    };
    std::vector<std::optional<Definition>> definitions;
    std::optional<Dominance> dom;
    if (ssa) {
        definitions.resize(function.virtual_registers.size());
        for (std::size_t b = 0; b < function.blocks.size(); ++b) {
            const auto& block = function.blocks[b];
            if (block.id.value != b)
                return fail(block.location, "machine block ID disagrees with its position");
            for (std::size_t i = 0; i < block.instructions.size(); ++i)
                for (auto reg : block.instructions[i].defs)
                    if (reg.kind == RegisterKind::Virtual)
                        definitions[reg.id] = Definition{block.id, i};
        }
        dom.emplace(function.blocks.size(), function.entry.value,
            [&](std::uint32_t b) -> const auto& { return function.blocks[b].successors; },
            [&](std::uint32_t b) -> const auto& { return function.blocks[b].predecessors; });
    }
    const auto same_class = [&](Register a, Register b) {
        return a.kind != RegisterKind::Virtual || b.kind != RegisterKind::Virtual ||
               function.virtual_register_classes[a.id] == function.virtual_register_classes[b.id];
    };
    for (const auto& block : function.blocks) {
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            const auto& op = block.instructions[i];
            if (operands && !operands(function, op))
                return fail(op.location, "invalid register operands for target instruction");
            const auto available = [&](Register reg, BlockId at, std::size_t before) {
                if (!ssa || reg.kind != RegisterKind::Virtual || !dom->reachable(at.value)) return true;
                const auto& def = definitions[reg.id];
                if (def && (def->block == at ? def->index < before :
                            dom->dominates(def->block.value, at.value))) return true;
                return fail(op.location, "machine virtual register " + std::to_string(reg.id) +
                            (def ? " does not dominate its use" : " has no definition"));
            };
            if (ssa) {
                // Target operands can name a view independently of the
                // instruction's use and definition lists.
                for (const auto& operand : op.operands) {
                    const auto* value = std::get_if<RegisterOperand>(&operand);
                    if (!value) continue;
                    const auto reg = value->value;
                    if (reg.kind != RegisterKind::Virtual) continue;
                    if (reg.id >= function.virtual_registers.size() ||
                        reg.mode != function.virtual_registers[reg.id])
                        return fail(op.location, "machine register operand disagrees with its declaration");
                }
                for (const auto& tie : op.ties)
                    if (!same_class(op.defs[tie.definition], op.uses[tie.use]))
                        return fail(op.location, "tied machine operands disagree on register class");
            }
            if (!is_phi(op)) {
                if (ssa) {
                    for (auto use : op.uses)
                        if (!available(use, block.id, i)) return false;
                }
                continue;
            }
            // Allocation drops undefined inputs and may stage a value
            // through a different register bank or a wider carrier.
            if (op.defs.size() != 1 || op.operands.size() % 2 ||
                (ssa && op.operands.size() != block.predecessors.size() * 2))
                return fail(op.location, "machine phi does not cover its predecessors");
            auto remaining = block.predecessors;
            const auto result = op.defs.front();
            for (std::size_t n = 0; n < op.operands.size(); n += 2) {
                const auto* from = std::get_if<BlockOperand>(&op.operands[n]);
                const auto* input = std::get_if<RegisterOperand>(&op.operands[n + 1]);
                if (!from || !input || std::erase(remaining, from->target) != 1)
                    return fail(op.location, "invalid or repeated machine phi predecessor");
                const auto reg = input->value;
                if (!ssa) continue;
                if (op.uses.size() != op.operands.size() / 2 || op.uses[n / 2] != reg)
                    return fail(op.location, "machine phi input disagrees with its use");
                if (reg.mode != result.mode || !same_class(reg, result))
                    return fail(op.location, "machine phi input width or class disagrees with its result");
                if (!available(reg, from->target, function.blocks[from->target.value].instructions.size()))
                    return false;
            }
        }
    }
    return true;
}

void MachineFunctionPassManager::add(MachinePassInfo info,
                                     MachineFunctionPass pass) {
    infos_.push_back(info);
    passes_.push_back(std::move(pass));
}

bool MachineFunctionPassManager::run(
    machine::Function& function,
    const MachinePassObserver& observer,
    Diagnostics& diagnostics, PhiPredicate is_phi, OperandPredicate operands) const {
    static const bool verify = [] {
        const auto* value = std::getenv("CROSS_VERIFY_MIR");
        return value && std::string_view(value) == "1";
    }();
    bool ssa = true;
    const auto check = [&](std::string_view pass) {
        // A rejected program may have incomplete IR. Leave error
        // recovery to the passes that also run without verification.
        if (diagnostics.errors()) return true;
        if (verify_machine_pass(function, is_phi, ssa, diagnostics, operands)) return true;
        diagnostics.note(function.location, "after machine pass '" + std::string(pass) +
                         "' in '" + function.symbol + "'");
        return false;
    };
    const bool observe = observer.active();
    if (observe) observer.begin(infos_, function);
    if (verify && !check("selection")) return false;
    const auto run_passes = [&]<bool Check>() {
        bool any_changed = false, moving = false;
        for (std::size_t index = 0; index < passes_.size(); ++index) {
            if (!moving && infos_[index].stage == MachineStage::Scheduling) {
                hold_states(function);
                moving = true;
            }
            const bool changed = passes_[index](function);
            any_changed = any_changed || changed;
            if (observe) {
                const auto stage = infos_[index].stage;
                const bool stage_ends = std::none_of(
                    infos_.begin() + static_cast<std::ptrdiff_t>(index) + 1,
                    infos_.end(),
                    [&](const MachinePassInfo& info) { return info.stage == stage; });
                observer.after(infos_[index], function, changed, stage_ends);
            }
            if constexpr (Check) {
                if (infos_[index].ends_ssa) ssa = false;
                if (!check(infos_[index].name)) break;
            }
        }
        return any_changed;
    };
    return verify ? run_passes.template operator()<true>() : run_passes.template operator()<false>();
}

} // namespace cross::native
