// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"

#include "common/code_address.hpp"
#include "linker/format.hpp"
#include "linker/icf.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <ranges>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace cross::linker {
namespace {

constexpr std::uint32_t shn_abs = 0xfff1;
constexpr std::uint32_t shn_common = 0xfff2;
constexpr std::uint32_t shn_loreserve = 0xff00;

std::string hex(std::uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

std::optional<std::vector<std::uint8_t>> read_file(const std::string& path, Diagnostics& diagnostics) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        diagnostics.command_error("cannot open '" + path + "'");
        return std::nullopt;
    }
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)),
                                     std::istreambuf_iterator<char>());
}

assembler::ObjectInfo elf_object_info(std::span<const std::uint8_t> bytes) {
    assembler::ObjectInfo info;
    info.elf64 = bytes[4] == 2;
    info.big_endian = bytes[5] == 2;
    info.machine = static_cast<std::uint16_t>(info.big_endian ? (bytes[18] << 8U) | bytes[19]
                                                              : (bytes[19] << 8U) | bytes[18]);
    return info;
}

void collect_references(const script::Expression& expression, std::set<std::string>& names,
                        std::map<std::string, std::size_t>* addressed_sections, std::size_t command,
                        std::set<std::string>* unconditional = nullptr) {
    if (addressed_sections && expression.kind == script::Expression::Kind::Function &&
        (expression.name == "ADDR" || expression.name == "LOADADDR")) {
        auto [at, inserted] = addressed_sections->emplace(expression.operands.front()->name, command);
        if (!inserted) at->second = std::min(at->second, command);
    }
    if (expression.kind == script::Expression::Kind::Symbol) {
        names.insert(expression.name);
        if (unconditional) unconditional->insert(expression.name);
    }
    // DEFINED observes a definition but does not ask the link to resolve one.
    if (expression.kind == script::Expression::Kind::Function &&
        ((addressed_sections && expression.name == "DEFINED") || expression.name == "ADDR" ||
         expression.name == "LOADADDR" || expression.name == "SIZEOF" ||
         expression.name == "ALIGNOF" || expression.name == "ORIGIN" ||
         expression.name == "LENGTH" || expression.name == "CONSTANT" ||
         expression.name == "SEGMENT_START")) {
        for (std::size_t index = 1; index < expression.operands.size(); ++index) {
            collect_references(*expression.operands[index], names, addressed_sections, command, unconditional);
        }
        return;
    }
    for (const auto& operand : expression.operands) {
        collect_references(*operand, names, addressed_sections, command, unconditional);
        if (expression.kind == script::Expression::Kind::Conditional) unconditional = nullptr;
    }
}

template <typename Visit>
void each_assignment(const script::Script& script, Visit visit) {
    for (const auto& command : script.commands) {
        if (const auto* assignment = std::get_if<script::Assignment>(&command)) {
            visit(*assignment);
        } else if (const auto* section = std::get_if<script::OutputSection>(&command)) {
            for (const auto& item : section->items) {
                if (const auto* inner = std::get_if<script::Assignment>(&item)) visit(*inner);
            }
        }
    }
}

template <typename Visit>
void each_expression(const script::Script& script, Visit visitor, bool all = false,
                     const std::set<std::string>* possible = nullptr) {
    for (std::size_t index = 0; index < script.commands.size(); ++index) {
        const auto& command = script.commands[index];
        const auto visit = [&](const script::Expression& value) { visitor(value, index, nullptr); };
        const auto rhs = [&](const script::Assignment& assignment) {
            if (all || !assignment.provide || assignment.active) visit(*assignment.value);
            else if (possible && possible->contains(assignment.symbol))
                visitor(*assignment.value, index, &assignment);
        };
        if (const auto* assignment = std::get_if<script::Assignment>(&command)) {
            rhs(*assignment);
        } else if (const auto* assertion = std::get_if<script::Assert>(&command)) {
            visit(*assertion->condition);
        } else if (const auto* section = std::get_if<script::OutputSection>(&command)) {
            for (const auto* expression :
                 {section->address.get(), section->load_address.get(), section->alignment.get(),
                  section->subalign.get(), section->update_dot.get(), section->end_at.get(),
                  section->fill ? section->fill->value.get() : nullptr}) {
                if (expression) visit(*expression);
            }
            if (all && section->type) visit(*section->type);
            for (const auto& item : section->items) {
                if (const auto* inner = std::get_if<script::Assignment>(&item)) {
                    rhs(*inner);
                } else if (const auto* data = std::get_if<script::Data>(&item)) {
                    visit(*data->value);
                } else if (const auto* check = std::get_if<script::Assert>(&item)) {
                    visit(*check->condition);
                } else if (const auto* fill = std::get_if<script::Fill>(&item)) {
                    visit(*fill->value);
                }
            }
        } else if (all) {
            if (const auto* image = std::get_if<script::Image>(&command)) {
                if (image->address) visit(*image->address);
                if (image->load_address) visit(*image->load_address);
            }
        }
    }
    if (all) {
        for (const auto& region : script.regions) {
            if (region.origin) visitor(*region.origin, 0, nullptr);
            if (region.length) visitor(*region.length, 0, nullptr);
        }
        for (const auto& phdr : script.phdrs) {
            if (phdr.address) visitor(*phdr.address, 0, nullptr);
            if (phdr.flags) visitor(*phdr.flags, 0, nullptr);
        }
    }
}

// Sections GNU ld treats as debugging information by name.
bool debugging_section(std::string_view name) {
    return name.starts_with(".debug") || name.starts_with(".gnu.debuglto_.debug_") ||
           name.starts_with(".gnu.linkonce.wi.") || name.starts_with(".zdebug") ||
           name.starts_with(".line") || name.starts_with(".stab") || name == ".gdb_index" ||
           name.starts_with(".mdebug");
}

BlockProfiles block_profiles(const Options& options) {
    if (options.relocatable) return BlockProfiles::Preserve;
    return (options.sample_profile || options.temporal_profile) ? BlockProfiles::Read : BlockProfiles::Ignore;
}

bool reserved_section(const InputSection& section) {
    if ((section.flags & elf::shf_gnu_retain) != 0) return true;
    switch (section.type) {
    case elf::sht_note:
    case elf::sht_init_array:
    case elf::sht_fini_array:
    case elf::sht_preinit_array:
        return true;
    default:
        break;
    }
    // Link-order records such as ARM unwind entries follow their code.
    if (section.type >= 0x60000000U && !(section.flags & elf::shf_link_order)) return true;
    const auto& name = section.name;
    return name.starts_with(".ctors") || name.starts_with(".dtors") || name == ".init" ||
           name == ".fini" || name.starts_with(".jcr") || name == ".eh_frame";
}

} // namespace

std::string InputSection::location(std::uint64_t at) const {
    return file->name() + ":(" + name + "+" + hex(at) + ")";
}

Symbol& Link::symbol(const std::string& name) {
    const auto found = symbol_index_.find(name);
    if (found != symbol_index_.end()) return *found->second;
    auto& result = symbols_.emplace_back();
    result.name = name;
    symbol_index_.emplace(name, &result);
    return result;
}

Symbol* Link::find(const std::string& name) const {
    const auto found = symbol_index_.find(name);
    return found == symbol_index_.end() ? nullptr : found->second;
}

void Link::reference(Symbol& target, bool weak, InputFile* file) {
    if (!target.defined()) {
        target.weak = target.referenced ? target.weak && weak : weak;
        // The first object that refers to the symbol, for the symbol table.
        if (!target.file) target.file = file;
    }
    target.referenced = true;
    if (target.kind == Symbol::Kind::Lazy && !weak && !shared_definition(target)) {
        pending_.emplace_back(target.archive, target.member);
        fetch_pending();
    }
}

void Link::fetch_pending() {
    if (fetching_) return;
    fetching_ = true;
    while (!pending_.empty()) {
        const auto [archive_index, member_index] = pending_.front();
        pending_.erase(pending_.begin());
        auto& archive = archives_[archive_index];
        auto& member = archive.members[member_index];
        if (member.loaded) continue;
        member.loaded = true;
        const std::span<const std::uint8_t> bytes(archive.bytes.data() + member.offset, member.size);
        load_object(bytes, archive.path, member.name, archive.group);
    }
    fetching_ = false;
}

void Link::report_duplicate(const Symbol& existing, const InputFile& file, const FileSymbol& symbol) {
    // A symbols-only input discards the sections behind its section symbols.
    if (existing.imported_section || (file.just_symbols && symbol.shndx != shn_abs)) return;
    if (existing.kind == Symbol::Kind::Defined && !existing.section &&
        symbol.shndx == shn_abs && existing.value == mask(symbol.value)) return;
    const auto where = [](const InputFile* owner, const InputSection* section, std::uint64_t value) {
        if (section) return section->location(value);
        return owner ? owner->name() : std::string("the linker script");
    };
    const InputSection* section = symbol.shndx < file.sections.size()
                                      ? file.sections[symbol.shndx].get()
                                      : nullptr;
    diagnostics_.command_error(where(&file, section, symbol.value) + ": multiple definition of '" +
                               symbol.name + "'; first defined in " +
                               where(existing.file, existing.section, existing.value));
}

