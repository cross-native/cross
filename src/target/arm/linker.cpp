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
bool narrow_jump(unsigned type) {
    return type == ThumbJump8 || type == ThumbJump11;
}
bool thumb_branch(unsigned type) {
    return type == ThumbCall || type == ThumbJump24 || type == ThumbJump19 || narrow_jump(type);
}
bool got_entry(unsigned type) {
    return type == GotBrel || type == GotPrel || type == TlsIe;
}
unsigned width(unsigned type) {
    return type == Abs8 ? 1 : type == Abs16 || narrow_jump(type) ? 2 : 4;
}

std::int32_t extend(std::uint32_t value, unsigned bits) {
    return static_cast<std::int32_t>(value << (32 - bits)) >> (32 - bits);
}

int branch_range(unsigned type, bool thumb2) {
    switch (type) {
    case ThumbJump8:
        return 1 << 8;
    case ThumbJump11:
        return 1 << 11;
    case ThumbJump19:
        return 1 << 20;
    case ThumbCall:
        return 1 << (thumb2 ? 24 : 22);
    case ThumbJump24:
        return 1 << 24;
    default:
        return 1 << 25;
    }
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
    if (narrow_jump(rel.type)) return extend(word << 1, rel.type == ThumbJump8 ? 9 : 12);
    if (rel.type == ThumbJump19) {
        // B<cond>.W stores J1 and J2 directly, unlike BL and B.W.
        return extend(((word & 1024) << 10) | ((word & 63) << 12) | ((word >> 15) & 4094) | ((word >> 11) & 0x40000) |
                          ((word >> 8) & 0x80000),
                      21);
    }
    if (rel.type == ThumbPc12) {
        const auto offset = static_cast<int>((word >> 16) & 4095);
        return word & 128 ? offset : -offset;
    }
    if (rel.type == ThumbCall || rel.type == ThumbJump24) {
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

bool insert(unsigned type, std::int64_t value, std::span<std::uint8_t> field, bool thumb2) {
    if (field.size() < width(type)) return false;
    auto bytes = field.first(width(type));
    const auto word = read_word(bytes);
    auto bits = static_cast<std::uint32_t>(value);
    if (branch(type) || thumb_branch(type)) {
        const auto range = branch_range(type, thumb2);
        if (value < -range || value >= range || (bits & 1)) return false;
        if (branch(type)) {
            const bool blx = (word >> 28) == 15;
            if (!blx && (bits & 2)) return false;
            bits =
                (word & (blx ? 0xfe000000U : 0xff000000U)) | ((bits >> 2) & 0xffffff) | (blx ? ((bits & 2) << 23) : 0);
        } else if (narrow_jump(type)) {
            const auto mask = type == ThumbJump8 ? 255U : 2047U;
            bits = (word & ~mask) | ((bits >> 1) & mask);
        } else if (type == ThumbJump19) {
            bits = (word & 0xd000fbc0U) | thumb_conditional_bits(bits);
        } else {
            if (type == ThumbCall && !(word & 0x10000000U) && (bits & 2)) return false;
            bits = (word & 0xd000f800U) | thumb_branch_bits(bits);
        }
    } else if (type == ThumbPc12) {
        if (value < -4095 || value > 4095) return false;
        bits = (word & 0xf000ff7fU) | (value < 0 ? 0U : 128U) | ((value < 0 ? 0U - bits : bits) << 16);
    } else if (type >= Movw && type <= ThumbMovtPrel) {
        if (value < -32768 || value > 65535) return false;
        if (type < ThumbMovw)
            bits = insert_half(word, bits);
        else
            bits = (word & 0x8f00fbf0U) | thumb_half_bits(bits);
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

bool is_function(const InputSection& section, const Rel& rel) {
    const auto& symbols = section.file->symbols;
    if (rel.symbol.value >= symbols.size()) return false;
    const auto& ref = symbols[rel.symbol.value];
    const auto type = ref.global ? ref.global->type : ref.type;
    return type == elf::stt_func || type == elf::stt_gnu_ifunc;
}

// Only a call or jump to a function or another input section may clobber IP.
bool may_veneer(const InputSection& section, const Rel& rel) {
    const auto& file = *section.file;
    if (narrow_jump(rel.type) || rel.symbol.value >= file.symbols.size()) return false;
    if (is_function(section, rel)) return true;
    const auto& ref = file.symbols[rel.symbol.value];
    if (ref.global) return ref.global->section != &section;
    return ref.shndx >= file.sections.size() || file.sections[ref.shndx].get() != &section;
}

struct Destination {
    std::uint32_t address;
    bool thumb;

    bool aligned() const { return !(address & (thumb ? 1U : 3U)); }

    std::int32_t displacement(unsigned type, std::uint32_t place) const {
        const bool from_thumb = thumb_branch(type);
        auto pc = place + (from_thumb ? 4 : 8);
        if (from_thumb && !thumb) pc &= ~3U;
        return static_cast<std::int32_t>(address - pc);
    }

    bool direct(unsigned type, std::uint32_t place, bool blx, bool thumb2) const {
        if (thumb_branch(type) != thumb && !(blx && (type == Call || type == ThumbCall))) return false;
        const auto range = branch_range(type, thumb2);
        const auto delta = displacement(type, place);
        return delta >= -range && delta < range;
    }
};

// Only function definitions specify a state. For an untyped label keep
// the input instruction's state change, including an explicit BLX.
Destination destination(const InputSection& section, const Rel& rel, std::uint32_t value) {
    bool thumb = thumb_branch(rel.type);
    if (is_function(section, rel)) {
        thumb = value & 1;
        value &= ~1U;
    } else if (rel.type == Call || rel.type == ThumbCall) {
        const auto word = read_word(std::span(section.data).subspan(rel.offset, 4));
        thumb = rel.type == ThumbCall ? (word & 0x10000000U) != 0 : (word >> 28) == 15;
    }
    const auto bias = thumb_branch(rel.type) ? 4U : 8U;
    return {value + static_cast<std::uint32_t>(addend(section, rel)) + bias, thumb};
}

bool ends_in_thumb(const InputSection& input) {
    const auto& file = *input.file;
    bool thumb = false;
    std::uint64_t last = 0;
    for (const auto& sym : file.symbols) {
        if (sym.shndx >= file.sections.size() || file.sections[sym.shndx].get() != &input || sym.value < last) continue;
        const std::string_view name = sym.name;
        if (name == "$t" || name.starts_with("$t."))
            thumb = true;
        else if (name == "$a" || name.starts_with("$a."))
            thumb = false;
        else
            continue;
        last = sym.value;
    }
    return thumb;
}

struct Stub : linker::ThunkSection {
    struct Veneer {
        InputSection* caller;
        Rel relocation;
        std::size_t offset;
    };
    std::vector<Veneer> veneers;
    std::map<std::tuple<Key, std::int64_t, bool, bool>, std::size_t> indices;
    bool thumb_skip{};
    struct Skip {
        std::size_t start, width, end;
    };
    std::vector<Skip> skips;

    static auto key(const InputSection& section, const Rel& rel, bool target_thumb) {
        return std::tuple{symbol_key(section, rel), addend(section, rel), thumb_branch(rel.type), target_thumb};
    }
    void add(InputSection& caller, const Rel& rel, bool target_thumb) {
        if (!indices.emplace(key(caller, rel, target_thumb), veneers.size()).second) return;
        if (veneers.empty()) thumb_skip = ends_in_thumb(*after);
        veneers.push_back({&caller, rel, 0});
    }
    std::size_t layout(std::uint64_t base, bool thumb2, bool pic, bool micro) {
        if (micro) thumb_skip = true;
        // Start the skip immediately after Thumb code. Zero alignment
        // fill would execute as MOVS and change the flags on fallthrough.
        if (thumb_skip) section->alignment = 2;
        std::size_t size = 0;
        skips.clear();
        for (auto& veneer : veneers) {
            const unsigned bytes = micro ? (pic ? 16 : thumb2 ? 8 : 12) :
                thumb_branch(veneer.relocation.type) ?
                (pic ? 20 : thumb2 ? 8 : 16) : pic ? 16 : 12;
            // A narrow B skips at most 2046 bytes. Chain skips in large groups.
            if (skips.empty() || (thumb_skip && size + bytes - skips.back().start > 2048)) {
                const auto width = (base + size) & 2 ? 2U : 4U;
                skips.push_back({size, width, 0});
                size += width;
            }
            veneer.offset = size;
            size += bytes;
            skips.back().end = size;
        }
        return size;
    }
};

bool indirect_jump(std::span<std::uint8_t> code, std::uint64_t pc, std::uint64_t slot) {
    // IP identifies the slot to a lazy resolver. LDR pc interworks.
    write_word(code.first(4), 0xe59fc004);
    write_word(code.subspan(4, 4), 0xe08fc00c);
    write_word(code.subspan(8, 4), 0xe59cf000);
    write_word(code.subspan(12, 4), static_cast<std::uint32_t>(slot - pc - 12));
    return true;
}

class ArmLinker final : public linker::Target {
public:
    IndirectPlt indirect_plt() const override { return {160, 16, 4, indirect_jump}; }
    bool add_object(const InputFile& file, Diagnostics& diagnostics) override {
        if (file.raw) return true;
        if (file.object.elf64 || file.object.big_endian || (file.flags & 0x00800000)) {
            diagnostics.command_error(file.name() + ": expected a little-endian ARM ELF32 object");
            return false;
        }
        for (const auto& sym : file.symbols) {
            if (!sym.shndx || sym.shndx >= file.sections.size()) continue;
            if (sym.name == "$a" || sym.name.starts_with("$a.") ||
                (sym.type == elf::stt_func && !(sym.value & 1))) arm_code_ = true;
        }
        return true;
    }
    std::uint32_t output_flags() const override { return eabi5 | (partial_ ? 0 : hard_ ? 0x400 : 0x200); }
    std::uint64_t map_address(std::uint64_t address, std::uint8_t type) const override {
        return type == elf::stt_func ? address & ~std::uint64_t{1} : address;
    }
    std::uint32_t relative_relocation() const override { return Relative; }
    std::size_t relative_relocations(std::span<InputSection* const> sections,
                                     const linker::ContextFactory& context) const override {
        std::size_t count = 0;
        for (auto* section : sections) {
            if (!section->alloc() || section->nobits() || section->relocations.empty() ||
                (section->output && section->output->nobits())) continue;
            auto view = context(*section);
            for (const auto& rel : section->relocations)
                if ((rel.type == Abs32 || rel.type == Abs32NoI || rel.type == Target1) &&
                    moves(view->symbol(rel.symbol.value))) ++count;
        }
        for (const auto& [key, slot] : slots_)
            if (!key.second && moves(context(*slot.input)->symbol(slot.index))) ++count;
        return count;
    }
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
            auto guard = stub->skips.begin();
            for (const auto& veneer : stub->veneers) {
                auto offset = veneer.offset;
                const bool thumb = thumb_branch(veneer.relocation.type);
                const bool skip = guard != stub->skips.end() && guard->start < offset;
                if (skip) {
                    result.push_back({stub->thumb_skip ? "$t" : "$a", stub->section, guard->start});
                    ++guard;
                }
                if (!skip || thumb != stub->thumb_skip) result.push_back({thumb ? "$t" : "$a", stub->section, offset});
                if (micro_) {
                    result.push_back({"$d", stub->section, offset + (pic_ ? 12 : thumb2_ ? 4 : 8)});
                    continue;
                }
                if (thumb && (!thumb2_ || pic_)) {
                    offset += 4;
                    result.push_back({"$a", stub->section, offset});
                }
                result.push_back({"$d", stub->section, offset + (pic_ ? 12 : thumb && thumb2_ ? 4 : 8)});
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
        return insert(type, n, bytes, wide_bl());
    }

private:
    static bool moves(const linker::SymbolValue& value) {
        return !value.undefined && !value.absolute && !value.removed;
    }
    static std::uint32_t tp_offset(const RelocationContext& view, const linker::SymbolValue& value,
                                    std::uint64_t offset) {
        // Undefined weak references left to the static linker have no
        // module or TLS block. Leave the optional slot zero as in LLD.
        if (value.undefined) return 0;
        const auto base = view.tls_base();
        if (!base || !value.output || !(value.output->flags & elf::shf_tls)) {
            view.error(offset, "ARM TLS relocation needs a thread-local definition");
            return 0;
        }
        const auto align = std::max<std::uint64_t>(8, view.tls_alignment());
        return static_cast<std::uint32_t>(value.value - (*base & -view.tls_alignment()) + align);
    }
    struct Slot {
        InputSection* input;
        unsigned index;
        std::size_t offset;
    };
    InputSection* got_{};
    std::map<std::pair<Key, bool>, Slot> slots_;
    linker::ThunkGroups<Stub> groups_;
    std::map<const InputSection*, const InputSection*> code_;
    std::map<InputSection*, const InputSection*> unwind_stops_;
    bool micro_{}, arm_code_{}, pic_{};
    bool wide_bl() const { return thumb2_ || micro_; }
    bool hard_{}, partial_{true}, blx_{}, thumb2_{}, hints_{};
};

void ArmLinker::merge_sections(std::span<InputSection* const> sections, Diagnostics& diagnostics) {
    InputSection* output = nullptr;
    Attributes merged;
    std::optional<unsigned> pcs;
    bool application = false, double_precision = false;
    unsigned micro_arch = 0, alignment = 0, preserved = 2;
    bool aligned = false;
    for (auto* section : sections) {
        for (auto* index : section->dependents)
            if (index->type == sht_exidx) code_[index] = section;
        if (section->type != sht_attributes) continue;
        Attributes tags;
        if (!decode_attributes(section->data, tags)) {
            diagnostics.command_error(section->location(0) + ": invalid .ARM.attributes");
            continue;
        }
        const auto arch = tags[6];
        if (tags[7] == 'M' || arch == 11 || arch == 12 || arch == 13) {
            if ((tags[7] && tags[7] != 'M') || arch < 10 || arch > 13 || tags[8] || tags[12])
                diagnostics.command_error(section->location(0) + ": incompatible M-profile attributes");
            micro_ = true;
            // Tag_CPU_arch is not ordered: v6-M and v6S-M follow v7.
            if (arch == 13 || !micro_arch || (micro_arch != 13 && (arch == 10 || micro_arch == 11)))
                micro_arch = arch;
            if (tags[10] && tags[27] != 1) double_precision = true;
            if (tags[24] == 1 || !alignment) alignment = tags[24];
            if (tags.contains(25) || tags[24]) {
                aligned = true;
                preserved = std::min(preserved, tags[25]);
            }
        } else if (arch >= 11 || (tags[7] && tags[7] != 'A')) {
            diagnostics.command_error(section->location(0) + ": incompatible ARM architecture profile");
            continue;
        }
        else if (tags[8] || tags[7] == 'A') application = true;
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
    if (micro_) {
        if (application || arm_code_)
            diagnostics.command_error("cannot link A32 code or application profile with M-profile objects");
        merged[6] = micro_arch;
        merged[7] = 'M';
        if (double_precision) merged.erase(27);
        if (alignment) merged[24] = alignment;
        if (aligned && preserved) merged[25] = preserved;
        else merged.erase(25);
    }
    hard_ = pcs == 1;
    if (pcs) merged[28] = *pcs;
    blx_ = !micro_ && merged[6] >= 3;
    thumb2_ = merged[9] == 2 || merged[6] == 8 || merged[6] == 10;
    hints_ = merged[6] >= 9;
    output->data = encode_attributes(merged);
    output->size = output->data.size();
}

std::vector<std::unique_ptr<InputSection>> ArmLinker::create_sections(std::span<InputSection* const> sections) {
    partial_ = false;
    std::vector<std::unique_ptr<InputSection>> result;
    for (auto* section : sections) {
        if (std::ranges::none_of(section->relocations,
                                 [](auto& rel) { return got_entry(rel.type) || rel.type == BasePrel || rel.type == GotOff; }))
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
                slots_.try_emplace(std::pair{symbol_key(*section, rel), rel.type == TlsIe},
                                   Slot{section, rel.symbol.value, 12 + slots_.size() * 4});
    got_->size = 12 + slots_.size() * 4;
    got_->data.assign(got_->size, 0);
}

bool ArmLinker::add_thunks(std::span<OutputSection* const> outputs, const linker::ContextFactory& context,
                           const linker::Insert& insert_section) {
    // The unwinder uses the last entry at or below the return address.
    // End a covered run before code without tables, or a caller in that
    // code would be unwound using the preceding function's frame.
    bool changed = false;
    if (!code_.empty()) {
        std::map<const InputSection*, InputSection*> last;
        for (auto* out : outputs) for (auto* index : out->sections) {
            auto it = code_.find(index);
            if (it != code_.end() && index->size >= 8) last[it->second] = index;
        }
        const InputSection* covered = nullptr;
        for (auto* out : outputs) for (auto* code : out->sections) {
            if (!(code->flags & elf::shf_execinstr) || !code->alloc() || !code->size) continue;
            if (last.contains(code)) {
                covered = code;
                continue;
            }
            if (!covered) continue;
            auto* index = last.at(covered);
            if (index->data.size() == index->size && !unwind_stops_.contains(index) &&
                read_word(std::span(index->data).last(4)) != 1) {
                unwind_stops_[index] = covered;
                index->size += 8;
                index->data.resize(index->size);
                write_word(std::span(index->data).last(4), 1); // EXIDX_CANTUNWIND
                changed = true;
            }
            covered = nullptr;
        }
    }
    if (!outputs.empty()) {
        for (auto* out : outputs) if (!out->sections.empty()) {
            pic_ = context(*out->sections.front())->position_independent();
            break;
        }
    }
    if (groups_.stubs.empty()) {
        // Leave room for the veneers themselves, including on B<cond>.W.
        unsigned reach = 31U << 20;
        for (auto* output : outputs)
            for (auto* input : output->sections)
                for (const auto& rel : input->relocations)
                    if (thumb_branch(rel.type) && !narrow_jump(rel.type)) {
                        const auto range = static_cast<unsigned>(branch_range(rel.type, wide_bl()));
                        reach = std::min(reach, range - range / 16);
                    }
        groups_.group(outputs, reach);
    }
    for (auto* output : outputs)
        for (auto* section : output->sections) {
            auto* stub = groups_.find(section);
            if (!stub || section->relocations.empty()) continue;
            auto view = context(*section);
            for (const auto& rel : section->relocations) {
                if ((!thumb_branch(rel.type) && !branch(rel.type)) || narrow_jump(rel.type)) continue;
                if (rel.offset > section->data.size() || section->data.size() - rel.offset < 4) continue;
                const auto symbol = view->symbol(rel.symbol.value);
                if (symbol.undefined || symbol.removed) continue;
                const auto dest = destination(*section, rel, static_cast<std::uint32_t>(symbol.value));
                const auto place = static_cast<std::uint32_t>(view->place(rel.offset));
                if (!dest.aligned() || dest.direct(rel.type, place, blx_, wide_bl())) continue;
                if (!may_veneer(*section, rel)) continue;
                stub->add(*section, rel, dest.thumb);
            }
        }
    return groups_.place(context, insert_section, 4,
                         [&](Stub& stub, std::uint64_t base) { return stub.layout(base, thumb2_, pic_, micro_); }) || changed;
}

void ArmLinker::fill_sections(std::span<InputSection* const>, const linker::ContextFactory& context) {
    for (auto [index, code] : unwind_stops_) {
        const auto end = context(*code)->place(code->size);
        const auto p = context(*index)->place(index->size - 8);
        write_word(std::span(index->data).last(8).first(4), (end - p) & 0x7fffffffU);
    }
    for (auto& [id, slot] : slots_) {
        auto sym = context(*slot.input)->symbol(slot.index);
        if (id.second) {
            write_word(std::span(got_->data).subspan(slot.offset, 4), tp_offset(*context(*slot.input), sym, 0));
            continue;
        }
        const auto pointer = static_cast<std::uint32_t>(sym.value);
        write_word(std::span(got_->data).subspan(slot.offset, 4), pointer);
        auto view = context(*got_);
        if (view->position_independent() && moves(sym)) view->relative(slot.offset, pointer, "an ARM GOT entry");
        view->absolute(slot.offset, 4, sym, pointer);
        view->retain(slot.offset, 4, Abs32, sym, pointer);
    }
    for (auto& stub : groups_.stubs) {
        if (!stub->section) continue;
        std::span bytes(stub->section->data);
        for (auto [start, bytes_to_write, end] : stub->skips) {
            const auto length = static_cast<std::uint32_t>(end - start);
            const auto skip = stub->thumb_skip ? 0x46c0e000U | ((length - 4) / 2) : 0xea000000U | ((length - 8) / 4);
            write_word(bytes.subspan(start, bytes_to_write), skip);
        }
        for (const auto& veneer : stub->veneers) {
            auto data = bytes.subspan(veneer.offset);
            const auto& rel = veneer.relocation;
            const auto symbol = context(*veneer.caller)->symbol(rel.symbol.value);
            const auto dest = destination(*veneer.caller, rel, static_cast<std::uint32_t>(symbol.value));
            const auto pointer = dest.address | unsigned(dest.thumb);
            if (micro_ && (pic_ || !thumb2_)) {
                // Save r0 and reserve the slot POP will load into PC.
                // Both sequences preserve flags, argument registers and LR.
                auto view = context(*stub->section);
                const auto literal = veneer.offset + (pic_ ? 12 : 8);
                if (pic_) {
                    write_word(data.first(4), 0x4802b403); // push {r0,r1}; ldr r0,[pc,#8]
                    write_word(data.subspan(4, 4), 0x90014478); // add r0,pc; str r0,[sp,#4]
                    write_word(data.subspan(8, 4), 0xbf00bd01); // pop {r0,pc}; nop
                    write_word(data.subspan(12, 4), static_cast<std::uint32_t>(pointer - view->place(veneer.offset + 8)));
                } else {
                    view->absolute(literal, 4, symbol, pointer);
                    view->retain(literal, 4, Abs32, symbol, pointer);
                    write_word(data.first(4), 0x4801b403); // push {r0,r1}; ldr r0,[pc,#4]
                    write_word(data.subspan(4, 4), 0xbd019001); // str r0,[sp,#4]; pop {r0,pc}
                    write_word(data.subspan(8, 4), pointer);
                }
                continue;
            }
            if (pic_) {
                const auto start = veneer.offset + (thumb_branch(rel.type) ? 4 : 0);
                if (thumb_branch(rel.type)) {
                    write_word(data.first(4), 0x46c04778);
                    data = data.subspan(4);
                }
                const auto place = context(*stub->section)->place(start);
                write_word(data.first(4), 0xe59fc004); // ldr ip, [pc, #4]
                write_word(data.subspan(4, 4), 0xe08fc00c); // add ip, pc, ip
                write_word(data.subspan(8, 4), 0xe12fff1c); // bx ip
                write_word(data.subspan(12, 4), static_cast<std::uint32_t>(pointer - place - 12));
                continue;
            }
            const auto literal = veneer.offset + (thumb_branch(rel.type) ? (thumb2_ ? 4 : 12) : 8);
            auto view = context(*stub->section);
            view->absolute(literal, 4, symbol, pointer);
            view->retain(literal, 4, Abs32, symbol, pointer);
            if (thumb_branch(rel.type)) {
                if (thumb2_) {
                    // LDR.W PC, [PC] loads both address and state.
                    write_word(data.first(4), 0xf000f8df);
                    write_word(data.subspan(4, 4), pointer);
                    continue;
                }
                // BX PC enters the aligned A32 body without changing LR.
                write_word(data.first(4), 0x46c04778);
                data = data.subspan(4);
            }
            write_word(data.first(4), 0xe59fc000);
            write_word(data.subspan(4, 4), 0xe12fff1c);
            write_word(data.subspan(8, 4), pointer);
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
        const auto t = is_function(section, rel) ? (s & 1) : 0;
        const auto sa = symbol.merge ? static_cast<std::uint32_t>(context.merged(*symbol.merge, a)) : (s & ~t) + a;
        const auto relative = (sa | t) - p;
        if (branch(type) || thumb_branch(type)) {
            auto word = read_word(field);
            const bool thumb = thumb_branch(type);
            // GNU ld keeps a zero destination for B<cond>.W and the
            // narrow jumps. Calls and B.W to an undefined weak fall through.
            if (symbol.undefined && (branch(type) || type == ThumbCall || type == ThumbJump24)) {
                const auto condition = (word >> 28) == 15 ? 14 : word >> 28;
                const auto nop = (condition << 28) | (hints_ ? 0x0320f000U : 0x01a00000U);
                write_word(field, thumb ? (thumb2_ ? 0x8000f3af : 0x46c046c0) : nop);
                continue;
            }
            auto dest = destination(section, rel, s);
            if (micro_ && (!thumb || !dest.thumb)) {
                error("M-profile branch cannot enter ARM state");
                continue;
            }
            if (auto* stub = groups_.find(&section);
                stub && !dest.direct(type, p, blx_, wide_bl()) && may_veneer(section, rel)) {
                const auto it = stub->indices.find(Stub::key(section, rel, dest.thumb));
                if (it != stub->indices.end()) {
                    const auto offset = stub->veneers[it->second].offset;
                    dest = {static_cast<std::uint32_t>(context.merged(*stub->section, offset)), thumb};
                }
            }
            if (!dest.aligned() || !dest.direct(type, p, blx_, wide_bl())) {
                error(narrow_jump(type) ? "narrow Thumb branch cannot reach its destination in Thumb state"
                                        : "ARM branch misaligned or out of range of its destination or veneer");
                continue;
            }
            const bool exchange = dest.thumb != thumb;
            const auto delta = dest.displacement(type, p);
            if (type == Call) word = (word & 0xffffff) | (exchange ? 0xfa000000 : 0xeb000000);
            if (type == ThumbCall) word = (word & ~0x10000000U) | (exchange ? 0 : 0x10000000U);
            write_word(field, word);
            if (!insert(type, delta, field, wide_bl())) error("ARM branch displacement out of range");
            continue;
        }
        if (section.alloc() && context.position_independent() && moves(symbol)) {
            if (type == Abs32 || type == Abs32NoI || type == Target1)
                context.relative(rel.offset, type == Abs32NoI ? sa : sa | t, "an ARM pointer");
            if (type == Movw || type == Movt || type == ThumbMovw || type == ThumbMovt ||
                type == Abs8 || type == Abs16) {
                error("absolute ARM relocation is not position independent");
                continue;
            }
        }
        if (type == Abs32 || type == Abs32NoI || type == Target1)
            context.absolute(rel.offset, 4, symbol, type == Abs32NoI ? sa : sa | t);
        if (type == Abs32 || type == Abs32NoI || type == Target1 || type == Rel32 || type == Rel32NoI ||
            type == Target2 || type == Prel31 || type == Abs16 || type == Abs8 || type == Movw || type == Movt ||
            type == ThumbMovw || type == ThumbMovt)
            context.retain(rel.offset, width(type), type, symbol,
                           type == Abs32NoI || type == Rel32NoI ? sa : sa | t);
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
        case ThumbPc12:
            value = static_cast<std::int32_t>(sa - (p & ~3U));
            break;
        case TlsCall: case ThumbTlsCall:
            // A static descriptor resolves to a constant TP offset.
            write_word(field, type == TlsCall ? 0xe1a00000U : 0x46c046c0U);
            continue;
        case TlsGotDesc:
        case TlsLe:
            value = tp_offset(context, symbol, rel.offset) + (type == TlsLe ? a : 0);
            break;
        case TlsLdo:
            value = static_cast<std::uint32_t>(sa - context.tls_base().value_or(0));
            break;
        case GotOff:
            value = static_cast<std::uint32_t>((sa | t) - context.merged(*got_, 0));
            break;
        case BasePrel:
            value = static_cast<std::uint32_t>(context.merged(*got_, 0) + a - p);
            break;
        case GotBrel:
        case TlsIe:
        case GotPrel: {
            const auto it = slots_.find({symbol_key(section, rel), type == TlsIe});
            if (it == slots_.end()) {
                error("missing ARM GOT entry");
                continue;
            }
            value = static_cast<std::uint32_t>(it->second.offset + a +
                                               (type != GotBrel ? context.merged(*got_, 0) - p : 0));
            break;
        }
        default:
            error("unsupported ARM relocation " + std::to_string(type));
            continue;
        }
        if (!insert(type, value, field, thumb2_))
            error(type == ThumbPc12 ? "Thumb literal out of range" : "ARM relocation out of range");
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
            . = SEGMENT_START("text-segment", 0x10000);
            PROVIDE_HIDDEN(__ehdr_start = .);
            . += SIZEOF_HEADERS;
            .rel.plt : {
                PROVIDE_HIDDEN(__rel_iplt_start = .);
                *(.rel.iplt)
                PROVIDE_HIDDEN(__rel_iplt_end = .);
            }
            .init : { KEEP(*(.init)) }
            .plt : { *(.plt .iplt) }
            .text : { *(.text .text.*) }
            .fini : { KEEP(*(.fini)) }
            .rodata : { *(.rodata .rodata.*) }
            .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) }
            .ARM.exidx : {
                PROVIDE_HIDDEN(__exidx_start = .);
                *(.ARM.exidx* .gnu.linkonce.armexidx.*)
                PROVIDE_HIDDEN(__exidx_end = .);
            }
            .eh_frame : { KEEP(*(.eh_frame)) }
            . = ALIGN(0x1000);
            .tdata : { *(.tdata .tdata.*) }
            .tbss : { *(.tbss .tbss.*) *(.tcommon) }
            .preinit_array : {
                PROVIDE_HIDDEN(__preinit_array_start = .);
                KEEP(*(.preinit_array))
                PROVIDE_HIDDEN(__preinit_array_end = .);
            }
            .init_array : {
                PROVIDE_HIDDEN(__init_array_start = .);
                KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array))
                PROVIDE_HIDDEN(__init_array_end = .);
            }
            .fini_array : {
                PROVIDE_HIDDEN(__fini_array_start = .);
                KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*))) KEEP(*(.fini_array))
                PROVIDE_HIDDEN(__fini_array_end = .);
            }
            .got : { *(.got.plt .igot.plt) *(.got) }
            .data : { *(.data .data.*) }
            .bss : { *(.bss .bss.*) *(COMMON) }
            PROVIDE(_end = .);
            .ARM.attributes 0 : { KEEP(*(.ARM.attributes)) }
            /DISCARD/ : { *(.note.GNU-stack) }
        })";
}

} // namespace

std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo&) {
    return std::make_unique<ArmLinker>();
}

} // namespace cross::arm
