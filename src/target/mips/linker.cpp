// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/mips/linker.hpp"

#include "linker/linker.hpp"
#include "target/mips/elf.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>

namespace cross::mips {
namespace {

using linker::InputFile;
using linker::InputSection;
using linker::OutputSection;
namespace elf = assembler::elf;

constexpr std::uint32_t arch_1 = 0x00000000;
constexpr std::uint32_t arch_2 = 0x10000000;
constexpr std::uint32_t arch_3 = 0x20000000;
constexpr std::uint32_t arch_4 = 0x30000000;
constexpr std::uint32_t arch_5 = 0x40000000;
constexpr std::uint32_t arch_32 = 0x50000000;
constexpr std::uint32_t arch_64 = 0x60000000;
constexpr std::uint32_t arch_32r2 = 0x70000000;
constexpr std::uint32_t arch_64r2 = 0x80000000;
constexpr std::uint32_t arch_32r6 = 0x90000000;
constexpr std::uint32_t arch_64r6 = 0xa0000000;

struct ArchEdge {
    std::uint32_t child;
    std::uint32_t parent;
};

// ISA and machine extensions, each listed before what it extends (LLD's
// table, plus Allegrex).
constexpr ArchEdge arch_tree[] = {
    {arch_64r6, arch_32r6},
    {arch_64r2 | 0x008e0000, arch_64r2}, {arch_64r2 | 0x008d0000, arch_64r2},
    {arch_64r2 | 0x008b0000, arch_64r2}, {arch_64r2 | 0x00a20000, arch_64r2},
    {arch_64 | 0x008a0000, arch_64},     {arch_64 | 0x008c0000, arch_64},
    {arch_64r2, arch_64},                {arch_64, arch_5},
    {arch_4 | 0x00980000, arch_4 | 0x00910000}, {arch_4 | 0x00910000, arch_4},
    {arch_4 | 0x00990000, arch_4},       {arch_5, arch_4},
    {arch_3 | 0x00880000, arch_3 | 0x00830000}, {arch_3 | 0x00870000, arch_3 | 0x00830000},
    {arch_3 | 0x00820000, arch_3},       {arch_3 | 0x00830000, arch_3},
    {arch_3 | 0x00850000, arch_3},       {arch_3 | ef_mips_mach_5900, arch_3},
    {arch_3 | 0x00a00000, arch_3},       {arch_3 | 0x00a10000, arch_3},
    {arch_4, arch_3},                    {arch_32r2, arch_32},
    {arch_3, arch_2},                    {arch_32, arch_2},
    {arch_2 | 0x00840000, arch_2},       {arch_1 | 0x00810000, arch_1},
    {arch_2, arch_1},
};

// Whether code for `wanted` runs on `result`.
bool arch_matched(std::uint32_t wanted, std::uint32_t result) {
    if (wanted == result) return true;
    if (wanted == arch_32 && arch_matched(arch_64, result)) return true;
    if (wanted == arch_32r2 && arch_matched(arch_64r2, result)) return true;
    for (const auto& edge : arch_tree) {
        if (result == edge.child) {
            result = edge.parent;
            if (result == wanted) return true;
        }
    }
    return false;
}

std::string arch_name(std::uint32_t flags) {
    static constexpr std::array<const char*, 11> names{
        "mips1", "mips2", "mips3", "mips4", "mips5", "mips32", "mips64",
        "mips32r2", "mips64r2", "mips32r6", "mips64r6"};
    const auto arch = (flags & ef_mips_arch) >> 28U;
    std::string result = arch < names.size() ? names[arch] : "unknown ISA";
    if ((flags & ef_mips_mach) != 0) {
        char buffer[16];
        std::snprintf(buffer, sizeof buffer, "%#x", flags & ef_mips_mach);
        result += std::string(" (machine ") + buffer + ")";
    }
    return result;
}

std::string abi_name(std::uint32_t flags) {
    switch (flags & (ef_mips_abi | ef_mips_abi2)) {
    case 0: return "n64";
    case ef_mips_abi2: return "n32";
    case ef_mips_abi_o32: return "o32";
    case 0x2000: return "o64";
    case ef_mips_abi_eabi32: return "eabi32";
    case 0x4000: return "eabi64";
    default: return "unknown";
    }
}

// Val_GNU_MIPS_ABI_FP_* of .MIPS.abiflags.
enum : std::uint8_t { fp_any = 0, fp_double = 1, fp_xx = 5, fp_64 = 6, fp_64a = 7 };

std::string fp_name(std::uint8_t abi) {
    switch (abi) {
    case 0: return "any";
    case 1: return "-mdouble-float";
    case 2: return "-msingle-float";
    case 3: return "-msoft-float";
    case 4: return "-mgp32 -mfp64 (old)";
    case 5: return "-mfpxx";
    case 6: return "-mgp32 -mfp64";
    case 7: return "-mgp32 -mfp64 -mno-odd-spreg";
    default: return "unknown";
    }
}

// GNU object attributes of the "gnu" vendor for the whole file: each tag's
// integer and string (Tag_compatibility has both, other odd tags a string,
// even tags an integer).
struct Attribute {
    std::uint64_t number{};
    std::string text;
};
using Attributes = std::map<std::uint64_t, Attribute>;
constexpr std::uint64_t tag_file = 1;
constexpr std::uint64_t tag_mips_abi_fp = 4;
constexpr std::uint64_t tag_mips_abi_msa = 8;
constexpr std::uint64_t tag_compatibility = 32;

std::string relocation_name(std::uint32_t type) {
    if (const auto standard = standard_relocation(type); standard != type) {
        const auto name = relocation_name(standard).substr(7);
        const bool m16 = relocation_mode(type) == IsaMode::Mips16;
        if (type == r_mips16_gprel) return "R_MIPS16_GPREL";
        return (m16 ? "R_MIPS16_" : "R_MICROMIPS_") + name;
    }
    switch (type) {
    case r_mips16_26: return "R_MIPS16_26";
    case r_mips16_pc16_s1: return "R_MIPS16_PC16_S1";
    case r_micromips_26_s1: return "R_MICROMIPS_26_S1";
    case r_micromips_pc7_s1: return "R_MICROMIPS_PC7_S1";
    case r_micromips_pc10_s1: return "R_MICROMIPS_PC10_S1";
    case r_micromips_pc16_s1: return "R_MICROMIPS_PC16_S1";
    case r_micromips_pc21_s1: return "R_MICROMIPS_PC21_S1";
    case r_micromips_pc26_s1: return "R_MICROMIPS_PC26_S1";
    case r_micromips_pc23_s2: return "R_MICROMIPS_PC23_S2";
    case r_micromips_pc19_s2: return "R_MICROMIPS_PC19_S2";
    case r_micromips_pc18_s3: return "R_MICROMIPS_PC18_S3";
    case r_micromips_gprel7_s2: return "R_MICROMIPS_GPREL7_S2";
    case r_micromips_scn_disp: return "R_MICROMIPS_SCN_DISP";
    case r_micromips_jalr: return "R_MICROMIPS_JALR";
    case r_micromips_hi0_lo16: return "R_MICROMIPS_HI0_LO16";
    case r_mips_none: return "R_MIPS_NONE";
    case r_mips_16: return "R_MIPS_16";
    case r_mips_32: return "R_MIPS_32";
    case 3: return "R_MIPS_REL32";
    case r_mips_26: return "R_MIPS_26";
    case r_mips_hi16: return "R_MIPS_HI16";
    case r_mips_lo16: return "R_MIPS_LO16";
    case r_mips_gprel16: return "R_MIPS_GPREL16";
    case r_mips_literal: return "R_MIPS_LITERAL";
    case r_mips_got16: return "R_MIPS_GOT16";
    case r_mips_pc16: return "R_MIPS_PC16";
    case r_mips_call16: return "R_MIPS_CALL16";
    case r_mips_gprel32: return "R_MIPS_GPREL32";
    case r_mips_64: return "R_MIPS_64";
    case r_mips_got_disp: return "R_MIPS_GOT_DISP";
    case r_mips_got_page: return "R_MIPS_GOT_PAGE";
    case r_mips_got_ofst: return "R_MIPS_GOT_OFST";
    case r_mips_got_hi16: return "R_MIPS_GOT_HI16";
    case r_mips_got_lo16: return "R_MIPS_GOT_LO16";
    case r_mips_sub: return "R_MIPS_SUB";
    case r_mips_higher: return "R_MIPS_HIGHER";
    case r_mips_highest: return "R_MIPS_HIGHEST";
    case r_mips_call_hi16: return "R_MIPS_CALL_HI16";
    case r_mips_call_lo16: return "R_MIPS_CALL_LO16";
    case r_mips_jalr: return "R_MIPS_JALR";
    case r_mips_tls_dtpmod32: return "R_MIPS_TLS_DTPMOD32";
    case r_mips_tls_dtprel32: return "R_MIPS_TLS_DTPREL32";
    case r_mips_tls_dtpmod64: return "R_MIPS_TLS_DTPMOD64";
    case r_mips_tls_dtprel64: return "R_MIPS_TLS_DTPREL64";
    case r_mips_tls_gd: return "R_MIPS_TLS_GD";
    case r_mips_tls_ldm: return "R_MIPS_TLS_LDM";
    case r_mips_tls_dtprel_hi16: return "R_MIPS_TLS_DTPREL_HI16";
    case r_mips_tls_dtprel_lo16: return "R_MIPS_TLS_DTPREL_LO16";
    case r_mips_tls_gottprel: return "R_MIPS_TLS_GOTTPREL";
    case r_mips_tls_tprel32: return "R_MIPS_TLS_TPREL32";
    case r_mips_tls_tprel64: return "R_MIPS_TLS_TPREL64";
    case r_mips_tls_tprel_hi16: return "R_MIPS_TLS_TPREL_HI16";
    case r_mips_tls_tprel_lo16: return "R_MIPS_TLS_TPREL_LO16";
    case r_mips_pc21_s2: return "R_MIPS_PC21_S2";
    case r_mips_pc26_s2: return "R_MIPS_PC26_S2";
    case r_mips_pc18_s3: return "R_MIPS_PC18_S3";
    case r_mips_pc19_s2: return "R_MIPS_PC19_S2";
    case r_mips_pchi16: return "R_MIPS_PCHI16";
    case r_mips_pclo16: return "R_MIPS_PCLO16";
    case r_mips_rsp_lo7: return "R_MIPS_RSP_LO7";
    case r_mips_pc32: return "R_MIPS_PC32";
    default: return "relocation type " + std::to_string(type);
    }
}

std::string hex(std::uint64_t value) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%#llx", static_cast<unsigned long long>(value));
    return buffer;
}

std::int64_t sign_extend(std::uint64_t value, unsigned bits) {
    const auto shift = 64U - bits;
    return static_cast<std::int64_t>(value << shift) >> shift;
}

struct ScaledPcField {
    unsigned bits;
    unsigned shift;
    std::uint32_t mask() const { return (1U << bits) - 1; }
    std::int64_t limit() const { return std::int64_t{1} << (bits + shift - 1); }
};

std::optional<ScaledPcField> scaled_pc_field(std::uint32_t type) {
    switch (type) {
    case r_mips_pc21_s2: return ScaledPcField{21, 2};
    case r_mips_pc26_s2: return ScaledPcField{26, 2};
    case r_mips_pc18_s3: return ScaledPcField{18, 3};
    case r_mips_pc19_s2: return ScaledPcField{19, 2};
    case r_mips16_pc16_s1: case r_micromips_pc16_s1: return ScaledPcField{16, 1};
    case r_micromips_pc7_s1: return ScaledPcField{7, 1};
    case r_micromips_pc10_s1: return ScaledPcField{10, 1};
    case r_micromips_pc21_s1: return ScaledPcField{21, 1};
    case r_micromips_pc26_s1: return ScaledPcField{26, 1};
    case r_micromips_pc23_s2: return ScaledPcField{23, 2};
    case r_micromips_pc19_s2: return ScaledPcField{19, 2};
    case r_micromips_pc18_s3: return ScaledPcField{18, 3};
    default: return std::nullopt;
    }
}

unsigned field_size(std::uint32_t type) {
    switch (standard_relocation(type)) {
    case r_mips_16: case r_micromips_pc7_s1: case r_micromips_pc10_s1:
    case r_micromips_gprel7_s2: return 2;
    case r_mips16_26: case r_micromips_26_s1:
    case r_mips16_pc16_s1: case r_micromips_pc16_s1:
    case r_micromips_pc21_s1: case r_micromips_pc26_s1:
    case r_micromips_pc23_s2: case r_micromips_pc19_s2: case r_micromips_pc18_s3:
    case r_micromips_hi0_lo16: return 4;
    case r_mips_64: case r_mips_tls_dtprel64: case r_mips_tls_tprel64: return 8;
    case r_mips_pc21_s2: case r_mips_pc26_s2: case r_mips_pc18_s3: case r_mips_pc19_s2:
    case r_mips_pchi16: case r_mips_pclo16: case r_mips_rsp_lo7:
    case r_mips_32: case r_mips_26: case r_mips_hi16: case r_mips_lo16: case r_mips_gprel16:
    case r_mips_literal: case r_mips_pc16: case r_mips_gprel32: case r_mips_higher:
    case r_mips_highest: case r_mips_pc32: case r_mips_got16: case r_mips_call16:
    case r_mips_got_disp: case r_mips_got_page: case r_mips_got_ofst: case r_mips_got_hi16:
    case r_mips_got_lo16: case r_mips_call_hi16: case r_mips_call_lo16: case r_mips_jalr:
    case r_mips_tls_dtprel32: case r_mips_tls_gd: case r_mips_tls_ldm:
    case r_mips_tls_dtprel_hi16: case r_mips_tls_dtprel_lo16: case r_mips_tls_gottprel:
    case r_mips_tls_tprel32: case r_mips_tls_tprel_hi16: case r_mips_tls_tprel_lo16:
        return 4;
    default:
        return 0;
    }
}

// The relocations whose value is the offset of a GOT entry from gp (or,
// for R_MIPS_GOT_OFST, an offset in a GOT page), which make the link create
// a GOT.
bool got_relocation(std::uint32_t type) {
    switch (standard_relocation(type)) {
    case r_mips_got16: case r_mips_call16: case r_mips_got_disp: case r_mips_got_page:
    case r_mips_got_ofst: case r_mips_got_hi16: case r_mips_got_lo16: case r_mips_call_hi16:
    case r_mips_call_lo16: case r_mips_tls_gd: case r_mips_tls_ldm: case r_mips_tls_gottprel:
        return true;
    default:
        return false;
    }
}

// The local GOT entries of R_MIPS_GOT_HI16-style pairs, which GNU ld takes
// from the top of the local entries.
bool high_got_relocation(std::uint32_t type) {
    type = standard_relocation(type);
    return type == r_mips_got_hi16 || type == r_mips_got_lo16 || type == r_mips_call_hi16 ||
           type == r_mips_call_lo16;
}

// A 64 KiB GOT page entry: the address rounded for the sign of its low
// half, which the low part's offset completes.
std::uint64_t got_page(std::uint64_t value) {
    return (value + 0x8000U) & ~std::uint64_t{0xffff};
}

// The entry identity used before layout. GNU ld scans this table's buckets
// to assign TLS offsets, including collisions with ordinary GOT symbols.
struct GotSymbol {
    std::uint32_t tls{};
    std::string_view global;
    std::uint32_t file{};
    std::uint32_t index{};
    std::uint64_t addend{};
    auto operator<=>(const GotSymbol&) const = default;

