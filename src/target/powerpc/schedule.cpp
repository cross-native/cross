// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/passes.hpp"

#include "backend/native/scheduler.hpp"
#include "target/powerpc/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace cross::powerpc {
namespace {

namespace sched = native::scheduler;
using Word = machine::Instruction;
// A word behind the debug anchors that move with it.
using Bundle = std::span<Word>;
using Pressure = native::SchedulePressure<2>;
using Mask = Pressure::Mask;
using Graph = native::ScheduleGraph;
using Costs = std::span<const unsigned>;

enum Parameter {
#define X(id, ...) id,
#include "target/powerpc/schedule.def"
#undef X
};

enum Unit { Integer, Complex, Memory, Floating, System, Stop };

struct Op {
    Unit unit;
    unsigned latency{}, interval{1};
    bool serial{}, store{};
    Mask reads{}, writes{}, data{}, base{};
    int offset{}, bytes{};
};

Op describe(const Word& i, Costs costs) {
    if (i.kind != machine::InstructionKind::Target || i.has_side_effects || i.is_volatile_access ||
        i.frame_effect || i.local_program || i.patch) return {Stop};
    const auto op = decode_opcode(i.opcode);
    if (memory(op) || indexed_memory(op)) {
        Op result{Memory, costs[i.may_store ? Store : Load], 1, false, i.may_store};
        if (costs[Readback] && memory(op) && !quantized(op) && !i.operands.empty()) {
            if (const auto* d = std::get_if<machine::ImmediateOperand>(&i.operands.back())) {
                result.offset = static_cast<int>(d->value);
                result.bytes = op == Opcode::Lfd || op == Opcode::Stfd ? 8 :
                               op == Opcode::Lbz || op == Opcode::Stb ? 1 :
                               op == Opcode::Lhz || op == Opcode::Lha || op == Opcode::Sth ? 2 : 4;
            }
        }
        return result;
    }
    if (op == Opcode::Mtctr) return {System, costs[ToCounter], 1, true};
    if (op == Opcode::Mfcr || op == Opcode::Cror || op == Opcode::Creqv || op == Opcode::Crxor ||
        op == Opcode::Mflr || op == Opcode::Mtlr) return {System, costs[Special], 1, true};
    if (op == Opcode::Fcmpu || op == Opcode::Fcmpo || op == Opcode::Fctiwz)
        return {Floating, costs[Float], std::max(1U, costs[ConvertInterval])};
    if (op == Opcode::Cmpwi || op == Opcode::Cmplwi || op == Opcode::Cmpw || op == Opcode::Cmplw)
        return {Integer, costs[Alu]};
    if (op >= Opcode::Fmr && op <= Opcode::Fcmpo) {
        if (op == Opcode::Fdiv || op == Opcode::Fdivs || op == Opcode::PsDiv) {
            const auto n = costs[op == Opcode::Fdiv ? DoubleDivide : FloatDivide];
            return {Floating, n, n};
        }
        if (op == Opcode::Fmul || op == Opcode::Fnmsub || op == Opcode::Fmadd ||
            op == Opcode::Frsqrte || op == Opcode::PsRsqrte)
            return {Floating, costs[DoubleMultiply], costs[DoubleInterval]};
        return {Floating, costs[Float]};
    }
    if (op < Opcode::Lis || op > Opcode::CntlzwRecord) return {Stop};
    switch (op) {
    case Opcode::Mulli: {
        auto n = costs[MultiplyImmediate];
        if (const auto step = costs[MultiplyBits]) {
            const auto x = static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands.back()).value);
            n += static_cast<unsigned>(std::bit_width(std::min(x, ~x))) / step;
        }
        return {Complex, n, n};
    }
    case Opcode::Mullw: case Opcode::MullwRecord: case Opcode::Mulhw: case Opcode::Mulhwu:
    case Opcode::Divw: case Opcode::Divwu: {
        const auto n = costs[op == Opcode::Divw || op == Opcode::Divwu ? Divide :
                             op == Opcode::Mulhwu ? MultiplyHighUnsigned : Multiply];
        return {Complex, n, n};
    }
    case Opcode::Adde: case Opcode::Addme: case Opcode::Addze: case Opcode::Subfe: case Opcode::Subfze:
        return {Integer, costs[Carry] ? costs[Carry] : costs[Alu], 1, true};
    default: return {Integer, costs[Alu]};
    }
}

struct Pipeline {
    unsigned cycle{}, slots{}, complete{}, branch{};
    unsigned head{}, retired{}, tail{};
    struct Pending {
        Mask base{};
        int begin{}, end{};
        unsigned drain{};
    };
    std::array<Pending, Graph::capacity> stores{};
    std::array<unsigned, Graph::capacity> queue{};
    std::array<unsigned, Stop> busy{}, station{};
    std::array<unsigned, 64> ready{};

    struct Start {
        Unit unit;
        unsigned dispatch, execute;
    };

