// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_inline.hpp"
#include "common/floating_semantics.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "common/workers.hpp"
#include "middle/abi_value.hpp"
#include "middle/data_ir.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_fit_cache.hpp"
#include "middle/mir_if_conversion.hpp"
#include "middle/mir_object_bounds.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "middle/mir_vector.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

bool has_function_attribute(const hir::Function& function,
                            std::string_view name) {
    return function.definition && function.definition->attribute(name);
}

// The integers that constants, and the constants a call passes for the
// parameters, decide through casts and unary and binary operations, and
// through the cell of a parameter up to the first store that changes it.
class IntegerFolder {
public:
    IntegerFolder(const ManagedFunction& function, const hir::Module& hir_module,
                  std::span<const KnownArgument> arguments = {})
        : function_(function), hir_module_(hir_module), arguments_(arguments) {
        if (std::ranges::any_of(arguments, &KnownArgument::constant)) find_entry_loads();
    }

    // What a load reads that no store after the one at the entry reaches.
    [[nodiscard]] std::optional<ValueId> entry_value(ValueId load) const {
        const auto found = entry_loads_.find(load.value);
        return found == entry_loads_.end() ? std::nullopt : std::optional(found->second);
    }

    // The constant a parameter receives, if any.
    [[nodiscard]] const KnownArgument* argument(const ManagedValue& value) const {
        return value.kind == ValueKind::Parameter && value.parameter_index < arguments_.size()
                   ? &arguments_[value.parameter_index] : nullptr;
    }

    std::optional<UInt128> operator()(ValueId id) {
        if (const auto found = folded_.find(id.value); found != folded_.end())
            return found->second;
        const auto& value = function_.values[id.value];
        const auto bits = type_bits(hir_module_, value.type);
        std::optional<UInt128> result;
        if (value.kind == ValueKind::ConstantInteger && bits) {
            result = mask_to(UInt128{value.integer, value.integer_high}, bits);
        } else if (const auto* passed = argument(value)) {
            result = passed->integer;
        } else if (const auto stored = entry_value(id)) {
            result = (*this)(*stored);
        } else if (value.kind == ValueKind::Cast || value.kind == ValueKind::Unary) {
            const auto source = value.operands.front();
            if (const auto operand = (*this)(source)) {
                if (value.kind == ValueKind::Cast)
                    result = fold_integer_cast(
                        value.cast, *operand,
                        type_bits(hir_module_, function_.values[source.value].type), bits);
                else if (value.unary == UnaryOperation::Negate)
                    result = mask_to(negate(*operand), bits);
                else if (value.unary == UnaryOperation::BitNot)
                    result = mask_to(bit_not(*operand), bits);
                else
                    result = UInt128{*operand == UInt128{} ? 1U : 0U};
            }
        } else if (value.kind == ValueKind::Binary) {
            const auto left = (*this)(value.operands[0]);
            const auto right = left ? (*this)(value.operands[1]) : std::nullopt;
            if (right)
                result = fold_integer_binary(
                    value.binary, *left, *right,
                    type_bits(hir_module_, function_.values[value.operands[0].value].type));
        }
        folded_.emplace(id.value, result);
        return result;
    }

private:
    void find_entry_loads() {
        const auto cell = [&](const ManagedValue& value) -> std::optional<std::uint32_t> {
            if (!value.slot || (value.kind != ValueKind::Load && value.kind != ValueKind::Store)) return {};
            return value.slot->value;
        };
        std::unordered_map<std::uint32_t, ValueId> first;
        std::unordered_set<std::uint32_t> seen;
        for (const auto id : function_.blocks[function_.entry.value].values) {
            const auto& value = function_.values[id.value];
            const auto slot = cell(value);
            if (!slot || !seen.insert(*slot).second || value.kind != ValueKind::Store ||
                !promotable_scalar_slot(function_.slots[*slot], hir_module_)) continue;
            const auto* passed = argument(function_.values[value.operands.back().value]);
            if (passed && passed->constant) first.emplace(*slot, id);
        }
        for (const auto& [slot, store] : first) {
            // The blocks that another store of the cell can reach.
            std::vector<bool> changed(function_.blocks.size());
            std::vector<BlockId> pending;
            const auto stores = [&](ValueId id) {
                const auto& value = function_.values[id.value];
                return value.kind == ValueKind::Store && cell(value) == slot && id != store;
            };
            const auto leave = [&](const ManagedBlock& block) {
                for (const auto next : block.terminator.successors)
                    if (!changed[next.value]) {
                        changed[next.value] = true;
                        pending.push_back(next);
                    }
            };
            for (const auto& block : function_.blocks)
                if (std::ranges::any_of(block.values, stores)) leave(block);
            while (!pending.empty()) {
                const auto next = pending.back();
                pending.pop_back();
                leave(function_.blocks[next.value]);
            }
            const auto stored = function_.values[store.value].operands.back();
            for (const auto& block : function_.blocks) {
                if (changed[block.id.value]) continue;
                for (const auto id : block.values) {
                    if (stores(id)) break;
                    const auto& value = function_.values[id.value];
                    if (value.kind == ValueKind::Load && cell(value) == slot) entry_loads_.emplace(id.value, stored);
                }
            }
        }
    }

    const ManagedFunction& function_;
    const hir::Module& hir_module_;
    std::span<const KnownArgument> arguments_;
    std::unordered_map<std::uint32_t, ValueId> entry_loads_;
    std::unordered_map<std::uint32_t, std::optional<UInt128>> folded_;
};

std::vector<KnownArgument> known_arguments(const ManagedFunction& caller,
                                           const ManagedValue& call,
                                           const hir::Module& hir_module) {
    IntegerFolder fold(caller, hir_module);
    std::vector<KnownArgument> known(call.call_arguments.size());
    for (std::size_t index = 0; index < known.size(); ++index) {
        const auto& argument = call.call_arguments[index];
        if (!argument.value) continue;
        const auto kind = caller.values[argument.value->value].kind;
        known[index].integer = fold(*argument.value);
        known[index].constant = known[index].integer.has_value() ||
            kind == ValueKind::ConstantFloating || kind == ValueKind::FunctionAddress;
    }
    return known;
}

// At speed goals the inliner can expose repeated uses of a software
// operation. Charge for the resulting call and moves in that case,
// without replicating the whole private routine in the growth budget.
std::size_t inline_float_instructions(const ManagedFunction& function, const hir::Module& module,
                                     const Subtarget& target, const CompilerOptions& options,
                                     const ManagedValue& value) {
    const auto size = software_float_instructions(function, module, target, value);
    if (!size || value.kind != ValueKind::Binary || is_comparison(value.binary) ||
        options.optimize_for != OptimizationGoal::Speed || !resolved_bool(options, "f.share-operations"))
        return size;
    const auto width = type_bits(module, value.type);
    const auto word = target.integer_register_bits();
    // For record arithmetic, a splice can supply the scalar operands
    // directly from their producers and put results in the next call.
    // The record boundary already pays for transferring these words.
    // A group budget must cover any copies left after the splice.
    const auto growth = options.inline_group_growth.value_or(options.inline_unit_growth.value_or(0));
    if (growth && width <= word && record_value_type(module, function.result_type))
        return 1;
    // A doubleword on a 32-bit core needs two argument pairs and a
    // result pair. Until we know that it can share a routine, keep
    // the full expansion in the group's growth estimate. Otherwise
    // discounting wide operations also prices unrelated calls out
    // of the percentage budget.
    if (growth && word == 32 && width == 64) return size;
    const auto words = (width + word - 1) / word;
    const auto traffic = 2 + 3 * words;
    return size > 5 * traffic ? traffic : size;
}

// Argument constants change the estimate, but neither aliasing in
// the original body nor its dominator tree.
struct EstimateAnalyses {
    EstimateAnalyses(const ManagedFunction& function, const hir::Module& module, const TargetInfo& target)
        : accesses(function, module, target), dominators(function) {}
    AccessAnalysis accesses;
    DominatorTree dominators;
};

