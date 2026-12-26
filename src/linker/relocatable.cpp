// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembler/elf_writer.hpp"
#include "linker/link.hpp"

#include <algorithm>
#include <fstream>
#include <map>

namespace cross::linker {
namespace {

constexpr std::uint32_t shn_abs = 0xfff1;
constexpr std::uint16_t em_mips = 8;
constexpr std::uint32_t grp_comdat = 1;

std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
    return alignment <= 1 ? value : (value + alignment - 1) / alignment * alignment;
}

} // namespace

// A partial link keeps input image groups addressable by a later IMAGES
// link, even if the script collects them under the same output name.
void Link::partition_image_groups() {
    std::vector<Step> steps;
    for (const auto& step : steps_) {
        steps.push_back(step);
        auto* placement = step.placement;
        if (!placement || !placement->output) continue;
        std::vector<std::string> groups;
        for (const auto& item : placement->items) {
            for (const auto* section : item.sections) {
                if (std::find(groups.begin(), groups.end(), section->image_group) == groups.end())
                    groups.push_back(section->image_group);
            }
        }
        if (groups.empty()) continue;
        placement->output->image = groups.front();
        for (std::size_t i = 1; i < groups.size(); ++i) {
            auto part = std::make_unique<Placement>(*placement);
            auto output = std::make_unique<OutputSection>(*placement->output);
            output->image = groups[i];
            part->output = output.get();
            for (auto& item : part->items) {
                std::erase_if(item.sections, [&](auto* section) { return section->image_group != groups[i]; });
            }
            steps.push_back({step.command, part.get()});
            placements_.push_back(std::move(part));
            outputs_.push_back(std::move(output));
        }
        if (groups.size() > 1) {
            for (auto& item : placement->items) {
                std::erase_if(item.sections, [&](auto* section) { return section->image_group != groups.front(); });
            }
        }
    }
    steps_ = std::move(steps);
}

