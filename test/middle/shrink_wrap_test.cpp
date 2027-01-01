// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/shrink_wrap.hpp"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <iostream>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace cross::machine;

constexpr TargetOpcodeId parameter_opcode{1};
constexpr TargetOpcodeId phi_opcode{2};
constexpr TargetOpcodeId add_opcode{3};

bool is_phi(const Instruction& instruction) {
    return instruction.opcode == phi_opcode;
}

bool is_parameter(const Instruction& instruction) {
    return instruction.opcode == parameter_opcode;
}

Register vreg(std::uint32_t id) {
    return Register::virtual_register({id}, i64);
}

// Builds a function whose blocks 0..n-1 have the given successors. A block
// without successors returns; the entry branches when it has two.
Function graph(std::initializer_list<std::vector<std::uint32_t>> edges) {
    Function function;
    function.source = {0};
    function.symbol = "shrink_wrap_test";
    function.abi = {0};
    function.entry = {0};
    std::uint32_t index = 0;
    for (const auto& successors : edges) {
        Block block;
        block.id = {index};
        block.reachable = true;
        for (const auto successor : successors) {
            block.successors.push_back({successor});
        }
        function.blocks.push_back(std::move(block));
        function.layout.push_back({index});
        ++index;
    }
    for (auto& block : function.blocks) {
        for (const auto successor : block.successors) {
            function.blocks[successor.value].predecessors.push_back(block.id);
        }
    }
    return function;
}

// Appends each block's terminator once its body is complete.
void terminate(Function& function) {
    for (auto& block : function.blocks) {
        Instruction terminator;
        if (block.successors.empty()) {
            terminator.kind = InstructionKind::Return;
        } else if (block.successors.size() == 1) {
            terminator.kind = InstructionKind::Branch;
            terminator.operands.push_back(BlockOperand{block.successors[0]});
        } else {
            terminator.kind = InstructionKind::ConditionalBranch;
            for (const auto successor : block.successors) {
                terminator.operands.push_back(BlockOperand{successor});
            }
        }
        block.instructions.push_back(std::move(terminator));
    }
}

void call(Function& function, std::uint32_t block,
          std::vector<Register> uses = {}) {
    Instruction instruction;
    instruction.kind = InstructionKind::Call;
    SymbolOperand callee;
    callee.name = "callee";
    instruction.operands.push_back(std::move(callee));
    instruction.uses = std::move(uses);
    function.blocks[block].instructions.push_back(std::move(instruction));
}

void use(Function& function, std::uint32_t block, Register value) {
    Instruction instruction;
    instruction.opcode = add_opcode;
    instruction.uses.push_back(value);
    function.blocks[block].instructions.push_back(std::move(instruction));
}

std::vector<bool> blocks(std::size_t count,
                         std::initializer_list<std::uint32_t> members) {
    std::vector<bool> result(count);
    for (const auto member : members) result[member] = true;
    return result;
}

bool expect(bool condition, std::string_view message) {
    if (condition) return true;
    std::cerr << "shrink-wrap test failed: " << message << '\n';
    return false;
}

// Whether verification rejects the function for its prologue placement.
bool rejected(const Function& function) {
    std::ostringstream text;
    cross::Diagnostics diagnostics(text);
    return !verify(function, diagnostics) &&
           text.str().find("shrink-wrapped prologue block") !=
               std::string::npos;
}

bool placed(const Function& function,
            std::initializer_list<std::uint32_t> needs,
            std::optional<std::uint32_t> expected) {
    const auto block =
        place_prologue(function, blocks(function.blocks.size(), needs));
    return expected ? block && block->value == *expected : !block;
}

constexpr TargetOpcodeId save_opcode{4};
constexpr TargetOpcodeId restore_opcode{5};
const Register stack_pointer = Register::physical_register({29}, i64);
const Register preserved = Register::physical_register({16}, i64);

// A frame program that saves and restores `preserved` in its slot.
void save_preserved(Function& function) {
    StackSlot slot;
    slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
    slot.kind = StackSlotKind::CalleeSave;
    slot.size = 8;
    slot.alignment = 8;
    slot.frame_offset = 8;
    slot.saved_register = preserved;
    function.stack_slots.push_back(slot);
    function.callee_saved_registers.push_back({preserved.id});
    FrameProgram program;
    program.stack_pointer = stack_pointer;
    program.stack_size = 16;
    FrameEffect save;
    save.operation = FrameOperation::Save;
    save.base = stack_pointer;
    save.transfers = {{preserved, 8, slot.id}};
    program.prologue.push_back(frame_instruction(save_opcode, save, {}));
    auto restore = save;
    restore.operation = FrameOperation::Restore;
    program.epilogue.push_back(frame_instruction(restore_opcode, restore, {}));
    function.frame.program = std::move(program);
}

