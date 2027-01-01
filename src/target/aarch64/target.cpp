// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/target.hpp"

#include "common/options.hpp"
#include "target/aarch64/assembler.hpp"
#include "target/aarch64/costs.hpp"
#include "target/aarch64/permutation.hpp"
#include "target/aarch64/elf.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/linker.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <array>
#include <charconv>
#include <string>
#include <string_view>
#include <vector>

namespace cross {
namespace {

constexpr std::array<std::string_view, 31> x_names{
    "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10",
    "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x19", "x20",
    "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x29", "x30"};
constexpr std::array<std::string_view, 31> w_names{
    "w0", "w1", "w2", "w3", "w4", "w5", "w6", "w7", "w8", "w9", "w10",
    "w11", "w12", "w13", "w14", "w15", "w16", "w17", "w18", "w19", "w20",
    "w21", "w22", "w23", "w24", "w25", "w26", "w27", "w28", "w29", "w30"};

// The views of one SIMD and floating-point register, widest first.
template <char View>
constexpr std::array<std::string_view, 32> simd_names() {
    if constexpr (View == 'v') {
        return {"v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9",
                "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18",
                "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27",
                "v28", "v29", "v30", "v31"};
    } else if constexpr (View == 'q') {
        return {"q0", "q1", "q2", "q3", "q4", "q5", "q6", "q7", "q8", "q9",
                "q10", "q11", "q12", "q13", "q14", "q15", "q16", "q17", "q18",
                "q19", "q20", "q21", "q22", "q23", "q24", "q25", "q26", "q27",
                "q28", "q29", "q30", "q31"};
    } else if constexpr (View == 'd') {
        return {"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "d8", "d9",
                "d10", "d11", "d12", "d13", "d14", "d15", "d16", "d17", "d18",
                "d19", "d20", "d21", "d22", "d23", "d24", "d25", "d26", "d27",
                "d28", "d29", "d30", "d31"};
    } else if constexpr (View == 's') {
        return {"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9",
                "s10", "s11", "s12", "s13", "s14", "s15", "s16", "s17", "s18",
                "s19", "s20", "s21", "s22", "s23", "s24", "s25", "s26", "s27",
                "s28", "s29", "s30", "s31"};
    } else if constexpr (View == 'h') {
        return {"h0", "h1", "h2", "h3", "h4", "h5", "h6", "h7", "h8", "h9",
                "h10", "h11", "h12", "h13", "h14", "h15", "h16", "h17", "h18",
                "h19", "h20", "h21", "h22", "h23", "h24", "h25", "h26", "h27",
                "h28", "h29", "h30", "h31"};
    } else {
        return {"b0", "b1", "b2", "b3", "b4", "b5", "b6", "b7", "b8", "b9",
                "b10", "b11", "b12", "b13", "b14", "b15", "b16", "b17", "b18",
                "b19", "b20", "b21", "b22", "b23", "b24", "b25", "b26", "b27",
                "b28", "b29", "b30", "b31"};
    }
}

std::vector<RegisterEntry> target_registers() {
    using Mode = RegisterEntry::ScalarMode;
    std::vector<RegisterEntry> result;
    // x29 holds the frame record and x30 the return address, which no
    // managed binding takes; x18's role is the platform's.
    for (std::size_t index = 0; index < x_names.size(); ++index) {
        const bool managed = index < 29;
        result.push_back({x_names[index], x_names[index], 64, "integer",
                          "aarch64", true,
                          managed ? std::vector<Mode>{{64, false}}
                                  : std::vector<Mode>{},
                          index == 29, {{64, false}}});
        result.push_back({w_names[index], x_names[index], 32, "integer",
                          "aarch64", false,
                          managed ? std::vector<Mode>{{8, false}, {16, false},
                                                      {32, false}}
                                  : std::vector<Mode>{},
                          index == 29, {{32, false}}});
    }
    result.push_back({"sp", "sp", 64, "integer", "aarch64", true, {}, true,
                      {{64, false}}});
    result.back().instruction_writable = false;
    result.push_back({"wsp", "sp", 32, "integer", "aarch64", false, {}, true,
                      {{32, false}}});
    result.back().instruction_writable = false;
    // The zero register reads as zero and discards writes.
    result.push_back({"xzr", "xzr", 64, "integer", "aarch64", false, {},
                      false, {{64, false}}, false, false, true});
    result.push_back({"wzr", "xzr", 32, "integer", "aarch64", false, {},
                      false, {{32, false}}, false, false, true});

    const auto add_views = [&](const std::array<std::string_view, 32>& names,
                               unsigned bits, std::vector<Mode> modes,
                               bool vectors) {
        static constexpr auto storage = simd_names<'v'>();
        for (std::size_t index = 0; index < names.size(); ++index) {
            result.push_back({names[index], storage[index], bits, "simd", "fp",
                              false, modes, false, modes});
            result.back().instruction_vector_values = vectors;
        }
    };
    add_views(simd_names<'v'>(), 128, {}, true);
    add_views(simd_names<'q'>(), 128, {}, true);
    add_views(simd_names<'d'>(), 64, {{64, true}}, true);
    add_views(simd_names<'s'>(), 32, {{32, true}}, false);
    add_views(simd_names<'h'>(), 16, {}, false);
    add_views(simd_names<'b'>(), 8, {}, false);

    // The condition flags and the floating-point control and status
    // registers.
    result.push_back({"nzcv", "nzcv", 64, "special", "aarch64", false, {}});
    result.push_back({"fpcr", "fpcr", 64, "special", "fp", false, {}});
    result.push_back({"fpsr", "fpsr", 64, "special", "fp", false, {}});
    return result;
}

#define LIST(...) {__VA_ARGS__}
const SubtargetTable subtargets{
    "aarch64",
    {
#define X(name, spelling, description, prerequisites, implies, on, off) \
    {spelling, false, true, LIST prerequisites, {}, {}, LIST implies,     \
     LIST on, LIST off},
#include "target/aarch64/features.def"
#undef X
    },
    {
#define X(id, spelling, minimum, maximum) {spelling, minimum, maximum},
#include "target/aarch64/schedule.def"
#undef X
    },
};
#undef LIST

std::vector<OptionDefinition> target_options() {
    // Code generation selects only some instructions of the base A64, fp,
    // and simd sets, so every option is partial: it selects model entries
    // and the features that the assembler accepts instructions of.
    std::vector<OptionDefinition> result{
        {"m.cmodel", {}, OptionValueKind::Enumeration, std::string("small"), {"tiny", "small", "large"},
         0, 0, OptionCategory::Target, false, OptionImplementation::Implemented,
         "AArch64 symbol addressability model"},
        {"m.red-zone", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "permit leaf functions to use 128 bytes below sp"},
        {"m.stack-probe-interval", {}, OptionValueKind::Enumeration, std::string("4096"),
         {"4096", "16384", "65536"}, 0, 0, OptionCategory::Target, false, OptionImplementation::Implemented,
         "maximum space between stack probes in bytes"},
        {"m.strict-align", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Implemented,
         "split scalar accesses whose proven alignment is below their width"},
        {"m.arch", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0,
         OptionCategory::Target, false, OptionImplementation::Partial,
         "AArch64 CPU or architecture level, with +FEATURE and +noFEATURE "
         "modifiers"},
        {"m.tune", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0,
         OptionCategory::Target, true, OptionImplementation::Partial,
         "AArch64 scheduling and cost CPU"},
        {"m.risc-cisc-balance", {}, OptionValueKind::Unsigned,
         std::uint64_t{50}, {}, 0, 100, OptionCategory::Target, true,
         OptionImplementation::Partial,
         "continuous MIR cost position: 0 is RISC-like, 100 is CISC-like"},
    };
#define X(name, spelling, description, ...)                                  \
    result.push_back({"m." + std::string(spelling), {},                      \
                      OptionValueKind::Boolean, false, {}, 0, 0,             \
                      OptionCategory::Target, false,                         \
                      OptionImplementation::Partial, description});
#include "target/aarch64/features.def"
#undef X
    return result;
}

// The number that encodes a general or SIMD and floating-point register:
// 31 for sp, wsp, xzr, and wzr.
std::optional<unsigned> register_number(std::string_view name) {
    if (name == "sp" || name == "wsp" || name == "xzr" || name == "wzr") return 31;
    if (name.size() < 2 || std::string_view("xwvqdshb").find(name[0]) == std::string_view::npos) {
        return std::nullopt;
    }
    unsigned value{};
    const auto* end = name.data() + name.size();
    const auto parsed = std::from_chars(name.data() + 1, end, value);
    const unsigned limit = name[0] == 'x' || name[0] == 'w' ? 30 : 31;
    if (parsed.ec != std::errc{} || parsed.ptr != end || value > limit ||
        (name.size() > 2 && name[1] == '0')) {
        return std::nullopt;
    }
    return value;
}

const InstructionModel instruction_model{
    32, aarch64::operand_type, register_number, {}, {}, {},
    {
#define X(name, mnemonic, ...) SelectedInstruction{mnemonic, {__VA_ARGS__}},
#include "target/aarch64/instructions.def"
#undef X
    },
    {"sdiv/w", "sdiv/x", "udiv/w", "udiv/x", "tbl/q",
     "ld2/d", "ld3/d", "ld4/d", "st2/d", "st3/d", "st4/d",
     "ld2/q", "ld3/q", "ld4/q", "st2/q", "st3/q", "st4/q",
     "ld2/2d", "ld3/2d", "ld4/2d", "st2/2d", "st3/2d", "st4/2d",
     "ldp/d", "ldp/q", "stp/d", "stp/q",
     "fmul/acc", "smull/acc", "fmadd/acc", "fmov/in", "fmov/out", "fdiv/s", "fsqrt/s",
     "fdiv/2s", "fdiv/4s", "fdiv/2d", "add/v", "sub/v", "neg/v", "and/v", "bic/v", "eor/v", "orr/v", "orn/v",
     "mov/v", "clz/v", "uadalp/acc", "reduce/4", "reduce/8", "mul/d", "sqdmulh/d",
     "sqrdmulh/d", "mla/d", "mls/d", "mul/q", "smull/v", "umull/v", "smlal/acc", "mla/acc",
     "sshl/d", "ushl/d", "rev16/v", "rev32/v", "rbit/v", "dup/lane", "ins/gpr", "fmla/d",
     "fmls/d", "fmla/acc", "faddp/d", "scvtf/v", "ucvtf/v", "fcvtzs/v", "fcvtzu/v",
     "scvtf/4s", "ucvtf/4s", "fcvtzs/4s", "fcvtzu/4s", "frint/4s",
     "madd/w", "madd/x", "madd/w-acc", "madd/x-acc"},
};

TargetInfo make_target() {
    TargetInfo result;
    result.architecture = "aarch64";
    result.triple_prefixes = {{"aarch64-", 64}, {"arm64-", 64}};
    // AAPCS64: 16-byte alignment for 128-bit scalars, bit-fields from the
    // least significant bit in units of their declared type. With
    // FPCR.DN clear, an operation propagates its first signaling NaN
    // operand, otherwise its first NaN operand; the default NaN is
    // positive.
    result.data_layout = {
        ByteOrder::Little, 16, 16, 16, BitFieldOrder::LeastSignificantFirst,
        CodeAddressRepresentation::Flat,
        floating::NanEncoding{
            .propagation = {floating::NanPropagation::FirstSignaling,
                            floating::NanPropagation::FirstSignaling,
                            floating::NanPropagation::FirstSignaling,
                            floating::NanPropagation::FirstSignaling}}};
    result.data_layout.unnamed_bit_field_alignment = true;
    result.data_layout.vector_alignment_limit = 16;
    result.registers = target_registers();
    result.patch_value_materializers = {
        {"i8", 8, "base", PatchAddressRepresentation::FlatUptr, false, true},
        {"u8", 8, "base", PatchAddressRepresentation::FlatUptr, false, true},
        {"i16", 16, "base", PatchAddressRepresentation::FlatUptr, false, true},
        {"u16", 16, "base", PatchAddressRepresentation::FlatUptr, false, true},
        {"i32", 32, "base", PatchAddressRepresentation::FlatUptr, false, true},
        {"u32", 32, "base", PatchAddressRepresentation::FlatUptr, false, true},
        {"i64", 64, "base", PatchAddressRepresentation::FlatUptr, true, true},
        {"u64", 64, "base", PatchAddressRepresentation::FlatUptr, true, true},
        {"iptr", 64, "base", PatchAddressRepresentation::FlatUptr, true, true},
        {"uptr", 64, "base", PatchAddressRepresentation::FlatUptr, true, true},
    };
    result.options = target_options();
    result.subtargets = &subtargets;
    result.cost_model.register_pressure = [](const Subtarget&, const CompilerOptions&, const RegisterPressureQuery&) {
        RegisterPressureModel model;
        model.spills_around_loops = true;
        model.integer = {"integer", 64, 0, {}, 3};
        for (std::size_t i = 0; i < 29; ++i) if (i != 18) model.integer.registers.push_back(x_names[i]);
        const auto& vectors = simd_names<'v'>();
        model.floating = {"simd", 64, 128, {vectors.begin(), vectors.end()}};
        return model;
    };
    result.cost_model.integer_operation = &aarch64::integer_operation_instructions;
    result.cost_model.bit_operation = &aarch64::bit_operation_instructions;
    result.cost_model.shifted_mask = &aarch64::shifted_mask_instructions;
    result.cost_model.immediate_bit_set = [](unsigned bits, std::uint64_t) { return bits == 32 || bits == 64; };
    result.cost_model.integer_register_bits = &aarch64::integer_register_bits;
    result.cost_model.select = &aarch64::select_instructions;
    result.cost_model.packed_mask_bits = [](const Subtarget& target, unsigned width) {
        return width == 128 && target.has_feature("simd") ? 4U : 0U;
    };
    result.cost_model.floating_instructions = [](const Subtarget& target, unsigned bits) {
        using I = aarch64::Instruction;
        const auto divide = bits == 32 ? aarch64::form_cost(target, I::Fdiv, "fdiv/s") :
                                        InstructionCostId{I::Fdiv};
        return TargetCostModel::FloatingInstructions{I::Fadd, I::Fsub, I::Fmul, divide, I::Fmov,
                                                      target.instruction_cost(divide).issue};
    };
    result.cost_model.select_size_delta = &aarch64::select_size_delta;
    result.cost_model.cheaper_zero_branch = true;
    result.cost_model.bit_test_branch = aarch64::Instruction::Tbz;
    result.cost_model.conditional_branch = aarch64::Instruction::BEq;
    result.cost_model.multiply_add = aarch64::Instruction::Madd;
    result.cost_model.multiply_subtract = aarch64::Instruction::Msub;
    result.cost_model.vector_operation = &aarch64::vector_operation_instructions;
    result.cost_model.lane_permutation = &aarch64::lane_permutation;
    result.cost_model.interleaved_access = &aarch64::interleaved_access;
    result.cost_model.memory_access = &aarch64::memory_access_instructions;
    result.cost_model.word_pair_access = true;
    result.cost_model.floating_copy_access = [](const Subtarget& subtarget, unsigned bytes, unsigned) {
        return subtarget.has_feature("fp") && (bytes == 4 || bytes == 8) ? 1U : 0U;
    };
    result.cost_model.immediate_store = [](unsigned, std::uint64_t value) { return value == 0; };
    result.cost_model.indexed_address = &aarch64::indexed_address_cost;
    result.cost_model.address_writeback = &aarch64::address_writeback;
    result.cost_model.base_displacement = [](std::uint64_t access_bytes, std::int64_t bytes) {
        const auto positive_offset = static_cast<std::uint64_t>(bytes);
        return (bytes >= -256 && bytes <= 255) ||
            (access_bytes != 0 && bytes >= 0 && positive_offset % access_bytes == 0 &&
             positive_offset / access_bytes < 4096);
    };
    result.address_spaces = {{0, 0, 0, 0, true, true, true, true, false, true, true}};
    result.language_features = {{"integer128", {}}, {"variadics", {}}, {"atomics", {}},
                                {"fixed_vectors", {}}, {"thread_local", {}}};
    // The models give the instruction table, which Cross's assembler
    // encodes.
    result.instruction_model = &instruction_model;
    result.naked_lowering = NakedLowering::Constrained;
    result.places_naked_endpoints = true;
    // MIR splits 128-bit integers into 64-bit halves.
    result.select_vector = [](const Subtarget& cpu, unsigned, unsigned, bool) {
        return cpu.has_feature("simd");
    };
    result.selected_integer_bits = [](const Subtarget&) { return 64U; };
    result.cost_model.polynomial_byte =
        [](const Subtarget& subtarget, const CompilerOptions&, AbiId, unsigned bits,
           std::uint64_t feedback) -> std::optional<TargetCostModel::PolynomialByteInstruction> {
        if (bits != 32 || !subtarget.has_feature("crc")) return std::nullopt;
        const auto* name = feedback == 0xedb88320U ? "$::_crc32b" :
                           feedback == 0x82f63b78U ? "$::_crc32cb" : nullptr;
        if (!name) return std::nullopt;
        const auto& target = subtarget.target();
        const auto* form = find_instruction(target, name);
        if (!form || subtarget.form_conflict(*form)) return std::nullopt;
        const auto id = instruction_form_id(target, *form);
        return TargetCostModel::PolynomialByteInstruction{
            id, subtarget.latency(target.form_instructions[id.value]), 32};
    };
    result.lock_free_atomic_widths = {{8, {}}, {16, {}}, {32, {}}, {64, {}}, {128, {}, true, 16, true}};
    // Advanced SIMD: vectors in the d and q views.
    result.native_vector_widths = {{64, "simd", "simd"}, {128, "simd", "simd"}};
    result.max_source_integer_vector_lane_bits = 128;
    result.expand_wide_integer_vector_lanes = true;
    result.software_float_expansion = [](const Subtarget& subtarget, bool) {
        return subtarget.has_feature("fp") ? SoftwareFloatExpansion::Binary128
                                           : SoftwareFloatExpansion::Binary32_64_128;
    };
    result.reusable_native_fit_results = true;
    result.descriptor_tls = true;
    result.dwarf_dtprel = [](unsigned bytes, const std::string& symbol) {
        return "\t.reloc ., R_AARCH64_TLS_DTPREL64, " + symbol + "\n\t." + std::to_string(bytes) + "byte 0\n";
    };
    result.integrated_assembler = &aarch64::assemble;
    result.elf_machine = aarch64::em_aarch64;
    result.linker = &aarch64::make_linker_target;
    result.supports_manual_variadic_parameters = true;
    result.modular_shift_counts = true;
    result.supports_manual_tail_outputs = true;
    result.round_overaligned_locals = true;
    return result;
}

// Not const: loading the models installs their instruction table.
TargetInfo target = make_target();

} // namespace

const TargetInfo& aarch64_target() { return target; }

} // namespace cross
