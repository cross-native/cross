// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_slp.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <map>
#include <unordered_set>

namespace cross::mir {
namespace {

using K = ValueKind;
using Op = CostedVectorOperation;
using Group = std::vector<ValueId>;
using Set = std::unordered_set<std::uint32_t>;

struct Order {
    bool operator()(const Group& a, const Group& b) const {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
            [](ValueId x, ValueId y) { return x.value < y.value; });
    }
};

bool single(const hir::Module& m, hir::TypeId type) {
    const auto& t = m.type(type);
    return t.kind == hir::Type::Kind::Builtin && t.builtin == BuiltinType::F32;
}

std::optional<Op> arithmetic(BinaryOperation op) {
    switch (op) {
    case BinaryOperation::Add: return Op::Add;
    case BinaryOperation::Subtract: return Op::Subtract;
    case BinaryOperation::Multiply: return Op::Multiply;
    case BinaryOperation::SignedDivide: return Op::Divide;
    default: return {};
    }
}

bool plain(const ManagedValue& v) {
    return !v.is_volatile_access && !v.bit_field_region && !v.partial_update_read &&
           !v.lane_access && !v.rare->patch_sink && !v.undefines_memory;
}

struct Shape {
    unsigned lanes, bits, registers;
};

struct Node {
    Group values;
    K kind;
    std::vector<unsigned> inputs{};
    std::optional<ValueId> available{};
};

struct Seed {
    Group sinks;
    Shape shape;
};

struct Proposal {
    std::vector<Node> nodes;
    std::map<Group, unsigned, Order> index;
    Set touched, replaced, retained;
    int saving{};
    unsigned root{};
};

// Keep positions in the original block until every proposal has been
// settled. Memory nodes transfer an existing effect, never clone it.
struct Planner {
    ManagedFunction& f;
    hir::Module& m;
    const Subtarget& target;
    const CompilerOptions& options;
    Planner(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
            const CompilerOptions& opts) : f(function), m(module), target(subtarget), options(opts) {}

    UseLists uses{f};
    AccessAnalysis aa{f, m, target.target()};
    std::vector<unsigned> pos = std::vector<unsigned>(f.values.size());
    std::unordered_map<unsigned, Group> before;
    Set removed;
    std::vector<std::pair<ValueId, ValueId>> loaded;
    ValueReplacements replacements;

    const ManagedValue& get(ValueId id) const { return f.values[id.value]; }

    unsigned work(Op op, unsigned bits) const {
        const auto code = target.vector_operation({op, 32, bits, true});
        unsigned result = 0;
        if (code) for (auto id : *code) result += std::max(1U, target.instruction_cost(id).issue);
        return result;
    }

    std::optional<MemoryAccess> access(ValueId id) const {
        auto a = aa.access(get(id));
        if (a && !options.strict_aliasing) {
            a->type_classes = 0;
            a->sharing = nullptr;
        }
        return a;
    }

    unsigned memory(ValueId id, unsigned lanes, bool store, unsigned count = 1) const {
        const auto alignment = get(id).memory_alignment;
        return target.memory_access_instructions(options, {4 * lanes, alignment ? alignment : 4,
                                                           store, lanes > 1, false, count});
    }

    ValueId append(ValueId at, ManagedValue v) {
        const ValueId id{static_cast<std::uint32_t>(f.values.size())};
        v.id = id;
        f.values.push_back(std::move(v));
        before[at.value].push_back(id);
        return id;
    }

    ValueId emit(ValueId at, K kind, hir::TypeId type, Group inputs, unsigned index = 0) {
        ManagedValue v;
        v.location = get(at).location;
        v.inline_site = get(at).inline_site;
        v.kind = kind;
        v.type = type;
        v.operands = std::move(inputs);
        v.integer = index;
        return append(at, std::move(v));
    }

    ValueId pointer(ValueId at, ValueId address, hir::TypeId type) {
        const auto space = m.type(get(address).type).address_space;
        return emit(at, K::Cast, m.pointer_to(type, space), {address});
    }

