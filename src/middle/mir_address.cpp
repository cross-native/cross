// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_address.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_slots.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

using ScaledIndices =
    std::vector<std::tuple<std::uint32_t, std::optional<CastOperation>, std::uint64_t>>;

// Lowering an index to address width can emit the same cast on both edges
// before value numbering has a single definition for it.
bool is_address_index_cast(const ManagedFunction& function,
                           const hir::Module& module, const ManagedValue& index) {
    return index.kind == ValueKind::Cast && index.operands.size() == 1 &&
           (index.cast == CastOperation::SignExtend ||
            index.cast == CastOperation::ZeroExtend ||
            index.cast == CastOperation::Truncate) &&
           integer_type(module, function.values[index.operands.front().value].type);
}

// Compare byte displacements independently of the record path. Constant-only
// users stop at a variable index and retain the indexed address as their base.
std::optional<std::pair<ValueId, UInt128>> constant_address_offset(
    const ManagedFunction& function, const hir::Module& module,
    const TargetInfo& target, ValueId id, ScaledIndices* indices) {
    const auto& result = module.type(function.values[id.value].type);
    if (result.kind != hir::Type::Kind::Pointer) return std::nullopt;
    const auto bits = type_bits(module, function.values[id.value].type);
    UInt128 offset;
    for (;;) {
        const auto& address = function.values[id.value];
        if (address.kind == ValueKind::Cast &&
            address.cast == CastOperation::Reinterpret &&
            address.operands.size() == 1) {
            const auto& source = module.type(function.values[address.operands[0].value].type);
            if (source.kind == hir::Type::Kind::Pointer &&
                source.address_space == result.address_space &&
                type_bits(module, function.values[address.operands[0].value].type) == bits) {
                id = address.operands[0];
                continue;
            }
        }
        if (address.kind != ValueKind::IndexedAddress || address.operands.size() != 2)
            return std::pair{id, mask_to(offset, bits)};
        const auto& pointer = module.type(address.type);
        const auto base = address.operands[0];
        const auto& base_type = module.type(function.values[base.value].type);
        if (!pointer.pointee || base_type.address_space != result.address_space)
            return std::pair{id, mask_to(offset, bits)};
        const auto index_id = address.operands[1];
        const auto index = folded_integer_constant(function, module, index_id);
        if (!index && !indices) return std::pair{id, mask_to(offset, bits)};

        const auto scale = storage_size(module, *pointer.pointee, target);
        if (index) {
            offset = add(offset, multiply(*index, UInt128{scale}));
        } else {
            const auto& term = function.values[index_id.value];
            if (is_address_index_cast(function, module, term)) {
                indices->emplace_back(term.operands.front().value, term.cast, scale);
            } else {
                indices->emplace_back(index_id.value, std::nullopt, scale);
            }
        }
        id = base;
    }
}

} // namespace

std::optional<std::pair<ValueId, UInt128>> constant_address_offset(
    const ManagedFunction& function, const hir::Module& module,
    const TargetInfo& target, ValueId id) {
    return constant_address_offset(function, module, target, id, nullptr);
}

// An integer plus a constant that only loads and stores read as an address
// becomes a step of a byte pointer, which they take as a displacement from
// a shared base. Registers as wide as an address wrap as it does. The base
// stays a conversion of the integer, which may address any object.
void step_integer_addresses(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                            const BytePointers& byte_pointers, const UseLists& uses) {
    const auto bits = subtarget.integer_register_bits();
    const auto pointer = [&](hir::TypeId type) {
        return pointer_type(module, type) && !module.type(type).address_space && type_bits(module, type) == bits;
    };
    const auto view = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret && pointer(value.type);
    };
    const auto accessed = [&](const auto& self, ValueId id) -> bool {
        return std::ranges::all_of(uses.uses(id), [&](const ValueUse& use) {
            if (!use.user || use.kind != UseKind::Operand) return false;
            const auto& user = function.values[use.user->value];
            if (user.kind == ValueKind::MachineInstruction) return true;
            return !use.index && (user.kind == ValueKind::PointerLoad || user.kind == ValueKind::PointerStore ||
                                  ((user.kind == ValueKind::IndexedAddress || view(user)) && self(self, user.id)));
        });
    };
    for (auto& block : function.blocks) {
        for (const auto id : std::exchange(block.values, {})) {
            block.values.push_back(id);
            const auto sum = function.values[id.value];
            if (sum.kind != ValueKind::Binary || type_bits(module, sum.type) != bits ||
                (sum.binary != BinaryOperation::Add && sum.binary != BinaryOperation::Subtract)) continue;
            const auto offset = folded_integer_constant(function, module, sum.operands[1]);
            const auto readers = uses.uses(id);
            if (!offset || readers.empty() || !std::ranges::all_of(readers, [&](const ValueUse& use) {
                    return use.user && view(function.values[use.user->value]) && accessed(accessed, *use.user);
                })) continue;
            const auto add = [&](ValueKind kind, hir::TypeId type, std::vector<ValueId> operands) {
                ManagedValue value;
                value.kind = kind;
                value.type = type;
                value.operands = std::move(operands);
                value.location = sum.location;
                value.inline_site = sum.inline_site;
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                block.values.push_back(value.id);
                function.values.push_back(std::move(value));
                return block.values.back();
            };
            const auto byte = byte_pointers.at(0);
            const auto base = add(ValueKind::Cast, byte, {sum.operands[0]});
            function.values[base.value].cast = CastOperation::Reinterpret;
            const auto index = add(ValueKind::ConstantInteger, sum.type, {});
            function.values[index.value].integer =
                mask_to(sum.binary == BinaryOperation::Add ? *offset : negate(*offset), bits).low;
            const auto step = add(ValueKind::IndexedAddress, byte, {base, index});
            for (const auto& use : readers) function.values[use.user->value].operands = {step};
        }
    }
}

