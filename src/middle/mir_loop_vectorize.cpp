// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_vectorize.hpp"

#include "middle/mir_loop_builder.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <tuple>
#include <unordered_set>

namespace cross::mir {

LoopInstructionBudget loop_instruction_budget(const Subtarget& subtarget,
                                              const CompilerOptions& options) {
    const auto& costs = subtarget.target().cost_model;
    const auto bytes = std::max(1U, costs.inline_instruction_bytes);
    unsigned budget = 64;
    unsigned fetch = std::max(1U, subtarget.issue_width());
    for (const auto& cache : subtarget.caches()) {
        if (cache.level != 1 || cache.kind == CacheKind::Data || !cache.line) continue;
        // Bound additional hot code by cache lines and L1 capacity.
        const auto lines = options.expensive_optimizations ? 8U : 4U;
        budget = static_cast<unsigned>(std::min<std::uint64_t>(std::uint64_t{lines} * cache.line,
                                                                cache.size / (512U / lines)) / bytes);
        fetch = std::max(fetch, cache.line / bytes);
        break;
    }
    return {budget, fetch};
}

namespace {

using detail::incoming_from;
using detail::integer_bits;
using detail::LoopBuilder;
using K = ValueKind;
using B = BinaryOperation;
using C = CastOperation;
using O = CostedVectorOperation;

struct Stream {
    ValueId access, base;
    unsigned alignment;
};

enum class RecipeKind { Uniform, Read, View, Binary };
struct Recipe {
    RecipeKind kind;
    ValueId source;
    O operation{};
    bool immediate{};
};

std::uint64_t mask(unsigned bits) {
    return UINT64_MAX >> (64 - bits);
}

// Indices and recipe edges name the original SSA values. No MIR (including
// vector types) is allocated until a complete, priced plan wins.
struct Map {
    const ManagedFunction& f;
    const hir::Module& m;
    const Subtarget& target;
    const CompilerOptions& options;
    const CanonicalLoop& loop;
    const UseLists& uses;

    BlockId body{}, latch{};
    ValueId index{}, initial{}, bound{}, store{}, result{};
    B test{};
    unsigned bits{}, index_bits{};
    std::optional<std::uint64_t> trips{};
    std::uint64_t upper{UINT64_MAX};
    std::vector<Stream> streams{}; // Output first, then inputs in execution order.
    std::vector<unsigned> checks{};
    std::vector<Recipe> recipes{};
    std::unordered_set<std::uint32_t> seen{};

    const ManagedValue& get(ValueId id) const { return f.values[id.value]; }
    bool inside(ValueId id) const {
        const auto block = uses.definition_block(id);
        return block && loop.blocks.contains(block->value);
    }
    bool constant(ValueId id) const {
        return get(id).kind == K::ConstantInteger && !get(id).integer_high;
    }
    bool invariant(ValueId id) const {
        return !inside(id) || constant(id) || get(id).kind == K::GlobalAddress ||
               get(id).kind == K::SlotAddress;
    }

