// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/hazards.hpp"
#include <stdexcept>

using namespace cross;
using namespace cross::mips;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

} // namespace

int main() {
    TargetInfo target{};
    auto word = [&](Instruction opcode, std::string_view name) {
        IssuedInstruction w;
        w.mnemonic = name;
        w.opcode = opcode;
        if (w.opcode.value >= target.instruction_costs.size()) target.instruction_costs.resize(w.opcode.value + 1);
        target.instruction_costs[w.opcode.value].name = name;
        w.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
        return w;
    };
    auto nop = word(Instruction::Nop, "nop");
    auto jump = word(Instruction::Bne, "bne");
    jump.flow = WordFlow::Conditional;
    jump.targets = {"consumer"};
    auto load = word(Instruction::Lw, "lw");
    load.effects.delayed_result = machine::PhysicalRegisterId{2};
    auto consumer = word(Instruction::Addu, "addu");
    consumer.effects.reads.set(2);
    auto valid = [](const auto&) { return true; };
    HazardPass pass(target, false);
    pass.begin({});
    pass.append(jump);
    pass.append(load);
    pass.append(nop);
    pass.place_label("consumer");
    pass.append(consumer);
    require(pass.verify(valid).find("on an edge") != std::string::npos, "unseparated taken edge");
    pass.pad_edges();
    require(pass.verify(valid).empty(), "taken-edge padding");
    const auto& padding = std::get<IssuedInstruction>(pass.code().at(4));
    require(padding.nop() && padding.padding == HazardGap::Load, "reason for load gap");
    // A computed dispatch reaches each named destination after its slot.
    pass.begin({});
    auto dispatch = word(Instruction::Jr, "jr");
    dispatch.flow = WordFlow::Jump;
    pass.append(dispatch);
    pass.add_indirect_target("unused");
    pass.add_indirect_target("consumer");
    pass.append(load);
    pass.append(nop);
    pass.place_label("consumer");
    pass.append(consumer);
    require(pass.verify(valid).find("on an edge") != std::string::npos, "computed edge");
    pass.pad_edges();
    require(pass.verify(valid).empty(), "computed-edge padding");

    // On a branch-likely, only the taken edge reads the slot's producer.
    pass.begin({});
    jump.flow = WordFlow::Annulled;
    pass.append(jump);
    pass.append(load);
    pass.resume_delayed_result();
    pass.append(consumer);
    pass.place_label("consumer");
    pass.append(nop);
    require(pass.verify(valid).empty(), "annulled slot on fallthrough");

    pass.begin({});
    auto reader = word(Instruction::Mflo, "mflo");
    auto writer = word(Instruction::Multu, "multu");
    reader.effects.reads_hilo = true;
    writer.effects.writes_hilo = true;
    pass.append(reader);
    jump.directive_offset = 13;
    pass.append(jump);
    writer.directive_offset = 20;
    pass.append(writer);
    require(pass.verify(valid).empty(), "HI/LO slot separation");
    const auto& gap = std::get<IssuedInstruction>(pass.code()[1]);
    require(gap.padding == HazardGap::Hilo && gap.directive_offset == 13, "padding directive boundary");
    require(std::get<IssuedInstruction>(pass.code()[2]).flow == WordFlow::Annulled, "branch next to slot");

    pass.begin({});
    pass.append(jump);
    require(!pass.verify(valid).empty(), "transfer without slot");
    pass.begin({});
    nop.width = 2;
    pass.append(nop);
    require(!pass.verify(valid).empty(), "multiword expansion");
    pass.begin({});
    pass.append(consumer);
    require(!pass.verify([](const auto&) { return false; }).empty(), "invalid operand field");
    return 0;
}
