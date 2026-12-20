// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/backend.hpp"

#include "backend/native/call_interfaces.hpp"
#include "common/options.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_transform.hpp"
#include "model/model.hpp"
#include "target/backend.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/native_backend.hpp"
#include "target/subtarget.hpp"
#include "target/tail_transport.hpp"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>

namespace cross::mips {
namespace {

// A musttail in a naked body jumps to the callee without the GOT and hands
// it the stack that the naked function's callers provide.
void check_naked_tails(const mir::ManagedFunction& function, const hir::Module& module,
                       const Subtarget& subtarget, const CompilerOptions& options,
                       Diagnostics& diagnostics) {
    const auto& entity = module.function(function.source);
    const auto own = detail::entry_layout(module, subtarget, options, entity);
    const auto* own_abi = detail::managed_abi_model(module, entity, subtarget, options);
    if (!own) return;
    for (const auto& block : function.blocks) {
        const auto& terminator = block.terminator;
        if (terminator.kind != mir::TerminatorKind::IndirectBranch || !terminator.value ||
            !terminator.successors.empty()) continue;
        const auto& value = function.values[terminator.value->value];
        if (value.kind != mir::ValueKind::FunctionAddress || !value.callee) continue;
        const auto& callee = module.function(*value.callee);
        if (detail::got_symbol(pic_model(subtarget, options), module,
                               machine::SymbolOperand{callee.link_symbol, 0, true, std::nullopt, callee.id})) {
            diagnostics.error(terminator.location,
                              "a naked function cannot reach symbols through the GOT under -mabicalls");
            continue;
        }
        if (!terminator.naked_must_tail) continue;
        const auto theirs = detail::entry_layout(module, subtarget, options, callee);
        if (!theirs) continue;
        const auto* transport = detail::managed_abi_model(module, callee, subtarget, options);
        auto outgoing = theirs->call;
        outgoing.outgoing_area_alignment =
            detail::interface_stack_alignment(*theirs, *transport, detail::abi_model(callee.abi));
        const auto failure = tail_stack_failure(*own_abi, own->call, 0, *transport, outgoing, 0);
        if (!failure.empty())
            diagnostics.error(terminator.location, "musttail in a naked function cannot reach '" +
                                                       callee.source_name + "': " + std::string(failure));
    }
}

// Verify the selected jump still reads the original address. A PIC
// transfer may first copy that address to the ABI call-target register.
bool valid_indirect_transfer(const machine::Function& function, const machine::Instruction& call) {
    if (call.operands.empty() || !call.local_program) return true;
    const auto* target = std::get_if<machine::RegisterOperand>(&call.operands.front());
    if (!target) return true;
    const auto unit = [&](machine::Register reg) -> std::optional<unsigned> {
        if (reg.kind == machine::RegisterKind::Physical) return reg.id;
        if (auto storage = machine::storage_register(function, reg.id)) return storage->value;
        return std::nullopt;
    };
    const auto input = unit(target->value);
    if (!input || *input >= 32) return false;
    std::bitset<32> carrying;
    carrying.set(*input);
    for (const auto& word : *call.local_program) {
        const auto opcode = decode_opcode(word.opcode);
        const auto reads_target = [&](machine::Register reg) {
            const auto id = unit(reg);
            return id && *id < carrying.size() && carrying.test(*id);
        };
        if (opcode == (call.tail_transfer ? Opcode::LateJr : Opcode::LateJalr)) {
            return word.uses.size() == 1 && reads_target(word.uses.front());
        }
        const bool copy = opcode == Opcode::LateMove && word.uses.size() == 1 &&
            word.defs.size() == 1 && reads_target(word.uses.front());
        for (const auto* writes : {&word.defs, &word.clobbers}) for (auto reg : *writes) {
            if (const auto id = unit(reg); id && *id < carrying.size()) carrying.reset(*id);
        }
        if (copy) {
            if (const auto id = unit(word.defs.front()); id && *id < carrying.size()) carrying.set(*id);
        }
    }
    return false;
}

unsigned type_bits(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Pointer) return hir::pointer_bits(module, type.address_space);
    if (type.kind == hir::Type::Kind::Record && type.record) {
        return static_cast<unsigned>(std::min<std::uint64_t>(
            module.record(*type.record).size * 8U,
            std::numeric_limits<unsigned>::max()));
    }
    if ((type.kind == hir::Type::Kind::Array ||
         type.kind == hir::Type::Kind::Vector) && type.element) {
        return type_bits(module, *type.element) * type.lanes;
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

// Keep native GPRs and ABI pieces doubleword-sized. Only the MIR expansion
// uses words when the CPU lacks a doubleword arithmetic instruction.
bool expand_missing_doubleword_arithmetic(mir::ManagedModule& module,
                                           hir::Module& hir,
                                           const Subtarget& subtarget,
                                           const CompilerOptions& options,
                                           Diagnostics& diagnostics) {
    if (!subtarget.has_feature(Feature::Mips3) || release6(subtarget) ||
        (subtarget.has_instruction(Instruction::Dmult) &&
         subtarget.has_instruction(Instruction::Dmultu) &&
         subtarget.has_instruction(Instruction::Ddiv) &&
         subtarget.has_instruction(Instruction::Ddivu))) return true;
    using B = mir::BinaryOperation;
    const auto missing = [&](const mir::ManagedValue& value) {
        if (value.kind != mir::ValueKind::Binary ||
            type_bits(hir, value.type) != 64) return false;
        switch (value.binary) {
        case B::Multiply:
        case B::SignedMultiplyHigh: return !subtarget.has_instruction(Instruction::Dmult);
        case B::UnsignedMultiplyHigh: return !subtarget.has_instruction(Instruction::Dmultu);
        case B::SignedDivide:
        case B::SignedRemainder: return !subtarget.has_instruction(Instruction::Ddiv);
        case B::UnsignedDivide:
        case B::UnsignedRemainder: return !subtarget.has_instruction(Instruction::Ddivu);
        default: return false;
        }
    };
    auto word_target = subtarget.target();
    word_target.selected_integer_bits = [](const Subtarget&) { return 32U; };
    const auto words = resolve_subtarget(word_target, options, diagnostics);
    if (!words) return false;
    auto expansion_options = options;
    // The digit algorithm is introduced after MIR's software CLZ lowering.
    expansion_options.wide_digit_division &=
        subtarget.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32).has_value();
    bool changed = false;
    for (auto& function : module.functions) {
        if (std::ranges::any_of(function.values, missing))
            changed |= mir::expand_wide_integers(function, hir, *words, diagnostics,
                                                expansion_options);
    }
    return (!changed || mir::verify(module, hir, diagnostics)) && diagnostics.errors() == 0;
}

// Whether a manual location (`reg`, `*reg`, or `A=>B`) names the register
// `name` names or one sharing its storage.
bool names_register(const TargetInfo& target, std::string_view location,
                    std::string_view name) {
    const auto* reserved = find_register(target, name);
    for (std::size_t begin = 0; begin <= location.size();) {
        const auto end = std::min(location.find("=>", begin), location.size());
        auto part = location.substr(begin, end - begin);
        begin = end + 2;
        if (part.starts_with('*')) part.remove_prefix(1);
        const auto* entry = find_register(target, part);
        if (part == name ||
            (entry && reserved && entry->storage == reserved->storage)) {
            return true;
        }
    }
    return false;
}

// A selected data base reserves its register: an ABI that carries
// arguments or results in it and a manual location that names it are
// errors. Clobber lists cannot name it, because it is compiler-owned.
void check_data_base_registers(const hir::Module& module,
                               const Subtarget& subtarget,
                               const CompilerOptions& options,
                               Diagnostics& diagnostics) {
    const auto& target = subtarget.target();
    for (const auto& base : options.data_bases) {
        const auto reserved = [&](SourceLocation location,
                                  std::string_view what) {
            diagnostics.error(location,
                              std::string(what) + " names '" + base.base +
                                  "', the base register of data_base '" +
                                  base.name + "'");
        };
        const auto check_abi = [&](SourceLocation location, AbiId id) {
            const auto* abi = find_abi(target, id);
            if (abi && abi_carries_register(target, *abi, base.base)) {
                diagnostics.error(
                    location, "ABI '" + abi->canonical_name +
                                  "' carries arguments or results in '" +
                                  base.base + "', the base register of "
                                  "data_base '" + base.name + "'");
            }
        };
        for (const auto& function : module.functions) {
            check_abi(function.location, function.abi);
            if (function.result_location &&
                names_register(target, *function.result_location, base.base)) {
                reserved(function.location, "the result location");
            }
            for (const auto& parameter : function.parameters) {
                if (parameter.physical_location &&
                    names_register(target, *parameter.physical_location,
                                   base.base)) {
                    reserved(parameter.location, "the parameter location");
                }
            }
        }
        // The private convention of the compilation, chosen as
        // managed_abi_model chooses it.
        if (!options.private_abi) continue;
        const unsigned carrier_bits =
            subtarget.has_feature(Feature::Mips3) ? 64U : 32U;
        for (const auto& abi : model_registry().abis()) {
            if (abi.architecture == target.architecture &&
                abi.address_bits == subtarget.abi_info().address_bits &&
                abi.private_carrier_bits == carrier_bits &&
                abi_carries_register(target, abi, base.base)) {
                diagnostics.command_error(
                    "the private ABI '" + abi.canonical_name +
                    "' carries arguments or results in '" + base.base +
                    "', the base register of data_base '" + base.name +
                    "'; use -fno-private-abi");
            }
        }
    }
}

bool unsupported_interface_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Record) {
        return !type.record || !module.record(*type.record).complete ||
               module.record(*type.record).size > 8191U;
    }
    if (type.kind == hir::Type::Kind::Vector) {
        return type.scalable || !type.element || !type.lanes ||
               type_bits(module, *type.element) > 8191U * 8U / type.lanes;
    }
    const bool integer128 = type.kind == hir::Type::Kind::Builtin &&
                            (type.builtin == BuiltinType::I128 ||
                             type.builtin == BuiltinType::U128);
    return type.kind == hir::Type::Kind::Array ||
           (type_bits(module, id) > 64 && !integer128);
}

