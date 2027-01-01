// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/shrink_wrap.hpp"

#include "common/control_flow.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <set>
#include <string>
#include <unordered_set>

namespace cross::machine {
namespace {

bool dense(const Function& function) {
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        if (function.blocks[index].id.value != index) return false;
    }
    return function.entry.value < function.blocks.size();
}

std::size_t block_capacity(const Function& function) {
    std::size_t result = 0;
    for (const auto& block : function.blocks) {
        result = std::max<std::size_t>(result, block.id.value + 1U);
    }
    return result;
}

Dominance dominance(const Function& function) {
    return Dominance(
        function.blocks.size(), function.entry.value,
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].successors;
        },
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].predecessors;
        });
}

std::vector<bool> reachable_from(const Function& function,
                                 std::uint32_t start) {
    std::vector<bool> seen(function.blocks.size());
    std::vector<std::uint32_t> pending{start};
    seen[start] = true;
    while (!pending.empty()) {
        const auto block = pending.back();
        pending.pop_back();
        for (const auto successor : function.blocks[block].successors) {
            if (successor.value < seen.size() && !seen[successor.value]) {
                seen[successor.value] = true;
                pending.push_back(successor.value);
            }
        }
    }
    return seen;
}

// A block dominates everything reachable from it and lies on no cycle exactly
// when its dominance frontier is empty: a frontier block is either reachable
// without passing it or the block itself, reached again. Marks the blocks
// with a nonempty frontier (Cooper, Harvey, and Kennedy's frontier walk).
std::vector<bool> frontier_blocks(const Function& function,
                                  const Dominance& tree) {
    std::vector<bool> result(function.blocks.size());
    for (const auto& block : function.blocks) {
        const auto idom = tree.immediate_dominator(block.id.value);
        if (!idom || block.predecessors.size() < 2) continue;
        for (const auto predecessor : block.predecessors) {
            if (!tree.reachable(predecessor.value)) continue;
            for (auto runner = predecessor.value; runner != *idom;
                 runner = *tree.immediate_dominator(runner)) {
                result[runner] = true;
            }
        }
    }
    return result;
}

// Requires dense blocks and an entry without predecessors.
bool valid_at(const Function& function, const Dominance& tree,
              const std::vector<bool>& frontier, std::uint32_t block) {
    return block != function.entry.value && tree.reachable(block) &&
           !frontier[block];
}

bool placeable(const Function& function) {
    return dense(function) &&
           function.blocks[function.entry.value].predecessors.empty();
}

bool names(const Register& reg, std::uint32_t virtual_id) {
    return reg.kind == RegisterKind::Virtual && reg.id == virtual_id;
}

} // namespace

std::vector<bool> frame_blocks(const Function& function,
                               const InstructionPredicate& is_phi,
                               bool frameless_tail_transfers) {
    std::vector<bool> result(block_capacity(function));
    std::unordered_set<std::uint32_t> framed;
    for (const auto physical : function.callee_saved_registers) {
        framed.insert(physical.value);
    }
    if (function.frame.program) {
        for (const auto& instruction : function.frame.program->prologue) {
            for (const auto& definition : instruction.defs) {
                framed.insert(definition.id);
            }
            if (instruction.frame_effect) {
                for (const auto& transfer :
                     instruction.frame_effect->transfers) {
                    framed.insert(transfer.reg.id);
                }
            }
        }
    }
    const auto in_frame = [&](const Register& reg) {
        if (reg.kind == RegisterKind::Physical) return framed.contains(reg.id);
        if (reg.id >= function.virtual_register_assignments.size()) {
            return true;
        }
        if (const auto& color = function.virtual_register_assignments[reg.id]) {
            return framed.contains(color->value);
        }
        return !rematerialized(function, reg.id);
    };
    const auto any_in_frame = [&](const std::vector<Register>& registers) {
        return std::any_of(registers.begin(), registers.end(), in_frame);
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (is_phi(instruction)) {
                const bool target = any_in_frame(instruction.defs);
                for (std::size_t index = 0;
                     index + 1 < instruction.operands.size(); index += 2) {
                    const auto* predecessor =
                        std::get_if<BlockOperand>(&instruction.operands[index]);
                    const auto* incoming = std::get_if<RegisterOperand>(
                        &instruction.operands[index + 1]);
                    if (predecessor &&
                        predecessor->target.value < result.size() &&
                        (target || !incoming || in_frame(incoming->value))) {
                        result[predecessor->target.value] = true;
                    }
                }
                continue;
            }
            // A sibling's clobbers take effect after the caller exits.
            const bool tail = frameless_tail_transfers && instruction.tail_transfer;
            const bool needs =
                (instruction.kind == InstructionKind::Call && !tail) ||
                any_in_frame(instruction.defs) ||
                any_in_frame(instruction.uses) ||
                (!tail && any_in_frame(instruction.clobbers)) ||
                any_in_frame(instruction.live_across_call) ||
                std::any_of(instruction.operands.begin(),
                            instruction.operands.end(),
                            [&](const Operand& operand) {
                                if (std::holds_alternative<StackSlotOperand>(
                                        operand)) {
                                    return true;
                                }
                                const auto* reg =
                                    std::get_if<RegisterOperand>(&operand);
                                return reg && in_frame(reg->value);
                            });
            if (needs) result[block.id.value] = true;
        }
    }
    return result;
}

