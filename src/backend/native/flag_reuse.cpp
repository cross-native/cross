// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/flag_reuse.hpp"

#include "backend/native/machine_liveness.hpp"

#include <algorithm>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace cross::native {
namespace {

using machine::Instruction;
using machine::Register;

struct Available {
    const Instruction* producer{};
    FlagEffect effect{};

    // A Result describes the zero and sign of the destination, even if
    // the values that produced it differ from one incoming path to another.
    std::span<const Register> inputs() const {
        return effect == FlagEffect::Result
            ? std::span(producer->defs).first(1) : std::span(producer->uses);
    }

    bool agrees_with(const Available& other) const {
        return producer && other.producer && effect == other.effect &&
               producer->opcode == other.producer->opcode &&
               producer->operands == other.producer->operands &&
               std::ranges::equal(inputs(), other.inputs()) &&
               std::ranges::all_of(inputs(), [](Register r) {
                   return r.kind == machine::RegisterKind::Physical;
               });
    }

    bool invalidated(const machine::Function& fn, const Instruction& op) const {
        if (!producer) return false;
        const auto kills = [&](Register written) {
            if (written.kind == machine::RegisterKind::Virtual) {
                const auto unit = machine::storage_register(fn, written.id);
                if (!unit) return false;
                written.id = unit->value;
            }
            return std::ranges::any_of(inputs(), [&](Register r) { return written.id == r.id; });
        };
        return std::ranges::any_of(op.defs, kills) || std::ranges::any_of(op.clobbers, kills);
    }
};

} // namespace

void reuse_flags(machine::Function& fn, const FlagReusePolicy& policy) {
    using Effect = FlagEffect;
    if (fn.blocks.empty()) return;
    const auto classify = [&](const Instruction& op) {
        if (op.patch || op.frame_effect || op.local_program || op.delay_slot) return Effect::Barrier;
        return policy.effect(op);
    };
    const auto reads = [&](const Instruction& op) {
        return std::ranges::find(op.uses, policy.flags) != op.uses.end();
    };
    std::optional<MachineLiveness> live;
    std::vector<Available> outgoing(fn.blocks.size());
    for (const auto id : machine::reverse_postorder(fn)) {
        auto& block = fn.blocks[id];
        const auto preds = std::span(block.predecessors);
        Available known;
        if (block.id != fn.entry && !fn.frame.begins_at(block.id) &&
            !preds.empty() && std::ranges::none_of(preds, [&](auto pred) { return fn.frame.ends_at(pred); }) &&
            std::ranges::none_of(fn.labels, [&](const auto& label) { return label.block == block.id; })) {
            // Unvisited predecessors (including back edges) and blocks
            // with edge programs export no fact.
            const auto first = outgoing[preds.front().value];
            if (std::ranges::all_of(preds.subspan(1),
                    [&](auto pred) { return first.agrees_with(outgoing[pred.value]); }))
                known = first;
        }

        // A different flag encoding is useful only if all readers up to the
        // next definition can be translated. Never change a live-out encoding.
        std::vector<std::pair<Instruction*, Instruction>> changes;
        const auto translate = [&](std::span<Instruction> tail, FlagRelation relation) {
            changes.clear();
            bool transfer = false;
            for (auto& op : tail) {
                const auto effect = classify(op);
                if (effect == Effect::Barrier || (transfer && effect != Effect::Transfer)) return false;
                if (effect == Effect::Phi) continue;
                transfer = effect == Effect::Transfer;
                if (reads(op)) {
                    auto& trial = changes.emplace_back(&op, op).second;
                    if (!policy.rewrite(trial, relation)) return false;
                }
                if (effect != Effect::Preserve && effect != Effect::Transfer) return !changes.empty();
            }
            if (changes.empty() || std::ranges::any_of(block.edge_programs, [&](const auto& edge) {
                    return std::ranges::any_of(edge.instructions, reads);
                })) return false;
            if (!live) live = compute_liveness(fn, 1, [&](Register reg) -> std::optional<std::size_t> {
                if (reg == policy.flags) return 0;
                return {};
            }, [](const Instruction&) { return false; });
            return !live->blocks[id].out.contains(0);
        };

        // Keep one alternative in this block only. A read of the update's
        // flags or a write to the original operands cancels the alternative.
        Available saved;
        Instruction* update = nullptr;
        bool transfer = false;
        auto code = std::span(block.instructions);
        for (std::size_t i = 0; i < code.size(); ++i) {
            auto& op = code[i];
            const auto effect = classify(op);
            if (transfer && effect != Effect::Transfer) {
                known = {};
                break;
            }
            if (effect == Effect::Phi) continue;
            if (reads(op) || saved.invalidated(fn, op)) saved = {};
            if (effect == Effect::Preserve || effect == Effect::Transfer) {
                transfer = effect == Effect::Transfer;
                if (known.invalidated(fn, op)) known = {};
                continue;
            }
            if (effect == Effect::Barrier) {
                known = saved = {};
                continue;
            }
            if (effect == Effect::Result) {
                saved = {};
                if (policy.neutralize && known.producer && known.effect != Effect::Result &&
                    !reads(op) && !known.invalidated(fn, op)) {
                    saved = known;
                    update = &op;
                }
                known = {&op, effect};
                continue;
            }

            const auto matches = [&](Available state) {
                changes.clear();
                if (!state.producer) return false;
                const auto& prior = *state.producer;
                if (state.effect == Effect::Result)
                    return effect == Effect::Zero && op.uses.front() == prior.defs.front() &&
                           translate(code.subspan(i + 1), FlagRelation::Result);
                if (effect == Effect::Zero && state.effect == Effect::Zero)
                    return op.uses.front() == prior.uses.front();
                if (prior.opcode != op.opcode) return false;
                if (prior.operands == op.operands) return true;
                if (op.operands.size() != 2 || prior.operands.size() != 2 ||
                    prior.operands[0] != op.operands[1] || prior.operands[1] != op.operands[0]) return false;
                return effect == Effect::Test || translate(code.subspan(i + 1), FlagRelation::Swapped);
            };
            bool remove = matches(known);
            if (!remove && matches(saved) && policy.neutralize(*update, op)) {
                known = saved;
                remove = true;
            }
            if (remove) {
                for (auto& [reader, replacement] : changes) *reader = std::move(replacement);
                op.opcode = policy.anchor;
                op.operands.clear();
                op.defs.clear();
                op.uses.clear();
            } else {
                known = {&op, effect};
            }
            saved = {};
        }
        if (block.edge_programs.empty()) outgoing[id] = known;
    }
}

} // namespace cross::native