void Link::resolve_definition(Symbol& target, InputFile& file, const FileSymbol& entry, InputSection* section) {
    const bool weak = entry.binding == elf::stb_weak;
    switch (target.kind) {
    case Symbol::Kind::Undefined:
    case Symbol::Kind::Lazy:
        break;
    case Symbol::Kind::Common:
        if (weak) return;
        break;
    case Symbol::Kind::Defined:
        if (weak || target.script) return;
        if (!target.weak) {
            report_duplicate(target, file, entry);
            return;
        }
        break;
    }
    target.kind = Symbol::Kind::Defined;
    target.weak = weak;
    target.imported_section = file.just_symbols && entry.shndx != shn_abs ? entry.shndx : 0;
    target.section = section;
    target.value = entry.value;
    target.size = entry.size;
    target.type = entry.type;
    target.other = target_->definition_other(target.other & 3U, entry.other);
    target.source_name = entry.source_name;
    target.file = &file;
}

void Link::add_symbols(InputFile& file, std::size_t first) {
    for (std::size_t index = first; index < file.symbols.size(); ++index) {
        auto& entry = file.symbols[index];
        if (entry.binding == elf::stb_local || entry.type == elf::stt_section ||
            entry.type == elf::stt_file || entry.name.empty()) {
            continue;
        }
        auto& target = symbol(entry.name);
        entry.global = &target;
        const bool weak = entry.binding == elf::stb_weak;
        const auto visibility = static_cast<std::uint8_t>(entry.other & 3U);
        if (visibility != elf::stv_default) {
            const auto current = static_cast<std::uint8_t>(target.other & 3U);
            if (current == elf::stv_default || visibility < current) {
                target.other = static_cast<std::uint8_t>((target.other & ~3U) | visibility);
            }
        }
        const bool undefined = entry.shndx == 0 || target_->undefined_index(entry.shndx);
        std::string_view common;
        const auto common_index = entry.shndx == shn_common
            ? target_->common_index(entry, options_.format, options_.small_data_limit) : entry.shndx;
        if (common_index == shn_common) {
            common = "COMMON";
        } else if (!undefined) {
            common = target_->common_section(common_index);
        }
        InputSection* section = nullptr;
        if (!undefined && common.empty() && entry.shndx != shn_abs) {
            if (entry.shndx >= shn_loreserve || entry.shndx >= file.sections.size() ||
                !file.sections[entry.shndx] || file.sections[entry.shndx]->discarded) {
                // A definition in a duplicate COMDAT group or in a section the
                // link drops refers to the definition that is kept.
                reference(target, true, &file);
                continue;
            }
            section = file.sections[entry.shndx].get();
        }
        if (undefined) {
            reference(target, weak, &file);
            continue;
        }
        if (!common.empty()) {
            const auto alignment = std::max<std::uint64_t>(entry.value, 1);
            switch (target.kind) {
            case Symbol::Kind::Undefined:
            case Symbol::Kind::Lazy:
                target.kind = Symbol::Kind::Common;
                target.source_name = entry.source_name;
                target.size = entry.size;
                target.common_alignment = alignment;
                target.file = &file;
                target.weak = false;
                target.type = elf::stt_object;
                target.common_section = common;
                target.common_index = common_index;
                break;
            case Symbol::Kind::Common:
                if (entry.size > target.size) {
                    target.common_section = common;
                    target.common_index = common_index;
                    target.size = entry.size;
                    target.file = &file;
                }
                target.common_alignment = std::max(target.common_alignment, alignment);
                break;
            case Symbol::Kind::Defined:
                if (target.weak && !target.script) {
                    target.kind = Symbol::Kind::Common;
                    target.imported_section = 0;
                    target.section = nullptr;
                    target.size = entry.size;
                    target.common_alignment = alignment;
                    target.file = &file;
                    target.weak = false;
                    target.common_section = common;
                    target.common_index = common_index;
                }
                break;
            }
            continue;
        }
        resolve_definition(target, file, entry, section);
    }
}

bool Link::add_file(std::unique_ptr<InputFile> file) {
    if (!file->fallback_group.empty()) image_groups_.insert(file->fallback_group);
    for (const auto& name : file->image_groups) image_groups_.insert(name);
    for (const auto& section : file->sections) {
        if (section && !section->image_group.empty()) image_groups_.insert(section->image_group);
    }
    const bool coff = file->object.format == assembler::Format::Coff;
    if (!file->raw) {
        if (input_machine_ && (coff != (*input_machine_ == coff_amd64))) {
            diagnostics_.command_error(file->name() + ": input machine is incompatible with earlier inputs");
            return false;
        }
        input_machine_ = file->object.machine;
    }
    if (file->object.elf64 != object_.elf64 || file->object.big_endian != object_.big_endian ||
        (coff ? em_x86_64 : file->object.machine) != object_.machine) {
        const auto describe = [](const assembler::ObjectInfo& info) {
            if (info.format == assembler::Format::Coff) return std::string("COFF AMD64");
            return std::string(info.elf64 ? "ELF64" : "ELF32") +
                   (info.big_endian ? " big-endian" : " little-endian") + " machine " +
                   std::to_string(info.machine);
        };
        diagnostics_.command_error(file->name() + ": " + describe(file->object) +
                                   " is incompatible with the " + describe(object_) + " output");
        return false;
    }
    file->input_id = next_input_id_++;
    if (!target_->add_object(*file, diagnostics_)) return false;
    if (coff) {
        select_coff_groups(*file);
        // An implicit reference enables a script PROVIDE without requiring
        // a definition until a surviving field actually uses it.
        for (const auto& section : file->sections) {
            if (section && !section->discarded && std::ranges::any_of(section->relocations,
                    [](const auto& rel) { return rel.type == image_relative32; })) {
                reference(symbol("__ImageBase"), true, file.get());
                break;
            }
        }
    } else for (const auto& group : file->groups) {
        if (!group.comdat || comdat_signatures_.insert(group.signature).second) continue;
        for (const auto member : group.members) {
            if (member < file->sections.size() && file->sections[member]) {
                file->sections[member]->discarded = true;
                for (auto* dependent : file->sections[member]->dependents) dependent->discarded = true;
            }
        }
    }
    if (options_.strip_debug) {
        for (auto& section : file->sections) {
            if (!section || section->alloc() || !debugging_section(section->name)) continue;
            // Sample capture needs its address map even on a stripped image.
            if (section->name == sample::probe_map_section || section->name == sample::probe_identity_section ||
                section->name == sample::block_profile_section) continue;
            section->discarded = true;
        }
    }
    auto& added = *file;
    files_.push_back(std::move(file));
    add_symbols(added);
    return true;
}

std::optional<std::string> Link::find_library(const std::string& name, bool static_libraries, bool windows) {
    std::vector<std::filesystem::path> directories = options_.library_paths;
    directories.insert(directories.end(), script_.search_directories.begin(),
                       script_.search_directories.end());
    if (windows && !name.starts_with(":")) {
        std::vector<std::string> files;
        if (!static_libraries) files.push_back("lib" + name + ".dll.a");
        files.push_back(name + ".lib");
        files.push_back("lib" + name + ".a");
        if (!static_libraries) {
            files.push_back(name + ".dll");
            files.push_back("lib" + name + ".dll");
        }
        for (const auto& directory : directories) {
            for (const auto& candidate : files) {
                std::error_code code;
                if (std::filesystem::is_regular_file(directory / candidate, code))
                    return (directory / candidate).string();
            }
        }
        return {};
    }
    const std::string file = name.starts_with(":") ? name.substr(1) : "lib" + name + ".a";
    for (const auto& directory : directories) {
        if (!static_libraries && !name.starts_with(":") &&
            (!options_.machine || supports_runtime_linking(*options_.machine))) {
            const auto shared = directory / ("lib" + name + ".so");
            std::error_code code;
            if (std::filesystem::is_regular_file(shared, code)) return shared.string();
        }
        const auto candidate = directory / file;
        std::error_code code;
        if (std::filesystem::is_regular_file(candidate, code)) return candidate.string();
    }
    return std::nullopt;
}

void Link::import_symbols(std::unique_ptr<InputFile> file) {
    file->sections.clear();
    file->just_symbols = true;
    file->input_id = next_input_id_++;
    auto& owner = *file;
    files_.push_back(std::move(file));
    for (const auto& entry : owner.symbols) {
        if ((entry.binding != elf::stb_global && entry.binding != elf::stb_weak) ||
            entry.shndx == 0 || entry.shndx == shn_common || entry.name.empty() ||
            entry.type == elf::stt_section || entry.type == elf::stt_file) continue;
        resolve_definition(symbol(entry.name), owner, entry, nullptr);
    }
}

bool Link::read_input_symbols(const script::SymbolTable& table,
                              const std::function<void(const FileSymbol&, const InputSection*)>& add) {
    for (const auto& input : options_.inputs) {
        if (input.kind != Input::Kind::File ||
            (!table.from.empty() && !std::ranges::any_of(table.from, [&](const auto& pattern) {
                return script::glob_match(pattern, input.group);
            }))) continue;
        auto bytes = read_file(input.name, diagnostics_);
        if (!bytes) return false;
        depend(input.name);
        auto file = is_coff(*bytes) ? read_coff(*bytes, input.name, {}, nullptr, diagnostics_)
            : read_object(*bytes, input.name, {}, ElfRead::Symbols, BlockProfiles::Ignore, 0, diagnostics_);
        if (!file) return false;
        for (const auto& entry : file->symbols) {
            const auto* section = entry.shndx < file->sections.size() ? file->sections[entry.shndx].get() : nullptr;
            add(entry, section);
        }
    }
    return diagnostics_.errors() == 0;
}

