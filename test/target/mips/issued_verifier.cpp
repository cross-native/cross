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
    auto word = [&](InstructionCostId opcode, std::string_view name) {
        IssuedInstruction w;
        w.mnemonic = name;
        w.opcode = opcode;
        if (w.opcode.value >= target.instruction_costs.size()) target.instruction_costs.resize(w.opcode.value + 1);
        target.instruction_costs[w.opcode.value].name = name;
        w.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
        return w;
    };
    const auto form_word = [&](std::string_view name) {
        const auto id = static_cast<std::uint16_t>(target.instruction_costs.size());
        return word(InstructionCostId{id}, name);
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

    // A class write in an annulled slot reaches just the taken edge.
    // Neither the branch nor a load separates that store from the cache.
    target.hazard_events.push_back({HazardEvent::Store, {"line", 6}, true,
                                    {HazardEvent::Load, HazardEvent::Cache}});
    InstructionEntry form{};
    form.hazard_uses.push_back({"line", 3});
    const InstructionEntry* forms[] = {&form};
    auto store = word(Instruction::Sw, "sw");
    store.effects.events.set(static_cast<unsigned>(HazardEvent::Store));
    auto cache = form_word("cache");
    cache.effects.events.set(static_cast<unsigned>(HazardEvent::Cache));
    cache.effects.resources.push_back({"line", 3, false});
    load.effects.events.set(static_cast<unsigned>(HazardEvent::Load));
    pass.begin(forms);
    pass.append(nop);
    pass.append(jump);
    pass.append(store);
    pass.append(cache);
    pass.place_label("consumer");
    pass.append(load);
    pass.append(cache);
    require(!pass.verify(valid).empty(), "missed store in taken slot");
    pass.pad_edges();
    require(pass.verify(valid).empty() && pass.code().size() == 9, "two cache separators");
    for (std::size_t i = 6; i < 8; ++i)
        require(std::get<IssuedInstruction>(pass.code()[i]).padding == HazardGap::ClassWrite,
                "cache gap on wrong edge");

    // The model's earliest user can be outside this function. A delayed
    // jump and slot cover two words, a compact transfer only one.
    target.hazard_events.push_back({HazardEvent::Load, {"mapping", 4}});
    auto update = form_word("mtc0");
    update.effects.resources.push_back({"mapping", 7, true});
    dispatch.targets.clear();
    pass.begin({});
    pass.append(update);
    pass.append(dispatch);
    pass.append(nop);
    require(pass.verify(valid).empty(), "return bundle failed to separate write");
    pass.begin({});
    dispatch.flow = WordFlow::CompactJump;
    pass.append(update);
    pass.append(dispatch);
    require(!pass.verify(valid).empty(), "compact jump has no slot");
    pass.pad_edges();
    require(pass.verify(valid).empty() && pass.code().size() == 3, "compact jump spacing");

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
