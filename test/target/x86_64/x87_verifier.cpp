// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/manual_endpoint.hpp"
#include "target/x86_64/x87_stack.hpp"

#include <iostream>
#include <sstream>

int main() {
    namespace m = cross::machine;
    using cross::x86_64::Opcode;
    const auto top = m::Register::physical_register({cross::x86_64::find_register_view("st0")->storage_id}, {80});
    m::Instruction push, pop, call;
    push.opcode = cross::x86_64::machine_opcode(Opcode::SimdFld1);
    push.defs = {top};
    pop.opcode = cross::x86_64::machine_opcode(Opcode::SimdFstp);
    pop.uses = {top};
    call.kind = m::InstructionKind::Call;
    m::Function fn;
    fn.entry = {0};
    fn.blocks.resize(3);
    auto& entry = fn.blocks[0];
    auto& body = fn.blocks[1];
    auto& exit = fn.blocks[2];
    entry.id = {0};
    body.id = {1};
    exit.id = {2};
    entry.instructions = {push};
    entry.successors = {body.id, exit.id};
    body.successors = {body.id, exit.id};
    body.edge_programs.push_back({exit.id, {pop}});
    entry.edge_programs.push_back({exit.id, {pop}});
    exit.instructions = {call};
    const auto check = [&](bool valid) {
        std::ostringstream message;
        cross::Diagnostics diagnostics(message);
        const auto ok = cross::x86_64::verify_x87_stack(fn, 0, diagnostics);
        if (ok == valid && ok == (diagnostics.errors() == 0)) return true;
        std::cerr << "Expected " << (valid ? "valid" : "invalid") << " stack. " << message.str();
        return false;
    };
    if (!check(true)) return 1;
    body.edge_programs.push_back({body.id, {push}});
    if (!check(false)) return 2;
    body.edge_programs.pop_back();
    body.instructions = {call};
    if (!check(false)) return 3;
    body.instructions = {pop, pop};
    if (!check(false)) return 4;
    body.instructions.assign(8, push);
    if (!check(false)) return 5;
    body.instructions.assign(7, push);
    body.instructions.insert(body.instructions.end(), 7, pop);
    if (!check(true)) return 6;
}
