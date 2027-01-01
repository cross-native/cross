// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembler/elf_writer.hpp"
#include "linker/link.hpp"

#include "common/code_address.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>

namespace cross::linker {
namespace {

constexpr std::uint16_t shn_abs = 0xfff1;
constexpr std::uint16_t et_exec = 2;
constexpr std::uint16_t et_dyn = 3;

class SectionContext final : public RelocationContext {
public:
    SectionContext(Link& link, const InputSection& section, bool record = false,
                   bool sorted = false, bool preview = false)
        : link_(link), section_(section), record_(record), sorted_(sorted), preview_(preview) {}

    [[nodiscard]] SymbolValue symbol(std::uint32_t index) const override {
        return link_.relocation_symbol(section_, index);
    }
    [[nodiscard]] std::uint64_t place(std::uint64_t offset) const override {
        return link_.mask(link_.address(section_) + offset);
    }
    [[nodiscard]] std::optional<std::uint64_t> image_base() const override {
        return link_.symbol_address("__ImageBase");
    }
    [[nodiscard]] std::optional<std::uint64_t> symbol_address(std::string_view name) const override {
        return link_.symbol_address(std::string(name));
    }
    [[nodiscard]] std::optional<std::uint64_t> tls_base() const override { return link_.tls_base(); }
    [[nodiscard]] std::uint64_t tls_alignment() const override { return link_.tls_alignment(); }
    [[nodiscard]] std::uint64_t tls_end() const override { return link_.tls_end(); }
    [[nodiscard]] bool position_independent() const override { return link_.position_independent(); }
    void relative(std::uint64_t offset, std::uint64_t value, std::string_view what) const override {
        if (!preview_) link_.add_relative(section_, offset, value, what);
    }
    void absolute(std::uint64_t offset, unsigned width, const SymbolValue& symbol,
                  std::uint64_t value) const override {
        if (!record_ || !section_.alloc() || symbol.absolute || symbol.undefined || symbol.removed) return;
        auto& fixup = section_.output->fixups.emplace_back();
        fixup.offset = section_.offset + offset;
        fixup.width = width;
        if (symbol.indirect) fixup.cell = symbol.value;
        if (!symbol.unplaced) fixup.target = width == 4 ? value & UINT32_MAX : value;
    }
    void retain(std::uint64_t offset, unsigned width, std::uint32_t relocation,
                const SymbolValue& symbol, std::uint64_t target,
                std::optional<std::uint64_t> partner) const override {
        if (!record_ || preview_ || !symbol.output || symbol.absolute || symbol.undefined || symbol.removed) return;
        if (partner) *partner += section_.offset;
        section_.output->fixups.push_back({section_.offset + offset, width, target, relocation, symbol.output, partner});
    }
    void pc_relative(std::uint64_t offset) const override {
        if (sorted_) error(offset, "PC-relative relocation in sorted section '" + section_.output->name + "'");
    }
    [[nodiscard]] std::uint64_t merged(const InputSection& section,
                                       std::uint64_t offset) const override {
        return link_.section_address(section, offset);
    }
    [[nodiscard]] const InputSection& section() const override { return section_; }
    [[nodiscard]] std::optional<std::uint64_t> tombstone() const override { return link_.tombstone(section_); }
    void error(std::uint64_t offset, std::string_view message) const override {
        if (preview_) return;
        link_.diagnostics().command_error(section_.location(offset) + ": " + std::string(message));
    }
    void warning(std::uint64_t offset, std::string_view message) const override {
        if (preview_) return;
        link_.diagnostics().warning({}, section_.location(offset) + ": " + std::string(message));
    }

private:
    Link& link_;
    const InputSection& section_;
    bool record_;
    bool sorted_;
    bool preview_;
};

// The name GNU ld gives the FILE symbol of an input without one.
std::string file_basename(const InputFile& file) {
    const auto& name = file.member.empty() ? file.path : file.member;
    const auto slash = name.find_last_of('/');
    return slash == std::string::npos ? name : name.substr(slash + 1);
}

std::string padded_hex(std::uint64_t value, int digits) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "0x%0*llx", digits, static_cast<unsigned long long>(value));
    return buffer;
}

