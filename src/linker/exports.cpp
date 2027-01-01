// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"
#include "linker/reader.hpp"
#include "assembler/coff_writer.hpp"
#include "assembler/elf_writer.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace cross::linker {
namespace {

std::string upper(std::string text) {
    for (auto& c : text) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    return text;
}

bool eligible(const Symbol& symbol) {
    const std::string_view name = symbol.name;
    if (!symbol.section || !symbol.file || symbol.script || symbol.hidden || !symbol.section->included() ||
        !symbol.section->alloc() || symbol.section->name.starts_with(".idata")) return false;
    const auto& file = *symbol.file;
    const auto path = std::filesystem::path(file.path).filename().string();
    if (!file.member.empty()) {
        for (std::string_view base : {"libcegcc", "libcygwin", "libgcc", "libgcc_s", "libstdc++", "libmingw32",
                                      "libmingwex", "libg2c", "libsupc++", "libobjc", "libgcj", "libmsvcrt",
                                      "libmsvcrt-os", "libucrt", "libucrtapp", "libucrtbase", "libpthread",
                                      "libwinpthread"}) {
            if (path.starts_with(base) && path.size() > base.size() &&
                (path[base.size()] == '.' || path[base.size()] == '-')) return false;
        }
    }
    for (auto object : {"crt0.o", "crt1.o", "crt2.o", "dllcrt1.o", "dllcrt2.o",
                        "gcrt0.o", "gcrt1.o", "gcrt2.o", "crtbegin.o", "crtend.o"})
        if ((file.member.empty() ? path : file.member) == object) return false;
    for (auto skip : {"_NULL_IMPORT_DESCRIPTOR", "__NULL_IMPORT_DESCRIPTOR", "DllMain", "DllEntryPoint",
                      "DllMainCRTStartup", "_DllMainCRTStartup", "_pei386_runtime_relocator", "do_pseudo_reloc",
                      "impure_ptr", "_impure_ptr", "_fmode", "environ", "__dso_handle", "_tls_used", "_tls_index",
                      "_tls_start", "_tls_end"})
        if (name == skip) return false;
    for (auto prefix : {".", "__rtti_", "__builtin_", "__nm_", "_head_", "__imp_", "_IMPORT_DESCRIPTOR_",
                        "__IMPORT_DESCRIPTOR_", "__cross_tls_"})
        if (name.starts_with(prefix)) return false;
    return !name.ends_with("_iname") && !name.ends_with("_NULL_THUNK_DATA");
}

} // namespace

bool Link::parse_def(std::string_view text, const std::string& path) {
    bool exports = false;
    for (unsigned line = 1; !text.empty(); ++line) {
        const auto end = text.find('\n');
        auto rest = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        const auto where = path + ":" + std::to_string(line);
        const auto error = [&](std::string_view reason) {
            diagnostics_.command_error(where + ": " + std::string(reason));
            return false;
        };
        std::vector<std::string> words;
        while (!rest.empty()) {
            const auto start = rest.find_first_not_of(" \t\r");
            if (start == rest.npos || rest[start] == ';') break;
            rest.remove_prefix(start);
            if (rest.front() == '"') {
                const auto close = rest.find('"', 1);
                if (close == rest.npos || close == 1) return error("invalid quoted name");
                words.emplace_back(rest.substr(1, close - 1));
                rest.remove_prefix(close + 1);
            } else {
                const auto n = rest.front() == '=' ? 1 : rest.find_first_of(" \t\r;=\"");
                words.emplace_back(rest.substr(0, n));
                rest.remove_prefix(words.back().size());
            }
        }
        if (words.empty()) continue;
        const auto command = upper(words.front());
        if (command == "LIBRARY" || command == "NAME") {
            if (words.size() != 2 || words[1] == "=") return error("expected a module name");
            module_name_ = std::filesystem::path(words[1]).filename().string();
            if (module_name_.find('.') == module_name_.npos) module_name_ += command == "LIBRARY" ? ".dll" : ".exe";
            exports = false;
            continue;
        }
        std::size_t i = 0;
        if (command == "EXPORTS") {
            exports = true;
            if (++i == words.size()) continue;
        }
        if (!exports) return error("expected LIBRARY, NAME or EXPORTS");
        auto& item = exports_.emplace_back();
        item.location = where;
        item.name = item.target = words[i++];
        if (item.name == "=" || item.name.starts_with('@')) return error("expected an export name");
        if (i < words.size() && words[i] == "=") {
            if (++i == words.size() || words[i] == "=") return error("expected an export target");
            item.target = words[i++];
        }
        for (; i < words.size(); ++i) {
            const auto word = upper(words[i]);
            if (word == "DATA" && !item.data) item.data = true;
            else if (word == "PRIVATE" && !item.private_import) item.private_import = true;
            else if (word == "NONAME" && !item.noname) item.noname = true;
            else if (word.starts_with('@') && !item.ordinal) {
                const auto last = word.data() + word.size();
                const auto result = std::from_chars(word.data() + 1, last, item.ordinal);
                if (result.ptr != last || result.ec != std::errc{} || !item.ordinal || item.ordinal > 65535)
                    return error("invalid export ordinal");
            } else return error("invalid export attribute '" + words[i] + "'");
        }
        if (item.noname && !item.ordinal) return error("NONAME requires an ordinal");
    }
    return true;
}

