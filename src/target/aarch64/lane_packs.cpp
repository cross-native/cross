// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/passes.hpp"

#include "target/aarch64/final_words.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <map>

namespace cross::aarch64 {
namespace {

using machine::Instruction;
using machine::Register;
using Code = std::vector<Instruction>;

bool is_virtual(Register reg) { return reg.kind == machine::RegisterKind::Virtual; }

machine::ImmediateOperand imm(unsigned value) { return {value, 0, machine::i64, false}; }

Register temporary(machine::Function& function, unsigned bits,
                   machine::VirtualRegisterClass bank = machine::VirtualRegisterClass::Floating) {
    const machine::VirtualRegisterId id{static_cast<std::uint32_t>(function.virtual_registers.size())};
    const machine::IntegerMode mode{static_cast<std::uint16_t>(bits)};
    function.virtual_registers.push_back(mode);
    function.virtual_register_classes.push_back(bank);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    return Register::virtual_register(id, mode);
}

Opcode packed_operation(const Instruction& scalar) {
    if (scalar.uses.size() != 2 || scalar.defs.size() != 1) return Opcode::None;
    switch (decode_opcode(scalar.opcode)) {
    case Opcode::Fadd: return Opcode::VectorFadd;
    case Opcode::Fsub: return Opcode::VectorFsub;
    case Opcode::Fmul: return Opcode::VectorFmul;
    default: return Opcode::None;
    }
}

struct Lane { unsigned pack; unsigned index; };
struct Pack {
    Opcode op;
    unsigned bits;
    std::vector<unsigned> members; // positions in memory or left-operand lane order
    unsigned position;
    unsigned left{}, right{}, rotation{};
    bool needed{};
    Register result;
};

unsigned immediate(const Instruction& insn, std::size_t index) {
    return static_cast<unsigned>(std::get<machine::ImmediateOperand>(insn.operands[index]).value);
}

bool can_read_lane(const Instruction& insn, unsigned operand, unsigned lane) {
    if (insn.kind != machine::InstructionKind::Target) return false;
    switch (decode_opcode(insn.opcode)) {
    case Opcode::Fmul: return operand == 1 || lane == 0;
    case Opcode::Fadd: case Opcode::Fsub: case Opcode::Fdiv:
    case Opcode::Fneg: case Opcode::Fabs: case Opcode::Fsqrt: return lane == 0;
    case Opcode::VectorFmulElement: return operand == 1 &&
        std::get<machine::ImmediateOperand>(insn.operands[2]).value == 0;
    default: return false;
    }
}

bool barrier(const Instruction& insn) {
    return insn.has_side_effects || insn.may_trap || insn.may_store || !insn.clobbers.empty() ||
           insn.opcode == Opcode::Phi ||
           (insn.kind != machine::InstructionKind::Target && insn.kind != machine::InstructionKind::Copy);
}

struct LaneRead {
    Instruction* user{};
    unsigned operand{}, lane{};

