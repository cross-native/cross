// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_file.hpp"
#include "backend/native/register_verifier.hpp"
#include "backend/native/register_allocation.hpp"
#include "model/model.hpp"
#include "target/aarch64/machine.hpp"
#include "target/subtarget.hpp"
#include <sstream>

#include <iostream>

using namespace cross;
namespace {
auto reg(unsigned id) { return machine::Register::virtual_register({id}, machine::i64); }
auto phys(unsigned id) { return machine::Register::physical_register({id}, machine::i64); }
auto is_phi = [](const machine::Instruction& i) { return i.opcode.value == 1; };
bool expect(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
bool liveness_test() {
    machine::Function f;
    f.virtual_registers.assign(5, machine::i64);
    f.virtual_register_assignments.resize(5);
    f.blocks.resize(4);
    for (unsigned i = 0; i < 4; ++i) f.blocks[i].id = {i * 10};
    f.blocks[0].successors = {{10}, {20}};
    f.blocks[1].successors = {{30}};
    f.blocks[2].successors = {{30}};
    f.blocks[3].successors = {{30}};
    machine::Instruction phi;
    phi.opcode = 1;
    phi.defs = {reg(2)};
    phi.uses = {reg(0), reg(1), reg(3)};
    phi.operands = {machine::BlockOperand{{10}}, machine::RegisterOperand{reg(0)},
                    machine::BlockOperand{{20}}, machine::RegisterOperand{reg(1)},
                    machine::BlockOperand{{30}}, machine::RegisterOperand{reg(3)}};
    machine::Instruction step;
    step.opcode = 2;
    step.defs = {reg(3)};
    step.uses = {reg(2), reg(4)};
    f.blocks[3].instructions = {phi, step};
    auto live = native::virtual_liveness(f, is_phi);
    bool ok = expect(live.blocks[1].out.contains(0) && !live.blocks[1].out.contains(1), "left PHI edge");
    ok &= expect(live.blocks[2].out.contains(1) && !live.blocks[2].out.contains(0), "right PHI edge");
    ok &= expect(live.blocks[3].out.contains(3) && live.blocks[3].in.contains(4) &&
                 !live.blocks[3].in.contains(2), "loop and PHI definition");
    step.defs = {phys(2)};
    step.uses = {phys(1)};
    f.blocks[0].instructions = {step};
    f.blocks[1].instructions = {step};
    auto units = native::unit_liveness(f, 8, is_phi);
    ok &= expect(units.blocks[0].in.contains(1) && !units.blocks[0].in.contains(2), "physical liveness");
    native::DenseSet bits(130), other(130);
    bits.insert(0); bits.insert(64); bits.insert(129); other.insert(64);
    bits.subtract(other);
    ok &= expect(bits.count() == 2 && bits.contains(129) && !bits.intersects(other), "dense bitset word boundaries");
    return ok;
}
bool register_file_test() {
    const auto* target = target_for_triple("aarch64-none-elf");
    const auto* abi = model_registry().find_abi("aarch64", "aapcs64", "aarch64-none-elf");
    if (!target || !abi) return expect(false, "shipped register model");
    CompilerOptions options;
    options.fixed_registers = {"w18"};
    auto identity = [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
        if (auto id = aarch64::physical_register(name)) return machine::PhysicalRegisterId{*id};
        return std::nullopt;
    };
    auto file = native::build_register_file(*target, options, *abi, identity);
    auto preservation = native::call_preservation(file, *target, *abi, false, identity);
    bool ok = expect(file.reserved.contains(18) && file.reserved.contains(29), "alias and compiler reservations");
    ok &= expect(preservation.preserved_bits[40] == 64 &&
                 preservation.preserves({40}, 64) && !preservation.preserves({40}, 128), "d8 has an eight-byte preserved view");
    auto narrow = *abi;
    narrow.banks.front().register_bits = 32;
    narrow.reserved_registers = {"x9"};
    file = native::build_register_file(*target, options, narrow, identity);
    preservation = native::call_preservation(file, *target, narrow, false, identity);
    ok &= expect(file.reserved.contains(9) && preservation.preserved_bits[19] == 32, "ABI reservations and narrow GPR save view");
    const machine::PhysicalRegisterId frame[] = {{29}};
    file = native::build_register_file(*target, options, *abi, identity, frame);
    ok &= expect(file.available({29}) && !file.available({18}), "a frameless function can release its frame register");
    options.fixed_registers.push_back("w29");
    file = native::build_register_file(*target, options, *abi, identity, frame);
    ok &= expect(!file.available({29}), "an option reservation holds across a released register's aliases");
    narrow.reserved_registers.push_back("x29");
    options.fixed_registers.pop_back();
    file = native::build_register_file(*target, options, narrow, identity, frame);
    ok &= expect(!file.available({29}), "an ABI reservation holds across a released register's aliases");
    return ok;
}
bool pair_candidate_test() {
    native::RegisterFile file;
    file.units = {{{0}, 32, "floating"}, {{1}, 32, "floating"}, {{2}, 32, "floating"}};
    file.reserved = native::DenseSet(3);
    file.classes = {{{{0, 2}}}, {{{1}, {2}}}};
    file.class_rules = {{machine::VirtualRegisterClass::Floating, 64, 64, 0},
                        {machine::VirtualRegisterClass::Floating, 32, 32, 1}};
    native::CallPreservation preserved{{32, 32, 32}};
    bool ok = expect(preserved.preserves({0, 2}, 64), "FR=0 pair preserves two words");
    preserved.preserved_bits[1] = 0;
    ok &= expect(!preserved.preserves({0, 2}, 64), "odd-half call clobber splits a double");
    file.reserved.insert(1);
    ok &= expect(!file.available({0, 2}), "reserved odd half excludes its pair");
    file.reserved.erase(1);
    ok &= expect(file.overlaps({0, 2}, {1}) && !file.overlaps({0, 2}, {2}),
                 "pair storage overlaps either half");
    machine::Function f;
    f.virtual_registers = {machine::i64, machine::i32};
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Floating);
    f.blocks.resize(1);
    machine::Instruction def, use;
    def.opcode = 2; def.defs = {reg(0)};
    use.opcode = 2; use.defs = {reg(1)}; use.defs[0].mode = machine::i32;
    machine::Instruction consume;
    consume.opcode = 2; consume.uses = {reg(0), use.defs[0]};
    f.blocks[0].instructions = {use, def, consume};
    native::AllocationPolicy policy; policy.is_phi = is_phi;
    const auto problem = native::build_allocation_problem(f, file, policy);
    native::CallPreservation own{{0, 0, 0}};
    (void)native::color_registers(f, file, own, policy, problem);
    ok &= expect(f.virtual_register_assignments[0] == machine::PhysicalRegisterId{0} &&
                 f.virtual_register_assignments[1] == machine::PhysicalRegisterId{2},
                 "coloring blocks both units of a pair");
    std::ostringstream errors;
    Diagnostics diagnostics(errors);
    ok &= expect(native::verify_allocation(f, file, own, is_phi, diagnostics),
                 "verify distinct pair and single storage");
    f.virtual_register_assignments[1] = machine::PhysicalRegisterId{1};
    ok &= expect(!native::verify_allocation(f, file, own, is_phi, diagnostics),
                 "verifier rejects an overlapping odd-half assignment");
    return ok;
}
bool verifier_test() {
    native::RegisterFile file;
    file.units = {{{0}, 64, "integer"}, {{1}, 64, "integer"}};
    file.reserved = native::DenseSet(2);
    file.classes = {{{{0}, {1}}}};
    file.class_rules = {{machine::VirtualRegisterClass::Integer, 1, 64, 0}};
    native::CallPreservation own{{0, 0}};
    machine::Function f;
    f.virtual_registers.assign(2, machine::i64);
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments = {machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{1}};
    f.blocks.resize(1);
    machine::Instruction a, b, use;
    a.opcode = 2; a.defs = {reg(0)};
    b.opcode = 2; b.defs = {reg(1)};
    use.opcode = 2; use.uses = {reg(0), reg(1)};
    f.blocks[0].instructions = {a, b, use};
    const auto verify = [&] {
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        return native::verify_allocation(f, file, own, is_phi, diagnostics);
    };
    bool ok = expect(verify(), "valid allocation");
    // A value crosses a long chain laid out opposite to the direction
    // of control flow. Count instruction visits through the PHI predicate.
    {
        auto chain = f;
        constexpr unsigned count = 128;
        chain.blocks.resize(count);
        for (unsigned i = 0; i < count; ++i) {
            auto& block = chain.blocks[i];
            block.id = {i};
            if (i) block.successors = {{i - 1}};
            if (i + 1 < count) block.predecessors = {{i + 1}};
            machine::Instruction nop;
            nop.opcode = 2;
            block.instructions = {nop};
        }
        chain.entry = chain.blocks.back().id;
        chain.blocks.back().instructions = {a};
        chain.blocks.front().instructions = {b, use};
        std::size_t visits = 0;
        const auto classify = [&](const machine::Instruction& i) { ++visits; return is_phi(i); };
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        ok &= expect(native::verify_allocation(chain, file, own, classify, diagnostics),
                     "verify a reverse chain");
        ok &= expect(visits < 32 * count, "avoid rescanning stable blocks in a reverse chain");
        chain.blocks[count / 2].instructions[0].clobbers = {phys(0)};
        ok &= expect(!native::verify_allocation(chain, file, own, is_phi, diagnostics),
                     "reject a clobber in the middle of a reverse chain");
    }
    // Each handler can dispatch to any other handler. Edge count grows
    // quadratically, but checking the instructions for PHIs should not.
    {
        auto dispatch = f;
        constexpr unsigned count = 64;
        dispatch.blocks.resize(count + 1);
        dispatch.entry = {0};
        for (unsigned i = 0; i <= count; ++i) {
            auto& block = dispatch.blocks[i];
            block.id = {i};
            if (i) block.instructions = {use};
            for (unsigned j = 1; j <= count; ++j) {
                block.successors.push_back({j});
                dispatch.blocks[j].predecessors.push_back({i});
            }
        }
        std::size_t visits = 0;
        const auto classify = [&](const machine::Instruction& i) { ++visits; return is_phi(i); };
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        ok &= expect(native::verify_allocation(dispatch, file, own, classify, diagnostics),
                     "verify indirect dispatch with live inputs");
        ok &= expect(visits < 32 * count, "avoid rescanning handlers for PHIs on every edge");
        dispatch.blocks.back().instructions.front().clobbers = {phys(0)};
        ok &= expect(!native::verify_allocation(dispatch, file, own, is_phi, diagnostics),
                     "reject a clobber live through the dispatch");
    }
    f.virtual_register_assignments[1] = machine::PhysicalRegisterId{0};
    ok &= expect(!verify(), "reject overlapping live assignments");
    f.virtual_register_assignments[1] = machine::PhysicalRegisterId{1};
    file.reserved.insert(1);
    ok &= expect(!verify(), "reject reserved assignment");
    file.reserved.erase(1);
    b.clobbers = {phys(0)};
    f.blocks[0].instructions[1] = b;
    ok &= expect(!verify(), "reject a clobber of a live value");
    b.clobbers.clear();
    b.kind = machine::InstructionKind::Call;
    b.clobbers = {phys(0)};
    f.blocks[0].instructions[1] = b;
    ok &= expect(!verify(), "reject unsplit call crossing");
    f.blocks[0].instructions[1].live_across_call = {reg(0)};
    ok &= expect(!verify(), "reject call split without materialized home accesses");
    return ok;
}
native::RegisterFile tiny_file(unsigned colors) {
    native::RegisterFile file;
    native::RegisterClass cls;
    for (unsigned i = 0; i < colors; ++i) {
        file.units.push_back({{i}, 64, "integer"});
        cls.order.push_back({static_cast<std::uint16_t>(i)});
    }
    file.classes.push_back(cls);
    file.class_rules = {{machine::VirtualRegisterClass::Integer, 1, 64, 0}};
    file.reserved = native::DenseSet(colors);
    return file;
}
bool phi_value_test() {
    const auto file = tiny_file(2);
    machine::Function f;
    f.virtual_registers.assign(3, machine::i64);
    f.virtual_register_classes.assign(3, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments = {machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{0},
                                      machine::PhysicalRegisterId{1}};
    f.blocks.resize(2);
    f.blocks[0].successors = {{1}};
    f.blocks[1].id = {1};
    f.blocks[1].predecessors = {{0}, {1}};
    f.blocks[1].successors = {{1}};
    machine::Instruction initial, other, phi, use;
    initial.defs = {reg(0)};
    other.defs = {reg(2)};
    f.blocks[0].instructions = {initial, other};
    phi.opcode = 1;
    phi.defs = {reg(1)};
    phi.uses = {reg(0), reg(1)};
    phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)},
                    machine::BlockOperand{{1}}, machine::RegisterOperand{reg(1)}};
    use.uses = {reg(0), reg(1)};
    f.blocks[1].instructions = {phi, use};
    const auto verify = [&] {
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        return native::verify_allocation(f, file, {{0, 0}}, is_phi, diagnostics);
    };
    bool ok = expect(verify(), "a self-edge carries the same value through a PHI");
    auto& merge = f.blocks[1].instructions.front();
    merge.uses.back() = reg(2);
    merge.operands.back() = machine::RegisterOperand{reg(2)};
    ok &= expect(!verify(), "a different backedge value interferes with the live input");
    return ok;
}
bool dead_phi_test() {
    // An unread PHI before a live one is still written on the edge.
    const auto file = tiny_file(3);
    machine::Function f;
    f.virtual_registers.assign(4, machine::i64);
    f.virtual_register_classes.assign(4, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.resize(4);
    f.blocks.resize(2);
    f.blocks[0].successors = {{1}};
    f.blocks[1].id = {1};
    f.blocks[1].predecessors = {{0}};
    machine::Instruction first, second, dead, live, use;
    first.opcode = 2; first.defs = {reg(0)};
    second.opcode = 2; second.defs = {reg(1)};
    f.blocks[0].instructions = {first, second};
    dead.opcode = 1; dead.defs = {reg(2)}; dead.uses = {reg(0)};
    dead.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)}};
    live = dead; live.defs = {reg(3)}; live.uses = {reg(1)};
    live.operands.back() = machine::RegisterOperand{reg(1)};
    use.opcode = 2; use.uses = {reg(3)};
    f.blocks[1].instructions = {dead, live, use};
    native::AllocationPolicy policy; policy.is_phi = is_phi;
    const auto problem = native::build_allocation_problem(f, file, policy);
    const auto& neighbors = problem.values[2].neighbors;
    return expect(std::ranges::find(neighbors, 3U) != neighbors.end(), "PHI results of one block interfere");
}
machine::Function pressure_function(unsigned width, bool call) {
    machine::Function f;
    f.entry = {0}; f.symbol = "pressure"; f.abi = {0}; f.layout = {{0}};
    f.virtual_registers.assign(width * 2 - 1, machine::i64);
    f.virtual_register_classes.assign(f.virtual_registers.size(), machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.resize(f.virtual_registers.size());
    f.rematerialized_immediates.resize(f.virtual_registers.size());
    f.blocks.resize(1); f.blocks[0].id = {0};
    for (unsigned id = 0; id < width; ++id) {
        machine::Instruction constant;
        constant.opcode = 2; constant.defs = {reg(id)};
        constant.operands = {machine::ImmediateOperand{id + 1, 0, machine::i64, false}};
        f.blocks[0].instructions.push_back(constant);
    }
    if (call) {
        machine::Instruction boundary;
        boundary.kind = machine::InstructionKind::Call;
        boundary.operands = {machine::SymbolOperand{"callee", 0, true, std::nullopt, std::nullopt, std::nullopt}};
        boundary.clobbers = {phys(0), phys(1)};
        boundary.has_side_effects = true;
        f.blocks[0].instructions.push_back(boundary);
    }
    auto previous = reg(0);
    for (unsigned id = 1; id < width; ++id) {
        machine::Instruction add;
        add.opcode = 3; add.defs = {reg(width + id - 1)};
        add.uses = {previous, reg(id)};
        add.operands = {machine::RegisterOperand{previous}, machine::RegisterOperand{reg(id)}};
        f.blocks[0].instructions.push_back(add);
        previous = add.defs.front();
    }
    machine::Instruction ret;
    ret.kind = machine::InstructionKind::Return; ret.uses = {previous};
    f.blocks[0].instructions.push_back(ret);
    return f;
}
bool allocation_test() {
    auto file = tiny_file(3);
    native::CallPreservation own{{0, 0, 64}};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.call_split = [](const native::CallSplitCosts&) { return true; };
    std::ostringstream errors;
    Diagnostics diagnostics(errors);
    // A conditional directly reaches a PHI on the likely arm.
    auto diamond = pressure_function(1, false);
    diamond.blocks.resize(3);
    diamond.layout = {{0}, {1}, {2}};
    auto& entry = diamond.blocks[0];
    entry.successors = {{1}, {2}};
    entry.prediction = BranchPrediction{1, 2, branch_certain / 10};
    auto& cond = entry.instructions.back();
    cond.kind = machine::InstructionKind::ConditionalBranch;
    cond.operands = {machine::BlockOperand{{1}}, machine::BlockOperand{{2}}};
    auto& arm = diamond.blocks[1];
    arm.id = {1};
    arm.predecessors = {{0}};
    arm.successors = {{2}};
    machine::Instruction jump;
    jump.kind = machine::InstructionKind::Branch;
    jump.operands = {machine::BlockOperand{{2}}};
    arm.instructions = {jump};
    auto& join = diamond.blocks[2];
    join.id = {2};
    join.predecessors = {{0}, {1}};
    diamond.virtual_registers.push_back(machine::i64);
    diamond.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
    diamond.virtual_register_assignments.resize(2);
    diamond.rematerialized_immediates.resize(2);
    machine::Instruction phi, ret;
    phi.opcode = 1;
    phi.defs = {reg(1)};
    phi.uses = {reg(0), reg(0)};
    phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)},
                    machine::BlockOperand{{1}}, machine::RegisterOperand{reg(0)}};
    ret.kind = machine::InstructionKind::Return;
    ret.uses = {reg(1)};
    join.instructions = {phi, ret};
    const auto result = native::allocate_registers(diamond, file, own, policy, diagnostics);
    if (!expect(result.valid && diamond.blocks.size() == 4 && diamond.blocks[0].prediction &&
                diamond.blocks[0].prediction->falsity == 3 &&
                diamond.blocks[0].prediction->taken == branch_certain / 10,
                "PHI edge splitting retains the branch prediction")) return false;
    auto f = pressure_function(8, true);
    const auto allocation = native::allocate_registers(f, file, own, policy, diagnostics);
    bool ok = expect(allocation.valid && f.virtual_registers.size() > 15 &&
                     !f.stack_slots.empty(), "explicit high-pressure spilling");
    ok &= expect(native::verify_allocation(f, file, own, is_phi, diagnostics), "verify pressure and call splits");
    ok &= expect(f.callee_saved_registers.size() == 1 && std::any_of(f.stack_slots.begin(), f.stack_slots.end(),
                 [](const auto& slot) { return slot.saved_register && slot.saved_register->id == 2 && slot.size == 8; }),
                 "preserved colors acquire eight-byte saves");
    auto narrow = pressure_function(8, true);
    const native::CallPreservation narrow_own{{0, 0, 32}};
    const auto narrow_result = native::allocate_registers(narrow, file, narrow_own, policy, diagnostics);
    ok &= expect(narrow_result.valid && std::any_of(narrow.stack_slots.begin(), narrow.stack_slots.end(),
                 [](const auto& slot) { return slot.saved_register && slot.saved_register->mode.bits == 32 && slot.size == 4; }),
                 "narrow preserved GPR views save four bytes");
    bool split = false;
    for (const auto& instruction : f.blocks[0].instructions) split |= !instruction.live_across_call.empty();
    ok &= expect(split, "volatile colors live across calls are split");
    auto missing_reload = f;
    for (auto& block : missing_reload.blocks) {
        for (std::size_t point = 0; point < block.instructions.size(); ++point) {
            if (!block.instructions[point].live_across_call.empty()) {
                block.instructions.erase(std::next(block.instructions.begin(), static_cast<std::ptrdiff_t>(point + 1)));
                break;
            }
        }
    }
    ok &= expect(!native::verify_allocation(missing_reload, file, own, is_phi, diagnostics),
                 "reject call-split metadata without its reload");
    f = pressure_function(3, false);
    policy.enabled = false;
    policy.is_rematerializable = [](const auto& instruction) { return instruction.opcode.value == 2; };
    const auto remat = native::allocate_registers(f, file, own, policy, diagnostics);
    ok &= expect(remat.valid && std::count_if(f.blocks[0].instructions.begin(), f.blocks[0].instructions.end(),
        [](const auto& instruction) { return instruction.opcode.value == 2; }) == 3, "O0 rematerializes pure definitions at uses");
    ok &= expect(native::verify_allocation(f, file, own, is_phi, diagnostics), "verify explicit O0 ranges");
    if (!ok) std::cerr << errors.str();
    return ok;
}
bool constraint_test() {
    auto file = tiny_file(3);
    native::CallPreservation own{{0, 0, 0}};
    native::AllocationPolicy policy; policy.is_phi = is_phi;
    auto f = pressure_function(2, false);
    using C = machine::OperandConstraint;
    bool ok = true;
    native::AllocationProblem problem;
    std::size_t result;
    f = pressure_function(2, false);
    file.subsets = {native::DenseSet(3)}; file.subsets[0].insert(2);
    f.blocks[0].instructions[2].constraints = {{C::Role::Def, 0, C::Kind::Subset, 0, {}},
                                            {C::Role::Def, 0, C::Kind::Early, 0, {}}};
    for (auto priority : {native::AllocationPriority::Weight, native::AllocationPriority::Degree}) {
        policy.priority = priority;
        f.virtual_register_assignments.assign(3, std::nullopt);
        problem = native::build_allocation_problem(f, file, policy);
        result = native::color_registers(f, file, own, policy, problem);
        ok &= expect(!result && f.virtual_register_assignments[2] == machine::PhysicalRegisterId{2} &&
                      f.virtual_register_assignments[0] != f.virtual_register_assignments[2] &&
                      f.virtual_register_assignments[1] != f.virtual_register_assignments[2], "subset and early definition");
        f.virtual_register_assignments.assign(3, std::nullopt);
        f.blocks[0].instructions[0].constraints = {{C::Role::Def, 0, C::Kind::Fixed, 0, {1}}};
        problem = native::build_allocation_problem(f, file, policy);
        result = native::color_registers(f, file, own, policy, problem);
        ok &= expect(!result && f.virtual_register_assignments[0] == machine::PhysicalRegisterId{1}, "fixed definition in either priority");
    }
    const auto structural = [](const auto& function) {
        std::ostringstream errors; Diagnostics diagnostics(errors);
        return machine::verify(function, diagnostics);
    };
    f = pressure_function(2, false);
    ok &= expect(structural(f), "structural fixture is valid");
    f.blocks[0].instructions[2].constraints = {{C::Role::Def, 1, C::Kind::Early, 0, {}}};
    ok &= expect(!structural(f), "reject constraint index beyond definitions");
    f.blocks[0].instructions[2].constraints = {{C::Role::Use, 0, C::Kind::Early, 0, {}}};
    ok &= expect(!structural(f), "reject early input constraint");
    f.blocks[0].instructions[2].constraints = {{C::Role::Def, 0, C::Kind::Fixed, 0, {0}},
                                             {C::Role::Def, 0, C::Kind::Fixed, 0, {1}}};
    ok &= expect(!structural(f), "reject contradictory fixed operands");
    return ok;
}

