// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"
#include "target/arm/instructions.hpp"
#include "backend/native/preservation.hpp"

#include <bit>

namespace cross::arm {

std::string_view mnemonic(machine::TargetOpcodeId id) noexcept {
    constexpr std::string_view names[] = {
        "",
#define X(key, text) text,
#include "target/arm/opcodes.def"
#undef X
    };
    return id.value < std::size(names) ? names[id.value] : "";
}

std::optional<std::uint32_t> unit(std::string_view text) {
    if (text == "apsr") return apsr;
    if (text == "fpscr") return fpscr;
    if (auto n = register_number(text)) return text[0] == 'r' ? *n : 16 + *n * (text[0] == 'q' ? 4U : text[0] == 'd' ? 2U : 1U);
    return {};
}

std::string name(machine::Register reg) {
    if (reg.id < 16) return "r" + std::to_string(reg.id);
    if (floating(reg.id)) return reg.mode.bits == 128 ? "q" + std::to_string((reg.id - 16) / 4) :
                                                    reg.mode.bits == 64 ? "d" + std::to_string((reg.id - 16) / 2)
                                                    : "s" + std::to_string(reg.id - 16);
    return reg.id == apsr ? "apsr" : "fpscr";
}

Op access(bool load, unsigned bytes, bool sign) {
    if (!load) return bytes == 1 ? Op::Strb : bytes == 2 ? Op::Strh : Op::Str;
    if (bytes == 1) return sign ? Op::Ldrsb : Op::Ldrb;
    if (bytes == 2) return sign ? Op::Ldrsh : Op::Ldrh;
    return Op::Ldr;
}

// A low temporary is needed for far frame references and transfers
// between the stack and high registers. Leave ABI endpoints available.
unsigned thumb_scratch(const Subtarget& cpu, const CompilerOptions& options) {
    for (unsigned r = 7; r >= 4; --r)
        if (!register_reserved(cpu.target(), options, cpu.abi_info(), name(hard(r)))) return r;
    return 7;
}

native::RegisterFile register_file(const Subtarget& cpu, const CompilerOptions& options, const AbiEntry& abi) {
    auto file = native::build_register_file(cpu.target(), options, abi,
        [](std::string_view text) -> std::optional<machine::PhysicalRegisterId> {
            if (auto id = unit(text)) return machine::PhysicalRegisterId{*id};
            return {};
        });
    const Encoding encoding(cpu);
    // The parallel-copy scratch search also sees physical units
    // outside the candidate lists. D16-D31 do not exist on D16.
    if (!cpu.has_feature("vfpv3"))
        for (unsigned i = 48; i < apsr; ++i) file.reserved.insert(i);
    if (!options.register_allocation || encoding.t16) file.reserved.insert(ip);
    if (encoding.t16) file.reserved.insert(thumb_scratch(cpu, options));
    native::RegisterClass core;
    for (unsigned id : {3U, 2U, 1U, 0U, ip, 4U, 5U, 6U, 7U, 8U, 9U, 10U, 11U, lr})
        if (!encoding.t16 || id < 8) core.order.push_back({static_cast<std::uint16_t>(id)});
    file.classes.push_back(std::move(core));
    file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 1, 32, 0});
    if (encoding.t16) {
        native::RegisterClass high;
        for (std::uint16_t r = 8; r <= ip; ++r) high.order.push_back({r});
        file.classes.push_back(std::move(high));
        file.transfers.push_back({0, 1, 32, 1, 1});
    }
    if (abi.interrupt_return != InterruptReturn::Ordinary) {
        // Call clobber lists cover the full VFP bank even on cores
        // without those registers. There is no incoming state there.
        const unsigned first = !encoding.vfp(cpu) ? 16 : cpu.has_feature("vfpv3") ? apsr : 48;
        for (unsigned id = first; id < apsr; ++id) file.units[id].bits = 0;
    }
    if (encoding.vfp(cpu)) {
        file.part_bits = 32;
        file.copies_between_classes = false;
        native::RegisterClass singles, doubles, quads;
        for (std::uint16_t id = 16; id < 48; ++id) {
            file.units[id].bits = 32;
            singles.order.push_back({id});
        }
        // The high D bank has no single-register names. Keep the same
        // allocation unit for it so every Q overlaps two consecutive Ds.
        const bool high = cpu.has_feature("vfpv3");
        const bool simd = cpu.has_feature("neon");
        for (std::uint16_t id = 48; high && id < apsr; ++id) {
            file.units[id].id = {id};
            file.units[id].bits = 32;
            file.units[id].register_class = "floating";
        }
        for (const auto* names : {&options.fixed_registers, &options.reserved_registers, &abi.reserved_registers})
            for (const auto& text : *names)
                if (auto first = unit(text); first && text.starts_with("q"))
                    for (unsigned i = 0; i < 4; ++i) file.reserved.insert(*first + i);
        for (unsigned start : {16U, 48U, 32U}) {
            if (start == 48 && !high) continue;
            for (unsigned i = start; i < (start == 48 ? apsr : start + 16); i += 2) {
                const auto id = static_cast<std::uint16_t>(i);
                doubles.order.push_back({id, 2});
                if (simd && !(id & 3)) quads.order.push_back({id, 4});
            }
        }
        file.classes.push_back(std::move(singles));
        file.classes.push_back(std::move(doubles));
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 32, 32, 1});
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 64, 64, 2});
        if (simd) {
            file.classes.push_back(std::move(quads));
            file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 128, 128, 3});
        }
    }
    native::DenseSet tails(file.units.size());
    for (unsigned i = 0; i <= ip; ++i) tails.insert(i);
    file.subsets.push_back(std::move(tails));
    return file;
}

