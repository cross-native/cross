// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "middle/mir_loop_shuffle.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {

using detail::incoming_from;
using detail::integer_bits;
using detail::LoopBuilder;
using K = ValueKind;
using B = BinaryOperation;
using C = CastOperation;
using O = CostedVectorOperation;

constexpr unsigned lanes = 8;

struct Stream {
    ValueId base;
    std::int64_t first;
};

struct ByteMap {
    const ManagedFunction& f;
    hir::Module& module;
    const Subtarget& target;
    const CanonicalLoop& loop;
    const UseLists& uses;
    ValueId index{}, start{}, bound{};
    BlockId latch{};
    std::optional<ValueId> recurrence{};
    std::vector<std::pair<ValueId, Stream>> loads{};
    Stream output{};
    std::array<ValueId, 2> phases{};
    std::uint32_t max_bound{INT32_MAX};

    const ManagedValue& get(ValueId id) const { return f.values[id.value]; }
    bool inside(ValueId id) const {
        const auto block = uses.definition_block(id);
        return block && loop.blocks.contains(block->value);
    }
    bool literal(ValueId id, unsigned n) const {
        const auto& v = get(id);
        return v.kind == K::ConstantInteger && !v.integer_high && v.integer == n;
    }

    // Recognize stride * i + displacement in the induction width. Bound
    // both the product and the displaced index before extending either.
    std::optional<Stream> stream(ValueId pointer, unsigned stride) {
        const auto& addr = get(pointer);
        if (addr.kind != K::IndexedAddress || inside(addr.operands[0])) return {};
        const auto base = addr.operands[0];
        const auto& ptr = module.type(get(base).type);
        if (ptr.address_space || !ptr.pointee || integer_bits(module, *ptr.pointee) != 8 ||
            hir::layout_size(module, *ptr.pointee, target.target()) != 1) return {};
        const auto& ext = get(addr.operands[1]);
        auto sub = ext.id;
        if (module.address_bits == 64) {
            if (ext.kind != K::Cast || (ext.cast != C::SignExtend && ext.cast != C::ZeroExtend)) return {};
            sub = ext.operands[0];
        } else if (ext.kind == K::Cast && ext.cast == C::Reinterpret) {
            sub = ext.operands[0];
        }
        if (integer_bits(module, get(sub).type) != 32) return {};
        std::int64_t offset = 0;
        const auto& add = get(sub);
        if (add.kind == K::Binary && (add.binary == B::Add || add.binary == B::Subtract) &&
            get(add.operands[1]).kind == K::ConstantInteger) {
            offset = static_cast<std::int32_t>(get(add.operands[1]).integer);
            if (add.binary == B::Subtract) offset = -offset;
            sub = add.operands[0];
        }
        if (stride == 2) {
            const auto& mul = get(sub);
            if (mul.kind != K::Binary) return {};
            auto left = mul.operands[0], right = mul.operands[1];
            if (mul.binary == B::Multiply && right == index) std::swap(left, right);
            if (left != index || !((mul.binary == B::Multiply && literal(right, 2)) ||
                                   (mul.binary == B::ShiftLeft && literal(right, 1)) ||
                                   (mul.binary == B::Add && right == index))) return {};
        } else if (sub != index) return {};
        const auto first = static_cast<std::int64_t>(get(start).integer) * stride + offset;
        if (first < 0 && module.address_bits == 64 && ext.cast == C::ZeroExtend) return {};
        const auto last = (INT32_MAX - std::max<std::int64_t>(0, offset)) / stride;
        max_bound = std::min(max_bound, static_cast<std::uint32_t>(last + 1));
        return Stream{base, first};
    }

