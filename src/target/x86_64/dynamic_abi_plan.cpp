// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/dynamic_abi_plan.hpp"

#include "backend/native/function_jobs.hpp"
#include "backend/native/private_registers.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_analysis.hpp"
#include "model/model.hpp"
#include "target/subtarget.hpp"
#include "target/x86_64/features.hpp"

#include <algorithm>
#include <limits>
#include <numeric>
#include <span>

namespace cross::x86_64 {
namespace {

PreservedRegisterRanges register_preservation(
    const std::vector<std::string>& clobbers,
    const std::vector<std::string>& views, unsigned integer_bits) {
    PreservedRegisterRanges ranges{};
    for (const auto& view : register_views()) {
        auto& range = ranges[view.storage_id];
        const bool frame = view.storage_name == "rsp" || view.storage_name == "rbp";
        range.end = std::max(range.end,
            view.register_class == RegisterClass::integer && !frame
                ? integer_bits : unsigned(view.bits));
    }
    for (const auto& name : clobbers) {
        if (const auto* view = find_register_view(name))
            ranges[view->storage_id] = {};
    }
    for (const auto& name : views) {
        const auto* view = find_register_view(name);
        ranges[view->storage_id] = {
            view->bit_offset, unsigned(view->bit_offset) + view->bits};
    }
    return ranges;
}

void clobber_ranges(PreservedRegisterRanges& ranges,
                    const std::vector<std::string>& names) {
    for (const auto& name : names) {
        if (const auto* view = find_register_view(name))
            ranges[view->storage_id] = {};
    }
}

std::size_t align_up(std::size_t value, std::size_t alignment) {
    return (value + alignment - 1U) & ~(alignment - 1U);
}

std::optional<ScalarMode> scalar_mode(const hir::Module& module,
                                      hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Pointer) {
        if (model_address_space(type.address_space))
            return ScalarMode::integer(static_cast<std::uint16_t>(hir::pointer_bits(module, type.address_space)));
        return ScalarMode::pointer();
    }
    if (type.kind != hir::Type::Kind::Builtin) return std::nullopt;
    switch (type.builtin) {
    case BuiltinType::Bool:
    case BuiltinType::I8:
    case BuiltinType::U8:
        return ScalarMode::integer(8);
    case BuiltinType::I16:
    case BuiltinType::U16:
        return ScalarMode::integer(16);
    case BuiltinType::I32:
    case BuiltinType::U32:
        return ScalarMode::integer(32);
    case BuiltinType::I64:
    case BuiltinType::U64:
    case BuiltinType::Iptr:
    case BuiltinType::Uptr:
    case BuiltinType::Label:
        return ScalarMode::integer(64);
    case BuiltinType::I128:
    case BuiltinType::U128:
        return ScalarMode::integer(128);
    case BuiltinType::F32:
        return ScalarMode::floating(32);
    case BuiltinType::F64:
    case BuiltinType::Fptr:
        return ScalarMode::floating(64);
    case BuiltinType::Void:
        return ScalarMode::zero();
    case BuiltinType::F80:
    case BuiltinType::F128:
        return std::nullopt;
    }
    return std::nullopt;
}

std::uint16_t carrier_bits(std::uint16_t bits) {
    return bits <= 8 ? 8 : bits <= 16 ? 16 : bits <= 32 ? 32 : 64;
}

std::optional<std::size_t> returned_parameter(
    const mir::ManagedFunction& function) {
    std::optional<std::size_t> result;
    bool saw_return = false;
    for (const auto& block : function.blocks) {
        if (block.terminator.kind != mir::TerminatorKind::Return ||
            !block.terminator.value) {
            continue;
        }
        saw_return = true;
        const auto& value =
            function.values[block.terminator.value->value];
        if (value.kind != mir::ValueKind::Parameter) return std::nullopt;
        const auto index = static_cast<std::size_t>(value.parameter_index);
        if (result && *result != index) return std::nullopt;
        result = index;
    }
    return saw_return ? result : std::nullopt;
}

bool has_precise_straight_line_scalar_clobbers(
    const hir::Module& module, const mir::ManagedFunction& managed,
    const hir::Function& function) {
    // Keep this proof deliberately smaller than the native selector.  The
    // admitted operations use only their allocated integer destination plus
    // the allocator's RAX/RCX fallback; R8-R10 are the remaining writable
    // colors. Direct dynamic calls contribute their exact argument-placement
    // and transitive callee effects in the whole-module pass below. Any
    // operation whose emitter has a less explicit fixed-register contract
    // retains the conservative dynamic-ABI set.
    if (managed.blocks.size() != 1 ||
        managed.blocks.front().terminator.kind !=
            mir::TerminatorKind::Return) {
        return false;
    }
    const auto simple_integer = [&](hir::TypeId type, bool allow_void) {
        const auto mode = scalar_mode(module, type);
        return mode &&
            ((allow_void && mode->bits == 0) ||
             (mode->kind == ScalarKind::Integer && mode->bits != 0 &&
              mode->bits <= 64));
    };
    if (!simple_integer(function.result_type, true) ||
        !std::all_of(
            function.parameters.begin(), function.parameters.end(),
            [&](const hir::Parameter& parameter) {
                return parameter.mode == ParameterMode::In &&
                       simple_integer(parameter.type, false);
            })) {
        return false;
    }

    for (const auto id : managed.blocks.front().values) {
        const auto& value = managed.values[id.value];
        const bool metadata_only =
            value.kind == mir::ValueKind::LifetimeStart ||
            value.kind == mir::ValueKind::LifetimeEnd;
        if (!simple_integer(
                value.type,
                value.kind == mir::ValueKind::Call || metadata_only)) {
            return false;
        }
        switch (value.kind) {
        case mir::ValueKind::Parameter:
        case mir::ValueKind::ConstantInteger:
        case mir::ValueKind::Unary:
        case mir::ValueKind::Select:
        case mir::ValueKind::LifetimeStart:
        case mir::ValueKind::LifetimeEnd:
            break;
        case mir::ValueKind::Binary:
            switch (value.binary) {
            case mir::BinaryOperation::Add:
            case mir::BinaryOperation::Subtract:
            case mir::BinaryOperation::Multiply:
            case mir::BinaryOperation::BitAnd:
            case mir::BinaryOperation::BitOr:
            case mir::BinaryOperation::BitXor:
            case mir::BinaryOperation::ShiftLeft:
            case mir::BinaryOperation::ShiftRightArithmetic:
            case mir::BinaryOperation::ShiftRightLogical:
            case mir::BinaryOperation::RotateLeft:
            case mir::BinaryOperation::RotateRight:
            case mir::BinaryOperation::Equal:
            case mir::BinaryOperation::NotEqual:
            case mir::BinaryOperation::SignedLess:
            case mir::BinaryOperation::SignedLessEqual:
            case mir::BinaryOperation::SignedGreater:
            case mir::BinaryOperation::SignedGreaterEqual:
            case mir::BinaryOperation::UnsignedLess:
            case mir::BinaryOperation::UnsignedLessEqual:
            case mir::BinaryOperation::UnsignedGreater:
            case mir::BinaryOperation::UnsignedGreaterEqual:
                break;
            case mir::BinaryOperation::SignedDivide:
            case mir::BinaryOperation::UnsignedDivide:
            case mir::BinaryOperation::SignedRemainder:
            case mir::BinaryOperation::UnsignedRemainder:
            case mir::BinaryOperation::UnsignedMultiplyHigh:
            case mir::BinaryOperation::SignedMultiplyHigh:
                return false;
            }
            break;
        case mir::ValueKind::Cast:
            if (value.cast != mir::CastOperation::SignExtend &&
                value.cast != mir::CastOperation::ZeroExtend &&
                value.cast != mir::CastOperation::Truncate &&
                value.cast != mir::CastOperation::Reinterpret) {
                return false;
            }
            break;
        case mir::ValueKind::Intrinsic:
            if (value.intrinsic != mir::IntrinsicOperation::Expect &&
                value.intrinsic != mir::IntrinsicOperation::MachineNop &&
                !mir::bit_intrinsic_operation(value.intrinsic)) {
                return false;
            }
            break;
        case mir::ValueKind::Call: {
            if (!value.callee) return false;
            const auto& callee = module.function(*value.callee);
            if (callee.abi_contract != hir::AbiContract::Dynamic ||
                callee.ownership != hir::BodyOwnership::ManagedMir ||
                value.call_arguments.size() != callee.parameters.size() ||
                value.call_arguments.size() > 7) {
                return false;
            }
            for (std::size_t index = 0;
                 index < value.call_arguments.size(); ++index) {
                const auto& argument = value.call_arguments[index];
                if (!argument.value || argument.cell ||
                    callee.parameters[index].mode != ParameterMode::In ||
                    !simple_integer(argument.type, false)) {
                    return false;
                }
            }
            break;
        }
        default:
            return false;
        }
    }
    return true;
}

std::vector<std::size_t> allocation_order(
    const mir::ManagedFunction& function, std::size_t parameter_count,
    std::optional<std::size_t> return_affinity) {
    const auto never = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> first_use(parameter_count, never);
    std::vector<std::optional<std::size_t>> parameter_for_value(
        function.values.size());
    for (const auto parameter : function.parameters) {
        const auto index = function.values[parameter.value].parameter_index;
        if (index < parameter_count) {
            parameter_for_value[parameter.value] =
                static_cast<std::size_t>(index);
        }
    }
    std::size_t order = 0;
    const auto observe = [&](mir::ValueId id, std::size_t at) {
        if (id.value < parameter_for_value.size() &&
            parameter_for_value[id.value]) {
            auto& use = first_use[*parameter_for_value[id.value]];
            use = std::min(use, at);
        }
    };
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            for (const auto operand : value.operands) observe(operand, order);
            for (const auto& argument : value.call_arguments) {
                if (argument.value) observe(*argument.value, order);
            }
            ++order;
        }
        if (block.terminator.value) {
            observe(*block.terminator.value, order);
        }
        ++order;
    }

    std::vector<std::size_t> result(parameter_count);
    std::iota(result.begin(), result.end(), 0);
    std::stable_sort(
        result.begin(), result.end(),
        [&](std::size_t left, std::size_t right) {
            if (return_affinity) {
                if (left == *return_affinity) return true;
                if (right == *return_affinity) return false;
            }
            return first_use[left] < first_use[right];
        });
    return result;
}