    std::uint32_t hash() const {
        if (tls == r_mips_tls_ldm) return 1U << 18;
        if (file) return index + file + static_cast<std::uint32_t>(addend + (addend >> 32));
        // BFD's symbol-name hash, minus one for the global symbol index.
        std::uint64_t value = 0;
        const auto mix = [&](unsigned c) {
            value += c + (c << 17);
            value ^= value >> 2;
        };
        for (char c : global) mix(static_cast<unsigned char>(c));
        mix(static_cast<unsigned>(global.size()));
        return static_cast<std::uint32_t>(value - 1);
    }
};

GotSymbol got_symbol(const InputFile& file, const assembler::Relocation& relocation,
                     std::uint32_t tls = 0) {
    if (tls == r_mips_tls_ldm) return {tls, {}};
    const auto index = relocation.symbol.value;
    if (const auto* global = file.symbols[index].global) return {tls, global->name};
    return {tls, {}, file.input_id, index, static_cast<std::uint64_t>(relocation.addend)};
}

class GotSymbols {
public:
    void insert(const GotSymbol& symbol) {
        // libiberty grows its table before lookup, even on a repeated use.
        if (count_ * 4 >= slots.size() * 3) {
            static constexpr std::uint32_t sizes[] = {
                7, 13, 31, 61, 127, 251, 509, 1021, 2039, 4093, 8191, 16381,
                32749, 65521, 131071, 262139, 524287, 1048573, 2097143, 4194301,
                8388593, 16777213, 33554393, 67108859, 134217689, 268435399,
                536870909, 1073741789, 2147483647, 4294967291U};
            auto old = std::move(slots);
            slots.resize(*std::ranges::lower_bound(sizes, count_ * 2));
            count_ = 0;
            for (const auto& entry : old) if (entry) place(*entry);
        }
        place(symbol);
    }

    std::vector<std::optional<GotSymbol>> slots{7};

private:
    std::size_t count_{};
    void place(const GotSymbol& symbol) {
        const auto hash = symbol.hash();
        auto at = hash % slots.size();
        const auto step = 1 + hash % (slots.size() - 2);
        while (slots[at]) {
            if (*slots[at] == symbol) return;
            at = (at + step) % slots.size();
        }
        slots[at] = symbol;
        ++count_;
    }
};

class MipsLinker final : public linker::Target {
public:
    explicit MipsLinker(const assembler::ObjectInfo& output) : output_(output) {}

    bool add_object(const InputFile& file, Diagnostics& diagnostics) override {
        if (file.raw) return true;
        bool ok = merge_attributes(file, diagnostics);
        const auto flags = file.flags;
        if (!first_) {
            first_ = file.name();
            flags_ = flags & ~(ef_mips_pic | ef_mips_cpic | ef_mips_arch | ef_mips_mach);
            pic_ = flags & (ef_mips_pic | ef_mips_cpic);
            arch_ = flags & (ef_mips_arch | ef_mips_mach);
            return ok;
        }
        const auto abi = flags & (ef_mips_abi | ef_mips_abi2);
        const auto merged_abi = flags_ & (ef_mips_abi | ef_mips_abi2);
        if (abi != merged_abi) {
            diagnostics.command_error(file.name() + ": ABI '" + abi_name(abi) +
                                      "' is incompatible with ABI '" + abi_name(merged_abi) +
                                      "' of " + *first_);
            ok = false;
        }
        if ((flags & ef_mips_nan2008) != (flags_ & ef_mips_nan2008)) {
            diagnostics.command_error(file.name() + ": -mnan=" +
                                      ((flags & ef_mips_nan2008) ? "2008" : "legacy") +
                                      " is incompatible with " + *first_);
            ok = false;
        }
        if ((flags & ef_mips_fp64) != (flags_ & ef_mips_fp64)) {
            diagnostics.command_error(file.name() + ": -mfp" +
                                      ((flags & ef_mips_fp64) ? "64" : "32") +
                                      " is incompatible with " + *first_);
            ok = false;
        }
        const auto pic = flags & (ef_mips_pic | ef_mips_cpic);
        if ((pic != 0) != (pic_ != 0)) {
            diagnostics.warning({}, file.name() + ": linking " + (pic ? "abicalls" : "non-abicalls") +
                                        " code with " + (pic ? "non-abicalls" : "abicalls") +
                                        " code of " + *first_);
        }
        pic_ &= pic;
        const auto arch = flags & (ef_mips_arch | ef_mips_mach);
        if (!arch_matched(arch, arch_)) {
            if (!arch_matched(arch_, arch)) {
                diagnostics.command_error(file.name() + ": ISA " + arch_name(arch) +
                                          " is incompatible with " + arch_name(arch_) + " of " +
                                          *first_);
                ok = false;
            } else {
                arch_ = arch;
            }
        }
        const auto compressed = ef_mips_mips16 | ef_mips_micromips;
        if (((flags_ | flags) & compressed) == compressed) {
            diagnostics.command_error(file.name() + ": cannot link MIPS16e and microMIPS objects together");
            ok = false;
        }
        flags_ |= flags & (ef_mips_noreorder | ef_mips_32bitmode | ef_mips_ase);
        return ok;
    }

    [[nodiscard]] std::uint8_t definition_other(std::uint8_t visibility,
                                                 std::uint8_t other) const override {
        const auto mode = symbol_mode(other);
        return visibility | (mode == IsaMode::Mips16 ? sto_mips16
                           : mode == IsaMode::MicroMips ? sto_micromips : 0U);
    }

    [[nodiscard]] std::uint64_t entry_address(std::uint64_t address, std::uint8_t other) const override {
        return address | (symbol_mode(other) != IsaMode::Standard ? 1U : 0U);
    }

    [[nodiscard]] std::uint32_t output_flags() const override {
        if (!first_) return output_.elf64 ? 0 : ef_mips_abi_o32;
        std::uint32_t pic = pic_;
        if (pic & ef_mips_pic) pic |= ef_mips_cpic;
        return flags_ | pic | arch_;
    }

    [[nodiscard]] std::uint32_t absolute_relocation() const override {
        return output_.elf64 ? r_mips_64 : r_mips_32;
    }

    bool uses_rela(bool wide) const override { return wide || (flags_ & ef_mips_abi2); }

    // n32 and n64 objects carry explicit addends, but the loader reads REL. Its
    // second operation stores the result of REL32 in a full pointer.
    bool dynamic_uses_rela(bool) const override { return false; }
    std::uint32_t relative_relocation() const override {
        return r_mips_rel32 | (output_.elf64 ? r_mips_64 << 8 : 0);
    }
    std::uint64_t relocation_info(std::uint32_t symbol, std::uint32_t type, bool wide) const override {
        if (!wide || output_.big_endian) return Target::relocation_info(symbol, type, wide);
        // Symbol index, special symbol, type3, type2, type1 in file order.
        return symbol | (std::uint64_t{type & 255} << 56) |
               (std::uint64_t{(type >> 8) & 255} << 48) | (std::uint64_t{(type >> 16) & 255} << 40);
    }
    std::size_t local_got_entries() const override { return got_.local; }
    static bool relative(const linker::SymbolValue& symbol) {
        return !symbol.undefined && !symbol.absolute && !symbol.removed;
    }
    std::size_t relative_relocations(std::span<InputSection* const> sections,
                                     const linker::ContextFactory& context) const override {
        std::size_t count = 0;
        std::set<std::pair<const Got*, GotKey>> copies;
        for (auto* input : sections) {
            if (!input->alloc() || input->nobits() || input->relocations.empty() ||
                (input->output && input->output->nobits())) continue;
            const auto view = context(*input);
            const auto& got = table(*input);
            for (std::size_t i = 0; i < input->relocations.size(); ++i) {
                const auto& r = input->relocations[i];
                if (r.type == absolute_relocation() && relative(view->symbol(r.symbol.value))) ++count;
                if (&got == &got_ || !got_relocation(r.type)) continue;
                const auto symbol = view->symbol(r.symbol.value);
                if (!relative(symbol)) continue;
                const auto a = input->rela ? r.addend : rel_addend(*input, i, symbol.section, symbol.local).value;
                if (auto key = got_key(*view, r, symbol, a); key && !key->type) copies.emplace(&got, *key);
            }
        }
        return count + copies.size();
    }

    [[nodiscard]] std::uint64_t page_size() const override {
        return output_.elf64 ? 0x10000 : 0x1000;
    }

    std::uint32_t common_index(const linker::FileSymbol& symbol, const linker::OutputFormat& format,
                               unsigned limit) const override {
        // The IRIX n64 ABI keeps ordinary commons even when small.
        if ((!output_.elf64 || format.traditional) && symbol.size <= limit &&
            symbol.type != elf::stt_tls && symbol.name != "__gnu_lto_slim") return shn_mips_scommon;
        return symbol.shndx;
    }

    [[nodiscard]] std::string_view common_section(std::uint32_t shndx) const override {
        if (shndx == shn_mips_scommon) return ".scommon";
        if (shndx == shn_mips_acommon) return "COMMON";
        return {};
    }

    [[nodiscard]] bool undefined_index(std::uint32_t shndx) const override {
        return shndx == shn_mips_sundefined;
    }

