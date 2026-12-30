// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pass.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/partition.hpp"

#include <iostream>
#include <sstream>
#include <string_view>

namespace {

using namespace cross;

bool expect(bool condition, std::string_view message) {
    if (condition)
        return true;
    std::cerr << "machine transform test: " << message << '\n';
    return false;
}

machine::Register reg(std::uint32_t id) {
    return machine::Register::virtual_register({id}, machine::i64);
}

machine::Function function_with_registers(std::size_t count) {
    machine::Function function;
    function.entry = {0};
    function.virtual_registers.assign(count, machine::i64);
    function.virtual_register_classes.assign(
        count, machine::VirtualRegisterClass::Integer);
    machine::Block entry;
    entry.id = {0};
    entry.reachable = true;
    function.blocks.push_back(std::move(entry));
    function.layout.push_back({0});
    return function;
}

machine::Instruction target(std::uint32_t opcode,
                            std::initializer_list<machine::Register> defs,
                            std::initializer_list<machine::Register> uses) {
    machine::Instruction instruction;
    instruction.kind = machine::InstructionKind::Target;
    instruction.opcode = opcode;
    instruction.defs = defs;
    instruction.uses = uses;
    for (const auto use : uses) {
        instruction.operands.emplace_back(machine::RegisterOperand{use});
    }
    return instruction;
}

machine::Function partition_fixture(const std::vector<std::vector<std::uint32_t>>& cfg,
                                    const std::vector<sample::BlockCount>& counts) {
    machine::Function function;
    function.blocks.resize(cfg.size());
    for (std::uint32_t id = 0; id < cfg.size(); ++id) {
        auto& block = function.blocks[id];
        block.id = {id};
        block.reachable = true;
        block.count = counts[id];
        block.instructions.assign(3, target(1, {}, {}));
        auto& end = block.instructions.back();
        switch (cfg[id].size()) {
        case 0: end.kind = machine::InstructionKind::Return; break;
        case 1: end.kind = machine::InstructionKind::Branch; break;
        case 2: end.kind = machine::InstructionKind::ConditionalBranch; break;
        default: end.kind = machine::InstructionKind::IndirectBranch; break;
        }
        for (const auto next : cfg[id]) {
            block.successors.push_back({next});
            function.blocks[next].predecessors.push_back({id});
            end.operands.emplace_back(machine::BlockOperand{{next}});
        }
        function.layout.push_back({id});
    }
    return function;
}

bool machine_pass_test() {
    using namespace machine;
    auto function = partition_fixture({{1, 2}, {3}, {3}, {}}, std::vector<sample::BlockCount>(4));
    function.symbol = "diamond";
    function.abi = {0};
    function.virtual_registers.assign(4, i64);
    function.virtual_register_classes.assign(4, VirtualRegisterClass::Integer);
    function.virtual_register_assignments.resize(4);
    function.rematerialized_immediates.resize(4);
    for (auto& block : function.blocks) {
        block.instructions.back().opcode = {};
        block.instructions.erase(block.instructions.begin(), block.instructions.begin() + 2);
    }
    auto& left = function.blocks[1].instructions;
    auto& right = function.blocks[2].instructions;
    auto& join = function.blocks[3].instructions;
    left.insert(left.begin(), target(1, {reg(0)}, {}));
    right.insert(right.begin(), target(1, {reg(1)}, {}));
    auto phi = target(2, {reg(2)}, {reg(0), reg(1)});
    phi.operands = {BlockOperand{{1}}, RegisterOperand{reg(0)},
                    BlockOperand{{2}}, RegisterOperand{reg(1)}};
    join.insert(join.begin(), phi);
    const auto check = [&](std::string_view expected) {
        std::ostringstream text;
        Diagnostics diagnostics(text);
        const bool valid = native::verify_machine_pass(function,
            [](const Instruction& op) { return op.opcode.value == 2; }, true, diagnostics);
        return expect(valid == expected.empty() && text.str().find(expected) != std::string::npos,
                      expected.empty() ? "valid machine phi" : expected);
    };
    bool ok = check("");
    {
        std::ostringstream report;
        Diagnostics errors(report);
        ok &= expect(!native::verify_machine_pass(function,
                         [](const Instruction& op) { return op.opcode.value == 2; }, true, errors,
                         [](const Function&, const Instruction& op) { return op.opcode.value != 2; }) &&
                         report.str().find("invalid register operands") != std::string::npos,
                     "target operand constraints should be checked between passes");
    }
    struct TraceInfo {
        native::TargetMachinePassId id;
        native::MachineStage stage;
        std::string_view name;
    };
    ok &= expect(sizeof(native::MachinePassInfo) == sizeof(TraceInfo),
                 "verification must not enlarge the pass descriptor");
    struct Inactive final : native::MachinePassObserver {
        mutable bool called{};
        bool active() const override { return false; }
        void begin(std::span<const native::MachinePassInfo>, const Function&) const override {
            called = true;
        }
        void after(const native::MachinePassInfo&, const Function&, bool, bool) const override {
            called = true;
        }
    } inactive;
    native::MachineFunctionPassManager passes;
    passes.add({}, [](Function&) { return true; });
    std::ostringstream text;
    Diagnostics diagnostics(text);
    ok &= expect(passes.run(function, inactive, diagnostics,
                           [](const Instruction& op) { return op.opcode.value == 2; }) &&
                 !inactive.called && !diagnostics.errors(), "run without machine tracing");
    join.front().operands[2] = BlockOperand{{1}};
    ok &= check("phi predecessor");
    join.front() = phi;
    std::swap(join.front().operands[0], join.front().operands[2]);
    ok &= check("does not dominate");
    join.front() = phi;
    function.virtual_register_classes[1] = VirtualRegisterClass::Floating;
    ok &= check("width or class");
    function.virtual_register_classes[1] = VirtualRegisterClass::Integer;
    auto tied = target(1, {reg(3)}, {reg(2)});
    tied.ties.push_back({0, 0});
    join.insert(join.begin() + 1, tied);
    ok &= check("");
    auto view = reg(2);
    view.mode = i32;
    join[1].operands.emplace_back(RegisterOperand{view});
    ok &= check("register operand disagrees");
    join[1].operands.clear();
    function.virtual_register_classes[3] = VirtualRegisterClass::Floating;
    ok &= check("tied machine operands");
    join.erase(join.begin() + 1);
    right.insert(right.begin(), target(1, {}, {reg(1)}));
    ok &= check("does not dominate");
    right.erase(right.begin() + 1);
    ok &= check("has no definition");
    return ok;
}

bool cold_partition_test() {
    bool ok = true;
    native::PartitionPolicy policy;
    policy.long_conditional_branches = true;
    auto sparse = partition_fixture({{1}, {2}, {2, 3}, {}},
        {{0, true}, {}, {1068, true}, {1, true}});
    native::partition_cold_blocks(sparse, policy);
    ok &= expect(sparse.blocks[1].cold && !sparse.blocks[2].cold,
                 "a once-entered setup stays cold beside a counted loop with a zero head");

    auto bridge = partition_fixture({{1, 2, 4}, {3}, {}, {}, {}},
        {{200, true}, {0, true}, {110, true}, {90, true}, {0, true}});
    native::partition_cold_blocks(bridge, policy);
    ok &= expect(!bridge.blocks[1].cold && bridge.blocks[4].cold,
                 "a measured partial branch keeps an intervening zero hot and leaves an error cold");

    auto inline_loop = partition_fixture({{1, 2, 4}, {}, {2, 3}, {}, {}},
        {{200, true}, {195, true}, {0, false, 20}, {5, true}, {0, true}});
    native::partition_cold_blocks(inline_loop, policy);
    ok &= expect(!inline_loop.blocks[2].cold && inline_loop.blocks[4].cold,
                 "a recovered loop count keeps a frequently iterated minor arm hot");

    auto retry = partition_fixture({{1, 3}, {1, 2}, {}, {}},
        {{200, true}, {}, {80, true}, {120, true}});
    retry.blocks[1].instructions.front().kind = machine::InstructionKind::Call;
    native::partition_cold_blocks(retry, policy);
    ok &= expect(!retry.blocks[1].cold,
                 "a zero-count retry block carries the fitted flow of the preceding branch");

    return ok;
}

bool loop_constant_pressure_test() {
    native::LoopConstantPolicy policy;
    policy.is_constant = [](const auto& i) { return i.opcode.value == 10 || i.opcode.value == 11; };
    policy.is_phi = [](const auto& i) { return i.opcode.value == 20; };
    policy.bank = [](auto) { return 0U; };
    bool ok = true;
    for (unsigned capacity : {2U, 3U}) {
        auto f = function_with_registers(5);
        f.blocks.resize(5);
        for (std::uint32_t b = 0; b < 5; ++b) f.blocks[b].id = {b};
        const auto edge = [&](std::uint32_t from, std::uint32_t to) {
            f.blocks[from].successors.push_back({to});
            f.blocks[to].predecessors.push_back({from});
        };
        edge(0, 1); edge(1, 1); edge(1, 2); edge(2, 3); edge(3, 3); edge(3, 4);
        machine::Instruction branch, cond;
        branch.kind = machine::InstructionKind::Branch;
        cond.kind = machine::InstructionKind::ConditionalBranch;
        f.blocks[0].instructions = {branch};
        f.blocks[1].instructions = {target(10, {reg(0)}, {}), target(10, {reg(1)}, {}),
                                    target(30, {}, {reg(0), reg(1)}), cond};
        f.blocks[2].instructions = {branch};
        f.blocks[3].instructions = {target(31, {reg(3)}, {}), target(11, {reg(2)}, {}),
                                    target(32, {}, {reg(2)}), cond};
        auto phi = target(20, {reg(4)}, {reg(1)});
        phi.operands.insert(phi.operands.begin(), machine::BlockOperand{{3}});
        f.blocks[4].instructions = {phi};
        if (capacity == 3) f.blocks[4].instructions.push_back(target(33, {}, {reg(0)}));

        policy.capacity = {capacity};
        ok &= expect(native::hoist_loop_constants(f, policy) &&
                     f.blocks[0].instructions.size() == 2 &&
                     f.blocks[1].instructions.front().uses == std::vector{reg(0), reg(0)} &&
                     f.blocks[4].instructions.front().uses == std::vector{reg(0)},
                     "merged loop constants must reach local reads and the later PHI edge");
        // The merged value crosses the second loop. Its later PHI read
        // needs one color, and the dead definition needs another.
        ok &= expect(f.blocks[2].instructions.size() == (capacity == 3 ? 2U : 1U),
                     "the second hoist must count the merged live range exactly once");
    }
    return ok;
}

bool physical_copy_test() {
    using Kind = machine::InstructionKind;
    const auto a = machine::Register::physical_register({0}, machine::i64);
    const auto b = machine::Register::physical_register({1}, machine::i64);
    const auto c = machine::Register::physical_register({2}, machine::i64);
    const auto low = machine::Register::physical_register({1}, machine::i32);
    const auto copy = [](machine::Register to, machine::Register from) {
        machine::Instruction i;
        i.kind = Kind::Copy;
        i.defs = {to};
        i.uses = {from};
        return i;
    };
    auto function = partition_fixture({{2}, {0, 2}, {}}, {{}, {}, {}});
    function.entry = {1};
    auto& code = function.blocks[1].instructions;
    auto implicit = target(1, {}, {});
    implicit.clobbers = {a};
    code = {copy(b, a), target(1, {c}, {}), copy(b, a), copy(c, b), copy(a, c),
            target(1, {c, low}, {}), copy(a, b), implicit, copy(a, b)};
    function.blocks[0].instructions = {copy(b, a), target(1, {b}, {})};
    function.blocks[2].instructions = {copy(b, a)};
    const auto plain = [](const auto& i) { return i.kind == Kind::Copy; };
    const auto never = [](const auto&) { return false; };
    native::elide_redundant_physical_copies(function, {3, plain, never});
    auto regional = partition_fixture({{1}, {2}, {}}, {{}, {}, {}});
    regional.blocks[0].instructions = {copy(b, a), copy(c, a)};
    regional.blocks[1].instructions = {copy(b, a), copy(c, a)};
    regional.blocks[2].instructions = {copy(b, a), copy(c, a)};
    regional.frame.program.emplace();
    regional.frame.program->prologue = {target(1, {c}, {})};
    regional.frame.program->epilogue = {target(1, {b}, {})};
    regional.frame.prologue_block = machine::BlockId{1};
    regional.frame.early_epilogues = {{1}};
    native::elide_redundant_physical_copies(regional, {3, plain, never});

    // A word copy zeroes the upper half, so only a repeated one is redundant.
    // A virtual definition writes the register it was assigned; a marker
    // writes nothing.
    const auto word = [](machine::Register reg) { reg.mode = machine::i32; return reg; };
    auto words = partition_fixture({{}}, {{}});
    words.virtual_registers = {machine::i64};
    words.virtual_register_assignments = {machine::PhysicalRegisterId{1}};
    auto& steps = words.blocks[0].instructions;
    steps = {copy(word(b), word(a)), copy(a, b), copy(word(b), word(a)), target(2, {reg(0)}, {b}),
             copy(word(b), word(a)), target(1, {reg(0)}, {}), copy(word(b), word(a)), copy(word(b), word(b))};
    native::PhysicalCopyPolicy policy{3};
    policy.full_copy = [&](const auto& i) { return plain(i) && i.defs.front().mode == machine::i64; };
    policy.extending_copy = [&](const auto& i) { return plain(i) && i.defs.front().mode == machine::i32; };
    policy.barrier = never;
    policy.marker = [](const auto& i) { return i.opcode.value == 2; };
    policy.elide = [](auto& i) { i.kind = Kind::ImplicitDef; };
    native::elide_redundant_physical_copies(words, policy);
    const auto dropped = [&](std::size_t i) { return steps[i].kind == Kind::ImplicitDef; };
    return expect(!dropped(0) && !dropped(1) && dropped(2) && dropped(4) && !dropped(6) && dropped(7),
                  "a word copy repeats only while its register keeps the extended value") &&
           expect(regional.blocks[1].instructions[0].uses.front() == b &&
                  regional.blocks[1].instructions[1].uses.front() == a &&
                  regional.blocks[2].instructions[0].uses.front() == a &&
                  regional.blocks[2].instructions[1].uses.front() == c,
                  "a frame boundary must invalidate exactly the registers it writes") &&
           expect(code[2].uses.front() == b && code[4].uses.front() == a,
                  "repeat and transitive copies should become self copies") &&
           expect(code[6].uses.front() == b && code[8].uses.front() == b,
                  "partial definitions and implicit writes must break equality") &&
           expect(function.blocks[0].instructions[0].uses.front() == b &&
                  function.blocks[2].instructions[0].uses.front() == a,
                  "only a single predecessor can supply a copy");
}

bool copy_propagation_test() {
    auto function = function_with_registers(4);
    auto source = target(10, {reg(0)}, {});
    source.has_side_effects = true;
    auto copy = target(1, {reg(1)}, {reg(0)});
    auto consumer = target(11, {reg(2)}, {reg(1)});
    consumer.live_across_call = {reg(1)};
    auto incompatible = target(1, {reg(3)}, {reg(0)});
    function.virtual_register_classes[3] =
        machine::VirtualRegisterClass::Floating;
    function.blocks[0].instructions = {source, copy, consumer, incompatible};

    const auto is_copy = [](const machine::Instruction& instruction) {
        return instruction.opcode == machine::TargetOpcodeId{1};
    };
    bool ok = true;
    ok &= expect(native::propagate_virtual_register_copies(function, is_copy),
                 "compatible copy should be propagated");
    const auto& instructions = function.blocks[0].instructions;
    ok &= expect(instructions.size() == 3,
                 "only the compatible copy should be removed");
    ok &= expect(
        instructions[1].uses == std::vector{reg(0)} &&
            instructions[1].live_across_call == std::vector{reg(0)} &&
            std::get<machine::RegisterOperand>(instructions[1].operands.front())
                    .value == reg(0),
        "all use-like copy references should be rewritten");
    ok &= expect(instructions.back().defs.front() == reg(3),
                 "cross-register-class copy must remain explicit");
    return ok;
}

bool spill_forwarding_test() {
    const machine::StackSlotOperand home{{0}, 0, machine::i64};
    const auto store = [&](machine::Register source) {
        auto instruction = target(20, {}, {source});
        instruction.operands.insert(instruction.operands.begin(), home);
        instruction.may_store = instruction.has_side_effects = true;
        return instruction;
    };
    const auto load = [&](machine::Register destination) {
        auto instruction = target(21, {destination}, {});
        instruction.operands = {home};
        instruction.may_load = true;
        return instruction;
    };
    native::SpillForwardingPolicy policy;
    policy.access = [](const auto& instruction) -> std::optional<native::SpillAccess> {
        if (instruction.opcode != machine::TargetOpcodeId{20} &&
            instruction.opcode != machine::TargetOpcodeId{21}) return std::nullopt;
        const bool read = instruction.may_load;
        return native::SpillAccess{
            std::get<machine::StackSlotOperand>(instruction.operands.front()),
            (read ? instruction.defs : instruction.uses).front(), read};
    };
    policy.invalidates = [](const auto& instruction, const auto& stored) {
        for (const auto* writes : {&instruction.defs, &instruction.clobbers})
            for (const auto reg : *writes)
                if (reg.id == stored.value.id) return true;
        return instruction.may_store || instruction.kind == machine::InstructionKind::Call;
    };
    const auto diamond = [&] {
        auto function = function_with_registers(5);
        function.blocks.resize(4);
        for (std::uint32_t i = 0; i < 4; ++i) function.blocks[i].id = {i};
        function.blocks[0].successors = {{1}, {2}};
        function.blocks[1].predecessors = function.blocks[2].predecessors = {{0}};
        function.blocks[1].successors = function.blocks[2].successors = {{3}};
        function.blocks[3].predecessors = {{1}, {2}};
        function.blocks[0].instructions = {store(reg(0)), load(reg(1))};
        function.blocks[3].instructions = {load(reg(2))};
        return function;
    };
    bool ok = true;
    auto function = diamond();
    ok &= expect(native::forward_spill_loads(function, policy) &&
                 function.blocks[0].instructions[1].kind == machine::InstructionKind::Copy &&
                 function.blocks[3].instructions[0].uses == std::vector{reg(0)} &&
                 !function.blocks[3].instructions[0].may_load,
                 "a stored value should forward within a block and through both branch arms");
    for (const auto& kill : {target(22, {reg(0)}, {}), store(reg(3))}) {
        function = diamond();
        function.blocks[1].instructions = {kill};
        (void)native::forward_spill_loads(function, policy);
        ok &= expect(function.blocks[3].instructions[0].may_load,
                     "a register or home write on either incoming path must stop forwarding");
    }
    function = diamond();
    function.blocks[1].instructions = {store(reg(0))};
    function.blocks[2].instructions = {store(reg(3))};
    (void)native::forward_spill_loads(function, policy);
    ok &= expect(function.blocks[3].instructions[0].may_load,
                 "different stored registers at a join must not forward");
    function = diamond();
    auto& narrow = std::get<machine::StackSlotOperand>(
        function.blocks[3].instructions[0].operands[0]);
    narrow.mode = machine::i32;
    (void)native::forward_spill_loads(function, policy);
    ok &= expect(function.blocks[3].instructions[0].may_load,
                 "a different access width must keep its reload");
    function = diamond();
    function.virtual_register_classes[2] = machine::VirtualRegisterClass::Floating;
    (void)native::forward_spill_loads(function, policy);
    ok &= expect(function.blocks[3].instructions[0].may_load,
                 "forwarding must preserve the register bank");
    // Discover the latch only after the header's provisional facts, then
    // iterate until a back-edge clobber has reached the header.
    function = diamond();
    function.blocks[0].successors = {{1}};
    function.blocks[1].predecessors = {{0}, {2}};
    function.blocks[1].successors = {{2}, {3}};
    function.blocks[2].predecessors = {{1}};
    function.blocks[2].successors = {{1}};
    function.blocks[3].predecessors = {{1}};
    function.blocks[1].instructions = {load(reg(2))};
    function.blocks[3].instructions.clear();
    auto loop = function;
    (void)native::forward_spill_loads(loop, policy);
    ok &= expect(loop.blocks[1].instructions[0].kind == machine::InstructionKind::Copy,
                 "a loop that preserves the stored register may forward");
    function.blocks[2].instructions = {target(22, {reg(0)}, {})};
    (void)native::forward_spill_loads(function, policy);
    ok &= expect(function.blocks[1].instructions[0].may_load,
                 "a back-edge register write must invalidate provisional facts");
    policy.implicit_reload = [&](const auto&, auto use, const auto& stored) {
        return use == reg(4) && stored.home == home;
    };
    function = diamond();
    function.blocks[3].instructions = {target(23, {reg(3)}, {reg(4), reg(4)})};
    (void)native::forward_spill_loads(function, policy);
    const auto& forwarded = function.blocks[3].instructions[0];
    ok &= expect(forwarded.uses == std::vector{reg(0), reg(0)} &&
                 std::get<machine::RegisterOperand>(forwarded.operands[1]).value == reg(0),
                 "implicit reload forwarding must rewrite every register occurrence");
    policy.touches = [](const auto& instruction, auto value) {
        for (const auto* list : {&instruction.uses, &instruction.defs, &instruction.clobbers})
            for (auto other : *list) if (other.id == value.id) return true;
        return false;
    };
    function = function_with_registers(5);
    function.blocks[0].instructions = {
        store(reg(0)), target(22, {reg(0)}, {}), load(reg(2))};
    ok &= expect(native::forward_spill_loads(function, policy) &&
                 function.blocks[0].instructions[1].kind == machine::InstructionKind::Copy &&
                 function.blocks[0].instructions[1].uses == std::vector{reg(0)} &&
                 function.blocks[0].instructions[2].defs == std::vector{reg(0)},
                 "an untouched reload destination can carry the value before a source overwrite");
    function = function_with_registers(5);
    function.blocks[0].instructions = {
        store(reg(0)), target(22, {reg(3)}, {reg(2)}),
        target(22, {reg(0)}, {}), load(reg(2))};
    ok &= expect(!native::forward_spill_loads(function, policy) &&
                 function.blocks[0].instructions.back().may_load,
                 "a reload must not overwrite an earlier read of its destination");
    return ok;
}

bool held_constant_class_test() {
    const native::HeldConstantPolicy policy{
        [](const auto& op) { return op.opcode == 10; },
        [](const auto&) { return false; },
        [](machine::Register value, const auto& visit) { visit(value.id); }};
    auto f = function_with_registers(3);
    f.blocks[0].instructions = {
        target(10, {reg(0)}, {}), target(10, {reg(1)}, {}), target(11, {reg(2)}, {reg(1)})};
    // The transfer reads the integer image of the same floating constant.
    // The floating copy cannot replace its source.
    f.virtual_register_classes[0] = machine::VirtualRegisterClass::Floating;
    bool ok = expect(!native::reuse_held_constants(f, policy),
                     "held constants must keep the register class of each reader");
    f.virtual_register_classes[0] = machine::VirtualRegisterClass::Integer;
    ok &= expect(native::reuse_held_constants(f, policy) &&
                     f.blocks[0].instructions.back().uses[0] == reg(0),
                 "an equal constant in the same register class can be reused");
    return ok;
}

bool expression_elimination_test() {
    auto function = function_with_registers(5);
    auto source = target(10, {reg(0)}, {});
    source.has_side_effects = true;
    auto first = target(2, {reg(1)}, {reg(0)});
    first.operands.push_back(
        machine::ImmediateOperand{7, 0, machine::i64, false});
    auto duplicate = target(2, {reg(2)}, {reg(0)});
    duplicate.operands.push_back(
        machine::ImmediateOperand{7, 0, machine::i64, false});
    auto distinct = target(2, {reg(3)}, {reg(0)});
    distinct.operands.push_back(
        machine::ImmediateOperand{8, 0, machine::i64, false});
    auto consumer = target(11, {reg(4)}, {reg(2), reg(3)});
    consumer.has_side_effects = true;
    function.blocks[0].instructions = {source, first, duplicate, distinct,
                                       consumer};

    const auto eligible = [](const machine::Instruction& instruction) {
        return instruction.opcode == machine::TargetOpcodeId{2};
    };
    bool ok = true;
    ok &= expect(native::eliminate_redundant_expressions(function, eligible),
                 "duplicate selected expression should be eliminated");
    const auto& instructions = function.blocks[0].instructions;
    ok &= expect(instructions.size() == 4,
                 "one exact expression duplicate should be removed");
    ok &= expect(instructions.back().uses == std::vector{reg(1), reg(3)},
                 "expression consumer should use the available definition");
    return ok;
}

bool load_elimination_test() {
    constexpr std::uint32_t intervening_loads = 16;
    auto function = function_with_registers(4 + intervening_loads);
    const machine::StackSlotOperand address{{0}, 0, machine::i64};
    auto first = target(3, {reg(0)}, {});
    first.operands.push_back(address);
    first.may_load = true;
    auto duplicate = target(3, {reg(1)}, {});
    duplicate.operands.push_back(address);
    duplicate.may_load = true;
    auto store = target(4, {}, {});
    store.operands.push_back(address);
    store.may_store = true;
    auto after_store = target(3, {reg(2)}, {});
    after_store.operands.push_back(address);
    after_store.may_load = true;
    auto consumer = target(11, {reg(3)}, {reg(1), reg(2)});
    consumer.has_side_effects = true;
    auto& code = function.blocks[0].instructions;
    code.push_back(first);
    for (std::uint32_t i = 0; i < intervening_loads; ++i) {
        auto distinct = first;
        distinct.defs = {reg(4 + i)};
        std::get<machine::StackSlotOperand>(distinct.operands.front()).offset =
            static_cast<std::int32_t>((i + 1) * 8);
        code.push_back(std::move(distinct));
    }
    code.insert(code.end(), {duplicate, store, after_store, consumer});

    const auto eligible = [](const machine::Instruction& instruction) {
        return instruction.opcode == machine::TargetOpcodeId{3};
    };
    bool ok = true;
    ok &= expect(native::eliminate_redundant_loads(function, eligible),
                 "repeated load should be eliminated before a store");
    const auto& instructions = function.blocks[0].instructions;
    ok &= expect(instructions.size() == 4 + intervening_loads,
                 "store must retain the following load");
    ok &= expect(instructions.back().uses == std::vector{reg(0), reg(2)},
                 "load consumer should use the first available value");
    return ok;
}

bool dead_definition_test() {
    auto function = function_with_registers(4);
    auto root = target(10, {reg(0)}, {});
    root.has_side_effects = true;
    auto first = target(5, {reg(1)}, {reg(0)});
    auto second = target(5, {reg(2)}, {reg(1)});
    auto implicit_storage = target(5, {reg(3)}, {});
    function.virtual_register_classes[3] =
        machine::VirtualRegisterClass::Memory;
    function.blocks[0].instructions = {root, first, second, implicit_storage};

    const auto observable = [&](const machine::Register& definition) {
        return definition.kind == machine::RegisterKind::Virtual &&
               function.virtual_register_classes[definition.id] ==
                   machine::VirtualRegisterClass::Memory;
    };
    bool ok = true;
    ok &= expect(native::eliminate_dead_definitions(function, observable),
                 "dead definition chain should be removed to a fixed point");
    const auto& instructions = function.blocks[0].instructions;
    ok &= expect(instructions.size() == 2 &&
                     instructions.front().defs.front() == reg(0) &&
                     instructions.back().defs.front() == reg(3),
                 "effect root and implicit target storage must remain");
    return ok;
}

bool spill_elision_test() {
    auto function = function_with_registers(2);
    function.virtual_register_assignments.resize(2);
    function.rematerialized_immediates.resize(2);
    auto retained = target(10, {reg(0)}, {});
    retained.has_side_effects = true;
    function.blocks[0].instructions = {retained};
    for (std::uint32_t index = 0; index < 2; ++index) {
        machine::StackSlot slot;
        slot.id = {index};
        slot.kind = machine::StackSlotKind::Spill;
        slot.size = 8;
        slot.alignment = 8;
        slot.spill_for = machine::VirtualRegisterId{index};
        function.stack_slots.push_back(slot);
    }

    bool ok = true;
    ok &= expect(native::elide_unused_virtual_spill_slots(function),
                 "unused virtual spill home should be elided");
    ok &= expect(!function.stack_slots[0].elided &&
                     function.stack_slots[1].elided,
                 "only the unreferenced virtual spill home may be elided");
    function.stack_slots[1].elided = false;
    auto reload = target(11, {}, {});
    reload.may_load = true;
    reload.operands.push_back(machine::StackSlotOperand{{1}, 0, machine::i64});
    function.blocks[0].instructions.push_back(reload);
    ok &= expect(!native::elide_unused_virtual_spill_slots(function) &&
                     !function.stack_slots[1].elided,
                 "an explicit stack access retains its otherwise unreferenced home");
    return ok;
}

bool entry_capture_test() {
    auto function = function_with_registers(4);
    auto first = target(20, {reg(0)}, {});
    auto copy_in = target(21, {reg(1)}, {reg(0)});
    auto second = target(20, {reg(2)}, {});
    auto store = target(22, {}, {reg(1), reg(2)});
    function.blocks[0].instructions = {first, copy_in, second, store};

    bool ok = true;
    ok &= expect(native::hoist_entry_captures(
                     function,
                     [](const machine::Instruction& instruction) {
                         return instruction.opcode ==
                                machine::TargetOpcodeId{20};
                     }) == 2,
                 "both captures should be hoisted");
    const auto& instructions = function.blocks[0].instructions;
    ok &= expect(instructions.size() == 4 &&
                     instructions[0].defs.front() == reg(0) &&
                     instructions[1].defs.front() == reg(2) &&
                     instructions[2].defs.front() == reg(1) &&
                     instructions[3].defs.empty(),
                 "captures must precede other entry code in their order");
    return ok;
}

machine::Function canonical_loop_function() {
    machine::Function function;
    function.entry = {0};
    function.layout = {{0}, {1}, {2}, {3}};
    function.blocks.resize(4);
    for (std::uint32_t index = 0; index < 4; ++index) {
        function.blocks[index].id = {index};
        function.blocks[index].reachable = true;
    }
    function.blocks[0].successors = {{1}};
    function.blocks[1].predecessors = {{0}, {2}};
    function.blocks[1].successors = {{2}, {3}};
    function.blocks[2].predecessors = {{1}};
    function.blocks[2].successors = {{1}};
    function.blocks[3].predecessors = {{1}};
    return function;
}

bool block_layout_test() {
    auto function = canonical_loop_function();
    bool ok = true;
    ok &= expect(native::schedule_block_layout(function),
                 "canonical loop layout should change");
    ok &= expect(function.layout ==
                     std::vector<machine::BlockId>{{0}, {2}, {1}, {3}},
                 "loop body should fall through to its test");

    auto labeled = canonical_loop_function();
    ok &= expect(!native::schedule_block_layout(
                     labeled, OptimizationGoal::Speed, {.keeps_place = [](machine::BlockId block) {
                         return block == machine::BlockId{2};
                     }}),
                 "addressable loop body must not move");
    ok &= expect(labeled.layout ==
                     std::vector<machine::BlockId>{{0}, {1}, {2}, {3}},
                 "addressable loop layout should remain stable");

    auto hot_wrap = canonical_loop_function();
    hot_wrap.blocks[0].count = sample::BlockCount{100, true};
    hot_wrap.blocks[1].count = sample::BlockCount{1000, true};
    hot_wrap.blocks[2].count = sample::BlockCount{900, true};
    hot_wrap.blocks[3].count = sample::BlockCount{100, true};
    const auto prefer_latch_fallthrough = [](const machine::Block& block, const EdgeCounts&)
        -> std::optional<machine::BlockId> {
        return block.id == machine::BlockId{1} ? std::optional{machine::BlockId{2}} : std::nullopt;
    };
    (void)native::schedule_block_layout(hot_wrap, OptimizationGoal::Speed, {
        .late_conditional_back_edges = true, .preferred_fallthrough = prefer_latch_fallthrough});
    ok &= expect(hot_wrap.layout == std::vector<machine::BlockId>{{0}, {2}, {1}, {3}},
                 "a hot unconditional wrap must take precedence over a preferred slot");

    auto conditional_wrap = canonical_loop_function();
    conditional_wrap.blocks.resize(5);
    conditional_wrap.layout.push_back({4});
    conditional_wrap.blocks[4].id = {4};
    conditional_wrap.blocks[4].reachable = true;
    conditional_wrap.blocks[4].predecessors = {{2}};
    conditional_wrap.blocks[2].successors.push_back({4});
    conditional_wrap.blocks[1].prediction = BranchPrediction{2, 3, 7 * branch_certain / 8};
    conditional_wrap.blocks[2].prediction = BranchPrediction{1, 4, 7 * branch_certain / 8};
    (void)native::schedule_block_layout(conditional_wrap);
    ok &= expect(conditional_wrap.layout[1] == machine::BlockId{1} &&
                     conditional_wrap.layout[2] == machine::BlockId{2},
                 "a hot conditional wrap must keep the ordinary loop layout");
    return ok;
}

bool profiled_guard_layout_test() {
    machine::Function function;
    function.entry = {0};
    function.layout = {{0}, {2}, {1}};
    function.blocks.resize(3);
    for (std::uint32_t index = 0; index < 3; ++index) {
        function.blocks[index].id = {index};
        function.blocks[index].reachable = true;
    }
    function.blocks[0].successors = {{1}, {2}};
    function.blocks[1].predecessors = {{0}};
    function.blocks[1].successors = {{2}};
    function.blocks[2].predecessors = {{0}, {1}};
    function.blocks[0].count = sample::BlockCount{1000, true};
    function.blocks[1].count = sample::BlockCount{200, true};
    function.blocks[2].count = sample::BlockCount{1000, true};

    auto forwarded = function;
    (void)native::schedule_block_layout(forwarded, OptimizationGoal::Speed, {
        .late_conditional_back_edges = true,
        .price_fallthroughs = [](const auto&, const auto&, const auto&, native::GuardedArmFallthroughs& gain) {
            gain.exit = 0;
        }});
    if (!expect(forwarded.layout[1] == machine::BlockId{2},
                "a forwarded tail cannot discount the sampled direct fallthrough"))
        return false;
    (void)native::schedule_block_layout(function, OptimizationGoal::Speed, {.late_conditional_back_edges = true});
    return expect(function.layout == std::vector<machine::BlockId>{{0}, {1}, {2}},
                  "the guarded arm should fall through to its join");
}

bool competing_join_layout_test() {
    machine::Function function;
    function.entry = {0};
    function.layout = {{0}, {1}, {2}};
    function.blocks.resize(3);
    for (const auto id : function.layout) {
        function.blocks[id.value].id = id;
        function.blocks[id.value].reachable = true;
    }
    function.blocks[0].successors = {{2}, {1}};
    function.blocks[1].predecessors = {{0}};
    function.blocks[1].successors = {{2}};
    function.blocks[2].predecessors = {{0}, {1}};
    function.blocks[0].prediction = BranchPrediction{2, 1, 3 * branch_certain / 5};

    const auto successor = [](machine::Function graph) {
        (void)native::schedule_block_layout(graph);
        return graph.layout[1];
    };
    bool ok = expect(successor(function) == machine::BlockId{1},
                     "the two fallthroughs through the arm outweigh the direct edge");
    auto paid_slot = function;
    (void)native::schedule_block_layout(paid_slot, OptimizationGoal::Speed, {
        .price_fallthroughs = [](const auto&, const auto&, const auto&, native::GuardedArmFallthroughs& gain) {
            gain.entry = 0;
        }});
    ok &= expect(paid_slot.layout[1] == machine::BlockId{2},
                 "an arm that displaces a useful slot must win on the tail alone");
    auto unresolved_cost = function;
    (void)native::schedule_block_layout(unresolved_cost, OptimizationGoal::Speed, {.price_guarded_arms = false});
    ok &= expect(unresolved_cost.layout[1] == machine::BlockId{2},
                 "unknown conditional transfer costs preclude pricing two fallthroughs");
    auto compact = function;
    (void)native::schedule_block_layout(compact, OptimizationGoal::MinimumSize);
    ok &= expect(compact.layout[1] == machine::BlockId{2},
                 "size placement keeps the direct edge's original priority");
    auto split = function;
    split.layout.push_back({3});
    split.layout.push_back({4});
    split.blocks.resize(5);
    split.blocks[3].id = {3};
    split.blocks[4].id = {4};
    split.blocks[3].reachable = split.blocks[4].reachable = true;
    split.blocks[1].successors = {{3}, {4}};
    split.blocks[3].predecessors = {{1}};
    split.blocks[4].predecessors = {{1}};
    split.blocks[3].successors = {{2}};
    split.blocks[2].predecessors = {{0}, {3}};
    ok &= expect(successor(split) == machine::BlockId{2},
                 "an arm with a side exit cannot offer both fallthroughs together");
    function.blocks[1].cold = true;
    ok &= expect(successor(function) == machine::BlockId{2},
                 "a cold arm does not offer a fallthrough from hot code");
    function.blocks[1].cold = false;
    function.blocks[0].prediction->taken = 9 * branch_certain / 10;
    ok &= expect(successor(function) == machine::BlockId{2},
                 "a strongly favored direct edge keeps the continuation");
    return ok;
}

bool unresolved_profile_edges_test() {
    machine::Function function;
    function.entry = {0};
    function.layout = {{0}, {1}, {2}, {3}, {4}};
    function.blocks.resize(6);
    for (std::uint32_t i = 0; i < function.blocks.size(); ++i)
        function.blocks[i].id = {i};
    const auto edge = [&](unsigned from, unsigned to) {
        function.blocks[from].successors.push_back({to});
        function.blocks[to].predecessors.push_back({from});
    };
    edge(0, 1);
    edge(0, 2);
    edge(1, 3);
    edge(1, 4);
    edge(2, 3);
    edge(2, 4);
    function.blocks[0].count = sample::BlockCount{200, true};
    function.blocks[1].count = sample::BlockCount{100, true};
    function.blocks[2].count = sample::BlockCount{100, true};
    function.blocks[3].count = sample::BlockCount{160, true};
    function.blocks[4].count = sample::BlockCount{40, true};
    auto& branch = function.blocks[1];
    branch.prediction = BranchPrediction{3, 4, branch_certain / 8};

    // Both predecessors can reach both joins. Flow cannot uniquely
    // determine any of the four transfers, but the joins favor block 3.
    const auto measured = native::estimated_edge_probabilities(function);
    bool ok = expect(native::edge_probability(measured, 1, 3) == 4 * branch_certain / 5,
                     "successor counts should override a contrary static prediction");

    for (auto& block : function.blocks) block.count.reset();
    branch.redirect_successor({3}, {5});
    std::erase(function.blocks[3].predecessors, machine::BlockId{1});
    edge(5, 3);
    function.blocks[5].predecessors = {{1}};
    std::swap(branch.successors[0], branch.successors[1]);
    const auto split = native::estimated_edge_probabilities(function);
    ok &= expect(native::edge_probability(split, 1, 5) == branch_certain / 8 &&
                     native::edge_probability(split, 1, 4) == 7 * branch_certain / 8,
                 "splitting an edge should carry its prediction to the new destination");
    return ok;
}

// An arm and its conditional latch precede the header in the initial layout.
bool rotate_latch_test() {
    machine::Function function;
    function.entry = {0};
    function.layout = {{0}, {2}, {3}, {1}, {4}};
    function.blocks.resize(5);
    for (std::uint32_t index = 0; index < 5; ++index) {
        function.blocks[index].id = {index};
        function.blocks[index].reachable = true;
    }
    const auto edge = [&](unsigned from, unsigned to) {
        function.blocks[from].successors.push_back({to});
        function.blocks[to].predecessors.push_back({from});
    };
    edge(0, 1);
    edge(1, 2);
    edge(1, 3);
    edge(2, 3);
    edge(3, 1);
    edge(3, 4);
    machine::Instruction branch;
    branch.kind = machine::InstructionKind::ConditionalBranch;
    function.blocks[1].instructions.push_back(branch);
    function.blocks[3].instructions.push_back(branch);
    const auto prior = function.layout;
    function.blocks[3].edge_programs.push_back({machine::BlockId{1}, {target(1, {}, {})}});
    native::rotate_copy_free_latches(function);
    bool ok = expect(function.layout == prior, "a back-edge copy must keep the latch inline");
    function.blocks[3].edge_programs.front().target.reset();
    native::rotate_copy_free_latches(function);
    ok &= expect(function.layout == std::vector<machine::BlockId>{{0}, {1}, {2}, {3}, {4}},
                 "a copy before the condition allows the header to lead the loop");
    return ok;
}

// entry -> outer header 1 -> inner header 2 <-> inner body 3; the inner
// exit 4 branches back to 1, whose exit is 5.
bool loop_depth_test() {
    machine::Function function;
    function.entry = {0};
    function.blocks.resize(6);
    for (std::uint32_t index = 0; index < 6; ++index) {
        function.blocks[index].id = {index};
        function.blocks[index].reachable = true;
        function.layout.push_back({index});
    }
    const auto edge = [&](std::uint32_t from, std::uint32_t to) {
        function.blocks[from].successors.push_back({to});
        function.blocks[to].predecessors.push_back({from});
    };
    edge(0, 1);
    edge(1, 2);
    edge(1, 5);
    edge(2, 3);
    edge(2, 4);
    edge(3, 2);
    edge(4, 1);
    bool ok = expect(native::loop_depths(function) ==
                         std::vector<unsigned>{0, 1, 2, 2, 1, 0},
                     "nested loop depths should count enclosing natural loops");
    ok &= expect(native::innermost_loop_headers(function) ==
                     std::vector<std::optional<std::uint32_t>>{
                         std::nullopt, 1U, 2U, 2U, 1U, std::nullopt},
                 "each block should name the header of its innermost loop");
    return ok;
}

// entry 0 either traps in 6 or enters the loop 1 -> 2 -> 4 -> 1, whose
// body 2 calls in 3 on one side; the loop leaves for 5.
bool block_frequency_test() {
    machine::Function function;
    function.entry = {0};
    function.blocks.resize(7);
    for (std::uint32_t index = 0; index < 7; ++index) {
        function.blocks[index].id = {index};
        function.blocks[index].reachable = true;
        function.layout.push_back({index});
    }
    const auto edge = [&](std::uint32_t from, std::uint32_t to) {
        function.blocks[from].successors.push_back({to});
        function.blocks[to].predecessors.push_back({from});
    };
    edge(0, 1);
    edge(0, 6);
    edge(1, 2);
    edge(1, 5);
    edge(2, 3);
    edge(2, 4);
    edge(3, 4);
    edge(4, 1);
    function.blocks[0].prediction = BranchPrediction{1, 6, branch_certain - 1};
    function.blocks[1].prediction = BranchPrediction{2, 5, 7 * branch_certain / 8};
    function.blocks[2].prediction = BranchPrediction{3, 4, branch_certain / 3};
    const auto frequency = native::estimated_block_frequencies(function, 64);
    const auto near = [&](std::size_t block, std::uint64_t wanted) {
        return frequency[block] + 2 >= wanted && frequency[block] <= wanted + 2;
    };
    return expect(frequency.size() == 7 && frequency[0] == 64 &&
                      frequency[6] == 1 && near(1, 512) && near(5, 64) &&
                      near(2, 448) && near(3, 149) && frequency[4] == frequency[2],
                  "estimated frequencies should run a loop eight times per "
                  "entry, leave it one time in eight, call one time in "
                  "three, and almost never trap");
}

// An operation whose result nothing reads before a call ends, and whose
// operands live after the call anyway, moves past that call and past the
// block's later calls it may also pass; the others stay.
bool call_sinking_test() {
    auto function = function_with_registers(7);
    auto first = target(10, {reg(0)}, {});
    first.has_side_effects = true;
    auto second = target(10, {reg(1)}, {});
    second.has_side_effects = true;
    auto later = target(2, {reg(2)}, {reg(0)});
    auto dying = target(2, {reg(3)}, {reg(1)});
    auto argument = target(2, {reg(4)}, {reg(0)});
    machine::Instruction call;
    call.kind = machine::InstructionKind::Call;
    call.uses = {reg(4)};
    call.operands = {machine::RegisterOperand{reg(4)}};
    call.has_side_effects = true;
    auto between = target(2, {reg(5)}, {reg(0)});
    machine::Instruction other_call;
    other_call.kind = machine::InstructionKind::Call;
    other_call.has_side_effects = true;
    auto consumer = target(11, {reg(6)}, {reg(2), reg(0), reg(3), reg(5)});
    consumer.has_side_effects = true;
    function.blocks[0].instructions = {first, second, later, dying, argument, call,
                                       between, other_call, consumer};
    native::CallSinkingPolicy policy;
    policy.is_phi = [](const machine::Instruction&) { return false; };
    policy.is_movable = [](const machine::Instruction& instruction) {
        return instruction.opcode == machine::TargetOpcodeId{2};
    };
    bool ok = expect(native::sink_past_calls(function, policy),
                     "operations should sink past calls");
    std::vector<machine::Register> order;
    for (const auto& instruction : function.blocks[0].instructions) {
        order.push_back(instruction.defs.empty() ? machine::Register{} : instruction.defs.front());
    }
    ok &= expect(order == std::vector{reg(0), reg(1), reg(3), reg(4), machine::Register{},
                                      machine::Register{}, reg(2), reg(5), reg(6)},
                 "only the operations whose operands outlive the calls sink, in order");
    ok &= expect(!native::sink_past_calls(function, policy), "sinking reaches a fixed point");
    return ok;
}

// entry 0 -> header 1 -> latch 2, which branches back to 1 or exits to 3.
// The latch joins the header, whose PHI then names the header itself.
bool linear_merge_test() {
    const auto make = [] {
        auto function = function_with_registers(3);
        function.blocks.resize(4);
        for (std::uint32_t index = 1; index < 4; ++index) {
            function.blocks[index].id = {index};
            function.blocks[index].reachable = true;
            function.layout.push_back({index});
        }
        const auto branch = [](std::initializer_list<std::uint32_t> targets,
                               std::initializer_list<machine::Register> uses) {
            machine::Instruction instruction;
            instruction.kind = targets.size() == 1
                ? machine::InstructionKind::Branch
                : machine::InstructionKind::ConditionalBranch;
            instruction.uses = uses;
            for (const auto use : uses) {
                instruction.operands.emplace_back(machine::RegisterOperand{use});
            }
            for (const auto block : targets) {
                instruction.operands.emplace_back(machine::BlockOperand{{block}});
            }
            return instruction;
        };
        auto phi = target(2, {reg(1)}, {});
        phi.uses = {reg(0), reg(2)};
        phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)},
                        machine::BlockOperand{{2}}, machine::RegisterOperand{reg(2)}};
        machine::Instruction exit;
        exit.kind = machine::InstructionKind::Return;
        function.blocks[0].instructions = {target(10, {reg(0)}, {}), branch({1}, {})};
        function.blocks[1].instructions = {phi, branch({2}, {})};
        function.blocks[2].instructions = {target(11, {reg(2)}, {reg(1)}),
                                           branch({1, 3}, {reg(2)})};
        function.blocks[3].instructions = {exit};
        const auto edge = [&](std::uint32_t from, std::uint32_t to) {
            function.blocks[from].successors.push_back({to});
            function.blocks[to].predecessors.push_back({from});
        };
        edge(0, 1);
        edge(1, 2);
        edge(2, 1);
        edge(2, 3);
        return function;
    };
    const auto is_phi = [](const machine::Instruction& instruction) {
        return instruction.opcode == machine::TargetOpcodeId{2};
    };
    bool ok = true;
    auto function = make();
    ok &= expect(native::merge_linear_blocks(function, is_phi),
                 "a latch entered only from its header should merge");
    const auto& header = function.blocks[1];
    ok &= expect(header.instructions.size() == 3 &&
                     header.instructions.back().kind ==
                         machine::InstructionKind::ConditionalBranch,
                 "the header should end with the latch's branch");
    ok &= expect(header.successors ==
                         std::vector<machine::BlockId>{{1}, {3}} &&
                     header.predecessors ==
                         std::vector<machine::BlockId>{{0}, {1}},
                 "the header should loop to itself");
    ok &= expect(std::get<machine::BlockOperand>(
                     header.instructions.front().operands[2]).target ==
                     machine::BlockId{1},
                 "the PHI should name the header as its back edge");
    ok &= expect(function.blocks[3].predecessors ==
                     std::vector<machine::BlockId>{{1}},
                 "the exit should come from the header");
    ok &= expect(function.blocks[2].predecessors.empty() &&
                     function.blocks[2].instructions.size() == 1 &&
                     function.blocks[2].instructions.front().kind ==
                         machine::InstructionKind::Unreachable,
                 "the latch should become a placeholder");
    ok &= expect(function.layout ==
                     std::vector<machine::BlockId>{{0}, {1}, {3}, {2}},
                 "the placeholder should move to the end of the layout");

    auto labeled = make();
    ok &= expect(!native::merge_linear_blocks(labeled, is_phi,
                                              [](machine::BlockId block) {
                                                  return block == machine::BlockId{2};
                                              }),
                 "an addressable latch must stay");
    return ok;
}