bool Link::collect_coff_exports() {
    std::set<std::string> excluded;
    const auto exclude = [&](std::string_view names) {
        while (!names.empty()) {
            const auto end = names.find_first_of(",:");
            excluded.emplace(names.substr(0, end));
            names.remove_prefix(end == names.npos ? names.size() : end + 1);
        }
    };
    for (const auto& names : options_.exclude_symbols) exclude(names);
    // Both explicit exports and include directives can fetch archive members
    // with further directives.
    std::size_t next = 0;
    const auto require_exports = [&] {
        while (next < exports_.size()) {
            const auto& item = exports_[next++];
            if (item.name == item.target || item.target.find('.') == std::string::npos) require(item.target, true);
        }
    };
    require_exports();
    for (std::size_t i = 0; i < files_.size(); ++i) {
        const auto& file = *files_[i];
        for (const auto& option : file.directives) {
            if (option.starts_with("export:")) {
                auto spec = option.substr(7);
                std::ranges::replace(spec, ',', ' ');
                if (!parse_def("EXPORTS " + spec, file.name() + "(.drectve)")) return false;
            } else if (option.starts_with("exclude-symbols:")) exclude(option.substr(16));
            else if (option.starts_with("include:")) {
                script_.externs.push_back(option.substr(8));
                require(script_.externs.back(), true);
            }
        }
        require_exports();
    }
    finish_coff_symbols();
    std::set<std::string> names;
    std::set<unsigned> ordinals;
    unsigned low = 65536, high = 0;
    for (auto& item : exports_) {
        const auto error = [&](const std::string& reason) {
            diagnostics_.command_error(item.location + ": " + reason + " '" + item.name + "'");
            return false;
        };
        if (!names.insert(item.name).second) return error("duplicate export");
        if (item.ordinal) {
            if (!ordinals.insert(item.ordinal).second) return error("duplicate ordinal for export");
            low = std::min(low, item.ordinal);
            high = std::max(high, item.ordinal);
        }
        const auto* entry = find(item.target);
        if (!entry || !entry->defined()) {
            if (item.target != item.name && (item.target.find('.') != std::string::npos) &&
                !item.target.starts_with('.') && !item.target.ends_with('.')) continue;
            return error("unknown export target '" + item.target + "' for");
        }
        item.symbol = entry;
        if (entry->section) {
            source_roots_.insert(entry->section);
            if (!(entry->section->flags & elf::shf_execinstr)) item.data = true;
        }
    }
    if (!options_.exclude_all && (options_.export_all || (dll_ && exports_.empty()))) {
        for (const auto& entry : symbols_) {
            if (!eligible(entry) || names.contains(entry.name) || excluded.contains(entry.name)) continue;
            if (const auto* imp = find("__imp_" + entry.name); imp && imp->defined()) continue;
            auto& item = exports_.emplace_back();
            item.name = item.target = entry.name;
            item.symbol = &entry;
            item.data = !(entry.section->flags & elf::shf_execinstr);
            source_roots_.insert(entry.section);
        }
    }
    if (exports_.size() > 65535) {
        diagnostics_.command_error("more than 65535 exports");
        return false;
    }
    std::ranges::sort(exports_, {}, &Export::name);
    unsigned candidate = high > exports_.size() ? std::min(low, high - static_cast<unsigned>(exports_.size()) + 1) : 1;
    for (auto& item : exports_) {
        if (item.ordinal) continue;
        while (ordinals.contains(candidate)) ++candidate;
        item.ordinal = candidate++;
    }
    return true;
}

namespace {
using Bytes = std::vector<std::uint8_t>;
using assembler::ByteWriter;
using assembler::CoffSection;
namespace coff = assembler::coff;

struct ImportLibrary {
    std::vector<Bytes> objects;
    std::vector<std::pair<std::string, std::size_t>> index;

    void add(Bytes bytes, std::string name) {
        index.emplace_back(std::move(name), objects.size());
        objects.push_back(std::move(bytes));
    }

