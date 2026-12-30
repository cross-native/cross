// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace cross::mir {
namespace {

// The operations that end several predecessors of a join, matched from their
// last one backwards. A row holds the value that each predecessor supplies
// where the shared code reads one.
struct Tail {
    struct Row {
        std::vector<ValueId> values;
        // Phis of the join and operands of steps that read it.
        unsigned uses{};
        // A phi of the join has these inputs anyway.
        bool phi{};
        bool taken{};
    };
    struct Step {
        std::vector<ValueId> values;
        std::vector<std::size_t> operands;
        std::vector<std::size_t> arguments;
        unsigned cost{};
    };
    BlockId join;
    std::vector<BlockId> members;
    std::vector<Row> rows;
    std::vector<Step> steps;
    int gain{};
};

class TailSinking {
public:
    TailSinking(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                const CompilerOptions& options, const GroupEffects* effects)
        : function_(function), module_(module), subtarget_(subtarget), options_(options), effects_(effects) {}

    bool run() {
        bool changed = false;
        while (sweep()) changed = true;
        return changed;
    }

private:
    const ManagedValue& value(ValueId id) const { return function_.values[id.value]; }
    bool constant(ValueId id) const {
        return (value(id).kind == ValueKind::ConstantInteger || value(id).kind == ValueKind::ConstantFloating) &&
            !value(id).rare->patch_sink;
    }
    bool same_constant(ValueId a, ValueId b) const {
        return constant(a) && constant(b) && value(a).type == value(b).type &&
            value(a).integer == value(b).integer && value(a).integer_high == value(b).integer_high;
    }
    // Whether one value serves every member: the same one, or equal constants.
    bool common(const Tail::Row& row) const {
        return std::ranges::all_of(row.values, [&](ValueId id) {
            return id == row.values.front() || same_constant(id, row.values.front());
        });
    }

    // One round over the joins of the function. A round changes each block
    // at most once, so its analyses stay valid for the others.
    bool sweep() {
        const auto count = function_.blocks.size();
        const UseLists uses(function_);
        const AccessAnalysis accesses(function_, module_, subtarget_.target(), effects_);
        const auto liveness = block_liveness(function_);
        uses_ = &uses;
        accesses_ = &accesses;
        liveness_ = &liveness;
        position_.assign(function_.values.size(), 0);
        for (const auto& block : function_.blocks)
            for (std::size_t index = 0; index < block.values.size(); ++index)
                position_[block.values[index].value] = index;
        touched_.assign(count, false);
        removed_.clear();
        std::vector<bool> outside(count);
        for (const auto& label : function_.labels) if (label.external) outside[label.block.value] = true;
        outside[function_.entry.value] = true;
        bool changed = false;
        for (std::uint32_t index = 0; index < count; ++index) {
            const BlockId join{index};
            if (touched_[index]) continue;
            const auto tail = best(join);
            if (!tail) continue;
            const bool all = !outside[index] && tail->members.size() == function_.blocks[index].predecessors.size();
            apply(join, *tail, all);
            changed = true;
        }
        remove_effectful_values(function_, removed_);
        return changed;
    }

    bool sinkable(const ManagedValue& op) const {
        if (op.is_volatile_access || op.bit_field_region || op.lane_access || op.rare->patch_sink ||
            op.rare->patch_id || op.rare->interleave || op.call_probe) return false;
        const auto kind = module_.type(op.type).kind;
        switch (op.kind) {
        case ValueKind::SlotAddress: case ValueKind::GlobalAddress: case ValueKind::FunctionAddress:
        case ValueKind::IndexedAddress: case ValueKind::Unary: case ValueKind::Binary: case ValueKind::Cast:
        case ValueKind::Select: case ValueKind::Splat: case ValueKind::ExtractElement:
        case ValueKind::InsertElement: case ValueKind::Intrinsic:
            return !op.effect_output && (op.kind != ValueKind::Intrinsic || op.intrinsic > IntrinsicOperation::MachineNop) &&
                !traps_in_place(op, function_, module_, options_.floating_environment);
        case ValueKind::Call:
            return !op.must_tail && op.effect_output && kind != hir::Type::Kind::Record &&
                kind != hir::Type::Kind::Array && (!op.callee || !module_.function(*op.callee).returns_twice()) &&
                std::ranges::all_of(op.call_arguments, [](const CallArgument& argument) {
                    return argument.value && !argument.cell && !argument.in_memory && !argument.native_piece_count;
                });
        default:
            return (load_kind(op.kind) && kind != hir::Type::Kind::Record && kind != hir::Type::Kind::Array &&
                    !op.partial_update_read && !op.copy_out_read) ||
                (store_kind(op.kind) && !op.aggregate_initializer_store);
        }
    }

