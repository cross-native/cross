// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/machine.hpp"

#include "target/operand_encoders.hpp"
#include "target/aarch64/abi.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace cross::aarch64 {
namespace {

constexpr auto names = std::array<std::string_view, static_cast<std::size_t>(Opcode::Count)>{
    std::string_view{},
#define X(name, spelling) std::string_view{spelling},
#include "target/aarch64/machine_opcodes.def"
#undef X
};

} // namespace

native::RegisterFile allocation_register_file(const Subtarget& subtarget,
    const CompilerOptions& options, const AbiEntry& abi) {
    auto file = native::build_register_file(subtarget.target(), options, abi,
        [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (auto id = physical_register(name)) return machine::PhysicalRegisterId{*id};
            return std::nullopt;
        });
    native::RegisterClass gprs;
    for (unsigned id : {9U, 10U, 11U, 12U, 13U, 14U, 15U, 16U, 17U, 8U,
                        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 18U, 19U, 20U, 21U,
                        22U, 23U, 24U, 25U, 26U, 27U, 28U}) {
        gprs.order.push_back({static_cast<std::uint16_t>(id)});
    }
    file.classes.push_back(std::move(gprs));
    file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 1, 64, 0});
    // Floating values and vectors: v16-v31, then v0-v7, which carry
    // arguments and results under both ABIs, then v8-v15, whose low halves
    // calls preserve.
    native::RegisterClass fprs;
    for (unsigned number = 16; number < 32; ++number) fprs.order.push_back({static_cast<std::uint16_t>(first_vector + number)});
    for (unsigned number = 0; number < 16; ++number) fprs.order.push_back({static_cast<std::uint16_t>(first_vector + number)});
    file.classes.push_back(std::move(fprs));
    file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 1, 128, 1});
    const auto own = preservation(file, subtarget, options, abi);
    native::DenseSet tail_targets(file.units.size());
    for (unsigned unit = 0; unit < frame_pointer; ++unit) {
        if (!own.preserved_bits[unit]) tail_targets.insert(unit);
    }
    file.subsets.push_back(std::move(tail_targets));
    return file;
}

bool own_section(const hir::Function& entity, const CompilerOptions& options) {
    return options.function_sections || entity.retain || entity.mergeable ||
           entity.temperature != hir::FunctionTemperature::Normal;
}

void constrain_naked_registers(native::RegisterFile& file, const hir::Function& entity,
                               std::span<const std::uint32_t> results) {
    if (!entity.naked) return;
    for (std::uint32_t unit = 0; unit < file.units.size(); ++unit)
        if (!naked_writable(entity, results, unit)) file.reserved.insert(unit);
}

bool naked_writable(const hir::Function& entity, std::span<const std::uint32_t> results, std::uint32_t unit) {
    const auto matches = [&](std::string_view name) { return physical_register(name) == unit; };
    return std::ranges::any_of(entity.clobbers, matches) ||
           std::ranges::find(results, unit) != results.end() ||
           std::ranges::any_of(entity.parameters, [&](const hir::Parameter& parameter) {
               return parameter.mode != ParameterMode::In && parameter.physical_location &&
                      matches(*parameter.physical_location);
           });
}

native::CallPreservation preservation(const native::RegisterFile& file,
    const Subtarget& subtarget, const CompilerOptions& options, const AbiEntry& abi) {
    return native::call_preservation(file, subtarget.target(), abi, options.position_independent,
        [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (auto id = physical_register(name)) return machine::PhysicalRegisterId{*id};
            return std::nullopt;
        });
}

native::CallPreservation function_preservation(const native::RegisterFile& file,
    const Subtarget& subtarget, const CompilerOptions& options, const hir::Module& module,
    const hir::Function& entity) {
    auto own = preservation(file, subtarget, options, *abi_model(entity.abi));
    if (hir::fully_custom(module, entity) && !entity.naked) {
        for (std::uint32_t unit = 0; unit < flags; ++unit)
            own.preserved_bits[unit] = file.units[unit].bits;
    }
    // Frame lowering restores sp; it has no ordinary callee-save home.
    own.preserved_bits[stack_pointer] = 0;
    for (const auto& name : entity.clobbers) {
        if (auto unit = physical_register(name)) own.preserved_bits[*unit] = 0;
    }
    const auto output = [&](const auto& endpoint) {
        if (const auto name = output_register(subtarget.target(), endpoint))
            if (const auto unit = physical_register(*name)) own.preserved_bits[*unit] = 0;
    };
    output(entity.result_location);
    for (const auto& parameter : entity.parameters)
        if (parameter.mode != ParameterMode::In) output(parameter.physical_location);
    return own;
}

