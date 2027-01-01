// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::mir {

RegisterPressureQuery loop_register_query(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options);

// The registers of the target's pressure model that values live across a
// loop of a function may take, and how many of them a value takes.
class RegisterBudget {
public:
    RegisterBudget(const ManagedFunction& function, const hir::Module& module,
                   const Subtarget& subtarget, const CompilerOptions& options,
                   unsigned vector_bits = 0, std::optional<unsigned> integer_bits = std::nullopt,
                   bool use_abi = false, bool include_saved = false)
        : function_(function), module_(module), target_(subtarget.target()) {
        const auto* own = find_abi(target_, module.function(function.source).abi);
        const auto* abi = use_abi ? own : nullptr;
        if (const auto describe = target_.cost_model.register_pressure) {
            auto query = loop_register_query(function, module, subtarget, options);
            if (integer_bits) query.integer_bits = *integer_bits;
            const auto model = describe(subtarget, options, query);
            banks_ = {model.integer, model.floating};
            spills_around_loops_ = model.spills_around_loops;
            // Vectors take whole registers.
            if (vector_bits) for (auto& bank : banks_) bank.part_bits = 0;
            modeled_ = true;
        } else if (abi) {
            // Without an allocation palette, use the scalar ABI's volatile
            // registers. Using a preserved register may add a save and restore.
            for (const auto& bank : abi->banks) {
                if (bank.arguments.empty()) continue;
                const auto* arg = find_register(target_, bank.arguments.front());
                if (!arg || (!arg->address_capable && !arg->instruction_vector_values)) continue;
                auto& out = banks_[arg->address_capable ? 0 : 1];
                if (out.register_bits) continue;
                out.register_class = bank.register_class;
                out.register_bits = bank.register_bits;
                out.vector_bits = arg->instruction_vector_values ? bank.register_bits : 0;
                if (include_saved) {
                    // The caller prices interference with the saved registers
                    // separately at the calls a scalar would cross.
                    for (const auto& reg : target_.registers) {
                        if (reg.register_class == bank.register_class && !reg.compiler_owned &&
                            reg.bits == bank.register_bits && reg.instruction_writable)
                            out.registers.push_back(reg.name);
                    }
                    continue;
                }
                for (const auto& name : abi->call_clobbers) {
                    const auto* reg = find_register(target_, name);
                    if (reg && reg->register_class == bank.register_class && !reg->compiler_owned)
                        out.registers.push_back(reg->name);
                }
            }
            modeled_ = !banks_[0].registers.empty();
        } else if (vector_bits) {
            // Without a pressure palette, the ABI and writable vector views
            // still describe which packed registers a leaf can clobber.
            for (const auto& reg : target_.registers) {
                if (reg.bits >= vector_bits && reg.instruction_vector_values &&
                    reg.instruction_writable && !reg.compiler_owned)
                    banks_[1].registers.push_back(reg.name);
            }
        } else {
            return;
        }
        for (unsigned bank = 0; bank < banks_.size(); ++bank) {
            for (const auto name : banks_[bank].registers) {
                const auto* reg = find_register(target_, name);
                if (!reg || (modeled_ && reg->register_class != banks_[bank].register_class) ||
                    !subtarget.supports_registry_feature(reg->feature) ||
                    (own && register_reserved(target_, options, *own, name))) continue;
                const auto reserved = [&](std::string_view symbol) {
                    const auto* other = find_register(target_, symbol);
                    return other && other->storage == reg->storage;
                };
                if (std::any_of(options.data_bases.begin(), options.data_bases.end(),
                        [&](const DataBaseOptions& base) { return reserved(base.base); }) ||
                    std::any_of(function.slots.begin(), function.slots.end(),
                        [&](const ManagedSlot& slot) {
                            return slot.physical_location && reserved(*slot.physical_location);
                        })) {
                    continue;
                }
                auto& storage = storage_[bank];
                if (std::find(storage.begin(), storage.end(), reg->storage) == storage.end())
                    storage.push_back(reg->storage);
            }
        }
    }

    // Whether the target describes its registers.
    [[nodiscard]] bool modeled() const { return modeled_; }