    // Whether the operations differ in nothing but the values they read.
    // What the source says about the storage of an access may differ.
    bool matches(const ManagedValue& a, const ManagedValue& b) const {
        return same_operation(a, b) && std::ranges::equal(a.operands, b.operands, [&](ValueId x, ValueId y) {
                return value(x).type == value(y).type;
            }) &&
            std::ranges::equal(a.call_arguments, b.call_arguments, [&](const CallArgument& x, const CallArgument& y) {
                return x.type == y.type && x.unnamed == y.unnamed && value(*x.value).type == value(*y.value).type;
            });
    }

    // Whether OP can run after everything in its block that stays there.
    bool reaches_end(const ManagedValue& op, BlockId block, const std::unordered_set<std::uint32_t>& taken) const {
        if (!op.effect_output) return true;
        const auto& values = function_.blocks[block.value].values;
        const auto access = op.kind == ValueKind::Call ? std::nullopt : accesses_->access(op);
        if (op.kind != ValueKind::Call && !access) return false;
        for (auto index = position_[op.id.value] + 1; index < values.size(); ++index) {
            const auto& next = value(values[index]);
            if (!next.effect_output || taken.contains(next.id.value)) continue;
            if (next.is_volatile_access) return false;
            if (!access) {
                // The call cannot reach a local whose address is not taken.
                if (next.kind == ValueKind::LifetimeEnd && next.slot && !function_.slots[next.slot->value].address_taken) continue;
                return false;
            }
            if (load_kind(next.kind) && load_kind(op.kind)) continue;
            if (load_kind(next.kind) || store_kind(next.kind)) {
                const auto other = accesses_->access(next);
                if (!other || accesses_->may_alias(*access, *other)) return false;
            } else if ((next.kind == ValueKind::LifetimeStart || next.kind == ValueKind::LifetimeEnd) && next.slot) {
                if (accesses_->may_touch(*next.slot, *access)) return false;
            } else {
                return false;
            }
        }
        return true;
    }

    // The registers of an integer.
    unsigned words(hir::TypeId type) const {
        if (module_.type(type).kind != hir::Type::Kind::Builtin || hir::is_floating(module_, type)) return 1;
        const auto bytes = hir::natural_size(module_, type, subtarget_.target()).value_or(1);
        return static_cast<unsigned>(std::max<std::uint64_t>(1, bytes * 8U / subtarget_.selected_integer_bits()));
    }

    // The instructions that OP takes in each member.
    unsigned cost(const ManagedValue& op) const {
        const auto folds = [&](ValueId address) {
            return std::ranges::all_of(uses_->uses(address), [&](const ValueUse& use) {
                if (!use.user || use.kind != UseKind::Operand) return false;
                const auto kind = value(*use.user).kind;
                return kind == ValueKind::PointerLoad || (kind == ValueKind::PointerStore && use.index == 0);
            });
        };
        switch (op.kind) {
        case ValueKind::Cast:
            if (op.cast == CastOperation::Reinterpret || op.cast == CastOperation::Truncate) return 0;
            if (op.cast == CastOperation::ZeroExtend) {
                // A load extends its result, and a word operation the rest of its register.
                auto source = op.operands.front();
                while (value(source).kind == ValueKind::Cast && value(source).cast == CastOperation::ZeroExtend)
                    source = value(source).operands.front();
                const auto bytes = hir::natural_size(module_, value(source).type, subtarget_.target());
                if (load_kind(value(source).kind) || (bytes == 4 && subtarget_.selected_integer_bits() == 64)) return 0;
            }
            return words(op.type);
        case ValueKind::SlotAddress:
            return folds(op.id) ? 0 : 1;
        case ValueKind::IndexedAddress:
            return constant(op.operands[1]) && folds(op.id) ? 0 : 1;
        case ValueKind::Call:
            return 1;
        default:
            return store_kind(op.kind) ? words(value(op.operands[op.kind == ValueKind::PointerStore]).type) : words(op.type);
        }
    }

