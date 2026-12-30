// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_transform.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <span>
#include <tuple>

namespace cross::mir {
namespace {

// How many values before its position a binding remembers, so that it keeps
// its place when a pass removes some of them.
constexpr std::size_t anchor_count = 4;

bool scalar_variable(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return (type.kind == hir::Type::Kind::Builtin || type.kind == hir::Type::Kind::Pointer) &&
           !type.is_atomic && !type.is_volatile;
}

} // namespace

void describe_debug_variables(ManagedFunction& function, const hir::Module& module) {
    const auto& entity = module.function(function.source);
    if (entity.naked) return;
    for (std::uint32_t index = 0; index < entity.parameters.size(); ++index) {
        const auto& parameter = entity.parameters[index];
        const DebugVariableId id{static_cast<std::uint32_t>(function.debug_variables.size())};
        DebugVariable variable{parameter.name, parameter.type, parameter.location, index, {}, {}};
        for (const auto& slot : function.slots) {
            if (slot.source_parameter == index) {
                variable.slot = slot.id;
                break;
            }
        }
        // An `in` value without a cell holds the parameter from the entry on.
        if (!variable.slot && parameter.mode == ParameterMode::In &&
            scalar_variable(module, parameter.type)) {
            for (const auto value : function.parameters) {
                const auto& source = function.values[value.value];
                if (source.kind == ValueKind::Parameter && source.parameter_index == index &&
                    !source.parameter_byte_offset && !source.parameter_address &&
                    !source.parameter_unused && !source.parameter_fields) {
                    function.debug_bindings.push_back({id, value, function.entry, {}, {}});
                    break;
                }
            }
        }
        function.debug_variables.push_back(std::move(variable));
    }
    for (const auto& slot : function.slots) {
        if (slot.source_parameter || slot.name.empty() || slot.name.front() == '$') continue;
        function.debug_variables.push_back({slot.name, slot.type, slot.location, {}, slot.id, {}});
    }
    if (hir::manual_interface(entity)) return;
    // Inlined instances retain the source cell. The real call boundary also
    // has an immutable pointer to the caller's copy-back storage.
    for (const auto value : function.parameters) {
        const auto& source = function.values[value.value];
        const auto index = source.parameter_index;
        const auto& parameter = entity.parameters[index];
        if (parameter.mode == ParameterMode::In) continue;
        const DebugVariableId id{static_cast<std::uint32_t>(function.debug_variables.size())};
        DebugVariable channel{parameter.name, source.type, parameter.location, index, {}, {}};
        channel.output_channel = true;
        function.debug_variables.push_back(std::move(channel));
        function.debug_bindings.push_back({id, value, function.entry, {}, {}});
    }
}

std::optional<DebugArgument> inline_debug_argument(const ManagedFunction& caller,
    const ManagedValue& call, const DebugVariable& variable) {
    if (!variable.parameter || variable.slot) return {};
    auto index = *variable.parameter;
    if (variable.inline_site) {
        if (!variable.argument || variable.argument->kind == DebugArgument::Kind::Constant)
            return variable.argument;
        index = static_cast<unsigned>(variable.argument->value);
    }
    if (index >= call.call_arguments.size()) return {};
    const auto& actual = call.call_arguments[index];
    if (!actual.value || actual.cell) return {};
    const auto& value = caller.values[actual.value->value];
    if (value.type != variable.type) return {};
    if (value.kind == ValueKind::ConstantInteger || value.kind == ValueKind::ConstantFloating)
        return DebugArgument{DebugArgument::Kind::Constant, value.integer};
    if (value.kind == ValueKind::Parameter && !value.parameter_address && !value.parameter_memory &&
        !value.parameter_byte_offset && !value.parameter_fields)
        return DebugArgument{DebugArgument::Kind::Parameter, value.parameter_index};
    return {};
}

void refresh_debug_bindings(ManagedFunction& function) {
    if (function.debug_bindings.empty()) return;
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    // The block that holds each value, and its position there.
    std::vector<std::uint32_t> blocks(function.values.size(), none);
    std::vector<std::uint32_t> positions(function.values.size());
    for (const auto& block : function.blocks) {
        for (std::uint32_t index = 0; index < block.values.size(); ++index) {
            const auto id = block.values[index].value;
            if (id >= blocks.size()) continue;
            blocks[id] = block.id.value;
            positions[id] = index;
        }
    }
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) {
        if (label.block.value < labeled.size()) labeled[label.block.value] = true;
    }
    const auto held = [&](ValueId id) { return id.value < blocks.size() && blocks[id.value] != none; };
    const auto alive = [&](BlockId id) {
        return id.value < function.blocks.size() &&
               (id == function.entry || labeled[id.value] ||
                !function.blocks[id.value].predecessors.empty());
    };
    // A variable whose binding loses its place, as when a pass copies or
    // removes the code around it, has no known value anywhere.
    std::vector<bool> lost(function.debug_variables.size());
    std::vector<DebugBinding> kept;
    kept.reserve(function.debug_bindings.size());
    for (auto& binding : function.debug_bindings) {
        if (binding.value && !held(*binding.value)) binding.value.reset();
        const auto first = std::find_if(binding.after.begin(), binding.after.end(), held);
        std::optional<ValueId> anchor;
        bool at_start = false;
        if (alive(binding.block)) {
            const auto in_block = [&](ValueId id) {
                return held(id) && blocks[id.value] == binding.block.value;
            };
            const auto next = std::find_if(binding.before.begin(), binding.before.end(), in_block);
            // An unavailable value at entry stays unavailable from
            // the start, even when the first operation later expands
            // into several address calculations.
            if (binding.after.empty() && !binding.value && !binding.constant) {
                at_start = true;
            } else if (!binding.after.empty() && in_block(binding.after.front())) {
                anchor = binding.after.front();
            } else if (next != binding.before.end()) {
                // What replaced the values before it runs before it.
                if (positions[next->value] == 0) at_start = true;
                else anchor = function.blocks[binding.block.value].values[positions[next->value] - 1];
            } else {
                const auto earlier = std::find_if(binding.after.begin(), binding.after.end(), in_block);
                if (earlier != binding.after.end()) anchor = *earlier;
                else if (!binding.after.empty()) lost[binding.variable.value] = true;
            }
        } else {
            const bool unreachable = binding.block.value < function.blocks.size() &&
                (first != binding.after.end()
                     ? blocks[first->value] == binding.block.value
                     : !function.blocks[binding.block.value].values.empty());
            // Code that no path reaches binds nothing.
            if (unreachable) continue;
            if (first == binding.after.end()) {
                lost[binding.variable.value] = true;
                continue;
            }
            // The block's code now runs where its values went, where what
            // it bound need not hold (an arm that became a select).
            anchor = *first;
            binding.block = BlockId{blocks[anchor->value]};
            binding.value.reset();
            binding.constant.reset();
        }
        binding.after.clear();
        binding.before.clear();
        const auto& values = function.blocks[binding.block.value].values;
        std::size_t next = 0;
        if (anchor) {
            for (auto index = positions[anchor->value] + 1;
                 index-- > 0 && binding.after.size() < anchor_count;)
                binding.after.push_back(values[index]);
            next = positions[anchor->value] + 1;
        } else if (!at_start) {
            // At the block's start, after its phis.
            while (next < values.size() && function.values[values[next].value].kind == ValueKind::Phi)
                ++next;
        }
        for (auto index = next; index < values.size() && binding.before.size() < anchor_count; ++index)
            binding.before.push_back(values[index]);
        kept.push_back(std::move(binding));
    }
    for (auto& binding : kept) {
        if (lost[binding.variable.value]) {
            binding.value.reset();
            binding.constant.reset();
        }
    }
    function.debug_bindings = std::move(kept);
}