std::vector<std::uint32_t> address_use_counts(const ManagedFunction& function) {
    std::vector<std::uint32_t> uses(function.values.size());
    for (const auto& value : function.values) {
        for (const auto input : value.operands) ++uses[input.value];
        for (const auto& incoming : value.incoming) ++uses[incoming.value.value];
    }
    return uses;
}

std::optional<ObjectOffset> object_offset(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, ValueId id, const std::vector<std::uint32_t>& uses) {
    const auto& target = subtarget.target();
    const auto& value = function.values[id.value];
    std::uint64_t bytes = 0;
    if (value.kind == ValueKind::IndexedLoad) {
        if (module.type(value.type).kind == hir::Type::Kind::Vector) return {};
        const auto index = folded_integer_constant(function, module, value.operands[1]);
        if (!index) return {};
        bytes = index->low * storage_size(module, value.type, target);
        id = value.operands[0];
        if (uses[id.value] > 1) return {};
    }
    // Keep shared bases available for indexed accesses, including
    // vector lane pairs. Rebuilding each symbol reference separately
    // can lose a combined access or duplicate the high part.
    const auto* current = &function.values[id.value];
    while (current->kind == ValueKind::Cast || current->kind == ValueKind::IndexedAddress) {
        current = &function.values[current->operands.front().value];
        if (uses[current->id.value] > 1) return {};
    }
    const auto bits = module.address_bits;
    if ((bits != 32 && bits != 64) || type_bits(module, function.values[id.value].type) != bits)
        return {};
    auto path = constant_address_offset(function, module, target, id);
    if (!path) return {};
    bytes += path->second.low;
    // Only interpret integer arithmetic as a byte displacement at a
    // conversion back to the same pointer representation.
    const auto& root = function.values[path->first.value];
    if (root.kind == ValueKind::Cast && root.cast == CastOperation::Reinterpret) {
        auto base = root.operands.front();
        const auto& sum = function.values[base.value];
        if (type_bits(module, sum.type) != bits) return {};
        if (sum.kind == ValueKind::Binary &&
            (sum.binary == BinaryOperation::Add || sum.binary == BinaryOperation::Subtract)) {
            base = sum.operands[0];
            auto offset = folded_integer_constant(function, module, sum.operands[1]);
            if (!offset && sum.binary == BinaryOperation::Add) {
                base = sum.operands[1];
                offset = folded_integer_constant(function, module, sum.operands[0]);
            }
            if (!offset) return {};
            bytes += sum.binary == BinaryOperation::Subtract ? -offset->low : offset->low;
        }
        const auto& cast = function.values[base.value];
        if (cast.kind != ValueKind::Cast || cast.cast != CastOperation::Reinterpret) return {};
        const auto pointer = cast.operands.front();
        const auto type = function.values[pointer.value].type;
        if (module.type(type).address_space != module.type(root.type).address_space ||
            type_bits(module, type) != bits) return {};
        path = constant_address_offset(function, module, target, pointer);
        if (!path) return {};
        bytes += path->second.low;
    }
    const auto& global = function.values[path->first.value];
    if (global.kind != ValueKind::GlobalAddress) return {};
    const auto& object = module.object(*global.object);
    if (object.is_thread_local || object.fixed_address) return {};
    const auto offset = bits == 32 ? static_cast<std::int32_t>(bytes) : static_cast<std::int64_t>(bytes);
    if (!offset || !std::in_range<std::int32_t>(offset)) return {};
    return ObjectOffset{*global.object, offset};
}

