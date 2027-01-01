// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/data_emitter.hpp"
#include "backend/native/tls.hpp"
#include "backend/native/symbols.hpp"

#include "backend/native/call_interfaces.hpp"
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/codegen_module.hpp"
#include "target/assembly_format.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iostream>
#include <map>
#include <tuple>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::native {
namespace {

bool safe_assembly_text(std::string_view text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](unsigned char ch) {
               return ch >= 0x20 && ch != 0x7f && ch != '"' && ch != '\\';
           });
}

AssemblySymbolVisibility assembly_visibility(
    hir::SymbolVisibility visibility) {
    switch (visibility) {
    case hir::SymbolVisibility::Default:
        return AssemblySymbolVisibility::Default;
    case hir::SymbolVisibility::Hidden:
        return AssemblySymbolVisibility::Hidden;
    case hir::SymbolVisibility::Protected:
        return AssemblySymbolVisibility::Protected;
    case hir::SymbolVisibility::Internal:
        return AssemblySymbolVisibility::Internal;
    }
    return AssemblySymbolVisibility::Default;
}

void emit_bits(std::ostringstream& out, UInt128 value, unsigned bytes,
               ByteOrder byte_order) {
    value = mask_to(value, bytes * 8);
    if (bytes == 1) out << "\t.byte " << value.low << '\n';
    else if (bytes == 2) out << "\t.short " << value.low << '\n';
    else if (bytes == 4) out << "\t.long " << value.low << '\n';
    else if (bytes == 8) out << "\t.quad " << value.low << '\n';
    else if (bytes == 16 && byte_order == ByteOrder::Little) {
        out << "\t.quad " << value.low << "\n\t.quad " << value.high << '\n';
    } else if (bytes == 16) {
        out << "\t.quad " << value.high << "\n\t.quad " << value.low << '\n';
    } else {
        for (unsigned index = 0; index < bytes; ++index) {
            const auto offset = byte_order == ByteOrder::Little
                                    ? index
                                    : bytes - index - 1;
            const auto byte = offset < 8
                                  ? (value.low >> (offset * 8)) & 0xffU
                                  : (value.high >> ((offset - 8) * 8)) & 0xffU;
            out << "\t.byte " << byte << '\n';
        }
    }
}

class Emitter {
public:
    Emitter(const codegen::ModuleView& module,
            const Subtarget& subtarget, const CompilerOptions& options,
            Diagnostics& diagnostics)
        : module_(module), options_(options), diagnostics_(diagnostics),
          format_(subtarget.object_format()),
          descriptor_tls_(subtarget.target().descriptor_tls) {
        // A section is one input to a linker, so each of its pieces carries
        // the flags that all of its objects need together.
        for (const auto& object : module_.data().objects) {
            const auto& entity = module_.hir().object(object.source);
            if (!entity.section || object.initializer == data::InitializerKind::Declaration) continue;
            const auto kind = contents(entity, object).kind;
            const auto [found, inserted] = named_sections_.try_emplace(
                *entity.section, NamedSection{kind, object.retain});
            if (inserted) continue;
            found->second.kind = shared_section_kind(found->second.kind, kind);
            found->second.retain |= object.retain;
        }
    }

