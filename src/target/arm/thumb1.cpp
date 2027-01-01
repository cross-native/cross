// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"
#include "backend/native/list_schedule.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <ranges>

namespace cross::arm {
namespace {

using machine::Instruction;
using machine::InstructionKind;
using machine::Register;
using native::immediate_operand;
using native::register_operand;

bool writes_flags(const Instruction& i) {
    return std::ranges::find(i.defs, hard(apsr)) != i.defs.end();
}

bool arm_product(const Instruction& i) {
    return i.opcode == Op::Umull || i.opcode == Op::Smull || i.opcode == Op::LongProduct;
}

// The Thumb arithmetic forms have a mandatory flag output. Destructive
// instructions keep their SSA inputs until allocation has tried the tie.
void arithmetic(Instruction& i) {
    if (i.defs.empty() || (i.defs.front().id == sp && i.defs.front().kind == machine::RegisterKind::Physical)) return;
    const auto reg = [](const auto& arg) { return std::holds_alternative<machine::RegisterOperand>(arg); };
    unsigned tie = 2;
    switch (opcode(i.opcode)) {
    case Op::Mov:
        if (!i.uses.empty()) return;
        i.opcode = Op::Movs;
        break;
    case Op::Add: case Op::Sub: case Op::Adds: case Op::Subs:
        if (i.uses[0].kind == machine::RegisterKind::Physical &&
            std::ranges::any_of(i.uses, [](auto r) { return r.id >= 8; })) return;
        if (auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[1]); imm && imm->value >= 8) tie = 0;
        i.opcode = i.opcode == Op::Sub || i.opcode == Op::Subs ? Op::Subs : Op::Adds;
        break;
    case Op::Lsl: case Op::Lsr: case Op::Asr:
        if (reg(i.operands[1])) tie = 0;
        i.opcode = i.opcode == Op::Lsl ? Op::Lsls : i.opcode == Op::Lsr ? Op::Lsrs : Op::Asrs;
        break;
    case Op::Rsb: i.opcode = Op::Rsbs; break;
    case Op::Mvn: i.opcode = Op::Mvns; break;
    case Op::Ror: i.opcode = Op::Rors; tie = 0; break;
    case Op::Adc: case Op::Adcs: i.opcode = Op::Adcs; tie = 0; break;
    case Op::Sbc: case Op::Sbcs: i.opcode = Op::Sbcs; tie = 0; break;
    case Op::Mul: i.opcode = Op::Muls; tie = 1; break;
    case Op::Eor: i.opcode = Op::Eors; tie = 0; break;
    case Op::And: i.opcode = Op::Ands; tie = 0; break;
    case Op::Orr: i.opcode = Op::Orrs; tie = 0; break;
    case Op::Bic: i.opcode = Op::Bics; tie = 0; break;
    default: return;
    }
    if (!writes_flags(i)) i.defs.push_back(hard(apsr));
    if (tie < 2 && i.ties.empty()) i.ties.push_back({0, static_cast<std::uint16_t>(tie)});
}

bool unassigned_phi(const machine::Function& f, const Instruction& i, std::vector<bool>& used) {
    if (i.opcode != Op::Phi) return false;
    const auto mark = [&](Register r) {
        if (r.kind == machine::RegisterKind::Virtual && !f.virtual_register_assignments[r.id]) used[r.id] = true;
    };
    for (auto r : i.defs) mark(r);
    for (auto r : i.uses) mark(r);
    for (const auto& operand : i.operands)
        if (const auto* r = std::get_if<machine::RegisterOperand>(&operand)) mark(r->value);
    return true;
}

} // namespace

// Schedule backwards before tying the short arithmetic forms. Fixed
// registers (including carry) end a region. Keep memory in source order.
static bool movable(const Instruction& i) {
    const auto virt = [](Register r) { return r.kind == machine::RegisterKind::Virtual; };
    if (i.kind != InstructionKind::Target || i.defs.size() != 1 || !virt(i.defs[0]) ||
        !std::ranges::all_of(i.uses, virt) || i.has_side_effects || i.may_trap || i.is_volatile_access ||
        i.patch || i.frame_effect || !i.clobbers.empty() || !i.constraints.empty() || !i.ties.empty() ||
        !i.required_homes.empty() || !i.register_reservations.empty() || i.local_program) return false;
    const auto op = opcode(i.opcode);
    return op == Op::Mov || op == Op::Literal || op == Op::Mvn || op == Op::Mul ||
           op == Op::Add || op == Op::Sub || op == Op::Rsb || op == Op::And ||
           (op >= Op::Orr && op <= Op::Ror) || (op >= Op::Ldr && op <= Op::Ldrsh) ||
           op == Op::Rev || op == Op::Rev16 || (op >= Op::Uxtb && op <= Op::Sxth);
}