namespace {

// Drop obsolete address paths before CFG cleanup. Other dead computations
// keep the ordinary DCE position in the pipeline.
void remove_dead_address_values(ManagedFunction& function,
                                const hir::Module& module) {
    const UseLists uses(function);
    std::vector<std::size_t> counts(function.values.size());
    std::vector<ValueId> pending;
    const auto removable = [&](ValueId id) {
        const auto& value = function.values[id.value];
        return value.kind == ValueKind::ConstantInteger ||
               value.kind == ValueKind::GlobalAddress ||
               value.kind == ValueKind::SlotAddress ||
               value.kind == ValueKind::IndexedAddress ||
               (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                pointer_type(module, value.type) &&
                pointer_type(module, function.values[value.operands.front().value].type));
    };
    for (const auto& value : function.values) {
        counts[value.id.value] = uses.uses(value.id).size();
        if (counts[value.id.value] == 0 && removable(value.id)) pending.push_back(value.id);
    }
    std::unordered_set<std::uint32_t> removed;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        removed.insert(id.value);
        const auto& value = function.values[id.value];
        for (const auto operand : value.operands) {
            if (--counts[operand.value] != 0) continue;
            const bool index_cast = value.kind == ValueKind::IndexedAddress &&
                operand == value.operands[1] &&
                is_address_index_cast(function, module, function.values[operand.value]);
            if (removable(operand) || index_cast) pending.push_back(operand);
        }
    }
    remove_replaced_values(function, removed);
}

