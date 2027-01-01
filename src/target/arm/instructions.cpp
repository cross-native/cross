// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/instructions.hpp"

#include <bit>
#include <charconv>

namespace cross::arm {

std::optional<unsigned> register_number(std::string_view name) {
    if (name.size() < 2 || (name[0] != 'r' && name[0] != 's' && name[0] != 'd' && name[0] != 'q')) return {};
    unsigned n{};
    auto end = name.data() + name.size();
    auto result = std::from_chars(name.data() + 1, end, n);
    if (result.ec != std::errc{} || result.ptr != end || n >= (name[0] == 's' || name[0] == 'd' ? 32U : 16U)) return {};
    return n;
}

// Inverse of ThumbExpandImm. Rotated encodings have a leading one.
std::optional<unsigned> thumb_modified(std::uint32_t value) {
    if (value < 256) return value;
    const auto byte = value & 255;
    if (value == byte * 0x10001) return 0x100 | byte;
    if (value == ((value >> 8) & 255) * 0x1000100) return 0x200 | (value >> 8 & 255);
    if (value == byte * 0x1010101) return 0x300 | byte;
    const auto rotation = std::countl_zero(value) + 8;
    const auto unrotated = std::rotl(value, rotation);
    if (unrotated > 255) return {};
    return (static_cast<unsigned>(rotation) << 7) | (unrotated & 127);
}

std::optional<OperandType> operand_type(std::string_view name) {
    using enum Operand;
    using Kind = OperandKind;
    const auto type = [](Operand id, OperandType value) {
        value.id = static_cast<std::uint16_t>(id);
        if (id == Then || id == ItCondition) value.encoding = OperandType::Encoding::Implicit;
        if (id == Tied) value.encoding = OperandType::Encoding::Tied;
        value.implicit_builtin = id == Condition || id == Always || id == Unconditional ||
                                 id == Shift || id == Rotation;
        if (id == Immediate) value.exposable = true;
        if (id == Core || id == Single || id == Double) {
            value.exposable = true;
            value.widths = {{id == Double ? 64U : 32U}};
            if (id != Core) value.required_features = {"vfpv2"};
        }
        return value;
    };
    if (name == "gpr" || name == "pair")
        return type(name == "gpr" ? Core : Pair, {Kind::Register, "integer", 0, 15});
    if (name == "low") return type(Low, {Kind::Register, "integer", 0, 7});
    if (name == "tied") return type(Tied, {Kind::Register, "integer", 0, 15});
    if (name == "treg") return type(ThumbRegister, {Kind::Register, "integer", 0, 14});
    if (name == "core_sp") return type(CoreSp, {Kind::Register, "integer", 0, 14});
    if (name == "sp") return type(Sp, {Kind::Register, "integer", 13, 13});
    if (name == "lr") return type(Lr, {Kind::Register, "integer", 14, 14});
    if (name == "pc") return type(Pc, {Kind::Register, "integer", 15, 15});
    if (name == "spair") return type(SinglePair, {Kind::Register, "floating", 0, 31});
    if (name == "sreg") return type(Single, {Kind::Register, "floating", 0, 31});
    if (name == "dreg") return type(Double, {Kind::Register, "floating", 0, 31});
    if (name == "qreg") return type(Quad, {Kind::Register, "floating", 0, 15});
    if (name == "branch") return type(Branch, {Kind::Label, {}, -8388608, 8388607, 24});
    if (name == "exchange") return type(Exchange, {Kind::Label, {}, -16777216, 16777215});
    if (name == "jump8") return type(Jump8, {Kind::Label, {}, -128, 127});
    if (name == "jump11") return type(Jump11, {Kind::Label, {}, -1024, 1023});
    if (name == "jump19") return type(Jump19, {Kind::Label, {}, -524288, 524287});
    if (name == "jump24") return type(Jump24, {Kind::Label, {}, -8388608, 8388607});
    if (name == "cb") return type(CompareBranch, {Kind::Label, {}, 0, 63});
    if (name == "adr8") return type(Adr8, {Kind::Label, {}, 0, 255});
    if (name == "adr12") return type(Adr12, {Kind::Label, {}, 0, 4095});
    // The offset includes addressing mode bits above the displacement.
    const auto memory = [&](Operand id, unsigned bits, unsigned maximum = 15, unsigned minimum = 0) {
        return type(id, {Kind::Memory, "integer", minimum, maximum, 0, 0, (1 << bits) - 1});
    };
    if (name == "lowaddr") return memory(LowAddress, 5, 7);
    if (name == "lowreg") return memory(LowIndex, 3, 7);
    if (name == "lowbase") return memory(LowBase, 0, 7);
    if (name == "stack") return memory(Stack, 8, 13, 13);
    if (name == "pclit") return memory(PcLiteral, 8, 15, 15);
    if (name == "taddr") return memory(ThumbAddress, 12);
    if (name == "tupdate") return memory(ThumbUpdate, 11);
    if (name == "tindex") return memory(ThumbIndex, 6);
    if (name == "tliteral") return memory(ThumbLiteral, 13, 15, 15);
    if (name == "tuser") return memory(ThumbUser, 8);
    if (name == "tdual") return memory(Dual, 11);
    if (name == "texcl") return memory(Exclusive, 8);
    if (name == "table") return memory(Table, 4);
    if (name == "addr") return memory(Address, 16);
    if (name == "extra") return memory(Extra, 12);
    if (name == "vaddr") return memory(FloatingAddress, 9);
    if (name == "caddr") return memory(CoprocessorAddress, 11);
    if (name == "base") return memory(Base, 0);
    if (name == "multiple") return memory(Multiple, 1);
    if (name == "outside") return type(Outside, {Kind::Immediate, {}, 14, 14});
    if (name == "al") return type(Always, {Kind::Immediate, {}, 14, 14});
    if (name == "uncond") return type(Unconditional, {Kind::Immediate, {}, 15, 15});
    static constexpr struct { std::string_view name; Operand id; unsigned maximum; } types[] = {
        {"mspecial", Special, 255}, {"mspecial_mask", SpecialMask, 1023},
        {"itcond", ItCondition, 14}, {"then", Then, 14}, {"bcond", BranchCondition, 13},
        {"itstate", ItState, 255}, {"tmodified", ThumbModified, 4095}, {"tshift", ThumbShift, 127},
        {"right", Right, 31}, {"words7", Words7, 127}, {"words8", Words8, 255},
        {"lowlist", LowList, 255}, {"stacklist", StackList, 511}, {"tlist", ThumbList, 65535},
        {"cond", Condition, 14}, {"modified", Modified, 4095}, {"half", Half, 65535},
        {"shift", Shift, 255}, {"rotation", Rotation, 3}, {"satshift", Saturate, 63},
        {"asr", Asr, 31}, {"lsl", Lsl, 31}, {"list", List, 131071},
        {"slist", Singles, 8191}, {"dlist", Doubles, 8191}, {"vimm", FloatingImmediate, 255},
        {"zero", Zero, 0}, {"barrier", Barrier, 15}, {"status", Status, 1}, {"mask", Mask, 31},
        {"endian", Endian, 1}, {"interrupts", Interrupts, 7}, {"coproc", Coprocessor, 15},
        {"creg", CoprocessorRegister, 15}, {"vfpsys", VfpSystem, 15}, {"banked", Banked, 63},
        {"lane", WordLane, 63}, {"vlane8", VectorLane, 255}, {"vlane16", VectorLane, 127},
        {"vlane32", VectorLane, 63}, {"scalar16", Scalar16, 31},
        {"scalar32", Scalar32, 31}, {"vleft8", VectorLeft, 7}, {"vright8", VectorRight, 7},
        {"vleft16", VectorLeft, 15}, {"vright16", VectorRight, 15},
        {"vleft32", VectorLeft, 31}, {"vright32", VectorRight, 31},
        {"vleft64", VectorLeft, 63}, {"vright64", VectorRight, 63},
        {"vindexd", VectorIndex, 7}, {"vindexq", VectorIndex, 15}, {"vfull", VectorFull, 0}, {"vstruct", Structure, 0x3fffff}, {"vtable", VectorTable, 127},
        {"vconst", VectorConstant, 8191}, {"fixed16", Fixed16, 31}, {"fixed32", Fixed32, 31},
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
