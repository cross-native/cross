// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_peel.hpp"
#include "common/floating_semantics.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_inline.hpp"
#include "middle/mir_loop_memory.hpp"
#include "middle/mir_loop_vectorize.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_slp_group.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "middle/mir_unroll.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

bool iteration_integer(const hir::Module& hir_module, hir::TypeId type) {
    return integer_type(hir_module, type) && type_bits(hir_module, type) != 0;
}

class IterationEvaluator;

std::optional<UInt128> decided_constant_read(
    const ManagedFunction&, const hir::Module&, const TargetInfo&,
    const ConstantObjects&, IterationEvaluator&, const ManagedValue&, unsigned = 0);

// The trip proof evaluates only pure integer operations on known header
// phis. The cost simulation can also read scalar bits from immutable data.
class IterationEvaluator {
public:
    IterationEvaluator(const ManagedFunction& function,
                       const hir::Module& hir_module,
                       const std::unordered_map<std::uint32_t, UInt128>& phis,
                       const Subtarget* subtarget = nullptr, const ConstantObjects* objects = nullptr,
                       const CompilerOptions* options = nullptr)
        : function_(function), hir_module_(hir_module), phis_(phis),
          subtarget_(subtarget), objects_(objects), options_(options) {}

    std::optional<UInt128> operator()(ValueId id, unsigned depth = 0) {
        if (const auto found = memo_.find(id.value); found != memo_.end()) {
            return found->second;
        }
        const auto result = depth > 64 ? std::nullopt : evaluate(id, depth);
        memo_.emplace(id.value, result);
        return result;
    }

private:
    std::optional<UInt128> evaluate(ValueId id, unsigned depth) {
        const auto& value = function_.values[id.value];
        const bool integer = iteration_integer(hir_module_, value.type);
        if (!integer && !(options_ && floating_type(hir_module_, value.type))) return std::nullopt;
        if (objects_ && (value.kind == ValueKind::IndexedLoad || value.kind == ValueKind::PointerLoad))
            return decided_constant_read(function_, hir_module_, subtarget_->target(), *objects_, *this, value, depth);
        const auto bits = type_bits(hir_module_, value.type);
        const auto operand_bits = [&](std::size_t index) {
            return type_bits(hir_module_,
                             function_.values[value.operands[index].value].type);
        };
        // Only the price, never the trip proof, follows floating values.
        // Replay the ordinary folder on the decided inputs, including
        // conversions that can raise a trapped exception.
        if (options_ && value.kind == ValueKind::ConstantFloating)
            return UInt128{value.integer, value.integer_high};
        if (options_ && (value.kind == ValueKind::Cast || value.kind == ValueKind::Binary ||
                         value.kind == ValueKind::Unary || value.kind == ValueKind::Intrinsic) &&
            (!integer || (!value.operands.empty() &&
                          floating_type(hir_module_, function_.values[value.operands[0].value].type)))) {
            ManagedFunction trial;
            for (const auto operand : value.operands) {
                const auto input = (*this)(operand, depth + 1);
                if (!input) return std::nullopt;
                auto& literal = trial.values.emplace_back();
                literal.type = function_.values[operand.value].type;
                literal.kind = floating_type(hir_module_, literal.type)
                    ? ValueKind::ConstantFloating : ValueKind::ConstantInteger;
                literal.integer = input->low;
                literal.integer_high = input->high;
            }
            auto& op = trial.values.emplace_back(value);
            op.id = ValueId{static_cast<std::uint32_t>(op.operands.size())};
            for (std::uint32_t i = 0; i < op.operands.size(); ++i) op.operands[i] = ValueId{i};
            if (!fold_constants(trial, hir_module_, options_->floating_environment,
                                subtarget_->nan_encoding()) ||
                (op.kind != ValueKind::ConstantInteger && op.kind != ValueKind::ConstantFloating))
                return std::nullopt;
            return UInt128{op.integer, op.integer_high};
        }
        std::vector<std::optional<UInt128>> operands;
        if (value.kind != ValueKind::Select) {
            for (const auto operand : value.operands) {
                operands.push_back((*this)(operand, depth + 1));
                if (!operands.back()) return std::nullopt;
            }
        }
        switch (value.kind) {
        case ValueKind::ConstantInteger:
            return mask_to(UInt128{value.integer, value.integer_high}, bits);
        case ValueKind::Phi: {
            const auto found = phis_.find(id.value);
            if (found == phis_.end()) return std::nullopt;
            return found->second;
        }
        case ValueKind::Cast:
            if (!iteration_integer(hir_module_,
                                   function_.values[value.operands[0].value].type)) {
                return std::nullopt;
            }
            return fold_integer_cast(value.cast, *operands[0], operand_bits(0),
                                     bits);
        case ValueKind::Unary:
            switch (value.unary) {
            case UnaryOperation::Negate:
                return mask_to(negate(*operands[0]), bits);
            case UnaryOperation::BitNot:
                return mask_to(bit_not(*operands[0]), bits);
            case UnaryOperation::IsZero:
                return UInt128{*operands[0] == UInt128{} ? 1U : 0U};
            }
            return std::nullopt;
        case ValueKind::Binary:
            return fold_integer_binary(
                value.binary, *operands[0], *operands[1],
                comparison(value.binary) ? operand_bits(0) : bits);
        case ValueKind::Select: {
            const auto condition = (*this)(value.operands[0], depth + 1);
            if (!condition) return std::nullopt;
            return (*this)(value.operands[*condition != UInt128{} ? 1 : 2],
                           depth + 1);
        }
        default: return std::nullopt;
        }
    }

    const ManagedFunction& function_;
    const hir::Module& hir_module_;
    const std::unordered_map<std::uint32_t, UInt128>& phis_;
    const Subtarget* subtarget_;
    const ConstantObjects* objects_;
    const CompilerOptions* options_;
    std::unordered_map<std::uint32_t, std::optional<UInt128>> memo_;
};

// Adds the header phis that `id` reads through pure integer operations to
// `phis`; false when `id` reads anything else that a pass may change.
bool collect_iteration_phis(const ManagedFunction& function,
                            const hir::Module& hir_module, BlockId header,
                            const std::vector<std::optional<BlockId>>& definitions,
                            ValueId id, std::vector<ValueId>& phis,
                            std::unordered_set<std::uint32_t>& visited,
                            unsigned depth = 0) {
    if (!visited.insert(id.value).second) return true;
    const auto& value = function.values[id.value];
    if (depth > 64 || !iteration_integer(hir_module, value.type)) return false;
    switch (value.kind) {
    case ValueKind::ConstantInteger: return true;
    case ValueKind::Phi:
        if (definitions[id.value] != header) return false;
        phis.push_back(id);
        return true;
    case ValueKind::Cast:
    case ValueKind::Unary:
    case ValueKind::Binary:
    case ValueKind::Select: break;
    default: return false;
    }
    return std::all_of(
        value.operands.begin(), value.operands.end(), [&](ValueId operand) {
            return collect_iteration_phis(function, hir_module, header,
                                          definitions, operand, phis, visited,
                                          depth + 1);
        });
}

// The header values whose recurrences decide `id`, with the values each
// takes in the first pass; nothing when `id` reads anything else or a
// first value is not constant.
std::optional<std::pair<std::vector<ValueId>,
                        std::unordered_map<std::uint32_t, UInt128>>>
iteration_state(const ManagedFunction& function, const hir::Module& hir_module,
                const std::vector<std::optional<BlockId>>& definitions,
                const CanonicalLoop& loop, BlockId latch, ValueId id) {
    std::vector<ValueId> phis;
    std::unordered_set<std::uint32_t> visited;
    if (!collect_iteration_phis(function, hir_module, loop.header, definitions,
                                id, phis, visited)) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < phis.size(); ++index) {
        const auto next = phi_value_from(function.values[phis[index].value], latch);
        if (!next || !collect_iteration_phis(function, hir_module, loop.header,
                                             definitions, *next, phis,
                                             visited)) {
            return std::nullopt;
        }
    }
    std::unordered_map<std::uint32_t, UInt128> state;
    const std::unordered_map<std::uint32_t, UInt128> outside;
    IterationEvaluator evaluate(function, hir_module, outside);
    for (const auto phi : phis) {
        const auto value = evaluate(
            *phi_value_from(function.values[phi.value], loop.preheader));
        if (!value) return std::nullopt;
        state.emplace(phi.value, *value);
    }
    return std::pair{std::move(phis), std::move(state)};
}