    bool shape() {
        const auto& h = f.blocks[loop.header.value];
        if (f.blocks[loop.preheader.value].terminator.kind != TerminatorKind::Branch) return false;
        if (h.copies_priced || loop.blocks.size() < 2 || loop.blocks.size() > 3 ||
            h.terminator.kind != TerminatorKind::ConditionalBranch || !h.terminator.value ||
            loop.blocks.contains(h.terminator.successors[1].value)) return false;
        body = h.terminator.successors[0];
        if (body == loop.header || !loop.blocks.contains(body.value)) return false;
        const auto& block = f.blocks[body.value];
        if (block.terminator.kind != TerminatorKind::Branch ||
            block.predecessors != std::vector{loop.header}) return false;
        latch = block.terminator.successors.front();
        if (latch == loop.header) {
            if (loop.blocks.size() != 2) return false;
            latch = body;
        } else {
            const auto& end = f.blocks[latch.value];
            if (loop.blocks.size() != 3 || !loop.blocks.contains(latch.value) ||
                end.predecessors != std::vector{body} ||
                end.terminator.kind != TerminatorKind::Branch ||
                end.terminator.successors != std::vector{loop.header}) return false;
        }
        for (const auto& label : f.labels)
            if (loop.blocks.contains(label.block.value)) return false;
        const auto& cond = get(*h.terminator.value);
        if (cond.kind != K::Binary || cond.operands.size() != 2) return false;
        index = cond.operands[0];
        bound = cond.operands[1];
        test = cond.binary;
        if ((test != B::SignedLess && test != B::UnsignedLess && test != B::NotEqual) ||
            !invariant(bound)) return false;
        const auto& phi = get(index);
        index_bits = integer_bits(m, phi.type);
        if (!index_bits || index_bits > m.address_bits || phi.kind != K::Phi ||
            integer_bits(m, get(bound).type) != index_bits) return false;
        const auto start = incoming_from(phi, loop.preheader);
        const auto next = incoming_from(phi, latch);
        if (!start || !next || phi.incoming.size() != 2 || !constant(*start)) return false;
        initial = *start;
        const auto first = get(initial).integer;
        const auto maximum = mask(index_bits - (test == B::SignedLess));
        if (first > maximum) return false;
        const auto& update = get(*next);
        if (update.kind != K::Binary || update.binary != B::Add) return false;
        const auto step = update.operands[0] == index ? update.operands[1] : update.operands[0];
        if ((update.operands[0] != index && update.operands[1] != index) ||
            !constant(step) || get(step).integer != 1) return false;
        const auto zeros = known_leading_zeros(f, m, bound);
        if (zeros >= index_bits) return false;
        const auto end = std::min(maximum, mask(index_bits - zeros));
        if (end <= first) return false;
        upper = end - first;
        if (constant(bound)) {
            const auto limit = get(bound).integer;
            if (limit > maximum || limit <= first) return false;
            trips = limit - first;
        }

        std::optional<ValueId> write;
        for (const auto id : block.values) {
            if (get(id).kind != K::PointerStore) continue;
            if (write) return false;
            write = id;
        }
        if (!write) return false;
        store = *write;
        result = get(store).operands[1];
        bits = integer_bits(m, get(result).type);
        return bits && stream(store);
    }

    bool stream(ValueId id) {
        const auto& v = get(id);
        if (v.is_volatile_access || v.partial_update_read || v.bit_field_region ||
            v.lane_access || v.patch_sink || v.access_offset.value_or(0)) return false;
        const auto& address = v.kind == K::IndexedLoad ? v : get(v.operands[0]);
        if ((v.kind != K::IndexedLoad && address.kind != K::IndexedAddress) ||
            address.operands.size() != 2) return false;
        const auto base = address.operands[0];
        const auto& ptr = m.type(get(base).type);
        if (!invariant(base) || ptr.kind != hir::Type::Kind::Pointer ||
            ptr.address_space || !ptr.pointee || integer_bits(m, *ptr.pointee) != bits ||
            hir::layout_size(m, *ptr.pointee, target.target()) != bits / 8) return false;
        auto sub = address.operands[1];
        const auto& ext = get(sub);
        if (ext.kind == K::Cast && (ext.cast == C::ZeroExtend ||
            (ext.cast == C::SignExtend && test == B::SignedLess))) sub = ext.operands[0];
        if (sub != index) return false;
        streams.push_back({id, base, v.memory_alignment ? v.memory_alignment : bits / 8});
        return true;
    }