bool valid_prologue_block(const Function& function, BlockId block) {
    if (!placeable(function) || block.value >= function.blocks.size()) {
        return false;
    }
    const auto tree = dominance(function);
    return valid_at(function, tree, frontier_blocks(function, tree),
                    block.value);
}

std::optional<BlockId> place_prologue(const Function& function,
                                      const std::vector<bool>& needs_frame) {
    if (!placeable(function)) return std::nullopt;
    const auto entry = function.entry.value;
    const auto tree = dominance(function);
    std::optional<std::uint32_t> block;
    for (std::uint32_t candidate = 0; candidate < function.blocks.size();
         ++candidate) {
        if (candidate >= needs_frame.size() || !needs_frame[candidate] ||
            !tree.reachable(candidate)) {
            continue;
        }
        if (!block) {
            block = candidate;
            continue;
        }
        while (!tree.dominates(*block, candidate)) {
            block = *tree.immediate_dominator(*block);
        }
    }
    if (!block) return std::nullopt;
    const auto frontier = frontier_blocks(function, tree);
    while (*block != entry && !valid_at(function, tree, frontier, *block)) {
        block = *tree.immediate_dominator(*block);
    }
    if (*block == entry) return std::nullopt;
    // Profitable only when some return runs without the prologue.
    const auto region = reachable_from(function, *block);
    for (std::uint32_t other = 0; other < region.size(); ++other) {
        const auto& instructions = function.blocks[other].instructions;
        if (!region[other] && tree.reachable(other) && !instructions.empty() &&
            instructions.back().kind == InstructionKind::Return) {
            return BlockId{*block};
        }
    }
    return std::nullopt;
}

// Frame state on each incoming edge, before the prologue of the
// destination. One visit per block suffices since every incoming edge
// must deliver exactly the same state, including loop backedges.
static std::string frame_states(const Function& function, std::vector<bool>& framed) {
    const auto& frame = function.frame;
    const auto count = function.blocks.size();
    if (!frame.prologue_block || !frame.program || !placeable(function) ||
        frame.elide_incoming_saves || frame.prologue_block->value >= count)
        return "invalid shrink-wrapped frame region";
    std::vector<bool> starts(count), ends(count);
    starts[frame.prologue_block->value] = true;
    for (auto id : frame.other_prologues) {
        if (id.value >= count || starts[id.value]) return "invalid or duplicate frame setup";
        starts[id.value] = true;
    }
    for (auto id : frame.early_epilogues) {
        if (id.value >= count || ends[id.value]) return "invalid or duplicate frame restore";
        ends[id.value] = true;
    }
    std::vector<std::int8_t> state(count, -1);
    state[function.entry.value] = 0;
    std::vector<std::uint32_t> pending{function.entry.value};
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (starts[id] && state[id]) return "frame established twice";
        const bool active = starts[id] || state[id];
        framed[id] = active;
        const auto& block = function.blocks[id];
        if (ends[id] && (!active || block.successors.empty()))
            return "early epilogue without an active frame or continuation";
        const bool leaves = active && !ends[id];
        for (auto succ : block.successors) {
            if (succ.value >= count) return "invalid frame region successor";
            auto& next = state[succ.value];
            if (next < 0) {
                next = leaves;
                pending.push_back(succ.value);
            } else if (next != leaves) {
                return "paths disagree whether the frame is active";
            }
        }
    }
    return {};
}