// How many passes a loop can make when its header, before anything that
// could end a pass or be observed, accesses an object of known extent at an
// index that the header recurrences decide: no pass can access outside the
// object, which would be undefined. Nothing when no such access exists or
// more than `limit` passes stay inside.
std::optional<unsigned> extent_bounded_passes(
    const ManagedFunction& function, const hir::Module& hir_module,
    const TargetInfo& target, const floating::Environment& environment,
    const std::vector<std::optional<BlockId>>& definitions,
    const CanonicalLoop& loop, BlockId latch, unsigned limit) {
    for (const auto id : function.blocks[loop.header.value].values) {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Phi) continue;
        std::optional<ValueId> address_base;
        std::optional<ValueId> index;
        std::optional<hir::TypeId> element;
        if (!value.is_volatile_access && value.kind == ValueKind::IndexedLoad &&
            value.operands.size() == 2) {
            address_base = value.operands[0];
            index = value.operands[1];
            element = hir_module.type(function.values[value.operands[0].value].type)
                          .pointee;
        } else if (!value.is_volatile_access &&
                   ((value.kind == ValueKind::PointerLoad &&
                     value.operands.size() == 1) ||
                    (value.kind == ValueKind::PointerStore &&
                     value.operands.size() == 2))) {
            const auto& address = function.values[value.operands[0].value];
            if (address.kind == ValueKind::IndexedAddress &&
                address.operands.size() == 2) {
                address_base = address.operands[0];
                index = address.operands[1];
                element = hir_module.type(address.type).pointee;
            }
        }
        if (address_base && element) {
            while (function.values[address_base->value].kind ==
                       ValueKind::Cast &&
                   function.values[address_base->value].cast ==
                       CastOperation::Reinterpret &&
                   function.values[address_base->value].operands.size() == 1) {
                address_base = function.values[address_base->value].operands[0];
            }
            const auto& base = function.values[address_base->value];
            const auto object_type =
                base.kind == ValueKind::GlobalAddress && base.object
                    ? std::optional{hir_module.object(*base.object).type}
                : base.kind == ValueKind::SlotAddress && base.slot
                    ? std::optional{function.slots[base.slot->value].type}
                    : std::nullopt;
            const auto stride = storage_size(hir_module, *element, target);
            const auto access = storage_size(
                hir_module,
                value.kind == ValueKind::PointerStore
                    ? function.values[value.operands[1].value].type
                    : value.type,
                target);
            const auto size = object_type
                ? storage_size(hir_module, *object_type, target) : 0;
            const auto bits =
                type_bits(hir_module, function.values[index->value].type);
            const auto state = size != 0 && stride != 0 && access != 0 &&
                    bits == hir_module.address_bits && bits <= 64
                ? iteration_state(function, hir_module, definitions, loop,
                                  latch, *index)
                : std::nullopt;
            if (state) {
                auto [phis, values] = *state;
                const auto inside = [&](UInt128 raw) {
                    auto element_index = static_cast<std::int64_t>(raw.low);
                    if (bits < 64 && (raw.low >> (bits - 1U)) != 0) {
                        element_index -= std::int64_t{1} << (bits - 1U);
                        element_index -= std::int64_t{1} << (bits - 1U);
                    }
                    if (element_index < 0 ||
                        static_cast<std::uint64_t>(element_index) >
                            size / stride) {
                        return false;
                    }
                    return static_cast<std::uint64_t>(element_index) * stride +
                               access <= size;
                };
                for (unsigned passes = 0; passes <= limit; ++passes) {
                    IterationEvaluator evaluate(function, hir_module, values);
                    const auto offset = evaluate(*index);
                    if (!offset) return std::nullopt;
                    if (!inside(*offset)) {
                        if (passes == 0) return std::nullopt;
                        return passes;
                    }
                    std::unordered_map<std::uint32_t, UInt128> next;
                    for (const auto phi : phis) {
                        const auto updated = evaluate(
                            *phi_value_from(function.values[phi.value], latch));
                        if (!updated) return std::nullopt;
                        next.emplace(phi.value, *updated);
                    }
                    values = std::move(next);
                }
                return std::nullopt;
            }
        }
        // A pass may end, or be observed, before an access that follows.
        if (value.effect_output || value.is_volatile_access ||
            value.kind == ValueKind::Call ||
            traps_in_place(value, function, hir_module, environment)) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// An address index that the header recurrences decide in a pass,
// sign-extended from its width as a constant index is.
std::optional<std::int64_t> decided_index(const ManagedFunction& function,
                                          const hir::Module& hir_module,
                                          const TargetInfo& target,
                                          IterationEvaluator& evaluate,
                                          ValueId id, unsigned depth = 0) {
    const auto value = evaluate(id, depth);
    const auto size =
        hir::natural_size(hir_module, function.values[id.value].type, target);
    if (!value || !size || *size == 0 || *size > 8) return std::nullopt;
    const auto bits = static_cast<unsigned>(*size * 8);
    auto integer = value->low;
    if (bits < 64) {
        integer &= (std::uint64_t{1} << bits) - 1U;
        if (((integer >> (bits - 1U)) & 1U) != 0) {
            integer |= ~((std::uint64_t{1} << bits) - 1U);
        }
    }
    return static_cast<std::int64_t>(integer);
}

// The bits at the load's pass-specific address, in target byte order.
std::optional<UInt128> decided_constant_read(
    const ManagedFunction& function, const hir::Module& hir_module,
    const TargetInfo& target, const ConstantObjects& objects,
    IterationEvaluator& evaluate, const ManagedValue& load, unsigned depth) {
    const bool indexed = load.kind == ValueKind::IndexedLoad;
    if (load.is_volatile_access ||
        (!indexed && load.kind != ValueKind::PointerLoad) ||
        load.operands.size() != (indexed ? 2U : 1U)) {
        return std::nullopt;
    }
    std::int64_t offset = 0;
    // Adds `index` elements of the pointee of `pointer`.
    const auto displace = [&](ValueId index, hir::TypeId pointer) {
        const auto value =
            decided_index(function, hir_module, target, evaluate, index, depth + 1);
        if (!value) return false;
        const auto& type = hir_module.type(pointer);
        const auto stride =
            type.kind == hir::Type::Kind::Pointer && type.pointee
                ? std::max<std::uint64_t>(
                      1, storage_size(hir_module, *type.pointee, target))
                : 1U;
        const auto sum = static_cast<__int128_t>(offset) +
                         static_cast<__int128_t>(*value) *
                             static_cast<__int128_t>(stride);
        if (sum < std::numeric_limits<std::int64_t>::min() ||
            sum > std::numeric_limits<std::int64_t>::max()) {
            return false;
        }
        offset = static_cast<std::int64_t>(sum);
        return true;
    };
    auto address = load.operands[0];
    if (indexed &&
        !displace(load.operands[1], function.values[address.value].type)) {
        return std::nullopt;
    }
    const auto pointer = [&](ValueId id) {
        return hir_module.type(function.values[id.value].type).kind ==
               hir::Type::Kind::Pointer;
    };
    for (unsigned step = 0; step < 64; ++step) {
        const auto& value = function.values[address.value];
        if (value.kind == ValueKind::GlobalAddress && value.object) {
            const auto size = hir::natural_size(hir_module, load.type, target);
            if (!size || !*size) return std::nullopt;
            return objects.read_scalar(hir_module, load.type, *value.object,
                                       offset, *size);
        }
        if (value.kind == ValueKind::Cast &&
            value.cast == CastOperation::Reinterpret &&
            value.operands.size() == 1 && pointer(value.id) &&
            pointer(value.operands[0])) {
            address = value.operands[0];
        } else if (value.kind == ValueKind::IndexedAddress &&
                   value.operands.size() == 2 &&
                   displace(value.operands[1], value.type)) {
            address = value.operands[0];
        } else {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// Extra header recurrences can decide addresses and internal branches even
// when the loop's exit test cannot be evaluated.
void complete_iteration_state(
    const ManagedFunction& function, const hir::Module& module,
    const std::vector<std::optional<BlockId>>& definitions,
    const CanonicalLoop& loop, BlockId latch, std::vector<ValueId>& phis,
    std::unordered_map<std::uint32_t, UInt128>& state) {
    for (const auto id : function.blocks[loop.header.value].values) {
        if (function.values[id.value].kind != ValueKind::Phi ||
            state.contains(id.value)) continue;
        if (const auto other = iteration_state(function, module, definitions, loop, latch, id)) {
            for (const auto phi : other->first) {
                if (state.emplace(phi.value, other->second.at(phi.value)).second)
                    phis.push_back(phi);
            }
        }
    }
}

void advance_iteration(const ManagedFunction& function, BlockId latch,
                       std::span<const ValueId> phis, IterationEvaluator& evaluate,
                       std::unordered_map<std::uint32_t, UInt128>& state) {
    std::unordered_map<std::uint32_t, UInt128> next;
    for (const auto phi : phis) {
        if (const auto incoming = phi_value_from(function.values[phi.value], latch)) {
            if (const auto value = evaluate(*incoming)) next.emplace(phi.value, *value);
        }
    }
    state = std::move(next);
}

// A same-width scalar view within the integer register file keeps the bits
// in place. A view into the floating register file may still need a move.
bool free_peel_cast(const ManagedFunction& function, const hir::Module& module,
                    const ManagedValue& value) {
    if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret)
        return false;
    const auto source = function.values[value.operands[0].value].type;
    const auto general = [&](hir::TypeId type) {
        return pointer_type(module, type) ||
               (integer_type(module, type) && module.type(type).builtin != BuiltinType::Bool);
    };
    return source == value.type ||
           (general(source) && general(value.type) &&
            type_bits(module, source) == type_bits(module, value.type));
}

bool preset_peel_limit(const CompilerOptions& options, std::string_view key) {
    const auto* setting = find_resolved_option(options, key);
    return !setting || (setting->origin != OptionOrigin::CommandLine &&
                        setting->origin != OptionOrigin::Profile);
}

struct PeelCost {
    std::size_t kept;
    std::size_t before_discounts;
    std::size_t setup;
    bool pays_for_setup;
};

// Price reachable operations after folding each copy. A load pays once
// along the continuing path if an earlier copy must have read those bytes
// and no reachable copy may write them.
PeelCost kept_operations(
    const ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options, const ConstantObjects* objects,
    bool folds, bool forwards, bool specialize, const CanonicalLoop& loop, const CompletePeel& peel,
    const DominatorTree& dominators,
    const std::vector<std::optional<BlockId>>& definitions, bool reuse_within_copy = false) {
    const auto& target = subtarget.target();
    std::vector<ValueId> phis;
    std::unordered_map<std::uint32_t, UInt128> state;
    if (folds)
        complete_iteration_state(function, hir_module, definitions, loop, peel.latch, phis, state);
    std::unordered_map<std::uint32_t, bool> invariants;
    const auto invariant = [&](auto&& self, ValueId id, unsigned depth) -> bool {
        const auto block = definitions[id.value];
        if (!block || !loop.blocks.contains(block->value)) return true;
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Phi || is_effectful_value(value) || depth >= 64) {
            return false;
        }
        if (const auto found = invariants.find(id.value); found != invariants.end()) {
            return found->second;
        }
        const bool result = std::all_of(value.operands.begin(), value.operands.end(),
                                        [&](ValueId operand) {
                                            return self(self, operand, depth + 1);
                                        });
        invariants.emplace(id.value, result);
        return result;
    };

    struct RepeatedLoad {
        MemoryAccess access;
        std::optional<unsigned> first_carried;
        std::size_t repeats{};
        std::set<std::tuple<std::uint32_t, std::uint64_t, std::uint64_t>> expressions{};
    };
    using Location = std::tuple<MemoryAddress::Base, std::uint32_t, std::int64_t,
                                std::optional<std::uint32_t>, std::uint64_t, std::uint32_t>;
    std::map<Location, std::deque<RepeatedLoad>> loads;
    std::vector<MemoryAccess> stores;
    std::optional<AccessAnalysis> analysis;
    const bool price = specialize && folds && !peel.bounded && peel.early.empty();
    if (price || (folds && forwards && peel.backedges)) analysis.emplace(function, hir_module, target);
    bool reuse = folds && forwards && peel.backedges;
    std::set<std::tuple<bool, unsigned, std::uint64_t, std::uint64_t>> literals;
    std::set<std::tuple<MemoryAddress::Base, std::uint32_t, std::int64_t>> addresses;
    std::size_t kept = 0;
    std::size_t free_casts = 0;
    std::size_t constant_stores = 0, materials = 0, folded_work = 0;
    for (unsigned copy = 0; copy <= peel.backedges; ++copy) {
        IterationEvaluator evaluate(function, hir_module, state, &subtarget, specialize ? objects : nullptr,
                                    price ? &options : nullptr);
        const AccessAnalysis::IndexValue index_value = [&](ValueId id) {
            return decided_index(function, hir_module, target, evaluate, id);
        };
        const auto pointer = [&](ValueId id) {
            return hir_module.type(function.values[id.value].type).kind ==
                   hir::Type::Kind::Pointer;
        };
        // Whether folding makes `id` a constant, or an address at a constant
        // displacement, which the accesses through it absorb. A pointer view of
        // such an address is another, and a view or an integer conversion of a
        // constant is a constant.
        const auto folded = [&](auto&& self, ValueId id, unsigned depth) -> bool {
            const auto& value = function.values[id.value];
            switch (value.kind) {
            case ValueKind::ConstantInteger:
            case ValueKind::ConstantFloating: return true;
            case ValueKind::IndexedAddress:
                return value.operands.size() == 2 &&
                       evaluate(value.operands[1]).has_value();
            case ValueKind::Cast: {
                if (value.operands.size() != 1 || depth >= 64) break;
                const auto source = value.operands[0];
                const auto source_type = function.values[source.value].type;
                const bool view =
                    value.cast == CastOperation::Reinterpret &&
                    (pointer(id) ? pointer(source)
                                 : !pointer(source) &&
                                       type_bits(hir_module, value.type) ==
                                           type_bits(hir_module, source_type));
                const bool conversion =
                    (value.cast == CastOperation::SignExtend ||
                     value.cast == CastOperation::ZeroExtend ||
                     value.cast == CastOperation::Truncate) &&
                    integer_type(hir_module, value.type) &&
                    integer_type(hir_module, source_type);
                if (view || conversion) return self(self, source, depth + 1);
                break;
            }
            default: break;
            }
            return evaluate(id) ||
                   (objects && (!specialize || !iteration_integer(hir_module, value.type)) &&
                    decided_constant_read(function, hir_module, target, *objects, evaluate, value));
        };

        std::unordered_map<std::uint32_t, RepeatedLoad*> carried_loads;
        std::vector<BlockId> pending{loop.header};
        std::unordered_set<std::uint32_t> reached{loop.header.value};
        while (!pending.empty()) {
            const auto& block = function.blocks[pending.back().value];
            pending.pop_back();
            const bool carried = dominators.dominates(block.id, peel.latch);
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.kind == ValueKind::Phi || value.kind == ValueKind::ConstantInteger ||
                    value.kind == ValueKind::ConstantFloating) continue;
                if (folds && (folded(folded, id, 0) || invariant(invariant, id, 0))) {
                    if (price && (ordinary_load_kind(value.kind) || value.kind == ValueKind::Binary) &&
                        !invariant(invariant, id, 0) && block.terminator.value != id)
                        ++folded_work;
                    continue;
                }
                if (folds && free_peel_cast(function, hir_module, value)) {
                    ++free_casts;
                    continue;
                }
                ++kept;
                if (price) {
                    // A binary expression of the same forwarded read and
                    // the same folded operand is also available in later
                    // copies. Apply its discount with the read's alias test.
                    if (carried && reuse && value.kind == ValueKind::Binary &&
                        !traps_in_place(value, function, hir_module, options.floating_environment)) {
                        for (unsigned i = 0; i < 2; ++i) {
                            const auto read = carried_loads.find(value.operands[i].value);
                            if (read == carried_loads.end()) continue;
                            const auto other = evaluate(value.operands[1U - i]);
                            if (other && !read->second->expressions.emplace(id.value, other->low, other->high).second)
                                ++read->second->repeats;
                        }
                    }
                    // Charge only folded values that survive as operands.
                    // A cheap integer ALU operand can be immediate.
                    // Share materialized literals across the copies.
                    for (const auto operand : value.operands) {
                        if (value.kind == ValueKind::IndexedLoad && operand == value.operands[1]) continue;
                        // An address passed on as a value needs its own
                        // adjustment. For a memory operand charge only the
                        // displacement that the access cannot absorb below.
                        if (pointer(operand)) {
                            if ((operand == value.operands.front() &&
                                 (value.kind == ValueKind::PointerLoad || value.kind == ValueKind::PointerStore ||
                                  value.kind == ValueKind::IndexedLoad || value.kind == ValueKind::IndexedAddress)) ||
                                !folded(folded, operand, 0) || invariant(invariant, operand, 0)) continue;
                            const auto at = analysis->decompose(operand, index_value);
                            if (!at.index && at.offset && addresses.emplace(at.base, at.id, at.offset).second)
                                materials += subtarget.integer_constant_materialization_cost(
                                    {hir_module.address_bits, static_cast<std::uint64_t>(at.offset), 0, true});
                            continue;
                        }
                        const auto& input = function.values[operand.value];
                        if (input.kind == ValueKind::ConstantInteger || input.kind == ValueKind::ConstantFloating)
                            continue;
                        const auto number = evaluate(operand);
                        if (!number) continue;
                        const auto width = type_bits(hir_module, input.type);
                        const bool fp = floating_type(hir_module, input.type);
                        const auto cost = subtarget.integer_constant_materialization_cost(
                            {width, number->low, number->high, !fp && signed_type(hir_module, input.type)});
                        if (!fp && (value.kind == ValueKind::Binary || value.kind == ValueKind::Call) &&
                            cost <= 1) continue;
                        if (literals.emplace(fp, width, number->low, number->high).second)
                            materials += cost;
                    }
                    if (value.kind == ValueKind::Cast && target.cost_model.scalar_conversion_instructions &&
                        (floating_type(hir_module, value.type) ||
                         floating_type(hir_module, function.values[value.operands[0].value].type))) {
                        const auto cost = target.cost_model.scalar_conversion_instructions(
                            subtarget, value.cast, type_bits(hir_module, function.values[value.operands[0].value].type),
                            type_bits(hir_module, value.type));
                        if (cost) kept += cost - 1;
                    }
                }
                if (!analysis || !is_effectful_value(value)) continue;
                const auto access = analysis->access(value, index_value);
                if (price && access && target.cost_model.base_displacement &&
                    !target.cost_model.base_displacement(access->size, access->address.offset)) {
                    kept += subtarget.integer_constant_materialization_cost(
                        {hir_module.address_bits, static_cast<std::uint64_t>(access->address.offset), 0, true});
                }
                if (price && access && value.kind == ValueKind::PointerStore &&
                    !access->address.index && evaluate(value.operands.back())) ++constant_stores;
                if (!reuse) continue;
                if (!access) {
                    // Forwarding drops available loads at unmodeled effects.
                    reuse = false;
                    continue;
                }
                if (!ordinary_load_kind(value.kind)) {
                    stores.push_back(*access);
                    continue;
                }
                const auto& at = access->address;
                if ((at.base == MemoryAddress::Base::Value &&
                     !invariant(invariant, ValueId{at.id}, 0)) ||
                    (at.index && !invariant(invariant, *at.index, 0))) continue;
                const auto index = at.index ? std::optional{at.index->value} : std::nullopt;
                auto& reads = loads[{at.base, at.id, at.offset, index, at.scale, value.type.value}];
                const auto found = std::ranges::find(reads, *access, &RepeatedLoad::access);
                if (found == reads.end()) {
                    reads.push_back({*access, carried ? std::optional{copy} : std::nullopt});
                    if (price && carried) carried_loads.emplace(id.value, &reads.back());
                    continue;
                } else if (found->first_carried) {
                    if (*found->first_carried < copy) {
                        ++found->repeats;
                    } else if (reuse_within_copy && carried) {
                        // Both reads dominate the latch and are ordered.
                        // Only credit a full instruction when the rolled
                        // loop cannot already issue two loads as a pair.
                        const auto alignment = value.memory_alignment ? value.memory_alignment
                            : access_alignment(hir_module, value.type, target);
                        MemoryAccessCostQuery query{static_cast<unsigned>(access->size), alignment, false};
                        const auto single = subtarget.memory_access_instructions(options, query);
                        query.count = 2;
                        const auto pair = subtarget.memory_access_instructions(options, query);
                        if (single && pair >= 2 * single) ++found->repeats;
                    }
                } else if (carried) {
                    found->first_carried = copy;
                }
                if (price && carried)
                    carried_loads.emplace(id.value, &*found);
            }
            if (block.id == peel.exiting && copy == peel.backedges && !peel.keep_last_test) continue;
            const auto& terminator = block.terminator;
            const auto condition = folds && terminator.kind == TerminatorKind::ConditionalBranch &&
                    terminator.value ? evaluate(*terminator.value) : std::nullopt;
            for (std::size_t index = 0; index < terminator.successors.size(); ++index) {
                const auto successor = terminator.successors[index];
                if ((!condition || (index == 0) == (*condition != UInt128{})) &&
                    successor != loop.header && loop.blocks.contains(successor.value) &&
                    reached.insert(successor.value).second) pending.push_back(successor);
            }
        }
        if (copy != peel.backedges) advance_iteration(function, peel.latch, phis, evaluate, state);
    }
    const bool decided_stores = constant_stores && kept == constant_stores;
    kept += materials;
    const auto before_discounts = kept + free_casts;
    if (reuse) {
        for (const auto& entry : loads) {
            for (const auto& read : entry.second) {
                if (read.repeats && std::ranges::none_of(stores, [&](const MemoryAccess& store) {
                        return analysis->may_access_loop_store(store, read.access, false);
                    })) kept -= read.repeats;
            }
        }
    }
    // For a store loop at the preset budget, eliminated work can pay
    // for setup. Count repeated reads and expressions net of alias
    // checks, without free casts. Only fully decided stores can pay
    // for extra passes, out of folded work other than the induction.
    const auto passes = peel.backedges + (peel.exiting != loop.header);
    bool pays_for_setup = false;
    if (price && kept - materials <= options.peel_limit &&
        (decided_stores || passes <= options.peel_times)) {
        const auto saved = decided_stores ? folded_work - std::min<std::size_t>(folded_work, passes)
                                          : before_discounts - kept - free_casts;
        const auto fetch = loop_instruction_budget(subtarget, options).fetch;
        pays_for_setup = saved >= materials + (kept + fetch - 1) / fetch;
    }
    return {kept, before_discounts, materials, pays_for_setup};
}

} // namespace