    // Only the stored low bits are demanded. Extension, truncation and
    // modular arithmetic preserve those bits. A right shift, a comparison
    // or an address would observe the discarded high bits.
    bool value(ValueId id) {
        if (!seen.insert(id.value).second) return true;
        const auto& v = get(id);
        const auto width = integer_bits(m, v.type);
        if (width < bits) return false;
        if (invariant(id)) {
            recipes.push_back({RecipeKind::Uniform, id});
            return true;
        }
        if (v.kind == K::PointerLoad || v.kind == K::IndexedLoad) {
            if (width != bits) return false;
            recipes.push_back({RecipeKind::Read, id});
            return true;
        }
        if (v.kind == K::Cast && (v.cast == C::Truncate || v.cast == C::Reinterpret ||
                                   v.cast == C::ZeroExtend || v.cast == C::SignExtend)) {
            if (!value(v.operands[0])) return false;
            recipes.push_back({RecipeKind::View, id});
            return true;
        }
        if (v.kind != K::Binary) return false;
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
        default: return false;
        }
        const auto rhs = v.operands[1];
        const bool shift = v.binary >= B::ShiftLeft && v.binary <= B::ShiftRightLogical;
        if (shift && (width != bits || integer_bits(m, get(rhs).type) != bits ||
                      (constant(rhs) && get(rhs).integer >= bits))) return false;
        if (!value(v.operands[0]) || !value(rhs)) return false;
        recipes.push_back({RecipeKind::Binary, id, op, shift && constant(rhs)});
        return true;
    }

    bool analyze() {
        if (!shape() || !value(result) ||
            std::ranges::none_of(recipes, [](auto r) { return r.kind == RecipeKind::Binary; }))
            return false;
        bool written = false;
        for (const auto block : {loop.header, body, latch}) {
            for (const auto id : f.blocks[block.value].values) {
                const auto& v = get(id);
                if (v.patch_sink || v.is_volatile_access ||
                    traps_where_speculated(v, f, m, options.floating_environment)) return false;
                if (v.kind == K::Phi) {
                    if (id != index) return false;
                    continue;
                }
                if (id == store) {
                    written = true;
                } else if (v.kind == K::PointerLoad || v.kind == K::IndexedLoad) {
                    if (block != body || written || !seen.contains(id.value) || !stream(id))
                        return false;
                } else if (v.effect_input || v.effect_output ||
                           !(invariant(id) || v.kind == K::Binary || v.kind == K::Cast ||
                             v.kind == K::IndexedAddress)) return false;
                if (std::ranges::any_of(uses.uses(id), [&](const ValueUse& use) {
                        return !loop.blocks.contains(use.block.value);
                    })) return false;
            }
            if (block == latch) break;
        }

        // Only flow dependences can be reversed by issuing all reads
        // before the store. Forget loop-varying offsets before asking
        // about storage identity or effective types.
        const AccessAnalysis access(f, m, target.target());
        const auto memory = [&](Stream s) {
            auto a = access.access(get(s.access)).value_or(MemoryAccess{});
            a.address = access.decompose(s.base);
            a.address.offset = 0;
            a.address.index.reset();
            a.address.scale = 0;
            a.size = bits / 8;
            a.record_offset.reset();
            if (!options.strict_aliasing) {
                a.type_classes = 0;
                a.sharing = nullptr;
            }
            return a;
        };
        const auto dst = memory(streams.front());
        for (unsigned i = 1; i < streams.size(); ++i) {
            const auto base = streams[i].base;
            if (std::any_of(streams.begin(), streams.begin() + i,
                            [&](auto s) { return s.base == base; })) continue;
            if (may_read_written(dst, memory(streams[i]))) checks.push_back(i);
        }
        return checks.size() <= resolved_unsigned(options, "f.vector-max-alias-checks");
    }
};

// Until profiles provide an entry count, average short and full vectors
// over a symmetric range with this mean, common to every candidate.
constexpr unsigned expected_trips = 64;
// Weight a failed set of disambiguation checks once in eight entries.
constexpr unsigned success = 7, trials = 8;

struct Shape {
    unsigned vf{}, ic{}, setup{}, work{}, size{};
    unsigned step() const { return vf * ic; }
};

struct Plan {
    Shape main, cleanup;
    unsigned minimum, growth;
    double saving;
};

struct Prices {
    const Map& map;
    const Subtarget& target{map.target};
    const CompilerOptions& options{map.options};
    unsigned arithmetic{}, uniforms{};
    const LoopInstructionBudget budget{loop_instruction_budget(target, options)};
    unsigned registers{}, growth{};
    bool exact{};
    std::optional<Plan> best{};

