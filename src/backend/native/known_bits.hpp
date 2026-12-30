// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

#include <algorithm>
#include <vector>

namespace cross::native {

// Zeros from bit `zero` up, and for `sign` up to 32, copies of bit
// sign - 1 up to bit 31. A bound of 64 knows nothing.
struct KnownBits {
    unsigned zero{64};
    unsigned sign{64};
};

template<class Transfer>
std::vector<KnownBits> known_bits(const machine::Function& function, machine::TargetOpcodeId phi, Transfer transfer) {
    std::vector<KnownBits> known(function.virtual_registers.size());
    // Computed values start knowing everything and only lose what their
    // inputs lack, so a cycle of PHIs settles.
    std::vector<const machine::Instruction*> computed;
    for (const auto& block : function.blocks) {
        for (const auto& i : block.instructions) {
            // Beside its result an instruction may define flags or a carry.
            if (i.defs.empty() || i.defs[0].kind != machine::RegisterKind::Virtual ||
                std::any_of(i.defs.begin() + 1, i.defs.end(), [](const auto& r) {
                    return r.kind == machine::RegisterKind::Virtual;
                }) ||
                function.virtual_register_classes[i.defs[0].id] != machine::VirtualRegisterClass::Integer ||
                (i.kind != machine::InstructionKind::Target && i.kind != machine::InstructionKind::Copy)) continue;
            known[i.defs[0].id] = {0, 1};
            computed.push_back(&i);
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto* i : computed) {
            KnownBits result;
            if (i->opcode == phi) {
                result = {0, 1};
                for (const auto r : i->uses) {
                    const auto incoming = r.kind == machine::RegisterKind::Virtual ? known[r.id] : KnownBits{};
                    result.zero = std::max(result.zero, incoming.zero);
                    result.sign = std::max(result.sign, incoming.sign);
                }
            } else result = transfer(*i, known);
            // A narrow spill can reload zero-extended instead of sign-extended.
            const auto dest = i->defs[0];
            if (dest.mode.bits < 32) result.sign = result.zero < dest.mode.bits ? result.zero + 1U : 64U;
            auto& current = known[dest.id];
            if (result.zero != current.zero || result.sign != current.sign) {
                current = result;
                changed = true;
            }
        }
    }
    return known;
}

inline void replace_with_copy(machine::Instruction& i) {
    machine::Instruction copy;
    copy.kind = machine::InstructionKind::Copy;
    copy.location = i.location;
    copy.inline_site = i.inline_site;
    copy.defs = i.defs;
    copy.uses = i.uses;
    i = std::move(copy);
}

} // namespace cross::native