// Plan a complete peel when the exit test is decided or the number of
// passes is bounded, with separate limits on the raw and kept copies.
std::optional<CompletePeel> plan_complete_peel(
    const ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const ConstantObjects* objects, bool folds, bool forwards,
    const DominatorTree& dominators,
    const std::vector<std::optional<BlockId>>& definitions,
    const CanonicalLoop& loop, unsigned limit, unsigned times,
    bool extent_bounds, DominatingEdgeIndex& edges, bool specialize,
    bool exact_linear, bool nested) {
    const auto& target = subtarget.target();
    const auto& environment = options.floating_environment;
    if (function.blocks[loop.header.value].copies_priced) return {};
    if (std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const ManagedLabel& label) {
                        return loop.blocks.contains(label.block.value);
                    })) {
        return std::nullopt;
    }
    const auto& header = function.blocks[loop.header.value];
    if (header.predecessors.size() != 2) return std::nullopt;
    const auto latch = header.predecessors[0] == loop.preheader
                           ? header.predecessors[1]
                           : header.predecessors[0];
    std::optional<std::pair<BlockId, BlockId>> exit_edge;
    std::size_t size = 0;
    // A call costs a pass more than the loop's control, so a loop that makes
    // one is peeled only when its copies keep no more than the loop does.
    // The loop's branch counts, and conversions that change no bits do not.
    bool calls = false;
    std::size_t views = 0;
    bool stores = false;
    CompletePeel peel{loop.header, loop.preheader, latch, {}, {}, {}, 0, false, false, {}};
    bool floating_work = false;
    for (const auto member : loop.blocks) peel.blocks.push_back(BlockId{member});
    std::sort(peel.blocks.begin(), peel.blocks.end(),
              [](BlockId a, BlockId b) { return a.value < b.value; });
    for (const auto member : peel.blocks) {
        const auto& block = function.blocks[member.value];
        if (block.terminator.kind != TerminatorKind::Branch &&
            block.terminator.kind != TerminatorKind::ConditionalBranch) {
            return std::nullopt;
        }
        for (const auto successor : block.terminator.successors) {
            if (loop.blocks.contains(successor.value)) continue;
            if (!exit_edge || block.id == loop.header) {
                if (exit_edge) peel.early.push_back(*exit_edge);
                exit_edge = {block.id, successor};
            } else {
                peel.early.emplace_back(block.id, successor);
            }
        }
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Binary && floating_type(hir_module, value.type) &&
                !traps_in_place(value, function, hir_module, environment))
                floating_work = true;
            switch (value.kind) {
            case ValueKind::Parameter:
            case ValueKind::VariadicState:
            case ValueKind::PatchValue:
            case ValueKind::DynamicStackSave:
            case ValueKind::DynamicAlloca:
            case ValueKind::DynamicStackRestore: return std::nullopt;
            case ValueKind::Phi:
            case ValueKind::ConstantInteger:
            case ValueKind::ConstantFloating: break;
            case ValueKind::Call: calls = true; ++size; break;
            case ValueKind::PointerStore: stores = true; ++size; break;
            default: ++size;
            }
            if (free_peel_cast(function, hir_module, value)) ++views;
        }
    }
    if (!exit_edge) return std::nullopt;
    peel.share_floating = floating_work && peel.early.size() == 1;
    if (!peel.early.empty() && ((!specialize && !peel.share_floating) || calls || !folds ||
        exit_edge->first != loop.header ||
        std::ranges::any_of(peel.early, [&](const auto& edge) { return edge.first == loop.header; })))
        return std::nullopt;
    peel.exiting = exit_edge->first;
    peel.exit = exit_edge->second;
    const auto& terminator = function.blocks[peel.exiting.value].terminator;
    if (terminator.kind != TerminatorKind::ConditionalBranch ||
        !terminator.value || !dominators.dominates(peel.exiting, latch)) {
        return std::nullopt;
    }
    const bool exit_on_true = terminator.successors[0] == peel.exit;

    const bool indexed_results = specialize && nested && floating_work && stores && !calls &&
        peel.early.empty() && preset_peel_limit(options, "f.peel-limit") && limit == options.peel_limit &&
        std::ranges::any_of(peel.blocks, [&](BlockId block) {
            return std::ranges::any_of(function.blocks[block.value].values, [&](ValueId id) {
                const auto& write = function.values[id.value];
                if (write.kind != ValueKind::PointerStore || write.is_volatile_access) return false;
                const auto& addr = function.values[write.operands[0].value];
                if (addr.kind != ValueKind::IndexedAddress) return false;
                const auto& index = function.values[addr.operands[1].value];
                const auto& read = index.kind == ValueKind::Cast ? function.values[index.operands[0].value] : index;
                return read.kind == ValueKind::PointerLoad && !read.is_volatile_access;
            });
        });
    const bool price_stores = specialize && folds && stores && !calls && peel.early.empty() && !exact_linear &&
        !nested && preset_peel_limit(options, "f.peel-limit") && limit == options.peel_limit;
    const bool price_more_passes = price_stores && options.expensive_optimizations &&
                                   preset_peel_limit(options, "f.peel-times");
    const auto scan_times = price_more_passes ? std::max(times, limit) : times;
    const auto fits = [&] {
        const auto copies = std::uint64_t{peel.backedges} + 1U;
        peel.growth = peel.backedges * size;
        if (!(specialize && folds && !peel.bounded && peel.early.empty()) &&
            copies * size <= limit && (!calls || copies == 1)) return true;
        const auto [kept, before_discounts, setup, pays_for_setup] = kept_operations(
            function, hir_module, subtarget, options, objects, folds, forwards, specialize,
            loop, peel, dominators, definitions,
            specialize && nested && !peel.bounded && peel.early.empty());
        // The no-growth test for calls compares MIR operations on
        // both sides. The target budget also pays for literal setup.
        if (calls && kept - setup > size - views + subtarget.target().cost_model.branch_words) return false;
        peel.discounted = before_discounts > limit;
        peel.growth = kept - std::min(kept, size);
        const auto passes = peel.backedges + (peel.exiting != loop.header);
        return (passes <= times && (kept <= limit || (indexed_results && !peel.bounded && kept <= 2 * limit))) ||
               (price_stores && pays_for_setup);
    };
    if (exact_linear && (calls || !peel.early.empty() || peel.exiting != loop.header ||
                         std::ranges::any_of(peel.blocks, [&](BlockId block) {
                             return block != peel.header &&
                                    function.blocks[block.value].terminator.kind != TerminatorKind::Branch;
                         }))) return std::nullopt;
    auto decided = iteration_state(function, hir_module, definitions, loop,
                                   latch, *terminator.value);
    if (exact_linear && !decided) return std::nullopt;
    if (!decided) {
        if (!specialize && !peel.early.empty()) return std::nullopt;
        // Every pass may leave, so give a shared exit an edge of its own.
        const auto& exit = function.blocks[peel.exit.value];
        if (size == 0 || function.effects[exit.effect.value].kind != EffectKind::Phi)
            return std::nullopt;
        const auto raw = std::min<std::uint64_t>(limit / size, times);
        const auto scan = static_cast<unsigned>(
            folds ? std::min<std::uint64_t>(16U * std::uint64_t{limit} / size, times) : raw);
        const auto extent = extent_bounds && (peel.early.empty() || specialize)
            ? extent_bounded_passes(function, hir_module, target, environment,
                                    definitions, loop, latch, scan)
            : std::nullopt;
        // The final header can only exit and does not consume a body pass.
        const auto scan_visits = scan + (scan != std::numeric_limits<unsigned>::max());
        auto passes = range_bounded_passes(
            function, hir_module, dominators, loop.preheader, loop.header,
            latch, *terminator.value, exit_on_true,
            peel.early.empty() ? extent.value_or(static_cast<unsigned>(raw)) : scan_visits, edges);
        if (!passes) {
            passes = extent;
            peel.keep_last_test = !peel.early.empty() && extent.has_value();
        }
        if (!passes || (calls && *passes > 1U)) return std::nullopt;
        peel.backedges = *passes - 1U;
        peel.bounded = true;
        peel.dedicate_exit = exit.predecessors.size() != 1;
        peel.growth = peel.backedges * size;
        if ((extent || !peel.early.empty()) && !fits()) return std::nullopt;
        return peel;
    }
    auto& [phis, state] = *decided;
    // A loop tested at its header runs only that test in its last pass,
    // which does not count.
    const unsigned final_pass = peel.exiting == loop.header ? 0U : 1U;
    for (unsigned backedges = 0;; ++backedges) {
        IterationEvaluator evaluate(function, hir_module, state);
        const auto condition = evaluate(*terminator.value);
        if (!condition) return std::nullopt;
        const bool leaves = (*condition != UInt128{}) == exit_on_true;
        if (std::uint64_t{backedges} + (leaves ? 0U : 1U) + final_pass > scan_times)
            return std::nullopt;
        if (leaves) {
            peel.backedges = backedges;
            return peel.share_floating || fits() ? std::optional{std::move(peel)} : std::nullopt;
        }
        if ((std::uint64_t{backedges} + 2U) * size > 16U * std::uint64_t{limit})
            return std::nullopt;
        advance_iteration(function, latch, phis, evaluate, state);
    }
}

