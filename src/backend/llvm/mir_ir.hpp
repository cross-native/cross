// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/mir.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace cross {

inline std::string llvm_label_name(hir::LabelId label) {
    return "cross.label." + std::to_string(label.value);
}

// The LLVM intrinsic of a Cross square root, absolute value, or sign
// transfer on the LLVM floating type `type`, such as `llvm.sqrt.f64`.
inline std::string llvm_floating_intrinsic(mir::IntrinsicOperation operation,
                                           std::string_view type) {
    const std::string_view suffix = type == "float" ? "f32"
        : type == "double" ? "f64" : type == "x86_fp80" ? "f80" : "f128";
    const std::string_view name = operation == mir::IntrinsicOperation::Sqrt ? "sqrt"
        : operation == mir::IntrinsicOperation::Fabs ? "fabs" : "copysign";
    return "llvm." + std::string(name) + "." + std::string(suffix);
}

// The LLVM intrinsic of a Cross bit intrinsic on the LLVM integer type
// `type`, such as `llvm.ctlz.i32`.
inline std::string llvm_bit_intrinsic(mir::IntrinsicOperation operation,
                                      std::string_view type) {
    const std::string_view name = operation == mir::IntrinsicOperation::Clz ? "ctlz"
        : operation == mir::IntrinsicOperation::Ctz ? "cttz"
        : operation == mir::IntrinsicOperation::Popcount ? "ctpop" : "bswap";
    return "llvm." + std::string(name) + "." + std::string(type);
}

struct TargetInfo;

// The LLVM type of an object, array element, or pointee of `type`, including
// the tail padding of a typedef's alignment request.
std::string llvm_storage_type(const hir::Module& hir_module,
                              const TargetInfo* target, hir::TypeId type);

// The attributes, "signext" or "zeroext", of the narrow integer arguments
// of a call with `argument_types` and of its result that the ABI model of
// `signature` promotes; empty where it promotes nothing.
struct LlvmPromotions {
    std::vector<std::string_view> arguments;
    std::string_view result;
};
LlvmPromotions llvm_promotions(const hir::Module& hir_module,
                               const CompilerOptions& options,
                               const hir::FunctionSignature& signature,
                               const std::vector<hir::TypeId>& argument_types);

// An attribute as it precedes a result type and follows a parameter type.
inline std::string attribute_prefix(std::string_view attribute) {
    return attribute.empty() ? std::string{} : std::string(attribute) + ' ';
}
inline std::string attribute_suffix(std::string_view attribute) {
    return attribute.empty() ? std::string{} : ' ' + std::string(attribute);
}

std::string emit_managed_mir_function(const hir::Module& hir_module,
                                      const mir::ManagedFunction& function,
                                      const CompilerOptions& options,
                                      Diagnostics& diagnostics);

} // namespace cross
