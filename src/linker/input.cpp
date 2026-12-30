// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembler/elf_writer.hpp"
#include "linker/input.hpp"
#include "linker/reader.hpp"
#include "common/compression.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace cross::linker {
namespace {

constexpr std::uint16_t em_mips = 8;
constexpr std::uint32_t sht_symtab_shndx = 18;
constexpr std::uint32_t sht_llvm_addrsig = 0x6fff4c03;
constexpr std::uint32_t sht_mips_dwarf = 0x7000001e;
constexpr std::uint32_t grp_comdat = 1;
constexpr std::uint64_t probe_pc = 24;

bool probe_section(std::string_view name) {
    return name == sample::probe_map_section || name == sample::probe_identity_section;
}

bool read_source_names(InputFile& file, const InputSection& section, std::uint32_t absolute_relocation) {
    if (section.type != elf::sht_progbits || section.flags != elf::shf_exclude) return false;
    const unsigned width = file.object.elf64 ? 8 : 4;
    const Reader table(section.data, file.object.big_endian);
    std::map<std::uint64_t, const assembler::Relocation*> references;
    for (const auto& relocation : section.relocations)
        if (!references.emplace(relocation.offset, &relocation).second) return false;
    // A system assembler can use a section and addend for any local
    // reference. Same-address symbols are distinguished by their spelling.
    using Location = std::tuple<std::uint32_t, std::uint64_t, std::string_view>;
    std::multimap<Location, FileSymbol*> definitions;
    for (auto& symbol : file.symbols)
        if (symbol.named_definition())
            definitions.emplace(Location{symbol.shndx, symbol.value, symbol.name}, &symbol);
    const auto string_at = [&](std::uint64_t& at) -> std::string_view {
        if (at >= section.data.size()) return {};
        const auto* start = reinterpret_cast<const char*>(section.data.data() + at);
        const auto limit = static_cast<std::size_t>(section.data.size() - at);
        const auto length = strnlen(start, limit);
        if (length == limit) return {};
        at += length + 1;
        return {start, length};
    };
    for (std::uint64_t at = 0; at < section.data.size();) {
        if (!table.contains(at, 8) || table.u32(at) != 1) return false;
        const auto count = table.u32(at + 4);
        at += 8;
        for (std::uint64_t index = 0; index < count; ++index) {
            if (!table.contains(at, width)) return false;
            const auto found = references.find(at);
            if (found == references.end()) return false;
            const auto& relocation = *found->second;
            const auto addend = section.rela ? static_cast<std::uint64_t>(relocation.addend)
                                             : table.integer(at, width);
            at += width;
            const auto link = string_at(at);
            const auto source = string_at(at);
            if (link.empty() || source.empty()) return false;
            at = (at + width - 1) / width * width;
            if (at > section.data.size()) return false;
            // A partial link may have discarded the definition.
            if (relocation.type == 0) continue;
            if (relocation.type != absolute_relocation || relocation.symbol.value >= file.symbols.size())
                return false;
            auto& reference = file.symbols[relocation.symbol.value];
            if (!reference.shndx || reference.shndx >= file.sections.size() ||
                !file.sections[reference.shndx]) continue;
            auto value = reference.value + addend;
            if (width == 4) value = static_cast<std::uint32_t>(value);
            FileSymbol* symbol = &reference;
            if (!reference.named_definition() || reference.name != link || reference.value != value) {
                const auto [first, last] = definitions.equal_range(Location{reference.shndx, value, link});
                if (first == last || std::next(first) != last) continue;
                symbol = first->second;
            }
            if (!symbol->source_name.empty() && symbol->source_name != source) return false;
            if (source != link) symbol->source_name = source;
        }
    }
    return true;
}

// Assemblers collect records from multiple text sections in a single
// .eh_frame or .pdr. The relocation on the initial PC identifies the code
// even when section names repeat and the records use REL addends.
void group_descriptors(InputFile& file, std::size_t index) {
    auto& source = *file.sections[index];
    const bool unwind = source.name == ".eh_frame";
    const bool probes = source.name == sample::probe_map_section;
    if (!unwind && !probes && !(file.object.machine == em_mips && source.name == ".pdr")) return;
    if (!source.image_group.empty() || source.data.empty()) return;

    std::vector<assembler::Relocation> relocations = source.relocations;
    std::stable_sort(relocations.begin(), relocations.end(),
                     [](const auto& a, const auto& b) { return a.offset < b.offset; });
    const Reader reader(source.data, file.object.big_endian);
    struct Record {
        std::size_t start, size, first_relocation, end_relocation;
        std::optional<std::size_t> cie;
    };
    std::vector<Record> records;
    std::unordered_map<std::size_t, std::size_t> cies;
    std::map<std::string_view, std::vector<std::size_t>> owners;
    std::size_t rel = 0;
    std::size_t terminators = 0;
    for (std::size_t at = 0; at < source.data.size();) {
        std::size_t size = 32;
        std::optional<std::size_t> cie;
        bool code_record = true;
        if (probes) {
            if (!reader.contains(at, probe_pc + (file.object.elf64 ? 8 : 4)) ||
                reader.u32(at) != sample::probe_version) return;
            size = reader.u32(at + 4);
            if (size <= probe_pc || size % 8 != 0) return;
        } else if (unwind) {
            if (!reader.contains(at, 4)) return;
            size = 4ULL + reader.u32(at);
            if (size == 4) {
                terminators = source.data.size() - at;
                if (terminators % 4 || !std::all_of(source.data.begin() + static_cast<std::ptrdiff_t>(at), source.data.end(),
                                                     [](auto byte) { return byte == 0; })) return;
                break;
            }
            if (size < 8 || !reader.contains(at, size)) return;
            const auto back = reader.u32(at + 4);
            if (back == 0) {
                cies.emplace(at, records.size());
                code_record = false;
            } else {
                if (back > at + 4) return;
                const auto found = cies.find(at + 4 - back);
                if (found == cies.end()) return;
                cie = found->second;
            }
        }
        if (!reader.contains(at, size)) return;
        const auto first = rel;
        while (rel < relocations.size() && relocations[rel].offset < at + size) ++rel;
        std::string_view owner;
        if (code_record) {
            const auto pc = at + (unwind ? 8 : probes ? probe_pc : 0);
            const auto addresses = std::span(relocations).subspan(first, rel - first);
            const auto address = std::find_if(addresses.begin(), addresses.end(), [&](const auto& entry) {
                return entry.offset == pc && entry.type != 0 && entry.symbol.value != 0;
            });
            if (address == addresses.end()) return;
            const auto shndx = file.symbols[address->symbol.value].shndx;
            if (shndx >= file.sections.size() || !file.sections[shndx] ||
                !(file.sections[shndx]->flags & elf::shf_execinstr)) return;
            owner = file.sections[shndx]->image_group;
            auto& members = owners[owner];
            if (cie) members.push_back(*cie);
            members.push_back(records.size());
        }
        records.push_back({at, size, first, rel, cie});
        at += size;
    }
    if (owners.empty() || rel != relocations.size()) return;
    if (owners.size() == 1) {
        source.image_group = owners.begin()->first;
        return;
    }

    // A hand-authored table may expose an address into the original byte
    // stream. Only partition independently movable assembler records.
    for (const auto& section : file.sections) {
        if (section && std::any_of(section->relocations.begin(), section->relocations.end(),
                [&](const auto& entry) {
                    return entry.symbol.value && file.symbols[entry.symbol.value].shndx == index;
                })) return;
    }

    // Mapping symbols and labels within an FDE move with that record.
    std::unordered_map<std::size_t, std::vector<std::size_t>> labels;
    for (std::size_t i = 0; i < file.symbols.size(); ++i) {
        const auto& symbol = file.symbols[i];
        if (symbol.shndx != index || symbol.type == elf::stt_section) continue;
        const auto beyond = std::upper_bound(records.begin(), records.end(), symbol.value,
            [](auto address, const Record& record) { return address < record.start; });
        if (beyond == records.begin()) return;
        const auto& record = *std::prev(beyond);
        if (symbol.value >= record.start + record.size ||
            symbol.size > record.start + record.size - symbol.value) return;
        const auto member = static_cast<std::size_t>(std::prev(beyond) - records.begin());
        labels[member].push_back(i);
    }

    struct MovedLabel {
        std::size_t symbol;
        std::uint32_t section;
        std::uint64_t value;
    };
    std::vector<MovedLabel> moved_labels;
    std::vector<std::unique_ptr<InputSection>> parts;
    for (auto& [name, members] : owners) {
        auto part = std::make_unique<InputSection>();
        part->file = &file;
        part->group = source.group;
        part->name = source.name;
        part->type = source.type;
        part->flags = source.flags;
        part->alignment = source.alignment;
        part->entry_size = source.entry_size;
        part->rela = source.rela;
        part->image_group = name;
        std::sort(members.begin(), members.end());
        members.erase(std::unique(members.begin(), members.end()), members.end());
        std::unordered_map<std::size_t, std::size_t> offsets;
        for (const auto member : members) {
            const auto& record = records[member];
            const auto offset = part->data.size();
            offsets.emplace(member, offset);
            if (const auto found = labels.find(member); found != labels.end()) {
                const auto shndx = parts.empty() ? index : file.sections.size() + parts.size() - 1;
                for (auto symbol : found->second)
                    moved_labels.push_back({symbol, static_cast<std::uint32_t>(shndx),
                        offset + (file.symbols[symbol].value - record.start)});
            }
            const auto bytes = std::span(source.data).subspan(record.start, record.size);
            part->data.insert(part->data.end(), bytes.begin(), bytes.end());
            if (record.cie) {
                const auto back = offset + 4 - offsets.at(*record.cie);
                for (unsigned i = 0; i < 4; ++i)
                    part->data[offset + 4 + i] = static_cast<std::uint8_t>(
                        back >> (8 * (file.object.big_endian ? 3 - i : i)));
            }
            for (auto r = record.first_relocation; r < record.end_relocation; ++r) {
                auto moved = relocations[r];
                moved.offset = offset + (moved.offset - record.start);
                part->relocations.push_back(moved);
            }
        }
        part->data.resize(part->data.size() + terminators);
        part->size = part->data.size();
        parts.push_back(std::move(part));
    }
    std::unordered_map<std::size_t, unsigned> copies;
    for (const auto& label : moved_labels)
        if (++copies[label.symbol] > 1 && file.symbols[label.symbol].binding != elf::stb_local) return;
    for (const auto& label : moved_labels) {
        auto symbol = file.symbols[label.symbol];
        symbol.shndx = label.section;
        symbol.value = label.value;
        if (--copies[label.symbol] == 0) file.symbols[label.symbol] = std::move(symbol);
        else file.symbols.push_back(std::move(symbol));
    }
    file.sections[index] = std::move(parts.front());
    for (std::size_t i = 1; i < parts.size(); ++i) {
        if (const auto group = parts[i]->group)
            file.groups[*group].members.push_back(static_cast<std::uint32_t>(file.sections.size()));
        file.sections.push_back(std::move(parts[i]));
    }
}

struct SectionHeader {
    std::uint32_t name{};
    std::uint32_t type{};
    std::uint64_t flags{};
    std::uint64_t address{};
    std::uint64_t offset{};
    std::uint64_t size{};
    std::uint32_t link{};
    std::uint32_t info{};
    std::uint64_t alignment{};
    std::uint64_t entry_size{};
};

constexpr auto sht_dynamic = 6u, sht_dynsym = 11u;
constexpr auto sht_verdef = 0x6ffffffdu, sht_verneed = 0x6ffffffeu, sht_versym = 0x6fffffffu;

// The last nonempty GNU hash bucket by symbol index owns the final
// chain. Its terminating low bit supplies the missing symbol count.
std::uint64_t gnu_symbol_count(const Reader& in, const SectionHeader& hash, unsigned word) {
    if (hash.size < 16) return 0;
    const auto buckets = in.u32(hash.offset);
    const auto first = in.u32(hash.offset + 4);
    const auto bloom = in.u32(hash.offset + 8);
    const auto start = 16 + bloom * word;
    const auto chains = start + buckets * 4;
    if (!buckets || !bloom || chains > hash.size) return 0;
    std::uint64_t last = 0;
    for (auto i = start; i < chains; i += 4) {
        const auto index = in.u32(hash.offset + i);
        if (index && index < first) return 0;
        last = std::max(last, index);
    }
    if (!last) return first;
    for (auto i = chains + (last - first) * 4; i + 4 <= hash.size; i += 4, ++last)
        if (in.u32(hash.offset + i) & 1) return last + 1;
    return 0;
}

// Describe the same bounded tables as section headers would. All dynamic
// strings share table zero. Dynamic pointers are virtual addresses and can
// only name the file-backed portion of a load segment.
std::string_view dynamic_tables(const Reader& in, bool wide, std::vector<SectionHeader>& tables) {
    const unsigned word = wide ? 8 : 4;
    const auto pointer = [&](std::uint64_t at) { return in.integer(at, word); };
    const auto phoff = pointer(wide ? 32 : 28);
    const auto size = in.u16(wide ? 54 : 42);
    const auto count = in.u16(wide ? 56 : 44);
    if (!phoff || size != (wide ? 56 : 32) || !in.contains(phoff, size * count))
        return "invalid shared object program headers";
    std::vector<SectionHeader> loads;
    SectionHeader dynamic;
    for (std::uint64_t i = 0; i < count; ++i) {
        const auto at = phoff + i * size;
        const auto kind = in.u32(at);
        if (kind != 1 && kind != 2) continue;
        SectionHeader segment;
        segment.offset = pointer(at + (wide ? 8 : 4));
        segment.address = pointer(at + (wide ? 16 : 8));
        segment.size = pointer(at + (wide ? 32 : 16));
        if (!in.contains(segment.offset, segment.size) || segment.size > pointer(at + (wide ? 40 : 20)))
            return "invalid shared object segment bounds";
        if (kind == 1) loads.push_back(segment);
        else {
            if (dynamic.type) return "multiple shared object dynamic segments";
            dynamic = segment;
            dynamic.type = sht_dynamic;
        }
    }
    if (!dynamic.size || dynamic.size % (2 * word)) return "invalid shared object dynamic segment";
    std::map<std::uint64_t, std::uint64_t> tags;
    for (auto at = dynamic.offset; at < dynamic.offset + dynamic.size; at += 2 * word) {
        const auto tag = pointer(at);
        tags.emplace(tag, pointer(at + word));
        if (!tag) break;
    }
    if (!tags.contains(0)) return "unterminated shared object dynamic segment";
    const auto table = [&](unsigned tag, unsigned type = 0) {
        SectionHeader result;
        result.type = type;
        if (auto it = tags.find(tag); it != tags.end()) {
            for (const auto& load : loads) {
                if (it->second < load.address) continue;
                const auto delta = it->second - load.address;
                if (delta >= load.size) continue;
                result.offset = load.offset + delta;
                result.size = load.size - delta;
                break;
            }
        }
        return result;
    };
    auto strings = table(5, elf::sht_strtab); // DT_STRTAB
    if (!tags[10] || tags[10] > strings.size || in.u8(strings.offset + tags[10] - 1))
        return "invalid shared object dynamic string table";
    strings.size = tags[10];
    auto symbols = table(6, sht_dynsym); // DT_SYMTAB
    symbols.entry_size = tags[11];
    std::uint64_t entries = 0;
    if (tags.contains(4)) { // DT_HASH
        const auto hash = table(4);
        if (hash.size < 8) return "invalid shared object hash";
        entries = in.u32(hash.offset + 4);
        if (8 + (in.u32(hash.offset) + entries) * 4 > hash.size)
            return "invalid shared object hash bounds";
    } else if (tags.contains(0x6ffffef5)) {
        entries = gnu_symbol_count(in, table(0x6ffffef5), word);
    }
    if (!entries || symbols.entry_size != (wide ? 24 : 16) || entries > symbols.size / symbols.entry_size)
        return "invalid shared object dynamic symbol table or hash";
    symbols.size = entries * symbols.entry_size;
    tables = {strings, dynamic, symbols};
    if (tags.contains(0x6ffffff0)) {
        auto versions = table(0x6ffffff0, sht_versym);
        if (versions.size < 2 * entries) return "invalid shared object symbol version table";
        versions.size = 2 * entries;
        tables.push_back(versions);
    }
    for (auto tag : {0x6ffffffcu, 0x6ffffffeu}) {
        if (!tags.contains(tag) && !tags.contains(tag + 1)) continue;
        auto versions = table(tag, tag == 0x6ffffffc ? sht_verdef : sht_verneed);
        const auto n = tags[tag + 1];
        if (!n || n > versions.size / 16 || n > 0xffffffffu) return "invalid shared object version bounds";
        versions.info = static_cast<std::uint32_t>(n);
        tables.push_back(versions);
    }
    return {};
}

std::string string_at(std::span<const std::uint8_t> bytes, const SectionHeader& table,
                      std::uint64_t offset) {
    if (table.type == elf::sht_nobits || offset >= table.size ||
        table.offset + table.size > bytes.size()) {
        return {};
    }
    const auto* begin = reinterpret_cast<const char*>(bytes.data() + table.offset + offset);
    const auto limit = static_cast<std::size_t>(table.size - offset);
    return std::string(begin, strnlen(begin, limit));
}

std::uint64_t parse_decimal(std::string_view text) {
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') break;
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    return value;
}

std::string trim(std::string_view text) {
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return std::string(text);
}

void read_block_profile(InputFile& file, const InputSection& metadata, std::uint32_t absolute_relocation) {
    if (metadata.type != elf::sht_progbits &&
        !(file.object.machine == em_mips && metadata.type == sht_mips_dwarf)) return;
    const Reader table(metadata.data, file.object.big_endian);
    const unsigned width = file.object.elf64 ? 8 : 4;
    std::unordered_map<std::uint64_t, const assembler::Relocation*> anchors;
    for (const auto& relocation : metadata.relocations) {
        if (relocation.type == absolute_relocation) anchors.emplace(relocation.offset, &relocation);
    }
    for (std::uint64_t base = 0; table.contains(base, 8 + width);) {
        if (table.u32(base) != sample::block_profile_version) break;
        const auto count = table.u32(base + 4);
        const auto start = base + 8 + width;
        const auto length = count * sample::block_profile_entry_size;
        if (!table.contains(start, length)) break;
        const auto anchor = anchors.find(base + 8);
        base = start + length;
        // Partial links with GC can drop the code a record describes.
        if (anchor == anchors.end() || anchor->second->symbol.value >= file.symbols.size()) continue;
        const auto& symbol = file.symbols[anchor->second->symbol.value];
        if (symbol.shndx >= file.sections.size() || !file.sections[symbol.shndx]) continue;
        auto& code = *file.sections[symbol.shndx];
        if ((code.flags & elf::shf_execinstr) == 0) continue;
        const auto addend = metadata.rela ? static_cast<std::uint64_t>(anchor->second->addend)
                                         : table.integer(anchor->first, width);
        const auto address = symbol.value + addend;
        if (address > code.size) continue;
        const auto before = code.block_profile.size();
        std::uint64_t end = 0;
        for (auto at = start; at < base; at += sample::block_profile_entry_size) {
            const auto offset = table.u32(at);
            const auto size = table.u32(at + 4);
            if (offset < end || offset + size > code.size - address) {
                code.block_profile.resize(before);
                break;
            }
            end = offset + size;
            const auto executions = table.u64(at + 8);
            if (size != 0 && executions != sample::block_profile_unknown) {
                code.block_profile.push_back({address + offset, size, executions});
            }
        }
    }
}

template<class Visit>
bool read_probe_anchors(const InputFile& file, const InputSection& section, Visit visit) {
    const auto width = file.object.elf64 ? 8U : 4U;
    const auto header = probe_pc + width + 16;
    const auto bytes = std::span(section.data);
    Reader in(bytes, file.object.big_endian);
    for (std::uint64_t at = 0; at < bytes.size();) {
        if (!in.contains(at, header) || in.u32(at) != sample::probe_map_version) return false;
        const auto size = in.u32(at + 4);
        const auto kind = in.u32(at + 8);
        const auto id = in.u32(at + 12);
        const auto flags = in.u32(at + 16);
        const auto depth = in.u32(at + 20);
        if (size < header || size % 8 != 0 || !in.contains(at, size) ||
            kind > static_cast<unsigned>(sample::ProbeKind::InlineCall) ||
            (flags & ~sample::probe_anchor_slot) != 0) return false;
        const auto end = at + size;
        auto cursor = at + header;
        const auto string = [&]() -> std::optional<std::string> {
            const auto* start = reinterpret_cast<const char*>(bytes.data() + cursor);
            const auto* stop = static_cast<const char*>(std::memchr(start, 0, end - cursor));
            if (!stop) return std::nullopt;
            cursor += static_cast<std::uint64_t>(stop - start) + 1;
            std::string result(start, stop);
            if (result.find_first_of(" \t\r\n:;,") != std::string::npos) return std::nullopt;
            return result;
        };
        auto name = string(), identity = string(), target = string();
        if (!name || name->empty() || !identity || identity->empty() || !target) return false;
        const bool part = kind <= static_cast<unsigned>(sample::ProbeKind::Cold);
        const auto extent = in.u32(at + probe_pc + width + 8);
        if ((part && (id || flags || depth)) || (!part && (!id || extent))) return false;
        sample::ProbeAnchor entry{static_cast<sample::ProbeKind>(kind), static_cast<std::uint32_t>(id),
            {std::move(*name), std::move(*identity), in.u64(at + probe_pc + width), true},
            {}, std::move(*target), static_cast<std::uint32_t>(flags),
            static_cast<std::uint32_t>(extent), static_cast<std::uint32_t>(in.u32(at + probe_pc + width + 12))};
        for (std::uint64_t n = 0; n < depth; ++n) {
            if (end - cursor < 12) return false;
            const auto call = in.u32(cursor);
            const auto hash = in.u64(cursor + 4);
            cursor += 12;
            auto frame_name = string(), frame_id = string();
            if (!call || !frame_name || frame_name->empty() || !frame_id || frame_id->empty()) return false;
            entry.path.push_back({static_cast<std::uint32_t>(call),
                                  {std::move(*frame_name), std::move(*frame_id), hash, true}});
        }
        if (end - cursor >= 8) return false;
        for (; cursor < end; ++cursor)
            if (in.u8(cursor) != 0) return false;
        visit(at + probe_pc, in.integer(at + probe_pc, width), std::move(entry));
        at = end;
    }
    return true;
}

bool read_probe_parts(InputFile& file, const InputSection& map, std::uint32_t absolute_relocation) {
    std::unordered_map<std::uint64_t, const assembler::Relocation*> anchors;
    for (const auto& relocation : map.relocations)
        if (relocation.type == absolute_relocation) anchors.emplace(relocation.offset, &relocation);
    return read_probe_anchors(file, map, [&](std::uint64_t at, std::uint64_t pc, sample::ProbeAnchor entry) {
        if (entry.kind != sample::ProbeKind::Root && entry.kind != sample::ProbeKind::Cold) return;
        const auto found = anchors.find(at);
        if (found == anchors.end()) return;
        const auto& relocation = *found->second;
        if (relocation.symbol.value >= file.symbols.size()) return;
        const auto& symbol = file.symbols[relocation.symbol.value];
        if (symbol.shndx >= file.sections.size() || !file.sections[symbol.shndx]) return;
        auto& code = *file.sections[symbol.shndx];
        if ((code.flags & elf::shf_execinstr) == 0) return;
        const auto addend = map.rela ? static_cast<std::uint64_t>(relocation.addend) : pc;
        const auto offset = symbol.value + addend;
        if (offset >= code.size) return;
        const auto cold = entry.kind == sample::ProbeKind::Cold;
        std::optional<std::uint64_t> signature;
        if (map.name == sample::probe_identity_section && !entry.target.empty()) {
            std::uint64_t value{};
            const auto [end, error] = std::from_chars(entry.target.data(),
                                                     entry.target.data() + entry.target.size(), value);
            if (error == std::errc{} && end == entry.target.data() + entry.target.size()) signature = value;
        }
        const auto found_part = std::ranges::find_if(code.probe_parts, [&](const auto& part) {
                return part.offset == offset && part.cold == cold &&
                       part.function.identity == entry.root.identity &&
                       part.function.checksum == entry.root.checksum;
            });
        if (found_part == code.probe_parts.end())
            code.probe_parts.push_back({std::move(entry.root), offset, cold, signature});
        else if (signature) found_part->profile_signature = signature;
    });
}

} // namespace