std::string size_field(std::uint64_t value) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%#10llx", static_cast<unsigned long long>(value));
    return value == 0 ? std::string("       0x0") : std::string(buffer);
}

} // namespace

bool Link::contributes(const InputFile& file) const {
    // GNU ld writes the local symbols of a file that has a section in an
    // output section with contents, including one a target merged.
    return std::any_of(file.sections.begin(), file.sections.end(), [](const auto& section) {
        const auto* placed = section && section->combined ? section->combined : section.get();
        return placed && placed->included() && placed->output && placed->output->index != 0 &&
               !placed->output->nobits();
    });
}

std::unique_ptr<RelocationContext> Link::context(const InputSection& section) {
    return std::make_unique<SectionContext>(*this, section);
}

void Link::copy_contents(const Placement& placement) {
    auto& output = *placement.output;
    output.data.assign(output.size, 0);
    // Each gap repeats its fill pattern from the gap's start.
    final_ = true;
    for (const auto& gap : placement.padding) {
        if (!gap.fill) continue;
        const auto pattern = fill_pattern(*gap.fill);
        if (!pattern || pattern->empty()) continue;
        for (std::uint64_t index = 0; index < gap.size; ++index) {
            output.data[gap.offset + index] = (*pattern)[index % pattern->size()];
        }
    }
    for (const auto& item : placement.items) {
        for (const auto* section : item.sections) {
            if (section->nobits() || !section->included()) continue;
            std::copy(section->data.begin(), section->data.end(),
                      output.data.begin() + static_cast<std::ptrdiff_t>(section->offset));
        }
        if (item.item && !placement.generates) {
            if (const auto* data = std::get_if<script::Data>(item.item)) {
                for (unsigned index = 0; index < data->size; ++index) {
                    const unsigned shift = object_.big_endian ? (data->size - 1 - index) * 8 : index * 8;
                    output.data[item.offset + index] = static_cast<std::uint8_t>(item.value >> shift);
                }
            }
        }
    }
}

void Link::relocate_contents(const Placement& placement, bool preview) {
    auto& output = *placement.output;
    if (preview) output.fixups.clear();
    for (const auto* section : output.sections) {
        if (section->relocations.empty() || section->nobits()) continue;
        const SectionContext view(*this, *section, script_.images || scoped_,
                                  placement.statement && placement.statement->sort_key, preview);
        target_->relocate(view, std::span<std::uint8_t>(output.data).subspan(section->offset, section->size));
    }
}

bool Link::write_contents() {
    // COFF SECTION fields need the final one-based output section indices.
    if (input_machine_ == coff_amd64) {
        emitted_sections();
        // Defined formats number their nonempty sections per image.
        for (const auto& command : script_.commands) {
            const auto* image = std::get_if<script::Image>(&command);
            if (!image || !image->definition || image->end) continue;
            std::uint32_t index = 0;
            for (const auto& step : steps_) {
                auto* output = step.placement ? step.placement->output : nullptr;
                if (output && output->image == image->name) output->index = output->size ? ++index : 0;
            }
        }
    }
    relatives_.clear();
    for (auto& output : outputs_) output->fixups.clear();
    fill_iplt();
    target_->fill_sections(included_sections(), [this](const InputSection& section) {
        return std::make_unique<SectionContext>(*this, section, script_.images || scoped_);
    });
    for (const auto& step : steps_) {
        auto* placement = step.placement;
        if (!placement || !placement->output || !placement->emitted) continue;
        auto& output = *placement->output;
        if (output.nobits()) continue;
        copy_contents(*placement);
        if (output.name == ".eh_frame") patch_frame_pointers(output);
        relocate_contents(*placement, false);
    }
    if (diagnostics_.errors()) return false;
    for (const auto& step : steps_) {
        auto* placement = step.placement;
        if (!placement || !placement->statement || !placement->output || placement->output->nobits()) continue;
        active_format_ = placement->format;
        if (placement->generates && !generate_section(*placement)) return false;
        if (placement->statement->sort_key && !sort_entries(*placement)) return false;
        active_format_ = nullptr;
    }
    // The .eh_frame_hdr table reads the relocated FDEs.
    if (auto* frames = output_named(".eh_frame"); frames && frame_header_) write_frame_header(*frames);
    if (runtime_linkage()) write_runtime_sections();
    else if (dynamic_) write_dynamic_sections();
    return diagnostics_.errors() == 0;
}

