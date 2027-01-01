// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"
#include "linker/reader.hpp"
#include "assembler/coff_writer.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <fstream>

namespace cross::linker {
namespace {

namespace coff = assembler::coff;
constexpr assembler::ObjectInfo amd64{true, false, coff_amd64, true, assembler::Format::Coff};
constexpr std::uint32_t shn_abs = 0xfff1;
constexpr std::uint32_t shn_common = 0xfff2;
constexpr std::uint32_t scn_lnk_nreloc_ovfl = 0x01000000;

std::string machine_error(std::uint64_t machine) {
    return "unsupported COFF machine " + std::to_string(machine) + " (expected AMD64)";
}

std::string_view field(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return {};
    const auto* begin = reinterpret_cast<const char*>(bytes.data());
    return {begin, strnlen(begin, bytes.size())};
}

bool decimal(std::string_view text, unsigned& number) {
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, number);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool directives(std::string_view text, InputFile& file) {
    while (!text.empty()) {
        const auto start = text.find_first_not_of(" \t\r\n");
        if (start == text.npos) break;
        text.remove_prefix(start);
        bool quoted = false;
        std::string word;
        while (!text.empty()) {
            const char c = text.front();
            text.remove_prefix(1);
            if (c == '"') quoted = !quoted;
            else if (!quoted && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) break;
            else word += c;
        }
        if (word.empty() || (word.front() != '-' && word.front() != '/')) continue;
        word.erase(0, 1);
        for (auto& c : word) {
            if (c == ':') break;
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        }
        if (!word.starts_with("aligncomm:")) {
            file.directives.push_back(std::move(word));
            continue;
        }
        auto comma = word.rfind(',');
        unsigned power{};
        if (quoted || comma == word.npos || comma <= 10 ||
            !decimal(std::string_view(word).substr(comma + 1), power) || power > 31) return false;
        file.common_alignments.emplace_back(word.substr(10, comma - 10), 1U << power);
    }
    return true;
}

struct SectionInfo {
    bool comdat{};
    std::uint8_t selection{};
    std::uint32_t parent{};
    std::uint32_t key{};
};

// Resolve the association graph before selection. Some assemblers emit
// the child before its parent, or associate several levels of sections.
bool groups(InputFile& file, std::vector<SectionInfo>& info) {
    for (std::uint32_t i = 1; i < info.size(); ++i) {
        auto& item = info[i];
        if (!item.comdat || !file.sections[i]) continue;
        if (!item.selection || item.selection > coff::comdat_select_newest) return false;
        if (item.selection == coff::comdat_select_associative) continue;
        file.sections[i]->group = static_cast<std::uint32_t>(file.groups.size());
        auto& group = file.groups.emplace_back();
        group.comdat = true;
        group.selection = item.selection;
        group.symbol = item.key;
        // GNU linkonce sections and some unwind tables have no external key.
        group.signature = item.key ? file.symbols[item.key].name : file.sections[i]->name;
        group.members.push_back(i);
    }
    for (std::uint32_t i = 1; i < info.size(); ++i) {
        if (!file.sections[i] || info[i].selection != coff::comdat_select_associative) continue;
        auto parent = info[i].parent;
        std::vector<std::uint32_t> path;
        while (parent && parent < info.size() && info[parent].selection == coff::comdat_select_associative) {
            if (!file.sections[parent] || !info[parent].parent) return false;
            path.push_back(parent);
            const auto next = info[parent].parent;
            info[parent].parent = 0;
            parent = next;
        }
        if (!parent || parent >= info.size() || !file.sections[parent]) return false;
        for (auto child : path) info[child].parent = parent;
        auto& index = file.sections[parent]->group;
        if (!index) {
            index = static_cast<std::uint32_t>(file.groups.size());
            file.groups.emplace_back().members.push_back(parent);
        }
        file.sections[i]->group = index;
        file.groups[*index].members.push_back(i);
    }
    return true;
}

} // namespace

bool is_short_import(std::span<const std::uint8_t> bytes) {
    const Reader in(bytes, false);
    return bytes.size() >= 4 && in.u32(0) == 0xffff0000;
}

bool is_coff(std::span<const std::uint8_t> bytes) {
    if (is_short_import(bytes)) return true;
    if (bytes.size() < 2) return false;
    const Reader in(bytes, false);
    const auto machine = in.u16(0);
    if (machine == coff_amd64 || machine == 0x14c || machine == 0xaa64 || machine == 0x1c4) return true;
    // Other machines still get a machine diagnostic, not a script parse.
    return bytes.size() >= 20 && in.u16(16) == 0 && in.u16(2) && in.contains(20, 40 * in.u16(2));
}

std::unique_ptr<InputFile> read_coff(std::span<const std::uint8_t> bytes, std::string path,
                                     std::string member, const Target* target, Diagnostics& diagnostics,
                                     bool partial) {
    auto file = std::make_unique<InputFile>();
    file->path = std::move(path);
    file->member = std::move(member);
    const auto fail = [&](std::string_view message) -> std::unique_ptr<InputFile> {
        diagnostics.command_error(file->name() + ": " + std::string(message));
        return nullptr;
    };
    const Reader in(bytes, false);
    if (!in.contains(0, 20)) return fail("truncated COFF header");
    if (in.u16(0) != coff_amd64) return fail(machine_error(in.u16(0)));
    if (in.u16(16) || (in.u16(18) & 2)) return fail("expected a relocatable COFF object");
    file->object = amd64;
    file->timestamp = static_cast<std::uint32_t>(in.u32(4));
    const auto count = in.u16(2);
    const auto table = in.u32(8);
    const auto symbols = in.u32(12);
    if (count >= 0xff00 || !in.contains(20, 40 * count)) return fail("invalid COFF section table");
    if ((symbols && !table) || !in.contains(table, 18 * symbols)) return fail("invalid COFF symbol table");
    const auto strings = table + 18 * symbols;
    const auto length = table && in.contains(strings, 4) ? in.u32(strings) : 0;
    if (length && (length < 4 || !in.contains(strings, length))) return fail("invalid COFF string table");
    const auto name_at = [&](std::uint64_t offset) -> std::string_view {
        if (offset < 4 || offset >= length) return {};
        const auto name = field(bytes.subspan(strings + offset, length - offset));
        return name.size() == length - offset ? std::string_view{} : name;
    };

    std::vector<SectionInfo> info(count + 1);
    file->sections.resize(count + 1);
    for (std::uint32_t i = 1; i <= count; ++i) {
        const auto at = 20 + (i - 1) * 40;
        auto name = field(bytes.subspan(at, 8));
        if (name.starts_with('/')) {
            unsigned offset{};
            if (!decimal(name.substr(1), offset)) return fail("invalid COFF section name offset");
            name = name_at(offset);
        }
        if (name.empty()) return fail("invalid COFF section name");
        const auto flags = in.u32(at + 36);
        const auto size = in.u32(at + 16);
        const auto raw = in.u32(at + 20);
        const bool bss = flags & coff::scn_cnt_uninitialized_data;
        if (!bss && size && (!raw || !in.contains(raw, size))) return fail("invalid COFF section contents");
        if (name == ".drectve") {
            if (bss || (size && !directives(field(bytes.subspan(raw, size)), *file)))
                return fail("invalid -aligncomm: directive");
            if (!partial) continue;
        }
        if (!partial && (flags & (coff::scn_lnk_info | coff::scn_lnk_remove))) continue;
        auto section = std::make_unique<InputSection>();
        section->file = file.get();
        section->name = name;
        section->characteristics = static_cast<std::uint32_t>(flags);
        if (name == ".drectve") section->keep = true;
        section->size = size;
        const auto alignment = (flags & coff::scn_align_mask) >> 20;
        if (alignment == 15) return fail("invalid COFF section alignment");
        section->alignment = alignment ? 1U << (alignment - 1) : 16;
        if (!name.starts_with(".debug")) section->flags |= elf::shf_alloc;
        if (flags & coff::scn_mem_write) section->flags |= elf::shf_write;
        if (flags & (coff::scn_mem_execute | coff::scn_cnt_code)) section->flags |= elf::shf_execinstr;
        if (bss) section->type = elf::sht_nobits;
        else if (target && size) {
            const auto data = bytes.subspan(raw, size);
            section->data.assign(data.begin(), data.end());
        }
        info[i].comdat = flags & coff::scn_lnk_comdat;
        file->sections[i] = std::move(section);
    }

    // Reserve zero for the engine's null symbol. Keep auxiliary slots so
    // that relocations and weak defaults need only add one to their index.
    file->symbols.resize(symbols + 1);
    for (std::uint32_t i = 1; i <= symbols;) {
        const auto at = table + (i - 1ULL) * 18;
        const auto aux = in.u8(at + 17);
        if (aux > symbols - i) return fail("truncated COFF auxiliary symbol");
        auto& entry = file->symbols[i];
        const auto storage = in.u8(at + 16);
        const auto section = static_cast<std::uint32_t>(in.u16(at + 12));
        const auto index = i;
        i += 1 + aux;
        if (storage == coff::sym_class_file) {
            entry.type = elf::stt_file;
            entry.shndx = shn_abs;
            entry.name = field(bytes.subspan(at + 18, 18 * aux));
            continue;
        }
        if (section == 0xfffe) continue;
        if (section > count && section != 0xffff) return fail("invalid COFF symbol section");
        entry.name = in.u32(at) ? field(bytes.subspan(at, 8)) : name_at(in.u32(at + 4));
        if (entry.name.empty()) return fail("invalid COFF symbol name");
        entry.shndx = section == 0xffff ? shn_abs : section;
        entry.value = in.u32(at + 8);
        if (in.u16(at + 14) & 0x20) entry.type = elf::stt_func;
        if (storage == coff::sym_class_external) {
            entry.binding = elf::stb_global;
            if (!section && entry.value) {
                entry.shndx = shn_common;
                entry.size = entry.value;
                entry.value = std::min<std::uint64_t>(std::bit_ceil(entry.size), 4);
            } else if (section && section <= count && !info[section].key) info[section].key = index;
        } else if (storage == coff::sym_class_weak_external) {
            if (section || aux != 1 || in.u32(at + 18) >= symbols) return fail("invalid COFF weak external");
            const auto search = in.u32(at + 22);
            if (search < 1 || search > 3) return fail("unsupported COFF weak external search");
            entry.binding = search == 2 ? elf::stb_global : elf::stb_weak;
            entry.weak_search = static_cast<std::uint8_t>(search);
            entry.weak_default = static_cast<std::uint32_t>(in.u32(at + 18) + 1);
        } else if (storage == coff::sym_class_static && section && section <= count && aux &&
                   !entry.value && entry.type == elf::stt_notype) {
            entry.type = elf::stt_section;
            if (info[section].comdat) {
                info[section].selection = in.u8(at + 32);
                info[section].parent = static_cast<std::uint32_t>(in.u16(at + 30));
            }
        }
        if (entry.shndx && entry.shndx <= count && file->sections[section] && entry.named_definition())
            file->sections[section]->source_names.push_back(entry.name);
    }
    if (!target) return file;
    if (!groups(*file, info)) return fail("invalid COFF COMDAT selection or association");
    for (std::uint32_t i = 1; i <= count; ++i) {
        if (!file->sections[i]) continue;
        auto& section = *file->sections[i];
        const auto at = 20 + (i - 1) * 40;
        auto entries = in.u16(at + 32);
        auto start = in.u32(at + 24);
        if (in.u32(at + 36) & scn_lnk_nreloc_ovfl) {
            if (entries != 0xffff || !start || !in.contains(start, 10) || !in.u32(start))
                return fail("invalid COFF relocation overflow count");
            entries = in.u32(start) - 1;
            start += 10;
        }
        if (!entries) continue;
        if (!start || !in.contains(start, entries * 10)) return fail("invalid COFF relocation table");
        const Reader data(section.data, false);
        section.rela = true;
        for (auto r = start; r < start + 10 * entries; r += 10) {
            const auto type = static_cast<std::uint16_t>(in.u16(r + 8));
            if (type == 0) continue; // IMAGE_REL_AMD64_ABSOLUTE is padding.
            const auto offset = in.u32(r);
            const auto symbol = in.u32(r + 4) + 1;
            if (symbol > symbols || file->symbols[symbol].name.empty()) return fail("invalid COFF relocation symbol");
            const auto kind = target->coff_relocation(type);
            if (!kind) return fail("unsupported COFF relocation " + std::to_string(type) + " in " + section.name);
            if (!data.contains(offset, kind->width)) return fail("COFF relocation outside " + section.name);
            const auto bits = data.integer(offset, kind->width);
            const std::int64_t addend = kind->width == 4 ? static_cast<std::int32_t>(bits)
                                                        : static_cast<std::int64_t>(bits);
            section.relocations.push_back({offset, partial ? type : kind->type, {static_cast<std::uint32_t>(symbol)},
                                           addend + kind->bias});
        }
    }
    return file;
}

namespace {

bool exact_match(const InputSection& a, const InputSection& b) {
    if (a.size != b.size || a.data != b.data || a.relocations.size() != b.relocations.size()) return false;
    for (std::size_t i = 0; i < a.relocations.size(); ++i) {
        const auto& lhs = a.relocations[i];
        const auto& rhs = b.relocations[i];
        if (lhs.offset != rhs.offset || lhs.type != rhs.type ||
            a.file->symbols[lhs.symbol.value].name != b.file->symbols[rhs.symbol.value].name) return false;
    }
    return true;
}

void discard_group(InputSection& loser, InputSection& winner) {
    auto& file = *loser.file;
    const auto& kept = winner.file->groups[*winner.group];
    for (auto member : file.groups[*loser.group].members) {
        auto& section = *file.sections[member];
        section.discarded = true;
        if (&section == &loser) section.replacement = &winner;
        else for (auto index : kept.members) {
            auto* other = winner.file->sections[index].get();
            if (other->name == section.name) {
                section.replacement = other;
                break;
            }
        }
    }
    // Only a pre-existing group has definitions to withdraw.
    if (file.input_id >= winner.file->input_id) return;
    for (const auto& entry : file.symbols) {
        auto* symbol = entry.global;
        if (!symbol || symbol->file != &file || !symbol->section || symbol->section->group != loser.group)
            continue;
        symbol->kind = Symbol::Kind::Undefined;
        symbol->section = nullptr;
    }
}

} // namespace

void Link::select_coff_groups(InputFile& file) {
    for (const auto& group : file.groups) {
        if (!group.comdat) continue;
        auto& leader = *file.sections[group.members.front()];
        auto& previous = coff_groups_[group.signature];
        if (!previous) {
            previous = &leader;
            continue;
        }
        const auto error = [&](std::string_view why) {
            diagnostics_.command_error(file.name() + ": COMDAT '" + group.signature + "' " +
                                       std::string(why) + " (first in " + previous->file->name() + ")");
        };
        const auto selection = previous->file->groups[*previous->group].selection;
        bool replace = false;
        if (selection != group.selection) error("has conflicting selections");
        else switch (selection) {
        case coff::comdat_select_noduplicates: error("does not allow duplicates"); break;
        case coff::comdat_select_same_size:
            if (leader.size != previous->size) error("has different sizes");
            break;
        case coff::comdat_select_exact_match:
            if (!exact_match(leader, *previous)) error("does not match exactly");
            break;
        case coff::comdat_select_largest: replace = leader.size > previous->size; break;
        case coff::comdat_select_newest: replace = file.timestamp > previous->file->timestamp; break;
        }
        if (replace) {
            discard_group(*previous, leader);
            previous = &leader;
        } else discard_group(leader, *previous);
    }
}

void Link::finish_coff_symbols() {
    // Extract data imports before GC. Retarget just the pointer fields,
    // leaving direct uses of the same name for the undefined-symbol check.
    const auto pointer = target_->coff_relocation(1);
    for (std::size_t i = 0; i < files_.size(); ++i) {
        auto& file = *files_[i];
        for (auto& section : file.sections) {
            if (!section || !section->included() || !section->name.starts_with(".rdata$.refptr.")) continue;
            for (auto& rel : section->relocations) {
                if (!pointer || rel.type != pointer->type) continue;
                auto* symbol = file.symbols[rel.symbol.value].global;
                if (!symbol || symbol->defined() || symbol->weak) continue;
                auto* cell = find("__imp_" + symbol->name);
                if (!cell) continue;
                reference(*cell, false, &file);
                if (!cell->defined() || !cell->section || cell->section->name != ".idata$5") continue;
                rel.symbol.value = static_cast<std::uint32_t>(file.symbols.size());
                auto& alias = file.symbols.emplace_back();
                alias.global = cell;
                alias.name = cell->name;
                alias.indirect = true;
            }
        }
    }
    for (const auto& file : files_) {
        for (const auto& [name, alignment] : file->common_alignments) {
            if (auto* entry = find(name); entry && entry->kind == Symbol::Kind::Common)
                entry->common_alignment = std::max<std::uint64_t>(entry->common_alignment, alignment);
        }
    }
    allocate_commons();

    // A weak external is an alternative name. Look up the final definition
    // of its default only after strong symbols and archive members settle.
    struct Default { InputFile* file; const FileSymbol* entry; };
    std::unordered_map<Symbol*, Default> defaults;
    for (const auto& file : files_) {
        for (const auto& entry : file->symbols) {
            if (!entry.weak_default || !entry.global || entry.global->defined()) continue;
            const auto& fallback = file->symbols[entry.weak_default];
            if (fallback.name.empty()) {
                diagnostics_.command_error(file->name() + ": invalid COFF weak default for '" + entry.name + "'");
                continue;
            }
            defaults.try_emplace(entry.global, file.get(), &fallback);
        }
    }
    for (auto& symbol : symbols_) {
        if (!defaults.contains(&symbol)) continue;
        auto fallback = defaults.at(&symbol);
        std::size_t depth = 0;
        while (defaults.contains(fallback.entry->global) && ++depth <= defaults.size())
            fallback = defaults.at(fallback.entry->global);
        if (depth > defaults.size()) {
            diagnostics_.command_error("circular COFF weak external '" + symbol.name + "'");
            return;
        }
        if (const auto* target = fallback.entry->global) {
            if (!target->defined()) {
                symbol.weak = false;
                continue;
            }
            symbol.value = target->value;
            symbol.section = target->section;
            symbol.file = target->file;
            symbol.size = target->size;
            symbol.type = target->type;
        } else {
            auto* file = fallback.file;
            symbol.file = file;
            symbol.value = fallback.entry->value;
            const auto index = fallback.entry->shndx;
            symbol.section = index < file->sections.size() ? file->sections[index].get() : nullptr;
            symbol.type = fallback.entry->type;
        }
        symbol.kind = Symbol::Kind::Defined;
        symbol.weak = true;
        // A source selector (including KEEP) sees the resolved alias on
        // its default's section just as it would an ordinary definition.
        if (symbol.section) symbol.section->source_names.push_back(symbol.name);
    }
}

bool Link::add_import(std::span<const std::uint8_t> bytes, const std::string& path,
                      const std::string& member, const std::string& group) {
    const Reader in(bytes, false);
    const auto fail = [&](const std::string& message) {
        diagnostics_.command_error(path + (member.empty() ? "" : "(" + member + ")") + ": " + message);
        return false;
    };
    if (!in.contains(0, 20)) return fail("truncated COFF import header");
    if (in.u16(6) != coff_amd64) return fail(machine_error(in.u16(6)));
    if (in.u16(4) != 0) return fail("unsupported anonymous COFF object version");
    const auto size = in.u32(12);
    const auto hint = in.u16(16);
    const auto type = in.u16(18) & 3;
    const auto style = (in.u16(18) >> 2) & 7;
    if (!in.contains(20, size) || type > 2 || style > 4) return fail("invalid COFF short import");
    auto strings = bytes.subspan(20, size);
    const auto take = [&]() -> std::string {
        const auto name = field(strings);
        if (name.size() == strings.size()) return {};
        strings = strings.subspan(name.size() + 1);
        return std::string(name);
    };
    const auto name = take();
    const auto dll = take();
    auto imported = style == 4 ? take() : name;
    if (style == 2 || style == 3) {
        if (imported.starts_with('_') || imported.starts_with('@') || imported.starts_with('?'))
            imported.erase(0, 1);
        if (style == 3) {
            if (const auto at = imported.find('@'); at != imported.npos) imported.resize(at);
        }
    }
    if (name.empty() || dll.empty() || imported.empty()) return fail("invalid COFF import name");

    // Keep one contiguous pair of null-terminated arrays per DLL, even
    // when the archive index interleaves requests for different DLLs.
    auto& file = import_files_[{group, dll}];
    const auto append = [&](std::string section_name, unsigned alignment, bool code = false) {
        auto part = std::make_unique<InputSection>();
        part->file = file;
        part->name = std::move(section_name);
        part->image_group = group;
        part->flags = elf::shf_alloc | (code ? elf::shf_execinstr : elf::shf_write);
        part->alignment = alignment;
        part->rela = true;
        const auto index = static_cast<std::uint32_t>(file->sections.size());
        if (!code) {
            part->group = 0;
            file->groups.front().members.push_back(index);
        }
        file->sections.push_back(std::move(part));
        return index;
    };
    const auto label = [&](std::uint32_t index, std::uint64_t offset, std::string external = {}) {
        const auto id = assembler::SymbolId{static_cast<std::uint32_t>(file->symbols.size())};
        auto& entry = file->symbols.emplace_back();
        auto& section = *file->sections[index];
        entry.shndx = index;
        entry.value = offset;
        if (external.empty()) {
            entry.type = elf::stt_section;
            entry.name = section.name;
        } else {
            entry.binding = elf::stb_global;
            entry.type = (section.flags & elf::shf_execinstr) ? elf::stt_func : elf::stt_object;
            entry.name = std::move(external);
            section.source_names.push_back(entry.name);
        }
        return id;
    };
    enum : std::uint32_t { directory = 1, lookup, iat, names, library };
    if (!file) {
        auto created = std::make_unique<InputFile>();
        file = created.get();
        file->path = path;
        file->member = member;
        file->fallback_group = group;
        file->object = amd64;
        file->sections.resize(1);
        file->symbols.resize(1);
        file->groups.emplace_back();
        append(".idata$2", 4);
        append(".idata$4", 8);
        append(".idata$5", 8);
        append(".idata$6", 2);
        append(".idata$7", 2);
        auto& header = *file->sections[directory];
        header.data.resize(20);
        header.size = 20;
        header.relocations = {{0, image_relative32, label(lookup, 0)},
                              {12, image_relative32, label(library, 0)},
                              {16, image_relative32, label(iat, 0)}};
        auto& filename = *file->sections[library];
        filename.data.assign(dll.begin(), dll.end());
        filename.data.push_back(0);
        filename.size = filename.data.size();
        if (!add_file(std::move(created))) {
            file = nullptr;
            return false;
        }
    }

    const auto first = file->symbols.size();
    assembler::SymbolId hint_name;
    if (style != 0) {
        auto& table = *file->sections[names];
        hint_name = label(names, table.size);
        table.data.push_back(static_cast<std::uint8_t>(hint));
        table.data.push_back(static_cast<std::uint8_t>(hint >> 8));
        table.data.insert(table.data.end(), imported.begin(), imported.end());
        table.data.push_back(0);
        if (table.data.size() % 2) table.data.push_back(0);
        table.size = table.data.size();
    }
    const auto size_before = file->sections[iat]->size;
    const auto offset = size_before ? size_before - 8 : 0; // Overwrite the previous terminator.
    for (auto index : {lookup, iat}) {
        auto& table = *file->sections[index];
        table.data.resize(offset + 16);
        if (style != 0) table.relocations.push_back({offset, image_relative32, hint_name});
        else {
            table.data[offset] = static_cast<std::uint8_t>(hint);
            table.data[offset + 1] = static_cast<std::uint8_t>(hint >> 8);
            table.data[offset + 7] = 0x80;
        }
        table.size = table.data.size();
    }
    const auto cell = label(iat, offset, "__imp_" + name);
    if (type == 0) {
        const auto code = append(".text", 2, true);
        label(code, 0, name);
        target_->import_thunk(*file->sections[code], cell);
    }
    add_symbols(*file, first);
    return true;
}

// Each AMD64 RUNTIME_FUNCTION is three RVAs. Reverse the edge from the
// first field: live code keeps its record and that record's unwind info.
void Link::index_pdata(Pdata& tables) {
    for (auto* section : included_sections()) {
        if (section->name != ".pdata" && !section->name.starts_with(".pdata$") &&
            !section->name.starts_with(".pdata.")) continue;
        if (section->nobits() || section->size % 12) {
            diagnostics_.command_error(section->location(0) + ": invalid AMD64 .pdata size");
            continue;
        }
        auto& owners = tables.owners[section];
        owners.resize(section->size / 12);
        for (const auto& rel : section->relocations) {
            if (rel.offset % 12 == 0)
                owners[rel.offset / 12] = defining_section(*section->file, rel.symbol.value);
        }
        // Records without a symbolic start have no collectible owner.
        for (auto* owner : owners) tables.edges[owner].push_back(section);
        for (const auto& rel : section->relocations) {
            if (rel.offset % 12 != 0)
                tables.edges[owners[rel.offset / 12]].push_back(defining_section(*section->file, rel.symbol.value));
        }
    }
}

void Link::prune_pdata(const Pdata& tables) {
    for (const auto& [section, owners] : tables.owners) {
        if (!section->included()) continue;
        const auto removed = [&](std::size_t row) { return owners[row] && !owners[row]->included(); };
        std::vector<std::size_t> offsets;
        std::size_t size = 0;
        for (std::size_t i = 0; i < owners.size(); ++i) {
            offsets.push_back(size);
            if (removed(i)) continue;
            if (size != i * 12) std::memmove(section->data.data() + size, section->data.data() + i * 12, 12);
            size += 12;
        }
        if (size == section->size) continue;
        offsets.push_back(size);
        std::erase_if(section->relocations, [&](const auto& rel) { return removed(rel.offset / 12); });
        for (auto& rel : section->relocations) rel.offset = offsets[rel.offset / 12] + rel.offset % 12;
        for (auto& entry : section->file->symbols) {
            if (entry.shndx >= section->file->sections.size() ||
                section->file->sections[entry.shndx].get() != section || entry.value > section->size) continue;
            entry.value = offsets[entry.value / 12] + entry.value % 12;
            if (entry.global && entry.global->section == section) entry.global->value = entry.value;
        }
        section->data.resize(size);
        section->size = size;
    }
}

bool Link::write_coff_object() {
    using assembler::CoffSection;
    using assembler::CoffSymbol;
    const auto fail = [&](const std::string& text) {
        diagnostics_.command_error(text);
        return false;
    };
    if (!import_files_.empty()) return fail("COFF -r requires ordinary object files");
    if (options_.script || script_.images) return fail("COFF -r does not support a section script");
    if (options_.gc_sections) {
        if (!options_.keep_exported && !gc_root_defined()) return fail("--gc-sections requires a defined symbol root specified by -e or -u");
        collect_garbage();
    }

    // Keep contributions separate, including same-name sections. This
    // preserves in-place addends, COMDAT keys and later $ sorting.
    const auto inputs = included_sections();
    if (inputs.size() > 32767) return fail("more than 32767 COFF sections");
    std::vector<CoffSection> parts;
    std::map<const InputSection*, std::uint16_t> numbers;
    for (auto* input : inputs) {
        auto& part = parts.emplace_back();
        part.name = input->name;
        part.alignment = input->alignment;
        part.size = input->size;
        part.data = input->data;
        part.characteristics = input->characteristics & ~(coff::scn_align_mask | scn_lnk_nreloc_ovfl);
        part.number = static_cast<std::uint16_t>(parts.size());
        numbers[input] = part.number;
    }

    std::vector<CoffSymbol> table;
    std::map<const InputSection*, std::uint32_t> section_symbols;
    std::map<const FileSymbol*, std::uint32_t> local;
    std::map<const Symbol*, std::uint32_t> global;
    const auto add = [&](CoffSymbol entry) {
        const auto id = static_cast<std::uint32_t>(table.size());
        table.push_back(std::move(entry));
        return id;
    };
    for (auto* input : inputs) {
        auto& part = parts[numbers.at(input) - 1];
        const auto number = static_cast<std::int16_t>(part.number);
        CoffSymbol section{part.name, 0, number, 0, coff::sym_class_static};
        section.section_definition = part.number - 1;
        section.aux.emplace_back();
        section_symbols[input] = add(std::move(section));
        if (!input->group) continue;
        const auto& group = input->file->groups[*input->group];
        const auto* leader = input->file->sections[group.members.front()].get();
        if (input != leader) {
            part.selection = coff::comdat_select_associative;
            if (!numbers.contains(leader)) return fail("missing COFF associative section leader");
            part.associated = numbers.at(leader);
        } else {
            part.selection = group.selection;
            if (group.symbol) {
                const auto& key = input->file->symbols[group.symbol];
                global[key.global] = add({key.name, static_cast<std::uint32_t>(key.value), number,
                    static_cast<std::uint16_t>(key.type == elf::stt_func ? 32 : 0), coff::sym_class_external});
            }
        }
    }
    std::map<const Symbol*, std::pair<const InputFile*, const FileSymbol*>> weak;
    for (const auto& file : files_) {
        for (const auto& entry : file->symbols) {
            if (entry.name.empty()) continue;
            if (entry.global) {
                if (entry.weak_default) weak.try_emplace(entry.global, file.get(), &entry);
                continue;
            }
            if (entry.type == elf::stt_file) {
                CoffSymbol record{".file", 0, -2, 0, coff::sym_class_file};
                for (std::size_t at = 0; at < entry.name.size(); at += 18) {
                    auto& bytes = record.aux.emplace_back();
                    std::memcpy(bytes.data(), entry.name.data() + at, std::min<std::size_t>(18, entry.name.size() - at));
                }
                add(std::move(record));
                continue;
            }
            auto* input = entry.shndx < file->sections.size() ? file->sections[entry.shndx].get() : nullptr;
            while (input && input->replacement) input = input->replacement;
            if (entry.shndx != shn_abs && !numbers.contains(input)) continue;
            if (entry.type == elf::stt_section) local[&entry] = section_symbols.at(input);
            else local[&entry] = add({entry.name, static_cast<std::uint32_t>(entry.value),
                static_cast<std::int16_t>(input ? numbers.at(input) : -1),
                static_cast<std::uint16_t>(entry.type == elf::stt_func ? 32 : 0), coff::sym_class_static});
        }
    }
    for (const auto& symbol : symbols_) {
        if (global.contains(&symbol) || (!symbol.defined() && !symbol.referenced && !weak.contains(&symbol))) continue;
        if (symbol.section && !numbers.contains(symbol.section)) continue;
        CoffSymbol entry{symbol.name, 0, 0, 0, coff::sym_class_external};
        if (symbol.type == elf::stt_func) entry.type = coff::sym_type_function;
        if (symbol.kind == Symbol::Kind::Common) entry.value = static_cast<std::uint32_t>(symbol.size);
        else if (symbol.defined()) {
            entry.value = static_cast<std::uint32_t>(symbol.value);
            entry.section = symbol.section ? static_cast<std::int16_t>(numbers.at(symbol.section)) : -1;
        } else if (weak.contains(&symbol)) {
            entry.storage_class = coff::sym_class_weak_external;
            entry.aux.emplace_back();
        }
        global[&symbol] = add(std::move(entry));
    }
    const auto lookup = [&](const FileSymbol& entry) -> std::optional<std::uint32_t> {
        if (entry.global && global.contains(entry.global)) return global.at(entry.global);
        if (local.contains(&entry)) return local.at(&entry);
        return {};
    };
    for (const auto& [symbol, fallback] : weak) {
        if (symbol->defined()) continue;
        const auto& [file, entry] = fallback;
        const auto id = lookup(file->symbols[entry->weak_default]);
        if (!id) return fail(file->name() + ": invalid weak default for '" + entry->name + "'");
        auto& alias = table[global.at(symbol)];
        alias.weak_default = *id;
        alias.search = entry->weak_search;
    }
    for (auto* input : inputs) {
        auto& part = parts[numbers.at(input) - 1];
        for (auto rel : input->relocations) {
            const auto id = lookup(input->file->symbols[rel.symbol.value]);
            if (!id) return fail(input->location(rel.offset) + ": relocation references a discarded COFF symbol");
            rel.symbol.value = *id;
            part.relocations.push_back(rel);
        }
    }
    const auto data = assembler::encode_coff(coff_amd64, 0, parts, std::move(table), diagnostics_);
    if (diagnostics_.errors()) return false;
    std::ofstream out(options_.output, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    return out || fail("cannot write '" + options_.output.string() + "'");
}

} // namespace cross::linker
