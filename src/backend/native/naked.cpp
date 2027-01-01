// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/naked.hpp"
#include "backend/native/machine_transform.hpp"
#include "common/integer_semantics.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_types.hpp"

#include <algorithm>
#include <deque>
#include <set>
#include <tuple>

namespace cross::native {
namespace {

struct State {
    std::optional<std::uint64_t> bytes{0};
    int depth{};
    std::set<std::string_view> defined;
};

// A pointer replacement abandons the entry stack. Only a full-width
// adjustment of the current pointer preserves a known displacement.
std::optional<std::int64_t> stack_adjustment(const mir::ManagedFunction& body, const hir::Module& hir,
    const TargetInfo& target, const mir::ManagedValue& value, const InstructionEntry* form) {
    const auto& sp = target.instruction_model->stack_pointer;
    const auto ordinary = form ? form->stack_delta : 0;
    if (sp.storage.empty()) return ordinary;
    const auto displacement = [&](std::uint64_t bits) -> std::int64_t {
        return hir.address_bits == 32 ? static_cast<std::int32_t>(bits) : static_cast<std::int64_t>(bits);
    };
    const auto constant = [&](mir::ValueId id, bool subtract) -> std::optional<std::int64_t> {
        const auto amount = mir::folded_integer_constant(body, hir, id);
        if (!amount) return {};
        const auto type = body.values[id.value].type;
        const auto bytes = convert_integer(*amount, {hir::type_bits(hir, type), mir::signed_type(hir, type)},
                                           {hir.address_bits, true}).low;
        return displacement(subtract ? 0 - bytes : bytes);
    };
    if (form) {
        const auto& fields = value.rare->fixed_operands;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            const auto& field = fields[i];
            if (field.memory || !field.reg || form->operands[i].role == InstructionOperandRole::Input) continue;
            const auto& dest = target.registers[*field.reg];
            if (dest.storage != sp.storage) continue;
            if (dest.bits != hir.address_bits || i != 0 || fields.size() != 2) return {};
            if (form->name == sp.address) {
                const auto& address = fields[1];
                if (address.memory && address.reg && !address.index &&
                    target.registers[*address.reg].storage == sp.storage) return address.displacement;
            } else if ((form->name == sp.add || form->name == sp.subtract) && value.operands.size() == 1) {
                return constant(value.operands.front(), form->name == sp.subtract);
            }
            return {};
        }
        return ordinary;
    }
    const auto binding = [&](const mir::ManagedValue& access) -> const RegisterEntry* {
        if (!access.slot) return nullptr;
        const auto& name = body.slots[access.slot->value].physical_location;
        return name ? find_register(target, *name) : nullptr;
    };
    const auto* dest = binding(value);
    if (!dest || dest->storage != sp.storage) return 0;
    if (mir::storage_size(hir, body.slots[value.slot->value].type, target) * 8 < hir.address_bits) return {};
    const auto unwrap = [&](mir::ValueId id) -> const mir::ManagedValue& {
        while (body.values[id.value].kind == mir::ValueKind::Cast &&
               body.values[id.value].cast == mir::CastOperation::Reinterpret)
            id = body.values[id.value].operands.front();
        return body.values[id.value];
    };
    const auto current = [&](const mir::ManagedValue& input) {
        return input.kind == mir::ValueKind::StackAddress ||
               (input.kind == mir::ValueKind::Load && binding(input) == dest);
    };
    const auto& source = unwrap(value.operands.front());
    if (current(source)) return 0;
    if (source.kind == mir::ValueKind::Binary &&
        (source.binary == mir::BinaryOperation::Add || source.binary == mir::BinaryOperation::Subtract)) {
        const auto left = source.operands[0], right = source.operands[1];
        if (current(unwrap(left))) return constant(right, source.binary == mir::BinaryOperation::Subtract);
        if (source.binary == mir::BinaryOperation::Add && current(unwrap(right))) return constant(left, false);
    }
    if (source.kind == mir::ValueKind::MachineInstruction && source.operands.size() == 2 &&
        current(unwrap(source.operands.front()))) {
        const auto name = instruction_form(target, source.instruction_form).name;
        if (name == sp.add || name == sp.subtract) return constant(source.operands.back(), name == sp.subtract);
    }
    if (source.kind == mir::ValueKind::IndexedAddress && current(unwrap(source.operands.front()))) {
        const auto index = mir::folded_integer_constant(body, hir, source.operands[1]);
        const auto element = hir.type(source.type).pointee;
        if (index && element)
            return displacement(index->low * mir::storage_size(hir, *element, target));
    }
    return {};
}

} // namespace