std::vector<bool> framed_blocks(const Function& function) {
    if (function.frame.regional()) {
        std::vector<bool> active(block_capacity(function), true);
        (void)frame_states(function, active);
        return active;
    }
    std::vector<bool> result(block_capacity(function), true);
    if (!function.frame.prologue_block || !placeable(function) ||
        function.frame.prologue_block->value >= function.blocks.size()) {
        return result;
    }
    const auto from_entry = reachable_from(function, function.entry.value);
    const auto region =
        reachable_from(function, function.frame.prologue_block->value);
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        result[index] = region[index] || !from_entry[index];
    }
    return result;
}

namespace {

// The physical register a reference names, directly or through its
// assignment or home register.
std::optional<std::uint32_t> storage(const Function& function,
                                     const Register& reg) {
    if (reg.kind == RegisterKind::Physical) return reg.id;
    if (reg.kind == RegisterKind::Virtual) {
        if (const auto color = storage_register(function, reg.id)) return color->value;
    }
    return std::nullopt;
}

// The independently writable parts reached by this register view.
unsigned covered_parts(const FrameComponent& component,
                       std::optional<std::uint32_t> physical, unsigned bits) {
    unsigned parts = 0;
    if (physical) {
        for (const auto& view : component.covers) {
            if (view.reg.id == *physical && bits >= view.reg.mode.bits) parts |= view.parts;
        }
    }
    return parts;
}

// Whether this instruction saves or restores the component's register.
} // namespace

bool component_transfer(const Instruction& instruction, const FrameComponent& component,
               FrameOperation operation) {
    return instruction.frame_effect &&
        instruction.frame_effect->operation == operation &&
        std::ranges::any_of(instruction.frame_effect->transfers,
            [&](const FrameTransfer& transfer) { return transfer.reg == component.saved; });
}

// How an instruction other than the component's own saves and restores
// touches its registers: reads one, writes one (a definition or a
// clobber), or changes one, a write or a call's preserved view narrower
// than what the function keeps.
ComponentTouch component_touch(const Function& function, const Instruction& instruction,
            const FrameComponent& component) {
    ComponentTouch result;
    const auto names = [&](const Register& reg) {
        return covered_parts(component, storage(function, reg), reg.mode.bits);
    };
    for (const auto& use : instruction.uses) result.reads |= names(use);
    // A value that lives across a call stays in its register up to the call
    // and from it on, or is stored and reloaded around it.
    for (const auto& live : instruction.live_across_call) {
        result.reads |= names(live);
    }
    for (const auto& operand : instruction.operands) {
        if (const auto* reg = std::get_if<RegisterOperand>(&operand)) {
            result.reads |= names(reg->value);
        }
    }
    for (const auto& definition : instruction.defs) {
        result.writes |= names(definition);
    }
    for (const auto& clobber : instruction.clobbers) {
        result.writes |= names(clobber);
    }
    result.changes = result.writes;
    for (const auto& view : instruction.call_preserved_views) {
        if (names(view) && view.mode.bits < component.kept_bits) {
            result.changes = true;
        }
    }
    return result;
}

bool own_component_transfer(const Instruction& instruction,
                  const FrameComponent& component) {
    return component_transfer(instruction, component, FrameOperation::Save) ||
        component_transfer(instruction, component, FrameOperation::Restore);
}

// PHIs stand first in their block and alone name blocks without ending one.
static bool phi(const Instruction& instruction) {
    return instruction.kind == InstructionKind::Target && !instruction.operands.empty() &&
        std::holds_alternative<BlockOperand>(instruction.operands.front());
}