    // Each source unit's functions in emission order, then its objects.
    std::string layout(std::vector<mir::FunctionAssembly> functions) {
        if (!supported(false)) return {};
        const auto& hir = module_.hir();
        std::ranges::sort(functions, [&](const mir::FunctionAssembly& left,
                                         const mir::FunctionAssembly& right) {
            return hir::emitted_before(hir, left.function, right.function);
        });
        std::vector<std::pair<std::uint32_t, std::string>> parts;
        for (auto& function : functions) {
            if (options_.call_interfaces)
                options_.call_interfaces->print(options_.listing ? *options_.listing : std::cerr,
                                                hir.function(function.function), options_.private_abi);
            parts.emplace_back(hir.function(function.function).unit_index,
                               std::move(function.text));
        }
        for (const auto& object : module_.data().objects) {
            emit_object(object);
            parts.emplace_back(hir.object(object.source).unit_index, out_.str());
            out_.str({});
        }
        std::ranges::stable_sort(parts, {}, [](const auto& part) { return part.first; });
        for (const auto& part : parts) out_ << part.second;
        emit_symbol_indirections();
        if (format_ == ObjectFormat::Coff) {
            const auto directive = [&](const auto& entity, bool data) {
                if (!entity.explicit_visibility || entity.linkage != Linkage::Global ||
                    (!entity.definition && !entity.alias_target)) return;
                if (!safe_assembly_text(entity.link_symbol)) {
                    diagnostics_.error(entity.location, "cannot represent link name in a COFF directive");
                    return;
                }
                const bool hidden = entity.visibility == hir::SymbolVisibility::Hidden;
                out_ << ".section .drectve\n.ascii \" "
                     << (hidden ? "-exclude-symbols:" : "-export:") << "\\\"" << entity.link_symbol
                     << "\\\"" << (data && !hidden ? ",data" : "") << "\"\n";
            };
            for (const auto& entity : hir.functions) directive(entity, false);
            for (const auto& object : module_.data().objects) directive(hir.object(object.source), true);
        }
        if (format_ == ObjectFormat::Coff &&
            std::any_of(module_.data().objects.begin(),
                        module_.data().objects.end(),
                        [&](const data::Object& object) {
                            return object.is_thread_local &&
                                   !module_.patch_object(object.source);
                        })) {
            emit_coff_tls_support();
        }
        return out_.str();
    }

    // Patch sink objects for the text serializers.
    std::string patch_data() {
        if (!supported(true)) return {};
        bool emitted_object = false;
        for (const auto& object : module_.data().objects) {
            if (module_.patch_object(object.source)) {
                emit_object(object);
                emitted_object = true;
            }
        }
        // GCC's top-level assembly is emitted before its generated functions
        // and inherits the final section. Leave embedded patch data in the
        // ordinary text section so subsequent compiler output remains code.
        if (emitted_object) {
            std::string error;
            out_ << *assembly_section_directive(format_, {".text", AssemblySectionKind::Code},
                                                error, options_.section_group) << '\n';
        }
        return out_.str();
    }

private:
    bool supported(bool patch_owned) {
        if (format_ != ObjectFormat::Unsupported) return true;
        for (const auto& object : module_.data().objects) {
            if (patch_owned == module_.patch_object(object.source)) {
                diagnostics_.error(
                    object.location,
                    "native data emission is not implemented for this "
                    "object format");
            }
        }
        return false;
    }

    void emit_alias(std::string_view alias_name,
                    std::string_view target_name, bool weak,
                    hir::SymbolVisibility visibility, bool function,
                    unsigned object_size, bool retain,
                    SourceLocation location, bool global = true) {
        if (weak && format_ == ObjectFormat::MachO) {
            diagnostics_.error(
                location,
                "weak aliases are not representable in Mach-O");
            return;
        }
        if (!safe_assembly_text(alias_name) ||
            !safe_assembly_text(target_name)) {
            diagnostics_.error(
                location,
                "alias link name cannot be represented by the selected assembler");
            return;
        }
        const auto alias = assembly_symbol(format_, alias_name);
        const auto target = assembly_symbol(format_, target_name);
        std::string error;
        const auto directives = assembly_symbol_directives(
            format_, {alias, global, true, weak,
                      assembly_visibility(visibility)},
            error);
        if (!directives) {
            diagnostics_.error(location, error);
            return;
        }
        if (!directives->empty()) out_ << *directives << '\n';
        out_ << ".set " << alias << ',' << target << '\n';
        if (format_ == ObjectFormat::Elf) {
            out_ << ".type " << alias
                 << (function ? ",@function\n" : ",@object\n");
            if (!function) {
                out_ << ".size " << alias << ", " << object_size << '\n';
            }
        } else if (format_ == ObjectFormat::Coff) {
            out_ << ".def " << alias << "; .scl " << (global ? 2 : 3) << "; .type "
                 << (function ? "32" : "0") << "; .endef\n";
        }
        if (retain && format_ == ObjectFormat::Coff) {
            out_ << ".section .drectve\n.ascii \" -include:"
                 << alias_name << "\"\n";
        } else if (retain && format_ == ObjectFormat::MachO) {
            out_ << ".no_dead_strip " << alias << '\n';
        }
    }

