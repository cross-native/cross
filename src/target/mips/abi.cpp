// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/abi.hpp"
#include "middle/abi_value.hpp"
#include "middle/shrink_wrap.hpp"
#include "model/model.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

bool is_address_value(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Pointer ||
           (type.kind == hir::Type::Kind::Builtin &&
            type.builtin == BuiltinType::Label);
}

bool is_aggregate(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return (type.kind == hir::Type::Kind::Record && type.record && module.record(*type.record).complete) ||
           (type.kind == hir::Type::Kind::Vector && !type.scalable);
}

bool is_vector(const hir::Module& module, hir::TypeId id) {
    return module.type(id).kind == hir::Type::Kind::Vector;
}

bool returns_twice_or_interrupt(const hir::Function& entity) {
    const auto special = [](const cross::FunctionDecl* declaration) {
        return declaration && (declaration->attribute("returns_twice") ||
                               declaration->attribute("interrupt"));
    };
    return special(entity.definition) ||
           std::any_of(entity.declarations.begin(), entity.declarations.end(),
                       special);
}

// Whether direct calls of a function defined here may keep what its
// compiled body leaves unchanged: a dynamic one, and one with a registered
// ABI that no other definition may replace, since the code is not
// position-independent and the function is not weak or naked, and that
// returns once.
bool summarized(const hir::Function& entity, bool position_independent) {
    return !returns_twice_or_interrupt(entity) &&
           (entity.abi_contract == hir::AbiContract::Dynamic ||
            (!position_independent && !entity.weak && !entity.naked));
}

// Every argument and result piece travels in a register, so the interface
// uses no frame-relative incoming or result storage.
bool register_interface(const SignatureLayout& layout) {
    const auto in_register = [](const ValuePiece& piece) {
        return piece.location.kind == LocationKind::Register;
    };
    return std::all_of(layout.call.arguments.begin(),
                       layout.call.arguments.end(),
                       [&](const auto& assignment) {
                           return std::all_of(assignment.pieces.begin(),
                                              assignment.pieces.end(),
                                              in_register);
                       }) &&
           std::all_of(layout.results.begin(), layout.results.end(),
                       [&](const auto& result) {
                           return !result.indirect &&
                                  std::all_of(result.pieces.begin(),
                                              result.pieces.end(),
                                              in_register);
                       });
}

machine::IntegerMode mode_for(const hir::Module& module, hir::TypeId id) {
    return {static_cast<std::uint16_t>(type_bits(module, id))};
}

unsigned storage_size(const hir::Module& module, hir::TypeId id,
                      const TargetInfo& target) {
    const auto size = hir::layout_size(module, id, target).value_or(0);
    return size <= std::numeric_limits<unsigned>::max() ? static_cast<unsigned>(size) : 0U;
}

const AbiEntry* abi_model(AbiId id) {
    const auto* abi = model_registry().find_abi(id);
    return abi && abi->architecture == "mips" ? abi : nullptr;
}

const AbiRegisterBank* abi_bank(const AbiEntry& abi, std::string_view name) {
    const auto found = std::find_if(
        abi.banks.begin(), abi.banks.end(),
        [&](const AbiRegisterBank& bank) { return bank.canonical_name == name; });
    return found == abi.banks.end() ? nullptr : &*found;
}

// Whether calls under `abi` may change the register `name`; with
// -mabicalls also its pic_call_clobbers.
bool abi_clobbers(const AbiEntry& abi, std::string_view name, bool pic) {
    if (abi.no_caller) return true;
    const auto contains = [&](const std::vector<std::string>& names) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    return !contains(abi.call_preserved_views) &&
        (contains(abi.call_clobbers) || (pic && contains(abi.pic_call_clobbers)));
}

bool call_changes(const hir::Module& module, const machine::Instruction& call, std::string_view name) {
    const auto signature = hir::call_signature(module, call.direct_callee, call.call_signature);
    const auto* callee = call.direct_callee ? &module.function(*call.direct_callee) : nullptr;
    const bool uses_abi = !callee || (callee->naked
        ? callee->returns_twice() : !managed_fully_custom(module, *callee));
    const auto* abi = uses_abi ? abi_model(signature->abi) : nullptr;
    const auto lists = [&](const auto& names) { return std::ranges::find(names, name) != names.end(); };
    return lists(signature->clobbers) || (abi && lists(abi->call_clobbers));
}

unsigned gpr_preserved_view_bits(const AbiEntry& abi, std::string_view name,
                                 unsigned register_bits) {
    return std::ranges::find(abi.call_preserved_views, name) != abi.call_preserved_views.end()
        ? register_bits : preserved_integer_bits(abi, register_bits);
}

// Only a definition with [[variadic(...)]] bindings stores incoming registers.
bool binds_variadic_state(const hir::Function& entity) {
    return entity.variadic && !entity.variadic_bindings.empty();
}

// Whether a definition binds a state of `kind`, also as a field of a record
// state: the home bank serves cursor addresses and the save area
// register-save addresses.
bool binds_variadic_kind(const hir::Function& entity, const AbiEntry& abi,
                         AbiVariadicStateKind kind) {
    const auto is = [&](AbiStateId state) {
        return state.value < abi.variadic_states.size() &&
               abi.variadic_states[state.value].kind == kind;
    };
    return binds_variadic_state(entity) &&
           std::any_of(entity.variadic_bindings.begin(),
                       entity.variadic_bindings.end(),
                       [&](const hir::VariadicBinding& binding) {
                           return is(binding.state) ||
                                  std::any_of(binding.fields.begin(),
                                              binding.fields.end(),
                                              [&](const auto& field) {
                                                  return is(field.state);
                                              });
                       });
}

namespace {

bool lifo_endpoint(std::string_view name) {
    return name == "push" || name == "push=>pop" || name == "push=>discard" || name == "reserve=>pop";
}

} // namespace

