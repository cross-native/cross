// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_transform.hpp"

#include "backend/native/machine_liveness.hpp"
#include "common/control_flow.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::native {

void elide_redundant_physical_copies(machine::Function& function, const PhysicalCopyPolicy& policy) {
    const auto unit_count = policy.unit_count;
    // Single-predecessor edges form trees rooted at entries and joins.
    // A source label can admit transfers outside the ordinary CFG.
    std::unordered_multimap<unsigned, machine::Block*> children;
    std::vector<std::pair<machine::Block*, std::vector<unsigned>>> pending;
    for (auto& block : function.blocks) {
        if (block.id != function.entry && block.predecessors.size() == 1 && function.labels.empty() &&
            (!function.frame.begins_at(block.id) || function.frame.regional()))
            children.emplace(block.predecessors.front().value, &block);
        else
            pending.emplace_back(&block, std::vector<unsigned>{});
    }

    unsigned next = unit_count;
    // The number of each value's zero-extended word, which is its own.
    std::unordered_map<unsigned, unsigned> extended;
    while (!pending.empty()) {
        auto [block, values] = std::move(pending.back());
        pending.pop_back();
        const auto invalidate = [&](const machine::Instruction& instruction) {
            if (values.empty()) return;
            const auto forget = [&](const auto& registers) {
                for (const auto reg : registers) {
                    const auto unit = reg.kind == machine::RegisterKind::Physical
                        ? std::optional(machine::PhysicalRegisterId{reg.id})
                        : machine::storage_register(function, reg.id);
                    if (unit && unit->value < unit_count) values[unit->value] = next++;
                }
            };
            forget(instruction.defs);
            forget(instruction.clobbers);
            if (policy.consumes && policy.consumes(instruction)) forget(instruction.uses);
        };
        // A fixed frame transfer does not affect unrelated copies.
        // Forget just its writes, as if the words were already here.
        if (function.frame.regional() && function.frame.begins_at(block->id))
            for (const auto& setup : function.frame.program->prologue) invalidate(setup);
        for (auto& instruction : block->instructions) {
            if (instruction.patch || instruction.frame_effect || instruction.local_program ||
                instruction.delay_slot || policy.barrier(instruction)) {
                values.clear();
                continue;
            }
            if (policy.marker && policy.marker(instruction)) continue;
            const bool extends = policy.extending_copy && policy.extending_copy(instruction);
            if (extends || policy.full_copy(instruction)) {
                const auto to = instruction.defs.front();
                const auto from = instruction.uses.front();
                if (to.id == from.id && !extends) continue;
                if (values.empty()) {
                    values.resize(unit_count);
                    std::iota(values.begin(), values.end(), 0U);
                }
                auto value = values[from.id];
                if (extends) {
                    auto word = extended[value];
                    if (!word) {
                        word = next++;
                        extended[value] = extended[word] = word;
                    }
                    value = word;
                }
                // Keep the instruction as a location anchor for debug info.
                if (values[to.id] == value) {
                    if (policy.elide) policy.elide(instruction);
                    else instruction.uses.front() = to;
                }
                values[to.id] = value;
            } else {
                invalidate(instruction);
            }
        }
        if (function.frame.ends_at(block->id))
            for (const auto& restore : function.frame.program->epilogue) invalidate(restore);
        if (!block->edge_programs.empty()) values.clear();
        const auto [first, last] = children.equal_range(block->id.value);
        for (auto it = first; it != last; ++it) pending.emplace_back(it->second, values);
    }
}

void fold_frame_offsets(machine::Function& function, machine::TargetOpcodeId address,
                        machine::TargetOpcodeId add, machine::TargetOpcodeId subtract,
                        const MachineInstructionPredicate& is_phi,
                        const std::function<bool(const machine::StackSlot&, std::int32_t,
                                                 std::int32_t)>& encodable) {
    using namespace machine;
    if (function.stack_slots.empty()) return;
    std::vector<unsigned> uses;
    const auto single_use = [&](Register reg) {
        if (uses.empty()) {
            uses.resize(function.virtual_registers.size());
            for_each_instruction(function, [&](const Instruction& instruction) {
                for (const auto operand : instruction.uses)
                    if (operand.kind == RegisterKind::Virtual) ++uses[operand.id];
            });
        }
        return uses[reg.id] == 1;
    };
    const auto allocated = [&](Register reg) {
        return reg.kind == RegisterKind::Virtual && function.virtual_register_assignments[reg.id];
    };
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t i = 0; i < code.size(); ++i) {
            auto& base = code[i];
            if (base.kind != InstructionKind::Target || base.opcode != address ||
                base.defs.size() != 1 || base.operands.size() != 1 || base.delay_slot ||
                !allocated(base.defs.front()) || !single_use(base.defs.front())) continue;
            // Late expansions can already read the allocated register
            // directly, e.g. vector stores initializing an array.
            const auto unit = *function.virtual_register_assignments[base.defs.front().id];
            const auto aliases = [&](Register reg) {
                return reg.kind == RegisterKind::Physical ? reg.id == unit.value
                                                         : storage_register(function, reg.id) == unit;
            };
            const auto writes = [&](const Instruction& op) {
                return std::ranges::any_of(op.defs, aliases) || std::ranges::any_of(op.clobbers, aliases);
            };
            // Form the address at its use, where the destination is free.
            // Only cross ordinary instructions in a fixed frame.
            auto j = i + 1;
            while (j < code.size() && code[j].kind == InstructionKind::Target &&
                   !function.frame.dynamic_stack && !function.frame.program->target_stack_effects &&
                   !code[j].frame_effect && (!code[j].has_side_effects || code[j].may_store) &&
                   !writes(code[j]) && !std::ranges::any_of(code[j].uses, aliases)) ++j;
            if (j == code.size()) continue;
            auto& sum = code[j];
            if (sum.kind != InstructionKind::Target || (sum.opcode != add && sum.opcode != subtract) ||
                sum.uses != base.defs || sum.defs.size() != 1 || sum.operands.size() != 2 ||
                !allocated(sum.defs.front()) || sum.defs.front().mode != base.defs.front().mode ||
                sum.result_extension != ExtensionKind::None || sum.has_side_effects ||
                !sum.clobbers.empty() || sum.delay_slot || sum.patch) continue;
            auto* stack = std::get_if<StackSlotOperand>(&base.operands.front());
            const auto* literal = std::get_if<ImmediateOperand>(&sum.operands.back());
            if (!stack || !literal) continue;
            const auto& slot = function.stack_slots[stack->slot.value];
            const auto amount = sum.opcode == subtract ? -literal->value : literal->value;
            const auto offset = static_cast<std::int64_t>(amount + static_cast<std::uint64_t>(stack->offset));
            if (!slot.frame_offset || !std::in_range<std::int32_t>(offset) ||
                !encodable(slot, stack->offset, static_cast<std::int32_t>(offset))) continue;
            // When the sum goes elsewhere, the old register must also
            // be dead afterwards, including on outgoing edges.
            const auto live_after = [&] {
                if (writes(sum)) return false;
                for (auto k = j + 1; k < code.size(); ++k) {
                    if (std::ranges::any_of(code[k].uses, aliases)) return true;
                    if (writes(code[k])) return false;
                }
                if (block.successors.empty()) return false;
                const auto live = compute_liveness(function, 1,
                    [&](Register reg) -> std::optional<std::size_t> {
                        if (aliases(reg)) return 0;
                        return std::nullopt;
                    }, is_phi);
                return live.blocks[live.index(block.id)].out.contains(0);
            };
            if (live_after()) continue;
            stack->offset = static_cast<std::int32_t>(offset);
            base.defs = sum.defs;
            base.location = sum.location;
            base.inline_site = sum.inline_site;
            base.take_debug_place(sum);
            base.debug_definition = sum.debug_definition;
            sum = std::move(base);
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(i));
            --i;
        }
    }
}

void erase_implicit_defs(machine::Function& function) {
    for (auto& block : function.blocks)
        std::erase_if(block.instructions, [](const machine::Instruction& op) {
            return op.kind == machine::InstructionKind::ImplicitDef;
        });
}

bool place_implicit_defs(machine::Function& function, const MachineInstructionPredicate& is_phi) {
    using namespace machine;
    std::unordered_set<std::uint32_t> undefined;
    for (const auto& block : function.blocks) for (const auto& op : block.instructions)
        if (op.kind == InstructionKind::ImplicitDef) undefined.insert(op.defs.front().id);
    if (undefined.empty()) return false;
    const auto implicit = [&](Register r) {
        return r.kind == RegisterKind::Virtual && undefined.contains(r.id);
    };
    std::unordered_set<std::uint32_t> placed;
    for (auto& block : function.blocks) {
        std::vector<Instruction> code;
        // The instructions of an expansion must all read the same bits.
        // Only a call ends what they share.
        std::unordered_map<std::uint32_t, Register> shared;
        for (auto& op : block.instructions) {
            if (op.kind == InstructionKind::ImplicitDef) continue;
            if (is_phi(op)) {
                for (std::size_t i = op.uses.size(); i-- > 0;) {
                    if (!implicit(op.uses[i])) continue;
                    const auto index = static_cast<std::ptrdiff_t>(i);
                    op.uses.erase(op.uses.begin() + index);
                    const auto at = op.operands.begin() + 2 * index;
                    op.operands.erase(at, at + 2);
                }
            } else {
                const auto uses = op.uses;
                for (auto it = uses.begin(); it != uses.end(); ++it) {
                    if (!implicit(*it) || std::find(uses.begin(), it, *it) != it) continue;
                    const auto [at, added] = shared.try_emplace(it->id, *it);
                    if (added) {
                        at->second.mode = function.virtual_registers[it->id];
                        if (!placed.insert(it->id).second) at->second = clone_register(function, at->second);
                        code.push_back(implicit_def(at->second, op.location));
                    }
                    if (at->second.id == it->id) continue;
                    auto value = at->second;
                    value.mode = it->mode;
                    std::ranges::replace(op.uses, *it, value);
                    for (auto& operand : op.operands)
                        if (auto* reg = std::get_if<RegisterOperand>(&operand); reg && reg->value == *it)
                            reg->value = value;
                }
            }
            if (op.kind == InstructionKind::Call) shared.clear();
            code.push_back(std::move(op));
        }
        block.instructions = std::move(code);
    }
    return true;
}

bool forward_spill_loads(machine::Function& function,
                        const SpillForwardingPolicy& policy) {
    bool has_store = false;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            const auto access = policy.access(instruction);
            has_store |= access && !access->load;
        }
    }
    if (!has_store) return false;
    bool changed = false;
    // Keep a stored value in the reload's destination before the source is
    // overwritten, if that destination is untouched throughout the gap.
    if (policy.touches) {
        for (auto& block : function.blocks) {
            auto& code = block.instructions;
            for (std::size_t i = 0; i < code.size(); ++i) {
                const auto load = policy.access(code[i]);
                if (!load || !load->load) continue;
                for (std::size_t j = i; j-- > 0;) {
                    const auto store = policy.access(code[j]);
                    if (store && !store->load && store->home == load->home &&
                        store->value.mode == load->value.mode &&
                        function.virtual_register_classes[store->value.id] ==
                            function.virtual_register_classes[load->value.id]) {
                        auto copy = code[i];
                        copy.kind = machine::InstructionKind::Copy;
                        copy.opcode = {};
                        copy.operands.clear();
                        copy.uses = {store->value};
                        copy.may_load = false;
                        code.erase(code.begin() + static_cast<std::ptrdiff_t>(i));
                        code.insert(code.begin() + static_cast<std::ptrdiff_t>(j + 1),
                                    std::move(copy));
                        changed = true;
                        break;
                    }
                    if (policy.touches(code[j], load->value) ||
                        policy.invalidates(code[j], *load)) break;
                }
            }
        }
    }
    struct Available {
        machine::StackSlotOperand home;
        machine::Register value;
        bool operator==(const Available&) const = default;
    };
    using State = std::map<std::uint32_t, Available>;
    std::vector<std::optional<State>> incoming(function.blocks.size());
    std::vector<std::optional<State>> outgoing(function.blocks.size());
    const auto advance = [&](State& state, const machine::Instruction& instruction) {
        std::erase_if(state, [&](const auto& entry) {
            return policy.invalidates(instruction,
                SpillAccess{entry.second.home, entry.second.value, false});
        });
        if (const auto access = policy.access(instruction); access && !access->load) {
            state.insert_or_assign(access->home.slot.value,
                                   Available{access->home, access->value});
        }
    };
    // An unvisited predecessor is lattice top. Entry is always empty,
    // including on a back edge; unreachable components never supply facts.
    bool progress = true;
    while (progress) {
        progress = false;
        for (const auto& block : function.blocks) {
            std::optional<State> state;
            if (block.id == function.entry) state.emplace();
            for (const auto predecessor : block.predecessors) {
                const auto& before = outgoing[predecessor.value];
                if (!before) continue;
                if (!state) state = before;
                else std::erase_if(*state, [&](const auto& entry) {
                    const auto found = before->find(entry.first);
                    return found == before->end() || found->second != entry.second;
                });
            }
            if (!state) continue;
            incoming[block.id.value] = state;
            for (const auto& instruction : block.instructions) {
                advance(*state, instruction);
            }
            auto& after = outgoing[block.id.value];
            if (after != state) {
                after = std::move(state);
                progress = true;
            }
        }
    }
    for (auto& block : function.blocks) {
        if (!incoming[block.id.value]) continue;
        auto state = *incoming[block.id.value];
        for (auto& instruction : block.instructions) {
            const auto access = policy.access(instruction);
            std::optional<machine::Register> source;
            std::vector<std::pair<machine::Register, machine::Register>> replacements;
            if (policy.implicit_reload) {
                for (const auto use : instruction.uses) {
                    if (use.kind != machine::RegisterKind::Virtual) continue;
                    for (const auto& [slot, stored] : state) {
                        if (use.mode == stored.value.mode &&
                            function.virtual_register_classes[use.id] ==
                                function.virtual_register_classes[stored.value.id] &&
                            policy.implicit_reload(instruction, use,
                                SpillAccess{stored.home, stored.value, false})) {
                            replacements.emplace_back(use, stored.value);
                            break;
                        }
                    }
                }
            }
            if (access && access->load) {
                const auto found = state.find(access->home.slot.value);
                if (found != state.end() && found->second.home == access->home &&
                    found->second.value.mode == access->value.mode &&
                    function.virtual_register_classes[found->second.value.id] ==
                        function.virtual_register_classes[access->value.id]) {
                    source = found->second.value;
                }
            }
            advance(state, instruction);
            for (const auto& [old, replacement] : replacements) {
                std::replace(instruction.uses.begin(), instruction.uses.end(), old,
                             replacement);
                for (auto& operand : instruction.operands) {
                    if (auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                        reg && reg->value == old) reg->value = replacement;
                }
                changed = true;
            }
            if (!source) continue;
            machine::Instruction copy;
            copy.kind = machine::InstructionKind::Copy;
            copy.location = instruction.location;
            copy.inline_site = instruction.inline_site;
            copy.take_debug_place(instruction);
            copy.defs = {access->value};
            copy.uses = {*source};
            instruction = std::move(copy);
            changed = true;
        }
    }
    return changed;
}

namespace {

using ReplacementMap = std::unordered_map<std::uint32_t, machine::Register>;

machine::Register resolve_replacement(machine::Register value,
                                      const ReplacementMap& replacements) {
    if (value.kind != machine::RegisterKind::Virtual || !replacements.contains(value.id)) return value;
    std::unordered_set<std::uint32_t> seen;
    while (value.kind == machine::RegisterKind::Virtual &&
           seen.insert(value.id).second) {
        const auto found = replacements.find(value.id);
        if (found == replacements.end())
            break;
        value = found->second;
    }
    return value;
}

template <typename Replace>
void rewrite_register_uses(machine::Function& function, Replace replace) {
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            for (auto& use : instruction.uses) {
                use = replace(use);
            }
            for (auto& live : instruction.live_across_call) {
                live = replace(live);
            }
            for (auto& operand : instruction.operands) {
                if (auto* reg =
                        std::get_if<machine::RegisterOperand>(&operand)) {
                    reg->value = replace(reg->value);
                }
            }
        }
    }
    for (auto& state : function.debug_states) {
        for (auto& value : state) {
            if (value.value) value.value = replace(*value.value);
        }
    }
}

void apply_replacements(machine::Function& function,
                        const ReplacementMap& replacements) {
    if (!replacements.empty()) rewrite_register_uses(function, [&](machine::Register value) {
        return resolve_replacement(value, replacements);
    });
}

bool erase_replaced_definitions(
    machine::Function& function,
    const std::unordered_set<std::uint32_t>& removed,
    const MachineInstructionPredicate& is_eligible) {
    bool changed = false;
    for (auto& block : function.blocks) {
        const auto before = block.instructions.size();
        std::erase_if(block.instructions,
                      [&](const machine::Instruction& instruction) {
                          return is_eligible(instruction) &&
                                 instruction.defs.size() == 1 &&
                                 instruction.defs.front().kind ==
                                     machine::RegisterKind::Virtual &&
                                 removed.contains(instruction.defs.front().id);
                      });
        changed = changed || block.instructions.size() != before;
    }
    return changed;
}

bool structurally_pure_single_definition(
    const machine::Instruction& instruction) {
    return instruction.kind == machine::InstructionKind::Target &&
           instruction.defs.size() == 1 &&
           instruction.defs.front().kind == machine::RegisterKind::Virtual &&
           !instruction.patch && !instruction.has_side_effects &&
           !instruction.may_load && !instruction.may_store;
}

bool same_selected_expression(const machine::Instruction& left,
                              const machine::Instruction& right) {
    return left.opcode == right.opcode &&
           left.defs.front().mode == right.defs.front().mode &&
           left.uses == right.uses && left.operands == right.operands &&
           left.input_projection == right.input_projection &&
           left.parameter_byte_offset == right.parameter_byte_offset &&
           left.parameter_address == right.parameter_address &&
           left.parameter_memory == right.parameter_memory;
}

struct SelectedExpressionHash {
    std::size_t operator()(const machine::Instruction* instruction) const {
        std::size_t hash = instruction->opcode.value;
        const auto mix = [&](const auto& value) {
            using T = std::remove_cvref_t<decltype(value)>;
            hash ^= std::hash<T>{}(value) + 0x9e3779b9U +
                (hash << 6U) + (hash >> 2U);
        };
        const auto reg = [&](machine::Register value) {
            mix(value.kind);
            mix(value.id);
            mix(value.mode.bits);
        };
        const auto immediate = [&](const machine::ImmediateOperand& value) {
            mix(value.value);
            mix(value.high);
            mix(value.mode.bits);
            mix(value.is_signed);
        };
        const auto optional_id = [&](const auto& id) {
            mix(id ? id->value : std::uint64_t{1} << 32);
        };

        mix(instruction->defs.front().mode.bits);
        mix(instruction->uses.size());
        for (const auto use : instruction->uses) reg(use);
        mix(instruction->operands.size());
        for (const auto& operand : instruction->operands) {
            mix(operand.index());
            std::visit([&](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, machine::RegisterOperand>) {
                    reg(value.value);
                } else if constexpr (std::is_same_v<T, machine::ImmediateOperand>) {
                    immediate(value);
                } else if constexpr (std::is_same_v<T, machine::SymbolOperand>) {
                    mix(value.name);
                    mix(value.addend);
                    mix(value.is_function);
                    optional_id(value.object);
                    optional_id(value.function);
                    optional_id(value.label);
                    mix(value.jump_table ? *value.jump_table : std::uint64_t{1} << 32);
                    mix(value.relocation.value);
                } else if constexpr (std::is_same_v<T, machine::BlockOperand>) {
                    mix(value.target.value);
                } else if constexpr (std::is_same_v<T, machine::StackSlotOperand>) {
                    mix(value.slot.value);
                    mix(value.offset);
                    mix(value.mode.bits);
                } else if constexpr (std::is_same_v<T, machine::AbiStackOperand>) {
                    mix(value.area);
                    mix(value.offset);
                } else if constexpr (std::is_same_v<T, machine::FrameAddressOperand>) {
                    reg(value.base);
                    mix(value.offset);
                } else {
                    static_assert(std::is_same_v<T, machine::LiteralPoolOperand>);
                    immediate(value.value);
                    mix(value.relocation.value);
                    mix(value.addend);
                    mix(value.kind);
                    mix(value.trailing_words.size());
                    for (const auto word : value.trailing_words) mix(word);
                }
            }, operand);
        }
        mix(instruction->input_projection.has_value());
        if (instruction->input_projection) {
            mix(instruction->input_projection->bit_offset);
            mix(instruction->input_projection->bit_width);
        }
        mix(instruction->parameter_byte_offset
            ? *instruction->parameter_byte_offset : std::uint64_t{1} << 32);
        mix(instruction->parameter_address);
        mix(instruction->parameter_memory);
        return hash;
    }
};

struct SelectedExpressionEqual {
    bool operator()(const machine::Instruction* left,
                    const machine::Instruction* right) const {
        return same_selected_expression(*left, *right);
    }
};

bool eliminate_redundancy(machine::Function& function,
                          const MachineInstructionPredicate& is_eligible,
                          bool loads) {
    ReplacementMap replacements;
    std::unordered_set<std::uint32_t> removed;
    using Expressions = std::unordered_set<const machine::Instruction*,
                                           SelectedExpressionHash, SelectedExpressionEqual>;
    for (const auto& block : function.blocks) {
        // Keep short runs allocation-free. After eight distinct expressions,
        // index them and subsequent entries by their selected operation.
        std::array<const machine::Instruction*, 8> small;
        std::size_t size = 0;
        Expressions available;
        for (const auto& instruction : block.instructions) {
            if (loads &&
                (instruction.kind != machine::InstructionKind::Target ||
                 instruction.may_store || instruction.has_side_effects ||
                 instruction.patch)) {
                size = 0;
                if (!available.empty()) available = Expressions{};
            }
            if (!is_eligible(instruction))
                continue;
            const machine::Instruction* duplicate;
            if (size < small.size()) {
                const auto end = small.begin() + size;
                const auto match = std::find_if(small.begin(), end, [&](const auto* candidate) {
                    return same_selected_expression(*candidate, instruction);
                });
                if (match == end) {
                    small[size++] = &instruction;
                    continue;
                }
                duplicate = *match;
            } else {
                if (available.empty()) available.insert(small.begin(), small.end());
                const auto [match, inserted] = available.insert(&instruction);
                if (inserted) continue;
                duplicate = *match;
            }
            // One opcode can load the same bits into different register
            // files. The users still require the original result class.
            if (function.virtual_register_classes[instruction.defs.front().id] !=
                function.virtual_register_classes[duplicate->defs.front().id]) continue;
            replacements[instruction.defs.front().id] = duplicate->defs.front();
            removed.insert(instruction.defs.front().id);
        }
    }
    if (removed.empty())
        return false;
    apply_replacements(function, replacements);
    return erase_replaced_definitions(function, removed, is_eligible);
}

Dominance block_dominance(const machine::Function& function) {
    return Dominance(
        function.blocks.size(), function.entry.value,
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].successors;
        },
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].predecessors;
        });
}