bool degree_eviction_test() {
    const auto file = tiny_file(1);
    auto f = pressure_function(2, false);
    native::AllocationPolicy policy; policy.is_phi = is_phi;
    policy.priority = native::AllocationPriority::Degree; policy.evict = true;
    auto problem = native::build_allocation_problem(f, file, policy, {}, {true, false, false});
    problem.values[0].weight = 1; problem.values[1].weight = 10;
    (void)native::color_registers(f, file, {{0}}, policy, problem);
    bool ok = expect(f.virtual_register_assignments[0] == machine::PhysicalRegisterId{0} &&
                     !f.virtual_register_assignments[1], "degree eviction retains an unspillable neighbor");
    auto subset_file = tiny_file(2);
    subset_file.subsets = {native::DenseSet(2)}; subset_file.subsets[0].insert(1);
    f = pressure_function(2, false);
    using C = machine::OperandConstraint;
    f.blocks[0].instructions[2].constraints = {{C::Role::Def, 0, C::Kind::Subset, 0, {}}};
    problem = native::build_allocation_problem(f, subset_file, policy);
    problem.values[0].backedges = {2};
    (void)native::color_registers(f, subset_file, {{0, 0}}, policy, problem);
    ok &= expect(f.virtual_register_assignments[2] == machine::PhysicalRegisterId{1},
                 "a backedge partner must use its own constrained candidates");
    return ok;
}

bool selection_inputs_test() {
    bool ok = true;
    for (auto priority : {native::AllocationPriority::Weight, native::AllocationPriority::Degree}) {
        const auto file = tiny_file(3);
        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.priority = priority;
        policy.ranked_endpoints = [](std::uint32_t id) -> std::vector<native::RankedEndpoint> {
            if (id == 1) return {{0, 1}, {1, 4}};
            if (id == 0) return {{1, 3}, {2, 2}};
            return {};
        };
        policy.destructive = [](const auto& instruction) -> std::vector<machine::OperandTie> {
            return instruction.opcode.value == 3 ? std::vector<machine::OperandTie>{{0, 1}}
                                                  : std::vector<machine::OperandTie>{};
        };
        auto f = pressure_function(2, false);
        const native::CallPreservation own{{0, 0, 0}};
        const auto color = [&] {
            f.virtual_register_assignments.assign(f.virtual_registers.size(), std::nullopt);
            const auto problem = native::build_allocation_problem(f, file, policy);
            return native::color_registers(f, file, own, policy, problem);
        };
        ok &= expect(!color() && f.virtual_register_assignments[1] == machine::PhysicalRegisterId{1} &&
                     f.virtual_register_assignments[0] == machine::PhysicalRegisterId{2},
                     "the stronger ABI preference wins and the other value takes its next endpoint");
        ok &= expect(f.virtual_register_assignments[2] == f.virtual_register_assignments[1],
                     "a destructive result shares the dying operand's color");
        machine::Instruction later;
        later.opcode = 4; later.uses = {reg(1)};
        auto& code = f.blocks.front().instructions;
        code.insert(code.end() - 1, later);
        ok &= expect(!color() && f.virtual_register_assignments[2] != f.virtual_register_assignments[1],
                     "a destructive affinity respects interference with a surviving operand");

    }
    return ok;
}
bool edge_program_cost_test() {
    const auto file = tiny_file(3);
    machine::Function function;
    function.virtual_registers = {machine::i64};
    native::AllocationProblem problem;
    problem.values.resize(1);
    problem.values[0].active = true;
    problem.values[0].forbidden = native::DenseSet(3);
    problem.values[0].candidates = {{2}, {1}};
    problem.copies = {{{{std::nullopt, 0}, {0, 0}, 64},
                       {{std::nullopt, 1}, {std::nullopt, 0}, 64}}};
    problem.copies_of = {{0}};
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    const auto color = [&](bool exchange) {
        function.virtual_register_assignments.clear();
        policy.parallel_exchange_cost = [=](unsigned bits, std::uint32_t) { return exchange && bits == 64 ? 1U : 0U; };
        (void)native::color_registers(function, file, {{0, 0, 0}}, policy, problem);
        return function.virtual_register_assignments.front();
    };
    bool ok = expect(color(true) == machine::PhysicalRegisterId{1}, "one exchange beats two ordinary copies") &&
              expect(color(false) == machine::PhysicalRegisterId{2}, "a scratch cycle costs an extra move");
    problem.copies = {{{{std::nullopt, 1}, {0, 0}, 64}},
                      {{{std::nullopt, 2}, {0, 0}, 64}}};
    problem.copies_of = {{0, 1}};
    problem.copy_edges = {{1, false}, {16, false}};
    ok &= expect(color(true) == machine::PhysicalRegisterId{2}, "coalesce the hotter incoming copy");
    problem.copy_edges = {{1, true}, {1, false}};
    ok &= expect(color(true) == machine::PhysicalRegisterId{1}, "avoid a new jump on the critical edge");
    policy.copy_move_bytes = [](std::uint32_t) { return 3U; };
    policy.price_register_saves = true;
    policy.save_cost = [](const native::DenseSet&, std::uint16_t unit) { return unit == 1 ? 5U : 1U; };
    function.virtual_register_assignments.clear();
    (void)native::color_registers(function, file, {{0, 64, 64}}, policy, problem);
    ok &= expect(function.virtual_register_assignments.front() == machine::PhysicalRegisterId{2},
                 "a costly save loses to static edge bytes");
    return ok;
}

