// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/schedule.hpp"

#include "backend/native/list_schedule.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/options.hpp"
#include "target/aarch64/costs.hpp"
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

enum class Kind { Stop, Simple, Compare, Shift, Rotate, Variable, Multiply, FloatAdd, Simd, Load, Store, Branch };

enum class Accumulate { None, Scalar, Vector, Long, Short, Pair };

struct Op {
    Kind kind{};
    Mask reads{};
    Mask writes{};
    Mask address{};
    Mask accumulator{};
    Instruction instruction{};
    Accumulate family{};
    unsigned delay{};
    unsigned forwarded{};
    unsigned interval{};
    bool solo{};
    bool wide{};
    bool product{};
    bool divider{};

    bool memory() const { return kind == Kind::Load || kind == Kind::Store; }
};

constexpr Mask unit(unsigned id) {
    if (id == zero_register) return 0;
    // W and X name one unit. Use bit 31 for NZCV and 32..63 for V registers.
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

// Widening products use the W multiplier. A bypass applies only
// when the result of the previous product feeds the addend alone.
void price_product(Op& op, const Word& word, const Subtarget& target, Pressure* pressure) {
    const auto code = Instruction::Madd;
    const bool narrow = word.uses.front().mode.bits == 32;
    if (narrow) {
        const auto form = form_cost(target, code, "madd/w");
        if (form != InstructionCostId{code}) {
            const auto& cost = target.instruction_cost(form);
            op.delay = cost.latency;
            op.interval = cost.issue;
        }
    }
    const auto acc = form_cost(target, code, narrow ? "madd/w-acc" : "madd/x-acc");
    if (acc == InstructionCostId{code}) return;
    op.forwarded = target.latency(acc);
    if (word.uses.size() != 3) return;
    const auto id = word.uses.back().id;
    if (id != word.uses[0].id && id != word.uses[1].id)
        op.accumulator = pressure ? pressure->value(id, 0) : unit(id);
}

std::optional<Instruction> arithmetic(Opcode code);
void price(Op& op, const Word& word, const Subtarget& target, Pressure* pressure);

Op describe(const Word& word, const Subtarget* target = nullptr) {
    auto kind = classify(word);
    bool pair = false;
    std::optional<Instruction> simd;
    if (target && kind == Kind::Stop && word.kind == machine::InstructionKind::Target) {
        const auto opcode = decode_opcode(word.opcode);
        switch (opcode) {
        case Opcode::LdrScalar: case Opcode::Load128:
            if (word.defs.size() == 1) kind = Kind::Load;
            break;
        case Opcode::LoadPair32:
        case Opcode::LoadPair64: case Opcode::LoadPair128:
            pair = true;
            if (word.defs.size() == 2 && vector_register(word.defs.front().id)) kind = Kind::Load;
            break;
        case Opcode::StorePair32:
        case Opcode::StorePair64: case Opcode::StorePair128:
            pair = true;
            [[fallthrough]];
        case Opcode::Store128:
            if (word.defs.empty() && !word.uses.empty() && vector_register(word.uses.front().id))
                kind = Kind::Store;
            break;
        case Opcode::VectorMov: simd = Instruction::VectorOrr; break;
        case Opcode::Fmov: simd = Instruction::Fmov; break;
        default: simd = arithmetic(opcode); break;
        }
        if (simd && word.defs.size() == 1) kind = Kind::Simd;
    }
    if (kind == Kind::Stop || word.kind == machine::InstructionKind::Call || word.frame_effect ||
        !word.frame_unwind.empty() || word.patch || word.local_program || !word.clobbers.empty() ||
        word.has_side_effects || word.may_trap || !word.ties.empty()) return {};
    Op op{kind};
    const auto supported = [target](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Physical &&
               (reg.id < frame_pointer || reg.id == zero_register || reg.id == flags ||
                (target && vector_register(reg.id)));
    };
    for (auto reg : word.uses) {
        if (target && op.memory() && reg.id == stack_pointer && reg.kind == machine::RegisterKind::Physical)
            continue;
        if (!supported(reg)) return {};
        op.reads |= unit(reg.id);
    }
    for (auto reg : word.defs) {
        if (!supported(reg)) return {};
        op.writes |= unit(reg.id);
    }
    if (op.memory()) {
        const bool store = kind == Kind::Store;
        const unsigned first = store ? (pair ? 2 : 1) : 0;
        if (word.operands.size() < first || (store && word.uses.empty())) return {};
        op.wide = (store ? word.uses : word.defs).front().mode.bits > 64;
        op.solo = pair || op.wide;
        for (const auto& operand : std::span(word.operands).subspan(first)) {
            if (const auto* r = std::get_if<machine::RegisterOperand>(&operand)) {
                if (!supported(r->value)) return {};
                op.address |= unit(r->value.id);
            } else if (const auto* frame = std::get_if<machine::FrameAddressOperand>(&operand)) {
                // No instruction in a window may change SP.
                if (!target || frame->base.id != stack_pointer) return {};
            } else if (!std::holds_alternative<machine::ImmediateOperand>(operand)) return {};
        }
    }
    if (kind == Kind::Simd) {
        op.instruction = *simd;
        price(op, word, *target, nullptr);
    }
    return op;
}

unsigned latency(Costs costs, const Op& def, const Op& user, Mask reaching, bool adjacent = false) {
    const auto producer = def.kind;
    const bool address = (reaching & user.address) != 0;
    if (producer == Kind::Multiply) {
        if (adjacent && def.forwarded && def.forwarded == user.forwarded && (reaching & user.accumulator))
            return def.forwarded;
        return (def.delay ? def.delay : costs[Multiply]) + (address ? costs[AddressExtra] : 0);
    }
    if (producer == Kind::Simd) {
        if (def.family == user.family && (reaching & user.accumulator) && (!def.product || adjacent))
            return def.forwarded;
        return def.delay;
    }
    if (producer == Kind::Load)
        return costs[address ? LoadAddress : user.kind == Kind::Store ? LoadStore : Load];
    if (producer == Kind::Compare && user.kind == Kind::Branch && costs[PairCompare]) return 0;
    const auto result = producer == Kind::Shift ? Shift : producer == Kind::Rotate ? Rotate :
        producer == Kind::Variable ? Variable : producer == Kind::FloatAdd ? Fadd : Alu;
    return costs[result] + (address ? costs[AddressExtra] : 0);
}

bool pair(Costs costs, const Op& a, const Op& b) {
    if (a.solo || b.solo) return false;
    if (a.kind == Kind::Compare && b.kind == Kind::Branch && (a.writes & b.reads))
        return costs[PairCompare];
    if ((a.writes & (b.reads | b.writes)) || (a.reads & b.writes)) return false;
    if (a.kind == Kind::Simd || b.kind == Kind::Simd) {
        // A full vector takes both halves of the SIMD pipeline. An
        // independent integer ALU operation can still issue beside it.
        const auto& other = a.kind == Kind::Simd ? b : a;
        if (other.kind == Kind::Simple || other.kind == Kind::Shift) return costs[PairAlu];
        if (a.wide || b.wide) return false;
        if (other.kind == Kind::Load) return costs[PairMemory];
        return other.kind == Kind::Simd && costs[PairAlu];
    }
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
        return latency(costs, a, b, reaching);
    }, [reorder_loads](const Op& a, const Op& b) {
        // Preserve transfer order around paired and full-width loads.
        // An earlier scalar read can otherwise delay a complete group.
        return a.memory() && b.memory() &&
               (!reorder_loads || a.solo || b.solo || a.kind == Kind::Store || b.kind == Kind::Store);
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
    struct Result { unsigned cycle{}; unsigned index{}; };
    struct Start { unsigned cycle; bool address; };
    std::array<Result, 64> writers{};
    Plan result;
    auto& score = result.score;
    const auto interval = [&](const Op& op) { return op.interval ? op.interval : costs[MultiplyIssue]; };
    unsigned multiply_run = 0;
    // Independent starts on the divider do not reserve the integer
    // SIMD pipe. Only a multi-cycle start restricts later issues.
    std::array<unsigned, 2> simd_ready{};
    unsigned length = 0;
    unsigned cycle = 0;
    const Op* first = nullptr;
    const auto start = [&](unsigned i) {
        const auto& op = ops[i];
        Start next{first && pair(costs, *first, op) ? cycle : score.cycles + 1, false};
        if (op.kind == Kind::Simd && op.interval > 1)
            next.cycle = std::max(next.cycle, simd_ready[op.divider]);
        for (Mask m = op.reads; m; m &= m - 1) {
            const auto reg = static_cast<unsigned>(std::countr_zero(m));
            const auto def = writers[reg];
            if (!def.cycle) continue;
            const bool address = (op.address & (Mask{1} << reg)) != 0;
            const bool adjacent = length && result.order[length - 1] == def.index;
            const auto ready = def.cycle + latency(costs, ops[def.index], op, Mask{1} << reg, adjacent);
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
            multiply_run = op.kind == Kind::Multiply ? multiply_run + interval(op) : 0;
        }
        first = next.cycle == cycle ? nullptr : &op;
        cycle = next.cycle;
        if (op.kind == Kind::Simd && op.interval > 1)
            simd_ready[op.divider] = cycle + op.interval;
        score.cycles = std::max(score.cycles, cycle + (op.kind == Kind::Multiply ? interval(op) - 1 : 0));
        for (Mask m = op.writes; m; m &= m - 1)
            writers[static_cast<unsigned>(std::countr_zero(m))] = {cycle, i};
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
            const bool defer = !costs.empty() && multiply_run >= costs[Multiply] &&
                               ops[i].kind == Kind::Multiply && interval(ops[i]) > 1;
            // An intervening vector instruction can lose the bypass
            // from a product to the next instruction's accumulator.
            bool bypass = false;
            if (length && ops[i].kind == Kind::Simd && ops[i].accumulator) {
                const auto& previous = ops[result.order[length - 1]];
                bypass = previous.family == ops[i].family && previous.forwarded < previous.delay &&
                         (previous.writes & ops[i].accumulator);
            }
            const bool early = bypass || ops[i].interval > 1;
            return std::pair{start(i).cycle, defer ? 2 : early ? 0 : 1};
        };
        const auto graph = dependences(costs, ops, order == Order::IndependentLoads);
        if (!graph.schedule(count, priority, issue, fits)) return {};
    } else
        for (unsigned i = 0; i < count; ++i) issue(i);
    if (count < ops.size()) issue(count);
    return result;
}