std::vector<NaturalLoop> natural_loops(const machine::Function& function,
                                       const Dominance& dominance) {
    return cross::natural_loops(
        function.blocks.size(),
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].successors;
        },
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].predecessors;
        },
        dominance);
}

// The block targets of a branch, in operand order.
std::vector<machine::BlockId> branch_targets(
    const machine::Instruction& instruction) {
    std::vector<machine::BlockId> targets;
    for (const auto& operand : instruction.operands) {
        if (const auto* block = std::get_if<machine::BlockOperand>(&operand)) {
            targets.push_back(block->target);
        }
    }
    return targets;
}

} // namespace

bool duplicate_branch_blocks(machine::Function& function,
                             const BranchDuplicationPolicy& policy) {
    const auto count = function.blocks.size();
    if (count < 2 || function.layout.size() != count) return false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
    }
    const auto addressable = [&](std::uint32_t block) {
        return policy.is_addressable && policy.is_addressable({block});
    };
    // The block laid out after `block`, if any.
    const auto next = [&](std::uint32_t block) -> std::optional<std::uint32_t> {
        const auto at = std::find(function.layout.begin(),
                                  function.layout.end(),
                                  machine::BlockId{block});
        if (at == function.layout.end() || at + 1 == function.layout.end()) {
            return std::nullopt;
        }
        return (at + 1)->value;
    };
    const auto jump_target = [&](std::uint32_t block)
        -> std::optional<std::uint32_t> {
        const auto& instructions = function.blocks[block].instructions;
        if (instructions.empty() ||
            instructions.back().kind != machine::InstructionKind::Branch) {
            return std::nullopt;
        }
        const auto targets = branch_targets(instructions.back());
        if (targets.size() != 1) return std::nullopt;
        return targets.front().value;
    };
    // A block of PHIs and code-free instructions ending in a conditional
    // branch to two other blocks.
    const auto tests_only = [&](std::uint32_t block) {
        const auto& value = function.blocks[block];
        if (block == function.entry.value || addressable(block) ||
            function.frame.begins_at(value.id) || function.frame.ends_at(value.id) ||
            value.instructions.empty() ||
            value.instructions.back().kind !=
                machine::InstructionKind::ConditionalBranch) {
            return false;
        }
        for (std::size_t index = 0; index + 1 < value.instructions.size();
             ++index) {
            const auto& instruction = value.instructions[index];
            if (!policy.is_phi(instruction) &&
                !policy.emits_nothing(instruction)) {
                return false;
            }
        }
        const auto targets = branch_targets(value.instructions.back());
        return targets.size() == 2 && targets[0] != targets[1] &&
            targets[0].value != block && targets[1].value != block &&
            targets[0].value < count && targets[1].value < count;
    };

    // Whether `source` reaches `header` by a back edge and `inside`, a
    // successor of the header, lies in that loop while its other successor
    // leaves it.
    const auto looping = [&](std::uint32_t header, std::uint32_t source,
                             std::uint32_t inside) {
        const auto dominance = block_dominance(function);
        if (!dominance.dominates(header, source)) return false;
        for (const auto& loop : natural_loops(function, dominance)) {
            if (loop.header != header) continue;
            const auto targets = function.blocks[header].successors;
            return std::all_of(targets.begin(), targets.end(),
                               [&](machine::BlockId block) {
                                   return loop.members[block.value] ==
                                       (block.value == inside);
                               });
        }
        return false;
    };

    bool changed = false;
    // Rotate the original loops before shortcuts change their entry edges
    // and hence their natural headers.
    bool shortcuts = false;
    for (std::size_t round = 0; round < count * 2; ++round) {
        bool duplicated = false;
        for (std::uint32_t tested = 0; tested < count && !duplicated;
             ++tested) {
            if (!tests_only(tested)) continue;
            const auto& branch = function.blocks[tested].instructions.back();
            const auto targets = branch_targets(branch);
            const auto target = [&](std::optional<std::uint32_t> block) {
                return block && (*block == targets[0].value ||
                                 *block == targets[1].value);
            };
            // Another predecessor keeps the tested block reachable.
            const auto predecessors = function.blocks[tested].predecessors;
            if (predecessors.size() < 2) continue;
            for (const auto source_id : predecessors) {
                const auto source = source_id.value;
                if (source >= count || source == tested ||
                    jump_target(source) != tested ||
                    !policy.copy_free(source_id, {tested})) {
                    continue;
                }
                // Only a loop test that falls through into its loop and
                // branches out of it wastes its delay slot on the loop's
                // path; one laid out after its loop already branches back
                // with a useful slot.
                const auto after_tested = next(tested);
                const bool rotation = !shortcuts && next(source) == tested &&
                    target(after_tested) &&
                    looping(tested, source, *after_tested);
                const bool shortcut = shortcuts && next(source) != tested &&
                    target(next(source)) && policy.duplicate_test &&
                    policy.duplicate_test(function.blocks[source], branch);
                std::optional<std::uint32_t> detached_body;
                if (!shortcuts && !rotation && policy.rotate_detached_loop &&
                    target(after_tested)) {
                    const auto exit = *after_tested;
                    const auto body = targets[0].value == exit
                        ? targets[1].value : targets[0].value;
                    const auto& header = function.blocks[tested];
                    const auto& middle = function.blocks[body];
                    const auto& latch = function.blocks[source];
                    const auto at = std::ranges::find(function.layout, middle.id);
                    const auto end = std::ranges::find(function.layout, source_id);
                    // Splice a detached chain into the old header-to-exit
                    // fallthrough. The body's fallthrough chain to the
                    // latch and the two tests' common exit are preserved.
                    if (at != function.layout.begin() && at < end &&
                        body != function.entry.value &&
                        middle.cold == header.cold && latch.cold == header.cold &&
                        function.blocks[exit].cold == header.cold &&
                        middle.successors.size() == 2 &&
                        std::ranges::find(middle.successors, at[1]) != middle.successors.end() &&
                        std::ranges::find(middle.successors, machine::BlockId{exit}) != middle.successors.end() &&
                        policy.copy_free(header.id, middle.id) &&
                        policy.copy_free(header.id, {exit}) &&
                        policy.rotate_detached_loop(latch, branch)) {
                        const auto& previous = function.blocks[at[-1].value];
                        const auto chain = std::all_of(at + 1, end, [&](const auto& id) {
                            const auto& block = function.blocks[id.value];
                            const auto after = next(id.value);
                            return block.cold == header.cold && after &&
                                jump_target(id.value) == after;
                        });
                        if (chain &&
                            std::ranges::find(previous.successors, middle.id) == previous.successors.end() &&
                            looping(tested, source, body)) detached_body = body;
                    }
                }
                if (!rotation && !shortcut && !detached_body) {
                    continue;
                }
                // The tested block moves after another block that jumps to
                // it and is laid out before one of its targets, so that
                // block no longer jumps and the tested one still falls
                // through; failing that, after any other block that jumps
                // to it, whose jump then becomes the tested block's second
                // one, on the path into the loop.
                std::optional<std::uint32_t> host;
                std::optional<std::uint32_t> jumping;
                for (const auto other : predecessors) {
                    if (other.value == source || other.value >= count ||
                        jump_target(other.value) != tested ||
                        next(other.value) == tested) {
                        continue;
                    }
                    if (target(next(other.value))) {
                        host = other.value;
                        break;
                    }
                    if (!jumping) jumping = other.value;
                }
                if (!host) host = jumping;
                if (rotation && !host) continue;

                // The source passes its own incoming value where the tested
                // block's PHI result would flow.
                std::unordered_map<std::uint32_t, machine::Register> incoming;
                for (const auto& instruction :
                     function.blocks[tested].instructions) {
                    if (!policy.is_phi(instruction) ||
                        instruction.defs.size() != 1) {
                        continue;
                    }
                    for (std::size_t index = 0;
                         index + 1 < instruction.operands.size();
                         index += 2) {
                        const auto* from = std::get_if<machine::BlockOperand>(
                            &instruction.operands[index]);
                        const auto* value =
                            std::get_if<machine::RegisterOperand>(
                                &instruction.operands[index + 1]);
                        if (from && value && from->target.value == source) {
                            incoming.emplace(instruction.defs.front().id,
                                             value->value);
                        }
                    }
                }
                const auto rename = [&](machine::Register value) {
                    if (value.kind != machine::RegisterKind::Virtual) {
                        return value;
                    }
                    const auto found = incoming.find(value.id);
                    return found == incoming.end() ? value : found->second;
                };
                auto copy = branch;
                for (auto& use : copy.uses) use = rename(use);
                for (auto& operand : copy.operands) {
                    if (auto* value =
                            std::get_if<machine::RegisterOperand>(&operand)) {
                        value->value = rename(value->value);
                    }
                }
                auto& source_block = function.blocks[source];
                source_block.instructions.back() = std::move(copy);
                if (!function.debug_states.empty()) {
                    for (const auto& [result, input] : incoming)
                        source_block.debug_phi_copies.emplace_back(machine::VirtualRegisterId{result}, input);
                }
                const auto& probes = function.blocks[tested].probes;
                source_block.probes.insert(source_block.probes.end(), probes.begin(), probes.end());
                source_block.successors = targets;
                source_block.prediction = function.blocks[tested].prediction;
                for (const auto successor : targets) {
                    auto& block = function.blocks[successor.value];
                    block.predecessors.push_back(source_id);
                    for (auto& instruction : block.instructions) {
                        if (!policy.is_phi(instruction)) continue;
                        for (std::size_t index = 0;
                             index + 1 < instruction.operands.size();
                             index += 2) {
                            const auto* from =
                                std::get_if<machine::BlockOperand>(
                                    &instruction.operands[index]);
                            const auto* value =
                                std::get_if<machine::RegisterOperand>(
                                    &instruction.operands[index + 1]);
                            if (!from || !value ||
                                from->target.value != tested) {
                                continue;
                            }
                            const machine::Operand edge =
                                machine::BlockOperand{source_id};
                            const machine::Operand passed =
                                machine::RegisterOperand{
                                    rename(value->value)};
                            instruction.operands.push_back(edge);
                            instruction.operands.push_back(passed);
                            break;
                        }
                    }
                }
                auto& tested_block = function.blocks[tested];
                std::erase(tested_block.predecessors, source_id);
                for (auto& instruction : tested_block.instructions) {
                    if (!policy.is_phi(instruction)) continue;
                    for (std::size_t index = 0;
                         index + 1 < instruction.operands.size();
                         index += 2) {
                        const auto* from = std::get_if<machine::BlockOperand>(
                            &instruction.operands[index]);
                        if (from && from->target.value == source) {
                            const auto at = instruction.operands.begin() +
                                static_cast<std::ptrdiff_t>(index);
                            instruction.operands.erase(at, at + 2);
                            break;
                        }
                    }
                }
                if (detached_body) {
                    const machine::BlockId body{*detached_body};
                    const auto first = std::ranges::find(function.layout, body);
                    const auto end = std::ranges::find(function.layout, source_id) + 1;
                    const std::vector<machine::BlockId> chain(first, end);
                    function.layout.erase(first, end);
                    const auto at = std::ranges::find(function.layout, machine::BlockId{tested});
                    function.layout.insert(at + 1, chain.begin(), chain.end());
                } else if (rotation) {
                    std::erase(function.layout, machine::BlockId{tested});
                    const auto at = std::find(function.layout.begin(),
                                              function.layout.end(),
                                              machine::BlockId{*host});
                    function.layout.insert(at + 1, machine::BlockId{tested});
                }
                duplicated = true;
                changed = true;
                break;
            }
        }
        if (!duplicated) {
            if (shortcuts || !policy.duplicate_test) break;
            shortcuts = true;
        }
    }
    return changed;
}

namespace {

// Names of storage after allocation: the register of a value, and otherwise
// one value or slot for all that have the same place in the frame.
class AllocatedStorage {
public:
    AllocatedStorage(const machine::Function& function, bool final_storage) : function_(function) {
        if (!final_storage) return;
        homes_.resize(function.virtual_registers.size());
        std::unordered_map<std::int32_t, machine::StackSlotId> slots;
        std::unordered_map<std::int32_t, std::uint32_t> values;
        for (const auto& slot : function.stack_slots) {
            if (!slot.frame_offset || slot.elided || slot.address_home) continue;
            const auto [first, added] = slots.emplace(*slot.frame_offset, slot.id);
            if (!added) slots_.emplace(slot.id.value, first->second);
            if (slot.spill_for && slot.spill_for->value < homes_.size() && !homes_[slot.spill_for->value])
                homes_[slot.spill_for->value] = values.emplace(*slot.frame_offset, slot.spill_for->value).first->second;
        }
    }

    [[nodiscard]] machine::Register operator()(machine::Register reg) const {
        if (reg.kind != machine::RegisterKind::Virtual) return reg;
        if (reg.id < function_.virtual_register_assignments.size()) {
            if (const auto color = function_.virtual_register_assignments[reg.id])
                return machine::Register::physical_register(*color, reg.mode);
        }
        if (reg.id < homes_.size() && homes_[reg.id])
            return machine::Register::virtual_register({*homes_[reg.id]}, reg.mode);
        return reg;
    }

    [[nodiscard]] machine::StackSlotId operator()(machine::StackSlotId slot) const {
        const auto found = slots_.find(slot.value);
        return found == slots_.end() ? slot : found->second;
    }

private:
    const machine::Function& function_;
    std::vector<std::optional<std::uint32_t>> homes_;
    std::unordered_map<std::uint32_t, machine::StackSlotId> slots_;
};

bool same_allocated_instruction(const AllocatedStorage& storage, machine::Instruction left,
                                machine::Instruction right) {
    const auto normalize = [&](machine::Instruction& value) {
        for (auto* regs : {&value.defs, &value.uses, &value.clobbers})
            for (auto& reg : *regs) reg = storage(reg);
        for (auto& operand : value.operands) {
            if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) reg->value = storage(reg->value);
            else if (auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) slot->slot = storage(slot->slot);
        }
    };
    normalize(left);
    normalize(right);
    return left.kind == right.kind && left.opcode == right.opcode &&
        left.operands == right.operands && left.defs == right.defs &&
        left.uses == right.uses && left.clobbers == right.clobbers &&
        left.condition_predicate == right.condition_predicate &&
        left.direct_callee == right.direct_callee &&
        left.call_signature == right.call_signature &&
        left.call_argument_types == right.call_argument_types &&
        left.call_argument_pieces == right.call_argument_pieces &&
        left.call_memory_alignments == right.call_memory_alignments &&
        left.required_homes == right.required_homes &&
        left.allocation_operands == right.allocation_operands &&
        left.register_reservations == right.register_reservations &&
        left.home_register_effects == right.home_register_effects &&
        left.call_preserved_views == right.call_preserved_views &&
        left.result_slot == right.result_slot &&
        left.forwards_result == right.forwards_result &&
        left.returned_memory_alignment == right.returned_memory_alignment &&
        left.variadic_state == right.variadic_state &&
        left.input_projection == right.input_projection &&
        left.parameter_slot == right.parameter_slot &&
        left.parameter_byte_offset == right.parameter_byte_offset &&
        left.parameter_address == right.parameter_address &&
        left.parameter_memory == right.parameter_memory &&
        left.result_extension == right.result_extension &&
        left.result_composition == right.result_composition &&
        left.may_load == right.may_load && left.may_store == right.may_store &&
        left.has_side_effects == right.has_side_effects &&
        left.must_tail == right.must_tail && left.tail_transfer == right.tail_transfer &&
        left.noreturn_call == right.noreturn_call && left.fixed_arguments == right.fixed_arguments;
}

// What the debugger sees in code that two paths share: what the variables
// hold and the calls pass on both, and no place to stop where the paths come
// from different statements.
class SharedDebugStates {
public:
    SharedDebugStates(machine::Function& function, const AllocatedStorage& storage)
        : function_(function), storage_(storage) {}

    void operator()(machine::Instruction& kept, const machine::Instruction& other) {
        auto& location = kept.location;
        if (other.location.moved || location.file != other.location.file || location.line != other.location.line)
            location.moved = true;
        if (kept.debug_call && other.debug_call && kept.debug_call != other.debug_call)
            function_.merged_calls.emplace_back(*kept.debug_call, *other.debug_call);
        auto& state = kept.debug_state;
        if (state == other.debug_state) return;
        // A state of its own would hide that of the next instruction.
        if (!state || !other.debug_state) {
            state = 0;
            return;
        }
        const auto [found, fresh] = common_.try_emplace({state, other.debug_state});
        if (fresh) {
            auto values = function_.debug_states[state - 1];
            const auto& others = function_.debug_states[other.debug_state - 1];
            std::erase_if(values, [&](const machine::DebugValue& value) {
                return std::ranges::none_of(others, [&](machine::DebugValue match) {
                    if (match.value && value.value && storage_(*match.value) == storage_(*value.value))
                        match.value = value.value;
                    return match == value;
                });
            });
            function_.debug_states.push_back(std::move(values));
            if (!function_.debug_origins.empty())
                function_.debug_origins.push_back(function_.debug_origins[state - 1]);
            found->second = static_cast<std::uint32_t>(function_.debug_states.size());
        }
        state = found->second;
    }

private:
    machine::Function& function_;
    const AllocatedStorage& storage_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> common_;
};

} // namespace

void share_rare_tails(CrossjumpPolicy& policy, const machine::Function& function) {
    policy.frequencies = estimated_block_frequencies(function, 65536);
    const auto entries = policy.frequencies[function.entry.value];
    policy.pays = [entries](unsigned cost, std::uint64_t runs) { return runs * 32 <= entries * cost; };
}

bool crossjump_final_tails(machine::Function& function, CrossjumpPolicy policy,
                           std::vector<bool> framed, unsigned return_teardown) {
    policy.final_storage = true;
    bool changed = false;
    const auto cost = policy.instruction_cost;
    for (const bool frame : {true, false}) {
        if (std::ranges::find(framed, frame) == framed.end()) continue;
        // Splitting off a suffix leaves an early restore in the original
        // block. That suffix needs the frame up to the restore, so neither
        // pass may select the block, even when only part of it matches.
        policy.shares = [&](machine::BlockId id) {
            return !function.frame.ends_at(id) && (id.value >= framed.size() || framed[id.value] == frame);
        };
        if (return_teardown) {
            policy.instruction_cost = [&](const machine::Instruction& op) {
                return cost(op) + (frame && op.kind == machine::InstructionKind::Return ? return_teardown : 0U);
            };
        }
        changed |= crossjump_allocated_tails(function, policy);
        framed.resize(function.blocks.size(), frame);
    }
    return changed;
}

