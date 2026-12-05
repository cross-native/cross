// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>

namespace {
using namespace cross;
using namespace cross::mir;

bool expect(bool value, const char* message) {
    if (!value) std::cerr << "threaded lifetimes: " << message << '\n';
    return value;
}

hir::Module types() {
    hir::Module module;
    for (const auto builtin : {BuiltinType::Bool, BuiltinType::U64, BuiltinType::Void}) {
        hir::Type type;
        type.kind = hir::Type::Kind::Builtin;
        type.builtin = builtin;
        module.types.push_back(type);
    }
    hir::Function source;
    source.id = {0};
    source.result_type = {1};
    source.ownership = hir::BodyOwnership::ManagedMir;
    hir::Parameter condition;
    condition.type = {0};
    condition.mode = ParameterMode::In;
    source.parameters.push_back(condition);
    module.functions.push_back(source);
    return module;
}

// A is created at the retest join; B overlaps it on the true path. C ends
// at that join and starts again in a sibling scope after A and B end.
ManagedFunction diamond(bool backedge = false) {
    ManagedFunction function;
    function.source = {0};
    function.result_type = {1};
    function.entry = {0};
    function.blocks.resize(7);
    for (std::uint32_t i = 0; i < 7; ++i) {
        auto& block = function.blocks[i];
        block.id = {i};
        ManagedEffect effect;
        effect.id = {i};
        effect.kind = i == 0 ? EffectKind::Entry : EffectKind::Phi;
        function.effects.push_back(effect);
        block.effect = effect.id;
        block.terminator.effect = effect.id;
    }
    for (std::uint32_t i = 0; i < 3; ++i) {
        ManagedSlot slot;
        slot.id = {i};
        slot.type = {1};
        slot.declared = true;
        function.slots.push_back(slot);
    }
    const auto value = [&](unsigned block, ValueKind kind, hir::TypeId type) {
        ManagedValue result;
        result.id = {static_cast<std::uint32_t>(function.values.size())};
        result.kind = kind;
        result.type = type;
        function.values.push_back(result);
        function.blocks[block].values.push_back(result.id);
        return result.id;
    };
    const auto operation = [&](unsigned block, ValueKind kind, unsigned slot,
                               std::vector<ValueId> operands = {}) {
        const auto id = value(block, kind, kind == ValueKind::Load ? hir::TypeId{1} : hir::TypeId{2});
        auto& result = function.values[id.value];
        result.slot = SlotId{slot};
        result.operands = std::move(operands);
        result.effect_input = function.blocks[block].terminator.effect;
        ManagedEffect effect;
        effect.id = {static_cast<std::uint32_t>(function.effects.size())};
        effect.kind = EffectKind::Operation;
        effect.input = result.effect_input;
        effect.operation = id;
        function.effects.push_back(effect);
        result.effect_output = effect.id;
        function.blocks[block].terminator.effect = effect.id;
        return id;
    };
    const auto branch = [&](unsigned block, std::vector<BlockId> successors, bool conditional = false) {
        auto& terminator = function.blocks[block].terminator;
        terminator.kind = conditional ? TerminatorKind::ConditionalBranch : TerminatorKind::Branch;
        terminator.successors = std::move(successors);
        if (conditional) terminator.value = function.parameters.front();
    };
    const auto parameter = value(0, ValueKind::Parameter, {0});
    function.parameters = {parameter};
    const auto constant = value(0, ValueKind::ConstantInteger, {1});
    function.values[constant.value].integer = 19;
    operation(0, ValueKind::LifetimeStart, 2);
    branch(0, {{1}, {2}}, true);
    operation(1, ValueKind::LifetimeStart, 1);
    operation(1, ValueKind::Store, 1, {constant});
    branch(1, {{3}});
    branch(2, {{3}});
    operation(3, ValueKind::LifetimeEnd, 2);
    operation(3, ValueKind::LifetimeStart, 0);
    operation(3, ValueKind::Store, 0, {constant});
    branch(3, {{4}, {5}}, true);
    const auto left = operation(4, ValueKind::Load, 0);
    operation(4, ValueKind::Load, 1);
    operation(4, ValueKind::LifetimeEnd, 0);
    operation(4, ValueKind::LifetimeEnd, 1);
    branch(4, {{backedge ? 3U : 6U}});
    const auto right = operation(5, ValueKind::Load, 0);
    operation(5, ValueKind::LifetimeEnd, 0);
    branch(5, {{6}});
    const auto phi = value(6, ValueKind::Phi, {1});
    function.values[phi.value].incoming = {{{5}, right}};
    if (!backedge) function.values[phi.value].incoming.push_back({{4}, left});
    operation(6, ValueKind::LifetimeStart, 2);
    operation(6, ValueKind::Store, 2, {constant});
    operation(6, ValueKind::Load, 2);
    operation(6, ValueKind::LifetimeEnd, 2);
    function.blocks[6].terminator.kind = TerminatorKind::Return;
    function.blocks[6].terminator.value = phi;
    for (const auto& block : function.blocks) {
        for (const auto successor : block.terminator.successors) {
            function.blocks[successor.value].predecessors.push_back(block.id);
            function.effects[function.blocks[successor.value].effect.value].incoming.push_back(
                {block.id, block.terminator.effect});
        }
    }
    return function;
}

bool verified(const ManagedFunction& function, const hir::Module& hir) {
    ManagedModule module;
    module.functions.push_back(function);
    module.definitions.insert(0);
    std::ostringstream text;
    Diagnostics diagnostics(text);
    const auto valid = verify(module, hir, diagnostics);
    if (!valid) std::cerr << text.str();
    return expect(valid, "MIR and effect SSA must verify");
}

unsigned markers(const ManagedFunction& function, ValueKind kind, unsigned slot) {
    unsigned count = 0;
    for (const auto& block : function.blocks)
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            count += value.kind == kind && value.slot == SlotId{slot};
        }
    return count;
}
} // namespace