// The instructions that the target emits for `function` once it is inlined
// with the constant `arguments` and cleaned up. What promotion, folding, and
// value numbering remove costs nothing: the blocks that branches on
// constants skip, the loads and stores of promotable cells, operations on
// constants, reinterpretations within a register bank, truncations,
// extensions of loaded values, a boolean compared with zero, and frame
// addresses and constant offsets that every use folds into an access. An
// integer constant costs the instructions of its materialization beyond the
// one that an immediate operand absorbs, a floating constant all of them,
// and each distinct constant or symbol address counts once. Memory
// accesses, multiplications, divisions, and indexed addresses cost what the
// target's cost model gives them, a call one more per argument it passes,
// and a conditional branch or a trap one.
std::size_t estimate_body(const ManagedFunction& function, const hir::Module& hir_module,
                        const Subtarget& subtarget, const CompilerOptions& options,
                        std::span<const KnownArgument> arguments,
                        std::span<const ValueId> sequence,
                        std::span<std::optional<std::size_t>> block_costs,
                        bool inlined_parameters, const EstimateAnalyses* cached) {
    const auto& target = subtarget.target();
    const auto& values = function.values;
    IntegerFolder known(function, hir_module, arguments);
    // Whether a value folds to a constant.
    std::vector<std::int8_t> folds(values.size(), -1);
    const std::function<bool(ValueId)> constant = [&](ValueId id) {
        if (folds[id.value] < 0) {
            const auto& value = values[id.value];
            const auto* passed = known.argument(values[known.entry_value(id).value_or(id).value]);
            folds[id.value] =
                value.kind == ValueKind::ConstantInteger ||
                value.kind == ValueKind::ConstantFloating || (passed && passed->constant) ||
                ((value.kind == ValueKind::Cast || value.kind == ValueKind::Unary ||
                  value.kind == ValueKind::Binary) &&
                 !is_effectful_value(value) &&
                 std::all_of(value.operands.begin(), value.operands.end(), std::cref(constant)));
        }
        return folds[id.value] != 0;
    };
    // Only an address used exclusively by loads and stores folds. Record
    // just the chains of casts and constant offsets through which a use
    // can disqualify its base, without building all the function's use lists.
    enum class AddressUse : std::uint8_t { None, Folded, Other };
    std::vector<AddressUse> addresses;
    const auto address_only = [&](ValueId id) {
        if (!addresses.empty()) return addresses[id.value] == AddressUse::Folded;
        addresses.resize(values.size());
        std::vector<ValueId> derived;
        for (const auto& block : function.blocks) {
            for (const auto user : block.values) {
                const auto& op = values[user.value];
                if (!op.operands.empty()) {
                    const bool forwards =
                        (op.kind == ValueKind::Cast && op.cast == CastOperation::Reinterpret &&
                         pointer_type(hir_module, op.type)) ||
                        (op.kind == ValueKind::IndexedAddress && constant(op.operands[1]));
                    if (forwards) derived.push_back(user);
                    const bool folds_base = forwards || op.kind == ValueKind::PointerLoad ||
                                            op.kind == ValueKind::PointerStore;
                    for (std::size_t i = 0; i < op.operands.size(); ++i) {
                        auto& use = addresses[op.operands[i].value];
                        if (i != 0 || !folds_base) use = AddressUse::Other;
                        else if (use == AddressUse::None) use = AddressUse::Folded;
                    }
                }
                for (const auto& arg : op.call_arguments)
                    if (arg.value) addresses[arg.value->value] = AddressUse::Other;
                for (const auto& edge : op.incoming)
                    addresses[edge.value.value] = AddressUse::Other;
            }
            if (block.terminator.value)
                addresses[block.terminator.value->value] = AddressUse::Other;
        }
        // Each derived address has just one base. Stop at an already
        // disqualified use, or at the start of its chain.
        for (auto user : derived) {
            if (addresses[user.value] == AddressUse::Folded) continue;
            for (;;) {
                const auto base = values[user.value].operands.front();
                if (addresses[base.value] != AddressUse::Folded) break;
                addresses[base.value] = AddressUse::Other;
                const auto& op = values[base.value];
                if (op.kind != ValueKind::Cast && op.kind != ValueKind::IndexedAddress) break;
                user = base;
            }
        }
        return addresses[id.value] == AddressUse::Folded;
    };
    // The earlier value that value numbering below finds a value to be.
    std::vector<std::uint32_t> same;
    const auto canonical = [&](std::uint32_t id) {
        return same.empty() ? id : same[id];
    };
    const auto loaded = [&](ValueId id) {
        const auto& value = values[canonical(id.value)];
        return value.kind == ValueKind::PointerLoad || value.kind == ValueKind::GlobalLoad ||
               value.kind == ValueKind::IndexedLoad ||
               (value.kind == ValueKind::Load &&
                !promotable_slot(function.slots[value.slot->value], hir_module));
    };
    const auto boolean = [&](ValueId id) {
        const auto& type = hir_module.type(values[id.value].type);
        return type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::Bool;
    };
    const auto register_bits = std::max(8U, subtarget.integer_register_bits());
    // Lowering repeats the operation on a vector that it divides in every
    // lane, unless a unit of the target packs it.
    const auto lanes = [&](hir::TypeId type) -> std::size_t {
        if (!vector_type(hir_module, type) || vector_home(hir_module, subtarget, type) != VectorHome::Divided) return 1;
        const auto& vector = hir_module.type(type);
        const auto bits = type_bits(hir_module, *vector.element);
        return std::ranges::any_of(subtarget.vector_widths(), [&](const VectorWidthEntry& width) {
            return width.bits == bits * vector.lanes &&
                width.supports(subtarget, floating_type(hir_module, *vector.element), bits);
        }) ? 1 : vector.lanes;
    };
    // Values that move in register-wide units, such as records, cost a load
    // or store per unit.
    const auto memory = [&](hir::TypeId type, unsigned alignment, bool store) -> std::size_t {
        const auto bytes = storage_size(hir_module, type, target);
        if (bytes == 0) return 0;
        if (const auto parts = lanes(type); parts > 1) return parts;
        if (bytes <= register_bits / 8U || vector_type(hir_module, type)) {
            const auto count = subtarget.memory_access_instructions(
                options, {static_cast<unsigned>(bytes),
                          alignment ? alignment : access_alignment(hir_module, type, target),
                          store, vector_type(hir_module, type)});
            if (count) return count;
        }
        return (bytes * 8U + register_bits - 1U) / register_bits;
    };
    const auto risc_weight = 100U - std::min(options.risc_cisc_balance, 100U);
    std::set<std::tuple<ValueKind, unsigned, std::uint64_t, std::uint64_t>> materialized;
    std::set<std::pair<ValueKind, std::uint32_t>> symbols;
    const auto software = [&](const ManagedValue& value) {
        return inline_float_instructions(function, hir_module, subtarget, options, value);
    };
    const auto cost = [&](ValueId id) -> std::size_t {
        const auto& value = values[id.value];
        switch (value.kind) {
        case ValueKind::Parameter:
        case ValueKind::Undefined:
        case ValueKind::Phi:
        case ValueKind::VoidValue:
        case ValueKind::VariadicState:
        case ValueKind::LifetimeStart:
        case ValueKind::LifetimeEnd: return 0;
        case ValueKind::ConstantInteger:
        case ValueKind::ConstantFloating: {
            const auto bits = type_bits(hir_module, value.type);
            const bool floating = value.kind == ValueKind::ConstantFloating;
            const auto instructions = subtarget.integer_constant_materialization_cost(
                {bits, value.integer, value.integer_high,
                 !floating && signed_type(hir_module, value.type)});
            const auto beyond = floating ? instructions : instructions - std::min(instructions, 1U);
            return beyond && materialized.insert({value.kind, bits, value.integer,
                                                  value.integer_high}).second
                       ? beyond : 0;
        }
        case ValueKind::GlobalAddress:
            if (hir_module.object(*value.object).data_base && address_only(id)) return 0;
            [[fallthrough]];
        case ValueKind::FunctionAddress:
        case ValueKind::LabelAddress: {
            const auto symbol = value.object ? value.object->value
                                : value.callee ? value.callee->value
                                : value.label ? value.label->value : 0U;
            return symbols.insert({value.kind, symbol}).second ? 1 : 0;
        }
        case ValueKind::SlotAddress: return address_only(id) ? 0 : 1;
        case ValueKind::IndexedAddress: {
            if (constant(value.operands[1])) return address_only(id) ? 0 : 1;
            const auto& pointer = hir_module.type(value.type);
            const auto scale = pointer.pointee
                ? storage_size(hir_module, *pointer.pointee, target) : 1U;
            const bool power = std::has_single_bit(scale);
            // A scaled index adds a shift, or a multiply, and an add, unless
            // the target's addressing absorbs them.
            if (!address_only(id)) return scale == 1 ? 1 : 2;
            const auto extra = target.cost_model.indexed_address
                ? target.cost_model.indexed_address(subtarget, power ? scale : 1U,
                                                    static_cast<unsigned>(scale))
                : ((scale != 1 && power ? 2U : 1U) * risc_weight + 99U) / 100U;
            return extra + (power ? 0U : 1U);
        }
        case ValueKind::Cast: {
            if (constant(id)) return 0;
            const auto source = value.operands.front();
            switch (value.cast) {
            case CastOperation::Reinterpret:
                return floating_type(hir_module, value.type) !=
                       floating_type(hir_module, values[source.value].type);
            case CastOperation::Truncate: return 0;
            case CastOperation::SignExtend:
            case CastOperation::ZeroExtend: return loaded(source) || boolean(source) ? 0 : 1;
            default:
                if (const auto size = software(value)) return size;
                if (target.cost_model.scalar_conversion_instructions)
                    return target.cost_model.scalar_conversion_instructions(
                        subtarget, value.cast, type_bits(hir_module, values[source.value].type),
                        type_bits(hir_module, value.type));
                return 1;
            }
        }
        case ValueKind::Unary:
        case ValueKind::Binary: {
            if (constant(id)) return 0;
            const auto operand = value.operands.front();
            if (value.kind == ValueKind::Binary &&
                (value.binary == BinaryOperation::Equal ||
                 value.binary == BinaryOperation::NotEqual) &&
                ((boolean(operand) && constant(value.operands[1])) ||
                 (boolean(value.operands[1]) && constant(operand))))
                return 0;
            const auto type = values[operand.value].type;
            const auto bits = type_bits(hir_module, type);
            std::optional<CostedIntegerOperation> costed;
            if (value.kind == ValueKind::Binary) {
                switch (value.binary) {
                case BinaryOperation::Multiply: costed = CostedIntegerOperation::Multiply; break;
                case BinaryOperation::UnsignedMultiplyHigh:
                case BinaryOperation::SignedMultiplyHigh:
                    costed = CostedIntegerOperation::MultiplyHigh;
                    break;
                case BinaryOperation::SignedDivide:
                case BinaryOperation::UnsignedDivide:
                case BinaryOperation::SignedRemainder:
                case BinaryOperation::UnsignedRemainder:
                    costed = CostedIntegerOperation::Divide;
                    break;
                default: break;
                }
            }
            if (!integer_type(hir_module, type) && !pointer_type(hir_module, type))
                return std::max<std::size_t>(1, software(value)) * lanes(type);
            if (costed) {
                return subtarget.integer_operation_instructions(
                    *costed, {bits, signed_type(hir_module, type)}).value_or(1);
            }
            // An integer wider than a register takes one operation per part.
            return (bits + register_bits - 1U) / register_bits;
        }
        case ValueKind::Select:
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement:
            return std::all_of(value.operands.begin(), value.operands.end(), std::cref(constant)) ? 0 : 1;
        case ValueKind::Load:
            return promotable_slot(function.slots[value.slot->value], hir_module)
                       ? 0 : memory(value.type, 0, false);
        case ValueKind::Store:
            return promotable_slot(function.slots[value.slot->value], hir_module)
                       ? 0 : memory(values[value.operands.back().value].type, 0, true);
        case ValueKind::PointerLoad:
        case ValueKind::GlobalLoad:
        case ValueKind::IndexedLoad:
            return memory(value.type, value.memory_alignment, false);
        case ValueKind::PointerStore:
        case ValueKind::GlobalStore:
            return memory(values[value.operands.back().value].type, value.memory_alignment,
                          true);
        case ValueKind::Call: return 1 + value.call_arguments.size();
        case ValueKind::Intrinsic:
            if (memory_intrinsic_operation(value.intrinsic)) {
                const auto count = known(value.operands[2]);
                if (count && *count == UInt128{}) return 0;
                const bool set = value.intrinsic == IntrinsicOperation::Memset;
                const auto alignment = [&](ValueId address) {
                    return access_alignment(hir_module,
                        *hir_module.type(values[address.value].type).pointee, target);
                };
                const auto from = set ? std::nullopt : std::optional(alignment(value.operands[1]));
                const auto to = alignment(value.operands[0]);
                const auto limit = straight_unit_limit(options);
                const auto widest = std::max(register_bits,
                    preferred_vector_bits(subtarget, options, false, 64)) / 8U;
                // Count a bounded straight-line plan. A larger or variable
                // transfer has loop setup, control and a possible tail.
                std::size_t body = 12;
                if (count && count->high == 0 && count->low <= limit * widest) {
                    const auto units = plan_memory_units(count->low, from, to, subtarget, options);
                    if (units.size() <= limit) {
                        body = 0;
                        for (const auto& unit : units) {
                            const auto aligned = [&](unsigned base) {
                                return static_cast<unsigned>(std::gcd<std::uint64_t>(base, unit.offset));
                            };
                            body += subtarget.memory_access_instructions(
                                options, {unit.bytes, aligned(to), true, unit.vector});
                            if (from)
                                body += subtarget.memory_access_instructions(
                                    options, {unit.bytes, aligned(*from), false, unit.vector});
                        }
                    }
                }
                return value.intrinsic == IntrinsicOperation::Memmove ? 2 * body + 2 : body;
            }
            return value.intrinsic == IntrinsicOperation::Expect ||
                           value.intrinsic == IntrinsicOperation::WithinObject ||
                           value.intrinsic == IntrinsicOperation::Assume ||
                           value.intrinsic == IntrinsicOperation::Unreachable
                       ? 0 : std::max<std::size_t>(1, software(value));
        default: return 1;
        }
    };
    // A straight-line sequence uses the same lowering costs, without the
    // inter-block forwarding and reachability estimates for an entire call.
    if (!sequence.empty()) {
        std::size_t instructions = 0;
        for (const auto id : sequence) instructions += cost(id);
        return instructions;
    }
    // Scalar replacement keeps a local record in registers when no pointer
    // holds its address, no access indexes it, and nothing but its loads and
    // stores names it.
    std::optional<EstimateAnalyses> local;
    if (!cached) cached = &local.emplace(function, hir_module, target);
    const auto& accesses = cached->accesses;
    std::vector<bool> replaced(function.slots.size());
    if (options.tree_sra) {
        for (const auto& slot : function.slots) {
            replaced[slot.id.value] =
                hir_module.type(slot.type).kind == hir::Type::Kind::Record &&
                !slot.is_volatile && !slot.physical_location && !slot.live_on_return &&
                (inlined_parameters || !slot.source_parameter) && !slot.result &&
                !accesses.addressed(slot.id);
        }
    }
    if (std::ranges::find(replaced, true) != replaced.end()) {
        for (const auto& value : values) {
            if (value.slot && value.kind != ValueKind::SlotAddress &&
                value.kind != ValueKind::Load && value.kind != ValueKind::Store &&
                value.kind != ValueKind::LifetimeStart && value.kind != ValueKind::LifetimeEnd)
                replaced[value.slot->value] = false;
            if (value.kind != ValueKind::PointerLoad && value.kind != ValueKind::PointerStore &&
                value.kind != ValueKind::IndexedLoad) continue;
            const auto access = accesses.access(value);
            if (access && access->address.base == MemoryAddress::Base::Slot &&
                access->address.index)
                replaced[access->address.id] = false;
        }
    }
    // The blocks that remain once branches on constants fold, in reverse
    // post-order, and the predecessors that reach each of them.
    const auto successors_of = [&](const ManagedBlock& block) {
        const auto& terminator = block.terminator;
        auto successors = std::span<const BlockId>(terminator.successors);
        if (terminator.kind == TerminatorKind::ConditionalBranch && successors.size() == 2)
            if (const auto truth = object_test(values[terminator.value->value]) ? UInt128{1} : known(*terminator.value))
                successors = successors.subspan(*truth == UInt128{} ? 1U : 0U, 1);
        return successors;
    };
    std::vector<bool> live(function.blocks.size());
    std::vector<std::vector<std::uint32_t>> reached_from(function.blocks.size());
    std::vector<std::uint32_t> order;
    {
        std::vector<std::pair<std::uint32_t, std::size_t>> stack{{function.entry.value, 0}};
        live[function.entry.value] = true;
        while (!stack.empty()) {
            auto& [block, next] = stack.back();
            const auto successors = successors_of(function.blocks[block]);
            if (next == successors.size()) {
                order.push_back(block);
                stack.pop_back();
                continue;
            }
            const auto successor = successors[next++].value;
            reached_from[successor].push_back(block);
            if (live[successor]) continue;
            live[successor] = true;
            stack.push_back({successor, 0});
        }
        std::reverse(order.begin(), order.end());
    }
    // Value numbering, as cleanup after inlining finds what was computed:
    // an operation done in a dominating block on the same values is that
    // operation, and a load of what an earlier access accessed takes its
    // value unless a store that may alias it, or a call or another effect,
    // comes between. Loads available and the values that promotable cells
    // hold flow into a block whose only predecessor is its immediate
    // dominator; a join keeps the cells that all its predecessors agree on.
    // The blocks go in preorder of the dominator tree, children in reverse
    // post-order, and the operations a block adds leave the table with its
    // subtree.
    struct Flow {
        std::vector<std::pair<MemoryAccess, std::uint32_t>> available;
        std::map<std::uint32_t, std::uint32_t> cells;
        std::uint32_t missing{UINT32_MAX};
    };
    same.resize(values.size());
    std::iota(same.begin(), same.end(), 0U);
    std::vector<std::optional<Flow>> ends(function.blocks.size());
    // Ask for a cell only at a load. A block records its own writes and
    // first reads, and memoizes any incoming values its successors need.
    // Edges go strictly backwards in visit order, even in loops.
    struct Query {
        std::uint32_t block;
        std::size_t next{};
        std::uint32_t common{UINT32_MAX};
    };
    std::vector<Query> queries;
    std::vector<bool> defined(function.slots.size());
    const auto read_cell = [&](std::uint32_t block, std::uint32_t cell, ValueId load) {
        auto& result = ends[block]->cells;
        if (const auto it = result.find(cell); it != result.end()) return it->second;
        // A first read without any prior definition needs no search.
        // Never fill the predecessor maps with absent cells. Remember
        // the last miss per block so sibling queries can stop there too.
        if (defined[cell]) queries.push_back({block});
        while (!queries.empty()) {
            auto& query = queries.back();
            const auto& from = reached_from[query.block];
            if (query.next < from.size()) {
                const auto pred = from[query.next];
                if (ends[pred]->missing == cell) break;
                const auto& cells = ends[pred]->cells;
                const auto found = cells.find(cell);
                if (found == cells.end()) {
                    queries.push_back({pred});
                    continue;
                }
                if (!query.next) query.common = found->second;
                else if (query.common != found->second) break;
                ++query.next;
                continue;
            }
            if (!query.next) break;
            const auto value = query.common;
            ends[query.block]->cells.emplace(cell, value);
            queries.pop_back();
            if (queries.empty()) return value;
        }
        // An absent value or disagreement propagates to the whole
        // pending path. At the load itself we now have a value.
        for (const auto& query : queries)
            if (query.block != block) ends[query.block]->missing = cell;
        queries.clear();
        defined[cell] = true;
        result.emplace(cell, load.value);
        return load.value;
    };
    // Equivalent operations are visible only within the defining
    // block's dominator subtree. Push their keys in traversal order so
    // leaving a block can pop a suffix, without allocating a tree node
    // and a separate vector for each instruction.
    struct Entry {
        std::size_t bucket, previous, start, length;
        std::uint32_t value;
    };
    std::vector<std::size_t> heads(values.size() + 1);
    std::vector<Entry> done;
    std::vector<std::uint64_t> words, key;
    const auto& dominators = cached->dominators;
    std::vector<std::size_t> position(function.blocks.size());
    for (std::size_t index = 0; index < order.size(); ++index) position[order[index]] = index;
    // The operation of a value without effects that only its operands and
    // symbol decide; a constant operand counts by its value.
    const auto operation = [&](const ManagedValue& value) {
        key.clear();
        const auto kind = static_cast<std::uint64_t>(value.kind);
        std::optional<std::uint64_t> opcode;
        switch (value.kind) {
        case ValueKind::GlobalAddress:
        case ValueKind::FunctionAddress:
        case ValueKind::SlotAddress:
            key = {kind, value.type.value,
                value.object ? value.object->value : value.callee ? value.callee->value
                : value.slot ? value.slot->value : UINT32_MAX};
            return true;
        case ValueKind::Unary: opcode = static_cast<std::uint64_t>(value.unary); break;
        case ValueKind::Binary: opcode = static_cast<std::uint64_t>(value.binary); break;
        case ValueKind::Cast: opcode = static_cast<std::uint64_t>(value.cast); break;
        case ValueKind::IndexedAddress:
        case ValueKind::Select:
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement: break;
        default: return false;
        }
        if (is_effectful_value(value)) return false;
        key.reserve(3 + 5 * value.operands.size());
        key.push_back(kind);
        key.push_back(value.type.value);
        if (opcode) key.push_back(*opcode);
        for (const auto operand : value.operands) {
            const auto& source = values[canonical(operand.value)];
            if (source.kind == ValueKind::ConstantInteger ||
                source.kind == ValueKind::ConstantFloating) {
                key.insert(key.end(), {1, static_cast<std::uint64_t>(source.kind), source.type.value,
                                       source.integer, source.integer_high});
            } else {
                key.insert(key.end(), {0, canonical(operand.value)});
            }
        }
        return true;
    };
    std::size_t total = 0;
    // A block to enter, or, with `leave`, the operations to drop with its
    // subtree.
    struct Visit {
        std::uint32_t block{};
        std::optional<std::size_t> leave;
    };
    std::vector<Visit> visits{{function.entry.value, {}}};
    while (!visits.empty()) {
        const auto [index, leave] = visits.back();
        visits.pop_back();
        if (leave) {
            while (done.size() > *leave) {
                const auto& entry = done.back();
                heads[entry.bucket] = entry.previous;
                words.resize(entry.start);
                done.pop_back();
            }
            continue;
        }
        visits.push_back({index, done.size()});
        std::vector<std::uint32_t> children;
        for (const auto child : dominators.children(BlockId{index}))
            if (live[child.value]) children.push_back(child.value);
        std::sort(children.begin(), children.end(), [&](std::uint32_t left, std::uint32_t right) {
            return position[left] > position[right];
        });
        for (const auto child : children) visits.push_back({child, {}});
        const auto& block = function.blocks[index];
        const auto before = total;
        auto& from = reached_from[index];
        // A back edge, or a predecessor in a subtree not yet visited,
        // makes the whole incoming set unknown for this estimate.
        if (std::ranges::any_of(from, [&](auto pred) { return !ends[pred]; })) from.clear();
        auto& state = ends[index].emplace();
        if (from.size() == 1 && dominators.immediate_dominator(BlockId{index}) == BlockId{from[0]})
            state.available = ends[from[0]]->available;
        for (const auto id : block.values) {
            const auto& value = values[id.value];
            const bool load = value.kind == ValueKind::Load ||
                              value.kind == ValueKind::PointerLoad ||
                              value.kind == ValueKind::GlobalLoad ||
                              value.kind == ValueKind::IndexedLoad;
            if (value.slot && (value.kind == ValueKind::Load || value.kind == ValueKind::Store) &&
                promotable_slot(function.slots[value.slot->value], hir_module)) {
                const auto cell = value.slot->value;
                if (value.kind == ValueKind::Store) {
                    defined[cell] = true;
                    state.cells[cell] = canonical(value.operands.back().value);
                } else {
                    same[id.value] = read_cell(index, cell, id);
                }
                continue;
            }
            if (operation(value)) {
                std::uint64_t hash = 0;
                for (auto word : key) hash = (hash ^ word) * 1099511628211ULL;
                const auto bucket = hash % heads.size();
                auto at = heads[bucket];
                while (at) {
                    const auto& entry = done[at - 1];
                    if (entry.length == key.size() &&
                        std::equal(key.begin(), key.end(), words.data() + entry.start)) break;
                    at = entry.previous;
                }
                if (at) {
                    same[id.value] = done[at - 1].value;
                    continue;
                }
                done.push_back({bucket, heads[bucket], words.size(), key.size(), id.value});
                heads[bucket] = done.size();
                words.insert(words.end(), key.begin(), key.end());
                total += cost(id);
                continue;
            }
            auto access = accesses.access(value);
            if (access && access->address.base == MemoryAddress::Base::Value)
                access->address.id = canonical(access->address.id);
            if (access && access->address.index)
                access->address.index = ValueId{canonical(access->address.index->value)};
            if (access && access->address.base == MemoryAddress::Base::Slot &&
                replaced[access->address.id])
                continue;
            if (load && access) {
                const auto found = std::find_if(
                    state.available.begin(), state.available.end(),
                    [&](const auto& entry) { return entry.first == *access; });
                if (found != state.available.end()) {
                    if (values[found->second].type == value.type) same[id.value] = found->second;
                    continue;
                }
                state.available.emplace_back(*access, id.value);
            } else if (!load && is_effectful_value(value) &&
                       value.kind != ValueKind::LifetimeStart &&
                       value.kind != ValueKind::LifetimeEnd) {
                if (access) {
                    std::erase_if(state.available, [&](const auto& earlier) {
                        return accesses.may_read_written(*access, earlier.first);
                    });
                    if (!value.operands.empty())
                        state.available.emplace_back(*access,
                                                     canonical(value.operands.back().value));
                } else {
                    state.available.clear();
                }
            }
            total += cost(id);
        }
        const auto& terminator = block.terminator;
        if ((terminator.kind == TerminatorKind::ConditionalBranch && !constant(*terminator.value) &&
             !object_test(values[terminator.value->value])) ||
            terminator.kind == TerminatorKind::Trap ||
            terminator.kind == TerminatorKind::IndirectBranch)
            ++total;
        if (!block_costs.empty()) block_costs[index] = total - before;
    }
    return total;
}

} // namespace

std::size_t estimated_instructions(const ManagedFunction& function, const hir::Module& hir_module,
                        const Subtarget& subtarget, const CompilerOptions& options,
                        std::span<const KnownArgument> arguments,
                        std::span<const ValueId> sequence,
                        std::span<std::optional<std::size_t>> block_costs,
                        bool inlined_parameters) {
    return estimate_body(function, hir_module, subtarget, options, arguments, sequence,
                         block_costs, inlined_parameters, nullptr);
}