bool Link::require_archive_sources(const Archive& archive) {
    if (!std::ranges::any_of(script_.extern_selectors, &script::SelectionName::source)) return true;
    std::set<std::string> requested;
    // An archive index contains link names. Read its members for source
    // requests only, then use the ordinary archive resolution order.
    for (const auto& member : archive.members) {
        if (member.loaded) continue;
        const auto bytes = std::span(archive.bytes).subspan(member.offset, member.size);
        if (!is_elf(bytes) && (!is_coff(bytes) || is_short_import(bytes))) continue;
        auto file = is_coff(bytes) ? read_coff(bytes, archive.path, member.name, target_.get(), diagnostics_)
            : read_object(bytes, archive.path, member.name, ElfRead::Relocatable, BlockProfiles::Ignore,
                          target_->absolute_relocation(), diagnostics_);
        if (!file) return false;
        for (const auto& entry : file->symbols) {
            if (!entry.named_definition() || entry.binding == elf::stb_local) continue;
            if (std::ranges::any_of(script_.extern_selectors, [&](const auto& selector) {
                return selector.source && script::glob_match(selector.pattern, entry.source());
            })) requested.insert(entry.name);
        }
    }
    for (const auto& name : requested) require(name, true);
    return diagnostics_.errors() == 0;
}

void Link::resolve_externs() {
    for (const auto& selector : script_.extern_selectors) {
        bool matched = false;
        if (selector.source) {
            for (const auto& file : files_) {
                for (const auto& entry : file->symbols) {
                    if (!entry.named_definition() || !script::glob_match(selector.pattern, entry.source()))
                        continue;
                    if (entry.global) {
                        if (!entry.global->defined() || entry.global->source() != entry.source()) continue;
                        script_.externs.push_back(entry.name);
                        entry.global->forced_undefined = true;
                    } else if (entry.shndx < file->sections.size()) {
                        auto* section = file->sections[entry.shndx].get();
                        if (!section || !section->included()) continue;
                        source_roots_.insert(section);
                    }
                    matched = true;
                }
            }
        } else if (const auto* entry = find(selector.pattern)) {
            matched = entry->defined();
        }
        if (!matched && !selector.optional && selector.pattern.find_first_of("*?[") == std::string::npos) {
            const std::string kind = selector.source ? "EXTERN source name" : "EXTERN symbol";
            diagnostics_.warning(selector.location, kind + " '" + selector.pattern + "' matches no definition");
        }
    }
}

static bool is_dll(std::span<const std::uint8_t> bytes) {
    return bytes.size() >= 2 && bytes[0] == 'M' && bytes[1] == 'Z';
}

bool Link::open_input(const Input& input, std::vector<std::uint8_t> bytes, const std::string& path) {
    if (input.kind == Input::Kind::Binary) {
        auto file = binary_object(std::move(bytes), path, object_);
        file->fallback_group = input.group;
        for (auto& section : file->sections) if (section) section->image_group = input.group;
        return add_file(std::move(file));
    }
    if (input.kind == Input::Kind::JustSymbols) {
        auto file = read_object(bytes, path, {}, ElfRead::Any, BlockProfiles::Ignore,
                                target_->absolute_relocation(), diagnostics_);
        if (!file) return false;
        if (file->object.elf64 != object_.elf64 || file->object.machine != object_.machine) {
            diagnostics_.command_error(path + ": symbol file is incompatible with the output");
            return false;
        }
        import_symbols(std::move(file));
        return true;
    }
    if (is_archive(bytes) || is_dll(bytes)) {
        auto archive = is_dll(bytes) ? read_dll(bytes, path, diagnostics_)
                                     : read_archive(std::move(bytes), path, diagnostics_);
        if (!archive) return false;
        ++next_input_id_;
        archive->group = input.group;
        const auto archive_index = archives_.size();
        archives_.push_back(std::move(*archive));
        // Copy the index: fetching members may add archives.
        const auto entries = archives_[archive_index].symbols;
        for (const auto& [name, member] : entries) {
            auto& target = symbol(name);
            if (target.kind != Symbol::Kind::Undefined) continue;
            target.kind = Symbol::Kind::Lazy;
            target.archive = archive_index;
            target.member = member;
            if (target.referenced && !target.weak && !shared_definition(target))
                pending_.emplace_back(archive_index, member);
        }
        if (!require_archive_sources(archives_[archive_index])) return false;
        fetch_pending();
        return true;
    }
    if (is_shared_object(bytes)) return add_shared_object(input, bytes, path);
    return load_object(bytes, path, {}, input.group);
}

bool Link::load_object(std::span<const std::uint8_t> bytes, const std::string& path,
                       const std::string& member, const std::string& group) {
    std::unique_ptr<InputFile> file;
    if (is_elf(bytes)) {
        file = read_object(bytes, path, member, ElfRead::Relocatable, block_profiles(options_),
                           target_->absolute_relocation(), diagnostics_);
    } else if (is_coff(bytes)) {
        if (is_short_import(bytes)) return add_import(bytes, path, member, group);
        file = read_coff(bytes, path, member, target_.get(), diagnostics_, options_.relocatable);
    } else {
        diagnostics_.command_error(path + "(" + member + "): archive member is not an ELF or COFF object");
        return false;
    }
    if (file && !file->has_image_groups) {
        file->fallback_group = group;
        for (auto& section : file->sections) if (section) section->image_group = group;
    }
    return file && add_file(std::move(file));
}

std::optional<std::string> Link::find_script_input(const script::ScriptInput& input, bool static_libraries, bool windows) {
    // GNU ld's search for a file INPUT or GROUP names: the naming script's
    // directory, the current directory, then the library directories.
    if (input.kind == script::ScriptInput::Kind::Library) return find_library(input.name, static_libraries, windows);
    std::vector<std::filesystem::path> candidates;
    const std::filesystem::path name(input.name);
    if (name.is_relative() && !input.directory.empty()) candidates.push_back(input.directory / name);
    candidates.push_back(name);
    if (name.is_relative()) {
        for (const auto& directory : options_.library_paths) candidates.push_back(directory / name);
        for (const auto& directory : script_.search_directories) candidates.push_back(directory / name);
    }
    for (const auto& candidate : candidates) {
        std::error_code code;
        if (std::filesystem::is_regular_file(candidate, code)) return candidate.string();
    }
    return std::nullopt;
}

void Link::require(const std::string& name, bool forced) {
    auto& target = symbol(name);
    target.forced_undefined |= forced;
    if (!target.defined()) reference(target, false, nullptr);
}

std::optional<Link::FileIdentity> Link::file_identity(const std::filesystem::path& path) {
    const auto [it, inserted] = file_identities_.try_emplace(path);
    if (!inserted || path.empty()) return it->second;
#ifdef _WIN32
    const auto handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info;
        if (GetFileInformationByHandle(handle, &info)) {
            it->second.emplace(info.dwVolumeSerialNumber,
                               (std::uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow);
        }
        CloseHandle(handle);
    }
#else
    struct stat info;
    if (::stat(path.c_str(), &info) == 0) it->second.emplace(info.st_dev, info.st_ino);
#endif
    return it->second;
}