namespace {

// What a copy of a value shares with it: its source position, inlined call,
// kind, type, operation, and constant.
using CopyKey = DebugCopyCounts::key_type;

CopyKey copy_key(const ManagedValue& value) {
    const auto operation = value.kind == ValueKind::Binary ? static_cast<unsigned>(value.binary)
                         : value.kind == ValueKind::Unary  ? static_cast<unsigned>(value.unary)
                         : value.kind == ValueKind::Cast   ? static_cast<unsigned>(value.cast)
                                                           : 0U;
    return {value.location.file, value.location.offset,
            value.inline_site ? value.inline_site->value + 1U : 0U, value.kind, value.type.value,
            operation, value.integer};
}

} // namespace

DebugCopyCounts count_debug_copies(const ManagedFunction& function) {
    DebugCopyCounts counts;
    for (const auto& binding : function.debug_bindings) {
        if (!binding.value || binding.value->value >= function.values.size()) continue;
        const auto& value = function.values[binding.value->value];
        if (value.kind != ValueKind::Phi) counts.emplace(copy_key(value), 0);
    }
    if (counts.empty()) return counts;
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto found = counts.find(copy_key(function.values[id.value]));
            if (found != counts.end()) ++found->second;
        }
    }
    return counts;
}

void lose_copied_variables(ManagedFunction& function, const DebugCopyCounts& before) {
    if (before.empty()) return;
    const auto after = count_debug_copies(function);
    // A pass that copies code, as unrolling copies a loop's body, leaves
    // the copies of a variable's assignments without bindings, so the
    // variable has no known value anywhere.
    std::vector<bool> lost(function.debug_variables.size());
    for (const auto& binding : function.debug_bindings) {
        if (!binding.value || binding.value->value >= function.values.size()) continue;
        const auto key = copy_key(function.values[binding.value->value]);
        // A value that replaced the bound one is no copy of it.
        const auto old = before.find(key);
        const auto now = after.find(key);
        if (old != before.end() && now != after.end() && now->second > old->second)
            lost[binding.variable.value] = true;
    }
    for (auto& binding : function.debug_bindings) {
        if (lost[binding.variable.value]) {
            binding.value.reset();
            binding.constant.reset();
        }
    }
}