namespace {

// What an operation takes beyond its estimate where the target has no
// instruction for it: a bit count becomes a sequence, and a misaligned word is
// put together from its parts.
std::size_t unpriced_instructions(const ManagedFunction& function, const ManagedValue& value,
                                  const hir::Module& hir_module, const Subtarget& subtarget,
                                  const CompilerOptions& options) {
    using I = IntrinsicOperation;
    if (value.kind == ValueKind::Intrinsic) {
        if (value.intrinsic != I::Clz && value.intrinsic != I::Ctz && value.intrinsic != I::Popcount &&
            value.intrinsic != I::Bswap) return 0;
        const auto bits = type_bits(hir_module, function.values[value.operands.front().value].type);
        return bits > 64 ? 8U : std::max(1U, scalar_bit_cost(value, bits, hir_module, subtarget)) - 1U;
    }
    const bool store = store_kind(value.kind);
    if (!value.memory_alignment || (!store && !load_kind(value.kind))) return 0;
    const auto type = store ? function.values[value.operands.back().value].type : value.type;
    if (hir_module.type(type).kind == hir::Type::Kind::Record || vector_type(hir_module, type)) return 0;
    const auto bytes = static_cast<unsigned>(storage_size(hir_module, type, subtarget.target()));
    const auto word = std::min(bytes, std::max(8U, subtarget.integer_register_bits()) / 8U);
    if (value.memory_alignment >= word ||
        subtarget.memory_access_instructions(options, {word, value.memory_alignment, store})) return 0;
    const auto parts = word / value.memory_alignment;
    return bytes / word * (store ? 2 : 3) * (parts - 1);
}

// The instructions that inlining `callee` with cost `cost` adds at `call`
// in `caller`: its cost less the call's own instructions, and less the loads
// and stores through an `out` or `inout` transport that become accesses of a
// cell of the caller that promotion removes.
std::ptrdiff_t inline_growth(const ManagedFunction& caller, const ManagedFunction& callee,
                             const ManagedValue& call, std::size_t cost, std::size_t call_cost,
                             const hir::Module& hir_module) {
    auto growth = static_cast<std::ptrdiff_t>(cost) - static_cast<std::ptrdiff_t>(call_cost);
    if (std::ranges::none_of(call.call_arguments, [](const auto& argument) { return argument.cell.has_value(); }))
        return growth;
    for (const auto& block : callee.blocks) {
        for (const auto id : block.values) {
            const auto& value = callee.values[id.value];
            if (value.kind != ValueKind::PointerLoad && value.kind != ValueKind::PointerStore)
                continue;
            const auto& address = callee.values[value.operands.front().value];
            if (address.kind != ValueKind::Parameter) continue;
            const auto& cell = call.call_arguments[address.parameter_index].cell;
            if (cell && promotable_slot(caller.slots[cell->value], hir_module)) --growth;
        }
    }
    return growth;
}

bool allocates_dynamic_stack(const ManagedFunction& function) {
    return std::any_of(function.values.begin(), function.values.end(),
                       [](const ManagedValue& value) {
                           return value.kind == ValueKind::DynamicAlloca;
                       });
}

// Why no call to the function can be inlined, if anything prevents it. Direct
// labels are inlined as ordinary blocks; a taken or exported label address
// needs the canonical body, and a patch identity keeps its single cell by
// suppressing optional inlining. Required inlining copies a patch, which the
// frontend keeps sinkless there; check_patch_owners diagnoses an identity
// that more than one emitted function keeps. Inlined operations take the
// caller's floating exception behavior, which therefore must be at least as
// strict as the callee's where the environment traps something.
std::optional<std::string> inline_blocker(const ManagedFunction& function,
                                          const hir::Function& entity,
                                          const hir::Function& caller,
                                          const hir::Module& hir_module,
                                          const CompilerOptions& options,
                                          bool naked_caller, bool mandatory) {
    if (replaceable(entity, options)) return "the callee definition is replaceable";
    const auto& environment = options.floating_environment;
    if (entity.variadic) return "the callee is variadic";
    if (environment.traps != 0 &&
        entity.exception_behavior.value_or(environment.behavior) >
            caller.exception_behavior.value_or(environment.behavior)) {
        return "its floating exception behavior is stricter than the caller's";
    }
    if (entity.naked) return "the callee is naked";
    if (entity.returns_twice()) return "the callee may return twice";
    for (const auto& parameter : entity.parameters) {
        if (parameter.physical_location &&
            *parameter.physical_location != "auto") {
            return "a parameter has an explicit location";
        }
    }
    // A manual interface copies output cells out after the body.
    if (hir::manual_interface(entity) &&
        std::any_of(entity.parameters.begin(), entity.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    })) {
        return "its output parameters belong to a manual interface";
    }
    for (const auto& slot : function.slots) {
        if (slot.physical_location) return "a local has an explicit location";
    }
    for (const auto label : entity.labels) {
        if (hir_module.labels[label.value].is_global)
            return "the callee defines a global label";
    }
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::LabelAddress)
            return "the callee takes a label address";
        if (value.kind == ValueKind::PatchValue && !mandatory)
            return "the callee contains a $::patch expression";
        if (value.must_tail) return "the callee contains a musttail call";
    }
    for (const auto& block : function.blocks) {
        if (block.terminator.kind == TerminatorKind::IndirectBranch)
            return "the callee contains a computed goto";
    }
    if (naked_caller && allocates_dynamic_stack(function))
        return "a naked function cannot allocate a variable-length array";
    return std::nullopt;
}

void replace_effect_inputs(ManagedFunction& function, EffectId from,
                           EffectId to) {
    for (auto& value : function.values) {
        if (value.effect_input == from) value.effect_input = to;
    }
    for (auto& effect : function.effects) {
        if (effect.input == from) effect.input = to;
        for (auto& incoming : effect.incoming) {
            if (incoming.effect == from) incoming.effect = to;
        }
    }
    for (auto& block : function.blocks) {
        if (block.terminator.effect == from) block.terminator.effect = to;
    }
}

} // namespace

// Replaces the call at `position` of block `site` with a copy of the callee.
// The callee's entry continues the site block, and its returns reach a
// continuation that receives the rest of the site block: the single return
// block, or a new block joining the returned values and effects. Parameters
// become the call's argument values, and an output parameter's transport
// pointer the caller's argument cell. A callee that allocates a
// variable-length array runs between a stack save and restore, as its own
// frame would. Returns the added blocks in layout order, the continuation
// last.
std::vector<BlockId> inline_call(ManagedFunction& caller, BlockId site,
                                 std::size_t position,
                                 const ManagedFunction& callee,
                                 const hir::Module& hir_module,
                                 std::span<const ValueId> removed_calls) {
    const auto call_id = caller.blocks[site.value].values[position];
    // Slot names use the ID the call would have after compaction.
    const auto ordinal = call_id.value - static_cast<std::uint32_t>(
        std::ranges::count_if(removed_calls, [&](ValueId id) { return id.value < call_id.value; }));
    const auto call = caller.values[call_id.value];
    const auto& entry = callee.blocks[callee.entry.value];

    // The call becomes an inline site of the caller, and the callee's own
    // sites nest inside it.
    const InlineSiteId inlined{static_cast<std::uint32_t>(caller.inline_sites.size())};
    const auto inlined_site = [&](std::optional<InlineSiteId> origin) {
        return origin ? InlineSiteId{inlined.value + 1 + origin->value} : inlined;
    };
    // Keep provenance on the position itself. For example, a new phi
    // takes a join block's position without belonging to its inline site.
    const auto inlined_location = [&](SourceLocation location) {
        location.inline_origin += inlined.value + 1;
        return location;
    };
    caller.inline_sites.push_back({callee.source, call.location, call.inline_site, call.call_probe});
    for (const auto& nested : callee.inline_sites)
        caller.inline_sites.push_back(
            {nested.callee, inlined_location(nested.location), inlined_site(nested.parent), nested.call_probe});
    const auto copy_probes = [&](const ManagedBlock& source, ManagedBlock& block) {
        for (auto probe : source.probes) {
            probe.site = inlined_site(probe.site);
            block.probes.push_back(probe);
        }
    };

    std::vector<std::optional<ValueId>> value_map(callee.values.size());
    std::vector<std::optional<SlotId>> cell_of(callee.values.size());
    for (const auto parameter : callee.parameters) {
        const auto& argument = call.call_arguments[
            callee.values[parameter.value].parameter_index];
        value_map[parameter.value] = argument.value;
        cell_of[parameter.value] = argument.cell;
    }
    // Dereferencing a transport pointer becomes a direct access of the cell,
    // which keeps the cell promotable; any other use takes its address.
    const auto cell_access =
        [&](const ManagedValue& value) -> std::optional<SlotId> {
        const bool store = value.kind == ValueKind::PointerStore;
        if ((!store && value.kind != ValueKind::PointerLoad) ||
            value.bit_field_region || !cell_of[value.operands.front().value]) {
            return std::nullopt;
        }
        const auto cell = *cell_of[value.operands.front().value];
        const auto& slot = caller.slots[cell.value];
        const bool typed =
            store ? representation_compatible(
                        hir_module,
                        callee.values[value.operands[1].value].type, slot.type)
                  : value.type == slot.type;
        if (!typed || value.is_volatile_access != slot.is_volatile)
            return std::nullopt;
        return cell;
    };
    std::vector<bool> addressed(callee.values.size());
    const auto note = [&](ValueId value) {
        if (cell_of[value.value]) addressed[value.value] = true;
    };
    for (const auto& value : callee.values) {
        for (std::size_t index = cell_access(value) ? 1 : 0;
             index < value.operands.size(); ++index) {
            note(value.operands[index]);
        }
        for (const auto& incoming : value.incoming) note(incoming.value);
    }
    for (const auto& block : callee.blocks)
        if (block.terminator.value) note(*block.terminator.value);

    const auto append = [&](ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(caller.values.size())};
        value.location = call.location;
        value.inline_site = call.inline_site;
        caller.values.push_back(std::move(value));
        return caller.values.back().id;
    };
    const auto chain = [&](ValueId operation, EffectId input) {
        ManagedEffect effect;
        effect.id = {static_cast<std::uint32_t>(caller.effects.size())};
        effect.location = call.location;
        effect.kind = EffectKind::Operation;
        effect.input = input;
        effect.operation = operation;
        caller.effects.push_back(effect);
        caller.values[operation.value].effect_input = input;
        caller.values[operation.value].effect_output = effect.id;
        return effect.id;
    };
    std::vector<ValueId> prefix;
    for (const auto parameter : callee.parameters) {
        if (!addressed[parameter.value]) continue;
        const auto cell = *cell_of[parameter.value];
        caller.slots[cell.value].address_taken = true;
        ManagedValue address;
        address.kind = ValueKind::SlotAddress;
        address.type = callee.values[parameter.value].type;
        address.slot = cell;
        value_map[parameter.value] = append(std::move(address));
        prefix.push_back(*value_map[parameter.value]);
    }
    const bool dynamic = allocates_dynamic_stack(callee);
    auto head = *call.effect_input;
    std::optional<ValueId> mark;
    if (dynamic) {
        ManagedValue save;
        save.kind = ValueKind::DynamicStackSave;
        save.type = *hir_module.builtin(BuiltinType::Uptr);
        mark = append(std::move(save));
        head = chain(*mark, head);
        prefix.push_back(*mark);
    }

    std::vector<std::uint32_t> returns;
    for (const auto& block : callee.blocks) {
        if (block.terminator.kind == TerminatorKind::Return)
            returns.push_back(block.id.value);
    }
    // Clones are numbered in the callee's block order. The entry has no
    // predecessors: its effect is the function entry.
    std::vector<ValueId> order;
    for (const auto& block : callee.blocks) {
        for (const auto id : block.values) {
            if (callee.values[id.value].kind != ValueKind::Parameter)
                order.push_back(id);
        }
    }
    auto next_value = static_cast<std::uint32_t>(caller.values.size());
    for (const auto id : order) value_map[id.value] = ValueId{next_value++};
    std::vector<BlockId> block_map(callee.blocks.size());
    auto next_block = static_cast<std::uint32_t>(caller.blocks.size());
    for (std::size_t index = 0; index < callee.blocks.size(); ++index) {
        block_map[index] =
            index == callee.entry.value ? site : BlockId{next_block++};
    }
    const auto join = returns.size() == 1 ? block_map[returns.front()]
                                          : BlockId{next_block++};
    std::vector<std::optional<EffectId>> effect_map(callee.effects.size());
    auto next_effect = static_cast<std::uint32_t>(caller.effects.size());
    for (std::size_t index = 0; index < callee.effects.size(); ++index) {
        effect_map[index] = index == entry.effect.value
                                ? head
                                : EffectId{next_effect++};
    }
    const auto slot_base = static_cast<std::uint32_t>(caller.slots.size());

    for (const auto id : order) {
        const auto& source = callee.values[id.value];
        auto clone = source;
        clone.id = *value_map[id.value];
        clone.location = inlined_location(source.location);
        clone.inline_site = inlined_site(source.inline_site);
        if (const auto cell = cell_access(source)) {
            clone.kind = source.kind == ValueKind::PointerLoad
                             ? ValueKind::Load
                             : ValueKind::Store;
            clone.slot = cell;
            clone.memory_alignment = 0;
            clone.operands.erase(clone.operands.begin());
        } else if (clone.slot) {
            clone.slot = SlotId{slot_base + clone.slot->value};
        }
        for (auto& operand : clone.operands) operand = *value_map[operand.value];
        for (auto& argument : clone.call_arguments) {
            if (argument.value) argument.value = value_map[argument.value->value];
            if (argument.cell)
                argument.cell = SlotId{slot_base + argument.cell->value};
        }
        for (auto& incoming : clone.incoming) {
            incoming.predecessor = block_map[incoming.predecessor.value];
            incoming.value = *value_map[incoming.value.value];
        }
        if (clone.effect_input)
            clone.effect_input = effect_map[clone.effect_input->value];
        if (clone.effect_output)
            clone.effect_output = effect_map[clone.effect_output->value];
        caller.values.push_back(std::move(clone));
    }
    for (std::size_t index = 0; index < callee.effects.size(); ++index) {
        if (index == entry.effect.value) continue;
        auto effect = callee.effects[index];
        effect.id = *effect_map[index];
        effect.location = inlined_location(effect.location);
        if (effect.input) effect.input = effect_map[effect.input->value];
        if (effect.operation) effect.operation = value_map[effect.operation->value];
        for (auto& incoming : effect.incoming) {
            incoming.predecessor = block_map[incoming.predecessor.value];
            incoming.effect = *effect_map[incoming.effect.value];
        }
        caller.effects.push_back(std::move(effect));
    }
    for (const auto& source : callee.slots) {
        auto slot = source;
        slot.id = SlotId{slot_base + source.id.value};
        slot.location = inlined_location(source.location);
        slot.name = "$inline." + std::to_string(callee.source.value) + "." +
                    std::to_string(ordinal) + "." + source.name;
        slot.source_parameter.reset();
        caller.slots.push_back(std::move(slot));
    }

    const auto remap = [&](ManagedTerminator terminator) {
        terminator.location = inlined_location(terminator.location);
        terminator.inline_site = inlined_site(terminator.inline_site);
        if (terminator.value) terminator.value = value_map[terminator.value->value];
        for (auto& successor : terminator.successors)
            successor = block_map[successor.value];
        terminator.effect = *effect_map[terminator.effect.value];
        return terminator;
    };
    // The call's continuation takes the assignments after the call along
    // with their anchors. A binding immediately after the call follows
    // the inlined return, even if the call itself was its nearest anchor.
    std::vector<std::size_t> continuation_bindings;
    if (!caller.debug_bindings.empty()) {
        const auto& values = caller.blocks[site.value].values;
        const auto after_call = values.begin() + static_cast<std::ptrdiff_t>(position);
        for (std::size_t index = 0; index < caller.debug_bindings.size(); ++index) {
            auto& binding = caller.debug_bindings[index];
            if (binding.block != site || binding.after.empty()) continue;
            for (const auto anchor : binding.after) {
                const auto found = std::find(values.begin(), values.end(), anchor);
                if (found == values.end()) continue;
                if (found >= after_call) continuation_bindings.push_back(index);
                break;
            }
        }
    }
    const auto variable_base = static_cast<std::uint32_t>(caller.debug_variables.size());
    for (std::uint32_t index = 0; index < callee.debug_variables.size(); ++index) {
        auto variable = callee.debug_variables[index];
        variable.argument = inline_debug_argument(caller, call, variable);
        if (!variable.inline_site) variable.origin = index;
        variable.location = inlined_location(variable.location);
        variable.inline_site = inlined_site(variable.inline_site);
        if (variable.slot) variable.slot = SlotId{slot_base + variable.slot->value};
        if (variable.fragment) variable.fragment->variable.value += variable_base;
        caller.debug_variables.push_back(std::move(variable));
    }

    std::vector<ValueId> rest;
    ManagedTerminator continuation;
    {
        auto& block = caller.blocks[site.value];
        rest.assign(block.values.begin() + static_cast<std::ptrdiff_t>(position) + 1,
                    block.values.end());
        continuation = std::move(block.terminator);
        block.values.resize(position);
        block.values.insert(block.values.end(), prefix.begin(), prefix.end());
        for (const auto& binding : callee.debug_bindings) {
            if (callee.debug_variables[binding.variable.value].output_channel) continue;
            DebugBinding copy{DebugVariableId{variable_base + binding.variable.value},
                              binding.value ? value_map[binding.value->value] : std::nullopt,
                              block_map[binding.block.value], {}, {}, binding.constant};
            const auto copy_anchors = [&](const std::vector<ValueId>& from, std::vector<ValueId>& to) {
                for (const auto anchor : from) {
                    if (callee.values[anchor.value].kind != ValueKind::Parameter && value_map[anchor.value])
                        to.push_back(*value_map[anchor.value]);
                }
            };
            copy_anchors(binding.after, copy.after);
            copy_anchors(binding.before, copy.before);
            if (binding.block == callee.entry && copy.after.empty() && !block.values.empty())
                copy.after.push_back(block.values.back());
            caller.debug_bindings.push_back(std::move(copy));
        }
        for (const auto id : entry.values) {
            if (callee.values[id.value].kind != ValueKind::Parameter)
                block.values.push_back(*value_map[id.value]);
        }
        if (call.call_probe)
            block.probes.push_back({call.call_probe, call.inline_site, sample::ProbeKind::InlineCall});
        copy_probes(entry, block);
        block.terminator = remap(entry.terminator);
    }
    for (const auto& source : callee.blocks) {
        if (source.id == callee.entry) continue;
        ManagedBlock block;
        block.id = block_map[source.id.value];
        block.location = inlined_location(source.location);
        copy_probes(source, block);
        for (const auto id : source.values) block.values.push_back(*value_map[id.value]);
        for (const auto predecessor : source.predecessors)
            block.predecessors.push_back(block_map[predecessor.value]);
        block.terminator = remap(source.terminator);
        block.effect = *effect_map[source.effect.value];
        caller.blocks.push_back(std::move(block));
    }

    std::optional<ValueId> returned;
    EffectId resume;
    if (returns.size() == 1) {
        const auto& exit = caller.blocks[join.value].terminator;
        returned = exit.value;
        resume = exit.effect;
    } else {
        ManagedBlock block;
        block.id = join;
        block.location = call.location;
        ManagedEffect effect;
        effect.id = {static_cast<std::uint32_t>(caller.effects.size())};
        effect.location = call.location;
        effect.kind = EffectKind::Phi;
        ManagedValue phi;
        phi.kind = ValueKind::Phi;
        phi.type = call.type;
        for (const auto index : returns) {
            auto& exit = caller.blocks[block_map[index].value];
            block.predecessors.push_back(exit.id);
            effect.incoming.push_back({exit.id, exit.terminator.effect});
            if (exit.terminator.value)
                phi.incoming.push_back({exit.id, *exit.terminator.value});
            exit.terminator.kind = TerminatorKind::Branch;
            exit.terminator.value.reset();
            exit.terminator.successors = {join};
        }
        block.effect = effect.id;
        resume = effect.id;
        caller.effects.push_back(std::move(effect));
        // Without a return the continuation is unreachable; its zero-input
        // phi only stands for the result until unreachable blocks go.
        if (!void_type(hir_module, call.type)) {
            returned = append(std::move(phi));
            block.values.push_back(*returned);
        }
        caller.blocks.push_back(std::move(block));
    }
    if (dynamic) {
        ManagedValue restore;
        restore.kind = ValueKind::DynamicStackRestore;
        restore.type = *hir_module.builtin(BuiltinType::Void);
        restore.operands = {*mark};
        const auto id = append(std::move(restore));
        resume = chain(id, resume);
        caller.blocks[join.value].values.push_back(id);
    }
    {
        auto& block = caller.blocks[join.value];
        for (const auto index : continuation_bindings) {
            auto& binding = caller.debug_bindings[index];
            binding.block = join;
            std::erase_if(binding.after, [&](ValueId id) {
                return std::find(rest.begin(), rest.end(), id) == rest.end();
            });
            if (!block.values.empty()) binding.after.push_back(block.values.back());
        }
        block.values.insert(block.values.end(), rest.begin(), rest.end());
        block.terminator = continuation;
    }
    if (join != site) {
        for (const auto successor : continuation.successors) {
            auto& block = caller.blocks[successor.value];
            std::replace(block.predecessors.begin(), block.predecessors.end(),
                         site, join);
            for (auto& incoming : caller.effects[block.effect.value].incoming)
                if (incoming.predecessor == site) incoming.predecessor = join;
            for (const auto id : block.values) {
                for (auto& incoming : caller.values[id.value].incoming)
                    if (incoming.predecessor == site) incoming.predecessor = join;
            }
        }
    }
    replace_effect_inputs(caller, *call.effect_output, resume);
    if (returned) replace_value_uses(caller, call_id, *returned);
    // Until the values are compacted, analyses that sweep all of them must
    // not see the call pass anything.
    ManagedValue removed;
    removed.id = call_id;
    removed.kind = ValueKind::Undefined;
    removed.type = call.type;
    removed.location = call.location;
    caller.values[call_id.value] = std::move(removed);

    std::vector<BlockId> added;
    for (const auto& block : callee.blocks) {
        const auto id = block_map[block.id.value];
        if (id != site && id != join) added.push_back(id);
    }
    if (join != site) added.push_back(join);
    return added;
}

