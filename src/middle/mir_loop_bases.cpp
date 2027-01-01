// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_loop_bases.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

std::vector<CanonicalLoop> loops_with_entry_edges(
    const ManagedFunction& function, const LoopForest& forest) {
    auto loops = forest.canonical_loops();
    // An entry edge can hold the initial address even when its predecessor
    // has another successor. Split it only for a selected recurrence.
    for (const auto& natural : forest.loops()) {
        const auto& preds = function.blocks[natural.header.value].predecessors;
        if (natural.preheader || natural.latches.size() != 1 || preds.size() != 2) continue;
        const auto outside = std::find_if(preds.begin(), preds.end(),
            [&](BlockId pred) { return !natural.blocks.contains(pred.value); });
        if (outside != preds.end() &&
            function.blocks[outside->value].terminator.kind == TerminatorKind::ConditionalBranch) {
            loops.push_back({natural.header, *outside, natural.blocks});
        }
    }
    return loops;
}

// A loop over the rows of `rows[k][i]` forms the address of each row and
// then adds a column that never changes. Move the column to the base, the
// address of `rows[0][i]`: one pointer can then step from row to row. Where
// other accesses share the row, or it follows no counter, form the byte
// offset of the column once if no address scales it for nothing.
bool rebase_fixed_columns(ManagedFunction& function, const hir::Module& module, const LoopForest& forest,
                          const Subtarget& subtarget, const BytePointers& byte_pointers) {
    if (forest.loops().empty()) return false;
    const UseLists uses(function);
    const auto constant = [&](ValueId id) { return folded_integer_constant(function, module, id).has_value(); };
    const auto view = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
               pointer_type(module, value.type) && pointer_type(module, function.values[value.operands[0].value].type);
    };
    const auto& target = subtarget.target();
    const auto& costs = target.cost_model;
    std::map<std::tuple<std::size_t, std::uint32_t, std::uint64_t>, ValueId> offsets;
    bool changed = false;
    for (std::size_t raw = 0; raw < function.blocks.size(); ++raw) {
        const auto number = forest.innermost_loop({static_cast<std::uint32_t>(raw)});
        if (!number || !forest.loops()[*number].preheader) continue;
        const auto& loop = forest.loops()[*number];
        auto& before = function.blocks[loop.preheader->value].values;
        const auto append = [&](ManagedValue value) {
            value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            value.location.moved = true;
            before.push_back(value.id);
            function.values.push_back(std::move(value));
            return before.back();
        };
        // Conversions and object addresses can stay in the loop.
        const auto fixed = [&](ValueId id, const auto& self) -> bool {
            const auto block = uses.definition_block(id);
            const auto& value = function.values[id.value];
            return block && (!loop.blocks.contains(block->value) || value.kind == ValueKind::GlobalAddress ||
                             value.kind == ValueKind::SlotAddress ||
                             (value.kind == ValueKind::Cast && self(value.operands[0], self)));
        };
        const auto formed = [&](ValueId id, const auto& self) -> ValueId {
            if (!loop.blocks.contains(uses.definition_block(id)->value)) return id;
            auto copy = function.values[id.value];
            if (copy.kind == ValueKind::Cast) copy.operands[0] = self(copy.operands[0], self);
            return append(std::move(copy));
        };
        const auto counter = [&](ValueId id) {
            while (function.values[id.value].kind == ValueKind::Cast ||
                   (function.values[id.value].kind == ValueKind::Binary &&
                    (function.values[id.value].binary == BinaryOperation::Add ||
                     function.values[id.value].binary == BinaryOperation::Subtract) &&
                    constant(function.values[id.value].operands[1])))
                id = function.values[id.value].operands[0];
            return id;
        };
        for (const auto id : std::vector(function.blocks[raw].values)) {
            const auto kind = function.values[id.value].kind;
            if (kind != ValueKind::IndexedLoad && kind != ValueKind::IndexedAddress) continue;
            const auto operands = function.values[id.value].operands;
            const auto column = operands[1];
            if (constant(column) || !fixed(column, fixed) || fixed(operands[0], fixed)) continue;
            const auto place = [&](ManagedValue value) {
                value.location = function.blocks[loop.preheader->value].terminator.location;
                return append(std::move(value));
            };
            const auto finish = [&](ValueId address) {
                auto& access = function.values[id.value];
                access.operands = {address};
                if (kind == ValueKind::IndexedLoad) {
                    access.kind = ValueKind::PointerLoad;
                } else {
                    access.kind = ValueKind::Cast;
                    access.cast = CastOperation::Reinterpret;
                }
                changed = true;
            };
            const auto scale_once = [&] {
                const auto& pointer = module.type(function.values[operands[0].value].type);
                const auto view = byte_pointers.find(pointer.address_space);
                const auto bytes = pointer.pointee ? storage_size(module, *pointer.pointee, target) : 0;
                if (bytes < 2 || view == byte_pointers.end() ||
                    (costs.indexed_address && costs.indexed_address(subtarget, bytes, static_cast<unsigned>(bytes)) == 0) ||
                    (costs.indexed_displacement && costs.indexed_displacement(bytes, 0))) return;
                auto& offset = offsets[{*number, column.value, bytes}];
                if (offset.value == 0) {
                    const auto word = *module.builtin(BuiltinType::Uptr);
                    const auto from = function.values[column.value].type;
                    const auto bits = type_bits(module, from);
                    const auto index = place(make_cast(function, module, word,
                        bits == module.address_bits ? CastOperation::Reinterpret
                            : bits > module.address_bits ? CastOperation::Truncate
                            : signed_type(module, from) ? CastOperation::SignExtend : CastOperation::ZeroExtend,
                        formed(column, formed)));
                    ManagedValue factor;
                    factor.type = word;
                    make_integer_constant(factor, UInt128{bytes});
                    ManagedValue product;
                    product.kind = ValueKind::Binary;
                    product.binary = BinaryOperation::Multiply;
                    product.type = word;
                    product.operands = {index, place(std::move(factor))};
                    if (std::has_single_bit(bytes)) {
                        product.binary = BinaryOperation::ShiftLeft;
                        function.values[product.operands[1].value].integer =
                            static_cast<std::uint64_t>(std::countr_zero(bytes));
                    }
                    offset = place(std::move(product));
                }
                auto& code = function.blocks[raw].values;
                const auto insert = [&](ManagedValue value) {
                    value.location = function.values[id.value].location;
                    value.inline_site = function.values[id.value].inline_site;
                    value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                    code.insert(std::ranges::find(code, id), value.id);
                    function.values.push_back(std::move(value));
                    return ValueId{static_cast<std::uint32_t>(function.values.size() - 1)};
                };
                ManagedValue cell;
                cell.kind = ValueKind::IndexedAddress;
                cell.type = view->second;
                cell.operands = {insert(make_cast(function, module, view->second, CastOperation::Reinterpret, operands[0])),
                                 offset};
                const auto moved = insert(std::move(cell));
                finish(insert(make_cast(function, module, function.values[operands[0].value].type,
                                        CastOperation::Reinterpret, moved)));
            };
            // The row, behind views and constant offsets that only this
            // access uses.
            auto row = operands[0];
            const auto link = [&](const ManagedValue& value) {
                return view(value) || (value.kind == ValueKind::IndexedAddress && constant(value.operands[1]));
            };
            while (uses.uses(row).size() == 1 && link(function.values[row.value])) row = function.values[row.value].operands[0];
            const auto block = uses.definition_block(row);
            if (function.values[row.value].kind != ValueKind::IndexedAddress || uses.uses(row).size() != 1 || !block ||
                !loop.blocks.contains(block->value)) {
                scale_once();
                continue;
            }
            const auto base = function.values[row.value].operands[0];
            const auto phi = counter(function.values[row.value].operands[1]);
            if (!fixed(base, fixed) || function.values[phi.value].kind != ValueKind::Phi ||
                uses.definition_block(phi) != loop.header ||
                std::ranges::none_of(function.values[phi.value].incoming, [&](const PhiIncoming& edge) {
                    return loop.blocks.contains(edge.predecessor.value) && edge.value != phi && counter(edge.value) == phi;
                })) {
                scale_once();
                continue;
            }
            const auto type = function.values[operands[0].value].type;
            const auto start = formed(base, formed);
            ManagedValue cell;
            cell.kind = ValueKind::IndexedAddress;
            cell.type = type;
            cell.operands = {place(make_cast(function, module, type, CastOperation::Reinterpret, start)),
                             formed(column, formed)};
            const auto moved = place(std::move(cell));
            function.values[row.value].operands[0] = place(make_cast(
                function, module, function.values[base.value].type, CastOperation::Reinterpret, moved));
            finish(operands[0]);
        }
    }
    return changed;
}

