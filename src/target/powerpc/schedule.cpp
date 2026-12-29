// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/passes.hpp"

#include "backend/native/list_schedule.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/powerpc/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace cross::powerpc {
namespace {

using Word = machine::Instruction;
// A word behind the debug anchors that move with it.
using Bundle = std::span<Word>;
using Pressure = native::SchedulePressure<2>;
using Mask = Pressure::Mask;
using Graph = native::ScheduleGraph;
using Costs = std::span<const unsigned>;

enum Parameter {
#define X(id, name, minimum, maximum) id,
#include "target/powerpc/schedule.def"
#undef X
};

enum Unit { Integer, Complex, Memory, Floating, System, Stop };

struct Op {
    Unit unit;
    unsigned latency{}, interval{1};
    bool serial{}, store{};
    Mask reads{}, writes{};
};

Op describe(const Word& i, Costs costs) {
    if (i.kind != machine::InstructionKind::Target || i.has_side_effects || i.is_volatile_access ||
        i.frame_effect || i.local_program || i.patch) return {Stop};
    const auto op = decode_opcode(i.opcode);
    if (memory(op) || reversed_memory(op)) return {Memory, costs[i.may_store ? Store : Load], 1, false, i.may_store};
    if (op == Opcode::Mtctr) return {System, costs[ToCounter], 1, true};
    if (op == Opcode::Mfcr || op == Opcode::Cror) return {System, costs[Special], 1, true};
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
    case Opcode::Mulli: case Opcode::Mullw: case Opcode::MullwRecord: case Opcode::Mulhw: case Opcode::Mulhwu:
    case Opcode::Divw: case Opcode::Divwu: {
        const auto n = costs[op == Opcode::Divw || op == Opcode::Divwu ? Divide : op == Opcode::Mulli ?
                             MultiplyImmediate : op == Opcode::Mulhwu ? MultiplyHighUnsigned : Multiply];
        return {Complex, n, n};
    }
    case Opcode::Adde: case Opcode::Addme: case Opcode::Addze: case Opcode::Subfe: case Opcode::Subfze:
        return {Integer, costs[Alu], 1, true};
    default: return {Integer, costs[Alu]};
    }
}

struct Pipeline {
    unsigned cycle{}, slots{}, complete{}, branch{};
    std::array<unsigned, Stop> busy{};
    std::array<unsigned, 64> ready{};

    unsigned start(const Op& op, unsigned width) const {
        const auto available = op.unit == Integer ? std::min(busy[Integer], busy[Complex]) : busy[op.unit];
        auto time = std::max(cycle + (slots == width), available);
        for (auto m = op.reads; m; m &= m - 1)
            time = std::max(time, ready[static_cast<unsigned>(std::countr_zero(m))]);
        return op.serial ? std::max(time, complete) : time;
    }

    void issue(const Op& op, unsigned width, Costs costs, Mask control) {
        const auto time = start(op, width);
        if (time != cycle) slots = 0;
        cycle = time;
        ++slots;
        // Leave the complex unit free for a multiply or divide.
        const auto unit = op.unit == Integer && busy[Integer] > time ? Complex : op.unit;
        busy[unit] = time + op.interval;
        if (costs[IntegerUnits] == 1 && (unit == Integer || unit == Complex))
            busy[Integer] = busy[Complex] = time + op.interval;
        const auto done = time + op.latency;
        for (auto m = op.writes; m; m &= m - 1)
            ready[static_cast<unsigned>(std::countr_zero(m))] = done;
        complete = std::max(complete, done);
        if (op.writes & control) branch = done + costs[BranchLookahead];
    }

    unsigned score() const { return std::max(complete, branch); }
};