namespace {

// A splice replaces its call with an inert value and leaves its effect
// unreferenced. Once the initial body is clean, subsequent splices can
// leave these holes until the walk finishes. Keep block order current for
// the ranking tie break and compact immediately if anything else died.
struct InlineCleanup {
    bool clean{};
    std::vector<ValueId> removed;

    void finish(ManagedFunction& body) {
        if (clean && removed.empty()) return;
        compact_effects(body);
        compact_managed_values(body);
        removed.clear();
        clean = true;
    }

    void splice(ManagedFunction& body, ValueId call, bool other_changes) {
        const auto blocks = body.blocks.size();
        prune_unreachable_blocks(body);
        removed.push_back(call);
        if (!clean || other_changes || blocks != body.blocks.size()) finish(body);
    }
};

// The direct calls of each function of the group, the functions that each
// one calls, and whether anything but those calls keeps a function's body:
// its linkage or attributes, an alias, a label that others can reach, a
// patch, or its address in code or data.
struct CallSites {
    std::vector<unsigned> calls;
    std::vector<bool> kept;
    std::vector<std::vector<hir::FunctionId>> edges;
};

// Only the caller's body changes after a called-once splice. Keep the
// reference-bearing operands of the other bodies for the next graph scan.
struct InlineReferences {
    std::vector<ValueId> in_body;
    std::vector<ValueId> in_blocks;
    std::vector<std::pair<BlockId, std::size_t>> direct_calls;
    bool patch_sink{};
};

using InlineReferenceCache = std::vector<std::optional<InlineReferences>>;

const InlineReferences& inline_references(const ManagedFunction& body, InlineReferenceCache& cache) {
    auto& found = cache[body.source.value];
    if (found) return *found;
    auto& references = found.emplace();
    const auto names_function = [](const ManagedValue& value) {
        return value.callee || value.label || value.rare->patch_initial_address;
    };
    for (const auto& value : body.values) {
        if (names_function(value)) references.in_body.push_back(value.id);
        references.patch_sink |= value.rare->patch_sink.has_value();
    }
    for (const auto& block : body.blocks) {
        for (std::size_t position = 0; position < block.values.size(); ++position) {
            const auto id = block.values[position];
            const auto& value = body.values[id.value];
            if (names_function(value) || value.rare->patch_sink) references.in_blocks.push_back(id);
            if (value.kind == ValueKind::Call && value.callee && !value.must_tail)
                references.direct_calls.emplace_back(block.id, position);
        }
    }
    return references;
}

void discard_unreferenced_functions(ManagedModule& module, hir::Module& hir_module,
                                    const data::Module& data_module, InlineReferenceCache* cache);

CallSites count_call_sites(const ManagedModule& module, const hir::Module& hir_module,
                           const data::Module& data_module, InlineReferenceCache* cache = nullptr) {
    CallSites sites{std::vector<unsigned>(hir_module.functions.size()),
                    std::vector<bool>(hir_module.functions.size()),
                    std::vector<std::vector<hir::FunctionId>>(hir_module.functions.size())};
    auto& calls = sites.calls;
    auto& kept = sites.kept;
    auto& edges = sites.edges;
    std::unordered_set<std::string_view> aliases;
    for (const auto& function : hir_module.functions) {
        if (function.alias_target) aliases.insert(*function.alias_target);
        if (function.weakref_target) aliases.insert(*function.weakref_target);
    }
    for (const auto& object : hir_module.objects) {
        if (object.alias_target) aliases.insert(*object.alias_target);
        if (object.weakref_target) aliases.insert(*object.weakref_target);
    }
    const auto keep_address = [&](const data::AddressConstant& address) {
        if (address.function) kept[address.function->value] = true;
        if (address.label) kept[hir_module.labels[address.label->value].owner.value] = true;
    };
    for (const auto& object : data_module.objects) {
        if (object.address) keep_address(*object.address);
        for (const auto& relocation : object.relocations) keep_address(relocation.address);
    }
    for (const auto& label : hir_module.labels)
        if (label.is_global) kept[label.owner.value] = true;
    for (const auto& function : module.functions) {
        const auto& entity = hir_module.function(function.source);
        kept[function.source.value] = kept[function.source.value] ||
            entity.linkage == Linkage::Global || entity.used || entity.retain ||
            entity.weak || entity.fixed_address || aliases.contains(entity.link_symbol);
        const auto count = [&](ValueId id) {
            const auto& value = function.values[id.value];
            if (value.callee) {
                if (value.kind == ValueKind::Call) {
                    ++calls[value.callee->value];
                    edges[function.source.value].push_back(*value.callee);
                } else {
                    kept[value.callee->value] = true;
                }
            }
            if (value.label) kept[hir_module.labels[value.label->value].owner.value] = true;
            if (value.rare->patch_sink) kept[function.source.value] = true;
            if (value.rare->patch_initial_address) keep_address(*value.rare->patch_initial_address);
        };
        if (cache) {
            for (const auto id : inline_references(function, *cache).in_blocks) count(id);
        } else {
            for (const auto& block : function.blocks)
                for (const auto id : block.values) count(id);
        }
    }
    return sites;
}

// Follow only ordinary paths from possible outside entries. Recursion
// alone does not make a cold group of private functions hot.
void infer_cold_functions(const ManagedModule& module, hir::Module& hir, const data::Module& data) {
    const auto sites = count_call_sites(module, hir, data);
    std::vector<const ManagedFunction*> bodies(hir.functions.size());
    std::vector<bool> warm(hir.functions.size());
    std::vector<const ManagedFunction*> pending;
    const auto visit = [&](hir::FunctionId id) {
        if (!bodies[id.value] || warm[id.value] ||
            hir.function(id).temperature == hir::FunctionTemperature::Cold) return;
        warm[id.value] = true;
        pending.push_back(bodies[id.value]);
    };
    for (const auto& body : module.functions) {
        const auto id = body.source;
        const auto& entity = hir.function(id);
        bodies[id.value] = &body;
        if (sites.kept[id.value] || !sites.calls[id.value] || entity.address_taken || entity.mergeable ||
            entity.temperature == hir::FunctionTemperature::Hot) visit(id);
    }
    while (!pending.empty()) {
        const auto& body = *pending.back();
        pending.pop_back();
        if (sites.edges[body.source.value].empty()) continue;
        const auto rare = rare_blocks(body, hir);
        for (const auto& block : body.blocks) {
            if (rare[block.id.value]) continue;
            for (const auto id : block.values) {
                const auto& value = body.values[id.value];
                if (value.kind == ValueKind::Call && value.callee) visit(*value.callee);
            }
        }
    }
    for (const auto& body : module.functions)
        if (!warm[body.source.value]) hir.function(body.source).temperature = hir::FunctionTemperature::Cold;
}

// Makes calls direct where inlining shows what function a pointer holds.
struct CallBinder {
    const hir::Module& hir_module;
    const Subtarget& subtarget;
    const CompilerOptions& options;
    std::optional<ConstantObjects> objects{};
    bool enabled{};

    CallBinder(const ManagedModule& module, const hir::Module& hir, const Subtarget& target,
               const CompilerOptions& settings, const data::Module* data_module)
        : hir_module(hir), subtarget(target), options(settings),
          enabled(settings.tree_ccp && std::ranges::any_of(module.functions, has_indirect_calls)) {
        if (enabled && data_module) objects.emplace(hir, *data_module, settings);
    }

    // Returns the functions that calls of `function` name from now on.
    std::vector<hir::FunctionId> operator()(ManagedFunction& function) const {
        if (!enabled) return {};
        return bind_known_calls(function, hir_module, subtarget.target(), objects ? &*objects : nullptr);
    }

