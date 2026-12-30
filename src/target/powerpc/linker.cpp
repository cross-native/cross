// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/linker.hpp"

#include "linker/linker.hpp"
#include "linker/thunks.hpp"
#include "target/powerpc/elf.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cross::powerpc {
namespace {

using linker::InputFile;
using linker::InputSection;
using linker::OutputSection;
namespace elf = assembler::elf;

constexpr std::pair<std::uint32_t, const char*> relocation_names[] = {
    {r_ppc_none, "R_PPC_NONE"}, {r_ppc_addr32, "R_PPC_ADDR32"}, {r_ppc_addr24, "R_PPC_ADDR24"},
    {r_ppc_addr16, "R_PPC_ADDR16"}, {r_ppc_addr16_lo, "R_PPC_ADDR16_LO"}, {r_ppc_addr16_hi, "R_PPC_ADDR16_HI"},
    {r_ppc_addr16_ha, "R_PPC_ADDR16_HA"}, {r_ppc_addr14, "R_PPC_ADDR14"},
    {r_ppc_addr14_brtaken, "R_PPC_ADDR14_BRTAKEN"}, {r_ppc_addr14_brntaken, "R_PPC_ADDR14_BRNTAKEN"},
    {r_ppc_rel24, "R_PPC_REL24"}, {r_ppc_rel14, "R_PPC_REL14"}, {r_ppc_rel14_brtaken, "R_PPC_REL14_BRTAKEN"},
    {r_ppc_rel14_brntaken, "R_PPC_REL14_BRNTAKEN"}, {r_ppc_pltrel24, "R_PPC_PLTREL24"},
    {r_ppc_local24pc, "R_PPC_LOCAL24PC"}, {r_ppc_uaddr32, "R_PPC_UADDR32"}, {r_ppc_uaddr16, "R_PPC_UADDR16"},
    {r_ppc_rel32, "R_PPC_REL32"}, {r_ppc_sdarel16, "R_PPC_SDAREL16"},
    {r_ppc_got16, "R_PPC_GOT16"}, {r_ppc_got16_lo, "R_PPC_GOT16_LO"},
    {r_ppc_got16_hi, "R_PPC_GOT16_HI"}, {r_ppc_got16_ha, "R_PPC_GOT16_HA"},
    {r_ppc_rel16, "R_PPC_REL16"}, {r_ppc_rel16_lo, "R_PPC_REL16_LO"},
    {r_ppc_rel16_hi, "R_PPC_REL16_HI"}, {r_ppc_rel16_ha, "R_PPC_REL16_HA"},
    {r_ppc_tls, "R_PPC_TLS"}, {r_ppc_tprel16, "R_PPC_TPREL16"}, {r_ppc_tprel16_lo, "R_PPC_TPREL16_LO"},
    {r_ppc_tprel16_hi, "R_PPC_TPREL16_HI"}, {r_ppc_tprel16_ha, "R_PPC_TPREL16_HA"},
    {r_ppc_tprel32, "R_PPC_TPREL32"}, {r_ppc_dtprel32, "R_PPC_DTPREL32"}, {r_ppc_got_tprel16, "R_PPC_GOT_TPREL16"},
    {r_ppc_emb_sda2rel, "R_PPC_EMB_SDA2REL"}, {r_ppc_emb_sda21, "R_PPC_EMB_SDA21"},
};

std::string relocation_name(std::uint32_t type) {
    for (const auto& [value, name] : relocation_names)
        if (value == type) return name;
    return "relocation type " + std::to_string(type);
}

std::string hex(std::uint64_t value) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%#llx", static_cast<unsigned long long>(value));
    return buffer;
}

std::uint32_t read32(std::span<const std::uint8_t> bytes, std::uint64_t offset) {
    std::uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index) value = value << 8 | bytes[offset + index];
    return value;
}

void write_bytes(std::span<std::uint8_t> bytes, std::uint64_t offset, std::uint64_t value, unsigned size) {
    for (unsigned index = 0; index < size; ++index)
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8 * (size - 1 - index)));
}

// The small data area that a base register reaches: its sections, the symbol
// 32 KiB past its start, and the register.
struct SmallData {
    std::string_view data;
    std::string_view zero;
    const char* base;
    unsigned register_number;
};
constexpr SmallData small_data[]{{".sdata", ".sbss", "_SDA_BASE_", 13}, {".sdata2", ".sbss2", "_SDA2_BASE_", 2}};
constexpr std::uint64_t small_data_bias = 0x8000;

std::int64_t distance(std::uint64_t to, std::uint64_t from) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(to - from));
}

