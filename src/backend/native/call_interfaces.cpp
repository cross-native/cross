// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/call_interfaces.hpp"
#include "middle/mir_fit_cache.hpp"

#include "middle/data_ir.hpp"
#include "common/options.hpp"
#include "target/subtarget.hpp"

#include <algorithm>

namespace cross::native {
namespace {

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

void check_abi(const TargetInfo& target, const DataBaseOptions& base, SourceLocation location, AbiId id,
               Diagnostics& diagnostics) {
    const auto* abi = find_abi(target, id);
    if (abi && abi_carries_register(target, *abi, base.base))
        diagnostics.error(location, "ABI '" + abi->canonical_name + "' carries arguments or results in '" +
                          base.base + "', the base register of data_base '" + base.name + "'");
}

} // namespace

// A selected data base reserves its register: an ABI that carries
// arguments or results in it and a manual location that names it are
// errors. A naked startup function can still initialize the register.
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
        for (const auto& function : module.functions) {
            check_abi(target, base, function.location, function.abi, diagnostics);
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
    }
}

void check_data_base_calls(const mir::ManagedModule& managed, const hir::Module& module, const Subtarget& subtarget,
                           const CompilerOptions& options, Diagnostics& diagnostics) {
    if (options.data_bases.empty()) return;
    const auto& target = subtarget.target();
    for (const auto& function : managed.functions) {
        for (const auto& value : function.values) {
            if (value.kind != mir::ValueKind::Call || value.callee || !value.call_signature) continue;
            const auto& signature = module.type(*value.call_signature).function;
            if (!signature) continue;
            for (const auto& base : options.data_bases) {
                check_abi(target, base, value.location, signature->abi, diagnostics);
                if (!hir::manual_interface(*signature)) continue;
                const auto uses_base = [&](const auto& name) {
                    return name && names_register(target, *name, base.base);
                };
                if (uses_base(signature->result_location) ||
                    std::ranges::any_of(signature->parameters, [&](const auto& p) {
                        return uses_base(p.physical_location);
                    }))
                    diagnostics.error(value.location, "manual function-pointer endpoint names the "
                                      "base register of data_base '" + base.name + "'");
            }
        }
    }
}

namespace {

// Propagation replaces uses in place and appends literals with no operands.
// Comparing the same uses on either side distinguishes a replaced read from
// an already unread parameter to which the callers happen to pass a constant.
std::vector<mir::ValueId> read_values(const mir::ManagedFunction& function) {
    std::vector<mir::ValueId> reads;
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            reads.insert(reads.end(), value.operands.begin(), value.operands.end());
            for (const auto& incoming : value.incoming) reads.push_back(incoming.value);
            for (const auto& argument : value.call_arguments)
                if (argument.value) reads.push_back(*argument.value);
        }
        if (block.terminator.value) reads.push_back(*block.terminator.value);
    }
    return reads;
}

std::string constant_text(const hir::Module& module, const mir::ManagedValue& value) {
    const auto& type = module.type(value.type);
    const auto kind = type.builtin;
    const bool signed_type = type.kind == hir::Type::Kind::Builtin &&
        (kind == BuiltinType::I8 || kind == BuiltinType::I16 || kind == BuiltinType::I32 ||
         kind == BuiltinType::I64 || kind == BuiltinType::I128 || kind == BuiltinType::Iptr);
    const unsigned bits = type.kind == hir::Type::Kind::Pointer ? module.address_bits :
        static_cast<unsigned>(*builtin_storage_size(kind, module.address_bits, 16) * 8);
    const auto literal = mask_to({value.integer, value.integer_high}, bits);
    return signed_type && bit(literal, bits - 1) ? "-" + to_decimal(mask_to(negate(literal), bits))
                                                 : to_decimal(literal);
}

std::string_view fixed_reason(const hir::Function& entity, bool private_abi,
                              const CallInterface& entry) {
    if (!private_abi) return "disabled";
    if (entity.weak) return "weak";
    if (entity.variadic) return "variadic";
    if (entry.address_taken && entity.linkage != Linkage::Global) return "address-taken";
    if (entity.abi_explicit) return "explicit-abi";
    if (entity.linkage == Linkage::Global) return "global";
    if (entity.naked) return "naked";
    if (entity.returns_twice()) return "returns-twice";
    if (entity.abi_contract == hir::AbiContract::Registered) return "address-taken";
    if (entity.used || entity.retain) return "retained";
    return entry.fallback;
}

std::string field(std::string_view value) {
    std::string result;
    constexpr char hex[] = "0123456789ABCDEF";
    for (const char byte : value) {
        const auto c = static_cast<unsigned char>(byte);
        if (c <= 0x20 || c == 0x7f || c == '%' || c == ',' || c == '=') {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        } else {
            result += static_cast<char>(c);
        }
    }
    return result;
}