    void prune(InputSection& section,
               const std::function<bool(std::uint32_t)>& foreign) const override {
        // A 32-byte procedure descriptor whose first word refers to a
        // function the file does not contribute goes, as in GNU ld.
        constexpr std::uint64_t record = 32;
        if (section.name != ".pdr" || section.size % record != 0) return;
        std::vector<std::uint8_t> data;
        std::vector<assembler::Relocation> relocations;
        std::uint64_t removed = 0;
        for (std::uint64_t at = 0; at < section.size; at += record) {
            const auto first = std::find_if(section.relocations.begin(), section.relocations.end(),
                                            [&](const auto& entry) { return entry.offset == at; });
            if (first != section.relocations.end() && foreign(first->symbol.value)) {
                removed += record;
                continue;
            }
            data.insert(data.end(), section.data.begin() + static_cast<std::ptrdiff_t>(at),
                        section.data.begin() + static_cast<std::ptrdiff_t>(at + record));
            for (auto entry : section.relocations) {
                if (entry.offset < at || entry.offset >= at + record) continue;
                entry.offset -= removed;
                relocations.push_back(entry);
            }
        }
        if (removed == 0) return;
        section.data = std::move(data);
        section.size = section.data.size();
        section.relocations = std::move(relocations);
    }

    void merge_sections(std::span<InputSection* const> sections, Diagnostics& diagnostics) override {
        std::array<std::uint32_t, 5> masks{};
        std::array<std::uint8_t, 24> abiflags{};
        bool have_abiflags = false;
        for (auto* section : sections) {
            const auto& data = section->data;
            const auto fail = [&](std::string_view message) {
                diagnostics.command_error(section->file->name() + ": " + std::string(message) +
                                          " in " + section->name);
            };
            if (section->type == sht_mips_reginfo) {
                if (data.size() != 24) {
                    fail("invalid register information");
                    continue;
                }
                section->file->gp0 = sign_extend(read(data, 20, 4), 32);
                // GNU ld links only the first .reginfo (a link-once section),
                // so its masks are the output's.
                if (!reginfo_) {
                    reginfo_ = section;
                    for (unsigned index = 0; index < 5; ++index) {
                        reginfo_masks_[index] = static_cast<std::uint32_t>(read(data, 4 * index, 4));
                    }
                } else {
                    section->discarded = true;
                    section->combined = reginfo_;
                }
            } else if (section->type == sht_mips_options) {
                for (std::size_t at = 0; at + 8 <= data.size();) {
                    const auto size = data[at + 1];
                    if (size < 8 || at + size > data.size()) {
                        fail("invalid option descriptor");
                        break;
                    }
                    if (data[at] == odk_reginfo) {
                        // Elf64_RegInfo has a pad word after the GPR mask.
                        const std::size_t cpr = output_.elf64 ? 16 : 12;
                        masks[0] |= static_cast<std::uint32_t>(read(data, at + 8, 4));
                        for (unsigned index = 0; index < 4 && at + cpr + 4 * index + 4 <= at + size; ++index) {
                            masks[1 + index] |= static_cast<std::uint32_t>(read(data, at + cpr + 4 * index, 4));
                        }
                        if (output_.elf64 && size >= 40) {
                            section->file->gp0 = static_cast<std::int64_t>(read(data, at + 32, 8));
                        } else if (!output_.elf64 && size >= 32) {
                            section->file->gp0 = sign_extend(read(data, at + 28, 4), 32);
                        }
                    }
                    at += size;
                }
                if (!options_) {
                    options_ = section;
                } else {
                    section->discarded = true;
                    section->combined = options_;
                }
            } else if (section->type == sht_mips_abiflags) {
                if (data.size() < 24 || read(data, 0, 2) != 0) {
                    fail("invalid or unknown ABI flags");
                    continue;
                }
                if (!have_abiflags) {
                    std::copy(data.begin(), data.begin() + 24, abiflags.begin());
                    have_abiflags = true;
                    abiflags_ = section;
                    continue;
                }
                section->discarded = true;
                section->combined = abiflags_;
                for (const std::size_t at : {2U, 3U, 4U, 5U, 6U}) {
                    abiflags[at] = std::max(abiflags[at], data[at]);
                }
                if (read(data, 8, 4) > read(abiflags, 8, 4)) write_bytes(abiflags, 8, read(data, 8, 4), 4);
                for (const std::size_t at : {12U, 16U, 20U}) {
                    write_bytes(abiflags, at, read(abiflags, at, 4) | read(data, at, 4), 4);
                }
            } else if (section->type == elf::sht_gnu_attributes) {
                if (!gnu_attributes_) {
                    gnu_attributes_ = section;
                } else {
                    section->discarded = true;
                    section->combined = gnu_attributes_;
                }
            }
        }
        // The floating-point ABI is the objects' merged attribute (GNU ld).
        if (attributes_initialized_) {
            const auto fp = attributes_.find(tag_mips_abi_fp);
            abiflags[7] = static_cast<std::uint8_t>(fp == attributes_.end() ? 0 : fp->second.number);
        }
        if (gnu_attributes_) {
            gnu_attributes_->data = serialize_attributes();
            gnu_attributes_->size = gnu_attributes_->data.size();
        }
        if (reginfo_) {
            auto& data = reginfo_->data;
            data.assign(24, 0);
            for (unsigned index = 0; index < 5; ++index) write_bytes(data, 4 * index, reginfo_masks_[index], 4);
        }
        if (options_) {
            auto& data = options_->data;
            const std::size_t size = output_.elf64 ? 40 : 32;
            data.assign(size, 0);
            data[0] = odk_reginfo;
            data[1] = static_cast<std::uint8_t>(size);
            const std::size_t cpr = output_.elf64 ? 16 : 12;
            write_bytes(data, 8, masks[0], 4);
            for (unsigned index = 0; index < 4; ++index) write_bytes(data, cpr + 4 * index, masks[1 + index], 4);
            options_->size = size;
        }
        if (abiflags_) {
            abiflags_->data.assign(abiflags.begin(), abiflags.end());
            abiflags_->size = 24;
        }
    }

    void finish_sections(std::optional<std::uint64_t> gp) override {
        const auto value = gp.value_or(0);
        if (reginfo_) write_bytes(reginfo_->data, 20, value, 4);
        if (options_) {
            if (output_.elf64) {
                write_bytes(options_->data, 32, value, 8);
            } else {
                write_bytes(options_->data, 28, value, 4);
            }
        }
    }

    [[nodiscard]] std::vector<std::pair<std::uint32_t, OutputSection*>> extra_segments(
        std::span<OutputSection* const> sections) const override {
        // GNU ld's order: ABI flags, then register information.
        std::vector<std::pair<std::uint32_t, OutputSection*>> result;
        for (const auto type : {sht_mips_abiflags, sht_mips_reginfo}) {
            for (auto* section : sections) {
                if (section->type == type) {
                    result.emplace_back(type == sht_mips_abiflags ? pt_mips_abiflags : pt_mips_reginfo,
                                        section);
                    break;
                }
            }
        }
        return result;
    }

    void relocate(const linker::RelocationContext& context,
                  std::span<std::uint8_t> bytes) const override;

    std::vector<std::unique_ptr<InputSection>> create_sections(
        std::span<InputSection* const> sections) override {
        for (auto* section : sections) {
            for (const auto& relocation : section->relocations) {
                if (!got_relocation(relocation.type & 0xffU)) continue;
                // GNU ld's .got, in the first file that needs it.
                auto got = std::make_unique<InputSection>();
                got->file = section->file;
                got->name = ".got";
                got->flags = elf::shf_alloc | elf::shf_write | shf_mips_gprel;
                got->alignment = 16;
                got->entry_size = got_entry();
                got_ = {};
                got_.section = got.get();
                std::vector<std::unique_ptr<InputSection>> result;
                result.push_back(std::move(got));
                return result;
            }
        }
        return {};
    }

    [[nodiscard]] std::vector<CreatedSymbol> created_symbols() const override {
        if (!got_.section) return {};
        return {{"_GLOBAL_OFFSET_TABLE_", got_.section}};
    }

    void size_sections(std::span<InputSection* const> sections) override;
    void size_runtime_sections(std::span<InputSection* const> sections, InputSection& globals,
                               InputSection& tls, std::span<linker::RuntimeFixup> fixups,
                               std::vector<linker::RuntimeRelocation>& relocations) override;
    // GNU ld's use of the R_MIPS_JALR hint: `jalr $t9` becomes `bal` and
    // `jr $t9` becomes `b` when the callee is defined within reach.
    void relax_call(const linker::RelocationContext& context,
                    const assembler::Relocation& relocation,
                    std::span<std::uint8_t> bytes) const {
        const auto symbol = context.symbol(relocation.symbol.value);
        const auto offset = relocation.offset;
        if (symbol.undefined || symbol.removed || offset > bytes.size() || bytes.size() - offset < 4) {
            return;
        }
        if (context.position_independent() && (!symbol.local || symbol.absolute)) return;
        const auto target = mask(address(context, symbol, context.section().rela ? relocation.addend : 0));
        if ((target & 3U) != 0) return;
        const auto from = mask(context.place(offset) + 4);
        const auto distance = output_.elf64 ? static_cast<std::int64_t>(target - from)
                                            : sign_extend(mask(target - from), 32);
        if (distance < -0x20000 || distance > 0x1ffff) return;
        const auto word = static_cast<std::uint32_t>(read(bytes, offset, 4));
        const auto field = static_cast<std::uint32_t>(static_cast<std::uint64_t>(distance) >> 2U) & 0xffffU;
        if (word == 0x0320f809U) {
            write_bytes(bytes, offset, 0x04110000U | field, 4);
        } else if ((word & ~1U) == 0x03200008U) {
            write_bytes(bytes, offset, 0x10000000U | field, 4);
        }
    }
    void fill_sections(
        std::span<InputSection* const> sections,
        const std::function<std::unique_ptr<linker::RelocationContext>(const InputSection&)>& context)
        override;

    [[nodiscard]] bool implicit_symbol(std::string_view name) const override {
        // GNU ld resolves _gp_disp, the distance from an o32 .cpload to gp,
        // and __gnu_local_gp, gp itself, without definitions.
        return name == "__gnu_local_gp" || (name == "_gp_disp" && !output_.elf64);
    }

    [[nodiscard]] bool sections_end_locals(const linker::OutputFormat& format) const override {
        // IRIX 5 compatible ELF32 counts only section symbols as local.
        return !format.traditional && !output_.elf64;
    }

    void finish_output_section(std::string_view name, const linker::OutputFormat& format, std::uint32_t& type,
                               std::uint64_t& flags, std::uint64_t& entry_size) const override {
        // GNU ld's MIPS output section conventions by name; the IRIX-
        // compatible formats (all but the traditional ones) differ.
        const bool irix = !format.traditional;
        if (name == ".reginfo") {
            type = sht_mips_reginfo;
            entry_size = irix ? 1 : 24;
        } else if (name == ".mdebug") {
            type = sht_mips_debug;
            entry_size = 1;
        } else if (name == ".got" || name == ".srdata" || name == ".sdata" || name == ".sbss" ||
                   name == ".lit4" || name == ".lit8") {
            flags |= shf_mips_gprel;
        } else if (name == ".MIPS.options" || name == ".options") {
            type = sht_mips_options;
            entry_size = 1;
            flags |= shf_mips_nostrip;
        } else if (name.starts_with(".MIPS.abiflags")) {
            type = sht_mips_abiflags;
            entry_size = 24;
        } else if (name.starts_with(".debug_") || name.starts_with(".gnu.debuglto_.debug_") ||
                   name.starts_with(".zdebug_") || name.starts_with(".gnu.debuglto_.zdebug_")) {
            type = sht_mips_dwarf;
            if (irix && name.starts_with(".debug_frame")) flags |= shf_mips_nostrip;
        }
    }

