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
    // A known term coefficient permits a byte displacement on copied reads.
    std::optional<std::uint64_t> term_step{0};
    std::uint64_t minimum{};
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
    std::uint64_t packed_cost{}, scalar_cost{}, address_cost{};
    bool varying_load{};
    unsigned copy_index{};
    std::unordered_map<std::uint32_t, ValueId> first_addresses{};
    std::vector<ValueId> guarded_reads{};
    unsigned uniform_reads{};
    std::optional<std::uint64_t> safe_outputs{};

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

    bool native_shape(hir::TypeId type) const {
        const auto width = bits(type);
        return std::ranges::any_of(target.target().native_vector_widths, [&](const auto& shape) {
            const auto feature = floating(type) ? shape.floating_feature : shape.integer_feature;
            return shape.bits == lanes * width && width <= shape.lane_bits &&
                   (feature.empty() || target.has_feature(feature));
        });
    }

    std::optional<OutputSubscript> subscript(ValueId id, BlockId use, bool at_zero = false) {
        const auto& v = b.function.values[id.value];
        const auto width = integer_bits(module, v.type);
        if (!width) return {};
        const auto max = UINT64_MAX >> (64 - width);
        if (id == nest.terms.index) return OutputSubscript{0, nest.trips - 1, 1};
        if (id == nest.outputs.index) {
            if (at_zero) return OutputSubscript{1, 0};
            const auto bound = nest.outputs.bound;
            const auto& n = source.values[bound.value];
            if (n.kind == ValueKind::ConstantInteger && n.integer) return OutputSubscript{1, n.integer - 1};
            const auto range = unsigned_bounds_on_entry(source, module, dom, use, bound);
            return OutputSubscript{1, range && range->second ? range->second - 1 : max};
        }
        if (v.kind == ValueKind::ConstantInteger) return OutputSubscript{0, v.integer, 0, v.integer};
        if (!inside(id)) {
            const auto range = unsigned_bounds_on_entry(source, module, dom, use, id);
            return OutputSubscript{0, range ? range->second : max, 0, range ? range->first : 0};
        }
        if (v.kind == ValueKind::Cast &&
            (v.cast == CastOperation::ZeroExtend || v.cast == CastOperation::Reinterpret) &&
            width >= integer_bits(module, b.function.values[v.operands[0].value].type))
            return subscript(v.operands[0], use, at_zero);
        if (v.kind != ValueKind::Binary ||
            (v.binary != BinaryOperation::Add && v.binary != BinaryOperation::Multiply)) return {};
        const auto left = subscript(v.operands[0], use, at_zero);
        const auto right = subscript(v.operands[1], use, at_zero);
        if (!left || !right) return {};
        if (v.binary == BinaryOperation::Multiply) {
            if (left->stride || right->stride) return {};
            if (right->maximum && left->maximum > max / right->maximum)
                return OutputSubscript{0, max, {}};
            const auto& a = source.values[v.operands[0].value];
            const auto& c = source.values[v.operands[1].value];
            std::optional<std::uint64_t> step;
            if (a.kind == ValueKind::ConstantInteger && right->term_step)
                step = a.integer * *right->term_step;
            else if (c.kind == ValueKind::ConstantInteger && left->term_step)
                step = c.integer * *left->term_step;
            else if (left->term_step == 0 && right->term_step == 0) step = 0;
            return OutputSubscript{0, left->maximum * right->maximum, step, left->minimum * right->minimum};
        }
        const auto stride = left->stride + right->stride;
        if (stride > 1) return {};
        auto high = left->maximum + right->maximum;
        if (left->maximum > max - right->maximum) {
            if (!stride) return OutputSubscript{0, max, {}};
            if (at_zero) return {};
            const auto l = subscript(v.operands[0], use, true);
            const auto r = subscript(v.operands[1], use, true);
            if (!l || !r || l->maximum > max - r->maximum) return {};
            const auto offset = l->maximum + r->maximum;
            if (!offset) return {};
            const auto count = max - offset + 1;
            if (count < lanes) return {};
            safe_outputs = std::min(count, safe_outputs.value_or(count));
            high = max;
        }
        return OutputSubscript{stride, high,
            left->term_step && right->term_step
                ? std::optional{*left->term_step + *right->term_step} : std::nullopt, left->minimum + right->minimum};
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
        const auto type = b.function.values[scalar_value.value].type;
        const auto element = module.unqualified(type);
        v.type = module.vector_of(element, lanes);
        if (type != element) scalar_value = b.cast(at, element, CastOperation::Reinterpret, scalar_value);
        v.operands = {scalar_value};
        return b.append(at, std::move(v));
    }
    // Ignore offsets when comparing storage: successive outputs can use a
    // different subscript even when two scalar accesses share an SSA index.
    ValueId root(ValueId address) const {
        for (;;) {
            const auto& v = source.values[address.value];
            if (v.kind != ValueKind::IndexedAddress &&
                !(v.kind == ValueKind::Cast && v.cast == CastOperation::Reinterpret &&
                  module.type(source.values[v.operands[0].value].type).kind == hir::Type::Kind::Pointer))
                return address;
            address = v.operands[0];
        }
    }
    bool independent(ValueId address) {
        const auto output = root(source.values[nest.store.value].operands[0]);
        const auto input = root(address);
        const auto left = memory.decompose(output);
        const auto right = memory.decompose(input);
        using Base = MemoryAddress::Base;
        if (left.base != Base::Value && right.base != Base::Value)
            return left.base != right.base || left.id != right.id;
        if (input == output) return false;
        if (std::ranges::find(guarded_reads, address) == guarded_reads.end()) guarded_reads.push_back(address);
        return true;
    }
    std::optional<OutputSubscript> address_subscript(ValueId address, hir::TypeId type, BlockId use,
                                                     bool at_zero = false) {
        const auto& v = source.values[address.value];
        if (v.kind != ValueKind::IndexedAddress) return {};
        const auto& ptr = module.type(v.type);
        if (ptr.kind != hir::Type::Kind::Pointer || ptr.address_space || !ptr.pointee ||
            hir::layout_size(module, *ptr.pointee, target.target()) != bits(type) / 8 ||
            module.type(*ptr.pointee).is_atomic) return {};
        auto index = subscript(v.operands[1], use, at_zero);
        if (!index || !inside(v.operands[0])) return index;
        // Address factoring can put the output index in the base and the
        // term index in a second, equally scaled address.
        const auto base = address_subscript(v.operands[0], type, use, at_zero);
        if (!base || base->stride + index->stride > 1 ||
            base->maximum > UINT64_MAX - index->maximum) return {};
        index->stride += base->stride;
        index->maximum += base->maximum;
        index->minimum += base->minimum;
        if (index->term_step && base->term_step) *index->term_step += *base->term_step;
        else index->term_step.reset();
        return index;
    }
    struct Span {
        ValueId base;
        unsigned bytes, stride;
        std::uint64_t first, last;
    };
    std::optional<Span> span(ValueId address) {
        const auto& v = source.values[address.value];
        if (v.kind != ValueKind::IndexedAddress) return {};
        const auto element = *module.type(v.type).pointee;
        const auto bytes = bits(element) / 8;
        const auto index = address_subscript(address, element, *uses.definition_block(address), true);
        if (!index || !bytes || index->maximum >= (UINT64_MAX >> (64 - module.address_bits)) / bytes) return {};
        auto base = v.operands[0];
        while (inside(base)) base = source.values[base.value].operands[0];
        return Span{base, bytes, index->stride, index->minimum, index->maximum};
    }
    // Two modular distances also handle a range ending at the top of the
    // address space without an overflowing end-address comparison.
    std::optional<ValueId> guarded_limit(ValueId output, ValueId limit, BlockId pre) {
        if (guarded_reads.empty() && !safe_outputs) return limit;
        const auto word = *module.builtin(BuiltinType::Uptr);
        const auto truth = *module.builtin(BuiltinType::Bool);
        const auto type = source.values[nest.outputs.index.value].type;
        if (bits(type) > module.address_bits) return {};
        auto n = limit;
        if (word != type) n = b.cast(pre, word, bits(type) == module.address_bits
                                     ? CastOperation::Reinterpret : CastOperation::ZeroExtend, limit);
        std::optional<ValueId> safe;
        const auto require = [&](ValueId condition) {
            safe = safe ? b.binary(pre, truth, BinaryOperation::BitAnd, *safe, condition) : condition;
        };
        const auto range = [&](const Span& s) {
            auto start = b.cast(pre, word, CastOperation::Reinterpret, s.base);
            if (s.first) {
                const auto initial = b.constant(pre, word, s.first * s.bytes);
                start = b.binary(pre, word, BinaryOperation::Add, start, initial);
            }
            auto length = b.constant(pre, word, (s.last - s.first + !s.stride) * s.bytes);
            if (s.stride) {
                const auto max = UINT64_MAX >> (64 - module.address_bits);
                const auto max_count = max / s.bytes - (s.last - s.first);
                if ((UINT64_MAX >> (64 - bits(type))) > max_count) {
                    const auto bound = b.constant(pre, word, max_count);
                    require(b.binary(pre, truth, BinaryOperation::UnsignedLessEqual, n, bound));
                }
                const auto scale = b.constant(pre, word, s.bytes);
                const auto variable = b.binary(pre, word, BinaryOperation::Multiply, n, scale);
                length = b.binary(pre, word, BinaryOperation::Add, variable, length);
            }
            return std::pair{start, length};
        };
        if (safe_outputs) {
            const auto maximum = b.constant(pre, word, *safe_outputs);
            require(b.binary(pre, truth, BinaryOperation::UnsignedLessEqual, n, maximum));
        }
        if (!guarded_reads.empty()) {
            const auto out = span(output);
            if (!out) return {};
            const auto [dst, written] = range(*out);
            for (const auto address : guarded_reads) {
                const auto in = span(address);
                if (!in) return {};
                const auto [src, read] = range(*in);
                const auto forward = b.binary(pre, word, BinaryOperation::Subtract, src, dst);
                const auto backward = b.binary(pre, word, BinaryOperation::Subtract, dst, src);
                require(b.binary(pre, truth, BinaryOperation::UnsignedGreaterEqual, forward, written));
                require(b.binary(pre, truth, BinaryOperation::UnsignedGreaterEqual, backward, read));
            }
        }
        ManagedValue select;
        select.kind = ValueKind::Select;
        select.type = type;
        select.operands = {*safe, limit, nest.outputs.zero};
        return b.append(pre, std::move(select));
    }
    std::optional<ValueId> read_address(ValueId address, const OutputSubscript& sub, unsigned access_bytes) {
        if (copy_index && sub.term_step && first_addresses.contains(address.value)) {
            const auto first = first_addresses.at(address.value);
            if (!*sub.term_step) return first;
            auto v = source.values[address.value];
            const auto elem = module.type(v.type).pointee;
            const auto bytes = hir::layout_size(module, *elem, target.target()).value();
            const auto offset = *sub.term_step * copy_index * bytes;
            const auto fits = target.target().cost_model.base_displacement;
            if (!options.combine_addresses || !fits || offset > INT64_MAX ||
                !fits(access_bytes, static_cast<std::int64_t>(offset))) ++address_cost;
            const auto delta = b.constant(at, *module.builtin(BuiltinType::Uptr), *sub.term_step * copy_index);
            v.operands = {first, delta};
            return b.append(at, std::move(v));
        }
        const auto pointer = scalar(address);
        if (!copy_index && pointer) first_addresses.emplace(address.value, *pointer);
        return pointer;
    }
    std::optional<ValueId> load(ValueId id, ManagedValue v, bool scalar_carrier) {
        const auto addr = v.operands[0];
        if (!independent(addr)) return {};
        const auto sub = address_subscript(addr, v.type, *uses.definition_block(id));
        if (!sub) return {};
        const auto stride = sub->stride;
        const auto bytes = bits(v.type) / 8;
        const auto pointer = read_address(addr, *sub, bytes * (stride ? lanes : 1));
        if (!pointer) return {};
        const auto alignment = v.memory_alignment ? v.memory_alignment : bytes;
        const auto cost = memory_cost(bytes * (stride ? lanes : 1), alignment, false, stride != 0 && !scalar_carrier);
        if (!cost) return {};
        packed_cost += cost + !stride;
        scalar_cost += target.memory_access_instructions(options, {bytes, alignment, false, false});
        reads.insert(id.value);
        if (!stride) ++uniform_reads;
        if (stride) {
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
        return stride ? read : splat(read);
    }

    std::optional<ValueId> vector(ValueId id, bool widening_input = false) {
        if (const auto it = vectors.find(id.value); it != vectors.end()) return it->second;
        auto v = b.function.values[id.value];
        const auto width = bits(v.type);
        if (!width) return {};
        const auto piece = lanes * width;
        if (piece > native_bits) return {};
        const bool supported = native_shape(v.type);
        // A target can extend a sub-register load directly into native lanes.
        if (!supported && !(widening_input && v.kind == ValueKind::PointerLoad &&
                            piece * 2 == native_bits)) return {};
        std::optional<ValueId> result;
        if (!inside(id) || v.kind == ValueKind::ConstantInteger || v.kind == ValueKind::ConstantFloating) {
            const auto x = scalar(id);
            if (x) result = splat(*x);
        } else if (v.kind == ValueKind::PointerLoad) {
            result = load(id, std::move(v), !supported);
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
            if ((!widening || widening->empty() || !options.machine_combine || !native_shape(source_type)) &&
                inside(input) && read.kind == ValueKind::PointerLoad) {
                const auto addr = read.operands[0];
                const auto sub = address_subscript(addr, read.type, *uses.definition_block(input));
                if (sub && !sub->stride) {
                    if (!independent(addr)) return {};
                    const auto pointer = read_address(addr, *sub, bits(read.type) / 8);
                    if (!pointer) return {};
                    read.operands[0] = *pointer;
                    const auto scalar_read = b.operation(at, std::move(read), effect);
                    const auto extended = b.cast(at, v.type, v.cast, scalar_read);
                    const auto broadcast = splat(extended);
                    reads.insert(input.value);
                    vectors.emplace(id.value, broadcast);
                    packed_cost += 3;
                    scalar_cost += 2;
                    ++uniform_reads;
                    return broadcast;
                }
            }
            if (bits(source_type) != width) {
                const auto op = v.cast == CastOperation::SignExtend ? CostedVectorOperation::SignExtendHalfWidth
                                                                    : CostedVectorOperation::ZeroExtendHalfWidth;
                const auto cost = target.vector_operation({op, width, lanes * width, false});
                if (!cost || cost->empty()) return {};
                packed_cost += static_cast<unsigned>(cost->size());
            }
            const auto operand = vector(input, bits(source_type) * 2 == width);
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
                            const auto& update = source.values[nest.update.value];
                            if (uses.uses(id).size() == 1 && uses.uses(id).front().user == nest.update &&
                                (update.binary == BinaryOperation::Add || update.operands[1] == id)) {
                                const bool add = update.binary == BinaryOperation::Add;
                                const auto mac = add ? O::WideningMultiplyAdd : O::WideningMultiplySubtract;
                                auto combined = target.vector_operation({mac, width, piece, false});
                                const auto sum = target.vector_operation({add ? O::Add : O::Subtract, width, piece, false});
                                if (combined && !combined->empty() && sum) {
                                    cost = std::move(combined);
                                    folded += static_cast<unsigned>(sum->size());
                                }
                            }
                            const auto extension = left.cast == CastOperation::SignExtend
                                ? O::SignExtendHalfWidth : O::ZeroExtendHalfWidth;
                            const auto moves = target.vector_operation({extension, width, piece, false});
                            for (const auto operand : v.operands) {
                                if (!inside(operand) || vectors.contains(operand.value) ||
                                    uses.uses(operand).size() != 1 || !moves) continue;
                                const auto& input = source.values[source.values[operand.value].operands.front().value];
                                if (!native_shape(input.type) && input.kind == ValueKind::PointerLoad) {
                                    const auto sub = address_subscript(input.operands.front(), input.type,
                                                                       *uses.definition_block(input.id));
                                    // A scalar load still needs a coefficient broadcast.
                                    if (sub && !sub->stride) continue;
                                }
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
    std::uint64_t group_work{}, static_work{};
    unsigned broadcasts{};
};

bool build_output_groups(ManagedFunction& trial, const ManagedFunction& original, hir::Module& module,
                         const Subtarget& target, const CompilerOptions& options, const CanonicalLoop& outer,
                         const OutputNest& nest, const UseLists& uses, const DominatorTree& dom,
                         unsigned lanes, unsigned native_bits, unsigned copies, std::vector<BlockId>& blocks, OutputPrice& price) {
    LoopBuilder b{trial, original.blocks[outer.header.value].location};
    const auto pre = outer.preheader;
    const auto groups = b.block();
    const auto start = b.block();
    const bool complete = copies == nest.trips;
    const auto term = complete ? start : b.block();
    const auto finish = complete ? start : b.block();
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
    g.at = start;
    g.effect = trial.blocks[start.value].effect;
    g.scalars.emplace(nest.outputs.index.value, index);
    const auto initial = g.vector(nest.initial);
    if (!initial) return false;
    auto sum = *initial;
    std::optional<ValueId> tap;
    if (!complete) {
        const auto zero = b.constant(start, tap_type, 0);
        tap = b.phi(term, tap_type, {{start, zero}, {term, {}}});
        sum = b.phi(term, g.packed(sum_type), {{start, sum}, {term, {}}});
        b.branch(start, {term}, g.effect);
        g.effect = trial.blocks[term.value].effect;
    }
    g.at = term;
    const auto carried = sum;
    for (unsigned k = 0; k < copies; ++k) {
        g.copy_index = k;
        auto tap_index = tap.value_or(ValueId{});
        if (!tap || k) {
            tap_index = b.constant(term, tap_type, k);
            if (tap) tap_index = b.binary(term, tap_type, BinaryOperation::Add, *tap, tap_index);
        }
        g.scalars = {{nest.outputs.index.value, index},
                     {nest.terms.index.value, tap_index}};
        g.vectors = {{nest.accumulator.value, sum}};
        const auto next = g.vector(nest.update);
        if (!next || (copies > 1 && g.packed_cost + g.address_cost > options.peel_limit)) return false;
        if (!complete && k + 1 == copies) {
            const auto stride = b.constant(term, tap_type, copies);
            const auto advance = b.binary(term, tap_type, BinaryOperation::Add, *tap, stride);
            const auto last = b.constant(term, tap_type, nest.trips);
            const auto again = b.binary(term, truth, BinaryOperation::UnsignedLess, advance, last);
            trial.values[tap->value].incoming[1].value = advance;
            trial.values[carried.value].incoming[1].value = *next;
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
    const auto sub = g.address_subscript(store.operands[0], output_type, *uses.definition_block(nest.store));
    if (!sub || sub->stride != 1) return false;
    const auto address = g.scalar(store.operands[0]);
    if (!address) return false;
    const auto alignment = store.memory_alignment ? store.memory_alignment : bytes;
    const auto store_cost = g.memory_cost(bytes * lanes, alignment, true, true);
    if (!store_cost) return false;
    const auto repeats = std::uint64_t{nest.trips} / copies;
    const auto group_cost = repeats * (body_cost + (complete ? 0 : 2)) +
        g.packed_cost + g.address_cost - body_cost + store_cost + 3;
    const auto scalar_work = lanes * (repeats * (scalar_body + (complete ? 0 : 2)) +
                                      g.scalar_cost + g.address_cost - scalar_body + 3);
    const auto& work_bound = original.values[original_bound.value];
    const auto groups_estimate = work_bound.kind == ValueKind::ConstantInteger
        ? work_bound.integer / lanes : 1;
    const auto pre_size = trial.blocks[pre.value].values.size();
    const auto safe_limit = g.guarded_limit(store.operands[0], limit, pre);
    if (!safe_limit || group_cost >= scalar_work) return false;
    unsigned guard_work = 0;
    const auto& entry = trial.blocks[pre.value].values;
    for (auto i = pre_size; i < entry.size(); ++i) {
        const auto& op = trial.values[entry[i].value];
        if (op.kind == ValueKind::ConstantInteger ||
            (op.kind == ValueKind::Cast && op.cast == CastOperation::Reinterpret)) continue;
        if (op.kind == ValueKind::Select) {
            guard_work += target.select_cost({index_bits}).value_or(2);
        } else if (op.kind == ValueKind::Binary && (op.binary == BinaryOperation::Add ||
                   op.binary == BinaryOperation::Subtract || op.binary == BinaryOperation::Multiply)) {
            using O = CostedIntegerOperation;
            const auto operation = op.binary == BinaryOperation::Add ? O::Add :
                op.binary == BinaryOperation::Subtract ? O::Subtract : O::Multiply;
            const auto& rhs = trial.values[op.operands[1].value];
            const auto imm = rhs.kind == ValueKind::ConstantInteger ? std::optional{rhs.integer} : std::nullopt;
            guard_work += target.integer_operation_instructions(operation, {module.address_bits, false, imm}).value_or(1);
        } else ++guard_work;
    }
    if (guard_work / groups_estimate >= scalar_work - group_cost) return false;
    const auto continuing = b.binary(groups, truth, BinaryOperation::UnsignedLess, index, *safe_limit);
    // Charge the copied packed operations and their scalar addresses against
    // the peel budget. Only complete a peel together with a cheaper group.
    price.group_work = group_cost + guard_work / groups_estimate;
    price.static_work = body_cost;
    price.broadcasts = complete ? g.uniform_reads : 0;
    trial.blocks[groups.value].copies_priced = true;
    trial.blocks[term.value].copies_priced = true;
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
            if (id == nest.outputs.index) edge.value = *safe_limit;
        }
    }
    const auto& n = original.values[original_bound.value];
    if (*safe_limit == limit && n.kind == ValueKind::ConstantInteger && n.integer % lanes == 0)
        header.terminator.value = b.constant(outer.header, truth, 0);
    b.branch(pre, {groups}, original.blocks[pre.value].terminator.effect);
    b.branch(groups, {start, outer.header}, trial.blocks[groups.value].effect, continuing);
    b.branch(finish, {groups}, g.effect);
    kill_packed_debug_bindings(trial, outer, groups);
    blocks = {groups, start};
    if (!complete) blocks.insert(blocks.end(), {term, finish});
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
                                         dom, lanes, candidate, 1, blocks, rolled)) continue;
                bool fits = packed_output_pressure_fits(trial, module, target, options, blocks, candidate);
                if (options.peel_loops && options.peel_limit && options.peel_times > 1) {
                    auto best = rolled;
                    const auto limit = std::min({nest->trips, options.peel_times, options.peel_limit});
                    std::vector<unsigned> factors;
                    for (unsigned d = 1; d <= std::min(limit, nest->trips / d); ++d) {
                        if (nest->trips % d) continue;
                        if (d > 1) factors.push_back(d);
                        const auto q = nest->trips / d;
                        if (q > d && q <= limit) factors.push_back(q);
                    }
                    for (const unsigned copies : factors) {
                        auto expanded = function;
                        OutputPrice price;
                        if (build_output_groups(expanded, function, module, target, options, outer, *nest, uses,
                                                dom, lanes, candidate, copies, blocks, price) &&
                            price.static_work <= options.peel_limit &&
                            (price.group_work < best.group_work || (price.group_work == best.group_work &&
                             price.static_work < best.static_work)) &&
                            packed_output_pressure_fits(expanded, module, target, options, blocks, candidate,
                                options.move_loop_invariants ? price.broadcasts : 0)) {
                            best = price;
                            trial = std::move(expanded);
                            fits = true;
                        }
                    }
                }
                if (!fits) continue;
                function = std::move(trial);
                return true;
            }
        }
    }
    return false;
}

} // namespace cross::mir