bool branch24(std::uint32_t type) {
    return type == r_ppc_rel24 || type == r_ppc_pltrel24 || type == r_ppc_local24pc;
}

bool reaches(std::int64_t delta) {
    return delta >= -(1 << 25) && delta < (1 << 25);
}

// PLTREL24's addend locates the caller's GOT pointer, not the callee.
std::int64_t branch_addend(const assembler::Relocation& relocation) {
    return relocation.type == r_ppc_pltrel24 ? 0 : relocation.addend;
}

struct Destination {
    const void* symbol;
    std::uint32_t index;
    std::int64_t addend;
    auto operator<=>(const Destination&) const = default;
};

Destination destination(const InputSection& section, const assembler::Relocation& relocation) {
    const auto index = relocation.symbol.value;
    const auto& file = *section.file;
    if (index < file.symbols.size() && file.symbols[index].global)
        return {file.symbols[index].global, 0, branch_addend(relocation)};
    return {&file, index, branch_addend(relocation)};
}

std::uint64_t branch_target(const linker::RelocationContext& view, const assembler::Relocation& relocation) {
    const auto symbol = view.symbol(relocation.symbol.value);
    const auto addend = static_cast<std::uint64_t>(branch_addend(relocation));
    return symbol.merge ? view.merged(*symbol.merge, addend) : symbol.value + addend;
}

constexpr std::uint64_t tp_bias = 0x7000;

bool got_entry(std::uint32_t type) {
    return type == r_ppc_got_tprel16 || (type >= r_ppc_got16 && type <= r_ppc_got16_ha);
}

bool moves(const linker::SymbolValue& symbol) {
    return !symbol.undefined && !symbol.absolute && !symbol.removed;
}

auto got_key(const InputSection& section, const assembler::Relocation& rel) {
    auto key = destination(section, rel);
    key.addend = 0;
    return std::pair{key, rel.type == r_ppc_got_tprel16};
}

struct Stub : linker::ThunkSection {
    struct Veneer {
        InputSection* caller;
        assembler::Relocation relocation;
    };
    std::vector<Veneer> veneers;
    std::map<Destination, std::uint64_t> offsets;
};

bool indirect_jump(std::span<std::uint8_t> code, std::uint64_t pc, std::uint64_t slot) {
    // Recover the PC independently of the caller's GOT base.
    const auto delta = slot - (pc + 8);
    write_bytes(code, 0, 0x7c0802a6, 4);    // mflr r0
    write_bytes(code, 4, 0x429f0005, 4);    // bcl 20,31,.+4
    write_bytes(code, 8, 0x7d8802a6, 4);    // mflr r12
    write_bytes(code, 12, 0x7c0803a6, 4);   // mtlr r0
    write_bytes(code, 16, 0x3d8c0000 | (((delta + 0x8000) >> 16) & 65535), 4);
    write_bytes(code, 20, 0x818c0000 | (delta & 65535), 4);
    write_bytes(code, 24, 0x7d8903a6, 4);   // mtctr r12
    write_bytes(code, 28, 0x4e800420, 4);   // bctr
    return true;
}

class PowerPcLinker final : public linker::Target {
public:
    IndirectPlt indirect_plt() const override { return {248, 32, 4, indirect_jump}; }
    bool add_object(const InputFile& file, Diagnostics& diagnostics) override {
        if (file.raw) return true;
        if (file.object.elf64 || !file.object.big_endian) {
            diagnostics.command_error(file.name() + ": only big-endian ELF32 PowerPC objects are supported");
            return false;
        }
        return true;
    }
    [[nodiscard]] std::uint32_t output_flags() const override { return 0; }
    [[nodiscard]] std::uint32_t absolute_relocation() const override { return r_ppc_addr32; }
    [[nodiscard]] std::uint64_t page_size() const override { return 0x10000; }
    [[nodiscard]] std::string_view common_section(std::uint32_t) const override { return {}; }
    [[nodiscard]] bool undefined_index(std::uint32_t) const override { return false; }
    void prune(InputSection&, const std::function<bool(std::uint32_t)>&) const override {}
    void merge_sections(std::span<InputSection* const>, Diagnostics&) override {}
    void finish_sections(std::optional<std::uint64_t>) override {}
    [[nodiscard]] std::vector<std::pair<std::uint32_t, OutputSection*>> extra_segments(
        std::span<OutputSection* const>) const override {
        return {};
    }
    void relocate(const linker::RelocationContext& context, std::span<std::uint8_t> bytes) const override;
    bool add_thunks(std::span<OutputSection* const> outputs, const linker::ContextFactory& context,
                    const linker::Insert& insert) override {
        // Leave one MiB of the branch range for the stubs themselves.
        groups_.group(outputs, 31U << 20);
        for (auto* output : outputs) for (auto* section : output->sections) {
            auto* stub = groups_.find(section);
            if (!stub || section->relocations.empty()) continue;
            const auto view = context(*section);
            for (const auto& relocation : section->relocations) {
                if (!branch24(relocation.type)) continue;
                const auto symbol = view->symbol(relocation.symbol.value);
                if (symbol.undefined || symbol.removed) continue;
                const auto delta = distance(branch_target(*view, relocation), view->place(relocation.offset));
                if (reaches(delta) || (delta & 3)) continue;
                if (view->position_independent()) continue;
                if (stub->offsets.emplace(destination(*section, relocation), 4 + 16 * stub->veneers.size()).second)
                    stub->veneers.push_back({section, relocation});
            }
        }
        return groups_.place(context, insert, 4, [](const Stub& stub, std::uint64_t) {
            return 4 + 16 * stub.veneers.size();
        });
    }

