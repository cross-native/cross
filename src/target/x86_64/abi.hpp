// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/instructions.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace cross::x86_64 {

const AbiEntry* abi_model(AbiId abi);

const AbiRegisterBank* abi_bank(const AbiEntry& abi,
                                std::string_view name);

bool is_vector(const hir::Module& module, hir::TypeId id);

bool is_aggregate(const hir::Module& module, hir::TypeId id);

bool vector_is_floating(const hir::Module& module, hir::TypeId id);

machine::IntegerMode mode_for(const hir::Module& module, hir::TypeId id);

std::int64_t pointer_displacement(const machine::Instruction& value,
                                  std::size_t registers);

unsigned representation_bytes(machine::IntegerMode mode);

unsigned mode_bytes(machine::IntegerMode mode);

unsigned mode_alignment(machine::IntegerMode mode);

unsigned storage_size(const hir::Module& module, hir::TypeId id);

unsigned storage_alignment(const hir::Module& module, hir::TypeId id);

unsigned value_size(const hir::Module& module, hir::TypeId id);

AbiValue abi_value_for(const hir::Module& module, hir::TypeId id,
                       const AbiEntry& abi,
                       ValueTransport transport = ValueTransport::Direct);

std::optional<ReturnAssignment> classify_function_result(
    const hir::Module& module, const hir::Function& entity,
    const Subtarget& subtarget);

std::string indirect_result_home_name(std::size_t index);

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment);

std::vector<std::string> manual_call_registers(const ManualAbiPlan& plan);

struct ParameterStoragePlan {
    std::unordered_set<std::uint16_t> used;
    std::vector<std::optional<std::uint16_t>> direct;
    std::vector<bool> scratch_free_capture;
    bool needs_capture_scratch{};
};

std::optional<SignatureLayout> stable_function_layout(
    const hir::Module& module, const hir::Function& entity, const Subtarget& subtarget);

AbiValue automatic_value(const hir::Module& module, hir::TypeId type,
                         const AbiEntry& abi, bool by_reference);

std::optional<SignatureLayout> classify_abi_layout(
    const AbiEntry& abi, const std::vector<AbiValue>& arguments,
    const std::vector<AbiValue>& results, std::optional<std::size_t> fixed_argument_count,
    AbiFeatureSet features);

bool record_argument_in_memory(const hir::Module& hir_module, const Subtarget& subtarget,
                               const mir::ManagedValue& call, std::size_t index);

} // namespace cross::x86_64