// Single machine operations, including forms that read their old
// destination. Leave fixed registers and multi-instruction expansions
// (constant pools, structure transfers, builtins) as window boundaries.
std::optional<Instruction> arithmetic(Opcode code) {
    using I = Instruction;
    switch (code) {
#define OP(name) case Opcode::name: return I::name
    OP(Fadd); OP(Fsub); OP(Fmul); OP(Fdiv); OP(Fneg); OP(Fabs); OP(Fsqrt);
    OP(Fminnm); OP(Fmaxnm); OP(Fmadd); OP(Fmsub); OP(Fnmsub);
    OP(Fcvt); OP(Scvtf); OP(Ucvtf); OP(Fcvtzs); OP(Fcvtzu);
    OP(VectorDup); OP(VectorMovi); OP(VectorFmov); OP(VectorTbl);
    case Opcode::VectorDupLane: return I::VectorDup;
    case Opcode::VectorInsert: case Opcode::VectorInsertLane: return I::VectorIns;
    // The signed and unsigned extrema have the same pipeline costs.
    case Opcode::VectorExtremum: return I::VectorCmgt;
    case Opcode::VectorMinMax: return I::VectorUmaxv;
    case Opcode::VectorMinMaxPair: return I::VectorUmaxp;
    OP(VectorAdd); OP(VectorSub); OP(VectorMul); OP(VectorNeg);
    OP(VectorUrhadd); OP(VectorUqadd); OP(VectorSabd); OP(VectorUabd);
    OP(VectorAnd); OP(VectorBic); OP(VectorOrr); OP(VectorOrn); OP(VectorEor); OP(VectorNot);
    OP(VectorCmeq); OP(VectorCmgt); OP(VectorCmge); OP(VectorCmhi); OP(VectorCmhs); OP(VectorCmtst);
    OP(VectorSshl); OP(VectorUshl); OP(VectorShl); OP(VectorSshr); OP(VectorUshr);
    OP(VectorUaddlp); OP(VectorSaddlp); OP(VectorUadalp); OP(VectorSadalp);
    OP(VectorAddp); OP(VectorUmaxp); OP(VectorAddv);
    OP(VectorFadd); OP(VectorFsub); OP(VectorFmul); OP(VectorFdiv);
    OP(VectorFcmeq); OP(VectorFcmge); OP(VectorFcmgt); OP(VectorFaddp); OP(VectorFneg);
    OP(VectorFmla); OP(VectorFmls); OP(VectorCnt); OP(VectorRbit); OP(VectorClz);
    OP(VectorRev32); OP(VectorRev64); OP(VectorScvtf); OP(VectorUcvtf);
    OP(VectorFcvtzs); OP(VectorFcvtzu); OP(VectorFcvtl); OP(VectorFcvtn);
    OP(VectorUxtl); OP(VectorSxtl); OP(VectorUxtl2); OP(VectorSxtl2); OP(VectorXtn);
    OP(VectorSmull); OP(VectorSmull2); OP(VectorUmull); OP(VectorUmull2);
    OP(VectorSmlal); OP(VectorUmlal); OP(VectorSmlal2); OP(VectorUmlal2);
    OP(VectorSmlsl); OP(VectorUmlsl); OP(VectorMla); OP(VectorMls);
    OP(VectorUzp1); OP(VectorUzp2); OP(VectorZip1); OP(VectorZip2);
    OP(VectorTrn1); OP(VectorTrn2); OP(VectorExt);
    OP(VectorSqxtn); OP(VectorSqxtun); OP(VectorUqxtn); OP(VectorShrn); OP(VectorRshrn);
    OP(VectorSqxtn2); OP(VectorSqxtun2); OP(VectorUqxtn2); OP(VectorShrn2); OP(VectorRshrn2);
#undef OP
    case Opcode::FmovImmediate: return I::Fmov;
    case Opcode::FmulElement: return I::Fmul;
    case Opcode::VectorFmulElement: return I::VectorFmul;
    case Opcode::VectorFmlaElement: return I::VectorFmla;
    case Opcode::VectorFmlsElement: return I::VectorFmls;
    case Opcode::VectorRev16: return I::Rev16;
    case Opcode::VectorSelect: return I::VectorBsl;
    case Opcode::VectorAddpScalar: return I::VectorAddp;
    case Opcode::VectorFaddpScalar: return I::VectorFaddp;
    case Opcode::VectorCmeqZero: return I::VectorCmeq;
    case Opcode::VectorCmgtZero: return I::VectorCmgt;
    case Opcode::VectorCmgeZero: return I::VectorCmge;
    case Opcode::VectorCmleZero: return I::VectorCmle;
    case Opcode::VectorCmltZero: return I::VectorCmlt;
    case Opcode::VectorFcmeqZero: return I::VectorFcmeq;
    case Opcode::VectorFcmgtZero: return I::VectorFcmgt;
    case Opcode::VectorFcmgeZero: return I::VectorFcmge;
    case Opcode::VectorFcmleZero: return I::VectorFcmle;
    case Opcode::VectorFcmltZero: return I::VectorFcmlt;
    default: return std::nullopt;
    }
}

