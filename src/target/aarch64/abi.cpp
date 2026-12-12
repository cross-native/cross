// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/abi.hpp"

#include "model/model.hpp"
#include "target/aarch64/machine.hpp"

#include <algorithm>
#include <charconv>
#include <set>
#include <limits>

namespace cross::aarch64 {
namespace {

ScalarMode scalar_mode(const hir::Module& module, hir::TypeId id, const AbiEntry& abi) {
    const auto& type = module.type(id);
    const auto bits = type_bits(module, id);
    if (type.kind == hir::Type::Kind::Pointer && model_address_space(type.address_space))
        return ScalarMode::integer(static_cast<std::uint16_t>(bits));
    if (type.kind == hir::Type::Kind::Pointer ||
        (type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::Label)) {
        return ScalarMode::pointer(static_cast<std::uint16_t>(abi.address_bits));
    }
    if (type.kind == hir::Type::Kind::Record) return ScalarMode::aggregate(bits);
    if (type.kind == hir::Type::Kind::Array) return ScalarMode::array(bits);
    if (type.kind == hir::Type::Kind::Vector) return ScalarMode::vector(bits);
    if (is_floating(module, id)) return ScalarMode::floating(bits);
    return bits == 0 ? ScalarMode::zero() : ScalarMode::integer(bits);
}

std::vector<AbiValue> parameter_values(const hir::Module& module, const TargetInfo& target,
                                       const AbiEntry& abi,
                                       const std::vector<hir::Parameter>& parameters,
                                       std::span<const hir::TypeId> actual_types) {
    std::vector<AbiValue> result;
    const auto count = actual_types.empty() ? parameters.size() : actual_types.size();
    result.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const bool fixed = index < parameters.size();
        const auto type = actual_types.empty() ? parameters[index].type : actual_types[index];
        const auto transport = fixed && parameters[index].mode != ParameterMode::In
                                   ? ValueTransport::ByReference
                                   : ValueTransport::Direct;
        result.push_back(abi_value_for(module, type, target, abi, transport));
    }
    return result;
}

} // namespace

unsigned type_bits(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Pointer) return hir::pointer_bits(module, type.address_space);
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto bytes = module.record(*type.record).size;
        return bytes <= std::numeric_limits<unsigned>::max() / 8U
                   ? static_cast<unsigned>(bytes * 8U)
                   : 0U;
    }
    if (type.kind == hir::Type::Kind::Array || type.kind == hir::Type::Kind::Vector) {
        if (!type.element || type.lanes == 0 || type.scalable) return 0;
        const auto element = type_bits(module, *type.element);
        return element != 0 && type.lanes <= std::numeric_limits<unsigned>::max() / element
                   ? element * type.lanes
                   : 0U;
    }
    switch (type.builtin) {
    case BuiltinType::Bool:
    case BuiltinType::I8:
    case BuiltinType::U8: return 8;
    case BuiltinType::I16:
    case BuiltinType::U16: return 16;
    case BuiltinType::I32:
    case BuiltinType::U32:
    case BuiltinType::F32: return 32;
    case BuiltinType::I64:
    case BuiltinType::U64:
    case BuiltinType::F64: return 64;
    case BuiltinType::Iptr:
    case BuiltinType::Uptr:
    case BuiltinType::Fptr:
    case BuiltinType::Label: return module.address_bits;
    case BuiltinType::F80: return 80;
    case BuiltinType::I128:
    case BuiltinType::U128:
    case BuiltinType::F128: return 128;
    case BuiltinType::Void: return 0;
    }
    return 0;
}

bool is_void(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::Void;
}

bool is_floating(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin &&
           (type.builtin == BuiltinType::F32 || type.builtin == BuiltinType::F64 ||
            type.builtin == BuiltinType::F80 || type.builtin == BuiltinType::F128 ||
            type.builtin == BuiltinType::Fptr);
}

bool is_signed_integer(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin) return false;
    switch (type.builtin) {
    case BuiltinType::I8:
    case BuiltinType::I16:
    case BuiltinType::I32:
    case BuiltinType::I64:
    case BuiltinType::I128:
    case BuiltinType::Iptr: return true;
    default: return false;
    }
}