    // Adapted from the default linker script of GNU ld:
    // Copyright (C) 2014-2026 Free Software Foundation, Inc.
    // Copying and distribution of this script, with or without modification,
    // are permitted in any medium without royalty provided the copyright
    // notice and this notice are preserved.
    [[nodiscard]] std::string default_script(linker::OutputKind kind) const override {
        if (kind == linker::OutputKind::Relocatable) {
            // GNU ld's relocatable layout for the MIPS emulations.
            return "SECTIONS\n{\n"
                   "  .MIPS.abiflags : { *(.MIPS.abiflags) }\n"
                   "  .reginfo : { *(.reginfo) }\n"
                   "  .init : { *(.init) }\n"
                   "  .text : { *(.text .stub) *(.gnu.warning) }\n"
                   "  .fini : { *(.fini) }\n"
                   "  .rodata : { *(.rodata) }\n"
                   "  .rodata1 : { *(.rodata1) }\n"
                   "  .sdata2 : { *(.sdata2) }\n"
                   "  .sbss2 : { *(.sbss2) }\n"
                   "  .eh_frame_hdr : { *(.eh_frame_hdr) }\n"
                   "  .eh_frame : { *(.eh_frame) }\n"
                   "  .gcc_except_table : { *(.gcc_except_table) }\n"
                   "  .tdata : { *(.tdata) }\n"
                   "  .tbss : { *(.tbss) }\n"
                   "  .jcr : { *(.jcr) }\n"
                   "  .data : { *(.data) }\n"
                   "  .data1 : { *(.data1) }\n"
                   "  .got.plt : { *(.got.plt) }\n"
                   "  .got : { *(.got) }\n"
                   "  .sdata : { *(.sdata) }\n"
                   "  .lit8 : { *(.lit8) }\n"
                   "  .lit4 : { *(.lit4) }\n"
                   "  .sbss : { *(.sbss) }\n"
                   "  .bss : { *(.bss) }\n"
                   "  .stab : { *(.stab) }\n"
                   "  .stabstr : { *(.stabstr) }\n"
                   "  .comment : { *(.comment) }\n"
                   "  .debug : { *(.debug) }\n"
                   "  .line : { *(.line) }\n"
                   "  .debug_srcinfo : { *(.debug_srcinfo) }\n"
                   "  .debug_sfnames : { *(.debug_sfnames) }\n"
                   "  .debug_aranges : { *(.debug_aranges) }\n"
                   "  .debug_pubnames : { *(.debug_pubnames) }\n"
                   "  .debug_info : { *(.debug_info) }\n"
                   "  .debug_abbrev : { *(.debug_abbrev) }\n"
                   "  .debug_line : { *(.debug_line) }\n"
                   "  .debug_frame : { *(.debug_frame) }\n"
                   "  .debug_str : { *(.debug_str) }\n"
                   "  .debug_loc : { *(.debug_loc) }\n"
                   "  .debug_macinfo : { *(.debug_macinfo) }\n"
                   "  .debug_pubtypes : { *(.debug_pubtypes) }\n"
                   "  .debug_ranges : { *(.debug_ranges) }\n"
                   "  .debug_addr : { *(.debug_addr) }\n"
                   "  .debug_line_str : { *(.debug_line_str) }\n"
                   "  .debug_loclists : { *(.debug_loclists) }\n"
                   "  .debug_macro : { *(.debug_macro) }\n"
                   "  .debug_names : { *(.debug_names) }\n"
                   "  .debug_rnglists : { *(.debug_rnglists) }\n"
                   "  .debug_str_offsets : { *(.debug_str_offsets) }\n"
                   "  .debug_sup : { *(.debug_sup) }\n"
                   "  .gnu.attributes : { *(.gnu.attributes) }\n"
                   "  .gptab.sdata : { *(.gptab.sdata) }\n"
                   "  .gptab.sbss : { *(.gptab.sbss) }\n"
                   "  .mdebug.abi32 : { *(.mdebug.abi32) }\n"
                   "  .mdebug.abiN32 : { *(.mdebug.abiN32) }\n"
                   "  .mdebug.abi64 : { *(.mdebug.abi64) }\n"
                   "  .mdebug.abiO64 : { *(.mdebug.abiO64) }\n"
                   "  .mdebug.eabi32 : { *(.mdebug.eabi32) }\n"
                   "  .mdebug.eabi64 : { *(.mdebug.eabi64) }\n"
                   "  .gcc_compiled_long32 : { *(.gcc_compiled_long32) }\n"
                   "  .gcc_compiled_long64 : { *(.gcc_compiled_long64) }\n"
                   "}\n";
        }
        // A subset of GNU ld's script for the emulation: ABI sections first,
        // data placed by DATA_SEGMENT_ALIGN, and _gp 32 KiB into the small
        // data.
        return std::string("SECTIONS\n{\n  . = ") + (output_.elf64 ? "0x120000000" : "0x400000") +
               ";\n"
               "  .MIPS.abiflags : { *(.MIPS.abiflags) }\n"
               "  .reginfo : { *(.reginfo) }\n"
               "  .MIPS.options : { *(.MIPS.options) }\n"
               "  .text : { _ftext = .; *(.text .stub .text.*) }\n"
               "  PROVIDE (__etext = .);\n"
               "  PROVIDE (_etext = .);\n"
               "  PROVIDE (etext = .);\n"
               "  .rodata : { *(.rodata .rodata.*) }\n"
               "  .eh_frame_hdr : { *(.eh_frame_hdr) }\n"
               "  .eh_frame : ONLY_IF_RO { KEEP (*(.eh_frame)) }\n"
               "  .gcc_except_table : ONLY_IF_RO { *(.gcc_except_table .gcc_except_table.*) }\n"
               "  . = DATA_SEGMENT_ALIGN (CONSTANT (MAXPAGESIZE), CONSTANT (COMMONPAGESIZE));\n"
               "  .eh_frame : ONLY_IF_RW { KEEP (*(.eh_frame)) }\n"
               "  .gcc_except_table : ONLY_IF_RW { *(.gcc_except_table .gcc_except_table.*) }\n"
               "  .tdata : { PROVIDE_HIDDEN (__tdata_start = .); *(.tdata .tdata.*) }\n"
               "  .tbss : { *(.tbss .tbss.*) *(.tcommon) }\n"
               "  .preinit_array :\n"
               "  {\n"
               "    PROVIDE_HIDDEN (__preinit_array_start = .);\n"
               "    KEEP (*(.preinit_array))\n"
               "    PROVIDE_HIDDEN (__preinit_array_end = .);\n"
               "  }\n"
               "  .init_array :\n"
               "  {\n"
               "    PROVIDE_HIDDEN (__init_array_start = .);\n"
               "    KEEP (*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))\n"
               "    KEEP (*(.init_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o ) .ctors))\n"
               "    PROVIDE_HIDDEN (__init_array_end = .);\n"
               "  }\n"
               "  .fini_array :\n"
               "  {\n"
               "    PROVIDE_HIDDEN (__fini_array_start = .);\n"
               "    KEEP (*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))\n"
               "    KEEP (*(.fini_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o ) .dtors))\n"
               "    PROVIDE_HIDDEN (__fini_array_end = .);\n"
               "  }\n"
               "  .ctors : {\n"
               "    KEEP (*crtbegin.o(.ctors)) KEEP (*crtbegin?.o(.ctors))\n"
               "    KEEP (*(EXCLUDE_FILE (*crtend.o *crtend?.o) .ctors))\n"
               "    KEEP (*(SORT(.ctors.*))) KEEP (*(.ctors))\n"
               "  }\n"
               "  .dtors : {\n"
               "    KEEP (*crtbegin.o(.dtors)) KEEP (*crtbegin?.o(.dtors))\n"
               "    KEEP (*(EXCLUDE_FILE (*crtend.o *crtend?.o) .dtors))\n"
               "    KEEP (*(SORT(.dtors.*))) KEEP (*(.dtors))\n"
               "  }\n"
               "  .jcr : { KEEP (*(.jcr)) }\n"
               "  .data.rel.ro : { *(.data.rel.ro.local* .gnu.linkonce.d.rel.ro.local.*)\n"
               "    *(.data.rel.ro .data.rel.ro.* .gnu.linkonce.d.rel.ro.*) }\n"
               "  . = DATA_SEGMENT_RELRO_END (0, .);\n"
               "  .data : { _fdata = .; *(.data .data.* .gnu.linkonce.d.*) }\n"
               "  .data1 : { *(.data1) }\n"
               "  .got.plt : { *(.got.plt) }\n"
               "  HIDDEN (_gp = ALIGN(16) + 0x7ff0);\n"
               "  .got : { *(.got) }\n"
               "  .sdata : { *(.sdata .sdata.*) }\n"
               "  .lit8 : { *(.lit8) }\n"
               "  .lit4 : { *(.lit4) }\n"
               "  _edata = .;\n"
               "  PROVIDE (edata = .);\n"
               "  __bss_start = .;\n"
               "  _fbss = .;\n"
               "  .sbss : { *(.sbss .sbss.*) *(.scommon) }\n"
               "  .bss : { *(.bss .bss.*) *(COMMON) }\n"
               "  _end = .;\n"
               "  PROVIDE (end = .);\n"
               "  . = DATA_SEGMENT_END (.);\n"
               "  .stab 0 : { *(.stab) }\n"
               "  .stabstr 0 : { *(.stabstr) }\n"
               "  .comment 0 (INFO) : { *(.comment) }\n"
               "  .debug 0 : { *(.debug) }\n"
               "  .line 0 : { *(.line) }\n"
               "  .debug_srcinfo 0 : { *(.debug_srcinfo) }\n"
               "  .debug_sfnames 0 : { *(.debug_sfnames) }\n"
               "  .debug_aranges 0 : { *(.debug_aranges) }\n"
               "  .debug_pubnames 0 : { *(.debug_pubnames) }\n"
               "  .debug_info 0 : { *(.debug_info .gnu.linkonce.wi.*) }\n"
               "  .debug_abbrev 0 : { *(.debug_abbrev) }\n"
               "  .debug_line 0 : { *(.debug_line .debug_line.* .debug_line_end) }\n"
               "  .debug_frame 0 : { *(.debug_frame) }\n"
               "  .debug_str 0 : { *(.debug_str) }\n"
               "  .debug_loc 0 : { *(.debug_loc) }\n"
               "  .debug_macinfo 0 : { *(.debug_macinfo) }\n"
               "  .debug_pubtypes 0 : { *(.debug_pubtypes) }\n"
               "  .debug_ranges 0 : { *(.debug_ranges) }\n"
               "  .debug_addr 0 : { *(.debug_addr) }\n"
               "  .debug_line_str 0 : { *(.debug_line_str) }\n"
               "  .debug_loclists 0 : { *(.debug_loclists) }\n"
               "  .debug_macro 0 : { *(.debug_macro) }\n"
               "  .debug_names 0 : { *(.debug_names) }\n"
               "  .debug_rnglists 0 : { *(.debug_rnglists) }\n"
               "  .debug_str_offsets 0 : { *(.debug_str_offsets) }\n"
               "  .debug_sup 0 : { *(.debug_sup) }\n"
               "  .gnu.attributes 0 : { KEEP (*(.gnu.attributes)) }\n"
               "  .mdebug.abi32 0 : { KEEP (*(.mdebug.abi32)) }\n"
               "  .mdebug.abi64 0 : { KEEP (*(.mdebug.abi64)) }\n"
               "  .mdebug.eabi32 0 : { KEEP (*(.mdebug.eabi32)) }\n"
               "}\n";
    }

    [[nodiscard]] bool local_label(std::string_view name) const override {
        // ELF32 MIPS assemblers start local labels with '$'.
        return !output_.elf64 && name.starts_with('$');
    }

    [[nodiscard]] std::vector<std::int64_t> addends(const InputSection& section) const override {
        std::vector<std::int64_t> result;
        result.reserve(section.relocations.size());
        for (std::size_t index = 0; index < section.relocations.size(); ++index) {
            const auto& relocation = section.relocations[index];
            if (section.rela) {
                result.push_back(relocation.addend);
                continue;
            }
            const auto symbol = relocation.symbol.value;
            const bool section_symbol = symbol < section.file->symbols.size() &&
                                        section.file->symbols[symbol].type == elf::stt_section;
            result.push_back(rel_addend(section, index, section_symbol).value);
        }
        return result;
    }

