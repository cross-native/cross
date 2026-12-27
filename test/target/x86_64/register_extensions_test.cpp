// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/register_extensions.hpp"

#include <algorithm>
#include <iostream>
#include <utility>
#include <vector>

namespace {

using cross::x86_64::Opcode;
namespace m = cross::machine;

m::Instruction move(Opcode op, unsigned from, unsigned from_bits, unsigned to, unsigned to_bits) {
    const auto source = m::Register::physical_register({from}, {from_bits});
    const auto dest = m::Register::physical_register({to}, {to_bits});
    m::Instruction inst;
    inst.opcode = cross::x86_64::machine_opcode(op);
    inst.operands = {m::RegisterOperand{source}, m::RegisterOperand{dest}};
    inst.uses = {source};
    inst.defs = {dest};
    return inst;
}

// Two definitions of register 0 meet at a loop header. The fourth block
// carries the value around the backedge, optionally overwriting part of it.
bool check(const char* name, m::Instruction first, m::Instruction other,
           m::Instruction use, Opcode expected, std::vector<m::Instruction> backedge = {}) {
    m::Function fn;
    fn.entry = {0};
    fn.blocks.resize(5);
    for (unsigned i = 0; i < fn.blocks.size(); ++i) {
        fn.blocks[i].id = {i};
        fn.blocks[i].reachable = true;
    }
    fn.blocks[0].successors = {{1}, {2}};
    fn.blocks[1].instructions = {first};
    fn.blocks[2].instructions = {other};
    fn.blocks[1].successors = fn.blocks[2].successors = {{3}};
    fn.blocks[3].instructions = {use};
    fn.blocks[3].successors = {{4}};
    fn.blocks[4].instructions = std::move(backedge);
    fn.blocks[4].successors = {{3}};
    std::reverse(fn.blocks.begin(), fn.blocks.end());
    cross::x86_64::reuse_register_extensions(fn);
    const auto& result = fn.blocks[1].instructions.front();
    if (result.opcode == expected &&
        (expected != Opcode::SimdMovq || result.uses.front().mode == m::i64) &&
        (expected != Opcode::SimdMovl || result.uses.front().mode == m::i32)) return true;
    std::cerr << name << ": " << cross::x86_64::opcode_name(result.opcode) << '\n';
    return false;
}

} // namespace

int main() {
    using O = Opcode;
    const auto byte = move(O::FrameMovzbl, 1, 8, 0, 32);
    const auto word = move(O::SimdMovzwl, 1, 16, 0, 32);
    const auto dword = move(O::SimdMovl, 1, 32, 0, 32);
    const auto signed_byte = move(O::ScalarMovsbl, 1, 8, 0, 32);
    const auto signed_word = move(O::SimdMovswq, 1, 16, 0, 64);
    const auto byte_again = move(O::FrameMovzbl, 0, 8, 2, 32);
    const auto word_again = move(O::SimdMovzwl, 0, 16, 2, 32);
    const auto dword_self = move(O::SimdMovl, 0, 32, 0, 32);
    const auto signed_again = move(O::ScalarMovsbl, 0, 8, 2, 32);
    const auto signed_wide = move(O::SimdMovsbq, 0, 8, 2, 64);
    const auto partial = move(O::SimdMovw, 1, 16, 0, 16);
    const auto high = move(O::ScalarMovbHigh, 1, 8, 0, 8);
    const auto count = m::Register::physical_register({1}, {8});
    auto shift = move(O::ShrU, 2, 64, 2, 64);
    shift.ties = {{0, 0}};
    shift.uses.push_back(count);
    shift.operands.insert(shift.operands.begin(), m::RegisterOperand{count});
    auto untied = shift;
    untied.ties.clear();
    auto bmi = move(O::Shrx, 2, 64, 3, 64);
    bmi.uses.push_back(count);
    bmi.operands.insert(bmi.operands.begin(), m::RegisterOperand{count});
    auto replaced = move(O::Shrx, 2, 64, 0, 64);
    replaced.uses.push_back(count);
    replaced.operands.insert(replaced.operands.begin(), m::RegisterOperand{count});
    auto clobber = shift;
    clobber.clobbers.push_back(dword.defs.front());
    auto call = m::Instruction{};
    call.kind = m::InstructionKind::Call;
    return !(check("coalesced byte", byte, byte, move(O::FrameMovzbl, 0, 8, 0, 32), O::IntrinsicNoop) &&
             check("byte to another register", byte, byte, byte_again, O::SimdMovl) &&
             check("word on both arms", byte, word, word_again, O::SimdMovl) &&
             check("dword writes", signed_byte, dword, dword_self, O::IntrinsicNoop) &&
             check("other shift", dword, dword, dword_self, O::IntrinsicNoop, {shift}) &&
             check("other BMI2 shift", dword, dword, dword_self, O::IntrinsicNoop, {bmi}) &&
             check("shift destination", dword, dword, dword_self, O::SimdMovl, {replaced}) &&
             check("shift clobber", dword, dword, dword_self, O::SimdMovl, {clobber}) &&
             check("unselected shift", dword, dword, dword_self, O::SimdMovl, {untied}) &&
             check("other address", dword, dword, dword_self, O::IntrinsicNoop,
                   {move(O::RelocLeaq, 1, 64, 2, 64)}) &&
             check("replaced by address", dword, dword, dword_self, O::SimdMovl,
                   {move(O::RelocLeaq, 1, 64, 0, 64)}) &&
             check("unknown upper byte on one arm", byte, dword, byte_again, O::FrameMovzbl) &&
             check("partial word on backedge", byte, byte, byte_again, O::FrameMovzbl, {partial}) &&
             check("high byte on backedge", byte, byte, byte_again, O::FrameMovzbl, {high}) &&
             check("call on backedge", byte, byte, byte_again, O::FrameMovzbl, {call}) &&
             check("signed byte to dword", signed_byte, signed_byte, signed_again, O::SimdMovl) &&
             check("unsigned is not signed", byte, signed_byte, signed_again, O::ScalarMovsbl) &&
             check("signed dword has zero high half", signed_byte, signed_byte, signed_wide, O::SimdMovsbq) &&
             check("signed word to qword", signed_word, signed_word,
                   move(O::SimdMovswq, 0, 16, 2, 64), O::SimdMovq) &&
             check("signed qword needs dword write", signed_word, signed_word,
                   move(O::ScalarMovswl, 0, 16, 0, 32), O::SimdMovl));
}