    bool match() {
        if (loop.blocks.size() < 2 || loop.blocks.size() > 3 ||
            (module.address_bits != 32 && module.address_bits != 64)) return false;
        const auto& header = f.blocks[loop.header.value];
        const auto& term = header.terminator;
        if (header.copies_priced || header.predecessors.size() != 2 ||
            term.kind != TerminatorKind::ConditionalBranch || !term.value ||
            !loop.blocks.contains(term.successors[0].value) || loop.blocks.contains(term.successors[1].value))
            return false;
        const auto& test = get(*term.value);
        if (test.kind != K::Binary || (test.binary != B::SignedLess && test.binary != B::UnsignedLess))
            return false;
        index = test.operands[0];
        bound = test.operands[1];
        const auto& iv = get(index);
        if (iv.kind != K::Phi || uses.definition_block(index) != loop.header ||
            integer_bits(module, iv.type) != 32 || integer_bits(module, get(bound).type) != 32 ||
            (inside(bound) && get(bound).kind != K::ConstantInteger)) return false;
        const auto body = term.successors[0];
        latch = header.predecessors[0] == loop.preheader ? header.predecessors[1] : header.predecessors[0];
        const auto initial = incoming_from(iv, loop.preheader);
        const auto next = incoming_from(iv, latch);
        if (!initial || !next || get(*initial).kind != K::ConstantInteger ||
            get(*initial).integer > INT32_MAX ||
            get(*next).kind != K::Binary || get(*next).binary != B::Add ||
            get(*next).operands[0] != index || !literal(get(*next).operands[1], 1)) return false;
        start = *initial;
        for (const auto& label : f.labels) if (loop.blocks.contains(label.block.value)) return false;
        unsigned stores = 0;
        for (auto block : {loop.header, body, latch}) {
            const auto& bb = f.blocks[block.value];
            if (block != loop.header && (bb.predecessors.size() != 1 ||
                bb.terminator.kind != TerminatorKind::Branch ||
                bb.terminator.successors.front() != (block == latch ? loop.header : latch))) return false;
            for (auto id : bb.values) {
                const auto& v = get(id);
                if (v.rare->patch_sink || v.bit_field_region || v.is_volatile_access || v.partial_update_read ||
                    v.lane_access) return false;
                if (v.kind == K::Phi) {
                    if (block != loop.header) return false;
                    if (id == index) continue;
                    const auto update = incoming_from(v, latch);
                    if (recurrence || !update || !inside(*update) || !incoming_from(v, loop.preheader) ||
                        integer_bits(module, v.type) != 32) return false;
                    recurrence = id;
                } else if (v.kind == K::PointerLoad || v.kind == K::PointerStore) {
                    const bool store = v.kind == K::PointerStore;
                    if (block != body || v.access_offset.value_or(0) ||
                        integer_bits(module, store ? get(v.operands[1]).type : v.type) != 8)
                        return false;
                    const auto access = stream(v.operands[0], store ? 2 : 1);
                    if (!access) return false;
                    if (!store) loads.emplace_back(id, *access);
                    else {
                        if (stores >= 2) return false;
                        phases[stores++] = v.operands[1];
                        if (stores == 1) output = *access;
                        else {
                            if (output.base != access->base) return false;
                            if (access->first + 1 == output.first) {
                                output = *access;
                                std::swap(phases[0], phases[1]);
                            } else if (access->first != output.first + 1) return false;
                        }
                    }
                } else if (v.effect_input || v.effect_output ||
                           (v.kind != K::ConstantInteger && v.kind != K::Binary && v.kind != K::Cast &&
                            v.kind != K::IndexedAddress)) return false;
            }
            if (block == latch) break;
        }
        const auto minimum = get(start).integer + lanes;
        return stores == 2 && !loads.empty() && minimum <= max_bound &&
               (get(bound).kind != K::ConstantInteger ||
                (get(bound).integer >= minimum && get(bound).integer <= max_bound));
    }
};

// The vector agrees with the scalar in at least 'bits' low positions.
// A small bound on the absolute signed value also proves that extending
// the last lane reconstructs the full scalar on exit.
struct Pack {
    ValueId id;
    unsigned bits{16};
    unsigned magnitude{32768};
};