    void emit_weak_reference(std::string_view target,
                             SourceLocation location) {
        if (!safe_assembly_text(target)) {
            diagnostics_.error(
                location,
                "weakref link name cannot be represented by the selected assembler");
            return;
        }
        const auto name = assembly_symbol(format_, target);
        std::string error;
        const auto directives = assembly_symbol_directives(
            format_, {name, true, false, true,
                      AssemblySymbolVisibility::Default},
            error);
        if (!directives) {
            diagnostics_.error(location, error);
        } else if (!directives->empty()) {
            out_ << *directives << '\n';
        }
    }

    void emit_symbol_indirections() {
        for (const auto& function : module_.hir().functions) {
            if (function.alias_target) {
                emit_alias(
                    function.link_symbol, *function.alias_target,
                    function.weak, function.visibility, true, 0,
                    function.retain, function.location, function.linkage == Linkage::Global);
            } else if (function.weakref_target) {
                emit_weak_reference(*function.weakref_target,
                                    function.location);
            }
        }
        for (const auto& object : module_.data().objects) {
            const auto& entity = module_.hir().object(object.source);
            if (entity.alias_target) {
                emit_alias(
                    entity.link_symbol, *entity.alias_target, entity.weak,
                    entity.visibility, false, object.size, object.retain,
                    entity.location);
            }
        }
    }

    void emit_coff_tls_support() {
        // Coalesce the defaults by COMDAT key. Both code and the directory
        // use the public weak names so a runtime can supply any of them.
        const auto fallback = [&](std::string_view name, std::string_view section,
                                  unsigned alignment = 0, std::string_view contents = {}) {
            if (std::ranges::any_of(module_.hir().objects, [&](const hir::Object& object) {
                    return (object.definition || object.alias_target) && object.link_symbol == name;
                })) return;
            out_ << ".section " << section << ",discard,__cross" << name << '\n'
                 << ".globl __cross" << name << '\n';
            if (alignment) out_ << ".p2align " << alignment << '\n';
            out_ << "__cross" << name << ":\n"
                 << ".weak " << name << '\n'
                 << ".set " << name << ",__cross" << name << '\n'
                 << contents;
        };
        fallback("_tls_start", ".tls,\"dw\"");
        fallback("_tls_end", ".tls$ZZZ,\"dw\"");
        fallback("_tls_index", ".bss$_tls_index,\"bw\"", 2, "\t.long 0\n");
        fallback("_tls_used", ".rdata$_tls_used,\"dr\"", 3,
                 "\t.quad _tls_start\n"
                 "\t.quad _tls_end\n"
                 "\t.quad _tls_index\n"
                 "\t.quad 0\n"
                 "\t.long 0\n"
                 "\t.long 0\n");
    }

    struct Contents {
        bool zero{}, uninitialized{}, relro{};
        AssemblySectionKind kind{};
    };

    Contents contents(const hir::Object& entity, const data::Object& object) const {
        const bool patched = std::ranges::any_of(
            module_.patch_relocations,
            [&](const codegen::ModuleView::PatchRelocation& relocation) {
                return relocation.sink.object == object.source;
            });
        // -fzero-init-in-data keeps zero values in the file image.
        const bool zero = object.initializer == data::InitializerKind::Zero &&
                          !object.read_only && !patched &&
                          !options_.zero_init_in_data && !entity.table_entry;
        const bool uninitialized =
            object.initializer == data::InitializerKind::Uninitialized;
        // Position-independent ELF output relocates the addresses in
        // constant data at load time, so they go where the loader may write
        // before RELRO protects them, as GCC places them.
        const bool relro = object.read_only &&
                           (object.initializer == data::InitializerKind::Address || !object.relocations.empty()) &&
                           format_ == ObjectFormat::Elf &&
                           options_.position_independent;
        const auto kind = object.is_thread_local
            ? (zero || uninitialized
                   ? AssemblySectionKind::ThreadZeroFill
                   : AssemblySectionKind::ThreadData)
            : uninitialized
            ? AssemblySectionKind::NoInit
            : zero ? AssemblySectionKind::ZeroFill
            // A table's entries share its section, writable as runtimes
            // expect, also when an entry object is constant.
            : object.read_only && !entity.table_entry && !relro
                ? AssemblySectionKind::ReadOnlyData
                : AssemblySectionKind::WritableData;
        return {zero, uninitialized, relro, kind};
    }

