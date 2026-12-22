// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <map>
#include <ostream>
#include <unordered_map>

namespace cross::native {

void check_data_base_registers(const hir::Module& module, const Subtarget& subtarget,
                               const CompilerOptions& options, Diagnostics& diagnostics);
void check_data_base_calls(const mir::ManagedModule& managed, const hir::Module& module, const Subtarget& subtarget,
                           const CompilerOptions& options, Diagnostics& diagnostics);

// Observations for one compilation group, indexed by the emitted body's ID.
struct CallInterface {
    bool private_layout{};
    bool address_taken{};
    std::string_view fallback{"target-unsupported"};
    std::map<std::size_t, std::string> constants;
    std::vector<std::string> kept;
};

struct CallInterfaces {
    std::unordered_map<std::uint32_t, CallInterface> functions;

    void record_addresses(const mir::ManagedModule& managed, const data::Module& data,
                          const hir::Module& module);
    void print(std::ostream& out, const hir::Function& entity, bool private_abi) const;
};

// Observe actual substitutions before the subsequent MIR cleanup folds them.
bool propagate_call_constants(mir::ManagedModule& managed, const hir::Module& module,
                              CallInterfaces* listing);

} // namespace cross::native