namespace {

// Every pass of a bounded peel may leave, so the exit, whose only
// predecessor was the loop, merges what each pass leaves with: its phis
// take one incoming value per pass, and code after the loop reads a phi of
// each pass's value, or recomputes a pure integer or address computation
// from the phis of its operands, which needs no copy on every exit edge.
template <typename MapBlock, typename MapEffect, typename MapValue,
          typename InLoop>
void leave_bounded_peel(ManagedFunction& function,
                        const hir::Module& hir_module, const CompletePeel& peel,
                        std::span<const BlockId> outside, unsigned copies,
                        MapBlock map_block, MapEffect map_effect,
                        MapValue map_value, InLoop in_loop) {
    const auto exiting_effect =
        function.blocks[peel.exiting.value].terminator.effect;
    std::vector<BlockId> exitings;
    for (unsigned copy = 0; copy < copies; ++copy) {
        exitings.push_back(map_block(peel.exiting, copy));
    }
    {
        auto& exit = function.blocks[peel.exit.value];
        exit.predecessors = exitings;
        auto& effect = function.effects[exit.effect.value];
        effect.incoming.clear();
        for (unsigned copy = 0; copy < copies; ++copy) {
            effect.incoming.push_back(
                {exitings[copy], map_effect(exiting_effect, copy)});
        }
    }
    std::vector<ValueId> phis;
    std::vector<ValueId> computed;
    std::unordered_map<std::uint32_t, ValueId> left;
    const auto recomputable = [&](const ManagedValue& value) {
        if (is_effectful_value(value) || value.is_volatile_access) return false;
        switch (value.kind) {
        case ValueKind::ConstantInteger:
        case ValueKind::IndexedAddress:
            return true;
        case ValueKind::Cast:
            return value.cast == CastOperation::SignExtend ||
                   value.cast == CastOperation::ZeroExtend ||
                   value.cast == CastOperation::Truncate ||
                   value.cast == CastOperation::Reinterpret;
        case ValueKind::Unary:
        case ValueKind::Binary: {
            // A floating comparison returns a boolean. Carry that result
            // out of the loop instead of repeating a signaling operation.
            const auto input = function.values[value.operands.front().value].type;
            if (floating_type(hir_module, input) || vector_floating_type(hir_module, input))
                return false;
            return value.kind == ValueKind::Unary ||
                   (value.binary != BinaryOperation::SignedDivide &&
                    value.binary != BinaryOperation::UnsignedDivide &&
                    value.binary != BinaryOperation::SignedRemainder &&
                    value.binary != BinaryOperation::UnsignedRemainder);
        }
        default: return false;
        }
    };
    const auto at_exit = [&](auto&& self, ValueId id) -> ValueId {
        if (!in_loop(id)) return id;
        if (const auto found = left.find(id.value); found != left.end()) {
            return found->second;
        }
        auto value = function.values[id.value];
        const bool phi = value.kind == ValueKind::Phi;
        if (!phi && recomputable(value) &&
            std::all_of(value.operands.begin(), value.operands.end(),
                        [&](ValueId operand) {
                            return !in_loop(operand) ||
                                   function.values[operand.value].kind ==
                                       ValueKind::Phi ||
                                   recomputable(function.values[operand.value]);
                        })) {
            for (auto& operand : value.operands) operand = self(self, operand);
            value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            computed.push_back(value.id);
        } else {
            ManagedValue merged;
            merged.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            merged.location = value.location;
            merged.inline_site = value.inline_site;
            merged.type = value.type;
            merged.kind = ValueKind::Phi;
            for (unsigned copy = 0; copy < copies; ++copy) {
                merged.incoming.push_back({map_block(peel.exiting, copy),
                                           map_value(id, copy)});
            }
            value = std::move(merged);
            phis.push_back(value.id);
        }
        const auto result = value.id;
        function.values.push_back(std::move(value));
        left.emplace(id.value, result);
        return result;
    };
    for (const auto id_block : outside) {
        auto& block = function.blocks[id_block.value];
        const auto values = block.values;
        for (const auto id : values) {
            if (function.values[id.value].kind == ValueKind::Phi &&
                block.id == peel.exit) {
                std::vector<PhiIncoming> incoming;
                for (const auto& edge : function.values[id.value].incoming) {
                    for (unsigned copy = 0; copy < copies; ++copy) {
                        incoming.push_back(
                            {exitings[copy], map_value(edge.value, copy)});
                    }
                }
                function.values[id.value].incoming = std::move(incoming);
                continue;
            }
            for (std::size_t operand = 0;
                 operand < function.values[id.value].operands.size();
                 ++operand) {
                const auto mapped =
                    at_exit(at_exit, function.values[id.value].operands[operand]);
                function.values[id.value].operands[operand] = mapped;
            }
            for (std::size_t argument = 0;
                 argument < function.values[id.value].call_arguments.size();
                 ++argument) {
                if (const auto source =
                        function.values[id.value].call_arguments[argument].value) {
                    const auto mapped = at_exit(at_exit, *source);
                    function.values[id.value].call_arguments[argument].value =
                        mapped;
                }
            }
            for (std::size_t edge = 0;
                 edge < function.values[id.value].incoming.size(); ++edge) {
                const auto mapped =
                    at_exit(at_exit, function.values[id.value].incoming[edge].value);
                function.values[id.value].incoming[edge].value = mapped;
            }
        }
        if (block.terminator.value) {
            block.terminator.value = at_exit(at_exit, *block.terminator.value);
        }
    }
    auto& exit_values = function.blocks[peel.exit.value].values;
    const auto first_non_phi = std::find_if(
        exit_values.begin(), exit_values.end(), [&](ValueId id) {
            return function.values[id.value].kind != ValueKind::Phi;
        });
    auto position = exit_values.insert(first_non_phi, phis.begin(), phis.end());
    position += static_cast<std::ptrdiff_t>(phis.size());
    exit_values.insert(position, computed.begin(), computed.end());
}

} // namespace

