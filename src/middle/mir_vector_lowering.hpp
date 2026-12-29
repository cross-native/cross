// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <set>
#include <unordered_set>

namespace cross::mir {

// At these boundaries each register-sized part of a wide vector has an
// independent channel. Other boundaries keep the complete memory image.
struct VectorChannels {
    unsigned bits;
    bool returns{};
    std::unordered_set<std::uint32_t> parameters, calls;
    std::set<std::pair<std::uint32_t, unsigned>> stack_arguments;
};

bool combine_vector_fills(ManagedFunction& function, const hir::Module& module);

void split_vector_channels(ManagedFunction& function, hir::Module& module,
                           const Subtarget& target, const VectorChannels& channels);

} // namespace cross::mir
