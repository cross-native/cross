// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_call_fields.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

BlockLiveness block_liveness(const ManagedFunction& function) {
    // Each read walks backward from its block until it reaches the block
    // that defines the value, so the work is that of the live sets rather
    // than of blocks times values (path exploration, as in Brandner et al.,
    // "Computing Liveness Sets for SSA-Form Programs"). A value is live into
    // a block that reads it without defining it, or that it is live out of
    // without defining it, and live out of a block that a successor's phi
    // reads it from or whose successor it is live into.
    const auto blocks = function.blocks.size();
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> defining(function.values.size(), none);
    std::vector<std::vector<std::uint32_t>> predecessors(blocks);
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) defining[id.value] = block.id.value;
        for (const auto next : block.terminator.successors) {
            predecessors[next.value].push_back(block.id.value);
        }
    }
    BlockLiveness result;
    result.live_in.resize(blocks);
    result.live_out.resize(blocks);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> entered;
    const auto enter = [&](std::uint32_t block, std::uint32_t value) {
        if (result.live_in[block].insert(value).second) entered.emplace_back(block, value);
    };
    const auto leave = [&](std::uint32_t block, std::uint32_t value) {
        if (result.live_out[block].insert(value).second && defining[value] != block) {
            enter(block, value);
        }
    };
    for (const auto& block : function.blocks) {
        const auto read = [&](ValueId value) {
            if (defining[value.value] != block.id.value) enter(block.id.value, value.value);
        };
        if (block.terminator.value) read(*block.terminator.value);
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Phi) {
                for (const auto& incoming : value.incoming) {
                    leave(incoming.predecessor.value, incoming.value.value);
                }
                continue;
            }
            for (const auto operand : value.operands) read(operand);
            for (const auto& argument : value.call_arguments) {
                if (argument.value) read(*argument.value);
            }
        }
        while (!entered.empty()) {
            const auto [at, value] = entered.back();
            entered.pop_back();
            for (const auto predecessor : predecessors[at]) leave(predecessor, value);
        }
    }
    return result;
}

// The ABIs of the calls in `blocks`, null where unknown.
std::vector<const AbiEntry*> loop_call_abis(const ManagedFunction& function,
                                            const hir::Module& module,
                                            const TargetInfo& target,
                                            const std::unordered_set<std::uint32_t>& blocks) {
    std::vector<const AbiEntry*> result;
    for (const auto block : blocks) {
        for (const auto id : function.blocks[block].values) {
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Call) continue;
            const auto signature = hir::call_signature(module, value.callee, value.call_signature);
            const auto* abi = signature ? find_abi(target, signature->abi) : nullptr;
            if (std::find(result.begin(), result.end(), abi) == result.end())
                result.push_back(abi);
        }
    }
    return result;
}

LoopPressure loop_pressure(const ManagedFunction& function, const RegisterBudget& budget,
                           const BlockLiveness& liveness,
                           const std::unordered_set<std::uint32_t>& blocks,
                           std::span<std::array<unsigned, 2>> block_peaks,
                           bool count_register_units,
                           PressureJoin* join) {
    LoopPressure result;
    const auto used = budget.spills_around_loops() ? values_used_in(function, blocks) : std::unordered_set<std::uint32_t>{};
    // Counting all live values after every instruction repeats the
    // target's type and width queries for each pass through a long live
    // range. Charge a value only as it enters or leaves the set.
    using Pressure = std::array<unsigned, 2>;
    const auto weight = [&](std::uint32_t id) -> Pressure {
        if (budget.spills_around_loops() && !used.contains(id)) return {};
        if (count_register_units && function.values[id].kind == ValueKind::ConstantInteger) return {};
        auto units = budget.weight(ValueId{id});
        if (!count_register_units) for (auto& n : units) n = n == 1;
        return units;
    };
    for (const auto block_id : blocks) {
        const auto& block = function.blocks[block_id];
        auto live = liveness.live_out[block_id];
        if (block.terminator.value) live.insert(block.terminator.value->value);
        Pressure current{};
        const auto add = [&](std::uint32_t id) {
            const auto units = weight(id);
            for (unsigned bank = 0; bank < current.size(); ++bank) current[bank] += units[bank];
        };
        for (const auto id : live) add(id);
        const auto read = [&](ValueId id) {
            if (live.insert(id.value).second) add(id.value);
        };
        const auto observe = [&](Pressure& most) {
            for (unsigned bank = 0; bank < current.size(); ++bank)
                most[bank] = std::max(most[bank], current[bank]);
        };
        auto peak = current;
        for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
            const auto& value = function.values[id->value];
            if (value.kind == ValueKind::Phi) {
                if (!join) read(*id);
                continue;
            }
            if (join && std::ranges::find(join->moved, *id) != join->moved.end()) {
                if (*id == join->first) break;
                continue;
            }
            if (live.erase(id->value)) {
                const auto units = weight(id->value);
                for (unsigned bank = 0; bank < current.size(); ++bank) current[bank] -= units[bank];
            }
            if (value.kind == ValueKind::Call) observe(result.across);
            for (const auto operand : value.operands) read(operand);
            for (const auto& argument : value.call_arguments) {
                if (argument.value) read(*argument.value);
            }
            observe(peak);
            if (join && *id == join->first) break;
        }
        if (join) observe(join->entry);
        for (unsigned bank = 0; bank < peak.size(); ++bank) {
            result.peak[bank] = std::max(result.peak[bank], peak[bank]);
        }
        if (!block_peaks.empty()) block_peaks[block_id] = peak;
    }
    return result;
}