static void schedule_low(std::span<Instruction> code, const native::LiveSet& out, unsigned colors) {
    using Mask = std::uint64_t;
    struct Step {
        Mask reads{}, writes{};
        bool load{};
        Mask before(Mask live) const { return (live & ~writes) | reads; }
    };
    native::SchedulePressure<1> names;
    Mask live = 0;
    bool fits = true;
    out.each([&](auto id) {
        const auto bit = names.value(static_cast<unsigned>(id), 0);
        if (!bit) fits = false;
        live |= bit;
    });
    if (!fits) return;
    std::array<Step, native::ScheduleGraph::capacity> steps;
    const auto n = static_cast<unsigned>(code.size());
    for (unsigned k = 0; k < n; ++k) {
        const auto& i = code[n - k - 1];
        auto& step = steps[k];
        step.load = i.may_load;
        step.writes = names.value(i.defs[0].id, 0);
        if (!step.writes) return;
        for (auto r : i.uses) {
            const auto bit = names.value(r.id, 0);
            if (!bit) return;
            step.reads |= bit;
        }
    }
    const auto pressure = [colors](Mask live) {
        const auto count = static_cast<unsigned>(std::popcount(live));
        return count > colors ? count - colors : 0U;
    };
    auto incoming = live;
    unsigned old = 0;
    for (unsigned k = 0; k < n; ++k)
        old += pressure(incoming = steps[k].before(incoming));
    if (!old) return;
    const auto graph = native::ScheduleGraph::build<Step>({steps.data(), n},
        [](auto&, auto&, Mask) { return 0U; }, [](auto& a, auto& b) { return a.load && b.load; });
    std::array<unsigned, native::ScheduleGraph::capacity> order;
    unsigned pos = n, cost = 0;
    const auto rank = [&](unsigned i) { return std::popcount(steps[i].before(live)); };
    const auto issue = [&](unsigned i) {
        order[--pos] = n - i - 1;
        live = steps[i].before(live);
        cost += pressure(live);
    };
    if (!graph.schedule(n, rank, issue, [](unsigned) { return true; }) || cost >= old) return;
    std::vector<Instruction> result;
    result.reserve(n);
    for (unsigned k = 0; k < n; ++k) result.push_back(std::move(code[order[k]]));
    std::move(result.begin(), result.end(), code.begin());
}

// A postincrement selected before the transfer makes the two
// versions of the cursor interfere at the loop backedge. Move the
// update past that access. Stay inside a schedulable window so the
// mandatory flag output cannot split a compare from its consumer.
static void sink_cursor_steps(std::span<Instruction> code) {
    for (std::size_t n = 1; n < code.size(); ++n) {
        const auto& access = code[n];
        const auto base = access.may_store ? 1U : 0U;
        if (!memory(opcode(access.opcode)) || access.uses.size() <= base ||
            !access.live_across_call.empty()) continue;
        for (auto k = n; k && n - k < 4;) {
            const auto& step = code[--k];
            if (!movable(step)) break;
            if ((step.opcode != Op::Add && step.opcode != Op::Sub) ||
                step.uses.size() != 1 || step.uses[0] != access.uses[base]) continue;
            const auto window = code.subspan(k, n - k + 1);
            if (std::ranges::none_of(window.subspan(1), [&](const auto& i) {
                    return std::ranges::find(i.uses, step.defs[0]) != i.uses.end();
                }))
                std::ranges::rotate(window, window.begin() + 1);
            break;
        }
    }
}

void schedule_thumb1(machine::Function& f, const native::RegisterFile& file, bool speed) {
    unsigned colors = 0;
    for (auto r : file.classes.front().order) colors += file.available(r);
    const auto live = native::virtual_liveness(f, [](const Instruction& i) { return i.opcode == Op::Phi; });
    for (auto& block : f.blocks) {
        auto out = live.blocks[live.index(block.id)].out;
        auto& code = block.instructions;
        for (auto end = code.size(); end;) {
            auto begin = end;
            while (begin && end - begin < native::ScheduleGraph::capacity && movable(code[begin - 1])) --begin;
            if (end - begin >= 3) schedule_low(std::span(code).subspan(begin, end - begin), out, colors);
            if (begin == end) --begin;
            while (end > begin) {
                const auto& i = code[--end];
                for (auto r : i.defs) if (r.kind == machine::RegisterKind::Virtual) out.erase(r.id);
                for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) out.insert(r.id);
            }
        }
        if (speed) sink_cursor_steps(code);
    }
}

void constrain_thumb1(machine::Function& f, native::AllocationPolicy& policy) {
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (arm_product(i)) i.clobbers.push_back(hard(ip));
        if (i.kind == InstructionKind::Target) arithmetic(i);
    }
    policy.destructive = [](const Instruction& i) { return std::vector<machine::OperandTie>(i.ties.begin(), i.ties.end()); };
}

