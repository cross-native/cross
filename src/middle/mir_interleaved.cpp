// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>

namespace cross::mir {
namespace {

using detail::incoming_from;
using detail::integer_bits;
using detail::LoopBuilder;
using K = ValueKind;
using B = BinaryOperation;
using O = CostedVectorOperation;

struct MapLoop {
    BlockId body;
    ValueId index;
    unsigned trips{};
    bool relative{};
    std::vector<ValueId> counters, loads, stores;
};

bool literal(const ManagedValue& v, unsigned n) {
    return v.kind == K::ConstantInteger && !v.integer_high && v.integer == n;
}

// One linear body, with only unit inductions carried around the loop.
// An end of start + N gives either N trips or none (if the end wrapped).
std::optional<MapLoop> map_loop(const ManagedFunction& f, const hir::Module& module,
                                const CanonicalLoop& loop, const UseLists& uses) {
    if (loop.blocks.size() < 2 || loop.blocks.size() > 3) return {};
    const auto& header = f.blocks[loop.header.value];
    const auto& term = header.terminator;
    if (header.predecessors.size() != 2 || header.copies_priced ||
        term.kind != TerminatorKind::ConditionalBranch || !term.value ||
        !loop.blocks.contains(term.successors[0].value) || loop.blocks.contains(term.successors[1].value))
        return {};
    const auto& test = f.values[term.value->value];
    if (test.kind != K::Binary || (test.binary != B::SignedLess && test.binary != B::UnsignedLess)) return {};
    const auto index = test.operands[0];
    const auto& phi = f.values[index.value];
    const auto start = incoming_from(phi, loop.preheader);
    if (phi.kind != K::Phi || !start || integer_bits(module, phi.type) < 32) return {};
    const auto& bound = f.values[test.operands[1].value];
    const bool relative = bound.kind == K::Binary && bound.binary == B::Add && bound.operands[0] == *start;
    if (!relative && !literal(f.values[start->value], 0)) return {};
    const auto& count = relative ? f.values[bound.operands[1].value] : bound;
    if (count.kind != K::ConstantInteger || count.integer_high || count.integer < 2 ||
        count.integer > INT32_MAX) return {};
    MapLoop plan{term.successors[0], index, static_cast<unsigned>(count.integer), relative, {}, {}, {}};
    const auto latch = header.predecessors[0] == loop.preheader ? header.predecessors[1] : header.predecessors[0];
    for (const auto& label : f.labels) if (loop.blocks.contains(label.block.value)) return {};
    for (auto block : {loop.header, plan.body, latch}) {
        const auto& bb = f.blocks[block.value];
        if (block != loop.header && (bb.predecessors.size() != 1 ||
            bb.terminator.kind != TerminatorKind::Branch ||
            bb.terminator.successors.front() != (block == latch ? loop.header : latch))) return {};
        for (auto id : bb.values) {
            const auto& v = f.values[id.value];
            if (v.patch_sink || v.bit_field_region || v.is_volatile_access) return {};
            if (v.kind == K::Phi) {
                const auto back = incoming_from(v, latch);
                if (block != loop.header || !back || !incoming_from(v, loop.preheader) ||
                    integer_bits(module, v.type) < 32) return {};
                const auto& update = f.values[back->value];
                if (update.kind != K::Binary || update.binary != B::Add || update.operands[0] != id ||
                    !literal(f.values[update.operands[1].value], 1)) return {};
                plan.counters.push_back(id);
                continue;
            }
            if (std::ranges::any_of(uses.uses(id), [&](const auto& u) {
                    return !loop.blocks.contains(u.block.value);
                })) return {};
            if (v.kind == K::PointerLoad || v.kind == K::PointerStore) {
                if (block != plan.body) return {};
                (v.kind == K::PointerLoad ? plan.loads : plan.stores).push_back(id);
                continue;
            }
            if (v.effect_input || v.effect_output) return {};
            switch (v.kind) {
            case K::ConstantInteger: case K::ConstantFloating: case K::SlotAddress: case K::GlobalAddress:
            case K::IndexedAddress: case K::Cast: case K::Binary: case K::Select: break;
            default: return {};
            }
        }
        if (block == latch) break;
    }
    if (plan.loads.empty() || plan.stores.empty() || std::ranges::find(plan.counters, index) == plan.counters.end())
        return {};
    return plan;
}

// Compare whole storage, never scalar offsets that may coincide on
// different iterations. Keep unknown pointer pairs scalar.
bool independent(const ManagedFunction& f, const hir::Module& module,
                 const MapLoop& plan, const AccessAnalysis& memory) {
    std::vector<MemoryAccess> stores;
    for (auto id : plan.stores) {
        auto write = memory.access(f.values[id.value]);
        if (!write || write->address.base == MemoryAddress::Base::Value) return false;
        write->address.offset = 0;
        write->address.index.reset();
        write->address.scale = 0;
        for (const auto& other : stores) if (memory.may_alias(*write, other)) return false;
        stores.push_back(*write);
    }
    for (auto id : plan.loads) {
        auto read = memory.access(f.values[id.value]);
        if (!read) return false;
        // An own slot that has not escaped at a pointer-returning call
        // cannot be reached through its result, even if the slot escapes
        // later in the loop. Follow only pointer-preserving operations.
        auto root = f.values[id.value].operands[0];
        while (true) {
            const auto& v = f.values[root.value];
            if (v.kind != K::IndexedAddress && !(v.kind == K::Cast && v.cast == CastOperation::Reinterpret))
                break;
            if (module.type(f.values[v.operands[0].value].type).kind != hir::Type::Kind::Pointer) break;
            root = v.operands[0];
        }
        if (f.values[root.value].kind == K::Call) read->point = root;
        read->address.offset = 0;
        read->address.index.reset();
        read->address.scale = 0;
        for (const auto& write : stores) if (memory.may_alias(write, *read)) return false;
    }
    return true;
}

struct Fields {
    ValueId base, index;
    std::uint64_t offset{};
    unsigned stride{};
};

struct MapGroup {
    LoopBuilder b;
    const ManagedFunction& f;
    hir::Module& module;
    const Subtarget& target;
    const CompilerOptions& options;
    const UseLists& uses;
    const CanonicalLoop& loop;
    const MapLoop& plan;
    const unsigned lanes;
    BlockId at;
    EffectId effect;
    hir::TypeId packed;
    using Values = std::unordered_map<std::uint32_t, ValueId>;
    std::array<Values, 4> copies{};
    Values vectors{};
    std::unordered_set<std::uint32_t> reads{};
    unsigned scalar{}, work{}, setup{};