    ValueId lane(ValueId at, unsigned i) {
        return emit(at, K::ConstantInteger, *m.builtin(BuiltinType::Uptr), {}, i);
    }

    void finish() {
        for (auto& block : f.blocks) {
            Group output;
            for (auto id : block.values) {
                if (auto it = before.find(id.value); it != before.end())
                    output.insert(output.end(), it->second.begin(), it->second.end());
                output.push_back(id);
            }
            block.values = std::move(output);
        }
        for (auto [old, wide] : loaded) {
            auto& read = f.values[old.value];
            if (read.effect_output && read.effect_output != read.effect_input)
                f.effects[read.effect_output->value].operation = wide;
            read.effect_input.reset();
            read.effect_output.reset();
        }
        replacements.apply(f);
        remove_effectful_values(f, removed);
        remove_dead_values(f, m, options.floating_environment);
        refresh_debug_bindings(f);
    }
};

struct Region {
    Planner& p;
    const ManagedBlock& block;
    unsigned start;
    Region(Planner& planner, const ManagedBlock& body, unsigned begin) : p(planner), block(body), start(begin) {}

    // A committed bundle still occupies its entire original interval for
    // dependence queries. A second move must respect every displaced lane.
    struct Move { unsigned begin, end; ValueId id; bool store; };
    std::vector<Move> moves;
    std::map<Group, std::pair<ValueId, unsigned>, Order> packed;
    Set claimed, credited;

    const ManagedValue& get(ValueId id) const { return p.get(id); }
    unsigned position(ValueId id) const { return p.pos[id.value]; }

    bool local(ValueId id) const {
        return p.uses.definition_block(id) == block.id && position(id) >= start;
    }

    bool adjacent(ValueId base, ValueId next, unsigned i) const {
        auto a = p.access(base);
        auto b = p.access(next);
        if (!a || !b || a->size != 4 || b->size != 4 ||
            a->address.offset > INT64_MAX - 4 * std::int64_t(i)) return false;
        a->address.offset += 4 * i;
        return a->address == b->address;
    }

    // Loads advance to the first read. Stores sink to the last write. Both
    // directions can reverse a store -> load edge. Two writes must also
    // retain their order even if their types could not read one another.
    bool movable(const Group& ids, bool store) const {
        const auto to = position(store ? ids.back() : ids.front());
        for (auto id : ids) {
            const auto from = position(id);
            if ((store && from > to) || (!store && from < to)) return false;
            if (from == to) continue;
            const auto a = p.access(id);
            if (!a) return false;
            const auto conflicts = [&](ValueId other, bool write) {
                if (!write && !store) return false;
                const auto b = p.access(other);
                if (!b) return true;
                if (store && write) return p.aa.may_alias(*a, *b);
                return store ? p.aa.may_read_written(*a, *b) : p.aa.may_read_written(*b, *a);
            };
            const auto lo = std::min(from, to), hi = std::max(from, to);
            for (unsigned i = lo + 1; i < hi; ++i) {
                const auto other = block.values[i];
                const auto k = get(other).kind;
                if ((k == K::PointerLoad || k == K::PointerStore) &&
                    conflicts(other, k == K::PointerStore)) return false;
            }
            for (const auto& move : moves)
                if (move.begin <= hi && move.end >= lo && conflicts(move.id, move.store)) return false;
        }
        return true;
    }

    void remember(const Group& ids, bool store) {
        const auto to = position(store ? ids.back() : ids.front());
        for (auto id : ids) {
            const auto from = position(id);
            if (to != from) moves.push_back({std::min(from, to), std::max(from, to), id, store});
        }
    }

    struct Builder {
        const Region& r;
        const Seed& seed;
        Proposal plan{};
        const ManagedValue& get(ValueId id) const { return r.get(id); }

        unsigned intern(Node node) {
            const auto i = static_cast<unsigned>(plan.nodes.size());
            plan.index.emplace(node.values, i);
            plan.nodes.push_back(std::move(node));
            return i;
        }