    // Removes what only the bound calls read: an address that remains would
    // keep its function's body.
    void clean(ManagedFunction& function) const {
        if (!options.tree_dce) return;
        remove_dead_values(function, hir_module, options.floating_environment);
        if (!options.tree_dse) return;
        eliminate_dead_stores(function);
        remove_dead_values(function, hir_module, options.floating_environment);
    }
};

struct InlineWalkBudget {
    std::optional<std::uint64_t> group;
    std::vector<std::size_t> expanded_units;
};

std::vector<std::optional<std::size_t>> inline_managed_calls(ManagedModule& module,
                          hir::Module& hir_module,
                          const Subtarget& subtarget,
                          const CompilerOptions& options,
                          Diagnostics& diagnostics,
                          const data::Module* data_module,
                          const CallTransport& call_transport,
                          const CallBinder& binder,
                          InlineWalkBudget& spend,
                          InlineBudgetUsage* usage,
                          std::span<const std::optional<InlineSiteId>> revisit = {},
                          const std::unordered_map<std::uint32_t, ManagedFunction>* headers = nullptr) {
    const auto ordinary_limit =
        static_cast<std::size_t>(options.inline_unit_limit);
    const auto* inline_limit = find_resolved_option(options, "f.inline-limit");
    const bool preset_limit = !headers && inline_limit && inline_limit->origin == OptionOrigin::Preset;
    const bool speed = preset_limit && options.optimize_for == OptimizationGoal::Speed;
    const bool size_limit = preset_limit &&
        (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
    // Counting eliminated field moves is a poorer proxy for bytes when
    // the target can fold memory operands into other instructions.
    const bool record_size = size_limit && options.risc_cisc_balance <= 50;
    const auto outside_limit =
        static_cast<std::size_t>(options.inline_growth_outside_loops);
    const auto callee_limit = static_cast<std::size_t>(options.inline_callee_growth);
    const auto large = std::max<std::size_t>(1, options.inline_large_function);
    const auto hot_limit = static_cast<std::size_t>(options.inline_hot_limit);
    const auto cold_ws = options.inline_cold_ws_permille;
    const auto working_set_count = [&](unsigned permille) {
        return sample_working_set_count(module, permille);
    };
    const auto cold_count = working_set_count(cold_ws);
    const auto hot_count = cold_ws == 990 ? cold_count : working_set_count(hot_limit ? 990 : 0);
    // A call's own instructions: the call, and the transport of its
    // arguments and result through the callee's interface.
    struct CallCost {
        std::size_t own{};
        bool record_parameters{};
        bool integer_leaf{};
    };
    std::unordered_map<std::uint32_t, CallCost> call_costs;
    const auto call_cost = [&](const ManagedValue& call, const ManagedFunction& callee) {
        const auto [found, added] = call_costs.try_emplace(call.callee->value);
        if (added) {
            const auto transport = call_transport
                ? call_transport(hir_module.function(*call.callee)) : std::nullopt;
            found->second.own = 1 + transport.value_or(call.call_arguments.size());
            found->second.record_parameters = !headers && options.tree_sra &&
                std::ranges::any_of(callee.parameters, [&](ValueId id) {
                    return record_value_type(hir_module, callee.values[id.value].type);
                });
            if (size_limit && found->second.record_parameters && callee.blocks.size() == 1) {
                // A scalar projection can fold a single field into its user
                // even on targets that normally keep record calls for size.
                found->second.integer_leaf = integer_type(hir_module, callee.result_type) &&
                    std::ranges::none_of(callee.values, [](const auto& value) {
                        return value.kind == ValueKind::Call;
                    });
                if (record_size && transport) {
                    // An indirect channel counts just the address. In a
                    // straight-line body the words in the argument and
                    // result cells are also candidates for promotion.
                    const auto word = subtarget.integer_register_bits() / 8U;
                    const auto words = [&](hir::TypeId type) -> std::size_t {
                        if (!record_value_type(hir_module, type)) return 1;
                        const auto bytes = storage_size(hir_module, type, subtarget.target());
                        return bytes / word + (bytes % word != 0);
                    };
                    auto traffic = record_value_type(hir_module, callee.result_type)
                        ? words(callee.result_type) : 0;
                    for (auto id : callee.parameters) traffic += words(callee.values[id.value].type);
                    // A large object may travel in a loop. Never credit
                    // more copy work than the ordinary body limit.
                    found->second.own = std::max(found->second.own, 1 + std::min(traffic, ordinary_limit));
                }
            }
        }
        return found->second;
    };
    const std::size_t expansion_multiplier =
        options.optimize_for == OptimizationGoal::Speed
            ? 8U
            : options.optimize_for == OptimizationGoal::Size ? 4U : 2U;
    const auto expansion_limit =
        std::max<std::size_t>(12, ordinary_limit * expansion_multiplier);
    // The calls that remain to each function, and whether its body would
    // stay once all of them are inlined.
    std::optional<CallSites> sites;
    // Inlined copies of a failing call share its source position.
    std::set<std::pair<std::pair<const SourceFile*, std::size_t>, std::string>>
        reported;
    const auto report = [&](SourceLocation location, std::string message) {
        if (reported.insert({{location.file, location.offset}, message}).second)
            diagnostics.error(location, message);
    };

    struct SiteCost {
        std::size_t callee_revision{};
        std::size_t cost{};
        std::ptrdiff_t growth{};
        std::optional<bool> packs{};
    };
    struct Caller {
        ManagedFunction& body;
        std::ptrdiff_t size;
        std::unordered_map<std::uint32_t, SiteCost> prices;
        std::size_t expanded_units{};
        std::size_t expansion_allowance{};
        std::vector<BlockId> layout;
        std::unordered_map<std::uint32_t, std::string> failures;
        std::vector<unsigned> loop_depth;
        std::vector<bool> rare;
        bool changed{};
        bool indirect{};
        bool bound{};
        bool priced{};
        bool constant_control{};
        std::size_t composed_values{};
        InlineCleanup cleanup;

        Caller(ManagedFunction& function, std::ptrdiff_t estimate) : body(function), size(estimate) {}
    };
    struct Candidate {
        std::size_t caller{};
        std::uint32_t block;
        std::size_t position;
        std::size_t cost;
        std::size_t own;
        bool mandatory;
        bool hot;
        std::uint64_t bytes{};
        std::uint64_t benefit{};
        std::size_t credit{};
        bool needs_pack{};
        // The call goes through a pointer: a test for the callee precedes it.
        bool guarded{};
        bool fits_call{};
        // What the caller's expansion budget is charged.
        std::size_t operations{};
    };
    const bool reporting = options.print_inlining && data_module;
    const auto instruction_bytes = subtarget.target().cost_model.inline_instruction_bytes;
    const auto decision = [&](const ManagedFunction& caller, const ManagedValue& call,
                              const Candidate* candidate, std::string_view reason) {
        const auto location = written_location(call.location);
        auto& out = options.listing ? *options.listing : std::cerr;
        out << "inline-call\t" << hir_module.function(caller.source).link_symbol
            << '\t' << hir_module.function(*call.callee).link_symbol
            << '\t' << location.line;
        if (candidate) {
            out << '\t' << candidate->bytes << '\t' << candidate->benefit
                << '\t' << reason << '\t' << (candidate->hot ? "hot" : "ordinary")
                << '\t' << candidate->cost * instruction_bytes
                << '\t' << candidate->own * instruction_bytes
                << '\t' << candidate->credit * instruction_bytes;
        } else {
            out << "\t-\t-\t" << reason << "\t-\t-\t-\t-";
        }
        out << '\n';
    };
    auto& budget = spend.group;
    const bool relative = data_module && options.inline_functions &&
                          !options.inline_group_growth && options.inline_unit_growth &&
                          (budget || revisit.empty());
    if (relative && revisit.empty()) budget = 0;
    // With no group queue the source-order walk normally interleaves
    // required and ordinary calls. At size, give required calls a pass
    // of their own so dead alternatives cannot spend the caller's limit.
    const bool fold_required = !budget && data_module && !headers && revisit.empty() &&
        options.optimize_for == OptimizationGoal::Size && !module.sample_profile &&
        options.inline_functions && options.tree_ccp && options.tree_copy_prop &&
        std::ranges::any_of(module.functions, [&](const auto& body) {
            return has_function_attribute(hir_module.function(body.source), "always_inline");
        });
    if (data_module && !fold_required) sites = count_call_sites(module, hir_module, *data_module);
    const auto visits = [&](hir::FunctionId caller) {
        return revisit.empty() || revisit[caller.value].has_value();
    };
    std::vector<std::size_t> revisions(hir_module.functions.size());
    std::vector<std::optional<std::size_t>> body_costs(revisions.size());
    // The estimated instructions that a call of the body runs, times
    // `entry_visits`, with the loop estimate for its blocks.
    constexpr std::uint64_t entry_visits = 1024, most_visits = std::uint64_t{1} << 30;
    std::vector<std::optional<std::uint64_t>> run_times(revisions.size());
    std::vector<std::unique_ptr<EstimateAnalyses>> analyses;
    // The cost of a body at a revision with the constants that a call passes.
    std::map<std::vector<std::uint64_t>, std::size_t> constant_costs;
    std::vector<std::optional<bool>> required_edges(revisions.size());
    // What keeps an optional call from taking a body, while that stands.
    std::vector<std::optional<std::optional<std::string>>> blockers(hir_module.functions.size());
    // A fitter starts each walk on a fresh copy of the same lowering. A
    // splice invalidates its caller's original body and call-site identities.
    auto* original = budget && revisit.empty() && module.fit_cache
        ? &module.fit_cache->inline_prices : nullptr;
    if (original) original->resize(revisions.size());
    // Size and time use the same estimate. Keep the block contributions
    // until ranking asks for the frequency-weighted sum, at most once.
    const bool rank_time = relative && !module.sample_profile;
    std::vector<std::vector<std::optional<std::size_t>>> contributions(revisions.size());
    std::vector<std::vector<std::uint64_t>> frequencies(revisions.size());
    const auto body_cost = [&](const ManagedFunction& body) {
        // A partial inline body shares the source ID of the full function.
        if (headers && !budget && headers->contains(body.source.value))
            return estimated_instructions(body, hir_module, body.processor(subtarget), options);
        const auto id = body.source.value;
        auto& cost = body_costs[id];
        if (cost) return *cost;
        auto* initial = original && !revisions[id] ? &(*original)[id].body : nullptr;
        if (initial && *initial) {
            cost = *initial;
        } else {
            auto& blocks = contributions[id];
            if (rank_time) blocks.resize(body.blocks.size());
            cost = estimated_instructions(body, hir_module, body.processor(subtarget), options, {}, {}, blocks);
            if (initial) *initial = cost;
        }
        return *cost;
    };
    // A speed goal can leave the extra cost of software floating point
    // to the group budget only when the group actually has one.
    const bool software_floats = budget && options.optimize_for == OptimizationGoal::Speed &&
        subtarget.target().software_float_expansion &&
        software_float_width(subtarget.target().software_float_expansion(subtarget, true), 64);
    std::map<std::pair<std::uint32_t, std::size_t>, std::size_t> software_sizes;
    const auto software_size = [&](const ManagedFunction& body) {
        if (!software_floats) return std::size_t{0};
        const auto [found, added] = software_sizes.try_emplace({body.source.value, revisions[body.source.value]});
        if (added) {
            for (const auto& block : body.blocks) {
                for (const auto id : block.values) {
                    const auto size = inline_float_instructions(body, hir_module, body.processor(subtarget),
                                                                options, body.values[id.value]);
                    if (size) found->second += size - 1;
                }
            }
        }
        return found->second;
    };
    const auto run_time = [&](const ManagedFunction& body) {
        auto& time = run_times[body.source.value];
        if (time) return *time;
        const auto id = body.source.value;
        auto& costs = contributions[id];
        if (costs.empty()) {
            costs.resize(body.blocks.size());
            body_costs[id] = estimated_instructions(body, hir_module, body.processor(subtarget), options, {}, {}, costs);
        }
        auto& visited = frequencies[id];
        visited = block_frequencies(module, body, hir_module, entry_visits);
        std::uint64_t sum = entry_visits;
        for (std::size_t block = 0; block < costs.size(); ++block)
            if (costs[block]) sum += *costs[block] * std::min(visited[block], most_visits);
        costs.clear();
        time = std::min(sum, most_visits * entry_visits);
        return *time;
    };
    const auto no_body = module.functions.size();
    // Only a percentage budget needs every original body size.
    const bool price_all = relative && revisit.empty();
    if (price_all && worker_count(no_body, options.jobs) > 1)
        run_jobs(no_body, options.jobs, [&](std::size_t index) {
            (void)body_cost(module.functions[index]);
        });
    std::vector<std::size_t> body_index(hir_module.functions.size(), no_body);
    for (std::size_t i = 0; i < module.functions.size(); ++i)
        body_index[module.functions[i].source.value] = i;
    const auto find_body = [&](hir::FunctionId id) -> const ManagedFunction* {
        if (headers) {
            const auto found = headers->find(id.value);
            if (found != headers->end()) return &found->second;
        }
        const auto index = body_index[id.value];
        return index == no_body ? nullptr : &module.functions[index];
    };
    const auto initialize = [&](std::size_t index) {
        auto& caller = module.functions[index];
        const auto cost = price_all ? body_cost(caller) : 0;
        Caller state{caller, static_cast<std::ptrdiff_t>(cost)};
        state.priced = price_all || !options.inline_functions;
        // One iteration of a computed dispatch visits just one handler.
        // Allow a small helper per target, counting the widest dispatch
        // only once even when every handler ends with its own jump.
        state.expansion_allowance = expansion_limit;
        if (speed && !caller.labels.empty())
            for (const auto& block : caller.blocks)
                if (block.terminator.kind == TerminatorKind::IndirectBranch)
                    state.expansion_allowance = std::max(state.expansion_allowance,
                        block.terminator.successors.size() * ordinary_limit);
        state.indirect = binder.enabled && has_indirect_calls(caller);
        if (!spend.expanded_units.empty()) state.expanded_units = spend.expanded_units[caller.source.value];
        return state;
    };
    const auto loop_depth = [](Caller& state, std::uint32_t block) {
        if (state.loop_depth.empty()) {
            const DominatorTree dominators(state.body);
            const LoopForest forest(state.body, dominators);
            state.loop_depth.resize(state.body.blocks.size());
            for (const auto& loop : forest.loops())
                for (const auto member : loop.blocks) ++state.loop_depth[member];
        }
        return state.loop_depth[block];
    };
    // The usual target of a hot indirect call can be inlined behind a test.
    std::optional<SampledTargets> targets;
    if (module.sample_profile && options.inline_functions && options.tree_ccp && !headers && data_module &&
        hot_limit && hot_count) targets.emplace(module, hir_module);
    const auto usual_target = [&](const ManagedFunction& caller, const ManagedValue& call)
        -> std::optional<ManagedValue> {
        if (!targets || call.kind != ValueKind::Call || !call.call_signature || call.bound) return std::nullopt;
        const auto usual = (*targets)(caller, call);
        if (!usual || usual->total < hot_count || usual->count < usual->total / 2 ||
            !can_bind_call(hir_module, call, usual->callee)) return std::nullopt;
        auto direct = call;
        direct.callee = usual->callee;
        direct.call_signature.reset();
        direct.operands.erase(direct.operands.begin());
        direct.bound = true;
        return direct;
    };
    const auto evaluate = [&](Caller& state, std::uint32_t block_index,
                              std::size_t position, bool required_only, bool explain,
                              bool defer_pack = false) -> std::optional<Candidate> {
        auto& caller = state.body;
        const auto call_id = caller.blocks[block_index].values[position];
        const auto usual = required_only ? std::nullopt : usual_target(caller, caller.values[call_id.value]);
        const auto& call = usual ? *usual : caller.values[call_id.value];
        if (call.kind != ValueKind::Call || !call.callee) return std::nullopt;
        if (headers) {
            if (required_only || !headers->contains(call.callee->value) ||
                !loop_depth(state, block_index))
                return std::nullopt;
        } else if (!revisit.empty() &&
            (!call.inline_site || call.inline_site->value < revisit[caller.source.value]->value))
            return std::nullopt;
        const auto& caller_entity = hir_module.function(caller.source);
        const auto& entity = hir_module.function(*call.callee);
        const auto* callee = find_body(*call.callee);
        const bool naked = caller_entity.naked;
        const bool deferred = has_function_attribute(caller_entity, "always_inline");
        const auto weighted = [&](std::size_t value) {
            const auto current = static_cast<std::size_t>(std::max<std::ptrdiff_t>(state.size, 0));
            return current > large ? value * current / large : value;
        };
        const auto recursive = [&](ValueId id, hir::FunctionId target) {
            if (caller.source == target) return true;
            for (auto site = caller.values[id.value].inline_site; site;
                 site = caller.inline_sites[site->value].parent)
                if (caller.inline_sites[site->value].callee == target) return true;
            return false;
        };
        const auto required = [&](const ManagedValue& value) {
            if (value.kind != ValueKind::Call || !value.callee || value.bound) return false;
            const auto& called_function = hir_module.function(*value.callee);
            return has_function_attribute(called_function, "always_inline") ||
                   (naked && has_function_attribute(called_function, "raw_inline"));
        };
        // A required call introduced at this site cannot target a function
        // already on the resulting inline chain.
        const auto leaves_recursive_requirement = [&](hir::FunctionId inlined,
                                                      ValueId id) {
            // Optional candidates have a managed caller. Most callees have
            // no required call after the initial walk, so a queue refresh
            // can rule out the entire recursive search at its first edge.
            if (budget) {
                auto& any = required_edges[inlined.value];
                if (!any) any = std::ranges::any_of(callee->values, required);
                if (!*any) return false;
            }
            std::vector<hir::FunctionId> pending{inlined};
            std::unordered_set<std::uint32_t> seen{inlined.value};
            while (!pending.empty()) {
                const auto* body = find_body(pending.back());
                pending.pop_back();
                if (!body) continue;
                for (const auto& value : body->values) {
                    if (!required(value)) continue;
                    if (*value.callee == inlined || recursive(id, *value.callee)) return true;
                    if (seen.insert(value.callee->value).second) pending.push_back(*value.callee);
                }
            }
            return false;
        };
        const bool mandatory = required(call);
        const bool wished = call.bound && has_function_attribute(entity, "always_inline");
        if (mandatory ? !revisit.empty() : required_only) return std::nullopt;
        const auto reject = [&](std::string_view reason, const Candidate* candidate = nullptr)
            -> std::optional<Candidate> {
            if (explain && !mandatory) decision(caller, call, candidate, reason);
            return std::nullopt;
        };
        if (!callee) return reject("no-body");
        if (!caller.processor(subtarget).includes(callee->processor(subtarget))) {
            if (mandatory) state.failures.emplace(call_id.value,
                "incompatible target features in caller '" + caller_entity.source_name + "'");
            return reject("target-features");
        }
        if (has_function_attribute(entity, "noinline")) return reject("noinline");
        if (!mandatory && !options.inline_functions) return reject("disabled");
        if (!mandatory && naked) return reject("naked-caller");
        auto blocker = call.must_tail ? std::optional<std::string>("the call is a musttail call")
            : recursive(call_id, *call.callee) ? std::optional<std::string>("the call is recursive")
            : [&] {
                const auto find = [&] {
                    return inline_blocker(*callee, entity, caller_entity, hir_module,
                                          options, naked, mandatory);
                };
                if (mandatory || naked || options.floating_environment.traps) return find();
                // Here only the callee decides.
                auto& known = blockers[call.callee->value];
                if (!known) known = find();
                return *known;
            }();
        if (blocker) {
            if (mandatory) state.failures.emplace(call_id.value, *blocker);
            return reject(*blocker);
        }
        // Price before the first splice, including a mandatory one.
        // Later growth is charged at the selected site's price.
        if (!state.priced) {
            state.size = static_cast<std::ptrdiff_t>(body_cost(caller));
            state.priced = true;
        }
        const auto [own, record_parameters, integer_leaf] = call_cost(call, *callee);
        const auto price = [&](std::size_t revision) {
            const auto estimate = [&] {
                const auto arguments = known_arguments(caller, call, hir_module);
                // A splice turns by-value parameter cells into ordinary locals.
                // Price fixed field accesses as for other scalarizable records.
                const bool records = (relative || record_size || integer_leaf) && record_parameters;
                if (!records && std::ranges::none_of(arguments, &KnownArgument::constant)) return body_cost(*callee);
                const auto priced = [&] {
                    const auto& cpu = caller.processor(subtarget);
                    if (analyses.empty())
                        return estimated_instructions(*callee, hir_module, cpu, options, arguments, {}, {}, records);
                    auto& cached = analyses[callee->source.value];
                    if (!cached) cached = std::make_unique<EstimateAnalyses>(*callee, hir_module, cpu.target());
                    return estimate_body(*callee, hir_module, cpu, options, arguments, {}, {}, records, cached.get());
                };
                std::vector<std::uint64_t> key{callee->source.value, revisions[callee->source.value]};
                for (const auto& argument : arguments) {
                    key.push_back(argument.integer ? 2 : argument.constant);
                    if (argument.integer) key.insert(key.end(), {argument.integer->low, argument.integer->high});
                }
                const auto [found, added] = constant_costs.try_emplace(std::move(key));
                if (added) found->second = priced();
                return found->second;
            };
            const auto cost = [&] {
                if (!original || revision || revisions[caller.source.value]) return estimate();
                auto [entry, fresh] = (*original)[caller.source.value].calls.try_emplace(call_id.value);
                if (fresh) entry->second = estimate();
                return entry->second;
            }();
            // The fallback keeps the original interface. Replace the
            // generic call estimate with at least its actual transport.
            const auto extra = headers && own > 1 + call.call_arguments.size()
                ? own - 1 - call.call_arguments.size() : 0;
            const auto charged = cost + extra;
            // An indirect call stays behind the test, which forms an
            // address, compares and branches.
            const auto kept_call = usual ? static_cast<std::ptrdiff_t>(own + 3) : 0;
            return SiteCost{revision, charged,
                            inline_growth(caller, *callee, call, charged, own, hir_module) + kept_call};
        };
        const auto [revision, cost, growth, packs] = [&] {
            if (!budget) return price(0);
            // A queue refresh can change the charge without changing either
            // body. Reuse the site cost until a splice changes one of them.
            const auto callee_revision = revisions[callee->source.value];
            const auto [entry, added] = state.prices.try_emplace(call_id.value);
            if (added || entry->second.callee_revision != callee_revision)
                entry->second = price(callee_revision);
            return entry->second;
        }();
        // What inlining the callee at each of its calls adds to the
        // group, less its body when nothing else keeps it.
        auto overall = growth;
        if (sites) {
            overall = growth * static_cast<std::ptrdiff_t>(
                                   std::max(1U, sites->calls[call.callee->value])) -
                      (headers || sites->kept[call.callee->value] ? 0
                                                       : static_cast<std::ptrdiff_t>(cost));
        }
        // A body that calls through a parameter gains a direct call where the
        // argument is a known function.
        const auto exposes_call = [&] {
            const auto passes_function = [&](std::size_t index) {
                return index < call.call_arguments.size() && call.call_arguments[index].value &&
                       caller.values[call.call_arguments[index].value->value].kind == ValueKind::FunctionAddress;
            };
            bool any = false;
            for (std::size_t index = 0; index < call.call_arguments.size(); ++index) any |= passes_function(index);
            return any && std::ranges::any_of(callee->values, [&](const ManagedValue& value) {
                if (value.kind != ValueKind::Call || !value.call_signature) return false;
                const auto& target = callee->values[value.operands.front().value];
                return target.kind == ValueKind::Parameter && passes_function(target.parameter_index);
            });
        };
        const std::size_t hint =
            (entity.definition && entity.definition->inline_hint) || exposes_call() ? 2 : 1;
        const auto sampled = mandatory || !module.sample_profile
            ? std::nullopt : sampled_call_count(module, caller, call, hir_module);
        const bool hot = usual || (hot_limit && hot_count && sampled && *sampled >= hot_count);
        const bool cold = sampled && (*sampled == 0 || *sampled < cold_count);
        // Like a frame of its own, an inlined variable-length array
        // is released at the call's end; only a mandatory call pays
        // for the dynamic frame this gives the caller. A call outside
        // every loop runs at most once per call of its caller, so
        // inlining it saves no more than the call itself: it is
        // inlined when it adds little at its call, or when its callee
        // adds little at all of its calls.
        Candidate candidate{0, block_index, position, cost, own, mandatory, hot};
        candidate.guarded = usual.has_value();
        // A full splice can eliminate the record transfers at this call.
        // Compare the folded site cost before any credit for retiring a body
        // elsewhere. A guarded splice keeps the original call as a fallback.
        const auto& cpu = caller.processor(subtarget);
        const bool vectors = !cpu.vector_widths().empty();
        const bool packing = vectors && (options.tree_loop_vectorize || options.tree_slp_vectorize);
        const bool credit_transport = options.tree_sra &&
            (speed || integer_leaf || (record_size && (options.tree_slp_vectorize || !vectors)));
        // A leaf of one block that is no larger than the call adds nothing to
        // the caller: no work, no path, and no call to save registers for. A
        // wrapper of vector operations is never charged for, and other leaves
        // only while the budget lasts, so that the rest keeps its order.
        const auto leaf = [&] {
            if (callee->blocks.size() != 1) return false;
            auto instructions = cost;
            for (const auto& value : callee->values) {
                if (value.kind == ValueKind::Call) return false;
                instructions += unpriced_instructions(*callee, value, hir_module, cpu, options);
            }
            return instructions <= own &&
                (state.expanded_units + cost > expansion_limit || vector_type(hir_module, callee->result_type) ||
                 std::ranges::any_of(call.call_arguments, [&](const CallArgument& argument) {
                     return vector_type(hir_module, argument.type);
                 }));
        };
        candidate.fits_call = !candidate.guarded && cost <= own &&
            (leaf() || (credit_transport &&
                        (record_parameters || record_value_type(hir_module, callee->result_type))));
        const auto measure = [&] {
            auto group_growth = growth;
            // A last direct call can replace its out-of-line body.
            if (!headers && sites && sites->calls[call.callee->value] == 1 && !sites->kept[call.callee->value])
                candidate.credit = body_cost(*callee);
            group_growth -= static_cast<std::ptrdiff_t>(candidate.credit);
            // A percentage uses the same instruction estimate as the unit.
            // Only a byte allowance reserves space for coalesced ABI moves,
            // edge transfers and possible copies from loop peeling.
            if (!relative && group_growth > 0) {
                group_growth += own - 1;
                for (const auto& block : callee->blocks)
                    group_growth += block.terminator.successors.size();
                if (options.peel_loops)
                    group_growth += cost * loop_depth(state, block_index);
            }
            candidate.bytes = static_cast<std::uint64_t>(std::max<std::ptrdiff_t>(0, group_growth)) *
                              instruction_bytes;
            if (relative && sites && !module.sample_profile) {
                // Without counts, how often a function runs is unknown, but
                // the less it does the more of its time goes to the call.
                // Count each direct call of the caller as one entry.
                // Several rare uses of a cold function need not make it
                // busier than a function called once on the ordinary path.
                const auto duration = run_time(caller);
                const auto visited = std::min(frequencies[caller.source.value][block_index], most_visits);
                const auto total = duration + visited * (run_time(*callee) / entry_visits);
                const auto entries = hir_module.function(caller.source).temperature == hir::FunctionTemperature::Cold
                    ? 1 : std::min<std::uint64_t>(std::max(1U, sites->calls[caller.source.value]), 256);
                candidate.benefit = ((std::min<std::uint64_t>(own, 256) * entries * visited) << 16) / total;
                return;
            }
            const auto count = sampled ? *sampled :
                std::uint64_t{1} << (3 * std::min(7U, loop_depth(state, block_index)));
            candidate.benefit = std::min(count, std::numeric_limits<std::uint64_t>::max() / own) *
                                own;
        };
        if (explain && !mandatory) measure();
        if (!mandatory) {
            if (deferred) return reject("required-caller", &candidate);
            if (leaves_recursive_requirement(*call.callee, call_id))
                return reject("recursive-requirement", &candidate);
            if (wished) return candidate;
            // Retiring a private body can make a slow arm look free.
            // Doubling a small inline guard then charges every copy
            // for that arm. Keep the call while the other arm can
            // return directly and several sites can use the guard.
            if (speed && relative && sites && !module.sample_profile && !hot && state.size > 0 &&
                state.size <= static_cast<std::ptrdiff_t>(ordinary_limit) && growth >= state.size &&
                caller_entity.definition && caller_entity.definition->inline_hint &&
                sites->calls[caller.source.value] > 1 && !sites->kept[call.callee->value]) {
                const auto& entry = caller.blocks[caller.entry.value].terminator;
                if (entry.kind == TerminatorKind::ConditionalBranch &&
                    std::ranges::any_of(entry.successors, [&](auto id) { return id.value == block_index; }) &&
                    std::ranges::any_of(entry.successors, [&](auto id) {
                        return id.value != block_index && caller.blocks[id.value].terminator.kind == TerminatorKind::Return;
                    })) {
                    (void)run_time(caller);
                    if (frequencies[caller.source.value][block_index] <= entry_visits / 2)
                        return reject("growth", &candidate);
                }
            }
            if (cold && growth > 0 && (cold_ws || overall > 0)) return reject("cold", &candidate);
            // A private body can disappear when all remaining calls expand.
            // Passing several addresses to a leaf in a loop can cost more
            // than one move per argument. Inlining also lets the loads and
            // stores use the caller's addressing modes directly.
            const auto folds_addresses = [&] {
                return own > 1 + call.call_arguments.size() && callee->blocks.size() == 1 &&
                       growth > 0 && weighted(static_cast<std::size_t>(growth)) <= ordinary_limit &&
                       loop_depth(state, block_index) &&
                       std::ranges::all_of(call.call_arguments, [&](const auto& arg) {
                           return arg.value && caller.values[arg.value->value].kind == ValueKind::IndexedAddress;
                       }) && std::ranges::none_of(callee->values, [](const auto& v) {
                           return v.kind == ValueKind::Call;
                       });
            };
            const auto exposes_pack = [&] {
                // A queue refresh can change the net growth but the pack
                // depends only on the two bodies, like the site cost.
                if (packs) return *packs;
                // A pack admits the call but never changes its rank. Wait
                // until the queue actually selects it to try the splice.
                if (defer_pack) {
                    candidate.needs_pack = true;
                    return true;
                }
                const bool result = inline_enables_pack(caller, {block_index}, position, *callee,
                                                        hir_module, cpu, options);
                if (budget) state.prices.at(call_id.value).packs = result;
                return result;
            };
            const auto limit = ordinary_limit * hint;
            const auto operations = weighted(cost) > limit ? cost - std::min(cost, software_size(*callee)) : cost;
            candidate.operations = operations;
            // A usual target that hardly runs anywhere else moves here
            // rather than multiplies. A direct call would have a private
            // interface already, so that moving a large body gains little.
            const bool moves = usual && sampled && [&] {
                const auto* record = sampled_record(module, *call.callee, hir_module);
                const auto entries = record ? record->entries() : 0;
                return entries && *sampled >= entries - entries / 10 &&
                       static_cast<std::size_t>(std::max<std::ptrdiff_t>(state.size, 0)) + cost <=
                           options.inline_once_insns;
            }();
            if (weighted(operations) > (hot ? std::max(hot_limit * hint, limit) : limit) && !moves &&
                !(speed && sites && !sites->kept[call.callee->value] &&
                  weighted(cost) <= 2 * limit &&
                  (overall <= 0 || weighted(static_cast<std::size_t>(overall)) <= limit) &&
                  (folds_addresses() || (packing && exposes_pack()))))
                return reject("limit", &candidate);
            // Scalar replacement can remove record transfers from a
            // hinted helper in a computed dispatch. Charge the folded
            // body to the per-handler allowance when its growth costs
            // at most two calls. Keep the ordinary unit budget.
            const bool small_record = speed && relative && !module.sample_profile &&
                entity.definition && entity.definition->inline_hint && cost <= 3 * own;
            if (!hot && !candidate.fits_call && state.expanded_units + operations > expansion_limit &&
                (state.expanded_units + operations > state.expansion_allowance || (record_parameters && !small_record) ||
                 record_value_type(hir_module, callee->result_type)))
                return reject("expansion", &candidate);
            if (allocates_dynamic_stack(*callee)) return reject("dynamic-stack", &candidate);
            // A loop multiplies the time saved by removing a call, but
            // each copy of the body still counts once towards code size.
            if (!hot && growth > 0 && overall > 0 &&
                weighted(static_cast<std::size_t>(overall)) > callee_limit * hint) {
                const bool size = options.optimize_for == OptimizationGoal::Size ||
                                  options.optimize_for == OptimizationGoal::MinimumSize;
                const bool exceeds = weighted(static_cast<std::size_t>(growth)) > outside_limit * hint;
                if ((size || exceeds) && (loop_depth(state, block_index) ? size : exceeds))
                    return reject(size ? "growth" : "outside-loop", &candidate);
            }
            // A call that hardly ever runs is worth no growth.
            if (!hot && growth > 0 && overall > 0 && !module.sample_profile) {
                if (state.rare.empty()) state.rare = rare_blocks(caller, hir_module);
                if (state.rare[block_index]) return reject("cold", &candidate);
            }
            if (budget && !explain) measure();
        }
        return candidate;
    };

    // Ranking can splice hundreds of small helpers into one caller. Below
    // 2,000 values keep the exact price, including folds across the call.
    // For larger bodies rebuild once more than a quarter is newly copied.
    constexpr std::size_t compose_from_values = 2000;
    const auto compose = [&](Caller& state, const Candidate& site, const ManagedFunction& callee,
                             std::size_t before, std::size_t call_cost, std::span<const BlockId> added) {
        const auto id = state.body.source.value;
        const auto source = callee.source.value;
        if (!rank_time || site.mandatory || site.guarded || headers || state.bound ||
            before - state.cleanup.removed.size() < compose_from_values ||
            !run_times[id] || !run_times[source]) return false;
        const auto copied = state.body.values.size() - before;
        if (state.composed_values + copied >
            (state.body.values.size() - state.cleanup.removed.size() - 1) / 4) return false;
        state.composed_values += copied;
        auto& visits = frequencies[id];
        const auto old_blocks = visits.size();
        const auto count = std::min(visits[site.block], most_visits);
        // The entry continues the call block. Clones were numbered in
        // callee order skipping the entry, but layout puts the return
        // last. A separate join gets the call's own frequency.
        visits.insert(visits.begin() + site.block + 1, added.size(), count);
        for (std::size_t i = 0; i < added.size(); ++i) {
            auto block = added[i].value - old_blocks;
            if (block >= callee.entry.value) ++block;
            if (block >= callee.blocks.size()) continue;
            const auto per_entry = std::min(frequencies[source][block], most_visits);
            visits[site.block + 1 + i] = std::clamp(count * per_entry / entry_visits,
                                                     std::uint64_t{1}, most_visits);
        }
        auto& size = *body_costs[id];
        size = size - std::min(size, site.own) + site.cost;
        // Keep the callee's loop weights. Deduct the entry charge and
        // the site's specialization discount once per call, splitting
        // the product to stay within 64 bits.
        const auto full = *body_costs[source];
        const auto discount = (full - std::min(full, site.cost)) * entry_visits;
        const auto duration = *run_times[source] - entry_visits;
        const auto work = duration - std::min(duration, discount);
        const auto extra = work / entry_visits * count + work % entry_visits * count / entry_visits;
        auto& time = *run_times[id];
        time = std::min(most_visits * entry_visits,
                        time - std::min(time - entry_visits, count * call_cost) + extra);
        return true;
    };
    const auto splice = [&](Caller& state, const Candidate& candidate, bool update_sites) {
        auto& caller = state.body;
        auto block_index = candidate.block;
        auto position = candidate.position;
        const auto cost = candidate.cost;
        const auto own = candidate.own;
        const bool mandatory = candidate.mandatory;
        const bool hot = candidate.hot;
        if (state.layout.empty())
            for (const auto& block : caller.blocks) state.layout.push_back(block.id);
        if (candidate.guarded) {
            const auto usual = usual_target(caller, caller.values[caller.blocks[block_index].values[position].value]);
            const auto arms = guard_known_call(caller, hir_module, {block_index}, position, *usual->callee);
            state.layout.insert(std::find(state.layout.begin(), state.layout.end(), BlockId{block_index}) + 1,
                                arms.begin(), arms.end());
            block_index = arms.front().value;
            position = caller.blocks[block_index].values.size() - 1;
        }
        const auto call_id = caller.blocks[block_index].values[position];
        if (reporting && !mandatory) decision(caller, caller.values[call_id.value], &candidate, "taken");
        const auto* callee = find_body(*caller.values[call_id.value].callee);
        if (mandatory && (rank_time || fold_required) && options.tree_ccp && options.tree_copy_prop &&
            !state.constant_control && callee->blocks.size() > 1) {
            IntegerFolder fold(caller, hir_module);
            state.constant_control = std::ranges::any_of(caller.values[call_id.value].call_arguments,
                [&](const auto& argument) { return argument.value && fold(*argument.value); });
        }
        // The block estimate prices a call by argument count. Its ABI
        // transport price is used separately in the growth budget.
        const auto call_cost = 1 + caller.values[call_id.value].call_arguments.size();
        const auto before = caller.values.size();
        const auto added = inline_call(caller, {block_index}, position,
                                       *callee, hir_module, state.cleanup.removed);
        std::vector<hir::FunctionId> bound;
        state.indirect |= binder.enabled && has_indirect_calls(*callee);
        if (state.indirect) bound = binder(caller);
        state.bound |= !bound.empty();
        blockers[caller.source.value].reset();
        ++revisions[caller.source.value];
        if (!compose(state, candidate, *callee, before, call_cost, added)) {
            state.composed_values = 0;
            body_costs[caller.source.value].reset();
            run_times[caller.source.value].reset();
        }
        if (budget) {
            state.prices.clear();
            contributions[caller.source.value].clear();
            required_edges[caller.source.value].reset();
        }
        state.layout.insert(std::find(state.layout.begin(), state.layout.end(),
                                BlockId{block_index}) + 1,
                      added.begin(), added.end());
        state.changed = true;
        state.loop_depth.clear();
        state.rare.clear();
        state.size += static_cast<std::ptrdiff_t>(cost) - static_cast<std::ptrdiff_t>(own);
        if (sites && update_sites) {
            --sites->calls[callee->source.value];
            for (const auto& block : callee->blocks)
                for (const auto id : block.values)
                    if (const auto& value = callee->values[id.value];
                        value.kind == ValueKind::Call && value.callee)
                        ++sites->calls[value.callee->value];
            for (const auto id : bound) ++sites->calls[id.value];
        }
        // Required inlining makes the body that ordinary inlining
        // starts from, as GCC's early inlining of always_inline
        // functions does.
        if (!mandatory && !hot && !candidate.fits_call) {
            state.expanded_units += candidate.operations;
            if (!spend.expanded_units.empty())
                spend.expanded_units[caller.source.value] = state.expanded_units;
        }
        return call_id;
    };
    const auto compact = [&](Caller& state, std::optional<ValueId> removed = {}, bool guarded = false) {
        if (!state.changed) return;
        auto& caller = state.body;
        if (!std::ranges::is_sorted(state.layout, {}, &BlockId::value))
            reorder_blocks(caller, state.layout);
        if (removed)
            state.cleanup.splice(caller, *removed, guarded || state.bound);
        else {
            prune_unreachable_blocks(caller);
            state.cleanup.finish(caller);
        }
        if (std::exchange(state.bound, false)) binder.clean(caller);
        // Pruning a path invalidates the composed layout.
        const auto id = caller.source.value;
        if (run_times[id] && frequencies[id].size() != caller.blocks.size()) {
            state.composed_values = 0;
            body_costs[id].reset();
            run_times[id].reset();
        }
        blockers[id].reset();
        state.layout.clear();
        state.loop_depth.clear();
        state.rare.clear();
        state.changed = false;
    };
    const auto initial_walk = [&](Caller& state, bool required_only) {
        auto& caller = state.body;
        if (!visits(caller.source)) return;
        const bool naked = hir_module.function(caller.source).naked;
        for (std::uint32_t block = 0; block < caller.blocks.size(); ++block)
            for (std::size_t position = 0; position < caller.blocks[block].values.size();)
                if (const auto candidate = evaluate(state, block, position, required_only, reporting && !required_only))
                    splice(state, *candidate, !required_only);
                else
                    ++position;
        if (!revisit.empty()) {
            compact(state);
            return;
        }
        if (naked) {
            // Only calls which survive simplification require a frame.
            promote_scalar_slots(caller, hir_module);
            (void)fold_constants(caller, hir_module, options.floating_environment,
                                 caller.processor(subtarget).nan_encoding());
            (void)fold_constant_branches(caller);
        }
        for (const auto& block : caller.blocks) {
            for (const auto value_id : block.values) {
                const auto& value = caller.values[value_id.value];
                if (value.kind != ValueKind::Call) continue;
                const auto* callee = value.callee
                    ? &hir_module.function(*value.callee)
                    : nullptr;
                const auto failure = state.failures.find(value_id.value);
                const auto reason = failure == state.failures.end()
                    ? std::string()
                    : ": " + failure->second;
                if (naked && callee && has_function_attribute(*callee, "raw_inline")) {
                    report(value.location,
                           "raw_inline call to '" + callee->source_name +
                               "' could not be inlined into the naked function" +
                               reason);
                } else if (callee && !value.bound && module.owns(*value.callee) &&
                           has_function_attribute(*callee, "always_inline") &&
                           !has_function_attribute(*callee, "noinline")) {
                    report(value.location, "always_inline call to '" +
                                               callee->source_name +
                                               "' could not be inlined" + reason);
                } else if (naked) {
                    report(value.location,
                           "ordinary calls are not permitted in a naked function");
                }
            }
        }
        compact(state);
        // Remove dead arms before pricing ordinary calls. A surviving
        // pointer may now name just one body.
        if (state.constant_control && !naked) {
            promote_scalar_slots(caller, hir_module);
            (void)fold_constants(caller, hir_module, options.floating_environment, caller.processor(subtarget).nan_encoding());
            if (fold_constant_branches(caller) && state.indirect && !binder(caller).empty())
                binder.clean(caller);
            state.size = static_cast<std::ptrdiff_t>(body_cost(caller));
        }
    };

    if (!budget) {
        if (fold_required) {
            for (std::size_t index = 0; index < no_body; ++index) {
                auto state = initialize(index);
                initial_walk(state, true);
            }
            sites = count_call_sites(module, hir_module, *data_module);
        }
        for (std::size_t index = 0; index < no_body; ++index) {
            auto state = initialize(index);
            initial_walk(state, false);
        }
        return body_costs;
    }

    std::vector<Caller> callers;
    callers.reserve(module.functions.size());
    for (std::size_t index = 0; index < no_body; ++index) {
        auto state = initialize(index);
        initial_walk(state, true);
        callers.push_back(std::move(state));
    }
    if (!options.inline_functions && !reporting) return body_costs;
    if (relative && revisit.empty()) {
        // Revisited calls spend what the first walk leaves.
        std::uint64_t total = 0;
        for (const auto& caller : callers)
            if (caller.size > 0) total += static_cast<std::uint64_t>(caller.size);
        const auto units = std::max<std::uint64_t>(total, options.large_unit_insns);
        budget = units * instruction_bytes * *options.inline_unit_growth / 100;
    }

    // Required inlining and pruning can erase calls along with dead blocks.
    // From here on refresh the reverse call graph as bodies change.
    sites = count_call_sites(module, hir_module, *data_module);
    std::vector<std::set<std::size_t>> called_by(hir_module.functions.size());
    const auto better = [](const Candidate& a, const Candidate& b) {
        if ((a.bytes == 0) != (b.bytes == 0)) return a.bytes == 0;
        const auto left = multiply(UInt128{a.benefit}, UInt128{std::max<std::uint64_t>(1, b.bytes)});
        const auto right = multiply(UInt128{b.benefit}, UInt128{std::max<std::uint64_t>(1, a.bytes)});
        if (left != right) return right < left;
        return std::tie(a.caller, a.block, a.position) < std::tie(b.caller, b.block, b.position);
    };
    std::set<Candidate, decltype(better)> queue(better);
    std::vector<std::optional<Candidate>> queued(callers.size());
    using Positions = std::vector<std::pair<BlockId, std::size_t>>;
    std::vector<std::optional<Positions>> direct_calls(callers.size());
    const auto scan = [&](std::size_t index) -> const Positions& {
        auto& calls = direct_calls[index];
        if (calls) return *calls;
        calls.emplace();
        const auto& body = callers[index].body;
        for (const auto& block : body.blocks) {
            for (std::size_t pos = 0; pos < block.values.size(); ++pos) {
                const auto& call = body.values[block.values[pos].value];
                if (call.kind != ValueKind::Call) continue;
                const auto usual = usual_target(body, call);
                if (!call.callee && !usual) continue;
                calls->emplace_back(block.id, pos);
                called_by[usual ? usual->callee->value : call.callee->value].insert(index);
            }
        }
        return *calls;
    };
    const auto refresh = [&](std::size_t index) {
        auto& best = queued[index];
        if (best) queue.erase(*best);
        best.reset();
        auto& state = callers[index];
        const auto source = state.body.source.value;
        if (!visits(state.body.source) || (!sites->kept[source] && !sites->calls[source])) return;
        // Changing another body or a call count can change this caller's
        // prices, but only a splice into this caller moves its call sites.
        for (const auto& [block, pos] : scan(index)) {
            auto candidate = evaluate(state, block.value, pos, false, false, true);
            if (!candidate || candidate->mandatory || candidate->bytes > *budget) continue;
            candidate->caller = index;
            if (!best || better(*candidate, *best)) best = *candidate;
        }
        if (best) queue.insert(*best);
    };

    // During ranking only a splice can change a body. Release its
    // analyses before editing it and all remaining ones before cleanup.
    analyses.resize(revisions.size());
    for (std::size_t i = 0; i < callers.size(); ++i) refresh(i);
    while (!queue.empty()) {
        const auto next = *queue.begin();
        if (next.bytes > *budget) {
            refresh(next.caller);
            continue;
        }
        auto& state = callers[next.caller];
        if (next.needs_pack && !evaluate(state, next.block, next.position, false, false)) {
            // The negative pack decision is now cached for this site.
            refresh(next.caller);
            continue;
        }
        const auto index = state.body.source.value;
        auto& edges = sites->edges[index];
        std::map<std::uint32_t, int> changed_counts;
        for (const auto id : edges) --changed_counts[id.value];
        edges.clear();
        // The budget traversal recounts the actual remaining edges after pruning.
        analyses[index].reset();
        const auto removed = splice(state, next, false);
        compact(state, removed, next.guarded);
        direct_calls[next.caller].reset();
        *budget -= next.bytes;
        if (usage && next.bytes) {
            ++usage->growing_sites;
        }
        for (const auto& [block, pos] : scan(next.caller)) {
            const auto id = state.body.blocks[block.value].values[pos];
            if (const auto target = state.body.values[id.value].callee) {
                edges.push_back(*target);
                ++changed_counts[target->value];
            }
        }
        std::set<std::size_t> affected = called_by[index];
        affected.insert(next.caller);
        for (const auto [id, delta] : changed_counts) {
            if (!delta) continue;
            const auto before = sites->calls[id];
            if (delta < 0)
                sites->calls[id] -= static_cast<unsigned>(-delta);
            else
                sites->calls[id] += static_cast<unsigned>(delta);
            // The rank of a call depends on how many others reach its callee
            // only near the last one, which can take the body along.
            if (!relative || std::min(before, sites->calls[id]) <= 2)
                affected.insert(called_by[id].begin(), called_by[id].end());
            if ((relative || !sites->kept[id]) && body_index[id] != no_body)
                affected.insert(body_index[id]);
        }
        for (const auto caller : affected) refresh(caller);
    }
    analyses.clear();
    for (auto& state : callers)
        if (!state.cleanup.removed.empty()) {
            state.cleanup.finish(state.body);
            state.prices.clear();
        }
    // A queue refresh is a trial. Report the surviving decisions once.
    if (reporting || usage) {
        for (auto& state : callers) {
            const auto source = state.body.source.value;
            if (!visits(state.body.source) || (!sites->kept[source] && !sites->calls[source])) continue;
            for (const auto& block : state.body.blocks) {
                for (std::size_t pos = 0; pos < block.values.size(); ++pos) {
                    const auto candidate = evaluate(state, block.id.value, pos, false, reporting);
                    if (candidate && !candidate->mandatory) {
                        if (usage) ++usage->refused_sites;
                        if (reporting) {
                            const auto& call = state.body.values[block.values[pos].value];
                            const auto usual = usual_target(state.body, call);
                            decision(state.body, usual ? *usual : call, &*candidate, "budget");
                        }
                    }
                }
            }
        }
    }
    return body_costs;
}

struct InlineSize {
    std::uint64_t operations{};
    std::uint64_t stack{};
};

// A promotable cell takes no frame storage.
InlineSize inline_size(const ManagedFunction& function, const hir::Module& hir_module,
                       const Subtarget& subtarget, std::size_t operations) {
    const auto& target = subtarget.target();
    InlineSize size{operations};
    for (const auto& slot : function.slots) {
        if (promotable_slot(slot, hir_module)) continue;
        const auto alignment = std::max<std::uint64_t>(
            slot.minimum_alignment, storage_alignment(hir_module, slot.type, target));
        size.stack = (size.stack + alignment - 1) / alignment * alignment;
        size.stack += storage_size(hir_module, slot.type, target);
    }
    return size;
}

// GCC's caller_growth_limits: size grows from the largest original body,
// including the callee; stack grows from the original caller frame chain.
// MIR slots conservatively include sibling inline frames.
bool inline_once_growth(const ManagedFunction& caller, const ManagedValue& call,
                        const InlineSize& current, const InlineSize& callee,
                        hir::FunctionId callee_id,
                        const std::vector<InlineSize>& original,
                        const CompilerOptions& options) {
    auto largest = original[caller.source.value];
    for (auto site = call.inline_site; site; site = caller.inline_sites[site->value].parent) {
        const auto& frame = original[caller.inline_sites[site->value].callee.value];
        largest.operations = std::max(largest.operations, frame.operations);
        largest.stack = std::max(largest.stack, frame.stack);
    }
    largest.operations = std::max(largest.operations, original[callee_id.value].operations);
    const auto operations = current.operations + callee.operations - 1;
    if (operations >= callee.operations && operations > options.inline_once_insns &&
        operations > largest.operations + largest.operations * options.inline_once_growth / 100) return false;
    const auto stack = current.stack + callee.stack;
    return !callee.stack || stack <= 256 || stack <= largest.stack * 11 ||
           stack <= current.stack;
}

// A straight-line wrapper returns its own arithmetic value. Its call
// cannot forward that result with a tail transfer.
bool scalar_call_wrapper(const ManagedFunction& function, const hir::Module& module) {
    unsigned calls = 0;
    bool result_operation = false;
    for (const auto& block : function.blocks) {
        const auto& term = block.terminator;
        if (term.kind == TerminatorKind::Return && term.value) {
            const auto* result = &function.values[term.value->value];
            while (result->kind == ValueKind::Cast)
                result = &function.values[result->operands.front().value];
            result_operation = integer_type(module, result->type) &&
                (result->kind == ValueKind::Binary || result->kind == ValueKind::Unary);
        } else if (term.kind != TerminatorKind::Branch) {
            return false;
        }
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Call) {
                if (!value.callee || value.must_tail || ++calls > 1) return false;
            } else if (is_effectful_value(value) &&
                       (!value.slot || !promotable_slot(function.slots[value.slot->value], module))) {
                return false;
            }
        }
    }
    return calls == 1 && result_operation;
}

