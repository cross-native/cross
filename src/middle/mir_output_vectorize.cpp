// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {

using detail::integer_bits;
using detail::incoming_from;
using detail::LoopBuilder;

// A top-tested induction with one back edge and an unsigned, exclusive limit.
struct OutputInduction {
    ValueId index, zero, bound;
    BlockId latch, body, exit;
};

std::optional<OutputInduction> output_induction(const ManagedFunction& f, const CanonicalLoop& loop) {
    const auto& header = f.blocks[loop.header.value];
    const auto& t = header.terminator;
    if (header.predecessors.size() != 2 || t.kind != TerminatorKind::ConditionalBranch ||
        !t.value || !loop.blocks.contains(t.successors[0].value) ||
        loop.blocks.contains(t.successors[1].value)) return {};
    const auto& test = f.values[t.value->value];
    if (test.kind != ValueKind::Binary || test.binary != BinaryOperation::UnsignedLess) return {};
    const auto index = test.operands[0];
    const auto& phi = f.values[index.value];
    if (phi.kind != ValueKind::Phi || phi.incoming.size() != 2) return {};
    const auto latch = header.predecessors[0] == loop.preheader ? header.predecessors[1] : header.predecessors[0];
    const auto initial = incoming_from(phi, loop.preheader);
    const auto back = incoming_from(phi, latch);
    if (!initial || !back) return {};
    const auto literal = [&](ValueId id, unsigned n) {
        const auto& v = f.values[id.value];
        return v.kind == ValueKind::ConstantInteger && !v.integer_high && v.integer == n;
    };
    const auto& step = f.values[back->value];
    if (!literal(*initial, 0) || step.kind != ValueKind::Binary || step.binary != BinaryOperation::Add ||
        !((step.operands[0] == index && literal(step.operands[1], 1)) ||
          (step.operands[1] == index && literal(step.operands[0], 1)))) return {};
    return OutputInduction{index, *initial, test.operands[1], latch, t.successors[0], t.successors[1]};
}

struct OutputNest {
    OutputInduction outputs, terms;
    ValueId accumulator, initial, update, store;
    unsigned trips;
    std::unordered_map<std::uint32_t, ValueId> unchanged;
};

std::optional<OutputNest> output_nest(const ManagedFunction& f, const CanonicalLoop& outer,
                                      const CanonicalLoop& inner, const UseLists& uses) {
    const auto outputs = output_induction(f, outer);
    const auto terms = output_induction(f, inner);
    if (!outputs || !terms || !outer.blocks.contains(inner.preheader.value)) return {};
    const auto& count = f.values[terms->bound.value];
    if (count.kind != ValueKind::ConstantInteger || count.integer_high ||
        !count.integer || count.integer > UINT32_MAX) return {};
    std::unordered_set<std::uint32_t> seen{outer.header.value, inner.header.value};
    const auto chain = [&](BlockId start, BlockId end) {
        while (start != end) {
            if (!outer.blocks.contains(start.value) || !seen.insert(start.value).second) return false;
            const auto& t = f.blocks[start.value].terminator;
            if (t.kind != TerminatorKind::Branch) return false;
            start = t.successors[0];
        }
        return true;
    };
    if (!chain(outputs->body, inner.header) || !chain(terms->body, inner.header) ||
        !chain(terms->exit, outer.header) || seen.size() != outer.blocks.size()) return {};
    for (const auto& label : f.labels) if (seen.contains(label.block.value)) return {};
    std::optional<ValueId> acc, initial, update, store;
    std::unordered_map<std::uint32_t, ValueId> unchanged;
    // Visit in function order. The only observable operations may be reads
    // in the term body and one store after all terms.
    for (const auto& block : f.blocks) {
        if (!seen.contains(block.id.value)) continue;
        for (const auto id : block.values) {
            const auto& v = f.values[id.value];
            if (v.patch_sink) return {};
            if (block.id != outer.header && std::ranges::any_of(uses.uses(id), [&](const auto& use) {
                    return !seen.contains(use.block.value); })) return {};
            switch (v.kind) {
            case ValueKind::Phi: {
                if (id == outputs->index || id == terms->index) break;
                if (block.id != inner.header && block.id != outer.header) return {};
                const auto& iv = block.id == inner.header ? *terms : *outputs;
                const auto entry = incoming_from(v, block.id == inner.header ? inner.preheader : outer.preheader);
                const auto next = incoming_from(v, iv.latch);
                if (!entry || !next || v.incoming.size() != 2) return {};
                if (*next == id) unchanged.emplace(id.value, *entry);
                else if (!acc && block.id == inner.header) {
                    acc = id;
                    initial = *entry;
                    update = *next;
                } else return {};
                break;
            }
            case ValueKind::PointerLoad:
                if (!inner.blocks.contains(block.id.value) || block.id == inner.header ||
                    v.is_volatile_access || v.bit_field_region) return {};
                break;
            case ValueKind::PointerStore:
                if (store || block.id != terms->exit || v.is_volatile_access || v.bit_field_region) return {};
                store = id;
                break;
            case ValueKind::ConstantInteger: case ValueKind::ConstantFloating:
            case ValueKind::GlobalAddress: case ValueKind::SlotAddress:
            case ValueKind::IndexedAddress: case ValueKind::Cast: case ValueKind::Binary:
                if (v.effect_input || v.effect_output) return {};
                break;
            default: return {};
            }
        }
    }
    if (!acc || !store) return {};
    const auto& next = f.values[update->value];
    if (next.kind != ValueKind::Binary || (next.binary != BinaryOperation::Add &&
        next.binary != BinaryOperation::Subtract) || std::ranges::find(next.operands, *acc) == next.operands.end())
        return {};
    return OutputNest{*outputs, *terms, *acc, *initial, *update, *store,
                      static_cast<unsigned>(count.integer), std::move(unchanged)};
}

