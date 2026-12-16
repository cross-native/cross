// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_call_liveness.hpp"

#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"

#include <algorithm>
#include <bit>

namespace cross::mir {
namespace {

std::vector<CallLiveness> call_liveness(const ManagedModule& managed,
                                       const hir::Module& module,
                                       const ManagedFunction& function,
                                       bool size_goal) {
    const auto values = function.values.size();
    const auto words = (values + 63U) / 64U;
    using Bits = std::vector<std::uint64_t>;
    Bits tracked(words), wide(words), floating(words);
    for (const auto& value : function.values) {
        switch (value.kind) {
        case ValueKind::ConstantInteger:
        case ValueKind::ConstantFloating:
        case ValueKind::GlobalAddress:
        case ValueKind::FunctionAddress:
        case ValueKind::SlotAddress:
        case ValueKind::LabelAddress:
        case ValueKind::VoidValue:
            continue;
        default:
            break;
        }
        const auto& type = module.type(value.type);
        const auto word = value.id.value / 64U;
        const auto mask = std::uint64_t{1} << (value.id.value % 64U);
        if (type.kind == hir::Type::Kind::Pointer) {
            if (hir::pointer_bits(module, type.address_space) > 32) wide[word] |= mask;
        } else if (type.kind == hir::Type::Kind::Builtin) {
            const auto bytes = builtin_storage_size(type.builtin, module.address_bits, 10);
            if (!bytes || *bytes > 8) continue;
            if (type.builtin == BuiltinType::F32 || type.builtin == BuiltinType::F64 ||
                type.builtin == BuiltinType::Fptr) floating[word] |= mask;
            else if (*bytes > 4) wide[word] |= mask;
        } else continue;
        tracked[word] |= mask;
    }
    const auto set = [&](Bits& bits, ValueId id) {
        if (id.value < values)
            bits[id.value / 64U] |= tracked[id.value / 64U] & (std::uint64_t{1} << (id.value % 64U));
    };
    const auto clear = [&](Bits& bits, ValueId id) {
        if (id.value < values) bits[id.value / 64U] &= ~(std::uint64_t{1} << (id.value % 64U));
    };
    const auto read = [&](const ManagedValue& value, Bits& live) {
        if (value.kind == ValueKind::Phi) return;
        for (const auto operand : value.operands) set(live, operand);
        for (const auto& argument : value.call_arguments) {
            if (argument.value) set(live, *argument.value);
        }
    };

    const auto blocks = function.blocks.size();
    std::unordered_map<std::uint32_t, std::size_t> position;
    for (std::size_t block = 0; block < blocks; ++block) {
        position.emplace(function.blocks[block].id.value, block);
    }
    // Liveness over the CFG; a phi reads its incoming value at the end of
    // that edge's predecessor.
    std::vector<Bits> live_in(blocks, Bits(words));
    std::vector<Bits> live_out(blocks, Bits(words));
    const auto exit_live = [&](std::size_t index) {
        const auto& block = function.blocks[index];
        Bits out(words);
        for (const auto successor : block.terminator.successors) {
            const auto found = position.find(successor.value);
            if (found == position.end()) continue;
            Bits incoming = live_in[found->second];
            for (const auto id : function.blocks[found->second].values) {
                const auto& value = function.values[id.value];
                if (value.kind != ValueKind::Phi) continue;
                for (const auto& entry : value.incoming) {
                    if (entry.predecessor.value == block.id.value) set(incoming, entry.value);
                }
            }
            for (std::size_t word = 0; word < words; ++word) out[word] |= incoming[word];
        }
        return out;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t index = blocks; index-- > 0;) {
            const auto& block = function.blocks[index];
            auto out = exit_live(index);
            auto in = out;
            if (block.terminator.value) set(in, *block.terminator.value);
            for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
                clear(in, *id);
                read(function.values[id->value], in);
            }
            if (out != live_out[index] || in != live_in[index]) {
                live_out[index] = std::move(out);
                live_in[index] = std::move(in);
                changed = true;
            }
        }
    }
    // Use the sampled count, or eight runs for a block in a cycle and
    // one elsewhere. Under a size goal every call weighs one.
    const auto counts = size_goal ? std::vector<sample::BlockCount>{}
                                  : sample_block_counts(managed, function, module);
    std::vector<bool> looped(blocks);
    if (!size_goal && counts.empty()) {
        std::vector<std::vector<BlockId>> edges(blocks);
        for (std::size_t i = 0; i < blocks; ++i) {
            for (auto successor : function.blocks[i].terminator.successors) {
                const auto it = position.find(successor.value);
                if (it != position.end()) edges[i].push_back({static_cast<std::uint32_t>(it->second)});
            }
        }
        const auto component = strongly_connected_components(blocks,
            [&](auto i) -> const auto& { return edges[i]; });
        for (std::size_t i = 0; i < blocks; ++i)
            for (auto next : edges[i])
                if (component[i] == component[next.value]) looped[i] = true;
    }
    const auto paths = return_paths(function, module);
    std::vector<CallLiveness> result;
    for (std::size_t index = 0; index < blocks; ++index) {
        const auto& block = function.blocks[index];
        auto live = live_out[index];
        if (block.terminator.value) set(live, *block.terminator.value);
        for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
            const auto& value = function.values[id->value];
            clear(live, *id);
            if (value.kind == ValueKind::Call) {
                unsigned count = 0, doublewords = 0, fp = 0;
                for (std::size_t i = 0; i < words; ++i) {
                    count += static_cast<unsigned>(std::popcount(live[i] & ~floating[i]));
                    fp += static_cast<unsigned>(std::popcount(live[i] & floating[i]));
                    doublewords += static_cast<unsigned>(std::popcount(live[i] & wide[i]));
                }
                const std::uint64_t frequency = index < counts.size() ? counts[index].executions
                    : size_goal || !looped[index] ? 1U : 8U;
                result.push_back({*id, value.callee, count, doublewords, fp, frequency,
                                  block.id, paths.contains(block.id)});
            }
            read(value, live);
        }
    }
    return result;
}

} // namespace

CallPressure::CallPressure(const ManagedModule& managed, const hir::Module& module,
                           const std::unordered_map<std::uint32_t, std::size_t>& indices,
                           bool size_goal)
    : calls_of(managed.functions.size()), sites_of(managed.functions.size()) {
    for (std::size_t index = 0; index < managed.functions.size(); ++index) {
        const auto& body = managed.functions[index];
        if (std::ranges::none_of(body.values, [](const auto& value) {
                return value.kind == ValueKind::Call;
            })) continue;
        calls_of[index] = call_liveness(managed, module, body, size_goal);
        for (const auto& call : calls_of[index]) {
            if (!call.callee) continue;
            const auto found = indices.find(call.callee->value);
            if (found != indices.end()) sites_of[found->second].push_back({call, index});
        }
    }
}

std::uint64_t entry_runs(const ManagedModule& managed, const hir::Module& module,
                         const ManagedFunction& body, std::span<const CallSite> sites,
                         bool size_goal) {
    if (size_goal) return 1;
    const auto samples = sample_block_counts(managed, body, module);
    if (!samples.empty()) return samples[body.entry.value].executions;
    std::uint64_t runs = 0;
    for (const auto& site : sites) runs += site.frequency;
    return std::max<std::uint64_t>(runs, 1);
}

} // namespace cross::mir
