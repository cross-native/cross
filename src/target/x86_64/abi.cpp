// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/abi.hpp"
#include "backend/native/debug_info.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_vector_lowering.hpp"
#include "model/model.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/target.hpp"
#include "target/x86_64/vector_operations.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

const AbiEntry* abi_model(AbiId abi) {
    const auto* model = model_registry().find_abi(abi);
    return model && model->architecture == "x86-64" ? model : nullptr;
}

const AbiRegisterBank* abi_bank(const AbiEntry& abi,
                                std::string_view name) {
    const auto found = std::find_if(
        abi.banks.begin(), abi.banks.end(),
        [&](const AbiRegisterBank& bank) {
            return bank.canonical_name == name;
        });
    return found == abi.banks.end() ? nullptr : &*found;
}

bool is_vector(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Vector && !type.scalable &&
           type.element && type.lanes != 0;
}

bool is_aggregate(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Vector && !type.scalable)
        return !selected_vector_width(type_bits(module, id));
    return type.kind == hir::Type::Kind::Record && type.record &&
           module.record(*type.record).complete;
}

bool vector_is_floating(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return is_vector(module, id) && is_floating(module, *type.element);
}

namespace {

ScalarMode abi_scalar_mode(const hir::Module& module, hir::TypeId id,
                           const AbiEntry& abi) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Vector) {
        return ScalarMode::vector(
            static_cast<std::uint16_t>(type_bits(module, id)));
    }
    if (type.kind == hir::Type::Kind::Pointer && model_address_space(type.address_space))
        return ScalarMode::integer(static_cast<std::uint16_t>(type_bits(module, id)));
    if (type.kind == hir::Type::Kind::Pointer ||
        type.builtin == BuiltinType::Label) {
        return ScalarMode::pointer(
            static_cast<std::uint16_t>(abi.address_bits));
    }
    switch (type.builtin) {
    case BuiltinType::F32:
    case BuiltinType::F64:
    case BuiltinType::F80:
    case BuiltinType::F128:
    case BuiltinType::Fptr:
        return ScalarMode::floating(
            static_cast<std::uint16_t>(type_bits(module, id)));
    default:
        return ScalarMode::integer(
            static_cast<std::uint16_t>(type_bits(module, id)));
    }
}

} // namespace

machine::IntegerMode mode_for(const hir::Module& module, hir::TypeId id) {
    return {type_bits(module, id)};
}

// The displacement of a scalar pointer access, after its register operands.
std::int64_t pointer_displacement(const machine::Instruction& value,
                                  std::size_t registers) {
    if (value.operands.size() <= registers) return 0;
    const auto* immediate =
        std::get_if<machine::ImmediateOperand>(&value.operands[registers]);
    return immediate ? static_cast<std::int64_t>(immediate->value) : 0;
}

unsigned representation_bytes(machine::IntegerMode mode) {
    return (mode.representation_bits() + 7U) / 8U;
}

unsigned mode_bytes(machine::IntegerMode mode) {
    return mode.bits == 80 ? 16U : representation_bytes(mode);
}

unsigned mode_alignment(machine::IntegerMode mode) {
    const auto bytes = mode_bytes(mode);
    return bytes >= 16 ? 16U : bytes >= 8 ? 8U : bytes >= 4 ? 4U :
           bytes >= 2 ? 2U : 1U;
}

unsigned storage_size(const hir::Module& module, hir::TypeId id) {
    const auto size = hir::layout_size(module, id, x86_64_target()).value_or(0);
    return size <= std::numeric_limits<unsigned>::max() ? static_cast<unsigned>(size) : 0;
}

unsigned storage_alignment(const hir::Module& module, hir::TypeId id) {
    return static_cast<unsigned>(
        hir::layout_alignment(module, id, x86_64_target()).value_or(1));
}

// A value is transported as its type without the type's own requested alignment.
unsigned value_size(const hir::Module& module, hir::TypeId id) {
    const auto size = hir::natural_size(module, id, x86_64_target()).value_or(0);
    return size <= std::numeric_limits<unsigned>::max() ? static_cast<unsigned>(size) : 0;
}

namespace {

unsigned value_alignment(const hir::Module& module, hir::TypeId id) {
    return static_cast<unsigned>(
        hir::natural_alignment(module, id, x86_64_target()).value_or(1));
}

} // namespace