    Start start(const Op& op, unsigned width, Costs costs) const {
        auto dispatch = std::max(cycle + (slots == width), queue[head]);
        auto unit = op.unit;
        if (unit == Integer && costs[IntegerUnits] > 1 &&
            std::max(dispatch, busy[Complex]) < std::max(dispatch, busy[Integer])) unit = Complex;
        // A dispatched operation can wait for its inputs in the unit's
        // reservation station. Other units can pass it in the meantime.
        dispatch = std::max(dispatch, station[unit]);
        auto time = std::max(dispatch, busy[unit]);
        for (auto m = op.reads & ~op.data; m; m &= m - 1)
            time = std::max(time, ready[static_cast<unsigned>(std::countr_zero(m))]);
        // The store queue can accept the address before the data arrives.
        if (op.data) {
            const auto at = ready[static_cast<unsigned>(std::countr_zero(op.data))];
            if (at > costs[StoreData]) time = std::max(time, at - costs[StoreData]);
        }
        if (op.store) time = std::max(time, stores[tail].drain);
        else if (op.base) {
            for (const auto& s : std::span(stores).first(costs[StoreEntries]))
                if (op.base == s.base && op.offset < s.end && op.offset + op.bytes > s.begin)
                    time = std::max(time, s.drain);
        }
        if (op.serial) time = std::max(time, complete);
        return {unit, costs[QueueSize] ? dispatch : time, time};
    }

    void issue(const Op& op, unsigned width, Costs costs, Mask control) {
        const auto [unit, dispatch, time] = start(op, width, costs);
        if (dispatch != cycle) slots = 0;
        cycle = dispatch;
        ++slots;
        station[unit] = time + 1;
        busy[unit] = time + op.interval;
        if (costs[IntegerUnits] == 1 && (unit == Integer || unit == Complex)) {
            busy[Integer] = busy[Complex] = busy[unit];
            station[Integer] = station[Complex] = station[unit];
        }
        auto done = time + op.latency;
        if (op.data) done = std::max(done, ready[static_cast<unsigned>(std::countr_zero(op.data))]);
        for (auto m = op.writes; m; m &= m - 1)
            ready[static_cast<unsigned>(std::countr_zero(m))] = done;
        if (op.writes & control) branch = std::max(branch, done + costs[BranchLookahead]);

        // Entries leave in program order. Only the first completion
        // slot accepts every kind of instruction.
        const auto finish = done + (unit == Floating ? costs[FloatCompletion] : 0);
        if (!costs[QueueSize]) {
            complete = std::max(complete, finish);
            return;
        }
        const auto second = unit == Memory ? (op.store ? SecondStore : SecondLoad) :
                            unit == Floating ? SecondFloat : unit == System ? SecondSystem : SecondInteger;
        if (finish > complete || retired >= costs[CompletionWidth] || !costs[second]) {
            complete = std::max(finish, complete + 1);
            retired = 0;
        }
        ++retired;
        // Keep addresses of pending stores until they drain. Reusing a
        // base register invalidates the corresponding address comparison.
        if (op.store && costs[StoreEntries]) {
            stores[tail] = {op.base, op.offset, op.offset + op.bytes, complete + costs[Readback]};
            if (++tail == costs[StoreEntries]) tail = 0;
        }
        if (op.writes)
            for (auto& s : std::span(stores).first(costs[StoreEntries]))
                if (op.writes & s.base) s.base = 0;
        queue[head] = complete;
        if (++head == costs[QueueSize]) head = 0;
    }

    unsigned score() const { return std::max(complete, branch); }
};

