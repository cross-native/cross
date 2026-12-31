// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/list_schedule.hpp"
#include "backend/native/register_file.hpp"
#include "backend/native/variable_locations.hpp"

#include <iterator>
#include <utility>

namespace cross::native::scheduler {

using Word = machine::Instruction;
using Bundle = std::span<Word>;
using Graph = ScheduleGraph;
using Pressure = SchedulePressure<2>;
using Counts = Pressure::Counts;
using Mask = Pressure::Mask;
using Sequence = std::array<unsigned, Graph::capacity>;

struct Score {
    unsigned cycles{};
    unsigned data_wait{};
    unsigned address_wait{};

    bool operator==(const Score&) const = default;

    bool no_worse(const Score& other) const {
        return cycles <= other.cycles && data_wait <= other.data_wait && address_wait <= other.address_wait;
    }

    bool improves(const Score& other) const {
        return cycles < other.cycles && no_worse(other);
    }
};

enum class Order { Original, PreserveMemory, IndependentLoads };

struct Plan {
    Score score;
    Sequence order{};
};

// Pressure and priority are evaluated on the same issue prefix. An
// optional fixed consumer contributes to height but never enters the list.
template<class Op, class Latency, class Ordered, class Priority, class Issue>
bool list(std::span<const Op> ops, unsigned count, Pressure* pressure,
          Latency latency, Ordered ordered, Priority priority, Issue issue) {
    const auto graph = Graph::build(ops, latency, ordered);
    return graph.schedule(count, priority, [&](unsigned i) {
        issue(i);
        if (pressure) pressure->issue(ops[i].reads, ops[i].writes);
    }, [&](unsigned i) {
        return !pressure || pressure->fits(ops[i].reads, ops[i].writes);
    });
}

// In-order issue. Dependence latency may depend on the input port
// (address, accumulator, etc.) and an adjacent forwarding path.
template<class Op, class Model>
Plan plan(const Model& model, std::span<const Op> ops, unsigned count, Order order,
          Pressure* pressure = nullptr) {
    struct Result { unsigned cycle{}; unsigned index{}; };
    struct Start { unsigned cycle; bool address; };
    std::array<Result, 64> writers{};
    Plan result;
    auto& score = result.score;
    unsigned length = 0;
    unsigned cycle = 0;
    const Op* first = nullptr;
    typename Model::State state{};
    const auto start = [&](unsigned i) {
        const auto& op = ops[i];
        Start next{first && model.pair(*first, op) ? cycle : score.cycles + 1, false};
        next.cycle = std::max(next.cycle, model.ready(state, op));
        for (Mask m = op.reads; m; m &= m - 1) {
            const auto reg = static_cast<unsigned>(std::countr_zero(m));
            const auto def = writers[reg];
            if (!def.cycle) continue;
            const auto bit = Mask{1} << reg;
            const bool adjacent = length && result.order[length - 1] == def.index;
            const auto ready = def.cycle + model.latency(ops[def.index], op, bit, adjacent);
            if (ready > next.cycle) next = {ready, (op.address & bit) != 0};
        }
        if (next.cycle > cycle) next.cycle = std::max(next.cycle, score.cycles + 1);
        return next;
    };
    const auto issue = [&](unsigned i) {
        const auto next = start(i);
        if (next.cycle > score.cycles + 1)
            (next.address ? score.address_wait : score.data_wait) += next.cycle - score.cycles - 1;
        const auto& op = ops[i];
        first = next.cycle == cycle ? nullptr : &op;
        cycle = next.cycle;
        score.cycles = std::max(score.cycles, model.issue(state, op, cycle, pressure && i < count));
        for (Mask m = op.writes; m; m &= m - 1)
            writers[static_cast<unsigned>(std::countr_zero(m))] = {cycle, i};
        result.order[length++] = i;
    };
    if (order != Order::Original) {
        const auto priority = [&](unsigned i) {
            const auto* previous = length ? &ops[result.order[length - 1]] : nullptr;
            return std::pair{start(i).cycle, model.priority(state, ops[i], previous)};
        };
        if (!list(ops, count, pressure,
                  [&](const Op& a, const Op& b, Mask bits) { return model.latency(a, b, bits, false); },
                  [&](const Op& a, const Op& b) { return model.ordered(a, b, order); },
                  priority, issue)) return {};
    } else
        for (unsigned i = 0; i < count; ++i) issue(i);
    if (count < ops.size()) issue(count);
    return result;
}

template<class Op, class Bank>
bool prepare(Pressure& pressure, std::span<const Op> ops, const LiveSet& live, Counts limit, Bank bank) {
    Mask out = 0;
    bool fits = true;
    live.each([&](std::size_t id) {
        const auto bit = pressure.value(static_cast<unsigned>(id), bank(id));
        if (!bit) fits = false;
        out |= bit;
    });
    return fits && pressure.prepare(ops, out, limit);
}

template<class Op, class Model, class Bank>
bool plan_values(const Model& model, std::span<const Op> ops, unsigned count, Pressure& pressure,
                 const LiveSet& out, Counts limit, Bank bank, bool single_cycle, Sequence& order) {
    const auto original = plan(model, ops, count, Order::Original).score;
    if (!original.data_wait && !original.address_wait) return false;
    if (!prepare(pressure, ops.first(count), out, limit, bank)) return false;
    const auto next = plan(model, ops, count, Order::PreserveMemory, &pressure);
    if (!next.score.cycles || !next.score.improves(original) ||
        (!single_cycle && next.score.cycles + 1 == original.cycles) ||
        (next.score.data_wait == original.data_wait && next.score.address_wait == original.address_wait))
        return false;
    order = next.order;
    return true;
}

template<class Op, class Model>
Plan plan_words(const Model& model, std::span<const Op> ops, unsigned count, Score original) {
    auto best = plan(model, ops, count, Order::PreserveMemory);
    if (!best.score.improves(original)) best.score = original;
    // Let independent loads pass one another only to remove a stall.
    if ((best.score.address_wait || best.score.data_wait) &&
        std::ranges::count_if(ops, [&](const auto& op) { return model.load(op); }) > 1) {
        const auto reads = plan(model, ops, count, Order::IndependentLoads);
        if (reads.score.improves(best.score) &&
            (reads.score.address_wait < best.score.address_wait || reads.score.data_wait < best.score.data_wait))
            best = reads;
    }
    return best;
}

// A single-use temporary can take its reader's destination. The
// target checks register classes, operand forms and implicit effects.
// A later overwrite proves the temporary dead even at indirect exits.
template<class Op, class Eligible>
Mask reuse_destinations(std::span<Bundle> code, std::span<Op> ops, Eligible eligible) {
    Mask changed = 0;
    for (unsigned i = 0; i + 1 < code.size(); ++i) {
        auto& a = ops[i];
        auto& b = ops[i + 1];
        if (!std::has_single_bit(a.writes) || !std::has_single_bit(b.writes) ||
            !(a.writes & b.reads) || (b.writes & (b.reads | a.reads)) ||
            !eligible(a, b, code[i].back(), code[i + 1].back())) continue;
        for (auto j = i + 2; j < code.size(); ++j) {
            if (ops[j].reads & a.writes) break;
            if (!(ops[j].writes & a.writes)) continue;
            b.reads = (b.reads & ~a.writes) | b.writes;
            a.writes = b.writes;
            changed |= Mask{1} << i;
            ++i;
            break;
        }
    }
    return changed;
}

// Both targets number the eligible scalar units by physical register id.
template<class Op>
void apply_names(std::span<Bundle> code, std::span<Op> ops, Mask changed) {
    for (; changed; changed &= changed - 1) {
        const auto i = static_cast<unsigned>(std::countr_zero(changed));
        auto& defs = code[i].back().defs;
        const unsigned old = defs.front().id;
        const auto to = static_cast<unsigned>(std::countr_zero(ops[i].writes));
        defs.front().id = to;
        auto& user = code[i + 1].back();
        for (auto& reg : user.uses) if (reg.id == old) reg.id = to;
        for (auto& operand : user.operands) {
            if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && reg->value.id == old)
                reg->value.id = to;
        }
    }
}