bool is_elf(std::span<const std::uint8_t> bytes) {
    return bytes.size() >= 16 && bytes[0] == 0x7f && bytes[1] == 'E' && bytes[2] == 'L' &&
           bytes[3] == 'F';
}

bool is_archive(std::span<const std::uint8_t> bytes) {
    return bytes.size() >= 8 && std::memcmp(bytes.data(), "!<arch>\n", 8) == 0;
}

bool is_shared_object(std::span<const std::uint8_t> bytes) {
    return is_elf(bytes) && bytes.size() >= 20 && Reader(bytes, bytes[5] == 2).u16(16) == 3;
}

std::optional<SharedObject> read_shared_object(std::span<const std::uint8_t> bytes, const std::string& path,
                                              std::string name, const assembler::ObjectInfo& format, Diagnostics& diagnostics) {
    const auto fail = [&](std::string_view message) -> std::optional<SharedObject> {
        diagnostics.command_error(path + ": " + std::string(message));
        return std::nullopt;
    };
    const bool wide = format.elf64;
    const Reader in(bytes, format.big_endian);
    if (!in.contains(0, wide ? 64 : 52) || bytes[4] != (wide ? 2 : 1) ||
        bytes[5] != (format.big_endian ? 2 : 1) || in.u16(18) != format.machine)
        return fail("shared object is incompatible with the output");
    const unsigned word = wide ? 8 : 4;
    const unsigned entry_size = wide ? 64 : 40;
    const unsigned symbol_size = wide ? 24 : 16;
    const auto pointer = [&](std::uint64_t at) { return wide ? in.u64(at) : in.u32(at); };
    const auto offset = pointer(wide ? 40 : 32);
    const auto count = in.u16(wide ? 60 : 48);
    const bool sectionless = !offset && !count;
    std::vector<SectionHeader> sections;
    if (sectionless) {
        if (auto error = dynamic_tables(in, wide, sections); !error.empty()) return fail(error);
    } else if (!offset || !count || in.u16(wide ? 58 : 46) != entry_size || !in.contains(offset, count * entry_size))
        return fail("invalid shared object section headers");
    const SectionHeader *symbols = nullptr, *dynamic = nullptr, *versions = nullptr;
    const SectionHeader *definitions = nullptr, *requirements = nullptr;
    sections.reserve(count);
    for (std::uint64_t index = 0; index < count; ++index) {
        const auto at = offset + index * entry_size;
        auto& section = sections.emplace_back();
        section.type = static_cast<std::uint32_t>(in.u32(at + 4));
        section.offset = pointer(at + (wide ? 24 : 16));
        section.size = pointer(at + (wide ? 32 : 20));
        section.link = static_cast<std::uint32_t>(in.u32(at + (wide ? 40 : 24)));
        section.alignment = pointer(at + (wide ? 48 : 32));
        section.entry_size = pointer(at + (wide ? 56 : 36));
        if (section.type != elf::sht_nobits && !in.contains(section.offset, section.size))
            return fail("invalid shared object section bounds");
    }
    for (const auto& section : sections) {
        switch (section.type) {
        case sht_dynsym: symbols = &section; break;
        case sht_dynamic: dynamic = &section; break;
        case sht_verdef: definitions = &section; break;
        case sht_verneed: requirements = &section; break;
        case sht_versym: versions = &section; break;
        }
    }
    const auto strings_for = [&](const SectionHeader& section) {
        return section.link < sections.size() && sections[section.link].type == elf::sht_strtab;
    };
    if (!symbols || !dynamic || !strings_for(*symbols) || !strings_for(*dynamic) ||
        symbols->entry_size != symbol_size || symbols->size % symbol_size || dynamic->size % (2 * word))
        return fail("invalid shared object symbol or dynamic table");
    SharedObject result;
    result.name = std::move(name);
    result.path = path;
    for (std::uint64_t at = dynamic->offset; at < dynamic->offset + dynamic->size; at += 2 * word) {
        const auto tag = pointer(at);
        if (tag == 0) break;
        if (tag == 14) { // DT_SONAME
            result.name = string_at(bytes, sections[dynamic->link], pointer(at + word));
            if (result.name.empty()) return fail("invalid shared object SONAME");
        } else if (tag == 1) { // DT_NEEDED
            auto needed = string_at(bytes, sections[dynamic->link], pointer(at + word));
            if (needed.empty()) return fail("invalid shared object dependency name");
            result.needed.push_back(std::move(needed));
        } else if (tag == 15) { // DT_RPATH
            result.rpath = string_at(bytes, sections[dynamic->link], pointer(at + word));
        } else if (tag == 29) { // DT_RUNPATH
            result.runpath = string_at(bytes, sections[dynamic->link], pointer(at + word));
        }
        if (tag == 0x6ffffffb && (pointer(at + word) & 0x08000000))
            return fail("cannot link a position-independent executable as a shared object");
    }
    std::map<unsigned, std::string> version_names;
    std::map<unsigned, std::string> required_names;
    if (definitions) {
        if (!strings_for(*definitions)) return fail("invalid version definition string table");
        auto remaining = definitions->info;
        for (std::uint64_t at = 0; at < definitions->size;) {
            const auto entry = definitions->offset + at;
            if (definitions->size - at < 20 || in.u16(entry) != 1)
                return fail("invalid shared object version definition");
            const auto aux = in.u32(entry + 12);
            if (aux > definitions->size - at || definitions->size - at - aux < 8)
                return fail("invalid shared object version name");
            auto v = string_at(bytes, sections[definitions->link], in.u32(entry + aux));
            if (v.empty()) return fail("invalid shared object version name");
            version_names.emplace(static_cast<unsigned>(in.u16(entry + 4)), std::move(v));
            const auto next = in.u32(entry + 16);
            if (sectionless && (--remaining == 0) != (next == 0))
                return fail("inconsistent shared object version count");
            if (!next) break;
            if (next < 20 || next >= definitions->size - at)
                return fail("invalid shared object version definition chain");
            at += next;
        }
    }
    if (requirements) {
        if (!strings_for(*requirements)) return fail("invalid version requirement string table");
        auto remaining = requirements->info;
        for (std::uint64_t at = 0; at < requirements->size;) {
            const auto entry = requirements->offset + at;
            if (requirements->size - at < 16 || in.u16(entry) != 1)
                return fail("invalid shared object version requirement");
            auto aux = in.u32(entry + 8);
            for (std::uint64_t i = 0; i < in.u16(entry + 2); ++i) {
                if (aux > requirements->size - at || requirements->size - at - aux < 16)
                    return fail("invalid version requirement entry");
                const auto item = entry + aux;
                auto v = string_at(bytes, sections[requirements->link], in.u32(item + 8));
                if (v.empty()) return fail("invalid required version name");
                required_names.emplace(static_cast<unsigned>(in.u16(item + 6) & 0x7fff), std::move(v));
                const auto next = in.u32(item + 12);
                if (i + 1 < in.u16(entry + 2) && next < 16)
                    return fail("invalid version requirement entries");
                aux += next;
            }
            const auto next = in.u32(entry + 12);
            if (sectionless && (--remaining == 0) != (next == 0))
                return fail("inconsistent shared object version count");
            if (!next) break;
            if (next < 16 || next >= requirements->size - at)
                return fail("invalid version requirement chain");
            at += next;
        }
    }
    const auto entries = symbols->size / symbol_size;
    if (versions && versions->size != 2 * entries)
        return fail("invalid shared object symbol version table");
    for (std::uint64_t index = 1; index < entries; ++index) {
        const auto at = symbols->offset + index * symbol_size;
        const auto info = at + (wide ? 4 : 12);
        const auto binding = static_cast<std::uint8_t>(in.u8(info) >> 4);
        const auto type = static_cast<std::uint8_t>(in.u8(info) & 15);
        const auto visibility = static_cast<std::uint8_t>(in.u8(info + 1) & 3);
        if ((binding != elf::stb_global && binding != elf::stb_weak && binding != 10) ||
            (visibility != elf::stv_default && visibility != elf::stv_protected)) continue;
        auto symbol = string_at(bytes, sections[symbols->link], in.u32(at));
        if (symbol.empty()) continue;
        const auto shndx = in.u16(info + 2);
        const auto version = versions ? in.u16(versions->offset + index * 2) : 1;
        const auto version_index = static_cast<unsigned>(version & 0x7fff);
        if (!shndx) {
            const auto required = required_names.find(version_index);
            result.references.push_back({std::move(symbol),
                                         required == required_names.end() ? std::string{} : required->second,
                                         binding == elf::stb_weak});
            continue;
        }
        if (!sectionless && shndx >= sections.size() && shndx != 0xfff1) return fail("invalid dynamic symbol section");
        if (version_index == 0) continue;
        std::string version_name;
        if (version_index > 1) {
            const auto found = version_names.find(version_index);
            // A shared object's copy-relocated definition may carry a requirement.
            if (found == version_names.end()) continue;
            version_name = found->second;
        }
        const auto value = pointer(at + word);
        // Without section alignments retain the address alignment up to a page.
        auto alignment = sectionless ? std::uint64_t{4096} :
                         shndx < sections.size() ? sections[shndx].alignment : 1;
        if (value) alignment = std::min(alignment, value & (0 - value));
        if (!alignment || (alignment & (alignment - 1))) alignment = 1;
        result.definitions.push_back({std::move(symbol), std::move(version_name), pointer(at + 2 * word), alignment,
                                      binding, type, visibility, (version & 0x8000) == 0});
    }
    return result;
}

