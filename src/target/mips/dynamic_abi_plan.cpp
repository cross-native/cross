// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>

namespace cross::mips {

namespace detail {

// A planned dynamic function (plan_dynamic_interfaces) receives the
// parameters its base layout passes whole in one register in its planned
// registers, and passes words in their MIPS III form: the 32-bit integers
// and pointers among its parameters and its result arrive sign-extended,
// as o32 passes them, so neither side extends them again. An `out`
// parameter whose cell it returns, and a parameter it does not read, take
// nothing, and an `inout` one whose cell it returns takes its initial word
// where it would take the channel's address. Its definition and every
// direct call apply the same plan.
void apply_dynamic_plan(const hir::Module& module, const hir::Function& entity,
                        SignatureLayout& layout) {
    if (!entity.dynamic_registers && entity.dynamic_promoted.empty()) return;
    const auto canonical = [&](ValuePiece& piece, std::optional<hir::TypeId> type) {
        const auto kind = type ? module.type(*type).kind : hir::Type::Kind::Pointer;
        if ((kind == hir::Type::Kind::Pointer ||
             (kind == hir::Type::Kind::Builtin && !is_floating(module, *type))) &&
            piece.location.kind == LocationKind::Register && gpr_id(piece.location.reg) &&
            piece.value_bits == 32 && piece.value_bit_offset == 0 &&
            piece.carrier_bits == 64 && piece.extension == AbiExtensionKind::None &&
            piece.promotion == AbiExtensionKind::None) {
            piece.carrier_bits = 32;
            piece.extension = AbiExtensionKind::Sign;
        }
    };
    for (std::size_t index = 0;
         index < layout.call.arguments.size() && index < entity.parameters.size(); ++index) {
        auto& assignment = layout.call.arguments[index];
        if (planned_unread(entity, index) ||
            (planned_output(entity, index) &&
             entity.parameters[index].mode == ParameterMode::Out)) {
            assignment.pieces.clear();
            assignment.shadows.clear();
            assignment.stack_size = 0;
            continue;
        }
        if (assignment.pieces.size() != 1 || !assignment.shadows.empty() ||
            assignment.indirect ||
            assignment.pieces.front().location.kind != LocationKind::Register) {
            continue;
        }
        auto& piece = assignment.pieces.front();
        const bool promoted = index < entity.dynamic_promoted.size() && entity.dynamic_promoted[index];
        if (!entity.dynamic_registers) {
            if (promoted)
                canonical(piece, entity.parameters[index].type);
            continue;
        }
        const auto& planned = *entity.dynamic_registers;
        if (index < planned.size() && !planned[index].empty()) {
            piece.location.reg = planned[index];
        }
        if (promoted && piece.promotion == AbiExtensionKind::None && piece.carrier_bits == 64 &&
            piece.value_bit_offset == 0 && piece.value_bits < 32) {
            piece.promotion = is_signed_integer(module, entity.parameters[index].type)
                ? AbiExtensionKind::Sign : AbiExtensionKind::Zero;
        }
        // An out or inout parameter passes the address of its channel,
        // which its caller computes from its frame base, or a returned
        // inout cell's initial word.
        canonical(piece, entity.parameters[index].mode == ParameterMode::In
                             ? std::optional{entity.parameters[index].type}
                             : std::nullopt);
    }
    if (!entity.dynamic_registers) return;
    for (auto& result : layout.results) {
        if (!result.indirect && result.pieces.size() == 1) {
            canonical(result.pieces.front(), entity.result_type);
        }
    }
}

namespace {

// A planned function always preserves the stack and frame pointers, which
// a caller's frame may need.
bool keeps_preserved(std::string_view name) {
    return name == "sp" || name == "fp";
}

} // namespace

// A sign-extended frame address survives a word restore. Other kept
// registers can pass on narrow views unless callers paid for full width.
bool keeps_whole(const hir::Function& entity, std::string_view name, bool word_addresses) {
    return name == "sp" || (name == "fp" && !word_addresses) ||
           std::ranges::find(entity.dynamic_keep_full, name) != entity.dynamic_keep_full.end();
}

// A planned function preserves, besides those, the s-registers outside its
// free set, which plan_dynamic_interfaces sized against its callers' needs;
// it changes any other register, and its callers, all direct, keep across a
// call only what its exact summary leaves them (doc/spec.md: only values
// live across an edge are preserved).
bool planned_preserves(const hir::Function& entity, std::string_view name) {
    if (keeps_preserved(name)) return true;
    const bool preserved_gpr =
        name.size() == 2 && name[0] == 's' && name[1] >= '0' && name[1] <= '7';
    return preserved_gpr &&
           std::find(entity.dynamic_free.begin(), entity.dynamic_free.end(), name) ==
               entity.dynamic_free.end();
}

bool planned_preserves(const hir::Function& entity, std::string_view name,
                       const machine::Function& body) {
    if (planned_preserves(entity, name)) return true;
    const auto physical = physical_register_id(name);
    return physical && std::ranges::find(body.callee_saved_registers, *physical) !=
               body.callee_saved_registers.end();
}

// A planned function's own contract: none for what it changes freely, and
// the s-registers it keeps only as far as its callees keep them, as an o32
// callee keeps their low words, which its summary passes on to its callers
// unless the planner chose a full-width save. A register that a call
// changes outright is still saved.
void unpreserve_planned(const hir::Function& entity, const native::RegisterFile& file,
                        const machine::Function& function, native::CallPreservation& own,
                        bool word_addresses) {
    if (!entity.dynamic_registers) return;
    for (std::size_t unit = 0; unit < own.preserved_bits.size(); ++unit) {
        const auto name = unit < fpr_physical_base
            ? gpr_name({static_cast<std::uint32_t>(unit)})
            : fpr_name({static_cast<std::uint32_t>(unit)});
        if (!planned_preserves(entity, name, function)) own.preserved_bits[unit] = 0;
    }
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Call) continue;
            const auto call = native::instruction_preservation(file, instruction);
            for (std::size_t unit = 0; unit < fpr_physical_base && unit < own.preserved_bits.size();
                 ++unit) {
                const auto name = gpr_name({static_cast<std::uint32_t>(unit)});
                if (!keeps_whole(entity, name, word_addresses) && call.preserved_bits[unit] != 0) {
                    own.preserved_bits[unit] =
                        std::min(own.preserved_bits[unit], call.preserved_bits[unit]);
                }
            }
        }
    }
}

} // namespace detail

} // namespace cross::mips
