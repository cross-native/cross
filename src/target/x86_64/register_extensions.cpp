// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/register_extensions.hpp"

#include "target/x86_64/machine_description.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace cross::x86_64 {

bool writes_selected_dword(const machine::Instruction& value) {
    switch (decode_opcode(value.opcode)) {
    case Opcode::SimdMovl: case Opcode::SimdAddl: case Opcode::SimdSubl:
    case Opcode::SimdAndl: case Opcode::SimdOrl: case Opcode::SimdXorl:
    case Opcode::ScalarImull: case Opcode::ScalarLeal: case Opcode::ScalarLealIndexed:
    case Opcode::ScalarNegl: case Opcode::ScalarNotl: case Opcode::ScalarIncl: case Opcode::SimdDecl:
    case Opcode::ScalarFoldedAdd: case Opcode::ScalarFoldedSub: case Opcode::ScalarFoldedMul:
    case Opcode::ScalarFoldedAnd: case Opcode::ScalarFoldedOr: case Opcode::ScalarFoldedXor:
        return true;
    case Opcode::ScalarShll: case Opcode::ScalarSarl: case Opcode::SimdShrl:
    case Opcode::ScalarRoll: case Opcode::ScalarRorl:
        if (const auto* count = std::get_if<machine::ImmediateOperand>(&value.operands.front()))
            return count->value % 32 != 0;
        return false;
    default:
        return false;
    }
}