// A single spelling serves both directions. In a pair only the endpoint
// for the requested direction is live.
std::optional<std::string_view> manual_endpoint(const hir::Parameter& parameter, bool output) {
    if (!parameter.physical_location || *parameter.physical_location == "auto" ||
        parameter.mode == (output ? ParameterMode::In : ParameterMode::Out))
        return std::nullopt;
    const std::string_view name = *parameter.physical_location;
    if (lifo_endpoint(name)) return "stack";
    const auto split = name.find("=>");
    if (split == name.npos) return name;
    return output ? name.substr(split + 2) : name.substr(0, split);
}

// The register in which a planned function returns the final cell of its
// parameter `index` instead of storing it through the channel.
std::optional<std::string_view> planned_output(const hir::Function& entity,
                                               std::size_t index) {
    if (entity.naked && index < entity.parameters.size()) {
        if (const auto endpoint = manual_endpoint(entity.parameters[index], true))
            return endpoint;
    }
    if (!entity.dynamic_registers || index >= entity.dynamic_outputs.size() ||
        entity.dynamic_outputs[index].empty()) {
        return std::nullopt;
    }
    return std::string_view{entity.dynamic_outputs[index]};
}

// Whether a planned function does not read its parameter `index`, which
// its callers then do not pass.
bool planned_unread(const hir::Function& entity, std::size_t index) {
    return entity.dynamic_registers && index < entity.dynamic_unread.size() &&
           entity.dynamic_unread[index];
}

bool returns_cells(const hir::Function& entity) {
    return entity.dynamic_registers &&
           std::any_of(entity.dynamic_outputs.begin(), entity.dynamic_outputs.end(),
                       [](const std::string& name) { return !name.empty(); });
}

// Split an object in address order. The wide-value composer maps these
// offsets to significance order independently of byte order.
std::vector<ValuePiece> stack_words(unsigned bits, unsigned word, std::size_t base) {
    std::vector<ValuePiece> pieces;
    for (unsigned offset = 0; offset < bits; offset += word) {
        const auto width = std::min(word, bits - offset);
        pieces.push_back({{LocationKind::Stack, {}, base + offset / 8U}, offset, width, width});
    }
    return pieces;
}

// A stack-only rule gives the whole scalar a single slot. Keep that
// placement, but transfer a software double as two words on a 32-bit CPU.
static void split_stack_floats(CallLayout& call, const Subtarget& subtarget) {
    if (subtarget.has_feature(Feature::HardFloat)) return;
    const auto word = subtarget.selected_integer_bits();
    for (auto& arg : call.arguments) {
        if (arg.indirect || arg.value.mode.kind != ScalarKind::Floating ||
            arg.value.mode.bits <= word || arg.pieces.size() != 1) continue;
        const auto& piece = arg.pieces.front();
        if (piece.location.kind == LocationKind::Stack && piece.value_bits == arg.value.mode.bits &&
            piece.carrier_bits == piece.value_bits)
            arg.pieces = stack_words(piece.value_bits, word, piece.location.stack_offset);
    }
}

std::optional<ManagedSignatureLayout> base_interface(
    const hir::Module& module, const hir::Function& entity,
    const Subtarget& cpu, const AbiEntry& abi) {
    const auto& subtarget = cpu.translation();
    if (!entity.naked && hir::manual_interface(entity)) {
        auto classified = classify_signature_layout(module, subtarget,
            *hir::call_signature(module, entity.id, std::nullopt), abi);
        if (!classified) return std::nullopt;
        return std::move(classified.layout);
    }
    std::vector<AbiValue> arguments;
    arguments.reserve(entity.parameters.size());
    for (const auto& parameter : entity.parameters) {
        arguments.push_back(abi_value_for(
            module, parameter.type, subtarget.target(), abi,
            parameter.mode == ParameterMode::In
                ? ValueTransport::Direct : ValueTransport::ByReference));
    }
    std::vector<AbiValue> results;
    if (!is_void(module, entity.result_type)) {
        results.push_back(abi_value_for(
            module, entity.result_type, subtarget.target(), abi));
    }
    auto classified = entity.variadic
        ? classify_variadic_signature(abi, arguments, results, entity.parameters.size(),
                                      subtarget.enabled_features())
        : classify_signature(abi, arguments, results, subtarget.enabled_features());
    if (!classified) return std::nullopt;
    split_stack_floats(classified.layout.call, subtarget);
    return ManagedSignatureLayout{std::move(classified.layout), {}};
}

std::optional<ManagedSignatureLayout> classify_managed_interface(
    const hir::Module& module, const hir::Function& entity,
    const Subtarget& subtarget, const AbiEntry& abi) {
    auto layout = base_interface(module, entity, subtarget, abi);
    if (layout) apply_dynamic_plan(module, entity, *layout);
    return layout;
}

bool managed_fully_custom(const hir::Module& module, const hir::Function& entity) {
    return !entity.naked && hir::fully_custom(module, entity);
}