// `registered` tells which registers the function's own ABI lets it change.
bool build_plan(const hir::Module& module,
                const mir::ManagedFunction& managed,
                const hir::Function& function,
                const Subtarget& subtarget,
                const CompilerOptions& options,
                const PreservedRegisterRanges& registered,
                DynamicAbiPlan& plan,
                std::span<const std::string_view> extra = {}) {
    // At speed, RDI and RSI keep the values of callers across private calls.
    // For size the first arguments take registers without a REX prefix. The
    // first one, often the same object from call to call, takes a register
    // that no result overwrites.
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    std::vector<std::string_view> results{
        "rax", "r11", "r10", "r9", "r8", "rcx", "rdx"};
    auto gprs = results;
    if (size) {
        gprs = {"rdi", "rax", "rcx", "rsi", "rdx", "r8", "r9", "r10", "r11"};
        std::erase_if(gprs, [&](std::string_view name) {
            const auto& range = registered[find_register_view(name)->storage_id];
            return (name == "rdi" || name == "rsi") && range.begin != range.end;
        });
    }
    for (const auto name : extra)
        if (std::ranges::find(gprs, name) == gprs.end()) gprs.push_back(name);
    std::vector<std::string_view> simd{
        "xmm0", "xmm5", "xmm4", "xmm3", "xmm2", "xmm1"};
    // Private endpoints are automatic assignments, including results.
    if (const auto* abi = model_registry().find_abi(function.abi)) {
        const auto unavailable = [&](std::string_view candidate_name) {
            if (register_reserved(subtarget.target(), options, *abi, candidate_name)) return true;
            const auto* candidate = find_register_view(candidate_name);
            return std::any_of(abi->call_preserved_views.begin(),
                               abi->call_preserved_views.end(),
                               [&](const std::string& name) {
                const auto* view = find_register_view(name);
                return view && shares_register_storage(*candidate, *view);
            });
        };
        std::erase_if(gprs, unavailable);
        std::erase_if(results, unavailable);
        std::erase_if(simd, unavailable);
    }

    std::vector<std::optional<ScalarMode>> modes;
    modes.reserve(function.parameters.size());
    for (const auto& parameter : function.parameters) {
        auto mode = scalar_mode(module, parameter.type);
        if (!mode) return false;
        modes.push_back(mode);
    }
    const auto result_mode = scalar_mode(module, function.result_type);
    if (!result_mode) return false;

    plan.function = function.id;
    plan.call.arguments.resize(function.parameters.size());
    const auto affinity = returned_parameter(managed);
    auto order =
        allocation_order(managed, function.parameters.size(), affinity);
    if (size) std::ranges::sort(order);
    std::size_t next_gpr = 0;
    std::size_t next_simd = 0;
    std::size_t stack_offset = 0;

    for (const auto index : order) {
        const auto& parameter = function.parameters[index];
        const bool by_reference = parameter.mode != ParameterMode::In;
        const auto logical = *modes[index];
        const auto transported =
            by_reference ? ScalarMode::pointer() : logical;
        const auto pieces =
            transported.kind == ScalarKind::Floating
                ? 1U
                : static_cast<unsigned>((transported.bits + 63U) / 64U);
        auto& assignment = plan.call.arguments[index];
        assignment.argument_index = index;
        assignment.value =
            AbiValue{logical, by_reference ? ValueTransport::ByReference
                                           : ValueTransport::Direct};
        const bool use_simd =
            !by_reference && logical.kind == ScalarKind::Floating;
        const bool has_registers =
            use_simd ? next_simd + pieces <= simd.size()
                     : next_gpr + pieces <= gprs.size();
        if (has_registers) {
            for (unsigned piece = 0; piece < pieces; ++piece) {
                const auto bits = static_cast<std::uint16_t>(
                    std::min<unsigned>(
                        64U, transported.bits - piece * 64U));
                assignment.pieces.push_back(
                    {{LocationKind::Register,
                      std::string(use_simd ? simd[next_simd++]
                                           : gprs[next_gpr++]),
                      0},
                     static_cast<std::uint16_t>(piece * 64U), bits,
                     carrier_bits(bits)});
            }
        } else {
            const auto bytes =
                std::max<std::size_t>(1, (transported.bits + 7U) / 8U);
            const auto alignment = std::min<std::size_t>(8, bytes);
            stack_offset = align_up(stack_offset, alignment);
            assignment.stack_size = align_up(bytes, 8);
            assignment.stack_alignment = alignment;
            for (unsigned piece = 0; piece < pieces; ++piece) {
                const auto bits = static_cast<std::uint16_t>(
                    std::min<unsigned>(
                        64U, transported.bits - piece * 64U));
                assignment.pieces.push_back(
                    {{LocationKind::Stack, {},
                      stack_offset + piece * 8U},
                     static_cast<std::uint16_t>(piece * 64U), bits,
                     carrier_bits(bits)});
            }
            stack_offset += assignment.stack_size;
        }
    }
    plan.call.used_stack_size = stack_offset;
    plan.call.outgoing_area_alignment = 16;
    plan.call.outgoing_area_size =
        stack_offset == 0 ? 0 : align_up(stack_offset, 16);

    if (!is_void(module, function.result_type)) {
        ReturnAssignment result;
        result.value = AbiValue{*result_mode};
        result.mode = *result_mode;
        bool reused = false;
        if (affinity && *affinity < plan.call.arguments.size() &&
            function.parameters[*affinity].mode == ParameterMode::In) {
            const auto& argument = plan.call.arguments[*affinity];
            if (argument.value.mode.kind == result.mode.kind &&
                argument.value.mode.bits == result.mode.bits &&
                std::all_of(
                    argument.pieces.begin(), argument.pieces.end(),
                    [](const ValuePiece& piece) {
                        return piece.location.kind ==
                               LocationKind::Register;
                    })) {
                result.pieces = argument.pieces;
                reused = true;
            }
        }
        if (!reused) {
            const bool floating =
                result.mode.kind == ScalarKind::Floating;
            const auto count = floating
                                   ? 1U
                                   : static_cast<unsigned>(
                                         (result.mode.bits + 63U) / 64U);
            if (count > (floating ? simd.size() : results.size())) return false;
            for (unsigned piece = 0; piece < count; ++piece) {
                const auto bits = static_cast<std::uint16_t>(
                    std::min<unsigned>(
                        64U, result.mode.bits - piece * 64U));
                const auto reg =
                    floating
                        ? std::string(simd[piece])
                        : std::string(results[piece]);
                result.pieces.push_back(
                    {{LocationKind::Register, reg, 0},
                     static_cast<std::uint16_t>(piece * 64U), bits,
                     carrier_bits(bits)});
            }
        }
        plan.result = std::move(result);
    }

    const bool precise_straight_line =
        has_precise_straight_line_scalar_clobbers(
            module, managed, function);
    if (precise_straight_line) {
        plan.clobbers = {
            "rax", "rcx", "r8", "r9", "r10", "flags",
        };
        if (std::any_of(
                managed.blocks.front().values.begin(),
                managed.blocks.front().values.end(),
                [&](mir::ValueId id) {
                    return managed.values[id.value].kind ==
                           mir::ValueKind::Call;
                })) {
            // Parallel integer argument cycles use XMM2 as a bit bucket.
            plan.clobbers.push_back("xmm2");
        }
    } else {
        // This is the complete conservative scratch set used by native
        // selection. More MIR families can move to the audited path above as
        // their fixed-register effects become explicit.
        plan.clobbers = {
            "rax", "rcx", "rdx", "r8", "r9", "r10", "r11",
            "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5",
            "flags",
        };
    }
    for (const auto& argument : plan.call.arguments)
        for (const auto& piece : argument.pieces)
            if (piece.location.kind == LocationKind::Register &&
                std::ranges::find(plan.clobbers, piece.location.reg) == plan.clobbers.end())
                plan.clobbers.push_back(piece.location.reg);
    return true;
}