// Factor a bounded index into a base for this invocation of the loop and a
// varying index. Keep the narrow sum unless both parts and their sum retain
// their meaning as address indices. Form an interior base only when its
// storage is known, including on an invocation with no passes.
bool factor_loop_address_bases(ManagedFunction& function,
                               const hir::Module& module,
                               const Subtarget& subtarget,
                               const CompilerOptions& options,
                               const LoopForest& forest,
                               const DominatorTree& dominators) {
    if (!options.ivopts || !options.combine_addresses ||
        options.optimize_for != OptimizationGoal::Speed ||
        forest.loops().size() < 2) {
        return false;
    }
    const auto& target = subtarget.target();
    const auto address_type = *module.builtin(BuiltinType::Iptr);
    const auto address_bits = module.address_bits;
    if (address_bits == 0 || address_bits > 64) return false;
    auto definitions = value_definition_blocks(function);
    bool changed = false;
    const auto indexed = target.cost_model.indexed_displacement;
    const bool byte_index = indexed && indexed(1, 0);
    const auto loops = byte_index ? loops_with_entry_edges(function, forest) : forest.canonical_loops();
    for (const auto& loop : loops) {
        const auto& header = function.blocks[loop.header.value];
        const auto& term = header.terminator;
        if (term.kind != TerminatorKind::ConditionalBranch || !term.value ||
            !loop.blocks.contains(term.successors[0].value) ||
            loop.blocks.contains(term.successors[1].value)) continue;
        const auto& test = function.values[term.value->value];
        if (test.kind != ValueKind::Binary ||
            test.binary != BinaryOperation::UnsignedLess ||
            test.operands.size() != 2) continue;
        const bool search = std::ranges::any_of(loop.blocks, [&](std::uint32_t block) {
            return block != loop.header.value && std::ranges::any_of(
                function.blocks[block].terminator.successors, [&](BlockId next) {
                    return !loop.blocks.contains(next.value);
                });
        });
        if (search && !byte_index) continue;
        const auto bound = folded_integer_constant(function, module, test.operands[1]);
        const auto& index = function.values[test.operands[0].value];
        const auto initial = phi_value_from(index, loop.preheader);
        if (index.kind != ValueKind::Phi || (!bound && !search) ||
            (bound && (bound->high != 0 || bound->low < 4)) || !initial ||
            folded_integer_constant(function, module, *initial) != UInt128{}) continue;
        const auto update = std::ranges::find_if(index.incoming, [&](const PhiIncoming& edge) {
            return edge.predecessor != loop.preheader;
        });
        if (index.incoming.size() != 2 || update == index.incoming.end()) continue;
        const auto& next = function.values[update->value.value];
        if (next.kind != ValueKind::Binary || next.binary != BinaryOperation::Add ||
            next.operands.size() != 2 || next.operands[0] != index.id ||
            folded_integer_constant(function, module, next.operands[1]) != UInt128{1}) {
            continue;
        }
        // Only factor indices of the innermost loop. The address can be
        // shared by the scalar body and by every copy of an unrolled group.
        const auto natural_index = forest.innermost_loop(loop.header);
        if (!natural_index) continue;
        const auto& natural = forest.loops()[*natural_index];
        if (!natural.parent || !natural.children.empty() ||
            (!search && !natural.preheader) || dominators.root(loop.header)) continue;
        const auto counter = index.id;
        const auto available = [&](ValueId id) {
            const auto definition = definitions[id.value];
            return definition && dominators.dominates(*definition, loop.preheader);
        };
        using AddressKey = std::pair<std::uint32_t, std::uint32_t>;
        std::map<AddressKey, ValueId> bases;
        std::optional<bool> has_calls;
        std::optional<bool> narrow_loop;
        const auto row_base_fits = [&] {
            const std::array blocks{loop.header};
            if (loop_pressure_fits(function, module, subtarget, options, blocks, 1, true)) {
                return true;
            }
            if (!narrow_loop) {
                const RegisterBudget budget(function, module, subtarget, options);
                const auto live = block_liveness(function);
                narrow_loop = !loop_uses_integer_pairs(function, budget, live, loop.blocks);
            }
            return *narrow_loop && loop_pressure_fits(
                function, module, subtarget, options, blocks, 1, true,
                subtarget.integer_register_bits());
        };
        for (const auto raw_block : loop.blocks) {
            const BlockId block{raw_block};
            auto& values = function.blocks[raw_block].values;
            if (!dominators.dominates(term.successors[0], block) ||
                !std::ranges::all_of(natural.latches, [&](BlockId latch) {
                    return dominators.dominates(block, latch);
                })) continue;
            for (std::size_t position = 0; position < values.size(); ++position) {
                const auto id = values[position];
                const auto address = function.values[id.value];
                if ((address.kind != ValueKind::IndexedAddress &&
                     address.kind != ValueKind::IndexedLoad) ||
                    address.is_volatile_access || address.operands.size() != 2) continue;
                const auto base = address.operands[0];
                const auto original_index = address.operands[1];
                if (!available(base)) continue;
                auto source = original_index;
                while (true) {
                    const auto& value = function.values[source.value];
                    if (value.kind != ValueKind::Cast || value.operands.size() != 1 ||
                        (value.cast != CastOperation::Reinterpret &&
                         value.cast != CastOperation::ZeroExtend)) break;
                    source = value.operands[0];
                }
                const auto& sum = function.values[source.value];
                if (sum.kind != ValueKind::Binary || sum.binary != BinaryOperation::Add ||
                    sum.operands.size() != 2 || !unsigned_integer_type(module, sum.type)) {
                    continue;
                }
                const bool left_invariant = available(sum.operands[0]);
                if (left_invariant == available(sum.operands[1])) continue;
                const auto invariant = sum.operands[left_invariant ? 0 : 1];
                const auto varying = sum.operands[left_invariant ? 1 : 0];
                if (folded_integer_constant(function, module, invariant)) continue;
                const auto bits = type_bits(module, sum.type);
                if (bits == 0 || bits > address_bits) continue;
                auto root = base;
                while (function.values[root.value].kind == ValueKind::Cast &&
                       function.values[root.value].cast == CastOperation::Reinterpret &&
                       function.values[root.value].operands.size() == 1) {
                    root = function.values[root.value].operands[0];
                }
                const auto& storage = function.values[root.value];
                // A slot address has a fixed extent and cannot name storage
                // supplied by a caller.
                if (!search && (storage.kind != ValueKind::SlotAddress || !storage.slot)) continue;
                const auto& pointer = module.type(function.values[base.value].type);
                if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee) continue;
                const auto bytes = storage_size(module, *pointer.pointee, target);
                if (bytes == 0 || bytes > 8 || !std::has_single_bit(bytes)) continue;
                if (search) {
                    // Bias only pointer-width sums. Narrow additions can
                    // wrap before extension and usually cost just one LEA.
                    if (bytes != 1 || bits != address_bits || pointer.address_space != 0 ||
                        (varying != counter && kept_integer(function, module, varying) != counter)) continue;
                } else {
                    const auto extent = storage_size(
                        module, function.slots[storage.slot->value].type, target);
                    const auto fixed = unsigned_bounds_on_entry(
                        function, module, dominators, loop.preheader, invariant);
                    if (!fixed || fixed->second >= extent / bytes) continue;
                    const auto dynamic = unsigned_bounds_on_entry(
                        function, module, dominators, block, varying);
                    const auto limit = (std::uint64_t{1} << std::min(bits, address_bits - 1)) - 1;
                    if (!dynamic || fixed->second > limit ||
                        dynamic->second > limit - fixed->second) continue;
                }

                const auto append = [&](ManagedValue value, BlockId where) {
                    value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                    const auto result = value.id;
                    function.values.push_back(std::move(value));
                    definitions.push_back(where);
                    return result;
                };
                const auto widen = [&](ValueId operand, BlockId where) {
                    if (type_bits(module, function.values[operand.value].type) == address_bits) {
                        return operand;
                    }
                    auto value = make_cast(function, module, address_type,
                                           CastOperation::ZeroExtend, operand);
                    value.location = address.location;
                    value.inline_site = address.inline_site;
                    return append(std::move(value), where);
                };
                const AddressKey key{base.value, invariant.value};
                auto found = bases.find(key);
                if (found == bases.end()) {
                    if (!has_calls) {
                        has_calls = !loop_call_abis(function, module, target, loop.blocks).empty();
                    }
                    if (*has_calls || (!search && !row_base_fits())) continue;
                    const auto offset = widen(invariant, loop.preheader);
                    auto& preheader = function.blocks[loop.preheader.value].values;
                    if (offset != invariant) preheader.push_back(offset);
                    ManagedValue biased;
                    biased.kind = ValueKind::IndexedAddress;
                    biased.type = function.values[base.value].type;
                    biased.location = address.location;
                    biased.inline_site = address.inline_site;
                    biased.operands = {base, offset};
                    if (search) {
                        // The entry edge may bypass the search altogether.
                        // Do only modular integer arithmetic before entry.
                        const auto word = *module.builtin(BuiltinType::Uptr);
                        const auto bits_of = [&](ValueId operand) {
                            if (function.values[operand.value].type == word) return operand;
                            const auto word_bits = append(make_cast(function, module, word,
                                CastOperation::Reinterpret, operand), loop.preheader);
                            preheader.push_back(word_bits);
                            return word_bits;
                        };
                        const auto origin = bits_of(base);
                        const auto bias = bits_of(offset);
                        biased.kind = ValueKind::Binary;
                        biased.binary = BinaryOperation::Add;
                        biased.type = word;
                        biased.operands = {origin, bias};
                    }
                    const auto row = append(std::move(biased), loop.preheader);
                    preheader.push_back(row);
                    found = bases.emplace(key, row).first;
                }
                const auto offset = widen(varying, block);
                if (offset != varying) {
                    values.insert(values.begin() + static_cast<std::ptrdiff_t>(position), offset);
                    ++position;
                }
                auto row = found->second;
                if (search) {
                    row = append(make_cast(function, module, function.values[base.value].type,
                                           CastOperation::Reinterpret, row), block);
                    values.insert(values.begin() + static_cast<std::ptrdiff_t>(position), row);
                    ++position;
                }
                function.values[id.value].operands = {row, offset};
                changed = true;
            }
        }
    }
    return changed;
}

