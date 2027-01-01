// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "middle/mir_loop_shuffle.hpp"
#include "middle/mir_loop_vectorize.hpp"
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
    std::optional<ValueId> pitch{};
};

bool literal(const ManagedValue& v, unsigned n) {
    return v.kind == K::ConstantInteger && !v.integer_high && v.integer == n;
}

// Unit steps or a single induction visiting a fixed number of rows.
// The pitch and the product are checked for overlap and wrap before
// a non-unit step can be used.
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
    const auto latch = header.predecessors[0] == loop.preheader ? header.predecessors[1] : header.predecessors[0];
    const auto next = incoming_from(phi, latch);
    if (!next) return {};
    const auto& increment = f.values[next->value];
    if (increment.kind != K::Binary || increment.binary != B::Add || increment.operands[0] != index) return {};
    const auto& step = f.values[increment.operands[1].value];
    MapLoop plan{term.successors[0], index, 0, relative, {}, {}, {}};
    const auto trips = [&](const auto& v) {
        return v.kind == K::ConstantInteger && !v.integer_high && v.integer >= 2 && v.integer <= INT32_MAX;
    };
    if (literal(step, 1)) {
        if (!trips(count)) return {};
        plan.trips = static_cast<unsigned>(count.integer);
    } else {
        const auto def = uses.definition_block(step.id);
        if (relative || integer_bits(module, phi.type) != 32 ||
            (def && loop.blocks.contains(def->value) && !trips(step)))
            return {};
        if (trips(step) && trips(count) && count.integer % step.integer == 0) {
            plan.trips = static_cast<unsigned>(count.integer / step.integer);
        } else if (count.kind == K::Binary && count.binary == B::Multiply &&
                   count.operands[0] == step.id && trips(f.values[count.operands[1].value])) {
            plan.trips = static_cast<unsigned>(f.values[count.operands[1].value].integer);
        } else return {};
        plan.pitch = step.id;
    }
    for (const auto& label : f.labels) if (loop.blocks.contains(label.block.value)) return {};
    for (auto block : {loop.header, plan.body, latch}) {
        const auto& bb = f.blocks[block.value];
        if (block != loop.header && (bb.predecessors.size() != 1 ||
            bb.terminator.kind != TerminatorKind::Branch ||
            bb.terminator.successors.front() != (block == latch ? loop.header : latch))) return {};
        for (auto id : bb.values) {
            const auto& v = f.values[id.value];
            if (v.rare->patch_sink || v.bit_field_region || v.is_volatile_access) return {};
            if (v.kind == K::Phi) {
                const auto back = incoming_from(v, latch);
                if (block != loop.header || !back || !incoming_from(v, loop.preheader) ||
                    integer_bits(module, v.type) < 32) return {};
                const auto& update = f.values[back->value];
                if (update.kind != K::Binary || update.binary != B::Add || update.operands[0] != id ||
                    (id != index && (plan.pitch || !literal(f.values[update.operands[1].value], 1)))) return {};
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
        // Two variable indices can stop decomposition before the
        // parameter. The check below only needs the underlying object.
        if (f.values[root.value].kind == K::Parameter) read->address = memory.decompose(root);
        read->address.offset = 0;
        read->address.index.reset();
        read->address.scale = 0;
        for (const auto& write : stores) if (memory.may_alias(write, *read)) return false;
    }
    return true;
}

// An in-place column map has addresses base[i + k * pitch]. Checking
// pitch once separates all rows and keeps the subscript in range even
// when its arithmetic is narrower than the address.
struct Rows {
    ValueId pitch;
    unsigned last;
};

std::optional<Rows> in_place_map(const ManagedFunction& f, hir::Module& module,
                                 const TargetInfo& target, hir::TypeId element, MapLoop& plan,
                                 const CanonicalLoop& loop, const UseLists& uses) {
    if (plan.relative || plan.counters.size() != 1 ||
        (module.address_bits != 64 && module.address_bits != 32) ||
        integer_bits(module, f.values[plan.index.value].type) != 32) return {};
    const auto inside = [&](ValueId id) {
        const auto block = uses.definition_block(id);
        return block && loop.blocks.contains(block->value);
    };
    const auto fields = plan.loads.size();
    if (plan.pitch && fields != plan.stores.size()) return {};
    std::vector<bool> read, written;
    if (plan.pitch) {
        read.resize(fields);
        written.resize(fields);
    }
    std::optional<ValueId> base, pitch;
    unsigned last = 0;
    bool writing = false;
    for (auto id : f.blocks[plan.body.value].values) {
        const auto& access = f.values[id.value];
        if (access.kind != K::PointerStore && access.kind != K::PointerLoad) continue;
        if (access.kind == K::PointerStore) writing = true;
        else if (writing) return {};
        const auto& addr = f.values[access.operands.front().value];
        if (addr.kind != K::IndexedAddress || inside(addr.operands[0]) ||
            (base && *base != addr.operands[0])) return {};
        base = addr.operands[0];
        const auto& type = module.type(addr.type);
        if (addr.type != f.values[base->value].type || type.address_space || !type.pointee ||
            module.type(*type.pointee).is_atomic || module.unqualified(*type.pointee) != element ||
            hir::layout_size(module, element, target) != 4) return {};
        if (access.kind == K::PointerLoad && module.unqualified(access.type) != element) return {};
        const auto& ext = f.values[addr.operands[1].value];
        if (module.address_bits == 64 && (ext.kind != K::Cast ||
            (ext.cast != CastOperation::SignExtend && ext.cast != CastOperation::ZeroExtend))) return {};
        const auto& index = module.address_bits == 64 ? f.values[ext.operands[0].value] : ext;
        if (plan.pitch) {
            // Dense rows with addresses base[i + field]. Every field
            // must appear once on each side, in any order. Keep the
            // accesses in field order for both transposes.
            unsigned field = 0;
            if (index.id != plan.index) {
                if (index.kind != K::Binary || index.binary != B::Add || index.operands[0] != plan.index ||
                    integer_bits(module, index.type) != 32) return {};
                const auto& n = f.values[index.operands[1].value];
                if (n.kind != K::ConstantInteger || n.integer_high || n.integer >= fields) return {};
                field = static_cast<unsigned>(n.integer);
            }
            auto& seen = writing ? written : read;
            if (seen[field]) return {};
            seen[field] = true;
            (writing ? plan.stores : plan.loads)[field] = id;
            continue;
        }
        if (index.id == plan.index) continue;
        if (index.kind != K::Binary || index.binary != B::Add ||
            integer_bits(module, index.type) != 32) return {};
        auto delta = index.operands[1];
        if (delta == plan.index) delta = index.operands[0];
        else if (index.operands[0] != plan.index) return {};
        const auto& product = f.values[delta.value];
        unsigned row = 1;
        if (product.kind == K::Binary && product.binary == B::Multiply) {
            const auto& factor = f.values[product.operands[1].value];
            if (factor.kind != K::ConstantInteger || factor.integer > INT32_MAX) return {};
            row = static_cast<unsigned>(factor.integer);
            delta = product.operands[0];
        }
        if (inside(delta) || integer_bits(module, f.values[delta.value].type) != 32 ||
            (pitch && *pitch != delta)) return {};
        pitch = delta;
        last = std::max(last, row);
    }
    if (plan.pitch) return Rows{*plan.pitch, plan.trips - 1};
    if (!pitch || !last) return {};
    return Rows{*pitch, last};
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

    std::vector<ValueId> columns(const detail::Transpose& layout, std::vector<ValueId> rows, bool fp) {
        return layout.emit(b.function, target, 32, fp, lanes, std::move(rows), [&](ManagedValue v) {
            return b.append(at, std::move(v));
        });
    }

    // Require one read of every field. The packed footprint is then
    // exactly the union of the original accesses, including at the tail.
    bool columns(ValueId first) {
        auto read = f.values[first.value];
        const auto addr = read.operands.front();
        const auto group = fields(addr);
        if (!group || (group->stride != 2 && group->stride != 4)) return false;
        const auto n = group->stride;
        detail::Transpose layout;
        if (!layout.plan(target, 32, true, lanes, n, false, {})) return false;
        const auto alignment = read.memory_alignment ? read.memory_alignment : 4;
        const auto cost = memory(lanes * 4, alignment, false, true);
        if (!cost) return false;
        const auto price = target.target().cost_model.interleaved_access;
        const auto tuple = price ? price(target, options, {lanes * 4, alignment, false, true}, n, 4)
                                 : InterleavedAccessCost{};
        const auto ordinary = (tuple.ordinary ? tuple.ordinary : n * cost) + layout.issue;
        layout.structure = tuple.structure && tuple.structure <= ordinary;
        work += layout.structure ? tuple.structure : ordinary;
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
        std::vector<ValueId> rows;
        for (unsigned k = 0; k < n; ++k) {
            auto address = *base;
            if (k) {
                auto displaced = f.values[addr.value];
                const auto delta = b.constant(at, *module.builtin(BuiltinType::Uptr), k * lanes);
                displaced.operands = {address, delta};
                address = b.append(at, std::move(displaced));
            }
            read.type = packed;
            read.memory_alignment = std::min(4U, alignment);
            read.operands = {b.cast(at, module.pointer_to(packed), CastOperation::Reinterpret, address)};
            read.type_classes = 0;
            read.access_offset.reset();
            read.access_record.reset();
            if (layout.structure) read.rare.edit().interleave = k ? 0 : n;
            rows.push_back(b.operation(at, read, effect));
        }
        const auto result = columns(layout, std::move(rows), true);
        for (unsigned k = 0; k < n; ++k) {
            vectors.emplace(members[k].value, result[k]);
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

    // A square tile is its own transpose. Use the cheaper direction
    // on this target for both sides of the arithmetic graph.
    bool tiles(bool fp, ValueId pitch, const auto& compute) {
        detail::Transpose layout, other;
        const bool first = layout.plan(target, 32, fp, lanes, lanes, true, {});
        if (other.plan(target, 32, fp, lanes, lanes, false, {}) && (!first || other.issue < layout.issue))
            layout = std::move(other);
        else if (!first) return false;
        const auto type = f.values[plan.index.value].type;
        for (unsigned i = 1; i < lanes; ++i) {
            const auto prior = copies[i - 1].at(plan.index.value);
            copies[i].emplace(plan.index.value, b.binary(at, type, B::Add, prior, pitch));
        }
        setup += 5;
        // Two shuffled temporaries can overlap the live input columns.
        // Charge a spill and a reload for each excess vector.
        const auto capacity = packed_output_registers(f, module, target, options, lanes * 32);
        const auto held = static_cast<unsigned>(plan.loads.size()) + 2;
        if (held > capacity) work += 2 * (held - capacity);
        work += lanes; // Advance the row pointers.
        for (bool store : {false, true}) {
            const auto& ops = store ? plan.stores : plan.loads;
            for (unsigned base = 0; base < ops.size(); base += lanes) {
                std::vector<ValueId> data(lanes);
                if (store) {
                    for (unsigned i = 0; i < lanes; ++i) {
                        const auto x = compute(f.values[ops[base + i].value].operands[1]);
                        if (!x) return false;
                        data[i] = *x;
                    }
                    data = columns(layout, std::move(data), fp);
                }
                work += layout.issue;
                auto op = f.values[ops[base].value];
                const auto addr = op.operands[0];
                const auto align = op.memory_alignment ? op.memory_alignment : 4;
                const auto cost = memory(lanes * 4, align, store, true);
                if (!cost) return false;
                work += lanes * cost;
                scalar += lanes * memory(4, align, store, false);
                if (!store) op.type = packed;
                op.memory_alignment = align;
                op.type_classes = 0;
                op.access_offset.reset();
                op.access_record.reset();
                for (unsigned i = 0; i < lanes; ++i) {
                    const auto address = copy(addr, i);
                    if (!address) return false;
                    op.operands[0] = b.cast(at, module.pointer_to(packed), CastOperation::Reinterpret, *address);
                    if (store) op.operands[1] = data[i];
                    data[i] = b.operation(at, op, effect);
                }
                if (!store) {
                    data = columns(layout, std::move(data), fp);
                    for (unsigned i = 0; i < lanes; ++i) vectors.emplace(ops[base + i].value, data[i]);
                }
            }
        }
        return profitable();
    }

    bool emit(bool rows, const auto& compute) {
        // In-place maps read the entire group before writing any row.
        if (rows) {
            setup += 4;
            for (auto id : plan.loads) {
                auto read = f.values[id.value];
                const auto address = copy(read.operands[0], 0);
                if (!address) return false;
                const auto alignment = read.memory_alignment ? read.memory_alignment : 4;
                const auto cost = memory(lanes * 4, alignment, false, true);
                if (!cost) return false;
                work += cost;
                scalar += memory(4, alignment, false, false);
                read.type = packed;
                const auto pointer = b.cast(at, module.pointer_to(packed), CastOperation::Reinterpret, *address);
                read.operands = {pointer};
                read.memory_alignment = alignment;
                read.type_classes = 0;
                read.access_offset.reset();
                read.access_record.reset();
                const auto value = b.operation(at, std::move(read), effect);
                vectors.emplace(id.value, value);
                reads.insert(id.value);
            }
        }
        for (auto id : plan.stores) {
            auto store = f.values[id.value];
            if (!rows) {
                const auto dest = fields(store.operands.front());
                if (!dest || dest->stride != 1) return false;
            }
            const auto data = compute(store.operands[1]);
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
        return reads.size() == plan.loads.size() && profitable();
    }

    bool profitable() const {
        const auto groups = plan.trips / lanes;
        return (work + 2) * std::uint64_t{groups} + setup + 2 <
            (scalar + 2) * std::uint64_t{groups} * lanes;
    }
};

// Counted maps carry a read pointer advancing by a complete record and
// a write pointer advancing by an invariant number of bytes. Within each
// iteration every output byte is written once. Between iterations only
// stores may overlap, so issue the stores in the original order.
struct RecordMap {
    MapLoop map{};
    BlockId latch;
    ValueId input, output;
    unsigned alignment{4};
};

std::optional<RecordMap> record_map(const ManagedFunction& f, hir::Module& module,
                                    const TargetInfo& target, const CanonicalLoop& loop,
                                    const UseLists& uses) {
    const auto& head = f.blocks[loop.header.value];
    const bool rotated = head.terminator.kind == TerminatorKind::Branch;
    if (loop.blocks.size() != (rotated ? 2U : 3U) || head.copies_priced ||
        head.predecessors.size() != 2 ||
        (!rotated && head.terminator.kind != TerminatorKind::ConditionalBranch)) return {};
    const auto body = rotated ? loop.header : head.terminator.successors[0];
    const auto& rows = f.blocks[body.value];
    if (!loop.blocks.contains(body.value) || rows.terminator.kind != TerminatorKind::Branch ||
        (!rotated && rows.predecessors.size() != 1)) return {};
    const auto latch = rows.terminator.successors[0];
    if (!loop.blocks.contains(latch.value) || latch == body || latch == loop.header) return {};
    const auto& tail = f.blocks[latch.value];
    const auto& term = rotated ? tail.terminator : head.terminator;
    if (tail.predecessors.size() != 1 || term.kind != TerminatorKind::ConditionalBranch ||
        (!rotated && tail.terminator.kind != TerminatorKind::Branch) ||
        tail.terminator.successors[0] != loop.header ||
        loop.blocks.contains(term.successors[1].value) || !term.value) return {};
    const auto& test = f.values[term.value->value];
    if (test.kind != K::Binary || (test.binary != B::SignedLess && test.binary != B::UnsignedLess)) return {};
    const auto& count = f.values[test.operands[1].value];
    if (count.kind != K::ConstantInteger || count.integer_high || count.integer > INT32_MAX ||
        count.integer < 2 || count.integer % 2) return {};
    RecordMap p{};
    p.map.body = body;
    p.map.trips = static_cast<unsigned>(count.integer);
    p.map.index = test.operands[0];
    if (rotated) {
        const auto& inc = f.values[p.map.index.value];
        if (inc.kind != K::Binary || inc.binary != B::Add) return {};
        p.map.index = inc.operands[0];
    }
    p.latch = latch;
    std::optional<ValueId> read_base, write_base;
    const auto word = *module.builtin(BuiltinType::I32);
    const auto byte = *module.builtin(BuiltinType::U8);
    const auto inside = [&](ValueId id) {
        const auto block = uses.definition_block(id);
        return block && loop.blocks.contains(block->value);
    };
    unsigned fields = 0;
    for (auto id : head.values) {
        const auto& phi = f.values[id.value];
        if (phi.kind != K::Phi) continue;
        const auto start = incoming_from(phi, loop.preheader);
        const auto back = incoming_from(phi, latch);
        if (!start || !back || uses.definition_block(*back) != latch) return {};
        const auto& step = f.values[back->value];
        if (id == p.map.index) {
            if (!literal(f.values[start->value], 0) || step.kind != K::Binary || step.binary != B::Add ||
                step.operands[0] != id || !literal(f.values[step.operands[1].value], 1) ||
                integer_bits(module, phi.type) < 32 || (rotated && *back != test.operands[0])) return {};
        } else {
            const auto& ptr = module.type(phi.type);
            if (ptr.kind != hir::Type::Kind::Pointer || !ptr.pointee || ptr.address_space ||
                step.kind != K::IndexedAddress || step.operands[0] != id || step.type != phi.type)
                return {};
            const auto& offset = f.values[step.operands[1].value];
            const auto type = module.unqualified(*ptr.pointee);
            if (module.type(*ptr.pointee).is_atomic) return {};
            if (type == word && !read_base && offset.kind == K::ConstantInteger &&
                !offset.integer_high && offset.integer >= 2 && offset.integer <= rows.values.size()) {
                fields = static_cast<unsigned>(offset.integer);
                read_base = *start;
                p.input = id;
            } else if (type == byte && !write_base && !inside(offset.id)) {
                write_base = *start;
                p.output = id;
            } else return {};
        }
        p.map.counters.push_back(id);
    }
    if (p.map.counters.size() != 3 || !read_base || !write_base ||
        std::ranges::find(p.map.counters, p.map.index) == p.map.counters.end()) return {};
    for (const auto& label : f.labels) if (loop.blocks.contains(label.block.value)) return {};
    p.map.loads.resize(fields);
    p.map.stores.resize(8);
    std::vector<bool> loaded(fields), stored(8);
    for (auto index : loop.blocks) for (auto id : f.blocks[index].values) {
        const auto& v = f.values[id.value];
        if (v.rare->patch_sink || v.rare->patch_id || v.bit_field_region || v.is_volatile_access || v.lane_access ||
            v.partial_update_read || v.copy_out_read) return {};
        const bool phi = v.kind == K::Phi && index == loop.header.value;
        for (const auto& use : uses.uses(id)) {
            if (!loop.blocks.contains(use.block.value)) return {};
            if (!phi && index == body.value && use.block != body) return {};
        }
        if (phi) continue;
        if (v.kind == K::PointerLoad || v.kind == K::PointerStore) {
            const bool load = v.kind == K::PointerLoad;
            const auto base = load ? p.input : p.output;
            const auto& addr = f.values[v.operands[0].value];
            if (index != body.value || addr.type != f.values[base.value].type ||
                module.unqualified(load ? v.type : f.values[v.operands[1].value].type) !=
                    (load ? word : byte)) return {};
            auto& seen = load ? loaded : stored;
            unsigned k = 0;
            if (addr.id != base) {
                if (addr.kind != K::IndexedAddress || addr.operands[0] != base) return {};
                const auto& off = f.values[addr.operands[1].value];
                if (off.kind != K::ConstantInteger || off.integer_high || off.integer >= seen.size()) return {};
                k = static_cast<unsigned>(off.integer);
            }
            if (seen[k]) return {};
            seen[k] = true;
            (load ? p.map.loads : p.map.stores)[k] = id;
            if (load && v.memory_alignment) p.alignment = std::min(p.alignment, v.memory_alignment);
            continue;
        }
        if (v.effect_input || v.effect_output) return {};
        switch (v.kind) {
        case K::ConstantInteger: case K::Cast: case K::Binary: case K::Unary:
        case K::IndexedAddress: case K::Select: break;
        default: return {};
        }
        if (integer_bits(module, v.type) == 0 && module.type(v.type).kind != hir::Type::Kind::Pointer &&
            v.type != *module.builtin(BuiltinType::Bool)) return {};
    }
    if (std::ranges::find(loaded, false) != loaded.end() || std::ranges::find(stored, false) != stored.end())
        return {};
    const AccessAnalysis memory(f, module, target);
    const auto whole = [&](ValueId base) {
        MemoryAccess access;
        access.address = memory.decompose(base);
        access.address.offset = 0;
        access.address.index.reset();
        access.address.scale = 0;
        access.size = 1;
        return access;
    };
    const auto input = whole(*read_base);
    const auto output = whole(*write_base);
    if (memory.may_alias(input, output)) return {};
    return p;
}

// Evaluate the comparisons over three complete intervals. A truncate
// supplies the middle arm, constants or a negated sign test the extremes.
std::optional<ValueId> byte_clamp(const ManagedFunction& f, hir::Module& module, ValueId id) {
    const auto& narrowed = f.values[id.value];
    if (narrowed.kind == K::Cast && narrowed.cast == CastOperation::Truncate)
        id = narrowed.operands[0];
    const auto& outer = f.values[id.value];
    if (outer.kind != K::Select) return {};
    const auto& cmp = f.values[outer.operands[0].value];
    if (cmp.kind != K::Binary) return {};
    const auto strip = [&](ValueId v) {
        const auto& cast = f.values[v.value];
        return cast.kind == K::Cast && cast.cast == CastOperation::Reinterpret &&
            integer_bits(module, cast.type) == 32 ? cast.operands[0] : v;
    };
    const auto x = strip(cmp.operands[0]);
    if (module.unqualified(f.values[x.value].type) != *module.builtin(BuiltinType::I32)) return {};
    for (int interval : {-1, 0, 1}) {
        const auto predicate = [&](ValueId condition) -> std::optional<bool> {
            const auto& v = f.values[condition.value];
            if (v.kind != K::Binary || strip(v.operands[0]) != x) return {};
            const auto& k = f.values[v.operands[1].value];
            if (literal(k, 0)) {
                if (v.binary == B::SignedLess) return interval < 0;
                if (v.binary == B::SignedGreaterEqual) return interval >= 0;
            }
            if (literal(k, 255)) {
                if (v.binary == B::UnsignedGreater) return interval != 0;
                if (v.binary == B::UnsignedLessEqual) return interval == 0;
                if (v.binary == B::SignedGreater) return interval > 0;
                if (v.binary == B::SignedLessEqual) return interval <= 0;
            }
            return {};
        };
        auto leaf = id;
        for (unsigned depth = 0; depth < 2; ++depth) {
            const auto& v = f.values[leaf.value];
            if (v.kind != K::Select) break;
            const auto truth = predicate(v.operands[0]);
            if (!truth) return {};
            leaf = v.operands[*truth ? 1 : 2];
        }
        const auto& v = f.values[leaf.value];
        if (!interval) {
            if (leaf != x && (v.kind != K::Cast || v.cast != CastOperation::Truncate || v.operands[0] != x))
                return {};
        } else if (!literal(v, interval < 0 ? 0 : 255)) {
            const bool neg = v.kind == K::Unary && v.unary == UnaryOperation::Negate;
            if (!neg && (v.kind != K::Binary || v.binary != B::Subtract ||
                         !literal(f.values[v.operands[0].value], 0))) return {};
            const auto& z = f.values[v.operands[neg ? 0 : 1].value];
            if (z.kind != K::Cast || z.cast != CastOperation::ZeroExtend ||
                predicate(z.operands[0]) != (interval > 0)) return {};
        }
    }
    return x;
}

struct WordGroup : MapGroup {
    Values constants{};
    unsigned scalar_setup{};

    bool charge(O op, bool once = false) {
        const auto seq = target.vector_operation({op, 32, lanes * 32, false, true});
        if (!seq || seq->empty()) return false;
        // Independent fields can cover an ordinary operation's latency.
        // A longer dependence still limits throughput.
        auto& total = once ? setup : work;
        for (auto insn : *seq) {
            const auto latency = target.latency(insn);
            total += 1 + (std::max(latency, 1U) - 1) / static_cast<unsigned>(plan.loads.size());
        }
        return true;
    }

    ValueId splat(BlockId block, ValueId id) {
        ManagedValue v;
        v.kind = K::Splat;
        v.type = packed;
        v.operands = {id};
        return b.append(block, std::move(v));
    }

    ValueId shift(ValueId x, B op, unsigned bits) {
        const auto n = b.constant(at, *module.builtin(BuiltinType::I32), bits);
        const auto amount = splat(at, n);
        return b.binary(at, packed, op, x, amount);
    }

    // Load contiguous pieces and transpose a lanes-by-lanes tile at
    // each field offset. Two even/odd stages transpose four records.
    bool transpose(const RecordMap& p) {
        const auto fields = static_cast<unsigned>(plan.loads.size());
        if (fields % lanes) return false;
        const auto read = memory(4 * lanes, p.alignment, false, true);
        if (!read) return false;
        work += fields * read;
        scalar += fields * memory(4, p.alignment, false, false);
        const auto type = f.values[p.input.value].type;
        detail::Transpose layout;
        if (lanes > 4 || !layout.plan(target, 32, false, lanes, lanes, false, {})) return false;
        for (unsigned base = 0; base < fields; base += lanes) {
            std::vector<ValueId> rows(lanes);
            for (unsigned i = 0; i < lanes; ++i) {
                ManagedValue addr;
                addr.kind = K::IndexedAddress;
                addr.type = type;
                const auto offset = b.constant(at, *module.builtin(BuiltinType::Uptr), base + fields * i);
                addr.operands = {p.input, offset};
                const auto ptr = b.append(at, std::move(addr));
                ManagedValue load;
                load.kind = K::PointerLoad;
                load.type = packed;
                load.memory_alignment = p.alignment;
                load.operands = {b.cast(at, module.pointer_to(packed), CastOperation::Reinterpret, ptr)};
                rows[i] = b.operation(at, std::move(load), effect);
            }
            work += layout.issue;
            rows = columns(layout, std::move(rows), false);
            for (unsigned i = 0; i < lanes; ++i)
                vectors.emplace(plan.loads[base + i].value, rows[i]);
        }
        return true;
    }

    // Rebuild the shared graph in its original arithmetic order. Signed
    // and unsigned views agree for modular operations and constant shifts.
    std::optional<ValueId> words(ValueId id, unsigned depth = 0) {
        if (const auto it = vectors.find(id.value); it != vectors.end()) return it->second;
        const auto& v = f.values[id.value];
        if (depth > 128 || integer_bits(module, v.type) != 32) return {};
        ValueId result;
        if (v.kind == K::ConstantInteger || !inside(id)) {
            const auto word = *module.builtin(BuiltinType::I32);
            auto input = id;
            if (v.kind == K::ConstantInteger) {
                const auto k = static_cast<std::uint32_t>(v.integer);
                if (const auto it = constants.find(k); it != constants.end()) return it->second;
                input = b.constant(loop.preheader, word, k);
                const auto cost = target.integer_constant_materialization_cost({32, k, 0, true});
                setup += cost;
                scalar_setup += cost;
            } else if (v.type != word) {
                input = b.cast(loop.preheader, word, CastOperation::Reinterpret, id);
            }
            if (!charge(O::BroadcastWord, true)) return {};
            result = splat(loop.preheader, input);
            if (v.kind == K::ConstantInteger) constants.emplace(static_cast<std::uint32_t>(v.integer), result);
        } else if (v.kind == K::Cast && v.cast == CastOperation::Reinterpret) {
            const auto x = words(v.operands[0], depth + 1);
            if (!x) return {};
            result = *x;
        } else if (v.kind == K::Binary) {
            O op;
            switch (v.binary) {
            case B::Add: op = O::Add; break;
            case B::Subtract: op = O::Subtract; break;
            case B::Multiply: op = O::Multiply; break;
            case B::ShiftLeft: op = O::ShiftLeft; break;
            case B::ShiftRightArithmetic: op = O::ShiftRightArithmetic; break;
            case B::ShiftRightLogical: op = O::ShiftRightLogical; break;
            default: return {};
            }
            // Charge multiply and add independently. A destructive
            // multiply-add can need a copy of the accumulator.
            if (!charge(op)) return {};
            const auto left = words(v.operands[0], depth + 1);
            if (!left) return {};
            if (op == O::ShiftLeft || op == O::ShiftRightArithmetic || op == O::ShiftRightLogical) {
                const auto& amount = f.values[v.operands[1].value];
                if (amount.kind != K::ConstantInteger || amount.integer_high || amount.integer >= 32) return {};
                result = shift(*left, v.binary, static_cast<unsigned>(amount.integer));
            } else {
                const auto right = words(v.operands[1], depth + 1);
                if (!right) return {};
                result = b.binary(at, packed, v.binary, *left, *right);
            }
            ++scalar;
        } else return {};
        vectors.emplace(id.value, result);
        return result;
    }

    std::optional<std::uint64_t> emit_records(const RecordMap& p) {
        auto& trial = b.function;
        auto& head = trial.blocks[at.value];
        trial.blocks[loop.header.value].copies_priced = true;
        if (at == loop.header) head.values = plan.counters;
        else head.values.clear();
        if (!transpose(p) || !charge(O::BroadcastWord, true)) return {};
        const auto word = *module.builtin(BuiltinType::I32);
        const auto max = b.constant(loop.preheader, word, 255);
        setup += target.integer_constant_materialization_cost({32, 255, 0, true});
        const auto limit = splat(loop.preheader, max);
        // Schedule shared subexpressions before assembling the results.
        // The source order tends to retire input fields in small groups.
        for (auto id : f.blocks[at.value].values) {
            const auto& v = f.values[id.value];
            if (v.kind == K::PointerStore) break;
            if (v.kind == K::Binary && uses.uses(id).size() > 1 && integer_bits(module, v.type) == 32 &&
                (v.binary == B::Add || v.binary == B::Subtract || v.binary == B::Multiply) && !words(id))
                return {};
        }
        std::array<ValueId, 2> halves;
        const bool little = target.target().data_layout.byte_order == ByteOrder::Little;
        for (unsigned i = 0; i < 8; ++i) {
            const auto& store = f.values[plan.stores[i].value];
            const auto source = byte_clamp(f, module, store.operands[1]);
            if (!source || !charge(O::ClampWordToByte)) return {};
            const auto x = words(*source);
            if (!x) return {};
            // The sign mask clears negative inputs. Above the limit the
            // comparison sets every bit, including the eight we retain.
            const auto sign = shift(*x, B::ShiftRightArithmetic, 31);
            ManagedValue flip;
            flip.kind = K::Unary;
            flip.type = packed;
            flip.unary = UnaryOperation::BitNot;
            flip.operands = {sign};
            const auto nonnegative = b.append(at, std::move(flip));
            const auto positive = b.binary(at, packed, B::BitAnd, *x, nonnegative);
            const auto high = b.binary(at, packed, B::SignedGreater, *x, limit);
            const auto mask = b.binary(at, packed, B::BitOr, positive, high);
            const auto byte = b.binary(at, packed, B::BitAnd, mask, limit);
            const auto place = (little ? i % 4 : 3 - i % 4) * 8;
            const auto part = place ? shift(byte, B::ShiftLeft, place) : byte;
            auto& dst = halves[i / 4];
            if (i % 4 == 0) {
                if (!charge(O::PackFourBytes)) return {};
                dst = part;
            } else dst = b.binary(at, packed, B::BitOr, dst, part);
            // One range test and two conditional operations. Narrowing
            // folds into the scalar byte store.
            scalar += 3 + memory(1, 1, true, false);
        }
        const auto wide = *module.builtin(BuiltinType::U64);
        const auto write = memory(8, 1, true, false);
        if (!write || !charge(O::ExtractWordPairs)) return {};
        const auto advance = [&](ValueId phi) { return *incoming_from(f.values[phi.value], p.latch); };
        auto dest = p.output;
        for (unsigned i = 0; i < lanes; ++i) {
            const auto lane = b.constant(at, *module.builtin(BuiltinType::Uptr), i);
            const auto extract = [&](ValueId half) {
                ManagedValue v;
                v.kind = K::ExtractElement;
                v.type = word;
                v.operands = {half, lane};
                const auto item = b.append(at, std::move(v));
                return b.cast(at, wide, CastOperation::ZeroExtend, item);
            };
            const auto low = extract(halves[!little]);
            const auto high = extract(halves[little]);
            const auto n = b.constant(at, wide, 32);
            const auto shifted = b.binary(at, wide, B::ShiftLeft, high, n);
            const auto pair = b.binary(at, wide, B::BitOr, low, shifted);
            const auto ptr = b.cast(at, module.pointer_to(wide), CastOperation::Reinterpret, dest);
            ManagedValue store;
            store.kind = K::PointerStore;
            store.type = *module.builtin(BuiltinType::Void);
            store.operands = {ptr, pair};
            store.memory_alignment = 1;
            b.operation(at, std::move(store), effect);
            auto next = f.values[advance(p.output).value];
            next.operands[0] = dest;
            if (i + 1 != lanes) dest = b.append(at, std::move(next));
            else trial.values[next.id.value].operands[0] = dest;
        }
        for (auto id : {p.input, plan.index}) {
            const auto update = advance(id);
            const auto& k = f.values[f.values[update.value].operands[1].value];
            const auto step = b.constant(at, k.type, k.integer * lanes);
            trial.values[update.value].operands[1] = step;
        }
        head.terminator.effect = effect;
        auto& incoming = trial.effects[trial.blocks[p.latch.value].effect.value].incoming;
        if (incoming.size() != 1 || incoming.front().predecessor != at) return {};
        incoming.front().effect = effect;
        unsigned saves = 0;
        const std::array blocks{at, p.latch};
        if (!packed_output_pressure_fits(trial, module, target, options, blocks, lanes * 32, 0, &saves)) return {};
        // Stores and stride updates remain per row. The read pointer,
        // induction, comparison and branch run once per group.
        work += lanes * (write + 1) + 4;
        scalar += 5;
        const auto cost = setup + 2 * saves + std::uint64_t{work} * (plan.trips / lanes);
        if (cost >= scalar_setup + std::uint64_t{scalar} * plan.trips) return {};
        kill_packed_debug_bindings(trial, loop, at);
        return cost;
    }
};

bool vectorize_records(ManagedFunction& f, hir::Module& module, const Subtarget& target,
                       const CompilerOptions& options, const CanonicalLoop& loop,
                       const UseLists& uses, unsigned bits) {
    const auto p = record_map(f, module, target.target(), loop, uses);
    if (!p) return false;
    std::optional<ManagedFunction> best;
    std::optional<std::uint64_t> price;
    for (unsigned lanes : {4U, 2U}) {
        if (bits < lanes * 32 || p->map.trips % lanes || p->map.loads.size() % lanes) continue;
        auto trial = f;
        const auto body = p->map.body;
        LoopBuilder b{trial, module, f.blocks[body.value].location};
        const auto packed = module.vector_of(*module.builtin(BuiltinType::I32), lanes);
        WordGroup group{{b, f, module, target, options, uses, loop, p->map, lanes, body,
                         trial.blocks[body.value].effect, packed}};
        const auto cost = group.emit_records(*p);
        if (cost && (!price || *cost < *price)) {
            price = cost;
            best = std::move(trial);
        }
    }
    if (!best) return false;
    // The trial replaced the memory chain wholesale. Retire its old
    // effect owners before any pass renumbers the remaining values.
    std::unordered_set<std::uint32_t> removed;
    for (auto id : p->map.loads) removed.insert(id.value);
    for (auto id : p->map.stores) removed.insert(id.value);
    remove_effectful_values(*best, removed);
    f = std::move(*best);
    return true;
}

bool build_map(ManagedFunction& trial, const ManagedFunction& f, hir::Module& module,
               const Subtarget& target, const CompilerOptions& options,
               const CanonicalLoop& loop, const UseLists& uses, const MapLoop& plan, unsigned lanes,
               std::optional<Rows> rows, bool floating) {
    const auto pre = loop.preheader;
    LoopBuilder b{trial, module, f.blocks[plan.body.value].location};
    const auto head = b.block();
    const auto body = b.block();
    const auto element = *module.builtin(floating ? BuiltinType::F32 : BuiltinType::I32);
    const auto packed = module.vector_of(element, lanes);
    WordGroup g{{b, f, module, target, options, uses, loop, plan, lanes, body,
                 trial.blocks[body.value].effect, packed}};
    for (auto id : plan.counters) {
        const auto& phi = f.values[id.value];
        const auto initial = *incoming_from(phi, pre);
        const auto group = b.phi(head, phi.type, {{pre, initial}, {body, {}}});
        g.copies[0].emplace(id.value, group);
    }
    const auto compute = [&](ValueId id) { return floating ? g.vector(id) : g.words(id); };
    auto pitch = plan.pitch;
    if (pitch) {
        const auto& step = f.values[pitch->value];
        if (step.kind == K::ConstantInteger) pitch = b.constant(pre, step.type, step.integer);
        if (!g.tiles(floating, *pitch, compute)) return false;
    } else if (!g.emit(rows.has_value(), compute)) return false;
    const auto& index = f.values[plan.index.value];
    const auto count = b.constant(pre, index.type, plan.trips - plan.trips % lanes);
    auto limit = plan.relative
        ? b.binary(pre, index.type, B::Add, *incoming_from(index, pre), count) : count;
    const auto& test = f.values[f.blocks[loop.header.value].terminator.value->value];
    if (rows) {
        const unsigned min_pitch = plan.pitch ? static_cast<unsigned>(plan.loads.size()) : plan.trips;
        // The last word must fit after scaling the subscript to bytes.
        const auto last = module.address_bits == 32 ? UINT32_MAX / 4 : INT32_MAX;
        if (plan.trips - 1 > last) return false;
        const auto max_pitch = plan.pitch ? last / plan.trips : (last - (plan.trips - 1)) / rows->last;
        if (max_pitch < min_pitch) return false;
        const auto& stride = f.values[rows->pitch.value];
        if (pitch && stride.kind == K::ConstantInteger &&
            (stride.integer < min_pitch || stride.integer > max_pitch)) return false;
        // At the first unprocessed row the induction must agree with
        // the scalar loop. An unsafe pitch runs zero vector groups.
        if (pitch) limit = b.binary(pre, index.type, B::Multiply, *pitch, limit);
        const auto type = f.values[rows->pitch.value].type;
        const auto low = b.constant(pre, type, min_pitch);
        const auto range = b.constant(pre, type, max_pitch - min_pitch);
        const auto delta = b.binary(pre, type, B::Subtract, pitch.value_or(rows->pitch), low);
        const auto safe = b.binary(pre, test.type, B::UnsignedLessEqual, delta, range);
        const auto zero = b.constant(pre, index.type, 0);
        ManagedValue select;
        select.kind = K::Select;
        select.type = index.type;
        select.operands = {safe, limit, zero};
        limit = b.append(pre, std::move(select));
    }
    const auto more = b.binary(head, test.type, test.binary, g.copies[0].at(plan.index.value), limit);
    auto& header = trial.blocks[loop.header.value];
    std::erase(header.predecessors, pre);
    std::erase_if(trial.effects[header.effect.value].incoming, [&](auto e) { return e.predecessor == pre; });
    for (auto id : plan.counters) {
        const auto group = g.copies[0].at(id.value);
        const auto type = f.values[id.value].type;
        auto step = b.constant(body, type, lanes);
        if (pitch) step = b.binary(body, type, B::Multiply, *pitch, step);
        const auto next = b.binary(body, type, B::Add, group, step);
        trial.values[group.value].incoming[1].value = next;
        for (auto& edge : trial.values[id.value].incoming)
            if (edge.predecessor == pre) edge = {head, group};
    }
    if (pitch) header.copies_priced = true;
    if (!rows && plan.trips % lanes == 0) header.terminator.value = b.constant(loop.header, test.type, 0);
    trial.blocks[head.value].copies_priced = true;
    b.branch(pre, {head}, f.blocks[pre.value].terminator.effect);
    b.branch(head, {body, loop.header}, trial.blocks[head.value].effect, more);
    b.branch(body, {head}, g.effect);
    kill_packed_debug_bindings(trial, loop, head);
    return true;
}

} // namespace

bool interleaved_addresses(const ManagedFunction& f, const hir::Module& module,
                           const Subtarget& target, const CanonicalLoop& loop, const UseLists& uses) {
    const auto plan = map_loop(f, module, loop, uses);
    if (!plan || plan->pitch || plan->loads.empty() || plan->trips < 4 || plan->trips % 4) return false;
    const auto cost = target.vector_operation({CostedVectorOperation::PackSignedToFloat, 32, 128, true});
    if (!cost || cost->empty()) return false;
    for (auto id : plan->loads)
        if (module.type(f.values[id.value].type).builtin != BuiltinType::U8) return false;
    for (auto id : plan->stores)
        if (module.type(f.values[f.values[id.value].operands[1].value].type).builtin !=
            BuiltinType::F32) return false;
    return independent(f, module, *plan, AccessAnalysis(f, module, target.target()));
}

bool vectorize_interleaved_loops(ManagedFunction& function, hir::Module& module,
                                 const Subtarget& target, const CompilerOptions& options,
                                 std::span<const CanonicalLoop> loops, const UseLists& uses,
                                 const ManagedModule* managed) {
    if (!options.vector_combine || !options.machine_combine || !options.machine_dce ||
        !options.register_allocation ||
        exception_behavior(function, module, options.floating_environment) != floating::ExceptionBehavior::Ignore)
        return false;
    const auto integer = preferred_vector_bits(target, options, false, 32);
    const auto bits = preferred_vector_bits(target, options, true, 32);
    if (bits < 64 && integer < 64) return false;
    const auto half = preferred_vector_bits(target, options, false, 16);
    for (const auto& loop : loops) {
        if (half >= 128 && vectorize_byte_map(function, module, target, options, loop, uses))
            return true;
        if (integer >= 64 && vectorize_records(function, module, target, options, loop, uses, integer))
            return true;
        auto plan = map_loop(function, module, loop, uses);
        if (!plan) continue;
        const auto stored = [&](ValueId id) {
            const auto data = function.values[id.value].operands[1];
            return module.unqualified(function.values[data.value].type);
        };
        const auto element = stored(plan->stores.front());
        const bool floating = element == *module.builtin(BuiltinType::F32);
        if (!floating && element != *module.builtin(BuiltinType::I32) &&
            element != *module.builtin(BuiltinType::U32)) continue;
        const auto width = floating ? bits : integer;
        if (width < 64 || std::ranges::any_of(plan->stores, [&](auto id) { return stored(id) != element; }))
            continue;
        if (plan->pitch && (plan->trips < 2 || plan->loads.size() < 2 ||
            plan->loads.size() > packed_output_registers(function, module, target, options, width))) continue;
        const auto rows = in_place_map(function, module, target.target(), element, *plan, loop, uses);
        if (plan->pitch && !rows) continue;
        if (!rows && (!floating ||
            !independent(function, module, *plan, AccessAnalysis(function, module, target.target()))))
            continue;
        // The map planner loads bytes at chosen addresses straight into a
        // vector, which saves a general register for each. SSE2 has no
        // single instruction for that and builds words from registers.
        const auto insert = target.vector_operation({O::InsertInteger, 8, 128, false});
        if (!rows && managed && (!insert || insert->size() <= 1) &&
            std::ranges::any_of(function.blocks[plan->body.value].values, [&](ValueId id) {
                return function.values[id.value].kind == K::Select;
            }) && planned_map_lanes(function, module, target, options, loop, *managed) > 1) continue;
        for (const auto lanes : {16U, 8U, 4U, 2U}) {
            if ((!rows || plan->pitch) && lanes > 4) continue;
            if (plan->pitch && plan->loads.size() % lanes) continue;
            if (lanes == 2 && !options.tree_slp_vectorize) continue;
            if (lanes * 32 > width || plan->trips < lanes || (plan->relative && plan->trips % lanes)) continue;
            auto trial = function;
            if (!build_map(trial, function, module, target, options, loop, uses, *plan, lanes, rows, floating)) continue;
            function = std::move(trial);
            return true;
        }
    }
    return false;
}

} // namespace cross::mir