bool crossjump_allocated_tails(machine::Function& function,
                               const CrossjumpPolicy& policy) {
    const AllocatedStorage storage(function, policy.final_storage);
    SharedDebugStates share_state(function, storage);
    std::unordered_set<std::uint32_t> address_taken;
    // Whole-block redirection must keep the destinations of lowered
    // edge copies. Their blocks may still branch to a shared tail.
    if (policy.final_storage)
        for (const auto& block : function.blocks)
            for (const auto& program : block.edge_programs)
                if (program.target) address_taken.insert(program.target->value);
    for (const auto& label : function.labels) address_taken.insert(label.block.value);
    for (const auto& table : function.jump_tables) {
        address_taken.insert(table.fallback.value);
        for (const auto entry : table.entries) address_taken.insert(entry.value);
    }
    const auto pinned = [&](machine::BlockId id) {
        return id == function.entry || function.frame.begins_at(id) || function.frame.ends_at(id) ||
            address_taken.contains(id.value) || (policy.is_addressable && policy.is_addressable(id));
    };
    const auto eligible = [&](const machine::Instruction& value) {
        return !policy.is_phi(value) && !value.patch && !value.frame_effect && !value.delay_slot &&
            !value.local_program && value.frame_unwind.empty() &&
            value.constraints.empty() && value.live_across_call.empty() &&
            policy.eligible(value);
    };
    const auto branch_to = [](machine::BlockId id, std::span<const machine::Instruction> replaced) {
        machine::Instruction branch;
        branch.kind = machine::InstructionKind::Branch;
        branch.operands = {machine::BlockOperand{id}};
        // The transfer still belongs to the original predecessor.
        // Preserve the state that covered the start of its suffix,
        // including on copies before the first selected instruction.
        for (const auto& old : replaced) {
            if (!old.debug_state) continue;
            branch.take_debug_place(old);
            break;
        }
        return branch;
    };
    // Index the shortest profitable suffix. Shorter tails can merge only
    // when both are whole blocks. Exact comparison below decides a match.
    using Key = std::vector<std::uint64_t>;
    std::map<Key, std::set<std::uint32_t>> peers;
    std::vector<std::optional<Key>> keys(function.blocks.size());
    std::set<std::uint32_t> pending;
    const auto index = [&](machine::BlockId id) {
        if (id.value >= keys.size()) keys.resize(id.value + 1);
        auto& key = keys[id.value];
        if (key) peers[*key].erase(id.value);
        key.reset();
        const auto& block = function.blocks[id.value];
        if (!block.reachable || block.instructions.empty() || (policy.shares && !policy.shares(id))) return;
        const auto kind = block.instructions.back().kind;
        if (kind != machine::InstructionKind::Branch &&
            kind != machine::InstructionKind::ConditionalBranch &&
            kind != machine::InstructionKind::Return) return;
        // Dividing the loop frequency among many indirect targets can
        // make every handler look cold. Once two of them share the code
        // feeding the jump, copying just the jump cannot separate them.
        // Keep these inputs apart only if the budget could cover a
        // suffix long enough to justify adding a jump in the first place.
        if (policy.dispatch_budget > policy.jump_cost) {
            for (const auto next : block.successors) {
                const auto& code = function.blocks[next.value].instructions;
                if (!code.empty() && code.back().kind == machine::InstructionKind::IndirectBranch &&
                    !code.back().exhaustive_targets) return;
            }
        }
        // The copies of a block's only edge are part of its tail.
        if (!block.edge_programs.empty() &&
            (!policy.final_storage || block.edge_programs.size() != 1 ||
             kind != machine::InstructionKind::Branch)) return;
        Key suffix{block.successors.size()};
        for (const auto next : block.successors) suffix.push_back(next.value);
        unsigned cost = 0;
        const auto add = [&](const machine::Instruction& value) {
            if (!eligible(value)) return false;
            suffix.push_back(static_cast<unsigned>(value.kind));
            suffix.push_back(value.opcode.value);
            suffix.push_back(value.operands.size());
            for (const auto& operand : value.operands) {
                suffix.push_back(operand.index());
                if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand))
                    suffix.push_back(storage(reg->value).id);
                else if (const auto* imm = std::get_if<machine::ImmediateOperand>(&operand))
                    suffix.push_back(imm->value);
            }
            cost += policy.instruction_cost(value);
            return true;
        };
        for (const auto& program : block.edge_programs)
            for (const auto& copy : program.instructions)
                if (!add(copy)) return;
        for (auto i = block.instructions.rbegin(); i != block.instructions.rend(); ++i) {
            if (!add(*i)) return;
            if (cost > policy.jump_cost) break;
        }
        if (cost <= policy.jump_cost && pinned(id)) return;
        key = std::move(suffix);
        peers[*key].insert(id.value);
    };
    for (const auto& block : function.blocks) {
        index(block.id);
    }
    for (const auto& [key, candidates] : peers) pending.insert(*candidates.begin());
    // A split inserts after its prefix; a redirected block moves to the
    // end. Stable positions avoid shifting the whole layout on each merge.
    std::list<machine::BlockId> layout;
    std::vector<decltype(layout)::iterator> positions(function.blocks.size());
    for (const auto id : function.layout) positions[id.value] = layout.insert(layout.end(), id);
    // Deleting one incoming edge from a large join must not shift all
    // the others. Keep stable offsets until a block's edges are read.
    using EdgeOffsets = std::unordered_multimap<std::uint32_t, std::size_t>;
    std::unordered_map<std::uint32_t, EdgeOffsets> incoming_offsets;
    const machine::BlockId erased_edge{~std::uint32_t{0}};
    // A lone jump between the code that enters it and the code it leads to
    // costs nothing. Merged into another block it would become a jump.
    const auto lone_jump = [](const machine::Block& block) {
        return block.edge_programs.empty() && block.instructions.size() == 1 &&
            block.instructions.front().kind == machine::InstructionKind::Branch;
    };
    const auto falls_through = [&](const machine::Block& block) {
        if (!lone_jump(block)) return false;
        const auto reachable = [&](machine::BlockId id) { return function.blocks[id.value].reachable; };
        const auto at = positions[block.id.value];
        const auto before = std::find_if(std::make_reverse_iterator(at), layout.rend(), reachable);
        if (before == layout.rend()) return false;
        const auto& entered = function.blocks[before->value].successors;
        if (std::ranges::find(entered, block.id) == entered.end()) return false;
        const auto after = std::find_if(std::next(at), layout.end(), [&](machine::BlockId id) {
            const auto& next = function.blocks[id.value];
            return next.reachable && !(lone_jump(next) && next.successors == block.successors);
        });
        return after != layout.end() && *after == block.successors.front();
    };
    const auto update_incoming = [&](machine::BlockId block, machine::BlockId pred, bool add) {
        auto& edges = function.blocks[block.value].predecessors;
        if (edges.size() < 8) {
            if (!add) std::erase(edges, pred);
            else if (std::find(edges.begin(), edges.end(), pred) == edges.end()) edges.push_back(pred);
            return;
        }
        auto [at, created] = incoming_offsets.try_emplace(block.value);
        auto& offsets = at->second;
        if (created) {
            for (std::size_t i = 0; i < edges.size(); ++i) offsets.emplace(edges[i].value, i);
        }
        if (add) {
            if (!offsets.contains(pred.value)) {
                offsets.emplace(pred.value, edges.size());
                edges.push_back(pred);
            }
        } else {
            const auto [first, last] = offsets.equal_range(pred.value);
            for (auto it = first; it != last; ++it) edges[it->second] = erased_edge;
            offsets.erase(first, last);
        }
    };
    bool changed = false;
    auto frequencies = policy.frequencies;
    std::vector<ReplacementMap> renamings;
    // Common cheap suffixes can have many incompatible peers, each of
    // which may require inspecting every incoming edge of a large join.
    std::size_t budget = std::size_t{1} << 22;
    while (!pending.empty() && budget) {
        const auto a = *pending.begin();
        pending.erase(pending.begin());
        if (!keys[a]) continue;
        const auto& left = function.blocks[a];
        const auto& group = peers.at(*keys[a]);
        const auto next = group.upper_bound(a);
        if (next != group.end()) pending.insert(*next);
        for (auto peer = next; peer != group.end(); ++peer) {
            const auto b = *peer;
            const auto& right = function.blocks[b];
            std::size_t work = 1 + std::min(left.instructions.size(), right.instructions.size());
            if (!left.edge_programs.empty()) work += left.edge_programs.front().instructions.size();
            for (const auto successor : left.successors) {
                const auto& join = function.blocks[successor.value];
                work += join.instructions.size();
                for (const auto& op : join.instructions)
                    if (policy.is_phi(op)) work += op.operands.size();
            }
            if (work > budget) {
                budget = 0;
                break;
            }
            budget -= work;
            if (!right.reachable || right.instructions.empty() ||
                std::find(left.successors.begin(), left.successors.end(), right.id) != left.successors.end() ||
                std::find(right.successors.begin(), right.successors.end(), left.id) != right.successors.end()) continue;
            // One shared outgoing edge must perform the same PHI copies
            // whichever predecessor reaches the shared tail.
            const auto* copies = left.edge_programs.empty() ? nullptr : &left.edge_programs.front().instructions;
            const auto* others = right.edge_programs.empty() ? nullptr : &right.edge_programs.front().instructions;
            if ((copies == nullptr) != (others == nullptr) || (copies && !std::ranges::equal(*copies, *others, [&](const auto& x, const auto& y) {
                    return same_allocated_instruction(storage, x, y);
                }))) continue;
            bool phis_match = true;
            for (auto successor : left.successors) {
                for (const auto& phi : function.blocks[successor.value].instructions) {
                    if (!policy.is_phi(phi)) continue;
                    // A copy that forms a constant does not read the PHI's input.
                    if (copies && std::ranges::any_of(*copies, [&](const auto& copy) {
                            return std::ranges::any_of(copy.defs, [&](auto reg) {
                                return storage(reg).id == storage(phi.defs.front()).id &&
                                       storage(reg).kind == storage(phi.defs.front()).kind;
                            });
                        })) continue;
                    std::optional<machine::Register> x, y;
                    for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
                        const auto edge = std::get<machine::BlockOperand>(phi.operands[i]).target;
                        const auto reg = std::get<machine::RegisterOperand>(phi.operands[i + 1]).value;
                        if (edge == left.id) x = storage(reg);
                        if (edge == right.id) y = storage(reg);
                    }
                    if (!x || x != y) phis_match = false;
                }
            }
            if (!phis_match) continue;
            std::size_t length = 0;
            unsigned cost = 0;
            if (copies) for (const auto& copy : *copies) cost += policy.instruction_cost(copy);
            while (length < left.instructions.size() && length < right.instructions.size()) {
                const auto& x = left.instructions[left.instructions.size() - length - 1];
                const auto& y = right.instructions[right.instructions.size() - length - 1];
                if (!eligible(x) || !eligible(y) ||
                    !same_allocated_instruction(storage, x, y)) break;
                cost += policy.instruction_cost(x);
                ++length;
            }
            if (length == 0) continue;
            const bool whole_left = length == left.instructions.size() && !pinned(left.id);
            const bool whole_right = length == right.instructions.size() && !pinned(right.id);
            if (!whole_left && !whole_right && cost <= policy.jump_cost) continue;
            // Prefer the block that runs more often, or else an existing
            // whole block. A block with a prefix is split after it and falls
            // into the shared code. A jump that costs nothing can only be kept.
            // With a margin, code no larger than a jump may stand anywhere.
            const auto prefer_right = [&] {
                if (falls_through(right)) return true;
                if (falls_through(left)) return false;
                if (!frequencies.empty() && (policy.margin == 1 || cost > policy.jump_cost)) {
                    if (frequencies[b] > policy.margin * frequencies[a]) return true;
                    if (policy.margin == 1 || frequencies[a] > policy.margin * frequencies[b]) return false;
                }
                return whole_right && !whole_left;
            };
            const bool keep_right = prefer_right();
            const auto keep = keep_right ? right.id : left.id;
            const auto other = keep_right ? left.id : right.id;
            const bool split = keep_right ? !whole_right : !whole_left;
            const auto host = split ? machine::BlockId{static_cast<std::uint32_t>(function.blocks.size())} : keep;
            const auto host_index = keep.value;
            const auto other_index = other.value;
            const bool redirect = length == function.blocks[other_index].instructions.size() &&
                !pinned(other);
            if (!redirect && cost <= policy.jump_cost) continue;
            if (!frequencies.empty()) {
                if (policy.pays && !policy.pays(cost, frequencies[other_index])) continue;
                const auto runs = frequencies[a] + frequencies[b];
                if (split) frequencies.push_back(runs);
                else frequencies[host_index] = runs;
            }
            std::vector<machine::BlockId> affected{left.id, right.id};
            if (redirect) {
                auto& incoming = function.blocks[other_index].predecessors;
                if (incoming_offsets.erase(other.value)) std::erase(incoming, erased_edge);
                affected.insert(affected.end(), incoming.begin(), incoming.end());
            }
            if (host.value == function.blocks.size()) affected.push_back(host);
            ReplacementMap replacements;
            auto& kept = function.blocks[host_index].instructions;
            const auto& removed = function.blocks[other_index].instructions;
            auto entering = branch_to(host, std::span(kept).last(length));
            std::vector<std::size_t> ambiguous_calls;
            for (std::size_t i = 0; i < length; ++i) {
                auto& x = kept[kept.size() - length + i];
                const auto& y = removed[removed.size() - length + i];
                x.may_access_frame |= y.may_access_frame;
                x.may_trap |= y.may_trap;
                x.is_volatile_access |= y.is_volatile_access;
                x.may_be_unaligned |= y.may_be_unaligned;
                share_state(x, y);
                if (x.call_probe && (x.call_probe != y.call_probe ||
                    x.inline_site != y.inline_site || x.probe_callee != y.probe_callee))
                    ambiguous_calls.push_back(i);
                for (std::size_t j = 0; j < y.defs.size(); ++j) {
                    if (y.defs[j].kind == machine::RegisterKind::Virtual && y.defs[j] != x.defs[j])
                        replacements[y.defs[j].id] = x.defs[j];
                }
            }
            const auto successors = left.successors;
            const auto left_id = left.id, right_id = right.id;
            if (split) {
                machine::Block tail;
                tail.id = host;
                tail.reachable = true;
                tail.location = function.blocks[host_index].location;
                tail.predecessors = {left_id, right_id};
                tail.successors = successors;
                tail.prediction = function.blocks[host_index].prediction;
                tail.origins = left.origins;
                tail.origins.insert(tail.origins.end(), right.origins.begin(), right.origins.end());
                tail.edge_programs = std::exchange(function.blocks[host_index].edge_programs, {});
                auto& head = function.blocks[host_index].instructions;
                tail.instructions.assign(head.end() - static_cast<std::ptrdiff_t>(length), head.end());
                head.resize(head.size() - length);
                head.push_back(std::move(entering));
                function.blocks[host_index].successors = {host};
                function.blocks[host_index].prediction.reset();
                function.blocks.push_back(std::move(tail));
                positions.push_back(layout.insert(std::next(positions[host_index]), host));
            }
            auto& duplicate = function.blocks[other_index];
            duplicate.edge_programs.clear();
            auto& prediction = function.blocks[host.value].prediction;
            if (prediction != duplicate.prediction) prediction.reset();
            duplicate.prediction.reset();
            const bool whole_duplicate = length == duplicate.instructions.size() && !pinned(duplicate.id);
            if (whole_duplicate) {
                for (auto pred : duplicate.predecessors) {
                    auto& predecessor = function.blocks[pred.value];
                    for (auto& instruction : predecessor.instructions)
                        for (auto& operand : instruction.operands)
                            if (auto* edge = std::get_if<machine::BlockOperand>(&operand);
                                edge && edge->target == duplicate.id) edge->target = host;
                    predecessor.redirect_successor(duplicate.id, host);
                    auto& branch = predecessor.instructions.back();
                    if (branch.kind == machine::InstructionKind::ConditionalBranch &&
                        predecessor.successors.size() == 2 &&
                        predecessor.successors[0] == predecessor.successors[1] &&
                        (branch.condition_predicate.empty() ||
                         (policy.condition_is_pure && policy.condition_is_pure(branch)))) {
                        branch = branch_to(host, {&branch, 1});
                        predecessor.successors = {host};
                    }
                    update_incoming(host, pred, true);
                }
                update_incoming(host, duplicate.id, false);
                duplicate.predecessors.clear();
                duplicate.successors.clear();
                duplicate.instructions = {machine::Instruction{}};
                duplicate.instructions[0].kind = machine::InstructionKind::Unreachable;
                duplicate.reachable = false;
                layout.splice(layout.end(), layout, positions[duplicate.id.value]);
            } else {
                auto branch = branch_to(host, std::span(duplicate.instructions).last(length));
                duplicate.instructions.resize(duplicate.instructions.size() - length);
                duplicate.instructions.push_back(std::move(branch));
                duplicate.successors = {host};
                update_incoming(host, duplicate.id, true);
            }
            for (auto successor : successors) {
                auto& block = function.blocks[successor.value];
                update_incoming(successor, left_id, false);
                update_incoming(successor, right_id, false);
                update_incoming(successor, host, true);
                for (auto& phi : block.instructions) {
                    if (!policy.is_phi(phi)) continue;
                    bool kept_edge = false;
                    for (std::size_t i = 0; i + 1 < phi.operands.size();) {
                        auto& edge = std::get<machine::BlockOperand>(phi.operands[i]);
                        if (edge.target != left_id && edge.target != right_id) { i += 2; continue; }
                        if (!kept_edge) { edge.target = host; kept_edge = true; i += 2; }
                        else phi.operands.erase(phi.operands.begin() + static_cast<std::ptrdiff_t>(i),
                                                phi.operands.begin() + static_cast<std::ptrdiff_t>(i + 2));
                    }
                    phi.uses.clear();
                    for (std::size_t i = 1; i < phi.operands.size(); i += 2)
                        phi.uses.push_back(std::get<machine::RegisterOperand>(phi.operands[i]).value);
                }
            }
            auto& shared = function.blocks[host.value];
            // Incoming edges from another block cannot count as visits to
            // the host's original entry or to a different original call.
            if (whole_left || whole_right) shared.probes.clear();
            for (const auto i : ambiguous_calls)
                shared.instructions[shared.instructions.size() - length + i].call_probe = 0;
            for (auto& instruction : shared.instructions) {
                instruction.memory.reset();
                instruction.debug_state = 0;
            }
            // Later matches compare allocated registers. Uses of a removed
            // definition can keep their old, identically colored name until
            // the last merge, including when copied into a new shared tail.
            if (!replacements.empty()) renamings.push_back(std::move(replacements));
            // Only rewritten blocks have new tails. PHI copies on the
            // other incoming edges retain their allocated registers.
            for (const auto id : affected) index(id);
            for (const auto id : affected) {
                if (!keys[id.value]) continue;
                pending.insert(*peers.at(*keys[id.value]).begin());
            }
            changed = true;
            break;
        }
    }
    if (changed) function.layout.assign(layout.begin(), layout.end());
    for (const auto& [id, offsets] : incoming_offsets)
        std::erase(function.blocks[id].predecessors, erased_edge);
    if (!renamings.empty()) {
        ReplacementMap final;
        const auto later = [&](machine::Register reg) {
            if (reg.kind == machine::RegisterKind::Virtual) {
                if (const auto found = final.find(reg.id); found != final.end()) return found->second;
            }
            return reg;
        };
        // Each merge substituted simultaneously. Compose in reverse order
        // so an earlier rename cannot act on a name a later merge introduces.
        for (auto step = renamings.rbegin(); step != renamings.rend(); ++step) {
            ReplacementMap combined;
            for (const auto& [from, to] : *step) {
                const auto source = machine::Register::virtual_register({from}, to.mode);
                combined.emplace(from, later(resolve_replacement(source, *step)));
            }
            for (const auto& [from, to] : combined) final[from] = to;
        }
        rewrite_register_uses(function, later);
    }
    return changed;
}

std::vector<unsigned> loop_depths(const machine::Function& function) {
    std::vector<unsigned> depths(function.blocks.size());
    if (function.entry.value >= function.blocks.size()) return depths;
    for (const auto& loop : natural_loops(function, block_dominance(function))) {
        for (std::size_t block = 0; block < depths.size(); ++block) {
            if (loop.members[block]) ++depths[block];
        }
    }
    return depths;
}

bool sink_steps(machine::Function& function, const MachineInstructionPredicate& is_phi,
                const MachineInstructionPredicate& is_step) {
    const auto live = virtual_liveness(function, is_phi);
    const auto virt = [](machine::Register r) { return r.kind == machine::RegisterKind::Virtual; };
    bool changed = false;
    for (auto& block : function.blocks) {
        const auto& out = live.blocks[live.index(block.id)].out;
        auto& code = block.instructions;
        const auto end = code.size();
        std::vector<std::size_t> steps;
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> readers;
        for (auto n = end; n-- > 0;) {
            const auto& i = code[n];
            if (i.uses.size() != 1 || i.defs.size() != 1 || !virt(i.uses[0]) || !virt(i.defs[0]) ||
                out.contains(i.uses[0].id) || !is_step(i)) continue;
            steps.push_back(n);
            readers.try_emplace(i.uses[0].id);
            readers.try_emplace(i.defs[0].id);
        }
        if (steps.empty()) continue;
        for (std::size_t n = 0; n < end; ++n)
            for (const auto* regs : {&code[n].uses, &code[n].live_across_call})
                for (const auto r : *regs) if (virt(r))
                    if (const auto found = readers.find(r.id); found != readers.end()) found->second.push_back(n);
        // The order of the instructions as a ring that begins at `end`. A
        // moved step takes a place between its new neighbors.
        std::vector<std::size_t> next(end + 1), previous(end + 1);
        std::vector<double> place(end + 1);
        for (std::size_t n = 0; n <= end; ++n) {
            next[n] = n == end ? 0 : n + 1;
            previous[n] = n == 0 ? end : n - 1;
            place[n] = static_cast<double>(n);
        }
        bool moved = false;
        for (const auto step : steps) {
            auto last = step;
            for (const auto n : readers[code[step].uses[0].id]) if (place[n] > place[last]) last = n;
            if (last == step || machine::is_terminator(code[last].kind) ||
                std::ranges::any_of(readers[code[step].defs[0].id], [&](std::size_t n) {
                    return place[n] > place[step] && place[n] <= place[last];
                })) continue;
            const auto follower = next[last];
            const auto between = (place[last] + place[follower]) / 2;
            if (between <= place[last] || between >= place[follower]) continue;
            next[previous[step]] = next[step];
            previous[next[step]] = previous[step];
            next[last] = previous[follower] = step;
            previous[step] = last;
            next[step] = follower;
            place[step] = between;
            moved = true;
        }
        if (!moved) continue;
        std::vector<machine::Instruction> sorted;
        sorted.reserve(end);
        for (auto n = next[end]; n != end; n = next[n]) sorted.push_back(std::move(code[n]));
        code = std::move(sorted);
        changed = true;
    }
    return changed;
}

bool outruns_inner_loops(std::span<const unsigned> depths, std::span<const std::uint64_t> frequencies,
                         std::size_t dispatch) {
    for (std::size_t block = 0; block < depths.size(); ++block)
        if (depths[block] > depths[dispatch] && 2 * frequencies[block] > frequencies[dispatch]) return false;
    return true;
}

std::vector<std::optional<std::uint32_t>>
innermost_loop_headers(const machine::Function& function) {
    const auto count = function.blocks.size();
    std::vector<std::optional<std::uint32_t>> headers(count);
    if (function.entry.value >= count) return headers;
    std::vector<std::size_t> sizes(count);
    for (const auto& loop : natural_loops(function, block_dominance(function))) {
        for (std::size_t block = 0; block < count; ++block) {
            if (loop.members[block] && (!headers[block] || loop.size < sizes[block])) {
                headers[block] = loop.header;
                sizes[block] = loop.size;
            }
        }
    }
    return headers;
}

namespace {

// Recover the flow on the current CFG, including blocks added by lowering.
std::vector<std::uint64_t> sampled_flow(
    const machine::Function& function, EdgeCounts* edges = nullptr,
    bool observed_only = false) {
    const auto count = function.blocks.size();
    std::vector<std::optional<std::uint64_t>> known(count);
    bool any = false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return {};
        const auto& value = function.blocks[block];
        if (!observed_only || (value.count && value.count->observed))
            known[block] = value.sampled_executions();
        any = any || known[block].has_value();
    }
    if (!any) return {};
    return infer_block_counts(
        count,
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return function.blocks[block].successors;
        },
        known, edges, !observed_only);
}

std::optional<std::vector<std::uint64_t>> profile_frequencies(
    const machine::Function& function, std::uint64_t entry) {
    const auto counts = sampled_flow(function);
    if (counts.empty()) return std::nullopt;
    const auto count = counts.size();
    const auto runs = counts[function.entry.value];
    if (runs == 0) return std::nullopt;
    std::vector<std::uint64_t> result(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        // The product stays below 2^64 for counts below 2^40 and an entry
        // weight below 2^24.
        const auto scaled = counts[block] >= (std::uint64_t{1} << 40)
            ? counts[block] / runs * entry
            : counts[block] * entry / runs;
        result[block] = std::max<std::uint64_t>(1, scaled);
    }
    return result;
}

} // namespace

EdgeCounts estimated_edge_probabilities(const machine::Function& function) {
    EdgeCounts sampled;
    const auto measured = sampled_flow(function, &sampled, true);
    EdgeCounts result(function.blocks.size());
    // Keep the sum of known incoming flows separate from the volume of
    // predecessors whose contribution to a join is still unknown.
    static constexpr std::uint64_t count_limit = std::uint64_t{1} << 42;
    const auto add_count = [](std::uint64_t& total, std::uint64_t value) {
        total = std::min(total + std::min(value, count_limit), count_limit);
    };
    std::vector<std::uint64_t> incoming(sampled.size()), unresolved(sampled.size());
    if (!sampled.empty()) {
        for (const auto& block : function.blocks) {
            const auto source = block.id.value;
            for (const auto& [target, hits] : sampled[source]) add_count(incoming[target], hits);
            for (auto edge = block.successors.begin(); edge != block.successors.end(); ++edge) {
                const auto target = *edge;
                if (target.value < result.size() &&
                    std::find(block.successors.begin(), edge, target) == edge &&
                    std::ranges::none_of(sampled[source], [&](const auto& known_edge) {
                        return known_edge.first == target.value;
                    })) {
                    add_count(unresolved[target.value], block.sampled_executions().value_or(measured[source]));
                }
            }
        }
    }
    for (const auto& block : function.blocks) {
        auto& edges = result[block.id.value];
        for (const auto target : block.successors) {
            if (target.value < result.size() &&
                std::ranges::none_of(edges, [&](auto edge) { return edge.first == target.value; }))
                edges.emplace_back(target.value, 0);
        }
        if (edges.empty()) continue;
        for (auto& edge : edges) edge.second = branch_certain / edges.size();
        if (edges.size() == 2 && block.prediction) {
            const auto& prediction = *block.prediction;
            if (edges[0].first == prediction.truth && edges[1].first == prediction.falsity)
                edges[0].second = prediction.taken;
            if (edges[1].first == prediction.truth && edges[0].first == prediction.falsity)
                edges[0].second = branch_certain - prediction.taken;
            edges[1].second = branch_certain - edges[0].second;
        }

        if (sampled.empty()) continue;
        const auto& counts = sampled[block.id.value];
        if (counts.size() != edges.size()) {
            const auto runs = std::min(block.sampled_executions().value_or(measured[block.id.value]), count_limit);
            if (edges.size() != 2 || !runs) continue;
            std::array<std::optional<std::uint64_t>, 2> weight;
            for (std::size_t i = 0; i < edges.size(); ++i) {
                const auto target = edges[i].first;
                const auto known = std::ranges::find_if(counts, [&](const auto& edge) {
                    return edge.first == target;
                });
                if (known != counts.end()) {
                    weight[i] = std::min(known->second, runs);
                } else if (const auto hit = function.blocks[target].count;
                           hit && (hit->executions || hit->observed) && unresolved[target] > 0) {
                    const auto observed = std::min(hit->executions, count_limit);
                    const auto left = observed - std::min(observed, incoming[target]);
                    weight[i] = std::min(runs, apply_branch_probability(left,
                        runs * branch_certain / unresolved[target]));
                }
            }
            if (weight[0] || weight[1]) {
                const auto a = weight[0].value_or(runs - weight[1].value_or(0));
                const auto b = weight[1].value_or(runs - a);
                if (a + b > 0) {
                    edges[0].second = a * branch_certain / (a + b);
                    edges[1].second = branch_certain - edges[0].second;
                }
            }
            continue;
        }
        // Complete flow includes zero-count edges. A counted source with
        // inconsistent all-zero edges continues to use its estimate.
        std::uint64_t total = 0;
        for (const auto& [target, hits] : counts) total += hits;
        if (!total) continue;
        for (std::size_t index = 0; index < edges.size(); ++index) {
            const auto hits = counts[index].second;
            // Downscale exceptional profile counts before the fixed-point product.
            edges[index].second = total <= (std::uint64_t{1} << 43)
                ? hits * branch_certain / total
                : (hits >> 20) * branch_certain / (total >> 20);
        }
        if (edges.size() == 2) edges[1].second = branch_certain - edges[0].second;
    }
    return result;
}