// Before allocation, overlap long independent paths only if the extra
// live temporaries fit. Afterwards all register aliases (including CR
// and CA) are ordinary storage dependencies, including debug locations.
template<class At>
bool reorder(std::span<Op> ops, At word_at, const Subtarget& cpu, const Word* end, sched::Sequence& order,
             const machine::Function* f = nullptr, const native::LiveSet* live = nullptr,
             Pressure::Counts scratch = {}) {
    const auto costs = cpu.schedule();
    const auto width = cpu.issue_width();
    const auto count = static_cast<unsigned>(ops.size());
    Pressure pressure;
    const auto value = [&](unsigned id) {
        const bool fp = f && f->virtual_register_classes[id] == machine::VirtualRegisterClass::Floating;
        return pressure.value(id, fp);
    };
    Mask control = 0;
    if (!f && end && (end->opcode == Opcode::Bc || end->opcode == Opcode::Bctr || end->opcode == Opcode::Bctrl))
        control = value(end->opcode == Opcode::Bc ? end->uses.front().id : ctr);
    // Before allocation a comparison ends the movable region. Start
    // its inputs early, before register reuse can tie them to other work.
    if (f && end && (end->opcode == Opcode::Mtctr || std::ranges::find(end->defs, cr()) != end->defs.end()))
        for (const auto r : end->uses)
            if (r.kind == machine::RegisterKind::Virtual) control |= value(r.id);
    Pipeline original;
    for (unsigned n = 0; n < count; ++n) {
        auto& op = ops[n];
        const auto& word = word_at(n);
        const auto collect = [&](const auto& regs, Mask& mask) {
            for (auto r : regs) {
                if (f && data_register(r)) continue;
                if (f && r.kind != machine::RegisterKind::Virtual) return false;
                const auto bit = value(r.id);
                if (!bit) return false;
                mask |= bit;
            }
            return true;
        };
        if (!collect(word.uses, op.reads) || !collect(word.defs, op.writes) ||
            !collect(word.clobbers, op.writes)) return false;
        if (op.store && costs[StoreData] && !word.uses.empty()) {
            const auto data = word.uses.front();
            if ((!f || !data_register(data)) && std::ranges::count(word.uses, data) == 1)
                op.data = value(data.id);
        }
        if (op.bytes && !word.uses.empty() && (!f || !data_register(word.uses.back())))
            op.base = value(word.uses.back().id);
        original.issue(op, width, costs, control);
    }
    const auto region = std::span<const Op>(ops);
    if (live && !sched::prepare(pressure, region, *live, scratch,
                                [&](std::size_t id) { return sched::bank(*f, id); })) return false;
    Pipeline next;
    unsigned at = 0;
    const auto priority = [&](unsigned n) {
        return std::pair{next.start(ops[n], width, costs).execute, !(ops[n].writes & control)};
    };
    const auto issue = [&](unsigned n) {
        next.issue(ops[n], width, costs, control);
        order[at++] = n;
    };
    if (!sched::list(region, count, live ? &pressure : nullptr,
                     [&](const Op& a, const Op& b, Mask) {
                         return a.latency + ((b.writes & control) ? costs[BranchLookahead] : 0);
                     },
                     [](const Op& a, const Op& b) {
                         return a.unit == Memory && b.unit == Memory && (a.store || b.store);
                     }, priority, issue)) return false;
    if (next.score() + (live != nullptr) >= original.score()) {
        if (!control || next.score() != original.score()) return false;
        // The first word can share a dispatch cycle with its predecessor.
        // Break ties by how soon the branch is ready with one slot left.
        Pipeline before, after;
        before.slots = after.slots = width - 1;
        for (unsigned n = 0; n < count; ++n) {
            before.issue(ops[n], width, costs, control);
            after.issue(ops[order[n]], width, costs, control);
        }
        if (after.score() >= before.score()) return false;
    }
    return true;
}

} // namespace

unsigned multiplier_bits(const Subtarget& cpu) {
    const auto costs = cpu.schedule();
    return costs.empty() ? 0 : costs[MultiplyBits];
}

bool schedule_values(native::FunctionLowering& lowering) {
    const auto& cpu = lowering.subtarget;
    if (cpu.schedule().empty() || cpu.issue_width() < 2) return false;
    auto& f = lowering.selected.function;
    const auto phi = [](const Word& i) { return i.opcode == Opcode::Phi; };
    const auto select = [&](const machine::Block& block, std::size_t n, const native::LiveSet& out,
                            bool, Op& op) -> sched::Member {
        const auto& code = block.instructions;
        const auto& i = code[n];
        op = describe(i, cpu.schedule());
        const auto physical = [](auto r) { return r.kind == machine::RegisterKind::Physical; };
        // Leave the cursor update and its access together.
        if (op.unit == Stop || !i.clobbers.empty() || std::ranges::any_of(i.defs, physical) ||
            std::ranges::any_of(i.uses, [&](auto r) { return physical(r) && !data_register(r); }) ||
            (i.opcode == Opcode::Addi && out.contains(i.defs.front().id)) ||
            (memory(decode_opcode(i.opcode)) && n && code[n - 1].opcode == Opcode::Addi &&
             out.contains(code[n - 1].defs.front().id))) return {};
        return {true, true};
    };
    const auto schedule = [&](Bundle code, std::span<Op> ops, const native::LiveSet& out, const Word* end,
                              bool, Pressure::Counts scratch, sched::Sequence& order) {
        return reorder(ops.first(code.size()), [&](unsigned n) -> const Word& { return code[n]; },
                       cpu, end, order, &f, &out, scratch);
    };
    sched::Limits limits{2, Graph::capacity, 0, 0};
    limits.preserve_peak = true;
    return sched::values<Op>(f, lowering.file, lowering.own, limits, phi, select,
                             [](const auto&) { return false; }, schedule);
}

void schedule_words(machine::Function& f, const Subtarget& cpu) {
    if (cpu.schedule().empty() || cpu.issue_width() < 2) return;
    const auto marker = [](const Word& i) {
        return i.opcode == Opcode::DebugAnchor || i.opcode == Opcode::DebugExit;
    };
    const auto select = [&](const Word& i, Op& op) {
        op = describe(i, cpu.schedule());
        return op.unit == Stop ? sched::Boundary::Stop : sched::Boundary::Movable;
    };
    sched::words<Op>(f, Graph::capacity, marker, select,
        [&](std::span<Bundle> code, std::span<Op> ops, const Word* end, sched::Sequence& order) {
            return reorder(ops, [&](unsigned n) -> const Word& { return code[n].back(); }, cpu, end, order);
        });
}

} // namespace cross::powerpc