void inline_single_call_functions(ManagedModule& module, hir::Module& hir_module,
                                  const data::Module& data_module,
                                  const Subtarget& subtarget, const CompilerOptions& options,
                                  const CallBinder& binder, const std::vector<InlineSize>& original,
                                  std::span<std::optional<InlineSiteId>> revisit) {
    InlineReferenceCache references(hir_module.functions.size());
    std::vector<InlineCleanup> cleanup(hir_module.functions.size());
    std::vector<std::optional<InlineSize>> current_sizes(original.begin(), original.end());
    const auto size_of = [&](const ManagedFunction& body) -> InlineSize {
        auto& size = current_sizes[body.source.value];
        if (!size) {
            const auto operations = estimated_instructions(body, hir_module, body.processor(subtarget), options);
            size = inline_size(body, hir_module, body.processor(subtarget), operations);
        }
        return *size;
    };
    const auto* inline_limit = find_resolved_option(options, "f.inline-limit");
    const auto wrapper_overhead = options.inline_functions && !options.inline_group_growth &&
        options.optimize_for == OptimizationGoal::MinimumSize &&
        inline_limit && inline_limit->origin == OptionOrigin::Preset
        ? subtarget.target().cost_model.inline_nonleaf_overhead : 0U;
    std::vector<const ManagedFunction*> bodies(hir_module.functions.size());
    CallSites sites;
    const auto& calls = sites.calls;
    const auto& kept = sites.kept;
    const auto& edges = sites.edges;
    // The callers to try, by place in the module, and those of each function.
    // A caller without an eligible call is tried again only after a function
    // that it calls, or it itself, has changed.
    std::set<std::size_t> waiting;
    std::vector<std::vector<std::size_t>> callers(hir_module.functions.size());
    const auto count = [&] {
        // Remove obsolete ordinary-inline copies before counting sites.
        discard_unreferenced_functions(module, hir_module, data_module, &references);
        sites = count_call_sites(module, hir_module, data_module, &references);
        std::ranges::fill(bodies, nullptr);
        for (auto& places : callers) places.clear();
        waiting.clear();
        for (std::size_t place = 0; place < module.functions.size(); ++place) {
            const auto id = module.functions[place].source;
            bodies[id.value] = &module.functions[place];
            waiting.insert(waiting.end(), place);
            for (const auto target : edges[id.value]) callers[target.value].push_back(place);
        }
    };
    // What a body refers to, all of it and what its blocks hold.
    using References = std::array<std::vector<std::array<std::uint32_t, 2>>, 2>;
    const auto collect = [&](const ManagedFunction& body, References& result) {
        const auto& found = inline_references(body, references);
        for (std::size_t part = 0; part < result.size(); ++part)
            for (const auto id : part ? found.in_blocks : found.in_body) {
                const auto& value = body.values[id.value];
                if (value.callee) result[part].push_back({value.kind == ValueKind::Call ? 0U : 1U, value.callee->value});
                if (value.label) result[part].push_back({2, value.label->value});
                if (value.rare->patch_sink || value.rare->patch_initial_address) result[part].push_back({3, body.source.value});
            }
    };
    count();
    while (!waiting.empty()) {
        const auto recursive = [&](hir::FunctionId start) {
            std::vector<bool> seen(edges.size());
            std::vector<hir::FunctionId> pending{start};
            while (!pending.empty()) {
                const auto id = pending.back();
                pending.pop_back();
                if (seen[id.value]) continue;
                seen[id.value] = true;
                for (const auto next : edges[id.value]) {
                    if (next == start) return true;
                    pending.push_back(next);
                }
            }
            return false;
        };
        bool changed = false;
        const auto place = *waiting.begin();
        auto& caller = module.functions[place];
        if (bodies[caller.source.value] && !hir_module.function(caller.source).naked) {
            const auto& direct_calls = inline_references(caller, references).direct_calls;
            for (const auto [site, position] : direct_calls) {
                const auto& call = caller.values[caller.blocks[site.value].values[position].value];
                const auto target = *call.callee;
                const auto* callee = bodies[target.value];
                if (!callee || kept[target.value] ||
                    !caller.processor(subtarget).includes(callee->processor(subtarget))) continue;
                const bool once = calls[target.value] == 1;
                if (!once && !wrapper_overhead) continue;
                const auto size = size_of(*callee);
                if (!once && (size.operations > options.inline_unit_limit + wrapper_overhead ||
                              !scalar_call_wrapper(*callee, hir_module))) continue;
                if (!inline_once_growth(caller, call, size_of(caller), size, target, original, options)) continue;
                const auto& entity = hir_module.function(target);
                if (has_function_attribute(entity, "noinline") ||
                    inline_blocker(*callee, entity, hir_module.function(caller.source),
                                   hir_module, options, false, false) ||
                    allocates_dynamic_stack(*callee)) continue;
                // A single-use splice removes the private body even on a
                // cycle. Reject a direct back edge that would become a self call.
                if (once ? std::ranges::find(edges[target.value], caller.source) != edges[target.value].end()
                         : recursive(target)) continue;
                bool in_frame = caller.source == target;
                for (auto parent = call.inline_site; parent; parent = caller.inline_sites[parent->value].parent)
                    in_frame |= caller.inline_sites[parent->value].callee == target;
                if (in_frame) continue;
                if (!once) {
                    // All live references must be removable calls of this
                    // caller. A cloned body pays for itself with the wrapper's
                    // original body, frame, and one removed transfer per site.
                    const auto body = size.operations;
                    unsigned local_calls = 0;
                    std::size_t expanded = 0;
                    for (const auto [other_site, other_position] : direct_calls) {
                        const auto other_id = caller.blocks[other_site.value].values[other_position];
                        const auto& other = caller.values[other_id.value];
                        if (other.callee != target) continue;
                        ++local_calls;
                        const auto arguments = known_arguments(caller, other, hir_module);
                        expanded += std::ranges::any_of(arguments, &KnownArgument::constant)
                            ? estimated_instructions(*callee, hir_module, caller.processor(subtarget), options, arguments)
                            : body;
                    }
                    if (local_calls != calls[target.value] ||
                        expanded > body + wrapper_overhead + local_calls) continue;
                }
                if (options.print_inlining) {
                    auto& out = options.listing ? *options.listing : std::cerr;
                    out << "inline-call\t" << hir_module.function(caller.source).link_symbol << '\t'
                        << entity.link_symbol << '\t' << written_location(call.location).line
                        << "\t-\t-\t" << (once ? "called-once" : "retire-wrapper")
                        << "\t-\t-\t-\t-\n";
                }
                References before, after;
                collect(caller, before);
                collect(*callee, before);
                for (auto& part : before) {
                    const auto removed = std::ranges::find(part, std::array{0U, target.value});
                    if (removed != part.end()) part.erase(removed);
                }
                std::vector<BlockId> layout;
                for (const auto& block : caller.blocks) layout.push_back(block.id);
                const InlineSiteId next_site{static_cast<std::uint32_t>(caller.inline_sites.size())};
                bool new_calls = !inline_references(*callee, references).direct_calls.empty();
                auto& pending = cleanup[caller.source.value];
                const auto call_id = caller.blocks[site.value].values[position];
                const auto added = inline_call(caller, site, position, *callee, hir_module, pending.removed);
                const bool bound = binder.enabled && has_indirect_calls(caller) && !binder(caller).empty();
                new_calls |= bound;
                if (!revisit.empty() && new_calls && !revisit[caller.source.value])
                    revisit[caller.source.value] = next_site;
                layout.insert(std::find(layout.begin(), layout.end(), site) + 1, added.begin(), added.end());
                if (!added.empty()) reorder_blocks(caller, layout);
                pending.splice(caller, call_id, bound);
                if (bound) binder.clean(caller);
                changed = true;
                references[caller.source.value].reset();
                current_sizes[caller.source.value].reset();
                collect(caller, after);
                for (auto* set : {&before, &after})
                    for (auto& part : *set) std::ranges::sort(part);
                if (!once || wrapper_overhead || before != after) {
                    count();
                    break;
                }
                // The caller took over every reference of a body that nothing
                // names any more, so no other count changed.
                bodies[target.value] = nullptr;
                sites.calls[target.value] = 0;
                auto& own = sites.edges[caller.source.value];
                own.erase(std::ranges::find(own, target));
                for (const auto next : std::exchange(sites.edges[target.value], {})) {
                    own.push_back(next);
                    callers[next.value].push_back(place);
                }
                for (const auto other : callers[caller.source.value])
                    if (bodies[module.functions[other].source.value]) waiting.insert(other);
                break;
            }
        }
        if (!changed) waiting.erase(place);
    }
    discard_unreferenced_functions(module, hir_module, data_module, &references);
    for (auto& body : module.functions)
        if (!cleanup[body.source.value].removed.empty()) cleanup[body.source.value].finish(body);
}

} // namespace

