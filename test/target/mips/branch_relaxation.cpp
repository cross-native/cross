// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/mips/relaxation.hpp"
#include "target/mips/target.hpp"

#include <fstream>
#include <stdexcept>

using namespace cross;
using namespace cross::mips;

namespace {

class Fixture {
public:
    Fixture() : target(mips_target()), table(*model_registry().instruction_table("mips")), pass(target, false) {
        pass.begin({});
    }

    IssuedInstruction word(std::string_view op, std::string_view operands = {}) const {
        IssuedInstruction w;
        w.form = &table.entries.at(table.forms.at(op).front());
        w.mnemonic = w.form->mnemonic;
        w.opcode = find_instruction_cost(target, op).value();
        w.flow = word_flow(*w.form);
        w.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
        w.operands = operands;
        for (std::size_t n = 0; n < operands.size(); ++n)
            if (operands[n] == ',') w.field_ends.push_back(n);
        if (!operands.empty()) {
            w.field_ends.push_back(operands.size());
            if (w.form->operands.at(w.field_ends.size() - 1).type.kind == OperandKind::Label)
                w.targets.emplace_back(w.field(w.field_ends.size() - 1));
        }
        return w;
    }

    void emit(std::string_view op, std::string_view operands = {}) { pass.append(word(op, operands)); }

    void relax() {
        relax_issued_branches(pass, [&](auto op, auto fields) { return word(op, fields); },
            [&](const auto& dest, bool) { return std::vector{word("j", dest)}; },
            [&] { return ".Lwide" + std::to_string(next++); });
        if (!pass.verify([](const auto& w) { return w.form != nullptr; }).empty())
            throw std::runtime_error("invalid relaxed issue stream");
    }

    const TargetInfo& target;
    const InstructionTable& table;
    HazardPass pass;
    unsigned next{};
};

void boundaries(std::string_view op, std::string_view inputs, unsigned bits) {
    const auto reach = std::int64_t{2} << bits;
    for (const auto delta : {-reach - 4, -reach, reach - 4, reach}) {
        Fixture f;
        const auto branch = f.word(op, std::string(inputs) + ".Ltarget");
        if (delta < 0) {
            f.pass.place_label(".Ltarget");
            f.pass.layout_directive({1, static_cast<unsigned>(-delta - 4)});
        }
        f.pass.append(branch);
        if (branch.form->delay_slot) f.emit("addiu", "$2,$2,1");
        if (delta > 0) {
            f.pass.layout_directive({1, static_cast<unsigned>(delta - (branch.form->delay_slot ? 4 : 0))});
            f.pass.place_label(".Ltarget");
        }
        f.emit("nop");
        const auto size = f.pass.code().size();
        f.relax();
        const bool far = delta < -reach || delta >= reach;
        const auto& code = f.pass.code();
        if (far != (f.next != 0) || (!far && size != code.size()))
            throw std::runtime_error("incorrect boundary for " + std::string(op));
        const auto donors = std::ranges::count_if(code, [](const auto& item) {
            const auto* w = std::get_if<IssuedInstruction>(&item);
            return w && w->mnemonic == "addiu";
        });
        if (donors != static_cast<int>(branch.form->delay_slot))
            throw std::runtime_error("lost or duplicated delay slot");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    boundaries("beq", "$4,$0,", 16);
    boundaries("beql", "$4,$0,", 16);
    boundaries("bc1fl", "", 16);
    boundaries("bal", "", 16);
    boundaries("bgezal", "$4,", 16);
    boundaries("beqc", "$4,$5,", 16);
    boundaries("bnezalc", "$4,", 16);
    boundaries("beqzc", "$4,", 21);
    boundaries("bc", "", 26);
    boundaries("balc", "", 26);

    // With entry address 4 mod 8, the patch alignment adds one word.
    Fixture aligned;
    aligned.emit("b", ".Laligned");
    aligned.emit("nop");
    aligned.pass.layout_directive({8, 131064});
    aligned.pass.place_label(".Laligned");
    if (branch_overflows(aligned.pass.code(), 4).size() != 1 ||
        !branch_overflows(aligned.pass.code(), 8).empty()) return 1;

    const bool compact = std::string_view(argv[1]) == "mips32r6";
    Fixture f;
    f.emit("move", "$10,$31");
    f.emit("move", "$2,$0");
    f.emit(compact ? "beqzc" : "beql", compact ? "$4,.Lzero" : "$4,$0,.Lzero");
    if (!compact) f.emit("addiu", "$2,$2,19");
    else f.emit("nop");
    f.emit(compact ? "balc" : "bal", ".Lcall");
    if (!compact) f.emit("move", "$9,$31");
    else f.emit("nop");
    f.emit("jr", "$10");
    f.emit("nop");
    f.pass.layout_directive({1, compact ? 134217728U : 131072U});
    f.pass.place_label(".Lzero");
    if (compact) f.emit("addiu", "$2,$2,19");
    f.emit("jr", "$10");
    f.emit("nop");
    f.pass.place_label(".Lcall");
    if (!compact) {
        f.emit("xor", "$3,$9,$31");
        f.emit("addu", "$2,$2,$3");
    }
    f.emit("jr", "$31");
    f.emit("addiu", "$2,$2,42");
    f.relax();
    std::ofstream out(argv[2]);
    out << ".text\n.set noreorder\n.set noat\n.globl choose\nchoose:\n";
    for (const auto& item : f.pass.code()) {
        if (const auto* w = std::get_if<IssuedInstruction>(&item))
            out << '\t' << w->mnemonic << '\t' << w->operands << '\n';
        else if (const auto* l = std::get_if<PlannedLabel>(&item)) out << l->name << ":\n";
        else out << "\t.space " << std::get<LayoutDirective>(item).bytes << '\n';
    }
    return out ? 0 : 1;
}