// A call in `block` that changes `preserved`.
void clobbering_call(Function& function, std::uint32_t block) {
    call(function, block);
    function.blocks[block].instructions.back().clobbers = {preserved};
}

cross::native::ComponentRules rules() {
    cross::native::ComponentRules result;
    result.separable = [](PhysicalRegisterId reg) { return reg.value == preserved.id; };
    result.covers = [](PhysicalRegisterId reg) {
        return std::vector{FrameRegisterView{Register::physical_register(reg, {1})}};
    };
    result.is_phi = is_phi;
    return result;
}

bool transfers(const Instruction& instruction, FrameOperation operation) {
    return instruction.frame_effect && instruction.frame_effect->operation == operation &&
        instruction.frame_effect->transfers.size() == 1 &&
        instruction.frame_effect->transfers.front().reg == preserved;
}

// A component placement that verification rejects with `message`.
bool invalid(Function function, std::string_view message) {
    function.frame.components = {
        FrameComponent{preserved, preserved.mode.bits, rules().covers({preserved.id})}};
    function.frame.program->prologue.clear();
    function.frame.program->epilogue.clear();
    return invalid_components(function).find(message) != std::string::npos;
}

Instruction transfer_instruction(FrameOperation operation) {
    FrameEffect effect;
    effect.operation = operation;
    effect.base = stack_pointer;
    effect.transfers = {{preserved, 8, StackSlotId{0}}};
    return frame_instruction(operation == FrameOperation::Save ? save_opcode : restore_opcode,
                             effect, {});
}

void insert(Function& function, std::uint32_t block, std::size_t position,
            FrameOperation operation) {
    auto& instructions = function.blocks[block].instructions;
    instructions.insert(instructions.begin() + static_cast<std::ptrdiff_t>(position),
                        transfer_instruction(operation));
}

} // namespace

