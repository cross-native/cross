// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/machine.hpp"
#include "target/riscv/registers.hpp"

#include <algorithm>
#include <charconv>

namespace cross::riscv {

std::string_view mnemonic(machine::TargetOpcodeId op) noexcept {
    static constexpr std::string_view names[] = {
        "",
#define X(name, spelling) spelling,
#include "target/riscv/machine_opcodes.def"
#undef X
    };
    return op.value < std::size(names) ? names[op.value] : "";
}

std::string reg_name(unsigned id) {
    return std::string(id < 32 ? integer_names[id] : floating_names[id - 32]);
}

std::optional<unsigned> unit(std::string_view name) {
    if (const auto id = register_index(name); id >= 0) return id;
    if (const auto id = register_index(name, true); id >= 0) return id + 32;
    if (!name.starts_with("single")) return {};
    unsigned n{};
    const auto end = name.data() + name.size();
    const auto [last, error] = std::from_chars(name.data() + 6, end, n);
    if (error != std::errc{} || last != end || n >= 32) return {};
    return n + 32;
}

Opcode access(bool load, unsigned bytes, bool sign) {
    if (!load) return bytes == 1 ? Opcode::Sb : bytes == 2 ? Opcode::Sh : bytes == 4 ? Opcode::Sw : Opcode::Sd;
    if (bytes == 1) return sign ? Opcode::Lb : Opcode::Lbu;
    if (bytes == 2) return sign ? Opcode::Lh : Opcode::Lhu;
    if (bytes == 4) return sign ? Opcode::Lw : Opcode::Lwu;
    return Opcode::Ld;
}

native::RegisterFile registers(const Subtarget& cpu, const CompilerOptions& options, const AbiEntry& abi) {
    auto file = native::build_register_file(cpu.target(), options, abi,
        [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (auto id = unit(name)) return machine::PhysicalRegisterId{*id};
            return {};
        });
    file.copies_between_classes = false;
    const auto bits = static_cast<std::uint16_t>(cpu.target().selected_integer_bits(cpu));
    const unsigned limit = cpu.has_feature("e") ? 16 : 32;
    for (unsigned i = 0; i < 32; ++i) {
        file.units[i].bits = i < limit ? bits : 0;
        if (!cpu.has_feature("f")) file.units[32 + i].bits = 0;
        if (i < 5 || i >= limit) file.reserved.insert(i);
    }
    auto& gprs = file.classes.emplace_back();
    auto& tails = file.subsets.emplace_back(file.units.size());
    for (unsigned i : std::initializer_list<unsigned>{5,6,7,28,29,30,31,17,16,15,14,13,12,11,10,8,9,18,19,20,21,22,23,24,25,26,27}) {
        if (i >= limit) continue;
        gprs.order.push_back({static_cast<std::uint16_t>(i)});
        if (i < 8 || (i >= 10 && i <= 17) || i >= 28) tails.insert(i);
    }
    const bool compact = cpu.has_feature("zca") &&
        (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
    if (compact) std::stable_partition(gprs.order.begin(), gprs.order.end(), [](auto r) {
        return r.first >= 8 && r.first <= 15;
    });
    file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 1, bits, 0});
    if (cpu.has_feature("f")) {
        const std::uint16_t width = cpu.has_feature("d") ? 64 : 32;
        auto& fprs = file.classes.emplace_back();
        for (unsigned i = 32; i < 64; ++i) {
            file.units[i].bits = width;
            fprs.order.push_back({static_cast<std::uint16_t>(i)});
        }
        if (compact) std::stable_partition(fprs.order.begin(), fprs.order.end(), [](auto r) {
            return r.first >= 40 && r.first <= 47;
        });
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 32, width, 1});
    }
    return file;
}

static native::TargetFacts make_facts(unsigned bits, bool embedded) {
    return {
        .name = "RISC-V", .label_name = "rv", .word_bits = bits, .vector_bits = 64,
        .stack_alignment = embedded ? 4U : 16U,
        .stack_pointer = sp, .frame_pointer = fp, .link_register = ra, .zero_register = 0,
        .branch_scratch = {5, 6}, .call_scratch = {ra, 5, 6}, .allocation_scratch = {5, 6},
        .cell_registers = {"x10","x11","x12","x13","x14","x15"},
        .unit = unit,
        .floating = [](unsigned id) { return id >= 32; },
        .transports = [](unsigned id) { return id >= 5 && id < 64; },
        .dwarf_register = [](unsigned id) { return id; },
        .needs_symbol_quotes = [](std::string_view name) { return name.find('@') != name.npos; },
        .data_directives = {".byte", ".short", ".long", ".quad"},
        .phi = Opcode::Phi, .stack_address = Opcode::StackAddress, .copy_loop = Opcode::RecordCopyLoop,
        .builtin = Opcode::Builtin, .patch_load = Opcode::PatchLoad, .read_stack_pointer = Opcode::ReadStackPointer,
        .stack_save = Opcode::StackSave, .stack_allocate = Opcode::StackAllocate, .stack_restore = Opcode::StackRestore,
        .jump = Opcode::J, .jump_register = Opcode::Jr, .call = Opcode::Call, .call_register = Opcode::Jalr,
        .leave = Opcode::Ret, .label = Opcode::Label, .debug_anchor = Opcode::DebugAnchor,
        .debug_exit = Opcode::DebugExit,
        .emits_word = [](const machine::Instruction& i) {
            return !i.opcode.empty() && i.opcode != Opcode::Label && i.opcode != Opcode::DebugAnchor &&
                   i.opcode != Opcode::DebugExit;
        }
    };
}

const native::TargetFacts& facts(unsigned bits, bool embedded) {
    static const auto shared = make_facts(0, false), rv32 = make_facts(32, false),
                      rv64 = make_facts(64, false), rv32e = make_facts(32, true);
    return !bits ? shared : embedded ? rv32e : bits == 64 ? rv64 : rv32;
}

bool relative_tables(unsigned bits, const CompilerOptions& options) {
    const auto goal = options.optimize_for;
    return options.position_independent || (bits == 64 &&
        (goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize));
}

native::JumpTableCosts table_costs(unsigned bits, const CompilerOptions& options) {
    // A relative table adds its signed word to the table address.
    const bool relative = relative_tables(bits, options);
    return {{2,8}, {relative ? 10U : 9U, relative ? 32U : 28U}, {2,8}, {1,4}, {1,4},
            {5,16}, {2,8}, relative ? 4U : bits / 8, 4};
}

std::string table_label(const hir::Module& module, const machine::Function& f, std::size_t index) {
    return ".Lcross.rv." + hir::label_stem(module.function(f.source)) + ".table." + std::to_string(index);
}

} // namespace cross::riscv