bool common_copy_color_test() {
    const auto file = tiny_file(3);
    machine::Function function;
    function.virtual_registers.assign(3, machine::i64);
    function.blocks.resize(1);
    auto& copy = function.blocks[0].instructions.emplace_back();
    copy.kind = machine::InstructionKind::Copy;
    copy.defs = {reg(1)};
    copy.uses = {reg(0)};
    native::AllocationProblem problem;
    problem.values.resize(3);
    for (auto& value : problem.values) {
        value.active = true;
        value.forbidden = native::DenseSet(3);
    }
    problem.values[0].candidates = {{0}, {2}};
    problem.values[1].candidates = {{1}, {2}};
    problem.values[2].candidates = {{2}};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.coalesce_colored_copies = true;
    const auto common = [&](unsigned preserved) {
        (void)native::color_registers(function, file, {{0, 0, static_cast<std::uint16_t>(preserved)}},
                                      policy, problem);
        return function.virtual_register_assignments[0] == function.virtual_register_assignments[1];
    };
    bool ok = expect(common(0), "two copy ranges share an existing third register");
    ok &= expect(!common(64), "a new common color must be volatile");
    problem.values[2].active = false;
    ok &= expect(!common(0), "a common color must already occur in the function");
    problem.values[2].active = true;
    problem.values[0].neighbors = {1};
    problem.values[1].neighbors = {0};
    ok &= expect(!common(0), "interfering ranges cannot move together");
    return ok;
}

bool overwritten_input_test() {
    using machine::PhysicalRegisterId;
    const auto file = tiny_file(3);
    machine::Function function;
    function.virtual_registers.assign(3, machine::i64);
    function.blocks.resize(1);
    auto& update = function.blocks[0].instructions.emplace_back();
    update.defs = {reg(1)};
    update.uses = {reg(0), reg(2)};
    native::AllocationProblem problem;
    problem.values.resize(3);
    for (auto& value : problem.values) {
        value.active = true;
        value.candidates = {{0}, {1}, {2}};
        value.forbidden = native::DenseSet(3);
    }
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.destructive = [](const machine::Instruction&) { return std::vector<machine::OperandTie>{{0, 0}}; };
    const auto shared = [&](std::optional<PhysicalRegisterId> other) {
        function.virtual_register_assignments = {PhysicalRegisterId{0}, PhysicalRegisterId{1}, other};
        native::recolor_copies(function, file, {{0, 0, 0}}, policy, problem, {});
        return function.virtual_register_assignments[0] == function.virtual_register_assignments[1];
    };
    bool ok = expect(shared(PhysicalRegisterId{2}), "a result takes the register of the input it overwrites");
    auto& effect = problem.home_effects.emplace_back();
    effect.triggers = {{2}};
    effect.units = native::DenseSet(3);
    for (const unsigned id : {0U, 1U}) {
        effect.units.insert(id);
        effect.affected.insert(id);
    }
    ok &= expect(shared(PhysicalRegisterId{2}), "an operand in a register needs no scratch register");
    ok &= expect(!shared(std::nullopt), "a recolored range stays out of the scratch registers");
    problem.home_effects.clear();
    problem.values[0].neighbors = {1};
    problem.values[1].neighbors = {0};
    ok &= expect(!shared(PhysicalRegisterId{2}), "an input that is read again keeps its register");
    return ok;
}

bool exchanged_color_test() {
    using machine::PhysicalRegisterId;
    enum Range { result, input, holder, blocker, count };
    const auto file = tiny_file(2);
    machine::Function function;
    function.virtual_registers.assign(count, machine::i64);
    function.blocks.resize(1);
    auto& copy = function.blocks[0].instructions.emplace_back();
    copy.kind = machine::InstructionKind::Copy;
    copy.defs = {reg(result)};
    copy.uses = {reg(input)};
    native::AllocationProblem problem;
    problem.values.resize(count);
    for (auto& value : problem.values) {
        value.active = true;
        value.candidates = {{0}, {1}};
        value.forbidden = native::DenseSet(2);
    }
    const auto interfere = [&](unsigned a, unsigned b) {
        problem.values[a].neighbors.push_back(b);
        problem.values[b].neighbors.push_back(a);
    };
    interfere(input, holder);
    interfere(result, blocker);
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    const auto exchanged = [&] {
        const PhysicalRegisterId a{0}, b{1};
        function.virtual_register_assignments = {a, b, a, b};
        native::recolor_copies(function, file, {{0, 0}}, policy, problem, {});
        const auto& now = function.virtual_register_assignments;
        return now[result] == a && now[input] == a && now[holder] == b && now[blocker] == b;
    };
    bool ok = expect(exchanged(), "a web gives up the color that joins two others");
    // Its new color does not survive a call that the old one does.
    problem.calls = {{0, 0, {{64, 0}}}};
    problem.values[holder].calls = {0};
    ok &= expect(!exchanged(), "an exchange must not save another value around a call");
    problem.values[input].calls = {0};
    ok &= expect(exchanged(), "either of two values can be the one saved around a call");
    problem.values[holder].forbidden.insert(1);
    ok &= expect(!exchanged(), "an exchange respects the constraints of the third web");
    return ok;
}

bool endpoint_backedge_test() {
    enum Range { result, initial, update, induction, accumulator, count };
    const auto file = tiny_file(2);
    machine::Function function;
    function.virtual_registers.assign(count, machine::i64);
    native::AllocationProblem problem;
    auto& values = problem.values;
    values.resize(count);
    problem.copies_of.resize(count);
    for (auto& value : values) {
        value.active = true;
        value.forbidden = native::DenseSet(2);
        value.candidates = {{0}, {1}};
    }
    values[result].ranked_endpoints = {{0, 2, true}};
    values[result].affinities = {initial, update};
    values[initial].affinities = {result, induction, accumulator};
    values[initial].neighbors = {update};
    values[update].affinities = {result, accumulator};
    values[update].backedges = {accumulator};
    values[update].neighbors = {initial};
    values[induction].affinities = {initial};
    values[induction].neighbors = {accumulator};
    values[accumulator].affinities = {initial, update};
    values[accumulator].backedges = {update};
    values[accumulator].neighbors = {induction};
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    return expect(!native::color_registers(function, file, {{0, 0}}, policy, problem) &&
                  function.virtual_register_assignments[accumulator] == machine::PhysicalRegisterId{0} &&
                  function.virtual_register_assignments[induction] == machine::PhysicalRegisterId{1} &&
                  function.virtual_register_assignments[initial] == machine::PhysicalRegisterId{1},
                  "endpoint reservation coalesces the backedge ahead of forward copies");
}

bool shared_save_cost_test() {
    const auto file = tiny_file(1);
    machine::Function function;
    function.virtual_registers.assign(2, machine::i64);
    native::AllocationProblem problem;
    problem.values.resize(2);
    problem.copies_of.resize(2);
    for (auto& value : problem.values) {
        value.active = true;
        value.candidates = {{0}};
        value.forbidden = native::DenseSet(1);
        value.fresh_save_budget = 5;
    }
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    policy.price_register_saves = true;
    policy.amortize_register_saves = true;
    policy.save_cost = [](const native::DenseSet&, std::uint16_t) { return 9U; };
    bool ok = expect(!native::color_registers(function, file, {{64}}, policy, problem),
                     "two disjoint ranges pay for one save");
    problem.values[1].active = false;
    function.virtual_register_assignments.clear();
    ok &= expect(native::color_registers(function, file, {{64}}, policy, problem) == 1,
                 "one range cannot pay for the same save");
    policy.save_benefit = [](const auto& colors, std::uint16_t unit, std::uint64_t bytes) {
        return colors[0] == machine::PhysicalRegisterId{unit} ? bytes + 4 : bytes;
    };
    function.virtual_register_assignments.clear();
    ok &= expect(!native::color_registers(function, file, {{64}}, policy, problem),
                 "staging activated by withdrawal can pay for a save");
    return ok;
}

bool spill_priority_test() {
    const auto file = tiny_file(1);
    auto function = pressure_function(2, false);
    auto& entry = function.blocks.front();
    entry.successors = {{1}};
    machine::Instruction cold;
    cold.opcode = 4;
    cold.uses = {reg(0)};
    entry.instructions.resize(2);
    entry.instructions.insert(entry.instructions.end(), 3, cold);
    machine::Block loop;
    loop.id = {1};
    loop.predecessors = {{0}, {1}};
    loop.successors = {{1}};
    machine::Instruction address;
    address.opcode = 5;
    address.uses = {reg(1)};
    loop.instructions = {address};
    function.blocks.push_back(std::move(loop));
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    policy.is_phi = is_phi;
    const auto color = [&](bool weight) {
        function.virtual_register_assignments.clear();
        policy.prioritize_spill_cost = weight;
        const auto problem = native::build_allocation_problem(function, file, policy);
        (void)native::color_registers(function, file, {{0}}, policy, problem);
        return function.virtual_register_assignments[1].has_value();
    };
    return expect(!color(false) && color(true), "a hot register-required use outweighs more cold uses");
}

bool loop_split_test() {
    const auto file = tiny_file(2);
    auto function = pressure_function(3, true);
    function.layout = {{0}, {1}, {2}};
    function.blocks.resize(3);
    auto& entry = function.blocks[0];
    auto& loop = function.blocks[1];
    auto& exit = function.blocks[2];
    entry.successors = {{1}};
    loop.id = {1};
    loop.predecessors = {{0}, {1}};
    loop.successors = {{1}, {2}};
    exit.id = {2};
    exit.predecessors = {{1}};
    machine::Instruction load;
    load.opcode = 5;
    load.may_load = true;
    load.uses = {reg(2)};
    loop.instructions = {load, entry.instructions[3]};
    exit.instructions.assign(entry.instructions.begin() + 4, entry.instructions.end());
    entry.instructions.resize(3);

    // Both registers are clobbered on every iteration. The two cold
    // inputs are only read after the loop. The address is used in it.
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.priority = native::AllocationPriority::Degree;
    policy.prioritize_spill_cost = true;
    policy.split_cost = [](std::uint32_t, native::RegisterCandidate) { return 32; };
    auto problem = native::build_allocation_problem(function, file, policy);
    problem.values[0].ranked_endpoints = {{0, 1}};
    problem.values[1].ranked_endpoints = {{1, 1}};
    (void)native::color_registers(function, file, {{0, 0}}, policy, problem);
    const auto& colors = function.virtual_register_assignments;
    return expect(!colors[0] && !colors[1] && colors[2],
                  "keep cold values in their homes across a repeated call");
}

bool rare_loop_use_test() {
    const auto file = tiny_file(1);
    machine::Function f;
    f.virtual_registers.assign(2, machine::i64);
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Integer);
    f.blocks.resize(6);
    f.entry = {0};
    for (unsigned i = 0; i < f.blocks.size(); ++i) {
        f.blocks[i].id = {i};
        f.layout.push_back({i});
    }
    const auto edge = [&](unsigned a, unsigned b) {
        f.blocks[a].successors.push_back({b});
        f.blocks[b].predecessors.push_back({a});
    };
    edge(0, 1);
    edge(1, 2);
    edge(1, 3);
    edge(2, 4);
    edge(3, 4);
    edge(4, 1);
    edge(4, 5);
    f.blocks[4].prediction = BranchPrediction{1, 5, 7 * branch_certain / 8};
    f.blocks[0].instructions.emplace_back().defs = {reg(0)};
    f.blocks[0].instructions.emplace_back().defs = {reg(1)};
    f.blocks[2].instructions.emplace_back().uses = {reg(0)};
    f.blocks[3].instructions.emplace_back().uses = {reg(1)};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.priority = native::AllocationPriority::Weight;
    policy.price_loop_phi_copies = true;
    for (const unsigned hot : {0U, 1U}) {
        f.virtual_register_assignments.clear();
        f.blocks[1].prediction = BranchPrediction{2 + hot, 3 - hot, 9 * branch_certain / 10, true};
        auto problem = native::build_allocation_problem(f, file, policy);
        (void)native::color_registers(f, file, {{0}}, policy, problem);
        if (!expect(f.virtual_register_assignments[hot] && !f.virtual_register_assignments[1 - hot],
                    "spill the value used only on the unlikely loop arm")) return false;
    }
    return true;
}

bool reload_delay_test() {
    bool ok = true;
    for (unsigned colors : {1U, 2U}) for (bool order : {false, true}) {
        auto f = pressure_function(2, false);
        auto& code = f.blocks.front().instructions;
        auto a = code[0], b = code[1];
        machine::Instruction fixed, one, two, ret;
        fixed.opcode = 2;
        for (unsigned i = 0; i < colors; ++i) fixed.clobbers.push_back(phys(i));
        one.opcode = two.opcode = 3;
        one.uses = {reg(0)};
        two.uses = {reg(1)};
        ret.kind = machine::InstructionKind::Return;
        code = {a, b, fixed, one, two, ret};

        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.price_loop_spills = true;
        policy.schedule_reloads = order;
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        const auto file = tiny_file(colors);
        native::CallPreservation own;
        own.preserved_bits.resize(colors);
        if (!native::allocate_registers(f, file, own, policy, diagnostics).valid)
            return expect(false, "allocate two forced spill reloads");
        const auto& out = f.blocks.front().instructions;
        const auto first = std::ranges::find_if(out, [](const auto& i) { return i.may_load; });
        if (first == out.end() || first + 1 == out.end()) return expect(false, "expected a reload");
        ok &= expect(first[1].may_load == (order && colors == 2),
                     "overlap reloads only if both registers fit");
    }
    return ok;
}

// One path can keep a value in the register that fed its home. The other
// needs every register. At the join the value must come from its home.
bool split_region_test() {
    bool ok = true;
    for (bool call : {false, true}) {
        auto f = pressure_function(1, true);
        const auto code = f.blocks[0].instructions;
        f.layout = {{0}, {1}, {2}, {3}};
        f.blocks.resize(4);
        machine::Instruction branch, read, jump;
        branch.kind = machine::InstructionKind::ConditionalBranch;
        branch.operands = {machine::BlockOperand{{1}}, machine::BlockOperand{{2}}};
        read.opcode = 3;
        read.uses = {reg(0)};
        read.operands = {machine::RegisterOperand{reg(0)}};
        jump.kind = machine::InstructionKind::Branch;
        jump.operands = {machine::BlockOperand{{3}}};
        auto pressure = code[1];
        if (!call) {
            pressure.kind = machine::InstructionKind::Target;
            pressure.opcode = 4;
            pressure.operands.clear();
        }
        f.blocks[0].instructions = {code.front(), branch};
        f.blocks[0].successors = {{1}, {2}};
        for (unsigned b : {1U, 2U}) {
            auto& arm = f.blocks[b];
            arm.id = {b};
            arm.predecessors = {{0}};
            arm.successors = {{3}};
            if (b == 2) arm.instructions.push_back(pressure);
            arm.instructions.push_back(read);
            arm.instructions.push_back(jump);
        }
        f.blocks[3].id = {3};
        f.blocks[3].predecessors = {{1}, {2}};
        f.blocks[3].instructions = {code.back()};
        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.keep_region_reloads = policy.split_reload_regions = true;
        policy.call_split = [](const auto&) { return false; };
        const auto file = tiny_file(2);
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        if (!native::allocate_registers(f, file, {{0, 0}}, policy, diagnostics).valid)
            return expect(false, "allocate the two parts of a spill");
        const auto loads = [&](unsigned b) {
            return std::ranges::count_if(f.blocks[b].instructions, [](const auto& op) {
                return op.spill_value && op.may_load;
            });
        };
        ok &= expect(!loads(0) && !loads(1) && loads(2) == 1 && loads(3) == 1,
                     "only the clobbered arm and the join must reload");
        ok &= expect(native::verify_allocation(f, file, {{0, 0}}, is_phi, diagnostics),
                     "verify the value on both paths");
    }
    // One definition spills locally. The next store instead copies
    // a value defined in the predecessor. Only the local temporary
    // has a live range that can be extended from the store.
    {
        auto f = pressure_function(3, true);
        const auto code = f.blocks.front().instructions;
        machine::Instruction branch, copy;
        branch.kind = machine::InstructionKind::Branch;
        branch.operands = {machine::BlockOperand{{1}}};
        copy.kind = machine::InstructionKind::Copy;
        copy.defs = {reg(2)};
        copy.uses = {reg(0)};
        auto sum = code[4];
        sum.uses = {reg(2), reg(1)};
        sum.operands = {machine::RegisterOperand{reg(2)}, machine::RegisterOperand{reg(1)}};
        auto result = sum;
        result.defs = {reg(4)};
        f.blocks.resize(2);
        f.layout.push_back({1});
        f.blocks[0].instructions = {code[0], branch};
        f.blocks[0].successors = {{1}};
        f.blocks[1].id = {1};
        f.blocks[1].predecessors = {{0}};
        f.blocks[1].instructions = {code[1], copy, sum, code[3], result, code.back()};
        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.keep_region_reloads = policy.split_reload_regions = true;
        policy.call_split = [](const auto&) { return false; };
        const auto file = tiny_file(2);
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        ok &= expect(native::allocate_registers(f, file, {{0, 0}}, policy, diagnostics).valid &&
                     native::verify_allocation(f, file, {{0, 0}}, is_phi, diagnostics),
                     "a spill copy can read a value from a predecessor");
    }
    return ok;
}