std::uint64_t Link::entry_address() {
    const bool named = options_.entry || script_.entry;
    if (options_.shared && !named) return 0;
    const auto name = options_.entry.value_or(script_.entry.value_or(default_entry_symbol));
    if (const auto* target = find(name); target && target->defined()) {
        const auto address = target->section ? section_address(*target->section, target->value)
                                             : target->value;
        return target_->entry_address(address, target->other);
    }
    if (named && !name.empty()) {
        char* end = nullptr;
        const auto value = std::strtoull(name.c_str(), &end, 0);
        if (end && *end == '\0') return mask(value);
    }
    std::uint64_t fallback = 0;
    if (const auto* text = output_named(".text")) fallback = text->address;
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%llx", static_cast<unsigned long long>(fallback));
    diagnostics_.warning({}, "cannot find entry symbol " + name + "; defaulting to 0x" + buffer);
    return fallback;
}

bool Link::write_raw_image(const std::filesystem::path& path, std::optional<std::string_view> image) {
    std::vector<const OutputSection*> sections;
    for (const auto& step : steps_) {
        if (!step.placement || !step.placement->emitted) continue;
        const auto* output = step.placement->output;
        if (!output || output->nobits() || !output->size) continue;
        if (image && output->image != *image) continue;
        if (!image && !(step.placement->attributes & script::region_loaded)) continue;
        sections.push_back(output);
    }
    std::stable_sort(sections.begin(), sections.end(), [](const auto* a, const auto* b) {
        return a->load_address < b->load_address;
    });
    if (!image) {
        for (std::size_t i = 1; i < sections.size(); ++i) {
            const auto* before = sections[i - 1];
            if (sections[i]->load_address - before->load_address < before->size) {
                diagnostics_.command_error("overlapping load addresses for '" + before->name +
                                           "' and '" + sections[i]->name + "'");
                return false;
            }
        }
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) { diagnostics_.command_error("cannot write '" + path.string() + "'"); return false; }
    const auto base = sections.empty() ? 0 : sections.front()->load_address;
    for (const auto* section : sections) {
        // A seek past the end of the newly created file leaves a zero-filled gap.
        file.seekp(static_cast<std::streamoff>(section->load_address - base));
        file.write(reinterpret_cast<const char*>(section->data.data()),
                   static_cast<std::streamsize>(section->data.size()));
    }
    file.close();
    if (!file) { diagnostics_.command_error("cannot write '" + path.string() + "'"); return false; }
    return true;
}

std::vector<OutputSection*> Link::emitted_sections(std::optional<std::string_view> image) {
    std::vector<OutputSection*> emitted;
    for (const auto& output : outputs_) output->index = 0;
    for (const auto& step : steps_) {
        if (!step.placement || !step.placement->output || !step.placement->emitted) continue;
        auto* output = step.placement->output;
        if (image && output->image != *image) continue;
        output->index = static_cast<std::uint32_t>(emitted.size() + 1);
        emitted.push_back(output);
    }
    return emitted;
}