// Compare the outgoing cells with the additional caller spills from
// placing arguments in otherwise free, ABI-volatile integer registers.
void place_overflow(const hir::Module& module, const mir::ManagedFunction& body,
                    const hir::Function& entity, const Subtarget& subtarget,
                    const CompilerOptions& options, const PreservedRegisterRanges& registered,
                    std::span<const mir::CallLiveness> calls, std::span<const mir::CallSite> sites,
                    DynamicAbiPlan& plan) {
    if (!plan.call.used_stack_size) return;
    const auto& abi = *model_registry().find_abi(entity.abi);
    auto occupied = fixed_contract_registers(plan, entity);
    for (const auto& slot : body.slots) {
        if (!slot.physical_location) continue;
        if (const auto* view = find_register_view(*slot.physical_location))
            occupied[view->storage_id] = true;
    }
    std::array<std::string_view, 2> extra;
    unsigned available = 0, count = 0;
    for (std::string_view name : {"rbx", "r12", "r13", "r14", "r15", "rdi", "rsi"}) {
        const auto unit = find_register_view(name)->storage_id;
        if (occupied[unit] || !plan.preserved_ranges[unit].contains({0, 64}) ||
            register_reserved(subtarget.target(), options, abi, name)) continue;
        ++available;
        if ((name == "rdi" || name == "rsi") && registered[unit].begin == registered[unit].end)
            extra[count++] = name;
    }
    unsigned peak = 0;
    for (const auto& call : calls) peak = std::max(peak, call.live);
    const auto price = [&](const CallLayout& layout, unsigned kept) {
        std::uint64_t pairs = 0;
        for (const auto& site : sites) {
            const auto spills = site.live - std::min(site.live, kept);
            pairs += site.frequency * (layout.used_stack_size / 8 + spills);
        }
        return pairs;
    };
    auto best = price(plan.call, available);
    for (unsigned n = 1; n <= count && peak <= available - n; ++n) {
        // Reuse the ordinary placement to keep multi-piece values whole.
        DynamicAbiPlan trial;
        if (!build_plan(module, body, entity, subtarget, options, registered, trial, std::span(extra).first(n)))
            continue;
        if (trial.call.used_stack_size >= plan.call.used_stack_size) continue;
        const auto cost = price(trial.call, available - n);
        if (cost > best || (cost == best &&
            trial.call.outgoing_area_size >= plan.call.outgoing_area_size)) continue;
        best = cost;
        plan.call = std::move(trial.call);
        plan.result = std::move(trial.result);
        for (unsigned i = 0; i < n; ++i)
            plan.preserved_ranges[find_register_view(extra[i])->storage_id] = {};
    }
}