std::size_t estimated_sequence_instructions(
    const ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
    const CompilerOptions& options, std::span<const ValueId> sequence) {
    return sequence.empty() ? 0 : estimated_instructions(function, module, subtarget, options, {}, sequence);
}

std::uint64_t estimated_body_bytes(const ManagedFunction& function, const hir::Module& module,
                                   const Subtarget& subtarget, const CompilerOptions& options) {
    return estimated_instructions(function, module, subtarget, options) *
           subtarget.target().cost_model.inline_instruction_bytes;
}

namespace {

// A conditional call rejoins a read-only test. Keep a small returning
// arm of that test in the caller. Either miss goes to the original
// function with its original arguments. Neither miss has executed the
// call or committed any updates, even when two arguments alias.
std::optional<ManagedFunction> guarded_return(
    const ManagedFunction& original, const hir::Module& hir,
    const Subtarget& subtarget, const CompilerOptions& options,
    std::size_t transport, unsigned branch) {
    const auto& entry = original.blocks[original.entry.value];
    if (entry.terminator.kind != TerminatorKind::ConditionalBranch ||
        !entry.predecessors.empty()) return {};
    auto slow = entry.terminator.successors[0];
    auto test = entry.terminator.successors[1];
    const auto calls = [&](BlockId id) {
        const auto& block = original.blocks[id.value];
        return block.terminator.kind == TerminatorKind::Branch &&
               std::ranges::any_of(block.values, [&](ValueId value) {
                   return original.values[value.value].kind == ValueKind::Call;
               });
    };
    if (!calls(slow)) std::swap(slow, test);
    if (!calls(slow)) return {};
    auto bypass = entry.id;
    const auto& skip = original.blocks[test.value];
    if (skip.terminator.kind == TerminatorKind::Branch &&
        skip.predecessors.size() == 1 && skip.values.empty()) {
        bypass = test;
        test = skip.terminator.successors.front();
    }
    const auto& taken = original.blocks[slow.value];
    const auto& join = original.blocks[test.value];
    if (taken.terminator.successors.front() != test || taken.predecessors.size() != 1 ||
        join.predecessors.size() != 2 || join.terminator.kind != TerminatorKind::ConditionalBranch)
        return {};
    // Each arm must be entered only through the test. Otherwise
    // redirecting just its edge could leave a second path into the
    // discarded arm and stale inputs to its phis.
    const auto& arms = join.terminator.successors;
    if (arms[0] == arms[1] || original.blocks[arms[0].value].predecessors.size() != 1 ||
        original.blocks[arms[1].value].predecessors.size() != 1) return {};
    // A retry can repeat both branches. Require the saved interface
    // transfers and return to cover at least their issue cost.
    if (transport + 1 < 2 * branch) return {};
    auto body = original;
    promote_scalar_slots(body, hir);
    if (!body.slots.empty()) return {};
    propagate_trivial_copies(body, hir);
    eliminate_dead_values(body, hir, options.floating_environment);
    for (auto block : {body.entry, test}) {
        for (auto id : body.blocks[block.value].values) {
            const auto& value = body.values[id.value];
            if (value.kind == ValueKind::Parameter) continue;
            if ((value.kind == ValueKind::PointerLoad || value.kind == ValueKind::IndexedLoad ||
                 value.kind == ValueKind::GlobalLoad) && !value.is_volatile_access &&
                if_conversion_scalar_type(hir, value.type)) continue;
            if (!safely_speculatable_for_if_conversion(value, body, hir)) return {};
        }
    }
    // Only split disjoint regions. In particular, a back edge must
    // never end up retrying after the first mutation of the state.
    std::vector<std::optional<std::size_t>> costs(body.blocks.size());
    const auto size = estimated_instructions(body, hir, subtarget, options, {}, {}, costs);
    if (size <= options.inline_unit_limit) return {};
    const DominatorTree dom(body);
    if (!reducible_control_flow(body, dom)) return {};
    std::size_t cost[2]{};
    bool returns[2]{};
    for (const auto& block : body.blocks) {
        if (block.id == body.entry || block.id == bypass || block.id == slow || block.id == test) continue;
        const bool left = dom.dominates(arms[0], block.id);
        const bool right = dom.dominates(arms[1], block.id);
        if (left == right) return {};
        const auto arm = right ? 1 : 0;
        cost[arm] += costs[block.id.value].value_or(0);
        returns[arm] |= block.terminator.kind == TerminatorKind::Return;
    }
    const auto hot = cost[0] < cost[1] ? 0U : 1U;
    const auto prefix = costs[body.entry.value].value_or(0) + costs[test.value].value_or(0);
    const auto copy = prefix + cost[hot] + transport;
    if (!returns[hot] || copy > cost[1 - hot] || copy > options.inline_unit_limit) return {};
    if (rare_blocks(original, hir)[arms[hot].value]) return {};
    const UseLists uses(body);
    for (const auto& block : body.blocks) {
        if (!dom.dominates(arms[hot], block.id)) continue;
        for (auto pred : block.predecessors)
            if (dom.dominates(block.id, pred)) return {};
        for (auto id : block.values) {
            auto& value = body.values[id.value];
            if (value.kind == ValueKind::Call) return {};
            // The fallback keeps the parameter live. Lifting a single
            // constant offset of it would need another preserved register
            // for the entire loop, even on paths that skip both tests.
            if (value.kind != ValueKind::IndexedAddress || uses.uses(id).size() != 1 ||
                body.values[value.operands[1].value].kind != ValueKind::ConstantInteger)
                continue;
            auto base = value.operands.front();
            while (body.values[base.value].kind == ValueKind::Cast &&
                   body.values[base.value].cast == CastOperation::Reinterpret)
                base = body.values[base.value].operands.front();
            if (body.values[base.value].kind == ValueKind::Parameter)
                value.keep_in_loop = true;
        }
    }

    auto& stub = body.blocks[slow.value];
    auto& check = body.blocks[test.value];
    check.predecessors = {bypass};
    std::erase_if(body.effects[check.effect.value].incoming,
                  [&](const EffectIncoming& edge) { return edge.predecessor == slow; });
    check.terminator.successors[1 - hot] = slow;
    stub.predecessors.push_back(test);
    body.effects[stub.effect.value].incoming.push_back({test, check.terminator.effect});
    stub.values.clear();
    stub.probes.clear();
    stub.terminator = {TerminatorKind::Return, stub.location, {}, {}, stub.effect};
    ManagedValue call;
    call.kind = ValueKind::Call;
    call.type = body.result_type;
    call.location = stub.location;
    call.callee = body.source;
    for (const auto arg : body.parameters) {
        call.operands.push_back(arg);
        call.call_arguments.push_back({arg, {}, body.values[arg.value].type});
    }
    const auto result = append_effectful_value(body, slow, std::move(call));
    if (!void_type(hir, body.result_type)) stub.terminator.value = result;
    prune_unreachable_blocks(body);
    refresh_debug_bindings(body);
    return body;
}

// Full inlining goes first. Revisit only callers of eligible private
// helpers, spending the remainder of the caller and group allowances.
void inline_guarded_returns(ManagedModule& module, hir::Module& hir, const Subtarget& subtarget,
                            const CompilerOptions& options, Diagnostics& diagnostics,
                            const data::Module& data, const CallTransport& transport,
                            const CallBinder& binder, InlineWalkBudget& spend, InlineBudgetUsage* usage) {
    if (spend.group && !*spend.group) return;
    const auto branch = *subtarget.target().cost_model.conditional_branch;
    std::unordered_map<std::uint32_t, ManagedFunction> headers;
    std::optional<CallSites> sites;
    for (const auto& body : module.functions) {
        const auto id = body.source.value;
        const auto& entity = hir.function(body.source);
        if (body.blocks.size() < 5 || body.blocks[body.entry.value].terminator.kind !=
                TerminatorKind::ConditionalBranch ||
            entity.abi_contract != hir::AbiContract::Dynamic || entity.abi_explicit ||
            entity.address_taken || entity.section || entity.mergeable || entity.noreturn() ||
            !body.labels.empty() || !entity.clobbers.empty() || entity.result_location ||
            has_function_attribute(entity, "noinline") ||
            has_function_attribute(entity, "always_inline") ||
            (!scalar_type(hir, body.result_type) && !void_type(hir, body.result_type)) ||
            std::ranges::any_of(entity.parameters, [&](const auto& arg) {
                return arg.mode != ParameterMode::In || !scalar_type(hir, arg.type);
            })) continue;
        const auto call = 1 + (transport ? transport(entity) : std::nullopt)
                                  .value_or(body.parameters.size());
        const auto& cpu = body.processor(subtarget);
        auto header = guarded_return(body, hir, cpu, options, call,
                                     std::max(1U, cpu.instruction_cost(branch).issue));
        if (!header) continue;
        if (!sites) sites = count_call_sites(module, hir, data);
        if (!sites->calls[id] || sites->kept[id] ||
            inline_blocker(body, entity, entity, hir, options, false, false) ||
            allocates_dynamic_stack(body) ||
            std::ranges::any_of(body.values, [](const auto& value) {
                return value.kind == ValueKind::ReturnAddress || value.kind == ValueKind::StackAddress;
            })) continue;
        std::vector<bool> seen(sites->edges.size());
        std::vector<hir::FunctionId> pending{body.source};
        while (!pending.empty() && !seen[id]) {
            const auto current = pending.back();
            pending.pop_back();
            for (const auto next : sites->edges[current.value])
                if (!seen[next.value]) {
                    seen[next.value] = true;
                    pending.push_back(next);
                }
        }
        if (!seen[id]) headers.emplace(id, std::move(*header));
    }
    if (headers.empty()) return;
    std::vector<std::optional<InlineSiteId>> visit(hir.functions.size());
    for (const auto& body : module.functions) {
        const auto id = body.source.value;
        if (!headers.contains(id) && std::ranges::any_of(sites->edges[id], [&](auto target) {
                return headers.contains(target.value);
            })) visit[id] = InlineSiteId{};
    }
    inline_managed_calls(module, hir, subtarget, options, diagnostics,
                         &data, transport, binder, spend, usage, visit, &headers);
}

} // namespace

