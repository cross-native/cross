// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/arm/instructions.hpp"
#include "target/subtarget.hpp"

#include <bit>

namespace cross::arm {

enum class Op : std::uint16_t {
    None,
#define X(id, name) id,
#include "target/arm/opcodes.def"
#undef X
    Count
};

// The selector and all later rewrites must agree on Operand2 and on
// each addressing mode, including accesses introduced after allocation.
struct Encoding {
    explicit Encoding(const Subtarget& cpu) : thumb(cpu.has_feature("thumb")), idiv(cpu.has_feature("idiv")),
        t16(thumb && !cpu.has_feature("v6t2") && !cpu.has_feature("v7-m")),
        low_move(cpu.has_feature("v6") || cpu.has_feature("v6-m")), blx(cpu.has_feature("v5t")) {}
    explicit Encoding(bool t) : thumb(t) {}
    bool thumb;
    bool idiv{};
    bool t16{};
    bool low_move{};
    bool blx{};

    static bool thumb1(const CompilerOptions& options) {
        return resolved_bool(options, "m.thumb", false) && !resolved_bool(options, "m.v6t2", false) &&
               !resolved_bool(options, "m.v7-m");
    }
    static bool single_only(const Subtarget& cpu) {
        return cpu.has_feature("fpv4-sp-d16") || cpu.has_feature("fpv5-sp-d16");
    }
    static bool dsp(const Subtarget& cpu) {
        return cpu.has_feature("v6") && (!cpu.has_feature("v6-m") || cpu.has_feature("v7e-m"));
    }
    static bool v7(const Subtarget& cpu) {
        return cpu.has_feature("v7-a") || cpu.has_feature("v7-m");
    }
    bool interwork_product(const Subtarget& cpu) const {
        if (!t16 || !cpu.has_feature("a32")) return false;
        const auto latency = [&](std::string_view op) { return cpu.latency(*find_instruction_cost(cpu.target(), op)); };
        // Compare at both ends: one-cycle word fetch, and a 16-bit
        // bus with 2-cycle sequential and 4-cycle first accesses.
        // Allow a Thumb alignment NOP and a refill at each BX.
        const auto profitable = [&](unsigned half, unsigned word, unsigned refill) {
            const auto visit = 2 * half + 3 * word + latency("umull") - 1 +
                               2 * (latency("bx") - 1 + refill);
            const auto parts = 18 * half + 4 * (latency("mul") - 1);
            return visit <= parts;
        };
        return profitable(1, 1, 0) && profitable(2, 4, 2);
    }
    bool vfp(const Subtarget& cpu) const { return !t16 && cpu.has_feature("vfpv2"); }
    bool sp_offset(Op op, std::int64_t n) const {
        if (!t16) return displacement(op, n);
        return (op == Op::Ldr || op == Op::Str) && n >= 0 && n <= 1020 && n % 4 == 0;
    }

    bool modified(std::uint32_t n) const {
        if (t16) return n < 256;
        if (thumb) return thumb_modified(n).has_value();
        for (int i = 0; i < 32; i += 2) if (std::rotl(n, i) < 256) return true;
        return false;
    }
    bool immediate(Op op, std::uint32_t n) const {
        if (t16) return (op == Op::Add || op == Op::Sub || op == Op::Cmp) && n < 256;
        return (thumb && (op == Op::Add || op == Op::Sub) && n < 4096) || modified(n);
    }
    bool shift_operand(bool by_register) const { return !t16 && (!thumb || !by_register); }
    bool reverse_carry() const { return !thumb; }

    // Leave room for one branch per destination beyond the inline
    // table, even if every case precedes its dispatch.
    bool table_branch(std::size_t entries) const { return thumb && !t16 && entries <= 131070 / 6; }

    static bool extra(Op op) {
        return op == Op::Ldrh || op == Op::Ldrsb || op == Op::Ldrsh || op == Op::Strh;
    }
    bool displacement(Op op, std::int64_t n) const {
        if (op == Op::Vldr || op == Op::Vstr) return n % 4 == 0 && n >= -1020 && n <= 1020;
        if (t16) {
            if (op == Op::Ldrsb || op == Op::Ldrsh) return false;
            const int unit = op == Op::Ldr || op == Op::Str ? 4 : op == Op::Ldrh || op == Op::Strh ? 2 : 1;
            return n >= 0 && n % unit == 0 && n < 32 * unit;
        }
        if (thumb) return n >= -255 && n <= 4095;
        const auto bound = extra(op) ? 255 : 4095;
        return n >= -bound && n <= bound;
    }
    bool update(Op op, std::int64_t n) const {
        if (t16) return false;
        return thumb ? n >= -255 && n <= 255 : displacement(op, n);
    }
    bool index(Op op, unsigned shift) const {
        if (op == Op::Vldr || op == Op::Vstr) return false;
        if (t16) return shift == 0;
        return thumb ? shift <= 3 : !shift || !extra(op);
    }
    bool multiple(std::int64_t offset, int bytes) const {
        if (t16) return false;
        return !offset || offset == -bytes || (!thumb && (offset == 4 || offset == 4 - bytes));
    }
    bool dual(std::int64_t offset, unsigned first, unsigned second) const {
        if (t16) return false;
        if (thumb) return offset % 4 == 0 && offset >= -1020 && offset <= 1020;
        return offset >= -255 && offset <= 255 && !(first & 1) && second == first + 1;
    }
};

} // namespace cross::arm