// In a sequence of dispatch tests with a call on the only path
// back to the header, price that fallback as the uncommon exit
// from dispatch. Do not let the generic trip count make the retry
// hotter than all successful arms combined. Keep explicit hints.
static bool retry_dispatch(const machine::Function& function, const NaturalLoop& loop, EdgeCounts& odds) {
    if (loop.size < 3) return false;
    const auto call = [](const auto& op) { return op.kind == machine::InstructionKind::Call; };
    auto id = loop.header;
    for (std::size_t i = 1; i < loop.size; ++i) {
        const auto& block = function.blocks[id];
        if (block.successors.size() != 2 || odds[id].size() != 2 ||
            std::ranges::any_of(block.instructions, call)) return false;
        const auto first = block.successors.front().value;
        const auto last = block.successors.back().value;
        if (loop.members[first] == loop.members[last]) return false;
        const auto next = loop.members[first] ? first : last;
        if (next == loop.header || function.blocks[next].predecessors.size() != 1) return false;
        if (i + 1 == loop.size) {
            const auto& latch = function.blocks[next];
            if (latch.successors.size() != 1 || latch.successors.front().value != loop.header ||
                std::ranges::none_of(latch.instructions, call) ||
                edge_probability(odds, id, next) != branch_certain - branch_certain / static_loop_iterations)
                return false;
            std::swap(odds[id].front().second, odds[id].back().second);
        }
        id = next;
    }
    return true;
}

static std::vector<std::uint64_t> estimate_frequencies(
    const machine::Function& function, std::uint64_t entry, bool* retry) {
    const auto count = function.blocks.size();
    if (function.entry.value >= count) return std::vector<std::uint64_t>(count, 1);
    if (auto profiled = profile_frequencies(function, entry)) return std::move(*profiled);
    const auto dominance = block_dominance(function);
    auto loops = natural_loops(function, dominance);
    auto odds = estimated_edge_probabilities(function);
    if (retry) {
        *retry = std::erase_if(loops, [&](const NaturalLoop& loop) {
            return retry_dispatch(function, loop, odds);
        }) != 0;
    }
    auto result = static_block_frequencies(
        count, function.entry.value,
        [&](auto block) -> const auto& { return function.blocks[block].successors; },
        [&](auto block) -> const auto& { return function.blocks[block].predecessors; },
        dominance, loops, [&](auto from, auto to) { return edge_probability(odds, from, to); });
    for (auto& frequency : result)
        frequency = std::max<std::uint64_t>(1, apply_branch_probability(entry, frequency));
    return result;
}

std::vector<std::uint64_t> estimated_block_frequencies(
    const machine::Function& function, std::uint64_t entry) {
    return estimate_frequencies(function, entry, nullptr);
}

FrameFrequencies frame_frequencies(const machine::Function& function, std::uint64_t entry) {
    FrameFrequencies result;
    result.runs = estimate_frequencies(function, entry, &result.retry);
    return result;
}

bool merge_linear_blocks(machine::Function& function,
                         const MachineInstructionPredicate& is_phi,
                         const MachineBlockPredicate& is_addressable) {
    bool changed = false;
    for (auto& head : function.blocks) {
        while (!head.instructions.empty() &&
               head.instructions.back().kind == machine::InstructionKind::Branch &&
               head.successors.size() == 1) {
            const auto next_id = head.successors.front();
            if (next_id == head.id || next_id == function.entry ||
                next_id.value >= function.blocks.size()) {
                break;
            }
            auto& next = function.blocks[next_id.value];
            if (next.predecessors != std::vector{head.id} ||
                next.instructions.empty() ||
                (is_addressable && is_addressable(next_id)) ||
                std::any_of(next.instructions.begin(), next.instructions.end(), is_phi)) {
                break;
            }
            head.instructions.pop_back();
            head.origins.insert(head.origins.end(), next.origins.begin(), next.origins.end());
            head.probes.insert(head.probes.end(), next.probes.begin(), next.probes.end());
            head.instructions.insert(head.instructions.end(),
                                     std::make_move_iterator(next.instructions.begin()),
                                     std::make_move_iterator(next.instructions.end()));
            head.successors = std::move(next.successors);
            head.prediction = std::exchange(next.prediction, std::nullopt);
            for (const auto successor : head.successors) {
                auto& block = function.blocks[successor.value];
                std::replace(block.predecessors.begin(), block.predecessors.end(),
                             next_id, head.id);
                for (auto& instruction : block.instructions) {
                    if (!is_phi(instruction)) continue;
                    for (auto& operand : instruction.operands) {
                        auto* edge = std::get_if<machine::BlockOperand>(&operand);
                        if (edge && edge->target == next_id) edge->target = head.id;
                    }
                }
            }
            machine::Instruction unreachable;
            unreachable.kind = machine::InstructionKind::Unreachable;
            unreachable.location = next.location;
            next.instructions = {std::move(unreachable)};
            next.predecessors.clear();
            next.successors.clear();
            next.reachable = false;
            std::erase(function.layout, next_id);
            function.layout.push_back(next_id);
            changed = true;
        }
    }
    return changed;
}

namespace {

// Points are local to a block and ordered backwards: the end, then the
// definitions and the inputs of each instruction.
struct PressurePoint {
    std::vector<unsigned> counts;
    LiveSet constants;
};

struct BlockPressure {
    std::vector<PressurePoint> points;
    std::vector<unsigned> across_calls;
    LiveSet out;
};

class LoopPressure {
public:
    std::vector<BlockPressure> blocks;
    std::vector<std::uint32_t> call_blocks;

    LoopPressure(const machine::Function& function, const LoopConstantPolicy& policy,
                 const MachineInstructionPredicate& constant)
        : blocks(function.blocks.size()), function_(function), policy_(policy) {
        banks_.reserve(function.virtual_registers.size());
        for (std::uint32_t id = 0; id < function.virtual_registers.size(); ++id) {
            auto bank = policy.bank(machine::Register::virtual_register(
                {id}, function.virtual_registers[id]));
            if (bank && *bank >= policy.capacity.size()) bank.reset();
            banks_.push_back(bank);
        }
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (!constant(instruction)) continue;
                ranges_[instruction.defs.front().id];
                for (const auto reg : instruction.uses)
                    if (reg.kind == machine::RegisterKind::Virtual) ranges_[reg.id];
                for (const auto reg : instruction.clobbers) {
                    if (banked(reg)) ranges_[reg.id];
                }
            }
        }
        if (ranges_.empty()) return;
        auto live = compute_liveness(function, banks_.size(),
            [&](machine::Register reg) -> std::optional<std::size_t> {
                return banked(reg) ? std::optional<std::size_t>(reg.id) : std::nullopt;
            }, policy.is_phi);
        for (const auto& block : function.blocks) {
            const auto b = block.id.value;
            blocks[b].out = std::move(live.blocks[b].out);
            blocks[b].out.each([&](std::size_t id) {
                if (auto it = ranges_.find(id); it != ranges_.end()) {
                    it->second.out.push_back(b);
                }
            });
            for (const auto& instruction : block.instructions) {
                if (policy.is_phi(instruction)) {
                    for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2) {
                        const auto from = std::get<machine::BlockOperand>(instruction.operands[i]).target;
                        const auto reg = std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value;
                        if (reg.kind == machine::RegisterKind::Virtual && ranges_.contains(reg.id)) {
                            ranges_.at(reg.id).edges.push_back(from.value);
                        }
                    }
                } else {
                    for (const auto reg : instruction.uses) {
                        if (reg.kind != machine::RegisterKind::Virtual || !ranges_.contains(reg.id)) continue;
                        auto& reads = ranges_.at(reg.id).reads;
                        if (reads.empty() || reads.back() != b) reads.push_back(b);
                    }
                }
            }
            measure(b);
            if (!blocks[b].across_calls.empty()) call_blocks.push_back(b);
        }
    }

    bool empty() const { return ranges_.empty(); }

    // A moved address may shorten its base's live range. live_in
    // rechecks the original blocks for surviving reads.
    void move_read(machine::Register base, std::uint32_t block) {
        ranges_.at(base.id).reads.push_back(block);
    }

    // Rebuild changed ranges from actual reads so that removing the last
    // read on a cycle also removes its liveness.
    void refresh(const std::vector<machine::Register>& edits,
                 const ReplacementMap& replacements,
                 std::vector<std::uint32_t> changed) {
        LiveSet values;
        for (const auto reg : edits) {
            if (banked(reg)) values.insert(reg.id);
        }
        for (const auto& [from, to] : replacements) {
            values.insert(from);
            values.insert(to.id);
            const auto source = machine::Register::virtual_register({from}, function_.virtual_registers[from]);
            const auto kept_id = resolve_replacement(source, replacements).id;
            if (from == kept_id) continue;
            auto& old = ranges_.at(from);
            auto& kept = ranges_.at(kept_id);
            changed.insert(changed.end(), old.reads.begin(), old.reads.end());
            kept.reads.insert(kept.reads.end(), old.reads.begin(), old.reads.end());
            kept.edges.insert(kept.edges.end(), old.edges.begin(), old.edges.end());
            old.reads.clear();
            old.edges.clear();
        }
        values.each([&](std::size_t id) {
            if (!banks_[id]) return;
            auto& range = ranges_.at(id);
            const auto old_out = std::move(range.out);
            range.out.clear();
            for (const auto b : old_out) blocks[b].out.erase(id);
            const auto mark_out = [&](std::uint32_t b) {
                if (!blocks[b].out.contains(id)) {
                    blocks[b].out.insert(id);
                    range.out.push_back(b);
                }
            };
            const auto mark_inputs = [&](std::uint32_t b) {
                for (const auto pred : function_.blocks[b].predecessors) mark_out(pred.value);
            };
            // An ordinary read reaches the incoming edges only if it
            // precedes the block's first kill. A PHI reads its named edge.
            for (const auto b : range.reads) {
                if (live_in(b, id, false)) mark_inputs(b);
            }
            for (const auto b : range.edges) mark_out(b);
            for (std::size_t i = 0; i < range.out.size(); ++i) {
                const auto b = range.out[i];
                if (live_in(b, id, true)) mark_inputs(b);
            }
            std::sort(range.out.begin(), range.out.end());
            std::set_symmetric_difference(old_out.begin(), old_out.end(),
                                          range.out.begin(), range.out.end(),
                                          std::back_inserter(changed));
        });
        std::sort(changed.begin(), changed.end());
        changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
        for (const auto b : changed) measure(b);
    }

private:
    struct Range {
        std::vector<std::uint32_t> reads, edges, out;
    };
    const machine::Function& function_;
    const LoopConstantPolicy& policy_;
    std::vector<std::optional<unsigned>> banks_;
    std::unordered_map<std::size_t, Range> ranges_;

    bool banked(machine::Register reg) const {
        return reg.kind == machine::RegisterKind::Virtual && reg.id < banks_.size() && banks_[reg.id];
    }

    bool live_in(std::uint32_t block, std::size_t id, bool live_out) const {
        const auto matches = [id](machine::Register r) {
            return r.kind == machine::RegisterKind::Virtual && r.id == id;
        };
        for (const auto& inst : function_.blocks[block].instructions) {
            if (!policy_.is_phi(inst) && std::any_of(inst.uses.begin(), inst.uses.end(), matches)) return true;
            if (std::any_of(inst.defs.begin(), inst.defs.end(), matches) ||
                std::any_of(inst.clobbers.begin(), inst.clobbers.end(), matches)) return false;
        }
        return live_out;
    }

    void measure(std::uint32_t b) {
        auto& block = blocks[b];
        auto live = block.out;
        PressurePoint current{std::vector<unsigned>(policy_.capacity.size()), {}};
        live.each([&](std::size_t id) {
            ++current.counts[*banks_[id]];
            if (ranges_.contains(id)) current.constants.insert(id);
        });
        const auto& code = function_.blocks[b].instructions;
        block.points.clear();
        block.points.reserve(1 + 2 * code.size());
        block.points.push_back(current);
        block.across_calls.clear();
        for (auto it = code.rbegin(); it != code.rend(); ++it) {
            auto& at = block.points.emplace_back(current);
            for (const auto def : it->defs) {
                if (banked(def) && !live.contains(def.id)) ++at.counts[*banks_[def.id]];
                if (def.kind == machine::RegisterKind::Virtual && ranges_.contains(def.id)) {
                    at.constants.insert(def.id);
                }
            }
            for (const auto def : it->defs) {
                if (banked(def) && live.contains(def.id)) {
                    live.erase(def.id);
                    --current.counts[*banks_[def.id]];
                    current.constants.erase(def.id);
                }
            }
            if (it->kind == machine::InstructionKind::Call) {
                block.across_calls.resize(current.counts.size());
                for (std::size_t bank = 0; bank < current.counts.size(); ++bank) {
                    block.across_calls[bank] = std::max(block.across_calls[bank], current.counts[bank]);
                }
            }
            if (!policy_.is_phi(*it)) {
                for (const auto use : it->uses) {
                    if (!banked(use) || live.contains(use.id)) continue;
                    live.insert(use.id);
                    ++current.counts[*banks_[use.id]];
                    if (ranges_.contains(use.id)) current.constants.insert(use.id);
                }
            }
            block.points.push_back(current);
        }
    }

};

bool control_transfer(const machine::Instruction& instruction) {
    switch (instruction.kind) {
    case machine::InstructionKind::Branch:
    case machine::InstructionKind::ConditionalBranch:
    case machine::InstructionKind::IndirectBranch:
    case machine::InstructionKind::Return:
    case machine::InstructionKind::Unreachable:
    case machine::InstructionKind::Trap: return true;
    default: return false;
    }
}

} // namespace

bool rematerialize_phi_constants(machine::Function& function,
                                 const PhiConstantPolicy& policy) {
    const auto count = function.blocks.size();
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
    }
    // Each constant's block and materialization, by virtual register.
    std::unordered_map<std::uint32_t,
                       std::pair<std::uint32_t, machine::Instruction>>
        constants;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (structurally_pure_single_definition(instruction) &&
                instruction.uses.empty() && policy.is_constant(instruction)) {
                constants.emplace(instruction.defs.front().id,
                                  std::pair{block.id.value, instruction});
            }
        }
    }
    if (constants.empty()) return false;
    // Copies by predecessor and original register.
    std::map<std::pair<std::uint32_t, std::uint32_t>, machine::Register> copies;
    std::vector<std::vector<machine::Instruction>> inserted(count);
    for (auto& block : function.blocks) {
        for (auto& phi : block.instructions) {
            if (!policy.is_phi(phi)) continue;
            for (std::size_t index = 0; index < phi.uses.size(); ++index) {
                const auto source = phi.uses[index];
                const auto* predecessor =
                    2 * index < phi.operands.size()
                        ? std::get_if<machine::BlockOperand>(
                              &phi.operands[2 * index])
                        : nullptr;
                const auto found = source.kind == machine::RegisterKind::Virtual
                    ? constants.find(source.id) : constants.end();
                if (!predecessor || found == constants.end() ||
                    found->second.first == predecessor->target.value ||
                    predecessor->target.value >= count) {
                    continue;
                }
                const auto key =
                    std::pair{predecessor->target.value, source.id};
                auto copy = copies.find(key);
                if (copy == copies.end()) {
                    auto materialization = found->second.second;
                    const auto target =
                        policy.clone_register(function, source);
                    materialization.defs.front() = target;
                    inserted[predecessor->target.value].push_back(
                        std::move(materialization));
                    copy = copies.emplace(key, target).first;
                }
                phi.uses[index] = copy->second;
                phi.operands[2 * index + 1] =
                    machine::RegisterOperand{copy->second};
            }
        }
    }
    if (copies.empty()) return false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (inserted[block].empty()) continue;
        auto& instructions = function.blocks[block].instructions;
        auto position = instructions.end();
        if (!instructions.empty() && control_transfer(instructions.back())) {
            position = std::prev(instructions.end());
        }
        instructions.insert(position, inserted[block].begin(),
                            inserted[block].end());
    }
    std::unordered_set<std::uint32_t> read;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual) {
                    read.insert(use.id);
                }
            }
            for (const auto& value : instruction.live_across_call) {
                if (value.kind == machine::RegisterKind::Virtual) {
                    read.insert(value.id);
                }
            }
        }
    }
    for (const auto& [key, copy] : copies) {
        (void)copy;
        const auto original = key.second;
        if (read.contains(original)) continue;
        auto& instructions =
            function.blocks[constants.at(original).first].instructions;
        std::erase_if(instructions, [&](const machine::Instruction& value) {
            return value.defs.size() == 1 &&
                   value.defs.front().kind == machine::RegisterKind::Virtual &&
                   value.defs.front().id == original;
        });
    }
    return true;
}