    // What a member pays to have a value where a new phi reads it.
    unsigned supply(const Tail& tail, ValueId id) const {
        const auto& source = value(id);
        // A phi of a type that no register file holds passes through memory.
        if (hir::is_floating(module_, source.type) &&
            hir::natural_size(module_, source.type, subtarget_.target()).value_or(0) > 8) return 2;
        if (constant(id)) return 1;
        // The operation that read it here could address through it.
        const bool folded = source.kind == ValueKind::IndexedAddress || source.kind == ValueKind::SlotAddress ||
            (options_.risc_cisc_balance > 50 && load_kind(source.kind));
        return folded || lives_on(tail, id) ? 1 : 0;
    }

    // Whether something other than the tail still needs the value behind it,
    // perhaps the member itself around a loop.
    bool lives_on(const Tail& tail, ValueId id) const {
        return liveness_->live_in[tail.join.value].contains(id.value);
    }

    // The instructions saved, in units. Of equal tails the one with fewer
    // new phis is better.
    static constexpr int unit = 64;
    int score(const Tail& tail) const {
        const auto members = static_cast<int>(tail.members.size());
        int saved = 0, phis = 0;
        for (const auto& step : tail.steps) {
            saved += static_cast<int>(step.cost) * (members - 1);
            // Every member forms a constant argument and copies one that lives
            // on. Another common one can be in its register already.
            for (const auto row : step.arguments)
                if (const auto id = tail.rows[row].values.front(); common(tail.rows[row]) &&
                    (constant(id) || lives_on(tail, id))) saved += members - 1;
        }
        for (const auto& row : tail.rows) {
            if (row.taken || row.phi || common(row)) continue;
            ++phis;
            for (const auto id : row.values) saved -= static_cast<int>(supply(tail, id));
        }
        return saved * unit - phis;
    }

    std::size_t add_row(Tail& tail, std::vector<ValueId> values) const {
        const auto found = std::ranges::find(tail.rows, values, &Tail::Row::values);
        const auto index = static_cast<std::size_t>(found - tail.rows.begin());
        if (found == tail.rows.end()) tail.rows.push_back({std::move(values)});
        ++tail.rows[index].uses;
        return index;
    }