std::vector<Link::ExecutableSymbol> Link::executable_symbols(
    const std::vector<OutputSection*>& emitted, std::uint32_t& first_global,
    std::optional<std::string_view> image) {
    std::vector<ExecutableSymbol> result;
    const auto add_symbol = [&](std::string_view name, std::uint64_t value, std::uint64_t size,
                                std::uint8_t info, std::uint8_t other, std::uint16_t shndx) {
        result.push_back({std::string(name), value, size, static_cast<std::uint8_t>(info >> 4U),
                          static_cast<std::uint8_t>(info & 15U), other, shndx});
    };
    // An executable's TLS symbols hold offsets in the TLS segment.
    const auto tls = tls_base();
    const auto tls_value = [&](std::uint8_t type, std::uint64_t value) {
        return type == elf::stt_tls && tls ? mask(value - *tls) : value;
    };
    const auto info = [](std::uint8_t binding, std::uint8_t type) {
        return static_cast<std::uint8_t>((static_cast<unsigned>(binding) << 4U) | (type & 0xfU));
    };
    add_symbol("", 0, 0, 0, 0, 0);
    // GNU ld's order: a symbol for each output section, each file's
    // local symbols after a FILE symbol (its name when the file has
    // none), then the symbols the script makes local after an unnamed
    // FILE symbol, then the global symbols.
    for (const auto* output : emitted) {
        add_symbol("", output->address, 0, info(elf::stb_local, elf::stt_section), 0,
                   static_cast<std::uint16_t>(output->index));
    }
    bool file_symbols = false;
    for (const auto& file : files_) {
        if (file->just_symbols || !contributes(*file)) continue;
        bool named = false;
        for (std::size_t index = 1; index < file->symbols.size(); ++index) {
            const auto& entry = file->symbols[index];
            if (entry.binding != elf::stb_local || entry.type == elf::stt_section ||
                entry.name.empty()) {
                continue;
            }
            std::uint16_t shndx = shn_abs;
            std::uint64_t value = entry.value;
            if (entry.type != elf::stt_file && entry.shndx != shn_abs) {
                if (entry.shndx == 0 || entry.shndx >= file->sections.size()) continue;
                // A symbol of a section that .eh_frame editing excluded
                // stays at the section's place (GNU ld).
                const auto* section = file->sections[entry.shndx].get();
                if (section && section->replacement) section = section->replacement;
                if (!section || !section->output || section->output->index == 0) continue;
                // GNU ld drops assembler-local labels in mergeable data.
                if ((section->flags & elf::shf_merge) != 0 &&
                    (entry.name.starts_with(".L") || entry.name.starts_with("..") ||
                     entry.name.starts_with("_.L_") || target_->local_label(entry.name))) {
                    continue;
                }
                shndx = static_cast<std::uint16_t>(section->output->index);
                value = section_address(*section, entry.value);
            }
            if (entry.type == elf::stt_file) {
                named = true;
            } else if (!named) {
                add_symbol(file_basename(*file), 0, 0, info(elf::stb_local, elf::stt_file), 0, shn_abs);
                named = true;
            }
            file_symbols = true;
            add_symbol(entry.name, tls_value(entry.type, value), entry.size,
                       info(elf::stb_local, entry.type), entry.other, shndx);
        }
    }
    for (const auto& marker : target_->mapping_symbols()) {
        const auto* output = marker.section->output;
        if (!output || !output->index) continue;
        add_symbol(marker.name, section_address(*marker.section, marker.offset), 0,
                   info(elf::stb_local, elf::stt_notype), 0, static_cast<std::uint16_t>(output->index));
    }
    bool script_locals = false;
    for (const int pass : {0, 1}) {
        if (pass == 1) first_global = static_cast<std::uint32_t>(result.size());
        for (const auto& entry : symbols_) {
            // Undefined symbols that an object refers to stay, except
            // weak ones, which GNU ld drops from executables.
            if (!entry.defined() && !entry.forced_undefined && (!entry.referenced || !entry.file || entry.weak ||
                                     target_->implicit_symbol(entry.name) ||
                                     (options_.gc_sections && !live_references_.contains(&entry)))) {
                continue;
            }
            // Script HIDDEN symbols are local; object symbols keep their
            // binding and visibility, as in GNU ld.
            const bool local = entry.hidden;
            if (local != (pass == 0)) continue;
            std::uint16_t shndx = 0;
            std::uint64_t value = 0;
            if (entry.defined()) {
                // A symbol of an output section that was left out moves
                // to a nearby one (GNU ld).
                const auto home = [&](const OutputSection* output, std::uint64_t address) {
                    if (output && output->index == 0) output = nearby_section(*output, address);
                    return output && output->index != 0 ? static_cast<std::uint16_t>(output->index) : shn_abs;
                };
                if (entry.section) {
                    if (!entry.section->included() || !entry.section->output ||
                        (image && entry.section->output->image != *image)) continue;
                    value = section_address(*entry.section, entry.value);
                    shndx = home(entry.section->output, value);
                } else {
                    if (image && entry.output && entry.output->image != *image) continue;
                    value = entry.value;
                    shndx = entry.output ? home(entry.output, value) : shn_abs;
                }
            }
            if (local && !script_locals && file_symbols) {
                add_symbol("", 0, 0, info(elf::stb_local, elf::stt_file), 0, shn_abs);
            }
            script_locals = script_locals || local;
            const auto binding = local ? elf::stb_local
                                       : (entry.weak ? elf::stb_weak : elf::stb_global);
            // A symbol made local loses its visibility (GNU ld).
            const auto other = local ? static_cast<std::uint8_t>(entry.other & ~3U) : entry.other;
            add_symbol(entry.name, entry.defined() ? tls_value(entry.type, value) : value,
                       entry.size, info(binding, entry.type), other, shndx);
        }
    }
    return result;
}