bool Link::read_inputs(const std::set<std::string_view>& scopes) {
    struct Request {
        Input input;
        // A file a script names, searched for as GNU ld does.
        std::optional<script::ScriptInput> named;
    };
    struct Loaded {
        Input input;
        std::string path;
        std::vector<std::uint8_t> bytes;
    };
    // The command line, with the main script's INPUT and GROUP files at the
    // script's position and each implicit script's files after it.
    std::vector<Request> requests;
    std::size_t script_position = 0;
    for (std::size_t index = 0; index < options_.inputs.size(); ++index) {
        const auto& input = options_.inputs[index];
        if (input.kind != Input::Kind::Format && scopes.contains(input.group)) continue;
        requests.push_back({input, std::nullopt});
        if (index < options_.script_position) ++script_position;
    }
    // Only an implicit script's own directory is searched first (GNU ld).
    const auto script_inputs = [&](std::size_t first, std::size_t position, bool implicit,
                                   bool static_libraries, bool as_needed, bool copy_needed) {
        std::vector<Request> named;
        for (std::size_t index = first; index < script_.inputs.size(); ++index) {
            auto input = script_.inputs[index];
            if (!implicit) input.directory.clear();
            const auto kind = input.kind == script::ScriptInput::Kind::Format ? Input::Kind::Format :
                              input.kind == script::ScriptInput::Kind::Library ? Input::Kind::Library : Input::Kind::File;
            named.push_back({{kind, input.name, {}, static_libraries, as_needed || input.as_needed, copy_needed},
                             input});
        }
        requests.insert(requests.begin() + static_cast<std::ptrdiff_t>(std::min(position, requests.size())),
                        named.begin(), named.end());
    };
    script_inputs(0, script_position, false, options_.script_static_libraries, options_.script_as_needed,
                  options_.script_copy_needed);
    std::vector<Loaded> loaded;
    bool ok = true;
    bool binary = false;
    std::string script_target;
    auto input_machine = options_.machine;
    for (std::size_t index = 0; index < requests.size(); ++index) {
        auto request = requests[index];
        if (request.input.kind == Input::Kind::Format) {
            const auto& name = request.input.name;
            binary = name == "binary";
            if (request.named || !script_target.empty()) script_target = name;
            if (!binary && name != "default" && !std::ranges::any_of(elf_formats,
                    [&](const Format& fmt) { return fmt.name == name; })) {
                const auto error = "unsupported input format '" + name + "'";
                if (request.named) diagnostics_.error(request.named->location, error);
                else diagnostics_.command_error(error);
                return false;
            }
            continue;
        }
        const bool startup = request.named && request.named->kind == script::ScriptInput::Kind::Startup;
        const bool windows = input_machine == coff_amd64;
        const bool archives_only = request.input.static_libraries ||
                                   (!windows && input_machine && !supports_runtime_linking(*input_machine));
        std::string path = request.input.name;
        if (request.named) {
            const auto found = find_script_input(*request.named, archives_only, windows);
            if (!found) {
                diagnostics_.error(request.named->location,
                                   "cannot find " + std::string(request.named->kind == script::ScriptInput::Kind::Library ? "-l" : "") +
                                       request.named->name);
                ok = false;
                continue;
            }
            path = *found;
        } else if (request.input.kind == Input::Kind::Library) {
            const auto found = find_library(request.input.name, archives_only, windows);
            if (!found) {
                diagnostics_.command_error("cannot find -l" + request.input.name);
                ok = false;
                continue;
            }
            path = *found;
        }
        if (binary && !startup && request.input.kind != Input::Kind::JustSymbols)
            request.input.kind = Input::Kind::Binary;
        auto bytes = read_file(path, diagnostics_);
        if (!bytes) {
            ok = false;
            continue;
        }
        depend(path);
        if ((request.input.kind == Input::Kind::File || request.input.kind == Input::Kind::Library) &&
            !is_elf(*bytes) && !is_archive(*bytes) && !is_coff(*bytes) && !is_dll(*bytes)) {
            const auto suffix = std::filesystem::path(path).extension();
            if (suffix == ".def" || suffix == ".DEF") {
                if (!parse_def(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()), path))
                    return false;
                input_machine = coff_amd64;
                continue;
            }
            // A file that is neither an object nor an archive is an
            // implicit linker script, which augments the main one.
            std::string text(bytes->begin(), bytes->end());
            if (text.find('\0') != std::string::npos) {
                diagnostics_.command_error(path +
                    ": unrecognized binary input format (use -b binary for raw data)");
                ok = false;
                continue;
            }
            const auto* source = options_.process_script ? options_.process_script(path, sources_, diagnostics_, {})
                                                         : sources_.add(path, std::move(text));
            if (!source) { ok = false; continue; }
            const auto first_input = script_.inputs.size();
            const auto first_extern = script_.externs.size();
            if (!script::parse(*source, script_, options_.library_paths, sources_, diagnostics_)) {
                ok = false;
                continue;
            }
            for (std::size_t other = first_extern; other < script_.externs.size(); ++other) {
                require(script_.externs[other], true);
            }
            script_inputs(first_input, index + 1, true, request.input.static_libraries,
                          request.input.as_needed, request.input.copy_needed);
            continue;
        }
        if (!input_machine && request.input.kind != Input::Kind::Binary && bytes->size() >= 20) {
            if (is_elf(*bytes)) input_machine = elf_object_info(*bytes).machine;
            else if (is_coff(*bytes) || is_dll(*bytes)) input_machine = coff_amd64;
        }
        Loaded file{request.input, std::move(path), std::move(*bytes)};
        if (startup) loaded.insert(loaded.begin(), std::move(file));
        else loaded.push_back(std::move(file));
    }
    if (!ok) return false;
    if (options_.output.empty()) options_.output = script_.output.value_or("a.out");
    if (options_.executable_output || options_.relocatable) {
        const auto output_id = file_identity(options_.output);
        for (const auto& file : loaded) {
            if (output_id && file_identity(file.path) == output_id) {
                diagnostics_.command_error("input file '" + file.path + "' is the same as output file");
                return false;
            }
        }
    }

    // The first object, possibly an archive member, decides what the
    // command line leaves open.
    std::optional<assembler::ObjectInfo> first;
    for (const auto& item : loaded) {
        if (item.input.kind == Input::Kind::Binary) continue;
        const auto identify = [&](std::span<const std::uint8_t> bytes) {
            if (is_elf(bytes) && bytes.size() >= 20) first = elf_object_info(bytes);
            else if (is_coff(bytes) || is_dll(bytes)) first = assembler::ObjectInfo{true, false, coff_amd64, true};
        };
        if (is_archive(item.bytes)) {
            auto archive = read_archive(item.bytes, item.path, diagnostics_);
            if (!archive) return false;
            for (const auto& member : archive->members) {
                identify(std::span(archive->bytes).subspan(member.offset, member.size));
                if (first) break;
            }
        } else identify(item.bytes);
        if (first) break;
    }
    // TARGET supplies the default output target unless an output format
    // was specified. Binary input is supported with an ELF output format.
    if (!options_.machine && !script_target.empty()) {
        const auto& name = script_.output_formats.empty() ? script_target : script_.output_formats.front();
        if (name == "binary" && !options_.binary_output) {
            diagnostics_.command_error("TARGET(binary) needs an explicit output format");
            return false;
        }
        for (const auto& format : elf_formats) {
            if (format.name != name) continue;
            options_.machine = format.machine;
            options_.elf64 = format.elf64;
            if (!options_.big_endian) options_.big_endian = format.big_endian;
            if (!options_.page_size) options_.page_size = format.page_size;
            options_.format = {format.traditional, format.required_flags};
        }
    }
    if (!first && !loaded.empty() && options_.machine) {
        first.emplace();
        first->machine = *options_.machine;
    }
    if (!first) {
        diagnostics_.command_error(loaded.empty() ? "no input files"
                                                  : "no input object determines the target");
        return false;
    }
    object_ = *first;
    if (options_.machine) object_.machine = *options_.machine;
    // Select the image layout before archive extraction, so the entry
    // and script definitions participate in ordinary symbol resolution.
    if (object_.machine == coff_amd64) {
        if (first->machine != coff_amd64) {
            diagnostics_.command_error("i386pep requires AMD64 COFF input");
            return false;
        }
        // A .def file may be the only reference to an archive member.
        input_machine_ = coff_amd64;
        object_.machine = em_x86_64; // Target registry and ELF writer.
        dll_ = options_.shared;
        options_.shared = false; // ELF runtime linkage is independent of DLL exports.
        if (module_name_.empty()) module_name_ = options_.image_outputs.empty()
            ? options_.output.filename().string() : options_.image_outputs.front().second.filename().string();
        if (!options_.script && !script_.images && !options_.binary_output && !options_.relocatable &&
            !options_.pie && !options_.windows_layout.empty()) {
            const auto* source = options_.process_script
                ? options_.process_script("<default script>", sources_, diagnostics_, std::move(options_.windows_layout))
                : sources_.add("<default script>", std::move(options_.windows_layout));
            if (!source || !script::parse(*source, script_, {}, sources_, diagnostics_) ||
                !script::resolve_formats(script_, options_.shipped_formats, sources_, diagnostics_)) return false;
            define_script_symbols();
            if (!options_.entry && !script_.entry) {
                script_.entry = dll_ ? "DllMainCRTStartup" : "mainCRTStartup";
                require(*script_.entry);
            }
        }
    }
    if (options_.elf64) object_.elf64 = *options_.elf64;
    if (options_.big_endian) object_.big_endian = *options_.big_endian;
    const auto factory = lookup_(object_.machine);
    if (!factory) {
        diagnostics_.command_error("ELF machine " + std::to_string(object_.machine) +
                                   " is not supported");
        return false;
    }
    target_ = factory(object_);
    page_size_ = options_.page_size.value_or(target_->page_size());

    for (auto& item : loaded) {
        if (!open_input(item.input, std::move(item.bytes), item.path)) ok = false;
    }
    for (const auto& [name, link, image] : imports_) {
        if (link->object_.machine != object_.machine || link->object_.elf64 != object_.elf64 ||
            link->object_.big_endian != object_.big_endian) {
            diagnostics_.command_error("link '" + std::string(name) + "' has incompatible symbol addresses");
            return false;
        }
        auto file = std::make_unique<InputFile>();
        file->path = name;
        file->object = link->object_;
        std::uint32_t first_global = 0;
        for (auto& entry : link->executable_symbols(link->emitted_sections(image), first_global, image)) {
            file->symbols.push_back({std::move(entry.name), entry.value, entry.size, entry.type,
                                     entry.binding, entry.other, entry.section});
        }
        import_symbols(std::move(file));
    }
    return ok && diagnostics_.errors() == 0;
}

void Link::define_assignment(Symbol& target, const script::Assignment& assignment) {
    if (target.kind == Symbol::Kind::Common) target.size = 0;
    target.kind = Symbol::Kind::Defined;
    target.script = true;
    target.source_name.clear();
    target.imported_section = 0;
    target.weak = false;
    target.section = nullptr;
    target.file = nullptr;
    target.type = elf::stt_notype;
    if (assignment.hidden) target.hidden = true;
    if (assignment.provide) assignment.active = true;
}

