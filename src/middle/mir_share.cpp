// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_share.hpp"

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <optional>
#include <unordered_set>

namespace cross::mir {
namespace {

using Binary = BinaryOperation;

struct Operation {
    ValueKind kind;
    Binary binary;
    IntrinsicOperation intrinsic;
    CastOperation cast;
    std::uint32_t result;
    std::vector<std::uint32_t> arguments;
    std::size_t processor{};

    auto operator<=>(const Operation&) const = default;
};

struct Site {
    std::size_t function;
    ValueId value;
};

// The wide expander obtains both results from the same division when
// they occur in one block. Splitting that work into two calls loses it.
enum DivisionResult : unsigned { Quotient = 1, Remainder = 2 };

unsigned division_result(const ManagedValue& value) {
    if (value.kind != ValueKind::Binary) return 0;
    switch (value.binary) {
    case Binary::SignedDivide: case Binary::UnsignedDivide: return Quotient;
    case Binary::SignedRemainder: case Binary::UnsignedRemainder: return Remainder;
    default: return 0;
    }
}

using DivisionResults = std::map<std::pair<std::uint32_t, std::uint32_t>, unsigned>;

std::size_t instructions(const ManagedValue& v, const ManagedFunction& function,
                         const hir::Module& hir, const Subtarget& target, bool speed,
                         const ManagedBlock& block, DivisionResults& results) {
    if (v.kind != ValueKind::Binary && v.kind != ValueKind::Cast && v.kind != ValueKind::Intrinsic)
        return 0;
    if (const auto cost = software_float_instructions(function, hir, target, v)) return cost;
    if (!division_result(v) || hir.type(v.type).kind != hir::Type::Kind::Builtin ||
        hir::is_floating(hir, v.type)) return 0;
    const auto width = type_bits(hir, v.type);
    const auto word = target.integer_register_bits();
    if (width <= word) return 0;
    auto id = v.operands[1];
    while (function.values[id.value].kind == ValueKind::Cast) {
        const auto& cast = function.values[id.value];
        if (cast.cast != CastOperation::ZeroExtend && cast.cast != CastOperation::SignExtend &&
            cast.cast != CastOperation::Reinterpret) break;
        id = cast.operands.front();
        // A word-sized divisor allows a digit step without a test for
        // the high half. The call boundary would hide that fact.
        if (speed && cast.cast == CastOperation::ZeroExtend &&
            type_bits(hir, function.values[id.value].type) <= word) return 0;
    }
    const auto& divisor = function.values[id.value];
    if (divisor.kind == ValueKind::ConstantInteger) {
        auto low = divisor.integer, high = divisor.integer_high;
        if (std::popcount(low) + std::popcount(high) <= 1) return 0;
        if (high >> 63U && is_signed_integer(hir, v.type)) {
            low = 0 - low;
            high = ~high + (low == 0);
        }
        // Two native divides by a one-word magnitude beat the general body.
        if (speed && width <= target.selected_integer_bits() && !high) return 0;
    }

    if (results.empty()) {
        for (const auto other : block.values) {
            const auto& value = function.values[other.value];
            if (const auto result = division_result(value))
                results[{value.operands[0].value, value.operands[1].value}] |= result;
        }
    }
    if (results.at({v.operands[0].value, v.operands[1].value}) == (Quotient | Remainder)) return 0;

    // The restoring loop shifts both pairs, compares and conditionally
    // subtracts. Digit division also needs a word quotient and correction.
    const auto divide = target.integer_operation_instructions(CostedIntegerOperation::Divide, {word, false});
    return (width / word) * (12 + divide.value_or(0)) + (is_signed_integer(hir, v.type) ? 12 : 0);
}

std::string name(const ManagedValue& v) {
    if (v.kind == ValueKind::Cast) return "convert";
    if (v.kind == ValueKind::Intrinsic)
        return v.intrinsic == IntrinsicOperation::Sqrt ? "sqrt" :
               v.intrinsic == IntrinsicOperation::Fmin ? "min" : "max";
    switch (v.binary) {
    case Binary::Add: return "add";
    case Binary::Subtract: return "sub";
    case Binary::Multiply: return "mul";
    case Binary::SignedDivide: case Binary::UnsignedDivide: return "div";
    case Binary::SignedRemainder: case Binary::UnsignedRemainder: return "rem";
    default: return "cmp";
    }
}

hir::FunctionId make_routine(ManagedModule& module, hir::Module& hir, Site site,
                             std::unordered_set<std::string>& symbols, std::string_view section,
                             const GroupSections* group, const Subtarget* processor) {
    const auto& caller = module.functions[site.function];
    const auto& owner = hir.function(caller.source);
    const auto& original = caller.values[site.value.value];
    const auto id = hir::FunctionId{static_cast<std::uint32_t>(hir.functions.size())};
    hir::Function entity;
    entity.id = id;
    entity.target_override = processor;
    entity.location = original.location;
    entity.source_unit = owner.source_unit;
    entity.unit_index = owner.unit_index;
    for (const auto& f : hir.functions)
        if (f.unit_index == owner.unit_index)
            entity.unit_ordinal = std::max(entity.unit_ordinal, f.unit_ordinal + 1);
    const auto input = caller.values[original.operands.front().value].type;
    std::string stem = "__cross_" + name(original) + "_" + type_name(hir, input);
    if (input != original.type) stem += "_" + type_name(hir, original.type);
    for (auto& ch : stem)
        if (!(ch >= 'a' && ch <= 'z') && !(ch >= '0' && ch <= '9')) ch = '_';
    // The local-name pass has already run. Named groups sharing an
    // object are separate ABI and placement domains.
    if (group) stem += ".g" + std::to_string(group->unique);
    entity.link_symbol = stem;
    for (unsigned n = 1; !symbols.insert(entity.link_symbol).second; ++n)
        entity.link_symbol = stem + "_" + std::to_string(n);
    entity.source_name = entity.link_symbol;
    entity.linkage = Linkage::Static;
    entity.abi = hir.default_abi;
    entity.abi_contract = hir::AbiContract::Dynamic;
    entity.result_type = original.type;
    entity.ownership = hir::BodyOwnership::ManagedMir;
    entity.minimum_alignment = 4;
    entity.effects.emplace();
    if (!section.empty()) entity.section = section;

    ManagedFunction body;
    body.source = id;
    body.target_override = processor;
    body.location = original.location;
    body.interface_registers = caller.interface_registers;
    body.entry = {0};
    body.result_type = original.type;
    auto& entry = body.effects.emplace_back();
    entry.id = {0};
    entry.location = original.location;
    auto& block = body.blocks.emplace_back();
    block.id = body.entry;
    block.effect = entry.id;
    block.location = original.location;
    for (const auto operand : original.operands) {
        const auto type = caller.values[operand.value].type;
        auto& parameter = entity.parameters.emplace_back();
        parameter.location = original.location;
        parameter.name = "x" + std::to_string(body.parameters.size());
        parameter.type = type;
        auto& arg = body.values.emplace_back();
        arg.id = {static_cast<std::uint32_t>(body.parameters.size())};
        arg.kind = ValueKind::Parameter;
        arg.parameter_index = arg.id.value;
        arg.type = type;
        arg.location = original.location;
        body.parameters.push_back(arg.id);
        block.values.push_back(arg.id);
    }
    auto& operation = body.values.emplace_back(original);
    operation.id = {static_cast<std::uint32_t>(body.parameters.size())};
    operation.inline_site.reset();
    operation.operands = body.parameters;
    block.values.push_back(operation.id);
    block.terminator.kind = TerminatorKind::Return;
    block.terminator.location = original.location;
    block.terminator.value = operation.id;
    block.terminator.effect = entry.id;
    hir.functions.push_back(std::move(entity));
    module.definitions.insert(id.value);
    module.functions.push_back(std::move(body));
    if (!module.unsettled.empty()) module.unsettled.push_back(true);
    return id;
}

} // namespace

void share_operations(ManagedModule& module, hir::Module& hir, const Subtarget& target,
                      const CompilerOptions& options, Diagnostics& diagnostics) {
    const auto section = resolved_text(options, "f.operation-section");
    if (section.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.$-") !=
        std::string_view::npos) {
        diagnostics.error({}, "invalid section name for -foperation-section");
        return;
    }
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    // Number processors in encounter order. Pointer order must never
    // determine the order or the names of the emitted local symbols.
    std::vector<const Subtarget*> processors;
    std::map<const Subtarget*, std::size_t> routines;
    const auto routine_processor = [&](const Subtarget& cpu) -> std::optional<std::size_t> {
        if (const auto found = routines.find(&cpu); found != routines.end()) return found->second;
        const auto* processor = &cpu;
        if (const auto adjust = cpu.target().shared_operation_features; adjust && module.function_targets) {
            const auto features = adjust(cpu);
            if (!features.empty()) {
                std::size_t index = 0;
                processor = module.function_targets->resolve(cpu, options, features, diagnostics, index);
                if (!processor) return {};
            }
        }
        const auto pos = std::ranges::find(processors, processor);
        const auto index = static_cast<std::size_t>(pos - processors.begin());
        if (pos == processors.end()) processors.push_back(processor);
        routines.emplace(&cpu, index);
        return index;
    };
    std::map<Operation, std::vector<Site>> uses;
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        auto& function = module.functions[i];
        const auto& entity = hir.function(function.source);
        if (module.settled(function) || entity.naked || !entity.definition ||
            std::ranges::any_of(entity.declarations, [](const auto* decl) {
                return decl && decl->attribute("interrupt");
            })) continue;
        const auto& cpu = function.processor(target);
        const auto word = cpu.integer_register_bits();
        const auto words = [&](hir::TypeId type) { return (type_bits(hir, type) + word - 1) / word; };
        const auto operand_registers = cpu.target().cost_model.integer_operand_registers;
        const bool limited = operand_registers && operand_registers(cpu);
        // Expose constant expression trees before a call could hide them
        // from the constant folder in the software expansion.
        if (options.tree_ccp && std::ranges::any_of(function.values, [&](const auto& v) {
                return software_float_instructions(function, hir, cpu, v) != 0;
            }))
            (void)fold_constants(function, hir, options.floating_environment, cpu.nan_encoding());
        std::optional<std::size_t> processor;
        std::vector<std::uint64_t> visits;
        for (const auto& block : function.blocks) {
            DivisionResults results;
            for (const auto id : block.values) {
                const auto& v = function.values[id.value];
                const auto cost = instructions(v, function, hir, cpu, speed, block, results);
                if (!cost || v.effect_output ||
                    traps_where_speculated(v, function, hir, options.floating_environment)) continue;
                Operation op{v.kind, v.kind == ValueKind::Binary ? v.binary : Binary::Add,
                             v.kind == ValueKind::Intrinsic ? v.intrinsic : IntrinsicOperation::Expect,
                             v.kind == ValueKind::Cast ? v.cast : CastOperation::Reinterpret, v.type.value, {}};
                unsigned traffic = 2 + words(v.type);
                bool constant = true;
                for (const auto operand : v.operands) {
                    const auto& arg = function.values[operand.value];
                    op.arguments.push_back(arg.type.value);
                    traffic += words(arg.type);
                    constant &= arg.kind == ValueKind::ConstantInteger || arg.kind == ValueKind::ConstantFloating;
                }
                if (constant || cost <= 2 * traffic) continue;
                if (speed) {
                    if (visits.empty()) visits = block_frequencies(module, function, hir, branch_certain);
                    const auto frequency = visits[block.id.value];
                    if (frequency > branch_certain && cost <= 5 * traffic) continue;
                    // Only a fraction of an IEEE expansion executes for
                    // normal inputs. On common paths charge moves against
                    // that fraction. With a restricted operand bank the
                    // call also saves staging and spills inside the body.
                    const bool fast = v.kind == ValueKind::Binary &&
                        (v.binary == Binary::Add || v.binary == Binary::Subtract || v.binary == Binary::Multiply);
                    if (!limited && !fast && frequency >= branch_certain / 2 && cost <= 24 * traffic &&
                        (hir::is_floating(hir, v.type) ||
                         hir::is_floating(hir, function.values[v.operands.front().value].type))) continue;
                }
                if (!processor) {
                    processor = routine_processor(cpu);
                    if (!processor) return;
                }
                op.processor = *processor;
                uses[std::move(op)].push_back({i, id});
            }
        }
    }
    if (uses.empty()) return;
    std::unordered_set<std::string> symbols;
    for (const auto& f : hir.functions) symbols.insert(f.link_symbol);
    for (const auto& o : hir.objects) symbols.insert(o.link_symbol);
    for (const auto& label : hir.labels) symbols.insert(label.link_symbol);
    std::vector<bool> changed(module.functions.size());
    for (const auto& [op, sites] : uses) {
        if (sites.size() < 2) continue;
        // A private interface may fall back to the compilation ABI. Local
        // arithmetic can support more modes than that ABI can transport
        // directly (for example, an f128 result on MIPS o32).
        const auto& abi = target.abi_info();
        const auto value = [&](std::uint32_t type) {
            return hir::abi_value_for(hir, {type}, target.target(), abi);
        };
        std::vector<AbiValue> arguments;
        for (auto type : op.arguments) arguments.push_back(value(type));
        const auto result = value(op.result);
        const auto layout = classify_signature(abi, arguments, {&result, 1}, target.enabled_features());
        if (!layout || layout.layout.results.front().indirect ||
            std::ranges::any_of(layout.layout.call.arguments, &ArgumentAssignment::indirect)) continue;
        const auto* processor = processors[op.processor];
        const auto callee = make_routine(module, hir, sites.front(), symbols, section,
                                         options.group_sections.get(), processor == &target ? nullptr : processor);
        for (const auto site : sites) {
            auto& function = module.functions[site.function];
            auto& v = function.values[site.value.value];
            ManagedValue call;
            call.kind = ValueKind::Call;
            call.id = v.id;
            call.location = v.location;
            call.inline_site = v.inline_site;
            call.callee = callee;
            call.type = v.type;
            call.operands = std::move(v.operands);
            for (const auto arg : call.operands)
                call.call_arguments.push_back({arg, {}, function.values[arg.value].type, false});
            v = std::move(call);
            changed[site.function] = true;
        }
    }
    hir.index_names();
    for (std::size_t i = 0; i < changed.size(); ++i)
        if (changed[i]) chain_effects(module.functions[i]);
}

} // namespace cross::mir