// An address indexed by `i + c` or `i - c` at address width is the address
// indexed by `i` and displaced by `c` elements: both wrap modulo the address
// width. Indexing by `i` lets value numbering share one address between the
// accesses to neighboring elements, and a load/store RISC folds the constant
// element offset into the access. A CISC addressing mode already absorbs the
// addition, so the RISC/CISC balance decides.
bool split_constant_address_indices(ManagedFunction& function,
                                    const hir::Module& hir_module,
                                    const CompilerOptions& options,
                                    std::optional<BlockId> only) {
    if (options.risc_cisc_balance > 50) return false;
    bool changed = false;
    for (auto& block : function.blocks) {
        if (only && *only != block.id) continue;
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if ((value.kind != ValueKind::IndexedAddress &&
                 value.kind != ValueKind::IndexedLoad) ||
                value.operands.size() != 2) {
                rewritten.push_back(id);
                continue;
            }
            const auto base = value.operands[0];
            const auto& index = function.values[value.operands[1].value];
            const auto bits = type_bits(hir_module, index.type);
            if (index.kind != ValueKind::Binary || index.operands.size() != 2 ||
                (index.binary != BinaryOperation::Add &&
                 index.binary != BinaryOperation::Subtract) ||
                bits != hir_module.address_bits || bits == 0 || bits > 64) {
                rewritten.push_back(id);
                continue;
            }
            auto variable = index.operands[0];
            auto constant =
                folded_integer_constant(function, hir_module, index.operands[1]);
            if (!constant && index.binary == BinaryOperation::Add) {
                variable = index.operands[1];
                constant = folded_integer_constant(function, hir_module,
                                                   index.operands[0]);
            }
            if (!constant || constant->low == 0) {
                rewritten.push_back(id);
                continue;
            }
            const auto offset = mask_to(
                index.binary == BinaryOperation::Subtract
                    ? negate(*constant)
                    : *constant,
                bits);
            const auto index_type = index.type;
            ManagedValue inner;
            inner.kind = ValueKind::IndexedAddress;
            inner.type = function.values[base.value].type;
            inner.location = value.location;
            inner.inline_site = value.inline_site;
            inner.location.moved = value.location.moved;
            inner.operands = {base, variable};
            ManagedValue displacement;
            displacement.kind = ValueKind::ConstantInteger;
            displacement.type = index_type;
            displacement.location = value.location;
            displacement.inline_site = value.inline_site;
            displacement.location.moved = value.location.moved;
            displacement.integer = offset.low;
            displacement.integer_high = offset.high;
            const ValueId inner_id{
                static_cast<std::uint32_t>(function.values.size())};
            inner.id = inner_id;
            function.values.push_back(std::move(inner));
            const ValueId displacement_id{
                static_cast<std::uint32_t>(function.values.size())};
            displacement.id = displacement_id;
            function.values.push_back(std::move(displacement));
            function.values[id.value].operands = {inner_id, displacement_id};
            rewritten.push_back(inner_id);
            rewritten.push_back(displacement_id);
            rewritten.push_back(id);
            changed = true;
        }
        block.values = std::move(rewritten);
    }
    return changed;
}