// Fold merges whose inputs have the same address and type. A new PHI
// address belongs in its own block, after the remaining PHIs.
bool fold_address_merges(ManagedFunction& function,
                         const hir::Module& module, const TargetInfo& target,
                         const BytePointers& byte_pointers, bool removes_dead) {
    std::vector<std::pair<BlockId, ValueId>> candidates;
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if ((value.kind == ValueKind::Phi || value.kind == ValueKind::Select) &&
                pointer_type(module, value.type)) {
                candidates.emplace_back(block.id, id);
            }
        }
    }
    if (candidates.empty()) return false;

    const DominatorTree dominators(function);
    const auto reachable = mir_reachable_blocks(function);
    std::vector<BlockId> definitions(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) definitions[id.value] = block.id;
    }
    const auto dominates_block = [&](ValueId id, BlockId block) {
        return definitions[id.value] == block
            ? function.values[id.value].kind == ValueKind::Phi
            : dominators.dominates(definitions[id.value], block);
    };
    const auto same_root = [&](ValueId first, ValueId second) {
        if (first == second) return true;
        const auto& left = function.values[first.value];
        const auto& right = function.values[second.value];
        if (left.kind != right.kind || left.type != right.type) return false;
        return (left.kind == ValueKind::GlobalAddress && left.object == right.object) ||
               (left.kind == ValueKind::SlotAddress && left.slot == right.slot);
    };
    std::vector<std::size_t> use_counts(function.values.size());
    if (removes_dead) {
        const UseLists uses(function);
        for (const auto& value : function.values)
            use_counts[value.id.value] = uses.uses(value.id).size();
    }
    // A replay replaces the work on the incoming edges only if those
    // computations die. Count the uses within the paths, including shared
    // steps, and stop at values already available at the join.
    const auto paths_die = [&](BlockId block, const std::vector<ValueId>& inputs) {
        std::unordered_map<std::uint32_t, std::size_t> path_uses;
        std::vector<ValueId> pending;
        const auto count = [&](ValueId value) {
            if (dominates_block(value, block)) return;
            auto [entry, inserted] = path_uses.try_emplace(value.value, 0);
            ++entry->second;
            if (inserted) pending.push_back(value);
        };
        for (const auto input : inputs) count(input);
        while (!pending.empty()) {
            const auto step = pending.back();
            pending.pop_back();
            const auto& value = function.values[step.value];
            for (const auto operand : value.operands) count(operand);
        }
        return std::all_of(path_uses.begin(), path_uses.end(), [&](const auto& entry) {
            return use_counts[entry.first] == entry.second;
        });
    };
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed;
    bool changed;
    do {
        changed = false;
        for (const auto& [block, id] : candidates) {
            if (!reachable[block.value] || removed.contains(id.value)) continue;
            const auto source = function.values[id.value];
            std::vector<ValueId> inputs;
            if (source.kind == ValueKind::Select) {
                inputs = {source.operands[1], source.operands[2]};
            } else {
                for (const auto& incoming : source.incoming) {
                    if (incoming.value != id) inputs.push_back(incoming.value);
                }
            }
            if (inputs.empty() || std::any_of(inputs.begin(), inputs.end(), [&](ValueId input) {
                    return removed.contains(input.value);
                })) continue;
            const auto matching_address = [&](ScaledIndices* indices)
                -> std::optional<std::pair<ValueId, UInt128>> {
                const auto address = constant_address_offset(
                    function, module, target, inputs.front(), indices);
                if (!address || address->first == id || removed.contains(address->first.value))
                    return std::nullopt;
                if (indices) std::sort(indices->begin(), indices->end());
                for (auto it = inputs.begin() + 1; it != inputs.end(); ++it) {
                    ScaledIndices other_indices;
                    const auto other = constant_address_offset(
                        function, module, target, *it, indices ? &other_indices : nullptr);
                    if (!other || removed.contains(other->first.value) ||
                        other->second != address->second || !same_root(address->first, other->first))
                        return std::nullopt;
                    if (indices) {
                        std::sort(other_indices.begin(), other_indices.end());
                        if (*indices != other_indices) return std::nullopt;
                    }
                }
                return address;
            };
            // Preserve the constant-offset rewrite when the indexed base
            // already agrees, including the existing materialization policy.
            auto address = matching_address(nullptr);
            const bool compare_indices = !address;
            if (compare_indices) {
                ScaledIndices indices;
                address = matching_address(&indices);
                if (!address) continue;
            }
            const auto [base, offset] = *address;

            auto kept = inputs.front();
            if (source.kind == ValueKind::Phi) {
                const auto existing = std::find_if(inputs.begin(), inputs.end(), [&](ValueId input) {
                    return dominates_block(input, block);
                });
                if (existing != inputs.end()) {
                    kept = *existing;
                } else {
                    const auto& root = function.values[base.value];
                    const bool available = dominates_block(base, block);
                    if (!available && root.kind != ValueKind::GlobalAddress &&
                        root.kind != ValueKind::SlotAddress) continue;
                    // Rebuild the chosen indexed path only from values available
                    // at the join. The comparison's sorted indices are never
                    // used to change the path or the merged pointer type.
                    std::vector<ValueId> path;
                    if (compare_indices) {
                        // Keep common machine tails available when every
                        // incoming block has its own effects.
                        const bool effectful_edges = std::all_of(
                            source.incoming.begin(), source.incoming.end(),
                            [&](const PhiIncoming& incoming) {
                                const auto& pred = function.blocks[incoming.predecessor.value];
                                return pred.terminator.effect != pred.effect;
                            });
                        if (!removes_dead || effectful_edges || !paths_die(block, inputs))
                            continue;
                        for (auto step = kept; step != base && !dominates_block(step, block);) {
                            path.push_back(step);
                            step = function.values[step.value].operands[0];
                        }
                        if (std::any_of(path.begin(), path.end(), [&](ValueId step_id) {
                                const auto& step = function.values[step_id.value];
                                if (step.kind != ValueKind::IndexedAddress) return false;
                                const auto index = step.operands[1];
                                if (dominates_block(index, block) ||
                                    folded_integer_constant(function, module, index)) return false;
                                const auto& cast = function.values[index.value];
                                return !is_address_index_cast(function, module, cast) ||
                                       !dominates_block(cast.operands.front(), block);
                            })) continue;
                    }

                    std::vector<ValueId> added;
                    const auto append = [&](ManagedValue value) {
                        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                        value.location = source.location;
                        value.inline_site = source.inline_site;
                        // A common address is rebuilt at the join, before
                        // the statement that first uses it.
                        value.location.moved = true;
                        added.push_back(value.id);
                        definitions.push_back(block);
                        use_counts.push_back(0);
                        if (removes_dead) {
                            for (const auto operand : value.operands)
                                ++use_counts[replacements.resolve(operand).value];
                        }
                        function.values.push_back(std::move(value));
                        return added.back();
                    };
                    if (!path.empty()) {
                        auto origin = function.values[path.back().value].operands[0];
                        if (!dominates_block(origin, block)) origin = append(root);
                        for (auto step_id = path.rbegin(); step_id != path.rend(); ++step_id) {
                            auto step = function.values[step_id->value];
                            step.operands[0] = origin;
                            if (step.kind == ValueKind::IndexedAddress &&
                                !dominates_block(step.operands[1], block)) {
                                const auto index_id = step.operands[1];
                                auto index = function.values[index_id.value];
                                if (const auto bits = folded_integer_constant(function, module, index_id)) {
                                    index.kind = ValueKind::ConstantInteger;
                                    index.integer = bits->low;
                                    index.integer_high = bits->high;
                                    index.operands.clear();
                                }
                                step.operands[1] = append(std::move(index));
                            }
                            origin = append(std::move(step));
                        }
                        kept = origin;
                    } else {
                        kept = available ? base : append(root);
                    }
                    if (path.empty() &&
                        (offset != UInt128{} || function.values[kept.value].type != source.type)) {
                        const auto byte_type = byte_pointers.at(module.type(source.type).address_space);
                        ManagedValue cast;
                        cast.kind = ValueKind::Cast;
                        cast.cast = CastOperation::Reinterpret;
                        cast.type = byte_type;
                        cast.operands = {kept};
                        const auto bytes = append(cast);
                        ManagedValue index;
                        index.kind = ValueKind::ConstantInteger;
                        index.type = *module.builtin(BuiltinType::Iptr);
                        index.integer = offset.low;
                        index.integer_high = offset.high;
                        const auto displacement = append(index);
                        ManagedValue indexed;
                        indexed.kind = ValueKind::IndexedAddress;
                        indexed.type = byte_type;
                        indexed.operands = {bytes, displacement};
                        const auto address_id = append(indexed);
                        cast.type = source.type;
                        cast.operands = {address_id};
                        kept = append(cast);
                    }
                    auto& values = function.blocks[block.value].values;
                    const auto where = std::find_if(values.begin(), values.end(), [&](ValueId value) {
                        return function.values[value.value].kind != ValueKind::Phi;
                    });
                    values.insert(where, added.begin(), added.end());
                }
            }
            if (removes_dead) {
                for (const auto operand : source.operands)
                    --use_counts[replacements.resolve(operand).value];
                for (const auto& incoming : source.incoming)
                    --use_counts[replacements.resolve(incoming.value).value];
                use_counts[kept.value] += use_counts[id.value];
                use_counts[id.value] = 0;
            }
            replacements.add(id, kept);
            removed.insert(id.value);
            changed = true;
        }
        // Revisit enclosing merges after their inputs and address paths see
        // this round's replacements, including nested diamonds and loops.
        replacements.apply(function);
    } while (changed);
    remove_replaced_values(function, removed);
    return !removed.empty();
}