bool Link::write_executable(const std::filesystem::path& path, const script::Image* image) {
    if (image && options_.pie) {
        diagnostics_.error(image->location, "named ELF output requires a static link");
        return false;
    }
    const auto selection = image ? std::optional<std::string_view>{image->name} : std::nullopt;
    using assembler::ElfSection;
    assembler::StringTable names;
    std::vector<ElfSection> sections;
    const auto emitted = emitted_sections(selection);
    for (auto* output : emitted) {
        ElfSection section;
        section.name = names.add(image && output->format_name ? *output->format_name : output->name);
        section.type = output->type;
        section.flags = output->flags;
        section.alignment = output->elf_alignment();
        section.entry_size = output->entry_size;
        // Initializer tables hold addresses (BFD's elf_fake_sections).
        if (section.type == elf::sht_init_array || section.type == elf::sht_fini_array ||
            section.type == elf::sht_preinit_array) {
            section.entry_size = object_.elf64 ? 8 : 4;
        }
        target_->finish_output_section(output->name, options_.format, section.type, section.flags,
                                       section.entry_size);
        if (auto index = target_->link_order_index(*output)) {
            section.flags |= elf::shf_link_order;
            section.link = index;
        }
        section.address = output->address;
        section.offset = output->offset;
        if (output->nobits()) {
            section.size = output->size;
        } else {
            section.data = (image || scoped_) ? output->data : std::move(output->data);
        }
        sections.push_back(std::move(section));
    }
    // A dynamic section names the section its entries refer to.
    const auto link_to = [&](const InputSection* from, const InputSection* to, std::uint32_t info) {
        if (!from || !to || !from->included() || !to->included() || !from->output || !to->output ||
            from->output->index == 0 || to->output->index == 0) {
            return;
        }
        auto& header = sections[from->output->index - 1];
        header.link = to->output->index;
        header.info = info;
    };
    link_to(dynamic_, dynamic_strings_, 0);
    link_to(sysv_hash_, dynamic_symbols_, 0);
    link_to(gnu_hash_, dynamic_symbols_, 0);
    link_to(dynamic_symbols_, dynamic_strings_, 1);
    link_to(dynamic_relocations_, dynamic_symbols_, 0);
    link_to(runtime_.versions, dynamic_symbols_, 0);
    link_to(runtime_.definitions, dynamic_strings_, runtime_.definition_count);
    link_to(runtime_.requirements, dynamic_strings_, runtime_.requirement_count);
    link_to(runtime_.relplt, dynamic_symbols_,
            runtime_.gotplt && runtime_.gotplt->output ? runtime_.gotplt->output->index : 0);

    if (const auto* rel = iplt_.relocations; rel && rel->output && rel->output->index) {
        const auto* got = iplt_.got;
        auto& header = sections[rel->output->index - 1];
        if (got && got->output) {
            header.flags |= elf::shf_info_link;
            header.info = got->output->index;
        }
        if (dynamic_symbols_ && dynamic_symbols_->output) header.link = dynamic_symbols_->output->index;
    }

    const bool wide = object_.elf64;
    assembler::ByteWriter symtab(object_.big_endian);
    assembler::StringTable strings;
    const auto add_symbol = [&](std::string_view name, std::uint64_t value, std::uint64_t size,
                                std::uint8_t info, std::uint8_t other, std::uint16_t shndx) {
        const auto offset = strings.add(name);
        if (wide) {
            symtab.u32(offset);
            symtab.u8(info);
            symtab.u8(other);
            symtab.u16(shndx);
            symtab.u64(value);
            symtab.u64(size);
        } else {
            symtab.u32(offset);
            symtab.u32(value);
            symtab.u32(size);
            symtab.u8(info);
            symtab.u8(other);
            symtab.u16(shndx);
        }
    };
    std::uint32_t first_global = 0;
    if (!options_.strip_all) {
        for (const auto& entry : executable_symbols(emitted, first_global, selection)) {
            const auto info = static_cast<std::uint8_t>((entry.binding << 4U) | entry.type);
            add_symbol(entry.name, entry.value, entry.size, info, entry.other, entry.section);
        }
        ElfSection table;
        table.name = names.add(".symtab");
        table.type = elf::sht_symtab;
        table.alignment = wide ? 8 : 4;
        table.entry_size = wide ? 24 : 16;
        table.link = static_cast<std::uint32_t>(sections.size() + 2);
        table.info = target_->sections_end_locals(options_.format)
                         ? static_cast<std::uint32_t>(emitted.size() + 1)
                         : first_global;
        table.data = std::move(symtab.data());
        sections.push_back(std::move(table));
        ElfSection string_table;
        string_table.name = names.add(".strtab");
        string_table.type = elf::sht_strtab;
        string_table.data = strings.data();
        sections.push_back(std::move(string_table));
    }
    ElfSection section_names;
    section_names.name = names.add(".shstrtab");
    section_names.type = elf::sht_strtab;
    sections.push_back(std::move(section_names));
    sections.back().data = names.data();

    assembler::ElfExecutable executable;
    executable.type = position_independent() ? et_dyn : et_exec;
    if (!iplt_.resolvers.empty()) executable.os_abi = 3; // ELFOSABI_GNU for STT_GNU_IFUNC
    const auto header_value = [&](const script::ExpressionPtr& field) -> std::optional<std::uint64_t> {
        if (!field) return {};
        const auto value = evaluate(*field);
        if (!value) return {};
        return value->value;
    };
    const auto entry = image ? header_value(image->entry) : std::nullopt;
    executable.entry = entry ? mask(*entry) : entry_address();
    const auto flags = image ? header_value(image->flags) : std::nullopt;
    if (flags && *flags > UINT32_MAX) {
        diagnostics_.error(image->flags->location, "ELF flags do not fit in 32 bits");
        return false;
    }
    for (const auto& segment : segments_) {
        if (image && segment.image != image->name) continue;
        assembler::ElfSegment header;
        header.type = segment.type;
        header.flags = segment.flags;
        header.offset = segment.offset;
        header.address = segment.address;
        header.physical_address = segment.physical_address;
        header.file_size = segment.file_size;
        header.memory_size = segment.memory_size;
        header.alignment = segment.alignment;
        executable.segments.push_back(header);
    }
    if (diagnostics_.errors() != 0) return false;
    if (options_.fatal_warnings && diagnostics_.warnings() != 0) return false;
    const auto bytes = assembler::write_elf(object_, flags ? static_cast<std::uint32_t>(*flags) : target_->output_flags(), sections,
                                            static_cast<std::uint32_t>(sections.size()), &executable);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file) {
        diagnostics_.command_error("cannot write '" + path.string() + "'");
        return false;
    }
    std::error_code code;
    std::filesystem::permissions(path,
                                 std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                                     std::filesystem::perms::others_exec,
                                 std::filesystem::perm_options::add, code);
    return true;
}

