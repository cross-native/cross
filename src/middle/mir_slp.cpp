// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_slp.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_loop_builder.hpp"
#include "middle/mir_loop_shuffle.hpp"
#include "target/subtarget.hpp"
#include "middle/mir.hpp"
#include "middle/mir_slp_group.hpp"
#include "common/floating_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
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
    bool low_pair() const { return lanes * 32 != bits; }
};

struct Node {
    Group values;
    K kind;
    std::vector<unsigned> inputs{};
    std::optional<ValueId> available{};
    Group carriers{};
    LaneMask lanes{};
    bool permuted{}, mixed{}, repeated{};
};

struct Seed {
    Group sinks;
    Shape shape;
    K kind;
    ValueId at;
    bool scalar_users{};
};

// An unrolled row may write one column before reading the next. Only
// version a complete output group, with no escaping computations or
// other effects. Addresses and invariants stay in the original block.
// Keep the original order on the overlap edge.
struct Version {
    struct Range { MemoryAddress base; ValueId pointer; std::int64_t lo, hi; };
    BlockId head;
    ValueId destination;
    unsigned bytes;
    std::vector<Range> checks;
    Group prefix, suffix;
    std::vector<ManagedValue> scalar;

    // For disjoint [d,d+w) and [s,s+n) the unsigned distance d-s
    // lies outside [1-w,n). Bias the wraparound interval down to zero.
    std::optional<ValueId> test(detail::LoopBuilder& b) const {
        using B = BinaryOperation;
        const auto& m = b.module;
        const auto word = *m.builtin(BuiltinType::Uptr), truth = *m.builtin(BuiltinType::Bool);
        const auto address = [&](ValueId x) { return b.cast(head, word, CastOperation::Reinterpret, x); };
        const auto bias = b.constant(head, word, bytes - 1);
        const auto end = b.binary(head, word, B::Add, address(destination), bias);
        std::optional<ValueId> safe;
        for (const auto& range : checks) {
            const auto delta = b.binary(head, word, B::Subtract, end, address(range.pointer));
            const auto size = b.constant(head, word, static_cast<std::uint64_t>(range.hi - range.lo) + bytes - 1);
            const auto ok = b.binary(head, truth, B::UnsignedGreaterEqual, delta, size);
            safe = safe ? b.binary(head, truth, B::BitAnd, *safe, ok) : ok;
        }
        return safe;
    }

    void install(ManagedFunction& f, const hir::Module& m) const {
        detail::LoopBuilder b{f, m, f.blocks[head.value].location};
        const auto fast = b.block(), slow = b.block(), join = b.block();
        auto& original = f.blocks[head.value];
        auto& body = f.blocks[fast.value];
        auto& tail = f.blocks[join.value];
        tail.terminator = std::move(original.terminator);
        original.terminator = {};
        tail.values = suffix;
        const auto outgoing = tail.terminator.effect;
        tail.terminator.effect = tail.effect;
        for (auto next : tail.terminator.successors) {
            auto& successor = f.blocks[next.value];
            std::ranges::replace(successor.predecessors, head, join);
            for (auto& edge : f.effects[successor.effect.value].incoming)
                if (edge.predecessor == head) edge = {join, tail.effect};
            for (auto id : successor.values)
                for (auto& edge : f.values[id.value].incoming)
                    if (edge.predecessor == head) edge.predecessor = join;
        }
        Set shared;
        for (auto id : prefix) shared.insert(id.value);
        for (auto id : suffix) shared.insert(id.value);
        for (auto id : original.values) {
            if (shared.contains(id.value)) continue;
            body.values.push_back(id);
            auto& v = f.values[id.value];
            if (v.effect_input == original.effect) {
                v.effect_input = body.effect;
                f.effects[v.effect_output->value].input = body.effect;
            }
        }
        original.values = prefix;
        std::unordered_map<unsigned, ValueId> copies;
        auto current = f.blocks[slow.value].effect;
        for (auto v : scalar) {
            for (auto& input : v.operands)
                if (auto it = copies.find(input.value); it != copies.end()) input = it->second;
            const auto old = v.id;
            copies[old.value] = v.effect_input ? b.operation(slow, std::move(v), current)
                                               : b.append(slow, std::move(v));
        }
        b.branch(head, {fast, slow}, original.effect, test(b));
        b.branch(fast, {join}, outgoing);
        b.branch(slow, {join}, current);
    }
};

struct Proposal {
    std::optional<Version> version;
    std::vector<Node> nodes;
    std::map<Group, unsigned, Order> index;
    Set touched, replaced, retained;
    int saving{};
    unsigned root{};
};

void order_rows(const ManagedFunction& f, ManagedBlock& block) {
    // Leave address calculations and the independent loads in
    // order. On a processor without dynamic scheduling, group the
    // arithmetic by depth so every row can start before the next
    // step of a dependent chain. Store order remains unchanged.
    std::unordered_map<unsigned, unsigned> depth;
    for (auto id : block.values) {
        const auto& op = f.values[id.value];
        unsigned level = 0;
        for (auto arg : op.operands)
            if (auto it = depth.find(arg.value); it != depth.end())
                level = std::max(level, it->second);
        depth[id.value] = op.kind == K::PointerStore ? UINT_MAX :
            level || op.kind == K::PointerLoad ? level + 1 : 0;
    }
    std::ranges::stable_sort(block.values, {}, [&](ValueId id) { return depth.at(id.value); });
}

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
    std::vector<std::optional<ValueId>> uncast = std::vector<std::optional<ValueId>>(f.values.size());
    std::unordered_map<unsigned, Group> before;
    Set removed;
    std::vector<std::pair<ValueId, ValueId>> loaded;
    ValueReplacements replacements;
    std::vector<Version> versions;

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

    unsigned memory(ValueId id, unsigned lanes, bool store, unsigned count = 1, bool carrier = false) const {
        const auto alignment = get(id).memory_alignment;
        return target.memory_access_instructions(options, {4 * lanes, alignment ? alignment : 4,
                                                           store, lanes > 1 && !carrier, false, count});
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

    // ExtractElement must have the vector's exact element type. A load
    // through const, or a product of two such loads, can be qualified.
    ValueId extract(ValueId at, ValueId vector, unsigned i, ValueId original) {
        const auto element = *m.type(get(vector).type).element;
        const auto type = get(original).type;
        const auto scalar = emit(at, K::ExtractElement, element, {vector, lane(at, i)});
        return type == element ? scalar : emit(at, K::Cast, type, {scalar});
    }

    // A group of consecutive rows can share one disjointness test.
    // Recognize a single-block loop with pointer cursors that all
    // advance one row at a time. The end pointer proves the extent.
    bool rows(const Version& v, unsigned& count) {
        using B = BinaryOperation;
        const auto head = v.head;
        const auto& h = f.blocks[head.value];
        const auto& term = h.terminator;
        if (term.kind != TerminatorKind::ConditionalBranch || term.successors[0] != head ||
            term.successors[1] == head || h.predecessors.size() != 2 || !h.probes.empty()) return false;
        const auto pre = h.predecessors.front() == head ? h.predecessors.back() : h.predecessors.front();
        const auto exit = term.successors[1];
        if (pre == head || pre == exit || f.blocks[pre.value].terminator.kind != TerminatorKind::Branch)
            return false;
        const auto inside = [&](ValueId id) { return uses.definition_block(id) == head; };
        const auto stride = [&](ValueId id, ValueId base) -> unsigned {
            const auto& add = get(id);
            if (add.kind != K::IndexedAddress || add.operands.front() != base) return 0;
            const auto& index = get(add.operands[1]);
            const auto& ptr = m.type(add.type);
            if (index.kind != K::ConstantInteger || index.integer_high || index.integer > INT32_MAX / 4 ||
                detail::integer_bits(m, index.type) < 32 ||
                !ptr.pointee || !single(m, *ptr.pointee)) return 0;
            return static_cast<unsigned>(index.integer) * 4;
        };
        const auto& test = get(*term.value);
        if (test.kind != K::Binary || test.binary != B::NotEqual) return false;
        const auto next = test.operands.front();
        const auto end = test.operands.back();
        const auto start = [&](ValueId id) -> std::optional<ValueId> {
            const auto& phi = get(id);
            if (phi.kind != K::Phi || !inside(id)) return {};
            const auto step = detail::incoming_from(phi, head);
            if (!step || stride(*step, id) != v.bytes) return {};
            return detail::incoming_from(phi, pre);
        };
        if (!inside(next) || inside(end) || get(next).kind != K::IndexedAddress) return false;
        const auto cursor = get(next).operands.front();
        const auto begin = start(cursor);
        const auto first = start(v.destination);
        if (!begin || !first || detail::incoming_from(get(cursor), head) != next) return false;
        const auto extent = stride(end, *begin);
        if (extent <= v.bytes || extent % v.bytes) return false;

        // The only observable output must be memory. Both versions
        // keep the original induction variables and the exit test.
        for (auto id : h.values) {
            if (id.value >= pos.size()) continue;
            for (auto use : uses.uses(id))
                if (use.block != head || (use.user && !inside(*use.user))) return false;
        }
        Version gate;
        gate.head = pre;
        gate.destination = *first;
        gate.bytes = extent;
        for (auto range : v.checks) {
            if (inside(range.pointer)) {
                const auto base = start(range.pointer);
                if (!base) return false;
                range.pointer = *base;
                range.hi += extent - v.bytes;
            }
            if (range.hi - range.lo > INT32_MAX) return false;
            gate.checks.push_back(range);
        }
        // Only hoist whole packed loads with an invariant source
        // address. The load is reached on the first iteration, and
        // the widened guard rules out every intervening store.
        Group invariant;
        for (auto [old, wide] : loaded) {
            if (!inside(old)) continue;
            const auto pointer = get(wide).operands.front();
            const auto& cast = get(pointer);
            if (cast.kind == K::Cast && cast.cast == CastOperation::Reinterpret &&
                cast.operands.front().value < pos.size() && !inside(cast.operands.front()))
                invariant.push_back(wide);
        }
        if (invariant.empty()) return false;

        detail::LoopBuilder b{f, m, h.location};
        const auto entry = b.block(), slow = b.block(), join = b.block();
        auto& fast = f.blocks[head.value];
        auto& after = f.blocks[exit.value];
        const auto input = f.blocks[pre.value].terminator.effect;
        f.blocks[pre.value].terminator = {};
        b.branch(pre, {entry, slow}, input, gate.test(b));
        auto carried = f.blocks[entry.value].effect;
        for (auto id : invariant) {
            auto read = get(id);
            read.operands[0] = b.append(entry, get(read.operands[0]));
            const auto copy = b.operation(entry, std::move(read), carried);
            replacements.add(id, copy);
            removed.insert(id.value);
        }
        // Redirect the old preheader and exit without duplicating
        // the effect edges of the fast loop.
        std::erase(fast.predecessors, pre);
        std::erase_if(f.effects[fast.effect.value].incoming,
                      [&](const auto& edge) { return edge.predecessor == pre; });
        b.branch(entry, {head}, carried);
        fast.terminator.successors[1] = join;
        f.blocks[join.value].predecessors.push_back(head);
        f.effects[f.blocks[join.value].effect.value].incoming.push_back({head, fast.terminator.effect});
        std::ranges::replace(after.predecessors, head, join);
        for (auto& edge : f.effects[after.effect.value].incoming)
            if (edge.predecessor == head) edge = {join, f.blocks[join.value].effect};
        for (auto id : after.values)
            for (auto& edge : f.values[id.value].incoming)
                if (edge.predecessor == head) edge.predecessor = join;
        auto& out = f.blocks[join.value];
        out.terminator = {TerminatorKind::Branch, out.location, {}, {exit}, out.effect};

        std::unordered_map<unsigned, ValueId> copies;
        auto current = f.blocks[slow.value].effect;
        const auto clone = [&](ManagedValue value) {
            for (auto& arg : value.operands)
                if (auto it = copies.find(arg.value); it != copies.end()) arg = it->second;
            const auto old = value.id;
            copies[old.value] = value.effect_input ? b.operation(slow, std::move(value), current)
                                                   : b.append(slow, std::move(value));
        };
        for (auto id : v.prefix) clone(get(id));
        for (const auto& value : v.scalar) clone(value);
        for (auto id : v.suffix) clone(get(id));
        for (auto id : v.prefix) {
            if (get(id).kind != K::Phi) continue;
            auto& phi = f.values[id.value];
            for (auto& edge : phi.incoming)
                if (edge.predecessor == pre) edge.predecessor = entry;
            for (auto& edge : f.values[copies.at(id.value).value].incoming)
                if (edge.predecessor == head) {
                    edge.predecessor = slow;
                    if (auto it = copies.find(edge.value.value); it != copies.end()) edge.value = it->second;
                }
        }
        b.branch(slow, {slow, join}, current, copies.at(fast.terminator.value->value));
        count = extent / v.bytes;
        return true;
    }

    // Complete a small packed loop within the existing peel budget.
    // The guard covers every row, so stores can wait for all the reads.
    // This exposes independent chains to the instruction scheduler.
    void expand_rows(BlockId head, unsigned count) {
        if (!count || !options.peel_loops || count > options.peel_times ||
            !options.unroll_loops || count > options.unroll_factor) return;
        auto& block = f.blocks[head.value];
        if (block.values.size() > options.peel_limit / count) return;
        const auto body = block.values;
        std::optional<ValueId> store;
        std::vector<std::pair<ValueId, ValueId>> steps;
        for (auto id : body) {
            const auto& op = get(id);
            if (op.kind == K::PointerStore) {
                if (store) return;
                store = id;
            } else if (op.kind == K::Phi) {
                const auto step = detail::incoming_from(op, head);
                if (!step || get(*step).kind == K::Phi) return;
                steps.emplace_back(id, *step);
            }
        }
        if (!store) return;
        detail::LoopBuilder b{f, m, block.location};
        auto current = block.terminator.effect;
        std::unordered_map<unsigned, ValueId> copies;
        std::vector<ManagedValue> stores{get(*store)};
        for (unsigned i = 1; i < count; ++i) {
            for (auto [id, step] : steps)
                copies[id.value] = copies.contains(step.value) ? copies.at(step.value) : step;
            for (auto id : body) {
                if (get(id).kind == K::Phi) continue;
                auto op = get(id);
                for (auto& arg : op.operands)
                    if (auto it = copies.find(arg.value); it != copies.end()) arg = it->second;
                if (id == store) stores.push_back(std::move(op));
                else copies[id.value] = op.effect_input ? b.operation(head, std::move(op), current)
                                                         : b.append(head, std::move(op));
            }
        }
        for (auto& op : stores) b.operation(head, std::move(op), current);
        const auto exit = block.terminator.successors[1];
        block.terminator = {TerminatorKind::Branch, block.location, {}, {exit}, current};
        for (auto& edge : f.effects[f.blocks[exit.value].effect.value].incoming)
            if (edge.predecessor == head) edge.effect = current;
        std::erase(block.predecessors, head);
        std::erase_if(f.effects[block.effect.value].incoming,
                      [&](const auto& edge) { return edge.predecessor == head; });
        ValueReplacements initial;
        for (auto [id, step] : steps) {
            auto& phi = f.values[id.value];
            erase_if(phi.incoming, [&](const auto& edge) { return edge.predecessor == head; });
            initial.add(id, phi.incoming.front().value);
        }
        initial.apply(f);
        remove_effectful_values(f, {store->value});
        remove_dead_values(f, m, options.floating_environment);

        if (target.in_order()) order_rows(f, block);
    }

    void finish() {
        unsigned count = 0;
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
        for (const auto& version : versions)
            if (versions.size() != 1 || !rows(version, count)) version.install(f, m);
        replacements.apply(f);
        remove_effectful_values(f, removed);
        remove_dead_values(f, m, options.floating_environment);
        if (count) expand_rows(versions.front().head, count);
        refresh_debug_bindings(f);
    }
};

bool barrier(const Planner& p, const ManagedValue& v);
bool store_lane(const ManagedFunction& f, const hir::Module& m, const ManagedValue& v);

struct Region {
    Planner& p;
    const ManagedBlock& block;
    unsigned start;
    Region(Planner& planner, const ManagedBlock& body, unsigned begin) : p(planner), block(body), start(begin) {}

    // A committed bundle still occupies its entire original interval for
    // dependence queries. A second move must respect every displaced lane.
    struct Move { unsigned begin, end; ValueId id; bool store; };
    std::vector<Move> moves;
    unsigned writes{};
    std::map<Group, std::pair<ValueId, unsigned>, Order> packed;
    // Index a committed bundle by every scalar it supplies. The keys
    // live in the map above, whose nodes are stable across insertions.
    std::unordered_map<unsigned, const Group*> owners;
    Set claimed, credited, checked;
    std::unordered_map<unsigned, std::pair<ValueId, unsigned>> views;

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