class Backend final : public TargetBackend {
public:
    native::JumpTableCosts dispatch_costs(const Subtarget& subtarget,
                                         const CompilerOptions& options, unsigned address_bits) const override {
        return jump_table_costs(subtarget, options, address_bits);
    }

    std::string_view architecture() const override { return "mips"; }

    native::MachineNames machine_names() const override {
        return mips::machine_names();
    }

    bool validate_hir(const hir::Module& hir_module,
                      const Subtarget& subtarget,
                      const CompilerOptions& options,
                      Diagnostics& diagnostics) const override {
        for (const auto& function : hir_module.functions) {
            if (!function.definition || function.naked || function.ownership == hir::BodyOwnership::Discarded) continue;
            const auto* abi = model_registry().find_abi(function.abi);
            for (const auto name : {"at", "t9", "f0", "f1", "f2", "f3", "f4", "f5"}) {
                if (register_reserved(subtarget.target(), options, *abi, name)) {
                    diagnostics.error(function.location, "reserved register '" + std::string(name) +
                        "' is required by the emitter's fixed staging registers");
                }
            }
        }
        if (subtarget.object_format() != ObjectFormat::Elf) {
            diagnostics.command_error(
                "the first MIPS backend slice supports ELF object targets only");
        }
        // The ABI's address model and the triple's ELF class must agree: the
        // object class follows the address width, which a mips64 triple
        // names, so a mismatch would mislabel every object.
        const bool wide_triple =
            subtarget.target().address_bits(options.target) > 32;
        const bool wide_abi = subtarget.abi_info().address_bits > 32;
        if (wide_abi && !wide_triple) {
            diagnostics.command_error(
                "the MIPS '" + std::string(subtarget.abi()) +
                "' ABI has 64-bit addresses and needs a mips64/mips64el "
                "target triple");
        }
        if (!wide_abi && wide_triple) {
            diagnostics.command_error(
                "the MIPS '" + std::string(subtarget.abi()) +
                "' ABI has 32-bit addresses and cannot be selected for a "
                "mips64 target triple; use -mabi=x, -mabi=n64, or a "
                "mips/mipsel triple");
        }
        if (wide_abi && !subtarget.has_feature(Feature::Mips3)) {
            diagnostics.command_error(
                "the MIPS '" + std::string(subtarget.abi()) +
                "' ABI needs the 64-bit MIPS III register file; select a "
                "MIPS III or later CPU");
        }
        if (wide_abi && subtarget.has_feature(Feature::SingleFloat)) {
            diagnostics.command_error(
                "the MIPS '" + std::string(subtarget.abi()) +
                "' ABI is defined on a 64-bit FPU; -msingle-float is not a "
                "supported combination");
        }
        // The R10000 workaround retries LL/SC loops with branch-likely
        // forms, which an option that removes them would silently drop.
        if (subtarget.has_feature(Feature::FixR10000) &&
            !subtarget.has_feature(Feature::BranchLikely)) {
            diagnostics.command_error(
                "-mfix-r10000 requires branch-likely instructions");
        }
        if (pic_model(subtarget, options) != PicModel::None) {
            // -fpic and -fpie imply -mabicalls, as on MIPS GNU/Linux, but
            // not over an explicit -mno-abicalls (whose source is the flag,
            // where a -march CPU's default names the CPU).
            const auto abicalls = options.resolved_options.find("m.abicalls");
            if (!subtarget.has_feature(Feature::AbiCalls) &&
                abicalls != options.resolved_options.end() &&
                abicalls->second.origin == OptionOrigin::CommandLine &&
                abicalls->second.source.starts_with('-')) {
                diagnostics.command_error(
                    "MIPS position-independent code needs -mabicalls");
            }
            if (elf_abi_tag(subtarget.abi_info()) != ElfAbiTag::Default) {
                diagnostics.command_error(
                    "-mabicalls code is not defined for the '" +
                    std::string(subtarget.abi()) + "' ABI");
            }
            for (const auto& base : options.data_bases) {
                if (base.base == "gp") {
                    diagnostics.command_error(
                        "data_base '" + base.name +
                        "' uses $gp, which holds the GOT pointer of -mabicalls code");
                }
            }
        }
        if (options.code_model == CodeModel::Large) {
            // The large model materializes complete 64-bit symbol addresses
            // and calls through a register; it has no meaning for a 32-bit
            // address ABI, whose sym32 addresses are already complete.
            if (subtarget.abi_info().address_bits <= 32) {
                diagnostics.command_error(
                    "the large code model applies only to 64-bit address MIPS ABIs such as n64");
            }
        } else if (options.code_model == CodeModel::Tiny) {
            if (!release6(subtarget))
                diagnostics.command_error("the MIPS tiny code model needs Release 6 PC-relative instructions");
        } else if (options.code_model != CodeModel::Small) {
            diagnostics.command_error("MIPS supports the small, large, and tiny code models");
        }
        if (subtarget.has_feature(Feature::Mips16) ||
            subtarget.has_feature(Feature::MicroMips)) {
            diagnostics.command_error(
                "MIPS16 and microMIPS encodings are registered but not lowered yet");
        }
        if (subtarget.has_feature(Feature::Vfpu)) {
            diagnostics.command_error(
                "Allegrex VFPU is registered but awaits overlapping scalar/vector/matrix register lowering");
        }
        for (const auto& object : hir_module.objects) {
            if (object.is_thread_local &&
                (object.tls_model == "local-dynamic" ||
                 object.tls_model == "global-dynamic")) {
                diagnostics.error(
                    object.location,
                    "TLS model '" + object.tls_model +
                        "' requires a hidden resolver call; standalone Cross supports call-free static TLS models instead");
            }
        }
        check_data_base_registers(hir_module, subtarget, options,
                                  diagnostics);
        for (const auto& function : hir_module.functions) {
            // A per-function [[abi(...)]] selects transport, never the data
            // model: a 32-bit-address ABI on a 64-bit-address module would
            // classify its pointer channels as words.
            if (const auto* entry = find_abi(subtarget.target(), function.abi);
                entry && entry->address_bits != hir_module.address_bits) {
                diagnostics.error(
                    function.location,
                    "the MIPS '" + entry->canonical_name +
                        "' ABI has a different address width than the "
                        "compilation ABI; mixed address models are not "
                        "supported");
            }
            if (!function.naked && hir::manual_interface(function)) {
                const auto signature = hir::call_signature(hir_module, function.id, std::nullopt);
                if (const auto* abi = find_abi(subtarget.target(), function.abi)) {
                    (void)detail::classify_signature_layout(hir_module, subtarget, *signature,
                        *abi, {}, &diagnostics, function.location);
                }
            }
            // A naked body writes its result register itself, which may
            // hold the result in a wider mode.
            if (function.result_location && function.naked) {
                const auto* view = find_register(subtarget.target(),
                                                 *function.result_location);
                const auto bits = hir_module.type(function.result_type).kind ==
                                          hir::Type::Kind::Pointer
                                      ? hir_module.address_bits
                                      : type_bits(hir_module,
                                                  function.result_type);
                if (!view || std::none_of(
                                 view->instruction_scalar_modes.begin(),
                                 view->instruction_scalar_modes.end(),
                                 [&](const RegisterEntry::ScalarMode& mode) {
                                     return mode.bits >= bits;
                                 })) {
                    diagnostics.error(
                        function.location,
                        "a naked MIPS result location must name one "
                        "register that carries the result type");
                }
            }
            if (unsupported_interface_type(hir_module,
                                           function.result_type)) {
                diagnostics.error(
                    function.location,
                    "MIPS native function results require integers through 128 "
                    "bits, other scalars through 64 bits, or fixed aggregates "
                    "through 8191 bytes");
            }
            for (const auto& parameter : function.parameters) {
                if (unsupported_interface_type(hir_module, parameter.type)) {
                    diagnostics.error(
                        parameter.location,
                        "MIPS native parameters require integers through 128 "
                        "bits, other scalars through 64 bits, or fixed "
                        "aggregates through 8191 bytes");
                }
            }
        }
        return diagnostics.errors() == 0;
    }