const AbiEntry* managed_abi_model(const hir::Module& module,
                                  const hir::Function& function,
                                  const Subtarget& subtarget,
                                  const CompilerOptions& options) {
    if (options.private_abi && !function.dynamic_registered_abi && !hir::manual_interface(function) &&
        function.abi_contract == hir::AbiContract::Dynamic) {
        // The model marks one candidate per address model and carrier width.
        // Its address width must match because the shared ABI interpreter
        // sizes pointer and by-reference channels from it; carriers follow
        // the native GPR width.
        const unsigned carrier_bits =
            subtarget.has_feature(Feature::Mips3) ? 64U : 32U;
        const auto& compilation = subtarget.abi_info();
        for (const auto& candidate : model_registry().abis()) {
            if (candidate.architecture != compilation.architecture ||
                candidate.address_bits != compilation.address_bits ||
                candidate.private_carrier_bits != carrier_bits) {
                continue;
            }
            const auto& abi = subtarget.abi_variant(candidate);
            // Private transport is an optimization, not permission to
            // reject a signature supported by its resolved source ABI.
            // Classify the complete interface (including hidden result
            // channels) before committing, using the same model and
            // resolved ISA facts at caller and callee. An abicalls call
            // needs $t9 for the callee's address.
            // Always test the unmodified layout. Reassigning its arguments
            // later must not change which base ABI a direct call uses.
            const auto layout = base_interface(module, function, subtarget, abi);
            if (!layout) break;
            const auto used = [&](std::string_view name) {
                if (layout_uses_register(*layout, name)) return true;
                // FR=0 names a double by its even register alone.
                if (!paired_fprs(subtarget)) return false;
                const auto id = fpr_id(name);
                if (!id || id->value % 2U == 0) return false;
                const auto even = fpr_name({id->value - 1U});
                const auto paired = [&](const ValuePiece& piece) {
                    return piece.location.kind == LocationKind::Register &&
                           piece.location.reg == even && piece.carrier_bits == 64;
                };
                for (const auto& arg : layout->call.arguments) {
                    if (std::ranges::any_of(arg.pieces, paired) ||
                        std::ranges::any_of(arg.shadows, paired)) return true;
                }
                return std::ranges::any_of(layout->results, [&](const auto& result) {
                    return std::ranges::any_of(result.pieces, paired);
                });
            };
            if (std::ranges::any_of(options.fixed_registers, used) ||
                std::ranges::any_of(options.reserved_registers, used) ||
                std::ranges::any_of(compilation.reserved_registers, used) ||
                std::ranges::any_of(abi.reserved_registers, used)) break;
            if (pic_model(subtarget, options) == PicModel::None || !used("t9")) {
                return &abi;
            }
            break;
        }
    }
    return abi_model(function.abi);
}

// The bits of GPR `reg` that `function` keeps for its callers, as they
// assume: what its ABI preserves, and for a planned function what its
// private ABI preserves, the stack pointer and (for doubleword addresses)
// the frame pointer whole, and the others only as far as its calls keep
// them (unpreserve_planned).
std::uint16_t kept_register_bits(const hir::Module& module, const Subtarget& subtarget,
                                 const CompilerOptions& options,
                                 const machine::Function& function,
                                 machine::PhysicalRegisterId reg) {
    const auto& entity = module.function(function.source);
    const auto register_bits = static_cast<std::uint16_t>(subtarget.integer_register_bits());
    if (managed_fully_custom(module, entity)) return register_bits;
    if (!entity.dynamic_registers) {
        return static_cast<std::uint16_t>(
            gpr_preserved_view_bits(*abi_model(function.abi), gpr_name(reg), register_bits));
    }
    if (keeps_whole(entity, gpr_name(reg), module.address_bits == 32)) return register_bits;
    auto kept = static_cast<std::uint16_t>(preserved_integer_bits(
        *managed_abi_model(module, entity, subtarget, options), register_bits));
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& view : instruction.call_preserved_views) {
                if (view.id == reg.value) kept = std::min(kept, view.mode.bits);
            }
        }
    }
    return kept;
}

RegisterUnits endpoint_units(const Subtarget& subtarget, std::string_view name, unsigned bits) {
    RegisterUnits result;
    if (const auto id = physical_register_id(name)) {
        result.set(id->value);
        if (id->value >= fpr_physical_base && bits == 64 && paired_fprs(subtarget))
            result.set(id->value ^ 1U);
    }
    return result;
}

std::optional<ValuePiece> scalar_endpoint(const Subtarget& subtarget, const AbiValue& value,
                                         std::string_view name) {
    const auto bits = value.mode.bits;
    const bool floating = value.mode.kind == ScalarKind::Floating;
    const auto* view = find_register(subtarget.target(), name);
    const auto id = physical_register_id(name);
    if (subtarget.has_feature(Feature::Rsp) && value.mode.kind == ScalarKind::Vector &&
        bits == 128 && view && view->feature == "rsp" && id && id->value >= fpr_physical_base)
        return ValuePiece{{LocationKind::Register, std::string(name), 0}, 0, bits, bits};
    if (!view || !id || view->hard_scalar_modes.empty() || bits == 0 ||
        (floating ? !colorable_floating(subtarget, bits) : bits > subtarget.selected_integer_bits()) ||
        (!floating && value.mode.kind != ScalarKind::Integer && value.mode.kind != ScalarKind::Pointer) ||
        floating != (id->value >= fpr_physical_base) ||
        (floating && id->value % 2U && (bits == 64 ? paired_fprs(subtarget) : !odd_single_fprs(subtarget))))
        return std::nullopt;
    return ValuePiece{{LocationKind::Register, std::string(name), 0}, 0, bits, bits};
}

RegisterUnits manual_writes(const Subtarget& subtarget, const hir::Module& module,
                            const hir::Function& entity) {
    RegisterUnits writable;
    const auto add = [&](std::string_view name, unsigned bits) {
        writable |= endpoint_units(subtarget, name, bits);
    };
    for (const auto& name : entity.clobbers) add(name, 32);
    if (entity.result_location) add(*entity.result_location, type_bits(module, entity.result_type));
    for (const auto& p : entity.parameters)
        if (const auto name = manual_endpoint(p, true)) add(*name, type_bits(module, p.type));
    return writable;
}

bool named_endpoint(const std::optional<std::string>& spelling) {
    return spelling && *spelling != "auto";
}