bool is_aggregate(const hir::Module& module, hir::TypeId id) {
    const auto kind = module.type(id).kind;
    return kind == hir::Type::Kind::Record || kind == hir::Type::Kind::Array;
}

bool is_vector(const hir::Module& module, hir::TypeId id) {
    return module.type(id).kind == hir::Type::Kind::Vector;
}

bool is_general_scalar(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Pointer) return true;
    if (type.kind != hir::Type::Kind::Builtin || is_floating(module, id) || is_void(module, id)) {
        return false;
    }
    const auto bits = type_bits(module, id);
    return bits != 0 && bits <= 64;
}

unsigned storage_size(const hir::Module& module, hir::TypeId id, const TargetInfo& target) {
    const auto size = hir::layout_size(module, id, target).value_or(0);
    return size <= std::numeric_limits<unsigned>::max() ? static_cast<unsigned>(size) : 0U;
}

const AbiEntry* abi_model(AbiId id) {
    const auto* abi = model_registry().find_abi(id);
    return abi && abi->architecture == "aarch64" ? abi : nullptr;
}

AbiValue abi_value_for(const hir::Module& module, hir::TypeId id, const TargetInfo& target,
                       const AbiEntry& abi, ValueTransport transport) {
    AbiValue result;
    result.byte_order = target.data_layout.byte_order;
    result.mode = scalar_mode(module, id, abi);
    result.transport = transport;
    result.signed_integer = is_signed_integer(module, id);
    // A value is transported as its type without the type's own request.
    result.alignment_bits = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(hir::natural_alignment(module, id, target).value_or(1),
                                max_record_transfer_bytes) * 8U);
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto& record = module.record(*type.record);
        result.union_value = record.is_union;
        std::optional<std::pair<std::uint64_t, unsigned>> bit_field_unit;
        for (const auto& member : record.members) {
            if (member.bit_width && *member.bit_width == 0) continue;
            if (member.bit_width && !record.is_union) {
                const auto unit = std::pair{member.offset, type_bits(module, member.type)};
                if (bit_field_unit == unit) continue;
                bit_field_unit = unit;
            } else {
                bit_field_unit.reset();
            }
            result.elements.push_back(abi_value_for(module, member.type, target, abi));
            result.element_offsets_bits.push_back(static_cast<std::uint32_t>(member.offset * 8U));
        }
    } else if (type.kind == hir::Type::Kind::Array && type.element) {
        auto element = abi_value_for(module, *type.element, target, abi);
        result.element_count = type.lanes;
        const auto stride = storage_size(module, *type.element, target) * 8U;
        if (stride == element.mode.bits) {
            result.elements.push_back(std::move(element));
            return result;
        }
        // Padded elements are placed explicitly at their storage stride.
        result.mode = ScalarMode::array(static_cast<std::uint32_t>(std::min<std::uint64_t>(
            std::uint64_t{stride} * type.lanes, max_record_transfer_bytes * 8U)));
        for (std::uint32_t index = 0; index < type.lanes; ++index) {
            result.elements.push_back(element);
            result.element_offsets_bits.push_back(index * stride);
        }
    }
    return result;
}


std::optional<std::string_view> manual_register(const std::optional<std::string>& location) {
    if (!location || *location == "auto") return std::nullopt;
    return *location;
}

std::optional<std::string_view> output_register(const std::optional<std::string>& location) {
    auto name = manual_register(location);
    if (!name) return {};
    const auto separator = name->find("=>");
    if (separator != name->npos) *name = name->substr(separator + 2);
    return physical_register(*name) ? name : std::nullopt;
}

bool planned_unread(const hir::Function& function, std::size_t index) {
    return index < function.dynamic_unread.size() && function.dynamic_unread[index];
}

