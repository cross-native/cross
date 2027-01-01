// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/code_ending.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cross::mir {

// The stack a function uses itself: the most bytes below its caller's
// stack pointer, and whether it also allocates at run time.
struct StackUsage {
    std::uint64_t bytes{};
    bool dynamic{};
};

// Defer annotations until shared exits are final. The printer tracks
// offsets in the original text and the edits that redirect an exit.
struct AssemblyListing {
    virtual ~AssemblyListing() = default;
    virtual void edit(unsigned start, unsigned length, unsigned added,
                      unsigned jump, bool filled) = 0;
    virtual void annotate(std::string& text) = 0;
};

// The assembly of one function followed by its jump tables and literals.
struct FunctionAssembly {
    hir::FunctionId function;
    std::string text;
    StackUsage stack{};
    // The function draws on its unit's shared literal pool.
    bool unit_literals{};
    Endings endings{};
    std::shared_ptr<AssemblyListing> listing{};
};

// Managed functions, after directives that precede every definition.
struct ManagedAssembly {
    std::string header;
    std::vector<FunctionAssembly> functions;
};

} // namespace cross::mir