// All the slots in a spill color have disjoint lifetimes, including
// parallel copies. Count PHI inputs where the copies actually run.
void thumb_homes(machine::Function& f, const native::RegisterFile& file, OptimizationGoal goal,
                 bool invariants, unsigned scratch, bool fast_stack) {
    const bool speed = goal == OptimizationGoal::Speed;
    const bool size = goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize;
    std::vector<unsigned> available;
    if (!file.reserved.contains(ip)) available.push_back(ip);
    // A move to a high register takes the same two bytes as an
    // SP-relative spill. Only IP costs no extra saves and restores.
    if (!size) for (unsigned r = 8; r <= fp; ++r)
        if (!file.reserved.contains(r)) available.push_back(r);
    const auto weights = speed ? native::estimated_block_frequencies(f, 1024) : std::vector<std::uint64_t>{};
    const auto weight = [&](machine::BlockId b) { return speed ? weights[b.value] : 1; };
    std::vector<std::optional<unsigned>> color(f.virtual_registers.size());
    for (const auto& s : f.stack_slots)
        if (!s.elided && s.spill_for && s.frame_color) color[s.spill_for->value] = s.frame_color;
    std::map<unsigned, std::uint64_t> counts;
    struct Word {
        machine::Operand value;
        std::uint64_t count = 0;
    };
    using Key = std::pair<std::string, std::int64_t>;
    std::map<Key, Word> literals;
    const auto literal = [](const Instruction& i) -> std::optional<Key> {
        if (i.opcode != Op::Literal || !i.uses.empty() || i.defs.size() != 1 ||
            i.defs.front().kind != machine::RegisterKind::Virtual || i.operands.size() != 1) return {};
        if (const auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[0]))
            return Key{"", static_cast<unsigned>(imm->value)};
        if (const auto* sym = std::get_if<machine::SymbolOperand>(&i.operands[0]);
            sym && !sym->name.empty() && !sym->is_function && !sym->patch_cell && !sym->jump_table)
            return Key{sym->name, sym->addend};
        return {};
    };
    for (const auto& b : f.blocks) for (const auto& i : b.instructions) {
        for (const auto* list : {&i.uses, &i.defs, &i.clobbers})
            for (auto r : *list) if (r.kind == machine::RegisterKind::Physical) std::erase(available, r.id);
        if (speed && invariants) {
            if (const auto key = literal(i)) {
                auto& word = literals[*key];
                word.value = i.operands[0];
                word.count += weight(b.id);
            }
        }
        if (i.opcode == Op::Phi && speed) {
            const auto dest = color[i.defs[0].id];
            for (std::size_t j = 0; j < i.operands.size(); j += 2) {
                const auto r = std::get<machine::RegisterOperand>(i.operands[j + 1]).value;
                const auto src = r.kind == machine::RegisterKind::Virtual ? color[r.id] : std::nullopt;
                if (src == dest) continue;
                const auto w = weight(std::get<machine::BlockOperand>(i.operands[j]).target);
                if (src) counts[*src] += w;
                if (dest) counts[*dest] += w;
            }
        }
        if (i.spill_value && color[i.spill_value->value])
            counts[*color[i.spill_value->value]] += weight(b.id);
    }
    std::vector<bool> phis(f.virtual_registers.size());
    if (!speed) for (const auto& b : f.blocks) for (const auto& i : b.instructions) unassigned_phi(f, i, phis);
    for (const auto& s : f.stack_slots) {
        if (!s.frame_color || s.elided) continue;
        if (!s.spill_for || phis[s.spill_for->value] || s.size != 4 ||
            f.virtual_register_assignments[s.spill_for->value]) counts.erase(*s.frame_color);
    }
    // A repeated pool load stalls instruction fetch in a narrow ROM.
    // Keep the hottest words in preserved registers across the loop.
    const auto preserve = [&](unsigned r) {
        const auto reg = hard(r);
        native::add_callee_save(f, reg, "$save." + name(reg));
    };
    std::map<unsigned, machine::Operand> cached;
    for (const auto r : available) {
        if (literals.empty() || r == ip) continue;
        const auto best = std::ranges::max_element(literals, {}, [](const auto& p) { return p.second.count; });
        if (best->second.count < 4 * weight(f.entry)) break;
        cached.emplace(r, best->second.value);
        literals.erase(best);
        preserve(r);
    }
    for (const auto& [r, word] : cached) std::erase(available, r);
    std::map<unsigned, unsigned> homes;
    for (auto r : available) {
        if (counts.empty()) break;
        const auto best = std::ranges::max_element(counts, {}, [](auto p) { return p.second; });
        // With single-cycle memory a high register saves a cycle per
        // access. Saving and restoring it via a low register costs at
        // least two transfers and two moves on every invocation.
        if (speed && fast_stack && r != ip && best->second <= 4 * weight(f.entry)) break;
        homes.emplace(best->first, r);
        counts.erase(best);
        if (r != ip) preserve(r);
    }
    f.virtual_register_homes.resize(color.size());
    for (auto& s : f.stack_slots) {
        if (s.elided || !s.frame_color || !homes.contains(*s.frame_color)) continue;
        f.virtual_register_homes[s.spill_for->value] = machine::PhysicalRegisterId{homes.at(*s.frame_color)};
        s.elided = true;
    }
    const auto map = [&](Register& r) {
        if (r.kind != machine::RegisterKind::Virtual) return;
        if (auto h = machine::home_register(f, r.id)) r = Register::physical_register(*h, r.mode);
    };
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if (!cached.empty() && literal(i)) {
            for (const auto& [r, word] : cached) {
                if (i.operands[0] != word) continue;
                const auto high = hard(r);
                i.opcode = Op::Mov;
                i.uses = {high};
                i.operands = {register_operand(high)};
                break;
            }
        }
        // A home holds the value that a variable is bound to from here on.
        if (i.opcode == Op::Phi) {
            if (const auto r = i.defs[0]; r.kind == machine::RegisterKind::Virtual && machine::home_register(f, r.id))
                i.debug_definition = machine::VirtualRegisterId{r.id};
            for (auto& r : i.uses) map(r);
            for (auto& r : i.defs) map(r);
            for (auto& op : i.operands)
                if (auto* r = std::get_if<machine::RegisterOperand>(&op)) map(r->value);
        }
        if (!i.spill_value) continue;
        const auto home = machine::home_register(f, i.spill_value->value);
        if (!home) continue;
        (i.may_load ? i.uses : i.defs).push_back(hard(home->value));
        if (i.may_store) i.debug_definition = *i.spill_value;
        i.may_load = i.may_store = i.has_side_effects = false;
        i.operands.clear();
        i.spill_value.reset();
    }
    if (!cached.empty()) {
        auto& entry = f.blocks[f.entry.value].instructions;
        std::vector<Instruction> setup;
        for (const auto& [r, word] : cached) {
            auto& load = setup.emplace_back();
            load.opcode = Op::Literal;
            load.location = f.location;
            load.defs = {hard(scratch)};
            load.operands = {word};
            auto& save = setup.emplace_back();
            save.opcode = Op::Mov;
            save.location = f.location;
            save.defs = {hard(r)};
            save.uses = {hard(scratch)};
            save.operands = {register_operand(hard(scratch))};
        }
        entry.insert(entry.begin(), setup.begin(), setup.end());
    }
}