std::optional<std::string_view> planned_output(const hir::Function& function,
                                               std::size_t index) {
    if (index >= function.dynamic_outputs.size() || function.dynamic_outputs[index].empty()) {
        return std::nullopt;
    }
    return std::string_view{function.dynamic_outputs[index]};
}

bool returns_cells(const hir::Function& function) {
    return std::any_of(function.dynamic_outputs.begin(), function.dynamic_outputs.end(),
                       [](const std::string& name) { return !name.empty(); });
}

void apply_dynamic_plan(const hir::Module& module, const hir::Function& function,
                        SignatureLayout& layout) {
    for (std::size_t index = 0; index < layout.call.arguments.size(); ++index) {
        auto& assignment = layout.call.arguments[index];
        const bool returned = planned_output(function, index).has_value() &&
                              index < function.parameters.size();
        if (planned_unread(function, index) ||
            (returned && function.parameters[index].mode == ParameterMode::Out)) {
            assignment.pieces.clear();
            assignment.shadows.clear();
            assignment.stack_size = 0;
        } else if (returned && assignment.pieces.size() == 1) {
            assignment.pieces.front().value_bits =
                type_bits(module, function.parameters[index].type);
        }
    }
}

std::vector<std::uint32_t> result_registers(const SignatureLayout& layout) {
    std::vector<std::uint32_t> registers;
    for (const auto& result : layout.results) {
        if (result.indirect) continue;
        for (const auto& piece : result.pieces)
            if (piece.location.kind == LocationKind::Register)
                if (const auto unit = physical_register(piece.location.reg)) registers.push_back(*unit);
    }
    return registers;
}

std::optional<SignatureLayout> classify_function(const hir::Module& module,
                                                 const hir::Function& function,
                                                 const Subtarget& subtarget,
                                                 const AbiEntry& abi, ParameterOutputs* outputs) {
    auto signature = hir::call_signature(module, function.id, std::nullopt);
    if (!signature) return std::nullopt;
    auto classified = classify_call(module, subtarget, *signature, abi, {}, outputs);
    if (!classified) return std::nullopt;
    apply_dynamic_plan(module, function, classified.layout);
    return std::move(classified.layout);
}

namespace {

constexpr auto unallocated_stack_offset = std::numeric_limits<std::size_t>::max();

std::optional<ValuePiece> manual_piece(const hir::Module& module, const Subtarget& subtarget,
                                      const AbiEntry& abi, hir::TypeId type, std::string_view name,
                                      const ValuePiece* automatic = nullptr) {
    const auto base = std::size_t{abi.argument_stack_base};
    const auto bits = type_bits(module, type);
    if (!bits || bits > UINT16_MAX) return {};
    ValuePiece part;
    part.value_bits = bits;
    part.carrier_bits = static_cast<std::uint16_t>(bits);
    if (name == "auto") {
        if (!automatic) return {};
        part = *automatic;
        part.indirect_value_bits = bits;
        return part;
    }
    if (name == "stack" || name.starts_with("stack+")) {
        part.location.kind = LocationKind::Stack;
        part.location.stack_offset = unallocated_stack_offset;
        if (name != "stack") {
            name.remove_prefix(6);
            unsigned offset;
            const auto end = name.data() + name.size();
            const auto parsed = std::from_chars(name.data(), end, offset);
            if (parsed.ec != std::errc{} || parsed.ptr != end || base + offset > INT32_MAX) return {};
            part.location.stack_offset = base + offset;
        }
        return part;
    }
    const bool indirect = name.starts_with('*');
    if (indirect) name.remove_prefix(1);
    const auto* view = find_register(subtarget.target(), name);
    const auto unit = physical_register(name);
    if (!view || !unit || (*unit >= frame_pointer && *unit < first_vector) || *unit >= flags) return {};
    if (indirect) {
        if (*unit >= first_vector || view->bits != abi.address_bits) return {};
        part.indirect_value_bits = part.value_bits;
        part.value_bits = part.carrier_bits = static_cast<std::uint16_t>(abi.address_bits);
    } else if (is_vector(module, type) || is_aggregate(module, type)) {
        if (*unit >= first_vector) {
            if (!subtarget.has_feature("simd") || bits != view->bits ||
                (bits != 32 && bits != 64 && bits != 128)) return {};
        } else if (!is_aggregate(module, type) || bits > view->bits) return {};
        part.carrier_bits = static_cast<std::uint16_t>(view->bits);
    } else {
        const bool floating = is_floating(module, type);
        if ((!floating && !is_general_scalar(module, type)) ||
            (floating && !subtarget.has_feature("fp")) ||
            !std::ranges::any_of(view->instruction_scalar_modes, [&](const auto& mode) {
                return mode.bits == bits && mode.floating == floating;
            })) return {};
        part.carrier_bits = static_cast<std::uint16_t>(view->bits);
    }
    part.location.reg = std::string(name);
    return part;
}

} // namespace