    mir::RawModule lower_raw(const hir::Module&, const Subtarget&,
                             Diagnostics&) const override {
        return {};
    }

    std::optional<unsigned> call_transport(const hir::Module& module, const Subtarget& subtarget,
                                           const CompilerOptions& options,
                                           const hir::Function& callee) const override {
        return mips::call_transport(module, callee, subtarget, options);
    }

    std::vector<std::optional<std::string>> abi_endpoint_registers(
        const hir::Module& module, const Subtarget& subtarget,
        const hir::Function& function) const override {
        std::vector<std::optional<std::string>> placed(function.parameters.size() + 1);
        const auto* abi = detail::abi_model(function.abi);
        const auto layout = abi ? detail::classify_managed_interface(module, function, subtarget, *abi)
                                : std::nullopt;
        if (!layout) return placed;
        const auto single = [](const auto& assignment) -> std::optional<std::string> {
            if (assignment.indirect || assignment.pieces.size() != 1 ||
                assignment.pieces.front().location.kind != LocationKind::Register)
                return std::nullopt;
            return assignment.pieces.front().location.reg;
        };
        // An `out` or `inout` parameter travels as its channel's address.
        for (const auto& argument : layout->call.arguments)
            if (argument.argument_index < function.parameters.size() && argument.shadows.empty() &&
                function.parameters[argument.argument_index].mode == ParameterMode::In)
                placed[argument.argument_index] = single(argument);
        if (!layout->results.empty()) placed.back() = single(layout->results.front());
        return placed;
    }