// A spilled PHI reserves a low scratch on each incoming edge. Reuse
// it for transfers between a high home and a remaining stack home.
void thumb_transfers(machine::Function& f, const std::vector<Register>& scratch) {
    for (auto& b : f.blocks) {
        auto temp = scratch[b.id.value];
        if (temp.kind != machine::RegisterKind::Physical) continue;
        std::vector<Instruction> code;
        for (auto& i : b.instructions) {
            if (i.kind == InstructionKind::Copy && (i.may_load || i.may_store)) {
                auto& data = i.may_load ? i.defs[0] : i.uses[0];
                if (data.kind == machine::RegisterKind::Physical && data.id >= 8) {
                    temp.mode = data.mode;
                    Instruction move;
                    move.kind = InstructionKind::Copy;
                    move.location = i.location;
                    move.inline_site = i.inline_site;
                    move.defs = {i.may_load ? data : temp};
                    move.uses = {i.may_load ? temp : data};
                    data = temp;
                    if (i.may_load) {
                        code.push_back(std::move(i));
                        code.push_back(std::move(move));
                        continue;
                    }
                    code.push_back(std::move(move));
                }
            }
            code.push_back(std::move(i));
        }
        b.instructions.swap(code);
    }
}

// A high operand can go directly into CMP or the two-address ADD.
// Drop the reload only if both its value and any replaced flags die.
static void fold_high(Instruction& move, Instruction& i, const native::LiveSet& out) {
    if (move.opcode != Op::Mov || move.frame_effect || move.uses.size() != 1 ||
        move.uses[0].id < 8 || move.uses[0].id > ip || move.defs[0].id >= 8 ||
        out.contains(move.defs[0].id)) return;
    if (i.frame_effect || i.uses.size() != 2 || i.operands.size() != 2 || i.uses[0] == i.uses[1]) return;
    const unsigned at = i.uses[0] == move.defs[0] ? 0 : 1;
    if (i.uses[at] != move.defs[0]) return;
    if (i.opcode == Op::Cmp) {
        i.uses[at] = move.uses[0];
        i.operands[at] = register_operand(move.uses[0]);
    } else if (i.opcode == Op::Adds && !out.contains(apsr) && i.defs[0] == i.uses[1 - at]) {
        i.opcode = Op::Add;
        i.defs.resize(1);
        i.uses = {i.defs[0], move.uses[0]};
        i.operands = {register_operand(i.defs[0]), register_operand(move.uses[0])};
    } else return;
    move = {};
}

static bool debug_marker(const Instruction& i) {
    return i.opcode == Op::DebugAnchor || i.opcode == Op::DebugExit;
}

static void high_operands(machine::Function& f) {
    // Debug anchors describe the old definitions of expanded or
    // eliminated words. They do not kill physical values, even at
    // the head of a successor. Keep them for location reporting.
    using Registers = std::vector<Register>;
    std::vector<std::pair<Registers*, Registers>> saved;
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if (!debug_marker(i)) continue;
        for (auto* regs : {&i.defs, &i.clobbers})
            if (!regs->empty()) saved.emplace_back(regs, Registers{}).second.swap(*regs);
    }
    const auto live = native::unit_liveness(f, fpscr + 1, [](const auto&) { return false; });
    for (auto& [regs, values] : saved) regs->swap(values);
    for (auto& b : f.blocks) {
        auto out = live.blocks[live.index(b.id)].out;
        auto& code = b.instructions;
        if (std::ranges::any_of(code, [](const auto& i) { return i.opcode == Op::Label; })) continue;
        for (auto n = code.size(); n > 0; --n) {
            auto& i = code[n - 1];
            if (debug_marker(i)) continue;
            auto prev = n - 1;
            while (prev && debug_marker(code[prev - 1])) --prev;
            if (prev) fold_high(code[prev - 1], i, out);
            for (auto r : i.defs) out.erase(r.id);
            for (auto r : i.uses) out.insert(r.id);
        }
        std::erase_if(code, [](const auto& i) { return i.kind == InstructionKind::Target && i.opcode.empty(); });
    }
}

