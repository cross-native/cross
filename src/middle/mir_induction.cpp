// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_induction.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_invariant.hpp"
#include "middle/mir_loop_bases.hpp"
#include "middle/mir_loop_builder.hpp"
#include "middle/mir_mul_div.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

// One scaled counter. Unrolling can expose several consecutive uses of
// (origin +/- i) * factor + bias in the same block. Each is the
// next value of the same recurrence, not a separate loop-carried value.
struct CounterProduct {
    ValueId counter;
    ValueId factor;
    std::uint64_t stride{};
    std::optional<ValueId> origin;
    std::optional<ValueId> bias;
    std::optional<ValueId> scale;
    bool scale_bias{};
    bool reverse{};
    bool shift{};
    CastOperation view{CastOperation::Reinterpret};
    BlockId block;
    std::vector<ValueId> lanes;
};

struct IndexInduction {
    ValueId initial;
    ValueId update;
    BlockId latch;
    std::int64_t step;
};

// Unrolling can share i + lane between the product and another index
// base + (i + lane). Once the product is carried, share base + i instead.
// Only reassociate unsigned sums, and only reuse an earlier definition.
void share_counter_base(ManagedFunction& function, const CounterProduct& product,
                        hir::TypeId type) {
    std::optional<std::pair<ValueId, ValueId>> anchor;
    const auto other = [](const ManagedValue& add, ValueId id) -> std::optional<ValueId> {
        if (add.operands[0] == id) return add.operands[1];
        if (add.operands[1] == id) return add.operands[0];
        return {};
    };
    const auto sum = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Binary && value.binary == BinaryOperation::Add && value.type == type;
    };
    for (const auto id : function.blocks[product.block.value].values) {
        auto& add = function.values[id.value];
        if (!sum(add)) continue;
        if (!anchor) {
            if (const auto base = other(add, product.counter)) anchor = {*base, id};
            continue;
        }
        const auto term = other(add, anchor->first);
        if (!term) continue;
        const auto& input = function.values[term->value];
        if (!sum(input)) continue;
        if (const auto lane = other(input, product.counter);
            lane && function.values[lane->value].kind == ValueKind::ConstantInteger)
            add.operands = {anchor->second, *lane};
    }
}

// Compute both the starting value and the increment in the unsigned
// representation. Even in a signed loop the increment or the value one
// past the last use need not be representable in the source type.
ValueId carry_counter_product(ManagedFunction& function, const hir::Module& module,
                           const CanonicalLoop& loop, const IndexInduction& index,
                           const CounterProduct& product, hir::TypeId type,
                           std::optional<ValueId> previous, std::optional<ValueId> end,
                           const BytePointers& byte_pointers,
                           const std::vector<std::optional<BlockId>>& definitions) {
    using B = BinaryOperation;
    // The start and the step belong to the line of the counter. A debugger
    // that stops on the product's would find the next pass's counter there.
    const auto belongs = [&](ManagedValue& value, ValueId owner) {
        value.location = function.values[owner.value].location;
        value.inline_site = function.values[owner.value].inline_site;
    };
    const auto bits = type_bits(module, type);
    auto& before = function.blocks[loop.preheader.value].values;
    auto& header = function.blocks[loop.header.value].values;
    auto& body = function.blocks[product.block.value].values;
    const auto append = [&](ManagedValue value) {
        belongs(value, product.lanes.front());
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        const auto id = value.id;
        function.values.push_back(std::move(value));
        return id;
    };
    const auto setup = [&](ManagedValue value) {
        const auto id = append(std::move(value));
        belongs(function.values[id.value], product.counter);
        before.push_back(id);
        return id;
    };
    const auto constant = [&](std::uint64_t n) {
        ManagedValue value;
        value.type = type;
        make_integer_constant(value, mask_to(UInt128{n}, bits));
        return setup(std::move(value));
    };
    const auto convert = [&](ValueId id, CastOperation view = CastOperation::Reinterpret) {
        const auto& value = function.values[id.value];
        // A constant may have been defined inside the loop.
        if (value.type == type && value.kind != ValueKind::ConstantInteger) return id;
        return setup(make_cast(function, module, type, view, id));
    };
    const auto binary = [&](B op, ValueId left, ValueId right) {
        ManagedValue value;
        value.type = type;
        value.kind = ValueKind::Binary;
        value.binary = op;
        value.operands = {left, right};
        return value;
    };
    const auto combine = [&](B op, ValueId left, ValueId right) {
        const auto& a = function.values[left.value];
        if (op == B::Add && constant_integer(a, UInt128{})) return right;
        if (op == B::Multiply && constant_integer(a, UInt128{1})) return right;
        if ((op == B::Multiply || op == B::ShiftLeft) && constant_integer(a, UInt128{})) return left;
        return setup(binary(op, left, right));
    };
    const auto factor = product.stride ? constant(product.stride) : convert(product.factor);
    const auto scale = product.scale ? std::optional{convert(*product.scale)} : std::nullopt;
    const auto apply = [&](ValueId value) {
        const auto scaled = combine(product.shift ? B::ShiftLeft : B::Multiply, value, factor);
        return scale ? combine(B::Multiply, scaled, *scale) : scaled;
    };
    auto start = previous ? *previous : convert(index.initial, product.view);
    if (product.origin || product.reverse) {
        const auto origin = product.origin ? convert(*product.origin) : constant(0);
        start = combine(product.reverse ? B::Subtract : B::Add, origin, start);
    }
    if (!previous) {
        start = apply(start);
        if (product.bias) {
            auto bias = convert(*product.bias);
            if (product.scale_bias) bias = combine(B::Multiply, bias, *scale);
            start = combine(B::Add, start, bias);
        }
    }
    const auto step = product.stride ? index.step : index.step / static_cast<std::int64_t>(product.lanes.size());
    const auto delta = apply(constant(static_cast<std::uint64_t>(std::abs(step))));
    const auto advance = (step < 0) != product.reverse ? B::Subtract : B::Add;
    ManagedValue phi;
    phi.type = type;
    phi.kind = ValueKind::Phi;
    const auto offset = append(std::move(phi));
    header.insert(header.begin(), offset);
    auto current = offset;
    for (const auto id : product.lanes) {
        if (product.stride) {
            const auto base = function.values[id.value].operands.front();
            const auto& ptr = module.type(function.values[base.value].type);
            const auto byte = byte_pointers.at(ptr.address_space);
            const auto bytes = append(make_cast(function, module, byte, CastOperation::Reinterpret, base));
            ManagedValue shifted;
            shifted.kind = ValueKind::IndexedAddress;
            shifted.type = byte;
            shifted.operands = {bytes, offset};
            const auto position = append(std::move(shifted));
            auto& values = function.blocks[definitions[id.value]->value].values;
            values.insert(std::ranges::find(values, id), {bytes, position});
            current = position;
        } else if (id != product.lanes.front()) {
            current = append(binary(advance, current, delta));
            body.insert(std::ranges::find(body, id), current);
        }
        auto& value = function.values[id.value];
        value.kind = ValueKind::Cast;
        value.cast = CastOperation::Reinterpret;
        value.operands = {current};
    }
    if (end) {
        auto limit = apply(convert(*end, product.view));
        if (product.bias) limit = combine(B::Add, limit, convert(*product.bias));
        const auto condition = *function.blocks[loop.header.value].terminator.value;
        auto& test = function.values[condition.value];
        test.binary = B::NotEqual;
        test.operands = {offset, limit};
    }
    const auto next = append(binary(advance, product.stride ? offset : current, delta));
    belongs(function.values[next.value], index.update);
    function.blocks[index.latch.value].values.push_back(next);
    function.values[offset.value].incoming = {{loop.preheader, start}, {index.latch, next}};
    return offset;
}

// (a * x) * b with a varying x (possibly a load). Only the fixed
// factors move. Keep a signed product in its original order unless the
// induction builder can perform the entire recurrence modulo its width.
bool group_factors(ManagedFunction& function, const hir::Module& module, const CanonicalLoop& loop,
                   const DominatorTree& dom, std::vector<std::optional<BlockId>>& definitions,
                   ValueId id, std::optional<UseLists>& uses) {
    const auto& product = function.values[id.value];
    const auto type = product.type;
    const auto bits = type_bits(module, type);
    if ((bits != 32 && bits != 64) || !unsigned_integer_type(module, type) ||
        product.rare->patch_sink || is_effectful_value(product))
        return false;
    const auto fixed = [&](ValueId v) {
        return definitions[v.value] && dom.dominates(*definitions[v.value], loop.preheader);
    };
    for (unsigned side : {0U, 1U}) {
        const auto nested = product.operands[side];
        if (definitions[nested.value] != definitions[id.value]) continue;
        const auto& inner = function.values[nested.value];
        if (inner.kind != ValueKind::Binary || inner.binary != BinaryOperation::Multiply ||
            inner.type != type || is_effectful_value(inner) || inner.rare->patch_sink) continue;
        const auto outer = product.operands[1 - side];
        const auto& view = function.values[outer.value];
        auto b = outer;
        if (view.kind == ValueKind::Cast && view.cast == CastOperation::Reinterpret && !view.rare->patch_sink)
            b = view.operands.front();
        if (!fixed(b) || function.values[b.value].kind == ValueKind::ConstantInteger) continue;
        const auto left = fixed(inner.operands[0]) ? 0U : 1U;
        const auto a = inner.operands[left];
        const auto variable = inner.operands[1 - left];
        const auto kind = function.values[variable.value].kind;
        if (!fixed(a) || fixed(variable) || function.values[a.value].kind == ValueKind::ConstantInteger ||
            (kind != ValueKind::PointerLoad && kind != ValueKind::IndexedLoad)) continue;
        if (!uses) uses.emplace(function);
        if (a.value >= uses->value_count() || uses->uses(nested).size() != 1 || uses->uses(a).size() != 1)
            continue;
        detail::LoopBuilder build{function, module, product.location};
        build.location.moved = true;
        const auto site = product.inline_site;
        if (b != outer) b = build.cast(loop.preheader, type, CastOperation::Reinterpret, b);
        const auto scale = build.binary(loop.preheader, type, BinaryOperation::Multiply, a, b);
        for (auto i = definitions.size(); i < function.values.size(); ++i) function.values[i].inline_site = site;
        definitions.resize(function.values.size(), loop.preheader);
        function.values[id.value].operands = {variable, scale};
        return true;
    }
    return false;
}

// Start at the multiply, then absorb a private scale and bias.
// A second user still needs the original product, so stop at that point.
std::optional<CounterProduct> match_counter_product(
    const ManagedFunction& function, const hir::Module& module, const CanonicalLoop& loop,
    const DominatorTree& dom, const std::vector<std::optional<BlockId>>& definitions,
    BlockId block, ValueId id, std::optional<UseLists>& uses, const BytePointers& byte_pointers,
    const TargetInfo& target, const CompilerOptions& options, bool indexed_calls) {
    using B = BinaryOperation;
    const auto& product = function.values[id.value];
    if (product.kind == ValueKind::IndexedAddress) {
        // A call can change rows in p->rows[i]. Keep the load exactly
        // where it was and carry only the byte offset. Fixed bases are
        // considered separately for pointer recurrences below.
        if (!options.combine_addresses || product.operands.size() != 2) return {};
        const auto base = product.operands.front();
        const auto& ptr = module.type(function.values[base.value].type);
        if (!ptr.pointee || !byte_pointers.contains(ptr.address_space)) return {};
        const auto stride = storage_size(module, *ptr.pointee, target);
        if (!stride || stride > 32767) return {};
        const auto indexed = target.cost_model.indexed_displacement;
        if (indexed && indexed(stride, 0)) return {};
        CounterProduct plan;
        plan.block = block;
        plan.stride = stride;
        plan.counter = product.operands.back();
        const auto& view = function.values[plan.counter.value];
        if (view.kind == ValueKind::Cast &&
            (view.cast == CastOperation::SignExtend || view.cast == CastOperation::ZeroExtend ||
             view.cast == CastOperation::Reinterpret)) {
            plan.view = view.cast;
            plan.counter = view.operands.front();
        }
        const auto& counter = function.values[plan.counter.value];
        if (counter.kind != ValueKind::Phi || definitions[plan.counter.value] != loop.header ||
            type_bits(module, view.type) != module.address_bits) return {};
        if (!indexed_calls || plan.view != CastOperation::SignExtend) {
            if (std::has_single_bit(stride) || function.values[base.value].kind != ValueKind::PointerLoad ||
                !definitions[base.value] || !loop.blocks.contains(definitions[base.value]->value)) return {};
        }
        plan.lanes.push_back(id);
        return plan;
    }
    const auto type = product.type;
    const auto bits = type_bits(module, type);
    if ((bits != 32 && bits != 64) || !integer_type(module, type) || is_effectful_value(product))
        return std::nullopt;
    const auto fixed = [&](ValueId x) {
        return function.values[x.value].kind == ValueKind::ConstantInteger ||
               (definitions[x.value] && dom.dominates(*definitions[x.value], loop.preheader));
    };
    auto variable = product.operands[0];
    CounterProduct plan;
    plan.block = block;
    plan.factor = product.operands[1];
    plan.shift = product.binary == B::ShiftLeft;
    if (!plan.shift && fixed(variable)) std::swap(variable, plan.factor);
    if (!fixed(plan.factor) || fixed(variable)) return std::nullopt;
    if (plan.shift) {
        const auto amount = folded_integer_constant(function, module, plan.factor);
        if (!amount || amount->high || !amount->low || amount->low >= bits) return std::nullopt;
    }
    const auto& input = function.values[variable.value];
    if (input.kind == ValueKind::Unary && input.unary == UnaryOperation::Negate) {
        plan.reverse = true;
        variable = input.operands[0];
    } else if (input.kind == ValueKind::Binary &&
               (input.binary == B::Add || input.binary == B::Subtract)) {
        plan.reverse = input.binary == B::Subtract;
        auto origin = input.operands[0];
        variable = input.operands[1];
        if (!plan.reverse && !fixed(origin)) std::swap(origin, variable);
        if (!fixed(origin)) return std::nullopt;
        plan.origin = origin;
    }
    const auto& view = function.values[variable.value];
    if (view.kind == ValueKind::Cast &&
        (view.cast == CastOperation::Reinterpret || view.cast == CastOperation::SignExtend ||
         view.cast == CastOperation::ZeroExtend)) {
        plan.view = view.cast;
        variable = view.operands[0];
    }
    if (definitions[variable.value] != loop.header || function.values[variable.value].kind != ValueKind::Phi)
        return std::nullopt;
    plan.counter = variable;
    if (!uses) uses.emplace(function);
    const auto absorb = [&](B op) -> std::optional<ValueId> {
        const auto reads = uses->uses(id);
        if (reads.size() != 1 || !reads.front().user || reads.front().block != block) return {};
        const auto user = *reads.front().user;
        const auto& value = function.values[user.value];
        if (value.kind != ValueKind::Binary || value.binary != op || value.type != type ||
            value.rare->patch_sink || is_effectful_value(value)) return {};
        const auto other = value.operands[value.operands[0] == id ? 1 : 0];
        if (!fixed(other) || (op == B::Multiply && function.values[other.value].kind == ValueKind::ConstantInteger))
            return {};
        id = user;
        return other;
    };
    const bool chain = options.tree_reassoc && !plan.shift &&
        function.values[plan.factor.value].kind != ValueKind::ConstantInteger;
    if (chain) plan.scale = absorb(B::Multiply);
    plan.bias = absorb(B::Add);
    if (chain && plan.bias && !plan.scale) {
        plan.scale = absorb(B::Multiply);
        plan.scale_bias = plan.scale.has_value();
    }
    plan.lanes.push_back(id);
    return plan;
}

} // namespace

