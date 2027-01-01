// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace cross::x86_64 {

// For -fcheck-machine-writes, and for naked functions, whose bound objects
// no allocation can move: the steps that replace an operation may only
// write registers that hold no other value past it. Call step before each
// operation of a block and after the last. A fused condition reads flags
// that its producer does not declare, and a pair names only one half.
class ExpansionAudit {
public:
    ExpansionAudit(const machine::Function& function, const hir::Module& hir, const CompilerOptions& options,
                   Diagnostics& diagnostics)
        : function_(function), diagnostics_(diagnostics) {
        if (hir.function(function.source).naked || resolved_bool(options, "f.check-machine-writes"))
            live_ = native::unit_liveness(function, flags_storage.value + 1, phi_instruction, true);
    }

    void enter(const machine::Block& block) {
        held_.clear();
        names_.clear();
        locations_.clear();
        next_ = mark_ = 0;
        if (!live_) return;
        held_.resize(block.instructions.size());
        for (const auto& op : block.instructions) {
            names_.push_back(op.opcode);
            locations_.push_back(op.location);
        }
        const auto unit = [&](machine::Register reg) { return register_unit(function_, reg); };
        native::walk_liveness(block, live_->blocks[live_->index(block.id)], unit, phi_instruction,
            [&](std::size_t index, const native::LiveSet&, const native::LiveSet& after) {
                const auto& defs = block.instructions[index].defs;
                if (std::ranges::any_of(defs, [&](const auto& def) {
                        return def.mode.bits > 64 && def.kind == machine::RegisterKind::Virtual &&
                               function_.virtual_register_classes[def.id] != machine::VirtualRegisterClass::Vector;
                    })) return;
                held_[index] = after;
                held_[index].erase(flags_storage.value);
                for (const auto def : defs)
                    if (const auto id = unit(def)) held_[index].erase(*id);
            });
    }

    void step(std::span<const machine::Instruction> code) {
        if (!live_) return;
        for (; next_ && mark_ < code.size(); ++mark_) {
            const auto check = [&](machine::Register reg) {
                const auto id = register_unit(function_, reg);
                if (!id || !held_[next_ - 1].contains(*id)) return;
                // The flat walk has no edge copies and cannot interpret
                // stack shifts. verify_x87_stack follows the edge programs
                // and checks the selected stack operands and ABI depths.
                if (reg.kind == machine::RegisterKind::Physical && reg.mode.bits == 80) return;
                const auto* view = canonical_storage_view({static_cast<std::uint32_t>(*id)});
                const auto name = opcode_name(names_[next_ - 1]);
                diagnostics_.error(locations_[next_ - 1], "expansion of '" + std::string(name.empty() ? "call" : name) +
                    "' overwrites the live register " + std::string(view->name));
            };
            std::ranges::for_each(code[mark_].defs, check);
            std::ranges::for_each(code[mark_].clobbers, check);
        }
        mark_ = code.size();
        ++next_;
    }

private:
    const machine::Function& function_;
    Diagnostics& diagnostics_;
    std::optional<native::MachineLiveness> live_;
    std::vector<native::LiveSet> held_;
    std::vector<machine::TargetOpcodeId> names_;
    std::vector<SourceLocation> locations_;
    std::size_t next_{}, mark_{};
};

bool reads_unit(const machine::Function& function, const machine::Instruction& inst,
                std::size_t unit);

bool edge_reads_unit(const machine::Function& function, const native::MachineLiveness& live,
                     machine::BlockId from, const machine::Block& target, std::size_t unit,
                     const machine::Instruction* replaced_phi = nullptr);

std::vector<unsigned> allocated_value_reads(const machine::Function& function);

bool writes_dword_value(const machine::Instruction& value);

} // namespace cross::x86_64