void Link::define_script_symbols(bool provides) {
    each_assignment(script_, [&](const script::Assignment& assignment) {
        if (script_.images && !assignment.defines_symbol) return;
        if (assignment.symbol == ".") return;
        auto& target = symbol(assignment.symbol);
        if (assignment.provide) {
            if (!provides) return;
            if (assignment.hidden) target.hidden = true;
            if (target.defined()) return;
            if (!(target.referenced && target.file) && !target.forced_undefined &&
                assignment.symbol != options_.entry.value_or(script_.entry.value_or("")) &&
                !unconditional_references_.contains(assignment.symbol)) {
                pending_provides_.try_emplace(assignment.symbol, &assignment);
                return;
            }
        }
        define_assignment(target, assignment);
    });
}

std::set<std::string> Link::collect_exports() const {
    std::set<std::string> exports;
    const auto add = [&](const Symbol* target) {
        if (target && target->defined() && target->file &&
            target->file->cross_compiled && !target->file->just_symbols) {
            exports.insert(target->name);
        }
    };

    for (const auto& file : files_) {
        if (!file->just_symbols && file->cross_compiled) continue;
        for (const auto& entry : file->symbols) {
            if (entry.shndx != 0 && !target_->undefined_index(entry.shndx)) continue;
            if (!file->just_symbols) {
                add(entry.global);
            } else if (entry.binding == elf::stb_global || entry.binding == elf::stb_weak) {
                // A symbols-only input does not participate in binding or
                // archive extraction through its imports.
                add(find(entry.name));
            }
        }
        for (const auto& section : file->sections) {
            if (!section) continue;
            for (const auto& relocation : section->relocations) {
                add(file->symbols[relocation.symbol.value].global);
            }
        }
    }

    std::set<std::string> names(options_.undefined.begin(), options_.undefined.end());
    names.insert(script_.externs.begin(), script_.externs.end());
    if (!options_.relocatable || options_.entry || script_.entry) {
        names.insert(options_.entry.value_or(script_.entry.value_or(default_entry_symbol)));
    }
    each_assignment(script_, [&](const script::Assignment& assignment) {
        if (assignment.provide || assignment.op != "=") names.insert(assignment.symbol);
    });
    each_expression(script_, [&](const script::Expression& expression, std::size_t command, const script::Assignment*) {
        collect_references(expression, names, nullptr, command);
    }, true);
    for (const auto& name : names) add(find(name));
    return exports;
}

bool Link::write_export_list(const std::set<std::string>& names) {
    if (!options_.export_list) return true;
    std::ofstream out(*options_.export_list, std::ios::binary);
    for (const auto& name : names) out << name << '\n';
    out.close();
    if (out) return true;
    diagnostics_.command_error("cannot write export list '" + options_.export_list->string() + "'");
    return false;
}

void Link::allocate_commons() {
    // Each file's common symbols share one zero-filled section per kind,
    // in symbol order.
    std::map<std::pair<InputFile*, std::string_view>, InputSection*> sections;
    for (auto& entry : symbols_) {
        if (entry.kind != Symbol::Kind::Common) continue;
        auto& section = sections[{entry.file, entry.common_section}];
        if (!section) {
            auto created = std::make_unique<InputSection>();
            created->file = entry.file;
            created->name = std::string(entry.common_section);
            created->image_group = entry.file->fallback_group;
            created->type = elf::sht_nobits;
            created->flags = elf::shf_alloc | elf::shf_write;
            section = created.get();
            entry.file->sections.push_back(std::move(created));
        }
        const auto alignment = std::max<std::uint64_t>(entry.common_alignment, 1);
        section->alignment = std::max(section->alignment, alignment);
        section->size = (section->size + alignment - 1) / alignment * alignment;
        entry.kind = Symbol::Kind::Defined;
        entry.section = section;
        section->source_names.emplace_back(entry.source());
        entry.value = section->size;
        section->size += entry.size;
    }
}

InputSection* Link::defining_section(const InputFile& file, std::uint32_t index) const {
    if (index == 0 || index >= file.symbols.size()) return nullptr;
    const auto& entry = file.symbols[index];
    if (entry.global) return entry.global->defined() ? entry.global->section : nullptr;
    if (entry.shndx == 0 || entry.shndx >= file.sections.size()) return nullptr;
    auto* section = file.sections[entry.shndx].get();
    while (section && section->replacement) section = section->replacement;
    return section;
}

std::vector<InputSection*> Link::included_sections() const {
    std::vector<InputSection*> result;
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (section && section->included()) result.push_back(section.get());
        }
    }
    return result;
}

void Link::collect_garbage() {
    Pdata pdata;
    if (input_machine_ == coff_amd64) index_pdata(pdata);
    std::vector<InputSection*> work;
    const auto mark = [&](InputSection* section) {
        if (!section || section->live || section->discarded) return;
        section->live = true;
        work.push_back(section);
    };
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (section) section->live = false;
        }
    }
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (!section || section->discarded) continue;
            // An associative section follows its leader, even under KEEP.
            if (file->object.format == assembler::Format::Coff && section->group) {
                const auto& group = file->groups[*section->group];
                if (group.comdat && file->sections[group.members.front()] != section) continue;
            }
            if (section->keep || (script_.images ? (section->flags & elf::shf_gnu_retain) != 0
                                                 : reserved_section(*section))) mark(section.get());
        }
    }
    if (auto it = pdata.edges.find(nullptr); it != pdata.edges.end())
        for (auto* root : it->second) mark(root);
    std::unordered_map<const Symbol*, const Placement*> bounds;
    for (const auto& placement : placements_) {
        if (placement->start_symbol) bounds.emplace(placement->start_symbol, placement.get());
        if (placement->stop_symbol) bounds.emplace(placement->stop_symbol, placement.get());
    }
    const auto mark_range = [&](const Symbol* target) {
        const auto it = bounds.find(target);
        if (it == bounds.end()) return;
        for (const auto& item : it->second->items)
            for (auto* input : item.sections) mark(input);
        bounds.erase(it);
    };
    const auto mark_symbol = [&](const std::string& name) {
        if (const auto* target = find(name); target && target->defined()) {
            mark(target->section);
            mark_range(target);
        }
    };
    mark_symbol(options_.entry.value_or(script_.entry.value_or(default_entry_symbol)));
    for (const auto& name : options_.undefined) mark_symbol(name);
    for (const auto& name : script_.externs) mark_symbol(name);
    for (auto* root : source_roots_) mark(root);
    for (const auto& library : shared_objects_) {
        for (const auto& ref : library.references) {
            if (const auto* entry = find(ref.name); entry && exported(*entry)) mark(entry->section);
        }
    }
    // --gc-keep-exported: global symbols that other modules could use.
    if (options_.keep_exported || options_.shared || options_.export_dynamic) {
        for (const auto& entry : symbols_) {
            const auto visibility = entry.other & 3U;
            if (entry.defined() && !entry.script && entry.section &&
                (!options_.shared || exported(entry)) &&
                visibility != elf::stv_hidden && visibility != elf::stv_internal) {
                mark(entry.section);
            }
        }
    }
    while (!work.empty()) {
        auto* section = work.back();
        work.pop_back();
        if (section->group) {
            for (const auto member : section->file->groups[*section->group].members) {
                if (member < section->file->sections.size()) {
                    mark(section->file->sections[member].get());
                }
            }
        }
        for (auto* dependent : section->dependents) mark(dependent);
        if (input_machine_ == coff_amd64) {
            if (auto it = pdata.edges.find(section); it != pdata.edges.end())
                for (auto* target : it->second) mark(target);
            if (std::ranges::any_of(section->relocations,
                    [](const auto& rel) { return rel.type == image_relative32; })) mark_symbol("__ImageBase");
            if (pdata.owners.contains(section)) continue;
        }
        // Unwind tables do not keep the code they describe; the FDEs of
        // live code keep their LSDAs and personality routines.
        if (!section->alloc() || section->name == ".eh_frame") continue;
        for (const auto& relocation : section->relocations) {
            const auto index = relocation.symbol.value;
            mark(defining_section(*section->file, index));
            if (!bounds.empty() && index < section->file->symbols.size())
                mark_range(section->file->symbols[index].global);
        }
        mark_frames(*section, mark);
    }
    if (!pdata.owners.empty()) prune_pdata(pdata);
    // Non-allocated sections stay with a file that keeps an allocated
    // section: its debugging sections and those without relocations (so
    // MIPS .pdr goes), as in GNU ld.
    for (const auto& file : files_) {
        const bool kept = std::any_of(file->sections.begin(), file->sections.end(), [](const auto& section) {
            return section && section->live && section->alloc() && section->type != elf::sht_note;
        });
        if (!kept) continue;
        for (const auto& section : file->sections) {
            if (section && !section->alloc() && !section->group &&
                (debugging_section(section->name) || section->relocations.empty())) {
                mark(section.get());
            }
        }
    }
    // Undefined symbols that no live section refers to leave the symbol
    // table, as GNU ld hides them.
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (!section || !section->included() || (!section->alloc() && !options_.relocatable)) continue;
            for (const auto& relocation : section->relocations) {
                const auto index = relocation.symbol.value;
                if (index < file->symbols.size() && file->symbols[index].global) {
                    live_references_.insert(file->symbols[index].global);
                }
            }
        }
    }
    // A live relocation marks the original section of a just-symbols
    // definition. All imports from that section retain their binding.
    std::set<std::pair<std::uint32_t, std::uint32_t>> live_imports;
    for (const auto* entry : live_references_) {
        if (entry->imported_section)
            live_imports.emplace(entry->file->input_id, entry->imported_section);
    }
    const auto entry_name = options_.entry.value_or(script_.entry.value_or(default_entry_symbol));
    for (auto& entry : symbols_) {
        if (entry.imported_section && entry.file && !entry.forced_undefined && entry.name != entry_name &&
            !live_imports.contains({entry.file->input_id, entry.imported_section})) {
            entry.hidden = true;
        }
    }
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (section && !section->discarded && !section->live) {
                section->collected = true;
                if (options_.print_gc_sections) {
                    diagnostics_.note({}, "removing unused section '" + section->name +
                                              "' in file '" + file->name() + "'");
                }
            }
        }
    }
}

