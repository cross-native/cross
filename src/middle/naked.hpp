// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/hir.hpp"

namespace cross::mir {

bool contains_entry_label(const Statement& statement, bool nested_switch = false);

using EndpointRegisters = std::vector<std::optional<std::string>>;
EndpointRegisters naked_endpoints(const hir::Function& function, EndpointRegisters placed);

bool naked_parameter_on_stack(const hir::Module&, const Subtarget&, const hir::Function&, std::size_t index);

struct NakedMode {
    unsigned bits;
    bool floating;
    bool signed_integer;

    bool operator==(const NakedMode&) const = default;
};
NakedMode naked_mode(const hir::Module& module, hir::TypeId type);
bool naked_register_holds(const hir::Module& module, const TargetInfo& target,
                          std::string_view name, hir::TypeId type, bool exactly);

struct NakedBinding {
    std::optional<std::string> reg;
    NakedMode mode;
};

// A naked tail jump does no transport. Each lowerer supplies the bindings
// visible at the jump, including local register objects.
bool check_naked_tail(const hir::Module& module, const Subtarget& processor, Diagnostics& diagnostics,
                      const hir::Function& caller, const EndpointRegisters& incoming,
                      const hir::Function& callee, const EndpointRegisters& outgoing, const Expr& call,
                      const std::function<std::optional<NakedBinding>(const NameKey&)>& lookup);

} // namespace cross::mir