    unsigned memory(unsigned bytes, unsigned count, bool vector) const {
        unsigned sum = 0;
        for (auto s : map.streams) {
            if (vector && s.alignment < bytes && resolved_bool(options, "m.strict-align")) return 0;
            const auto cost = target.memory_access_instructions(
                options, {bytes, s.alignment, s.access == map.store, vector, false, count});
            if (!cost) return 0;
            sum += cost;
        }
        return sum;
    }

    std::optional<Shape> price(unsigned width, unsigned ic) const {
        const auto mem = memory(width / 8, ic, true);
        if (!mem || uniforms + ic * (map.streams.size() - 1) + 1 > registers) return {};
        // Index update, comparison and branch. Address modes that need
        // explicit additions can instead advance one pointer per stream.
        unsigned control = 3;
        const auto indexed = target.target().cost_model.indexed_address;
        if (indexed && (ic > 1 || indexed(target, map.bits / 8, width / 8)))
            control += static_cast<unsigned>(map.streams.size());
        Shape s{width / map.bits, ic, uniforms * 2, mem + control, mem + control};
        for (auto r : map.recipes) {
            if (r.kind != RecipeKind::Binary) continue;
            const auto code = target.vector_operation({r.operation, map.bits, width, false, r.immediate});
            if (!code || code->empty()) return {};
            for (auto id : *code) {
                s.work += ic * std::max(1U, target.instruction_cost(id).issue);
                s.size += ic;
            }
        }
        return s;
    }

    void consider(Shape main, Shape cleanup, double scalar) {
        const auto step = main.step();
        if (exact && (!map.trips || *map.trips % step || !map.checks.empty())) return;
        const auto guards = static_cast<unsigned>(map.checks.size());
        const auto checks = guards * 4 + (guards != 0);
        const auto fixed = map.trips ? 0U : 4U; // Entry, rounding and resume.
        const auto setup = main.setup + (cleanup.vf ? 3 + cleanup.setup : 0);
        const auto added = checks + fixed + setup + main.size + cleanup.size;
        if (added > growth || main.size > budget.growth) return;
        const auto p = guards ? double(success) / trials : 1.0;
        const auto net = step * scalar - main.work;
        if (net <= 0) return;
        // Charge even a zero-length cleanup. Each cleanup iteration must
        // independently improve on its scalar residue.
        if (cleanup.vf && cleanup.work >= cleanup.vf * scalar) return;
        const auto entry = checks + fixed + double(added) / budget.fetch;
        const auto payback = [&](Shape shape) {
            const auto profit = shape.step() * scalar - shape.work;
            const auto groups = 1 + static_cast<unsigned>((entry / p + setup) / profit);
            return groups * shape.step();
        };
        // A short entry can skip the main loop and use just the cleanup.
        // Once a main group fits it must also pay back all fixed costs.
        auto minimum = payback(main);
        if (cleanup.vf && minimum == step) minimum = std::min(minimum, payback(cleanup));
        if (step > map.upper || minimum > map.upper) return;
        const auto saving = [&](std::uint64_t n) -> double {
            if (n < minimum) return -1;
            const auto tail = static_cast<unsigned>(n % step);
            const auto extra = cleanup.vf ? (tail / cleanup.vf) * (cleanup.vf * scalar - cleanup.work) : 0;
            return p * (static_cast<double>(n / step) * net + extra - setup) - entry;
        };
        double gain = 0;
        if (map.trips) {
            if (*map.trips < step) return;
            gain = saving(*map.trips);
        } else {
            const auto limit = std::min<std::uint64_t>(map.upper, 2 * expected_trips - 1);
            for (unsigned n = 1; n <= limit; ++n) gain += saving(n);
        }
        if (gain <= 0) return;
        if (!best || gain > best->saving || (gain == best->saving &&
            std::tie(added, main.ic, main.vf) < std::tie(best->growth, best->main.ic, best->main.vf)))
            best = Plan{main, cleanup, minimum, added, gain};
    }

