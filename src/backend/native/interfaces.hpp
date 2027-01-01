// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Source types as machine values and the classification of function
// interfaces by the ABI models, for selection and frame lowering. No ABI name
// selects code: placements come from the interpreter over the models, and
// what a register can carry from the target's register descriptions.

#include "middle/hir.hpp"
#include "target/abi_lowering.hpp"
#include "target/subtarget.hpp"

#include <optional>
#include <span>

namespace cross::native::interfaces {

inline bool supplies_signed_word(const ValuePiece& piece, unsigned bits) {
    return bits == 32 && piece.carrier_bits == 32 && piece.extension == AbiExtensionKind::Sign;
}

// Records and arrays, which live in memory.
[[nodiscard]] bool is_aggregate(const hir::Module& module, hir::TypeId id);
[[nodiscard]] bool is_vector(const hir::Module& module, hir::TypeId id);
// Integers, bool, pointers, and labels of at most 64 bits: the values the
// backend keeps in general registers.
[[nodiscard]] bool is_general_scalar(const hir::Module& module, hir::TypeId id);
// The software format that crosses a 32-bit interface in four core words.
inline std::optional<hir::TypeId> four_word_float(const hir::Module& module, const Subtarget& cpu) {
    const auto expansion = cpu.target().software_float_expansion;
    if (cpu.selected_integer_bits() == 32 && expansion && software_float_width(expansion(cpu, true), 128))
        return module.builtin(BuiltinType::F128);
    return {};
}
[[nodiscard]] unsigned storage_size(const hir::Module& module, hir::TypeId id,
                                    const TargetInfo& target);

// The model entry of an ABI of the target's architecture, or none.
[[nodiscard]] const AbiEntry* abi_model(AbiId id, const TargetInfo& target);

[[nodiscard]] std::optional<std::string_view> manual_register(const std::optional<std::string>& location);

// Whether a planned function does not read its parameter `index`, which
// its callers then do not pass (plan_dynamic_interfaces).
bool planned_unread(const hir::Function& function, std::size_t index);

// The register in which a planned function returns the final cell of its
// `out` or `inout` parameter `index` instead of storing it through the
// channel (plan_dynamic_interfaces).
[[nodiscard]] std::optional<std::string_view> planned_output(const hir::Function& function,
                                                             std::size_t index);
[[nodiscard]] bool returns_cells(const hir::Function& function);

// Overlays the plan of a dynamic function on a classification of its
// interface: a parameter it does not read, and an `out` parameter whose cell
// it returns, take no piece, and an `inout` one whose cell it returns takes
// its initial value where it would take the channel's address. Its
// definition and its direct calls apply the same plan.
void apply_dynamic_plan(const hir::Module& module, const hir::Function& function,
                        SignatureLayout& layout);

// Direct outputs are read after the call. Indirect outputs carry a
// pointer at entry, independently of the initial value's endpoint.
using ParameterOutputs = std::vector<std::optional<ValuePiece>>;

// The register that delivers an output or result of a manual interface.
[[nodiscard]] std::optional<std::string_view> output_register(const TargetInfo& target,
                                                              const std::optional<std::string>& location);

// The interface of a function definition under `abi`, with its plan.
[[nodiscard]] std::optional<SignatureLayout> classify_function(
    const hir::Module& module, const hir::Function& function, const Subtarget& subtarget,
    const AbiEntry& abi, ParameterOutputs* outputs = nullptr);

// The interface of a call through `signature`, with the call's argument
// types when given.
[[nodiscard]] SignatureClassificationResult classify_call(
    const hir::Module& module, const Subtarget& subtarget,
    const hir::FunctionSignature& signature, const AbiEntry& abi,
    std::span<const hir::TypeId> actual_types = {}, ParameterOutputs* outputs = nullptr);

} // namespace cross::native::interfaces