    bool store_addend(std::uint32_t type, std::int64_t addend,
                      std::span<std::uint8_t> field) const override {
        const auto value = static_cast<std::uint64_t>(addend);
        const auto replace = [&](std::uint32_t bits, std::uint32_t mask) {
            write_bytes(field, 0, insert_field(static_cast<std::uint32_t>(read(field, 0, 4)), bits, mask), 4);
        };
        if (const auto pc = scaled_pc_field(type)) {
            replace(static_cast<std::uint32_t>(value >> pc->shift) & pc->mask(), pc->mask());
            return (value & ((1U << pc->shift) - 1)) == 0 &&
                   addend >= -pc->limit() && addend < pc->limit();
        }
        switch (type) {
        case r_mips_16:
            write_bytes(field, 0, value, 2);
            return addend >= -32768 && addend <= 32767;
        case r_mips_32:
        case r_mips_gprel32:
        case r_mips_pc32:
            write_bytes(field, 0, value, 4);
            return true;
        case r_mips_64:
            write_bytes(field, 0, value, 8);
            return true;
        case r_mips_26:
            replace(jump26(value), jump26_mask);
            return (value & 3U) == 0 && addend >= 0 && addend < (std::int64_t{1} << 28);
        case r_mips_pchi16:
        case r_mips_hi16: replace(high16(value), 0xffffU); return true;
        case r_mips_pclo16:
        case r_mips_lo16: replace(low16(value), 0xffffU); return true;
        case r_mips_gprel16:
        case r_mips_literal:
            replace(low16(value), 0xffffU);
            return addend >= -32768 && addend <= 32767;
        case r_mips_pc16:
            replace(static_cast<std::uint32_t>(value >> 2U) & 0xffffU, 0xffffU);
            return (value & 3U) == 0 && addend >= -131072 && addend <= 131071;
        case r_mips_rsp_lo7: {
            const auto displacement = rsp_displacement(static_cast<std::uint32_t>(read(field, 0, 4)), value);
            if (displacement) replace(*displacement, rsp_displacement_mask);
            return displacement.has_value();
        }
        default:
            return false;
        }
    }

private:
    // The "gnu" Tag_File attributes of an attributes section.
    [[nodiscard]] Attributes parse_attributes(const std::vector<std::uint8_t>& data) const {
        Attributes result;
        if (data.empty() || data[0] != 'A') return result;
        std::size_t at = 1;
        const auto uleb = [&](std::size_t& position, std::size_t end) {
            std::uint64_t value = 0;
            unsigned shift = 0;
            while (position < end) {
                const auto byte = data[position++];
                if (shift < 64) value |= std::uint64_t{byte & 0x7fU} << shift;
                shift += 7;
                if ((byte & 0x80) == 0) break;
            }
            return value;
        };
        while (at + 4 <= data.size()) {
            const auto length = read(data, at, 4);
            if (length < 4 || length > data.size() - at) break;
            const auto end = at + length;
            std::size_t position = at + 4;
            std::string vendor;
            while (position < end && data[position] != 0) vendor += static_cast<char>(data[position++]);
            ++position;
            while (vendor == "gnu" && position + 5 <= end) {
                const auto start = position;
                const auto tag = uleb(position, end);
                if (position + 4 > end) break;
                const auto size = read(data, position, 4);
                position += 4;
                const auto stop = start + size;
                if (size < 5 || stop > end) break;
                while (tag == tag_file && position < stop) {
                    const auto attribute = uleb(position, stop);
                    auto& value = result[attribute];
                    if (attribute == tag_compatibility || (attribute & 1) == 0) value.number = uleb(position, stop);
                    if (attribute == tag_compatibility || (attribute & 1) != 0) {
                        while (position < stop && data[position] != 0) value.text += static_cast<char>(data[position++]);
                        ++position;
                    }
                }
                position = stop;
            }
            at = end;
        }
        return result;
    }

    [[nodiscard]] std::vector<std::uint8_t> serialize_attributes() const {
        std::vector<std::uint8_t> body;
        const auto uleb = [&](std::uint64_t value) {
            do {
                std::uint8_t byte = value & 0x7fU;
                value >>= 7;
                if (value != 0) byte |= 0x80U;
                body.push_back(byte);
            } while (value != 0);
        };
        for (const auto& [tag, value] : attributes_) {
            if (value.number == 0 && value.text.empty()) continue;
            uleb(tag);
            if (tag == tag_compatibility || (tag & 1) == 0) uleb(value.number);
            if (tag == tag_compatibility || (tag & 1) != 0) {
                body.insert(body.end(), value.text.begin(), value.text.end());
                body.push_back(0);
            }
        }
        if (body.empty()) return {};
        std::vector<std::uint8_t> data{'A', 0, 0, 0, 0, 'g', 'n', 'u', 0, static_cast<std::uint8_t>(tag_file), 0, 0, 0, 0};
        write_bytes(data, 1, 13 + body.size(), 4);
        write_bytes(data, 10, 5 + body.size(), 4);
        data.insert(data.end(), body.begin(), body.end());
        return data;
    }

    // GNU ld's merge of object attributes: the first object's are copied,
    // then the floating-point and MSA ABIs merge and Tag_compatibility must
    // agree. An object without a floating-point attribute takes the one in
    // its .MIPS.abiflags; objects with nothing but empty .text, .data, and
    // .bss sections take no part.
    bool merge_attributes(const InputFile& file, Diagnostics& diagnostics) {
        const InputSection* attributes = nullptr;
        const InputSection* abiflags = nullptr;
        bool empty = true;
        for (const auto& section : file.sections) {
            if (!section) continue;
            if (section->type == elf::sht_gnu_attributes && !attributes) attributes = section.get();
            if (section->type == sht_mips_abiflags && !abiflags) abiflags = section.get();
            const auto& name = section->name;
            if (name != ".reginfo" && name != ".mdebug" &&
                (section->size != 0 || (name != ".text" && name != ".data" && name != ".bss"))) {
                empty = false;
            }
        }
        if (empty) return true;
        auto in = attributes ? parse_attributes(attributes->data) : Attributes{};
        if (abiflags && abiflags->data.size() >= 24 && in[tag_mips_abi_fp].number == fp_any) {
            in[tag_mips_abi_fp].number = abiflags->data[7];
        }
        const auto in_fp = static_cast<std::uint8_t>(in[tag_mips_abi_fp].number);
        if (!attributes_initialized_) {
            attributes_ = std::move(in);
            attributes_initialized_ = true;
            if (in_fp != fp_any) fp_file_ = file.name();
            return true;
        }
        if (fp_file_.empty() && in_fp != fp_any) fp_file_ = file.name();
        auto& out = attributes_[tag_mips_abi_fp].number;
        const auto out_fp = static_cast<std::uint8_t>(out);
        if (in_fp != out_fp) {
            const auto set = [&] {
                out = in_fp;
                fp_file_ = file.name();
            };
            const auto hard = [](std::uint8_t fp) { return fp == fp_double || fp == fp_64 || fp == fp_64a; };
            if (out_fp == fp_any) {
                out = in_fp;
            } else if (out_fp == fp_xx && hard(in_fp)) {
                set();
            } else if (in_fp == fp_xx && hard(out_fp)) {
            } else if (out_fp == fp_64a && in_fp == fp_64) {
                set();
            } else if (in_fp == fp_64a && out_fp == fp_64) {
            } else if (in_fp != fp_any) {
                diagnostics.warning({}, file.name() + ": floating-point ABI '" + fp_name(in_fp) +
                                            "' is incompatible with '" + fp_name(out_fp) + "' of " + fp_file_);
            }
        }
        auto& out_msa = attributes_[tag_mips_abi_msa].number;
        const auto in_msa = in[tag_mips_abi_msa].number;
        if (in_msa != out_msa) {
            if (out_msa == 0) {
                out_msa = in_msa;
            } else if (in_msa != 0) {
                diagnostics.warning({}, file.name() + ": MSA ABI " + std::to_string(in_msa) +
                                            " is incompatible with MSA ABI " + std::to_string(out_msa));
            }
        }
        const auto& in_compatibility = in[tag_compatibility];
        const auto& out_compatibility = attributes_[tag_compatibility];
        if (in_compatibility.number != 0 && in_compatibility.text != "gnu") {
            diagnostics.command_error(file.name() + ": object has vendor-specific contents that must be "
                                                    "processed by the '" + in_compatibility.text + "' toolchain");
            return false;
        }
        if (in_compatibility.number != out_compatibility.number ||
            (in_compatibility.number != 0 && in_compatibility.text != out_compatibility.text)) {
            diagnostics.command_error(file.name() + ": object tag '" + std::to_string(in_compatibility.number) +
                                      ", " + in_compatibility.text + "' is incompatible with tag '" +
                                      std::to_string(out_compatibility.number) + ", " + out_compatibility.text +
                                      "'");
            return false;
        }
        return true;
    }

    struct InPlace {
        std::int64_t value{};
        bool paired{true};
        std::optional<std::uint64_t> partner{};
    };

    // The in-place addend of a REL relocation: a R_MIPS_HI16, or a
    // R_MIPS_GOT16 against a local symbol, takes the low half from the next
    // R_MIPS_LO16 of its symbol; the addend of a R_MIPS_26 is unsigned
    // against a section symbol (as in GNU ld).
    [[nodiscard]] InPlace rel_addend(const InputSection& section, std::size_t index,
                                     bool section_symbol, bool local_symbol = false) const {
        const auto& relocations = section.relocations;
        const auto& relocation = relocations[index];
        const auto type = relocation.type & 0xffU;
        const auto size = field_size(type);
        const auto& data = section.data;
        if (size == 0 || relocation.offset + size > data.size()) return {};
        const auto raw = read_field(data, relocation.offset, size, type);
        const auto field = relocation_mode(type) == IsaMode::Mips16 && type != r_mips16_26
            ? mips16_extended_field(static_cast<std::uint32_t>(raw)) : raw;
        if (const auto pc = scaled_pc_field(type))
            return {sign_extend(field, pc->bits) * (1 << pc->shift)};
        const auto standard = standard_relocation(type);
        switch (standard) {
        case r_mips_16: return {sign_extend(field, 16)};
        case r_micromips_gprel7_s2: return {sign_extend(field, 7) * 4};
        case r_micromips_hi0_lo16: return {sign_extend(field, 16)};
        case r_mips_64: return {static_cast<std::int64_t>(field)};
        case r_mips_26: case r_mips16_26: case r_micromips_26_s1: {
            const unsigned shift = type == r_micromips_26_s1 && (raw >> 26) != 0b111100 ? 1 : 2;
            const auto target = (field & jump26_mask) << shift;
            return {section_symbol ? static_cast<std::int64_t>(target) : sign_extend(target, 26 + shift)};
        }
        case r_mips_got16:
            if (!local_symbol) return {sign_extend(field & 0xffffU, 16)};
            [[fallthrough]];
        case r_mips_hi16:
        case r_mips_pchi16: {
            const auto partner = low_partner(type);
            InPlace result{static_cast<std::int64_t>((field & 0xffffU) << 16U), false};
            for (std::size_t next = index + 1; next < relocations.size(); ++next) {
                const auto& low = relocations[next];
                if ((low.type & 0xffU) != partner || low.symbol != relocation.symbol) continue;
                if (low.offset + 4 <= data.size()) {
                    auto bits = read_field(data, low.offset, 4, partner);
                    if (relocation_mode(partner) == IsaMode::Mips16)
                        bits = mips16_extended_field(static_cast<std::uint32_t>(bits));
                    if (type == r_mips_pchi16) bits -= low.offset - relocation.offset;
                    result.value += sign_extend(bits, 16);
                }
                result.paired = true;
                result.partner = low.offset;
                break;
            }
            return result;
        }
        case r_mips_pclo16:
        case r_mips_lo16:
        case r_mips_gprel16:
        case r_mips_literal:
        case r_mips_call16: case r_mips_got_disp: case r_mips_got_page: case r_mips_got_ofst:
        case r_mips_got_hi16: case r_mips_got_lo16: case r_mips_call_hi16: case r_mips_call_lo16:
        case r_mips_tls_gd: case r_mips_tls_ldm: case r_mips_tls_dtprel_hi16:
        case r_mips_tls_dtprel_lo16: case r_mips_tls_gottprel: case r_mips_tls_tprel_hi16:
        case r_mips_tls_tprel_lo16:
            return {sign_extend(field & 0xffffU, 16)};
        case r_mips_pc16:
            return {sign_extend((field & 0xffffU) << 2U, 18)};
        case r_mips_rsp_lo7:
            return {sign_extend(field & rsp_displacement_mask, 7) * rsp_scale(static_cast<std::uint32_t>(field))};
        case r_mips_jalr:
            return {0};
        case r_mips_tls_dtprel64:
        case r_mips_tls_tprel64:
            return {static_cast<std::int64_t>(field)};
        default:
            return {sign_extend(field, 32)};
        }
    }

    static std::uint32_t low_partner(std::uint32_t high) {
        const auto mode = relocation_mode(high);
        if (mode != IsaMode::Standard) return compressed_relocation(mode, r_mips_lo16);
        return high == r_mips_pchi16 ? r_mips_pclo16 : r_mips_lo16;
    }

    template <typename Bytes>
    [[nodiscard]] std::uint64_t read_field(const Bytes& data, std::size_t offset, unsigned size,
                                           std::uint32_t type) const {
        if (size == 4 && relocation_mode(type) != IsaMode::Standard)
            return (read(data, offset, 2) << 16) | read(data, offset + 2, 2);
        return read(data, offset, size);
    }

