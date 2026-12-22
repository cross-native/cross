// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/schedule.hpp"

#include "backend/native/list_schedule.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/options.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/passes.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace cross::aarch64 {
namespace {

using Word = machine::Instruction;
using Bundle = std::span<Word>;
using Pressure = native::SchedulePressure<2>;
using Mask = Pressure::Mask;
using Graph = native::ScheduleGraph;
using Costs = std::span<const unsigned>;

enum Parameter {
#define X(id, spelling, minimum, maximum) id,
#include "target/aarch64/schedule.def"
#undef X
};

enum class Kind { Stop, Simple, Compare, Shift, Rotate, Variable, Multiply, FloatAdd, Load, Store, Branch };

struct Op {
    Kind kind{};
    Mask reads{};
    Mask writes{};
    Mask address{};
    bool solo{};

    bool memory() const { return kind == Kind::Load || kind == Kind::Store; }
};

constexpr Mask unit(unsigned id) {
    if (id == zero_register) return 0;
    // W and X name one unit. Reserve the high bit for NZCV.
    return Mask{1} << (id == flags ? 31 : id);
}

Kind classify(const Word& word) {
    switch (decode_opcode(word.opcode)) {
    case Opcode::B: case Opcode::BCond: case Opcode::Br:
    case Opcode::Cbz: case Opcode::Cbnz: case Opcode::Tbz: case Opcode::Tbnz:
        return Kind::Branch;
    case Opcode::LoadU8: case Opcode::LoadS8: case Opcode::LoadU16: case Opcode::LoadS16:
    case Opcode::Load32: case Opcode::LoadS32: case Opcode::Load64:
        return word.defs.size() == 1 ? Kind::Load : Kind::Stop;
    case Opcode::Store8: case Opcode::Store16: case Opcode::Store32: case Opcode::Store64:
        return word.defs.empty() ? Kind::Store : Kind::Stop;
    case Opcode::Cmp: case Opcode::Cmn: case Opcode::Tst:
    case Opcode::CmpImmediate: case Opcode::CmnImmediate: case Opcode::TstImmediate:
        return Kind::Compare;
    case Opcode::Add: case Opcode::Sub: case Opcode::And: case Opcode::Orr:
    case Opcode::Eor: case Opcode::Bic: case Opcode::Orn: case Opcode::Eon:
        return word.operands.size() > 2 ? Kind::Shift : Kind::Simple;
    case Opcode::AddShifted:
        return std::get<machine::ImmediateOperand>(word.operands[2]).value ? Kind::Shift : Kind::Simple;
    case Opcode::AddExtended: case Opcode::SubExtended:
    case Opcode::LslImmediate: case Opcode::LsrImmediate: case Opcode::AsrImmediate:
    case Opcode::Ubfx: case Opcode::Sbfx: case Opcode::Ubfiz:
    case Opcode::Sxtb: case Opcode::Sxth: case Opcode::Sxtw: case Opcode::Uxtb: case Opcode::Uxth:
        return Kind::Shift;
    case Opcode::Lslv: case Opcode::Lsrv: case Opcode::Asrv: return Kind::Variable;
    case Opcode::RorImmediate: return Kind::Rotate;
    case Opcode::Mul: case Opcode::Madd: case Opcode::Msub:
    case Opcode::Smull: case Opcode::Umull: case Opcode::Smaddl: case Opcode::Umaddl:
    case Opcode::Smsubl: case Opcode::Umsubl: return Kind::Multiply;
    case Opcode::Mov: case Opcode::Movz: case Opcode::Movn: case Opcode::Uxtw:
    case Opcode::AddImmediate: case Opcode::SubImmediate: case Opcode::Neg: case Opcode::Mvn:
    case Opcode::AndImmediate: case Opcode::OrrImmediate: case Opcode::EorImmediate:
    case Opcode::Adds: case Opcode::Subs: case Opcode::AddsImmediate: case Opcode::SubsImmediate:
    case Opcode::Csel: case Opcode::Cset: case Opcode::Csetm: case Opcode::Cinc:
    case Opcode::Csinc: case Opcode::Csneg: case Opcode::Csinv:
        return Kind::Simple;
    default: return Kind::Stop;
    }
}

Op describe(const Word& word) {
    const auto kind = classify(word);
    if (kind == Kind::Stop || word.kind == machine::InstructionKind::Call || word.frame_effect ||
        !word.frame_unwind.empty() || word.patch || word.local_program || !word.clobbers.empty() ||
        word.has_side_effects || word.may_trap || !word.ties.empty()) return {};
    Op op{kind};
    const auto supported = [](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Physical &&
               (reg.id < frame_pointer || reg.id == zero_register || reg.id == flags);
    };
    for (auto reg : word.uses) {
        if (!supported(reg)) return {};
        op.reads |= unit(reg.id);
    }
    for (auto reg : word.defs) {
        if (!supported(reg)) return {};
        op.writes |= unit(reg.id);
    }
    if (op.memory()) {
        const auto first = kind == Kind::Store ? 1U : 0U;
        for (const auto& operand : std::span(word.operands).subspan(first)) {
            if (const auto* r = std::get_if<machine::RegisterOperand>(&operand)) {
                if (!supported(r->value)) return {};
                op.address |= unit(r->value.id);
            } else if (!std::holds_alternative<machine::ImmediateOperand>(operand)) return {};
        }
    }
    return op;
}

unsigned latency(Costs costs, Kind producer, const Op& user, bool address) {
    if (producer == Kind::Load)
        return costs[address ? LoadAddress : user.kind == Kind::Store ? LoadStore : Load];
    if (producer == Kind::Compare && user.kind == Kind::Branch && costs[PairCompare]) return 0;
    const auto result = producer == Kind::Shift ? Shift : producer == Kind::Rotate ? Rotate :
        producer == Kind::Variable ? Variable : producer == Kind::Multiply ? Multiply :
        producer == Kind::FloatAdd ? Fadd : Alu;
    return costs[result] + (address ? costs[AddressExtra] : 0);
}

bool pair(Costs costs, const Op& a, const Op& b) {
    if (a.solo || b.solo) return false;
    if (a.kind == Kind::Compare && b.kind == Kind::Branch && (a.writes & b.reads))
        return costs[PairCompare];
    if ((a.writes & (b.reads | b.writes)) || (a.reads & b.writes)) return false;
    if (a.kind == Kind::Variable || a.kind == Kind::Rotate ||
        b.kind == Kind::Variable || b.kind == Kind::Rotate) return false;
    if (a.kind == Kind::Multiply || b.kind == Kind::Multiply)
        return a.kind != b.kind && costs[PairMultiply];
    if (b.kind == Kind::Branch) return costs[PairBranch];
    if (a.memory() && b.memory()) return false;
    return costs[a.memory() || b.memory() ? PairMemory : PairAlu];
}

Graph dependences(Costs costs, std::span<const Op> ops, bool reorder_loads) {
    return Graph::build(ops, [&](const Op& a, const Op& b, Mask reaching) {
        return latency(costs, a.kind, b, (reaching & b.address) != 0);
    }, [reorder_loads](const Op& a, const Op& b) {
        return a.memory() && b.memory() && (!reorder_loads || a.kind == Kind::Store || b.kind == Kind::Store);
    });
}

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
    std::array<unsigned, Graph::capacity> order{};
};