bool Link::write_relocatable() {
    prune_records();
    for (auto& placement : placements_) {
        for (auto& item : placement->items) {
            std::erase_if(item.sections, [](auto* section) { return !section->included(); });
            // A partial link preserves even zero-length input sections.
            if (!item.sections.empty()) placement->keep = true;
        }
    }
    if (!layout() || !check_cross_references() ||
        (options_.fatal_warnings && diagnostics_.warnings())) return false;
    std::vector<OutputSection*> order;
    // ELF headers follow section creation order even when an orphan was
    // inserted between two script statements for address calculation.
    for (const auto& placement : placements_) {
        if (!placement->emitted) continue;
        order.push_back(placement->output);
        if (!placement->output->nobits()) copy_contents(*placement);
    }
    std::vector<std::pair<const InputFile*, std::size_t>> groups;
    for (const auto& file : files_) {
        for (std::size_t index = 0; index < file->groups.size(); ++index) {
            const auto& members = file->groups[index].members;
            if (std::any_of(members.begin(), members.end(), [&](std::uint32_t member) {
                    return member < file->sections.size() && file->sections[member] &&
                           file->sections[member]->included();
                })) {
                groups.emplace_back(file.get(), index);
            }
        }
    }
    // Section indices: groups first, as ELF requires, then each output
    // section followed by its relocations, then the tables.
    std::uint32_t next = static_cast<std::uint32_t>(groups.size()) + 1;
    std::unordered_map<const OutputSection*, std::uint32_t> relocation_index;
    for (auto* output : order) {
        output->index = next++;
        const bool relocated = std::any_of(output->sections.begin(), output->sections.end(),
                                           [](const InputSection* section) {
                                               return !section->relocations.empty();
                                           });
        if (relocated) relocation_index[output] = next++;
    }
    const bool image_groups = !image_groups_.empty();
    const auto image_table_index = next;
    if (image_groups) next += 2;
    const std::uint32_t symtab_index = next;

    // Symbols: a section symbol for each output section, the files' local
    // symbols, then the globals; common symbols stay common.
    const bool wide = object_.elf64;
    assembler::ByteWriter symtab(object_.big_endian);
    assembler::StringTable strings;
    std::uint32_t count = 0;
    struct SourceName {
        std::uint32_t symbol;
        std::uint64_t offset;
        std::string_view link;
        std::string_view source;
    };
    std::vector<SourceName> source_names;
    const auto add_symbol = [&](std::string_view name, std::uint64_t value, std::uint64_t size,
                                std::uint8_t binding, std::uint8_t type, std::uint8_t other,
                                std::uint32_t shndx) {
        const auto offset = strings.add(name);
        const auto info = static_cast<std::uint8_t>((static_cast<unsigned>(binding) << 4U) | (type & 0xfU));
        symtab.u32(offset);
        if (wide) {
            symtab.u8(info);
            symtab.u8(other);
            symtab.u16(shndx);
            symtab.u64(value);
            symtab.u64(size);
        } else {
            symtab.u32(value);
            symtab.u32(size);
            symtab.u8(info);
            symtab.u8(other);
            symtab.u16(shndx);
        }
        return count++;
    };
    add_symbol("", 0, 0, 0, 0, 0, 0);
    std::unordered_map<const OutputSection*, std::uint32_t> section_symbol;
    for (auto* output : order) {
        section_symbol[output] = add_symbol("", 0, 0, elf::stb_local, elf::stt_section, 0, output->index);
    }
    std::map<std::pair<const InputFile*, std::uint32_t>, std::uint32_t> local_index;
    for (const auto& file : files_) {
        if (file->just_symbols || !contributes(*file)) continue;
        // A file's local symbols follow a FILE symbol, named after the file
        // when it has none (GNU ld).
        bool named = false;
        for (std::uint32_t index = 1; index < file->symbols.size(); ++index) {
            const auto& entry = file->symbols[index];
            if (entry.binding != elf::stb_local || entry.type == elf::stt_section) continue;
            std::uint32_t shndx = shn_abs;
            std::uint64_t value = entry.value;
            const InputSection* section = nullptr;
            if (entry.type != elf::stt_file && entry.shndx != shn_abs) {
                section = entry.shndx < file->sections.size() ? file->sections[entry.shndx].get() : nullptr;
                if (!section || !section->included()) continue;
                shndx = section->output->index;
                value += section->offset;
            }
            if (entry.type == elf::stt_file) {
                named = true;
            } else if (!named) {
                const auto& name = file->member.empty() ? file->path : file->member;
                const auto slash = name.find_last_of('/');
                add_symbol(slash == std::string::npos ? name : name.substr(slash + 1), 0, 0, elf::stb_local,
                           elf::stt_file, 0, shn_abs);
                named = true;
            }
            const auto symbol = add_symbol(entry.name, value, entry.size, elf::stb_local,
                                           entry.type, entry.other, shndx);
            local_index[{file.get(), index}] = symbol;
            if (section && !entry.source_name.empty())
                source_names.push_back({section_symbol.at(section->output), value, entry.name, entry.source_name});
        }
    }
    std::uint32_t first_global = count;
    std::unordered_map<const Symbol*, std::uint32_t> global_index;
    for (bool local : {true, false}) {
        if (!local) first_global = count;
        for (const auto& entry : symbols_) {
            if (entry.hidden != local) continue;
            std::uint32_t shndx = 0;
            std::uint64_t value = 0;
            std::uint64_t size = entry.size;
            if (entry.kind == Symbol::Kind::Common) {
                shndx = entry.common_index;
                value = entry.common_alignment;
            } else if (entry.defined()) {
                if (entry.section) {
                    if (!entry.section->included()) continue;
                    shndx = entry.section->output->index;
                    value = entry.section->offset + entry.value;
                } else {
                    const auto* home = entry.output;
                    if (home && !home->index) home = nearby_section(*home, entry.value);
                    shndx = home ? home->index : shn_abs;
                    value = home ? mask(entry.value - home->address) : entry.value;
                }
            } else if (!entry.forced_undefined && (!entry.referenced || !entry.file ||
                       (options_.gc_sections && !live_references_.contains(&entry)))) {
                continue;
            } else {
                size = 0;
            }
            const auto binding = entry.hidden ? elf::stb_local : entry.weak ? elf::stb_weak : elf::stb_global;
            const auto symbol = add_symbol(entry.name, value, size, binding, entry.type, entry.other, shndx);
            global_index[&entry] = symbol;
            if (entry.section && shndx && !entry.source_name.empty()) {
                const auto& section = *entry.section;
                const bool comdat = section.group && section.file->groups[*section.group].comdat;
                source_names.push_back({comdat ? symbol : section_symbol.at(section.output), comdat ? 0 : value,
                                        entry.name, entry.source_name});
            }
        }
    }

    // Relocations, against the output symbols; a section symbol's addend
    // grows by its input section's offset.
    const auto entry_size = wide ? (object_.rela ? 24U : 16U) : (object_.rela ? 12U : 8U);
    std::vector<assembler::ElfSection> sections;
    assembler::StringTable names;
    std::unordered_map<const OutputSection*, std::vector<std::uint8_t>> relocations;
    for (auto* output : order) {
        if (!relocation_index.contains(output)) continue;
        assembler::ByteWriter entries(object_.big_endian);
        for (auto* section : output->sections) {
            if (section->relocations.empty()) continue;
            if (section->rela != object_.rela) {
                diagnostics_.command_error(section->location(0) + ": mixes REL and RELA relocations");
                return false;
            }
            const auto addends = target_->addends(*section);
            const auto& file = *section->file;
            for (std::size_t index = 0; index < section->relocations.size(); ++index) {
                const auto& relocation = section->relocations[index];
                std::uint32_t symbol = 0;
                std::int64_t delta = 0;
                std::uint32_t type = relocation.type;
                const auto source = relocation.symbol.value;
                bool dropped = false;
                if (source != 0 && source < file.symbols.size()) {
                    const auto& entry = file.symbols[source];
                    if (entry.global) {
                        const auto found = global_index.find(entry.global);
                        dropped = found == global_index.end();
                        if (!dropped) symbol = found->second;
                    } else if (entry.type == elf::stt_section) {
                        const auto* target = entry.shndx < file.sections.size()
                                                 ? file.sections[entry.shndx].get()
                                                 : nullptr;
                        dropped = !target || !target->included();
                        if (!dropped) {
                            symbol = section_symbol[target->output];
                            delta = static_cast<std::int64_t>(target->offset);
                        }
                    } else {
                        const auto found = local_index.find({&file, source});
                        dropped = found == local_index.end();
                        if (!dropped) symbol = found->second;
                    }
                }
                if (dropped) {
                    // Debugging data of a discarded group member refers to
                    // nothing; code may not.
                    if (section->alloc()) {
                        diagnostics_.command_error(section->location(relocation.offset) +
                                                   ": relocation refers to '" + file.symbols[source].name +
                                                   "', which is in a discarded section");
                        continue;
                    }
                    type = 0;
                }
                const auto offset = section->offset + relocation.offset;
                const auto addend = addends[index] + delta;
                if (!object_.rela && delta != 0 && type != 0) {
                    const std::span<std::uint8_t> field(output->data.data() + offset, output->data.size() - offset);
                    if (!target_->store_addend(type & 0xffU, addend, field)) {
                        diagnostics_.command_error(section->location(relocation.offset) +
                                                   ": the relocation's addend does not fit its field");
                    }
                }
                if (wide) {
                    entries.u64(offset);
                    if (object_.machine == em_mips) {
                        entries.u32(symbol);
                        entries.u8(0);
                        entries.u8(type >> 16U);
                        entries.u8(type >> 8U);
                        entries.u8(type);
                    } else {
                        entries.u64((std::uint64_t{symbol} << 32U) | type);
                    }
                    if (object_.rela) entries.u64(static_cast<std::uint64_t>(addend));
                } else {
                    entries.u32(offset);
                    entries.u32((std::uint64_t{symbol} << 8U) | (type & 0xffU));
                    if (object_.rela) entries.u32(static_cast<std::uint64_t>(addend));
                }
            }
        }
        relocations[output] = std::move(entries.data());
    }
    if (diagnostics_.errors() != 0) return false;

    for (const auto& [file, index] : groups) {
        const auto& group = file->groups[index];
        assembler::ByteWriter members(object_.big_endian);
        members.u32(group.comdat ? grp_comdat : 0);
        for (const auto member : group.members) {
            const auto* section = member < file->sections.size() ? file->sections[member].get() : nullptr;
            if (!section || !section->included()) continue;
            members.u32(section->output->index);
            if (relocation_index.contains(section->output)) members.u32(relocation_index[section->output]);
        }
        std::uint32_t signature = 0;
        const auto& entry = file->symbols[group.symbol];
        if (entry.global) {
            signature = global_index[entry.global];
        } else if (entry.type == elf::stt_section) {
            const auto* section = file->sections[entry.shndx].get();
            if (section && section->output) signature = section_symbol[section->output];
        } else {
            signature = local_index[{file, group.symbol}];
        }
        assembler::ElfSection header;
        header.name = names.add(".group");
        header.type = elf::sht_group;
        header.alignment = 4;
        header.entry_size = 4;
        header.link = symtab_index;
        header.info = signature;
        header.data = std::move(members.data());
        sections.push_back(std::move(header));
    }
    for (auto* output : order) {
        assembler::ElfSection header;
        header.name = names.add(output->name);
        header.type = output->type;
        header.address = output->address;
        header.flags = output->flags;
        header.link = target_->link_order_index(*output);
        header.alignment = output->elf_alignment();
        header.entry_size = output->entry_size;
        // Initializer tables hold addresses (BFD's elf_fake_sections).
        if (header.type == elf::sht_init_array || header.type == elf::sht_fini_array ||
            header.type == elf::sht_preinit_array) {
            header.entry_size = wide ? 8 : 4;
        }
        target_->finish_output_section(output->name, options_.format, header.type, header.flags,
                                       header.entry_size);
        if (output->nobits()) {
            header.size = output->size;
        } else {
            header.data = std::move(output->data);
        }
        sections.push_back(std::move(header));
        if (!relocation_index.contains(output)) continue;
        assembler::ElfSection table;
        table.name = names.add((object_.rela ? ".rela" : ".rel") + output->name);
        table.type = object_.rela ? elf::sht_rela : elf::sht_rel;
        table.flags = elf::shf_info_link | (output->flags & elf::shf_group);
        table.alignment = wide ? 8 : 4;
        table.entry_size = entry_size;
        table.link = symtab_index;
        table.info = output->index;
        table.data = std::move(relocations[output]);
        sections.push_back(std::move(table));
    }
    const unsigned width = wide ? 8 : 4;
    const auto append_reference = [&](assembler::ByteWriter& references, std::uint64_t at,
                                      std::uint32_t symbol, std::uint64_t addend) {
        const auto type = target_->absolute_relocation();
        if (wide) {
            references.u64(at);
            if (object_.machine == em_mips) {
                references.u32(symbol);
                references.u32(object_.big_endian ? type : type << 24U);
            } else references.u64((std::uint64_t{symbol} << 32U) | type);
            if (object_.rela) references.u64(addend);
        } else {
            references.u32(at);
            references.u32((std::uint64_t{symbol} << 8U) | type);
            if (object_.rela) references.u32(addend);
        }
    };
    const auto append_table = [&](std::string_view name, std::uint32_t index,
                                  assembler::ByteWriter& data, assembler::ByteWriter& references) {
        assembler::ElfSection metadata;
        metadata.name = names.add(name);
        metadata.type = elf::sht_progbits;
        metadata.flags = elf::shf_exclude;
        metadata.alignment = width;
        metadata.data = std::move(data.data());
        sections.push_back(std::move(metadata));
        assembler::ElfSection table;
        table.name = names.add((object_.rela ? ".rela" : ".rel") + std::string(name));
        table.type = object_.rela ? elf::sht_rela : elf::sht_rel;
        table.flags = elf::shf_info_link;
        table.alignment = width;
        table.entry_size = entry_size;
        table.link = symtab_index;
        table.info = index;
        table.data = std::move(references.data());
        sections.push_back(std::move(table));
    };
    if (image_groups) {
        std::vector<std::string> group_names(image_groups_.begin(), image_groups_.end());
        std::sort(group_names.begin(), group_names.end());
        assembler::StringTable group_strings;
        assembler::ByteWriter data(object_.big_endian);
        const auto entries = std::count_if(order.begin(), order.end(), [](const auto* output) {
            return !output->image.empty();
        });
        const auto first = align_up(16 + group_names.size() * 4, width);
        data.u32(1);
        data.u32(group_names.size());
        data.u32(static_cast<std::uint64_t>(entries));
        data.u32(first + static_cast<std::uint64_t>(entries) * width * 2);
        for (const auto& name : group_names) data.u32(group_strings.add(name));
        data.align(width);
        assembler::ByteWriter references(object_.big_endian);
        for (const auto* output : order) {
            if (output->image.empty()) continue;
            const auto group = std::find(group_names.begin(), group_names.end(), output->image) - group_names.begin();
            data.u32(static_cast<std::uint64_t>(group));
            data.align(width);
            append_reference(references, data.size(), section_symbol[output], 0);
            data.integer(0, width);
        }
        data.bytes(group_strings.data());
        append_table(".cross.groups", image_table_index, data, references);
    }
    assembler::ElfSection table;
    table.name = names.add(".symtab");
    table.type = elf::sht_symtab;
    table.alignment = wide ? 8 : 4;
    table.entry_size = wide ? 24 : 16;
    table.link = symtab_index + 1;
    table.info = target_->sections_end_locals(options_.format) ? static_cast<std::uint32_t>(order.size() + 1)
                                                                : first_global;
    table.data = std::move(symtab.data());
    sections.push_back(std::move(table));
    assembler::ElfSection string_table;
    string_table.name = names.add(".strtab");
    string_table.type = elf::sht_strtab;
    string_table.data = strings.data();
    sections.push_back(std::move(string_table));
    assembler::ElfSection section_names;
    section_names.name = names.add(".shstrtab");
    section_names.type = elf::sht_strtab;
    sections.push_back(std::move(section_names));
    const auto names_index = static_cast<std::uint32_t>(sections.size());
    if (!source_names.empty()) {
        assembler::ByteWriter data(object_.big_endian), references(object_.big_endian);
        data.u32(1);
        data.u32(source_names.size());
        for (const auto& name : source_names) {
            append_reference(references, data.size(), name.symbol, name.offset);
            data.integer(object_.rela ? 0 : name.offset, width);
            for (const auto text : {name.link, name.source}) {
                data.data().insert(data.data().end(), text.begin(), text.end());
                data.u8(0);
            }
            data.align(width);
        }
        append_table(".cross.names", names_index + 1, data, references);
    }
    sections[names_index - 1].data = names.data();

    assembler::ElfExecutable header;
    header.type = 1; // ET_REL
    if (options_.entry || script_.entry) header.entry = entry_address();
    const auto bytes = assembler::write_elf(object_, target_->output_flags(), sections,
                                            names_index, &header);
    std::ofstream out(options_.output, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
        diagnostics_.command_error("cannot write '" + options_.output.string() + "'");
        return false;
    }
    if (options_.map) write_map(*options_.map);
    return diagnostics_.errors() == 0;
}

} // namespace cross::linker