std::size_t copy_debug_bindings(ManagedFunction& function, BlockId source,
                                const ManagedBlock& destination, std::size_t first,
                                const std::function<std::optional<ValueId>(ValueId)>& map) {
    if (function.debug_bindings.empty()) return first;
    const auto& values = destination.values;
    std::unordered_map<std::uint32_t, std::size_t> positions;
    for (auto i = first; i < values.size(); ++i) positions.emplace(values[i].value, i + 1);

    // A folded or hoisted operation advances no instruction in the copy.
    const auto& originals = function.blocks[source.value].values;
    std::unordered_map<std::uint32_t, std::size_t> indices;
    std::vector<std::size_t> boundaries{first};
    for (const auto id : originals) {
        auto next = boundaries.back();
        if (const auto mapped = map(id)) {
            const auto at = positions.find(mapped->value);
            if (at != positions.end()) next = std::max(next, at->second);
        }
        boundaries.push_back(next);
        indices.emplace(id.value, boundaries.size() - 1);
    }

    // Positions that coalesce still take effect in source order.
    std::vector<std::pair<std::size_t, DebugBinding>> copies;
    for (const auto& binding : function.debug_bindings) {
        if (binding.block != source) continue;
        std::size_t at = 0;
        for (const auto id : binding.after) {
            const auto found = indices.find(id.value);
            if (found != indices.end()) { at = found->second; break; }
        }
        bool located = at || binding.after.empty();
        if (!located) {
            for (const auto id : binding.before) {
                const auto found = indices.find(id.value);
                if (found != indices.end()) {
                    at = found->second - 1;
                    located = true;
                    break;
                }
            }
        }
        DebugBinding copy{binding.variable, located && binding.value ? map(*binding.value) : std::nullopt,
                          destination.id, {}, {}, located ? binding.constant : std::nullopt};
        const auto next = boundaries[at];
        for (auto i = next; i > 0 && copy.after.size() < anchor_count; --i)
            copy.after.push_back(values[i - 1]);
        for (auto i = next; i < values.size() && copy.before.size() < anchor_count; ++i)
            copy.before.push_back(values[i]);
        copies.emplace_back(at, std::move(copy));
    }
    std::stable_sort(copies.begin(), copies.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    for (auto& copy : copies) function.debug_bindings.push_back(std::move(copy.second));
    return boundaries.back();
}

void kill_packed_debug_bindings(ManagedFunction& function, const CanonicalLoop& loop,
                                BlockId packed) {
    if (function.debug_bindings.empty()) return;
    std::vector<bool> assigned(function.debug_variables.size());
    for (const auto& binding : function.debug_bindings) {
        if (loop.blocks.contains(binding.block.value)) assigned[binding.variable.value] = true;
    }
    for (std::uint32_t variable = 0; variable < assigned.size(); ++variable) {
        if (assigned[variable])
            function.debug_bindings.push_back({DebugVariableId{variable}, {}, packed, {}, {}});
    }
}

void preserve_debug_positions(ManagedFunction& function,
                              const std::function<bool(ValueId)>& removed) {
    // Removing a long run of expressions can exhaust the short list of
    // anchors. Before erasing them, find the last surviving predecessor.
    // Otherwise an assignment after the run moves to the block's start.
    // A copied or unrolled region can put an earlier assignment last
    // in the list. Establish execution order before removing anchors:
    // several assignments can land at the same surviving instruction.
    auto& bindings = function.debug_bindings;
    if (std::ranges::any_of(bindings, [&](const DebugBinding& binding) {
            return !binding.after.empty() && removed(binding.after.front());
        })) {
        std::vector<std::uint32_t> positions(function.values.size());
        for (const auto& block : function.blocks) {
            std::uint32_t position = 0;
            for (auto id : block.values) positions[id.value] = ++position;
        }
        std::stable_sort(bindings.begin(), bindings.end(), [&](const DebugBinding& a, const DebugBinding& b) {
            const auto key = [&](const DebugBinding& d) {
                // DCE removes ordinary values and lifetime markers
                // in two steps. A detached anchor has no position in
                // the second step. Use its surviving predecessor.
                for (auto id : d.after)
                    if (positions[id.value]) return std::pair{d.block.value, positions[id.value]};
                return std::pair{d.block.value, 0U};
            };
            return key(a) < key(b);
        });
    }
    std::vector<std::optional<ValueId>> previous;
    for (auto& binding : bindings) {
        if (binding.after.empty() || !std::ranges::all_of(binding.after, removed)) continue;
        if (previous.empty()) {
            previous.resize(function.values.size());
            for (const auto& block : function.blocks) {
                std::optional<ValueId> kept;
                for (auto id : block.values) {
                    if (removed(id)) previous[id.value] = kept;
                    else kept = id;
                }
            }
        }
        if (const auto kept = previous[binding.after.front().value])
            binding.after.push_back(*kept);
    }
}

void remap_debug_values(ManagedFunction& function,
                        const std::vector<std::optional<ValueId>>& remap) {
    for (auto& binding : function.debug_bindings) {
        if (binding.value) {
            binding.value = binding.value->value < remap.size() ? remap[binding.value->value]
                                                                : std::nullopt;
        }
        for (auto* chain : {&binding.after, &binding.before}) {
            std::vector<ValueId> mapped;
            for (const auto id : *chain) {
                if (id.value < remap.size() && remap[id.value]) mapped.push_back(*remap[id.value]);
            }
            *chain = std::move(mapped);
        }
    }
}

void discard_debug_values(ManagedFunction& function,
                          const std::function<bool(ValueId)>& changed) {
    for (auto& binding : function.debug_bindings) {
        if (binding.value && changed(*binding.value)) {
            binding.value.reset();
            binding.constant.reset();
        }
    }
}

// Rotation can leave an empty block repeating the incoming assignment.
// In that case the normal merge at the new header still works, including
// the value on the loop backedge. Look through single-entry blocks.
static bool repeats_binding(const ManagedFunction& f, const DebugBinding& binding,
                            BlockId predecessor, std::span<const DebugBinding> others) {
    if (!binding.value && !binding.constant) return false;
    for (auto left = f.blocks.size(); left; --left) {
        const auto& block = f.blocks[predecessor.value];
        const DebugBinding* last = nullptr;
        auto position = block.values.begin();
        for (const auto& other : others) {
            if (other.block != predecessor || other.variable != binding.variable) continue;
            auto next = block.values.begin();
            if (!other.after.empty()) {
                next = std::find(next, block.values.end(), other.after.front());
                if (next == block.values.end()) return false;
                ++next;
            }
            if (next < position) continue;
            last = &other;
            position = next;
        }
        if (last) return last->value == binding.value && last->constant == binding.constant;
        if (block.predecessors.size() != 1 || predecessor == f.entry) break;
        predecessor = block.predecessors.front();
    }
    return false;
}

void forward_debug_bindings(ManagedFunction& function, BlockId from, BlockId to) {
    auto& bindings = function.debug_bindings;
    const auto moves = [&](const DebugBinding& binding) { return binding.block == from; };
    if (std::ranges::none_of(bindings, moves)) return;
    // Source assignments in an empty block (e.g. an increment shared
    // with an earlier expression) precede those at its destination.
    const auto end = std::stable_partition(bindings.begin(), bindings.end(), moves);
    auto kept = end;
    const bool join = function.blocks[to.value].predecessors.size() != 1;
    if (join) {
        const std::span<const DebugBinding> others(end, bindings.end());
        kept = std::remove_if(bindings.begin(), end, [&](const DebugBinding& binding) {
            return std::ranges::all_of(function.blocks[from.value].predecessors, [&](BlockId id) {
                return repeats_binding(function, binding, id, others);
            });
        });
    }
    for (auto it = bindings.begin(); it != kept; ++it) {
        it->block = to;
        it->after.clear();
        it->before.clear();
        // A new assignment on this edge alone proves no value at a join.
        if (join) {
            it->value.reset();
            it->constant.reset();
        }
    }
    bindings.erase(kept, end);
}

void append_debug_bindings(ManagedFunction& function, const ManagedBlock& head, BlockId next) {
    for (auto& binding : function.debug_bindings) {
        if (binding.block != next) continue;
        binding.block = head.id;
        if (binding.after.empty() && !head.values.empty())
            binding.after.push_back(head.values.back());
    }
}

void join_debug_bindings(ManagedFunction& function, BlockId from, BlockId to, bool known) {
    std::vector<DebugBinding> moved;
    const auto& values = function.blocks[to.value].values;
    const auto first = std::ranges::find_if(values, [&](ValueId id) {
        return function.values[id.value].kind != ValueKind::Phi;
    });
    for (const auto& binding : function.debug_bindings) {
        if (binding.block != from) continue;
        moved.push_back({binding.variable, {}, to, {}, {}});
        for (auto next = first; next != values.end() && moved.back().before.size() < anchor_count; ++next)
            moved.back().before.push_back(*next);
        if (!known) continue;
        moved.back().value = binding.value;
        moved.back().constant = binding.constant;
    }
    function.debug_bindings.insert(function.debug_bindings.begin(), moved.begin(), moved.end());
}

void replace_debug_value(ManagedFunction& function, ValueId from, ValueId to) {
    for (auto& binding : function.debug_bindings) {
        if (binding.value == from) binding.value = to;
    }
}

void remap_debug_blocks(ManagedFunction& function,
                        const std::vector<std::optional<BlockId>>& remap) {
    // A block that goes away is one that no path reaches.
    std::erase_if(function.debug_bindings, [&](const DebugBinding& binding) {
        return binding.block.value >= remap.size() || !remap[binding.block.value];
    });
    for (auto& binding : function.debug_bindings) binding.block = *remap[binding.block.value];
}

DebugVariableId add_debug_fragment(ManagedFunction& function, DebugVariableId variable,
                                   hir::TypeId type, std::uint64_t offset, std::uint64_t bytes,
                                   std::optional<SlotId> slot) {
    const auto& source = function.debug_variables[variable.value];
    if (source.fragment) {
        variable = source.fragment->variable;
        offset += source.fragment->offset;
    }
    const DebugVariableId id{static_cast<std::uint32_t>(function.debug_variables.size())};
    function.debug_variables.push_back({{}, type, source.location, {}, slot, source.inline_site,
                                        0, DebugFragment{variable, offset, bytes}});
    return id;
}

void remap_debug_slots(ManagedFunction& function,
                       const std::vector<std::optional<SlotId>>& remap) {
    for (auto& variable : function.debug_variables) {
        if (variable.slot) {
            variable.slot = variable.slot->value < remap.size() ? remap[variable.slot->value]
                                                                : std::nullopt;
        }
    }
}

} // namespace cross::mir