        ValueId strip(ValueId id) {
            while (r.local(id) && get(id).kind == K::Cast &&
                   get(id).cast == CastOperation::Reinterpret &&
                   single(r.p.m, get(get(id).operands.front()).type)) {
                plan.touched.insert(id.value);
                plan.replaced.insert(id.value);
                id = get(id).operands.front();
            }
            plan.touched.insert(id.value);
            return id;
        }

        std::optional<unsigned> build(Group ids, unsigned depth = 0) {
            if (depth >= seed.shape.registers) return {};
            for (auto& id : ids) id = strip(id);
            if (auto it = plan.index.find(ids); it != plan.index.end()) return it->second;
            const auto first = ids.front();
            const auto& v = get(first);
            if (auto it = r.packed.find(ids); it != r.packed.end() &&
                it->second.second < r.position(seed.sinks.back()))
                return intern({ids, v.kind, {}, it->second.first});
            const unsigned bits = seed.shape.bits;
            const bool same = std::ranges::all_of(ids, [&](ValueId id) { return id == first; });
            const bool match = !same && std::ranges::all_of(ids, [&](ValueId id) {
                const auto& lane = get(id);
                return r.local(id) && lane.kind == v.kind && lane.binary == v.binary;
            });
            if (match && v.kind == K::Binary && arithmetic(v.binary)) {
                const auto op = *arithmetic(v.binary);
                const auto work = r.p.work(op, bits);
                if (work && r.p.work(op, 32)) {
                    Node node{ids, K::Binary};
                    for (unsigned side : {0U, 1U}) {
                        Group input;
                        for (auto id : ids) input.push_back(get(id).operands[side]);
                        auto child = build(std::move(input), depth + 1);
                        if (!child) return {};
                        node.inputs.push_back(*child);
                    }
                    plan.saving -= work;
                    for (auto id : ids) plan.replaced.insert(id.value);
                    return intern(std::move(node));
                }
            }
            if (match && v.kind == K::PointerLoad) {
                bool direct = true;
                for (unsigned i = 0; i < ids.size(); ++i)
                    if (r.claimed.contains(ids[i].value) || plan.replaced.contains(ids[i].value) ||
                        !r.adjacent(first, ids[i], i)) direct = false;
                const auto load = r.p.memory(first, seed.shape.lanes, false);
                if (direct && load && r.movable(ids, false)) {
                    for (auto id : ids) plan.replaced.insert(id.value);
                    plan.saving -= load;
                    return intern({ids, K::PointerLoad});
                }
            }
            const auto broadcast = r.p.work(Op::BroadcastFloat, bits);
            if (!broadcast) return {};
            plan.saving -= broadcast;
            for (unsigned i = 0; i < ids.size(); ++i) {
                plan.retained.insert(ids[i].value);
                if (ids[i] == first) continue;
                const auto insert = r.p.work(Op::InsertFloat, bits);
                if (!insert) return {};
                plan.saving -= insert;
            }
            return intern({ids, K::Splat});
        }

        // Only credit definitions that really die. Propagate scalar demand
        // through casts and retained operations. A widened read instead
        // supplies one shared extract for all surviving users of each lane.
        bool price() {
            std::vector<ValueId> pending;
            for (auto i : plan.replaced) {
                if (plan.retained.contains(i) || std::ranges::any_of(r.p.uses.uses({i}), [&](const ValueUse& use) {
                        return !use.user || (!plan.replaced.contains(use.user->value) &&
                                             !r.credited.contains(use.user->value));
                    })) pending.push_back({i});
            }
            while (!pending.empty()) {
                const auto id = pending.back();
                pending.pop_back();
                plan.retained.insert(id.value);
                for (auto input : get(id).operands)
                    if (plan.replaced.contains(input.value) && plan.retained.insert(input.value).second)
                        pending.push_back(input);
            }
            for (auto i : plan.replaced) {
                if (plan.retained.contains(i) || r.credited.contains(i)) continue;
                const auto& v = get({i});
                if (v.kind == K::Binary) plan.saving += r.p.work(*arithmetic(v.binary), 32);
            }
            for (const auto& node : plan.nodes) {
                if (node.available || node.kind != K::PointerLoad) continue;
                plan.saving += r.p.memory(node.values.front(), 1, false, seed.shape.lanes);
                for (unsigned i = 1; i < node.values.size(); ++i) {
                    if (!plan.retained.contains(node.values[i].value)) continue;
                    const auto cost = r.p.work(Op::ExtractFloat, seed.shape.bits);
                    if (!cost) return false;
                    plan.saving -= cost;
                }
            }
            return true;
        }