    ValueId earliest(const Group& ids) const {
        return *std::ranges::min_element(ids, {}, [&](ValueId id) { return position(id); });
    }

    // Loads advance to the first read. Stores sink to the last write. Both
    // directions can reverse a store -> load edge. Two writes must also
    // retain their order even if their types could not read one another.
    bool movable(const Group& ids, bool store) const {
        const auto to = position(store ? ids.back() : earliest(ids));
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
        const auto to = position(store ? ids.back() : earliest(ids));
        for (auto id : ids) {
            const auto from = position(id);
            if (to != from) moves.push_back({std::min(from, to), std::max(from, to), id, store});
        }
    }

    std::optional<Version> version(const Seed& seed) const {
        if (seed.sinks.size() != writes || !claimed.empty() || block.terminator.kind == TerminatorKind::IndirectBranch ||
            !p.f.labels.empty() || p.options.floating_environment.traps) return {};
        const auto limit = resolved_unsigned(p.options, "f.vector-max-alias-checks");
        const auto dst = get(seed.sinks.front()).operands[0];
        Version v{block.id, dst, 4 * seed.shape.lanes, {}, {}, {}, {}};
        Set dependent;
        unsigned stores = 0;
        for (auto id : block.values) {
            if (p.before.contains(id.value)) return {};
            const auto& x = get(id);
            const auto depends = [&](ValueId arg) { return dependent.contains(arg.value); };
            if (x.kind == K::PointerStore || x.kind == K::PointerLoad) {
                if (!plain(x) || depends(x.operands.front()) ||
                    p.m.type(get(x.operands.front()).type).address_space != 0) return {};
                if (x.kind == K::PointerStore) {
                    if (stores >= seed.sinks.size() || seed.sinks[stores++] != id) return {};
                } else {
                    const auto access = p.access(id);
                    if (!single(p.m, x.type) || !access || access->size != 4 || stores == seed.sinks.size()) return {};
                    auto base = access->address;
                    const auto offset = base.offset;
                    if (offset < INT32_MIN || offset > INT32_MAX - 4) return {};
                    base.offset = 0;
                    auto it = std::ranges::find(v.checks, base, &Version::Range::base);
                    if (it == v.checks.end()) {
                        if (v.checks.size() >= limit) return {};
                        v.checks.push_back({base, x.operands.front(), offset, offset + 4});
                    } else {
                        if (offset < it->lo) { it->lo = offset; it->pointer = x.operands.front(); }
                        it->hi = std::max(it->hi, offset + 4);
                        if (it->hi - it->lo > INT32_MAX) return {};
                    }
                }
            } else if (x.effect_input || x.effect_output || !plain(x) || x.kind == K::MachineInstruction ||
                       traps_where_speculated(x, p.f, p.m, p.options.floating_environment)) {
                return {};
            } else if (!std::ranges::any_of(x.operands, depends)) {
                (stores == seed.sinks.size() ? v.suffix : v.prefix).push_back(id);
                continue;
            } else if ((x.kind != K::Binary && x.kind != K::Cast) || stores == seed.sinks.size()) return {};
            dependent.insert(id.value);
            v.scalar.push_back(x);
        }
        if (stores != seed.sinks.size() || v.checks.empty()) return {};
        for (auto id : dependent) for (auto use : p.uses.uses({id}))
            if (!use.user || !dependent.contains(use.user->value)) return {};
        return v;
    }

    // Several independent packs can draw on the same read-only
    // block. Check its original order once. Each load must also have
    // a unique scalar use leading to the group being constructed.
    bool read_only(BlockId source) {
        if (checked.contains(source.value)) return true;
        const auto& values = p.f.blocks[source.value].values;
        for (unsigned j = 0; j < values.size(); ++j) {
            const auto id = values[j];
            if (p.before.contains(id.value) || p.removed.contains(id.value) ||
                barrier(p, get(id)) || get(id).kind == K::PointerStore) return false;
            p.pos[id.value] = j;
        }
        checked.insert(source.value);
        return true;
    }

    struct Builder {
        Region& r;
        const Seed& seed;
        Proposal plan{};
        bool combine{true}, combined{};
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

        // Keep a low pair in a full vector without addressing more memory.
        // Replicate its pattern into the inactive half. Those arithmetic
        // lanes are only permitted with floating traps disabled.
        bool permute(Node& node) {
            const auto count = seed.shape.bits / 32;
            bool identity = true;
            for (unsigned i = 0; i < seed.shape.lanes; ++i)
                identity &= node.lanes[i] == i;
            if (identity) return true;
            for (unsigned i = seed.shape.lanes; i < count; ++i)
                node.lanes[i] = node.lanes[i % seed.shape.lanes];
            const auto code = r.p.target.lane_permutation({32, true, {node.lanes.data(), count}});
            if (!code) return false;
            plan.saving -= code->issue;
            node.permuted = true;
            return true;
        }

        // A previously built register is also available in other orders.
        // Only consider the order demanded by this seed.
        std::optional<unsigned> reuse(const Group& ids) {
            std::array<const Group*, 2> sources{};
            unsigned used = 0;
            Node node{ids, K::Intrinsic};
            for (unsigned i = 0; i < ids.size(); ++i) {
                const auto id = ids[i];
                const auto includes = [&](const Group& group) {
                    return group.size() == ids.size() && std::ranges::find(group, id) != group.end();
                };
                unsigned j = 0;
                while (j < used && !includes(*sources[j])) ++j;
                if (j == used) {
                    if (used == 2 || (used && !combine)) return {};
                    const auto it = std::ranges::find_if(plan.nodes, includes, &Node::values);
                    if (it != plan.nodes.end()) sources[used++] = &it->values;
                    else {
                        if (!combine) return {};
                        const auto owner = r.owners.find(id.value);
                        if (owner == r.owners.end() || !includes(*owner->second) ||
                            r.packed.at(*owner->second).second >= r.position(seed.at)) return {};
                        sources[used++] = owner->second;
                    }
                }
                const auto& lanes = *sources[j];
                const auto index = static_cast<unsigned>(std::ranges::find(lanes, id) - lanes.begin());
                node.lanes[i] = static_cast<std::uint8_t>(j * (seed.shape.bits / 32) + index);
            }
            if (!permute(node)) return {};
            combined |= used == 2;
            // Use stable map keys before adding an available input to
            // the proposal. Growing plan.nodes can relocate its groups.
            for (unsigned i = 0; i < used; ++i) {
                const auto found = plan.index.find(*sources[i]);
                if (found != plan.index.end()) sources[i] = &found->first;
                else combined = true;
            }
            for (unsigned i = 0; i < used; ++i) {
                const auto& group = *sources[i];
                const auto found = plan.index.find(group);
                node.inputs.push_back(found != plan.index.end() ? found->second :
                    intern({group, get(group.front()).kind, {}, r.packed.at(group).first}));
            }
            return intern(std::move(node));
        }

        // Dot products often use two fields supplied by an outer
        // block. Combine the reads there, preserving their frequency.
        std::optional<unsigned> outside_pair(Group ids) {
            if (!r.p.versions.empty() || !r.p.f.labels.empty()) return {};
            Group casts;
            for (auto& id : ids) {
                while (get(id).kind == K::Cast && get(id).cast == CastOperation::Reinterpret &&
                       single(r.p.m, get(get(id).operands[0]).type) && r.p.uses.uses(id).size() == 1) {
                    casts.push_back(id);
                    id = get(id).operands[0];
                }
                if (get(id).kind != K::PointerLoad || !single(r.p.m, get(id).type) ||
                    r.p.uses.uses(id).size() != 1 || r.claimed.contains(id.value) ||
                    plan.replaced.contains(id.value)) return {};
            }
            const auto source = r.p.uses.definition_block(ids[0]);
            if (!source || *source == r.block.id || r.p.uses.definition_block(ids[1]) != source ||
                !r.adjacent(ids[0], ids[1], 1) || !r.read_only(*source) ||
                r.position(ids[0]) >= r.position(ids[1])) return {};
            const auto cost = r.p.memory(ids[0], 2, false, 1, seed.shape.low_pair());
            if (!cost || cost > r.p.memory(ids[0], 1, false, 2)) return {};
            for (auto id : casts) plan.replaced.insert(id.value);
            for (auto id : ids) {
                plan.touched.insert(id.value);
                plan.replaced.insert(id.value);
            }
            return intern({ids, K::PointerLoad});
        }