// The component parts live before instruction `stop`, given the parts
// live after the block. A PHI writes here and reads at the end of each
// predecessor.
unsigned component_live_before(const Function& function, const Block& block,
                               const FrameComponent& component, unsigned live, std::size_t stop) {
    for (auto index = block.instructions.size(); index-- > stop;) {
        const auto& instruction = block.instructions[index];
        if (own_component_transfer(instruction, component)) continue;
        const auto effect = component_touch(function, instruction, component);
        live &= ~effect.writes;
        if (!phi(instruction)) live |= effect.reads;
    }
    return live;
}

// The live parts of the component at the end of each block, by position.
std::vector<unsigned> component_live_out(const Function& function,
                                         const FrameComponent& component) {
    const auto count = function.blocks.size();
    std::vector<unsigned> in(count), out(count);
    for (bool changed = true; changed;) {
        changed = false;
        for (auto block = count; block-- > 0;) {
            unsigned after = 0;
            for (const auto successor : function.blocks[block].successors) {
                if (successor.value >= count) continue;
                after |= in[successor.value];
                for (const auto& instruction : function.blocks[successor.value].instructions) {
                    if (!phi(instruction)) break;
                    for (std::size_t index = 0; index + 1 < instruction.operands.size(); index += 2) {
                        const auto* from = std::get_if<BlockOperand>(&instruction.operands[index]);
                        const auto* value = std::get_if<RegisterOperand>(&instruction.operands[index + 1]);
                        if (from && value && from->target == function.blocks[block].id)
                            after |= covered_parts(component, storage(function, value->value), value->value.mode.bits);
                    }
                }
            }
            const auto before =
                component_live_before(function, function.blocks[block], component, after, 0);
            if (after != out[block] || before != in[block]) {
                out[block] = after;
                in[block] = before;
                changed = true;
            }
        }
    }
    return out;
}

std::vector<std::vector<std::size_t>> component_entry_states(
    const Function& function) {
    std::vector<std::vector<std::size_t>> result(block_capacity(function));
    const auto& components = function.frame.components;
    if (components.empty() || !placeable(function)) return result;
    std::vector<std::optional<std::vector<bool>>> state(function.blocks.size());
    state[function.entry.value] = std::vector<bool>(components.size());
    for (const auto block : reverse_postorder(function)) {
        if (!state[block]) continue;
        auto saved = *state[block];
        for (std::size_t index = 0; index < components.size(); ++index) {
            if (saved[index]) result[block].push_back(index);
        }
        for (const auto& instruction : function.blocks[block].instructions) {
            for (std::size_t index = 0; index < components.size(); ++index) {
                if (component_transfer(instruction, components[index], FrameOperation::Save)) {
                    saved[index] = true;
                } else if (component_transfer(instruction, components[index],
                                     FrameOperation::Restore)) {
                    saved[index] = false;
                }
            }
        }
        for (const auto successor : function.blocks[block].successors) {
            if (successor.value < state.size() && !state[successor.value]) {
                state[successor.value] = saved;
            }
        }
    }
    return result;
}