// GNU folds literal arithmetic while parsing the script, before addresses
// and names are known. Keep the other operations visible in the map.
static bool literal_expression(const script::Expression& expression) {
    using Kind = script::Expression::Kind;
    if (expression.kind == Kind::Number) return true;
    if (expression.kind != Kind::Unary && expression.kind != Kind::Binary &&
        expression.kind != Kind::Conditional) return false;
    return std::ranges::all_of(expression.operands, [](const auto& operand) {
        return literal_expression(*operand);
    });
}

std::string Link::map_expression(const script::Expression& expression) {
    using Kind = script::Expression::Kind;
    const auto operand = [&](std::size_t i) { return map_expression(*expression.operands[i]); };
    if (literal_expression(expression)) {
        // An inactive PROVIDE may contain an unevaluable constant.
        const bool final = final_;
        const bool failed = expression_failed_;
        final_ = false;
        const auto value = evaluate(expression);
        final_ = final;
        expression_failed_ = failed;
        if (value) return padded_hex(value->value, 1);
    }
    switch (expression.kind) {
    case Kind::Number: return padded_hex(expression.number, 1);
    case Kind::String: return '"' + expression.name + '"';
    case Kind::Index: return expression.name + "[" + operand(0) + "]";
    case Kind::Symbol: return expression.name;
    case Kind::Dot: return ".";
    case Kind::Unary: return expression.op + " (" + operand(0) + ")";
    case Kind::Binary: return "(" + operand(0) + " " + expression.op + " " + operand(1) + ")";
    case Kind::Conditional: return operand(0) + "?" + operand(1) + ":" + operand(2);
    case Kind::Function:
        if (expression.operands.empty()) return expression.name;
        std::string text = (expression.name == "BLOCK" ? "ALIGN" : expression.name) + " (";
        for (std::size_t i = 0; i < expression.operands.size(); ++i) {
            if (i) text += ", ";
            if (!i && expression.name == "SEGMENT_START") text += '"' + operand(i) + '"';
            else if (expression.name == "DATA_SEGMENT_RELRO_END") text += operand(1 - i);
            else text += operand(i);
        }
        return text + ")";
    }
    return {};
}