bool hoist_loop_constants(machine::Function& function,
                          const LoopConstantPolicy& policy) {
    const auto count = function.blocks.size();
    if (count < 2 || function.entry.value >= count) return false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
    }
    const auto dominance = block_dominance(function);
    auto loops = natural_loops(function, dominance);
    if (loops.empty()) return false;
    std::stable_sort(loops.begin(), loops.end(),
                     [](const NaturalLoop& left, const NaturalLoop& right) {
                         return left.size < right.size;
                     });
    // A constant that only PHIs read still costs a copy on every edge, and
    // one that only calls or copies into fixed registers read costs a copy
    // into its argument or result register.
    std::vector<bool> operand_use(function.virtual_registers.size());
    std::vector<bool> operation_use(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (policy.is_phi(instruction)) continue;
            const bool placement = instruction.kind == machine::InstructionKind::Call ||
                (instruction.kind == machine::InstructionKind::Copy &&
                 instruction.defs.size() == 1 &&
                 instruction.defs.front().kind == machine::RegisterKind::Physical);
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < operand_use.size()) {
                    operand_use[use.id] = true;
                    operation_use[use.id] = operation_use[use.id] || !placement;
                }
            }
        }
    }
    const auto constant = [&](const machine::Instruction& instruction) {
        return ((policy.is_unchanging && policy.is_unchanging(instruction)) ||
                (structurally_pure_single_definition(instruction) &&
                 (instruction.uses.empty() ? policy.is_constant(instruction) :
                  policy.is_address && instruction.uses.size() == 1 &&
                  instruction.uses.front().kind == machine::RegisterKind::Virtual &&
                  instruction.clobbers.empty() && policy.is_address(instruction)))) &&
               instruction.defs.front().id < operand_use.size() &&
               operand_use[instruction.defs.front().id] &&
               policy.bank(instruction.defs.front()).has_value();
    };
    // A hoisted constant is live at every point of the loop it leaves and
    // at the end of the loop's preheader, so it adds a register at each of
    // them where it was not already live. Constants are hoisted while
    // every such point stays within the bank's limit: its capacity, or the
    // function's peak when that is higher but still within the bank's
    // colors, since a point that stays below the peak needs no new color.
    LoopPressure pressure(function, policy, constant);
    if (pressure.empty()) return false;
    std::vector<unsigned> limit = policy.capacity;
    for (std::size_t bank = 0; bank < limit.size(); ++bank) {
        unsigned peak = 0;
        for (const auto& block : pressure.blocks) {
            for (const auto& at : block.points) peak = std::max(peak, at.counts[bank]);
        }
        if (bank < policy.colors.size() && peak <= policy.colors[bank]) {
            limit[bank] = std::max(limit[bank], peak);
        }
    }
    bool changed = false;
    std::vector<bool> visited(count);
    std::vector<std::uint64_t> estimates;
    std::span<const std::uint64_t> frequencies = policy.frequencies;
    for (const auto& loop : loops) {
        std::optional<std::uint32_t> preheader;
        bool unique = true;
        for (const auto predecessor :
             function.blocks[loop.header].predecessors) {
            if (predecessor.value >= count ||
                loop.members[predecessor.value]) {
                continue;
            }
            if (preheader && *preheader != predecessor.value) unique = false;
            preheader = predecessor.value;
        }
        if (!preheader || !unique ||
            function.blocks[*preheader].instructions.empty() ||
            !control_transfer(function.blocks[*preheader].instructions.back())) {
            continue;
        }
        // Every member reaches a back edge without passing through the
        // header. Visit just those blocks, in the original decision order.
        std::vector<std::uint32_t> members{loop.header};
        visited[loop.header] = true;
        for (std::size_t i = 0; i < members.size(); ++i) {
            for (const auto pred : function.blocks[members[i]].predecessors) {
                if (pred.value < count && loop.members[pred.value] && !visited[pred.value]) {
                    visited[pred.value] = true;
                    members.push_back(pred.value);
                }
            }
        }
        for (const auto b : members) visited[b] = false;
        std::sort(members.begin(), members.end());
        bool calls = false;
        bool candidates = false;
        for (const auto block : members) {
            for (const auto& instruction : function.blocks[block].instructions) {
                calls = calls ||
                        instruction.kind == machine::InstructionKind::Call;
                candidates = candidates || constant(instruction);
            }
        }
        if (!candidates) continue;
        // A constant hoisted out of a loop with calls lives across them in
        // a call-preserved color. The function already preserves as many
        // as the values live across its busiest call; those that the
        // loop's calls leave free cost nothing more.
        std::vector<unsigned> preserved_free(limit.size());
        std::vector<unsigned> volatile_free;
        if (calls) {
            std::vector<unsigned> busiest(limit.size());
            std::vector<unsigned> busiest_in_loop(limit.size());
            for (const auto block : pressure.call_blocks) {
                const auto& across = pressure.blocks[block].across_calls;
                for (std::size_t bank = 0; bank < across.size(); ++bank) {
                    busiest[bank] = std::max(busiest[bank], across[bank]);
                    if (loop.members[block]) {
                        busiest_in_loop[bank] =
                            std::max(busiest_in_loop[bank], across[bank]);
                    }
                }
            }
            for (std::size_t bank = 0; bank < limit.size(); ++bank) {
                preserved_free[bank] = busiest[bank] - busiest_in_loop[bank];
            }
            if (policy.spare_volatile_colors && policy.costly_constant) {
                volatile_free = policy.spare_volatile_colors(members);
                for (std::size_t bank = 0; bank < volatile_free.size(); ++bank)
                    volatile_free[bank] -= std::min(volatile_free[bank], busiest_in_loop[bank]);
            }
        }
        // Given block frequencies, a constant may also cross the loop's
        // calls in a color they change: the allocator splits it around each
        // of them, a store and a reload, or forms it again where it is read.
        // That pays when its formations in the loop run more often than the
        // preheader and twice the loop's calls together.
        if (calls && policy.price_backedges && frequencies.empty()) {
            estimates = estimated_block_frequencies(function, 65536);
            frequencies = estimates;
        }
        const auto frequency = [&](std::uint32_t block) {
            return block < frequencies.size() ? frequencies[block] : std::uint64_t{0};
        };
        std::uint64_t call_weight = 0;
        if (calls && !frequencies.empty()) {
            for (const auto block : members) {
                for (const auto& instruction : function.blocks[block].instructions) {
                    if (instruction.kind == machine::InstructionKind::Call) {
                        call_weight += frequency(block);
                    }
                }
            }
        }
        const auto formed_often = [&](const machine::Instruction& value) {
            if (frequencies.empty() || policy.profitable_split) return false;
            std::uint64_t formed = 0;
            for (const auto block : members) {
                for (const auto& instruction : function.blocks[block].instructions) {
                    if (constant(instruction) &&
                        same_selected_expression(instruction, value) &&
                        policy.bank(instruction.defs.front()) ==
                            policy.bank(value.defs.front())) {
                        formed += frequency(block);
                    }
                }
            }
            const auto before = frequency(*preheader);
            // A cold arm can beat the call price yet add work on most
            // trips. Header visits less entries estimate the back edges.
            if (policy.price_backedges && formed + before < frequency(loop.header))
                return false;
            return formed > before + 2 * call_weight;
        };

        // A value that an innermost loop never mentions can leave its register
        // to a constant of the loop.
        auto room = limit;
        const bool innermost = std::ranges::none_of(loops, [&](const auto& other) {
            return &other != &loop && other.header != loop.header && loop.members[other.header];
        });
        if (policy.sleepers_yield && innermost && !calls) {
            std::unordered_set<std::uint32_t> mentioned;
            for (const auto b : members) for (const auto& instruction : function.blocks[b].instructions)
                for (const auto* list : {&instruction.defs, &instruction.uses})
                    for (const auto reg : *list) if (reg.kind == machine::RegisterKind::Virtual) mentioned.insert(reg.id);
            pressure.blocks[loop.header].out.each([&](std::size_t id) {
                const auto reg = machine::Register::virtual_register({static_cast<std::uint32_t>(id)}, function.virtual_registers[id]);
                const auto bank = policy.bank(reg);
                if (bank && *bank < room.size() && !mentioned.contains(reg.id) && std::ranges::all_of(members, [&](auto b) {
                        return pressure.blocks[b].out.contains(id);
                    })) ++room[*bank];
            });
        }

        // The loop's points, and the preheader's end and terminator, before
        // which the constants go.
        std::vector<const PressurePoint*> region;
        for (const auto b : members) {
            for (const auto& point : pressure.blocks[b].points) region.push_back(&point);
        }
        for (std::size_t i = 0; i < 3; ++i) {
            region.push_back(&pressure.blocks[*preheader].points[i]);
        }
        std::vector<std::vector<unsigned>> added(
            region.size(), std::vector<unsigned>(limit.size()));
        auto& target = function.blocks[*preheader].instructions;
        ReplacementMap replacements;
        std::vector<machine::Instruction> hoisted;
        std::unordered_set<std::uint32_t> joined;
        std::vector<std::uint32_t> changed_blocks;
        std::vector<machine::Register> edits;
        const auto based = [](const machine::Instruction& instruction) {
            return !instruction.uses.empty() && instruction.uses.front().kind == machine::RegisterKind::Virtual;
        };
        const auto note_edit = [&](std::uint32_t block, const machine::Instruction& instruction) {
            changed_blocks.push_back(block);
            edits.push_back(instruction.defs.front());
            edits.insert(edits.end(), instruction.clobbers.begin(), instruction.clobbers.end());
            if (based(instruction)) {
                const auto base = instruction.uses.front();
                edits.push_back(base);
                pressure.move_read(base, *preheader);
            }
        };
        if (policy.prioritize_latch && !calls) {
            const auto& predecessors = function.blocks[loop.header].predecessors;
            const auto back_edge = [&](auto block) { return loop.members[block.value]; };
            if (std::ranges::count_if(predecessors, back_edge) == 1) {
                auto latch = *std::ranges::find_if(predecessors, back_edge);
                std::vector<bool> tail(count);
                while (latch.value != loop.header && !tail[latch.value]) {
                    tail[latch.value] = true;
                    const auto& incoming = function.blocks[latch.value].predecessors;
                    if (incoming.size() != 1 || !back_edge(incoming.front()) ||
                        function.blocks[incoming.front().value].successors.size() != 1) break;
                    latch = incoming.front();
                }
                std::stable_partition(members.begin(), members.end(), [&](auto block) {
                    return tail[block];
                });
            }
        }
        for (const auto block : members) {
            auto& instructions = function.blocks[block].instructions;
            // What leaves the block stays as an instruction without effect
            // until the whole block has been read.
            std::vector<bool> gone;
            const auto remove = [&](const machine::Instruction& instruction) {
                gone.resize(instructions.size());
                gone[static_cast<std::size_t>(&instruction - instructions.data())] = true;
            };
            for (auto instruction = instructions.begin(); instruction != instructions.end(); ++instruction) {
                // A virtual SSA input live out of the unique preheader
                // is available here and cannot be defined in the loop.
                if (!constant(*instruction) ||
                    (based(*instruction) &&
                     !pressure.blocks[*preheader].out.contains(instruction->uses.front().id))) continue;
                const auto equal = [&](const machine::Instruction& other) {
                    return same_selected_expression(other, *instruction) &&
                           policy.bank(other.defs.front()) ==
                               policy.bank(instruction->defs.front());
                };
                const auto replace = [&](machine::Register value) {
                    note_edit(block, *instruction);
                    replacements[instruction->defs.front().id] = value;
                    *instruction = {};
                    remove(*instruction);
                };
                const auto merged = std::find_if(hoisted.begin(),
                                                 hoisted.end(), equal);
                if (merged != hoisted.end()) {
                    replace(merged->defs.front());
                    continue;
                }
                // The preheader may pass the value on for another loop.
                const auto held = policy.is_unchanging && policy.is_unchanging(*instruction)
                    ? std::ranges::find_if(target, [&](const auto& other) {
                          return constant(other) && equal(other) &&
                              pressure.blocks[*preheader].out.contains(other.defs.front().id);
                      }) : target.end();
                if (held != target.end() && joined.contains(held->defs.front().id)) {
                    replace(held->defs.front());
                    continue;
                }
                const auto bank = *policy.bank(instruction->defs.front());
                const auto id = instruction->defs.front().id;
                const auto live = [&](const PressurePoint* point) {
                    return point->constants.contains(id) ||
                        (held != target.end() && point->constants.contains(held->defs.front().id));
                };
                const bool preserved = calls && preserved_free[bank] != 0;
                const bool use_volatile = bank < volatile_free.size() && volatile_free[bank] != 0 &&
                    policy.costly_constant(*instruction);
                bool fits = !calls ||
                    (operation_use[instruction->defs.front().id] &&
                     (preserved || use_volatile || formed_often(*instruction)));
                for (std::size_t index = 0; index < region.size() && fits;
                     ++index) {
                    const auto point = region[index];
                    fits = point->counts[bank] + added[index][bank] +
                           (live(point) ? 0U : 1U) <= room[bank];
                }
                // Let a target price a spill of the invariant itself
                // when the loop cannot spare a register throughout.
                if (!fits && calls && operation_use[id] && policy.profitable_split &&
                    frequency(block) > frequency(*preheader)) {
                    fits = policy.profitable_split(*instruction, function.blocks[block],
                                                    function.blocks[*preheader], call_weight);
                }
                if (!fits) continue;
                for (std::size_t index = 0; index < region.size(); ++index) {
                    if (!live(region[index])) ++added[index][bank];
                }
                if (preserved) --preserved_free[bank];
                if (bank < volatile_free.size() && volatile_free[bank]) --volatile_free[bank];
                if (held != target.end()) {
                    joined.insert(held->defs.front().id);
                    replace(held->defs.front());
                    continue;
                }
                note_edit(block, *instruction);
                hoisted.push_back(std::exchange(*instruction, {}));
                remove(*instruction);
            }
            if (!gone.empty()) std::erase_if(instructions, [&](const machine::Instruction& instruction) {
                return gone[static_cast<std::size_t>(&instruction - instructions.data())];
            });
        }
        if (hoisted.empty() && replacements.empty()) continue;
        target.insert(target.end() - 1,
                      std::make_move_iterator(hoisted.begin()),
                      std::make_move_iterator(hoisted.end()));
        if (!replacements.empty()) apply_replacements(function, replacements);
        changed = true;
        // Outer loops see the constants in this loop's preheader.
        if (&loop != &loops.back()) {
            changed_blocks.push_back(*preheader);
            pressure.refresh(edits, replacements, std::move(changed_blocks));
        }
    }
    return changed;
}

bool copy_rotating_phis(machine::Function& function,
                        const MachineInstructionPredicate& is_phi,
                        const RegisterFactory& clone_register) {
    const auto count = function.blocks.size();
    if (count < 2 || function.entry.value >= count) return false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
    }
    const auto dominance = block_dominance(function);
    bool changed = false;
    for (const auto& loop : natural_loops(function, dominance)) {
        auto& header = function.blocks[loop.header];
        std::optional<std::uint32_t> latch;
        unsigned latches = 0;
        for (const auto predecessor : header.predecessors) {
            if (predecessor.value < count && loop.members[predecessor.value]) {
                latch = predecessor.value;
                ++latches;
            }
        }
        if (latches != 1) continue;
        // Each header PHI's value on the back edge.
        std::unordered_map<std::uint32_t, machine::Register> carried;
        for (const auto& phi : header.instructions) {
            if (!is_phi(phi) || phi.defs.size() != 1) continue;
            for (std::size_t index = 0; index + 1 < phi.operands.size();
                 index += 2) {
                const auto* from =
                    std::get_if<machine::BlockOperand>(&phi.operands[index]);
                const auto* value = std::get_if<machine::RegisterOperand>(
                    &phi.operands[index + 1]);
                if (from && value && from->target.value == *latch) {
                    carried.emplace(phi.defs.front().id, value->value);
                }
            }
        }
        for (auto& phi : header.instructions) {
            if (!is_phi(phi) || phi.defs.size() != 1) continue;
            const auto fed = phi.defs.front();
            const auto found = carried.find(fed.id);
            if (found == carried.end()) continue;
            // `fed` takes the value of `rotated`, another PHI of the header,
            // whose own new value the latch computes.
            const auto rotated = found->second;
            const auto next = carried.find(rotated.id);
            if (rotated.kind != machine::RegisterKind::Virtual ||
                rotated.id == fed.id || next == carried.end() ||
                next->second.kind != machine::RegisterKind::Virtual ||
                rotated.id >= function.virtual_register_classes.size() ||
                fed.id >= function.virtual_register_classes.size() ||
                // A register copy cannot carry a memory object's contents.
                function.virtual_register_classes[rotated.id] == machine::VirtualRegisterClass::Memory ||
                function.virtual_register_classes[rotated.id] !=
                    function.virtual_register_classes[fed.id]) {
                continue;
            }
            // The block of the loop that computes it, which every pass to
            // the latch runs through.
            std::vector<machine::Instruction>* instructions = nullptr;
            std::vector<machine::Instruction>::iterator update;
            for (std::uint32_t block = 0; block < count && !instructions;
                 ++block) {
                if (!loop.members[block] || block == loop.header ||
                    !dominance.dominates(block, *latch)) {
                    continue;
                }
                auto& candidates = function.blocks[block].instructions;
                update = std::find_if(
                    candidates.begin(), candidates.end(),
                    [&](const machine::Instruction& instruction) {
                        return std::find(instruction.defs.begin(),
                                         instruction.defs.end(),
                                         next->second) != instruction.defs.end();
                    });
                if (update != candidates.end()) instructions = &candidates;
            }
            if (!instructions || is_phi(*update)) continue;
            // The PHI it feeds must be dead from there on through the pass:
            // read neither at or after the update in its block nor in a
            // block the pass reaches from there before the header.
            const auto updating = static_cast<std::uint32_t>(
                std::find_if(function.blocks.begin(), function.blocks.end(),
                             [&](const machine::Block& block) {
                                 return &block.instructions == instructions;
                             }) -
                function.blocks.begin());
            const auto at = static_cast<std::size_t>(
                update - instructions->begin());
            std::vector<bool> after(count);
            std::vector<std::uint32_t> pending;
            for (const auto successor : function.blocks[updating].successors) {
                pending.push_back(successor.value);
            }
            while (!pending.empty()) {
                const auto block = pending.back();
                pending.pop_back();
                if (block >= count || !loop.members[block] ||
                    block == loop.header || after[block]) {
                    continue;
                }
                after[block] = true;
                for (const auto successor : function.blocks[block].successors) {
                    pending.push_back(successor.value);
                }
            }
            bool dead = true;
            for (const auto& block : function.blocks) {
                for (std::size_t index = 0;
                     index < block.instructions.size() && dead; ++index) {
                    const auto& instruction = block.instructions[index];
                    if (std::find(instruction.uses.begin(),
                                  instruction.uses.end(),
                                  fed) == instruction.uses.end()) {
                        continue;
                    }
                    if (is_phi(instruction)) {
                        // Read at the end of the predecessor it arrives from.
                        for (std::size_t operand = 0;
                             operand + 1 < instruction.operands.size();
                             operand += 2) {
                            const auto* from = std::get_if<machine::BlockOperand>(
                                &instruction.operands[operand]);
                            const auto* value =
                                std::get_if<machine::RegisterOperand>(
                                    &instruction.operands[operand + 1]);
                            if (from && value && value->value == fed &&
                                from->target.value < count &&
                                (from->target.value == updating ||
                                 after[from->target.value])) {
                                dead = false;
                            }
                        }
                    } else if ((block.id.value == updating && index >= at) ||
                               after[block.id.value]) {
                        dead = false;
                    }
                }
            }
            if (!dead) continue;
            machine::Instruction copy;
            copy.kind = machine::InstructionKind::Copy;
            copy.location = phi.location;
            copy.inline_site = phi.inline_site;
            const auto target = clone_register(function, rotated);
            copy.uses = {rotated};
            copy.defs = {target};
            // Before the loop computes the rotated PHI's new value, so that
            // value may take the rotated PHI's color.
            instructions->insert(update, std::move(copy));
            for (std::size_t index = 0; index + 1 < phi.operands.size();
                 index += 2) {
                const auto* from =
                    std::get_if<machine::BlockOperand>(&phi.operands[index]);
                auto* value = std::get_if<machine::RegisterOperand>(
                    &phi.operands[index + 1]);
                if (from && value && from->target.value == *latch) {
                    value->value = target;
                    if (index / 2 < phi.uses.size()) phi.uses[index / 2] = target;
                }
            }
            found->second = target;
            changed = true;
        }
    }
    return changed;
}

bool sink_past_calls(machine::Function& function,
                     const CallSinkingPolicy& policy) {
    const auto live = virtual_liveness(function, policy.is_phi);
    const auto virtual_id = [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind != machine::RegisterKind::Virtual) return std::nullopt;
        return reg.id;
    };
    bool changed = false;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        auto& block = function.blocks[b];
        auto& code = block.instructions;
        if (std::ranges::none_of(code, [](const auto& instruction) {
                return instruction.kind == machine::InstructionKind::Call;
            })) continue;
        // Moves across an earlier call end before the next call. Its
        // position and the set live after it are therefore still valid.
        std::vector<std::pair<std::size_t, LiveSet>> calls;
        walk_liveness(block, live.blocks[b], virtual_id, policy.is_phi,
            [&](std::size_t index, const LiveSet&, const LiveSet& out) {
                if (code[index].kind == machine::InstructionKind::Call)
                    calls.emplace_back(index, out);
            });
        struct Positions {
            std::set<std::size_t> definitions, reads;
        };
        std::unordered_map<std::size_t, Positions> positions;
        const auto index_instruction = [&](std::size_t at, bool insert) {
            const auto& instruction = code[at];
            const auto update = [&](auto& entries) {
                if (insert) entries.insert(at);
                else entries.erase(at);
            };
            for (auto use : instruction.uses)
                if (const auto id = virtual_id(use)) update(positions[*id].reads);
            if (instruction.defs.size() == 1 && policy.is_movable(instruction)) {
                if (const auto id = virtual_id(instruction.defs.front()))
                    update(positions[*id].definitions);
            }
        };
        std::vector<std::size_t> phis;
        for (std::size_t at = 0; at < code.size(); ++at) {
            if (policy.is_phi(code[at])) phis.push_back(at);
            index_instruction(at, true);
        }
        std::vector<bool> moved(code.size());
        for (auto site = calls.rbegin(); site != calls.rend(); ++site) {
            const auto& [call, after] = *site;
            const auto phi = std::lower_bound(phis.begin(), phis.end(), call);
            const auto begin = phi == phis.begin() ? 0 : *std::prev(phi) + 1;
            std::vector<std::size_t> candidates;
            after.each([&](std::size_t value) {
                const auto found = positions.find(value);
                if (found == positions.end()) return;
                const auto& definitions = found->second.definitions;
                const auto end = definitions.lower_bound(call);
                for (auto at = end; at != definitions.begin();) {
                    if (*--at < begin) break;
                    candidates.push_back(*at);
                }
            });
            std::sort(candidates.rbegin(), candidates.rend());
            std::size_t first = call, count = 0;
            for (const auto at : candidates) {
                const auto& instruction = code[at];
                if (!std::ranges::all_of(instruction.uses, [&](auto use) {
                        const auto id = virtual_id(use);
                        return id && after.contains(*id);
                    })) continue;

                // A read after this definition blocks sinking, except when
                // the reader itself is moving past this call.
                const auto& reads = positions.at(instruction.defs.front().id).reads;
                auto read = reads.upper_bound(call);
                while (read != reads.begin() && moved[*std::prev(read)]) --read;
                if (read != reads.begin() && *std::prev(read) > at) continue;
                moved[at] = true;
                first = at;
                ++count;
            }
            if (count == 0) continue;
            // Finish capturing fixed call results before inserting work.
            // This keeps their live ranges short and the sunk work in the
            // same scheduling region as the rest of its consumers.
            auto insertion = call + 1;
            while (insertion < code.size()) {
                const auto& capture = code[insertion];
                if (capture.kind != machine::InstructionKind::Copy || capture.uses.size() != 1 ||
                    capture.uses.front().kind != machine::RegisterKind::Physical ||
                    std::find(code[call].defs.begin(), code[call].defs.end(), capture.uses.front()) ==
                        code[call].defs.end()) break;
                ++insertion;
            }
            std::vector<machine::Instruction> sunk;
            sunk.reserve(count);
            auto write = first;
            for (auto at = first; at < insertion; ++at) {
                index_instruction(at, false);
                if (moved[at]) {
                    // A computation delayed across a call cannot claim
                    // the pre-call statement or its register contents.
                    // Take the state at the insertion point like a reload.
                    code[at].location = {};
                    code[at].debug_state = 0;
                    sunk.push_back(std::move(code[at]));
                    moved[at] = false;
                } else {
                    if (write != at) code[write] = std::move(code[at]);
                    ++write;
                }
            }
            std::move(sunk.begin(), sunk.end(), code.begin() + static_cast<std::ptrdiff_t>(write));
            for (auto at = first; at < insertion; ++at) index_instruction(at, true);
            changed = true;
        }
    }
    return changed;
}