// Charge through the last issue, including the fixed terminal consumer.
// A second slot is useful only if the instruction is ready in that cycle.
Plan plan(Costs costs, std::span<const Op> ops, unsigned count, Order order,
          Pressure* pressure = nullptr) {
    struct Result { unsigned cycle{}; Kind kind{}; };
    struct Start { unsigned cycle; bool address; };
    std::array<Result, 64> writers{};
    Plan result;
    auto& score = result.score;
    unsigned multiply_run = 0;
    unsigned length = 0;
    unsigned cycle = 0;
    const Op* first = nullptr;
    const auto start = [&](unsigned i) {
        const auto& op = ops[i];
        Start next{first && pair(costs, *first, op) ? cycle : score.cycles + 1, false};
        for (Mask m = op.reads; m; m &= m - 1) {
            const auto reg = static_cast<unsigned>(std::countr_zero(m));
            const auto def = writers[reg];
            if (!def.cycle) continue;
            const bool address = (op.address & (Mask{1} << reg)) != 0;
            const auto ready = def.cycle + latency(costs, def.kind, op, address);
            if (ready > next.cycle) next = {ready, address};
        }
        if (next.cycle > cycle) next.cycle = std::max(next.cycle, score.cycles + 1);
        return next;
    };
    const auto issue = [&](unsigned i) {
        const auto next = start(i);
        if (next.cycle > score.cycles + 1)
            (next.address ? score.address_wait : score.data_wait) += next.cycle - score.cycles - 1;
        const auto& op = ops[i];
        if (pressure && i < count) {
            pressure->issue(op.reads, op.writes);
            multiply_run = op.kind == Kind::Multiply ? multiply_run + costs[MultiplyIssue] : 0;
        }
        first = next.cycle == cycle ? nullptr : &op;
        cycle = next.cycle;
        score.cycles = std::max(score.cycles, cycle + (op.kind == Kind::Multiply ? costs[MultiplyIssue] - 1 : 0));
        for (Mask m = op.writes; m; m &= m - 1)
            writers[static_cast<unsigned>(std::countr_zero(m))] = {cycle, op.kind};
        result.order[length++] = i;
    };
    if (order != Order::Original) {
        const auto fits = [&](unsigned i) {
            return !pressure || pressure->fits(ops[i].reads, ops[i].writes);
        };
        // Once consecutive products cover the result latency, a use
        // of the first product can be ready. Before allocation, break
        // ties in favor of work off the busy multiply pipe.
        const auto priority = [&](unsigned i) {
            const bool defer = multiply_run >= costs[Multiply] && costs[MultiplyIssue] > 1 &&
                               ops[i].kind == Kind::Multiply;
            return std::pair{start(i).cycle, defer};
        };
        const auto graph = dependences(costs, ops, order == Order::IndependentLoads);
        if (!graph.schedule(count, priority, issue, fits)) return {};
    } else
        for (unsigned i = 0; i < count; ++i) issue(i);
    if (count < ops.size()) issue(count);
    return result;
}