bool loop_reload_test() {
    bool ok = true;
    for (bool invariant : {false, true}) for (bool barrier : {false, true}) {
        auto f = pressure_function(2, true);
        const auto call = f.blocks.front().instructions[2];
        const auto value = f.blocks.front().instructions[0];
        f.layout = {{0}, {1}, {2}};
        f.blocks.resize(3);
        auto& entry = f.blocks[0];
        auto& loop = f.blocks[1];
        auto& exit = f.blocks[2];
        entry.successors = {{1}};
        loop.id = {1};
        loop.predecessors = {{0}, {1}};
        loop.successors = {{1}, {2}};
        exit.id = {2};
        exit.predecessors = {{1}};
        machine::Instruction jump, fixed, read, branch, ret;
        jump.kind = machine::InstructionKind::Branch;
        jump.operands = {machine::BlockOperand{{1}}};
        fixed.opcode = 2;
        fixed.clobbers = {phys(0), phys(1)};
        read.opcode = 3;
        read.uses = {reg(0)};
        branch.kind = machine::InstructionKind::ConditionalBranch;
        branch.operands = {machine::BlockOperand{{1}}, machine::BlockOperand{{2}}};
        // Force a spill either before or inside the loop. Only the
        // invariant can be reloaded ahead of a call-free loop.
        entry.instructions = {call};
        auto& definitions = invariant ? entry.instructions : loop.instructions;
        definitions.push_back(value);
        definitions.push_back(fixed);
        entry.instructions.push_back(jump);
        loop.instructions.push_back(read);
        if (barrier) loop.instructions.push_back(call);
        loop.instructions.push_back(read);
        loop.instructions.push_back(branch);
        ret.kind = machine::InstructionKind::Return;
        exit.instructions = {ret};

        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.keep_region_reloads = true;
        policy.price_loop_spills = true;
        policy.call_split = [](const auto&) { return false; };
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        if (!native::allocate_registers(f, tiny_file(2), {{0, 0}}, policy, diagnostics).valid)
            return expect(false, "allocate a short spill in a loop");
        const auto loads = [](const auto& block) {
            return std::ranges::count_if(block.instructions, [](const auto& op) {
                return op.spill_value && op.may_load;
            });
        };
        const bool hoisted = invariant && !barrier;
        ok &= expect(loads(f.blocks[0]) == hoisted, "hoist a reload only from an invariant home");
        ok &= expect(loads(f.blocks[1]) == (barrier ? 2 : !hoisted), "keep reloads across call-free intervals");
    }
    return ok;
}

bool spilled_join_test() {
    bool ok = true;
    for (bool read : {false, true}) {
        auto f = pressure_function(3, true);
        machine::Instruction fixed;
        fixed.opcode = 2;
        fixed.clobbers = {phys(0), phys(1)};
        const auto update = f.blocks[0].instructions[2];
        f.blocks.resize(6);
        for (unsigned i = 1; i < 6; ++i) {
            f.blocks[i].id = {i};
            f.layout.push_back({i});
        }
        const auto branch = [&](unsigned target) {
            machine::Instruction jump;
            jump.kind = machine::InstructionKind::Branch;
            jump.operands = {machine::BlockOperand{{target}}};
            return jump;
        };
        auto& entry = f.blocks.front();
        entry.instructions = {entry.instructions.front(), branch(1)};
        entry.successors = {{1}};
        machine::Instruction header, dispatch, join;
        header.opcode = join.opcode = 1;
        header.defs = {reg(1)};
        header.uses = {reg(0), reg(3)};
        header.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)},
                           machine::BlockOperand{{5}}, machine::RegisterOperand{reg(3)}};
        dispatch.kind = machine::InstructionKind::IndirectBranch;
        f.blocks[1].predecessors = {{0}, {5}};
        f.blocks[1].instructions = {header, fixed, dispatch};
        f.blocks[1].successors = {{2}, {3}, {4}};
        for (unsigned i = 2; i <= 4; ++i) {
            f.blocks[i].predecessors = {{1}};
            f.blocks[i].successors = {{5}};
            if (i == 4) f.blocks[i].instructions.push_back(update);
            f.blocks[i].instructions.push_back(branch(5));
        }
        join.defs = {reg(3)};
        join.uses = {reg(1), reg(1), reg(2)};
        join.operands = {machine::BlockOperand{{2}}, machine::RegisterOperand{reg(1)},
                         machine::BlockOperand{{3}}, machine::RegisterOperand{reg(1)},
                         machine::BlockOperand{{4}}, machine::RegisterOperand{reg(2)}};
        auto& latch = f.blocks[5];
        latch.predecessors = {{2}, {3}, {4}};
        latch.successors = {{1}};
        latch.instructions = {join};
        if (read) {
            machine::Instruction use;
            use.uses = {reg(3)};
            use.opcode = 3;
            latch.instructions.push_back(use);
        }
        latch.instructions.push_back(branch(1));

        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        if (!native::allocate_registers(f, tiny_file(2), {{0, 0}}, policy, diagnostics).valid)
            return expect(false, "allocate dispatch with a spilled header");
        std::optional<unsigned> first, second;
        for (const auto& slot : f.stack_slots) if (slot.spill_for) {
            if (slot.spill_for->value == 1) first = slot.frame_color;
            if (slot.spill_for->value == 3) second = slot.frame_color;
        }
        ok &= expect(first.has_value(), "header spills across the fixed clobbers");
        if (read) ok &= expect(f.virtual_register_assignments[3].has_value(), "keep a join read before the latch");
        else ok &= expect(second == first, "forward unchanged arms through the header home");
    }
    return ok;
}

bool phi_entry_cost_test() {
    const auto file = tiny_file(2);
    auto function = pressure_function(2, true);
    function.layout = {{0}, {1}, {2}};
    function.blocks.resize(3);
    auto& entry = function.blocks[0];
    auto& loop = function.blocks[1];
    auto& exit = function.blocks[2];
    entry.successors = {{1}};
    loop.id = {1};
    loop.predecessors = {{0}, {1}};
    loop.successors = {{1}, {2}};
    exit.id = {2};
    exit.predecessors = {{1}};

    // Two calls precede the loop. Only the initial value crosses them.
    auto call = entry.instructions[2];
    entry.instructions = {entry.instructions[0], call, call};
    machine::Instruction phi, update, branch;
    phi.opcode = 1;
    phi.defs = {reg(1)};
    phi.uses = {reg(0), reg(2)};
    phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)},
                    machine::BlockOperand{{1}}, machine::RegisterOperand{reg(2)}};
    update.defs = {reg(2)};
    update.uses = {reg(1)};
    branch.kind = machine::InstructionKind::IndirectBranch;
    branch.uses = {reg(2)};
    loop.instructions = {phi, update, branch};

    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.dispatch_load_cost = 1;
    policy.priority = native::AllocationPriority::Weight;
    policy.call_split = [](const native::CallSplitCosts& cost) {
        return cost.use_weight + cost.hottest_use >= 2 * cost.call_weight;
    };
    // A hinted loop can run many times but takes its initial input once.
    auto priced = policy;
    priced.price_loop_phi_copies = true;
    priced.dispatch_load_cost = 0;
    loop.prediction = BranchPrediction{1, 2, 9 * branch_certain / 10, true};
    const auto flow = native::build_allocation_problem(function, file, priced);
    const auto& first = flow.values[0];
    if (!expect(first.weight == first.call_weight && first.weight == 2 * first.use_weight &&
                first.weight < flow.values[2].weight, "price the initial PHI input once per entry")) return false;
    loop.prediction.reset();
    const std::uint64_t visits[] = {5, 80, 5};
    priced.prioritize_spill_cost = true;
    const auto paths = native::build_allocation_problem(function, file, priced, {}, {}, visits);
    const auto& input = paths.values[0];
    if (!expect(input.spill_cost == 10 && input.weight == 10 && input.call_weight == 10 &&
                paths.values[2].spill_cost == 240 && paths.values[2].dispatch_priority,
                "use path weights for dispatch state, incoming copies and calls")) return false;
    auto problem = native::build_allocation_problem(function, file, policy);
    const auto& initial = problem.values[0];
    if (!expect(initial.use_weight == 1 && initial.hottest_use == 1 &&
                initial.call_weight == 2 && problem.values[2].use_weight == 32,
                "charge only the back edge at loop depth")) return false;
    if (!expect(initial.weight == 17 && problem.values[2].weight == 48,
                "keep block weights for register priority")) return false;
    (void)native::color_registers(function, file, {{0, 0}}, policy, problem);
    if (!expect(!function.virtual_register_assignments[0] &&
                entry.instructions[1].live_across_call.empty() && entry.instructions[2].live_across_call.empty(),
                "avoid two splits for a single incoming use")) return false;
    policy.dispatch_load_cost = 0;
    problem = native::build_allocation_problem(function, file, policy);
    if (!expect(problem.values[0].use_weight == 16 && problem.values[0].hottest_use == 16,
                "leave non-dispatch split pricing unchanged")) return false;
    policy.dispatch_load_cost = 1;
    policy.priority = native::AllocationPriority::Degree;
    policy.prioritize_spill_cost = true;
    problem = native::build_allocation_problem(function, file, policy);
    return expect(problem.values[0].spill_cost == 17 && problem.values[2].spill_cost == 48,
                  "keep block weights for spill priority");
}

bool dispatch_split_test() {
    const auto file = tiny_file(2);
    auto function = pressure_function(2, true);
    function.layout = {{0}, {1}, {2}};
    function.blocks.resize(3);
    auto& entry = function.blocks[0];
    auto& loop = function.blocks[1];
    auto& exit = function.blocks[2];
    entry.successors = {{1}};
    loop.id = {1};
    loop.predecessors = {{0}, {1}};
    loop.successors = {{1}, {2}};
    exit.id = {2};
    exit.predecessors = {{1}};

    machine::Instruction load;
    load.opcode = 5;
    load.may_load = true;
    load.uses = {reg(0)};
    loop.instructions.assign(3, load);
    load.uses = {reg(1)};
    loop.instructions.push_back(load);
    auto call = entry.instructions[2];
    call.clobbers = {phys(0)};
    loop.instructions.push_back(call);
    machine::Instruction dispatch;
    dispatch.kind = machine::InstructionKind::IndirectBranch;
    dispatch.uses = {reg(0)};
    loop.instructions.push_back(dispatch);
    exit.instructions.assign(entry.instructions.begin() + 3, entry.instructions.end());
    entry.instructions.resize(2);

    // Only the first value can split around the call. Saving that value
    // twice per iteration is cheaper than spilling the second address.
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.priority = native::AllocationPriority::Degree;
    policy.prioritize_spill_cost = true;
    policy.call_split = [](const native::CallSplitCosts&) { return true; };
    policy.split_cost = [](std::uint32_t, native::RegisterCandidate) { return 32; };
    auto problem = native::build_allocation_problem(function, file, policy);
    problem.values[1].forbidden.insert(0);
    (void)native::color_registers(function, file, {{0, 0}}, policy, problem);
    const auto& colors = function.virtual_register_assignments;
    if (!expect(colors[0] == machine::PhysicalRegisterId{0} &&
                colors[1] == machine::PhysicalRegisterId{1},
                "split the cheaper dispatch value around the call")) return false;

    // With weight priority, use the actual clobbers on this edge.
    policy.priority = native::AllocationPriority::Weight;
    policy.prioritize_spill_cost = false;
    policy.split_cost = {};
    policy.dispatch_load_cost = 1;
    // A previous round already assigned the third operand to memory.
    function.virtual_registers.push_back({32});
    function.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
    exit.instructions.front().uses.push_back(reg(2));
    problem = native::build_allocation_problem(function, file, policy, {false, false, true});
    problem.values[1].forbidden.insert(0);
    const auto remaining = native::color_registers(function, file, {{0, 32}}, policy, problem);
    const auto& split = loop.instructions[4].live_across_call;
    return expect(!remaining && !colors[2] && colors[0] == machine::PhysicalRegisterId{0} &&
                  colors[1] == machine::PhysicalRegisterId{1} &&
                  split.size() == 1 && split.front() == reg(0),
                  "record only the winning dispatch split");
}

bool static_spill_test() {
    const auto file = tiny_file(1);
    auto function = pressure_function(2, true);
    auto& code = function.blocks[0].instructions;
    code[2].clobbers.clear();
    machine::Instruction load;
    load.opcode = 5;
    load.may_load = true;
    load.uses = {reg(1)};
    code.insert(code.begin() + 3, 3, load);

    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.priority = native::AllocationPriority::Degree;
    policy.prioritize_spill_cost = true;
    auto problem = native::build_allocation_problem(function, file, policy);
    // Value zero has the higher loop weight. Value one needs three
    // additional reloads and has no dispatch to trigger a retry.
    problem.values[0].spill_cost = 100;
    problem.values[0].fresh_save_budget = 10;
    problem.values[1].fresh_save_budget = 25;
    const auto keeps_base = [&] {
        function.virtual_register_assignments.clear();
        (void)native::color_registers(function, file, {{0}}, policy, problem);
        return function.virtual_register_assignments[1].has_value();
    };
    if (!expect(!keeps_base(), "keep the hotter value for speed")) return false;
    policy.copy_move_bytes = [](std::uint32_t) { return 3U; };
    return expect(keeps_base(), "avoid repeated reloads at a size goal");
}

