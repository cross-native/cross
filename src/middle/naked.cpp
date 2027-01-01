// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "middle/naked.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <set>

namespace cross::mir {

// Whether the register has a mode of the type's class at least as wide
// as the type, and with `exactly`, one as wide, which no record has.
bool naked_register_holds(const hir::Module& module, const TargetInfo& target,
                          std::string_view register_name, hir::TypeId type, bool exactly) {
    const auto* view = find_register(target, register_name);
    const auto value = naked_mode(module, type);
    if (view && module.type(type).kind == hir::Type::Kind::Vector)
        return view->instruction_vector_values && view->bits == hir::type_bits(module, type);
    if (exactly && module.type(type).kind == hir::Type::Kind::Record) return false;
    return view && std::ranges::any_of(view->instruction_scalar_modes,
                                       [&](const RegisterEntry::ScalarMode& mode) {
        return mode.floating == value.floating && (exactly ? mode.bits == value.bits : mode.bits >= value.bits);
    });
}

EndpointRegisters naked_endpoints(const hir::Function& function, EndpointRegisters result) {
    const auto explicit_location = [](const std::optional<std::string>& location) {
        return location && *location != "auto";
    };
    for (std::size_t index = 0; index < function.parameters.size(); ++index)
        if (explicit_location(function.parameters[index].physical_location))
            result[index] = function.parameters[index].physical_location;
    if (explicit_location(function.result_location)) result.back() = function.result_location;
    return result;
}

// The endpoint list only records single registers. Consult the ABI on
// the error path to distinguish a stack argument from a split value.
bool naked_parameter_on_stack(const hir::Module& module, const Subtarget& processor,
                              const hir::Function& function, std::size_t index) {
    const auto& location = function.parameters[index].physical_location;
    if (location && *location != "auto") return false;
    const auto& target = processor.target();
    const auto* abi = find_abi(target, function.abi);
    if (!abi) return false;
    std::vector<AbiValue> arguments, results;
    for (const auto& parameter : function.parameters)
        arguments.push_back(hir::abi_value_for(module, parameter.type, target, *abi,
            parameter.mode == ParameterMode::In ? ValueTransport::Direct : ValueTransport::ByReference));
    const auto& result = module.type(function.result_type);
    if (result.kind != hir::Type::Kind::Builtin || result.builtin != BuiltinType::Void)
        results.push_back(hir::abi_value_for(module, function.result_type, target, *abi));
    const auto classified = function.variadic
        ? classify_variadic_signature(*abi, arguments, results, arguments.size(), processor.abi_features())
        : classify_signature(*abi, arguments, results, processor.abi_features());
    return classified && index < classified.layout.call.arguments.size() &&
        std::ranges::any_of(classified.layout.call.arguments[index].pieces, [](const auto& piece) {
            return piece.location.kind == LocationKind::Stack;
        });
}

bool check_naked_tail(const hir::Module& module, const Subtarget& processor, Diagnostics& diagnostics,
                      const hir::Function& caller, const EndpointRegisters& incoming,
                      const hir::Function& callee, const EndpointRegisters& placed, const Expr& call,
                      const std::function<std::optional<NakedBinding>(const NameKey&)>& lookup) {
    const auto& target = processor.target();
    const auto refuse = [&](SourceLocation location, const std::string& reason) {
        diagnostics.error(location, "musttail in a naked function " + reason);
        return false;
    };
    if (callee.fixed_address)
        return refuse(call.location, "requires a symbolic entry for a direct jump");
    const auto count = callee.parameters.size();
    if (call.arguments.size() != count)
        return refuse(call.location, "cannot pass unnamed variadic arguments");
    const auto input = [](const hir::Parameter& parameter) { return parameter.mode == ParameterMode::In; };
    if (!std::ranges::all_of(callee.parameters, input))
        return refuse(call.location, "requires a callee whose parameters are all 'in'");
    const auto same = [&](const std::optional<std::string>& left, const std::optional<std::string>& right) {
        const auto* entry = left ? find_register(target, *left) : nullptr;
        return entry && right && entry == find_register(target, *right);
    };
    // A value that its register holds in a wider mode keeps the
    // extension of the interface that placed it, which satisfies a
    // receiving interface that names the register or has the same ABI.
    const auto automatic = [](const std::optional<std::string>& location) {
        return !location || *location == "auto";
    };
    const auto extended = [&](const std::optional<std::string>& sent, const std::optional<std::string>& received) {
        return !automatic(received) || (automatic(sent) && caller.abi == callee.abi);
    };
    for (std::size_t index = 0; index < count; ++index) {
        const auto& argument = *call.arguments[index];
        const auto& parameter = callee.parameters[index];
        const auto& expected = placed[index];
        if (!expected && naked_parameter_on_stack(module, processor, callee, index))
            return refuse(argument.location, "cannot pass stack parameter '" + parameter.name + "'");
        if (!expected)
            return refuse(argument.location, "cannot pass parameter '" + parameter.name +
                                                 "', which is in no one known register");
        const auto* source = &argument;
        while (source->kind == Expr::Kind::Parenthesized && source->left) source = source->left.get();
        const auto name = source->kind == Expr::Kind::Name ? std::optional{name_key(*source)} : std::nullopt;
        const auto binding = name ? lookup(*name) : std::nullopt;
        // The caller's parameters without a name in the body stay where
        // its interface placed them.
        const auto unnamed = std::ranges::find_if(caller.parameters, [&](const auto& own) {
            return name && !binding && input(own) && name_key(own) == *name;
        });
        const auto position = static_cast<std::size_t>(unnamed - caller.parameters.begin());
        const auto held = binding ? binding->reg
            : unnamed != caller.parameters.end() ? incoming[position] : std::nullopt;
        const auto mode = binding ? binding->mode : unnamed != caller.parameters.end()
            ? naked_mode(module, unnamed->type) : NakedMode{};
        if (!held || !same(held, expected) || mode != naked_mode(module, parameter.type))
            return refuse(argument.location,
                          "requires argument " + std::to_string(index + 1) + " to name the register '" +
                              *expected + "' that holds parameter '" + parameter.name + "' with its type");
        if (unnamed != caller.parameters.end() &&
            !extended(unnamed->physical_location, parameter.physical_location))
            return refuse(argument.location, "cannot pass argument " + std::to_string(index + 1) +
                                                 " without the extension that its ABI gives parameter '" +
                                                 parameter.name + "'");
    }
    const auto result = naked_mode(module, caller.result_type);
    const auto& type = module.type(caller.result_type);
    const bool returns = type.kind != hir::Type::Kind::Builtin || type.builtin != BuiltinType::Void;
    if (result != naked_mode(module, callee.result_type) ||
        (returns && !same(incoming.back(), placed.back())))
        return refuse(call.location, "requires the callee to return its result where the caller does");
    if (returns && !naked_register_holds(module, target, *incoming.back(), caller.result_type, true) &&
        !extended(callee.result_location, caller.result_location))
        return refuse(call.location, "requires the callee to extend its result as the caller's ABI does");

    // A tail jump cannot save and restore any register for its caller.
    if (callee.noreturn() || !diagnostics.enabled(Warning::NakedTailClobbers)) return true;
    const auto covered = [&](std::string_view name) {
        const auto* reg = find_register(target, name);
        const auto matches = [&](std::string_view other) {
            const auto* view = find_register(target, other);
            return name == other || (reg && view && reg->storage == view->storage);
        };
        return !reg || std::ranges::any_of(caller.clobbers, matches) ||
               std::ranges::any_of(incoming, [&](const auto& loc) { return loc && matches(*loc); });
    };
    const auto warn = [&](std::string_view reg) {
        diagnostics.warning(Warning::NakedTailClobbers, call.location,
            "musttail callee '" + callee.source_name + "' may change '" + std::string(reg) +
            "' outside the naked function's clobber contract");
    };
    for (const auto& name : callee.clobbers) {
        if (!covered(name)) {
            warn(name);
            return true;
        }
    }
    if (callee.naked) {
        for (const auto& loc : placed) {
            if (loc && !covered(*loc)) {
                warn(*loc);
                break;
            }
        }
    } else if (const auto* abi = find_abi(target, callee.abi); abi && !hir::fully_custom(module, callee)) {
        for (const auto& name : abi->call_clobbers) {
            // A shared ABI can name banks absent from the caller's CPU.
            if (const auto* reg = find_register(target, name);
                reg && !processor.supports_registry_feature(reg->feature)) continue;
            if (covered(name) ||
                std::ranges::find(abi->call_preserved_views, name) != abi->call_preserved_views.end()) continue;
            warn(name);
            break;
        }
    }
    return true;
}

std::vector<std::vector<std::string_view>> naked_exit_registers(const ManagedFunction& body, const TargetInfo& target) {
    using Registers = std::set<std::string_view>;
    const auto bound = [&](const ManagedValue& value, auto&& visit) {
        const auto& name = body.slots[value.slot->value].physical_location;
        if (const auto* view = name ? find_register(target, *name) : nullptr) visit(view->storage);
    };
    const auto apply = [&](const ManagedValue& value, Registers& held) {
        switch (value.kind) {
        case ValueKind::Store:
            bound(value, [&](auto reg) { held.insert(reg); });
            break;
        case ValueKind::LifetimeStart:
        case ValueKind::LifetimeEnd:
            bound(value, [&](auto reg) { held.erase(reg); });
            break;
        case ValueKind::MachineInstruction: {
            const auto& form = instruction_form(target, value.instruction_form);
            const auto& fields = value.rare->fixed_operands;
            for (std::size_t i = 0; i < fields.size(); ++i)
                if (fields[i].reg && !fields[i].memory && form.operands[i].role != InstructionOperandRole::Input)
                    held.insert(target.registers[*fields[i].reg].storage);
            break;
        }
        default: break;
        }
    };
    std::vector<Registers> outgoing(body.blocks.size());
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : body.blocks) {
            Registers held;
            for (const auto from : block.predecessors)
                held.insert(outgoing[from.value].begin(), outgoing[from.value].end());
            for (const auto id : block.values) apply(body.values[id.value], held);
            if (held == outgoing[block.id.value]) continue;
            outgoing[block.id.value] = std::move(held);
            changed = true;
        }
    }
    std::vector<std::vector<std::string_view>> result(body.blocks.size());
    for (const auto& block : body.blocks)
        if (block.terminator.successors.empty())
            result[block.id.value].assign(outgoing[block.id.value].begin(), outgoing[block.id.value].end());
    return result;
}

// Whether control can enter the statement other than at its start: through a
// label, or through a case/default label of an enclosing switch. A nested
// switch's own case labels are entered only through that switch.
bool contains_entry_label(const Statement& statement, bool nested_switch) {
    if (statement.kind == Statement::Kind::Label) return true;
    if (!nested_switch && (statement.kind == Statement::Kind::Case ||
                           statement.kind == Statement::Kind::Default)) {
        return true;
    }
    nested_switch |= statement.kind == Statement::Kind::Switch;
    for (const auto& child : statement.statements) {
        if (contains_entry_label(*child, nested_switch)) return true;
    }
    return (statement.first &&
            contains_entry_label(*statement.first, nested_switch)) ||
           (statement.second &&
            contains_entry_label(*statement.second, nested_switch));
}

} // namespace cross::mir