// The operation of an integer type of its width that computes the same bits
// for signed and unsigned operands, or the empty string. Narrower integers
// than an address keep their types, whose signedness decides how an index is
// widened.
std::string modular_expression_key(const ManagedFunction& function, const hir::Module& hir_module,
                                   const ManagedValue& value) {
    if (value.kind != ValueKind::Binary || !integer_type(hir_module, value.type)) return {};
    switch (value.binary) {
    case BinaryOperation::Add:
    case BinaryOperation::Subtract:
    case BinaryOperation::Multiply:
    case BinaryOperation::BitAnd:
    case BinaryOperation::BitOr:
    case BinaryOperation::BitXor: break;
    default: return {};
    }
    const auto bits = type_bits(hir_module, value.type);
    if (bits < hir_module.address_bits || bits > 64) return {};
    auto result = "m" + std::to_string(bits) + ':' + std::to_string(static_cast<unsigned>(value.binary));
    for (auto operand : value.operands) {
        const auto* source = &function.values[operand.value];
        while (source->kind == ValueKind::Cast && source->cast == CastOperation::Reinterpret &&
               integer_type(hir_module, function.values[source->operands.front().value].type)) {
            operand = source->operands.front();
            source = &function.values[operand.value];
        }
        if (source->kind == ValueKind::ConstantInteger)
            result += ":c" + std::to_string(mask_to(UInt128{source->integer, source->integer_high}, bits).low);
        else
            result += ':' + std::to_string(operand.value);
    }
    return result;
}