    bool select_section(const hir::Object& entity,
                        const data::Object& object) {
        auto [zero, uninitialized, relro, kind] = contents(entity, object);
        const bool split_section = options_.data_sections || object.retain;
        const auto placed =
            data::data_base_section(entity, zero, split_section, options_);
        unsigned entry_size = 0;
        std::string string_section;
        if (options_.merge_constants && format_ == ObjectFormat::Elf && object.string_literal &&
            !entity.section && !entity.data_base && object.string_literal->find('\0') == std::string_view::npos) {
            const auto& type = module_.hir().type(entity.type);
            entry_size = object.size / type.lanes;
            string_section = ".rodata";
            if (options_.data_sections && options_.function_sections && object.string_function)
                string_section += '.' + module_.hir().function(*object.string_function).link_symbol;
            string_section += ".str" + std::to_string(entry_size) + '.' + std::to_string(object.alignment);
        }
        const auto section = entity.section ? *entity.section
            : placed ? *placed
            : entry_size ? string_section
            : object.is_thread_local
                  ? format_ == ObjectFormat::Coff
                        // Keep every split name before the .tls$ZZZ end marker.
                        ? (split_section ? ".tls$M." + entity.link_symbol : ".tls$")
                        : std::string(zero || uninitialized ? ".tbss" :
                                                                  ".tdata") +
                              (split_section ? "." + entity.link_symbol : "")
            : uninitialized
                  ? std::string(".noinit") +
                        (split_section ? "." + entity.link_symbol : "")
            : relro
                  ? std::string(".data.rel.ro") +
                        (split_section ? "." + entity.link_symbol : "")
            : split_section
                  ? std::string(
                        object.read_only
                            ? (format_ == ObjectFormat::Coff ? ".rdata$"
                                                            : ".rodata.")
                            : zero
                                  ? (format_ == ObjectFormat::Coff ? ".bss$"
                                                                  : ".bss.")
                            : (format_ == ObjectFormat::Coff ? ".data$"
                                                            : ".data.")) +
                        entity.link_symbol
                  : object.read_only
                        ? std::string(format_ == ObjectFormat::Coff ? ".rdata"
                                                                  : ".rodata")
                        : zero ? std::string(".bss")
                               : std::string(".data");
        if (!safe_assembly_text(section)) {
            diagnostics_.error(
                object.location,
                "object section name cannot be represented by the selected "
                "assembler");
            return false;
        }
        bool retain = object.retain;
        if (const auto named = named_sections_.find(section); named != named_sections_.end()) {
            kind = shared_section_kind(kind, named->second.kind);
            retain |= named->second.retain;
        }
        // A data base's sections take the kinds of what the entry admits,
        // so its objects agree on each section's flags.
        if (entity.data_base) {
            const auto& base = options_.data_bases[*entity.data_base];
            const bool second = base.sections.size() == 2 &&
                (entity.section ? *entity.section == base.sections[1]
                                : zero);
            kind = second ? AssemblySectionKind::ZeroFill
                : !base.writable && (base.readonly || base.literal)
                    ? AssemblySectionKind::ReadOnlyData
                    : AssemblySectionKind::WritableData;
        }
        std::string error;
        const auto directive = assembly_section_directive(
            format_, {section, kind, entity.section.has_value(),
                      retain, {}, false, entry_size},
            error, options_.section_group);
        if (!directive) {
            diagnostics_.error(object.location, error);
            return false;
        }
        out_ << *directive << '\n';
        return true;
    }