bool spill_footprint_test() {
    auto file = tiny_file(1);
    file.units[0].bits = 512;
    file.class_rules = {{machine::VirtualRegisterClass::Vector, 1, 512, 0}};
    machine::Function function;
    function.virtual_registers = {{512}, {128}, {128}};
    function.virtual_register_classes.assign(3, machine::VirtualRegisterClass::Vector);
    native::AllocationProblem problem;
    problem.values.resize(3);
    problem.copies_of.resize(3);
    for (auto& value : problem.values) {
        value.active = true;
        value.candidates = {{0}};
        value.forbidden = native::DenseSet(1);
        value.spill_cost = 3;
    }
    // Two short ranges can share both a register and a spill home.
    problem.values[0].neighbors = {1, 2};
    problem.values[0].spill_cost = 5;
    problem.values[0].length = 10;
    problem.values[1].neighbors = problem.values[2].neighbors = {0};
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    policy.prioritize_spill_cost = true;
    const auto wide_in_register = [&](unsigned frame_cost_unit) {
        policy.frame_cost_unit = frame_cost_unit;
        function.virtual_register_assignments.clear();
        (void)native::color_registers(function, file, {{0}}, policy, problem);
        return function.virtual_register_assignments[0].has_value();
    };
    if (!expect(!wide_in_register(0) && wide_in_register(16),
                "sharing a narrow home avoids spilling the wide range for one cold access")) return false;

    // No calls. Each short range saves fewer bytes on its own, but they
    // can take turns in the one register and together save more.
    problem.values[0].spill_cost = 8;
    problem.values[0].length = 64;
    problem.values[0].fresh_save_budget = 10;
    problem.values[1].fresh_save_budget = problem.values[2].fresh_save_budget = 6;
    policy.copy_move_bytes = [](std::uint32_t) { return 3U; };
    if (!expect(!wide_in_register(0) && function.virtual_register_assignments[1] &&
                function.virtual_register_assignments[2], "keep both short ranges for size")) return false;
    problem.values[0].fresh_save_budget = 13;
    return expect(wide_in_register(0), "charge the full cost of spilling the longer range");
}

bool phi_cycle_test(bool homes) {
    auto file = tiny_file(3);
    machine::Function f;
    f.entry = {0}; f.blocks.resize(2);
    f.blocks[0].id = {0}; f.blocks[0].successors = {{1}};
    f.blocks[1].id = {1}; f.blocks[1].predecessors = {{0}};
    f.virtual_registers.assign(5, machine::i64);
    f.virtual_register_assignments.resize(5);
    if (homes) {
        for (unsigned i = 0; i < 5; ++i) {
            machine::StackSlot slot;
            slot.id = {i}; slot.kind = machine::StackSlotKind::Spill; slot.size = 8; slot.alignment = 8;
            slot.frame_offset = i == 0 || i == 3 ? 0 : i == 1 || i == 2 ? 8 : 16;
            if (i < 4) {
                slot.spill_for = machine::VirtualRegisterId{i};
                slot.frame_color = static_cast<unsigned>(*slot.frame_offset) / 8;
            } else slot.name = "$phi.cycle";
            f.stack_slots.push_back(slot);
        }
        f.virtual_register_assignments[4] = machine::PhysicalRegisterId{0};
        machine::Instruction scratch; scratch.kind = machine::InstructionKind::Scratch; scratch.defs = {reg(4)};
        f.blocks[0].instructions.push_back(scratch);
    } else {
        f.virtual_register_assignments = {machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{1},
            machine::PhysicalRegisterId{1}, machine::PhysicalRegisterId{0}, std::nullopt};
    }
    machine::Instruction branch; branch.kind = machine::InstructionKind::Branch;
    branch.operands = {machine::BlockOperand{{1}}}; f.blocks[0].instructions.push_back(branch);
    for (unsigned i = 0; i < 2; ++i) {
        machine::Instruction phi; phi.opcode = 1; phi.defs = {reg(i)}; phi.uses = {reg(i + 2)};
        phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(i + 2)}};
        f.blocks[1].instructions.push_back(phi);
    }
    std::ostringstream errors; Diagnostics diagnostics(errors);
    const auto swapped = [](machine::Register a, machine::Register b, const machine::Instruction&) {
        std::vector<machine::Instruction> code;
        for (unsigned i = 0; i < 3; ++i) {
            machine::Instruction op; op.opcode = 4; op.defs = {i == 1 ? b : a}; op.uses = {a, b};
            op.operands = {machine::RegisterOperand{a}, machine::RegisterOperand{b}};
            code.push_back(op);
        }
        return code;
    };
    bool ok = expect(native::materialize_phi_copies(f, file, {{0, 0, 0}}, is_phi, swapped, diagnostics),
                     "materialize PHI cycle");
    std::uint64_t registers[3] = {30, 20, 0}, memory[4] = {30, 20, 0, 0};
    for (const auto& instruction : f.blocks[0].instructions) {
        if (instruction.opcode.value == 4) registers[instruction.defs.front().id] = registers[instruction.uses[0].id] ^ registers[instruction.uses[1].id];
        if (instruction.kind != machine::InstructionKind::Copy) continue;
        if (instruction.operands.empty()) registers[instruction.defs[0].id] = registers[instruction.uses[0].id];
        else {
            const auto slot = std::get<machine::StackSlotOperand>(instruction.operands.front()).slot.value;
            const auto index = static_cast<unsigned>(*f.stack_slots[slot].frame_offset) / 8;
            if (instruction.may_load) registers[instruction.defs[0].id] = memory[index];
            else memory[index] = registers[instruction.uses[0].id];
        }
    }
    ok &= expect(homes ? memory[0] == 20 && memory[1] == 30 : registers[0] == 20 && registers[1] == 30,
                 homes ? "PHI home cycles respect frame-color aliases" : "PHI register cycles swap without a fixed scratch");
    return ok;
}
bool wide_phi_spill_test() {
    const auto file = tiny_file(1);
    machine::Function f;
    f.entry = {0}; f.blocks.resize(2);
    f.blocks[0].id = {0}; f.blocks[0].successors = {{1}};
    f.blocks[1].id = {1}; f.blocks[1].predecessors = {{0}};
    const machine::IntegerMode wide{128};
    f.virtual_registers = {wide, wide};
    f.virtual_register_assignments.resize(2);
    for (unsigned i = 0; i < 2; ++i) {
        machine::StackSlot slot;
        slot.id = {i}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = slot.alignment = 16;
        slot.frame_offset = 16 * i;
        slot.spill_for = machine::VirtualRegisterId{i};
        f.stack_slots.push_back(slot);
    }
    machine::Instruction scratch, branch, phi;
    scratch.kind = machine::InstructionKind::Scratch; scratch.defs = {phys(0)};
    branch.kind = machine::InstructionKind::Branch; branch.operands = {machine::BlockOperand{{1}}};
    f.blocks[0].instructions = {scratch, branch};
    phi.opcode = 1;
    phi.defs = {machine::Register::virtual_register({1}, wide)};
    phi.uses = {machine::Register::virtual_register({0}, wide)};
    phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{phi.uses.front()}};
    f.blocks[1].instructions = {phi};
    std::ostringstream errors; Diagnostics diagnostics(errors);
    if (!expect(native::materialize_phi_copies(f, file, {{0}}, is_phi, {}, diagnostics),
                "move a wide PHI between two homes")) return false;
    const auto& code = f.blocks[0].instructions;
    return expect(code.size() == 5 && code[0].defs.front().mode == machine::i64 &&
                  std::get<machine::StackSlotOperand>(code[3].operands.front()).offset == 8,
                  "a 64-bit scratch transfers both halves of a 128-bit spill");
}
bool mixed_phi_cycle_test(bool wide_reader) {
    auto file = tiny_file(3);
    machine::Function f;
    f.entry = {0}; f.blocks.resize(2);
    f.blocks[0].id = {0}; f.blocks[0].successors = {{1}};
    f.blocks[1].id = {1}; f.blocks[1].predecessors = {{0}};
    const auto a = wide_reader ? machine::i8 : machine::i64;
    const auto b = machine::i16;
    const auto c = wide_reader ? machine::i64 : machine::i16;
    f.virtual_registers = {a, b, c, a, b, c, machine::i64};
    f.virtual_register_classes.assign(7, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments = {machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{1}, std::nullopt,
        machine::PhysicalRegisterId{1}, std::nullopt, machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{2}};
    for (unsigned id : {2U, 4U, 6U}) {
        machine::StackSlot slot;
        slot.id = {static_cast<unsigned>(f.stack_slots.size())}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = id == 6 ? 16 : (f.virtual_registers[id].bits + 7U) / 8U;
        slot.alignment = slot.size; slot.frame_offset = id == 6 ? 16 : 0;
        if (id == 6) slot.name = "$phi.cycle";
        else slot.spill_for = machine::VirtualRegisterId{id};
        f.stack_slots.push_back(slot);
    }
    const auto value = [&](unsigned id) { return machine::Register::virtual_register({id}, f.virtual_registers[id]); };
    machine::Instruction scratch; scratch.kind = machine::InstructionKind::Scratch; scratch.defs = {value(6)};
    machine::Instruction branch; branch.kind = machine::InstructionKind::Branch; branch.operands = {machine::BlockOperand{{1}}};
    f.blocks[0].instructions = {scratch, branch};
    for (unsigned i = 0; i < 3; ++i) {
        machine::Instruction phi; phi.opcode = 1; phi.defs = {value(i)}; phi.uses = {value(i + 3)};
        phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{value(i + 3)}};
        f.blocks[1].instructions.push_back(phi);
    }
    native::AllocationPolicy policy; policy.is_phi = is_phi;
    const auto problem = native::build_allocation_problem(f, file, policy);
    bool ok = expect(std::find(problem.values[6].neighbors.begin(), problem.values[6].neighbors.end(), 0) != problem.values[6].neighbors.end(),
                     "scratch interferes with successor PHI destinations");
    std::ostringstream errors; Diagnostics diagnostics(errors);
    auto scratch_destination = f;
    scratch_destination.virtual_register_assignments[6] = machine::PhysicalRegisterId{0};
    ok &= expect(!native::materialize_phi_copies(scratch_destination, file, {{0, 0, 0}}, is_phi, {}, diagnostics),
                 "independent copy check rejects a scratch PHI destination");
    ok &= expect(native::materialize_phi_copies(f, file, {{0, 0, 0}}, is_phi, {}, diagnostics),
                 "mixed-width cycle preserves reader and home widths");
    if (!ok) std::cerr << errors.str();
    return ok;
}

// Blocks with ids 0 to N-1 and one branch each, conditional with two targets.
void connect(machine::Function& f, const std::vector<std::vector<unsigned>>& successors) {
    f.blocks.resize(successors.size());
    f.layout.clear();
    for (unsigned b = 0; b < successors.size(); ++b) {
        f.blocks[b].id = {b};
        f.layout.push_back({b});
    }
    for (unsigned b = 0; b < successors.size(); ++b) {
        machine::Instruction branch;
        const auto& to = successors[b];
        branch.kind = to.empty() ? machine::InstructionKind::Return
            : to.size() == 1 ? machine::InstructionKind::Branch : machine::InstructionKind::ConditionalBranch;
        for (auto t : to) {
            branch.operands.emplace_back(machine::BlockOperand{{t}});
            f.blocks[b].successors.push_back({t});
            f.blocks[t].predecessors.push_back({b});
        }
        f.blocks[b].instructions.push_back(branch);
    }
}

machine::Instruction reading(unsigned id) {
    machine::Instruction read;
    read.opcode = 3;
    read.uses = {reg(id)};
    read.operands = {machine::RegisterOperand{reg(id)}};
    return read;
}

// The first loop forms a value while one that it reads is live, and the
// second loop reads its own value more often. That one can wait in memory
// while the first loop runs.
bool lent_register_test() {
    bool ok = true;
    for (const bool skipped : {false, true}) for (const bool lend : {false, true}) {
        auto f = pressure_function(2, false);
        const std::vector values(f.blocks[0].instructions.begin(), f.blocks[0].instructions.begin() + 2);
        f.blocks.clear();
        // With `skipped` the first loop is optional: its way out joins another.
        connect(f, {skipped ? std::vector{1U, 3U} : std::vector{1U}, {2}, {2, 3}, {4}, {4, 5}, {}});
        const auto put = [&](unsigned b, const machine::Instruction& i) {
            auto& code = f.blocks[b].instructions;
            code.insert(code.end() - 1, i);
        };
        for (const auto& value : values) put(0, value);
        auto formed = values[0];
        formed.defs = {reg(2)};
        put(2, reading(1));
        put(2, formed);
        put(2, reading(2));
        for (unsigned n = 0; n < 4; ++n) put(4, reading(0));
        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        if (lend) policy.lending_phi = 1;
        const auto file = tiny_file(2);
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        if (lend) {
            // With direct home operands the first loop reads v1 from
            // memory. Its copy at entry and the restored v0 are SSA names.
            auto direct = f;
            direct.virtual_register_assignments[0] = machine::PhysicalRegisterId{0};
            direct.virtual_register_assignments[2] = machine::PhysicalRegisterId{1};
            machine::StackSlot slot;
            slot.id = {0};
            slot.kind = machine::StackSlotKind::Spill;
            slot.size = slot.alignment = 8;
            slot.spill_for = machine::VirtualRegisterId{1};
            direct.stack_slots.push_back(slot);
            const auto problem = native::build_allocation_problem(direct, file, policy);
            auto shared = direct;
            shared.virtual_registers.resize(5, machine::i64);
            shared.virtual_register_classes.resize(5, machine::VirtualRegisterClass::Integer);
            shared.virtual_register_assignments.resize(5);
            shared.rematerialized_immediates.resize(5);
            auto alias = reading(0);
            alias.kind = machine::InstructionKind::Copy;
            alias.opcode = {};
            alias.defs = {reg(3)};
            shared.virtual_register_assignments[3] = shared.virtual_register_assignments[0];
            auto& start = shared.blocks[0].instructions;
            start.insert(start.end() - 1, alias);
            auto other = values[1];
            other.defs = {reg(4)};
            start.insert(start.end() - 1, other);
            slot.id = {1};
            slot.spill_for = machine::VirtualRegisterId{4};
            shared.stack_slots.push_back(slot);
            shared.blocks[2].instructions.insert(shared.blocks[2].instructions.begin(), reading(4));
            shared.blocks[4].instructions.insert(shared.blocks[4].instructions.begin(), reading(3));
            const auto together = native::build_allocation_problem(shared, file, policy);
            native::lend_home_registers(shared, file, {{0, 0}}, policy, together, {1, 1, 1});
            ok &= expect(shared.virtual_registers.size() == 5, "do not restore coalesced views independently");
            auto costly = direct;
            native::lend_home_registers(costly, file, {{0, 0}}, policy, problem, {1, 1000, 1000});
            ok &= expect(costly.blocks[2].instructions.front().uses.front() == reg(1),
                         "a folded home read can cost less than the transfer");
            native::lend_home_registers(direct, file, {{0, 0}}, policy, problem, {1, 1, 1});
            const auto loop = direct.blocks[2].instructions.front().uses.front();
            ok &= expect(loop != reg(1) && direct.virtual_register_assignments[loop.id] ==
                         direct.virtual_register_assignments[0], "the first loop uses the sleeping register");
            if (skipped) ok &= expect(is_phi(direct.blocks[3].instructions.front()), "join the restored home");
            native::AllocationVerification check;
            check.registerless = [&](machine::Register r) {
                return std::ranges::any_of(direct.stack_slots, [&](const auto& home) {
                    return home.spill_for == machine::VirtualRegisterId{r.id} && !home.elided;
                });
            };
            ok &= expect(native::verify_allocation(direct, file, {{0, 0}}, is_phi, diagnostics, check),
                         "verify register loans with home operands");
        }
        if (!native::allocate_registers(f, file, {{0, 0}}, policy, diagnostics).valid)
            return expect(false, "allocate two loops that take turns");
        const auto transfers = [&](unsigned b, bool load) {
            return std::ranges::count_if(f.blocks[b].instructions, [&](const auto& i) {
                return i.spill_value && (load ? i.may_load : i.may_store);
            });
        };
        ok &= expect(transfers(2, true) == !lend && !transfers(2, false) && !transfers(4, true) && !transfers(4, false),
                     "a loop reads no memory once the value of another loop lends its register");
        if (lend) {
            ok &= expect(transfers(1, true) == 1, "the loop's value loads once in front of it");
            // The way out of an optional loop has an edge of its own.
            ok &= expect(f.blocks.size() == (skipped ? 7 : 6) && transfers(skipped ? 6 : 3, true) == 1,
                         "the sleeping value returns behind the loop");
            if (skipped) ok &= expect(is_phi(f.blocks[3].instructions.front()), "both names of the value meet");
        }
        ok &= expect(native::verify_allocation(f, file, {{0, 0}}, is_phi, diagnostics), "verify a lent register");
        if (!ok) std::cerr << errors.str();
    }
    return ok;
}