std::string invalid_components(const Function& function) {
    if (function.frame.regional()) {
        std::vector<bool> active(block_capacity(function), true);
        if (auto error = frame_states(function, active); !error.empty()) return error;
        const auto needs = frame_blocks(function, [](const Instruction&) { return false; }, true);
        for (const auto& block : function.blocks) {
            if (active[block.id.value]) continue;
            if (needs[block.id.value]) return "frame reference outside the active frame";
            for (const auto& edge : block.edge_programs) {
                for (const auto& move : edge.instructions) {
                    if (move.may_load || move.may_store || std::ranges::any_of(move.operands,
                        [](const auto& op) { return std::holds_alternative<StackSlotOperand>(op); }))
                        return "edge references a slot outside the active frame";
                }
            }
        }
    }
    const auto& components = function.frame.components;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (!instruction.frame_effect ||
                instruction.frame_effect->region != FrameRegion::Component) continue;
            const auto& effect = *instruction.frame_effect;
            if ((effect.operation != FrameOperation::Save &&
                 effect.operation != FrameOperation::Restore) || effect.transfers.empty()) {
                return "frame instructions inside blocks must save or restore "
                       "separately wrapped registers";
            }
            const auto expected = frame_instruction(
                instruction.opcode, *instruction.frame_effect, instruction.location);
            if (instruction.defs != expected.defs || instruction.uses != expected.uses ||
                instruction.may_load != expected.may_load ||
                instruction.may_store != expected.may_store ||
                !instruction.has_side_effects || effect.stack_delta != 0 ||
                effect.update != FrameUpdate::None) {
                return "invalid separately wrapped save or restore effects";
            }
            for (const auto& transfer : effect.transfers) {
                const auto* slot = transfer.slot &&
                        transfer.slot->value < function.stack_slots.size()
                    ? &function.stack_slots[transfer.slot->value] : nullptr;
                if (!std::ranges::any_of(components, [&](const FrameComponent& component) {
                        return component.saved == transfer.reg;
                    }) || !slot || slot->kind != StackSlotKind::CalleeSave ||
                    slot->saved_register != transfer.reg || !slot->frame_offset ||
                    *slot->frame_offset != transfer.offset) {
                    return "a separately wrapped save or restore disagrees with its "
                           "register's save slot";
                }
            }
        }
    }
    if (components.empty()) return {};
    if (!placeable(function) || !function.frame.program) {
        return "separately wrapped registers need a frame program and densely "
               "numbered blocks";
    }
    for (const auto* code : {&function.frame.program->prologue,
                             &function.frame.program->epilogue}) {
        for (const auto& instruction : *code) {
            if (!instruction.frame_effect) continue;
            for (const auto& transfer : instruction.frame_effect->transfers) {
                for (const auto& component : components) {
                    if (covered_parts(component, transfer.reg.id, transfer.reg.mode.bits)) {
                        return "the frame program transfers a separately wrapped register";
                    }
                }
            }
        }
    }
    const auto count = function.blocks.size();
    const auto framed = framed_blocks(function);
    const auto order = reverse_postorder(function);
    for (const auto& component : components) {
        const auto out = component_live_out(function, component);
        std::vector<std::int8_t> state(count, -1);
        state[function.entry.value] = 0;
        for (const auto block : order) {
            const auto& value = function.blocks[block];
            bool saved = state[block] > 0;
            for (std::size_t index = 0; index < value.instructions.size(); ++index) {
                const auto& instruction = value.instructions[index];
                if (component_transfer(instruction, component, FrameOperation::Save)) {
                    if (saved || !framed[block]) {
                        return "a separately wrapped register is saved twice or "
                               "outside the frame";
                    }
                    saved = true;
                    continue;
                }
                if (component_transfer(instruction, component, FrameOperation::Restore)) {
                    if (!saved || component_live_before(function, value, component, out[block],
                                              index + 1)) {
                        return "a separately wrapped register is restored while "
                               "not saved or while a value lives in it";
                    }
                    saved = false;
                    continue;
                }
                const auto effect = component_touch(function, instruction, component);
                if ((effect.reads || effect.changes) && !saved) {
                    return "code in block " + std::to_string(block) +
                        " reads or changes separately wrapped register " +
                        std::to_string(component.saved.id) +
                        " outside the blocks that save it";
                }
                if (saved && (instruction.kind == InstructionKind::Return ||
                              (instruction.kind == InstructionKind::Call &&
                               instruction.must_tail))) {
                    return "a return or tail call leaves a separately wrapped "
                           "register unrestored";
                }
            }
            if (saved && function.frame.ends_at(value.id))
                return "frame ends with a separately wrapped register still saved";
            for (const auto successor : value.successors) {
                if (successor.value >= count) continue;
                auto& next = state[successor.value];
                if (next < 0) {
                    next = saved ? 1 : 0;
                } else if ((next > 0) != saved) {
                    return "paths disagree whether a separately wrapped register "
                           "is saved";
                }
            }
        }
    }
    return {};
}