template<class Op, class Model, class Eligible>
bool schedule_run(machine::Function& function, std::span<Bundle> code, std::span<Op> ops,
                  const Model& model, Score original, bool rename, Eligible eligible, Sequence& order) {
    const auto count = static_cast<unsigned>(code.size());
    const std::span<const Op> run = ops;
    auto best = plan_words(model, run, count, original);
    if (const auto changed = rename ? reuse_destinations(code, ops, eligible) : 0) {
        const auto alternative = plan(model, run, count, Order::PreserveMemory);
        if (alternative.score.improves(original) && alternative.score.cycles < best.score.cycles) {
            if (!function.debug_states.empty()) restrict_locations(function, code);
            apply_names(code, ops, changed);
            best = alternative;
        }
    }
    if (best.score.cycles == original.cycles) return false;
    order = best.order;
    return true;
}

struct Member {
    bool movable{};
    bool producer{};
    bool arithmetic{};
    bool product{};
};

struct Limits {
    unsigned minimum, ordinary, products, arithmetic;
    bool bound_live{}, retry_chains{}, preserve_peak{};
};

inline unsigned bank(const machine::Function& f, std::size_t id) {
    return f.virtual_register_classes[id] == machine::VirtualRegisterClass::Floating ? 1U : 0U;
}

