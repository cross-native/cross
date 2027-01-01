// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "target/mips/function_plan.hpp"

#include <bitset>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross::mips {

namespace detail {

bool is_address_value(const hir::Module& module, hir::TypeId id);

bool is_vector(const hir::Module& module, hir::TypeId id);

bool summarized(const hir::Function& entity, bool position_independent);

machine::IntegerMode mode_for(const hir::Module& module, hir::TypeId id);

unsigned gpr_preserved_view_bits(const AbiEntry& abi, std::string_view name,
                                 unsigned register_bits);

std::optional<std::string_view> manual_endpoint(const hir::Parameter& parameter, bool output);

std::optional<std::string_view> planned_output(const hir::Function& entity,
                                               std::size_t index);

bool planned_unread(const hir::Function& entity, std::size_t index);

bool returns_cells(const hir::Function& entity);

std::vector<ValuePiece> stack_words(unsigned bits, unsigned word, std::size_t base);

std::optional<ManagedSignatureLayout> base_interface(
    const hir::Module& module, const hir::Function& entity,
    const Subtarget& cpu, const AbiEntry& abi);

using RegisterUnits = std::bitset<64>;

RegisterUnits endpoint_units(const Subtarget& subtarget, std::string_view name, unsigned bits);

std::optional<ValuePiece> scalar_endpoint(const Subtarget& subtarget, const AbiValue& value,
                                         std::string_view name);

bool named_endpoint(const std::optional<std::string>& spelling);

unsigned effective_piece_offset(const ValuePiece& piece,
                                unsigned value_bits, ByteOrder order);

bool register_record_argument(const hir::Module& module, const machine::Function& function,
                               const machine::Instruction& call, std::size_t index,
                               const ArgumentAssignment& assignment);

bool single_register_argument(const ArgumentAssignment& assignment,
                              bool floating, unsigned value_bits,
                              unsigned source_bits,
                              const Subtarget& subtarget);

} // namespace detail

} // namespace cross::mips