    std::string address(const data::AddressConstant& address) const {
        std::string result;
        if (address.kind == data::AddressKind::Object) {
            result = assembly_symbol(
                format_, module_.hir().object(*address.object).link_symbol);
        } else if (address.kind == data::AddressKind::Function) {
            result = assembly_symbol(
                format_,
                module_.hir().function(*address.function).link_symbol);
        } else {
            const auto& label =
                module_.hir().labels.at(address.label->value);
            result = label.is_global
                         ? assembly_symbol(format_, label.link_symbol)
                         : hir::local_label_symbol(module_.hir(), label, assembly_local_prefix(format_));
        }
        if (address.addend > 0) {
            result += '+' + std::to_string(address.addend);
        } else if (address.addend < 0) {
            result += std::to_string(address.addend);
        }
        return result;
    }

    // A long run of zeros is one directive, so that the text of a mostly
    // empty table or buffer does not grow with its size.
    void emit_bytes(const data::Object& object, std::size_t begin, std::size_t limit) {
        constexpr std::size_t row = 16;
        const auto zeros = [&](std::size_t from) {
            const auto first = object.bytes.begin() + static_cast<std::ptrdiff_t>(from);
            const auto last = object.bytes.begin() + static_cast<std::ptrdiff_t>(limit);
            return static_cast<std::size_t>(std::find_if(first, last, [](auto byte) { return byte != 0; }) - first);
        };
        while (begin < limit) {
            if (const auto run = zeros(begin); run >= 2 * row) {
                out_ << "\t.zero " << run << '\n';
                begin += run;
                continue;
            }
            const auto end = std::min(begin + row, limit);
            out_ << "\t.byte ";
            for (auto index = begin; index < end; ++index) {
                if (index != begin) out_ << ',';
                out_ << static_cast<unsigned>(object.bytes[index]);
            }
            out_ << '\n';
            begin = end;
        }
    }

    void emit_initializer(const data::Object& object) {
        std::vector<const codegen::ModuleView::PatchRelocation*> patches;
        for (const auto& patch :
             module_.patch_relocations) {
            if (patch.sink.object == object.source) patches.push_back(&patch);
        }
        if (!patches.empty()) {
            emit_patched_initializer(object, std::move(patches));
            return;
        }
        switch (object.initializer) {
        case data::InitializerKind::Declaration: return;
        case data::InitializerKind::Zero:
            out_ << "\t.zero " << object.size << '\n';
            return;
        case data::InitializerKind::Uninitialized:
            out_ << "\t.space " << object.size << '\n';
            return;
        case data::InitializerKind::Integer:
            emit_bits(out_, object.bits, object.size,
                      module_.data().byte_order);
            return;
        case data::InitializerKind::Floating: {
            const auto& type = module_.hir().type(object.type);
            if (type.kind == hir::Type::Kind::Builtin &&
                type.builtin == BuiltinType::F80 && object.size >= 10 &&
                module_.data().byte_order == ByteOrder::Little) {
                out_ << "\t.quad " << object.bits.low << "\n\t.short "
                     << (object.bits.high & 0xffffU) << '\n';
                if (object.size > 10) {
                    out_ << "\t.zero " << object.size - 10 << '\n';
                }
            } else {
                emit_bits(out_, object.bits, object.size,
                          module_.data().byte_order);
            }
            return;
        }
        case data::InitializerKind::Address:
            if (object.size == 4) {
                out_ << "\t.long " << address(*object.address) << '\n';
            } else if (object.size == 8) {
                out_ << "\t.quad " << address(*object.address) << '\n';
            } else {
                diagnostics_.error(
                    object.location,
                    "target has no scalar relocation directive for this "
                    "address width");
            }
            return;
        case data::InitializerKind::Bytes:
        case data::InitializerKind::Aggregate: {
            std::size_t offset{};
            for (const auto& relocation : object.relocations) {
                emit_bytes(object, offset, relocation.offset);
                if (relocation.size == 4) {
                    out_ << "\t.long " << address(relocation.address) << '\n';
                } else if (relocation.size == 8) {
                    out_ << "\t.quad " << address(relocation.address) << '\n';
                } else {
                    diagnostics_.error(
                        object.location,
                        "target has no aggregate relocation directive for this address width");
                }
                offset = relocation.offset + relocation.size;
            }
            emit_bytes(object, offset, object.bytes.size());
            return;
        }
        }
    }