// In Thumb a pool read and a short add take the same space. Only
// borrow an already allocated low register, without lengthening a live
// range. Arithmetic is modulo the target word, even for symbol addends.
static bool nearby_literal(std::span<Instruction> before, Instruction& load) {
    if (load.defs.size() != 1 || load.defs.front().id >= 8 || load.patch || load.operands.size() != 1)
        return false;
    const auto distance = [&](const machine::Operand& base) -> std::optional<unsigned> {
        if (const auto* n = std::get_if<machine::ImmediateOperand>(&load.operands[0])) {
            if (const auto* m = std::get_if<machine::ImmediateOperand>(&base))
                return static_cast<unsigned>(n->value) - static_cast<unsigned>(m->value);
        } else if (const auto* to = std::get_if<machine::SymbolOperand>(&load.operands[0])) {
            const auto* from = std::get_if<machine::SymbolOperand>(&base);
            if (!from || to->is_function || to->patch_cell || to->jump_table || !to->object) return {};
            auto symbol = *to;
            symbol.addend = from->addend;
            if (symbol == *from) return static_cast<unsigned>(to->addend) - static_cast<unsigned>(from->addend);
        }
        return {};
    };
    unsigned written = 0, remaining = 16;
    for (const auto& i : before | std::views::reverse) {
        if (debug_marker(i)) continue;
        if (!remaining--) break;
        if (i.kind != InstructionKind::Target || i.opcode == Op::Label || i.opcode == Op::Builtin ||
            i.frame_effect || i.local_program || !i.clobbers.empty()) break;
        if ((i.opcode == Op::Literal || i.opcode == Op::Mov) && i.uses.empty() && !i.patch &&
            i.operands.size() == 1 && i.defs.size() == 1 && i.defs[0].id < 8 && !(written & (1U << i.defs[0].id))) {
            const auto delta = distance(i.operands[0]);
            const auto limit = i.defs[0] == load.defs[0] ? 255U : 7U;
            if (delta && std::min(*delta, -*delta) <= limit) {
                load.opcode = *delta <= limit ? Op::Adds : Op::Subs;
                load.operands = {register_operand(i.defs[0]), immediate_operand(std::min(*delta, -*delta))};
                load.uses = i.defs;
                load.defs.push_back(hard(apsr));
                return true;
            }
        }
        for (auto r : i.defs) if (r.id < 8) written |= 1U << r.id;
    }
    return false;
}

// Thumb data-processing instructions already set N and Z. After
// allocation even a short move or a tied operation can be the test.
static void reuse_thumb_flags(std::vector<Instruction>& code, Instruction& branch, bool self_test) {
    auto pos = code.size();
    while (pos && debug_marker(code[pos - 1])) --pos;
    if (!pos) return;
    const auto& cmp = code[--pos];
    if (cmp.operands.size() != 2) return;
    auto& cc = std::get<machine::ImmediateOperand>(branch.operands[0]).value;
    if (cmp.opcode == Op::Tst && self_test) {
        // TST r,r leaves V unchanged. Only N and Z are known.
        if (cmp.uses.size() != 2 || cmp.uses.front() != cmp.uses.back() ||
            (cc != Eq && cc != Ne && cc != Mi && cc != Pl)) return;
    } else if (cmp.opcode != Op::Cmp || cmp.uses.size() != 1 || cmp.operands[1] != immediate_operand(0) ||
               (cc != Eq && cc != Ne && cc != Ge && cc != Lt)) return;
    const auto reg = cmp.uses.front();
    for (const auto& w : std::span(code).first(pos) | std::views::reverse) {
        if (debug_marker(w)) continue;
        if (w.frame_effect || w.opcode == Op::Label || w.opcode == Op::Bcc || !w.clobbers.empty() ||
            w.kind == InstructionKind::Call || w.opcode == Op::Builtin) break;
        if (writes_flags(w)) {
            if (w.defs.size() != 2 || w.defs.front() != reg) break;
            if (cc == Ge) cc = Pl;
            if (cc == Lt) cc = Mi;
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(pos));
            return;
        }
        if (std::ranges::find(w.defs, reg) != w.defs.end()) break;
    }
}