    mir::AssemblyBundle emit_raw_assembly(
        const mir::RawModule&, const mir::ManagedModule& managed,
        const hir::Module& hir_module, const Subtarget&,
        const CompilerOptions&, Diagnostics& diagnostics) const override {
        mir::AssemblyBundle result;
        // The shared data emitter owns sink objects through this bundle,
        // including when the patch value itself is managed Machine IR.
        std::unordered_set<std::uint32_t> collected;
        for (const auto& function : managed.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::PatchValue ||
                    !value.patch_sink || !collected.insert(value.patch_id).second) continue;
                const auto bits = type_bits(hir_module, value.type);
                if (bits != 8 && bits != 16 && bits != 32 && bits != 64) {
                    diagnostics.error(value.location,
                                      "MIPS patch sink has no contiguous "
                                      "scalar field");
                    continue;
                }
                result.object_definitions.insert(
                    value.patch_sink->object.value);
                result.patch_relocations.push_back({
                    *value.patch_sink,
                    ".Lcross.patch.value." +
                        std::to_string(value.patch_id) + ".end",
                    bits / 8});
            }
        }
        return result;
    }

    mir::InterfaceRegisters interface_registers() const override {
        return mips::interface_registers;
    }

    bool prepare_managed(mir::ManagedModule& managed_module,
                         hir::Module& hir_module,
                         const Subtarget& subtarget,
                         const CompilerOptions& options,
                         Diagnostics& diagnostics) const override {
        for (const auto& function : managed_module.functions) {
            if (hir_module.function(function.source).naked)
                check_naked_tails(function, hir_module, subtarget, options, diagnostics);
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::Call || value.callee ||
                    !value.call_signature) {
                    continue;
                }
                const auto& signature =
                    hir_module.type(*value.call_signature).function;
                for (const auto& base : options.data_bases) {
                    const auto* abi =
                        signature ? find_abi(subtarget.target(), signature->abi)
                                  : nullptr;
                    if (abi && abi_carries_register(subtarget.target(), *abi,
                                                    base.base)) {
                        diagnostics.error(
                            value.location,
                            "ABI '" + abi->canonical_name +
                                "' carries arguments or results in '" +
                                base.base + "', the base register of "
                                "data_base '" + base.name + "'");
                    }
                }
                if (signature && hir::manual_interface(*signature)) {
                    if (const auto* abi = find_abi(subtarget.target(), signature->abi)) {
                        (void)detail::classify_signature_layout(hir_module, subtarget, *signature,
                            *abi, {}, &diagnostics, value.location);
                    }
                    for (const auto& base : options.data_bases) {
                        const auto uses_base = [&](const auto& name) {
                            return name && names_register(subtarget.target(), *name, base.base);
                        };
                        if (uses_base(signature->result_location) ||
                            std::ranges::any_of(signature->parameters, [&](const auto& p) {
                                return uses_base(p.physical_location);
                            }))
                            diagnostics.error(value.location, "manual MIPS function-pointer endpoint names the "
                                "base register of data_base '" + base.name + "'");
                    }
                }
            }
        }
        if (diagnostics.errors() != 0) return false;
        // A dynamic function to which every call passes the same constant
        // reads the constant instead of the parameter, which the cleanup
        // folds into its body; its own calls may then pass constants in
        // turn, and its interface may drop the parameter.
        for (unsigned round = 0;
             options.ipa_ra && options.private_abi && round < 4 &&
             native::propagate_call_constants(managed_module, hir_module, options.call_interfaces.get());
             ++round) {
            CompilerOptions cleanup_options = options;
            cleanup_options.inline_functions = false;
            cleanup_options.inline_unit_limit = 0;
            cleanup_options.ipa_cp_clone = false;
            mir::optimize(managed_module, hir_module, subtarget, cleanup_options, diagnostics);
            if (!mir::verify(managed_module, hir_module, diagnostics, options.jobs)) return false;
        }
        if (mir::schedule_loop_test_loads(managed_module, hir_module, subtarget, options) &&
            !mir::verify(managed_module, hir_module, diagnostics, options.jobs)) {
            return false;
        }
        // MIPS registered ABIs, including Cross's internal convention, are
        // interpreted directly during frame/call lowering. No ABI name is
        // hard-coded and no LLVM convention ID is involved.
        //
        // MIPS III couples a 32-bit address model to 64-bit integer
        // registers. Keep source-width loop control, but carry reusable wide
        // induction views in MIR so each u64 consumer does not re-extend the
        // same value in the native backend.
        if (options.ivopts && hir_module.address_bits < 64 &&
            subtarget.has_feature(Feature::Mips3)) {
            (void)mir::promote_native_induction_views(
                managed_module, hir_module, 64, options.jobs);
            if (!mir::verify(managed_module, hir_module, diagnostics, options.jobs)) {
                return false;
            }
        }
        if (!expand_missing_doubleword_arithmetic(managed_module, hir_module,
                                                  subtarget, options, diagnostics)) {
            return false;
        }
        // Calls and returns place records from and into memory themselves;
        // the debug serializers' compilers pass records their own way.
        bool boundaries = false;
        if (options.emit != EmitKind::LlvmTextDebug &&
            options.emit != EmitKind::GimpleTextDebug &&
            options.emit != EmitKind::GimpleRtlTextDebug) {
            for (auto& function : managed_module.functions) {
                if (expand_scalar_conversions(function, hir_module, subtarget)) {
                    boundaries = true;
                    if (!subtarget.has_feature(Feature::Mips2))
                        (void)mir::expand_wide_integers(function, hir_module, subtarget, diagnostics, options);
                    else if (subtarget.has_feature(Feature::SingleFloat))
                        (void)mir::lower_bit_operations(function, hir_module, subtarget);
                }
                boundaries = lower_register_record_values(function, hir_module, subtarget,
                                                            options, diagnostics) || boundaries;
                boundaries = lower_register_record_arguments(function, hir_module, subtarget,
                                                               options, diagnostics) || boundaries;
                boundaries = mir::lower_record_boundaries(function, hir_module,
                                                          subtarget.target()) ||
                             boundaries;
                boundaries = lower_record_parameter_storage(function, hir_module, subtarget,
                                                             options) || boundaries;
            }
            adopt_tail_contracts(managed_module, hir_module, subtarget, options);
            if (plan_dynamic_interfaces(managed_module, hir_module, subtarget, options)) {
                for (auto& function : managed_module.functions) {
                    const auto& entity = hir_module.function(function.source);
                    std::uint64_t budget = 0;
                    for (const auto& [name, cost] : entity.dynamic_save_budget)
                        if (detail::physical_register_id(name)->value >= detail::fpr_physical_base)
                            budget = budget ? std::min(budget, cost) : cost;
                    if (budget)
                        boundaries |= mir::place_private_floating_operations(
                            function, managed_module, hir_module, subtarget, options, budget);
                }
            }
        }
        if (boundaries && !mir::verify(managed_module, hir_module, diagnostics, options.jobs)) return false;
        return diagnostics.errors() == 0;
    }

    std::optional<mir::ManagedAssembly> incremental_assembly(
        mir::ManagedModule& managed, hir::Module& hir, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo& debug, Diagnostics& diagnostics) const override {
        return incremental_managed_assembly(*this, managed, hir, subtarget, options, debug, diagnostics);
    }

    machine::Module lower_machine(
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options,
        Diagnostics& diagnostics) const override {
        return lower_managed_machine(managed_module, hir_module, subtarget,
                                     options, diagnostics);
    }

    bool verify_machine(const machine::Module& module, const Subtarget& subtarget,
                        const CompilerOptions&,
                        Diagnostics& diagnostics) const override {
        bool valid = true;
        for (const auto& function : module.functions) {
            if (function.frame.program &&
                function.frame.program->stack_pointer !=
                    machine::Register::physical_register(
                        {29}, {static_cast<std::uint16_t>(subtarget.abi_info().address_bits)})) {
                diagnostics.error(function.location,
                                  "MIPS frame program must use SP in the address mode");
                valid = false;
            }
            const auto verify_instruction = [&](const auto& verify, const machine::Instruction& instruction) -> void {
                    if (instruction.local_program) {
                        for (const auto& word : *instruction.local_program) verify(verify, word);
                    }
                    if (instruction.kind == machine::InstructionKind::Call &&
                        !valid_indirect_transfer(function, instruction)) {
                        diagnostics.error(instruction.location, "MIPS indirect transfer does not read the selected call target");
                        valid = false;
                    }
                    if (instruction.kind == machine::InstructionKind::Target &&
                        !describe_opcode(instruction.opcode)) {
                        diagnostics.error(
                            instruction.location,
                            "MIPS Machine IR contains unknown target opcode " +
                                std::to_string(instruction.opcode.value));
                        valid = false;
                    }
                    const auto opcode = decode_opcode(instruction.opcode);
                    const bool aggregate =
                        opcode == Opcode::AggregateLoad ||
                        opcode == Opcode::AggregateStore ||
                        opcode == Opcode::AggregateIndexedLoad;
                    const bool unaligned =
                        opcode == Opcode::UnalignedLoadSigned ||
                        opcode == Opcode::UnalignedLoadUnsigned ||
                        opcode == Opcode::UnalignedStore;
                    if (aggregate || unaligned) {
                        const bool store = opcode == Opcode::AggregateStore ||
                                           opcode == Opcode::UnalignedStore;
                        const bool has_value =
                            store ? !instruction.uses.empty()
                                  : instruction.defs.size() == 1;
                        const auto value = !has_value ? machine::Register{}
                                           : store ? instruction.uses.back()
                                                   : instruction.defs.front();
                        const bool memory_value =
                            value.kind == machine::RegisterKind::Virtual &&
                            value.id <
                                function.virtual_register_classes.size() &&
                            function.virtual_register_classes[value.id] ==
                                machine::VirtualRegisterClass::Memory;
                        if (!has_value || instruction.operands.empty() ||
                            !instruction.may_load || !instruction.may_store ||
                            (store && (!instruction.defs.empty() ||
                                       !instruction.has_side_effects)) ||
                            memory_value != aggregate || value.mode.bits == 0 ||
                            (aggregate && value.mode.bits % 8U != 0) ||
                            (unaligned &&
                             (value.mode.bits > 64 ||
                              instruction.uses.size() != (store ? 2U : 1U)))) {
                            diagnostics.error(instruction.location,
                                              "invalid MIPS memory-transfer "
                                              "instruction or value class");
                            valid = false;
                        }
                    }
                    const bool frame_opcode =
                        opcode == Opcode::FrameAdjust || opcode == Opcode::FrameCopy ||
                        opcode == Opcode::FrameSave || opcode == Opcode::FrameRestore;
                    if (frame_opcode != instruction.frame_effect.has_value()) {
                        diagnostics.error(instruction.location,
                                          "MIPS frame opcode and effects disagree");
                        valid = false;
                        return;
                    }
                    if (!frame_opcode)
                        return;
                    const auto& effect = *instruction.frame_effect;
                    const auto expected = opcode == Opcode::FrameAdjust
                                              ? machine::FrameOperation::AdjustStack
                                          : opcode == Opcode::FrameCopy
                                              ? machine::FrameOperation::CopyBase
                                          : opcode == Opcode::FrameSave
                                              ? machine::FrameOperation::Save
                                              : machine::FrameOperation::Restore;
                    const bool transfers =
                        opcode == Opcode::FrameSave || opcode == Opcode::FrameRestore;
                    if (effect.operation != expected || effect.base.id >= 32 ||
                        effect.base.mode.bits != subtarget.abi_info().address_bits ||
                        (effect.destination && effect.destination->id >= 32) ||
                        effect.update != machine::FrameUpdate::None ||
                        !instruction.clobbers.empty() ||
                        (transfers && effect.transfers.size() != 1) ||
                        std::any_of(
                            effect.transfers.begin(), effect.transfers.end(),
                            [&](const machine::FrameTransfer& transfer) {
                                return transfer.reg.id >= 64 ||
                                       (transfer.reg.mode.bits != 32 &&
                                        transfer.reg.mode.bits != 64) ||
                                       (transfer.reg.id < 32 &&
                                        transfer.reg.mode.bits == 64 &&
                                        !subtarget.has_feature(Feature::Mips3)) ||
                                       (transfer.reg.id >= 32 &&
                                        (!subtarget.has_feature(Feature::HardFloat) ||
                                         (transfer.reg.mode.bits == 64 &&
                                          (!subtarget.has_feature(Feature::Mips2) ||
                                           subtarget.has_feature(Feature::SingleFloat)))));
                            })) {
                        diagnostics.error(instruction.location,
                                          "illegal selected MIPS frame instruction");
                        valid = false;
                    }
                };
            machine::for_each_instruction(function, [&](const auto& instruction) {
                verify_instruction(verify_instruction, instruction);
            });
            if (function.frame.program) {
                for (const auto* boundary : {&function.frame.program->before_prologue,
                                             &function.frame.program->after_prologue}) {
                    for (const auto& instruction : *boundary) verify_instruction(verify_instruction, instruction);
                }
            }
        }
        return valid;
    }

    bool prints_final_machine_layout() const override { return true; }

    mir::ManagedAssembly emit_machine_assembly(machine::Module& machine_module,
                                      const mir::ManagedModule& managed_module,
                                      const hir::Module& hir_module,
                                      const Subtarget& subtarget,
                                      const CompilerOptions& options,
                                      Diagnostics& diagnostics) const override {
        return emit_managed_machine_assembly(machine_module, managed_module, hir_module,
                                             subtarget, options, diagnostics);
    }

    mir::ManagedAssembly emit_machine_assembly_with_debug(
        machine::Module& machine_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo& debug,
        Diagnostics& diagnostics) const override {
        return emit_managed_machine_assembly(machine_module, managed_module, hir_module,
                                             subtarget, options, diagnostics, &debug);
    }
};

} // namespace

const TargetBackend& backend() {
    static const Backend result;
    return result;
}

} // namespace cross::mips
