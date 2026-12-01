// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/options.hpp"
#include "middle/hir.hpp"

namespace cross::native {

enum class TlsModel { LocalExec, InitialExec, LocalDynamic, GlobalDynamic };

inline bool binds_locally(const hir::Object& object, const CompilerOptions& options) {
    return object.definition && (object.linkage != Linkage::Global ||
        object.visibility != hir::SymbolVisibility::Default || !options.semantic_interposition);
}

inline TlsModel elf_tls_model(const hir::Object& object, const CompilerOptions& options) {
    if (object.tls_model == "local-exec") return TlsModel::LocalExec;
    if (object.tls_model == "initial-exec") return TlsModel::InitialExec;
    if (object.tls_model == "local-dynamic") return TlsModel::LocalDynamic;
    if (object.tls_model == "global-dynamic") return TlsModel::GlobalDynamic;
    if (options.pie) return object.definition ? TlsModel::LocalExec : TlsModel::InitialExec;
    if (options.position_independent)
        return binds_locally(object, options) ? TlsModel::LocalDynamic : TlsModel::GlobalDynamic;
    return object.definition && object.linkage != Linkage::Global ? TlsModel::LocalExec : TlsModel::InitialExec;
}

inline bool uses_tls_descriptor(TlsModel model) {
    return model == TlsModel::LocalDynamic || model == TlsModel::GlobalDynamic;
}

inline bool needs_local_tls_alias(const hir::Object& object, const CompilerOptions& options) {
    return elf_tls_model(object, options) == TlsModel::LocalDynamic && object.definition &&
           object.linkage == Linkage::Global && object.visibility == hir::SymbolVisibility::Default;
}

inline std::string local_tls_alias(const hir::Object& object) {
    return ".Lcross.tls." + std::to_string(object.id.value);
}

} // namespace cross::native