struct ByteGroup {
    const ByteMap& p;
    LoopBuilder b;
    const CompilerOptions& options;
    hir::Module& module{p.module};
    const Subtarget& target{p.target};
    BlockId pre{p.loop.preheader}, body{b.block()}, done{b.block()};
    EffectId effect{b.function.blocks[body.value].effect};
    hir::TypeId word{*module.builtin(BuiltinType::Uptr)};
    hir::TypeId half{*module.builtin(BuiltinType::I16)};
    hir::TypeId packed{module.vector_of(half, lanes)};
    std::unordered_map<std::uint32_t, Pack> values{};
    std::unordered_set<std::uint32_t> reads{};
    std::unordered_map<unsigned, ValueId> constants{};
    ValueId position{};
    unsigned scalar{}, work{}, setup{};

    bool charge(O op, bool once = false) {
        const auto code = target.vector_operation({op, 16, 16 * lanes, false, true});
        if (!code || code->empty()) return false;
        for (const auto insn : *code)
            (once ? setup : work) += std::max(1U, target.latency(insn));
        return true;
    }

    ValueId splat(BlockId at, ValueId x) {
        ManagedValue v;
        v.kind = K::Splat;
        v.type = packed;
        v.operands = {x};
        return b.append(at, std::move(v));
    }

    ValueId extract(BlockId at, ValueId x, unsigned index) {
        ManagedValue v;
        v.kind = K::ExtractElement;
        v.type = half;
        const auto lane = b.constant(at, word, index);
        v.operands = {x, lane};
        return b.append(at, std::move(v));
    }

    ValueId splice(ValueId previous, ValueId current) {
        const auto last = extract(body, previous, lanes - 1);
        auto result = splat(body, last);
        for (unsigned i = 1; i < lanes; ++i) {
            ManagedValue v;
            v.kind = K::InsertElement;
            v.type = packed;
            const auto lane = b.constant(body, word, i);
            const auto x = extract(body, current, i - 1);
            v.operands = {result, lane, x};
            result = b.append(body, std::move(v));
        }
        return result;
    }

    ValueId address(Stream stream, ValueId index, hir::TypeId type) {
        if (stream.first) {
            const auto delta = b.constant(body, word, static_cast<std::uint64_t>(stream.first));
            index = b.binary(body, word, B::Add, index, delta);
        }
        ManagedValue addr;
        addr.kind = K::IndexedAddress;
        addr.type = p.get(stream.base).type;
        addr.operands = {stream.base, index};
        const auto ptr = b.append(body, std::move(addr));
        return b.cast(body, module.pointer_to(type), C::Reinterpret, ptr);
    }

    std::optional<Pack> widen(ValueId id, C cast) {
        const auto it = std::ranges::find_if(p.loads, [&](const auto& x) { return x.first == id; });
        if (it == p.loads.end() || !reads.insert(id.value).second) return {};
        const bool sign = cast == C::SignExtend;
        if (!charge(sign ? O::SignExtendHalfWidth : O::ZeroExtendHalfWidth)) return {};
        const auto cost = target.memory_access_instructions(options, {lanes, 1, false, true});
        if (!cost) return {};
        work += cost;
        scalar += target.memory_access_instructions(options, {1, 1, false, false});
        const auto element = *module.builtin(sign ? BuiltinType::I8 : BuiltinType::U8);
        ManagedValue load;
        load.kind = K::PointerLoad;
        load.type = module.vector_of(element, lanes);
        load.memory_alignment = 1;
        load.operands = {address(it->second, position, load.type)};
        const auto bytes = b.operation(body, std::move(load), effect);
        return Pack{b.cast(body, packed, cast, bytes), 16, sign ? 128U : 255U};
    }

