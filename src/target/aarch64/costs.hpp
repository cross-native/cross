// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/options.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <vector>

namespace cross::aarch64 {

// Keep the mnemonic as the availability check. A tune may refine its
// price for a particular register view.
inline InstructionCostId form_cost(const Subtarget& target, Instruction op, std::string_view name) {
    // The model appends the named forms after the instruction set.
    // Search from that end on the scheduler's per-operation path.
    const auto& entries = target.target().instruction_costs;
    for (auto i = entries.size(); i != 0; --i) {
        if (entries[i - 1].name != name) continue;
        const InstructionCostId id{static_cast<std::uint16_t>(i - 1)};
        if (target.latency(id)) return id;
        break;
    }
    return op;
}

// Legalization requests native forms. Constant division also needs the
// selected divide and high product, including the high word of a long multiply.
inline std::vector<InstructionCostId> integer_operation_instructions(
    const Subtarget& subtarget, CostedIntegerOperation operation,
    const IntegerOperationCostQuery& query) {
    if (query.bits != 32 && query.bits != 64 &&
        !((operation == CostedIntegerOperation::Load || operation == CostedIntegerOperation::SignExtend) &&
          (query.bits == 8 || query.bits == 16))) return {};
    // Price constant expansions against a W multiply. Address formation
    // can fold the index into a shifted add, so leave non-native X
    // queries to the existing address cost model.
    if (operation == CostedIntegerOperation::Multiply && (query.bits == 32 || query.native_only)) {
        const auto form = form_cost(subtarget, Instruction::Mul, query.bits == 32 ? "madd/w" : "madd/x");
        if (form != InstructionCostId{Instruction::Mul}) return {form};
    }
    if (!query.native_only && operation != CostedIntegerOperation::Divide &&
        operation != CostedIntegerOperation::MultiplyHigh) return {};
    using I = Instruction;
    switch (operation) {
    case CostedIntegerOperation::Load:
        if (query.bits == 8) return {query.is_signed ? I::Ldrsb : I::Ldrb};
        if (query.bits == 16) return {query.is_signed ? I::Ldrsh : I::Ldrh};
        // Scalar, floating and vector LDR share the mnemonic price.
        return {find_instruction_cost(subtarget.target(), "ldr").value_or(I::Ldr)};
    case CostedIntegerOperation::SignExtend:
        if (query.bits == 8) return {I::Sxtb};
        if (query.bits == 16) return {I::Sxth};
        if (query.bits != 32) return {};
        if (query.index_scale) {
            // Indexed accesses and ADD (extended register) absorb SXTW.
            // A long multiply-add can also take the word directly.
            const auto scale = *query.index_scale;
            if (std::has_single_bit(scale) ? scale <= 16 :
                scale <= 0x7fffffff && subtarget.has_instruction(I::Smaddl)) return {};
        }
        return {I::Sxtw};
    case CostedIntegerOperation::Add:
        if (query.immediate && !arithmetic_immediate(*query.immediate)) {
            if (!arithmetic_immediate(-*query.immediate)) return {};
            return {I::Sub};
        }
        return {I::Add};
    case CostedIntegerOperation::Subtract:
        if (query.native_only && query.immediate.value_or(0)) return {};
        return {I::Sub};
    case CostedIntegerOperation::Negate: return {I::Neg};
    case CostedIntegerOperation::ShiftLeft:
        return {query.immediate ? I::Lsl : I::Lslv};
    case CostedIntegerOperation::Multiply: return {I::Mul};
    case CostedIntegerOperation::MultiplyHigh:
        if (query.bits == 64) return {query.is_signed ? I::Smulh : I::Umulh};
        return {query.is_signed ? I::Smull : I::Umull, I::Lsr};
    case CostedIntegerOperation::CompareLess:
        if (query.immediate) {
            const auto n = *query.immediate;
            const auto opposite = query.bits == 32 ? static_cast<std::uint32_t>(-n) : -n;
            if (!arithmetic_immediate(n) && !arithmetic_immediate(opposite)) return {};
        }
        return {I::Cmp};
    case CostedIntegerOperation::CompareGreaterEqualResult: return {I::Cmp, I::Cset};
    case CostedIntegerOperation::Divide: {
        // Some tunes refine the mnemonic price by register width.
        const auto divide = query.is_signed ? I::Sdiv : I::Udiv;
        if (query.native_only || !subtarget.has_instruction(divide)) return {divide};
        const auto name = query.is_signed ? (query.bits == 32 ? "sdiv/w" : "sdiv/x")
                                          : (query.bits == 32 ? "udiv/w" : "udiv/x");
        const auto form = find_instruction_cost(subtarget.target(), name);
        if (form && subtarget.latency(*form)) return {*form};
        return {divide};
    }
    }
    return {};
}

// The instructions AArch64 computes a bit operation with: clz, rbit and
// clz, rev, rev16 for 16 bits, and rorv, after a neg of the count for a
// left rotation; none for a population count, which base A64 has no
// general-register instruction for, and for other widths, which MIR widens
// or computes inline.
inline std::vector<InstructionCostId> bit_operation_instructions(
    const Subtarget&, CostedBitOperation operation, unsigned bits) {
    using I = Instruction;
    const bool native = bits == 32 || bits == 64;
    switch (operation) {
    case CostedBitOperation::CountLeadingZeros:
        if (native) return {I::Clz};
        return {};
    case CostedBitOperation::CountTrailingZeros:
        if (native) return {I::Rbit, I::Clz};
        return {};
    case CostedBitOperation::PopulationCount: return {};
    case CostedBitOperation::ByteSwap:
        if (bits == 16) return {I::Rev16};
        if (native) return {I::Rev};
        return {};
    case CostedBitOperation::RotateLeft:
        if (native) return {I::Neg, I::Rorv};
        return {};
    case CostedBitOperation::RotateRight:
        if (native) return {I::Rorv};
        return {};
    }
    return {};
}

// UBFX or UBFIZ, or a shift and an AND, whose immediate holds any run of
// bits, which may wrap around.
inline unsigned shifted_mask_instructions(const Subtarget& subtarget, unsigned bits, int left, std::uint64_t mask) {
    const auto all = UINT64_MAX >> (64 - bits);
    const auto run = [](std::uint64_t value) {
        const auto field = value >> std::countr_zero(value);
        return (field & (field + 1)) == 0;
    };
    if (mask == all) return left != 0;
    if (run(mask) && std::countr_zero(mask) == std::max(left, 0)) return 1;
    return (left != 0) + 1U +
        (run(mask) || run(~mask & all) ? 0U : subtarget.integer_constant_materialization_cost({bits, mask, 0, false}));
}

// csel chooses between integers of at most 64 bits without a branch, and
// fcsel between f32 or f64 values.
inline std::vector<InstructionCostId> select_instructions(const Subtarget& subtarget,
                                                          const SelectCostQuery& query) {
    if (query.bits == 0 || query.bits > 64) return {};
    if (query.floating) {
        if ((query.bits != 32 && query.bits != 64) || !subtarget.has_feature("fp")) return {};
        return {Instruction::Fcsel};
    }
    return {Instruction::Csel};
}

inline std::optional<int> select_size_delta(const Subtarget& subtarget,
                                            const CompilerOptions&,
                                            const SelectSizeQuery& query) {
    if (select_instructions(subtarget, query.value).empty()) return std::nullopt;
    // One A64 word each for the select, the removed conditional branch,
    // and any additional transfer. A zero test can be part of the branch
    // instruction but needs its own word before a select.
    constexpr int word_bytes = 4;
    return word_bytes * (int(query.tests_zero) - int(query.has_second_transfer));
}

inline unsigned integer_register_bits(const Subtarget&) { return 64; }

// Register-offset loads/stores absorb an unscaled index or a shift by the
// access width. Otherwise a shifted add forms the address separately.
inline unsigned indexed_address_cost(const Subtarget&, std::uint64_t scale,
                                      unsigned bytes) {
    return scale == 1 || (scale == bytes && std::has_single_bit(bytes)) ? 0U : 1U;
}

// index_updates can write back a signed nine-bit byte step on a scalar
// or vector transfer at the old (post-index) or new (pre-index) base.
inline bool address_writeback(const Subtarget&, const CompilerOptions& options, std::uint64_t bytes,
                              std::int64_t offset, std::int64_t step) {
    return options.peephole2 && options.register_allocation &&
           bytes <= 16 && std::has_single_bit(bytes) && step >= -256 && step <= 255 &&
           (offset == 0 || offset == step);
}

// One ldr or str moves a scalar of 1 to 8 bytes, or a vector of 8 or 16
// bytes in a d or q register, at any alignment; under -mstrict-align a
// scalar needs its natural alignment, and a vector below its own is one ld1
// or st1 of its bytes from an address in a register.
inline unsigned memory_access_instructions(const Subtarget& subtarget, const CompilerOptions& options,
                                           const MemoryAccessCostQuery& query) {
    const bool strict = resolved_bool(options, "m.strict-align");
    if (query.vector) {
        if ((query.bytes != 8 && query.bytes != 16) || !subtarget.has_feature("simd")) return 0;
        if (options.peephole2 && options.register_allocation &&
            (!strict || query.alignment >= query.bytes))
            return query.count / 2 + query.count % 2;
        const auto access = !strict || query.alignment >= query.bytes ? 1U : 2U;
        // An unallocated splat goes through a vector home before its store.
        return query.count * (access + (query.constant_zero && !options.register_allocation ? 2U : 0U));
    }
    if (query.bytes == 0 || query.bytes > 8 || !std::has_single_bit(query.bytes) ||
        (strict && query.alignment < query.bytes)) return 0;
    // Four- and eight-byte scalar accesses can use LDP/STP when the
    // unrolled loop exposes the consecutive elements.
    if (options.peephole2 && options.unroll_loops && options.unroll_factor >= 2 &&
        (query.bytes == 4 || query.bytes == 8)) {
        return query.count / 2 + query.count % 2;
    }
    return query.count;
}

// A whole structure replaces all the vector transfers and the entire
// transpose. Generic estimates are midway between the in-order and large
// cores, rounded up. Either way the address is a bare base register.
inline InterleavedAccessCost interleaved_access(const Subtarget& target, const CompilerOptions& options,
                                                const MemoryAccessCostQuery& q, unsigned fields,
                                                unsigned lane_bytes) {
    using I = Instruction;
    if (!options.machine_combine || !options.register_allocation || !options.peephole2 ||
        !q.vector || (q.bytes != 8 && q.bytes != 16) || fields < 2 || fields > 4 ||
        lane_bytes >= q.bytes || (resolved_bool(options, "m.strict-align") && q.alignment < lane_bytes))
        return {};
    constexpr I instructions[] = {I::VectorLd2, I::VectorLd3, I::VectorLd4, I::VectorSt2, I::VectorSt3, I::VectorSt4};
    constexpr const char* names[] = {"ld2/d", "ld3/d", "ld4/d", "st2/d", "st3/d", "st4/d",
                                     "ld2/q", "ld3/q", "ld4/q", "st2/q", "st3/q", "st4/q",
                                     "ld2/2d", "ld3/2d", "ld4/2d", "st2/2d", "st3/2d", "st4/2d"};
    const auto op = (q.store ? 3U : 0U) + fields - 2;
    if (!target.has_instruction(instructions[op])) return {};
    const auto index = (lane_bytes == 8 ? 12U : q.bytes == 16 ? 6U : 0U) + op;
    const auto cost = find_instruction_cost(target.target(), names[index]);
    // Count issue work on both sides. A pair of quadword transfers
    // can occupy the load or store pipe for several cycles.
    constexpr const char* pairs[] = {"ldp/d", "ldp/q", "stp/d", "stp/q"};
    const auto pair = find_instruction_cost(target.target(), pairs[2 * q.store + (q.bytes == 16)]);
    if (!cost || !pair) return {};
    const auto rows = fields * q.count;
    const auto issue = target.instruction_cost(*pair).issue;
    const auto ordinary = resolved_bool(options, "m.strict-align") && q.alignment < q.bytes
        ? fields * memory_access_instructions(target, options, q)
        : rows / 2 * issue + (rows % 2) * ((issue + 1) / 2);
    return {q.count * target.instruction_cost(*cost).issue, ordinary};
}

// Multiplication by one plus a power of two uses an immediate shift and
// an addition for lanes without an integer multiply.
inline std::optional<unsigned> vector_multiply_add_shift(std::uint64_t multiplier) {
    if (multiplier <= 2 || !std::has_single_bit(multiplier - 1)) return std::nullopt;
    return static_cast<unsigned>(std::countr_zero(multiplier - 1));
}

inline InstructionCostId vector_cost(const Subtarget& target, Instruction op, unsigned bits, unsigned lane) {
    using I = Instruction;
    const bool d = bits == 64;
    const bool four = bits == 128 && lane == 32;
    const auto form = [&](std::string_view name) { return form_cost(target, op, name); };
    switch (op) {
    case I::VectorAdd: return form("add/v");
    case I::VectorSub: return form("sub/v");
    case I::VectorNeg: return form("neg/v");
    case I::VectorAnd: return form("and/v");
    case I::VectorBic: return form("bic/v");
    case I::VectorOrr: return form("orr/v");
    case I::VectorOrn: return form("orn/v");
    case I::VectorEor: return form("eor/v");
    case I::VectorMov: return form("mov/v");
    case I::VectorClz: return form("clz/v");
    case I::VectorRbit: return form("rbit/v");
    case I::Rev16: return form("rev16/v");
    case I::VectorRev32: return form("rev32/v");
    case I::VectorMul: return form(d ? "mul/d" : "mul/q");
    case I::VectorSmull: return form("smull/v");
    case I::VectorUmull: return form("umull/v");
    case I::VectorMla: if (d) return form("mla/d"); break;
    case I::VectorMls: if (d) return form("mls/d"); break;
    case I::VectorSshl: if (d) return form("sshl/d"); break;
    case I::VectorUshl: if (d) return form("ushl/d"); break;
    case I::VectorFadd: return I::Fadd;
    case I::VectorFsub: return I::Fsub;
    case I::VectorFmul: return I::Fmul;
    case I::VectorFneg: return I::Fneg;
    case I::VectorFmov: return I::Fmov;
    case I::VectorFmla: if (d) return form("fmla/d"); break;
    case I::VectorFmls: if (d) return form("fmls/d"); break;
    case I::VectorFaddp: if (d) return form("faddp/d"); break;
    case I::VectorFdiv: return form(d ? "fdiv/2s" : four ? "fdiv/4s" : "fdiv/2d");
    case I::VectorScvtf: return form(four ? "scvtf/4s" : "scvtf/v");
    case I::VectorUcvtf: return form(four ? "ucvtf/4s" : "ucvtf/v");
    case I::VectorFcvtzs: return form(four ? "fcvtzs/4s" : "fcvtzs/v");
    case I::VectorFcvtzu: return form(four ? "fcvtzu/4s" : "fcvtzu/v");
    case I::VectorTbl: if (!d) return form("tbl/q"); break;
    case I::VectorAddv:
        if (bits / lane == 4) return form("reduce/4");
        if (bits / lane == 8) return form("reduce/8");
        break;
    default: break;
    }
    return op;
}

// The Advanced SIMD instructions of a packed operation on 64- or 128-bit
// vectors, or none where lanes need scalar instructions. A shift right by
// the lanes of a register negates them for ushl or sshl. A select uses one
// of bsl, bit, and bif.
inline std::vector<InstructionCostId> vector_instructions(
    const Subtarget& subtarget, const VectorOperationCostQuery& query) {
    using I = Instruction;
    using O = CostedVectorOperation;
    // A single floating lane is the scalar alternative to packing.
    if (query.floating && query.vector_bits == query.element_bits &&
        (query.element_bits == 32 || query.element_bits == 64) && subtarget.has_feature("fp")) {
        switch (query.operation) {
        case O::Add: return {I::Fadd};
        case O::Subtract: return {I::Fsub};
        case O::Multiply: return {I::Fmul};
        case O::Divide: return {I::Fdiv};
        case O::FloatToSignedInteger: return {I::Fcvtzs};
        case O::FloatToUnsignedInteger: return {I::Fcvtzu};
        default: return {};
        }
    }
    const bool lanes = query.element_bits == 8 || query.element_bits == 16 ||
                       query.element_bits == 32 || query.element_bits == 64;
    if (!subtarget.has_feature("simd") || (query.vector_bits != 64 && query.vector_bits != 128) ||
        !lanes || (query.floating && query.element_bits < 32)) {
        return {};
    }
    if (!query.floating && query.vector_bits == 128 && query.element_bits == 16) {
        switch (query.operation) {
        case O::BroadcastWord: return {I::VectorDup};
        case O::SplicePrevious: return {I::VectorExt};
        case O::PackBytePairs: return {I::VectorAnd, I::VectorShl, I::VectorOrr};
        default: break;
        }
    }
    if (!query.floating && query.element_bits == 32) {
        switch (query.operation) {
        case O::BroadcastWord: return {I::VectorDup};
        case O::ClampWordToByte:
            return {I::VectorSshr, I::VectorBic, I::VectorCmgt, I::VectorOrr, I::VectorAnd};
        case O::PackFourBytes:
            return {I::VectorShl, I::VectorOrr, I::VectorShl, I::VectorOrr, I::VectorShl, I::VectorOrr};
        case O::ExtractWordPairs: {
            std::vector<InstructionCostId> code;
            for (unsigned i = 0; i < query.vector_bits / 32; ++i)
                code.insert(code.end(), {I::VectorUmov, I::VectorUmov, I::Orr});
            return code;
        }
        default: break;
        }
    }
    if (query.floating && query.element_bits == 32) {
        if (query.operation == O::PackSignedToFloat && query.vector_bits == 128)
            return {I::VectorDup, I::VectorIns, I::VectorIns, I::VectorIns, I::VectorScvtf};
    }
    if (!query.floating && query.vector_bits == 128) {
        switch (query.operation) {
        case O::LanePopcount: {
            std::vector<InstructionCostId> code{I::VectorCnt};
            for (unsigned n = 8; n < query.element_bits; n *= 2) code.push_back(I::VectorUaddlp);
            return code;
        }
        case O::LaneClz: case O::LaneCtz: {
            std::vector<InstructionCostId> code;
            if (query.operation == O::LaneCtz) {
                code.push_back(I::VectorRbit);
                if (query.element_bits > 8)
                    code.push_back(query.element_bits == 16 ? I::Rev16 :
                                   query.element_bits == 32 ? I::VectorRev32 : I::VectorRev64);
            }
            code.push_back(I::VectorClz);
            if (query.element_bits == 64)
                code.insert(code.end(), {I::VectorCmeq, I::VectorUshr, I::VectorUshr, I::VectorAnd, I::VectorAdd});
            return code;
        }
        case O::LaneBswap:
            if (query.element_bits == 8) return {};
            return {query.element_bits == 16 ? I::Rev16 :
                    query.element_bits == 32 ? I::VectorRev32 : I::VectorRev64};
        case O::LaneRotateLeft: case O::LaneRotateRight:
            if (!query.lane_shift || query.lane_shift >= query.element_bits) return {};
            return {I::VectorShl, I::VectorUshr, I::VectorOrr};
        case O::SignExtendLow: return {I::VectorSxtl};
        case O::SignExtendHigh: return {I::VectorSxtl2};
        case O::ZeroExtendLow: return {I::VectorUxtl};
        case O::ZeroExtendHigh: return {I::VectorUxtl2};
        case O::TruncateLanes: return {I::VectorUzp1};
        case O::SaturateSigned: return {I::VectorSqxtn, I::VectorSqxtn2};
        case O::SaturateSignedToUnsigned: return {I::VectorSqxtun, I::VectorSqxtun2};
        case O::SaturateUnsigned: return {I::VectorUqxtn, I::VectorUqxtn2};
        case O::ShiftNarrow: return {I::VectorShrn, I::VectorShrn2};
        case O::RoundShiftNarrow: return {I::VectorRshrn, I::VectorRshrn2};
        case O::SignedPairSum: return {I::VectorSaddlp};
        case O::UnsignedPairSum: return {I::VectorUaddlp};
        case O::SignedMultiplyHigh:
            if (query.element_bits <= 32) return {I::VectorSmull, I::VectorSmull2, I::VectorUzp2};
            return {};
        case O::UnsignedMultiplyHigh:
            if (query.element_bits <= 32) return {I::VectorUmull, I::VectorUmull2, I::VectorUzp2};
            return {};
        default: break;
        }
    }
    if (query.operation == O::WideningMultiply || query.operation == O::WideningMultiplyAdd ||
        query.operation == O::WideningMultiplySubtract) {
        if (query.vector_bits != 128 || query.floating || query.element_bits < 16) return {};
        if (query.operation == O::WideningMultiplyAdd) return {I::VectorSmlal};
        if (query.operation == O::WideningMultiplySubtract) return {I::VectorSmlsl};
        return {I::VectorSmull};
    }
    if (query.operation == O::SignExtendHalfWidth || query.operation == O::ZeroExtendHalfWidth) {
        if (query.vector_bits != 128 || query.floating || query.element_bits < 16) return {};
        return {query.operation == O::SignExtendHalfWidth ? I::VectorSxtl : I::VectorUxtl};
    }
    if (query.operation == O::ExtractOrdered) {
        // Lane zero is already a scalar register view.
        return std::vector<InstructionCostId>(
            query.vector_bits / query.element_bits - 1, I::VectorDup);
    }
    if (query.operation == O::Select) return {I::VectorBsl};
    if (query.floating) {
        switch (query.operation) {
        case O::Add:
        case O::Subtract: return {I::VectorFadd};
        case O::MultiplyByElement:
        case O::Multiply: return {I::VectorFmul};
        case O::BroadcastFloat:
        case O::ExtractFloat: return {I::VectorDup};
        case O::InsertFloat: return {I::VectorIns};
        case O::Divide: return {I::VectorFdiv};
        case O::SignedLanesToFloat: return {I::VectorScvtf};
        case O::UnsignedLanesToFloat: return {I::VectorUcvtf};
        case O::SaturatingFloatToUnsigned: return {I::VectorFcvtzu};
        case O::SaturatingFloatToSigned:
        case O::FloatToSignedInteger: return {I::VectorFcvtzs};
        case O::FloatToUnsignedInteger: return {I::VectorFcvtzu};
        case O::Compare: return {I::VectorFcmgt};
        case O::BitAnd:
        case O::BitOr:
        case O::BitXor: return {I::VectorAnd};
        default: return {};
        }
    }
    switch (query.operation) {
    case O::Add:
    case O::Subtract: return {I::VectorAdd};
    case O::UnsignedAbsoluteDifference:
        if (query.element_bits <= 32) return {I::VectorUabd};
        return {};
    case O::ByteSum: case O::ByteDistanceSum: case O::EqualByteCount: case O::SignedPairProducts:
        if (query.vector_bits != 128 || query.element_bits != 32) return {};
        if (query.operation == O::SignedPairProducts) return {I::VectorSmull, I::VectorSmull2, I::VectorAddp};
        if (query.operation == O::ByteDistanceSum) return {I::VectorUabd, I::VectorUaddlp, I::VectorUaddlp};
        if (query.operation == O::EqualByteCount)
            return {I::VectorCmeq, I::VectorNeg, I::VectorUaddlp, I::VectorUaddlp};
        return {I::VectorUaddlp, I::VectorUaddlp};
    case O::SignedFractionalMultiply:
        if (query.element_bits == 16 && query.vector_bits == 128)
            return {I::VectorSmull, I::VectorSmull2, I::VectorUshr, I::VectorUshr, I::VectorUzp1};
        return {};
    case O::SignedAbsoluteDifference:
        if (query.element_bits <= 32) return {I::VectorSabd};
        return {};
    case O::UnsignedSaturatingAdd:
        if (query.element_bits <= 32) return {I::VectorUqadd};
        return {};
    case O::UnsignedRoundedAverage:
        if (query.element_bits <= 32) return {I::VectorUrhadd};
        return {};
    case O::Multiply:
        if (query.element_bits <= 32) return {I::VectorMul};
        if (query.element_bits == 64 && query.vector_bits == 128 && query.constant_multiplier &&
            vector_multiply_add_shift(*query.constant_multiplier)) return {I::VectorShl, I::VectorAdd};
        return {};
    case O::Divide: return {};
    case O::BitAnd:
    case O::BitOr:
    case O::BitXor: return {I::VectorAnd};
    case O::ShiftLeft:
        if (query.uniform_shift) return {I::VectorShl};
        return {I::VectorUshl};
    case O::ShiftRightArithmetic:
        if (query.uniform_shift) return {I::VectorSshr};
        return {I::VectorNeg, I::VectorSshl};
    case O::ShiftRightLogical:
        if (query.uniform_shift) return {I::VectorUshr};
        return {I::VectorNeg, I::VectorUshl};
    case O::Compare: return {I::VectorCmgt};
    case O::Extremum: // SMAX and its kin issue like a comparison.
        if (query.element_bits <= 32) return {I::VectorCmgt};
        return {};
    default: return {};
    }
}

inline std::vector<InstructionCostId> vector_operation_instructions(
    const Subtarget& target, const VectorOperationCostQuery& q) {
    using I = Instruction;
    using O = CostedVectorOperation;
    auto code = vector_instructions(target, q);
    for (auto& id : code) {
        if (!target.has_instruction(id)) return {};
        const auto op = static_cast<I>(id.value);
        if (op == I::Fdiv && q.element_bits == 32) id = form_cost(target, op, "fdiv/s");
        else if (op == I::VectorDup && q.operation != O::BroadcastWord && q.operation != O::PackSignedToFloat)
            id = form_cost(target, op, "dup/lane");
        else if (op == I::VectorIns && q.operation == O::PackSignedToFloat)
            id = form_cost(target, op, "ins/gpr");
        else id = vector_cost(target, op, q.vector_bits, q.element_bits);
    }
    return code;
}

} // namespace cross::aarch64
