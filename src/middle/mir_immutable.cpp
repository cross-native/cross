// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"
#include "middle/mir_loop_builder.hpp"

#include "target/subtarget.hpp"
#include "target/target.hpp"
#include "middle/mir.hpp"
#include "middle/abi_value.hpp"
#include "middle/data_ir.hpp"
#include "middle/mir_cleanup.hpp"

#include <algorithm>
#include <bit>
#include <unordered_set>
#include <utility>

namespace cross::mir {

namespace {

struct Point {
    BlockId block;
    std::size_t index;
};

struct Aggregate {
    bool eligible{};
    bool indexed{};
    // A pointer walks the object in a loop.
    bool walked{};
    std::vector<std::pair<ValueId, Point>> reads;
    std::vector<std::pair<ValueId, Point>> stores;
};

bool derives_pointer(const ManagedFunction& function, const hir::Module& hir,
                     const ManagedValue& value) {
    if (value.kind == ValueKind::IndexedAddress) return true;
    if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret)
        return false;
    const auto& dest = hir.type(value.type);
    const auto& source = hir.type(function.values[value.operands.front().value].type);
    return dest.kind == hir::Type::Kind::Pointer &&
           source.kind == hir::Type::Kind::Pointer &&
           dest.address_space == source.address_space;
}

// The slot that a pointer addresses, also one that a loop advances.
std::vector<std::optional<SlotId>> pointer_roots(const ManagedFunction& function,
                                                const hir::Module& hir) {
    constexpr auto open = UINT32_MAX, none = UINT32_MAX - 1U;
    std::vector<std::uint32_t> roots(function.values.size(), open);
    // Every value goes from open to a slot to none at most.
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& value : function.values) {
            auto root = none;
            if (value.kind == ValueKind::SlotAddress) root = value.slot->value;
            else if (derives_pointer(function, hir, value)) root = roots[value.operands.front().value];
            else if (value.kind == ValueKind::Phi && hir.type(value.type).kind == hir::Type::Kind::Pointer) {
                root = open;
                for (const auto& incoming : value.incoming) {
                    const auto from = roots[incoming.value.value];
                    if (from != open) root = root == open || root == from ? from : none;
                }
            }
            if (root == roots[value.id.value]) continue;
            roots[value.id.value] = root;
            changed = true;
        }
    }
    std::vector<std::optional<SlotId>> result(roots.size());
    for (std::size_t i = 0; i < roots.size(); ++i)
        if (roots[i] < none) result[i] = SlotId{roots[i]};
    return result;
}

bool ordinary_aggregate(const ManagedSlot& slot, const hir::Module& hir) {
    const auto& type = hir.type(slot.type);
    return slot.declared && !slot.distinct && !slot.physical_location &&
           !slot.is_volatile && !slot.source_parameter && !slot.provides_storage &&
           !slot.live_on_return && !slot.result &&
           (type.kind == hir::Type::Kind::Array || type.kind == hir::Type::Kind::Record);
}