bool fallthrough_test() {
    using Id = machine::BlockId;
    const std::vector<Id> order{{0}, {1}, {2}, {3}, {4}};
    const auto layout = [&](const std::vector<std::vector<Id>>& successors) {
        return native::fewest_jumps(order, [&](Id id) { return successors[id.value]; });
    };
    // Giving 3 to 1 frees 2 for 4. Neither new link costs a jump.
    bool ok = expect(layout({{{1}}, {{2}, {3}}, {}, {}, {{2}}}) ==
                     std::vector<Id>{{0}, {1}, {3}, {4}, {2}}, "augment the fallthrough matching");
    ok &= expect(layout({{}, {{2}}, {{3}}, {{1}}, {{0}}}) == order,
                 "reject a cycle and keep the entry first");
    auto function = function_with_registers(0);
    function.layout = order;
    function.blocks.resize(order.size());
    for (auto id : order) {
        auto& block = function.blocks[id.value];
        block.id = id;
        block.instructions.emplace_back().kind = machine::InstructionKind::Branch;
    }
    function.blocks[0].successors = {{1}};
    function.blocks[1].successors = {{2}, {3}};
    function.blocks[1].instructions.back().kind = machine::InstructionKind::ConditionalBranch;
    function.blocks[4].successors = {{2}};
    function.blocks[2].cold = true;
    ok &= expect(!native::compact_fallthroughs(function), "keep cold partitions separate");
    function.blocks[2].cold = false;
    function.blocks[4].instructions.back().kind = machine::InstructionKind::IndirectBranch;
    ok &= expect(!native::compact_fallthroughs(function), "an indirect edge cannot fall through");
    function.blocks[4].instructions.back().kind = machine::InstructionKind::Branch;
    ok &= expect(native::compact_fallthroughs(function) &&
                 function.layout == std::vector<Id>{{0}, {1}, {3}, {4}, {2}},
                 "use an alternate conditional fallthrough to remove a direct jump");
    return ok;
}

