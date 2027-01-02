// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/mips/target.hpp"

#include "common/options.hpp"
#include "middle/mir.hpp"
#include "target/mips/assembler.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/elf.hpp"
#include "target/mips/features.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/linker.hpp"
#include "target/mips/select_operations.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <limits>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace cross::mips {
using C = mir::CastOperation;

unsigned scalar_conversion_instructions(const Subtarget& subtarget, C operation,
                                        unsigned source_bits, unsigned target_bits) {
    // Inline growth counts instructions including the GPR/FPR transfers,
    // the range reduction, and the words used to materialize its constants.
    if ((operation == C::SignedIntegerToFloat || operation == C::UnsignedIntegerToFloat) &&
        source_bits == 64 && subtarget.has_feature(Feature::Mips3)) {
        const auto limit = long_conversion_limit(subtarget, true);
        if (limit == 31) {
            if (subtarget.has_feature(Feature::SingleFloat))
                return subtarget.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 64) ? 19 : 36;
            return target_bits == 64 ? 15 : 26;
        }
        if (limit != 63 && target_bits == 64) return 9;
        if (limit == 63 && operation == C::SignedIntegerToFloat) return 2;
        const auto scaled = prefer_integer_rescaling(subtarget, target_bits == 32) ? 4U : 5U;
        return (limit == 63 ? 7U : 11U) + scaled;
    }
    if (operation == C::FloatToSignedInteger || operation == C::FloatToUnsignedInteger) {
        if (target_bits <= 32 && !subtarget.has_feature(Feature::Mips2))
            return (source_bits == 32 ? 43 : 42) +
                (operation == C::FloatToUnsignedInteger && target_bits == 32 ? 13 : 0);
        if (target_bits == 64 && subtarget.has_feature(Feature::Mips3)) {
            const auto limit = long_conversion_limit(subtarget, false);
            if (limit == 63) return operation == C::FloatToSignedInteger ? 2 : 10;
            const auto fraction = source_bits == 32 ? 23U : 52U;
            if (limit > fraction) return 17;
            return limit < fraction ? 32 : 23;
        }
    }
    return 1;
}

} // namespace cross::mips