    bool inside(ValueId id) const {
        const auto block = uses.definition_block(id);
        return block && loop.blocks.contains(block->value);
    }
    bool price(O op) {
        const auto cost = target.vector_operation({op, 32, lanes * 32, true});
        if (!cost || cost->empty()) return false;
        work += static_cast<unsigned>(cost->size());
        return true;
    }
    unsigned memory(unsigned bytes, unsigned alignment, bool store, bool vector) const {
        return target.memory_access_instructions(options, {bytes, alignment, store, vector});
    }

    // Clone the scalar address graph per lane, sharing it across all byte
    // streams. In particular, a select or run-time scale stays scalar.
    std::optional<ValueId> copy(ValueId id, unsigned lane) {
        if (!inside(id)) return id;
        auto& known = copies[lane];
        if (const auto it = known.find(id.value); it != known.end()) return it->second;
        auto v = f.values[id.value];
        if (v.kind == K::Phi) {
            const auto step = b.constant(at, v.type, lane);
            const auto next = b.binary(at, v.type, B::Add, copies[0].at(id.value), step);
            known.emplace(id.value, next);
            ++work;
            return next;
        }
        if (v.effect_input || v.effect_output || v.kind == K::PointerLoad || v.kind == K::PointerStore)
            return {};
        for (auto& operand : v.operands) {
            auto x = copy(operand, lane);
            if (!x) return {};
            operand = *x;
        }
        const auto result = b.append(at, std::move(v));
        known.emplace(id.value, result);
        return result;
    }

    // Affine in the original index width. No intermediate extension or
    // narrowing is allowed inside this modular expression.
    std::optional<unsigned> step(ValueId id, unsigned depth = 0) const {
        if (depth > 8) return {};
        const auto& v = f.values[id.value];
        if (!inside(id) || v.kind == K::ConstantInteger) return 0;
        if (v.kind == K::Phi) return 1;
        if (v.kind != K::Binary || (v.binary != B::Add && v.binary != B::Multiply)) return {};
        const auto left = step(v.operands[0], depth + 1);
        if (!left) return {};
        if (v.binary == B::Multiply) {
            const auto& scale = f.values[v.operands[1].value];
            if (scale.kind != K::ConstantInteger || scale.integer_high || scale.integer > 4 || *left * scale.integer > 4) return {};
            return *left * static_cast<unsigned>(scale.integer);
        }
        const auto right = step(v.operands[1], depth + 1);
        if (!right || *left + *right > 4) return {};
        return *left + *right;
    }

