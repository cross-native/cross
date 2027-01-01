// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/naked.hpp"
#include "middle/mir_types.hpp"

#include <algorithm>
#include <deque>
#include <set>
#include <tuple>

namespace cross::native {
namespace {

struct State {
    std::int64_t bytes{};
    int depth{};
    std::set<std::string_view> defined;
};

} // namespace

std::uint64_t verify_naked(const mir::ManagedFunction& body, const hir::Module& hir, const TargetInfo& target,
                           const mir::EndpointRegisters& endpoints, Diagnostics& diagnostics) {
    if (body.blocks.empty() || !target.instruction_model) return 0;
    const auto& model = *target.instruction_model;
    const auto& entity = hir.function(body.source);
    const auto& stack = model.ordered_registers;
    const auto position = [&](std::string_view name) {
        const auto found = std::ranges::find(stack, name);
        return found == stack.end() ? -1 : static_cast<int>(found - stack.begin());
    };
    State entry;
    entry.defined.insert(model.entry_resources.begin(), model.entry_resources.end());
    for (const auto& slot : body.slots)
        if (slot.physical_location)
            if (const auto* view = find_register(target, *slot.physical_location))
                entry.defined.insert(view->storage);
    int result_depth = 0;
    for (std::size_t i = 0; i < endpoints.size(); ++i) {
        if (!endpoints[i]) continue;
        const auto* view = find_register(target, *endpoints[i]);
        if (!view) continue;
        const auto depth = position(view->storage) + 1;
        const auto mode = i < entity.parameters.size() ? entity.parameters[i].mode : ParameterMode::Out;
        if (mode != ParameterMode::Out) entry.depth = std::max(entry.depth, depth);
        if (mode != ParameterMode::In) result_depth = std::max(result_depth, depth);
    }

    std::uint64_t peak = 0;
    std::vector<std::optional<State>> incoming(body.blocks.size());
    std::vector<const hir::Label*> labels(body.blocks.size());
    std::deque<mir::BlockId> work;
    const auto start = [&](mir::BlockId block) {
        if (!incoming[block.value]) work.push_back(block);
        incoming[block.value] = entry;
    };
    start(body.entry);
    for (const auto& item : body.labels) {
        const auto& label = hir.labels[item.label.value];
        labels[item.block.value] = &label;
        if (label.is_global) start(item.block);
    }
    std::set<std::tuple<const SourceFile*, std::size_t, std::string>> errors;
    const auto report = [&](SourceLocation location, std::string message) {
        if (errors.emplace(location.file, location.offset, message).second) diagnostics.error(location, message);
    };
    const auto bank = std::string(model.ordered_register_class);
    while (!work.empty()) {
        const auto id = work.front();
        work.pop_front();
        auto state = *incoming[id.value];
        const auto& block = body.blocks[id.value];
        for (const auto value_id : block.values) {
            const auto& value = body.values[value_id.value];
            if (value.kind != mir::ValueKind::MachineInstruction) {
                if (model.arithmetic_flags.empty()) continue;
                const bool binary = value.kind == mir::ValueKind::Binary &&
                    (mir::is_comparison(value.binary) || mir::integer_type(hir, value.type));
                const bool unary = value.kind == mir::ValueKind::Unary &&
                    value.unary != mir::UnaryOperation::BitNot && mir::integer_type(hir, value.type);
                if (binary || unary) state.defined.insert(model.arithmetic_flags);
                continue;
            }
            const auto& form = instruction_form(target, value.instruction_form);
            const auto at = value.location;
            const auto read = [&](std::string_view resource) {
                if (const auto n = position(resource); n >= 0) {
                    if (n >= state.depth)
                        report(at, "raw " + bank + " instruction reads " + std::string(resource) +
                                   " above the current dense stack depth " + std::to_string(state.depth));
                } else if (model.track_implicit_reads && !state.defined.contains(resource)) {
                    report(at, "raw instruction reads undefined machine resource '" + std::string(resource) + "'");
                }
            };
            for (const auto name : form.implicit_reads) read(name);
            const auto& fields = value.rare->fixed_operands;
            for (std::size_t i = 0; i < fields.size(); ++i) {
                const auto& operand = fields[i];
                if (operand.index) read(target.registers[*operand.index].storage);
                if (!operand.reg) continue;
                const auto name = target.registers[*operand.reg].storage;
                if (const auto n = position(name); n >= 0) {
                    if (n >= state.depth)
                        report(at, "raw " + bank + " operand " + std::string(name) +
                                   " is above the current dense stack depth " + std::to_string(state.depth));
                } else if (operand.memory || form.operands[i].role != InstructionOperandRole::Output) {
                    read(name);
                }
            }
            for (std::size_t i = 0; i < fields.size(); ++i)
                if (fields[i].reg && !fields[i].memory && form.operands[i].role != InstructionOperandRole::Input)
                    state.defined.insert(target.registers[*fields[i].reg].storage);
            for (const auto name : form.implicit_writes) state.defined.insert(name);
            state.bytes -= form.stack_delta;
            if (state.bytes < 0) {
                report(at, "raw stack instruction reads above the entry stack baseline");
                state.bytes = 0;
            }
            peak = std::max(peak, static_cast<std::uint64_t>(state.bytes));
            state.depth = form.ordered_stack_reset ? 0 : state.depth + form.ordered_stack_delta;
            if (state.depth < 0) {
                report(at, "raw " + bank + " instruction pops above the empty stack baseline");
                state.depth = 0;
            } else if (state.depth > static_cast<int>(stack.size())) {
                report(at, "raw " + bank + " instruction overflows the register stack");
                state.depth = static_cast<int>(stack.size());
            }
            if (form.control == InstructionControlEffect::RawReturn) {
                const auto where = " at " + std::string(form.name);
                if (state.bytes)
                    report(at, "raw stack depth is " + std::to_string(state.bytes) + " bytes" + where + "; expected 0");
                if (state.depth != result_depth)
                    report(at, "raw " + bank + " stack depth is " + std::to_string(state.depth) +
                               where + "; interface requires " + std::to_string(result_depth));
            }
        }
        const auto& term = block.terminator;
        if (term.kind == mir::TerminatorKind::IndirectBranch && term.successors.empty() && term.value &&
            (state.bytes || state.depth != entry.depth)) {
            const auto& address = body.values[term.value->value];
            if (address.kind == mir::ValueKind::FunctionAddress || address.kind == mir::ValueKind::LabelAddress)
                report(term.location, state.bytes
                    ? "restore the entry stack depth before a cross-function goto (" + std::to_string(state.bytes) +
                          " bytes still pushed)"
                    : "restore the entry " + bank + " stack depth before a cross-function goto");
        }
        for (const auto next : term.successors) {
            auto& previous = incoming[next.value];
            if (!previous) {
                previous = state;
                work.push_back(next);
                continue;
            }
            if (previous->bytes != state.bytes || previous->depth != state.depth) {
                // Non-addressed branch labels have left the entry list.
                const auto at = body.blocks[next.value].location;
                for (const auto label : entity.labels) {
                    const auto& source = hir.label(label);
                    if (source.location.file == at.file && source.location.offset == at.offset)
                        labels[next.value] = &source;
                }
            }
            const auto* label = labels[next.value];
            const auto where = label ? "label '" + label->source_name + "'" : "control-flow join";
            const auto at = label ? label->location : body.blocks[next.value].location;
            if (previous->bytes != state.bytes)
                report(at, "inconsistent raw stack depth at " + where + ": " +
                           std::to_string(previous->bytes) + " bytes versus " + std::to_string(state.bytes) + " bytes");
            if (previous->depth != state.depth)
                report(at, "inconsistent raw " + bank + " stack depth at " + where + ": " +
                           std::to_string(previous->depth) + " entries versus " + std::to_string(state.depth));
            if (std::erase_if(previous->defined, [&](auto name) { return !state.defined.contains(name); }))
                work.push_back(next);
        }
    }
    return peak;
}

} // namespace cross::native