AbiValue abi_value_for(const hir::Module& module, hir::TypeId id,
                       const AbiEntry& abi,
                       ValueTransport transport) {
    const auto& type = module.type(id);
    AbiValue result;
    result.transport = transport;
    result.alignment_bits = static_cast<std::uint16_t>(
        std::min<unsigned>(
            value_alignment(module, id) * 8U,
            std::numeric_limits<std::uint16_t>::max()));
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto& record = module.record(*type.record);
        result.mode = ScalarMode::aggregate(type_bits(module, id));
        result.union_value = record.is_union;
        result.flexible_array = record.flexible.has_value();
        result.elements.reserve(record.members.size());
        result.element_offsets_bits.reserve(record.members.size());
        for (const auto& part : hir::record_parts(module, record, x86_64_target())) {
            auto field = abi_value_for(module, part.type, abi);
            field.alignment_bits = static_cast<std::uint16_t>(
                std::min<unsigned>(
                    std::max(part.alignment,
                             storage_alignment(module, part.type)) * 8U,
                    std::numeric_limits<std::uint16_t>::max()));
            field.bits = part.bits;
            result.elements.push_back(std::move(field));
            result.element_offsets_bits.push_back(
                static_cast<std::uint32_t>(part.offset * 8U));
        }
        return result;
    }
    if (type.kind == hir::Type::Kind::Array && type.element) {
        auto element = abi_value_for(module, *type.element, abi);
        result.element_count = type.lanes;
        const auto stride = storage_size(module, *type.element) * 8U;
        if (stride == element.mode.bits) {
            result.mode = ScalarMode::array(type_bits(module, id));
            result.elements.push_back(std::move(element));
            return result;
        }
        // Padded elements are placed explicitly at their storage stride.
        result.mode = ScalarMode::array(static_cast<std::uint32_t>(
            std::min<std::uint64_t>(std::uint64_t{stride} * type.lanes,
                                    max_record_transfer_bytes * 8U)));
        for (std::uint32_t index = 0; index < type.lanes; ++index) {
            result.elements.push_back(element);
            result.element_offsets_bits.push_back(index * stride);
        }
        return result;
    }
    if (is_vector(module, id)) {
        result.element_count = type.lanes;
        result.elements.push_back(abi_value_for(module, *type.element, abi));
    }
    result.mode = abi_scalar_mode(module, id, abi);
    result.signed_integer = is_signed_integer(module, id);
    return result;
}

std::optional<ReturnAssignment> classify_function_result(
    const hir::Module& module, const hir::Function& entity,
    const Subtarget& subtarget) {
    const auto* abi = abi_model(entity.abi);
    if (!abi || is_void(module, entity.result_type)) return std::nullopt;

    std::vector<AbiValue> arguments;
    arguments.reserve(entity.parameters.size());
    for (const auto& parameter : entity.parameters) {
        arguments.push_back(abi_value_for(
            module, parameter.type, *abi,
            parameter.mode == ParameterMode::In
                ? ValueTransport::Direct
                : ValueTransport::ByReference));
    }
    const std::array results{
        abi_value_for(module, entity.result_type, *abi)};
    const auto classified = entity.variadic
        ? classify_variadic_signature(
              *abi, arguments, results, entity.parameters.size(),
              subtarget.abi_features())
        : classify_signature(
              *abi, arguments, results, subtarget.abi_features());
    if (!classified || classified.layout.results.size() != 1) {
        return std::nullopt;
    }
    return classified.layout.results.front();
}

std::string indirect_result_home_name(std::size_t index) {
    return "$result.sret." + std::to_string(index);
}

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1U) & ~(alignment - 1U);
}

// Registers a manual call sequence overwrites besides its callee's effects:
// the caller writes inputs and channel addresses itself, even where the ABI
// preserves those registers, and stack boundary copies use RAX and XMM0.
std::vector<std::string> manual_call_registers(const ManualAbiPlan& plan) {
    std::vector<std::string> names;
    const auto add = [&](const ManualBoundary& boundary) {
        if (boundary.is_x87()) return;
        if (boundary.register_view) {
            names.emplace_back(boundary.register_view->storage_name);
        }
        for (const auto& piece : boundary.register_pieces) {
            names.emplace_back(piece.register_view->storage_name);
        }
    };
    for (const auto& parameter : plan.parameters) {
        add(parameter.input);
        add(parameter.output);
    }
    add(plan.result.output);
    if (plan.stack.has_stack) names.insert(names.end(), {"rax", "xmm0"});
    return names;
}