std::vector<Aggregate> collect_uses(const ManagedFunction& function, const hir::Module& hir,
                                   const std::vector<std::optional<SlotId>>& roots) {
    std::vector<Aggregate> aggregates(function.slots.size());
    for (const auto& slot : function.slots)
        aggregates[slot.id.value].eligible = ordinary_aggregate(slot, hir);

    const auto reject = [&](ValueId id) {
        if (const auto root = roots[id.value]) aggregates[root->value].eligible = false;
    };
    const auto within_one = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Binary && value.binary >= BinaryOperation::Equal &&
               roots[value.operands[0].value] == roots[value.operands[1].value];
    };
    for (const auto& block : function.blocks) {
        for (std::size_t index = 0; index < block.values.size(); ++index) {
            const auto id = block.values[index];
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Phi)
                if (const auto root = roots[id.value]) aggregates[root->value].walked = true;
            if (const auto slot = value.slot) {
                if (value.kind == ValueKind::Load && !value.is_volatile_access)
                    aggregates[slot->value].reads.emplace_back(id, Point{block.id, index});
                else if (value.kind != ValueKind::SlotAddress &&
                         value.kind != ValueKind::LifetimeStart &&
                         value.kind != ValueKind::LifetimeEnd)
                    aggregates[slot->value].eligible = false;
            }
            for (std::size_t operand = 0; operand < value.operands.size(); ++operand) {
                const auto root = roots[value.operands[operand].value];
                if (!root || within_one(value)) continue;
                auto& aggregate = aggregates[root->value];
                if (operand != 0 || value.is_volatile_access) {
                    aggregate.eligible = false;
                } else if (value.kind == ValueKind::PointerLoad || value.kind == ValueKind::IndexedLoad) {
                    aggregate.reads.emplace_back(id, Point{block.id, index});
                    if (value.kind == ValueKind::IndexedLoad)
                        aggregate.indexed |= function.values[value.operands[1].value].kind !=
                            ValueKind::ConstantInteger;
                } else if (value.kind == ValueKind::PointerStore && value.aggregate_initializer_store) {
                    aggregate.stores.emplace_back(id, Point{block.id, index});
                } else if (!derives_pointer(function, hir, value)) {
                    aggregate.eligible = false;
                }
            }
            if (!roots[id.value])
                for (const auto& incoming : value.incoming) reject(incoming.value);
            for (const auto& argument : value.call_arguments) {
                if (argument.value) reject(*argument.value);
                if (argument.cell) aggregates[argument.cell->value].eligible = false;
            }
        }
        if (block.terminator.value) reject(*block.terminator.value);
    }
    return aggregates;
}

bool initialized_before_reads(const Aggregate& aggregate, const DominatorTree& dominators) {
    const auto last = aggregate.stores.back().second;
    return std::ranges::all_of(aggregate.stores, [&](const auto& store) {
        return store.second.block == last.block;
    }) && std::ranges::all_of(aggregate.reads, [&](const auto& read) {
        return read.second.block == last.block
            ? read.second.index > last.index
            : dominators.dominates(last.block, read.second.block);
    });
}

std::optional<data::AddressConstant> stored_address(const ManagedValue& value,
                                                    const hir::Module& hir,
                                                    const AccessAnalysis& access,
                                                    const ManagedFunction& function) {
    const auto address = access.decompose(value.id);
    if (address.base == MemoryAddress::Base::Object && !address.index &&
        !hir.object(hir::ObjectId{address.id}).is_thread_local)
        return data::AddressConstant{data::AddressKind::Object, hir::ObjectId{address.id},
                                     {}, {}, address.offset};
    if (address.base == MemoryAddress::Base::Value && !address.index) {
        const auto& root = function.values[address.id];
        if (root.kind == ValueKind::GlobalAddress && root.object &&
            !hir.object(*root.object).is_thread_local)
            return data::AddressConstant{data::AddressKind::Object, root.object,
                                         {}, {}, address.offset};
    }
    const auto* base = &value;
    while (base->kind == ValueKind::Cast && base->cast == CastOperation::Reinterpret)
        base = &function.values[base->operands.front().value];
    if (base->kind == ValueKind::FunctionAddress && base->callee)
        return data::AddressConstant{data::AddressKind::Function, {}, base->callee, {}, 0};
    return std::nullopt;
}

bool zero_splat(const ManagedFunction& function, const ManagedValue& value) {
    if (value.kind != ValueKind::Splat) return false;
    const auto& lane = function.values[value.operands.front().value];
    return (lane.kind == ValueKind::ConstantInteger || lane.kind == ValueKind::ConstantFloating) &&
           lane.integer == 0 && lane.integer_high == 0;
}