// Replaces the loop with one copy per pass through its header, in order.
// Each copy starts with the values its header phis take in that pass; the
// exit test leaves only in the last copy, whose values the code after the
// loop reads. A bounded loop's copies keep their exit tests, and its last
// copy leaves without one.
std::pair<unsigned, unsigned> peel_completely(ManagedFunction& function,
                     const hir::Module& hir_module, const CompletePeel& peel,
                     PeelLayout* batch, const UseLists* uses,
                     bool locate_copies, std::vector<BlockId>* origins) {
    const unsigned copies = peel.backedges + 1U;
    const unsigned last = peel.backedges;
    const auto block_base = static_cast<std::uint32_t>(function.blocks.size());
    const auto value_base = static_cast<std::uint32_t>(function.values.size());
    const auto effect_base = static_cast<std::uint32_t>(function.effects.size());
    std::unordered_map<std::uint32_t, std::uint32_t> block_index, member_index, phi_index, effect_index;
    std::vector<ValueId> members;
    std::vector<ValueId> header_phis;
    std::vector<EffectId> effects;
    for (std::uint32_t index = 0; index < peel.blocks.size(); ++index) {
        const auto id = peel.blocks[index];
        block_index[id.value] = index;
        const auto& block = function.blocks[id.value];
        effect_index[block.effect.value] =
            static_cast<std::uint32_t>(effects.size());
        effects.push_back(block.effect);
        for (const auto value_id : block.values) {
            const auto& value = function.values[value_id.value];
            if (id == peel.header && value.kind == ValueKind::Phi) {
                phi_index[value_id.value] =
                    static_cast<std::uint32_t>(header_phis.size());
                header_phis.push_back(value_id);
                continue;
            }
            member_index[value_id.value] =
                static_cast<std::uint32_t>(members.size());
            members.push_back(value_id);
            if (value.effect_output) {
                effect_index[value.effect_output->value] =
                    static_cast<std::uint32_t>(effects.size());
                effects.push_back(*value.effect_output);
            }
        }
    }
    const auto block_count = static_cast<std::uint32_t>(peel.blocks.size());
    const auto member_count = static_cast<std::uint32_t>(members.size());
    const auto effect_count = static_cast<std::uint32_t>(effects.size());
    std::vector<std::vector<ValueId>> starts(copies);
    const auto map_value = [&](ValueId id, unsigned copy) {
        if (phi_index.contains(id.value)) {
            return starts[copy][phi_index[id.value]];
        }
        if (member_index.contains(id.value)) {
            return ValueId{value_base + copy * member_count +
                           member_index[id.value]};
        }
        return id;
    };
    const auto map_block = [&](BlockId id, unsigned copy) {
        return BlockId{block_base + copy * block_count + block_index[id.value]};
    };
    const auto map_effect = [&](EffectId id, unsigned copy) {
        if (effect_index.contains(id.value)) {
            return EffectId{effect_base + copy * effect_count +
                            effect_index[id.value]};
        }
        return id;
    };
    for (unsigned copy = 0; copy < copies; ++copy) {
        for (const auto phi : header_phis) {
            const auto& value = function.values[phi.value];
            starts[copy].push_back(
                copy == 0 ? *phi_value_from(value, peel.preheader)
                          : map_value(*phi_value_from(value, peel.latch),
                                      copy - 1U));
        }
    }

    const auto preheader_effect =
        function.blocks[peel.preheader.value].terminator.effect;
    const auto latch_effect =
        function.blocks[peel.latch.value].terminator.effect;
    const auto header_effect = function.blocks[peel.header.value].effect;
    const auto exiting_effect =
        function.blocks[peel.exiting.value].terminator.effect;
    for (unsigned copy = 0; copy < copies; ++copy) {
        for (const auto member : members) {
            auto clone = function.values[member.value];
            clone.id = map_value(member, copy);
            for (auto& operand : clone.operands) {
                operand = map_value(operand, copy);
            }
            for (auto& argument : clone.call_arguments) {
                if (argument.value) {
                    argument.value = map_value(*argument.value, copy);
                }
            }
            for (auto& incoming : clone.incoming) {
                incoming.predecessor = map_block(incoming.predecessor, copy);
                incoming.value = map_value(incoming.value, copy);
            }
            if (clone.effect_input) {
                clone.effect_input = map_effect(*clone.effect_input, copy);
            }
            if (clone.effect_output) {
                clone.effect_output = map_effect(*clone.effect_output, copy);
            }
            function.values.push_back(std::move(clone));
        }
        for (const auto source : effects) {
            auto effect = function.effects[source.value];
            effect.id = map_effect(source, copy);
            if (effect.input) effect.input = map_effect(*effect.input, copy);
            if (effect.operation) {
                effect.operation = map_value(*effect.operation, copy);
            }
            if (source == header_effect) {
                effect.incoming = {
                    copy == 0
                        ? EffectIncoming{peel.preheader, preheader_effect}
                        : EffectIncoming{map_block(peel.latch, copy - 1U),
                                         map_effect(latch_effect, copy - 1U)}};
            } else {
                for (auto& incoming : effect.incoming) {
                    incoming.predecessor = map_block(incoming.predecessor, copy);
                    incoming.effect = map_effect(incoming.effect, copy);
                }
            }
            function.effects.push_back(std::move(effect));
        }
    }

    std::vector<ManagedBlock> blocks;
    blocks.reserve(copies * block_count);
    for (unsigned copy = 0; copy < copies; ++copy) {
        for (const auto source_id : peel.blocks) {
            const auto& source = function.blocks[source_id.value];
            ManagedBlock block;
            block.id = map_block(source_id, copy);
            block.location = source.location;
            block.probes = source.probes;
            for (const auto id : source.values) {
                if (!phi_index.contains(id.value)) {
                    block.values.push_back(map_value(id, copy));
                }
            }
            copy_debug_bindings(function, source_id, block, 0,
                                [&](ValueId id) { return map_value(id, copy); });
            if (source_id == peel.header) {
                block.predecessors = {copy == 0
                                          ? peel.preheader
                                          : map_block(peel.latch, copy - 1U)};
            } else {
                for (const auto predecessor : source.predecessors) {
                    block.predecessors.push_back(map_block(predecessor, copy));
                }
            }
            block.effect = map_effect(source.effect, copy);
            auto& terminator = block.terminator;
            terminator = source.terminator;
            terminator.effect = map_effect(source.terminator.effect, copy);
            if (terminator.value) {
                terminator.value = map_value(*terminator.value, copy);
            }
            // The successor of a pass is the next pass's header.
            const auto successor = [&](BlockId id) {
                if (!block_index.contains(id.value)) return id;
                return id == peel.header ? map_block(id, copy + 1U)
                                         : map_block(id, copy);
            };
            if (source_id == peel.exiting && peel.bounded && (copy != last || peel.keep_last_test)) {
                for (auto& target : terminator.successors) {
                    if (target != peel.exit) target = successor(target);
                }
            } else if (source_id == peel.exiting) {
                const auto inside = source.terminator.successors[0] == peel.exit
                                        ? source.terminator.successors[1]
                                        : source.terminator.successors[0];
                terminator.kind = TerminatorKind::Branch;
                terminator.value.reset();
                terminator.successors = {copy == last ? peel.exit
                                                      : successor(inside)};
            } else if (source_id == peel.latch && copy == last) {
                // A further header visit is impossible. With only an extent
                // bound, this latch can still take its own exit.
                terminator.value.reset();
                if (peel.keep_last_test && terminator.kind == TerminatorKind::ConditionalBranch &&
                    terminator.successors[0] != terminator.successors[1]) {
                    const auto other = terminator.successors[0] == peel.header
                        ? terminator.successors[1] : terminator.successors[0];
                    terminator.kind = TerminatorKind::Branch;
                    terminator.successors = {successor(other)};
                } else {
                    terminator.kind = TerminatorKind::Unreachable;
                    terminator.successors.clear();
                }
            } else {
                for (auto& target : terminator.successors) {
                    target = successor(target);
                }
            }
            blocks.push_back(std::move(block));
        }
    }

    // Enter the first pass and leave from the last one.
    auto& preheader = function.blocks[peel.preheader.value];
    std::replace(preheader.terminator.successors.begin(),
                 preheader.terminator.successors.end(), peel.header,
                 map_block(peel.header, 0));
    auto& old_header = function.blocks[peel.header.value];
    std::erase(old_header.predecessors, peel.preheader);
    std::erase_if(function.effects[header_effect.value].incoming,
                  [&](const EffectIncoming& incoming) {
                      return incoming.predecessor == peel.preheader;
                  });
    for (const auto phi : header_phis) {
        erase_if(function.values[phi.value].incoming,
                      [&](const PhiIncoming& incoming) {
                          return incoming.predecessor == peel.preheader;
                      });
    }
    if (!peel.bounded && peel.early.empty()) {
        for (auto& binding : function.debug_bindings) {
            if (binding.block.value < block_base && !block_index.contains(binding.block.value) && binding.value)
                binding.value = map_value(*binding.value, last);
        }
    }
    const auto last_exiting = map_block(peel.exiting, last);
    auto& exit = function.blocks[peel.exit.value];
    // Visit external readers in block order, including the exit's edge
    // phis even if they only carry values defined outside the loop.
    std::vector<BlockId> outside{peel.exit};
    if (uses) {
        const auto readers = [&](ValueId id) {
            for (const auto& use : uses->uses(id)) {
                const auto owner = use.user ? *uses->definition_block(*use.user) : use.block;
                if (!block_index.contains(owner.value)) outside.push_back(owner);
            }
        };
        for (const auto id : members) readers(id);
        for (const auto id : header_phis) readers(id);
        std::sort(outside.begin(), outside.end(), [](BlockId a, BlockId b) { return a.value < b.value; });
        outside.erase(std::unique(outside.begin(), outside.end()), outside.end());
    } else {
        outside.clear();
        for (std::uint32_t i = 0; i < block_base; ++i)
            if (!block_index.contains(i)) outside.push_back(BlockId{i});
    }
    if (peel.bounded && peel.early.empty()) {
        leave_bounded_peel(
            function, hir_module, peel, outside, copies, map_block,
            map_effect, map_value, [&](ValueId id) {
                return phi_index.contains(id.value) || member_index.contains(id.value);
            });
    }
    if (peel.early.empty()) {
        std::replace(exit.predecessors.begin(), exit.predecessors.end(),
                     peel.exiting, last_exiting);
        for (auto& incoming : function.effects[exit.effect.value].incoming) {
            if (incoming.predecessor != peel.exiting) continue;
            incoming.predecessor = last_exiting;
            incoming.effect = map_effect(exiting_effect, last);
        }
        // Code after the loop reads the values of the last pass.
        for (const auto owner : outside) {
            if (peel.bounded) break;
            auto& block = function.blocks[owner.value];
            for (const auto id : block.values) {
                auto& value = function.values[id.value];
                for (auto& operand : value.operands) operand = map_value(operand, last);
                for (auto& argument : value.call_arguments) {
                    if (argument.value) {
                        argument.value = map_value(*argument.value, last);
                    }
                }
                for (auto& incoming : value.incoming) {
                    if (incoming.predecessor == peel.exiting) {
                        incoming.predecessor = last_exiting;
                    }
                    incoming.value = map_value(incoming.value, last);
                }
            }
            if (block.terminator.value) {
                block.terminator.value = map_value(*block.terminator.value, last);
            }
        }
    }
    auto repeated_exits = peel.early;
    if (!repeated_exits.empty()) repeated_exits.emplace_back(peel.exiting, peel.exit);
    for (const auto& [from, to] : repeated_exits) {
        const unsigned begin = from == peel.exiting && !peel.bounded ? last : 0U;
        auto& side = function.blocks[to.value];
        std::erase(side.predecessors, from);
        auto& incoming_effects = function.effects[side.effect.value].incoming;
        std::erase_if(incoming_effects, [&](const EffectIncoming& e) { return e.predecessor == from; });
        for (unsigned copy = begin; copy < copies; ++copy) {
            const auto pred = map_block(from, copy);
            side.predecessors.push_back(pred);
            incoming_effects.push_back(
                {pred, map_effect(function.blocks[from.value].terminator.effect, copy)});
        }
        for (const auto id : side.values) {
            auto& phi = function.values[id.value];
            if (phi.kind != ValueKind::Phi) continue;
            const auto value = phi_value_from(phi, from);
            if (!value) continue;
            erase_if(phi.incoming, [&](const PhiIncoming& e) { return e.predecessor == from; });
            for (unsigned copy = begin; copy < copies; ++copy)
                phi.incoming.push_back({map_block(from, copy), map_value(*value, copy)});
        }
    }

    // Lay the passes out where the loop was; the loop itself is unreachable.
    std::optional<PeelLayout> single;
    if (!batch) single.emplace(block_base);
    auto& layout = batch ? *batch : *single;
    for (const auto id : peel.blocks) layout.removed[id.value] = true;
    for (auto& block : blocks) {
        layout.copies[peel.header.value].push_back(block.id);
        function.blocks.push_back(std::move(block));
    }
    if (batch) return {};
    const auto order = layout.order();
    std::pair<unsigned, unsigned> region{};
    if (!peel.early.empty() || locate_copies) {
        const auto live = reachable_blocks(function, {}, {}, true);
        for (const auto id : order) {
            if (!live[id.value]) continue;
            if (id.value >= block_base) {
                ++region.second;
                if (origins) origins->push_back(peel.blocks[(id.value - block_base) % block_count]);
            } else if (!region.second) ++region.first;
        }
    }
    reorder_blocks(function, order);
    eliminate_unreachable_blocks(function);
    return region;
}