    std::optional<Plan> choose() {
        const auto limit = preferred_vector_bits(target, options, false, map.bits);
        if (!limit) return {};
        growth = static_cast<unsigned>(resolved_unsigned(options, "f.vector-loop-growth"));
        if (!growth) return {};
        exact = resolved_text(options, "f.vect-cost-model") == "very-cheap";
        for (auto r : map.recipes) {
            arithmetic += r.kind == RecipeKind::Binary;
            uniforms += r.kind == RecipeKind::Uniform;
        }
        const auto copies = options.unroll_loops ? std::max(1U, options.unroll_factor) : 1U;
        const auto scalar_mem = memory(map.bits / 8, copies, false);
        if (!scalar_mem) return {};
        const auto scalar = arithmetic + (scalar_mem + 3.0) / copies;
        std::vector<Shape> shapes;
        for (const auto& w : target.target().native_vector_widths) {
            if (w.bits > limit || w.lane_bits < map.bits || w.bits < map.bits * 2 ||
                (!w.integer_feature.empty() && !target.has_feature(w.integer_feature))) continue;
            registers = packed_output_registers(map.f, map.m, target, options, w.bits);
            for (unsigned ic = 1; ic <= options.vector_interleave; ic *= 2)
                if (const auto s = price(w.bits, ic)) shapes.push_back(*s);
        }
        for (auto s : shapes) {
            consider(s, {}, scalar);
            for (auto c : shapes) {
                if (c.ic != 1 || c.vf >= s.step() ||
                    (c.vf != s.vf && c.vf * 2 != s.vf)) continue;
                consider(s, c, scalar);
            }
        }
        return best;
    }
};

struct Emit {
    ManagedFunction& f;
    hir::Module& m;
    const Map& map;
    const Plan& plan;
    const BlockId pre{map.loop.preheader};
    const BlockId header{map.loop.header};
    LoopBuilder b{f, m, f.blocks[header.value].location};
    const hir::TypeId word{*m.builtin(BuiltinType::Uptr)};
    const hir::TypeId truth{*m.builtin(BuiltinType::Bool)};
    const hir::TypeId lane{m.unqualified(map.get(map.result).type)};
    std::unordered_map<std::uint32_t, ValueId> hoisted{};
    std::vector<ValueId> bases{};
    BlockId entry{pre};
    ValueId trips{}, consumed{};

    ValueId invariant(ValueId id) {
        if (!map.inside(id)) return id;
        if (auto it = hoisted.find(id.value); it != hoisted.end()) return it->second;
        auto v = map.get(id);
        const auto copy = b.append(pre, std::move(v));
        hoisted.emplace(id.value, copy);
        return copy;
    }

    ValueId convert(BlockId at, ValueId id, hir::TypeId type) {
        const auto old = map.get(id).type;
        if (old == type) return id;
        const auto from = integer_bits(m, old), to = integer_bits(m, type);
        return b.cast(at, type, from == to ? C::Reinterpret :
                       from > to ? C::Truncate : C::ZeroExtend, id);
    }

    ValueId indexed(BlockId at, ValueId pointer, ValueId offset) {
        ManagedValue addr;
        addr.type = map.get(pointer).type;
        addr.kind = K::IndexedAddress;
        addr.operands = {pointer, offset};
        return b.append(at, std::move(addr));
    }

    // Preserve the initial PHI values along every failed-check edge.
    void require(ValueId condition) {
        const auto passed = b.block();
        const auto effect = entry == pre ? f.blocks[entry.value].terminator.effect
                                         : f.blocks[entry.value].effect;
        b.branch(entry, {passed, header}, effect, condition);
        f.values[map.index.value].incoming.push_back({entry, map.initial});
        entry = passed;
    }