bool carry_loop_operations(machine::Function& function,
                           const CarriedOperationPolicy& policy) {
    const auto count = function.blocks.size();
    if (count < 3 || function.entry.value >= count) return false;
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
    }
    const auto dominance = block_dominance(function);
    const auto loops = natural_loops(function, dominance);
    // Each value's defining block.
    std::vector<std::optional<std::uint32_t>> defined(
        function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < defined.size()) {
                    defined[definition.id] = block.id.value;
                }
            }
        }
    }
    bool changed = false;
    for (const auto& loop : loops) {
        const auto header = loop.header;
        auto& tested = function.blocks[header];
        if (tested.predecessors.size() != 2 || header == function.entry.value ||
            tested.instructions.empty() ||
            tested.instructions.back().kind !=
                machine::InstructionKind::ConditionalBranch ||
            std::any_of(tested.instructions.begin(),
                        tested.instructions.end() - 1,
                        [&](const machine::Instruction& instruction) {
                            return !policy.is_phi(instruction) &&
                                   !policy.emits_nothing(instruction);
                        })) {
            continue;
        }
        // The entry edge and the back edge.
        std::optional<std::uint32_t> preheader;
        std::optional<std::uint32_t> latch;
        for (const auto predecessor : tested.predecessors) {
            if (predecessor.value >= count) continue;
            (loop.members[predecessor.value] ? latch : preheader) =
                predecessor.value;
        }
        if (!preheader || !latch || *latch == header ||
            function.blocks[*preheader].instructions.empty() ||
            function.blocks[*latch].instructions.empty() ||
            !control_transfer(
                function.blocks[*preheader].instructions.back()) ||
            !control_transfer(function.blocks[*latch].instructions.back()) ||
            !policy.slot_empty(function.blocks[*latch])) {
            continue;
        }
        // The body block that only the test reaches, and its first
        // operation.
        std::optional<std::uint32_t> body;
        for (const auto successor : tested.successors) {
            if (successor.value < count && successor.value != *latch &&
                loop.members[successor.value] &&
                function.blocks[successor.value].predecessors.size() == 1) {
                body = successor.value;
            }
        }
        if (!body) continue;
        auto& instructions = function.blocks[*body].instructions;
        const auto first = std::find_if(
            instructions.begin(), instructions.end(),
            [&](const machine::Instruction& instruction) {
                return !policy.emits_nothing(instruction);
            });
        if (first == instructions.end() ||
            !structurally_pure_single_definition(*first) ||
            !policy.is_movable(*first)) {
            continue;
        }
        // Its operands come from outside the loop or from the test's PHIs,
        // whose incoming values each predecessor supplies.
        std::unordered_map<std::uint32_t, std::pair<machine::Register,
                                                    machine::Register>>
            incoming;
        for (const auto& phi : tested.instructions) {
            if (!policy.is_phi(phi) || phi.defs.size() != 1) continue;
            std::optional<machine::Register> from_preheader;
            std::optional<machine::Register> from_latch;
            for (std::size_t index = 0; index + 1 < phi.operands.size();
                 index += 2) {
                const auto* from =
                    std::get_if<machine::BlockOperand>(&phi.operands[index]);
                const auto* value = std::get_if<machine::RegisterOperand>(
                    &phi.operands[index + 1]);
                if (!from || !value) continue;
                if (from->target.value == *preheader) {
                    from_preheader = value->value;
                } else if (from->target.value == *latch) {
                    from_latch = value->value;
                }
            }
            if (from_preheader && from_latch) {
                incoming.emplace(phi.defs.front().id,
                                 std::pair{*from_preheader, *from_latch});
            }
        }
        const bool operands_available = std::all_of(
            first->uses.begin(), first->uses.end(),
            [&](const machine::Register& use) {
                if (use.kind != machine::RegisterKind::Virtual ||
                    use.id >= defined.size()) {
                    return false;
                }
                if (incoming.contains(use.id)) return true;
                return defined[use.id] && !loop.members[*defined[use.id]] &&
                       dominance.dominates(*defined[use.id], *preheader);
            });
        if (!operands_available) continue;

        // Each predecessor computes the operation for the iteration it
        // enters, and the test merges the two results.
        const auto operation = *first;
        instructions.erase(first);
        const auto result = operation.defs.front();
        const auto copy_into = [&](std::uint32_t block, bool from_latch) {
            auto copy = operation;
            const auto passed = [&](machine::Register value) {
                const auto found = value.kind == machine::RegisterKind::Virtual
                    ? incoming.find(value.id) : incoming.end();
                if (found == incoming.end()) return value;
                return from_latch ? found->second.second : found->second.first;
            };
            for (auto& use : copy.uses) use = passed(use);
            for (auto& operand : copy.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                    reg->value = passed(reg->value);
                }
            }
            const auto definition = policy.clone_register(function, result);
            copy.defs = {definition};
            auto& target = function.blocks[block].instructions;
            target.insert(target.end() - 1, std::move(copy));
            return definition;
        };
        const auto from_preheader = copy_into(*preheader, false);
        const auto from_latch = copy_into(*latch, true);
        machine::Instruction merge;
        merge.kind = machine::InstructionKind::Target;
        merge.opcode = policy.phi_opcode;
        merge.location = operation.location;
        merge.inline_site = operation.inline_site;
        merge.operands = {machine::BlockOperand{{*preheader}},
                          machine::RegisterOperand{from_preheader},
                          machine::BlockOperand{{*latch}},
                          machine::RegisterOperand{from_latch}};
        merge.uses = {from_preheader, from_latch};
        merge.defs = {result};
        auto& merged = function.blocks[header].instructions;
        merged.insert(merged.begin(), std::move(merge));
        // A test PHI that only the moved operation read is dead now.
        for (const auto& use : operation.uses) {
            if (use.kind != machine::RegisterKind::Virtual || !incoming.contains(use.id)) continue;
            const bool read = std::ranges::any_of(function.blocks, [&](const machine::Block& block) {
                return std::ranges::any_of(block.instructions, [&](const machine::Instruction& instruction) {
                    return std::ranges::find(instruction.uses, use) != instruction.uses.end() ||
                           std::ranges::find(instruction.live_across_call, use) != instruction.live_across_call.end();
                });
            });
            if (!read) std::erase_if(merged, [&](const machine::Instruction& instruction) {
                return policy.is_phi(instruction) && instruction.defs.size() == 1 && instruction.defs.front() == use;
            });
        }
        changed = true;
    }
    return changed;
}

void rotate_copy_free_latches(machine::Function& function) {
    auto& layout = function.layout;
    if (layout.size() < 3 || !function.labels.empty() ||
        std::ranges::any_of(function.blocks, [](const machine::Block& block) {
            return block.cold || block.sampled_executions().has_value();
        })) return;
    const auto has_edge_copies = [](const machine::Block& block) {
        return std::ranges::any_of(block.edge_programs, [](const auto& program) {
            return program.target.has_value();
        });
    };
    for (const auto& loop : natural_loops(function, block_dominance(function))) {
        if (loop.size < 2) continue;
        const auto member = [&](machine::BlockId id) { return loop.members[id.value]; };
        const auto first = std::ranges::find_if(layout, member);
        if (first == layout.begin() || first == layout.end()) continue;
        const auto end = std::find_if_not(first, layout.end(), member);
        if (static_cast<std::size_t>(end - first) != loop.size) continue;
        const auto header = std::find(first, end, machine::BlockId{loop.header});
        if (header == first || header == end) continue;
        const auto& latch = function.blocks[header[-1].value];
        const auto& tail = function.blocks[end[-1].value];
        // The conditional latch falls through to the header, leaving the
        // loop's last block to branch back into its middle. Rotate the
        // existing chain so that only the latch needs a taken back edge.
        if (latch.instructions.empty() ||
            latch.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            latch.successors.size() != 2 || std::ranges::count_if(latch.successors, member) != 1 ||
            std::ranges::find(latch.successors, *header) == latch.successors.end() ||
            tail.instructions.empty() ||
            tail.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            !std::ranges::all_of(tail.successors, member) ||
            std::ranges::find(tail.successors, *first) == tail.successors.end() ||
            has_edge_copies(latch) || has_edge_copies(tail)) continue;
        std::rotate(first, header, end);
    }
}

bool compact_fallthroughs(machine::Function& function) {
    if (!function.labels.empty() || function.layout.size() < 3 ||
        std::ranges::any_of(function.blocks, &machine::Block::cold)) return false;
    auto order = fewest_jumps(function.layout, [&](machine::BlockId id) {
        const auto& block = function.blocks[id.value];
        using Kind = machine::InstructionKind;
        if (block.instructions.empty() ||
            (block.instructions.back().kind != Kind::Branch &&
             block.instructions.back().kind != Kind::ConditionalBranch))
            return std::vector<machine::BlockId>{};
        return block.successors;
    });
    if (order == function.layout) return false;
    function.layout = std::move(order);
    return true;
}

std::vector<machine::BlockId> fewest_jumps(
    std::span<const machine::BlockId> layout,
    const std::function<std::vector<machine::BlockId>(machine::BlockId)>& successors) {
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    const auto count = static_cast<std::uint32_t>(layout.size());
    std::unordered_map<std::uint32_t, std::uint32_t> positions;
    for (std::uint32_t i = 0; i < count; ++i) positions.emplace(layout[i].value, i);
    std::vector<std::vector<std::uint32_t>> next(count);
    std::vector<std::uint32_t> after(count, none), before(count, none);
    for (std::uint32_t i = 0; i < count; ++i) {
        for (const auto id : successors(layout[i]))
            if (const auto found = positions.find(id.value);
                found != positions.end() && found->second != 0 && found->second != i) next[i].push_back(found->second);
        if (std::ranges::find(next[i], i + 1) != next[i].end()) {
            after[i] = i + 1;
            before[i + 1] = i;
        }
    }
    // An augmenting path moves the old owner of each follower to
    // another one. Log only the links changed along that path.
    struct Link {
        std::uint32_t source, target, old_after, old_before;
    };
    std::vector<Link> changes;
    std::vector<std::uint32_t> seen(count, none);
    for (std::uint32_t source = 0; source < count; ++source) {
        if (after[source] != none || next[source].empty()) continue;
        changes.clear();
        unsigned budget = 256;
        const auto grow = [&](auto&& self, std::uint32_t block) -> bool {
            for (const auto target : next[block]) {
                if (!budget) break;
                --budget;
                if (seen[target] == source) continue;
                seen[target] = source;
                if (before[target] != none && !self(self, before[target])) continue;
                changes.push_back({block, target, after[block], before[target]});
                after[block] = target;
                before[target] = block;
                return true;
            }
            return false;
        };
        if (!grow(grow, source)) continue;
        // Every new cycle contains a changed link. Keep the old matching
        // if proving that all chains end would exceed the walk budget.
        unsigned steps = 4096;
        for (const auto& link : changes) {
            auto at = link.target;
            while (at != none && at != link.source && steps) {
                --steps;
                at = after[at];
            }
            if (at == none) continue;
            for (const auto& change : changes) {
                after[change.source] = change.old_after;
                before[change.target] = change.old_before;
            }
            break;
        }
    }
    std::vector<machine::BlockId> result;
    result.reserve(count);
    for (std::uint32_t head = 0; head < count; ++head)
        if (before[head] == none)
            for (auto at = head; at != none; at = after[at]) result.push_back(layout[at]);
    return result;
}

unsigned dispatch_budget(
    const machine::Function& function, const Subtarget& subtarget, const CompilerOptions& options) {
    if (function.labels.empty() || options.optimize_for != OptimizationGoal::Speed ||
        !options.thread_jumps || !subtarget.per_site_indirect_prediction()) return 0;
    const auto limit = options.thread_jumps_limit;
    return std::min(limit, subtarget.indirect_miss_cost().value_or(limit));
}

// Whether a copy of a dispatch can hold `op`.
static bool repeatable(const machine::Instruction& op) {
    return op.kind == machine::InstructionKind::Target && !op.patch && !op.has_side_effects && !op.may_trap &&
           !op.frame_effect && op.frame_unwind.empty() && !op.local_program && !op.call_probe && !op.delay_slot;
}

// Loops with several entries count too.
static std::vector<bool> blocks_on_cycles(const machine::Function& function) {
    const auto component = strongly_connected_components(function.blocks.size(),
        [&](std::uint32_t block) -> const auto& { return function.blocks[block].successors; });
    std::vector<unsigned> members(component.size());
    for (const auto id : component) ++members[id];
    std::vector<bool> cyclic(component.size());
    for (const auto& block : function.blocks)
        cyclic[block.id.value] = members[component[block.id.value]] > 1 ||
            std::ranges::find(block.successors, block.id) != block.successors.end();
    return cyclic;
}

DispatchPaths::DispatchPaths(const machine::Function& function, unsigned budget,
                             const MachineInstructionPredicate& is_phi) : function_(function) {
    if (!budget) return;
    using Kind = machine::InstructionKind;
    const auto count = function.blocks.size();
    for (std::size_t id = 0; id < count; ++id) if (function.blocks[id].id.value != id) return;
    repeated_.resize(count);
    for (const auto& tail : function.blocks) {
        std::size_t operations = 0;
        for (const auto* part = &tail; tail.predecessors.size() > 1;) {
            const auto& code = part->instructions;
            if (code.empty() || !std::all_of(code.begin(), code.end() - 1, repeatable)) break;
            operations += static_cast<std::size_t>(std::ranges::count_if(code, [&](const auto& op) {
                return !is_phi || !is_phi(op);
            }));
            if (operations > 2ULL * budget) break;
            if (code.back().kind == Kind::IndirectBranch) {
                repeated_[tail.id.value] = part->successors.size() > 1;
                break;
            }
            if (code.back().kind != Kind::Branch || part->successors.size() != 1) break;
            part = &function.blocks[part->successors.front().value];
        }
    }
    if (std::ranges::find(repeated_, true) == repeated_.end()) return;
    cyclic_ = blocks_on_cycles(function);
    odds_ = estimated_edge_probabilities(function);
}

bool DispatchPaths::copied(machine::BlockId from, machine::BlockId to) const {
    return !cyclic_.empty() && repeated_[to.value] && cyclic_[from.value] &&
           edge_probability(odds_, from.value, to.value) >= branch_certain / 2;
}

bool DispatchPaths::ends(machine::BlockId from) const {
    return !cyclic_.empty() && std::ranges::any_of(function_.blocks[from.value].successors, [&](auto to) { return copied(from, to); });
}

// Work back from tables so that a guard with no probability estimate
// follows the shorter route. In particular the default may itself loop
// back to the range test. Never follow the less likely side of a test.
static std::vector<std::optional<machine::BlockId>> switch_paths(
    const machine::Function& function, const EdgeCounts& odds) {
    using Kind = machine::InstructionKind;
    std::vector<std::optional<machine::BlockId>> next(function.blocks.size());
    std::vector<machine::BlockId> work;
    for (const auto& block : function.blocks) {
        if (block.instructions.empty()) continue;
        const auto& end = block.instructions.back();
        if (end.kind == Kind::IndirectBranch && end.exhaustive_targets && block.successors.size() > 1) {
            next[block.id.value] = block.id;
            work.push_back(block.id);
        }
    }
    for (std::size_t i = 0; i < work.size(); ++i) {
        const auto id = work[i];
        for (const auto pred : function.blocks[id.value].predecessors) {
            const auto& block = function.blocks[pred.value];
            if (next[pred.value] || block.instructions.empty()) continue;
            const auto kind = block.instructions.back().kind;
            if (kind != Kind::Branch && kind != Kind::ConditionalBranch) continue;
            if (edge_probability(odds, pred.value, id.value) < branch_certain / 2) continue;
            next[pred.value] = id;
            work.push_back(pred);
        }
    }
    return next;
}

std::vector<DispatchCopy> dispatch_copies(
    const machine::Function& function, const Subtarget& subtarget,
    const CompilerOptions& options, const DispatchPolicy& policy) {
    using Kind = machine::InstructionKind;
    std::vector<DispatchCopy> copies;
    const auto allowance = dispatch_budget(function, subtarget, options);
    const auto table_limit = policy.invert && !function.jump_tables.empty() &&
        options.optimize_for == OptimizationGoal::Speed && options.thread_jumps &&
        subtarget.per_site_indirect_prediction() && subtarget.switch_dispatch_growth()
        ? std::min({subtarget.switch_dispatch_cost(), 2 * options.thread_jumps_limit,
                    subtarget.indirect_miss_cost().value_or(subtarget.switch_dispatch_cost())}) : 0;
    if (!allowance && !table_limit) return copies;

    // Layout analyses index the block vector by id. Some targets
    // only renumber sparse blocks when reordering is enabled.
    for (std::size_t i = 0; i < function.blocks.size(); ++i)
        if (function.blocks[i].id.value != i) return {};
    std::optional<EdgeCounts> odds;
    std::vector<std::optional<machine::BlockId>> next;
    if (table_limit) {
        odds = estimated_edge_probabilities(function);
        next = switch_paths(function, *odds);
    }

    // Charge the final jump too, even when it replaces a direct jump.
    unsigned remaining = 1024;
    unsigned table_remaining = subtarget.switch_dispatch_growth();
    std::vector<machine::BlockId> path;
    const auto candidate = [&](const machine::Block& tail, bool table, unsigned& words) {
        const auto limit = table ? table_limit : allowance;
        const auto* part = &tail;
        std::uint64_t cost = 0;
        path.clear();
        for (unsigned depth = 0; depth <= options.thread_jumps_limit; ++depth) {
            const auto& code = part->instructions;
            if (part->cold || part->id == function.entry || function.frame.begins_at(part->id) ||
                function.frame.ends_at(part->id) || !part->probes.empty() || !part->edge_programs.empty() ||
                code.empty()) return false;
            path.push_back(part->id);
            const auto& end = code.back();
            if (end.patch || end.delay_slot || end.frame_effect || !end.frame_unwind.empty() ||
                end.local_program || end.call_probe) return false;
            const bool ends = end.kind == Kind::IndirectBranch;
            // A fallthrough may have only the target's logical marker.
            if (ends && code.size() <= policy.trailing) return false;
            const bool jumps = ends || !policy.trailing ||
                (code.size() > policy.trailing && code[code.size() - 1 - policy.trailing].opcode == policy.direct);
            const auto jump = code.size() - (jumps ? 1 + policy.trailing : policy.trailing);
            for (const auto& op : std::span(code).first(jump)) {
                if (!repeatable(op)) return false;
                const auto price = policy.prefix_cost(op);
                if (!price) return false;
                if (*price) ++words;
                cost += *price;
            }
            if (end.kind == Kind::ConditionalBranch) {
                if (!table || part->successors.size() != 2 || part->successors[0] == part->successors[1]) return false;
                // With an explicit B the preceding test was charged above.
                if (end.opcode != policy.direct) {
                    const auto price = policy.prefix_cost(end);
                    if (!price) return false;
                    ++words;
                    cost += *price;
                }
            } else if (!ends && (part->successors.size() != 1 || end.kind != Kind::Branch ||
                                 (!policy.trailing && end.opcode.value != 0 && end.opcode != policy.direct))) {
                return false;
            }
            if (cost > 2ULL * limit) return false;
            if (ends) return part->successors.size() > 1 && end.exhaustive_targets == table &&
                             code[jump].opcode == policy.indirect;
            const auto to = table ? *next[part->id.value] : part->successors.front();
            part = &function.blocks[to.value];
        }
        return false;
    };

    std::vector<bool> cyclic;
    for (const auto& tail : function.blocks) {
        if (tail.predecessors.size() < 2) continue;
        const bool table = !next.empty() && next[tail.id.value].has_value();
        auto& left = table ? table_remaining : remaining;
        unsigned words = 1;
        if (!left || (!table && !allowance) || !candidate(tail, table, words) || words > left) continue;
        if (!odds) odds = estimated_edge_probabilities(function);
        if (cyclic.empty()) cyclic = blocks_on_cycles(function);
        for (const auto pred : tail.predecessors) {
            const auto& from = function.blocks[pred.value];
            // Code that runs once takes a copy only in place of its own jump.
            if (from.cold || (!cyclic[pred.value] && words > 1) || from.instructions.size() <= policy.trailing ||
                edge_probability(*odds, pred.value, tail.id.value) < branch_certain / 2) continue;
            const auto& jump = from.instructions[from.instructions.size() - 1 - policy.trailing];
            if (jump.opcode != policy.direct || jump.patch || jump.delay_slot || jump.frame_effect ||
                !jump.frame_unwind.empty() || !from.edge_programs.empty()) continue;
            const auto* id = std::get_if<machine::BlockOperand>(&jump.operands.front());
            if (!id || id->target != tail.id) continue;
            if (words > left) break;
            left -= words;
            copies.push_back({pred, path});
        }
    }
    return copies;
}

// Keep the other edge of a test pointing to its original destination.
static void fall_into_copy(machine::Block& block, machine::BlockId old, machine::BlockId next,
                           const DispatchPolicy& policy) {
    using Kind = machine::InstructionKind;
    auto& code = block.instructions;
    if (code.back().kind == Kind::ConditionalBranch) {
        if (code.back().opcode == policy.direct) {
            // select_condition ended the block with a conditional and B.
            code.pop_back();
            code.back().kind = Kind::ConditionalBranch;
            code.back().operands.emplace_back(machine::BlockOperand{block.successors.front()});
            std::swap(block.successors[0], block.successors[1]);
        }
        if (block.successors.front() == old) {
            policy.invert(code.back());
            std::swap(block.successors[0], block.successors[1]);
            auto& operands = code.back().operands;
            std::iter_swap(operands.end() - 2, operands.end() - 1);
        }
        code.back().operands.back() = machine::BlockOperand{next};
    } else {
        code.back().opcode = {};
        code.back().operands.front() = machine::BlockOperand{next};
    }
    block.redirect_successor(old, next);
}

void duplicate_dispatch_paths(machine::Function& function, const Subtarget& subtarget,
                              const CompilerOptions& options, const DispatchPolicy& policy) {
    const auto sites = dispatch_copies(function, subtarget, options, policy);
    if (sites.empty()) return;
    // A source may itself be part of another path. Copy the original
    // instructions and edge order before changing any of the sources.
    std::vector<std::pair<machine::BlockId, machine::BlockId>> links;
    for (const auto& site : sites) {
        const auto& from = function.blocks[site.source.value];
        auto& tail = function.blocks[site.path.front().value];
        if (tail.predecessors.size() <= 1 ||
            (from.successors.size() == 2 && from.successors[0] == from.successors[1])) continue;
        links.emplace_back(from.id, machine::BlockId{static_cast<std::uint32_t>(function.blocks.size())});
        std::erase(tail.predecessors, from.id);
        auto at = std::ranges::find(function.layout, from.id);
        for (std::size_t i = 0; i < site.path.size(); ++i) {
            auto& original = function.blocks[site.path[i].value];
            original.count.reset();
            machine::Block copy;
            copy.id = {static_cast<std::uint32_t>(function.blocks.size())};
            copy.location = original.location;
            copy.instructions = original.instructions;
            copy.successors = original.successors;
            copy.reachable = true;
            copy.origins = original.origins;
            copy.prediction = original.prediction;
            copy.debug_phi_homes = original.debug_phi_homes;
            copy.debug_phi_copies = original.debug_phi_copies;
            if (i + 1 < site.path.size())
                fall_into_copy(copy, site.path[i + 1], {copy.id.value + 1}, policy);
            at = function.layout.insert(at + 1, copy.id);
            function.blocks.push_back(std::move(copy));
        }
    }
    for (const auto& [from, next] : links) {
        auto& block = function.blocks[from.value];
        const auto old = std::get<machine::BlockOperand>(block.instructions.back().operands.front()).target;
        fall_into_copy(block, old, next, policy);
    }
    for (auto& block : function.blocks) block.predecessors.clear();
    for (const auto& block : function.blocks)
        for (auto to : block.successors) function.blocks[to.value].predecessors.push_back(block.id);
}