bool allocated_crossjump_test() {
    native::CrossjumpPolicy policy;
    policy.is_phi = [](const auto& value) { return value.opcode == machine::TargetOpcodeId{2}; };
    policy.eligible = [](const auto&) { return true; };
    policy.instruction_cost = [](const auto&) { return 1U; };
    policy.jump_cost = 2;
    const auto make = [] {
        auto function = function_with_registers(7);
        function.symbol = "crossjump_test";
        function.abi = {0};
        function.rematerialized_immediates.resize(7);
        function.virtual_register_assignments = {{machine::PhysicalRegisterId{4}},
            {machine::PhysicalRegisterId{5}}, {machine::PhysicalRegisterId{6}},
            {machine::PhysicalRegisterId{5}}, {machine::PhysicalRegisterId{6}},
            {machine::PhysicalRegisterId{7}}, {machine::PhysicalRegisterId{8}}};
        for (std::uint32_t id = 1; id < 4; ++id) {
            machine::Block block;
            block.id = {id}; block.reachable = true;
            function.blocks.push_back(block);
            function.layout.push_back({id});
        }
        machine::Instruction test;
        test.kind = machine::InstructionKind::ConditionalBranch;
        test.uses = {reg(0)};
        test.condition_predicate = 99;
        test.operands = {machine::RegisterOperand{reg(0)}, machine::BlockOperand{{1}}, machine::BlockOperand{{2}}};
        function.blocks[0].instructions = {target(10, {reg(0)}, {}), test};
        function.blocks[0].successors = {{1}, {2}};
        for (std::uint32_t id = 1; id <= 2; ++id) {
            auto& block = function.blocks[id];
            block.predecessors = {{0}}; block.successors = {{3}};
            auto prefix = target(10 + id, {}, {});
            auto first = target(20, {reg(id == 1 ? 1 : 3)}, {reg(0)});
            auto second = target(21, {reg(id == 1 ? 2 : 4)}, {reg(id == 1 ? 1 : 3)});
            machine::Instruction branch;
            branch.kind = machine::InstructionKind::Branch;
            branch.operands = {machine::BlockOperand{{3}}};
            block.instructions = {prefix, first, second, branch};
        }
        auto phi = target(2, {reg(5)}, {reg(2), reg(4)});
        phi.operands = {machine::BlockOperand{{1}}, machine::RegisterOperand{reg(2)},
                        machine::BlockOperand{{2}}, machine::RegisterOperand{reg(4)}};
        machine::Instruction ret;
        ret.kind = machine::InstructionKind::Return;
        ret.uses = {reg(5)};
        function.blocks[3].instructions = {phi, ret};
        function.blocks[3].predecessors = {{1}, {2}};
        return function;
    };
    bool ok = true;
    auto function = make();
    ok &= expect(native::crossjump_allocated_tails(function, policy), "allocated equivalent tails should merge");
    ok &= expect(function.blocks.size() == 5 && function.blocks[4].instructions.size() == 3,
                 "a shared tail should contain the two operations and transfer");
    ok &= expect(function.blocks[3].predecessors == std::vector<machine::BlockId>{{4}} &&
                 function.blocks[3].instructions[0].operands.size() == 2 &&
                 function.blocks[3].instructions[0].uses == std::vector{reg(2)},
                 "the shared PHI edge should retain the surviving definition");
    ok &= expect(function.layout == std::vector<machine::BlockId>{{0}, {1}, {4}, {2}, {3}},
                 "the shared tail should follow its first prefix");
    std::ostringstream errors;
    Diagnostics diagnostics(errors);
    ok &= expect(machine::verify(function, diagnostics), "the shared-tail CFG must verify");
    auto expensive = make();
    policy.jump_cost = 3;
    ok &= expect(!native::crossjump_allocated_tails(expensive, policy), "the new jump must cost less than the removed tail");
    policy.jump_cost = 2;
    auto incompatible = make();
    incompatible.virtual_register_assignments[4] = machine::PhysicalRegisterId{9};
    ok &= expect(!native::crossjump_allocated_tails(incompatible, policy), "different PHI-edge storage must prevent sharing");
    const auto slots = [&] {
        auto f = make();
        for (std::uint32_t i = 0; i < 2; ++i) {
            machine::StackSlot slot;
            slot.id = {i};
            slot.size = slot.alignment = 8;
            slot.frame_offset = 16;
            slot.spill_for = machine::VirtualRegisterId{1 + 2 * i};
            f.virtual_register_assignments[slot.spill_for->value].reset();
            f.stack_slots.push_back(slot);
            auto& store = f.blocks[i + 1].instructions[1];
            store.may_store = true;
            store.operands.emplace_back(machine::StackSlotOperand{slot.id, 0});
        }
        return f;
    };
    auto same_slot = slots();
    ok &= expect(!native::crossjump_allocated_tails(same_slot, policy), "unfinalized homes stay distinct");
    policy.final_storage = true;
    ok &= expect(native::crossjump_allocated_tails(same_slot, policy), "stores to the same frame offset may share");
    auto different_slot = slots();
    different_slot.stack_slots[1].frame_offset = 24;
    ok &= expect(!native::crossjump_allocated_tails(different_slot, policy), "distinct spill offsets must not share");
    auto edges = make();
    for (std::uint32_t i = 1; i <= 2; ++i) {
        auto copy = target(22, {reg(5)}, {reg(i == 1 ? 2 : 4)});
        edges.blocks[i].edge_programs.push_back({machine::BlockId{3}, {copy}});
    }
    for (const bool framed : {true, false}) {
        auto early = edges;
        early.frame.early_epilogues.push_back({1});
        ok &= expect(!native::crossjump_final_tails(early, policy, {false, framed, framed, true}),
                     "an early epilogue must not move ahead of a shared suffix");
    }
    auto regions = edges;
    ok &= expect(!native::crossjump_final_tails(regions, policy, {false, false, true, true}),
                 "do not share an edge copy across frame states");
    ok &= expect(native::crossjump_final_tails(regions, policy, {false, false, false, true}),
                 "equal frameless edge programs can share a tail");
    auto different_edge = edges;
    different_edge.blocks[2].edge_programs.front().instructions.front().opcode = 23;
    ok &= expect(!native::crossjump_allocated_tails(different_edge, policy), "distinct edge programs must not share");
    ok &= expect(native::crossjump_allocated_tails(edges, policy) && edges.blocks.size() == 5 &&
                 edges.blocks[4].edge_programs.size() == 1 && edges.blocks[1].edge_programs.empty() &&
                 edges.blocks[2].edge_programs.empty(), "only the shared tail should run the edge copies");
    policy.final_storage = false;
    auto split_call = make();
    split_call.blocks[1].instructions[2].live_across_call = {reg(0)};
    ok &= expect(!native::crossjump_allocated_tails(split_call, policy), "implicit split homes must not merge");
    auto identical = make();
    identical.blocks[1].instructions.erase(identical.blocks[1].instructions.begin());
    identical.blocks[2].instructions.erase(identical.blocks[2].instructions.begin());
    ok &= expect(native::crossjump_allocated_tails(identical, policy) &&
                 !identical.blocks[2].reachable &&
                 identical.blocks[0].successors == std::vector<machine::BlockId>{{1}, {1}},
                 "whole duplicate blocks should redirect their incoming edges");
    ok &= expect(machine::verify(identical, diagnostics), "the redirected CFG must retain ordered targets and a full layout");
    auto folded = make();
    folded.blocks[1].instructions.erase(folded.blocks[1].instructions.begin());
    folded.blocks[2].instructions.erase(folded.blocks[2].instructions.begin());
    policy.condition_is_pure = [](const auto&) { return true; };
    ok &= expect(native::crossjump_allocated_tails(folded, policy) &&
                 folded.blocks[0].instructions.back().kind == machine::InstructionKind::Branch &&
                 folded.blocks[0].successors.size() == 1,
                 "a pure condition with identical destinations should become one jump");
    policy.condition_is_pure = {};
    auto pinned = make();
    pinned.blocks[1].instructions.erase(pinned.blocks[1].instructions.begin());
    pinned.blocks[2].instructions.erase(pinned.blocks[2].instructions.begin());
    policy.is_addressable = [](auto id) { return id.value == 1 || id.value == 2; };
    ok &= expect(native::crossjump_allocated_tails(pinned, policy) &&
                 pinned.blocks[1].reachable && pinned.blocks[2].reachable,
                 "addressable entries must retain their blocks when their tails split");
    policy.is_addressable = {};
    auto empty = make();
    for (const auto id : {1U, 2U}) {
        auto& code = empty.blocks[id].instructions;
        code.erase(code.begin(), code.end() - 1);
    }
    auto entered = empty;
    empty.layout = {{0}, {1}, {3}, {2}};
    policy.frequencies = {1, 1, 9, 10};
    ok &= expect(native::crossjump_allocated_tails(empty, policy) &&
                 empty.blocks[1].reachable && !empty.blocks[2].reachable &&
                 empty.layout == std::vector<machine::BlockId>{{0}, {1}, {3}, {2}},
                 "a jump that costs nothing should serve a hotter one");
    entered.layout = {{1}, {3}, {0}, {2}};
    ok &= expect(native::crossjump_allocated_tails(entered, policy) &&
                 !entered.blocks[1].reachable && entered.blocks[2].reachable,
                 "a jump that no code falls into has no claim to its place");
    if (diagnostics.errors()) std::cerr << errors.str();
    return ok;
}