    std::optional<Pack> vector(ValueId id, unsigned depth = 0) {
        if (const auto it = values.find(id.value); it != values.end()) return it->second;
        const auto& v = p.get(id);
        if (depth > 128 || integer_bits(module, v.type) != 32) return {};
        Pack result;
        if (v.kind == K::ConstantInteger) {
            const auto k = static_cast<std::uint32_t>(v.integer);
            const auto low = k & 65535;
            if (!constants.contains(low)) {
                if (!charge(O::BroadcastWord, true)) return {};
                const auto x = b.constant(pre, half, low);
                constants.emplace(low, splat(pre, x));
            }
            result = {constants.at(low), 16, std::min({k, 0U - k, 32768U})};
        } else if (!p.inside(id)) {
            if (!charge(O::BroadcastWord, true)) return {};
            const auto x = b.cast(pre, half, C::Truncate, id);
            result.id = splat(pre, x);
        } else if (v.kind == K::Cast && (v.cast == C::SignExtend || v.cast == C::ZeroExtend)) {
            auto input = v.operands[0];
            const auto& source = p.get(input);
            if (source.kind == K::Cast && source.cast == C::Reinterpret) input = source.operands[0];
            const auto x = widen(input, v.cast);
            if (!x) return {};
            result = *x;
        } else if (v.kind == K::Cast && v.cast == C::Reinterpret) {
            const auto x = vector(v.operands[0], depth + 1);
            if (!x) return {};
            result = *x;
        } else if (v.kind == K::Binary) {
            O op;
            switch (v.binary) {
            case B::Add: op = O::Add; break;
            case B::Subtract: op = O::Subtract; break;
            case B::Multiply: op = O::Multiply; break;
            case B::BitAnd: op = O::BitAnd; break;
            case B::BitOr: op = O::BitOr; break;
            case B::BitXor: op = O::BitXor; break;
            case B::ShiftLeft: op = O::ShiftLeft; break;
            case B::ShiftRightArithmetic: op = O::ShiftRightArithmetic; break;
            case B::ShiftRightLogical: op = O::ShiftRightLogical; break;
            default: return {};
            }
            if (!charge(op)) return {};
            const auto left = vector(v.operands[0], depth + 1);
            if (!left) return {};
            if (op == O::ShiftLeft || op == O::ShiftRightArithmetic || op == O::ShiftRightLogical) {
                const auto& k = p.get(v.operands[1]);
                if (k.kind != K::ConstantInteger || k.integer_high || k.integer >= 16) return {};
                const auto n = static_cast<unsigned>(k.integer);
                const auto amount = b.constant(body, half, n);
                const auto shifts = splat(body, amount);
                result.id = b.binary(body, packed, v.binary, left->id, shifts);
                if (op == O::ShiftLeft) {
                    result.bits = std::min(16U, left->bits + n);
                    result.magnitude = std::min(32768U, left->magnitude << n);
                } else {
                    result.bits = left->bits - std::min(left->bits, n);
                }
            } else {
                const auto right = vector(v.operands[1], depth + 1);
                if (!right) return {};
                result.id = b.binary(body, packed, v.binary, left->id, right->id);
                result.bits = std::min(left->bits, right->bits);
                if (op == O::Add || op == O::Subtract)
                    result.magnitude = std::min(32768U, left->magnitude + right->magnitude);
                if (op == O::Multiply)
                    result.magnitude = std::min(32768U, left->magnitude * right->magnitude);
            }
            ++scalar;
        } else return {};
        values.emplace(id.value, result);
        return result;
    }

