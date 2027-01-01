// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/target.hpp"

#include "common/options.hpp"
#include "target/arm/assembler.hpp"
#include "target/arm/elf.hpp"
#include "target/arm/encoding.hpp"
#include "target/arm/instructions.hpp"
#include "target/arm/linker.hpp"
#include "target/subtarget.hpp"
#include "target/permutation.hpp"

#include <bit>
#include <deque>

namespace cross {
namespace {

std::vector<RegisterEntry> registers() {
    static std::deque<std::string> names;
    const auto name = [](char prefix, unsigned i) -> std::string_view {
        return names.emplace_back(prefix + std::to_string(i));
    };
    using Modes = std::vector<RegisterEntry::ScalarMode>;
    std::vector<RegisterEntry> result;
    for (unsigned i = 0; i < 16; ++i) {
        const auto r = name('r', i);
        result.push_back({r, r, 32, "integer", "arm", true,
                          i >= 13 ? Modes{} : Modes{{8, false}, {16, false}, {32, false}}, i >= 13, {{32, false}}});
        const auto d = name('d', i);
        result.push_back({d, d, 64, "floating", "vfpv2", false, {{64, true}}, false, {{64, true}}});
        result.back().instruction_vector_values = true;
        for (unsigned lane : {0U, 1U})
            result.push_back({name('s', 2 * i + lane), d, 32, "floating", "vfpv2", false,
                              {{32, true}}, false, {{32, true}}});
    }
    for (unsigned i = 16; i < 32; ++i) {
        const auto d = name('d', i);
        result.push_back({d, d, 64, "floating", "vfpv3", false, {{64, true}}, false, {{64, true}}, true});
    }
    for (unsigned i = 0; i < 16; ++i) {
        const auto q = name('q', i);
        result.push_back({q, name('d', 2 * i), 128, "floating", "neon", false, {}, false, {}, true});
    }
    result.push_back({"apsr", "apsr", 32, "special", "arm", false, {}});
    result.push_back({"fpscr", "fpscr", 32, "special", "vfpv2", false, {}});
    return result;
}

#define LIST(...) {__VA_ARGS__}
const SubtargetTable subtargets{
    "arm",
    {
#define FACT(name, prereq, conflicts) {name, false, false, LIST prereq, LIST conflicts},
#define ANY(name, description, choices) {name, false, true, {}, {}, {LIST choices}},
#define VFP(name, description, prereq) {name, false, true, LIST prereq, {}, {}, {}, {"classic-vfp"}},
#define UNIT(name, description, conflicts) {name, false, true, {"v7e-m", "vfpv3-d16"}, LIST conflicts},
#define X(spelling, description, prerequisites, ...) {spelling, false, true, LIST prerequisites, {}, {}, {__VA_ARGS__}},
#include "target/arm/features.def"
#undef X
#undef UNIT
#undef VFP
#undef ANY
#undef FACT
    },
    {{"alu", 1, 32}, {"load", 1, 64}, {"multiply", 1, 64}, {"branch-penalty", 0, 64}, {"multiple-setup", 0, 64},
     {"load.use", 0, 64, true}, {"load.address", 0, 64, true}, {"load.store", 0, 64, true},
     {"address.extra", 0, 64, true}, {"shift.extra", 0, 64, true}, {"multiply.accumulate", 0, 64, true},
     {"load.double", 0, 64, true}, {"load.multiple", 0, 64, true}, {"vload", 0, 64, true},
     {"vmov.in", 0, 64, true}, {"vmov.out", 0, 64, true}, {"fadd", 0, 64, true},
     {"fmul", 0, 64, true}, {"fmla", 0, 64, true}, {"fmla.accumulate", 0, 64, true},
     {"simd", 0, 64, true}, {"simd.mul", 0, 64, true}, {"simd.accumulate", 0, 64, true},
     {"load.narrow", 1, 64, true}, {"load.pipeline", 0, 1, true}, {"multiply.use", 1, 64, true},
     {"multiply.issue", 1, 64, true}, {"fp.double.extra", 0, 1, true}, {"fmul.accumulate", 1, 64, true},
     {"pair.fp", 0, 1, true}},
    "thumb",
};
#undef LIST

const InstructionModel instructions{32, arm::operand_type, arm::register_number, {}, {}, {}, {}, {}, 0, {"r13"}};

std::vector<InstructionCostId> integer_operation(const Subtarget& cpu, CostedIntegerOperation op,
                                                 const IntegerOperationCostQuery& query) {
    using O = CostedIntegerOperation;
    const auto cost = [&](std::string_view name) { return *find_instruction_cost(cpu.target(), name); };
    // Wide legalization builds the upper doubleword from four full products.
    if (query.bits == 64 && !query.native_only && op == O::MultiplyHigh)
        return std::vector<InstructionCostId>(4, cost("umull"));
    if (query.bits == 8 || query.bits == 16) {
        const bool byte = query.bits == 8;
        if (op == O::Load) {
            if (!query.is_signed) return {cost(byte ? "ldrb" : "ldrh")};
            // Thumb-1 signed loads require a register offset. The general
            // addressing form loads unsigned and extends separately.
            if (arm::Encoding(cpu).t16) return {};
            return {cost(byte ? "ldrsb" : "ldrsh")};
        }
        if (op == O::SignExtend) {
            if (cpu.has_feature("v6")) return {cost(byte ? "sxtb" : "sxth")};
            return {cost("mov"), cost("mov")};
        }
    }
    if (query.bits != 32) return {};
    if (arm::Encoding(cpu).t16 && op == O::MultiplyHigh) {
        if (arm::Encoding(cpu).interwork_product(cpu)) {
            // Two interworking branches, a return address and a long multiply.
            return {cost("bx"), cost(query.is_signed ? "smull" : "umull"), cost("add"), cost("bx")};
        }
        if (query.native_only) return {};
        // Four halfword products plus their shifts and carries.
        std::vector<InstructionCostId> path(4, cost("mul"));
        path.resize(query.is_signed && !cpu.has_feature("v6-m") ? 24 : 18, cost("add"));
        return path;
    }
    switch (op) {
    case O::Multiply: return {cost("mul")};
    case O::MultiplyHigh: return {cost(query.is_signed ? "smull" : "umull")};
    case O::Add: return {cost("add")};
    case O::CompareLess: {
        if (!query.immediate) return {};
        const arm::Encoding encoding(cpu);
        const auto n = static_cast<std::uint32_t>(*query.immediate);
        if (encoding.modified(n)) return {cost("cmp")};
        if (!encoding.t16 && encoding.modified(-n)) return {cost("cmn")};
        return {};
    }
    case O::Subtract:
        // A constant minuend requires reverse subtraction.
        if (query.native_only && query.immediate) {
            const arm::Encoding encoding(cpu);
            const auto n = static_cast<std::uint32_t>(*query.immediate);
            // On M-profile a nonzero immediate needs a wide RSB. Do
            // not count it as a cheap replacement for a narrow add,
            // particularly when the result feeds an IT block.
            if (n && (encoding.t16 || cpu.has_feature("v7-m") || !encoding.modified(n))) return {};
            return {cost("rsb")};
        }
        return {cost("sub")};
    case O::ShiftLeft: return {cost("mov")};
    case O::Negate: return {cost("rsb")};
    case O::Divide:
        if (cpu.has_feature("idiv")) return {cost(query.is_signed ? "sdiv" : "udiv")};
        if (query.native_only) return {};
        // The two initializations and the restoring loop, excluding sign handling.
        return {cost("mov"), cost("mov"), cost("adds"), cost("adc"), cost("cmp"),
                cost("sub"), cost("adc"), cost("subs"), cost("b")};
    default: return {};
    }
}

// NEON arithmetic is lane-wise. Integer division and double-precision
// arithmetic have no packed form. A variable right shift negates the
// per-lane counts and uses the signed shift-count form of VSHL.
std::vector<InstructionCostId> vector_operation(const Subtarget& cpu, const VectorOperationCostQuery& q) {
    using O = CostedVectorOperation;
    const auto bits = q.element_bits;
    if (!cpu.has_feature("neon") || (q.vector_bits != 64 && q.vector_bits != 128) ||
        (bits != 8 && bits != 16 && bits != 32 && bits != 64) ||
        (q.floating && (bits != 32 || !cpu.vector_float_allowed()))) return {};
    const auto kind = q.floating ? ".f" : ".i";
    const auto type = kind + std::to_string(bits);
    const auto order = (q.floating ? ".f" : q.unsigned_order ? ".u" : ".s") + std::to_string(bits);
    std::string op;
    switch (q.operation) {
    case O::Add: op = "vadd" + type; break;
    case O::Subtract: op = "vsub" + type; break;
    case O::Multiply: if (bits == 64) return {}; op = "vmul" + type; break;
    case O::PackSignedToFloat: {
        if (!q.floating) return {};
        const auto cost = [&](std::string_view name) { return *find_instruction_cost(cpu.target(), name); };
        std::vector<InstructionCostId> path(q.vector_bits / bits, cost("vmov.32"));
        path.front() = cost("vdup.32");
        path.push_back(cost("vcvt.f32.s32"));
        return path;
    }
    case O::SignedLanesToFloat: if (!q.floating) return {}; op = "vcvt.f32.s32"; break;
    case O::UnsignedLanesToFloat: if (!q.floating) return {}; op = "vcvt.f32.u32"; break;
    case O::SaturatingFloatToSigned: if (!q.floating) return {}; op = "vcvt.s32.f32"; break;
    case O::SaturatingFloatToUnsigned: if (!q.floating) return {}; op = "vcvt.u32.f32"; break;
    case O::BroadcastWord:
        if (bits != 16 && bits != 32) return {};
        op = "vdup." + std::to_string(bits);
        break;
    case O::PackBytePairs: {
        if (bits != 16 || q.vector_bits != 128) return {};
        const auto cost = [&](std::string_view name) { return *find_instruction_cost(cpu.target(), name); };
        return {cost("vand"), cost("vshl.i16"), cost("vorr")};
    }
    case O::BitAnd: op = "vand"; break;
    case O::BitOr: op = "vorr"; break;
    case O::BitXor: op = "veor"; break;
    case O::ShiftLeft: op = "vshl" + type; break;
    case O::ShiftRightArithmetic: op = "vshr.s" + std::to_string(bits); break;
    case O::ShiftRightLogical: op = "vshr.u" + std::to_string(bits); break;
    case O::Compare: if (bits == 64) return {}; op = "vcgt" + order; break;
    case O::Select: op = "vbsl"; break;
    case O::ByteSum: case O::ByteDistanceSum: case O::EqualByteCount: {
        if (q.vector_bits != 128 || bits != 32 || q.floating) return {};
        const auto cost = [&](std::string_view name) { return *find_instruction_cost(cpu.target(), name); };
        std::vector<InstructionCostId> path;
        if (q.operation == O::ByteDistanceSum) path.push_back(cost("vabd.u8"));
        if (q.operation == O::EqualByteCount) path = {cost("vceq.i8"), cost("vneg.s8")};
        path.push_back(cost("vpaddl.u8"));
        path.push_back(cost("vpaddl.u16"));
        return path;
    }
    case O::Extremum: if (bits == 64) return {}; op = "vmin" + order; break;
    case O::LaneBswap:
        if (bits != 16 && bits != 32 && bits != 64) return {};
        op = "vrev" + std::to_string(bits) + ".8"; break;
    case O::LaneClz: if (bits == 64) return {}; op = "vclz" + type; break;
    case O::WideningMultiply:
        if (bits < 16 || q.vector_bits != 128 || q.floating) return {};
        op = "vmull.s" + std::to_string(bits / 2);
        break;
    case O::SignedFractionalMultiply: case O::SignedMultiplyHigh: case O::UnsignedMultiplyHigh: {
        if (bits == 64 || q.vector_bits != 128 || q.floating) return {};
        const auto name = q.operation == O::UnsignedMultiplyHigh ? "vmull.u" : "vmull.s";
        const auto mul = find_instruction_cost(cpu.target(), name + std::to_string(bits));
        const auto narrow = find_instruction_cost(cpu.target(), "vshrn.i" + std::to_string(2 * bits));
        if (!mul || !narrow) return {};
        return {*mul, *mul, *narrow, *narrow};
    }
    case O::LanePopcount: {
        std::vector<InstructionCostId> path{*find_instruction_cost(cpu.target(), "vcnt.8")};
        for (unsigned n = 8; n < bits; n *= 2)
            path.push_back(*find_instruction_cost(cpu.target(), "vpaddl.u" + std::to_string(n)));
        return path;
    }
    case O::SignExtendLow: case O::SignExtendHigh: case O::SignExtendHalfWidth:
    case O::ZeroExtendLow: case O::ZeroExtendHigh: case O::ZeroExtendHalfWidth:
    case O::SignedPairSum: case O::UnsignedPairSum: {
        if (q.vector_bits != 128 || bits < 16 || q.floating) return {};
        const bool sign = q.operation == O::SignExtendLow || q.operation == O::SignExtendHigh ||
                          q.operation == O::SignExtendHalfWidth || q.operation == O::SignedPairSum;
        op = q.operation == O::SignedPairSum || q.operation == O::UnsignedPairSum ? "vpaddl." : "vmovl.";
        op += sign ? "s" : "u";
        op += std::to_string(bits / 2);
        break;
    }
    case O::TruncateLanes: case O::SaturateSigned: case O::SaturateUnsigned: case O::SaturateSignedToUnsigned:
    case O::ShiftNarrow: case O::RoundShiftNarrow: {
        if (q.vector_bits != 128 || bits == 64 || q.floating) return {};
        op = q.operation == O::TruncateLanes ? "vmovn.i" : q.operation == O::SaturateSigned ? "vqmovn.s" :
             q.operation == O::SaturateUnsigned ? "vqmovn.u" : q.operation == O::SaturateSignedToUnsigned ?
             "vqmovun.s" : q.operation == O::ShiftNarrow ? "vshrn.i" : "vrshrn.i";
        if (const auto cost = find_instruction_cost(cpu.target(), op + std::to_string(2 * bits)))
            return {*cost, *cost};
        return {};
    }
    case O::UnsignedRoundedAverage: if (bits == 64) return {}; op = "vrhadd.u" + std::to_string(bits); break;
    case O::UnsignedSaturatingAdd: if (bits == 64) return {}; op = "vqadd.u" + std::to_string(bits); break;
    case O::SignedAbsoluteDifference: if (bits == 64) return {}; op = "vabd.s" + std::to_string(bits); break;
    case O::UnsignedAbsoluteDifference: if (bits == 64) return {}; op = "vabd.u" + std::to_string(bits); break;
    default: return {};
    }
    if (const auto cost = find_instruction_cost(cpu.target(), op)) return {*cost};
    return {};
}

// A register permutation may join the end of one input to the start
// of another. Reversing a Q needs one reversal per D, then a half swap.
std::optional<PermutationRecipe> permutation(const Subtarget& cpu, const LanePermutation& q) {
    if (!cpu.has_feature("neon") || (q.bits() != 64 && q.bits() != 128) ||
        q.element_bits > 32 || (q.floating && !cpu.vector_float_allowed())) return {};
    const auto cost = [&](const std::string& name) { return *find_instruction_cost(cpu.target(), name); };
    const auto lanes = q.count(), width = q.element_bits;
    const auto first = q.lanes.front() / lanes, last = q.lanes.back() / lanes;
    const auto start = q.lanes.front() % lanes;
    const auto matches = [&](auto lane) {
        for (unsigned i = 0; i < lanes; ++i) if (q.lanes[i] != lane(i)) return false;
        return true;
    };
    PermutationChoice choice{cpu};
    const auto bits = std::to_string(width);
    if (matches([&](unsigned) { return q.lanes[0]; }))
        choice.offer({{cost("vdup." + bits), first, first, start, width}});
    if (matches([&](unsigned i) {
            return (i + start < lanes ? first : last) * lanes + (i + start) % lanes;
        })) choice.offer({{cost("vext.8"), first, last, start * width / 8, 8}});
    for (unsigned group = 2 * width; group <= 64; group *= 2) {
        const auto mask = group / width - 1;
        const PermutationStep step{cost("vrev" + std::to_string(group) + "." + bits), first, first, 0, width};
        if (matches([&](unsigned i) { return first * lanes + (i ^ mask); })) choice.offer({step});
        if (group == 64 && q.bits() == 128 &&
            matches([&](unsigned i) { return first * lanes + lanes - 1 - i; }))
            choice.offer({step, {cost("vext.8"), 2, 2, 8, 8}});
    }
    for (unsigned h = 0; h != 2; ++h) {
        const auto test = [&](std::string op, unsigned other, auto index) {
            if (!matches([&](unsigned i) {
                    const auto j = index(i);
                    return (j < lanes ? first : other) * lanes + j % lanes;
                })) return;
            if (width == 32 && lanes == 2) op = "vtrn.";
            choice.offer({{cost(op + bits), first, other, h, width}}, 1);
        };
        test("vzip.", q.lanes[1] / lanes, [&](unsigned i) { return (i % 2) * lanes + h * (lanes / 2) + i / 2; });
        test("vuzp.", q.lanes[lanes / 2] / lanes, [&](unsigned i) { return 2 * i + h; });
        test("vtrn.", q.lanes[1] / lanes, [&](unsigned i) { return (i % 2) * lanes + (i & ~1U) + h; });
    }
    return choice.best;
}

TargetInfo make_target() {
    TargetInfo result;
    result.architecture = "arm";
    result.triple_prefixes = {{"arm-", 32}, {"armv4t-", 32}, {"armv5te-", 32}, {"armv6k-", 32},
                              {"armv7-", 32}, {"armv7a-", 32}, {"thumbv6m-", 32},
                              {"thumbv7m-", 32}, {"thumbv7em-", 32}};
    result.data_layout = {ByteOrder::Little, 8, 16, 8, BitFieldOrder::LeastSignificantFirst,
                          CodeAddressRepresentation::Flat, {}};
    result.data_layout.vector_alignment_limit = 8;
    result.registers = registers();
    result.options = {
        {"m.tls-dialect", {}, OptionValueKind::Enumeration, std::string("gnu2"), {"gnu2"}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Partial, "ELF TLS descriptor dialect"},
        {"m.arch", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0, OptionCategory::Target, false,
         OptionImplementation::Partial, "ARM CPU"},
        {"m.tune", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0, OptionCategory::Target, true,
         OptionImplementation::Partial, "ARM scheduling and cost CPU"},
        {"m.risc-cisc-balance", {}, OptionValueKind::Unsigned, std::uint64_t{50}, {}, 0, 100,
         OptionCategory::Target, true, OptionImplementation::Partial,
         "continuous MIR cost position: 0 is RISC-like, 100 is CISC-like"},
    };
#define FACT(...)
#define ANY(spelling, description, ...) X(spelling, description, ())
#define UNIT ANY
#define VFP ANY
#define X(spelling, description, prerequisites, ...) \
    result.options.push_back({"m." spelling, {}, OptionValueKind::Boolean, false, {}, 0, 0, \
                              OptionCategory::Target, false, OptionImplementation::Partial, description});
#include "target/arm/features.def"
#undef X
#undef UNIT
#undef VFP
#undef ANY
#undef FACT
    result.subtargets = &subtargets;
    result.address_spaces = {{0, 0, 0, 0, true, true, true, true, false, true, true}};
    result.instruction_model = &instructions;
    result.places_naked_endpoints = true;
    result.supports_manual_variadic_parameters = true;
    result.supports_manual_tail_outputs = true;
    result.descriptor_tls = true;
    result.language_features = {{"thread_local", "m.v6k"}, {"fixed_vectors", {}}, {"integer128", {}}, {"variadics", {}},
        {"atomics", {}, [](const CompilerOptions& o) {
            return (resolved_bool(o, "m.v6k") || resolved_bool(o, "m.v7-m")) && !arm::Encoding::thumb1(o);
        }}};
    result.lock_free_atomic_widths = {{8, {"v6k"}}, {16, {"v6k"}}, {32, {"v6k"}},
                                      {8, {"v7-m"}}, {16, {"v7-m"}}, {32, {"v7-m"}}, {64, {"v6k"}, false, 8}};
    result.software_float_expansion = [](const Subtarget& cpu, bool native) {
        if (!native) return SoftwareFloatExpansion::None;
        if (!arm::Encoding(cpu).vfp(cpu)) return SoftwareFloatExpansion::Binary32_64_128;
        return arm::Encoding::single_only(cpu) ? SoftwareFloatExpansion::Binary64_128 : SoftwareFloatExpansion::None;
    };
    result.shared_operation_features = [](const Subtarget& cpu) -> std::vector<std::string> {
        if (!arm::Encoding(cpu).t16 || !cpu.has_feature("a32")) return {};
        // Keep the Thumb-1 caller's integer-only register file in A32.
        if (cpu.has_feature("vfpv2")) return {"no-thumb", "no-vfpv2"};
        return {"no-thumb"};
    };
    result.select_pair_arithmetic = true;
    result.cost_model.register_pressure = [](const Subtarget& cpu, const CompilerOptions&, const RegisterPressureQuery&) {
        const arm::Encoding encoding(cpu);
        RegisterPressureModel model;
        model.spills_around_loops = true;
        model.integer = {"integer", 32, 0, {"r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7"}, 1};
        if (!encoding.t16) {
            for (const auto r : {"r8", "r9", "r10", "r11", "r12", "r14"}) model.integer.registers.push_back(r);
            model.integer.scratch_registers = 2;
        }
        if (!encoding.vfp(cpu)) return model;
        // A double takes two singles, a vector four.
        const unsigned bits = cpu.has_feature("neon") ? 128 : 64;
        model.floating = {"floating", bits, bits == 128 ? bits : 0U, {}};
        model.floating.part_bits = 32;
        for (const auto& reg : cpu.target().registers)
            if (reg.register_class == "floating" && reg.bits == bits && cpu.supports_registry_feature(reg.feature))
                model.floating.registers.push_back(reg.name);
        return model;
    };
    result.cost_model.carry_flag = true;
    result.cost_model.long_product = [](const Subtarget& cpu) { return !arm::Encoding(cpu).t16; };
    result.cost_model.cheaper_zero_branch = true;
    result.cost_model.zero_test_branch = [](const Subtarget& cpu) {
        const arm::Encoding encoding(cpu);
        return encoding.thumb && !encoding.t16;
    };
    result.cost_model.shifted_operand = [](const Subtarget& cpu) {
        return arm::Encoding(cpu).shift_operand(false);
    };
    result.cost_model.integer_operation = integer_operation;
    result.cost_model.bit_operation = [](const Subtarget& cpu, CostedBitOperation op, unsigned bits) {
        std::vector<InstructionCostId> path;
        // ROR is MOV with a rotated second operand. A variable left
        // rotate also needs the negated count.
        if (bits == 32 && (op == CostedBitOperation::RotateRight || op == CostedBitOperation::RotateLeft)) {
            if (op == CostedBitOperation::RotateLeft)
                path.push_back(*find_instruction_cost(cpu.target(), "rsb"));
            path.push_back(*find_instruction_cost(cpu.target(), "mov"));
        }
        if (op == CostedBitOperation::CountLeadingZeros && bits == 32 && !arm::Encoding(cpu).t16 && cpu.has_feature("v5te"))
            path.push_back(*find_instruction_cost(cpu.target(), "clz"));
        if (op == CostedBitOperation::ByteSwap && (bits == 16 || bits == 32) && arm::Encoding(cpu).low_move)
            path.push_back(*find_instruction_cost(cpu.target(), bits == 16 ? "rev16" : "rev"));
        return path;
    };
    // UBFX or an extension, AND or BIC with an immediate, or a pair of shifts.
    result.cost_model.shifted_mask = [](const Subtarget& cpu, unsigned bits, int left, std::uint64_t mask) {
        const arm::Encoding encoding(cpu);
        const auto kept = static_cast<std::uint32_t>(mask), all = UINT32_MAX >> (32 - bits);
        const unsigned shift = left != 0;
        if (kept == all) return shift;
        // Small code shares a mask in a register among its readers.
        if (encoding.t16) return 1U + shift;
        const bool low = !(kept & (kept + 1U));
        if (low && ((left <= 0 && arm::Encoding::v7(cpu)) ||
                    (!left && encoding.low_move && (kept == 0xffU || kept == 0xffffU)))) return 1U;
        if (encoding.modified(kept) || encoding.modified(~kept)) return 1U + shift;
        const auto high = ~kept & all;
        if (low || !(high & (high + 1U))) return 2U;
        return 1U + shift + cpu.integer_constant_materialization_cost({bits, kept, 0, false});
    };
    result.cost_model.immediate_bit_set = [](unsigned bits, std::uint64_t) { return bits == 32; };
    result.cost_model.integer_operand_registers = [](const Subtarget& cpu) {
        return arm::Encoding(cpu).t16 ? 8U : 0U;
    };
    result.cost_model.memory_access = [](const Subtarget& cpu, const CompilerOptions&, const MemoryAccessCostQuery& q) {
        if (q.vector) return cpu.has_feature("neon") && (q.bytes == 8 || q.bytes == 16) ? q.count : 0U;
        // A scalar doubleword in a NEON loop is still a pair of
        // ordinary word accesses before multiple-transfer formation.
        if (q.bytes == 8 && cpu.has_feature("neon") && (q.alignment >= 4 || cpu.has_feature("unaligned-access")))
            return 2 * q.count;
        if (q.bytes != 1 && q.bytes != 2 && q.bytes != 4) return 0U;
        return q.alignment >= q.bytes || cpu.has_feature("unaligned-access") ? q.count : 0U;
    };
    result.cost_model.base_displacement = [](std::uint64_t bytes, std::int64_t n) {
        // This CPU-independent estimate uses the default execution state.
        const auto op = bytes == 8 ? arm::Op::Vldr : bytes == 2 ? arm::Op::Ldrh : arm::Op::Ldr;
        return arm::Encoding(false).displacement(op, n);
    };
    result.cost_model.indexed_address = [](const Subtarget& cpu, std::uint64_t scale, unsigned bytes) {
        if (scale == 1) return 0U;
        if (bytes != 1 && bytes != 2 && bytes != 4) return 1U;
        const auto op = bytes == 2 ? arm::Op::Ldrh : arm::Op::Ldr;
        return std::has_single_bit(scale) && arm::Encoding(cpu).index(op, static_cast<unsigned>(std::countr_zero(scale)))
            ? 0U : 1U;
    };
    result.cost_model.address_writeback = [](const Subtarget& cpu, const CompilerOptions& options, std::uint64_t bytes,
                                             std::int64_t offset, std::int64_t step) {
        const arm::Encoding state(cpu);
        if (cpu.has_feature("neon") && options.peephole2 && options.register_allocation &&
            (bytes == 8 || bytes == 16) && !offset && step == static_cast<std::int64_t>(bytes)) return true;
        // LDMIA and STMIA of one register advance their base by a word.
        if (state.t16) return options.peephole2 && options.register_allocation && bytes == 4 && !offset && step == 4;
        return options.peephole2 && options.register_allocation && bytes <= 4 && step &&
               state.update(bytes == 4 ? arm::Op::Ldr : arm::Op::Ldrh, step) && (!offset || offset == step);
    };
    result.native_vector_widths = {{64, "neon", "neon", 32}, {128, "neon", "neon", 64, true, 32}};
    result.native_vectors_available = [](const Subtarget& cpu) { return cpu.has_feature("neon"); };
    result.vector_float_requires_fast_math = true;
    result.legalize_vector_arithmetic = true;
    result.narrow_before_vector_split = 64;
    result.cost_model.vector_operation = vector_operation;
    result.cost_model.lane_permutation = permutation;
    result.cost_model.interleaved_access = [](const Subtarget& cpu, const CompilerOptions& options,
            const MemoryAccessCostQuery& q, unsigned fields, unsigned bytes) -> InterleavedAccessCost {
        if (!cpu.has_feature("neon") || !options.peephole2 || !options.register_allocation ||
            !options.machine_combine || !q.vector || (q.bytes != 8 && q.bytes != 16) ||
            fields < 2 || fields > 4 || bytes > 4) return {};
        const auto id = find_instruction_cost(cpu.target(), std::string(q.store ? "vst" : "vld") +
                                                            std::to_string(fields) + "." +
                                                            std::to_string(bytes * 8));
        if (!id) return {};
        const unsigned count = q.count * (q.bytes == 16 && fields > 2 ? 2 : 1);
        return {count * cpu.instruction_cost(*id).issue, 2 * count};
    };
    result.cost_model.vector_to_integer_delay = [](const Subtarget& cpu) {
        const auto cost = find_instruction_cost(cpu.target(), "vmov.32");
        return cost && cpu.has_feature("neon") ? cpu.latency(*cost) : 0U;
    };
    result.cost_model.packed_mask_bits = [](const Subtarget& cpu, unsigned width) {
        return cpu.has_feature("neon") && width == 128 ? 4U : 0U;
    };
    result.select_vector = [](const Subtarget& cpu, unsigned bits, unsigned lanes, bool fp) {
        if (!cpu.has_feature("neon") || (bits * lanes != 64 && bits * lanes != 128)) return false;
        // The register is also an array of S lanes. Arithmetic legality
        // (including denormal handling) is decided by vector_operation.
        return fp ? bits == 32 || (bits == 64 && lanes == 2) :
                    bits == 8 || bits == 16 || bits == 32 || (bits == 64 && lanes == 2);
    };
    result.selected_integer_bits = [](const Subtarget&) { return 32U; };
    result.cost_model.integer_register_bits = [](const Subtarget&) { return 32U; };
    result.cost_model.floating_copy_access = [](const Subtarget& cpu, unsigned bytes, unsigned alignment) {
        return arm::Encoding(cpu).vfp(cpu) && alignment >= 4 && (bytes == 4 || bytes == 8) ? 1U : 0U;
    };
    result.elf_machine = arm::em_arm;
    result.integrated_assembler = &arm::assemble;
    result.linker = &arm::make_linker_target;
    return result;
}

TargetInfo target = make_target();

} // namespace

const TargetInfo& arm_target() { return target; }

} // namespace cross