    template <typename Bytes>
    void write_field(Bytes& data, std::size_t offset, unsigned size, std::uint32_t type,
                     std::uint64_t word) const {
        if (size == 4 && relocation_mode(type) != IsaMode::Standard) {
            write_bytes(data, offset, word >> 16, 2);
            write_bytes(data, offset + 2, word & 0xffffU, 2);
        } else {
            write_bytes(data, offset, word, size);
        }
    }

    template <typename Bytes>
    [[nodiscard]] std::uint64_t read(const Bytes& data, std::size_t offset, unsigned size) const {
        std::uint64_t value = 0;
        for (unsigned index = 0; index < size; ++index) {
            const unsigned shift = output_.big_endian ? (size - 1 - index) * 8 : index * 8;
            value |= std::uint64_t{data[offset + index]} << shift;
        }
        return value;
    }

    template <typename Bytes>
    void write_bytes(Bytes& data, std::size_t offset, std::uint64_t value, unsigned size) const {
        for (unsigned index = 0; index < size; ++index) {
            const unsigned shift = output_.big_endian ? (size - 1 - index) * 8 : index * 8;
            data[offset + index] = static_cast<std::uint8_t>(value >> shift);
        }
    }

    [[nodiscard]] unsigned got_entry() const { return output_.elf64 ? 8U : 4U; }

    // The address a relocation names: its symbol's plus the addend, with a
    // merged section's offset mapped.
    [[nodiscard]] static std::uint64_t address(const linker::RelocationContext& context,
                                               const linker::SymbolValue& symbol,
                                               std::int64_t addend) {
        const auto a = static_cast<std::uint64_t>(addend);
        return symbol.removed ? a
             : symbol.merge ? context.merged(*symbol.merge, a)
             : (symbol.value | (symbol_mode(symbol.other) != IsaMode::Standard ? 1U : 0U)) + a;
    }

    [[nodiscard]] std::uint64_t mask(std::uint64_t value) const {
        return output_.elf64 ? value : value & 0xffffffffU;
    }

    // The GOT entry a relocation takes, by the value it holds: an
    // address or a 64 KiB page for the local entries, and for the TLS
    // ones the relocation type and assigned offset.
    struct GotKey {
        std::uint32_t type{};
        std::uint64_t value{};
        auto operator<=>(const GotKey&) const = default;
    };
    struct Got {
        InputSection* section{};
        std::size_t offset{}, size{};
        std::size_t low{}, high{};
        // The entries before the TLS ones: two reserved, those GNU ld
        // estimates for addresses and pages, and of TLS entries.
        std::size_t local{};
        std::map<GotSymbol, std::size_t> tls_offsets;
        std::map<GotKey, std::size_t> entries;
    };
    Got got_;

    std::deque<Got> extra_;
    std::map<const InputFile*, Got*> file_got_;
    const Got& table(const InputSection& section) const {
        auto it = file_got_.find(section.file);
        return it == file_got_.end() ? got_ : *it->second;
    }
    void size_table(Got& got, std::span<InputSection* const> sections) const;
    void partition(std::span<InputSection* const> sections, InputSection& storage,
                   std::span<linker::RuntimeFixup> fixups, std::vector<linker::RuntimeRelocation>& relocations);
    [[nodiscard]] std::optional<GotKey> got_key(const linker::RelocationContext& context,
                                                const assembler::Relocation& relocation,
                                                const linker::SymbolValue& symbol,
                                                std::int64_t addend) const {
        const auto value = mask(address(context, symbol, addend));
        const auto type = standard_relocation(relocation.type & 0xffU);
        switch (type) {
        // In a static link every symbol binds locally, so a %got or
        // %call16 of a global symbol holds its address, of a local one the
        // page that the paired %lo completes; R_MIPS_GOT_PAGE never decays
        // to R_MIPS_GOT_DISP.
        case r_mips_got16:
        case r_mips_call16:
            return GotKey{0, symbol.local ? mask(got_page(value)) : value};
        case r_mips_got_page: return GotKey{0, mask(got_page(value))};
        case r_mips_got_disp: case r_mips_got_hi16: case r_mips_got_lo16:
        case r_mips_call_hi16: case r_mips_call_lo16:
            return GotKey{0, value};
        case r_mips_tls_ldm: case r_mips_tls_gd: case r_mips_tls_gottprel: {
            const auto key = got_symbol(*context.section().file, relocation, type);
            const auto& got = table(context.section());
            const auto it = got.tls_offsets.find(key);
            if (it == got.tls_offsets.end()) return std::nullopt;
            return GotKey{type, it->second};
        }
        default: return std::nullopt;
        }
    }