namespace {

bool stack_endpoint(std::string_view name) {
    return name == "stack" || name.starts_with("stack+");
}

std::optional<ValuePiece> addressed_endpoint(const Subtarget& subtarget, const AbiEntry& abi,
                                            const AbiValue& value, std::string_view name) {
    auto piece = scalar_endpoint(subtarget, AbiValue{ScalarMode::pointer(
        static_cast<std::uint16_t>(abi.address_bits))}, name);
    if (piece) piece->indirect_value_bits = value.mode.bits;
    return piece;
}

// Overlay after classification so fixed placements never compact the model's
// argument cursors. Memory slots reserve bytes, register channels reserve
// physical units, and each register phase has its own occupancy.
bool overlay_manual_locations(const hir::Module& module, const Subtarget& subtarget,
    const AbiEntry& abi, const hir::FunctionSignature& signature, ManagedSignatureLayout& layout,
    Diagnostics* diagnostics, SourceLocation location) {
    const auto fail = [&](SourceLocation at, std::string_view message) {
        if (diagnostics) diagnostics->error(at, std::string(message));
        return false;
    };

    const auto accepts_unnamed = [&](const AbiRule& rule) {
        return signature.variadic && rule.variadic_arguments && rule.variadic_functions &&
            (!rule.argument_limit || signature.parameters.size() < rule.argument_limit) &&
            std::ranges::all_of(rule.required_features, [&](const auto& feature) {
                return subtarget.has_feature(feature);
            }) &&
            std::ranges::none_of(rule.forbidden_features, [&](const auto& feature) {
                return subtarget.has_feature(feature);
            });
    };
    const bool unnamed_stack = signature.variadic &&
        (std::ranges::any_of(abi.rules, [&](const AbiRule& rule) {
            if (!accepts_unnamed(rule) || rule.action == AbiRuleAction::Ignore) return false;
            const auto failure = rule.failure_override ? rule.failure : abi.argument_register_failure;
            return rule.action == AbiRuleAction::Stack || failure != AbiRegisterFailure::Error;
        }) || std::ranges::find(abi.stack_order, AbiStackRegion::ArgumentSpills) != abi.stack_order.end());
    RegisterUnits unnamed;
    for (const auto& bank : abi.banks) {
        const bool reachable = std::ranges::any_of(abi.rules, [&](const AbiRule& rule) {
            return accepts_unnamed(rule) &&
                (rule.bank == bank.canonical_name || rule.padding_bank == bank.canonical_name ||
                 std::ranges::find(rule.merge_banks, bank.canonical_name) != rule.merge_banks.end());
        });
        if (!reachable) continue;
        const auto first = abi_cursor_count(layout.call.named_cursors, bank.cursor);
        for (auto index = first; index < bank.arguments.size(); ++index) {
            unnamed |= endpoint_units(subtarget, bank.arguments[index], bank.register_bits);
            for (const auto& shadow : abi.variadic_shadows) {
                if (shadow.unnamed_arguments && shadow.source_bank == bank.canonical_name) {
                    const auto* target = abi_bank(abi, shadow.target_bank);
                    if (target && index < target->arguments.size())
                        unnamed |= endpoint_units(subtarget, target->arguments[index], target->register_bits);
                }
            }
        }
    }

    const auto count = signature.variadic
        ? endpoint_units(subtarget, abi.variadic_count_register, abi.variadic_count_bits)
        : RegisterUnits{};

    using Range = std::pair<std::size_t, std::size_t>;
    std::vector<Range> stack;
    auto& call = layout.call;
    const auto base = call.argument_stack_base_size;
    const auto reserve_automatic = [&](const auto& assignment) {
        for (const auto& piece : assignment.pieces) {
            if (piece.location.kind != LocationKind::Stack) continue;
            const auto begin = piece.location.stack_offset;
            stack.emplace_back(begin, begin + (piece.carrier_bits + 7U) / 8U);
        }
    };
    struct Slot {
        std::string_view name;
        std::size_t size;
        std::size_t alignment;
        SourceLocation location;
        bool lifo;
        std::size_t offset{};
    };
    std::vector<Slot> slots;
    const auto add_stack = [&](std::string_view name, const AbiValue& value, SourceLocation at, bool lifo = false) {
        if (stack_endpoint(name)) {
            const auto alignment = std::clamp((value.alignment_bits + 7U) / 8U, 1U, abi.stack_alignment);
            slots.push_back({name, (value.mode.bits + 7U) / 8U, alignment, at, lifo});
        }
    };
    const auto shares_stack_slot = [](const hir::Parameter& parameter, std::string_view name) {
        return name.starts_with("stack+") || *parameter.physical_location == "push=>pop" ||
            parameter.physical_location->find("=>") == std::string::npos;
    };
    for (std::size_t index = 0; index < signature.parameters.size(); ++index) {
        const auto& parameter = signature.parameters[index];
        if (!named_endpoint(parameter.physical_location)) {
            reserve_automatic(call.arguments[index]);
            continue;
        }
        const auto& name = *parameter.physical_location;
        if ((name == "push=>pop" && parameter.mode != ParameterMode::InOut) ||
            (name == "push=>discard" && parameter.mode != ParameterMode::In) ||
            (name == "reserve=>pop" && parameter.mode != ParameterMode::Out))
            return fail(parameter.location, "MIPS LIFO endpoint disagrees with parameter mode");
        const auto value = abi_value_for(module, parameter.type, subtarget.target(), abi);
        const auto input = manual_endpoint(parameter, false);
        const auto output = manual_endpoint(parameter, true);
        if (input) add_stack(*input, value, parameter.location, lifo_endpoint(name));
        const bool shared = input && output && *input == *output && shares_stack_slot(parameter, *input);
        if (output && !shared) add_stack(*output, value, parameter.location, lifo_endpoint(name));
    }
    for (const auto& result : layout.results) {
        if (named_endpoint(signature.result_location))
            add_stack(*signature.result_location, result.value, location);
        else
            reserve_automatic(result);
    }
    if (signature.stack_cleanup == "callee" && (signature.variadic || !slots.empty()))
        return fail(location, "MIPS manual stack endpoints require caller stack cleanup");

    const auto align = [](std::size_t value, std::size_t alignment) {
        return (value + alignment - 1) / alignment * alignment;
    };
    auto lifo_next = base;
    for (const bool fixed : {true, false}) {
        for (auto& slot : slots) {
            if ((slot.name != "stack") != fixed) continue;
            auto offset = align(slot.lifo ? lifo_next : base, slot.alignment);
            if (fixed) {
                const auto digits = slot.name.substr(6);
                std::size_t relative{};
                const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), relative);
                if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size() ||
                    relative > std::numeric_limits<std::int32_t>::max() - base)
                    return fail(slot.location, "invalid MIPS manual stack endpoint offset");
                offset = base + relative;
                if (offset % slot.alignment)
                    return fail(slot.location, "MIPS manual stack endpoint offset is not naturally aligned");
            }
            for (;;) {
                if (!slot.size || offset > std::numeric_limits<std::int32_t>::max() - slot.size ||
                    align(offset + slot.size, std::max(call.outgoing_area_alignment, slot.alignment)) >
                        std::numeric_limits<std::int32_t>::max())
                    return fail(slot.location, "MIPS manual stack endpoint range overflows");
                const auto end = offset + slot.size;
                if (unnamed_stack && end > call.variadic_stack_offset)
                    return fail(slot.location, "manual endpoint overlaps the unnamed stack argument area");
                const auto collision = std::ranges::find_if(stack, [&](Range range) {
                    return offset < range.second && range.first < end;
                });
                if (collision == stack.end()) {
                    stack.emplace_back(offset, end);
                    slot.offset = offset;
                    if (slot.lifo) lifo_next = end;
                    call.used_stack_size = std::max(call.used_stack_size, end);
                    call.outgoing_area_alignment = std::max(call.outgoing_area_alignment, slot.alignment);
                    break;
                }
                if (fixed) return fail(slot.location, "overlapping MIPS manual stack endpoints");
                offset = align(collision->second, slot.alignment);
            }
        }
    }
    if (!slots.empty())
        call.outgoing_area_size = align(call.used_stack_size, call.outgoing_area_alignment);

    const auto direct_pieces = [&](const AbiValue& value, const ValuePiece& piece) {
        std::vector<ValuePiece> pieces{piece};
        if (piece.location.kind != LocationKind::Stack || value.mode.kind != ScalarKind::Integer ||
            value.mode.bits <= subtarget.selected_integer_bits())
            return pieces;
        pieces.clear();
        const auto word = subtarget.selected_integer_bits();
        for (unsigned offset = 0; offset < value.mode.bits; offset += word) {
            const auto bits = static_cast<std::uint16_t>(std::min(word, value.mode.bits - offset));
            pieces.push_back({{LocationKind::Stack, {}, piece.location.stack_offset + offset / 8U},
                              static_cast<std::uint16_t>(offset), bits, bits});
        }
        return pieces;
    };
    std::size_t next_slot = 0;
    const auto place = [&](std::string_view name, const AbiValue& value) -> std::optional<ValuePiece> {
        if (stack_endpoint(name)) {
            return ValuePiece{{LocationKind::Stack, {}, slots[next_slot++].offset}, 0,
                              value.mode.bits, value.mode.bits};
        }
        if (name.starts_with('*')) return addressed_endpoint(subtarget, abi, value, name.substr(1));
        if (subtarget.has_feature(Feature::Rsp) && value.mode.kind == ScalarKind::Vector)
            return scalar_endpoint(subtarget, value, name);
        if (value.mode.kind == ScalarKind::Aggregate || value.mode.kind == ScalarKind::Vector) {
            const auto word = static_cast<std::uint16_t>(subtarget.selected_integer_bits());
            if (value.mode.bits > word || !value.mode.bits) return std::nullopt;
            auto piece = scalar_endpoint(subtarget, AbiValue{ScalarMode::integer(word)}, name);
            if (piece) piece->value_bits = value.mode.bits;
            return piece;
        }
        return scalar_endpoint(subtarget, value, name);
    };
    RegisterUnits inputs, outputs, writable;
    for (const auto& name : abi.call_clobbers) writable |= endpoint_units(subtarget, name, 32);
    for (const auto& name : abi.call_preserved_views) writable &= ~endpoint_units(subtarget, name, 32);
    for (const auto& name : signature.clobbers) writable |= endpoint_units(subtarget, name, 32);
    if (subtarget.has_feature(Feature::Rsp) && named_endpoint(signature.result_location))
        writable |= endpoint_units(subtarget, *signature.result_location, type_bits(module, signature.result_type));
    const auto occupy = [&](const ValuePiece& piece, bool input, bool manual, SourceLocation at) {
        const auto units = endpoint_units(subtarget, piece.location.reg, piece.carrier_bits);
        auto& occupied = input ? inputs : outputs;
        if (input && manual && (units & count).any())
            return fail(at, "manual endpoint overlaps the variadic count register");
        if (input && manual && (units & unnamed).any())
            return fail(at, "manual endpoint overlaps an unnamed argument register");
        if ((occupied & units).any())
            return fail(at, input ? "overlapping MIPS input registers" : "overlapping MIPS output registers");
        if (!input && manual && (units & ~writable).any())
            return fail(at, "manual MIPS output register is preserved by the selected ABI");
        occupied |= units;
        return true;
    };

    // Reserve fixed shadows first so an endpoint is checked against a
    // later parameter's shadow as well as an earlier one's.
    const auto retains_shadows = [](const hir::Parameter& parameter, const ArgumentAssignment& argument) {
        return !named_endpoint(parameter.physical_location) ||
            (argument.pieces.size() == 1 && argument.pieces.front().location.kind == LocationKind::Register &&
             manual_endpoint(parameter, false) == argument.pieces.front().location.reg);
    };
    RegisterUnits fixed_shadows;
    if (signature.variadic) {
        for (std::size_t index = 0; index < signature.parameters.size(); ++index) {
            const auto& argument = call.arguments[index];
            if (!retains_shadows(signature.parameters[index], argument)) continue;
            for (const auto& shadow : argument.shadows)
                fixed_shadows |= endpoint_units(subtarget, shadow.location.reg, shadow.carrier_bits);
        }
    }
    layout.manual_outputs.resize(signature.parameters.size());
    for (std::size_t index = 0; index < signature.parameters.size(); ++index) {
        const auto& parameter = signature.parameters[index];
        auto& argument = call.arguments[index];
        const bool manual = named_endpoint(parameter.physical_location);
        if (manual) {
            const auto keep_automatic = signature.variadic && retains_shadows(parameter, argument);
            auto original = std::move(argument.pieces);
            argument.value = abi_value_for(module, parameter.type, subtarget.target(), abi);
            argument.indirect = false;
            argument.pieces.clear();
            if (!keep_automatic) argument.shadows.clear();
            argument.stack_size = argument.stack_alignment = 0;
            const auto input = manual_endpoint(parameter, false);
            const auto output = manual_endpoint(parameter, true);
            if (input) {
                const auto piece = place(*input, argument.value);
                if (!piece) return fail(parameter.location, "manual MIPS input requires a compatible location");
                argument.pieces = keep_automatic ? std::move(original) : direct_pieces(argument.value, *piece);
                argument.indirect = piece->indirect_value_bits != 0;
                if (piece->location.kind == LocationKind::Stack) {
                    argument.stack_size = (piece->carrier_bits + 7U) / 8U;
                    argument.stack_alignment = slots[next_slot - 1].alignment;
                }
            }
            if (output) {
                const bool shared = input && *input == *output &&
                    (input->starts_with('*') || shares_stack_slot(parameter, *input));
                auto piece = shared ? std::optional{argument.pieces.front()} : place(*output, argument.value);
                if (shared && piece->location.kind == LocationKind::Stack)
                    piece->value_bits = piece->carrier_bits = argument.value.mode.bits;
                if (!piece) return fail(parameter.location, "manual MIPS output requires a compatible location");
                const bool address = piece->indirect_value_bits != 0;
                if (!(shared && address) && !occupy(*piece, address, true, parameter.location)) return false;
                layout.manual_outputs[index] = std::move(piece);
            }
        }
        for (const auto& piece : argument.pieces) {
            if (manual && (fixed_shadows & endpoint_units(subtarget, piece.location.reg, piece.carrier_bits)).any())
                return fail(parameter.location, "manual endpoint overlaps a fixed variadic shadow register");
            if (!occupy(piece, true, manual, parameter.location)) return false;
        }
        for (const auto& shadow : argument.shadows)
            if (!occupy(shadow, true, false, parameter.location)) return false;
    }
    for (auto& result : layout.results) {
        const bool manual = named_endpoint(signature.result_location);
        if (manual) {
            const auto piece = place(*signature.result_location, result.value);
            if (!piece) return fail(location, "manual MIPS result requires a compatible location");
            const bool keep_automatic = signature.variadic && !result.indirect &&
                result.pieces.size() == 1 && piece->location.kind == LocationKind::Register &&
                result.pieces.front().location.reg == piece->location.reg && !piece->indirect_value_bits;
            result.indirect = piece->indirect_value_bits != 0;
            result.indirect_result_reg.clear();
            if (!keep_automatic) result.pieces = direct_pieces(result.value, *piece);
            result.stack_size = result.stack_alignment = 0;
        }
        for (const auto& piece : result.pieces) {
            if (manual && result.indirect &&
                (fixed_shadows & endpoint_units(subtarget, piece.location.reg, piece.carrier_bits)).any())
                return fail(location, "manual endpoint overlaps a fixed variadic shadow register");
            if (!occupy(piece, result.indirect, manual, location)) return false;
        }
        if (result.indirect && !result.indirect_result_reg.empty()) {
            const ValuePiece echo{{LocationKind::Register, result.indirect_result_reg}, 0,
                                  static_cast<std::uint16_t>(abi.address_bits),
                                  static_cast<std::uint16_t>(abi.address_bits)};
            if (!occupy(echo, false, false, location)) return false;
        }
    }
    return true;
}

} // namespace