bool schedule_block_layout(
    machine::Function& function, OptimizationGoal goal, const LayoutPolicy& policy) {
    const auto count = function.blocks.size();
    const auto entry = function.entry.value;
    if (function.layout.size() < 2 || entry >= count) return false;
    const auto addressable = [&](std::uint32_t block) {
        return policy.keeps_place && policy.keeps_place({block});
    };
    std::vector<bool> placeable(count);
    std::vector<std::size_t> position(count, count);
    for (std::size_t index = 0; index < function.layout.size(); ++index) {
        const auto block = function.layout[index].value;
        if (block >= count) return false;
        placeable[block] = true;
        position[block] = index;
    }
    // Distinct successors in branch order. A block can fall through only
    // to the target of its branch or conditional branch.
    std::vector<std::vector<std::uint32_t>> successors(count);
    std::vector<bool> falls_through(count);
    for (const auto& block : function.blocks) {
        const auto id = block.id.value;
        if (id >= count) return false;
        for (const auto successor : block.successors) {
            auto& list = successors[id];
            if (successor.value < count &&
                std::find(list.begin(), list.end(), successor.value) ==
                    list.end()) {
                list.push_back(successor.value);
            }
        }
        const auto* last = block.instructions.empty()
            ? nullptr : &block.instructions.back();
        falls_through[id] =
            successors[id].size() <= 2 &&
            (!last || last->kind != machine::InstructionKind::IndirectBranch);
    }

    const auto dominance = block_dominance(function);
    const auto back_edge = [&](std::uint32_t source, std::uint32_t target) {
        return dominance.dominates(target, source);
    };
    const auto loops = natural_loops(function, dominance);
    const auto probability = estimated_edge_probabilities(function);
    const auto odds = [&](std::uint32_t from, std::uint32_t to) {
        return edge_probability(probability, from, to);
    };
    auto frequency = static_block_frequencies(
        count, entry,
        [&](auto block) -> const auto& { return function.blocks[block].successors; },
        [&](auto block) -> const auto& { return function.blocks[block].predecessors; },
        dominance, loops, odds);
    // The operations that run only after control entered each block.
    std::vector<std::uint64_t> inside;
    if (policy.late_conditional_back_edges) {
        if (auto samples = profile_frequencies(function, branch_certain)) {
            frequency = std::move(*samples);
            if (policy.skipped.line > 1 && goal == OptimizationGoal::Speed) {
                inside.resize(count);
                std::vector<std::uint32_t> order{entry};
                for (std::size_t at = 0; at < order.size(); ++at) {
                    const auto block = order[at];
                    inside[block] = policy.skipped.operations(function.blocks[block]);
                    const auto& children = dominance.children(block);
                    order.insert(order.end(), children.begin(), children.end());
                }
                for (auto at = order.size(); --at != 0;)
                    inside[*dominance.immediate_dominator(order[at])] += inside[order[at]];
            }
        }
    }
    // Code that most calls skip fills the rest of a cache line at either
    // end of it. One call in six is taken to find a line gone, so that an
    // operation that is only fetched costs a call as much as one it issues.
    // Returns the cycles that calls save when such code moves behind the
    // rest, less those of its jump back.
    const auto apart = [&](std::uint32_t block) -> std::uint64_t {
        const auto visits = frequency[block];
        if (inside.empty() || visits >= frequency[entry] / 2) return 0;
        const auto saved = std::min<std::uint64_t>(inside[block], policy.skipped.line - 1) * (frequency[entry] - visits);
        return saved - std::min(saved, 2 * visits);
    };

    // Bottom-up chain formation (Pettis and Hansen): visit fallthrough
    // candidates by decreasing weight and join a source that ends its chain
    // to a target that starts another. Among edges of equal weight, one that
    // would otherwise need an unconditional jump comes first, and back edges
    // come last so a loop's chain starts at its header. A late conditional
    // back edge comes after every forward edge: as a fallthrough it would
    // put its header in the middle of the loop's chain, so the loop's other
    // blocks would jump back to its top instead of the latch branching once.
    struct Edge {
        std::uint32_t source{};
        std::uint32_t target{};
        std::uint64_t weight{};
        bool conditional{};
        bool back{};
        bool defer_join{};
        std::size_t order{};
    };
    // Only compete for a forward fallthrough that the other predecessor
    // could actually use, within the same hot or cold part.
    const auto join_rival = [&](std::uint32_t source, std::uint32_t target)
        -> std::optional<std::uint32_t> {
        const auto& preds = function.blocks[target].predecessors;
        if (preds.size() != 2 || addressable(source) || addressable(target) ||
            back_edge(source, target)) return std::nullopt;
        const auto other = preds.front().value == source ? preds.back().value : preds.front().value;
        if (other >= count || other == source || !placeable[other] || !falls_through[other] ||
            successors[other].size() != 1 || addressable(other) || back_edge(other, target) ||
            function.blocks[other].cold != function.blocks[target].cold ||
            function.blocks[source].cold != function.blocks[target].cold) return std::nullopt;
        return other;
    };
    std::vector<Edge> edges;
    std::vector<std::optional<machine::BlockId>> preferred(count);
    for (std::uint32_t source = 0; source < count; ++source) {
        if (!placeable[source] || !falls_through[source]) continue;
        if (policy.preferred_fallthrough && successors[source].size() == 2) {
            preferred[source] = policy.preferred_fallthrough(function.blocks[source], probability);
            if (preferred[source]) {
                const auto target = preferred[source]->value;
                if (target == source || target == entry || !placeable[target] ||
                    ((addressable(source) || addressable(target)) && position[source] + 1 != position[target])) {
                    preferred[source].reset();
                } else {
                    const auto other = successors[source][successors[source].front() == target];
                    if (apart(target) > apply_branch_probability(frequency[source], odds(source, other)))
                        preferred[source].reset();
                }
            }
        }
        const bool ends = policy.dispatches && policy.dispatches->ends({source});
        for (std::size_t index = 0; index < successors[source].size();
             ++index) {
            const auto target = successors[source][index];
            if (target == source || target == entry || !placeable[target] ||
                (ends && !policy.dispatches->copied({source}, {target}))) continue;
            const auto direct = apply_branch_probability(frequency[source], odds(source, target));
            auto weight = direct;
            const bool sampled = function.blocks[source].sampled_executions().value_or(0) != 0;
            if (preferred[source] == machine::BlockId{target} && sampled) {
                // This fallthrough buys a slot on the taken edge or a
                // gap before the branch.
                weight = frequency[source];
            } else if (policy.late_conditional_back_edges && sampled && successors[source].size() == 2) {
                const auto arm = successors[source][1 - index];
                // A direct edge to a join can use the conditional transfer
                // when the other arm falls through to the join. Let that
                // arm eliminate its unconditional jump first.
                if (placeable[arm] && !addressable(arm) && arm != source &&
                    successors[arm].size() == 1 && successors[arm].front() == target &&
                    falls_through[arm] && !back_edge(arm, target) && !apart(arm)) {
                    weight = std::min({weight, frequency[arm],
                                       apply_branch_probability(frequency[source], odds(source, arm))});
                }
            }
            bool defer_join = false;
            // Slot filling and short-branch encodings can change the
            // byte cost even when the number of fallthroughs is tied.
            if (goal == OptimizationGoal::Speed && weight && !preferred[source] &&
                (successors[source].size() == 1 || policy.price_guarded_arms)) {
                if (const auto rival = join_rival(source, target)) {
                    const auto other = *rival;
                    if (successors[source].size() == 2) {
                        // Taking the direct edge can displace two
                        // fallthroughs: into the arm and out of its tail.
                        const auto arm = successors[source][1 - index];
                        // Both placements must be available together. An
                        // arm with another exit can lose its own hot chain.
                        if (arm == other && function.blocks[arm].predecessors.size() == 1) {
                            const auto enters = apply_branch_probability(frequency[source], odds(source, arm));
                            if (enters && weight - std::min(weight, enters) < frequency[other]) {
                                GuardedArmFallthroughs gain{enters, frequency[other]};
                                if (policy.price_fallthroughs) {
                                    policy.price_fallthroughs(function.blocks[source], function.blocks[arm],
                                                              function.blocks[target], gain);
                                    // The sampled discount above assumes a real arm-tail jump.
                                    // Compare a revised price with the full bypass flow.
                                    if (gain.entry != enters || gain.exit != frequency[other])
                                        weight = direct;
                                }
                                if (gain.entry > weight || gain.exit > weight - gain.entry)
                                    weight = std::min({weight, enters, frequency[other]});
                            }
                        }
                    } else {
                        // On a tie, let a reconverged arm fall through to
                        // the continuation instead of the single bypass.
                        const auto& preds = function.blocks[source].predecessors;
                        const auto& merged = function.blocks[other].predecessors;
                        defer_join = preds.size() == 1 && preds.front().value < count && merged.size() > 1 &&
                            successors[preds.front().value].size() == 2 &&
                            dominance.dominates(preds.front().value, other) &&
                            frequency[other] == weight &&
                            std::ranges::none_of(merged, [&](auto pred) { return back_edge(pred.value, other); });
                    }
                }
            }
            edges.push_back({source, target, weight, successors[source].size() > 1,
                             back_edge(source, target), defer_join, position[source] * 4U + index});
        }
    }
    std::stable_sort(edges.begin(), edges.end(),
                     [&](const Edge& left, const Edge& right) {
                         const bool left_late = policy.late_conditional_back_edges &&
                             left.back && left.conditional;
                         const bool right_late = policy.late_conditional_back_edges &&
                             right.back && right.conditional;
                         if (left_late != right_late) return !left_late;
                         if (left.weight != right.weight) {
                             return left.weight > right.weight;
                         }
                         if (left.conditional != right.conditional) {
                             return !left.conditional;
                         }
                         if (left.back != right.back) return !left.back;
                         if (left.defer_join != right.defer_join) return !left.defer_join;
                         return left.order < right.order;
                     });
    std::vector<std::uint32_t> chain_of(count);
    std::vector<std::vector<std::uint32_t>> chains(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        chain_of[block] = block;
        if (placeable[block]) chains[block] = {block};
    }
    // A block that must keep its place falls through only to the block after
    // it and is reached only from the block before it.
    const auto original_neighbors = [&](const Edge& edge) {
        return position[edge.source] + 1 == position[edge.target];
    };
    const auto join_chains = [&] {
        for (const auto& edge : edges) {
            if (preferred[edge.source] && preferred[edge.source]->value != edge.target) continue;
            const auto first = chain_of[edge.source];
            const auto second = chain_of[edge.target];
            if (first == second || chains[first].back() != edge.source ||
                chains[second].front() != edge.target ||
                ((addressable(edge.source) || addressable(edge.target)) &&
                 !original_neighbors(edge))) {
                continue;
            }
            for (const auto block : chains[second]) chain_of[block] = first;
            chains[first].insert(chains[first].end(), chains[second].begin(),
                                 chains[second].end());
            chains[second].clear();
        }
    };
    join_chains();

    // A loop whose header tests and exits, and whose blocks form one run of
    // a chain with the header falling through to the loop, rotates that run
    // so the header comes last when the run's last block reaches its first
    // by a jump. After rotation, the wrap edge falls through, the header
    // branches back into the loop, and its exit can fall through.
    std::vector<std::size_t> nest(loops.size());
    for (std::size_t index = 0; index < nest.size(); ++index) nest[index] = index;
    std::stable_sort(nest.begin(), nest.end(),
                     [&](std::size_t left, std::size_t right) {
                         return loops[left].size < loops[right].size;
                     });
    for (const auto index : nest) {
        const auto& loop = loops[index];
        const auto header = loop.header;
        const auto& exits = successors[header];
        if (!placeable[header] || exits.size() != 2 ||
            loop.members[exits[0]] == loop.members[exits[1]]) {
            continue;
        }
        const auto body = loop.members[exits[0]] ? exits[0] : exits[1];
        auto& chain = chains[chain_of[header]];
        const auto at = static_cast<std::size_t>(
            std::find(chain.begin(), chain.end(), header) - chain.begin());
        auto first = at;
        while (first > 0 && loop.members[chain[first - 1]]) --first;
        auto last = at;
        while (last + 1 < chain.size() && loop.members[chain[last + 1]]) ++last;
        const auto begin = chain.begin() + static_cast<std::ptrdiff_t>(first);
        const auto end = chain.begin() + static_cast<std::ptrdiff_t>(last + 1);
        const auto& wrap = successors[chain[last]];
        const auto wrap_odds = odds(chain[last], chain[first]);
        // Keep the MIPS header next to an unconditional latch when the
        // wrap comes from a second exit test. The late layout can copy
        // the header's test to that latch and use its taken-edge slot.
        const bool keep_latch = policy.late_conditional_back_edges && wrap.size() > 1 &&
            wrap_odds > branch_certain / 2 &&
            std::ranges::any_of(wrap, [&](auto target) { return !loop.members[target]; });
        bool keep_header_fallthrough = false;
        if (policy.late_conditional_back_edges) {
            const auto tests = function.blocks[header].sampled_executions();
            const auto wraps = function.blocks[chain[last]].sampled_executions();
            if (tests && wraps) {
                const auto enters = apply_branch_probability(*tests, odds(header, body));
                const auto exit_hits = *tests - enters;
                const auto continues = apply_branch_probability(*wraps, wrap_odds);
                // Rotation trades the header's fallthrough into the loop
                // for the wrap and exit fallthroughs. A second test can
                // send most iterations directly out before the wrap.
                keep_header_fallthrough = enters > exit_hits && enters - exit_hits > continues;
            }
        }
        // Give a hot unconditional wrap priority over a slot offer.
        // Rotation removes a jump and its slot on each trip around the
        // loop, at the cost of redirecting the former fallthrough entry.
        const bool hot_unconditional_wrap = policy.late_conditional_back_edges &&
            at == first && wrap.size() == 1 && odds(header, body) > branch_certain / 2 &&
            (first == 0 || frequency[chain[last]] > frequency[chain[first - 1]]);
        if (at == last || keep_latch || chain[at + 1] != body ||
            (!hot_unconditional_wrap &&
             (keep_header_fallthrough || preferred[header] == machine::BlockId{body})) ||
            (preferred[chain[last]] && preferred[chain[last]]->value != chain[first]) ||
            std::find(wrap.begin(), wrap.end(), chain[first]) == wrap.end() ||
            (wrap.size() > 1 &&
             (wrap_odds == branch_certain / 2 ||
              (!policy.late_conditional_back_edges && wrap_odds > branch_certain / 2))) ||
            std::find(begin, end, entry) != end ||
            std::any_of(begin, end, addressable)) {
            continue;
        }
        if (hot_unconditional_wrap && preferred[header] == machine::BlockId{body})
            preferred[header].reset();
        std::rotate(begin, chain.begin() + static_cast<std::ptrdiff_t>(at + 1),
                    end);
    }
    // A rotated test can now fall through to its exit.
    join_chains();

    // The entry chain first, then the others by their earliest original
    // block, with chains that only lead to traps last.
    std::vector<std::uint32_t> placed;
    for (std::uint32_t chain = 0; chain < count; ++chain) {
        if (!chains[chain].empty()) placed.push_back(chain);
    }
    const auto earliest = [&](std::uint32_t chain) {
        std::size_t result = count;
        for (const auto block : chains[chain]) {
            result = std::min(result, position[block]);
        }
        return result;
    };
    const auto trapping = [&](std::uint32_t chain) {
        return std::all_of(chains[chain].begin(), chains[chain].end(),
                           [&](std::uint32_t block) {
                               return frequency[block] <= 1;
                           });
    };
    std::stable_sort(placed.begin(), placed.end(),
                     [&](std::uint32_t left, std::uint32_t right) {
                         const bool left_entry = left == chain_of[entry];
                         const bool right_entry = right == chain_of[entry];
                         if (left_entry != right_entry) return left_entry;
                         const bool left_cold = trapping(left);
                         const bool right_cold = trapping(right);
                         if (left_cold != right_cold) return right_cold;
                         return earliest(left) < earliest(right);
                     });
    // Keep the fallthroughs and loop rotations within each trace. Order
    // traces by their measured transfers so paths used together stay near.
    // With no sampled transfer to an unplaced trace, take the hottest one.
    // Traces that few calls enter come after all others.
    EdgeCounts flow;
    if (placed.size() > 2 && function.blocks[entry].sampled_executions().value_or(0) &&
        std::ranges::none_of(function.layout, [&](auto id) { return addressable(id.value); })) {
        const auto counts = sampled_flow(function, &flow);
        if (!counts.empty()) {
            std::vector<std::uint64_t> peak(count);
            for (const auto chain : placed) {
                for (const auto block : chains[chain]) {
                    peak[chain] = std::max(peak[chain], counts[block]);
                }
            }
            std::vector<std::uint64_t> transfers(count);
            for (std::size_t i = 1; i < placed.size(); ++i) {
                std::fill(transfers.begin(), transfers.end(), 0);
                for (const auto block : chains[placed[i - 1]]) {
                    for (const auto& [target, hits] : flow[block]) {
                        auto& best = transfers[chain_of[target]];
                        best = std::max(best, hits);
                    }
                }
                const auto first = placed.begin() + static_cast<std::ptrdiff_t>(i);
                const auto next = std::max_element(first, placed.end(), [&](auto a, auto b) {
                    const auto rank = [&](auto trace) {
                        const bool often = inside.empty() || peak[trace] >= counts[entry] / 2;
                        return std::tuple{often, transfers[trace], peak[trace]};
                    };
                    return rank(a) < rank(b);
                });
                std::rotate(first, next, next + 1);
            }
        }
    }
    std::vector<machine::BlockId> layout;
    layout.reserve(function.layout.size());
    for (const auto chain : placed) {
        for (const auto block : chains[chain]) layout.push_back({block});
    }
    if (layout.size() != function.layout.size() || layout == function.layout) {
        return false;
    }
    function.layout = std::move(layout);
    return true;
}

bool propagate_virtual_register_copies(
    machine::Function& function, const MachineInstructionPredicate& is_copy) {
    ReplacementMap replacements;
    std::unordered_set<std::uint32_t> removed;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (!is_copy(instruction) ||
                instruction.kind != machine::InstructionKind::Target ||
                instruction.defs.size() != 1 || instruction.uses.size() != 1 ||
                instruction.patch || instruction.has_side_effects ||
                instruction.may_load || instruction.may_store) {
                continue;
            }
            const auto target = instruction.defs.front();
            const auto source =
                resolve_replacement(instruction.uses.front(), replacements);
            if (target.kind != machine::RegisterKind::Virtual ||
                source.kind != machine::RegisterKind::Virtual ||
                target.mode != source.mode ||
                target.id >= function.virtual_register_classes.size() ||
                source.id >= function.virtual_register_classes.size() ||
                function.virtual_register_classes[target.id] !=
                    function.virtual_register_classes[source.id]) {
                continue;
            }
            replacements[target.id] = source;
            removed.insert(target.id);
        }
    }
    if (removed.empty())
        return false;
    apply_replacements(function, replacements);
    return erase_replaced_definitions(function, removed, is_copy);
}

// A PHI tested in one mode and indexed in another can acquire two
// identical views. If the first lives to an exit, their interference
// forces a copy on every pass. Share the dominating view instead.
bool share_phi_views(machine::Function& function,
                     const MachineInstructionPredicate& is_phi,
                     const MachineInstructionPredicate& is_view) {
    ReplacementMap replacements;
    std::unordered_set<std::uint32_t> removed;
    const auto view = [&](const machine::Instruction& op) {
        return structurally_pure_single_definition(op) && op.uses.size() == 1 &&
            op.uses.front().kind == machine::RegisterKind::Virtual && is_view(op);
    };
    for (const auto& block : function.blocks) {
        if (block.predecessors.size() < 2 || block.instructions.empty()) continue;
        const auto& test = block.instructions.back();
        if (test.kind != machine::InstructionKind::ConditionalBranch) continue;
        for (const auto& op : block.instructions) {
            if (!view(op) || std::ranges::find(test.uses, op.defs.front()) == test.uses.end() ||
                !std::ranges::any_of(block.instructions, [&](const auto& phi) {
                    return is_phi(phi) && phi.defs == op.uses;
                })) continue;
            for (const auto id : block.successors) {
                const auto& next = function.blocks[id.value];
                if (id == function.entry || next.predecessors.size() != 1) continue;
                for (const auto& other : next.instructions) {
                    if (!view(other) || !same_selected_expression(op, other)) continue;
                    const auto result = other.defs.front().id;
                    if (function.virtual_register_classes[result] !=
                        function.virtual_register_classes[op.defs.front().id]) continue;
                    replacements[result] = op.defs.front();
                    removed.insert(result);
                }
            }
        }
    }
    if (removed.empty()) return false;
    apply_replacements(function, replacements);
    return erase_replaced_definitions(function, removed, view);
}

bool eliminate_redundant_expressions(
    machine::Function& function,
    const MachineInstructionPredicate& is_eligible) {
    const auto eligible = [&](const machine::Instruction& instruction) {
        return structurally_pure_single_definition(instruction) &&
               is_eligible(instruction);
    };
    return eliminate_redundancy(function, eligible, false);
}

bool reuse_held_constants(machine::Function& function, const HeldConstantPolicy& policy) {
    struct Constant {
        machine::Register value;
        std::vector<std::size_t> units;
        std::size_t group{};
    };
    const auto occupied = [&](machine::Register reg) {
        std::vector<std::size_t> units;
        policy.units(reg, [&](std::size_t unit) { units.push_back(unit); });
        std::ranges::sort(units);
        return units;
    };
    // A transfer can put the integer image of a floating constant
    // in a general register. Its readers still require that bank.
    const auto equal = [&](const machine::Instruction* left, const machine::Instruction* right) {
        const auto& classes = function.virtual_register_classes;
        return same_selected_expression(*left, *right) &&
               classes[left->defs.front().id] == classes[right->defs.front().id];
    };
    std::unordered_map<const machine::Instruction*, std::size_t, SelectedExpressionHash,
                       decltype(equal)> groups(0, SelectedExpressionHash{}, equal);
    const auto unchanging = [&](const machine::Instruction& code) {
        return (policy.is_unchanging && policy.is_unchanging(code)) ||
               (structurally_pure_single_definition(code) && code.uses.empty() && policy.is_constant(code));
    };
    std::vector<Constant> found;
    std::vector<std::size_t> sizes;
    for (const auto& block : function.blocks) {
        for (const auto& code : block.instructions) {
            if (!unchanging(code)) continue;
            auto units = occupied(code.defs.front());
            if (units.empty()) continue;
            const auto group = groups.try_emplace(&code, groups.size()).first->second;
            if (group == sizes.size()) sizes.push_back(0);
            ++sizes[group];
            found.push_back({code.defs.front(), std::move(units), group});
        }
    }
    std::erase_if(found, [&](const Constant& constant) { return sizes[constant.group] < 2; });
    if (found.empty()) return false;
    const auto& constants = found;
    const auto count = constants.size();
    std::unordered_map<std::uint32_t, std::size_t> owner;
    std::unordered_map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<DenseSet> members(sizes.size(), DenseSet(count));
    DenseSet all(count);
    for (std::size_t i = 0; i < count; ++i) {
        owner.emplace(constants[i].value.id, i);
        for (const auto unit : constants[i].units) holders[unit].push_back(i);
        members[constants[i].group].insert(i);
        all.insert(i);
    }
    const auto tracked = [&](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind != machine::RegisterKind::Virtual) return std::nullopt;
        const auto at = owner.find(reg.id);
        return at == owner.end() ? std::nullopt : std::optional(at->second);
    };
    const auto same_place = [&](std::size_t a, std::size_t b) {
        return constants[a].group == constants[b].group && constants[a].units == constants[b].units;
    };
    const auto each_holder = [&](machine::Register reg, const auto& visit) {
        policy.units(reg, [&](std::size_t unit) {
            if (const auto at = holders.find(unit); at != holders.end()) for (const auto i : at->second) visit(i);
        });
    };
    // The constants whose registers `code` changes. Forming one again in
    // its own register does not change it.
    const auto each_change = [&](const machine::Instruction& code, const auto& visit) {
        const auto own = code.defs.size() == 1 ? tracked(code.defs.front()) : std::nullopt;
        const auto change = [&](std::size_t i) { if (!own || !same_place(i, *own)) visit(i); };
        for (const auto def : code.defs) each_holder(def, change);
        for (const auto clobber : code.clobbers) each_holder(clobber, change);
        for (const auto view : code.call_preserved_views)
            each_holder(view, [&](std::size_t i) { if (constants[i].value.mode.bits > view.mode.bits) visit(i); });
        return own;
    };
    const auto advance = [&](const machine::Instruction& code, DenseSet& held) {
        const auto own = each_change(code, [&](std::size_t i) { held.erase(i); });
        if (own) held.insert(*own);
    };
    std::vector<DenseSet> out(function.blocks.size(), all);
    const auto on_entry = [&](const machine::Block& block) {
        if (block.id == function.entry || block.predecessors.empty() ||
            std::ranges::any_of(function.labels, [&](const auto& label) { return label.block == block.id; }))
            return DenseSet(count);
        auto held = all;
        for (const auto from : block.predecessors) held.intersect(out[from.value]);
        return held;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : function.blocks) {
            auto held = on_entry(block);
            for (const auto& code : block.instructions) advance(code, held);
            if (held == out[block.id.value]) continue;
            out[block.id.value] = std::move(held);
            changed = true;
        }
    }

    // What could stand in for each constant: held where it is formed and
    // at each reader, which must not change it first.
    std::vector<DenseSet> stand_ins;
    for (const auto& constant : constants) stand_ins.push_back(members[constant.group]);
    const auto keep_place = [&](std::size_t i) {
        stand_ins[i].each([&](std::size_t other) { if (!same_place(i, other)) stand_ins[i].erase(other); });
    };
    for (const auto& block : function.blocks) {
        auto held = on_entry(block);
        for (const auto& code : block.instructions) {
            const bool phi = policy.is_phi(code);
            const bool places = phi || code.kind == machine::InstructionKind::Copy;
            const auto placed = places && code.defs.size() == 1 ? occupied(code.defs.front())
                                                                : std::vector<std::size_t>{};
            if (phi) {
                for (std::size_t i = 0; i + 1 < code.operands.size(); i += 2) {
                    const auto* from = std::get_if<machine::BlockOperand>(&code.operands[i]);
                    const auto* value = std::get_if<machine::RegisterOperand>(&code.operands[i + 1]);
                    if (const auto read = from && value ? tracked(value->value) : std::nullopt) {
                        stand_ins[*read].intersect(out[from->target.value]);
                        if (constants[*read].units == placed) keep_place(*read);
                    }
                }
            } else {
                std::optional<DenseSet> usable;
                const auto read = [&](machine::Register reg) {
                    if (reg.kind == machine::RegisterKind::Physical) {
                        each_holder(reg, [&](std::size_t i) { if (held.contains(i)) keep_place(i); });
                        return;
                    }
                    const auto i = tracked(reg);
                    if (!i) return;
                    if (!usable) {
                        usable = held;
                        (void)each_change(code, [&](std::size_t changed) { usable->erase(changed); });
                    }
                    stand_ins[*i].each([&](std::size_t other) {
                        if (!(same_place(*i, other) ? held : *usable).contains(other)) stand_ins[*i].erase(other);
                    });
                    if (constants[*i].units == placed) keep_place(*i);
                };
                for (const auto use : code.uses) read(use);
                for (const auto live : code.live_across_call) read(live);
                for (const auto& operand : code.operands)
                    if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) read(reg->value);
                if (const auto own = code.defs.size() == 1 ? tracked(code.defs.front()) : std::nullopt)
                    stand_ins[*own].intersect(held);
            }
            advance(code, held);
        }
    }
    ReplacementMap replacements;
    std::unordered_set<std::uint32_t> removed;
    std::vector<bool> kept(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (kept[i]) continue;
        std::optional<std::size_t> best;
        stand_ins[i].each([&](std::size_t other) {
            if (other != i && !removed.contains(constants[other].value.id) &&
                (!best || (same_place(i, other) && !same_place(i, *best)))) best = other;
        });
        if (!best) continue;
        kept[*best] = true;
        replacements[constants[i].value.id] = constants[*best].value;
        removed.insert(constants[i].value.id);
    }
    if (removed.empty()) return false;
    apply_replacements(function, replacements);
    for (auto& block : function.blocks) {
        for (auto& code : block.instructions) {
            auto& live = code.live_across_call;
            for (auto at = live.begin(); at != live.end();)
                at = std::find(live.begin(), at, *at) == at ? at + 1 : live.erase(at);
        }
    }
    return erase_replaced_definitions(function, removed, unchanging);
}

