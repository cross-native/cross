// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/linker.hpp"

#include "linker/linker.hpp"
#include "linker/thunks.hpp"
#include "target/arm/attributes.hpp"

#include <algorithm>
#include <map>
#include <tuple>

namespace cross::arm {
namespace {

using linker::InputFile;
using linker::InputSection;
using linker::OutputSection;
using linker::RelocationContext;
using Rel = assembler::Relocation;
namespace elf = assembler::elf;

constexpr std::uint32_t sht_exidx = 0x70000001;

bool branch(unsigned type) {
    return type == Call || type == Jump24 || type == Pc24 || type == Plt32;
}
bool thumb_branch(unsigned type) {
    return type == ThumbCall || type == ThumbJump24;
}
bool got_entry(unsigned type) {
    return type == GotBrel || type == GotPrel;
}
unsigned width(unsigned type) {
    return type == Abs8 ? 1 : type == Abs16 ? 2 : 4;
}

std::int32_t extend(std::uint32_t value, unsigned bits) {
    return static_cast<std::int32_t>(value << (32 - bits)) >> (32 - bits);
}

// REL addends include the PC bias. Both MOVW and MOVT carry signed
// sixteen-bit addends, irrespective of the half selected at final link.
std::int64_t addend(const InputSection& section, const Rel& rel) {
    if (section.rela) return rel.addend;
    const auto n = width(rel.type);
    if (rel.offset > section.data.size() || section.data.size() - rel.offset < n) return 0;
    const auto word = read_word(std::span(section.data).subspan(rel.offset, n));
    if (branch(rel.type)) {
        const auto h = (word >> 28) == 15 ? ((word >> 23) & 2) : 0;
        return extend((word << 2) | h, 26);
    }
    if (thumb_branch(rel.type)) {
        const auto s = (word >> 10) & 1;
        const auto i1 = 1 ^ s ^ ((word >> 29) & 1);
        const auto i2 = 1 ^ s ^ ((word >> 27) & 1);
        return extend((s << 24) | (i1 << 23) | (i2 << 22) | ((word & 1023) << 12) | ((word >> 15) & 4094), 25);
    }
    if (rel.type >= Movw && rel.type <= MovtPrel) return extend(((word >> 4) & 0xf000) | (word & 0xfff), 16);
    if (rel.type >= ThumbMovw && rel.type <= ThumbMovtPrel)
        return extend(((word & 15) << 12) | ((word & 1024) << 1) | ((word >> 20) & 0x700) | ((word >> 16) & 255), 16);
    return extend(word, rel.type == Prel31 ? 31 : n * 8);
}

bool insert(unsigned type, std::int64_t value, std::span<std::uint8_t> field) {
    if (field.size() < width(type)) return false;
    auto bytes = field.first(width(type));
    const auto word = read_word(bytes);
    auto bits = static_cast<std::uint32_t>(value);
    if (branch(type)) {
        const bool blx = (word >> 28) == 15;
        if (value < -(1 << 25) || value >= (1 << 25) || (bits & (blx ? 1 : 3))) return false;
        bits = (word & (blx ? 0xfe000000U : 0xff000000U)) | ((bits >> 2) & 0xffffff) | (blx ? ((bits & 2) << 23) : 0);
    } else if (thumb_branch(type)) {
        if (value < -(1 << 24) || value >= (1 << 24) || (bits & 1)) return false;
        const auto s = (bits >> 24) & 1;
        const auto j1 = 1 ^ s ^ ((bits >> 23) & 1);
        const auto j2 = 1 ^ s ^ ((bits >> 22) & 1);
        bits =
            (word & 0xd000f800U) | (s << 10) | ((bits >> 12) & 1023) | (j1 << 29) | (j2 << 27) | ((bits & 4094) << 15);
    } else if (type >= Movw && type <= ThumbMovtPrel) {
        if (value < -32768 || value > 65535) return false;
        if (type < ThumbMovw)
            bits = insert_half(word, bits);
        else
            bits = (word & 0x8f00fbf0U) | ((bits >> 12) & 15) | ((bits >> 1) & 1024) | ((bits & 0x700) << 20) |
                   ((bits & 255) << 16);
    } else if (type == Prel31) {
        if (value < -(1 << 30) || value >= (1 << 30)) return false;
        bits = (word & 0x80000000U) | (bits & 0x7fffffff);
    } else if (type == V4Bx || type == None)
        return true;
    write_word(bytes, bits);
    return true;
}

using Bytes = std::span<const std::uint8_t>;

bool uleb(Bytes& bytes, unsigned& result) {
    result = 0;
    for (unsigned shift = 0; shift <= 28 && !bytes.empty(); shift += 7) {
        auto b = bytes.front();
        bytes = bytes.subspan(1);
        if (shift == 28 && b >= 16) return false;
        result |= static_cast<unsigned>(b & 127) << shift;
        if (b < 128) return true;
    }
    return false;
}

bool string(Bytes& bytes) {
    auto end = std::ranges::find(bytes, 0);
    if (end == bytes.end()) return false;
    bytes = bytes.subspan(static_cast<std::size_t>(end - bytes.begin()) + 1);
    return true;
}

bool decode_attributes(Bytes bytes, Attributes& tags) {
    if (bytes.empty() || bytes.front() != 'A') return false;
    bytes = bytes.subspan(1);
    while (!bytes.empty()) {
        if (bytes.size() < 5) return false;
        auto size = read_word(bytes.first(4));
        if (size < 5 || size > bytes.size()) return false;
        auto vendor = bytes.subspan(4, size - 4);
        bytes = bytes.subspan(size);
        constexpr std::uint8_t aeabi[] = {'a', 'e', 'a', 'b', 'i', 0};
        if (vendor.size() < 6 || !std::ranges::equal(vendor.first(6), aeabi)) continue;
        vendor = vendor.subspan(6);
        while (!vendor.empty()) {
            if (vendor.size() < 5) return false;
            auto scope = vendor.front();
            size = read_word(vendor.subspan(1, 4));
            if (size < 5 || size > vendor.size()) return false;
            auto attrs = vendor.subspan(5, size - 5);
            vendor = vendor.subspan(size);
            if (scope != 1) continue;
            while (!attrs.empty()) {
                unsigned tag{}, value{};
                if (!uleb(attrs, tag)) return false;
                if (tag == 4 || tag == 5 || (tag > 32 && tag % 2)) {
                    if (!string(attrs)) return false;
                } else {
                    if (!uleb(attrs, value)) return false;
                    if (tag == 32) {
                        if (!string(attrs)) return false;
                    } else
                        tags[tag] = value;
                }
            }
        }
    }
    return true;
}

struct Key {
    const void* owner;
    std::uint32_t index;
    auto operator<=>(const Key&) const = default;
};

Key symbol_key(const InputSection& section, const Rel& rel) {
    const auto i = rel.symbol.value;
    const auto& symbols = section.file->symbols;
    if (i < symbols.size() && symbols[i].global) return {symbols[i].global, 0};
    return {section.file, i};
}

struct Stub : linker::ThunkSection {
    struct Veneer {
        InputSection* caller;
        Rel relocation;
    };
    std::vector<Veneer> veneers;
    std::size_t size{4}; // Branch around the veneer bodies.
    std::map<std::tuple<Key, std::int64_t, bool>, std::size_t> offsets;
};

auto key(const InputSection& section, const Rel& rel) {
    return std::tuple{symbol_key(section, rel), addend(section, rel), thumb_branch(rel.type)};
}

bool reaches(std::int32_t delta, bool thumb, bool thumb2) {
    const int range = 1 << (thumb ? (thumb2 ? 24 : 22) : 25);
    return delta >= -range && delta < range;
}

class ArmLinker final : public linker::Target {
public:
    bool add_object(const InputFile& file, Diagnostics& diagnostics) override {
        if (file.raw) return true;
        if (file.object.elf64 || file.object.big_endian || (file.flags & 0x00800000)) {
            diagnostics.command_error(file.name() + ": expected a little-endian ARM ELF32 object");
            return false;
        }
        return true;
    }
    std::uint32_t output_flags() const override { return eabi5 | (partial_ ? 0 : hard_ ? 0x400 : 0x200); }
    std::uint32_t absolute_relocation() const override { return Abs32; }
    std::uint64_t page_size() const override { return 4096; }
    std::string_view common_section(std::uint32_t) const override { return {}; }
    bool undefined_index(std::uint32_t) const override { return false; }
    void prune(InputSection&, const std::function<bool(std::uint32_t)>&) const override {}
    void merge_sections(std::span<InputSection* const>, Diagnostics&) override;
    void finish_sections(std::optional<std::uint64_t>) override {}
    std::vector<std::pair<std::uint32_t, OutputSection*>>
    extra_segments(std::span<OutputSection* const> sections) const override {
        for (auto* out : sections)
            if (out->name == ".ARM.exidx" && out->size) return {{0x70000001, out}};
        return {};
    }
    void relocate(const RelocationContext&, std::span<std::uint8_t>) const override;
    bool add_thunks(std::span<OutputSection* const>, const linker::ContextFactory&, const linker::Insert&) override;
    std::vector<std::unique_ptr<InputSection>> create_sections(std::span<InputSection* const>) override;
    std::vector<CreatedSymbol> created_symbols() const override {
        if (got_) return {{"_GLOBAL_OFFSET_TABLE_", got_}};
        return {};
    }
    std::uint32_t link_order_index(const OutputSection& output) const override {
        if (output.type != sht_exidx) return 0;
        for (const auto* index : output.sections) {
            const auto owner = code_.find(index);
            if (owner != code_.end() && owner->second->output) return owner->second->output->index;
        }
        return 0;
    }
    std::vector<CreatedSymbol> mapping_symbols() const override {
        std::vector<CreatedSymbol> result;
        for (auto& stub : groups_.stubs) {
            if (!stub->section) continue;
            result.push_back({"$a", stub->section, 0});
            std::uint64_t offset = 4;
            for (auto& veneer : stub->veneers) {
                if (thumb_branch(veneer.relocation.type)) {
                    result.push_back({"$t", stub->section, offset});
                    offset += 4;
                }
                if (offset != 4) result.push_back({"$a", stub->section, offset});
                result.push_back({"$d", stub->section, offset + 8});
                offset += 12;
            }
        }
        return result;
    }
    void size_sections(std::span<InputSection* const>) override;
    void fill_sections(std::span<InputSection* const>, const linker::ContextFactory&) override;
    bool sections_end_locals(const linker::OutputFormat&) const override { return false; }
    void finish_output_section(std::string_view, const linker::OutputFormat&, std::uint32_t&, std::uint64_t&,
                               std::uint64_t&) const override {}
    std::string default_script(linker::OutputKind) const override;
    bool default_executable_stack() const override { return false; }
    bool local_label(std::string_view name) const override { return name.starts_with(".L"); }
    std::vector<std::int64_t> addends(const InputSection& section) const override {
        std::vector<std::int64_t> values;
        for (auto& rel : section.relocations) values.push_back(addend(section, rel));
        return values;
    }
    bool store_addend(std::uint32_t type, std::int64_t n, std::span<std::uint8_t> bytes) const override {
        if (type >= Movw && type <= ThumbMovtPrel && n > 32767) return false;
        return insert(type, n, bytes);
    }

private:
    struct Slot {
        InputSection* input;
        unsigned index;
        std::size_t offset;
    };
    InputSection* got_{};
    std::map<Key, Slot> slots_;
    linker::ThunkGroups<Stub> groups_;
    std::map<const InputSection*, const InputSection*> code_;
    bool hard_{}, partial_{true}, blx_{}, thumb2_{}, hints_{};
};

void ArmLinker::merge_sections(std::span<InputSection* const> sections, Diagnostics& diagnostics) {
    InputSection* output = nullptr;
    Attributes merged;
    std::optional<unsigned> pcs;
    for (auto* section : sections) {
        for (auto* index : section->dependents)
            if (index->type == sht_exidx) code_[index] = section;
        if (section->type != sht_attributes) continue;
        Attributes tags;
        if (!decode_attributes(section->data, tags)) {
            diagnostics.command_error(section->location(0) + ": invalid .ARM.attributes");
            continue;
        }
        if (tags[6] >= 11 || (tags[7] && tags[7] != 'A')) {
            diagnostics.command_error(section->location(0) + ": incompatible ARM architecture profile");
            continue;
        }
        // Tag_ABI_VFP_args defaults to base PCS when the object uses
        // floating-point types. Pure assembly can be PCS-neutral.
        if ((tags.contains(28) || tags[23]) && tags[28] != 3) {
            if (pcs && *pcs != tags[28])
                diagnostics.command_error(section->location(0) + ": incompatible VFP argument conventions");
            pcs = tags[28];
        }
        for (auto [tag, value] : tags) {
            if (!value) continue;
            if (tag == 10 && (merged[tag] == 3 || value == 3))
                merged[tag] = 3;
            else if (tag == 68)
                merged[tag] |= value;
            else
                merged[tag] = std::max(merged[tag], value);
        }
        if (!output)
            output = section;
        else {
            section->discarded = true;
            section->combined = output;
        }
    }
    if (!output) return;
    hard_ = pcs == 1;
    if (pcs) merged[28] = *pcs;
    blx_ = merged[6] >= 3;
    thumb2_ = merged[9] == 2;
    hints_ = merged[6] >= 9;
    output->data = encode_attributes(merged);
    output->size = output->data.size();
}

std::vector<std::unique_ptr<InputSection>> ArmLinker::create_sections(std::span<InputSection* const> sections) {
    partial_ = false;
    std::vector<std::unique_ptr<InputSection>> result;
    for (auto* section : sections) {
        if (std::ranges::none_of(section->relocations,
                                 [](auto& rel) { return got_entry(rel.type) || rel.type == BasePrel; }))
            continue;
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
    return result;
}

void ArmLinker::size_sections(std::span<InputSection* const> sections) {
    if (!got_) return;
    slots_.clear();
    for (auto* section : sections)
        for (auto& rel : section->relocations)
            if (got_entry(rel.type))
                slots_.try_emplace(symbol_key(*section, rel), Slot{section, rel.symbol.value, 12 + slots_.size() * 4});
    got_->size = 12 + slots_.size() * 4;
    got_->data.assign(got_->size, 0);
}

std::uint32_t destination(const RelocationContext& view, const Rel& rel) {
    const auto target = view.symbol(rel.symbol.value);
    const auto bias = thumb_branch(rel.type) ? 4U : 8U;
    return static_cast<std::uint32_t>(target.value) + static_cast<std::uint32_t>(addend(view.section(), rel)) + bias;
}

bool ArmLinker::add_thunks(std::span<OutputSection* const> outputs, const linker::ContextFactory& context,
                           const linker::Insert& insert_section) {
    bool has_thumb = false;
    for (auto* output : outputs)
        for (auto* input : output->sections)
            has_thumb |= std::ranges::any_of(input->relocations, [](auto& r) { return thumb_branch(r.type); });
    groups_.group(outputs, (has_thumb ? (thumb2_ ? 15U : 3U) : 31U) << 20);
    for (auto* output : outputs)
        for (auto* section : output->sections) {
            auto* stub = groups_.find(section);
            if (!stub || section->relocations.empty()) continue;
            auto view = context(*section);
            for (auto& rel : section->relocations) {
                const bool thumb = thumb_branch(rel.type);
                if (!thumb && !branch(rel.type)) continue;
                auto symbol = view->symbol(rel.symbol.value);
                if (symbol.undefined || symbol.removed) continue;
                const auto dest = destination(*view, rel);
                const auto delta = static_cast<std::int32_t>((dest & ~1U) - view->place(rel.offset) - (thumb ? 4 : 8));
                const bool interwork = thumb != bool(dest & 1);
                if (reaches(delta, thumb, thumb2_) &&
                    (!interwork || (blx_ && (rel.type == Call || rel.type == ThumbCall))))
                    continue;
                if (stub->offsets.emplace(key(*section, rel), stub->size).second) {
                    stub->veneers.push_back({section, rel});
                    stub->size += thumb ? 16 : 12;
                }
            }
        }
    return groups_.place(context, insert_section, 4, [](auto& stub, std::uint64_t) { return stub.size; });
}

void ArmLinker::fill_sections(std::span<InputSection* const>, const linker::ContextFactory& context) {
    for (auto& [id, slot] : slots_) {
        auto sym = context(*slot.input)->symbol(slot.index);
        write_word(std::span(got_->data).subspan(slot.offset, 4), static_cast<std::uint32_t>(sym.value));
    }
    for (auto& stub : groups_.stubs) {
        if (!stub->section) continue;
        std::span data(stub->section->data);
        write_word(data.first(4), 0xea000000U | static_cast<std::uint32_t>((data.size() - 8) / 4));
        data = data.subspan(4);
        for (auto& veneer : stub->veneers) {
            // Thumb BX PC switches to the aligned A32 body. BX IP works
            // on ARMv4T and preserves LR for both calls and tail jumps.
            const bool thumb = thumb_branch(veneer.relocation.type);
            if (thumb) {
                write_word(data.first(4), 0x46c04778);
                data = data.subspan(4);
            }
            write_word(data.first(4), 0xe59fc000);
            write_word(data.subspan(4, 4), 0xe12fff1c);
            write_word(data.subspan(8, 4), destination(*context(*veneer.caller), veneer.relocation));
            data = data.subspan(12);
        }
    }
}

void ArmLinker::relocate(const RelocationContext& context, std::span<std::uint8_t> bytes) const {
    const auto& section = context.section();
    for (auto& rel : section.relocations) {
        const auto type = rel.type;
        if (type == None || type == V4Bx) continue;
        auto error = [&](std::string message) { context.error(rel.offset, message); };
        if (rel.offset > bytes.size() || bytes.size() - rel.offset < width(type)) {
            error("ARM relocation lies outside its section");
            continue;
        }
        auto field = bytes.subspan(rel.offset, width(type));
        const auto symbol = context.symbol(rel.symbol.value);
        if (symbol.removed && section.alloc() && section.name != ".eh_frame") {
            error("ARM relocation refers to discarded code");
            continue;
        }
        const auto a = static_cast<std::uint32_t>(addend(section, rel));
        const auto p = static_cast<std::uint32_t>(context.place(rel.offset));
        const auto s = static_cast<std::uint32_t>(symbol.undefined || symbol.removed ? 0 : symbol.value);
        // AAELF32 treats T as a separate bit. In particular an odd
        // addend on a Thumb function must not carry into the address.
        bool function = false;
        if (rel.symbol.value < section.file->symbols.size()) {
            const auto& ref = section.file->symbols[rel.symbol.value];
            function = (ref.global ? ref.global->type : ref.type) == elf::stt_func;
        }
        const auto t = function ? (s & 1) : 0;
        const auto sa = symbol.merge ? static_cast<std::uint32_t>(context.merged(*symbol.merge, a)) : (s & ~t) + a;
        const auto relative = (sa | t) - p;
        if (branch(type) || thumb_branch(type)) {
            auto word = read_word(field);
            const bool thumb = thumb_branch(type);
            if (symbol.undefined) {
                const auto condition = (word >> 28) == 15 ? 14 : word >> 28;
                const auto nop = (condition << 28) | (hints_ ? 0x0320f000U : 0x01a00000U);
                write_word(field, thumb ? (thumb2_ ? 0x8000f3af : 0x46c046c0) : nop);
                continue;
            }
            auto dest = destination(context, rel);
            const bool direct = blx_ && (type == Call || type == ThumbCall) &&
                                reaches(static_cast<std::int32_t>((dest & ~1U) - p - (thumb ? 4 : 8)), thumb, thumb2_);
            if (auto* stub = groups_.find(&section); stub && !direct) {
                const auto it = stub->offsets.find(key(section, rel));
                if (it != stub->offsets.end())
                    dest = static_cast<std::uint32_t>(context.merged(*stub->section, it->second)) | unsigned(thumb);
            }
            const bool exchange = bool(dest & 1) != thumb;
            auto pc = p + (thumb ? 4 : 8);
            if (exchange && thumb) pc &= ~3U;
            const auto delta = static_cast<std::int32_t>((dest & ~1U) - pc);
            if ((exchange && (!blx_ || (type != Call && type != ThumbCall))) || (!(dest & 1) && (dest & 2)) ||
                !reaches(delta, thumb, thumb2_)) {
                error("ARM branch misaligned or out of range of its destination or veneer");
                continue;
            }
            if (type == Call) word = (word & 0xffffff) | (exchange ? 0xfa000000 : 0xeb000000);
            if (type == ThumbCall) word = (word & ~0x10000000U) | (exchange ? 0 : 0x10000000U);
            write_word(field, word);
            if (!insert(type, delta, field)) error("ARM branch displacement out of range");
            continue;
        }
        std::int64_t value{};
        switch (type) {
        case Abs32:
        case Abs32NoI:
        case Target1:
        case Abs16:
        case Abs8:
            value = symbol.removed && context.tombstone() ? static_cast<std::uint32_t>(*context.tombstone())
                    : type == Abs32 || type == Target1    ? sa | t
                                                          : sa;
            if ((type == Abs16 && sa > 65535) || (type == Abs8 && sa > 255)) {
                error("ARM absolute relocation out of range");
                continue;
            }
            break;
        case Rel32:
        case Target2:
        case Prel31:
            value = static_cast<std::int32_t>(relative);
            break;
        case Rel32NoI:
            value = static_cast<std::int32_t>(sa - p);
            break;
        case Movw:
        case ThumbMovw:
            value = (sa | t) & 65535;
            break;
        case Movt:
        case ThumbMovt:
            value = sa >> 16;
            break;
        case MovwPrel:
        case ThumbMovwPrel:
            value = relative & 65535;
            break;
        case MovtPrel:
        case ThumbMovtPrel:
            value = (sa - p) >> 16;
            break;
        case BasePrel:
            value = static_cast<std::uint32_t>(context.merged(*got_, 0) + a - p);
            break;
        case GotBrel:
        case GotPrel: {
            const auto it = slots_.find(symbol_key(section, rel));
            if (it == slots_.end()) {
                error("missing ARM GOT entry");
                continue;
            }
            value = static_cast<std::uint32_t>(it->second.offset + a +
                                               (type == GotPrel ? context.merged(*got_, 0) - p : 0));
            break;
        }
        default:
            error("unsupported ARM relocation " + std::to_string(type));
            continue;
        }
        if (!insert(type, value, field)) error("ARM relocation out of range");
    }
}

std::string ArmLinker::default_script(linker::OutputKind kind) const {
    if (kind == linker::OutputKind::Relocatable)
        return R"(SECTIONS {
            .text 0 : { *(.text) }
            .rodata 0 : { *(.rodata) }
            .data 0 : { *(.data) }
            .bss 0 : { *(.bss) }
            .ARM.attributes 0 : { KEEP(*(.ARM.attributes)) }
        })";
    return R"(ENTRY(_start)
        SECTIONS {
            . = SEGMENT_START("text-segment", 0x10000) + SIZEOF_HEADERS;
            .text : { *(.text .text.*) }
            .rodata : { *(.rodata .rodata.*) }
            .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) }
            .ARM.exidx : {
                PROVIDE_HIDDEN(__exidx_start = .);
                *(.ARM.exidx* .gnu.linkonce.armexidx.*)
                PROVIDE_HIDDEN(__exidx_end = .);
            }
            .eh_frame : { KEEP(*(.eh_frame)) }
            . = ALIGN(0x1000);
            .got : { *(.got.plt) *(.got) }
            .data : { *(.data .data.*) }
            .bss : { *(.bss .bss.*) *(COMMON) }
            .ARM.attributes 0 : { KEEP(*(.ARM.attributes)) }
            /DISCARD/ : { *(.note.GNU-stack) }
        })";
}

} // namespace

std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo&) {
    return std::make_unique<ArmLinker>();
}

} // namespace cross::arm