bool layout_return_test() {
    auto function = partition_fixture({{1, 2}, {}, {2, 1}}, {{100, true}, {100, true}, {400, true}});
    auto& tail = function.blocks[1].instructions;
    tail.erase(tail.begin(), tail.end() - 1);
    function.blocks[2].prediction = BranchPrediction{2, 1, branch_certain / 2};
    const auto price = [](const auto&, const auto&) { return 2U; };
    bool ok = expect(!native::duplicate_layout_returns(function, 1, price),
                     "a return must fit the jump it would replace");
    function.frame.prologue_block = machine::BlockId{1};
    ok &= expect(!native::duplicate_layout_returns(function, 2, price),
                 "a copy must not bypass the prologue");
    function.frame.prologue_block.reset();
    ok &= expect(native::duplicate_layout_returns(function, 2, price) &&
                 function.layout == std::vector<machine::BlockId>{{0}, {1}, {2}, {3}} &&
                 function.blocks[1].predecessors == std::vector<machine::BlockId>{{0}} &&
                 function.blocks[2].successors == std::vector<machine::BlockId>{{2}, {3}} &&
                 function.blocks[2].prediction->falsity == 3 &&
                 std::get<machine::BlockOperand>(function.blocks[2].instructions.back().operands.back())
                     .target.value == 3 &&
                 function.blocks[3].predecessors == std::vector<machine::BlockId>{{2}} &&
                 function.blocks[3].instructions.back().kind == machine::InstructionKind::Return,
                 "only the out-of-line exit should get a local return");
    return ok;
}