void Link::write_map(const std::filesystem::path& path) {
    std::ostringstream out;
    // Addresses take the target's width, as in GNU ld's map.
    const int width = object_.elf64 ? 16 : 8;
    out << "Discarded input sections\n\n";
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (!section || section->included() || section->size == 0) continue;
            out << ' ' << section->name;
            if (section->name.size() >= 15) {
                out << "\n" << std::string(16, ' ');
            } else {
                out << std::string(15 - section->name.size(), ' ');
            }
            out << padded_hex(0, width) << ' ' << size_field(section->size) << ' ' << file->name()
                << '\n';
        }
    }
    out << "\nLinker script and memory map\n\n";
    std::vector<const Symbol*> defined;
    for (const auto& entry : symbols_) {
        if (entry.defined() && entry.section && entry.section->included()) defined.push_back(&entry);
    }
    const auto map_address = [&](const Symbol& entry) {
        return target_->map_address(section_address(*entry.section, entry.value), entry.type);
    };
    std::stable_sort(defined.begin(), defined.end(), [&](const Symbol* a, const Symbol* b) {
        return map_address(*a) < map_address(*b);
    });
    const auto assignment_line = [&](const script::Assignment& assignment, std::uint64_t value) {
        const bool inactive = assignment.provide && !assignment.active;
        if (!inactive && assignment.symbol != ".") {
            const auto* target = find(assignment.symbol);
            if (target && target->script) value = target->value;
        }
        const auto field = inactive ? "[!provide]" : padded_hex(value, width);
        out << std::string(16, ' ') << field << std::string(34 - field.size(), ' ');
        if (assignment.provide) out << "PROVIDE (";
        out << assignment.symbol << " = ";
        const auto rhs = map_expression(*assignment.value);
        if (assignment.op == "=") out << rhs;
        else out << '(' << assignment.symbol << ' ' << assignment.op.substr(0, assignment.op.size() - 1)
                 << ' ' << rhs << ')';
        if (assignment.provide) out << ')';
        out << '\n';
    };
    for (const auto& step : steps_) {
        if (!step.placement) {
            if (const auto* assignment = std::get_if<script::Assignment>(step.command)) {
                assignment_line(*assignment, step.value);
            }
            continue;
        }
        // Sections left out of the output are listed too (GNU ld).
        const auto* output = step.placement->output;
        if (!output || (!step.placement->emitted && !step.placement->created)) {
            const auto* statement = step.placement->statement;
            if (statement && !script_.images) {
                out << '\n' << statement->name << '\n';
                for (const auto& item : statement->items) {
                    if (const auto* pattern = std::get_if<script::InputPattern>(&item))
                        out << ' ' << pattern->map_pattern << '\n';
                }
            }
            continue;
        }
        out << '\n' << output->name;
        if (output->name.size() >= 16) {
            out << '\n' << std::string(16, ' ');
        } else {
            out << std::string(16 - output->name.size(), ' ');
        }
        out << padded_hex(output->address, width) << ' ' << size_field(output->size);
        if (output->load_address != output->address) {
            out << " load address " << padded_hex(output->load_address, width);
        }
        out << '\n';
        for (const auto& item : step.placement->items) {
            if (item.item) {
                if (const auto* pattern = std::get_if<script::InputPattern>(item.item);
                    pattern && !pattern->map_pattern.empty()) out << ' ' << pattern->map_pattern << '\n';
                if (const auto* assignment = std::get_if<script::Assignment>(item.item)) {
                    assignment_line(*assignment, item.value);
                    continue;
                }
                if (const auto* data = std::get_if<script::Data>(item.item)) {
                    static constexpr const char* names[] = {"", "BYTE", "SHORT", "", "LONG",
                                                            "", "", "", "QUAD"};
                    out << ' ' << std::string(15, ' ') << padded_hex(output->address + item.offset, width)
                        << ' ' << size_field(data->size) << ' ' << names[data->size] << ' '
                        << padded_hex(item.value, 1) << '\n';
                    continue;
                }
            }
            for (const auto* section : item.sections) {
                out << ' ' << section->name;
                if (section->name.size() >= 15) {
                    out << '\n' << std::string(16, ' ');
                } else {
                    out << std::string(15 - section->name.size(), ' ');
                }
                out << padded_hex(address(*section), width) << ' ' << size_field(section->size) << ' '
                    << section->file->name() << '\n';
                for (const auto* entry : defined) {
                    if (entry->section != section) continue;
                    out << std::string(16, ' ') << padded_hex(map_address(*entry), width)
                        << std::string(16, ' ') << entry->name << '\n';
                }
            }
        }
    }
    const auto text = out.str();
    if (path == "-") {
        std::cout << text;
        return;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    if (!file) diagnostics_.command_error("cannot write '" + path.string() + "'");
}

} // namespace cross::linker
