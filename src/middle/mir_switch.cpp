// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "middle/mir_lookup.hpp"
#include "middle/mir_profile.hpp"
#include "target/dispatch.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <unordered_set>

namespace cross::mir {
namespace {

using Bin = BinaryOperation;
using Kind = ValueKind;
using Term = TerminatorKind;
using detail::incoming_from;

std::uint64_t mask(unsigned bits) {
    return UINT64_MAX >> (64 - bits);
}

unsigned width(const hir::Module& module, hir::TypeId type) {
    return type == module.builtin(BuiltinType::Bool) ? 8 : detail::integer_bits(module, type);
}

struct Test {
    BlockId block;
    ValueId selector;
    std::uint64_t key;
    BlockId hit, miss;
};

struct Ladder {
    std::vector<Test> tests;
    std::uint64_t base{};
    unsigned span{};
    unsigned bits{};

    unsigned index(const Test& test) const {
        return static_cast<unsigned>((test.key - base) & mask(bits));
    }
};

struct Column {
    hir::TypeId type;
    std::optional<ValueId> phi;
    std::vector<std::uint64_t> entries;
    enum { Linear, Bitmap, Table } kind{Table};
    unsigned bits{};
    std::uint64_t multiplier{}, offset{};
};

struct Destination {
    BlockId block;
    std::vector<std::pair<ValueId, ValueId>> inputs;
    std::uint64_t bitmap{};
};

struct Plan {
    std::optional<BlockId> join;
    std::vector<Column> columns;
    std::vector<Destination> groups;
    std::uint64_t valid{};
};

// A test can disappear only with its comparison and private literals.
// Keep the first block's other definitions, including the selector.
class Switches {
public:
    Switches(const ManagedModule& module, ManagedFunction& f, hir::Module& hir,
             data::Module& data, std::uint64_t hot,
             const Subtarget& target, const CompilerOptions& options,
             const native::JumpTableCosts& costs)
        : module_(module), f_(f), hir_(hir), data_(data), hot_(hot),
          target_(target), options_(options), costs_(costs),
          size_(options.optimize_for == OptimizationGoal::Size ||
                options.optimize_for == OptimizationGoal::MinimumSize),
          word_(target.integer_register_bits()) {}

    void run() {
        if (f_.blocks.size() < 4 || hir_.function(f_.source).naked) return;
        bool changed = false;
        while (convert_one()) {
            prune_unreachable_blocks(f_);
            changed = true;
        }
        if (changed) {
            remove_dead_values(f_, hir_, options_.floating_environment);
            refresh_debug_bindings(f_);
        }
    }

private:
    const ManagedValue& get(ValueId id) const { return f_.values[id.value]; }
    const ManagedBlock& block(BlockId id) const { return f_.blocks[id.value]; }

    std::optional<Test> test(const ManagedBlock& b) const {
        const auto& t = b.terminator;
        if (t.kind != Term::ConditionalBranch || t.successors[0] == t.successors[1]) return {};
        const auto& cmp = get(*t.value);
        if (cmp.kind != Kind::Binary || (cmp.binary != Bin::Equal && cmp.binary != Bin::NotEqual))
            return {};
        auto x = cmp.operands[0], k = cmp.operands[1];
        if (get(x).kind == Kind::ConstantInteger) std::swap(x, k);
        const auto bits = detail::integer_bits(hir_, get(x).type);
        if (!bits || get(k).kind != Kind::ConstantInteger || get(x).type != get(k).type)
            return {};
        const bool eq = cmp.binary == Bin::Equal;
        return Test{b.id, x, get(k).integer & mask(bits), t.successors[!eq], t.successors[eq]};
    }

    bool interior(const ManagedBlock& b, const UseLists& uses) const {
        if (b.id == f_.entry || b.predecessors.size() != 1 ||
            std::ranges::any_of(f_.labels, [&](auto label) { return label.block == b.id; }))
            return false;
        for (auto id : b.values) {
            if (id != b.terminator.value && get(id).kind != Kind::ConstantInteger) return false;
            for (const auto& use : uses.uses(id))
                if (use.block != b.id || use.kind == UseKind::PhiIncoming) return false;
        }
        return true;
    }