    // Whether values that a loop does not read take none of its registers.
    [[nodiscard]] bool spills_around_loops() const { return spills_around_loops_; }

    [[nodiscard]] unsigned loop_load_interlock(unsigned bank) const {
        return banks_[bank].loop_load_interlock;
    }

    // Colors usable without saving any part of a register on entry.
    [[nodiscard]] unsigned volatile_capacity(unsigned bank) const {
        const auto* abi = find_abi(target_, module_.function(function_.source).abi);
        if (!abi) return 0;
        auto available = clobbered(*abi);
        for (const auto& name : abi->call_preserved_views) {
            if (const auto* reg = find_register(target_, name)) available.erase(reg->storage);
        }
        const auto count = parts(bank) * static_cast<unsigned>(std::count_if(
            storage_[bank].begin(), storage_[bank].end(),
            [&](std::string_view storage) { return available.contains(storage); }));
        const auto scratch = banks_[bank].scratch_registers;
        return count > scratch ? count - scratch : 0U;
    }

    // On whole-GPR vector targets, scalar addresses and packed lanes
    // compete for the same colors.
    [[nodiscard]] unsigned vector_bank() const { return banks_[0].vector_bits ? 0U : 1U; }
    [[nodiscard]] unsigned volatile_vector_capacity() const { return volatile_capacity(vector_bank()); }

    // The registers of a packed loop whose plan does not price saves. Where
    // the allocator spills around loops these are the volatile ones.
    [[nodiscard]] unsigned vector_capacity() const {
        return modeled_ && !spills_around_loops_ ? capacity()[vector_bank()] : volatile_vector_capacity();
    }

    // The colors of each bank, integer and floating, less its scratch
    // colors; across calls of the ABIs `calls` (an unknown one is null),
    // only those that each of them preserves, less its call scratch colors.
    [[nodiscard]] std::array<unsigned, 2> capacity(
        std::span<const AbiEntry* const> calls = {}) const {
        std::array<unsigned, 2> result{};
        for (unsigned bank = 0; bank < banks_.size(); ++bank) {
            const auto& storage = storage_[bank];
            const auto scratch = banks_[bank].scratch_registers;
            const auto colors = parts(bank) * static_cast<unsigned>(storage.size());
            result[bank] = colors > scratch ? colors - scratch : 0U;
            if (calls.empty()) continue;
            const auto preserved = parts(bank) * static_cast<unsigned>(std::count_if(
                storage.begin(), storage.end(), [&](std::string_view held) {
                    return std::all_of(calls.begin(), calls.end(), [&](const AbiEntry* abi) {
                        return abi && !clobbered(*abi).contains(held);
                    });
                }));
            const auto call_scratch = banks_[bank].call_scratch_registers;
            result[bank] = std::min(result[bank], preserved > call_scratch
                ? preserved - call_scratch : 0U);
        }
        return result;
    }

    // The registers of each bank that the value takes.
    [[nodiscard]] std::array<unsigned, 2> weight(ValueId id) const {
        std::array<unsigned, 2> result{};
        const auto& value = function_.values[id.value];
        const auto& type = module_.type(value.type);
        unsigned bank = floating_type(module_, value.type) &&
                        banks_[1].register_bits != 0 ? 1U : 0U;
        auto bits = type_bits(module_, value.type);
        const auto scalar = [&](const RegisterPressureBank& b) { return b.part_bits ? b.part_bits : b.register_bits; };
        unsigned width = scalar(banks_[bank]);
        if (type.kind == hir::Type::Kind::Vector && type.element) {
            const auto packed = vector_bank();
            if (banks_[packed].vector_bits != 0 && bits <= banks_[packed].vector_bits) {
                bank = packed;
                width = banks_[bank].part_bits ? banks_[bank].part_bits : banks_[bank].vector_bits;
            } else {
                bank = floating_type(module_, *type.element) &&
                       banks_[1].register_bits != 0 ? 1U : 0U;
                width = scalar(banks_[bank]);
                if (width != 0) {
                    result[bank] = type.lanes *
                        ((type_bits(module_, *type.element) + width - 1U) / width);
                }
                return result;
            }
        }
        if (width != 0) result[bank] = (bits + width - 1U) / width;
        return result;
    }

private:
    [[nodiscard]] unsigned parts(unsigned bank) const {
        return banks_[bank].part_bits ? banks_[bank].register_bits / banks_[bank].part_bits : 1U;
    }