    std::optional<Fields> fields(ValueId pointer) const {
        const auto& addr = f.values[pointer.value];
        if (addr.kind != K::IndexedAddress) return {};
        const auto& type = module.type(addr.type);
        if (type.address_space || !type.pointee || module.type(*type.pointee).is_atomic ||
            hir::layout_size(module, *type.pointee, target.target()) != 4) return {};
        auto index = addr.operands[1];
        const auto& ext = f.values[index.value];
        if (ext.kind == K::Cast && (ext.cast == CastOperation::SignExtend ||
            ext.cast == CastOperation::ZeroExtend)) index = ext.operands[0];
        const auto bits = integer_bits(module, f.values[index.value].type);
        if (bits < 32) return {};
        // A defined access from the start of a small array has a small
        // nonnegative subscript. A group cannot cross a sign or wrap boundary.
        auto base = addr.operands[0];
        while (f.values[base.value].kind == K::Cast && f.values[base.value].cast == CastOperation::Reinterpret)
            base = f.values[base.value].operands.front();
        const auto& storage = f.values[base.value];
        if (storage.kind != K::SlotAddress || !storage.slot) return {};
        const auto bytes = hir::layout_size(module, f.slots[storage.slot->value].type, target.target());
        if (!bytes || *bytes > INT32_MAX) return {};
        const auto stride = step(index);
        if (!stride) return {};
        std::uint64_t offset = 0;
        const auto& add = f.values[index.value];
        if (add.kind == K::Binary && add.binary == B::Add) {
            const auto& rhs = f.values[add.operands[1].value];
            if (rhs.kind == K::ConstantInteger) {
                offset = rhs.integer;
                index = add.operands[0];
            }
        }
        return Fields{addr.operands[0], index, offset, *stride};
    }

    ValueId pack(hir::TypeId type, const std::array<ValueId, 4>& elements) {
        ManagedValue v;
        v.kind = K::Splat;
        v.type = type;
        v.operands = {elements[0]};
        auto result = b.append(at, v);
        for (unsigned i = 1; i < lanes; ++i) {
            const auto lane = b.constant(at, *module.builtin(BuiltinType::Uptr), i);
            v.kind = K::InsertElement;
            v.operands = {result, lane, elements[i]};
            result = b.append(at, v);
        }
        return result;
    }

    ValueId unzip(ValueId a, ValueId c, unsigned odd) {
        std::array<ValueId, 4> elements;
        for (unsigned i = 0; i < lanes; ++i) {
            ManagedValue extract;
            extract.type = *module.builtin(BuiltinType::F32);
            extract.kind = K::ExtractElement;
            const auto k = b.constant(at, *module.builtin(BuiltinType::Uptr), (2 * i + odd) % lanes);
            extract.operands = {i < lanes / 2 ? a : c, k};
            elements[i] = b.append(at, std::move(extract));
        }
        return pack(packed, elements);
    }

    // Require one read of every field. The packed footprint is then
    // exactly the union of the original accesses, including at the tail.
    bool columns(ValueId first) {
        auto read = f.values[first.value];
        const auto addr = read.operands.front();
        const auto group = fields(addr);
        if (!group || (group->stride != 2 && group->stride != 4)) return false;
        const auto n = group->stride;
        if (!price(n == 2 ? O::DeinterleaveTwo : O::DeinterleaveFour)) return false;
        const auto alignment = read.memory_alignment ? read.memory_alignment : 4;
        const auto cost = memory(lanes * 4, alignment, false, true);
        if (!cost) return false;
        work += n * cost;
        scalar += n * memory(4, alignment, false, false);
        std::array<ValueId, 4> members{};
        unsigned mask = 0;
        for (auto id : plan.loads) {
            const auto& v = f.values[id.value];
            if (v.type != read.type || vectors.contains(id.value)) continue;
            const auto field = fields(v.operands[0]);
            if (!field || field->base != group->base || field->index != group->index ||
                field->stride != n || field->offset < group->offset || field->offset - group->offset >= n)
                continue;
            const auto k = static_cast<unsigned>(field->offset - group->offset);
            if (mask & (1U << k)) return false;
            mask |= 1U << k;
            members[k] = id;
        }
        if (mask != (1U << n) - 1) return false;
        const auto base = copy(addr, 0);
        if (!base) return false;
        const auto load = [&](unsigned offset, bool row) {
            auto address = *base;
            if (offset) {
                auto displaced = f.values[addr.value];
                const auto delta = b.constant(at, *module.builtin(BuiltinType::Uptr), offset);
                displaced.operands = {address, delta};
                address = b.append(at, std::move(displaced));
            }
            if (row) {
                read.type = packed;
                address = b.cast(at, module.pointer_to(packed), CastOperation::Reinterpret, address);
            }
            read.memory_alignment = std::min(4U, alignment);
            read.operands = {address};
            read.type_classes = 0;
            read.access_offset.reset();
            read.access_record.reset();
            return b.operation(at, read, effect);
        };
        std::array<ValueId, 4> columns;
        if (lanes == 2) {
            // Pairs expose complete structure loads to native lane packing.
            for (unsigned k = 0; k < n; ++k) {
                const auto low = load(k, false);
                const auto high = load(k + n, false);
                columns[k] = pack(packed, {low, high, {}, {}});
            }
        } else {
            std::array<ValueId, 4> rows;
            for (unsigned k = 0; k < n; ++k) rows[k] = load(k * lanes, true);
            for (unsigned k = 0; k < n; k += 2) {
                columns[k] = unzip(rows[k], rows[k + 1], 0);
                columns[k + 1] = unzip(rows[k], rows[k + 1], 1);
            }
            if (n == 4) {
                rows = columns;
                for (unsigned k = 0; k < 4; ++k)
                    columns[k] = unzip(rows[k % 2], rows[k % 2 + 2], k / 2);
            }
        }
        for (unsigned k = 0; k < n; ++k) {
            vectors.emplace(members[k].value, columns[k]);
            reads.insert(members[k].value);
        }
        return true;
    }