bool simd_value(const hir::Module& module, const mir::ManagedValue& value) {
    const auto& type = module.type(value.type);
    return type.kind == hir::Type::Kind::Vector ||
           (type.kind == hir::Type::Kind::Builtin &&
            (type.builtin == BuiltinType::F32 || type.builtin == BuiltinType::F64 ||
             type.builtin == BuiltinType::Fptr));
}

// The most XMM registers that the values of a body take at one place.
// Instructions read its constants from memory.
unsigned simd_peak(const hir::Module& module, const mir::ManagedFunction& body) {
    const auto liveness = mir::block_liveness(body);
    unsigned peak = 0;
    for (const auto& block : body.blocks) {
        auto live = liveness.live_out[block.id.value];
        unsigned count = 0;
        const auto takes = [&](std::uint32_t id) {
            const auto& value = body.values[id];
            return value.kind != mir::ValueKind::ConstantFloating && simd_value(module, value);
        };
        const auto read = [&](mir::ValueId id) {
            if (live.insert(id.value).second && takes(id.value)) peak = std::max(peak, ++count);
        };
        for (const auto id : live) count += takes(id);
        peak = std::max(peak, count);
        if (block.terminator.value) read(*block.terminator.value);
        for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
            const auto& value = body.values[id->value];
            if (live.erase(id->value) && takes(id->value)) --count;
            if (value.kind != mir::ValueKind::Phi)
                for (const auto operand : value.operands) read(operand);
        }
    }
    return peak;
}