const native::TargetFacts& facts() {
    static const native::TargetFacts result{
        .name = "ARM", .label_name = "arm", .word_bits = 32, .vector_bits = 64, .stack_alignment = 8,
        .stack_pointer = sp, .frame_pointer = fp, .link_register = lr, .zero_register = {},
        .branch_scratch = {ip, apsr}, .call_scratch = {ip, lr, apsr},
        .allocation_scratch = {ip, 3, apsr}, .completes_split_records = true,
        .cell_registers = {"r0", "r1", "r2", "r3"},
        .unit = unit, .floating = floating,
        .transports = [](std::uint32_t id) { return id < ip || floating(id); },
        .dwarf_register = [](std::uint32_t id) { return !floating(id) ? id : id < 48 ? 64 + id - 16 : 256 + (id - 16) / 2; },
        .needs_symbol_quotes = [](std::string_view s) { return unit(s).has_value() || s.find('@') != s.npos; },
        .data_directives = {".byte", ".short", ".long", ".quad"},
        .phi = Op::Phi, .stack_address = Op::StackAddress, .copy_loop = Op::CopyLoop, .builtin = Op::Builtin,
        .patch_load = Op::PatchLoad, .read_stack_pointer = Op::ReadSp, .stack_save = Op::StackSave,
        .stack_allocate = Op::Allocate, .stack_restore = Op::StackRestore,
        .jump = Op::B, .jump_register = Op::Bx, .call = Op::Bl, .call_register = Op::Blx, .leave = Op::Return,
        .label = Op::Label, .debug_anchor = Op::DebugAnchor, .debug_exit = Op::DebugExit,
        .emits_word = [](const machine::Instruction& i) {
            return !i.opcode.empty() && i.opcode != Op::Label && i.opcode != Op::DebugAnchor &&
                   i.opcode != Op::DebugExit;
        },
    };
    return result;
}

std::string table_name(const hir::Module& module, const machine::Function& f, std::size_t index) {
    return ".Lcross.arm." + hir::label_stem(module.function(f.source)) + ".jump.table." + std::to_string(index);
}

} // namespace cross::arm
