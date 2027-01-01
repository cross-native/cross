// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"

#include "backend/native/scheduler.hpp"

namespace cross::arm {
namespace {

namespace sched = native::scheduler;
using sched::Mask;
using sched::Word;
using sched::Bundle;

enum Cost {
    Alu, Load, Multiply, Branch, Setup, Use, Address, StoreData, AddressExtra, ShiftExtra, Accumulate,
    DoubleLoad, MultipleLoad, Vload, ToVfp, FromVfp, Fadd, Fmul, Fmla, Facc, Simd, SimdMul, SimdAcc,
    Narrow, Pipeline, MultiplyUse, MultiplyIssue, DoubleExtra, FmulAcc, PairFp, End
};
enum class Pipe { Stop, Integer, Product, Memory, Float, Vector, Transfer };

struct Effect {
    Mask reads{}, writes{}, address{}, shifted{}, accumulator{};
    Pipe pipe{};
    unsigned delay{}, interval{1}, forwarding{};
    bool load{}, multiple{}, wide{}, extended{}, double_precision{};
};

struct Model {
    const std::vector<unsigned>& cost;
    unsigned width;
    struct State {
        unsigned product{}, floating{}, load{};
    };

    explicit Model(const Subtarget& cpu) : cost(cpu.schedule()), width(cpu.issue_width()) {}
    bool enabled() const { return cost.size() == End && cost[Use] && cost[Address]; }

    unsigned latency(const Effect& a, const Effect& b, Mask bits, bool) const {
        if (a.load && !a.multiple && !a.wide) {
            if ((bits & b.address) || (a.extended && !cost[Narrow]) || b.pipe == Pipe::Product)
                return cost[Address];
            if (b.pipe == Pipe::Memory && cost[StoreData]) return cost[StoreData];
        }
        if (a.forwarding && !(bits & ~b.accumulator) && a.pipe == b.pipe &&
            a.double_precision == b.double_precision) return a.forwarding;
        return a.delay + (a.pipe == Pipe::Integer && (b.address & bits) ? cost[AddressExtra] : 0) +
               (b.shifted & bits ? cost[ShiftExtra] : 0);
    }
    bool ordered(const Effect& a, const Effect& b, sched::Order order) const {
        return a.pipe == Pipe::Memory && b.pipe == Pipe::Memory &&
               (order != sched::Order::IndependentLoads || !a.load || !b.load);
    }
    bool pair(const Effect& a, const Effect& b) const {
        if (width < 2 || a.multiple || b.multiple || a.interval > 1 || b.interval > 1) return false;
        if (a.pipe == b.pipe) return a.pipe == Pipe::Integer || (a.pipe == Pipe::Float && cost[PairFp]);
        return !(a.wide && b.wide);
    }
    unsigned ready(const State& s, const Effect& op) const {
        if (op.pipe == Pipe::Memory) return 0;
        if (op.pipe == Pipe::Product) return std::max(s.load, s.product);
        if (op.pipe == Pipe::Float) return std::max(s.load, s.floating);
        return s.load;
    }
    unsigned issue(State& s, const Effect& op, unsigned cycle, bool) const {
        if (op.pipe == Pipe::Product) s.product = cycle + op.interval;
        if (op.pipe == Pipe::Float) s.floating = cycle + op.interval;
        if (op.load && cost[Pipeline]) s.load = cycle + 2;
        return op.pipe == Pipe::Memory ? cycle + op.interval - 1 : cycle;
    }
    int priority(const State&, const Effect&, const Effect*) const { return 0; }
    bool load(const Effect& op) const { return op.load; }

