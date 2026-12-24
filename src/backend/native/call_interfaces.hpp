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

// Pass constants into private bodies and drop their unread results, leaving
// the changed bodies unsettled. Observe actual substitutions before the
// subsequent MIR cleanup folds them.
bool propagate_call_constants(mir::ManagedModule& managed, const hir::Module& module,
                              CallInterfaces* listing);

// What all calls of a private function agree on becomes part of its body: a
// constant that each of them passes, which the body then may pass on in its
// own calls, and a result that none of them reads. With `rerun`, a change
// runs the MIR passes on every body once more: some targets gain from what
// the first run exposes too late for its own order. False after an error.
bool settle_private_calls(mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                          const CompilerOptions& options, Diagnostics& diagnostics, bool rerun);

} // namespace cross::native