        Proposal propose() {
            const auto first = seed.sinks.front();
            Group data;
            for (auto id : seed.sinks) {
                if (r.claimed.contains(id.value)) return {};
                plan.replaced.insert(id.value);
                plan.touched.insert(id.value);
                data.push_back(get(id).operands[1]);
            }
            const auto store = r.p.memory(first, seed.shape.lanes, true);
            if (!store || !r.movable(seed.sinks, true)) return {};
            plan.saving = int(r.p.memory(first, 1, true, seed.shape.lanes)) - int(store);
            const auto root = build(std::move(data));
            if (!root || plan.nodes.size() > seed.shape.registers || !price()) return {};
            plan.root = *root;
            return std::move(plan);
        }
    };

    static void widen(ManagedValue& v, unsigned alignment) {
        v.memory_alignment = alignment ? alignment : 4;
        v.type_classes = 0;
        v.access_record.reset();
        v.access_offset.reset();
        v.access_begin = v.access_end = 0;
    }

    ValueId load(const Group& ids, hir::TypeId type) {
        const auto at = ids.front();
        auto read = get(at);
        read.type = type;
        read.operands[0] = p.pointer(at, read.operands.front(), read.type);
        widen(read, read.memory_alignment);
        const auto vector = p.append(at, std::move(read));
        p.loaded.emplace_back(at, vector);
        for (unsigned i = 0; i < ids.size(); ++i) {
            const auto index = p.lane(at, i);
            const auto scalar = p.emit(at, K::ExtractElement, *p.m.builtin(BuiltinType::F32), {vector, index});
            p.replacements.add(ids[i], scalar);
            claimed.insert(ids[i].value);
        }
        remember(ids, false);
        return vector;
    }

    void commit(const Seed& seed, const Proposal& plan) {
        const auto at = seed.sinks.back();
        const auto type = p.m.vector_of(*p.m.builtin(BuiltinType::F32), seed.shape.bits / 32);
        Group results;
        for (const auto& node : plan.nodes) {
            const auto& ids = node.values;
            const auto first = ids.front();
            if (node.available) {
                results.push_back(*node.available);
                continue;
            }
            ValueId result;
            if (node.kind == K::PointerLoad) {
                result = load(ids, type);
            } else if (node.kind == K::Binary) {
                result = p.emit(at, node.kind, type, {results[node.inputs[0]], results[node.inputs[1]]});
                p.f.values[result.value].binary = get(first).binary;
            } else {
                result = p.emit(at, K::Splat, type, {first});
                for (unsigned i = 1; i < ids.size(); ++i)
                    if (ids[i] != first)
                        result = p.emit(at, K::InsertElement, type, {result, p.lane(at, i), ids[i]});
            }
            results.push_back(result);
            packed[ids] = {result, position(node.kind == K::PointerLoad ? first : at)};
        }
        for (auto i : plan.replaced) if (!plan.retained.contains(i)) credited.insert(i);
        const auto& first = get(seed.sinks.front());
        auto& store = p.f.values[at.value];
        store.operands = {first.operands.front(), results[plan.root]};
        widen(store, first.memory_alignment);
        remember(seed.sinks, true);
        for (auto id : seed.sinks) {
            claimed.insert(id.value);
            if (id != at) p.removed.insert(id.value);
        }
    }