void peel_single_iteration_remainders(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CompletePeel> remainders) {
    if (remainders.empty()) return;
    PeelLayout layout(function.blocks.size());
    for (const auto& remainder : remainders) {
        peel_completely(function, hir_module, remainder, &layout);
    }
    reorder_blocks(function, layout.order());
    eliminate_unreachable_blocks(function);
}

namespace {

// insert_edge_block, with the block following `from` in function order.
void split_edge(ManagedFunction& function, BlockId from, BlockId to) {
    const auto id = insert_edge_block(function, from, to);
    std::vector<BlockId> order;
    order.reserve(function.blocks.size());
    for (std::uint32_t index = 0; index < id.value; ++index) {
        order.push_back(BlockId{index});
        if (BlockId{index} == from) order.push_back(id);
    }
    reorder_blocks(function, order);
}

// Close direct uses on a dominating exit. A phi that already reads a loop
// edge is closed. Each copy will contribute that edge's value and effect.
bool close_peel_exits(ManagedFunction& function, const CompletePeel& peel,
                      const CanonicalLoop& loop, const DominatorTree& dom, bool allow_shared_exit) {
    const UseLists uses(function);
    std::vector<BlockId> exits{peel.exit};
    for (const auto& edge : peel.early) exits.push_back(edge.second);
    for (const auto block : peel.blocks) {
        for (const auto id : function.blocks[block.value].values) {
            std::unordered_map<std::uint32_t, ValueId> merged;
            for (const auto& use : uses.uses(id)) {
                auto at = use.block;
                if (use.kind == UseKind::PhiIncoming)
                    at = function.values[use.user->value].incoming[use.index].predecessor;
                if (loop.blocks.contains(at.value)) continue;
                const auto where = std::ranges::find_if(exits, [&](BlockId exit) {
                    const auto& predecessors = function.blocks[exit.value].predecessors;
                    return (allow_shared_exit || predecessors.size() == 1) && dom.dominates(exit, at) &&
                        std::ranges::all_of(predecessors, [&](BlockId pred) {
                            return loop.blocks.contains(pred.value) && dom.dominates(block, pred);
                        });
                });
                if (where == exits.end()) return false;
                if (!merged.contains(where->value)) {
                    auto& exit = function.blocks[where->value];
                    ManagedValue phi;
                    phi.type = function.values[id.value].type;
                    phi.location = exit.location;
                    phi.kind = ValueKind::Phi;
                    phi.id = {static_cast<std::uint32_t>(function.values.size())};
                    for (const auto pred : exit.predecessors) phi.incoming.push_back({pred, id});
                    merged.emplace(where->value, phi.id);
                    exit.values.insert(exit.values.begin(), phi.id);
                    function.values.push_back(std::move(phi));
                }
                rewrite_recorded_use(function, use, id, merged.at(where->value));
            }
        }
    }
    return true;
}

std::size_t copied_operations(const ManagedFunction& function, const ManagedBlock& block) {
    return static_cast<std::size_t>(std::ranges::count_if(block.values, [&](ValueId id) {
        const auto kind = function.values[id.value].kind;
        return kind != ValueKind::Phi && kind != ValueKind::ConstantInteger &&
               kind != ValueKind::ConstantFloating;
    }));
}

// Compare the same paths through the rolled body and its specialized copies.
// Charge each copy's text even when a previous copy usually exits.
bool profitable_exit_copies(const ManagedFunction& function, const ManagedFunction& trial,
                            const hir::Module& module, const ManagedModule& managed,
                            const Subtarget& subtarget, const CompilerOptions& options,
                            const CanonicalLoop& loop, std::span<const ManagedBlock> blocks,
                            std::span<const BlockId> origins, bool nested,
                            const std::unordered_set<std::uint32_t>& folded_reads,
                            std::uint64_t growth_entry_threshold) {
    const auto first = blocks.front().id.value;
    const auto local = [&](BlockId id) { return id.value >= first && id.value - first < blocks.size(); };
    const auto control = subtarget.target().cost_model.conditional_branch;
    const unsigned branch = control ? std::max(1U, subtarget.instruction_cost(*control).issue) : 1U;
    const auto body_cost = [&](const ManagedFunction& body, const ManagedBlock& block) {
        return block.values.empty() ? std::size_t{0} :
            estimated_instructions(body, module, subtarget, options, {}, block.values);
    };
    std::vector<std::size_t> rolled(function.blocks.size());
    std::size_t old_size = 0, old_tests = 0;
    for (const auto member : loop.blocks) {
        const auto& block = function.blocks[member];
        rolled[member] = body_cost(function, block) +
            branch * (block.terminator.kind == TerminatorKind::ConditionalBranch ||
                      std::ranges::find(block.terminator.successors, loop.header) != block.terminator.successors.end());
        old_size += rolled[member];
        old_tests += block.terminator.kind == TerminatorKind::ConditionalBranch;
    }
    const auto predictions = predict_branches(function, module);
    std::vector<sample::BlockCount> counts;
    if (managed.sample_profile) {
        counts = sample_block_counts(managed, function, module, true);
    }
    if (!counts.empty() && !counts[loop.preheader.value].executions) return false;
    const auto odds = [&](const ManagedBlock& block) {
        if (!counts.empty()) {
            const auto total = counts[block.id.value].executions;
            for (unsigned i = 0; i < 2 && total; ++i) {
                const auto& to = function.blocks[block.terminator.successors[i].value];
                if (to.predecessors.size() != 1) continue;
                const auto n = std::min(total, counts[to.id.value].executions);
                const auto probability = static_cast<std::uint64_t>(
                    static_cast<__uint128_t>(n) * branch_certain / total);
                return i == 0 ? probability : branch_certain - probability;
            }
        }
        const auto& prediction = predictions[block.id.value];
        return prediction ? prediction->taken : branch_certain / 2;
    };

    std::vector<unsigned> predecessors(blocks.size());
    std::vector<bool> reachable(blocks.size());
    std::vector<std::uint64_t> visits(blocks.size());
    std::vector<BlockId> ready;
    for (const auto& block : blocks) {
        auto& n = predecessors[block.id.value - first];
        n = static_cast<unsigned>(std::ranges::count_if(block.predecessors, local));
        if (!n) {
            if (origins[block.id.value - first] != loop.header) return false;
            reachable[block.id.value - first] = true;
            visits[block.id.value - first] = branch_certain;
            ready.push_back(block.id);
        }
    }
    std::size_t new_size = 0, new_tests = 0, kept = 0, visited = 0;
    std::int64_t saving = 0;
    bool specializes = false;
    std::unordered_set<std::uint32_t> region;
    while (!ready.empty()) {
        const auto id = ready.back();
        ready.pop_back();
        ++visited;
        const auto i = id.value - first;
        const auto& block = trial.blocks[id.value];
        const auto& original = function.blocks[origins[i].value];
        const auto& term = block.terminator;
        const bool test = term.kind == TerminatorKind::ConditionalBranch;
        const auto truth = test ? folded_integer_constant(trial, module, *term.value) : std::nullopt;
        const auto cost = body_cost(trial, block) + (test && !truth ? branch : 0U);
        if (reachable[i]) {
            kept += copied_operations(trial, block);
            if (kept > options.peel_limit) return false;
            new_size += cost;
            new_tests += test && !truth;
            specializes |= folded_reads.contains(id.value) || (truth && original.id != loop.header);
            region.insert(id.value);
        }
        saving += (static_cast<std::int64_t>(rolled[original.id.value]) -
                   static_cast<std::int64_t>(cost)) * static_cast<std::int64_t>(visits[i]);
        const auto taken = !test ? visits[i] : truth ? (*truth != UInt128{} ? visits[i] : 0U) :
                           apply_branch_probability(visits[i], odds(original));
        for (unsigned edge = 0; edge < term.successors.size(); ++edge) {
            const auto next = term.successors[edge];
            if (!local(next)) continue;
            if (reachable[i] && (!truth || (edge == 0) == (*truth != UInt128{})))
                reachable[next.value - first] = true;
            visits[next.value - first] += edge == 0 ? taken : visits[i] - taken;
            if (!--predecessors[next.value - first]) ready.push_back(next);
        }
    }
    if (visited != blocks.size() || saving <= 0) return false;
    const auto [budget, fetch] = loop_instruction_budget(subtarget, options);
    if (new_size > old_size + budget) return false;
    const RegisterBudget registers(trial, module, subtarget, options, 0, std::nullopt, true);
    if (registers.modeled()) {
        const auto live = block_liveness(trial);
        auto capacity = registers.capacity();
        if (!loop_uses_integer_pairs(trial, registers, live, region)) {
            const RegisterBudget narrow(trial, module, subtarget, options,
                                        0, subtarget.integer_register_bits(), true);
            capacity[0] = narrow.capacity()[0];
        }
        const RegisterBudget original(function, module, subtarget, options, 0, std::nullopt, true);
        const auto before = loop_pressure(function, original, block_liveness(function), loop.blocks, {}, true);
        std::vector<std::array<unsigned, 2>> peaks(trial.blocks.size());
        loop_pressure(trial, registers, live, region, peaks, true);
        // Charge a store and reload for each additional live register over
        // capacity at a block's peak, at that copy's execution frequency.
        const auto bytes = std::max(1U, subtarget.integer_register_bits() / 8U);
        const auto load = subtarget.memory_access_instructions(options, {bytes, bytes, false, false});
        const auto store = subtarget.memory_access_instructions(options, {bytes, bytes, true, false});
        const auto pair = std::max(1U, load) + std::max(1U, store);
        for (const auto id : region) {
            for (unsigned bank = 0; bank < capacity.size(); ++bank) {
                const auto available = std::max(before.peak[bank], capacity[bank]);
                if (peaks[id][bank] <= available) continue;
                const auto excess = peaks[id][bank] - available;
                new_size += excess * pair;
                saving -= static_cast<std::int64_t>(visits[id - first]) * excess *
                          (pair + registers.loop_load_interlock(bank));
            }
        }
    }
    const auto growth = new_size - std::min(old_size, new_size);
    if (growth > budget || saving <= 0) return false;
    // Pure loop-control savings do not repay fetching a longer search
    // once per call. An enclosing loop can reuse the copied instructions.
    if (growth && !specializes && !nested) return false;
    auto expected = static_cast<std::uint64_t>(saving);
    if (growth && managed.sample_profile) {
        // Extra text also occupies the function on paths bypassing the loop.
        if (counts.empty()) return false;
        // Samples on the path into a loop can also cover code before its
        // test. Only visits supported at the header can repay added text.
        const auto entries = std::min(counts[loop.preheader.value].executions,
                                      counts[loop.header.value].executions);
        // Rare entries can pay for a compact copy chain. Fetching several
        // extra lines on a cold call can cost more than the saved branches.
        if (!entries || (growth > fetch && entries < growth_entry_threshold)) return false;
        const auto calls = counts[function.entry.value].executions;
        if (!specializes && (growth > fetch || !calls || entries / 2 < calls)) return false;
        if (entries < calls) {
            const auto frequency = static_cast<std::uint64_t>(
                static_cast<__uint128_t>(entries) * branch_certain / calls);
            expected = apply_branch_probability(expected, frequency);
        }
    }
    // Each additional conditional site also needs its own prediction,
    // even when all the copies fit in the instruction cache.
    const auto extra_tests = new_tests - std::min(old_tests, new_tests);
    const auto prediction_cost = growth ? extra_tests * branch * branch_certain : 0;
    return expected > prediction_cost &&
        static_cast<__uint128_t>(expected - prediction_cost) * fetch > growth * branch_certain;
}

} // namespace