// When the loop neither forms nor holds a register pair, a wide value
// elsewhere in the function need not restrict its allocation palette.
bool loop_uses_integer_pairs(const ManagedFunction& function,
                             const RegisterBudget& budget,
                             const BlockLiveness& liveness,
                             const std::unordered_set<std::uint32_t>& blocks) {
    const auto wide = [&](ValueId id) { return budget.weight(id)[0] > 1; };
    const auto live_wide = [&](std::uint32_t id) { return wide(ValueId{id}); };
    return std::ranges::any_of(blocks, [&](std::uint32_t block) {
        return std::ranges::any_of(function.blocks[block].values, wide) ||
            std::ranges::any_of(liveness.live_in[block], live_wide) ||
            std::ranges::any_of(liveness.live_out[block], live_wide);
    });
}

FieldRegisterRoom field_register_room(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options) {
    const auto budget = std::make_shared<const RegisterBudget>(
        function, module, subtarget, options, 0, std::nullopt, true, true);
    FieldRegisterRoom room;
    if (!budget->modeled()) return room;
    room.weight = [budget](ValueId id) { return budget->weight(id); };
    const auto capacity = budget->capacity();
    const auto liveness = block_liveness(function);
    room.free.resize(function.values.size());
    std::unordered_map<const AbiEntry*, std::array<unsigned, 2>> preserved;
    for (const auto& block : function.blocks) {
        auto live = liveness.live_out[block.id.value];
        std::array<unsigned, 2> pressure{};
        const auto count = [&](ValueId id, bool born) {
            const auto kind = function.values[id.value].kind;
            if (kind == ValueKind::ConstantInteger || kind == ValueKind::SlotAddress ||
                kind == ValueKind::GlobalAddress) return;
            const auto units = budget->weight(id);
            for (unsigned bank = 0; bank < units.size(); ++bank) {
                if (born) pressure[bank] += units[bank];
                else pressure[bank] -= units[bank];
            }
        };
        const auto read = [&](ValueId id) {
            if (live.insert(id.value).second) count(id, true);
        };
        for (const auto id : live) count(ValueId{id}, true);
        if (block.terminator.value) read(*block.terminator.value);
        for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
            const auto& value = function.values[id->value];
            if (live.erase(id->value)) count(*id, false);
            auto available = capacity;
            const auto across = pressure;
            if (value.kind == ValueKind::Call) {
                const auto signature = hir::call_signature(module, value.callee, value.call_signature);
                const auto* abi = signature ? find_abi(subtarget.target(), signature->abi) : nullptr;
                const auto [where, inserted] = preserved.try_emplace(abi);
                if (inserted) where->second = budget->capacity(std::array{abi});
                available = where->second;
            }
            if (value.kind != ValueKind::Phi) {
                for (const auto operand : value.operands) read(operand);
                for (const auto& arg : value.call_arguments) if (arg.value) read(*arg.value);
            }
            const auto& used = value.kind == ValueKind::Call ? across : pressure;
            auto& free = room.free[id->value];
            for (unsigned bank = 0; bank < used.size(); ++bank)
                if (used[bank] < available[bank]) free[bank] = available[bank] - used[bank];
        }
    }
    return room;
}

RegisterPressureQuery loop_register_query(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options) {
    RegisterPressureQuery query;
    if (function.interface_registers)
        query.interface_registers = function.interface_registers(function, module, subtarget, options);
    const auto& entity = module.function(function.source);
    query.interfaces.push_back(find_abi(subtarget.target(), entity.abi));
    query.constrained = entity.naked;
    query.frame_pointer = !options.omit_frame_pointer;
    for (const auto& slot : function.slots) {
        query.constrained |= slot.physical_location.has_value();
        query.frame_pointer |= !subtarget.target().round_overaligned_locals &&
                               slot.minimum_alignment > subtarget.abi_info().stack_alignment;
    }
    for (const auto& value : function.values) {
        const auto& type = module.type(value.type);
        const auto scalar = type.kind == hir::Type::Kind::Vector && type.element
            ? *type.element : value.type;
        if (integer_type(module, scalar) ||
            module.type(scalar).kind == hir::Type::Kind::Pointer) {
            query.integer_bits = std::max(query.integer_bits,
                                          type_bits(module, scalar));
        } else if (floating_type(module, scalar)) {
            query.floating_bits = std::max(query.floating_bits,
                                           type_bits(module, scalar));
        }
        query.constrained |= value.kind == ValueKind::MachineInstruction;
        query.frame_pointer |= value.kind == ValueKind::DynamicAlloca;
        if (value.kind == ValueKind::Call) {
            const auto signature = hir::call_signature(
                module, value.callee, value.call_signature);
            query.interfaces.push_back(signature
                ? find_abi(subtarget.target(), signature->abi) : nullptr);
        }
    }
    return query;
}

