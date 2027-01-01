// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_vectorize.hpp"

#include "middle/mir_lane_width.hpp"
#include "middle/mir_loop_shuffle.hpp"
#include "middle/mir_profile.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <memory>
#include <tuple>
#include <unordered_set>

namespace cross::mir {

std::optional<SignTest> floating_sign_test(const ManagedFunction& f, const ManagedValue& condition, bool fast) {
    using B = BinaryOperation;
    if (condition.kind != ValueKind::Binary) return {};
    const auto op = condition.binary;
    const bool reverse = op == B::SignedLessEqual || op == B::SignedGreater;
    if (!reverse && op != B::SignedGreaterEqual && op != B::SignedLess) return {};
    const bool invert = op == B::SignedLess || op == B::SignedGreater;
    const auto left = condition.operands[reverse ? 1 : 0];
    const auto right = condition.operands[reverse ? 0 : 1];
    const auto& rhs = f.values[right.value];
    const bool zero = rhs.kind == ValueKind::ConstantFloating && !rhs.integer;
    // Complementing a strict comparison changes its NaN case. A
    // difference may flush or be unordered even on equal infinities.
    if (!fast && (invert || !zero)) return {};
    return SignTest{left, zero ? std::nullopt : std::optional{right}, invert};
}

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
using LaneOp = IntrinsicOperation;

// The part of a subscript that stays the same in the loop: values from
// outside it, added or subtracted, and a constant. A sum in a narrower
// type also holds the start of the induction and is extended as a whole.
struct Offset {
    std::vector<std::pair<ValueId, bool>> terms;
    hir::TypeId type;
    std::uint64_t constant{};
    std::optional<C> extension{};
    friend bool operator==(const Offset&, const Offset&) = default;
};

struct Stream {
    ValueId access, base;
    unsigned alignment;
    std::uint64_t first;
    unsigned bytes;
    std::optional<ValueId> conversion;
    std::optional<Offset> offset{};
    std::vector<std::optional<ValueId>> fields{};
    bool reverse{};
    std::optional<ValueId> subscript{};
    unsigned prior_writes{};

    unsigned stride() const { return fields.empty() ? 1U : static_cast<unsigned>(fields.size()); }
    unsigned step() const { return bytes * stride(); }
};

struct Induction {
    ValueId phi, start;
    bool pointer;
    std::optional<ValueId> stride{};
};

struct Progression {
    ValueId source, start;
    std::optional<ValueId> stride;
    bool scaled;
};

struct Fold {
    ValueId phi, seed, term;
    B operation;
    std::optional<ValueId> condition{};
    bool invert{};
    bool ordered{}, term_first{};
    std::optional<hir::TypeId> domain{};
    bool mask_term{};