// Combine the constant parts of a specialized unsigned index within its
// original width, before any conversion to the target's address size.
bool fold_copy_index_offsets(ManagedFunction& function, const hir::Module& module,
                             BlockId copy) {
    bool changed = false;
    const auto offset = [&](ValueId id) -> std::optional<std::pair<ValueId, UInt128>> {
        const auto& op = function.values[id.value];
        if (op.kind != ValueKind::Binary || !unsigned_integer_type(module, op.type) ||
            (op.binary != BinaryOperation::Add && op.binary != BinaryOperation::Subtract))
            return {};
        auto variable = op.operands[0], literal = op.operands[1];
        auto amount = folded_integer_constant(function, module, literal);
        if (!amount && op.binary == BinaryOperation::Add) {
            std::swap(variable, literal);
            amount = folded_integer_constant(function, module, literal);
        }
        if (!amount) return {};
        return std::pair{variable, op.binary == BinaryOperation::Add ? *amount : negate(*amount)};
    };
    auto& values = function.blocks[copy.value].values;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto id = values[i];
        const auto outer = offset(id);
        if (!outer) continue;
        const auto inner = offset(outer->first);
        if (!inner) continue;
        ManagedValue literal;
        literal.id = {static_cast<std::uint32_t>(function.values.size())};
        literal.type = function.values[id.value].type;
        literal.location = function.values[id.value].location;
        literal.inline_site = function.values[id.value].inline_site;
        make_integer_constant(literal, mask_to(add(inner->second, outer->second), type_bits(module, literal.type)));
        const auto constant = literal.id;
        function.values.push_back(std::move(literal));
        function.values[id.value].binary = BinaryOperation::Add;
        function.values[id.value].operands = {inner->first, constant};
        values.insert(values.begin() + static_cast<std::ptrdiff_t>(i), constant);
        ++i;
        changed = true;
    }
    return changed;
}

namespace {

// Price the cleaned copies. When testing reassociated indices, require an
// ordinary load in a copy to reach a read outside the copied region.
std::pair<bool, bool> clean_early_peel_trial(
    ManagedFunction& trial, const hir::Module& module, const Subtarget& subtarget,
    const CompilerOptions& options, const BytePointers& byte_pointers,
    unsigned first, unsigned count, bool check_floats, bool check_exit_loads) {
    if (options.tree_copy_prop) propagate_trivial_copies(trial, module);
    (void)fold_constants(trial, module, options.floating_environment, subtarget.nan_encoding());
    const auto blocks = std::span(trial.blocks).subspan(first, count);
    const auto float_ops = [&] {
        unsigned operations = 0;
        if (check_floats) {
            for (const auto& block : blocks)
                for (const auto id : block.values) {
                    const auto& v = trial.values[id.value];
                    if (v.kind == ValueKind::Binary && floating_type(module, v.type)) ++operations;
                }
        }
        return operations;
    };
    const auto before = float_ops();
    eliminate_fully_redundant_expressions(trial, module, subtarget, options, byte_pointers);

    bool serves_exit = false;
    std::unordered_set<std::uint32_t> loads;
    std::function<void(BlockId, ValueId, ValueId)> forwarded;
    if (check_exit_loads) {
        for (const auto& block : blocks)
            for (const auto id : block.values)
                if (ordinary_load_kind(trial.values[id.value].kind)) loads.insert(id.value);
        forwarded = [&](BlockId block, ValueId, ValueId reaching) {
            if ((block.value < first || block.value - first >= count) && loads.contains(reaching.value))
                serves_exit = true;
        };
    }
    const auto room = call_register_room(trial, module, subtarget, options);
    if (forward_memory_values(trial, module, subtarget, nullptr, &room, nullptr, forwarded))
        eliminate_fully_redundant_expressions(trial, module, subtarget, options, byte_pointers);
    return {check_floats && float_ops() < before, serves_exit};
}

// Try the copied CFG off to the side: exits can shorten the path through
// it. Preserve the existing budget for shared floating expressions.
bool try_early_peel(ManagedFunction& function, const hir::Module& module,
                    const Subtarget& subtarget, const CompilerOptions& options,
                    const CanonicalLoop& loop, const DominatorTree& dom,
                    const CompletePeel& peel, const ManagedModule& managed,
                    const ConstantObjects* objects, const BytePointers& byte_pointers, bool nested,
                    std::uint64_t growth_entry_threshold) {
    if (!options.tree_fre || !peel.backedges) return false;
    auto candidate = function;
    if (!close_peel_exits(candidate, peel, loop, dom, options.optimize_for == OptimizationGoal::Speed))
        return false;
    std::vector<BlockId> origins;
    const auto [first, count] = peel_completely(candidate, module, peel, nullptr, nullptr, false, &origins);
    const auto normalize = [&](ManagedFunction& copy) {
        bool changed = false;
        for (const auto& block : std::span(copy.blocks).subspan(first, count))
            changed |= fold_copy_index_offsets(copy, module, block.id);
        return changed;
    };
    // Leave other loop decisions in their original pipeline order. Only
    // the proven index rewrites are replayed on an accepted candidate.
    auto trial = candidate;
    const bool folded = options.optimize_for == OptimizationGoal::Speed &&
                        options.tree_reassoc && normalize(trial);
    const bool check_floats = peel.share_floating && !peel.bounded;
    auto [shares_floating, serves_exit] = clean_early_peel_trial(
        trial, module, subtarget, options, byte_pointers, first, count, check_floats, folded);
    if (folded && !serves_exit) {
        trial = candidate;
        shares_floating = clean_early_peel_trial(
            trial, module, subtarget, options, byte_pointers, first, count, check_floats, false).first;
    }
    const auto blocks = std::span(trial.blocks).subspan(first, count);
    std::unordered_set<std::uint32_t> folded_reads;
    if (!shares_floating) {
        if (options.optimize_for != OptimizationGoal::Speed) return false;
        for (unsigned round = 0; round < std::max(1U, options.ccp_rounds); ++round) {
            bool changed = objects && fold_constant_object_reads(
                trial, module, *objects, subtarget.target(), {}, &folded_reads);
            changed |= fold_constants(trial, module, options.floating_environment, subtarget.nan_encoding());
            if (!changed) break;
        }
        simplify_integer_operations(trial, module, subtarget, options, false);
    }
    if (options.tree_dce)
        eliminate_dead_values(trial, module, options.floating_environment);
    if (shares_floating) {
        std::size_t kept = 0;
        for (const auto& block : blocks) kept += copied_operations(trial, block);
        if (kept > options.peel_limit) return false;
    } else if (!profitable_exit_copies(function, trial, module, managed, subtarget, options,
                                       loop, blocks, origins, nested, folded_reads, growth_entry_threshold)) {
        return false;
    }
    if (serves_exit) normalize(candidate);
    function = std::move(candidate);
    return true;
}

} // namespace

unsigned packed_peel_lanes(const ManagedFunction& function, const hir::Module& module,
                           const CanonicalLoop& loop, const VectorWidthEntry& width) {
    unsigned lanes = 0;
    for (const auto member : loop.blocks) {
        for (const auto id : function.blocks[member].values) {
            const auto& value = function.values[id.value];
            if (!slp_operation(value, module)) continue;
            const auto bits = type_bits(module, value.type);
            if (bits && bits <= width.floating_lane_bits && bits <= width.lane_bits)
                lanes = std::max(lanes, width.bits / bits);
        }
    }
    return lanes;
}

bool packed_peel_shape(const ManagedFunction& function, const CompletePeel& peel) {
    return !peel.bounded && peel.early.empty() && peel.backedges >= 2 &&
           peel.exiting == peel.header && peel.blocks.front() == peel.header &&
           std::ranges::all_of(peel.blocks, [&](BlockId id) {
               return id == peel.header ||
                      function.blocks[id.value].terminator.kind == TerminatorKind::Branch;
           });
}