        std::optional<unsigned> build(Group ids, unsigned depth = 0) {
            if (depth >= seed.shape.registers) return {};
            for (auto& id : ids) id = strip(id);
            if (auto it = plan.index.find(ids); it != plan.index.end()) return it->second;
            const auto first = ids.front();
            const auto& v = get(first);
            if (auto it = r.packed.find(ids); it != r.packed.end() &&
                it->second.second < r.position(seed.at))
                return intern({ids, v.kind, {}, it->second.first});
            const unsigned bits = seed.shape.bits;
            const bool same = std::ranges::all_of(ids, [&](ValueId id) { return id == first; });
            if (auto used = reuse(ids)) return used;
            if (!same && ids.size() == 2 && seed.kind == K::Binary && !seed.scalar_users && !r.local(first))
                if (auto pair = outside_pair(ids)) return pair;
            const bool match = !same && std::ranges::all_of(ids, [&](ValueId id) {
                const auto& lane = get(id);
                return r.local(id) && lane.kind == v.kind && lane.binary == v.binary;
            });
            // A native record piece names its register and lane directly.
            // No claim about the source-language record's layout is needed.
            const auto vector_lane = [&] {
                if (v.kind != K::ExtractElement || seed.shape.low_pair()) return false;
                const auto type = get(v.operands[0]).type;
                return r.p.m.type(type).element == r.p.m.builtin(BuiltinType::F32) &&
                       hir::type_bits(r.p.m, type) == bits;
            };
            if ((match || (same && r.local(first))) && ((v.kind == K::RecordFloatLane && seed.shape.low_pair()) || vector_lane())) {
                Node node{ids, v.kind};
                for (unsigned i = 0; i < ids.size(); ++i) {
                    const auto& lane = get(ids[i]);
                    const auto source = lane.operands[0];
                    if (get(source).type != get(v.operands[0]).type ||
                        (r.local(source) && r.position(source) >= r.position(seed.at))) return {};
                    const auto at = std::ranges::find(node.carriers, source);
                    const auto part = at - node.carriers.begin();
                    if (part >= 2) return {};
                    if (at == node.carriers.end()) node.carriers.push_back(source);
                    auto index = lane.integer;
                    if (v.kind == K::ExtractElement) {
                        const auto& which = get(lane.operands[1]);
                        if (which.kind != K::ConstantInteger || which.integer_high) return {};
                        index = which.integer;
                    }
                    if (index >= seed.shape.lanes) return {};
                    node.lanes[i] = static_cast<std::uint8_t>(static_cast<unsigned>(part) * (bits / 32) + index);
                }
                if (!permute(node)) return {};
                for (auto id : ids) plan.replaced.insert(id.value);
                return intern(std::move(node));
            }
            const bool mixed = !same && !match && !r.p.options.floating_environment.traps &&
                std::ranges::all_of(ids, [&](ValueId id) {
                    return r.local(id) && get(id).kind == K::Binary &&
                        (get(id).binary == BinaryOperation::Subtract || get(id).binary == BinaryOperation::Add);
                });
            if ((match || mixed) && v.kind == K::Binary && arithmetic(v.binary)) {
                const auto op = *arithmetic(v.binary);
                const auto work = r.p.work(op, bits);
                if (work && r.p.work(op, 32)) {
                    Node node{ids, K::Binary};
                    node.mixed = mixed;
                    for (unsigned side : {0U, 1U}) {
                        Group input;
                        for (auto id : ids) input.push_back(get(id).operands[side]);
                        auto child = build(std::move(input), depth + 1);
                        if (!child) return {};
                        node.inputs.push_back(*child);
                    }
                    if (mixed) {
                        bool alternating = true;
                        for (unsigned i = 0; i < bits / 32; ++i) {
                            const bool plus = get(ids[i % ids.size()]).binary == BinaryOperation::Add;
                            node.lanes[i] = static_cast<std::uint8_t>(plus * (bits / 32) + i);
                            alternating &= plus == (i % 2 != 0);
                        }
                        const auto both = alternating ? r.p.work(Op::AlternatingSubtractAdd, bits) : 0;
                        if (both) plan.saving -= both;
                        else {
                            if (seed.shape.low_pair()) {
                                // Keep the unused lanes of the second result.
                                for (unsigned i = 2; i < 4; ++i)
                                    node.lanes[i] = static_cast<std::uint8_t>((node.lanes[1] / 4) * 4 + i);
                            }
                            const auto blend = r.p.target.lane_permutation({32, true, {node.lanes.data(), bits / 32}});
                            const auto sub = r.p.work(Op::Subtract, bits), add = r.p.work(Op::Add, bits);
                            if (!blend || !sub || !add) return {};
                            plan.saving -= sub + add + blend->issue;
                        }
                    } else plan.saving -= work;
                    for (auto id : ids) plan.replaced.insert(id.value);
                    return intern(std::move(node));
                }
            }
            if (match && v.kind == K::PointerLoad) {
                // Repeated reads of a single address in a versioned
                // region see the same bits, including across the stores.
                if (plan.version && std::ranges::all_of(ids, [&](ValueId id) { return r.adjacent(first, id, 0); })) {
                    const auto broadcast = r.p.work(Op::BroadcastFloat, bits);
                    if (!broadcast) return {};
                    plan.saving -= broadcast;
                    plan.retained.insert(first.value);
                    for (auto id : ids) if (id != first) plan.replaced.insert(id.value);
                    Node node{ids, K::Splat};
                    node.repeated = true;
                    return intern(std::move(node));
                }
                auto memory = ids;
                std::ranges::sort(memory, {}, [&](ValueId id) {
                    const auto a = r.p.access(id);
                    return a ? a->address.offset : INT64_MIN;
                });
                const auto base = memory.front(), at = r.earliest(memory);
                const auto pointer = get(base).operands[0];
                bool direct = !r.local(pointer) || r.position(pointer) < r.position(at);
                for (unsigned i = 0; i < memory.size(); ++i)
                    if (r.claimed.contains(memory[i].value) || plan.replaced.contains(memory[i].value) ||
                        !r.adjacent(base, memory[i], i)) direct = false;
                const auto load = r.p.memory(base, seed.shape.lanes, false, 1, seed.shape.low_pair());
                if (direct && load && r.position(at) < r.position(seed.at) && (plan.version || r.movable(memory, false))) {
                    for (auto id : memory) plan.replaced.insert(id.value);
                    plan.saving -= load;
                    const auto index = intern({memory, K::PointerLoad});
                    return memory == ids ? std::optional(index) : reuse(ids);
                }
            }
            const auto joined = ids.size() == 2 && !same && !seed.shape.low_pair()
                ? r.p.work(Op::JoinFloatPair, bits) : 0U;
            const auto insert_load = !same && r.p.options.fold_memory_operands && match &&
                v.kind == K::PointerLoad && std::ranges::all_of(ids, [&](ValueId id) {
                    return r.p.uses.uses(id).size() == 1 && !r.claimed.contains(id.value) &&
                        !plan.replaced.contains(id.value);
                }) ? r.p.work(Op::InsertFloatLoad, bits) : 0U;
            const auto broadcast = r.p.work(Op::BroadcastFloat, bits);
            if (!broadcast) return {};
            // An insertion with a memory operand replaces a single-use
            // scalar read. The first lane is a broadcast from memory.
            if (insert_load) plan.saving += r.p.memory(first, 1, false);
            if (joined) plan.saving += int(broadcast) - int(joined);
            plan.saving -= broadcast;
            for (unsigned i = 0; i < ids.size(); ++i) {
                if (r.local(ids[i]) && r.position(ids[i]) >= r.position(seed.at)) return {};
                plan.retained.insert(ids[i].value);
                if (ids[i] == first || joined) continue;
                if (insert_load) {
                    plan.saving += int(r.p.memory(ids[i], 1, false)) - int(insert_load);
                    continue;
                }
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
                if (std::ranges::find(seed.sinks, ValueId{i}) != seed.sinks.end())
                    continue;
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
            const auto element = r.p.options.machine_combine ? r.p.work(Op::MultiplyByElement, seed.shape.bits) : 0;
            if (element) {
                std::vector<unsigned> uses(plan.nodes.size());
                for (const auto& node : plan.nodes) for (auto input : node.inputs) ++uses[input];
                for (const auto& node : plan.nodes) {
                    if (node.kind != K::Binary || node.available ||
                        get(node.values.front()).binary != BinaryOperation::Multiply) continue;
                    for (auto input : node.inputs) {
                        const auto& source = plan.nodes[input];
                        if (uses[input] != 1 || source.available ||
                            (source.kind != K::Splat && source.kind != K::Intrinsic)) continue;
                        if (!source.repeated && !std::ranges::all_of(source.values, [&](ValueId id) {
                                return id == source.values.front();
                            })) continue;
                        plan.saving += int(r.p.work(Op::Multiply, seed.shape.bits)) +
                            int(r.p.work(Op::BroadcastFloat, seed.shape.bits)) - int(element);
                        break;
                    }
                }
            }
            Set extracts;
            for (const auto& node : plan.nodes) {
                if (node.available) continue;
                if (node.kind == K::RecordFloatLane || node.kind == K::ExtractElement) {
                    for (unsigned i = 0; i < node.values.size(); ++i) {
                        const auto id = node.values[i].value;
                        if (node.lanes[i] % (seed.shape.bits / 32) != 0 && extracts.insert(id).second &&
                            !plan.retained.contains(id) && !r.credited.contains(id))
                            plan.saving += r.p.work(Op::ExtractFloat, seed.shape.bits);
                    }
                }
                if (node.repeated)
                    for (auto id : node.values)
                        if (id != node.values.front() && !plan.retained.contains(id.value) &&
                            extracts.insert(id.value).second)
                            plan.saving += r.p.memory(id, 1, false);
                if (node.kind != K::PointerLoad) continue;
                // Do not claim the outer block's savings on every use.
                if (r.local(node.values.front()))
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

        // A matrix row uses each coefficient as a broadcast. If the
        // coefficient reads cover a whole register, read them together
        // and let each user select the lane it actually needs.
        void pack_broadcasts(unsigned& root) {
            const auto count = seed.shape.lanes, width = seed.shape.bits / 32;
            const auto candidate = [&](const Node& n) {
                const auto id = n.values.front();
                return n.kind == K::Splat && !n.available && r.local(id) &&
                    !r.claimed.contains(id.value) && !plan.replaced.contains(id.value) &&
                    get(id).kind == K::PointerLoad &&
                    std::ranges::all_of(n.values, [&](ValueId x) { return x == id || n.repeated; });
            };
            if (std::ranges::count_if(plan.nodes, candidate) < count) return;
            for (unsigned i = 0; i < plan.nodes.size(); ++i) {
                if (!candidate(plan.nodes[i])) continue;
                Group loads{plan.nodes[i].values.front()};
                std::vector<unsigned> users{i};
                for (unsigned j = 1; j < count; ++j) {
                    const auto it = std::ranges::find_if(plan.nodes, [&](const Node& n) {
                        return candidate(n) && r.adjacent(loads.front(), n.values.front(), j);
                    });
                    if (it == plan.nodes.end()) break;
                    loads.push_back(it->values.front());
                    users.push_back(static_cast<unsigned>(it - plan.nodes.begin()));
                }
                if (loads.size() != count || plan.index.contains(loads)) continue;
                const auto address = get(loads.front()).operands.front();
                if (!plan.version &&
                    ((r.local(address) && r.position(address) >= r.position(r.earliest(loads))) ||
                     !r.movable(loads, false))) continue;
                const auto read = r.p.memory(loads.front(), count, false, 1, seed.shape.low_pair());
                if (!read) continue;
                int saving = int(r.p.memory(loads.front(), 1, false, count)) - int(read);
                for (unsigned j = 0; j < count; ++j) {
                    LaneMask mask;
                    mask.fill(static_cast<std::uint8_t>(j));
                    const auto code = r.p.target.lane_permutation({32, true, {mask.data(), width}});
                    if (!code) return;
                    saving += int(r.p.work(Op::BroadcastFloat, seed.shape.bits)) - int(code->issue);
                }
                if (saving <= 0) continue;
                plan.saving += saving - int(r.p.memory(loads.front(), 1, false, count));
                for (auto& n : plan.nodes) for (auto& input : n.inputs) ++input;
                for (unsigned j = 0; j < count; ++j) {
                    auto& n = plan.nodes[users[j]];
                    n.kind = K::Intrinsic;
                    n.inputs = {0};
                    n.lanes.fill(static_cast<std::uint8_t>(j));
                    plan.replaced.insert(loads[j].value);
                    plan.retained.erase(loads[j].value);
                }
                plan.nodes.insert(plan.nodes.begin(), Node{loads, K::PointerLoad});
                ++root;
            }
        }

        // Reserve the sources, shared intermediates and an output. A
        // single-use arithmetic node can consume a child's register.
        // Counting all internal nodes as live together rejects even a
        // four-term matrix row.
        bool fits() const {
            std::vector<unsigned> uses(plan.nodes.size());
            for (const auto& node : plan.nodes)
                for (auto input : node.inputs) ++uses[input];
            unsigned registers = 1;
            for (unsigned i = 0; i < plan.nodes.size(); ++i) {
                const auto& node = plan.nodes[i];
                if (node.inputs.empty() || uses[i] > 1)
                    registers += std::max(1U, static_cast<unsigned>(node.carriers.size()));
                if (node.mixed) ++registers;
            }
            return registers <= seed.shape.registers;
        }

        Proposal propose() {
            auto result = form();
            // Combining sources can keep other scalars alive or prevent
            // a direct load. Compare both complete prices for this same
            // lane order, at most once per proposal.
            if (combined) {
                auto direct = Builder{r, seed, {}, false}.form();
                if (!direct.touched.empty() && direct.saving >= result.saving) std::swap(result, direct);
                result.touched.insert(direct.touched.begin(), direct.touched.end());
            }
            return result;
        }

        Proposal form() {
            const auto first = seed.sinks.front();
            Group data;
            for (auto id : seed.sinks) {
                if (r.claimed.contains(id.value) || r.credited.contains(id.value)) return {};
                plan.replaced.insert(id.value);
                plan.touched.insert(id.value);
            }
            if (seed.kind == K::PointerStore) {
                for (auto id : seed.sinks) data.push_back(get(id).operands[1]);
                const auto store = r.p.memory(first, seed.shape.lanes, true, 1, seed.shape.low_pair());
                if (!store) return {};
                plan.saving = int(r.p.memory(first, 1, true, seed.shape.lanes)) - int(store);
                if (!r.movable(seed.sinks, true)) {
                    plan.version = r.version(seed);
                    if (!plan.version) return {};
                    // As in the loop planner, charge the complete range
                    // checks plus control flow before comparing proposals.
                    plan.saving -= 4 * static_cast<int>(plan.version->checks.size()) + 1;
                }
            } else if (seed.kind == K::RecordFloatPair) {
                data = get(first).operands;
                plan.saving = int(r.p.work(Op::JoinFloatPair, seed.shape.bits));
            } else if (seed.scalar_users) {
                data = seed.sinks;
                const auto extract = r.p.work(Op::ExtractFloat, seed.shape.bits);
                if (!extract) return {};
                plan.saving = -int((seed.shape.lanes - 1) * extract);
            } else {
                // Only replace the products. Leave each addition exactly where
                // it was, with the same first term and operand order.
                data = seed.sinks;
                const auto cost = r.p.work(Op::ExtractOrdered, seed.shape.lanes * 32);
                if (!cost) return {};
                plan.saving = -int(cost);
                const auto ordered = r.p.work(Op::AddOrdered, seed.shape.bits);
                if (ordered && r.p.options.machine_combine)
                    plan.saving = std::max(plan.saving, int(seed.shape.lanes * r.p.work(Op::Add, 32)) - int(ordered));
            }
            auto root = build(std::move(data));
            if (root) pack_broadcasts(*root);
            if (!root || (seed.kind == K::Binary && plan.nodes[*root].kind != K::Binary) ||
                !fits() || !price()) return {};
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

    ValueId load(const Group& ids, hir::TypeId type, bool pair) {
        const auto at = earliest(ids);
        auto read = get(at);
        read.operands = get(ids.front()).operands;
        read.type = pair ? *p.m.builtin(BuiltinType::F64) : type;
        read.operands[0] = p.pointer(at, read.operands.front(), read.type);
        widen(read, get(ids.front()).memory_alignment);
        const auto wide = p.append(at, std::move(read));
        p.loaded.emplace_back(at, wide);
        const auto vector = pair ? p.emit(at, K::Cast, type, {wide}) : wide;
        for (unsigned i = 0; i < ids.size(); ++i) {
            p.replacements.add(ids[i], p.extract(at, vector, i, ids[i]));
            claimed.insert(ids[i].value);
        }
        remember(ids, false);
        return vector;
    }

    void commit(const Seed& seed, const Proposal& plan) {
        const auto at = seed.at;
        const auto type = p.m.vector_of(*p.m.builtin(BuiltinType::F32), seed.shape.bits / 32);
        Group results;
        for (const auto& node : plan.nodes) {
            const auto& ids = node.values;
            const auto first = ids.front();
            if (node.available) {
                results.push_back(*node.available);
                continue;
            }
            const auto permute = [&](const Group& inputs) {
                return permute_lanes(p.f, p.target, {32, true, {node.lanes.data(), seed.shape.bits / 32}},
                                     inputs, [&](ManagedValue v) {
                    v.location = get(at).location;
                    v.inline_site = get(at).inline_site;
                    return p.append(at, std::move(v));
                });
            };
            ValueId result;
            if (node.kind == K::PointerLoad) {
                if (!local(first)) {
                    const auto& parent = p.f.blocks[p.uses.definition_block(first)->value];
                    results.push_back(Region{p, parent, 0}.load(ids, type, seed.shape.low_pair()));
                    for (auto id : ids) claimed.insert(id.value);
                    continue;
                }
                result = load(ids, type, seed.shape.low_pair());
            } else if (node.kind == K::RecordFloatLane || node.kind == K::ExtractElement) {
                Group sources;
                for (auto carrier : node.carriers) {
                    if (node.kind == K::ExtractElement) {
                        sources.push_back(carrier);
                        continue;
                    }
                    auto it = views.find(carrier.value);
                    if (it == views.end() || it->second.second > position(at)) {
                        const auto view = p.emit(at, K::Cast, type, {carrier});
                        it = views.insert_or_assign(carrier.value, std::pair{view, position(at)}).first;
                    }
                    sources.push_back(it->second.first);
                }
                result = node.permuted ? permute(sources) : sources.front();
            } else if (node.kind == K::Intrinsic) {
                Group sources;
                for (auto input : node.inputs) sources.push_back(results[input]);
                result = permute(sources);
            } else if (node.kind == K::Binary) {
                const auto binary = [&](BinaryOperation op) {
                    auto id = p.emit(at, K::Binary, type, {results[node.inputs[0]], results[node.inputs[1]]});
                    p.f.values[id.value].binary = op;
                    return id;
                };
                result = node.mixed ? permute({binary(BinaryOperation::Subtract), binary(BinaryOperation::Add)})
                                    : binary(get(first).binary);
            } else {
                result = p.emit(at, K::Splat, type, {first});
                for (unsigned i = 1; i < ids.size(); ++i)
                    if (ids[i] != first && !node.repeated)
                        result = p.emit(at, K::InsertElement, type, {result, p.lane(at, i), ids[i]});
            }
            results.push_back(result);
            const auto available = position(node.kind == K::PointerLoad ? earliest(ids) : at);
            const auto it = packed.insert_or_assign(ids, std::pair{result, available}).first;
            for (auto id : ids) owners[id.value] = &it->first;
        }
        for (auto i : plan.replaced) if (!plan.retained.contains(i)) credited.insert(i);
        const auto root = results[plan.root];
        for (auto id : seed.sinks) claimed.insert(id.value);
        if (seed.kind == K::Binary) {
            for (unsigned i = 0; i < seed.sinks.size(); ++i) {
                const auto id = seed.sinks[i];
                p.replacements.add(id, p.extract(at, root, i, id));
            }
            return;
        }
        const auto output = seed.shape.low_pair() ?
            p.emit(at, K::Cast, *p.m.builtin(BuiltinType::F64), {root}) : root;
        if (seed.kind == K::RecordFloatPair) {
            p.replacements.add(at, output);
            return;
        }
        auto address = get(seed.sinks.front()).operands.front();
        if (seed.shape.low_pair()) address = p.pointer(at, address, get(output).type);
        auto& store = p.f.values[at.value];
        store.operands = {address, output};
        widen(store, get(seed.sinks.front()).memory_alignment);
        remember(seed.sinks, true);
        for (auto id : seed.sinks) {
            if (id != at) p.removed.insert(id.value);
        }
    }

    // Four column stores may have no arithmetic root. Look across them
    // for four complete rows, each loaded on one edge and replaced by
    // constants on the other. Keep each read in its original block.
    bool transpose(std::span<const Group> columns, std::span<const unsigned> boundaries) {
        using C = CastOperation;
        const auto at = columns.front().front();
        if (!p.f.labels.empty() || !p.versions.empty()) return false;
        const auto equal = [&](ValueId a, ValueId b) {
            return get(a).integer == get(b).integer && get(a).integer_high == get(b).integer_high;
        };
        struct Row {
            Group fields, reads, fallback;
            BlockId edge, other;
        };
        std::array<Row, 4> rows;
        std::array<C, 4> conversions;
        Set loaded;
        int saving = 0;
        for (unsigned i = 0; i < 4; ++i) {
            auto& row = rows[i];
            for (unsigned j = 0; j < columns.size(); ++j) {
                auto id = get(columns[j][i]).operands[1];
                while (get(id).kind == K::Cast && get(id).cast == CastOperation::Reinterpret &&
                       single(p.m, get(get(id).operands[0]).type))
                    id = get(id).operands[0];
                // An integer field occupies the same four bytes in each row.
                // Transpose its bits along with the other fields, then
                // convert the column once, with the original signedness.
                const auto& field = get(id);
                const bool integer = field.kind == K::Cast &&
                    (field.cast == C::SignedIntegerToFloat || field.cast == C::UnsignedIntegerToFloat);
                const auto conversion = integer ? field.cast : C::Reinterpret;
                if (!i) conversions[j] = conversion;
                else if (conversions[j] != conversion) return false;
                if (integer) {
                    if (!local(id) || p.uses.uses(id).size() != 1 || !plain(field) ||
                        boundaries[position(id)] != boundaries[position(at)]) return false;
                    if (!i) {
                        // Price a converted column only at an output.
                        // An intermediate record needs a plan for its
                        // scalar readers and their field locations too.
                        const auto dst = p.access(columns[j][0]);
                        if (!dst || (dst->address.base == MemoryAddress::Base::Slot &&
                                     dst->address.own)) return false;
                        const auto op = field.cast == C::SignedIntegerToFloat ? Op::SignedLanesToFloat :
                            Op::UnsignedLanesToFloat;
                        const auto cost = p.work(op, 128);
                        if (!cost) return false;
                        saving += 4 - int(cost);
                    }
                    id = field.operands[0];
                }
                const auto matches = [&](ValueId value) {
                    if (!integer) return single(p.m, get(value).type);
                    const auto& t = p.m.type(get(value).type);
                    return t.kind == hir::Type::Kind::Builtin &&
                        (t.builtin == BuiltinType::I32 || t.builtin == BuiltinType::U32);
                };
                // Record pieces can reach the numeric conversion through
                // unsigned carriers. Only look through bit-preserving views.
                while (integer && get(id).kind == K::Cast && get(id).cast == C::Reinterpret &&
                       matches(id) && p.uses.uses(id).size() == 1)
                    id = get(id).operands[0];
                const auto& phi = get(id);
                if (phi.kind != K::Phi || phi.incoming.size() != 2 || p.uses.uses(id).size() != 1 ||
                    !matches(id)) return false;
                auto a = phi.incoming[0], b = phi.incoming[1];
                if (get(a.value).kind != K::PointerLoad) std::swap(a, b);
                // An integer zero has the same bits as the floating
                // fallback used to assemble a row before the transpose.
                if (get(a.value).kind != K::PointerLoad ||
                    get(b.value).kind != (integer ? K::ConstantInteger : K::ConstantFloating) ||
                    !matches(a.value) || !matches(b.value) || (integer && get(b.value).integer) ||
                    p.uses.definition_block(a.value) != a.predecessor ||
                    p.uses.uses(a.value).size() != 1 || !loaded.insert(a.value.value).second) return false;
                if (!row.fields.empty() &&
                    (row.edge != a.predecessor || row.other != b.predecessor ||
                     p.uses.definition_block(row.fields[0]) != p.uses.definition_block(id))) return false;
                row.fields.push_back(id);
                row.reads.push_back(a.value);
                row.fallback.push_back(b.value);
                row.edge = a.predecessor;
                row.other = b.predecessor;
            }
            if (!std::ranges::equal(row.fallback, rows[0].fallback, equal)) return false;
            if (!read_only(row.edge)) return false;
            for (unsigned j = 1; j < 4; ++j)
                if (!adjacent(row.reads[0], row.reads[j], j) ||
                    position(row.reads[j]) <= position(row.reads[j - 1])) return false;
            const auto read = p.memory(row.reads[0], 4, false);
            const auto write = p.memory(columns[i][0], 4, true);
            if (!read || !write) return false;
            saving += int(p.memory(row.reads[0], 1, false, 4)) - int(read) +
                      int(p.memory(columns[i][0], 1, true, 4)) - int(write);
        }

        // Interleave lanes, then interleave pairs. Ask for each actual
        // permutation, including its issue price, before changing the IR.
        constexpr std::array<LaneMask, 4> masks{{
            {0, 4, 1, 5}, {2, 6, 3, 7}, {0, 1, 4, 5}, {2, 3, 6, 7}}};
        const auto query = [&](unsigned n) { return LanePermutation{32, true, {masks[n].data(), 4}}; };
        for (unsigned i = 0; i < masks.size(); ++i) {
            const auto recipe = p.target.lane_permutation(query(i));
            if (!recipe) return false;
            saving -= 2 * int(recipe->issue);
        }
        const auto& defaults = rows[0].fallback;
        const auto broadcast = p.work(Op::BroadcastFloat, 128), insert = p.work(Op::InsertFloat, 128);
        if (!broadcast || !insert) return false;
        saving -= int(broadcast);
        for (auto id : defaults) {
            if (!equal(id, defaults.front())) saving -= int(insert);
        }
        // The same incoming value cannot coalesce with several live
        // destinations. Price those extra edge copies at half frequency
        // for each two-way join.
        for (unsigned i = 1; i < 4; ++i)
            for (unsigned j = 0; j < i; ++j)
                if (defaults[j] == defaults[i]) {
                    saving += int(rows.size() / 2);
                    break;
                }
        if (saving <= 0) return false;

        const auto& entry = p.f.blocks[p.f.entry.value];
        auto place = std::ranges::find_if(entry.values, [&](ValueId id) {
            return get(id).kind != K::Parameter && get(id).kind != K::Phi;
        });
        if (place == entry.values.end()) return false;
        const auto lane = *p.m.builtin(BuiltinType::F32);
        const auto type = p.m.vector_of(lane, 4);
        const auto constant = [&](unsigned i) {
            auto c = get(defaults[i]);
            c.kind = K::ConstantFloating;
            c.type = lane;
            return p.append(*place, std::move(c));
        };
        auto fallback = p.emit(*place, K::Splat, type, {constant(0)});
        for (unsigned i = 1; i < 4; ++i)
            if (!equal(defaults[i], defaults[0]))
                fallback = p.emit(*place, K::InsertElement, type, {fallback, p.lane(*place, i), constant(i)});
        Group wide;
        for (const auto& row : rows) {
            const auto input = Region{p, p.f.blocks[row.edge.value], 0}.load(row.reads, type, false);
            auto phi = get(row.fields[0]);
            phi.type = type;
            for (auto& e : phi.incoming) e.value = e.predecessor == row.edge ? input : fallback;
            wide.push_back(p.append(row.fields[0], std::move(phi)));
        }
        const auto pair = [&](unsigned mask, ValueId a, ValueId b) {
            return permute_lanes(p.f, p.target, query(mask), std::array{a, b}, [&](ManagedValue v) {
                v.location = get(at).location;
                v.inline_site = get(at).inline_site;
                return p.append(at, std::move(v));
            });
        };
        for (unsigned i = 0; i < 2; ++i) {
            const auto a = pair(i, wide[0], wide[1]), b = pair(i, wide[2], wide[3]);
            for (unsigned j = 0; j < 2; ++j) {
                const auto k = 2 * i + j;
                auto value = pair(2 + j, a, b);
                const auto op = conversions[k];
                if (op != C::Reinterpret) {
                    const auto element = op == C::SignedIntegerToFloat ?
                        BuiltinType::I32 : BuiltinType::U32;
                    const auto bits = p.m.vector_of(*p.m.builtin(element), 4);
                    value = p.emit(at, K::Cast, bits, {value});
                    value = p.emit(at, K::Cast, type, {value});
                    p.f.values[value.value].cast = op;
                }
                store_group(columns[k], value);
            }
        }
        return true;
    }

    void store_group(const Group& ids, ValueId value) {
        auto& store = p.f.values[ids.back().value];
        store.operands = {get(ids.front()).operands[0], value};
        widen(store, get(ids.front()).memory_alignment);
        for (auto id : ids) if (id != ids.back()) p.removed.insert(id.value);
    }

    // Several rows can use the same intermediate results. Costing one
    // store at a time would keep those results (and their inputs) alive
    // in scalar form for all the other stores. Try one closed graph first.
    // Schedule each operation at its last lane, not at the final store.
    bool together(Shape shape) {
        const unsigned lanes = shape.lanes, bits = shape.bits;
        if (p.options.floating_environment.traps || shape.low_pair()) return false;
        std::vector<Group> roots;
        Group run;
        for (unsigned i = 0; i < block.values.size(); ++i) {
            const auto id = block.values[i];
            p.pos[id.value] = i;
            if (get(id).kind != K::PointerStore) continue;
            if (!store_lane(p.f, p.m, get(id))) {
                run.clear();
                continue;
            }
            if (!run.empty() && !adjacent(run.back(), id, 1)) run.clear();
            run.push_back(id);
            if (run.size() == lanes) {
                roots.push_back(std::move(run));
                run.clear();
            }
        }
        if (roots.size() < 2) return false;

        // A packed value may live across a call or a lifetime marker,
        // but no group may move one of its lanes across that boundary.
        std::vector<unsigned> boundaries;
        unsigned segment = 0;
        for (auto id : block.values) {
            if (barrier(p, get(id))) ++segment;
            boundaries.push_back(segment);
        }
        const auto legal = [&](const Group& ids, bool store) {
            for (unsigned i = 1; i < lanes; ++i)
                if (position(ids[i - 1]) >= position(ids[i]) || !adjacent(ids[0], ids[i], i))
                    return false;
            return boundaries[position(ids.front())] == boundaries[position(ids.back())] &&
                   movable(ids, store);
        };
        int saving = 0;
        Set covered, casts;
        for (const auto& output : roots) {
            if (!legal(output, true)) return false;
            const auto cost = p.memory(output.front(), lanes, true);
            if (!cost) return false;
            saving += int(p.memory(output.front(), 1, true, lanes)) - int(cost);
            // Check subsequent loads against the entire store movement,
            // even if both moves on their own would have been legal.
            remember(output, true);
            for (auto id : output) covered.insert(id.value);
        }

        if (lanes == 4 && roots.size() >= 4) {
            bool transposed = false;
            for (std::size_t i = 0; i + 4 <= roots.size(); ++i) {
                if (!transpose(std::span(roots).subspan(i, 4), boundaries)) continue;
                i += 3;
                transposed = true;
            }
            if (transposed) return true;
        }

        struct Pack {
            Group ids;
            K kind;
            ValueId at;
            std::vector<unsigned> inputs{};
            bool mask{}, pairs{};
        };
        constexpr std::array<std::uint8_t, 4> halves{0, 1, 4, 5};
        const LanePermutation join{32, true, halves};
        std::map<Group, unsigned, Order> index;
        std::vector<Pack> packs;
        bool shared = false;
        const auto build = [&](auto& self, Group ids, ValueId use, bool mask, unsigned depth)
                -> std::optional<unsigned> {
            if (depth >= 128) return {};
            for (auto& id : ids) {
                while (local(id) && get(id).kind == K::Cast && get(id).cast == CastOperation::Reinterpret &&
                       single(p.m, get(id).type) && single(p.m, get(get(id).operands[0]).type)) {
                    covered.insert(id.value);
                    casts.insert(id.value);
                    id = get(id).operands[0];
                }
                if (single(p.m, get(id).type) == mask ||
                    (local(id) && position(id) >= position(use))) return {};
            }
            const bool same = std::ranges::all_of(ids, [&](ValueId id) { return id == ids.front(); });
            if (auto it = index.find(ids); it != index.end()) {
                auto& pack = packs[it->second];
                if (pack.kind == K::Splat && position(use) < position(pack.at)) pack.at = use;
                shared |= !same;
                return it->second;
            }
            const auto first = ids.front();
            const auto& v = get(first);
            const bool match = !same && local(first) && std::ranges::all_of(ids, [&](ValueId id) {
                return local(id) && get(id).kind == v.kind && get(id).binary == v.binary &&
                    plain(get(id)) && boundaries[position(id)] == boundaries[position(first)];
            });
            Pack pack{ids, K::Splat, use};
            if (match && ((v.kind == K::Binary &&
                           (mask ? is_comparison(v.binary) : arithmetic(v.binary).has_value())) ||
                          (!mask && v.kind == K::Select))) {
                const auto op = mask ? Op::Compare : v.kind == K::Select ? Op::Select : *arithmetic(v.binary);
                const auto cost = p.work(op, bits);
                if (!cost) return {};
                saving += int(lanes * std::max(1U, p.work(op, 32))) - int(cost);
                pack.kind = v.kind;
                pack.at = *std::ranges::max_element(ids, {}, [&](ValueId id) { return position(id); });
                pack.mask = mask;
                for (unsigned side = 0; side < v.operands.size(); ++side) {
                    Group input;
                    for (auto id : ids) input.push_back(get(id).operands[side]);
                    auto child = self(self, std::move(input), pack.at, v.kind == K::Select && !side, depth + 1);
                    if (!child) return {};
                    pack.inputs.push_back(*child);
                }
            } else if (mask) {
                return {};
            } else if (match && v.kind == K::PointerLoad && legal(ids, false)) {
                const auto cost = p.memory(first, lanes, false);
                if (!cost) return {};
                saving += int(p.memory(first, 1, false, lanes)) - int(cost);
                pack.kind = K::PointerLoad;
                pack.at = first;
            } else {
                const auto splat = p.work(Op::BroadcastFloat, bits), insert = p.work(Op::InsertFloat, bits);
                if (!splat || (!same && !insert)) return {};
                auto cost = splat + (same ? 0 : (lanes - 1) * insert);
                // Two low pairs and one shuffle can be cheaper than
                // inserting three independent scalar arguments in turn.
                if (!same && lanes == 4) {
                    const auto pair = p.work(Op::JoinFloatPair, bits);
                    const auto merge = p.target.lane_permutation(join);
                    if (pair && merge && 2 * pair + merge->issue < cost) {
                        pack.pairs = true;
                        cost = 2 * pair + merge->issue;
                    }
                }
                saving -= int(cost);
            }
            if (pack.kind != K::Splat)
                for (auto id : ids) if (!covered.insert(id.value).second) return {};
            const auto result = static_cast<unsigned>(packs.size());
            index.emplace(ids, result);
            packs.push_back(std::move(pack));
            return result;
        };
        std::vector<unsigned> outputs;
        for (const auto& root : roots) {
            Group data;
            for (auto id : root) data.push_back(get(id).operands[1]);
            auto value = build(build, std::move(data), root.back(), false, 0);
            if (!value) return false;
            outputs.push_back(*value);
        }
        if (!shared || saving <= 0) return false;
        const auto outside = [&](ValueId id) {
            return std::ranges::any_of(p.uses.uses(id), [&](const ValueUse& use) {
                return !use.user || !covered.contains(use.user->value);
            });
        };
        // A qualifier conversion can also feed a scalar consumer.
        // Follow retained paths back to the producer we must charge.
        for (auto id : casts) {
            if (!outside({id})) continue;
            while (casts.contains(id) && covered.erase(id))
                id = get({id}).operands.front().value;
        }
        Set extracts;
        for (const auto& pack : packs) {
            for (auto id : pack.ids) {
                if (pack.kind == K::Splat) {
                    if (covered.contains(id.value)) return false;
                } else if (outside(id)) {
                    if (pack.mask || std::ranges::any_of(p.uses.uses(id), [&](const ValueUse& use) {
                            return use.user && local(*use.user) && !covered.contains(use.user->value) &&
                                   position(*use.user) < position(pack.at);
                        })) return false;
                    const auto cost = p.work(Op::ExtractFloat, bits);
                    if (!cost) return false;
                    saving -= int(cost);
                    extracts.insert(id.value);
                }
            }
        }
        if (saving <= 0) return false;

        const auto type = p.m.vector_of(*p.m.builtin(BuiltinType::F32), lanes);
        const auto mask = p.m.vector_of(*p.m.builtin(BuiltinType::I32), lanes);
        Group values;
        for (const auto& pack : packs) {
            const auto& ids = pack.ids;
            const auto at = pack.at;
            ValueId result;
            if (pack.kind == K::PointerLoad) {
                result = load(ids, type, false);
            } else if (pack.pairs) {
                const auto pair = [&](unsigned i) {
                    const auto low = p.emit(at, K::RecordFloatPair, *p.m.builtin(BuiltinType::F64),
                                            {ids[i], ids[i + 1]});
                    return p.emit(at, K::Cast, type, {low});
                };
                result = permute_lanes(p.f, p.target, join, std::array{pair(0), pair(2)}, [&](ManagedValue v) {
                    v.location = get(at).location;
                    v.inline_site = get(at).inline_site;
                    return p.append(at, std::move(v));
                });
            } else if (pack.kind == K::Splat) {
                result = p.emit(at, K::Splat, type, {ids.front()});
                for (unsigned i = 1; i < lanes; ++i)
                    if (ids[i] != ids.front())
                        result = p.emit(at, K::InsertElement, type, {result, p.lane(at, i), ids[i]});
            } else {
                Group inputs;
                for (auto input : pack.inputs) inputs.push_back(values[input]);
                result = p.emit(at, pack.kind, pack.mask ? mask : type, std::move(inputs));
                p.f.values[result.value].binary = get(ids.front()).binary;
                for (unsigned i = 0; i < lanes; ++i)
                    if (extracts.contains(ids[i].value))
                        p.replacements.add(ids[i], p.extract(at, result, i, ids[i]));
            }
            values.push_back(result);
        }
        for (unsigned i = 0; i < roots.size(); ++i) store_group(roots[i], values[outputs[i]]);
        return true;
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
            if (best.version) {
                p.versions.push_back(std::move(*best.version));
                return true;
            }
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

// A wide snapshot can feed field reads as well as a whole-object copy.
// Follow *all* addresses of the slot, including casts used for scalar
// accesses. Unknown users, a second write, a join or an escaping address
// keep the original slot. Nothing here reloads the original object.
bool forward_images(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                    const CompilerOptions& options, std::span<const RecordRegisterPiece> returns) {
    if (f.slots.empty()) return false;
    const auto wide = [&](hir::TypeId id) {
        return m.type(id).kind == hir::Type::Kind::Vector && hir::type_bits(m, id) == 128;
    };
    if (std::ranges::none_of(f.values, [&](const ManagedValue& v) {
            return v.kind == K::PointerStore && wide(f.values[v.operands.back().value].type);
        })) return false;
    const bool vector_result = returns.size() == 1 && returns.front().offset == 0 &&
        returns.front().bytes == 16 && !returns.front().low_padding_bits && wide(returns.front().type);
    Planner p{f, m, target, options};
    struct Image {
        std::optional<ValueId> store;
        Group reads, limits;
        std::optional<BlockId> block;
        bool invalid{}, returned{};
    };
    std::vector<Image> images(f.slots.size());
    for (const auto& block : f.blocks) {
        unsigned position = 0;
        for (auto id : block.values) p.pos[id.value] = position++;
    }
    for (const auto& v : f.values) {
        // An out or inout cell is a call operand without a SlotAddress use.
        for (const auto& argument : v.call_arguments)
            if (argument.cell) images[argument.cell->value].invalid = true;
        if (!v.slot) continue;
        const auto slot = v.slot->value;
        auto& image = images[slot];
        if (v.kind == K::LifetimeStart || v.kind == K::LifetimeEnd) {
            image.limits.push_back(v.id);
            continue;
        }
        if (v.kind != K::SlotAddress) {
            image.invalid = true;
            continue;
        }
        Group pending{v.id};
        while (!pending.empty() && !image.invalid) {
            const auto address = pending.back();
            pending.pop_back();
            for (const auto& use : p.uses.uses(address)) {
                // A full vector result may now have one packed definition
                // where boundary lowering originally saw four field writes.
                if (vector_result && use.kind == UseKind::Terminator && (!image.block || *image.block == use.block)) {
                    const auto& end = f.blocks[use.block.value].terminator;
                    const auto a = p.aa.decompose(address);
                    if (end.kind == TerminatorKind::Return && end.in_memory && end.value == address &&
                        a.base == MemoryAddress::Base::Slot && a.id == slot && !a.index && !a.offset) {
                        image.block = use.block;
                        image.returned = true;
                        continue;
                    }
                }
                if (!use.user || use.kind != UseKind::Operand || use.index != 0) {
                    image.invalid = true;
                    break;
                }
                const auto& user = p.get(*use.user);
                if (user.kind == K::Cast || user.kind == K::IndexedAddress) {
                    pending.push_back(user.id);
                    continue;
                }
                const auto a = p.access(user.id);
                if (!plain(user) || !a || a->address.base != MemoryAddress::Base::Slot ||
                    a->address.id != slot || a->address.index || a->address.offset < 0 ||
                    a->address.offset % 4 || a->size > 16 || std::uint64_t(a->address.offset) > 16 - a->size ||
                    (image.block && *image.block != use.block)) {
                    image.invalid = true;
                    break;
                }
                image.block = use.block;
                if (user.kind == K::PointerStore && !image.store && a->size == 16 &&
                    wide(p.get(user.operands[1]).type)) image.store = user.id;
                else if (user.kind == K::PointerLoad && (single(m, user.type) || wide(user.type)))
                    image.reads.push_back(user.id);
                else image.invalid = true;
            }
        }
    }
    const auto element = *m.builtin(BuiltinType::F32);
    for (const auto& slot : f.slots) {
        const auto& image = images[slot.id.value];
        if (slot.is_volatile || slot.physical_location || slot.live_on_return || slot.source_parameter ||
            image.invalid || !image.store || (image.reads.empty() && !image.returned)) continue;
        const auto store = *image.store;
        const auto source = p.get(store).operands[1];
        const auto& original = p.get(source);
        if (std::ranges::any_of(image.reads, [&](ValueId id) { return p.pos[id.value] <= p.pos[store.value]; }))
            continue;
        if (std::ranges::any_of(image.limits, [&](ValueId id) {
                return p.uses.definition_block(id) == image.block && p.pos[id.value] > p.pos[store.value] &&
                       (image.returned || std::ranges::any_of(image.reads, [&](ValueId load) {
                           return p.pos[load.value] > p.pos[id.value];
                       }));
            })) continue;
        if (std::ranges::any_of(image.reads, [&](ValueId id) {
                return wide(p.get(id).type) && std::ranges::any_of(p.uses.uses(id), [&](const ValueUse& use) {
                    if (!use.user) return true;
                    const auto& user = p.get(*use.user);
                    if (user.kind == K::RecordPieces) return false;
                    // A store of all the bytes can consume a packed result
                    // in its original bank, even when the copy used an
                    // integer vector to transport those bytes.
                    return slot.result || *m.type(original.type).element != element ||
                        user.kind != K::PointerStore || !plain(user) ||
                        use.kind != UseKind::Operand || use.index != 1;
                });
            })) continue;
        // A raw image transported in a register may change its element
        // type only when all its consumers store the same bytes.
        if (*m.type(original.type).element != element) {
            if (original.kind != K::PointerLoad || !plain(original) ||
                std::ranges::any_of(p.uses.uses(source), [&](const auto& use) {
                    return !use.user || use.kind != UseKind::Operand || use.index != 1 ||
                           p.get(*use.user).kind != K::PointerStore || !plain(p.get(*use.user));
                })) continue;
            const auto type = m.vector_of(element, 4);
            const auto assign = [&](ValueId id) {
                const auto address = p.pointer(id, p.get(id).operands.front(), type);
                p.f.values[id.value].operands.front() = address;
            };
            assign(source);
            p.f.values[source.value].type = type;
            for (const auto& use : p.uses.uses(source)) if (*use.user != store) assign(*use.user);
        }
        for (auto id : image.reads) {
            ValueId value = source;
            if (single(m, p.get(id).type)) {
                const auto index = static_cast<unsigned>(p.access(id)->address.offset / 4);
                value = p.extract(id, source, index, id);
            } else if (p.get(id).type != p.get(source).type) {
                value = p.emit(id, K::Cast, p.get(id).type, {source});
                p.f.values[value.value].cast = CastOperation::Reinterpret;
            }
            p.replacements.add(id, value);
        }
        if (image.returned) {
            auto& end = f.blocks[image.block->value].terminator;
            end.value = p.emit(store, K::RecordPieces, f.result_type, {source});
            end.in_memory = false;
            end.memory_alignment = 0;
        }
        p.removed.insert(store.value);
    }
    if (p.removed.empty()) return false;
    p.finish();
    return true;
}

// Interpret only the control and addressing of a small nest. Data operations
// form a tree per result, in the original operand order. This precedes both
// peeling and address selection, so a column need not already be a constant
// subscript, nor a row a pointer induction.
struct Rows {
    using B = BinaryOperation;
    ManagedFunction& f;
    hir::Module& m;
    const Subtarget& target;
    const CompilerOptions& options;
    const CanonicalLoop& loop;
    const UseLists& uses;
    hir::TypeId lane;
    unsigned bytes;
    bool fp;

    const ManagedValue& get(ValueId id) const { return f.values[id.value]; }
    bool element(hir::TypeId t) const {
        const auto& type = m.type(t);
        return type.kind == hir::Type::Kind::Builtin && type.builtin == m.type(lane).builtin &&
               !type.is_volatile && !type.is_atomic;
    }

    struct Scalar {
        std::optional<ValueId> base{}, index{};
        std::uint64_t scale{}, offset{};
        unsigned data{};
        bool literal() const { return !base && !index && !data; }
        bool same_base(const Scalar& other) const {
            return base == other.base && index == other.index && scale == other.scale;
        }
    };
    struct Expr {
        ValueId source;
        Scalar address{};
        unsigned left{}, right{};
    };
    // Zero denotes a control value, not a node in a result tree.
    std::vector<Expr> nodes{{}}, stores{};
    std::unordered_map<unsigned, Scalar> state{};
    BlockId exit{};

    Scalar value(ValueId id) {
        if (auto it = state.find(id.value); it != state.end()) return it->second;
        const auto& v = get(id);
        if (v.kind == K::ConstantInteger) return {.offset = v.integer};
        if (m.type(v.type).kind == hir::Type::Kind::Pointer) return {.base = id};
        return {.index = id, .scale = 1};
    }

    unsigned operand(Scalar s, ValueId id) {
        if (s.data) return element(get(id).type) ? s.data : 0;
        // The initial zero of an integer recurrence may be a phi.
        if (!s.literal() || !element(get(id).type) || s.offset ||
            (get(id).kind != K::ConstantInteger && get(id).kind != K::Phi)) return 0;
        nodes.push_back({id, {}, 0, 0});
        return static_cast<unsigned>(nodes.size() - 1);
    }

    bool evaluate(const ManagedValue& v, Scalar& result) {
        const auto& args = v.operands;
        const auto bits = detail::integer_bits(m, v.type);
        if (v.kind == K::ConstantInteger) {
            result.offset = v.integer;
            return true;
        }
        if (v.kind == K::ConstantFloating) {
            nodes.push_back({v.id});
            result.data = static_cast<unsigned>(nodes.size() - 1);
            return true;
        }
        if (args.empty()) return false;
        const auto a = value(args[0]);
        const auto from = get(args[0]).type;
        const auto width = detail::integer_bits(m, from);
        if (v.kind == K::Cast) {
            if (a.literal() && width && bits) {
                const auto n = fold_integer_cast(v.cast, a.offset, width, bits);
                if (!n) return false;
                result.offset = n->low;
                return true;
            }
            if (v.cast != CastOperation::Reinterpret ||
                (!(element(from) && element(v.type)) &&
                 !(a.base && m.type(v.type).kind == hir::Type::Kind::Pointer))) return false;
            result = a;
            return true;
        }
        if (v.kind == K::PointerLoad || v.kind == K::PointerStore) {
            if (!plain(v) || !a.base || a.offset > INT32_MAX || m.type(from).address_space ||
                !m.type(from).pointee || !element(*m.type(from).pointee)) return false;
            if (v.kind == K::PointerStore) {
                const auto x = value(args[1]);
                if (!x.data || !element(get(args[1]).type) || stores.size() == 32) return false;
                if (!stores.empty() && (!a.same_base(stores.front().address) ||
                    a.offset != stores.back().address.offset + bytes)) return false;
                stores.push_back({v.id, a, x.data});
            } else {
                if (!element(v.type)) return false;
                nodes.push_back({v.id, a});
                result.data = static_cast<unsigned>(nodes.size() - 1);
            }
            return true;
        }
        if (args.size() != 2) return false;
        const auto b = value(args[1]);
        if (v.kind == K::IndexedAddress) {
            const auto& ptr = m.type(v.type);
            if (!a.base || !ptr.pointee || ptr.address_space || b.data || b.base ||
                (a.index && b.index) || detail::integer_bits(m, get(args[1]).type) != m.address_bits)
                return false;
            const auto stride = hir::layout_size(m, *ptr.pointee, target.target()).value_or(0);
            if (!stride) return false;
            result = a;
            result.offset += b.offset * stride;
            if (b.index) {
                result.index = b.index;
                result.scale = b.scale * stride;
            }
            return true;
        }
        if (v.kind != K::Binary) return false;
        if (a.literal() && b.literal() && width) {
            const auto n = fold_integer_binary(v.binary, a.offset, b.offset, width);
            if (!n) return false;
            result.offset = n->low;
            return true;
        }
        if (a.data || b.data) {
            if (!element(v.type) || (v.binary != B::Add && v.binary != B::Subtract &&
                                     v.binary != B::Multiply)) return false;
            const auto x = operand(a, args[0]), y = operand(b, args[1]);
            if (!x || !y) return false;
            nodes.push_back({v.id, {}, x, y});
            result.data = static_cast<unsigned>(nodes.size() - 1);
            return true;
        }
        // Split off a constant only at pointer width. A narrower sum
        // could wrap before its extension and break adjacency.
        if (bits != m.address_bits || a.base || b.base || (!a.literal() && !b.literal())) return false;
        result = a.literal() ? b : a;
        const auto n = a.literal() ? a.offset : b.offset;
        if (v.binary == B::Add) result.offset += n;
        else if (v.binary == B::Multiply) {
            result.scale *= n;
            result.offset *= n;
        } else return false;
        return true;
    }

    bool trace() {
        auto prev = loop.preheader, at = loop.header;
        unsigned steps = 0, work = 0;
        while (loop.blocks.contains(at.value)) {
            const auto& block = f.blocks[at.value];
            if (++steps > 512 || (work += block.values.size()) > 4096) return false;
            std::vector<std::pair<unsigned, Scalar>> incoming;
            for (auto id : block.values) if (get(id).kind == K::Phi) {
                auto x = detail::incoming_from(get(id), prev);
                if (!x) return false;
                incoming.emplace_back(id.value, value(*x));
            }
            for (auto [id, x] : incoming) state[id] = x;
            for (auto id : block.values) if (get(id).kind != K::Phi) {
                Scalar s;
                if (!evaluate(get(id), s)) return false;
                state[id.value] = s;
            }
            prev = at;
            const auto& term = block.terminator;
            if (term.kind == TerminatorKind::Branch) at = term.successors.front();
            else if (term.kind == TerminatorKind::ConditionalBranch) {
                const auto test = value(*term.value);
                if (!test.literal()) return false;
                at = term.successors[test.offset ? 0 : 1];
            } else return false;
        }
        exit = at;
        return stores.size() >= 2 && std::ranges::none_of(f.blocks[exit.value].values,
            [&](auto id) { return get(id).kind == K::Phi; });
    }

    struct Read { Scalar start; std::uint64_t end; bool separate{}; };
    std::vector<Read> reads{};
    void cover(Scalar start, std::uint64_t end) {
        auto it = std::ranges::find_if(reads, [&](auto r) { return r.start.same_base(start); });
        if (it == reads.end()) reads.push_back({start, end});
        else {
            it->start.offset = std::min(it->start.offset, start.offset);
            it->end = std::max(it->end, end);
        }
    }

    struct Pack { Expr expr; bool broadcast; std::uint64_t row_step; };
    std::vector<Pack> packs{};
    struct Result {
        unsigned root;
        std::optional<unsigned> extra{};
    };
    std::vector<Result> roots{};
    unsigned lanes{}, products{};

    std::optional<unsigned> pack(const std::vector<unsigned>& group, unsigned depth = 0) {
        if (depth > 16 || packs.size() >= 128) return {};
        auto x = nodes[group.front()];
        const auto& v = get(x.source);
        bool broadcast = true, adjacent = true;
        // A row can span several registers, e.g. four doubles on
        // a target with two lanes. Transpose one square at a time.
        auto row_step = nodes[group[1]].address.offset - x.address.offset;
        if (row_step < lanes * bytes || row_step > INT32_MAX) row_step = 0;
        for (unsigned i = 1; i < lanes; ++i) {
            const auto& y = nodes[group[i]];
            const auto& w = get(y.source);
            if (v.kind != w.kind || v.binary != w.binary ||
                !x.address.same_base(y.address) ||
                (v.kind == K::ConstantFloating && x.source != y.source)) return {};
            broadcast &= x.address.offset == y.address.offset;
            adjacent &= x.address.offset + i * bytes == y.address.offset;
            if (x.address.offset + i * row_step != y.address.offset) row_step = 0;
        }
        if (v.kind == K::PointerLoad) {
            if (!adjacent && !broadcast && !row_step) return {};
            for (unsigned i = 0; i < packs.size(); ++i) {
                const auto& p = packs[i];
                if (p.broadcast == broadcast && p.row_step == row_step && x.address.same_base(p.expr.address) &&
                    x.address.offset == p.expr.address.offset) return i;
            }
            cover(x.address, nodes[group.back()].address.offset + bytes);
        } else if (v.kind == K::Binary) {
            const auto code = target.vector_operation({*arithmetic(v.binary), bytes * 8, lanes * bytes * 8, fp});
            if (!code || code->empty()) return {};
            std::vector<unsigned> a, b;
            for (auto i : group) {
                a.push_back(nodes[i].left);
                b.push_back(nodes[i].right);
            }
            const auto left = pack(a, depth + 1), right = pack(b, depth + 1);
            if (!left || !right) return {};
            x.left = *left;
            x.right = *right;
            products += v.binary == B::Multiply;
        }
        packs.push_back({x, broadcast, row_step});
        return static_cast<unsigned>(packs.size() - 1);
    }

    struct Bundle {
        std::vector<unsigned> members;
        detail::Transpose transpose{};
    };
    std::vector<Bundle> bundles{};

    // A run of broadcasts can share a load on a machine with
    // multiply-by-element. A run of columns can share a transpose,
    // but only when every scalar in the rectangle was actually read.
    bool bundle(unsigned width) {
        bundles.clear();
        const auto element_op = target.vector_operation({Op::MultiplyByElement, bytes * 8, width, fp});
        const bool by_element = options.machine_combine && element_op && !element_op->empty();
        std::vector<bool> used(packs.size());
        for (unsigned i = 0; i < packs.size(); ++i) {
            const auto& p = packs[i];
            if (used[i] || (!p.row_step && !(by_element && p.broadcast))) continue;
            const auto& start = p.expr.address;
            if (!start.base) continue;
            Bundle group;
            for (unsigned j = 0; j < lanes; ++j) {
                const auto next = std::ranges::find_if(packs, [&](const auto& q) {
                    return p.row_step == q.row_step && p.broadcast == q.broadcast &&
                        q.expr.address.same_base(start) && q.expr.address.offset == start.offset + j * bytes;
                });
                if (next == packs.end()) break;
                const auto member = static_cast<unsigned>(next - packs.begin());
                if (member < i || used[member]) break;
                if (!p.row_step) {
                    LaneMask mask;
                    mask.fill(static_cast<std::uint8_t>(j));
                    if (!target.lane_permutation({bytes * 8, fp, {mask.data(), lanes}})) break;
                }
                group.members.push_back(member);
            }
            if (p.row_step && (group.members.size() != lanes ||
                !group.transpose.plan(target, bytes * 8, fp, lanes, lanes, false, {}))) return false;
            if (group.members.size() == lanes) {
                for (auto k : group.members) used[k] = true;
                bundles.push_back(std::move(group));
            }
        }
        return true;
    }

    bool plan(unsigned width) {
        lanes = width / (bytes * 8);
        if (lanes < 2 || stores.size() % lanes) return false;
        reads.clear();
        roots.clear();
        packs.clear();
        products = 0;
        for (unsigned i = 0; i < stores.size(); i += lanes) {
            std::vector<unsigned> group;
            for (unsigned j = i; j < i + lanes; ++j) group.push_back(stores[j].left);
            // Affine products may add a translation only in the last
            // column. Keep that addition scalar, since adding zero in
            // the other lanes could change the sign of a zero result.
            Result result{};
            const auto& last = nodes[group.back()];
            if (last.left && get(last.source).binary == B::Add &&
                nodes[last.left].source == nodes[group.front()].source &&
                get(nodes[last.right].source).kind == K::PointerLoad) {
                result.extra = last.right;
                const auto& a = nodes[last.right].address;
                cover(a, a.offset + bytes);
                group.back() = last.left;
            }
            const auto before = products;
            auto root = pack(group);
            if (!root || products - before < 2) return false;
            result.root = *root;
            roots.push_back(result);
        }
        if (reads.empty() || packs.size() > resolved_unsigned(options, "f.vector-loop-growth") ||
            !bundle(width)) return false;
        // Inlined products often operate on independent slots or
        // objects. Only unknown storage needs a dynamic range test.
        const AccessAnalysis access(f, m, target.target());
        const auto dst = access.decompose(*stores.front().address.base);
        unsigned checks = 0;
        for (auto& r : reads) {
            const auto src = access.decompose(*r.start.base);
            r.separate = dst.base != MemoryAddress::Base::Value && src.base != MemoryAddress::Base::Value &&
                         (dst.base != src.base || dst.id != src.id);
            checks += !r.separate;
        }
        // A fully expanded dot product on distinct storage already
        // exposes each element to forwarding and ordinary SLP. Packing
        // it now can force the producer to write every lane to memory.
        if (!checks && std::ranges::none_of(nodes, [&](const Expr& x) {
                return x.left && (nodes[x.left].source == x.source || nodes[x.right].source == x.source);
            })) return false;
        return checks <= resolved_unsigned(options, "f.vector-max-alias-checks");
    }

    void emit() {
        // Interleaving the rows keeps several accumulators alive. On
        // machines without the register space for the products or with
        // dynamic scheduling, finish each row as soon as it is ready.
        const bool interleave = target.in_order() && roots.size() <= options.unroll_factor &&
            products <= packed_output_registers(f, m, target, options, bytes * 8 * lanes);
        const auto pre = loop.preheader, head = loop.header;
        detail::LoopBuilder b{f, m, f.blocks[head.value].location};
        const auto fast = b.block(), slow = b.block();
        auto effect = f.blocks[fast.value].effect;
        const auto word = *m.builtin(BuiltinType::Uptr);
        const auto ptr = m.pointer_to(*m.builtin(BuiltinType::U8));
        const auto vector = m.vector_of(lane, lanes);
        const auto index = [&](BlockId at, ValueId base, ValueId offset) {
            ManagedValue v;
            v.kind = K::IndexedAddress;
            v.type = ptr;
            v.operands = {base, offset};
            return b.append(at, std::move(v));
        };
        const auto address = [&](Scalar a) {
            auto p = b.cast(pre, ptr, CastOperation::Reinterpret, *a.base);
            if (a.index) {
                const auto i = b.cast(pre, word, CastOperation::Reinterpret, *a.index);
                const auto offset = b.binary(pre, word, B::Multiply, i, b.constant(pre, word, a.scale));
                const auto base = b.cast(pre, word, CastOperation::Reinterpret, p);
                const auto sum = b.binary(pre, word, B::Add, base, offset);
                p = b.cast(pre, ptr, CastOperation::Reinterpret, sum);
            }
            if (a.offset) p = index(pre, p, b.constant(pre, word, a.offset));
            return p;
        };
        Version gate;
        gate.head = pre;
        gate.destination = address(stores.front().address);
        gate.bytes = bytes * static_cast<unsigned>(stores.size());
        Group bases;
        for (const auto& r : reads) {
            bases.push_back(address(r.start));
            if (!r.separate)
                gate.checks.push_back({{}, bases.back(), 0, static_cast<std::int64_t>(r.end - r.start.offset)});
        }
        const auto access = [&](ValueId start, std::uint64_t offset, hir::TypeId type) {
            const auto p = offset ? index(fast, start, b.constant(fast, word, offset)) : start;
            return b.cast(fast, m.pointer_to(type), CastOperation::Reinterpret, p);
        };
        const auto load = [&](const Expr& x, hir::TypeId type, std::uint64_t extra = 0) {
            unsigned j = 0;
            while (!reads[j].start.same_base(x.address)) ++j;
            ManagedValue read;
            read.kind = K::PointerLoad;
            read.type = type;
            read.location = get(x.source).location;
            read.memory_alignment = std::min(bytes, get(x.source).memory_alignment);
            if (!read.memory_alignment) read.memory_alignment = bytes;
            const auto offset = x.address.offset - reads[j].start.offset + extra;
            read.operands = {access(bases[j], offset, type)};
            return b.operation(fast, std::move(read), effect);
        };
        const auto append = [&](ManagedValue v) { return b.append(fast, std::move(v)); };
        Group values;
        std::vector<std::optional<ValueId>> available(packs.size());
        // With a full range check and deferred stores the plain reads
        // are independent. Keep the contiguous input rows together so
        // the first broadcast cannot split a pair of loads.
        if (interleave) {
            for (unsigned i = 0; i < packs.size(); ++i) {
                const auto& p = packs[i];
                if (!p.broadcast && !p.row_step && p.expr.address.base)
                    available[i] = load(p.expr, vector);
            }
        }
        std::vector<ManagedValue> pending;
        const auto store_row = [&](unsigned output) {
            const auto& store = get(stores[output * lanes].source);
            ManagedValue write;
            write.kind = K::PointerStore;
            write.type = store.type;
            write.location = store.location;
            write.memory_alignment = store.memory_alignment ? store.memory_alignment : bytes;
            auto result = values[roots[output].root];
            if (auto extra = roots[output].extra) {
                const auto last = b.constant(fast, word, lanes - 1);
                ManagedValue extract;
                extract.kind = K::ExtractElement;
                extract.type = lane;
                extract.operands = {result, last};
                auto term = append(std::move(extract));
                auto add = b.binary(fast, lane, B::Add, term, load(nodes[*extra], lane));
                ManagedValue insert;
                insert.kind = K::InsertElement;
                insert.type = vector;
                insert.operands = {result, last, add};
                result = append(std::move(insert));
            }
            write.operands = {access(gate.destination, output * lanes * bytes, vector), result};
            if (interleave) pending.push_back(std::move(write));
            else b.operation(fast, std::move(write), effect);
        };
        unsigned output = 0;
        for (const auto& p : packs) {
            const auto& x = p.expr;
            for (const auto& group : bundles) {
                if (group.members.front() != values.size()) continue;
                if (p.row_step) {
                    Group inputs;
                    for (unsigned i = 0; i < lanes; ++i) inputs.push_back(load(x, vector, i * p.row_step));
                    const auto columns = group.transpose.emit(f, target, bytes * 8, fp, lanes, std::move(inputs), append);
                    for (unsigned j = 0; j < lanes; ++j) available[group.members[j]] = columns[j];
                } else {
                    const std::array input{load(x, vector)};
                    for (unsigned j = 0; j < lanes; ++j) {
                        LaneMask mask;
                        mask.fill(static_cast<std::uint8_t>(j));
                        available[group.members[j]] = permute_lanes(f, target,
                            {bytes * 8, fp, {mask.data(), lanes}}, input, append);
                    }
                }
            }
            if (available[values.size()]) {
                values.push_back(*available[values.size()]);
                continue;
            }
            const auto& source = get(x.source);
            ManagedValue v;
            v.kind = source.kind;
            v.type = vector;
            v.location = source.location;
            if (source.kind == K::Binary) {
                v.binary = source.binary;
                v.operands = {values[x.left], values[x.right]};
                values.push_back(b.append(fast, std::move(v)));
            } else {
                ValueId input;
                if (source.kind == K::PointerLoad) {
                    input = load(x, p.broadcast ? lane : vector);
                } else {
                    v.type = lane;
                    if (source.kind == K::ConstantFloating) {
                        v.integer = source.integer;
                        v.integer_high = source.integer_high;
                    } else v.kind = K::ConstantInteger;
                    input = b.append(fast, std::move(v));
                }
                if (p.broadcast) {
                    ManagedValue splat;
                    splat.kind = K::Splat;
                    splat.type = vector;
                    splat.operands = {input};
                    input = b.append(fast, std::move(splat));
                }
                values.push_back(input);
            }
            if (output < roots.size() && values.size() == roots[output].root + 1)
                store_row(output++);
        }
        for (auto& write : pending) b.operation(fast, std::move(write), effect);
        if (interleave) order_rows(f, f.blocks[fast.value]);

        // Keep the original nest and all its effects on the overlap edge.
        const auto current = f.blocks[pre.value].terminator.effect;
        f.blocks[pre.value].terminator = {};
        auto& h = f.blocks[head.value];
        std::ranges::replace(h.predecessors, pre, slow);
        for (auto& edge : f.effects[h.effect.value].incoming)
            if (edge.predecessor == pre) edge = {slow, f.blocks[slow.value].effect};
        for (auto id : h.values)
            for (auto& edge : f.values[id.value].incoming)
                if (edge.predecessor == pre) edge.predecessor = slow;
        auto& jump = f.blocks[slow.value].terminator;
        jump.kind = TerminatorKind::Branch;
        jump.effect = f.blocks[slow.value].effect;
        jump.successors = {head};
        for (auto block : loop.blocks) f.blocks[block].copies_priced = true;
        const auto disjoint = gate.checks.empty()
            ? b.constant(pre, *m.builtin(BuiltinType::Bool), 1) : *gate.test(b);
        b.branch(pre, {fast, slow}, current, disjoint);
        b.branch(fast, {exit}, effect);
    }
};

} // namespace

bool pack_loop_rows(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                    const CompilerOptions& options, std::span<const CanonicalLoop> loops,
                    const UseLists& uses) {
    if (!options.tree_slp_vectorize || m.function(f.source).temperature == hir::FunctionTemperature::Cold)
        return false;
    for (auto it = loops.rbegin(); it != loops.rend(); ++it) {
        const auto& loop = *it;
        if (loop.blocks.size() < 4 || loop.blocks.size() > 12 ||
            f.blocks[loop.header.value].copies_priced) continue;
        bool candidate = false, closed = true;
        std::optional<hir::TypeId> type;
        for (auto member : loop.blocks) {
            const auto& block = f.blocks[member];
            if (!block.probes.empty() || block.copies_priced) closed = false;
            for (auto id : block.values) {
                const auto& v = f.values[id.value];
                if (v.kind == K::PointerStore) type = f.values[v.operands.back().value].type;
                if (v.kind == K::Binary && v.binary == BinaryOperation::Multiply) candidate = true;
                if (v.effect_input && v.kind != K::PointerLoad && v.kind != K::PointerStore) closed = false;
                for (const auto& use : uses.uses(id)) {
                    const auto owner = use.user ? uses.definition_block(*use.user) : use.block;
                    if (!owner || !loop.blocks.contains(owner->value)) closed = false;
                }
            }
            if (!closed) break;
        }
        if (!closed || !candidate || !type || m.type(*type).kind != hir::Type::Kind::Builtin) continue;
        const auto kind = m.type(*type).builtin;
        const bool fp = kind == BuiltinType::F32 || kind == BuiltinType::F64;
        const auto bits = fp ? hir::type_bits(m, *type) : detail::integer_bits(m, *type);
        if ((bits != 32 && bits != 64) || (fp && options.floating_environment.traps)) continue;
        Rows rows{f, m, target, options, loop, uses, *m.builtin(kind), bits / 8, fp};
        if (!rows.trace()) continue;
        const auto limit = preferred_vector_bits(target, options, fp, bits);
        for (unsigned width : {256U, 128U, 64U}) {
            if (width > limit || !std::ranges::any_of(target.vector_widths(),
                    [&](auto w) { return w.bits == width && w.supports(target, fp, bits); })) continue;
            if (!rows.plan(width)) continue;
            rows.emit();
            return true;
        }
    }
    return false;
}

bool pack_records(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                  const CompilerOptions& options, std::span<const RecordRegisterPiece> returns) {
    if (!options.tree_slp_vectorize || options.optimize_for != OptimizationGoal::Speed ||
        target.vector_widths().empty()) return false;

    std::optional<Planner> planner;
    std::vector<Shape> shapes;
    bool changed = false;
    for (const auto& block : f.blocks) {
        // One linear scan with no analysis construction on the common
        // path. In particular a block of integer stores has no candidates.
        unsigned stores = 0, products = 0, writes = 0;
        bool possible = false;
        for (auto id : block.values) {
            const auto& v = f.values[id.value];
            writes += v.kind == K::PointerStore;
            if (possible) continue;
            if (v.kind == K::RecordFloatPair || (store_lane(f, m, v) && ++stores == 2) ||
                (v.kind == K::Binary && v.binary == BinaryOperation::Multiply &&
                 single(m, v.type) && ++products == 2)) {
                possible = true;
            }
        }
        if (!possible) continue;
        if (!planner) {
            const auto limit = preferred_vector_bits(target, options, true, 32);
            for (const auto& w : target.vector_widths()) {
                if (w.bits < 64 || w.bits > 256 || w.bits > limit || !w.supports(target, true, 32)) continue;
                shapes.push_back({w.bits / 32, w.bits, packed_output_registers(f, m, target, options, w.bits)});
            }
            if (shapes.empty()) return false;
            planner.emplace(f, m, target, options);
            // A low carrier has no memory or ABI padding. Its spare
            // arithmetic lanes are unobservable only with exceptions masked.
            if (!options.floating_environment.traps && planner->work(Op::JoinFloatPair, 128)) {
                for (const auto w : shapes) if (w.bits == 128) {
                    shapes.push_back({2, 128, w.registers});
                    break;
                }
            }
        }
        auto& p = *planner;
        if (writes >= 8 && std::ranges::any_of(shapes, [&](Shape shape) {
                return shape.lanes == 4 && Region{p, block, 0}.together(shape);
            })) {
            changed = true;
            continue;
        }
        Group run, exits;
        std::vector<std::pair<ValueId, ValueId>> terms;
        std::vector<Seed> seeds;
        unsigned start = 0;
        for (unsigned i = 0; i <= block.values.size(); ++i) {
            if (i == block.values.size() || barrier(p, p.get(block.values[i]))) {
                if (!seeds.empty()) {
                    Region region{p, block, start};
                    region.writes = writes;
                    changed |= region.choose(seeds);
                }
                start = i + 1;
                run.clear();
                terms.clear();
                exits.clear();
                seeds.clear();
                continue;
            }
            const auto id = block.values[i];
            p.pos[id.value] = i;
            const auto& v = p.get(id);
            if (v.kind == K::RecordFloatPair) {
                for (auto shape : shapes) if (shape.low_pair())
                    seeds.push_back({{id}, shape, K::RecordFloatPair, id});
            }
            if (v.kind == K::Cast && v.cast == CastOperation::Reinterpret) {
                const auto operand = v.operands.front();
                if (p.uses.definition_block(operand) == block.id && p.pos[operand.value] >= start)
                    p.uncast[id.value] = p.uncast[operand.value].value_or(operand);
            }
            // The inputs of consecutive scalar comparisons can already
            // share arithmetic. Leave the comparisons and their users in
            // scalar form and charge every lane extraction.
            if (v.kind == K::Binary && !arithmetic(v.binary) &&
                single(m, p.get(v.operands.front()).type)) {
                const auto operand = v.operands.front();
                const auto source = p.uncast[operand.value].value_or(operand);
                const auto& x = p.get(source);
                if (x.kind != K::Binary || !arithmetic(x.binary) || !single(m, x.type) ||
                    p.uses.definition_block(source) != block.id || p.pos[source.value] < start) exits.clear();
                else {
                    if (!exits.empty() && (x.binary != p.get(exits.back()).binary ||
                        p.pos[source.value] <= p.pos[exits.back().value])) exits.clear();
                    exits.push_back(source);
                    for (auto shape : shapes) if (shape.lanes <= exits.size()) {
                        Group inputs(exits.end() - shape.lanes, exits.end());
                        const auto at = inputs.front();
                        seeds.push_back({std::move(inputs), shape, K::Binary, at, true});
                    }
                }
            }
            if (v.kind == K::Binary && v.binary == BinaryOperation::Add && single(m, v.type)) {
                // Index a straight-line fold by its actual SSA accumulator.
                if (terms.empty() || terms.back().second != v.operands.front()) terms.clear();
                for (auto input : v.operands) {
                    if (!terms.empty() && terms.back().second == input) continue;
                    const auto& term = p.get(input);
                    if (term.kind != K::Binary || term.binary != BinaryOperation::Multiply ||
                        p.uses.definition_block(input) != block.id || p.pos[input.value] < start ||
                        p.uses.uses(input).size() != 1) {
                        terms.clear();
                        continue;
                    }
                    terms.emplace_back(input, id);
                    for (auto shape : shapes) if (terms.size() >= shape.lanes) {
                        Group group;
                        const auto first = terms.size() - shape.lanes;
                        for (auto j = first; j < terms.size(); ++j) group.push_back(terms[j].first);
                        seeds.push_back({std::move(group), shape, K::Binary, terms[first].second});
                    }
                }
            }
            if (!store_lane(f, m, v)) continue;
            const Region region{p, block, start};
            if (!run.empty() && !region.adjacent(run.back(), id, 1)) run.clear();
            run.push_back(id);
            for (auto shape : shapes) {
                if (shape.lanes <= run.size())
                    seeds.push_back({Group(run.end() - shape.lanes, run.end()), shape, K::PointerStore, id});
            }
        }
    }
    if (changed) planner->finish();
    if (!f.slots.empty() && preferred_vector_bits(target, options, true, 32) >= 128)
        changed |= forward_images(f, m, target, options, returns);
    return changed;
}

namespace {

struct SlpTree {
    std::vector<ValueId> lanes;
    bool operation{};
    std::vector<SlpTree> operands;
    std::optional<ValueId> reused;
};

struct SlpCost {
    const UseLists* users{};
    unsigned required_width{};
    bool legal{true};
    unsigned scalar{};
    unsigned vector{};
    unsigned operations{};
    std::unordered_set<std::string> accounted_operations;
    std::unordered_set<std::string> accounted_leaves;
};

std::string slp_lane_key(const std::vector<ValueId>& lanes) {
    std::string result;
    result.reserve(lanes.size() * 8U);
    for (const auto lane : lanes) {
        result += std::to_string(lane.value);
        result.push_back(',');
    }
    return result;
}

bool slp_scalar_type(const hir::Module& hir_module, hir::TypeId type) {
    return floating_type(hir_module, type) &&
           (type_bits(hir_module, type) == 32 ||
            type_bits(hir_module, type) == 64);
}

} // namespace

bool slp_operation(const ManagedValue& value,
                   const hir::Module& hir_module) {
    if (is_effectful_value(value) || !slp_scalar_type(hir_module, value.type)) {
        return false;
    }
    if (value.kind == ValueKind::Unary) {
        return value.operands.size() == 1 &&
               value.unary == UnaryOperation::Negate;
    }
    if (value.kind != ValueKind::Binary || value.operands.size() != 2) {
        return false;
    }
    return value.binary == BinaryOperation::Add ||
           value.binary == BinaryOperation::Subtract ||
           value.binary == BinaryOperation::Multiply ||
           value.binary == BinaryOperation::SignedDivide;
}

bool same_slp_operation(const ManagedValue& left,
                        const ManagedValue& right) {
    if (left.kind != right.kind || left.type != right.type ||
        left.operands.size() != right.operands.size()) {
        return false;
    }
    if (left.kind == ValueKind::Unary) return left.unary == right.unary;
    if (left.kind == ValueKind::Binary) return left.binary == right.binary;
    return false;
}

namespace {

unsigned slp_operation_cost(const ManagedValue& value) {
    if (value.kind == ValueKind::Binary) {
        if (value.binary == BinaryOperation::SignedDivide) return 8U;
        if (value.binary == BinaryOperation::Multiply) return 2U;
    }
    return 1U;
}

bool equivalent_slp_leaf(const ManagedValue& left,
                         const ManagedValue& right) {
    if (left.id == right.id) return true;
    if (left.kind != right.kind || left.type != right.type) return false;
    return (left.kind == ValueKind::ConstantInteger ||
            left.kind == ValueKind::ConstantFloating) &&
           left.integer == right.integer &&
           left.integer_high == right.integer_high;
}

constexpr unsigned slp_search_depth = 32;

// Names the tree of packable operations below a value. Equal trees have
// equal names, a leaf is 0. Shared operands are visited once per depth.
class SlpShapes {
public:
    SlpShapes(const ManagedFunction& function, const hir::Module& module,
              const std::vector<std::optional<BlockId>>& definitions, BlockId block,
              const std::unordered_set<std::uint32_t>& claimed)
        : function_(function), module_(module), definitions_(definitions), block_(block), claimed_(claimed) {}

    unsigned name(ValueId id, unsigned depth = 0) {
        if (depth == slp_search_depth || id.value >= definitions_.size() || definitions_[id.value] != block_ ||
            claimed_.contains(id.value) || !slp_operation(function_.values[id.value], module_)) return 0;
        const std::pair at{id.value, depth};
        if (const auto found = known_.find(at); found != known_.end()) return found->second;
        const auto& value = function_.values[id.value];
        const bool unary = value.kind == ValueKind::Unary;
        std::array<unsigned, 4> shape{
            unary, unary ? static_cast<unsigned>(value.unary) : static_cast<unsigned>(value.binary)};
        for (std::size_t operand = 0; operand < value.operands.size(); ++operand)
            shape[2 + operand] = name(value.operands[operand], depth + 1U);
        const auto next = static_cast<unsigned>(names_.size() + 1U);
        return known_[at] = names_.try_emplace(shape, next).first->second;
    }

    // A packed group claims operations and replaces operands.
    void changed() { known_.clear(); }

private:
    const ManagedFunction& function_;
    const hir::Module& module_;
    const std::vector<std::optional<BlockId>>& definitions_;
    BlockId block_;
    const std::unordered_set<std::uint32_t>& claimed_;
    std::map<std::array<unsigned, 4>, unsigned> names_;
    std::map<std::pair<std::uint32_t, unsigned>, unsigned> known_;
};

// A root can be grouped by its divide when it reaches one distinct
// divide through the arithmetic the SLP tree can pack.
std::optional<ValueId> slp_divide(const ManagedFunction& function, const hir::Module& module,
                                  const std::vector<std::optional<BlockId>>& definitions,
                                  BlockId block, ValueId root,
                                  const std::unordered_set<std::uint32_t>& claimed) {
    std::optional<ValueId> found;
    std::set<std::pair<std::uint32_t, unsigned>> visited;
    const auto search = [&](const auto& self, ValueId id, unsigned depth) -> bool {
        if (depth == slp_search_depth || id.value >= definitions.size() || definitions[id.value] != block ||
            claimed.contains(id.value) || !visited.emplace(id.value, depth).second) return true;
        const auto& value = function.values[id.value];
        if (!slp_operation(value, module)) return true;
        if (value.kind == ValueKind::Binary && value.binary == BinaryOperation::SignedDivide) {
            if (found && *found != id) return false;
            found = id;
            return true;
        }
        return std::ranges::all_of(value.operands, [&](ValueId operand) {
            return self(self, operand, depth + 1U);
        });
    };
    return search(search, root, 0) ? found : std::nullopt;
}

SlpTree build_slp_tree(
    const ManagedFunction& function, const hir::Module& hir_module,
    const std::vector<std::optional<BlockId>>& definitions,
    BlockId block, std::vector<ValueId> lanes,
    const std::unordered_set<std::uint32_t>& claimed,
    SlpCost& cost, const NaturalLoop* loop, const Subtarget& subtarget, unsigned vector_bits,
    std::unordered_set<std::uint32_t>& operation_nodes,
    const std::unordered_map<std::string, ValueId>& divides) {
    SlpTree result;
    result.lanes = std::move(lanes);
    const auto key = slp_lane_key(result.lanes);
    if (const auto found = divides.find(key); found != divides.end() &&
        type_bits(hir_module, function.values[found->second.value].type) == vector_bits) {
        result.reused = found->second;
        return result;
    }
    const auto& first = function.values[result.lanes.front().value];
    const bool all_equivalent = std::all_of(
        result.lanes.begin() + 1, result.lanes.end(),
        [&](ValueId id) {
            return equivalent_slp_leaf(
                first, function.values[id.value]);
        });
    // Lanes may repeat an operation that value numbering shared between
    // them; the packed operation computes it in each of those lanes.
    const bool operations = !all_equivalent &&
        std::all_of(result.lanes.begin(), result.lanes.end(),
                    [&](ValueId id) {
                        return id.value < definitions.size() && !claimed.contains(id.value) &&
                               definitions[id.value] &&
                               *definitions[id.value] == block &&
                               slp_operation(function.values[id.value],
                                             hir_module) &&
                               same_slp_operation(
                                   first, function.values[id.value]);
                    });
    if (!operations) {
        // A leaf of constants is one literal of the packed type.
        const bool constants = std::all_of(
            result.lanes.begin(), result.lanes.end(), [&](ValueId id) {
                const auto kind = function.values[id.value].kind;
                return kind == ValueKind::ConstantInteger ||
                       kind == ValueKind::ConstantFloating;
            });
        if (cost.accounted_leaves.insert(key).second) {
            // LICM builds a vector of invariant leaves in the preheader.
            const bool hoisted = loop && std::all_of(result.lanes.begin(), result.lanes.end(),
                [&](ValueId id) {
                    return id.value < definitions.size() &&
                        (!definitions[id.value] || !loop->blocks.contains(definitions[id.value]->value) ||
                        function.values[id.value].kind == ValueKind::ConstantFloating);
                });
            // Building both lanes of a native pair from a vector's low
            // pair is just a register view. The high scalar extraction
            // also disappears when its only reader belongs to this tree.
            if (vector_bits == 64 && result.lanes.size() == 2 &&
                first.kind == ValueKind::ExtractElement &&
                type_bits(hir_module, function.values[first.operands[0].value].type) <= 128) {
                const auto& high = function.values[result.lanes[1].value];
                const auto index_is = [&](const ManagedValue& extract, unsigned lane) {
                    const auto& index = function.values[extract.operands[1].value];
                    return index.kind == ValueKind::ConstantInteger && index.integer == lane && !index.integer_high;
                };
                if (high.kind == ValueKind::ExtractElement && high.operands[0] == first.operands[0] &&
                    index_is(first, 0) && index_is(high, 1)) {
                    if (cost.users && cost.users->uses(high.id).size() == 1 &&
                        cost.users->definition_block(high.id) == block) ++cost.scalar;
                    return result;
                }
            }
            if (!vector_bits) {
                cost.vector += all_equivalent || constants ? 1U : static_cast<unsigned>(result.lanes.size());
            } else if (!hoisted) {
                ++cost.vector; // The initial splat or literal.
                if (!all_equivalent && !constants) {
                    cost.vector += static_cast<unsigned>(std::count_if(
                        result.lanes.begin() + 1, result.lanes.end(), [&](ValueId id) {
                            return !equivalent_slp_leaf(first, function.values[id.value]);
                        }));
                }
            }
        }
        return result;
    }

    result.operation = true;
    // Each scalar operation is saved once, however many lanes compute it.
    unsigned replaced{};
    for (const auto id : result.lanes) {
        if (operation_nodes.insert(id.value).second) ++replaced;
    }
    // The tree holds these lanes already, and emission finds the packed
    // operation by them. Visiting shared operands again takes time and
    // memory exponential in the depth.
    if (!cost.accounted_operations.insert(key).second) return result;
    const auto weight = slp_operation_cost(first);
    auto scalar_cost = weight;
    auto packed_cost = weight;
    const auto packed_bits = vector_bits ? vector_bits : cost.required_width;
    if (packed_bits && first.kind == ValueKind::Binary) {
        using O = CostedVectorOperation;
        const auto op = first.binary == BinaryOperation::Add ? O::Add :
            first.binary == BinaryOperation::Subtract ? O::Subtract :
            first.binary == BinaryOperation::Multiply ? O::Multiply : O::Divide;
        const auto bits = type_bits(hir_module, first.type);
        const auto scalar = subtarget.vector_operation({op, bits, bits, true});
        const auto packed = subtarget.vector_operation({op, bits, packed_bits, true});
        // SLP runs after fixed-vector legalization. A legal lane width
        // alone does not imply that a packed operation exists.
        if (cost.required_width && (!packed || packed->empty())) {
            cost.legal = false;
            return result;
        }
        if (vector_bits && scalar && !scalar->empty() && packed && !packed->empty()) {
            // Independent lanes overlap, so an instruction costs the
            // slots it issues in. Only a divide holds its unit until
            // it ends: spread its latency over the issue width.
            const auto cost_of = [&](const auto& instructions) {
                unsigned total = 0;
                const auto width = std::max(subtarget.issue_width(), 1U);
                for (const auto insn : instructions) {
                    const auto& entry = subtarget.instruction_cost(insn);
                    total += std::max({1U, entry.issue, op == O::Divide ? (entry.latency + width - 1) / width : 0U});
                }
                return total;
            };
            scalar_cost = cost_of(*scalar);
            packed_cost = cost_of(*packed);
        }
    }
    cost.scalar += scalar_cost * replaced;
    cost.vector += packed_cost;
    ++cost.operations;
    for (std::size_t operand = 0; operand < first.operands.size(); ++operand) {
        std::vector<ValueId> child_lanes;
        child_lanes.reserve(result.lanes.size());
        for (const auto id : result.lanes) {
            child_lanes.push_back(function.values[id.value].operands[operand]);
        }
        result.operands.push_back(build_slp_tree(
            function, hir_module, definitions, block,
            std::move(child_lanes), claimed, cost, loop, subtarget, vector_bits, operation_nodes, divides));
    }
    return result;
}

bool vectorize_slp_group(
    ManagedFunction& function, hir::Module& hir_module,
    BlockId block_id, const SlpTree& tree, unsigned lanes, const std::vector<ValueId>& conversions,
    std::unordered_set<std::uint32_t>& claimed,
    std::unordered_map<std::string, ValueId>* divides) {
    auto& block = function.blocks[block_id.value];
    const auto scalar_type = function.values[tree.lanes.front().value].type;
    const auto compatible = [&](const auto& self, const SlpTree& node) -> bool {
        return std::ranges::all_of(node.lanes, [&](ValueId id) {
            return function.values[id.value].type == scalar_type;
        }) && std::ranges::all_of(node.operands, [&](const SlpTree& child) {
            return self(self, child);
        });
    };
    if (!compatible(compatible, tree)) return false;
    // PHIs take effect on incoming edges. Keep even an independent pack
    // after them so allocation sees each incoming value live across it.
    const auto last_phi = std::find_if(block.values.rbegin(), block.values.rend(), [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::Phi;
    });
    std::size_t insertion = static_cast<std::size_t>(last_phi.base() - block.values.begin());
    const auto after = [&](ValueId id) {
        const auto at = std::ranges::find(block.values, id);
        if (at != block.values.end())
            insertion = std::max(insertion, static_cast<std::size_t>(at - block.values.begin()) + 1U);
    };
    std::function<void(const SlpTree&)> leaves = [&](const SlpTree& node) {
        if (node.reused) {
            after(*node.reused);
            return;
        }
        if (node.operation) {
            for (const auto& operand : node.operands) leaves(operand);
            return;
        }
        for (const auto id : node.lanes) {
            const auto kind = function.values[id.value].kind;
            if (kind == ValueKind::ConstantInteger ||
                kind == ValueKind::ConstantFloating) {
                continue;
            }
            after(id);
        }
    };
    leaves(tree);
    for (std::size_t position = 0; position < insertion; ++position) {
        const auto& user = function.values[block.values[position].value];
        if (std::any_of(user.operands.begin(), user.operands.end(),
                        [&](ValueId operand) {
                            return std::find(tree.lanes.begin(),
                                             tree.lanes.end(), operand) !=
                                   tree.lanes.end();
                        })) {
            return false;
        }
    }

    const auto vector_type = hir_module.vector_of(scalar_type, lanes);
    const auto index_type = *hir_module.builtin(BuiltinType::Uptr);
    std::vector<ValueId> inserted;
    const auto append = [&](ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(function.values.size())};
        const auto id = value.id;
        function.values.push_back(std::move(value));
        inserted.push_back(id);
        return id;
    };

    std::vector<ValueId> indices;
    indices.reserve(lanes);
    for (unsigned lane = 0; lane < lanes; ++lane) {
        ManagedValue index;
        index.location = function.values[tree.lanes.front().value].location;
        index.type = index_type;
        index.kind = ValueKind::ConstantInteger;
        index.integer = lane;
        indices.push_back(append(std::move(index)));
    }

    std::unordered_map<std::string, ValueId> emitted;
    std::vector<std::pair<std::string, ValueId>> divisions;
    std::function<ValueId(const SlpTree&)> emit =
        [&](const SlpTree& node) -> ValueId {
        if (node.reused) return *node.reused;
        const auto key = slp_lane_key(node.lanes);
        if (const auto found = emitted.find(key); found != emitted.end()) {
            return found->second;
        }
        ValueId result;
        // A constant lane is copied into the packed sequence, which may
        // run before the block defines the constant.
        const auto lane_value = [&](ValueId id) {
            const auto& source = function.values[id.value];
            if (source.kind != ValueKind::ConstantInteger &&
                source.kind != ValueKind::ConstantFloating) {
                return id;
            }
            auto copy = source;
            return append(std::move(copy));
        };
        if (!node.operation) {
            ManagedValue splat;
            splat.location =
                function.values[node.lanes.front().value].location;
            splat.type = vector_type;
            splat.kind = ValueKind::Splat;
            splat.operands = {lane_value(node.lanes.front())};
            result = append(std::move(splat));
            const auto first = function.values[node.lanes.front().value];
            // Padding lanes keep the first lane's value.
            for (unsigned lane = 1; lane < node.lanes.size(); ++lane) {
                if (equivalent_slp_leaf(
                        first, function.values[node.lanes[lane].value])) {
                    continue;
                }
                ManagedValue insert;
                insert.location =
                    function.values[node.lanes[lane].value].location;
                insert.type = vector_type;
                insert.kind = ValueKind::InsertElement;
                insert.operands = {result, indices[lane],
                                   lane_value(node.lanes[lane])};
                result = append(std::move(insert));
            }
        } else {
            const auto& source =
                function.values[node.lanes.front().value];
            ManagedValue operation;
            operation.location = source.location;
            operation.inline_site = source.inline_site;
            operation.type = vector_type;
            operation.kind = source.kind;
            operation.unary = source.unary;
            operation.binary = source.binary;
            for (const auto& operand : node.operands) {
                operation.operands.push_back(emit(operand));
            }
            const bool remember = divides && node.lanes.size() == lanes &&
                operation.kind == ValueKind::Binary && operation.binary == BinaryOperation::SignedDivide;
            result = append(std::move(operation));
            if (remember) divisions.emplace_back(key, result);
        }
        emitted.emplace(key, result);
        return result;
    };

    auto packed = emit(tree);
    const auto& results = conversions.empty() ? tree.lanes : conversions;
    const auto result_type = function.values[results.front().value].type;
    if (!conversions.empty()) {
        auto cast = function.values[conversions.front().value];
        cast.type = hir_module.vector_of(result_type, lanes);
        cast.operands = {packed};
        packed = append(std::move(cast));
    }
    const auto used = static_cast<unsigned>(tree.lanes.size());
    std::vector<ValueId> extracts;
    extracts.reserve(used);
    for (unsigned lane = 0; lane < used; ++lane) {
        ManagedValue extract;
        extract.location = function.values[tree.lanes[lane].value].location;
        extract.type = result_type;
        extract.kind = ValueKind::ExtractElement;
        extract.operands = {packed, indices[lane]};
        extracts.push_back(append(std::move(extract)));
    }

    block.values.insert(
        block.values.begin() + static_cast<std::ptrdiff_t>(insertion),
        inserted.begin(), inserted.end());
    for (unsigned lane = 0; lane < used; ++lane) {
        replace_value_uses(function, results[lane], extracts[lane]);
    }
    for (const auto id : tree.lanes) claimed.insert(id.value);
    if (divides) divides->insert(divisions.begin(), divisions.end());
    return true;
}

} // namespace

const VectorWidthEntry* slp_width(const Subtarget& subtarget) {
    // Prefer the smallest native packed width for isolated trees: wider
    // groups increase packing latency and register pressure without the
    // amortization available to a counted loop.
    const VectorWidthEntry* selected = nullptr;
    for (const auto& width : subtarget.vector_widths()) {
        if (!width.supports(subtarget, true, 32)) continue;
        // Prefer a full vector where available, otherwise pack pairs.
        if (!selected || (width.bits >= 128 && (selected->bits < 128 || width.bits < selected->bits)))
            selected = &width;
    }
    return selected;
}

namespace {

struct ConstantStore {
    ValueId store;
    ValueId base;
    UInt128 offset;
    ValueId value;
    hir::TypeId type;
    unsigned bits;
    bool zero;
};

} // namespace

bool vectorize_constant_stores_for_size(ManagedFunction& function, hir::Module& module,
                                        const Subtarget& subtarget, const CompilerOptions& options) {
    const auto& target = subtarget.target();
    const auto saving = target.cost_model.constant_store_pack_saving;
    if (!saving) return false;

    const auto describe = [&](ValueId id) -> std::optional<ConstantStore> {
        const auto& store = function.values[id.value];
        if (store.kind != ValueKind::PointerStore || store.is_volatile_access ||
            store.bit_field_region || store.lane_access) return std::nullopt;
        const auto address = store.operands.front();
        if (module.type(function.values[address.value].type).address_space != 0)
            return std::nullopt;
        const auto stored = store.operands.back();
        const auto& value = function.values[stored.value];
        if (value.kind != ValueKind::ConstantFloating || !slp_scalar_type(module, value.type))
            return std::nullopt;
        const auto bits = type_bits(module, value.type);
        if (storage_size(module, value.type, target) != bits / 8)
            return std::nullopt;
        const auto offset = constant_address_offset(function, module, target, address);
        if (!offset) return std::nullopt;
        return ConstantStore{id, offset->first, offset->second, stored, value.type,
                             bits, value.integer == 0};
    };

    std::unordered_set<std::uint32_t> removed;
    for (auto& block : function.blocks) {
        std::vector<ConstantStore> run;
        std::unordered_map<std::uint32_t, std::vector<ValueId>> insertions;
        const auto pack = [&] {
            for (std::size_t start = 0; start < run.size();) {
                const auto& first = run[start];
                unsigned lanes = 1;
                int best = 0;
                for (const auto& width : subtarget.vector_widths()) {
                    const auto count = width.bits / first.bits;
                    if (count < 2 || count > run.size() - start ||
                        !width.supports(subtarget, true, first.bits))
                        continue;
                    const auto zero = std::ranges::all_of(std::span(run).subspan(start, count),
                                                          &ConstantStore::zero);
                    const auto bytes = saving(subtarget, options, {first.bits, width.bits, zero});
                    if (bytes <= best) continue;
                    lanes = count;
                    best = bytes;
                }
                if (lanes == 1) {
                    ++start;
                    continue;
                }
                const auto last = run[start + lanes - 1].store;
                const auto location = function.values[last.value].location;
                const auto inline_site = function.values[last.value].inline_site;
                const auto address = function.values[first.store.value].operands.front();
                const auto vector_type = module.vector_of(first.type, lanes);
                auto& before = insertions[last.value];
                const auto append = [&](ValueKind kind, hir::TypeId type, std::vector<ValueId> operands,
                                        std::uint64_t integer = 0) {
                    const ValueId id{static_cast<std::uint32_t>(function.values.size())};
                    ManagedValue value;
                    value.id = id;
                    value.kind = kind;
                    value.type = type;
                    value.location = location;
                    value.inline_site = inline_site;
                    value.operands = std::move(operands);
                    value.integer = integer;
                    function.values.push_back(std::move(value));
                    before.push_back(id);
                    return id;
                };
                auto vector = append(ValueKind::Splat, vector_type, {first.value});
                for (unsigned lane = 1; lane < lanes; ++lane) {
                    const auto value = run[start + lane].value;
                    if (equivalent_slp_leaf(function.values[first.value.value], function.values[value.value]))
                        continue;
                    const auto index = append(ValueKind::ConstantInteger, *module.builtin(BuiltinType::Uptr),
                                              {}, lane);
                    vector = append(ValueKind::InsertElement, vector_type, {vector, index, value});
                }
                auto& store = function.values[last.value];
                store.operands = {address, vector};
                store.memory_alignment = function.values[first.store.value].memory_alignment;
                store.type_classes = 0;
                store.access_record.reset();
                store.access_offset.reset();
                for (unsigned lane = 0; lane + 1 < lanes; ++lane)
                    removed.insert(run[start + lane].store.value);
                start += lanes;
            }
        };

        // Only consecutive effects can join a pack, so no intervening
        // operation can observe the individual writes. Place the packed
        // store at the last effect, after all of its inputs are defined.
        for (const auto id : block.values) {
            if (!is_effectful_value(function.values[id.value])) continue;
            const auto store = describe(id);
            if (!run.empty() && (!store || store->type != run.back().type ||
                store->base != run.back().base ||
                store->offset != mask_to(add(run.back().offset, UInt128{run.back().bits / 8}),
                                         module.address_bits))) {
                pack();
                run.clear();
            }
            if (store) run.push_back(*store);
        }
        pack();
        if (insertions.empty()) continue;
        std::vector<ValueId> values;
        for (const auto id : block.values) {
            if (const auto it = insertions.find(id.value); it != insertions.end())
                values.insert(values.end(), it->second.begin(), it->second.end());
            values.push_back(id);
        }
        block.values = std::move(values);
    }
    if (removed.empty()) return false;
    remove_effectful_values(function, removed);
    return true;
}

bool vectorize_slp(ManagedFunction& function, hir::Module& hir_module,
                   const Subtarget& subtarget, const LoopForest& forest,
                   const CompilerOptions& options, bool native,
                   std::optional<BlockId> only) {
    if (options.optimize_for != OptimizationGoal::Speed) return false;
    const auto* width_entry = slp_width(subtarget);
    if (!width_entry) return false;
    const auto vector_bits = width_entry->bits;
    const bool native_pair = std::ranges::any_of(subtarget.vector_widths(),
        [&](const auto& width) {
            return width.bits == 64 && width.supports(subtarget, true, 32);
        });
    const auto extract_pair = native_pair ? subtarget.vector_operation(
        {CostedVectorOperation::ExtractOrdered, 32, 64, true}) : std::nullopt;
    const bool scalar_lane = extract_pair && extract_pair->size() == 1;

    const auto definitions = value_definition_blocks(function);
    std::vector<bool> seen(definitions.size());
    std::vector<ValueId> pending;
    std::unordered_set<std::uint32_t> claimed;
    bool changed = false;
    for (auto& block : function.blocks) {
        if (only && block.id != *only) continue;
        // Check each value once, even when a shared subexpression has
        // exponentially many paths to it. Breadth-first order reaches
        // each operand at its shallowest depth within the search limit.
        const auto depends_on = [&](ValueId root, ValueId dependency) {
            for (const auto id : pending) seen[id.value] = false;
            pending.clear();
            if (root == dependency) return true;
            if (root.value >= definitions.size() || definitions[root.value] != block.id) return false;
            pending.push_back(root);
            seen[root.value] = true;
            std::size_t begin = 0;
            for (unsigned depth = 0; depth < 64 && begin < pending.size(); ++depth) {
                const auto end = pending.size();
                for (; begin < end; ++begin) {
                    for (const auto operand : function.values[pending[begin].value].operands) {
                        if (operand == dependency) return true;
                        if (operand.value >= definitions.size() || seen[operand.value] ||
                            definitions[operand.value] != block.id) continue;
                        seen[operand.value] = true;
                        pending.push_back(operand);
                    }
                }
            }
            return false;
        };
        const auto inner = forest.innermost_loop(block.id);
        const auto* loop = scalar_lane && inner && options.move_loop_invariants &&
                forest.loops()[*inner].preheader ? &forest.loops()[*inner] : nullptr;
        // Keep reusable divides local to their selected block and lane width.
        const bool share_divides = native && scalar_lane && loop && options.machine_combine &&
            options.floating_environment.behavior == floating::ExceptionBehavior::Ignore;
        std::unordered_map<std::string, ValueId> divides;
        const auto original_values = block.values;
        std::optional<UseLists> users;
        SlpShapes shapes(function, hir_module, definitions, block.id, claimed);
        // A partial tree can claim a wider common subtree before its other
        // consumers are visited. In loops with cheap lane extraction, try
        // the groups that fill more than half a register first.
        const auto try_root = [&](auto cursor, bool wide) {
            const auto root = *cursor;
            if (claimed.contains(root.value) ||
                !slp_operation(function.values[root.value], hir_module)) {
                return;
            }
            const auto element_bits =
                type_bits(hir_module, function.values[root.value].type);
            if (element_bits == 0 || !width_entry->supports(subtarget, true, element_bits) ||
                vector_bits % element_bits != 0) {
                return;
            }
            const auto lanes = vector_bits / element_bits;
            if (lanes < 2 || lanes > 8) return;
            const auto shape = shapes.name(root);
            if (!shape) return;

            const auto collect = [&](bool distinct, std::vector<ValueId>& roots) {
                std::vector<ValueId> divisors;
                if (distinct) {
                    const auto divide = slp_divide(function, hir_module, definitions, block.id, root, claimed);
                    if (!divide) return;
                    divisors.push_back(*divide);
                }
                roots.push_back(root);
                unsigned matches = 1;
                for (auto candidate = cursor + 1; candidate != original_values.rend() &&
                     roots.size() < lanes && (!distinct || matches < 2U * lanes); ++candidate) {
                    if (claimed.contains(candidate->value) ||
                        function.values[candidate->value].type != function.values[root.value].type ||
                        shapes.name(*candidate) != shape)
                        continue;
                    const bool dependent = std::ranges::any_of(roots, [&](ValueId prior) {
                        return depends_on(prior, *candidate) || depends_on(*candidate, prior);
                    });
                    if (dependent) continue;
                    ++matches;
                    if (distinct) {
                        const auto divide = slp_divide(function, hir_module, definitions, block.id, *candidate, claimed);
                        if (!divide || std::ranges::find(divisors, *divide) != divisors.end()) continue;
                        divisors.push_back(*divide);
                    }
                    roots.push_back(*candidate);
                }
            };
            std::vector<ValueId> roots;
            collect(false, roots);
            if (share_divides && roots.size() == lanes) {
                std::vector<ValueId> keys;
                bool repeated = false;
                for (const auto member : roots) {
                    const auto key = slp_divide(function, hir_module, definitions, block.id, member, claimed);
                    if (!key) break;
                    repeated |= std::ranges::find(keys, *key) != keys.end();
                    keys.push_back(*key);
                }
                if (keys.size() == lanes && repeated) {
                    std::vector<ValueId> distinct;
                    collect(true, distinct);
                    if (distinct.size() == lanes) roots = std::move(distinct);
                }
            }
            // A partial group fills the remaining lanes with copies of the
            // first lane's operands; its packed operations still replace
            // as many scalar ones as it has roots.
            if (roots.size() < 2 || (wide && roots.size() * 2 <= lanes)) return;
            std::reverse(roots.begin(), roots.end());

            // Price same-width numeric conversions at the end of the
            // tree, including the transfers to scalar integer registers.
            std::vector<ValueId> conversions;
            unsigned width = vector_bits;
            SlpCost cost;
            // The native selector folds the low-pair build. Serializers
            // leave the lane widths of the conversions to their consumer.
            if (native && scalar_lane && loop && options.machine_combine &&
                options.floating_environment.behavior == floating::ExceptionBehavior::Ignore) {
                if (!users) users.emplace(function);
                for (const auto id : roots) {
                    const auto& reads = users->uses(id);
                    if (reads.size() != 1 || reads[0].block != block.id || reads[0].kind != UseKind::Operand) break;
                    const auto& consumer = function.values[reads[0].user->value];
                    if (consumer.kind != ValueKind::Cast || is_effectful_value(consumer) ||
                        (consumer.cast != CastOperation::FloatToSignedInteger &&
                         consumer.cast != CastOperation::FloatToUnsignedInteger) ||
                        type_bits(hir_module, consumer.type) != element_bits ||
                        (!conversions.empty() && (function.values[conversions.front().value].type != consumer.type ||
                                                  function.values[conversions.front().value].cast != consumer.cast)))
                        break;
                    conversions.push_back(consumer.id);
                }
                if (conversions.size() == roots.size()) {
                    const auto bits = static_cast<unsigned>(roots.size()) * element_bits;
                    const auto op = function.values[conversions.front().value].cast == CastOperation::FloatToSignedInteger
                        ? CostedVectorOperation::FloatToSignedInteger : CostedVectorOperation::FloatToUnsignedInteger;
                    const auto packed = subtarget.vector_operation({op, element_bits, bits, true});
                    const auto scalar = subtarget.vector_operation({op, element_bits, element_bits, true});
                    if (packed && !packed->empty() && scalar && !scalar->empty()) {
                        width = bits;
                        cost.users = &*users;
                        cost.scalar = static_cast<unsigned>(roots.size() * scalar->size());
                        // Lane zero too moves into the integer bank.
                        cost.vector = static_cast<unsigned>(packed->size()) + 1U;
                    } else conversions.clear();
                } else conversions.clear();
            }
            std::unordered_set<std::uint32_t> nodes;
            if (subtarget.target().legalize_vector_arithmetic) cost.required_width = width;
            const auto tree = build_slp_tree(
                function, hir_module, definitions, block.id,
                roots, claimed, cost, loop, subtarget, scalar_lane ? width : 0U, nodes, divides);
            // Scalar users read each root from the packed result.
            cost.vector += static_cast<unsigned>(roots.size()) - (scalar_lane ? 1U : 0U);
            if (!cost.legal || !tree.operation || cost.operations < 2 ||
                cost.scalar <= cost.vector + 1U ||
                (scalar_lane && std::any_of(nodes.begin(), nodes.end(), [&](auto id) {
                    return traps_where_speculated(function.values[id], function, hir_module,
                                                  options.floating_environment);
                }))) {
                return;
            }
            if (!vectorize_slp_group(function, hir_module, block.id, tree,
                                     width / element_bits, conversions, claimed,
                                     share_divides ? &divides : nullptr)) {
                return;
            }
            claimed.insert(nodes.begin(), nodes.end());
            shapes.changed();
            users.reset();
            changed = true;
        };
        if (loop) {
            for (auto cursor = original_values.rbegin(); cursor != original_values.rend(); ++cursor)
                try_root(cursor, true);
        }
        for (auto cursor = original_values.rbegin(); cursor != original_values.rend(); ++cursor)
            try_root(cursor, false);
    }
    return changed;
}

} // namespace cross::mir