std::optional<SignatureLayout> stable_function_layout(
    const hir::Module& module, const hir::Function& entity, const Subtarget& subtarget) {
    const auto* abi = abi_model(entity.abi);
    if (!abi) return std::nullopt;
    std::vector<AbiValue> arguments, results;
    for (const auto& parameter : entity.parameters)
        arguments.push_back(abi_value_for(module, parameter.type, *abi,
            parameter.mode == ParameterMode::In ? ValueTransport::Direct
                                                : ValueTransport::ByReference));
    if (!is_void(module, entity.result_type))
        results.push_back(abi_value_for(module, entity.result_type, *abi));
    auto layout = entity.variadic
        ? classify_variadic_signature(*abi, arguments, results, entity.parameters.size(),
                                      subtarget.abi_features())
        : classify_signature(*abi, arguments, results, subtarget.abi_features());
    if (!layout) return std::nullopt;
    return std::move(layout.layout);
}

AbiValue automatic_value(const hir::Module& module, hir::TypeId type,
                         const AbiEntry& abi, bool by_reference) {
    return abi_value_for(module, type, abi, by_reference
        ? ValueTransport::ByReference : ValueTransport::Direct);
}

std::optional<SignatureLayout> classify_abi_layout(
    const AbiEntry& abi, const std::vector<AbiValue>& arguments,
    const std::vector<AbiValue>& results, std::optional<std::size_t> fixed_argument_count,
    AbiFeatureSet features) {
    auto classified = fixed_argument_count
        ? classify_variadic_signature(abi, arguments, results, *fixed_argument_count, features)
        : classify_signature(abi, arguments, results, features);
    if (!classified || classified.layout.call.arguments.size() != arguments.size() ||
        classified.layout.results.size() != results.size()) return std::nullopt;
    return std::move(classified.layout);
}

namespace {

std::optional<SignatureLayout> record_call_layout(const hir::Module& hir_module,
    const Subtarget& subtarget, const mir::ManagedValue& call) {
    const auto callee = hir::call_signature(hir_module, call.callee, call.call_signature);
    const auto* abi = callee ? abi_model(callee->abi) : nullptr;
    if (!abi) return std::nullopt;
    std::vector<AbiValue> values;
    values.reserve(call.call_arguments.size());
    for (std::size_t argument = 0; argument < call.call_arguments.size(); ++argument) {
        values.push_back(automatic_value(
            hir_module, call.call_arguments[argument].type, *abi,
            argument < callee->parameters.size() &&
                callee->parameters[argument].mode != ParameterMode::In));
    }
    std::vector<AbiValue> results;
    if (!is_void(hir_module, callee->result_type))
        results.push_back(abi_value_for(hir_module, callee->result_type, *abi));
    return classify_abi_layout(*abi, values, results,
        callee->variadic ? std::optional<std::size_t>(callee->parameters.size()) : std::nullopt,
        subtarget.abi_features());
}

} // namespace

bool record_argument_in_memory(const hir::Module& hir_module, const Subtarget& subtarget,
                               const mir::ManagedValue& call, std::size_t index) {
    const auto signature = record_call_layout(hir_module, subtarget, call);
    if (!signature || index >= signature->call.arguments.size()) return false;
    const auto& location = signature->call.arguments[index];
    if (location.pieces.empty() || !location.shadows.empty()) return false;
    if (location.indirect) {
        const auto& piece = location.pieces.front();
        const bool in_register = piece.location.kind == LocationKind::Register;
        const auto* view = in_register ? find_register_view(piece.location.reg) : nullptr;
        return location.pieces.size() == 1 && piece.callee_copies &&
               piece.value_bit_offset == 0 &&
               (!in_register || (view && view->register_class == RegisterClass::integer));
    }
    return std::all_of(location.pieces.begin(), location.pieces.end(),
        [](const ValuePiece& piece) {
            if (piece.location.kind != LocationKind::Register) return true;
            const auto* view = find_register_view(piece.location.reg);
            // These pieces can be read into ordinary allocatable temporaries
            // before any outgoing register is overwritten.
            return view && view->register_class == RegisterClass::integer &&
                view->bit_offset == 0 && piece.value_bits >= 8 &&
                piece.value_bits <= view->bits && piece.value_bits <= 64 &&
                std::has_single_bit(piece.value_bits) &&
                piece.value_bit_offset % 8 == 0 &&
                piece.extension == AbiExtensionKind::None &&
                piece.promotion == AbiExtensionKind::None;
        });
}

std::optional<unsigned> call_transport(const hir::Module& module, const hir::Function& callee,
                                       const Subtarget& subtarget) {
    const auto* abi = abi_model(callee.abi);
    const auto layout = abi ? stable_function_layout(module, callee, subtarget) : std::nullopt;
    if (!layout) return std::nullopt;
    return transport_instructions(*abi, *layout);
}