std::optional<data::Object> constant_image(const ManagedFunction& function,
                                           const ManagedSlot& slot,
                                           const Aggregate& aggregate,
                                           const hir::Module& hir,
                                           const data::Module& data,
                                           const AccessAnalysis& access,
                                           const Subtarget& subtarget,
                                           const CompilerOptions& options,
                                           unsigned copy_cost = 0) {
    const auto& target = subtarget.target();
    const auto size = hir::layout_size(hir, slot.type, target).value_or(0);
    if (!size || !std::in_range<unsigned>(size)) return std::nullopt;
    const auto scalar = std::max(1U, subtarget.integer_register_bits() / 8U);
    bool indexed = aggregate.indexed || aggregate.walked;
    for (const auto& [id, point] : aggregate.reads) {
        if (aggregate.walked) break;
        const auto address = access.access(function.values[id.value]);
        if (!address || address->address.base != MemoryAddress::Base::Slot ||
            address->address.id != slot.id.value) return std::nullopt;
        indexed |= address->address.index.has_value();
    }
    // Keep small fixed-index aggregates available for scalar promotion.
    if (!indexed && size <= 4 * scalar) return std::nullopt;

    std::uint64_t initialized_bytes = 0;
    for (const auto& store : aggregate.stores) {
        const auto& value = function.values[store.first.value];
        const auto type = function.values[value.operands[1].value].type;
        initialized_bytes += hir::natural_size(hir, type, target).value_or(0);
    }
    if (initialized_bytes < size) return std::nullopt;

    data::Object image{};
    image.location = slot.location;
    image.type = slot.type;
    image.initializer = data::InitializerKind::Aggregate;
    image.size = static_cast<unsigned>(size);
    image.alignment = std::max(slot.minimum_alignment,
        static_cast<unsigned>(hir::layout_alignment(hir, slot.type, target).value_or(1)));
    image.bytes.resize(image.size);
    image.read_only = true;
    image.invariant = true;
    std::vector<bool> written(image.size);
    unsigned instructions = 0;
    std::unordered_set<std::uint32_t> sources;
    for (const auto& [id, point] : aggregate.stores) {
        const auto& store = function.values[id.value];
        const auto at = access.frame_slot_access(store);
        if (!at || at->slot != slot.id) return std::nullopt;
        const auto& value = function.values[store.operands[1].value];
        const auto bytes = hir::natural_size(hir, value.type, target).value_or(0);
        const auto offset = static_cast<unsigned>(at->offset);
        for (auto i = offset; i < offset + bytes; ++i) {
            if (written[i]) return std::nullopt;
            written[i] = true;
        }
        const auto width = static_cast<unsigned>(bytes);
        const bool vector_zero = zero_splat(function, value);
        const bool literal = value.kind == ValueKind::ConstantInteger ||
                             value.kind == ValueKind::ConstantFloating;
        const bool is_zero = vector_zero || (literal && !value.integer && !value.integer_high);
        const auto alignment = std::max(1U, store.memory_alignment);
        const auto transfer = subtarget.memory_access_instructions(
            options, {width, alignment, true, vector_zero, is_zero});
        instructions += transfer ? transfer : (width + scalar - 1U) / scalar;
        const bool first_use = sources.insert(value.id.value).second;
        if (literal && bytes <= 16) {
            if (!is_zero && first_use)
                instructions += subtarget.integer_constant_materialization_cost(
                    {8U * width, value.integer, value.integer_high, false});
            for (unsigned i = 0; i < width; ++i) {
                const auto shift = data.byte_order == ByteOrder::Little ? i : width - 1U - i;
                const auto word = shift >= 8 ? value.integer_high : value.integer;
                image.bytes[offset + i] = static_cast<unsigned char>((word >> ((shift % 8) * 8U)) & 255U);
            }
        } else if (!vector_zero) {
            const auto address = stored_address(value, hir, access, function);
            if (!address || width != data.address_bits / 8 || (width != 4 && width != 8) ||
                (options.position_independent && subtarget.object_format() != ObjectFormat::Elf))
                return std::nullopt;
            image.relocations.push_back({offset, width, *address});
            if (first_use) instructions += 2;
        }
    }
    // Symbol materialization plus one issue slot of margin for read-only data
    // traffic. Indexed addressing and the reads themselves exist in both forms.
    const auto setup = (options.position_independent ? 3U : 2U) + copy_cost;
    if (instructions <= setup + 1 || !std::ranges::all_of(written, [](bool b) { return b; }))
        return std::nullopt;
    const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                           options.optimize_for == OptimizationGoal::MinimumSize;
    if (size_goal && size > std::uint64_t{instructions - setup} *
                               target.cost_model.inline_instruction_bytes)
        return std::nullopt;
    std::ranges::sort(image.relocations, {}, &data::Relocation::offset);
    return image;
}

