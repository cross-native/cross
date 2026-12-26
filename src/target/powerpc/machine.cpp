// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/machine.hpp"

#include "backend/native/preservation.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace cross::powerpc {
namespace {

constexpr auto names = std::array<std::string_view, static_cast<std::size_t>(Opcode::Count)>{
    std::string_view{},
#define X(name, spelling) std::string_view{spelling},
#include "target/powerpc/machine_opcodes.def"
#undef X
};

} // namespace

native::RegisterFile allocation_register_file(const Subtarget& subtarget,
    const CompilerOptions& options, const AbiEntry& abi) {
    auto file = native::build_register_file(subtarget.target(), options, abi,
        [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (auto id = physical_register(name)) return machine::PhysicalRegisterId{*id};
            return std::nullopt;
        });
    // Only a paired-single CPU has a second lane to preserve.
    if (!subtarget.has_feature("paired"))
        for (unsigned i = 32; i < 64; ++i) file.units[i].bits = 64;
    native::RegisterClass gprs, fprs;
    native::DenseSet bases(file.units.size()), tails(file.units.size());
    bases.insert(2);
    bases.insert(13);
    // Leave the first argument and result registers free for ABI copies.
    for (unsigned i = 12; i >= 3; --i) {
        gprs.order.push_back({static_cast<std::uint16_t>(i)});
        tails.insert(i);
        bases.insert(i);
    }
    gprs.order.push_back({0});
    for (unsigned i = 31; i >= 14; --i) {
        gprs.order.push_back({static_cast<std::uint16_t>(i)});
        bases.insert(i);
    }
    for (unsigned i = 32; i < 64; ++i) fprs.order.push_back({static_cast<std::uint16_t>(i)});
    file.classes.push_back(std::move(gprs));
    file.classes.push_back(std::move(fprs));
    file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 1, 32, 0});
    file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 1, pair_bits, 1});
    file.copies_between_classes = false;
    file.subsets.push_back(std::move(tails));
    file.subsets.push_back(std::move(bases));
    return file;
}

Opcode decode_opcode(machine::TargetOpcodeId opcode) noexcept {
    if (opcode.value >= static_cast<std::uint32_t>(Opcode::Count)) return Opcode::None;
    return static_cast<Opcode>(opcode.value);
}

std::string_view opcode_name(machine::TargetOpcodeId opcode) noexcept {
    return names[static_cast<std::size_t>(decode_opcode(opcode))];
}


native::MachineNames machine_names() {
    return {opcode_name, [](machine::PhysicalRegisterId id, machine::IntegerMode) { return register_name(id.value); }};
}

std::optional<std::uint32_t> physical_register(std::string_view name) {
    if (name == "lr") return link_register;
    if (name == "ctr") return ctr;
    if (name == "ca") return ca;
    if (name == "xer") return 75;
    if (name == "fpscr") return 76;
    if (name.starts_with("cr") && name.size() >= 3 && name[2] >= '0' && name[2] <= '7')
        return flags + static_cast<unsigned>(name[2] - '0');
    const bool fp = name.starts_with('f') || name.starts_with("ps");
    if (!fp && !name.starts_with('r')) return {};
    unsigned number{};
    auto end = name.data() + name.size();
    auto parsed = std::from_chars(name.data() + (name.starts_with("ps") ? 2 : 1), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end || number >= 32) return {};
    return (fp ? 32U : 0U) + number;
}

std::string register_name(std::uint32_t unit) {
    if (unit < 32) return "%r" + std::to_string(unit);
    if (unit < 64) return "%f" + std::to_string(unit - 32);
    if (unit < 72) return "%cr" + std::to_string(unit - 64);
    constexpr std::array special{"lr", "ctr", "ca", "xer", "fpscr"};
    return special[unit - 72];
}

unsigned dwarf_register(std::uint32_t unit) {
    if (unit < 64) return unit;
    if (unit < 72) return unit + 4;
    return unit == link_register ? 65 : unit == ctr ? 66 : 76;
}

Opcode access(bool load, bool fp, unsigned bytes) {
    if (fp) return load ? (bytes == 4 ? Opcode::Lfs : Opcode::Lfd) : (bytes == 4 ? Opcode::Stfs : Opcode::Stfd);
    if (load) return bytes == 1 ? Opcode::Lbz : bytes == 2 ? Opcode::Lhz : Opcode::Lwz;
    return bytes == 1 ? Opcode::Stb : bytes == 2 ? Opcode::Sth : Opcode::Stw;
}

const native::TargetFacts& target_facts() {
    static const native::TargetFacts facts{
        .name = "PowerPC",
        .label_name = "ppc",
        .word_bits = 32,
        .vector_bits = 64,
        .stack_pointer = stack_pointer,
        .frame_pointer = frame_pointer,
        .link_register = link_register,
        .zero_register = std::nullopt,
        .branch_scratch = {11, 12},
        // Linker veneers take r11 and r12, and every saved return address passes
        // through r0.
        .call_scratch = {0, 11, 12, link_register, ctr, flags, ca},
        .allocation_scratch = {11, 12},
        .cell_registers = {"r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10"},
        .unit = physical_register,
        .floating = floating,
        .transports = [](std::uint32_t unit) { return unit < 64 && unit != stack_pointer; },
        .dwarf_register = dwarf_register,
        .needs_symbol_quotes = [](std::string_view s) { return s.find('@') != s.npos; },
        .data_directives = {".byte", ".short", ".long", ".quad"},
        .phi = Opcode::Phi,
        .stack_address = Opcode::StackAddress,
        .copy_loop = Opcode::RecordCopyLoop,
        .builtin = Opcode::Builtin,
        .patch_load = Opcode::PatchLoad,
        .read_stack_pointer = Opcode::ReadStackPointer,
        .stack_save = Opcode::StackSave,
        .stack_allocate = Opcode::StackAllocate,
        .stack_restore = Opcode::StackRestore,
        .jump = Opcode::B,
        .jump_register = Opcode::Bctr,
        .call = Opcode::Bl,
        .call_register = Opcode::Bctrl,
        .leave = Opcode::Blr,
        .label = Opcode::LocalLabel,
        .debug_anchor = Opcode::DebugAnchor,
        .debug_exit = Opcode::DebugExit,
        .emits_word = [](const machine::Instruction& i) {
            return !i.opcode.empty() && i.opcode != Opcode::LocalLabel && i.opcode != Opcode::ExitLabel &&
                   i.opcode != Opcode::DebugAnchor && i.opcode != Opcode::DebugExit;
        },
    };
    return facts;
}

} // namespace cross::powerpc