namespace {

// Each fact describes bits physically present in the register. A signed
// byte-to-dword write, for example, also clears the high half of the qword.
enum Fact : unsigned {
    Zero8To32 = 1, Zero16To32 = 2, Zero32To64 = 4,
    Sign8To32 = 8, Sign16To32 = 16, Sign32To64 = 32,
};
constexpr unsigned zero_byte = Zero8To32 | Zero16To32 | Sign16To32 | Zero32To64 | Sign32To64;
constexpr unsigned zero_word = Zero16To32 | Zero32To64 | Sign32To64;
constexpr unsigned sign_byte = Sign8To32 | Sign16To32;
constexpr unsigned low_facts = Zero8To32 | Zero16To32 | Sign8To32 | Sign16To32;

struct Extension {
    unsigned from, to, required, produced;
};

Extension extension(Opcode opcode) {
    switch (opcode) {
    case Opcode::FrameMovzbl: return {8, 32, Zero8To32, zero_byte};
    case Opcode::SimdMovzwl:  return {16, 32, Zero16To32, zero_word};
    case Opcode::ScalarMovsbl: return {8, 32, Sign8To32, sign_byte | Zero32To64};
    case Opcode::ScalarMovswl: return {16, 32, Sign16To32, Sign16To32 | Zero32To64};
    case Opcode::SimdMovsbq: return {8, 64, Sign8To32 | Sign32To64, sign_byte | Sign32To64};
    case Opcode::SimdMovswq: return {16, 64, Sign16To32 | Sign32To64, Sign16To32 | Sign32To64};
    case Opcode::SimdMovslq: return {32, 64, Sign32To64, Sign32To64};
    case Opcode::SimdMovl: return {32, 32, 0, Zero32To64};
    default: return {};
    }
}

using Facts = std::array<std::uint8_t, 16>; // RAX through R15, indexed by storage id.

void intersect(Facts& left, const Facts& right) {
    for (std::size_t i = 0; i < left.size(); ++i) left[i] &= right[i];
}

std::optional<unsigned> storage(const machine::Function& fn, machine::Register reg) {
    if (reg.kind == machine::RegisterKind::Physical) return reg.id;
    if (const auto hard = machine::storage_register(fn, reg.id)) return hard->value;
    return {};
}

void replace_extension(machine::Instruction& inst, machine::Register source,
                       machine::Register dest, unsigned facts) {
    source.mode = dest.mode;
    inst.uses = {source};
    if (source.id == dest.id && (dest.mode == machine::i64 || (facts & Zero32To64))) {
        inst.opcode = machine_opcode(Opcode::IntrinsicNoop);
        inst.operands.clear();
        std::erase_if(inst.defs, [](auto reg) { return reg.kind == machine::RegisterKind::Physical; });
    } else {
        inst.opcode = machine_opcode(dest.mode == machine::i64 ? Opcode::SimdMovq : Opcode::SimdMovl);
        inst.operands.front() = machine::RegisterOperand{source};
    }
}

// Work from the operands that actually print, independently of virtual
// result identities attached to the physical instruction for debug info.
std::optional<machine::Register> register_source(const machine::Instruction& inst, machine::Register dest) {
    if (inst.operands.size() != 2 || inst.may_load || inst.may_store) return {};
    const auto* src = std::get_if<machine::RegisterOperand>(&inst.operands.front());
    const auto* out = std::get_if<machine::RegisterOperand>(&inst.operands.back());
    if (!src || !out || out->value != dest || src->value.kind != machine::RegisterKind::Physical ||
        src->value.id >= Facts{}.size()) return {};
    return src->value;
}

unsigned result_facts(machine::Instruction& inst, Opcode op, machine::Register dest,
                      const Facts& facts, bool rewrite) {
    if (op == Opcode::ScalarPointerLoad || op == Opcode::ScalarIndexedLoad) {
        if (dest.mode == machine::i8) return zero_byte;
        if (dest.mode == machine::i16) return zero_word;
        return dest.mode == machine::i32 ? Zero32To64 : 0U;
    }
    if (dest.kind != machine::RegisterKind::Physical || inst.may_store) return 0;
    // A word operation leaves bits 16 through 63 alone. It can
    // change the sign of the low word but cannot dirty a zero upper
    // half left by the load (or a dword copy of it).
    if (dest.mode == machine::i16 && (facts[dest.id] & Zero16To32) &&
        (op == Opcode::SimdAndw || op == Opcode::SimdOrw || op == Opcode::SimdXorw ||
         op == Opcode::SimdAddw || op == Opcode::ScalarRolw || op == Opcode::SimdMovw ||
         op == Opcode::ScalarFoldedAnd || op == Opcode::ScalarFoldedOr || op == Opcode::ScalarFoldedXor))
        return Zero16To32 | ((facts[dest.id] & Zero32To64) ? Zero32To64 | Sign32To64 : 0U);
    const auto ext = extension(op);
    const auto source = register_source(inst, dest);
    const unsigned incoming = source ? facts[source->id] : 0;
    if (source && rewrite && ext.to == dest.mode.bits && ext.from == source->mode.bits &&
        (incoming & ext.required) == ext.required &&
        (op != Opcode::SimdMovl || (source->id == dest.id && (incoming & Zero32To64))) &&
        inst.clobbers.empty() && inst.ties.empty() && !inst.has_side_effects &&
        inst.uses.size() == 1 && inst.uses.front() == *source)
        replace_extension(inst, *source, dest, incoming);

    if (source && source->mode == dest.mode) {
        if (op == Opcode::SimdMovq || (op == Opcode::PhiMove && dest.mode == machine::i64))
            return incoming;
        if (op == Opcode::SimdMovl || (op == Opcode::PhiMove && dest.mode == machine::i32))
            return (incoming & low_facts) | Zero32To64;
    }
    if (ext.to && ext.to == dest.mode.bits) return ext.produced;
    return dest.mode == machine::i32 && writes_selected_dword(inst) ? Zero32To64 : 0U;
}

void transfer(const machine::Function& fn, machine::Instruction& inst, Facts& facts, bool rewrite) {
    const auto op = decode_opcode(inst.opcode);
    if (op == Opcode::IntrinsicNoop || op == Opcode::Phi || op == Opcode::Fphi ||
        op == Opcode::Vphi || op == Opcode::LayoutStub || op == Opcode::LayoutAlign ||
        op == Opcode::LayoutVexEncoding) return;
    // A symbol LEA between a masked index and its address calculation
    // writes only its named destination. Other dword writes still extend.
    const bool address = (op == Opcode::RelocLeaq || (op == Opcode::RelocMovl && !inst.may_load)) &&
                         !inst.defs.empty() &&
                         inst.defs.front().kind == machine::RegisterKind::Physical;
    // Tied shifts (count in CL) and BMI2 shifts name their output.
    // Keep unrelated facts, killing definitions and reservations below.
    const bool selected_shift =
        (!inst.ties.empty() && (op == Opcode::Shl || op == Opcode::ShrS || op == Opcode::ShrU ||
                                op == Opcode::Rotl || op == Opcode::Rotr)) ||
        op == Opcode::Shlx || op == Opcode::Shrx || op == Opcode::Sarx;
    if (inst.patch || inst.frame_effect || (!address && !selected_shift && !explicit_simd_form(inst.opcode) &&
        op != Opcode::SpillSave && op != Opcode::SpillRestore &&
        op != Opcode::ScalarFoldedAnd && op != Opcode::ScalarFoldedOr && op != Opcode::ScalarFoldedXor &&
        op != Opcode::ScalarPointerLoad && op != Opcode::ScalarIndexedLoad &&
        op != Opcode::ScalarPointerStore && op != Opcode::ScalarIndexedStore && op != Opcode::PhiMove)) {
        facts = {};
        return;
    }

    const auto result = inst.defs.empty() ? std::nullopt : storage(fn, inst.defs.front());
    const unsigned produced = result && *result < facts.size()
        ? result_facts(inst, op, inst.defs.front(), facts, rewrite) : 0;
    for (const auto reg : inst.defs)
        if (const auto unit = storage(fn, reg); unit && *unit < facts.size()) facts[*unit] = 0;
    for (const auto reg : inst.clobbers)
        if (const auto unit = storage(fn, reg); unit && *unit < facts.size()) facts[*unit] = 0;
    for (const auto& reservation : inst.register_reservations)
        if (reservation.unit.value < facts.size()) facts[reservation.unit.value] = 0;
    if (result && *result < facts.size()) facts[*result] = static_cast<std::uint8_t>(produced);
}

Facts walk(const machine::Function& fn, machine::Block& block, Facts facts, bool rewrite) {
    // Outgoing copies may follow an already selected conditional jump.
    // Only facts true at every departure can be sent to all successors.
    Facts departures;
    departures.fill(0xff);
    for (auto& inst : block.instructions) {
        if (inst.kind != machine::InstructionKind::Target) {
            if (inst.kind == machine::InstructionKind::Call) facts = {};
            continue; // CFG terminators follow the actual transfer instructions.
        }
        if (inst.opcode == Opcode::LayoutJump || inst.opcode == Opcode::LayoutBranch ||
            inst.opcode == Opcode::LayoutJumpIndirect) intersect(departures, facts);
        else transfer(fn, inst, facts, rewrite);
    }
    intersect(departures, facts);
    return departures;
}

} // namespace

