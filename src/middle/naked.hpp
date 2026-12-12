// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/hir.hpp"

namespace cross::mir {

bool contains_entry_label(const Statement& statement, bool nested_switch = false);

using EndpointRegisters = std::vector<std::optional<std::string>>;
EndpointRegisters naked_endpoints(const hir::Function& function, EndpointRegisters placed);

struct NakedBinding {
    std::optional<std::string> reg;
    unsigned bits;
    bool floating;
    bool signed_integer;
};

// A naked tail jump does no transport. Each lowerer supplies the bindings
// visible at the jump, including local register objects.
bool check_naked_tail(const hir::Module& module, const TargetInfo& target, Diagnostics& diagnostics,
                      const hir::Function& caller, const EndpointRegisters& incoming,
                      const hir::Function& callee, const EndpointRegisters& outgoing, const Expr& call,
                      const std::function<std::optional<NakedBinding>(const NameKey&)>& lookup);

} // namespace cross::mir