// KIND keeps the names of the two passes apart: slots are renumbered between them.
hir::ObjectId add_image(hir::Module& hir, data::Module& data, std::string_view kind,
                        const ManagedFunction& function, SlotId slot,
                        data::Object image) {
    const hir::ObjectId id{static_cast<std::uint32_t>(hir.objects.size())};
    const auto& owner = hir.function(function.source);
    hir::Object entity{};
    entity.id = id;
    entity.location = image.location;
    entity.source_unit = owner.source_unit;
    entity.unit_index = owner.unit_index;
    entity.link_symbol = ".Lcross." + std::string(kind) + '.' + owner.link_symbol + '.' + std::to_string(slot.value);
    entity.linkage = Linkage::Static;
    entity.type = image.type;
    entity.minimum_alignment = image.alignment;
    entity.literal = true;
    image.source = id;
    for (const auto& relocation : image.relocations)
        if (relocation.address.object) hir.objects[relocation.address.object->value].managed_only = false;
    hir.objects.push_back(std::move(entity));
    hir.index_names();
    data.object_indices.emplace(id.value, data.objects.size());
    data.objects.push_back(std::move(image));
    return id;
}

} // namespace

// A local whose address reaches a call still needs its own storage.
// Replace a chain of constant initializer stores with a private image
// and a copy, before the ordinary memory expansion and loop passes.
void copy_initializer_images(ManagedFunction& function, hir::Module& hir,
                             data::Module& data, const Subtarget& subtarget,
                             const CompilerOptions& options) {
    const auto limit = straight_unit_limit(options);
    if (std::ranges::count_if(function.values, &ManagedValue::aggregate_initializer_store) <= limit)
        return;
    if (options.tree_ccp)
        (void)fold_constants(function, hir, options.floating_environment, subtarget.nan_encoding());
    const AccessAnalysis access(function, hir, subtarget.target());
    std::vector<Aggregate> groups(function.slots.size());
    for (const auto& block : function.blocks) {
        for (auto id : block.values) {
            const auto& v = function.values[id.value];
            if (!v.aggregate_initializer_store || v.kind != ValueKind::PointerStore ||
                v.is_volatile_access || v.bit_field_region || v.lane_access) continue;
            const auto at = access.frame_slot_access(v);
            if (!at || !access.escaped(at->slot)) continue;
            auto& group = groups[at->slot.value];
            if (group.stores.empty()) group.eligible = ordinary_aggregate(function.slots[at->slot.value], hir);
            else if (group.stores.back().second.block != block.id ||
                     function.values[group.stores.back().first.value].effect_output != v.effect_input)
                group.eligible = false;
            group.stores.emplace_back(id, Point{block.id, 0});
        }
    }
    std::unordered_set<std::uint32_t> removed;
    for (const auto& slot : function.slots) {
        const auto& group = groups[slot.id.value];
        if (!group.eligible || group.stores.size() <= limit) continue;
        // Budget a loop and one scalar tail as well as address setup.
        auto image = constant_image(function, slot, group, hir, data, access, subtarget, options, 2 * limit);
        if (!image || !image->relocations.empty()) continue;
        const auto size = image->size;
        const auto object = add_image(hir, data, "initializer", function, slot.id, std::move(*image));
        const auto [first, point] = group.stores.front();
        auto& ids = function.blocks[point.block.value].values;
        const auto old_size = std::ssize(ids);
        detail::LoopBuilder builder{function, hir, slot.location};
        const auto pointer = hir.pointer_to(slot.type);
        ManagedValue dest;
        dest.kind = ValueKind::SlotAddress;
        dest.type = pointer;
        dest.slot = slot.id;
        const auto to = builder.append(point.block, std::move(dest));
        ManagedValue src;
        src.kind = ValueKind::GlobalAddress;
        src.type = pointer;
        src.object = object;
        const auto from = builder.append(point.block, std::move(src));
        const auto count = builder.constant(point.block, *hir.builtin(BuiltinType::Uptr), size);
        std::rotate(std::ranges::find(ids, first), ids.begin() + old_size, ids.end());
        auto& copy = function.values[first.value];
        copy.kind = ValueKind::Intrinsic;
        copy.intrinsic = IntrinsicOperation::Memcpy;
        copy.operands = {to, from, count};
        copy.aggregate_initializer_store = false;
        copy.type_classes = 0;
        copy.memory_alignment = 0;
        for (const auto& [id, position] : group.stores)
            if (id != first) removed.insert(id.value);
    }
    remove_effectful_values(function, removed);
}