    bool describe(const Word& word, Effect& e) const {
        if (word.kind != machine::InstructionKind::Target || word.frame_effect || !word.frame_unwind.empty() ||
            word.local_program || word.patch || word.is_volatile_access || word.has_side_effects || word.may_trap ||
            !word.clobbers.empty() || word.condition_predicate.valid()) return false;
        const auto op = opcode(word.opcode);
        e = {};
        e.pipe = Pipe::Integer;
        e.delay = cost[Alu];
        switch (op) {
        case Op::Mov: case Op::Movw: case Op::Movt: case Op::Mvn: case Op::Add: case Op::Sub: case Op::Rsb:
        case Op::And: case Op::Orr: case Op::Eor: case Op::Bic: case Op::Lsl: case Op::Lsr: case Op::Asr:
        case Op::Ror: case Op::Clz: case Op::Rev: case Op::Rev16: case Op::Uxtb: case Op::Uxth: case Op::Sxtb:
        case Op::Sxth: case Op::Uxtab: case Op::Uxtah: case Op::Ubfx: case Op::Sbfx: case Op::AddLsl:
        case Op::Adds: case Op::Subs: case Op::Rsbs: case Op::Adc: case Op::Sbc: case Op::Rsc:
        case Op::Adcs: case Op::Sbcs: case Op::Tst: case Op::Cmn: case Op::Cmp: case Op::Teq:
        case Op::Movs: case Op::Mvns: case Op::Ands: case Op::Orrs: case Op::Eors: case Op::Bics:
        case Op::Lsls: case Op::Lsrs: case Op::Asrs: case Op::Rors:
            break;
        case Op::Mul: case Op::Mla: case Op::Mls: case Op::Smull: case Op::Umull:
        case Op::Umlal: case Op::Smlal: case Op::Umaal:
            e.pipe = Pipe::Product;
            e.delay = cost[MultiplyUse] ? cost[MultiplyUse] : cost[Multiply];
            e.interval = std::max(1U, cost[MultiplyIssue]);
            e.forwarding = cost[Accumulate];
            break;
        case Op::Ldr: case Op::Ldrb: case Op::Ldrh: case Op::Ldrsb: case Op::Ldrsh: case Op::Literal:
        case Op::Vldr: case Op::Vliteral: case Op::Ldm: case Op::Ldrd:
            e.load = true;
            [[fallthrough]];
        case Op::Str: case Op::Strb: case Op::Strh: case Op::Vstr: case Op::Strd: case Op::Stm: {
            e.pipe = Pipe::Memory;
            e.wide = op == Op::Vldr || op == Op::Vstr || op == Op::Vliteral;
            e.multiple = op == Op::Ldm || op == Op::Stm || op == Op::Ldrd || op == Op::Strd;
            if (!e.load && word.uses.empty()) return false;
            const auto count = static_cast<unsigned>(e.load ? word.defs.size() : word.uses.size() - 1);
            if (e.multiple && (count < 2 || count > 15)) return false;
            e.interval = e.multiple ? (count + 1) / 2 : 1;
            e.delay = e.wide ? cost[Vload] : op == Op::Ldm ? cost[MultipleLoad] :
                      op == Op::Ldrd ? cost[DoubleLoad] : cost[Use];
            if (e.delay && e.multiple) e.delay += e.interval - 1;
            e.extended = op == Op::Ldrsb || op == Op::Ldrsh;
            if (cost[Narrow] && (e.extended || op == Op::Ldrb || op == Op::Ldrh)) e.delay = cost[Narrow];
            break;
        }
        case Op::Vcopy:
            if (!cost[Fadd]) return false;
            e.pipe = Pipe::Float;
            break;
        case Op::Vmov:
            if (word.defs.empty() || word.uses.empty()) return false;
            e.pipe = Pipe::Transfer;
            e.delay = cost[floating(word.defs[0].id) ? ToVfp : FromVfp];
            break;
        case Op::Vadd: case Op::Vsub: case Op::Vabs: case Op::Vneg: case Op::Vmul:
        case Op::Vmla: case Op::Vmls: case Op::Vnmls:
        case Op::Vcvt: case Op::Vsigned: case Op::Vunsigned: case Op::VtoSigned: case Op::VtoUnsigned:
            e.pipe = Pipe::Float;
            if (op == Op::Vmla || op == Op::Vmls || op == Op::Vnmls) {
                e.delay = cost[Fmla];
                e.forwarding = cost[Facc];
            } else {
                e.delay = cost[op == Op::Vmul ? Fmul : Fadd];
                if (op == Op::Vmul) e.forwarding = cost[FmulAcc];
            }
            e.double_precision = !word.defs.empty() && word.defs[0].mode.bits == 64;
            if ((op == Op::Vmul || op == Op::Vmla || op == Op::Vmls || op == Op::Vnmls) &&
                e.double_precision && e.delay) {
                e.delay += cost[DoubleExtra];
                e.interval += cost[DoubleExtra];
            }
            break;
        case Op::Nadd: case Op::Nsub: case Op::Nand: case Op::Nor: case Op::Nxor: case Op::Nnot:
        case Op::Nmul: case Op::Nmla: case Op::Nmls: case Op::Nfadd: case Op::Nfsub: case Op::Nfmul:
        case Op::Nfmla: case Op::Nfma:
            e.pipe = Pipe::Vector;
            e.wide = true;
            if (op == Op::Nfmla || op == Op::Nfma) {
                e.delay = cost[Fmla];
                e.forwarding = cost[Facc];
            } else if (op == Op::Nmla || op == Op::Nmls || op == Op::Nmul) {
                e.delay = cost[SimdMul];
                e.forwarding = cost[SimdAcc];
            } else if (op == Op::Nfadd || op == Op::Nfsub || op == Op::Nfmul)
                e.delay = cost[op == Op::Nfmul ? Fmul : Fadd];
            else e.delay = cost[Simd];
            break;
        default: return false;
        }
        return e.delay != 0;
    }
};

// The upper half of the D bank has no scalar names. Reserve the PC
// bit for APSR, since no operation mentioning PC enters a window.
Mask physical(machine::Register reg) {
    const auto id = reg.id;
    if (id == apsr) return Mask{1} << pc;
    if (id < pc) return Mask{1} << id;
    if (!floating(id)) return 0;
    const unsigned size = (reg.mode.bits + 31U) / 32;
    if (!size || size > 4 || id + size > apsr) return 0;
    if (id >= 48) return ((Mask{1} << ((size + 1) / 2)) - 1) << (48 + (id - 48) / 2);
    return ((Mask{1} << size) - 1) << id;
}

template<class Unit>
bool operands(const Word& word, Effect& e, Unit unit) {
    const auto op = opcode(word.opcode);
    for (auto reg : word.defs) {
        const auto bit = unit(reg);
        if (!bit) return false;
        e.writes |= bit;
    }
    Mask other = 0;
    unsigned index = 0;
    for (auto reg : word.uses) {
        const auto bit = unit(reg);
        if (!bit) return false;
        e.reads |= bit;
        if (e.pipe == Pipe::Memory && (e.load || (e.multiple ? index + 1 == word.uses.size() : index > 0)))
            e.address |= bit;
        if (e.pipe == Pipe::Integer && index == 1 && (op == Op::AddLsl || word.operands.size() > 2))
            e.shifted |= bit;
        if ((e.pipe == Pipe::Product && index >= 2) ||
            (e.forwarding && e.pipe != Pipe::Product && !index && word.uses.size() >= 3))
            e.accumulator |= bit;
        else other |= bit;
        ++index;
    }
    e.accumulator &= ~other;
    return true;
}
} // namespace

void schedule_values(machine::Function& f, const Subtarget& cpu, const native::RegisterFile& file,
                     const native::CallPreservation& own) {
    const Model model(cpu);
    if (!model.enabled() || file.classes.size() < 2) return;
    // Destructive arithmetic and reusing a load destination can
    // serialize independent chains once the registers are assigned.
    const auto byte_load = [](const Word& i) {
        return (i.opcode == Op::Ldrb || i.opcode == Op::Ldrsb) && !i.uses.empty();
    };
    bool useful = false;
    for (const auto& block : f.blocks) {
        unsigned count = 0, loads = 0, products = 0;
        for (const auto& i : block.instructions) {
            if (!i.live_across_call.empty()) return;
            const auto op = opcode(i.opcode);
            if ((op >= Op::Vadd && op <= Op::Vnmls) || op == Op::Nmul || op == Op::Nfmul)
                useful |= ++count >= 3;
            loads += byte_load(i);
            products += op == Op::Mul || op == Op::Mla || op == Op::Mls;
            useful |= loads >= 2 && products >= 2;
        }
    }
    if (!useful) return;
    const auto phi = [](const Word& i) { return i.opcode == Op::Phi; };
    const auto select = [&](const machine::Block& block, std::size_t i, const auto&, bool, Effect& e) {
        const auto& word = block.instructions[i];
        const auto virt = [](machine::Register r) { return r.kind == machine::RegisterKind::Virtual; };
        // A store between two chains of arithmetic keeps its place among
        // the accesses, but does not part the chains.
        const bool store = word.opcode == Op::Vstr && word.defs.empty() && word.may_store;
        if ((!store && (word.may_store || word.defs.size() != 1 || !virt(word.defs.front()))) ||
            !std::ranges::all_of(word.uses, virt) || !word.constraints.empty() || word.spill_value || !word.allocation_operands.empty() ||
            !word.register_reservations.empty() || !word.home_register_effects.empty() || !word.required_homes.empty() ||
            !model.describe(word, e) || (!word.ties.empty() && e.pipe != Pipe::Float)) return sched::Member{};
        if (e.pipe == Pipe::Transfer) {
            // Before allocation the register number does not identify
            // the bank. Only schedule single-word transfers into VFP.
            if (!sched::bank(f, word.defs.front().id) || word.defs.front().mode.bits != 32 ||
                word.uses.size() != 1 || sched::bank(f, word.uses.front().id)) return sched::Member{};
            e.delay = model.cost[ToVfp];
        }
        const bool arithmetic = e.pipe == Pipe::Float || e.pipe == Pipe::Vector;
        return sched::Member{true, arithmetic || byte_load(word), arithmetic, false};
    };
    const auto schedule = [&](Bundle code, std::span<Effect> ops, const native::LiveSet& out,
                              const Word*, bool arithmetic, sched::Counts limit, sched::Sequence& order) {
        const auto count = static_cast<unsigned>(code.size());
        if (!arithmetic) {
            // Byte streams need distinct destinations even when pointer
            // recurrences have replaced their shared register index.
            // Leave word loads for physical scheduling to avoid extending
            // full-width products across their inputs.
            if (std::ranges::count_if(code, byte_load) < 2) return false;
        }
        sched::Pressure pressure;
        const auto bank = [&](std::size_t id) { return sched::bank(f, id); };
        // Chains of floating values can fill the volatile registers.
        unsigned bits = 0;
        for (const auto& word : code) for (const auto* regs : {&word.defs, &word.uses})
            for (const auto reg : *regs) if (bank(reg.id)) bits = std::max<unsigned>(bits, reg.mode.bits);
        if (const auto kind = bits ? file.class_for(machine::VirtualRegisterClass::Floating, bits) : std::nullopt)
            limit[1] = std::max(limit[1], static_cast<unsigned>(std::ranges::count_if(file.classes[*kind].order, [&](auto color) {
                return file.available(color) && !own.preserved_bits[color.first];
            })));
        for (unsigned i = 0; i < count; ++i)
            if (!operands(code[i], ops[i], [&](auto reg) { return pressure.value(reg.id, bank(reg.id)); }))
                return false;
        return sched::plan_values(model, std::span<const Effect>(ops.first(count)), count, pressure,
                                  out, limit, bank, !arithmetic, order);
    };
    sched::values<Effect>(f, file, own, {4, 12, 12, 32, false, false, true}, phi, select,
                          [](const auto&) { return false; }, schedule);
}

void schedule_words(machine::Function& f, const Subtarget& cpu, bool rename) {
    const Model model(cpu);
    if (!model.enabled()) return;
    const auto marker = [](const Word& word) { return word.opcode == Op::DebugAnchor; };
    const auto select = [&](const Word& word, Effect& e) {
        using Boundary = sched::Boundary;
        if (!model.describe(word, e) || !operands(word, e, physical) || (e.writes & (Mask{1} << sp)))
            return Boundary::Stop;
        if (word.opcode == Op::Cmp || word.opcode == Op::Cmn || word.opcode == Op::Tst || word.opcode == Op::Teq)
            return Boundary::Consumer;
        return Boundary::Movable;
    };
    const auto schedule = [&](std::span<Bundle> words, std::span<Effect> ops, const Word*, sched::Sequence& order) {
        const auto count = static_cast<unsigned>(words.size());
        Mask pending = 0;
        bool dependent = false;
        for (const auto& op : ops) {
            dependent |= (pending & op.reads) != 0;
            if (op.delay > 1) pending |= op.writes;
        }
        if (!dependent) return false;
        const std::span<const Effect> run = ops;
        const auto original = sched::plan(model, run, count, sched::Order::Original).score;
        if (!original.data_wait && !original.address_wait) return false;
        const auto eligible = [](const Effect& a, const Effect& b, const Word& load, const Word& user) {
            // No writeback, implicit destinations, flags or shifted input
            // whose forwarding information would refer to the old name.
            if (load.opcode == Op::Vmov && (user.opcode == Op::Vsigned || user.opcode == Op::Vunsigned))
                return load.defs.size() == 1 && load.defs[0].mode.bits == 32 &&
                       user.defs.size() == 1 && user.defs[0].mode.bits == 32 &&
                       user.uses.size() == 1 && user.ties.empty() &&
                       floating(load.defs[0].id) && floating(user.defs[0].id);
            return a.load && !a.wide && !a.multiple && load.defs.size() == 1 &&
                   b.pipe == Pipe::Integer && user.opcode != Op::Mov && user.ties.empty() &&
                   !((a.writes | b.writes) >> sp) && !(a.writes & b.shifted);
        };
        return sched::schedule_run(f, words, ops, model, original, rename, eligible, order);
    };
    sched::words<Effect>(f, 16, marker, select, schedule);
}

} // namespace cross::arm