// What a loop forms anew at each turn moves in front of it when a register
// is free all through the loop.
bool loop_constant_test() {
    bool ok = true;
    for (const bool lend : {false, true}) {
        auto f = pressure_function(2, false);
        const std::vector values(f.blocks[0].instructions.begin(), f.blocks[0].instructions.begin() + 2);
        f.blocks.clear();
        connect(f, {{1}, {1, 2}, {}});
        const auto put = [&](unsigned b, const machine::Instruction& i) {
            f.blocks[b].instructions.insert(f.blocks[b].instructions.end() - 1, i);
        };
        put(0, values[0]);
        for (const auto& i : {values[1], reading(1), reading(0)}) put(1, i);
        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.is_rematerializable = [](const auto& i) { return i.opcode.value == 2; };
        policy.lending_phi = 1;
        policy.loop_constants = lend;
        const auto file = tiny_file(2);
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        const auto formed = [&](unsigned b) {
            return std::ranges::count_if(f.blocks[b].instructions, [](const auto& i) { return i.opcode.value == 2; });
        };
        // The same after coloring. The constant may stay in its register.
        auto colored = f;
        for (unsigned id = 0; id < 2; ++id)
            colored.virtual_register_assignments[id] = machine::PhysicalRegisterId{static_cast<std::uint16_t>(id)};
        const auto problem = native::build_allocation_problem(colored, file, policy);
        std::swap(f, colored);
        native::lend_home_registers(f, file, {{0, 0}}, policy, problem, {1, 1, 1});
        ok &= expect(formed(0) == (lend ? 2 : 1) && formed(1) == !lend &&
                     native::verify_allocation(f, file, {{0, 0}}, is_phi, diagnostics),
                     "a loop forms its constant once after coloring");
        f = std::move(colored);
        ok &= expect(native::allocate_registers(f, file, {{0, 0}}, policy, diagnostics).valid &&
                     native::verify_allocation(f, file, {{0, 0}}, is_phi, diagnostics), "allocate a loop with a constant");
        ok &= expect(formed(0) == (lend ? 2 : 1) && formed(1) == !lend, "a loop forms its constant once");
        if (!ok) std::cerr << errors.str();
    }
    return ok;
}

// A value in a volatile register needs one store for all calls, and one
// reload in front of a read rather than one behind each call.
bool call_save_test() {
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.call_split = [](const native::CallSplitCosts&) { return true; };
    const auto file = tiny_file(2);
    const native::CallPreservation own{{0, 0}};
    const auto model = pressure_function(1, true);
    const auto value = model.blocks[0].instructions[0], call = model.blocks[0].instructions[1];
    std::ostringstream errors;
    Diagnostics diagnostics(errors);
    const auto allocate = [&](const std::vector<std::vector<unsigned>>& edges, const std::vector<std::vector<machine::Instruction>>& code) {
        auto f = pressure_function(1, false);
        f.blocks.clear();
        connect(f, edges);
        for (unsigned b = 0; b < code.size(); ++b)
            f.blocks[b].instructions.insert(f.blocks[b].instructions.begin(), code[b].begin(), code[b].end());
        if (!native::allocate_registers(f, file, own, policy, diagnostics).valid) f.blocks.clear();
        return f;
    };
    const auto count = [](const machine::Function& f, unsigned b, bool load) {
        return std::ranges::count_if(f.blocks[b].instructions, [&](const auto& i) { return i.spill_value && (load ? i.may_load : i.may_store); });
    };
    const auto verify = [&](const machine::Function& f) { return native::verify_allocation(f, file, own, is_phi, diagnostics); };

    auto loop = allocate({{1}, {1, 2}, {}}, {{value}, {call, call, reading(0)}, {}});
    if (!expect(loop.blocks.size() == 3, "allocate calls in a loop")) return false;
    bool ok = expect(count(loop, 0, false) == 1 && !count(loop, 1, false), "store in front of a loop with calls");
    ok &= expect(count(loop, 1, true) == 1, "reload once behind two calls");
    ok &= expect(verify(loop), "verify a store outside the loop");
    auto pair = model;
    auto first = call;
    first.live_across_call = {reg(0)};
    auto& code = pair.blocks[0].instructions;
    code = {value, first, first};
    ok &= expect(native::kept_in_home(pair, pair.blocks[0], 1).contains(0), "skip an unread reload");
    code[2].uses = {reg(0)};
    ok &= expect(native::kept_in_home(pair, pair.blocks[0], 1).empty(), "reload a call argument");
    code = {value, first, value, first};
    ok &= expect(native::saved_calls(pair).empty(), "a definition invalidates its previous store");
    auto missing = loop;
    std::erase_if(missing.blocks[0].instructions, [](const auto& i) { return i.may_store; });
    ok &= expect(!verify(missing), "reject a call without a store in front of the loop");
    missing = loop;
    std::erase_if(missing.blocks[1].instructions, [](const auto& i) { return i.spill_value && i.may_load; });
    ok &= expect(!verify(missing), "reject a read behind a call without a reload");

    // The call behind the join needs a store of its own only if one arm has none.
    for (const bool both : {false, true}) {
        auto f = allocate({{1, 2}, {3}, {3}, {}}, {{value}, {call}, both ? std::vector{call} : std::vector<machine::Instruction>{}, {call, reading(0)}});
        if (!expect(f.blocks.size() == 4, "allocate calls on two paths")) return false;
        ok &= expect(count(f, 1, false) == 1 && count(f, 2, false) == both && count(f, 3, false) == !both,
                     "store before the first call on each path");
        ok &= expect(verify(f), "verify stores on two paths");
        const auto saved = native::saved_calls(f);
        for (const auto& op : f.blocks[3].instructions) if (!op.live_across_call.empty())
            ok &= expect(saved.contains(&op) == both, "home available only if both arms saved it");
        std::erase_if(f.blocks[both ? 2 : 3].instructions, [](const auto& i) { return i.spill_value && i.may_store; });
        ok &= expect(!verify(f), "reject a call that one path reaches without a store");
    }
    policy.fewer_saves = true;
    const auto small = allocate({{1, 2}, {3}, {3}, {}}, {{value}, {call}, {call}, {reading(0)}});
    ok &= expect(small.blocks.size() == 4 && count(small, 0, false) == 1 && !count(small, 1, false) && !count(small, 2, false),
                 "one store is smaller than two");
    if (!ok) std::cerr << errors.str();
    return ok;
}

// A register and a home exchange their values. The edge has a scratch for
// transfers between homes. It can hold the overwritten value, unless a
// transfer of a register that only copies reach goes through it. Then a
// free register does, except one that the address of a home can take.
bool scratch_cycle_test() {
    bool ok = true;
    for (const bool copy_only : {false, true}) for (const bool distant : {false, true}) {
        auto file = tiny_file(3);
        if (copy_only) {
            file.copy_only = native::DenseSet(3);
            file.copy_only.insert(0);
        }
        if (distant) file.home_address = 2;
        machine::Function f;
        connect(f, {{1}, {}});
        f.virtual_registers.assign(5, machine::i64);
        f.virtual_register_assignments = {machine::PhysicalRegisterId{0}, std::nullopt, std::nullopt,
            machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{1}};
        for (unsigned id : {1U, 2U, 4U}) {
            machine::StackSlot slot;
            slot.id = {static_cast<unsigned>(f.stack_slots.size())};
            slot.kind = machine::StackSlotKind::Spill;
            slot.size = slot.alignment = 8;
            slot.frame_offset = id == 4 ? 8 : 0;
            if (id == 4) slot.name = "$phi.cycle";
            else slot.spill_for = machine::VirtualRegisterId{id};
            f.stack_slots.push_back(slot);
        }
        machine::Instruction scratch;
        scratch.kind = machine::InstructionKind::Scratch;
        scratch.defs = {reg(4)};
        f.blocks[0].instructions.insert(f.blocks[0].instructions.begin(), scratch);
        for (unsigned i = 0; i < 2; ++i) {
            machine::Instruction phi;
            phi.opcode = 1;
            phi.defs = {reg(i)};
            phi.uses = {reg(i + 2)};
            phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(i + 2)}};
            f.blocks[1].instructions.insert(f.blocks[1].instructions.end() - 1, phi);
        }
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        ok &= expect(native::materialize_phi_copies(f, file, {{0, 0, 0}}, is_phi, {}, diagnostics), "exchange a register and a home");
        const auto& code = f.blocks[0].instructions;
        const auto writes = [&](unsigned id) {
            return std::ranges::any_of(code, [&](const auto& i) { return !i.defs.empty() && i.defs[0].id == id; });
        };
        const auto cell = std::ranges::any_of(std::span(code).first(code.size() - 1), [&](const auto& i) {
            return !i.operands.empty() && f.stack_slots[std::get<machine::StackSlotOperand>(i.operands[0]).slot.value].name == "$phi.cycle";
        });
        ok &= expect(cell == (copy_only && distant) && (cell || code.size() == 4), "exchange a register and a home with three moves");
        ok &= expect(cell || (writes(1) == !copy_only && writes(2) == copy_only), "hold the overwritten value in a register that nothing else needs");
        if (!ok) std::cerr << errors.str();
    }
    return ok;
}

// A register cycle that the target cannot swap passes through a register
// free at the edge: one that no value live after the copies holds and that
// the function may write.
bool unswappable_phi_cycle_test() {
    const auto cycle = [](bool preserved, bool saved, bool live) {
        auto file = tiny_file(3);
        machine::Function f;
        f.entry = {0}; f.blocks.resize(2);
        f.blocks[0].id = {0}; f.blocks[0].successors = {{1}};
        f.blocks[1].id = {1}; f.blocks[1].predecessors = {{0}};
        f.virtual_registers.assign(5, machine::i64);
        f.virtual_register_classes.assign(5, machine::VirtualRegisterClass::Integer);
        f.virtual_register_assignments = {machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{1},
            machine::PhysicalRegisterId{1}, machine::PhysicalRegisterId{0}, machine::PhysicalRegisterId{2}};
        machine::Instruction define; define.opcode = 2; define.defs = {reg(4)};
        machine::Instruction branch; branch.kind = machine::InstructionKind::Branch;
        branch.operands = {machine::BlockOperand{{1}}};
        f.blocks[0].instructions = {define, branch};
        for (unsigned i = 0; i < 2; ++i) {
            machine::Instruction phi; phi.opcode = 1; phi.defs = {reg(i)}; phi.uses = {reg(i + 2)};
            phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(i + 2)}};
            f.blocks[1].instructions.push_back(phi);
        }
        machine::Instruction use; use.opcode = 3; use.uses = {reg(0), reg(1)};
        if (live) use.uses.push_back(reg(4));
        f.blocks[1].instructions.push_back(use);
        if (saved) f.callee_saved_registers = {machine::PhysicalRegisterId{2}};
        std::ostringstream errors; Diagnostics diagnostics(errors);
        const auto unswappable = [](machine::Register, machine::Register, const machine::Instruction&) {
            return std::vector<machine::Instruction>{};
        };
        const native::CallPreservation own{{0, 0, preserved ? std::uint16_t{64} : std::uint16_t{0}}};
        const bool materialized = native::materialize_phi_copies(f, file, own, is_phi, unswappable, diagnostics);
        std::uint64_t registers[3] = {30, 20, 10};
        for (const auto& instruction : f.blocks[0].instructions) {
            if (instruction.kind == machine::InstructionKind::Copy) {
                registers[instruction.defs[0].id] = registers[instruction.uses[0].id];
            }
        }
        return std::pair{materialized, materialized && registers[0] == 20 && registers[1] == 30};
    };
    bool ok = expect(cycle(false, false, false).second, "an unswappable cycle passes through a free register");
    ok &= expect(cycle(true, true, false).second, "a preserved register that the function saves is free");
    ok &= expect(!cycle(true, false, false).first, "a preserved register that the function keeps is not free");
    ok &= expect(!cycle(false, false, true).first, "a register live after the copies is not free");
    return ok;
}