    bool convert_one() {
        std::vector<bool> seen(f_.blocks.size());
        std::optional<UseLists> uses;
        for (const auto& root : f_.blocks) {
            if (seen[root.id.value]) continue;
            const auto first = test(root);
            if (!first) continue;
            auto next = test(block(first->miss));
            if (!next || next->selector != first->selector) continue;
            if (!uses) uses.emplace(f_);
            Ladder ladder;
            ladder.tests.push_back(*first);
            seen[root.id.value] = true;
            while (next && next->selector == first->selector && !seen[next->block.value] &&
                   interior(block(next->block), *uses)) {
                ladder.tests.push_back(*next);
                seen[next->block.value] = true;
                next = test(block(next->miss));
            }
            if (ladder.tests.size() < 3 || !range(ladder)) continue;
            Plan plan;
            if (!options_.tree_switch_conversion || !values(ladder, plan, *uses)) {
                plan = {};
                if (!options_.bit_tests || !bits(ladder, plan)) continue;
            }
            rewrite(ladder, plan);
            return true;
        }
        return false;
    }

    // Cut the modular interval at its largest gap. Subtraction in the
    // selector's width handles negative keys and ranges crossing zero.
    bool range(Ladder& l) const {
        l.bits = detail::integer_bits(hir_, get(l.tests.front().selector).type);
        std::vector<std::uint64_t> keys;
        for (const auto& t : l.tests) keys.push_back(t.key);
        std::ranges::sort(keys);
        std::uint64_t high = keys.back(), gap = 0;
        for (auto key : keys) {
            const auto distance = (key - high) & mask(l.bits);
            if (!distance) return false;
            if (distance > gap) {
                l.base = key;
                gap = distance;
            }
            high = key;
        }
        const auto last = (-gap) & mask(l.bits);
        if (last >= 4096 || last >= std::max<std::size_t>(word_, 16 * keys.size())) return false;
        l.span = static_cast<unsigned>(last + 1);
        return true;
    }

    double price(native::SequenceCost cost) const { return size_ ? cost.bytes : cost.cycles; }

    double guard(const Ladder& l) const {
        return price(costs_.range_check) + (l.base ? price(costs_.rebase) : 0);
    }

    double dispatch(const Ladder& l) const {
        const auto n = static_cast<double>(l.tests.size());
        const auto chain = price(costs_.step) * (size_ ? n : (n + 1) / 2);
        if (!options_.jump_tables || (!size_ && l.span > 8 * l.tests.size())) return chain;
        const auto table = price(costs_.dispatch) + (l.base ? price(costs_.rebase) : 0) +
                           l.span * costs_.entry_bytes / (size_ ? 1.0 : 128.0);
        return std::min(chain, table);
    }

    double bitmap_cost(unsigned span, std::uint64_t bitmap) const {
        const unsigned bits = span > 32 ? 64 : 32;
        const auto moves = target_.integer_constant_materialization_cost({bits, bitmap, 0, false});
        return price(costs_.bit_test) + (size_ ? moves * costs_.rebase.bytes : moves);
    }

    // Adjacent labels and the end of the comparison chain can still
    // have empty forwarding blocks here. Keep the actual phi predecessor.
    void follow(BlockId& from, BlockId& to) const {
        for (unsigned steps = 0; steps < 64; ++steps) {
            const auto& b = block(to);
            if (!b.values.empty() || b.terminator.kind != Term::Branch) break;
            from = to;
            to = b.terminator.successors.front();
        }
    }