bool tail_return_test() {
    const auto is_phi = [](const auto& instruction) { return instruction.opcode == 2; };
    const auto same_register = [](auto left, auto right) {
        return left == right || (left.kind == machine::RegisterKind::Physical &&
                                 left.id == 0 && right == reg(1));
    };
    const auto make = [] {
        auto function = function_with_registers(3);
        function.blocks.resize(3);
        for (std::uint32_t i = 1; i < 3; ++i) function.blocks[i].id = {i};
        auto call = target(0, {reg(0)}, {});
        call.kind = machine::InstructionKind::Call;
        machine::Instruction branch;
        branch.kind = machine::InstructionKind::Branch;
        branch.operands = {machine::BlockOperand{{2}}};
        function.blocks[0].instructions = {call, branch};
        function.blocks[0].successors = {{2}};
        auto phi = target(2, {reg(1)}, {reg(0), reg(2)});
        phi.operands = {machine::BlockOperand{{0}}, machine::RegisterOperand{reg(0)},
                        machine::BlockOperand{{1}}, machine::RegisterOperand{reg(2)}};
        machine::Instruction ret;
        ret.kind = machine::InstructionKind::Return;
        ret.uses = {machine::Register::physical_register({0}, machine::i64)};
        ret.operands = {machine::RegisterOperand{ret.uses.front()}};
        function.blocks[2].instructions = {phi, ret};
        function.blocks[2].predecessors = {{0}, {1}};
        return function;
    };
    bool ok = true;
    auto function = make();
    const auto legal = [](const auto& code, std::size_t position) {
        return code[position + 1].uses == code[position].defs;
    };
    ok &= expect(native::duplicate_tail_returns(function, is_phi, same_register, legal),
                 "a returned PHI should resolve to the call result on its edge");
    ok &= expect(function.blocks[0].successors.empty() &&
                 function.blocks[0].instructions.back().uses == std::vector{reg(0)} &&
                 std::get<machine::RegisterOperand>(function.blocks[0].instructions.back().operands[0]).value == reg(0) &&
                 function.blocks[2].predecessors == std::vector<machine::BlockId>{{1}} &&
                 function.blocks[2].instructions[0].uses == std::vector{reg(2)} &&
                 function.blocks[2].instructions[0].operands.size() == 2,
                 "duplicating a return must update its uses and remove only the chosen PHI edge");
    function = make();
    ok &= expect(!native::duplicate_tail_returns(function, is_phi, same_register,
                     [](const auto&, auto) { return false; }) &&
                 function.blocks[0].instructions.back().kind == machine::InstructionKind::Branch &&
                 function.blocks[2].instructions[0].uses.size() == 2,
                 "a target rejection must leave the return edge intact");
    function = make();
    function.blocks[2].instructions[0].operands[1] = machine::RegisterOperand{reg(2)};
    function.blocks[2].instructions[0].uses[0] = reg(2);
    ok &= expect(!native::duplicate_tail_returns(function, is_phi, same_register, legal),
                 "a PHI edge that does not use the call result must stay");
    function = make();
    function.labels.push_back({{}, {2}});
    ok &= expect(!native::duplicate_tail_returns(function, is_phi, same_register, legal),
                 "source-visible return entries must stay");
    function = make();
    function.blocks[0].instructions[0].defs.clear();
    function.blocks[2].instructions.erase(function.blocks[2].instructions.begin());
    function.blocks[2].instructions[0].uses.clear();
    function.blocks[2].instructions[0].operands.clear();
    function.blocks[2].predecessors = {{0}};
    ok &= expect(native::duplicate_tail_returns(function, is_phi, same_register, legal) &&
                 !function.blocks[2].reachable &&
                 function.blocks[2].instructions[0].kind == machine::InstructionKind::Unreachable,
                 "the last return edge should leave a well-formed unreachable block");
    return ok;
}

} // namespace

int main() {
    bool ok = true;
    ok &= machine_pass_test();
    ok &= cold_partition_test();
    ok &= loop_constant_pressure_test();
    ok &= physical_copy_test();
    ok &= copy_propagation_test();
    ok &= spill_forwarding_test();
    ok &= held_constant_class_test();
    ok &= expression_elimination_test();
    ok &= load_elimination_test();
    ok &= dead_definition_test();
    ok &= spill_elision_test();
    ok &= entry_capture_test();
    ok &= block_layout_test();
    ok &= profiled_guard_layout_test();
    ok &= competing_join_layout_test();
    ok &= unresolved_profile_edges_test();
    ok &= rotate_latch_test();
    ok &= loop_depth_test();
    ok &= block_frequency_test();
    ok &= call_sinking_test();
    ok &= linear_merge_test();
    ok &= fallthrough_test();
    ok &= allocated_crossjump_test();
    ok &= layout_return_test();
    ok &= tail_return_test();
    return ok ? 0 : 1;
}