    bool zero_identity() const {
        return operation == B::Add || operation == B::BitOr || operation == B::BitXor;
    }
};

struct Pair {
    O operation;
    ValueId left;
    std::optional<ValueId> right;
};

enum class RecipeKind { Pair, Uniform, Induction, Read, Resize, Convert, Quotient, Bits, Mask, View, Unary, Binary, Compare, IndexTest, Logic, Flag, Select, SignSelect, Previous };
struct Recipe {
    RecipeKind kind;
    ValueId source;
    O operation{};
    bool immediate{};
    B predicate{};
    std::optional<Pair> pair{};
    // Resize reads its input at 'from' bits, including a wider load
    // when the load and its low bits have the same scalar definition.
    ValueId input{};
    unsigned from{}, shift{};
    LaneOp lane_op{};
    std::uint64_t multiplier{};
    unsigned width{}; // Zero denotes the output lane width.
};

std::uint64_t mask(unsigned bits) {
    return bits ? UINT64_MAX >> (64 - bits) : 0;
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
    ValueId index{}, initial{}, bound{}, result{};
    std::optional<ValueId> store{}, store_condition{};
    std::optional<BlockId> store_arm{};
    std::vector<ValueId> writes{};
    struct Test {
        BlockId block;
        ValueId predicate;
        bool stop_on_true;
    };
    std::vector<Test> exits{};
    std::optional<BlockId> update_arm{};
    bool sentinel{};
    bool ordered_only{};
    bool deferred_read{};
    // Inputs for which only the first read in a group is known valid.
    std::vector<unsigned> guarded{};
    unsigned protection() const { return options.minimum_protection_unit; }
    std::optional<BlockId> returns_index{};
    std::uint64_t extent{UINT64_MAX};
    unsigned mask_bits(unsigned width) const {
        return target.target().cost_model.packed_mask_bits(target, width);
    }
    bool replay() const { return store || !folds.empty(); }
    bool search() const { return !exits.empty(); }
    bool records{}, short_record{};
    struct Flat {
        unsigned active;
        ValueId result;
        std::optional<ValueId> fill{};
        std::vector<Recipe> point{};
    };
    std::optional<Flat> flat{};
    unsigned reserved_tail() const { return short_record ? 1U : 0U; }
    LaneMask fill_mask(unsigned lanes) const {
        LaneMask indices{};
        for (unsigned i = 0; i < lanes; ++i)
            indices[i] = static_cast<std::uint8_t>(i % streams[0].stride() < flat->active ? i : i + lanes);
        return indices;
    }
    unsigned outputs{};
    bool updating{};
    std::vector<unsigned> order{};
    B test{};
    unsigned bits{}, index_bits{};
    std::uint64_t lead{}; // Added to the index in the loop's test.
    unsigned inputs_per_lane{1};
    std::optional<std::uint64_t> trips{};
    std::uint64_t lower{}, upper{UINT64_MAX};
    bool pointer_end{}, countdown{}, through_zero{}, above_zero{}, fp{};
    std::uint64_t safe_trips{UINT64_MAX}, distance{UINT64_MAX};
    std::vector<Fold> folds{};
    struct Previous { ValueId phi, seed, update; };
    std::optional<Previous> previous{};
    std::vector<Induction> inductions{};
    // Scalar address computations shared by nonconsecutive loads.
    std::vector<ValueId> subscripts{};
    std::optional<ValueId> scatter_index{}, scalar_cast{};
    std::vector<Progression> sequences{};
    std::vector<Stream> streams{}; // Outputs first, then inputs in execution order.
    std::vector<std::pair<unsigned, unsigned>> checks{};
    std::vector<unsigned> wraps{}; // Streams whose narrow subscript has to stay in its type.
    std::vector<Recipe> recipes{};
    unsigned widths{}; // Union of the non-default power-of-two lane widths.
    unsigned group_bits{}; // Smallest lane occupying a full register.
    bool partial{};
    enum class Dot { None, PairSum, Biased };
    Dot dot{};

    // An SSA definition may feed several consumers with different
    // demands. Preserve the plain ID for the usual single-width case.
    std::uint64_t key(ValueId id, unsigned width) const {
        return id.value | (std::uint64_t{width == bits ? 0U : width} << 32);
    }
    unsigned lane_bits(const Recipe& r) const { return r.width ? r.width : bits; }
    unsigned parts(unsigned width) const { return std::max(1U, width / group_bits); }
    unsigned registers(const Recipe& r) const { return parts(lane_bits(r)); }
    unsigned transfers(const Stream& s) const { return s.conversion ? 1 : parts(8 * s.bytes); }
    bool native() const {
        return options.emit == EmitKind::Assembly || options.emit == EmitKind::Object ||
               options.emit == EmitKind::Link;
    }
    std::unordered_set<std::uint64_t> product_inputs{};
    std::unordered_set<std::uint64_t> seen{};
    std::unordered_map<std::uint32_t, ValueId> conversions{};

    const ManagedValue& get(ValueId id) const { return f.values[id.value]; }
    bool inside(ValueId id) const {
        const auto block = uses.definition_block(id);
        return block && loop.blocks.contains(block->value);
    }
    bool constant(ValueId id) const {
        return get(id).kind == K::ConstantInteger && !get(id).integer_high;
    }
    unsigned width_of(hir::TypeId type) const {
        const auto integer = integer_bits(m, type);
        if (!fp && (folds.empty() || integer)) return integer;
        const auto& t = m.type(type);
        if (t.kind != hir::Type::Kind::Builtin || t.is_atomic) return 0;
        return t.builtin == BuiltinType::F32 ? 32 : t.builtin == BuiltinType::F64 ? 64 : 0;
    }

    bool invariant(ValueId id) const {
        return !inside(id) || constant(id) || get(id).kind == K::ConstantFloating || get(id).kind == K::GlobalAddress ||
               get(id).kind == K::SlotAddress;
    }

    // A constant prefix plus a masked length often fits fewer than a
    // full set of interleaved vectors. Also bound countdown starts.
    std::pair<std::uint64_t, std::uint64_t> count_range(ValueId id) const {
        const auto limit = [&](ValueId v) {
            const auto width = integer_bits(m, get(v).type);
            return mask(width - known_leading_zeros(f, m, v));
        };
        // A named bound can introduce qualified and unqualified views
        // of the same masked length.
        id = view(id, index_bits);
        const auto& v = get(id);
        if (v.kind == K::Binary && v.binary == B::Add) {
            for (unsigned i = 0; i < 2; ++i) {
                const auto addend = v.operands[i];
                if (!constant(addend)) continue;
                const auto extra = get(addend).integer;
                const auto other = limit(v.operands[1 - i]);
                if (extra <= mask(index_bits) - other) return {extra, other + extra};
            }
        }
        return {0, limit(id)};
    }

    // A representation change at the accumulator width does not
    // change a modular update. A promoted choice also needs the two
    // operands of its comparison to have the same extension.
    unsigned real_width(ValueId id) const {
        const auto& t = m.type(get(id).type);
        if (t.kind != hir::Type::Kind::Builtin || t.is_atomic) return 0;
        return t.builtin == BuiltinType::F32 ? 32 : t.builtin == BuiltinType::F64 ? 64 : 0;
    }

    // The step of a restrict pointer has the unqualified type.
    ValueId unqualified(ValueId id) const {
        while (get(id).kind == K::Cast && get(id).cast == C::Reinterpret) {
            const auto& to = m.type(get(id).type);
            const auto& from = m.type(get(get(id).operands[0]).type);
            if (to.kind != hir::Type::Kind::Pointer || from.kind != hir::Type::Kind::Pointer ||
                to.pointee != from.pointee || to.address_space != from.address_space) break;
            id = get(id).operands[0];
        }
        return id;
    }

    ValueId view(ValueId id, unsigned width) const {
        while (get(id).kind == K::Cast && get(id).cast == C::Reinterpret &&
               (integer_bits(m, get(id).type) == width ?
                    integer_bits(m, get(get(id).operands[0]).type) == width :
                    real_width(id) == width && real_width(get(id).operands[0]) == width))
            id = get(id).operands[0];
        return id;
    }

    // Low bits commute with extension followed by modular arithmetic,
    // but a comparison must also preserve the original order.
    ValueId low_bits(ValueId id, unsigned width) const {
        const auto& v = get(id);
        if (v.kind == K::Cast && (v.cast == C::ZeroExtend || v.cast == C::SignExtend) &&
            integer_bits(m, get(v.operands[0]).type) == width) id = v.operands[0];
        return view(id, width);
    }

    // A promoted unsigned carrier can be narrowed only if its initial
    // value and every transfer lie in the narrower domain. The scalar
    // remainder and all live outs then resume with a zero extension.
    std::optional<hir::TypeId> promoted_domain(ValueId seed, ValueId term) const {
        const auto& v = get(term);
        if (v.kind != K::Cast || v.cast != C::ZeroExtend) return {};
        const auto type = get(v.operands[0]).type;
        const auto width = integer_bits(m, type);
        const auto carrier = integer_bits(m, get(seed).type);
        if ((width == 8 || width == 16) && carrier > width &&
            known_leading_zeros(f, m, seed) >= carrier - width) return type;
        return {};
    }

    std::optional<Fold> reduction(ValueId id, ValueId seed, ValueId carried) const {
        const auto floating = real_width(id);
        const auto width = floating ? floating : integer_bits(m, get(id).type);
        if (!width) return {};
        const bool ordered = floating && !floating_reassociation(options);
        auto result_id = view(carried, width);
        const auto domain = promoted_domain(seed, result_id);
        if (domain) {
            result_id = get(result_id).operands[0];
            if (get(result_id).kind != K::Cast || get(result_id).cast != C::Truncate) return {};
        }
        if (get(result_id).kind == K::Cast && get(result_id).cast == C::Truncate)
            result_id = get(result_id).operands[0];
        const auto& result_value = get(result_id);
        std::optional<ValueId> when;
        bool invert = false;
        if (result_value.kind == K::Select) {
            // Equal zeroes and unordered operands make strict choices
            // sensitive to order even if the comparison itself is pure.
            if (ordered || domain) return {};
            const auto test_id = result_value.operands[0];
            auto yes = result_value.operands[1], no = result_value.operands[2];
            const auto& cmp = get(test_id);
            // Dropping qualifiers can introduce different views at
            // the comparison and the select of the same two values.
            const auto matches = [&](ValueId a, ValueId b) {
                return low_bits(a, width) == low_bits(b, width);
            };
            if (cmp.kind == K::Binary && cmp.binary >= B::SignedLess &&
                ((matches(cmp.operands[0], yes) && matches(cmp.operands[1], no)) ||
                 (matches(cmp.operands[0], no) && matches(cmp.operands[1], yes)))) {
                const bool less = cmp.binary == B::SignedLess || cmp.binary == B::SignedLessEqual ||
                                  cmp.binary == B::UnsignedLess || cmp.binary == B::UnsignedLessEqual;
                bool sign = cmp.binary < B::UnsignedLess;
                const bool minimum = less == matches(cmp.operands[0], yes);
                const auto& left = get(cmp.operands[0]);
                const auto& right = get(cmp.operands[1]);
                if (!floating && integer_bits(m, left.type) > width) {
                    if (left.kind != K::Cast || right.kind != K::Cast || left.cast != right.cast ||
                        (left.cast != C::ZeroExtend && left.cast != C::SignExtend)) return {};
                    sign &= left.cast == C::SignExtend;
                }
                if (!floating && integer_bits(m, get(yes).type) != width) {
                    if (get(yes).kind != K::Cast || get(no).kind != K::Cast ||
                        get(yes).cast != get(no).cast ||
                        (get(yes).cast != C::ZeroExtend && get(yes).cast != C::SignExtend)) return {};
                    yes = get(yes).operands[0];
                    no = get(no).operands[0];
                    if (integer_bits(m, get(yes).type) != width || integer_bits(m, get(no).type) != width)
                        return {};
                }
                if (view(yes, width) == id) std::swap(yes, no);
                if (view(no, width) != id) return {};
                const auto op = minimum ? (sign ? B::SignedLess : B::UnsignedLess)
                                        : (sign ? B::SignedGreater : B::UnsignedGreater);
                Fold extremum{id, seed, yes, op};
                if (!floating) {
                    extremum.domain = promoted_domain(seed, yes);
                    if (extremum.domain) {
                        extremum.term = get(yes).operands[0];
                        extremum.operation = minimum ? B::UnsignedLess : B::UnsignedGreater;
                    }
                }
                return extremum;
            }
            if (floating) return {};
            invert = view(yes, width) == id;
            if (view(invert ? yes : no, width) != id) return {};
            when = test_id;
            result_id = view(invert ? no : yes, width);
        }
        const auto& update = get(result_id);
        if (update.kind != K::Binary ||
            (update.binary != B::Add && update.binary != B::BitAnd &&
             update.binary != B::BitOr && update.binary != B::BitXor)) return {};
        auto a = update.operands[0], term = update.operands[1];
        const bool term_first = low_bits(a, width) != id;
        if (term_first) std::swap(a, term);
        if (low_bits(a, width) != id || (invariant(term) && !when)) return {};
        Fold reduced{id, seed, term, update.binary, when, invert, ordered, term_first, domain};
        // Adding a selected term or zero is the same conditional update.
        const auto& choice = get(view(term, width));
        if (!when && !floating && reduced.zero_identity() && choice.kind == K::Select &&
            integer_bits(m, choice.type) == width) {
            for (unsigned i : {1U, 2U}) {
                const auto arm = choice.operands[i];
                if (!constant(arm) || get(arm).integer) continue;
                reduced.term = choice.operands[3 - i];
                reduced.condition = choice.operands[0];
                reduced.invert = i == 1;
                break;
            }
        }
        return reduced;
    }

    hir::TypeId lane_type() const {
        return store || folds.empty() ? get(result).type : folds.front().domain.value_or(get(result).type);
    }

    // Follow the continuing edge through a short-circuit test. There
    // must be just one path to the latch. On a match the original
    // loop still chooses the exit and computes its live values.
    bool tests(BlockId start) {
        if (!native() || !options.tree_early_exit_vectorize) return false;
        auto at = start;
        while (true) {
            const auto& term = f.blocks[at.value].terminator;
            if (term.kind != TerminatorKind::ConditionalBranch || !term.value) return false;
            const bool yes = loop.blocks.contains(term.successors[0].value);
            if (yes == loop.blocks.contains(term.successors[1].value)) return false;
            exits.push_back({at, *term.value, !yes});
            const auto next = term.successors[yes ? 0 : 1];
            if (next == loop.header || exits.size() >= loop.blocks.size()) return false;
            const auto& block = f.blocks[next.value];
            if (block.predecessors != std::vector{at}) return false;
            if (block.terminator.kind == TerminatorKind::Branch) {
                // A for loop may put its update in a block of its
                // own, after the guarded store or reduction.
                latch = next;
                if (block.terminator.successors.front() != loop.header) {
                    update_arm = next;
                    latch = block.terminator.successors.front();
                    const auto& end = f.blocks[latch.value];
                    if (!loop.blocks.contains(latch.value) || end.predecessors != std::vector{next} ||
                        end.terminator.kind != TerminatorKind::Branch) return false;
                }
                return f.blocks[latch.value].terminator.successors == std::vector{loop.header} &&
                       loop.blocks.size() == exits.size() + (sentinel ? 1 : 2) + update_arm.has_value();
            }
            at = next;
        }
    }

    static bool load(const ManagedValue& v) {
        return v.kind == K::PointerLoad || v.kind == K::IndexedLoad;
    }

    // A read of *p and one of p[0] have the same cursor. Match
    // addresses here, leaving all ordering and alias tests to analyze.
    bool updates_in_place() const {
        if (writes.size() < 2 || store_arm) return false;
        return std::ranges::all_of(writes, [&](ValueId write) {
            const auto addr = get(write).operands[0];
            const auto zero = [&](ValueId id) { return constant(id) && !get(id).integer; };
            return std::ranges::any_of(f.blocks[body.value].values, [&](ValueId id) {
                const auto& read = get(id);
                if (read.kind == K::IndexedLoad) return read.operands[0] == addr && zero(read.operands[1]);
                if (read.kind != K::PointerLoad) return false;
                const auto& base = get(read.operands[0]);
                return base.id == addr || (base.kind == K::IndexedAddress && base.operands[0] == addr &&
                                           zero(base.operands[1]));
            });
        });
    }

    bool shape() {
        const auto& h = f.blocks[loop.header.value];
        if (f.blocks[loop.preheader.value].terminator.kind != TerminatorKind::Branch) return false;
        if (h.copies_priced || loop.blocks.size() < 2 || loop.blocks.size() > (options.tree_early_exit_vectorize ? 8U : 4U) ||
            h.terminator.kind != TerminatorKind::ConditionalBranch || !h.terminator.value ||
            loop.blocks.contains(h.terminator.successors[1].value)) return false;
        body = h.terminator.successors[0];
        if (body == loop.header || !loop.blocks.contains(body.value)) return false;
        const auto& block = f.blocks[body.value];
        if (block.predecessors != std::vector{loop.header}) return false;
        sentinel = std::ranges::any_of(h.values, [&](ValueId id) { return load(get(id)); });
        if (sentinel) {
            if (!tests(loop.header)) return false;
        } else if (block.terminator.kind == TerminatorKind::ConditionalBranch &&
                   (!loop.blocks.contains(block.terminator.successors[0].value) ||
                    !loop.blocks.contains(block.terminator.successors[1].value))) {
            if (!tests(body)) return false;
        } else if (block.terminator.kind == TerminatorKind::ConditionalBranch) {
            if (loop.blocks.size() != 4 || !block.terminator.value ||
                (options.emit != EmitKind::Assembly && options.emit != EmitKind::Object &&
                 options.emit != EmitKind::Link)) return false;
            store_arm = block.terminator.successors[0];
            latch = block.terminator.successors[1];
            if (!loop.blocks.contains(store_arm->value) || !loop.blocks.contains(latch.value) ||
                *store_arm == latch || latch == loop.header) return false;
            const auto& arm = f.blocks[store_arm->value];
            const auto& end = f.blocks[latch.value];
            if (arm.predecessors != std::vector{body} || arm.terminator.kind != TerminatorKind::Branch ||
                arm.terminator.successors != std::vector{latch} || end.predecessors.size() != 2 ||
                end.terminator.kind != TerminatorKind::Branch ||
                end.terminator.successors != std::vector{loop.header}) return false;
            store_condition = block.terminator.value;
        } else if (block.terminator.kind == TerminatorKind::Branch) {
            latch = block.terminator.successors.front();
        } else return false;
        if (!search() && (!options.tree_loop_vectorize || target.vector_widths().empty())) return false;
        if (!search() && latch == loop.header) {
            if (loop.blocks.size() != 2) return false;
            latch = body;
        } else if (!store_arm && !search()) {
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
        // A promoted unsigned counter is nonnegative. Both > 0 and
        // != 0 test the narrow value, including after the last decrement.
        const auto& tested = get(index);
        const bool promoted = !sentinel && constant(bound) && !get(bound).integer &&
            tested.kind == K::Cast && tested.cast == C::ZeroExtend && get(tested.operands[0]).kind == K::Phi &&
            (test == B::NotEqual || test == B::UnsignedGreater || test == B::SignedGreater);
        if (promoted) {
            index = tested.operands[0];
            test = B::NotEqual;
        }
        // The test can look ahead, as in i + 1 < n. From a constant start
        // the sum reaches the bound before it could wrap.
        const auto counts = [&](ValueId id) {
            const auto& v = get(id);
            return v.kind == K::Phi || (inside(id) && v.kind == K::Binary && v.binary == B::Add &&
                                        constant(v.operands[1]) && get(v.operands[0]).kind == K::Phi);
        };
        if (sentinel) {
            // The proven extent supplies only a packed limit. The
            // original unbounded loop resumes if no lane matched.
            const auto iv = std::ranges::find_if(h.values, [&](auto id) { return get(id).kind == K::Phi; });
            if (iv == h.values.end()) return false;
            index = *iv;
        } else if (!counts(index)) {
            if (test == B::UnsignedGreater) test = B::UnsignedLess;
            else if (test != B::NotEqual) return false;
            std::swap(index, bound);
        }
        // A descending signed counter can include zero. In that case
        // there is one more iteration than its nonnegative initial value.
        const bool to_zero = !sentinel && constant(bound) && !get(bound).integer && get(index).kind == K::Phi;
        through_zero = to_zero && test == B::SignedGreaterEqual;
        // Above zero ends like a test for zero, except that a signed
        // counter below it runs no pass.
        above_zero = to_zero && test == B::SignedGreater;
        if (to_zero && test == B::UnsignedGreater) test = B::NotEqual;
        const bool descends = through_zero || above_zero;
        if (!sentinel && ((!descends && test != B::SignedLess && test != B::UnsignedLess && test != B::NotEqual) ||
            !counts(index) || !invariant(bound))) return false;
        if (descends && (search() || !integer_bits(m, get(index).type))) return false;
        if (get(index).kind != K::Phi) {
            lead = get(get(index).operands[1]).integer;
            index = get(index).operands[0];
        }
        for (const auto id : h.values) {
            const auto& phi = get(id);
            if (phi.kind != K::Phi) continue;
            const auto start = incoming_from(phi, loop.preheader);
            const auto next = incoming_from(phi, latch);
            if (!start || !next || !invariant(*start) || phi.incoming.size() != 2) return false;
            if (id != index) {
                if (auto fold = reduction(id, *start, *next)) {
                    folds.push_back(*fold);
                    continue;
                }
            }
            const auto& update = get(unqualified(*next));
            // A first-order recurrence takes its next value from the
            // current iteration alone. Prove this when building recipes.
            if (id != index && !previous && !search() && !store_arm && inside(*next) &&
                m.type(phi.type).kind != hir::Type::Kind::Pointer &&
                (update.kind == K::PointerLoad || update.kind == K::IndexedLoad ||
                 (update.kind == K::Cast && update.cast == C::Reinterpret) ||
                 (update.kind == K::Binary && update.operands[0] != id && update.operands[1] != id))) {
                previous = Previous{id, *start, *next};
                continue;
            }
            // A decrement performed in the promoted type has a trailing
            // truncation. Check the step modulo the counter width.
            if (id == index && !sentinel && !lead && test == B::NotEqual &&
                constant(bound) && !get(bound).integer && update.kind == K::Cast &&
                update.cast == C::Truncate) {
                const auto& decrement = get(update.operands[0]);
                index_bits = integer_bits(m, phi.type);
                if (!index_bits || index_bits > m.address_bits || decrement.kind != K::Binary ||
                    low_bits(decrement.operands[0], index_bits) != id || !constant(decrement.operands[1]))
                    return false;
                const auto delta = get(decrement.operands[1]).integer & mask(index_bits);
                if (!((decrement.binary == B::Subtract && delta == 1) ||
                      (decrement.binary == B::Add && delta == mask(index_bits)))) return false;
                initial = *start;
                countdown = true;
                inductions.push_back({id, *start, false});
                continue;
            }
            if (id != index && update.kind == K::Cast && update.cast == C::Truncate) {
                const auto& add = get(update.operands[0]);
                const auto bits_in_phi = integer_bits(m, phi.type);
                if (!bits_in_phi || add.kind != K::Binary || add.binary != B::Add) return false;
                auto x = add.operands[0], step = add.operands[1];
                if (low_bits(x, bits_in_phi) != id) std::swap(x, step);
                if (low_bits(x, bits_in_phi) != id || !invariant(step)) return false;
                inductions.push_back({id, *start, false, step});
                continue;
            }
            if (update.operands.size() != 2) return false;
            const auto& type = m.type(phi.type);
            const bool pointer = type.kind == hir::Type::Kind::Pointer;
            const auto width = integer_bits(m, phi.type);
            const auto a = update.operands[0], b = update.operands[1];
            if (pointer) {
                if (type.address_space || !type.pointee || update.kind != K::IndexedAddress ||
                    a != id || !constant(b) || !get(b).integer || get(b).integer > 4) return false;
                if (get(b).integer != 1) {
                    if (id == index || search() || store_arm) return false;
                    inductions.push_back({id, *start, true, b});
                    continue;
                }
            } else {
                if (!width || width > m.address_bits || update.kind != K::Binary ||
                    (a != id && b != id)) return false;
                const auto step = a == id ? b : a;
                if (id != index && update.binary == B::Add && invariant(step) &&
                    (!constant(step) || get(step).integer != 1 || !constant(*start))) {
                    // Only the value, never an address subscript, may
                    // advance by a variable or wrapping stride.
                    inductions.push_back({id, *start, false, step});
                    continue;
                }
                if (!constant(step)) return false;
                const auto delta = get(step).integer;
                if (id == index && !sentinel && !lead && (test == B::NotEqual || descends) && constant(bound) &&
                    get(bound).integer == 0 && a == id &&
                    ((update.binary == B::Subtract && delta == 1) ||
                     (update.binary == B::Add && delta == mask(width)))) {
                    countdown = true;
                } else if (update.binary != B::Add || delta != 1) {
                    return false;
                }
            }
            inductions.push_back({id, *start, pointer});
            if (id == index) {
                initial = *start;
                index_bits = width;
                pointer_end = pointer;
            }
        }
        if ((descends || promoted) && !countdown) return false;
        if (sentinel) {
            if (!pointer_end && (!index_bits || !constant(initial) || get(initial).integer)) return false;
            if (!pointer_end) upper = mask(index_bits - hir::is_signed_integer(m, get(index).type));
            pointer_end = false;
        } else if (pointer_end) {
            if (lead || test == B::SignedLess || m.type(get(bound).type).kind != hir::Type::Kind::Pointer)
                return false;
        } else if (countdown) {
            if (through_zero) {
                upper = mask(index_bits - 1) + 1;
                if (constant(initial)) {
                    if (get(initial).integer >= upper) return false;
                    trips = lower = upper = get(initial).integer + 1;
                }
            } else if (above_zero) {
                upper = mask(index_bits - 1);
                if (constant(initial)) {
                    if (!get(initial).integer || get(initial).integer > upper) return false;
                    trips = lower = upper = get(initial).integer;
                } else if (const auto [least, most] = count_range(initial); most <= upper) {
                    lower = least;
                    upper = most;
                }
            } else {
                std::tie(lower, upper) = count_range(initial);
                if (constant(initial)) trips = get(initial).integer;
            }
        } else if (!constant(initial)) {
            // A signed, nonwrapping tile [start, start + length)
            // has a fixed count even when the first index varies.
            const auto& end = get(bound);
            if (!index_bits || lead || search() || options.wrapv || test != B::SignedLess ||
                end.kind != K::Binary || end.binary != B::Add || end.operands[0] != initial ||
                end.type != get(index).type || !hir::is_signed_integer(m, end.type) ||
                !constant(end.operands[1])) return false;
            const auto n = get(end.operands[1]).integer;
            if (!n || n > mask(index_bits - 1)) return false;
            trips = lower = upper = n;
        } else {
            if (!index_bits || integer_bits(m, get(bound).type) != index_bits) return false;
            const auto maximum = mask(index_bits - (test == B::SignedLess));
            const auto start = get(initial).integer;
            if (start >= maximum || lead >= maximum - start) return false;
            const auto first = start + lead;
            const auto [minimum, limit] = count_range(bound);
            const auto end = std::min(maximum, limit);
            if (end <= first) return false;
            if (limit <= maximum && minimum > first) lower = minimum - first;
            upper = end - first;
            if (constant(bound)) {
                const auto n = get(bound).integer;
                if (n > maximum || n <= first) return false;
                trips = n - first;
            }
        }

        std::optional<ValueId> write;
        const auto output = search() ? update_arm.value_or(latch) : store_arm.value_or(body);
        for (const auto id : f.blocks[output.value].values) {
            if (get(id).kind != K::PointerStore) continue;
            if (writes.size() == 4) return false;
            writes.push_back(id);
            if (!write) write = id;
        }
        if (!write && (store_arm || (folds.empty() && !search()))) return false;
        updating = updates_in_place();
        store = write;
        if (write) result = get(*store).operands[1];
        else if (!folds.empty()) result = folds.front().phi;
        else {
            const auto& values = f.blocks[exits.front().block.value].values;
            const auto it = std::ranges::find_if(values, [&](auto id) { return load(get(id)); });
            if (it == values.end()) return false;
            result = *it;
        }
        const auto& cast = get(result);
        if (store && cast.kind == K::Cast && (cast.cast == C::FloatToSignedInteger || cast.cast == C::FloatToUnsignedInteger) &&
            converting(cast, false)) {
            conversions.emplace(store->value, result);
            result = cast.operands[0];
        }
        fp = !integer_bits(m, get(result).type);
        bits = group_bits = width_of(lane_type());
        if (!bits) return false;
        for (const auto iv : inductions) {
            if (!iv.pointer) continue;
            const auto& ptr = m.type(get(iv.phi).type);
            const auto bytes = hir::layout_size(m, *ptr.pointee, target.target());
            if (!bytes) return false;
            // stream() checks every access against its own element
            // type. Only a pointer end test counts in output elements.
            if (*bytes != bits / 8 && iv.phi != index && !iv.stride && native() && !search() &&
                options.optimize_for == OptimizationGoal::Speed) continue;
            if (*bytes != bits / 8 && (*bytes != bits / 16 || !join(iv))) return false;
        }
        // One lane domain for the shared graph. Signedness belongs to
        // each operation, so an integer count may accompany a signed sum.
        for (const auto& fold : folds) {
            const auto type = fold.domain.value_or(get(fold.phi).type);
            if (type != lane_type() && (fp || integer_bits(m, type) != bits)) return false;
        }
        if (writes.size() > 1 && (store_arm || !folds.empty() || !conversions.empty())) return false;
        for (const auto id : writes)
            if ((id != store && width_of(get(get(id).operands[1]).type) != bits) || !stream(id)) return false;
        outputs = static_cast<unsigned>(streams.size());
        if (scatter_index && cast.kind == K::Cast && bits == 32 && real_width(cast.operands[0]) == bits &&
            (cast.cast == C::FloatToSignedInteger || cast.cast == C::FloatToUnsignedInteger)) {
            if (!allow_conversion()) return false;
            // When the packed conversion differs on overflow, keep the
            // original conversion next to each scalar store.
            const auto op = cast.cast == C::FloatToSignedInteger ? O::SaturatingFloatToSigned : O::SaturatingFloatToUnsigned;
            const auto cost = target.vector_operation({op, bits, 128, true});
            if (!cost || cost->empty()) {
                scalar_cast = result;
                result = cast.operands[0];
                fp = true;
            }
        }
        return outputs <= 1 || outputs == writes.size();
    }

    bool allow_conversion() const {
        return !options.floating_environment.traps &&
               exception_behavior(f, m, options.floating_environment) == floating::ExceptionBehavior::Ignore;
    }

    // Paired singles load and store converted scalar elements directly.
    bool converting(const ManagedValue& cast, bool read) const {
        const auto integer = read ? get(cast.operands[0]).type : cast.type;
        const auto real = read ? cast.type : get(cast.operands[0]).type;
        if (!allow_conversion() || m.type(real).builtin != BuiltinType::F32 || pointer_end || !options.machine_combine ||
            (integer_bits(m, integer) != 8 && integer_bits(m, integer) != 16)) return false;
        const auto op = read ? (cast.cast == C::SignedIntegerToFloat ? O::LoadSignedToFloat : O::LoadUnsignedToFloat)
                             : (cast.cast == C::FloatToSignedInteger ? O::StoreFloatToSigned : O::StoreFloatToUnsigned);
        const auto cost = target.vector_operation({op, integer_bits(m, integer), 64, true});
        return cost && !cost->empty();
    }

    struct Sum {
        ValueId varying{};
        std::vector<std::pair<ValueId, bool>> terms{};
        std::uint64_t constant{};
    };
    // Split a sum into the one value that varies in the loop and the rest.
    std::optional<Sum> split(ValueId id) const {
        Sum sum;
        bool found = false;
        std::vector<std::pair<ValueId, bool>> work{{id, false}};
        while (!work.empty()) {
            const auto [x, minus] = work.back();
            work.pop_back();
            const auto& v = get(x);
            if (constant(x)) {
                sum.constant += minus ? 0 - v.integer : v.integer;
            } else if (invariant(x)) {
                sum.terms.emplace_back(x, minus);
            } else if (v.kind == K::Binary && (v.binary == B::Add || v.binary == B::Subtract) &&
                       sum.terms.size() + work.size() < 8) {
                work.emplace_back(v.operands[1], minus != (v.binary == B::Subtract));
                work.emplace_back(v.operands[0], minus);
            } else {
                if (found || minus) return {};
                found = true;
                sum.varying = x;
            }
        }
        return found ? std::optional{sum} : std::nullopt;
    }

    // Group accesses to one record by field. Use full-width
    // subscripts so the induction cannot wrap within a legal object.
    bool field(ValueId id, ValueId base, unsigned bytes, ValueId scaled, std::uint64_t column) {
        if (search() || store_arm || pointer_end || countdown ||
            !constant(initial) || get(initial).integer || bytes != bits / 8 || index_bits != m.address_bits) return false;
        const auto& v = get(scaled);
        if (v.kind != K::Binary || v.operands[0] != index || !constant(v.operands[1])) return false;
        auto count = get(v.operands[1]).integer;
        if (v.binary == B::ShiftLeft && count <= 2) count = 1U << count;
        else if (v.binary != B::Multiply) return false;
        return record(id, base, bytes, count, column);
    }

    // A cursor advancing by a whole record and a scaled subscript
    // name the same set of fields. Share the range and tail checks.
    bool record(ValueId id, ValueId base, unsigned bytes, std::uint64_t count, std::uint64_t column) {
        if (count < 2 || count > 4 || column >= count || bytes * 8 != bits) return false;
        const bool output = get(id).kind == K::PointerStore;
        const auto alignment = get(id).memory_alignment ? get(id).memory_alignment : bytes;
        auto group = std::ranges::find_if(streams, [&](const Stream& s) {
            return s.base == base && s.stride() == count && output == (get(s.access).kind == K::PointerStore);
        });
        if (group == streams.end()) {
            streams.push_back({id, base, alignment, 0, bytes, {}});
            group = std::prev(streams.end());
            group->fields.resize(count);
        }
        if (group->fields[column]) return false;
        group->fields[column] = id;
        group->alignment = std::min(group->alignment, alignment);
        records = true;
        safe_trips = std::min(safe_trips, mask(m.address_bits) / group->step());
        return true;
    }

    // If renaming each column's reads to the next column's reads
    // also renames the result, the computation commutes with the
    // transpose. Each scalar field can stand for a consecutive vector.
    // Keep the record step and the existing bounds and alias tests.
    bool flat_records() {
        const auto& out = streams.front();
        const auto stride = out.stride();
        if (stride == 1 || outputs != 1 || streams.size() < 2 || widths ||
            std::ranges::any_of(out.fields, [](auto id) { return !id; }) ||
            std::ranges::any_of(recipes, [](const Recipe& r) {
                return r.pair || r.kind >= RecipeKind::Compare;
            })) return false;
        // All inputs must use the same nonempty prefix. An unused
        // suffix may only be read inside the range spanned by real
        // loads. Leave the final record to the original scalar loop.
        unsigned active = 0;
        for (auto field : streams[1].fields) {
            if (!field) break;
            ++active;
        }
        if (active < 2 || active > stride) return false;
        for (unsigned j = 1; j < streams.size(); ++j) {
            const auto& stream = streams[j];
            if (stream.stride() != stride) return false;
            for (unsigned k = 0; k < stride; ++k)
                if (stream.fields[k].has_value() != (k < active)) return false;
        }
        const auto result_at = [&](unsigned k) { return get(*out.fields[k]).operands[1]; };
        Flat candidate{active, result_at(0)};
        for (unsigned k = active; k < stride; ++k) {
            const auto fill = result_at(k);
            const auto* source = comparison(fill);
            if (!source || source->kind != RecipeKind::Uniform || (candidate.fill && *candidate.fill != fill))
                return false;
            candidate.fill = fill;
        }

        for (unsigned column = 1; column < active; ++column) {
            std::unordered_map<std::uint32_t, ValueId> rename;
            for (unsigned j = 1; j < streams.size(); ++j) {
                const auto& fields = streams[j].fields;
                rename.emplace(fields[0]->value, *fields[column]);
            }
            // Memoize shared subexpressions. A common value can be
            // broadcast only when it does not depend on the record.
            const auto same = [&](auto& self, ValueId a, ValueId b) -> bool {
                if (a == b) return invariant(a);
                const auto& x = get(a);
                const auto& y = get(b);
                if (x.kind != y.kind || x.type != y.type) return false;
                if (constant(a) && constant(b)) return x.integer == y.integer;
                if (x.kind == K::ConstantFloating) return x.integer == y.integer && x.integer_high == y.integer_high;
                if (!inside(a) || !inside(b)) return false;
                auto [it, fresh] = rename.emplace(a.value, b);
                if (!fresh) return it->second == b;
                switch (x.kind) {
                case K::Unary: if (x.unary != y.unary) return false; break;
                case K::Binary: if (x.binary != y.binary) return false; break;
                case K::Cast: if (x.cast != y.cast) return false; break;
                case K::Intrinsic: if (x.intrinsic != y.intrinsic) return false; break;
                case K::Select: break;
                default: return false;
                }
                for (unsigned i = 0; i < x.operands.size(); ++i)
                    if (!self(self, x.operands[i], y.operands[i])) return false;
                return true;
            };
            if (!same(same, candidate.result, result_at(column))) return false;
        }
        // Project the existing plan onto one field. The same sequence
        // then operates on each consecutive register, including vectors
        // that straddle two records. Uniforms are shared by all groups.
        std::unordered_set<std::uint32_t> needed{candidate.result.value};
        for (auto it = recipes.rbegin(); it != recipes.rend(); ++it) {
            if (!needed.contains(it->source.value)) continue;
            candidate.point.push_back(*it);
            if (it->kind == RecipeKind::Uniform || it->kind == RecipeKind::Read) continue;
            for (auto input : get(it->source).operands) needed.insert(input.value);
        }
        std::ranges::reverse(candidate.point);
        flat = std::move(candidate);
        return true;
    }

    bool plan_records() {
        if (options.emit != EmitKind::Assembly && options.emit != EmitKind::Object &&
            options.emit != EmitKind::Link) return false;
        if (!conversions.empty() || group_bits != bits || !sequences.empty() || store_condition || partial)
            return false;
        for (auto& s : streams) {
            if (s.fields.empty()) continue;
            if (get(s.access).kind == K::PointerStore) {
                if (std::ranges::any_of(s.fields, [](auto id) { return !id; })) return false;
                continue;
            }
            // Read from the first used field. A full last group would
            // extend beyond the last scalar read when its suffix is
            // absent. Reserve one record for the original loop then.
            auto first = std::ranges::find_if(s.fields, [](auto id) { return id.has_value(); });
            s.first = static_cast<unsigned>(first - s.fields.begin());
            std::rotate(s.fields.begin(), first, s.fields.end());
            short_record |= !s.fields.back();
        }
        if (!store || !folds.empty() || flat_records()) return true;
        auto& out = streams[0];
        if (outputs > 1) return std::ranges::any_of(streams, [](const Stream& s) { return s.stride() > 1; });
        // Compose a pure field permutation before materializing either
        // transpose. A single permutation per register often suffices.
        if (!out.fields.empty() && streams.size() == 2 && out.stride() == streams[1].stride() &&
            std::ranges::all_of(streams[1].fields, [](auto id) { return id.has_value(); })) {
            const auto& inputs = streams[1].fields;
            for (auto write : out.fields) {
                const auto id = view(get(*write).operands[1], bits);
                const auto it = std::ranges::find(inputs, id);
                if (it == inputs.end()) break;
                order.push_back(static_cast<unsigned>(it - inputs.begin()));
            }
            if (order.size() != out.stride()) order.clear();
        }
        return true;
    }

    // Keep pure integer subscripts in the scalar domain. A common
    // address expression (a clamp, stride or row offset) is evaluated
    // just once per lane for all its input planes.
    bool subscript(ValueId id, unsigned depth = 0) {
        if (invariant(id) || std::ranges::find(subscripts, id) != subscripts.end()) return true;
        // Bound recursion through long chains of address arithmetic.
        if (depth == 32) return false;
        const auto& v = get(id);
        if (id != index) {
            if (v.kind != K::Binary && v.kind != K::Select && v.kind != K::Cast) return false;
            for (auto x : v.operands) {
                const auto type = get(x).type;
                if ((!integer_bits(m, type) && m.type(type).builtin != BuiltinType::Bool) ||
                    !subscript(x, depth + 1)) return false;
            }
        }
        subscripts.push_back(id);
        return true;
    }

    // A table supplies one destination index per iteration. Keep the
    // addresses scalar, including the original extensions on both sides
    // of the load. The table and output must be separate objects.
    bool indirect_store(ValueId id) {
        if (!native() || !trips || search() || writes.size() != 1 || !folds.empty() ||
            store_arm || bits != 32 || !conversions.empty() || uses.uses(id).size() != 1) return false;
        auto index_load = id;
        if (get(id).kind == K::Cast) index_load = get(id).operands[0];
        const auto& read = get(index_load);
        if (read.kind != K::PointerLoad || !inside(index_load) || read.partial_update_read ||
            read.bit_field_region || read.lane_access || read.access_offset.value_or(0) ||
            !integer_bits(m, read.type) || uses.uses(index_load).size() != 1) return false;
        const auto& addr = get(read.operands[0]);
        if (addr.kind != K::IndexedAddress || !invariant(addr.operands[0])) return false;
        auto cursor = addr.operands[1];
        if (get(cursor).kind == K::Cast) cursor = get(cursor).operands[0];
        const auto iv = std::ranges::find(inductions, cursor, &Induction::phi);
        if (iv == inductions.end() || iv->pointer) return false;
        scatter_index = index_load;
        subscripts.push_back(cursor);
        if (cursor != addr.operands[1]) subscripts.push_back(addr.operands[1]);
        subscripts.push_back(addr.id);
        subscripts.push_back(index_load);
        if (id != index_load) subscripts.push_back(id);
        return true;
    }

    // Two adjacent unsigned elements shifted together form one lane.
    // The scalar loads still have to pass the ordinary memory checks.
    struct Joined {
        ValueId first, second, packed;
    };
    std::optional<Joined> joined{};

    bool join(const Induction& iv) {
        if (joined || fp || !native() || search() || !folds.empty() || writes.size() != 1 ||
            store_arm || !iv.stride || get(*iv.stride).integer != 2) return false;
        const auto half = bits / 2;
        auto root = result;
        if (get(root).kind == K::Cast && get(root).cast == C::Truncate) root = get(root).operands[0];
        const auto& combine = get(root);
        if (combine.kind != K::Binary || combine.binary != B::BitOr) return false;
        auto high = combine.operands[0], low = combine.operands[1];
        if (get(high).kind != K::Binary) std::swap(high, low);
        const auto& shift = get(high);
        if (shift.kind != K::Binary || shift.binary != B::ShiftLeft ||
            !constant(shift.operands[1]) || get(shift.operands[1]).integer != half) return false;
        const auto part = [&](ValueId id) -> std::optional<ValueId> {
            const auto& extend = get(id);
            if (extend.kind != K::Cast || extend.cast != C::ZeroExtend) return {};
            const auto load = view(extend.operands[0], half);
            const auto& v = get(load);
            if (!inside(load) || integer_bits(m, v.type) != half ||
                (v.kind != K::PointerLoad && v.kind != K::IndexedLoad)) return {};
            const auto byte_order = target.target().data_layout.byte_order;
            if (m.type(v.type).byte_order.value_or(byte_order) != byte_order) return {};
            return load;
        };
        const auto a = part(shift.operands[0]), b = part(low);
        if (!a || !b) return false;
        const auto field = [&](ValueId id, unsigned offset) {
            const auto& v = get(id);
            if (v.kind == K::PointerLoad && v.operands[0] == iv.phi) return offset == 0;
            const auto& addr = v.kind == K::IndexedLoad ? v : get(v.operands[0]);
            if (v.kind == K::PointerLoad && addr.kind != K::IndexedAddress) return false;
            return addr.operands[0] == iv.phi && constant(addr.operands[1]) &&
                   get(addr.operands[1]).integer == offset;
        };
        const bool big = field(*a, 0) && field(*b, 1);
        if (!big && !(field(*a, 1) && field(*b, 0))) return false;
        const bool swap = big != (target.target().data_layout.byte_order == ByteOrder::Big);
        const auto first = big ? *a : *b;
        joined = Joined{first, big ? *b : *a, swap ? first : result};
        seen.insert(key(*a, half));
        seen.insert(key(*b, half));
        recipes.push_back({RecipeKind::Read, joined->packed});
        if (swap) {
            // A byte swap suffices only for two bytes. In wider lanes
            // preserve the order of bytes within each half.
            const auto op = bits == 16 ? LaneOp::LaneBswap : LaneOp::LaneRotateLeft;
            recipes.push_back({RecipeKind::Bits, result, lane_cost(op), false, {}, {},
                               joined->first, bits, bits == 16 ? 0 : half, op});
        }
        return true;
    }

    bool stream(ValueId id) {
        const auto& v = get(id);
        if (v.is_volatile_access || v.partial_update_read || v.bit_field_region ||
            v.lane_access || v.rare->patch_sink || v.access_offset.value_or(0)) return false;
        auto base = v.operands[0];
        std::optional<ValueId> sub;
        if (v.kind == K::IndexedLoad) sub = v.operands[1];
        else if (get(base).kind == K::IndexedAddress) {
            sub = get(base).operands[1];
            base = get(base).operands[0];
        }
        const auto& ptr = m.type(get(base).type);
        if (ptr.kind != hir::Type::Kind::Pointer || ptr.address_space || !ptr.pointee) return false;
        std::optional<ValueId> conversion;
        auto bytes = bits / 8;
        if (const auto it = conversions.find(id.value); it != conversions.end()) {
            conversion = it->second;
            const auto type = id == store ? get(*conversion).type : v.type;
            bytes = integer_bits(m, type) / 8;
            if (integer_bits(m, *ptr.pointee) != bytes * 8 || (v.memory_alignment && v.memory_alignment < bytes))
                return false;
        } else if (v.kind != K::PointerStore) {
            const auto floating = real_width(id);
            bytes = (floating ? floating : integer_bits(m, v.type)) / 8;
            if (!bytes || (floating ? m.type(*ptr.pointee).builtin != m.type(v.type).builtin
                                   : integer_bits(m, *ptr.pointee) != bytes * 8)) return false;
        } else if (width_of(*ptr.pointee) != bits) return false;
        if (hir::layout_size(m, *ptr.pointee, target.target()) != bytes) return false;
        std::uint64_t first = 0;
        std::optional<Offset> offset;
        const auto pointer = std::ranges::find(inductions, base, &Induction::phi);
        if (pointer != inductions.end()) {
            if (!pointer->pointer || (sub && !constant(*sub))) return false;
            base = pointer->start;
            if (sub) first = get(*sub).integer;
            if (joined && id == joined->second) return true;
            if (joined && id == joined->first) {
                streams.push_back({id, base, v.memory_alignment ? v.memory_alignment : bytes, 0, bits / 8, {}});
                return true;
            }
            if (pointer->stride) return record(id, base, bytes, get(*pointer->stride).integer, first);
        } else {
            if (!sub || !invariant(base)) return false;
            const auto original = *sub;
            if (v.kind == K::PointerStore && indirect_store(original)) {
                streams.push_back({id, base, v.memory_alignment ? v.memory_alignment : bytes, 0, bytes, {}});
                streams.back().subscript = original;
                return true;
            }
            // Traverse exactly the same range in reverse, including the
            // scalar tail. Both ends must be known in the index domain.
            const auto& at = get(*sub);
            if (v.kind != K::PointerStore && store && !pointer_end && !countdown && !lead &&
                constant(initial) && !get(initial).integer && bytes == bits / 8 &&
                index_bits == m.address_bits && at.kind == K::Binary && at.binary == B::Subtract &&
                at.operands[1] == index) {
                const auto& last = get(at.operands[0]);
                if ((trips && constant(last.id) && last.integer == *trips - 1) ||
                    (last.kind == K::Binary && last.operands[0] == bound && constant(last.operands[1]) &&
                     ((last.binary == B::Subtract && get(last.operands[1]).integer == 1) ||
                      (last.binary == B::Add && get(last.operands[1]).integer == mask(index_bits))))) {
                    streams.push_back({id, base, v.memory_alignment ? v.memory_alignment : bytes, 0, bytes, {}});
                    streams.back().reverse = true;
                    records = true;
                    safe_trips = std::min(safe_trips, mask(m.address_bits) / bytes);
                    return true;
                }
            }
            std::uint64_t moved = 0;
            // At address width the fixed terms of any sum join the base.
            if (const auto sum = split(*sub); sum && !sum->terms.empty() &&
                integer_bits(m, get(*sub).type) == m.address_bits) {
                offset = Offset{sum->terms, get(*sub).type};
                moved = sum->constant;
                sub = sum->varying;
            }
            const auto& ext = get(*sub);
            const bool sign = ext.kind == K::Cast && ext.cast == C::SignExtend;
            const bool extended = sign || (ext.kind == K::Cast && ext.cast == C::ZeroExtend);
            if (extended) sub = ext.operands[0];
            const auto& input = get(*sub);
            std::uint64_t displacement = 0;
            bool subtract = false;
            const auto sum = extended ? split(*sub) : std::nullopt;
            const bool narrow_sum = sum && !sum->terms.empty();
            if (narrow_sum) {
                sub = sum->varying;
            } else if (input.kind == K::Binary && constant(input.operands[1]) &&
                (input.binary == B::Add || input.binary == B::Subtract)) {
                displacement = get(input.operands[1]).integer;
                subtract = input.binary == B::Subtract;
                sub = input.operands[0];
            }
            if (get(*sub).kind == K::Binary && !extended && !offset && !subtract)
                return field(id, base, bytes, *sub, displacement);
            const auto iv = std::ranges::find(inductions, *sub, &Induction::phi);
            if (iv == inductions.end()) {
                if (!native() || !trips || search() || !store || !folds.empty() || store_arm ||
                    v.kind == K::PointerStore || bytes * 8 > bits || conversion || invariant(original) ||
                    !subscript(original)) return false;
                streams.push_back({id, base, v.memory_alignment ? v.memory_alignment : bytes, 0, bytes, {}});
                streams.back().subscript = original;
                return true;
            }
            if (iv->pointer || (countdown && *sub == index)) return false;
            const auto width = integer_bits(m, get(*sub).type);
            if (width != integer_bits(m, input.type) || width <= 1) return false;
            const auto max = mask(width - sign);
            first = constant(iv->start) ? get(iv->start).integer : 0;
            if (!constant(iv->start)) {
                // Sign-extend the starting subscript only once. Every
                // original increment must be a nonwrapping signed +1.
                const auto next = incoming_from(get(iv->phi), latch);
                const bool full = scatter_index && !extended && width == m.address_bits;
                if ((!sign && !full) || !next || get(*next).kind != K::Binary || options.wrapv ||
                    narrow_sum || displacement || offset || !hir::is_signed_integer(m, get(iv->phi).type) ||
                    get(*next).type != get(iv->phi).type ||
                    (iv->stride && (!constant(*iv->stride) || get(*iv->stride).integer != 1))) return false;
                offset = Offset{{{iv->start, false}}, input.type};
                if (sign) offset->extension = ext.cast;
            } else if (iv->stride) return false;
            else if (narrow_sum) {
                // The sum has to grow by one with every pass. A signed one
                // that may not overflow does; another is tested once.
                if (offset || width >= m.address_bits) return false;
                offset = Offset{sum->terms, input.type, (first + sum->constant) & mask(width), ext.cast};
                first = 0;
                const bool tested = !sign || options.wrapv || !hir::is_signed_integer(m, input.type);
                if (tested && std::ranges::none_of(wraps, [&](unsigned i) { return streams[i].offset == offset; }))
                    wraps.push_back(static_cast<unsigned>(streams.size()));
            } else {
                if (first > max || displacement > (subtract ? first : max - first)) return false;
                first = subtract ? first - displacement : first + displacement;
                // Keep every original-width subscript within a single linear
                // interval, including the boundary of any sign extension.
                if (width < m.address_bits) safe_trips = std::min(safe_trips, max - first + 1);
            }
            first = (first + moved) & mask(m.address_bits);
        }
        if (!offset && first > mask(m.address_bits - 1) / bytes) return false;
        if (bytes != bits / 8 && store)
            safe_trips = std::min(safe_trips, mask(m.address_bits) / std::max(bytes, bits / 8));
        if (conversion) safe_trips = std::min(safe_trips, mask(m.address_bits) / 4);
        streams.push_back({id, base, v.memory_alignment ? v.memory_alignment : bytes, first, bytes, conversion, offset});
        return true;
    }

    // A mask or a bitwise expression of promoted lanes can have
    // known zero upper bits even without a final extension.
    bool unsigned_lanes(const ManagedValue& v, unsigned width) const {
        const auto fits = [&](ValueId x) { return known_leading_zeros(f, m, x) >= width - bits; };
        const auto a = v.operands[0], b = v.operands[1];
        if (!fits(b)) return false;
        if (fits(a)) return true;
        // The range test unsigned(x - first) <= last - first also
        // works in the narrow domain if the interval does not wrap.
        // For x below first the narrow difference still exceeds the span.
        const auto& delta = get(view(a, width));
        if (!constant(b) || v.binary < B::UnsignedLess || delta.kind != K::Binary ||
            (delta.binary != B::Subtract && delta.binary != B::Add) ||
            !constant(delta.operands[1]) || !fits(delta.operands[0])) return false;
        const auto k = get(delta.operands[1]).integer;
        const auto first = (delta.binary == B::Add ? -k : k) & mask(width);
        return first <= mask(bits) - (get(b).integer & mask(bits));
    }

    // Compare in the original domain. A promoted comparison can use
    // narrower lanes only when both extensions preserve the same order.
    bool condition(ValueId id) {
        if (seen.contains(id.value)) return true;
        const auto& v = get(id);
        if (!inside(id)) return false;
        if (search() && v.kind == K::Unary && v.unary == UnaryOperation::IsZero) {
            const auto arg = v.operands[0];
            if (fp || integer_bits(m, get(arg).type) != bits || !value(arg)) return false;
            seen.insert(id.value);
            recipes.push_back({RecipeKind::Compare, id, O::Compare, false, B::Equal});
            return true;
        }
        if (v.kind != K::Binary) return false;
        const auto left = v.operands[0], right = v.operands[1];
        if (v.binary == B::BitAnd || v.binary == B::BitOr) {
            if (!condition(left) || !condition(right)) return false;
            seen.insert(id.value);
            recipes.push_back({RecipeKind::Logic, id, v.binary == B::BitAnd ? O::BitAnd : O::BitOr});
            return true;
        }
        if (!is_comparison(v.binary)) return false;
        auto predicate = v.binary;
        if (!fp && index_bits > bits && (left == index || right == index) &&
            (predicate == B::Equal || predicate == B::NotEqual || predicate >= B::UnsignedLess) &&
            constant(initial) && trips && *trips <= mask(bits) && get(initial).integer <= mask(bits) - *trips &&
            invariant(left == index ? right : left)) {
            // Every index is strictly below the lane maximum. Clamping
            // the invariant to that maximum preserves equality and order.
            if (!value(index)) return false;
            seen.insert(id.value);
            recipes.push_back({RecipeKind::IndexTest, id, O::Compare, false, predicate});
            return true;
        }
        const auto width = width_of(get(left).type);
        if (width != width_of(get(right).type) || width < bits) return false;
        if (width != bits) {
            const auto& a = get(left);
            const auto& b = get(right);
            const auto extends = [&](const ManagedValue& x) {
                return x.kind == K::Cast && (x.cast == C::SignExtend || x.cast == C::ZeroExtend) &&
                    width_of(get(x.operands.front()).type) == bits;
            };
            // A constant in the range of the lanes extends from them too.
            const auto literal = [&] {
                const auto x = b.integer & mask(width), low = x & mask(bits);
                const bool negative = a.cast == C::SignExtend && low >> (bits - 1);
                return constant(right) && x == (negative ? low | (mask(width) & ~mask(bits)) : low);
            };
            if (fp) return false;
            const bool extended = extends(a) && (extends(b) ? a.cast == b.cast : literal());
            if (!extended && (!search() || !unsigned_lanes(v, width))) return false;
            if (!extended || a.cast == C::ZeroExtend) {
                switch (predicate) {
                case B::SignedLess: predicate = B::UnsignedLess; break;
                case B::SignedLessEqual: predicate = B::UnsignedLessEqual; break;
                case B::SignedGreater: predicate = B::UnsignedGreater; break;
                case B::SignedGreaterEqual: predicate = B::UnsignedGreaterEqual; break;
                default: break;
                }
            }
        }
        if (!value(left) || !value(right)) return false;
        seen.insert(id.value);
        recipes.push_back({RecipeKind::Compare, id, O::Compare, false, predicate});
        return true;
    }

    // Both the extension and the precision of the intermediate matter:
    // an average that wrapped before shifting is not a rounded mean.
    std::optional<Pair> pair(ValueId id) const {
        // The text dumpers do not lower target-selected intrinsics.
        if (options.emit != EmitKind::Assembly && options.emit != EmitKind::Object &&
            options.emit != EmitKind::Link) return {};
        if (fp || bits > 32) return {};
        const auto& root = get(id);
        const auto extended = [&](ValueId input, C extension) -> std::optional<ValueId> {
            const auto& cast = get(input);
            if (cast.kind != K::Cast || cast.cast != extension ||
                width_of(get(cast.operands[0]).type) != bits) return {};
            return cast.operands[0];
        };
        const auto operands = [&](const ManagedValue& expr, B binary, O op,
                                  C extension) -> std::optional<Pair> {
            if (expr.kind != K::Binary || expr.binary != binary) return {};
            const auto a = extended(expr.operands[0], extension);
            const auto b = extended(expr.operands[1], extension);
            if (!a || !b) return {};
            return Pair{op, *a, *b};
        };
        const auto literal = [&](ValueId input, std::uint64_t k) {
            return constant(input) && get(input).integer == k;
        };
        const auto width = width_of(root.type);
        if (width <= bits) return {};
        if (root.kind == K::Binary && width >= 2 * bits && literal(root.operands[1], bits - 1) &&
            (root.binary == B::ShiftRightArithmetic || root.binary == B::ShiftRightLogical))
            return operands(get(root.operands[0]), B::Multiply, O::SignedFractionalMultiply, C::SignExtend);
        if (root.kind == K::Binary && width >= 2 * bits && literal(root.operands[1], bits) &&
            (root.binary == B::ShiftRightArithmetic || root.binary == B::ShiftRightLogical)) {
            const auto& product = get(root.operands[0]);
            if (const auto sign = operands(product, B::Multiply, O::SignedMultiplyHigh, C::SignExtend))
                return sign;
            if (const auto zero = operands(product, B::Multiply, O::UnsignedMultiplyHigh, C::ZeroExtend))
                return zero;
        }
        if (root.kind == K::Binary && literal(root.operands[1], 1) &&
            (root.binary == B::ShiftRightLogical ||
             (root.binary == B::ShiftRightArithmetic && width > bits + 1))) {
            const auto& sum = get(root.operands[0]);
            if (sum.kind != K::Binary || sum.binary != B::Add) return {};
            for (unsigned i = 0; i < 2; ++i) {
                const auto other = sum.operands[1 - i];
                if (literal(sum.operands[i], 1))
                    return operands(get(other), B::Add, O::UnsignedRoundedAverage, C::ZeroExtend);
                const auto left = extended(sum.operands[i], C::ZeroExtend);
                if (!left || get(other).kind != K::Binary || get(other).binary != B::Add) continue;
                const auto& terms = get(other).operands;
                for (unsigned j = 0; j < 2; ++j) {
                    if (!literal(terms[j], 1)) continue;
                    if (const auto right = extended(terms[1 - j], C::ZeroExtend))
                        return Pair{O::UnsignedRoundedAverage, *left, *right};
                }
            }
            return {};
        }
        if (root.kind != K::Select) return {};
        const auto& cmp = get(root.operands[0]);
        if (cmp.kind != K::Binary) return {};
        const auto yes = root.operands[1], no = root.operands[2];
        if (width > bits + 1 &&
            (cmp.binary == B::UnsignedGreater || cmp.binary == B::SignedGreater ||
             cmp.binary == B::UnsignedGreaterEqual || cmp.binary == B::SignedGreaterEqual) &&
            cmp.operands[0] == no && literal(cmp.operands[1], mask(bits)) && literal(yes, mask(bits)))
            return operands(get(no), B::Add, O::UnsignedSaturatingAdd, C::ZeroExtend);

        if (!literal(cmp.operands[1], 0) ||
            (cmp.binary != B::SignedLess && cmp.binary != B::SignedGreaterEqual)) return {};
        const auto delta = cmp.operands[0];
        const auto negative = cmp.binary == B::SignedLess ? yes : no;
        if (delta != (negative == yes ? no : yes) || get(negative).kind != K::Unary ||
            get(negative).unary != UnaryOperation::Negate || get(negative).operands[0] != delta) return {};
        if (const auto a = extended(delta, C::SignExtend))
            return Pair{O::SignedAbsoluteDifference, *a, {}};
        if (const auto diff = operands(get(delta), B::Subtract, O::SignedAbsoluteDifference, C::SignExtend))
            return diff;
        return operands(get(delta), B::Subtract, O::UnsignedAbsoluteDifference, C::ZeroExtend);
    }

    // The clamped arm and the comparison must refer to exactly the
    // same value. Match either order of the two bounds.
    struct Clamp { ValueId input; LaneOp op; };
    // In range, keep the low bits. Out of range, use the sign
    // to choose an endpoint. The unsigned test can be promoted,
    // but it must cover exactly the signed operand of the sign test.
    std::optional<ValueId> guarded_clamp(const ManagedValue& select, unsigned to) const {
        const auto& range = get(select.operands[0]);
        if (range.kind != K::Binary || !constant(range.operands[1]) ||
            get(range.operands[1]).integer != mask(to)) return {};
        const bool high = range.binary == B::UnsignedGreater || range.binary == B::SignedGreater;
        if (!high && range.binary != B::UnsignedLessEqual && range.binary != B::SignedLessEqual) return {};
        auto x = range.operands[0];
        const auto& promoted = get(x);
        if (promoted.kind == K::Cast && promoted.cast == C::ZeroExtend) x = promoted.operands[0];
        else if (range.binary == B::SignedGreater || range.binary == B::SignedLessEqual) return {};
        const auto width = integer_bits(m, get(x).type);
        if (width <= to) return {};
        x = view(x, width);
        auto pass = select.operands[high ? 2 : 1];
        if (get(pass).kind == K::Cast && get(pass).cast == C::Truncate) pass = get(pass).operands[0];
        const auto& limits = get(select.operands[high ? 1 : 2]);
        if (low_bits(pass, width) != x || limits.kind != K::Select) return {};
        const auto& sign = get(limits.operands[0]);
        if (sign.kind != K::Binary || !constant(sign.operands[1]) || get(sign.operands[1]).integer ||
            (sign.binary != B::SignedLess && sign.binary != B::SignedGreaterEqual)) return {};
        auto y = sign.operands[0];
        if (get(y).kind == K::Cast && get(y).cast == C::SignExtend) y = get(y).operands[0];
        if (view(y, width) != x) return {};
        const auto negative = sign.binary == B::SignedLess ? 1U : 2U;
        const auto lo = limits.operands[negative], hi = limits.operands[3 - negative];
        if (!constant(lo) || !constant(hi) || (get(lo).integer & mask(to)) ||
            (get(hi).integer & mask(to)) != mask(to)) return {};
        return x;
    }

    std::optional<Clamp> clamp(ValueId id, unsigned to) const {
        const auto width = width_of(get(id).type);
        if (width <= to || get(id).kind != K::Select) return {};
        const auto limit_arm = [&](ValueId select, bool low, bool sign, std::uint64_t limit,
                               ValueId& tested) -> std::optional<ValueId> {
            const auto& v = get(select);
            if (v.kind != K::Select) return {};
            const auto& cmp = get(v.operands[0]);
            if (cmp.kind != K::Binary || !is_comparison(cmp.binary)) return {};
            auto op = cmp.binary;
            auto x = cmp.operands[0], c = cmp.operands[1];
            if (constant(x)) { std::swap(x, c); op = swapped_comparison(op); }
            if (width_of(get(x).type) != width || !constant(c) ||
                (get(c).integer & mask(width)) != limit) return {};
            const auto less = sign ? B::SignedLess : B::UnsignedLess;
            const auto more = sign ? B::SignedGreater : B::UnsignedGreater;
            const auto le = sign ? B::SignedLessEqual : B::UnsignedLessEqual;
            const auto ge = sign ? B::SignedGreaterEqual : B::UnsignedGreaterEqual;
            if (op != less && op != more && op != le && op != ge) return {};
            const bool yes = (op == less || op == le) == low;
            const auto arm = v.operands[yes ? 1 : 2];
            if (!constant(arm) || (get(arm).integer & mask(width)) != limit) return {};
            tested = x;
            return v.operands[yes ? 2 : 1];
        };
        ValueId a{}, b{};
        if (const auto x = limit_arm(id, false, false, mask(to), a); x && *x == a)
            return Clamp{a, LaneOp::SaturateUnsigned};
        // Promoting a smaller unsigned operand makes the comparison
        // signed, but its input remains nonnegative.
        if (const auto x = limit_arm(id, false, true, mask(to), a); x && *x == a) {
            const auto& cast = get(a);
            if (cast.kind == K::Cast && cast.cast == C::ZeroExtend &&
                width_of(get(cast.operands[0]).type) > to)
                return Clamp{cast.operands[0], LaneOp::SaturateUnsigned};
        }
        for (bool signed_result : {false, true}) {
            const auto lo = signed_result ? mask(width) ^ mask(to - 1) : 0;
            const auto hi = mask(to - signed_result);
            for (bool low : {true, false}) {
                const auto inner = limit_arm(id, low, true, low ? lo : hi, a);
                if (!inner) continue;
                const auto x = limit_arm(*inner, !low, true, low ? hi : lo, b);
                if (!x || *x != b || (a != b && a != *inner)) continue;
                const auto& source = get(b);
                if (source.kind == K::Cast && source.cast == C::SignExtend &&
                    width_of(get(source.operands[0]).type) > to) b = source.operands[0];
                return Clamp{b, signed_result ? LaneOp::SaturateSigned : LaneOp::SaturateSignedToUnsigned};
            }
        }
        return {};
    }

    // Only the stored low bits are demanded. Extension, truncation and
    // modular arithmetic preserve those bits. A right shift, a comparison
    // or an address would observe the discarded high bits.
    bool value(ValueId id, unsigned need = 0) {
        if (!need) need = bits;
        if (!seen.insert(key(id, need)).second) return true;
        if (need != bits) widths |= need;
        if (!define(id, need)) return false;
        recipes.back().width = need;
        return true;
    }

    // Only ordered comparisons with the original value in the false
    // arm pass a NaN through to the conversion. Both bounds must be
    // exact in the source format. A clamp in either order is equivalent.
    struct Bounds { ValueId input; LaneOp narrow; };
    std::optional<Bounds> float_bounds(ValueId id, unsigned need, bool sign) const {
        if (need > 16) return {};
        const auto limit = [&](ValueId select, bool low, int limit_value) -> std::optional<ValueId> {
            const auto& s = get(select);
            if (s.kind != K::Select) return {};
            const auto& cmp = get(s.operands[0]);
            if (cmp.kind != K::Binary) return {};
            const auto k = s.operands[1], x = s.operands[2];
            if (get(k).kind != K::ConstantFloating || !real_width(k)) return {};
            const auto pattern = real_width(k) == 32
                ? std::bit_cast<std::uint32_t>(static_cast<float>(limit_value))
                : std::bit_cast<std::uint64_t>(static_cast<double>(limit_value));
            if (get(k).integer != pattern) return {};
            auto predicate = cmp.binary;
            if (cmp.operands[0] == k && cmp.operands[1] == x) predicate = swapped_comparison(predicate);
            else if (cmp.operands[0] != x || cmp.operands[1] != k) return {};
            if (predicate != (low ? B::SignedLess : B::SignedGreater) &&
                predicate != (low ? B::SignedLessEqual : B::SignedGreaterEqual)) return {};
            return x;
        };
        for (bool negative : {false, true}) {
            if (negative && !sign) continue;
            const int lo = negative ? -(1 << (need - 1)) : 0;
            const int hi = (1 << (need - negative)) - 1;
            for (bool low : {false, true}) {
                const auto inner = limit(id, low, low ? lo : hi);
                if (!inner) continue;
                if (const auto x = limit(*inner, !low, low ? hi : lo))
                    return Bounds{*x, negative ? LaneOp::SaturateSigned : LaneOp::SaturateSignedToUnsigned};
            }
        }
        return {};
    }

    // Use a short input group only when a single extension fills
    // the result register. Any arithmetic on the narrow input will
    // still require a full group in analyze().
    bool quarter_input(unsigned from, unsigned need, bool sign) const {
        if (need != bits || from * 4 != need) return false;
        const auto op = sign ? O::SignExtendQuarterWidth : O::ZeroExtendQuarterWidth;
        const auto limit = preferred_vector_bits(target, options, fp, bits);
        return std::ranges::any_of(target.vector_widths(), [&](const auto& w) {
            return w.bits <= limit && operation_size(op, w.bits, false) != 0;
        });
    }

    bool convert_lanes(const ManagedValue& cast, unsigned need) {
        if (!native() || !allow_conversion()) return false;
        auto input = cast.operands[0];
        const bool to_float = real_width(cast.id) != 0;
        const auto from = to_float ? integer_bits(m, get(input).type) : real_width(input);
        const auto integer = to_float ? from : integer_bits(m, cast.type);
        if (!integer || integer > 32 || !from) return false;
        O op;
        LaneOp resize;
        if (to_float) {
            const bool sign = cast.cast == C::SignedIntegerToFloat;
            // Zero extension into a wider signed lane preserves the
            // value, including the entire range of unsigned bytes.
            op = sign || from < need ? O::SignedLanesToFloat : O::UnsignedLanesToFloat;
            resize = sign ? LaneOp::SignExtendLow : LaneOp::ZeroExtendLow;
        } else {
            const bool sign = cast.cast == C::FloatToSignedInteger;
            const auto bounds = float_bounds(input, need, sign);
            op = sign ? O::SaturatingFloatToSigned : O::SaturatingFloatToUnsigned;
            resize = LaneOp::TruncateLanes;
            const auto saturating = target.vector_operation({op, from, 128, true});
            if (saturating && !saturating->empty()) {
                if (bounds) {
                    input = bounds->input;
                    resize = sign ? bounds->narrow : LaneOp::SaturateUnsigned;
                }
            } else {
                // Scalar and packed truncation can have different
                // indefinite results. Keep both bounds. For a NaN the
                // low 8 or 16 bits of either indefinite value are zero.
                if (!bounds) return false;
                op = O::BoundedFloatToSigned;
                if (bounds->narrow == LaneOp::SaturateSignedToUnsigned)
                    resize = LaneOp::SaturateSignedToUnsigned;
            }
        }
        if (!value(input, from)) return false;
        recipes.push_back({RecipeKind::Convert, cast.id, op, false, {}, {}, input, from, 0, resize});
        return true;
    }

    static bool count_bits(const ManagedValue& v) {
        return v.kind == K::Intrinsic && bit_intrinsic_operation(v.intrinsic) && v.intrinsic != LaneOp::Bswap;
    }

    // The scalar result of a count is u32, but observing the input
    // always needs its full width. Count in that lane, then adapt once
    // for each width actually used (including a wider accumulator).
    bool bit_lanes(const ManagedValue& v, unsigned need) {
        const auto input = v.operands[0];
        const auto from = integer_bits(m, get(input).type);
        if (!native() || (from != 8 && from != 16 && from != 32 && from != 64)) return false;
        if (from != need) {
            if (!value(v.id, from)) return false;
            const auto op = from > need ? LaneOp::TruncateLanes : LaneOp::ZeroExtendLow;
            recipes.push_back({RecipeKind::Resize, v.id, lane_cost(op), false, {}, {}, v.id, from, 0, op});
            return true;
        }
        LaneOp op;
        unsigned shift = 0;
        if (v.kind == K::Binary) {
            if (!constant(v.operands[1])) return false;
            shift = get(v.operands[1]).integer % from;
            op = v.binary == B::RotateLeft ? LaneOp::LaneRotateLeft : LaneOp::LaneRotateRight;
        } else {
            switch (v.intrinsic) {
            case LaneOp::Clz: op = LaneOp::LaneClz; break;
            case LaneOp::Ctz: op = LaneOp::LaneCtz; break;
            case LaneOp::Popcount: op = LaneOp::LanePopcount; break;
            case LaneOp::Bswap: op = LaneOp::LaneBswap; break;
            default: return false;
            }
        }
        if (!value(input, from)) return false;
        if ((v.kind == K::Binary && !shift) || (op == LaneOp::LaneBswap && from == 8))
            recipes.push_back({RecipeKind::View, v.id});
        else
            recipes.push_back({RecipeKind::Bits, v.id, lane_cost(op), false, {}, {}, input, from, shift, op});
        return true;
    }

    bool define(ValueId id, unsigned need) {
        const auto& v = get(id);
        const auto real = real_width(id);
        const auto width = real ? real : integer_bits(m, v.type);
        if (((v.kind == K::Intrinsic && bit_intrinsic_operation(v.intrinsic)) ||
             (v.kind == K::Binary && (v.binary == B::RotateLeft || v.binary == B::RotateRight))) && inside(id))
            return bit_lanes(v, need);
        if (width < need || (real && width != need) || (need != bits && !native())) return false;
        const auto resize = [&](ValueId input, unsigned from, LaneOp op, unsigned shift = 0) {
            if (!native()) return false;
            if (need < bits && from > need) group_bits = std::min(group_bits, need);
            if (!value(input, from)) return false;
            recipes.push_back({RecipeKind::Resize, id, lane_cost(op), false, {}, {}, input, from, shift, op});
            return true;
        };
        // A preheader conversion is already scalar. Broadcast its
        // result without introducing another lane width into the loop.
        const bool to_float = v.kind == K::Cast &&
            (v.cast == C::SignedIntegerToFloat || v.cast == C::UnsignedIntegerToFloat);
        const bool from_float = v.kind == K::Cast &&
            (v.cast == C::FloatToSignedInteger || v.cast == C::FloatToUnsignedInteger);
        if ((to_float || from_float || (search() && width == need && !real)) && !inside(id)) {
            recipes.push_back({RecipeKind::Uniform, id});
            return true;
        }
        if (fp && to_float && converting(v, true)) {
            const auto& read = get(v.operands[0]);
            if (!inside(read.id) || (read.kind != K::PointerLoad && read.kind != K::IndexedLoad) ||
                !seen.insert(read.id.value).second) return false;
            conversions.emplace(read.id.value, id);
            recipes.push_back({RecipeKind::Read, id});
            return true;
        }
        if (to_float || from_float) return convert_lanes(v, need);
        if (need == bits && integer_flag(v)) {
            if (!condition(v.operands[0])) return false;
            recipes.push_back({RecipeKind::Flag, id, O::BitAnd});
            return true;
        }
        if (!real && v.kind == K::Cast && (v.cast == C::ZeroExtend || v.cast == C::SignExtend)) {
            const auto input = v.operands[0];
            const auto from = integer_bits(m, get(input).type);
            if (!from) return false;
            if (from < need) {
                // Keep low bytes in their original lanes when the next
                // operation immediately needs a wider unsigned value.
                const auto& narrowed = get(input);
                if (need > bits && v.cast == C::ZeroExtend && narrowed.kind == K::Cast &&
                    narrowed.cast == C::Truncate && inside(input) &&
                    integer_bits(m, get(narrowed.operands[0]).type) == need &&
                    std::ranges::all_of(uses.uses(input), [&](const ValueUse& use) {
                        return use.user && get(*use.user).kind == K::Cast && get(*use.user).cast == C::ZeroExtend;
                    })) {
                    const auto source = narrowed.operands[0];
                    if (!value(source, need)) return false;
                    recipes.push_back({RecipeKind::Mask, id, O::BitAnd, false, {}, {}, source, need, from});
                    return true;
                }
                if (count_bits(get(input)) && inside(input)) {
                    if (!value(input, need)) return false;
                    recipes.push_back({RecipeKind::View, id});
                    return true;
                }
                // A half load needs an extension at some available
                // vector width. Otherwise start with a full register
                // and extend each half independently.
                const auto op = v.cast == C::SignExtend ? O::SignExtendHalfWidth : O::ZeroExtendHalfWidth;
                if ((from * 2 < bits && !quarter_input(from, need, v.cast == C::SignExtend)) ||
                    (from * 2 == bits &&
                    std::ranges::none_of(target.vector_widths(), [&](const auto& w) {
                        return operation_size(op, w.bits, false) != 0;
                    }))) group_bits = std::min(group_bits, from);
                return resize(input, from, v.cast == C::SignExtend ? LaneOp::SignExtendLow : LaneOp::ZeroExtendLow);
            }
        }
        // Strip views before broadcasting. The same bound can appear
        // with and without qualifiers in a comparison and its select.
        if (v.kind == K::Cast && real_width(v.operands[0]) == real &&
            (real || integer_bits(m, get(v.operands[0]).type) >= need) &&
            (v.cast == C::Truncate || v.cast == C::Reinterpret ||
             v.cast == C::ZeroExtend || v.cast == C::SignExtend)) {
            if (!value(v.operands[0], need)) return false;
            recipes.push_back({RecipeKind::View, id});
            return true;
        }
        if (need == bits && !fp && v.kind == K::Phi && inside(id) && !(id == index && countdown)) {
            const auto iv = std::ranges::find(inductions, id, &Induction::phi);
            if (iv == inductions.end() || iv->pointer) return false;
            sequences.push_back({id, iv->start, iv->stride, false});
            recipes.push_back({RecipeKind::Induction, id, O::Add});
            return true;
        }
        if (need == bits && !fp && !real && !pointer_end && !countdown && v.kind == K::Binary &&
            v.binary == B::Multiply && (v.operands[0] == index || v.operands[1] == index)) {
            const auto scale = v.operands[v.operands[0] == index];
            if (invariant(scale)) {
                sequences.push_back({id, initial, scale, true});
                recipes.push_back({RecipeKind::Induction, id, O::Add});
                return true;
            }
        }
        if (invariant(id)) {
            recipes.push_back({RecipeKind::Uniform, id});
            return true;
        }
        if (v.kind == K::PointerLoad || v.kind == K::IndexedLoad) {
            if (width != need) return resize(id, width, LaneOp::TruncateLanes);
            recipes.push_back({RecipeKind::Read, id});
            return true;
        }
        if (const auto match = !real && need == bits ? pair(id) : std::nullopt) {
            if (!value(match->left) || (match->right && !value(*match->right))) return false;
            recipes.push_back({RecipeKind::Pair, id, match->operation, false, {}, match});
            return true;
        }
        if (v.kind == K::Select) {
            if (real && (!fp || need != bits)) {
                const auto& cmp = get(v.operands[0]);
                if (cmp.kind != K::Binary || !is_comparison(cmp.binary) ||
                    real_width(cmp.operands[0]) != need || real_width(cmp.operands[1]) != need) return false;
                if (seen.insert(key(cmp.id, need)).second) {
                    if (!value(cmp.operands[0], need) || !value(cmp.operands[1], need)) return false;
                    Recipe predicate{RecipeKind::Compare, cmp.id, O::Compare, false, cmp.binary};
                    predicate.width = need;
                    recipes.push_back(predicate);
                }
                if (!value(v.operands[1], need) || !value(v.operands[2], need)) return false;
                recipes.push_back({RecipeKind::Select, id, O::Select});
                return true;
            }
            if (!fp && need <= 32 && native()) {
                if (const auto x = guarded_clamp(v, need))
                    return resize(*x, width_of(get(*x).type), LaneOp::SaturateSignedToUnsigned);
            }
            if (!fp && width > need) {
                if (const auto clipped = clamp(id, need))
                    return resize(clipped->input, width_of(get(clipped->input).type), clipped->op);
            }
            if (need != bits) return false;
            if (fp && bits == 32) {
                const auto sign = floating_sign_test(f, get(v.operands[0]), options.fast_math);
                const auto code = target.vector_operation({O::SelectNonnegative, bits, 64, true});
                if (sign && code && !code->empty()) {
                    if (!value(sign->left) || (sign->subtract && !value(*sign->subtract)) ||
                        !value(v.operands[1]) || !value(v.operands[2])) return false;
                    recipes.push_back({RecipeKind::SignSelect, id, O::SelectNonnegative});
                    return true;
                }
            }
            if (!condition(v.operands[0]) || !value(v.operands[1]) || !value(v.operands[2]))
                return false;
            recipes.push_back({RecipeKind::Select, id, O::Select});
            return true;
        }
        if (v.kind == K::Unary && v.unary != UnaryOperation::IsZero) {
            if (!value(v.operands[0], need)) return false;
            const auto op = v.unary == UnaryOperation::Negate && !fp ? O::Subtract : O::BitXor;
            recipes.push_back({RecipeKind::Unary, id, op});
            return true;
        }
        if (v.kind != K::Binary) return false;
        O op;
        switch (v.binary) {
        case B::Add: op = O::Add; break;
        case B::Subtract: op = O::Subtract; break;
        case B::Multiply: op = O::Multiply; break;
        case B::UnsignedDivide: {
            if (fp || !native() || !options.div_by_constant || width != need || !constant(v.operands[1])) return false;
            const auto reciprocal = lane_reciprocal(get(v.operands[1]).integer & mask(width), width);
            if (!reciprocal || !value(v.operands[0], need)) return false;
            recipes.push_back({RecipeKind::Quotient, id, O::UnsignedMultiplyHigh, false, {}, {},
                               v.operands[0], width, reciprocal->shift, LaneOp::UnsignedMultiplyHigh,
                               reciprocal->multiplier});
            return true;
        }
        case B::SignedDivide:
            if (!real) return false;
            op = O::Divide;
            break;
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
        // Bits discarded at the top of a promoted left shift never
        // flow back into the stored lane. Right shifts can read them.
        if (shift) {
            // A product of narrow unsigned inputs can fit entirely in
            // the demanded lane. Its right shift then needs no wider
            // temporary, even when the source language promotes it.
            const auto fits = [&](const ManagedValue& product) {
                if (product.kind != K::Binary || product.binary != B::Multiply) return false;
                const auto significant = [&](ValueId x) {
                    return width - known_leading_zeros(f, m, x);
                };
                return significant(product.operands[0]) + significant(product.operands[1]) <= need;
            };
            if (width > need && !fp && need > bits && v.binary == B::ShiftRightLogical && constant(rhs) &&
                get(rhs).integer < need && fits(get(v.operands[0]))) {
                if (!value(v.operands[0], need) || !value(rhs, need)) return false;
                recipes.push_back({RecipeKind::Binary, id, op, true});
                return true;
            }
            if (width > need && v.binary != B::ShiftLeft && constant(rhs) && get(rhs).integer &&
                get(rhs).integer <= need && !fp) {
                // Only bits [count, count + need) survive. A carry
                // beyond twice the result width cannot reach them.
                auto x = v.operands[0];
                const auto amount = static_cast<unsigned>(get(rhs).integer);
                const auto& sum = get(x);
                auto kind = LaneOp::ShiftNarrow;
                if (sum.kind == K::Binary && sum.binary == B::Add && constant(sum.operands[1]) &&
                    get(sum.operands[1]).integer == (std::uint64_t{1} << (amount - 1))) {
                    kind = LaneOp::RoundShiftNarrow;
                    x = sum.operands[0];
                }
                return resize(x, need * 2, kind, amount);
            }
            if (constant(rhs) && get(rhs).integer >= need) return false;
            if ((width != need || integer_bits(m, get(rhs).type) != need) &&
                !(v.binary == B::ShiftLeft && constant(rhs))) return false;
        }
        if (!value(v.operands[0], need) || !value(rhs, need)) return false;
        // Keep the explicit extensions in the graph. A long multiply
        // can absorb them only when they have no other use.
        if (!fp && op == O::Multiply && widths && options.machine_combine &&
            options.optimize_for == OptimizationGoal::Speed) {
            const auto& x = get(v.operands[0]);
            const auto& y = get(rhs);
            const auto extends = [&](const ManagedValue& term) {
                if (term.kind != K::Cast || (term.cast != C::SignExtend && term.cast != C::ZeroExtend) ||
                    integer_bits(m, get(term.operands[0]).type) * 2 != need || uses.uses(term.id).size() != 1)
                    return false;
                // A scalar extension can become a mask or a view.
                // Only a packed extension supplies the two halves.
                return std::ranges::any_of(recipes, [&](const Recipe& r) {
                    return r.source == term.id && lane_bits(r) == need && r.kind == RecipeKind::Resize &&
                        (r.lane_op == LaneOp::SignExtendLow || r.lane_op == LaneOp::ZeroExtendLow);
                });
            };
            if (extends(x) && extends(y) && x.cast == y.cast) {
                product_inputs.insert(key(x.id, need));
                product_inputs.insert(key(y.id, need));
            } else if (need > bits && extends(x) && constant(rhs)) {
                // A representable coefficient can be broadcast before
                // extension, so both operands use the same half.
                const auto lo = y.integer & mask(need / 2);
                const auto pattern = x.cast == C::SignExtend && (lo >> (need / 2 - 1))
                    ? lo | (mask(need) ^ mask(need / 2)) : lo;
                const auto code = target.vector_operation({O::WideningMultiplyAdd, need, 128, false});
                if (pattern == (y.integer & mask(need)) && code && !code->empty()) {
                    product_inputs.insert(key(x.id, need));
                }
            }
        }
        recipes.push_back({RecipeKind::Binary, id, op, shift && constant(rhs)});
        return true;
    }

    // Only the copied, restricted writer parameter has this contract.
    // Ambiguous derivations (including pointer merges) still need checks.
    std::optional<unsigned> parameter(ValueId id) const {
        for (;;) {
            const auto& v = get(id);
            const auto& type = m.type(v.type);
            if (type.kind != hir::Type::Kind::Pointer || type.address_space) return {};
            if (v.kind == K::Parameter && !v.parameter_address && !v.parameter_byte_offset &&
                v.parameter_index < m.function(f.source).parameters.size()) return v.parameter_index;
            if (v.kind != K::IndexedAddress && !(v.kind == K::Cast && v.cast == C::Reinterpret))
                return {};
            id = v.operands[0];
        }
    }

    // Only split a load if both halves feed the same extension
    // and nothing else needs the original full-width vector.
    const Recipe* half_read(ValueId id) const {
        if (group_bits != bits || uses.uses(id).size() != 1) return nullptr;
        const auto it = std::ranges::find(streams, id, &Stream::access);
        if (it == streams.end() || it->bytes * 8 != bits || it->reverse || it->subscript ||
            !it->fields.empty() || it->conversion) return nullptr;
        const Recipe* found = nullptr;
        for (const auto& r : recipes) {
            if (r.input != id || r.kind != RecipeKind::Resize) continue;
            if (found || r.from != bits || lane_bits(r) != 2 * bits ||
                (r.lane_op != LaneOp::SignExtendLow && r.lane_op != LaneOp::ZeroExtendLow) ||
                product_inputs.contains(key(r.source, lane_bits(r)))) return nullptr;
            found = &r;
        }
        return found;
    }

    // Each updated stream and each half of the widened computation
    // already supply independent work. Avoid copying all those live
    // values again in the interleaver or the fixed-trip peeler.
    bool split_outputs() const { return widths && !records && updating; }

    bool replaces_body(unsigned step) const {
        return !subscripts.empty() && checks.empty() && wraps.empty() && trips && *trips % step == 0;
    }

    bool gathered(ValueId id) const {
        return !subscripts.empty() && std::ranges::any_of(streams, [&](const auto& stream) {
            return stream.access == id && stream.subscript;
        });
    }

    // Split a conversion into adjacent powers of two. Use the same
    // decomposition for costing and emission. If a narrowing shift
    // is unavailable, expose the bias and shift as ordinary lane ops.
    struct Resize {
        LaneOp op;
        unsigned bits;
        bool bias{}, shift{};
    };
    template<class Apply>
    bool resize_steps(const Recipe& r, unsigned width, Apply apply) const {
        const auto to = lane_bits(r);
        for (auto from = r.from; from != to;) {
            const bool quarter = from * 4 == to && to == group_bits && !gathered(r.input);
            const auto next = quarter ? to : from < to ? from * 2 : from / 2;
            Resize step{r.lane_op, next};
            if (step.op == LaneOp::SaturateSignedToUnsigned && next > to) step.op = LaneOp::SaturateSigned;
            // A scalar narrow cast on a saturating target first
            // converts to a word. Preserve that boundary for f64.
            if (r.kind == RecipeKind::Convert && next == 32 && from == 64 &&
                step.op == LaneOp::TruncateLanes)
                step.op = r.operation == O::SaturatingFloatToSigned ? LaneOp::SaturateSigned : LaneOp::SaturateUnsigned;
            const auto supported = [&](LaneOp op) {
                const auto code = target.vector_operation({lane_cost(op), next, width, false, false, false,
                                                           {}, false, {}, r.shift});
                return code && !code->empty();
            };
            if (step.op == LaneOp::RoundShiftNarrow && !supported(step.op)) {
                step.bias = true;
                step.op = LaneOp::ShiftNarrow;
            }
            if (step.op == LaneOp::ShiftNarrow && !supported(step.op)) {
                step.shift = true;
                step.op = LaneOp::TruncateLanes;
            }
            if (!apply(step)) return false;
            from = next;
        }
        return true;
    }

    bool integer_flag(const ManagedValue& v) const {
        return !fp && v.kind == K::Cast && v.cast == C::ZeroExtend &&
            m.type(get(v.operands[0]).type).kind == hir::Type::Kind::Builtin &&
            m.type(get(v.operands[0]).type).builtin == BuiltinType::Bool;
    }

    // A true comparison lane is all ones. Subtracting its bit
    // pattern counts the event without a select or a splat of one.
    bool counts_mask(const Fold& fold) const {
        return fold.condition && !fold.invert && fold.operation == B::Add &&
               constant(fold.term) && get(fold.term).integer == 1;
    }

    // These expressions need only a sum of partials modulo 2^32.
    // No partial can be observed separately or used by another recipe.
    // An i16 product fits in i32, but two such products need 33
    // bits. Either widen while adding the pair, or repair the one
    // exceptional result of a wrapping pair multiply-add.
    std::optional<Pair> wide_dot(const ManagedValue& term) {
        if (term.cast != C::SignExtend || options.optimize_for != OptimizationGoal::Speed ||
            !options.machine_combine) return {};
        const auto& product = get(view(term.operands[0], 32));
        if (product.kind != K::Binary || product.binary != B::Multiply || width_of(product.type) != 32)
            return {};
        const auto input = [&](ValueId id) -> std::optional<ValueId> {
            const auto& v = get(view(id, 32));
            if (v.kind != K::Cast || v.cast != C::SignExtend) return {};
            const auto& x = get(v.operands[0]);
            if (!inside(x.id) || (x.kind != K::PointerLoad && x.kind != K::IndexedLoad) ||
                width_of(x.type) != 16) return {};
            return x.id;
        };
        const auto a = input(product.operands[0]), b = input(product.operands[1]);
        if (!a || !b) return {};
        if (operation_size(O::SignedPairSum, 128, false)) {
            dot = Dot::PairSum;
        } else {
            const auto cost = target.vector_operation({O::SignedPairProducts, 32, 128, false});
            if (!cost || cost->empty()) return {};
            dot = Dot::Biased;
        }
        return Pair{O::SignedPairProducts, *a, *b};
    }

    std::optional<Pair> partial_sum() {
        // A grouped sum consumes several input elements per lane.
        if (search() || store || folds.size() != 1) return {};
        const auto& fold = folds.front();
        if (fold.operation != B::Add || fp || fold.condition ||
            (options.emit != EmitKind::Assembly && options.emit != EmitKind::Object &&
             options.emit != EmitKind::Link)) return {};
        const auto& term = get(view(fold.term, bits));
        if (term.kind == K::Cast && (term.cast == C::SignExtend || term.cast == C::ZeroExtend)) {
            const auto& read = get(term.operands[0]);
            const auto op = term.cast == C::SignExtend ? O::SignedPairSum : O::UnsignedPairSum;
            if (inside(read.id) && (read.kind == K::PointerLoad || read.kind == K::IndexedLoad) &&
                width_of(read.type) * 2 == bits && operation_size(op, 128, false))
                return Pair{op, read.id, {}};
            if (bits == 64) return wide_dot(term);
        }
        if (bits != 32) return {};
        const auto input = [&](ValueId id, bool word) -> std::optional<ValueId> {
            const auto& v = get(view(id, bits));
            if (v.kind != K::Cast || v.cast != (word ? C::SignExtend : C::ZeroExtend) ||
                width_of(v.type) != bits) return {};
            const auto load = v.operands[0];
            const auto& read = get(load);
            if (!inside(load) || (read.kind != K::PointerLoad && read.kind != K::IndexedLoad) ||
                width_of(read.type) != (word ? 16U : 8U)) return {};
            return load;
        };
        if (const auto load = input(term.id, false)) return Pair{O::ByteSum, *load, {}};
        const auto pair_of = [&](const ManagedValue& v, B binary, O op) -> std::optional<Pair> {
            if (v.kind != K::Binary || v.binary != binary) return {};
            const auto x = input(v.operands[0], op == O::SignedPairProducts);
            const auto y = input(v.operands[1], op == O::SignedPairProducts);
            if (!x || !y) return {};
            return Pair{op, *x, *y};
        };
        if (term.kind == K::Cast && term.cast == C::ZeroExtend)
            return pair_of(get(term.operands[0]), B::Equal, O::EqualByteCount);
        if (term.kind != K::Select)
            return pair_of(term, B::Multiply, O::SignedPairProducts);
        const auto& cmp = get(term.operands[0]);
        if (cmp.kind != K::Binary || (cmp.binary != B::SignedLess && cmp.binary != B::SignedGreaterEqual) ||
            !constant(cmp.operands[1]) || get(cmp.operands[1]).integer) return {};
        const auto diff = cmp.operands[0];
        const auto negative = cmp.binary == B::SignedLess ? 1U : 2U;
        const auto& negated = get(term.operands[negative]);
        if (term.operands[3 - negative] != diff || negated.kind != K::Unary ||
            negated.unary != UnaryOperation::Negate || negated.operands[0] != diff) return {};
        return pair_of(get(diff), B::Subtract, O::ByteDistanceSum);
    }

    // How the lanes of a sequence get their starts i * stride: from a
    // literal, as the product of a packed counter, or as the sum of the
    // stride's multiples selected by the bits of i.
    struct Starts {
        bool product{};
        unsigned instructions{};
    };
    Starts starts(const Progression& seq, unsigned vf) const {
        if (!seq.stride || constant(*seq.stride)) return {};
        const auto sum = 4U * static_cast<unsigned>(std::bit_width(vf - 1));
        const auto code = target.vector_operation({O::Multiply, bits, vf * bits, false});
        if (!code || code->empty() || code->size() + 1 > sum) return {false, sum};
        return {true, static_cast<unsigned>(code->size() + 1)};
    }

    static bool unsigned_order(B op) { return op >= B::UnsignedLess; }
    unsigned operation_size(O op, unsigned width, bool unsigned_order) const {
        const auto code = target.vector_operation({op, bits, width, false, false, false, {}, unsigned_order});
        return code ? static_cast<unsigned>(code->size()) : 0;
    }
    // Whether the target orders unsigned lanes by flipping their signs.
    bool flips(B op, unsigned width) const {
        return !fp && unsigned_order(op) &&
               operation_size(O::Compare, width, true) > operation_size(O::Compare, width, false);
    }
    // An unsigned order against 2^(n-1) only asks for the sign.
    std::optional<B> sign_test(const Recipe& r) const {
        if (fp || r.kind != RecipeKind::Compare || get(r.source).kind != K::Binary) return {};
        const auto limit = get(r.source).operands[1];
        if (real_width(limit) || !constant(limit)) return {};
        const auto sign = std::uint64_t{1} << (bits - 1);
        const auto x = get(limit).integer & mask(bits);
        if ((r.predicate == B::UnsignedLess && x == sign) ||
            (r.predicate == B::UnsignedLessEqual && x == sign - 1)) return B::SignedGreaterEqual;
        if ((r.predicate == B::UnsignedGreaterEqual && x == sign) ||
            (r.predicate == B::UnsignedGreater && x == sign - 1)) return B::SignedLess;
        return {};
    }
    bool same_lane(ValueId a, ValueId b) const {
        const auto strip = [&](ValueId id) {
            while (get(id).kind == K::Cast && width_of(get(get(id).operands[0]).type) >= bits) id = get(id).operands[0];
            return id;
        };
        a = strip(a), b = strip(b);
        return a == b || (constant(a) && constant(b) && !((get(a).integer ^ get(b).integer) & mask(bits)));
    }
    // Whether the only use of a comparison selects one of its operands,
    // and the target has that minimum or maximum.
    bool extremum(const Recipe& r, unsigned width) const {
        const auto readers = uses.uses(r.source);
        if (fp || r.kind != RecipeKind::Compare || real_width(get(r.source).operands[0]) ||
            r.predicate < B::SignedLess || readers.size() != 1 ||
            !readers[0].user || get(*readers[0].user).kind != K::Select || readers[0].index ||
            !operation_size(O::Extremum, width, unsigned_order(r.predicate))) return false;
        const auto& inputs = get(r.source).operands;
        const auto& arms = get(*readers[0].user).operands;
        return (same_lane(arms[1], inputs[0]) && same_lane(arms[2], inputs[1])) ||
               (same_lane(arms[1], inputs[1]) && same_lane(arms[2], inputs[0]));
    }
    const Recipe* comparison(ValueId id) const {
        const auto it = std::ranges::find(recipes, id, &Recipe::source);
        return it == recipes.end() ? nullptr : &*it;
    }

    // Only a previous complete traversal with no intervening call or
    // synchronization proves that a pointer range can be read. Its
    // test, start, bound and strides must cover this exact range.
    bool traversed(const Stream& input, std::span<const CanonicalLoop> loops) const {
        if (sentinel || pointer_end || countdown || lead || input.first || input.offset ||
            !constant(initial) || get(initial).integer) return false;
        auto at = loop.preheader;
        for (unsigned depth = 0; depth != 4; ++depth) {
            const auto& block = f.blocks[at.value];
            if (block.predecessors.size() != 1) return false;
            for (auto id : block.values) {
                const auto& v = get(id);
                if (v.is_volatile_access || v.effect_input || v.effect_output) return false;
            }
            const auto head = block.predecessors.front();
            const auto& term = f.blocks[head.value].terminator;
            if (term.kind == TerminatorKind::Branch) {
                at = head;
                continue;
            }
            if (term.kind != TerminatorKind::ConditionalBranch || term.successors[1] != at) return false;
            const auto prev = std::ranges::find(loops, head, &CanonicalLoop::header);
            if (prev == loops.end() || prev->header == loop.header) return false;
            Map walk{f, m, target, options, *prev, uses};
            if (!walk.shape() || walk.search() || walk.store_arm || walk.lead || walk.test != test ||
                walk.pointer_end || walk.countdown || walk.index_bits != index_bits ||
                !constant(walk.initial) || get(walk.initial).integer ||
                (bound != walk.bound && !(trips && walk.trips && *trips <= *walk.trips))) return false;
            bool read = false;
            for (auto block_id : prev->blocks) {
                for (auto id : f.blocks[block_id].values) {
                    const auto& v = get(id);
                    if (v.is_volatile_access || v.kind == K::Atomic || v.kind == K::Call ||
                        ((v.effect_input || v.effect_output) && !load(v) && v.kind != K::PointerStore)) return false;
                    if (block_id != walk.body.value || !load(v)) continue;
                    if (!walk.stream(id) || walk.records || walk.streams.empty()) return false;
                    const auto& s = walk.streams.back();
                    if (s.base == input.base && !s.first && !s.offset && !s.reverse && s.bytes == input.bytes)
                        read = true;
                }
            }
            return read && walk.safe_trips >= upper;
        }
        return false;
    }

    // An exit returning the index needs neither the scalar test nor
    // a replay of the group. Follow trivial forwarding blocks, including
    // the value selected by the exit edge at a shared return.
    std::optional<BlockId> index_exit() const {
        if (replay() || countdown || pointer_end || inductions.size() != 1 ||
            !constant(initial) || get(initial).integer || !index_bits || exits.size() != 1) return {};
        auto from = exits[0].block;
        auto to = f.blocks[from.value].terminator.successors[!exits[0].stop_on_true];
        auto result_id = index;
        for (unsigned depth = 0; depth != 4; ++depth) {
            const auto& block = f.blocks[to.value];
            const auto& term = block.terminator;
            if (term.effect != block.effect || term.in_memory || term.naked_must_tail) return {};
            for (auto id : block.values) {
                const auto& v = get(id);
                // Word expansion leaves unused constants from the high
                // half of a zero-extended index until the next DCE.
                if (v.kind == K::ConstantInteger && !v.rare->patch_sink) continue;
                if (v.kind == K::Phi) {
                    if (incoming_from(v, from) == result_id) result_id = id;
                } else if (v.kind == K::Cast && v.operands[0] == result_id &&
                           (v.cast == C::Reinterpret || v.cast == C::ZeroExtend) &&
                           integer_bits(m, v.type) >= index_bits) result_id = id;
                else return {};
            }
            if (term.kind == TerminatorKind::Return && term.value == result_id) return to;
            if (term.kind != TerminatorKind::Branch) return {};
            from = to;
            to = term.successors[0];
        }
        return {};
    }

    // Without a readable range the only eligible group tests lanes
    // in order, branching before each next load. Never reread a hit.
    bool ordered_tests() const {
        // Without a count there is no bound check to amortize.
        if (!returns_index || sentinel || lead || !options.unroll_loops) return false;
        if (uses.definition_block(exits.front().predicate) != body) return false;
        for (auto id : f.blocks[body.value].values)
            for (auto operand : get(id).operands)
                if (inside(operand) && operand != index && uses.definition_block(operand) != body) return false;
        return true;
    }

    bool readable(std::span<const CanonicalLoop> loops) {
        if (outputs > 1 || streams.size() == outputs || widths || records || !wraps.empty() ||
            !sequences.empty() || !conversions.empty() || (fp && !allow_conversion())) return false;
        // The bit-width bound can exceed the exact trip count. A
        // readable suffix never grants extra iterations or stores.
        if (trips) upper = std::min(upper, *trips);
        returns_index = index_exit();
        const auto sequential_only = [&] {
            guarded.clear();
            ordered_only = ordered_tests();
            return ordered_only;
        };
        for (unsigned j = outputs; j < streams.size(); ++j) {
            const auto& s = streams[j];
            if (s.offset || s.bytes != bits / 8 || s.reverse) return false;
            const auto& p = m.type(get(s.base).type);
            if (p.address_space || !p.pointee || m.type(*p.pointee).is_volatile ||
                m.type(*p.pointee).is_atomic || m.type(get(s.access).type).is_atomic) return false;
            const auto elements = readable_extent(f, m, target.target(), s.base, s.alignment) / s.bytes;
            if (elements > s.first) {
                extent = std::min(extent, elements - s.first);
                continue;
            }
            if (traversed(s, loops)) continue;
            // Only an unconditional read of lane zero licenses a fetch
            // within its protection unit. A later short-circuit operand
            // or a load in the update arm may never be accessed at all.
            if (std::ranges::any_of(guarded, [&](unsigned i) {
                    return streams[i].base == s.base && streams[i].first == s.first;
                })) continue;
            if (s.alignment < s.bytes || guarded.size() == 2) return sequential_only();
            if (uses.definition_block(s.access) != exits.front().block) {
                // A scalar word plan can keep the second test behind
                // the first. Never speculate its first active read.
                // A target can register a mask operation even when
                // this CPU has no vector registers.
                if ((target.target().cost_model.packed_mask_bits && !target.vector_widths().empty()) ||
                    exits.size() != 2 || streams.size() != 2 || j != 1 ||
                    uses.definition_block(s.access) != exits[1].block) return sequential_only();
                deferred_read = true;
            }
            guarded.push_back(j);
        }
        upper = std::min(upper, extent);
        lower = std::min(lower, upper);
        if (sentinel || trips) trips = upper;
        return upper >= 2;
    }

    bool analyze(std::optional<AccessAnalysis>& analysis, std::span<const CanonicalLoop> loops = {}) {
        if (!shape()) return false;
        // With a known bound the minimum length and group count
        // need no run-time tests. Leave variable counts and sentinel
        // searches to the more expensive plan or an explicit request.
        if (search() && !options.expensive_optimizations && (sentinel || !trips)) {
            const auto* mode = find_resolved_option(options, "f.tree-early-exit-vectorize");
            if (!mode || mode->origin == OptionOrigin::Preset) return false;
        }
        for (auto exit : exits)
            if (!condition(exit.predicate)) return false;
        if (previous) {
            // Build the update before making the carried value available.
            // A cycle through a cast or an intermediate term is not a slide.
            if (!store || joined || !folds.empty() || !native() ||
                get(previous->phi).type != lane_type() ||
                !value(previous->update) || !seen.insert(previous->phi.value).second) return false;
            recipes.push_back({RecipeKind::Previous, previous->phi});
        }
        if (store && !joined && !value(result)) return false;
        for (auto id : writes)
            if (id != store && !value(get(id).operands[1])) return false;
        if (store_condition && (!condition(*store_condition) || !conversions.empty())) return false;
        if (const auto sum = partial_sum()) {
            partial = true;
            inputs_per_lane = bits / width_of(get(sum->left).type);
            const auto add_input = [&](ValueId id) {
                if (seen.insert(id.value).second) recipes.push_back({RecipeKind::Read, id});
                widths |= width_of(get(id).type);
            };
            add_input(sum->left);
            if (sum->right) add_input(*sum->right);
            recipes.push_back({RecipeKind::Pair, folds.front().term, sum->operation, false, {}, sum});
        } else {
            for (auto& fold : folds) {
                // OR and XOR distribute over taking the low bit. Keep
                // full masks through both packed loops and normalize
                // once, before combining with an arbitrary scalar seed.
                const auto& term = get(fold.term);
                if ((fold.operation == B::BitOr || fold.operation == B::BitXor) &&
                    !fold.condition && integer_flag(term)) {
                    fold.term = term.operands[0];
                    fold.mask_term = true;
                    if (!condition(fold.term)) return false;
                    continue;
                }
                if (!counts_mask(fold) && !value(fold.term)) return false;
                if (fold.condition && !condition(*fold.condition)) return false;
            }
        }
        unsigned written = 0;
        // Only unconditional loads may be widened. Check the guarded
        // arm too, including all effects and values that could trap.
        const auto check = [&](BlockId block) {
            for (const auto id : f.blocks[block.value].values) {
                const auto& v = get(id);
                if (v.rare->patch_sink || v.is_volatile_access ||
                    traps_where_speculated(v, f, m, options.floating_environment)) return false;
                if (v.kind == K::Phi) {
                    if (block != loop.header) return false;
                    continue;
                }
                if (v.kind == K::PointerStore) {
                    if (std::ranges::find(writes, id) == writes.end()) return false;
                    ++written;
                } else if (v.kind == K::PointerLoad || v.kind == K::IndexedLoad) {
                    if (id == scatter_index) {
                        if (block != body || written) return false;
                        continue;
                    }
                    const auto read_bits = partial || conversions.contains(id.value) ? bits :
                        real_width(id) ? real_width(id) : integer_bits(m, v.type);
                    if ((!search() && block != body) || (written && !records && writes.size() < 2) ||
                        !seen.contains(key(id, read_bits)) || !stream(id))
                        return false;
                    if (written && !records) {
                        if (streams.back().access != id || !updating) return false;
                        streams.back().prior_writes = written;
                    }
                } else if (v.effect_input || v.effect_output ||
                           !(invariant(id) || v.kind == K::Unary || v.kind == K::Binary ||
                             (v.kind == K::Intrinsic && bit_intrinsic_operation(v.intrinsic)) ||
                             v.kind == K::Cast || v.kind == K::Select || v.kind == K::IndexedAddress)) return false;
                if (!search() && std::ranges::any_of(uses.uses(id), [&](const ValueUse& use) {
                        return !loop.blocks.contains(use.block.value);
                    })) return false;
            }
            return true;
        };
        if (!check(loop.header)) return false;
        if (search()) {
            for (auto exit : exits)
                if (exit.block != loop.header && !check(exit.block)) return false;
            if (update_arm && !check(*update_arm)) return false;
            if (!check(latch) || !readable(loops)) return false;
        } else {
            if (!check(body) || (store_arm && !check(*store_arm)) || (latch != body && !check(latch))) return false;
        }

        // A gather already fills the low lanes of a full register.
        // Its successive low extensions need no short memory form.
        // Decide this only after stream() has classified each read.
        if (widths)
            for (const auto& r : recipes)
                if (r.kind == RecipeKind::Convert && r.from < lane_bits(r) && real_width(r.source) &&
                    !gathered(r.input) && !quarter_input(r.from, lane_bits(r), r.lane_op == LaneOp::SignExtendLow))
                    group_bits = std::min(group_bits, r.from);
        // A single extension can read a half register. Arithmetic and
        // splats below the output width need a complete register group.
        if (!partial && widths)
            for (const auto& r : recipes)
                if (r.kind != RecipeKind::Read && r.kind != RecipeKind::View)
                    group_bits = std::min(group_bits, lane_bits(r));
        if (group_bits != bits) {
            if (partial || !sequences.empty() || store_condition || writes.size() > 1 ||
                std::ranges::any_of(recipes, [](const Recipe& r) {
                    return r.pair || r.kind >= RecipeKind::Compare;
                }) ||
                std::ranges::any_of(folds, [](const Fold& fold) { return fold.condition || fold.ordered; }))
                return false;
            inputs_per_lane = bits / group_bits;
        }
        if (records && std::ranges::any_of(streams, [&](const Stream& s) {
                return s.bytes * 8 != bits && (s.reverse || !s.fields.empty());
            })) return false;
        if (!subscripts.empty() && (records || group_bits != bits || !conversions.empty() ||
            !sequences.empty() || partial)) return false;
        if (scatter_index && (previous || streams.size() < 2 ||
            std::ranges::any_of(std::span(streams).subspan(1), [](const Stream& s) { return s.subscript.has_value(); })))
            return false;
        if (previous && (widths || !subscripts.empty() || !conversions.empty())) return false;
        if (records && !plan_records()) return false;
        if (outputs > 1 && !records) {
            if (search()) return false;
            for (auto id : writes)
                if (get(get(id).operands[1]).type != get(result).type) return false;
        }
        // Only flow dependences can be reversed by issuing all reads
        // before the store. Forget loop-varying offsets before asking
        // about storage identity or effective types.
        if (lower > safe_trips || (trips && *trips > safe_trips)) return false;
        if (upper <= safe_trips) safe_trips = UINT64_MAX;
        upper = std::min(upper, safe_trips);
        if (!store) return !streams.empty() || !sequences.empty();
        if (!analysis) analysis.emplace(f, m, target.target());
        const auto& access = *analysis;
        // Start at the invariant base, even for an advancing pointer.
        // Compare storage with all subscripts zero. Going through access()
        // keeps ownership and escape facts, e.g. when a helper returns a
        // view of the destination.
        const auto memory = [&](const Stream& s) {
            auto op = get(s.access);
            op.operands[0] = s.base;
            auto a = access.access(op, [](ValueId) { return 0; });
            if (!a) return a;
            a->size = s.bytes;
            a->record_offset.reset();
            if (!options.strict_aliasing) {
                a->type_classes = 0;
                a->sharing = nullptr;
            }
            return a;
        };
        for (unsigned w = 0; w < outputs; ++w) {
            const auto& out = streams[w];
            const auto dst = memory(out);
            if (!dst) return false;
            const auto to = access.decompose(out.base);
            if (scatter_index) {
                const auto& addr = get(get(*scatter_index).operands[0]);
                if (to.base != MemoryAddress::Base::Slot ||
                    access.decompose(addr.operands[0]).base != MemoryAddress::Base::Object) return false;
            }
            const auto root = parameter(out.base);
            const bool restricted = root && m.type(m.function(f.source).parameters[*root].type).is_restrict;
            for (unsigned i = w + 1; i < streams.size(); ++i) {
                const auto& read = streams[i];
                const auto from = access.decompose(read.base);
                if (restricted) {
                    const auto other = parameter(read.base);
                    if (other && other != root) continue;
                }
                const auto src = memory(read);
                if (!src) return false;
                // Bringing a later load ahead of this write also
                // reverses the order within one iteration. Require
                // disjoint storage, not just a safe forward distance.
                if (out.subscript || w < read.prior_writes) {
                    if ((to.base == from.base && to.id == from.id) || access.may_alias(*dst, *src)) return false;
                    continue;
                }
                // Neither a gather nor two writes can use the
                // forward-distance test for a unit-stride read.
                if (read.subscript || (i < outputs && !records)) {
                    if (access.may_alias(*dst, *src)) return false;
                    continue;
                }
                if (!records && out.bytes == read.bytes && to.base == from.base && to.id == from.id &&
                    to.index == from.index && to.scale == from.scale && out.offset == read.offset) {
                    // As in the dynamic test, measure the forward distance
                    // modulo pointer width. A partial element still conflicts.
                    const auto bytes = out.bytes;
                    const auto delta = (static_cast<std::uint64_t>(to.offset) -
                        static_cast<std::uint64_t>(from.offset) + (out.first - read.first) * bytes)
                        & mask(m.address_bits);
                    if (delta) distance = std::min(distance, delta / bytes);
                    continue;
                }
                if (std::ranges::any_of(checks, [&](auto pair) {
                        const auto& s = streams[pair.second];
                        return pair.first == w && s.base == read.base && s.first == read.first &&
                               s.step() == read.step() && s.offset == read.offset;
                    })) continue;
                // Grouping can reverse output dependences as well as
                // reads and writes. Check each pair of output ranges too.
                if (records || access.may_read_written(*dst, *src)) checks.emplace_back(w, i);
            }
        }
        return checks.size() <= resolved_unsigned(options, "f.vector-max-alias-checks");
    }
};

// Until profiles provide an entry count, average short and full vectors
// over a symmetric range with this mean, common to every candidate.
constexpr unsigned expected_trips = 64;
// Weight a failed set of disambiguation checks once in eight entries.
constexpr unsigned success = 7, trials = 8;

// Keep two columns in memory order for products with alternating
// offsets or a second product. Only shuffle within an input row.
struct RowProducts {
    struct Argument {
        unsigned stream{};
        LaneMask mask{};
    };
    std::array<Argument, 4> inputs{};
    LaneMask select{};
    std::optional<std::array<std::uint64_t, 2>> bias{};
    unsigned arguments() const { return bias ? 2 : 4; }
};

struct Shape {
    unsigned vf{}, ic{}, setup{}, work{}, size{};
    unsigned inputs_per_lane{1};
    std::vector<detail::Transpose> layouts{};
    std::shared_ptr<const RowProducts> products{};
    bool halves{};
    unsigned issued{};
    unsigned team{1}; // Copies whose arithmetic is interleaved.
    unsigned lanes() const { return vf * inputs_per_lane; }
    unsigned step() const { return lanes() * ic; }
};

struct WordScan {
    struct Test {
        ValueId left;
        std::optional<ValueId> right;
        bool equal;
    };
    std::vector<Test> tests{};
    std::optional<LaneOp> count{};
    unsigned prefix{};
};

struct Plan {
    Shape main, cleanup;
    unsigned minimum, growth;
    double saving;
    bool mask_prefix{}, test_first{};
    std::optional<WordScan> words{};
};

// Do not duplicate a loop on a path that is explicitly unlikely, or that a
// profile saw taken less than once per eight entries. Static odds are no
// evidence: four early returns would rule out the loop after them.
constexpr unsigned cold_entry_ratio = 8;

bool cold_preheader(const Map& map, const ManagedModule& managed) {
    const auto block = map.loop.preheader;
    if (block == map.f.entry) return false;
    if (rare_blocks(map.f, map.m)[block.value]) return true;
    const auto counts = sample_block_counts(managed, map.f, map.m);
    const auto entries = counts.empty() ? 0 : counts[map.f.entry.value].executions;
    return entries && counts[block.value].executions <= (entries - 1) / cold_entry_ratio;
}

struct Prices {
    const Map& map;
    const Subtarget& target{map.target};
    const CompilerOptions& options{map.options};
    unsigned arithmetic{}, uniforms{}, scalar_tail{}, ordered_slots{}, term_slots{};
    std::uint64_t estimated_limit{UINT64_MAX};
    unsigned stalls{}, term_stalls{}, tie_trips{};
    unsigned constants{};
    const LoopInstructionBudget budget{loop_instruction_budget(target, options)};
    unsigned registers{}, growth{};
    bool exact{};
    std::optional<std::uint64_t> observed{};
    std::optional<Plan> best{};

    unsigned memory(unsigned bytes, unsigned count, bool vector) const {
        unsigned sum = 0;
        const auto lanes = vector ? bytes * 8 / map.bits : 1U;
        sum += count * lanes * static_cast<unsigned>(map.subscripts.size());
        for (const auto& s : map.streams) {
            if (s.subscript) {
                const bool store = map.get(s.access).kind == K::PointerStore;
                const auto cost = target.memory_access_instructions(options, {s.bytes, s.alignment, store});
                if (!cost) return 0;
                sum += count * lanes * (cost + vector + (store && map.scalar_cast));
                continue;
            }
            if (vector && map.store_condition && s.access == map.store) {
                const auto cost = map.operation_size(O::MaskedStore, bytes * 8, false);
                if (cost) sum += count * cost;
                else {
                    // A packed test can still gate individual scalar
                    // stores. Charge for the mask, a test and branch
                    // per lane, and half of the extracts and writes.
                    if (map.bits < 32 || !map.folds.empty() || !map.sequences.empty() ||
                        map.search() || !target.target().cost_model.packed_mask_bits ||
                        map.mask_bits(bytes * 8) != 1) return 0;
                    sum += count * (1 + 3 * lanes);
                }
                continue;
            }
            if (s.conversion) {
                sum += count;
                continue;
            }
            if (!vector && map.joined && s.access == map.joined->first) {
                for (const auto id : {map.joined->first, map.joined->second}) {
                    const auto alignment = map.get(id).memory_alignment;
                    const auto cost = target.memory_access_instructions(
                        options, {s.bytes / 2, alignment ? alignment : s.bytes / 2, false, false, false, count});
                    if (!cost) return 0;
                    sum += cost;
                }
                continue;
            }
            const auto pieces = vector ? map.transfers(s) : 1U;
            const auto transfer = vector ? bytes * s.bytes * map.inputs_per_lane / (map.bits / 8) / pieces : s.bytes;
            const auto cost = target.memory_access_instructions(
                options, {transfer, s.alignment, map.get(s.access).kind == K::PointerStore, vector, false, count * pieces});
            if (!cost) return 0;
            const auto fields = !vector && !s.fields.empty() ? static_cast<unsigned>(
                std::ranges::count_if(s.fields, [](auto id) { return id.has_value(); })) : s.stride();
            sum += fields * cost;
        }
        return sum;
    }

    // The most lane values of one group that are live at once. A value
    // can reuse the register of an operand that ends there.
    unsigned pressure() const {
        struct Use { unsigned left{}, held{}; };
        std::unordered_map<std::uint64_t, Use> usage;
        const auto inputs = [&](const Recipe& r, auto visit) {
            if (r.kind == RecipeKind::Previous) {
                visit(map.previous->update.value);
            } else if (r.kind == RecipeKind::Resize || r.kind == RecipeKind::Convert ||
                r.kind == RecipeKind::Bits || r.kind == RecipeKind::Mask || r.kind == RecipeKind::Quotient) {
                visit(map.key(r.input, r.from));
            } else if (r.pair) {
                visit(r.pair->left.value);
                if (r.pair->right) visit(r.pair->right->value);
            } else if (r.kind == RecipeKind::SignSelect) {
                const auto& ids = map.get(r.source).operands;
                const auto test = *floating_sign_test(map.f, map.get(ids[0]), options.fast_math);
                visit(test.left.value);
                visit(ids[1].value);
                visit(ids[2].value);
                if (test.subtract) visit(test.subtract->value);
            } else if (r.kind != RecipeKind::Read && r.kind != RecipeKind::Uniform &&
                       r.kind != RecipeKind::Induction) {
                for (auto id : map.get(r.source).operands) visit(map.key(id, r.width));
            }
        };
        for (const auto& r : map.recipes)
            inputs(r, [&](auto key) { ++usage[key].left; });
        unsigned most = 0, live_now = 0;
        // These inputs are read before computing any output. Count
        // the later streams while forming the first widened result.
        if (map.split_outputs()) {
            for (const auto& r : map.recipes) {
                if (r.kind != RecipeKind::Read) continue;
                auto& use = usage[map.key(r.source, r.width)];
                use.held = map.registers(r);
                live_now += use.held;
            }
            most = live_now;
        }
        for (const auto& r : map.recipes) {
            if (r.kind == RecipeKind::Read && map.split_outputs()) continue;
            inputs(r, [&](auto key) {
                auto& use = usage.at(key);
                if (!--use.left) live_now -= use.held;
            });
            if (r.kind == RecipeKind::Uniform || r.kind == RecipeKind::Induction) continue;
            auto& use = usage[map.key(r.source, r.width)];
            use.held = map.registers(r);
            live_now += use.held;
            most = std::max(most, live_now);
        }
        return most;
    }

    bool row_products(Shape& s) const {
        if (!map.fp || options.floating_environment.traps || map.outputs != 1 ||
            map.streams[0].stride() != 2 || s.vf > LaneMask{}.size() ||
            std::ranges::any_of(map.streams, [](const auto& stream) { return stream.stride() != 2; }))
            return false;
        const auto width = s.vf * map.bits;
        RowProducts row;
        for (unsigned j = 0; j < 2; ++j) {
            const auto& op = map.get(map.view(map.get(*map.streams[0].fields[j]).operands[1], map.bits));
            if (op.kind != K::Binary || (op.binary != B::Add && op.binary != B::Subtract)) return false;
            const auto& rhs = map.get(map.view(op.operands[1], map.bits));
            if (!j && rhs.kind == K::ConstantFloating) row.bias.emplace();
            if (row.bias) {
                // x - c is x + (-c) for a finite literal, including
                // either zero. Never change the sign of a NaN.
                if (rhs.kind != K::ConstantFloating) return false;
                const auto exponent = map.bits == 32 ? 0x7f800000ULL : 0x7ff0000000000000ULL;
                if ((rhs.integer & exponent) == exponent) return false;
                const auto sign = std::uint64_t{1} << (map.bits - 1);
                (*row.bias)[j] = rhs.integer ^ (op.binary == B::Subtract ? sign : 0);
            } else if (op.binary != (j ? B::Add : B::Subtract)) return false;
            for (unsigned k = 0; k < row.arguments(); ++k) {
                const auto& product = map.get(map.view(op.operands[k / 2], map.bits));
                if (product.kind != K::Binary || product.binary != B::Multiply) return false;
                auto& arg = row.inputs[k];
                const auto source = map.view(product.operands[k % 2], map.bits);
                unsigned stream = 1;
                for (; stream < map.streams.size(); ++stream) {
                    const auto& fields = map.streams[stream].fields;
                    if (source != fields[0] && source != fields[1]) continue;
                    if (j && arg.stream != stream) return false;
                    arg.stream = stream;
                    for (unsigned i = j; i < s.vf; i += 2)
                        arg.mask[i] = static_cast<std::uint8_t>(i - j + (source == fields[1]));
                    break;
                }
                if (stream == map.streams.size()) return false;
            }
        }
        for (unsigned i = 0; i < s.vf; ++i)
            row.select[i] = static_cast<std::uint8_t>(i + (i % 2) * s.vf);
        const auto lanes = [&](const LaneMask& mask) {
            return target.lane_permutation({map.bits, true, {mask.data(), s.vf}});
        };
        if (row.bias && !lanes(row.select))
            for (unsigned i = 0; i < s.vf; ++i)
                row.select[i] = static_cast<std::uint8_t>(i / 2 + (i % 2) * s.vf);
        const auto blend = lanes(row.select);
        const auto op = row.bias ? O::Add : O::AlternatingSubtractAdd;
        const auto code = target.vector_operation({op, map.bits, width, true});
        const auto multiply = target.vector_operation({O::Multiply, map.bits, width, true});
        if (!blend || !code || code->empty() || !multiply || multiply->empty()) return false;
        const auto charge = [&](const auto& ops) {
            for (auto op : ops) {
                s.work += 2 * s.ic * std::max(1U, target.instruction_cost(op).issue);
                s.size += 2 * s.ic;
            }
        };
        charge(*multiply);
        if (row.bias) s.setup += blend->issue;
        else charge(*multiply);
        charge(*code);
        for (auto& arg : std::span(row.inputs).first(row.arguments())) {
            const auto recipe = lanes(arg.mask);
            if (!recipe) return false;
            s.work += 2 * s.ic * recipe->issue;
            s.size += 2 * s.ic * static_cast<unsigned>(recipe->steps.size());
        }
        s.products = std::make_shared<RowProducts>(row);
        return true;
    }

    // Cost the recipe graph once per register width. Only setup is
    // shared across interleaved copies. Memory forms, shuffles, pressure
    // and fold chains can depend on the number of copies.
    struct BodyCost { unsigned setup{}, work{}, size{}; bool halves{}; };
    std::optional<BodyCost> price_body(unsigned width, bool halves) const {
        BodyCost s;
        for (auto seq : map.sequences)
            s.setup += map.starts(seq, width / map.bits).instructions;
        const auto charge_lanes = [&](O op, unsigned bits, unsigned copies, unsigned shift = 0,
                                      std::optional<std::uint64_t> factor = {}) {
            const auto code = target.vector_operation({op, bits, width, false, shift != 0, false, factor, false, {}, shift});
            if (!code || code->empty()) return false;
            for (auto id : *code) {
                s.work += copies * std::max(1U, target.instruction_cost(id).issue);
                s.size += copies;
            }
            return true;
        };
        for (const auto& r : map.recipes) {
            if (r.kind == RecipeKind::Read || r.kind == RecipeKind::View ||
                r.kind == RecipeKind::Uniform) continue;
            if (r.pair && map.dot != Map::Dot::None) {
                if (map.dot == Map::Dot::PairSum) {
                    if (!charge_lanes(O::WideningMultiply, 32, 2) ||
                        !charge_lanes(O::SignedPairSum, 64, 2)) return {};
                } else {
                    // A bias per pair and one scalar correction after
                    // the last vector, also when there is a cleanup.
                    if (!charge_lanes(O::SignedPairProducts, 32, 1) || !charge_lanes(O::Add, 32, 1) ||
                        !charge_lanes(O::ZeroExtendLow, 64, 1) || !charge_lanes(O::ZeroExtendHigh, 64, 1))
                        return {};
                    s.setup += map.trips ? 2 : 4;
                }
                if (!charge_lanes(O::Add, 64, 1)) return {};
                continue;
            }
            if (r.kind == RecipeKind::Previous) {
                const auto n = width / map.bits;
                if (n > LaneMask{}.size()) return {};
                const auto mask = detail::previous_lanes(n);
                const auto code = target.lane_permutation({map.bits, map.fp, {mask.data(), n}});
                if (!code) return {};
                s.work += code->issue;
                s.size += static_cast<unsigned>(code->steps.size());
                s.setup += 3; // Broadcast the seed and extract the resume value.
                continue;
            }
            const auto input = r.kind == RecipeKind::Compare ? map.get(r.source).operands[0] : r.source;
            const bool real = map.real_width(input) != 0;
            const auto bits = map.lane_bits(r);
            const auto copies = map.registers(r);
            const auto product = map.product_inputs.empty() ? std::nullopt :
                target.vector_operation({O::WideningMultiply, bits, width, false});
            const bool fused = product && !product->empty();
            if (r.kind == RecipeKind::Resize || r.kind == RecipeKind::Convert) {
                if (r.kind == RecipeKind::Convert) {
                    const auto lane = std::max(bits, r.from);
                    const auto cast = target.vector_operation({r.operation, lane, width, true});
                    if (!cast || cast->empty()) return {};
                    for (auto id : *cast) {
                        s.work += map.parts(lane) * std::max(1U, target.instruction_cost(id).issue);
                        s.size += map.parts(lane);
                    }
                }
                if (halves && r.kind == RecipeKind::Resize && r.from < bits) {
                    if (map.half_read(r.input) != &r) return {};
                    const auto op = r.lane_op == LaneOp::SignExtendLow
                        ? O::SignExtendHalfWidth : O::ZeroExtendHalfWidth;
                    if (!charge_lanes(op, bits, 2)) return {};
                    const auto extra = memory(width / 16, 1, true);
                    if (!extra) return {};
                    s.work += extra;
                    s.size += extra;
                    s.halves = true;
                    continue;
                }
                if (fused && map.product_inputs.contains(map.key(r.source, bits))) continue;
                if (!map.resize_steps(r, width, [&](Map::Resize step) {
                    const auto n = map.parts(step.bits);
                    if (step.bits > r.from) {
                        const bool sign = step.op == LaneOp::SignExtendLow;
                        if (map.gathered(r.input) && step.bits <= map.bits)
                            return charge_lanes(lane_cost(step.op), step.bits, 1);
                        if (step.bits == map.group_bits) {
                            const auto op = step.bits == 4 * r.from
                                ? (sign ? O::SignExtendQuarterWidth : O::ZeroExtendQuarterWidth)
                                : (sign ? O::SignExtendHalfWidth : O::ZeroExtendHalfWidth);
                            return charge_lanes(op, step.bits, 1);
                        }
                        return charge_lanes(lane_cost(step.op), step.bits, n / 2) &&
                               charge_lanes(sign ? O::SignExtendHigh : O::ZeroExtendHigh, step.bits, n / 2);
                    }
                    if (step.bias && !charge_lanes(O::Add, 2 * step.bits, n * 2)) return false;
                    if (step.shift && !charge_lanes(O::ShiftRightLogical, 2 * step.bits, n * 2, r.shift)) return false;
                    return charge_lanes(lane_cost(step.op), step.bits, n, r.shift);
                })) return {};
                continue;
            }
            if (r.kind == RecipeKind::Bits) {
                if (!charge_lanes(r.operation, bits, copies, r.shift)) return {};
                continue;
            }
            if (r.kind == RecipeKind::Quotient) {
                if (!charge_lanes(r.operation, bits, copies, 0, r.multiplier) ||
                    (r.shift && !charge_lanes(O::ShiftRightLogical, bits, copies, r.shift))) return {};
                continue;
            }
            std::optional<std::uint64_t> factor;
            using Extension = VectorOperationCostQuery::Extension;
            auto factors = Extension::None;
            if (r.kind == RecipeKind::Binary && r.operation == O::Multiply && !real) {
                const auto& operands = map.get(r.source).operands;
                const auto& a = map.get(operands[0]);
                const auto& b = map.get(operands[1]);
                if (options.machine_combine && a.kind == K::Cast && b.kind == K::Cast && a.cast == b.cast &&
                    integer_bits(map.m, map.get(a.operands[0]).type) * 2 == bits &&
                    integer_bits(map.m, map.get(b.operands[0]).type) * 2 == bits) {
                    if (a.cast == C::ZeroExtend) factors = Extension::Zero;
                    if (a.cast == C::SignExtend) factors = Extension::Sign;
                }
                for (auto id : operands)
                    if (map.constant(id)) factor = map.get(id).integer & mask(bits);
            }
            // The selects pay for a minimum or a maximum.
            if (map.extremum(r, width)) continue;
            const auto* test = r.kind == RecipeKind::Select ? map.comparison(map.get(r.source).operands[0]) : nullptr;
            const bool extremum = test && map.extremum(*test, width);
            const bool ordered = extremum ? map.unsigned_order(test->predicate)
                : r.operation == O::Compare && map.unsigned_order(r.predicate) && !map.sign_test(r);
            auto code = fused && r.kind == RecipeKind::Binary && r.operation == O::Multiply &&
                map.product_inputs.contains(map.key(map.get(r.source).operands[0], bits))
                ? product : target.vector_operation({extremum ? O::Extremum : r.operation, bits, width, real,
                                                     r.immediate, false, factor, ordered, factors});
            if (r.kind == RecipeKind::IndexTest) s.setup += 4;
            if (!code || code->empty()) return {};
            if (ordered && !extremum && map.flips(r.predicate, width)) {
                // The flipped invariant leaves the loop.
                s.setup += 2;
                if (std::ranges::any_of(map.get(r.source).operands, [&](ValueId id) { return map.invariant(id); }))
                    code->erase(code->begin());
            }
            for (auto id : *code) {
                s.work += copies * std::max(1U, target.instruction_cost(id).issue);
                s.size += copies;
            }
        }
        return s;
    }

    std::optional<Shape> price(unsigned width, unsigned ic, std::size_t pressure,
                               const std::optional<BodyCost>& body) const {
        const auto mem = memory(width / 8, ic, true);
        if (!mem && !map.streams.empty()) return {};
        // Index update, comparison and branch. Address modes that need
        // explicit additions can instead advance one pointer per stream.
        unsigned control = 3;
        const auto indexed = target.target().cost_model.indexed_address;
        if (indexed && (ic > 1 || indexed(target, map.bits / 8, width / 8)))
            control += static_cast<unsigned>(map.streams.size());
        Shape s{width / map.bits, ic, constants * 2, mem + control, mem + control, map.inputs_per_lane};
        Shape rows = s;
        const bool paired = !map.previous && map.records && !map.short_record && !map.flat && row_products(rows);
        // A uniform suffix can be filled either in consecutive vectors
        // or as a whole column by an interleaved store. Compare both
        // when the target knows structure transfers.
        std::optional<Shape> linear;
        if (map.flat && map.flat->fill && body && s.vf % map.streams[0].stride() == 0 &&
            s.vf <= LaneMask{}.size()) {
            const auto stride = map.streams[0].stride();
            const auto mask = map.fill_mask(s.vf);
            const auto merge = target.lane_permutation({map.bits, map.fp, {mask.data(), s.vf}});

            // The scalar plan omitted work on the suffix. Account for
            // full registers and one merge per output register.
            const auto extra = [&](unsigned cost) {
                return (cost * (stride - map.flat->active) + map.flat->active - 1) / map.flat->active;
            };
            if (merge) {
                linear = s;
                linear->work += ic * (extra(body->work) + stride * merge->issue);
                linear->size += ic * (extra(body->size) + stride * static_cast<unsigned>(merge->steps.size()));
            }
        }
        if (map.records && (!map.flat || (map.flat->fill && target.target().cost_model.interleaved_access))) {
            // A permutation of the fields can also be implemented by
            // reordering whole columns between two structure operations.
            const auto layouts = [&](Shape& shape, std::span<const unsigned> order) {
                auto peak = pressure;
                shape.layouts.resize(map.streams.size());
                for (unsigned j = 0; j < map.streams.size(); ++j) {
                    const auto& stream = map.streams[j];
                    if (stream.fields.empty() && !stream.reverse) continue;
                    if (!order.empty() && !j) continue;
                    auto& layout = shape.layouts[j];
                    if (!layout.plan(target, map.bits, map.fp, s.vf, stream.stride(), j < map.outputs, order))
                        return false;
                    if (j >= map.outputs && !stream.fields.empty())
                        layout.project(target, map.bits, map.fp, s.vf, stream.fields);
                    const MemoryAccessCostQuery query{width / 8, stream.alignment, j < map.outputs, true, false, ic};
                    const auto access = stream.stride() * target.memory_access_instructions(options, query);
                    const auto price = target.target().cost_model.interleaved_access;
                    const auto tuple = price && !stream.reverse
                        ? price(target, options, query, stream.stride(), stream.bytes) : InterleavedAccessCost{};
                    // Use the target's pair issue cost on both sides
                    // when comparing a fill against a structure store.
                    if (linear && tuple.ordinary) linear->work = linear->work - access + tuple.ordinary;
                    const auto ordinary = (tuple.ordinary ? tuple.ordinary : access) + ic * layout.issue;
                    if (order.empty() && tuple.structure && tuple.structure <= ordinary) {
                        // Keep the ordinary typed transpose as a legal fallback
                        // if later optimization splits or shares this group.
                        layout.structure = true;
                        // Structure accesses require a bare base. The
                        // single-group form can retire its pointer update
                        // with the transfer. Further bases cost adds.
                        const auto post = ic == 1 && control > 3 && options.ivopts;
                        shape.work = shape.work - access + tuple.structure + (ic - 1) - post;
                        shape.size = shape.size - access + ic + (ic - 1) - post;
                    } else {
                        // Count intermediates only until their last use.
                        // Loaded columns and outputs are already priced.
                        if (j >= map.outputs && layout.steps.size() > stream.stride()) {
                            unsigned live_steps = 0, most = 0;
                            for (unsigned z = static_cast<unsigned>(layout.steps.size()); z-- > 0;) {
                                live_steps &= ~(1U << (stream.stride() + z));
                                const auto& step = layout.steps[z];
                                live_steps |= (1U << step.a) | (1U << step.b);
                                most = std::max(most, static_cast<unsigned>(std::popcount(live_steps >> stream.stride())));
                            }
                            peak += ic * most;
                        }
                        shape.work = shape.work - access + ordinary;
                        shape.size += ic * layout.instructions;
                    }
                }
                return peak <= registers;
            };
            Shape columns = s;
            const bool direct = layouts(s, map.order);
            if (!map.order.empty() && layouts(columns, {})) {
                if (columns.layouts[0].structure) {
                    // A consecutive store tuple may require a move per
                    // column. Allocation can coalesce compatible copies.
                    const auto copies = ic * map.streams[0].stride();
                    columns.work += copies;
                    columns.size += copies;
                }
                if (!direct || columns.work < s.work ||
                    (columns.work == s.work && columns.size < s.size)) s = std::move(columns);
            } else if (!direct && !linear) return paired ? std::optional{rows} : std::nullopt;
            if (linear && (!direct || std::tie(linear->work, linear->size) <= std::tie(s.work, s.size)))
                s = std::move(*linear);
        } else if (map.flat && map.flat->fill) {
            if (!linear) return {};
            s = std::move(*linear);
        }
        if (!body) return {};
        s.halves = body->halves;
        s.setup += body->setup;
        s.work += ic * body->work;
        s.size += ic * body->size;
        if (paired && rows.work < s.work) return rows;
        // A whole group consumes the bound without a backedge.
        if (!map.folds.empty() && map.trips == s.step()) {
            s.work -= control;
            s.size -= control;
        }
        for (const auto& fold : map.folds) {
            const auto op = fold.operation;
            if (fold.ordered) {
                const bool chain = options.machine_combine && !fold.term_first;
                auto code = chain ? target.vector_operation({O::AddOrdered, map.bits, width, true})
                                  : std::nullopt;
                unsigned work = 0;
                if (!code || code->empty()) {
                    code = target.vector_operation({O::ExtractOrdered, map.bits, width, true, false, chain});
                    if (!code || code->empty()) return {};
                    work = s.vf;
                }
                for (auto id : *code) work += std::max(1U, target.instruction_cost(id).issue);
                s.size += ic * work;
                s.work += ic * work;
                continue;
            }
            const bool choice = is_comparison(op);
            const auto operation = map.counts_mask(fold) ? O::Subtract : op == B::Add ? O::Add : op == B::BitAnd ? O::BitAnd :
                                   op == B::BitOr ? O::BitOr : op == B::BitXor ? O::BitXor : O::Compare;
            unsigned work = 0;
            const auto charge = [&](O kind) {
                const auto code = target.vector_operation({kind, map.bits, width, map.fp, false, false, {},
                                                           map.unsigned_order(op)});
                if (!code || code->empty()) return false;
                for (auto id : *code) work += std::max(1U, target.instruction_cost(id).issue);
                s.size += ic * static_cast<unsigned>(code->size());
                return true;
            };
            const bool masked = fold.condition && !map.counts_mask(fold);
            if (choice && !map.fp && map.operation_size(O::Extremum, width, map.unsigned_order(op))) {
                if (!charge(O::Extremum)) return {};
            } else if (!charge(operation) || (choice && !charge(O::Select))) {
                return {};
            }
            if (masked && (!charge(fold.zero_identity() ? O::BitAnd : O::Select) ||
                           (fold.zero_identity() && fold.invert && !charge(O::BitXor)))) return {};
            s.work += ic * work * map.parts(map.bits);
            s.size += ic * work * (map.parts(map.bits) - 1);
            // Reduce the carriers, then the lanes. An incoming seed
            // participates once, except in an idempotent min or max.
            if (const auto delay = target.target().cost_model.vector_to_integer_delay; delay && !map.fp)
                s.setup += delay(target);
            s.setup += 1 + fold.mask_term + (ic - 1) * work + 2U * static_cast<unsigned>(std::bit_width(s.vf - 1));
        }
        s.issued = s.work;
        if (tie_trips) {
            // Compare equal numbers of terms. Saving a latch alone
            // cannot justify extracting lanes on a latency tie.
            const auto terms = memory(map.bits / 8, s.step(), false);
            const auto loop = map.trips == s.step() ? 0U : control;
            if (s.work >= terms + arithmetic * s.step() + loop) return {};
        }
        s.work = std::max({s.work, ordered_slots * s.step(), term_slots * ic});
        s.work += stalls * s.step() + term_stalls * ic;
        return s;
    }

    // Equality is a zero in the XOR, inequality any bit in the XOR.
    // Map::condition already proved that promotions preserve equality.
    // Only combine independent stop tests. An input which might be
    // skipped even for lane zero has to stay in the ordered loop.
    void consider_words(double scalar) {
        if (map.fp || map.joined || map.replay() || map.ordered_only || map.streams.size() > 2 ||
            (map.bits != 8 && map.bits != 16) || map.safe_trips != UINT64_MAX) return;
        const auto& abi = target.abi_info();
        auto bank = abi.address_bits;
        for (const auto& b : abi.banks)
            if (b.register_class == "integer" && b.register_bits) {
                bank = b.register_bits;
                break;
            }
        const auto width = std::min({bank, target.integer_register_bits(), target.selected_integer_bits()});
        if ((width != 32 && width != 64) || width / 8 > map.protection() ||
            target.memory_access_instructions(options, {width / 8, width / 8, false, false}) != 1) return;
        const auto step = width / map.bits;
        if (map.upper < 2 * step - 1 || (exact && *map.trips % step)) return;
        const auto order = target.target().data_layout.byte_order;
        for (const auto& input : map.streams) {
            const auto type = map.m.type(map.get(input.base).type).pointee;
            if (input.alignment < input.bytes || !type ||
                map.m.type(*type).byte_order.value_or(order) != order) return;
        }
        const bool big = order == ByteOrder::Big;
        WordScan scan;
        const auto stream = [&](ValueId id) {
            return std::ranges::find(map.streams, id, &Stream::access) != map.streams.end();
        };
        unsigned setup = 0, work = static_cast<unsigned>(map.streams.size());
        const auto ones = mask(width) / mask(map.bits);
        const auto literal = [&](std::uint64_t value) {
            return target.integer_constant_materialization_cost({width, value});
        };
        const auto collect = [&](auto& self, ValueId id, bool stop) -> bool {
            const auto& v = map.get(id);
            const bool unary = v.kind == K::Unary && v.unary == UnaryOperation::IsZero;
            if (!unary && v.kind != K::Binary) return false;
            if (!unary && v.binary == (stop ? B::BitOr : B::BitAnd))
                return self(self, v.operands[0], stop) && self(self, v.operands[1], stop);
            if (!unary && v.binary != B::Equal && v.binary != B::NotEqual) return false;
            auto left = map.low_bits(v.operands[0], map.bits);
            std::optional<ValueId> right;
            if (!unary) {
                right = map.low_bits(v.operands[1], map.bits);
                if (!stream(left)) std::swap(left, *right);
                if (!stream(*right)) {
                    if (!map.invariant(*right)) return false;
                    if (map.constant(*right) && !map.get(*right).integer) right.reset();
                    else setup += map.constant(*right) ?
                        literal((map.get(*right).integer & mask(map.bits)) * ones) :
                        2U * static_cast<unsigned>(std::countr_zero(step));
                }
            }
            if (!stream(left)) return false;
            const auto equal = (unary || v.binary == B::Equal) == stop;
            // Big-endian equality first sets the high bits to stop borrow.
            work += right.has_value() + (equal ? 4U + (big && step > 2) : 0U) + !scan.tests.empty();
            scan.tests.push_back({left, right, equal});
            return true;
        };
        for (auto exit : map.exits)
            if (!collect(collect, exit.predicate, exit.stop_on_true)) return;
        if (map.deferred_read && (scan.tests.size() != 2 || !scan.tests[0].equal ||
            scan.tests[0].right || scan.tests[0].left != map.streams.front().access)) return;
        // Share the two repeated literals between equality tests. Two
        // direct half tests extract their lanes without those literals.
        const bool halves = step == 2 && scan.tests.size() == 1 && scan.tests[0].equal;
        if (!halves && std::ranges::any_of(scan.tests, &WordScan::Test::equal))
            setup += literal(ones) + literal(ones << (map.bits - 1));
        if (map.sentinel && options.peel_loops && map.extent == UINT64_MAX &&
            map.upper >= mask(map.m.address_bits)) {
            const auto body = 2U + static_cast<unsigned>(map.streams.size() + map.exits.size());
            scan.prefix = std::min({options.peel_times, 8U, options.peel_limit / body,
                                    std::min(budget.growth, growth) / body});
        }
        using Op = CostedBitOperation;
        if (!big && target.bit_operation_cost(Op::CountTrailingZeros, width)) scan.count = LaneOp::Ctz;
        else if (target.bit_operation_cost(Op::CountLeadingZeros, width)) scan.count = LaneOp::Clz;
        const auto& costs = target.target().cost_model;
        const auto index = costs.indexed_address ? costs.indexed_address(target, map.bits / 8, map.bits / 8) : 0U;
        // Price issued instructions here. A compare-and-branch or
        // counted latch saves one instruction on each scalar iteration.
        scalar += index;
        if (!map.sentinel && (costs.equality_branch || costs.count_register)) --scalar;
        work += index + (map.sentinel ? 2 : 3);
        const auto locate = halves ? 1U : scan.count ? 3U + 3U * (!big && scan.count == LaneOp::Clz) :
            4U * static_cast<unsigned>(std::countr_zero(step));
        consider_search(Shape{step, 1, setup, work, work + locate}, scalar, std::move(scan));
    }

    // Short words often never reach the main loop. Include the scalar
    // fallback, prefix and hit path, charging setup only on paths that
    // execute it. Average over the possible alignments of the first load.
    double word_ratio(const WordScan& scan, const Shape& s, double scalar,
                      bool probe, unsigned minimum, std::uint64_t n) const {
        const auto& costs = target.target().cost_model;
        const auto step = s.step();
        const bool pair = map.streams.size() == 2;
        const auto direct = map.returns_index.has_value();
        const auto regs = costs.integer_operand_registers ? costs.integer_operand_registers(target) : 0U;
        const auto delay = costs.branch_words - 1;
        // Bases, position, end and current loads compete with literals
        // and the broadcast key. Live values that cannot use the low
        // bank need copies or saves even on an immediate hit.
        const bool key = std::ranges::any_of(scan.tests, [&](const auto& test) {
            return test.right && map.invariant(*test.right) && !map.constant(*test.right);
        });
        // A broadcast keeps the key for scalar cleanup, a shifted
        // copy and the repeated word in addition to the mask pair.
        const auto live = 5U + 2 * pair + 2 * (s.setup != 0) + !map.sentinel + !direct + 3 * key;
        const auto saves = regs ? 2 * (1 + live - std::min(live, regs)) : 0U;
        const double entry = map.sentinel ? 0 : 2 + probe + 4 * delay + 3 * costs.count_register;
        const auto base = double(n) * scalar + 3;
        const auto fixed = entry + saves + 2 * !direct;
        if (!map.sentinel && !map.trips && n < minimum) return (base + fixed) / base;
        const auto prefix = map.sentinel ? scan.prefix : unsigned(probe);
        const auto test = scalar - (map.sentinel && costs.equality_branch);
        const auto replay = direct ? 0.0 : scalar + double(map.streams.size());
        const auto paid = fixed + double(std::min<std::uint64_t>(prefix, n)) * test + 3;
        if (n <= prefix) return (paid + replay) / base;
        n -= prefix;
        const auto bound = map.sentinel ? 0U : 5U;
        // Recover the subscript from the advancing word pointer.
        const auto cursor = !pair && map.options.ivopts ? 1U + (map.bits == 16) : 0U;
        const auto locate = s.size - s.work + cursor;
        double cost = 0;
        for (unsigned i = 0; i < step; ++i) {
            // The unconditional peel executes one to STEP iterations.
            // When lane zero was shared the peel can instead be empty.
            const auto head = i + !(probe && !pair);
            const auto rest = n > head ? n - head : 0;
            cost += 4 + 3 * pair + double(std::min<std::uint64_t>(head, n)) * (scalar + 1);
            if (!rest) continue;
            const auto tail = map.sentinel || map.trips ? 0 : rest % step;
            const auto groups = rest / step + (!tail && rest % step != 0);
            cost += s.setup + bound + double(groups) * s.work +
                    (tail ? double(tail) * scalar + 3 : locate + 2);
        }
        cost /= step;
        // Different phases keep the scalar loop after the alignment test.
        // Give equal weight to related streams and independent addresses.
        if (pair) cost = (cost + 3 + double(n) * scalar) / 2;
        return (paid + cost + replay) / base;
    }

    // A hit only needs the first lane unless the group has effects
    // or updates a fold. In that case replay the group in source order.
    void consider_search(const Shape& s, double scalar, std::optional<WordScan> words = {}) {
        const auto step = s.step();
        // A sentinel's extent limits reads but predicts no trip
        // count. There is no guard to bypass setup for an early hit.
        // Keep short objects scalar and avoid making the first hit
        // pay for several masks without evidence of long searches.
        if (map.sentinel && !observed && (map.upper <= 8 || s.ic > 1)) return;
        const bool sequential = s.vf == 1;
        const bool guard = words || (!sequential && !map.guarded.empty());
        const bool pair = !words && map.guarded.size() == 2;
        if (guard && (!std::has_single_bit(step) ||
            step * (map.bits / 8) * (1 + pair) > map.protection())) return;
        // Discarding an aligned prefix is cheap for one pure input.
        // An update needs the scalar prefix, as do unrelated inputs
        // whose preceding bytes need not be readable.
        // The masked prefix introduces a variable shift after wide
        // integer expansion. Peel instead if it would need two words.
        const auto density = words || sequential ? 1U : map.mask_bits(s.vf * map.bits);
        const bool can_mask = guard && !words && map.streams.size() == 1 && !map.replay() && s.ic == 1 &&
                              (density == 1 || target.selected_integer_bits() >= 64);
        const auto peel = guard ? (step - 1) * scalar / 2 : 0;
        const bool masked = can_mask && 5 <= peel + 2;
        const auto minimum = words ? std::max(2 * step, map.sentinel ? 0U : 9U) :
            guard && !masked ? step * 2 - 1 : step;
        if (minimum > map.upper) return;
        const auto delay = target.target().cost_model.vector_to_integer_delay;
        const unsigned extract = density == 1 ? 1 : 2;
        const unsigned tests = static_cast<unsigned>(map.exits.size());
        const auto chunk = sequential || words ? s.work :
            s.work + s.ic * tests + extract + masked + (delay ? delay(target) : 0);
        const auto start = s.setup + (map.trips ? 0U : 3U + 2U * (map.extent != UINT64_MAX)) +
                           4U * static_cast<unsigned>(map.checks.size());
        const auto locate = words ? s.size - s.work : map.replay() || sequential ? 0U : extract + 2 + (map.bits > 8 || density > 1) +
                            (s.ic - 1) * (extract + 3);
        // Avoid a threshold or a pair's page arithmetic on an
        // immediate hit. A profile can justify skipping this probe.
        const bool test_first = !sequential && !observed && (pair || !map.trips) && map.ordered_tests();
        const auto probe = test_first ? static_cast<unsigned>(scalar) - 3 : 0U;
        const auto setup = probe + (words ? 1U : !guard ? 0U : masked ? 5U : 7U + 12U * pair);
        const auto added = words ? start + setup + s.size + 3 * (map.streams.size() == 2) +
            words->prefix * (2U + static_cast<unsigned>(map.streams.size() + map.exits.size())) :
            sequential ? start + s.size :
            start + s.size + s.ic * tests + extract + locate + setup;
        if (added > growth || s.size > budget.growth || step * scalar <= chunk) return;
        // Compare per-entry costs at short and long lengths. A single
        // long sample must not hide a regression at the smaller sizes.
        const auto score = [&](std::uint64_t n) {
            n = std::clamp(n, std::uint64_t{1}, map.upper);
            if (words) return 1.0 - word_ratio(*words, s, scalar, test_first, minimum, n);
            if (n < minimum && !map.sentinel) return -1.0 / (double(n) * scalar);
            // A sentinel can hit anywhere in a complete group. The
            // original loop tests the residual elements at the end.
            const auto groups = map.sentinel ? std::min((n - 1) / step + 1, map.upper / step) : n / step;
            const auto tail = groups * step < n ? n - groups * step : 0;
            const auto finish = tail ? double(tail) * scalar :
                map.replay() ? (step + 1) * scalar / 2 : locate + (map.returns_index ? 1 : scalar);
            const auto work = start + setup + (masked ? 0 : peel) +
                              double(added) / budget.fetch + double(groups) * chunk + finish;
            return 1.0 - work / (double(n) * scalar);
        };
        if (words && !observed) {
            // A long win cannot pay for slowing the common short lengths.
            // Compare geometric means without a root or transcendental.
            double product = 1, limit = 1;
            for (unsigned n = 4; n <= 16; ++n) {
                product *= 1 - score(n);
                limit *= 1.1;
            }
            if (product > limit) return;
        }
        double gain = 0;
        if (observed) gain = score(*observed);
        else if (map.trips && !map.sentinel) gain = score(*map.trips);
        else for (auto n : {4U, 16U, 64U, 1024U}) gain += score(n);
        if (gain <= 0) return;
        if (!best || gain > best->saving || (gain == best->saving && added < best->growth))
            best = Plan{s, {}, minimum, added, gain, masked, test_first, std::move(words)};
    }

    void consider(const Shape& main, const Shape& cleanup, double scalar) {
        const auto step = main.step();
        if (exact && (map.reserved_tail() || *map.trips % step)) return;
        const auto guards = static_cast<unsigned>(map.checks.size());
        const auto checks = guards * 4 + (guards != 0);
        // Include distance arithmetic, the entry test, rounding and
        // scalar resume. Independent live IVs each need one adjustment.
        const auto fixed = (map.trips ? 0U : 4U) + (map.pointer_end ? 3U : 0U) +
            (map.safe_trips != UINT64_MAX ? 2U : 0U) + 4U * static_cast<unsigned>(map.wraps.size()) +
            static_cast<unsigned>(std::ranges::count_if(map.streams, [](const auto& s) { return s.offset.has_value(); })) +
            static_cast<unsigned>(map.inductions.size() - 1);
        // A cleanup of another width starts its sequences with a broadcast
        // and a packed add.
        const auto resume = map.trips || cleanup.vf == main.vf ? 0U : 3U * static_cast<unsigned>(map.sequences.size());
        // A same-width epilogue reuses the combined accumulator. Charge
        // the horizontal reduction only once across the two loops.
        const auto shared = !map.folds.empty() && cleanup.vf == main.vf;
        const auto epilogue = shared ? 0U : cleanup.setup;
        const auto setup = main.setup + (cleanup.vf ? 3 + epilogue + resume : 0);
        // An exact tile with no bypass replaces the original body.
        const auto removed = map.replaces_body(step)
            ? std::min(main.size, arithmetic + static_cast<unsigned>(map.streams.size())) : 0U;
        const auto added = checks + fixed + setup + main.size + cleanup.size - removed;
        if (added > growth || main.size - removed > budget.growth) return;
        const auto p = guards ? double(success) / trials : 1.0;
        const auto net = step * scalar - main.work;
        if (net <= 0 || step * scalar_tail <= main.work) return;
        // The unrolled scalar alternative can use memory pairs. The
        // scalar continuation executes one iteration per branch. Price
        // each residue separately, including the cost of that difference.
        if (cleanup.vf && cleanup.work >= cleanup.step() * scalar_tail) return;
        const auto residue = [&](unsigned n) {
            const auto vectors = cleanup.vf ? n / cleanup.step() : 0U;
            const auto left = n - vectors * cleanup.step();
            return n * scalar - (vectors * cleanup.work + left * scalar_tail);
        };
        const auto entry = checks + fixed + double(added) / budget.fetch;
        // Once a plan is chosen the bypass enters the rolled scalar
        // continuation. Its residue costs the same on both paths. Use
        // that alternative to decide which short entries to admit, and
        // the unrolled scalar loop below to decide whether to transform.
        const auto payback = [&](const Shape& s) {
            const auto profit = s.step() * scalar_tail - s.work;
            const auto groups = 1 + static_cast<unsigned>((entry / p + setup) / profit);
            return groups * s.step();
        };
        auto minimum = step;
        if (!map.trips) {
            minimum = payback(main);
            // Short entries may skip the main loop and use just the
            // cleanup when either path pays back the shared setup.
            if (minimum == step && cleanup.vf)
                minimum = std::min(minimum, payback(cleanup));
        }
        minimum += map.reserved_tail();
        if (minimum > map.upper) return;
        const auto saving = [&](std::uint64_t n) -> double {
            if (n < minimum) return static_cast<double>(n) * (scalar - scalar_tail) - 1;
            n -= map.reserved_tail();
            const auto tail = static_cast<unsigned>(n % step);
            return p * (static_cast<double>(n / step) * net + residue(tail) - setup) - entry
                 + map.reserved_tail() * (scalar - scalar_tail);
        };
        double gain = 0;
        if (map.trips) {
            gain = saving(*map.trips);
        } else if (observed) {
            // A short bypass loses the scalar unroller's savings. If
            // even the mean entry cannot pay, keep the original loop.
            gain = saving(std::clamp(*observed, map.lower, map.upper));
        } else {
            const auto first = std::max<std::uint64_t>(1, map.lower);
            if (first > estimated_limit) return;
            for (unsigned i = 0; i < 2 * expected_trips - 1 && i <= estimated_limit - first; ++i)
                gain += saving(first + i);
        }
        if (gain <= 0) return;
        // Independent terms can make packing profitable while several
        // widths all reach the same throughput bound. Among those
        // profitable plans prefer the one issuing less work per term.
        if (best && (ordered_slots || term_slots)) {
            const auto& other = best->main;
            if (main.work * other.step() == other.work * step &&
                main.issued * other.step() != other.issued * step) {
                if (main.issued * other.step() < other.issued * step)
                    best = Plan{main, cleanup, minimum, added, gain};
                return;
            }
        }
        if (!best || gain > best->saving || (gain == best->saving &&
            std::tie(added, main.ic, main.vf) < std::tie(best->growth, best->main.ic, best->main.vf)))
            best = Plan{main, cleanup, minimum, added, gain};
    }

    std::optional<Plan> choose(const ManagedModule& managed) {
        const auto limit = preferred_vector_bits(target, options, map.fp, map.bits);
        const bool words = map.search() && (!limit || !target.target().cost_model.packed_mask_bits);
        if (!limit && !words) return {};
        growth = static_cast<unsigned>(resolved_unsigned(options, "f.vector-loop-growth"));
        if (!growth) return {};
        exact = resolved_text(options, "f.vect-cost-model") == "very-cheap";
        if (exact && (!map.trips || !map.checks.empty() || !map.wraps.empty())) return {};
        // A reverse walk from base[n-1] to base[0] often reads a short
        // local array. Price the possible lengths of that object, without
        // using the estimate to remove any run-time check.
        estimated_limit = map.upper;
        if (!map.trips && !managed.sample_profile)
            for (const auto& stream : map.streams) {
                if (!stream.reverse) continue;
                const auto bytes = readable_extent(map.f, map.m, target.target(), stream.base, stream.alignment);
                if (bytes) estimated_limit = std::min(estimated_limit, bytes / stream.bytes);
            }
        const auto maximum = std::min({map.trips.value_or(estimated_limit), estimated_limit, map.distance});
        if (maximum < 2 * map.inputs_per_lane + map.reserved_tail()) return {};
        // The optional half rotation exists only in the vector plan.
        // The scalar expression always shifts and combines two fields.
        if (map.joined) arithmetic += 2;
        for (const auto& r : map.recipes) {
            if (r.kind == RecipeKind::Resize && (r.lane_op == LaneOp::SaturateSigned ||
                r.lane_op == LaneOp::SaturateSignedToUnsigned)) arithmetic += 3;
            if (r.kind == RecipeKind::Bits && !map.joined)
                arithmetic += scalar_bit_cost(map.get(r.source), r.from, map.m, target);
            // Both alternatives pay for divider occupancy. The ordinary
            // binary charge below already accounts for the first slot.
            if (r.kind == RecipeKind::Binary && r.operation == O::Divide) {
                if (const auto fp = target.target().cost_model.floating_instructions) {
                    const auto divide = fp(target, map.real_width(r.source)).divide;
                    arithmetic += std::max(1U, target.instruction_cost(divide).issue) - 1;
                }
            }
            arithmetic += r.kind == RecipeKind::Resize || r.kind == RecipeKind::Convert || r.kind == RecipeKind::Mask ||
                          r.kind == RecipeKind::Quotient ||
                          r.kind == RecipeKind::Binary || r.kind == RecipeKind::Unary ||
                          r.kind == RecipeKind::Select || r.kind == RecipeKind::Compare ||
                          r.kind == RecipeKind::IndexTest || r.kind == RecipeKind::Logic ||
                          r.kind == RecipeKind::SignSelect || r.kind == RecipeKind::Flag;
            if (r.pair) arithmetic += r.operation == O::ByteSum || r.operation == O::SignedPairSum ||
                                      r.operation == O::UnsignedPairSum ? 1 : 3; // two extensions and the combining operation
            // A constant consumed only as a shift immediate does not
            // occupy a broadcast register.
            if (r.kind == RecipeKind::Uniform && map.constant(r.source) && map.widths &&
                std::ranges::all_of(map.uses.uses(r.source), [&](const ValueUse& use) {
                    if (!use.user || use.index != 1) return false;
                    const auto& op = map.get(*use.user);
                    return op.kind == K::Binary && op.binary >= B::ShiftLeft && op.binary <= B::ShiftRightLogical;
                })) continue;
            uniforms += r.kind == RecipeKind::Uniform || r.kind == RecipeKind::IndexTest ||
                        r.kind == RecipeKind::Quotient || r.kind == RecipeKind::Mask;
        }
        arithmetic += static_cast<unsigned>(map.sequences.size());
        for (const auto& fold : map.folds)
            arithmetic += 1 + (is_comparison(fold.operation) || fold.condition || fold.mask_term);
        // find_unrollable_loop requires an unsigned ascending integer
        // test and a straight-line body. A conditional write leaves a
        // branch even after if-conversion.
        const auto copies = !map.search() && options.unroll_loops && map.test == B::UnsignedLess &&
                            !map.pointer_end && !map.store_condition
            ? std::bit_floor(std::max(1U, options.unroll_factor)) : 1U;
        const auto scalar_mem = memory(map.bits / 8, copies, false);
        if (!scalar_mem && !map.streams.empty()) return {};
        const auto control = map.sentinel ? 1.0 : 3.0;
        auto scalar = arithmetic + (scalar_mem + control) / copies + double(map.exits.size());
        // A completely peeled scalar fold needs no index or branch.
        // Price it when all copies fit the scalar peeling budgets.
        if (!map.folds.empty() && map.trips && options.peel_loops && *map.trips <= options.peel_times) {
            const auto n = static_cast<unsigned>(*map.trips);
            const auto accesses = memory(map.bits / 8, n, false);
            if (n && (accesses || map.streams.empty()) && arithmetic * n + accesses <= options.peel_limit)
                scalar = std::min(scalar, arithmetic + double(accesses) / n);
        }
        if (std::ranges::any_of(map.folds, &Fold::ordered)) {
            // An ordered fold carries one scalar addition per iteration.
            // Independent folds overlap. Express the longest chain in
            // issue slots, as in the scalar unroller, on both paths.
            const auto instructions = target.target().cost_model.floating_instructions;
            if (!instructions) return {};
            const auto fp = instructions(target, map.bits);
            const auto width = std::max(1U, target.issue_width());
            ordered_slots = width * target.latency(fp.add);
            // A long dependency path inside a term can also limit issue.
            // Estimate one independent term in flight per issue slot.
            // Its latency in cycles then costs that many issue slots
            // per term, scalar or packed. Sibling paths overlap.
            std::unordered_map<std::uint32_t, unsigned> ready;
            unsigned divides = 0;
            for (const auto& r : map.recipes) {
                if (r.kind != RecipeKind::Binary || !map.real_width(r.source)) continue;
                const auto op = r.operation;
                if (op == O::Divide) ++divides;
                else if (op != O::Add && op != O::Subtract && op != O::Multiply) continue;
                const auto latency = target.latency(op == O::Divide ? fp.divide :
                    op == O::Multiply ? fp.multiply : op == O::Subtract ? fp.subtract : fp.add);
                unsigned start = 0;
                for (auto id : map.get(r.source).operands) {
                    if (const auto it = ready.find(id.value); it != ready.end())
                        start = std::max(start, it->second);
                }
                ready.emplace(r.source.value, start + latency);
                term_slots = std::max(term_slots, start + latency);
            }
            // Independent divides also share a divider.
            term_slots = std::max(term_slots, divides * width * fp.divide_interval);
            if (target.in_order()) {
                // Add uncovered stalls to issue work. Each dependent
                // add stalls once per element, the independent term
                // only once per vector. Both already pay for issue.
                stalls = ordered_slots - std::min(width, ordered_slots);
                term_stalls = term_slots - std::min(arithmetic, term_slots);
                scalar += stalls + term_stalls;
                ordered_slots = term_slots = 0;
            } else {
                scalar = std::max(scalar, double(term_slots));
            }
            if (scalar <= ordered_slots) {
                // A faster issue rate cannot shorten this chain. Only
                // long loops may break the tie on instructions issued.
                tie_trips = fp.ordered_tie_trips;
                if (!tie_trips || maximum < tie_trips) return {};
                ordered_slots = 0;
            }
        }
        if ((!map.trips || map.search()) && managed.sample_profile && sample_record(managed, map.f, map.m)) {
            auto sampling = map.f;
            assign_discriminators(sampling);
            const auto counts = sample_block_counts(managed, sampling, map.m);
            if (!counts.empty()) {
                const auto entries = counts[map.loop.preheader.value].executions;
                if (entries) observed = counts[map.body.value].executions / entries;
            }
        }
        if (tie_trips && observed && *observed < tie_trips) return {};
        if (words) {
            consider_words(scalar);
            return best;
        }
        const auto ordered_search = [&] {
            // One bound check per group. A hit in any lane exits
            // immediately. The original loop handles short counts.
            const auto test = static_cast<unsigned>(scalar) - 3;
            for (unsigned ic = 2; ic <= std::min(options.unroll_factor, 8U) && ic <= maximum; ic *= 2) {
                if (exact && *map.trips % ic) continue;
                const auto work = test * ic + 3;
                consider_search(Shape{1, ic, 0, work, work + ic}, scalar);
            }
        };
        if (map.ordered_only) {
            ordered_search();
            return best;
        }
        scalar_tail = std::max({ordered_slots, term_slots, arithmetic + memory(map.bits / 8, 1, false) + 3});
        scalar_tail += stalls + term_stalls;
        // The first copy keeps the packed data index, its increment
        // and the carriers live. Each later copy adds its own carriers
        // and loads, which all precede the first computation.
        constants = uniforms + 2 * static_cast<unsigned>(map.sequences.size());
        unsigned loads = 0;
        for (unsigned j = map.outputs; j < map.streams.size(); ++j)
            loads += map.transfers(map.streams[j]) * map.streams[j].stride();
        const auto live = std::max({loads, pressure(), map.dot == Map::Dot::None ? 0U : 5U});
        const auto first = constants + map.folds.size() + map.previous.has_value() + live + 1;
        // Single-use literals can be fetched at their use. Bound the
        // live working set separately and charge each reload below.
        unsigned literals = 0;
        if (!map.subscripts.empty())
            for (const auto& r : map.recipes)
                literals += r.kind == RecipeKind::Uniform && map.get(r.source).kind == K::ConstantFloating &&
                            map.uses.uses(r.source).size() == 1;
        const auto extra = loads + map.folds.size();
        std::vector<Shape> shapes;
        for (const auto& w : target.vector_widths()) {
            if (w.bits > limit || !w.supports(target, map.fp, map.bits) || w.bits < map.bits * 2) continue;
            if (map.search() && !map.mask_bits(w.bits)) continue;
            if (!map.conversions.empty() && w.bits != 64) continue;
            if (!w.integer_lanes &&
                (std::ranges::any_of(map.folds, [](const Fold& fold) { return is_comparison(fold.operation); }) ||
                 std::ranges::find(map.recipes, RecipeKind::Compare, &Recipe::kind) != map.recipes.end())) continue;
            auto widths = map.widths;
            while (widths) {
                const auto lane = std::bit_floor(widths);
                if (!w.supports(target, false, lane) || w.bits < lane * 2) break;
                widths ^= lane;
            }
            if (widths) continue;
            const auto vf = w.bits / map.bits * map.inputs_per_lane;
            // No viable main loop can consume a smaller group than its
            // cleanup. Bound both before querying registers and costs.
            if (vf > maximum - map.reserved_tail()) continue;
            registers = packed_output_registers(map.f, map.m, target, options, w.bits);
            // At capacity there is no spare register to keep an
            // input until the second unpack. Extend short loads
            // separately when the target has that form.
            const bool halves = map.split_outputs() && first == registers;
            const auto reloads = first > registers ? static_cast<unsigned>(first - registers) : 0U;
            if (reloads && reloads >= literals) continue;
            auto body = price_body(w.bits, halves);
            if (body) body->work += reloads;
            if (!body && !map.records) continue;
            for (unsigned ic = 1; ic <= options.vector_interleave && ic <= (maximum - map.reserved_tail()) / vf; ++ic) {
                if ((!map.subscripts.empty() || map.previous || map.split_outputs()) && ic > 1) break;
                if (map.search() && ic > 1 && (map.replay() || ic > 4)) break;
                const auto peak = first - reloads + (ic - 1) * (extra + map.search());
                if (peak > registers) break;
                // Runtime rounding needs a power of two. A single
                // constant group needs neither rounding nor a latch.
                if (!std::has_single_bit(ic) && map.trips != vf * ic) continue;
                if (auto s = price(w.bits, ic, peak, body)) {
                    // An in-order core waits for the results of a copy
                    // that stands alone. Two copies cover the latency of
                    // integer lanes. Floating-point chains need them all,
                    // also on the wider cores whose model orders issue.
                    // Each copy of a team holds its intermediate values.
                    const bool ordered = target.in_order() || (map.fp && !target.schedule().empty());
                    const auto team = !ordered || map.search() || map.store_condition ? 1U : map.fp ? ic : 2U;
                    if (peak + (team - 1) * (live - loads) <= registers) s->team = team;
                    shapes.push_back(std::move(*s));
                }
            }
        }
        for (const auto& s : shapes) {
            if (map.search()) {
                if (!exact || *map.trips % s.step() == 0) consider_search(s, scalar);
                continue;
            }
            consider(s, {}, scalar);
            for (const auto& c : shapes) {
                if (c.ic != 1 || c.step() >= s.step() ||
                    (c.vf != s.vf && c.vf * 2 != s.vf)) continue;
                // A fold ends in the cleanup, so the cleanup has to run.
                if (map.trips && (*map.trips - map.reserved_tail()) % s.step() < c.step()) continue;
                consider(s, c, scalar);
            }
        }
        // The target may need more instructions to synthesize a
        // comparison than to test those lanes in order (e.g. SSE2
        // doublewords). Amortize the bounds test in that case too.
        if (!best && map.search() && map.ordered_tests()) ordered_search();
        if (best && tie_trips && !map.trips) best->minimum = std::max(best->minimum, tie_trips);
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
    const hir::TypeId lane{m.unqualified(map.lane_type())};
    struct FoldState {
        const Fold& fold;
        ValueId accumulator;
        std::optional<ValueId> partial{};
    };
    std::vector<FoldState> states{};
    std::vector<std::pair<ValueId, ValueId>> resumed{}; // The next lanes and step of each sequence.
    std::unordered_map<std::uint32_t, ValueId> hoisted{};
    std::vector<ValueId> bases{};
    BlockId entry{pre};
    ValueId trips{}, consumed{}, carried{};
    std::optional<ValueId> run_end{}, prefix_mask{};

    hir::TypeId integer_lane(unsigned bits) const {
        if (bits == map.bits && !map.fp) return lane;
        return *m.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16 :
                          bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
    }

    // Qualified scalar views, including typedefs with reduced alignment,
    // have one arithmetic lane type. Keep alignment on the stream.
    hir::TypeId real_lane(unsigned bits) const {
        if (map.fp && bits == map.bits) return lane;
        return *m.builtin(bits == 32 ? BuiltinType::F32 : BuiltinType::F64);
    }

    hir::TypeId element(const Recipe& r) const {
        if (const auto bits = map.real_width(r.source)) return real_lane(bits);
        return integer_lane(map.lane_bits(r));
    }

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

    ValueId fixed(const Offset& offset) {
        std::optional<ValueId> sum;
        if (offset.constant) sum = b.constant(pre, offset.type, offset.constant);
        for (const auto& [term, minus] : offset.terms) {
            const auto x = convert(pre, invariant(term), offset.type);
            if (!sum && !minus) {
                sum = x;
                continue;
            }
            if (!sum) sum = b.constant(pre, offset.type, 0);
            sum = b.binary(pre, offset.type, minus ? B::Subtract : B::Add, *sum, x);
        }
        return *sum;
    }

    // A failed guard after an index-returning probe resumes at one.
    // No store or fold has to be replayed on this edge.
    bool probed{};

    void require(ValueId condition) {
        const auto passed = b.block();
        const auto effect = entry == pre ? f.blocks[entry.value].terminator.effect
                                         : f.blocks[entry.value].effect;
        b.branch(entry, {passed, header}, effect, condition);
        for (auto iv : map.inductions) {
            const auto start = probed ? b.constant(pre, map.get(iv.phi).type, 1) : iv.start;
            f.values[iv.phi.value].incoming.push_back({entry, start});
        }
        for (const auto& fold : map.folds)
            f.values[fold.phi.value].incoming.push_back({entry, fold.seed});
        if (map.previous)
            f.values[map.previous->phi.value].incoming.push_back({entry, map.previous->seed});
        entry = passed;
    }

    void guard() {
        if (map.pointer_end) {
            const auto first = b.cast(pre, word, C::Reinterpret, map.initial);
            const auto last = b.cast(pre, word, C::Reinterpret, invariant(map.bound));
            const auto bytes = b.binary(pre, word, B::Subtract, last, first);
            auto valid = b.binary(pre, truth, B::UnsignedGreater, last, first);
            trips = bytes;
            if (map.bits > 8) {
                const auto shift = b.constant(pre, word, static_cast<unsigned>(std::countr_zero(map.bits / 8)));
                trips = b.binary(pre, word, B::ShiftRightLogical, bytes, shift);
                const auto low = b.constant(pre, word, map.bits / 8 - 1);
                const auto odd = b.binary(pre, word, B::BitAnd, bytes, low);
                const auto zero = b.constant(pre, word, 0);
                const auto reachable = b.binary(pre, truth, B::Equal, odd, zero);
                valid = b.binary(pre, truth, B::BitAnd, valid, reachable);
            }
            const auto threshold = b.constant(pre, word, plan.minimum);
            const auto enough = b.binary(pre, truth, B::UnsignedGreaterEqual, trips, threshold);
            require(b.binary(pre, truth, B::BitAnd, valid, enough));
        } else if (!map.trips && map.countdown) {
            trips = convert(pre, map.initial, word);
            if (map.through_zero) {
                // A negative initial value skips the loop. Check it in
                // the signed domain before using the unsigned count.
                const auto threshold = b.constant(pre, map.get(map.initial).type, plan.minimum - 1);
                require(b.binary(entry, truth, B::SignedGreaterEqual, map.initial, threshold));
                trips = b.binary(pre, word, B::Add, trips, b.constant(pre, word, 1));
            } else if (map.lower < plan.minimum && map.above_zero) {
                const auto threshold = b.constant(pre, map.get(map.initial).type, plan.minimum);
                require(b.binary(entry, truth, B::SignedGreaterEqual, map.initial, threshold));
            } else if (map.lower < plan.minimum) {
                const auto threshold = b.constant(pre, word, plan.minimum);
                require(b.binary(pre, truth, B::UnsignedGreaterEqual, trips, threshold));
            }
        } else if (!map.trips) {
            const auto limit = invariant(map.bound);
            trips = convert(pre, limit, word);
            const auto first = map.get(map.initial).integer + map.lead;
            if (first) {
                const auto start = b.constant(pre, word, first);
                trips = b.binary(pre, word, B::Subtract, trips, start);
            }
            // An unsigned threshold in the original domain rejects an
            // unreachable != end. Signed comparisons also reject negatives.
            if (map.lower < plan.minimum) {
                const auto threshold = b.constant(pre, map.get(limit).type, first + plan.minimum);
                const auto op = map.test == B::SignedLess ? B::SignedGreaterEqual : B::UnsignedGreaterEqual;
                require(b.binary(entry, truth, op, limit, threshold));
            }
        }
        if (!map.trips && map.extent != UINT64_MAX) {
            const auto extent = b.constant(pre, word, map.extent);
            const auto shorter = b.binary(pre, truth, B::UnsignedLess, trips, extent);
            trips = select(pre, word, shorter, trips, extent);
        }
        if (!map.trips && map.safe_trips != UINT64_MAX) {
            const auto limit = b.constant(pre, word, map.safe_trips);
            require(b.binary(entry, truth, B::UnsignedLessEqual, trips, limit));
        }
        if (!map.wraps.empty()) {
            // The first subscript leaves room for the other passes.
            const auto passes = map.trips ? b.constant(entry, word, *map.trips) : trips;
            const auto last = b.binary(entry, word, B::Subtract, passes, b.constant(entry, word, 1));
            std::optional<ValueId> safe;
            for (auto i : map.wraps) {
                const auto& offset = *map.streams[i].offset;
                const auto width = integer_bits(m, offset.type);
                const auto natural = *m.builtin(width == 8 ? BuiltinType::U8 : width == 16 ? BuiltinType::U16
                                                                             : BuiltinType::U32);
                const auto top = b.constant(entry, natural, mask(width - (offset.extension == C::SignExtend)));
                const auto start = convert(entry, fixed(offset), natural);
                const auto room = convert(entry, b.binary(entry, natural, B::Subtract, top, start), word);
                const auto ok = b.binary(entry, truth, B::UnsignedGreaterEqual, room, last);
                safe = safe ? b.binary(entry, truth, B::BitAnd, *safe, ok) : ok;
            }
            require(*safe);
        }
        for (const auto& stream : map.streams) {
            auto base = invariant(stream.base);
            if (stream.offset) {
                const auto sum = fixed(*stream.offset);
                base = indexed(entry, base, stream.offset->extension
                    ? b.cast(pre, word, *stream.offset->extension, sum) : convert(pre, sum, word));
            }
            if (stream.first) base = indexed(entry, base, b.constant(pre, word, stream.first));
            // Positions and scalar cleanup offsets count complete lanes.
            if (map.joined && stream.access == map.joined->first)
                base = b.cast(entry, m.pointer_to(lane), C::Reinterpret, base);
            bases.push_back(base);
        }
        if (map.checks.empty()) return;
        // Equal strides, all reads before writes. Within one scheduled
        // group the only hazardous byte distances dst-src are [1, span).
        // Test the complement modulo address width, including exact in-place.
        const auto one = b.constant(entry, word, 1);
        const auto span = b.constant(entry, word, plan.main.step() * map.streams[0].bytes - 1);
        std::optional<ValueId> safe;
        for (auto [w, i] : map.checks) {
            const auto dst = b.cast(entry, word, C::Reinterpret, bases[w]);
            const auto src = b.cast(entry, word, C::Reinterpret, bases[i]);
            const auto delta = b.binary(entry, word, B::Subtract, dst, src);
            ValueId ok;
            if (map.records || map.streams[i].bytes != map.streams[0].bytes) {
                // Unequal strides can catch up later in the loop. Require
                // disjoint ranges, not just a safe distance for one group.
                const auto covers = [&](ValueId distance, unsigned bytes) {
                    if (map.trips) {
                        const auto length = b.constant(entry, word, *map.trips * bytes);
                        return b.binary(entry, truth, B::UnsignedGreaterEqual, distance, length);
                    }
                    const auto unit = b.constant(entry, word, bytes);
                    const auto length = b.binary(entry, word, B::Multiply, trips, unit);
                    return b.binary(entry, truth, B::UnsignedGreaterEqual, distance, length);
                };
                const auto after = covers(delta, map.streams[i].step());
                const auto back = b.binary(entry, word, B::Subtract, src, dst);
                const auto before = covers(back, map.streams[w].step());
                ok = b.binary(entry, truth, B::BitAnd, after, before);
            } else {
                const auto offset = b.binary(entry, word, B::Subtract, delta, one);
                ok = b.binary(entry, truth, B::UnsignedGreaterEqual, offset, span);
            }
            safe = safe ? b.binary(entry, truth, B::BitAnd, *safe, ok) : ok;
        }
        require(*safe);
    }

    ValueId splat(hir::TypeId packed, ValueId scalar) {
        ManagedValue v;
        v.kind = K::Splat;
        v.type = packed;
        v.operands = {scalar};
        return b.append(entry, std::move(v));
    }

    // Start each data induction at its own first scalar value. Apply
    // the step modulo lane width, including groups skipped on cleanup.
    std::pair<ValueId, ValueId> progression(Progression seq, const Shape& s, hir::TypeId packed,
                                             bool cleanup) {
        // Compute in a promoted width, which every target multiplies, and
        // without a sign: the steps can pass the last value of the loop.
        const auto wide = *m.builtin(map.bits <= 32 ? BuiltinType::U32 : BuiltinType::U64);
        auto first = convert(entry, invariant(seq.start), wide);
        const auto stride = seq.stride ? convert(entry, invariant(*seq.stride), wide)
                                       : b.constant(entry, wide, 1);
        if (seq.scaled) first = b.binary(entry, wide, B::Multiply, first, stride);
        if (cleanup) {
            const auto offset = convert(entry, consumed, wide);
            const auto delta = b.binary(entry, wide, B::Multiply, offset, stride);
            first = b.binary(entry, wide, B::Add, first, delta);
        }
        const auto insert = [&](ValueId vector, unsigned i, ValueId item) {
            ManagedValue v;
            v.kind = K::InsertElement;
            v.type = packed;
            v.operands = {vector, b.constant(entry, word, i), item};
            return b.append(entry, std::move(v));
        };
        const auto lanes_of = [&](const auto& item) {
            auto vector = splat(packed, b.constant(entry, lane, 0));
            for (unsigned i = 1; i < s.vf; ++i)
                if (const std::uint64_t x = item(i) & mask(map.bits)) vector = insert(vector, i, b.constant(entry, lane, x));
            return vector;
        };
        auto indices = splat(packed, convert(entry, first, lane));
        if (!seq.stride || map.constant(*seq.stride)) {
            const auto step = seq.stride ? map.get(*seq.stride).integer : 1;
            if (map.constant(seq.start) && (!cleanup || map.trips)) {
                auto value = first;
                for (unsigned i = 1; i < s.vf; ++i) {
                    value = b.binary(entry, wide, B::Add, value, stride);
                    indices = insert(indices, i, convert(entry, value, lane));
                }
            } else {
                indices = b.binary(entry, packed, B::Add, indices, lanes_of([&](unsigned i) { return i * step; }));
            }
        } else {
            // An index times its stride starts at zero.
            bool empty = seq.scaled && !cleanup && map.constant(seq.start) && !map.get(seq.start).integer;
            const auto add = [&](ValueId part) {
                indices = empty ? part : b.binary(entry, packed, B::Add, indices, part);
                empty = false;
            };
            auto each = splat(packed, convert(entry, stride, lane));
            if (map.starts(seq, s.vf).product) {
                const auto counter = lanes_of([](unsigned i) { return i; });
                add(b.binary(entry, packed, B::Multiply, counter, each));
            } else {
                for (unsigned k = 0; 1U << k < s.vf; ++k) {
                    if (k) each = b.binary(entry, packed, B::Add, each, each);
                    const auto chosen = lanes_of([k](unsigned i) { return i >> k & 1U ? UINT64_MAX : 0; });
                    add(b.binary(entry, packed, B::BitAnd, each, chosen));
                }
            }
        }
        const auto lanes = b.constant(entry, wide, s.vf);
        const auto increment = convert(entry, b.binary(entry, wide, B::Multiply, stride, lanes), lane);
        return {indices, splat(packed, increment)};
    }

    hir::TypeId mask_type(unsigned vf) {
        const auto type = map.bits == 8 ? BuiltinType::I8 : map.bits == 16 ? BuiltinType::I16
                        : map.bits == 32 ? BuiltinType::I32 : BuiltinType::I64;
        return m.vector_of(*m.builtin(type), vf);
    }

    ValueId select(BlockId block, hir::TypeId type, ValueId test, ValueId yes, ValueId no) {
        ManagedValue choice;
        choice.kind = K::Select;
        choice.type = type;
        choice.operands = {test, yes, no};
        return b.append(block, std::move(choice));
    }

    // Express flipped signs in the IR. Those of constants fold there, and
    // those of invariants leave the loop.
    ValueId compare(BlockId block, unsigned vf, B op, ValueId a, ValueId x) {
        if (map.flips(op, vf * map.bits)) {
            const auto type = map.get(a).type;
            const auto sign = splat(type, b.constant(entry, lane, std::uint64_t{1} << (map.bits - 1)));
            a = b.binary(block, type, B::BitXor, a, sign);
            x = b.binary(block, type, B::BitXor, x, sign);
            op = op == B::UnsignedLess ? B::SignedLess : op == B::UnsignedLessEqual ? B::SignedLessEqual
               : op == B::UnsignedGreater ? B::SignedGreater : B::SignedGreaterEqual;
        }
        return b.binary(block, mask_type(vf), op, a, x);
    }

    ValueId combine(B op, BlockId block, hir::TypeId type, unsigned vf, ValueId a, ValueId x) {
        if (!is_comparison(op)) return b.binary(block, type, op, a, x);
        const bool native = vf == 1 || map.operation_size(O::Extremum, vf * map.bits, map.unsigned_order(op));
        const auto choose = native ? b.binary(block, vf == 1 ? truth : mask_type(vf), op, x, a)
                                   : compare(block, vf, op, x, a);
        return select(block, type, choose, x, a);
    }

    ValueId extract(BlockId block, ValueId vector, unsigned i) {
        ManagedValue element;
        element.kind = K::ExtractElement;
        element.type = lane;
        element.operands = {vector, b.constant(block, word, i)};
        return b.append(block, std::move(element));
    }

    // Each key names one consecutive register of a scalar value.
    using Group = std::unordered_map<std::uint64_t, ValueId>;
    std::uint64_t part(ValueId id, unsigned index, unsigned width = 0) const {
        return map.key(id, width) | (std::uint64_t{index} << 40);
    }

    ValueId packed_op(BlockId body, hir::TypeId type, LaneOp op, ValueId a,
                      std::optional<ValueId> other = {}, unsigned shift = 0) {
        const auto& x = map.get(a);
        if (other && x.kind == K::Intrinsic &&
            (x.intrinsic == LaneOp::SignExtendLow || x.intrinsic == LaneOp::ZeroExtendLow)) {
            const auto& y = map.get(*other);
            // Truncation ignores both extension kinds. Saturation
            // needs the matching extension on each input half.
            const auto inverse = [&](LaneOp ext, LaneOp sign, LaneOp zero) {
                if (ext == sign) return op == LaneOp::TruncateLanes || op == LaneOp::SaturateSigned;
                return ext == zero && (op == LaneOp::TruncateLanes || op == LaneOp::SaturateUnsigned ||
                                       op == LaneOp::SaturateSignedToUnsigned);
            };
            if (y.kind == K::Intrinsic && x.operands == y.operands &&
                inverse(x.intrinsic, LaneOp::SignExtendLow, LaneOp::ZeroExtendLow) &&
                inverse(y.intrinsic, LaneOp::SignExtendHigh, LaneOp::ZeroExtendHigh) &&
                map.get(x.operands[0]).type == type) return x.operands[0];
        }
        ManagedValue v;
        v.kind = K::Intrinsic;
        v.type = type;
        v.intrinsic = op;
        v.operands = {a};
        if (other) v.operands.push_back(*other);
        v.integer = shift;
        return b.append(body, std::move(v));
    }

    static constexpr std::uint64_t pair_bias = 0x7fffffff;

    ValueId wide_dot(BlockId body, hir::TypeId packed, unsigned vf, ValueId a, ValueId c) {
        const auto half = integer_lane(32);
        const auto pairs = m.vector_of(half, 2 * vf);
        if (map.dot == Map::Dot::PairSum) {
            const auto sum = [&](LaneOp ext) {
                const auto x = packed_op(body, pairs, ext, a);
                const auto y = packed_op(body, pairs, ext, c);
                const auto product = b.binary(body, pairs, B::Multiply, x, y);
                return packed_op(body, packed, LaneOp::SignedPairSum, product);
            };
            const auto lo = sum(LaneOp::SignExtendLow);
            const auto hi = sum(LaneOp::SignExtendHigh);
            return b.binary(body, packed, B::Add, lo, hi);
        }
        // A pair lies in [-2^31 + 65536, 2^31]. Adding the bias
        // modulo 2^32 maps this entire interval into unsigned lanes.
        const auto bias = splat(pairs, b.constant(entry, half, pair_bias));
        const auto x = packed_op(body, pairs, LaneOp::SignedPairProducts, a, c);
        const auto y = b.binary(body, pairs, B::Add, x, bias);
        const auto lo = packed_op(body, packed, LaneOp::ZeroExtendLow, y);
        const auto hi = packed_op(body, packed, LaneOp::ZeroExtendHigh, y);
        return b.binary(body, packed, B::Add, lo, hi);
    }

    void resize(BlockId body, const Shape& s, Group& values, const Recipe& r) {
        const auto width = s.vf * map.bits;
        std::vector<ValueId> inputs;
        for (unsigned j = 0; j < map.parts(r.from); ++j)
            inputs.push_back(values.at(part(r.input, j, r.from)));
        const bool cast = r.kind == RecipeKind::Convert;
        const bool to_float = cast && map.real_width(r.source);
        if (cast && !to_float) {
            const auto type = m.vector_of(integer_lane(r.from), width / r.from);
            const auto op = r.operation == O::SaturatingFloatToUnsigned
                ? C::FloatToUnsignedInteger : C::FloatToSignedInteger;
            for (auto& x : inputs) x = b.cast(body, type, op, x);
        }
        map.resize_steps(r, width, [&](Map::Resize step) {
            const auto type = m.vector_of(integer_lane(step.bits), width / step.bits);
            std::vector<ValueId> outputs;
            if (step.bits > r.from) {
                const bool sign = step.op == LaneOp::SignExtendLow;
                for (auto x : inputs) {
                    if (map.gathered(r.input) && step.bits <= map.bits) {
                        outputs.push_back(packed_op(body, type, step.op, x));
                    } else if (step.bits == map.group_bits) {
                        outputs.push_back(b.cast(body, type, sign ? C::SignExtend : C::ZeroExtend, x));
                    } else {
                        outputs.push_back(packed_op(body, type, step.op, x));
                        const auto high = sign ? LaneOp::SignExtendHigh : LaneOp::ZeroExtendHigh;
                        outputs.push_back(packed_op(body, type, high, x));
                    }
                }
            } else {
                const auto apply = [&](B op, std::uint64_t constant) {
                    const auto scalar = b.constant(entry, integer_lane(2 * step.bits), constant);
                    const auto operand = splat(map.get(inputs.front()).type, scalar);
                    for (auto& x : inputs) x = b.binary(body, map.get(x).type, op, x, operand);
                };
                if (step.bias) apply(B::Add, std::uint64_t{1} << (r.shift - 1));
                if (step.shift) apply(B::ShiftRightLogical, r.shift);
                for (unsigned j = 0; j < inputs.size(); j += 2)
                    outputs.push_back(packed_op(body, type, step.op, inputs[j], inputs[j + 1],
                                               step.shift ? 0 : r.shift));
            }
            inputs = std::move(outputs);
            return true;
        });
        if (to_float) {
            const auto type = m.vector_of(element(r), width / map.lane_bits(r));
            const auto op = r.operation == O::SignedLanesToFloat ? C::SignedIntegerToFloat : C::UnsignedIntegerToFloat;
            for (auto& x : inputs) x = b.cast(body, type, op, x);
        }
        for (unsigned j = 0; j < inputs.size(); ++j) values.emplace(part(r.source, j, r.width), inputs[j]);
    }

    struct Carriers {
        ValueId identity{};
        std::vector<ValueId> values;
        std::vector<ValueId> totals{};
    };

    Carriers start_fold(const FoldState& state, const Shape& s, hir::TypeId packed, BlockId body, bool once) {
        const auto& [fold, accumulator, partial] = state;
        if (fold.ordered) {
            const auto chain = once ? accumulator : b.phi(body, lane, {{entry, accumulator}, {body, {}}});
            return {accumulator, {chain}};
        }
        // Idempotent choices can use the incoming value in every lane.
        // For a sum or bit operation include it once after the lanes.
        const bool choice = is_comparison(fold.operation);
        auto scalar = accumulator;
        if (!choice) {
            ManagedValue neutral;
            neutral.kind = map.fp ? K::ConstantFloating : K::ConstantInteger;
            neutral.type = lane;
            if (fold.operation == B::BitAnd) neutral.integer = mask(map.bits);
            scalar = b.append(entry, std::move(neutral));
        }
        const auto identity = splat(packed, scalar);
        const auto first = partial.value_or(identity);
        Carriers result{identity, {}};
        for (unsigned i = 0; i < s.ic; ++i)
            result.values.push_back(once ? first : b.phi(body, packed, {{entry, first}, {body, {}}}));
        return result;
    }

    // Folds the terms of one group into its carrier.
    ValueId accumulate(const Fold& fold, const Shape& s, hir::TypeId packed, BlockId body,
                       ValueId identity, ValueId carrier, const Group& group) {
        if (map.counts_mask(fold)) {
            const auto test = group.at(fold.condition->value);
            const auto count = b.cast(body, packed, C::Reinterpret, test);
            return b.binary(body, packed, B::Subtract, carrier, count);
        }
        auto term = group.at(fold.term.value);
        for (unsigned j = 1; j < map.parts(map.bits); ++j)
            term = combine(fold.operation, body, packed, s.vf, term, group.at(part(fold.term, j)));
        if (fold.mask_term) term = b.cast(body, packed, C::Reinterpret, term);
        if (fold.ordered) {
            for (unsigned i = 0; i < s.vf; ++i) {
                const auto x = extract(body, term, i);
                carrier = fold.term_first ? b.binary(body, lane, B::Add, x, carrier)
                                          : b.binary(body, lane, B::Add, carrier, x);
            }
            return carrier;
        }
        if (fold.condition) {
            const auto test = group.at(fold.condition->value);
            if (fold.zero_identity()) {
                auto bits = b.cast(body, packed, C::Reinterpret, test);
                if (fold.invert) {
                    const auto ones = splat(packed, b.constant(entry, lane, mask(map.bits)));
                    bits = b.binary(body, packed, B::BitXor, bits, ones);
                }
                term = b.binary(body, packed, B::BitAnd, term, bits);
            } else {
                term = select(body, packed, test, fold.invert ? identity : term, fold.invert ? term : identity);
            }
        }
        return combine(fold.operation, body, packed, s.vf, carrier, term);
    }

    // Emit every exit PHI before reducing the first result. Each join
    // has its own value on a path that bypasses this stage.
    void join(const FoldState& state, Carriers& carriers, hir::TypeId packed, BlockId body,
              BlockId done, bool once, bool optional, std::optional<BlockId> hit) {
        const bool ordered = state.fold.ordered;
        const auto initial = ordered ? state.accumulator : state.partial.value_or(carriers.identity);
        if (ordered) carriers.totals = {carriers.totals.back()};
        for (unsigned i = 0; i < carriers.values.size(); ++i) {
            auto& next = carriers.totals[i];
            if (!once) f.values[carriers.values[i].value].incoming.back() = {body, next};
            if (hit) next = b.phi(done, ordered ? lane : packed, {{*hit, carriers.values[i]}, {body, next}});
            else if (optional) next = b.phi(done, ordered ? lane : packed, {{entry, initial}, {body, next}});
        }
    }

    void reduce(FoldState& state, const Shape& s, std::vector<ValueId>& outputs,
                hir::TypeId packed, BlockId done, bool cleanup) {
        auto& [fold, accumulator, partial] = state;
        if (fold.ordered) {
            accumulator = outputs.front();
            return;
        }
        const bool choice = is_comparison(fold.operation);
        // Join independent accumulators before crossing into scalar
        // registers. An odd number of groups leaves one value unpaired.
        for (unsigned stride = 1; stride < s.ic; stride *= 2)
            for (unsigned i = 0; i + stride < s.ic; i += stride * 2)
                outputs[i] = combine(fold.operation, done, packed, s.vf, outputs[i], outputs[i + stride]);
        if (!cleanup && plan.cleanup.vf == s.vf) {
            partial = outputs[0];
            return;
        }
        const auto seed = accumulator;
        for (unsigned i = 0; i < s.vf; ++i) {
            const auto item = extract(done, outputs[0], i);
            accumulator = (choice || fold.mask_term) && !i ? item
                : combine(fold.operation, done, lane, 1, accumulator, item);
        }
        if (fold.mask_term) {
            const auto bit = b.binary(done, lane, B::BitAnd, accumulator, b.constant(done, lane, 1));
            accumulator = combine(fold.operation, done, lane, 1, seed, bit);
        }
    }

    // Compare masks consist of zero and all-one lanes. Pack them in
    // memory order so that a trailing-zero count recovers the index.
    ValueId mask_bits(BlockId block, ValueId vector, unsigned density) {
        ManagedValue op;
        op.kind = K::Intrinsic;
        op.intrinsic = LaneOp::PackMask;
        op.type = *m.builtin(density == 1 ? BuiltinType::U32 : BuiltinType::U64);
        op.operands = {vector};
        op.integer = density;
        return b.append(block, std::move(op));
    }

    ValueId search_test(const Shape& s, BlockId body, BlockId hit, BlockId pass,
                        EffectId effect, ValueId pos, std::span<const Group> groups) {
        const auto type = mask_type(s.vf);
        const auto density = map.mask_bits(s.vf * map.bits);
        std::vector<ValueId> masks;
        std::optional<ValueId> ones;
        for (const auto& values : groups) {
            std::optional<ValueId> mask;
            for (auto test : map.exits) {
                auto x = values.at(test.predicate.value);
                const auto& predicate = map.get(x);
                if (!test.stop_on_true && predicate.kind == K::Binary &&
                    (predicate.binary == B::Equal || predicate.binary == B::NotEqual)) {
                    // Ask for the exit mask directly. In particular a
                    // nonzero continuation needs one comparison with zero.
                    const auto op = predicate.binary == B::Equal ? B::NotEqual : B::Equal;
                    x = b.binary(body, type, op, predicate.operands[0], predicate.operands[1]);
                } else if (!test.stop_on_true) {
                    if (!ones) {
                        const auto element = *m.type(type).element;
                        ones = splat(type, b.constant(entry, element, UINT64_MAX));
                    }
                    x = b.binary(body, type, B::BitXor, x, *ones);
                }
                mask = mask ? b.binary(body, type, B::BitOr, *mask, x) : x;
            }
            masks.push_back(*mask);
        }
        auto any = masks.front();
        for (unsigned i = 1; i < masks.size(); ++i) any = b.binary(body, type, B::BitOr, any, masks[i]);
        auto bits = mask_bits(body, any, density);
        const auto scalar = map.get(bits).type;
        if (prefix_mask) bits = b.binary(body, scalar, B::BitAnd, bits, *prefix_mask);
        const auto zero = b.constant(pre, scalar, 0);
        const auto clear = b.binary(body, truth, B::Equal, bits, zero);
        b.branch(body, {pass, hit}, effect, clear);
        if (map.replay()) return pos;
        // Only the hit path needs the individual masks. Earlier
        // nonempty groups override later ones.
        auto base = b.constant(pre, word, (s.ic - 1) * s.vf);
        for (unsigned i = s.ic - 1; i-- > 0;) {
            const auto candidate = mask_bits(hit, masks[i], density);
            const auto empty = b.binary(hit, truth, B::Equal, candidate, zero);
            bits = select(hit, scalar, empty, bits, candidate);
            base = select(hit, word, empty, base, b.constant(pre, word, i * s.vf));
        }
        ManagedValue count;
        count.kind = K::Intrinsic;
        count.intrinsic = LaneOp::Ctz;
        count.type = *m.builtin(BuiltinType::U32);
        count.operands = {bits};
        auto delta = b.append(hit, std::move(count));
        const auto scale = density * (map.bits / 8);
        if (scale > 1) {
            const auto shift = b.constant(pre, map.get(delta).type, static_cast<unsigned>(std::countr_zero(scale)));
            delta = b.binary(hit, map.get(delta).type, B::ShiftRightLogical, delta, shift);
        }
        delta = convert(hit, delta, word);
        if (s.ic > 1) delta = b.binary(hit, word, B::Add, base, delta);
        return b.binary(hit, word, B::Add, pos, delta);
    }

    void return_index(BlockId at, ValueId pos) {
        auto term = f.blocks[map.returns_index->value].terminator;
        term.value = convert(at, pos, map.get(*term.value).type);
        term.effect = f.blocks[at.value].effect;
        f.blocks[at.value].terminator = std::move(term);
    }

    void scalar_step(BlockId& at, BlockId hit, EffectId& effect, ValueId position,
                     std::unordered_map<std::uint32_t, ValueId>& values, bool update) {
        const auto copy = [&](BlockId original) {
            for (auto id : f.blocks[original.value].values) {
                auto v = map.get(id);
                if (v.kind == K::Phi) continue;
                for (auto& operand : v.operands)
                    if (auto it = values.find(operand.value); it != values.end()) operand = it->second;
                const auto x = v.effect_input ? b.operation(at, std::move(v), effect) : b.append(at, std::move(v));
                values.emplace(id.value, x);
            }
        };
        if (update && !map.sentinel) copy(header);
        for (auto test : map.exits) {
            copy(test.block);
            const auto pass = b.block();
            std::vector<BlockId> successors{hit, pass};
            if (!test.stop_on_true) std::swap(successors[0], successors[1]);
            b.branch(at, successors, effect, values.at(test.predicate.value));
            at = pass;
            effect = f.blocks[at.value].effect;
        }
        if (map.returns_index) return_index(hit, position);
        else resume_scalar(hit, position);
        if (!update) return;
        if (map.update_arm) copy(*map.update_arm);
        copy(map.latch);
    }

    // The scalar shape shares the packed loop's guard, latch and
    // cleanup. Keep every comparison before the next lane's access.
    void ordered_tests(unsigned copies, BlockId& body, EffectId& effect, ValueId pos) {
        for (unsigned i = 0; i < copies; ++i) {
            auto current = pos;
            if (i) current = b.binary(body, word, B::Add, pos, b.constant(pre, word, i));
            std::unordered_map<std::uint32_t, ValueId> values;
            for (const auto& iv : map.inductions)
                values.emplace(iv.phi.value, induction(iv, body, current));
            scalar_step(body, b.block(), effect, current, values, false);
        }
    }

    ValueId word_test(BlockId body, BlockId hit, BlockId pass, ValueId pos, bool word_cursor) {
        const auto& scan = *plan.words;
        const auto step = plan.main.step();
        const auto width = step * map.bits;
        const auto type = integer_lane(width);
        const auto big = map.target.target().data_layout.byte_order == ByteOrder::Big;
        const auto ones = mask(width) / mask(map.bits);
        const auto high = b.constant(entry, type, ones << (map.bits - 1));
        const auto zero = b.constant(entry, type, 0);
        auto effect = f.blocks[body.value].effect;
        std::unordered_map<std::uint32_t, ValueId> inputs;
        const auto read_word = [&](unsigned i) {
            const auto at = word_cursor ? pos : indexed(body, bases[i], pos);
            ManagedValue read;
            read.kind = K::PointerLoad;
            read.type = type;
            read.memory_alignment = width / 8;
            read.operands = {b.cast(body, m.pointer_to(type), C::Reinterpret, at)};
            const auto id = map.streams[i].access;
            read.location = map.get(id).location;
            inputs.emplace(id.value, b.operation(body, std::move(read), effect));
        };
        read_word(0);
        if (bases.size() == 2 && !map.deferred_read) read_word(1);
        const auto broadcast = [&](ValueId id) {
            if (const auto it = inputs.find(id.value); it != inputs.end()) return it->second;
            if (map.constant(id)) return b.constant(entry, type, (map.get(id).integer & mask(map.bits)) * ones);
            auto x = convert(entry, convert(entry, invariant(id), lane), type);
            for (unsigned shift = map.bits; shift < width; shift *= 2) {
                const auto upper = b.binary(entry, type, B::ShiftLeft, x, b.constant(entry, type, shift));
                x = b.binary(entry, type, B::BitOr, upper, x);
            }
            return x;
        };
        auto offset = word_cursor ? b.constant(entry, word, 0) : pos;
        std::optional<ValueId> any;
        for (const auto& test : scan.tests) {
            auto x = inputs.at(test.left.value);
            if (test.right) x = b.binary(body, type, B::BitXor, x, broadcast(*test.right));
            if (test.equal && step == 2 && scan.tests.size() == 1) {
                const auto lower = b.binary(body, type, B::BitAnd, x, b.constant(entry, type, mask(map.bits)));
                const auto upper = b.binary(body, type, B::ShiftRightLogical, x, b.constant(entry, type, map.bits));
                const auto second = b.block();
                const auto a = b.binary(body, truth, B::Equal, big ? upper : lower, zero);
                b.branch(body, {hit, second}, effect, a);
                const auto z = b.binary(second, truth, B::Equal, big ? lower : upper, zero);
                const auto next = b.binary(second, word, B::Add, offset, b.constant(pre, word, 1));
                b.branch(second, {hit, pass}, f.blocks[second.value].effect, z);
                return b.phi(hit, word, {{body, offset}, {second, next}});
            }
            if (test.equal) {
                // Borrow can mark a more significant 1 after a zero.
                // Little endian finds the lower zero first. On big
                // endian set the high bits before subtracting to stop
                // the borrow, then exclude lanes with that bit set.
                const auto biased = big ? b.binary(body, type, B::BitOr, x, high) : x;
                const auto diff = b.binary(body, type, B::Subtract, biased, b.constant(entry, type, ones));
                if (big) {
                    const auto nonzero = b.binary(body, type, B::BitOr, diff, x);
                    x = b.binary(body, type, B::BitXor, nonzero, high);
                } else {
                    const auto inv = b.binary(body, type, B::BitXor, x, b.constant(entry, type, mask(width)));
                    x = b.binary(body, type, B::BitAnd, diff, inv);
                }
                x = b.binary(body, type, B::BitAnd, x, high);
            }
            if (map.deferred_read && &test == &scan.tests.front()) {
                // If any lane stopped, replay in order. Otherwise
                // the source necessarily reads the second input at
                // lane zero, even if a later lane will be skipped.
                const auto clear = b.binary(body, truth, B::Equal, x, zero);
                const auto later = b.block();
                const auto replay = b.block();
                b.branch(body, {later, replay}, effect, clear);
                resume_scalar(replay, pos);
                body = later;
                effect = f.blocks[body.value].effect;
                read_word(1);
            } else any = any ? b.binary(body, type, B::BitOr, *any, x) : x;
        }
        const auto clear = b.binary(body, truth, B::Equal, *any, zero);
        b.branch(body, {pass, hit}, effect, clear);
        auto bits = *any;
        if (scan.count) {
            const bool isolate = !big && *scan.count == LaneOp::Clz;
            if (isolate) {
                const auto neg = b.binary(hit, type, B::Subtract, zero, bits);
                bits = b.binary(hit, type, B::BitAnd, bits, neg);
            }
            ManagedValue count;
            count.kind = K::Intrinsic;
            count.intrinsic = *scan.count;
            count.type = *m.builtin(BuiltinType::U32);
            count.operands = {bits};
            auto delta = convert(hit, b.append(hit, std::move(count)), word);
            const auto shift = b.constant(pre, word, static_cast<unsigned>(std::countr_zero(map.bits)));
            delta = b.binary(hit, word, B::ShiftRightLogical, delta, shift);
            if (isolate) delta = b.binary(hit, word, B::BitXor, delta, b.constant(pre, word, step - 1));
            return b.binary(hit, word, B::Add, offset, delta);
        }
        // Halve the nonempty word at most three times on a machine
        // without a native bit count. Inspect halves in memory order.
        for (auto n = step / 2; n; n /= 2) {
            const auto low = b.binary(hit, type, B::BitAnd, bits, b.constant(hit, type, mask(n * map.bits)));
            const auto top = b.binary(hit, type, B::ShiftRightLogical, bits, b.constant(hit, type, n * map.bits));
            const auto first = big ? top : low;
            const auto empty = b.binary(hit, truth, B::Equal, first, zero);
            const auto next = b.binary(hit, word, B::Add, offset, b.constant(hit, word, n));
            offset = select(hit, word, empty, next, offset);
            if (n > 1) bits = select(hit, type, empty, big ? low : top, first);
        }
        return offset;
    }

    // Load only the original scalar elements. Build vectors lane by
    // lane so that one lane's address dies before computing the next.
    void gather(BlockId body, EffectId& effect, ValueId pos, unsigned vf, Group& values,
                std::vector<ValueId>& destinations) {
        std::unordered_map<std::uint32_t, ValueId> scalar;
        for (unsigned i = 0; i < vf; ++i) {
            const auto lane_id = b.constant(body, word, i);
            for (auto id : map.subscripts) {
                if (map.get(id).kind == K::Phi) {
                    const auto iv = std::ranges::find(map.inductions, id, &Induction::phi);
                    const auto at = i ? b.binary(body, word, B::Add, pos, lane_id) : pos;
                    scalar[id.value] = induction(*iv, body, at);
                    continue;
                }
                auto v = map.get(id);
                for (auto& x : v.operands)
                    x = map.invariant(x) ? invariant(x) : scalar.at(x.value);
                scalar[id.value] = id == map.scatter_index ? b.operation(body, std::move(v), effect)
                                                          : b.append(body, std::move(v));
            }
            if (map.scatter_index)
                destinations.push_back(scalar.at(map.streams.front().subscript->value));
            for (unsigned j = map.outputs; j < map.streams.size(); ++j) {
                const auto& stream = map.streams[j];
                if (!stream.subscript) continue;
                const auto id = stream.access;
                const auto width = stream.bytes * 8;
                const auto element = map.real_width(id) ? real_lane(width) : integer_lane(width);
                const auto address = indexed(body, bases[j], scalar.at(stream.subscript->value));
                ManagedValue read;
                read.kind = K::PointerLoad;
                read.type = element;
                read.operands = {b.cast(body, m.pointer_to(element), C::Reinterpret, address)};
                read.location = map.get(id).location;
                read.memory_alignment = stream.alignment;
                const auto item = b.operation(body, std::move(read), effect);
                auto& vector = values[map.key(id, width)];
                ManagedValue pack;
                pack.kind = i ? K::InsertElement : K::Splat;
                // Fill the low lanes of a native register. Widen only
                // those lanes, keeping the unused suffix unobservable.
                pack.type = m.vector_of(element, vf * map.bits / width);
                if (i) pack.operands = {vector, lane_id, item};
                else pack.operands = {item};
                vector = b.append(body, std::move(pack));
            }
        }
    }

    // A promoted counter and the scalar cursors are still at their
    // initial values during loop setup. At a packed header only the
    // advancing pointers name the first scalar iteration. End their
    // ranges at each cursor's first load, before advancing it.
    void bind_cursors(BlockId block, std::span<const ValueId> pointers = {}) {
        if (f.debug_bindings.empty() || !map.trips || !map.countdown || !map.split_outputs()) return;
        const auto& ids = f.blocks[block.value].values;
        std::vector<DebugBinding> copies;
        for (const auto& binding : f.debug_bindings) {
            if (binding.block != header || !binding.value) continue;
            const auto it = std::ranges::find(map.inductions, *binding.value, &Induction::phi);
            if (it == map.inductions.end()) continue;
            // Only move a binding already established on entry.
            // A local may first acquire the same value in the body.
            const auto start_binding = std::ranges::find_if(f.debug_bindings.rbegin(), f.debug_bindings.rend(),
                [&](const DebugBinding& prior) { return prior.block == pre && prior.variable == binding.variable; });
            if (start_binding == f.debug_bindings.rend() || start_binding->value != it->start) continue;
            if (block == pre) {
                DebugBinding start{binding.variable, it->start, pre, {}, {}};
                for (auto a = ids.rbegin(); a != ids.rend() && start.after.size() < 4; ++a)
                    start.after.push_back(*a);
                if (map.constant(it->start)) {
                    start.value.reset();
                    start.constant = map.get(it->start).integer;
                }
                copies.push_back(std::move(start));
            } else if (it->pointer && !it->stride) {
                for (unsigned j = map.outputs; j < pointers.size(); ++j) {
                    const auto& x = map.streams[j];
                    if (it->start != x.base || x.reverse || x.offset || x.first || !x.fields.empty() ||
                        x.subscript || x.conversion) continue;
                    const auto first = std::ranges::find_if(ids, [&](ValueId id) {
                        const auto& load = map.get(id);
                        if (load.kind != K::PointerLoad) return false;
                        const auto& addr = map.get(load.operands[0]);
                        return addr.id == pointers[j] || (addr.kind == K::Cast && addr.operands[0] == pointers[j]);
                    });
                    if (first == ids.end()) continue;
                    copies.push_back({binding.variable, pointers[j], block, {}, {}});
                    copies.push_back({binding.variable, {}, block, {*first}, {}});
                    break;
                }
            }
        }
        for (auto& copy : copies) f.debug_bindings.push_back(std::move(copy));
    }

    enum class Stage { Main, Cleanup, Prefix, Sentinel };
    void stage(const Shape& s, Stage mode) {
        const bool cleanup = mode == Stage::Cleanup;
        // A known single group needs neither an induction nor a latch.
        const auto step_limit = plan.main.step();
        auto count = map.trips.value_or(map.upper) - map.reserved_tail();
        if (cleanup) count = map.trips ? count % step_limit : step_limit - 1;
        if (count < s.step()) return;
        const bool once = mode == Stage::Prefix || (!run_end && count / s.step() == 1);
        const bool optional = !map.trips && (cleanup ||
            std::max<std::uint64_t>(map.lower, plan.minimum) < step_limit + map.reserved_tail());
        const auto packed = s.vf == 1 || plan.words ? lane : m.vector_of(lane, s.vf);
        const auto first_block = b.block();
        auto body = first_block;
        const auto done = b.block();
        std::optional<BlockId> hit;
        ValueId resume{};
        const auto step = b.constant(pre, word, s.step());
        ValueId end;
        if (run_end) {
            end = *run_end;
        } else if (map.trips) {
            const auto available = *map.trips - map.reserved_tail();
            end = b.constant(pre, word, available - available % s.step());
        } else {
            const auto limit = b.constant(pre, word, ~(std::uint64_t{s.step()} - 1));
            const auto available = map.reserved_tail()
                ? b.binary(pre, word, B::Subtract, trips, b.constant(pre, word, 1)) : trips;
            end = b.binary(pre, word, B::BitAnd, available, limit);
        }
        const auto before = entry == pre ? f.blocks[pre.value].terminator.effect
                                         : f.blocks[entry.value].effect;
        if (optional) {
            const auto more = b.binary(entry, truth, B::UnsignedLess, consumed, end);
            b.branch(entry, {body, done}, before, more);
        } else {
            b.branch(entry, {body}, before);
        }
        // When a scaled index costs an extra instruction, advance the
        // pointers instead. Keep adjacent accesses on the same base so
        // the target can form pairs with writeback. The counter then only
        // ends the loop, and counts down to zero.
        const auto indexed_cost = map.target.target().cost_model.indexed_address;
        const bool advance = map.subscripts.empty() && !map.search() && !once && map.options.ivopts &&
            ((map.split_outputs() && map.countdown) || (indexed_cost && (s.ic > 1 ||
             indexed_cost(map.target, map.bits / 8, s.vf * map.bits / 8) ||
             std::ranges::any_of(s.layouts, &detail::Transpose::structure))));
        // With one word stream use the address itself as the loop
        // counter. Only a hit needs the distance from the first lane.
        const bool word_cursor = plan.words && !once && bases.size() == 1 && map.options.ivopts;
        const auto rest = word_cursor ? indexed(entry, bases.front(), consumed) :
            advance ? b.binary(entry, word, B::Subtract, end, consumed) : consumed;
        const auto pos = once ? consumed : b.phi(body, map.get(rest).type, {{entry, rest}, {body, {}}});
        std::optional<ValueId> keep;
        if (prefix_mask && !once) {
            const auto type = map.get(*prefix_mask).type;
            const auto all = b.constant(pre, type, UINT64_MAX);
            prefix_mask = b.phi(body, type, {{entry, *prefix_mask}, {body, all}});
            keep = all;
        }
        std::vector<ValueId> pointers;
        const auto finish = [&](BlockId last_block, EffectId effect) {
            if (once) {
                b.branch(last_block, {done}, effect);
            } else {
                const auto next = word_cursor ? indexed(last_block, pos, step) :
                    b.binary(last_block, word, advance ? B::Subtract : B::Add, pos, step);
                f.values[pos.value].incoming.back() = {last_block, next};
                if (keep) f.values[prefix_mask->value].incoming.back() = {last_block, *keep};
                const auto last = word_cursor && mode != Stage::Sentinel ? indexed(entry, bases.front(), end) :
                    advance ? b.constant(last_block, word, 0) : end;
                const auto again = mode == Stage::Sentinel ? b.constant(pre, truth, 1)
                    : b.binary(last_block, truth, advance || plan.words ? B::NotEqual : B::UnsignedLess, next, last);
                b.branch(last_block, {first_block, done}, effect, again);
            }
            // The complete peel may still expand a few known passes.
            f.blocks[first_block.value].copies_priced = !map.trips || map.search() || map.split_outputs();
            kill_packed_debug_bindings(f, map.loop, first_block);
            if (advance) bind_cursors(first_block, pointers);
            if (!hit) consumed = end;
            entry = done;
        };
        if (plan.words) {
            const auto found = b.block();
            const auto pass = b.block();
            auto position = word_test(body, found, pass, pos, word_cursor);
            if (word_cursor) {
                const auto start = b.cast(entry, word, C::Reinterpret, bases.front());
                const auto at = b.cast(found, word, C::Reinterpret, pos);
                auto delta = b.binary(found, word, B::Subtract, at, start);
                if (map.bits == 16)
                    delta = b.binary(found, word, B::ShiftRightLogical, delta, b.constant(pre, word, 1));
                position = b.binary(found, word, B::Add, position, delta);
            }
            if (map.returns_index) return_index(found, position);
            else resume_scalar(found, position);
            finish(pass, f.blocks[pass.value].effect);
            return;
        }
        if (s.vf == 1) {
            auto incoming = f.blocks[body.value].effect;
            ordered_tests(s.ic, body, incoming, pos);
            finish(body, incoming);
            return;
        }
        ValueId seeds{}, previous{}, current{};
        if (map.previous) {
            seeds = splat(packed, convert(entry, carried, lane));
            previous = once ? seeds : b.phi(body, packed, {{entry, seeds}, {body, {}}});
        }
        struct Cursor { ValueId first, phi, current, step; };
        std::vector<Cursor> cursors;
        for (auto seq : map.sequences) {
            // A cleanup of the same width goes on with the main loop's lanes.
            const auto [first, increment] = cleanup && !resumed.empty() ? resumed[cursors.size()]
                                                                       : progression(seq, s, packed, cleanup);
            const auto phi = once ? first : b.phi(body, packed, {{entry, first}, {body, {}}});
            cursors.push_back({first, phi, phi, increment});
        }
        const bool resumes = !cleanup && plan.cleanup.vf == s.vf;
        // PHIs must precede all loop-body operations for liveness.
        std::vector<Carriers> carriers;
        for (const auto& state : states)
            carriers.push_back(start_fold(state, s, packed, body, once));
        auto effect = f.blocks[body.value].effect;
        const auto* flat = map.flat && s.layouts.empty() ? &*map.flat : nullptr;
        const auto columns = flat ? map.streams[0].stride() : 1U;
        std::vector<Group> groups(s.ic * columns);
        // A multi-instruction pair frees two inputs per result. Issue
        // independent pairs together and retire the stores in order,
        // without exceeding the live set at the end of the loads.
        const auto clustered = s.ic > 1 && map.store && !map.store_condition && !map.records &&
            map.folds.empty() && map.conversions.empty() && map.streams.size() >= 3 &&
            std::ranges::any_of(map.recipes, [&](const Recipe& r) {
                return r.pair && r.pair->right && r.pair->left != r.pair->right &&
                       map.operation_size(r.operation, s.vf * map.bits, false) > 1;
            });
        std::vector<ManagedValue> deferred;
        const auto memory_type = [&](const Stream& stream) {
            // A load and its truncation can share a scalar ID. The
            // element type of the read still belongs to the stream.
            const auto scalar = map.get(stream.access).kind == K::PointerStore ? lane :
                map.real_width(stream.access) ? real_lane(stream.bytes * 8) : integer_lane(stream.bytes * 8);
            return m.vector_of(scalar, s.lanes() / map.transfers(stream));
        };
        for (auto base : bases) {
            const auto& stream = map.streams[pointers.size()];
            if (stream.subscript) {
                pointers.push_back(base);
                continue;
            }
            const auto scaled = [&](BlockId block, ValueId at) {
                if (stream.reverse) {
                    const auto length = map.trips ? b.constant(pre, word, *map.trips) : trips;
                    const auto remaining = b.binary(block, word, B::Subtract, length, at);
                    return b.binary(block, word, B::Subtract, remaining, b.constant(pre, word, s.step()));
                }
                if (stream.stride() == 1) return at;
                return b.binary(block, word, B::Multiply, at, b.constant(pre, word, stream.stride()));
            };
            const auto pack = memory_type(stream);
            const auto type = stream.conversion ? map.get(base).type : m.pointer_to(pack);
            if (advance) {
                if (cleanup || stream.reverse) base = indexed(entry, base, scaled(entry, consumed));
                const auto start = b.cast(entry, type, C::Reinterpret, base);
                pointers.push_back(b.phi(body, type, {{entry, start}, {body, {}}}));
            } else {
                const auto start = indexed(body, base, scaled(body, pos));
                pointers.push_back(b.cast(body, type, C::Reinterpret, start));
            }
        }
        const auto address = [&](unsigned stream, unsigned group, unsigned part = 0) {
            const auto& access = map.streams[stream];
            if (access.reverse) group = s.ic - 1 - group;
            if (!group && !part) return pointers[stream];
            const auto delta = b.constant(body, word, group * (access.conversion ? s.vf : access.stride() * map.transfers(access)) + part);
            return indexed(body, pointers[stream], delta);
        };
        std::optional<ValueId> bias;
        if (s.products && s.products->bias) {
            std::array<ValueId, 2> input;
            for (unsigned i = 0; i < 2; ++i) {
                ManagedValue v;
                v.kind = K::ConstantFloating;
                v.type = map.lane_type();
                v.integer = (*s.products->bias)[i];
                input[i] = splat(packed, b.append(entry, std::move(v)));
            }
            bias = permute_lanes(f, map.target, {map.bits, true, {s.products->select.data(), s.vf}}, input,
                                 [&](ManagedValue v) { return b.append(entry, std::move(v)); });
        }
        for (auto r : map.recipes) {
            if (s.products) break;
            if (r.kind != RecipeKind::Uniform && r.kind != RecipeKind::IndexTest) continue;
            auto type = element(r);
            ValueId x;
            if (r.kind == RecipeKind::IndexTest) {
                const auto& args = map.get(r.source).operands;
                const auto input = invariant(args[0] == map.index ? args[1] : args[0]);
                const auto wide = map.get(input).type;
                const auto cap = b.constant(entry, wide, mask(map.bits));
                const auto less = b.binary(entry, truth, B::UnsignedLess, input, cap);
                x = select(entry, wide, less, input, cap);
            } else {
                x = invariant(r.source);
            }
            const auto scalar = convert(entry, x, type);
            const auto n = map.registers(r);
            const auto broadcast = splat(m.vector_of(type, map.partial ? s.vf : s.lanes() / n), scalar);
            for (auto& group : groups)
                for (unsigned j = 0; j < n; ++j) group.emplace(part(r.source, j, r.width), broadcast);
        }
        const auto transpose = [&](unsigned j, std::vector<ValueId> inputs) {
            return s.layouts[j].emit(f, map.target, map.bits, map.fp, s.vf, std::move(inputs), [&](ManagedValue v) {
                v.location = map.get(map.streams[j].access).location;
                return b.append(body, std::move(v));
            });
        };
        std::vector<ValueId> destinations;
        if (!map.subscripts.empty()) gather(body, effect, pos, s.vf, groups.front(), destinations);
        for (unsigned j = map.outputs; j < map.streams.size(); ++j) {
            const auto& stream = map.streams[j];
            if (stream.subscript) continue;
            for (unsigned i = 0; i < s.ic; ++i) {
                ManagedValue v;
                v.kind = K::PointerLoad;
                v.type = memory_type(stream);
                v.location = map.get(stream.access).location;
                v.memory_alignment = stream.alignment;
                if (flat) {
                    for (unsigned k = 0; k < columns; ++k) {
                        v.operands = {address(j, i, k)};
                        groups[i * columns + k].emplace(stream.fields[0]->value, b.operation(body, v, effect));
                    }
                    continue;
                }
                if (!stream.fields.empty()) {
                    std::vector<ValueId> inputs;
                    for (unsigned k = 0; k < stream.stride(); ++k) {
                        if (!s.products && s.layouts[j].structure) v.rare.edit().interleave = k ? 0 : stream.stride();
                        v.operands = {address(j, i, k)};
                        inputs.push_back(b.operation(body, v, effect));
                    }
                    const auto output = s.products ? std::move(inputs) : transpose(j, std::move(inputs));
                    for (unsigned k = 0; k < stream.stride(); ++k)
                        if (stream.fields[k]) groups[i].emplace(stream.fields[k]->value, output[k]);
                    continue;
                }
                v.operands = {address(j, i)};
                if (const auto* r = s.halves ? map.half_read(stream.access) : nullptr) {
                    const auto wide = m.vector_of(integer_lane(map.lane_bits(*r)), s.vf / 2);
                    const auto cast = r->lane_op == LaneOp::SignExtendLow ? C::SignExtend : C::ZeroExtend;
                    v.type = m.vector_of(integer_lane(map.bits), s.vf / 2);
                    // The high half starts half a register later.
                    v.memory_alignment = std::min(v.memory_alignment, s.vf * map.bits / 16);
                    const auto base = b.cast(body, m.pointer_to(v.type), C::Reinterpret, v.operands[0]);
                    for (unsigned k = 0; k < 2; ++k) {
                        v.operands = {k ? indexed(body, base, b.constant(pre, word, 1)) : base};
                        const auto x = b.operation(body, v, effect);
                        groups[i].emplace(part(r->source, k, r->width), b.cast(body, wide, cast, x));
                    }
                    continue;
                }
                if (stream.conversion) {
                    // Keep memory in its scalar type. No integer vector
                    // register or in-register endian reinterpretation is needed.
                    v.type = map.get(stream.access).type;
                    const auto cast = map.get(*stream.conversion).cast;
                    const auto low = b.operation(body, v, effect);
                    const auto index = b.constant(body, word, 1);
                    v.operands[0] = indexed(body, v.operands[0], index);
                    const auto high = b.operation(body, std::move(v), effect);
                    ManagedValue pair;
                    pair.kind = K::Splat;
                    pair.type = packed;
                    pair.operands = {b.cast(body, lane, cast, low)};
                    const auto first = b.append(body, pair);
                    pair.kind = K::InsertElement;
                    pair.operands = {first, index, b.cast(body, lane, cast, high)};
                    groups[i].emplace(stream.conversion->value, b.append(body, std::move(pair)));
                    continue;
                }
                for (unsigned k = 0; k < map.transfers(stream); ++k) {
                    if (k) v.operands = {address(j, i, k)};
                    const auto read = b.operation(body, v, effect);
                    const auto name = map.joined && stream.access == map.joined->first
                        ? map.joined->packed : stream.access;
                    groups[i].emplace(part(name, k, map.partial ? 0 : stream.bytes * 8), stream.reverse ? transpose(j, {read})[0] : read);
                }
            }
        }
        std::vector<std::pair<std::size_t, std::size_t>> copies; // The arithmetic of each.
        for (unsigned i = 0; i < groups.size(); ++i) {
            const auto start = f.blocks[body.value].values.size();
            auto& values = groups[i];
            if (s.products) {
                const auto& row = *s.products;
                const auto permute = [&](const LaneMask& mask, std::initializer_list<ValueId> inputs) {
                    return permute_lanes(f, map.target, {map.bits, true, {mask.data(), s.vf}}, inputs,
                        [&](ManagedValue v) { return b.append(body, std::move(v)); });
                };
                for (unsigned k = 0; k < 2; ++k) {
                    std::array<ValueId, 4> operands;
                    for (unsigned j = 0; j < row.arguments(); ++j) {
                        const auto& arg = row.inputs[j];
                        const auto id = map.streams[arg.stream].fields[k];
                        operands[j] = permute(arg.mask, {values.at(id->value)});
                    }
                    const auto left = b.binary(body, packed, B::Multiply, operands[0], operands[1]);
                    ValueId result;
                    if (bias) result = b.binary(body, packed, B::Add, left, *bias);
                    else {
                        const auto right = b.binary(body, packed, B::Multiply, operands[2], operands[3]);
                        const auto sub = b.binary(body, packed, B::Subtract, left, right);
                        const auto add = b.binary(body, packed, B::Add, left, right);
                        result = permute(row.select, {sub, add});
                    }
                    ManagedValue write;
                    write.kind = K::PointerStore;
                    write.type = map.get(*map.store).type;
                    write.location = map.get(*map.store).location;
                    write.memory_alignment = map.streams[0].alignment;
                    write.operands = {address(0, i, k), result};
                    b.operation(body, std::move(write), effect);
                }
                continue;
            }
            unsigned cursor = 0;
            for (auto r : flat ? flat->point : map.recipes) {
                if (r.kind == RecipeKind::Uniform || r.kind == RecipeKind::Read) continue;
                if (r.kind == RecipeKind::Previous) {
                    current = values.at(map.previous->update.value);
                    const std::array inputs{previous, current};
                    const auto mask = detail::previous_lanes(s.vf);
                    const auto slide = permute_lanes(f, map.target, {map.bits, map.fp, {mask.data(), s.vf}}, inputs,
                        [&](ManagedValue op) { return b.append(body, std::move(op)); }, false);
                    values.emplace(r.source.value, slide);
                    continue;
                }
                if (r.kind == RecipeKind::Induction) {
                    auto& c = cursors[cursor++];
                    values.emplace(r.source.value, c.current);
                    if (!once || resumes || i + 1 < s.ic)
                        c.current = b.binary(body, packed, B::Add, c.current, c.step);
                    continue;
                }
                if (r.kind == RecipeKind::Resize || r.kind == RecipeKind::Convert) {
                    if (s.halves && r.kind == RecipeKind::Resize && r.from < map.lane_bits(r)) continue;
                    resize(body, s, values, r);
                    continue;
                }
                if (r.kind == RecipeKind::Quotient) {
                    const auto scalar = element(r);
                    const auto type = m.vector_of(scalar, s.lanes() / map.registers(r));
                    const auto factor = splat(type, b.constant(entry, scalar, r.multiplier));
                    const auto shift = splat(type, b.constant(entry, scalar, r.shift));
                    for (unsigned j = 0; j < map.registers(r); ++j) {
                        auto x = packed_op(body, type, r.lane_op, values.at(part(r.input, j, r.from)), factor);
                        if (r.shift) x = b.binary(body, type, B::ShiftRightLogical, x, shift);
                        values.emplace(part(r.source, j, r.width), x);
                    }
                    continue;
                }
                const auto& source = map.get(r.source);
                if (r.kind == RecipeKind::IndexTest) {
                    const bool left = source.operands[0] == map.index;
                    const auto a = values.at(map.index.value);
                    const auto x = values.at(r.source.value);
                    values.at(r.source.value) = compare(body, s.vf, r.predicate, left ? a : x, left ? x : a);
                    continue;
                }
                const auto pieces = map.registers(r);
                const auto result_type = m.vector_of(element(r), map.partial ? s.vf : s.lanes() / pieces);
                if (r.pair && map.dot != Map::Dot::None) {
                    const auto a = values.at(r.pair->left.value);
                    const auto c = values.at(r.pair->right->value);
                    values.emplace(r.source.value, wide_dot(body, packed, s.vf, a, c));
                    continue;
                }
                if (r.pair) {
                    ManagedValue op;
                    op.kind = K::Intrinsic;
                    op.type = packed;
                    op.location = source.location;
                    using I = IntrinsicOperation;
                    op.intrinsic = r.operation == O::SignedMultiplyHigh ? I::SignedMultiplyHigh :
                                   r.operation == O::UnsignedMultiplyHigh ? I::UnsignedMultiplyHigh :
                                   r.operation == O::SignedPairSum ? I::SignedPairSum :
                                   r.operation == O::UnsignedPairSum ? I::UnsignedPairSum :
                                   r.operation == O::ByteSum ? I::ByteSum :
                                   r.operation == O::ByteDistanceSum ? I::ByteDistanceSum :
                                   r.operation == O::EqualByteCount ? I::EqualByteCount :
                                   r.operation == O::SignedPairProducts ? I::SignedPairProducts :
                                   r.operation == O::SignedFractionalMultiply ? I::SignedFractionalMultiply :
                                   r.operation == O::UnsignedRoundedAverage ? I::UnsignedRoundedAverage :
                                   r.operation == O::UnsignedSaturatingAdd ? I::UnsignedSaturatingAdd :
                                   r.operation == O::SignedAbsoluteDifference ? I::SignedAbsoluteDifference :
                                                                               I::UnsignedAbsoluteDifference;
                    const auto left = values.at(r.pair->left.value);
                    op.operands = {left};
                    if (r.pair->right) op.operands.push_back(values.at(r.pair->right->value));
                    else if (!map.partial)
                        op.operands.push_back(splat(packed, b.constant(entry, lane, 0)));
                    values.emplace(r.source.value, b.append(body, std::move(op)));
                    continue;
                }
                if (r.kind == RecipeKind::SignSelect) {
                    const auto test = *floating_sign_test(f, map.get(source.operands[0]), map.options.fast_math);
                    const auto yes = values.at(source.operands[test.invert ? 2 : 1].value);
                    const auto no = values.at(source.operands[test.invert ? 1 : 2].value);
                    auto sign = values.at(test.left.value);
                    if (test.subtract)
                        sign = b.binary(body, packed, B::Subtract, sign, values.at(test.subtract->value));
                    ManagedValue select;
                    select.kind = K::Intrinsic;
                    select.intrinsic = IntrinsicOperation::SelectNonnegative;
                    select.type = packed;
                    select.operands = {sign, yes, no};
                    values.emplace(r.source.value, b.append(body, std::move(select)));
                    continue;
                }
                for (unsigned j = 0; j < pieces; ++j) {
                    const auto& scalar = map.get(r.source);
                    const auto source_id = r.kind == RecipeKind::Bits || r.kind == RecipeKind::Mask
                        ? r.input : scalar.operands[0];
                    auto x = values.at(part(source_id, j, r.width));
                    if (r.kind == RecipeKind::Mask) {
                        const auto low = b.constant(entry, element(r), mask(r.shift));
                        x = b.binary(body, result_type, B::BitAnd, x, splat(result_type, low));
                    } else if (r.kind == RecipeKind::Bits) {
                        x = packed_op(body, result_type, r.lane_op, x, {}, r.shift);
                    } else if (r.kind == RecipeKind::Binary || r.kind == RecipeKind::Logic) {
                        const auto op = scalar.binary;
                        const auto rhs = scalar.operands[1];
                        auto y = values.at(part(rhs, j, r.width));
                        if (op == B::Multiply && map.constant(rhs) &&
                            map.product_inputs.contains(map.key(scalar.operands[0], map.lane_bits(r)))) {
                            const auto ext = map.get(x).intrinsic;
                            const auto half = map.lane_bits(r) / 2;
                            const auto input = m.vector_of(integer_lane(half), s.vf * map.bits / half);
                            const auto c = b.constant(entry, integer_lane(half), map.get(rhs).integer & mask(half));
                            y = packed_op(body, result_type, ext, splat(input, c));
                        }
                        const auto type = r.kind == RecipeKind::Logic ? mask_type(s.vf) : result_type;
                        x = b.binary(body, type, op, x, y);
                    } else if (r.kind == RecipeKind::Unary) {
                        ManagedValue unary;
                        unary.kind = K::Unary;
                        unary.type = result_type;
                        unary.unary = scalar.unary;
                        unary.operands = {x};
                        x = b.append(body, std::move(unary));
                    } else if (r.kind == RecipeKind::Compare && scalar.kind == K::Unary) {
                        const auto zero = splat(map.get(x).type, b.constant(entry, lane, 0));
                        x = compare(body, s.vf, B::Equal, x, zero);
                    } else if (r.kind == RecipeKind::Compare) {
                        const auto y = values.at(part(scalar.operands[1], j, r.width));
                        if (map.real_width(scalar.operands[0])) {
                            const auto type = *m.builtin(map.lane_bits(r) == 32 ? BuiltinType::I32 : BuiltinType::I64);
                            x = b.binary(body, m.vector_of(type, s.lanes() / pieces), r.predicate, x, y);
                        } else if (const auto sign = map.sign_test(r)) {
                            const auto zero = splat(map.get(x).type, b.constant(entry, lane, 0));
                            x = b.binary(body, mask_type(s.vf), *sign, x, zero);
                        } else if (map.extremum(r, s.vf * map.bits)) {
                            x = b.binary(body, mask_type(s.vf), r.predicate, x, y);
                        } else {
                            x = compare(body, s.vf, r.predicate, x, y);
                        }
                    } else if (r.kind == RecipeKind::Flag) {
                        x = b.cast(body, packed, C::Reinterpret, x);
                        const auto one = b.constant(entry, lane, 1);
                        const auto ones = splat(packed, one);
                        x = b.binary(body, packed, B::BitAnd, x, ones);
                    } else if (r.kind == RecipeKind::Select) {
                        ManagedValue select;
                        select.kind = K::Select;
                        select.type = result_type;
                        select.operands = {x, values.at(part(scalar.operands[1], j, r.width)),
                                           values.at(part(scalar.operands[2], j, r.width))};
                        x = b.append(body, std::move(select));
                    }
                    values.emplace(part(r.source, j, r.width), x);
                }
            }
            if (map.search()) {
                if (i + 1 < groups.size()) continue;
                // Commit no stores or carrier updates until every
                // lane has passed every condition.
                hit = b.block();
                const auto pass = b.block();
                resume = search_test(s, body, *hit, pass, effect, pos, groups);
                if (map.returns_index) {
                    return_index(*hit, resume);
                    hit.reset();
                } else b.branch(*hit, {done}, f.blocks[hit->value].effect);
                body = pass;
                effect = f.blocks[pass.value].effect;
            }
            for (unsigned j = 0; j < states.size(); ++j) {
                auto& c = carriers[j];
                const auto& fold = states[j].fold;
                const auto carrier = fold.ordered && i ? c.totals.back() : c.values[fold.ordered ? 0 : i];
                c.totals.push_back(accumulate(fold, s, packed, body, c.identity, carrier, values));
            }
            copies.emplace_back(start, f.blocks[body.value].values.size());
            if (!map.store) continue;
            ManagedValue v;
            v.kind = K::PointerStore;
            v.type = map.get(*map.store).type;
            v.location = map.get(*map.store).location;
            v.memory_alignment = map.streams[0].alignment;
            if (flat) {
                auto x = values.at(flat->result.value);
                if (flat->fill) {
                    const auto mask = map.fill_mask(s.vf);
                    const std::array inputs{x, values.at(flat->fill->value)};
                    x = permute_lanes(f, map.target, {map.bits, map.fp, {mask.data(), s.vf}}, inputs,
                        [&](ManagedValue op) { return b.append(body, std::move(op)); });
                }
                v.operands = {address(0, i / columns, i % columns), x};
                b.operation(body, v, effect);
                continue;
            }
            if (map.outputs > 1) {
                for (unsigned j = 0; j < map.outputs; ++j) {
                    const auto& stream = map.streams[j];
                    // Forming the address can reallocate the MIR values.
                    const auto destination = address(j, i);
                    const auto& write = map.get(stream.access);
                    v.memory_alignment = stream.alignment;
                    v.location = write.location;
                    v.operands = {destination, values.at(write.operands[1].value)};
                    b.operation(body, v, effect);
                }
                continue;
            }
            const auto& output = map.streams.front();
            if (!output.fields.empty()) {
                std::vector<ValueId> fields;
                if (s.layouts[0].steps.empty()) {
                    for (auto id : map.streams[1].fields) fields.push_back(values.at(id->value));
                } else {
                    for (auto id : output.fields) fields.push_back(values.at(map.get(*id).operands[1].value));
                    fields = transpose(0, std::move(fields));
                }
                for (unsigned k = 0; k < output.stride(); ++k) {
                    if (s.layouts[0].structure) v.rare.edit().interleave = k ? 0 : output.stride();
                    v.operands = {address(0, i, k), fields[k]};
                    b.operation(body, v, effect);
                }
                continue;
            }
            if (map.transfers(output) > 1) {
                for (unsigned j = 0; j < map.transfers(output); ++j) {
                    v.operands = {address(0, i, j), values.at(part(map.result, j))};
                    b.operation(body, v, effect);
                }
                continue;
            }
            if (map.scatter_index) {
                // Repeated indices are valid. Write in source order.
                for (unsigned j = 0; j < s.vf; ++j) {
                    auto x = extract(body, values.at(map.result.value), j);
                    if (map.scalar_cast) {
                        const auto& cast = map.get(*map.scalar_cast);
                        x = b.cast(body, cast.type, cast.cast, x);
                    }
                    v.operands = {indexed(body, bases.front(), destinations[j]), x};
                    b.operation(body, v, effect);
                }
                continue;
            }
            v.operands = {address(0, i), values.at(map.result.value)};
            if (map.store_condition) {
                if (!map.operation_size(O::MaskedStore, s.vf * map.bits, false)) {
                    // Inactive lanes may be unreadable or shared with
                    // another thread. Only access the selected words.
                    const auto mask = mask_bits(body, values.at(map.store_condition->value), 1);
                    const auto type = map.get(mask).type;
                    const auto destination = b.cast(body, m.pointer_to(lane), C::Reinterpret, v.operands[0]);
                    for (unsigned n = 0; n < s.vf; ++n) {
                        const auto bit = b.constant(body, type, std::uint64_t{1} << (n * (map.bits / 8)));
                        const auto test = b.binary(body, type, B::BitAnd, mask, bit);
                        const auto set = b.binary(body, truth, B::NotEqual, test, b.constant(body, type, 0));
                        const auto write = b.block(), next = b.block();
                        b.branch(body, {write, next}, effect, set);
                        const auto at = b.constant(write, word, n);
                        ManagedValue item;
                        item.kind = K::ExtractElement;
                        item.type = lane;
                        item.operands = {v.operands[1], at};
                        const auto scalar = b.append(write, std::move(item));
                        auto store = v;
                        store.operands = {indexed(write, destination, at), scalar};
                        auto out = f.blocks[write.value].effect;
                        b.operation(write, std::move(store), out);
                        b.branch(write, {next}, out);
                        body = next;
                        effect = f.blocks[next.value].effect;
                    }
                    continue;
                }
                v.kind = K::Intrinsic;
                v.intrinsic = IntrinsicOperation::MaskedStore;
                v.operands.push_back(values.at(map.store_condition->value));
            }
            if (const auto conversion = map.streams[0].conversion) {
                const auto type = map.get(*conversion).type;
                const auto cast = map.get(*conversion).cast;
                for (unsigned n = 0; n < s.vf; ++n) {
                    auto write = v;
                    const auto index = b.constant(body, word, n);
                    ManagedValue extract;
                    extract.kind = K::ExtractElement;
                    extract.type = lane;
                    extract.operands = {v.operands[1], index};
                    const auto scalar = b.append(body, std::move(extract));
                    write.operands[1] = b.cast(body, type, cast, scalar);
                    if (n) write.operands[0] = indexed(body, v.operands[0], index);
                    b.operation(body, std::move(write), effect);
                }
                continue;
            }
            if (clustered) deferred.push_back(std::move(v));
            else b.operation(body, std::move(v), effect);
        }
        if (s.team > 1 && !flat && copies.size() > 1) take_turns(body, copies, s.team);
        for (auto& write : deferred) b.operation(body, std::move(write), effect);
        // These PHIs too precede the operations of their block.
        for (const auto& c : cursors)
            if (resumes) resumed.emplace_back(optional ? b.phi(done, packed, {{entry, c.first}, {body, c.current}})
                                                       : c.current, c.step);
        if (map.previous) {
            if (!once) f.values[previous.value].incoming.back().value = current;
            const auto last = optional ? b.phi(done, packed, {{entry, seeds}, {body, current}}) : current;
            carried = extract(done, last, s.vf - 1);
        }
        if (hit) consumed = b.phi(done, word, {{*hit, resume}, {body, end}});
        for (unsigned j = 0; j < states.size(); ++j)
            join(states[j], carriers[j], packed, body, done, once, optional, hit);
        for (unsigned j = 0; j < states.size(); ++j)
            reduce(states[j], s, carriers[j].totals, packed, done, cleanup);
        if (advance) {
            const auto units = b.constant(pre, word, s.ic);
            for (unsigned i = 0; i < pointers.size(); ++i) {
                const auto pointer = pointers[i];
                const auto& stream = map.streams[i];
                const auto increment = stream.reverse ? b.constant(pre, word, -std::uint64_t{s.ic})
                                      : stream.stride() * map.transfers(stream) > 1
                                          ? b.constant(pre, word, s.ic * stream.stride() * map.transfers(stream))
                                      : stream.conversion ? step : units;
                const auto inc = indexed(body, pointer, increment);
                f.values[pointer.value].incoming.back() = {body, inc};
            }
        }
        if (!once)
            for (auto c : cursors) f.values[c.phi.value].incoming.back().value = c.current;
        finish(body, effect);
    }

    // The copies of a team take turns, so that each fills the latencies of
    // the others. One that needs a later value of its predecessor sits out.
    // The stores of the team follow in order.
    void take_turns(BlockId body, const std::vector<std::pair<std::size_t, std::size_t>>& copies, std::size_t team) {
        auto& values = f.blocks[body.value].values;
        const auto old = values;
        const auto at = [&](std::size_t i) { return old.begin() + static_cast<std::ptrdiff_t>(i); };
        auto out = values.begin() + static_cast<std::ptrdiff_t>(copies.front().first);
        std::unordered_set<std::uint32_t> waiting;
        for (std::size_t first = 0; first < copies.size(); first += team) {
            const auto last = std::min(first + team, copies.size());
            auto next = std::vector(copies.begin() + static_cast<std::ptrdiff_t>(first), copies.begin() + static_cast<std::ptrdiff_t>(last));
            for (auto [i, end] : next)
                for (; i < end; ++i) waiting.insert(old[i].value);
            while (!waiting.empty())
                for (auto& [i, end] : next) {
                    if (i == end || std::ranges::any_of(map.get(old[i]).operands, [&](ValueId x) { return waiting.contains(x.value); })) continue;
                    waiting.erase(old[i].value);
                    *out++ = old[i++];
                }
            for (auto c = first; c < last; ++c)
                out = std::copy(at(copies[c].second), c + 1 < copies.size() ? at(copies[c + 1].first) : old.end(), out);
        }
    }

    bool finish_at_exit() const {
        if (map.previous || map.search() || map.reserved_tail() || !map.folds.empty() || !map.trips ||
            (map.checks.empty() && map.wraps.empty())) return false;
        const auto step = plan.cleanup.vf ? plan.cleanup.step() : plan.main.step();
        if (*map.trips % step) return false;
        // A use on an exit PHI edge is recorded in the predecessor.
        // Keep the header as the join if it supplies any live-out value.
        const auto exit = f.blocks[header.value].terminator.successors[1];
        for (auto id : f.blocks[exit.value].values)
            if (map.get(id).kind == K::Phi) return false;
        for (auto iv : map.inductions)
            for (const auto& use : map.uses.uses(iv.phi))
                if (!map.loop.blocks.contains(use.block.value)) return false;
        return true;
    }

    EffectId incoming_effect() const {
        return entry == pre ? f.blocks[entry.value].terminator.effect : f.blocks[entry.value].effect;
    }

    ValueId induction(const Induction& iv, BlockId at, ValueId position) {
        if (iv.pointer) {
            // The scalar remainder resumes in elements, while position
            // counts complete records.
            if (iv.stride) {
                const auto step = b.constant(at, word, map.get(*iv.stride).integer);
                position = b.binary(at, word, B::Multiply, position, step);
            }
            return indexed(at, iv.start, position);
        }
        const auto type = map.get(iv.phi).type;
        const auto start = convert(pre, iv.start, word);
        const auto op = iv.phi == map.index && map.countdown ? B::Subtract : B::Add;
        if (iv.stride) {
            const auto stride = convert(at, invariant(*iv.stride), word);
            position = b.binary(at, word, B::Multiply, position, stride);
        }
        return convert(at, b.binary(at, word, op, start, position), type);
    }

    void resume_scalar(BlockId at, ValueId position) {
        if (map.previous) {
            const auto id = map.previous->phi;
            const auto next = convert(at, carried, map.get(id).type);
            f.values[id.value].incoming.push_back({at, next});
        }
        for (const auto& iv : map.inductions) {
            const auto next = induction(iv, at, position);
            f.values[iv.phi.value].incoming.push_back({at, next});
        }
        for (const auto& state : states) {
            const auto phi = state.fold.phi;
            const auto next = convert(at, state.accumulator, map.get(phi).type);
            f.values[phi.value].incoming.push_back({at, next});
        }
        b.branch(at, {header}, f.blocks[at.value].effect);
    }

    // Execute the prefix in source order. A match resumes before any
    // store or fold in its iteration. The same loop bridges a boundary
    // that cuts through a group of the second input.
    void peel(ValueId aligned, std::optional<ValueId> low = {}) {
        const auto first = b.block();
        const auto ready = b.block();
        const auto hit = b.block();
        if (low) b.branch(entry, {first}, incoming_effect());
        else {
            const auto any = b.binary(entry, truth, B::UnsignedLess, consumed, aligned);
            b.branch(entry, {first, ready}, incoming_effect(), any);
        }
        auto at = first;
        auto effect = f.blocks[at.value].effect;
        const auto position = b.phi(first, word, {{entry, consumed}, {first, {}}});
        std::vector<ValueId> initial;
        std::unordered_map<std::uint32_t, ValueId> values;
        for (auto& state : states) {
            initial.push_back(state.accumulator);
            state.accumulator = b.phi(first, lane, {{entry, state.accumulator}, {first, {}}});
        }
        for (const auto& state : states) {
            const auto id = state.fold.phi;
            values.emplace(id.value, convert(first, state.accumulator, map.get(id).type));
        }
        for (const auto& iv : map.inductions)
            values.emplace(iv.phi.value, induction(iv, first, position));
        scalar_step(at, hit, effect, position, values, true);
        const auto next = b.binary(at, word, B::Add, position, b.constant(pre, word, 1));
        f.values[position.value].incoming.back() = {at, next};
        for (unsigned i = 0; i < states.size(); ++i) {
            auto& state = states[i];
            const auto update = *incoming_from(map.get(state.fold.phi), map.latch);
            const auto it = values.find(update.value);
            const auto x = convert(at, it == values.end() ? update : it->second, lane);
            f.values[state.accumulator.value].incoming.back() = {at, x};
            state.accumulator = b.phi(ready, lane, {{entry, initial[i]}, {at, x}});
        }
        ValueId again;
        if (low) {
            const auto address = b.binary(at, word, B::Add, aligned, next);
            const auto offset = b.binary(at, word, B::BitAnd, address, *low);
            again = b.binary(at, truth, B::NotEqual, offset, b.constant(pre, word, 0));
            aligned = next;
        } else again = b.binary(at, truth, B::UnsignedLess, next, aligned);
        b.branch(at, {first, ready}, effect, again);
        f.blocks[first.value].copies_priced = true;
        kill_packed_debug_bindings(f, map.loop, first);
        consumed = aligned;
        entry = ready;
    }

    // Every fetch in the run belongs to the protection unit of its
    // first active element. The primary address is group-aligned. For
    // an unrelated second address compute the safe run once per unit.
    void guarded_search(const Shape& s) {
        const auto step = s.step();
        const auto bytes = map.bits / 8;
        const auto unit = map.protection() / bytes;
        const auto count = map.trips ? b.constant(pre, word, *map.trips) : trips;
        const auto zero = b.constant(pre, word, 0);
        const auto low = b.constant(pre, word, step - 1);
        const auto size = b.constant(pre, word, step);
        const auto address = [&](unsigned index) {
            auto x = b.cast(entry, word, C::Reinterpret, bases[plan.words ? index : map.guarded[index]]);
            if (bytes > 1) x = b.binary(entry, word, B::ShiftRightLogical, x,
                                        b.constant(pre, word, static_cast<unsigned>(std::countr_zero(bytes))));
            return x;
        };
        const auto primary = address(0);
        if (plan.words) {
            if (plan.words->prefix) {
                auto effect = incoming_effect();
                ordered_tests(plan.words->prefix, entry, effect, zero);
                consumed = b.constant(pre, word, plan.words->prefix);
            }
            // The same scalar prefix must align both words. Different
            // phases keep the original scalar walk.
            if (bases.size() == 2) {
                const auto delta = b.binary(entry, word, B::BitXor, primary, address(1));
                const auto phase = b.binary(entry, word, B::BitAnd, delta, low);
                require(b.binary(entry, truth, B::Equal, phase, zero));
            }
            if (probed && bases.size() == 1) {
                // The first probe already supplied the first iteration.
                // Peel only the remaining lanes up to alignment.
                consumed = b.constant(pre, word, 1);
                const auto distance = b.binary(entry, word, B::Subtract, zero, primary);
                const auto skip = b.binary(entry, word, B::Subtract, distance, consumed);
                const auto rest = b.binary(entry, word, B::BitAnd, skip, low);
                peel(b.binary(entry, word, B::Add, consumed, rest));
            } else peel(primary, low);
            if (map.sentinel && map.extent == UINT64_MAX && map.upper >= mask(m.address_bits)) {
                stage(s, Stage::Sentinel);
                return;
            }
            const auto span = b.binary(entry, word, B::Subtract, count, consumed);
            const auto tail = b.binary(entry, word, B::BitAnd, span, low);
            run_end = b.binary(entry, word, B::Subtract, count, tail);
            stage(s, Stage::Main);
            return;
        }
        std::optional<BlockId> outer;
        std::optional<ValueId> from;
        std::vector<ValueId> totals;
        ValueId stop = count;
        if (plan.mask_prefix) {
            // Guarding the entry already proved at least STEP active
            // elements. A negative initial index in address arithmetic
            // moves to the aligned base. Clear all preceding mask bits.
            const auto skip = b.binary(entry, word, B::BitAnd, primary, low);
            consumed = b.binary(entry, word, B::Subtract, zero, skip);
            const auto density = map.mask_bits(s.vf * map.bits);
            const auto type = *m.builtin(density == 1 ? BuiltinType::U32 : BuiltinType::U64);
            const auto scale = b.constant(pre, word, bytes * density);
            const auto shift = convert(entry, b.binary(entry, word, B::Multiply, skip, scale), type);
            const auto ones = b.constant(pre, type, mask(integer_bits(m, type)));
            prefix_mask = b.binary(entry, type, B::ShiftLeft, ones, shift);
        } else {
            std::optional<ValueId> second;
            if (map.guarded.size() == 2) {
                second = address(1);
                outer = b.block();
                b.branch(entry, {*outer}, incoming_effect());
                from = b.phi(*outer, word, {{entry, zero}, {*outer, {}}});
                for (auto& state : states) {
                    state.accumulator = b.phi(*outer, lane, {{entry, state.accumulator}, {*outer, {}}});
                    totals.push_back(state.accumulator);
                }
                consumed = *from;
                entry = *outer;
            }
            const auto here = b.binary(entry, word, B::Add, primary, consumed);
            const auto neg = b.binary(entry, word, B::Subtract, zero, here);
            auto skip = b.binary(entry, word, B::BitAnd, neg, low);
            if (second) {
                const auto offset = b.binary(entry, word, B::Add, consumed, skip);
                const auto base = b.binary(entry, word, B::Add, *second, offset);
                const auto offset_mask = b.constant(pre, word, unit - 1);
                const auto in_unit = b.binary(entry, word, B::BitAnd, base, offset_mask);
                const auto crosses = b.binary(entry, truth, B::UnsignedGreater, in_unit,
                                               b.constant(pre, word, unit - step));
                const auto extra = select(entry, word, crosses, size, zero);
                skip = b.binary(entry, word, B::Add, skip, extra);
                const auto left = b.binary(entry, word, B::Subtract, count, consumed);
                const auto needed = b.binary(entry, word, B::Add, skip, size);
                const auto enough = b.binary(entry, truth, B::UnsignedGreaterEqual, left, needed);
                const auto tail = b.block();
                const auto proceed = b.block();
                b.branch(entry, {proceed, tail}, f.blocks[entry.value].effect, enough);
                resume_scalar(tail, consumed);
                entry = proceed;
                const auto start = b.binary(entry, word, B::Add, consumed, skip);
                const auto next = b.binary(entry, word, B::Add, *second, start);
                const auto off = b.binary(entry, word, B::BitAnd, next, offset_mask);
                const auto room = b.binary(entry, word, B::Subtract, b.constant(pre, word, unit), off);
                const auto remaining = b.binary(entry, word, B::Subtract, count, start);
                const auto fits = b.binary(entry, truth, B::UnsignedLessEqual, remaining, room);
                const auto phase = b.binary(entry, word, B::BitAnd, next, low);
                const auto aligned = b.binary(entry, truth, B::Equal, phase, zero);
                const auto whole = b.binary(entry, truth, B::BitOr, fits, aligned);
                const auto limit = b.binary(entry, word, B::Add, start, room);
                stop = select(entry, word, whole, count, limit);
            }
            peel(b.binary(entry, word, B::Add, consumed, skip));
        }
        // A full address-width sentinel needs no artificial end test.
        // Split off the only group with inactive lanes. On a miss
        // the next group's first lane is again a source read.
        if (map.sentinel && map.returns_index && prefix_mask && map.upper == mask(m.address_bits)) {
            run_end = b.binary(entry, word, B::Add, consumed, size);
            stage(s, Stage::Prefix);
            prefix_mask.reset();
            stage(s, Stage::Sentinel);
            return;
        }
        // Subtract the residue, even when count + prefix would wrap.
        const auto span = b.binary(entry, word, B::Subtract, stop, consumed);
        const auto tail = b.binary(entry, word, B::BitAnd, span, low);
        run_end = b.binary(entry, word, B::Subtract, stop, tail);
        stage(s, Stage::Main);
        if (outer) {
            const auto clear = b.binary(entry, truth, B::Equal, consumed, *run_end);
            const auto more = b.binary(entry, truth, B::UnsignedLess, *run_end, count);
            const auto again = b.binary(entry, truth, B::BitAnd, clear, more);
            f.values[from->value].incoming.back() = {entry, *run_end};
            for (unsigned i = 0; i < states.size(); ++i)
                f.values[totals[i].value].incoming.back() = {entry, states[i].accumulator};
            const auto done = b.block();
            b.branch(entry, {*outer, done}, f.blocks[entry.value].effect, again);
            f.blocks[outer->value].copies_priced = true;
            entry = done;
        }
    }

    // A shared return may select the original bound, the induction
    // or a constant on the zero-trip edge. Keep this edge separate
    // from a scalar loop whose first test has already succeeded.
    void nonempty(ValueId condition) {
        const auto exit = f.blocks[header.value].terminator.successors[1];
        const auto& owner = f.blocks[exit.value];
        auto term = owner.terminator;
        if (term.kind != TerminatorKind::Return || !term.value || term.in_memory || term.naked_must_tail ||
            term.effect != owner.effect || std::ranges::any_of(owner.values, [&](auto id) {
                return map.get(id).kind != K::Phi && !map.constant(id);
            })) return require(condition);
        auto result = *term.value;
        if (map.uses.definition_block(result) == exit && map.get(result).kind == K::Phi)
            result = *incoming_from(map.get(result), header);
        if (result == map.index || (result == map.bound && map.test != B::SignedLess &&
                                   map.get(result).type == map.get(map.initial).type))
            result = map.initial;
        if (map.constant(result) && !map.get(result).rare->patch_sink) {
            auto copy = map.get(result);
            result = b.append(pre, std::move(copy));
        } else if (map.inside(result) || map.uses.definition_block(result) == exit)
            return require(condition);
        const auto empty = b.block();
        term.value = result;
        term.effect = f.blocks[empty.value].effect;
        f.blocks[empty.value].terminator = std::move(term);
        const auto next = b.block();
        b.branch(entry, {next, empty}, incoming_effect(), condition);
        entry = next;
    }

    void run() {
        bind_cursors(pre);
        const bool complete = finish_at_exit();
        auto& old = f.blocks[header.value];
        std::erase(old.predecessors, pre);
        std::erase_if(f.effects[old.effect.value].incoming,
                      [&](auto e) { return e.predecessor == pre; });
        // A statically short residue with no scalar fallback can still
        // be peeled by the normal fixed-trip cleanup.
        old.copies_priced = map.search() || !map.trips || !map.checks.empty() || !map.wraps.empty() || map.countdown;
        for (auto iv : map.inductions)
            erase_if(f.values[iv.phi.value].incoming,
                          [&](auto e) { return e.predecessor == pre; });
        for (const auto& fold : map.folds) {
            states.push_back({fold, convert(pre, fold.seed, lane)});
            erase_if(f.values[fold.phi.value].incoming, [&](auto e) { return e.predecessor == pre; });
        }
        if (map.previous) {
            carried = map.previous->seed;
            erase_if(f.values[map.previous->phi.value].incoming, [&](auto e) { return e.predecessor == pre; });
        }
        if (plan.test_first) {
            consumed = b.constant(pre, word, 0);
            // Share lane zero with the scalar remainder. It needs only
            // the original nonempty test. Threshold and address guards
            // on a miss resume at lane one. Keeping group alignment may
            // retest the first ordinary read on the packed path.
            if (!map.trips && !map.lower) {
                const auto limit = invariant(map.bound);
                const auto op = map.test == B::SignedLess ? B::SignedGreater : B::NotEqual;
                const auto zero = b.constant(pre, map.get(limit).type, 0);
                nonempty(b.binary(pre, truth, op, limit, zero));
            }
            auto effect = incoming_effect();
            ordered_tests(1, entry, effect, consumed);
            probed = true;
        }
        guard();
        if (!probed) consumed = b.constant(pre, word, 0);
        if (!plan.words && (map.guarded.empty() || plan.main.vf == 1)) {
            stage(plan.main, Stage::Main);
            if (plan.cleanup.vf) stage(plan.cleanup, Stage::Cleanup);
        } else guarded_search(plan.main);
        if (complete) {
            const auto exit = f.blocks[header.value].terminator.successors[1];
            b.branch(entry, {exit}, f.blocks[entry.value].effect);
            return;
        }
        if (map.dot == Map::Dot::Biased) {
            // Remove the bias for exactly the pairs completed by
            // both packed loops. The correction is modulo 2^64.
            const auto u64 = *m.builtin(BuiltinType::U64);
            const auto terms = convert(entry, consumed, u64);
            const auto pairs = b.binary(entry, u64, B::ShiftRightLogical, terms, b.constant(entry, u64, 1));
            const auto bias = b.binary(entry, u64, B::Multiply, pairs, b.constant(entry, u64, pair_bias));
            auto& total = states.front().accumulator;
            const auto corrected = b.binary(entry, u64, B::Subtract, convert(entry, total, u64), bias);
            total = convert(entry, corrected, lane);
        }
        resume_scalar(entry, consumed);
        if (map.replaces_body(plan.main.step())) {
            // Keep the header PHIs for live-out indices. There are no
            // iterations left on the sole incoming path from outside.
            f.blocks[header.value].terminator.value = b.constant(header, truth, 0);
        }
    }
};

// A guarded do/while map has the same test on entry and after each
// decrement. Reuse the latch as a top test so the regular map planner
// can check the forward distance and emit a scalar remainder.
bool vectorize_guarded_map(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                            const CompilerOptions& options, const UseLists& uses,
                            const ManagedModule& managed) {
    const auto nonzero = [&](const ManagedBlock& block) -> std::optional<ValueId> {
        const auto& term = block.terminator;
        if (term.kind != TerminatorKind::ConditionalBranch || !term.value) return {};
        const auto& test = f.values[term.value->value];
        if (test.kind != K::Binary || test.binary != B::NotEqual) return {};
        const auto& zero = f.values[test.operands[1].value];
        if (zero.kind != K::ConstantInteger || zero.integer || zero.integer_high) return {};
        return test.operands[0];
    };
    for (const auto& body : f.blocks) {
        if (body.copies_priced || body.predecessors.size() != 2 ||
            body.terminator.kind != TerminatorKind::Branch || body.id == f.entry) continue;
        const auto& test = f.blocks[body.terminator.successors.front().value];
        if (test.predecessors.size() != 1 || test.copies_priced || test.id == f.entry) continue;
        const auto next = nonzero(test);
        if (!next || test.terminator.successors[0] != body.id) continue;
        const auto entry = body.predecessors[body.predecessors.front() == test.id ? 1 : 0];
        // The guard branches to the body or to a preheader of its own.
        const bool dedicated = f.blocks[entry.value].terminator.kind == TerminatorKind::Branch;
        if (dedicated && f.blocks[entry.value].predecessors.size() != 1) continue;
        const auto& guard = dedicated ? f.blocks[f.blocks[entry.value].predecessors.front().value]
                                      : f.blocks[entry.value];
        const auto initial = nonzero(guard);
        if (!initial || guard.terminator.successors[0] != (dedicated ? entry : body.id)) continue;
        const auto& step = f.values[next->value];
        const auto condition = *test.terminator.value;
        if (step.kind != K::Binary || uses.definition_block(*next) != test.id ||
            uses.definition_block(condition) != test.id ||
            uses.definition_block(f.values[condition.value].operands[1]) == body.id) continue;
        const auto index = step.operands.front();
        const auto& count = f.values[index.value];
        if (count.kind != K::Phi || uses.definition_block(index) != body.id ||
            incoming_from(count, entry) != initial || incoming_from(count, test.id) != next) continue;
        if (std::ranges::any_of(test.values, [&](ValueId id) {
                return id != *next && id != condition && f.values[id.value].kind != K::ConstantInteger;
            })) continue;
        const auto stored = [&](ValueId id) { return f.values[id.value].kind == K::PointerStore; };
        const auto loaded = [&](ValueId id) { return Map::load(f.values[id.value]); };
        if (std::ranges::none_of(body.values, stored) || std::ranges::none_of(body.values, loaded)) continue;

        // At the new exit each induction PHI holds the final update.
        // Reject any other live-out, including the former last inputs.
        std::vector<std::pair<ValueId, ValueId>> updates;
        for (auto id : body.values) {
            const auto& value = f.values[id.value];
            if (value.kind == K::Phi)
                updates.emplace_back(*incoming_from(value, test.id), id);
        }
        const auto closed = [&](ValueId id) {
            for (const auto& use : uses.uses(id)) {
                if (use.block != body.id && use.block != test.id) return false;
                if (use.kind != UseKind::PhiIncoming || uses.definition_block(*use.user) == body.id) continue;
                if (use.block != test.id || std::ranges::none_of(updates,
                        [&](auto pair) { return pair.first == id; })) return false;
            }
            return true;
        };
        if (!std::ranges::all_of(body.values, closed) || !std::ranges::all_of(test.values, closed)) continue;

        // Keep the guard. Its taken edge supplies a dedicated preheader.
        // Moving the PHIs to the test leaves the memory effects in order.
        auto trial = f;
        LoopBuilder builder{trial, m, body.location};
        const auto pre = dedicated ? entry : builder.block();
        auto& preheader = trial.blocks[pre.value];
        auto& header = trial.blocks[test.id.value];
        auto& latch = trial.blocks[body.id.value];
        if (!dedicated) {
            trial.blocks[entry.value].terminator.successors[0] = pre;
            preheader.predecessors.push_back(entry);
            trial.effects[preheader.effect.value].incoming.push_back({entry, guard.terminator.effect});
        }
        builder.branch(pre, {test.id}, dedicated ? preheader.terminator.effect : preheader.effect);
        std::erase(latch.predecessors, entry);
        std::erase_if(trial.effects[latch.effect.value].incoming, [&](auto e) { return e.predecessor == entry; });

        header.values.clear();
        for (const auto& [update, id] : updates) {
            header.values.push_back(id);
            auto& phi = trial.values[id.value];
            phi.incoming = {{pre, *incoming_from(phi, entry)}, {body.id, update}};
            for (const auto& use : uses.uses(update))
                if (use.block == test.id && use.kind == UseKind::PhiIncoming &&
                    uses.definition_block(*use.user) != body.id)
                    trial.values[use.user->value].incoming[use.index].value = id;
        }
        for (auto id : test.values) if (id != *next) header.values.push_back(id);
        std::erase_if(latch.values, [&](ValueId id) { return f.values[id.value].kind == K::Phi; });
        latch.values.push_back(*next);
        trial.values[condition.value].operands[0] = index;
        const CanonicalLoop loop{test.id, pre, {body.id.value, test.id.value}};
        const UseLists trial_uses(trial);
        Map map{trial, m, target, options, loop, trial_uses};
        std::optional<AccessAnalysis> access;
        if (!map.analyze(access) || !map.countdown || cold_preheader(map, managed)) continue;
        const auto plan = Prices{map}.choose(managed);
        if (!plan) continue;
        Emit{trial, m, map, *plan}.run();
        f = std::move(trial);
        return true;
    }
    return false;
}

} // namespace

unsigned planned_map_lanes(const ManagedFunction& f, const hir::Module& m, const Subtarget& target,
                           const CompilerOptions& options, const CanonicalLoop& loop,
                           const ManagedModule& managed) {
    if (m.function(f.source).temperature == hir::FunctionTemperature::Cold) return 0;
    const UseLists uses(f);
    Map map{f, m, target, options, loop, uses};
    std::optional<AccessAnalysis> access;
    if (!map.analyze(access)) {
        // The interleaved builder copies the scalar address graph for
        // each lane. Do not multiply its speculation budget by the width.
        if (options.vector_combine && options.machine_combine && options.machine_dce &&
            options.register_allocation && preferred_vector_bits(target, options, true, 32) >= 128 &&
            exception_behavior(f, m, options.floating_environment) == floating::ExceptionBehavior::Ignore &&
            interleaved_addresses(f, m, target, loop, uses) && !cold_preheader(map, managed)) return 1;
        return 0;
    }
    if (cold_preheader(map, managed)) return 0;
    const auto plan = Prices{map}.choose(managed);
    return plan ? plan->main.lanes() : 0;
}

bool vectorize_loop_maps(ManagedFunction& f, hir::Module& m, const Subtarget& target,
                         const CompilerOptions& options, std::span<const CanonicalLoop> loops,
                         const UseLists& uses, const ManagedModule& managed, bool wide_reductions) {
    if (m.function(f.source).temperature == hir::FunctionTemperature::Cold)
        return false;
    // Plan sibling loops against one set of definitions and aliases.
    // Emission appends blocks and changes the entry and header edges.
    // Defer a loop that would edit one of those same blocks until the
    // caller refreshes the CFG. Original value IDs remain stable.
    std::optional<AccessAnalysis> access;
    std::unordered_set<std::uint32_t> reserved;
    std::vector<std::pair<Map, Plan>> plans;
    for (const auto& loop : loops) {
        if (reserved.contains(loop.preheader.value) || std::ranges::any_of(loop.blocks,
                [&](auto block) { return reserved.contains(block); })) continue;
        Map map{f, m, target, options, loop, uses};
        if (!map.analyze(access, loops) || cold_preheader(map, managed)) continue;
        if (wide_reductions && (map.fp || map.folds.empty() || map.bits <= target.selected_integer_bits())) continue;
        const auto plan = Prices{map}.choose(managed);
        if (!plan) continue;
        reserved.insert(loop.preheader.value);
        reserved.insert(loop.blocks.begin(), loop.blocks.end());
        plans.emplace_back(std::move(map), *plan);
    }
    for (const auto& [map, plan] : plans) Emit{f, m, map, plan}.run();
    if (!plans.empty()) return true;
    return !wide_reductions && options.tree_loop_vectorize && !target.vector_widths().empty() &&
        options.optimize_for == OptimizationGoal::Speed &&
        vectorize_guarded_map(f, m, target, options, uses, managed);
}

} // namespace cross::mir