void weigh_private_calls(const mir::ManagedModule& managed, const hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options,
                         DynamicAbiPlans& plans) {
    constexpr std::array<std::string_view, 10> names{
        "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"};
    using Choice = native::PreservationChoice<names.size()>;
    const auto count = managed.functions.size();
    native::DirectCalls graph(count);
    for (std::size_t i = 0; i < count; ++i) graph.define(managed.functions[i].source.value, i);
    const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                           options.optimize_for == OptimizationGoal::MinimumSize;
    const auto [calls, sites] = mir::CallPressure(managed, module, graph.indices, size_goal);
    std::vector<bool> tail(count);
    for (std::size_t i = 0; i < count; ++i) {
        for (const auto& call : calls[i]) {
            if (call.callee) graph.call(i, call.callee->value);
            if (!managed.functions[i].values[call.call.value].must_tail) continue;
            tail[i] = true;
            if (call.callee && graph.indices.contains(call.callee->value))
                tail[graph.indices.at(call.callee->value)] = true;
        }
    }
    const auto recursive = graph.recursive();
    const auto aliases = mir::alias_targets(module);
    for (auto& plan : plans.mutable_entries()) {
        const auto id = graph.indices.at(plan.function.value);
        const auto& entity = module.function(plan.function);
        if (sites[id].empty() || recursive[id] || tail[id] ||
            !mir::private_direct_entry(entity, aliases)) continue;
        place_overflow(module, managed.functions[id], entity, subtarget, options,
                       plans.abi_preserved_ranges(entity.abi), calls[id], sites[id], plan);
        // An integer helper has no SIMD temporaries to pay for. Releasing
        // a view here can still force spills several callers away.
        if (std::ranges::none_of(managed.functions[id].values, [&](const auto& value) {
                return simd_value(module, value);
            })) continue;
        const auto& abi = *model_registry().find_abi(entity.abi);
        Choice::RegisterMask unavailable;
        std::array<unsigned, names.size()> units{};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto* view = find_register_view(names[i]);
            units[i] = view->storage_id;
            unavailable[i] = !plan.preserved_ranges[units[i]].contains({0, view->bits}) ||
                register_reserved(subtarget.target(), options, abi, names[i]) ||
                std::ranges::any_of(plan.preserved_views, [&](const auto& name) {
                    return find_register_view(name)->storage_id == units[i];
                });
        }
        if (unavailable.all()) continue;
        const auto peak = [&](std::size_t index) {
            unsigned need = 0;
            for (const auto& call : calls[index]) need = std::max(need, call.floating);
            return need;
        };
        // Where the body holds the most values it needs all of them beyond
        // the registers that every call may change.
        const auto others = 16U - static_cast<unsigned>(names.size() - unavailable.count());
        const auto values = simd_peak(module, managed.functions[id]);
        Choice choice;
        choice.price(std::max(peak(id), values - std::min(values, others)), unavailable, sites[id],
                     [](const auto& site) { return site.floating; });
        std::vector<Choice::FixedCharge> charges;
        std::size_t last = count;
        for (const auto& site : sites[id]) {
            if (!site.returning || last == site.caller) continue;
            last = site.caller;
            const auto& caller = module.function(managed.functions[last].source);
            if (plans.find(caller.id) || caller.naked) continue;
            const auto& fixed = plans.abi_preserved_ranges(caller.abi);
            auto mask = ~unavailable;
            for (std::size_t i = 0; i < names.size(); ++i)
                if (!fixed[units[i]].contains({0, 1})) mask.reset(i);
            const auto demand = peak(last);
            if (mask.count() <= demand) continue;
            const auto runs = mir::entry_runs(managed, module, managed.functions[last],
                                              sites[last], size_goal);
            charges.push_back({mask, runs, mask.count() - demand});
        }
        // A private leaf can use XMM temporaries even with no values
        // live across calls of its own. On a tie leave it the registers
        // its callers do not need, avoiding full-width saves.
        const auto kept = choice.choose(false, charges);
        for (std::size_t i = kept; i < names.size() - unavailable.count(); ++i) {
            auto& range = plan.preserved_ranges[units[choice.rank[i]]];
            if (!entity.processor(subtarget).has_feature(Feature::Avx))
                range = {128, 512};
            else range = {};
        }
    }
}

} // namespace