    [[nodiscard]] bool uses_rela(bool) const override { return true; }
    [[nodiscard]] std::uint32_t relative_relocation() const override { return r_ppc_relative; }

    [[nodiscard]] std::size_t relative_relocations(std::span<InputSection* const> sections,
                                                   const linker::ContextFactory& context) const override {
        std::size_t count = 0;
        for (auto* section : sections) {
            if (!section->alloc() || section->relocations.empty() || section->nobits() ||
                (section->output && section->output->nobits())) continue;
            const auto view = context(*section);
            for (const auto& rel : section->relocations)
                if ((rel.type == r_ppc_addr32 || rel.type == r_ppc_uaddr32) && moves(view->symbol(rel.symbol.value)))
                    ++count;
        }
        for (const auto& [key, entry] : entries_)
            if (!key.second && moves(context(*entry.section)->symbol(entry.index))) ++count;
        return count;
    }

    void fill_sections(std::span<InputSection* const>, const linker::ContextFactory& context) override {
        for (const auto& [key, entry] : entries_) {
            const auto view = context(*entry.section);
            const auto symbol = view->symbol(entry.index);
            if (!key.second) {
                const auto value = symbol.undefined ? 0 : symbol.value;
                write_bytes(got_->data, entry.slot, value, 4);
                context(*got_)->retain(entry.slot, 4, r_ppc_addr32, symbol, value);
                if (view->position_independent() && moves(symbol))
                    context(*got_)->relative(entry.slot, value, "a GOT entry");
                continue;
            }
            if (symbol.undefined) continue;
            const auto tls = view->tls_base();
            if (!tls || !symbol.output || !(symbol.output->flags & elf::shf_tls)) {
                view->error(entry.offset, "initial-exec TLS needs a thread-local definition");
                continue;
            }
            write_bytes(got_->data, entry.slot, symbol.value - *tls - tp_bias, 4);
        }
        for (const auto& stub : groups_.stubs) {
            if (!stub->section) continue;
            auto& data = stub->section->data;
            // Fallthrough skips the group. bctr preserves the caller's LR.
            write_bytes(data, 0, 0x48000000 | data.size(), 4);
            std::uint64_t at = 4;
            for (const auto& veneer : stub->veneers) {
                const auto caller = context(*veneer.caller);
                const auto target = branch_target(*caller, veneer.relocation) & UINT32_MAX;
                const auto symbol = caller->symbol(veneer.relocation.symbol.value);
                const auto view = context(*stub->section);
                view->retain(at + 2, 2, r_ppc_addr16_ha, symbol, target);
                view->retain(at + 6, 2, r_ppc_addr16_lo, symbol, target);
                write_bytes(data, at, 0x3d800000 | (((target + 0x8000) >> 16) & 0xffff), 4); // lis r12,ha
                write_bytes(data, at + 4, 0x398c0000 | (target & 0xffff), 4); // addi r12,r12,l
                write_bytes(data, at + 8, 0x7d8903a6, 4); // mtctr r12
                write_bytes(data, at + 12, 0x4e800420, 4); // bctr
                at += 16;
            }
        }
    }