void thumb1_words(machine::Function& f, unsigned& label, const Subtarget& cpu, const CompilerOptions& options,
                  Diagnostics& diagnostics) {
    if (options.peephole2 && options.register_allocation) high_operands(f);
    const Encoding state(cpu);
    const auto scratch = thumb_scratch(cpu, options);
    const auto fixed = [&](unsigned r) {
        return register_reserved(cpu.target(), options, cpu.abi_info(), name(hard(r)));
    };
    const bool compact = options.optimize_for == OptimizationGoal::Size ||
                         options.optimize_for == OptimizationGoal::MinimumSize;
    std::map<unsigned, unsigned> loads;
    if (compact && options.peephole2) machine::for_each_instruction(f, [&](const Instruction& i) {
        if (i.opcode == Op::Literal)
            if (const auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[0]))
                ++loads[static_cast<unsigned>(imm->value)];
    });
    const bool fixed_ip = fixed(ip);
    const auto bridge = [&] {
        if (!fixed_ip) return hard(ip);
        if (fixed(lr) || std::ranges::find(f.callee_saved_registers, machine::PhysicalRegisterId{lr}) ==
                         f.callee_saved_registers.end())
            diagnostics.error(f.location, "Thumb-1 flag-preserving copy requires a high temporary");
        return hard(lr);
    };
    for (auto& block : f.blocks) {
        // Values of APSR never enter a block in this state. The word
        // selector also inserts copies and arithmetic after allocation.
        bool live = false;
        for (auto& i : block.instructions | std::views::reverse) {
            if (!facts().emits_word(i)) continue;
            if (!i.frame_effect && i.opcode != Op::Builtin) arithmetic(i);
            if (!live && !state.low_move && i.opcode == Op::Mov && !i.uses.empty() &&
                i.uses[0].id < 8 && i.defs[0].id < 8) {
                i.opcode = Op::Movs;
                i.defs.push_back(hard(apsr));
            }
            if (!live && i.opcode == Op::Literal && options.peephole2) {
                const auto prefix = std::span(block.instructions).first(static_cast<std::size_t>(&i - block.instructions.data()));
                if (nearby_literal(prefix, i)) continue;
                if (options.optimize_for != OptimizationGoal::Speed && !compact) continue;
                if (const auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[0])) {
                    const auto n = static_cast<unsigned>(imm->value);
                    // Two instructions replace a load and a word.
                    // A pool shared by three loads is already smaller.
                    if (compact && loads[n] > 2) continue;
                    if (n > 255 && (n <= 510 || ~n <= 255 || (n >> std::countr_zero(n)) <= 255))
                        i.opcode = Op::Constant;
                }
            }
            if (writes_flags(i)) live = false;
            if (std::ranges::find(i.uses, hard(apsr)) != i.uses.end()) live = true;
        }
        std::vector<Instruction> result;
        result.reserve(block.instructions.size());
        for (auto& i : block.instructions) {
            const auto begin = result.size();
            const auto put = [&](Op op, std::initializer_list<machine::Operand> args) -> Instruction& {
                if (options.debug_info && result.size() == begin && !i.debug_continuation) {
                    // Words in front share the instruction's position and
                    // may already write its results.
                    auto& anchor = result.emplace_back();
                    anchor.opcode = Op::DebugAnchor;
                    anchor.location = i.location;
                    anchor.inline_site = i.inline_site;
                    anchor.take_debug_place(i);
                    anchor.defs = i.defs;
                    anchor.clobbers = i.clobbers;
                    i.debug_continuation = true;
                }
                auto& w = result.emplace_back();
                w.opcode = op;
                w.operands = args;
                w.location = i.location;
                w.inline_site = i.inline_site;
                w.debug_continuation = true;
                return w;
            };
            const auto move = [&](Register dest, Register src) {
                auto& w = put(Op::Mov, {register_operand(src)});
                w.uses = {src};
                w.defs = {dest};
            };
            const auto copy = [&](Register dest, Register src) {
                // Pre-v6 MOV between two low registers would set flags.
                // The high-register path also works across a carry chain.
                if (!state.low_move && dest.id < 8 && src.id < 8) {
                    if (std::ranges::find(i.uses, hard(apsr)) == i.uses.end()) {
                        auto& w = put(Op::Movs, {register_operand(src)});
                        w.defs = {dest, hard(apsr)};
                        w.uses = {src};
                        return;
                    }
                    const auto temp = bridge();
                    move(temp, src);
                    src = temp;
                }
                move(dest, src);
            };
            if (i.kind == InstructionKind::Call && (i.opcode == Op::B || i.opcode == Op::Bx)) {
                // Get the target into a call-clobbered register before
                // restoring the frame. IP leaves all four arguments free.
                const bool direct = i.opcode == Op::B;
                if (!direct && i.uses.front().id < 4) {
                    result.push_back(std::move(i));
                    continue;
                }
                auto target = hard(ip);
                if (fixed_ip) {
                    for (unsigned r : {3U, 2U, 1U, 0U}) {
                        if (fixed(r) || std::ranges::any_of(i.uses, [r](auto u) { return u.id == r; })) continue;
                        target = hard(r);
                        break;
                    }
                    if (target.id == ip) diagnostics.error(i.location, "Thumb-1 tail call requires a free call-clobbered register");
                }
                auto at = result.size();
                while (at && result[at - 1].frame_effect) --at;
                const auto split = result.size();
                if (direct) {
                    const auto low = target.id == ip ? hard(scratch) : target;
                    put(options.position_independent ? Op::Relative : Op::Literal, {i.operands[0]}).defs = {low};
                    if (low != target) move(target, low);
                    i.uses.push_back(target);
                } else {
                    copy(target, i.uses[0]);
                    i.uses[0] = target;
                    i.operands[0] = register_operand(target);
                }
                std::rotate(result.begin() + static_cast<std::ptrdiff_t>(at),
                            result.begin() + static_cast<std::ptrdiff_t>(split), result.end());
                i.opcode = Op::Bx;
                result.push_back(std::move(i));
                continue;
            }
            if (i.opcode == Op::Constant) {
                const auto n = static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[0]).value);
                const auto shift = static_cast<unsigned>(std::countr_zero(n));
                const auto op = ~n <= 255 ? Op::Mvns : (n >> shift) <= 255 ? Op::Lsls : Op::Adds;
                auto& first = put(Op::Movs, {immediate_operand(op == Op::Mvns ? ~n : op == Op::Lsls ? n >> shift : 255)});
                first.defs = {i.defs.front(), hard(apsr)};
                i.opcode = op;
                i.uses = {i.defs.front()};
                i.operands = {register_operand(i.defs.front())};
                if (op != Op::Mvns) i.operands.push_back(immediate_operand(op == Op::Lsls ? shift : n - 255));
                i.defs.push_back(hard(apsr));
            }
            if (options.compare_branch_fusion && i.opcode == Op::Bcc &&
                std::holds_alternative<machine::BlockOperand>(i.operands[1]))
                reuse_thumb_flags(result, i, compact || options.optimize_for == OptimizationGoal::Speed);
            if (i.opcode == Op::CmpEq) {
                const auto done = immediate_operand(label++);
                put(Op::Bcc, {immediate_operand(Ne), done}).uses = {hard(apsr)};
                i.opcode = Op::Cmp;
                i.uses.pop_back();
                result.push_back(std::move(i));
                put(Op::Label, {done});
                continue;
            }
            if (i.opcode == Op::Mov && !i.uses.empty() && !state.low_move &&
                i.defs[0].id < 8 && i.uses[0].id < 8) {
                const auto temp = bridge();
                move(temp, i.uses[0]);
                i.uses[0] = temp;
                i.operands[0] = register_operand(temp);
            }
            if (!i.frame_effect && i.opcode != Op::Builtin) {
                for (auto tie : i.ties) {
                    const auto dest = i.defs[tie.definition];
                    auto& src = i.uses[tie.use];
                    if (dest == src) continue;
                    const auto other = 1U - tie.use;
                    if (i.uses.size() >= 2 && dest == i.uses[other]) {
                        if (!thumb_commutes(opcode(i.opcode)))
                            diagnostics.error(i.location, "Thumb-1 result overlaps the second operand");
                        std::swap(i.uses[0], i.uses[1]);
                        std::swap(i.operands[0], i.operands[1]);
                    } else {
                        copy(dest, src);
                        src = dest;
                        i.operands[tie.use] = register_operand(dest);
                    }
                }
            }
            result.push_back(std::move(i));
        }
        block.instructions.swap(result);
    }
}

