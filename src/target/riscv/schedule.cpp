// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/machine.hpp"

#include "backend/native/scheduler.hpp"

namespace cross::riscv {
namespace {

namespace sched = native::scheduler;
using Mask = sched::Mask;
using Op = Opcode;

enum Parameter { Load, Multiply, DivideMin, DivideMax, LoadAlu, AddS, MulS, FmaS, AddD, MulD, FmaD, End };

struct Effect {
    Mask reads{}, writes{}, address{};
    unsigned delay{1};
    bool load{}, store{}, product{}, floating{};

    bool access() const { return load || store; }
};

struct Model {
    const std::vector<unsigned>& cost;
    bool dual;
    struct State {};

    bool load(const Effect& op) const { return op.load; }
    bool ordered(const Effect& a, const Effect& b, sched::Order order) const {
        return a.access() && b.access() && (order == sched::Order::PreserveMemory || a.store || b.store);
    }
    bool pair(const Effect& a, const Effect& b) const {
        return dual && !(a.access() && b.access()) && !(a.product && b.product) &&
               !(a.floating && b.floating) && !(a.writes & (b.reads | b.writes));
    }
    unsigned latency(const Effect& a, const Effect& b, Mask bits, bool) const {
        if (a.load && cost[LoadAlu] && !(b.address & bits) && !b.floating && !b.product)
            return cost[LoadAlu];
        return a.delay;
    }
    unsigned ready(const State&, const Effect&) const { return 0; }
    unsigned issue(State&, const Effect&, unsigned cycle, bool) const { return cycle; }
    unsigned priority(const State&, const Effect&, const Effect*) const { return 0; }

    bool describe(const machine::Instruction& i, Effect& e, bool floating) const {
        if (i.has_side_effects || i.is_volatile_access || !i.clobbers.empty() || i.frame_effect) return false;
        const auto op = decode(i.opcode);
        const auto bit = [](machine::Register r) -> Mask { return r.id && r.id < 64 ? Mask{1} << r.id : 0; };
        for (const auto r : i.uses) e.reads |= bit(r);
        for (const auto r : i.defs) e.writes |= bit(r);
        if (e.writes & (Mask{1} << sp)) return false;
        if (memory(op)) {
            e.store = i.defs.empty();
            e.load = !e.store;
            if (i.uses.size() != 1U + e.store) return false;
            e.address = bit(i.uses.back());
            e.delay = e.load ? cost[Load] : 1;
        } else if (op >= Op::Mul && op <= Op::Remuw) {
            e.product = true;
            e.delay = op <= Op::Mulhu ? cost[Multiply] : cost[DivideMin];
        } else if (op >= Op::FaddS && op <= Op::FnmsubD) {
            if (!floating) return false;
            e.floating = true;
            switch (op) {
            case Op::FaddS: case Op::FsubS: e.delay = cost[AddS]; break;
            case Op::FaddD: case Op::FsubD: e.delay = cost[AddD]; break;
            case Op::FmulS: e.delay = cost[MulS]; break;
            case Op::FmulD: e.delay = cost[MulD]; break;
            case Op::FmaddS: case Op::FmsubS: case Op::FnmsubS: e.delay = cost[FmaS]; break;
            case Op::FmaddD: case Op::FmsubD: case Op::FnmsubD: e.delay = cost[FmaD]; break;
            default: return false;
            }
        } else if (op < Op::Add || op > Op::Rorw) return false;
        return e.delay != 0;
    }
};

} // namespace

void schedule_words(machine::Function& f, const Subtarget& cpu, bool floating) {
    const Model model{cpu.schedule(), cpu.issue_width() == 2};
    if (model.cost.size() != End || !model.cost[Load] || !model.cost[Multiply]) return;
    const auto marker = [](const auto& i) { return i.opcode == Op::DebugAnchor; };
    const auto select = [&](const auto& i, Effect& e) {
        return model.describe(i, e, floating) ? sched::Boundary::Movable : sched::Boundary::Stop;
    };
    const auto schedule = [&](std::span<sched::Bundle> words, std::span<const Effect> ops,
                              const sched::Word*, sched::Sequence& order) {
        const auto count = static_cast<unsigned>(words.size());
        const auto original = sched::plan(model, ops, count, sched::Order::Original).score;
        if (!original.address_wait && !original.data_wait) return false;
        const auto next = sched::plan_words(model, ops, count, original);
        if (!next.score.improves(original)) return false;
        order = next.order;
        return true;
    };
    sched::words<Effect>(f, 16, marker, select, schedule);
}

} // namespace cross::riscv