    // An empty section at the start of each small data area that a
    // relocation or a reference to its base uses, which places the base.
    std::vector<std::unique_ptr<InputSection>> create_sections(std::span<InputSection* const> sections) override {
        std::vector<std::unique_ptr<InputSection>> result;
        for (auto* section : sections) {
            const auto& symbols = section->file->symbols;
            if (std::ranges::none_of(section->relocations, [&](const auto& rel) {
                    return got_entry(rel.type) || (rel.symbol.value < symbols.size() &&
                        symbols[rel.symbol.value].name == "_GLOBAL_OFFSET_TABLE_");
                })) continue;
            auto got = std::make_unique<InputSection>();
            got->file = section->file;
            got->name = ".got";
            got->flags = elf::shf_alloc | elf::shf_write;
            got->alignment = 4;
            got->first = true;
            got_ = got.get();
            result.push_back(std::move(got));
            break;
        }
        for (std::size_t area = 0; area < std::size(small_data); ++area) {
            for (auto* section : sections) {
                const auto& symbols = section->file->symbols;
                if (std::ranges::none_of(section->relocations, [&](const auto& relocation) {
                        const auto index = relocation.symbol.value;
                        return relocation.type == r_ppc_emb_sda21 ||
                               relocation.type == (area == 0 ? r_ppc_sdarel16 : r_ppc_emb_sda2rel) ||
                               (index < symbols.size() && symbols[index].name == small_data[area].base);
                    })) continue;
                auto marker = std::make_unique<InputSection>();
                marker->file = section->file;
                marker->name = small_data[area].data;
                marker->flags = elf::shf_alloc | (area == 0 ? elf::shf_write : 0);
                marker->alignment = 4;
                marker->first = true;
                areas_[area] = marker.get();
                result.push_back(std::move(marker));
                break;
            }
        }
        return result;
    }
    [[nodiscard]] std::vector<CreatedSymbol> created_symbols() const override {
        std::vector<CreatedSymbol> result;
        if (got_) result.push_back({"_GLOBAL_OFFSET_TABLE_", got_});
        for (std::size_t area = 0; area < std::size(small_data); ++area)
            if (areas_[area]) result.push_back({small_data[area].base, areas_[area], small_data_bias});
        return result;
    }

    void relax_tls(InputSection& section, Diagnostics&) const override {
        // lwz rx,x@got@tprel(rb); add ry,rx,x@tls. Other uses keep their GOT slot.
        auto& relocs = section.relocations;
        for (std::size_t i = 1; i < relocs.size(); ++i) {
            auto& load = relocs[i - 1];
            auto& add = relocs[i];
            if (load.type != r_ppc_got_tprel16 || add.type != r_ppc_tls || load.symbol != add.symbol ||
                load.addend || add.addend || load.offset < 2 || load.offset > section.data.size() ||
                section.data.size() - load.offset < 6 || add.offset != load.offset + 2) continue;
            const auto a = read32(section.data, load.offset - 2), b = read32(section.data, add.offset);
            const auto reg = (a >> 21) & 31;
            if (a >> 26 != 32 || !reg || (b & 0xfc1fffff) != (0x7c001214 | reg << 16)) continue;
            write_bytes(section.data, load.offset - 2, 0x3c020000 | reg << 21, 4);
            write_bytes(section.data, add.offset, 0x38000000 | (b & 0x03ff0000), 4);
            load.type = r_ppc_tprel16_ha;
            add.type = r_ppc_tprel16_lo;
            add.offset += 2;
        }
    }
    void size_sections(std::span<InputSection* const> sections) override {
        if (!got_) return;
        entries_.clear();
        for (auto* section : sections) for (const auto& rel : section->relocations) {
            if (!got_entry(rel.type)) continue;
            entries_.try_emplace(got_key(*section, rel), Entry{section, rel.symbol.value, rel.offset,
                                                                  entries_.size() * 4});
        }
        got_->size = entries_.size() * 4;
        got_->data.assign(got_->size, 0);
    }
    [[nodiscard]] bool sections_end_locals(const linker::OutputFormat&) const override { return false; }
    void finish_output_section(std::string_view, const linker::OutputFormat&, std::uint32_t&, std::uint64_t&,
                               std::uint64_t&) const override {}
    [[nodiscard]] std::string default_script(linker::OutputKind kind) const override;
    [[nodiscard]] bool default_executable_stack() const override { return false; }
    [[nodiscard]] bool local_label(std::string_view) const override { return false; }
    [[nodiscard]] std::vector<std::int64_t> addends(const InputSection& section) const override {
        std::vector<std::int64_t> result;
        for (const auto& relocation : section.relocations) result.push_back(relocation.addend);
        return result;
    }
    bool store_addend(std::uint32_t, std::int64_t, std::span<std::uint8_t>) const override { return false; }

private:
    struct Entry {
        InputSection* section;
        std::uint32_t index;
        std::uint64_t offset, slot;
    };
    InputSection* got_{};
    std::map<std::pair<Destination, bool>, Entry> entries_;
    linker::ThunkGroups<Stub> groups_;
    InputSection* areas_[std::size(small_data)]{};
};

