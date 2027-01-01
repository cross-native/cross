// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_share.hpp"

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_call_fields.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_float_scale.hpp"
#include "middle/mir_shared_float.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <map>
#include <optional>
#include <unordered_set>

namespace cross::mir {
namespace {

using Binary = BinaryOperation;

bool integer_conversion(const ManagedValue& v) {
    return v.kind == ValueKind::Cast &&
        (v.cast == CastOperation::SignedIntegerToFloat || v.cast == CastOperation::UnsignedIntegerToFloat);
}

bool scaled_product(const ManagedFunction& function, const hir::Module& hir, const ManagedValue& v) {
    if (v.kind != ValueKind::Binary || v.binary != Binary::Multiply) return false;
    const auto scaled = [&](ValueId a, ValueId b) {
        const auto& source = function.values[a.value];
        if (!integer_conversion(source)) return false;
        const auto bits = type_bits(hir, function.values[source.operands.front().value].type);
        return integer_scale(bits, function.values[b.value]).has_value();
    };
    return scaled(v.operands[0], v.operands[1]) || scaled(v.operands[1], v.operands[0]);
}

struct Operation {
    ValueKind kind;
    Binary binary;
    IntrinsicOperation intrinsic;
    CastOperation cast;
    std::uint32_t result;
    std::vector<std::uint32_t> arguments;
    std::size_t processor{};
    bool both{};

    auto operator<=>(const Operation&) const = default;
};

struct Site {
    std::size_t function;
    ValueId value;
    std::optional<ValueId> other{};
    BlockId block{};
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

struct Division {
    unsigned results{};
    ValueId first{}, last{};
    unsigned count{};
};
using DivisionResults = std::map<std::pair<std::uint32_t, std::uint32_t>, Division>;

std::size_t instructions(const ManagedValue& v, const ManagedFunction& function,
                         const hir::Module& hir, const Subtarget& target, bool speed,
                         const ManagedBlock& block, DivisionResults& results, Site& site, unsigned word_divide) {
    if (v.kind != ValueKind::Binary && v.kind != ValueKind::Cast && v.kind != ValueKind::Intrinsic)
        return 0;
    if (const auto cost = software_float_instructions(function, hir, target, v)) return cost;
    if (!division_result(v) || hir.type(v.type).kind != hir::Type::Kind::Builtin ||
        hir::is_floating(hir, v.type)) return 0;
    const auto width = type_bits(hir, v.type);
    const auto word = target.integer_register_bits();
    if (width < word || (width == word && !word_divide)) return 0;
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
        // Keep constants visible to reciprocal multiplication, including
        // cores that switch instruction sets to issue a long multiply.
        if (width == word && target.integer_operation_instructions(
                CostedIntegerOperation::MultiplyHigh, {word, is_signed_integer(hir, v.type), {}, true})) return 0;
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
            if (const auto result = division_result(value)) {
                auto& division = results[{value.operands[0].value, value.operands[1].value}];
                division.results |= result;
                if (!division.count++) division.first = other;
                division.last = other;
            }
        }
    }
    const auto& division = results.at({v.operands[0].value, v.operands[1].value});
    if (division.results == (Quotient | Remainder)) {
        if (speed || division.count != 2 || division.first != v.id) return 0;
        const auto& other = function.values[division.last.value];
        if (other.effect_output || other.type != v.type ||
            (v.binary == Binary::SignedDivide || v.binary == Binary::SignedRemainder) !=
            (other.binary == Binary::SignedDivide || other.binary == Binary::SignedRemainder)) return 0;
        site.other = other.id;
        site.block = block.id;
    }

    if (width == word) return word_divide + (is_signed_integer(hir, v.type) ? 8 : 0);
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

struct RoutineBuilder {
    ManagedFunction& function;
    hir::Module& hir;
    std::vector<ValueId>& sequence;
    SourceLocation location;

    ValueId append(ManagedValue v) {
        v.location = location;
        v.id = {static_cast<std::uint32_t>(function.values.size())};
        sequence.push_back(v.id);
        function.values.push_back(std::move(v));
        return sequence.back();
    }

    ValueId binary(Binary op, ValueId a, ValueId b) {
        ManagedValue v;
        v.kind = ValueKind::Binary;
        v.binary = op;
        v.type = function.values[a.value].type;
        v.operands = {a, b};
        return append(std::move(v));
    }