bool loop_pressure_fits(const ManagedFunction& function,
                        const hir::Module& module, const Subtarget& subtarget,
                        const CompilerOptions& options,
                        std::span<const BlockId> blocks,
                        unsigned extra_integer, bool entries_only,
                        std::optional<unsigned> integer_bits,
                        unsigned packed_piece_bits, unsigned invariant_vectors,
                        unsigned* saved_vectors) {
    const RegisterBudget budget(function, module, subtarget, options, packed_piece_bits,
                                integer_bits);
    if (!budget.modeled() && !packed_piece_bits) return true;
    const auto vectors = budget.vector_bank();
    auto capacity = budget.capacity();
    if (!budget.modeled() || packed_piece_bits) capacity[vectors] = budget.vector_capacity();
    // Toward CISC, spills fold into memory operands and cost less than
    // the loop overhead unrolling removes; tolerate up to twice the colors.
    for (auto& colors : capacity) {
        colors += colors * std::min(options.risc_cisc_balance, 100U) / 100U;
    }
    // A later LICM can keep all the copied uniform reads live in the
    // output loop. A memory operand cannot supply a lane broadcast on
    // all targets, so use the native palette for these lifetimes.
    if (invariant_vectors)
        capacity[vectors] = budget.vector_capacity();
    // Plans that price saves explicitly must fit physical vector colors,
    // including the preserved part of the palette, without spill credit.
    const auto volatile_vectors = saved_vectors ? budget.volatile_vector_capacity() : 0U;
    if (saved_vectors) {
        *saved_vectors = 0;
        capacity[vectors] = budget.capacity()[vectors];
    }
    // Integer literals fold into instructions or are rematerialized.
    const auto weight = [&](ValueId id) {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::ConstantInteger) return std::array<unsigned, 2>{};
        if (packed_piece_bits && !budget.modeled() && floating_type(module, value.type))
            return std::array<unsigned, 2>{0, 1};
        if (packed_piece_bits && vector_type(module, value.type)) {
            const auto bits = type_bits(module, value.type);
            std::array<unsigned, 2> units{};
            units[vectors] = (bits + packed_piece_bits - 1) / packed_piece_bits;
            return units;
        }
        return budget.weight(id);
    };
    using LiveSet = std::unordered_set<std::uint32_t>;
    const auto liveness = block_liveness(function);
    const auto& live_in = liveness.live_in;
    const auto& live_out = liveness.live_out;
    const auto used = budget.spills_around_loops() ? values_used_in(function, blocks) : LiveSet{};
    const auto fits = [&](const LiveSet& live) {
        std::array<unsigned, 2> pressure{extra_integer, 0};
        pressure[vectors] += invariant_vectors;
        for (const auto id : live) {
            if (budget.spills_around_loops() && !used.contains(id)) continue;
            const auto units = weight(ValueId{id});
            for (unsigned bank = 0; bank < units.size(); ++bank) {
                if (!entries_only || units[bank] == 1) {
                    pressure[bank] += units[bank];
                }
            }
        }
        if (saved_vectors && pressure[vectors] > volatile_vectors)
            *saved_vectors = std::max(*saved_vectors, pressure[vectors] - volatile_vectors);
        return pressure[0] <= capacity[0] && pressure[1] <= capacity[1];
    };
    for (const auto block_id : blocks) {
        const auto& block = function.blocks[block_id.value];
        if (entries_only) {
            auto live = live_in[block_id.value];
            for (const auto id : block.values) {
                if (function.values[id.value].kind == ValueKind::Phi) {
                    live.insert(id.value);
                }
            }
            if (!fits(live)) return false;
            continue;
        }
        auto live = live_out[block_id.value];
        if (block.terminator.value) live.insert(block.terminator.value->value);
        if (!fits(live)) return false;
        for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
            const auto& value = function.values[id->value];
            if (value.kind == ValueKind::Phi) continue;
            live.erase(id->value);
            for (const auto operand : value.operands) live.insert(operand.value);
            if (!fits(live)) return false;
        }
    }
    return true;
}

unsigned packed_output_registers(const ManagedFunction& function, const hir::Module& module,
                                 const Subtarget& target, const CompilerOptions& options, unsigned native_bits) {
    const RegisterBudget budget(function, module, target, options, native_bits);
    return budget.vector_capacity();
}

bool packed_output_pressure_fits(const ManagedFunction& function, const hir::Module& module,
                                 const Subtarget& target, const CompilerOptions& options,
                                 std::span<const BlockId> blocks, unsigned native_bits,
                                 unsigned invariant_vectors, unsigned* saved_vectors) {
    return loop_pressure_fits(function, module, target, options, blocks, 0, false,
                              std::nullopt, native_bits, invariant_vectors, saved_vectors);
}

} // namespace cross::mir