// Before allocation, overlap long independent paths only if the extra
// live temporaries fit. Afterwards all register aliases (including CR
// and CA) are ordinary storage dependencies, and the variables of
// `located` are where its instructions say.
bool reorder(std::span<const Bundle> code, const Subtarget& cpu, const Word* end, machine::Function* located,
             const machine::Function* f = nullptr, const native::LiveSet* live = nullptr,
             Pressure::Counts scratch = {}) {
    if (code.size() < 2) return false;
    const auto costs = cpu.schedule();
    const auto width = cpu.issue_width();
    const auto count = static_cast<unsigned>(code.size());
    std::array<Op, Graph::capacity> window;
    const auto ops = std::span(window).first(count);
    Pressure pressure;
    const auto value = [&](unsigned id) {
        const bool fp = f && f->virtual_register_classes[id] == machine::VirtualRegisterClass::Floating;
        return pressure.value(id, fp);
    };
    Mask control = 0;
    if (!f && end && (end->opcode == Opcode::Bc || end->opcode == Opcode::Bctr || end->opcode == Opcode::Bctrl))
        control = value(end->opcode == Opcode::Bc ? end->uses.front().id : ctr);
    Pipeline original;
    for (unsigned n = 0; n < count; ++n) {
        auto& op = ops[n];
        const auto& word = code[n].back();
        op = describe(word, costs);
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
        original.issue(op, width, costs, control);
    }
    if (live) {
        Mask out = 0;
        bool fits = true;
        live->each([&](std::size_t id) {
            const auto bit = value(static_cast<unsigned>(id));
            if (!bit) fits = false;
            out |= bit;
        });
        if (!fits || !pressure.prepare(std::span<const Op>(ops), out, scratch)) return false;
    }
    const auto graph = Graph::build(std::span<const Op>(ops),
        [](const Op& a, const Op&, Mask) { return a.latency; },
        [](const Op& a, const Op& b) { return a.unit == Memory && b.unit == Memory && (a.store || b.store); });
    Pipeline next;
    std::array<unsigned, Graph::capacity> order;
    unsigned at = 0;
    const auto priority = [&](unsigned n) {
        return std::pair{next.start(ops[n], width), !(ops[n].writes & control)};
    };
    const auto issue = [&](unsigned n) {
        next.issue(ops[n], width, costs, control);
        order[at++] = n;
        if (live) pressure.issue(ops[n].reads, ops[n].writes);
    };
    const auto fits = [&](unsigned n) { return !live || pressure.fits(ops[n].reads, ops[n].writes); };
    if (!graph.schedule(count, priority, issue, fits)) return false;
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
    if (located) native::restrict_locations(*located, code, std::span(order).first(count));
    std::vector<Word> sorted;
    sorted.reserve(count);
    for (unsigned n = 0; n < count; ++n) std::ranges::move(code[order[n]], std::back_inserter(sorted));
    std::ranges::move(sorted, code.front().begin());
    return true;
}

} // namespace

bool schedule_values(native::FunctionLowering& lowering) {
    const auto& cpu = lowering.subtarget;
    if (cpu.schedule().empty() || cpu.issue_width() < 2) return false;
    auto& f = lowering.selected.function;
    Pressure::Counts scratch{};
    for (unsigned b = 0; b < scratch.size(); ++b)
        for (auto r : lowering.file.classes[b].order)
            if (lowering.file.available(r) && !lowering.own.preserved_bits[r.first]) ++scratch[b];
    const auto phi = [](const Word& i) { return i.opcode == Opcode::Phi; };
    const auto live = native::virtual_liveness(f, phi);
    const auto identity = [](machine::Register r) -> std::optional<std::size_t> {
        if (r.kind == machine::RegisterKind::Virtual) return r.id;
        return {};
    };
    bool changed = false;
    for (auto& block : f.blocks) {
        const auto& edges = live.blocks[live.index(block.id)];
        auto code = std::span(block.instructions);
        std::vector<Bundle> words;
        for (auto& word : code) words.emplace_back(&word, 1);
        std::size_t count = 0;
        native::LiveSet out;
        const auto flush = [&](std::size_t first) {
            changed |= reorder(std::span(words).subspan(first, count), cpu, nullptr, nullptr, &f, &out, scratch);
            count = 0;
        };
        native::walk_liveness(block, edges, identity, phi, [&](std::size_t n, const auto&, const auto& after) {
            const auto& i = code[n];
            // Leave the cursor update and its access together.
            const auto physical = [](auto r) { return r.kind == machine::RegisterKind::Physical; };
            if (describe(i, cpu.schedule()).unit == Stop || !i.clobbers.empty() ||
                std::ranges::any_of(i.defs, physical) ||
                std::ranges::any_of(i.uses, [&](auto r) { return physical(r) && !data_register(r); }) ||
                (i.opcode == Opcode::Addi && edges.out.contains(i.defs.front().id)) ||
                (memory(decode_opcode(i.opcode)) && n && code[n - 1].opcode == Opcode::Addi &&
                 edges.out.contains(code[n - 1].defs.front().id))) {
                flush(n + 1);
            } else {
                if (!count) out = after;
                if (++count == Graph::capacity) flush(n);
            }
        });
        flush(0);
    }
    return changed;
}

void schedule_words(machine::Function& f, const Subtarget& cpu) {
    if (cpu.schedule().empty() || cpu.issue_width() < 2) return;
    const bool debug = !f.debug_states.empty();
    for (auto& block : f.blocks) {
        const auto code = std::span(block.instructions);
        if (debug) {
            const auto states = native::held_states(f, block);
            for (std::size_t n = 0; n < code.size(); ++n) code[n].debug_state = states[n];
        }
        std::vector<Bundle> run;
        const auto flush = [&](const Word* end) {
            (void)reorder(run, cpu, end, debug ? &f : nullptr);
            run.clear();
        };
        std::size_t first = 0;
        for (std::size_t n = 0; n < code.size(); ++n) {
            const auto op = decode_opcode(code[n].opcode);
            if ((op == Opcode::DebugAnchor || op == Opcode::DebugExit) && n + 1 < code.size()) continue;
            const bool stop = describe(code[n], cpu.schedule()).unit == Stop;
            if (stop || run.size() == Graph::capacity) flush(&code[n]);
            if (!stop) run.push_back(code.subspan(first, n + 1 - first));
            first = n + 1;
        }
        flush(nullptr);
    }
}

} // namespace cross::powerpc