static mir::RecordPieceBank record_piece_bank(const ValuePiece& piece) {
    using Bank = mir::RecordPieceBank;
    const auto* view = find_register_view(piece.location.reg);
    if (!view || view->bit_offset != 0 || piece.value_bits > view->bits)
        return Bank::Unsupported;
    if (view->register_class == RegisterClass::integer) {
        const bool can_pack = piece.value_bits == 64 && piece.carrier_bits == 64 &&
            piece.extension == AbiExtensionKind::None && piece.promotion == AbiExtensionKind::None;
        return can_pack ? Bank::PackedInteger : Bank::Integer;
    }
    if (view->register_class == RegisterClass::simd && piece.extension == AbiExtensionKind::None &&
        piece.promotion == AbiExtensionKind::None)
        return piece.value_bits == 128 ? Bank::Vector : Bank::PackedFloating;
    return Bank::Unsupported;
}

// Split wide values only after choosing the ABI. For example, without AVX
// a 32-byte System V parameter is a contiguous stack image but its return
// channels are two independent XMM registers.
static bool split_wide_vectors(mir::ManagedFunction& f, hir::Module& module,
                               const DynamicAbiPlans& plans, const Subtarget& cpu) {
    const auto& entity = module.function(f.source);
    if (cpu.has_feature(Feature::Avx512f) || entity.naked || hir::manual_interface(entity) ||
        plans.find(f.source)) return false;
    const unsigned width = cpu.has_feature(Feature::Avx) ? 256 : 128;
    const auto wide = [&](hir::TypeId type) {
        return is_vector(module, type) && type_bits(module, type) > width;
    };
    if (!wide(f.result_type) && std::ranges::none_of(f.values, [&](const auto& v) {
            return wide(v.type) && (v.kind == mir::ValueKind::Parameter || v.kind == mir::ValueKind::PointerLoad);
        })) return false;
    const auto layout = stable_function_layout(module, entity, cpu);
    if (!layout) return false;
    const auto direct = [&](const SignatureLayout& signature, hir::TypeId type) {
        if (signature.results.size() != 1 || signature.results.front().indirect) return false;
        unsigned offset = 0;
        for (const auto& piece : signature.results.front().pieces) {
            if (piece.location.kind != LocationKind::Register || piece.value_bit_offset != offset ||
                piece.value_bits != width || record_piece_bank(piece) != mir::RecordPieceBank::Vector)
                return false;
            offset += width;
        }
        return offset == type_bits(module, type);
    };
    mir::VectorChannels channels{};
    channels.bits = width;
    channels.returns = wide(f.result_type) && direct(*layout, f.result_type);
    using K = mir::ValueKind;
    for (const auto& v : f.values) {
        if (v.kind == K::MachineInstruction || v.must_tail) return false;
        if (v.kind == K::ExtractElement && wide(f.values[v.operands[0].value].type) &&
            f.values[v.operands[1].value].kind != K::ConstantInteger) return false;
        if (!wide(v.type)) continue;
        const auto bits = type_bits(module, v.type);
        if (bits > 512 || bits % width || !selected_vector_width(bits) ||
            type_bits(module, *module.type(v.type).element) > 64 || v.kind == K::Intrinsic) return false;
        if (v.kind == K::Parameter) {
            if (v.slot || v.parameter_byte_offset || v.parameter_index >= layout->call.arguments.size())
                return false;
            const auto& arg = layout->call.arguments[v.parameter_index];
            if (arg.indirect || arg.pieces.size() != 1 ||
                arg.pieces.front().location.kind != LocationKind::Stack ||
                arg.pieces.front().value_bit_offset || arg.pieces.front().value_bits != bits) return false;
            channels.parameters.insert(v.id.value);
        }
        if (v.kind == K::Call && !v.slot && (!v.callee || (!plans.find(*v.callee) &&
            !hir::manual_interface(module.function(*v.callee))))) {
            const auto call = record_call_layout(module, cpu, v);
            if (!call || !direct(*call, v.type)) continue;
            channels.calls.insert(v.id.value);
            for (unsigned i = 0; i < v.call_arguments.size(); ++i) {
                const auto& argument = v.call_arguments[i];
                const auto& placement = call->call.arguments[i];
                if (argument.value && wide(argument.type) && !placement.indirect &&
                    placement.pieces.size() == 1 &&
                    placement.pieces.front().location.kind == LocationKind::Stack &&
                    !placement.pieces.front().value_bit_offset &&
                    placement.pieces.front().value_bits == type_bits(module, argument.type))
                    channels.stack_arguments.emplace(v.id.value, i);
            }
        }
    }
    if (!channels.returns && channels.parameters.empty() && wide(f.result_type)) return false;
    mir::split_vector_channels(f, module, cpu, channels);
    return true;
}