    // A return is a one-column exit. Otherwise read the input of every
    // phi along this edge, either directly or through a constants-only arm.
    bool row(const UseLists& uses, BlockId from, BlockId arm, Plan& plan,
             unsigned index, unsigned span = 0) const {
        follow(from, arm);
        const auto& b = block(arm);
        const auto& t = b.terminator;
        const auto literal = [&](ValueId id) { return get(id).kind == Kind::ConstantInteger; };
        const bool direct = std::ranges::any_of(b.values, [&](ValueId id) {
            return get(id).kind == Kind::Phi;
        });
        // Bypassing an arm must not strand a definition used beyond
        // its return or outgoing phi edge. Phi uses name the predecessor.
        if (!direct) {
            for (auto id : b.values) {
                if (!literal(id)) return false;
                for (const auto& use : uses.uses(id))
                    if (use.block != arm) return false;
            }
        }
        if (!direct && t.kind == Term::Return && t.value && literal(*t.value)) {
            if (plan.join) return false;
            if (span) plan.columns.push_back({f_.result_type, {}, std::vector<std::uint64_t>(span)});
            plan.columns.front().entries[index] = get(*t.value).integer;
            return true;
        }
        if (!direct && t.kind != Term::Branch) return false;
        const auto join = direct ? arm : t.successors.front();
        if (span) {
            plan.join = join;
            for (auto id : block(join).values)
                if (get(id).kind == Kind::Phi) plan.columns.push_back({get(id).type, id, std::vector<std::uint64_t>(span)});
        }
        if (plan.join != join || plan.columns.empty()) return false;
        for (auto& column : plan.columns) {
            const auto input = incoming_from(get(*column.phi), direct ? from : arm);
            if (!input || !literal(*input)) return false;
            column.entries[index] = get(*input).integer;
        }
        return true;
    }

    bool values(const Ladder& l, Plan& plan, const UseLists& uses) const {
        const auto& last = l.tests.back();
        std::unordered_set<std::uint32_t> arms;
        std::vector<bool> present(l.span);
        for (const auto& t : l.tests) {
            const auto i = l.index(t);
            if (!row(uses, t.block, t.hit, plan, i, plan.columns.empty() ? l.span : 0)) return false;
            present[i] = true;
            arms.insert(t.hit.value);
        }
        // A following dispatch on the result can thread each incoming
        // constant directly to its destination. Materializing a value
        // here would force the second dispatch to run as well.
        if (plan.join && plan.columns.size() == 1) {
            const auto next = test(block(*plan.join));
            if (next && next->selector == plan.columns.front().phi) {
                const auto second = test(block(next->miss));
                if (second && second->selector == next->selector) return false;
            }
        }
        double cost = guard(l);
        if (l.span > l.tests.size()) {
            const auto hole = static_cast<unsigned>(std::ranges::find(present, false) - present.begin());
            if (row(uses, last.block, last.miss, plan, hole)) {
                for (auto& column : plan.columns)
                    for (unsigned i = 0; i < l.span; ++i)
                        if (!present[i]) column.entries[i] = column.entries[hole];
            } else {
                // Test membership before a load when holes must execute the
                // original fallback, just as out-of-range indices do.
                if (!options_.bit_tests || l.span > word_) return false;
                for (const auto& t : l.tests) plan.valid |= UINT64_C(1) << l.index(t);
                cost += bitmap_cost(l.span, plan.valid) + price(costs_.landing);
            }
        }
        const auto unit = size_ ? costs_.rebase.bytes : 1U;
        const auto copies = static_cast<double>(plan.columns.size()) * unit;
        const double original = dispatch(l) + copies * (size_ ? static_cast<double>(arms.size()) : 1);
        double longest = 0;
        for (auto& c : plan.columns) {
            double column = 0;
            const auto bits = width(hir_, c.type);
            if (!bits) return false;
            const auto& entries = c.entries;
            c.offset = entries[0];
            c.multiplier = (entries[1] - c.offset) & mask(bits);
            bool linear = true;
            std::uint64_t all = 0;
            for (unsigned i = 0; i < l.span; ++i) {
                linear &= entries[i] == ((c.offset + c.multiplier * i) & mask(bits));
                all |= entries[i];
            }
            c.bits = all <= UINT8_MAX ? 8 : all <= UINT16_MAX ? 16 : all <= UINT32_MAX ? 32 : 64;
            const auto bytes = c.bits / 8;
            const auto footprint = l.span * bytes;
            const auto table = price(costs_.lookup) + (size_ ? footprint : footprint / 128.0);
            if (linear && (bits <= word_ || c.multiplier <= 1)) {
                c.kind = Column::Linear;
                if (!c.multiplier || c.offset) column += unit;
                if (c.multiplier > 1) {
                    const IntegerOperationCostQuery query{std::max(bits, 32U), false, c.multiplier};
                    column += size_ ? unit * target_.integer_operation_instructions(
                        CostedIntegerOperation::Multiply, query).value_or(2)
                        : target_.integer_operation_cost(CostedIntegerOperation::Multiply, query).value_or(3);
                }
            } else if (all == 1 && l.span <= word_) {
                c.kind = Column::Bitmap;
                c.offset = 0;
                for (unsigned i = 0; i < l.span; ++i) c.offset |= entries[i] << i;
                column = bitmap_cost(l.span, c.offset);
            }
            if (c.kind == Column::Table || (c.kind == Column::Linear && column > table)) {
                if (!target_.memory_access_instructions(options_, {bytes, bytes, false})) return false;
                c.kind = Column::Table;
                column = table;
            }
            // Independent columns share the checked index. Charge the
            // longest result path and one issue slot per additional value.
            if (size_) cost += column;
            else longest = std::max(longest, column);
        }
        if (!size_) cost += longest + copies - 1;
        if (cost > original) return false;
        // The speed price assumes a cache hit. A new read-only table
        // outside the sampled working set may miss on every use. Keep
        // those edges available for arithmetic or control-flow lowering.
        if (!size_ && hot_ && std::ranges::any_of(plan.columns, [](const Column& c) {
                return c.kind == Column::Table;
            })) {
            auto sampling = f_;
            assign_discriminators(sampling);
            const auto counts = sample_block_counts(module_, sampling, hir_);
            if (counts.empty() || counts[l.tests.front().block.value].executions < hot_)
                return false;
        }
        return true;
    }