namespace cross {
namespace {

std::vector<RegisterEntry> target_registers() {
    std::vector<RegisterEntry> result;
    // Instruction operands and naked hard bindings carry sign-canonical
    // words and, from MIPS III, doublewords in any GPR. Managed code binds
    // allocatable registers for writing; k0/k1 belong to handlers. gp,
    // sp, and fp hold compiler state across calls, so no clobber names them.
    const auto gpr = [&](std::string_view name, std::string_view storage,
                         bool compiler_owned = false, bool managed = true) {
        result.push_back({
            name, storage, 64, "integer", "mips1", true,
            compiler_owned || !managed
                ? std::vector<RegisterEntry::ScalarMode>{}
                : std::vector<RegisterEntry::ScalarMode>{
                      {8, false}, {16, false}, {32, false}, {64, false}},
            compiler_owned, {{32, false}, {64, false}}, false,
            storage != "r0", storage == "r0"});
    };
    gpr("zero", "r0", false, false);
    gpr("at", "r1", false, false);
    gpr("v0", "r2"); gpr("v1", "r3");
    gpr("a0", "r4"); gpr("a1", "r5");
    gpr("a2", "r6"); gpr("a3", "r7");
    gpr("t0", "r8"); gpr("t1", "r9");
    gpr("t2", "r10"); gpr("t3", "r11");
    gpr("t4", "r12"); gpr("t5", "r13");
    gpr("t6", "r14"); gpr("t7", "r15");
    gpr("s0", "r16"); gpr("s1", "r17");
    gpr("s2", "r18"); gpr("s3", "r19");
    gpr("s4", "r20"); gpr("s5", "r21");
    gpr("s6", "r22"); gpr("s7", "r23");
    gpr("t8", "r24"); gpr("t9", "r25");
    gpr("k0", "r26", false, false); gpr("k1", "r27", false, false);
    gpr("gp", "r28", true); gpr("sp", "r29", true);
    gpr("fp", "r30", true); gpr("ra", "r31", false, false);

    // Quadword instruction operands alias the ordinary GPRs. The ABI
    // and hard scalar bindings continue to use their low views.
    static constexpr std::string_view quad_names[] = {
        "q0", "q1", "q2", "q3", "q4", "q5", "q6", "q7",
        "q8", "q9", "q10", "q11", "q12", "q13", "q14", "q15",
        "q16", "q17", "q18", "q19", "q20", "q21", "q22", "q23",
        "q24", "q25", "q26", "q27", "q28", "q29", "q30", "q31"};
    for (unsigned i = 0; i < 32; ++i)
        result.push_back({quad_names[i], result[i].storage, 128, "integer", "mmi",
                          false, {}, false, {}, true, i != 0, i == 0});

    for (unsigned index = 0; index < 32; ++index) {
        static constexpr std::array<std::string_view, 32> names{
            std::string_view{"f0"}, "f1", "f2", "f3", "f4", "f5",
            "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13",
            "f14", "f15", "f16", "f17", "f18", "f19", "f20",
            "f21", "f22", "f23", "f24", "f25", "f26", "f27",
            "f28", "f29", "f30", "f31"};
        static constexpr std::array<std::string_view, 32> storage{
            std::string_view{"f0"}, "f1", "f2", "f3", "f4", "f5",
            "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13",
            "f14", "f15", "f16", "f17", "f18", "f19", "f20",
            "f21", "f22", "f23", "f24", "f25", "f26", "f27",
            "f28", "f29", "f30", "f31"};
        auto modes = std::vector<RegisterEntry::ScalarMode>{{32, true}};
        if ((index & 1U) == 0) modes.push_back({64, true});
        auto instruction_modes = modes;
        result.push_back({names[index], storage[index], 64, "floating",
                          "hard-float", false, std::move(modes), false,
                          std::move(instruction_modes)});
        result.push_back({mips::rsp_names[index], storage[index], 128, "floating",
                          "rsp", false, {}, false, {}, true});
    }
    result.push_back({"hi", "hi", 64, "special", "mips1", false, {}});
    result.push_back({"lo", "lo", 64, "special", "mips1", false, {}});
    for (const auto name : {"hi1", "lo1", "sa"})
        result.push_back({name, name, 64, "special", "mmi", false, {}});
    static constexpr std::string_view vf[] = {
        "vf0", "vf1", "vf2", "vf3", "vf4", "vf5", "vf6", "vf7",
        "vf8", "vf9", "vf10", "vf11", "vf12", "vf13", "vf14", "vf15",
        "vf16", "vf17", "vf18", "vf19", "vf20", "vf21", "vf22", "vf23",
        "vf24", "vf25", "vf26", "vf27", "vf28", "vf29", "vf30", "vf31",
    };
    static constexpr std::string_view vi[] = {
        "vi0", "vi1", "vi2", "vi3", "vi4", "vi5", "vi6", "vi7",
        "vi8", "vi9", "vi10", "vi11", "vi12", "vi13", "vi14", "vi15",
    };
    for (auto name : vf)
        result.push_back({name, name, 128, "vu-float", "vu0", false, {}, false, {}, false, name != "vf0"});
    for (auto name : vi)
        result.push_back({name, name, 16, "vu-integer", "vu0", false, {}, false, {}, false, name != "vi0", name == "vi0"});
    for (const auto name : {"vfpu0", "vfpu1", "vfpu2", "vfpu3", "vfpu4", "vfpu5", "vfpu6", "vfpu7"})
        result.push_back({name, name, 512, "vfpu", "vfpu", false, {}});
    return result;
}

bool mmi_vectors(const Subtarget& cpu) {
    return cpu.has_feature(mips::Feature::Mmi) && cpu.has_feature("mmi-vectors") &&
           cpu.target().data_layout.byte_order == ByteOrder::Little;
}

RegisterPressureModel register_pressure(
    const Subtarget& subtarget, const CompilerOptions& options,
    const RegisterPressureQuery& query) {
    using mips::Feature;
    const bool pairs = query.integer_bits > subtarget.integer_register_bits();
    RegisterPressureModel result;
    auto& integer = result.integer;
    integer.register_class = "integer";
    integer.register_bits = subtarget.integer_register_bits();
    if (mmi_vectors(subtarget)) integer.vector_bits = 128;
    integer.registers = {"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7"};
    if (!pairs) {
        const std::vector<std::string_view> ordinary{
            "v0", "v1", "a0", "a1", "a2", "a3", "t4", "t5",
            "t6", "t7", "t8", "t9"};
        integer.registers.insert(integer.registers.end(),
                                 ordinary.begin(), ordinary.end());
        const auto carries = [&](std::string_view name) {
            return !query.interface_registers ||
                std::find(query.interface_registers->begin(), query.interface_registers->end(),
                          name) != query.interface_registers->end();
        };
        if (!query.constrained) for (const auto name : {"t2", "t3", "t0", "t1"}) {
            if (!carries(name)) integer.registers.push_back(name);
        }
    }
    // The allocator uses fp as another saved GPR without a frame pointer.
    if (!query.frame_pointer) {
        integer.registers.push_back("fp");
        // Leave one saved color for call splitting and boundary placement.
        integer.call_scratch_registers = 1;
    }
    auto& floating = result.floating;
    floating.register_class = "floating";
    if (subtarget.has_feature(Feature::Rsp)) {
        floating.register_bits = floating.vector_bits = 128;
        floating.registers.assign(mips::rsp_names.begin(), mips::rsp_names.end());
        if (options.optimize_for == OptimizationGoal::Speed && options.register_allocation &&
            options.schedule_insns) {
            const auto load = subtarget.instruction_cost(*find_instruction_cost(subtarget.target(), "lqv"));
            if (load.latency > load.issue) floating.loop_load_interlock = load.latency - load.issue;
        }
    } else if (subtarget.has_feature(Feature::HardFloat)) {
        const bool fp64 = subtarget.has_feature(Feature::Fp64);
        const bool paired = !fp64 &&
                           !subtarget.has_feature(Feature::SingleFloat);
        if (options.optimize_for == OptimizationGoal::Speed &&
            options.register_allocation && options.schedule_insns) {
            const auto load = subtarget.instruction_cost(
                query.floating_bits > 32 ? mips::Instruction::Ldc1
                                         : mips::Instruction::Lwc1);
            if (load.available && load.latency > load.issue) {
                floating.loop_load_interlock = load.latency - load.issue;
            }
        }
        const bool odd = fp64 && query.floating_bits > 32
            ? mips::odd_double_fprs(subtarget)
            : (!paired || query.floating_bits <= 32) && mips::odd_single_fprs(subtarget);
        floating.register_bits = paired || fp64 ? 64U : 32U;
        for (unsigned i = 0; i < 32; ++i) {
            if (i == 0 || i == 2 || i == 4 ||
                (paired && (i == 1 || i == 3 || i == 5)) ||
                (!odd && i % 2U != 0) ||
                (i == 1 && (subtarget.has_feature(Feature::Mips32r6) ||
                            subtarget.has_feature(Feature::Mips64r6)))) {
                continue;
            }
            // Names and storage belong to the register registry.
            for (const auto& reg : subtarget.target().registers) {
                if (reg.register_class == floating.register_class &&
                    reg.name == "f" + std::to_string(i)) {
                    floating.registers.push_back(reg.name);
                    break;
                }
            }
        }
    }
    return result;
}

// Class events share the instruction forms' named CPU stages. The
// fallback numbers describe the R4000.
std::vector<HazardEventEntry> target_hazard_events() {
    std::vector<HazardEventEntry> result;
    for (const auto event : {HazardEvent::Load, HazardEvent::Store}) {
        for (const auto name : {"tlb", "cp0.10", "cp0.12", "cp0.16"})
            result.push_back({event, {name, 4, {}, {}, {}, "translate"}});
        for (const auto name : {"cp0.18", "cp0.19"})
            result.push_back({event, {name, 4, {}, {}, {}, "watch"}});
    }
    for (const auto name : {"cp0.12", "cp0.13"})
        result.push_back({HazardEvent::Instruction, {name, 3, {}, {}, {}, "interrupt"}});
    result.push_back({HazardEvent::Coprocessor, {"cp0.12", 2, {}, {}, {}, "usable"}});
    result.push_back({HazardEvent::Store, {"dcache.line", 6, {}, {}, {}, "store-line"}, true,
                      {HazardEvent::Load, HazardEvent::Cache}});
    return result;
}

unsigned word_constant_materialization_cost(std::uint32_t value) {
    const auto signed_value = static_cast<std::int32_t>(value);
    if ((signed_value >= std::numeric_limits<std::int16_t>::min() &&
         signed_value <= std::numeric_limits<std::int16_t>::max()) ||
        value <= std::numeric_limits<std::uint16_t>::max() ||
        (value & std::numeric_limits<std::uint16_t>::max()) == 0) {
        return 1;
    }
    return 2;
}

unsigned mips64_constant_materialization_cost(std::uint64_t value) {
    if (value == 0) return 1;

    const auto word = static_cast<std::uint32_t>(value);
    const auto sign_extended_word = (word & 0x80000000U) != 0
        ? 0xffffffff00000000ULL | word
        : static_cast<std::uint64_t>(word);
    if (value == sign_extended_word) {
        return word_constant_materialization_cost(word);
    }

    // GNU as first searches for an unsigned 16-bit value plus one DSLL.
    // This catches sparse constants such as 1<<32 without committing to the
    // fixed four-chunk construction used for a general `dli`.
    const auto low_bit = static_cast<unsigned>(std::countr_zero(value));
    const auto shifted = value >> low_bit;
    if (std::bit_width(shifted) <= 16) return 2;

    // A shifted run of ones is cheaper to create from ADDIU -1 followed by
    // one or two shifts.  This is the other GNU-as fast path used by the
    // compiler's emitted `dli` pseudo-op.
    if ((shifted & (shifted + 1U)) == 0) {
        const auto leading_zeroes = static_cast<unsigned>(
            std::countl_zero(static_cast<std::uint32_t>(value >> 32U)));
        if (leading_zeroes != 0) return low_bit == 0 ? 2U : 3U;
    }

    // General GNU-as construction: load a sign-extended high word, then
    // append the nonzero 16-bit pieces of the low word with DSLL/ORI.
    const auto high = static_cast<std::uint32_t>(value >> 32U);
    const auto low = static_cast<std::uint32_t>(value);
    unsigned cost = high == 0 ? 0U
                              : word_constant_materialization_cost(high);
    const bool loaded = high != 0;
    if ((low & 0xffff0000U) == 0) {
        if (loaded) ++cost; // DSLL32
    } else {
        if (loaded) ++cost; // DSLL 16
        ++cost;             // ORI high half
        ++cost;             // DSLL 16
    }
    if ((low & 0xffffU) != 0) ++cost;
    return cost;
}

// The multiply and divide unit: MULT/MULTU and DIV/DIVU, their D forms from
// MIPS III, and the MFLO or MFHI that reads the result, or the MIPS32 and
// MIPS64 MUL where it pays; Release 6's three-operand forms. Before MIPS III
// a doubleword operation is a pair-legalized sequence.
std::vector<InstructionCostId> integer_operation_instructions(
    const Subtarget& subtarget, CostedIntegerOperation operation,
    const IntegerOperationCostQuery& query) {
    using mips::Instruction;
    if (query.bits > 64) return {};
    const bool wide = query.bits == 64;
    // Release 6 computes each result in one instruction.
    const bool r6 = mips::release6(subtarget);
    // Before MIPS III a 64-bit multiply-high combines the four products of
    // the words; the other doubleword operations are software loops.
    if (wide && !subtarget.has_feature(mips::Feature::Mips3)) {
        if (query.native_only) return {};
        if (operation != CostedIntegerOperation::MultiplyHigh) return {};
        if (r6) {
            return {Instruction::Muhu, Instruction::Mulu, Instruction::Muhu,
                    Instruction::Mulu, Instruction::Muhu, Instruction::Mulu,
                    Instruction::Muhu};
        }
        return {Instruction::Multu, Instruction::Mfhi, Instruction::Multu,
                Instruction::Mflo, Instruction::Multu, Instruction::Mflo,
                Instruction::Multu, Instruction::Mflo};
    }
    switch (operation) {
    case CostedIntegerOperation::Load:
        return {query.bits == 8 ? (query.is_signed ? Instruction::Lb : Instruction::Lbu) :
                query.bits == 16 ? (query.is_signed ? Instruction::Lh : Instruction::Lhu) :
                wide ? Instruction::Ld : Instruction::Lw};
    case CostedIntegerOperation::SignExtend:
        if (query.bits == 8 || query.bits == 16) {
            if (mips::selects_sign_extension(subtarget))
                return {query.bits == 8 ? Instruction::Seb : Instruction::Seh};
            return {Instruction::Sll, Instruction::Sra};
        }
        // Word results are already sign-canonical in doubleword GPRs.
        return {};
    case CostedIntegerOperation::Add:
        if (query.immediate) {
            if (!std::in_range<std::int16_t>(static_cast<std::int64_t>(*query.immediate))) return {};
            return {wide ? Instruction::Daddiu : Instruction::Addiu};
        }
        return {wide ? Instruction::Daddu : Instruction::Addu};
    case CostedIntegerOperation::Subtract:
        // A nonzero constant minuend needs a register before SUBU.
        if (query.native_only && query.immediate.value_or(0)) return {};
        [[fallthrough]];
    case CostedIntegerOperation::Negate:
        return {wide ? Instruction::Dsubu : Instruction::Subu};
    case CostedIntegerOperation::ShiftLeft:
        if (!query.immediate) return {};
        return {wide ? (*query.immediate >= 32 ? Instruction::Dsll32
                                              : Instruction::Dsll)
                     : Instruction::Sll};
    case CostedIntegerOperation::Multiply:
        if (query.bits > 64) return {};
        if (!wide && mips::selects_three_operand_multiply(subtarget)) {
            return {Instruction::Mul};
        }
        if (!wide && mips::selects_gpr_mult(subtarget)) return {Instruction::Mult};
        if (r6 || (wide && mips::selects_octeon_dmul(subtarget))) return {Instruction::Dmul};
        return {wide ? Instruction::Dmult : Instruction::Mult,
                Instruction::Mflo};
    case CostedIntegerOperation::MultiplyHigh:
        if (query.bits != 32 && !wide) return {};
        if (r6) {
            return {query.is_signed ? (wide ? Instruction::Dmuh : Instruction::Muh)
                                    : (wide ? Instruction::Dmuhu : Instruction::Muhu)};
        }
        return {query.is_signed
                    ? (wide ? Instruction::Dmult : Instruction::Mult)
                    : (wide ? Instruction::Dmultu : Instruction::Multu),
                Instruction::Mfhi};
    case CostedIntegerOperation::CompareLess:
        return {query.is_signed ? Instruction::Slt : Instruction::Sltu};
    case CostedIntegerOperation::CompareGreaterEqualResult:
        return {query.is_signed ? Instruction::Slt : Instruction::Sltu, Instruction::Xori};
    case CostedIntegerOperation::Divide:
        if (query.bits != 32 && !wide) return {};
        if (r6) {
            return {query.is_signed ? (wide ? Instruction::Ddiv : Instruction::Div)
                                    : (wide ? Instruction::Ddivu : Instruction::Divu)};
        }
        return {query.is_signed
                    ? (wide ? Instruction::Ddiv : Instruction::Div)
                    : (wide ? Instruction::Ddivu : Instruction::Divu),
                Instruction::Mflo};
    }
    return {};
}

unsigned integer_register_bits(const Subtarget& subtarget) {
    return subtarget.has_feature(mips::Feature::Mips3) ? 64U : 32U;
}

std::optional<PermutationRecipe> mmi_permutation(const Subtarget& cpu, const LanePermutation& q) {
    if (!mmi_vectors(cpu) || q.floating || q.bits() != 128 || q.element_bits < 8) return {};
    const auto mask = q.lanes;
    const auto lanes = q.count();
    const auto size = q.element_bits / 8;
    const bool single = std::ranges::all_of(mask, [&](auto i) { return i < lanes; });
    PermutationRecipe result;
    const auto step = [&](std::string_view name, unsigned left, unsigned right, unsigned imm = 0) {
        const auto id = find_instruction_cost(cpu.target(), name);
        if (!id) return false;
        result.steps.push_back({*id, left, right, imm, q.element_bits});
        result.issue += cpu.instruction_cost(*id).issue;
        return true;
    };
    // Test a permutation of units in memory order, including a
    // reinterpretation in smaller source elements.
    const auto match = [&](unsigned bytes, std::initializer_list<unsigned> units) {
        if (bytes % size) return false;
        unsigned i = 0;
        for (auto unit : units)
            for (unsigned j = 0; j < bytes / size; ++j)
                if (mask[i++] != unit * (bytes / size) + j) return false;
        return i == lanes;
    };
    if (single) {
        std::string op;
        if (match(2, {3,2,1,0,7,6,5,4})) op = "prevh";
        if (match(2, {0,2,1,3,4,6,5,7})) op = "pexch";
        if (match(2, {2,1,0,3,6,5,4,7})) op = "pexeh";
        if (match(2, {0,0,0,0,4,4,4,4})) op = "pcpyh";
        if (match(4, {0,2,1,3})) op = "pexcw";
        if (match(4, {2,1,0,3})) op = "pexew";
        if (match(4, {1,2,0,3})) op = "prot3w";
        if (!op.empty() && step(op, 0, 0)) return result;
    }
    const auto first = mask[0], middle = mask[lanes / 2];
    const auto n = single ? lanes : 2 * lanes;
    bool halves = true, funnel = true;
    for (unsigned i = 0; i < lanes; ++i) {
        halves &= mask[i] == (i < lanes / 2 ? first : middle) + i % (lanes / 2);
        funnel &= mask[i] == (first + i) % n;
    }
    const auto a = first / lanes, b = middle / lanes;
    if (halves && first % (lanes / 2) == 0 && first % lanes == middle % lanes) {
        if (first % lanes == 0 ? step("pcpyld", b, a) : step("pcpyud", a, b)) return result;
    }
    if (funnel && step("mtsab", 0, 0, first % lanes * size) && step("qfsrv", single ? a : 1 - a, a))
        return result;
    return {};
}

std::vector<InstructionCostId> vector_operation(const Subtarget& cpu, const VectorOperationCostQuery& q) {
    using O = CostedVectorOperation;
    if (q.floating || q.vector_bits != 128) return {};
    const auto bits = q.element_bits;
    if (bits != 8 && bits != 16 && bits != 32) return {};
    const std::string lane = bits == 8 ? "b" : bits == 16 ? "h" : "w";
    const auto path = [&](std::initializer_list<std::string_view> names) {
        std::vector<InstructionCostId> result;
        for (auto name : names) {
            const auto id = find_instruction_cost(cpu.target(), name);
            if (!id) return std::vector<InstructionCostId>{};
            result.push_back(*id);
        }
        return result;
    };
    if (cpu.has_feature(mips::Feature::Rsp) && bits == 16) {
        // The CPU table prices each path in issue clocks. Independent
        // loads of loop-invariant scales can share vector issue slots.
        switch (q.operation) {
        case O::Add: return path({"vaddc"});
        case O::Subtract: return path({"vsubc"});
        case O::BitAnd: return path({"vand"});
        case O::BitOr: return path({"vor"});
        case O::BitXor: return path({"vxor"});
        case O::Multiply: case O::MultiplyByElement: return path({"vmudn"});
        case O::SignedMultiplyHigh: return path({"vmudh", "vsar"});
        case O::UnsignedMultiplyHigh: return path({"vmudl"});
        case O::SignedFractionalMultiply: return path({"vmudh", "vsar", "vsar", "vmudl", "vaddc", "vor"});
        case O::ShiftLeft: case O::ShiftRightArithmetic: case O::ShiftRightLogical: {
            const auto op = q.operation == O::ShiftLeft ? "vmudn" :
                            q.operation == O::ShiftRightArithmetic ? "vmudm" : "vmudl";
            if (q.uniform_shift) return path({op});
            std::vector<InstructionCostId> result = path({"ctc2"});
            const auto stage = path({"vand", op, "veq", "vmrg"});
            for (int i = 0; i < 4; ++i) result.insert(result.end(), stage.begin(), stage.end());
            return result;
        }
        case O::Compare:
            if (q.unsigned_order) return path({"vxor", "vxor", "ctc2", "vlt"});
            return path({"ctc2", "vlt"});
        case O::Select: return path({"vmrg"});
        case O::Extremum:
            if (q.unsigned_order) return path({"vxor", "vxor", "ctc2", "vlt", "vmrg"});
            return path({"ctc2", "vlt"});
        case O::UnsignedSaturatingAdd: return path({"vaddc", "vsub", "vor"});
        case O::InsertInteger: return path({"mtc2"});
        default: return {};
        }
    }
    if (!mmi_vectors(cpu)) return {};
    switch (q.operation) {
    case O::Add: return path({"padd" + lane});
    case O::Subtract: return path({"psub" + lane});
    case O::BitAnd: return path({"pand"});
    case O::BitOr: return path({"por"});
    case O::BitXor: return path({"pxor"});
    case O::Multiply:
        if (bits == 16) return path({"pmulth", "pmfhl.lh"});
        if (bits == 32)
            return path({"pextlw", "pextlw", "pmultw", "pextuw", "pextuw", "pmultw", "ppacw"});
        break;
    case O::ShiftLeft: case O::ShiftRightArithmetic: case O::ShiftRightLogical: {
        const std::string shift = q.operation == O::ShiftLeft ? "psll" :
                                  q.operation == O::ShiftRightArithmetic ? "psra" : "psrl";
        if (q.uniform_shift && bits >= 16) return path({shift + lane});
        if (bits == 32)
            return path({"pextlw", "pextlw", shift + "vw", "pextuw", "pextuw", shift + "vw", "ppacw"});
        break;
    }
    case O::Compare:
        if (!q.unsigned_order) return path({"pcgt" + lane});
        if (bits == 8) return path({"pnor", "psllh", "ppacb", "pxor", "pxor", "pcgtb"});
        return path({"pnor", "psll" + lane, "pxor", "pxor", "pcgt" + lane});
    case O::Select: return path({"pxor", "pand", "pxor"});
    case O::Extremum:
        if (!q.unsigned_order && bits >= 16) return path({"pmin" + lane});
        break;
    case O::UnsignedSaturatingAdd: return path({"paddu" + lane});
    case O::TruncateLanes: return path({"ppac" + lane});
    case O::SignExtendLow: case O::SignExtendHigh:
    case O::ZeroExtendLow: case O::ZeroExtendHigh: {
        const bool high = q.operation == O::SignExtendHigh || q.operation == O::ZeroExtendHigh;
        if (bits < 16) return {};
        const std::string source = bits == 16 ? "b" : "h";
        const auto op = (high ? "pextu" : "pextl") + source;
        if (q.operation == O::SignExtendHigh || q.operation == O::SignExtendLow)
            return path({"pcgt" + source, op});
        return path({op});
    }
    default: break;
    }
    return {};
}

// An under-aligned word or doubleword is an LWL/LWR-style pair before
// Release 6, and a halfword two byte accesses with a shift.
unsigned memory_access_instructions(const Subtarget& subtarget, const CompilerOptions&,
                                    const MemoryAccessCostQuery& query) {
    // Half a vector moves at any address.
    if (query.vector && (query.bytes == 8 || query.bytes == 16) && subtarget.has_feature(mips::Feature::Rsp))
        return query.bytes == 8 || query.alignment >= 16 ? 1U : 2U;
    if (query.vector && query.bytes == 16 && mmi_vectors(subtarget)) {
        if (query.alignment >= 16) return 1;
        return (query.alignment >= 8 ? 2U : 4U) + (query.store ? 3U : 1U);
    }
    if (query.vector || query.bytes == 0 ||
        query.bytes * 8U > integer_register_bits(subtarget)) return 0;
    if (query.alignment >= query.bytes ||
        subtarget.has_feature(mips::Feature::UnalignedAccess)) return 1;
    if (mips::release6(subtarget)) return 0;
    if (query.bytes == 2) return query.store ? 3U : 4U;
    return 2;
}

unsigned floating_copy_access(const Subtarget& subtarget, unsigned bytes,
                              unsigned alignment) {
    using mips::Feature;
    if (alignment < bytes || !subtarget.has_feature(Feature::HardFloat)) return 0;
    if (bytes == 4) return 1;
    if (bytes == 8 && !subtarget.has_feature(Feature::SingleFloat) &&
        subtarget.has_feature(Feature::Mips3)) return 1;
    return 0;
}

// A reload is a LW, or an LD for a doubleword from MIPS III; a wider integer
// is a pair of reloads.
unsigned integer_reload_latency(const Subtarget& subtarget, unsigned bits) {
    const bool doubleword = bits > 32 && subtarget.has_feature(mips::Feature::Mips3);
    // The delay to the consumer starts in the last issue cycle.
    const auto& cost = subtarget.instruction_cost(
        doubleword ? mips::Instruction::Ld : mips::Instruction::Lw);
    return cost.issue - 1U + cost.latency;
}

unsigned integer_constant_materialization_cost(
    const Subtarget& subtarget, const IntegerConstantCostQuery& query) {
    if (query.bits == 0) return 1;
    if (query.bits > 64 || query.high != 0) return 4;

    const auto width = std::min(query.bits, 64U);
    const auto mask = width == 64
        ? std::numeric_limits<std::uint64_t>::max()
        : (std::uint64_t{1} << width) - 1U;
    const auto value = query.low & mask;
    if (width <= 32) {
        return word_constant_materialization_cost(
            static_cast<std::uint32_t>(value));
    }

    if (!subtarget.has_feature(mips::Feature::Mips3)) {
        return word_constant_materialization_cost(
                   static_cast<std::uint32_t>(value)) +
               word_constant_materialization_cost(
                   static_cast<std::uint32_t>(value >> 32U));
    }

    const auto ordinary = mips64_constant_materialization_cost(value);
    if (!mips::has_upper_immediates(subtarget)) return ordinary;
    const auto [mid, top] = mips::upper_immediates(value);
    const auto low = word_constant_materialization_cost(static_cast<std::uint32_t>(value));
    return std::min(ordinary, low + unsigned(mid != 0) + unsigned(top != 0));
}

const SubtargetTable subtargets{
    "mips",
    {
        {"mips1", true, false, {}, {}},
        {"mips2", false, true, {"mips1"}, {}},
        {"mips3", false, true, {"mips2"}, {}},
        {"mips4", false, true, {"mips3"}, {}},
        {"mips5", false, true, {"mips4"}, {}},
        {"mips32", false, true, {"mips2"}, {"mips3", "mips4", "mips5"}},
        {"mips32r2", false, true, {"mips32"}, {}},
        {"mips64", false, true, {"mips3"}, {"mips32", "mips32r2"}},
        {"mips64r2", false, true, {"mips64"}, {}},
        // Release 6 re-encodes and removes instructions of earlier
        // releases, so it is a fact of the -march CPU rather than an
        // option; its FPU uses the IEEE 754-2008 NaN encoding.
        {"mips32r6", false, false, {"mips32r2", "nan2008"}, {}},
        {"mips64r6", false, false, {"mips64r2", "nan2008"}, {}},
        {"hard-float", false, true, {"mips1"}, {"soft-float"}},
        {"soft-float", false, true, {"mips1"}, {"hard-float"}},
        // Release 6 FPUs have only 64-bit registers. 64-bit FPRs need
        // 64-bit GPRs or MTHC1/MFHC1 (Release 2).
        {"fp32", false, true, {"hard-float"},
         {"fp64", "fpxx", "mips32r6", "mips64r6"}},
        {"fp64", false, true, {"hard-float"}, {"fp32", "fpxx"},
         {{"mips3", "mips32r2"}}},
        {"paired-long-conversion", false, false, {"mips3"}, {}},
        {"limited-long-conversion", false, false, {"mips3"}, {}},
        {"long-conversion-55-53", false, false, {"mips3"}, {}},
        {"fpxx", false, true, {"hard-float", "mips2"}, {"fp32", "fp64"}},
        {"odd-spreg", false, true, {"hard-float"}, {}},
        {"llsc", false, true, {"mips2"}, {}},
        {"branch-likely", false, true, {"mips2"}, {"mips32r6", "mips64r6"}},
        {"fix4300", false, true, {"mips3", "hard-float"}, {}},
        {"abicalls", false, true, {"mips1"}, {}},
        // -mno-shared: -mabicalls code for an executable, which reaches
        // its own symbols directly (GCC's -mno-shared).
        {"shared", true, true, {"mips1"}, {}},
        {"mips16", false, true, {"mips1"}, {"micromips"}},
        {"micromips", false, true, {"mips32"}, {"mips16"}},
        {"single-float", false, true, {"hard-float"}, {"fp64", "fpxx"}},
        {"allegrex", false, false,
         {"mips2", "hard-float", "single-float"}, {}},
        {"cond-move", false, true, {"mips1"}, {"mips32r6", "mips64r6"}},
        {"rotate", false, true, {"mips1"}, {}},
        {"vfpu", false, true, {}, {}, {{"allegrex"}}},
        {"gte", false, false, {"mips1"}, {}},
        // Pipeline interlocks are CPU facts rather than user-visible ISA
        // extensions.  The printer uses their absence to insert the exact
        // architectural separation required by older implementations.
        {"load-interlocks", false, false, {"mips1"}, {}},
        {"fpu-transfer-interlocks", false, false, {"mips1"}, {}},
        {"fpu-compare-interlocks", false, false, {"mips1"}, {}},
        {"hilo-interlocks", false, false, {"mips1"}, {}},
        // FCSR.NAN2008: Release 2 FPUs may implement the IEEE 754-2008 NaN
        // encoding; earlier ones have only the legacy encoding.
        {"nan2008", false, true, {}, {}, {{"mips32r2", "mips64r2"}}},
        // CPU facts about ABS.fmt and NEG.fmt, independent of NaN encoding.
        {"abs2008", false, false, {}, {}},
        {"legacy-sign-denormals", false, false, {}, {}},
        // Floating arithmetic traps for every NaN operand.
        {"nan-operand-traps", false, false, {}, {}},
        // Errata workarounds, which the entries of the affected CPUs enable.
        {"fix-r4000", false, true, {"mips1"}, {}},
        {"fix-r4400", false, true, {"mips1"}, {}},
        {"fix-r10000", false, true, {"mips1"}, {}},
        {"fix-r5900", false, true, {"mips1"}, {}},
        {"fix-loongson3-llsc", false, true, {"mips1"}, {}},
        // Ordinary loads and stores take misaligned addresses, in hardware
        // or through the system's emulation, as Release 6 requires.
        {"unaligned-access", false, true, {"mips1"}, {}},
        // Partial word loads forward the merge operand before the GPR is
        // available for ordinary reads.
        {"load-merge-forwarding", false, false, {"mips1"}, {}},
        {"mips-release5", false, false, {}, {}, {{"mips32r2", "mips64r2"}}},
        {"octeon", false, false, {"mips64r2"}, {}},
        {"octeon-plus", false, false, {"octeon"}, {}},
        {"octeon2", false, false, {"octeon-plus"}, {}},
        {"dsp", false, false, {"mips2"}, {}},
        {"dspr2", false, false, {"dsp"}, {}},
        {"dsp64", false, false, {"dspr2", "mips64r2"}, {}},
        {"mt", false, false, {"mips32r2"}, {}},
        {"mcu", false, false, {"mips32r2"}, {}},
        {"crc", false, false, {"mips64r6"}, {}},
        {"ginv", false, false, {"mips64r6"}, {}},
        {"gpr-mult", false, false, {"mips1"}, {}},
        {"r5900-mult", false, false, {"gpr-mult"}, {}},
        {"vr41-macc", false, false, {"mips3"}, {}},
        {"vr4181-madd", false, false, {"mips3"}, {}},
        {"vr54-macc", false, false, {"mips4"}, {}},
        {"loongson-int", false, false, {"mips3"}, {}},
        {"loongson-fma", false, false, {"mips3", "hard-float"}, {}},
        {"mmi", false, false, {"mips3"}, {}},
        {"ee-fpu", false, false, {"mips3"}, {}},
        {"non-ieee-float", false, true, {"hard-float", "fp32", "odd-spreg", "single-float"},
         {}, {{"ee-fpu"}}, {}, {"hard-float"}},
        {"vu0", false, false, {"mmi"}, {}},
        {"rsp", false, false, {"mips1", "soft-float"}, {"mips2", "hard-float"}},
        {"vu0-vectors", false, true, {}, {}, {{"vu0"}}},
        {"mmi-vectors", false, true, {}, {}, {{"mmi"}}},
    },
    {
#define PIPE(id, name) {"pipe." name, 1, 3},
#define PAIR(first, second, name) {"pair." name, 0, 2},
#define RULE(id, name, max) {name, 0, max, true},
#include "target/mips/schedule.def"
#undef RULE
#undef PAIR
#undef PIPE
    },
    {},
    {{"x32", "rsp", 32, "x32-rsp"}},
};

std::vector<OptionDefinition> target_options() {
    std::vector<OptionDefinition> result{
        {"m.arch", {}, OptionValueKind::Text, std::string("generic"), {},
         0, 0, OptionCategory::Target, false,
         OptionImplementation::Implemented,
         "instruction-compatible MIPS CPU or ISA"},
        {"m.cmodel", {}, OptionValueKind::Enumeration,
         std::string("small"), {"small", "large", "tiny"},
         0, 0, OptionCategory::Target, false,
         OptionImplementation::Implemented,
         "MIPS symbol addressability model: small keeps sign-extended "
         "32-bit symbol addresses, large materializes complete 64-bit "
         "addresses and calls through a register, tiny uses the low half on the RSP or PC-relative reach on Release 6"},
        {"m.tune", {}, OptionValueKind::Text, std::string("generic"), {},
         0, 0, OptionCategory::Target, true,
         OptionImplementation::Implemented,
         "MIPS scheduling and cost CPU"},
        {"m.risc-cisc-balance", {}, OptionValueKind::Unsigned,
         std::uint64_t{50}, {}, 0, 100, OptionCategory::Target, true,
         OptionImplementation::Implemented,
         "continuous MIR cost position: 0 is RISC-like, 100 is CISC-like"},
    };
    const auto boolean = [&](std::string name, bool value,
                             std::string description,
                             OptionImplementation implementation =
                                 OptionImplementation::Implemented) {
        result.push_back({"m." + std::move(name), {},
                          OptionValueKind::Boolean, value, {}, 0, 0,
                          OptionCategory::Target, false, implementation,
                          std::move(description)});
    };
    boolean("mips2", false, "enable MIPS II instructions");
    boolean("mips3", false, "enable MIPS III instructions and 64-bit GPR operations");
    boolean("mips4", false, "enable MIPS IV instructions");
    boolean("mips5", false, "enable MIPS V instructions");
    boolean("mips32", false, "enable the MIPS32 ISA");
    boolean("mips32r2", false, "enable the MIPS32 Release 2 ISA");
    boolean("mips64", false, "enable the MIPS64 ISA");
    boolean("mips64r2", false, "enable the MIPS64 Release 2 ISA");
    boolean("hard-float", true, "use hardware floating-point ABI endpoints");
    boolean("non-ieee-float", false, "accept the CPU's non-IEEE floating-point arithmetic");
    boolean("soft-float", false, "use integer floating-point ABI endpoints");
    boolean("fp32", true, "use the paired 32-bit FPR convention");
    boolean("fp64", false, "use 64-bit floating-point registers");
    boolean("fpxx", false, "use the o32 FPXX interoperable convention");
    boolean("odd-spreg", true, "allow odd single-precision FPRs");
    boolean("llsc", false, "enable load-linked/store-conditional atomics");
    boolean("branch-likely", false, "enable branch-likely instructions");
    boolean("fix4300", false, "work around the early VR4300 FP multiply erratum");
    boolean("fix-r4000", false,
            "work around the R4000 multiply and divide errata");
    boolean("fix-r4400", false, "work around the R4400 divide erratum");
    boolean("fix-r10000", false,
            "work around the R10000 LL/SC erratum with branch-likely retries");
    boolean("fix-r5900", false,
            "keep a NOP in the delay slot of a branch that ends a loop of "
            "six instructions or fewer (R5900 erratum)");
    boolean("fix-loongson3-llsc", false,
            "work around the Loongson 3 LL/SC erratum with SYNC before LL "
            "and at LL/SC exits");
    boolean("nan2008", false,
            "use the IEEE 754-2008 NaN encoding instead of the legacy one");
    boolean("unaligned-access", false,
            "access misaligned data with ordinary loads and stores");
    boolean("long-calls", false,
            "call through a register so the callee may lie outside the "
            "caller's 256 MB region");
    boolean("abicalls", false,
            "generate SVR4 abicalls code: calls through $t9 and symbol "
            "addresses from the GOT");
    boolean("shared", true,
            "with -mabicalls, make code suitable for shared objects; "
            "-mno-shared lets executables reach their own symbols directly");
    boolean("mips16", false, "enable MIPS16 encoding",
            OptionImplementation::Partial);
    boolean("micromips", false, "enable microMIPS encoding",
            OptionImplementation::Partial);
    boolean("single-float", false,
            "limit hardware floating point to single precision");
    boolean("cond-move", false, "enable conditional-move selection");
    boolean("rotate", false, "enable native variable rotates");
    boolean("vu0-vectors", false, "select VU0 for R5900 floating-point vectors");
    boolean("mmi-vectors", false, "select R5900 multimedia instructions for integer vectors");
    boolean("vfpu", false, "enable the Allegrex VFPU extension");
    return result;
}

// The operand type that MIPS instruction entries name `name`.
std::optional<OperandType> operand_type(std::string_view name) {
    using Id = mips::OperandTypeId;
    const auto id = [](Id value) { return static_cast<std::uint16_t>(value); };
    const auto gpr = [&](std::vector<OperandWidth> widths) {
        OperandType result{OperandKind::Register, "integer", 0, 31};
        result.exposable = true;
        result.widths = std::move(widths);
        result.id = id(Id::Gpr);
        return result;
    };
    const auto fpr = [&](Id type, unsigned bits) {
        OperandType result{OperandKind::Register, "floating", 0, 31};
        result.exposable = true;
        result.widths = {{bits}};
        result.required_features = {"hard-float"};
        if (bits == 64) result.forbidden_features = {"single-float"};
        result.id = id(type);
        return result;
    };
    const auto number = [&](Id type, std::int64_t maximum) {
        OperandType result{OperandKind::Immediate, {}, 0, maximum};
        result.id = id(type);
        return result;
    };
    // 64-bit values in general registers need MIPS III.
    if (name == "gpr") return gpr({{32}, {64, "mips3"}});
    if (name == "gpr32") return gpr({{32}});
    if (name == "gpr64") return gpr({{64, "mips3"}});
    if (name == "gpr128" || name == "gpr128b" || name == "gpr128h" ||
        name == "gpr128w" || name == "gpr128d") return gpr({{128, "mmi"}});
    if (name == "rspv" || name == "rspgroup") {
        OperandType result{OperandKind::Register, "floating", 0, 31};
        result.exposable = true;
        result.widths = {{128, "rsp", 16}};
        result.id = id(Id::RspVector);
        if (name == "rspgroup") result.memory_bits = 128;
        return result;
    }
    if (name == "rspcp0" || name == "rspflag") {
        auto result = number(name == "rspcp0" ? Id::Cp0 : Id::Cp2, name == "rspcp0" ? 15 : 2);
        result.exposable = true;
        result.immediate_prefix = "$";
        return result;
    }
    if (name == "fpr32") return fpr(Id::Fpr32, 32);
    if (name == "fpr64") return fpr(Id::Fpr64, 64);
    if (name == "cpr") return fpr(Id::Cpr, 32);
    if (name == "cpr64") return fpr(Id::Cpr64, 64);
    if (name == "fcc" || name == "cc2") {
        auto result = number(name == "fcc" ? Id::Fcc : Id::Cp2Condition, 7);
        result.exposable = true;
        result.immediate_prefix = name == "fcc" ? "$fcc" : "$cc";
        if (name == "fcc") result.required_features = {"hard-float"};
        return result;
    }
    if (name == "dspacc") {
        auto result = number(Id::DspAccumulator, 3);
        result.exposable = true;
        result.immediate_prefix = "$ac";
        return result;
    }
    if (name == "cp0" || name == "cp2" || name == "cp2c" || name == "hwr" || name == "fcr") {
        const auto type = name == "cp0" ? Id::Cp0 : name == "hwr" ? Id::Hwr
                        : name == "fcr" ? Id::Fcr : Id::Cp2;
        auto result = number(type, 31);
        result.exposable = true;
        result.immediate_prefix = "$";
        if (name == "fcr") result.required_features = {"hard-float"};
        return result;
    }
    if (name == "vmem" || name == "vmem32" || name == "vmem128") {
        // Built-ins compute the whole address in a GPR. Only assembly
        // takes a displacement in units of four bytes.
        OperandType result{OperandKind::Memory, "integer", 0, 31, 0, 0, 0,
                           name == "vmem128" ? 128U : name == "vmem32" ? 32U : 0U};
        result.id = id(Id::VectorMemory);
        result.exposable = true;
        return result;
    }
    const auto vector = [&](Id type, unsigned max) {
        auto result = number(type, max);
        result.exposable = true;
        return result;
    };
    if (name == "vf" || name == "vi" || name == "vic") {
        auto result = vector(Id::Immediate, name == "vi" ? 15 : 31);
        result.immediate_prefix = name == "vf" ? "$vf" : "$vi";
        return result;
    }
    if (name == "vudest") return vector(Id::Immediate, 15);
    if (name == "vlane") return vector(Id::Immediate, 3);
    if (name == "vcontrol") return vector(Id::VectorControl, 127);
    if (name == "vpfx") return vector(Id::VectorPrefix, 0xffffff);
    if (name == "vpfxd") return vector(Id::VectorMask, 0xffffff);
    if (name == "vrotation") return vector(Id::VectorRotation, 31);
    if (name == "vhalf") return vector(Id::VectorHalf, 65535);
    if (name == "vcond") return vector(Id::Immediate, 15);
    if (name == "vconstant") return vector(Id::Immediate, 31);
    if (name == "vs" || name == "vp" || name == "vt" || name == "vq" ||
        name == "vmp" || name == "vmt" || name == "vmq" ||
        name == "vep" || name == "vet" || name == "veq")
        return vector(Id::VectorRegister, name.back() == 'q' ? 63 : 127);
    if (name == "imm") {
        OperandType result{OperandKind::Expression, {}, std::numeric_limits<std::int64_t>::min(),
                           std::numeric_limits<std::int64_t>::max()};
        result.id = id(Id::Expression);
        return result;
    }
    if (name == "branch" || name == "jump") {
        OperandType result{OperandKind::Label};
        result.relocated_bits = name == "branch" ? 16 : 26;
        result.entry_target = name == "jump";
        result.exposable = true;
        result.id = id(name == "branch" ? Id::Branch : Id::Jump);
        return result;
    }
    // Release 6 compact branches and PC-relative operands.
    for (const auto& [spelling, type, bits] :
         {std::tuple{std::string_view{"branch21"}, Id::Branch21, 21U},
          std::tuple{std::string_view{"branch26"}, Id::Branch26, 26U},
          std::tuple{std::string_view{"pcrel19s2"}, Id::PcRelative19, 19U},
          std::tuple{std::string_view{"pcrel18s3"}, Id::PcRelative18, 18U}}) {
        if (name != spelling) continue;
        OperandType result{OperandKind::Label};
        result.relocated_bits = bits;
        result.exposable = true;
        result.pc_relative_label = type == Id::PcRelative19 || type == Id::PcRelative18;
        result.id = id(type);
        return result;
    }
    const auto parse = [](std::string_view text) -> std::optional<std::int64_t> {
        std::int64_t value{};
        const auto* end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value);
        if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
        return value;
    };
    // memN: a GPR base and a signed 16-bit offset, for an N-bit access;
    // memN_simmK: a signed K-bit offset, which takes no relocation.
    if (name.starts_with("mem")) {
        auto spelling = name.substr(3);
        const bool indexed = spelling.ends_with("_index");
        if (indexed) spelling.remove_suffix(6);
        std::int64_t offset_bits = 16;
        if (spelling.ends_with("_base")) {
            offset_bits = 0;
            spelling.remove_suffix(5);
        }
        if (const auto suffix = spelling.find("_simm"); suffix != std::string_view::npos) {
            const auto width = parse(spelling.substr(suffix + 5));
            if (!width || *width < 1 || *width > 16) return std::nullopt;
            offset_bits = *width;
            spelling = spelling.substr(0, suffix);
        }
        const auto bits = spelling.empty() ? std::optional<std::int64_t>(0) : parse(spelling);
        if (!bits || (*bits != 0 && *bits != 8 && *bits != 16 && *bits != 32 && *bits != 64 && *bits != 128)) {
            return std::nullopt;
        }
        OperandType result{OperandKind::Memory, "integer", 0, 31,
                           offset_bits == 16 ? 16U : 0U,
                           offset_bits == 0 ? 0 : -(std::int64_t{1} << (offset_bits - 1)),
                           offset_bits == 0 ? 0 : (std::int64_t{1} << (offset_bits - 1)) - 1,
                           static_cast<unsigned>(*bits)};
        if (indexed) {
            result.relocated_bits = 0;
            result.offset_minimum = 0;
            result.offset_maximum = 31;
        }
        result.exposable = !indexed;
        result.id = id(indexed ? Id::IndexedMemory : Id::Memory);
        return result;
    }
    // uimmN and simmN, and LO..HI; 16-bit fields take relocations.
    OperandType result{OperandKind::Immediate};
    result.exposable = true;
    result.id = id(Id::Immediate);
    if (const auto dots = name.find(".."); dots != std::string_view::npos) {
        const auto low = parse(name.substr(0, dots));
        const auto high = parse(name.substr(dots + 2));
        if (!low || !high || *low > *high) return std::nullopt;
        result.minimum = *low;
        result.maximum = *high;
        return result;
    }
    const bool is_signed = name.starts_with("simm");
    if (!is_signed && !name.starts_with("uimm")) return std::nullopt;
    const auto bits = parse(name.substr(4));
    if (!bits || *bits < 1 || *bits > 32) return std::nullopt;
    result.minimum = is_signed ? -(std::int64_t{1} << (*bits - 1)) : 0;
    result.maximum = is_signed ? (std::int64_t{1} << (*bits - 1)) - 1
                               : (std::int64_t{1} << *bits) - 1;
    result.relocated_bits = *bits == 16 ? 16 : 0;
    return result;
}

// The number of a general or floating register, from its storage.
std::optional<unsigned> register_number(std::string_view name) {
    static const auto registers = target_registers();
    for (const auto& reg : registers) {
        if (reg.name != name) continue;
        const auto storage = reg.storage;
        if (storage.size() < 2 || (storage[0] != 'r' && storage[0] != 'f')) return std::nullopt;
        unsigned value{};
        const auto parsed =
            std::from_chars(storage.data() + 1, storage.data() + storage.size(), value);
        if (parsed.ec != std::errc{}) return std::nullopt;
        return value;
    }
    return std::nullopt;
}

const InstructionModel instruction_model{
    32,
    operand_type,
    register_number,
    {"load", "coprocessor-load", "from-coprocessor", "to-coprocessor", "coprocessor",
     "condition-read", "condition-write", "no-delay-slot", "coprocessor-command",
     "pipe0", "pipe1"},
    {{"li", {OperandKind::Register, OperandKind::Expression},
      {"addiu", "ori", "lui", "dsll", "dsrl32"}},
     {"dli", {OperandKind::Register, OperandKind::Expression},
      {"addiu", "ori", "lui", "dsll", "dsrl32"}}},
    "at",
    {
#define X(name, mnemonic, ...) SelectedInstruction{mnemonic, {__VA_ARGS__}},
#include "target/mips/instructions.def"
#undef X
    },
    {}, 0, {"r29", "$::_addiu"},
};

TargetInfo make_target(ByteOrder order, std::vector<TriplePrefix> prefixes) {
    TargetInfo result{
        "mips", std::move(prefixes),
        {order, 8, 16, 8,
         order == ByteOrder::Big
             ? BitFieldOrder::MostSignificantFirst
             : BitFieldOrder::LeastSignificantFirst,
         CodeAddressRepresentation::Flat,
         // R4000-class FPUs, the VR4300 among them, trap on a quiet NaN
         // operand, and other legacy FPUs choose their own result; FPUs with
         // the 2008 encoding propagate a NaN operand.
         floating::NanEncoding{
             .legacy = true,
             .propagation = {floating::NanPropagation::Unimplemented,
                             floating::NanPropagation::Unimplemented,
                             floating::NanPropagation::Unimplemented,
                             floating::NanPropagation::Unimplemented}},
         "nan2008",
         floating::NanEncoding{
             .propagation = {floating::NanPropagation::FirstSignaling,
                             floating::NanPropagation::FirstSignaling,
                             floating::NanPropagation::FirstSignaling,
                             floating::NanPropagation::FirstSignaling}}},
        target_registers(),
        {
            {"i8", 8, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"u8", 8, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"i16", 16, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"u16", 16, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"i32", 32, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"u32", 32, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            // MIPS I/II use target-legalized 32-bit GPR pairs; MIPS III and
            // later select native 64-bit GPR operations for the same types.
            {"i64", 64, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"u64", 64, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"iptr", 32, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
            {"uptr", 32, "mips1", PatchAddressRepresentation::FlatUptr, false, true},
        },
        {},
        {{32, {"llsc"}}, {64, {"llsc", "mips3"}, true, 8}},
        {},
        target_options(),
        &subtargets,
        {integer_constant_materialization_cost,
         integer_operation_instructions, mips::bit_operation_instructions,
         integer_register_bits, mips::select_instructions},
        {{0, 0, 0, 0, true, true, true, true, false, true, true}},
        // Instruction memory operands are a GPR base plus a signed 16-bit
        // displacement; MIPS has no scaled index.
        {{32, 64, "integer", {0}, {}, {}, 16, "mips"},
         {64, 64, "integer", {0}, {}, {}, 16, "mips3"}},
        {{"fixed_vectors", {}}, {"integer128", {}}, {"atomics", "m.llsc"}, {"thread_local", {}}},
        {{"eabi32", 32}, {"n32", 32}},
        target_hazard_events(),
        {{"$::sqrt", "$::_sqrt"}},
    };
    // The models give the instruction table.
    result.instruction_model = &instruction_model;
    result.cost_model.equality_branch = true;
    result.cost_model.long_product = [](const Subtarget& cpu) { return !mips::release6(cpu); };
    result.cost_model.register_pressure = register_pressure;
    result.native_vector_widths = {{128, "mmi-vectors", "", 32, true, 0},
                                   {128, "rsp", "", 16, true, 0, 16}};
    result.native_vectors_available = [](const Subtarget& cpu) {
        return mmi_vectors(cpu) || cpu.has_feature(mips::Feature::Rsp);
    };
    result.cost_model.vector_operation = vector_operation;
    result.cost_model.lane_permutation = mmi_permutation;
    result.cost_model.memory_access = memory_access_instructions;
    result.cost_model.byte_store = mips::Instruction::Sb;
    result.cost_model.immediate_store = [](unsigned, std::uint64_t value) { return value == 0; };
    result.cost_model.shifted_mask = mips::shifted_mask_instructions;
    result.cost_model.immediate_bit_set = [](unsigned bits, std::uint64_t bit) { return bits >= 32 && bit <= 0xffff; };
    result.cost_model.base_displacement = [](std::uint64_t, std::int64_t bytes) {
        return std::in_range<std::int16_t>(bytes);
    };
    result.cost_model.floating_copy_access = floating_copy_access;
    result.cost_model.floating_instructions = [](const Subtarget&, unsigned bits) {
        using I = mips::Instruction;
        using F = TargetCostModel::FloatingInstructions;
        return bits == 32 ? F{I::AddS, I::SubS, I::MulS, I::DivS, I::MovS}
                          : F{I::AddD, I::SubD, I::MulD, I::DivD, I::MovD};
    };
    result.cost_model.integer_reload_latency = integer_reload_latency;
    result.cost_model.scalar_conversion_instructions = mips::scalar_conversion_instructions;
    result.cost_model.branch_words = 2;
    // Allocate the frame, save and restore the link, release the frame, and return.
    result.cost_model.inline_nonleaf_overhead = 5;
    // %gp_rel offsets are relative to _gp, which $gp holds. $zero serves
    // the whole vectors of the RSP.
    result.data_base_registers = {"gp", "zero"};
    // 64-bit integers are native from MIPS III and word pairs before it.
    result.form_access_bytes = [](const InstructionEntry& form) -> std::optional<unsigned> {
        const auto name = form.assembly_mnemonic;
        if (form.feature != "rsp" || form.volatile_effect || form.control != InstructionControlEffect::None) return std::nullopt;
        if (name.starts_with('v') || name.ends_with('2')) return 0;
        if (name.size() != 3 || (name[0] != 'l' && name[0] != 's') || name[2] != 'v') return std::nullopt;
        switch (name[1]) {
        case 'b': return 1;
        case 's': return 2;
        case 'l': return 4;
        case 'd': return 8;
        case 'q': return 16;
        // The others begin in front of their address, or wrap around.
        default: return std::nullopt;
        }
    };
    result.overlaps_passes = [](const Subtarget& cpu) { return cpu.has_feature(mips::Feature::Rsp); };
    result.select_vector = [](const Subtarget& cpu, unsigned bits, unsigned lanes, bool floating) {
        return cpu.has_feature(mips::Feature::Rsp) && !floating && bits == 16 && lanes == 8;
    };
    // The VFPU flushes subnormals and sums products in its own precision.
    result.vector_float_requires_fast_math = true;
    result.selected_integer_bits = integer_register_bits;
    result.software_float_expansion = [](const Subtarget& cpu, bool native) {
        if (!native) return SoftwareFloatExpansion::None;
        if (!cpu.has_feature(mips::Feature::HardFloat)) return SoftwareFloatExpansion::Binary32_64_128;
        if (cpu.has_feature(mips::Feature::SingleFloat)) return SoftwareFloatExpansion::Binary64_128;
        return cpu.selected_integer_bits() == 64 ? SoftwareFloatExpansion::Binary128
                                                 : SoftwareFloatExpansion::None;
    };
    // Native aggregate classification stores bit widths in 16 bits.
    result.record_transfer_limit_bytes = std::numeric_limits<std::uint16_t>::max() / 8U;
    result.reusable_native_fit_results = true;
    result.supports_sample_capture = true;
    result.supports_assembler_small_data = true;
    result.dwarf_dtprel = [](unsigned bytes, const std::string& symbol) {
        // MIPS DTP-relative relocations account for a 0x8000 bias.
        return (bytes == 8 ? "\t.dtpreldword " : "\t.dtprelword ") + symbol + "+32768\n";
    };
    result.integrated_assembler = &mips::assemble;
    result.elf_machine = mips::em_mips;
    result.linker = &mips::make_linker_target;
    result.round_overaligned_locals = true;
    result.supports_manual_variadic_parameters = true;
    result.modular_shift_counts = true;
    result.supports_manual_tail_outputs = true;
    result.places_naked_endpoints = true;
    return result;
}

// More specific ILP32 triples precede the LP64 prefixes. Not const:
// loading the models installs their instruction table.
TargetInfo big_endian = make_target(
    ByteOrder::Big, {{"mips64-unknown-linux-gnuabin32", 32}, {"mips64-linux-gnuabin32", 32},
                     {"mipsallegrex", 32}, {"mips64", 64}, {"mips", 32}});
TargetInfo little_endian = make_target(
    ByteOrder::Little,
    {{"mips64el-unknown-linux-gnuabin32", 32}, {"mips64el-linux-gnuabin32", 32},
     {"mips64r5900el", 32}, {"mipsallegrexel", 32}, {"mips64el", 64}, {"mipsel", 32}});

} // namespace

const TargetInfo& mips_target() { return big_endian; }
const TargetInfo& mipsel_target() { return little_endian; }

} // namespace cross
