// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/abi.hpp"

#include <array>
#include <initializer_list>
#include <string_view>

namespace cross::x86_64 {

// These are expansion roles, never ABI endpoints or implicit operands.
// Change the preference in both the allocator's constraints and the
// expander. The replacement remains an ordinary color elsewhere.
class ExpansionRegisters {
public:
    void select(const machine::Function& function, const Subtarget& target,
                const CompilerOptions& options) {
        changed = false;
        const auto& abi = *abi_model(function.abi);
        if (options.fixed_registers.empty() && options.reserved_registers.empty() &&
            abi.reserved_registers.empty()) return;
        for (unsigned i = 0; i < units.size(); ++i) units[i] = i;
        const auto choose = [&](std::initializer_list<std::string_view> roles,
                                std::initializer_list<std::string_view> alternatives) {
            auto next = alternatives.begin();
            for (const auto role : roles) {
                if (!register_reserved(target.target(), options, abi, role)) continue;
                while (next != alternatives.end()) {
                    const auto name = *next++;
                    const auto id = find_register_view(name)->storage_id;
                    if (register_reserved(target.target(), options, abi, name) ||
                        function.frame.cfa_anchor_register == machine::PhysicalRegisterId{id}) continue;
                    changed = true;
                    units[find_register_view(role)->storage_id] = id;
                    break;
                }
            }
        };
        choose({"r10", "r11", "r9", "r8"}, {"r12", "r13", "r14", "r15", "rbx", "rsi", "rdi"});
        choose({"xmm0", "xmm1", "xmm2", "xmm3", "xmm4"},
               {"xmm15", "xmm14", "xmm13", "xmm12", "xmm11", "xmm10", "xmm9", "xmm8", "xmm7", "xmm6", "xmm5"});
    }

    unsigned unit(unsigned id) const { return changed && id < units.size() ? units[id] : id; }

    machine::Register operator()(machine::Register reg) const {
        reg.id = unit(reg.id);
        return reg;
    }

    bool changed{};
private:
    std::array<unsigned, 21> units{};
};

} // namespace cross::x86_64