std::unique_ptr<InputFile> read_object(std::span<const std::uint8_t> bytes, std::string path,
                                       std::string member, ElfRead mode, BlockProfiles block_profiles,
                                       std::uint32_t absolute_relocation,
                                       Diagnostics& diagnostics) {
    auto file = std::make_unique<InputFile>();
    file->path = std::move(path);
    file->member = std::move(member);
    const auto fail = [&](std::string_view message) -> std::unique_ptr<InputFile> {
        diagnostics.command_error(file->name() + ": " + std::string(message));
        return nullptr;
    };
    if (!is_elf(bytes)) return fail("not an ELF file");
    if ((bytes[4] != 1 && bytes[4] != 2) || (bytes[5] != 1 && bytes[5] != 2)) {
        return fail("unsupported ELF class or byte order");
    }
    const bool wide = bytes[4] == 2;
    const bool big = bytes[5] == 2;
    const Reader in(bytes, big);
    const unsigned header_size = wide ? 64 : 52;
    if (!in.contains(0, header_size)) return fail("truncated ELF header");
    const auto type = in.u16(16);
    file->object.elf64 = wide;
    file->object.big_endian = big;
    file->object.machine = static_cast<std::uint16_t>(in.u16(18));
    if (mode == ElfRead::Relocatable && type != 1) return fail("not a relocatable object");
    if (mode == ElfRead::Symbols && type != 1 && type != 2 && type != 3)
        return fail("expected an ELF object or executable");
    std::uint64_t section_offset = wide ? in.u64(40) : in.u32(32);
    file->flags = static_cast<std::uint32_t>(in.u32(wide ? 48 : 36));
    const auto entry_size = in.u16(wide ? 58 : 46);
    std::uint64_t count = in.u16(wide ? 60 : 48);
    std::uint64_t names = in.u16(wide ? 62 : 50);
    const unsigned header_entry = wide ? 64 : 40;
    if (section_offset == 0) return file;
    if (entry_size != header_entry || !in.contains(section_offset, header_entry)) {
        return fail("invalid section header table");
    }
    const auto read_header = [&](std::uint64_t index) {
        const auto at = section_offset + index * header_entry;
        SectionHeader header;
        header.name = static_cast<std::uint32_t>(in.u32(at));
        header.type = static_cast<std::uint32_t>(in.u32(at + 4));
        if (wide) {
            header.flags = in.u64(at + 8);
            header.address = in.u64(at + 16);
            header.offset = in.u64(at + 24);
            header.size = in.u64(at + 32);
            header.link = static_cast<std::uint32_t>(in.u32(at + 40));
            header.info = static_cast<std::uint32_t>(in.u32(at + 44));
            header.alignment = in.u64(at + 48);
            header.entry_size = in.u64(at + 56);
        } else {
            header.flags = in.u32(at + 8);
            header.address = in.u32(at + 12);
            header.offset = in.u32(at + 16);
            header.size = in.u32(at + 20);
            header.link = static_cast<std::uint32_t>(in.u32(at + 24));
            header.info = static_cast<std::uint32_t>(in.u32(at + 28));
            header.alignment = in.u32(at + 32);
            header.entry_size = in.u32(at + 36);
        }
        return header;
    };
    const auto first = read_header(0);
    if (count == 0) count = first.size;
    if (names == 0xffff) names = first.link;
    if (!in.contains(section_offset, count * header_entry)) return fail("invalid section header table");
    std::vector<SectionHeader> headers;
    headers.reserve(count);
    for (std::uint64_t index = 0; index < count; ++index) {
        headers.push_back(read_header(index));
        const auto& header = headers.back();
        if (header.type != elf::sht_nobits && header.type != 0 &&
            !in.contains(header.offset, header.size)) {
            return fail("section " + std::to_string(index) + " lies outside the file");
        }
    }
    if (names >= count) return fail("invalid section name table index");
    const auto& name_table = headers[names];
    const auto section_name = [&](const SectionHeader& header) {
        return string_at(bytes, name_table, header.name);
    };

    // Symbols.
    std::optional<std::uint64_t> symtab;
    for (std::uint64_t index = 0; index < count; ++index) {
        if (headers[index].type == elf::sht_symtab) {
            if (symtab) return fail("more than one symbol table");
            symtab = index;
        }
        if (headers[index].type == sht_symtab_shndx) {
            return fail("extended section indices are not supported");
        }
    }
    if (symtab) {
        const auto& table = headers[*symtab];
        const unsigned size = wide ? 24 : 16;
        if (table.entry_size != size || table.link >= count) return fail("invalid symbol table");
        const auto& strings = headers[table.link];
        const auto symbols = table.size / size;
        file->symbols.reserve(symbols);
        for (std::uint64_t index = 0; index < symbols; ++index) {
            const auto at = table.offset + index * size;
            FileSymbol symbol;
            std::uint8_t info = 0;
            if (wide) {
                symbol.name = string_at(bytes, strings, in.u32(at));
                info = in.u8(at + 4);
                symbol.other = in.u8(at + 5);
                symbol.shndx = static_cast<std::uint32_t>(in.u16(at + 6));
                symbol.value = in.u64(at + 8);
                symbol.size = in.u64(at + 16);
            } else {
                symbol.name = string_at(bytes, strings, in.u32(at));
                symbol.value = in.u32(at + 4);
                symbol.size = in.u32(at + 8);
                info = in.u8(at + 12);
                symbol.other = in.u8(at + 13);
                symbol.shndx = static_cast<std::uint32_t>(in.u16(at + 14));
            }
            symbol.type = info & 0xfU;
            symbol.binding = static_cast<std::uint8_t>(info >> 4U);
            if (symbol.type == elf::stt_section && symbol.name.empty() && symbol.shndx < count) {
                symbol.name = section_name(headers[symbol.shndx]);
            }
            file->symbols.push_back(std::move(symbol));
        }
    }

    file->sections.resize(count);
    if (mode == ElfRead::Symbols) {
        for (std::uint64_t index = 1; index < count; ++index) {
            const auto& header = headers[index];
            auto section = std::make_unique<InputSection>();
            section->name = section_name(header);
            section->flags = header.flags;
            file->sections[index] = std::move(section);
        }
        return file;
    }

    // Sections.
    for (std::uint64_t index = 1; index < count; ++index) {
        const auto& header = headers[index];
        switch (header.type) {
        case 0:
        case elf::sht_symtab:
        case elf::sht_strtab:
        case elf::sht_rel:
        case elf::sht_rela:
        case sht_llvm_addrsig:
            continue;
        case elf::sht_group: {
            if (header.size < 4 || header.size % 4 != 0 || header.info >= file->symbols.size()) {
                return fail("invalid section group");
            }
            Group group;
            group.signature = file->symbols[header.info].name;
            group.symbol = header.info;
            group.comdat = (in.u32(header.offset) & grp_comdat) != 0;
            for (std::uint64_t at = 4; at < header.size; at += 4) {
                group.members.push_back(static_cast<std::uint32_t>(in.u32(header.offset + at)));
            }
            file->groups.push_back(std::move(group));
            continue;
        }
        default:
            break;
        }
        auto name = section_name(header);
        // Executable-stack notes and excluded sections never reach an image.
        if (name == ".note.GNU-stack") {
            file->stack_note = true;
            file->executable_stack = (header.flags & elf::shf_execinstr) != 0;
            continue;
        }
        if (name == elf::cross_compiled_section && header.type == elf::sht_progbits &&
            header.flags == elf::shf_exclude && header.size == 0) {
            file->cross_compiled = true;
            continue;
        }
        const bool block_profile = (name == sample::block_profile_section ||
                                    name == sample::probe_identity_section) && header.flags == elf::shf_exclude &&
                                   block_profiles != BlockProfiles::Ignore;
        if ((header.flags & elf::shf_exclude) != 0 && name != ".cross.groups" &&
            name != ".cross.names" && !block_profile) continue;
        auto section = std::make_unique<InputSection>();
        section->file = file.get();
        section->name = std::move(name);
        section->type = header.type;
        section->flags = header.flags;
        section->alignment = std::max<std::uint64_t>(header.alignment, 1);
        section->entry_size = header.entry_size;
        section->size = header.size;
        section->input_address = header.address;
        constexpr std::uint64_t shf_compressed = 0x800;
        if (header.flags & shf_compressed) {
            const auto error = [&](std::string reason) { return fail(section->name + ": " + reason); };
            const unsigned prefix = wide ? 24 : 12;
            if (section->alloc() || section->nobits() || header.size < prefix ||
                (wide && in.u32(header.offset + 4) != 0)) return error("invalid ELF compression header");
            const auto algorithm = in.u32(header.offset);
            if (algorithm != 1 && algorithm != 2) {
                return error("unknown ELF compression type " + std::to_string(algorithm));
            }
            section->size = wide ? in.u64(header.offset + 8) : in.u32(header.offset + 4);
            const auto align = wide ? in.u64(header.offset + 16) : in.u32(header.offset + 8);
            if (align && (align & (align - 1))) return error("invalid uncompressed alignment");
            section->alignment = std::max<std::uint64_t>(1, align);
            section->flags &= ~shf_compressed;
            const auto compressed = bytes.subspan(header.offset + prefix, header.size - prefix);
            const auto inflate = algorithm == 1 ? inflate_zlib : inflate_zstd;
            if (!inflate(compressed, section->size, section->data)) {
                return error(algorithm == 1 ? "invalid zlib stream or uncompressed size"
                                           : "invalid Zstandard stream or uncompressed size");
            }
        } else if (header.type != elf::sht_nobits) {
            const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(header.offset);
            section->data.assign(begin, begin + static_cast<std::ptrdiff_t>(header.size));
        }
        file->sections[index] = std::move(section);
    }
    for (std::size_t index = 1; index < count; ++index) {
        auto& section = file->sections[index];
        if (!section || !(section->flags & elf::shf_link_order)) continue;
        const auto owner = headers[index].link;
        if (owner >= count) return fail("invalid link-order section index");
        if (file->sections[owner]) file->sections[owner]->dependents.push_back(section.get());
    }
    for (std::size_t index = 0; index < file->groups.size(); ++index) {
        for (const auto section : file->groups[index].members) {
            if (section < count && file->sections[section]) {
                file->sections[section]->group = static_cast<std::uint32_t>(index);
            }
        }
    }

    // Relocations.
    for (std::uint64_t index = 1; index < count; ++index) {
        const auto& header = headers[index];
        if (header.type != elf::sht_rel && header.type != elf::sht_rela) continue;
        if (header.info >= count) return fail("invalid relocation section");
        auto* target = file->sections[header.info].get();
        if (!target) continue;
        const bool rela = header.type == elf::sht_rela;
        const unsigned size = wide ? (rela ? 24 : 16) : (rela ? 12 : 8);
        if (header.entry_size != size) return fail("invalid relocation entry size");
        target->rela = rela;
        const auto entries = header.size / size;
        target->relocations.reserve(entries);
        for (std::uint64_t entry = 0; entry < entries; ++entry) {
            const auto at = header.offset + entry * size;
            assembler::Relocation relocation;
            std::uint64_t symbol = 0;
            if (wide) {
                relocation.offset = in.u64(at);
                if (file->object.machine == em_mips) {
                    symbol = in.u32(at + 8);
                    relocation.type = static_cast<std::uint32_t>(
                        in.u8(at + 15) | (in.u8(at + 14) << 8U) | (in.u8(at + 13) << 16U));
                } else {
                    const auto info = in.u64(at + 8);
                    symbol = info >> 32U;
                    relocation.type = static_cast<std::uint32_t>(info);
                }
                if (rela) relocation.addend = static_cast<std::int64_t>(in.u64(at + 16));
            } else {
                relocation.offset = in.u32(at);
                const auto info = in.u32(at + 4);
                symbol = info >> 8U;
                relocation.type = static_cast<std::uint32_t>(info & 0xffU);
                if (rela) {
                    relocation.addend = static_cast<std::int32_t>(static_cast<std::uint32_t>(in.u32(at + 8)));
                }
            }
            if (symbol >= file->symbols.size() && !(symbol == 0 && file->symbols.empty())) {
                return fail("relocation names a symbol outside the symbol table");
            }
            relocation.symbol = assembler::SymbolId{static_cast<std::uint32_t>(symbol)};
            target->relocations.push_back(relocation);
        }
    }
    for (auto& section : file->sections) {
        if (!section || section->name != ".cross.names") continue;
        if (!read_source_names(*file, *section, absolute_relocation)) return fail("invalid .cross.names table");
        section.reset();
    }
    for (const auto& symbol : file->symbols) {
        if (!symbol.named_definition() || symbol.shndx >= file->sections.size()) continue;
        if (auto* section = file->sections[symbol.shndx].get())
            section->source_names.emplace_back(symbol.source());
    }
    if (block_profiles == BlockProfiles::Read) {
        bool found = false;
        for (auto& section : file->sections) {
            if (section && probe_section(section->name)) {
                if (!read_probe_parts(*file, *section, absolute_relocation))
                    return fail("invalid sample probe map");
                if (section->name == sample::probe_identity_section) section.reset();
                continue;
            }
            if (!section || section->name != sample::block_profile_section ||
                section->flags != elf::shf_exclude) continue;
            read_block_profile(*file, *section, absolute_relocation);
            section.reset();
            found = true;
        }
        if (found) {
            for (auto& section : file->sections) {
                if (!section || section->block_profile.empty()) continue;
                auto& blocks = section->block_profile;
                std::ranges::sort(blocks, {}, &sample::BlockRange::offset);
                const auto overlaps = [](const auto& a, const auto& b) { return a.offset + a.size > b.offset; };
                if (std::adjacent_find(blocks.begin(), blocks.end(), overlaps) != blocks.end()) blocks.clear();
            }
        }
    }
    // Group identity comes from the relocation, not the relocated address.
    // This also accepts section symbols whose addend was rewritten by ld -r.
    for (auto& section : file->sections) {
        if (!section || section->name != ".cross.groups") continue;
        file->has_image_groups = true;
        if (section->type != elf::sht_progbits || section->flags != elf::shf_exclude ||
            section->alignment != (wide ? 8U : 4U) || section->data.size() < 16) {
            return fail("invalid .cross.groups section");
        }
        const Reader table(section->data, big);
        const std::uint64_t width = wide ? 8 : 4;
        // Partial links may concatenate independently emitted tables.
        std::uint64_t base = 0;
        while (base < section->data.size()) {
            if (!table.contains(base, 16) || table.u32(base) != 1) return fail("invalid .cross.groups header");
            const auto groups = table.u32(base + 4);
            const auto entries = table.u32(base + 8);
            const auto strings = base + table.u32(base + 12);
            const auto entries_start = (base + 16 + groups * 4 + width - 1) / width * width;
            const auto end = entries_start + entries * width * 2;
            if (!table.contains(base + 16, groups * 4) || end > strings ||
                strings > section->data.size()) return fail("invalid .cross.groups bounds");
            std::vector<std::string> group_names;
            auto next = strings;
            for (std::uint64_t index = 0; index < groups; ++index) {
                const auto name_at = strings + table.u32(base + 16 + index * 4);
                if (name_at >= section->data.size()) return fail("invalid .cross.groups name");
                auto stop = name_at;
                while (stop < section->data.size() && section->data[stop] != 0) ++stop;
                if (stop == section->data.size() || stop == name_at) return fail("invalid .cross.groups name");
                group_names.emplace_back(reinterpret_cast<const char*>(section->data.data() + name_at),
                                         static_cast<std::size_t>(stop - name_at));
                file->image_groups.push_back(group_names.back());
                next = std::max(next, stop + 1);
            }
            for (std::uint64_t index = 0; index < entries; ++index) {
                const auto at = entries_start + index * width * 2;
                const auto group = table.u32(at);
                if (group >= group_names.size()) return fail("invalid .cross.groups group index");
                const auto relocation = std::find_if(section->relocations.begin(), section->relocations.end(),
                    [&](const auto& entry) { return entry.offset == at + width; });
                if (relocation == section->relocations.end()) return fail("missing .cross.groups relocation");
                if (relocation->type != absolute_relocation) return fail("invalid .cross.groups relocation");
                if (relocation->symbol.value >= file->symbols.size()) return fail("invalid .cross.groups section reference");
                const auto& symbol = file->symbols[relocation->symbol.value];
                if (symbol.shndx == 0 || symbol.shndx >= file->sections.size() ||
                    !file->sections[symbol.shndx]) return fail("invalid .cross.groups section reference");
                auto& grouped = *file->sections[symbol.shndx];
                if (!grouped.image_group.empty()) return fail("duplicate .cross.groups section entry");
                grouped.image_group = group_names[group];
            }
            base = (next + width - 1) / width * width;
            if (next == section->data.size()) break;
        }
        section.reset();
    }
    if (file->has_image_groups) {
        for (std::size_t i = 0; i < count; ++i)
            if (file->sections[i]) group_descriptors(*file, i);
    }
    return file;
}