bool home_verifier_test() {
    auto file = tiny_file(2);
    native::CallPreservation own{{0, 0}};
    machine::Function f; f.blocks.resize(1);
    f.virtual_registers.assign(2, machine::i64);
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Integer);
    for (unsigned i = 0; i < 2; ++i) {
        machine::StackSlot slot; slot.id = {i}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = 8; slot.spill_for = machine::VirtualRegisterId{i}; slot.frame_offset = static_cast<int>(i * 8);
        f.stack_slots.push_back(slot);
        machine::Instruction store; store.kind = machine::InstructionKind::Copy; store.may_store = true;
        store.spill_value = machine::VirtualRegisterId{i};
        store.uses = {phys(i)}; store.operands = {machine::StackSlotOperand{{i}, 0, machine::i64}};
        f.blocks[0].instructions.push_back(store);
    }
    for (unsigned i = 0; i < 2; ++i) {
        machine::Instruction reload; reload.kind = machine::InstructionKind::Copy; reload.may_load = true;
        reload.spill_value = machine::VirtualRegisterId{i};
        reload.defs = {phys(i)}; reload.operands = {machine::StackSlotOperand{{i}, 0, machine::i64}};
        f.blocks[0].instructions.push_back(reload);
    }
    std::ostringstream errors; Diagnostics diagnostics(errors);
    bool ok = expect(native::verify_allocation(f, file, own, is_phi, diagnostics), "disjoint live spill homes are valid");
    auto wrong = f;
    wrong.blocks[0].instructions[2].operands = wrong.blocks[0].instructions[3].operands;
    ok &= expect(!native::verify_allocation(wrong, file, own, is_phi, diagnostics), "reload rejects another value's home");
    auto uninitialized = f;
    uninitialized.blocks[0].instructions.erase(uninitialized.blocks[0].instructions.begin());
    ok &= expect(!native::verify_allocation(uninitialized, file, own, is_phi, diagnostics), "reload needs a reaching store");
    f.stack_slots[1].frame_offset = 0;
    ok &= expect(!native::verify_allocation(f, file, own, is_phi, diagnostics), "independent liveness rejects shared live frame storage");
    return ok;
}

bool spill_contract_test() {
    auto file = tiny_file(2);
    native::CallPreservation own{{0, 0}};
    machine::Function f; f.blocks.resize(1);
    f.virtual_registers.assign(2, machine::i64);
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.resize(2);
    machine::StackSlot cell; cell.id = {0}; cell.kind = machine::StackSlotKind::Spill;
    cell.size = cell.alignment = 8; cell.spill_for = machine::VirtualRegisterId{0};
    f.stack_slots = {cell};
    machine::Instruction def; def.opcode = 2; def.defs = {reg(0)};
    machine::Instruction call; call.kind = machine::InstructionKind::Call;
    auto narrow = phys(0); narrow.mode = machine::i32;
    call.call_preserved_views = {narrow};
    machine::Instruction use; use.opcode = 2; use.uses = {reg(0)};
    f.blocks[0].instructions = {def, call, use};
    const auto verify = [&] {
        std::ostringstream errors; Diagnostics diagnostics(errors);
        return native::verify_allocation(f, file, own, is_phi, diagnostics);
    };
    bool ok = expect(!verify(), "an ordinary operand must have an assigned register");
    f.virtual_register_assignments[0] = machine::PhysicalRegisterId{0};
    ok &= expect(!verify(), "a partial-width preservation cannot carry a full-width value");
    call.live_across_call = {reg(0)};
    f.blocks[0].instructions[1] = call;
    ok &= expect(!verify(), "a split annotation alone cannot carry the high bits");
    const auto transfer = [](unsigned slot, machine::Register value, bool load) {
        machine::Instruction access; access.kind = machine::InstructionKind::Copy;
        access.spill_value = machine::VirtualRegisterId{slot};
        access.may_load = load; access.may_store = !load;
        (load ? access.defs : access.uses) = {value};
        access.operands = {machine::StackSlotOperand{{slot}, 0, machine::i64}};
        return access;
    };
    f.blocks[0].instructions = {def, transfer(0, reg(0), false), call, transfer(0, phys(0), true), use};
    ok &= expect(verify(), "full-width transfers preserve a live register across the call");
    // The first load defines a value from a wholly spilled source.
    // Only the second one restores the register saved around the call.
    auto saved = f;
    cell.id = {1};
    cell.spill_for = machine::VirtualRegisterId{1};
    f.stack_slots.push_back(cell);
    f.virtual_registers.push_back(machine::i64);
    f.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.push_back(machine::PhysicalRegisterId{1});
    auto input = def;
    input.defs = {reg(2)};
    f.blocks[0].instructions = {input, transfer(1, reg(2), false), transfer(1, reg(0), true), use,
                                transfer(0, reg(0), false), call, transfer(0, phys(0), true), use};
    ok &= expect(verify(), "a reload may define the input of a later split");
    auto& code = f.blocks[0].instructions;
    code.erase(code.begin() + 1);
    ok &= expect(!verify(), "the source of that reload needs a reaching store");
    code.insert(code.begin() + 1, transfer(1, reg(2), false));
    code.erase(code.end() - 2);
    ok &= expect(!verify(), "a valid initial load does not restore a call-clobbered register");
    f = std::move(saved);
    f.stack_slots[0].size = 4;
    ok &= expect(!verify(), "a narrow cell cannot preserve a full-width register");
    f = {}; f.blocks.resize(1); f.blocks[0].instructions = {call};
    own.preserved_bits[0] = 64;
    ok &= expect(!verify(), "incoming preserved high bits need a save without allocated values");
    machine::StackSlot save; save.kind = machine::StackSlotKind::CalleeSave;
    save.size = 4; save.saved_register = narrow; f.stack_slots.push_back(save);
    ok &= expect(!verify(), "a low-word save cannot preserve incoming high bits");
    f.stack_slots[0].size = 8; f.stack_slots[0].saved_register = phys(0);
    ok &= expect(verify(), "a full-width save covers the stronger incoming contract");
    f.stack_slots[0].elided = true;
    ok &= expect(!verify(), "an elided save cannot cover the incoming contract");
    f = {}; f.blocks.resize(1); own.preserved_bits[0] = 0;
    for (unsigned i = 0; i < 2; ++i) {
        machine::StackSlot slot; slot.id = {i}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = slot.alignment = 4U << i; slot.frame_color = 0;
        f.stack_slots.push_back(slot);
    }
    ok &= expect(!verify(), "shared home colors must agree on storage size and alignment");
    f = {}; f.blocks.resize(2); f.blocks[0].id = {0}; f.blocks[1].id = {1};
    f.blocks[0].successors = {{1}}; f.blocks[1].predecessors = {{0}};
    f.virtual_registers.assign(2, machine::i64);
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.resize(2);
    for (unsigned i = 0; i < 2; ++i) {
        machine::StackSlot slot; slot.id = {i}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = slot.alignment = 8; slot.spill_for = machine::VirtualRegisterId{i};
        slot.frame_color = 0; f.stack_slots.push_back(slot);
    }
    f.blocks[0].instructions = {transfer(0, phys(0), false)};
    machine::Instruction phi; phi.opcode = 1; phi.defs = {reg(1)}; phi.uses = {reg(0)};
    phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)}};
    f.blocks[1].instructions = {phi, transfer(1, phys(0), true)};
    ok &= expect(verify(), "a PHI result may share the home of its own incoming value");
    // A second PHI takes value 2, whose home the first PHI's result shares.
    f.virtual_registers.assign(4, machine::i64);
    f.virtual_register_classes.assign(4, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.resize(4);
    for (unsigned i = 2; i < 4; ++i) {
        machine::StackSlot slot; slot.id = {i}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = slot.alignment = 8; slot.spill_for = machine::VirtualRegisterId{i};
        slot.frame_color = i; f.stack_slots.push_back(slot);
    }
    f.stack_slots[0].frame_color = 1;
    f.stack_slots[2].frame_color = 0;
    f.blocks[0].instructions.push_back(transfer(2, phys(1), false));
    machine::Instruction other_phi = phi; other_phi.defs = {reg(3)}; other_phi.uses = {reg(2)};
    other_phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(2)}};
    f.blocks[1].instructions = {phi, other_phi, transfer(1, phys(0), true), transfer(3, phys(1), true)};
    ok &= expect(verify(), "a parallel PHI may consume a cell before another result takes it");
    f.stack_slots[3].frame_color = f.stack_slots[1].frame_color;
    ok &= expect(!verify(), "live parallel PHI results cannot share a cell");
    f.stack_slots[3].frame_color = 3;
    f.stack_slots[2].frame_color = 2;
    ok &= expect(verify(), "distinct incoming and result PHI homes are valid");
    f.stack_slots.resize(2);
    f.virtual_registers.resize(2); f.virtual_register_classes.resize(2);
    f.virtual_register_assignments.resize(2);
    f.blocks[0].instructions = {transfer(0, phys(0), false)};
    f.stack_slots[0].frame_color = 0;
    f.stack_slots[1].frame_color = 1;
    f.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Memory);
    machine::Instruction fields; fields.opcode = 2;
    fields.defs = {reg(1)}; fields.uses = {reg(0)};
    fields.may_store = fields.may_load = true;
    fields.operands = {machine::StackSlotOperand{{0}, 0, machine::i64},
                       machine::StackSlotOperand{{1}, 0, machine::i64}};
    f.blocks[1].instructions = {fields, transfer(1, phys(0), true)};
    ok &= expect(verify(), "a result may take a home apart from its last operand's");
    f.stack_slots[1].frame_color = 0;
    ok &= expect(!verify(), "a result's home cannot share the home of an operand it reads");
    return ok;
}

bool parallel_verifier_test() {
    machine::Function f;
    machine::StackSlot home; home.id = {0}; home.size = 2; home.frame_offset = 0;
    f.stack_slots.push_back(home);
    machine::StackSlot temp; temp.id = {1}; temp.size = 8; temp.frame_offset = 16;
    f.stack_slots.push_back(temp);
    auto narrow = phys(0); narrow.mode = machine::i16;
    const machine::StackSlotOperand destination{{0}, 0, machine::i16};
    std::vector<native::ParallelMove> moves{{destination, narrow}};
    machine::Instruction store; store.kind = machine::InstructionKind::Copy; store.may_store = true;
    store.uses = {phys(0)}; store.operands = {machine::StackSlotOperand{{0}, 0, machine::i64}};
    std::ostringstream errors; Diagnostics diagnostics(errors);
    bool ok = expect(!native::verify_parallel_copies(f, moves, {store}, {}, diagnostics), "verifier rejects a store wider than its home");
    moves = {{phys(0), phys(1)}, {phys(1), phys(0)}};
    machine::Instruction save = store; save.uses = {phys(0)};
    save.operands = {machine::StackSlotOperand{{1}, 0, machine::i64}};
    machine::Instruction overwrite = save; overwrite.uses = {phys(1)};
    machine::Instruction copy; copy.kind = machine::InstructionKind::Copy; copy.defs = {phys(0)}; copy.uses = {phys(1)};
    machine::Instruction reload; reload.kind = machine::InstructionKind::Copy; reload.may_load = true; reload.defs = {phys(1)};
    reload.operands = save.operands;
    const std::vector<native::CopyLocation> scratch{std::get<machine::StackSlotOperand>(save.operands.front())};
    ok &= expect(native::verify_parallel_copies(f, moves, {save, copy, reload}, {}, diagnostics, scratch), "verifier accepts a designated temporary");
    ok &= expect(!native::verify_parallel_copies(f, moves, {save, copy, overwrite, reload}, {}, diagnostics, scratch), "verifier rejects cycle temporary reuse");
    save.uses.front().mode = machine::i32;
    save.operands = {machine::StackSlotOperand{{1}, 0, machine::i32}};
    ok &= expect(!native::verify_parallel_copies(f, moves, {save, copy, reload}, {}, diagnostics, scratch), "verifier rejects narrow cycle saves");
    auto park = copy; park.defs = {phys(2)}; park.uses = {phys(0)};
    auto finish = copy; finish.defs = {phys(1)}; finish.uses = {phys(2)};
    native::ParallelCopyStorage borrowed;
    borrowed.borrowed = {phys(2)};
    ok &= expect(native::verify_parallel_copies(f, moves, {park, copy, finish}, {}, diagnostics,
                     {phys(2)}, borrowed), "a borrowed cycle scratch need not preserve its entry contents");
    moves = {{phys(0), phys(1)}};
    auto stray = copy; stray.defs = {phys(2)};
    ok &= expect(!native::verify_parallel_copies(f, moves, {stray, copy}, {}, diagnostics), "verifier rejects an extra register write");
    ok &= expect(!native::verify_parallel_copies(f, moves, {overwrite, copy}, {}, diagnostics), "verifier rejects an extra home write");
    auto unrelated = reload; unrelated.defs = {phys(2)};
    ok &= expect(!native::verify_parallel_copies(f, moves, {unrelated, copy}, {}, diagnostics, {phys(2)}),
                 "verifier rejects a reload from an unrelated home even into scratch");
    return ok;
}

// Values crossing a call that clobbers colors 0 and 1 compete for color 2:
// with split eviction the one whose split costs most keeps it, wherever the
// degree order puts it.
bool split_eviction_test() {
    const auto file = tiny_file(3);
    bool ok = true;
    for (unsigned heaviest = 0; heaviest < 3; ++heaviest) {
        auto f = pressure_function(3, true);
        native::AllocationPolicy policy; policy.is_phi = is_phi;
        policy.priority = native::AllocationPriority::Degree; policy.evict_splits = true;
        auto problem = native::build_allocation_problem(f, file, policy);
        for (unsigned id = 0; id < 3; ++id) problem.values[id].split_weight = id == heaviest ? 9 : 2 + id;
        (void)native::color_registers(f, file, {{0, 0, 0}}, policy, problem);
        ok &= expect(f.virtual_register_assignments[heaviest] == machine::PhysicalRegisterId{2},
                     "the costliest split keeps the color its calls preserve");
        for (unsigned id = 0; id < 3; ++id) {
            ok &= expect(f.virtual_register_assignments[id].has_value(), "evicted values take other colors");
        }
    }
    // A preserved register costs less to take from the other value
    // than either value pays to split. An even eviction limit gives
    // the register back to its first owner.
    auto f = pressure_function(2, true);
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.priority = native::AllocationPriority::Degree;
    policy.evict_splits = true;
    unsigned prices = 0;
    policy.split_cost = [&](std::uint32_t, native::RegisterCandidate) {
        ++prices;
        return 4U;
    };
    auto problem = native::build_allocation_problem(f, file, policy);
    problem.values[0].split_weight = problem.values[1].split_weight = 2;
    (void)native::color_registers(f, file, {{0, 0, 0}}, policy, problem);
    ok &= expect(f.virtual_register_assignments[0] == machine::PhysicalRegisterId{2} &&
                 f.virtual_register_assignments[1] == machine::PhysicalRegisterId{0},
                 "alternating evictions preserve the last coloring");
    ok &= expect(prices && prices < 20, "skip repeated eviction pairs");
    return ok;
}