void PowerPcLinker::relocate(const linker::RelocationContext& context, std::span<std::uint8_t> bytes) const {
    const auto& section = context.section();
    // Debugging and unwind tables may refer to removed code.
    const bool dead_code = !section.alloc() || section.name == ".eh_frame";
    if (!section.rela && !section.relocations.empty()) {
        context.error(0, "REL relocations are not supported for PowerPC");
        return;
    }
    for (const auto& relocation : section.relocations) {
        const auto type = relocation.type;
        if (type == r_ppc_none) continue;
        const auto symbol = context.symbol(relocation.symbol.value);
        const auto offset = relocation.offset;
        std::string name = symbol.name.empty() ? std::string("<absolute>") : std::string(symbol.name);
        if (symbol.section && relocation.addend != 0)
            name += (relocation.addend < 0 ? "-" : "+") + hex(static_cast<std::uint64_t>(std::abs(relocation.addend)));
        const auto what = relocation_name(type) + " against '" + name + "'";
        const bool half = type == r_ppc_addr16 || type == r_ppc_uaddr16 || type == r_ppc_addr16_lo ||
                          type == r_ppc_addr16_hi || type == r_ppc_addr16_ha || type == r_ppc_sdarel16 ||
                          type == r_ppc_emb_sda2rel || (type >= r_ppc_tprel16 && type <= r_ppc_tprel16_ha) ||
                          got_entry(type) || (type >= r_ppc_rel16 && type <= r_ppc_rel16_ha);
        const unsigned size = half ? 2 : 4;
        if (offset > bytes.size() || size > bytes.size() - offset) {
            context.error(offset, relocation_name(type) + " lies outside its section");
            continue;
        }
        if (symbol.removed && !dead_code) {
            context.error(offset, relocation_name(type) + " refers to '" + name + "', which is in a discarded section");
            continue;
        }
        const auto tombstone = context.tombstone();
        if (symbol.removed && tombstone &&
            (type == r_ppc_addr32 || type == r_ppc_uaddr32 || type == r_ppc_addr16 ||
             type == r_ppc_uaddr16 || type == r_ppc_dtprel32)) {
            write_bytes(bytes, offset, *tombstone, size);
            continue;
        }
        const auto a = static_cast<std::uint64_t>(relocation.addend);
        const auto p = context.place(offset);
        // Addresses have 32 bits, so sums and differences wrap there.
        const auto s_a = (symbol.removed || symbol.undefined ? a
                          : symbol.merge ? context.merged(*symbol.merge, a) : symbol.value + a) & 0xffffffffU;
        const auto in_range = [&](std::int64_t value, std::int64_t low, std::int64_t high) {
            if (value >= low && value <= high) return true;
            context.error(offset, what + " out of range: " + std::to_string(value) + " is not in [" + std::to_string(low) +
                                      ", " + std::to_string(high) + "]");
            return false;
        };
        // A branch displacement or address in the bits of `mask`.
        const auto branch = [&](std::int64_t value, std::uint32_t mask, unsigned bits) {
            const auto limit = std::int64_t{1} << (bits - 1);
            if ((value & 3) != 0) {
                context.error(offset, what + ": " + hex(static_cast<std::uint64_t>(value)) + " is not a multiple of 4");
                return;
            }
            if (!in_range(value, -limit, limit - 4)) return;
            auto word = (read32(bytes, offset) & ~mask) | (static_cast<std::uint32_t>(value) & mask);
            // The hinted types state the likely direction, which the
            // processor assumes to be taken only for a backward branch.
            const bool taken = type == r_ppc_rel14_brtaken || type == r_ppc_addr14_brtaken;
            if (taken || type == r_ppc_rel14_brntaken || type == r_ppc_addr14_brntaken) {
                const bool backward = type == r_ppc_rel14_brtaken || type == r_ppc_rel14_brntaken
                    ? value < 0 : distance(s_a, p) < 0;
                word = (word & ~(1U << 21)) | (taken != backward ? 1U << 21 : 0);
            }
            write_bytes(bytes, offset, word, 4);
        };
        const auto base = [&](std::size_t area) -> std::optional<std::uint64_t> {
            const auto address = context.symbol_address(small_data[area].base);
            if (!address) context.error(offset, what + " needs a definition of '" + small_data[area].base + "'");
            return address;
        };
        const bool pie = section.alloc() && context.position_independent();
        if (pie && moves(symbol) && ((type >= r_ppc_addr24 && type <= r_ppc_addr14_brntaken) ||
                                     type == r_ppc_uaddr16)) {
            context.error(offset, what + " needs an absolute address in position-independent code");
            continue;
        }
        if (pie && symbol.absolute && (branch24(type) || (type >= r_ppc_rel14 && type <= r_ppc_rel14_brntaken) ||
            type == r_ppc_rel32 || (type >= r_ppc_rel16 && type <= r_ppc_rel16_ha))) {
            context.error(offset, what + " cannot reach an absolute symbol in position-independent code");
            continue;
        }
        // An image format can rebase the code, data and import areas
        // independently. Report the complete address even for halfwords.
        if (type == r_ppc_addr32 || type == r_ppc_uaddr32 || type == r_ppc_rel32)
            context.retain(offset, 4, type, symbol, s_a);
        else if ((type >= r_ppc_addr16 && type <= r_ppc_addr16_ha) ||
                 (type >= r_ppc_rel16 && type <= r_ppc_rel16_ha))
            context.retain(offset, 2, type, symbol, s_a);
        switch (type) {
        case r_ppc_addr32:
        case r_ppc_uaddr32:
            if (pie && moves(symbol)) context.relative(offset, s_a, what);
            context.absolute(offset, 4, symbol, s_a);
            write_bytes(bytes, offset, s_a, 4);
            break;
        case r_ppc_addr16:
        case r_ppc_uaddr16: {
            // A value read as signed or unsigned.
            const auto value = std::int64_t{static_cast<std::int32_t>(static_cast<std::uint32_t>(s_a))};
            if (in_range(value, -32768, 65535)) write_bytes(bytes, offset, s_a, 2);
            break;
        }
        case r_ppc_addr16_lo: write_bytes(bytes, offset, s_a, 2); break;
        case r_ppc_addr16_hi: write_bytes(bytes, offset, s_a >> 16, 2); break;
        case r_ppc_addr16_ha: write_bytes(bytes, offset, (s_a + 0x8000) >> 16, 2); break;
        case r_ppc_addr24: branch(distance(s_a, 0), 0x03fffffcU, 26); break;
        case r_ppc_addr14:
        case r_ppc_addr14_brtaken:
        case r_ppc_addr14_brntaken: branch(distance(s_a, 0), 0xfffcU, 16); break;
        case r_ppc_rel24:
        case r_ppc_pltrel24:
        case r_ppc_local24pc:
        case r_ppc_rel14:
        case r_ppc_rel14_brtaken:
        case r_ppc_rel14_brntaken: {
            context.pc_relative(offset);
            // A branch to an undefined weak symbol goes to the next
            // instruction.
            auto value = symbol.undefined ? 4 : distance(type == r_ppc_pltrel24 ? symbol.value : s_a, p);
            if (branch24(type)) {
                if (!reaches(value) && !(value & 3)) {
                    if (const auto* stub = groups_.find(&section)) {
                        const auto it = stub->offsets.find(destination(section, relocation));
                        if (it != stub->offsets.end()) value = distance(context.merged(*stub->section, it->second), p);
                    }
                }
                branch(value, 0x03fffffcU, 26);
            } else branch(value, 0xfffcU, 16);
            break;
        }
        case r_ppc_rel32:
            context.pc_relative(offset);
            write_bytes(bytes, offset, symbol.undefined ? a : s_a - p, 4);
            break;
        case r_ppc_rel16: case r_ppc_rel16_lo: case r_ppc_rel16_hi: case r_ppc_rel16_ha:
        case r_ppc_got16: case r_ppc_got16_lo: case r_ppc_got16_hi: case r_ppc_got16_ha:
        case r_ppc_got_tprel16: {
            std::uint64_t value;
            if (got_entry(type)) {
                const auto slot = entries_.find(got_key(section, relocation));
                if (slot == entries_.end() || !got_->included()) {
                    context.error(offset, what + " needs a GOT slot");
                    break;
                }
                value = slot->second.slot + a;
            } else {
                context.pc_relative(offset);
                value = s_a - p;
            }
            if ((type == r_ppc_rel16 || type == r_ppc_got16 || type == r_ppc_got_tprel16) &&
                !in_range(distance(value, 0), -32768, 32767)) break;
            if (type == r_ppc_rel16_ha || type == r_ppc_got16_ha) value += 0x8000;
            if (type == r_ppc_rel16_hi || type == r_ppc_rel16_ha ||
                type == r_ppc_got16_hi || type == r_ppc_got16_ha) value >>= 16;
            write_bytes(bytes, offset, value, 2);
            break;
        }
        case r_ppc_tls:
        case r_ppc_tprel16:
        case r_ppc_tprel16_lo:
        case r_ppc_tprel16_hi:
        case r_ppc_tprel16_ha:
        case r_ppc_dtprel32:
        case r_ppc_tprel32: {
            const auto tls = context.tls_base();
            if (!symbol.undefined && (!tls || !symbol.output || !(symbol.output->flags & elf::shf_tls))) {
                context.error(offset, what + " needs a thread-local definition");
                break;
            }
            auto value = symbol.undefined ? s_a : s_a - *tls - (type == r_ppc_dtprel32 ? 0x8000 : tp_bias);
            if (type == r_ppc_tls) break;
            if (type == r_ppc_tprel16 && !in_range(distance(value, 0), -32768, 32767)) break;
            if (type == r_ppc_tprel16_ha) value += 0x8000;
            if (type == r_ppc_tprel16_hi || type == r_ppc_tprel16_ha) value >>= 16;
            write_bytes(bytes, offset, value, size);
            break;
        }
        case r_ppc_sdarel16:
        case r_ppc_emb_sda2rel:
            if (const auto start = base(type == r_ppc_sdarel16 ? 0 : 1)) {
                const auto value = distance(s_a, *start);
                if (in_range(value, -32768, 32767)) write_bytes(bytes, offset, static_cast<std::uint64_t>(value), 2);
            }
            break;
        case r_ppc_emb_sda21: {
            const auto* output = symbol.output;
            // Image layouts qualify section names with the image name.
            std::string_view section_name = output ? output->name : std::string_view{};
            if (output && output->format_name) section_name = *output->format_name;
            else if (output && !output->image.empty()) section_name.remove_prefix(output->image.size());
            const auto area = std::ranges::find_if(small_data, [&](const SmallData& each) {
                return section_name == each.data || section_name == each.zero;
            });
            if (area == std::end(small_data)) {
                context.error(offset, what + " refers to a symbol outside the small data sections");
                break;
            }
            const auto start = base(static_cast<std::size_t>(area - small_data));
            if (!start) break;
            const auto value = distance(s_a, *start);
            if (!in_range(value, -32768, 32767)) break;
            const auto word = (read32(bytes, offset) & 0xffe00000U) | area->register_number << 16 |
                              (static_cast<std::uint32_t>(value) & 0xffffU);
            write_bytes(bytes, offset, word, 4);
            break;
        }
        default: context.error(offset, "unsupported " + what); break;
        }
    }
}