    // Takes the operations of VALUES into the tail, then those that supply
    // them, if fewer instructions remain. Another reader of the same values
    // can be what pays: TOGETHER tries those too.
    bool take(Tail& tail, const std::vector<ValueId>& values, std::optional<std::size_t> row, bool together = true) const {
        const auto& first = value(values.front());
        if (!sinkable(first)) return false;
        std::unordered_set<std::uint32_t> taken;
        for (const auto& step : tail.steps) for (const auto id : step.values) taken.insert(id.value);
        const auto expected = row ? tail.rows[*row].uses : 0U;
        for (std::size_t index = 0; index < values.size(); ++index) {
            const auto id = values[index];
            if (id.value >= uses_->value_count() || uses_->definition_block(id) != tail.members[index] ||
                uses_->uses(id).size() != expected || taken.contains(id.value)) return false;
            const auto& op = value(id);
            if (!sinkable(op) || !matches(first, op) || !reaches_end(op, tail.members[index], taken)) return false;
        }
        auto trial = tail;
        if (row) trial.rows[*row].taken = true;
        Tail::Step step;
        step.values = values;
        step.cost = cost(first);
        std::vector<std::size_t> sources;
        const auto read = [&](auto operand) {
            std::vector<ValueId> inputs;
            for (const auto id : values) inputs.push_back(operand(value(id)));
            sources.push_back(add_row(trial, std::move(inputs)));
            return sources.back();
        };
        for (std::size_t index = 0; index < first.operands.size(); ++index)
            step.operands.push_back(read([&](const ManagedValue& op) { return op.operands[index]; }));
        for (std::size_t index = 0; index < first.call_arguments.size(); ++index)
            step.arguments.push_back(read([&](const ManagedValue& op) { return *op.call_arguments[index].value; }));
        trial.steps.push_back(std::move(step));
        for (const auto source : sources) (void)take_row(trial, source, together);
        if (together && score(trial) <= score(tail))
            for (std::size_t other = 0; other < trial.rows.size(); ++other) (void)take_row(trial, other, false);
        if (score(trial) <= score(tail) || std::ranges::any_of(trial.rows, [&](const Tail::Row& r) {
                const auto kind = module_.type(value(r.values.front()).type).kind;
                return !r.taken && !r.phi && !common(r) &&
                    (kind == hir::Type::Kind::Record || kind == hir::Type::Kind::Array);
            })) return false;
        tail = std::move(trial);
        return true;
    }

    bool take_row(Tail& tail, std::size_t row, bool together = true) const {
        if (tail.rows[row].taken || common(tail.rows[row])) return false;
        const auto inputs = tail.rows[row].values;
        return take(tail, inputs, row, together);
    }

    // The last operation of BLOCK that stays there and has an effect but no reader.
    std::optional<ValueId> last_effect(BlockId block, const Tail& tail, std::size_t member) const {
        const auto& values = function_.blocks[block.value].values;
        for (auto index = values.size(); index-- > 0;) {
            const auto& op = value(values[index]);
            if (!op.effect_output || std::ranges::any_of(tail.steps, [&](const Tail::Step& step) {
                    return step.values[member] == op.id;
                })) continue;
            if (op.kind == ValueKind::LifetimeEnd) continue;
            return op.id;
        }
        return std::nullopt;
    }

    std::optional<Tail> match(BlockId join, std::vector<BlockId> members) const {
        Tail tail;
        tail.join = join;
        const auto& block = function_.blocks[join.value];
        for (const auto id : block.values) {
            const auto& phi = value(id);
            if (phi.kind != ValueKind::Phi) break;
            std::vector<ValueId> inputs;
            for (const auto member : members)
                inputs.push_back(std::ranges::find(phi.incoming, member, &PhiIncoming::predecessor)->value);
            if (std::ranges::any_of(inputs, [&](ValueId input) { return input.value >= uses_->value_count(); }))
                return std::nullopt;
            tail.rows[add_row(tail, std::move(inputs))].phi = true;
        }
        const bool split = members.size() != block.predecessors.size();
        tail.members = std::move(members);
        for (bool progress = true; progress;) {
            progress = false;
            for (std::size_t row = 0; row < tail.rows.size(); ++row) progress |= take_row(tail, row);
            std::vector<ValueId> last;
            for (std::size_t index = 0; index < tail.members.size(); ++index)
                if (const auto op = last_effect(tail.members[index], tail, index)) last.push_back(*op);
            if (last.size() == tail.members.size()) progress |= take(tail, last, std::nullopt);
        }
        // Another block needs another jump.
        tail.gain = score(tail) - (split ? unit : 0);
        return tail.gain > 0 ? std::optional(std::move(tail)) : std::nullopt;
    }