// Both the literal pass and branch relaxation must reserve the largest
// replacement of a CFG edge, including alignment of its address word.
unsigned thumb1_max_bytes(const Instruction& i, bool pic) {
    if (!facts().emits_word(i)) return 0;
    // Before pool placement each product may need its own state
    // transitions. The branch walk sees the actual shared transitions.
    if (arm_product(i)) {
        const unsigned body = i.opcode != Op::LongProduct ? 4 : i.uses.size() == 4 ? 12 : 16;
        return body + (i.clobbers.empty() ? 0 : 14);
    }
    if (anchored(opcode(i.opcode)) || i.opcode == Op::ThreadPointer) return address_bytes(opcode(i.opcode), true);
    if (i.opcode == Op::ArmBegin) return 6;
    if (i.opcode == Op::ArmEnd) return 8;
    if (i.opcode == Op::PoolWord) return 6;
    if (i.opcode == Op::Blx) return 8;
    // Four bytes of magnitude, three shifts, a possible negate and ADD.
    if (i.frame_effect && std::abs(i.frame_effect->stack_delta) > 508) return 18;
    // High registers move one by one in front of or behind their list.
    if (i.frame_effect && !i.frame_effect->transfers.empty() && i.frame_effect->transfers.front().reg.id >= 8)
        return 2 + 2 * static_cast<unsigned>(i.frame_effect->transfers.size());
    if (i.opcode == Op::Bl || i.opcode == Op::Builtin || i.frame_effect) return 4;
    if (i.opcode == Op::B || i.opcode == Op::Bcc) return pic ? 14 : 12;
    return 2;
}