    ValueId guard(ValueId n) {
        const auto truth = *module.builtin(BuiltinType::Bool);
        const auto minimum = b.constant(pre, word, lanes);
        const auto maximum = b.constant(pre, word, p.max_bound - p.get(p.start).integer);
        auto safe = b.binary(pre, truth, B::UnsignedGreaterEqual, n, minimum);
        const auto require = [&](ValueId test) { safe = b.binary(pre, truth, B::BitAnd, safe, test); };
        require(b.binary(pre, truth, B::UnsignedLessEqual, n, maximum));
        const auto base = [&](Stream s) {
            const auto ptr = b.cast(pre, word, C::Reinterpret, s.base);
            if (!s.first) return ptr;
            const auto delta = b.constant(pre, word, static_cast<std::uint64_t>(s.first));
            return b.binary(pre, word, B::Add, ptr, delta);
        };
        const auto dst = base(p.output);
        const auto written = b.binary(pre, word, B::Add, n, n);
        // Check each read-only base once, including all its displacements.
        // Both modular distances must clear the opposing span.
        std::unordered_set<std::uint32_t> checked;
        for (const auto& [id, stream] : p.loads) {
            if (!checked.insert(stream.base.value).second) continue;
            auto low = stream.first, high = low;
            for (const auto& [other, access] : p.loads) {
                if (access.base != stream.base) continue;
                low = std::min(low, access.first);
                high = std::max(high, access.first);
            }
            const auto src = base({stream.base, low});
            auto read = n;
            if (high != low) {
                // The displacement span plus the trip count must fit
                // the address word before comparing modular distances.
                if (module.address_bits == 32) {
                    const auto room = b.constant(pre, word, UINT32_MAX - static_cast<std::uint32_t>(high - low));
                    require(b.binary(pre, truth, B::UnsignedLessEqual, n, room));
                }
                const auto delta = b.constant(pre, word, static_cast<std::uint64_t>(high - low));
                read = b.binary(pre, word, B::Add, n, delta);
            }
            const auto forward = b.binary(pre, word, B::Subtract, src, dst);
            const auto backward = b.binary(pre, word, B::Subtract, dst, src);
            require(b.binary(pre, truth, B::UnsignedGreaterEqual, forward, written));
            require(b.binary(pre, truth, B::UnsignedGreaterEqual, backward, read));
        }
        return safe;
    }