bool eliminate_redundant_loads(machine::Function& function,
                               const MachineInstructionPredicate& is_eligible) {
    const auto eligible = [&](const machine::Instruction& instruction) {
        return instruction.kind == machine::InstructionKind::Target &&
               instruction.may_load && !instruction.may_store &&
               !instruction.has_side_effects && !instruction.patch &&
               instruction.defs.size() == 1 &&
               instruction.defs.front().kind ==
                   machine::RegisterKind::Virtual &&
               is_eligible(instruction);
    };
    return eliminate_redundancy(function, eligible, true);
}

bool eliminate_dead_definitions(
    machine::Function& function,
    const MachineRegisterPredicate& definition_is_observable, bool copies,
    const MachineInstructionPredicate& discardable_load) {
    const auto count = function.virtual_registers.size();
    bool any_changed = false;
    bool changed = true;
    while (changed) {
        changed = false;
        std::vector<unsigned> uses(count);
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto& use : instruction.uses) {
                    if (use.kind == machine::RegisterKind::Virtual &&
                        use.id < uses.size()) {
                        ++uses[use.id];
                    }
                }
                for (const auto& live : instruction.live_across_call) {
                    if (live.kind == machine::RegisterKind::Virtual &&
                        live.id < uses.size()) {
                        ++uses[live.id];
                    }
                }
            }
        }
        for (auto& block : function.blocks) {
            const auto before = block.instructions.size();
            std::erase_if(
                block.instructions,
                [&](const machine::Instruction& instruction) {
                    if ((instruction.kind != machine::InstructionKind::Target &&
                         (!copies ||
                          instruction.kind != machine::InstructionKind::Copy)) ||
                        (instruction.may_load && (!discardable_load || !discardable_load(instruction))) ||
                        instruction.may_store ||
                        instruction.has_side_effects || instruction.patch ||
                        instruction.defs.empty()) {
                        return false;
                    }
                    if (definition_is_observable &&
                        std::any_of(
                            instruction.defs.begin(), instruction.defs.end(),
                            [&](const machine::Register& definition) {
                                return definition_is_observable(definition);
                            })) {
                        return false;
                    }
                    return std::all_of(
                        instruction.defs.begin(), instruction.defs.end(),
                        [&](const machine::Register& definition) {
                            return definition.kind ==
                                       machine::RegisterKind::Virtual &&
                                   definition.id < uses.size() &&
                                   uses[definition.id] == 0;
                        });
                });
            const bool block_changed = block.instructions.size() != before;
            changed = changed || block_changed;
            any_changed = any_changed || block_changed;
        }
    }
    return any_changed;
}

bool fuse_division_results(machine::Function& function,
                           const DivisionClassifier& classify,
                           machine::TargetOpcodeId signed_combined,
                           machine::TargetOpcodeId unsigned_combined) {
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<bool> removed(block.instructions.size());
        // Pending candidates by signedness and operands, in block order.
        std::vector<std::size_t> pending;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const auto& instruction = block.instructions[index];
            const auto kind = classify(instruction);
            if (!kind || instruction.uses.size() != 2 || instruction.defs.size() != 1)
                continue;
            const auto partner = std::find_if(pending.begin(), pending.end(),
                [&](std::size_t first) {
                    const auto& candidate = block.instructions[first];
                    const auto other = classify(candidate);
                    return other->quotient != kind->quotient &&
                           other->is_signed == kind->is_signed &&
                           candidate.uses == instruction.uses;
                });
            if (partner == pending.end()) {
                pending.push_back(index);
                continue;
            }
            auto& first = block.instructions[*partner];
            const auto quotient = kind->quotient ? instruction.defs.front() : first.defs.front();
            const auto remainder = kind->quotient ? first.defs.front() : instruction.defs.front();
            first.opcode = kind->is_signed ? signed_combined : unsigned_combined;
            first.defs = {quotient, remainder};
            removed[index] = true;
            pending.erase(partner);
            changed = true;
        }
        if (std::find(removed.begin(), removed.end(), true) == removed.end()) continue;
        std::vector<machine::Instruction> kept;
        kept.reserve(block.instructions.size());
        for (std::size_t index = 0; index < block.instructions.size(); ++index)
            if (!removed[index]) kept.push_back(std::move(block.instructions[index]));
        block.instructions = std::move(kept);
    }
    return changed;
}

std::size_t hoist_entry_captures(machine::Function& function,
                                 const MachineInstructionPredicate& is_capture) {
    const auto entry = std::find_if(
        function.blocks.begin(), function.blocks.end(),
        [&](const machine::Block& block) {
            return block.id == function.entry;
        });
    if (entry == function.blocks.end()) return 0;
    std::vector<machine::Instruction> captures;
    for (auto& block : function.blocks) {
        auto write = block.instructions.begin();
        for (auto read = block.instructions.begin();
             read != block.instructions.end(); ++read) {
            if (is_capture(*read)) {
                captures.push_back(std::move(*read));
            } else {
                if (write != read) *write = std::move(*read);
                ++write;
            }
        }
        block.instructions.erase(write, block.instructions.end());
    }
    entry->instructions.insert(entry->instructions.begin(),
                               std::make_move_iterator(captures.begin()),
                               std::make_move_iterator(captures.end()));
    return captures.size();
}

bool elide_unused_virtual_spill_slots(machine::Function& function) {
    std::vector<bool> referenced(function.virtual_registers.size());
    const auto mark = [&](const machine::Register& value) {
        if (value.kind == machine::RegisterKind::Virtual &&
            value.id < referenced.size()) {
            referenced[value.id] = true;
        }
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& definition : instruction.defs) mark(definition);
            for (const auto& use : instruction.uses) mark(use);
            for (const auto& live : instruction.live_across_call) mark(live);
            for (const auto& operand : instruction.operands) {
                if (const auto* reg =
                        std::get_if<machine::RegisterOperand>(&operand)) {
                    mark(reg->value);
                } else if (const auto* slot =
                               std::get_if<machine::StackSlotOperand>(&operand)) {
                    const auto owner = function.stack_slots[slot->slot.value].spill_for;
                    if (owner) referenced[owner->value] = true;
                }
            }
        }
    }

    bool changed = false;
    for (auto& slot : function.stack_slots) {
        if (!slot.spill_for || slot.spill_for->value >= referenced.size() ||
            referenced[slot.spill_for->value]) {
            continue;
        }
        if (slot.elided && !slot.frame_offset) continue;
        slot.elided = true;
        slot.frame_offset.reset();
        changed = true;
    }
    return changed;
}

bool duplicate_layout_returns(
    machine::Function& function, unsigned jump_cost,
    const std::function<std::optional<unsigned>(const machine::Block&,
                                                const machine::Block&)>& return_cost) {
    using Kind = machine::InstructionKind;
    std::vector<machine::BlockId> layout;
    layout.reserve(function.layout.size());
    for (std::size_t i = 0; i < function.layout.size(); ++i) {
        const auto id = function.layout[i];
        auto& head = function.blocks[id.value];
        layout.push_back(id);
        if (!head.reachable || head.successors.size() != 2 || !head.edge_programs.empty() ||
            head.instructions.empty() || head.instructions.back().kind != Kind::ConditionalBranch ||
            head.instructions.back().delay_slot) continue;
        auto next = i + 1;
        while (next < function.layout.size() && !function.blocks[function.layout[next].value].reachable)
            ++next;
        if (next < function.layout.size() &&
            std::ranges::find(head.successors, function.layout[next]) != head.successors.end()) continue;

        for (const auto target : head.successors) {
            auto& tail = function.blocks[target.value];
            if (target == function.entry || function.frame.begins_at(target) || function.frame.ends_at(target) ||
                tail.cold != head.cold || tail.predecessors.size() < 2 ||
                tail.instructions.size() != 1 || tail.instructions.back().kind != Kind::Return ||
                std::ranges::any_of(function.labels, [&](const auto& label) { return label.block == target; }))
                continue;
            const auto cost = return_cost(head, tail);
            if (!cost || *cost > jump_cost) continue;
            auto copy = tail;
            copy.id = {static_cast<std::uint32_t>(function.blocks.size())};
            copy.predecessors = {id};
            copy.count.reset();
            tail.count.reset();
            std::erase(tail.predecessors, id);
            head.redirect_successor(target, copy.id);
            for (auto& operand : head.instructions.back().operands) {
                auto* edge = std::get_if<machine::BlockOperand>(&operand);
                if (edge && edge->target == target) edge->target = copy.id;
            }
            layout.push_back(copy.id);
            function.blocks.push_back(std::move(copy));
            break;
        }
    }
    if (layout.size() == function.layout.size()) return false;
    function.layout = std::move(layout);
    return true;
}

void detach_return_edge(machine::Block& head, machine::Block& tail,
                        const MachineInstructionPredicate& is_phi) {
    head.successors.clear();
    std::erase(tail.predecessors, head.id);
    for (auto& remaining : tail.instructions) {
        if (!is_phi(remaining)) continue;
        for (std::size_t i = 0; i < remaining.operands.size(); i += 2) {
            if (std::get<machine::BlockOperand>(remaining.operands[i]).target != head.id) continue;
            const auto offset = static_cast<std::ptrdiff_t>(i);
            remaining.operands.erase(remaining.operands.begin() + offset,
                                     remaining.operands.begin() + offset + 2);
            remaining.uses.erase(remaining.uses.begin() + offset / 2);
            break;
        }
    }
    if (tail.predecessors.empty()) {
        machine::Instruction unreachable;
        unreachable.kind = machine::InstructionKind::Unreachable;
        unreachable.location = tail.location;
        tail.instructions = {std::move(unreachable)};
        tail.reachable = false;
    }
}

bool duplicate_tail_returns(
    machine::Function& function, const MachineInstructionPredicate& is_phi,
    const std::function<bool(machine::Register, machine::Register)>& same_register,
    const std::function<bool(const std::vector<machine::Instruction>&,
                             std::size_t)>& can_tail_call) {
    bool changed = false;
    for (auto& head : function.blocks) {
        auto& code = head.instructions;
        if (code.size() < 2 || head.successors.size() != 1 ||
            code.back().kind != machine::InstructionKind::Branch) continue;
        auto call = code.size() - 2;
        const auto& capture = code[call];
        const bool copied = call != 0 && capture.kind == machine::InstructionKind::Copy &&
            capture.uses.size() == 1 && capture.defs.size() == 1 && !capture.has_side_effects &&
            capture.uses.front().kind == machine::RegisterKind::Physical &&
            capture.defs.front().kind == machine::RegisterKind::Virtual &&
            code[call - 1].defs == capture.uses;
        if (copied) --call;
        if (code[call].kind != machine::InstructionKind::Call) continue;
        auto& tail = function.blocks[head.successors.front().value];
        if (tail.id == head.id || tail.id == function.entry ||
            std::any_of(function.labels.begin(), function.labels.end(),
                [&](const auto& label) { return label.block == tail.id; }) ||
            tail.instructions.empty() ||
            tail.instructions.back().kind != machine::InstructionKind::Return ||
            tail.instructions.size() > 2) continue;
        auto result = tail.instructions.back();
        const auto* phi = tail.instructions.size() == 2 ? &tail.instructions.front() : nullptr;
        if (phi) {
            if (!is_phi(*phi) || phi->defs.size() != 1 || result.uses.size() != 1 ||
                !(result.uses == phi->defs ||
                  (result.uses.front().kind == machine::RegisterKind::Physical &&
                   same_register(result.uses.front(), phi->defs.front())))) continue;
            const auto returned = result.uses.front();
            std::optional<machine::Register> incoming;
            for (std::size_t i = 0; i + 1 < phi->operands.size(); i += 2) {
                const auto& edge = std::get<machine::BlockOperand>(phi->operands[i]);
                if (edge.target == head.id)
                    incoming = std::get<machine::RegisterOperand>(phi->operands[i + 1]).value;
            }
            if (!incoming) continue;
            for (auto& operand : result.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                    reg && reg->value == returned) reg->value = *incoming;
            }
            result.uses = {*incoming};
        }
        // SSA identity, rather than an allocated register coincidence, must
        // prove that the edge returns exactly what the call produces. A
        // function without a result drops it, and nothing else reads it.
        const bool dropped = result.uses.empty();
        if (!dropped && result.uses != (copied ? capture.defs : code[call].defs)) continue;
        if (copied && !dropped) {
            result.uses = capture.uses;
            for (auto& operand : result.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                    reg && reg->value == capture.defs.front()) reg->value = capture.uses.front();
            }
        }
        auto branch = std::move(code.back());
        code.pop_back();
        std::optional<machine::Instruction> removed;
        if (copied) {
            removed = std::move(code.back());
            code.pop_back();
        }
        code.push_back(std::move(result));
        if (!can_tail_call(code, call)) {
            code.pop_back();
            if (removed) code.push_back(std::move(*removed));
            code.push_back(std::move(branch));
            continue;
        }
        detach_return_edge(head, tail, is_phi);
        changed = true;
    }
    return changed;
}

bool merge_branch_tails(machine::Function& function,
                        const BranchTailPolicy& policy) {
    const auto& is_phi = policy.is_phi;
    const auto count = function.blocks.size();
    for (std::uint32_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return false;
    }
    bool changed = false;
    for (auto& tail : function.blocks) {
        if (tail.id == function.entry || tail.predecessors.size() != 1 ||
            tail.instructions.empty() ||
            tail.instructions.back().kind !=
                machine::InstructionKind::ConditionalBranch ||
            is_phi(tail.instructions.front()) || policy.is_addressable(tail.id) ||
            tail.predecessors.front().value >= count) {
            continue;
        }
        auto& head = function.blocks[tail.predecessors.front().value];
        if (head.id == tail.id || head.successors.size() != 1 ||
            head.successors.front() != tail.id || head.instructions.empty() ||
            head.instructions.back().kind != machine::InstructionKind::Branch ||
            !policy.joins(head, tail)) {
            continue;
        }
        head.instructions.pop_back();
        for (auto& instruction : tail.instructions) {
            head.instructions.push_back(std::move(instruction));
        }
        head.origins.insert(head.origins.end(), tail.origins.begin(), tail.origins.end());
        head.successors = tail.successors;
        head.prediction = std::exchange(tail.prediction, std::nullopt);
        for (const auto successor : tail.successors) {
            if (successor.value >= count) continue;
            auto& block = function.blocks[successor.value];
            std::replace(block.predecessors.begin(), block.predecessors.end(),
                         tail.id, head.id);
            for (auto& phi : block.instructions) {
                if (!is_phi(phi)) break;
                for (auto& operand : phi.operands) {
                    auto* edge = std::get_if<machine::BlockOperand>(&operand);
                    if (edge && edge->target == tail.id) edge->target = head.id;
                }
            }
        }
        machine::Instruction unreachable;
        unreachable.kind = machine::InstructionKind::Unreachable;
        unreachable.location = tail.location;
        tail.instructions = {std::move(unreachable)};
        tail.predecessors.clear();
        tail.successors.clear();
        tail.reachable = false;
        changed = true;
    }
    return changed;
}

bool plain_copy(const machine::Instruction& instruction) {
    return instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
           instruction.uses.size() == 1 && instruction.operands.empty() && !instruction.may_load &&
           !instruction.may_store && !instruction.has_side_effects;
}

machine::Register clone_register(machine::Function& function, const machine::Register& like) {
    const machine::VirtualRegisterId id{static_cast<std::uint32_t>(function.virtual_registers.size())};
    function.virtual_registers.push_back(like.mode);
    function.virtual_register_classes.push_back(function.virtual_register_classes[like.id]);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    return machine::Register::virtual_register(id, like.mode);
}

void widen_integer_registers(machine::Function& function) {
    const auto widen = [&](machine::Register& reg) {
        if (reg.kind == machine::RegisterKind::Virtual && reg.mode.bits < 32 &&
            function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Integer) reg.mode = machine::i32;
    };
    for (auto& block : function.blocks) for (auto& instruction : block.instructions) {
        for (auto* registers : {&instruction.defs, &instruction.uses, &instruction.clobbers, &instruction.live_across_call})
            for (auto& reg : *registers) widen(reg);
        for (auto& operand : instruction.operands)
            if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) widen(reg->value);
    }
    for (auto& state : function.debug_states) for (auto& value : state) if (value.value) widen(*value.value);
    for (std::uint32_t id = 0; id < function.virtual_registers.size(); ++id) {
        auto reg = machine::Register::virtual_register({id}, function.virtual_registers[id]);
        widen(reg);
        function.virtual_registers[id] = reg.mode;
    }
}

bool propagate_word_copies(machine::Function& function, machine::TargetOpcodeId phi) {
    std::vector<unsigned> definitions(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& def : instruction.defs) {
                if (def.kind == machine::RegisterKind::Virtual) ++definitions[def.id];
            }
        }
    }
    std::unordered_map<std::uint32_t, machine::Register> replacements;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            // A PHI that receives the same virtual register on every edge
            // gives that value a second name, just as a copy does.
            if (instruction.opcode == phi) {
                if (instruction.uses.empty() || !std::ranges::all_of(instruction.uses,
                    [&](machine::Register use) { return use == instruction.uses.front(); })) continue;
            } else if (!plain_copy(instruction)) continue;
            const auto to = instruction.defs.front();
            const auto from = instruction.uses.front();
            if (to.kind != machine::RegisterKind::Virtual || from.kind != machine::RegisterKind::Virtual || definitions[to.id] != 1 ||
                definitions[from.id] != 1 ||
                function.virtual_register_classes[to.id] != function.virtual_register_classes[from.id]) {
                continue;
            }
            const bool words = function.virtual_register_classes[to.id] == machine::VirtualRegisterClass::Integer &&
                               to.mode.bits <= 32 && from.mode.bits <= 32;
            if (to.mode == from.mode || words) replacements.emplace(to.id, from);
        }
    }
    if (replacements.empty()) return false;
    const auto resolve = [&](machine::Register value, bool same_width) {
        for (std::size_t step = 0; value.kind == machine::RegisterKind::Virtual && step <= replacements.size(); ++step) {
            const auto found = replacements.find(value.id);
            if (found == replacements.end() || (same_width && found->second.mode != value.mode)) break;
            value = found->second;
        }
        return value;
    };
    std::vector<bool> read(function.virtual_registers.size());
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            // Phis and tied operands have the mode of their result.
            const bool exact = instruction.opcode == phi || !instruction.ties.empty();
            for (auto& use : instruction.uses) {
                const auto resolved = resolve(use, exact);
                changed = changed || resolved != use;
                use = resolved;
            }
            for (auto& live : instruction.live_across_call) live = resolve(live, false);
            for (auto& operand : instruction.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                    reg->value = resolve(reg->value, exact);
                }
            }
            for (const auto* registers : {&instruction.uses, &instruction.live_across_call}) {
                for (const auto& use : *registers) {
                    if (use.kind == machine::RegisterKind::Virtual) read[use.id] = true;
                }
            }
        }
    }
    for (auto& block : function.blocks) {
        changed = std::erase_if(block.instructions, [&](const machine::Instruction& instruction) {
            if (instruction.opcode != phi && !plain_copy(instruction)) return false;
            const auto to = instruction.defs.front();
            return to.kind == machine::RegisterKind::Virtual && replacements.contains(to.id) && !read[to.id];
        }) != 0 || changed;
    }
    // A variable held in a copy is in its source, which has its width.
    for (auto& state : function.debug_states) {
        for (auto& value : state) {
            if (value.value) value.value = resolve(*value.value, true);
        }
    }
    return changed;
}

} // namespace cross::native