// A saved return address leaves LR free for BL within the function.
// Check the body alone, since the prologue itself reads the link.
bool thumb_link_branches(const machine::Function& f, const Subtarget& cpu, const CompilerOptions& options) {
    if ((options.optimize_for != OptimizationGoal::Size && options.optimize_for != OptimizationGoal::MinimumSize) ||
        f.frame.regional() || !f.frame.components.empty() ||
        std::ranges::find(f.callee_saved_registers, machine::PhysicalRegisterId{lr}) == f.callee_saved_registers.end() ||
        register_reserved(cpu.target(), options, cpu.abi_info(), "r14")) return false;
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        if (std::ranges::find(i.uses, hard(lr)) != i.uses.end()) return false;
    return true;
}

void thumb1_branches(machine::Function& f, unsigned scratch, bool pic, bool saved_link, bool refine) {
    // Pools are fixed now. No branch, label or pool can split a visit.
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        if (std::ranges::none_of(code, arm_product)) continue;
        std::vector<Instruction> words;
        bool arm = false;
        for (auto& i : code) {
            if (arm_product(i)) {
                if (!arm) {
                    auto& begin = words.emplace_back();
                    begin.opcode = Op::ArmBegin;
                    begin.location = i.location;
                    begin.inline_site = i.inline_site;
                    arm = true;
                }
                i.clobbers.clear();
                if (i.opcode == Op::LongProduct) i.defs.push_back(hard(ip));
            } else if (arm && i.opcode != Op::DebugAnchor && i.opcode != Op::DebugExit) {
                auto& end = words.emplace_back();
                end.opcode = Op::ArmEnd;
                end.defs = {hard(ip)};
                end.debug_continuation = true;
                arm = false;
            }
            words.push_back(std::move(i));
        }
        if (arm) {
            auto& end = words.emplace_back();
            end.opcode = Op::ArmEnd;
            end.defs = {hard(ip)};
            end.debug_continuation = true;
        }
        code.swap(words);
    }
    // The first bound charges every edge for a full veneer. Measure
    // again with the shorter proven widths. No shortening
    // can push an intervening destination farther away.
    struct Edge {
        Instruction* branch;
        std::int64_t pc;
        unsigned width;
    };
    std::vector<Edge> edges;
    std::vector<std::int64_t> position(f.blocks.size());
    std::map<std::uint64_t, std::int64_t> local;
    for (unsigned pass = 0; ; ++pass) {
        std::int64_t here = 0;
        std::size_t index = 0;
        for (auto id : f.layout) {
            position[id.value] = here;
            for (auto& i : f.blocks[id.value].instructions) {
                if (i.opcode == Op::Label)
                    local[std::get<machine::ImmediateOperand>(i.operands.front()).value] = here;
                if (i.opcode != Op::Bcc && i.opcode != Op::B) {
                    here += thumb1_max_bytes(i, pic);
                    continue;
                }
                if (!pass) edges.push_back({&i, 0, thumb1_max_bytes(i, pic)});
                auto& edge = edges[index++];
                edge.pc = here + 4;
                here += edge.width;
            }
        }
        const bool select = !refine || pass == 2;
        for (auto& edge : edges) {
            auto& i = *edge.branch;
            const bool conditional = i.opcode == Op::Bcc;
            const auto* dest = std::get_if<machine::BlockOperand>(&i.operands[conditional]);
            const auto* target = std::get_if<machine::ImmediateOperand>(&i.operands[conditional]);
            if (!dest && !target) continue;
            const auto delta = (dest ? position[dest->target.value] : local.at(target->value)) - edge.pc;
            if (delta < -2046 || delta > 2046) {
                if (saved_link && std::abs(delta) <= 4194300) {
                    edge.width = conditional ? 6 : 4;
                    if (!select) continue;
                    i.opcode = conditional ? Op::LinkCc : Op::Bl;
                    i.clobbers.push_back(hard(lr));
                } else if (select) {
                    i.opcode = conditional ? Op::FarCc : Op::Far;
                    i.clobbers.push_back(hard(scratch));
                }
            } else if (conditional && (delta < -256 || delta > 254)) {
                edge.width = 4;
                if (select) i.opcode = Op::LongCc;
            } else edge.width = 2;
        }
        if (select || here < 250) break;
    }
}

void verify_thumb1(const machine::Function& f, Diagnostics& diagnostics) {
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        if (predicate_condition(i) || i.opcode == Op::It)
            diagnostics.error(i.location, "predication requires Thumb-2");
        if (memory(opcode(i.opcode))) {
            const auto data = i.may_store ? i.uses.front() : i.defs.front();
            if (data.id >= 8 || std::ranges::any_of(i.uses, [](auto r) { return r.id >= 8 && r.id != sp; }))
                diagnostics.error(i.location, "Thumb-1 memory operation requires low registers");
        }
        if (!i.frame_effect && i.opcode != Op::Builtin && writes_flags(i)) {
            const auto high = [](auto r) { return r.id >= 8 && r.id != apsr; };
            if (std::ranges::any_of(i.defs, high) || (i.opcode != Op::Cmp && std::ranges::any_of(i.uses, high)))
                diagnostics.error(i.location, "Thumb-1 arithmetic requires low registers");
        }
        for (auto tie : i.ties)
            if (i.opcode != Op::Builtin && i.defs[tie.definition] != i.uses[tie.use])
                diagnostics.error(i.location, "untied Thumb-1 instruction");
    }
}

} // namespace cross::arm