    bool choose(const std::vector<Seed>& seeds) {
        std::vector<Proposal> plans;
        for (const auto& seed : seeds) plans.push_back(Builder{*this, seed}.propose());
        bool changed = false;
        while (true) {
            const auto it = std::ranges::max_element(plans, {}, &Proposal::saving);
            if (it == plans.end() || it->saving <= 0) return changed;
            auto best = std::move(*it);
            const auto winner = static_cast<std::size_t>(it - plans.begin());
            const auto previous = moves.size();
            commit(seeds[winner], best);
            *it = {};
            changed = true;
            for (unsigned i = 0; i < plans.size(); ++i) {
                auto& plan = plans[i];
                if (plan.touched.empty()) continue;
                auto begin = position(seeds[i].sinks.front()), end = begin;
                const auto shares = [&](unsigned id) {
                    begin = std::min(begin, p.pos[id]);
                    end = std::max(end, p.pos[id]);
                    return best.touched.contains(id);
                };
                const auto crosses = [&](const Move& move) { return move.begin <= end && move.end >= begin; };
                if (std::ranges::any_of(plan.touched, shares) ||
                    std::any_of(moves.begin() + static_cast<std::ptrdiff_t>(previous), moves.end(), crosses))
                    plan = Builder{*this, seeds[i]}.propose();
            }
        }
    }
};

bool barrier(const Planner& p, const ManagedValue& v) {
    if (!plain(v) || v.kind == K::MachineInstruction || v.kind == K::Atomic ||
        traps_where_speculated(v, p.f, p.m, p.options.floating_environment)) return true;
    if (v.kind == K::PointerLoad || v.kind == K::PointerStore) return false;
    return v.effect_input || v.effect_output || v.kind == K::Call ||
           v.kind == K::LifetimeStart || v.kind == K::LifetimeEnd;
}

bool store_lane(const ManagedFunction& f, const hir::Module& m, const ManagedValue& v) {
    return v.kind == K::PointerStore && plain(v) && single(m, f.values[v.operands[1].value].type);
}

} // namespace

bool pack_records(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                  const CompilerOptions& options) {
    if (!options.tree_slp_vectorize || options.optimize_for != OptimizationGoal::Speed ||
        target.vector_widths().empty()) return false;

    std::optional<Planner> planner;
    std::vector<Shape> shapes;
    bool changed = false;
    for (const auto& block : f.blocks) {
        // One linear scan with no analysis construction on the common
        // path. In particular a block of integer stores has no candidates.
        unsigned stores = 0;
        for (auto id : block.values)
            if (store_lane(f, m, f.values[id.value]) && ++stores == 2) break;
        if (stores < 2) continue;
        if (!planner) {
            const auto limit = preferred_vector_bits(target, options, true, 32);
            for (const auto& w : target.vector_widths()) {
                if (w.bits < 64 || w.bits > 256 || w.bits > limit || !w.supports(target, true, 32)) continue;
                shapes.push_back({w.bits / 32, w.bits, packed_output_registers(f, m, target, options, w.bits)});
            }
            if (shapes.empty()) return false;
            planner.emplace(f, m, target, options);
        }
        auto& p = *planner;
        Group run;
        std::vector<Seed> seeds;
        unsigned start = 0;
        for (unsigned i = 0; i <= block.values.size(); ++i) {
            if (i == block.values.size() || barrier(p, p.get(block.values[i]))) {
                if (!seeds.empty()) changed |= Region{p, block, start}.choose(seeds);
                start = i + 1;
                run.clear();
                seeds.clear();
                continue;
            }
            const auto id = block.values[i];
            p.pos[id.value] = i;
            if (!store_lane(f, m, p.get(id))) continue;
            const Region region{p, block, start};
            if (!run.empty() && !region.adjacent(run.back(), id, 1)) run.clear();
            run.push_back(id);
            for (auto shape : shapes) {
                if (shape.lanes <= run.size())
                    seeds.push_back({Group(run.end() - shape.lanes, run.end()), shape});
            }
        }
    }
    if (changed) planner->finish();
    return changed;
}

} // namespace cross::mir
