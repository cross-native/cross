// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"
#include <iostream>
#include <stdexcept>

using namespace cross;
using namespace cross::mips;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Restoring an FPR changes the frame rule at the PC immediately after
// the load. Only an explicitly requested unwind record blocks motion.
enum class FillCase { DebugFrame, UnwindTable, Probe, Unprofitable };

void check_fill(const Subtarget& subtarget, FillCase kind) {
    HazardPass pass(subtarget.target(), false);
    pass.begin({});
    mips::detail::IssuedDebug debug(nullptr);
    std::ostringstream directives;
    const auto issue = [&](IssuedInstruction word) {
        for (auto& item : pass.append(std::move(word))) {
            auto& issued = std::get<IssuedInstruction>(item);
            issued.directive_offset = directives.tellp();
            issued.debug_mark = debug.word(issued.directive_offset, {}, {}, issued.padding != HazardGap::None);
        }
    };
    IssuedInstruction donor;
    donor.opcode = Instruction::Addiu;
    donor.mnemonic = "addiu";
    donor.operands = "$v1,$v1,1";
    donor.effects.reads.set(3);
    donor.effects.writes.set(3);
    donor.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
    if (kind == FillCase::Unprofitable) {
        // Advancing the FP load would just expose its base register's delay.
        IssuedInstruction address;
        address.opcode = Instruction::Lw;
        address.mnemonic = "lw";
        address.operands = "$a0,0($a1)";
        address.effects.reads.set(5);
        address.effects.writes.set(4);
        address.effects.events = donor.effects.events;
        address.effects.events.set(static_cast<unsigned>(HazardEvent::Load));
        address.effects.delayed_result = machine::PhysicalRegisterId{4};
        issue(address);
    }
    issue(donor);
    IssuedInstruction load;
    load.opcode = Instruction::Lwc1;
    load.mnemonic = "lwc1";
    load.operands = "$f20,0($a0)";
    load.effects.events = donor.effects.events;
    load.effects.events.set(static_cast<unsigned>(HazardEvent::Load));
    load.effects.reads.set(4);
    load.effects.writes.set(52);
    load.effects.delayed_result = machine::PhysicalRegisterId{52};
    issue(load);
    const auto restore = [](std::ostream& out) { out << ".cfi_restore 52\n"; };
    if (kind == FillCase::UnwindTable) restore(directives);
    else debug.frame(directives.tellp(), true, restore);
    if (kind == FillCase::Probe) directives << ".Lprobe:\n";
    IssuedInstruction consumer;
    consumer.opcode = Instruction::AddS;
    consumer.mnemonic = "add.s";
    consumer.operands = "$f0,$f20,$f2";
    consumer.effects.reads.set(34);
    consumer.effects.writes.set(32);
    consumer.effects.events = donor.effects.events;
    consumer.effects.reads.set(52);
    issue(consumer);

    mips::detail::fill_issued_load_delays(pass, subtarget);
    debug.finish(directives, pass.records());
    std::ostringstream output;
    native::EndingRecorder endings;
    mips::detail::print_function_code(output, directives.view(), pass.code(), false, {}, endings, {});
    std::string expected;
    if (kind == FillCase::DebugFrame) {
        expected = "\tlwc1\t$f20,0($a0)\n.cfi_restore 52\n\taddiu\t$v1,$v1,1\n";
    } else {
        if (kind == FillCase::Unprofitable) expected += "\tlw\t$a0,0($a1)\n";
        expected += "\taddiu\t$v1,$v1,1\n\tlwc1\t$f20,0($a0)\n.cfi_restore 52\n";
        if (kind == FillCase::Probe) expected += ".Lprobe:\n";
        expected += "\tnop\n";
    }
    require(output.str() == expected + "\tadd.s\t$f0,$f20,$f2\n", "frame boundary of a filled load");
}

} // namespace

int main() {
    CompilerOptions options;
    options.target = "mips-unknown-elf";
    options.cpu = "r3000";
    options.abi = "o32";
    Diagnostics diagnostics(std::cerr);
    const auto subtarget = resolve_subtarget(*target_for_triple(options.target), options, diagnostics);
    require(subtarget.has_value(), "R3000 subtarget");
    for (auto kind : {FillCase::DebugFrame, FillCase::UnwindTable, FillCase::Probe, FillCase::Unprofitable})
        check_fill(*subtarget, kind);
    return 0;
}