bool Link::gc_root_defined() const {
    if (!source_roots_.empty()) return true;
    std::vector<std::string> roots = options_.undefined;
    roots.insert(roots.end(), script_.externs.begin(), script_.externs.end());
    roots.push_back(options_.entry.value_or(script_.entry.value_or(default_entry_symbol)));
    return std::any_of(roots.begin(), roots.end(), [&](const std::string& name) {
        const auto* target = find(name);
        return target && target->defined() && target->section;
    });
}

bool Link::check_undefined() {
    std::map<const Symbol*, std::vector<std::string>> references;
    std::vector<const Symbol*> order;
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (!section || !section->included()) continue;
            for (const auto& relocation : section->relocations) {
                const auto index = relocation.symbol.value;
                if (index == 0 || index >= file->symbols.size()) continue;
                const auto* target = file->symbols[index].global;
                if (!target || target->defined() || target->weak || shared_definition(*target) ||
                    (options_.shared && (target->other & 3u) == elf::stv_default && !target->hidden) ||
                    target_->implicit_symbol(target->name)) {
                    continue;
                }
                auto& list = references[target];
                if (list.empty()) order.push_back(target);
                list.push_back(section->location(relocation.offset));
            }
        }
    }
    for (const auto* target : order) {
        const auto& list = references[target];
        const auto indirect = dependency_definitions_.find(target->name);
        auto suffix = indirect == dependency_definitions_.end() ? std::string{} :
            " (" + indirect->second.file->name + ": DSO missing from command line)";
        if (input_machine_ == coff_amd64) {
            const auto* cell = find("__imp_" + target->name);
            if (cell && (cell->defined() || cell->kind == Symbol::Kind::Lazy))
                suffix = " (DLL data auto-import requires a 64-bit .refptr cell, use '" + cell->name + "')";
        }
        for (std::size_t index = 0; index < list.size() && index < 3; ++index) {
            diagnostics_.command_error(list[index] + ": undefined reference to '" + target->name + "'" + suffix);
        }
        if (list.size() > 3) {
            diagnostics_.note({}, std::to_string(list.size() - 3) + " more references to '" +
                                      target->name + "'");
        }
    }
    return order.empty();
}

std::optional<std::uint64_t> Link::tombstone(const InputSection& section) const {
    // COFF keeps its own convention for debugging data.
    if (section.alloc() || section.file->object.format == assembler::Format::Coff) return std::nullopt;
    for (const auto& [pattern, value] : std::views::reverse(options_.dead_relocations)) {
        if (script::glob_match(pattern, section.name)) return value;
    }
    if (!section.name.starts_with(".debug")) return std::nullopt;
    // 0 ends a DWARF 4 range or location list and -1 selects a base address.
    if (section.name == ".debug_loc" || section.name == ".debug_ranges") return 1;
    return ~std::uint64_t{};
}

SymbolValue Link::symbol_value(const InputFile& file, std::uint32_t index) const {
    SymbolValue result;
    // No symbol: the addend alone, an absolute value.
    if (index == 0 || index >= file.symbols.size()) {
        result.absolute = true;
        return result;
    }
    const auto& entry = file.symbols[index];
    result.name = entry.name;
    result.indirect = entry.indirect;
    if (entry.global) {
        const auto& target = *entry.global;
        result.other = target.other;
        if (!target.defined()) {
            result.undefined = true;
            return result;
        }
        if (target.section) {
            if (!target.section->included()) {
                result.removed = true;
                return result;
            }
            result.output = target.section->output;
            result.unplaced = !target.section->output;
            result.value = section_address(*target.section, target.value);
        } else {
            // A script symbol of an output section moves with it.
            result.value = target.value;
            result.output = target.output;
            result.absolute = !target.output;
        }
        return result;
    }
    result.local = true;
    result.other = entry.other;
    result.section = entry.type == elf::stt_section;
    if (entry.shndx == shn_abs) {
        result.value = entry.value;
        result.absolute = true;
        return result;
    }
    if (entry.shndx == 0) {
        result.undefined = true;
        return result;
    }
    const auto* section = defining_section(file, index);
    if (!section || !section->included()) {
        result.removed = true;
        return result;
    }
    result.unplaced = !section->output || (section->merged && !section->merged->output);
    if (section->merged && result.section) {
        result.merge = section;
        return result;
    }
    result.output = section->output;
    result.value = section_address(*section, entry.value);
    return result;
}

void Link::prune_records() {
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (!section || !section->included() || section->relocations.empty()) continue;
            target_->prune(*section, [&](std::uint32_t index) { return foreign(*file, index); });
        }
    }
}

bool Link::foreign(const InputFile& file, std::uint32_t index) const {
    // GNU ld's test: no symbol, a definition another file supplies, or a
    // section the link dropped.
    if (index == 0 || index >= file.symbols.size()) return true;
    const auto& entry = file.symbols[index];
    if (entry.global) {
        const auto* section = entry.global->defined() ? entry.global->section : nullptr;
        return section && (section->file != &file || !section->included());
    }
    if (entry.shndx == 0 || entry.shndx >= file.sections.size()) return false;
    const auto* section = file.sections[entry.shndx].get();
    return section && !section->included();
}

std::optional<std::uint64_t> Link::symbol_address(const std::string& name) const {
    const auto* target = find(name);
    if (!target || !target->defined()) return std::nullopt;
    if (target->section) return section_address(*target->section, target->value);
    return target->value;
}

std::optional<std::uint64_t> Link::tls_base() const {
    // The TLS segment starts at its lowest TLS output section.
    std::optional<std::uint64_t> base;
    for (const auto& step : steps_) {
        const auto* output = step.placement && step.placement->emitted ? step.placement->output : nullptr;
        if (!output || !output->alloc() || (output->flags & elf::shf_tls) == 0) continue;
        if (!base || output->address < *base) base = output->address;
    }
    return base;
}

std::uint64_t Link::tls_end() const {
    std::uint64_t end = 0;
    for (const auto& step : steps_) {
        const auto* output = step.placement && step.placement->emitted ? step.placement->output : nullptr;
        if (output && output->alloc() && (output->flags & elf::shf_tls))
            end = std::max(end, output->address + output->size);
    }
    return end;
}

std::uint64_t Link::tls_alignment() const {
    std::uint64_t alignment = 1;
    for (const auto& step : steps_) {
        const auto* output = step.placement && step.placement->emitted ? step.placement->output : nullptr;
        if (output && output->alloc() && (output->flags & elf::shf_tls) != 0) {
            alignment = std::max(alignment, output->alignment);
        }
    }
    return alignment;
}

void Link::insert_section(InputSection& after, std::unique_ptr<InputSection> section) {
    for (auto& placement : placements_) {
        for (auto& item : placement->items) {
            const auto found = std::find(item.sections.begin(), item.sections.end(), &after);
            if (found == item.sections.end()) continue;
            item.sections.insert(std::next(found), section.get());
            section->keep = true;
            after.file->sections.push_back(std::move(section));
            return;
        }
    }
}

bool Link::check_cross_references() {
    // NOCROSSREFS: no relocation in one of the listed output sections may
    // refer to a symbol in another (with NOCROSSREFS_TO, in the first).
    if (script_.cross_references.empty()) return true;
    const auto listed = [](const script::CrossReferences& list, const OutputSection* section) {
        return section &&
               std::find(list.sections.begin(), list.sections.end(), section->name) != list.sections.end();
    };
    bool ok = true;
    for (const auto& file : files_) {
        for (const auto& section : file->sections) {
            if (!section || !section->included() || !section->output) continue;
            for (const auto& relocation : section->relocations) {
                const auto* target = defining_section(*file, relocation.symbol.value);
                if (!target || !target->included() || target->output == section->output) continue;
                for (const auto& list : script_.cross_references) {
                    const bool prohibited =
                        list.to ? (target->output->name == list.sections.front() &&
                                   std::find(list.sections.begin() + 1, list.sections.end(),
                                             section->output->name) != list.sections.end())
                                : (listed(list, section->output) && listed(list, target->output));
                    if (!prohibited) continue;
                    const auto& name = file->symbols[relocation.symbol.value].name;
                    diagnostics_.command_error(section->location(relocation.offset) +
                                               ": prohibited cross reference from " + section->output->name +
                                               " to '" + name + "' in " + target->output->name);
                    ok = false;
                    break;
                }
            }
        }
    }
    return ok;
}