std::unique_ptr<InputFile> read_probe_image(const std::filesystem::path& path, std::vector<ProbeSite>& sites,
                                            Diagnostics& diagnostics) {
    const auto text = read_input_file(path, "linked image", diagnostics);
    if (!text) return nullptr;
    const std::vector<std::uint8_t> bytes(text->begin(), text->end());
    auto file = read_object(bytes, path.string(), {}, ElfRead::Any, BlockProfiles::Ignore, 0, diagnostics);
    if (!file) return nullptr;
    const Reader header(bytes, file->object.big_endian);
    if (header.u16(16) != 2 && header.u16(16) != 3) {
        diagnostics.command_error("sample probes require a linked ELF image");
        return nullptr;
    }
    bool mapped = false;
    for (const auto& section : file->sections) {
        if (!section || section->name != sample::probe_map_section) continue;
        mapped = true;
        if (section->alloc() || !section->relocations.empty() ||
            !read_probe_anchors(*file, *section, [&](std::uint64_t, std::uint64_t pc, sample::ProbeAnchor anchor) {
                // A discarded text section can leave a debug relocation tombstone.
                if (std::ranges::any_of(file->sections, [&](const auto& code) {
                        return code && code->alloc() && (code->flags & elf::shf_execinstr) &&
                               pc - code->input_address < code->size &&
                               anchor.size <= code->size - (pc - code->input_address);
                    })) sites.push_back({pc, std::move(anchor)});
            })) {
            diagnostics.command_error("invalid sample probe map in '" + file->path + "'");
            return nullptr;
        }
    }
    if (mapped) return file;
    diagnostics.command_error("no sample probe map in '" + file->path + "'");
    return nullptr;
}

