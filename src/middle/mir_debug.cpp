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

bool read_through_pointer(const ManagedFunction& function, const DebugVariable& variable, const hir::Module& module) {
    if (variable.slot || !variable.parameter || variable.inline_site || variable.output_channel ||
        *variable.parameter >= function.parameters.size() ||
        module.type(variable.type).kind != hir::Type::Kind::Record) return false;
    const auto& arriving = function.values[function.parameters[*variable.parameter].value];
    return arriving.parameter_address && !arriving.parameter_stack_address;
}

std::vector<bool> accessed_slots(const ManagedFunction& function) {
    std::vector<bool> result(function.slots.size());
    for (const auto& value : function.values)
        if (value.slot && value.slot->value < result.size() && value.kind != ValueKind::LifetimeStart &&
            value.kind != ValueKind::LifetimeEnd)
            result[value.slot->value] = true;
    return result;
}

std::vector<bool> traced_variables(const ManagedFunction& function, const hir::Module& module,
                                   const CompilerOptions& options) {
    std::vector<bool> result(function.debug_variables.size());
    if (function.debug_bindings.empty() || !promotes_slots(options)) return result;
    const auto accessed = accessed_slots(function);
    for (std::size_t id = 0; id < result.size(); ++id) {
        const auto& variable = function.debug_variables[id];
        result[id] = variable.slot && variable.slot->value < accessed.size() && accessed[variable.slot->value] &&
            !variable.output_channel && scalar_variable(module, variable.type);
    }
    return result;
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
            // Entry assignments stay together when a new phi or address
            // calculation precedes the original first operation. Moving
            // just a definition past an invalidation revives the old value.
            if (binding.after.empty()) {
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

// The value that a copy of an assignment's code copies as well: the one
// assigned, or the one before a literal that is no value of its own.
std::optional<CopyKey> assignment_key(const ManagedFunction& function, const DebugBinding& binding) {
    auto id = binding.value;
    if (!id && binding.constant && !binding.after.empty()) id = binding.after.front();
    if (!id || id->value >= function.values.size()) return std::nullopt;
    return copy_key(function.values[id->value]);
}

} // namespace

DebugCopyCounts count_debug_copies(const ManagedFunction& function) {
    DebugCopyCounts counts;
    for (const auto& binding : function.debug_bindings) {
        const auto key = assignment_key(function, binding);
        if (key && std::get<ValueKind>(*key) != ValueKind::Phi) counts.emplace(*key, 0);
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
        const auto key = assignment_key(function, binding);
        if (!key) continue;
        // A value that replaced the bound one is no copy of it.
        const auto old = before.find(*key);
        const auto now = after.find(*key);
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
    struct Place {
        bool found{};
        std::optional<ValueId> kept;
    };
    std::vector<Place> previous;
    for (auto& binding : bindings) {
        if (binding.after.empty() || !removed(binding.after.front())) continue;
        if (previous.empty()) {
            previous.resize(function.values.size());
            for (const auto& block : function.blocks) {
                std::optional<ValueId> kept;
                for (auto id : block.values) {
                    if (removed(id)) previous[id.value] = {true, kept};
                    else kept = id;
                }
            }
        }
        // Inlining can leave a gap between adjacent saved anchors:
        // a store in the continuation, then the callee's lifetime end.
        // Prefer the actual predecessor, e.g. a call in that gap.
        // Re-anchor now. A second deletion (e.g. of lifetime markers)
        // must not sort a detached assignment behind a later one.
        const auto& [found, kept] = previous[binding.after.front().value];
        // Where another value already stands in its place, the anchors on
        // the other side still tell where that is.
        if (!found) continue;
        binding.after.clear();
        if (kept) binding.after.push_back(*kept);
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

void keep_departing_assignment(ManagedFunction& function, BlockId block, ValueId store, SlotId slot, bool whole) {
    const auto variable = std::ranges::find(function.debug_variables, slot, &DebugVariable::slot);
    if (variable == function.debug_variables.end()) return;
    DebugBinding binding{DebugVariableId{static_cast<std::uint32_t>(variable - function.debug_variables.begin())},
                         {}, block, {}, {}};
    const auto stored = function.values[store.value].operands.back();
    if (whole && function.values[stored.value].type == variable->type) binding.value = stored;
    const auto& values = function.blocks[block.value].values;
    const auto at = std::ranges::find(values, store);
    for (auto next = at; next != values.begin() && binding.after.size() < anchor_count;)
        if (function.values[(--next)->value].kind != ValueKind::Phi) binding.after.push_back(*next);
    for (auto next = at + 1; next != values.end() && binding.before.size() < anchor_count; ++next)
        binding.before.push_back(*next);
    function.debug_bindings.push_back(std::move(binding));
}

void join_debug_tests(ManagedFunction& function, BlockId owner, BlockId inner, BlockId target) {
    auto& bindings = function.debug_bindings;
    if (std::ranges::find(bindings, inner, &DebugBinding::block) == bindings.end()) return;
    std::unordered_map<std::uint32_t, std::size_t> places;
    for (const auto id : function.blocks[inner.value].values) places.emplace(id.value, places.size() + 1);
    // The last assignment to each variable.
    std::map<std::uint32_t, std::pair<std::size_t, DebugBinding>> last;
    for (const auto& binding : bindings) {
        if (binding.block != inner) continue;
        std::size_t place = 0;
        for (auto at = binding.after.begin(); at != binding.after.end() && !place; ++at)
            if (const auto found = places.find(at->value); found != places.end()) place = found->second;
        auto& [known, held] = last.try_emplace(binding.variable.value, place, binding).first->second;
        if (place >= known) known = place, held = binding;
    }
    std::erase_if(bindings, [&](const DebugBinding& binding) { return binding.block == inner; });
    const bool only = function.blocks[target.value].predecessors == std::vector<BlockId>{inner};
    std::vector<DebugBinding> entering;
    for (auto& [variable, assignment] : last) {
        auto& binding = assignment.second;
        const auto& values = function.blocks[owner.value].values;
        DebugBinding unknown{binding.variable, {}, owner, {}, {}};
        if (!values.empty()) unknown.after.push_back(values.back());
        bindings.push_back(std::move(unknown));
        binding.block = target;
        binding.after.clear();
        binding.before.clear();
        entering.push_back(std::move(binding));
    }
    // Those of the block itself follow at the same place.
    if (only) bindings.insert(bindings.begin(), std::make_move_iterator(entering.begin()), std::make_move_iterator(entering.end()));
}

void forget_loop_assignments(ManagedFunction& function, const NaturalLoop& loop, BlockId exit) {
    std::vector<bool> assigned(function.debug_variables.size());
    // What a variable is at the header, which runs at least once.
    std::unordered_map<std::uint32_t, const DebugBinding*> entering;
    for (const auto& binding : function.debug_bindings)
        if (binding.block == loop.header) entering.try_emplace(binding.variable.value, &binding);
    for (const auto& binding : function.debug_bindings) {
        if (!loop.blocks.contains(binding.block.value)) continue;
        // It stays where every assignment repeats a value from outside.
        const auto first = entering.find(binding.variable.value);
        if (first == entering.end() || (!binding.value && !binding.constant) ||
            binding.value != first->second->value || binding.constant != first->second->constant)
            assigned[binding.variable.value] = true;
    }
    DebugBinding unknown{{}, {}, exit, {}, {}};
    const auto& values = function.blocks[exit.value].values;
    for (auto at = values.rbegin(); at != values.rend() && unknown.after.size() < anchor_count; ++at)
        if (function.values[at->value].kind != ValueKind::Phi) unknown.after.push_back(*at);
    for (std::uint32_t id = 0; id < assigned.size(); ++id) {
        unknown.variable = DebugVariableId{id};
        if (assigned[id]) function.debug_bindings.push_back(unknown);
    }
}

void delay_debug_assignment(ManagedFunction& function, const ManagedBlock& block, std::size_t end,
                            ValueId old, ValueId sum) {
    if (function.debug_bindings.empty()) return;
    std::unordered_map<std::uint32_t, std::size_t> places;
    for (std::size_t at = 0; at < block.values.size(); ++at) places.emplace(block.values[at].value, at + 1);
    const auto place = [&](const DebugBinding& binding) {
        for (const auto id : binding.after)
            if (const auto at = places.find(id.value); at != places.end()) return at->second;
        return std::size_t{};
    };
    const auto from = places.at(old.value);
    // The last assignment to each variable on either side of `old`.
    struct Last { std::size_t place{}; std::optional<DebugBinding> binding; };
    std::map<std::uint32_t, std::array<Last, 2>> variables;
    for (auto& binding : function.debug_bindings) {
        const bool replaced = binding.value == old;
        if (replaced) binding.value = sum;
        if (binding.block != block.id) continue;
        const auto at = place(binding);
        if (from == end && at == end) {
            binding.after = {sum};
            continue;
        }
        auto& last = variables[binding.variable.value][at >= from];
        if (at >= last.place) last = {at, binding};
        if (replaced) binding.value.reset();
    }
    if (from == end) return;
    for (auto& [variable, last] : variables) {
        auto& [before, after] = last;
        if (!after.binding) continue;
        function.debug_bindings.push_back({DebugVariableId{variable}, {}, block.id, {block.values[end - 1]},
                                           {block.values[end]}});
        if (before.binding) {
            function.debug_bindings.back().value = before.binding->value;
            function.debug_bindings.back().constant = before.binding->constant;
        }
        after.binding->after = {sum};
        after.binding->before.clear();
        function.debug_bindings.push_back(std::move(*after.binding));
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

void forward_debug_bindings(ManagedFunction& function, BlockId from, BlockId to, bool partial) {
    auto& bindings = function.debug_bindings;
    const auto moves = [&](const DebugBinding& binding) { return binding.block == from; };
    if (std::ranges::none_of(bindings, moves)) return;
    // Source assignments in an empty block (e.g. an increment shared
    // with an earlier expression) precede those at its destination.
    const auto end = std::stable_partition(bindings.begin(), bindings.end(), moves);
    auto kept = end;
    const bool join = partial || function.blocks[to.value].predecessors.size() != 1;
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
    // Several assignments can be at the end of the head. These come last.
    auto& bindings = function.debug_bindings;
    const auto moved = std::stable_partition(bindings.begin(), bindings.end(),
        [&](const DebugBinding& binding) { return binding.block != next; });
    if (moved == bindings.end()) return;
    std::unordered_set<std::uint32_t> anchors;
    for (const auto id : function.blocks[next.value].values)
        if (function.values[id.value].kind != ValueKind::Phi) anchors.insert(id.value);
    for (auto& binding : std::span(moved, bindings.end())) {
        binding.block = head.id;
        // A phi in front of the assignment goes, and so does its place.
        if (std::ranges::any_of(binding.after, [&](ValueId id) { return anchors.contains(id.value); })) continue;
        binding.after.clear();
        if (!head.values.empty()) binding.after.push_back(head.values.back());
    }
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