struct OutputSubscript {
    unsigned stride;
    std::uint64_t maximum;
};

// Compute addresses at lane zero in scalar arithmetic. Crossing an integer
// wrap within the group would make a single contiguous load incorrect.
class OutputGroup {
public:
    LoopBuilder b;
    const ManagedFunction& source;
    hir::Module& module;
    const Subtarget& target;
    const CompilerOptions& options;
    const CanonicalLoop& outer;
    const OutputNest& nest;
    const UseLists& uses;
    const DominatorTree& dom;
    const AccessAnalysis& memory;
    const unsigned lanes, native_bits;
    BlockId at;
    EffectId effect;
    std::unordered_map<std::uint32_t, ValueId> scalars, vectors;
    std::unordered_set<std::uint32_t> reads;
    unsigned packed_cost{}, scalar_cost{}, address_cost{};
    bool varying_load{};

    unsigned memory_cost(unsigned bytes, unsigned alignment, bool store, bool vector) const {
        return target.memory_access_instructions(options, {bytes, alignment, store, vector});
    }
    bool inside(ValueId id) const {
        const auto def = uses.definition_block(id);
        return def && outer.blocks.contains(def->value);
    }
    unsigned bits(hir::TypeId type) const {
        const auto& t = module.type(type);
        if (t.kind != hir::Type::Kind::Builtin || t.is_atomic) return 0;
        if (t.builtin == BuiltinType::F32) return 32;
        if (t.builtin == BuiltinType::F64) return 64;
        return integer_bits(module, type);
    }
    bool floating(hir::TypeId type) const {
        const auto& t = module.type(type);
        return t.kind == hir::Type::Kind::Builtin &&
               (t.builtin == BuiltinType::F32 || t.builtin == BuiltinType::F64);
    }
    hir::TypeId packed(hir::TypeId type) { return module.vector_of(module.unqualified(type), lanes); }