namespace {

// A new virtual register of `original`'s mode and class, with a copy of its
// spill home.
Register copy_register(Function& function, Register original) {
    const auto copy = Register::virtual_register(
        {static_cast<std::uint32_t>(function.virtual_registers.size())},
        original.mode);
    function.virtual_registers.push_back(original.mode);
    function.virtual_register_classes.push_back(
        function.virtual_register_classes[original.id]);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    const auto home = std::find_if(
        function.stack_slots.begin(), function.stack_slots.end(),
        [&](const StackSlot& slot) {
            return slot.spill_for && slot.spill_for->value == original.id;
        });
    if (home != function.stack_slots.end()) {
        StackSlot slot = *home;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.name = "$v" + std::to_string(copy.id);
        slot.spill_for = VirtualRegisterId{copy.id};
        slot.frame_offset.reset();
        slot.frame_color.reset();
        slot.elided = false;
        function.stack_slots.push_back(std::move(slot));
    }
    return copy;
}

} // namespace

bool split_entry_parameters(Function& function,
                            const InstructionPredicate& splittable,
                            const InstructionPredicate& is_phi,
                            const InstructionPredicate& pressure) {
    if (!placeable(function)) return false;
    auto entry = function.entry.value;
    const auto& head = function.blocks[entry];
    if (head.instructions.empty() || head.instructions.back().kind != InstructionKind::ConditionalBranch)
        return false;
    const auto call = [](const Instruction& instruction) { return instruction.kind == InstructionKind::Call; };
    const auto contains = [&](const auto& test) {
        return std::ranges::any_of(function.blocks, [&](const auto& block) {
            return std::ranges::any_of(block.instructions, test);
        });
    };
    // Leave the placement around calls alone. A leaf may instead
    // have long live ranges across a high-pressure instruction.
    const bool leaf = pressure && !contains(call);
    if (leaf && !contains(pressure)) return false;
    const auto barrier = [&](const Instruction& instruction) {
        return leaf ? pressure(instruction) : call(instruction);
    };
    if (std::ranges::any_of(head.instructions, barrier)) return false;
    // A zero-trip return can precede the scalar test guarding a
    // packed loop. Keep the argument in its incoming location through
    // both tests. Do not move a split across a call or a join.
    if (leaf && head.successors.size() == 2) {
        for (auto edge : head.successors) {
            const auto& next = function.blocks[edge.value];
            if (next.predecessors.size() != 1 || next.instructions.empty() ||
                next.instructions.back().kind != InstructionKind::ConditionalBranch ||
                std::ranges::any_of(next.instructions, barrier)) continue;
            const auto other = head.successors[head.successors[0] == edge ? 1 : 0];
            if (!function.blocks[other.value].successors.empty()) continue;
            if (std::ranges::none_of(next.successors, [&](auto arm) {
                    return function.blocks[arm.value].successors.empty();
                })) continue;
            entry = edge.value;
            break;
        }
    }
    const auto tree = dominance(function);
    // A successor entered only from the entry owns the blocks it dominates.
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> owner(function.blocks.size(), none);
    for (const auto successor : function.blocks[entry].successors) {
        if (successor.value >= function.blocks.size() ||
            function.blocks[successor.value].predecessors.size() != 1) {
            continue;
        }
        for (std::uint32_t block = 0; block < owner.size(); ++block) {
            if (tree.dominates(successor.value, block)) {
                owner[block] = successor.value;
            }
        }
    }
    // Shrink-wrapping can avoid the frame on some path only if every barrier
    // lies below one successor; values cross barriers only there.
    std::optional<std::uint32_t> region;
    for (const auto& block : function.blocks) {
        if (!std::any_of(block.instructions.begin(), block.instructions.end(),
                         barrier)) {
            continue;
        }
        if (owner[block.id.value] == none ||
            (region && *region != owner[block.id.value])) {
            return false;
        }
        region = owner[block.id.value];
    }
    if (!region) return false;
    const auto below = [&](std::uint32_t block) {
        return block < owner.size() && owner[block] == *region;
    };
    const auto only_below = [&](mir::BlockId origin) {
        return std::ranges::none_of(function.blocks, [&](const Block& block) {
            return !below(block.id.value) &&
                   std::ranges::find(block.origins, origin) != block.origins.end();
        });
    };

    std::vector<Register> parameters;
    for (const auto& instruction : head.instructions) {
        if (splittable(instruction) && instruction.defs.size() == 1 &&
            instruction.defs.front().kind == RegisterKind::Virtual) {
            parameters.push_back(instruction.defs.front());
        }
    }
    bool changed = false;
    for (const auto parameter : parameters) {
        // Every use outside the entry must lie below one successor, since a
        // use in a join would keep the original live across the barriers. A
        // PHI reads its incoming value at the end of the predecessor.
        std::vector<bool> used(function.blocks.size());
        std::vector<bool> phi_used(function.blocks.size());
        bool joined = false;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (is_phi(instruction)) {
                    for (std::size_t index = 0;
                         index + 1 < instruction.operands.size(); index += 2) {
                        const auto* predecessor = std::get_if<BlockOperand>(
                            &instruction.operands[index]);
                        const auto* incoming = std::get_if<RegisterOperand>(
                            &instruction.operands[index + 1]);
                        if (!incoming ||
                            !names(incoming->value, parameter.id)) {
                            continue;
                        }
                        if (!predecessor ||
                            predecessor->target.value >= owner.size()) {
                            joined = true;
                        } else if (predecessor->target.value != entry) {
                            joined = joined ||
                                owner[predecessor->target.value] == none;
                            phi_used[predecessor->target.value] = true;
                        }
                    }
                    continue;
                }
                if (block.id.value == entry || block.id == function.entry ||
                    std::none_of(instruction.uses.begin(),
                                 instruction.uses.end(),
                                 [&](const Register& use) {
                                     return names(use, parameter.id);
                                 })) {
                    continue;
                }
                joined = joined || owner[block.id.value] == none;
                used[block.id.value] = true;
            }
        }
        if (joined) continue;

        // Liveness below the selected successor, propagated backward from the
        // uses; nothing there redefines the parameter.
        std::vector<bool> live_out(function.blocks.size());
        std::vector<bool> live_in(function.blocks.size());
        std::vector<std::uint32_t> pending;
        for (std::uint32_t block = 0; block < function.blocks.size(); ++block) {
            live_out[block] = phi_used[block];
            live_in[block] = used[block] || phi_used[block];
            if (live_in[block]) pending.push_back(block);
        }
        while (!pending.empty()) {
            const auto block = pending.back();
            pending.pop_back();
            for (const auto predecessor : function.blocks[block].predecessors) {
                if (!below(predecessor.value) || live_out[predecessor.value]) {
                    continue;
                }
                live_out[predecessor.value] = true;
                if (!live_in[predecessor.value]) {
                    live_in[predecessor.value] = true;
                    pending.push_back(predecessor.value);
                }
            }
        }
        bool crosses = false;
        for (std::uint32_t block = 0;
             block < function.blocks.size() && !crosses; ++block) {
            if (!below(block)) continue;
            bool live = live_out[block];
            const auto& instructions = function.blocks[block].instructions;
            for (auto item = instructions.rbegin();
                 item != instructions.rend() && !crosses; ++item) {
                if (barrier(*item) && live) crosses = true;
                if (!is_phi(*item) &&
                    std::any_of(item->uses.begin(), item->uses.end(),
                                [&](const Register& use) {
                                    return names(use, parameter.id);
                                })) {
                    live = true;
                }
            }
        }
        if (!crosses) continue;

        const auto copy = copy_register(function, parameter);

        const auto rename = [&](Register& reg) {
            if (names(reg, parameter.id)) reg = copy;
        };
        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                if (is_phi(instruction)) {
                    instruction.uses.clear();
                    for (std::size_t index = 0;
                         index + 1 < instruction.operands.size(); index += 2) {
                        const auto* predecessor = std::get_if<BlockOperand>(
                            &instruction.operands[index]);
                        auto* incoming = std::get_if<RegisterOperand>(
                            &instruction.operands[index + 1]);
                        if (!incoming) continue;
                        if (predecessor && below(predecessor->target.value)) {
                            rename(incoming->value);
                        }
                        instruction.uses.push_back(incoming->value);
                    }
                    continue;
                }
                if (!below(block.id.value)) continue;
                for (auto& use : instruction.uses) rename(use);
                for (auto& live : instruction.live_across_call) rename(live);
                for (auto& operand : instruction.operands) {
                    if (auto* reg = std::get_if<RegisterOperand>(&operand)) {
                        rename(reg->value);
                    }
                }
            }
        }
        // A debugger finds the parameter's variables there in the copy.
        for (std::size_t state = 0; state < function.debug_origins.size(); ++state) {
            if (!only_below(function.debug_origins[state])) continue;
            for (auto& binding : function.debug_states[state]) {
                if (binding.value && names(*binding.value, parameter.id)) binding.value = copy;
            }
        }
        auto& top = function.blocks[*region].instructions;
        auto position = top.begin();
        while (position != top.end() && is_phi(*position)) ++position;
        Instruction move;
        move.kind = InstructionKind::Copy;
        move.location = position != top.end() ? position->location
                                              : function.location;
        if (position != top.end()) move.inline_site = position->inline_site;
        move.defs.push_back(copy);
        move.uses.push_back(parameter);
        top.insert(position, std::move(move));
        changed = true;
    }
    return changed;
}

