// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/target.hpp"

#include "target/x86_64/assembler.hpp"
#include "target/x86_64/elf.hpp"
#include "target/x86_64/linker.hpp"

#include "target/subtarget.hpp"
#include "target/x86_64/bit_operations.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/manual_endpoint.hpp"
#include "target/x86_64/select_operations.hpp"
#include "target/x86_64/vector_operations.hpp"
#include "target/x86_64/permutation.hpp"

#include <bit>
#include <utility>

namespace cross {
namespace {

std::string_view feature_name(x86_64::RegisterFeature feature) {
    switch (feature) {
    case x86_64::RegisterFeature::base: return "base";
    case x86_64::RegisterFeature::avx: return "avx";
    case x86_64::RegisterFeature::avx512f: return "avx512f";
    }
    return "unknown";
}

std::vector<RegisterEntry> target_registers() {
    std::vector<RegisterEntry> result;
    result.reserve(x86_64::register_views().size());
    for (const auto& view : x86_64::register_views()) {
        std::vector<RegisterEntry::ScalarMode> hard_modes;
        if (view.register_class == x86_64::RegisterClass::integer) {
            hard_modes.push_back({view.bits, false});
        } else if (view.register_class == x86_64::RegisterClass::simd) {
            if (view.bits >= 32) {
                hard_modes.push_back({32, false});
                hard_modes.push_back({32, true});
            }
            if (view.bits >= 64) {
                hard_modes.push_back({64, false});
                hard_modes.push_back({64, true});
            }
        }
        const auto register_class =
            view.register_class == x86_64::RegisterClass::integer
                ? "integer"
                : view.register_class == x86_64::RegisterClass::simd
                      ? "simd"
                      : view.register_class == x86_64::RegisterClass::mask
                            ? "mask" : "x87";
        result.push_back({view.name, view.storage_name, view.bits,
                          register_class,
                          feature_name(view.required_feature), view.address_capable,
                          std::move(hard_modes),
                          view.storage_name == "rsp" ||
                              view.storage_name == "rbp"});
        auto& entry = result.back();
        entry.instruction_vector_values = view.register_class == x86_64::RegisterClass::simd;
        if (view.register_class == x86_64::RegisterClass::simd)
            entry.instruction_scalar_modes = {{32, true}, {64, true}};
        else if (view.register_class == x86_64::RegisterClass::x87)
            entry.instruction_scalar_modes = {{80, true}};
        else entry.instruction_scalar_modes = {{view.bits, false}};
    }
    return result;
}

RegisterPressureModel register_pressure(
    const Subtarget& subtarget, const CompilerOptions& options,
    const RegisterPressureQuery& query) {
    RegisterPressureModel result;
    result.integer = {"integer", 64, 0,
        {"rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11",
         "rbx", "r12", "r13", "r14", "r15"}};
    // RBP is a preserved-only color; frame state can reserve it.
    const auto clobbers_frame = [&](const AbiEntry* abi) {
        return !abi || std::any_of(abi->call_clobbers.begin(),
            abi->call_clobbers.end(), [&](const std::string& name) {
                const auto* reg = find_register(subtarget.target(), name);
                return reg && reg->storage == "rbp";
            });
    };
    if (!query.frame_pointer && subtarget.object_format() != ObjectFormat::Coff &&
        !query.interfaces.empty() && !clobbers_frame(query.interfaces.front())) {
        result.integer.registers.push_back("rbp");
    }
    unsigned vector_bits = subtarget.has_feature(x86_64::Feature::Avx512f)
        ? 512U : subtarget.has_feature(x86_64::Feature::Avx2) ? 256U : 128U;
    const auto preference = resolved_text(options, "m.prefer-vector-width", "none");
    if (preference == "128") vector_bits = std::min(vector_bits, 128U);
    if (preference == "256") vector_bits = std::min(vector_bits, 256U);
    // XMM0-XMM2 stage emitter operands and parallel copies.
    result.floating = {"simd", 64, vector_bits,
        {"xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
         "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"},
        3};
    return result;
}

unsigned integer_constant_materialization_cost(
    const Subtarget&, const IntegerConstantCostQuery& query) {
    if (query.bits > 64 || query.high != 0) return 2;
    if (query.bits < 64) return 1;
    const auto value = static_cast<std::int64_t>(query.low);
    return value < std::numeric_limits<std::int32_t>::min() ||
                   value > std::numeric_limits<std::int32_t>::max()
               ? 2U
               : 1U;
}

// IMUL, the one-operand MUL/IMUL, and DIV/IDIV; wider values are expanded
// inline.
std::vector<InstructionCostId> integer_operation_instructions(
    const Subtarget& subtarget, CostedIntegerOperation operation,
    const IntegerOperationCostQuery& query) {
    using x86_64::Instruction;
    if (query.native_only && query.bits > 64) return {};
    const bool wide = query.bits == 64;
    switch (operation) {
    case CostedIntegerOperation::Load: {
        const auto name = query.bits == 8 ? (query.is_signed ? "movsbl.2" : "movzbl.2") :
                          query.bits == 16 ? (query.is_signed ? "movswl.2" : "movzwl.2") :
                          wide ? "movq.2" : "movl.2";
        const auto form = find_instruction_cost(subtarget.target(), name);
        if (!form || !subtarget.latency(*form)) return {};
        return {*form};
    }
    case CostedIntegerOperation::SignExtend:
        if (query.bits == 8 || query.bits == 16)
            return {*find_instruction_cost(subtarget.target(), query.bits == 8 ? "movsbl.2" : "movswl.2")};
        if (query.bits != 32) return {};
        return {Instruction::Movslq};
    case CostedIntegerOperation::Add:
        if (query.bits != 32 && !wide) return {};
        if (wide && query.immediate &&
            !std::in_range<std::int32_t>(static_cast<std::int64_t>(*query.immediate))) return {};
        return {wide ? Instruction::Addq : Instruction::Addl};
    case CostedIntegerOperation::Subtract:
        // SUB takes an immediate subtrahend, never a constant minuend.
        if (query.native_only && query.immediate.value_or(0)) return {};
        if (query.bits != 32 && !wide) return {};
        return {wide ? Instruction::Subq : Instruction::Subl};
    case CostedIntegerOperation::ShiftLeft:
        if ((query.bits != 32 && !wide) || !query.immediate) return {};
        return {wide ? Instruction::Shlq : Instruction::Shll};
    case CostedIntegerOperation::Negate:
        if (query.bits != 32 && !wide) return {};
        return {wide ? Instruction::Negq : Instruction::Negl};
    case CostedIntegerOperation::Multiply:
        if (query.bits > 64) return {};
        if (query.immediate && (query.bits == 32 || wide) &&
            (*query.immediate == 3 || *query.immediate == 5 ||
             *query.immediate == 9)) {
            return {wide ? Instruction::Leaq : Instruction::Leal};
        }
        return {wide ? Instruction::Imulq
                : query.bits == 16 ? Instruction::Imulw
                                   : Instruction::Imull};
    case CostedIntegerOperation::MultiplyHigh:
        if (query.bits != 32 && !wide) return {};
        return {query.is_signed ? (wide ? Instruction::Imulq : Instruction::Imull)
                                : (wide ? Instruction::Mulq : Instruction::Mull)};
    case CostedIntegerOperation::CompareLess:
        return {wide ? Instruction::Cmpq : Instruction::Cmpl};
    case CostedIntegerOperation::CompareGreaterEqualResult:
        return {wide ? Instruction::Cmpq : Instruction::Cmpl,
                query.is_signed ? Instruction::Setge : Instruction::Setae, Instruction::Movzbl};
    case CostedIntegerOperation::Divide:
        if (query.bits != 32 && !wide) return {};
        return {query.is_signed ? (wide ? Instruction::Idivq : Instruction::Idivl)
                                : (wide ? Instruction::Divq : Instruction::Divl)};
    }
    return {};
}

std::optional<TargetCostModel::PolynomialByteInstruction> polynomial_byte(
    const Subtarget& subtarget, const CompilerOptions& options, AbiId function_abi,
    unsigned bits, std::uint64_t feedback) {
    if (bits != 32 || feedback != 0x82f63b78U) return std::nullopt;
    const auto& target = subtarget.target();
    // CrcByte stages a spilled result in RAX and a rematerialized or
    // overlapping byte in R11. Both must be available before allocation.
    const auto* abi = find_abi(target, function_abi);
    if (!abi || register_reserved(target, options, *abi, "rax") ||
        register_reserved(target, options, *abi, "r11")) return std::nullopt;
    for (const auto* form : find_instruction_forms(target, "$::_crc32")) {
        if (form->operands.size() != 2 || form->operands[0].register_bits != 32 ||
            form->operands[1].register_bits != 8 || subtarget.form_conflict(*form)) continue;
        const auto id = instruction_form_id(target, *form);
        return TargetCostModel::PolynomialByteInstruction{
            id, subtarget.latency(target.form_instructions[id.value]), 8};
    }
    return std::nullopt;
}

unsigned integer_register_bits(const Subtarget&) { return 64; }

// Moves take any alignment; a vector needs the feature of its width.
unsigned memory_access_instructions(const Subtarget& subtarget, const CompilerOptions&,
                                    const MemoryAccessCostQuery& query) {
    if (!query.vector) return query.bytes != 0 && query.bytes <= 8 ? query.count : 0U;
    // A half-width load feeding a widening cast uses one 64-bit move.
    if (query.bytes == 16 || (query.bytes == 8 && !query.store)) return query.count;
    if (query.bytes == 32) return subtarget.has_feature(x86_64::Feature::Avx) ? query.count : 0U;
    if (query.bytes == 64) return subtarget.has_feature(x86_64::Feature::Avx512f) ? query.count : 0U;
    return 0;
}

const SubtargetTable subtargets{
    "x86-64",
    {
        {"base", true, false, {}, {}},
        {"sse3", false, true, {"base"}, {}},
        {"ssse3", false, true, {"sse3"}, {}},
        {"sse4.1", false, true, {"ssse3"}, {}},
        {"sse4.2", false, true, {"sse4.1"}, {}},
        {"popcnt", false, true, {"base"}, {}},
        {"aes", false, true, {"base"}, {}},
        {"pclmul", false, true, {"base"}, {}},
        {"avx", false, true, {"sse4.2"}, {}},
        {"f16c", false, true, {"avx"}, {}},
        {"fma", false, true, {"avx"}, {}},
        {"avx2", false, true, {"avx"}, {}},
        {"bmi", false, true, {"base"}, {}},
        {"bmi2", false, true, {"base"}, {}},
        {"lzcnt", false, true, {"base"}, {}},
        {"movbe", false, true, {"base"}, {}},
        {"adx", false, true, {"base"}, {}},
        {"rdrnd", false, true, {"base"}, {}},
        {"rdseed", false, true, {"base"}, {}},
        {"sha", false, true, {"base"}, {}},
        {"gfni", false, true, {"base"}, {}},
        {"vpclmulqdq", false, true, {"avx", "pclmul"}, {}},
        {"vaes", false, true, {"avx2", "aes"}, {}},
        {"serialize", false, true, {"base"}, {}},
        {"cx16", false, true, {"base"}, {}},
        {"rdtscp", false, true, {"base"}, {}},
        {"xsave", false, true, {"base"}, {}},
        {"xsaveopt", false, true, {"xsave"}, {}},
        {"xsavec", false, true, {"xsave"}, {}},
        {"xsaves", false, true, {"xsave"}, {}},
        {"fsgsbase", false, true, {"base"}, {}},
        {"rdpid", false, true, {"base"}, {}},
        {"pku", false, true, {"base"}, {}},
        {"clflushopt", false, true, {"base"}, {}},
        {"clwb", false, true, {"base"}, {}},
        {"prefetchw", false, true, {"base"}, {}},
        {"monitor", false, true, {"base"}, {}},
        {"waitpkg", false, true, {"base"}, {}},
        {"invpcid", false, true, {"base"}, {}},
        {"cldemote", false, true, {"base"}, {}},
        {"movdiri", false, true, {"base"}, {}},
        {"movdir64b", false, true, {"base"}, {}},
        {"enqcmd", false, true, {"base"}, {}},
        {"wbnoinvd", false, true, {"base"}, {}},
        {"avx512f", false, true, {"avx2", "fma", "f16c"}, {}},
        {"avx512dq", false, true, {"avx512f"}, {}},
        {"avx512cd", false, true, {"avx512f"}, {}},
        {"avx512bw", false, true, {"avx512f"}, {}},
        {"avx512vl", false, true, {"avx512f"}, {}},
        {"avx512vnni", false, true, {"avx512f"}, {}},
        {"avx512vbmi", false, true, {"avx512bw"}, {}},
        {"avx512vbmi2", false, true, {"avx512bw"}, {}},
        {"avx512bitalg", false, true, {"avx512bw"}, {}},
        {"avx512vpopcntdq", false, true, {"avx512f"}, {}},
        {"avx512pf", false, true, {"avx512f"}, {}},
        {"avx5124fmaps", false, true, {"avx512f"}, {}},
        {"avx5124vnniw", false, true, {"avx512f"}, {}},
        {"avx512fp16", false, true, {"avx512f"}, {}},
        {"avx512ifma", false, true, {"avx512f"}, {}},
        {"avx512bf16", false, true, {"avx512f"}, {}},
        {"avx10.1", false, true, {"base"}, {}},
        {"avx10.2", false, true, {"avx10.1"}, {}},
        {"apx-f", false, true, {"base"}, {}},
        {"vmx", false, true, {"base"}, {}},
        {"shstk", false, true, {"base"}, {}},
        {"usermsr", false, true, {"base"}, {}},
        {"msr-imm", false, true, {"base"}, {}},
        {"movrs", false, true, {"base"}, {}},
        {"raoint", false, true, {"base"}, {}},
        {"cmpccxadd", false, true, {"base"}, {}},
        {"amx-tile", false, true, {"base"}, {}},
        {"amx-movrs", false, true, {"amx-tile"}, {}},
    },
};

constexpr std::string_view selected_mnemonics[] = {
    "imulw",
    "imull",
    "imulq",
    "mull",
    "mulq",
    "divl",
    "divq",
    "idivl",
    "idivq",
    "leaq",
    "shlxl",
    "shlxq",
    "sarxl",
    "sarxq",
    "shrxl",
    "shrxq",
    "rorxl",
    "rorxq",
    "lzcntl",
    "lzcntq",
    "tzcntl",
    "tzcntq",
    "popcntl",
    "popcntq",
    "bsrl",
    "bsrq",
    "bsfl",
    "bsfq",
    "cmovnel",
    "cmovneq",
    "xorl",
    "andl",
    "bswapl",
    "bswapq",
    "rolb",
    "rolw",
    "roll",
    "rolq",
    "rorb",
    "rorw",
    "rorl",
    "rorq",
    "negl",
    "negq",
    "addl",
    "addq",
    "subl",
    "subq",
    "shll",
    "shlq",
    "leal",
    "movd",
    "andps",
    "andnps",
    "orps",
    "andpd",
    "andnpd",
    "orpd",
    "blendvps",
    "blendvpd",
    "vblendvps",
    "vblendvpd",
    "paddd",
    "paddq",
    "pand",
    "pcmpgtd",
    "psllw",
    "psrlw",
    "pcmpeqb",
    "pandn",
    "por",
    "pxor",
    "pslld",
    "psllq",
    "psrlq",
    "psllvd",
    "pmullw", "pmulhw",
    "pmulld",
    "pmuludq",
    "vpmullq",
    "addps",
    "mulps",
    "divps",
    "cmpps",
    "movdqa",
    "pshufb",
    "vmaskmovps",
    "vmaskmovpd",
    "pshufd",
    "punpckldq",
    "movl",
    "movq",
    "movabsq",
    "movzbl",
    "movsd",
    "testb",
    "andq",
    "xorq",
    "xorpd",
    "btl",
    "btq",
    "shrl",
    "shrq",
    "sarl",
    "sarq",
    "vpmovsxbw", "vpmovzxbw", "vpmovsxbd", "vpmovzxbd", "vpmovsxdq", "vpmovzxdq",
    "vpmovsxwd", "vpmovzxwd", "punpcklwd", "punpckhwd", "psrad", "psrld",
    "cmpl",
    "cmpq",
    "setae",
    "setge",
    "sbbq",
    "movslq",
    "shufps", "vshufps", "punpcklqdq", "cvtdq2ps",
    "punpcklbw", "psraw", "pslldq", "psrldq", "paddw", "psubw", "pshuflw",
    "pavgb", "pavgw", "paddusb", "paddusw", "pminsw", "pmaxsw", "pminub", "pmaxub", "psubb",
    "psadbw", "pmaddwd",
    "mulss",
#define SHARED_WORD(name, mnemonic, form)
#define NEW_WORD(name, mnemonic, form) mnemonic,
#include "target/x86_64/permutation_words.def"
#undef NEW_WORD
#undef SHARED_WORD
};
static_assert(std::size(selected_mnemonics) ==
              static_cast<unsigned>(x86_64::Instruction::Count));

const InstructionModel instruction_model = [] {
    InstructionModel model;
    model.fixed_operands = true;
    model.two_register_popcount = true;
    model.track_implicit_reads = true;
    model.arithmetic_flags = "flags";
    model.stack_pointer = {"rsp", "$::_add", "$::_sub", "$::_lea"};
    model.entry_resources = {"rsp", "memory"};
    model.ordered_register_class = "x87";
    for (const auto& view : x86_64::register_views())
        if (view.register_class == x86_64::RegisterClass::x87)
            model.ordered_registers.push_back(view.storage_name);
    for (const auto mnemonic : selected_mnemonics) {
        model.selected.push_back({mnemonic, {}});
    }
    model.costed_forms = {"movzbl.2", "movzwl.2", "movl.2", "movq.2"};
    return model;
}();

TargetInfo with_target_properties(TargetInfo info) {
    info.instruction_model = &instruction_model;
    info.places_naked_endpoints = true;
    info.elf_machine = x86_64::em_x86_64;
    info.linker = &x86_64::make_linker_target;
    info.integrated_assembler = &x86_64::assemble;
    info.max_source_integer_vector_lane_bits = 128;
    info.supports_manual_variadic_parameters = true;
    info.modular_shift_counts = true;
    info.supports_manual_tail_outputs = true;
    info.cost_model.register_pressure = register_pressure;
    info.cost_model.memory_access = memory_access_instructions;
    info.cost_model.floating_copy_access = [](const Subtarget&, unsigned bytes, unsigned) {
        return bytes == 4 || bytes == 8 ? 1U : 0U;
    };
    info.cost_model.base_displacement = [](std::uint64_t, std::int64_t bytes) {
        return std::in_range<std::int32_t>(bytes);
    };
    info.cost_model.indexed_displacement = [](std::uint64_t scale, std::int64_t bytes) {
        return std::has_single_bit(scale) && scale <= 8 && std::in_range<std::int32_t>(bytes);
    };
    info.cost_model.immediate_mask_test = [](unsigned bits, std::uint64_t mask) {
        return bits <= 32 || (bits == 64 && std::in_range<std::int32_t>(static_cast<std::int64_t>(mask)));
    };
    info.cost_model.immediate_store = [](unsigned bits, std::uint64_t value) {
        return bits <= 32 || (bits == 64 && std::in_range<std::int32_t>(static_cast<std::int64_t>(value)));
    };
    info.cost_model.carry_flag = true;
    info.cost_model.long_product = [](const Subtarget&) { return true; };
    info.cost_model.integer_spill_operand = true;
    info.cost_model.scalar_select_mask = true;
    info.cost_model.packed_mask_bits = [](const Subtarget& target, unsigned width) {
        return width == 128 || (width == 256 && target.has_feature("avx2")) ? 1U : 0U;
    };
    info.cost_model.floating_instructions = [](const Subtarget&, unsigned bits) {
        // The scheduling models price SSE arithmetic by its packed forms.
        using I = x86_64::Instruction;
        // Scalar and packed divider throughput in the Zen 3 scheduling model.
        const auto interval = bits == 32 ? 3U : 5U;
        return TargetCostModel::FloatingInstructions{I::Addps, I::Addps, I::Mulps, I::Divps, I::Movsd, interval, 64};
    };
    info.cost_model.indexed_double_literal_select = true;
    info.expand_wide_integer_vector_lanes = true;
    info.select_vector = [](const Subtarget&, unsigned bits, unsigned lanes, bool) {
        return x86_64::selected_vector_width(std::uint64_t{bits} * lanes);
    };
    info.narrow_before_vector_split = 16;
    info.software_float_expansion = [](const Subtarget&, bool native_output) {
        return native_output ? SoftwareFloatExpansion::Binary128 : SoftwareFloatExpansion::None;
    };
    info.reusable_native_fit_results = true;
    info.descriptor_tls = true;
    info.dwarf_dtprel = [](unsigned bytes, const std::string& symbol) {
        return "\t." + std::to_string(bytes) + "byte " + symbol + "@DTPOFF\n";
    };
    info.cost_model.select_memory_intrinsics = [](const CompilerOptions& options) {
        return options.optimize_for == OptimizationGoal::MinimumSize &&
            (options.emit == EmitKind::Assembly || options.emit == EmitKind::Object ||
             options.emit == EmitKind::Link);
    };
    return info;
}

int constant_store_pack_saving(const Subtarget&, const CompilerOptions& options,
                               const ConstantStorePackCostQuery& query) {
    if (!options.register_allocation || options.code_model == CodeModel::Medium ||
        options.code_model == CodeModel::Large || query.vector_bits > 256)
        return 0;
    if (query.vector_bits > 128 && resolved_text(options, "m.prefer-vector-width", "none") == "128")
        return 0;
    // MOVSS/MOVSD each takes a prefix, opcode and ModRM. A packed store
    // uses at most five bytes for the corresponding fields. The first
    // addressing suffix is common to both, and omitted from both prices.
    // Count either a zero idiom or a RIP-relative literal load, plus the
    // VZEROUPPER that a 256-bit value may require on exit.
    const int scalar = 4 * static_cast<int>(query.vector_bits / query.element_bits);
    const int packed = 5 + (query.all_zero ? 5 : 9) + (query.vector_bits == 256 ? 3 : 0);
    return scalar - packed;
}

TargetInfo target = with_target_properties({
    "x86-64",
    {{"x86_64", 64}, {"amd64", 64}},
    {ByteOrder::Little, 16, 16, 16,
     BitFieldOrder::LeastSignificantFirst, CodeAddressRepresentation::Flat,
     // SSE and the x87 unit produce a negative default NaN. SSE and the
     // binary128 sequences propagate the first NaN operand; the x87 unit
     // prefers a quiet one, then the larger significand.
     floating::NanEncoding{
         .negative_default = true,
         .propagation = {floating::NanPropagation::First,
                         floating::NanPropagation::First,
                         floating::NanPropagation::LargerSignificand,
                         floating::NanPropagation::First}}},
    target_registers(),
    {
        {"i8", 8, "x86-64", PatchAddressRepresentation::FlatUptr, false, true},
        {"u8", 8, "x86-64", PatchAddressRepresentation::FlatUptr, false, true},
        {"i16", 16, "x86-64", PatchAddressRepresentation::FlatUptr, false, true},
        {"u16", 16, "x86-64", PatchAddressRepresentation::FlatUptr, false, true},
        {"i32", 32, "x86-64", PatchAddressRepresentation::FlatUptr, false, true},
        {"u32", 32, "x86-64", PatchAddressRepresentation::FlatUptr, false, true},
        {"i64", 64, "x86-64", PatchAddressRepresentation::FlatUptr, true, true},
        {"u64", 64, "x86-64", PatchAddressRepresentation::FlatUptr, true, true},
        {"iptr", 64, "x86-64", PatchAddressRepresentation::FlatUptr, true, true},
        {"uptr", 64, "x86-64", PatchAddressRepresentation::FlatUptr, true, true},
    },
    {},
    {{8, {}}, {16, {}}, {32, {}}, {64, {}}, {128, {"cx16"}, true, 16, true}},
    {{128, {}, {}}, {256, "avx2", "avx"},
     {512, "avx512f", "avx512f"}},
    {
        {"m.arch", {}, OptionValueKind::Text, std::string("generic"), {},
         0, 0, OptionCategory::Target, false,
         OptionImplementation::Implemented,
         "instruction-compatible x86-64 CPU"},
        {"m.tune", {}, OptionValueKind::Text, std::string("generic"), {},
         0, 0, OptionCategory::Target, true,
         OptionImplementation::Implemented,
         "x86-64 scheduling and cost CPU"},
        {"m.risc-cisc-balance", {}, OptionValueKind::Unsigned,
         std::uint64_t{50}, {}, 0, 100, OptionCategory::Target, true,
         OptionImplementation::Implemented,
         "continuous MIR cost position: 0 is RISC-like, 100 is CISC-like"},
        {"m.cmodel", {}, OptionValueKind::Enumeration,
         std::string("small"), {"small", "kernel", "medium", "large"},
         0, 0, OptionCategory::Target, false,
         OptionImplementation::Implemented,
         "x86-64 code and data addressability model"},
        {"m.sse3", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable SSE3 instruction forms"},
        {"m.ssse3", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable Supplemental SSE3 instruction forms"},
        {"m.sse4.1", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable SSE4.1 instruction forms"},
        {"m.sse4.2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable SSE4.2 instruction forms"},
        {"m.popcnt", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable population-count instructions"},
        {"m.aes", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AES instructions"},
        {"m.pclmul", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable carry-less multiplication instructions"},
        {"m.avx", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX register and instruction forms"},
        {"m.f16c", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable half-precision conversion instructions"},
        {"m.fma", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable fused multiply-add selection under contraction policy"},
        {"m.avx2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX2 integer-vector instruction forms"},
        {"m.bmi", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable BMI bit-manipulation instructions"},
        {"m.bmi2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable BMI2 flag-preserving shifts and bit manipulation"},
        {"m.lzcnt", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable leading-zero count instructions"},
        {"m.movbe", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable byte-swapping move instructions"},
        {"m.adx", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable dual-carry-chain integer instructions"},
        {"m.rdrnd", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable hardware random-number instructions"},
        {"m.rdseed", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable hardware seed-generation instructions"},
        {"m.sha", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable SHA-1 and SHA-256 instructions"},
        {"m.gfni", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable Galois-field arithmetic instructions"},
        {"m.vpclmulqdq", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable vector carry-less multiplication instructions"},
        {"m.vaes", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable vector AES instructions"},
        {"m.serialize", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable the SERIALIZE instruction"},
        {"m.cx16", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable 16-byte compare-and-exchange"},
        {"m.rdtscp", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable ordered time-stamp counter reads"},
        {"m.xsave", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable extended-state save/restore and XGETBV/XSETBV"},
        {"m.xsaveopt", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable optimized extended-state save"},
        {"m.xsavec", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable compacted extended-state save"},
        {"m.xsaves", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable supervisor extended-state save/restore"},
        {"m.fsgsbase", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable direct FS/GS base access"},
        {"m.rdpid", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable processor-ID reads"},
        {"m.pku", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable protection-key register access"},
        {"m.clflushopt", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable optimized cache-line flush"},
        {"m.clwb", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable cache-line write-back"},
        {"m.prefetchw", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable write-intent prefetch"},
        {"m.monitor", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable MONITOR/MWAIT"},
        {"m.waitpkg", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable user-mode monitor/wait instructions"},
        {"m.invpcid", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable process-context invalidation"},
        {"m.cldemote", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable cache-line demotion"},
        {"m.movdiri", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable direct integer stores"},
        {"m.movdir64b", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable direct 64-byte stores"},
        {"m.enqcmd", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable enqueue-command instructions"},
        {"m.wbnoinvd", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable cache write-back without invalidation"},
        {"m.avx512f", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 Foundation register and instruction forms"},
        {"m.avx512dq", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 doubleword/quadword instruction forms"},
        {"m.avx512cd", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 conflict-detection instruction forms"},
        {"m.avx512bw", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 byte/word instruction forms"},
        {"m.avx512vl", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 128-/256-bit vector-length forms"},
        {"m.avx512vnni", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 neural-network instructions"},
        {"m.avx512vbmi", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 byte permutation instructions"},
        {"m.avx512vbmi2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable second-generation AVX-512 byte manipulation instructions"},
        {"m.avx512bitalg", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 bit-algorithm instructions"},
        {"m.avx512vpopcntdq", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 dword/qword population counts"},
        {"m.avx512pf", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 sparse prefetch assembly forms"},
        {"m.avx5124fmaps", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 four-register floating-point multiply-add assembly forms"},
        {"m.avx5124vnniw", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 four-register word dot product assembly forms"},
        {"m.avx512fp16", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 half-precision assembly forms"},
        {"m.avx512ifma", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 integer fused multiply-add assembly forms"},
        {"m.avx512bf16", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX-512 bfloat16 assembly forms"},
        {"m.avx10.1", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX10 version 1 assembly forms"},
        {"m.avx10.2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable AVX10 version 2 assembly forms"},
        {"m.apx-f", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable APX Foundation assembly forms"},
        {"m.vmx", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable virtual-machine extensions assembly forms"},
        {"m.shstk", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable shadow-stack writes assembly forms"},
        {"m.usermsr", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable user MSR access assembly forms"},
        {"m.msr-imm", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable immediate MSR access assembly forms"},
        {"m.movrs", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable read-shared loads assembly forms"},
        {"m.raoint", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable remote atomic integer operations assembly forms"},
        {"m.cmpccxadd", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable conditional compare and add assembly forms"},
        {"m.amx-tile", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable tile configuration and memory access assembly forms"},
        {"m.amx-movrs", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "enable read-shared tile loads assembly forms"},
        {"m.red-zone", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "allow eligible leaf frames to use the 128-byte x86-64 red zone"},
        {"m.prefer-vector-width", {}, OptionValueKind::Enumeration,
         std::string("none"), {"none", "128", "256", "512"}, 0, 0,
         OptionCategory::Target, true, OptionImplementation::Implemented,
         "preferred maximum width for internal vector operations"},
    },
    &subtargets,
    {.integer_constant_materialization = integer_constant_materialization_cost,
     .integer_operation = integer_operation_instructions,
     .bit_operation = x86_64::bit_operation_instructions,
     .integer_register_bits = integer_register_bits,
     .select = x86_64::select_instructions,
     .ordered_extremum_cost = [](unsigned bits) -> std::optional<unsigned> {
         if (bits == 32 || bits == 64) return 1U; // MINSS/MAXSS or MINSD/MAXSD
         return std::nullopt;
     },
     .vector_operation = x86_64::vector_operation_instructions,
     .lane_permutation = x86_64::lane_permutation,
     .polynomial_byte = polynomial_byte,
     .shifted_mask = x86_64::shifted_mask_instructions,
     .select_size_delta = &x86_64::select_size_delta,
     .constant_store_pack_saving = constant_store_pack_saving},
    {{0, 0, 0, 0, true, true, true, true, false, true, true}},
    {{64, 64, "integer", {0}, {1, 2, 4, 8}, {"rsp"}, 32, "base"}},
    {{"integer128", {}}, {"binary128_storage", {}}, {"binary128_arithmetic", {}},
     {"fixed_vectors", {}}, {"atomics", {}}, {"variadics", {}}, {"thread_local", {}}},
});

} // namespace

const TargetInfo& x86_64_target() {
    return target;
}

} // namespace cross