    std::optional<ValueId> vector(ValueId id) {
        if (const auto it = vectors.find(id.value); it != vectors.end()) return it->second;
        const auto& v = f.values[id.value];
        if (module.unqualified(v.type) != *module.builtin(BuiltinType::F32)) return {};
        ValueId result;
        if (!inside(id) || v.kind == K::ConstantFloating) {
            const auto value = inside(id) ? b.append(loop.preheader, v) : id;
            ManagedValue splat;
            splat.kind = K::Splat;
            splat.type = packed;
            splat.operands = {value};
            result = b.append(loop.preheader, std::move(splat));
            ++setup;
        } else if (v.kind == K::PointerLoad) {
            if (!columns(id)) return {};
            return vectors.at(id.value);
        } else if (v.kind == K::Cast && v.cast == CastOperation::UnsignedIntegerToFloat) {
            auto read = f.values[v.operands.front().value];
            if (read.kind != K::PointerLoad || !inside(read.id) ||
                module.unqualified(read.type) != *module.builtin(BuiltinType::U8) ||
                !price(O::PackSignedToFloat)) return {};
            const auto addr = read.operands[0];
            const auto word = *module.builtin(BuiltinType::I32);
            std::array<ValueId, 4> words;
            for (unsigned i = 0; i < lanes; ++i) {
                const auto pointer = copy(addr, i);
                if (!pointer) return {};
                read.operands = {*pointer};
                const auto byte = b.operation(at, read, effect);
                words[i] = b.cast(at, word, CastOperation::ZeroExtend, byte);
            }
            // A zero-extended byte is exactly representable as signed i32.
            const auto values = pack(module.vector_of(word, lanes), words);
            result = b.cast(at, packed, CastOperation::SignedIntegerToFloat, values);
            if (!reads.insert(read.id.value).second) return {};
            ++scalar;
        } else if (v.kind == K::Binary) {
            if (v.binary != B::Add && v.binary != B::Subtract && v.binary != B::Multiply) return {};
            if (!price(v.binary == B::Add ? O::Add : v.binary == B::Subtract ? O::Subtract : O::Multiply))
                return {};
            const auto left = vector(v.operands[0]);
            const auto right = vector(v.operands[1]);
            if (!left || !right) return {};
            result = b.binary(at, packed, v.binary, *left, *right);
            ++scalar;
        } else return {};
        vectors.emplace(id.value, result);
        return result;
    }