bool reduce_affine_address_inductions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const LoopForest& forest, const BytePointers& byte_pointers) {
    const auto& target = subtarget.target();
    struct Access {
        ValueId load;
        BlockId block;
        std::int64_t element_offset{};
        // The address the access computes: its indexed address, or for a
        // member of a record element, the element's address.
        ValueId address;
        bool member{};
    };
    struct Group {
        ValueId base;
        hir::TypeId pointer_type;
        hir::TypeId index_type;
        std::uint64_t element_size{};
        // Elements per unit of the index.
        std::int64_t scale{};
        std::vector<Access> accesses;
        std::int64_t anchor{};
        // A header access also executes on the loop's first and last tests.
        bool header_access{};
        std::optional<ValueId> start_address;
        // The base where the preheader reads it; see formed_before.
        ValueId preheader_base;
        bool reflected{};
        std::optional<ValueId> origin;
        bool subtract_origin{};
        // The pointer's value on entry.
        ValueId start{};
        // Some passes leave the pointer unread. It pays for its step only in
        // the register of the index or of a static object's address.
        bool needs_place{};
    };
    // An index `phi * scale + offset`, optionally relative to the bound or
    // to an addend fixed before the loop. Such an origin has the width of
    // an address, so that the sum wraps as the address does. For a
    // stream indexed by i - initial, the origin is subtracted.
    struct Affine {
        std::int64_t scale{};
        std::int64_t offset{};
        std::int64_t bound_scale{};
        std::optional<ValueId> origin{};
        bool subtract_origin{};
    };

    bool changed = false;
    bool widened_indices = false;
    auto loops = loops_with_entry_edges(function, forest);
    std::stable_sort(loops.begin(), loops.end(), [](const auto& left, const auto& right) {
        return left.blocks.size() < right.blocks.size();
    });
    auto definition_blocks = value_definition_blocks(function);
    DominatorTree dominators(function);
    const auto append = [&](ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(
            function.values.size())};
        const auto id = value.id;
        function.values.push_back(std::move(value));
        return id;
    };
    // Whether `id` is read by anything but `ignored`, or by a value that
    // nothing reads.
    const auto read_elsewhere = [&](ValueId id,
                                    std::initializer_list<ValueId> ignored) {
        const UseLists uses(function);
        std::vector<ValueId> pending{id};
        std::unordered_set<std::uint32_t> seen{id.value};
        while (!pending.empty()) {
            const auto current = pending.back();
            pending.pop_back();
            for (const auto& use : uses.uses(current)) {
                if (!use.user) return true;
                if (std::find(ignored.begin(), ignored.end(), *use.user) !=
                        ignored.end()) {
                    continue;
                }
                const auto& user = function.values[use.user->value];
                if (is_effectful_value(user) || user.kind == ValueKind::Phi) {
                    return true;
                }
                if (seen.insert(use.user->value).second) {
                    pending.push_back(*use.user);
                }
            }
        }
        return false;
    };

    // Whether `address` is a constant offset into a record that a return
    // reads from its slot. The caller's result memory holds that record
    // only while slot addresses alone address it, so a pointer recurrence
    // over it would keep the record in the frame and copy it at the return.
    std::unordered_set<std::uint32_t> returned_slots;
    for (const auto& block : function.blocks) {
        if (block.terminator.kind != TerminatorKind::Return ||
            !block.terminator.value) {
            continue;
        }
        auto returned = *block.terminator.value;
        while (function.values[returned.value].kind == ValueKind::Cast &&
               function.values[returned.value].cast ==
                   CastOperation::Reinterpret &&
               function.values[returned.value].operands.size() == 1) {
            returned = function.values[returned.value].operands[0];
        }
        const auto& value = function.values[returned.value];
        if ((value.kind == ValueKind::SlotAddress ||
             value.kind == ValueKind::Load) &&
            value.slot) {
            returned_slots.insert(value.slot->value);
        }
    }
    const auto addresses_result_slot = [&](ValueId address) {
        while (true) {
            const auto& value = function.values[address.value];
            if (value.kind == ValueKind::SlotAddress) {
                return value.slot &&
                       (returned_slots.contains(value.slot->value) ||
                        (value.slot->value < function.slots.size() &&
                         function.slots[value.slot->value].result));
            }
            const bool view = value.kind == ValueKind::Cast &&
                              value.cast == CastOperation::Reinterpret &&
                              value.operands.size() == 1;
            const bool offset = value.kind == ValueKind::IndexedAddress &&
                                value.operands.size() == 2 &&
                                folded_integer_constant(function, hir_module,
                                                        value.operands[1]);
            if (!view && !offset) return false;
            address = value.operands[0];
        }
    };
    const auto invariant = [&](const CanonicalLoop& loop, ValueId id) {
        return id.value < definition_blocks.size() &&
               (function.values[id.value].kind == ValueKind::ConstantInteger ||
                (definition_blocks[id.value] &&
                 !loop.blocks.contains(definition_blocks[id.value]->value)));
    };
    // Whether a base is defined before the loop, or formed in it only from
    // values fixed before it: object and slot addresses, reinterpretations,
    // and constant offsets, which loop-invariant motion may leave in the
    // loop for its register pressure. The preheader forms such a base again
    // for the recurrence, which then holds the only address the loop needs.
    const auto formed_before = [&](const CanonicalLoop& loop, ValueId id) {
        while (id.value < definition_blocks.size() && definition_blocks[id.value]) {
            if (!loop.blocks.contains(definition_blocks[id.value]->value)) return true;
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::GlobalAddress ||
                value.kind == ValueKind::SlotAddress) {
                return true;
            }
            const bool view = value.kind == ValueKind::Cast &&
                              value.cast == CastOperation::Reinterpret &&
                              value.operands.size() == 1;
            const bool offset = value.kind == ValueKind::IndexedAddress &&
                                value.operands.size() == 2 &&
                                folded_integer_constant(function, hir_module,
                                                        value.operands[1]);
            if (!view && !offset) return false;
            id = value.operands[0];
        }
        return false;
    };
    const auto signed_constant = [&](ValueId id) -> std::optional<std::int64_t> {
        const auto constant = folded_integer_constant(function, hir_module, id);
        const auto bits = type_bits(hir_module, function.values[id.value].type);
        if (!constant || bits == 0 || bits > 64) return std::nullopt;
        const auto shift = 64U - bits;
        return static_cast<std::int64_t>(constant->low << shift) >> shift;
    };
    const auto integer_constant = [&](ValueId id) -> std::optional<std::int64_t> {
        if (signed_type(hir_module, function.values[id.value].type)) return signed_constant(id);
        const auto constant = folded_integer_constant(function, hir_module, id);
        if (!constant || constant->high != 0 ||
            constant->low > static_cast<std::uint64_t>(
                std::numeric_limits<std::int64_t>::max())) return std::nullopt;
        return static_cast<std::int64_t>(constant->low);
    };
    // Integer promotions do not change a narrow counter's recurrence.
    const auto index_source = [&](ValueId id, hir::TypeId type) {
        const auto bits = type_bits(hir_module, type);
        const bool is_signed = signed_type(hir_module, type);
        while (true) {
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Cast || value.operands.size() != 1) break;
            const auto from = type_bits(
                hir_module, function.values[value.operands[0].value].type);
            const auto to = type_bits(hir_module, value.type);
            if (to == bits && value.cast == CastOperation::Truncate) break;
            if (from < bits || to < bits ||
                !((value.cast == CastOperation::Reinterpret && from == to) ||
                  (value.cast == CastOperation::SignExtend && is_signed) ||
                  (value.cast == CastOperation::ZeroExtend && !is_signed) ||
                  value.cast == CastOperation::Truncate)) break;
            id = value.operands[0];
        }
        return id;
    };
    struct Bounds {
        ValueId bound;
        BinaryOperation comparison;
        std::int64_t minimum;
        std::int64_t maximum;
        bool tests_update;
    };
    // A strict header test bounds the next update as well as every access.
    // A single-block latch test can prove the same range for a constant
    // number of passes when it tests the updated index.
    // Wider steps must reach the bound exactly, by constant distance or
    // matching power-of-two alignment. Equality alone needs an ordered start (zero is an endpoint).
    const auto bounded_index = [&](const CanonicalLoop& loop, ValueId index,
                                   ValueId initial, std::int64_t step,
                                   std::optional<ValueId> latch_update = std::nullopt)
        -> std::optional<Bounds> {
        const auto& terminator = function.blocks[loop.header.value].terminator;
        if (terminator.kind != TerminatorKind::ConditionalBranch ||
            !terminator.value || terminator.successors.size() != 2 ||
            !loop.blocks.contains(terminator.successors[0].value) ||
            loop.blocks.contains(terminator.successors[1].value)) {
            return std::nullopt;
        }
        const auto& condition = function.values[terminator.value->value];
        if (condition.kind != ValueKind::Binary ||
            condition.operands.size() != 2) return std::nullopt;
        auto comparison = condition.binary;
        auto bound = condition.operands[1];
        const auto type = function.values[index.value].type;
        const auto left = index_source(condition.operands[0], type);
        const auto right = index_source(condition.operands[1], type);
        const bool tests_update = latch_update &&
            (left == *latch_update || right == *latch_update);
        const auto tested = tests_update ? *latch_update : index;
        if (left != tested) {
            if (right != tested) return std::nullopt;
            bound = condition.operands[0];
            switch (comparison) {
            case BinaryOperation::UnsignedLess:
                comparison = BinaryOperation::UnsignedGreater;
                break;
            case BinaryOperation::UnsignedGreater:
                comparison = BinaryOperation::UnsignedLess;
                break;
            case BinaryOperation::SignedLess:
                comparison = BinaryOperation::SignedGreater;
                break;
            case BinaryOperation::SignedGreater:
                comparison = BinaryOperation::SignedLess;
                break;
            default: break;
            }
        }
        bound = index_source(bound, type);
        if (!invariant(loop, bound) ||
            (type_bits(hir_module, function.values[bound.value].type) != type_bits(hir_module, type) &&
             !folded_integer_constant(function, hir_module, bound))) return std::nullopt;
        const bool is_signed = signed_type(hir_module, function.values[index.value].type);
        const auto bits = type_bits(hir_module, function.values[index.value].type);
        if (bits == 0 || bits > 64) return std::nullopt;
        const auto start_constant = integer_constant(initial);
        const auto end_constant = integer_constant(bound);
        if (tests_update && (comparison != BinaryOperation::NotEqual ||
            !start_constant || !end_constant ||
            (step > 0 ? *start_constant >= *end_constant : *start_constant <= *end_constant))) {
            return std::nullopt;
        }
        if (!is_signed && bits < 32) {
            if (comparison == BinaryOperation::SignedLess) {
                comparison = BinaryOperation::UnsignedLess;
            } else if (comparison == BinaryOperation::SignedGreater) {
                comparison = BinaryOperation::UnsignedGreater;
            }
        }
        if (type_bits(hir_module, function.values[bound.value].type) != bits &&
            (!end_constant || bits >= 64 ||
             *end_constant < (is_signed ? -(std::int64_t{1} << (bits - 1U)) : 0) ||
             *end_constant > (std::int64_t{1} << (bits - (is_signed ? 1U : 0U))) - 1)) return std::nullopt;
        if (comparison == BinaryOperation::NotEqual) {
            const bool ordered = step > 0
                ? ((!is_signed && start_constant == 0) ||
                   (start_constant && end_constant && *start_constant <= *end_constant &&
                    (is_signed || *start_constant >= 0)))
                : ((!is_signed && end_constant == 0) ||
                   (start_constant && end_constant && *start_constant >= *end_constant &&
                    (is_signed || *end_constant >= 0)));
            if (!ordered) return std::nullopt;
        } else if (comparison != (step > 0
                       ? (is_signed ? BinaryOperation::SignedLess : BinaryOperation::UnsignedLess)
                       : (is_signed ? BinaryOperation::SignedGreater : BinaryOperation::UnsignedGreater))) {
            return std::nullopt;
        }
        const auto magnitude = static_cast<std::uint64_t>(step > 0 ? step : -step);
        const auto aligned = [&](ValueId id) {
            if (const auto value = folded_integer_constant(function, hir_module, id)) {
                return (value->low & (magnitude - 1U)) == 0;
            }
            const auto& masked = function.values[id.value];
            return masked.kind == ValueKind::Binary &&
                   masked.binary == BinaryOperation::BitAnd &&
                   std::any_of(masked.operands.begin(), masked.operands.end(), [&](ValueId operand) {
                       const auto mask = folded_integer_constant(function, hir_module, operand);
                       return mask && (mask->low & (magnitude - 1U)) == 0;
                   });
        };
        if (magnitude != 1) {
            const bool constants = start_constant && end_constant &&
                (step > 0 ? *start_constant <= *end_constant : *start_constant >= *end_constant) &&
                (static_cast<std::uint64_t>(step > 0 ? *end_constant : *start_constant) -
                 static_cast<std::uint64_t>(step > 0 ? *start_constant : *end_constant)) % magnitude == 0;
            if (!constants && (!std::has_single_bit(magnitude) || !aligned(initial) || !aligned(bound))) {
                return std::nullopt;
            }
        }
        if (bits == 64) return Bounds{bound, comparison, 0, 0, tests_update};
        // Only narrower arithmetic needs these numerical ranges; 64-bit
        // address arithmetic already has the recurrence's modular width.
        // In every pass the index is at least a step inside the bound,
        // which the type's own range bounds when the bound is unknown.
        auto minimum = is_signed ? -(std::int64_t{1} << (bits - 1U)) : 0;
        auto maximum = (std::int64_t{1} << (bits - (is_signed ? 1U : 0U))) - 1;
        if (step > 0) {
            maximum -= static_cast<std::int64_t>(magnitude);
            if (start_constant && (is_signed || *start_constant >= 0)) minimum = *start_constant;
            if (end_constant && (is_signed || *end_constant > 0)) {
                maximum = *end_constant - static_cast<std::int64_t>(magnitude);
            }
        } else {
            minimum += static_cast<std::int64_t>(magnitude);
            if (end_constant && (is_signed || *end_constant >= 0)) {
                minimum = *end_constant + static_cast<std::int64_t>(magnitude);
            }
            if (start_constant && (is_signed || *start_constant >= 0)) maximum = *start_constant;
        }
        return Bounds{bound, comparison, minimum, maximum, tests_update};
    };
    // A multiply by an element size that is no power of two is part of the
    // address arithmetic: no addressing absorbs it. Its latency prices it
    // for speed, and its instructions with the constant's for size.
    const auto multiply_latency = [&](std::uint64_t bytes) {
        return subtarget
            .integer_operation_cost(
                CostedIntegerOperation::Multiply,
                {hir_module.address_bits, false,
                 options.peephole2 ? std::optional{bytes} : std::nullopt})
            .value_or(1U);
    };
    const auto multiply_instructions = [&](std::uint64_t bytes) {
        return subtarget
                   .integer_operation_instructions(
                       CostedIntegerOperation::Multiply,
                       {hir_module.address_bits, false,
                        options.peephole2 ? std::optional{bytes}
                                          : std::nullopt})
                   .value_or(1U) +
               subtarget.integer_constant_materialization_cost(
                   {hir_module.address_bits, bytes, 0, false});
    };

    // A forward strided recurrence with an exact constant bound can use
    // the endpoint whose validity the recurrence itself proves.
    const auto exit_group = [&](const Group& group, bool exact_constant) {
        return std::abs(group.scale) == 1 ||
            (options.optimize_for == OptimizationGoal::Speed && exact_constant &&
             group.scale > 1 && group.anchor == 0);
    };

    const auto price_signed_offsets = [&](hir::TypeId type) {
        return target.cost_model.indexed_address && options.optimize_for == OptimizationGoal::Speed &&
               !options.wrapv && hir_module.address_bits == 64 && type_bits(hir_module, type) == 32 &&
               signed_type(hir_module, type);
    };

    // The bound an index tests when the chosen groups' recurrences leave it
    // counting passes only: the loop tests it against an invariant bound,
    // a chosen group accesses in every pass and can test its endpoint,
    // everything else that reads the index is an address of a chosen group.
    // With an early exit, only an exact recurrence ending at its base can
    // use the pointer test: the untaken bound need not be in the object.
    const auto counting_bound =
        [&](ValueId index_phi_id, ValueId update_id, bool tests_update,
            const CanonicalLoop& loop, BlockId latch, const std::vector<Group>& groups,
            const std::vector<bool>& selected,
            bool base_endpoint = false) -> std::optional<ValueId> {
        // An entry edge usually proves only the header access. A
        // bounded walk relative to its start also guards the endpoint
        // for zero passes, just as it would at a plain preheader.
        if (function.blocks[loop.preheader.value].terminator.kind != TerminatorKind::Branch &&
            !std::ranges::any_of(groups, [](const auto& group) { return group.subtract_origin; })) {
            return std::nullopt;
        }
        const auto& header = function.blocks[loop.header.value];
        const auto type = function.values[index_phi_id.value].type;
        const auto tested = tests_update ? update_id : index_phi_id;
        if (!header.terminator.value) return std::nullopt;
        const auto& condition =
            function.values[header.terminator.value->value];
        if (condition.kind != ValueKind::Binary ||
            (condition.binary != BinaryOperation::NotEqual &&
             condition.binary != BinaryOperation::Equal &&
             condition.binary != BinaryOperation::UnsignedLess &&
             condition.binary != BinaryOperation::UnsignedGreater &&
             condition.binary != BinaryOperation::SignedLess &&
             condition.binary != BinaryOperation::SignedGreater) ||
            condition.operands.size() != 2 ||
            (index_source(condition.operands[0], type) != tested &&
             index_source(condition.operands[1], type) != tested)) {
            return std::nullopt;
        }
        const auto bound = index_source(
            index_source(condition.operands[0], type) == tested
                ? condition.operands[1] : condition.operands[0], type);
        if (bound.value >= definition_blocks.size()) return std::nullopt;
        const auto definition = definition_blocks[bound.value];
        if (function.values[bound.value].kind != ValueKind::ConstantInteger &&
            (!definition || loop.blocks.contains(definition->value))) {
            return std::nullopt;
        }
        const bool single_exit = std::all_of(
            loop.blocks.begin(), loop.blocks.end(), [&](std::uint32_t id) {
                const auto& successors =
                    function.blocks[id].terminator.successors;
                return id == loop.header.value ||
                       std::all_of(successors.begin(), successors.end(),
                                   [&](BlockId successor) {
                                       return loop.blocks.contains(
                                           successor.value);
                                   });
            });
        if (!base_endpoint && !single_exit) return std::nullopt;
        const auto start = phi_value_from(function.values[index_phi_id.value], loop.preheader);
        const bool exact_constant = single_exit && start && integer_constant(*start) == 0 &&
            integer_constant(bound).has_value();
        bool every_pass = false;
        const bool exact_addresses = price_signed_offsets(type) ||
            std::ranges::any_of(groups, [](const Group& group) { return group.origin.has_value(); });
        std::unordered_set<std::uint32_t> covered;
        for (std::size_t index = 0; index < groups.size(); ++index) {
            if (!selected[index]) continue;
            const auto& group = groups[index];
            if (exact_addresses) {
                for (const auto& access : group.accesses) covered.insert(access.address.value);
            } else covered.insert(group.base.value);
            every_pass |= exit_group(group, exact_constant) &&
                (!base_endpoint || (group.scale == 1 && group.anchor == 0)) &&
                std::ranges::any_of(group.accesses, [&](const Access& access) {
                    return dominators.dominates(access.block, latch);
                });
        }
        if (!every_pass) return std::nullopt;
        const UseLists uses(function);
        std::vector<ValueId> pending{index_phi_id};
        std::unordered_set<std::uint32_t> seen{index_phi_id.value};
        while (!pending.empty()) {
            const auto current = pending.back();
            pending.pop_back();
            for (const auto& use : uses.uses(current)) {
                if (!use.user) {
                    if (use.kind != UseKind::Terminator ||
                        current != index_phi_id || use.block != loop.header) {
                        return std::nullopt;
                    }
                    continue;
                }
                const auto user_id = *use.user;
                const auto& user = function.values[user_id.value];
                bool counts = true;
                if (user_id == update_id) {
                    if (seen.insert(user_id.value).second) pending.push_back(user_id);
                } else if (current == update_id && user_id == index_phi_id) {
                    counts = true;
                } else if (user_id == *header.terminator.value &&
                           index_source(current, type) == tested) {
                    counts = uses.uses(user_id).size() == 1;
                } else if (user.kind == ValueKind::IndexedAddress ||
                           user.kind == ValueKind::IndexedLoad) {
                    counts = user.operands.size() == 2 &&
                             user.operands[1] == current &&
                             covered.contains(exact_addresses ? user_id.value : user.operands[0].value);
                } else if (user.kind == ValueKind::Phi ||
                           is_effectful_value(user) ||
                           !definition_blocks[user_id.value] ||
                           !loop.blocks.contains(
                               definition_blocks[user_id.value]->value)) {
                    counts = false;
                } else if (seen.insert(user_id.value).second) {
                    pending.push_back(user_id);
                }
                if (!counts) return std::nullopt;
            }
        }
        return bound;
    };

    // Under a size goal an index's groups take pointer recurrences when that
    // costs no more instructions than their address arithmetic: one shift
    // per scale and an add per group (one per offset where constant offsets
    // are not split off), against a step and a copy of the start per group
    // and the low part of a static object's address, which the accesses'
    // displacements otherwise absorb. When the recurrences leave the index
    // counting passes only, its step and start give way to the end address
    // of the exit test, and when that bound is constant, a tie goes to the
    // recurrences if they save work in each pass.
    const auto index_recurrences_fit_size =
        [&](ValueId index_phi_id, ValueId update_id, bool tests_update,
            const CanonicalLoop& loop, BlockId latch, const std::vector<Group>& groups,
            const std::vector<bool>& selected, bool guards_end, bool counted) {
            const bool shared =
                options.tree_reassoc && options.risc_cisc_balance <= 50U;
            // Scales and whether they multiply an element size that is no
            // power of two.
            std::unordered_map<std::uint64_t, bool> scales;
            std::unordered_set<std::uint32_t> origins;
            std::size_t chosen = 0;
            std::size_t adds = 0;
            std::size_t lows = 0;
            for (std::size_t index = 0; index < groups.size(); ++index) {
                if (!selected[index]) continue;
                const auto& group = groups[index];
                ++chosen;
                // The accesses may scale and add an index for nothing.
                const auto bytes = group.element_size * static_cast<std::uint64_t>(std::abs(group.scale));
                const bool absorbed = target.cost_model.indexed_address && !group.origin &&
                    std::ranges::all_of(group.accesses, [&](const Access& access) {
                        const auto& memory = function.values[access.load.value];
                        const auto type = memory.kind == ValueKind::PointerStore
                            ? function.values[memory.operands[1].value].type : memory.type;
                        return access.element_offset == 0 && !access.member &&
                               target.cost_model.indexed_address(subtarget, bytes, static_cast<unsigned>(
                                   storage_size(hir_module, type, target))) == 0;
                    });
                if (absorbed) continue;
                if (bytes > 1U) {
                    scales[bytes] |= !std::has_single_bit(group.element_size);
                }
                std::unordered_set<std::int64_t> offsets;
                for (const auto& access : group.accesses) {
                    offsets.insert(access.element_offset);
                }
                adds += shared ? 1U : offsets.size();
                if (group.origin && origins.insert(group.origin->value).second) ++adds;
                // A base that the loop forms is formed again before it, its
                // high part and its low part.
                if (loop.blocks.contains(definition_blocks[group.base.value]->value)) {
                    lows += 2U;
                    continue;
                }
                auto base = group.base;
                while (function.values[base.value].kind == ValueKind::Cast &&
                       function.values[base.value].cast ==
                           CastOperation::Reinterpret &&
                       function.values[base.value].operands.size() == 1) {
                    base = function.values[base.value].operands[0];
                }
                if (function.values[base.value].kind ==
                    ValueKind::GlobalAddress) {
                    ++lows;
                }
            }
            if (chosen == 0) return false;
            // A scale that an unchosen group keeps indexing with keeps its
            // shift.
            for (std::size_t index = 0; index < groups.size(); ++index) {
                if (!selected[index]) {
                    scales.erase(groups[index].element_size *
                                 static_cast<std::uint64_t>(std::abs(groups[index].scale)));
                }
            }
            const auto bound = counting_bound(index_phi_id, update_id, tests_update, loop,
                                              latch, groups, selected);
            const bool counts = bound.has_value();
            const bool constant_end = counts && (counted || function.values[bound->value].kind ==
                                                                ValueKind::ConstantInteger);
            std::size_t scaling = 0;
            for (const auto& [bytes, multiply] : scales) {
                scaling += multiply ? multiply_instructions(bytes) : 1U;
            }
            std::size_t before = scaling + adds;
            std::size_t after = 2U * chosen + lows;
            const auto start = phi_value_from(function.values[index_phi_id.value], loop.preheader);
            const bool nonzero = !start || integer_constant(*start) != 0;
            for (std::size_t index = 0; index < groups.size(); ++index) {
                if (!selected[index]) continue;
                const auto& group = groups[index];
                if (nonzero) after += 1U + (group.element_size > 1 ? 1U : 0U);
                if (group.origin) after += nonzero ? 1U : 1U + (group.element_size > 1 ? 1U : 0U);
                if (group.anchor != 0) ++after;
            }
            if (counts && guards_end && !counted) after += 2U;

            std::size_t before_pass = scaling + adds;
            if (counts) {
                before += 2U;
                ++before_pass;
                after += constant_end ? 1U : 2U;
            }
            // A recurrence that does not take the index's place holds one
            // more register across the loop, and so does the end address of
            // a bound that is not constant, which usually stays live itself;
            // a tie does not pay for that register. Otherwise the
            // instructions the recurrences save in each pass buy the
            // preset's growth (-fsize-loop-growth) in instructions each,
            // counting a register a recurrence adds as an instruction.
            const bool same_registers = counts && constant_end;
            const auto added = after + (counts ? 0U : chosen);
            // A row's start costs what one pass spends on its address, and
            // rows are often short, as in the tail of a copy.
            const auto growth = origins.empty() ? options.size_loop_growth : 0U;
            return after < before ||
                   (same_registers && after == before &&
                    chosen < before_pass) ||
                   (chosen < before_pass &&
                    added <= before + growth * (before_pass - chosen));
        };

    const auto index_induction = [&](const CanonicalLoop& loop, ValueId id)
        -> std::optional<IndexInduction> {
        const auto& phi = function.values[id.value];
        if (phi.kind != ValueKind::Phi || phi.incoming.size() != 2 ||
            !integer_type(hir_module, phi.type)) return std::nullopt;
        const auto initial = phi_value_from(phi, loop.preheader);
        const auto carried = std::find_if(phi.incoming.begin(), phi.incoming.end(),
            [&](const PhiIncoming& incoming) { return incoming.predecessor != loop.preheader; });
        if (!initial || carried == phi.incoming.end() ||
            !loop.blocks.contains(carried->predecessor.value) || !invariant(loop, *initial)) {
            return std::nullopt;
        }
        auto update = function.values[carried->value.value];
        if (update.kind == ValueKind::Cast && update.cast == CastOperation::Truncate &&
            update.operands.size() == 1) update = function.values[update.operands[0].value];
        if (update.kind != ValueKind::Binary || update.operands.size() != 2 ||
            (update.binary != BinaryOperation::Add && update.binary != BinaryOperation::Subtract)) {
            return std::nullopt;
        }
        std::optional<ValueId> step_id;
        if (index_source(update.operands[0], phi.type) == id) step_id = update.operands[1];
        else if (update.binary == BinaryOperation::Add &&
                 index_source(update.operands[1], phi.type) == id) step_id = update.operands[0];
        if (!step_id) return std::nullopt;
        const auto step = signed_constant(*step_id);
        if (!step || *step == 0 || *step <= -32768 || *step >= 32768) return std::nullopt;
        return IndexInduction{*initial, carried->value, carried->predecessor,
            update.binary == BinaryOperation::Subtract ? -*step : *step};
    };
    // A test that includes a constant bound excludes the next value of its
    // type: `i <= 24` is `i < 25`, so a loop that counts up to its bound,
    // or down to it with `i >= c`, has the bound and end of a strict test.
    for (const auto& loop : forest.canonical_loops()) {
        auto& header = function.blocks[loop.header.value];
        const auto& terminator = header.terminator;
        if (terminator.kind != TerminatorKind::ConditionalBranch || !terminator.value ||
            terminator.successors.size() != 2 ||
            !loop.blocks.contains(terminator.successors[0].value) ||
            loop.blocks.contains(terminator.successors[1].value)) {
            continue;
        }
        const auto condition_id = *terminator.value;
        const auto position = std::find(header.values.begin(), header.values.end(), condition_id);
        const auto& condition = function.values[condition_id.value];
        if (position == header.values.end() || condition.kind != ValueKind::Binary ||
            condition.operands.size() != 2) {
            continue;
        }
        const auto operation = condition.binary;
        const bool is_signed = operation == BinaryOperation::SignedLessEqual ||
                               operation == BinaryOperation::SignedGreaterEqual;
        if (!is_signed && operation != BinaryOperation::UnsignedLessEqual &&
            operation != BinaryOperation::UnsignedGreaterEqual) {
            continue;
        }
        // The constant's side; `i <= c` and `c >= i` rise to c, `i >= c`
        // and `c <= i` fall to it.
        const bool less = operation == BinaryOperation::SignedLessEqual ||
                          operation == BinaryOperation::UnsignedLessEqual;
        for (unsigned side = 0; side < 2; ++side) {
            const auto bound = condition.operands[side];
            const auto constant = folded_integer_constant(function, hir_module, bound);
            const auto bits = type_bits(hir_module, function.values[bound.value].type);
            if (!constant || bits == 0 || bits > 64 ||
                std::none_of(header.values.begin(), header.values.end(), [&](ValueId id) {
                    return index_induction(loop, id) &&
                           index_source(condition.operands[1U - side],
                                        function.values[id.value].type) == id;
                })) {
                continue;
            }
            const bool rising = less == (side == 1);
            const auto sign = shift_left(UInt128{1}, bits - 1U);
            const auto limit = rising
                ? (is_signed ? subtract(sign, UInt128{1}) : mask_to(bit_not(UInt128{}), bits))
                : (is_signed ? sign : UInt128{});
            if (*constant == limit) continue;
            ManagedValue next;
            next.location = function.values[bound.value].location;
            next.inline_site = function.values[bound.value].inline_site;
            next.type = function.values[bound.value].type;
            make_integer_constant(next, mask_to(rising ? add(*constant, UInt128{1})
                                                       : subtract(*constant, UInt128{1}),
                                                bits));
            next.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            const auto next_id = next.id;
            function.values.push_back(std::move(next));
            header.values.insert(position, next_id);
            definition_blocks.resize(function.values.size());
            definition_blocks[next_id.value] = loop.header;
            auto& rewritten = function.values[condition_id.value];
            rewritten.operands[side] = next_id;
            rewritten.binary = less
                ? (is_signed ? BinaryOperation::SignedLess : BinaryOperation::UnsignedLess)
                : (is_signed ? BinaryOperation::SignedGreater : BinaryOperation::UnsignedGreater);
            changed = true;
            break;
        }
    }
    // If the direct path to the latch needs base - i and only a side
    // path needs i, count down from base - start to base - end. Rebuild
    // i on that side path. Equality at an exactly reachable endpoint
    // remains valid even when the unsigned difference crosses zero.
    const auto carry_unsigned_difference = [&](const CanonicalLoop& loop, ValueId index) {
        const auto induction = index_induction(loop, index);
        if (!induction || induction->step != 1) return false;
        const auto type = function.values[index.value].type;
        if (!unsigned_integer_type(hir_module, type) || type_bits(hir_module, type) != 32) return false;
        const auto bound = bounded_index(loop, index, induction->initial, 1);
        if (!bound) return false;
        const auto start = integer_constant(induction->initial);
        const auto end = integer_constant(bound->bound);
        const auto indexed = target.cost_model.indexed_displacement;
        if (!start || !end || *end <= *start || !indexed(1, -*start) || !indexed(1, -*end)) return false;
        auto& header = function.blocks[loop.header.value];
        const auto test = *header.terminator.value;
        const auto body = header.terminator.successors.front();
        auto& first = function.blocks[body.value];
        const auto& edges = first.terminator.successors;
        if (first.terminator.kind != TerminatorKind::ConditionalBranch ||
            std::ranges::find(edges, induction->latch) == edges.end() ||
            function.values[test.value].operands.front() != index) return false;
        const auto& step = function.values[induction->update.value];
        if (step.kind != ValueKind::Binary || step.binary != BinaryOperation::Add ||
            step.operands.front() != index || step.type != type) return false;
        for (const auto difference : first.values) {
            const auto& sub = function.values[difference.value];
            if (sub.kind != ValueKind::Binary || sub.binary != BinaryOperation::Subtract ||
                sub.type != type || sub.operands.back() != index) continue;
            const auto base = sub.operands.front();
            if (!definition_blocks[base.value] ||
                !dominators.dominates(*definition_blocks[base.value], loop.preheader)) continue;
            const UseLists users(function);
            if (users.uses(induction->update).size() != 1 || users.uses(test).size() != 1 ||
                std::ranges::none_of(users.uses(difference), [&](const ValueUse& use) {
                    return use.block == body && use.kind == UseKind::Operand;
                })) continue;
            // A PHI use belongs to its incoming edge. Put the reconstruction
            // at the nearest common dominator of those edges and ordinary reads.
            std::optional<BlockId> recover;
            for (const auto& use : users.uses(index)) {
                if (use.user == difference || use.user == induction->update || use.user == test) continue;
                if (!recover) recover = use.block;
                while (recover && !dominators.dominates(*recover, use.block))
                    recover = dominators.immediate_dominator(*recover);
                if (!recover) break;
            }
            if (!recover || !loop.blocks.contains(recover->value) ||
                !dominators.dominates(body, *recover) || dominators.dominates(*recover, induction->latch) ||
                forest.innermost_loop(*recover) != forest.innermost_loop(loop.header)) continue;
            // Two LEAs set up the endpoints. Each direct latch traversal
            // avoids the destructive subtract and its input copy.
            const auto prediction = predict_branches(function, hir_module)[body.value];
            const auto direct = !prediction ? branch_certain / 2 :
                prediction->truth == induction->latch.value ? prediction->taken
                                                             : branch_certain - prediction->taken;
            const auto trips = std::min<std::uint64_t>(
                static_cast<std::uint64_t>(*end - *start), static_loop_iterations);
            if (direct * trips <= branch_certain) continue;

            auto initial = sub;
            auto limit = sub;
            auto restore = sub;
            initial.operands.back() = induction->initial;
            restore.operands.back() = difference;
            ManagedValue endpoint;
            endpoint.type = type;
            endpoint.location = sub.location;
            endpoint.inline_site = sub.inline_site;
            make_integer_constant(endpoint, UInt128{static_cast<std::uint64_t>(*end)});
            const auto last = append(std::move(endpoint));
            limit.operands.back() = last;
            const auto begin = append(std::move(initial));
            const auto stop = append(std::move(limit));
            auto& setup = function.blocks[loop.preheader.value].values;
            setup.insert(setup.end(), {last, begin, stop});
            auto& phi = function.values[difference.value];
            phi = function.values[index.value];
            phi.id = difference;
            for (auto& incoming : phi.incoming)
                if (incoming.predecessor == loop.preheader) incoming.value = begin;
            restore.id = index;
            function.values[index.value] = std::move(restore);
            auto& next = function.values[induction->update.value];
            next.binary = BinaryOperation::Subtract;
            next.operands.front() = difference;
            // The latch computes the next difference, not the next index.
            discard_debug_values(function, [&](ValueId id) { return id == induction->update; });
            auto& comparison = function.values[test.value];
            comparison.binary = BinaryOperation::NotEqual;
            comparison.operands = {difference, stop};
            std::ranges::replace(header.values, index, difference);
            std::erase(first.values, difference);
            auto& values = function.blocks[recover->value].values;
            values.insert(std::ranges::find_if(values, [&](ValueId id) {
                return function.values[id.value].kind != ValueKind::Phi;
            }), index);
            definition_blocks = value_definition_blocks(function);
            return true;
        }
        return false;
    };
    // Speculative scheduling can start the address on the loop test.
    // Otherwise a fresh copy can stay on the load's dependency chain.
    if (target.cost_model.indexed_displacement && options.combine_addresses &&
        options.optimize_for == OptimizationGoal::Speed && options.machine_combine &&
        options.schedule_insns2 && options.expensive_optimizations) {
        for (const auto& loop : forest.canonical_loops()) {
            for (const auto index : function.blocks[loop.header.value].values) {
                if (!carry_unsigned_difference(loop, index)) continue;
                changed = true;
                break;
            }
        }
    }
    // The vectorizer needs the original strides. After unrolling, match
    // whole runs of lanes, before choosing addresses and exit tests.
    if (options.tree_slsr && options.optimize_for == OptimizationGoal::Speed) {
        std::optional<UseLists> users;
        std::optional<RegisterBudget> budget;
        std::optional<BlockLiveness> live;
        struct ExitProduct {
            BlockId successor;
            ValueId limit;
            ValueId factor;
            std::optional<ValueId> bias;
            ValueId product;
        };
        std::vector<ExitProduct> exits;
        for (const auto& loop : loops) {
            const auto indexed = target.cost_model.indexed_displacement;
            const bool indexed_calls = indexed && indexed(1, 0) && !options.wrapv && options.combine_addresses &&
                !loop_call_abis(function, hir_module, target, loop.blocks).empty();
            std::vector<CounterProduct> products;
            bool regrouped = false;
            for (const auto block : loop.blocks) {
                for (const auto id : function.blocks[block].values) {
                    const auto& value = function.values[id.value];
                    if (value.kind != ValueKind::IndexedAddress &&
                        (value.kind != ValueKind::Binary ||
                         (value.binary != BinaryOperation::Multiply && value.binary != BinaryOperation::ShiftLeft)))
                        continue;
                    if (options.tree_reassoc && value.kind == ValueKind::Binary &&
                        value.binary == BinaryOperation::Multiply &&
                        group_factors(function, hir_module, loop, dominators, definition_blocks, id, users)) {
                        regrouped = true;
                        continue;
                    }
                    auto product = match_counter_product(function, hir_module, loop, dominators,
                                                         definition_blocks, {block}, id, users,
                                                         byte_pointers, target, options, indexed_calls);
                    if (product) products.push_back(std::move(*product));
                }
            }
            if (regrouped) {
                users.reset();
                live.reset();
                budget.reset();
                changed = true;
            }
            if (products.empty()) continue;
            if (!users) users.emplace(function);
            // Keep the order of evaluation within each block.
            std::stable_sort(products.begin(), products.end(), [](const auto& a, const auto& b) {
                return a.block.value < b.block.value;
            });
            std::optional<LoopPressure> pressure;
            unsigned available = 0;
            for (std::size_t i = 0; i < products.size(); ++i) {
                auto& product = products[i];
                if (product.lanes.empty()) continue;
                const auto counter = product.counter;
                const auto index = index_induction(loop, counter);
                if (!index) continue;
                // A guarded inner loop can skip a row calculation. The
                // outer counter advances anyway, as must its offset. Only
                // speculate a single modular update with an available step.
                const bool conditional = !dominators.dominates(product.block, index->latch);
                if (conditional && (index->step != 1 || !product.bias || product.stride ||
                    product.origin || product.reverse || product.scale ||
                    function.values[product.factor.value].kind != ValueKind::PointerLoad)) continue;
                const bool folds_offset = indexed_calls && product.stride && product.view == CastOperation::SignExtend;
                if (product.stride && (index->step != 1 || integer_constant(index->initial) != 0 ||
                    function.values[index->update.value].kind != ValueKind::Binary ||
                    function.values[index->update.value].type != function.values[counter.value].type)) continue;
                const auto type = product.stride ? hir_module.builtin(BuiltinType::Uptr)
                    : modular_multiply_type(hir_module, function.values[product.lanes[0].value].type);
                if (!type) continue;
                const auto bits = type_bits(hir_module, *type);
                if (bits > subtarget.selected_integer_bits()) continue;
                // Arithmetic in one width commutes with wrap. Across an
                // extension, prove every update exact at the narrower width.
                if (product.view != CastOperation::Reinterpret) {
                    if ((product.view == CastOperation::SignExtend) !=
                            signed_type(hir_module, function.values[counter.value].type) ||
                        (!folds_offset && !bounded_index(loop, counter, index->initial, index->step))) continue;
                }
                const auto literal = product.stride ? std::optional{UInt128{product.stride}}
                    : folded_integer_constant(function, hir_module, product.factor);
                // With an unsigned unit counter from zero, equality with
                // the scaled endpoint ends exactly the same iteration if
                // the period of the product exceeds the greatest bound.
                // For example, multiplying by 24 loses three high bits.
                std::optional<ValueId> end;
                const auto condition = function.blocks[loop.header.value].terminator.value;
                if (!conditional && condition && literal && !product.scale && !product.reverse &&
                    !product.origin && index->step == 1 && integer_constant(index->initial) == 0 &&
                    unsigned_integer_type(hir_module, function.values[counter.value].type)) {
                    const auto factor = product.shift ? std::uint64_t{1} << literal->low : literal->low;
                    const auto bound = bounded_index(loop, counter, index->initial, 1);
                    const auto& test = function.values[condition->value];
                    if (bound && factor &&
                        (test.binary == BinaryOperation::NotEqual || test.binary == BinaryOperation::UnsignedLess) &&
                        test.operands[0] == counter && test.operands[1] == bound->bound &&
                        function.values[bound->bound.value].type == function.values[counter.value].type) {
                        const auto width = type_bits(hir_module, function.values[counter.value].type);
                        const auto lost = static_cast<unsigned>(std::countr_zero(factor));
                        const auto limit = folded_integer_constant(function, hir_module, bound->bound);
                        if (lost < bits && (width <= bits - lost || (limit && limit->low >> (bits - lost) == 0)) &&
                            !read_elsewhere(counter, {index->update, *condition, product.lanes.front()}) &&
                            !read_elsewhere(index->update, {counter}))
                            end = bound->bound;
                    }
                }
                using O = CostedIntegerOperation;
                const auto op = product.shift ? O::ShiftLeft : O::Multiply;
                const auto latency = subtarget.integer_operation_cost(op,
                    {bits, false, literal ? std::optional{literal->low} : std::nullopt, true});
                const auto add = subtarget.integer_operation_cost(O::Add, {bits, false, {}, true});
                const bool paired = !literal && (product.origin || product.bias) && !product.reverse &&
                    index->step == 1 && users->uses(product.origin ? *product.origin : *product.bias).size() == 1;
                if (!folds_offset && (!add || !latency || (!end && !paired && *latency <= *add &&
                    (!product.bias || target.cost_model.multiply_add || target.cost_model.indexed_address))))
                    continue;
                // An ordinary indexed add (e.g. base + 2*i) is not a
                // multiply. Don't trade it for another loop-carried value.
                if (!end && indexed && literal &&
                    indexed(product.shift ? std::uint64_t{1} << literal->low : literal->low, 0))
                    continue;
                // If a byte address accepts a shifted register, x + (x << k)
                // also costs one shifted add. Keep it off the back edge.
                const auto address_cost = target.cost_model.indexed_address;
                if (!end && !product.bias && !product.shift && literal && literal->low > 2 &&
                    std::has_single_bit(literal->low - 1) && address_cost &&
                    !address_cost(subtarget, literal->low - 1, 1)) continue;
                // Without register indexing, leave a widened sum of
                // product and bias for address rebasing below. A word
                // multiply may already produce a sign-extended result,
                // whereas the carried sum needs extending on every trip.
                if (product.bias && bits < hir_module.address_bits &&
                    !target.cost_model.indexed_address && !target.cost_model.indexed_displacement) {
                    const auto reads = users->uses(product.lanes.front());
                    if (reads.size() == 1 && reads.front().user) {
                        const auto& view = function.values[reads.front().user->value];
                        if (view.kind == ValueKind::Cast && view.cast == CastOperation::SignExtend)
                            continue;
                    }
                }
                // Unroll copies use i, i+1, ... i+step-1. Never buy one
                // register per lane. Leave incomplete runs alone.
                // With a reversed input, lane - i is not -(i + lane).
                if (index->step > 1 && !product.origin && !product.reverse) {
                    for (auto j = i + 1; j < products.size() && products[j].block == product.block; ++j) {
                        auto& lane = products[j];
                        if (lane.lanes.empty() || lane.counter != counter || lane.factor != product.factor ||
                            lane.bias != product.bias || lane.scale != product.scale ||
                            lane.scale_bias != product.scale_bias ||
                            lane.reverse != product.reverse ||
                            lane.view != product.view || lane.shift != product.shift || !lane.origin ||
                            integer_constant(*lane.origin) != static_cast<std::int64_t>(product.lanes.size()))
                            continue;
                        product.lanes.push_back(lane.lanes.front());
                        lane.lanes.clear();
                        if (product.lanes.size() == static_cast<std::size_t>(index->step)) break;
                    }
                    if (product.lanes.size() != 1 &&
                        product.lanes.size() != static_cast<std::size_t>(index->step)) continue;
                }
                if (!budget) budget.emplace(function, hir_module, subtarget, options);
                if (budget->modeled() && !end && !folds_offset) {
                    if (!live) live = block_liveness(function);
                    // A private base term or bias dies on loop entry when
                    // its only read moves there. Do not credit one which
                    // an enclosing loop will need again on the next turn.
                    const auto released = [&](std::optional<ValueId> id) {
                        if (!id || function.values[id->value].kind == ValueKind::ConstantInteger ||
                            users->uses(*id).size() != 1) return false;
                        for (const auto block : loop.blocks)
                            for (const auto dest : function.blocks[block].terminator.successors)
                                if (!loop.blocks.contains(dest.value) && live->live_in[dest.value].contains(id->value))
                                    return false;
                        return true;
                    };
                    unsigned extra = 1;
                    if (std::abs(index->step) != static_cast<std::int64_t>(product.lanes.size())) {
                        if (!literal && !released(product.factor)) ++extra;
                    }
                    if (released(product.origin)) --extra;
                    // A private loaded bias is read only on entry after
                    // reduction. Even if the enclosing loop needs it again,
                    // it need not occupy an operand register in this loop.
                    const bool loaded_bias = paired && product.bias && !product.origin &&
                        function.values[product.bias->value].kind == ValueKind::PointerLoad;
                    if (extra && (released(product.bias) || loaded_bias)) --extra;
                    // A combined stride takes the place of its private
                    // inputs. Shared factors may still need both registers.
                    if (product.scale && users->uses(product.factor).size() != 1 &&
                        users->uses(*product.scale).size() != 1) ++extra;
                    const auto operands = target.cost_model.integer_operand_registers;
                    const auto restricted = operands ? operands(subtarget) : 0U;
                    if ((extra || restricted) && !pressure) {
                        pressure = loop_pressure(function, *budget, *live, loop.blocks, {}, true);
                        const auto calls = loop_call_abis(function, hir_module, target, loop.blocks);
                        const auto spare = [&](unsigned capacity, unsigned peak) {
                            if (product.lanes.size() > 1)
                                capacity += capacity * std::min(options.risc_cisc_balance, 100U) / 100U;
                            return capacity > peak ? capacity - peak : 0U;
                        };
                        available = spare(budget->capacity().front(), pressure->peak.front());
                        if (!calls.empty())
                            available = std::min(available,
                                spare(budget->capacity(calls).front(), pressure->across.front()));
                    }
                    // A saved invariant can live outside the subset used
                    // by ALU and address operands (e.g. Thumb-1 high
                    // registers). Its replacement needs an update in that
                    // subset on every trip. A private addend can pay for
                    // that update even when multiplication is cheap.
                    if (extra > available || (restricted && pressure->across.front() > restricted && !paired))
                        continue;
                    available -= extra;
                }
                if (product.stride) {
                    for (auto j = i + 1; j < products.size(); ++j) {
                        auto& other = products[j];
                        if (other.stride == product.stride && other.counter == counter && other.view == product.view) {
                            product.lanes.insert(product.lanes.end(), other.lanes.begin(), other.lanes.end());
                            other.lanes.clear();
                        }
                    }
                } else if (product.lanes.size() > 1) {
                    share_counter_base(function, product, *type);
                }
                // The final value of an unrolled walk starts its scalar
                // remainder. A zero-trip walk leaves its initial value.
                const bool simple = !product.stride && !product.origin && !product.scale &&
                    !product.reverse && !product.shift && product.view == CastOperation::Reinterpret;
                std::optional<ValueId> start;
                if (simple && index->step == 1) {
                    for (const auto& exit : exits) {
                        if (exit.limit == index->initial && exit.factor == product.factor &&
                            exit.bias == product.bias && function.values[exit.product.value].type == *type &&
                            dominators.dominates(exit.successor, loop.preheader)) start = exit.product;
                    }
                }
                const auto phi = carry_counter_product(function, hir_module, loop, *index, product, *type,
                                                       start, end, byte_pointers, definition_blocks);
                if (simple && product.lanes.size() > 1 && integer_constant(index->initial) == 0 &&
                    unsigned_integer_type(hir_module, function.values[counter.value].type) &&
                    std::ranges::all_of(loop.blocks, [&](std::uint32_t block) {
                        const auto& edges = function.blocks[block].terminator.successors;
                        return block == loop.header.value || std::ranges::all_of(edges,
                            [&](BlockId next) { return loop.blocks.contains(next.value); });
                    })) {
                    if (const auto bound = bounded_index(loop, counter, index->initial, index->step)) {
                        const auto dest = function.blocks[loop.header.value].terminator.successors[1];
                        const auto& test = function.values[condition->value];
                        if (function.blocks[dest.value].predecessors.size() == 1 && test.operands[0] == counter &&
                            test.operands[1] == bound->bound)
                            exits.push_back({dest, bound->bound, product.factor, product.bias, phi});
                    }
                }
                changed = true;
            }
            if (definition_blocks.size() != function.values.size()) {
                definition_blocks = value_definition_blocks(function);
                users.reset();
                budget.reset();
                live.reset();
            }
        }
    }
    // A new live range needs a preserved register at a call. Use the
    // same budget for additional indexed and pointer recurrences. Check
    // enclosing loops too: allocating a register in an inner walk can
    // displace an outer value held across calls elsewhere in that loop.
    const auto fits_calls = [&](const CanonicalLoop& loop, unsigned added, bool enclosing) {
        if (!added) return true;
        std::optional<BlockLiveness> live;
        for (const auto& region : loops) {
            if (region.header != loop.header &&
                (!enclosing || !region.blocks.contains(loop.header.value))) continue;
            const auto calls = loop_call_abis(function, hir_module, target, region.blocks);
            if (calls.empty()) continue;
            const RegisterBudget budget(function, hir_module, subtarget, options);
            if (!budget.modeled()) return true;
            if (!live) live = block_liveness(function);
            auto preserved = budget.capacity(calls).front();
            preserved += preserved * std::min(options.risc_cisc_balance, 100U) / 100U;
            if (loop_pressure(function, budget, *live, region.blocks).across.front() +
                    added > preserved) return false;
        }
        return true;
    };

    // Consider all address views of the controlling counter together. Either
    // pay for extensions at their uses, widen the counter, or rebase streams
    // of an equal-step counter on the first access and share one index.
    const auto select_index = [&](const CanonicalLoop& loop, bool single_exit) {
        const auto& costs = target.cost_model;
        const auto& branch = function.blocks[loop.header.value].terminator;
        const auto test = branch.value;
        if (!test || branch.kind != TerminatorKind::ConditionalBranch ||
            !loop.blocks.contains(branch.successors[0].value) ||
            loop.blocks.contains(branch.successors[1].value) || options.wrapv ||
            options.optimize_for != OptimizationGoal::Speed ||
            !options.combine_addresses || !options.machine_combine ||
            (!costs.indexed_address && !costs.indexed_displacement) ||
            hir_module.address_bits != 64 ||
            function.blocks[loop.preheader.value].terminator.kind != TerminatorKind::Branch)
            return false;
        const auto& condition = function.values[test->value];
        if (condition.kind != ValueKind::Binary ||
            (condition.binary != BinaryOperation::SignedLess &&
             condition.binary != BinaryOperation::SignedGreater &&
             condition.binary != BinaryOperation::NotEqual)) return false;
        const auto id = condition.operands[0];
        const auto limit = condition.operands[1];
        const auto& counter_value = function.values[id.value];
        if (counter_value.kind != ValueKind::Phi || !integer_type(hir_module, counter_value.type) ||
            id.value >= definition_blocks.size() || definition_blocks[id.value] != loop.header) return false;
        const auto phi = counter_value;
        if (phi.incoming.size() != 2 || !signed_type(hir_module, phi.type) ||
            type_bits(hir_module, phi.type) != 32 || function.values[limit.value].type != phi.type ||
            !invariant(loop, limit)) return false;
        const auto start = phi_value_from(phi, loop.preheader);
        if (!start) return false;
        const auto back = phi.incoming.front().predecessor == loop.preheader
            ? phi.incoming.back() : phi.incoming.front();
        if (!loop.blocks.contains(back.predecessor.value)) return false;
        const auto update = function.values[back.value.value];
        if (update.kind != ValueKind::Binary || update.type != phi.type ||
            (update.binary != BinaryOperation::Add && update.binary != BinaryOperation::Subtract) ||
            update.operands[0] != id || !invariant(loop, update.operands[1]) ||
            function.values[update.operands[1].value].type != phi.type) return false;
        const auto wide = *hir_module.builtin(BuiltinType::Iptr);
        const UseLists users(function);
        struct View {
            ValueId cast;
            ValueId address;
            std::uint64_t bytes;
            std::optional<ValueId> bias;
        };
        std::vector<View> views;
        const auto collect = [&](const ManagedValue& cast, std::optional<ValueId> bias) {
            if (cast.kind != ValueKind::Cast || cast.type != wide ||
                cast.cast != CastOperation::SignExtend) return false;
            for (const auto& read : users.uses(cast.id)) {
                if (!read.user || read.index != 1 || read.kind != UseKind::Operand ||
                    !loop.blocks.contains(read.block.value) || views.size() >= 32) return false;
                const auto& address = function.values[read.user->value];
                if (address.kind != ValueKind::IndexedAddress && address.kind != ValueKind::IndexedLoad)
                    return false;
                const auto base = address.operands[0];
                const auto element = hir_module.type(function.values[base.value].type).pointee;
                if (!element) return false;
                views.push_back({cast.id, address.id, storage_size(hir_module, *element, target), bias});
            }
            return true;
        };
        std::vector<ValueId> terms{id};
        std::vector<ValueId> inputs;
        std::vector<ValueId> exact;
        // All operations on a path to an extension must retain the
        // counter's signed type. Even one unsigned intermediate can wrap.
        // Other readers of the counter take its low half. Keeping a derived
        // value as well would duplicate its arithmetic.
        const auto gather = [&](auto&& self, ValueId term) -> bool {
            for (const auto& use : users.uses(term)) {
                if ((term == back.value && use.user == id) || use.user == test) continue;
                if (!loop.blocks.contains(use.block.value)) {
                    if (term != id) return false;
                    continue;
                }
                const auto viewed = views.size();
                const auto derived = inputs.size();
                if (use.user && use.kind == UseKind::Operand && [&] {
                        const auto& user = function.values[use.user->value];
                        if (user.kind != ValueKind::Binary || user.type != phi.type ||
                            (user.binary != BinaryOperation::Add &&
                             (use.index != 0 || (user.binary != BinaryOperation::Subtract &&
                                                 user.binary != BinaryOperation::ShiftLeft)) &&
                             user.binary != BinaryOperation::Multiply)) return collect(user, {});
                        const auto input = user.operands[1 - use.index];
                        if (!invariant(loop, input) || function.values[input.value].type != phi.type ||
                            terms.size() >= 32) return false;
                        terms.push_back(user.id);
                        inputs.push_back(input);
                        return self(self, user.id);
                    }()) continue;
                if (term != id || use.user == back.value) return false;
                views.resize(viewed);
                inputs.resize(derived);
                terms.resize(derived + 1);
                if (use.user && use.kind == UseKind::Operand) {
                    const auto& user = function.values[use.user->value];
                    if (user.kind == ValueKind::Cast && user.type == wide && user.cast == CastOperation::SignExtend)
                        exact.push_back(user.id);
                }
            }
            return true;
        };
        if (!gather(gather, id) || (views.empty() && exact.empty())) return false;
        // Where no address scales by the size of the elements, a pointer that
        // steps by it is worth more than the counter.
        const auto scales = [&](std::uint64_t bytes) {
            return (costs.indexed_displacement && costs.indexed_displacement(bytes, 0)) ||
                (costs.indexed_address && costs.indexed_address(subtarget, bytes, static_cast<unsigned>(bytes)) == 0);
        };
        // The passes of an unrolled loop add constants to the extension.
        const auto steps_pointers = [&](auto&& self, ValueId index, bool sums) -> bool {
            return std::ranges::all_of(users.uses(index), [&](const ValueUse& use) {
                if (!use.user || use.kind != UseKind::Operand) return false;
                const auto& user = function.values[use.user->value];
                if (user.kind == ValueKind::Binary)
                    return sums && user.binary == BinaryOperation::Add &&
                        integer_constant(user.operands[1 - use.index]) && self(self, user.id, false);
                if ((user.kind != ValueKind::IndexedAddress && user.kind != ValueKind::IndexedLoad) || use.index != 1)
                    return false;
                const auto element = hir_module.type(function.values[user.operands[0].value].type).pointee;
                return element && !scales(storage_size(hir_module, *element, target));
            });
        };
        if (std::ranges::none_of(views, [&](const View& view) { return scales(view.bytes); }) &&
            std::ranges::all_of(exact, [&](ValueId cast) { return steps_pointers(steps_pointers, cast, true); })) return false;
        const auto step = index_induction(loop, id);
        const auto end = integer_constant(limit);
        const bool fixed = single_exit && step && step->step == 1 && integer_constant(*start) == 0 &&
            end && *end > 0 && condition.binary != BinaryOperation::SignedGreater;
        // A guaranteed first pass witnesses each new base. Keep the other
        // phi's exit value as start + count, including on the last test.
        std::optional<ValueId> other;
        std::optional<ValueId> origin;
        const auto primary = views.size();
        if (fixed && update.binary == BinaryOperation::Add && users.uses(back.value).size() == 1) {
            for (const auto candidate : function.blocks[loop.header.value].values) {
                if (candidate == id || function.values[candidate.value].type != phi.type) continue;
                const auto secondary = index_induction(loop, candidate);
                if (!secondary || secondary->step != step->step || secondary->latch != back.predecessor)
                    continue;
                const auto& next = function.values[secondary->update.value];
                if (next.kind != ValueKind::Binary || next.type != phi.type ||
                    next.operands[0] != candidate || next.binary != BinaryOperation::Add ||
                    integer_constant(next.operands[1]) != 1 || users.uses(next.id).size() != 1) continue;
                bool complete = true;
                for (const auto& use : users.uses(candidate)) {
                    if (use.user == next.id || !loop.blocks.contains(use.block.value)) continue;
                    if (use.user && use.kind == UseKind::PhiIncoming &&
                        !loop.blocks.contains(users.definition_block(*use.user)->value)) continue;
                    if (!use.user || !collect(function.values[use.user->value], secondary->initial)) {
                        complete = false;
                        break;
                    }
                }
                if (complete && views.size() > primary) {
                    other = candidate;
                    origin = secondary->initial;
                } else views.resize(primary);
                break;
            }
        }
        std::unordered_set<std::uint32_t> bases;
        std::unordered_map<std::uint32_t, unsigned> extensions;
        // A forward scan starting at a runtime distance often reads
        // both row[i] and row[i - distance]. Move the subtraction to
        // the base once and let all rows use the same index. Without
        // -fwrapv the signed difference is exact whenever it is used.
        const bool lag = !other && step && step->step == 1 && !integer_constant(*start);
        bool rebase = other.has_value() || lag;
        for (auto& view : views) {
            const auto& address = function.values[view.address.value];
            const auto base = address.operands[0];
            bases.insert(base.value);
            const auto source = function.values[view.cast.value].operands[0];
            const auto cost = subtarget.integer_operation_instructions(
                CostedIntegerOperation::SignExtend, {32, true, {}, true, view.bytes});
            auto& paid = extensions[source.value];
            paid = std::max(paid, cost.value_or(0));
            if (!view.bias && source != id) {
                const auto& sum = function.values[source.value];
                if (lag) {
                    if (sum.binary == BinaryOperation::Subtract && sum.operands[0] == id &&
                        sum.operands[1] == *start) view.bias = *start;
                    else rebase = false;
                } else if (sum.binary == BinaryOperation::Add && sum.operands[0] == id) view.bias = sum.operands[1];
                else if (sum.binary == BinaryOperation::Add && sum.operands[1] == id) view.bias = sum.operands[0];
                else rebase = false;
            }
            if (!invariant(loop, base) ||
                !dominators.dominates(*users.definition_block(view.address), back.predecessor)) rebase = false;
        }
        // Score distinct extensions once. The wide update replaces the
        // narrow one. Charge additional registers only for invariants that
        // are still needed at their original width.
        unsigned paid = 0;
        for (const auto cast : exact) {
            // An address or a sum may take the extension along.
            unsigned price = 0;
            for (const auto& use : users.uses(cast)) {
                if (!use.user || !loop.blocks.contains(use.block.value)) continue;
                const auto& user = function.values[use.user->value];
                const auto element = user.kind == ValueKind::IndexedAddress || user.kind == ValueKind::IndexedLoad
                    ? hir_module.type(function.values[user.operands[0].value].type).pointee : std::nullopt;
                const auto bytes = element ? storage_size(hir_module, *element, target)
                                           : std::uint64_t{user.kind == ValueKind::Binary && user.binary == BinaryOperation::Add};
                price = std::max(price, subtarget.integer_operation_instructions(
                    CostedIntegerOperation::SignExtend, {32, true, {}, true, bytes}).value_or(0));
            }
            paid += price;
        }
        for (const auto& [source, price] : extensions) paid += price;
        const auto calls = loop_call_abis(function, hir_module, target, loop.blocks);
        if (!paid && (extensions.size() < 2 || (bases.size() < 2 && calls.empty()))) return false;
        std::unordered_set<std::uint32_t> setup;
        for (const auto input : inputs)
            if (!integer_constant(input)) setup.insert(input.value);
        const auto passes = fixed ? static_cast<std::uint64_t>(*end) : 4U;
        unsigned extra = 0;
        for (const auto input : setup) {
            if (std::ranges::any_of(users.uses(ValueId{input}), [&](const ValueUse& use) {
                    return !use.user || (use.user != test &&
                        std::ranges::find(terms, *use.user) == terms.end());
                })) ++extra;
        }
        // A second copy costs nothing while the loop has registers left.
        if (extra != 0) {
            const RegisterBudget budget(function, hir_module, subtarget, options);
            if (budget.modeled()) {
                const auto [peak, across] = loop_pressure(function, budget, block_liveness(function), loop.blocks);
                if (peak[0] + extra <= budget.capacity()[0] &&
                    (calls.empty() || across[0] + extra <= budget.capacity(calls)[0])) extra = 0;
            }
        }
        // Keep the narrow test when addressing absorbs its extension.
        // Rebasing eliminates the second update and each distinct bias
        // addition, but forms starts and a final live-out on entry.
        const auto wide_cost = setup.size() + !integer_constant(*start) + passes * extra;
        const auto biased = static_cast<unsigned>(std::ranges::count_if(views,
            [](const View& view) { return view.bias.has_value(); }));
        const auto shared_cost = lag ? biased + 1U : views.size() + 2 + (origin && !integer_constant(*origin));
        const auto shared_gain = passes * (extensions.size() - extensions.contains(id.value));
        if (rebase && (shared_cost >= shared_gain || (lag && (!biased || !extensions.contains(id.value)))))
            rebase = false;
        const bool widen = paid && (passes * paid > wide_cost || (rebase && lag));
        if (!rebase && (!widen || other)) return false;
        // The wide phi replaces one word phi. With rebasing each biased
        // stream needs a start, but the partner's update goes away.
        if (rebase) extra = biased - other.has_value();
        // A distance consumed by the entry address replaces the
        // per-iteration difference. It need not survive a call made
        // only by a different loop in the same outer region.
        if (!fits_calls(loop, extra, !(rebase && lag))) return false;

        auto& header = function.blocks[loop.header.value].values;
        const auto emit = [&](ManagedValue value, BlockId block, std::optional<ValueId> before = {}) {
            value.location.moved = block == loop.preheader;
            const auto result = append(std::move(value));
            auto& values = function.blocks[block.value].values;
            values.insert(before ? std::ranges::find(values, *before) : values.end(), result);
            return result;
        };
        std::unordered_map<std::uint32_t, ValueId> lifted;
        const auto extend = [&](ValueId input) {
            if (lifted.contains(input.value)) return lifted.at(input.value);
            auto cast = make_cast(function, hir_module, wide, CastOperation::SignExtend, input);
            cast.location = phi.location;
            const auto result = emit(std::move(cast), loop.preheader);
            lifted.emplace(input.value, result);
            return result;
        };
        if (widen) {
            auto counter = phi;
            counter.type = wide;
            const auto first = extend(*start);
            const auto stride = extend(update.operands[1]);
            const auto index = emit(std::move(counter), loop.header, id);
            // The test reads the low half. A constant costs nothing at full
            // width, where the flags of the update can decide the test.
            if (integer_constant(limit)) {
                const auto bound = extend(limit);
                function.values[test->value].operands = {index, bound};
            }
            auto increment = update;
            increment.type = wide;
            increment.operands = {index, stride};
            const auto next = emit(std::move(increment), *definition_blocks[back.value.value], back.value);
            function.values[index.value].incoming = {{loop.preheader, first}, {back.predecessor, next}};
            lifted.emplace(id.value, index);
            lifted.emplace(back.value.value, next);
        } else {
            auto cast = make_cast(function, hir_module, wide, CastOperation::SignExtend, id);
            cast.location = phi.location;
            const auto first = *std::ranges::find_if(header, [&](ValueId v) {
                return function.values[v.value].kind != ValueKind::Phi;
            });
            const auto index = emit(std::move(cast), loop.header, first);
            lifted.emplace(id.value, index);
        }
        if (rebase) {
            std::optional<ValueId> displacement;
            if (lag) {
                // Negate in pointer width, including a distance of INT_MIN.
                ManagedValue zero;
                zero.type = wide;
                zero.location = phi.location;
                make_integer_constant(zero, UInt128{});
                auto negative = update;
                negative.type = wide;
                negative.binary = BinaryOperation::Subtract;
                negative.operands = {emit(std::move(zero), loop.preheader), extend(*start)};
                displacement = emit(std::move(negative), loop.preheader);
            }
            for (const auto& view : views) {
                if (view.bias) {
                    ManagedValue base;
                    base.location = phi.location;
                    base.operands = function.values[view.address.value].operands;
                    base.kind = ValueKind::IndexedAddress;
                    base.type = function.values[base.operands[0].value].type;
                    base.operands[1] = displacement ? *displacement : extend(*view.bias);
                    const auto start_address = emit(std::move(base), loop.preheader);
                    function.values[view.address.value].operands[0] = start_address;
                }
                function.values[view.address.value].operands[1] = lifted.at(id.value);
            }
        }
        if (rebase && other) {
            // The sum is exact on exit. Form it wide so speculating it
            // cannot overflow if execution stops before the last update.
            const auto initial = extend(*origin);
            const auto distance = extend(limit);
            auto finish = update;
            finish.type = wide;
            finish.operands = {initial, distance};
            const auto end_index = emit(std::move(finish), loop.preheader);
            auto low = make_cast(function, hir_module, phi.type, CastOperation::Truncate, end_index);
            low.location = phi.location;
            const auto result = emit(std::move(low), loop.preheader);
            replace_value_uses(function, *other, result);
        } else if (!rebase) {
            for (std::size_t i = 1; i < terms.size(); ++i) {
                const auto term = terms[i];
                if (lifted.contains(term.value)) continue;
                auto op = function.values[term.value];
                op.type = wide;
                for (auto& operand : op.operands) operand = extend(operand);
                if (op.binary == BinaryOperation::Multiply) {
                    const auto factor = integer_constant(inputs[i - 1]);
                    if (factor && *factor > 1 && std::has_single_bit(static_cast<std::uint64_t>(*factor))) {
                        auto shift = op;
                        make_integer_constant(shift, UInt128{
                            static_cast<std::uint64_t>(std::countr_zero(static_cast<std::uint64_t>(*factor)))});
                        const auto count = emit(std::move(shift), loop.preheader);
                        op.binary = BinaryOperation::ShiftLeft;
                        if (function.values[term.value].operands[0] == inputs[i - 1])
                            std::swap(op.operands[0], op.operands[1]);
                        op.operands[1] = count;
                    }
                }
                const auto result = emit(std::move(op), *definition_blocks[term.value], term);
                lifted.emplace(term.value, result);
            }
            for (const auto& view : views) {
                const auto source = function.values[view.cast.value].operands[0];
                function.values[view.address.value].operands[1] = lifted.at(source.value);
            }
        }
        if (widen) {
            for (const auto cast : exact) replace_value_uses(function, cast, lifted.at(id.value));
            auto low = make_cast(function, hir_module, phi.type, CastOperation::Truncate, lifted.at(id.value));
            low.location = phi.location;
            const auto first = *std::ranges::find_if(header, [&](ValueId v) {
                return function.values[v.value].kind != ValueKind::Phi;
            });
            const auto result = emit(std::move(low), loop.header, first);
            replace_value_uses(function, id, result);
        }
        definition_blocks = value_definition_blocks(function);
        return true;
    };
    // A reloaded bound or a latch test need not prove a trip count.
    // The signed step itself cannot wrap. Carry its sign-extended value
    // and leave the comparison and any live-outs in the original width.
    const auto widen_signed_index = [&](const CanonicalLoop& loop, ValueId id,
                                        const IndexInduction& induction) {
        const auto& phi = function.values[id.value];
        const auto& update = function.values[induction.update.value];
        const auto wide = *hir_module.builtin(BuiltinType::Iptr);
        if (type_bits(hir_module, phi.type) != 32 || update.kind != ValueKind::Binary ||
            update.type != phi.type || update.operands[0] != id ||
            function.values[update.operands[1].value].type != phi.type ||
            !invariant(loop, update.operands[1]) || !definition_blocks[induction.update.value] ||
            subtarget.integer_operation_instructions(CostedIntegerOperation::Add,
                {64, true, static_cast<std::uint64_t>(induction.step), true}) != 1)
            return false;
        const UseLists users(function);
        std::vector<ValueId> views;
        bool paid = false;
        for (const auto& use : users.uses(id)) {
            if (!use.user || use.kind != UseKind::Operand) continue;
            const auto& view = function.values[use.user->value];
            if (view.kind != ValueKind::Cast || view.cast != CastOperation::SignExtend ||
                view.type != wide) continue;
            views.push_back(view.id);
            for (const auto& read : users.uses(view.id)) {
                if (!read.user || read.index != 1 || read.kind != UseKind::Operand ||
                    !loop.blocks.contains(read.block.value) ||
                    !dominators.dominates(read.block, induction.latch)) continue;
                const auto& address = function.values[read.user->value];
                if (address.kind != ValueKind::IndexedAddress && address.kind != ValueKind::IndexedLoad)
                    continue;
                const auto element = hir_module.type(function.values[address.operands[0].value].type).pointee;
                if (element && subtarget.integer_operation_instructions(CostedIntegerOperation::SignExtend,
                        {32, true, {}, true, storage_size(hir_module, *element, target)})) paid = true;
            }
        }
        if (!paid) return false;

        auto counter = phi;
        auto step = update;
        const auto extend = [&](ValueId input) {
            auto cast = make_cast(function, hir_module, wide, CastOperation::SignExtend, input);
            cast.location = counter.location;
            const auto result = append(std::move(cast));
            function.blocks[loop.preheader.value].values.push_back(result);
            return result;
        };
        const auto initial = extend(induction.initial);
        const auto delta = extend(step.operands[1]);
        counter.type = wide;
        const auto index = append(std::move(counter));
        step.type = wide;
        step.operands = {index, delta};
        const auto next = append(std::move(step));
        function.values[index.value].incoming = {{loop.preheader, initial}, {induction.latch, next}};
        auto& header = function.blocks[loop.header.value].values;
        std::ranges::replace(header, id, index);
        header.insert(std::ranges::find_if(header, [&](ValueId v) {
            return function.values[v.value].kind != ValueKind::Phi;
        }), id);
        auto& body = function.blocks[definition_blocks[induction.update.value]->value].values;
        body.insert(std::ranges::find(body, induction.update), next);
        for (const auto& [word, full] : {std::pair{id, index}, std::pair{induction.update, next}}) {
            auto& low = function.values[word.value];
            low.kind = ValueKind::Cast;
            low.cast = CastOperation::Truncate;
            low.incoming.clear();
            low.operands = {full};
        }
        for (const auto view : views) replace_value_uses(function, view, index);
        definition_blocks = value_definition_blocks(function);
        return true;
    };
    struct ExitIndex {
        ValueId index;
        ValueId bound;
        BlockId exit;
    };
    std::vector<ExitIndex> exit_indices;
    // A bounded induction that reaches its bound exactly equals that bound
    // after its header exit. Record this before any exit becomes a pointer
    // comparison; later loops can use the fact when pricing their setup.
    for (const auto& loop : forest.canonical_loops()) {
        for (const auto id : function.blocks[loop.header.value].values) {
            const auto induction = index_induction(loop, id);
            if (!induction) continue;
            const auto bound = bounded_index(loop, id, induction->initial, induction->step);
            if (!bound) continue;
            const auto start = integer_constant(induction->initial);
            const auto end = integer_constant(bound->bound);
            const bool ordered = (start && end &&
                (induction->step > 0 ? *start <= *end : *start >= *end)) ||
                (unsigned_integer_type(hir_module, function.values[id.value].type) &&
                 (induction->step > 0 ? start == 0 : end == 0));
            if (ordered) exit_indices.push_back({id, bound->bound,
                function.blocks[loop.header.value].terminator.successors[1]});
        }
    }

    for (auto& loop : loops) {
        if (loop.header.value >= function.blocks.size() ||
            loop.preheader.value >= function.blocks.size()) {
            continue;
        }
        const bool single_exit = std::all_of(
            loop.blocks.begin(), loop.blocks.end(), [&](std::uint32_t id) {
                const auto& successors = function.blocks[id].terminator.successors;
                return id == loop.header.value ||
                    std::all_of(successors.begin(), successors.end(), [&](BlockId next) {
                        return loop.blocks.contains(next.value);
                    });
            });
        if (select_index(loop, single_exit)) {
            changed = widened_indices = true;
            continue;
        }
        // A loop entered only when its first test passes needs no endpoint
        // that keeps a loop that does not run from running.
        const bool edge_entry = function.blocks[loop.preheader.value].terminator.kind != TerminatorKind::Branch;
        auto entry = loop.preheader;
        const auto loop_test = function.blocks[loop.header.value].terminator;
        const bool entered = loop_test.kind == TerminatorKind::ConditionalBranch &&
            loop_test.value && loop_test.successors.size() == 2 &&
            loop.blocks.contains(loop_test.successors[0].value) !=
                loop.blocks.contains(loop_test.successors[1].value) &&
            first_test_continues(function, hir_module, dominators, loop.preheader,
                                 loop.header, *loop_test.value,
                                 !loop.blocks.contains(loop_test.successors[0].value));
        const auto header_values =
            function.blocks[loop.header.value].values;
        std::optional<std::vector<BlockId>> exit_blocks;
        for (const auto index_phi_id : header_values) {
            if (index_phi_id.value >= function.values.size()) continue;
            const auto& index_phi = function.values[index_phi_id.value];
            if (index_phi.kind != ValueKind::Phi ||
                !integer_type(hir_module, index_phi.type) ||
                index_phi.incoming.size() != 2) {
                continue;
            }
            const auto induction = index_induction(loop, index_phi_id);
            if (!induction) continue;
            const auto initial_id = induction->initial;
            const auto update_id = induction->update;
            const auto latch = induction->latch;
            const auto step_elements = induction->step;
            const auto update_location = function.values[update_id.value].location;
            const auto index_type = index_phi.type;
            const auto index_bits = type_bits(hir_module, index_type);
            // A grouped loop can test its updated index in the same block.
            // Unit-step loops keep the ordinary header-bound analysis.
            const auto latch_update = latch == loop.header && std::abs(step_elements) > 1
                ? std::optional{update_id} : std::nullopt;
            const auto bounds = bounded_index(loop, index_phi_id, initial_id,
                                               step_elements, latch_update);
            const bool tests_update = bounds && bounds->tests_update;
            // A wider addition followed by narrowing can wrap even when
            // the addition itself does not overflow.
            const bool narrow = index_bits < hir_module.address_bits &&
                (options.wrapv || !signed_type(hir_module, index_type) ||
                 function.values[update_id.value].kind == ValueKind::Cast);
            if (narrow && !bounds) continue;
            if (!bounds && !narrow && hir_module.address_bits == 64 &&
                options.optimize_for == OptimizationGoal::Speed && options.combine_addresses &&
                options.machine_combine && widen_signed_index(loop, index_phi_id, *induction)) {
                changed = widened_indices = true;
                continue;
            }
            const bool original = integer_constant(initial_id) == 0 && step_elements > 0;
            const auto address_index_type = index_bits == hir_module.address_bits
                ? index_type : *hir_module.builtin(BuiltinType::Iptr);
            const auto index_location = index_phi.location;
            const auto start = integer_constant(initial_id);
            const auto end = bounds ? integer_constant(bounds->bound) : std::nullopt;
            bool guaranteed_entry = entered || (start && end &&
                (step_elements > 0 ? *start < *end : *start > *end));
            // An ordering test also stops a loop that starts past its bound.
            // Unequal addresses would not.
            const auto may_pass_bound = [&] {
                return bounds && !guaranteed_entry && bounds->comparison != BinaryOperation::NotEqual &&
                       !(unsigned_integer_type(hir_module, index_type) && (step_elements > 0 ? start == 0 : end == 0));
            };
            // No address ends a loop whose passes a register counts.
            const bool counted = target.cost_model.count_register &&
                loop_call_abis(function, hir_module, target, loop.blocks).empty();
            // A branch around an empty loop costs no more than the test that
            // rotation repeats there, and skips the setup.
            const bool guards_entry = !edge_entry && bounds && !tests_update && single_exit &&
                options.tree_loop_rotate && options.optimize_for == OptimizationGoal::Speed;
            // For an unsigned zero-to-bound walk, bound - 1 - i traverses
            // exactly the same index range in reverse. Use the one-past
            // address as its start so even the last update is in bounds.
            std::optional<ValueId> reverse_length;
            if (options.optimize_for == OptimizationGoal::Speed &&
                options.risc_cisc_balance <= 50 && !target.cost_model.indexed_address && !edge_entry && single_exit &&
                bounds && !end && original && index_bits == hir_module.address_bits &&
                unsigned_integer_type(hir_module, index_type)) {
                if (step_elements == 1) {
                    reverse_length = bounds->bound;
                } else if (std::has_single_bit(static_cast<std::uint64_t>(step_elements))) {
                    // A grouped loop rounds its trip count down to a multiple
                    // of its step, but still indexes from the original length.
                    const auto& rounded = function.values[bounds->bound.value];
                    if (rounded.kind == ValueKind::Binary &&
                        rounded.binary == BinaryOperation::BitAnd &&
                        rounded.operands.size() == 2) {
                        const auto mask = mask_to(negate(UInt128{
                            static_cast<std::uint64_t>(step_elements)}), index_bits);
                        for (unsigned side = 0; side < 2; ++side) {
                            if (folded_integer_constant(function, hir_module,
                                                        rounded.operands[side]) == mask) {
                                reverse_length = rounded.operands[1U - side];
                                break;
                            }
                        }
                    }
                }
            }
            const bool reverse_ends_at_base =
                reverse_length && *reverse_length == bounds->bound;
            // A unit walk biased to i starts at the base when i is zero.
            // Otherwise the first access to i - 1 witnesses that address.
            const auto base_on_empty_walk = [&](const Group& group) {
                return (group.reflected && reverse_ends_at_base) ||
                    (step_elements < 0 && end == 0 && !group.origin &&
                     group.anchor == 0 && group.scale > 0 &&
                     unsigned_integer_type(hir_module, index_type));
            };
            const bool base_endpoint = !single_exit && step_elements == -1 &&
                end == 0 && unsigned_integer_type(hir_module, index_type);
            const auto exact_affine = [&](const Affine& affine, hir::TypeId type) {
                const auto bits = type_bits(hir_module, type);
                // The body range excludes the index on a failed header
                // test. A header witness must also be exact on that visit.
                if (!bounds || edge_entry || !single_exit || affine.bound_scale != 0 ||
                    bits == 0 || bits >= 64 || index_bits >= 64) return false;
                const auto left = bounds->minimum * affine.scale + affine.offset;
                const auto right = bounds->maximum * affine.scale + affine.offset;
                const auto minimum = signed_type(hir_module, type)
                    ? -(std::int64_t{1} << (bits - 1U)) : 0;
                const auto maximum = (std::int64_t{1} << (bits -
                    (signed_type(hir_module, type) ? 1U : 0U))) - 1;
                return std::min(left, right) >= minimum && std::max(left, right) <= maximum;
            };

            // A signed expression in the counter's own type cannot
            // wrap on a defined execution. Stop at any change of domain.
            const auto exact_signed = [&](ValueId id, unsigned depth, auto& self) -> bool {
                if (id == index_phi_id) return true;
                const auto& op = function.values[id.value];
                if (op.type != index_type || depth == 0) return false;
                if (op.kind == ValueKind::ConstantInteger) return true;
                return op.kind == ValueKind::Binary &&
                    self(op.operands[0], depth - 1, self) &&
                    self(op.operands[1], depth - 1, self);
            };
            // The index's affine form, through same-width views, its own
            // conversion to an address index, sums, differences, and
            // products and shifts by constants, each of which wraps like an
            // address or, signed without -fwrapv, does not overflow; for a
            // bounded index, narrower arithmetic and extensions must preserve
            // the affine expression over its proven range.
            const auto affine_offset = [&](ValueId candidate, bool use_body_bounds = true) {
                constexpr std::int64_t limit = 1U << 15;
                bool reflect = reverse_length.has_value();
                std::unordered_map<std::uint32_t, std::optional<Affine>> known;
                std::function<std::optional<Affine>(ValueId)> derive =
                    [&](ValueId id) -> std::optional<Affine> {
                    if (id == index_phi_id) return Affine{1, 0};
                    if (reflect && id == *reverse_length) return Affine{0, 0, 1};
                    if (id.value >= function.values.size()) return std::nullopt;
                    if (const auto found = known.find(id.value);
                        found != known.end()) {
                        return found->second;
                    }
                    known.emplace(id.value, std::nullopt);
                    const auto& value = function.values[id.value];
                    std::optional<Affine> result;
                    if (value.kind == ValueKind::ConstantInteger) {
                        if (const auto constant = signed_constant(id);
                            constant && *constant > -limit && *constant < limit) {
                            result = Affine{0, *constant};
                        }
                    } else if (value.kind == ValueKind::Cast &&
                               value.operands.size() == 1) {
                        const auto source = value.operands[0];
                        const auto from_type = function.values[source.value].type;
                        const auto from = type_bits(hir_module, from_type);
                        const auto to = type_bits(hir_module, value.type);
                        const auto term = derive(source);
                        const bool same_width = value.cast == CastOperation::Reinterpret && from == to;
                        const bool address_truncation = value.cast == CastOperation::Truncate &&
                                                        to == hir_module.address_bits;
                        const bool extension = value.cast == CastOperation::SignExtend ||
                                               value.cast == CastOperation::ZeroExtend;
                        const bool signed_extension = value.cast == CastOperation::SignExtend;
                        const bool extends_index = source == index_phi_id && from == index_bits &&
                            signed_extension == signed_type(hir_module, index_type);
                        // A view with a different sign cannot change the
                        // meaning of the subsequent widening.
                        const bool preserves_sign = signed_extension == signed_type(hir_module, from_type);
                        if (term && (same_width || address_truncation ||
                            (extension && preserves_sign &&
                             (extends_index || (signed_extension && price_signed_offsets(index_type) &&
                                                exact_signed(source, 6, exact_signed)) ||
                              (use_body_bounds && exact_affine(*term, from_type)))))) result = term;
                    } else if (value.kind == ValueKind::Binary &&
                               value.operands.size() == 2) {
                        const auto left = derive(value.operands[0]);
                        const auto right = left ? derive(value.operands[1]) : std::nullopt;
                        if (left && right) {
                            const bool origin = left->origin || right->origin;
                            switch (value.binary) {
                            case BinaryOperation::Add:
                                if (left->origin && right->origin) break;
                                result = Affine{left->scale + right->scale,
                                                left->offset + right->offset,
                                                left->bound_scale + right->bound_scale,
                                                left->origin ? left->origin : right->origin,
                                                left->subtract_origin || right->subtract_origin};
                                break;
                            case BinaryOperation::Subtract:
                                if (right->origin && (left->origin || right->origin != initial_id))
                                    break;
                                result = Affine{left->scale - right->scale,
                                                left->offset - right->offset,
                                                left->bound_scale - right->bound_scale,
                                                left->origin ? left->origin : right->origin,
                                                right->origin ? !right->subtract_origin : left->subtract_origin};
                                break;
                            case BinaryOperation::Multiply:
                                if (!origin && left->bound_scale == 0 && right->bound_scale == 0 &&
                                    (left->scale == 0 || right->scale == 0)) {
                                    const auto& term = left->scale == 0 ? *right : *left;
                                    const auto factor = left->scale == 0
                                        ? left->offset : right->offset;
                                    result = Affine{term.scale * factor, term.offset * factor};
                                }
                                break;
                            case BinaryOperation::ShiftLeft:
                                if (!origin && left->bound_scale == 0 && right->bound_scale == 0 &&
                                    right->scale == 0 && right->offset >= 0 && right->offset < 15) {
                                    const auto factor = std::int64_t{1} << right->offset;
                                    result = Affine{left->scale * factor, left->offset * factor};
                                }
                                break;
                            default: break;
                            }
                        }
                        if (result && type_bits(hir_module, value.type) <
                                          hir_module.address_bits &&
                            (options.wrapv || !signed_type(hir_module, value.type)) &&
                            !(use_body_bounds && exact_affine(*result, value.type))) result.reset();
                    }
                    if (result && (result->scale <= -limit || result->scale >= limit ||
                                   result->offset <= -limit || result->offset >= limit ||
                                   result->bound_scale < -1 || result->bound_scale > 1)) {
                        result.reset();
                    }
                    if (!result && integer_type(hir_module, value.type) &&
                        type_bits(hir_module, value.type) == hir_module.address_bits &&
                        id.value < definition_blocks.size() && definition_blocks[id.value] &&
                        dominators.dominates(*definition_blocks[id.value], loop.preheader)) {
                        result = Affine{0, 0, 0, id};
                    }
                    known[id.value] = result;
                    return result;
                };
                while (true) {
                    auto result = derive(candidate);
                    if (result && (result->scale == 0 ||
                        (result->bound_scale != 0 &&
                         (!use_body_bounds || result->bound_scale != 1 || result->origin ||
                          result->scale != -1 || result->offset < -step_elements ||
                          result->offset >= 0)))) result.reset();
                    if (result || !reflect) return result;
                    // The bound can also be an ordinary origin.
                    reflect = false;
                    known.clear();
                }
            };

            struct IndexOffset {
                ValueId extension;
                ValueId source;
                BlockId block;
                std::int64_t offset;
            };
            std::vector<IndexOffset> index_offsets;
            const auto indexed_displacement = target.cost_model.indexed_displacement;
            // A secondary cursor can advance by different constants on
            // different paths. Bound even the final header visit by the
            // largest step times the controlling induction's trip count.
            std::unordered_map<std::uint32_t, std::int64_t> cursor_room;
            if (indexed_displacement && options.combine_addresses && options.tree_slsr &&
                options.optimize_for == OptimizationGoal::Speed && bounds && original &&
                end && *end > 0 && *end % step_elements == 0 && narrow && !tests_update &&
                unsigned_integer_type(hir_module, index_type)) {
                const auto trips = *end / step_elements;
                for (const auto cursor : header_values) {
                    const auto& phi = function.values[cursor.value];
                    if (phi.kind != ValueKind::Phi || phi.incoming.size() != 2 ||
                        !unsigned_integer_type(hir_module, phi.type)) continue;
                    const auto bits = type_bits(hir_module, phi.type);
                    if (!bits || bits > 32 || bits >= hir_module.address_bits) continue;
                    const auto initial = phi_value_from(phi, loop.preheader);
                    const auto carried = phi_value_from(phi, latch);
                    if (!initial || !carried) continue;
                    const auto start_cursor = integer_constant(*initial);
                    const auto& update = function.values[carried->value];
                    const auto join = definition_blocks[carried->value];
                    if (!start_cursor || update.kind != ValueKind::Phi || update.incoming.empty() ||
                        !join || *join == loop.header || !loop.blocks.contains(join->value)) continue;
                    std::int64_t largest = 0;
                    for (const auto& incoming : update.incoming) {
                        if (incoming.value == cursor) continue;
                        const auto& sum = function.values[incoming.value.value];
                        if (sum.kind != ValueKind::Binary || sum.binary != BinaryOperation::Add ||
                            sum.type != phi.type || sum.operands[0] != cursor) {
                            largest = -1;
                            break;
                        }
                        const auto step = integer_constant(sum.operands[1]);
                        if (!step || *step < 0) {
                            largest = -1;
                            break;
                        }
                        largest = std::max(largest, *step);
                    }
                    const auto room = (std::int64_t{1} << bits) - 1 - *start_cursor;
                    if (largest > 0 && trips <= room / largest)
                        cursor_room.emplace(cursor.value, room - largest * trips);
                }
            }
            const auto fold_cursor = [&](ValueId index, hir::TypeId element) {
                const auto& extend = function.values[index.value];
                const auto definition = definition_blocks[index.value];
                if (extend.kind != ValueKind::Cast || extend.cast != CastOperation::ZeroExtend ||
                    type_bits(hir_module, extend.type) != hir_module.address_bits ||
                    !definition || !loop.blocks.contains(definition->value)) return;
                const auto& sum = function.values[extend.operands.front().value];
                if (sum.kind != ValueKind::Binary || sum.binary != BinaryOperation::Add) return;
                const auto source = sum.operands.front();
                const auto room = cursor_room.find(source.value);
                if (room == cursor_room.end() || sum.type != function.values[source.value].type) return;
                const auto delta = integer_constant(sum.operands.back());
                if (!delta || *delta <= 0 || *delta > room->second) return;
                const auto scale = storage_size(hir_module, element, target);
                if (scale && scale <= 8 && indexed_displacement(scale, *delta * static_cast<std::int64_t>(scale)))
                    index_offsets.push_back({index, source, *definition, *delta});
            };
            std::vector<Group> groups;
            for (const auto raw_block : loop.blocks) {
                if (raw_block >= function.blocks.size()) continue;
                const auto block_id = BlockId{raw_block};
                const auto values = function.blocks[raw_block].values;
                for (const auto id : values) {
                    if (id.value >= function.values.size()) continue;
                    const auto& load = function.values[id.value];
                    std::optional<ValueId> base;
                    std::optional<ValueId> index;
                    auto address_id = id;
                    // An access to a member of a record element, or to an
                    // element of an array element, reaches the element's
                    // address through reinterpretations and offsets that
                    // the loop does not change. The element's address takes
                    // the recurrence and the offsets stay with the access.
                    bool member = false;
                    // A store shares the recurrence with the loads of its
                    // element; its address is replaced like theirs.
                    const bool store = load.kind == ValueKind::PointerStore &&
                                       load.operands.size() == 2;
                    const bool subscripted = load.kind == ValueKind::IndexedLoad && load.operands.size() == 2;
                    member = subscripted && invariant(loop, load.operands[1]);
                    if (subscripted && !member) {
                        base = load.operands[0];
                        index = load.operands[1];
                    } else if ((subscripted || store || (load.kind == ValueKind::PointerLoad &&
                                          load.operands.size() == 1)) &&
                               load.operands.front().value <
                                   function.values.size()) {
                        address_id = load.operands.front();
                        while (true) {
                            const auto& address =
                                function.values[address_id.value];
                            const bool view =
                                address.kind == ValueKind::Cast &&
                                address.cast == CastOperation::Reinterpret &&
                                address.operands.size() == 1 &&
                                pointer_type(hir_module, address.type) &&
                                pointer_type(
                                    hir_module,
                                    function.values[address.operands[0].value]
                                        .type);
                            const bool offset =
                                address.kind == ValueKind::IndexedAddress &&
                                address.operands.size() == 2 &&
                                invariant(loop, address.operands[1]);
                            if (!view && !offset) break;
                            address_id = address.operands[0];
                            member = true;
                        }
                        const auto& address = function.values[address_id.value];
                        if (address.kind == ValueKind::IndexedAddress &&
                            address.operands.size() == 2) {
                            base = address.operands[0];
                            index = address.operands[1];
                        }
                    }
                    if (!base || !index) continue;
                    if (!cursor_room.empty() && !member)
                        fold_cursor(*index, store ? function.values[load.operands[1].value].type : load.type);
                    const auto affine = affine_offset(*index);
                    if (!affine) continue;
                    const auto* offset = &affine->offset;
                    if (!formed_before(loop, *base)) continue;
                    if (addresses_result_slot(*base)) continue;
                    const auto& base_value = function.values[base->value];
                    const auto& pointer = hir_module.type(base_value.type);
                    if (pointer.kind != hir::Type::Kind::Pointer ||
                        !pointer.pointee) {
                        continue;
                    }
                    const auto pointee_size =
                        storage_size(hir_module, *pointer.pointee, target);
                    const auto element_size =
                        member ? pointee_size
                               : storage_size(
                                     hir_module,
                                     store ? function.values[load.operands[1]
                                                                 .value]
                                                 .type
                                           : load.type,
                                     target);
                    constexpr auto displacement_limit = static_cast<std::uint64_t>(
                        std::numeric_limits<std::int16_t>::max());
                    // A member's element address has the base's pointee; the
                    // base may be a const view of that pointer.
                    if ((member && hir_module.type(function.values[address_id.value].type)
                                           .pointee != pointer.pointee) ||
                        element_size == 0 || element_size != pointee_size ||
                        static_cast<std::uint64_t>(std::abs(*offset)) >
                            displacement_limit / element_size ||
                        static_cast<std::uint64_t>(std::abs(step_elements * affine->scale)) >
                            displacement_limit / element_size) {
                        continue;
                    }
                    if (indexed_displacement && options.combine_addresses &&
                        options.tree_slsr && narrow && affine->scale == 1 && !affine->origin &&
                        *offset != 0 && indexed_displacement(
                            element_size, *offset * static_cast<std::int64_t>(element_size))) {
                        const auto& extension = function.values[index->value];
                        const auto definition = definition_blocks[index->value];
                        // The next index stays live anyway where the header
                        // forms it, and the old one dies at the test.
                        const bool formed = latch != loop.header && definition_blocks[update_id.value] == loop.header &&
                            extension.operands.size() == 1 && extension.operands.front() == update_id;
                        // When the latch tests the updated counter, even the
                        // last visit to the header uses the proven body range.
                        if (!formed && extension.kind == ValueKind::Cast &&
                            extension.cast == CastOperation::ZeroExtend &&
                            unsigned_integer_type(hir_module, index_type) &&
                            exact_affine(*affine,
                                function.values[extension.operands.front().value].type) &&
                            definition && (*definition != loop.header ||
                                (tests_update && options.optimize_for == OptimizationGoal::Speed)) &&
                            loop.blocks.contains(definition->value)) {
                            index_offsets.push_back({*index, index_phi_id, *definition, *offset});
                        }
                    }
                    auto group = std::find_if(
                        groups.begin(), groups.end(),
                        [&](const Group& candidate) {
                            return candidate.base == *base &&
                                   candidate.element_size == element_size &&
                                   candidate.scale == affine->scale &&
                                   candidate.origin == affine->origin &&
                                   candidate.subtract_origin == affine->subtract_origin &&
                                   candidate.reflected == (affine->bound_scale != 0);
                        });
                    if (group == groups.end()) {
                        groups.push_back({*base, base_value.type,
                                          address_index_type, element_size,
                                          affine->scale, {}, 0, false, {}, *base,
                                          affine->bound_scale != 0, affine->origin,
                                          affine->subtract_origin});
                        group = std::prev(groups.end());
                    }
                    group->accesses.push_back(
                        {id, block_id, *offset, address_id, member});
                }
            }

            // Keep a single extended induction index when each offset fits
            // both the original counter width and the target's addressing mode.
            for (const auto& offset : index_offsets) {
                const auto& value = function.values[offset.extension.value];
                if (value.kind != ValueKind::Cast) continue;
                ManagedValue extended = value;
                extended.operands = {offset.source};
                ManagedValue constant;
                constant.type = value.type;
                constant.location = value.location;
                constant.inline_site = value.inline_site;
                make_integer_constant(constant, UInt128{static_cast<std::uint64_t>(offset.offset)});
                const auto base = append(std::move(extended));
                const auto delta = append(std::move(constant));
                auto& addition = function.values[offset.extension.value];
                addition.kind = ValueKind::Binary;
                addition.binary = BinaryOperation::Add;
                addition.operands = {base, delta};
                auto& values = function.blocks[offset.block.value].values;
                values.insert(std::ranges::find(values, offset.extension), {base, delta});
                definition_blocks.resize(function.values.size());
                definition_blocks[base.value] = offset.block;
                definition_blocks[delta.value] = offset.block;
                widened_indices = true;
                changed = true;
            }

            const auto formed_base = [&](const Group& group) {
                auto base = group.base;
                while (function.values[base.value].kind == ValueKind::Cast &&
                       function.values[base.value].cast == CastOperation::Reinterpret &&
                       function.values[base.value].operands.size() == 1) base = function.values[base.value].operands[0];
                const auto kind = function.values[base.value].kind;
                return kind == ValueKind::GlobalAddress || kind == ValueKind::SlotAddress;
            };
            // A free register index still needs an update. Try to replace
            // the whole walk when each memory stream can advance itself.
            // Across calls the old bases may need saved registers as well.
            const bool streams = bounds && single_exit && !tests_update && !counted && step_elements == 1 &&
                index_bits == hir_module.address_bits && options.optimize_for == OptimizationGoal::Speed &&
                target.cost_model.indexed_address && target.cost_model.address_writeback && groups.size() > 1 &&
                std::ranges::all_of(groups, [&](const Group& group) {
                    return group.scale > 0 && std::has_single_bit(group.element_size) &&
                        integer_type(hir_module, *hir_module.type(group.pointer_type).pointee);
                }) && loop_call_abis(function, hir_module, target, loop.blocks).empty();
            // A unit stream indexed by i - initial starts at its base.
            // On a split entry edge use the same guarded endpoint as
            // on a plain preheader, only for bounded single-exit loops.
            const bool relative = bounds && single_exit && !tests_update && step_elements == 1 &&
                options.optimize_for == OptimizationGoal::Speed && (!target.cost_model.indexed_address || streams) &&
                std::ranges::any_of(groups, [&](const Group& group) {
                    return group.subtract_origin && group.scale == 1;
                });
            std::erase_if(groups, [&](Group& group) {
                if (group.subtract_origin && (!relative || group.scale != 1)) return true;
                const auto delta = step_elements * group.scale;
                const bool always_read = std::ranges::any_of(group.accesses, [&](const Access& access) {
                    return dominators.dominates(access.block, latch);
                });
                group.needs_place = !always_read && !formed_base(group);
                if (!edge_entry && original && group.scale > 0 && !group.origin &&
                    std::ranges::all_of(group.accesses, [](const Access& access) { return access.element_offset >= 0; }))
                    return false;
                if ((edge_entry && !relative) || !bounds || !single_exit) {
                    // A header load witnesses the initial address and the next
                    // address on every backedge. With a bounded header test,
                    // its in-loop successor witnesses the first access after
                    // the test. Bias a descending walk there by one so its last
                    // update still points at an element the loop accessed.
                    // Few passes may run, too few to pay for a row's start.
                    if (std::abs(delta) != 1 || group.origin) return true;
                    for (const auto& access : group.accesses) {
                        const bool in_header = access.block == loop.header;
                        if (!in_header && (edge_entry || !bounds || access.block != loop_test.successors[0])) continue;
                        group.anchor = access.element_offset + (!in_header && delta < 0 ? 1 : 0);
                        group.header_access = in_header;
                        // Cancel a constant bias against the start index.
                        // An address already formed on entry needs no guard,
                        // including when the first index test fails.
                        if (group.scale == 1 && index_bits == hir_module.address_bits) {
                            auto first = initial_id;
                            const auto& initial = function.values[first.value];
                            if (group.anchor != 0 && initial.kind == ValueKind::Binary &&
                                initial.operands.size() == 2 &&
                                ((initial.binary == BinaryOperation::Subtract &&
                                  signed_constant(initial.operands[1]) == group.anchor) ||
                                 (initial.binary == BinaryOperation::Add &&
                                  signed_constant(initial.operands[1]) == -group.anchor))) {
                                first = initial.operands[0];
                            }
                            if (group.anchor == 0 || first != initial_id) {
                                for (const auto id : function.blocks[loop.preheader.value].values) {
                                    const auto& address = function.values[id.value];
                                    if (address.kind == ValueKind::IndexedAddress &&
                                        address.type == group.pointer_type && address.operands.size() == 2 &&
                                        address.operands[0] == group.base && address.operands[1] == first) {
                                        group.start_address = id;
                                        break;
                                    }
                                }
                            }
                        }
                        // A data-dependent exit gives no minimum number of
                        // accesses to repay a second copy of the entry test.
                        if (!in_header && !entered && !group.start_address &&
                            !base_on_empty_walk(group)) continue;
                        return std::any_of(group.accesses.begin(), group.accesses.end(),
                            [&](const Access& other) {
                                return static_cast<std::uint64_t>(std::abs(other.element_offset - group.anchor)) >
                                       32767U / group.element_size;
                            });
                    }
                    return true;
                }
                std::optional<std::int64_t> low;
                std::optional<std::int64_t> high;
                for (const auto& access : group.accesses) {
                    if (always_read && !dominators.dominates(access.block, latch)) continue;
                    low = low ? std::min(*low, access.element_offset) : access.element_offset;
                    high = high ? std::max(*high, access.element_offset) : access.element_offset;
                }
                if (group.reflected) {
                    // The top lane witnesses the one-past start. The other
                    // lanes stay in [0, length) and the last update is valid.
                    return *high != -1 ||
                        std::ranges::any_of(group.accesses, [&](const Access& access) {
                            return access.block == loop.header;
                        });
                }
                // Start where the first pass accesses, or one past it on the
                // way down. Addresses wrap as integers do and need to lie in
                // the object only where they access it, so the last update
                // may step out.
                group.anchor = delta < 0 ? *high + 1 : *low;
                return std::any_of(group.accesses.begin(), group.accesses.end(), [&](const Access& access) {
                    return static_cast<std::uint64_t>(std::abs(access.element_offset - group.anchor)) >
                           32767U / group.element_size;
                });
            });

            // A scaled index costs a shift and an add per access, a byte
            // index an add, unless the target's addressing absorbs them; an
            // element size that is no power of two adds a multiply per
            // distinct address, which no addressing absorbs. A recurrence
            // costs an add too, so where no addressing absorbs a byte
            // index, one access is worth a recurrence only when the index
            // then dies and the exit compares pointers, which the setup
            // check below credits.
            const auto risc_weight =
                100U - std::min(options.risc_cisc_balance, 100U);
            // A base-plus-index machine shifts for larger elements than it scales by.
            const auto shifts = [&](std::uint64_t bytes) {
                return options.optimize_for == OptimizationGoal::Speed && std::has_single_bit(bytes) &&
                       indexed_displacement && indexed_displacement(1, 0) && !indexed_displacement(bytes, 0);
            };
            const auto transfer_bytes = [&](const Access& access) {
                const auto& load = function.values[access.load.value];
                const auto type = load.kind == ValueKind::PointerStore
                    ? function.values[load.operands[1].value].type : load.type;
                return static_cast<unsigned>(storage_size(hir_module, type, target));
            };
            // An access may take no scaled index where others do, as A32's
            // halfwords, or where none does and the general price leaves a
            // tie, as in Thumb-1. Its address is an instruction of its own.
            const auto word_bytes = index_bits / 8;
            const bool unscaled = target.cost_model.indexed_address &&
                target.cost_model.indexed_address(subtarget, word_bytes, word_bytes);
            const auto separate_address = [&](const Group& group) {
                return target.cost_model.indexed_address && options.optimize_for == OptimizationGoal::Speed &&
                       index_bits == hir_module.address_bits && group.scale == 1 && !group.origin &&
                       std::has_single_bit(group.element_size) &&
                       (unscaled ? 2 * risc_weight * group.accesses.size() <= 100
                                 : !target.cost_model.indexed_address(subtarget, group.element_size, word_bytes)) &&
                       std::ranges::any_of(group.accesses, [&](const Access& access) {
                           return target.cost_model.indexed_address(subtarget, group.element_size,
                                                                    transfer_bytes(access)) != 0;
                       });
            };
            std::vector<bool> selected(groups.size());
            for (std::size_t index = 0; index < groups.size(); ++index) {
                const auto& group = groups[index];
                const auto address_cost = (group.element_size == 1 ? 1U : 2U) + (group.origin ? 1U : 0U);
                auto weight = static_cast<std::uint64_t>(
                                  group.accesses.size()) *
                              address_cost * risc_weight;
                const auto byte_scale = options.optimize_for == OptimizationGoal::Speed
                    ? group.element_size * static_cast<std::uint64_t>(std::abs(group.scale))
                    : group.element_size;
                if (shifts(byte_scale) || !std::has_single_bit(byte_scale)) {
                    std::unordered_set<std::uint32_t> addresses;
                    for (const auto& access : group.accesses) {
                        addresses.insert(access.address.value);
                    }
                    weight += addresses.size() * 100U *
                              (shifts(byte_scale) ? 1U : multiply_latency(byte_scale));
                }
                if (separate_address(group)) weight = std::max<std::uint64_t>(weight, 101U);
                selected[index] = weight > 100U ||
                    (weight == 100U && !target.cost_model.indexed_address);
            }
            const bool try_streams = streams && groups.size() > 1 && (!edge_entry || relative) &&
                std::ranges::find(selected, false) != selected.end();
            if (!try_streams && std::ranges::find(selected, true) == selected.end()) continue;
            // Price setup once per entry and savings once per pass. Bounds
            // on the distance, including a masked distance, limit how much
            // a short loop can repay.
            std::vector<std::pair<ValueId, ValueId>> equalities;
            for (const auto& exited : exit_indices) {
                if (function.blocks[exited.exit.value].predecessors.size() == 1 &&
                    dominators.dominates(exited.exit, loop.preheader)) {
                    equalities.emplace_back(exited.index, exited.bound);
                }
            }
            std::optional<std::uint64_t> likely_passes;
            if (bounds) {
                const auto distance = unsigned_difference_upper_bound(
                    function, hir_module, dominators,
                    step_elements > 0 ? bounds->bound : initial_id,
                    step_elements > 0 ? initial_id : bounds->bound, equalities);
                if (distance) {
                    const auto step = static_cast<std::uint64_t>(std::abs(step_elements));
                    likely_passes = *distance / step + (*distance % step != 0);
                    // A count that is only bounded may be any below the bound.
                    const auto fixed = [&](ValueId id) {
                        if (integer_constant(id)) return true;
                        const auto range = unsigned_bounds_on_entry(function, hir_module, dominators,
                                                                    loop.preheader, id);
                        return range && range->first == range->second;
                    };
                    if (!fixed(initial_id) || !fixed(bounds->bound))
                        likely_passes = *likely_passes / 2 + *likely_passes % 2;
                }
            }
            // A register offset may absorb the whole address. Starting at
            // the exact subscripts this pointer replaces, walk back only
            // through operations whose last use disappears with the group.
            // In particular, neither a bounds check's i+1 nor the counter
            // update pays for another step. Shared operations count once.
            // The new alternatives are for arithmetic done in the word
            // domain. Leave plain-index and address-width walks to the
            // existing pointer policy when no such alternative exists.
            const bool price_offsets = price_signed_offsets(index_type) &&
                std::ranges::any_of(groups, [&](const Group& group) {
                    return std::ranges::any_of(group.accesses, [&](const Access& access) {
                        const auto& address = function.values[access.address.value];
                        const auto& offset = function.values[address.operands[1].value];
                        return offset.kind == ValueKind::Cast && offset.cast == CastOperation::SignExtend &&
                               offset.operands[0] != index_phi_id;
                    });
                });
            std::optional<UseLists> offset_uses;
            // A pointer view can change the transfer width without
            // displacing the access (for example a two-lane store).
            const auto displaced = [&](const Access& access) {
                if (!access.member) return false;
                const auto& load = function.values[access.load.value];
                const auto& pointer = function.values[load.operands[0].value];
                return pointer.kind != ValueKind::Cast || pointer.operands[0] != access.address;
            };
            const auto offset_saving = [&](const Group& group) -> std::optional<unsigned> {
                if (!offset_uses) offset_uses.emplace(function);
                std::unordered_set<std::uint32_t> removed;
                std::vector<ValueId> pending;
                unsigned address_cost = 0;
                for (const auto& access : group.accesses) {
                    const auto bytes = transfer_bytes(access);
                    if (!target.cost_model.base_displacement ||
                        !target.cost_model.base_displacement(bytes,
                            (access.element_offset - group.anchor) * static_cast<std::int64_t>(group.element_size)))
                        return std::nullopt;
                    // Charge a shared base calculation once. A transfer
                    // through a view need not accept the element scale.
                    address_cost = std::max(address_cost,
                        target.cost_model.indexed_address(subtarget, group.element_size, bytes));
                    // An additional member displacement cannot share an
                    // indexed operand on a base-plus-register target.
                    if (access.member && !indexed_displacement && removed.contains(access.address.value)) {
                        const auto& load = function.values[access.load.value];
                        const auto& member = function.values[load.operands[0].value];
                        if (member.kind == ValueKind::IndexedAddress && member.operands[0] == access.address &&
                            integer_constant(member.operands[1]).value_or(0) != 0)
                            address_cost = std::max(address_cost, 1U);
                    }
                    if (removed.insert(access.address.value).second)
                        pending.push_back(function.values[access.address.value].operands[1]);
                }
                unsigned saving = 0;
                while (!pending.empty()) {
                    const auto id = pending.back();
                    pending.pop_back();
                    if (id == index_phi_id || id == update_id || removed.contains(id.value) ||
                        invariant(loop, id)) continue;
                    const auto& op = function.values[id.value];
                    if (std::ranges::any_of(offset_uses->uses(id), [&](const ValueUse& use) {
                            return !use.user || !removed.contains(use.user->value);
                        })) continue;
                    if (op.kind == ValueKind::Cast && op.cast == CastOperation::SignExtend &&
                        function.values[op.operands[0].value].type == index_type) {
                        saving += subtarget.integer_operation_instructions(CostedIntegerOperation::SignExtend,
                            {index_bits, true, {}, true, group.element_size}).value_or(0);
                    } else if (type_bits(hir_module, op.type) == index_bits &&
                               op.kind == ValueKind::Binary) {
                        // affine_offset has already proved the arithmetic
                        // exact, including the shifts of a lowered product.
                        ++saving;
                    } else if (op.kind != ValueKind::Cast || op.cast != CastOperation::Reinterpret ||
                               type_bits(hir_module, op.type) != index_bits ||
                               type_bits(hir_module, function.values[op.operands[0].value].type) != index_bits) {
                        continue;
                    }
                    // Same-width views cost nothing, but a shift or add
                    // behind such a view can still die with its last use.
                    removed.insert(id.value);
                    pending.insert(pending.end(), op.operands.begin(), op.operands.end());
                }
                return saving + address_cost;
            };
            // The target cannot move the latch update through a call.
            // Require every call in this pass to precede the carrier.
            const auto crosses_call = [&](const Access& carrier) {
                for (const auto block : loop.blocks) {
                    if (block != carrier.block.value &&
                        dominators.dominates(BlockId{block}, carrier.block)) continue;
                    const auto& values = function.blocks[block].values;
                    for (auto it = values.rbegin(); it != values.rend() && *it != carrier.load; ++it) {
                        if (function.values[it->value].kind == ValueKind::Call) return true;
                    }
                }
                return false;
            };
            // A writeback must advance the base once per pass. Accesses
            // are collected in instruction order within each block. Across
            // blocks use dominance to distinguish the two base values.
            const auto folds_step = [&](const Group& group) {
                const auto& costs = target.cost_model;
                if (!costs.address_writeback || !costs.base_displacement || !single_exit ||
                    group.accesses.size() > 32 || std::ranges::any_of(group.accesses, displaced))
                    return false;
                const auto width = static_cast<std::int64_t>(group.element_size);
                const auto step = step_elements * group.scale * width;
                const auto offset = [&](const Access& access) {
                    return (access.element_offset - group.anchor) * width;
                };
                for (const auto& carrier : group.accesses) {
                    if (!costs.address_writeback(subtarget, options, transfer_bytes(carrier), offset(carrier), step) ||
                        (carrier.block == loop.header && !tests_update) ||
                        !dominators.dominates(carrier.block, latch) ||
                        forest.innermost_loop(carrier.block) != forest.innermost_loop(loop.header) ||
                        crosses_call(carrier)) continue;
                    if (std::ranges::all_of(group.accesses, [&](const Access& access) {
                            if (&access == &carrier) return true;
                            const bool before = access.block == carrier.block
                                ? &access < &carrier : dominators.dominates(access.block, carrier.block);
                            // If neither dominates, require both displacements.
                            // The original was checked in offset_saving.
                            return before || costs.base_displacement(transfer_bytes(access), offset(access) - step);
                        })) return true;
                }
                return false;
            };
            // Count the integer update only if all its uses disappear.
            // Partial conversion of free indices would not pay for setup.
            bool writeback_walk = false;
            if (try_streams && std::ranges::all_of(groups, folds_step)) {
                const std::vector<bool> all(groups.size(), true);
                if (counting_bound(index_phi_id, update_id, tests_update, loop, latch, groups, all, base_endpoint)) {
                    selected = all;
                    writeback_walk = true;
                }
            }
            struct OffsetCost {
                unsigned gain;
                bool writeback;
            };
            std::vector<std::optional<OffsetCost>> offset_costs(groups.size());
            const auto profitable_setup = [&](const std::vector<bool>& choices) {
                const auto bound = counting_bound(index_phi_id, update_id, tests_update, loop,
                                                   latch, groups, choices, base_endpoint);
                for (std::size_t index = 0; index < groups.size(); ++index)
                    if (choices[index] && groups[index].needs_place && !bound) return false;
                const bool shared = options.tree_reassoc && options.risc_cisc_balance <= 50U;
                std::unordered_set<std::uint64_t> scales;
                // A scale that another group keeps indexing with is not saved.
                for (std::size_t index = 0; index < groups.size(); ++index) {
                    if (!choices[index])
                        scales.insert(groups[index].element_size * static_cast<std::uint64_t>(std::abs(groups[index].scale)));
                }
                std::unordered_set<std::uint32_t> origins;
                std::int64_t saving = bound ? 100 : 0;
                std::uint64_t setup = 0;
                bool extended = false;
                const auto endpoint_cost = [&](const Group& group, ValueId index) {
                    if (group.subtract_origin && index == initial_id) return group.anchor == 0 ? 0U : 1U;
                    const bool origin = group.origin && index == initial_id;
                    if (const auto c = integer_constant(index)) {
                        return (*c == 0 && group.anchor == 0 ? 0U : 1U) +
                            (!origin ? 0U : group.element_size == 1 ? 1U : 2U);
                    }
                    const auto bytes = group.element_size * static_cast<std::uint64_t>(std::abs(group.scale));
                    return (origin ? 2U : 1U) + (bytes <= 1 ? 0U : std::has_single_bit(bytes)
                        ? 1U : multiply_latency(bytes)) + (group.anchor != 0 ? 1U : 0U) +
                        (index_bits < hir_module.address_bits ? 1U : 0U);
                };
                const auto select = subtarget.select_cost({hir_module.address_bits, false, false})
                                        .value_or(3U);
                for (std::size_t index = 0; index < groups.size(); ++index) {
                    if (!choices[index]) continue;
                    const auto& group = groups[index];
                    const auto bytes = group.element_size * static_cast<std::uint64_t>(std::abs(group.scale));
                    std::unordered_set<std::uint32_t> addresses;
                    for (const auto& access : group.accesses) {
                        if (!shared || !group.reflected) {
                            addresses.insert(access.address.value);
                            continue;
                        }
                        // Address splitting can share an index with a
                        // trailing constant, but cannot share n - (i + c)
                        // with n - i. Count the index expressions that
                        // would still need separate addresses.
                        const auto& address = function.values[access.address.value];
                        auto subscript = address.operands[1];
                        const auto& value = function.values[subscript.value];
                        if (value.kind == ValueKind::Binary &&
                            value.operands.size() == 2 &&
                            type_bits(hir_module, value.type) == hir_module.address_bits) {
                            const auto left = value.operands[0];
                            const auto right = value.operands[1];
                            if ((value.binary == BinaryOperation::Add ||
                                 value.binary == BinaryOperation::Subtract) &&
                                folded_integer_constant(function, hir_module, right)) {
                                subscript = left;
                            } else if (value.binary == BinaryOperation::Add &&
                                       folded_integer_constant(function, hir_module, left)) {
                                subscript = right;
                            }
                        }
                        addresses.insert(subscript.value);
                    }
                    const auto address_count = shared && !group.reflected ? 1U : addresses.size();
                    const bool new_shape = edge_entry || group.header_access || !original ||
                                           group.scale < 0 || group.anchor != 0 || group.origin;
                    const auto addressing = target.cost_model.indexed_address;
                    // With an early exit the integer index often survives as
                    // the search result. Charge the actual indexed operand
                    // before introducing a second loop-carried value.
                    const bool indexed_exit = !single_exit && !bound &&
                        std::ranges::all_of(group.accesses, [](const Access& access) {
                            return access.element_offset == 0;
                        });
                    bool writeback = false;
                    if (writeback_walk) {
                        if (!bound) return false;
                        writeback = true;
                        extended = true;
                    } else if (shifts(bytes)) {
                        saving += static_cast<std::int64_t>(100U * address_count);
                        extended = true;
                    } else if ((price_offsets || separate_address(group)) && std::has_single_bit(group.element_size)) {
                        // A narrow subscript is computed before extension.
                        // Price the actual memory scale, not its product
                        // with the scale already paid in that subscript.
                        auto& cost = offset_costs[index];
                        if (!cost) {
                            const auto gain = offset_saving(group);
                            cost = OffsetCost{gain.value_or(0), gain && folds_step(group)};
                        }
                        writeback = cost->writeback;
                        // A pointer exit removes the integer update even
                        // when all the original addresses were free.
                        if (!cost->gain && !(bound && writeback)) return false;
                        if (cost->gain == 1 && !bound && !writeback) return false;
                        saving += static_cast<std::int64_t>(cost->gain) * risc_weight;
                        extended = true;
                    } else if ((new_shape || indexed_exit) && addressing) {
                        unsigned cost = 0;
                        for (const auto& access : group.accesses) {
                            cost = std::max(cost, addressing(subtarget, bytes, transfer_bytes(access)));
                        }
                        // With a restricted operand bank the invariant origin
                        // and a separately scaled subscript compete with the
                        // base for address registers. Charge the explicit
                        // scale in full when a cursor retires that origin.
                        const auto operands = target.cost_model.integer_operand_registers;
                        const bool scaled = cost && group.origin && bytes > 1 && operands &&
                                            operands(subtarget) && options.optimize_for == OptimizationGoal::Speed;
                        saving += static_cast<std::int64_t>(address_count * cost * (scaled ? 100U : risc_weight));
                    } else {
                        saving += static_cast<std::int64_t>(address_count * risc_weight);
                        if (bytes > 1 && std::has_single_bit(bytes) &&
                            (!shared || scales.insert(bytes).second)) saving += risc_weight;
                    }
                    if (!std::has_single_bit(bytes) && (!shared || scales.insert(bytes).second)) {
                        saving += 100U * multiply_latency(bytes);
                    }
                    if (group.scale < 0) saving += 100;
                    if (group.origin && origins.insert(group.origin->value).second) saving += risc_weight;
                    if (!writeback) saving -= 100;
                    extended = extended || (indexed_exit && addressing) || group.needs_place;
                    if (!new_shape) continue;
                    extended = true;
                    if (group.start_address) continue;
                    setup += 100U * (group.reflected ? 1U : endpoint_cost(group, initial_id));
                }
                if (!extended) return true;
                if (bound && !counted) {
                    for (std::size_t index = 0; index < groups.size(); ++index) {
                        const auto& group = groups[index];
                        if (!choices[index] || !exit_group(group, original && end.has_value()) ||
                            !std::any_of(group.accesses.begin(), group.accesses.end(),
                                [&](const Access& access) { return dominators.dominates(access.block, latch); })) {
                            continue;
                        }
                        if (!group.reflected || !reverse_ends_at_base) {
                            setup += 100U * (endpoint_cost(group, *bound) +
                                             (may_pass_bound() && !guards_entry ? select + 1U : 0U));
                        }
                        break;
                    }
                }
                return saving > 0 && (!likely_passes ||
                    *likely_passes > setup / static_cast<std::uint64_t>(saving));
            };
            const auto filter_setup = [&] {
                if (profitable_setup(selected)) return;
                // Try the groups individually; an expensive multiply can
                // still repay setup when another pointer would not.
                const auto all = selected;
                std::fill(selected.begin(), selected.end(), false);
                for (std::size_t index = 0; index < groups.size(); ++index) {
                    if (!all[index]) continue;
                    auto candidate = selected;
                    candidate[index] = true;
                    if (profitable_setup(candidate)) selected = std::move(candidate);
                }
            };
            filter_setup();
            if (options.optimize_for == OptimizationGoal::Size ||
                options.optimize_for == OptimizationGoal::MinimumSize) {
                const auto all = selected;
                if (!index_recurrences_fit_size(index_phi_id, update_id, tests_update,
                                                loop, latch, groups, all, may_pass_bound(), counted)) {
                    // A group with several accesses still shares one
                    // recurrence among them, unless the base it starts from
                    // must be formed before the loop; another takes one
                    // alone when that fits.
                    for (std::size_t index = 0; index < groups.size();
                         ++index) {
                        selected[index] = all[index] &&
                                          groups[index].accesses.size() >= 2 &&
                                          !loop.blocks.contains(
                                              definition_blocks[groups[index].base.value]->value);
                    }
                    for (std::size_t index = 0; index < groups.size();
                         ++index) {
                        if (!all[index] || selected[index]) continue;
                        std::vector<bool> alone(groups.size());
                        alone[index] = true;
                        selected[index] = index_recurrences_fit_size(
                            index_phi_id, update_id, tests_update, loop, latch, groups,
                            alone, may_pass_bound(), counted);
                    }
                }
            }

            // A recurrence that does not take the index's place holds one
            // more register across the loop. Where the values live across
            // the loop would then outgrow the target's registers, a group
            // whose address arithmetic is a shift and an add, about what
            // reloading a spilled value costs, keeps its indexed addresses;
            // a multiply by the element size still pays for the register.
            const auto chosen = static_cast<unsigned>(
                std::count(selected.begin(), selected.end(), true));
            if (chosen != 0) {
                const auto bound = counting_bound(index_phi_id, update_id, tests_update, loop,
                                                   latch, groups, selected, base_endpoint);
                bool extended = !original;
                for (std::size_t index = 0; index < groups.size(); ++index) {
                    if (selected[index]) extended = extended || groups[index].scale < 0 ||
                        groups[index].anchor != 0 || groups[index].origin;
                }
                // An end pointer remains live too, unless the base itself
                // is the endpoint. A variable integer bound often remains
                // live in surrounding loops even when this counter dies.
                const auto added = chosen - (bound ? 1U : 0U) +
                    (extended && bound && integer_constant(*bound) != 0 ? 1U : 0U);
                const std::array header{loop.header};
                bool fits = added == 0 || loop_pressure_fits(
                    function, hir_module, subtarget, options, header, added, true);
                if (!fits && bound && options.optimize_for == OptimizationGoal::Speed &&
                    loop_call_abis(function, hir_module, target, loop.blocks).empty()) {
                    const RegisterBudget budget(function, hir_module, subtarget, options);
                    auto live = block_liveness(function);
                    fits = !loop_uses_integer_pairs(function, budget, live, loop.blocks) &&
                        loop_pressure_fits(function, hir_module, subtarget, options,
                                           header, added, true, subtarget.integer_register_bits());
                    // For a straight-line byte walk replacing its integer
                    // counter, values merely live through the loop can stay
                    // in memory. Charge all the registers used inside it at
                    // their peak, including the new recurrences.
                    if (!fits && single_exit && !counted && step_elements == 1 &&
                        !target.cost_model.indexed_address &&
                        std::ranges::all_of(groups, [](const auto& group) {
                            return group.element_size == 1 && group.scale == 1;
                        }) && std::ranges::all_of(loop.blocks, [&](auto id) {
                            return id == loop.header.value ||
                                function.blocks[id].terminator.kind == TerminatorKind::Branch;
                        })) {
                        const auto active = values_used_in(function, loop.blocks);
                        for (const auto b : loop.blocks)
                            std::erase_if(live.live_out[b], [&](auto id) { return !active.contains(id); });
                        const auto peak = loop_pressure(function, budget, live, loop.blocks, {}, true).peak;
                        fits = peak[0] + added <= budget.capacity()[0];
                    }
                }
                if (!fits) {
                    for (std::size_t index = 0; index < groups.size();
                         ++index) {
                        if (extended || std::has_single_bit(groups[index].element_size)) {
                            selected[index] = false;
                        }
                    }
                }
                // A base formed in the loop adds a live range. The new
                // narrow-offset choices also need a register when the
                // integer step survives, even for an invariant base.
                if (price_offsets) {
                    if (!fits_calls(loop, added, true))
                        std::fill(selected.begin(), selected.end(), false);
                } else {
                    std::vector<std::size_t> formed;
                    for (std::size_t index = 0; index < groups.size(); ++index) {
                        if (selected[index] &&
                            loop.blocks.contains(definition_blocks[groups[index].base.value]->value))
                            formed.push_back(index);
                    }
                    if (!formed.empty() && !fits_calls(loop, added, false))
                        for (const auto index : formed) selected[index] = false;
                }
            }

            filter_setup();
            if (std::none_of(selected.begin(), selected.end(), [](bool take) { return take; })) continue;
            bool computes_start = false;
            for (std::size_t i = 0; i < groups.size(); ++i) {
                const auto& group = groups[i];
                computes_start |= selected[i] && !group.header_access && !group.start_address &&
                    (!original || group.scale < 0 || group.anchor != 0 || group.origin);
            }
            if (guards_entry && !guaranteed_entry &&
                (computes_start || (may_pass_bound() &&
                                    counting_bound(index_phi_id, update_id, tests_update, loop,
                                                   latch, groups, selected, base_endpoint)))) {
                const auto added = [&](BlockId block, BlockId from, BlockId to) {
                    for (auto& outer : loops)
                        if (outer.blocks.contains(from.value) && outer.blocks.contains(to.value))
                            outer.blocks.insert(block.value);
                };
                // An earlier test may leave for the same exit.
                const auto& leaving = function.blocks[loop.header.value].terminator.successors;
                const auto exit = loop.blocks.contains(leaving[0].value) ? leaving[1] : leaving[0];
                if (function.blocks[exit.value].predecessors.size() > 1) {
                    const auto split = insert_edge_block(function, loop.header, exit);
                    added(split, loop.header, exit);
                    // The exit may be the next loop's header. Its PHIs
                    // now take their initial values on the split edge.
                    for (auto& next : loops)
                        if (next.header == exit && next.preheader == loop.header)
                            next.preheader = split;
                    dominators = DominatorTree(function);
                }
                const auto guard = guard_loop_entry(function, hir_module, options.floating_environment,
                                                    loop, dominators);
                if (guard) {
                    entry = *guard;
                    added(entry, loop.preheader, loop.header);
                    loop.preheader = entry;
                    guaranteed_entry = true;
                    function.blocks[loop.header.value].entered = true;
                    definition_blocks = value_definition_blocks(function);
                    dominators = DominatorTree(function);
                }
            }
            if (edge_entry) {
                entry = insert_edge_block(function, loop.preheader, loop.header);
                for (auto& outer : loops) {
                    if (outer.blocks.contains(loop.preheader.value) && outer.blocks.contains(loop.header.value))
                        outer.blocks.insert(entry.value);
                }
            }
            auto& preheader = function.blocks[entry.value].values;
            const auto preappend = [&](ManagedValue value) {
                // The address and its base can come from inside the loop.
                value.location.moved = true;
                const auto id = append(std::move(value));
                preheader.push_back(id);
                return id;
            };
            const auto preconstant = [&](std::int64_t integer) {
                ManagedValue value;
                value.location = index_location;
                value.type = address_index_type;
                value.kind = ValueKind::ConstantInteger;
                value.integer = static_cast<std::uint64_t>(integer);
                return preappend(std::move(value));
            };
            const auto view = [&](ValueId source) {
                const auto& input = function.values[source.value];
                if (input.type == address_index_type) {
                    return input.kind == ValueKind::ConstantInteger ? preappend(input) : source;
                }
                const auto from = type_bits(hir_module, input.type);
                const auto op = from > hir_module.address_bits ? CastOperation::Truncate
                    : from == hir_module.address_bits ? CastOperation::Reinterpret
                    : signed_type(hir_module, index_type)
                        ? CastOperation::SignExtend : CastOperation::ZeroExtend;
                auto value = make_cast(function, hir_module, address_index_type, op, source);
                value.location = index_location;
                return preappend(std::move(value));
            };
            // The preheader's copy of a base that the loop forms.
            const auto form_before = [&](ValueId id, auto& self) -> ValueId {
                if (id.value >= definition_blocks.size() || !definition_blocks[id.value] ||
                    !loop.blocks.contains(definition_blocks[id.value]->value)) {
                    return id;
                }
                auto value = function.values[id.value];
                for (auto& operand : value.operands) operand = self(operand, self);
                return preappend(std::move(value));
            };
            const auto combine = [&](BinaryOperation operation, ValueId left, ValueId right) {
                ManagedValue value;
                value.location = index_location;
                value.type = address_index_type;
                value.kind = ValueKind::Binary;
                value.binary = operation;
                value.operands = {left, right};
                return preappend(std::move(value));
            };
            // VALUE * SCALE + ADDEND.
            const auto affine_value = [&](ValueId value, std::int64_t scale, std::int64_t addend) {
                if (scale == -1) {
                    const auto from = preconstant(addend);
                    return combine(BinaryOperation::Subtract, from, value);
                }
                if (scale != 1) {
                    const bool shift = scale > 1 && std::has_single_bit(static_cast<std::uint64_t>(scale));
                    const auto amount = preconstant(shift ? std::countr_zero(static_cast<std::uint64_t>(scale)) : scale);
                    value = combine(shift ? BinaryOperation::ShiftLeft : BinaryOperation::Multiply, value, amount);
                }
                if (addend == 0) return value;
                const auto amount = preconstant(addend);
                return combine(BinaryOperation::Add, value, amount);
            };
            std::optional<ValueId> entry_test;
            const auto endpoint = [&](const Group& group, ValueId index) {
                ValueId offset;
                // With an unknown origin only the passes lead to the end, as
                // they do where an empty loop has to end at its start.
                const bool guard = index != initial_id && may_pass_bound();
                const bool from_start = index != initial_id && (group.origin || guard);
                if (group.subtract_origin && !from_start) {
                    // The index and its origin cancel at the first access.
                    offset = preconstant(group.anchor);
                } else if (from_start) {
                    const auto last = integer_constant(index);
                    if (start && last) offset = preconstant(guard ? 0 : (*last - *start) * group.scale);
                    else {
                        offset = view(index);
                        if (start != 0) {
                            const auto first = view(initial_id);
                            offset = combine(BinaryOperation::Subtract, offset, first);
                        }
                        offset = affine_value(offset, group.scale, 0);
                    }
                } else if (group.reflected) {
                    if (index != initial_id && reverse_ends_at_base) return group.preheader_base;
                    offset = view(*reverse_length);
                    if (index != initial_id) {
                        const auto rounded = view(index);
                        offset = combine(BinaryOperation::Subtract, offset, rounded);
                    }
                } else if (const auto source = folded_integer_constant(function, hir_module, index)) {
                    auto bits = source->low;
                    if (signed_type(hir_module, function.values[index.value].type)) {
                        bits = static_cast<std::uint64_t>(*signed_constant(index));
                    }
                    bits = bits * static_cast<std::uint64_t>(group.scale) +
                           static_cast<std::uint64_t>(group.anchor);
                    offset = preconstant(static_cast<std::int64_t>(bits));
                } else {
                    const auto from = view(index);
                    offset = affine_value(from, group.scale, group.anchor);
                }
                if (group.origin && !group.subtract_origin && !from_start) {
                    const auto origin = view(*group.origin);
                    offset = start == 0 && group.anchor == 0
                        ? origin : combine(BinaryOperation::Add, origin, offset);
                }
                if (guard && !(start && end)) {
                    if (!entry_test) {
                        auto test = function.values[function.blocks[loop.header.value]
                                                        .terminator.value->value];
                        test.binary = bounds->comparison;
                        // The guard compares the unpromoted counter. bounded_index
                        // accepts a wider limit only if it folds and fits that counter.
                        test.operands = {initial_id, bounds->bound};
                        for (auto& operand : test.operands) {
                            const auto& input = function.values[operand.value];
                            if (operand == bounds->bound && end &&
                                type_bits(hir_module, input.type) != index_bits) {
                                ManagedValue limit;
                                limit.location = input.location;
                                limit.kind = ValueKind::ConstantInteger;
                                limit.type = index_type;
                                limit.integer = mask_to(
                                    UInt128{static_cast<std::uint64_t>(*end)}, index_bits).low;
                                operand = preappend(std::move(limit));
                            } else if (input.kind == ValueKind::ConstantInteger) {
                                operand = preappend(input);
                            }
                        }
                        entry_test = preappend(std::move(test));
                    }
                    const auto zero = preconstant(0);
                    ManagedValue select;
                    select.location = index_location;
                    select.type = address_index_type;
                    select.kind = ValueKind::Select;
                    select.operands = {*entry_test, offset, zero};
                    offset = preappend(std::move(select));
                }
                ManagedValue address;
                address.location = index_location;
                address.type = group.pointer_type;
                address.kind = ValueKind::IndexedAddress;
                address.operands = {from_start ? group.start : group.preheader_base, offset};
                return preappend(std::move(address));
            };
            // Pointer recurrences with an access in every pass.
            std::vector<std::pair<ValueId, const Group*>> every_pass;
            for (std::size_t group_index = 0; group_index < groups.size();
                 ++group_index) {
                if (!selected[group_index]) continue;
                auto& group = groups[group_index];
                group.preheader_base = form_before(group.base, form_before);

                ManagedValue pointer_phi;
                pointer_phi.location = index_location;
                pointer_phi.type = group.pointer_type;
                pointer_phi.kind = ValueKind::Phi;
                const auto pointer_phi_id = append(std::move(pointer_phi));

                const bool extended = !original || group.scale < 0 || group.anchor != 0 || group.origin;
                const auto start_pointer = group.start_address ? *group.start_address : extended
                    ? endpoint(group, initial_id) : group.preheader_base;
                group.start = start_pointer;
                const auto step_index = preconstant(step_elements * group.scale);
                ManagedValue pointer_next;
                pointer_next.location = update_location;
                // The old index update may have been commoned with
                // a body expression. Advancing the pointer at the
                // latch does not execute that statement again.
                pointer_next.location.moved = true;
                pointer_next.type = group.pointer_type;
                pointer_next.kind = ValueKind::IndexedAddress;
                pointer_next.operands = {pointer_phi_id, step_index};
                const auto pointer_next_id = append(std::move(pointer_next));
                // Keep a sole access and its update in the same block.
                // folds_step proved that this block dominates the latch
                // and is not inside a nested loop.
                const auto advance = writeback_walk && group.accesses.size() == 1
                    ? group.accesses.front().block : latch;
                function.blocks[advance.value].values.push_back(pointer_next_id);

                auto& completed_phi = function.values[pointer_phi_id.value];
                completed_phi.incoming = {
                    {entry, start_pointer},
                    {latch, pointer_next_id}};
                auto& header = function.blocks[loop.header.value].values;
                const auto first_non_phi = std::find_if(
                    header.begin(), header.end(), [&](ValueId id) {
                        return function.values[id.value].kind != ValueKind::Phi;
                    });
                header.insert(first_non_phi, pointer_phi_id);

                std::unordered_map<std::int64_t, ValueId> offsets;
                for (const auto& access : group.accesses) {
                    // The element's address moves below.
                    if (access.member) continue;
                    auto& block = function.blocks[access.block.value];
                    const auto load_position = std::find(
                        block.values.begin(), block.values.end(), access.load);
                    if (load_position == block.values.end()) continue;
                    ValueId address = pointer_phi_id;
                    if (access.element_offset != group.anchor) {
                        auto offset = offsets.find(access.element_offset - group.anchor);
                        if (offset == offsets.end()) {
                            ManagedValue constant;
                            constant.location = index_location;
                            constant.type = group.index_type;
                            constant.kind = ValueKind::ConstantInteger;
                            constant.integer = static_cast<std::uint64_t>(
                                access.element_offset - group.anchor);
                            const auto constant_id = append(std::move(constant));
                            preheader.push_back(
                                constant_id);
                            offset = offsets.emplace(access.element_offset - group.anchor,
                                                     constant_id).first;
                        }
                        ManagedValue lane_address;
                        lane_address.location =
                            function.values[access.load.value].location;
                        lane_address.type = group.pointer_type;
                        lane_address.kind = ValueKind::IndexedAddress;
                        lane_address.operands = {pointer_phi_id,
                                                 offset->second};
                        address = append(std::move(lane_address));
                        block.values.insert(load_position, address);
                    }
                    auto& load = function.values[access.load.value];
                    if (load.kind == ValueKind::PointerStore) {
                        load.operands[0] = address;
                    } else {
                        load.kind = ValueKind::PointerLoad;
                        load.operands = {address};
                    }
                }
                // The recurrence describes the index on every dominated
                // exit, including an early data-dependent exit. The failed
                // header test may reach it too, so only use affine forms
                // that do not rely on the successful test's bounds there.
                const auto rewrite_addresses = [&](std::uint32_t raw_block, bool in_loop) {
                    if (raw_block >= function.blocks.size()) return;
                    for (const auto id : function.blocks[raw_block].values) {
                        auto& address = function.values[id.value];
                        if (address.kind != ValueKind::IndexedAddress ||
                            address.operands.size() != 2 ||
                            address.operands[0] != group.base ||
                            hir_module.type(address.type).pointee !=
                                hir_module.type(group.pointer_type).pointee) {
                            continue;
                        }
                        const auto affine = affine_offset(address.operands[1], in_loop);
                        if (!affine || affine->scale != group.scale || affine->origin != group.origin ||
                            affine->subtract_origin != group.subtract_origin ||
                            (affine->bound_scale != 0) != group.reflected) continue;
                        const auto offset = affine->offset - group.anchor;
                        if (offset == 0) {
                            address.kind = ValueKind::Cast;
                            address.cast = CastOperation::Reinterpret;
                            address.operands = {pointer_phi_id};
                            continue;
                        }
                        auto constant = offsets.find(offset);
                        if (constant == offsets.end()) {
                            ManagedValue element;
                            element.location = index_location;
                            element.type = group.index_type;
                            element.kind = ValueKind::ConstantInteger;
                            element.integer = static_cast<std::uint64_t>(offset);
                            const auto element_id = append(std::move(element));
                            preheader.push_back(
                                element_id);
                            constant = offsets.emplace(offset, element_id).first;
                        }
                        function.values[id.value].operands = {pointer_phi_id,
                                                              constant->second};
                    }
                };
                for (const auto block : loop.blocks) {
                    if (!group.reflected || block != loop.header.value) {
                        rewrite_addresses(block, true);
                    }
                }
                if (!exit_blocks) {
                    exit_blocks.emplace();
                    for (const auto block : loop.blocks) {
                        for (const auto successor : function.blocks[block].terminator.successors) {
                            if (!loop.blocks.contains(successor.value) &&
                                dominators.dominates(loop.header, successor) &&
                                std::ranges::find(*exit_blocks, successor) == exit_blocks->end()) {
                                exit_blocks->push_back(successor);
                            }
                        }
                    }
                }
                for (const auto block : *exit_blocks) rewrite_addresses(block.value, false);
                if (exit_group(group, original && end.has_value() && single_exit) &&
                    (!base_endpoint || base_on_empty_walk(group)) &&
                    std::any_of(group.accesses.begin(), group.accesses.end(),
                                [&](const Access& access) {
                                    return dominators.dominates(access.block,
                                                                latch);
                                })) {
                    every_pass.emplace_back(tests_update ? pointer_next_id : pointer_phi_id,
                                            &group);
                }
                changed = true;
            }

            // When the index only counts passes, test the pointer instead:
            // `index != bound` becomes `pointer != base + bound` and the
            // index dies. For a single exit the accesses witness the full
            // span to the bound. For an early-exit walk to zero the chosen
            // recurrence ends at the base, an already available address.
            auto& header = function.blocks[loop.header.value];
            if (every_pass.empty() || !header.terminator.value) continue;
            const auto condition_id = *header.terminator.value;
            const auto bound = counting_bound(index_phi_id, update_id, tests_update, loop,
                                               latch, groups, selected, base_endpoint);
            if (!bound || read_elsewhere(index_phi_id, {condition_id, update_id}) ||
                read_elsewhere(update_id, {index_phi_id, condition_id})) continue;
            // Prefer an ordinary unit-scale endpoint when there is one.
            // A scaled stream can take the counter's place when no such
            // stream covers the exit.
            const auto base_exit = std::ranges::min_element(
                every_pass, std::ranges::less{}, [&](const auto& candidate) {
                    const auto& group = *candidate.second;
                    return std::pair{group.reflected != reverse_ends_at_base,
                                     std::abs(group.scale) != 1};
                });
            const auto [pointer_id, group] = *base_exit;
            const auto comparison = function.values[condition_id.value].binary;
            // Keep the integer test when the iteration count can branch
            // directly on zero and the stream advances its address anyway.
            // A rounded bound is also used by the remainder, so using it as
            // the initial count avoids computing a second endpoint.
            if (options.compare_branch_fusion && target.cost_model.indexed_address &&
                original && comparison == BinaryOperation::NotEqual &&
                unsigned_integer_type(hir_module, index_type)) {
                const auto& finish = function.values[bound->value];
                const bool rounded = step_elements > 1 &&
                    finish.kind == ValueKind::Binary &&
                    finish.binary == BinaryOperation::BitAnd;
                const bool vector_stream = step_elements == 1 &&
                    std::any_of(group->accesses.begin(), group->accesses.end(),
                        [&](const Access& access) {
                            const auto& memory = function.values[access.load.value];
                            const auto type = memory.kind == ValueKind::PointerStore
                                ? function.values[memory.operands[1].value].type : memory.type;
                            return hir_module.type(type).kind == hir::Type::Kind::Vector;
                        });
                if (finish.type == index_type && !integer_constant(*bound) &&
                    (rounded || vector_stream)) continue;
            }
            const bool equality = comparison == BinaryOperation::Equal ||
                                  comparison == BinaryOperation::NotEqual;
            header.entered = guaranteed_entry;
            if (counted) {
                // The count needs an exact end.
                if (bounds && !may_pass_bound())
                    function.values[condition_id.value].binary = BinaryOperation::NotEqual;
                continue;
            }
            const bool extended = !original || group->scale < 0 ||
                                  group->anchor != 0 || group->origin || !equality;
            // Relational tests reach this endpoint exactly after an entered
            // loop; one that is not entered starts there.
            if (extended && !bounds) continue;
            const auto end_id = endpoint(*group, *bound);
            auto& condition = function.values[condition_id.value];
            if (extended) condition.binary = BinaryOperation::NotEqual;
            condition.operands = {pointer_id, end_id};
            if (tests_update) {
                // The replacement reads the address formed by this pass.
                std::erase(header.values, condition_id);
                header.values.push_back(condition_id);
            }
        }
    }
    if (widened_indices && options.tree_fre) {
        eliminate_fully_redundant_expressions(function, hir_module, subtarget, options, byte_pointers);
    }
    // A narrow counter that nothing reads any more would keep its header
    // values in the body, where they stop the loop's rotation.
    if (widened_indices && options.tree_dce)
        eliminate_dead_values(function, hir_module, options.floating_environment);
    return changed;
}

} // namespace cross::mir