    bool store() {
        std::array<ValueId, 2> data;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& trunc = p.get(p.phases[i]);
            if (trunc.kind != K::Cast || trunc.cast != C::Truncate) return false;
            const auto x = vector(trunc.operands[0]);
            if (!x || x->bits < 8) return false;
            data[i] = x->id;
        }
        const auto write = target.memory_access_instructions(options, {lanes * 2, 1, true, true});
        if (!write || !charge(O::PackBytePairs) || !charge(O::BroadcastWord, true)) return false;
        scalar += 2 * target.memory_access_instructions(options, {1, 1, true, false});
        work += write;
        // Narrow modulo 256. The halfword store puts
        // the two low bytes in consecutive memory positions.
        if (target.target().data_layout.byte_order == ByteOrder::Big) std::swap(data[0], data[1]);
        const auto mask = b.constant(pre, half, 255);
        const auto masks = splat(pre, mask);
        const auto low = b.binary(body, packed, B::BitAnd, data[0], masks);
        const auto shift = b.constant(body, half, 8);
        const auto shifts = splat(body, shift);
        const auto high = b.binary(body, packed, B::ShiftLeft, data[1], shifts);
        const auto pairs = b.binary(body, packed, B::BitOr, low, high);
        const auto offset = b.binary(body, word, B::Add, position, position);
        ManagedValue store;
        store.kind = K::PointerStore;
        store.type = *module.builtin(BuiltinType::Void);
        store.operands = {address(p.output, offset, packed), pairs};
        store.memory_alignment = 1;
        b.operation(body, std::move(store), effect);
        return true;
    }

    bool emit() {
        auto& trial = b.function;
        const auto header = p.loop.header;
        const auto start = p.get(p.start).integer;
        auto bound = p.bound;
        if (p.inside(bound)) bound = b.constant(pre, p.get(bound).type, p.get(bound).integer);
        // Unsigned subtraction sends a negative bound or bound < start
        // past the maximum count, even with signed wrapping enabled.
        const auto limit = b.cast(pre, word, module.address_bits == 32 ? C::Reinterpret : C::ZeroExtend, bound);
        const auto first = b.constant(pre, word, start);
        const auto n = b.binary(pre, word, B::Subtract, limit, first);
        const auto safe = guard(n);
        const auto mask = b.constant(pre, word, ~(std::uint64_t{lanes} - 1));
        const auto end = b.binary(pre, word, B::BitAnd, n, mask);
        const auto zero = b.constant(pre, word, 0);
        const auto step = b.constant(pre, word, lanes);
        position = b.phi(body, word, {{pre, zero}, {body, {}}});
        if (p.recurrence) {
            const auto& phi = p.get(*p.recurrence);
            const auto initial = *incoming_from(phi, pre);
            const auto seed = b.cast(pre, half, C::Truncate, initial);
            if (!charge(O::BroadcastWord, true)) return false;
            const auto seeds = splat(pre, seed);
            const auto previous = b.phi(body, packed, {{pre, seeds}, {body, {}}});
            // Build the update before installing the phi mapping. A
            // dependence on either header phi makes this fail.
            const auto update = vector(*incoming_from(phi, p.latch));
            if (!update || update->bits < 16 || update->magnitude > INT16_MAX) return false;
            trial.values[previous.value].incoming[1].value = update->id;
            ValueId joined;
            if (charge(O::SplicePrevious)) {
                joined = splice(previous, update->id);
            } else {
                const auto indices = detail::previous_lanes(lanes);
                const LanePermutation slide{16, false, {indices.data(), lanes}};
                const auto code = target.lane_permutation(slide);
                if (!code) return false;
                for (const auto& op : code->steps) work += std::max(1U, target.latency(op.instruction));
                const std::array inputs{previous, update->id};
                joined = permute_lanes(trial, target, slide, inputs,
                    [&](ManagedValue op) { return b.append(body, std::move(op)); }, false);
            }
            values.emplace(phi.id.value, Pack{joined});
            const auto last = extract(done, update->id, lanes - 1);
            const auto carry = b.cast(done, phi.type, C::SignExtend, last);
            trial.values[phi.id.value].incoming.push_back({done, carry});
            setup += 4;
        }
        if (!store() || reads.size() != p.loads.size()) return false;
        const auto next = b.binary(body, word, B::Add, position, step);
        trial.values[position.value].incoming[1].value = next;
        const auto again = b.binary(body, *module.builtin(BuiltinType::Bool), B::UnsignedLess, next, end);
        const auto resume = b.binary(done, word, B::Add, end, first);
        const auto tail = b.cast(done, p.get(p.index).type,
                                 module.address_bits == 32 ? C::Reinterpret : C::Truncate, resume);
        trial.values[p.index.value].incoming.push_back({done, tail});
        auto& scalar_header = trial.blocks[header.value];
        std::erase(scalar_header.predecessors, pre);
        std::erase_if(trial.effects[scalar_header.effect.value].incoming,
                      [&](auto e) { return e.predecessor == pre; });
        scalar_header.copies_priced = true;
        trial.blocks[body.value].copies_priced = true;
        b.branch(pre, {body, header}, p.f.blocks[pre.value].terminator.effect, safe);
        b.branch(body, {body, done}, effect, again);
        b.branch(done, {header}, trial.blocks[done.value].effect);
        // Require the first full group to repay guards and exit costs
        // even for a dynamic count. Charge address and loop work on both.
        const auto& entry = trial.blocks[pre.value].values;
        for (auto i = p.f.blocks[pre.value].values.size(); i < entry.size(); ++i) {
            const auto& v = trial.values[entry[i].value];
            if (v.kind == K::Binary || (v.kind == K::Cast && v.cast != C::Reinterpret)) ++setup;
        }
        unsigned saves = 0;
        const std::array blocks{body};
        if (!packed_output_pressure_fits(trial, module, target, options, blocks, 128, 0, &saves)) return false;
        // Each iteration updates, tests and branches, and scales the
        // output index. The packed path adds entry and resume work.
        constexpr unsigned control = 4;
        if (setup + 2 * saves + work + control + 3 >= lanes * (scalar + control)) return false;
        kill_packed_debug_bindings(trial, p.loop, body);
        return true;
    }
};

} // namespace

bool vectorize_byte_map(ManagedFunction& function, hir::Module& module,
                        const Subtarget& target, const CompilerOptions& options,
                        const CanonicalLoop& loop, const UseLists& uses) {
    ByteMap plan{function, module, target, loop, uses};
    if (!plan.match()) return false;
    auto trial = function;
    LoopBuilder builder{trial, module, function.blocks[loop.header.value].location};
    ByteGroup group{plan, builder, options};
    if (!group.emit()) return false;
    function = std::move(trial);
    return true;
}

} // namespace cross::mir
