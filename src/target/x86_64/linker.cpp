// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/linker.hpp"

#include "linker/input.hpp"
#include "target/x86_64/elf.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace cross::x86_64 {
namespace {

using assembler::Relocation;
using linker::InputSection;
using linker::OutputSection;
using linker::RelocationContext;
namespace elf = assembler::elf;

constexpr std::uint32_t section_index16 = 0x10001;
constexpr std::uint32_t section_relative32 = 0x10002;

void store(std::span<std::uint8_t> bytes, std::uint64_t at, std::uint64_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

// The width of an absolute or DTP-relative data field, or 0.
unsigned data_width(std::uint32_t type) {
    switch (type) {
    case r_x86_64_64:
    case r_x86_64_dtpoff64: return 8;
    case r_x86_64_32:
    case r_x86_64_32s:
    case r_x86_64_dtpoff32: return 4;
    case r_x86_64_16: return 2;
    case r_x86_64_8: return 1;
    default: return 0;
    }
}

bool moves(const linker::SymbolValue& symbol) {
    return !symbol.absolute && !symbol.undefined && !symbol.removed;
}

bool got_entry(std::uint32_t type) {
    return type == r_x86_64_got32 || type == r_x86_64_got64 || type == r_x86_64_gotpcrel64 ||
           type == r_x86_64_gotpcrel || type == r_x86_64_gotpcrelx || type == r_x86_64_rex_gotpcrelx;
}

bool uses_got_base(const InputSection& section, const Relocation& rel) {
    if (rel.symbol.value && section.file->symbols[rel.symbol.value].name == "_GLOBAL_OFFSET_TABLE_") return true;
    const auto type = rel.type;
    return type == r_x86_64_gotpc32 || type == r_x86_64_gotpc64 ||
           type == r_x86_64_gotoff64 || type == r_x86_64_pltoff64;
}

enum class Direct { None, Load, Call, Jump, Immediate };

Direct direct_form(const RelocationContext& view, const Relocation& rel, const linker::SymbolValue& symbol) {
    if ((rel.type != r_x86_64_gotpcrelx && rel.type != r_x86_64_rex_gotpcrelx) || rel.addend != -4)
        return Direct::None;
    const auto& bytes = view.section().data;
    const auto at = rel.offset;
    if (at < 2 || at > bytes.size() || bytes.size() - at < 4 || (bytes[at - 1] & 0xc7) != 5)
        return Direct::None;
    if (symbol.undefined || symbol.removed || symbol.merge) return Direct::None;
    const auto op = bytes[at - 2], modrm = bytes[at - 1];
    if (!view.position_independent() || !symbol.absolute) {
        const unsigned tail = op == 0xff && modrm == 0x25 ? 3 : 4;
        const auto delta = static_cast<std::int64_t>(symbol.value - view.place(at) - tail);
        if (std::in_range<std::int32_t>(delta)) {
            if (op == 0x8b) return Direct::Load;
            if (op == 0xff && modrm == 0x15) return Direct::Call;
            if (op == 0xff && modrm == 0x25) return Direct::Jump;
        }
    }
    if (!view.position_independent() && rel.type == r_x86_64_rex_gotpcrelx && at >= 3 &&
        (bytes[at - 3] & 0xf0) == 0x40 && (op == 0x85 || (op & 0xc7) == 3) &&
        std::in_range<std::int32_t>(static_cast<std::int64_t>(symbol.value))) return Direct::Immediate;
    return Direct::None;
}

struct GotEntry {
    const InputSection* section;
    std::uint32_t symbol;
};

// Global references share the resolved symbol. Each file owns its local symbols.
const void* symbol_key(const InputSection& section, std::uint32_t index) {
    if (index == 0) return nullptr;
    const auto& entry = section.file->symbols[index];
    if (entry.global) return entry.global;
    return &entry;
}

bool ifunc_reference(const InputSection& section, const Relocation& rel) {
    if (!rel.symbol.value || !section.alloc() || rel.type == r_x86_64_none ||
        rel.type == r_x86_64_size32 || rel.type == r_x86_64_size64) return false;
    const auto& entry = section.file->symbols[rel.symbol.value];
    return entry.global ? entry.global->defined() && entry.global->type == 10 : entry.type == 10;
}

class X86Linker final : public linker::Target {
public:
    bool add_object(const linker::InputFile& file, Diagnostics& diagnostics) override {
        if (!file.object.elf64 || file.object.big_endian) {
            diagnostics.command_error(file.name() + ": x86-64 requires little-endian ELF64");
            return false;
        }
        for (const auto& section : file.sections) {
            if (section && !section->rela && !section->relocations.empty()) {
                diagnostics.command_error(file.name() + ": x86-64 requires RELA relocations");
                return false;
            }
        }
        return true;
    }
    std::optional<linker::CoffRelocation> coff_relocation(std::uint16_t type) const override {
        using linker::CoffRelocation;
        // REL32 through REL32_5 count from the end of the instruction.
        if (type >= 4 && type <= 9) return CoffRelocation{r_x86_64_pc32, 4, -type};
        switch (type) {
        case 1: return CoffRelocation{r_x86_64_64, 8};
        case 2: return CoffRelocation{r_x86_64_32, 4};
        case 3: return CoffRelocation{linker::image_relative32, 4};
        case 10: return CoffRelocation{section_index16, 2};
        case 11: return CoffRelocation{section_relative32, 4};
        default: return {};
        }
    }
    void import_thunk(InputSection& section, assembler::SymbolId cell) const override {
        section.data = {0xff, 0x25, 0, 0, 0, 0}; // jmp *cell(%rip)
        section.size = section.data.size();
        section.relocations.push_back({2, r_x86_64_pc32, cell, -4});
    }
    std::uint32_t output_flags() const override { return 0; }
    std::uint32_t absolute_relocation() const override { return r_x86_64_64; }
    std::uint64_t page_size() const override { return 4096; }
    std::string_view common_section(std::uint32_t) const override { return {}; }
    bool undefined_index(std::uint32_t) const override { return false; }
    void prune(InputSection&, const std::function<bool(std::uint32_t)>&) const override {}
    void merge_sections(std::span<InputSection* const>, Diagnostics&) override {}
    void finish_sections(std::optional<std::uint64_t>) override {}
    std::vector<std::pair<std::uint32_t, OutputSection*>> extra_segments(
        std::span<OutputSection* const>) const override { return {}; }
    bool sections_end_locals(const linker::OutputFormat&) const override { return false; }
    void finish_output_section(std::string_view, const linker::OutputFormat&, std::uint32_t&,
                               std::uint64_t&, std::uint64_t&) const override {}
    bool local_label(std::string_view) const override { return false; }
    std::vector<std::int64_t> addends(const InputSection& section) const override {
        std::vector<std::int64_t> result;
        for (const auto& rel : section.relocations) result.push_back(rel.addend);
        return result;
    }
    bool store_addend(std::uint32_t, std::int64_t, std::span<std::uint8_t>) const override { return false; }
    std::string default_script(linker::OutputKind kind) const override;
    std::optional<std::uint64_t> separate_code_base(linker::OutputKind kind) const override {
        return kind == linker::OutputKind::PositionIndependent ? 0 : 0x400000;
    }

    std::vector<std::unique_ptr<InputSection>> create_sections(std::span<InputSection* const> sections) override {
        std::vector<std::unique_ptr<InputSection>> result;
        const auto make = [&](const InputSection& use, std::string name, std::uint32_t type,
                              std::uint64_t flags, unsigned alignment, unsigned entry_size) {
            auto section = std::make_unique<InputSection>();
            section->file = use.file;
            section->name = std::move(name);
            section->type = type;
            section->flags = elf::shf_alloc | flags;
            section->alignment = alignment;
            section->entry_size = entry_size;
            auto* ptr = section.get();
            result.push_back(std::move(section));
            return ptr;
        };
        for (auto* section : sections) {
            for (const auto& rel : section->relocations) {
                if (!got_ && (got_entry(rel.type) || uses_got_base(*section, rel)))
                    got_ = make(*section, ".got", elf::sht_progbits, elf::shf_write, 8, 8);
                if (!iplt_ && ifunc_reference(*section, rel)) {
                    iplt_ = make(*section, ".iplt", elf::sht_progbits, elf::shf_execinstr, 16, 16);
                    igot_ = make(*section, ".igot.plt", elf::sht_progbits, elf::shf_write, 8, 8);
                    irela_ = make(*section, ".rela.iplt", elf::sht_rela, elf::shf_info_link, 8, 24);
                }
            }
        }
        return result;
    }
    InputSection* iplt_relocations() const override { return irela_; }
    InputSection* iplt_got() const override { return igot_; }

    void size_sections(std::span<InputSection* const> sections) override {
        if (!iplt_) return;
        for (auto* section : sections) {
            for (const auto& rel : section->relocations) {
                if (ifunc_reference(*section, rel) &&
                    ifunc_slots_.emplace(symbol_key(*section, rel.symbol.value), resolvers_.size()).second)
                    resolvers_.push_back({section, rel.symbol.value});
            }
        }
        for (auto* section : {iplt_, igot_, irela_}) {
            section->size = resolvers_.size() * section->entry_size;
            section->data.resize(section->size);
        }
    }

    std::vector<CreatedSymbol> created_symbols() const override {
        if (got_) return {{"_GLOBAL_OFFSET_TABLE_", got_}};
        return {};
    }
    bool add_thunks(std::span<OutputSection* const> outputs, const linker::ContextFactory& context,
                    const linker::Insert&) override {
        if (!got_) return false;
        const auto old_size = got_->size;
        for (const auto* output : outputs) {
            for (const auto* section : output->sections) {
                if (section->relocations.empty()) continue;
                const auto view = context(*section);
                for (const auto& rel : section->relocations) {
                    if (uses_got_base(*section, rel)) needs_base_ = true;
                    if (!got_entry(rel.type) || direct_form(*view, rel, callable_symbol(*view, rel.symbol.value)) != Direct::None) continue;
                    if (slots_.emplace(symbol_key(*section, rel.symbol.value), entries_.size()).second)
                        entries_.push_back({section, rel.symbol.value});
                }
            }
        }
        got_->size = std::max<std::size_t>(needs_base_, entries_.size()) * 8;
        got_->data.resize(got_->size);
        return old_size != got_->size;
    }
    std::uint32_t relative_relocation() const override { return r_x86_64_relative; }
    std::size_t relative_relocations(std::span<InputSection* const> sections,
                                     const linker::ContextFactory& context) const override {
        std::size_t count = 0;
        for (const auto* section : sections) {
            if (!section->alloc() || section->relocations.empty() || section->nobits() ||
                (section->output && section->output->nobits())) continue;
            const auto view = context(*section);
            for (const auto& rel : section->relocations) {
                if (rel.type == r_x86_64_64 && moves(view->symbol(rel.symbol.value))) ++count;
            }
        }
        for (const auto& entry : entries_) {
            if (moves(context(*entry.section)->symbol(entry.symbol))) ++count;
        }
        return count;
    }
    void fill_sections(std::span<InputSection* const>, const linker::ContextFactory& context) override {
        if (!resolvers_.empty()) {
            const auto table = context(*irela_);
            if (!irela_->included() || !irela_->output || !iplt_->included() || !iplt_->output ||
                !igot_->included() || !igot_->output) {
                table->error(0, "indirect functions require .iplt, .igot.plt and .rela.iplt");
                return;
            }
            const auto plt = context(*iplt_);
            const auto got = context(*igot_);
            for (std::size_t i = 0; i < resolvers_.size(); ++i) {
                const auto& entry = resolvers_[i];
                const auto slot = got->place(i * 8);
                const auto at = i * 16;
                // ENDBR64; jmp *slot(%rip). The entry is also callable
                // through function pointers on an IBT-enabled machine.
                const auto displacement = static_cast<std::int64_t>(slot - plt->place(at + 10));
                if (!std::in_range<std::int32_t>(displacement)) {
                    plt->error(at, "indirect function GOT slot is out of RIP-relative range");
                    continue;
                }
                store(iplt_->data, at, 0x25fffa1e0ff3ULL, 6);
                store(iplt_->data, at + 6, static_cast<std::uint32_t>(displacement), 4);
                std::fill_n(iplt_->data.data() + at + 10, 6, 0x90);
                store(irela_->data, i * 24, slot, 8);
                store(irela_->data, i * 24 + 8, 37, 8); // R_X86_64_IRELATIVE
                store(irela_->data, i * 24 + 16, context(*entry.section)->symbol(entry.symbol).value, 8);
            }
        }
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const auto& entry = entries_[i];
            const auto view = context(*entry.section);
            const auto symbol = callable_symbol(*view, entry.symbol);
            const auto value = symbol.merge ? view->merged(*symbol.merge, 0) : symbol.value;
            store(got_->data, 8 * i, value, 8);
            if (view->position_independent() && moves(symbol))
                context(*got_)->relative(8 * i, value, "GOT entry");
        }
    }
    void relax_tls(InputSection& section, Diagnostics& diagnostics) const override;
    void relocate(const RelocationContext& view, std::span<std::uint8_t> bytes) const override;

private:
    linker::SymbolValue callable_symbol(const RelocationContext& view, std::uint32_t index) const {
        auto symbol = view.symbol(index);
        if (iplt_ && iplt_->output && view.section().alloc()) {
            const auto slot = ifunc_slots_.find(symbol_key(view.section(), index));
            if (slot != ifunc_slots_.end()) symbol.value = view.merged(*iplt_, slot->second * 16);
        }
        return symbol;
    }
    InputSection* iplt_{};
    InputSection* igot_{};
    InputSection* irela_{};
    std::map<const void*, std::size_t> ifunc_slots_;
    std::vector<GotEntry> resolvers_;
    InputSection* got_{};
    bool needs_base_{};
    std::map<const void*, std::size_t> slots_;
    std::vector<GotEntry> entries_;
};

// The ABI's same-length TLS transitions leave later symbols and unwind
// addresses in place. Only consume a call whose relocation names the resolver.
void X86Linker::relax_tls(InputSection& section, Diagnostics& diagnostics) const {
    auto& bytes = section.data;
    auto& relocs = section.relocations;
    const auto match = [&](std::uint64_t at, std::initializer_list<std::uint8_t> pattern) {
        return at <= bytes.size() && pattern.size() <= bytes.size() - at &&
               std::equal(pattern.begin(), pattern.end(), bytes.data() + at);
    };
    for (std::size_t i = 0; i < relocs.size(); ++i) {
        auto& rel = relocs[i];
        const auto at = rel.offset;
        const auto error = [&](std::string_view message) {
            diagnostics.command_error(section.location(at) + ": " + std::string(message));
        };
        if (rel.type == r_x86_64_gottpoff || rel.type == r_x86_64_gotpc32_tlsdesc) {
            const bool desc = rel.type == r_x86_64_gotpc32_tlsdesc;
            if (at < 3 || at > bytes.size() || bytes.size() - at < 4 || rel.addend != -4 ||
                (bytes[at - 3] & 0xfb) != 0x48 || (bytes[at - 1] & 0xc7) != 5 ||
                (desc ? bytes[at - 2] != 0x8d : (bytes[at - 2] != 0x8b && bytes[at - 2] != 0x03))) {
                error("invalid RIP-relative TLS instruction");
                continue;
            }
            // movq/lea -> movq $offset,reg; addq -> addq $offset,reg.
            const bool add = bytes[at - 2] == 0x03;
            bytes[at - 3] = 0x48 | ((bytes[at - 3] >> 2) & 1);
            bytes[at - 2] = add ? 0x81 : 0xc7;
            bytes[at - 1] = 0xc0 | ((bytes[at - 1] >> 3) & 7);
            rel.type = r_x86_64_tpoff32;
            rel.addend = 0;
            continue;
        }
        if (rel.type == r_x86_64_tlsdesc_call) {
            if (!match(at, {0xff, 0x10})) {
                error("expected TLS descriptor call through %rax");
                continue;
            }
            bytes[at] = 0x66;
            bytes[at + 1] = 0x90;
            rel.type = r_x86_64_none;
            rel.symbol = {};
            continue;
        }
        const bool gd = rel.type == r_x86_64_tlsgd;
        if (!gd && rel.type != r_x86_64_tlsld) continue;
        if (at < 3 || !match(at - 3, {0x48, 0x8d, 0x3d}) || rel.addend != -4 || i + 1 == relocs.size()) {
            error("expected TLS address sequence and resolver call");
            continue;
        }
        auto& call = relocs[i + 1];
        if (!call.symbol.value || section.file->symbols[call.symbol.value].name != "__tls_get_addr" ||
            call.offset < at || call.offset > bytes.size() || bytes.size() - call.offset < 4) {
            error("expected a call to __tls_get_addr");
            continue;
        }
        const bool direct = call.type == r_x86_64_plt32 || call.type == r_x86_64_pc32;
        const bool indirect = call.type == r_x86_64_gotpcrel || call.type == r_x86_64_gotpcrelx;
        const bool large = call.type == r_x86_64_pltoff64 && call.addend == 0 && call.offset == at + 6 &&
                           match(at + 4, {0x48, 0xb8}) && at + 19 <= bytes.size() &&
                           (bytes[at + 14] & 0xfb) == 0x48 && bytes[at + 15] == 0x01 &&
                           (bytes[at + 16] & 0xc7) == 0xc0 && match(at + 17, {0xff, 0xd0});
        const auto start = at - (gd && !large ? 4 : 3);
        if (!large) {
            bool valid;
            if (gd) {
                valid = at >= 4 && bytes[start] == 0x66 && call.offset == at + 8 &&
                        ((direct && match(at + 4, {0x66, 0x66, 0x48, 0xe8})) ||
                         (indirect && match(at + 4, {0x66, 0x48, 0xff, 0x15})));
            } else {
                valid = (direct && call.offset == at + 5 && match(at + 4, {0xe8})) ||
                        (indirect && call.offset == at + 6 && match(at + 4, {0xff, 0x15}));
            }
            if (!valid || call.addend != -4) {
                error("invalid call sequence for __tls_get_addr");
                continue;
            }
        }
        const auto end = large ? at + 19 : call.offset + 4;
        std::fill(bytes.data() + start, bytes.data() + end, 0x90);
        // movq %fs:0,%rax
        constexpr std::uint8_t load_tp[] = {0x64, 0x48, 0x8b, 4, 0x25, 0, 0, 0, 0};
        std::copy(std::begin(load_tp), std::end(load_tp), bytes.data() + start);
        if (gd) {
            // leaq symbol@tpoff(%rax),%rax
            bytes[start + 9] = 0x48;
            bytes[start + 10] = 0x8d;
            bytes[start + 11] = 0x80;
            rel.type = r_x86_64_tpoff32;
            rel.offset = start + 12;
            rel.addend = 0;
        } else {
            rel.type = r_x86_64_none;
            rel.symbol = {};
        }
        call.type = r_x86_64_none;
        call.symbol = {};
        ++i;
    }
}

void X86Linker::relocate(const RelocationContext& view, std::span<std::uint8_t> bytes) const {
    const auto& section = view.section();
    const auto tombstone = view.tombstone();
    for (const auto& rel : section.relocations) {
        if (rel.type == r_x86_64_none) continue;
        const auto at = rel.offset;
        if (rel.type >= linker::image_relative32 && section.file->object.format != assembler::Format::Coff) {
            view.error(at, "unsupported x86-64 relocation " + std::to_string(rel.type));
            continue;
        }
        const auto symbol = callable_symbol(view, rel.symbol.value);
        const auto addend = static_cast<std::uint64_t>(rel.addend);
        const auto place = view.place(at);
        const auto got = got_ && got_->output ? got_->output->address + got_->offset : 0;
        unsigned size = 4;
        bool signed_field = false;
        auto value = symbol.value + addend;
        if (symbol.merge) {
            // RIP-relative instruction displacements count from the next instruction.
            const unsigned bias = (section.flags & elf::shf_execinstr) && rel.type == r_x86_64_pc32 ? 4 : 0;
            value = view.merged(*symbol.merge, addend + bias) - bias;
        }
        if (symbol.removed && section.alloc() && section.name != ".eh_frame") {
            view.error(at, "relocation refers to a discarded section");
            continue;
        }
        if (const auto width = data_width(rel.type); symbol.removed && width && tombstone) {
            if (at > bytes.size() || width > bytes.size() - at) {
                view.error(at, "relocation lies outside its section");
                continue;
            }
            store(bytes, at, *tombstone, width);
            continue;
        }
        const bool pie = section.alloc() && view.position_independent();
        switch (rel.type) {
        case linker::image_relative32: {
            const auto base = view.image_base();
            if (!base) {
                view.error(at, "ADDR32NB relocation requires a definition of __ImageBase");
                continue;
            }
            value -= *base;
            break;
        }
        case section_index16:
        case section_relative32:
            if (rel.type == section_index16) size = 2;
            if (symbol.removed) value = 0;
            else if (!symbol.output) {
                view.error(at, "section relocation requires a symbol in an output section");
                continue;
            } else if (rel.type == section_index16) value = symbol.output->index + addend;
            else value -= symbol.output->address;
            break;
        case r_x86_64_64:
            size = 8;
            view.absolute(at, size, symbol, value);
            if (pie && moves(symbol)) view.relative(at, value, "R_X86_64_64");
            break;
        case r_x86_64_32:
        case r_x86_64_32s:
        case r_x86_64_16:
        case r_x86_64_8:
            if (pie && moves(symbol)) {
                view.error(at, "narrow absolute address in a position-independent executable");
                continue;
            }
            signed_field = rel.type == r_x86_64_32s;
            if (rel.type == r_x86_64_16) size = 2;
            if (rel.type == r_x86_64_8) size = 1;
            if (size == 4) view.absolute(at, size, symbol, value);
            break;
        case r_x86_64_pc64:
        case r_x86_64_pc32:
        case r_x86_64_plt32:
        case r_x86_64_pc16:
        case r_x86_64_pc8:
            view.pc_relative(at);
            if (pie && !moves(symbol) && !symbol.removed && !(symbol.undefined && rel.type == r_x86_64_plt32)) {
                view.error(at, "PC-relative reference to a fixed address in a position-independent executable");
                continue;
            }
            if (rel.type == r_x86_64_pc64) size = 8;
            if (rel.type == r_x86_64_pc16) size = 2;
            if (rel.type == r_x86_64_pc8) size = 1;
            value -= place;
            signed_field = true;
            break;
        case r_x86_64_tpoff32:
        case r_x86_64_tpoff64:
        case r_x86_64_dtpoff32:
        case r_x86_64_dtpoff64: {
            const bool dtp = rel.type == r_x86_64_dtpoff32 || rel.type == r_x86_64_dtpoff64;
            size = rel.type == r_x86_64_tpoff64 || rel.type == r_x86_64_dtpoff64 ? 8 : 4;
            if (dtp && !section.alloc() && symbol.removed) {
                value = ~std::uint64_t{};
                break;
            }
            const auto base = view.tls_base();
            if (!base) {
                view.error(at, "TLS relocation without a TLS block");
                continue;
            }
            // Relaxed LD code uses the thread pointer. A DTP offset stored
            // in data or debug information remains relative to the module.
            const auto alignment = view.tls_alignment();
            value -= dtp && !(section.flags & elf::shf_execinstr) ? *base : (view.tls_end() + alignment - 1) & -alignment;
            signed_field = true;
            break;
        }
        case r_x86_64_size32:
        case r_x86_64_size64: {
            value = addend;
            if (rel.symbol.value) {
                const auto& entry = section.file->symbols[rel.symbol.value];
                value += entry.global ? entry.global->size : entry.size;
            }
            size = rel.type == r_x86_64_size64 ? 8 : 4;
            break;
        }
        case r_x86_64_gotpc32:
        case r_x86_64_gotpc64:
            view.pc_relative(at);
            value = got + addend - place;
            signed_field = true;
            size = rel.type == r_x86_64_gotpc64 ? 8 : 4;
            break;
        case r_x86_64_pltoff64:
        case r_x86_64_gotoff64:
            if (pie && !moves(symbol)) {
                view.error(at, "GOT-relative reference to a fixed address in a position-independent executable");
                continue;
            }
            value -= got;
            size = 8;
            break;
        case r_x86_64_got32:
        case r_x86_64_got64:
        case r_x86_64_gotpcrel64:
        case r_x86_64_gotpcrel:
        case r_x86_64_gotpcrelx:
        case r_x86_64_rex_gotpcrelx: {
            if (rel.type != r_x86_64_got32 && rel.type != r_x86_64_got64) view.pc_relative(at);
            const auto form = direct_form(view, rel, symbol);
            signed_field = true;
            if (form != Direct::None) {
                value -= place;
                if (form == Direct::Load) bytes[at - 2] = 0x8d;
                if (form == Direct::Call) {
                    bytes[at - 2] = 0x67;
                    bytes[at - 1] = 0xe8;
                }
                if (form == Direct::Jump) {
                    bytes[at - 2] = 0xe9;
                    store(bytes, at - 1, value + 1, 4);
                    bytes[at + 3] = 0x90;
                    continue;
                }
                if (form == Direct::Immediate) {
                    const auto op = bytes[at - 2], rex = bytes[at - 3];
                    bytes[at - 3] = (rex & 0xf8) | ((rex & 4) >> 2);
                    bytes[at - 2] = op == 0x85 ? 0xf7 : 0x81;
                    bytes[at - 1] = 0xc0 | ((bytes[at - 1] >> 3) & 7) | (op == 0x85 ? 0 : op & 0x38);
                    value = symbol.value;
                    view.absolute(at, size, symbol, value);
                }
            } else {
                const auto slot = slots_.find(symbol_key(section, rel.symbol.value));
                if (slot == slots_.end() || !got_->included() || !got_->output) {
                    view.error(at, "missing GOT entry");
                    continue;
                }
                value = slot->second * 8 + addend;
                if (rel.type != r_x86_64_got32 && rel.type != r_x86_64_got64) value += got - place;
                if (rel.type == r_x86_64_got64 || rel.type == r_x86_64_gotpcrel64) size = 8;
            }
            break;
        }
        default:
            view.error(at, "unsupported x86-64 relocation " + std::to_string(rel.type));
            continue;
        }
        if (at > bytes.size() || size > bytes.size() - at) {
            view.error(at, "relocation lies outside its section");
            continue;
        }
        if (size < 8) {
            const auto limit = std::uint64_t{1} << (8 * size);
            // The byte and word absolute fields accept either extension.
            const bool narrow_absolute = rel.type == r_x86_64_8 || rel.type == r_x86_64_16;
            if ((signed_field ? value + limit / 2 : value) >= limit &&
                !(narrow_absolute && value + limit / 2 < limit)) {
                view.error(at, "x86-64 relocation " + std::to_string(rel.type) + " against '" +
                                   std::string(symbol.name) + "' out of range");
                continue;
            }
        }
        store(bytes, at, value, size);
    }
}

// Adapted from the default linker script of GNU ld:
// Copyright (C) 2014-2026 Free Software Foundation, Inc.
// Copying and distribution of this script, with or without modification,
// are permitted in any medium without royalty provided the copyright
// notice and this notice are preserved.
std::string X86Linker::default_script(linker::OutputKind kind) const {
    if (kind == linker::OutputKind::Relocatable)
        return "SECTIONS { .text : { *(.text) } .rodata : { *(.rodata) } .eh_frame : { KEEP(*(.eh_frame)) }"
               " .tdata : { *(.tdata) } .tbss : { *(.tbss) } .data : { *(.data) } .bss : { *(.bss) } }";
    const auto base = std::to_string(*separate_code_base(kind));
    const std::string iplt_rela = kind == linker::OutputKind::Executable ?
        "  .rela.plt : { *(.rela.plt) PROVIDE_HIDDEN (__rela_iplt_start = .); *(.rela.iplt)"
        " PROVIDE_HIDDEN (__rela_iplt_end = .); }" : "  .rela.plt : { *(.rela.plt .rela.iplt) }";
    return "SECTIONS {\n PROVIDE (__executable_start = SEGMENT_START(\"text-segment\", " + base + "));\n"
           " . = SEGMENT_START(\"text-segment\", " + base + "); PROVIDE_HIDDEN (__ehdr_start = .); . += SIZEOF_HEADERS;\n" + R"ld(
  .note.gnu.property : { *(.note.gnu.property) }
  .note.gnu.build-id : { *(.note.gnu.build-id) }
  .hash : { *(.hash) }
  .gnu.hash : { *(.gnu.hash) }
  .dynsym : { *(.dynsym) }
  .dynstr : { *(.dynstr) }
  .rela.dyn : { *(.rela.dyn) }
)ld" + iplt_rela + R"ld(
  . = ALIGN(CONSTANT(MAXPAGESIZE));
  .init : { KEEP(*(.init)) } =0x90
  .plt : { *(.plt .iplt) }
  .text : { *(.text.unlikely .text.unlikely.*) *(.text.exit .text.exit.*)
            *(.text.startup .text.startup.*) *(.text.hot .text.hot.*) *(SORT(.text.sorted.*))
            *(.text .stub .text.* .gnu.linkonce.t.*) } =0x90
  .fini : { KEEP(*(.fini)) } =0x90
  PROVIDE (__etext = .); PROVIDE (_etext = .); PROVIDE (etext = .);
  . = ALIGN(CONSTANT(MAXPAGESIZE));
  .rodata : { *(.rodata .rodata.* .gnu.linkonce.r.*) }
  .eh_frame_hdr : { *(.eh_frame_hdr) }
  .eh_frame : ONLY_IF_RO { KEEP(*(.eh_frame .eh_frame.*)) }
  .gcc_except_table : ONLY_IF_RO { *(.gcc_except_table .gcc_except_table.*) }
  . = DATA_SEGMENT_ALIGN(CONSTANT(MAXPAGESIZE), CONSTANT(COMMONPAGESIZE));
  .eh_frame : ONLY_IF_RW { KEEP(*(.eh_frame .eh_frame.*)) }
  .gcc_except_table : ONLY_IF_RW { *(.gcc_except_table .gcc_except_table.*) }
  .tdata : { PROVIDE_HIDDEN (__tdata_start = .); *(.tdata .tdata.* .gnu.linkonce.td.*) }
  .tbss : { *(.tbss .tbss.* .gnu.linkonce.tb.* .tcommon) }
  .preinit_array : { PROVIDE_HIDDEN (__preinit_array_start = .); KEEP(*(.preinit_array))
                     PROVIDE_HIDDEN (__preinit_array_end = .); }
  .init_array : { PROVIDE_HIDDEN (__init_array_start = .);
                  KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
                  KEEP(*(.init_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o) .ctors))
                  PROVIDE_HIDDEN (__init_array_end = .); }
  .fini_array : { PROVIDE_HIDDEN (__fini_array_start = .);
                  KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
                  KEEP(*(.fini_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o) .dtors))
                  PROVIDE_HIDDEN (__fini_array_end = .); }
  .ctors : { KEEP(*crtbegin.o(.ctors)) KEEP(*crtbegin?.o(.ctors))
             KEEP(*(EXCLUDE_FILE (*crtend.o *crtend?.o) .ctors)) KEEP(*(SORT(.ctors.*))) KEEP(*(.ctors)) }
  .dtors : { KEEP(*crtbegin.o(.dtors)) KEEP(*crtbegin?.o(.dtors))
             KEEP(*(EXCLUDE_FILE (*crtend.o *crtend?.o) .dtors)) KEEP(*(SORT(.dtors.*))) KEEP(*(.dtors)) }
  .jcr : { KEEP(*(.jcr)) }
  .data.rel.ro : { *(.data.rel.ro.local* .gnu.linkonce.d.rel.ro.local.*)
                   *(.data.rel.ro .data.rel.ro.* .gnu.linkonce.d.rel.ro.*) }
  .dynamic : { *(.dynamic) }
  .got : { *(.got .igot) }
  . = DATA_SEGMENT_RELRO_END(SIZEOF(.got.plt) >= 24 ? 24 : 0, .);
  .got.plt : { *(.got.plt .igot.plt) }
  .data : { *(.data .data.* .gnu.linkonce.d.*) }
  _edata = .; PROVIDE (edata = .);
  . = ALIGN(ALIGNOF(NEXT_SECTION)); __bss_start = .;
  .bss : { *(.bss .bss.* .gnu.linkonce.b.*) *(COMMON) . = ALIGN(. != 0 ? 8 : 1); }
  . = ALIGN(8); _end = .; PROVIDE (end = .);
  . = DATA_SEGMENT_END(.);
  .comment 0 (INFO) : { *(.comment) }
  /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }
})ld";
}

} // namespace

std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo&) {
    return std::make_unique<X86Linker>();
}

} // namespace cross::x86_64
