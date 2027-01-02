// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/literal_pool.hpp"
#include "middle/mir_share.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"

namespace cross::mips {

namespace detail {

// Whether a symbol's ELF binding is local: a label that is not global, a
// compiler label, or an entity the group defines without global, weak, or
// weakref; a %got of it gives a 64 KiB page that the low part completes.
bool local_symbol(const hir::Module& module, const machine::SymbolOperand& symbol) {
    if (symbol.label) return !module.labels.at(symbol.label->value).is_global;
    // MIR can create a literal directly in the data module. Such an
    // object has a definition in this unit but no source declaration.
    const auto local = [](const auto& entity, bool generated = false) {
        return (entity.definition || generated) && entity.linkage != Linkage::Global &&
               !entity.weak && !entity.weakref_target;
    };
    if (symbol.object) {
        const auto& object = module.object(*symbol.object);
        return local(object, object.literal);
    }
    if (symbol.function) {
        const auto& f = module.function(*symbol.function);
        return local(f, mir::shared_operation(f));
    }
    return true;
}

// Whether code reaches a symbol's address through the GOT: every symbol of
// PIC code; in -mno-shared code those the group does not define, or defines
// weak.
bool got_symbol(PicModel pic, const hir::Module& module,
                const machine::SymbolOperand& symbol) {
    if (pic != PicModel::Executable) return pic == PicModel::Pic;
    if (symbol.label) return false;
    const auto defined = [](const auto& entity, bool generated = false) {
        return (entity.definition || generated) && !entity.weak && !entity.weakref_target;
    };
    if (symbol.object) {
        const auto& object = module.object(*symbol.object);
        return !defined(object, object.literal);
    }
    if (symbol.function) {
        const auto& f = module.function(*symbol.function);
        return !defined(f, mir::shared_operation(f));
    }
    return false;
}

const hir::Object* thread_local_object(const hir::Module& module,
                                       const machine::SymbolOperand& symbol) {
    if (!symbol.object) return nullptr;
    const auto& object = module.object(*symbol.object);
    return object.is_thread_local ? &object : nullptr;
}

// Abicalls supplies the GOT that initial-exec needs. PIC uses this model
// until the target can lower the dynamic TLS resolver ABI.
bool initial_exec(PicModel pic, const CompilerOptions& options, const hir::Object& object) {
    if (pic == PicModel::None) return false;
    if (!object.tls_model.empty()) return object.tls_model == "initial-exec";
    if (options.pie) return !object.definition;
    if (options.position_independent) return true;
    return !(object.definition && object.linkage != Linkage::Global);
}

bool low_addresses(const Subtarget& subtarget, const CompilerOptions& options) {
    return subtarget.has_feature(Feature::Rsp) && options.code_model == CodeModel::Tiny;
}

bool low_constants(const Subtarget& subtarget, const CompilerOptions& options) {
    const auto* base = native::merged_data_base(options, 16);
    return low_addresses(subtarget, options) && base && base->base == "zero";
}

const hir::Object* pcrel_object(const Subtarget& subtarget, const CompilerOptions& options,
                                const hir::Module& module, const machine::SymbolOperand& symbol) {
    if (options.code_model != CodeModel::Tiny || !release6(subtarget) || !symbol.object)
        return nullptr;
    const auto& object = module.object(*symbol.object);
    if (!object.definition || object.is_thread_local || object.weak || object.alias_target ||
        object.weakref_target || object.fixed_address)
        return nullptr;
    if (pic_model(subtarget, options) == PicModel::Pic && !options.pie &&
        object.linkage == Linkage::Global && object.visibility == hir::SymbolVisibility::Default)
        return nullptr;
    return &object;
}

} // namespace detail

} // namespace cross::mips