// Collect backwards while walking PHI-aware liveness. Commit only
// after the whole block passes its pressure test. A target can retry
// a crowded block with just its arithmetic chains at the old peak.
template<class Op, class Phi, class Select, class Retry, class Schedule>
bool values(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
            Limits limits, Phi phi, Select select, Retry retry, Schedule schedule) {
    Counts scratch{};
    for (unsigned b = 0; b < scratch.size(); ++b)
        for (auto reg : file.classes[b].order)
            if (file.available(reg) && !own.preserved_bits[reg.first]) ++scratch[b];
    const auto identity = [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
        return {};
    };
    const auto live = virtual_liveness(function, phi);
    std::vector<Word> buffer;
    bool changed = false;
    std::array<Op, Graph::capacity + 1> ops;
    struct Change { Bundle code; Sequence order; };
    std::vector<Change> pending;
    const auto usage = [&](const LiveSet& set) {
        Counts used{};
        if (limits.bound_live || limits.preserve_peak) set.each([&](std::size_t id) { ++used[bank(function, id)]; });
        return used;
    };
    const auto fits = [&](Counts used) { return used[0] <= scratch[0] && used[1] <= scratch[1]; };
    for (auto& block : function.blocks) {
        const auto& edges = live.blocks[live.index(block.id)];
        const auto collect = [&](bool chains) {
            pending.clear();
            auto live_after = usage(edges.out);
            bool crowded = limits.bound_live && !chains && !fits(live_after);
            unsigned count = 0, products = 0;
            bool producer = false, arithmetic = false;
            LiveSet out;
            Counts peak{};
            const auto flush = [&](std::size_t begin) {
                if (count >= limits.minimum && producer && (!chains || arithmetic || products)) {
                    auto code = Bundle(block.instructions).subspan(begin, count);
                    const auto end = begin + count;
                    const auto* last = end < block.instructions.size() ? &block.instructions[end] : nullptr;
                    auto limit = peak;
                    if (!products && !limits.preserve_peak)
                        for (unsigned b = 0; b < limit.size(); ++b)
                            limit[b] = std::max(limit[b], scratch[b]);
                    Sequence order{};
                    // One spare element for an immovable consumer.
                    if (schedule(code, std::span(ops).last(count + 1), out, last, arithmetic, limit, order))
                        pending.push_back({code, order});
                }
                count = products = 0;
                producer = arithmetic = false;
            };
            walk_liveness(block, edges, identity, phi,
                [&](std::size_t i, const auto& before, const auto& after) {
                    if (crowded) return;
                    const auto used = usage(before);
                    if (limits.bound_live && !chains && !fits(used)) {
                        crowded = true;
                        return;
                    }
                    auto& op = ops[Graph::capacity - count - 1];
                    const auto item = select(block, i, edges.out, chains, op);
                    if (!item.movable) {
                        flush(i + 1);
                    } else {
                        if (!count) {
                            out = after;
                            peak = live_after;
                        }
                        for (unsigned b = 0; b < peak.size(); ++b) peak[b] = std::max(peak[b], used[b]);
                        arithmetic |= item.arithmetic;
                        products += item.product;
                        producer |= item.producer;
                        const auto integer = products > limits.ordinary / 2 ? limits.products : limits.ordinary;
                        ++count;
                        if (count >= (arithmetic ? limits.arithmetic : integer) ||
                            count + used[0] + used[1] >= Graph::capacity) flush(i);
                    }
                    live_after = used;
                });
            if (!crowded) flush(0);
            return !crowded;
        };
        if (!collect(false)) {
            if (!limits.retry_chains || !retry(block)) continue;
            collect(true);
        }
        for (const auto& [code, order] : pending) {
            buffer.clear();
            buffer.reserve(code.size());
            for (unsigned i = 0; i < code.size(); ++i)
                buffer.push_back(std::move(code[order[i]]));
            std::move(buffer.begin(), buffer.end(), code.begin());
            changed = true;
        }
    }
    return changed;
}