SignatureClassificationResult classify_call(const hir::Module& module,
                                            const Subtarget& subtarget,
                                            const hir::FunctionSignature& signature,
                                            const AbiEntry& abi,
                                            std::span<const hir::TypeId> actual_types,
                                            ParameterOutputs* outputs) {
    if (outputs) outputs->clear();
    // ABI pieces use 16-bit bit counts. Reject unrepresentable by-value
    // vectors before scalar_mode can wrap their width onto a different rule.
    const auto fits = [&](hir::TypeId type) {
        return !is_vector(module, type) ||
               hir::natural_size(module, type, subtarget.target()).value_or(0) <=
                   std::numeric_limits<std::uint16_t>::max() / 8U;
    };
    if (!fits(signature.result_type) || std::ranges::any_of(signature.parameters, [&](const auto& parameter) {
            return parameter.mode == ParameterMode::In && !fits(parameter.type);
        }) || (actual_types.size() > signature.parameters.size() &&
               !std::ranges::all_of(actual_types.subspan(signature.parameters.size()), fits))) {
        SignatureClassificationResult result;
        result.error = ClassificationError::InvalidScalarMode;
        return result;
    }
    const auto arguments = parameter_values(module, subtarget.target(), abi,
                                            signature.parameters, actual_types);
    std::vector<AbiValue> results;
    if (!is_void(module, signature.result_type)) {
        results.push_back(abi_value_for(module, signature.result_type, subtarget.target(), abi));
    }
    auto classified = signature.variadic
        ? classify_variadic_signature(abi, arguments, results, signature.parameters.size(),
                                      subtarget.enabled_features())
        : classify_signature(abi, arguments, results, subtarget.enabled_features());
    if (!classified || !hir::manual_interface(signature)) return classified;
    const auto invalid = [] {
        SignatureClassificationResult error;
        error.error = ClassificationError::InvalidScalarMode;
        return error;
    };
    const bool pops = signature.stack_cleanup == "callee";
    if (pops && signature.variadic) return invalid();
    auto& layout = classified.layout;
    auto& call = layout.call;
    const auto base = call.argument_stack_base_size;

    ParameterOutputs output(signature.parameters.size());
    if (const auto name = manual_register(signature.result_location)) {
        const auto part = manual_piece(module, subtarget, abi, signature.result_type, *name);
        if (!part || layout.results.empty()) return invalid();
        auto& result = layout.results.front();
        result.indirect = part->indirect_value_bits != 0;
        result.indirect_result_reg.clear();
        result.pieces = {*part};
    }
    for (std::size_t i = 0; i < signature.parameters.size(); ++i) {
        const auto& param = signature.parameters[i];
        const auto name = manual_register(param.physical_location);
        if (!name && param.mode == ParameterMode::In) continue;
        auto input = name.value_or("auto"), out = input;
        if (input == "push" || input == "push=>pop" || input == "push=>discard" || input == "reserve=>pop") {
            if ((input == "push=>discard" && param.mode != ParameterMode::In) ||
                (input == "reserve=>pop" && param.mode != ParameterMode::Out)) return invalid();
            input = out = "stack";
        } else if (const auto sep = input.find("=>"); sep != input.npos) {
            out = input.substr(sep + 2);
            input = input.substr(0, sep);
            if (input.empty() || out.empty() || out.find("=>") != out.npos) return invalid();
        }
        auto& arg = call.arguments[i];
        const auto* automatic = arg.pieces.size() == 1 ? &arg.pieces.front() : nullptr;
        if (param.mode != ParameterMode::In) {
            output[i] = manual_piece(module, subtarget, abi, param.type, out, automatic);
            if (!output[i]) return invalid();
        }
        if (param.mode == ParameterMode::In && input == "auto") continue;
        const auto part = manual_piece(module, subtarget, abi, param.type, input, automatic);
        if (param.mode != ParameterMode::Out && !part) return invalid();
        if (!part || !automatic || part->location.kind != LocationKind::Register ||
            physical_register(part->location.reg) != physical_register(automatic->location.reg))
            arg.shadows.clear();
        arg.pieces.clear();
        arg.indirect = false;
        if (param.mode != ParameterMode::Out) {
            arg.pieces.push_back(*part);
            arg.indirect = part->indirect_value_bits != 0;
        }
        arg.value = abi_value_for(module, param.type, subtarget.target(), abi);
    }

    // Reserve fixed cells (including unmodified model placements) first.
    // An input and output of the same cell can share one pointer or slot.
    struct Cell {
        ValuePiece* piece;
        ValuePiece* shared;
        std::size_t size, align;
        bool named, lifo;
    };
    std::vector<Cell> slots;
    std::set<unsigned> inputs, results_used, unnamed;
    bool unnamed_stack = false;
    if (signature.variadic) {
        const auto active = [&](const auto& feature) { return subtarget.has_feature(feature); };
        const auto reachable = [&](const AbiRule& rule) {
            return rule.variadic_arguments && rule.variadic_functions &&
                (!rule.argument_limit || signature.parameters.size() < rule.argument_limit) &&
                std::ranges::all_of(rule.required_features, active) &&
                std::ranges::none_of(rule.forbidden_features, active);
        };
        unnamed_stack = std::ranges::find(abi.stack_order, AbiStackRegion::ArgumentSpills) != abi.stack_order.end() ||
            std::ranges::any_of(abi.rules, [&](const AbiRule& r) {
                const auto fallback = r.failure_override ? r.failure : abi.argument_register_failure;
                return reachable(r) && r.action != AbiRuleAction::Ignore &&
                       (r.action == AbiRuleAction::Stack || fallback != AbiRegisterFailure::Error);
            });
        for (const auto& bank : abi.banks) {
            if (!std::ranges::any_of(abi.rules, [&](const AbiRule& rule) {
                return reachable(rule) && (rule.bank == bank.canonical_name || rule.padding_bank == bank.canonical_name ||
                    std::ranges::find(rule.merge_banks, bank.canonical_name) != rule.merge_banks.end());
            })) continue;
            for (auto i = abi_cursor_count(call.named_cursors, bank.cursor); i < bank.arguments.size(); ++i) {
                if (const auto unit = physical_register(bank.arguments[i])) unnamed.insert(*unit);
                for (const auto& shadow : abi.variadic_shadows) {
                    if (!shadow.unnamed_arguments || shadow.source_bank != bank.canonical_name) continue;
                    const auto target = std::ranges::find(abi.banks, shadow.target_bank, &AbiRegisterBank::canonical_name);
                    if (target != abi.banks.end() && i < target->arguments.size())
                        if (const auto unit = physical_register(target->arguments[i])) unnamed.insert(*unit);
                }
            }
        }
        if (const auto unit = physical_register(abi.variadic_count_register)) unnamed.insert(*unit);
    }
    const auto track = [&](ValuePiece& p, bool incoming, bool named, bool manual,
                           std::size_t align, ValuePiece* shared = nullptr, bool lifo = false) {
        if (p.location.kind == LocationKind::Register) {
            const auto unit = physical_register(p.location.reg);
            return unit && !(incoming && manual && named && unnamed.contains(*unit)) &&
                   (incoming ? inputs : results_used).insert(*unit).second;
        }
        if (pops && (!incoming || (shared && !shared->indirect_value_bits))) return false;
        const auto size = (std::max<unsigned>(p.carrier_bits, p.value_bits) + 7U) / 8U;
        slots.push_back({&p, shared, size, align, named && manual, lifo});
        return true;
    };
    for (std::size_t i = 0; i < call.arguments.size(); ++i) {
        auto& arg = call.arguments[i];
        const bool fixed = i < signature.parameters.size();
        const auto spelling = fixed ? manual_register(signature.parameters[i].physical_location) : std::nullopt;
        const bool manual = spelling.has_value();
        const bool lifo = spelling && (spelling->starts_with("push") || *spelling == "reserve=>pop");
        const auto align = std::max<unsigned>(1, arg.value.alignment_bits / 8);
        auto* out = fixed && output[i] ? &*output[i] : nullptr;
        for (auto& p : arg.pieces) {
            const bool shared = out && p.location.kind == out->location.kind &&
                (p.location.kind == LocationKind::Stack ? p.location.stack_offset == out->location.stack_offset :
                    p.indirect_value_bits && out->indirect_value_bits &&
                    physical_register(p.location.reg) == physical_register(out->location.reg)) &&
                p.indirect_value_bits == out->indirect_value_bits;
            if (!track(p, true, fixed, manual, p.indirect_value_bits ? 8 : manual ? align : 1,
                       shared ? out : nullptr, lifo)) return invalid();
            if (shared) out = nullptr;
        }
        for (auto& p : arg.shadows) if (!track(p, true, fixed, false, 1)) return invalid();
        if (out && !track(*out, out->indirect_value_bits != 0, true, manual,
                          out->indirect_value_bits ? 8 : align, nullptr, lifo)) return invalid();
    }
    for (auto& result : layout.results) for (auto& p : result.pieces)
        if (!track(p, result.indirect, true, manual_register(signature.result_location).has_value(),
                   result.indirect ? 8 : std::max<unsigned>(1, result.value.alignment_bits / 8))) return invalid();

    // Replacing an automatic stack value can remove its last stack
    // slot. Keep model home/spill space and the named variadic prefix.
    if (!call.register_spill_size)
        call.used_stack_size = std::max(base, call.variadic_stack_offset);
    std::stable_partition(slots.begin(), slots.end(), [&](const Cell& cell) {
        return cell.piece->location.stack_offset != unallocated_stack_offset;
    });
    std::vector<std::pair<std::size_t, std::size_t>> occupied;
    auto lifo_end = base;
    for (auto& cell : slots) {
        const auto fixed = cell.piece->location.stack_offset != unallocated_stack_offset;
        auto offset = fixed ? cell.piece->location.stack_offset : cell.lifo ? lifo_end : base;
        for (;;) {
            if (!fixed) offset = (offset + cell.align - 1) & ~(cell.align - 1);
            if (offset % cell.align != 0 || offset + cell.size > INT32_MAX) return invalid();
            const auto collision = std::ranges::find_if(occupied, [&](auto range) {
                return offset < range.second && range.first < offset + cell.size;
            });
            if (collision == occupied.end()) break;
            if (fixed) return invalid();
            offset = collision->second;
        }
        const auto end = offset + cell.size;
        if (unnamed_stack && cell.named && end > call.variadic_stack_offset) return invalid();
        if (cell.lifo) lifo_end = end;
        occupied.emplace_back(offset, end);
        cell.piece->location.stack_offset = offset;
        if (cell.shared) cell.shared->location.stack_offset = offset;
        call.used_stack_size = std::max(call.used_stack_size, end);
        call.outgoing_area_alignment = std::max(call.outgoing_area_alignment, cell.align);
    }
    const auto alignment = call.outgoing_area_alignment;
    call.outgoing_area_size = (call.used_stack_size + alignment - 1) & ~(alignment - 1);
    if (call.outgoing_area_size > INT32_MAX) return invalid();
    if (outputs) *outputs = std::move(output);
    return classified;
}

} // namespace cross::aarch64