    Destination destination(BlockId from, BlockId to) const {
        Destination d{to, {}, 0};
        for (auto id : block(to).values)
            if (get(id).kind == Kind::Phi)
                d.inputs.emplace_back(id, *incoming_from(get(id), from));
        return d;
    }

    bool bits(const Ladder& l, Plan& plan) const {
        if (l.span > word_) return false;
        for (const auto& t : l.tests) {
            auto from = t.block, to = t.hit;
            follow(from, to);
            if (to == l.tests.back().miss) return false;
            auto d = destination(from, to);
            auto group = std::ranges::find(plan.groups, d.block, &Destination::block);
            if (group == plan.groups.end()) {
                plan.groups.push_back(std::move(d));
                group = plan.groups.end() - 1;
            } else if (group->inputs != d.inputs) return false;
            group->bitmap |= UINT64_C(1) << l.index(t);
        }
        if (plan.groups.size() == l.tests.size()) return false;
        // Most populous first. If all slots are covered, the last
        // destination needs no test.
        std::stable_sort(plan.groups.begin(), plan.groups.end(), [](const auto& a, const auto& b) {
            return std::popcount(a.bitmap) > std::popcount(b.bitmap);
        });
        double cost = guard(l);
        auto left = l.tests.size();
        for (const auto& group : plan.groups) {
            const auto count = static_cast<unsigned>(std::popcount(group.bitmap));
            if (left == count && l.span == l.tests.size()) break;
            const auto weight = size_ ? 1 : static_cast<double>(left) / static_cast<double>(l.tests.size());
            cost += weight * (bitmap_cost(l.span, group.bitmap) + price(costs_.landing));
            left -= count;
        }
        // The existing range simplifier can combine adjacent labels
        // that share an edge. Compete against one test per run, not
        // one per label, even before that simplification has happened.
        unsigned runs = 0;
        for (const auto& group : plan.groups)
            runs += static_cast<unsigned>(std::popcount(group.bitmap & ~(group.bitmap << 1)));
        const auto chain = price(costs_.step) * (size_ ? runs : (runs + 1) / 2.0);
        return cost < std::min(chain, dispatch(l));
    }