bool lower_register_record_values(mir::ManagedFunction& function, hir::Module& module,
                                  const DynamicAbiPlans& dynamic_plans, const Subtarget& subtarget,
                                  const CompilerOptions& options, Diagnostics& diagnostics,
                                  std::vector<mir::RecordRegisterPiece>& returns) {
    if (!options.tree_sra) return false;
    const bool split = split_wide_vectors(function, module, dynamic_plans, function.processor(subtarget));
    if (module.type(function.result_type).kind == hir::Type::Kind::Record) {
        const auto* dynamic = dynamic_plans.find(function.source);
        const auto assignment = dynamic && dynamic->result ? dynamic->result
            : classify_function_result(module, module.function(function.source), subtarget);
        if (assignment) returns = mir::record_register_pieces(module, subtarget, *assignment, record_piece_bank);
    }
    const auto results = [&](const mir::ManagedValue& call) {
        const auto* dynamic = call.callee ? dynamic_plans.find(*call.callee) : nullptr;
        if (dynamic && dynamic->result)
            return mir::record_register_pieces(module, subtarget, *dynamic->result, record_piece_bank);
        const auto layout = record_call_layout(module, subtarget, call);
        return layout && layout->results.size() == 1
            ? mir::record_register_pieces(module, subtarget, layout->results.front(), record_piece_bank)
            : std::vector<mir::RecordRegisterPiece>{};
    };
    const auto arguments = [&](const mir::ManagedValue& call, std::size_t index) {
        const auto layout = record_call_layout(module, subtarget, call);
        return layout && index < layout->call.arguments.size()
            ? mir::record_register_pieces(module, subtarget, layout->call.arguments[index], record_piece_bank)
            : std::vector<mir::RecordRegisterPiece>{};
    };
    if (!mir::scalarize_record_boundaries(function, module, subtarget, options, returns, results, arguments, true)) return split;
    mir::optimize_record_arguments(function, module, subtarget, options, diagnostics);
    return true;
}

bool lower_register_record_arguments(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options,
                                     Diagnostics& diagnostics) {
    if (!options.tree_sra) return false;
    const auto pieces = [&](const mir::ManagedValue& call, std::size_t index) {
        const auto layout = record_call_layout(module, subtarget, call);
        if (!layout || index >= layout->call.arguments.size()) return std::vector<ValuePiece>{};
        const auto& argument = layout->call.arguments[index];
        if (argument.indirect || !argument.shadows.empty() ||
            !std::ranges::all_of(argument.pieces, [](const ValuePiece& piece) {
                if (piece.location.kind != LocationKind::Register) return false;
                const auto* view = find_register_view(piece.location.reg);
                return view && view->bit_offset == 0 && piece.value_bits <= view->bits &&
                    piece.value_bits >= 8 && piece.value_bits <= 64 &&
                    piece.value_bits % 8 == 0 && piece.value_bit_offset % 8 == 0 &&
                    piece.carrier_bits <= 64 &&
                    (view->register_class == RegisterClass::integer
                        ? ((piece.extension == AbiExtensionKind::None && piece.promotion == AbiExtensionKind::None) ||
                           (std::has_single_bit(piece.value_bits) && std::has_single_bit(piece.carrier_bits)))
                        : (view->register_class == RegisterClass::simd &&
                           (piece.value_bits == 32 || piece.value_bits == 64) &&
                           piece.extension == AbiExtensionKind::None && piece.promotion == AbiExtensionKind::None));
            })) return std::vector<ValuePiece>{};
        auto raw = argument.pieces;
        for (auto& piece : raw) piece.carrier_bits = piece.value_bits;
        return raw;
    };
    if (!mir::split_record_arguments(function, module, subtarget, pieces, true)) return false;
    mir::optimize_record_arguments(function, module, subtarget, options, diagnostics);
    return true;
}

bool lower_record_parameter_storage(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options) {
    const bool changed = mir::lower_record_parameter_storage(function, module, subtarget, options,
        [&](const hir::Function& entity) { return stable_function_layout(module, entity, subtarget); },
        record_piece_bank, [&](const mir::ManagedValue& call, std::size_t index) {
            return record_argument_in_memory(module, subtarget, call, index);
        });
    return mir::prepare_record_arguments(function, module, subtarget, options,
        [&](const mir::ManagedValue& call) { return record_call_layout(module, subtarget, call); }) || changed;
}

} // namespace cross::x86_64