void Link::depend_on_scripts() {
    for (const auto& path : sources_.loaded_paths()) depend(path);
    for (const auto& path : {options_.version_script, options_.sample_profile, options_.temporal_profile, options_.cache_map,
                             options_.stable_order.seed}) if (path) depend(*path);
    for (const auto& capture : options_.cache_traces) depend(capture.path);
}

bool Link::run(std::span<const std::string> scope_definitions) {
    script_.sysroot = options_.sysroot;
    const bool placed = options_.cache_map || !options_.cache_traces.empty();
    const bool mapped = placed || options_.print_cache_map;
    if (mapped && (options_.relocatable || options_.shared || options_.pie)) {
        diagnostics_.command_error("cache maps require a static final link");
        return false;
    }
    if (placed && options_.section_order) {
        diagnostics_.command_error("cache placement cannot be combined with --print-section-order");
        return false;
    }
    if (options_.binary_output && options_.relocatable) {
        diagnostics_.command_error("-r requires relocatable object output");
        return false;
    }
    if (options_.pie && options_.relocatable) {
        diagnostics_.command_error("-r and -pie may not be used together");
        return false;
    }
    if (options_.shared && (options_.pie || options_.relocatable)) {
        diagnostics_.command_error("-shared cannot be combined with -r or -pie");
        return false;
    }
    if (options_.sample_profile && options_.relocatable) {
        diagnostics_.command_error("-r and --sample-profile may not be used together");
        return false;
    }
    if (options_.temporal_profile && options_.relocatable) {
        diagnostics_.command_error("-r and --temporal-profile may not be used together");
        return false;
    }
    if (options_.section_order && !options_.sample_profile && !options_.temporal_profile) {
        diagnostics_.command_error("--print-section-order requires --sample-profile or --temporal-profile");
        return false;
    }
    if (options_.stable_order && !options_.section_order) {
        diagnostics_.command_error("stable section order options require --print-section-order");
        return false;
    }
    if (options_.stable_order.padding && !options_.stable_order.seed) {
        diagnostics_.command_error("--section-order-padding requires --section-order-seed");
        return false;
    }
    const auto definition = [&](const std::string& text) {
        const auto* source = sources_.add("--defsym", text);
        return script::parse_definition(*source, script_, sources_, diagnostics_);
    };
    for (std::size_t index = 0; index < options_.definitions_before_script; ++index) {
        if (!definition(options_.definitions[index])) return false;
    }
    const auto layout_start = script_.commands.size();
    script_.generated = options_.section_order;
    const auto& format = options_.image_format;
    if (!format.empty() && (options_.relocatable || options_.shared)) {
        diagnostics_.command_error("--oformat=" + format + " requires a static executable");
        return false;
    }
    if (options_.script) {
        std::string message;
        const auto* source = options_.process_script ? options_.process_script(*options_.script, sources_, diagnostics_, {})
                                                     : sources_.load(*options_.script, message);
        if (!source) {
            if (!message.empty()) diagnostics_.command_error(message);
            return false;
        }
        if (!script::parse(*source, script_, options_.library_paths, sources_, diagnostics_)) {
            return false;
        }
    } else if (options_.image_layout) {
        const auto* source = options_.process_script
            ? options_.process_script("<default script>", sources_, diagnostics_, std::move(*options_.image_layout))
            : sources_.add("<default script>", std::move(*options_.image_layout));
        if (!source || !script::parse(*source, script_, options_.library_paths, sources_, diagnostics_)) return false;
    }
    for (std::size_t index = options_.definitions_before_script; index < options_.definitions.size(); ++index) {
        if (!definition(options_.definitions[index])) return false;
    }
    if (!scope_definitions.empty()) {
        const auto first = script_.commands.size();
        for (const auto& text : scope_definitions) {
            if (!definition(text)) return false;
        }
        // Image commands read their values in source order. GNU scopes
        // retain the precedence of --defsym after -T.
        if (script_.images) {
            const auto begin = script_.commands.begin();
            std::rotate(begin + static_cast<std::ptrdiff_t>(layout_start), begin + static_cast<std::ptrdiff_t>(first),
                        script_.commands.end());
        }
    }
    if (script_.images && !script::resolve_formats(script_, options_.shipped_formats, sources_, diagnostics_))
        return false;
    if (!format.empty() && std::ranges::none_of(script_.commands, [&](const auto& command) {
            const auto* image = std::get_if<script::Image>(&command);
            return image && image->format_name == format;
        })) {
        diagnostics_.command_error("--oformat=" + format + " requires an image with [[format(" + format + ")]]");
        return false;
    }
    const bool needs_pie = std::ranges::any_of(script_.commands, [](const auto& command) {
        const auto* image = std::get_if<script::Image>(&command);
        return image && image->definition && image->definition->pie;
    });
    if (needs_pie) {
        if (options_.no_pie || options_.relocatable || options_.shared || mapped) {
            diagnostics_.command_error("image format requires a static position-independent executable");
            return false;
        }
        options_.pie = true;
    } else if (!format.empty() && options_.pie) {
        diagnostics_.command_error("--oformat=" + format + " requires a static executable");
        return false;
    }
    const bool has_layout = std::ranges::any_of(script_.commands, [](const auto& command) {
        return std::holds_alternative<script::Image>(command);
    });
    std::set<std::string_view> scopes;
    for (const auto& command : script_.commands) {
        if (const auto* scope = std::get_if<script::LinkScope>(&command)) scopes.insert(scope->name);
    }
    if (options_.profile_link && !scopes.contains(*options_.profile_link)) {
        diagnostics_.command_error("unknown --profile-link scope '" + *options_.profile_link + "'");
        return false;
    }
    if (!scopes.empty() && !options_.profile_link && mapped) {
        diagnostics_.command_error("cache maps with link scopes require --profile-link");
        return false;
    }
    if (!options_.link_maps.empty() && scopes.empty()) {
        diagnostics_.command_error("named -Map outputs require link scopes");
        return false;
    }
    if (!scopes.empty() && (scoped_ || options_.relocatable || options_.binary_output)) {
        diagnostics_.command_error("link scopes require a final ELF or image output script");
        return false;
    }
    if (script_.images && !has_layout) {
        if (scoped_ || options_.relocatable || options_.binary_output ||
            options_.executable_output || options_.map) {
            diagnostics_.error(*script_.images, "an output script without image layout requires named outputs");
            return false;
        }
        return run_output_script(false);
    }
    const auto discover_references = [&] {
        if (script_.images) return;
        each_expression(script_, [&](const script::Expression& expression, std::size_t command,
                                     const script::Assignment* conditional) {
            if (conditional && (!pending_provides_.contains(conditional->symbol) ||
                                find(conditional->symbol)->defined())) return;
            collect_references(expression, script_references_, &addressed_sections_, command,
                               conditional ? nullptr : &unconditional_references_);
        }, false, &script_references_);
    };
    discover_references();
    // Symbols the script defines need no archive member; the entry, -u, and
    // EXTERN symbols and the symbols the script reads may pull one in.
    define_script_symbols();
    for (const auto& name : options_.undefined) require(name, true);
    for (const auto& name : script_.externs) require(name, true);
    if (options_.entry || script_.entry) require(options_.entry.value_or(script_.entry.value_or("")));
    for (const auto& name : script_references_) require(name);
    if (!read_inputs(scopes)) return false;
    if (input_machine_ == coff_amd64 && options_.relocatable) return write_coff_object();
    if (input_machine_ == coff_amd64 && (options_.pie || runtime_linkage())) {
        diagnostics_.command_error("COFF objects do not support ELF runtime linkage");
        return false;
    }
    const auto required = options_.format.required_flags;
    if ((target_->output_flags() & required) != required) {
        diagnostics_.command_error("input ABI is incompatible with the requested output format");
        return false;
    }
    // The ABI flags of the admitted inputs can select RELA within ELF32.
    object_.rela = runtime_linkage() || options_.pie
        ? target_->dynamic_uses_rela(object_.elf64) : target_->uses_rela(object_.elf64);
    if (runtime_linkage()) {
        if (mapped) {
            diagnostics_.command_error("cache maps require a static final link");
            return false;
        }
        if (!supports_runtime_linking(object_.machine)) {
            diagnostics_.command_error("dynamic linking is unsupported for this ELF target");
            return false;
        }
        if (script_.images || scoped_ || !scopes.empty() || options_.binary_output ||
            !options_.image_outputs.empty()) {
            diagnostics_.command_error("dynamic linking requires a single ELF output");
            return false;
        }
        if (!read_shared_dependencies() || !read_version_script()) return false;
    }
    // A script with INSERT augments the default script instead of
    // replacing it.
    if (options_.pie && target_->relative_relocation() == 0) {
        diagnostics_.command_error("position-independent executables are not supported for ELF machine " +
                                   std::to_string(object_.machine));
        return false;
    }
    if (!script_.images && (!options_.script || script_.has_insert)) {
        const auto first = script_.commands.size();
        const auto kind = options_.relocatable ? OutputKind::Relocatable :
                          position_independent() ? OutputKind::PositionIndependent : OutputKind::Executable;
        auto text = target_->default_script(kind);
        if (runtime_linkage() || (options_.pie && !object_.rela))
            text = runtime_script(std::move(text));
        const auto* source = sources_.add("<default script>", std::move(text));
        if (!script::parse(*source, script_, {}, sources_, diagnostics_)) return false;
        // The default relocatable script places each output at VMA zero.
        if (options_.relocatable) {
            for (auto i = first; i < script_.commands.size(); ++i) {
                auto* section = std::get_if<script::OutputSection>(&script_.commands[i]);
                if (section && !section->address) section->address = std::make_unique<script::Expression>();
            }
        }
    }
    discover_references();
    define_script_symbols();
    // An active PROVIDE may reference another provided symbol or an archive.
    const auto state = [&] {
        return std::tuple{script_references_.size(), unconditional_references_.size(), files_.size()};
    };
    for (;;) {
        const auto previous = state();
        define_script_symbols(true);
        discover_references();
        for (const auto& name : script_references_) require(name);
        if (previous == state()) break;
    }
    if (input_machine_ == coff_amd64) {
        if (!collect_coff_exports()) return false;
    } else if (options_.import_library || options_.output_def || options_.exclude_all ||
               options_.export_all || !options_.exclude_symbols.empty() || !exports_.empty()) {
        diagnostics_.command_error("Windows export options require COFF input");
        return false;
    }
    resolve_externs();
    if (!check_shared_undefined()) return false;
    const auto exports = options_.export_list ? collect_exports() : std::set<std::string>{};
    merge_properties();
    target_->merge_sections(included_sections(), diagnostics_);
    if (diagnostics_.errors() != 0) return false;
    if (options_.relocatable) {
        // GNU ld keeps the inputs' empty .note.GNU-stack, executable when
        // one of them asks for an executable stack.
        InputFile* noted = nullptr;
        bool executable = false;
        for (const auto& file : files_) {
            if (!file->stack_note) continue;
            if (!noted) noted = file.get();
            executable = executable || file->executable_stack;
        }
        if (noted) {
            auto note = std::make_unique<InputSection>();
            note->file = noted;
            note->name = ".note.GNU-stack";
            note->flags = executable ? elf::shf_execinstr : 0;
            note->keep = true;
            noted->sections.push_back(std::move(note));
        }
        // A relocatable link keeps common symbols common unless -d.
        if (options_.define_common) allocate_commons();
        if (script_.images) {
            diagnostics_.error(*script_.images, "-r requires an ELF section layout; IMAGES produces final images");
            return false;
        }
        parse_frames();
        if (options_.gc_sections && !options_.keep_exported && !gc_root_defined()) {
            diagnostics_.command_error("--gc-sections requires a defined symbol root specified by -e or -u");
            return false;
        }
        if (!place_sections()) return false;
        edit_frames(true);
        return write_relocatable() && write_export_list(exports);
    }
    if (input_machine_ != coff_amd64) allocate_commons();
    parse_frames();
    if (options_.eh_frame_header) create_frame_header();
    // The final ABI flags (notably ARM hard float) select the loader.
    auto target_sections = target_->create_sections(included_sections());
    create_iplt();
    if (runtime_linkage()) create_runtime_sections();
    else if (options_.pie) create_dynamic_sections();
    for (auto& created : target_sections) {
        created->keep = true;
        created->file->sections.push_back(std::move(created));
    }
    auto created_symbols = target_->created_symbols();
    if (dynamic_) created_symbols.push_back({"_DYNAMIC", dynamic_});
    for (const auto& [name, section, offset] : created_symbols) {
        auto& defined = symbol(name);
        if (defined.defined()) continue;
        defined.kind = Symbol::Kind::Defined;
        defined.section = section;
        defined.value = offset;
        defined.type = elf::stt_object;
        defined.other = elf::stv_hidden;
        defined.file = section->file;
    }
    if (!place_sections()) return false;
    if (input_machine_ == coff_amd64) {
        for (const auto& file : files_) {
            for (const auto& group : file->groups) {
                if (!group.selection || !file->sections[group.members.front()]->discarded) continue;
                for (auto member : group.members) file->sections[member]->discarded = true;
            }
        }
    }
    if (options_.gc_sections) collect_garbage();
    if (options_.icf != Options::Icf::None)
        fold_functions(placements_, included_sections(), symbols_, *target_, options_.icf == Options::Icf::Safe);
    if (script_.images && !check_unplaced()) return false;
    for (auto& placement : placements_) {
        for (auto& item : placement->items) {
            std::erase_if(item.sections, [](const InputSection* section) { return !section->included(); });
            std::ranges::stable_partition(item.sections, &InputSection::first);
            // GNU ld leaves out empty output sections before it edits
            // .eh_frame and .pdr, so editing does not remove a section.
            for (const auto* section : item.sections) {
                // A dynamic section stays even when empty, for its tag.
                if (section->size != 0 || section->first || section == dynamic_relocations_) placement->keep = true;
            }
        }
    }
    if (property_ && property_->included()) target_->set_gnu_features(feature_bits_);
    if (!runtime_linkage()) {
        relax_tls();
        if (diagnostics_.errors() || !check_undefined()) return false;
        target_->size_sections(included_sections());
    }
    prune_records();
    // Editing .eh_frame may exclude trailing input sections, which keep
    // their place without contents (GNU ld's SEC_EXCLUDE).
    edit_frames(false);
    merge_sections();
    if (runtime_linkage()) {
        if (!plan_runtime_relocations() || !check_undefined()) return false;
        target_->size_runtime_sections(included_sections(), *runtime_.gotplt, *runtime_.got,
                                       runtime_fixups_, runtime_relocations_);
    }
    size_iplt();
    const ContextFactory factory = [this](const InputSection& section) { return context(section); };
    if (dynamic_) size_dynamic_relocations(position_independent() ?
        target_->relative_relocations(included_sections(), factory) : 0);
    std::function<bool()> finish_section_order;
    if (!options_.profile_link && (options_.sample_profile || options_.temporal_profile) &&
        !order_sections(finish_section_order)) return false;
    // Lay out again until the program headers that SIZEOF_HEADERS counts,
    // the target's thunks, and the dynamic relocations settle.
    bool has_thunks = false;
    const Insert insert = [this, &has_thunks](InputSection& after, std::unique_ptr<InputSection> section) {
        has_thunks = true;
        insert_section(after, std::move(section));
    };
    for (int attempt = 0;; ++attempt) {
        if (!layout() || !build_segments()) return false;
        bool again = false;
        if (uses_headers_size_ && segments_.size() != segment_estimate_ && attempt < 4) {
            segment_estimate_ = segments_.size();
            again = true;
        }
        std::vector<OutputSection*> emitted;
        for (const auto& step : steps_) {
            if (step.placement && step.placement->output && step.placement->emitted) {
                emitted.push_back(step.placement->output);
            }
        }
        if (target_->add_thunks(emitted, factory, insert)) again = true;
        if (target_->relax_sections(emitted, factory, options_.relax)) again = true;
        if (diagnostics_.errors() != 0) return false;
        if (dynamic_) {
            const auto count = position_independent() ? target_->relative_relocations(included_sections(), factory) : 0;
            if (count != relative_count_) {
                size_dynamic_relocations(count);
                again = true;
            }
        }
        if (!again) break;
        if (attempt == 32) {
            diagnostics_.command_error("the layout does not settle: section sizes or dynamic relocations keep changing");
            return false;
        }
    }
    const bool replay_layout = !options_.profile_link && mapped;
    // TLS relaxation rewrites input bytes and fixups. Fingerprint and
    // validate the same form in both the capture and the replay link.
    if (replay_layout) finish_tls();
    if (placed && !options_.profile_link &&
        (diagnostics_.errors() || !apply_cache_map(has_thunks))) return false;
    if (!check_cross_references()) return false;
    target_->finish_sections(gp());
    assign_offsets();
    if (!replay_layout) finish_tls();
    if (diagnostics_.errors() || !write_contents() ||
        (options_.fatal_warnings && diagnostics_.warnings())) return false;
    if (options_.print_cache_map && !options_.profile_link && !write_cache_map()) return false;
    if (scoped_) return !finish_section_order || finish_section_order();
    if (script_.images && options_.executable_output && !options_.binary_output) {
        const script::Image* only = nullptr;
        for (const auto& command : script_.commands) {
            const auto* image = std::get_if<script::Image>(&command);
            if (!image || image->end) continue;
            if (only) { only = nullptr; break; }
            only = image;
        }
        if (only && only->definition) {
            options_.image_outputs.emplace_back(only->name, options_.output);
            options_.executable_output = false;
        }
    }
    if ((!scopes.empty() || !options_.image_outputs.empty()) && !run_output_script(true)) return false;
    if (options_.executable_output) {
        if (options_.binary_output) {
            if (!write_raw_image(options_.output, std::nullopt)) return false;
        } else if (!write_executable(options_.output)) return false;
    }
    if (!write_coff_exports()) return false;
    if (options_.map) write_map(*options_.map);
    return diagnostics_.errors() == 0 && write_export_list(exports) &&
           (!finish_section_order || finish_section_order());
}

bool link(const Options& options, TargetLookup lookup, Diagnostics& diagnostics) {
    Link session(options, lookup, diagnostics);
    if (!session.run()) return false;
    session.depend_on_scripts();
    return true;
}

} // namespace cross::linker