enum class Boundary { Movable, Stop, Consumer };

// Zero-width markers belong to the following word. They participate in
// location tracking but never affect the plan or the window size.
template<class Marker>
Bundle take_word(Bundle& code, Marker marker) {
    std::size_t i = 0;
    while (i < code.size() && marker(code[i])) ++i;
    if (i == code.size()) return {};
    const auto word = code.first(i + 1);
    code = code.subspan(i + 1);
    return word;
}

template<class Op, class Marker, class Select, class Schedule>
void words(machine::Function& f, unsigned maximum, Marker marker, Select select, Schedule schedule) {
    std::array<Op, Graph::capacity> ops;
    std::array<Bundle, Graph::capacity> words;
    std::vector<Word> scratch;
    const bool debug = !f.debug_states.empty();
    for (auto& block : f.blocks) {
        auto code = Bundle(block.instructions);
        if (debug) {
            const auto states = held_states(f, block);
            for (std::size_t i = 0; i < code.size(); ++i) code[i].debug_state = states[i];
        }
        unsigned count = 0;
        const auto flush = [&](const Word* end, bool consumer) {
            if (count >= 2) {
                const auto run = std::span(words).first(count);
                Sequence order{};
                if (schedule(run, std::span(ops).first(count + consumer), end, order)) {
                    if (debug) restrict_locations(f, run, std::span(order).first(count));
                    scratch.clear();
                    scratch.reserve(count);
                    for (unsigned i = 0; i < count; ++i)
                        std::ranges::move(run[order[i]], std::back_inserter(scratch));
                    std::move(scratch.begin(), scratch.end(), run.front().data());
                }
            }
            count = 0;
        };
        while (!code.empty()) {
            const auto word = take_word(code, marker);
            if (word.empty()) break;
            Op op{};
            const auto boundary = select(word.back(), op);
            if (count == maximum) flush(&word.back(), false);
            ops[count] = op;
            if (boundary == Boundary::Movable) words[count++] = word;
            else flush(&word.back(), boundary == Boundary::Consumer);
        }
        flush(nullptr, false);
    }
}

} // namespace cross::native::scheduler