    assembler::ObjectInfo output_;
    std::optional<std::string> first_;
    std::uint32_t flags_{};
    std::uint32_t pic_{};
    std::uint32_t arch_{};
    InputSection* reginfo_{};
    std::array<std::uint32_t, 5> reginfo_masks_{};
    InputSection* options_{};
    InputSection* abiflags_{};
    InputSection* gnu_attributes_{};
    Attributes attributes_;
    bool attributes_initialized_{};
    // The object that set the floating-point ABI.
    std::string fp_file_;
};

// The size of the GOT, which GNU ld estimates before layout: an entry
// for each global symbol and for each local symbol and addend that need
// one, and an estimate of the 64 KiB pages that R_MIPS_GOT_PAGE and %got
// of local symbols reach, from the ranges of offsets in each section,
// at most five more than the loadable size spans; then the TLS entries,
// two for general dynamic, one for initial exec, and two shared ones for
// local dynamic.
void MipsLinker::size_table(Got& got, std::span<InputSection* const> sections) const {
    GotSymbols symbols;
    std::map<const InputSection*, std::vector<std::pair<std::int64_t, std::int64_t>>> ranges;
    std::uint64_t pages = 0;
    std::uint64_t loadable = 0;
    const auto pages_for = [](const std::pair<std::int64_t, std::int64_t>& range) {
        return static_cast<std::uint64_t>(range.second - range.first + 0x1ffff) >> 16U;
    };
    // GNU ld's mips_elf_record_got_page_entry.
    const auto page_reference = [&](const InputSection* target, std::int64_t offset) {
        auto& list = ranges[target];
        auto range = list.begin();
        while (range != list.end() && offset > range->second + 0xffff) ++range;
        if (range == list.end() || offset < range->first - 0xffff) {
            list.insert(range, {offset, offset});
            ++pages;
            return;
        }
        auto before = pages_for(*range);
        if (offset < range->first) {
            range->first = offset;
        } else if (offset > range->second) {
            const auto next = std::next(range);
            if (next != list.end() && offset >= next->first - 0xffff) {
                before += pages_for(*next);
                range->second = next->second;
                list.erase(next);
            } else {
                range->second = offset;
            }
        }
        pages += pages_for(*range) - before;
    };
    for (auto* section : sections) {
        if (section == got_.section) continue;
        if (section->alloc()) loadable += (section->size + 15U) & ~std::uint64_t{15};
        const auto& file = *section->file;
        for (std::size_t index = 0; index < section->relocations.size(); ++index) {
            const auto& relocation = section->relocations[index];
            const auto type = standard_relocation(relocation.type & 0xffU);
            const auto symbol_index = relocation.symbol.value;
            if (!got_relocation(type) || symbol_index >= file.symbols.size()) continue;
            const auto& entry = file.symbols[symbol_index];
            const auto* global = entry.global;
            const auto addend = section->rela
                ? relocation.addend
                : rel_addend(*section, index, entry.type == elf::stt_section, !global).value;
            const auto page = [&] {
                if (global) {
                    if (global->defined() && global->section) {
                        page_reference(global->section,
                                       static_cast<std::int64_t>(global->value) + addend);
                    } else {
                        symbols.insert(got_symbol(file, relocation));
                    }
                } else if (entry.shndx != 0 && entry.shndx < file.sections.size() &&
                           file.sections[entry.shndx]) {
                    page_reference(file.sections[entry.shndx].get(),
                                   static_cast<std::int64_t>(entry.value) + addend);
                }
            };
            switch (type) {
            case r_mips_tls_ldm:
            case r_mips_tls_gd:
            case r_mips_tls_gottprel:
                symbols.insert(got_symbol(file, relocation, type));
                break;
            case r_mips_got_page:
                page();
                break;
            case r_mips_got16:
            case r_mips_got_hi16:
            case r_mips_got_lo16:
                if (global) symbols.insert(got_symbol(file, relocation));
                else page();
                if (type == r_mips_got_lo16 && !global) symbols.insert(got_symbol(file, relocation));
                break;
            case r_mips_call16:
            case r_mips_call_hi16:
            case r_mips_call_lo16:
            case r_mips_got_disp:
                if (global) symbols.insert(got_symbol(file, relocation));
                else if (type != r_mips_call_hi16) symbols.insert(got_symbol(file, relocation));
                break;
            default:
                break;
            }
        }
    }
    if (&got == &got_) pages = std::min(pages, (loadable >> 16U) + 5U);
    got.local = 2 + pages;
    got.tls_offsets.clear();
    std::size_t tls = 0;
    for (const auto& entry : symbols.slots) {
        if (!entry) continue;
        if (entry->tls) {
            got.tls_offsets.emplace(*entry, tls);
            tls += entry->tls == r_mips_tls_gottprel ? 1 : 2;
        } else {
            ++got.local;
        }
    }
    got.size = (got.local + tls) * got_entry();
}

// The ABI places gp at 0x7ff0. A signed 16-bit displacement reaches
// the first 65520 bytes. A file establishes one gp for all of its code.
constexpr std::size_t gp_bias = 0x7ff0;
constexpr std::size_t got_reach = gp_bias + 0x8000;

void MipsLinker::size_sections(std::span<InputSection* const> sections) {
    if (!got_.section) return;
    size_table(got_, sections);
    if (got_.size > got_reach) {
        std::vector<linker::RuntimeRelocation> none;
        partition(sections, *got_.section, {}, none);
    } else {
        got_.section->size = got_.size;
        got_.section->data.resize(got_.size);
    }
}

void MipsLinker::size_runtime_sections(std::span<InputSection* const> sections, InputSection& globals,
                                       InputSection& tls, std::span<linker::RuntimeFixup> fixups,
                                       std::vector<linker::RuntimeRelocation>& relocations) {
    if (!got_.section) return;
    size_table(got_, sections);
    if (got_.size + globals.size + tls.size > got_reach)
        partition(sections, tls, fixups, relocations);
    got_.section->size = got_.size;
    got_.section->data.resize(got_.size);
}

void MipsLinker::partition(std::span<InputSection* const> sections, InputSection& storage,
                           std::span<linker::RuntimeFixup> fixups,
                           std::vector<linker::RuntimeRelocation>& relocations) {
    const auto word = got_entry();
    // Keep the loader's implicit global range contiguous in the primary
    // GOT. Copies in secondary tables use explicit relocations.
    got_.local = 2;
    got_.size = 2 * word;
    got_.tls_offsets.clear();
    if (&storage == got_.section) storage.size = got_.size;
    std::map<const InputFile*, std::vector<linker::RuntimeFixup*>> uses;
    for (auto& fix : fixups) uses[fix.section->file].push_back(&fix);
    std::map<std::uint64_t, linker::RuntimeRelocation> tls;
    for (const auto& rel : relocations)
        if (rel.section == &storage) tls.emplace(rel.offset, rel);

    // Bisect at file boundaries. Sizing a group together lets its files
    // share addresses and page entries.
    std::vector<std::size_t> files;
    for (std::size_t i = 0; i < sections.size(); ++i)
        if (!i || sections[i]->file != sections[i - 1]->file) files.push_back(i);
    files.push_back(sections.size());
    const auto assign = [&](const auto& self, std::size_t begin, std::size_t end) -> void {
        Got group;
        size_table(group, sections.subspan(files[begin], files[end] - files[begin]));
        using Slot = std::pair<const linker::Symbol*, std::uint64_t>;
        std::map<Slot, std::size_t> slots;
        std::vector<std::pair<Slot, std::size_t>> ordered;
        std::vector<std::pair<linker::RuntimeFixup*, std::size_t>> copies;
        for (auto i = begin; i < end; ++i) {
            auto it = uses.find(sections[files[i]]->file);
            if (it == uses.end()) continue;
            for (auto* fix : it->second) {
                const auto* symbol = fix->destination == &storage ? nullptr :
                    fix->section->file->symbols[fix->relocation.symbol.value].global;
                const auto [slot, added] = slots.try_emplace(std::pair{symbol, fix->offset}, group.size);
                const auto type = fix->relocation.type;
                if (added) {
                    ordered.push_back(*slot);
                    group.size += word * ((type == r_mips_tls_gd || type == r_mips_tls_ldm) ? 2 : 1);
                }
                copies.emplace_back(fix, slot->second);
            }
        }
        if (group.size > got_reach && end - begin > 1) {
            const auto mid = begin + (end - begin) / 2;
            self(self, begin, mid);
            self(self, mid, end);
            return;
        }
        if (group.size == 2 * word) return;
        group.section = &storage;
        group.offset = (storage.size + 15) & ~std::size_t{15};
        storage.size = group.offset + group.size;
        auto& got = extra_.emplace_back(std::move(group));
        for (auto i = begin; i < end; ++i) file_got_[sections[files[i]]->file] = &got;
        for (const auto& [fix, offset] : copies) {
            fix->destination = &storage;
            fix->offset = got.offset + offset;
            fix->base_offset = got.offset + gp_bias;
        }
        for (const auto& [key, offset] : ordered) {
            const auto at = got.offset + offset;
            if (key.first) {
                relocations.push_back({&storage, at, relative_relocation(), key.first});
            } else {
                auto rel = tls.at(key.second);
                rel.offset = at;
                relocations.push_back(rel);
                if (auto it = tls.find(key.second + word); it != tls.end() &&
                    (it->second.type == r_mips_tls_dtprel32 || it->second.type == r_mips_tls_dtprel64)) {
                    rel = it->second;
                    rel.offset = at + word;
                    relocations.push_back(rel);
                }
            }
        }
    };
    assign(assign, 0, files.size() - 1);
    storage.data.resize(storage.size);
}

// The GOT's contents: the reserved entries, GNU ld's lazy resolver slot and
// module pointer, then each entry in the order relocations first take it,
// as GNU ld assigns the local ones; TLS entries hold the module 1 of the
// executable and offsets from the TLS block.
void MipsLinker::fill_sections(
    std::span<InputSection* const> sections,
    const std::function<std::unique_ptr<linker::RelocationContext>(const InputSection&)>& make) {
    if (!got_.section) return;
    const auto entry_bytes = got_entry();
    const auto initialize = [&](Got& got) {
        got.entries.clear();
        got.low = 2;
        got.high = got.local - 1;
        write_bytes(got.section->data, got.offset + entry_bytes,
                    std::uint64_t{1} << (entry_bytes * 8 - 1), entry_bytes);
    };
    initialize(got_);
    for (auto& got : extra_) initialize(got);
    for (auto* section : sections) {
        if (section == got_.section) continue;
        const auto it = file_got_.find(section->file);
        auto& got = it == file_got_.end() ? got_ : *it->second;
        const auto put = [&](std::size_t index, std::uint64_t value) {
            write_bytes(got.section->data, got.offset + index * entry_bytes, value, entry_bytes);
        };
        std::unique_ptr<linker::RelocationContext> context;
        for (std::size_t index = 0; index < section->relocations.size(); ++index) {
            const auto& relocation = section->relocations[index];
            const auto type = standard_relocation(relocation.type & 0xffU);
            if (!got_relocation(type) || type == r_mips_got_ofst) continue;
            if (!context) context = make(*section);
            const auto symbol = context->symbol(relocation.symbol.value);
            const auto addend = section->rela
                ? relocation.addend
                : rel_addend(*section, index, symbol.section, symbol.local).value;
            const auto key = got_key(*context, relocation, symbol, addend);
            if (!key || got.entries.contains(*key)) continue;
            if (key->type == 0) {
                if (got.low > got.high) {
                    context->error(relocation.offset, "internal error: not enough GOT space for local GOT entries");
                    return;
                }
                const auto at = high_got_relocation(type) ? got.high-- : got.low++;
                got.entries.emplace(*key, at);
                put(at, key->value);
                if (&got != &got_ && context->position_independent() && relative(symbol))
                    make(*got.section)->relative(got.offset + at * entry_bytes, key->value, "a secondary GOT entry");
                continue;
            }
            const auto base = context->tls_base();
            if (!base) {
                context->error(relocation.offset, relocation_name(type) + " against '" +
                                                      std::string(symbol.name) +
                                                      "' needs a TLS segment, which the link lacks");
                return;
            }
            auto tls = got.local + key->value;
            const auto value = mask(address(*context, symbol, addend));
            got.entries.emplace(*key, tls);
            if (type == r_mips_tls_gottprel) {
                put(tls++, value - (*base + tls_tp_offset));
            } else {
                put(tls++, 1);
                put(tls++, type == r_mips_tls_ldm ? 0 : value - (*base + tls_dtp_offset));
            }
        }
    }
}

void MipsLinker::relocate(const linker::RelocationContext& context,
                          std::span<std::uint8_t> bytes) const {
    const auto& section = context.section();
    const auto& relocations = section.relocations;
    const auto& got = table(section);
    // In-place addends come from the input contents (section.data), not
    // from fields that earlier relocations of the section already filled.
    const bool rel = !section.rela;
    // Debugging and unwind tables may refer to removed code.
    const bool dead_code = !section.alloc() || section.name == ".eh_frame";
    const auto tombstone = context.tombstone();
    const bool wide = output_.elf64;
    // Four-part addresses also use %hi and %lo. Match the full expression
    // since even two offsets from one section symbol can differ in reach.
    std::set<std::pair<std::uint32_t, std::int64_t>> whole_addresses;
    if (wide) for (const auto& relocation : relocations) {
        const auto type = relocation.type & 0xffU;
        if (type == r_mips_higher || type == r_mips_highest)
            whole_addresses.emplace(relocation.symbol.value, relocation.addend);
    }
    for (std::size_t index = 0; index < relocations.size(); ++index) {
        auto relocation = relocations[index];
        // n32 spreads a compound record over consecutive RELA entries.
        // Leave them separate for partial links.
        if (flags_ & ef_mips_abi2) {
            for (unsigned shift = 8; shift <= 16 && index + 1 < relocations.size(); shift += 8) {
                const auto& next = relocations[index + 1];
                if (next.offset != relocation.offset || next.symbol.value || next.addend) break;
                relocation.type |= next.type << shift;
                ++index;
            }
        }
        const auto type = relocation.type & 0xffU;
        const auto second = (relocation.type >> 8U) & 0xffU;
        const auto third = (relocation.type >> 16U) & 0xffU;
        if (type == r_mips_jalr && second == r_mips_none) {
            relax_call(context, relocation, bytes);
            continue;
        }
        if ((type == r_mips_none || type == r_micromips_jalr) &&
            second == r_mips_none && third == r_mips_none) continue;
        const auto symbol = context.symbol(relocation.symbol.value);
        std::string name = symbol.name.empty() ? std::string("<absolute>") : std::string(symbol.name);
        const auto offset = relocation.offset;
        // The field the last relocation of the record fills.
        std::uint32_t store_type = type;
        if (second == r_mips_64 && third == r_mips_none) {
            store_type = r_mips_64;
        } else if ((second == r_mips_sub && (third == r_mips_hi16 || third == r_mips_lo16)) ||
                   (type == r_micromips_gprel16 && second == r_micromips_sub &&
                    (third == r_micromips_hi16 || third == r_micromips_lo16))) {
            store_type = third;
        } else if (second != r_mips_none || third != r_mips_none) {
            context.error(offset, "unsupported relocation combination " + relocation_name(type) + "/" +
                                      relocation_name(second) + "/" + relocation_name(third) +
                                      " against '" + name + "'");
            continue;
        }
        const auto standard = standard_relocation(type);
        const auto standard_store = standard_relocation(store_type);
        const auto size = field_size(type);
        const auto store_size = field_size(store_type);
        if (size == 0 || store_size == 0 || standard == r_mips_sub || type == r_mips_jalr) {
            context.error(offset, "unsupported " + relocation_name(type) + " against '" + name + "'");
            continue;
        }
        if (offset > bytes.size() || store_size > bytes.size() - offset) {
            context.error(offset, relocation_name(type) + " lies outside its section");
            continue;
        }
        if (symbol.removed && !dead_code) {
            context.error(offset, relocation_name(type) + " refers to '" + name +
                                      "', which is in a discarded section");
            continue;
        }
        if (symbol.removed && tombstone && type == store_type &&
            (standard == r_mips_16 || standard == r_mips_32 || standard == r_mips_64 ||
             standard == r_mips_tls_dtprel32 || standard == r_mips_tls_dtprel64)) {
            write_field(bytes, offset, size, type, *tombstone);
            continue;
        }
        std::int64_t addend = relocation.addend;
        std::optional<std::uint64_t> low_offset;
        if (rel) {
            if (standard == r_mips_higher || standard == r_mips_highest) {
                context.error(offset, relocation_name(type) + " needs an explicit addend");
                continue;
            }
            const auto in_place = rel_addend(section, index, symbol.section, symbol.local);
            addend = in_place.value;
            low_offset = in_place.partner;
            if (!in_place.paired) {
                const auto partner = low_partner(type);
                context.warning(offset, "can't find matching " + relocation_name(partner) + " relocation for " +
                                            relocation_name(type) + " against '" + name + "'");
            }
        }
        // A section symbol names its section; the addend says where.
        if (symbol.section && addend != 0) name += (addend < 0 ? "-" : "+") + hex(static_cast<std::uint64_t>(addend < 0 ? -addend : addend));
        const std::uint64_t a = static_cast<std::uint64_t>(addend);
        const std::uint64_t p = context.place(offset);
        const auto from = relocation_mode(type);
        const auto to = symbol_mode(symbol.other);
        const bool jump = type == r_mips_26 || type == r_mips16_26 || type == r_micromips_26_s1;
        const bool branch = type == r_mips_pc16 || type == r_mips16_pc16_s1 ||
                            type == r_micromips_pc7_s1 || type == r_micromips_pc10_s1 ||
                            type == r_micromips_pc16_s1 || type == r_micromips_pc21_s1 ||
                            type == r_micromips_pc26_s1;
        if (scaled_pc_field(type) || standard == r_mips_pchi16 || standard == r_mips_pclo16 ||
            standard == r_mips_pc16 || standard == r_mips_pc32) context.pc_relative(offset);
        // For an actual transfer, use the address without the ISA tag.
        std::uint64_t value = jump || branch
            ? (symbol.merge ? context.merged(*symbol.merge, a) : symbol.value + a)
            : address(context, symbol, addend);
        // Preserve address fields for image formats. A loader applying
        // the carry in a high half needs the very same signed low half.
        if (relocation.type == r_mips_26 || relocation.type == r_mips_hi16 ||
            relocation.type == r_mips_lo16 || relocation.type == r_mips_32 ||
            relocation.type == r_mips_16 || relocation.type == r_mips_64)
            context.retain(offset, store_size, type, symbol, mask(value), low_offset);
        if (jump || (branch && from != to && !symbol.section && !symbol.undefined)) {
            auto word = static_cast<std::uint32_t>(read_field(bytes, offset, store_size, type));
            const bool cross = from != to && !symbol.section && !symbol.undefined;
            const unsigned opcode = word >> 26;
            const bool explicit_exchange = jump && (from == IsaMode::Mips16 ? (word & (1U << 26)) != 0
                : from == IsaMode::MicroMips ? opcode == 0b111100 : opcode == 0b011101);
            if (explicit_exchange && !cross && !symbol.undefined && !symbol.section && !symbol.absolute) {
                context.error(offset, "JALX target '" + name + "' uses the caller's ISA mode");
                continue;
            }
            if (cross && !explicit_exchange) {
                const bool convertible = from == IsaMode::Mips16 ? jump && opcode == 0b000110
                    : from == IsaMode::MicroMips
                        ? jump ? opcode == 0b111101 : type == r_micromips_pc16_s1 && (word >> 16) == 0x4060
                        : jump ? opcode == 0b000011 : type == r_mips_pc16 && (word >> 16) == 0x0411;
                if (!convertible || arch_ == arch_32r6 || arch_ == arch_64r6) {
                    context.error(offset, std::string("unsupported ") + (jump ? "jump" : "branch") +
                                          " between ISA modes to '" + name + "'");
                    continue;
                }
            }
            if (!jump) value += 4; // Undo the BAL relocation's delay-slot bias.
            const bool exchange = explicit_exchange || cross;
            const unsigned shift = from == IsaMode::MicroMips && !exchange ? 1 : 2;
            value = mask(value);
            const auto delay = mask(p + 4);
            const auto region = 26 + shift;
            if (!symbol.undefined) {
                if (value & ((1U << shift) - 1)) {
                    if (from == IsaMode::Standard && !exchange)
                        context.error(offset, "jump target '" + name + "' (" + hex(value) +
                                              ") is not word aligned");
                    else
                        context.error(offset, "jump target '" + name + "' is not aligned to " +
                                              std::to_string(1U << shift) + " bytes");
                    continue;
                }
                if ((value >> region) != (delay >> region)) {
                    context.error(offset, "jump to '" + name + "' (" + hex(value) + ") leaves the " +
                                          (shift == 2 ? "256" : "128") +
                                          " MiB region of its delay slot (" + hex(delay) + ")");
                    continue;
                }
            }
            if (exchange) {
                if (from == IsaMode::Mips16) word |= 1U << 26;
                else word = (from == IsaMode::MicroMips ? 0b111100U : 0b011101U) << 26;
            }
            auto field = static_cast<std::uint32_t>(value >> shift);
            if (from == IsaMode::Mips16) field = mips16_jump_field(field);
            write_field(bytes, offset, 4, type, insert_field(word, field, jump26_mask));
            continue;
        }
        const auto needs_gp = [&]() -> std::optional<std::uint64_t> {
            const auto gp = &got == &got_ ? context.symbol_address("_gp") :
                std::optional{context.merged(*got.section, got.offset) + gp_bias};
            if (!gp) {
                context.error(offset, relocation_name(type) + " against '" + name +
                                          "' needs _gp, which nothing defines");
            }
            return gp;
        };
        if (symbol.undefined && implicit_symbol(symbol.name)) {
            // _gp_disp is gp less the address of the %hi, which the %lo four
            // bytes later reaches with the same addend; __gnu_local_gp is gp.
            const auto gp = needs_gp();
            if (!gp) continue;
            if (symbol.name == "__gnu_local_gp") {
                value = *gp + a;
            } else if (from == IsaMode::Standard && (type == r_mips_hi16 || type == r_mips_lo16)) {
                value = *gp - p + a + (type == r_mips_lo16 ? 4U : 0U);
            } else {
                context.error(offset, relocation_name(type) + " against '_gp_disp'; only "
                                      "R_MIPS_HI16 and R_MIPS_LO16 may refer to it");
                continue;
            }
        } else if (got_relocation(type)) {
            // The offset of the symbol's GOT entry from gp, or the offset
            // of its address in its GOT page.
            const auto gp = needs_gp();
            if (!gp) continue;
            if (standard == r_mips_got_ofst) {
                value = mask(value) - mask(got_page(mask(value)));
            } else {
                const auto key = got_key(context, relocation, symbol, addend);
                const auto found = got.section && key ? got.entries.find(*key) : got.entries.end();
                if (found == got.entries.end() || !got.section->output) {
                    context.error(offset, "internal error: " + relocation_name(type) + " against '" +
                                              name + "' has no GOT entry");
                    continue;
                }
                value = got.section->output->address + got.section->offset + got.offset +
                        found->second * got_entry() - *gp;
            }
        }
        const auto pc = scaled_pc_field(type);
        if (pc) {
            const auto align_mask = (1U << pc->shift) - 1;
            if (value & align_mask) {
                context.error(offset, relocation_name(type) + " target '" + name + "' is not aligned to " +
                                      std::to_string(align_mask + 1) + " bytes");
                continue;
            }
            const bool aligned_pc = type == r_mips_pc18_s3 || type == r_micromips_pc18_s3 ||
                                    type == r_micromips_pc19_s2 || type == r_micromips_pc23_s2;
            value -= aligned_pc ? p & ~static_cast<std::uint64_t>(align_mask) : p;
            const auto delta = static_cast<std::int64_t>(value);
            if (!symbol.undefined && (delta < -pc->limit() || delta >= pc->limit())) {
                context.error(offset, relocation_name(type) + " against '" + name + "' out of range");
                continue;
            }
            if (store_type == type) {
                const auto word = static_cast<std::uint32_t>(read_field(bytes, offset, store_size, store_type));
                auto field = static_cast<std::uint32_t>(value >> pc->shift) & pc->mask();
                auto field_mask = pc->mask();
                if (from == IsaMode::Mips16) {
                    field = mips16_extend(field);
                    field_mask = mips16_extend_mask;
                }
                write_field(bytes, offset, store_size, store_type, insert_field(word, field, field_mask));
                continue;
            }
        }
        switch (standard) {
        case r_mips_gprel16:
        case r_micromips_gprel7_s2:
        case r_mips_literal:
        case r_mips_gprel32: {
            const auto gp = needs_gp();
            if (!gp) continue;
            const bool add_gp0 = type == r_mips_gprel32 || symbol.local;
            value = value - *gp + (add_gp0 ? static_cast<std::uint64_t>(section.file->gp0) : 0);
            break;
        }
        case r_mips_pchi16: case r_mips_pclo16:
        case r_mips_pc16:
        case r_mips_pc32:
            value -= p;
            break;
        case r_mips_tls_tprel_hi16:
        case r_mips_tls_tprel_lo16:
        case r_mips_tls_tprel32:
        case r_mips_tls_tprel64:
        case r_mips_tls_dtprel_hi16:
        case r_mips_tls_dtprel_lo16:
        case r_mips_tls_dtprel32:
        case r_mips_tls_dtprel64: {
            if ((type == r_mips_tls_dtprel32 || type == r_mips_tls_dtprel64) &&
                !section.alloc() && symbol.removed) {
                value = ~std::uint64_t{};
                break;
            }
            // Offsets from the thread pointer, 0x7000 past the start of the
            // TLS block, or from its DTP-relative base 0x8000 past it.
            const auto base = context.tls_base();
            if (!base) {
                context.error(offset, relocation_name(type) + " against '" + name +
                                          "' needs a TLS segment, which the link lacks");
                continue;
            }
            const bool tp = standard == r_mips_tls_tprel_hi16 || standard == r_mips_tls_tprel_lo16 ||
                            type == r_mips_tls_tprel32 || type == r_mips_tls_tprel64;
            value -= *base + (tp ? tls_tp_offset : tls_dtp_offset);
            break;
        }
        default:
            break;
        }
        if (store_type != type && standard_relocation(second) == r_mips_sub) value = ~value + 1;
        if (context.position_independent() && section.alloc() && relative(symbol)) {
            if (relocation.type == absolute_relocation())
                context.relative(offset, mask(value), "a MIPS pointer");
            else if (type == r_mips_26 || type == r_mips_hi16 || type == r_mips_64 || type == r_mips_32) {
                context.error(offset, "absolute MIPS relocation requires non-PIE output");
                continue;
            }
        }
        if ((type == r_mips_32 || type == r_mips_64) && (store_type == r_mips_32 || store_type == r_mips_64))
            context.absolute(offset, store_size, symbol, value);
        if (!wide && store_type != r_mips_64) value &= 0xffffffffU;
        const auto signed_value = wide || store_type == r_mips_64 ? static_cast<std::int64_t>(value)
                                                                  : sign_extend(value, 32);
        const auto replace = [&](std::uint32_t bits, std::uint32_t mask) {
            const auto word = static_cast<std::uint32_t>(read_field(bytes, offset, store_size, store_type));
            if (relocation_mode(store_type) == IsaMode::Mips16) {
                bits = mips16_extend(bits);
                mask = mips16_extend(mask);
            }
            write_field(bytes, offset, store_size, store_type, insert_field(word, bits, mask));
        };
        const auto out_of_range = [&](std::string_view what, std::int64_t low, std::int64_t high) {
            context.error(offset, relocation_name(store_type) + " against '" + name + "' out of range: " +
                                      std::to_string(signed_value) + " is not in [" +
                                      std::to_string(low) + ", " + std::to_string(high) + "]" +
                                      std::string(what));
        };
        switch (standard_store) {
        case r_micromips_gprel7_s2:
            if (signed_value < -256 || signed_value > 252 || signed_value % 4 != 0) {
                out_of_range(" (must be a multiple of 4)", -256, 252);
                continue;
            }
            replace(static_cast<std::uint32_t>(signed_value / 4), 0x7f);
            break;
        case r_micromips_hi0_lo16:
            replace(low16(value), 0xffffU);
            break;
        case r_mips_16:
            if (!symbol.undefined && (signed_value < -32768 || signed_value > 32767)) {
                out_of_range("", -32768, 32767);
                continue;
            }
            write_bytes(bytes, offset, value, 2);
            break;
        case r_mips_32:
        case r_mips_gprel32:
        case r_mips_pc32:
            write_bytes(bytes, offset, value, 4);
            break;
        case r_mips_64:
            write_bytes(bytes, offset, wide ? value : static_cast<std::uint64_t>(sign_extend(value, 32)), 8);
            break;
        case r_mips_pchi16:
            // AUIPC adds a signed upper half and its paired low instruction
            // adds a signed lower half. In ELF32 the sum wraps at 32 bits.
            if (wide && !symbol.undefined &&
                (signed_value < -0x80008000LL || signed_value > 0x7fff7fffLL)) {
                out_of_range("", -0x80008000LL, 0x7fff7fffLL);
                continue;
            }
            replace(high16(value), 0xffffU);
            break;
        case r_mips_hi16:
            if (wide && !symbol.undefined && (signed_value < -0x80008000LL || signed_value > 0x7fff7fffLL) &&
                !whole_addresses.contains({relocation.symbol.value, relocation.addend})) {
                context.error(offset, relocation_name(store_type) + " cannot form the address of '" + name + "' (" +
                                          hex(value) + ") with %lo alone; link below 2 GiB or compile with -mcmodel=large");
                continue;
            }
            [[fallthrough]];
        case r_mips_got_hi16:
        case r_mips_call_hi16:
        case r_mips_tls_tprel_hi16:
        case r_mips_tls_dtprel_hi16:
            replace(high16(value), 0xffffU);
            break;
        case r_mips_pclo16:
        case r_mips_lo16:
        case r_mips_got_lo16:
        case r_mips_call_lo16:
        case r_mips_tls_tprel_lo16:
        case r_mips_tls_dtprel_lo16:
            replace(low16(value), 0xffffU);
            break;
        case r_mips_got16:
        case r_mips_call16:
        case r_mips_got_disp:
        case r_mips_got_page:
        case r_mips_got_ofst:
        case r_mips_tls_gd:
        case r_mips_tls_ldm:
        case r_mips_tls_gottprel:
            if (signed_value < -32768 || signed_value > 32767) {
                out_of_range(type == r_mips_got_ofst ? " of its GOT page" : " of _gp", -32768, 32767);
                continue;
            }
            replace(low16(value), 0xffffU);
            break;
        case r_mips_tls_tprel32:
        case r_mips_tls_dtprel32:
            write_bytes(bytes, offset, value, 4);
            break;
        case r_mips_tls_tprel64:
        case r_mips_tls_dtprel64:
            write_bytes(bytes, offset, value, 8);
            break;
        case r_mips_rsp_lo7: {
            const auto word = static_cast<std::uint32_t>(read_field(bytes, offset, store_size, store_type));
            const auto displacement = rsp_displacement(word, value);
            if (!displacement) {
                const auto scale = rsp_scale(word);
                context.error(offset, relocation_name(type) + " cannot reach '" + name + "' (" + hex(value) +
                                          ") without a base register: the access takes multiples of " +
                                          std::to_string(scale) + " in the first or last " + std::to_string(64 * scale) +
                                          " bytes of data memory; compile with -mdata-bases=none for other layouts");
                continue;
            }
            replace(*displacement, rsp_displacement_mask);
            break;
        }
        case r_mips_higher: replace(higher16(value), 0xffffU); break;
        case r_mips_highest: replace(highest16(value), 0xffffU); break;
        case r_mips_gprel16:
        case r_mips_literal:
            if (!symbol.undefined && (signed_value < -32768 || signed_value > 32767)) {
                out_of_range(" of _gp", -32768, 32767);
                continue;
            }
            replace(low16(value), 0xffffU);
            break;
        case r_mips_pc16:
            if (!symbol.undefined) {
                if ((value & 3U) != 0) {
                    context.error(offset, "branch to '" + name + "' is not word aligned");
                    continue;
                }
                if (signed_value < -131072 || signed_value > 131071) {
                    out_of_range(" bytes from the delay slot", -131072, 131071);
                    continue;
                }
            }
            replace(static_cast<std::uint32_t>(static_cast<std::uint64_t>(signed_value) >> 2U) & 0xffffU,
                    0xffffU);
            break;
        default:
            break;
        }
    }
}

} // namespace

std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo& output) {
    return std::make_unique<MipsLinker>(output);
}

} // namespace cross::mips