void price(Op& op, const Word& word, const Subtarget& target, Pressure* pressure) {
    using I = Instruction;
    auto bits = word.defs.front().mode.bits;
    unsigned lane = 8;
    if (op.instruction == I::VectorAddv || op.instruction == I::VectorUmaxv ||
        op.instruction == I::VectorFdiv ||
        op.instruction == I::VectorScvtf || op.instruction == I::VectorUcvtf ||
        op.instruction == I::VectorFcvtzs || op.instruction == I::VectorFcvtzu) {
        const auto shape = std::get<machine::ImmediateOperand>(word.operands.back()).value;
        lane = 8U << ((shape >> 1) & 3);
        bits = shape & 1 ? 128 : 64;
    }
    auto id = vector_cost(target, op.instruction, bits, lane);
    if (word.opcode == Opcode::VectorDupLane) id = form_cost(target, I::VectorDup, "dup/lane");
    if (word.opcode == Opcode::VectorInsert) id = form_cost(target, I::VectorIns, "ins/gpr");
    if (bits == 32 && op.instruction == I::Fdiv) id = form_cost(target, I::Fdiv, "fdiv/s");
    if (bits == 32 && op.instruction == I::Fsqrt) id = form_cost(target, I::Fsqrt, "fsqrt/s");
    const auto& cost = target.instruction_cost(id);
    op.wide = bits > 64;
    op.delay = cost.latency;
    if (!target.schedule().empty() && (op.instruction == I::Fadd || op.instruction == I::Fsub))
        op.delay = target.schedule()[Fadd];
    op.interval = cost.issue;
    op.divider = op.instruction == I::Fdiv || op.instruction == I::VectorFdiv || op.instruction == I::Fsqrt;

    // Only matching accumulations bypass the full result latency. An
    // operand used both as a factor and as the addend needs the full delay.
    const auto accumulate = [&](Accumulate family, unsigned operand, std::string_view name) {
        op.family = family;
        op.forwarded = target.latency(form_cost(target, op.instruction, name));
        const auto value = std::get<machine::RegisterOperand>(word.operands[operand]).value;
        for (unsigned i = 0; i < word.operands.size(); ++i)
            if (const auto* r = std::get_if<machine::RegisterOperand>(&word.operands[i]);
                r && i != operand && r->value.id == value.id) return;
        op.accumulator = pressure ? pressure->value(value.id, 1) : unit(value.id);
    };
    const auto product = [&](Accumulate family, std::string_view name) {
        const auto bypass = form_cost(target, op.instruction, name);
        if (bypass == InstructionCostId{op.instruction}) return;
        op.family = family;
        op.product = true;
        op.forwarded = target.latency(bypass);
    };
    switch (op.instruction) {
    case I::VectorSmull: case I::VectorUmull: case I::VectorSmull2: case I::VectorUmull2:
        return product(Accumulate::Long, "smull/acc");
    case I::Fmul: return product(Accumulate::Scalar, "fmul/acc");
    case I::VectorFmul: return product(Accumulate::Vector, "fmul/acc");
    case I::Fmadd: case I::Fmsub: case I::Fnmsub:
        return accumulate(Accumulate::Scalar, 2, "fmadd/acc");
    case I::VectorFmla: case I::VectorFmls:
        return accumulate(Accumulate::Vector, 0, "fmla/acc");
    case I::VectorSmlal: case I::VectorUmlal: case I::VectorSmlal2: case I::VectorUmlal2:
    case I::VectorSmlsl: case I::VectorUmlsl:
        return accumulate(Accumulate::Long, 0, "smlal/acc");
    case I::VectorMla: case I::VectorMls:
        return accumulate(Accumulate::Short, 0, "mla/acc");
    case I::VectorUadalp: case I::VectorSadalp:
        return accumulate(Accumulate::Pair, 0, "uadalp/acc");
    default: return;
    }
}