void inline_calls(ManagedModule& module, hir::Module& hir_context,
                  const Subtarget& subtarget, const CompilerOptions& options,
                  Diagnostics& diagnostics, const data::Module* data_module,
                  const CallTransport& call_transport, InlineBudgetUsage* usage) {
    InlineWalkBudget spend{data_module ? options.inline_group_growth : std::nullopt, {}};
    const bool partial = data_module && options.inline_functions && options.tree_copy_prop &&
        options.inline_unit_limit && subtarget.target().cost_model.conditional_branch &&
        !module.sample_profile && resolved_bool(options, "f.partial-inlining");
    std::vector<std::optional<InlineSiteId>> revisit;
    if (data_module && options.inline_functions && (options.inline_functions_called_once || partial)) {
        spend.expanded_units.resize(hir_context.functions.size());
        revisit.resize(hir_context.functions.size());
    }
    const CallBinder binder(module, hir_context, subtarget, options, data_module);
    const auto bind = [&] {
        if (!binder.enabled) return;
        run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
            auto& function = module.functions[index];
            if (has_indirect_calls(function) && !binder(function).empty()) binder.clean(function);
        });
    };
    bind();
    // A function reads the constant that all its calls pass, or calls the
    // function, before its own calls are priced. A body may pass its own
    // argument on, so go down the call graph.
    if (data_module && options.tree_ccp) {
        std::vector<bool> changed(module.functions.size());
        while (propagate_constant_arguments(module, hir_context, changed)) bind();
    }
    if (data_module && !module.sample_profile && options.optimize_for != OptimizationGoal::Debug)
        infer_cold_functions(module, hir_context, *data_module);
    const auto prices = inline_managed_calls(module, hir_context, subtarget, options, diagnostics,
                                             data_module, call_transport, binder, spend, usage);
    if (!data_module || (!options.print_inlining && !options.inline_functions_called_once && !partial)) return;
    // The listing and called-once growth limits both price the bodies that
    // ordinary and required inlining left.
    std::vector<InlineSize> original;
    if (options.inline_functions_called_once) original.resize(hir_context.functions.size());
    if (options.inline_functions_called_once || options.print_inlining) {
        run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
            auto& function = module.functions[index];
            const auto id = function.source.value;
            const auto operations = !prices.empty() && prices[id] ? *prices[id]
                : estimated_instructions(function, hir_context, function.processor(subtarget), options);
            if (options.print_inlining)
                function.estimated_inline_bytes = operations * subtarget.target().cost_model.inline_instruction_bytes;
            if (options.inline_functions_called_once)
                original[id] = inline_size(function, hir_context, function.processor(subtarget), operations);
        });
    }
    // Specialization cleanup has no complete data-reference graph and must
    // leave the function set intact until its ABI plans have been rebuilt.
    if (options.inline_functions_called_once)
        inline_single_call_functions(module, hir_context, *data_module, subtarget, options,
                                     binder, original, revisit);
    // The ordinary walk sees calls cloned by its own splices. Called-once
    // inlining runs later, so feed just its newly exposed calls back through
    // the same evaluator with the caller's unspent budgets.
    if (std::ranges::any_of(revisit, [](const auto& site) { return site.has_value(); }))
        inline_managed_calls(module, hir_context, subtarget, options, diagnostics,
                             data_module, call_transport, binder, spend, usage, revisit);
    if (partial) {
        // The short path of a helper that a loop calls needs no share of the
        // percentage, which the ranked calls have used up.
        if (!options.inline_group_growth) spend.group.reset();
        inline_guarded_returns(module, hir_context, subtarget, options, diagnostics, *data_module,
                               call_transport, binder, spend, usage);
    }
}

namespace {

void discard_unreferenced_functions(ManagedModule& module, hir::Module& hir_module,
                                    const data::Module& data_module, InlineReferenceCache* cache) {
    std::vector<bool> live(hir_module.functions.size());
    std::vector<hir::FunctionId> pending;
    const auto mark = [&](hir::FunctionId id) {
        if (live[id.value]) return;
        live[id.value] = true;
        pending.push_back(id);
    };
    const auto mark_address = [&](const data::AddressConstant& address) {
        if (address.function) mark(*address.function);
        if (address.label) mark(hir_module.labels[address.label->value].owner);
    };
    std::unordered_set<std::string_view> targets;
    for (const auto& function : hir_module.functions) {
        if (function.alias_target) targets.insert(*function.alias_target);
        if (function.weakref_target) targets.insert(*function.weakref_target);
    }
    for (const auto& object : hir_module.objects) {
        if (object.alias_target) targets.insert(*object.alias_target);
        if (object.weakref_target) targets.insert(*object.weakref_target);
    }
    std::unordered_map<std::uint32_t, const ManagedFunction*> bodies;
    for (const auto& function : module.functions) {
        bodies.emplace(function.source.value, &function);
        const auto& entity = hir_module.function(function.source);
        if (entity.linkage == Linkage::Global || entity.used || entity.retain || entity.naked ||
            targets.contains(entity.link_symbol) ||
            (cache ? inline_references(function, *cache).patch_sink :
                std::ranges::any_of(function.values, [](const ManagedValue& value) {
                    return value.rare->patch_sink.has_value();
                }))) {
            mark(function.source);
        }
    }
    for (const auto& object : data_module.objects) {
        if (object.address) mark_address(*object.address);
        for (const auto& relocation : object.relocations)
            mark_address(relocation.address);
    }
    while (!pending.empty()) {
        const auto body = bodies.find(pending.back().value);
        pending.pop_back();
        if (body == bodies.end()) continue;
        const auto follow = [&](const ManagedValue& value) {
            if (value.callee) mark(*value.callee);
            if (value.label) mark(hir_module.labels[value.label->value].owner);
            if (value.rare->patch_initial_address) mark_address(*value.rare->patch_initial_address);
        };
        const auto& function = *body->second;
        if (cache) {
            for (const auto id : inline_references(function, *cache).in_body)
                follow(function.values[id.value]);
        } else {
            for (const auto& value : function.values) follow(value);
        }
    }
    std::erase_if(module.functions, [&](const ManagedFunction& function) {
        if (live[function.source.value]) return false;
        module.definitions.erase(function.source.value);
        hir_module.functions[function.source.value].ownership =
            hir::BodyOwnership::Discarded;
        return true;
    });
}

} // namespace

void discard_unreferenced_functions(ManagedModule& module, hir::Module& hir_module,
                                    const data::Module& data_module) {
    discard_unreferenced_functions(module, hir_module, data_module, nullptr);
}

} // namespace cross::mir
