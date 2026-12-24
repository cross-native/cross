// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/assembly_format.hpp"

#include <algorithm>

namespace cross {
namespace {

std::string quoted(std::string_view value) {
    return '"' + std::string(value) + '"';
}

std::string assembly_name(std::string_view name) {
    const bool simple = !name.empty() &&
        std::all_of(name.begin(), name.end(), [](unsigned char ch) {
            return (ch >= 'a' && ch <= 'z') ||
                   (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' ||
                   ch == '$';
        });
    return simple ? std::string(name) : quoted(name);
}

std::string elf_flags(const AssemblySectionRequest& request) {
    std::string result;
    if (request.kind == AssemblySectionKind::Code) result = "ax";
    else if (request.kind == AssemblySectionKind::ReadOnlyData) result = "a";
    else result = "aw";
    if (request.kind == AssemblySectionKind::ThreadData ||
        request.kind == AssemblySectionKind::ThreadZeroFill) result += 'T';
    if (request.string_entry_size) result += "MS";
    else if (request.constant_entry_size) result += 'M';
    if (request.retain) result += 'R';
    return result;
}

std::string coff_flags(AssemblySectionKind kind) {
    switch (kind) {
    case AssemblySectionKind::Code: return "xr";
    case AssemblySectionKind::ReadOnlyData: return "dr";
    case AssemblySectionKind::WritableData: return "dw";
    case AssemblySectionKind::ZeroFill:
    case AssemblySectionKind::NoInit: return "bw";
    case AssemblySectionKind::ThreadData:
    case AssemblySectionKind::ThreadZeroFill: return "dw";
    }
    return {};
}

bool zero_fill(AssemblySectionKind kind) {
    return kind == AssemblySectionKind::ZeroFill ||
           kind == AssemblySectionKind::NoInit ||
           kind == AssemblySectionKind::ThreadZeroFill;
}

// The ELF type that GNU as and LLVM give a section of this name, such as
// .init_array.00101, or else the one its contents need.
std::string_view elf_type(const AssemblySectionRequest& request) {
    const auto named = [&](std::string_view prefix) {
        return request.name == prefix ||
               (request.name.starts_with(prefix) &&
                request.name[prefix.size()] == '.');
    };
    if (zero_fill(request.kind)) return "@nobits";
    if (named(".init_array")) return "@init_array";
    if (named(".fini_array")) return "@fini_array";
    if (named(".preinit_array")) return "@preinit_array";
    return "@progbits";
}

std::optional<std::string> macho_directive(
    const AssemblySectionRequest& request, std::string& error,
    std::string* identity = nullptr) {
    if (request.kind == AssemblySectionKind::ThreadData ||
        request.kind == AssemblySectionKind::ThreadZeroFill) {
        error = "runtime-free TLS sections are not implemented for Mach-O";
        return std::nullopt;
    }
    std::string_view segment;
    std::string_view section;
    std::string_view attributes;

    if (!request.custom) {
        switch (request.kind) {
        case AssemblySectionKind::Code:
            if (request.name.starts_with(".text.hot.")) {
                return ".section __TEXT,__text_hot,regular,pure_instructions";
            }
            if (request.name.starts_with(".text.unlikely.")) {
                return ".section __TEXT,__text_cold,regular,pure_instructions";
            }
            return ".section __TEXT,__text,regular,pure_instructions";
        case AssemblySectionKind::ReadOnlyData:
            return ".section __TEXT,__const";
        case AssemblySectionKind::WritableData:
            return ".section __DATA,__data";
        case AssemblySectionKind::ZeroFill:
            return ".section __DATA,__bss,zerofill";
        case AssemblySectionKind::NoInit:
            return ".section __DATA,__noinit,zerofill";
        case AssemblySectionKind::ThreadData:
        case AssemblySectionKind::ThreadZeroFill: break;
        }
    }

    const auto first_comma = request.name.find(',');
    if (first_comma == std::string_view::npos) {
        segment = request.kind == AssemblySectionKind::Code ||
                          request.kind == AssemblySectionKind::ReadOnlyData
                      ? "__TEXT"
                      : "__DATA";
        section = request.name;
    } else {
        segment = request.name.substr(0, first_comma);
        const auto remainder = request.name.substr(first_comma + 1);
        const auto second_comma = remainder.find(',');
        section = remainder.substr(0, second_comma);
        if (second_comma != std::string_view::npos) {
            attributes = remainder.substr(second_comma + 1);
        }
    }
    if (segment.empty() || section.empty()) {
        error = "Mach-O section must have nonempty segment and section names";
        return std::nullopt;
    }
    if (segment.size() > 16 || section.size() > 16) {
        error = "Mach-O segment and section names may contain at most 16 bytes";
        return std::nullopt;
    }

    std::string result = ".section " + assembly_name(segment) + ',' +
                         assembly_name(section);
    if (identity) *identity = result;
    if (!attributes.empty()) {
        result += ',' + std::string(attributes);
    } else if (request.kind == AssemblySectionKind::Code) {
        result += ",regular,pure_instructions";
    } else if (zero_fill(request.kind)) {
        result += ",zerofill";
    }
    return result;
}

} // namespace

AssemblySectionKind shared_section_kind(AssemblySectionKind first, AssemblySectionKind second) {
    if (first == second) return first;
    const auto thread = [](AssemblySectionKind kind) {
        return kind == AssemblySectionKind::ThreadData || kind == AssemblySectionKind::ThreadZeroFill;
    };
    if (thread(first) && thread(second)) return AssemblySectionKind::ThreadData;
    return zero_fill(first) && zero_fill(second) ? AssemblySectionKind::ZeroFill
                                                 : AssemblySectionKind::WritableData;
}

std::pair<std::string, std::string> named_section_properties(
    ObjectFormat format, const AssemblySectionRequest& request) {
    if (format == ObjectFormat::MachO) {
        std::string identity, error;
        const auto directive = macho_directive(request, error, &identity);
        if (!directive) return {};
        const auto flags = directive->size() == identity.size()
            ? "regular" : directive->substr(identity.size() + 1);
        return {std::move(identity), flags};
    }
    return {std::string(request.name), format == ObjectFormat::Elf ? elf_flags(request) : coff_flags(request.kind)};
}

std::optional<std::string> assembly_section_directive(
    ObjectFormat format, const AssemblySectionRequest& request,
    std::string& error, GroupSections* sections) {
    error.clear();
    if (request.name.empty()) {
        error = "section name cannot be empty";
        return std::nullopt;
    }
    const bool grouped = !request.group.empty();
    switch (format) {
    case ObjectFormat::Elf: {
        if (!grouped && !request.retain && !sections) {
            if (request.name == ".text") return ".text";
            if (request.name == ".data") return ".data";
            if (request.name == ".bss") return ".bss";
        }
        const auto entry_size = request.string_entry_size ? request.string_entry_size
                                                          : request.constant_entry_size;
        auto directive = ".section " + quoted(request.name) + ",\"" +
               elf_flags(request) + (grouped ? "G" : "") + "\"," +
               std::string(elf_type(request)) +
               (entry_size ? ',' + std::to_string(entry_size) : "") +
               (grouped ? ',' + std::string(request.group) + ",comdat"
                        : std::string{});
        if (!sections) return directive;
        directive += ",unique," + std::to_string(sections->unique);
        if (sections->seen.insert(directive).second) sections->directives.push_back(directive);
        return directive;
    }
    case ObjectFormat::Coff:
        if (request.kind == AssemblySectionKind::ThreadData ||
            request.kind == AssemblySectionKind::ThreadZeroFill) {
            if (!request.name.starts_with(".tls$")) {
                error = "COFF TLS sections must use a .tls$ name so the PE linker includes them in the static TLS image";
                return std::nullopt;
            }
        }
        if (!grouped) {
            if (request.name == ".text") return ".text";
            if (request.name == ".data") return ".data";
            if (request.name == ".bss") return ".bss";
        }
        return ".section " + quoted(request.name) + ",\"" +
               coff_flags(request.kind) + '"' +
               (grouped ? std::string(request.associated ? ",associative,"
                                     : request.no_duplicates ? ",one_only," : ",discard,") +
                              std::string(request.group)
                        : std::string{});
    case ObjectFormat::MachO:
        return macho_directive(request, error);
    case ObjectFormat::Unsupported:
        error = "selected object format has no assembly section syntax";
        return std::nullopt;
    }
    error = "selected object format has no assembly section syntax";
    return std::nullopt;
}

std::optional<std::string> function_data_section_directive(
    ObjectFormat format, std::string_view link_name, bool own_section,
    std::string_view group, std::string& error, GroupSections* sections) {
    const std::string name =
        std::string(format == ObjectFormat::Coff ? ".rdata" : ".rodata") +
        (own_section ? (format == ObjectFormat::Coff ? "$" : ".") + std::string(link_name)
                     : std::string{});
    return assembly_section_directive(
        format, {name, AssemblySectionKind::ReadOnlyData, false, false,
                 own_section ? group : std::string_view{}, true},
        error, sections);
}

std::optional<std::string> assembly_symbol_directives(
    ObjectFormat format, const AssemblySymbolRequest& request,
    std::string& error) {
    error.clear();
    if (request.name.empty()) {
        error = "symbol name cannot be empty";
        return std::nullopt;
    }
    if (request.weak && !request.external) {
        error = "weak binding requires an external symbol";
        return std::nullopt;
    }

    std::string result;
    const auto append = [&](std::string directive) {
        if (!result.empty()) result += '\n';
        result += std::move(directive);
    };
    if (request.external && (request.definition || request.weak)) {
        if (format == ObjectFormat::MachO && request.definition &&
            (request.weak || request.mergeable)) {
            append(".globl " + std::string(request.name));
            append(".weak_definition " + std::string(request.name));
        } else if (request.weak) {
            append(std::string(format == ObjectFormat::MachO
                                   ? ".weak_reference "
                                   : ".weak ") +
                   std::string(request.name));
        } else {
            append(".globl " + std::string(request.name));
        }
    } else if (!request.external && request.definition &&
               format == ObjectFormat::Elf) {
        append(".local " + std::string(request.name));
    }

    switch (request.visibility) {
    case AssemblySymbolVisibility::Default: break;
    case AssemblySymbolVisibility::Hidden:
        if (format == ObjectFormat::Elf) {
            append(".hidden " + std::string(request.name));
        } else if (format == ObjectFormat::MachO) {
            append(".private_extern " + std::string(request.name));
        } else {
            error = "hidden visibility is not representable in COFF";
            return std::nullopt;
        }
        break;
    case AssemblySymbolVisibility::Protected:
        if (format != ObjectFormat::Elf) {
            error = "protected visibility is only representable in ELF";
            return std::nullopt;
        }
        append(".protected " + std::string(request.name));
        break;
    case AssemblySymbolVisibility::Internal:
        if (format != ObjectFormat::Elf) {
            error = "internal visibility is only representable in ELF";
            return std::nullopt;
        }
        append(".internal " + std::string(request.name));
        break;
    }
    return result;
}

bool assembly_uses_dwarf_cfi(ObjectFormat format) {
    return format == ObjectFormat::Elf || format == ObjectFormat::MachO;
}

std::string assembly_symbol(ObjectFormat format, std::string_view link_name) {
    return assembly_name(format == ObjectFormat::MachO
                             ? '_' + std::string(link_name)
                             : std::string(link_name));
}

} // namespace cross