    // What an operation and those it reads in its block look like.
    std::string shape(ValueId id, BlockId block, unsigned depth) const {
        if (constant(id)) return 'c' + std::to_string(value(id).integer);
        if (id.value >= uses_->value_count() || uses_->definition_block(id) != block || !sinkable(value(id))) return "v";
        const auto& op = value(id);
        auto result = '(' + std::to_string(static_cast<unsigned>(op.kind)) + ':' + std::to_string(op.type.value) + ':' +
            std::to_string(static_cast<unsigned>(op.binary)) + ':' + std::to_string(static_cast<unsigned>(op.cast)) + ':' +
            std::to_string(op.integer) + ':' + std::to_string(op.callee ? op.callee->value + 1 : 0) + ':' +
            std::to_string(op.slot ? op.slot->value + 1 : 0) + ':' + std::to_string(op.object ? op.object->value + 1 : 0);
        for (const auto operand : op.operands) result += ',' + (depth ? shape(operand, block, depth - 1) : "v");
        return result + ')';
    }

    // The largest saving at a join: over all its direct predecessors, or
    // over those whose values or last effects have one shape.
    std::optional<Tail> best(BlockId join) const {
        const auto& block = function_.blocks[join.value];
        std::vector<BlockId> members;
        for (const auto id : block.predecessors) {
            const auto& from = function_.blocks[id.value];
            if (id != join && !touched_[id.value] && from.terminator.kind == TerminatorKind::Branch) members.push_back(id);
        }
        if (members.size() < 2) return std::nullopt;
        std::map<std::string, std::vector<BlockId>> groups;
        unsigned number = 0;
        for (const auto id : block.values) {
            const auto& phi = value(id);
            if (phi.kind != ValueKind::Phi) break;
            ++number;
            for (const auto member : members) {
                const auto input = std::ranges::find(phi.incoming, member, &PhiIncoming::predecessor)->value;
                for (const auto depth : {0U, 2U})
                    if (const auto form = shape(input, member, depth); form.starts_with('('))
                        groups[std::to_string(number) + '.' + std::to_string(depth) + form].push_back(member);
            }
        }
        const Tail none;
        for (const auto member : members)
            if (const auto op = last_effect(member, none, 0))
                for (const auto depth : {0U, 2U})
                    if (const auto form = shape(*op, member, depth); form.starts_with('('))
                        groups[std::to_string(depth) + form].push_back(member);
        std::vector<std::vector<BlockId>> sets{std::move(members)};
        for (auto& [form, group] : groups)
            if (group.size() > 1 && std::ranges::find(sets, group) == sets.end()) sets.push_back(std::move(group));
        std::ranges::stable_sort(sets, std::greater{}, &std::vector<BlockId>::size);
        std::optional<Tail> result;
        constexpr std::size_t trials = 24;
        for (std::size_t index = 0; index < std::min(sets.size(), trials); ++index)
            if (auto tail = match(join, std::move(sets[index])); tail && (!result || tail->gain > result->gain))
                result = std::move(tail);
        return result;
    }

