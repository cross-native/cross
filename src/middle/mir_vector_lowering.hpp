// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "target/subtarget.hpp"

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

// Builds a vector that inserts fill lane by lane from fewer instructions.
// The values that this leaves unread stay for the caller to remove.
bool combine_lane_lists(ManagedFunction& function, hir::Module& module, const Subtarget& target,
                        const CompilerOptions& options);

// Where bytes have no shift by a constant, words shift both at once and a
// mask clears the bits that came from the neighbor. The sign of a byte fills
// in by flipping its shifted sign bit and subtracting it.
bool shift_bytes_in_words(ManagedFunction& function, hir::Module& module, const Subtarget& target);

void split_vector_channels(ManagedFunction& function, hir::Module& module,
                           const Subtarget& target, const VectorChannels& channels);

} // namespace cross::mir