    void guard() {
        if (!map.trips) {
            const auto limit = invariant(map.bound);
            trips = convert(pre, limit, word);
            const auto first = map.get(map.initial).integer;
            if (first) {
                const auto start = b.constant(pre, word, first);
                trips = b.binary(pre, word, B::Subtract, trips, start);
            }
            // An unsigned threshold in the original domain rejects an
            // unreachable != end. Signed comparisons also reject negatives.
            const auto threshold = b.constant(pre, map.get(limit).type, first + plan.minimum);
            const auto op = map.test == B::SignedLess ? B::SignedGreaterEqual : B::UnsignedGreaterEqual;
            require(b.binary(pre, truth, op, limit, threshold));
        }
        for (auto stream : map.streams) {
            auto base = invariant(stream.base);
            if (map.get(map.initial).integer)
                base = indexed(entry, base, convert(pre, map.initial, word));
            bases.push_back(base);
        }
        if (map.checks.empty()) return;
        // Equal strides, all reads before writes. Within one scheduled
        // group the only hazardous byte distances dst-src are [1, span).
        // Test the complement modulo address width, including exact in-place.
        const auto dst = b.cast(entry, word, C::Reinterpret, bases[0]);
        const auto one = b.constant(entry, word, 1);
        const auto span = b.constant(entry, word, plan.main.step() * (map.bits / 8) - 1);
        std::optional<ValueId> safe;
        for (auto i : map.checks) {
            const auto src = b.cast(entry, word, C::Reinterpret, bases[i]);
            const auto delta = b.binary(entry, word, B::Subtract, dst, src);
            const auto offset = b.binary(entry, word, B::Subtract, delta, one);
            const auto ok = b.binary(entry, truth, B::UnsignedGreaterEqual, offset, span);
            safe = safe ? b.binary(entry, truth, B::BitAnd, *safe, ok) : ok;
        }
        require(*safe);
    }

