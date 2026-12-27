// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/instructions.hpp"

#include <charconv>

namespace cross::arm {

std::optional<unsigned> register_number(std::string_view name) {
    if (name.size() < 2 || (name[0] != 'r' && name[0] != 's' && name[0] != 'd')) return {};
    unsigned n{};
    auto end = name.data() + name.size();
    auto result = std::from_chars(name.data() + 1, end, n);
    if (result.ec != std::errc{} || result.ptr != end || n >= (name[0] == 's' ? 32U : 16U)) return {};
    return n;
}

std::optional<OperandType> operand_type(std::string_view name) {
    using enum Operand;
    using Kind = OperandKind;
    const auto type = [](Operand id, OperandType value) {
        value.id = static_cast<std::uint16_t>(id);
        value.implicit_builtin = id == Condition || id == Always || id == Unconditional ||
                                 id == Shift || id == Rotation;
        if (id == Core || id == Single || id == Double) {
            value.exposable = true;
            value.widths = {{id == Double ? 64U : 32U}};
            if (id != Core) value.required_features = {"vfpv2"};
        }
        return value;
    };
    if (name == "gpr" || name == "pair")
        return type(name == "gpr" ? Core : Pair, {Kind::Register, "integer", 0, 15});
    if (name == "spair") return type(SinglePair, {Kind::Register, "floating", 0, 31});
    if (name == "sreg") return type(Single, {Kind::Register, "floating", 0, 31});
    if (name == "dreg") return type(Double, {Kind::Register, "floating", 0, 15});
    if (name == "branch") return type(Branch, {Kind::Label, {}, -8388608, 8388607, 24});
    if (name == "exchange") return type(Exchange, {Kind::Label, {}, -16777216, 16777215});
    // The offset includes addressing mode bits above the displacement.
    const auto memory = [&](Operand id, unsigned bits) {
        return type(id, {Kind::Memory, "integer", 0, 15, 0, 0, (1 << bits) - 1});
    };
    if (name == "addr") return memory(Address, 16);
    if (name == "extra") return memory(Extra, 12);
    if (name == "vaddr") return memory(FloatingAddress, 9);
    if (name == "caddr") return memory(CoprocessorAddress, 11);
    if (name == "base") return memory(Base, 0);
    if (name == "multiple") return memory(Multiple, 1);
    if (name == "al") return type(Always, {Kind::Immediate, {}, 14, 14});
    if (name == "uncond") return type(Unconditional, {Kind::Immediate, {}, 15, 15});
    static constexpr struct { std::string_view name; Operand id; unsigned maximum; } types[] = {
        {"cond", Condition, 14}, {"modified", Modified, 4095}, {"half", Half, 65535},
        {"shift", Shift, 255}, {"rotation", Rotation, 3}, {"satshift", Saturate, 63},
        {"asr", Asr, 31}, {"lsl", Lsl, 31}, {"list", List, 131071},
        {"slist", Singles, 8191}, {"dlist", Doubles, 4095}, {"vimm", FloatingImmediate, 255},
        {"zero", Zero, 0}, {"barrier", Barrier, 15}, {"status", Status, 1}, {"mask", Mask, 31},
        {"endian", Endian, 1}, {"interrupts", Interrupts, 7}, {"coproc", Coprocessor, 15},
        {"creg", CoprocessorRegister, 15}, {"vfpsys", VfpSystem, 15}, {"banked", Banked, 63},
        {"lane", WordLane, 31}, {"fixed16", Fixed16, 31}, {"fixed32", Fixed32, 31},
    };
    for (auto item : types)
        if (item.name == name) return type(item.id, {Kind::Immediate, {}, 0, item.maximum});
    if (name.starts_with("uimm")) {
        auto end = name.data() + name.size();
        unsigned bits{};
        auto result = std::from_chars(name.data() + 4, end, bits);
        if (result.ec == std::errc{} && result.ptr == end && bits && bits <= 24)
            return type(Immediate, {Kind::Immediate, {}, 0, (1 << bits) - 1});
    }
    return {};
}

} // namespace cross::arm