// Only single-result virtual operations. Fixed endpoints, flag users and
// definitions, stores and instructions that expand into sequences stay put.
Kind selected_kind(const Word& word) {
    const auto virt = [](machine::Register r) { return r.kind == machine::RegisterKind::Virtual; };
    if (word.kind != machine::InstructionKind::Target || word.defs.size() != 1 ||
        !virt(word.defs.front()) || !std::ranges::all_of(word.uses, virt) ||
        word.has_side_effects || word.may_store || word.may_trap || word.frame_effect ||
        !word.frame_unwind.empty() || word.patch || word.local_program || !word.clobbers.empty() ||
        !word.ties.empty() || !word.constraints.empty() || !word.live_across_call.empty() ||
        !word.allocation_operands.empty() || !word.register_reservations.empty() ||
        !word.home_register_effects.empty() || !word.required_homes.empty() || word.spill_value) return Kind::Stop;
    switch (decode_opcode(word.opcode)) {
    case Opcode::Load128: return Kind::Load;
    case Opcode::VectorSxtl: case Opcode::VectorUxtl: return Kind::Shift;
    case Opcode::Fadd: case Opcode::Fsub: return Kind::FloatAdd;
    case Opcode::MovImmediate:
        return constant_instructions(std::get<machine::ImmediateOperand>(word.operands.front()).value,
                                     std::max<unsigned>(32, word.defs.front().mode.bits)) == 1 ? Kind::Simple : Kind::Stop;
    default: return classify(word);
    }
}

// Give an adjacent load or shift the destination of its only reader.
// The destination is dead on entry to the pair. A later overwrite proves
// the old temporary dead on exit, even at a block with indirect successors.
bool reuse_destinations(std::span<Bundle> code, std::span<Op> ops) {
    bool changed = false;
    for (unsigned i = 0; i + 1 < code.size(); ++i) {
        auto& a = ops[i];
        auto& b = ops[i + 1];
        if ((a.kind != Kind::Shift && a.kind != Kind::Load) ||
            (b.kind != Kind::Shift && b.kind != Kind::Simple) ||
            code[i + 1].back().opcode == Opcode::Mov || !std::has_single_bit(b.writes) ||
            (b.writes & (unit(flags) | b.reads | a.reads)) || !(a.writes & b.reads)) continue;
        for (auto j = i + 2; j < code.size(); ++j) {
            if (ops[j].reads & a.writes) break;
            if (!(ops[j].writes & a.writes)) continue;
            b.reads = (b.reads & ~a.writes) | b.writes;
            a.writes = b.writes;
            changed = true;
            ++i;
            break;
        }
    }
    return changed;
}