    hir::TypeId pair_type(hir::TypeId type) const {
        return *hir.builtin(type_bits(hir, type) == 32 ? BuiltinType::U64 : BuiltinType::U128);
    }

    ValueId shift(Binary op, ValueId x) {
        ManagedValue amount;
        amount.type = function.values[x.value].type;
        amount.integer = type_bits(hir, amount.type) / 2;
        return binary(op, x, append(std::move(amount)));
    }

    ValueId pack(ValueId quotient, ValueId remainder) {
        const auto wide = pair_type(function.values[quotient.value].type);
        const auto q = append(make_cast(function, hir, wide, CastOperation::ZeroExtend, quotient));
        const auto r = append(make_cast(function, hir, wide, CastOperation::ZeroExtend, remainder));
        return binary(Binary::BitOr, q, shift(Binary::ShiftLeft, r));
    }

    void replace(ValueId id, ManagedValue v) {
        v.id = id;
        const auto& original = function.values[id.value];
        v.location = original.location;
        v.inline_site = original.inline_site;
        function.values[id.value] = std::move(v);
        sequence.push_back(id);
    }

    ValueId reinterpret(ValueId id, hir::TypeId type) {
        if (function.values[id.value].type == type) return id;
        return append(make_cast(function, hir, type, CastOperation::Reinterpret, id));
    }

    void call_bits(Site site, ManagedValue call, const hir::Function& callee) {
        for (std::size_t n = 0; n < call.operands.size(); ++n) {
            const auto type = callee.parameters[n].type;
            call.operands[n] = reinterpret(call.operands[n], type);
            call.call_arguments[n] = {call.operands[n], {}, type, false};
        }
        const auto type = call.type;
        call.type = callee.result_type;
        if (type == call.type) replace(site.value, std::move(call));
        else {
            const auto result = append(std::move(call));
            replace(site.value, make_cast(function, hir, type, CastOperation::Reinterpret, result));
        }
        auto& values = function.blocks[site.block.value].values;
        const auto pos = std::ranges::find(values, site.value);
        values.insert(values.erase(pos), sequence.begin(), sequence.end());
    }