std::optional<Archive> read_archive(std::vector<std::uint8_t> bytes, std::string path,
                                    Diagnostics& diagnostics) {
    Archive archive;
    archive.path = std::move(path);
    archive.bytes = std::move(bytes);
    const auto& data = archive.bytes;
    const auto fail = [&](std::string_view message) -> std::optional<Archive> {
        diagnostics.command_error(archive.path + ": " + std::string(message));
        return std::nullopt;
    };
    std::string long_names;
    std::vector<std::pair<std::string, std::uint64_t>> index;
    // The member index of each member header offset.
    std::unordered_map<std::uint64_t, std::size_t> members;
    bool has_index = false;
    std::size_t at = 8;
    while (at < data.size()) {
        if (at + 60 > data.size()) return fail("truncated archive member header");
        const auto* header = reinterpret_cast<const char*>(data.data() + at);
        if (header[58] != '`' || header[59] != '\n') return fail("invalid archive member header");
        const std::string_view raw_name(header, 16);
        const auto size = parse_decimal(trim(std::string_view(header + 48, 10)));
        const auto body = at + 60;
        if (size > data.size() - body) return fail("truncated archive member");
        const Reader big_endian(data, true);
        if (raw_name.starts_with("/               ") || raw_name.starts_with("/SYM64/")) {
            // Microsoft's second linker member uses little-endian member
            // offsets and one-based 16-bit indices into that array.
            const bool second = has_index && !raw_name.starts_with("/SYM64/");
            const bool wide = raw_name.starts_with("/SYM64/");
            const unsigned word = wide ? 8 : 4;
            if (size < word) return fail("invalid archive symbol index");
            const Reader little(data, false);
            std::uint64_t entries = body + word;
            auto symbols = big_endian.integer(body, word);
            const auto count = little.u32(body);
            if (second) {
                if (size < 8 || count > (size - 8) / 4) return fail("invalid archive member index");
                symbols = little.u32(entries + 4 * count);
                entries += 4 * count + 4;
                index.clear();
            }
            const auto width = second ? 2 : word;
            if (symbols > (body + size - entries) / width) return fail("invalid archive symbol index");
            auto names = entries + symbols * width;
            for (std::uint64_t symbol = 0; symbol < symbols; ++symbol) {
                const auto at_index = entries + symbol * width;
                const auto slot = second ? little.u16(at_index) : 0;
                if (second && (!slot || slot > count)) return fail("invalid archive member index");
                const auto offset = second ? little.u32(body + 4 * slot) : big_endian.integer(at_index, word);
                const auto* begin = reinterpret_cast<const char*>(data.data() + names);
                const auto limit = body + size - names;
                const auto length = strnlen(begin, static_cast<std::size_t>(limit));
                if (length == limit) return fail("invalid archive symbol index");
                index.emplace_back(std::string(begin, length), offset);
                names += length + 1;
            }
            has_index = true;
        } else if (raw_name.starts_with("//              ")) {
            long_names.assign(reinterpret_cast<const char*>(data.data() + body), size);
        } else {
            std::string name;
            if (raw_name.starts_with("/") && raw_name.size() > 1 &&
                std::isdigit(static_cast<unsigned char>(raw_name[1]))) {
                const auto offset = parse_decimal(raw_name.substr(1));
                if (offset >= long_names.size()) return fail("invalid archive member name");
                const auto end = long_names.find_first_of("/\n\0", offset, 3);
                name = long_names.substr(offset, end == std::string::npos ? end : end - offset);
            } else {
                name = trim(raw_name);
                if (name.size() > 1 && name.back() == '/') name.pop_back();
            }
            members[at] = archive.members.size();
            archive.members.push_back({std::move(name), body, static_cast<std::size_t>(size), false});
        }
        at = body + size + (size & 1U);
    }
    if (!archive.members.empty() && !has_index) {
        return fail("archive has no symbol index; run ranlib to add one");
    }
    for (const auto& [name, header] : index) {
        const auto member = members.find(header);
        if (member == members.end()) return fail("archive symbol index names no member");
        archive.symbols.emplace_back(name, member->second);
    }
    return archive;
}

std::unique_ptr<InputFile> binary_object(std::vector<std::uint8_t> bytes, std::string path,
                                         const assembler::ObjectInfo& object) {
    auto file = std::make_unique<InputFile>();
    file->path = std::move(path);
    file->object = object;
    file->raw = true;
    auto section = std::make_unique<InputSection>();
    section->file = file.get();
    section->name = ".data";
    section->flags = elf::shf_alloc | elf::shf_write;
    section->size = bytes.size();
    section->data = std::move(bytes);
    std::string stem = "_binary_";
    for (const char c : file->path) {
        stem += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    }
    const auto size = section->size;
    file->symbols.push_back({});
    file->symbols.push_back({stem + "_start", 0, 0, elf::stt_notype, elf::stb_global, 0, 1, nullptr});
    file->symbols.push_back({stem + "_end", size, 0, elf::stt_notype, elf::stb_global, 0, 1, nullptr});
    file->symbols.push_back({stem + "_size", size, 0, elf::stt_notype, elf::stb_global, 0, 0xfff1, nullptr});
    file->sections.resize(2);
    file->sections[1] = std::move(section);
    return file;
}

} // namespace cross::linker