    hir::TypeId unsigned_type(unsigned bits) const {
        return *hir_.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16 :
                             bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
    }

    ValueId convert(detail::LoopBuilder& builder, BlockId b, ValueId input, hir::TypeId type) const {
        const auto source = get(input).type;
        if (source == type) return input;
        const auto from = width(hir_, source), to = width(hir_, type);
        return builder.cast(b, type, from < to ? CastOperation::ZeroExtend :
                            from > to ? CastOperation::Truncate : CastOperation::Reinterpret, input);
    }

    ValueId bit(detail::LoopBuilder& builder, BlockId b, ValueId index, std::uint64_t bitmap,
                unsigned span, bool predicate) const {
        // Every index allowed by the guard must be a valid shift,
        // including indices above the highest set bit of this mask.
        const auto type = unsigned_type(span > 32 ? 64 : 32);
        const auto count = convert(builder, b, index, type);
        const auto word = builder.constant(b, type, bitmap);
        const auto shifted = builder.binary(b, type, Bin::ShiftRightLogical, word, count);
        const auto one = builder.constant(b, type, 1);
        const auto low = builder.binary(b, type, Bin::BitAnd, shifted, one);
        if (!predicate) return low;
        const auto zero = builder.constant(b, type, 0);
        return builder.binary(b, *hir_.builtin(BuiltinType::Bool), Bin::NotEqual, low, zero);
    }

    ValueId lookup(detail::LoopBuilder& builder, BlockId b, ValueId index, EffectId& effect,
                   const Column& c) {
        const auto element = unsigned_type(c.bits);
        const auto& owner = hir_.function(f_.source);
        const auto object = detail::integer_table(hir_, data_, owner, builder.location,
            ".Lcross.switch." + owner.link_symbol + "." + std::to_string(tables_++),
            c.bits, c.entries);
        const auto array = hir_.objects[object.value].type;
        ManagedValue address;
        address.type = hir_.pointer_to(array);
        address.kind = Kind::GlobalAddress;
        address.object = object;
        const auto whole = builder.append(b, std::move(address));
        const auto base = builder.cast(b, hir_.pointer_to(element), CastOperation::Reinterpret, whole);
        const auto offset = convert(builder, b, index, *hir_.builtin(BuiltinType::Uptr));
        ManagedValue load;
        load.type = element;
        load.kind = Kind::IndexedLoad;
        load.memory_alignment = c.bits / 8;
        load.operands = {base, offset};
        return builder.operation(b, std::move(load), effect);
    }

    ValueId result(detail::LoopBuilder& builder, BlockId b, ValueId index, EffectId& effect,
                   const Column& c) {
        if (c.kind == Column::Table) {
            const auto value = lookup(builder, b, index, effect, c);
            return convert(builder, b, value, c.type);
        }
        if (c.kind == Column::Bitmap) {
            const auto value = bit(builder, b, index, c.offset, static_cast<unsigned>(c.entries.size()), false);
            return convert(builder, b, value, c.type);
        }
        if (!c.multiplier) return builder.constant(b, c.type, c.offset);
        // Selectors multiply words, not bytes or halfwords. A step down
        // stays a small negative factor there.
        const auto narrow = width(hir_, c.type);
        const auto bits = std::max(narrow, 32U);
        const auto type = unsigned_type(bits);
        auto value = convert(builder, b, index, type);
        if (c.multiplier != 1) {
            const auto down = narrow < bits && c.multiplier >> (narrow - 1) & 1;
            const auto scale = builder.constant(b, type, down ? (c.multiplier | ~mask(narrow)) & mask(bits) : c.multiplier);
            value = builder.binary(b, type, Bin::Multiply, value, scale);
        }
        if (c.offset) {
            const auto offset = builder.constant(b, type, c.offset);
            value = builder.binary(b, type, Bin::Add, value, offset);
        }
        return convert(builder, b, value, c.type);
    }

