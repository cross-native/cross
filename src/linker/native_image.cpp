// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembler/elf_writer.hpp"
#include "linker/link.hpp"

#include <algorithm>
#include <bit>
#include <fstream>

namespace cross::linker {
namespace {

using assembler::ByteWriter;
using Format = script::Image::Format;

struct Section {
    const OutputSection* output;
    std::string name;
    std::uint64_t file_offset{};
    std::uint64_t file_size{};
};

struct Header {
    std::uint64_t entry{};
    std::optional<std::uint64_t> base;
    std::optional<std::uint64_t> flags;
    std::uint64_t subsystem{3}; // Windows console.
    bool arm{};
};

std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

void fixed_name(ByteWriter& out, std::string_view name, std::size_t size) {
    for (const auto byte : name) out.u8(static_cast<unsigned char>(byte));
    out.data().resize(out.size() + size - name.size());
}

bool executable(const OutputSection& section) {
    return (section.flags & elf::shf_execinstr) != 0;
}

bool writable(const OutputSection& section) {
    return (section.flags & elf::shf_write) != 0;
}

bool check_layout(const std::vector<Section>& sections, std::uint64_t page, std::uint64_t base,
                  const Header& header, const script::Image& image, Diagnostics& diagnostics) {
    auto end = base;
    bool entry = false;
    for (const auto& section : sections) {
        const auto& output = *section.output;
        if (output.address % std::max(page, output.alignment) || output.address < end ||
            output.size > UINT64_MAX - output.address ||
            output.address + output.size > UINT64_MAX - (page - 1)) {
            diagnostics.error(image.location, "misaligned, overlapping, or overflowing section '" + section.name + "'");
            return false;
        }
        end = align_up(output.address + output.size, page);
        entry |= executable(output) && header.entry >= output.address &&
                 header.entry - output.address < output.size;
    }
    if (!entry) diagnostics.error(image.location, "entry address is outside executable sections");
    return entry;
}

bool write_coff_image(ByteWriter& out, std::vector<Section>& sections, const Header& header,
                      const script::Image& image, Diagnostics& diagnostics) {
    constexpr std::uint64_t page = 0x1000;
    constexpr std::uint64_t sector = 0x200;
    constexpr std::uint64_t granularity = 0x10000;
    // Microsoft PE32+ and ordinary COFF share the file and section headers.
    constexpr unsigned dos_size = 0x80, optional_size = 0xf0, file_header = 20, section_header = 40;
    const bool pe = image.format == Format::Pe;
    if (sections.size() > (pe ? 96U : 32767U) || header.flags.value_or(0) > UINT16_MAX ||
        header.subsystem > UINT16_MAX) {
        diagnostics.error(image.location, "too many COFF sections or a header field exceeds 16 bits");
        return false;
    }
    const auto fail = [&](std::string_view message) {
        diagnostics.error(image.location, message);
        return false;
    };
    const auto header_size = file_header + section_header * sections.size() +
                             (pe ? dos_size + 4 + optional_size : 0);
    const auto first_data = pe ? align_up(header_size, sector) : header_size;
    const auto header_pages = align_up(first_data, page);
    std::uint64_t base = 0;
    if (pe) {
        const auto first = sections.front().output->address;
        base = header.base.value_or(first >= header_pages ? (first - header_pages) & ~(granularity - 1) : 0);
        if (base % granularity || base > UINT64_MAX - header_pages)
            return fail("PE base must be aligned to 64 KiB and leave room for headers");
        if (!check_layout(sections, page, base + header_pages, header, image, diagnostics)) return false;
    }
    auto file_end = first_data;
    auto mem_end = header_pages;
    std::uint64_t code = 0, initialized = 0, zero_fill = 0, first_code = 0;
    for (auto& section : sections) {
        const auto& output = *section.output;
        const auto address = pe ? output.address - base : 0;
        if (section.name.size() > 8) return fail("COFF section name exceeds eight bytes");
        if (output.size > UINT32_MAX || (pe && address > UINT32_MAX - output.size))
            return fail("section exceeds COFF address or size limits");
        if (!output.nobits()) {
            section.file_offset = file_end;
            section.file_size = pe ? align_up(output.size, sector) : output.size;
            file_end += section.file_size;
        }
        mem_end = std::max(mem_end, align_up(address + output.size, page));
        if (output.nobits()) zero_fill += output.size;
        else if (executable(output)) {
            if (code == 0) first_code = address;
            code += section.file_size;
        } else initialized += section.file_size;
    }
    if (std::max({file_end, mem_end, code, initialized, zero_fill}) > UINT32_MAX)
        return fail("image exceeds COFF size limits");

    if (pe) {
        out.u16(0x5a4d); // MZ
        out.data().resize(0x3c);
        out.u32(dos_size);
        out.data().resize(dos_size);
        out.u32(0x00004550); // PE\0\0
    }
    out.u16(header.arm ? 0xaa64 : 0x8664);
    out.u16(sections.size());
    out.u32(0); // Timestamp.
    out.u32(0); // COFF symbol table.
    out.u32(0);
    out.u16(pe ? optional_size : 0);
    // Executable, large-address aware, relocations stripped.
    out.u16(header.flags.value_or(pe ? 0x23 : 0));
    if (pe) {
        out.u16(0x20b); // PE32+.
        out.u16(0); // Linker version.
        out.u32(code);
        out.u32(initialized);
        out.u32(zero_fill);
        out.u32(header.entry - base);
        out.u32(first_code);
        out.u64(base);
        out.u32(page);
        out.u32(sector);
        out.u16(6); out.u16(0); // OS version.
        out.u32(0); // Image version.
        out.u16(6); out.u16(0); // Subsystem version.
        out.u32(0);
        out.u32(mem_end);
        out.u32(first_data);
        out.u32(0); // Optional file checksum.
        out.u16(header.subsystem);
        out.u16(0x0100); // NX compatible.
        out.u64(0x100000); out.u64(0x1000); // Stack reserve and commit.
        out.u64(0x100000); out.u64(0x1000); // Heap reserve and commit.
        out.u32(0);
        out.u32(16); // Number of empty data directories.
        out.data().resize(out.size() + 16 * 8);
    }
    for (const auto& section : sections) {
        const auto& output = *section.output;
        fixed_name(out, section.name, 8);
        out.u32(pe ? output.size : 0);
        out.u32(pe ? output.address - base : 0);
        out.u32(!pe && output.nobits() ? output.size : section.file_size);
        out.u32(section.file_offset);
        out.u32(0); // Relocations.
        out.u32(0); // Line numbers.
        out.u16(0);
        out.u16(0);
        auto characteristics = output.nobits() ? 0x80U : executable(output) ? 0x20U : 0x40U;
        characteristics |= 0x40000000U;
        if (executable(output)) characteristics |= 0x20000000U;
        if (writable(output)) characteristics |= 0x80000000U;
        if (!pe) characteristics |= (static_cast<unsigned>(std::min(13, std::countr_zero(output.alignment))) + 1U) << 20U;
        out.u32(characteristics);
    }
    out.data().resize(file_end);
    for (const auto& section : sections) {
        if (!section.output->nobits())
            std::ranges::copy(section.output->data, out.data().begin() + static_cast<std::ptrdiff_t>(section.file_offset));
    }
    return true;
}

bool write_macho_image(ByteWriter& out, std::vector<Section>& sections, const Header& header,
                       const script::Image& image, Diagnostics& diagnostics) {
    constexpr unsigned segment_size = 72, section_size = 80;
    const auto page = header.arm ? 0x4000U : 0x1000U;
    const auto thread_words = header.arm ? 68U : 42U;
    const auto thread_size = 16 + thread_words * 4;
    const auto commands = segment_size + sections.size() * (segment_size + section_size) + thread_size;
    const auto first_data = align_up(32 + commands, page);
    const auto first = sections.front().output->address;
    const auto base = header.base.value_or(first >= first_data ? first - first_data : 0);
    const auto fail = [&](std::string_view message) {
        diagnostics.error(image.location, message);
        return false;
    };
    if (base % page || base > UINT64_MAX - first_data || first_data > UINT32_MAX ||
        header.flags.value_or(0) > UINT32_MAX)
        return fail("invalid Mach-O header base, size, or flags");
    if (!check_layout(sections, page, base + first_data, header, image, diagnostics)) return false;
    auto file_end = first_data;
    for (auto& section : sections) {
        if (section.name.size() > 16) return fail("Mach-O section name exceeds sixteen bytes");
        if (section.output->nobits()) continue;
        const auto alignment = std::max<std::uint64_t>(page, section.output->alignment);
        if (alignment > UINT32_MAX || section.output->size > UINT32_MAX - page)
            return fail("Mach-O section exceeds file size limits");
        section.file_offset = align_up(file_end, alignment);
        section.file_size = align_up(section.output->size, page);
        file_end = section.file_offset + section.file_size;
        if (file_end > UINT32_MAX) return fail("Mach-O section exceeds file size limits");
    }

    out.u32(0xfeedfacf); // MH_MAGIC_64.
    out.u32(header.arm ? 0x0100000c : 0x01000007);
    out.u32(header.arm ? 0 : 3); // All CPU subtypes.
    out.u32(2); // MH_EXECUTE.
    out.u32(sections.size() + 2);
    out.u32(commands);
    out.u32(header.flags.value_or(1)); // MH_NOUNDEFS.
    out.u32(0);
    const auto segment = [&](std::string_view name, std::uint64_t vm, std::uint64_t memory,
                             std::uint64_t offset, std::uint64_t size, unsigned permissions, bool has_section) {
        out.u32(0x19); // LC_SEGMENT_64.
        out.u32(segment_size + (has_section ? section_size : 0));
        fixed_name(out, name, 16);
        out.u64(vm);
        out.u64(memory);
        out.u64(offset);
        out.u64(size);
        out.u32(permissions);
        out.u32(permissions);
        out.u32(has_section ? 1 : 0);
        out.u32(0);
    };
    segment("__TEXT", base, first_data, 0, first_data, 5, false);
    for (std::size_t index = 0; index < sections.size(); ++index) {
        const auto& section = sections[index];
        const auto& output = *section.output;
        const auto name = "__SEG" + std::to_string(index);
        const auto permissions = 1U | (writable(output) ? 2U : 0U) | (executable(output) ? 4U : 0U);
        segment(name, output.address, align_up(output.size, page), section.file_offset,
                section.file_size, permissions, true);
        fixed_name(out, section.name, 16);
        fixed_name(out, name, 16);
        out.u64(output.address);
        out.u64(output.size);
        out.u32(section.file_offset);
        out.u32(static_cast<unsigned>(std::countr_zero(output.alignment)));
        out.u32(0); // Relocations.
        out.u32(0);
        out.u32(output.nobits() ? 1 : executable(output) ? 0x80000400U : 0);
        out.u32(0); out.u32(0); out.u32(0);
    }
    out.u32(5); // LC_UNIXTHREAD.
    out.u32(thread_size);
    out.u32(header.arm ? 6 : 4); // ARM_THREAD_STATE64 or x86_THREAD_STATE64.
    out.u32(thread_words);
    const auto thread_end = out.size() + thread_words * 4;
    out.data().resize(out.size() + (header.arm ? 32 : 16) * 8);
    out.u64(header.entry);
    out.data().resize(thread_end);
    out.data().resize(file_end);
    for (const auto& section : sections) {
        if (!section.output->nobits())
            std::ranges::copy(section.output->data, out.data().begin() + static_cast<std::ptrdiff_t>(section.file_offset));
    }
    return true;
}

} // namespace

bool Link::write_native_image(const std::filesystem::path& path, const script::Image& image) {
    if (!object_.elf64 || object_.big_endian || (object_.machine != 62 && object_.machine != 183) || options_.pie) {
        diagnostics_.error(image.location, "this format needs a static, little-endian x86-64 or AArch64 link");
        return false;
    }
    Header header;
    header.arm = object_.machine == 183;
    final_ = true;
    const auto value = [&](const script::ExpressionPtr& field) -> std::optional<std::uint64_t> {
        if (!field) return {};
        const auto result = evaluate(*field);
        return result ? std::optional{result->value} : std::nullopt;
    };
    header.base = value(image.base);
    header.flags = value(image.flags);
    if (const auto subsystem = value(image.subsystem)) header.subsystem = *subsystem;
    if (image.format != Format::Coff) {
        if (image.entry) {
            if (const auto entry = value(image.entry)) header.entry = *entry;
        } else header.entry = entry_address();
    }
    if (diagnostics_.errors()) return false;
    std::vector<Section> sections;
    for (const auto* output : emitted_sections(image.name)) {
        if (!output->size) continue;
        if (output->flags & elf::shf_tls) {
            diagnostics_.error(image.location, "this format does not support TLS");
            return false;
        }
        const auto suffix = output->name.substr(image.name.size() + 1);
        sections.push_back({output, (image.format == Format::MachO ? "__" : ".") + suffix});
    }
    if (sections.empty()) {
        diagnostics_.error(image.location, "this format requires at least one section");
        return false;
    }
    std::stable_sort(sections.begin(), sections.end(), [](const auto& a, const auto& b) {
        return a.output->address < b.output->address;
    });
    ByteWriter output(false);
    const bool ok = image.format == Format::MachO ?
        write_macho_image(output, sections, header, image, diagnostics_) :
        write_coff_image(output, sections, header, image, diagnostics_);
    if (!ok || (options_.fatal_warnings && diagnostics_.warnings())) return false;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(output.data().data()), static_cast<std::streamsize>(output.size()));
    file.close();
    if (file) {
        if (image.format != Format::Coff) {
            std::error_code error;
            std::filesystem::permissions(path, std::filesystem::perms::owner_exec,
                                         std::filesystem::perm_options::add, error);
        }
        return true;
    }
    diagnostics_.command_error("cannot write '" + path.string() + "'");
    return false;
}

} // namespace cross::linker