    std::optional<OutputSubscript> subscript(ValueId id, BlockId use) const {
        const auto& v = b.function.values[id.value];
        const auto width = integer_bits(module, v.type);
        if (!width) return {};
        const auto max = UINT64_MAX >> (64 - width);
        if (id == nest.terms.index) return OutputSubscript{0, nest.trips - 1};
        if (id == nest.outputs.index) {
            const auto bound = nest.outputs.bound;
            const auto& n = source.values[bound.value];
            if (n.kind == ValueKind::ConstantInteger && n.integer) return OutputSubscript{1, n.integer - 1};
            const auto range = unsigned_bounds_on_entry(source, module, dom, use, bound);
            return OutputSubscript{1, range && range->second ? range->second - 1 : max};
        }
        if (v.kind == ValueKind::ConstantInteger) return OutputSubscript{0, v.integer};
        if (!inside(id)) {
            const auto range = unsigned_bounds_on_entry(source, module, dom, use, id);
            return OutputSubscript{0, range ? range->second : max};
        }
        if (v.kind == ValueKind::Cast &&
            (v.cast == CastOperation::ZeroExtend || v.cast == CastOperation::Reinterpret) &&
            width >= integer_bits(module, b.function.values[v.operands[0].value].type))
            return subscript(v.operands[0], use);
        if (v.kind != ValueKind::Binary ||
            (v.binary != BinaryOperation::Add && v.binary != BinaryOperation::Multiply)) return {};
        const auto left = subscript(v.operands[0], use);
        const auto right = subscript(v.operands[1], use);
        if (!left || !right) return {};
        if (v.binary == BinaryOperation::Multiply) {
            if (left->stride || right->stride) return {};
            const auto high = right->maximum && left->maximum > max / right->maximum
                ? max : left->maximum * right->maximum;
            return OutputSubscript{0, high};
        }
        const auto stride = left->stride + right->stride;
        if (stride > 1) return {};
        if (left->maximum > max - right->maximum) {
            if (stride) return {};
            return OutputSubscript{0, max};
        }
        return OutputSubscript{stride, left->maximum + right->maximum};
    }

    std::optional<ValueId> scalar(ValueId id) {
        if (const auto it = scalars.find(id.value); it != scalars.end()) return it->second;
        if (!inside(id)) return id;
        if (const auto it = nest.unchanged.find(id.value); it != nest.unchanged.end()) return scalar(it->second);
        auto v = b.function.values[id.value];
        switch (v.kind) {
        case ValueKind::SlotAddress: case ValueKind::GlobalAddress:
        case ValueKind::ConstantInteger: case ValueKind::ConstantFloating:
        case ValueKind::IndexedAddress: case ValueKind::Cast: case ValueKind::Binary: break;
        default: return {};
        }
        for (auto& operand : v.operands) {
            const auto mapped = scalar(operand);
            if (!mapped) return {};
            operand = *mapped;
        }
        if (v.kind == ValueKind::IndexedAddress || v.kind == ValueKind::Binary ||
            (v.kind == ValueKind::Cast && v.cast != CastOperation::Reinterpret)) ++address_cost;
        const auto copy = b.append(at, std::move(v));
        scalars.emplace(id.value, copy);
        return copy;
    }
    ValueId splat(ValueId scalar_value) {
        ManagedValue v;
        v.kind = ValueKind::Splat;
        v.type = packed(b.function.values[scalar_value.value].type);
        v.operands = {scalar_value};
        return b.append(at, std::move(v));
    }
    // Ignore offsets when comparing storage: successive outputs can use a
    // different subscript even when two scalar accesses share an SSA index.
    bool distinct(ValueId a, ValueId c) const {
        const auto left = memory.decompose(a);
        const auto right = memory.decompose(c);
        using Base = MemoryAddress::Base;
        return left.base != Base::Value && right.base != Base::Value &&
               (left.base != right.base || left.id != right.id);
    }
    std::optional<unsigned> stream(ValueId address, hir::TypeId type, BlockId use) const {
        const auto& v = b.function.values[address.value];
        if (v.kind != ValueKind::IndexedAddress || inside(v.operands[0])) return {};
        const auto& ptr = module.type(v.type);
        if (ptr.kind != hir::Type::Kind::Pointer || ptr.address_space || !ptr.pointee ||
            hir::layout_size(module, *ptr.pointee, target.target()) != bits(type) / 8 ||
            module.type(*ptr.pointee).is_atomic) return {};
        const auto index = subscript(v.operands[1], use);
        return index ? std::optional{index->stride} : std::nullopt;
    }
    std::optional<ValueId> load(ValueId id, ManagedValue v) {
        const auto addr = v.operands[0];
        const auto& store = b.function.values[nest.store.value];
        if (!distinct(store.operands[0], addr)) return {};
        const auto stride = stream(addr, v.type, *uses.definition_block(id));
        if (!stride) return {};
        const auto pointer = scalar(addr);
        if (!pointer) return {};
        const auto bytes = bits(v.type) / 8;
        const auto alignment = v.memory_alignment ? v.memory_alignment : bytes;
        const auto cost = memory_cost(bytes * (*stride ? lanes : 1), alignment, false, *stride != 0);
        if (!cost) return {};
        packed_cost += cost + !*stride;
        scalar_cost += target.memory_access_instructions(options, {bytes, alignment, false, false});
        reads.insert(id.value);
        if (*stride) {
            v.type = packed(v.type);
            const auto ptr = module.pointer_to(v.type);
            v.operands[0] = b.cast(at, ptr, CastOperation::Reinterpret, *pointer);
            v.memory_alignment = alignment;
            v.type_classes = 0;
            v.access_record.reset();
            v.access_offset.reset();
            varying_load = true;
        } else v.operands[0] = *pointer;
        const auto read = b.operation(at, std::move(v), effect);
        return *stride ? read : splat(read);
    }

