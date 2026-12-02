// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/elf.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace cross::mips {

namespace compressed {

enum class Register : std::uint8_t {
    None, Gpr, Fpr, Zero, Compact, Store, Stack, Global, Return, Pc, Split, Unencoded,
    MoveSource, Nonzero,
};
enum class Field : std::uint8_t {
    None, Unsigned, Signed, WordShift, MicroShift, MicroByte, MicroLi, MicroAnd,
    MicroAdd, MicroStack, Extend15, Extend16, ExtendShift, ExtendShift64, Branch, PcAddress,
    ExtendBranch, ExtendPcAddress, Jump, Exchange,
};

// Memory has a register base and immediate in a single source operand.
struct Operand {
    Register reg{};
    Field field{};
    unsigned reg_shift{};
    unsigned shift{};
    unsigned bits{};
    unsigned scale{};
    bool memory{};
};

constexpr Operand reg(unsigned shift, Register set = Register::Gpr) {
    return {set, Field::None, shift};
}
constexpr Operand imm(Field kind, unsigned bits, unsigned scale = 0, unsigned shift = 0) {
    return {Register::None, kind, 0, shift, bits, scale};
}
constexpr Operand mem(Operand base, Operand offset) {
    offset.reg = base.reg;
    offset.reg_shift = base.reg_shift;
    offset.memory = true;
    return offset;
}

enum class Slot : std::uint8_t { None, Either, Short, Long };

struct Form {
    std::string_view name;
    std::uint32_t encoding;
    std::array<Operand, 4> operands{};
    unsigned size{2};
    Slot slot{Slot::None};
    bool wide{};
    bool extended{};
};

constexpr auto x = reg(8, Register::Compact);
constexpr auto y = reg(5, Register::Compact);
constexpr auto z = reg(2, Register::Compact);
constexpr auto sp = reg(0, Register::Stack);
constexpr auto gp = reg(0, Register::Global);
constexpr auto ra = reg(0, Register::Return);
constexpr auto pc = reg(0, Register::Pc);

constexpr auto ext16 = imm(Field::Extend16, 16);
constexpr auto ext15 = imm(Field::Extend15, 15);
constexpr auto extpc = imm(Field::ExtendPcAddress, 16, 2);
constexpr auto extbranch = imm(Field::ExtendBranch, 16, 1);
constexpr std::uint32_t extend = 0b11110U << 27;
constexpr std::uint32_t rr = 0b11101U << 11;
constexpr std::uint32_t rrr = 0b11100U << 11;
constexpr std::uint32_t i8 = 0b01100U << 11;

// MIPS Technologies MD00076 revision 2.63, sections 3.6, 3.8 and
// chapter 4. An extended immediate occupies both instruction halfwords.
#define EXT(name, opcode, operands) \
    Form{name, extend | (opcode), operands, 4, Slot::None, false, true}
#define ARGS(...) (std::array<Operand, 4>{__VA_ARGS__})
#define WIDE(name, opcode, operands) Form{name, opcode, operands, 2, Slot::None, true}
#define EXT_WIDE(name, opcode, operands) \
    Form{name, extend | (opcode), operands, 4, Slot::None, true, true}
#define M16_MEM(name, major, scale) \
    Form{name, (major) << 11, {y, mem(x, imm(Field::Unsigned, 5, scale))}}, \
    EXT(name, (major) << 11, ARGS(y, mem(x, ext16)))
#define M16_RI(name, major) \
    Form{name, (major) << 11, {x, imm(Field::Unsigned, 8)}}, \
    EXT(name, (major) << 11, ARGS(x, ext16))
#define M16_BRANCH(name, opcode, bits, ...) \
    Form{name, opcode, {__VA_ARGS__ __VA_OPT__(,) imm(Field::Branch, bits, 1)}}, \
    EXT(name, opcode, ARGS(__VA_ARGS__ __VA_OPT__(,) extbranch))
#define M16_SHIFT(name, sub) \
    Form{name, (0b00110U << 11) | (sub), {x, y, imm(Field::WordShift, 3, 0, 2)}}, \
    EXT(name, (0b00110U << 11) | (sub), ARGS(x, y, imm(Field::ExtendShift, 5, 0, 22)))

// NEC VR4111 User's Manual, chapter 4, documents the MIPS64-only forms.
#define M16_WIDE_MEM(name, opcode, target, base, offset) \
    WIDE(name, opcode, ARGS(target, mem(base, offset))), \
    EXT_WIDE(name, opcode, ARGS(target, mem(base, ext16)))

inline constexpr Form mips16[] = {
    {"nop", i8 | (5 << 8)},
    {"addiu", 0b01001 << 11, {x, imm(Field::Signed, 8)}},
    EXT("addiu", 0b01001U << 11, ARGS(x, ext16)),
    {"addiu", i8 | (3 << 8), {sp, imm(Field::Signed, 8, 3)}},
    EXT("addiu", i8 | (3 << 8), ARGS(sp, ext16)),
    {"addiu", 0, {x, sp, imm(Field::Unsigned, 8, 2)}},
    EXT("addiu", 0, ARGS(x, sp, ext16)),
    {"addiu", 0b00001 << 11, {x, pc, imm(Field::PcAddress, 8, 2)}},
    EXT("addiu", 0b00001U << 11, ARGS(x, pc, extpc)),
    {"la", 0b00001 << 11, {x, imm(Field::PcAddress, 8, 2)}},
    EXT("la", 0b00001U << 11, ARGS(x, extpc)),
    {"addiu", 0b01000 << 11, {y, x, imm(Field::Signed, 4)}},
    EXT("addiu", 0b01000U << 11, ARGS(y, x, ext15)),
    {"addu", rrr | 1, {z, x, y}},
    {"and", rr | 0b01100, {x, y}},
    M16_BRANCH("b", 0b00010U << 11, 11),
    M16_BRANCH("beqz", 0b00100U << 11, 8, x),
    M16_BRANCH("bnez", 0b00101U << 11, 8, x),
    M16_BRANCH("bteqz", i8, 8),
    M16_BRANCH("btnez", i8 | (1U << 8), 8),
    {"break", rr | 0b00101},
    {"break", rr | 0b00101, {imm(Field::Unsigned, 6, 0, 5)}},
    {"cmp", rr | 0b01010, {x, y}},
    M16_RI("cmpi", 0b01110U),
    {"div", rr | 0b11010, {x, y}},
    {"divu", rr | 0b11011, {x, y}},
    {"jal", 0b00011U << 27, {imm(Field::Jump, 26, 2)}, 4, Slot::Short},
    {"jalx", (0b00011U << 27) | (1U << 26), {imm(Field::Exchange, 26, 2)}, 4, Slot::Short},
    {"jalr", rr | (2 << 5), {x}, 2, Slot::Short},
    {"jalr", rr | (2 << 5), {ra, x}, 2, Slot::Short},
    {"jalrc", rr | (6 << 5), {x}},
    {"jalrc", rr | (6 << 5), {ra, x}},
    {"jr", rr | (1 << 5), {ra}, 2, Slot::Short},
    {"jr", rr, {x}, 2, Slot::Short},
    {"jrc", rr | (5 << 5), {ra}},
    {"jrc", rr | (4 << 5), {x}},
    M16_MEM("lb", 0b10000U, 0),
    M16_MEM("lbu", 0b10100U, 0),
    M16_MEM("lh", 0b10001U, 1),
    M16_MEM("lhu", 0b10101U, 1),
    M16_RI("li", 0b01101U),
    M16_MEM("lw", 0b10011U, 2),
    {"lw", 0b10110U << 11, {x, mem(pc, imm(Field::PcAddress, 8, 2))}},
    EXT("lw", 0b10110U << 11, ARGS(x, mem(pc, extpc))),
    {"lw", 0b10110U << 11, {x, imm(Field::PcAddress, 8, 2)}},
    EXT("lw", 0b10110U << 11, ARGS(x, extpc)),
    {"lw", 0b10010U << 11, {x, mem(sp, imm(Field::Unsigned, 8, 2))}},
    EXT("lw", 0b10010U << 11, ARGS(x, mem(sp, ext16))),
    {"mfhi", rr | 0b10000, {x}},
    {"mflo", rr | 0b10010, {x}},
    {"move", i8 | (7 << 8), {y, reg(0)}},
    {"move", i8 | (5 << 8), {reg(0, Register::Split), reg(0, Register::Compact)}},
    {"mult", rr | 0b11000, {x, y}},
    {"multu", rr | 0b11001, {x, y}},
    {"neg", rr | 0b01011, {x, y}},
    {"not", rr | 0b01111, {x, y}},
    {"or", rr | 0b01101, {x, y}},
    M16_MEM("sb", 0b11000U, 0),
    {"sdbbp", rr | 1},
    {"sdbbp", rr | 1, {imm(Field::Unsigned, 6, 0, 5)}},
    {"seb", rr | (4 << 5) | 0b10001, {x}},
    {"seh", rr | (5 << 5) | 0b10001, {x}},
    M16_MEM("sh", 0b11001U, 1),
    M16_SHIFT("sll", 0),
    {"sllv", rr | 0b00100, {y, x}},
    {"slt", rr | 0b00010, {x, y}},
    M16_RI("slti", 0b01010U),
    M16_RI("sltiu", 0b01011U),
    {"sltu", rr | 0b00011, {x, y}},
    M16_SHIFT("sra", 3),
    {"srav", rr | 0b00111, {y, x}},
    M16_SHIFT("srl", 2),
    {"srlv", rr | 0b00110, {y, x}},
    {"subu", rrr | 3, {z, x, y}},
    M16_MEM("sw", 0b11011U, 2),
    {"sw", 0b11010U << 11, {x, mem(sp, imm(Field::Unsigned, 8, 2))}},
    EXT("sw", 0b11010U << 11, ARGS(x, mem(sp, ext16))),
    {"sw", i8 | (2 << 8), {ra, mem(sp, imm(Field::Unsigned, 8, 2))}},
    EXT("sw", i8 | (2 << 8), ARGS(ra, mem(sp, ext16))),
    {"xor", rr | 0b01110, {x, y}},
    {"zeb", rr | 0b10001, {x}},
    {"zeh", rr | (1 << 5) | 0b10001, {x}},
    WIDE("daddu", rrr, ARGS(z, x, y)),
    WIDE("dsubu", rrr | 2, ARGS(z, x, y)),
    WIDE("daddiu", 0x4010, ARGS(y, x, imm(Field::Signed, 4))),
    EXT_WIDE("daddiu", 0x4010, ARGS(y, x, ext15)),
    WIDE("daddiu", 0xfd00, ARGS(y, imm(Field::Signed, 5))),
    EXT_WIDE("daddiu", 0xfd00, ARGS(y, ext16)),
    WIDE("daddiu", 0xfb00, ARGS(sp, imm(Field::Signed, 8, 3))),
    EXT_WIDE("daddiu", 0xfb00, ARGS(sp, ext16)),
    WIDE("daddiu", 0xff00, ARGS(y, sp, imm(Field::Unsigned, 5, 2))),
    EXT_WIDE("daddiu", 0xff00, ARGS(y, sp, ext16)),
    WIDE("daddiu", 0xfe00, ARGS(y, pc, imm(Field::PcAddress, 5, 2))),
    EXT_WIDE("daddiu", 0xfe00, ARGS(y, pc, extpc)),
    M16_WIDE_MEM("ld", 0x3800, y, x, imm(Field::Unsigned, 5, 3)),
    M16_WIDE_MEM("ld", 0xf800, y, sp, imm(Field::Unsigned, 5, 3)),
    WIDE("ld", 0xfc00, ARGS(y, mem(pc, imm(Field::PcAddress, 5, 3)))),
    EXT_WIDE("ld", 0xfc00, ARGS(y, mem(pc, imm(Field::ExtendPcAddress, 16, 3)))),
    WIDE("ld", 0xfc00, ARGS(y, imm(Field::PcAddress, 5, 3))),
    EXT_WIDE("ld", 0xfc00, ARGS(y, imm(Field::ExtendPcAddress, 16, 3))),
    M16_WIDE_MEM("sd", 0x7800, y, x, imm(Field::Unsigned, 5, 3)),
    M16_WIDE_MEM("sd", 0xf900, y, sp, imm(Field::Unsigned, 5, 3)),
    M16_WIDE_MEM("sd", 0xfa00, ra, sp, imm(Field::Unsigned, 8, 3)),
    M16_WIDE_MEM("lwu", 0xb800, y, x, imm(Field::Unsigned, 5, 2)),
    WIDE("dsll", 0x3001, ARGS(x, y, imm(Field::WordShift, 3, 0, 2))),
    EXT_WIDE("dsll", 0x3001, ARGS(x, y, imm(Field::ExtendShift64, 6))),
    WIDE("dsrl", rr | 8, ARGS(y, imm(Field::WordShift, 3, 0, 8))),
    EXT_WIDE("dsrl", rr | 8, ARGS(y, imm(Field::ExtendShift64, 6))),
    WIDE("dsra", rr | 19, ARGS(y, imm(Field::WordShift, 3, 0, 8))),
    EXT_WIDE("dsra", rr | 19, ARGS(y, imm(Field::ExtendShift64, 6))),
    WIDE("dsllv", rr | 20, ARGS(y, x)),
    WIDE("dsrlv", rr | 22, ARGS(y, x)),
    WIDE("dsrav", rr | 23, ARGS(y, x)),
    WIDE("dmult", rr | 28, ARGS(x, y)),
    WIDE("dmultu", rr | 29, ARGS(x, y)),
    WIDE("ddiv", rr | 30, ARGS(x, y)),
    WIDE("ddivu", rr | 31, ARGS(x, y)),
};
#undef M16_WIDE_MEM
#undef EXT_WIDE
#undef WIDE

#undef M16_SHIFT
#undef M16_BRANCH
#undef M16_RI
#undef M16_MEM
#undef ARGS
#undef EXT

constexpr auto a = reg(7, Register::Compact);
constexpr auto b = reg(4, Register::Compact);
constexpr auto c = reg(1, Register::Compact);
constexpr auto rd = reg(11);
constexpr auto rs = reg(16);
constexpr auto rt = reg(21);
constexpr auto s16 = imm(Field::Signed, 16);
constexpr auto u16 = imm(Field::Unsigned, 16);
constexpr auto p7 = imm(Field::Branch, 7, 1);
constexpr auto p10 = imm(Field::Branch, 10, 1);
constexpr auto p16 = imm(Field::Branch, 16, 1);
constexpr auto j26 = imm(Field::Jump, 26, 1);
constexpr std::uint32_t pool16c = 0b010001 << 10;
constexpr std::uint32_t pool32i = 0b010000 << 26;
constexpr std::uint32_t pool32f = 0b010101 << 26;
constexpr auto fd = reg(11, Register::Fpr);
constexpr auto fs = reg(16, Register::Fpr);
constexpr auto ft = reg(21, Register::Fpr);

constexpr Form micro_word(std::string_view name, std::uint32_t bits,
                          std::array<Operand, 4> operands = {}, Slot slot = Slot::None,
                          bool wide = false) {
    return {name, bits, operands, 4, slot, wide};
}

// MIPS Technologies MD00582 revision 5.03, chapters 4–6.
#define MICRO_MEM(name, major) micro_word(name, (major) << 26, {rt, mem(rs, s16)})
#define MICRO_SHORT_MEM(name, major, off, set) \
    Form{name, (major) << 10, {reg(7, set), mem(b, off)}}
#define MICRO_RRR(name, sub) micro_word(name, sub, {rd, rs, rt})
#define MICRO_AX(sub) (((sub) << 6) | 0b111100)
#define MICRO_IMM(name, major, off) micro_word(name, (major) << 26, {rt, rs, off})
#define MICRO_FP_MEM(name, major) micro_word(name, (major) << 26, {ft, mem(rs, s16)})
#define MICRO_FP3(name, sub) \
    micro_word(name ".s", pool32f | (sub), {fd, fs, ft}), \
    micro_word(name ".d", pool32f | (1 << 8) | (sub), {fd, fs, ft})
#define MICRO_FP2(name, sub, format) \
    micro_word(name ".s", pool32f | ((sub) << 6) | 0b111011, {ft, fs}), \
    micro_word(name ".d", pool32f | (1 << (format)) | ((sub) << 6) | 0b111011, {ft, fs})
#define MICRO_BRANCH(name, sub, slot) micro_word(name, pool32i | ((sub) << 21), {rs, p16}, slot)

inline constexpr Form micro[] = {
    {"nop", 0b000011 << 10},
    {"move", 0b000011 << 10, {reg(5), reg(0)}},
    {"movep", 0b100001 << 10,
     {reg(0, Register::Unencoded), reg(0, Register::Unencoded),
      reg(1, Register::MoveSource), reg(4, Register::MoveSource)}},
    {"addu", 0b000001 << 10, {a, c, b}},
    {"subu", (0b000001 << 10) | 1, {a, c, b}},
    {"and", pool16c | (2 << 6), {reg(3, Register::Compact), reg(0, Register::Compact)}},
    {"or", pool16c | (3 << 6), {reg(3, Register::Compact), reg(0, Register::Compact)}},
    {"xor", pool16c | (1 << 6), {reg(3, Register::Compact), reg(0, Register::Compact)}},
    {"not", pool16c, {reg(3, Register::Compact), reg(0, Register::Compact)}},
    {"li", 0b111011 << 10, {a, imm(Field::MicroLi, 7)}},
    {"andi", 0b001011 << 10, {a, b, imm(Field::MicroAnd, 4)}},
    {"addius5", 0b010011 << 10, {reg(5), imm(Field::Signed, 4, 0, 1)}},
    {"addiusp", (0b010011 << 10) | 1, {imm(Field::MicroStack, 9, 2, 1)}},
    {"addiur1sp", (0b011011 << 10) | 1, {a, imm(Field::Unsigned, 6, 2, 1)}},
    {"addiur2", 0b011011 << 10, {a, b, imm(Field::MicroAdd, 3, 0, 1)}},
    {"sll", 0b001001 << 10, {a, b, imm(Field::MicroShift, 3, 0, 1)}},
    {"srl", (0b001001 << 10) | 1, {a, b, imm(Field::MicroShift, 3, 0, 1)}},
    MICRO_SHORT_MEM("lbu", 0b000010U, imm(Field::MicroByte, 4), Register::Compact),
    MICRO_SHORT_MEM("lhu", 0b001010U, imm(Field::Unsigned, 4, 1), Register::Compact),
    MICRO_SHORT_MEM("lw", 0b011010U, imm(Field::Unsigned, 4, 2), Register::Compact),
    MICRO_SHORT_MEM("sb", 0b100010U, imm(Field::Unsigned, 4), Register::Store),
    MICRO_SHORT_MEM("sh", 0b101010U, imm(Field::Unsigned, 4, 1), Register::Store),
    MICRO_SHORT_MEM("sw", 0b111010U, imm(Field::Unsigned, 4, 2), Register::Store),
    {"lw", 0b011001 << 10, {a, mem(gp, imm(Field::Signed, 7, 2))}},
    {"lw", 0b010010 << 10, {reg(5), mem(sp, imm(Field::Unsigned, 5, 2))}},
    {"sw", 0b110010 << 10, {reg(5), mem(sp, imm(Field::Unsigned, 5, 2))}},
    {"mfhi", pool16c | (0b10000 << 5), {reg(0)}},
    {"mflo", pool16c | (0b10010 << 5), {reg(0)}},
    {"break", pool16c | (0b101000 << 4)},
    {"break", pool16c | (0b101000 << 4), {imm(Field::Unsigned, 4)}},
    {"sdbbp", pool16c | (0b101100 << 4)},
    {"sdbbp", pool16c | (0b101100 << 4), {imm(Field::Unsigned, 4)}},
    {"b", 0b110011 << 10, {p10}, 2, Slot::Either},
    {"beqz", 0b100011 << 10, {a, p7}, 2, Slot::Either},
    {"bnez", 0b101011 << 10, {a, p7}, 2, Slot::Either},
    {"jr", pool16c | (0b01100 << 5), {reg(0)}, 2, Slot::Either},
    {"jrc", pool16c | (0b01101 << 5), {reg(0)}},
    {"jraddiusp", pool16c | (0b11000 << 5), {imm(Field::Unsigned, 5, 2)}},
    {"jalr", pool16c | (0b01110 << 5), {reg(0)}, 2, Slot::Long},
    {"jalrs", pool16c | (0b01111 << 5), {reg(0)}, 2, Slot::Short},

    micro_word("nop", 0),
    micro_word("move", 0b1010010000, {rd, rs}),
    micro_word("li", 0b001100U << 26, {rt, s16}),
    micro_word("li", 0b010100U << 26, {rt, u16}),
    micro_word("addiupc", 0b011110U << 26, {reg(23, Register::Compact), imm(Field::Signed, 23, 2)}),
    micro_word("lui", pool32i | (0b01101 << 21), {rs, u16}),
    MICRO_IMM("addi", 0b000100U, s16),
    MICRO_IMM("addiu", 0b001100U, s16),
    MICRO_IMM("andi", 0b110100U, u16),
    MICRO_IMM("ori", 0b010100U, u16),
    MICRO_IMM("xori", 0b011100U, u16),
    MICRO_IMM("slti", 0b100100U, s16),
    MICRO_IMM("sltiu", 0b101100U, s16),
    MICRO_RRR("add", 0b0100010000),
    MICRO_RRR("addu", 0b0101010000),
    MICRO_RRR("and", 0b1001010000),
    MICRO_RRR("mul", 0b1000010000),
    MICRO_RRR("nor", 0b1011010000),
    MICRO_RRR("or", 0b1010010000),
    MICRO_RRR("slt", 0b1101010000),
    MICRO_RRR("sltu", 0b1110010000),
    MICRO_RRR("sub", 0b0110010000),
    MICRO_RRR("subu", 0b0111010000),
    MICRO_RRR("xor", 0b1100010000),
    micro_word("not", 0b1011010000, {rd, rs}),
    micro_word("negu", 0b0111010000, {rd, rt}),
    micro_word("sll", 0, {rt, rs, imm(Field::Unsigned, 5, 0, 11)}),
    micro_word("srl", 0b0001000000, {rt, rs, imm(Field::Unsigned, 5, 0, 11)}),
    micro_word("sra", 0b0010000000, {rt, rs, imm(Field::Unsigned, 5, 0, 11)}),
    micro_word("rotr", 0b0011000000, {rt, rs, imm(Field::Unsigned, 5, 0, 11)}),
    micro_word("sllv", 0b0000010000, {rd, rt, rs}),
    micro_word("srlv", 0b0001010000, {rd, rt, rs}),
    micro_word("srav", 0b0010010000, {rd, rt, rs}),
    micro_word("rotrv", 0b0011010000, {rd, rt, rs}),
    micro_word("seb", MICRO_AX(0b0010101100), {rt, rs}),
    micro_word("seh", MICRO_AX(0b0011101100), {rt, rs}),
    micro_word("mfhi", MICRO_AX(0b0000110101), {rs}),
    micro_word("mflo", MICRO_AX(0b0001110101), {rs}),
    micro_word("mthi", MICRO_AX(0b0010110101), {rs}),
    micro_word("mtlo", MICRO_AX(0b0011110101), {rs}),
    micro_word("mult", MICRO_AX(0b1000101100), {rs, rt}),
    micro_word("multu", MICRO_AX(0b1001101100), {rs, rt}),
    micro_word("div", MICRO_AX(0b1010101100), {reg(0, Register::Zero), rs, rt}),
    micro_word("divu", MICRO_AX(0b1011101100), {reg(0, Register::Zero), rs, rt}),
    MICRO_MEM("lb", 0b000111U),
    MICRO_MEM("lbu", 0b000101U),
    MICRO_MEM("lh", 0b001111U),
    MICRO_MEM("lhu", 0b001101U),
    MICRO_MEM("lw", 0b111111U),
    MICRO_MEM("sb", 0b000110U),
    MICRO_MEM("sh", 0b001110U),
    MICRO_MEM("sw", 0b111110U),
    micro_word("lwp", (0b001000U << 26) | (1 << 12), {rt, mem(rs, imm(Field::Signed, 12))}),
    micro_word("swp", (0b001000U << 26) | (9 << 12), {rt, mem(rs, imm(Field::Signed, 12))}),
    micro_word("clo", MICRO_AX(0b0100101100), {rt, rs}),
    micro_word("clz", MICRO_AX(0b0101101100), {rt, rs}),
    micro_word("wsbh", MICRO_AX(0b0111101100), {rt, rs}),
    micro_word("rdhwr", MICRO_AX(0b0110101100), {rt, rs}),
    micro_word("ll", (0b011000U << 26) | (3 << 12), {rt, mem(rs, imm(Field::Signed, 12))}),
    micro_word("sc", (0b011000U << 26) | (11 << 12), {rt, mem(rs, imm(Field::Signed, 12))}),
    micro_word("pref", (0b011000U << 26) | (2 << 12),
               {imm(Field::Unsigned, 5, 0, 21), mem(rs, imm(Field::Signed, 12))}),
    micro_word("cache", (0b001000U << 26) | (6 << 12),
               {imm(Field::Unsigned, 5, 0, 21), mem(rs, imm(Field::Signed, 12))}),
    micro_word("synci", pool32i | (16 << 21), {mem(rs, s16)}),
    micro_word("sdbbp", MICRO_AX(0b1101101101)),
    micro_word("sdbbp", MICRO_AX(0b1101101101), {imm(Field::Unsigned, 10, 0, 16)}),
    micro_word("break", 0b000111),
    micro_word("break", 0b000111, {imm(Field::Unsigned, 10, 0, 16)}),
    micro_word("break", 0b000111, {imm(Field::Unsigned, 10, 0, 16), imm(Field::Unsigned, 10, 0, 6)}),
    micro_word("syscall", MICRO_AX(0b1000101101)),
    micro_word("syscall", MICRO_AX(0b1000101101), {imm(Field::Unsigned, 10, 0, 16)}),
    micro_word("sync", MICRO_AX(0b0110101101)),
    micro_word("sync", MICRO_AX(0b0110101101), {imm(Field::Unsigned, 5, 0, 16)}),
    micro_word("b", 0b100101U << 26, {p16}, Slot::Either),
    micro_word("beq", 0b100101U << 26, {rs, rt, p16}, Slot::Either),
    micro_word("bne", 0b101101U << 26, {rs, rt, p16}, Slot::Either),
    micro_word("beqz", 0b100101U << 26, {rs, p16}, Slot::Either),
    micro_word("bnez", 0b101101U << 26, {rs, p16}, Slot::Either),
    MICRO_BRANCH("bltz", 0, Slot::Either),
    MICRO_BRANCH("bltzal", 1, Slot::Long),
    MICRO_BRANCH("bgez", 2, Slot::Either),
    MICRO_BRANCH("bgezal", 3, Slot::Long),
    MICRO_BRANCH("blez", 4, Slot::Either),
    MICRO_BRANCH("bnezc", 5, Slot::None),
    MICRO_BRANCH("bgtz", 6, Slot::Either),
    MICRO_BRANCH("beqzc", 7, Slot::None),
    MICRO_BRANCH("bltzals", 17, Slot::Short),
    MICRO_BRANCH("bgezals", 19, Slot::Short),
    micro_word("bal", pool32i | (3 << 21), {p16}, Slot::Long),
    micro_word("bals", pool32i | (19 << 21), {p16}, Slot::Short),
    micro_word("j", 0b110101U << 26, {j26}, Slot::Either),
    micro_word("jal", 0b111101U << 26, {j26}, Slot::Long),
    micro_word("jals", 0b011101U << 26, {j26}, Slot::Short),
    micro_word("jalx", 0b111100U << 26, {imm(Field::Exchange, 26, 2)}, Slot::Long),
    micro_word("jr", MICRO_AX(0b0000111100), {rs}, Slot::Either),
    micro_word("jalr", MICRO_AX(0b0000111100) | (31 << 21), {rs}, Slot::Long),
    micro_word("jalr", MICRO_AX(0b0000111100), {rt, rs}, Slot::Long),
    micro_word("jalrs", MICRO_AX(0b0100111100) | (31 << 21), {rs}, Slot::Short),
    micro_word("jalrs", MICRO_AX(0b0100111100), {rt, rs}, Slot::Short),
    micro_word("jalr.hb", MICRO_AX(0b0001111100) | (31 << 21), {rs}, Slot::Long),
    micro_word("jalr.hb", MICRO_AX(0b0001111100), {rt, rs}, Slot::Long),
    micro_word("jalrs.hb", MICRO_AX(0b0101111100) | (31 << 21), {rs}, Slot::Short),
    micro_word("jalrs.hb", MICRO_AX(0b0101111100), {rt, rs}, Slot::Short),

    MICRO_FP_MEM("lwc1", 0b100111U),
    MICRO_FP_MEM("swc1", 0b100110U),
    MICRO_FP_MEM("ldc1", 0b101111U),
    MICRO_FP_MEM("sdc1", 0b101110U),
    MICRO_FP3("add", 0b00110000),
    MICRO_FP3("sub", 0b01110000),
    MICRO_FP3("mul", 0b10110000),
    MICRO_FP3("div", 0b11110000),
    MICRO_FP2("abs", 0b0001101, 13),
    MICRO_FP2("mov", 0b0000001, 13),
    MICRO_FP2("neg", 0b0101101, 13),
    MICRO_FP2("sqrt", 0b00101000, 14),
    MICRO_FP2("cvt.w", 0b00100100, 14),
    MICRO_FP2("cvt.l", 0b00000100, 14),
    MICRO_FP2("trunc.w", 0b10101100, 14),
    MICRO_FP2("trunc.l", 0b10001100, 14),
    micro_word("mfc1", pool32f | (0b10000000 << 6) | 0b111011, {rt, fs}),
    micro_word("mtc1", pool32f | (0b10100000 << 6) | 0b111011, {rt, fs}),
    micro_word("mfhc1", pool32f | (0b11000000 << 6) | 0b111011, {rt, fs}),
    micro_word("mthc1", pool32f | (0b11100000 << 6) | 0b111011, {rt, fs}),

    // microMIPS64, MD00594 instruction diagrams.
    micro_word("dadd", (0b010110U << 26) | 0b100010000, {rd, rs, rt}, Slot::None, true),
    micro_word("daddu", (0b010110U << 26) | 0b101010000, {rd, rs, rt}, Slot::None, true),
    micro_word("dsub", (0b010110U << 26) | 0b110010000, {rd, rs, rt}, Slot::None, true),
    micro_word("dsubu", (0b010110U << 26) | 0b111010000, {rd, rs, rt}, Slot::None, true),
    micro_word("daddiu", 0b010111U << 26, {rt, rs, s16}, Slot::None, true),
    micro_word("ld", 0b110111U << 26, {rt, mem(rs, s16)}, Slot::None, true),
    micro_word("sd", 0b110110U << 26, {rt, mem(rs, s16)}, Slot::None, true),
    micro_word("lwu", (0b011000U << 26) | (14 << 12),
               {rt, mem(rs, imm(Field::Signed, 12))}, Slot::None, true),
    micro_word("dclo", (0b010110U << 26) | MICRO_AX(0b0100101100), {rt, rs}, Slot::None, true),
    micro_word("dclz", (0b010110U << 26) | MICRO_AX(0b0101101100), {rt, rs}, Slot::None, true),
    micro_word("dsll", 0b010110U << 26, {rt, rs, imm(Field::Unsigned, 5, 0, 11)}, Slot::None, true),
    micro_word("dsrl", (0b010110U << 26) | 0b001000000,
               {rt, rs, imm(Field::Unsigned, 5, 0, 11)}, Slot::None, true),
    micro_word("dsra", (0b010110U << 26) | 0b010000000,
               {rt, rs, imm(Field::Unsigned, 5, 0, 11)}, Slot::None, true),
    micro_word("drotr", (0b010110U << 26) | 0b011000000,
               {rt, rs, imm(Field::Unsigned, 5, 0, 11)}, Slot::None, true),
};
#undef MICRO_MEM
#undef MICRO_SHORT_MEM
#undef MICRO_RRR
#undef MICRO_AX
#undef MICRO_IMM
#undef MICRO_BRANCH
#undef MICRO_FP_MEM
#undef MICRO_FP3
#undef MICRO_FP2

// MD00594 revision 6.05, sections 5.4 and 5.5. The compact control
// transfers have no delay slots. The old and new forms share opcode
// space, so the assembler must select a table before matching operands.
inline constexpr Form micro_r6[] = {
    micro_word("nop", 0),
    micro_word("lui", 0b000100U << 26, {rt, u16}),
    micro_word("aui", 0b000100U << 26, {rt, rs, u16}),
    micro_word("addiupc", 0b011110U << 26, {rt, imm(Field::Signed, 19, 2)}),
    micro_word("lapc", 0b011110U << 26, {rt, imm(Field::Signed, 19, 2)}),
    micro_word("lwpc", (0b011110U << 26) | (1 << 19), {rt, imm(Field::Signed, 19, 2)}),
    micro_word("auipc", (0b011110U << 26) | (30 << 16), {rt, s16}),
    micro_word("aluipc", (0b011110U << 26) | (31 << 16), {rt, s16}),
    {"bc", 0b110011U << 10, {p10}},
    {"beqzc", 0b100011U << 10, {a, p7}},
    {"bnezc", 0b101011U << 10, {a, p7}},
    micro_word("bc", 0b100101U << 26, {imm(Field::Branch, 26, 1)}),
    micro_word("balc", 0b101101U << 26, {imm(Field::Branch, 26, 1)}),
    micro_word("beqzc", 0b100000U << 26, {reg(21, Register::Nonzero), imm(Field::Branch, 21, 1)}),
    micro_word("bnezc", 0b101000U << 26, {reg(21, Register::Nonzero), imm(Field::Branch, 21, 1)}),
    micro_word("jic", 0b100000U << 26, {rs, s16}),
    micro_word("jialc", 0b101000U << 26, {rs, s16}),
    {"jrc", pool16c | 0b00011, {reg(5)}},
    {"jalrc", pool16c | 0b01011, {reg(5)}},
    {"jrcaddiusp", pool16c | 0b10011, {imm(Field::Unsigned, 5, 2, 5)}},
    micro_word("jrc", 0b100000U << 26, {rs}),
    micro_word("jalrc", (31 << 21) | (0b0000111100 << 6) | 0b111100, {rs}),
    micro_word("jalrc", (0b0000111100 << 6) | 0b111100, {rt, rs}),
    micro_word("jalrc.hb", (31 << 21) | (0b0001111100 << 6) | 0b111100, {rs}),
    micro_word("jalrc.hb", (0b0001111100 << 6) | 0b111100, {rt, rs}),
};

// These Release 5 word encodings retain their layout in Release 6.
constexpr bool shared_micro_word(const Form& form) {
    if (form.size != 4 || form.wide || form.slot != Slot::None) return false;
    constexpr std::string_view names[]{
        "li", "addiu", "andi", "ori", "xori", "slti", "sltiu", "add",
        "addu", "and", "nor", "or", "slt", "sltu", "sub", "subu", "xor", "not",
        "negu", "sll", "srl", "sra", "rotr", "sllv", "srlv", "srav", "rotrv",
        "seb", "seh", "lb", "lbu", "lh", "lhu", "lw", "sb", "sh", "sw",
        "break", "syscall", "sync", "lwc1", "swc1", "ldc1", "sdc1",
    };
    for (const auto name : names) if (name == form.name) return true;
    return false;
}

} // namespace compressed
} // namespace cross::mips