    void add_inputs(BlockId from, const Destination& d) {
        for (const auto& [phi, value] : d.inputs)
            f_.values[phi.value].incoming.push_back({from, value});
    }

    void rewrite(const Ladder& l, const Plan& plan) {
        const auto& first = l.tests.front();
        const auto& last = l.tests.back();
        const auto root = first.block;
        const auto fallback = destination(last.block, last.miss);
        const auto& term = block(root).terminator;
        detail::LoopBuilder builder{f_, hir_, term.location};
        // Only the root survives. Drop its original edges now, then
        // unreachable-block pruning will remove all the interior edges.
        for (auto target : term.successors) {
            auto& successor = f_.blocks[target.value];
            std::erase(successor.predecessors, root);
            std::erase_if(f_.effects[successor.effect.value].incoming,
                          [&](auto edge) { return edge.predecessor == root; });
            for (auto id : successor.values)
                if (get(id).kind == Kind::Phi)
                    erase_if(f_.values[id.value].incoming,
                                  [&](auto edge) { return edge.predecessor == root; });
        }
        const auto type = unsigned_type(l.bits);
        auto index = convert(builder, root, first.selector, type);
        if (l.base) {
            const auto base = builder.constant(root, type, l.base);
            index = builder.binary(root, type, Bin::Subtract, index, base);
        }
        const auto upper = builder.constant(root, type, l.span - 1);
        const auto condition = builder.binary(root, *hir_.builtin(BuiltinType::Bool),
                                               Bin::UnsignedLessEqual, index, upper);
        auto b = builder.block();
        builder.branch(root, {b, last.miss}, block(root).terminator.effect, condition);
        add_inputs(root, fallback);
        if (!plan.groups.empty()) {
            for (const auto& group : plan.groups) {
                add_inputs(b, group);
                if (&group == &plan.groups.back() && l.span == l.tests.size()) {
                    builder.branch(b, {group.block}, block(b).effect);
                    break;
                }
                const auto hit = bit(builder, b, index, group.bitmap, l.span, true);
                const auto miss = &group == &plan.groups.back() ? last.miss : builder.block();
                builder.branch(b, {group.block, miss}, block(b).effect, hit);
                if (miss == last.miss) add_inputs(b, fallback);
                b = miss;
            }
            return;
        }
        if (plan.valid) {
            const auto hit = bit(builder, b, index, plan.valid, l.span, true);
            const auto body = builder.block();
            builder.branch(b, {body, last.miss}, block(b).effect, hit);
            add_inputs(b, fallback);
            b = body;
        }
        auto effect = block(b).effect;
        for (const auto& column : plan.columns) {
            const auto value = result(builder, b, index, effect, column);
            if (column.phi) {
                f_.values[column.phi->value].incoming.push_back({b, value});
            } else {
                auto& exit = f_.blocks[b.value].terminator;
                exit.kind = Term::Return;
                exit.location = builder.location;
                exit.effect = effect;
                exit.value = value;
            }
        }
        if (plan.join) builder.branch(b, {*plan.join}, effect);
    }

    const ManagedModule& module_;
    ManagedFunction& f_;
    hir::Module& hir_;
    data::Module& data_;
    std::uint64_t hot_;
    const Subtarget& target_;
    const CompilerOptions& options_;
    const native::JumpTableCosts& costs_;
    bool size_;
    unsigned word_;
    unsigned tables_{};
};

} // namespace

void convert_switches(ManagedModule& module, hir::Module& hir, data::Module& data,
                      const Subtarget& subtarget, const CompilerOptions& options,
                      const native::JumpTableCosts& costs) {
    const auto hot = sample_working_set_count(module, 990);
    for (auto& function : module.functions)
        Switches(module, function, hir, data, hot, function.processor(subtarget), options, costs).run();
}

} // namespace cross::mir