std::array<bool, 64> fixed_contract_registers(const DynamicAbiPlan& plan, const hir::Function& entity,
                                              bool arguments) {
    std::array<bool, 64> used{};
    for (const auto& name : entity.clobbers)
        if (const auto* view = find_register_view(name)) used[view->storage_id] = true;
    const auto transport = [&](const auto& pieces) {
        for (const auto& piece : pieces)
            if (piece.location.kind == LocationKind::Register)
                used[find_register_view(piece.location.reg)->storage_id] = true;
    };
    if (arguments)
        for (const auto& argument : plan.call.arguments) transport(argument.pieces);
    if (plan.result) transport(plan.result->pieces);
    return used;
}

const DynamicAbiPlan* DynamicAbiPlans::find(hir::FunctionId id) const {
    hir::EntityReads::check_function(id.value);
    const auto found = std::find_if(
        entries_.begin(), entries_.end(),
        [id](const DynamicAbiPlan& entry) {
            return entry.function == id;
        });
    return found == entries_.end() ? nullptr : &*found;
}

void DynamicAbiPlans::add(DynamicAbiPlan plan) {
    entries_.push_back(std::move(plan));
}

void DynamicAbiPlans::initialize_preservation() {
    abi_preservation_.resize(model_registry().abis().size());
    for (const auto& abi : model_registry().abis()) {
        if (abi.architecture != "x86-64") continue;
        abi_preservation_[abi.id.value] = register_preservation(
            abi.call_clobbers, abi.call_preserved_views,
            preserved_integer_bits(abi, 64U));
    }
}