    // The storage that a call under the ABI changes.
    const std::unordered_set<std::string_view>& clobbered(const AbiEntry& abi) const {
        auto [found, inserted] = clobbered_.try_emplace(&abi);
        if (inserted) {
            for (const auto& name : abi.call_clobbers) {
                const auto* reg = find_register(target_, name);
                found->second.insert(reg ? reg->storage : std::string_view(name));
            }
        }
        return found->second;
    }

    const ManagedFunction& function_;
    const hir::Module& module_;
    const TargetInfo& target_;
    bool modeled_{};
    bool spills_around_loops_{};
    std::array<RegisterPressureBank, 2> banks_{};
    std::array<std::vector<std::string_view>, 2> storage_{};
    mutable std::unordered_map<const AbiEntry*, std::unordered_set<std::string_view>> clobbered_;
};

std::vector<const AbiEntry*> loop_call_abis(const ManagedFunction& function,
                                            const hir::Module& module,
                                            const TargetInfo& target,
                                            const std::unordered_set<std::uint32_t>& blocks);

// The values that these blocks define or read.
std::unordered_set<std::uint32_t> values_used_in(const ManagedFunction& function, const auto& blocks) {
    std::unordered_set<std::uint32_t> used;
    for (const auto id : blocks) {
        const auto& block = function.blocks[BlockId{id}.value];
        for (const auto at : block.values) {
            const auto& value = function.values[at.value];
            used.insert(at.value);
            for (const auto operand : value.operands) used.insert(operand.value);
            for (const auto& edge : value.incoming) used.insert(edge.value.value);
            for (const auto& argument : value.call_arguments)
                if (argument.value) used.insert(argument.value->value);
        }
        if (block.terminator.value) used.insert(block.terminator.value->value);
    }
    return used;
}

// The most values of each bank, as `budget` weighs them, live at once at a
// point of `blocks`, and right after one of their calls, where only the
// registers the calls preserve hold them.
struct LoopPressure {
    std::array<unsigned, 2> peak{};
    std::array<unsigned, 2> across{};
};

// To price motion into predecessors, walk just the prospective join.
// Results of the moved instructions are live at entry wherever the
// remaining body uses them. Their inputs are read on the edges instead.
struct PressureJoin {
    std::optional<ValueId> first;
    std::span<const ValueId> moved;
    std::array<unsigned, 2> entry{};
};

LoopPressure loop_pressure(const ManagedFunction& function, const RegisterBudget& budget,
                           const BlockLiveness& liveness,
                           const std::unordered_set<std::uint32_t>& blocks,
                           std::span<std::array<unsigned, 2>> block_peaks = {},
                           bool count_register_units = false,
                           PressureJoin* join = nullptr);

bool loop_uses_integer_pairs(const ManagedFunction& function,
                             const RegisterBudget& budget,
                             const BlockLiveness& liveness,
                             const std::unordered_set<std::uint32_t>& blocks);

// Whether the values live in `blocks` and `extra_integer` more fit the
// target's registers in each bank, by its register pressure model; with
// `entries_only`, the values live into each block and its phis' results,
// which in a loop's header are the values that stay live across the loop,
// counting those that one register holds: a wider value is a pair that its
// operations load and store, and holds no register across the loop.
bool loop_pressure_fits(const ManagedFunction& function,
                        const hir::Module& module, const Subtarget& subtarget,
                        const CompilerOptions& options,
                        std::span<const BlockId> blocks,
                        unsigned extra_integer, bool entries_only,
                        std::optional<unsigned> integer_bits = std::nullopt,
                        unsigned packed_piece_bits = 0, unsigned invariant_vectors = 0,
                        unsigned* saved_vectors = nullptr);

} // namespace cross::mir