// The classification of a signature under `abi`, with the call's actual
// argument types when given (a variadic call classifies its whole list).
ManagedSignatureClassification classify_signature_layout(
    const hir::Module& module, const Subtarget& cpu,
    const hir::FunctionSignature& entity, const AbiEntry& abi,
    std::span<const hir::TypeId> actual_types, Diagnostics* diagnostics,
    SourceLocation location) {
    const auto& subtarget = cpu.translation();
    std::vector<AbiValue> arguments;
    const auto count = actual_types.empty() ? entity.parameters.size()
                                            : actual_types.size();
    arguments.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto type = actual_types.empty()
                              ? entity.parameters[index].type
                              : actual_types[index];
        const bool fixed = index < entity.parameters.size();
        const auto transport =
            fixed && entity.parameters[index].mode != ParameterMode::In
                ? ValueTransport::ByReference
                : ValueTransport::Direct;
        arguments.push_back(abi_value_for(module, type, subtarget.target(),
                                          abi, transport));
    }
    std::vector<AbiValue> results;
    if (!is_void(module, entity.result_type)) {
        results.push_back(abi_value_for(module, entity.result_type,
                                        subtarget.target(), abi));
    }
    auto automatic = entity.variadic
        ? classify_variadic_signature(abi, arguments, results, entity.parameters.size(),
                                      subtarget.enabled_features())
        : classify_signature(abi, arguments, results, subtarget.enabled_features());
    if (!automatic && automatic.error_in_results && !entity.variadic &&
        named_endpoint(entity.result_location)) {
        // An explicit result can replace an unavailable model result. No
        // hidden model input exists to reserve in this case.
        automatic = classify_signature(abi, arguments, {}, subtarget.enabled_features());
        if (automatic) {
            ReturnAssignment result;
            result.value = results.front();
            result.mode = result.value.mode;
            automatic.layout.results.push_back(std::move(result));
        }
    }
    if (!automatic && automatic.error_in_results && diagnostics) {
        diagnostics->error(location, "ABI '" + abi.canonical_name +
            "' cannot place the result of type '" + hir::type_name(module, entity.result_type) + "'");
    }
    ManagedSignatureClassification classified{{std::move(automatic.layout), {}},
        automatic.error, automatic.error_value, automatic.error_in_results};
    if (classified && hir::manual_interface(entity)) {
        const bool valid = overlay_manual_locations(module, subtarget, abi, entity,
                                                    classified.layout, diagnostics, location);
        if (!valid) classified.error = ClassificationError::InvalidScalarMode;
    }
    if (classified) split_stack_floats(classified.layout.call, subtarget);
    return classified;
}

