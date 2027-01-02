// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <cstdint>
#include <string_view>

namespace cross::mir {

std::uint64_t storage_size(const hir::Module& module, hir::TypeId id,
                           const TargetInfo& target);

unsigned storage_alignment(const hir::Module& module, hir::TypeId id,
                           const TargetInfo& target);

unsigned access_alignment(const hir::Module& module, hir::TypeId id,
                          const TargetInfo& target);

bool integer_type(const hir::Module& module, hir::TypeId id);

bool unsigned_integer_type(const hir::Module& module, hir::TypeId id);

bool floating_type(const hir::Module& module, hir::TypeId id);

bool pointer_type(const hir::Module& module, hir::TypeId id);

bool vector_type(const hir::Module& module, hir::TypeId id);

bool array_type(const hir::Module& module, hir::TypeId id);

bool vector_integer_type(const hir::Module& module, hir::TypeId id);

bool vector_floating_type(const hir::Module& module, hir::TypeId id);

bool label_type(const hir::Module& module, hir::TypeId id);

bool external_label_transfer(const ManagedFunction& function, const ManagedTerminator& terminator,
                             const hir::Module& module);

bool computed_goto_target(const hir::Label& label);

bool scalar_type(const hir::Module& module, hir::TypeId id);

bool record_value_type(const hir::Module& module, hir::TypeId id);

bool managed_value_type(const hir::Module& module, hir::TypeId id);

bool managed_object_type(const hir::Module& module, hir::TypeId id);

bool atomic_object_type(const hir::Module& module, hir::TypeId id);

bool promotable_scalar_slot(const ManagedSlot& slot,
                            const hir::Module& module);

// A scalar cell, or a vector one, which forwarding or vector lowering puts
// into registers.
bool promotable_slot(const ManagedSlot& slot, const hir::Module& module);

bool atomic_intrinsic(std::string_view name);

bool representation_compatible(const hir::Module& module, hir::TypeId left,
                               hir::TypeId right);

bool unqualified_representation_compatible(const hir::Module& module,
                                           hir::TypeId left,
                                           hir::TypeId right);

bool signed_type(const hir::Module& module, hir::TypeId id);

bool void_type(const hir::Module& module, hir::TypeId id);

} // namespace cross::mir