const PreservedRegisterRanges& DynamicAbiPlans::abi_preserved_ranges(AbiId abi) const {
    return abi_preservation_[abi.value];
}

const PreservedRegisterRanges& DynamicAbiPlans::preserved_ranges(
    const hir::Module& module, std::optional<hir::FunctionId> direct,
    std::optional<hir::TypeId> signature) const {
    static const PreservedRegisterRanges empty{};
    if (!direct && !signature) return empty;
    if (direct) hir::EntityReads::check_function(direct->value);
    const auto key = direct ? std::uint64_t{direct->value}
                           : (std::uint64_t{1} << 32U) | signature->value;
    const std::lock_guard lock(*boundary_mutex_);
    if (const auto found = boundary_preservation_.find(key);
        found != boundary_preservation_.end()) return found->second;
    const auto callee = hir::call_signature(module, direct, signature);
    if (!callee) return empty;
    const auto* plan = direct ? find(*direct) : nullptr;
    auto ranges = plan ? plan->preserved_ranges : abi_preserved_ranges(callee->abi);
    clobber_ranges(ranges, callee->clobbers);
    return boundary_preservation_.emplace(key, ranges).first->second;
}

DynamicAbiPlans build_dynamic_abi_plans(
    const mir::ManagedModule& managed, const hir::Module& hir_module,
    const ManualAbiPlans& manual_plans, const Subtarget& subtarget,
    const CompilerOptions& options, Diagnostics&) {
    DynamicAbiPlans result;
    result.initialize_preservation();
    if (!options.private_abi) return result;
    for (const auto& function : hir_module.functions) {
        if (function.abi_contract != hir::AbiContract::Dynamic ||
            function.ownership != hir::BodyOwnership::ManagedMir ||
            manual_plans.find(function.id)) {
            continue;
        }
        const auto* body = managed.find(function.id);
        if (!body) continue;
        DynamicAbiPlan plan;
        if (build_plan(hir_module, *body, function, subtarget, options, result.abi_preserved_ranges(function.abi),
                       plan)) {
            if (const auto* fallback = model_registry().find_abi(function.abi)) {
                plan.preserved_views = fallback->call_preserved_views;
                if (!options.ipa_ra) plan.clobbers = fallback->call_clobbers;
            }
            result.add(std::move(plan));
        }
    }

    // A private contract describes the complete effect visible to its direct
    // callers, including calls that survive inlining inside the callee. Build
    // the transitive clobber union to a fixed point so recursive components
    // agree. This is the interprocedural counterpart of caller-save splitting:
    // a private function may simply expose a broader effect instead of saving
    // a stable ABI's entire preserved set around an inner call.
    const auto append_unique = [](std::vector<std::string>& destination,
                                  const std::vector<std::string>& source) {
        bool changed = false;
        for (const auto& name : source) {
            if (std::find(destination.begin(), destination.end(), name) !=
                destination.end()) {
                continue;
            }
            destination.push_back(name);
            changed = true;
        }
        return changed;
    };
    for (auto& plan : result.mutable_entries()) {
        append_unique(plan.clobbers,
                      hir_module.function(plan.function).clobbers);
        if (plan.result) {
            for (const auto& piece : plan.result->pieces) {
                if (piece.location.kind == LocationKind::Register)
                    append_unique(plan.clobbers, {piece.location.reg});
            }
        }
    }
    for (auto& plan : result.mutable_entries()) {
        // A private body exposes its own writes rather than saving the
        // registered ABI's views around every inner call.
        std::erase_if(plan.preserved_views, [&](const std::string& name) {
            const auto* kept = find_register_view(name);
            return std::any_of(plan.clobbers.begin(), plan.clobbers.end(),
                [&](const std::string& clobber) {
                    const auto* written = find_register_view(clobber);
                    return written && shares_register_storage(*kept, *written);
                });
        });
        plan.preserved_ranges = register_preservation(
            plan.clobbers, plan.preserved_views, 64U);
        const auto& cpu = hir_module.function(plan.function).processor(subtarget);
        if (!cpu.has_feature(Feature::Avx)) {
            // Legacy SSE writes only the low 128 bits. Even a private
            // volatile scratch retains the upper lanes on this subtarget.
            for (unsigned storage = 16; storage < 32; ++storage) {
                if (plan.preserved_ranges[storage].end == 0)
                    plan.preserved_ranges[storage] = {128, 512};
            }
            for (unsigned storage = 32; storage < 48; ++storage)
                plan.preserved_ranges[storage] = {0, 512};
            clobber_ranges(plan.preserved_ranges,
                           hir_module.function(plan.function).clobbers);
        }
        const auto* body = managed.find(plan.function);
        if (options.ipa_ra && cpu.has_feature(Feature::Avx) &&
            !has_precise_straight_line_scalar_clobbers(
                hir_module, *body, hir_module.function(plan.function))) {
            // Selection may introduce wide vectors, including from scalar
            // loops. Account for VZEROUPPER before machine selection runs.
            for (unsigned storage = 16; storage < 32; ++storage) {
                auto& range = plan.preserved_ranges[storage];
                const bool explicit_view = std::any_of(
                    plan.preserved_views.begin(), plan.preserved_views.end(),
                    [&](const std::string& name) {
                        return find_register_view(name)->storage_id == storage;
                    });
                if (!explicit_view) range.end = std::min(range.end, 128U);
            }
        }
    }
    if (options.ipa_ra && options.register_allocation && !result.entries().empty())
        weigh_private_calls(managed, hir_module, subtarget, options, result);
    std::vector<std::vector<const mir::ManagedValue*>> calls(hir_module.functions.size());
    for (const auto& plan : result.mutable_entries()) {
        const auto* body = managed.find(plan.function);
        if (!body) continue;
        // A frame that keeps saves even on nonreturning paths must
        // honor its private contract across calls on those paths too.
        const auto paths = machine::can_elide_saves(options, hir_module.function(plan.function))
            ? mir::return_paths(*body, hir_module) : ReturnPaths{};
        for (const auto& block : body->blocks) {
            if (!paths.contains(block.id)) continue;
            for (auto id : block.values) {
                const auto& value = body->values[id.value];
                if (value.kind == mir::ValueKind::Call) calls[plan.function.value].push_back(&value);
            }
        }
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& plan : result.mutable_entries()) {
            for (const auto* call : calls[plan.function.value]) {
                const auto& value = *call;
                const auto signature = hir::call_signature(
                    hir_module, value.callee, value.call_signature);
                if (!signature) continue;
                const auto* private_callee = value.callee
                    ? result.find(*value.callee) : nullptr;
                auto ranges = private_callee ? private_callee->preserved_ranges
                    : result.abi_preserved_ranges(signature->abi);
                clobber_ranges(ranges, signature->clobbers);
                if (private_callee) {
                    for (const auto& argument : private_callee->call.arguments) {
                        for (const auto& piece : argument.pieces) {
                            if (piece.location.kind != LocationKind::Register) continue;
                            const auto* view = find_register_view(piece.location.reg);
                            auto& range = ranges[view->storage_id];
                            if (view->register_class == RegisterClass::simd &&
                                !hir_module.function(plan.function).processor(subtarget).has_feature(Feature::Avx)) {
                                range.begin = std::max(range.begin, 128U);
                                if (range.begin >= range.end) range = {};
                            } else {
                                range = {};
                            }
                        }
                    }
                }
                for (unsigned storage = 0; storage < ranges.size(); ++storage) {
                    const auto old = plan.preserved_ranges[storage];
                    auto merged = PreservedRegisterRange{
                        std::max(old.begin, ranges[storage].begin),
                        std::min(old.end, ranges[storage].end)};
                    if (merged.begin >= merged.end) merged = {};
                    if (old != merged) {
                        plan.preserved_ranges[storage] = merged;
                        changed = true;
                    }
                }
                // Retain non-register effects as well.
                const auto* abi = model_registry().find_abi(signature->abi);
                const auto& clobbers = private_callee ? private_callee->clobbers
                                                     : abi->call_clobbers;
                for (const auto* names : {&clobbers, &signature->clobbers}) {
                    for (const auto& name : *names) {
                        if (!find_register_view(name))
                            changed |= append_unique(plan.clobbers, {name});
                    }
                }
            }
        }
    }
    for (auto& plan : result.mutable_entries()) {
        plan.preserved_views.clear();
        std::erase_if(plan.clobbers, [](const std::string& name) {
            return find_register_view(name) != nullptr;
        });
        for (unsigned storage = 0; storage < plan.preserved_ranges.size(); ++storage) {
            const auto range = plan.preserved_ranges[storage];
            const RegisterView* full = nullptr;
            const RegisterView* kept = nullptr;
            for (const auto& view : register_views()) {
                if (view.storage_id != storage) continue;
                if (!full || view.bits > full->bits) full = &view;
                if (view.bit_offset == range.begin &&
                    unsigned(view.bit_offset) + view.bits == range.end) kept = &view;
            }
            if (range.begin == range.end) {
                append_unique(plan.clobbers, {std::string(full->storage_name)});
            } else if (kept && kept != full) {
                plan.preserved_views.emplace_back(kept->name);
            } else if (!kept && range.begin == 128 && range.end == 512) {
                append_unique(plan.clobbers, {"xmm" + std::to_string(storage - 16U)});
            }
        }
    }
    return result;
}

} // namespace cross::x86_64