    std::optional<ValueId> vector(ValueId id) {
        if (const auto it = vectors.find(id.value); it != vectors.end()) return it->second;
        auto v = b.function.values[id.value];
        const auto width = bits(v.type);
        if (!width) return {};
        const auto piece = lanes * width;
        if (piece > native_bits) return {};
        const bool supported = std::ranges::any_of(target.target().native_vector_widths, [&](const auto& shape) {
            const auto feature = floating(v.type) ? shape.floating_feature : shape.integer_feature;
            return shape.bits == piece && width <= shape.lane_bits &&
                   (feature.empty() || target.has_feature(feature));
        });
        if (!supported) return {};
        std::optional<ValueId> result;
        if (!inside(id) || v.kind == ValueKind::ConstantInteger || v.kind == ValueKind::ConstantFloating) {
            const auto x = scalar(id);
            if (x) result = splat(*x);
        } else if (v.kind == ValueKind::PointerLoad) {
            result = load(id, std::move(v));
        } else if (v.kind == ValueKind::Cast &&
                   (v.cast == CastOperation::Reinterpret || v.cast == CastOperation::SignExtend ||
                    v.cast == CastOperation::ZeroExtend)) {
            const auto source_type = b.function.values[v.operands[0].value].type;
            if (floating(source_type) || floating(v.type) ||
                (bits(source_type) != width && (bits(source_type) * 2 != width || bits(source_type) * lanes < 64))) return {};
            // Extend a common scalar before broadcasting it. Only a varying
            // load needs a packed widening instruction.
            const auto input = v.operands[0];
            auto read = source.values[input.value];
            const auto widening = target.vector_operation({CostedVectorOperation::WideningMultiply,
                                                          width, lanes * width, false});
            if ((!widening || widening->empty() || !options.machine_combine) &&
                inside(input) && read.kind == ValueKind::PointerLoad &&
                stream(read.operands[0], read.type, *uses.definition_block(input)) == 0) {
                const auto addr = read.operands[0];
                if (!distinct(source.values[nest.store.value].operands[0], addr)) return {};
                const auto pointer = scalar(addr);
                if (!pointer) return {};
                read.operands[0] = *pointer;
                const auto scalar_read = b.operation(at, std::move(read), effect);
                const auto extended = b.cast(at, v.type, v.cast, scalar_read);
                const auto broadcast = splat(extended);
                reads.insert(input.value);
                vectors.emplace(id.value, broadcast);
                packed_cost += 3;
                scalar_cost += 2;
                return broadcast;
            }
            if (bits(source_type) != width) {
                const auto op = v.cast == CastOperation::SignExtend ? CostedVectorOperation::SignExtendHalfWidth
                                                                    : CostedVectorOperation::ZeroExtendHalfWidth;
                const auto cost = target.vector_operation({op, width, lanes * width, false});
                if (!cost || cost->empty()) return {};
                packed_cost += static_cast<unsigned>(cost->size());
            }
            const auto operand = vector(input);
            if (!operand) return {};
            result = b.cast(at, packed(v.type), v.cast, *operand);
            ++scalar_cost;
        } else if (v.kind == ValueKind::Binary) {
            using O = CostedVectorOperation;
            const auto op = v.binary;
            if (op == BinaryOperation::SignedDivide && !floating(v.type)) {
                const auto& denominator = b.function.values[v.operands[1].value];
                if (denominator.kind != ValueKind::ConstantInteger || denominator.integer_high ||
                    !std::has_single_bit(denominator.integer) ||
                    denominator.integer >= (std::uint64_t{1} << (width - 1))) return {};
                const auto shift = static_cast<unsigned>(std::countr_zero(denominator.integer));
                const auto x = vector(v.operands[0]);
                if (!x) return {};
                if (!shift) return x;
                const auto constant = [&](unsigned n) {
                    const auto c = b.constant(at, v.type, n);
                    return splat(c);
                };
                // (x + ((unsigned)(x >> (w-1)) >> (w-k))) >> k.
                const auto type = packed(v.type);
                const auto sign_count = constant(width - 1);
                const auto sign = b.binary(at, type, BinaryOperation::ShiftRightArithmetic, *x, sign_count);
                const auto bias_count = constant(width - shift);
                const auto bias = b.binary(at, type, BinaryOperation::ShiftRightLogical, sign, bias_count);
                const auto biased = b.binary(at, type, BinaryOperation::Add, *x, bias);
                const auto count = constant(shift);
                result = b.binary(at, type, BinaryOperation::ShiftRightArithmetic, biased, count);
                for (const auto operation : {O::ShiftRightArithmetic, O::ShiftRightLogical, O::Add, O::ShiftRightArithmetic}) {
                    const auto cost = target.vector_operation({operation, width, piece, false, true});
                    if (!cost || cost->empty()) return {};
                    packed_cost += static_cast<unsigned>(cost->size());
                }
                scalar_cost += 4;
            } else {
                if (op != BinaryOperation::Add && op != BinaryOperation::Subtract &&
                    op != BinaryOperation::Multiply) return {};
                const auto operation = op == BinaryOperation::Add ? O::Add :
                    op == BinaryOperation::Subtract ? O::Subtract : O::Multiply;
                auto cost = target.vector_operation({operation, width, piece, floating(v.type)});
                unsigned folded = 0;
                if (op == BinaryOperation::Multiply && options.machine_combine) {
                    const auto& left = source.values[v.operands[0].value];
                    const auto& right = source.values[v.operands[1].value];
                    if (left.kind == ValueKind::Cast && right.kind == ValueKind::Cast &&
                        left.cast == right.cast && (left.cast == CastOperation::SignExtend ||
                        left.cast == CastOperation::ZeroExtend) &&
                        bits(source.values[left.operands[0].value].type) * 2 == width &&
                        bits(source.values[right.operands[0].value].type) * 2 == width) {
                        auto long_product = target.vector_operation({O::WideningMultiply, width, piece, false});
                        if (long_product && !long_product->empty()) {
                            cost = std::move(long_product);
                            const auto extension = left.cast == CastOperation::SignExtend
                                ? O::SignExtendHalfWidth : O::ZeroExtendHalfWidth;
                            const auto moves = target.vector_operation({extension, width, piece, false});
                            for (const auto operand : v.operands) {
                                if (inside(operand) && !vectors.contains(operand.value) &&
                                    uses.uses(operand).size() == 1 && moves)
                                    folded += static_cast<unsigned>(moves->size());
                            }
                        }
                    }
                }
                if (!cost || cost->empty()) return {};
                const auto a = vector(v.operands[0]);
                const auto c = vector(v.operands[1]);
                if (!a || !c) return {};
                result = b.binary(at, packed(v.type), op, *a, *c);
                packed_cost += static_cast<unsigned>(cost->size());
                packed_cost -= folded;
                ++scalar_cost;
            }
        }
        if (result) vectors.emplace(id.value, *result);
        return result;
    }
};