void reuse_register_extensions(machine::Function& function) {
    const auto candidate = [](const machine::Instruction& inst) {
        return !inst.patch && !inst.may_load && !inst.may_store && inst.operands.size() == 2 &&
               extension(decode_opcode(inst.opcode)).from &&
               std::holds_alternative<machine::RegisterOperand>(inst.operands.front());
    };
    if (std::ranges::none_of(function.blocks, [&](const auto& block) {
        return std::ranges::any_of(block.instructions, candidate);
    })) return;

    struct Entry {
        machine::Block* block{};
        std::optional<Facts> facts;
    };
    std::vector<Entry> entries;
    for (auto& block : function.blocks) {
        if (entries.size() <= block.id.value) entries.resize(block.id.value + 1);
        entries[block.id.value].block = &block;
    }
    std::vector<machine::BlockId> pending;
    const auto propagate = [&](machine::BlockId dest, Facts incoming) {
        auto& entry = entries[dest.value].facts;
        if (entry) {
            intersect(incoming, *entry);
            if (incoming == *entry) return;
        }
        entry = incoming;
        pending.push_back(dest);
    };
    propagate(function.entry, {});
    for (const auto& label : function.labels) propagate(label.block, {});
    if (function.frame.prologue_block) propagate(*function.frame.prologue_block, {});
    for (auto head : function.frame.other_prologues) propagate(head, {});
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        auto& block = *entries[id.value].block;
        const auto out = walk(function, block, *entries[id.value].facts, false);
        for (const auto dest : block.successors)
            propagate(dest, function.frame.ends_at(id) ? Facts{} : out);
    }
    for (auto& block : function.blocks)
        if (const auto& facts = entries[block.id.value].facts) walk(function, block, *facts, true);
}

} // namespace cross::x86_64