void add(std::string& list, const std::string& item) {
    if (!list.empty()) list += ',';
    list += item;
}

} // namespace

bool propagate_call_constants(mir::ManagedModule& managed, const hir::Module& module,
                              CallInterfaces* listing) {
    auto observation = managed.fit_cache
        ? mir::FitCache::Observation(*managed.fit_cache, "call-constants", managed, module)
        : mir::FitCache::Observation{};
    std::vector<bool> changed(managed.functions.size());
    const auto settle = [&](bool any) {
        managed.unsettled = any ? std::move(changed) : std::vector<bool>{};
        return any;
    };
    const bool discarded = mir::discard_unread_results(managed, module, changed);
    if (!listing) return settle(mir::propagate_constant_arguments(managed, module, changed) || discarded);
    std::vector<std::vector<mir::ValueId>> before;
    for (const auto& function : managed.functions) before.push_back(read_values(function));
    if (!mir::propagate_constant_arguments(managed, module, changed)) return settle(discarded);
    for (std::size_t f = 0; f < managed.functions.size(); ++f) {
        const auto& function = managed.functions[f];
        const auto after = read_values(function);
        for (std::size_t i = 0; i < before[f].size(); ++i) {
            if (before[f][i] == after[i]) continue;
            const auto& original = function.values[before[f][i].value];
            const auto& constant = function.values[after[i].value];
            if (original.kind == mir::ValueKind::Parameter &&
                constant.kind == mir::ValueKind::ConstantInteger) {
                auto& constants = listing->functions[function.source.value].constants;
                if (!constants.contains(original.parameter_index))
                    constants.emplace(original.parameter_index, constant_text(module, constant));
            }
        }
    }
    return settle(true);
}

bool settle_private_calls(mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                          const CompilerOptions& options, Diagnostics& diagnostics, bool rerun) {
    if (!options.private_abi || !options.ipa_ra) return true;
    auto cleanup = options;
    cleanup.inline_functions = false;
    cleanup.inline_unit_limit = 0;
    cleanup.ipa_cp_clone = false;
    for (unsigned round = 0;
         round < 4 && propagate_call_constants(managed, module, options.call_interfaces.get()); ++round) {
        if (rerun && round == 0) managed.unsettled.clear();
        mir::optimize(managed, module, subtarget, cleanup, diagnostics);
        managed.unsettled.clear();
        if (!mir::verify(managed, module, diagnostics, options.jobs)) return false;
    }
    return true;
}

// Taking an address may already have attached the registered ABI to the
// declaration. Keep that reason even if optimization removes the reference.
void CallInterfaces::record_addresses(const mir::ManagedModule& managed, const data::Module& data,
                                     const hir::Module& module) {
    const auto record = [&](const data::AddressConstant& address) {
        if (address.function) functions[address.function->value].address_taken = true;
        if (address.label) functions[module.labels[address.label->value].owner.value].address_taken = true;
    };
    for (const auto& object : data.objects) {
        if (object.address) record(*object.address);
        for (const auto& relocation : object.relocations) record(relocation.address);
    }
    for (const auto& function : managed.functions) {
        for (const auto& value : function.values) {
            if (value.kind == mir::ValueKind::FunctionAddress && value.callee)
                functions[value.callee->value].address_taken = true;
            if (value.rare->patch_initial_address) record(*value.rare->patch_initial_address);
        }
    }
}

void CallInterfaces::print(std::ostream& out, const hir::Function& entity, bool private_abi) const {
    const CallInterface empty;
    const auto found = functions.find(entity.id.value);
    const auto& entry = found == functions.end() ? empty : found->second;
    std::string dropped, constants, returned, kept;
    for (std::size_t i = 0; i < entity.dynamic_unread.size(); ++i)
        if (entity.dynamic_unread[i]) add(dropped, std::to_string(i));
    for (const auto& [index, value] : entry.constants)
        add(constants, std::to_string(index) + "=" + value);
    for (std::size_t i = 0; i < entity.dynamic_outputs.size(); ++i)
        if (!entity.dynamic_outputs[i].empty())
            add(returned, std::to_string(i) + "=" + field(entity.dynamic_outputs[i]));
    for (const auto& name : entry.kept) add(kept, field(name));
    out << "call-interface\t" << field(entity.link_symbol)
        << (entry.private_layout ? "\tprivate" : "\tfixed")
        << "\treason=" << (entry.private_layout ? "-" : fixed_reason(entity, private_abi, entry))
        << "\tdropped=" << (dropped.empty() ? "-" : dropped)
        << "\tconstants=" << (constants.empty() ? "-" : constants)
        << "\treturned=" << (returned.empty() ? "-" : returned)
        << "\tkept=" << (kept.empty() ? "-" : kept) << '\n';
}

} // namespace cross::native