namespace {

// Credit an encoded pair only when the same scalar access in both copies
// has a common invariant base and adjacent displacements.
std::array<unsigned, 2> complete_peel_pairs(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const CanonicalLoop& loop, const CompletePeel& peel,
    const std::vector<std::optional<BlockId>>& definitions) {
    const auto& target = subtarget.target();
    const AccessAnalysis analysis(function, module, target);
    std::vector<ValueId> phis;
    std::unordered_map<std::uint32_t, UInt128> state;
    complete_iteration_state(function, module, definitions, loop, peel.latch, phis, state);
    const auto invariant = [&](ValueId id) {
        return !definitions[id.value] || !loop.blocks.contains(definitions[id.value]->value);
    };
    std::unordered_map<std::uint32_t, MemoryAddress> previous;
    std::array<unsigned, 2> savings{};
    for (unsigned copy = 0; copy < peel.backedges; ++copy) {
        IterationEvaluator evaluate(function, module, state);
        const AccessAnalysis::IndexValue index = [&](ValueId id) {
            return decided_index(function, module, target, evaluate, id);
        };
        for (const auto block : peel.blocks) {
            for (const auto id : function.blocks[block.value].values) {
                const auto& value = function.values[id.value];
                const bool store = value.kind == ValueKind::PointerStore;
                if (!store && !ordinary_load_kind(value.kind)) continue;
                const auto type = store ? function.values[value.operands.back().value].type : value.type;
                if (!integer_type(module, type)) continue;
                const auto access = analysis.access(value, index);
                if (!access || access->size != type_bits(module, type) / 8U) continue;
                auto address = access->address;
                if ((address.base == MemoryAddress::Base::Value && !invariant(ValueId{address.id})) ||
                    (address.index && !invariant(*address.index)) ||
                    !target.cost_model.base_displacement(access->size, address.offset)) continue;
                if (copy % 2 == 0) {
                    previous.emplace(id.value, address);
                    continue;
                }
                const auto first = previous.find(id.value);
                if (first == previous.end()) continue;
                const auto [low, high] = std::minmax(address.offset, first->second.offset);
                if (static_cast<std::uint64_t>(high) - static_cast<std::uint64_t>(low) != access->size)
                    continue;
                address.offset = first->second.offset;
                if (address != first->second) continue;
                const auto alignment = value.memory_alignment ? value.memory_alignment
                    : access_alignment(module, type, target);
                MemoryAccessCostQuery query{static_cast<unsigned>(access->size), alignment, store};
                const auto single = subtarget.memory_access_instructions(options, query);
                query.count = 2;
                const auto pair = subtarget.memory_access_instructions(options, query);
                if (pair && pair < 2 * single) savings[store] += 2 * single - pair;
            }
        }
        if (copy % 2 != 0) previous.clear();
        advance_iteration(function, peel.latch, phis, evaluate, state);
    }
    return savings;
}

// An exact inner loop can repay expansion over its parent's visits by
// pairing accesses or removing group tests from a scalar reduction.
bool try_nested_complete_peel(
    ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
    const CompilerOptions& options, const ConstantObjects* objects,
    const DominatorTree& dom, const LoopForest& forest, const CanonicalLoop& loop,
    const std::vector<std::optional<BlockId>>& definitions, DominatingEdgeIndex& edges) {
    const auto& costs = subtarget.target().cost_model;
    const bool pairs = costs.cheaper_zero_branch && costs.conditional_branch;
    const bool reduction = options.combine_addresses && options.ivopts &&
        options.risc_cisc_balance < 50 && !costs.indexed_address;
    if ((!pairs && !reduction) || !costs.base_displacement ||
        !options.expensive_optimizations || options.optimize_for != OptimizationGoal::Speed ||
        !options.tree_ccp || !options.tree_dce || !options.unroll_loops ||
        !options.peephole2 || !options.schedule_insns || !options.register_allocation ||
        options.unroll_factor < 2 || !options.peel_limit) return false;
    const auto inner = forest.innermost_loop(loop.header);
    if (!inner || !forest.loops()[*inner].children.empty()) return false;
    const auto parent_index = forest.loops()[*inner].parent;
    if (!parent_index) return false;
    const auto& parent = forest.loops()[*parent_index];
    if (parent.latches.size() != 1 || !dom.dominates(loop.header, parent.latches.front())) return false;
    const auto owner = std::ranges::find(forest.canonical_loops(), parent.header, &CanonicalLoop::header);
    if (owner == forest.canonical_loops().end()) return false;
    const auto& term = function.blocks[parent.header.value].terminator;
    if (term.kind != TerminatorKind::ConditionalBranch ||
        !parent.blocks.contains(term.successors[0].value) ||
        parent.blocks.contains(term.successors[1].value)) return false;
    for (const auto id : parent.blocks) {
        if (id != parent.header.value && std::ranges::any_of(
                function.blocks[id].terminator.successors,
                [&](BlockId next) { return !parent.blocks.contains(next.value); })) return false;
    }
    // Keep explicit limits hard. Cap the default trial before copying.
    const auto limit = options.peel_limit * (preset_peel_limit(options, "f.peel-limit") ? 2U : 1U);
    // An integer recurrence over a read stream can also repay copies
    // in a runtime parent. Bound the search by the ordinary operation
    // budget, since each pass must keep at least its recurrence.
    const auto pattern = pairs ? std::nullopt : find_unrollable_loop(function, module, loop, definitions);
    if (!pairs && !pattern) return false;
    const bool integer_stream = pattern && preset_peel_limit(options, "f.peel-times") &&
        pattern->phis.size() == 2 && std::ranges::all_of(pattern->phis, [&](ValueId id) {
            return integer_type(module, function.values[id.value].type);
        }) && std::ranges::any_of(pattern->body_values, [&](ValueId id) {
            return ordinary_load_kind(function.values[id.value].kind);
        }) && std::ranges::none_of(pattern->body_values, [&](ValueId id) {
            const auto& value = function.values[id.value];
            return is_effectful_value(value) && !ordinary_load_kind(value.kind);
        });
    const auto times = integer_stream ? options.peel_limit :
        options.peel_times * (preset_peel_limit(options, "f.peel-times") ? 2U : 1U);
    if (!times || (limit == options.peel_limit && times == options.peel_times)) return false;
    const auto candidate = plan_complete_peel(
        function, module, subtarget, options, objects,
        true, options.tree_fre, dom, definitions, loop, integer_stream ? options.peel_limit : limit,
        times, false, edges, integer_stream, true);
    if (!candidate || candidate->backedges <= options.unroll_factor) return false;

    const auto latch = parent.latches.front();
    auto entry = iteration_state(function, module, definitions, *owner, latch, *term.value);
    if (!entry && !integer_stream) return false;
    unsigned visits = static_loop_iterations;
    if (entry) {
        auto& [phis, state] = *entry;
        for (visits = 0; visits < times; ++visits) {
            IterationEvaluator evaluate(function, module, state);
            const auto test = evaluate(*term.value);
            if (!test) {
                if (integer_stream) visits = static_loop_iterations;
                break;
            }
            if (*test == UInt128{}) break;
            advance_iteration(function, latch, phis, evaluate, state);
        }
    }
    const auto trips = candidate->backedges;
    const auto groups = (trips + options.unroll_factor - 1U) / options.unroll_factor;
    const auto tests = std::uint64_t{groups - 1U} * visits;
    if (!tests) return false;
    const auto kept = kept_operations(
        function, module, subtarget, options, objects, true, options.tree_fre, integer_stream,
        loop, *candidate, dom, definitions).kept;
    if (pairs) {
        const auto [loads, stores] = complete_peel_pairs(function, module, subtarget, options,
                                                         loop, *candidate, definitions);
        if (!loads || !stores || kept > options.peel_limit + 2 * tests + loads + stores) return false;
    } else {
        if (trips <= options.peel_times || kept > options.peel_limit) return false;
        const auto sum = [&](ValueId id) {
            const auto& phi = function.values[id.value];
            if (!floating_type(module, phi.type)) return false;
            const auto next = *phi_value_from(phi, pattern->backedge);
            const auto& update = function.values[next.value];
            return update.kind == ValueKind::Binary &&
                (update.binary == BinaryOperation::Add || update.binary == BinaryOperation::Subtract) &&
                std::ranges::find(update.operands, id) != update.operands.end();
        };
        if (!integer_stream && !std::ranges::any_of(pattern->phis, sum)) return false;
        const auto price = price_unroll(function, module, subtarget, options, *pattern, {}, dom, true);
        // A direct integer stream already has one group's worth of
        // operations in the grouped loop. Charge only the added groups
        // against saved control. Keep the full price for floating sums.
        const auto growth = integer_stream ? kept - kept / groups : kept;
        if (!price.exact || price.indirect || price.trips != trips ||
            kept >= std::uint64_t{price.body} * trips ||
            growth > tests * price.control * price.fetch) return false;
    }
    auto expanded = function;
    const auto [first, count] = peel_completely(expanded, module, *candidate, nullptr, nullptr, true);
    if (options.unroll_register_pressure) {
        auto trial = expanded;
        if (options.tree_copy_prop) propagate_trivial_copies(trial, module);
        (void)fold_constants(trial, module, options.floating_environment, subtarget.nan_encoding());
        eliminate_dead_values(trial, module, options.floating_environment);
        std::vector<BlockId> blocks;
        for (const auto& block : std::span(trial.blocks).subspan(first, count))
            blocks.push_back(block.id);
        if (!loop_pressure_fits(trial, module, subtarget, options, blocks, 0, false)) {
            if (pairs) return false;
            // The pair palette reserves adjacent GPRs. Use the word
            // palette only if no integer pair crosses or occurs in a copy.
            const RegisterBudget budget(trial, module, subtarget, options);
            const auto live = block_liveness(trial);
            std::unordered_set<std::uint32_t> region;
            for (const auto id : blocks) region.insert(id.value);
            if (loop_uses_integer_pairs(trial, budget, live, region) ||
                !loop_pressure_fits(trial, module, subtarget, options, blocks, 0, false,
                                    subtarget.integer_register_bits())) return false;
        }
    }
    function = std::move(expanded);
    return true;
}

} // namespace

// Completely peels loops in the loop forest's innermost-first order.
bool peel_loops_completely(ManagedFunction& function, const ManagedModule& managed, const hir::Module& hir_module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           const ConstantObjects* objects, const BytePointers& byte_pointers,
                           const VectorWidthEntry* width,
                           ScalarPeelPhase phase, std::uint64_t growth_entry_threshold) {
    bool changed = false;
    const auto fetch = loop_instruction_budget(subtarget, options).fetch;
    const bool cold = hir_module.function(function.source).temperature == hir::FunctionTemperature::Cold;
    while (true) {
        const DominatorTree dominators(function);
        const LoopForest forest(function, dominators);
        auto definitions = value_definition_blocks(function);
        // Copies beyond a cache line cost a loop that the profile rarely
        // enters more to fetch than they save. A block whose source lines
        // the profile does not know has no count of its own.
        std::optional<std::vector<sample::BlockCount>> counts;
        const auto rarely_entered = [&](const CanonicalLoop& loop) {
            if (!counts) {
                counts = sample_block_counts(managed, function, hir_module, true);
            }
            return counts->empty() || std::max((*counts)[loop.preheader.value].executions,
                                               (*counts)[loop.header.value].executions) < growth_entry_threshold;
        };
        const auto& loops = forest.canonical_loops();
        DominatingEdgeIndex edges;
        std::optional<PeelLayout> batch;
        std::optional<UseLists> uses;
        std::optional<BlockId> previous_header, previous_exit;
        std::vector<CompletePeel> singles;
        bool edited = false;
        for (const auto& loop : loops) {
            if (!singles.empty() && loop.blocks.size() != 1) break;
            if (batch && (!dominators.dominates(*previous_header, loop.preheader) ||
                          !dominators.dominates(*previous_exit, loop.preheader))) break;
            const auto inner = forest.innermost_loop(loop.header);
            auto peel = plan_complete_peel(
                function, hir_module, subtarget, options,
                objects, options.tree_ccp, options.tree_fre, dominators, definitions, loop,
                options.peel_limit, options.peel_times,
                options.loop_bounds_from_extents, edges, options.optimize_for == OptimizationGoal::Speed,
                false, inner && forest.loops()[*inner].parent);
            if (!peel) {
                if (batch) break;
                if (!singles.empty()) continue;
                if (phase != ScalarPeelPhase::AfterPacking &&
                    try_nested_complete_peel(function, hir_module, subtarget, options,
                                             objects, dominators, forest, loop, definitions, edges)) {
                    edited = true;
                    break;
                }
                continue;
            }
            // Give a newly affordable scalar peel the same chance to pack
            // as before. If the packed trial leaves it rolled, finish it in
            // the second scalar pass.
            const bool deferred = width && peel->discounted && packed_peel_shape(function, *peel) &&
                peel->backedges <= packed_peel_lanes(function, hir_module, loop, *width);
            if ((phase == ScalarPeelPhase::BeforePacking && deferred) ||
                (phase == ScalarPeelPhase::AfterPacking && !deferred)) {
                if (batch) break;
                continue;
            }
            if ((cold || (managed.sample_profile && growth_entry_threshold)) && peel->early.empty() &&
                peel->growth > fetch && (cold || batch || rarely_entered(loop))) {
                if (batch) break;
                continue;
            }
            // Plan disjoint one-block loops before changing any of them.
            // Their exact trip counts need no facts from a changed CFG.
            if (!batch && loop.blocks.size() == 1 && !peel->bounded && peel->early.empty()) {
                singles.push_back(std::move(*peel));
                continue;
            }
            if (!singles.empty()) break;
            // A top-tested, single-exit chain leaves no cycle in its copies.
            // On paths to later loops, its exit's dominator is now the first
            // copy of the old header (or its last straight-line copy). None
            // of the intervening edges supplies a conditional range fact.
            // The original idom chain gives exactly those facts: the exit
            // has its new predecessors and the detached header only its
            // unconditional latch. No copied phi has a backedge.
            const bool linear = peel->early.empty() && !peel->dedicate_exit &&
                peel->exiting == loop.header && peel->latch != loop.header && inner && !forest.loops()[*inner].parent &&
                function.blocks[peel->exit.value].predecessors.size() == 1 &&
                std::all_of(peel->blocks.begin(), peel->blocks.end(), [&](BlockId id) {
                    return id == loop.header ||
                        (function.blocks[id.value].terminator.kind == TerminatorKind::Branch &&
                         function.blocks[id.value].predecessors.size() == 1);
                });
            if (!batch && linear && &loop == &loops.front() && loops.size() > 1 &&
                std::all_of(function.blocks.begin(), function.blocks.end(),
                            [&](const auto& block) { return dominators.reachable(block.id); })) {
                batch.emplace(function.blocks.size());
                uses.emplace(function);
            }
            if (batch) {
                if (!linear) break;
                peel_completely(function, hir_module, *peel, &*batch, &*uses);
                definitions.resize(function.values.size());
                const auto define = [&](BlockId block) {
                    for (const auto id : function.blocks[block.value].values)
                        definitions[id.value] = block;
                };
                define(peel->exit);
                for (const auto block : batch->copies[loop.header.value]) define(block);
                previous_header = loop.header;
                previous_exit = peel->exit;
                edited = true;
                continue;
            }
            if (!peel->early.empty()) {
                if (!try_early_peel(function, hir_module, subtarget, options, loop,
                                    dominators, *peel, managed, objects, byte_pointers,
                                    inner && forest.loops()[*inner].parent, growth_entry_threshold)) continue;
            } else if (peel->dedicate_exit) {
                split_edge(function, peel->exiting, peel->exit);
            } else {
                peel_completely(function, hir_module, *peel);
            }
            edited = true;
            break;
        }
        if (!singles.empty()) {
            // Rewrite definitions before copying any loop that reads them,
            // so the original use lists suffice. A header phi can only read
            // its own backedge or an input from its dedicated preheader.
            batch.emplace(function.blocks.size());
            uses.emplace(function);
            std::vector<const CompletePeel*> plans(function.blocks.size());
            for (const auto& peel : singles) plans[peel.header.value] = &peel;
            auto work = dominators.roots();
            while (!work.empty()) {
                const auto block = work.back();
                work.pop_back();
                if (const auto* peel = plans[block.value])
                    peel_completely(function, hir_module, *peel, &*batch, &*uses);
                const auto& children = dominators.children(block);
                work.insert(work.end(), children.begin(), children.end());
            }
            edited = true;
        }
        if (!edited) return changed;
        if (batch) {
            reorder_blocks(function, batch->order());
            eliminate_unreachable_blocks(function);
        }
        changed = true;
    }
}

} // namespace cross::mir