    bool emit() {
        for (auto id : plan.stores) {
            auto store = f.values[id.value];
            const auto dest = fields(store.operands.front());
            if (!dest || dest->stride != 1) return false;
            const auto data = vector(store.operands[1]);
            const auto address = copy(store.operands[0], 0);
            if (!data || !address) return false;
            const auto alignment = store.memory_alignment ? store.memory_alignment : 4;
            const auto cost = memory(lanes * 4, alignment, true, true);
            if (!cost) return false;
            work += cost;
            scalar += memory(4, alignment, true, false);
            const auto pointer = b.cast(at, module.pointer_to(packed), CastOperation::Reinterpret, *address);
            store.operands = {pointer, *data};
            store.memory_alignment = alignment;
            store.type_classes = 0;
            store.access_offset.reset();
            store.access_record.reset();
            b.operation(at, std::move(store), effect);
        }
        // The scalar gathers and their address graphs cost the same on
        // both sides. Charge lane offsets, splats and the extra exit test.
        const auto groups = plan.trips / lanes;
        return reads.size() == plan.loads.size() && (work + 2) * std::uint64_t{groups} + setup + 2 <
            (scalar + 2) * std::uint64_t{groups} * lanes;
    }
};

bool build_map(ManagedFunction& trial, const ManagedFunction& f, hir::Module& module,
               const Subtarget& target, const CompilerOptions& options,
               const CanonicalLoop& loop, const UseLists& uses, const MapLoop& plan, unsigned lanes) {
    const auto pre = loop.preheader;
    LoopBuilder b{trial, module, f.blocks[plan.body.value].location};
    const auto head = b.block();
    const auto body = b.block();
    const auto packed = module.vector_of(*module.builtin(BuiltinType::F32), lanes);
    MapGroup g{b, f, module, target, options, uses, loop, plan, lanes, body,
               trial.blocks[body.value].effect, packed};
    for (auto id : plan.counters) {
        const auto& phi = f.values[id.value];
        const auto initial = *incoming_from(phi, pre);
        const auto group = b.phi(head, phi.type, {{pre, initial}, {body, {}}});
        g.copies[0].emplace(id.value, group);
    }
    if (!g.emit()) return false;
    const auto& index = f.values[plan.index.value];
    const auto count = b.constant(pre, index.type, plan.trips - plan.trips % lanes);
    const auto limit = plan.relative
        ? b.binary(pre, index.type, B::Add, *incoming_from(index, pre), count) : count;
    const auto& test = f.values[f.blocks[loop.header.value].terminator.value->value];
    const auto more = b.binary(head, test.type, test.binary, g.copies[0].at(plan.index.value), limit);
    auto& header = trial.blocks[loop.header.value];
    std::erase(header.predecessors, pre);
    std::erase_if(trial.effects[header.effect.value].incoming, [&](auto e) { return e.predecessor == pre; });
    for (auto id : plan.counters) {
        const auto group = g.copies[0].at(id.value);
        const auto type = f.values[id.value].type;
        const auto step = b.constant(body, type, lanes);
        const auto next = b.binary(body, type, B::Add, group, step);
        trial.values[group.value].incoming[1].value = next;
        for (auto& edge : trial.values[id.value].incoming)
            if (edge.predecessor == pre) edge = {head, group};
    }
    if (plan.trips % lanes == 0) header.terminator.value = b.constant(loop.header, test.type, 0);
    trial.blocks[head.value].copies_priced = true;
    b.branch(pre, {head}, f.blocks[pre.value].terminator.effect);
    b.branch(head, {body, loop.header}, trial.blocks[head.value].effect, more);
    b.branch(body, {head}, g.effect);
    kill_packed_debug_bindings(trial, loop, head);
    return true;
}

} // namespace

bool vectorize_interleaved_loops(ManagedFunction& function, hir::Module& module,
                                 const Subtarget& target, const CompilerOptions& options,
                                 std::span<const CanonicalLoop> loops, const UseLists& uses) {
    if (!options.vector_combine || !options.machine_combine || !options.machine_dce ||
        !options.register_allocation ||
        exception_behavior(function, module, options.floating_environment) != floating::ExceptionBehavior::Ignore)
        return false;
    const auto bits = preferred_vector_bits(target, options, true, 32);
    if (bits < 64) return false;
    for (const auto& loop : loops) {
        const auto plan = map_loop(function, module, loop, uses);
        if (!plan || std::ranges::any_of(plan->stores, [&](auto id) {
            const auto data = function.values[id.value].operands[1];
            return module.unqualified(function.values[data.value].type) != *module.builtin(BuiltinType::F32);
        })) continue;
        if (!independent(function, module, *plan, AccessAnalysis(function, module, target.target()))) continue;
        for (const auto lanes : {4U, 2U}) {
            if (lanes == 2 && !options.tree_slp_vectorize) continue;
            if (lanes * 32 > bits || plan->trips < lanes || (plan->relative && plan->trips % lanes)) continue;
            auto trial = function;
            if (!build_map(trial, function, module, target, options, loop, uses, *plan, lanes)) continue;
            function = std::move(trial);
            return true;
        }
    }
    return false;
}

} // namespace cross::mir