// Operands that are constants count by their value, as one constant in each
// block that uses it is the same operand everywhere.
void append_operand_keys(std::string& result, const ManagedFunction& function,
                         const ManagedValue& value) {
    for (const auto operand : value.operands) {
        const auto& source = function.values[operand.value];
        if (source.kind == ValueKind::ConstantInteger ||
            source.kind == ValueKind::ConstantFloating) {
            result += ":c" + std::to_string(static_cast<unsigned>(source.kind)) +
                      '.' + std::to_string(source.type.value) + '.' +
                      std::to_string(source.integer) + '.' +
                      std::to_string(source.integer_high);
        } else {
            result += ':' + std::to_string(operand.value);
        }
    }
}

} // namespace

std::optional<std::string> redundant_expression_key(
    const ManagedFunction& function, const hir::Module& hir_module, const ManagedValue& value) {
    if (auto key = modular_expression_key(function, hir_module, value); !key.empty()) return key;
    std::string result = std::to_string(static_cast<unsigned>(value.kind)) +
                         ':' + std::to_string(value.type.value);
    switch (value.kind) {
    case ValueKind::ConstantInteger:
    case ValueKind::ConstantFloating:
        result += ':' + std::to_string(value.integer) + ':' +
                  std::to_string(value.integer_high);
        return result;
    case ValueKind::LabelAddress:
        if (!value.label) return std::nullopt;
        result += ':' + std::to_string(value.label->value);
        return result;
    case ValueKind::SlotAddress:
        if (!value.slot) return std::nullopt;
        result += ':' + std::to_string(value.slot->value);
        return result;
    case ValueKind::GlobalAddress:
        if (!value.object) return std::nullopt;
        result += ':' + std::to_string(value.object->value);
        return result;
    case ValueKind::Unary:
        result += ':' + std::to_string(static_cast<unsigned>(value.unary));
        break;
    case ValueKind::Binary:
        result += ':' + std::to_string(static_cast<unsigned>(value.binary));
        break;
    case ValueKind::Cast:
        result += ':' + std::to_string(static_cast<unsigned>(value.cast));
        break;
    case ValueKind::Select:
    case ValueKind::IndexedAddress:
    case ValueKind::Splat:
    case ValueKind::ExtractElement:
    case ValueKind::InsertElement:
        break;
    case ValueKind::Intrinsic:
        if (!floating_intrinsic_operation(value.intrinsic) &&
            !bit_intrinsic_operation(value.intrinsic)) return std::nullopt;
        result += ':' + std::to_string(static_cast<unsigned>(value.intrinsic));
        break;
    case ValueKind::MachineInstruction:
        if (is_effectful_value(value)) return std::nullopt;
        // Sharing a result formed from a fixed zero input can keep it live
        // across a write to its only available register in a naked body.
        if (value.integer && hir_module.function(function.source).naked) return std::nullopt;
        result += ':' + std::to_string(value.instruction_form.value) + ':' + std::to_string(value.integer);
        break;
    default: return std::nullopt;
    }
    append_operand_keys(result, function, value);
    return result;
}

// A constant that the target materializes in one operation, and an address
// a constant displacement from its base, are shared only within their
// block: each use absorbs them for free, while a shared value would occupy a
// register.
bool shared_across_blocks(const ManagedFunction& function, const hir::Module& hir_module,
                          const Subtarget& subtarget, const ManagedValue& value) {
    const auto bits = type_bits(hir_module, value.type);
    // Only the pieces of an integer that spans registers are computed.
    if (integer_type(hir_module, value.type) && bits > subtarget.selected_integer_bits()) return false;
    if (value.kind == ValueKind::ConstantInteger) {
        return subtarget.integer_constant_materialization_cost(
                   {bits, value.integer, value.integer_high,
                    signed_type(hir_module, value.type)}) > 1;
    }
    if (value.kind == ValueKind::ConstantFloating) {
        return (bits == 32 || bits == 64) && !floating_zero(value, bits);
    }
    return value.kind != ValueKind::IndexedAddress ||
           function.values[value.operands[1].value].kind !=
               ValueKind::ConstantInteger;
}