int main() {
    bool ok = true;

    // 0 -> {1 return, 2 call -> return}
    {
        auto function = graph({{1, 2}, {}, {}});
        call(function, 2);
        terminate(function);
        ok = expect(placed(function, {2}, 2), "early exit was not wrapped") &&
             ok;
        ok = expect(frame_blocks(function, is_phi) == blocks(3, {2}),
                    "a call did not need the frame") && ok;
        ok = expect(placed(function, {0, 2}, std::nullopt),
                    "a frame needed at entry was wrapped") && ok;
        function.frame.prologue_block = BlockId{2};
        ok = expect(framed_blocks(function) ==
                        std::vector<bool>{false, false, true},
                    "framed blocks differ") &&
             ok;
        {
            std::ostringstream text;
            cross::Diagnostics diagnostics(text);
            ok = expect(verify(function, diagnostics),
                        "valid placement was rejected") &&
                 ok;
        }
        function.frame.prologue_block = BlockId{0};
        ok = expect(rejected(function), "entry placement was accepted") && ok;
    }

    // A join reachable without the prologue raises it to the entry:
    // 0 -> {1 call, 2}; 1 -> 2 return.
    {
        auto function = graph({{1, 2}, {2}, {}});
        call(function, 1);
        terminate(function);
        ok = expect(placed(function, {1}, std::nullopt),
                    "a block reaching a join was wrapped") && ok;
        ok = expect(!valid_prologue_block(function, {1}),
                    "a non-dominating region was valid") && ok;
    }

    // The prologue leaves a loop for its preheader:
    // 0 -> {1 return, 2}; 2 -> 3; 3 -> {4, 5 return}; 4 call -> 3.
    {
        auto function = graph({{1, 2}, {}, {3}, {4, 5}, {3}, {}});
        call(function, 4);
        terminate(function);
        ok = expect(placed(function, {4}, 2),
                    "loop placement was not hoisted") &&
             ok;
        ok = expect(!valid_prologue_block(function, {3}) &&
                        !valid_prologue_block(function, {4}),
                    "a block on a cycle was valid") && ok;
        function.frame.prologue_block = BlockId{4};
        ok = expect(rejected(function), "loop placement was accepted") && ok;
    }

    // Several returns run the epilogue: 0 -> {1 return, 2 call}; 2 -> {3, 4}.
    {
        auto function = graph({{1, 2}, {}, {3, 4}, {}, {}});
        call(function, 2);
        terminate(function);
        ok = expect(placed(function, {2, 4}, 2),
                    "multiple returns were not wrapped") &&
             ok;
        function.frame.prologue_block = BlockId{2};
        ok = expect(framed_blocks(function) ==
                        std::vector<bool>{false, false, true, true, true},
                    "returns after the prologue were not framed") && ok;
    }

    // Wrapping is pointless when every return follows the prologue.
    {
        auto function = graph({{1}, {}});
        call(function, 1);
        terminate(function);
        ok = expect(placed(function, {1}, std::nullopt),
                    "an unavoidable prologue was moved") && ok;
    }

    // A PHI copies at the end of its predecessors: 0 -> {1, 2} -> 3.
    {
        auto function = graph({{1, 2}, {3}, {3}, {}});
        function.virtual_registers = {i64, i64, i64};
        function.virtual_register_classes.assign(
            3, VirtualRegisterClass::Integer);
        function.virtual_register_assignments = {PhysicalRegisterId{1},
                                                 PhysicalRegisterId{2},
                                                 PhysicalRegisterId{9}};
        function.rematerialized_immediates.resize(3);
        function.callee_saved_registers = {PhysicalRegisterId{9}};
        Instruction phi;
        phi.opcode = phi_opcode;
        phi.operands = {BlockOperand{{1}}, RegisterOperand{vreg(0)},
                        BlockOperand{{2}}, RegisterOperand{vreg(1)}};
        phi.uses = {vreg(0), vreg(1)};
        phi.defs = {vreg(2)};
        function.blocks[3].instructions.push_back(std::move(phi));
        terminate(function);
        ok = expect(frame_blocks(function, is_phi) == blocks(4, {1, 2}),
                    "a preserved PHI result did not need its predecessors") &&
             ok;
    }

    // A parameter live across a call below one branch is split there:
    // 0 -> {1 return v0, 2 call; use v0}.
    {
        auto function = graph({{1, 2}, {}, {}});
        function.virtual_registers = {i64};
        function.virtual_register_classes = {VirtualRegisterClass::Integer};
        function.virtual_register_assignments.resize(1);
        function.rematerialized_immediates.resize(1);
        StackSlot home;
        home.id = {0};
        home.kind = StackSlotKind::Spill;
        home.size = 8;
        home.alignment = 8;
        home.spill_for = VirtualRegisterId{0};
        function.stack_slots.push_back(home);
        Instruction parameter;
        parameter.opcode = parameter_opcode;
        parameter.defs = {vreg(0)};
        function.blocks[0].instructions.push_back(std::move(parameter));
        use(function, 1, vreg(0));
        call(function, 2);
        use(function, 2, vreg(0));
        terminate(function);
        ok = expect(split_entry_parameters(function, is_parameter, is_phi),
                    "a call-crossing parameter was not split") && ok;
        const auto& top = function.blocks[2].instructions.front();
        ok = expect(top.kind == InstructionKind::Copy &&
                        top.defs == std::vector{vreg(1)} &&
                        top.uses == std::vector{vreg(0)},
                    "the split copy is not at the top of its successor") && ok;
        ok = expect(function.blocks[2].instructions[2].uses ==
                            std::vector{vreg(1)} &&
                        function.blocks[1].instructions[0].uses ==
                            std::vector{vreg(0)},
                    "uses were not renamed below the copy only") && ok;
        ok = expect(function.stack_slots.size() == 2 &&
                        function.stack_slots[1].spill_for &&
                        function.stack_slots[1].spill_for->value == 1,
                    "the copy has no spill home") && ok;
    }

    // A use in a join keeps the parameter whole:
    // 0 -> {1 call, 2}; 1 -> 2; 2 uses v0.
    {
        auto function = graph({{1, 2}, {2}, {}});
        function.virtual_registers = {i64};
        function.virtual_register_classes = {VirtualRegisterClass::Integer};
        function.virtual_register_assignments.resize(1);
        function.rematerialized_immediates.resize(1);
        Instruction parameter;
        parameter.opcode = parameter_opcode;
        parameter.defs = {vreg(0)};
        function.blocks[0].instructions.push_back(std::move(parameter));
        call(function, 1);
        use(function, 2, vreg(0));
        terminate(function);
        ok = expect(!split_entry_parameters(function, is_parameter, is_phi),
                    "a parameter used in a join was split") && ok;
    }

    // A call that changes the preserved register only on a cold path:
    // 0 -> {1, 2}; 1 calls -> 2; 2 returns.
    {
        auto function = graph({{1, 2}, {2}, {}});
        clobbering_call(function, 1);
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 8, 64};
        ok = expect(wrap_components_separately(function, frequency, rules()),
                    "a register needed on a cold path stayed in the prologue") && ok;
        const auto& cold = function.blocks[1].instructions;
        ok = expect(function.frame.components.size() == 1 &&
                        function.frame.program->prologue.empty() &&
                        function.frame.program->epilogue.empty() &&
                        cold.size() == 4 && transfers(cold[0], FrameOperation::Save) &&
                        transfers(cold[2], FrameOperation::Restore) &&
                        function.blocks[0].instructions.size() == 1 &&
                        function.blocks[2].instructions.size() == 1,
                    "the cold path does not save and restore around its call") && ok;
        ok = expect(invalid_components(function).empty(),
                    "verification rejects a valid separate placement") && ok;
        ok = expect(component_entry_states(function) ==
                        std::vector<std::vector<std::size_t>>{{}, {}, {}},
                    "no block should start with the register saved") && ok;
    }
    // The cheapest region for each of two calls starts at the same cold
    // block. Merge the regions and restore only after the second call.
    {
        auto function = graph({{1, 6}, {2, 2}, {3}, {4}, {5}, {6}, {}});
        function.blocks[2].predecessors.resize(1);
        clobbering_call(function, 2);
        clobbering_call(function, 4);
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 8, 20, 20, 20, 20, 64};
        ok = expect(wrap_components_separately(function, frequency, rules()) &&
                        transfers(function.blocks[1].instructions.front(), FrameOperation::Save) &&
                        function.blocks[2].instructions.size() == 2 &&
                        function.blocks[3].instructions.size() == 1 &&
                        function.blocks[4].instructions.size() == 3 &&
                        transfers(function.blocks[4].instructions[1], FrameOperation::Restore) &&
                        invalid_components(function).empty(),
                    "overlapping call regions did not share a save and restore") && ok;
    }
    // A more distant head can tie a local save and restore across a split
    // and rejoin. Each group keeps its lowest head.
    {
        auto function = graph({{1, 7}, {2, 3}, {4}, {4}, {5}, {6}, {7}, {}});
        clobbering_call(function, 1);
        clobbering_call(function, 5);
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 16, 8, 8, 16, 16, 16, 64};
        ok = expect(wrap_components_separately(function, frequency, rules()) &&
                        transfers(function.blocks[1].instructions.front(), FrameOperation::Save) &&
                        transfers(function.blocks[5].instructions.front(), FrameOperation::Save) &&
                        invalid_components(function).empty(),
                    "tied component placements did not keep their lowest heads") && ok;
    }
    // The same call in a hot loop keeps the save in the prologue:
    // 0 -> 1; 1 -> {2, 3}; 2 calls -> 1; 3 returns.
    {
        auto function = graph({{1}, {2, 3}, {1}, {}});
        clobbering_call(function, 2);
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 512, 448, 64};
        ok = expect(!wrap_components_separately(function, frequency, rules()) &&
                        function.frame.components.empty() &&
                        function.frame.program->prologue.size() == 1,
                    "a register needed in a hot loop left the prologue") && ok;
    }
    // A call on some passes of a loop on a cold path: saving around the
    // loop costs less than saving on each of those passes, which costs less
    // than the prologue. 0 -> {1, 6}; 1 -> 2; 2 -> {3, 5}; 3 -> {4, 2};
    // 4 calls -> 2; 5 -> 6; 6 returns.
    {
        auto function = graph({{1, 6}, {2}, {3, 5}, {4, 2}, {2}, {6}, {}});
        clobbering_call(function, 4);
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 32, 256, 224, 40, 32, 64};
        ok = expect(wrap_components_separately(function, frequency, rules()) &&
                        transfers(function.blocks[1].instructions.front(),
                                  FrameOperation::Save) &&
                        transfers(function.blocks[5].instructions.front(),
                                  FrameOperation::Restore) &&
                        function.blocks[4].instructions.size() == 2 &&
                        invalid_components(function).empty(),
                    "a register needed on some passes of a loop is not saved "
                    "around the loop") && ok;
    }
    // Skipping the register on a rare path saves less than the restore
    // that each of the two returns below its value then needs weighs:
    // 0 -> {1, 4}; 1 writes -> {2, 3}; 2 and 3 read and return; 4 returns.
    for (const std::uint64_t weight : {std::uint64_t{0}, std::uint64_t{8}}) {
        auto function = graph({{1, 4}, {2, 3}, {}, {}, {}});
        Instruction write;
        write.opcode = add_opcode;
        write.defs = {preserved};
        function.blocks[1].instructions.push_back(write);
        use(function, 2, preserved);
        use(function, 3, preserved);
        terminate(function);
        save_preserved(function);
        auto weighed = rules();
        weighed.instruction_weight = weight;
        const std::vector<std::uint64_t> frequency{64, 62, 31, 31, 2};
        ok = expect(wrap_components_separately(function, frequency, weighed) == (weight == 0),
                    weight == 0 ? "a cheaper placement stayed in the prologue"
                                : "a placement that adds code saved less than it weighs") && ok;
    }
    // A call on the hot path keeps only the low word of the register: it
    // changes the register when the function keeps all of it, and not when
    // the function keeps only that word.
    // 0 calls -> {1, 2}; 1 calls -> 2; 2 returns.
    for (const std::uint16_t kept : {std::uint16_t{0}, std::uint16_t{32}}) {
        auto function = graph({{1, 2}, {2}, {}});
        call(function, 0);
        function.blocks[0].instructions.back().call_preserved_views = {
            Register::physical_register({preserved.id}, {32})};
        clobbering_call(function, 1);
        terminate(function);
        save_preserved(function);
        auto partial = rules();
        partial.kept_bits = [&](PhysicalRegisterId) { return kept; };
        const std::vector<std::uint64_t> frequency{64, 8, 64};
        const bool wrapped = wrap_components_separately(function, frequency, partial);
        ok = expect(wrapped == (kept == 32) && invalid_components(function).empty(),
                    kept == 32 ? "a call that keeps the kept word needed the register"
                               : "a call that keeps half the register missed it") && ok;
    }
    // A PHI reads at the end of the predecessor. The value of block 1 lives
    // until there, although another PHI of the join takes its register:
    // 0 -> {1, 4}; 1 writes -> 2 -> 3; 3 joins, returns.
    {
        auto function = graph({{1, 4}, {2}, {3}, {}, {}});
        Instruction write;
        write.opcode = add_opcode;
        write.defs = {preserved};
        function.blocks[1].instructions.push_back(write);
        const auto other = Register::physical_register({5}, i64);
        for (const auto& [target, source] : {std::pair{preserved, other}, std::pair{other, preserved}}) {
            Instruction phi;
            phi.opcode = phi_opcode;
            phi.defs = {target};
            phi.operands = {BlockOperand{{2}}, RegisterOperand{source}};
            function.blocks[3].instructions.push_back(phi);
        }
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 8, 8, 8, 64};
        ok = expect(wrap_components_separately(function, frequency, rules()) &&
                        transfers(function.blocks[1].instructions.front(), FrameOperation::Save) &&
                        function.blocks[1].instructions.size() == 3 &&
                        function.blocks[2].instructions.size() == 1 &&
                        transfers(function.blocks[3].instructions[2], FrameOperation::Restore) &&
                        invalid_components(function).empty(),
                    "a PHI's write hid what another PHI of its block reads") && ok;
    }
    // A value that lives from the cold path into the join keeps the whole
    // function as its region: 0 -> {1, 2}; 1 writes -> 2; 2 reads, returns.
    {
        auto function = graph({{1, 2}, {2}, {}});
        Instruction write;
        write.opcode = add_opcode;
        write.defs = {preserved};
        function.blocks[1].instructions.push_back(write);
        use(function, 2, preserved);
        terminate(function);
        save_preserved(function);
        const std::vector<std::uint64_t> frequency{64, 8, 64};
        ok = expect(!wrap_components_separately(function, frequency, rules()),
                    "a register live into a join was wrapped separately") && ok;
    }
    // Verification of hand-placed saves and restores.
    {
        auto base = graph({{1, 2}, {2}, {}});
        clobbering_call(base, 1);
        terminate(base);
        save_preserved(base);
        auto outside = base;
        ok = expect(invalid(outside, "outside the blocks that save it"),
                    "a call that changes an unsaved register was accepted") && ok;
        auto unrestored = base;
        insert(unrestored, 1, 0, FrameOperation::Save);
        ok = expect(invalid(unrestored, "paths disagree"),
                    "a save on one path that reaches a join was accepted") && ok;
        auto twice = base;
        insert(twice, 0, 0, FrameOperation::Save);
        insert(twice, 1, 0, FrameOperation::Save);
        ok = expect(invalid(twice, "saved twice"), "a second save was accepted") && ok;
        auto returning = base;
        insert(returning, 0, 0, FrameOperation::Save);
        ok = expect(invalid(returning, "unrestored"),
                    "a return with the register saved was accepted") && ok;
        auto live = graph({{1, 2}, {2}, {}});
        Instruction write;
        write.opcode = add_opcode;
        write.defs = {preserved};
        live.blocks[1].instructions.push_back(write);
        use(live, 2, preserved);
        terminate(live);
        save_preserved(live);
        insert(live, 1, 0, FrameOperation::Save);
        insert(live, 1, 2, FrameOperation::Restore);
        ok = expect(invalid(live, "while a value lives in it"),
                    "a restore before a later read was accepted") && ok;
        auto valid = base;
        insert(valid, 1, 0, FrameOperation::Save);
        insert(valid, 1, 2, FrameOperation::Restore);
        valid.frame.components = {
            FrameComponent{preserved, preserved.mode.bits, rules().covers({preserved.id})}};
        valid.frame.program->prologue.clear();
        valid.frame.program->epilogue.clear();
        ok = expect(invalid_components(valid).empty(),
                    "a valid hand placement was rejected") && ok;
    }
    {
        // One skipped arm of each diamond, the second in a loop.
        auto function = graph({{1, 2}, {2}, {3, 4}, {4}, {2, 5}, {}});
        call(function, 1);
        call(function, 3);
        terminate(function);
        save_preserved(function);
        function.blocks[0].prediction = cross::BranchPrediction{1, 2, cross::branch_certain / 100};
        function.blocks[2].prediction = cross::BranchPrediction{3, 4, cross::branch_certain / 100};
        function.blocks[4].prediction = cross::BranchPrediction{2, 5, 7 * cross::branch_certain / 8};
        const auto needs = frame_blocks(function, is_phi);
        ok = expect(!cross::native::wrap_frame_regions(function, needs, true, rules()),
                    "a size goal duplicated the frame") && ok;
        ok = expect(cross::native::wrap_frame_regions(function, needs, false, rules()) &&
                    framed_blocks(function) == blocks(6, {1, 3}) &&
                    invalid_components(function).empty(), "two disjoint frame regions") && ok;
        auto missing = function;
        missing.frame.early_epilogues.clear();
        ok = expect(invalid_components(missing).find("paths disagree") != std::string::npos,
                    "a join may not mix framed and frameless paths") && ok;
        auto twice = function;
        twice.frame.other_prologues.push_back({0});
        ok = expect(invalid_components(twice).find("twice") != std::string::npos,
                    "a path may not enter the frame twice") && ok;
        auto outside = function;
        outside.blocks[5].instructions.front().operands.emplace_back(StackSlotOperand{{0}, 0, i64});
        ok = expect(invalid_components(outside).find("outside") != std::string::npos,
                    "a slot was accessible after tearing down the frame") && ok;
        auto edge = function;
        Instruction move;
        move.operands.emplace_back(StackSlotOperand{{0}, 0, i64});
        edge.blocks[2].edge_programs.push_back({BlockId{4}, {move}});
        ok = expect(invalid_components(edge).find("outside") != std::string::npos,
                    "an unframed edge accessed the frame") && ok;
        auto duplicate = function;
        duplicate.frame.other_prologues.push_back(*function.frame.prologue_block);
        ok = expect(invalid_components(duplicate).find("duplicate") != std::string::npos,
                    "a block had two frame setups") && ok;
    }
    return ok ? 0 : 1;
}