    void apply(BlockId join, const Tail& tail, bool all) {
        for (const auto member : tail.members) touched_[member.value] = true;
        touched_[join.value] = true;
        const auto into = all ? join : join_predecessors(function_, join, tail.members);
        std::vector<std::optional<ValueId>> shared(tail.rows.size());
        std::vector<std::pair<ValueId, std::size_t>> replaced;
        for (const auto id : function_.blocks[into.value].values) {
            const auto& phi = value(id);
            if (phi.kind != ValueKind::Phi) break;
            std::vector<ValueId> inputs;
            for (const auto member : tail.members)
                inputs.push_back(std::ranges::find(phi.incoming, member, &PhiIncoming::predecessor)->value);
            const auto row = static_cast<std::size_t>(
                std::ranges::find(tail.rows, inputs, &Tail::Row::values) - tail.rows.begin());
            if (tail.rows[row].taken) replaced.push_back({id, row});
            else if (!shared[row]) shared[row] = id;
        }
        if (!function_.debug_bindings.empty()) {
            std::unordered_set<std::uint32_t> gone;
            for (const auto& step : tail.steps) for (const auto id : step.values) gone.insert(id.value);
            const auto moved = [&](ValueId id) { return gone.contains(id.value); };
            preserve_debug_positions(function_, moved);
            discard_debug_values(function_, moved);
        }
        std::vector<ValueId> results;
        for (const auto& step : tail.steps) {
            const auto id = step.values.front();
            move_to_block_start(function_, id, tail.members.front(), into);
            for (const auto other : std::span(step.values).subspan(1)) {
                const auto& same = value(other);
                auto& op = function_.values[id.value];
                removed_.insert(other.value);
                // A shared suffix has no single source statement.
                // Stopping at one arm here would show its later assignments.
                if (same.moved_expression || op.location.file != same.location.file ||
                    op.location.line != same.location.line) op.moved_expression = true;
                if (op.inline_site != same.inline_site) op.inline_site.reset();
                if (op.type_classes != same.type_classes || op.access_record != same.access_record ||
                    op.access_offset != same.access_offset || op.access_begin != same.access_begin ||
                    op.access_end != same.access_end) {
                    op.type_classes = 0;
                    op.access_record.reset();
                    op.access_offset.reset();
                    op.access_begin = op.access_end = 0;
                }
            }
            results.push_back(id);
        }
        // A row that a step produces, by the order of the steps.
        for (std::size_t row = 0; row < tail.rows.size(); ++row) {
            if (!tail.rows[row].taken) continue;
            const auto step = std::ranges::find_if(tail.steps, [&](const Tail::Step& item) {
                return item.values == tail.rows[row].values;
            });
            shared[row] = results[static_cast<std::size_t>(step - tail.steps.begin())];
        }
        const auto serve = [&](std::size_t row) {
            if (shared[row]) return *shared[row];
            const auto& values = tail.rows[row].values;
            if (std::ranges::all_of(values, [&](ValueId id) { return id == values.front(); }))
                return *(shared[row] = values.front());
            auto source = value(values.front());
            source.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
            auto& list = function_.blocks[into.value].values;
            auto at = list.begin();
            if (constant(values.front()) && common(tail.rows[row])) {
                at = std::ranges::find_if(list, [&](ValueId id) { return value(id).kind != ValueKind::Phi; });
            } else {
                ManagedValue phi;
                phi.id = source.id;
                phi.kind = ValueKind::Phi;
                phi.type = source.type;
                phi.location = source.location;
                for (std::size_t index = 0; index < values.size(); ++index)
                    phi.incoming.push_back({tail.members[index], values[index]});
                source = std::move(phi);
            }
            list.insert(at, source.id);
            shared[row] = source.id;
            function_.values.push_back(std::move(source));
            return *shared[row];
        };
        for (std::size_t index = 0; index < tail.steps.size(); ++index) {
            const auto& step = tail.steps[index];
            for (std::size_t operand = 0; operand < step.operands.size(); ++operand) {
                const auto input = serve(step.operands[operand]);
                function_.values[results[index].value].operands[operand] = input;
            }
            for (std::size_t argument = 0; argument < step.arguments.size(); ++argument) {
                const auto input = serve(step.arguments[argument]);
                function_.values[results[index].value].call_arguments[argument].value = input;
            }
        }
        ValueReplacements replacements;
        for (const auto& [phi, row] : replaced) {
            replacements.add(phi, *shared[row]);
            std::erase(function_.blocks[into.value].values, phi);
        }
        replacements.apply(function_);
    }

    ManagedFunction& function_;
    const hir::Module& module_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    const GroupEffects* effects_;
    const UseLists* uses_{};
    const AccessAnalysis* accesses_{};
    const BlockLiveness* liveness_{};
    std::vector<std::size_t> position_;
    std::vector<bool> touched_;
    std::unordered_set<std::uint32_t> removed_;
};

} // namespace

bool sink_common_tails(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                       const CompilerOptions& options, const GroupEffects* effects) {
    return !module.function(function.source).naked && TailSinking(function, module, subtarget, options, effects).run();
}

} // namespace cross::mir