void apply_names(std::span<Bundle> code, std::span<const Op> ops) {
    for (unsigned i = 0; i + 1 < code.size(); ++i) {
        auto& defs = code[i].back().defs;
        if (defs.size() != 1 || unit(defs.front().id) == ops[i].writes) continue;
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

// Resolved variable locations precede final word selection. A binding in
// a register written here might now describe a different reaching value.
// Keep other locations and resume the original states after the run.
void restrict_locations(machine::Function& function, std::span<Bundle> code) {
    Mask writes = 0;
    for (auto bundle : code)
        for (auto def : bundle.back().defs) writes |= unit(def.id);
    for (auto bundle : code) {
        bundle.front().debug_continuation = false;
        for (auto& word : bundle) {
            if (!word.debug_state) continue;
            auto values = function.debug_states[word.debug_state - 1];
            const auto removed = std::erase_if(values, [&](const machine::DebugValue& value) {
                if (!value.value) return false;
                auto reg = *value.value;
                if (reg.kind == machine::RegisterKind::Virtual) {
                    const auto& assignments = function.virtual_register_assignments;
                    if (reg.id >= assignments.size() || !assignments[reg.id]) return true;
                    reg.id = assignments[reg.id]->value;
                }
                return reg.id < frame_pointer && (unit(reg.id) & writes);
            });
            if (removed) {
                function.debug_states.push_back(std::move(values));
                word.debug_state = static_cast<std::uint32_t>(function.debug_states.size());
            }
        }
    }
}

void schedule_run(machine::Function& function, std::span<Bundle> code,
                  std::span<Op> ops, Costs costs, bool rename,
                  std::vector<Word>& scratch) {
    const auto count = static_cast<unsigned>(code.size());
    const auto original = plan(costs, ops, count, Order::Original).score;
    auto best = plan(costs, ops, count, Order::PreserveMemory);
    if (!best.score.improves(original)) best.score = original;
    // Try filling a stall with a later independent read. Only ordinary
    // scalar loads survive describe(). Keep every store ordered with
    // every access and stay within this straight-line run.
    if ((best.score.address_wait || best.score.data_wait) &&
        std::ranges::count(ops, Kind::Load, &Op::kind) > 1) {
        const auto reads = plan(costs, ops, count, Order::IndependentLoads);
        if (reads.score.improves(best.score) &&
            (reads.score.address_wait < best.score.address_wait || reads.score.data_wait < best.score.data_wait))
            best = reads;
    }
    if (rename && reuse_destinations(code, ops)) {
        const auto alternative = plan(costs, ops, count, Order::PreserveMemory);
        if (alternative.score.improves(original) && alternative.score.cycles < best.score.cycles) {
            apply_names(code, ops);
            best = alternative;
        }
    }
    if (best.score.cycles == original.cycles) return;
    if (!function.debug_states.empty()) restrict_locations(function, code);
    scratch.clear();
    scratch.reserve(count);
    for (unsigned i = 0; i < count; ++i)
        for (auto& word : code[best.order[i]]) scratch.push_back(std::move(word));
    std::move(scratch.begin(), scratch.end(), code.front().data());
}

// Zero-width debug anchors travel with their word and never change a
// boundary, a scheduling decision or the window size.
Bundle take_word(Bundle& code) {
    std::size_t i = 0;
    while (i < code.size() && code[i].opcode == Opcode::DebugAnchor) ++i;
    if (i == code.size()) return {};
    const auto word = code.first(i + 1);
    code = code.subspan(i + 1);
    return word;
}

// The local plan ends at the back edge. A counter used in an address
// also feeds the next iteration, even when only the comparison is left
// to read it in this one. Try updating it just after its last old use.
void schedule_counter(machine::Function& function, machine::Block& tail, Costs costs, unsigned width,
                      std::span<Bundle> words, std::span<Op> ops) {
    if (tail.successors.size() != 2 || tail.instructions.empty() ||
        tail.instructions.back().opcode != Opcode::BCond) return;
    auto& head = function.blocks[tail.successors.front().value];
    const bool split = &head != &tail;
    unsigned count = 0;
    const auto collect = [&](machine::Block& block) {
        auto code = Bundle(block.instructions).first(block.instructions.size() - 1);
        while (!code.empty()) {
            const auto word = take_word(code);
            if (word.empty()) break;
            if (count == words.size()) return false;
            const auto op = describe(word.back());
            if (op.kind == Kind::Stop || op.kind == Kind::Branch) return false;
            ops[count] = op;
            words[count++] = word;
        }
        return true;
    };
    // A separate latch must be reached solely by falling through from
    // the header. An address-taken label would provide another entry.
    if (split) {
        if (tail.id == function.entry || tail.predecessors.size() != 1 ||
            tail.predecessors.front() != head.id || head.successors.size() != 1 ||
            head.successors.front() != tail.id || head.instructions.empty() ||
            head.instructions.back().kind != machine::InstructionKind::Branch ||
            head.instructions.back().opcode != Opcode::None ||
            std::ranges::any_of(function.labels, [&](const auto& l) { return l.block == tail.id; }) ||
            !collect(head)) return;
    }
    const auto body = count;
    if (!collect(tail) || count < 4 ||
        (split && count != body + 2) || ops[count - 1].kind != Kind::Compare) return;
    const auto update = count - 2;
    const auto opcode = words[update].back().opcode;
    const auto reg = ops[update].writes;
    if ((opcode != Opcode::AddImmediate && opcode != Opcode::SubImmediate) ||
        !std::has_single_bit(reg) || ops[update].reads != reg || !(ops[update + 1].reads & reg)) return;
    unsigned after = 0;
    bool address = false;
    for (unsigned i = 0; i < update; ++i) {
        if (ops[i].writes & reg) return;
        if (ops[i].reads & reg) after = i + 1;
        if (ops[i].address & reg) address = true;
    }
    if (!address || after == update) return;
    const auto old = plan(costs, ops.first(count), count, Order::Original).score;
    std::rotate(ops.begin() + after, ops.begin() + update, ops.begin() + update + 1);
    const auto next = plan(costs, ops.first(count), count, Order::Original).score;
    if (!next.no_worse(old)) return;

    if (!function.debug_states.empty()) restrict_locations(function, words.subspan(after, update + 1 - after));
    // Advancing the counter can push a flag user into the next
    // issue-width group, counting from the loop head. Keep the chain
    // together on a tie if an independent store can pair either way.
    // The ops already include the move. The bundles still precede it.
    if (width >= 3) {
        for (unsigned i = after + 2; i < update; ++i) {
            if ((i + 1) % width || ops[i - 1].kind != Kind::Compare ||
                ops[i].kind != Kind::Store || ops[i + 1].kind != Kind::Simple ||
                !(ops[i - 1].writes & ops[i + 1].reads) || ops[i + 2].kind == Kind::Store ||
                !pair(costs, ops[i - 1], ops[i]) || !pair(costs, ops[i + 1], ops[i])) continue;
            std::swap(ops[i], ops[i + 1]);
            if (plan(costs, ops.first(count), count, Order::Original).score == next)
                std::rotate(words[i - 1].data(), words[i].data(), words[i].data() + words[i].size());
            else
                std::swap(ops[i], ops[i + 1]);
        }
    }
    const auto step = words[update];
    auto* to = words[after].data();
    if (!split) {
        std::rotate(to, step.data(), step.data() + step.size());
        return;
    }
    // A state from the latch need not hold in the header.
    for (auto& word : step) word.debug_state = 0;
    auto& code = head.instructions;
    code.insert(code.begin() + (to - code.data()), std::make_move_iterator(step.begin()),
                std::make_move_iterator(step.end()));
    tail.instructions.erase(tail.instructions.begin(), tail.instructions.begin() + std::ssize(step));
}

} // namespace

unsigned reload_latency(const Subtarget& subtarget, unsigned fallback) {
    const auto costs = subtarget.schedule();
    return costs.empty() ? fallback : costs[Load];
}

RangeSelect range_select(const Subtarget& subtarget) {
    const auto costs = subtarget.schedule();
    if (subtarget.issue_width() < 2 || costs.empty() || costs[Alu] != 1) return RangeSelect::Separate;
    // Allow the mask to issue alongside the comparison when its
    // latency fits within the original compare-to-select chain.
    if (costs[PairAlu] && costs[Shift] <= 2 * costs[Alu]) return RangeSelect::Mask;
    return RangeSelect::Chained;
}

bool schedule_values(machine::Function& function, const Subtarget& subtarget,
                     const native::RegisterFile& file, const native::CallPreservation& own) {
    const auto costs = subtarget.schedule();
    if (costs.empty() || subtarget.issue_width() < 2) return false;
    Pressure::Counts scratch{};
    for (unsigned b = 0; b < scratch.size(); ++b)
        for (auto reg : file.classes[b].order)
            if (file.available(reg) && !own.preserved_bits[reg.first]) ++scratch[b];
    const auto bank = [&](std::size_t id) {
        return function.virtual_register_classes[id] == machine::VirtualRegisterClass::Floating ? 1U : 0U;
    };
    const auto phi = [](const Word& i) { return i.opcode == Opcode::Phi; };
    const auto identity = [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
        return std::nullopt;
    };
    // Liveness models ordinary and PHI uses. Decline a function with
    // additional implicit inputs at a call.
    for (const auto& block : function.blocks)
        for (const auto& word : block.instructions)
            if (!word.live_across_call.empty()) return false;
    const auto live = native::virtual_liveness(function, phi);
    std::vector<Word> buffer;
    bool changed = false;
    constexpr unsigned window = 16;
    std::array<Op, window + 1> ops;
    struct Change { Bundle code; Plan plan; };
    std::vector<Change> pending;
    const auto schedule = [&](Bundle code, const native::LiveSet& out, const Word* end) {
        const auto count = static_cast<unsigned>(code.size());
        auto run = std::span(ops).subspan(window - count, count);
        Pressure pressure;
        for (unsigned i = 0; i < count; ++i) {
            const auto& word = code[i];
            auto& op = run[i];
            const auto result = word.defs.front().id;
            op.writes = pressure.value(result, bank(result));
            if (!op.writes) return;
            op.solo = bank(result) != 0;
            for (auto r : word.uses) {
                const auto bit = pressure.value(r.id, bank(r.id));
                if (!bit) return;
                op.reads |= bit;
            }
            if (op.kind == Kind::Load) {
                for (const auto& operand : word.operands)
                    if (!std::holds_alternative<machine::RegisterOperand>(operand) &&
                        !std::holds_alternative<machine::ImmediateOperand>(operand)) return;
                op.address = op.reads;
            }
        }
        // The flag definition stays fixed. Charge latency through it so
        // the list can pull a load away from its terminating comparison.
        auto scored = run;
        if (end && end->kind == machine::InstructionKind::Target && classify(*end) == Kind::Compare) {
            auto& compare = ops.back();
            compare = Op{Kind::Compare};
            for (auto reg : end->uses) {
                if (reg.kind != machine::RegisterKind::Virtual) return;
                const auto bit = pressure.value(reg.id, bank(reg.id));
                if (!bit) return;
                compare.reads |= bit;
            }
            scored = std::span(ops).last(count + 1);
        }
        const auto original = plan(costs, scored, count, Order::Original).score;
        if (!original.data_wait && !original.address_wait) return;
        Mask exit = 0;
        bool fits = true;
        out.each([&](std::size_t id) {
            const auto bit = pressure.value(static_cast<unsigned>(id), bank(id));
            if (!bit) fits = false;
            exit |= bit;
        });
        if (!fits || !pressure.prepare(std::span<const Op>(run), exit, scratch)) return;
        const auto next = plan(costs, scored, count, Order::PreserveMemory, &pressure);
        // Leave a single cycle to the physical scheduler. Moving a value
        // here can cost a copy or break an instruction fold.
        if (!next.score.cycles || next.score.cycles + 1 >= original.cycles || !next.score.improves(original) ||
            (next.score.data_wait == original.data_wait && next.score.address_wait == original.address_wait)) return;
        pending.push_back({code, next});
    };
    // Windows share live ranges and allocations. An early hoist can
    // delay work feeding a later, saturated window. Commit permutations
    // only if the entire block fits the call-clobbered registers.
    const auto fits = [&](const native::LiveSet& values) {
        Pressure::Counts used{};
        values.each([&](std::size_t id) { ++used[bank(id)]; });
        return used[0] <= scratch[0] && used[1] <= scratch[1];
    };
    for (auto& block : function.blocks) {
        const auto& edges = live.blocks[live.index(block.id)];
        if (!fits(edges.out)) continue;
        pending.clear();
        bool crowded = false;
        unsigned count = 0;
        bool producer = false;
        native::LiveSet out;
        const auto flush = [&](std::size_t begin) {
            if (count >= 3 && producer) {
                const auto code = Bundle(block.instructions);
                const auto end = begin + count;
                schedule(code.subspan(begin, count), out, end < code.size() ? &code[end] : nullptr);
            }
            count = 0;
            producer = false;
        };
        native::walk_liveness(block, edges, identity, phi,
            [&](std::size_t i, const auto& before, const auto& after) {
                if (crowded) return;
                if (!fits(before)) {
                    crowded = true;
                    return;
                }
                const auto& word = block.instructions[i];
                const auto kind = selected_kind(word);
                // Keep outgoing increments in place so an induction
                // update can coalesce with its PHI and post-index.
                if (kind == Kind::Stop || (kind == Kind::Load && clustered_load(function, block, i)) ||
                    ((word.opcode == Opcode::AddImmediate || word.opcode == Opcode::SubImmediate) &&
                     edges.out.contains(word.defs.front().id))) {
                    flush(i + 1);
                    return;
                }
                if (!count) out = after;
                producer |= kind == Kind::Load || kind == Kind::Multiply || kind == Kind::FloatAdd;
                ops[window - ++count] = Op{kind};
                if (count == window) flush(i);
            });
        if (crowded) continue;
        flush(0);
        // Selection attaches bindings to instructions. Move them together
        // so VariableLocations resolves them against the new live ranges
        // after allocation. Separate debug anchors appear only later,
        // during final word selection.
        for (const auto& [code, next] : pending) {
            buffer.clear();
            buffer.reserve(code.size());
            for (unsigned i = 0; i < code.size(); ++i)
                buffer.push_back(std::move(code[next.order[i]]));
            std::move(buffer.begin(), buffer.end(), code.begin());
            changed = true;
        }
    }
    return changed;
}

void schedule_words(machine::Function& function, const Subtarget& subtarget, const CompilerOptions& options) {
    if (subtarget.schedule().empty() || subtarget.issue_width() < 2) return;
    std::array<Op, Graph::capacity> window;
    std::array<Bundle, Graph::capacity> words;
    std::vector<Word> scratch;
    for (auto& block : function.blocks) {
        auto code = std::span(block.instructions);
        if (!function.debug_states.empty()) {
            const auto states = native::held_states(function, block);
            for (std::size_t i = 0; i < code.size(); ++i) code[i].debug_state = states[i];
        }
        unsigned count = 0;
        const auto flush = [&](bool branch) {
            if (count >= 2)
                schedule_run(function, std::span(words).first(count), std::span(window).first(count + branch),
                             subtarget.schedule(), options.rename_registers, scratch);
            count = 0;
        };
        while (!code.empty()) {
            const auto word = take_word(code);
            if (word.empty()) break;
            const auto op = describe(word.back());
            window[count] = op;
            if (op.kind == Kind::Stop || op.kind == Kind::Branch) {
                flush(op.kind == Kind::Branch);
            } else {
                words[count++] = word;
                if (count + 1 == window.size()) flush(false);
            }
        }
        flush(false);
    }
    // The next iteration's address use lies outside the window even on
    // dual-issue cores. Break ties early when that use costs extra.
    if (subtarget.schedule()[AddressExtra]) {
        const auto width = options.schedule_insns && options.register_allocation ? subtarget.issue_width() : 0;
        for (auto& block : function.blocks)
            schedule_counter(function, block, subtarget.schedule(), width, words, window);
    }
}

} // namespace cross::aarch64
