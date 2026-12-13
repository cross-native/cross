// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/call_interfaces.hpp"
#include "middle/mir_fit_cache.hpp"

#include "middle/data_ir.hpp"

namespace cross::native {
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
    if (!listing) return mir::propagate_constant_arguments(managed, module);
    std::vector<std::vector<mir::ValueId>> before;
    for (const auto& function : managed.functions) before.push_back(read_values(function));
    if (!mir::propagate_constant_arguments(managed, module)) return false;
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
            if (value.patch_initial_address) record(*value.patch_initial_address);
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