    // Consumers of short members reference the descriptor by its stem.
    // Its two undefined symbols pull in the directory and array terminators.
    void descriptors(const std::string& dll, Diagnostics& diagnostics) {
        const auto stem = std::filesystem::path(dll).stem().string();
        const auto head = "__IMPORT_DESCRIPTOR_" + stem;
        const auto tail = "\x7f" + stem + "_NULL_THUNK_DATA";
        const std::string null = "__NULL_IMPORT_DESCRIPTOR";
        const auto part = [](std::string name, unsigned alignment, std::size_t size, std::uint16_t number) {
            CoffSection section{std::move(name), coff::scn_mem_read | coff::scn_mem_write |
                                coff::scn_cnt_initialized_data, alignment, size, number};
            section.data.resize(size);
            return section;
        };
        auto directory = part(".idata$2", 4, 20, 1);
        auto filename = part(".idata$6", 2, dll.size() + 1, 2);
        std::ranges::copy(dll, filename.data.begin());
        directory.relocations = {{12, 3, {2}}, {0, 3, {3}}, {16, 3, {4}}};
        constexpr std::uint8_t section = 104;
        add(assembler::encode_coff(coff_amd64, 0, {directory, filename},
            {{head, 0, 1, 0, coff::sym_class_external}, {".idata$2", 0, 1, 0, section},
             {".idata$6", 0, 2, 0, coff::sym_class_static}, {".idata$4", 0, 0, 0, section},
             {".idata$5", 0, 0, 0, section}, {null, 0, 0, 0, coff::sym_class_external},
             {tail, 0, 0, 0, coff::sym_class_external}}, diagnostics), head);
        add(assembler::encode_coff(coff_amd64, 0, {part(".idata$3", 4, 20, 1)},
            {{null, 0, 1, 0, coff::sym_class_external}}, diagnostics), null);
        add(assembler::encode_coff(coff_amd64, 0, {part(".idata$5", 8, 8, 1), part(".idata$4", 8, 8, 2)},
            {{tail, 0, 1, 0, coff::sym_class_external}}, diagnostics), tail);
    }

    Bytes archive(const std::string& dll) const {
        const auto header = [](std::string name, std::size_t size) {
            std::ostringstream out;
            out << std::left << std::setw(16) << name << std::setw(12) << 0 << std::setw(6) << 0
                << std::setw(6) << 0 << std::setw(8) << 644 << std::setw(10) << size << "`\n";
            return out.str();
        };
        const auto padded = [](std::size_t n) { return n + n % 2; };
        std::size_t size = 4 + index.size() * 4;
        for (const auto& entry : index) size += entry.first.size() + 1;
        const bool long_name = dll.size() > 15;
        std::size_t offset = 8 + 60 + padded(size) + (long_name ? 60 + padded(dll.size() + 2) : 0);
        std::vector<std::size_t> positions;
        for (const auto& bytes : objects) {
            positions.push_back(offset);
            offset += 60 + padded(bytes.size());
        }
        ByteWriter out(true);
        const auto text = [&](const std::string& s) { out.data().insert(out.data().end(), s.begin(), s.end()); };
        const auto pad = [&] { if (out.size() % 2) out.u8('\n'); };
        text("!<arch>\n");
        text(header("/", size));
        out.u32(index.size());
        for (const auto& entry : index) out.u32(positions[entry.second]);
        for (const auto& entry : index) { text(entry.first); out.u8(0); }
        pad();
        if (long_name) {
            text(header("//", dll.size() + 2));
            text(dll + "/\n");
            pad();
        }
        for (const auto& bytes : objects) {
            text(header(long_name ? "/0" : dll + "/", bytes.size()));
            out.bytes(bytes);
            pad();
        }
        return std::move(out.data());
    }
};

Bytes short_import(const std::string& dll, const std::string& name, bool data, bool noname, unsigned hint) {
    ByteWriter out(false);
    out.u32(0xffff0000);
    out.u16(0);
    out.u16(coff_amd64);
    out.u32(0);
    out.u32(name.size() + dll.size() + 2);
    out.u16(hint);
    out.u16((noname ? 0 : 4) | (data ? 1 : 0));
    for (const auto* text : {&name, &dll}) {
        out.data().insert(out.data().end(), text->begin(), text->end());
        out.u8(0);
    }
    return std::move(out.data());
}
} // namespace