// A naked function's interface. When every endpoint has a location, each
// parameter, which is `in`, and the result travel in the register that it
// names, and nothing travels on the stack; otherwise the ABI places the
// automatic endpoints and the unnamed arguments.
std::optional<SignatureLayout> naked_signature_layout(
    const hir::Module& module, const Subtarget& subtarget,
    const AbiEntry& abi, const hir::FunctionSignature& signature,
    std::span<const hir::TypeId> actual_types) {
    const auto automatic = [](const std::optional<std::string>& location) {
        return !location || *location == "auto";
    };
    if (signature.variadic ||
        std::ranges::any_of(signature.parameters, [&](const auto& p) { return automatic(p.physical_location); }) ||
        (!is_void(module, signature.result_type) && automatic(signature.result_location))) {
        auto classified = classify_signature_layout(module, subtarget, signature, abi, actual_types);
        if (!classified) return std::nullopt;
        return SignatureLayout(std::move(classified.layout));
    }
    const auto piece = [&](hir::TypeId type, std::string_view location)
        -> std::optional<ValuePiece> {
        const auto id = physical_register_id(location);
        const auto bits = module.type(type).kind == hir::Type::Kind::Pointer
                              ? module.address_bits
                              : type_bits(module, type);
        if (subtarget.has_feature(Feature::Rsp) && is_vector(module, type))
            return scalar_endpoint(subtarget, abi_value_for(module, type, subtarget.target(), abi), location);
        if (!id || id->value == 0 || bits == 0 || bits > 64) {
            return std::nullopt;
        }
        const bool floating = id->value >= fpr_physical_base;
        // One GPR holds the value only if the CPU's GPRs are that wide.
        if (!floating && bits > (subtarget.has_feature(Feature::Mips3) ? 64U : 32U)) {
            return std::nullopt;
        }
        ValuePiece result;
        result.location.reg =
            std::string(floating ? fpr_name(*id) : gpr_name(*id));
        result.value_bits = static_cast<std::uint16_t>(bits);
        result.carrier_bits =
            static_cast<std::uint16_t>(floating ? bits : bits > 32 ? 64 : 32);
        return result;
    };
    SignatureLayout layout;
    // Its caller's stack is aligned as the ABI aligns it, no further.
    layout.call.outgoing_area_alignment = abi.stack_alignment;
    for (std::size_t index = 0; index < signature.parameters.size(); ++index) {
        const auto& parameter = signature.parameters[index];
        if (!parameter.physical_location) {
            return std::nullopt;
        }
        auto value = piece(parameter.type, *parameter.physical_location);
        if (!value) return std::nullopt;
        ArgumentAssignment assignment;
        assignment.argument_index = index;
        assignment.value =
            abi_value_for(module, parameter.type, subtarget.target(), abi);
        assignment.pieces.push_back(std::move(*value));
        layout.call.arguments.push_back(std::move(assignment));
    }
    if (!is_void(module, signature.result_type)) {
        if (!signature.result_location) return std::nullopt;
        auto value = piece(signature.result_type, *signature.result_location);
        if (!value) return std::nullopt;
        ReturnAssignment result;
        result.value =
            abi_value_for(module, signature.result_type, subtarget.target(), abi);
        result.mode = result.value.mode;
        result.pieces.push_back(std::move(*value));
        layout.results.push_back(std::move(result));
    }
    return layout;
}