    void replace(Register source) const {
        if (user->opcode == Opcode::VectorExtract || user->opcode == Opcode::VectorExtractLane) {
            user->kind = machine::InstructionKind::Copy;
            user->opcode = {};
            user->operands.clear();
        }
        user->uses[operand] = source;
        if (user->kind == machine::InstructionKind::Copy) return;
        user->operands[operand] = machine::RegisterOperand{source};
        // A standalone scalar is always in lane zero.
        if (user->opcode == Opcode::VectorFmulElement || user->opcode == Opcode::VectorFmlaElement ||
            user->opcode == Opcode::VectorFmlsElement) user->operands[operand + 1] = imm(0);
    }
};

// A column is a private splat of the first word, or a vector with it in
// lane zero, with the second inserted in lane one. Both integer and
// floating lanes have this form.
struct Column {
    unsigned splat, insert;
    unsigned low, high;
    LaneRead scalar;
};

void select_columns(Code& code, std::span<const Column> columns, const LanePacking& policy,
                    std::vector<bool>& remove) {
    using I = aarch64::Instruction;
    const auto& subtarget = policy.subtarget;
    const auto cost = [&](I op) {
        if (policy.size_goal) return 1U;
        const auto& c = subtarget.instruction_cost(op);
        return std::max(c.latency, c.issue);
    };
    const auto n = static_cast<unsigned>(columns.size());
    const auto structure = n == 2 ? I::VectorLd2 : n == 3 ? I::VectorLd3 : I::VectorLd4;
    // Price the exact expansion in final_words, including the two
    // separate words at the ends of three-field records.
    const auto shuffle = cost(I::VectorZip1) + cost(I::VectorExt);
    const auto rows = n == 3 ? 3 * cost(I::Ldr) + cost(I::Ldur) + shuffle + cost(I::VectorIns) :
        cost(I::Ldp) + shuffle + (n == 4 ? cost(I::VectorZip2) + cost(I::VectorExt) : 0);
    // Scalar loads can pair adjacent live words and bypass the vector
    // construction altogether at a lone lane read.
    unsigned scalar = 0, extracts = 0, live = 0;
    for (unsigned k = 0; k < n; ++k) {
        const auto& c = columns[k];
        if (!c.scalar.user) {
            live |= (1U << k) | (1U << (n + k));
            scalar += policy.size_goal || code[c.insert].opcode == Opcode::VectorInsert ?
                cost(I::VectorDup) + cost(I::VectorIns) : cost(I::VectorZip1);
        } else {
            live |= 1U << (c.scalar.lane * n + k);
            if (c.scalar.user->opcode == Opcode::VectorExtract) extracts += cost(I::VectorUmov);
            if (c.scalar.user->opcode == Opcode::VectorExtractLane) extracts += cost(I::VectorDup);
        }
    }
    while (live) {
        if ((live & 3) == 3) {
            scalar += std::min(cost(I::Ldp), 2 * cost(I::Ldr));
            live >>= 2;
        } else {
            if (live & 1) scalar += cost(I::Ldr);
            live >>= 1;
        }
    }
    // Even a preferred structure needs a legal expansion if allocation
    // cannot place the results consecutively.
    const bool can_shuffle = subtarget.has_instruction(I::VectorZip1) && subtarget.has_instruction(I::VectorExt) &&
        (n != 4 || subtarget.has_instruction(I::VectorZip2)) &&
        (n == 3 ? subtarget.has_instruction(I::Ldur) && subtarget.has_instruction(I::VectorIns) :
                  subtarget.has_instruction(I::Ldp));
    const bool prefer_structure = subtarget.has_instruction(structure) && cost(structure) <= rows;
    if (!can_shuffle || (prefer_structure ? cost(structure) : rows) + extracts >= scalar) {
        for (const auto& c : columns) {
            if (!c.scalar.user) continue;
            const bool high = c.scalar.lane == 1;
            c.scalar.replace(code[high ? c.high : c.low].defs[0]);
            remove[c.splat] = remove[c.insert] = remove[high ? c.low : c.high] = true;
        }
        return;
    }
    auto first = columns.front().low;
    std::vector<Register> outputs;
    for (const auto& c : columns) {
        outputs.push_back(code[c.insert].defs[0]);
        remove[c.splat] = remove[c.insert] = remove[c.low] = remove[c.high] = true;
        first = std::min({first, c.low, c.high});
    }
    auto& load = code[first];
    load.opcode = machine_opcode(prefer_structure ? Opcode::VectorLoadColumns : Opcode::VectorLoadRows);
    load.defs = std::move(outputs);
    load.operands.resize(1);
    load.memory.reset();
    load.debug_definition.reset();
    remove[first] = false;
}

// Require the exact footprint of both records, even if a lane is dead.
// No store, trap or other barrier may separate any of the loads.
void load_columns(Code& code, const std::map<unsigned, unsigned>& pairs,
                  const std::vector<unsigned>& defs, const std::vector<unsigned>& reads,
                  const LanePacking& policy, std::vector<bool>& remove) {
    struct Field { unsigned at; unsigned offset; Register base; };
    std::map<unsigned, Field> fields;
    struct Group { std::array<Column, 4> columns{}; unsigned mask{}; };
    std::map<std::pair<unsigned, unsigned>, Group> groups;
    std::map<unsigned, LaneRead> scalar;
    for (auto& i : code) {
        if (i.defs.size() != 1 || barrier(i) || i.may_load || i.patch) continue;
        for (unsigned k = 0; k < i.uses.size(); ++k) {
            const auto r = i.uses[k];
            if (!is_virtual(r) || r.mode.bits < 64 || reads[r.id] != 1) continue;
            if (i.opcode == Opcode::VectorFmulElement || i.opcode == Opcode::VectorFmlaElement ||
                i.opcode == Opcode::VectorFmlsElement) {
                if (k + 1 == i.uses.size() && immediate(i, k + 2) < 6 && immediate(i, k + 1) < 2)
                    scalar[r.id] = {&i, k, immediate(i, k + 1)};
            } else if (i.defs[0].mode.bits == 32) {
                if (can_read_lane(i, k, 0) ||
                    (i.kind == machine::InstructionKind::Copy && i.operands.empty() && i.uses.size() == 1))
                    scalar[r.id] = {&i, k, 0};
                else if ((i.opcode == Opcode::VectorExtractLane || i.opcode == Opcode::VectorExtract) &&
                         immediate(i, 2) == 32 && immediate(i, 1) < 2)
                    scalar[r.id] = {&i, k, immediate(i, 1)};
            }
        }
    }
    for (unsigned at = 0; at < code.size(); ++at) {
        auto& i = code[at];
        if (barrier(i) || i.patch) { fields.clear(); groups.clear(); continue; }
        if (i.opcode == Opcode::Load32 && i.defs.size() == 1 && i.uses.size() == 1 &&
            i.operands.size() == 2 && is_virtual(i.defs[0]) && is_virtual(i.uses[0]) &&
            defs[i.defs[0].id] == 1 && defs[i.uses[0].id] == 1 && reads[i.defs[0].id] == 1) {
            const auto* off = std::get_if<machine::ImmediateOperand>(&i.operands[1]);
            if (off && off->value < 32 && off->value % 4 == 0)
                fields.emplace(i.defs[0].id, Field{at, static_cast<unsigned>(off->value), i.uses[0]});
        }
        const auto pair = pairs.find(at);
        if (pair == pairs.end() || defs[i.defs[0].id] != 1 || !is_virtual(i.uses[1])) continue;
        const auto low = fields.find(code[pair->second].uses[0].id), high = fields.find(i.uses[1].id);
        if (low == fields.end() || high == fields.end()) continue;
        const auto a = low->second, b = high->second;
        if (a.base != b.base || b.offset <= a.offset) continue;
        const auto n = (b.offset - a.offset) / 4;
        if (n < 2 || n > 4 || n > policy.colors || a.offset / 4 >= n) continue;
        auto& group = groups[{a.base.id, n}];
        group.columns[a.offset / 4] = {pair->second, at, a.at, b.at, scalar[i.defs[0].id]};
        group.mask |= 1U << (a.offset / 4);
        if (group.mask != (1U << n) - 1) continue;
        select_columns(code, std::span{group.columns}.first(n), policy, remove);
        groups.erase({a.base.id, n});
    }
}

// SLP uses Q temporaries for some two-lane groups. Propagate demand for
// their upper D through lane-wise arithmetic. A use we cannot describe
// observes the entire register, including across a control-flow edge.
bool fold_pair_construction(machine::Function& fn, const LanePacking& policy) {
    bool candidate = false;
    for (const auto& block : fn.blocks)
        for (const auto& i : block.instructions)
            candidate |= i.opcode == Opcode::VectorInsertLane || (!policy.strict && i.opcode == Opcode::VectorInsert);
    if (!candidate) return false;
    // Bits 0 and 1 name 32-bit lanes 2 and 3 of a Q register.
    std::vector<unsigned> upper(fn.virtual_registers.size());
    std::vector<unsigned> uses(upper.size()), defs(upper.size());
    struct Dependency { unsigned source, mask; bool wide; };
    std::vector<std::vector<Dependency>> dependencies(upper.size());
    std::vector<unsigned> pending;
    const auto require = [&](unsigned id, unsigned mask) {
        if (mask & ~upper[id]) {
            upper[id] |= mask;
            pending.push_back(id);
        }
    };
    const auto upper_mask = [](unsigned lane, unsigned bits) {
        const auto first = lane * bits, end = first + bits;
        return static_cast<unsigned>(first < 96 && end > 64) |
               (static_cast<unsigned>(first < 128 && end > 96) << 1);
    };
    for (const auto& block : fn.blocks) {
        for (const auto& i : block.instructions) {
            for (auto r : i.defs) if (is_virtual(r)) ++defs[r.id];
            for (auto r : i.live_across_call) if (is_virtual(r)) ++uses[r.id];
            for (unsigned k = 0; k < i.uses.size(); ++k) {
                const auto r = i.uses[k];
                if (!is_virtual(r)) continue;
                ++uses[r.id];
                if (r.mode.bits <= 64) continue;
                if (i.kind == machine::InstructionKind::Copy && i.defs.size() == 1 && !i.may_store &&
                    i.defs[0].mode.bits <= 64) continue;
                switch (decode_opcode(i.opcode)) {
                case Opcode::VectorFmulElement:
                    if (k == 1) {
                        require(r.id, upper_mask(immediate(i, 2), immediate(i, 3) >= 6 ? 64U : 32U));
                        continue;
                    }
                    [[fallthrough]];
                case Opcode::VectorFadd: case Opcode::VectorFsub: case Opcode::VectorFmul: case Opcode::VectorFdiv:
                    if (i.defs.size() == 1 && is_virtual(i.defs[0])) {
                        dependencies[i.defs[0].id].push_back({r.id, 3, immediate(i, i.operands.size() - 1) >= 6});
                        continue;
                    }
                    break;
                case Opcode::VectorExtractLane: case Opcode::VectorExtract:
                    require(r.id, upper_mask(immediate(i, 1), immediate(i, 2)));
                    continue;
                case Opcode::VectorInsertLane: {
                    const auto bits = immediate(i, 4);
                    if (k == 1) {
                        require(r.id, upper_mask(immediate(i, 3), bits));
                        continue;
                    }
                    if (!is_virtual(i.defs.front())) break;
                    const auto overwritten = bits >= 32 ? upper_mask(immediate(i, 2), bits) : 0U;
                    dependencies[i.defs[0].id].push_back({r.id, 3U & ~overwritten, false});
                    continue;
                }
                case Opcode::Store32: case Opcode::Store64: if (k == 0) continue; break;
                case Opcode::Fadd: case Opcode::Fsub: case Opcode::Fmul: case Opcode::Fdiv: continue;
                default: break;
                }
                require(r.id, 3);
            }
        }
    }
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        for (auto dep : dependencies[id])
            require(dep.source, dep.mask & (dep.wide ? 3U : upper[id]));
    }
    bool changed = false;
    for (auto& block : fn.blocks) {
        auto& code = block.instructions;
        std::map<unsigned, unsigned> splats, pairs;
        for (unsigned at = 0; at < code.size(); ++at) {
            const auto& i = code[at];
            if (i.kind == machine::InstructionKind::Call || !i.clobbers.empty()) splats.clear();
            const bool low = i.kind == machine::InstructionKind::Copy && i.defs.size() == 1 && i.uses.size() == 1 &&
                i.defs[0].mode.bits >= 64 && i.uses[0].mode.bits == 32 && !i.may_load && !i.may_store &&
                is_virtual(i.uses[0]) &&
                fn.virtual_register_classes[i.uses[0].id] == machine::VirtualRegisterClass::Floating;
            const bool floating = low || (i.opcode == Opcode::VectorDupLane && immediate(i, 1) == 0 &&
                (immediate(i, 2) == 4 || immediate(i, 2) == 5));
            const bool integer = !policy.strict && i.opcode == Opcode::VectorDup && immediate(i, 1) == 4;
            if ((floating || integer) && is_virtual(i.defs[0]) && defs[i.defs[0].id] == 1 &&
                is_virtual(i.uses[0]) && defs[i.uses[0].id] == 1 && uses[i.defs[0].id] == 1)
                splats.emplace(i.defs[0].id, at);
            if ((i.opcode != Opcode::VectorInsertLane && i.opcode != Opcode::VectorInsert) ||
                !is_virtual(i.uses[0]) || !is_virtual(i.defs[0]) || upper[i.defs[0].id] ||
                immediate(i, 2) != 1) continue;
            const auto pos = splats.find(i.uses[0].id);
            if (pos == splats.end()) continue;
            const auto op = code[pos->second].opcode;
            if (i.opcode == Opcode::VectorInsertLane ?
                op != Opcode::VectorDup && immediate(i, 3) == 0 && immediate(i, 4) == 32 :
                op == Opcode::VectorDup && immediate(i, 3) == 32)
                pairs.emplace(at, pos->second);
        }
        if (pairs.empty()) continue;
        std::vector<bool> remove(code.size());
        if (!policy.strict) load_columns(code, pairs, defs, uses, policy, remove);
        if (!policy.size_goal && policy.subtarget.has_instruction(aarch64::Instruction::VectorZip1)) {
            for (auto [at, pos] : pairs) {
                auto& i = code[at];
                if (remove[at] || i.opcode != Opcode::VectorInsertLane) continue;
                i.opcode = machine_opcode(Opcode::VectorZip1);
                i.uses[0] = code[pos].uses[0];
                i.operands = {machine::RegisterOperand{i.uses[0]}, machine::RegisterOperand{i.uses[1]}, imm(4)};
                remove[pos] = true;
            }
        }
        unsigned pos = 0;
        changed |= std::erase_if(code, [&](const Instruction&) { return remove[pos++]; }) != 0;
    }
    return changed;
}

// Whole f32 pairs and quads are the MIR graph's responsibility. Keep
// lane reads of a Q load, f64 pairs and three-float arithmetic using
// overlapping D loads or post-indexed loads with an exact footprint.
bool fold_lane_loads(machine::Function& fn, Code& code, unsigned begin, unsigned end,
                     const std::vector<unsigned>& defs, const std::vector<unsigned>& uses, bool strict) {
    if (end - begin < 3) return false;
    std::vector<Pack> packs;
    std::map<unsigned, Lane> lanes;
    const auto add = [&](Pack pack) {
        const auto id = static_cast<unsigned>(packs.size());
        for (unsigned lane = 0; lane < pack.members.size(); ++lane)
            lanes.emplace(code[pack.members[lane]].defs.front().id, Lane{id, lane});
        packs.push_back(std::move(pack));
    };
    // Keep the original memory footprint. Three S loads use D plus the
    // third S. All addresses in a run have the same SSA base.
    using Stream = std::pair<unsigned, unsigned>;
    std::map<Stream, std::map<std::int64_t, unsigned>> streams;
    for (auto at = begin; at < end; ++at) {
        const auto& insn = code[at];
        if ((insn.opcode != Opcode::Load32 && insn.opcode != Opcode::Load64) ||
            insn.operands.size() != 2 || insn.uses.size() != 1 || insn.defs.size() != 1) continue;
        const auto base = insn.uses.front(), dest = insn.defs.front();
        const auto offset = std::get_if<machine::ImmediateOperand>(&insn.operands[1]);
        if (!is_virtual(base) || defs[base.id] != 1 || !is_virtual(dest) || defs[dest.id] != 1 || !offset ||
            fn.virtual_register_classes[dest.id] != machine::VirtualRegisterClass::Floating ||
            dest.mode.bits != (insn.opcode == Opcode::Load32 ? 32 : 64)) continue;
        streams[{base.id, dest.mode.bits}].emplace(std::bit_cast<std::int64_t>(offset->value), at);
    }
    for (const auto& [stream, offsets] : streams) {
        const auto bits = stream.second;
        for (auto it = offsets.begin(); it != offsets.end();) {
            const auto offset = it->first;
            std::vector<unsigned> members{it++->second};
            while (it != offsets.end() && members.size() < 128 / bits &&
                   offset <= INT32_MAX && it->first == offset + static_cast<std::int64_t>(members.size() * bits / 8))
                members.push_back(it++->second);
            if (members.size() < (bits == 64 ? 2U : 3U) || (strict && offset != 0) ||
                !encodable_memory_offset(offset, members.size() == 4 || bits == 64 ? 16 : 8)) continue;
            const auto position = *std::min_element(members.begin(), members.end());
            add({Opcode::None, bits, std::move(members), position, 0, 0, 0, false, {}});
        }
    }
    if (packs.empty()) return false;
    // The relative lane displacement is invariant under rotating both
    // operands together. It also separates independent permutations of
    // the same inputs without commuting either floating operand.
    for (;;) {
        using Key = std::tuple<Opcode, unsigned, unsigned, unsigned>;
        std::map<Key, std::array<std::optional<unsigned>, 3>> candidates;
        for (auto at = begin; at < end; ++at) {
            const auto& insn = code[at];
            const auto op = packed_operation(insn);
            if (op == Opcode::None || !is_virtual(insn.defs[0]) || defs[insn.defs[0].id] != 1 ||
                lanes.contains(insn.defs[0].id) || !is_virtual(insn.uses[0]) || !is_virtual(insn.uses[1])) continue;
            const auto a = lanes.find(insn.uses[0].id), b = lanes.find(insn.uses[1].id);
            if (a == lanes.end() || b == lanes.end()) continue;
            const auto left = a->second, right = b->second;
            const auto n = static_cast<unsigned>(packs[left.pack].members.size());
            // Four floats can feed scalar lane readers directly. Do not
            // rebuild a competing arithmetic tree from those loads.
            if (n == 4 || n != packs[right.pack].members.size() ||
                packs[left.pack].bits != insn.defs[0].mode.bits ||
                packs[right.pack].bits != insn.defs[0].mode.bits) continue;
            candidates[{op, left.pack, right.pack, (right.index + n - left.index) % n}][left.index] = at;
        }
        const auto previous = packs.size();
        for (const auto& [key, group] : candidates) {
            const auto [op, left, right, shift] = key;
            std::vector<unsigned> members;
            for (unsigned i = 0; i < packs[left].members.size() && group[i]; ++i) members.push_back(*group[i]);
            if (members.size() != packs[left].members.size()) continue;
            const auto pos = *std::min_element(members.begin(), members.end());
            if (pos < packs[left].position || pos < packs[right].position) continue;
            packs[left].needed = packs[right].needed = true;
            add({op, packs[left].bits, std::move(members), pos, left, right, shift, true, {}});
        }
        if (packs.size() == previous) break;
    }
    const auto post_index = [&](const Pack& p) {
        const auto& first = code[p.members[0]];
        return !strict && uses[first.uses.front().id] == p.members.size() &&
               std::get<machine::ImmediateOperand>(first.operands[1]).value == 0;
    };
    // A pack used only by other packs has no externally visible lane
    // order. Put it in the order that needs the fewest input and consumer
    // rotations. Keep the order of the two floating operands in every lane.
    std::vector<unsigned> orientation(packs.size());
    std::vector<std::vector<unsigned>> consumers(packs.size());
    std::map<unsigned, unsigned> internal;
    for (unsigned id = 0; id < packs.size(); ++id) {
        const auto& p = packs[id];
        if (p.op == Opcode::None) continue;
        consumers[p.left].push_back(id);
        if (p.left != p.right) consumers[p.right].push_back(id);
        for (auto at : p.members)
            for (auto r : code[at].uses) ++internal[r.id];
    }
    const auto shifts = [&](unsigned id) {
        const auto& p = packs[id];
        const auto n = static_cast<unsigned>(p.members.size());
        return std::pair{(n + orientation[id] - orientation[p.left]) % n,
                         (n + orientation[id] + p.rotation - orientation[p.right]) % n};
    };
    const auto rotations = [&](unsigned id) {
        const auto [left, right] = shifts(id);
        return (left != 0) + (right != 0 && (packs[id].left != packs[id].right || left != right));
    };
    for (auto id = static_cast<unsigned>(packs.size()); id-- != 0;) {
        const auto& p = packs[id];
        if (p.op == Opcode::None || consumers[id].empty() ||
            !std::ranges::all_of(p.members, [&](unsigned at) {
                const auto r = code[at].defs.front().id;
                return internal[r] == uses[r];
            })) continue;
        const auto cost = [&] {
            int total = rotations(id);
            for (auto use : consumers[id]) total += rotations(use);
            return total;
        };
        auto minimum = cost();
        unsigned best = 0;
        for (unsigned start = 1; start < p.members.size(); ++start) {
            orientation[id] = start;
            const auto price = cost();
            if (price < minimum) { minimum = price; best = start; }
        }
        orientation[id] = best;
    }

    const auto physical = [&](Lane lane) {
        const auto n = static_cast<unsigned>(packs[lane.pack].members.size());
        lane.index = (n + lane.index - orientation[lane.pack]) % n;
        return lane;
    };
    // Count plain scalar users separately. Users outside this region keep
    // their scalar SSA definition and its original live range.
    std::map<unsigned, unsigned> folded;
    std::map<unsigned, Lane> pairwise;
    std::vector<std::vector<std::pair<unsigned, Lane>>> readers(end - begin);
    // Store the low D of a triple without extracting its second
    // lane. The third scalar store keeps its original address.
    const auto store_pair = [&]() -> std::optional<std::pair<Lane, Lane>> {
        if (strict || code.size() - end < 2) return std::nullopt;
        const auto& a = code[end];
        const auto& b = code[end + 1];
        for (const auto* store : {&a, &b}) {
            if (store->opcode != Opcode::Store32 || store->has_side_effects || store->may_trap ||
                store->uses.size() != 2 || store->operands.size() != 3 || !is_virtual(store->uses[0]) ||
                !lanes.contains(store->uses[0].id) ||
                !std::holds_alternative<machine::RegisterOperand>(store->operands[1]) ||
                !std::holds_alternative<machine::ImmediateOperand>(store->operands[2])) return std::nullopt;
        }
        const auto low = std::get<machine::ImmediateOperand>(a.operands[2]).value;
        const auto high = std::get<machine::ImmediateOperand>(b.operands[2]).value;
        const auto x = lanes.at(a.uses[0].id), y = lanes.at(b.uses[0].id);
        if (x.pack != y.pack || packs[x.pack].members.size() != 3 || !packs[x.pack].needed ||
            a.uses[1] != b.uses[1] || high != low + 4 ||
            !encodable_memory_offset(std::bit_cast<std::int64_t>(low), 8)) return std::nullopt;
        return std::pair{x, y};
    }();
    const auto stores_low_pair = [&] {
        return store_pair && !physical(store_pair->first).index && physical(store_pair->second).index == 1;
    };
    const auto scan_readers = [&] {
        folded.clear();
        pairwise.clear();
        for (auto& row : readers) row.clear();
        if (stores_low_pair()) {
            ++folded[code[end].uses[0].id];
            ++folded[code[end + 1].uses[0].id];
        }
        for (auto at = begin; at < end; ++at) {
            const auto& insn = code[at];
            const bool packed = insn.defs.size() == 1 && is_virtual(insn.defs[0]) &&
                lanes.contains(insn.defs[0].id) && packed_operation(insn) != Opcode::None;
            // FADDP reads two consecutive elements in operand order. A pair
            // above lane zero needs one EXT, paid for by its two private extracts.
            if (!packed && insn.opcode == Opcode::Fadd && insn.uses.size() == 2 &&
                is_virtual(insn.uses[0]) && is_virtual(insn.uses[1])) {
                const auto a = lanes.find(insn.uses[0].id), b = lanes.find(insn.uses[1].id);
                if (a != lanes.end() && b != lanes.end() && a->second.pack == b->second.pack &&
                    physical(a->second).index + 1 == physical(b->second).index &&
                    (!physical(a->second).index || (uses[a->first] == 1 && uses[b->first] == 1))) {
                    pairwise.emplace(at, physical(a->second));
                    ++folded[a->first];
                    ++folded[b->first];
                    continue;
                }
            }
            if (insn.opcode == Opcode::VectorZip1 && is_virtual(insn.uses[0]) && is_virtual(insn.uses[1]) &&
                lanes.contains(insn.uses[0].id) && lanes.contains(insn.uses[1].id)) {
                const auto a = lanes.at(insn.uses[0].id), b = lanes.at(insn.uses[1].id);
                if (a.index == b.index && packs[a.pack].members.size() == 4 && packs[b.pack].members.size() == 4) {
                    for (unsigned k = 0; k < 2; ++k) {
                        readers[at - begin].push_back({k, k == 0 ? a : b});
                        ++folded[insn.uses[k].id];
                    }
                    continue;
                }
            }
            for (unsigned i = 0; i < insn.uses.size(); ++i) {
                const auto r = insn.uses[i];
                if (!is_virtual(r) || !lanes.contains(r.id)) continue;
                const auto lane = physical(lanes.at(r.id));
                if (packed) ++folded[r.id];
                else if (can_read_lane(insn, i, lane.index)) {
                    readers[at - begin].push_back({i, lane});
                    ++folded[r.id];
                }
            }
        }
    };
    std::vector<bool> repeated(packs.size());
    const auto rotation_words = [&](unsigned input, unsigned shift) {
        if (!shift) return 0;
        if (packs[input].members.size() != 3 || (shift == 1 && repeated[input])) return 1;
        return 2;
    };
    const auto pack_words = [&](unsigned id) {
        const auto& p = packs[id];
        if (p.op == Opcode::None) return p.members.size() != 3 ? 1 : orientation[id] ? 2 : 3;
        const auto [ls, rs] = shifts(id);
        return 1 + rotation_words(p.left, ls) +
            (p.left == p.right && ls == rs ? 0 : rotation_words(p.right, rs));
    };
    const auto price = [&] {
        scan_readers();
        int words = 0;
        for (unsigned id = 0; id < packs.size(); ++id) {
            const auto& p = packs[id];
            if (!p.needed) continue;
            if (p.op == Opcode::None) repeated[id] = orientation[id] != 0;
            else {
                const auto [ls, rs] = shifts(id);
                repeated[id] = !ls && !rs && repeated[p.left] && repeated[p.right];
            }
            words += pack_words(id);
            // An in-place writeback can make the ordered load two words.
            // Give it that lower bound when comparing different orders.
            if (p.op == Opcode::None && p.members.size() == 3 && !orientation[id] && post_index(p)) --words;
            for (unsigned j = 0; j < p.members.size(); ++j) {
                const auto reg = code[p.members[j]].defs[0].id;
                if (folded[reg] < uses[reg] && physical({id, j}).index) ++words;
            }
        }
        for (const auto& [at, lane] : pairwise) {
            if (packs[lane.pack].needed && lane.index) ++words;
        }
        return words;
    };
    // Overlapping D reads of [y,z] and [x,y] yield [y,z,x,y] without
    // reading outside the triple. The repeated first lane wraps an EXT.
    // Lane-wise operations on two such inputs retain the repeated lane.
    std::vector<bool> rotate_group(packs.size());
    for (unsigned id = 0; id < packs.size(); ++id) {
        const auto& p = packs[id];
        if (p.members.size() != 3 || !p.needed || strict) continue;
        rotate_group[id] = p.op == Opcode::None ?
            std::get<machine::ImmediateOperand>(code[p.members[0]].operands[1]).value == 0 :
            rotate_group[p.left] && rotate_group[p.right];
    }
    if (std::ranges::any_of(rotate_group, [](bool rotate) { return rotate; })) {
        const auto original = orientation;
        const auto original_price = price();
        for (unsigned id = 0; id < packs.size(); ++id)
            if (rotate_group[id]) orientation[id] = (orientation[id] + 1) % 3;
        if (price() >= original_price) {
            orientation = original;
            (void)price();
        }
    } else scan_readers();
    int saving = 0;
    for (unsigned id = 0; id < packs.size(); ++id) {
        auto& pack = packs[id];
        const auto n = static_cast<int>(pack.members.size());
        if (pack.op == Opcode::None && !pack.needed) {
            // One Q feeds four element multiplies instead of two LDPs.
            pack.needed = n != 3 && std::ranges::all_of(pack.members, [&](unsigned at) {
                const auto reg = code[at].defs[0].id;
                return folded[reg] != 0 && folded[reg] == uses[reg];
            });
        }
        if (!pack.needed) continue;
        // A three-lane load needs an extra address or insert. Only
        // allocation can prove that the base may be updated in place.
        saving += (pack.op == Opcode::None ? (n + 1) / 2 : n) - pack_words(id);
        for (unsigned j = 0; j < pack.members.size(); ++j) {
            const auto reg = code[pack.members[j]].defs[0].id;
            if (folded[reg] < uses[reg] && physical({id, j}).index) --saving;
        }
    }
    for (auto at = begin; at < end; ++at) {
        const auto& pair = readers[at - begin];
        if (code[at].opcode == Opcode::VectorZip1 && pair.size() == 2 &&
            packs[pair[0].second.pack].needed != packs[pair[1].second.pack].needed) return false;
    }
    for (const auto& [at, lane] : pairwise)
        if (lane.index && packs[lane.pack].needed) --saving;
    if (saving <= 0) return false;

    std::vector<Code> before(end - begin);
    std::vector<bool> removed(end - begin);
    for (unsigned id = 0; id < packs.size(); ++id) {
        auto& pack = packs[id];
        if (!pack.needed) continue;
        const auto n = static_cast<unsigned>(pack.members.size());
        const auto shape = pack.bits == 64 ? 7U : 5U;
        auto& out = before[pack.position - begin];
        const auto emit = [&](Opcode op, Register dst, std::initializer_list<Register> rs,
                              std::initializer_list<unsigned> constants) {
            Instruction insn;
            insn.location = code[pack.position].location;
            insn.inline_site = code[pack.position].inline_site;
            insn.opcode = machine_opcode(op);
            insn.defs = {dst};
            insn.uses = rs;
            for (auto r : rs) insn.operands.emplace_back(machine::RegisterOperand{r});
            for (auto c : constants) insn.operands.emplace_back(imm(c));
            out.push_back(std::move(insn));
        };
        pack.result = temporary(fn, 128);
        if (pack.op == Opcode::None) {
            auto load = code[pack.members[0]];
            const auto bytes = n == 3 ? 8U : 16U;
            const bool overlap = n == 3 && orientation[id] != 0;
            const bool update = n == 3 && !overlap && post_index(pack);
            const auto low = n == 3 && !update && !overlap ? temporary(fn, 128) : pack.result;
            load.defs = {low};
            load.memory.reset();
            load.debug_definition.reset();
            if (strict) {
                load.opcode = machine_opcode(Opcode::VectorLd1);
                load.operands[1] = imm(bytes == 16 ? 1 : 0);
            } else load.opcode = machine_opcode(bytes == 16 ? Opcode::Load128 : Opcode::Load64);
            if (update) {
                load.opcode = machine_opcode(Opcode::VectorLoadThree);
                load.defs.push_back(temporary(fn, 64, machine::VirtualRegisterClass::Integer));
            }
            if (overlap) load.opcode = machine_opcode(Opcode::VectorLoadThreeOverlap);
            out.push_back(std::move(load));
            if (n == 3 && !update && !overlap) {
                auto last = code[pack.members[2]];
                const auto high = temporary(fn, 32);
                last.defs = {high};
                last.debug_definition.reset();
                out.push_back(std::move(last));
                emit(Opcode::VectorInsertLane, pack.result, {low, high}, {2, 0, 32});
            }
        } else {
            const auto a = packs[pack.left].result, b = packs[pack.right].result;
            const auto rotate = [&](unsigned source, unsigned distance) {
                const auto input = packs[source].result;
                if (!distance) return input;
                const auto result = temporary(fn, 128);
                // With three active elements one wrapped lane needs INS.
                const auto offset = n == 3 && distance == 2 ? 3 : distance;
                const bool fix_wrap = rotation_words(source, distance) == 2;
                const auto shifted = fix_wrap ? temporary(fn, 128) : result;
                emit(Opcode::VectorExt, shifted, {input, input}, {offset * pack.bits / 8, 1});
                if (fix_wrap) {
                    const bool one = distance == 1;
                    emit(Opcode::VectorInsertLane, result, {shifted, input}, {one ? 2U : 0U, one ? 0U : 2U, 32});
                }
                return result;
            };
            const auto [ls, rs] = shifts(id);
            const auto left = rotate(pack.left, ls);
            const auto right = a == b && ls == rs ? left : rotate(pack.right, rs);
            emit(pack.op, pack.result, {left, right}, {shape});
        }
        for (unsigned j = 0; j < n; ++j) {
            const auto at = pack.members[j];
            const auto dest = code[at].defs.front();
            removed[at - begin] = true;
            if (folded[dest.id] == uses[dest.id]) continue;
            Instruction extract;
            extract.location = code[at].location;
            extract.inline_site = code[at].inline_site;
            extract.debug_definition = code[at].debug_definition;
            extract.defs = {dest};
            extract.uses = {pack.result};
            const auto lane = physical({id, j}).index;
            if (lane == 0) extract.kind = machine::InstructionKind::Copy;
            else {
                extract.opcode = machine_opcode(Opcode::VectorExtractLane);
                extract.operands = {machine::RegisterOperand{pack.result}, imm(lane), imm(pack.bits)};
            }
            before[at - begin].push_back(std::move(extract));
        }
    }
    Code rewritten;
    for (auto at = begin; at < end; ++at) {
        for (auto& insn : before[at - begin]) rewritten.push_back(std::move(insn));
        if (removed[at - begin]) continue;
        auto insn = std::move(code[at]);
        if (const auto sum = pairwise.find(at); sum != pairwise.end() && packs[sum->second.pack].needed) {
            const auto lane = sum->second;
            const auto& pack = packs[lane.pack];
            auto pair = pack.result;
            if (lane.index) {
                pair = temporary(fn, 128);
                Instruction extract;
                extract.location = insn.location;
                extract.inline_site = insn.inline_site;
                extract.opcode = machine_opcode(Opcode::VectorExt);
                extract.defs = {pair};
                extract.uses = {pack.result, pack.result};
                extract.operands = {machine::RegisterOperand{pack.result}, machine::RegisterOperand{pack.result},
                                    imm(lane.index * pack.bits / 8), imm(1)};
                rewritten.push_back(std::move(extract));
            }
            insn.opcode = machine_opcode(Opcode::VectorFaddpScalar);
            insn.uses = {pair};
            insn.operands = {machine::RegisterOperand{pair}, imm(pack.bits == 64 ? 7 : 4)};
            rewritten.push_back(std::move(insn));
            continue;
        }
        for (const auto& [operand, lane] : readers[at - begin]) {
            const auto& pack = packs[lane.pack];
            if (!pack.needed) continue;
            insn.operands[operand] = machine::RegisterOperand{pack.result};
            insn.uses[operand] = pack.result;
            if (insn.opcode == Opcode::VectorFmulElement) insn.operands[2] = imm(lane.index);
            else if (insn.opcode == Opcode::Fmul && lane.index) {
                insn.opcode = machine_opcode(Opcode::FmulElement);
                insn.operands.emplace_back(imm(lane.index));
            }
        }
        const auto& users = readers[at - begin];
        if (insn.opcode == Opcode::VectorZip1 && users.size() == 2 && packs[users[0].second.pack].needed) {
            const auto lane = users[0].second.index;
            insn.opcode = machine_opcode(lane >= 2 ? Opcode::VectorZip2 :
                                         lane == 1 ? Opcode::VectorTrn2 : Opcode::VectorZip1);
            insn.operands[2] = imm(5);
            if (lane == 3) {
                const auto result = insn.defs[0], pair = temporary(fn, 128);
                insn.defs[0] = pair;
                Instruction extract;
                extract.location = insn.location;
                extract.inline_site = insn.inline_site;
                rewritten.push_back(std::move(insn));
                insn = std::move(extract);
                insn.opcode = machine_opcode(Opcode::VectorExt);
                insn.defs = {result};
                insn.uses = {pair, pair};
                insn.operands = {machine::RegisterOperand{pair}, machine::RegisterOperand{pair}, imm(8), imm(1)};
            }
        }
        rewritten.push_back(std::move(insn));
    }
    if (stores_low_pair()) {
        auto& store = code[end];
        const auto result = packs[store_pair->first.pack].result;
        store.opcode = machine_opcode(Opcode::Store64);
        store.uses[0] = result;
        store.operands[0] = machine::RegisterOperand{result};
        store.memory.reset();
        code.erase(code.begin() + end + 1);
    }
    code.erase(code.begin() + begin, code.begin() + end);
    code.insert(code.begin() + begin, std::make_move_iterator(rewritten.begin()),
                std::make_move_iterator(rewritten.end()));
    return true;
}
} // namespace

bool pack_lanes(machine::Function& function, const LanePacking& policy) {
    bool changed = fold_pair_construction(function, policy);
    // A size goal can combine explicit columns without creating new
    // arithmetic packs or changing the rest of the block's lane order.
    if (policy.size_goal) return changed;
    std::vector<unsigned> defs(function.virtual_registers.size()), uses(defs.size());
    for (const auto& block : function.blocks) {
        for (const auto& insn : block.instructions) {
            for (auto r : insn.defs) if (is_virtual(r)) ++defs[r.id];
            for (auto r : insn.uses) if (is_virtual(r)) ++uses[r.id];
            for (auto r : insn.live_across_call) if (is_virtual(r)) ++uses[r.id];
        }
    }
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        auto end = static_cast<unsigned>(code.size());
        while (end > 0) {
            auto begin = end;
            while (begin && !barrier(code[begin - 1])) --begin;
            changed = fold_lane_loads(function, code, begin, end, defs, uses, policy.strict) || changed;
            end = begin ? begin - 1 : 0;
        }
    }
    return changed;
}
} // namespace cross::aarch64