// Single-result virtual operations and scalar FP stores. The memory
// edges keep each store ordered with every other access. Fixed endpoints,
// flag users and definitions and multiword instructions stay put.
Op selected_op(const Word& word, bool simd, bool store) {
    const auto virt = [](machine::Register r) { return r.kind == machine::RegisterKind::Virtual; };
    if (word.kind != machine::InstructionKind::Target ||
        (!store && (word.defs.size() != 1 || !virt(word.defs.front()))) ||
        !std::ranges::all_of(word.uses, virt) ||
        word.has_side_effects || (word.may_store && !store) || word.may_trap || word.frame_effect ||
        !word.frame_unwind.empty() || word.patch || word.local_program || !word.clobbers.empty() ||
        !word.ties.empty() || !word.constraints.empty() || !word.live_across_call.empty() ||
        !word.allocation_operands.empty() || !word.register_reservations.empty() ||
        !word.home_register_effects.empty() || !word.required_homes.empty() || word.spill_value) return {};
    if (simd) {
        if (const auto instruction = arithmetic(decode_opcode(word.opcode))) {
            Op op{Kind::Simd};
            op.instruction = *instruction;
            return op;
        }
    }
    switch (decode_opcode(word.opcode)) {
    case Opcode::Load128: return {Kind::Load};
    case Opcode::VectorSxtl: case Opcode::VectorUxtl: return {Kind::Shift};
    case Opcode::Fadd: case Opcode::Fsub: return {Kind::FloatAdd};
    case Opcode::MovImmediate:
        return {constant_instructions(std::get<machine::ImmediateOperand>(word.operands.front()).value,
                                     std::max<unsigned>(32, word.defs.front().mode.bits)) == 1 ? Kind::Simple : Kind::Stop};
    default: return {classify(word)};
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
            !std::has_single_bit(a.writes) || ((a.writes | b.writes) >> frame_pointer) ||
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

void schedule_run(machine::Function& function, std::span<Bundle> code,
                  std::span<Op> ops, Costs costs, bool rename,
                  std::vector<Word>& scratch) {
    const auto count = static_cast<unsigned>(code.size());
    const auto original = plan(costs, ops, count, Order::Original).score;
    auto best = plan(costs, ops, count, Order::PreserveMemory);
    if (!best.score.improves(original)) best.score = original;
    // Fill a stall with a later independent read. Keep every store
    // ordered with every access and stay within this straight-line run.
    if ((best.score.address_wait || best.score.data_wait) &&
        std::ranges::count(ops, Kind::Load, &Op::kind) > 1) {
        const auto reads = plan(costs, ops, count, Order::IndependentLoads);
        if (reads.score.improves(best.score) &&
            (reads.score.address_wait < best.score.address_wait || reads.score.data_wait < best.score.data_wait))
            best = reads;
    }
    const bool debug = !function.debug_states.empty();
    if (rename && reuse_destinations(code, ops)) {
        const auto alternative = plan(costs, ops, count, Order::PreserveMemory);
        if (alternative.score.improves(original) && alternative.score.cycles < best.score.cycles) {
            // A renamed destination no longer holds the old locations.
            if (debug) native::restrict_locations(function, code);
            apply_names(code, ops);
            best = alternative;
        }
    }
    if (best.score.cycles == original.cycles) return;
    if (debug) native::restrict_locations(function, code, std::span(best.order).first(count));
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

    if (!function.debug_states.empty())
        native::restrict_locations(function, words.subspan(after, update + 1 - after));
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
    // Without dual issue or an integer schedule the instruction
    // timings still cover runs of pure FP and SIMD arithmetic.
    const auto costs = subtarget.issue_width() < 2 ? Costs{} : subtarget.schedule();
    const bool simd = subtarget.in_order();
    if (!simd && costs.empty()) return false;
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
    constexpr unsigned short_window = 16;
    constexpr unsigned window = 48;
    std::array<Op, window + 1> ops;
    struct Change { Bundle code; Plan plan; };
    std::vector<Change> pending;
    const auto schedule = [&](Bundle code, const native::LiveSet& out, const Word* end, bool arithmetic_run,
                              Pressure::Counts limit) {
        const auto count = static_cast<unsigned>(code.size());
        auto run = std::span(ops).subspan(window - count, count);
        Pressure pressure;
        for (unsigned i = 0; i < count; ++i) {
            const auto& word = code[i];
            auto& op = run[i];
            if (op.kind != Kind::Store) {
                const auto result = word.defs.front().id;
                op.writes = pressure.value(result, bank(result));
                if (!op.writes) return;
                op.solo = bank(result) != 0;
            }
            for (auto r : word.uses) {
                const auto bit = pressure.value(r.id, bank(r.id));
                if (!bit) return;
                op.reads |= bit;
                if (op.kind == Kind::Store && bank(r.id) == 0) op.address |= bit;
            }
            if (simd && op.kind == Kind::Multiply) price_product(op, word, subtarget, &pressure);
            if (op.kind == Kind::Simd) {
                price(op, word, subtarget, &pressure);
                op.solo = costs.empty();
            } else if (arithmetic_run && op.kind == Kind::Load) {
                op.wide = word.defs.front().mode.bits > 64;
                op.solo = op.wide;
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
        if (!costs.empty() && end && end->kind == machine::InstructionKind::Target &&
            classify(*end) == Kind::Compare) {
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
        if (!fits || !pressure.prepare(std::span<const Op>(run), exit, limit)) return;
        const auto next = plan(costs, scored, count, Order::PreserveMemory, &pressure);
        // Leave a single cycle to the physical scheduler for the
        // integer runs it also handles.
        if (!next.score.cycles || !next.score.improves(original) ||
            (!arithmetic_run && next.score.cycles + 1 == original.cycles) ||
            (next.score.data_wait == original.data_wait && next.score.address_wait == original.address_wait)) return;
        pending.push_back({code, next});
    };
    const auto usage = [&](const native::LiveSet& values) {
        Pressure::Counts used{};
        values.each([&](std::size_t id) { ++used[bank(id)]; });
        return used;
    };
    const auto fits = [&](Pressure::Counts used) {
        return used[0] <= scratch[0] && used[1] <= scratch[1];
    };
    for (auto& block : function.blocks) {
        const auto& edges = live.blocks[live.index(block.id)];
        // If a block exceeds the scratch registers, retry just its
        // arithmetic chains and their memory accesses. A full integer
        // bank need not prevent staggering FP expressions across their
        // stores. Keep the original peak in any bank short of scratch
        // registers, counting live-through values too.
        const auto collect = [&](bool chains) {
            pending.clear();
            auto live_after = usage(edges.out);
            bool crowded = !chains && !fits(live_after);
            unsigned count = 0;
            bool producer = false;
            bool arithmetic_run = false;
            unsigned products = 0;
            native::LiveSet out;
            Pressure::Counts peak{};
            const auto flush = [&](std::size_t begin) {
                if (count >= 3 && producer && (!chains || arithmetic_run || products)) {
                    const auto code = Bundle(block.instructions);
                    const auto end = begin + count;
                    // Keep the original peak for integer products. Even
                    // one extra temporary can break accumulator coalescing.
                    auto limit = peak;
                    if (!products)
                        for (unsigned b = 0; b < limit.size(); ++b)
                            limit[b] = std::max(limit[b], scratch[b]);
                    schedule(code.subspan(begin, count), out, end < code.size() ? &code[end] : nullptr,
                             arithmetic_run, limit);
                }
                count = 0;
                producer = arithmetic_run = false;
                products = 0;
            };
            native::walk_liveness(block, edges, identity, phi,
                [&](std::size_t i, const auto& before, const auto& after) {
                    if (crowded) return;
                    const auto used = usage(before);
                    if (!chains && !fits(used)) {
                        crowded = true;
                        return;
                    }
                    const auto& word = block.instructions[i];
                    const bool store = simd && !costs.empty() && word.may_store && word.defs.empty() &&
                        (word.opcode == Opcode::Store32 || word.opcode == Opcode::Store64) &&
                        !word.uses.empty() && word.uses.front().kind == machine::RegisterKind::Virtual &&
                        bank(word.uses.front().id) == 1;
                    const auto op = selected_op(word, simd, store);
                    const auto kind = op.kind;
                    // Leave outgoing increments to coalesce with a PHI and post-index.
                    if (kind == Kind::Stop || (costs.empty() && kind != Kind::Simd) ||
                        (chains && kind != Kind::Multiply && kind != Kind::Simd && !store && kind != Kind::Load) ||
                        (kind == Kind::Load && clustered_load(function, block, i)) ||
                        ((word.opcode == Opcode::AddImmediate || word.opcode == Opcode::SubImmediate) &&
                         edges.out.contains(word.defs.front().id))) {
                        flush(i + 1);
                    } else {
                        if (!count) {
                            out = after;
                            peak = live_after;
                        }
                        for (unsigned b = 0; b < peak.size(); ++b) peak[b] = std::max(peak[b], used[b]);
                        arithmetic_run |= kind == Kind::Simd;
                        if (simd && kind == Kind::Multiply) ++products;
                        producer |= arithmetic_run || kind == Kind::Load || kind == Kind::Multiply ||
                                    kind == Kind::FloatAdd;
                        ops[window - ++count] = op;
                        // Double the integer window for runs dominated by
                        // products. Leave room for live-ins in the name mask.
                        const auto integer = products > short_window / 2 ? short_window * 2 : short_window;
                        const auto maximum = arithmetic_run ? window : integer;
                        if (count >= maximum || count + used[0] + used[1] >= Graph::capacity) flush(i);
                    }
                    live_after = used;
                });
            if (!crowded) flush(0);
            return !crowded;
        };
        if (!collect(false)) {
            if (!simd || !std::ranges::any_of(block.instructions, [](const Word& word) {
                    if (word.kind != machine::InstructionKind::Target) return false;
                    return classify(word) == Kind::Multiply || arithmetic(decode_opcode(word.opcode));
                })) continue;
            collect(true);
        }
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
            auto op = describe(word.back(), subtarget.in_order() ? &subtarget : nullptr);
            if (subtarget.in_order() && op.kind == Kind::Multiply)
                price_product(op, word.back(), subtarget, nullptr);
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