// Moves the part of an index that a loop does not change into the base:
// a[i + k] becomes (a + k)[i], and no pass forms the sum. A narrow signed sum
// is exact without -fwrapv, and one at address width wraps as the address
// does. Lineage: the parts of an address that GCC's and LLVM's loop invariant
// motion take out.
bool bias_loop_bases(ManagedFunction& function, const ManagedModule& managed, const hir::Module& module,
                     const Subtarget& subtarget, const CompilerOptions& options, const LoopForest& forest,
                     const DominatorTree& dominators) {
    const auto word = *module.builtin(BuiltinType::Iptr);
    std::optional<std::vector<std::uint64_t>> frequencies;
    std::optional<BlockLiveness> liveness;
    std::optional<RegisterBudget> budget;
    std::optional<UseLists> uses;
    std::vector<std::optional<BlockId>> definitions;
    bool changed = false;
    struct Sum {
        ValueId id;
        ValueId varying;
        std::uint64_t executions{};
        std::vector<ValueId> casts;
        std::vector<ValueId> addresses;
    };
    for (std::size_t number = 0; number < forest.loops().size(); ++number) {
        const auto& loop = forest.loops()[number];
        if (!loop.preheader) continue;
        for (bool again = true; again;) {
            again = false;
            if (!uses) {
                uses.emplace(function);
                definitions = value_definition_blocks(function);
                liveness.reset();
            }
            const auto fixed = [&](ValueId id) {
                const auto at = definitions[id.value];
                return at && !loop.blocks.contains(at->value);
            };
            // Whether every reader of a value indexes an address with it.
            const auto indexes = [&](auto&& self, ValueId id, Sum& sum) -> bool {
                return std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
                    if (!use.user || use.kind != UseKind::Operand || !loop.blocks.contains(use.block.value)) return false;
                    const auto& user = function.values[use.user->value];
                    const auto bits = type_bits(module, function.values[id.value].type);
                    if (user.kind == ValueKind::IndexedAddress || user.kind == ValueKind::IndexedLoad) {
                        if (use.index != 1 || bits != module.address_bits || !fixed(user.operands[0])) return false;
                        sum.addresses.push_back(user.id);
                        return true;
                    }
                    if (user.kind == ValueKind::Cast) {
                        if (bits == module.address_bits) return user.cast == CastOperation::Reinterpret &&
                            type_bits(module, user.type) == bits && integer_type(module, user.type) && self(self, user.id, sum);
                        if (user.cast != CastOperation::SignExtend || type_bits(module, user.type) != module.address_bits ||
                            !signed_type(module, function.values[id.value].type)) return false;
                        sum.casts.push_back(user.id);
                        return self(self, user.id, sum);
                    }
                    return bits == module.address_bits && user.kind == ValueKind::Binary &&
                        (user.binary == BinaryOperation::Add || (user.binary == BinaryOperation::Subtract && use.index == 0)) &&
                        folded_integer_constant(function, module, user.operands[1 - use.index]) && self(self, user.id, sum);
                });
            };
            std::map<std::pair<std::uint32_t, bool>, std::vector<Sum>> groups;
            for (const auto block : loop.blocks) {
                if (forest.innermost_loop(BlockId{block}) != number) continue;
                for (const auto id : function.blocks[block].values) {
                    const auto& value = function.values[id.value];
                    if (value.kind != ValueKind::Binary || !integer_type(module, value.type) ||
                        (value.binary != BinaryOperation::Add && value.binary != BinaryOperation::Subtract)) continue;
                    const auto bits = type_bits(module, value.type);
                    if (bits > module.address_bits || bits < 32 ||
                        (bits < module.address_bits && (options.wrapv || !signed_type(module, value.type)))) continue;
                    const unsigned side = fixed(value.operands[1]) ? 1 : 0;
                    if (!fixed(value.operands[side]) || fixed(value.operands[1 - side]) ||
                        (side == 0 && value.binary == BinaryOperation::Subtract) ||
                        folded_integer_constant(function, module, value.operands[side])) continue;
                    Sum sum;
                    sum.id = id;
                    sum.varying = value.operands[1 - side];
                    if (!indexes(indexes, id, sum) || sum.addresses.empty()) continue;
                    if (!frequencies) frequencies = block_frequencies(managed, function, module, branch_certain);
                    sum.executions = (*frequencies)[block];
                    groups[{value.operands[side].value, value.binary == BinaryOperation::Subtract}].push_back(std::move(sum));
                }
            }
            for (auto& [term, sums] : groups) {
                const ValueId fixed_term{term.first};
                const bool narrow = type_bits(module, function.values[term.first].type) < module.address_bits;
                std::unordered_set<std::uint32_t> members, addresses;
                std::map<std::uint32_t, ValueId> bases;
                std::uint64_t saved = 0;
                unsigned setup = narrow + term.second;
                for (const auto& sum : sums) {
                    saved += sum.executions;
                    members.insert(sum.id.value);
                    for (const auto id : sum.addresses) {
                        const auto base = function.values[id.value].operands[0];
                        addresses.insert(id.value);
                        if (!bases.emplace(base.value, ValueId{}).second) continue;
                        const auto& pointer = module.type(function.values[base.value].type);
                        setup += std::has_single_bit(storage_size(module, *pointer.pointee, subtarget.target())) ? 2 : 3;
                    }
                }
                if (saved <= (*frequencies)[loop.preheader->value] * setup) continue;
                // The new bases replace the old ones and the term where the
                // rest of the loop does not read those.
                if (!budget) budget.emplace(function, module, subtarget, options);
                if (!liveness) liveness = block_liveness(function);
                const auto freed = [&](ValueId id, const std::unordered_set<std::uint32_t>& readers) {
                    const auto kind = function.values[id.value].kind;
                    return kind != ValueKind::GlobalAddress && kind != ValueKind::SlotAddress &&
                        std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
                            return !loop.blocks.contains(use.block.value) || (use.user && readers.contains(use.user->value));
                        }) && std::ranges::none_of(loop.blocks, [&](std::uint32_t block) {
                            return std::ranges::any_of(function.blocks[block].terminator.successors, [&](BlockId next) {
                                return !loop.blocks.contains(next.value) && liveness->live_in[next.value].contains(id.value);
                            });
                        });
                };
                unsigned free = freed(fixed_term, members);
                for (const auto& [base, biased] : bases) free += freed(ValueId{base}, addresses);
                if (budget->modeled() && bases.size() > free) {
                    const auto added = static_cast<unsigned>(bases.size()) - free;
                    const auto [peak, across] = loop_pressure(function, *budget, *liveness, loop.blocks);
                    const auto calls = loop_call_abis(function, module, subtarget.target(), loop.blocks);
                    if (peak[0] + added > budget->capacity()[0] ||
                        (!calls.empty() && across[0] + added > budget->capacity(calls)[0])) continue;
                }
                const auto emit = [&](ManagedValue value) {
                    const auto& like = function.values[sums.front().id.value];
                    value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                    value.location = like.location;
                    value.inline_site = like.inline_site;
                    value.location.moved = true;
                    function.blocks[loop.preheader->value].values.push_back(value.id);
                    function.values.push_back(std::move(value));
                    return function.values.back().id;
                };
                auto offset = fixed_term;
                if (narrow) offset = emit(make_cast(function, module, word, CastOperation::SignExtend, offset));
                if (term.second) {
                    ManagedValue zero;
                    zero.type = function.values[offset.value].type;
                    make_integer_constant(zero, UInt128{});
                    ManagedValue negative;
                    negative.kind = ValueKind::Binary;
                    negative.binary = BinaryOperation::Subtract;
                    negative.type = zero.type;
                    negative.operands = {emit(std::move(zero)), offset};
                    offset = emit(std::move(negative));
                }
                const auto plain = [&](ValueId id) {
                    while (function.values[id.value].kind == ValueKind::Cast &&
                           function.values[id.value].cast == CastOperation::Reinterpret) id = function.values[id.value].operands[0];
                    return id;
                };
                for (auto& [base, biased] : bases) {
                    const auto type = function.values[base].type;
                    // Integer arithmetic may have formed the address already.
                    std::optional<ValueId> sum;
                    if (storage_size(module, *module.type(type).pointee, subtarget.target()) == 1 && offset == fixed_term) {
                        for (const auto& use : uses->uses(offset)) {
                            if (!use.user || use.kind != UseKind::Operand) continue;
                            const auto& other = function.values[use.user->value];
                            const auto where = definitions[other.id.value];
                            if (other.kind == ValueKind::Binary && other.binary == BinaryOperation::Add &&
                                plain(other.operands[1 - use.index]) == plain(ValueId{base}) && where &&
                                dominators.dominates(*where, *loop.preheader)) sum = other.id;
                        }
                    }
                    if (sum) {
                        biased = emit(make_cast(function, module, type, CastOperation::Reinterpret, *sum));
                        continue;
                    }
                    ManagedValue address;
                    address.kind = ValueKind::IndexedAddress;
                    address.type = type;
                    address.operands = {ValueId{base}, offset};
                    biased = emit(std::move(address));
                }
                for (const auto id : addresses) {
                    auto& base = function.values[id].operands[0];
                    base = bases.at(base.value);
                }
                for (const auto& sum : sums) {
                    if (narrow) for (const auto cast : sum.casts) function.values[cast.value].operands[0] = sum.varying;
                    else replace_value_uses(function, sum.id, sum.varying);
                }
                uses.reset();
                changed = again = true;
                break;
            }
        }
    }
    return changed;
}

} // namespace cross::mir
