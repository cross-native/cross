// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/target.hpp"

#include "common/options.hpp"
#include "target/powerpc/assembler.hpp"
#include "target/powerpc/elf.hpp"
#include "target/powerpc/costs.hpp"
#include "target/powerpc/instructions.hpp"
#include "target/powerpc/linker.hpp"
#include "target/powerpc/machine.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <charconv>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace cross {
namespace {

// Register names live as long as the target.
std::string_view name_of(char prefix, unsigned number, std::string_view rest = {}) {
    static std::deque<std::string> names;
    return names.emplace_back(prefix + std::string(rest) + std::to_string(number));
}

std::vector<RegisterEntry> target_registers() {
    using Mode = RegisterEntry::ScalarMode;
    std::vector<RegisterEntry> result;
    for (unsigned index = 0; index < 32; ++index) {
        const auto name = name_of('r', index);
        // r1 is the stack pointer. r0 reads as zero in an address.
        const bool managed = index != 1;
        result.push_back({name, name, 32, "integer", "powerpc", index != 0,
                          managed ? std::vector<Mode>{{8, false}, {16, false}, {32, false}} : std::vector<Mode>{},
                          !managed, {{32, false}}});
    }
    // A floating-point register holds a double or a single, or with paired
    // singles a second single beside the first.
    for (unsigned index = 0; index < 32; ++index) {
        const auto storage = name_of('p', index, "s");
        result.push_back({name_of('f', index), storage, 64, "floating", "hard-float", false, {{32, true}, {64, true}},
                          false, {{32, true}, {64, true}}});
        result.push_back({storage, storage, 96, "floating", "paired", false, {}});
        result.back().instruction_vector_values = true;
    }
    for (unsigned index = 0; index < 8; ++index) {
        const auto gqr = name_of('g', index, "qr");
        result.push_back({gqr, gqr, 32, "special", "paired", false, {}});
        const auto name = name_of('c', index, "r");
        result.push_back({name, name, 4, "condition", "powerpc", false, {}});
        for (const auto bit : {"lt", "gt", "eq", "so"}) {
            static std::deque<std::string> names;
            result.push_back({names.emplace_back(std::string(name) + bit), name, 1, "condition", "powerpc", false, {}});
        }
    }
    // The carry of XER is apart from its other bits, which only the
    // overflow forms and the string instructions use.
    for (const auto name : {"lr", "ctr", "xer", "ca"})
        result.push_back({name, name, 32, "special", "powerpc", false, {}});
    result.push_back({"fpscr", "fpscr", 32, "special", "hard-float", false, {}});
    return result;
}

#define LIST(...) {__VA_ARGS__}
const SubtargetTable subtargets{
    "powerpc",
    {
#define X(name, spelling, description, prerequisites) {spelling, false, true, LIST prerequisites, {}},
#include "target/powerpc/features.def"
#undef X
        {"dcbst-before-stwcx", false, false, {}, {}},
    },
    {
#define X(id, name, minimum, maximum) {name, minimum, maximum},
#include "target/powerpc/schedule.def"
#undef X
    },
};
#undef LIST

std::vector<OptionDefinition> target_options() {
    std::vector<OptionDefinition> result{
        {"m.arch", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0, OptionCategory::Target, false,
         OptionImplementation::Partial, "PowerPC CPU"},
        {"m.tune", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0, OptionCategory::Target, true,
         OptionImplementation::Partial, "PowerPC scheduling and cost CPU"},
        {"m.risc-cisc-balance", {}, OptionValueKind::Unsigned, std::uint64_t{50}, {}, 0, 100,
         OptionCategory::Target, true, OptionImplementation::Partial,
         "continuous MIR cost position: 0 is RISC-like, 100 is CISC-like"},
    };
#define X(name, spelling, description, prerequisites)                                              \
    result.push_back({"m." + std::string(spelling), {}, OptionValueKind::Boolean, false, {}, 0, 0, \
                      OptionCategory::Target, false, OptionImplementation::Partial, description});
#include "target/powerpc/features.def"
#undef X
    return result;
}

// The number in an instruction field of rN, fN, psN, and crN.
std::optional<unsigned> register_number(std::string_view name) {
    const auto digits = name.find_first_of("0123456789");
    if (digits == std::string_view::npos) return std::nullopt;
    const auto kind = name.substr(0, digits);
    unsigned value{};
    const auto* end = name.data() + name.size();
    const auto parsed = std::from_chars(name.data() + digits, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
    const bool numbered = kind == "r" || kind == "f" || kind == "ps";
    return (numbered && value < 32) || (kind == "cr" && value < 8) ? std::optional{value} : std::nullopt;
}

const InstructionModel instruction_model{32, powerpc::operand_type, register_number, {}, {}, {}, {}};

TargetInfo make_target() {
    TargetInfo result;
    result.architecture = "powerpc";
    result.triple_prefixes = {{"powerpc-", 32}};
    // A floating-point operation on NaNs returns its first NaN operand,
    // quieted; the default NaN is positive.
    using floating::NanPropagation;
    result.data_layout = {
        ByteOrder::Big, 8, 16, 8, BitFieldOrder::MostSignificantFirst, CodeAddressRepresentation::Flat,
        floating::NanEncoding{.propagation = {NanPropagation::First, NanPropagation::First, NanPropagation::First,
                                              NanPropagation::First}}};
    result.registers = target_registers();
    result.options = target_options();
    result.subtargets = &subtargets;
    result.address_spaces = {{0, 0, 0, 0, true, true, true, true, false, true, true}};
    result.instruction_model = &instruction_model;
    result.naked_lowering = NakedLowering::Constrained;
    result.places_naked_endpoints = true;
    result.supports_manual_variadic_parameters = true;
    result.software_float_expansion = [](const Subtarget& cpu, bool native) {
        return native && !cpu.has_feature("hard-float") ? SoftwareFloatExpansion::Binary32_64_128
                                                       : SoftwareFloatExpansion::None;
    };
    result.saves_f32_as_f64 = true;
    result.supports_manual_tail_outputs = true;
    result.language_features = {{"fixed_vectors", {}}, {"variadics", {}}, {"atomics", {}}, {"thread_local", {}}};
    result.lock_free_atomic_widths = {{8, {}}, {16, {}}, {32, {}}};
    // r13 and r2 hold _SDA_BASE_ and _SDA2_BASE_.
    result.data_base_registers = {"r13", "r2"};
    result.select_vector = [](const Subtarget& cpu, unsigned bits, unsigned lanes, bool floating) {
        return floating && bits == 32 && lanes % 2 == 0 && !cpu.vector_widths().empty() &&
               cpu.has_feature("paired");
    };
    result.selected_integer_bits = [](const Subtarget&) { return 32U; };
    result.native_vector_widths = {{64, {}, "paired", 32, false}};
    result.native_vectors_available = [](const Subtarget& st) { return powerpc::float_gqr(st).has_value(); };
    result.cost_model.vector_operation = &powerpc::vector_operation;
    result.cost_model.lane_permutation = &powerpc::lane_permutation;
    result.cost_model.floating_instructions = [](const Subtarget& target, unsigned bits) {
        const auto cost = [&](std::string_view name) { return *find_instruction_cost(target.target(), name); };
        const auto divide = cost(bits == 32 ? "fdivs" : "fdiv");
        // The divider is not pipelined.
        return bits == 32 ? TargetCostModel::FloatingInstructions{cost("fadds"), cost("fsubs"), cost("fmuls"), divide,
                                                                  cost("fmr"), target.latency(divide)}
                          : TargetCostModel::FloatingInstructions{cost("fadd"), cost("fsub"), cost("fmul"), divide,
                                                                  cost("fmr"), target.latency(divide)};
    };
    result.cost_model.select = &powerpc::select;
    result.cost_model.memory_access = &powerpc::memory_access;
    result.cost_model.floating_copy_access = [](const Subtarget&, unsigned bytes, unsigned alignment) {
        return alignment >= 4 && (bytes == 4 || bytes == 8) ? 1U : 0U;
    };
    result.select_pair_arithmetic = true;
    result.cost_model.register_pressure = [](const Subtarget& cpu, const CompilerOptions&, const RegisterPressureQuery&) {
        // r1, r2 and r13 are pointers, and r0 cannot address memory.
        RegisterPressureModel model;
        model.spills_around_loops = true;
        model.integer = {"integer", 32, 0, {}, 2};
        model.floating = {"floating", 64, cpu.has_feature("paired") ? 64U : 0U, {}};
        for (const auto& reg : cpu.target().registers) {
            if (reg.register_class == "integer" && reg.name != "r0" && reg.name != "r1" && reg.name != "r2" && reg.name != "r13")
                model.integer.registers.push_back(reg.name);
            if (reg.name.starts_with("f") && reg.register_class == "floating" &&
                cpu.supports_registry_feature(reg.feature)) model.floating.registers.push_back(reg.name);
        }
        return model;
    };
    result.cost_model.integer_register_bits = [](const Subtarget&) { return 32U; };
    result.cost_model.integer_operation = &powerpc::integer_operation;
    result.cost_model.bit_operation = &powerpc::bit_operation;
    result.cost_model.shifted_mask = &powerpc::shifted_mask;
    result.cost_model.immediate_bit_set = [](unsigned bits, std::uint64_t) { return bits == 32; };
    result.cost_model.count_register = true;
    result.cost_model.base_displacement = [](std::uint64_t, std::int64_t n) { return n >= -32768 && n <= 32767; };
    result.cost_model.indexed_address = [](const Subtarget&, std::uint64_t scale, unsigned) {
        return scale == 1 ? 0U : 1U;
    };
    result.cost_model.address_writeback = [](const Subtarget&, const CompilerOptions& options, std::uint64_t bytes,
                                             std::int64_t offset, std::int64_t step) {
        return options.peephole2 && options.optimize_for == OptimizationGoal::Speed && bytes <= 8 &&
               step && step >= -32768 && step <= 32767 && offset >= step - 32768 && offset <= step + 32767;
    };
    result.dwarf_dtprel = [](unsigned, const std::string& symbol) {
        return "\t.long " + symbol + "@dtprel+32768\n";
    };
    result.integrated_assembler = &powerpc::assemble;
    result.elf_machine = powerpc::em_ppc;
    result.linker = &powerpc::make_linker_target;
    return result;
}

// Not const: loading the models installs their instruction table.
TargetInfo target = make_target();

} // namespace

const TargetInfo& powerpc_target() { return target; }

namespace powerpc {

std::optional<unsigned> float_gqr(const Subtarget& subtarget) {
    if (subtarget.has_feature("paired")) {
        for (unsigned i = 0; i < 8; ++i) {
            const auto value = subtarget.known_register("gqr" + std::to_string(i));
            if (value && !(*value & 0x00070007)) return i;
        }
    }
    return {};
}

std::optional<unsigned> integer_gqr(const Subtarget& subtarget, bool read, unsigned bits, bool sign, int scale) {
    if (!subtarget.has_feature("paired") || (bits != 8 && bits != 16) || scale < -32 || scale > 31) return {};
    const auto type = 4U + (bits == 16) + 2U * sign;
    const auto field = type | ((static_cast<unsigned>(scale) & 63U) << 8);
    for (unsigned i = 0; i < 8; ++i) {
        const auto value = subtarget.known_register("gqr" + std::to_string(i));
        if (value && ((*value >> (read ? 16 : 0)) & 0x3f07) == field) return i;
    }
    return {};
}

} // namespace powerpc

} // namespace cross