bool compatible_result_pieces(const std::vector<ValuePiece>& caller, const std::vector<ValuePiece>& callee) {
    if (caller.size() != callee.size()) return false;
    for (std::size_t index = 0;
         index < caller.size(); ++index) {
        const auto& left = caller[index];
        const auto& right = callee[index];
        if (left.location.kind != right.location.kind ||
            left.location.reg != right.location.reg ||
            left.location.stack_offset != right.location.stack_offset ||
            left.value_bit_offset != right.value_bit_offset ||
            left.value_bits != right.value_bits) {
            return false;
        }
        // When the caller specifies only the value bits, a callee may
        // additionally define the padding in the same GPR.
        if ((left.carrier_bits != right.carrier_bits ||
             left.extension != right.extension || left.promotion != right.promotion) &&
            !(left.location.kind == LocationKind::Register && gpr_id(left.location.reg) &&
              left.extension == AbiExtensionKind::None &&
              left.promotion == AbiExtensionKind::None)) return false;
    }
    return true;
}

std::optional<SignatureLayout> entry_layout(const hir::Module& module, const Subtarget& subtarget,
                                            const CompilerOptions& options, const hir::Function& function) {
    const auto* abi = managed_abi_model(module, function, subtarget, options);
    const auto signature = hir::call_signature(module, function.id, std::nullopt);
    if (!abi || !signature) return std::nullopt;
    if (function.naked) return naked_signature_layout(module, subtarget, *abi, *signature);
    auto layout = classify_managed_interface(module, function, subtarget, *abi);
    if (!layout) return std::nullopt;
    return SignatureLayout(std::move(*layout));
}

