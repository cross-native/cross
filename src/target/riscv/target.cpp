// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/target.hpp"
#include "target/riscv/registers.hpp"
#include "target/riscv/elf.hpp"

#include "target/riscv/assembler.hpp"
#include "target/riscv/linker.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <charconv>
#include <deque>

namespace cross {
namespace {
const SubtargetTable extensions{
    "riscv",
    {
        {"i", false, true, {}, {"e"}}, {"e", false, true, {}, {"i"}},
        {"g", false, true, {"i","m","a","f","d","zicsr","zifencei"}, {}},
        {"m", false, true, {"zmmul"}, {}}, {"a", false, true, {"zaamo","zalrsc"}, {}},
        {"f", false, true, {"zicsr"}, {}}, {"d", false, true, {"f"}, {}},
        {"c", false, true, {"zca"}, {}}, {"b", false, true, {"zba","zbb","zbs"}, {}},
        {"zicntr", false, true, {"zicsr"}, {}}, {"zihpm", false, true, {"zicsr"}, {}},
        {"zfhmin", false, true, {"f"}, {}}, {"zfh", false, true, {"zfhmin"}, {}},
        {"zfa", false, true, {"f"}, {}}, {"zawrs", false, true, {"zalrsc"}, {}},
        {"zacas", false, true, {"zaamo"}, {}}, {"zabha", false, true, {"zaamo"}, {}},
        {"zcb", false, true, {"zca"}, {}}, {"zcf", false, true, {"zca","f"}, {}},
        {"zcd", false, true, {"zca","d"}, {"zcmp","zcmt"}},
        {"zcmp", false, true, {"zca"}, {"zcd"}}, {"zcmt", false, true, {"zca","zicsr"}, {"zcd"}},
        {"zcmop", false, true, {"zca"}, {}},
#define RV_FEATURE(name) {#name, false, true, {}, {}}
        {"rv32",false,false,{},{"rv64"}}, {"rv64",false,false,{},{"rv32"}},
        RV_FEATURE(zicsr), RV_FEATURE(zifencei), RV_FEATURE(zmmul), RV_FEATURE(zaamo),
        RV_FEATURE(zalrsc), RV_FEATURE(zba), RV_FEATURE(zbb), RV_FEATURE(zbc), RV_FEATURE(zbs),
        RV_FEATURE(zbkb), RV_FEATURE(zbkc), RV_FEATURE(zicond), RV_FEATURE(zicbom),
        RV_FEATURE(zicboz), RV_FEATURE(zicbop), RV_FEATURE(zimop), RV_FEATURE(zca),
        RV_FEATURE(zihintpause), RV_FEATURE(zihintntl), RV_FEATURE(ztso), RV_FEATURE(zkt),
        RV_FEATURE(ziccif), RV_FEATURE(ziccrse), RV_FEATURE(ziccamoa), RV_FEATURE(zicclsm),
        RV_FEATURE(za64rs), RV_FEATURE(zic64b), RV_FEATURE(v), RV_FEATURE(zvfhmin),
        RV_FEATURE(zvbb), RV_FEATURE(zvkt), RV_FEATURE(supm), RV_FEATURE(h),
        RV_FEATURE(svinval), RV_FEATURE(smstateen), RV_FEATURE(smrnmi), RV_FEATURE(smctr), RV_FEATURE(ssctr), RV_FEATURE(zvl128b),
#undef RV_FEATURE
    },
    {{"load", 1, 64, true}, {"mul", 1, 64, true}, {"div-min", 1, 128, true}, {"div-max", 1, 128, true},
     {"load-alu", 1, 64, true}, {"fadd-s", 1, 64, true}, {"fmul-s", 1, 64, true}, {"fma-s", 1, 64, true},
     {"fadd-d", 1, 64, true}, {"fmul-d", 1, 64, true}, {"fma-d", 1, 64, true}},
    {}, {{"x", "e", 32, "ilp32e"}, {"auto", "e", 32, "ilp32e"},
         {"auto", "d", 32, "ilp32d"}, {"auto", "d", 64, "lp64d"},
         {"auto", "f", 32, "ilp32f"}, {"auto", "f", 64, "lp64f"}}
};

std::optional<unsigned> reg_number(std::string_view name) {
    if (const auto id = riscv::register_index(name); id >= 0) return id;
    if (const auto id = riscv::register_index(name, true); id >= 0) return id;
    return {};
}

std::optional<OperandType> operand_type(std::string_view name) {
    if (name == "gpr" || name == "fpr" || name == "cgpr" || name == "cfpr") {
        const bool compact = name.front() == 'c';
        OperandType type{OperandKind::Register, name.ends_with("fpr") ? "floating" : "integer",
                         compact ? 8 : 0, compact ? 15 : 31};
        if (name == "gpr") {
            type.exposable = true;
            type.widths = {{32, "rv32"}, {64, "rv64"}};
        }
        return type;
    }
    if (name == "prefetch") return OperandType{OperandKind::Memory, "integer", 0, 31, 0, -64, 63};
    if (name == "sreg") return OperandType{OperandKind::Register, "integer", 0, 7};
    if (name == "sp4" || name == "sp8") return OperandType{OperandKind::Memory, "integer", 2, 2, 0, 0, 63};
    if (name == "cm1" || name == "cm2" || name == "cm4" || name == "cm8")
        return OperandType{OperandKind::Memory, "integer", 8, 15, 0, 0, name == "cm1" ? 3 : name == "cm2" ? 1 : 31};
    if (name == "mem") return OperandType{OperandKind::Memory, "integer", 0, 31, 0, -2048, 2047};
    if (name == "base") return OperandType{OperandKind::Memory, "integer", 0, 31};
    if (name == "rm") return OperandType{OperandKind::Immediate, {}, 0, 7};
    if (name == "csr" || name == "fence")
        return OperandType{OperandKind::Immediate, {}, 0, name == "csr" ? 4095 : 15, 0, 0, 0, 0, true};
    if (name == "fli") return OperandType{OperandKind::Immediate, {}, 0, 31};
    if (name == "rlist") return OperandType{OperandKind::Immediate, {}, 4, 15};
    if (name == "spimm") return OperandType{OperandKind::Immediate, {}, 0, 3};
    if (name.size() < 2 || std::string_view("usb").find(name[0]) == name.npos) return {};
    unsigned bits{};
    const auto end = name.data() + name.size();
    const auto [last, error] = std::from_chars(name.data() + 1, end, bits);
    if (error != std::errc{} || last != end || bits == 0 || bits > 32) return {};
    const auto limit = std::int64_t{1} << (bits - (name[0] != 'u'));
    return OperandType{name[0] == 'b' ? OperandKind::Label : OperandKind::Immediate,
                       {}, name[0] == 'u' ? 0 : -limit, limit - 1, 0, 0, 0, 0, name[0] != 'b'};
}

const InstructionModel instructions{32, operand_type, reg_number, {}, {}, {}, {}, {}, 16, {"x2", "$::_addi"}};

TargetInfo make_target() {
    TargetInfo t;
    t.architecture = "riscv";
    t.triple_prefixes = {{"riscv32-", 32}, {"riscv64-", 64}};
    t.data_layout = {ByteOrder::Little, 16, 16, 16, BitFieldOrder::LeastSignificantFirst, CodeAddressRepresentation::Flat, {}};
    t.options = {
        {"m.cmodel", {}, OptionValueKind::Enumeration, std::string("medlow"), {"medlow", "medany", "small", "medium"},
         0, 0, OptionCategory::Target, false, OptionImplementation::Implemented, "RISC-V address model"},
        {"m.arch", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0, OptionCategory::Target, false,
         OptionImplementation::Partial, "RISC-V ISA string or CPU"},
        {"m.tune", {}, OptionValueKind::Text, std::string("generic"), {}, 0, 0, OptionCategory::Target, true,
         OptionImplementation::Partial, "RISC-V scheduling and cost CPU"},
        {"m.risc-cisc-balance", {}, OptionValueKind::Unsigned, std::uint64_t{0}, {}, 0, 100,
         OptionCategory::Target, true, OptionImplementation::Partial, "continuous MIR cost position"}
    };
    for (const auto& feature : extensions.features) {
        if (!feature.selectable) continue;
        t.options.push_back({"m." + std::string(feature.name), {}, OptionValueKind::Boolean, false, {}, 0, 0,
            OptionCategory::Target, false, OptionImplementation::Partial, "RISC-V extension " + std::string(feature.name)});
    }
    static std::deque<std::string> names;
    for (const auto prefix : {"x", "f", "single"}) {
        const bool fp = *prefix != 'x';
        for (unsigned i = 0; i < 32; ++i) {
            const auto& name = names.emplace_back(prefix + std::to_string(i));
            const auto& storage = names.emplace_back((fp ? "f" : "x") + std::to_string(i));
            t.registers.push_back({name, storage, *prefix == 's' ? 32U : 64U,
                                   fp ? "floating" : "integer", fp ? "f" : "riscv", !fp, {}});
            if (!fp) {
                auto& reg = t.registers.back();
                if (i != 1) reg.hard_scalar_modes = {{8,false}, {16,false}, {32,false}, {64,false}};
                reg.compiler_owned = i >= 2 && i <= 4;
                reg.reads_zero = i == 0;
                reg.instruction_scalar_modes = {{32,false}, {64,false}};
            } else if (*prefix == 'f') {
                auto& reg = t.registers.back();
                reg.hard_scalar_modes = {{32,true}, {64,true}};
                reg.instruction_scalar_modes = reg.hard_scalar_modes;
            }
            if (*prefix == 's') continue;
            auto alias = t.registers.back();
            alias.name = fp ? riscv::floating_names[i] : riscv::integer_names[i];
            t.registers.push_back(alias);
            if (!fp && i == 8) {
                alias.name = "fp";
                t.registers.push_back(alias);
            }
        }
    }
    t.subtargets = &extensions;
    t.instruction_model = &instructions;
    t.address_spaces = {{0, 0, 0, 0, true, true, true, true, false, true, true}};
    t.elf_abi_tags = {{"single"}, {"double"}, {"embedded", 32}};
    t.data_base_registers = {"x3"};
    t.descriptor_tls = true;
    t.integrated_assembler = &riscv::assemble;
    t.linker = &riscv::make_linker_target;
    t.places_naked_endpoints = true;
    t.round_overaligned_locals = true;
    t.supports_manual_variadic_parameters = true;
    t.supports_manual_tail_outputs = true;
    t.select_vector = [](const Subtarget&, unsigned, unsigned, bool) { return false; };
    t.software_float_expansion = [](const Subtarget& cpu, bool native) {
        if (!native) return SoftwareFloatExpansion::None;
        if (cpu.has_feature("d")) return SoftwareFloatExpansion::Binary128;
        if (cpu.has_feature("f")) return SoftwareFloatExpansion::Binary64_128;
        return SoftwareFloatExpansion::Binary32_64_128;
    };
    t.selected_integer_bits = [](const Subtarget& cpu) { return cpu.abi_info().address_bits; };
    t.cost_model.integer_register_bits = t.selected_integer_bits;
    t.cost_model.register_pressure = [](const Subtarget& cpu, const CompilerOptions&, const RegisterPressureQuery&) {
        RegisterPressureModel model;
        model.spills_around_loops = true;
        model.integer = {"integer", cpu.selected_integer_bits(), 0, {}, 2};
        const unsigned count = cpu.has_feature("e") ? 16 : 32;
        for (unsigned i = 5; i < count; ++i) model.integer.registers.push_back(riscv::integer_names[i]);
        if (cpu.has_feature("f")) {
            model.floating = {"floating", cpu.has_feature("d") ? 64U : 32U, 0, {}};
            for (const auto name : riscv::floating_names) model.floating.registers.push_back(name);
        }
        return model;
    };
    t.cost_model.cheaper_zero_branch = true;
    t.cost_model.zero_test_branch = [](const Subtarget&) { return true; };
    t.cost_model.base_displacement = [](std::uint64_t, std::int64_t n) { return n >= -2048 && n < 2048; };
    t.cost_model.indexed_address = [](const Subtarget& cpu, std::uint64_t scale, unsigned) {
        return scale == 1 || (cpu.has_feature("zba") && (scale == 2 || scale == 4 || scale == 8)) ? 1U : 2U;
    };
    t.modular_shift_counts = true;
    t.language_features = {{"variadics", {}}, {"integer128", {}}, {"atomics", "m.a"}};
    t.lock_free_atomic_widths = {{8, {"a"}}, {16, {"a"}}, {32, {"a"}}, {64, {"a", "rv64"}}};
    t.cost_model.integer_operation = [](const Subtarget& cpu, CostedIntegerOperation op,
                                        const IntegerOperationCostQuery& q) -> std::vector<InstructionCostId> {
        using O = CostedIntegerOperation;
        if (q.bits > cpu.target().selected_integer_bits(cpu)) return {};
        std::string_view name;
        switch (op) {
        case O::Multiply: if (!cpu.has_feature("zmmul")) return {}; name = "mul"; break;
        case O::MultiplyHigh: if (!cpu.has_feature("zmmul")) return {}; name = q.is_signed ? "mulh" : "mulhu"; break;
        case O::Divide: if (!cpu.has_feature("m")) return {}; name = q.is_signed ? "div" : "divu"; break;
        case O::Add: name = "add"; break;
        case O::Subtract: case O::Negate: name = "sub"; break;
        case O::ShiftLeft: name = "sll"; break;
        case O::Load:
            name = q.bits <= 8 ? "lb" : q.bits <= 16 ? "lh" : q.bits <= 32 ? "lw" : "ld";
            break;
        case O::CompareLess: name = "slt"; break;
        default: return {};
        }
        if (const auto cost = find_instruction_cost(cpu.target(), name)) return {*cost};
        return {};
    };
    t.cost_model.select = [](const Subtarget& cpu, const SelectCostQuery& q) -> std::vector<InstructionCostId> {
        if (!cpu.has_feature("zicond") || q.floating || q.bits > cpu.selected_integer_bits()) return {};
        const auto zero = find_instruction_cost(cpu.target(), "czero.eqz");
        const auto combine = find_instruction_cost(cpu.target(), "or");
        if (!zero || !combine) return {};
        return {*zero, *combine};
    };
    t.elf_machine = riscv::em_riscv;
    return t;
}

TargetInfo target = make_target();
} // namespace

const TargetInfo& riscv_target() { return target; }
} // namespace cross