    void stage(Shape s, bool optional) {
        const auto packed = m.vector_of(lane, s.vf);
        const auto ptr = m.pointer_to(packed);
        const auto body = b.block();
        const auto done = b.block();
        const auto step = b.constant(pre, word, s.step());
        const auto rounding = ~(std::uint64_t{s.step()} - 1);
        ValueId end;
        if (map.trips) {
            end = b.constant(pre, word, *map.trips & rounding);
        } else {
            const auto limit = b.constant(pre, word, rounding);
            end = b.binary(pre, word, B::BitAnd, trips, limit);
        }
        const auto before = entry == pre ? f.blocks[pre.value].terminator.effect
                                         : f.blocks[entry.value].effect;
        if (optional) {
            const auto more = b.binary(entry, truth, B::UnsignedLess, consumed, end);
            b.branch(entry, {body, done}, before, more);
        } else {
            b.branch(entry, {body}, before);
        }
        const auto pos = b.phi(body, word, {{entry, consumed}, {body, {}}});
        auto effect = f.blocks[body.value].effect;
        std::vector<std::unordered_map<std::uint32_t, ValueId>> groups(s.ic);
        // When a scaled index costs an extra instruction, advance the
        // pointers instead. Keep adjacent accesses on the same base so
        // the target can form pairs with writeback.
        const auto indexed_cost = map.target.target().cost_model.indexed_address;
        const bool advance = indexed_cost && (s.ic > 1 ||
            indexed_cost(map.target, map.bits / 8, s.vf * map.bits / 8));
        std::vector<ValueId> pointers;
        for (auto base : bases) {
            if (advance) {
                if (optional) base = indexed(entry, base, consumed);
                const auto start = b.cast(entry, ptr, C::Reinterpret, base);
                pointers.push_back(b.phi(body, ptr, {{entry, start}, {body, {}}}));
            } else {
                const auto start = indexed(body, base, pos);
                pointers.push_back(b.cast(body, ptr, C::Reinterpret, start));
            }
        }
        const auto address = [&](unsigned stream, unsigned group) {
            if (!group) return pointers[stream];
            const auto delta = b.constant(body, word, group);
            return indexed(body, pointers[stream], delta);
        };
        for (auto r : map.recipes) {
            if (r.kind != RecipeKind::Uniform) continue;
            const auto scalar = convert(entry, invariant(r.source), lane);
            ManagedValue v;
            v.kind = K::Splat;
            v.type = packed;
            v.operands = {scalar};
            const auto broadcast = b.append(entry, std::move(v));
            for (auto& group : groups) group.emplace(r.source.value, broadcast);
        }
        for (unsigned j = 1; j < map.streams.size(); ++j) {
            const auto stream = map.streams[j];
            for (unsigned i = 0; i < s.ic; ++i) {
                ManagedValue v;
                v.kind = K::PointerLoad;
                v.type = packed;
                v.location = map.get(stream.access).location;
                v.memory_alignment = stream.alignment;
                v.operands = {address(j, i)};
                const auto read = b.operation(body, std::move(v), effect);
                groups[i].emplace(stream.access.value, read);
            }
        }
        for (unsigned i = 0; i < s.ic; ++i) {
            auto& values = groups[i];
            for (auto r : map.recipes) {
                if (r.kind == RecipeKind::Uniform || r.kind == RecipeKind::Read) continue;
                const auto& source = map.get(r.source);
                auto x = values.at(source.operands[0].value);
                if (r.kind == RecipeKind::Binary) {
                    const auto y = values.at(source.operands[1].value);
                    x = b.binary(body, packed, source.binary, x, y);
                }
                values.emplace(r.source.value, x);
            }
            ManagedValue v;
            v.kind = K::PointerStore;
            v.type = map.get(map.store).type;
            v.location = map.get(map.store).location;
            v.memory_alignment = map.streams[0].alignment;
            v.operands = {address(0, i), values.at(map.result.value)};
            b.operation(body, std::move(v), effect);
        }
        if (advance) {
            const auto units = b.constant(pre, word, s.ic);
            for (auto pointer : pointers) {
                const auto inc = indexed(body, pointer, units);
                f.values[pointer.value].incoming.back().value = inc;
            }
        }
        const auto next = b.binary(body, word, B::Add, pos, step);
        f.values[pos.value].incoming.back().value = next;
        const auto again = b.binary(body, truth, B::UnsignedLess, next, end);
        b.branch(body, {body, done}, effect, again);
        f.blocks[body.value].copies_priced = true;
        kill_packed_debug_bindings(f, map.loop, body);
        consumed = end;
        entry = done;
    }

    void run() {
        auto& old = f.blocks[header.value];
        std::erase(old.predecessors, pre);
        std::erase_if(f.effects[old.effect.value].incoming,
                      [&](auto e) { return e.predecessor == pre; });
        old.copies_priced = true;
        std::erase_if(f.values[map.index.value].incoming,
                      [&](auto e) { return e.predecessor == pre; });
        guard();
        consumed = b.constant(pre, word, 0);
        stage(plan.main, !map.trips && plan.minimum < plan.main.step());
        if (plan.cleanup.vf) stage(plan.cleanup, true);
        auto next = consumed;
        if (map.get(map.initial).integer)
            next = b.binary(entry, word, B::Add, next, convert(pre, map.initial, word));
        next = convert(entry, next, map.get(map.index).type);
        f.values[map.index.value].incoming.push_back({entry, next});
        b.branch(entry, {header}, f.blocks[entry.value].effect);
    }
};

} // namespace

bool vectorize_loop_maps(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                         const CompilerOptions& options, std::span<const CanonicalLoop> loops,
                         const UseLists& uses) {
    if (loops.empty() || m.function(f.source).temperature == hir::FunctionTemperature::Cold)
        return false;
    for (const auto& loop : loops) {
        Map map{f, m, target, options, loop, uses};
        if (!map.analyze()) continue;
        const auto plan = Prices{map}.choose();
        if (!plan) continue;
        Emit{f, m, map, *plan}.run();
        return true;
    }
    return false;
}

} // namespace cross::mir