struct OutputPrice {
    std::uint64_t group_work{}, peel_growth{};
};

bool build_output_groups(ManagedFunction& trial, const ManagedFunction& original, hir::Module& module,
                         const Subtarget& target, const CompilerOptions& options, const CanonicalLoop& outer,
                         const OutputNest& nest, const UseLists& uses, const DominatorTree& dom,
                         unsigned lanes, unsigned native_bits, bool unroll, std::vector<BlockId>& blocks, OutputPrice& price) {
    LoopBuilder b{trial, original.blocks[outer.header.value].location};
    const auto pre = outer.preheader;
    const auto groups = b.block();
    const auto start = b.block();
    const auto term = unroll ? start : b.block();
    const auto finish = unroll ? start : b.block();
    const auto truth = *module.builtin(BuiltinType::Bool);
    const auto index_type = original.values[nest.outputs.index.value].type;
    const auto tap_type = original.values[nest.terms.index.value].type;
    const auto sum_type = original.values[nest.accumulator.value].type;
    const AccessAnalysis memory(original, module, target.target());
    OutputGroup g{b, original, module, target, options, outer, nest, uses, dom, memory, lanes, native_bits, pre,
                  original.blocks[pre.value].terminator.effect, {}, {}, {}};
    const auto original_bound = nest.outputs.bound;
    if (g.inside(original_bound) && original.values[original_bound.value].kind != ValueKind::ConstantInteger)
        return false;
    const auto bound = g.scalar(original_bound);
    if (!bound) return false;
    const auto step = b.constant(pre, index_type, lanes);
    const auto index_bits = integer_bits(module, index_type);
    if (!index_bits || !integer_bits(module, tap_type)) return false;
    const auto mask = b.constant(pre, index_type, (UINT64_MAX >> (64 - index_bits)) & -std::uint64_t(lanes));
    const auto limit = b.binary(pre, index_type, BinaryOperation::BitAnd, *bound, mask);
    const auto index = b.phi(groups, index_type, {{pre, nest.outputs.zero}, {finish, {}}});
    const auto continuing = b.binary(groups, truth, BinaryOperation::UnsignedLess, index, limit);
    g.at = start;
    g.effect = trial.blocks[start.value].effect;
    g.scalars.emplace(nest.outputs.index.value, index);
    const auto initial = g.vector(nest.initial);
    if (!initial) return false;
    auto sum = *initial;
    std::optional<ValueId> tap;
    if (!unroll) {
        const auto zero = b.constant(start, tap_type, 0);
        tap = b.phi(term, tap_type, {{start, zero}, {term, {}}});
        sum = b.phi(term, g.packed(sum_type), {{start, sum}, {term, {}}});
        b.branch(start, {term}, g.effect);
        g.effect = trial.blocks[term.value].effect;
    }
    g.at = term;
    for (unsigned k = 0; k < (unroll ? nest.trips : 1); ++k) {
        g.scalars = {{nest.outputs.index.value, index},
                     {nest.terms.index.value, tap ? *tap : b.constant(term, tap_type, k)}};
        g.vectors = {{nest.accumulator.value, sum}};
        const auto next = g.vector(nest.update);
        if (!next) return false;
        if (!unroll) {
            const auto one = b.constant(term, tap_type, 1);
            const auto advance = b.binary(term, tap_type, BinaryOperation::Add, *tap, one);
            const auto last = b.constant(term, tap_type, nest.trips);
            const auto again = b.binary(term, truth, BinaryOperation::UnsignedLess, advance, last);
            trial.values[tap->value].incoming[1].value = advance;
            trial.values[sum.value].incoming[1].value = *next;
            b.branch(term, {term, finish}, g.effect, again);
            g.effect = trial.blocks[finish.value].effect;
        }
        sum = *next;
    }
    const auto body_cost = g.packed_cost + g.address_cost;
    const auto scalar_body = g.scalar_cost + g.address_cost;
    g.at = finish;
    g.scalars = {{nest.outputs.index.value, index}};
    g.vectors = {{nest.accumulator.value, sum}};
    auto store = original.values[nest.store.value];
    const auto result = g.vector(store.operands[1]);
    if (!result || !g.varying_load) return false;
    // A read outside the recognized expression can have a distinct effect.
    for (const auto block : outer.blocks) {
        for (const auto id : original.blocks[block].values)
            if (original.values[id.value].kind == ValueKind::PointerLoad && !g.reads.contains(id.value)) return false;
    }
    const auto output_type = original.values[store.operands[1].value].type;
    const auto bytes = g.bits(output_type) / 8;
    const auto stride = g.stream(store.operands[0], output_type, *uses.definition_block(nest.store));
    if (stride != 1) return false;
    const auto address = g.scalar(store.operands[0]);
    if (!address) return false;
    const auto alignment = store.memory_alignment ? store.memory_alignment : bytes;
    const auto store_cost = g.memory_cost(bytes * lanes, alignment, true, true);
    if (!store_cost) return false;
    const auto repeats = unroll ? 1U : std::uint64_t{nest.trips};
    const auto group_cost = repeats * (body_cost + (unroll ? 0 : 2)) +
        g.packed_cost + g.address_cost - body_cost + store_cost + 3;
    const auto scalar_work = lanes * (repeats * (scalar_body + (unroll ? 0 : 2)) +
                                      g.scalar_cost + g.address_cost - scalar_body + 3);
    if (group_cost >= scalar_work) return false;
    // Charge the copied packed operations and their scalar addresses against
    // the peel budget. Only complete a peel together with a cheaper group.
    price.group_work = group_cost;
    price.peel_growth = body_cost * std::uint64_t(nest.trips - 1);
    const auto ptr = module.pointer_to(g.packed(output_type));
    const auto destination = b.cast(finish, ptr, CastOperation::Reinterpret, *address);
    store.operands = {destination, *result};
    store.memory_alignment = alignment;
    store.type_classes = 0;
    store.access_offset.reset();
    store.access_record.reset();
    b.operation(finish, std::move(store), g.effect);
    const auto next = b.binary(finish, index_type, BinaryOperation::Add, index, step);
    trial.values[index.value].incoming[1].value = next;

    auto& header = trial.blocks[outer.header.value];
    std::erase(header.predecessors, pre);
    std::erase_if(trial.effects[header.effect.value].incoming, [&](const auto& e) { return e.predecessor == pre; });
    for (const auto id : header.values) {
        auto& phi = trial.values[id.value];
        for (auto& edge : phi.incoming) {
            if (edge.predecessor != pre) continue;
            edge.predecessor = groups;
            if (id == nest.outputs.index) edge.value = limit;
        }
    }
    const auto& n = original.values[original_bound.value];
    if (n.kind == ValueKind::ConstantInteger && n.integer % lanes == 0)
        header.terminator.value = b.constant(outer.header, truth, 0);
    b.branch(pre, {groups}, original.blocks[pre.value].terminator.effect);
    b.branch(groups, {start, outer.header}, trial.blocks[groups.value].effect, continuing);
    b.branch(finish, {groups}, g.effect);
    kill_packed_debug_bindings(trial, outer, groups);
    blocks = {groups, start};
    if (!unroll) blocks.insert(blocks.end(), {term, finish});
    return true;
}

} // namespace

