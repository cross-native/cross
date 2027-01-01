// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/registers.hpp"
#include "backend/native/debug_info.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross::x86_64 {

const RegisterView* canonical_storage_view(
    machine::PhysicalRegisterId physical) {
    static const auto canonical = [] {
        std::array<const RegisterView*, 64> result{};
        for (const auto& view : register_views()) {
            if ((view.register_class == RegisterClass::integer &&
                 view.bits == 64 && view.name == view.storage_name) ||
                view.register_class == RegisterClass::mask ||
                (view.register_class == RegisterClass::simd &&
                 view.bits == 128 && view.name.starts_with("xmm"))) {
                result[view.storage_id] = &view;
            }
        }
        return result;
    }();
    return physical.value < canonical.size() ? canonical[physical.value] : nullptr;
}

// Explicit function clobbers override the registered preservation contract.
PreservedRegisterRange preserved_register_range(
    const hir::Module& module, const DynamicAbiPlans& dynamic_plans,
    std::optional<hir::FunctionId> direct,
    std::optional<hir::TypeId> signature, const RegisterView& candidate) {
    return dynamic_plans.preserved_ranges(module, direct, signature)[candidate.storage_id];
}

bool boundary_may_clobber(const hir::Module& module,
                          const DynamicAbiPlans& dynamic_plans,
                          hir::FunctionId function,
                          const RegisterView& candidate) {
    const auto range = preserved_register_range(
        module, dynamic_plans, function, std::nullopt, candidate);
    return range.begin == range.end || range.begin >= candidate.bits;
}

const std::vector<const RegisterView*>& canonical_register_views() {
    static const auto result = [] {
        std::vector<const RegisterView*> views;
        for (const auto& view : register_views()) {
            if (view.register_class != RegisterClass::mask &&
                canonical_storage_view({view.storage_id}) == &view)
                views.push_back(&view);
        }
        return views;
    }();
    return result;
}

PreservedRegisterRanges call_preserved_ranges(
    const hir::Module& module, const DynamicAbiPlans& dynamic_plans,
    const machine::Instruction& call) {
    auto ranges = dynamic_plans.preserved_ranges(
        module, call.direct_callee, call.call_signature);
    for (const auto& clobber : call.clobbers) {
        if (clobber.kind != machine::RegisterKind::Physical || clobber.id >= ranges.size())
            continue;
        auto& range = ranges[clobber.id];
        range.begin = std::max(range.begin, unsigned(clobber.mode.bits));
        if (range.begin >= range.end) range = {};
    }
    return ranges;
}

bool register_feature_available(const RegisterView& view,
                                 const Subtarget& subtarget) {
    return view.required_feature == RegisterFeature::base ||
           (view.required_feature == RegisterFeature::avx &&
            subtarget.has_feature(Feature::Avx)) ||
           (view.required_feature == RegisterFeature::avx512f &&
            subtarget.has_feature(Feature::Avx512f));
}

const RegisterView* machine_register_view(
    machine::TargetRegisterViewId id) {
    const auto views = register_views();
    return id.valid() && id.value < views.size() ? &views[id.value] : nullptr;
}

std::optional<machine::TargetRegisterViewId> machine_register_view_id(
    const RegisterView* sought) {
    if (!sought) return std::nullopt;
    const auto views = register_views();
    for (std::size_t index = 0; index < views.size(); ++index) {
        if (&views[index] == sought) {
            if (index >= machine::TargetRegisterViewId::invalid_value) {
                return std::nullopt;
            }
            return machine::TargetRegisterViewId{
                static_cast<std::uint16_t>(index)};
        }
    }
    return std::nullopt;
}

// The general registers, by storage id, whose high byte carries an ABI
// value of its own. Moves of their low byte must leave the rest alone.
std::uint32_t high_byte_storages(const machine::Function& function) {
    std::uint32_t result = 0;
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        std::size_t field = 0;
        switch (decode_opcode(op.opcode)) {
        case Opcode::ScalarMovbHigh: case Opcode::ScalarMovsblHigh: case Opcode::ScalarMovzblHigh:
            field = op.operands.size() - 1;
            break;
        case Opcode::AbiImmediate: field = 1; break;
        case Opcode::AbiLoad: case Opcode::AbiStore: field = 4; break;
        default: return;
        }
        const auto* id = field < op.operands.size() ? std::get_if<machine::ImmediateOperand>(&op.operands[field]) : nullptr;
        const auto* view = id ? machine_register_view({static_cast<std::uint16_t>(id->value)}) : nullptr;
        if (view && view->bit_offset) result |= 1U << view->storage_id;
    });
    return result;
}

std::string register_name(std::string_view storage, unsigned bits) {
    if (storage == "rax") {
        return bits <= 8 ? "%al" : bits <= 16 ? "%ax" :
               bits <= 32 ? "%eax" : "%rax";
    }
    if (storage == "rbx") {
        return bits <= 8 ? "%bl" : bits <= 16 ? "%bx" :
               bits <= 32 ? "%ebx" : "%rbx";
    }
    if (storage == "rbp") {
        return bits <= 8 ? "%bpl" : bits <= 16 ? "%bp" :
               bits <= 32 ? "%ebp" : "%rbp";
    }
    if (storage == "rcx") {
        return bits <= 8 ? "%cl" : bits <= 16 ? "%cx" :
               bits <= 32 ? "%ecx" : "%rcx";
    }
    if (storage == "rdx") {
        return bits <= 8 ? "%dl" : bits <= 16 ? "%dx" :
               bits <= 32 ? "%edx" : "%rdx";
    }
    if (storage == "rsi") {
        return bits <= 8 ? "%sil" : bits <= 16 ? "%si" :
               bits <= 32 ? "%esi" : "%rsi";
    }
    if (storage == "rdi") {
        return bits <= 8 ? "%dil" : bits <= 16 ? "%di" :
               bits <= 32 ? "%edi" : "%rdi";
    }
    if (storage.size() >= 2 && storage.front() == 'r' &&
        storage[1] >= '8' && storage[1] <= '9') {
        return "%" + std::string(storage) +
               (bits <= 8 ? "b" : bits <= 16 ? "w" :
                bits <= 32 ? "d" : "");
    }
    if (storage.starts_with("r1")) {
        return "%" + std::string(storage) +
               (bits <= 8 ? "b" : bits <= 16 ? "w" :
                bits <= 32 ? "d" : "");
    }
    return "%" + std::string(storage);
}

} // namespace cross::x86_64
