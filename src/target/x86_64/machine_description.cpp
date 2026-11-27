// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/machine_description.hpp"

#include "target/x86_64/manual_endpoint.hpp"

#include <array>
#include <string>

namespace cross::x86_64 {
namespace {

constexpr OpcodeProperty properties(std::string_view name) {
    name.remove_prefix(4); // All target opcodes start with "x86.".
    auto result = OpcodeProperty::None;
    if (name.starts_with("cmp.") || name.starts_with("fcmp.") ||
        name.starts_with("vcmp.")) {
        result = result | OpcodeProperty::Comparison;
    }
    if (name.starts_with("test.") || name.starts_with("vtest.")) {
        result = result | OpcodeProperty::Test;
    }
    if (name.starts_with("f") && !name.starts_with("fixed.") &&
        !name.starts_with("frame.") && !name.starts_with("flags.")) {
        result = result | OpcodeProperty::Floating;
    }
    if (name.starts_with("v")) result = result | OpcodeProperty::Vector;
    if (name.starts_with("vreduce.")) {
        result = result | OpcodeProperty::Reduction;
    }
    if (name.starts_with("atomic.")) {
        result = result | OpcodeProperty::Atomic;
    }
    if (name.starts_with("stack.") || name.starts_with("frame.")) {
        result = result | OpcodeProperty::Stack;
    }
    if (name.starts_with("aggregate.")) {
        result = result | OpcodeProperty::Aggregate;
    }
    if (name.starts_with("variadic.")) {
        result = result | OpcodeProperty::Variadic;
    }
    if (name.ends_with(".imm")) {
        result = result | OpcodeProperty::Immediate;
    }
    if (name.ends_with(".mem")) {
        result = result | OpcodeProperty::Memory;
    }
    return result;
}

constexpr auto descriptors = std::array{
    OpcodeDescriptor{Opcode::None, {}, OpcodeProperty::None},
#define X(name, spelling) \
    OpcodeDescriptor{Opcode::name, spelling, properties(spelling)},
#include "target/x86_64/machine_opcodes.def"
#undef X
};

static_assert(descriptors.size() == static_cast<std::size_t>(Opcode::Count));

std::string_view relocation_name(machine::TargetRelocationId id) {
    using namespace std::string_view_literals;
    static constexpr std::array names{
        ""sv, "rip"sv, "absolute"sv, "gotpcrel"sv, "got"sv, "gotoff"sv, "pltoff"sv,
        "tpoff"sv, "gottpoff"sv, "secrel32"sv, "got-base-rip"sv, "got-base-delta"sv,
        "tls-index-rip"sv, "tls-index-absolute"sv,
    };
    static_assert(names.size() == static_cast<unsigned>(AddressRelocation::TlsIndexAbsolute) + 1);
    return id.value < names.size() ? names[id.value] : std::string_view{};
}

} // namespace

Opcode decode_opcode(machine::TargetOpcodeId opcode) noexcept {
    if (opcode.value >= static_cast<std::uint32_t>(Opcode::Count)) {
        return Opcode::None;
    }
    return static_cast<Opcode>(opcode.value);
}

std::optional<Opcode> find_opcode(std::string_view name) noexcept {
    for (const auto& descriptor : descriptors) {
        if (!descriptor.name.empty() && descriptor.name == name) {
            return descriptor.opcode;
        }
    }
    return std::nullopt;
}

std::string_view opcode_name(machine::TargetOpcodeId opcode) noexcept {
    const auto decoded = decode_opcode(opcode);
    return descriptors[static_cast<std::size_t>(decoded)].name;
}

const OpcodeDescriptor* describe_opcode(
    machine::TargetOpcodeId opcode) noexcept {
    const auto decoded = decode_opcode(opcode);
    if (decoded == Opcode::None) return nullptr;
    return &descriptors[static_cast<std::size_t>(decoded)];
}

std::span<const OpcodeDescriptor> opcode_descriptors() noexcept {
    return descriptors;
}

bool has_property(machine::TargetOpcodeId opcode,
                  OpcodeProperty property) noexcept {
    const auto* descriptor = describe_opcode(opcode);
    return descriptor &&
        (static_cast<std::uint32_t>(descriptor->properties) &
         static_cast<std::uint32_t>(property)) != 0;
}

native::MachineNames machine_names() {
    return {opcode_name, [](machine::PhysicalRegisterId id, machine::IntegerMode mode) {
                if (id == flags_storage) return std::string("flags");
                // The narrowest view from bit zero that holds the width, or
                // the widest.
                const RegisterView* fit = nullptr;
                const RegisterView* widest = nullptr;
                for (const auto& view : register_views()) {
                    if (view.storage_id != id.value || view.bit_offset != 0) continue;
                    if (view.bits >= mode.bits && (!fit || view.bits < fit->bits)) fit = &view;
                    if (!widest || view.bits > widest->bits) widest = &view;
                }
                const auto* view = fit ? fit : widest;
                return view ? std::string(view->name) : std::string();
            }, relocation_name};
}

machine::TargetOpcodeId base_opcode(
    machine::TargetOpcodeId opcode) noexcept {
    switch (decode_opcode(opcode)) {
    case Opcode::AddImm:
    case Opcode::AddMem: return Opcode::Add;
    case Opcode::SubImm:
    case Opcode::SubMem: return Opcode::Sub;
    case Opcode::MulImm:
    case Opcode::MulMem: return Opcode::Mul;
    case Opcode::AndImm:
    case Opcode::AndMem: return Opcode::And;
    case Opcode::OrImm:
    case Opcode::OrMem: return Opcode::Or;
    case Opcode::XorImm:
    case Opcode::XorMem: return Opcode::Xor;
    case Opcode::ShlImm: return Opcode::Shl;
    case Opcode::ShrSImm: return Opcode::ShrS;
    case Opcode::ShrUImm: return Opcode::ShrU;
    case Opcode::RotlImm: return Opcode::Rotl;
    case Opcode::RotrImm: return Opcode::Rotr;
    case Opcode::CmpEqMem:
    case Opcode::CmpEqImm: return Opcode::CmpEq;
    case Opcode::CmpNeMem:
    case Opcode::CmpNeImm: return Opcode::CmpNe;
    case Opcode::CmpSgeMem:
    case Opcode::CmpSgeImm: return Opcode::CmpSge;
    case Opcode::CmpSgtMem:
    case Opcode::CmpSgtImm: return Opcode::CmpSgt;
    case Opcode::CmpSleMem:
    case Opcode::CmpSleImm: return Opcode::CmpSle;
    case Opcode::CmpSltMem:
    case Opcode::CmpSltImm: return Opcode::CmpSlt;
    case Opcode::CmpUgeMem:
    case Opcode::CmpUgeImm: return Opcode::CmpUge;
    case Opcode::CmpUgtMem:
    case Opcode::CmpUgtImm: return Opcode::CmpUgt;
    case Opcode::CmpUleMem:
    case Opcode::CmpUleImm: return Opcode::CmpUle;
    case Opcode::CmpUltMem:
    case Opcode::CmpUltImm: return Opcode::CmpUlt;
    case Opcode::TestEqImm: return Opcode::TestEq;
    case Opcode::TestNeImm: return Opcode::TestNe;
    case Opcode::FaddMem: return Opcode::Fadd;
    case Opcode::FsubMem: return Opcode::Fsub;
    case Opcode::FmulMem: return Opcode::Fmul;
    case Opcode::FdivMem: return Opcode::Fdiv;
    default: return opcode;
    }
}

machine::TargetOpcodeId immediate_opcode(
    machine::TargetOpcodeId opcode) noexcept {
    switch (decode_opcode(base_opcode(opcode))) {
    case Opcode::Add: return Opcode::AddImm;
    case Opcode::Sub: return Opcode::SubImm;
    case Opcode::Mul: return Opcode::MulImm;
    case Opcode::And: return Opcode::AndImm;
    case Opcode::Or: return Opcode::OrImm;
    case Opcode::Xor: return Opcode::XorImm;
    case Opcode::Shl: return Opcode::ShlImm;
    case Opcode::ShrS: return Opcode::ShrSImm;
    case Opcode::ShrU: return Opcode::ShrUImm;
    case Opcode::Rotl: return Opcode::RotlImm;
    case Opcode::Rotr: return Opcode::RotrImm;
    case Opcode::CmpEq: return Opcode::CmpEqImm;
    case Opcode::CmpNe: return Opcode::CmpNeImm;
    case Opcode::CmpSge: return Opcode::CmpSgeImm;
    case Opcode::CmpSgt: return Opcode::CmpSgtImm;
    case Opcode::CmpSle: return Opcode::CmpSleImm;
    case Opcode::CmpSlt: return Opcode::CmpSltImm;
    case Opcode::CmpUge: return Opcode::CmpUgeImm;
    case Opcode::CmpUgt: return Opcode::CmpUgtImm;
    case Opcode::CmpUle: return Opcode::CmpUleImm;
    case Opcode::CmpUlt: return Opcode::CmpUltImm;
    default: return {};
    }
}

machine::TargetOpcodeId memory_opcode(
    machine::TargetOpcodeId opcode) noexcept {
    switch (decode_opcode(base_opcode(opcode))) {
    case Opcode::Add: return Opcode::AddMem;
    case Opcode::Sub: return Opcode::SubMem;
    case Opcode::Mul: return Opcode::MulMem;
    case Opcode::And: return Opcode::AndMem;
    case Opcode::Or: return Opcode::OrMem;
    case Opcode::Xor: return Opcode::XorMem;
    case Opcode::Fadd: return Opcode::FaddMem;
    case Opcode::Fsub: return Opcode::FsubMem;
    case Opcode::Fmul: return Opcode::FmulMem;
    case Opcode::Fdiv: return Opcode::FdivMem;
    case Opcode::CmpEq: return Opcode::CmpEqMem;
    case Opcode::CmpNe: return Opcode::CmpNeMem;
    case Opcode::CmpSlt: return Opcode::CmpSltMem;
    case Opcode::CmpSle: return Opcode::CmpSleMem;
    case Opcode::CmpSgt: return Opcode::CmpSgtMem;
    case Opcode::CmpSge: return Opcode::CmpSgeMem;
    case Opcode::CmpUlt: return Opcode::CmpUltMem;
    case Opcode::CmpUle: return Opcode::CmpUleMem;
    case Opcode::CmpUgt: return Opcode::CmpUgtMem;
    case Opcode::CmpUge: return Opcode::CmpUgeMem;
    default: return {};
    }
}

} // namespace cross::x86_64