bool share_immutable_aggregate_slots(ManagedFunction& function, hir::Module& hir,
                                     data::Module& data, const Subtarget& subtarget,
                                     const CompilerOptions& options) {
    if (std::ranges::none_of(function.values, &ManagedValue::aggregate_initializer_store))
        return false;
    const auto roots = pointer_roots(function, hir);
    const auto aggregates = collect_uses(function, hir, roots);
    const DominatorTree dominators(function);
    const AccessAnalysis access(function, hir, subtarget.target());
    std::vector<std::optional<hir::ObjectId>> objects(function.slots.size());
    std::unordered_set<std::uint32_t> removed;
    for (const auto& slot : function.slots) {
        const auto& aggregate = aggregates[slot.id.value];
        if (!aggregate.eligible || aggregate.reads.empty() || aggregate.stores.empty() ||
            !initialized_before_reads(aggregate, dominators))
            continue;
        auto image = constant_image(function, slot, aggregate, hir, data, access, subtarget, options);
        if (!image) continue;
        objects[slot.id.value] = add_image(hir, data, "aggregate", function, slot.id, std::move(*image));
        for (const auto& store : aggregate.stores) removed.insert(store.first.value);
    }
    if (removed.empty()) return false;
    for (auto& value : function.values) {
        if (!value.slot) continue;
        const auto object = objects[value.slot->value];
        if (!object) continue;
        if (value.kind == ValueKind::SlotAddress || value.kind == ValueKind::Load) {
            value.kind = value.kind == ValueKind::SlotAddress
                ? ValueKind::GlobalAddress : ValueKind::GlobalLoad;
            value.object = object;
            value.slot.reset();
        }
    }
    for (auto& variable : function.debug_variables)
        if (variable.slot) variable.constant_storage = objects[variable.slot->value];
    remove_effectful_values(function, removed);
    return true;
}

void share_immutable_aggregates(ManagedModule& module, hir::Module& hir_module,
                                data::Module& data_module, const Subtarget& subtarget,
                                const CompilerOptions& options) {
    if (!options.tree_sra || !options.tree_dce) return;
    if (options.emit != EmitKind::Assembly && options.emit != EmitKind::Object &&
        options.emit != EmitKind::Link) return;
    for (auto& function : module.functions)
        if (share_immutable_aggregate_slots(function, hir_module, data_module,
                                            subtarget, options))
            eliminate_dead_values(function, hir_module, options.floating_environment);
}

} // namespace cross::mir