    void emit_patched_initializer(
        const data::Object& object,
        std::vector<const codegen::ModuleView::PatchRelocation*> patches) {
        if (object.initializer != data::InitializerKind::Zero &&
            object.initializer != data::InitializerKind::Bytes &&
            object.initializer != data::InitializerKind::Aggregate) {
            diagnostics_.error(
                object.location,
                "$::patch sink container has an incompatible static initializer");
            return;
        }
        std::ranges::sort(
            patches, {},
            [](const codegen::ModuleView::PatchRelocation* patch) {
                return patch->sink.offset;
            });
        const auto emit_part = [&](std::size_t begin, std::size_t limit) {
            if (begin == limit) return;
            if (object.initializer == data::InitializerKind::Zero) out_ << "\t.zero " << limit - begin << '\n';
            else emit_bytes(object, begin, limit);
        };
        struct Event {
            std::uint64_t offset{};
            unsigned size{};
            const data::Relocation* data{};
            const codegen::ModuleView::PatchRelocation* patch{};
        };
        std::vector<Event> events;
        events.reserve(object.relocations.size() + patches.size());
        for (const auto& relocation : object.relocations) {
            events.push_back(
                {relocation.offset, relocation.size, &relocation, nullptr});
        }
        for (const auto* patch : patches) {
            const auto storage_bytes = patch_address_storage_bytes(
                patch->sink.representation, module_.data().address_bits);
            if (!storage_bytes || patch->sink.storage_bytes != storage_bytes) {
                diagnostics_.error(object.location,
                    "target has no $::patch sink relocation for this address representation");
                return;
            }
            events.push_back(
                {patch->sink.offset, patch->sink.storage_bytes, nullptr, patch});
        }
        std::ranges::sort(events, {}, &Event::offset);
        std::uint64_t offset{};
        for (const auto& event : events) {
            if (event.offset < offset || event.offset > object.size ||
                event.size > object.size - event.offset) {
                diagnostics_.error(
                    object.location,
                    "$::patch sink relocation overlaps initialized data or exceeds its object");
                return;
            }
            emit_part(static_cast<std::size_t>(offset),
                      static_cast<std::size_t>(event.offset));
            if (event.patch) {
                if (event.size == 4) {
                    out_ << "\t.long ";
                } else if (event.size == 8) {
                    out_ << "\t.quad ";
                } else {
                    diagnostics_.error(
                        object.location,
                        "target has no $::patch sink relocation directive for this address width");
                    return;
                }
                out_ << patch_cell_label(event.patch->identity, assembly_local_prefix(format_)) << ".end-"
                     << event.patch->field_bytes << '\n';
            } else if (event.size == 4) {
                out_ << "\t.long " << address(event.data->address) << '\n';
            } else if (event.size == 8) {
                out_ << "\t.quad " << address(event.data->address) << '\n';
            } else {
                diagnostics_.error(
                    object.location,
                    "target has no aggregate relocation directive for this address width");
                return;
            }
            offset = event.offset + event.size;
        }
        emit_part(static_cast<std::size_t>(offset), object.size);
    }