std::string patch_cell_label(std::uint32_t identity) {
    return ".Lcross.patch.value." + std::to_string(identity);
}

Opcode decode_opcode(machine::TargetOpcodeId opcode) noexcept {
    if (opcode.value >= static_cast<std::uint32_t>(Opcode::Count)) return Opcode::None;
    return static_cast<Opcode>(opcode.value);
}

std::string_view opcode_name(machine::TargetOpcodeId opcode) noexcept {
    return names[static_cast<std::size_t>(decode_opcode(opcode))];
}

native::MachineNames machine_names() {
    return {opcode_name, [](machine::PhysicalRegisterId id, machine::IntegerMode mode) {
                return id.value == flags ? std::string("nzcv")
                                         : register_name(id.value, mode.bits);
            }};
}

machine::Register gpr(std::uint32_t number, unsigned bits) {
    return machine::Register::physical_register(
        {number}, {static_cast<std::uint16_t>(bits)});
}

machine::Register flags_register() {
    return machine::Register::physical_register({flags}, machine::i64);
}

std::optional<std::uint32_t> physical_register(std::string_view name) {
    if (name == "sp" || name == "wsp") return stack_pointer;
    if (name == "nzcv" || name == "flags") return flags;
    if (name == "xzr" || name == "wzr") return zero_register;
    if (name.size() < 2) return std::nullopt;
    const auto kind = name.front();
    unsigned number{};
    const auto* end = name.data() + name.size();
    const auto parsed = std::from_chars(name.data() + 1, end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        (name.size() > 2 && name[1] == '0')) {
        return std::nullopt;
    }
    if ((kind == 'x' || kind == 'w') && number <= 30) return number;
    if (std::string_view("vqdshb").find(kind) != std::string_view::npos && number <= 31) {
        return first_vector + number;
    }
    return std::nullopt;
}

std::string register_name(std::uint32_t number, unsigned bits) {
    const bool wide = bits > 32;
    if (number == stack_pointer) return wide ? "sp" : "wsp";
    if (number == zero_register) return wide ? "xzr" : "wzr";
    if (number >= first_vector && number < flags) {
        const auto view = bits > 64 ? 'q' : bits > 32 ? 'd' : bits > 16 ? 's' : bits > 8 ? 'h' : 'b';
        return std::string(1, view) + std::to_string(number - first_vector);
    }
    return (wide ? "x" : "w") + std::to_string(number);
}

std::string_view condition_name(Condition condition) {
    static constexpr std::array<std::string_view, 14> spellings{
        "eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le"};
    return spellings[static_cast<std::size_t>(condition)];
}

std::string_view branch_mnemonic(Condition condition) {
    static constexpr std::array<std::string_view, 14> mnemonics{
        "b.eq", "b.ne", "b.cs", "b.cc", "b.mi", "b.pl", "b.vs",
        "b.vc", "b.hi", "b.ls", "b.ge", "b.lt", "b.gt", "b.le"};
    return mnemonics[static_cast<std::size_t>(condition)];
}

unsigned constant_instructions(std::uint64_t value, unsigned bits) {
    if (bits == 32) value &= 0xffffffffU;
    const unsigned pieces = bits / 16U;
    unsigned zeros = 0;
    unsigned ones = 0;
    for (unsigned piece = 0; piece < pieces; ++piece) {
        const auto chunk = (value >> (16U * piece)) & 0xffffU;
        zeros += chunk == 0;
        ones += chunk == 0xffffU;
    }
    if (zeros < pieces - 1U && ones < pieces - 1U && logical_immediate(value, bits)) return 1;
    return std::max(1U, pieces - std::max(zeros, ones));
}

bool logical_immediate(std::uint64_t value, unsigned bits) {
    if (bits < 64) value &= (std::uint64_t{1} << bits) - 1U;
    return encoders::bitmask(value, bits <= 32 ? 32 : 64).has_value();
}

} // namespace cross::aarch64