// Treat the DLL's named exports as lazy short imports. Only archive
// extraction builds an IAT entry or a thunk.
std::optional<Archive> read_dll(std::span<const std::uint8_t> bytes, const std::string& path,
                                Diagnostics& diagnostics) {
    const Reader in(bytes, false);
    const auto bad = [&]() -> std::optional<Archive> {
        diagnostics.command_error(path + ": invalid AMD64 DLL or export directory");
        return {};
    };
    if (!in.contains(0, 64)) return bad();
    const auto pe = in.u32(60);
    if (!in.contains(pe, 24) || in.u32(pe) != 0x4550 || in.u16(pe + 4) != coff_amd64 ||
        !(in.u16(pe + 22) & 0x2000)) return bad();
    const auto opt = pe + 24;
    const auto length = in.u16(pe + 20);
    const auto count = in.u16(pe + 6);
    if (length < 120 || !in.contains(opt, length + 40 * count) || in.u16(opt) != 0x20b ||
        !in.u32(opt + 108)) return bad();
    const auto directory = in.u32(opt + 112);
    const auto size = in.u32(opt + 116);
    const auto section = [&](std::uint64_t rva) -> std::uint64_t {
        for (auto at = opt + length; at < opt + length + 40 * count; at += 40)
            if (rva - in.u32(at + 12) < std::max(in.u32(at + 8), in.u32(at + 16))) return at;
        return 0;
    };
    const auto offset = [&](std::uint64_t rva, std::uint64_t n) -> std::uint64_t {
        const auto at = section(rva);
        if (!at) return 0;
        const auto delta = rva - in.u32(at + 12);
        const auto raw = in.u32(at + 20);
        if (!raw || delta + n > in.u32(at + 16) || !in.contains(raw + delta, n)) return 0;
        return raw + delta;
    };
    const auto string = [&](std::uint64_t rva) -> std::string {
        const auto at = offset(rva, 1);
        if (!at) return {};
        const auto head = section(rva);
        const auto end = std::min<std::uint64_t>(bytes.size(), in.u32(head + 20) + in.u32(head + 16));
        auto pos = at;
        while (pos < end && bytes[pos]) ++pos;
        if (pos == end) return {};
        return {reinterpret_cast<const char*>(bytes.data() + at), pos - at};
    };
    Archive archive;
    archive.path = path;
    if (!directory && !size) return archive;
    const auto dir = offset(directory, 40);
    if (!dir || size < 40) return bad();
    const auto dll = string(in.u32(dir + 12));
    const auto entries = in.u32(dir + 20);
    const auto names = in.u32(dir + 24);
    const auto functions = offset(in.u32(dir + 28), entries * 4);
    const auto pointers = offset(in.u32(dir + 32), names * 4);
    const auto ordinals = offset(in.u32(dir + 36), names * 2);
    if (dll.empty() || names > 65536 || (names && (!functions || !pointers || !ordinals))) return bad();
    for (unsigned i = 0; i < names; ++i) {
        const auto name = string(in.u32(pointers + i * 4));
        const auto index = in.u16(ordinals + i * 2);
        if (index >= entries || name.empty()) return bad();
        const auto rva = in.u32(functions + index * 4);
        const auto home = section(rva);
        if (!home) return bad();
        const bool data = rva - directory >= size &&
            !(in.u32(home + 36) & (coff::scn_mem_execute | coff::scn_cnt_code));
        auto member = short_import(dll, name, data, false, i);
        archive.symbols.emplace_back("__imp_" + name, archive.members.size());
        if (!data) archive.symbols.emplace_back(name, archive.members.size());
        archive.members.push_back({dll, archive.bytes.size(), member.size()});
        archive.bytes.insert(archive.bytes.end(), member.begin(), member.end());
    }
    return archive;
}

bool Link::write_coff_exports() {
    const auto fail = [&](const std::filesystem::path& path) {
        diagnostics_.command_error("cannot write '" + path.string() + "'");
        return false;
    };
    if (options_.output_def) {
        std::ofstream out(*options_.output_def);
        out << "LIBRARY " << std::quoted(module_name_) << "\nEXPORTS\n";
        for (const auto& item : exports_) {
            out << "    " << item.name;
            if (item.name != item.target) out << '=' << item.target;
            out << " @" << item.ordinal;
            if (item.noname) out << " NONAME";
            if (item.data) out << " DATA";
            if (item.private_import) out << " PRIVATE";
            out << '\n';
        }
        out.close();
        if (!out) return fail(*options_.output_def);
    }
    if (options_.import_library) {
        ImportLibrary archive;
        archive.descriptors(module_name_, diagnostics_);
        unsigned hint = 0;
        for (const auto& item : exports_) {
            const auto number = item.noname ? item.ordinal : hint++;
            if (item.private_import) continue;
            if (!item.data) archive.index.emplace_back(item.name, archive.objects.size());
            archive.add(short_import(module_name_, item.name, item.data, item.noname, number),
                        "__imp_" + item.name);
        }
        const auto bytes = archive.archive(module_name_);
        std::ofstream out(*options_.import_library, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) return fail(*options_.import_library);
    }
    return true;
}
} // namespace cross::linker