bool split_call_arguments(Function& function,
                          const InstructionPredicate& splittable) {
    if (function.entry.value >= function.blocks.size()) return false;
    const auto entry = function.entry.value;
    const auto& head = function.blocks[entry].instructions;
    const auto first_call = std::find_if(
        head.begin(), head.end(), [](const Instruction& instruction) {
            return instruction.kind == InstructionKind::Call;
        });
    if (first_call == head.end()) return false;
    auto call = static_cast<std::size_t>(first_call - head.begin());
    std::vector<Register> parameters;
    for (std::size_t index = 0; index < call; ++index) {
        const auto& instruction = head[index];
        if (splittable(instruction) && instruction.defs.size() == 1 &&
            instruction.defs.front().kind == RegisterKind::Virtual) {
            parameters.push_back(instruction.defs.front());
        }
    }
    // PHI operands are register operands as well as uses.
    const auto reads = [](const Instruction& instruction, std::uint32_t id) {
        return std::any_of(instruction.uses.begin(), instruction.uses.end(),
                           [&](const Register& use) { return names(use, id); });
    };
    bool changed = false;
    for (const auto parameter : parameters) {
        auto& instructions = function.blocks[entry].instructions;
        if (!reads(instructions[call], parameter.id)) continue;
        bool later = false;
        for (const auto& block : function.blocks) {
            const std::size_t from = block.id.value == entry ? call + 1 : 0;
            for (std::size_t index = from;
                 index < block.instructions.size() && !later; ++index) {
                later = reads(block.instructions[index], parameter.id);
            }
        }
        if (!later) continue;
        // The entry dominates every block, so the copy reaches every use
        // after the call; the call itself keeps reading the original.
        const auto copy = copy_register(function, parameter);
        const auto rename = [&](Register& reg) {
            if (names(reg, parameter.id)) reg = copy;
        };
        for (auto& block : function.blocks) {
            const std::size_t from = block.id.value == entry ? call : 0;
            for (std::size_t index = from; index < block.instructions.size();
                 ++index) {
                auto& instruction = block.instructions[index];
                for (auto& live : instruction.live_across_call) rename(live);
                if (block.id.value == entry && index == call) continue;
                for (auto& use : instruction.uses) rename(use);
                for (auto& operand : instruction.operands) {
                    if (auto* reg = std::get_if<RegisterOperand>(&operand)) {
                        rename(reg->value);
                    }
                }
            }
        }
        auto& entry_instructions = function.blocks[entry].instructions;
        Instruction move;
        move.kind = InstructionKind::Copy;
        move.location = entry_instructions[call].location;
        move.inline_site = entry_instructions[call].inline_site;
        move.defs.push_back(copy);
        move.uses.push_back(parameter);
        entry_instructions.insert(
            entry_instructions.begin() + static_cast<std::ptrdiff_t>(call),
            std::move(move));
        ++call;
        changed = true;
    }
    return changed;
}

} // namespace cross::machine