// Value numbering reuses a dominating expression or joins results available
// on every predecessor after PHI translation. shared_across_blocks keeps
// rematerialized values local. Operations that may trap stay in place.
void eliminate_fully_redundant_expressions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const BytePointers& byte_pointers, const GroupEffects* call_effects) {
    const auto& environment = options.floating_environment;
    std::vector<ValueId> calls;
    const auto shared = [&](const ManagedValue& value) {
        return shared_across_blocks(function, hir_module, subtarget, value);
    };
    const DominatorTree dominators(function);
    const UseLists uses(function);
    std::vector<std::optional<BlockId>> owner;
    for (const auto& value : function.values)
        owner.push_back(uses.definition_block(value.id));
    std::unordered_set<std::uint32_t> removed;
    ValueReplacements replacements;
    // Reuses the earlier `from` for the equal value `id`. An unsigned result
    // serves signed uses, but a signed one promises that it did not overflow.
    const auto reuse = [&](ValueId id, ValueId from) {
        auto& value = function.values[id.value];
        const auto& earlier = function.values[from.value];
        if (earlier.type == value.type) {
            replacements.add(id, from);
            removed.insert(id.value);
            return true;
        }
        if (!unsigned_integer_type(hir_module, earlier.type) && !options.wrapv) return false;
        value.kind = ValueKind::Cast;
        value.cast = CastOperation::Reinterpret;
        value.operands = {from};
        return true;
    };
    std::unordered_map<std::string, std::vector<ValueId>> available;
    // Keep definitions after leaving their dominator scope so a join can
    // find an expression on each edge. Search at most 64 definitions and
    // edges per expression; larger joins retain the dominating-only rule.
    std::unordered_map<std::string, std::vector<ValueId>> definitions;
    std::vector<BlockId> order;
    std::vector<bool> visited(function.blocks.size());
    std::vector<std::pair<BlockId, std::size_t>> walk{{function.entry, 0}};
    visited[function.entry.value] = true;
    while (!walk.empty()) {
        auto& [block, next] = walk.back();
        const auto& successors = function.blocks[block.value].terminator.successors;
        if (next == successors.size()) {
            order.push_back(block);
            walk.pop_back();
        } else {
            const auto successor = successors[next++];
            if (visited[successor.value]) continue;
            visited[successor.value] = true;
            walk.push_back({successor, 0});
        }
    }
    std::reverse(order.begin(), order.end());
    std::vector<std::size_t> rank(function.blocks.size());
    for (std::size_t index = 0; index < order.size(); ++index)
        rank[order[index].value] = index;
    std::vector<std::vector<std::string>> scopes;
    std::vector<std::pair<BlockId, bool>> pending{{function.entry, false}};
    while (!pending.empty()) {
        const auto [block_id, leaving] = pending.back();
        pending.pop_back();
        if (leaving) {
            for (const auto& key : scopes.back()) {
                auto& stack = available.at(key);
                stack.pop_back();
                if (stack.empty()) available.erase(key);
            }
            scopes.pop_back();
            continue;
        }
        pending.push_back({block_id, true});
        scopes.emplace_back();
        std::unordered_map<std::string, ValueId> local;
        const auto phi_key = [&](const ManagedValue& phi) {
            std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
            for (const auto& edge : phi.incoming)
                edges.emplace_back(edge.predecessor.value,
                                   replacements.resolve(edge.value).value);
            std::sort(edges.begin(), edges.end());
            return std::pair{phi.type.value, std::move(edges)};
        };
        std::map<decltype(phi_key(ManagedValue{})), ValueId> joined;
        for (const auto id : function.blocks[block_id.value].values) {
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Phi) continue;
            const auto [found, inserted] = joined.emplace(phi_key(value), id);
            if (inserted) continue;
            replacements.add(id, found->second);
            removed.insert(id.value);
        }
        std::vector<ValueId> phis;
        for (const auto id : function.blocks[block_id.value].values) {
            auto& value = function.values[id.value];
            replacements.rewrite(value);
            if (traps_in_place(value, function, hir_module, environment)) {
                continue;
            }
            if (call_effects && value.kind == ValueKind::Call && value.callee &&
                (hir_module.function(*value.callee).read_only() || call_effects->only_reads(value)) &&
                !value.slot && !value.must_tail &&
                std::ranges::none_of(value.call_arguments, [](const auto& a) { return a.cell.has_value(); })) {
                calls.push_back(id);
                continue;
            }
            const auto key = redundant_expression_key(function, hir_module, value);
            if (!key) continue;
            if (const auto found = available.find(*key); found != available.end() &&
                reuse(id, found->second.back())) continue;
            if (!shared(value)) {
                const auto [found, inserted] = local.emplace(*key, id);
                if (!inserted && !reuse(id, found->second)) found->second = id;
                continue;
            }
            const auto& predecessors = function.blocks[block_id.value].predecessors;
            ManagedValue phi;
            phi.kind = ValueKind::Phi;
            phi.type = value.type;
            phi.location = value.location;
            phi.inline_site = value.inline_site;
            if (predecessors.size() >= 2 && predecessors.size() <= 64) {
                for (const auto predecessor : predecessors) {
                    auto translated = value;
                    bool valid = true;
                    for (auto& operand : translated.operands) {
                        const auto& source = function.values[operand.value];
                        if (source.kind == ValueKind::Phi && owner[operand.value] == block_id) {
                            const auto incoming = std::find_if(source.incoming.begin(), source.incoming.end(),
                                [&](const PhiIncoming& edge) { return edge.predecessor == predecessor; });
                            if (incoming == source.incoming.end()) { valid = false; break; }
                            operand = replacements.resolve(incoming->value);
                        } else if (source.kind != ValueKind::ConstantInteger &&
                                   source.kind != ValueKind::ConstantFloating &&
                                   (!owner[operand.value] ||
                                    !dominators.dominates(*owner[operand.value], predecessor))) {
                            valid = false;
                            break;
                        }
                    }
                    const auto edge_key = valid ? redundant_expression_key(function, hir_module, translated) : std::nullopt;
                    const auto found = edge_key ? definitions.find(*edge_key) : definitions.end();
                    std::optional<ValueId> incoming;
                    if (found != definitions.end()) {
                        const auto& candidates = found->second;
                        for (std::size_t count = 0; count < candidates.size() && count < 64; ++count) {
                            const auto candidate = replacements.resolve(candidates[candidates.size() - 1 - count]);
                            if (owner[candidate.value] && function.values[candidate.value].type == phi.type &&
                                dominators.dominates(*owner[candidate.value], predecessor)) {
                                incoming = candidate;
                                break;
                            }
                        }
                    }
                    if (!incoming) { phi.incoming.clear(); break; }
                    phi.incoming.push_back({predecessor, *incoming});
                }
            }
            auto result = id;
            phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            if (!phi.incoming.empty()) {
                const auto signature = phi_key(phi);
                const auto existing = joined.find(signature);
                if (existing != joined.end()) {
                    result = existing->second;
                } else {
                    result = phi.id;
                    function.values.push_back(std::move(phi));
                    owner.push_back(block_id);
                    phis.push_back(result);
                    joined.emplace(signature, result);
                }
                if (result != id) {
                    replacements.add(id, result);
                    removed.insert(id.value);
                }
            }
            available[*key].push_back(result);
            definitions[*key].push_back(result);
            scopes.back().push_back(*key);
        }
        auto& values = function.blocks[block_id.value].values;
        values.insert(values.begin(), phis.begin(), phis.end());
        const auto nested = dominators.children(block_id);
        std::vector<BlockId> children(nested.begin(), nested.end());
        std::sort(children.begin(), children.end(), [&](BlockId left, BlockId right) {
            return rank[left.value] > rank[right.value];
        });
        for (const auto child : children) pending.push_back({child, false});
    }
    replacements.apply(function);
    // Number calls in dominator order once new phis and address
    // replacements are visible to alias analysis. Each call sees the
    // results already shared by calls that computed its arguments.
    ValueReplacements shared_calls;
    if (!calls.empty()) {
        const AccessAnalysis analysis(function, hir_module, subtarget.target(), call_effects);
        EffectWalk effects(function);
        for (const auto id : calls) {
            auto& call = function.values[id.value];
            shared_calls.rewrite(call);
            auto key = std::to_string(call.callee->value) + ':' + std::to_string(call.type.value);
            append_operand_keys(key, function, call);
            auto& stack = available[key];
            while (!stack.empty() && !dominators.dominates(*owner[stack.back().value], *owner[id.value]))
                stack.pop_back();
            if (!stack.empty()) {
                const auto prior = stack.back();
                const auto changed = [&](const ManagedValue& op) {
                    return analysis.clobbers_call_inputs(op, call);
                };
                const auto& declared = hir_module.function(*call.callee).effects;
                if ((declared ? declared->reads.empty() : call_effects->reads_nothing(*call.callee)) ||
                    effects.unchanged(*function.values[prior.value].effect_output, *call.effect_input, changed)) {
                    shared_calls.add(id, prior);
                    removed.insert(id.value);
                }
            }
            // Even a shared call is a closer proof point for the next use.
            stack.push_back(id);
        }
    }
    if (shared_calls.empty()) {
        remove_replaced_values(function, removed);
    } else {
        shared_calls.apply(function);
        remove_effectful_values(function, removed);
    }
    if (fold_address_merges(function, hir_module, subtarget.target(), byte_pointers,
                            options.tree_dce)) {
        if (options.tree_copy_prop) propagate_trivial_copies(function, hir_module);
        if (options.tree_dce) remove_dead_address_values(function, hir_module);
    }
}

} // namespace cross::mir