    void emit_object(const data::Object& object) {
        const auto& entity = module_.hir().object(object.source);
        const auto name = assembly_symbol(format_, entity.link_symbol);
        if (object.initializer == data::InitializerKind::Declaration) {
            if (entity.alias_target || entity.fixed_address) return;
            std::string symbol_error;
            const auto directives = assembly_symbol_directives(
                format_, {name, true, false,
                          entity.weakref_target.has_value(),
                          assembly_visibility(entity.visibility)},
                symbol_error);
            if (!directives) {
                diagnostics_.error(object.location, symbol_error);
            } else if (!directives->empty()) {
                out_ << *directives << '\n';
            }
            return;
        }
        if (options_.merge_constants && format_ == ObjectFormat::Elf && object.string_literal) {
            const auto element = module_.hir().type(entity.type).element.value();
            const auto [first, inserted] = strings_.try_emplace(
                StringKey{entity.unit_index, element.value, *object.string_literal}, name);
            if (!inserted) {
                out_ << ".set " << name << ',' << first->second << '\n';
                return;
            }
        }
        if (!select_section(entity, object)) return;
        out_ << ".p2align " << std::countr_zero(object.alignment) << '\n';
        std::string symbol_error;
        const auto directives = assembly_symbol_directives(
            format_, {name, entity.linkage == Linkage::Global, true,
                      entity.weak, assembly_visibility(entity.visibility)},
            symbol_error);
        if (!directives) {
            diagnostics_.error(object.location, symbol_error);
            return;
        }
        if (!directives->empty()) out_ << *directives << '\n';
        if (format_ == ObjectFormat::Elf) {
            out_ << ".type " << name
                 << (object.is_thread_local ? ",@tls_object\n" : ",@object\n");
        } else if (format_ == ObjectFormat::Coff) {
            out_ << ".def " << name << "; .scl "
                 << (entity.linkage == Linkage::Global ? "2" : "3")
                 << "; .type 0; .endef\n";
        }
        if (format_ == ObjectFormat::Elf && descriptor_tls_ && object.is_thread_local &&
            needs_local_tls_alias(entity, options_)) {
            const auto alias = local_tls_alias(entity);
            out_ << ".type " << alias << ",@tls_object\n" << alias << ":\n";
        }
        if (format_ == ObjectFormat::MachO && object.is_thread_local) {
            const auto initial = assembly_symbol(format_, entity.link_symbol + "$tlv$init");
            out_ << initial << ":\n";
            emit_initializer(object);
            out_ << ".section __DATA,__thread_vars,thread_local_variables\n.p2align 3\n"
                 << name << ":\n\t.quad __tlv_bootstrap\n\t.quad 0\n\t.quad " << initial << '\n';
        } else {
            out_ << name << ":\n";
            emit_initializer(object);
        }
        if (format_ == ObjectFormat::Elf) {
            out_ << ".size " << name << ", " << object.size << '\n';
        }
        if (object.retain && format_ == ObjectFormat::Coff &&
            entity.linkage == Linkage::Global) {
            out_ << ".section .drectve\n.ascii \" -include:"
                 << entity.link_symbol << "\"\n";
        } else if (object.retain && format_ == ObjectFormat::MachO) {
            out_ << ".no_dead_strip " << name << '\n';
        }
    }

    const codegen::ModuleView& module_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    ObjectFormat format_;
    bool descriptor_tls_;
    using StringKey = std::tuple<std::uint32_t, std::uint32_t, std::string_view>;
    std::map<StringKey, std::string> strings_;
    struct NamedSection {
        AssemblySectionKind kind{};
        bool retain{};
    };
    std::map<std::string, NamedSection, std::less<>> named_sections_;
    std::ostringstream out_;
};

} // namespace

std::string emit_module_assembly(const codegen::ModuleView& module,
                                 std::vector<mir::FunctionAssembly> functions,
                                 const Subtarget& subtarget,
                                 const CompilerOptions& options,
                                 Diagnostics& diagnostics) {
    return Emitter(module, subtarget, options, diagnostics)
        .layout(std::move(functions));
}

std::string emit_patch_data_assembly(const codegen::ModuleView& module,
                                     const Subtarget& subtarget,
                                     const CompilerOptions& options,
                                     Diagnostics& diagnostics) {
    return Emitter(module, subtarget, options, diagnostics).patch_data();
}

} // namespace cross::native