int main() {
    const auto hir = types();
    auto function = diamond();
    bool ok = verified(function, hir);
    CompilerOptions options;
    options.target = "x86_64-unknown-linux-gnu";
    options.optimize_for = OptimizationGoal::Speed;
    Diagnostics diagnostics(std::cerr);
    const auto subtarget = resolve_subtarget(*target_for_triple(options.target), options, diagnostics);
    if (!subtarget) return 1;
    const ManagedModule module;
    const auto thread = [&](ManagedFunction& body, unsigned limit) {
        options.thread_jumps_limit = limit;
        return thread_decided_branches(body, module, hir, *subtarget, options);
    };
    // The known-true arm could bypass block 3 into block 4. With 4's
    // backedge this would add a second entry to the cycle.
    auto loop = diamond(true);
    ok &= verified(loop, hir);
    (void)thread(loop, 6);
    ok &= verified(loop, hir);
    const DominatorTree dom(loop);
    ok &= expect(reducible_control_flow(loop, dom), "threading must preserve single-entry loops");
    auto budget = function;
    ok &= expect(!thread(budget, 2), "markers must still count toward the cost limit");
    for (const auto kind : {ValueKind::Call, ValueKind::Atomic, ValueKind::DynamicAlloca}) {
        auto blocked = function;
        blocked.values[blocked.blocks[3].values.front().value].kind = kind;
        ok &= expect(!thread(blocked, 6),
                     "calls, atomics, and dynamic stack operations must stop copying");
    }
    auto volatile_access = function;
    volatile_access.values[volatile_access.blocks[3].values.back().value].is_volatile_access = true;
    ok &= expect(!thread(volatile_access, 6),
                 "volatile accesses must stop copying");
    ok &= expect(thread(function, 6), "the lifetime join must thread");
    ok &= verified(function, hir);
    ok &= expect(markers(function, ValueKind::LifetimeStart, 0) == 2,
                 "both specialized paths must start A");
    ok &= expect(markers(function, ValueKind::LifetimeEnd, 2) == 3,
                 "both specialized paths must end C before starting A");
    const auto conflicts = slot_conflicts(function, hir, StackReuse::All);
    ok &= expect(conflicts.conflicts[0] == std::vector<std::uint32_t>{1},
                 "A must conflict with B but may share with C");
    ok &= expect(conflicts.conflicts[1] == std::vector<std::uint32_t>({0, 2}),
                 "B must conflict with A and the earlier C lifetime");
    auto distinct = function;
    distinct.slots[0].distinct = true;
    ok &= expect(!slot_conflicts(distinct, hir, StackReuse::All).shared[0],
                 "a bypassed or stack object must remain distinct");
    distinct.slots[1].is_volatile = true;
    ok &= expect(!slot_conflicts(distinct, hir, StackReuse::All).shared[1],
                 "volatile objects must remain distinct");
    ok &= expect(slot_conflicts(function, hir, StackReuse::None).shared == std::vector<bool>(3),
                 "stack-reuse=none must retain separate storage");
    auto twice = function;
    ManagedValue call;
    call.id = {static_cast<std::uint32_t>(twice.values.size())};
    call.kind = ValueKind::Call;
    call.callee = hir::FunctionId{0};
    twice.values.push_back(call);
    FunctionDecl declaration;
    Attribute attribute;
    attribute.name = "returns_twice";
    declaration.attributes.push_back(attribute);
    auto twice_hir = hir;
    twice_hir.functions[0].definition = &declaration;
    ok &= expect(slot_conflicts(twice, twice_hir, StackReuse::All).shared == std::vector<bool>(3),
                 "a returns_twice call must disable sharing for the whole function");
    (void)eliminate_forwarding_blocks(function);
    ok &= verified(function, hir);
    ok &= expect(slot_conflicts(function, hir, StackReuse::All).conflicts == conflicts.conflicts,
                 "CFG cleanup must preserve the lifetime conflicts");
    return ok ? 0 : 1;
}