// The ABI and layout a call site uses: the callee's managed ABI for a direct
// call, the registered ABI of the pointer type otherwise.
std::optional<std::pair<const AbiEntry*, ManagedSignatureLayout>>
classify_call_site(const hir::Module& module, const Subtarget& subtarget,
                   const CompilerOptions& options,
                   const machine::Instruction& call) {
    const AbiEntry* abi = nullptr;
    std::optional<hir::FunctionSignature> signature;
    if (call.direct_callee) {
        const auto& entity = module.function(*call.direct_callee);
        abi = managed_abi_model(module, entity, subtarget, options);
        signature = hir::call_signature(module, entity.id, std::nullopt);
        if (entity.naked && abi && signature) {
            auto layout = naked_signature_layout(module, subtarget, *abi, *signature,
                                                 call.call_argument_types);
            if (!layout) return std::nullopt;
            return std::pair{abi, ManagedSignatureLayout{std::move(*layout), {}}};
        }
    } else {
        signature =
            hir::call_signature(module, std::nullopt, call.call_signature);
        if (signature) abi = abi_model(signature->abi);
    }
    if (!abi || !signature) return std::nullopt;
    auto classified = classify_signature_layout(
        module, subtarget, *signature, *abi, call.call_argument_types);
    if (!classified) return std::nullopt;
    if (call.direct_callee) {
        apply_dynamic_plan(module, module.function(*call.direct_callee), classified.layout);
    }
    return std::pair{abi, std::move(classified.layout)};
}

// Compiler-selected private transport can change where pieces travel without
// changing the registered stack contract. Any actual stack pieces still
// need the alignment assigned by the transport.
std::uint32_t interface_stack_alignment(const SignatureLayout& layout,
                                        const AbiEntry& transport,
                                        const AbiEntry* registered) {
    if (!registered || registered == &transport)
        return static_cast<std::uint32_t>(layout.call.outgoing_area_alignment);
    std::size_t alignment = registered->stack_alignment;
    for (const auto& argument : layout.call.arguments)
        alignment = std::max(alignment, argument.stack_alignment);
    for (const auto& result : layout.results)
        alignment = std::max(alignment, result.stack_alignment);
    return static_cast<std::uint32_t>(alignment);
}

unsigned effective_piece_offset(const ValuePiece& piece,
                                unsigned value_bits, ByteOrder order) {
    if (order == ByteOrder::Little || piece.value_bits >= value_bits) {
        return piece.value_bit_offset;
    }
    const auto used = static_cast<unsigned>(piece.value_bit_offset) +
                      piece.value_bits;
    return used <= value_bits ? value_bits - used
                              : piece.value_bit_offset;
}

// A scalarized record may have just one carrier while its layout also has
// padding that the ABI does not carry. Its operand is already that carrier.
bool register_record_argument(const hir::Module& module, const machine::Function& function,
                               const machine::Instruction& call, std::size_t index,
                               const ArgumentAssignment& assignment) {
    if (call.call_argument_pieces.empty() || assignment.indirect ||
        assignment.value.transport != ValueTransport::Direct ||
        !is_aggregate(module, call.call_argument_types[index]) ||
        (!call.call_memory_alignments.empty() && call.call_memory_alignments[index] != 0)) return false;
    const auto operands = machine::call_argument_operands(call, index);
    if (operands.count > 1) return operands.count == assignment.pieces.size();
    const auto* source = std::get_if<machine::RegisterOperand>(&call.operands[operands.first]);
    if (!source) return false;
    const auto reg = source->value;
    const bool integer = reg.kind == machine::RegisterKind::Physical ? reg.id < 32
        : function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Integer;
    return integer || (assignment.pieces.size() == 1 && fpr_id(assignment.pieces.front().location.reg));
}

// Whether an argument travels in one register that receives the source
// value unshifted and unconverted, so that one move places it. A word-sized
// integer is sign-canonical in a 64-bit register, as a sign-extending ABI
// piece requires.
bool single_register_argument(const ArgumentAssignment& assignment,
                              bool floating, unsigned value_bits,
                              unsigned source_bits,
                              const Subtarget& subtarget) {
    if (assignment.pieces.size() != 1 || !assignment.shadows.empty() ||
        assignment.pieces.front().location.kind != LocationKind::Register) {
        return false;
    }
    const auto& piece = assignment.pieces.front();
    const bool floating_piece = fpr_id(piece.location.reg).has_value();
    if (floating || (value_bits == 128 && subtarget.has_feature(Feature::Rsp))) return floating_piece;
    if (floating_piece ||
        (source_bits > 32 && !subtarget.has_feature(Feature::Mips3)) ||
        effective_piece_offset(piece, value_bits,
                               subtarget.target().data_layout.byte_order) !=
            0 ||
        piece.value_bits < value_bits) {
        return false;
    }
    return !subtarget.has_feature(Feature::Mips3) ||
        piece.extension == AbiExtensionKind::None ||
        (value_bits <= 32 && piece.carrier_bits == 32 &&
         piece.extension == AbiExtensionKind::Sign);
}

std::optional<ManagedSignatureLayout> MachineLowerer::classify_function_interface(
    const hir::Function& entity, const AbiEntry& abi) const {
    return classify_managed_interface(hir_, entity, subtarget_, abi);
}

} // namespace detail

} // namespace cross::mips