// Home colors: a home whose value dies before another is defined may share
// storage, but never the home of an operand the defining instruction reads.
bool home_color_test() {
    machine::Function f, memory; f.blocks.resize(1); memory.blocks.resize(1);
    memory.virtual_registers.assign(3, machine::i64);
    for (unsigned i = 0; i < 3; ++i) {
        machine::StackSlot slot; slot.id = {i}; slot.kind = machine::StackSlotKind::Spill;
        slot.size = slot.alignment = 8; f.stack_slots.push_back(slot);
    }
    machine::Instruction first; first.opcode = 2; first.defs = {reg(0)};
    machine::Instruction call; call.opcode = 2; call.defs = {reg(1)}; call.uses = {reg(0)};
    machine::Instruction last; last.opcode = 2; last.defs = {reg(2)}; last.uses = {reg(1)};
    machine::Instruction use; use.opcode = 2; use.uses = {reg(2)};
    memory.blocks[0].instructions = {first, call, last, use};
    native::color_home_slots(f, memory, std::vector<bool>(3, true), is_phi);
    bool ok = expect(f.stack_slots[0].frame_color != f.stack_slots[1].frame_color &&
                  f.stack_slots[1].frame_color != f.stack_slots[2].frame_color &&
                  f.stack_slots[0].frame_color == f.stack_slots[2].frame_color,
                  "results and their operands take distinct home colors");
    f.stack_slots[1].elided = true;
    native::color_home_slots(f, memory, {false, true, true}, is_phi);
    ok &= expect(!f.stack_slots[0].frame_color && !f.stack_slots[1].frame_color &&
                  f.stack_slots[2].frame_color == 0 && !f.stack_slots[0].elided && f.stack_slots[1].elided,
                  "recoloring clears skipped colors and preserves caller elision");
    f.calls_returns_twice = true;
    native::color_home_slots(f, memory, {true, false, true}, is_phi);
    ok &= expect(!f.stack_slots[0].frame_color && !f.stack_slots[2].frame_color,
                 "a second return keeps separate homes after ordinary last use");
    f.virtual_registers = memory.virtual_registers;
    native::AllocationProblem problem;
    problem.values.resize(3);
    const auto colors = native::color_spill_homes(f, problem, {0, 2}, 5, false);
    ok &= expect(colors[0] && colors[2] && *colors[0] >= 5 && *colors[2] >= 5 &&
                 *colors[0] != *colors[2], "a second return separates noninterfering spills");
    return ok;
}

bool reservation_test() {
    using Scope = machine::RegisterReservation::Scope;
    auto function = pressure_function(2, true);
    auto& code = function.blocks.front().instructions;
    code[2].clobbers.clear();
    code[2].register_reservations = {{{0}, Scope::Across, machine::VirtualRegisterId{0}}};
    code[3].register_reservations = {{{1}, Scope::Uses, {}}, {{2}, Scope::Defs, {}}};
    code[3].required_homes = {machine::VirtualRegisterId{2}};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    const auto problem = native::build_allocation_problem(function, tiny_file(3), policy);
    const auto& first = problem.values[0].forbidden;
    const auto& second = problem.values[1].forbidden;
    const auto& result = problem.values[2].forbidden;
    return expect(problem.values[2].candidates.empty(), "a required home excludes every register color") &&
           expect(!first.contains(0) && second.contains(0) && !result.contains(0),
                  "a parallel transfer reserves a live-through endpoint except for its source") &&
           expect(first.contains(1) && second.contains(1) && !result.contains(1),
                  "an input reservation applies to uses") &&
           expect(!first.contains(2) && !second.contains(2) && result.contains(2),
                  "an output reservation applies to definitions");
}

bool allocation_operands_test() {
    using Kind = machine::AllocationOperand::Kind;
    machine::Function function;
    function.virtual_registers = {machine::i32, machine::i64, machine::i64, machine::i64};
    function.virtual_register_classes.assign(4, machine::VirtualRegisterClass::Integer);
    function.blocks.resize(1);
    const auto narrow = machine::Register::virtual_register({0}, machine::i32);
    machine::Instruction input, extend, address, folded, consume;
    input.defs = {narrow};
    extend.defs = {reg(1)};
    extend.uses = {narrow};
    extend.allocation_operands = {{{0, 0}, Kind::PreserveLowBits, {}}};
    address.defs = {reg(2)};
    address.required_homes = {{2}};
    folded.defs = {reg(3)};
    folded.uses = {reg(1), reg(2)};
    folded.allocation_operands = {{{0, 1}, Kind::ReadAfterWrite, 0}};
    consume.uses = {narrow, reg(3)};
    auto& code = function.blocks.front().instructions;
    code = {input, extend, address, folded, consume};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.stack_home_interference = true;
    const auto file = tiny_file(3);
    const auto dead = native::build_allocation_problem(function, file, policy);
    bool ok = expect(dead.values[1].affinities == std::vector<std::uint32_t>{0} &&
                     std::ranges::find(dead.values[1].neighbors, 0) == dead.values[1].neighbors.end(),
                     "preserved low bits share storage with the live input");
    ok &= expect(dead.values[2].candidates.empty() &&
                 std::ranges::find(dead.values[3].neighbors, 2) != dead.values[3].neighbors.end(),
                 "a folded in-place update keeps its late input's home distinct");
    code.back().uses.push_back(reg(1));
    const auto live = native::build_allocation_problem(function, file, policy);
    ok &= expect(std::ranges::find(live.values[3].neighbors, 2) == live.values[3].neighbors.end(),
                 "a live accumulator selects the load-first form");
    return ok;
}

bool home_register_effect_test() {
    using machine::PhysicalRegisterId;
    native::RegisterFile file;
    file.units = {{{0}, 64, "integer"}, {{1}, 64, "integer"}, {{2}, 64, "integer"}};
    file.reserved = native::DenseSet(3);
    file.classes = {{{{0}, {1}, {2}}}};
    file.class_rules = {{machine::VirtualRegisterClass::Integer, 64, 64, 0}};
    const native::CallPreservation own{{0, 0, 0}};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    machine::Function f;
    f.virtual_registers.assign(3, machine::i64);
    f.virtual_register_classes.assign(3, machine::VirtualRegisterClass::Integer);
    machine::Instruction before, staged, after;
    before.defs = {reg(0), reg(1), reg(2)};
    staged.uses = {reg(0), reg(1)};
    staged.home_register_effects = {{{{0}}, {{0}}}};
    after.uses = {reg(2)};
    f.blocks.resize(1);
    f.blocks.front().instructions = {before, staged, after};
    auto resident = native::build_allocation_problem(f, file, policy);
    auto staged_problem = resident;
    f.virtual_register_assignments = {PhysicalRegisterId{1}, PhysicalRegisterId{2}, PhysicalRegisterId{0}};
    native::settle_home_register_effects(f, file, own, policy, resident);
    bool ok = expect(f.virtual_register_assignments[2] == PhysicalRegisterId{0},
                     "resident operand releases the staging unit");

    staged_problem.values[0].active = false;
    staged_problem.values[0].candidates.clear();
    f.virtual_register_assignments[0].reset();
    native::settle_home_register_effects(f, file, own, policy, staged_problem);
    ok &= expect(f.virtual_register_assignments[1] == PhysicalRegisterId{1} &&
                 f.virtual_register_assignments[2] == PhysicalRegisterId{2},
                 "whole-function coloring moves a neighbor to free a replacement color");

    // Each newly spilled value forces the next one to give up unit 0.
    // Reversed order exposes one conflict per withdrawal scan. Unrelated
    // values, and a value whose neighbor changes color, share these trials.
    constexpr unsigned n = 32;
    native::AllocationProblem chain;
    f.virtual_registers.assign(2 * n, machine::i64);
    f.virtual_register_classes.assign(2 * n, machine::VirtualRegisterClass::Integer);
    f.virtual_register_assignments.assign(2 * n, PhysicalRegisterId{0});
    f.virtual_register_assignments[0].reset();
    chain.values.resize(2 * n);
    chain.copies_of.resize(2 * n);
    for (unsigned i = 1; i < 2 * n; ++i) {
        auto& value = chain.values[i];
        value.active = true;
        value.forbidden = native::DenseSet(3);
        value.candidates = {{0}};
        if (i >= n) value.candidates.push_back({1});
    }
    for (unsigned i = n - 1; i; --i) {
        auto& effect = chain.home_effects.emplace_back();
        effect.units = native::DenseSet(3);
        effect.units.insert(0);
        effect.affected.insert(i);
        effect.triggers.push_back({i - 1});
    }
    chain.values[n - 1].neighbors = {n};
    chain.values[n].neighbors = {n - 1};
    f.virtual_register_assignments[n] = PhysicalRegisterId{1};
    unsigned priced = 0;
    policy.priority = native::AllocationPriority::Degree;
    policy.prioritize_spill_cost = true;
    // Count pricing once per choice, even if the first color wins
    // without comparing any alternatives.
    policy.encoding_cost = [](std::uint32_t, native::RegisterCandidate) { return 0U; };
    policy.copy_move_bytes = [&](std::uint32_t id) {
        if (id > n) ++priced;
        return 0U;
    };
    native::settle_home_register_effects(f, file, own, policy, chain);
    for (unsigned i = 0; i < 2 * n; ++i) {
        const auto color = f.virtual_register_assignments[i];
        ok &= expect(i < n ? !color : color == PhysicalRegisterId{0},
                     "withdrawal frees the old neighbor's color");
    }
    ok &= expect(priced && priced <= 2 * n, "a chain of withdrawals reprices only changed choices");
    return ok;
}

bool fixed_operands_test() {
    using Kind = machine::AllocationOperand::Kind;
    auto function = pressure_function(2, true);
    auto& code = function.blocks.front().instructions;
    machine::Instruction transport, tied, read;
    transport.defs = {phys(0)};
    transport.uses = {reg(0)};
    transport.allocation_operands = {{{0, 0}, Kind::StorageCopy, {}}};
    tied.defs = {reg(2)};
    tied.uses = {reg(1), phys(0)};
    tied.ties = {{0, 0}};
    read.uses = {reg(0), reg(1), reg(2)};
    code = {code[0], code[1], transport, tied, read};
    native::AllocationPolicy policy;
    policy.is_phi = is_phi;
    policy.track_fixed_operands = true;
    const auto file = tiny_file(3);
    const auto problem = native::build_allocation_problem(function, file, policy);
    return expect(!problem.reservations[0].contains(0) && problem.reservations[1].contains(0),
                  "a storage-preserving transport exempts only its own live source") &&
           expect(problem.reservations[2].contains(0),
                  "a destructive definition cannot take its distinct fixed input's storage");
}

bool fixed_boundary_verifier_test() {
    auto file = tiny_file(4);
    machine::Function function;
    function.virtual_registers.assign(2, machine::i64);
    function.virtual_register_classes.assign(2, machine::VirtualRegisterClass::Integer);
    function.virtual_register_assignments = {machine::PhysicalRegisterId{2}, machine::PhysicalRegisterId{3}};
    function.blocks.resize(1);
    auto& code = function.blocks.front().instructions;
    machine::Instruction capture;
    capture.kind = machine::InstructionKind::Copy;
    capture.uses = {phys(1)};
    capture.defs = {reg(0)};
    machine::Instruction next = capture;
    next.uses = {phys(0)};
    next.defs = {reg(1)};
    code = {capture, next};
    const auto verify = [&](const native::AllocationVerification& policy = {}) {
        std::ostringstream errors;
        Diagnostics diagnostics(errors);
        return native::verify_allocation(function, file, {{0, 0, 0, 0}}, is_phi, diagnostics, policy);
    };
    bool ok = expect(verify(), "sequential captures preserve the next ABI input");
    function.virtual_register_assignments[0] = machine::PhysicalRegisterId{0};
    ok &= expect(!verify(), "an early capture must not overwrite the next ABI input");
    function.virtual_register_assignments[0] = machine::PhysicalRegisterId{1};
    code[0].uses = {phys(2)};
    native::AllocationVerification policy;
    policy.physical_span = [](machine::Register reg) {
        return native::RegisterCandidate{static_cast<std::uint16_t>(reg.id),
            static_cast<std::uint16_t>(reg.id == 0 ? 2 : 1)};
    };
    ok &= expect(!verify(policy), "an early capture must preserve the odd half of a paired input");
    code[1] = {};
    auto& call = code[1];
    call.kind = machine::InstructionKind::Call;
    call.fixed_arguments = true;
    call.operands = {machine::RegisterOperand{reg(0)}, machine::RegisterOperand{phys(0)}};
    call.uses = {reg(0), phys(0)};
    code[0].uses = {phys(1)};
    ok &= expect(verify(), "selected call reads its fixed argument and allocated indirect target");
    std::swap(code[0].defs, code[0].clobbers);
    ok &= expect(!verify(), "a value must be defined before it is read");
    std::swap(code[0].defs, code[0].clobbers);
    call.operands[1] = machine::RegisterOperand{reg(1)};
    call.uses[1] = reg(1);
    ok &= expect(!verify(), "fixed argument must name the physical ABI endpoint");
    call.operands[1] = machine::RegisterOperand{phys(0)};
    call.uses[1] = phys(0);
    call.uses.pop_back();
    ok &= expect(!verify(), "a selected call must declare each physical argument read");
    call.uses = {reg(0), phys(0)};
    function.virtual_register_assignments[0] = machine::PhysicalRegisterId{0};
    ok &= expect(!verify(), "a selected argument must not alias the live indirect target");
    return ok;
}

bool preservation_test() {
    native::CallPreservation p{{64, 32, 0, 64}};
    const native::CallPreservation callee{{32, 32, 64, 0}};
    const auto saves = p.required_saves(callee);
    return expect(saves.contains(0) && !saves.contains(1) &&
                  !saves.contains(2) && saves.contains(3), "stronger contracts save the difference") &&
           expect(p.preserves({0}, 64) && !p.preserves({1}, 64) &&
                  p.preserves({1}, 32) && !p.preserves({2}, 64), "preserved view widths");
}
}
int main() { return liveness_test() && allocation_operands_test() && home_register_effect_test() && fixed_operands_test() && fixed_boundary_verifier_test() && reservation_test() && preservation_test() && register_file_test() && pair_candidate_test() && verifier_test() && phi_value_test() && dead_phi_test() && allocation_test() && constraint_test() && degree_eviction_test() && selection_inputs_test() && edge_program_cost_test() && common_copy_color_test() && overwritten_input_test() && exchanged_color_test() && endpoint_backedge_test() && shared_save_cost_test() && spill_priority_test() && loop_split_test() && rare_loop_use_test() && reload_delay_test() && split_region_test() && loop_reload_test() && spilled_join_test() && phi_entry_cost_test() && dispatch_split_test() && static_spill_test() && spill_footprint_test() && split_eviction_test() && phi_cycle_test(false) && phi_cycle_test(true) && wide_phi_spill_test() && mixed_phi_cycle_test(false) && mixed_phi_cycle_test(true) && unswappable_phi_cycle_test() && scratch_cycle_test() && lent_register_test() && loop_constant_test() && call_save_test() && parallel_verifier_test() && home_verifier_test() && spill_contract_test() && home_color_test() ? 0 : 1; }