// Adapted from the default linker script of GNU ld:
// Copyright (C) 2014-2026 Free Software Foundation, Inc.
// Copying and distribution of this script, with or without modification,
// are permitted in any medium without royalty provided the copyright
// notice and this notice are preserved.
std::string PowerPcLinker::default_script(linker::OutputKind kind) const {
    if (kind == linker::OutputKind::Relocatable) {
        return "SECTIONS\n{\n"
               "  .init 0 : { KEEP (*(SORT_NONE(.init))) }\n"
               "  .text 0 : { *(.text) }\n"
               "  .fini 0 : { KEEP (*(SORT_NONE(.fini))) }\n"
               "  .rodata 0 : { *(.rodata) }\n"
               "  .sdata2 0 : { *(.sdata2) }\n"
               "  .sbss2 0 : { *(.sbss2) }\n"
               "  .eh_frame 0 : { KEEP (*(.eh_frame)) }\n"
               "  .data 0 : { *(.data) }\n"
               "  .sdata 0 : { *(.sdata) }\n"
               "  .sbss 0 : { *(.sbss) }\n"
               "  .bss 0 : { *(.bss) }\n"
               "}\n";
    }
    const bool pie = kind == linker::OutputKind::PositionIndependent;
    const std::string base = pie ? "0" : "0x10000000";
    std::string text =
        "ENTRY(_start)\n"
        "SECTIONS\n"
        "{\n"
        "  PROVIDE (__executable_start = SEGMENT_START(\"text-segment\", " + base + "));\n"
        "  . = SEGMENT_START(\"text-segment\", " + base + "); PROVIDE_HIDDEN (__ehdr_start = .); . += SIZEOF_HEADERS;\n"
        "  .hash : { *(.hash) }\n"
        "  .gnu.hash : { *(.gnu.hash) }\n"
        "  .dynsym : { *(.dynsym) }\n"
        "  .dynstr : { *(.dynstr) }\n"
        "  .rela.dyn : { *(.rela.dyn) }\n"
        "  .rela.plt : { PROVIDE_HIDDEN (__rela_iplt_start = .); *(.rela.iplt)"
        " PROVIDE_HIDDEN (__rela_iplt_end = .); }\n"
        "  .glink : { *(.iplt) }\n"
        "  .note.gnu.build-id : { *(.note.gnu.build-id) }\n"
        "  .init : { KEEP (*(SORT_NONE(.init))) } =0x60000000\n"
        "  .text :\n"
        "  {\n"
        "    *(.text.unlikely .text.*_unlikely .text.unlikely.*)\n"
        "    *(.text.exit .text.exit.*)\n"
        "    *(.text.startup .text.startup.*)\n"
        "    *(.text.hot .text.hot.*)\n"
        "    *(SORT(.text.sorted.*))\n"
        "    *(.text .stub .text.* .gnu.linkonce.t.*)\n"
        "  } =0x60000000\n"
        "  .fini : { KEEP (*(SORT_NONE(.fini))) } =0x60000000\n"
        "  PROVIDE (__etext = .);\n"
        "  PROVIDE (_etext = .);\n"
        "  PROVIDE (etext = .);\n"
        "  .rodata : { *(.rodata .rodata.* .gnu.linkonce.r.*) }\n"
        "  .sdata2 : { *(.sdata2 .sdata2.* .gnu.linkonce.s2.*) }\n"
        "  .sbss2 : { *(.sbss2 .sbss2.* .gnu.linkonce.sb2.*) }\n"
        "  .eh_frame_hdr : { *(.eh_frame_hdr) }\n"
        "  .eh_frame : { KEEP (*(.eh_frame)) *(.eh_frame.*) }\n"
        "  . = DATA_SEGMENT_ALIGN (CONSTANT (MAXPAGESIZE), CONSTANT (COMMONPAGESIZE));\n"
        "  .tdata : { PROVIDE_HIDDEN (__tdata_start = .); *(.tdata .tdata.* .gnu.linkonce.td.*) }\n"
        "  .tbss : { *(.tbss .tbss.* .gnu.linkonce.tb.*) *(.tcommon) }\n";
    for (const std::string_view table : {"preinit_array", "init_array", "fini_array"}) {
        const std::string name(table);
        text += "  ." + name + " :\n  {\n    PROVIDE_HIDDEN (__" + name + "_start = .);\n";
        if (table != "preinit_array") text += "    KEEP (*(SORT_BY_INIT_PRIORITY(." + name + ".*)))\n";
        text += "    KEEP (*(." + name + "))\n    PROVIDE_HIDDEN (__" + name + "_end = .);\n  }\n";
    }
    text += "  .ctors : { KEEP (*(SORT(.ctors.*))) KEEP (*(.ctors)) }\n"
            "  .dtors : { KEEP (*(SORT(.dtors.*))) KEEP (*(.dtors)) }\n"
            "  .data.rel.ro : { *(.data.rel.ro.local*) *(.data.rel.ro .data.rel.ro.*) }\n"
            "  .dynamic : { *(.dynamic) }\n"
            "  .got : { *(.got .igot.plt) }\n"
            "  .data : { PROVIDE (__data_start = .); *(.data .data.* .gnu.linkonce.d.*) }\n"
            "  .sdata : { *(.sdata .sdata.* .gnu.linkonce.s.*) }\n"
            "  _edata = .;\n"
            "  PROVIDE (edata = .);\n"
            "  __bss_start = .;\n"
            "  .sbss : { PROVIDE (__sbss_start = .); *(.sbss .sbss.* .gnu.linkonce.sb.*) *(.scommon)"
            " PROVIDE (__sbss_end = .); }\n"
            "  .bss : { *(.bss .bss.* .gnu.linkonce.b.*) *(COMMON) . = ALIGN(. != 0 ? 4 : 1); }\n"
            "  . = ALIGN(4);\n"
            "  _end = .;\n"
            "  PROVIDE (end = .);\n"
            "  . = DATA_SEGMENT_END (.);\n"
            "  .comment 0 (INFO) : { *(.comment) }\n";
    for (const std::string_view name : {"aranges", "info", "abbrev", "line", "frame", "str", "loc", "ranges", "addr",
                                        "line_str", "loclists", "macro", "names", "rnglists", "str_offsets"}) {
        const auto debug = ".debug_" + std::string(name);
        text += "  " + debug + " 0 : { *(" + debug + ") }\n";
    }
    text += "  .gnu.attributes 0 : { KEEP (*(.gnu.attributes)) }\n"
            "  /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }\n"
            "}\n";
    return text;
}

} // namespace

std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo&) {
    return std::make_unique<PowerPcLinker>();
}

} // namespace cross::powerpc