    void call(Site site, ManagedValue call, bool remainder_slot) {
        auto q = site.value;
        auto r = *site.other;
        if (division_result(function.values[q.value]) == Remainder) std::swap(q, r);
        const auto type = call.type;
        if (!remainder_slot) {
            call.type = pair_type(type);
            const auto pair = append(std::move(call));
            const auto rest = shift(Binary::ShiftRightLogical, pair);
            replace(q, make_cast(function, hir, type, CastOperation::Truncate, pair));
            replace(r, make_cast(function, hir, type, CastOperation::Truncate, rest));
        } else {
            const auto pointer = hir.pointer_to(type);
            auto& slot = function.slots.emplace_back();
            slot.id = {static_cast<std::uint32_t>(function.slots.size() - 1)};
            slot.type = type;
            slot.location = location;
            slot.name = "$remainder";
            slot.address_taken = true;
            ManagedValue address;
            address.kind = ValueKind::SlotAddress;
            address.type = pointer;
            address.slot = slot.id;
            const auto out = append(std::move(address));
            call.operands.push_back(out);
            call.call_arguments.push_back({out, {}, pointer, false});
            replace(q, std::move(call));
            ManagedValue load;
            load.kind = ValueKind::PointerLoad;
            load.type = type;
            load.operands = {out};
            replace(r, std::move(load));
        }
        // Put both projections at the earlier operation, even when
        // the source computes the remainder first.
        auto& values = function.blocks[site.block.value].values;
        const auto pos = std::ranges::find(values, site.value);
        values.erase(std::find(pos + 1, values.end(), *site.other));
        values.insert(values.erase(pos), sequence.begin(), sequence.end());
    }
};

// A shared unsigned remainder normally calls the quotient and
// multiplies back. Let a dividend below the divisor skip both.
void short_remainder(ManagedFunction& body, hir::Module& hir) {
    body.blocks.resize(3);
    body.effects.resize(3);
    auto& head = body.blocks.front();
    auto& less = body.blocks[1];
    auto& more = body.blocks[2];
    for (const auto i : {1U, 2U}) {
        auto& next = body.blocks[i];
        next.id = {i};
        next.location = body.location;
        next.predecessors.push_back(head.id);
        auto& effect = body.effects[i];
        next.effect = effect.id = {i};
        effect.location = body.location;
        effect.kind = EffectKind::Phi;
        effect.incoming.push_back({head.id, head.effect});
    }
    more.values.assign(head.values.begin() + std::ssize(body.parameters), head.values.end());
    more.terminator = std::move(head.terminator);
    head.values.resize(body.parameters.size());
    RoutineBuilder builder{body, hir, head.values, body.location};
    ManagedValue cmp;
    cmp.kind = ValueKind::Binary;
    cmp.binary = Binary::UnsignedLess;
    cmp.type = *hir.builtin(BuiltinType::Bool);
    cmp.operands = body.parameters;
    head.terminator = {TerminatorKind::ConditionalBranch, body.location, builder.append(std::move(cmp)),
                       {less.id, more.id}, head.effect};
    less.terminator = {TerminatorKind::Return, body.location, body.parameters[0], {}, less.effect};
}

hir::FunctionId make_routine(ManagedModule& module, hir::Module& hir, Site site,
                             std::unordered_set<std::string>& symbols, std::string_view section,
                             std::uint32_t section_group, const Subtarget* processor, bool remainder_slot,
                             std::optional<hir::TypeId> pack = {}, bool word_divisor = false,
                             std::optional<hir::FunctionId> quotient = {}, bool integer_quad = false) {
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
    std::string stem = "__cross_" + (pack ? "pack" : site.other ? "divmod" : name(original)) + "_" + type_name(hir, input);
    if (input != original.type) stem += "_" + type_name(hir, original.type);
    for (auto& ch : stem)
        if (!(ch >= 'a' && ch <= 'z') && !(ch >= '0' && ch <= '9')) ch = '_';
    // The local-name pass has already run. Named groups sharing an
    // object are separate ABI and placement domains.
    if (section_group) stem += ".g" + std::to_string(section_group);
    entity.link_symbol = stem;
    for (unsigned n = 1; !symbols.insert(entity.link_symbol).second; ++n)
        entity.link_symbol = stem + "_" + std::to_string(n);
    entity.source_name = entity.link_symbol;
    entity.linkage = Linkage::Static;
    entity.abi = hir.default_abi;
    entity.abi_contract = hir::AbiContract::Dynamic;
    const auto transport = [&](hir::TypeId type) {
        return integer_quad && type == hir.builtin(BuiltinType::F128)
            ? *hir.builtin(BuiltinType::U128) : type;
    };
    entity.result_type = transport(pack.value_or(original.type));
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
    body.result_type = entity.result_type;
    auto& entry = body.effects.emplace_back();
    entry.id = {0};
    entry.location = original.location;
    auto& block = body.blocks.emplace_back();
    block.id = body.entry;
    block.effect = entry.id;
    block.location = original.location;
    const auto parameter_value = [&](hir::TypeId type) {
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
    };
    if (pack) {
        parameter_value(*pack);
        parameter_value(*hir.builtin(BuiltinType::U32));
    } else {
        for (const auto operand : original.operands) parameter_value(transport(caller.values[operand.value].type));
        if (remainder_slot) parameter_value(hir.pointer_to(original.type));
        RoutineBuilder builder{body, hir, block.values, original.location};
        ManagedValue operation = original;
        operation.inline_site.reset();
        operation.operands = body.parameters;
        if (remainder_slot) operation.operands.pop_back();
        if (integer_quad) {
            for (std::size_t n = 0; n < operation.operands.size(); ++n)
                operation.operands[n] = builder.reinterpret(body.parameters[n],
                    caller.values[original.operands[n].value].type);
        }
        if (quotient) {
            operation = {};
            operation.kind = ValueKind::Call;
            operation.callee = *quotient;
            operation.type = original.type;
            operation.operands = body.parameters;
            for (const auto arg : body.parameters)
                operation.call_arguments.push_back({arg, {}, body.values[arg.value].type, false});
        } else if (word_divisor) {
            const auto narrow = builder.append(make_cast(body, hir, *hir.builtin(BuiltinType::I32),
                                                        CastOperation::Truncate, body.parameters[1]));
            operation.operands[1] = builder.append(make_cast(body, hir, original.type,
                                                            CastOperation::SignExtend, narrow));
        }
        const auto divisor = site.other ? operation.operands[1] : ValueId{};
        const bool sign = original.binary == Binary::SignedDivide || original.binary == Binary::SignedRemainder;
        if (site.other) operation.binary = sign ? Binary::SignedDivide : Binary::UnsignedDivide;
        auto result = builder.append(std::move(operation));
        if (integer_quad) result = builder.reinterpret(result, entity.result_type);
        if (quotient) {
            const auto product = builder.binary(Binary::Multiply, result, body.parameters[1]);
            result = builder.binary(Binary::Subtract, body.parameters[0], product);
        }
        if (site.other) {
            const auto rem = sign ? Binary::SignedRemainder : Binary::UnsignedRemainder;
            const auto rest = builder.binary(rem, body.parameters[0], divisor);
            if (!remainder_slot) {
                result = builder.pack(result, rest);
                entity.result_type = body.result_type = body.values[result.value].type;
            } else {
                ManagedValue store;
                store.kind = ValueKind::PointerStore;
                store.type = *hir.builtin(BuiltinType::Void);
                store.operands = {body.parameters.back(), rest};
                builder.append(std::move(store));
                entity.effects->writes.arguments = true;
            }
        }
        block.terminator.kind = TerminatorKind::Return;
        block.terminator.location = original.location;
        block.terminator.value = result;
        block.terminator.effect = entry.id;
        if (quotient && !sign) short_remainder(body, hir);
        if (site.other || quotient) chain_effects(body);
    }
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
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    // Number processors in encounter order. Pointer order must never
    // determine the order or the names of the emitted local symbols.
    std::vector<const Subtarget*> processors;
    std::map<const Subtarget*, std::size_t> routines;
    const auto routine_processor = [&](const Subtarget& cpu) -> std::optional<std::size_t> {
        if (const auto found = routines.find(&cpu); found != routines.end()) return found->second;
        const auto* processor = &cpu;
        // Another instruction set may be faster, but it is not smaller.
        if (const auto adjust = cpu.target().shared_operation_features; !size && adjust && module.function_targets) {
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
        // Count only a modeled software loop. A target with no cost
        // information need not implement division in software.
        unsigned word_divide = 0;
        if (size && !cpu.integer_operation_instructions(CostedIntegerOperation::Divide, {word, false, {}, true}))
            word_divide = cpu.integer_operation_instructions(CostedIntegerOperation::Divide, {word, false}).value_or(0);
        const auto words = [&](hir::TypeId type) { return (type_bits(hir, type) + word - 1) / word; };
        const auto operand_registers = cpu.target().cost_model.integer_operand_registers;
        const bool limited = operand_registers && operand_registers(cpu);
        // Inlining can leave an invariant divisor behind a cycle of
        // loop phis. Expose the incoming constant before counting uses.
        if (word_divide && options.tree_copy_prop && options.tree_ccp &&
            std::ranges::any_of(function.values, [&](const auto& v) {
                if (!division_result(v) || hir::is_floating(hir, v.type) || type_bits(hir, v.type) != word)
                    return false;
                const auto& rhs = function.values[v.operands[1].value];
                return rhs.kind == ValueKind::Phi || (rhs.kind == ValueKind::Cast &&
                    function.values[rhs.operands.front().value].kind == ValueKind::Phi);
            }))
            propagate_trivial_copies(function, hir);
        // Fold before a shared call hides constant inputs. In particular,
        // an expression such as 1 << k can turn a wide remainder into a mask.
        if (options.tree_ccp && std::ranges::any_of(function.values, [&](const auto& v) {
                return software_float_instructions(function, hir, cpu, v) != 0 ||
                    (division_result(v) && hir.type(v.type).kind == hir::Type::Kind::Builtin &&
                     !hir::is_floating(hir, v.type) && (type_bits(hir, v.type) > word || word_divide) &&
                     function.values[v.operands[1].value].kind != ValueKind::ConstantInteger);
            }))
            (void)fold_constants(function, hir, options.floating_environment, cpu.nan_encoding());
        std::optional<std::size_t> processor;
        std::optional<FieldRegisterRoom> room;
        const auto free_words = [&](ValueId id) {
            if (!room) room = field_register_room(function, hir, cpu, options);
            return room->free.empty() ? ~0U : room->free[id.value][0];
        };
        std::vector<std::uint64_t> visits;
        for (const auto& block : function.blocks) {
            DivisionResults results;
            for (const auto id : block.values) {
                const auto& v = function.values[id.value];
                Site site{i, id, {}, block.id};
                const auto cost = instructions(v, function, hir, cpu, speed, block, results, site, word_divide);
                if (!cost || v.effect_output ||
                    traps_where_speculated(v, function, hir, options.floating_environment)) continue;
                Operation op{v.kind, v.kind == ValueKind::Binary ? v.binary : Binary::Add,
                             v.kind == ValueKind::Intrinsic ? v.intrinsic : IntrinsicOperation::Expect,
                             v.kind == ValueKind::Cast ? v.cast : CastOperation::Reinterpret, v.type.value, {}};
                if (site.other) {
                    const auto& other = function.values[site.other->value];
                    if (!options.tree_fre || options.optimize_for == OptimizationGoal::Debug ||
                        traps_where_speculated(other, function, hir, options.floating_environment)) continue;
                    op.both = true;
                    if (division_result(v) == Remainder) op.binary = other.binary;
                }
                unsigned traffic = 2 + words(v.type);
                bool constant = true;
                for (const auto operand : v.operands) {
                    const auto& arg = function.values[operand.value];
                    op.arguments.push_back(arg.type.value);
                    traffic += words(arg.type);
                    constant &= arg.kind == ValueKind::ConstantInteger || arg.kind == ValueKind::ConstantFloating;
                }
                const bool word_loop = word_divide && division_result(v) && !hir::is_floating(hir, v.type) &&
                                       type_bits(hir, v.type) == word;
                if (constant || cost <= (word_loop ? traffic : 2 * traffic)) continue;
                if (speed) {
                    if (visits.empty()) visits = block_frequencies(module, function, hir, branch_certain);
                    const auto frequency = visits[block.id.value];
                    if (frequency > branch_certain && cost <= 5 * traffic) continue;
                    // Only a fraction of an IEEE expansion executes for
                    // normal inputs. On common paths charge moves against
                    // that fraction. With a restricted operand bank the
                    // call also saves staging and spills inside the body.
                    const auto input = function.values[v.operands.front().value].type;
                    const bool single = type_bits(hir, v.type) == 32 && hir::is_floating(hir, v.type);
                    // Preserve the cast for an exact scaled product. With a
                    // narrow register bank prefer the larger bank of the
                    // out-of-line routine. For general conversions share if
                    // the live set leaves too few words to stage the work.
                    const bool hot = frequency >= branch_certain / 2;
                    if (hot && !limited && single &&
                        ((integer_conversion(v) && type_bits(hir, input) <= 8) || scaled_product(function, hir, v)))
                        continue;
                    const bool crowded = hot && !limited && single && integer_conversion(v) && free_words(id) < traffic;
                    const bool fast = crowded || (v.kind == ValueKind::Binary &&
                        (v.binary == Binary::Add || v.binary == Binary::Subtract || v.binary == Binary::Multiply ||
                         (is_comparison(v.binary) && words(input) > 1))) ||
                        (v.kind == ValueKind::Cast && hir::is_floating(hir, input) && hir::is_floating(hir, v.type));
                    if (!limited && !fast && hot && cost <= 24 * traffic &&
                        (hir::is_floating(hir, v.type) ||
                         hir::is_floating(hir, input))) continue;
                }
                if (!processor) {
                    processor = routine_processor(cpu);
                    if (!processor) return;
                }
                op.processor = *processor;
                uses[std::move(op)].push_back(site);
            }
        }
    }
    if (uses.empty()) return;
    std::unordered_set<std::string> symbols;
    for (const auto& f : hir.functions) symbols.insert(f.link_symbol);
    for (const auto& o : hir.objects) symbols.insert(o.link_symbol);
    for (const auto& label : hir.labels) symbols.insert(label.link_symbol);
    std::vector<bool> changed(module.functions.size());
    std::map<std::pair<std::size_t, std::uint32_t>, SharedArithmetic> arithmetic;
    std::map<Operation, hir::FunctionId> quotients;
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
        // The native four-word software format can also travel as
        // one pointer to the whole object, in either direction.
        const auto indirect_float = [&](const auto& assignment) {
            const auto expansion = target.target().software_float_expansion;
            return assignment.indirect && assignment.value.mode.kind == ScalarKind::Floating &&
                   assignment.value.mode.bits == 128 &&
                   assignment.pieces.size() == 1 && assignment.pieces.front().indirect_value_bits == 128 &&
                   target.selected_integer_bits() == 32 && expansion && software_float_width(expansion(target, true), 128);
        };
        // A catch-all stack rule can accept a wide scalar without
        // splitting it into pieces the selector can load.
        const auto unsupported = [&](const ArgumentAssignment& argument) {
            if (argument.indirect) return !indirect_float(argument);
            return std::ranges::any_of(argument.pieces, [&](const ValuePiece& piece) {
                return piece.location.kind == LocationKind::Stack && piece.value_bits > target.selected_integer_bits();
            });
        };
        const auto supported = [&](std::uint32_t output) {
            const auto result = value(output);
            const auto layout = classify_signature(abi, arguments, {&result, 1}, target.enabled_features());
            if (!layout) return false;
            const auto& out = layout.layout.results.front();
            return (!out.indirect || indirect_float(out)) &&
                   std::ranges::none_of(layout.layout.call.arguments, unsupported);
        };
        // Pack both results when a double-width integer travels
        // directly. Otherwise return the remainder through a slot.
        const auto width = type_bits(hir, {op.result});
        const bool packed = op.both && (width == 32 || width == 64) &&
                            supported(hir.builtin(width == 32 ? BuiltinType::U64 : BuiltinType::U128)->value);
        const bool remainder_slot = op.both && !packed;
        if (remainder_slot) arguments.push_back(value(hir.pointer_to({op.result}).value));
        bool integer_quad = false;
        if (!packed && !supported(op.result)) {
            // A software format can have local arithmetic but no ABI
            // channel. Try transporting its bits in an integer pair.
            if (target.integer_register_bits() != 64 || op.both) continue;
            const auto quad = hir.builtin(BuiltinType::F128)->value;
            const auto bits = hir.builtin(BuiltinType::U128)->value;
            if (op.result != quad && std::ranges::find(op.arguments, quad) == op.arguments.end()) continue;
            for (std::size_t n = 0; n < arguments.size(); ++n)
                if (op.arguments[n] == quad) arguments[n] = value(bits);
            if (!supported(op.result == quad ? bits : op.result)) continue;
            integer_quad = true;
        }
        const auto* processor = processors[op.processor];
        // Preserve the bound on a signed divisor across a shared
        // call. Inlining may have replaced some of the extensions
        // with constants, which must satisfy the same bound.
        const bool word_divisor = op.kind == ValueKind::Binary &&
            (op.binary == Binary::SignedDivide || op.binary == Binary::SignedRemainder) &&
            hir.builtin(BuiltinType::I64)->value == op.result && use_word_reciprocal(*processor, options) &&
            std::ranges::all_of(sites, [&](const Site& site) {
                const auto& values = module.functions[site.function].values;
                const auto& b = values[values[site.value.value].operands[1].value];
                if (b.kind == ValueKind::ConstantInteger)
                    return b.integer + 0x80000000ULL <= 0xffffffffULL;
                return b.kind == ValueKind::Cast && b.cast == CastOperation::SignExtend &&
                       type_bits(hir, values[b.operands[0].value].type) <= 32;
            });
        // A private quotient already contains the reciprocal and both
        // digit paths. Recover a separate remainder with a low product.
        // The map visits divisions before remainders. Only register
        // unrestricted quotients since the callers need not coincide.
        const bool reciprocal = !op.both && op.kind == ValueKind::Binary &&
            !hir::is_floating(hir, {op.result}) && type_bits(hir, {op.result}) == 64 &&
            use_word_reciprocal(*processor, options);
        std::optional<hir::FunctionId> quotient;
        if (reciprocal && (op.binary == Binary::SignedRemainder || op.binary == Binary::UnsignedRemainder)) {
            auto key = op;
            key.binary = op.binary == Binary::SignedRemainder ? Binary::SignedDivide : Binary::UnsignedDivide;
            if (const auto q = quotients.find(key); q != quotients.end()) quotient = q->second;
        }
        const auto callee = make_routine(module, hir, sites.front(), symbols, section,
                                         options.section_group, processor == &target ? nullptr : processor,
                                         remainder_slot, {}, word_divisor, quotient, integer_quad);
        if (reciprocal && !word_divisor && (op.binary == Binary::SignedDivide || op.binary == Binary::UnsignedDivide))
            quotients.emplace(op, callee);
        if ((options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize) &&
            op.kind == ValueKind::Binary && hir::is_floating(hir, {op.result}) &&
            type_bits(hir, {op.result}) <= 64 && prefer_small_arithmetic(*processor)) {
            auto& group = arithmetic[{op.processor, op.result}];
            const auto index = module.functions.size() - 1;
            switch (op.binary) {
            case Binary::Add: group.add = index; break;
            case Binary::Subtract: group.subtract = index; break;
            case Binary::Multiply: group.multiply = index; break;
            case Binary::SignedDivide: case Binary::UnsignedDivide: group.divide = index; break;
            default: break;
            }
        }
        if (options.optimize_for == OptimizationGoal::MinimumSize && op.kind == ValueKind::Cast &&
            (op.cast == CastOperation::FloatExtend || op.cast == CastOperation::FloatTruncate) &&
            prefer_small_arithmetic(*processor)) {
            const auto single = hir.builtin(BuiltinType::F32)->value;
            const auto twice = hir.builtin(BuiltinType::F64)->value;
            if (op.result == twice && op.arguments.front() == single)
                arithmetic[{op.processor, single}].widen = callee;
            if (op.result == single && op.arguments.front() == twice)
                arithmetic[{op.processor, single}].narrow = callee;
        }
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
            if (site.other || integer_quad) {
                std::vector<ValueId> sequence;
                RoutineBuilder builder{function, hir, sequence, call.location};
                if (integer_quad) builder.call_bits(site, std::move(call), hir.function(callee));
                else builder.call(site, std::move(call), remainder_slot);
            } else {
                v = std::move(call);
            }
            changed[site.function] = true;
        }
    }
    for (auto& [key, group] : arithmetic) {
        const auto* cpu = processors[key.first];
        // A binary32 quotient needs no second division loop if both
        // conversions and the binary64 division are present. Reserve
        // the extra calls for minimum size and canonical NaNs.
        if (group.divide && group.widen && group.narrow) {
            const auto wide = arithmetic.find({key.first, hir.builtin(BuiltinType::F64)->value});
            const auto policy = cpu->nan_encoding().propagation;
            if (wide != arithmetic.end() && wide->second.divide &&
                policy[static_cast<unsigned>(floating::Format::Binary32)] == floating::NanPropagation::Default &&
                policy[static_cast<unsigned>(floating::Format::Binary64)] == floating::NanPropagation::Default) {
                // Binary32 significands have at most 24 bits. A quotient
                // off a rounding midpoint differs by at least one unit in
                // a product with at most 49 bits, so 53 bits suffice.
                auto& routine = module.functions[*group.divide];
                auto& entry = routine.blocks.front();
                entry.values.pop_back();
                routine.values.pop_back();
                RoutineBuilder builder{routine, hir, entry.values, routine.location};
                const auto call = [&](hir::FunctionId id, std::initializer_list<ValueId> args) {
                    ManagedValue node;
                    node.kind = ValueKind::Call;
                    node.callee = id;
                    node.type = hir.function(id).result_type;
                    for (const auto arg : args) {
                        node.operands.push_back(arg);
                        node.call_arguments.push_back({arg, {}, routine.values[arg.value].type, false});
                    }
                    return builder.append(std::move(node));
                };
                const auto x = call(*group.widen, {routine.parameters[0]});
                const auto y = call(*group.widen, {routine.parameters[1]});
                const auto q = call(module.functions[*wide->second.divide].source, {x, y});
                entry.terminator.value = call(*group.narrow, {q});
                chain_effects(routine);
                group.divide.reset();
            }
        }
        if (group.multiply && group.divide) {
            const auto& product = module.functions[*group.multiply];
            const auto input = product.blocks.front().values.back();
            const auto type = type_bits(hir, product.result_type) == 32 ? BuiltinType::U32 : BuiltinType::U64;
            group.pack = module.functions.size();
            make_routine(module, hir, {*group.multiply, input}, symbols, section, options.section_group,
                         cpu == &target ? nullptr : cpu, false, *hir.builtin(type));
        }
        combine_arithmetic(module, hir, group, *cpu, options, diagnostics);
    }
    hir.index_names();
    for (std::size_t i = 0; i < changed.size(); ++i)
        if (changed[i]) chain_effects(module.functions[i]);
}

} // namespace cross::mir