mir::StackUsage verify_naked(const mir::ManagedFunction& body, const hir::Module& hir, const TargetInfo& target,
                           const mir::EndpointRegisters& endpoints, Diagnostics& diagnostics) {
    if (body.blocks.empty() || !target.instruction_model) return {};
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

    // A later edge may bring an unknown stack to a join. Delay ordinary
    // depth diagnostics and peak accounting until all such edges arrive.
    mir::StackUsage usage;
    std::vector<std::uint64_t> peaks(body.blocks.size());
    std::vector<std::tuple<mir::BlockId, SourceLocation, std::string>> pending;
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
        const auto adjust = [&](const mir::ManagedValue& value, const InstructionEntry* form) {
            if (!state.bytes) return;
            const auto delta = stack_adjustment(body, hir, target, value, form);
            if (!delta) {
                usage.dynamic = true;
                state.bytes.reset();
            } else if (*delta > 0 && static_cast<std::uint64_t>(*delta) > *state.bytes) {
                if (form && form->stack_delta) {
                    pending.emplace_back(id, value.location,
                                         "raw stack instruction reads above the entry stack baseline");
                    state.bytes = 0;
                } else {
                    // The program takes over what another function left.
                    usage.dynamic = true;
                    state.bytes.reset();
                }
            } else {
                *state.bytes -= static_cast<std::uint64_t>(*delta);
                peaks[id.value] = std::max(peaks[id.value], *state.bytes);
            }
        };
        for (const auto value_id : block.values) {
            const auto& value = body.values[value_id.value];
            if (value.kind != mir::ValueKind::MachineInstruction) {
                if (value.kind == mir::ValueKind::Store) adjust(value, nullptr);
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
            adjust(value, &form);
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
                if (state.bytes.value_or(0))
                    pending.emplace_back(id, at, "raw stack depth is " + std::to_string(*state.bytes) +
                                                  " bytes" + where + "; expected 0");
                if (state.depth != result_depth)
                    report(at, "raw " + bank + " stack depth is " + std::to_string(state.depth) +
                               where + "; interface requires " + std::to_string(result_depth));
            }
        }
        const auto& term = block.terminator;
        if (term.kind == mir::TerminatorKind::IndirectBranch && term.successors.empty() && term.value &&
            (state.bytes.value_or(0) || state.depth != entry.depth)) {
            const auto& address = body.values[term.value->value];
            if (address.kind == mir::ValueKind::FunctionAddress || address.kind == mir::ValueKind::LabelAddress) {
                // A function gets the stack as it is: a return address
                // pushed by hand, a frame. A label expects the entry depth.
                if (address.kind == mir::ValueKind::LabelAddress && state.bytes.value_or(0))
                    pending.emplace_back(id, term.location, "restore the entry stack depth before a cross-function goto (" +
                                         std::to_string(*state.bytes) + " bytes still pushed)");
                if (state.depth != entry.depth)
                    report(term.location, "restore the entry " + bank + " stack depth before a cross-function goto");
            }
        }
        for (const auto next : term.successors) {
            auto& previous = incoming[next.value];
            if (!previous) {
                previous = state;
                work.push_back(next);
                continue;
            }
            const bool lost_depth = previous->bytes && !state.bytes;
            if (lost_depth) previous->bytes.reset();
            const bool mismatch = previous->bytes && state.bytes && previous->bytes != state.bytes;
            if (mismatch || previous->depth != state.depth) {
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
            if (mismatch)
                pending.emplace_back(next, at, "inconsistent raw stack depth at " + where + ": " +
                    std::to_string(*previous->bytes) + " bytes versus " + std::to_string(*state.bytes) + " bytes");
            if (previous->depth != state.depth)
                report(at, "inconsistent raw " + bank + " stack depth at " + where + ": " +
                           std::to_string(previous->depth) + " entries versus " + std::to_string(state.depth));
            if (std::erase_if(previous->defined, [&](auto name) { return !state.defined.contains(name); }) || lost_depth)
                work.push_back(next);
        }
    }
    for (auto& [block, location, message] : pending)
        if (incoming[block.value]->bytes) report(location, std::move(message));
    for (std::size_t i = 0; i < incoming.size(); ++i)
        if (incoming[i] && incoming[i]->bytes) usage.bytes = std::max(usage.bytes, peaks[i]);
    return usage;
}

void read_bound_registers(machine::Function& function, const RegisterFile& file, const InstructionPredicate& is_phi) {
    using machine::Register;
    const auto virt = [](Register reg) { return reg.kind == machine::RegisterKind::Virtual; };
    std::vector<unsigned> definitions(function.virtual_registers.size());
    DenseSet written(file.units.size());
    const auto writes = [&](const machine::Instruction& op, auto&& visit) {
        for (const auto* regs : {&op.defs, &op.clobbers})
            for (const auto reg : *regs)
                if (!virt(reg) && reg.id < file.units.size()) file.each_unit(file.view(reg.id, reg.mode.bits), visit);
    };
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        for (const auto def : op.defs) if (virt(def)) ++definitions[def.id];
        writes(op, [&](unsigned unit) { if (unit < file.units.size()) written.insert(unit); });
    });
    const auto bound = [&](const machine::Instruction& copy) -> std::optional<Register> {
        if (!plain_copy(copy)) return {};
        const auto to = copy.defs.front(), from = copy.uses.front();
        if (!virt(to) || virt(from) || definitions[to.id] != 1 || to.mode != from.mode || from.id >= file.units.size())
            return {};
        const auto view = file.view(from.id, from.mode.bits);
        const auto cls = file.class_for(function.virtual_register_classes[to.id], to.mode.bits);
        if (view.count != 1 || !cls || std::ranges::find(file.classes[*cls].order, view) == file.classes[*cls].order.end())
            return {};
        return from;
    };
    std::unordered_map<std::uint32_t, Register> constant;
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        if (const auto from = bound(op); from && !written.contains(from->id)) constant.emplace(op.defs.front().id, *from);
    });
    for (auto& block : function.blocks) {
        auto known = constant;
        for (auto& op : block.instructions) {
            for (auto& use : op.uses) {
                if (!virt(use)) continue;
                const auto value = use;
                const auto found = known.find(value.id);
                if (found == known.end() || is_phi(op) || found->second.mode != value.mode ||
                    std::ranges::any_of(op.ties, [&](const auto& tie) { return op.uses[tie.use] == value; })) continue;
                use = found->second;
                for (auto& operand : op.operands)
                    if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && reg->value == value)
                        reg->value = found->second;
            }
            writes(op, [&](unsigned unit) {
                std::erase_if(known, [&](const auto& item) { return item.second.id == unit; });
            });
            if (const auto from = bound(op)) known.insert_or_assign(op.defs.front().id, *from);
        }
    }
    // Constants that became operands need none either, also at -O0.
    (void)eliminate_dead_definitions(function, {}, true);
}

} // namespace cross::native