bool vectorize_output_loops(ManagedFunction& function, hir::Module& module,
                            const Subtarget& target, const CompilerOptions& options,
                            std::span<const CanonicalLoop> loops, const DominatorTree& dom,
                            const UseLists& uses) {
    if (options.optimize_for != OptimizationGoal::Speed || target.target().native_vector_widths.empty() ||
        loops.size() < 2 || options.floating_environment.behavior != floating::ExceptionBehavior::Ignore)
        return false;
    for (const auto& outer : loops) {
        for (const auto& inner : loops) {
            if (outer.header == inner.header || !outer.blocks.contains(inner.header.value)) continue;
            const auto nest = output_nest(function, outer, inner, uses);
            if (!nest) continue;
            const auto type = function.values[nest->accumulator.value].type;
            const auto& t = module.type(type);
            const bool fp = t.kind == hir::Type::Kind::Builtin &&
                            (t.builtin == BuiltinType::F32 || t.builtin == BuiltinType::F64);
            const auto bits = fp ? (t.builtin == BuiltinType::F32 ? 32U : 64U) : integer_bits(module, type);
            if (bits != 32 && bits != 64) continue;
            const auto width = preferred_vector_bits(target, options, fp, bits);
            if (!width) continue;
            const auto& count = function.values[nest->outputs.bound.value];
            // A logical pack split into multiple native registers can force
            // every intermediate through a stack home in the backend.
            // Try smaller native widths when an operand cannot be widened.
            for (unsigned candidate = width; candidate >= bits * 2; candidate /= 2) {
                const auto lanes = candidate / bits;
                if (!std::has_single_bit(lanes) ||
                    (count.kind == ValueKind::ConstantInteger && count.integer < lanes)) continue;
                auto trial = function;
                OutputPrice rolled;
                std::vector<BlockId> blocks;
                if (!build_output_groups(trial, function, module, target, options, outer, *nest, uses,
                                         dom, lanes, candidate, false, blocks, rolled) ||
                    !packed_output_pressure_fits(trial, module, target, options, blocks, candidate)) continue;
                if (options.peel_loops && nest->trips <= options.peel_times &&
                    rolled.peel_growth <= options.peel_limit) {
                    auto unrolled = function;
                    OutputPrice full;
                    if (build_output_groups(unrolled, function, module, target, options, outer, *nest, uses,
                                            dom, lanes, candidate, true, blocks, full) &&
                        full.group_work < rolled.group_work &&
                        packed_output_pressure_fits(unrolled, module, target, options, blocks, candidate))
                        trial = std::move(unrolled);
                }
                function = std::move(trial);
                return true;
            }
        }
    }
    return false;
}

} // namespace cross::mir
