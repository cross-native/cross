// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/mips/assembler.hpp"

#include "assembler/assembler.hpp"
#include "model/model.hpp"
#include "target/mips/elf.hpp"
#include "target/mips/features.hpp"
#include "target/mips/instructions.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace cross::mips {
namespace {

using assembler::Assembler;
using assembler::Cursor;
using assembler::ExpressionId;
using assembler::FixupKind;
using assembler::Statement;
using assembler::SymbolId;
namespace elf = assembler::elf;

// ISA levels as bits, for the ELF header and .MIPS.abiflags.
enum : std::uint16_t {
    isa_mips1 = 1U << 0,
    isa_mips2 = 1U << 1,
    isa_mips3 = 1U << 2,
    isa_mips4 = 1U << 3,
    isa_mips5 = 1U << 4,
    isa_mips32 = 1U << 5,
    isa_mips32r2 = 1U << 6,
    isa_mips64 = 1U << 7,
    isa_mips64r2 = 1U << 8,
    isa_mips32r6 = 1U << 9,
    isa_mips64r6 = 1U << 10,
};
// The levels with 64-bit general registers.
constexpr std::uint16_t isa_64bit =
    isa_mips3 | isa_mips4 | isa_mips5 | isa_mips64 | isa_mips64r2 | isa_mips64r6;
// Release 6.
constexpr std::uint16_t isa_r6 = isa_mips32r6 | isa_mips64r6;

struct IsaLevel {
    std::string_view name;
    std::uint16_t bit;
    std::uint8_t level;
    std::uint8_t revision;
    std::uint32_t elf_arch;
};

constexpr std::array isa_levels{
    IsaLevel{"mips1", isa_mips1, 1, 0, 0x00000000},
    IsaLevel{"mips2", isa_mips2, 2, 0, 0x10000000},
    IsaLevel{"mips3", isa_mips3, 3, 0, 0x20000000},
    IsaLevel{"mips4", isa_mips4, 4, 0, 0x30000000},
    IsaLevel{"mips5", isa_mips5, 5, 0, 0x40000000},
    IsaLevel{"mips32", isa_mips32, 32, 1, 0x50000000},
    IsaLevel{"mips32r2", isa_mips32r2, 32, 2, 0x70000000},
    IsaLevel{"mips64", isa_mips64, 64, 1, 0x60000000},
    IsaLevel{"mips64r2", isa_mips64r2, 64, 2, 0x80000000},
    IsaLevel{"mips32r6", isa_mips32r6, 32, 6, 0x90000000},
    IsaLevel{"mips64r6", isa_mips64r6, 64, 6, 0xa0000000},
};

const IsaLevel& isa_level(std::uint16_t bit) {
    for (const auto& level : isa_levels) {
        if (level.bit == bit) return level;
    }
    return isa_levels.front();
}

enum : std::uint16_t {
    fixup_hi16 = FixupKind::target_base,
    fixup_lo16,
    fixup_gprel16,
    fixup_higher,
    fixup_highest,
    // %lo in an RSP vector load or store.
    fixup_rsp_lo7,
    fixup_jump26,
    fixup_branch16,
    // A plain 16-bit immediate that only layout makes absolute.
    fixup_signed16,
    fixup_unsigned16,
    // Release 6: compact branches of 21 and 26 bits, and the PC-relative
    // operands of ADDIUPC, LWPC, LWUPC (words) and LDPC (doublewords).
    fixup_branch21,
    fixup_branch26,
    fixup_pc19,
    fixup_pc18,
    fixup_pchi16,
    fixup_pclo16,
    // The GOT and call operators of SVR4 PIC code.
    fixup_got16,
    fixup_call16,
    fixup_got_disp,
    fixup_got_page,
    fixup_got_ofst,
    fixup_got_hi16,
    fixup_got_lo16,
    fixup_call_hi16,
    fixup_call_lo16,
    // %hi and %lo of %neg(%gp_rel(sym)), the n32 and n64 GPREL16/SUB/HI16 and
    // GPREL16/SUB/LO16 compositions.
    fixup_gp_disp_hi16,
    fixup_gp_disp_lo16,
    // The TLS operators.
    fixup_tls_gd,
    fixup_tls_ldm,
    fixup_dtprel_hi16,
    fixup_dtprel_lo16,
    fixup_gottprel,
    fixup_tprel_hi16,
    fixup_tprel_lo16,
    // Data: .gpword, .gpdword, .dtprelword, .dtpreldword, .tprelword, and
    // .tpreldword.
    fixup_gprel32,
    fixup_gprel64,
    fixup_dtprel32,
    fixup_dtprel64,
    fixup_tprel32,
    fixup_tprel64,
    // The n64 `jal` macro's GOT load: %call16, or %got_disp for a symbol
    // that turns out local.
    fixup_call16_or_disp,
    // The R_MIPS_JALR hint of the `jal` macro, which, unlike that of
    // `.reloc`, names a local symbol's section in RELA objects.
    fixup_jalr_hint,
    fixup_mips16_b8,
    fixup_mips16_b11,
    fixup_mips16_pc8,
    fixup_mips16_pc16,
    fixup_mips16_pc5_word,
    fixup_mips16_pc5_double,
    fixup_mips16_pc16_double,
    fixup_mips16_jalx,
    fixup_micro_jalx,
    fixup_standard_jalx,
    fixup_mips16_slot_pc8,
    fixup_mips16_slot_pc5_word = fixup_mips16_slot_pc8 + 2,
    fixup_mips16_slot_pc5_double = fixup_mips16_slot_pc5_word + 2,
    fixup_micro_gp_disp_hi16,
    fixup_micro_gp_disp_lo16,
    fixup_compressed_reloc = FixupKind::target_base + 128,
};

struct CompressedPc {
    compressed::Operand field;
    unsigned size;
    unsigned bias;
    unsigned alignment;
    unsigned place_back{};
};

std::optional<CompressedPc> compressed_pc(unsigned kind) {
    using compressed::Field;
    const auto imm = [](Field field, unsigned bits, unsigned scale) {
        return compressed::Operand{.field = field, .bits = bits, .scale = scale};
    };
    if (kind >= fixup_mips16_slot_pc8 && kind <= fixup_mips16_slot_pc5_double + 1) {
        const auto form = (kind - fixup_mips16_slot_pc8) / 2;
        const auto align = form == 2 ? 3U : 2U;
        const auto width = form == 0 ? 8U : 5U;
        return CompressedPc{imm(Field::PcAddress, width, align), 2, 0, 1U << align,
                            2 + ((kind - fixup_mips16_slot_pc8) & 1U) * 2};
    }
    switch (kind) {
    case fixup_mips16_b8: return CompressedPc{imm(Field::Branch, 8, 1), 2, 2, 1};
    case fixup_mips16_b11: return CompressedPc{imm(Field::Branch, 11, 1), 2, 2, 1};
    case fixup_mips16_pc8: return CompressedPc{imm(Field::PcAddress, 8, 2), 2, 0, 4};
    case fixup_mips16_pc16: return CompressedPc{imm(Field::ExtendPcAddress, 16, 2), 4, 0, 4};
    case fixup_mips16_pc5_word: return CompressedPc{imm(Field::PcAddress, 5, 2), 2, 0, 4};
    case fixup_mips16_pc5_double: return CompressedPc{imm(Field::PcAddress, 5, 3), 2, 0, 8};
    case fixup_mips16_pc16_double:
        return CompressedPc{imm(Field::ExtendPcAddress, 16, 3), 4, 0, 8};
    case fixup_compressed_reloc + r_mips16_pc16_s1:
        return CompressedPc{imm(Field::ExtendBranch, 16, 1), 4, 4, 1};
    case fixup_compressed_reloc + r_micromips_pc7_s1:
        return CompressedPc{imm(Field::Branch, 7, 1), 2, 2, 1};
    case fixup_compressed_reloc + r_micromips_pc10_s1:
        return CompressedPc{imm(Field::Branch, 10, 1), 2, 2, 1};
    case fixup_compressed_reloc + r_micromips_pc16_s1:
        return CompressedPc{imm(Field::Branch, 16, 1), 4, 4, 1};
    case fixup_compressed_reloc + r_micromips_pc21_s1:
        return CompressedPc{imm(Field::Branch, 21, 1), 4, 4, 1};
    case fixup_compressed_reloc + r_micromips_pc26_s1:
        return CompressedPc{imm(Field::Branch, 26, 1), 4, 4, 1};
    case fixup_compressed_reloc + r_micromips_pc23_s2:
        return CompressedPc{imm(Field::PcRelative, 23, 2), 4, 0, 4};
    case fixup_compressed_reloc + r_micromips_pc19_s2:
        return CompressedPc{imm(Field::PcRelative, 19, 2), 4, 0, 4};
    case fixup_compressed_reloc + r_micromips_pc18_s3:
        return CompressedPc{imm(Field::PcRelative, 18, 3), 4, 0, 8};
    default: return {};
    }
}

std::optional<std::uint32_t> compressed_value(compressed::Operand operand, std::int64_t value) {
    using compressed::Field;
    const auto scale = std::int64_t{1} << operand.scale;
    if (operand.field != Field::ExtendPcAddress && value % scale != 0) return {};
    const auto scaled = value / scale;
    const auto mask = (1U << operand.bits) - 1;
    const auto pack = [&](std::int64_t n) {
        return static_cast<std::uint32_t>(n) & mask;
    };
    const auto signed_range = [&](std::int64_t n) {
        const auto limit = std::int64_t{1} << (operand.bits - 1);
        return n >= -limit && n < limit;
    };
    switch (operand.field) {
    case Field::Unsigned:
    case Field::PcAddress:
        if (scaled >= 0 && scaled <= mask) return pack(scaled);
        break;
    case Field::Signed:
    case Field::Branch:
        if (signed_range(scaled)) return pack(scaled);
        break;
    case Field::PcRelative:
        if (signed_range(scaled)) return pack(scaled);
        break;
    case Field::ExtendPcAddress:
        if (signed_range(value)) return pack(value);
        break;
    case Field::ExtendBranch:
        if (signed_range(scaled)) return pack(scaled);
        break;
    case Field::Length:
        if (scaled > 0 && scaled <= static_cast<std::int64_t>(mask) + 1)
            return static_cast<std::uint32_t>(scaled);
        break;
    case Field::OneBased:
        if (scaled > 0 && scaled <= static_cast<std::int64_t>(mask) + 1)
            return pack(scaled - 1);
        break;
    case Field::WordShift:
        if (scaled >= 1 && scaled <= 8) return pack(scaled);
        break;
    case Field::MicroShift:
        if (scaled >= 1 && scaled <= 8) return pack(scaled);
        break;
    case Field::MicroByte:
    case Field::MicroLi:
        if (scaled >= -1 && scaled < mask) return pack(scaled);
        break;
    case Field::MicroAnd: {
        constexpr int values[]{128, 1, 2, 3, 4, 7, 8, 15, 16, 31, 32, 63, 64, 255, 32768, 65535};
        const auto it = std::find(std::begin(values), std::end(values), scaled);
        if (it != std::end(values)) return pack(it - std::begin(values));
        break;
    }
    case Field::MicroAdd:
        if (scaled == 1) return pack(0);
        if (scaled == -1) return pack(7);
        if (scaled >= 4 && scaled <= 24 && scaled % 4 == 0) return pack(scaled / 4);
        break;
    case Field::MicroStack:
        if (scaled >= 256 && scaled <= 257) return pack(scaled - 256);
        if (scaled >= -258 && scaled <= -257) return pack(scaled + 256);
        if (scaled >= -256 && scaled <= 255 && (scaled <= -3 || scaled >= 2)) return pack(scaled);
        break;
    default:
        break;
    }
    return {};
}

bool compressed_high(unsigned type) {
    return type == r_mips_hi16 || type == r_mips_got_hi16 || type == r_mips_call_hi16 ||
           type == r_mips_tls_dtprel_hi16 || type == r_mips_tls_tprel_hi16;
}

unsigned compressed_operator(unsigned kind) {
    switch (kind) {
    case fixup_hi16: return r_mips_hi16;
    case fixup_lo16: return r_mips_lo16;
    case fixup_gprel16: return r_mips_gprel16;
    case fixup_got16: return r_mips_got16;
    case fixup_call16: return r_mips_call16;
    case fixup_got_disp: return r_mips_got_disp;
    case fixup_got_page: return r_mips_got_page;
    case fixup_got_ofst: return r_mips_got_ofst;
    case fixup_got_hi16: return r_mips_got_hi16;
    case fixup_got_lo16: return r_mips_got_lo16;
    case fixup_call_hi16: return r_mips_call_hi16;
    case fixup_call_lo16: return r_mips_call_lo16;
    case fixup_higher: return r_mips_higher;
    case fixup_highest: return r_mips_highest;
    case fixup_tls_gd: return r_mips_tls_gd;
    case fixup_tls_ldm: return r_mips_tls_ldm;
    case fixup_dtprel_hi16: return r_mips_tls_dtprel_hi16;
    case fixup_dtprel_lo16: return r_mips_tls_dtprel_lo16;
    case fixup_gottprel: return r_mips_tls_gottprel;
    case fixup_tprel_hi16: return r_mips_tls_tprel_hi16;
    case fixup_tprel_lo16: return r_mips_tls_tprel_lo16;
    default: return 0;
    }
}


// The PC-relative fields, which GNU as relocates on Release 6 even in
// their own section.
bool pc_relative_fixup(std::uint16_t kind) {
    return kind == fixup_branch16 || kind == fixup_branch21 || kind == fixup_branch26 ||
           kind == fixup_pc19 || kind == fixup_pc18 || kind == fixup_pchi16 || kind == fixup_pclo16;
}

// The operators whose relocations name TLS symbols.
bool tls_fixup(std::uint16_t kind) {
    switch (kind) {
    case fixup_tls_gd: case fixup_tls_ldm: case fixup_dtprel_hi16: case fixup_dtprel_lo16:
    case fixup_gottprel: case fixup_tprel_hi16: case fixup_tprel_lo16: case fixup_dtprel32:
    case fixup_dtprel64: case fixup_tprel32: case fixup_tprel64:
        return true;
    default:
        return false;
    }
}

// The operators that give the high half of a value split across two
// instructions, which round for the sign of the low half.
bool high_part_fixup(std::uint16_t kind) {
    switch (kind) {
    case fixup_hi16: case fixup_got_hi16: case fixup_call_hi16: case fixup_gp_disp_hi16:
    case fixup_dtprel_hi16: case fixup_tprel_hi16:
        return true;
    default:
        return false;
    }
}

// The pipeline interlocks of a CPU: hazards that `.set reorder` need not
// separate with nops. They are the CPU model's facts, which the code
// generator also follows.
struct Interlocks {
    bool load{};      // loads, and coprocessor 0 moves
    bool transfer{};  // FPU and FPU control register moves
    bool compare{};   // an FPU compare and its condition's reader
    bool hilo{};      // a HI/LO read and a following write
};

// Features as bits by mips::Feature, the order of the target's feature
// table.
using FeatureBits = __uint128_t;
static_assert(static_cast<unsigned>(Feature::Count) <= 128);

constexpr FeatureBits bit(Feature feature) {
    return FeatureBits{1} << static_cast<unsigned>(feature);
}

constexpr FeatureBits level_features =
    bit(Feature::Mips1) | bit(Feature::Mips2) | bit(Feature::Mips3) | bit(Feature::Mips4) |
    bit(Feature::Mips5) | bit(Feature::Mips32) | bit(Feature::Mips32r2) |
    bit(Feature::Mips64) | bit(Feature::Mips64r2) | bit(Feature::Mips32r6) |
    bit(Feature::Mips64r6);

// The bit of the feature named `name`; 0 for none.
FeatureBits feature_bit(const SubtargetTable& table, std::string_view name) {
    for (std::size_t index = 0; index < table.features.size(); ++index) {
        if (table.features[index].name == name) return FeatureBits{1} << index;
    }
    return 0;
}

// The features with the features they imply.
FeatureBits with_prerequisites(const SubtargetTable& table, FeatureBits bits) {
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t index = 0; index < table.features.size(); ++index) {
            if ((bits & (FeatureBits{1} << index)) == 0) continue;
            for (const auto name : table.features[index].prerequisites) {
                const auto implied = feature_bit(table, name);
                if ((bits & implied) == 0) {
                    bits |= implied;
                    changed = true;
                }
            }
        }
    }
    return bits;
}

// What `.set mipsN`, `.set arch=`, and `.module arch=` select: the
// features that decide which instructions are accepted, and the ISA level,
// odd single-precision registers, and interlocks they give.
struct Architecture {
    FeatureBits features{bit(Feature::Mips1)};
    std::uint16_t isa{isa_mips1};
    bool odd_single{};
    Interlocks interlocks{};
};

Architecture architecture_from(FeatureBits features) {
    const auto has = [&](Feature feature) { return (features & bit(feature)) != 0; };
    Architecture result;
    result.features = features;
    result.isa = has(Feature::Mips64r6)   ? isa_mips64r6
                 : has(Feature::Mips32r6) ? isa_mips32r6
                 : has(Feature::Mips64r2) ? isa_mips64r2
                 : has(Feature::Mips64)   ? isa_mips64
                 : has(Feature::Mips32r2) ? isa_mips32r2
                 : has(Feature::Mips32)   ? isa_mips32
                 : has(Feature::Mips5)    ? isa_mips5
                 : has(Feature::Mips4)    ? isa_mips4
                 : has(Feature::Mips3)    ? isa_mips3
                 : has(Feature::Mips2)    ? isa_mips2
                                          : isa_mips1;
    result.odd_single = has(Feature::OddSpreg);
    result.interlocks = {has(Feature::LoadInterlocks), has(Feature::FpuTransferInterlocks),
                         has(Feature::FpuCompareInterlocks), has(Feature::HiloInterlocks)};
    return result;
}

// `architecture` with the ISA level `level`, without CPU extensions such
// as Allegrex's unless `extensions`.
Architecture with_level(const SubtargetTable& table, const Architecture& architecture,
                        std::string_view level, bool extensions) {
    auto features = architecture.features & ~level_features;
    if (!extensions) {
        constexpr auto cpu_extensions = bit(Feature::Allegrex) | bit(Feature::Vfpu) | bit(Feature::Gte) |
            bit(Feature::Vu0) | bit(Feature::Mmi) | bit(Feature::Rsp) |
            bit(Feature::Octeon) | bit(Feature::OcteonPlus) | bit(Feature::Octeon2) |
            bit(Feature::Dsp) | bit(Feature::DspR2) | bit(Feature::Dsp64) | bit(Feature::Mt) |
            bit(Feature::Mcu) | bit(Feature::Crc) | bit(Feature::Ginv) |
            bit(Feature::GprMult) | bit(Feature::R5900Mult) | bit(Feature::EeFpu) |
            bit(Feature::Vr41Macc) | bit(Feature::Vr4181Madd) |
            bit(Feature::Vr54Macc) | bit(Feature::LoongsonInt) | bit(Feature::LoongsonFma);
        features &= ~cpu_extensions;
    }
    return architecture_from(features | with_prerequisites(table, feature_bit(table, level)));
}

// The model CPU entry named `name`.
std::optional<Architecture> cpu_architecture(const Subtarget& subtarget, std::string_view name) {
    const auto& registry = model_registry();
    const auto* entry = registry.find_cpu(subtarget.target().architecture, name);
    if (!entry) return std::nullopt;
    const auto& table = *subtarget.target().subtargets;
    FeatureBits features{};
    for (const auto& feature : registry.resolve_cpu(subtarget.target(), *entry).features) {
        features |= feature_bit(table, feature);
    }
    return architecture_from(with_prerequisites(table, features));
}

bool has_64bit_registers(std::uint16_t isa) { return (isa & isa_64bit) != 0; }

// The file-level floating-point convention.
enum class FprMode : std::uint8_t { Fp32, Fpxx, Fp64 };

struct Model {
    bool elf64{};
    bool big_endian{};
    ElfAbiTag tag{};
    bool new_abi{};
    Architecture architecture;
    bool r5900() const {
        return tag == ElfAbiTag::N32 && (architecture.features & bit(Feature::EeFpu));
    }
    // The ISA has 64-bit GPRs; the file assumes 64-bit GPRs for macros and
    // .MIPS.abiflags.
    bool isa64{};
    bool gp64{};
    // .MIPS.abiflags facts: Val_GNU_MIPS_ABI_FP_*, AFL_REG_* of the FPRs,
    // and AFL_FLAGS1_ODDSPREG.
    std::uint8_t fp_abi{1};
    std::uint8_t cpr1_size{1};
    bool odd_spreg{};
    // 64-bit FPRs (FR=1): doubles may use odd registers.
    bool fr1{};
    bool nan2008{};
    bool soft_float{};
    bool single_float{};
    FprMode fpr_mode{};
    // The input is not the compiler's own output: object conventions
    // follow GNU as rather than the LLVM MC conventions of `cc -c`.
    bool gnu{};
};

bool doubleword_fpu_memory(const Subtarget& subtarget) {
    if (!subtarget.has_feature(Feature::Mips2)) return false;
    const auto load = find_instruction_cost(subtarget.target(), "ldc1");
    const auto store = find_instruction_cost(subtarget.target(), "sdc1");
    return load && store && subtarget.has_instruction(*load) &&
           subtarget.has_instruction(*store);
}

// .MIPS.abiflags FP ABI facts of GNU as for the file-level convention.
void gnu_floating_abi(Model& model) {
    if (model.soft_float) {
        model.fp_abi = 3;
        model.cpr1_size = 0;
    } else {
        model.cpr1_size = model.fpr_mode == FprMode::Fp64 ? 2 : 1;
        if (model.single_float) {
            model.fp_abi = 2;
        } else if (model.fpr_mode == FprMode::Fpxx) {
            model.fp_abi = 5;
        } else if (model.fpr_mode == FprMode::Fp64) {
            model.fp_abi = model.gp64 ? 1 : model.odd_spreg ? 6 : 7;
        } else {
            model.fp_abi = model.gp64 ? 0 : 1;
        }
    }
    model.fr1 = model.fpr_mode == FprMode::Fp64;
}

Model model_for(const Subtarget& subtarget, bool compiler_output) {
    const auto has = [&](Feature feature) { return subtarget.has_feature(feature); };
    Model model;
    model.elf64 = subtarget.abi_info().address_bits > 32;
    model.big_endian = subtarget.target().data_layout.byte_order == ByteOrder::Big;
    model.tag = elf_abi_tag(subtarget.abi_info());
    model.new_abi = new_abi(subtarget);
    FeatureBits features{};
    for (unsigned index = 0; index < static_cast<unsigned>(Feature::Count); ++index) {
        if (has(static_cast<Feature>(index))) features |= FeatureBits{1} << index;
    }
    model.architecture = architecture_from(features);
    model.isa64 = has(Feature::Mips3);
    model.nan2008 = has(Feature::Nan2008);
    model.soft_float = has(Feature::SoftFloat);
    model.single_float = has(Feature::SingleFloat);
    model.gnu = !compiler_output;
    if (model.gnu) {
        // GNU as assumes the narrower of the ISA's and the ABI's GPRs, and
        // 64-bit FPRs with 64-bit GPRs.
        model.gp64 = model.isa64 && abi_gpr_bits(subtarget.abi_info()) == 64;
        model.fpr_mode = model.gp64 || has(Feature::Fp64) ? FprMode::Fp64
                         : has(Feature::Fpxx)            ? FprMode::Fpxx
                                                         : FprMode::Fp32;
        model.odd_spreg = model.fpr_mode != FprMode::Fpxx && (!model.soft_float || model.tag == ElfAbiTag::N32);
        gnu_floating_abi(model);
        return model;
    }
    model.gp64 = model.isa64;
    model.odd_spreg = true;
    if (model.soft_float) {
        model.fp_abi = 3;
        model.cpr1_size = 0;
    } else if (model.new_abi) {
        // GNU records doubleword FPRs even for single-precision n32.
        if (model.single_float) model.fp_abi = 2;
        model.cpr1_size = 2;
        model.fr1 = true;
    } else if (model.single_float) {
        model.fp_abi = 2;
    } else if (has(Feature::Fp64)) {
        model.cpr1_size = 2;
        model.fr1 = true;
        model.odd_spreg = !fp64a(subtarget);
        model.fp_abi = model.odd_spreg ? 6 : 7;
    } else if (has(Feature::Fpxx) ||
               (has(Feature::Fp32) && doubleword_fpu_memory(subtarget) &&
                !has(Feature::OddSpreg))) {
        // Compiled code keeps to the FPXX subset of the paired-register
        // convention, so it links with either FPU. An FPU with odd single
        // registers colors them under -mfp32, and without ldc1 and sdc1, as
        // on MIPS I, f64 halves travel through odd single registers: such
        // code stays FP32.
        model.fp_abi = 5;
        model.odd_spreg = false;
    }
    model.fpr_mode = model.fr1 ? FprMode::Fp64 : model.fp_abi == 5 ? FprMode::Fpxx : FprMode::Fp32;
    return model;
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

bool is_int16(std::int64_t value) { return value >= -32768 && value <= 32767; }
bool is_uint16(std::int64_t value) { return value >= 0 && value <= 65535; }

// A label of local binding, which GNU as treats as internal to the file
// (its pic_need_relax): not global, weak, common, or undefined.
bool local_symbol(const assembler::Symbol& symbol) {
    using Binding = assembler::Symbol::Binding;
    return symbol.section && !symbol.common &&
           (symbol.binding == Binding::Local || symbol.binding == Binding::Unset);
}

// GPR names of the o32 and EABI conventions; n32 and n64 rename 8-15.
std::optional<unsigned> gpr_number(std::string_view name, bool new_names) {
    unsigned number = 0;
    if (!name.empty() && std::all_of(name.begin(), name.end(),
                                     [](char c) { return c >= '0' && c <= '9'; })) {
        if (name.size() > 2) return std::nullopt;
        for (const char c : name) number = number * 10 + static_cast<unsigned>(c - '0');
        if (number > 31) return std::nullopt;
        return number;
    }
    static const std::unordered_map<std::string_view, unsigned> common{
        {"zero", 0}, {"at", 1}, {"v0", 2}, {"v1", 3}, {"a0", 4}, {"a1", 5},
        {"a2", 6}, {"a3", 7}, {"s0", 16}, {"s1", 17}, {"s2", 18}, {"s3", 19},
        {"s4", 20}, {"s5", 21}, {"s6", 22}, {"s7", 23}, {"t8", 24}, {"t9", 25},
        {"k0", 26}, {"k1", 27}, {"gp", 28}, {"sp", 29}, {"fp", 30}, {"s8", 30},
        {"ra", 31}};
    static const std::unordered_map<std::string_view, unsigned> o32{
        {"t0", 8}, {"t1", 9}, {"t2", 10}, {"t3", 11}, {"t4", 12}, {"t5", 13},
        {"t6", 14}, {"t7", 15}};
    static const std::unordered_map<std::string_view, unsigned> new_abi{
        {"a4", 8}, {"a5", 9}, {"a6", 10}, {"a7", 11}, {"ta0", 8}, {"ta1", 9},
        {"ta2", 10}, {"ta3", 11}, {"t0", 12}, {"t1", 13}, {"t2", 14}, {"t3", 15}};
    if (const auto found = common.find(name); found != common.end()) return found->second;
    const auto& table = new_names ? new_abi : o32;
    if (const auto found = table.find(name); found != table.end()) return found->second;
    return std::nullopt;
}

std::optional<unsigned> small_number(std::string_view text, unsigned limit) {
    if (text.empty() || text.size() > 2) return std::nullopt;
    unsigned value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<unsigned>(c - '0');
    }
    if (value > limit) return std::nullopt;
    return value;
}

// The registers an instruction reads and writes and the properties the
// `.set reorder` hazard and delay-slot rules use, as GNU as's opcode table
// records them.
namespace effect {
inline constexpr std::uint32_t load_memory = 1U << 0;
inline constexpr std::uint32_t load_coprocessor = 1U << 1;
inline constexpr std::uint32_t coprocessor_move = 1U << 2;
inline constexpr std::uint32_t coprocessor_load = 1U << 3;
inline constexpr std::uint32_t write_condition = 1U << 4;
inline constexpr std::uint32_t read_condition = 1U << 5;
inline constexpr std::uint32_t read_hi = 1U << 6;
inline constexpr std::uint32_t read_lo = 1U << 7;
inline constexpr std::uint32_t write_hi = 1U << 8;
inline constexpr std::uint32_t write_lo = 1U << 9;
inline constexpr std::uint32_t delayed = 1U << 10;
inline constexpr std::uint32_t unconditional = 1U << 11;
inline constexpr std::uint32_t likely = 1U << 12;
inline constexpr std::uint32_t no_delay_slot = 1U << 13;
inline constexpr std::uint32_t coprocessor = 1U << 14;
inline constexpr std::uint32_t cp0 = 1U << 15;
// A control transfer, and one whose next instruction must not be one: a
// conditional compact branch of Release 6.
inline constexpr std::uint32_t transfer = 1U << 16;
inline constexpr std::uint32_t forbidden_slot = 1U << 17;
inline constexpr std::uint32_t command = 1U << 18;
inline constexpr std::uint32_t any = ~0U;
} // namespace effect

struct Effects {
    // GPR masks never include $0.
    std::uint32_t gpr_read{};
    std::uint32_t gpr_write{};
    std::uint32_t fpr_read{};
    std::uint32_t fpr_write{};
    std::uint32_t flags{};
};

struct Immediate {
    std::optional<std::uint16_t> relocation;
    ExpressionId expression{};
    SourceLocation location;
};

struct PendingFixup {
    std::uint16_t kind{};
    ExpressionId expression{};
    SourceLocation location;
};

// The registers and flags of an instruction's effects, by operand.
struct EffectPlan {
    std::vector<unsigned> gpr_reads;
    std::vector<unsigned> gpr_writes;
    std::vector<unsigned> fpr_reads;
    std::vector<unsigned> fpr_writes;
    // Memory operands, whose base the instruction reads.
    std::vector<unsigned> bases;
    std::vector<unsigned> indexes;
    std::uint32_t fixed_gpr_reads{};
    std::uint32_t fixed_gpr_writes{};
    std::uint32_t flags{};
    // An operand holds a double or long, which names both registers of a
    // pair with 32-bit FPRs.
    bool wide{};
};

OperandTypeId type_id(const ModelOperand& operand) {
    return static_cast<OperandTypeId>(operand.type.id);
}

bool floating_type(OperandTypeId id) {
    return id == OperandTypeId::RspVector || id == OperandTypeId::Fpr32 || id == OperandTypeId::Fpr64 ||
           id == OperandTypeId::Cpr || id == OperandTypeId::Cpr64;
}

bool wide_type(OperandTypeId id) {
    return id == OperandTypeId::Fpr64 || id == OperandTypeId::Cpr64;
}

EffectPlan effect_plan(const ModelInstruction& entry) {
    using namespace effect;
    EffectPlan plan;
    const auto add = [&](const std::vector<ModelEffect>& effects, bool writes) {
        for (const auto& item : effects) {
            switch (item.kind) {
            case ModelEffect::Kind::Operand: {
                const auto id = type_id(entry.operands[item.operand]);
                auto& list = floating_type(id) ? (writes ? plan.fpr_writes : plan.fpr_reads)
                                               : (writes ? plan.gpr_writes : plan.gpr_reads);
                list.push_back(item.operand);
                break;
            }
            case ModelEffect::Kind::Register:
                if (item.name == "hi") {
                    plan.flags |= writes ? write_hi : read_hi;
                } else if (item.name == "lo") {
                    plan.flags |= writes ? write_lo : read_lo;
                } else if (const auto number = gpr_number(item.name, false)) {
                    (writes ? plan.fixed_gpr_writes : plan.fixed_gpr_reads) |=
                        (1U << *number) & ~1U;
                }
                break;
            case ModelEffect::Kind::Resource:
                if (item.name == "cp0") plan.flags |= cp0;
                break;
            }
        }
    };
    add(entry.reads, false);
    add(entry.writes, true);
    for (const auto& hazard : entry.hazards) {
        plan.flags |= hazard == "load"               ? load_memory
                      : hazard == "coprocessor-load" ? coprocessor_load
                      : hazard == "from-coprocessor" ? load_coprocessor
                      : hazard == "to-coprocessor"   ? coprocessor_move
                      : hazard == "coprocessor"      ? coprocessor
                      : hazard == "coprocessor-command" ? command
                      : hazard == "condition-read"   ? read_condition
                      : hazard == "condition-write"  ? write_condition
                      : hazard == "no-delay-slot"      ? no_delay_slot : 0;
    }
    if (entry.delay_slot) {
        plan.flags |= delayed;
        if (entry.control == InstructionControlEffect::UnconditionalBranch ||
            entry.control == InstructionControlEffect::RawReturn) {
            plan.flags |= unconditional;
        }
    }
    if (entry.likely) plan.flags |= likely;
    if (entry.control != InstructionControlEffect::None) {
        plan.flags |= transfer;
        if (entry.control == InstructionControlEffect::ConditionalBranch && !entry.delay_slot) {
            plan.flags |= forbidden_slot;
        }
    }
    for (unsigned index = 0; index < entry.operands.size(); ++index) {
        const auto id = type_id(entry.operands[index]);
        if (id == OperandTypeId::Memory || id == OperandTypeId::VectorMemory || id == OperandTypeId::IndexedMemory)
            plan.bases.push_back(index);
        if (id == OperandTypeId::IndexedMemory) plan.indexes.push_back(index);
        plan.wide = plan.wide || wide_type(id);
    }
    return plan;
}

// A form of a mnemonic: the entry as spelled, and the entry that encodes
// it, which is an alias's target.
struct Form {
    const ModelInstruction* spelled{};
    const ModelInstruction* entry{};
    // The CPU has the form with any of `features`, or always without any,
    // unless it has one of `excludes`.
    FeatureBits features{};
    FeatureBits excludes{};
    EffectPlan effects;
};

// An operand's value: a register number or an immediate, a memory
// operand's base, or a value that a fixup gives.
struct OperandValue {
    std::int64_t value{};
    std::int64_t base{};
    // The value of a macro's expression operand.
    ExpressionId expression{};
    std::optional<PendingFixup> fixup;
    // An FPR written as a coprocessor register number, `$N`.
    bool numeric{};
    bool address_macro{};
    SourceLocation location;
};

class MipsTarget final : public assembler::Target {
public:
    MipsTarget(const Model& model, const Subtarget& subtarget, const assembler::Options& options)
        : model_(model), subtarget_(subtarget), optimize_(options.optimize),
          small_data_limit_(options.small_data_limit.value_or(8)), explicit_limit_(options.small_data_limit.has_value()) {
        trap_ = options.mips_trap;
        file_.architecture = model.architecture;
        file_.gp64 = model.gp64;
        file_.fpr = model.fpr_mode;
        file_.odd_spreg = model.odd_spreg;
        if (subtarget.has_feature(Feature::Mips16)) file_.mode = IsaMode::Mips16;
        if (subtarget.has_feature(Feature::MicroMips)) file_.mode = IsaMode::MicroMips;
        options_ = file_;
        nan2008_ = model.nan2008;
        // -mabicalls starts as `.abicalls` does (GNU as's -KPIC).
        pic_ = abicalls_ = subtarget.has_feature(Feature::AbiCalls);
        if (abicalls_) small_data_limit_ = 0;
    }

    [[nodiscard]] assembler::ObjectInfo object() const override {
        return {model_.elf64, model_.big_endian, 8, model_.new_abi};
    }

    [[nodiscard]] std::uint32_t elf_flags() const override {
        std::uint32_t flags = isa_level(model_.architecture.isa).elf_arch;
        if (model_.tag == ElfAbiTag::N32) flags |= ef_mips_abi2;
        else if (model_.tag == ElfAbiTag::Eabi32) flags |= ef_mips_abi_eabi32;
        else if (!model_.elf64) flags |= ef_mips_abi_o32;
        if (model_.r5900()) flags |= ef_mips_mach_5900;
        if (model_.isa64 && !model_.new_abi && (!model_.gnu || model_.tag == ElfAbiTag::Default)) {
            flags |= ef_mips_32bitmode;
        }
        if (noreorder_) flags |= ef_mips_noreorder;
        if (pic_) flags |= ef_mips_pic | ef_mips_cpic;
        if (abicalls_) flags |= ef_mips_cpic;
        if (nan2008_) flags |= ef_mips_nan2008;
        return flags | compressed_flags_;
    }

    [[nodiscard]] assembler::FrameFacts frame_facts() const override {
        assembler::FrameFacts facts;
        if (model_.gnu) {
            facts.line_version = 3;
            facts.debug_cie_version = 1;
        }
        facts.code_alignment = 1;
        facts.data_alignment = model_.elf64 ? -8 : -4;
        facts.return_address = 31;
        facts.initial_instructions = {0x0d, 29}; // DW_CFA_def_cfa_register $sp
        facts.initial_cfa_offset = 0;
        facts.eh_pointer_encoding = model_.elf64 ? 0x0c : 0x0b; // sdata8/sdata4
        return facts;
    }

    [[nodiscard]] std::uint32_t section_type(std::string_view name,
                                             std::uint32_t type) const override {
        if (name.starts_with(".debug_")) return sht_mips_dwarf;
        return type;
    }

    [[nodiscard]] std::uint64_t section_flags(std::string_view name,
                                              std::uint64_t flags) const override {
        // GNU as marks the sections that $gp addresses.
        const auto family = [&](std::string_view prefix) {
            return name == prefix || (name.starts_with(prefix) && name[prefix.size()] == '.');
        };
        if (model_.gnu && (family(".sdata") || family(".sbss") || name == ".lit4" ||
                           name == ".lit8" || name == ".srdata" || name == ".got")) {
            flags |= shf_mips_gprel;
        }
        return flags;
    }

    // GCC's `$L` labels: every `$` name is private in a 32-bit object, as in
    // GNU as and, for o32, LLVM MC.
    [[nodiscard]] bool private_label(std::string_view name) const override {
        return !model_.elf64 && name.starts_with('$');
    }

    [[nodiscard]] bool line_table_without_rows() const override { return !model_.gnu; }

    // GNU as aligns a local common object as its size suggests.
    [[nodiscard]] std::uint64_t common_alignment(std::uint64_t size, bool local) const override {
        if (!model_.gnu) return 1;
        if (!local) return std::bit_ceil(std::clamp<std::uint64_t>(size, 1, 16));
        return size >= 8 ? 8 : size >= 4 ? 4 : size >= 2 ? 2 : 1;
    }

    [[nodiscard]] std::string_view local_common_section(std::uint64_t size) const override {
        return model_.gnu && size <= small_data_limit_ ? ".sbss" : ".bss";
    }

    [[nodiscard]] std::optional<unsigned> dwarf_register(
        std::string_view name) const override {
        if (!name.starts_with("$")) return std::nullopt;
        name.remove_prefix(1);
        if (name.starts_with("f") && !name.starts_with("fp")) {
            if (const auto number = small_number(name.substr(1), 31)) return 32 + *number;
            return std::nullopt;
        }
        return gpr_number(name, model_.new_abi);
    }

    [[nodiscard]] assembler::FixupInfo fixup_info(FixupKind kind) const override {
        if (const auto pc = compressed_pc(kind.value)) {
            const bool micro = kind.value >= fixup_compressed_reloc + r_micromips_26_s1;
            const bool r6 = (model_.architecture.isa & isa_r6) != 0;
            const bool relocate = pc->field.field == compressed::Field::PcRelative
                                  ? pc->alignment == 8 : micro && !r6;
            return {pc->size, true, relocate, 0, false, 0, pc->alignment, pc->place_back};
        }
        if (kind.value == fixup_compressed_reloc + r_micromips_gprel7_s2) return {2, false};
        if (kind.value >= fixup_compressed_reloc || kind.value == fixup_micro_jalx ||
            kind.value == fixup_mips16_jalx) return {4, false};
        switch (kind.value) {
        case fixup_jalr_hint: return {0, false};
        case fixup_gprel64: case fixup_dtprel64: case fixup_tprel64: return {8, false};
        default: {
            // LDPC counts from its doubleword, which only a linker knows.
            const bool pc_relative = pc_relative_fixup(kind.value);
            return {4, pc_relative,
                    kind.value == fixup_pc18 ||
                        (pc_relative && model_.gnu && (model_.architecture.isa & isa_r6) != 0),
                    kind.value == fixup_pc18 ? r_mips_pc18_s3 :
                    kind.value == fixup_pc19 ? r_mips_pc19_s2 : 0U,
                    kind.value == fixup_pchi16 || kind.value == fixup_pclo16};
        }
        }
    }

    bool short_range(FixupKind kind, std::int64_t displacement) const override {
        if (const auto pc = compressed_pc(kind.value))
            return compressed_value(pc->field, displacement - pc->bias).has_value();
        return Target::short_range(kind, displacement);
    }
    bool resolve_pc_relative(FixupKind kind, const assembler::Symbol& symbol, std::int64_t) const override;
    unsigned pc_symbol_bias(FixupKind kind, const assembler::Symbol& symbol) const override {
        const auto pc = compressed_pc(kind.value);
        return pc && pc->alignment > 1 && symbol_mode(symbol.other) != IsaMode::Standard ? 1 : 0;
    }
    std::uint8_t alias_other(const assembler::Symbol& alias,
                             const assembler::Symbol& base) const override {
        return alias.other ? alias.other : base.other;
    }
    std::uint8_t code_mode() const override { return static_cast<std::uint8_t>(options_.mode); }
    void code_padding(std::span<std::uint8_t> bytes, std::uint8_t mode) const override;
    void instruction(Assembler& as, Statement& statement) override;
    bool directive(Assembler& as, Statement& statement) override;
    void label(Assembler&, SymbolId id) override { labels_.push_back(id); }
    void data(Assembler&) override {
        if (options_.mode != IsaMode::Standard) labels_.clear();
    }
    void flush(Assembler& as) override;
    void finish(Assembler& as) override;
    bool apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t value,
                     std::span<std::uint8_t> bytes, bool relocated) const override;
    std::optional<assembler::RelocationChoice> relocation(
        Assembler& as, const assembler::Fixup& fixup, const assembler::Value& value,
        const assembler::Symbol& symbol, const assembler::Section* symbol_section) const override;
    bool explicit_addend(const Assembler& as, std::span<std::uint8_t> contents,
                         const assembler::Relocation& record) const override;
    void order_relocations(const Assembler& as, std::span<std::uint8_t> contents,
                   std::vector<assembler::Relocation>& relocations) const override;
    // GNU as keeps relocations in the order of their fixups and moves each
    // HI16 (or GOT16 of a local symbol) that its next fixup does not match
    // before the LO16 it pairs with, the most recent first.
    void gnu_order(const Assembler& as, std::span<std::uint8_t> contents,
                   std::vector<assembler::Relocation>& relocations) const;

private:
    struct Settings {
        Architecture architecture;
        IsaMode mode{IsaMode::Standard};
        bool autoextend{true};
        bool insn32{};
        bool gp64{};
        bool sym32{};
        FprMode fpr{};
        // The odd single-precision option; odd_singles() applies it.
        bool odd_spreg{};
        bool noreorder{};
        bool at{true};
        bool macro{true};
        // `.set nomove` (`.set volatile`) keeps instructions in place.
        bool move{true};
    };

    // An instruction in the reorder history: its effects, whether it may
    // move into a delay slot, and where it is. A placeholder is a nop.
    // The errata fixes also note GNU as's facts: whether an unconditional
    // jump cleared the entry, an LL, SC, or SYNC, and branch labels.
    enum class Sequence : std::uint8_t { None, LoadLinked, StoreConditional, Sync };
    struct Emitted {
        Effects effects;
        bool fixed{true};
        bool noreorder{};
        bool placed{};
        assembler::SectionId section{};
        std::uint32_t fragment{};
        std::size_t offset{};
        bool has_fixup{};
        bool cleared{};
        Sequence sequence{};
        std::optional<SymbolId> target;
        std::optional<SymbolId> label;
    };
    static constexpr std::size_t history_size = 5;
    static constexpr std::size_t llsc_range = 20;
    static constexpr std::size_t max_delay_nops = 2;

    // Operands.
    std::optional<unsigned> gpr(Assembler& as, Cursor& cursor);
    // An FPR operand. `$N` names one only in loads, stores, and moves, where
    // GNU as reads it as a coprocessor register: such an operand counts in
    // no FPR mask, hazard, or pairing rule, which `numeric_fpr_` records.
    std::optional<unsigned> fpr(Assembler& as, Cursor& cursor, bool numeric = false);
    std::optional<unsigned> condition_code(Cursor& cursor, std::string_view prefix = "$fcc");
    bool comma(Assembler& as, Cursor& cursor);
    std::optional<Immediate> immediate(Assembler& as, Cursor& cursor);
    void compressed_instruction(Assembler& as, Statement& statement, std::string_view mnemonic);
    void compressed_frame(Assembler& as, Statement& statement, std::span<const Form> forms, unsigned size, bool save);
    void compressed_multiple(Assembler& as, Statement& statement, std::span<const Form> forms, unsigned size);
    void emit_compressed(Assembler& as, const compressed::Encoding& form, std::uint32_t word,
                         std::optional<PendingFixup> fixup, SourceLocation location,
                         std::optional<std::pair<std::uint32_t, std::uint16_t>> longer = {});
    void mark_compressed(Assembler& as);
    void switch_mode(Assembler& as, IsaMode mode);
    void compressed_nop(Assembler& as, IsaMode mode, unsigned size);
    // A 16-bit field's value: in range, or a fixup for a relocation
    // operator or a value that layout settles.
    bool sixteen(Assembler& as, const Immediate& value, std::int64_t minimum,
                 std::int64_t maximum, OperandValue& result);
    std::optional<std::int64_t> absolute(Assembler& as, Cursor& cursor, std::int64_t low,
                                         std::int64_t high, std::string_view what);

    // Emission. `append` places an instruction as GNU as does in the
    // current reorder mode.
    void append(Assembler& as, std::uint32_t word, const std::optional<PendingFixup>& fixup,
                const Effects& effects);
    void emit_word(Assembler& as, std::uint32_t word, const std::optional<PendingFixup>& fixup,
                   Emitted& placed);
    void emit_nops(Assembler& as, unsigned count);
    void insert_history(std::size_t first, std::size_t count, const Emitted& entry);
    // `jumped`: after an unconditional jump, which GNU as marks.
    void clear_history(bool jumped = false);
    void move_labels(Assembler& as);
    void start_noreorder(Assembler& as);
    void end_noreorder(Assembler& as);
    [[nodiscard]] int insns_between(const Effects& first, const Effects* second) const;
    [[nodiscard]] int nops_for(std::size_t ignore, const Emitted* history, const Effects* next) const;
    [[nodiscard]] int nops_for_sequence(std::size_t ignore, const Emitted* history,
                                        const Effects& older, const Effects& newer) const;
    [[nodiscard]] int nops_for_target(std::size_t ignore, const Emitted* history,
                                      const Effects& next) const;
    [[nodiscard]] bool can_swap(Assembler& as, const Effects& branch,
                                std::uint32_t word,
                                const std::optional<PendingFixup>& fixup) const;
    // -mfix-r5900: whether `word` ends a loop of six instructions or fewer.
    [[nodiscard]] bool short_loop(Assembler& as, std::uint32_t word,
                                  const std::optional<PendingFixup>& fixup) const;
    // -mfix-loongson3-llsc: the SYNC that GNU as puts before an
    // instruction.
    void fix_loongson3_llsc(Assembler& as, Sequence sequence);

    void use_gpr(unsigned number) {
        if (!model_.gnu) gpr_mask_ |= 1U << number;
    }
    void use_fpr(unsigned number, bool wide) {
        if (model_.gnu) return;
        cpr_mask_[1] |= 1U << number;
        // As LLVM MC does, a double marks both halves of its pair unless
        // the CPU has 64-bit FPRs (MIPS III or later) or the ABI uses them.
        if (wide && !model_.fr1 && !model_.isa64 && number < 31) {
            cpr_mask_[1] |= 1U << (number + 1);
        }
    }
    bool check_double(Assembler& as, unsigned number, SourceLocation location);
    // Single-precision arithmetic may name odd registers: GNU as's rule for
    // assembler input, the object's tag for compiler output.
    [[nodiscard]] bool odd_singles() const {
        if (!model_.gnu) return model_.odd_spreg;
        return (options_.architecture.odd_single || options_.fpr == FprMode::Fp64) &&
               options_.odd_spreg;
    }
    // An arithmetic operand: odd registers hold doubles only with 64-bit
    // FPRs and singles only where odd single-precision registers exist.
    bool check_operand(Assembler& as, unsigned number, bool wide, SourceLocation location);
    // `warn` reports a multi-instruction expansion under `.set nomacro`.
    void load_immediate(Assembler& as, unsigned target, std::int64_t value, bool wide,
                        SourceLocation location, bool warn = true);
    // Checks that a macro may use $at; false after a diagnostic.
    bool use_at(Assembler& as, SourceLocation location);
    // Whether the current architecture has the form.
    [[nodiscard]] bool available(const Form& form) const {
        const auto features = options_.architecture.features;
        if ((features & bit(Feature::EeFpu)) && std::ranges::any_of(form.entry->operands,
                [](const auto& op) { return wide_type(type_id(op)); })) return false;
        return (form.features == 0 || (form.features & features) != 0) &&
               (form.excludes & features) == 0;
    }
    // Whether operand texts, split at commas, have the shape of the form's
    // operands: their number, and registers where it has registers.
    [[nodiscard]] bool shape_matches(const ModelInstruction& entry,
                                     const std::vector<std::string_view>& operands) const;
    // Of several forms whose shape the operand texts have, the first whose
    // immediate operands, where their values are known now, take them;
    // otherwise the first. nullopt after a diagnostic.
    std::optional<const Form*> fitting_form(Assembler& as, const Cursor& cursor,
                                            const std::vector<const Form*>& candidates,
                                            const std::vector<std::string_view>& operands);
    std::optional<std::vector<OperandValue>> rsp_operands(
        Assembler& as, Cursor& cursor, const ModelInstruction& entry);
    std::optional<std::vector<OperandValue>> vu_operands(
        Assembler& as, Cursor& cursor, const ModelInstruction& entry, std::string_view suffix);
    // Parses the form's operands; nullopt after a diagnostic.
    std::optional<std::vector<OperandValue>> parse_operands(Assembler& as, Cursor& cursor,
                                                            const ModelInstruction& entry,
                                                            std::string_view mnemonic);
    bool parse_operand(Assembler& as, Cursor& cursor, const ModelInstruction& entry,
                       std::size_t index, std::string_view mnemonic, OperandValue& value);
    // Encodes and appends an instruction of the form; false after a
    // diagnostic.
    bool emit(Assembler& as, const Form& form, const std::vector<OperandValue>& values);
    void load_forms(std::string_view spelling) const {
        if (forms_.contains(spelling) || compressed_forms_.contains(spelling)) return;
        const auto& table = *model_registry().instruction_table(subtarget_.target().architecture);
        const auto& features = *subtarget_.target().subtargets;
        const auto group = table.forms.find(spelling);
        if (group == table.forms.end()) return;
        const auto& [mnemonic, indices] = *group;
        for (const auto index : indices) {
            const auto& spelled = table.entry(index);
            const auto encoded = spelled.is_alias() ? spelled.alias_entry : index;
            const auto& entry = table.entry(encoded);
            Form form{&spelled, &entry, 0, 0,
                      entry.encoded && !entry.compressed ? effect_plan(entry) : EffectPlan{}};
            for (const auto& name : entry.features) form.features |= feature_bit(features, name);
            // The assembler also accepts the word encodings on
            // pre-Release 2 CPUs that advertise standalone rotates.
            if (entry.mnemonic == "rotr" || entry.mnemonic == "rotrv")
                form.features |= bit(Feature::Rotate);
            for (const auto& name : entry.excludes) form.excludes |= feature_bit(features, name);
            auto& forms = entry.compressed ? compressed_forms_ : forms_;
            forms[mnemonic].push_back(std::move(form));
        }
        // Publish pointers only after both vectors for this spelling are complete.
        if (const auto found = forms_.find(mnemonic); found != forms_.end()) {
            for (const auto& form : found->second) {
                named_.emplace(form.spelled->name, &form);
                if (form.spelled == form.entry) encoded_forms_.emplace(form.entry, &form);
            }
        }
    }

    // The form of a shipped or model entry by name, as macros emit it.
    const Form& named(std::string_view name) const {
        if (!named_.contains(name))
            load_forms(model_registry().instruction_table(subtarget_.target().architecture)->mnemonic_for(name));
        return *named_.at(name);
    }
    // Expands an entry with `expands` or `otherwise`.
    void expand(Assembler& as, const ModelInstruction& entry, const std::vector<OperandValue>& values,
                SourceLocation location);
    [[nodiscard]] Effects effects_of(const Form& form, const std::vector<OperandValue>& values) const;
    void set_directive(Assembler& as, Statement& statement);
    void module_directive(Assembler& as, Statement& statement);
    // The architecture `mipsN` or `arch=NAME` selects; nullopt after a
    // diagnostic. `matched` is false when the option is neither.
    std::optional<Architecture> named_architecture(Assembler& as, std::string_view option,
                                                   SourceLocation location, bool& matched);
    // An option that .set and .module share, applied to `settings`.
    enum class OptionResult : std::uint8_t { Unknown, Handled, Architecture, Failed };
    OptionResult code_option(Assembler& as, std::string_view option, SourceLocation location,
                             Settings& settings);
    void end_procedure(Assembler& as, Statement& statement);
    // GNU as aligns a data directive's values and moves the labels before
    // them; the generic directive then emits the values.
    void align_data(Assembler& as, std::string_view name);
    void align_with_labels(Assembler& as, std::uint64_t alignment,
                           std::optional<std::uint8_t> fill,
                           const std::vector<SymbolId>& labels);

    // Whether a %got names a symbol of local binding: its REL addend is a
    // high part, which pairs with the %lo after it.
    [[nodiscard]] bool local_got(Assembler& as, const assembler::Fixup& fixup) const {
        const auto value = as.evaluate(fixup.expression, false, true);
        return value && value->add && local_symbol(as.symbol(*value->add));
    }
    [[nodiscard]] bool paired_high(const assembler::Relocation& relocation) const {
        const auto type = standard_relocation(relocation.type);
        return type == r_mips_hi16 ||
               (type == r_mips_got16 && local_got16_.contains(relocation.target.value));
    }
    // The PIC directives, which emit instructions.
    void put(Assembler& as, std::string_view name, std::initializer_list<std::int64_t> registers,
             std::optional<PendingFixup> fixup, SourceLocation location);
    void gp_stack_access(Assembler&, std::string_view, std::int64_t, std::int64_t,
                         std::int64_t, SourceLocation);
    void pic_directive(Assembler& as, std::string_view name, Statement& statement);
    // .gpword and the other relocated data directives.
    void relocated_data(Assembler& as, std::string_view name, Statement& statement);
    // GNU as's SVR4 PIC forms of `j` and `jal` to a symbol.
    void pic_jump(Assembler& as, bool call, Statement& statement);

    void divide_macro(Assembler&, Statement&, std::string_view);
    void address_macro(Assembler&, const Form*, std::vector<OperandValue>, bool pair = false);
    void gnu_attribute(Assembler&, Statement&);
    bool small_symbol(const Assembler&, const assembler::Symbol&) const;
    void expand_short_memory(Assembler& as, const Form& form, std::vector<OperandValue>& values);
    void pic_la(Assembler& as, Statement& statement, bool doubleword);
    void pic_address(Assembler& as, unsigned dest, unsigned base, ExpressionId address,
                     bool call, SourceLocation location);

    Model model_;
    const Subtarget& subtarget_;
    unsigned optimize_{2};
    unsigned small_data_limit_;
    bool explicit_limit_;
    Settings file_;
    Settings options_;
    std::vector<Settings> stack_;
    mutable std::unordered_map<std::string_view, std::vector<Form>> forms_;
    mutable std::unordered_map<std::string_view, std::vector<Form>> compressed_forms_;
    // Forms by entry name, and the form of each encoded entry.
    mutable std::unordered_map<std::string_view, const Form*> named_;
    mutable std::unordered_map<const ModelInstruction*, const Form*> encoded_forms_;
    bool noreorder_{};
    // GNU as's SVR4 PIC mode (`.abicalls`, `.option pic2`), and whether the
    // file is abicalls code at all, which `.option pic0` leaves on.
    bool pic_{};
    bool abicalls_{};
    // The register of `.cplocal`, and the save of `.cpsetup` that
    // `.cpreturn` restores: a stack offset or a register.
    unsigned gp_register_{28};
    // The `.cprestore` slot, which the o32 PIC `jal` macro reloads $gp
    // from, relative to the `.frame` register; `.ent` invalidates both.
    std::optional<std::int64_t> cprestore_offset_;
    bool cprestore_valid_{};
    unsigned frame_register_{29};
    bool frame_valid_{};
    std::optional<std::int64_t> cpreturn_offset_;
    std::optional<unsigned> cpreturn_register_;
    // The targets of %got relocations of local symbols.
    mutable std::unordered_set<std::uint32_t> local_got16_;
    // The GOT load and its two possible tails, selected before layout.
    struct PicAddress {
        ExpressionId address;
        assembler::SectionId section;
        std::uint32_t load_fragment;
        std::size_t load_fixup;
        PendingFixup local_load;
        std::uint32_t local_tail;
        std::uint32_t external_tail;
    };
    std::vector<PicAddress> pic_addresses_;
    struct SmallAddress {
        SymbolId symbol;
        assembler::SectionId section;
        std::uint32_t short_form;
        std::uint32_t long_form;
        std::optional<SourceLocation> macro_warning{};
        bool short_multiple{};
    };
    std::vector<SmallAddress> small_addresses_;
    bool trap_{};
    std::map<unsigned, std::vector<std::uint8_t>> attributes_;
    std::optional<unsigned> attribute_fp_;
    bool nan2008_{};
    // Code or a .set directive appeared, after which .module may not.
    bool started_{};
    std::uint32_t compressed_flags_{};
    std::uint32_t compressed_ases_{};
    compressed::Slot compressed_slot_{};
    unsigned compressed_branch_size_{};
    std::map<std::uint32_t, IsaMode> last_code_mode_;
    // .module or a command option gave these file-level settings, which an
    // ISA selected later leaves as they are.
    bool gp_explicit_{};
    bool fp_explicit_{};
    bool odd_spreg_explicit_{};
    // Data directives align their values (`.align 0` turns this off until
    // the next section change).
    bool auto_align_{true};
    std::uint32_t gpr_mask_{};
    std::array<std::uint32_t, 4> cpr_mask_{};
    unsigned emitted_{};
    std::array<Emitted, history_size + llsc_range> history_{};
    // Labels defined since the last instruction.
    std::vector<SymbolId> labels_;
    // The instruction being assembled names its FPR as `$N`.
    bool numeric_fpr_{};
    // A .file directive appeared.
    bool file_seen_{};
    // Nops `.set noreorder` added for hazards of earlier instructions, which
    // later instructions may not need: their fragment and counts as GNU as
    // keeps them.
    struct TentativeNops {
        assembler::SectionId section{};
        std::uint32_t fragment{};
        unsigned holds{};
        unsigned required{};
        unsigned since{};
    };
    std::optional<TentativeNops> tentative_;
    // Procedure description from .ent/.frame/.mask/.fmask for .pdr.
    struct Procedure {
        std::optional<assembler::SymbolId> symbol;
        std::uint32_t gpr_mask{};
        std::int64_t gpr_offset{};
        std::uint32_t fpr_mask{};
        std::int64_t fpr_offset{};
        std::int64_t frame_offset{};
        unsigned frame_register{};
        unsigned return_register{};
    } procedure_;
};

std::optional<unsigned> MipsTarget::gpr(Assembler& as, Cursor& cursor) {
    cursor.skip_space();
    const auto location = cursor.location();
    if (!cursor.consume("$")) {
        as.error(location, "expected a general register");
        return std::nullopt;
    }
    const auto rest = cursor.rest();
    std::size_t end = 0;
    while (end < rest.size() && (std::isalnum(static_cast<unsigned char>(rest[end])) != 0)) ++end;
    const auto name = rest.substr(0, end);
    const auto number = gpr_number(name, model_.new_abi);
    if (!number) {
        if (model_.new_abi && (name == "t4" || name == "t5" || name == "t6" || name == "t7")) {
            as.error(location, "register $" + std::string(name) +
                                   " does not exist in the " + (model_.elf64 ? "n64" : "n32") +
                                   " ABI; use $12-$15 or $t0-$t3");
        } else {
            as.error(location, "unknown general register '$" + std::string(name) + "'");
        }
        return std::nullopt;
    }
    cursor.set_position(cursor.position() + end);
    if (*number == 1 && options_.at) {
        as.warning(location, "used $at without \".set noat\"");
    }
    return number;
}

std::optional<unsigned> MipsTarget::fpr(Assembler& as, Cursor& cursor, bool numeric) {
    cursor.skip_space();
    const auto location = cursor.location();
    const auto rest = cursor.rest();
    std::size_t start = 0;
    if (rest.starts_with("$f") && !rest.starts_with("$fp") && !rest.starts_with("$fcc")) {
        start = 2;
    } else if (numeric && rest.size() > 1 && rest[0] == '$' && rest[1] >= '0' && rest[1] <= '9') {
        start = 1;
    }
    if (start != 0) {
        std::size_t end = start;
        while (end < rest.size() && rest[end] >= '0' && rest[end] <= '9') ++end;
        const bool whole = end == rest.size() ||
                           std::isalnum(static_cast<unsigned char>(rest[end])) == 0;
        if (const auto number = small_number(rest.substr(start, end - start), 31); number && whole) {
            cursor.set_position(cursor.position() + end);
            numeric_fpr_ = start == 1;
            return number;
        }
    }
    as.error(location, "expected a floating-point register");
    return std::nullopt;
}

std::optional<unsigned> MipsTarget::condition_code(Cursor& cursor, std::string_view prefix) {
    cursor.skip_space();
    const auto rest = cursor.rest();
    const auto digit = prefix.size();
    if (!rest.starts_with(prefix) || rest.size() <= digit || rest[digit] < '0' || rest[digit] > '7' ||
        (rest.size() > digit + 1 && std::isalnum(static_cast<unsigned char>(rest[digit + 1])) != 0)) {
        return std::nullopt;
    }
    cursor.set_position(cursor.position() + digit + 1);
    return static_cast<unsigned>(rest[digit] - '0');
}

bool MipsTarget::comma(Assembler& as, Cursor& cursor) {
    if (cursor.consume(",")) return true;
    as.error(cursor.location(), "expected ','");
    return false;
}

std::optional<Immediate> MipsTarget::immediate(Assembler& as, Cursor& cursor) {
    cursor.skip_space();
    Immediate result;
    result.location = cursor.location();
    if (cursor.peek() == '%') {
        // An operator, or %hi or %lo of %neg(%gp_rel(...)).
        std::vector<std::string> names;
        while (cursor.peek() == '%') {
            cursor.consume("%");
            const auto name = cursor.identifier();
            if (!name || !cursor.consume("(")) {
                as.error(result.location, "expected a relocation operator such as %lo(symbol)");
                return std::nullopt;
            }
            names.emplace_back(*name);
            cursor.skip_space();
        }
        static constexpr std::pair<std::string_view, std::uint16_t> operators[] = {
            {"pcrel_hi", fixup_pchi16}, {"pcrel_lo", fixup_pclo16},
            {"hi", fixup_hi16},          {"lo", fixup_lo16},
            {"gp_rel", fixup_gprel16},   {"higher", fixup_higher},
            {"highest", fixup_highest},  {"got", fixup_got16},
            {"call16", fixup_call16},    {"got_disp", fixup_got_disp},
            {"got_page", fixup_got_page}, {"got_ofst", fixup_got_ofst},
            {"got_hi", fixup_got_hi16},  {"got_lo", fixup_got_lo16},
            {"call_hi", fixup_call_hi16}, {"call_lo", fixup_call_lo16},
            {"tlsgd", fixup_tls_gd},     {"tlsldm", fixup_tls_ldm},
            {"dtprel_hi", fixup_dtprel_hi16}, {"dtprel_lo", fixup_dtprel_lo16},
            {"gottprel", fixup_gottprel}, {"tprel_hi", fixup_tprel_hi16},
            {"tprel_lo", fixup_tprel_lo16},
        };
        if (names.size() == 3 && (names[0] == "hi" || names[0] == "lo") &&
            names[1] == "neg" && names[2] == "gp_rel") {
            if (!model_.new_abi) {
                as.error(result.location, "%neg(%gp_rel(...)) needs an n32 or n64 object");
                return std::nullopt;
            }
            result.relocation = names[0] == "hi" ? fixup_gp_disp_hi16 : fixup_gp_disp_lo16;
        } else if (names.size() == 1) {
            for (const auto& [name, kind] : operators) {
                if (names[0] == name) result.relocation = kind;
            }
        }
        if (!result.relocation) {
            std::string spelled = "%" + names.back();
            for (auto name = names.rbegin() + 1; name != names.rend(); ++name) {
                spelled = "%" + *name + "(" + spelled + ")";
            }
            as.error(result.location, "relocation operator " + spelled + " is not supported");
            return std::nullopt;
        }
        const auto expression = as.parse_expression(cursor);
        if (!expression) return std::nullopt;
        for (std::size_t index = 0; index < names.size(); ++index) {
            if (!cursor.consume(")")) {
                as.error(cursor.location(), "expected ')'");
                return std::nullopt;
            }
        }
        result.expression = *expression;
        return result;
    }
    const auto expression = as.parse_expression(cursor);
    if (!expression) return std::nullopt;
    result.expression = *expression;
    return result;
}

bool MipsTarget::sixteen(Assembler& as, const Immediate& value, std::int64_t minimum,
                         std::int64_t maximum, OperandValue& result) {
    if (value.relocation) {
        result.fixup = PendingFixup{*value.relocation, value.expression, value.location};
        return true;
    }
    if (const auto number = as.absolute_now(value.expression)) {
        if (*number < minimum || *number > maximum) {
            as.error(value.location, "immediate " + std::to_string(*number) +
                                         " is out of range [" + std::to_string(minimum) + ", " +
                                         std::to_string(maximum) + "]");
            return false;
        }
        result.value = *number;
        return true;
    }
    result.fixup = PendingFixup{minimum < 0 ? fixup_signed16 : fixup_unsigned16,
                                value.expression, value.location};
    return true;
}

std::optional<std::int64_t> MipsTarget::absolute(Assembler& as, Cursor& cursor, std::int64_t low,
                                                 std::int64_t high, std::string_view what) {
    cursor.skip_space();
    const auto location = cursor.location();
    const auto value = as.parse_absolute(cursor);
    if (!value) return std::nullopt;
    if (*value < low || *value > high) {
        as.error(location, std::string(what) + " " + std::to_string(*value) +
                               " is out of range [" + std::to_string(low) + ", " +
                               std::to_string(high) + "]");
        return std::nullopt;
    }
    return value;
}

// ---------------------------------------------------------------------------
// Reorder mode, after GNU as: hazard nops before an instruction, and a
// branch's delay slot filled with the instruction before it when they can
// trade places, else with a nop.

int MipsTarget::insns_between(const Effects& first, const Effects* second) const {
    using namespace effect;
    const auto earlier = first.flags;
    const auto later = second ? second->flags : any;
    const auto& lock = options_.architecture.interlocks;
    if (!lock.hilo) {
        if ((earlier & read_lo) != 0 && (later & write_lo) != 0) return 2;
        if ((earlier & read_hi) != 0 && (later & write_hi) != 0) return 2;
    }
    if ((earlier & (coprocessor_move | coprocessor_load)) && (later & command) &&
        !lock.transfer && (second || subtarget_.hazard_stages().contains("cp2-write"))) return 2;
    // Coprocessor 0 moves have a load's delay; FPU moves their own.
    const bool move_locked = (earlier & cp0) != 0 ? lock.load : lock.transfer;
    if ((!lock.load && (earlier & load_memory) != 0) ||
        (!move_locked && (earlier & load_coprocessor) != 0)) {
        if (!second || (second->gpr_read & first.gpr_write) != 0) return 1;
    } else if ((!move_locked && (earlier & coprocessor_move) != 0) ||
               (!lock.load && (earlier & coprocessor_load) != 0)) {
        if (first.fpr_write != 0) {
            if (!second || (first.fpr_write & second->fpr_read) != 0) return 1;
        } else {
            if ((earlier & write_condition) != 0 && (later & read_condition) != 0) return 2;
            if ((later & coprocessor) != 0) return 1;
        }
    } else if (!lock.compare && (earlier & cp0) == 0 && (earlier & write_condition) != 0 &&
               (later & read_condition) != 0) {
        return 1;
    }
    return 0;
}

int MipsTarget::nops_for(std::size_t ignore, const Emitted* history, const Effects* next) const {
    int nops = 0;
    for (std::size_t index = ignore; index < max_delay_nops; ++index) {
        nops = std::max(nops, insns_between(history[index].effects, next) - static_cast<int>(index));
    }
    return nops;
}

int MipsTarget::nops_for_sequence(std::size_t ignore, const Emitted* history,
                                  const Effects& older, const Effects& newer) const {
    std::array<Emitted, history_size> buffer{};
    buffer[0].effects = newer;
    buffer[1].effects = older;
    std::copy(history, history + history_size - 2, buffer.begin() + 2);
    return nops_for(ignore, buffer.data(), nullptr);
}

int MipsTarget::nops_for_target(std::size_t ignore, const Emitted* history,
                                const Effects& next) const {
    int nops = nops_for(ignore, history, &next);
    if ((next.flags & effect::delayed) != 0) {
        nops = std::max(nops, nops_for_sequence(ignore != 0 ? ignore + 2 : 0, history, next, {}));
    }
    return nops;
}

bool MipsTarget::can_swap(Assembler& as, const Effects& branch, std::uint32_t word,
                          const std::optional<PendingFixup>& fixup) const {
    using namespace effect;
    const auto& previous = history_[0];
    if (optimize_ < 2 || !options_.move || previous.fixed || history_[1].noreorder ||
        !labels_.empty() || !previous.placed) {
        return false;
    }
    if (subtarget_.has_feature(Feature::FixR5900) && short_loop(as, word, fixup)) return false;
    // The previous instruction must end the current fragment.
    const auto& section = as.section(as.current_section());
    if (!(previous.section == as.current_section()) ||
        previous.fragment + 1 != section.fragments.size() ||
        section.fragments.back().kind != assembler::Fragment::Kind::Data ||
        previous.offset + 4 != section.fragments.back().bytes.size()) {
        return false;
    }
    const auto& before = previous.effects;
    if ((before.flags & no_delay_slot) != 0) return false;
    // The branch would take a compact branch's forbidden slot.
    if ((history_[1].effects.flags & forbidden_slot) != 0) return false;
    if (nops_for(0, history_.data() + 1, &branch) > 0) return false;
    if (nops_for_sequence(0, history_.data() + 1, branch, before) > 0) return false;
    if ((branch.gpr_read & before.gpr_write) != 0 || (branch.fpr_read & before.fpr_write) != 0 ||
        (branch.gpr_write & before.gpr_write) != 0 || (branch.gpr_write & before.gpr_read) != 0) {
        return false;
    }
    if (((branch.flags & read_condition) != 0 && (before.flags & write_condition) != 0) ||
        ((branch.flags & write_condition) != 0 && (before.flags & read_condition) != 0)) {
        return false;
    }
    return true;
}

// GNU as's rule: a conditional branch back to a label of the same fragment
// at most 20 bytes before it, with no branch and no history an unconditional
// jump cleared in between, ends a short loop.
bool MipsTarget::short_loop(Assembler& as, std::uint32_t word,
                            const std::optional<PendingFixup>& fixup) const {
    if (!fixup || fixup->kind != fixup_branch16) return false;
    // beq $0,$0 and bgez $0 are b, bgezal $0 is bal.
    const auto high = word & 0xffff0000U;
    if (high == 0x10000000U || high == 0x04010000U || high == 0x04110000U) return false;
    const auto& target = as.expression(fixup->expression);
    if (target.kind != assembler::Expression::Kind::Symbol) return false;
    const auto& symbol = as.symbol(target.symbol);
    const auto& section = as.section(as.current_section());
    if (!symbol.section || !(*symbol.section == as.current_section()) ||
        symbol.fragment + 1 != section.fragments.size()) {
        return false;
    }
    const auto distance = static_cast<std::int64_t>(section.fragments.back().bytes.size()) -
                          static_cast<std::int64_t>(symbol.offset);
    if (distance > 20) return false;
    for (std::int64_t index = 0; index < distance / 4; ++index) {
        const auto& entry = history_[static_cast<std::size_t>(index)];
        if (entry.cleared || (entry.effects.flags & effect::delayed) != 0) return false;
    }
    return true;
}

// GNU as puts a SYNC before an LL/LLD and at a forward local exit.
// A backward exit to before the LL/LLD instead puts a SYNC before SC/SCD.
void MipsTarget::fix_loongson3_llsc(Assembler& as, Sequence sequence) {
    const auto sync = [&](std::size_t history_index = 0) {
        const auto& form = named("sync");
        const auto word = static_cast<std::uint32_t>(form.entry->fixed_bits);
        Emitted entry;
        entry.effects = effects_of(form, {});
        entry.sequence = Sequence::Sync;
        emit_word(as, word, {}, entry);
        insert_history(history_index, 1, entry);
    };
    const auto forward_exit = [&] {
        for (std::size_t store = 0; store < history_.size(); ++store) {
            if (history_[store].sequence != Sequence::StoreConditional) continue;
            for (std::size_t index = store + 1; index < history_.size(); ++index) {
                const auto& entry = history_[index];
                if (entry.sequence == Sequence::LoadLinked) break;
                if ((entry.effects.flags & effect::delayed) != 0 && entry.target &&
                    std::find(labels_.begin(), labels_.end(), *entry.target) != labels_.end()) {
                    return true;
                }
            }
        }
        return false;
    };
    const bool local_label = !labels_.empty() && as.symbol(labels_.back()).temporary;
    if (local_label && sequence != Sequence::Sync) {
        if (forward_exit()) sync();
    } else if (sequence == Sequence::StoreConditional) {
        const auto last = history_.size() - 1;
        for (std::size_t branch = 0; branch < last; ++branch) {
            const auto& entry = history_[branch];
            if (entry.sequence == Sequence::LoadLinked) break;
            if ((entry.effects.flags & effect::delayed) == 0 || !entry.target) continue;
            auto index = branch + 1;
            while (index < last && history_[index].sequence != Sequence::LoadLinked) ++index;
            for (; index < last; ++index) {
                if (history_[index].label == entry.target &&
                    history_[index + 1].sequence != Sequence::Sync) {
                    // Emit at SC and record the barrier at the exit in the
                    // history, as GNU as does for multiple branches.
                    sync(++index);
                }
            }
        }
    }
    if (sequence == Sequence::LoadLinked && history_[0].sequence != Sequence::Sync) sync();
}

void MipsTarget::insert_history(std::size_t first, std::size_t count, const Emitted& entry) {
    auto index = subtarget_.has_feature(Feature::FixLoongson3Llsc)
        ? history_.size() : history_size;
    while (index-- > first) {
        history_[index] = index >= first + count ? history_[index - count] : entry;
    }
}

void MipsTarget::clear_history(bool jumped) {
    tentative_.reset();
    Emitted placeholder;
    placeholder.cleared = jumped;
    history_.fill(placeholder);
    labels_.clear();
}

void MipsTarget::move_labels(Assembler& as) {
    for (const auto label : labels_) as.move_label(label);
}

void MipsTarget::emit_nops(Assembler& as, unsigned count) {
    static constexpr std::array<std::uint8_t, 4> nop{};
    for (unsigned index = 0; index < count; ++index) as.emit_padding(nop);
}

void MipsTarget::emit_word(Assembler& as, std::uint32_t word,
                           const std::optional<PendingFixup>& fixup, Emitted& placed) {
    if (as.options().debug_lines) as.begin_instruction();
    if (fixup) as.add_fixup(FixupKind{fixup->kind}, fixup->expression, fixup->location);
    as.emit_integer(word, 4);
    const auto& section = as.section(as.current_section());
    placed.placed = true;
    placed.section = as.current_section();
    placed.fragment = static_cast<std::uint32_t>(section.fragments.size() - 1);
    placed.offset = section.fragments.back().bytes.size() - 4;
    placed.has_fixup = fixup.has_value();
    ++emitted_;
}

void MipsTarget::append(Assembler& as, std::uint32_t word,
                        const std::optional<PendingFixup>& fixup, const Effects& effects) {
    using namespace effect;
    started_ = true;
    if (!last_code_mode_.empty()) {
        if (const auto mode = last_code_mode_.find(as.current_section().value); mode != last_code_mode_.end())
            mode->second = IsaMode::Standard;
    }
    if (model_.gnu) {
        gpr_mask_ |= effects.gpr_read | effects.gpr_write;
        cpr_mask_[1] |= effects.fpr_read | effects.fpr_write;
    }
    const unsigned major = word >> 26U;
    const auto sequence = major == 0x30 || major == 0x34   ? Sequence::LoadLinked
                          : major == 0x38 || major == 0x3c ? Sequence::StoreConditional
                          : (word & 0xfc00003fU) == 0x0000000fU ? Sequence::Sync
                                                                : Sequence::None;
    const bool fix_llsc = subtarget_.has_feature(Feature::FixLoongson3Llsc);
    const auto label = fix_llsc && !labels_.empty() ? std::optional{labels_.back()} : std::nullopt;
    // GNU as applies the fix in either reorder mode.
    if (fix_llsc) fix_loongson3_llsc(as, sequence);
    if (!options_.noreorder) {
        // A control transfer never takes a conditional compact branch's
        // forbidden slot.
        if ((history_[0].effects.flags & forbidden_slot) != 0 &&
            (effects.flags & transfer) != 0) {
            emit_nops(as, 1);
            insert_history(0, 1, Emitted{});
            move_labels(as);
        }
        const int nops = optimize_ == 0 ? nops_for(0, history_.data(), nullptr)
                                        : nops_for_target(0, history_.data(), effects);
        if (nops > 0) {
            emit_nops(as, static_cast<unsigned>(nops));
            insert_history(0, static_cast<std::size_t>(nops), Emitted{});
            move_labels(as);
        }
    } else if (tentative_) {
        // An instruction after `.set noreorder` decides how many of its
        // tentative nops the earlier hazards need.
        const int nops = nops_for_target(tentative_->since, history_.data(), effects);
        tentative_->required = std::max(tentative_->required, static_cast<unsigned>(nops));
        if (tentative_->holds == tentative_->required) {
            insert_history(tentative_->since, tentative_->holds, Emitted{});
            tentative_.reset();
        } else {
            auto& bytes = as.section(tentative_->section).fragments[tentative_->fragment].bytes;
            bytes.resize(bytes.size() - 4);
            --tentative_->holds;
            ++tentative_->since;
        }
    }
    Emitted entry;
    entry.effects = effects;
    entry.fixed = options_.noreorder;
    entry.noreorder = options_.noreorder;
    entry.sequence = sequence;
    entry.label = label;
    if (fixup && (fixup->kind == fixup_branch16 || (fix_llsc && fixup->kind == fixup_jump26))) {
        const auto& target = as.expression(fixup->expression);
        if (target.kind == assembler::Expression::Kind::Symbol) entry.target = target.symbol;
    }
    const bool branch = (effects.flags & delayed) != 0;
    if (!options_.noreorder && branch && (effects.flags & likely) == 0 &&
        can_swap(as, effects, word, fixup)) {
        // The previous instruction moves into the delay slot, with its fixup.
        auto delay = history_[0];
        auto& fragment = as.section(as.current_section()).fragments.back();
        std::optional<assembler::Fixup> moved;
        if (delay.has_fixup) {
            moved = fragment.fixups.back();
            fragment.fixups.pop_back();
        }
        const auto previous_word = static_cast<std::uint32_t>(
            as.read_integer(std::span<const std::uint8_t>(fragment.bytes).subspan(delay.offset, 4)));
        fragment.bytes.resize(delay.offset);
        emit_word(as, word, fixup, entry);
        if (moved) {
            // The fixups stay in the order they were created.
            moved->offset = static_cast<std::uint32_t>(fragment.bytes.size());
            fragment.fixups.insert(fragment.fixups.end() - (fixup ? 1 : 0), *moved);
        }
        as.emit_padding(std::array<std::uint8_t, 4>{});
        as.write_integer(std::span<std::uint8_t>(fragment.bytes).subspan(fragment.bytes.size() - 4, 4),
                         previous_word);
        delay.offset = fragment.bytes.size() - 4;
        delay.fixed = true;
        history_[0] = entry;
        insert_history(0, 1, delay);
    } else {
        emit_word(as, word, fixup, entry);
        insert_history(0, 1, entry);
        if (!options_.noreorder && branch) {
            emit_nops(as, 1);
            insert_history(0, 1, Emitted{});
        }
    }
    // After an unconditional jump and its delay slot nothing earlier
    // reaches the next instruction.
    if ((history_[1].effects.flags & delayed) != 0 &&
        (history_[1].effects.flags & effect::unconditional) != 0) {
        clear_history(true);
    }
    labels_.clear();
}

void MipsTarget::flush(Assembler& as) {
    if (options_.mode != IsaMode::Standard) {
        compressed_slot_ = compressed::Slot::None;
        labels_.clear();
        return;
    }
    if (!options_.noreorder) {
        // Whatever follows may transfer control.
        int nops = (history_[0].effects.flags & effect::forbidden_slot) != 0 ? 1 : 0;
        nops = std::max(nops, nops_for(0, history_.data(), nullptr));
        if (nops > 0) {
            emit_nops(as, static_cast<unsigned>(nops));
            move_labels(as);
        }
    }
    clear_history();
}

void MipsTarget::start_noreorder(Assembler& as) {
    for (auto& entry : history_) entry.fixed = true;
    const int nops = nops_for(0, history_.data(), nullptr);
    if (nops > 0) {
        auto& section = as.section(as.current_section());
        // The nops get a fragment of their own so later instructions can
        // drop the ones they do not need.
        if (optimize_ != 0) {
            assembler::Fragment fragment;
            fragment.subsection = section.fragments.back().subsection;
            section.fragments.push_back(std::move(fragment));
            tentative_ = TentativeNops{as.current_section(),
                                       static_cast<std::uint32_t>(section.fragments.size() - 1),
                                       static_cast<unsigned>(nops), 0, 0};
        }
        emit_nops(as, static_cast<unsigned>(nops));
        if (optimize_ != 0) {
            assembler::Fragment fragment;
            fragment.subsection = section.fragments.back().subsection;
            section.fragments.push_back(std::move(fragment));
        }
        move_labels(as);
    }
    labels_.clear();
}

void MipsTarget::end_noreorder(Assembler& as) {
    if (!tentative_) return;
    // Settle on the nops the instructions so far needed.
    auto& bytes = as.section(tentative_->section).fragments[tentative_->fragment].bytes;
    bytes.resize(bytes.size() - std::size_t{tentative_->holds - tentative_->required} * 4);
    insert_history(tentative_->since, tentative_->required, Emitted{});
    tentative_.reset();
}

bool MipsTarget::check_operand(Assembler& as, unsigned number, bool wide,
                               SourceLocation location) {
    if (wide) return check_double(as, number, location);
    if (odd_singles() || (number & 1U) == 0) return true;
    as.error(location, "a single-precision operation needs an even register without odd "
                       "single-precision registers, not $f" + std::to_string(number));
    return false;
}

bool MipsTarget::check_double(Assembler& as, unsigned number, SourceLocation location) {
    if ((model_.gnu ? options_.fpr == FprMode::Fp64 : model_.fr1) || (number & 1U) == 0) return true;
    as.error(location, "a double-precision value needs an even register with 32-bit FPRs, not $f" +
                           std::to_string(number));
    return false;
}

bool MipsTarget::use_at(Assembler& as, SourceLocation location) {
    if (!options_.at) {
        as.error(location, "this macro needs $at, which \".set noat\" reserves");
        return false;
    }
    if (!options_.macro) {
        as.warning(location, "macro instruction expanded into multiple instructions");
    }
    return true;
}

void MipsTarget::load_immediate(Assembler& as, unsigned target, std::int64_t value, bool wide,
                                SourceLocation location, bool warn) {
    // LLVM MC's expansion of li and dli, which GNU as matches for every
    // 32-bit value, with the table's instructions.
    const auto start = emitted_;
    const auto t = static_cast<std::int64_t>(target);
    const auto put = [&](std::string_view name, std::initializer_list<std::int64_t> operands) {
        std::vector<OperandValue> values;
        for (const auto operand : operands) {
            OperandValue item;
            item.value = operand;
            item.location = location;
            values.push_back(item);
        }
        (void)emit(as, named(name), values);
    };
    const auto addiu = [&](std::int64_t immediate) {
        put("addiu", {t, 0, static_cast<std::int16_t>(immediate & 0xffff)});
    };
    const auto ori_zero = [&](std::uint64_t immediate) {
        put("ori", {t, 0, static_cast<std::int64_t>(immediate & 0xffffU)});
    };
    const auto ori = [&](std::uint64_t immediate) {
        put("ori", {t, t, static_cast<std::int64_t>(immediate & 0xffffU)});
    };
    const auto lui = [&](std::uint64_t immediate) {
        put("lui", {t, static_cast<std::int64_t>(immediate & 0xffffU)});
    };
    const auto dsll = [&](unsigned amount) { put("dsll", {t, t, amount}); };
    const std::function<void(std::int64_t, bool)> load = [&](std::int64_t number, bool word) {
        if (word) number = static_cast<std::int32_t>(static_cast<std::uint32_t>(number));
        const auto unsigned_number = static_cast<std::uint64_t>(number);
        if (is_int16(number)) {
            addiu(number);
            return;
        }
        if (is_uint16(number)) {
            ori_zero(unsigned_number);
            return;
        }
        const bool is_int32 = number >= std::numeric_limits<std::int32_t>::min() &&
                              number <= std::numeric_limits<std::int32_t>::max();
        if (is_int32 || unsigned_number <= 0xffffffffU) {
            const auto high = (unsigned_number >> 16U) & 0xffffU;
            const auto low = unsigned_number & 0xffffU;
            if (!word && !is_int32) {
                if (unsigned_number == 0xffffffffU) {
                    lui(0xffff);
                    put("dsrl32", {t, t, 0});
                    return;
                }
                ori_zero(high);
                dsll(16);
                if (low != 0) ori(low);
                return;
            }
            lui(high);
            if (low != 0) ori(low);
            return;
        }
        const auto width = static_cast<unsigned>(std::bit_width(unsigned_number));
        const auto trailing = width - 16;
        if (((unsigned_number >> trailing) << trailing) == unsigned_number &&
            static_cast<unsigned>(std::countr_zero(unsigned_number)) >= trailing) {
            ori_zero((unsigned_number >> trailing) & 0xffffU);
            dsll(trailing);
            return;
        }
        load(static_cast<std::int64_t>(unsigned_number >> 32U), true);
        unsigned carried = 16;
        for (int bit = 16; bit >= 0; bit -= 16) {
            const auto chunk = (unsigned_number >> static_cast<unsigned>(bit)) & 0xffffU;
            if (chunk != 0) {
                dsll(carried);
                ori(chunk);
                carried = 0;
            }
            carried += 16;
        }
        carried -= 16;
        if (carried != 0) dsll(carried);
    };
    if (!wide) {
        const auto unsigned_value = static_cast<std::uint64_t>(value);
        if (!(value >= std::numeric_limits<std::int32_t>::min() &&
              value <= std::numeric_limits<std::int32_t>::max()) &&
            unsigned_value > 0xffffffffU) {
            as.error(location, "li needs a 32-bit immediate; use dli for 64-bit values");
            return;
        }
    }
    load(value, !wide);
    if (warn && !options_.macro && emitted_ - start > 1) {
        as.warning(location, "macro instruction expanded into multiple instructions");
    }
}

// The operand texts of a statement, split at the commas outside
// parentheses and quoted names.
std::vector<std::string_view> split_operands(std::string_view text) {
    const auto trim = [](std::string_view item) {
        while (!item.empty() && (item.front() == ' ' || item.front() == '\t')) item.remove_prefix(1);
        while (!item.empty() && (item.back() == ' ' || item.back() == '\t' || item.back() == '\r')) {
            item.remove_suffix(1);
        }
        return item;
    };
    std::vector<std::string_view> result;
    text = trim(text);
    if (text.empty()) return result;
    int depth = 0;
    bool quoted = false;
    std::size_t start = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char c = text[index];
        if (c == '"') quoted = !quoted;
        else if (quoted) continue;
        else if (c == '(' || c == '[') ++depth;
        else if (c == ')' || c == ']') --depth;
        else if (c == ',' && depth == 0) {
            result.push_back(trim(text.substr(start, index - start)));
            start = index + 1;
        }
    }
    result.push_back(trim(text.substr(start)));
    return result;
}

// Bits 2..4 name a matrix. Bit 5 transposes a vector and bit 6
// selects its other possible start within the row or column.
std::optional<unsigned> vfpu_register(std::string_view type, std::string_view name) {
    if (name.size() != 4 || name[1] < '0' || name[1] > '7' ||
        name[2] < '0' || name[2] > '3' || name[3] < '0' || name[3] > '3') return {};
    const unsigned group = 4U * static_cast<unsigned>(name[1] - '0');
    unsigned column = static_cast<unsigned>(name[2] - '0');
    unsigned row = static_cast<unsigned>(name[3] - '0');
    if (type == "vs") {
        if (name.front() != 's') return {};
        return group + column + row * 32;
    }
    const bool matrix = type.size() == 3;
    const bool transpose = name.front() == (matrix ? 'e' : 'r');
    if (!transpose && name.front() != (matrix ? 'm' : 'c')) return {};
    if (transpose) std::swap(column, row);
    const unsigned length = type.back() == 'q' ? 4 : type.back() == 't' ? 3 : 2;
    if (row && row != 4 - length) return {};
    if (matrix && column + length > 4) return {};
    return group + column + (transpose != (type[1] == 'e') ? 32 : 0) + (row ? 64 : 0);
}

// Ties go to even. Not every host compiler has a binary16 type.
unsigned binary16(float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const auto sign = bits >> 16 & 0x8000;
    const auto magnitude = bits & 0x7fffffff;
    if (magnitude > 0x7f800000) return sign | 0x7e00;
    if (magnitude >= 0x47800000) return sign | 0x7c00;
    const auto exponent = magnitude >> 23;
    const auto shift = exponent < 113 ? 126 - exponent : 13;
    if (shift > 24) return sign;
    const auto digits = exponent < 113 ? (magnitude & 0x7fffff) | 0x800000 : magnitude - (112U << 23);
    const auto kept = digits >> shift;
    const auto rest = digits & ((1U << shift) - 1);
    const auto tie = 1U << (shift - 1);
    return sign | (kept + (rest > tie || (rest == tie && (kept & 1))));
}

std::optional<unsigned> vfpu_list(OperandTypeId id, std::string_view text) {
    if (!text.ends_with(']')) return {};
    const auto lanes = split_operands(text.substr(1, text.size() - 2));
    if (lanes.empty() || lanes.size() > 4) return {};
    unsigned bits = 0;
    std::optional<unsigned> cosine, sine;
    for (unsigned i = 0; i < lanes.size(); ++i) {
        auto lane = lanes[i];
        if (id == OperandTypeId::VectorMask) {
            if (lane == "m") bits |= 1U << (i + 8);
            else if (lane == "0:1" || lane == "[0:1]") bits |= 1U << (2 * i);
            else if (lane == "-1:1" || lane == "[-1:1]") bits |= 3U << (2 * i);
            else if (!lane.empty() && lane != "0") return {};
            continue;
        }
        const bool negative = lane.starts_with('-');
        if (negative) lane.remove_prefix(1);
        if (id == OperandTypeId::VectorRotation) {
            if (lane == "c" && !negative && !cosine) cosine = i;
            else if (lane == "s") {
                if (sine && negative != ((bits & 16) != 0)) return {};
                if (negative) bits |= 16;
                sine = i;
            } else if (lane != "0" || negative) return {};
            continue;
        }
        if (negative) bits |= 1U << (i + 16);
        if (lane.size() == 3 && lane.front() == '|' && lane.back() == '|') {
            bits |= 1U << (i + 8);
            lane = lane.substr(1, 1);
        }
        const auto index = std::string_view("xyzw").find(lane);
        if (lane.size() == 1 && index != lane.npos) {
            bits |= static_cast<unsigned>(index) << (2 * i);
        } else {
            constexpr std::string_view constants[] = {"0","1","2","1/2","3","1/3","1/4","1/6"};
            const auto found = std::ranges::find(constants, lane);
            if (found == std::end(constants)) return {};
            const auto value = static_cast<unsigned>(found - constants);
            bits |= 1U << (i + 12);
            bits |= (value & 3) << (2 * i);
            bits |= (value >> 2) << (i + 8);
        }
    }
    if (id == OperandTypeId::VectorRotation) {
        const auto c = cosine.value_or(static_cast<unsigned>(lanes.size()));
        auto s = sine.value_or(static_cast<unsigned>(lanes.size()));
        if (s >= 4 || c >= 4) return {};
        const auto count = std::ranges::count(lanes, (bits & 16) ? "-s" : "s");
        if (count > 1) {
            if (static_cast<unsigned>(count) + cosine.has_value() != lanes.size()) return {};
            s = c;
        } else if (s == c) return {};
        bits |= c | (s << 2);
    }
    return bits;
}

std::optional<unsigned> vfpu_operand(OperandTypeId id, std::string_view type, std::string_view text) {
    const auto storage = lower(text);
    text = storage;
    if (text.starts_with('$')) text.remove_prefix(1);
    if (text.empty()) return {};
    if (id == OperandTypeId::VectorRegister && text.front() >= 'a' && text.front() <= 'z')
        return vfpu_register(type, text);
    if (text.starts_with('[') && (id == OperandTypeId::VectorPrefix ||
        id == OperandTypeId::VectorMask || id == OperandTypeId::VectorRotation))
        return vfpu_list(id, text);
    const bool hex = text.starts_with("0x");
    if (id == OperandTypeId::VectorHalf && !hex) {
        float value{};
        const auto end = text.data() + text.size();
        const auto [last, error] = std::from_chars(text.data(), end, value);
        if (last != end || error != std::errc{}) return {};
        return binary16(value);
    }
    if (hex) text.remove_prefix(2);
    unsigned number{};
    const auto end = text.data() + text.size();
    const auto [last, error] = std::from_chars(text.data(), end, number, hex ? 16 : 10);
    if (last != end || error != std::errc{}) return {};
    if (id == OperandTypeId::VectorControl && number >= 128) number -= 128;
    return number;
}

bool MipsTarget::shape_matches(const ModelInstruction& entry,
                               const std::vector<std::string_view>& operands) const {
    std::size_t required = 0;
    for (const auto& operand : entry.operands) {
        if (!operand.default_value && !operand.default_operand) ++required;
    }
    if (operands.size() < required || operands.size() > entry.operands.size()) return false;
    for (std::size_t index = 0; index < operands.size(); ++index) {
        const auto& operand = entry.operands[index];
        const auto text = operands[index];
        if (operand.name.empty()) {
            const auto number = text.starts_with('$') ? gpr_number(text.substr(1), model_.new_abi)
                                                      : std::nullopt;
            if (!number || *number != operand.literal_number) return false;
            continue;
        }
        switch (type_id(operand)) {
        case OperandTypeId::Cp2:
        case OperandTypeId::RspVector:
        case OperandTypeId::VectorRegister:
        case OperandTypeId::VectorControl:
        case OperandTypeId::VectorPrefix:
        case OperandTypeId::VectorMask:
        case OperandTypeId::VectorRotation:
        case OperandTypeId::VectorHalf:
        case OperandTypeId::VectorMemory:
            break;
        case OperandTypeId::Immediate:
        case OperandTypeId::Expression:
            if (text.starts_with('$')) return false;
            break;
        case OperandTypeId::Memory:
        case OperandTypeId::Branch:
        case OperandTypeId::Jump:
        case OperandTypeId::Branch21:
        case OperandTypeId::Branch26:
        case OperandTypeId::PcRelative19:
        case OperandTypeId::PcRelative18:
            break;
        default:
            if (!text.starts_with('$')) return false;
            break;
        }
    }
    return true;
}

std::optional<const Form*> MipsTarget::fitting_form(Assembler& as, const Cursor& cursor,
                                                    const std::vector<const Form*>& candidates,
                                                    const std::vector<std::string_view>& operands) {
    // The values of the operands that every candidate takes as immediates
    // without relocations, where they are known now.
    const auto rest = cursor.rest();
    std::vector<std::optional<std::int64_t>> values(operands.size());
    for (std::size_t index = 0; index < operands.size(); ++index) {
        // General registers, by number, which constraints may relate.
        if (std::all_of(candidates.begin(), candidates.end(), [&](const Form* form) {
                const auto& operand = form->entry->operands[index];
                return !operand.name.empty() && type_id(operand) == OperandTypeId::Gpr;
            })) {
            if (operands[index].starts_with('$')) {
                if (const auto number = gpr_number(operands[index].substr(1), model_.new_abi)) {
                    values[index] = *number;
                }
            }
            continue;
        }
        const bool immediate =
            std::all_of(candidates.begin(), candidates.end(), [&](const Form* form) {
                const auto& operand = form->entry->operands[index];
                return !operand.name.empty() && type_id(operand) == OperandTypeId::Immediate &&
                       operand.type.relocated_bits == 0;
            });
        if (!immediate) continue;
        auto probe = cursor;
        probe.set_position(cursor.position() +
                           static_cast<std::size_t>(operands[index].data() - rest.data()));
        const auto expression = as.parse_expression(probe);
        if (!expression) return std::nullopt;
        values[index] = as.absolute_now(*expression);
    }
    const auto accepts = [&](const ModelInstruction& entry) {
        for (std::size_t index = 0; index < values.size(); ++index) {
            const auto& type = entry.operands[index].type;
            if (values[index] && (*values[index] < type.minimum || *values[index] > type.maximum)) {
                return false;
            }
        }
        for (const auto& constraint : entry.constraints) {
            std::int64_t sum = constraint.constant;
            bool known = true;
            for (const auto& term : constraint.terms) {
                if (term.operand >= values.size() || !values[term.operand]) {
                    known = false;
                    break;
                }
                sum += term.negative ? -*values[term.operand] : *values[term.operand];
            }
            if (known && !constraint.holds(sum)) return false;
        }
        return true;
    };
    for (const auto* form : candidates) {
        if (accepts(*form->entry)) return form;
    }
    return candidates.front();
}

bool MipsTarget::parse_operand(Assembler& as, Cursor& cursor, const ModelInstruction& entry,
                               std::size_t index, std::string_view mnemonic,
                               OperandValue& value) {
    const auto& operand = entry.operands[index];
    cursor.skip_space();
    value.location = cursor.location();
    if (operand.name.empty()) {
        const auto number = gpr(as, cursor);
        if (!number) return false;
        if (*number != operand.literal_number) {
            as.error(value.location, "'" + std::string(mnemonic) + "' takes '" +
                                         operand.spelling + "' as operand " +
                                         std::to_string(index + 1));
            return false;
        }
        value.value = *number;
        return true;
    }
    const auto id = type_id(operand);
    if (operand.type.kind == OperandKind::Immediate && !subtarget_.operand_names().empty()) {
        auto probe = cursor;
        probe.consume("$");
        if (const auto name = probe.identifier()) {
            const auto number = subtarget_.operand_value(operand.type_name, lower(*name));
            if (number && *number <= operand.type.maximum && *number >= operand.type.minimum) {
                cursor.set_position(probe.position());
                value.value = *number;
                return true;
            }
        }
    }
    switch (id) {
    case OperandTypeId::RspVector: return false; // Handled by rsp_operands.
    case OperandTypeId::Gpr: {
        const auto number = gpr(as, cursor);
        if (!number) return false;
        value.value = *number;
        return true;
    }
    case OperandTypeId::Fpr32:
    case OperandTypeId::Fpr64: {
        const auto number = fpr(as, cursor);
        if (!number || !check_operand(as, *number, id == OperandTypeId::Fpr64, value.location)) {
            return false;
        }
        value.value = *number;
        return true;
    }
    case OperandTypeId::Cpr:
    case OperandTypeId::Cpr64: {
        const auto number = fpr(as, cursor, true);
        if (!number) return false;
        value.numeric = numeric_fpr_;
        numeric_fpr_ = false;
        if (!value.numeric && id == OperandTypeId::Cpr64 &&
            !check_double(as, *number, value.location)) {
            return false;
        }
        value.value = *number;
        return true;
    }
    case OperandTypeId::Fcc:
    case OperandTypeId::Cp2Condition:
    case OperandTypeId::DspAccumulator: {
        const std::string prefix(operand.type.immediate_prefix);
        const auto cc = condition_code(cursor, prefix);
        if (!cc || *cc > operand.type.maximum) {
            const std::string what = id == OperandTypeId::DspAccumulator
                ? "an accumulator" : "a condition code register";
            as.error(cursor.location(), "expected " + what + " " + prefix + "0-" + prefix +
                     std::to_string(operand.type.maximum));
            return false;
        }
        value.value = *cc;
        return true;
    }
    case OperandTypeId::Cp0:
    case OperandTypeId::Cp2:
    case OperandTypeId::Hwr: {
        const auto rest = cursor.rest();
        std::optional<unsigned> number;
        std::size_t end = 1;
        if (rest.starts_with("$")) {
            while (end < rest.size() && rest[end] >= '0' && rest[end] <= '9') ++end;
            number = small_number(rest.substr(1, end - 1), 31);
        }
        if (!number) {
            as.error(value.location, id == OperandTypeId::Cp0
                                         ? "expected a coprocessor 0 register $0-$31"
                                         : id == OperandTypeId::Cp2 ? "expected a coprocessor 2 register $0-$31"
                                                                    : "expected a hardware register $0-$31");
            return false;
        }
        cursor.set_position(cursor.position() + end);
        value.value = *number;
        return true;
    }
    case OperandTypeId::Fcr: {
        const auto rest = cursor.rest();
        std::optional<unsigned> control;
        std::size_t length = 0;
        if (rest.starts_with("$")) {
            auto digits = rest.substr(rest.starts_with("$f") ? 2 : 1);
            std::size_t end = 0;
            while (end < digits.size() && digits[end] >= '0' && digits[end] <= '9') ++end;
            control = small_number(digits.substr(0, end), 31);
            length = rest.size() - digits.size() + end;
        }
        if (!control) {
            as.error(value.location, "expected a floating-point control register");
            return false;
        }
        cursor.set_position(cursor.position() + length);
        value.value = *control;
        return true;
    }
    case OperandTypeId::Immediate: {
        if (operand.type.relocated_bits != 0) {
            const auto parsed = immediate(as, cursor);
            return parsed && sixteen(as, *parsed, operand.type.minimum, operand.type.maximum, value);
        }
        const auto parsed =
            absolute(as, cursor, operand.type.minimum, operand.type.maximum, "immediate");
        if (!parsed) return false;
        value.value = *parsed;
        return true;
    }
    case OperandTypeId::Expression: {
        // A macro's value: an expansion needs it now, li may leave it to
        // layout.
        if (entry.macro.empty()) {
            const auto parsed = as.parse_absolute(cursor);
            if (!parsed) return false;
            value.value = *parsed;
            return true;
        }
        if (model_.gnu && cursor.peek() == '%') {
            const auto offset = immediate(as, cursor);
            if (!offset) return false;
            value.expression = offset->expression;
            value.fixup = PendingFixup{*offset->relocation, offset->expression, offset->location};
            return true;
        }
        const auto parsed = as.parse_expression(cursor);
        if (!parsed) return false;
        value.expression = *parsed;
        return true;
    }
    case OperandTypeId::VectorMemory: {
        if (cursor.peek() != '(') {
            const auto bytes = absolute(as, cursor, -32768, 32767, "VFPU displacement");
            if (!bytes) return false;
            const int alignment = operand.type.memory_bits == 128 ? 16 : 4;
            if (*bytes % alignment) {
                as.error(value.location, "VFPU displacement must be a multiple of " + std::to_string(alignment));
                return false;
            }
            value.value = *bytes / 4;
        }
        if (!cursor.consume("(")) return true;
        const auto base = gpr(as, cursor);
        if (!base) return false;
        if (!cursor.consume(")")) {
            as.error(cursor.location(), "expected ')'");
            return false;
        }
        value.base = *base;
        return true;
    }
    case OperandTypeId::VectorRegister:
    case OperandTypeId::VectorControl:
    case OperandTypeId::VectorHalf:
    case OperandTypeId::VectorPrefix:
    case OperandTypeId::VectorMask:
    case OperandTypeId::VectorRotation: {
        const auto fields = split_operands(cursor.rest());
        const auto text = fields.empty() ? std::string_view{} : fields.front();
        const auto encoded = vfpu_operand(id, operand.type_name, text);
        if (!encoded || *encoded > operand.type.maximum) {
            as.error(value.location, "invalid VFPU operand for '" + std::string(mnemonic) + "'");
            return false;
        }
        value.value = *encoded;
        cursor.set_position(cursor.position() + text.size());
        return true;
    }
    case OperandTypeId::IndexedMemory: {
        const auto index_reg = gpr(as, cursor);
        if (!index_reg || !cursor.consume("(")) return false;
        const auto base = gpr(as, cursor);
        if (!base || !cursor.consume(")")) return false;
        value.base = *base;
        value.value = *index_reg;
        return true;
    }
    case OperandTypeId::Memory: {
        if (cursor.rest().starts_with("($")) {
            value.expression = as.constant(0, value.location);
            cursor.consume("(");
        } else if (operand.type.relocated_bits == 0 || (model_.gnu && operand.type.relocated_bits == 16)) {
            const auto offset = immediate(as, cursor);
            if (!offset) return false;
            value.expression = offset->expression;
            auto constant = as.absolute_now(value.expression);
            if (offset->relocation) {
                const auto kind = *offset->relocation;
                if (constant && (kind == fixup_hi16 || kind == fixup_lo16 || kind == fixup_higher ||
                                 kind == fixup_highest || kind == fixup_pchi16 || kind == fixup_pclo16)) {
                    const auto bits = static_cast<std::uint64_t>(*constant);
                    const auto part = kind == fixup_hi16 || kind == fixup_pchi16 ? high16(bits) :
                                      kind == fixup_higher ? higher16(bits) :
                                      kind == fixup_highest ? highest16(bits) : low16(bits);
                    constant = static_cast<std::int16_t>(part);
                } else {
                    value.fixup = PendingFixup{kind, value.expression, offset->location};
                }
            }
            if (constant) {
                if (!model_.elf64 && *constant >= 0 && *constant <= UINT32_MAX)
                    *constant = static_cast<std::int32_t>(*constant);
                value.value = *constant;
            }
            value.address_macro = (!constant || value.fixup) ? (!value.fixup || operand.type.relocated_bits == 0) :
                                  value.value < operand.type.offset_minimum ||
                                  value.value > operand.type.offset_maximum;
            if (!cursor.consume("(")) return true;
        } else {
            const auto offset = immediate(as, cursor);
            if (!offset || !sixteen(as, *offset, operand.type.offset_minimum,
                                    operand.type.offset_maximum, value)) {
                return false;
            }
            if (!cursor.consume("(")) {
                // Without a base, $zero: the offset is the address.
                if (cursor.at_end() && value.fixup) {
                    as.error(offset->location, "a memory operand with a symbol needs a base register");
                    return false;
                }
                return true;
            }
        }
        const auto base = gpr(as, cursor);
        if (!base) return false;
        if (!cursor.consume(")")) {
            as.error(cursor.location(), "expected ')'");
            return false;
        }
        value.base = *base;
        return true;
    }
    case OperandTypeId::Branch:
    case OperandTypeId::Jump:
    case OperandTypeId::Branch21:
    case OperandTypeId::Branch26: {
        const auto target = as.parse_expression(cursor);
        if (!target) return false;
        value.fixup = PendingFixup{id == OperandTypeId::Jump       ? fixup_jump26
                                   : id == OperandTypeId::Branch21 ? fixup_branch21
                                   : id == OperandTypeId::Branch26 ? fixup_branch26
                                                                   : fixup_branch16,
                                   *target, value.location};
        return true;
    }
    case OperandTypeId::PcRelative19:
    case OperandTypeId::PcRelative18: {
        // A label, or a byte offset from the instruction that the field
        // holds in words or doublewords.
        const auto target = as.parse_expression(cursor);
        if (!target) return false;
        const bool words = id == OperandTypeId::PcRelative19;
        if (const auto offset = as.absolute_now(*target)) {
            const auto scale = words ? 4 : 8;
            const auto limit = std::int64_t{1} << (words ? 18 : 17);
            if (*offset % scale != 0 || ((mnemonic == "addiupc" || !model_.elf64) &&
                (*offset / scale < -limit || *offset / scale >= limit))) {
                as.error(value.location, "offset " + std::to_string(*offset) +
                                             " is not a multiple of " + std::to_string(scale) +
                                             " in [" + std::to_string(-limit * scale) + ", " +
                                             std::to_string((limit - 1) * scale) + "]");
                return false;
            }
            if (mnemonic == "addiupc") {
                value.value = *offset / scale;
                return true;
            }
        }
        value.fixup = PendingFixup{words ? fixup_pc19 : fixup_pc18, *target, value.location};
        return true;
    }
    }
    return false;
}

// The same bracket syntax denotes a byte, a destination lane or a
// broadcast, according to the operand it follows.
std::optional<unsigned> rsp_element(std::string_view suffix, bool source, bool bytes) {
    if (suffix.empty()) return 0;
    if (suffix.starts_with('[') && suffix.ends_with(']')) {
        suffix = suffix.substr(1, suffix.size() - 2);
        if (!source) return small_number(suffix, bytes ? 15 : 7);
        if (suffix.starts_with('$')) return small_number(suffix.substr(1), 15);
        if (suffix.ends_with('q') || suffix.ends_with('h')) {
            const auto base = suffix.back() == 'q' ? 2U : 4U;
            if (auto n = small_number(suffix.substr(0, suffix.size() - 1), base - 1)) return base + *n;
            return {};
        }
        if (suffix.ends_with('w')) suffix.remove_suffix(1);
    } else if (suffix.starts_with('.')) {
        if (source && suffix == ".v") return 0;
        if (source && (suffix.starts_with(".q") || suffix.starts_with(".h"))) {
            const auto base = suffix[1] == 'q' ? 2U : 4U;
            if (auto n = small_number(suffix.substr(2), base - 1)) return base + *n;
            return {};
        }
        if (bytes && suffix.starts_with(".b")) return small_number(suffix.substr(2), 15);
        if (!suffix.starts_with(".e")) return {};
        suffix.remove_prefix(2);
    } else return {};
    if (auto n = small_number(suffix, 7)) return source ? 8 + *n : bytes ? 2 * *n : *n;
    return {};
}

std::optional<std::vector<OperandValue>> MipsTarget::rsp_operands(
    Assembler& as, Cursor& cursor, const ModelInstruction& entry) {
    std::vector<OperandValue> values(entry.operands.size());
    const auto& op = entry.mnemonic;
    auto fields = split_operands(cursor.rest());
    const auto invalid = [&]() -> std::optional<std::vector<OperandValue>> {
        as.error(cursor.location(), "invalid RSP operands or element for '" + op + "'");
        return {};
    };
    if (op.starts_with("vrnd") && fields.size() == 2) fields.insert(fields.begin() + 1, "0");
    if (op == "vsar" && fields.size() == 3) {
        const auto source = lower(fields[2]);
        const auto pos = source.find_first_of("[.");
        if (pos == source.npos) return invalid();
        auto e = rsp_element(std::string_view(source).substr(pos), true, false);
        if (!e) return invalid();
        values[1].value = *e;
        fields.resize(1);
    }
    const bool memory = !op.empty() && (op[0] == 'l' || op[0] == 's');
    unsigned pos = 0;
    for (unsigned i = 0; i < values.size(); ++i) {
        if (i == 1 && op == "vsar" && pos == fields.size() && values[i].value) break;
        if (pos == fields.size()) return invalid();
        const auto text = fields[pos++];
        Cursor part(text, cursor.location(), false);
        auto& value = values[i];
        value.location = cursor.location();
        const auto& operand = entry.operands[i];
        if (type_id(operand) == OperandTypeId::RspVector || operand.name == "shift") {
            const auto storage = lower(text);
            auto reg = std::string_view(storage);
            if (reg.starts_with('$')) reg.remove_prefix(1);
            if (reg.starts_with('v')) reg.remove_prefix(1);
            else if (operand.name != "shift") return invalid();
            const auto end = reg.find_first_of("[.");
            auto number = small_number(reg.substr(0, end), 31);
            if (!number) return invalid();
            value.value = *number;
            const bool element = i + 1 < values.size() && op != "vsar" &&
                (entry.operands[i+1].name == "e" || entry.operands[i+1].name == "de");
            if (end == reg.npos && (!element || fields.size() - pos == values.size() - i - 1)) continue;
            if (!element) return invalid();
            const auto suffix = end == reg.npos ? std::string_view{} : reg.substr(end);
            const bool source = operand.name == "vt" && !memory;
            const bool bytes = memory || op == "mfc2" || op == "mtc2";
            const auto e = rsp_element(suffix, source, bytes);
            if (!e) return invalid();
            values[++i].value = *e;
        } else if (operand.type.kind == OperandKind::Memory) {
            std::optional<std::int64_t> offset = 0;
            if (part.peek() == '%') {
                const auto low = immediate(as, part);
                if (!low || low->relocation != fixup_lo16) return invalid();
                value.fixup = PendingFixup{fixup_rsp_lo7, low->expression, low->location};
            } else if (part.peek() != '(') offset = as.parse_absolute(part);
            if (!offset || !part.consume("(")) return invalid();
            const auto base = gpr(as, part);
            if (!base || !part.consume(")") || !part.at_end()) return invalid();
            const auto scale = rsp_scale(op);
            if (*offset % scale || *offset / scale < -64 || *offset / scale > 63) {
                as.error(value.location, "RSP displacement must be a signed seven-bit multiple of " +
                         std::to_string(scale));
                return {};
            }
            value.base = *base;
            value.value = *offset / scale;
        } else if (!parse_operand(as, part, entry, i, op, value) || !part.at_end() ||
                   (operand.type.kind == OperandKind::Immediate && value.value > operand.type.maximum))
            return invalid();
    }
    if (pos != fields.size()) return invalid();
    cursor.set_position(cursor.text().size());
    return values;
}

// In assembly the mask is part of the mnemonic, a lane is part of
// its register, and the implicit ACC, Q, I and R operands are named.
std::optional<std::vector<OperandValue>> MipsTarget::vu_operands(
    Assembler& as, Cursor& cursor, const ModelInstruction& entry, std::string_view suffix) {
    std::vector<OperandValue> values(entry.operands.size());
    const auto& op = entry.mnemonic;
    const auto fields = split_operands(cursor.rest());
    std::size_t pos = 0;
    auto take = [&]() { return pos < fields.size() ? lower(fields[pos++]) : std::string{}; };
    const auto invalid = [&]() -> std::optional<std::vector<OperandValue>> {
        as.error(cursor.location(), "invalid VU0 operands or mask for '" + op + "'");
        return {};
    };
    const auto writes = [&](std::string_view resource) {
        return std::ranges::any_of(entry.writes, [&](const auto& e) { return e.name == resource; });
    };
    const bool masked = !entry.operands.empty() && entry.operands.front().type_name == "vudest";
    const bool xyz = op == "vopmula" || op == "vopmsub" || op == "vclipw";
    if (!masked && !suffix.empty() && !(xyz && suffix == "xyz")) return invalid();
    if (suffix.empty()) suffix = xyz ? "xyz" : "xyzw";
    constexpr std::string_view lanes = "xyzw";
    if (masked) {
        unsigned bits = 0;
        std::size_t next = 0;
        for (char c : suffix) {
            const auto lane = lanes.find(c, next);
            if (lane == lanes.npos) return invalid();
            bits |= 8U >> lane;
            next = lane + 1;
        }
        values.front().value = bits;
    }
    if ((masked || xyz) && writes("vu-acc")) {
        const auto acc = take();
        if (acc != "$acc" && acc != "$acc" + std::string(suffix)) return invalid();
    }
    if ((op == "vdiv" || op == "vsqrt" || op == "vrsqrt") && take() != "$q") return invalid();
    if ((op == "vrinit" || op == "vrxor") && take() != "$r") return invalid();
    for (unsigned i = masked; i < values.size(); ++i) {
        if (pos == fields.size()) return invalid();
        auto& value = values[i];
        const auto text = fields[pos++];
        Cursor part(text, cursor.location(), false);
        const auto& type = entry.operands[i].type_name;
        if (type == "vf" || type == "vi" || type == "vic" || op == "vcallmsr") {
            const auto storage = lower(text);
            auto reg = std::string_view(storage);
            if (type == "vi" && i == 1 && (op.starts_with("vilwr.") || op.starts_with("viswr."))) {
                if (!reg.starts_with('(') || !reg.ends_with(')')) return invalid();
                reg = reg.substr(1, reg.size() - 2);
            } else if (type == "vi" && (op == "vlqi" || op == "vsqi" || op == "vlqd" || op == "vsqd")) {
                const bool post = op.back() == 'i';
                if (!reg.starts_with(post ? "(" : "(--") || !reg.ends_with(post ? "++)" : ")") ||
                    reg.size() < 5) return invalid();
                reg = reg.substr(post ? 1 : 3, reg.size() - 4);
            }
            if (reg.starts_with('$')) reg.remove_prefix(1);
            if (reg.starts_with(type == "vf" ? "vf" : "vi")) reg.remove_prefix(2);
            else if (type != "vic") return invalid();
            unsigned number{};
            const auto parsed = std::from_chars(reg.data(), reg.data() + reg.size(), number);
            if (parsed.ec != std::errc{} || number < entry.operands[i].type.minimum ||
                number > entry.operands[i].type.maximum) return invalid();
            value.value = number;
            reg.remove_prefix(static_cast<std::size_t>(parsed.ptr - reg.data()));
            if (i + 1 < values.size() && entry.operands[i + 1].type_name == "vlane") {
                if (reg.size() != 1 || lanes.find(reg) == lanes.npos) return invalid();
                values[++i].value = static_cast<std::int64_t>(lanes.find(reg));
            } else if (!reg.empty()) {
                const auto expected = i + 1 == values.size() && lanes.find(op.back()) != lanes.npos
                    ? std::string_view(op).substr(op.size() - 1) : suffix;
                if (type != "vf" || !(masked || xyz) || reg != expected) return invalid();
            }
        } else if (op == "vcallms") {
            const auto address = absolute(as, part, 0, 262143, "VU address");
            if (!address || (*address & 7) || !part.at_end()) return invalid();
            value.value = *address >> 3;
        } else if (!parse_operand(as, part, entry, i, op, value) || !part.at_end()) return invalid();
    }
    if (masked) for (const auto& e : entry.reads) {
        if (e.name == "vu-i" && take() != "$i") return invalid();
        if (e.name == "vu-q" && take() != "$q") return invalid();
        if (e.name == "vu-r" && take() != "$r") return invalid();
    }
    if (pos != fields.size()) return invalid();
    cursor.set_position(cursor.text().size());
    return values;
}

std::optional<std::vector<OperandValue>> MipsTarget::parse_operands(
    Assembler& as, Cursor& cursor, const ModelInstruction& entry, std::string_view mnemonic) {
    std::vector<OperandValue> values(entry.operands.size());
    for (std::size_t index = 0; index < entry.operands.size(); ++index) {
        const auto& operand = entry.operands[index];
        if (operand.default_value || operand.default_operand) {
            const bool present = index == 0 ? !cursor.at_end() : cursor.consume(",");
            if (!present) {
                for (auto rest = index; rest < entry.operands.size(); ++rest) {
                    const auto& omitted = entry.operands[rest];
                    if (omitted.default_operand) {
                        values[rest] = values[*omitted.default_operand];
                    } else {
                        values[rest].value = omitted.default_value.value_or(0);
                    }
                }
                break;
            }
        } else if (index != 0 && !comma(as, cursor)) {
            return std::nullopt;
        }
        if (!parse_operand(as, cursor, entry, index, mnemonic, values[index])) return std::nullopt;
    }
    if (!cursor.at_end()) {
        as.error(cursor.location(), "unexpected text after operands");
        return std::nullopt;
    }
    return values;
}

Effects MipsTarget::effects_of(const Form& form, const std::vector<OperandValue>& values) const {
    const auto& plan = form.effects;
    const auto gpr_bit = [](std::int64_t number) {
        return (1U << (static_cast<unsigned>(number) & 31U)) & ~1U;
    };
    Effects result;
    for (const auto index : plan.gpr_reads) result.gpr_read |= gpr_bit(values[index].value);
    for (const auto index : plan.bases) result.gpr_read |= gpr_bit(values[index].base);
    for (const auto index : plan.indexes) result.gpr_read |= gpr_bit(values[index].value);
    for (const auto index : plan.gpr_writes) result.gpr_write |= gpr_bit(values[index].value);
    result.gpr_read |= plan.fixed_gpr_reads;
    result.gpr_write |= plan.fixed_gpr_writes;
    // An FPR written `$N` counts in no FPR mask, hazard, or pairing rule.
    if (std::none_of(values.begin(), values.end(),
                     [](const OperandValue& value) { return value.numeric; })) {
        for (const auto index : plan.fpr_reads) {
            result.fpr_read |= 1U << (static_cast<unsigned>(values[index].value) & 31U);
        }
        for (const auto index : plan.fpr_writes) {
            result.fpr_write |= 1U << (static_cast<unsigned>(values[index].value) & 31U);
        }
        if (plan.wide && options_.fpr != FprMode::Fp64) {
            result.fpr_read |= result.fpr_read << 1U;
            result.fpr_write |= result.fpr_write << 1U;
        }
    }
    result.flags = plan.flags;
    return result;
}

bool MipsTarget::emit(Assembler& as, const Form& form, const std::vector<OperandValue>& values) {
    const auto& entry = *form.entry;
    auto word = static_cast<std::uint32_t>(entry.fixed_bits);
    std::optional<PendingFixup> fixup;
    for (const auto& field : entry.fields) {
        std::int64_t value = field.register_number ? *field.register_number : field.constant;
        for (const auto& term : field.terms) {
            const auto& operand = values[term.operand];
            if (operand.fixup && term.part != 1) fixup = operand.fixup;
            const auto part = term.part == 1 ? operand.base : operand.value;
            value += term.negative ? -part : part;
        }
        if (field.terms.size() > 1 &&
            (value < 0 || value >= (std::int64_t{1} << std::min(field.width, 62U)))) {
            as.error(values[field.terms.back().operand].location,
                     "the operands of '" + entry.mnemonic + "' give the value " +
                         std::to_string(value) + ", which its " + std::to_string(field.width) +
                         "-bit field cannot hold");
            return false;
        }
        const auto mask = field.width >= 32 ? 0xffffffffU : (1U << field.width) - 1U;
        word |= (static_cast<std::uint32_t>(static_cast<std::uint64_t>(value) >> field.low) & mask)
                << field.shift;
    }
    // Register masks for the object: every register the word names.
    for (const auto& field : entry.fields) {
        if (field.register_number) {
            if (field.register_class == "integer") use_gpr(*field.register_number);
            continue;
        }
        if (field.terms.size() != 1) continue;
        const auto& term = field.terms.front();
        const auto& operand = values[term.operand];
        switch (type_id(entry.operands[term.operand])) {
        case OperandTypeId::Gpr: use_gpr(static_cast<unsigned>(operand.value)); break;
        case OperandTypeId::IndexedMemory:
            use_gpr(static_cast<unsigned>(term.part == 1 ? operand.base : operand.value));
            break;
        case OperandTypeId::Memory:
        case OperandTypeId::VectorMemory:
            if (term.part == 1) use_gpr(static_cast<unsigned>(operand.base));
            break;
        case OperandTypeId::Fpr32:
        case OperandTypeId::Cpr:
            if (!operand.numeric) use_fpr(static_cast<unsigned>(operand.value), false);
            break;
        case OperandTypeId::Fpr64:
        case OperandTypeId::Cpr64:
            if (!operand.numeric) use_fpr(static_cast<unsigned>(operand.value), true);
            break;
        case OperandTypeId::Cp0:
        case OperandTypeId::Cp2:
            if (!model_.gnu) cpr_mask_[type_id(entry.operands[term.operand]) == OperandTypeId::Cp2 ? 2 : 0] |= 1U << (static_cast<unsigned>(operand.value) & 31U);
            break;
        default: break;
        }
    }
    append(as, word, fixup, effects_of(form, values));
    return true;
}

void MipsTarget::expand(Assembler& as, const ModelInstruction& entry,
                        const std::vector<OperandValue>& values, SourceLocation location) {
    const auto& table = *model_registry().instruction_table(subtarget_.target().architecture);
    using Kind = ModelExpansion::Operand::Kind;
    const auto bind = [&](const ModelExpansion& line) {
        std::vector<OperandValue> result;
        for (const auto& operand : line.operands) {
            OperandValue item;
            if (operand.kind == Kind::Register) {
                item.value = operand.register_number;
                item.location = location;
            } else {
                item = values[operand.operand];
                if (operand.kind == Kind::Negated) item.value = -item.value;
            }
            result.push_back(item);
        }
        // Optional operands that the line leaves out take their defaults.
        const auto& target = table.entry(line.entry);
        for (auto index = result.size(); index < target.operands.size(); ++index) {
            const auto& omitted = target.operands[index];
            OperandValue item;
            item.location = location;
            if (omitted.default_operand) item = result[*omitted.default_operand];
            else item.value = omitted.default_value.value_or(0);
            result.push_back(item);
        }
        return result;
    };
    // An immediate that its instruction cannot hold.
    const auto misfit = [&](const ModelExpansion& line) -> std::optional<std::size_t> {
        const auto& target = table.entry(line.entry);
        const auto bound = bind(line);
        for (std::size_t index = 0; index < line.operands.size(); ++index) {
            const auto& type = target.operands[index].type;
            if (line.operands[index].kind != Kind::Register && type.kind == OperandKind::Immediate &&
                (bound[index].value < type.minimum || bound[index].value > type.maximum)) {
                return index;
            }
        }
        return std::nullopt;
    };
    const auto emit_lines = [&](const std::vector<ModelExpansion>& lines) {
        for (const auto& line : lines) {
            const auto& target = table.entry(line.entry);
            load_forms(target.mnemonic);
            const auto* form = encoded_forms_.at(&target);
            if (!available(*form)) {
                as.error(location, "macro '" + entry.mnemonic + "' needs instruction '" +
                                       target.mnemonic + "', which " +
                                       std::string(isa_level(options_.architecture.isa).name) +
                                       " does not have");
                return false;
            }
            if (!emit(as, *form, bind(line))) return false;
        }
        return true;
    };
    const auto start = emitted_;
    if (!entry.expands.empty() &&
        std::none_of(entry.expands.begin(), entry.expands.end(),
                     [&](const ModelExpansion& line) { return misfit(line).has_value(); })) {
        if (emit_lines(entry.expands) && !options_.macro && emitted_ - start > 1) {
            as.warning(location, "macro instruction expanded into multiple instructions");
        }
        return;
    }
    if (entry.otherwise.empty()) {
        for (const auto& line : entry.expands) {
            if (const auto index = misfit(line)) {
                const auto& type = table.entry(line.entry).operands[*index].type;
                as.error(values[line.operands[*index].operand].location,
                         "immediate " + std::to_string(bind(line)[*index].value) +
                             " is out of range [" + std::to_string(type.minimum) + ", " +
                             std::to_string(type.maximum) + "]");
                return;
            }
        }
        return;
    }
    // Otherwise the value goes through $at, as wide as the operand that $at
    // takes.
    if (!use_at(as, location)) return;
    const auto value = std::find_if(entry.operands.begin(), entry.operands.end(),
                                    [](const ModelOperand& operand) {
                                        return operand.type.kind == OperandKind::Expression;
                                    });
    const auto& operand_value = values[static_cast<std::size_t>(value - entry.operands.begin())];
    const bool wide = [&] {
        for (const auto& line : entry.otherwise) {
            for (std::size_t index = 0; index < line.operands.size(); ++index) {
                const auto& operand = line.operands[index];
                if (operand.kind != Kind::Register || operand.register_number != 1) continue;
                const auto& widths = table.entry(line.entry).operands[index].type.widths;
                return widths.size() > 1 ? options_.gp64
                                         : !widths.empty() && widths.front().bits == 64;
            }
        }
        return false;
    }();
    load_immediate(as, 1, operand_value.value, wide, operand_value.location, false);
    (void)emit_lines(entry.otherwise);
}

void MipsTarget::expand_short_memory(Assembler& as, const Form& form, std::vector<OperandValue>& values) {
    auto& address = values[1];
    const auto location = address.location;
    const auto base = address.base;
    const auto dest = values[0].value;
    const bool load = form.entry->mnemonic == "ll" || form.entry->mnemonic == "lld";
    const auto temp = load && dest && dest != base ? dest : 1;
    if (temp == 1 && !use_at(as, location)) return;
    const auto addi = model_.elf64 ? "daddiu" : "addiu";
    const auto add = model_.elf64 ? "daddu" : "addu";
    auto constant = as.absolute_now(address.expression);
    if (constant) *constant = address.value;
    const auto expr = address.expression;
    const auto part = [&](std::uint16_t kind) { return PendingFixup{kind, expr, location}; };
    std::int64_t low = 0;
    if (address.fixup) {
        put(as, addi, {temp, base}, address.fixup, location);
    } else if (constant && is_int16(*constant)) {
        put(as, addi, {temp, base, *constant}, std::nullopt, location);
    } else if (!constant && pic_) {
        pic_address(as, static_cast<unsigned>(temp), 0, expr, false, location);
        if (base) put(as, add, {temp, temp, base}, std::nullopt, location);
    } else {
        const auto section = as.current_section();
        auto& fragments = as.section(section).fragments;
        const auto split = [&] {
            const auto subsection = fragments.back().subsection;
            fragments.emplace_back().subsection = subsection;
            return static_cast<std::uint32_t>(fragments.size() - 1);
        };
        // The symbol can be defined later in .sdata or .sbss. Keep both
        // encodings until its section (or common size) is known.
        bool relax = false;
        if (!constant && small_data_limit_ && model_.gnu) {
            const auto value = as.evaluate(expr, false, true);
            if (value && value->add && !value->subtract && value->constant >= 0 && value->constant <= 0x7ff0) {
                const auto short_form = split();
                put(as, addi, {temp, gp_register_}, part(fixup_gprel16), location);
                small_addresses_.push_back({*value->add, section, short_form, split()});
                relax = true;
            }
        }
        if (constant) {
            if (!model_.elf64 && (*constant < INT32_MIN || *constant > UINT32_MAX)) {
                as.error(location, "address offset exceeds 32 bits");
                return;
            }
            low = ((*constant & 511) ^ 256) - 256;
            const auto high = static_cast<std::uint64_t>(*constant) - static_cast<std::uint64_t>(low);
            load_immediate(as, static_cast<unsigned>(temp), static_cast<std::int64_t>(high),
                           model_.elf64, location, false);
        } else if (!model_.elf64 || options_.sym32) {
            put(as, "lui", {temp}, part(fixup_hi16), location);
            put(as, addi, {temp, temp}, part(fixup_lo16), location);
        } else if (temp != 1 && base != 1 && options_.at) {
            put(as, "lui", {temp}, part(fixup_highest), location);
            put(as, "lui", {1}, part(fixup_hi16), location);
            put(as, addi, {temp, temp}, part(fixup_higher), location);
            put(as, addi, {1, 1}, part(fixup_lo16), location);
            put(as, "dsll32", {temp, temp, 0}, std::nullopt, location);
            put(as, add, {temp, temp, 1}, std::nullopt, location);
        } else {
            put(as, "lui", {temp}, part(fixup_highest), location);
            put(as, addi, {temp, temp}, part(fixup_higher), location);
            put(as, "dsll", {temp, temp, 16}, std::nullopt, location);
            put(as, addi, {temp, temp}, part(fixup_hi16), location);
            put(as, "dsll", {temp, temp, 16}, std::nullopt, location);
            put(as, addi, {temp, temp}, part(fixup_lo16), location);
        }
        if (relax) split();
        if (base) put(as, add, {temp, temp, base}, std::nullopt, location);
    }
    if (temp != 1 && !options_.macro) as.warning(location, "macro instruction expanded into multiple instructions");
    address.base = temp;
    address.value = low;
    address.fixup.reset();
    (void)emit(as, form, values);
}

// Materialize a non-PIC address or fold its low part into a memory
// instruction. A word pair uses consecutive offsets and registers.
void MipsTarget::address_macro(Assembler& as, const Form* memory,
                               std::vector<OperandValue> operands, bool pair) {
    auto& address = operands[1];
    const auto location = address.location;
    const auto base = address.base;
    const auto dest = operands[0].value;
    const auto expr = address.expression;
    const auto constant = as.absolute_now(expr);
    const bool load = memory && !memory->effects.gpr_writes.empty();
    const auto temp = !pair && (!memory || load) && dest && base != dest ? dest : 1;
    const auto add = model_.elf64 ? "daddu" : "addu";
    const auto addi = model_.elf64 ? "daddiu" : "addiu";
    const auto part = [&](std::uint16_t kind) { return PendingFixup{kind, expr, location}; };
    const auto plain = [&](std::string_view op, std::initializer_list<std::int64_t> args) {
        put(as, op, args, std::nullopt, location);
    };
    const auto access = [&](std::int64_t reg, std::int64_t low, std::optional<PendingFixup> fix) {
        const auto word = [&](int index) {
            operands[0].value = (dest + index) & 31;
            address.base = reg;
            address.value = low + index * 4;
            address.fixup = fix;
            if (fix && index) {
                address.value = 0;
                address.fixup->expression = as.binary(assembler::Operator::Add, fix->expression,
                                                       as.constant(4, location));
            }
            (void)emit(as, *memory, operands);
        };
        const bool reverse = pair && load && dest == reg;
        word(reverse ? 1 : 0);
        if (pair) word(reverse ? 0 : 1);
    };
    const auto start = emitted_;
    const auto pending = small_addresses_.size();
    const auto folded = constant ? address.value : 0;
    if (address.fixup || (constant && is_int16(folded))) {
        if (!memory) {
            if (address.fixup) put(as, addi, {dest, base}, address.fixup, location);
            else plain(addi, {dest, base, folded});
        } else if (pair && ((!address.fixup && folded > 32763) ||
                            (address.fixup && address.fixup->kind != fixup_gprel16))) {
            if (!use_at(as, location)) return;
            if (address.fixup) put(as, addi, {1, base}, address.fixup, location);
            else plain(addi, {1, base, folded});
            access(1, 0, {});
        } else {
            access(base, folded, address.fixup);
        }
    } else {
        if (temp == 1 && !options_.at && (memory || dest != 1) && !use_at(as, location)) return;
        const auto value = as.evaluate(expr, false, true);
        if (!value || value->subtract || value->specifier) {
            as.error(location, "expected an address with a constant offset");
            return;
        }
        const auto section = as.current_section();
        const auto split = [&] {
            auto& fragments = as.section(section).fragments;
            const auto subsection = fragments.back().subsection;
            fragments.emplace_back().subsection = subsection;
            return static_cast<std::uint32_t>(fragments.size() - 1);
        };
        const bool relax = !pic_ && small_data_limit_ && value->add && value->constant >= 0 &&
                           value->constant <= 0x7ff0 &&
                           (!as.symbol(*value->add).defined() || small_symbol(as, as.symbol(*value->add)));
        if (relax) {
            const auto first = split();
            if (memory) {
                if (base) plain(add, {temp, base, gp_register_});
                access(base ? temp : gp_register_, 0, part(fixup_gprel16));
            } else {
                put(as, addi, {temp, gp_register_}, part(fixup_gprel16), location);
            }
            small_addresses_.push_back({*value->add, section, first, split(), {},
                                        emitted_ - start > 1 || (!memory && base != 0)});
        }
        bool folded_base = false;
        auto low = static_cast<std::int16_t>(folded);
        std::optional<PendingFixup> fix;
        if (constant) {
            const auto high = static_cast<std::uint64_t>(folded) - static_cast<std::uint64_t>(low);
            const bool separate = memory && (!pair || low <= 32763);
            load_immediate(as, static_cast<unsigned>(temp), separate ? static_cast<std::int64_t>(high) : folded,
                           model_.elf64, location, false);
            if (!separate) low = 0;
        } else if (pic_) {
            if (is_int16(value->constant) && value->add) {
                pic_address(as, static_cast<unsigned>(temp), 0,
                            as.symbol_reference(*value->add, location), false, location);
                low = static_cast<std::int16_t>(value->constant);
            } else pic_address(as, static_cast<unsigned>(temp), 0, expr, false, location);
        } else {
            if (model_.elf64 && !options_.sym32 && temp != 1 && base != 1 && options_.at) {
                put(as, "lui", {temp}, part(fixup_highest), location);
                put(as, "lui", {1}, part(fixup_hi16), location);
                put(as, addi, {temp, temp}, part(fixup_higher), location);
                if (!memory) put(as, addi, {1, 1}, part(fixup_lo16), location);
                else if (base) {
                    plain(add, {1, 1, base});
                    folded_base = true;
                }
                plain("dsll32", {temp, temp, 0});
                plain(add, {temp, temp, 1});
            } else {
                if (model_.elf64 && !options_.sym32) {
                    put(as, "lui", {temp}, part(fixup_highest), location);
                    put(as, addi, {temp, temp}, part(fixup_higher), location);
                    plain("dsll", {temp, temp, 16});
                    put(as, addi, {temp, temp}, part(fixup_hi16), location);
                    plain("dsll", {temp, temp, 16});
                } else {
                    put(as, "lui", {temp}, part(fixup_hi16), location);
                }
                if (!memory) put(as, addi, {temp, temp}, part(fixup_lo16), location);
            }
            if (memory) {
                const auto offset = static_cast<std::uint64_t>(value->constant);
                if (pair && high16(offset) != high16(offset + 4))
                    put(as, addi, {temp, temp}, part(fixup_lo16), location);
                else fix = part(fixup_lo16);
            }
        }
        if (memory) {
            if (base && !folded_base) plain(add, {temp, temp, base});
            access(temp, low, fix);
        }
        if (relax) split();
        if (!memory && base) plain(add, {dest, temp, base});
    }
    if (!options_.macro && emitted_ - start > 1) {
        if (small_addresses_.size() != pending) small_addresses_.back().macro_warning = location;
        else as.warning(location, "macro instruction expanded into multiple instructions");
    }
}

void MipsTarget::divide_macro(Assembler& as, Statement& statement, std::string_view name) {
    auto& cursor = statement.operands;
    const auto loc = statement.location;
    const auto dest = gpr(as, cursor);
    if (!dest || !comma(as, cursor)) return;
    auto dividend = *dest;
    if (split_operands(cursor.rest()).size() == 2) {
        const auto reg = gpr(as, cursor);
        if (!reg || !comma(as, cursor)) return;
        dividend = *reg;
    }
    cursor.skip_space();
    std::optional<unsigned> divisor;
    std::optional<std::int64_t> constant;
    if (cursor.peek() == '$') divisor = gpr(as, cursor);
    else constant = as.parse_absolute(cursor);
    if (!constant && !divisor) return;
    if (!cursor.at_end()) {
        as.error(cursor.location(), "unexpected text after division operands");
        return;
    }
    const bool wide = name.starts_with('d') && (name.starts_with("dd") || name.starts_with("dr"));
    const bool sign = !name.ends_with('u');
    const bool quotient = name.find("div") != std::string_view::npos;
    const auto instruction = wide ? (sign ? "ddiv" : "ddivu") : (sign ? "div" : "divu");
    const auto result = quotient ? "mflo" : "mfhi";
    const auto op = [&](std::string_view mnemonic, std::initializer_list<std::int64_t> args) {
        put(as, mnemonic, args, {}, loc);
    };
    const bool traps = trap_ && available(named("teq"));
    const auto start = emitted_;
    if (constant == 0 || (sign && divisor == 0)) {
        as.warning(loc, "divide by zero");
        if (traps) op("teq", {0, 0, 7});
        else op("break", {7, 0});
    } else if (constant == 1 || (sign && constant == -1)) {
        if (quotient && constant == -1) op(wide ? "dsub" : "sub", {*dest, 0, dividend});
        else op("or", {*dest, quotient ? dividend : 0, 0});
    } else if (constant) {
        if (!use_at(as, loc)) return;
        load_immediate(as, 1, *constant, wide, loc, false);
        op(instruction, {0, dividend, 1});
        op(result, {*dest});
    } else {
        if (sign && !use_at(as, loc)) return;
        const bool restore = !options_.noreorder;
        if (restore) start_noreorder(as);
        options_.noreorder = true;
        noreorder_ = true;
        if (traps) op("teq", {*divisor, 0, 7});
        else op("bne", {*divisor, 0, 2});
        op(instruction, {0, dividend, *divisor});
        if (!traps) op("break", {7, 0});
        if (sign) {
            op("addiu", {1, 0, -1});
            op("bne", {*divisor, 1, traps ? 2 : 4});
            if (wide) op("dsll32", {1, 1, 31});
            else op("lui", {1, 0x8000});
            if (traps) op("teq", {dividend, 1, 6});
            else {
                op("bne", {dividend, 1, 2});
                op("nop", {});
                op("break", {6, 0});
            }
        }
        if (restore) {
            end_noreorder(as);
            options_.noreorder = false;
        }
        op(result, {*dest});
    }
    if (!options_.macro && emitted_ - start > 1)
        as.warning(loc, "macro instruction expanded into multiple instructions");
}

std::string_view trimmed(std::string_view text);

bool MipsTarget::resolve_pc_relative(FixupKind kind, const assembler::Symbol& symbol, std::int64_t) const {
    if (const auto pc = compressed_pc(kind.value)) {
        if (pc->alignment > 1) return true;
        const auto mode = kind.value >= fixup_compressed_reloc + r_micromips_26_s1
            ? IsaMode::MicroMips : IsaMode::Mips16;
        return symbol_mode(symbol.other) == mode;
    }
    return kind.value != fixup_branch16 || symbol_mode(symbol.other) == IsaMode::Standard;
}

void MipsTarget::code_padding(std::span<std::uint8_t> bytes, std::uint8_t mode) const {
    const auto isa = static_cast<IsaMode>(mode);
    if (isa == IsaMode::Standard) {
        std::fill(bytes.begin(), bytes.end(), 0);
        return;
    }
    const unsigned nop = isa == IsaMode::Mips16 ? 0x6500 : 0x0c00;
    if ((bytes.size() & 1) != 0) {
        bytes.front() = 0;
        bytes = bytes.subspan(1);
    }
    for (std::size_t at = 0; at < bytes.size(); at += 2) {
        bytes[at + !model_.big_endian] = static_cast<std::uint8_t>(nop >> 8);
        bytes[at + model_.big_endian] = static_cast<std::uint8_t>(nop);
    }
}

void MipsTarget::compressed_nop(Assembler& as, IsaMode mode, unsigned size) {
    std::array<std::uint8_t, 4> bytes{};
    auto slot = std::span(bytes).first(size);
    if (size == 2) code_padding(slot, static_cast<std::uint8_t>(mode));
    as.emit_padding(slot);
}

void MipsTarget::mark_compressed(Assembler& as) {
    const bool m16 = options_.mode == IsaMode::Mips16;
    compressed_flags_ |= m16 ? ef_mips_mips16 : ef_mips_micromips;
    compressed_ases_ |= m16 ? 0x400 : 0x800;
    const auto section = as.current_section();
    as.section(section).alignment = std::max<std::uint64_t>(as.section(section).alignment, 4);
    last_code_mode_[section.value] = options_.mode;
    for (const auto id : labels_) {
        auto& symbol = as.symbol(id);
        if (symbol.type != elf::stt_object) symbol.other |= m16 ? sto_mips16 : sto_micromips;
    }
    labels_.clear();
}

void MipsTarget::switch_mode(Assembler& as, IsaMode mode) {
    if (mode == options_.mode) return;
    // Preserve labels that still name the next instruction across a .set.
    auto labels = std::exchange(labels_, {});
    flush(as);
    labels_ = std::move(labels);
    if (mode == IsaMode::Standard && (as.section(as.current_section()).flags & elf::shf_execinstr) != 0) {
        as.emit_alignment(4, std::uint8_t{0}, 0);
        move_labels(as);
    }
    options_.mode = mode;
}

void MipsTarget::emit_compressed(Assembler& as, const compressed::Encoding& form, std::uint32_t word,
                                 std::optional<PendingFixup> fixup, SourceLocation location,
                                 std::optional<std::pair<std::uint32_t, std::uint16_t>> longer) {
    using compressed::Slot;
    if (compressed_slot_ != Slot::None) {
        if (form.slot != Slot::None) {
            as.warning(location, "control transfer in a delay slot");
        }
        const bool wrong_size = (compressed_slot_ == Slot::Short && form.size != 2) ||
                                (compressed_slot_ == Slot::Long && form.size != 4);
        if (wrong_size) {
            if (options_.mode == IsaMode::Mips16) {
                as.warning(location, "extended instruction in a MIPS16 delay slot");
            } else {
                as.warning(location, "wrong instruction size for the microMIPS delay slot");
            }
        }
        if (options_.mode == IsaMode::Mips16 && fixup) {
            const unsigned kind = fixup->kind;
            const unsigned slot_kind = kind == fixup_mips16_pc8 ? fixup_mips16_slot_pc8
                                     : kind == fixup_mips16_pc5_word ? fixup_mips16_slot_pc5_word
                                     : kind == fixup_mips16_pc5_double ? fixup_mips16_slot_pc5_double : 0;
            if (slot_kind) fixup->kind = static_cast<std::uint16_t>(slot_kind + (compressed_branch_size_ == 4));
        }
    }
    started_ = true;
    mark_compressed(as);
    as.begin_instruction();
    if (longer && fixup) {
        const auto words = [&](std::uint32_t bits, unsigned size) {
            std::vector<std::uint8_t> bytes(size);
            if (size == 4) as.write_integer(std::span(bytes).first(2), bits >> 16);
            as.write_integer(std::span(bytes).last(2), bits & 0xffffU);
            return bytes;
        };
        as.emit_relaxable(words(word, 2), 0, FixupKind{fixup->kind},
                          words(longer->first, 4), 0, FixupKind{longer->second},
                          fixup->expression, fixup->location);
    } else {
        if (fixup) as.add_fixup(FixupKind{fixup->kind}, fixup->expression, fixup->location);
        if (form.size == 4) as.emit_integer(word >> 16, 2);
        as.emit_integer(word & 0xffffU, 2);
    }
    ++emitted_;
    compressed_slot_ = form.slot;
    compressed_branch_size_ = form.size;
    if (form.slot != Slot::None && !options_.noreorder) {
        compressed_nop(as, options_.mode, form.slot == Slot::Long || options_.insn32 ? 4 : 2);
        compressed_slot_ = Slot::None;
    }
}

std::optional<std::uint32_t> compressed_word(const ModelInstruction& entry,
                                             std::span<const OperandValue> values) {
    auto word = static_cast<std::uint32_t>(entry.fixed_bits);
    for (const auto& field : entry.fields) {
        auto value = static_cast<std::uint64_t>(field.register_number
            ? *field.register_number : field.constant);
        for (const auto& term : field.terms) {
            const auto& operand = values[term.operand];
            const auto part = static_cast<std::uint64_t>(term.part == 1 ? operand.base : operand.value);
            value += term.negative ? 0 - part : part;
        }
        const auto mask = static_cast<std::uint32_t>((std::uint64_t{1} << field.width) - 1);
        word |= ((static_cast<std::uint32_t>(value >> field.low)) & mask) << field.shift;
    }
    return word;
}

void MipsTarget::compressed_frame(Assembler& as, Statement& statement,
                                  std::span<const Form> forms, unsigned size, bool save) {
    // Before the frame size, argument registers name the caller's argument
    // area. After it, they name the callee's saved-register area.
    std::optional<unsigned> frame;
    std::uint32_t registers = 0;
    unsigned args = 0;
    unsigned statics = 0;
    for (const auto operand : split_operands(statement.operands.rest())) {
        Cursor cursor(operand, statement.location, false);
        cursor.skip_space();
        if (cursor.peek() != '$') {
            const auto n = as.parse_absolute(cursor);
            if (!n) return;
            if (frame || *n < 0 || *n > 2040 || *n % 8 != 0 || !cursor.at_end()) {
                as.error(statement.location, "expected one frame size in [0, 2040], a multiple of 8");
                return;
            }
            frame = static_cast<unsigned>(*n) / 8;
            continue;
        }
        const auto first = gpr(as, cursor);
        if (!first) return;
        const auto last = cursor.consume("-") ? gpr(as, cursor) : first;
        if (!last) return;
        if (*last < *first || !cursor.at_end()) {
            as.error(statement.location, "invalid save/restore register range");
            return;
        }
        for (unsigned r = *first; r <= *last; ++r) {
            if (*first >= 16 && *first <= 23 && *last == 30 && r >= 24 && r <= 29) continue;
            if ((registers & (1U << r)) != 0 ||
                !((r >= 4 && r <= 7) || (r >= 16 && r <= 23) || r == 30 || r == 31)) {
                as.error(statement.location, "invalid or repeated save/restore register");
                return;
            }
            registers |= 1U << r;
            if (r >= 4 && r <= 7) {
                if (frame) statics |= 1U << (r - 4);
                else args |= 1U << (r - 4);
            }
        }
    }
    if (!frame) {
        as.error(statement.location, "missing save/restore frame size");
        return;
    }
    const auto count_args = static_cast<unsigned>(std::popcount(args));
    const auto count_static = static_cast<unsigned>(std::popcount(statics));
    const auto saved = ((registers >> 18) & 63U) | ((registers >> 24) & 64U);
    const auto count_saved = static_cast<unsigned>(std::popcount(saved));
    if (args != (1U << count_args) - 1 || statics != 16U - (16U >> count_static) ||
        saved != (1U << count_saved) - 1 || (!save && args != 0)) {
        as.error(statement.location, "save/restore needs contiguous argument and extended saved registers");
        return;
    }
    unsigned aregs = count_args == 4 ? 14 : count_static == 4 ? 11 : count_args * 4 + count_static;
    const bool extended = *frame == 0 || *frame > 16 || aregs != 0 || count_saved != 0;
    if (extended && (size == 2 || (!options_.autoextend && size != 4))) {
        as.error(statement.location, "save/restore operands require EXTEND");
        return;
    }
    const auto found = std::ranges::find_if(forms, [&](const Form& form) {
        const auto& encoding = *form.entry->compressed;
        return available(form) && encoding.mode == options_.mode && encoding.operands.size() == 1 &&
               encoding.operands[0].field == (save ? compressed::Field::FrameSave : compressed::Field::FrameRestore) &&
               encoding.extended == (extended || size == 4);
    });
    if (found == forms.end()) {
        as.error(statement.location, "no MIPS16 frame encoding fits the operands");
        return;
    }
    const auto& entry = *found->entry;
    const auto low = ((registers >> 25) & 0x40U) | ((registers >> 11) & 0x20U) |
                     ((registers >> 13) & 0x10U) | (*frame & 15U);
    const auto high = (count_saved << 8) | (*frame & 0xf0U) | aregs;
    OperandValue value{};
    value.value = (high << 7) | low;
    gpr_mask_ |= registers | (1U << 29);
    emit_compressed(as, *entry.compressed, *compressed_word(entry, std::span(&value, 1)),
                    {}, statement.location);
}

void MipsTarget::compressed_multiple(Assembler& as, Statement& statement,
                                     std::span<const Form> forms, unsigned size) {
    const auto location = statement.location;
    const auto operands = split_operands(statement.operands.rest());
    if (operands.size() < 2) {
        as.error(location, "load/store multiple needs a register list and a memory operand");
        return;
    }
    std::uint32_t registers = 0;
    for (const auto operand : std::span(operands).first(operands.size() - 1)) {
        Cursor cursor(operand, location, false);
        const auto first = gpr(as, cursor);
        if (!first) return;
        const auto last = cursor.consume("-") ? gpr(as, cursor) : first;
        if (!last) return;
        if (*last < *first || !cursor.at_end()) {
            as.error(location, "invalid load/store multiple register range");
            return;
        }
        for (unsigned r = *first; r <= *last; ++r) {
            if (*first >= 16 && *first <= 23 && *last == 30 && r >= 24 && r <= 29) continue;
            if ((registers & (1U << r)) != 0 || !((r >= 16 && r <= 23) || r == 30 || r == 31)) {
                as.error(location, "invalid or repeated load/store multiple register");
                return;
            }
            registers |= 1U << r;
        }
    }
    const unsigned saved = ((registers >> 16) & 0xffU) | ((registers >> 22) & 0x100U);
    const auto count = static_cast<unsigned>(std::popcount(saved));
    if (saved != (1U << count) - 1) {
        as.error(location, "load/store multiple needs a contiguous list starting at $s0");
        return;
    }
    Cursor address(operands.back(), location, false);
    std::optional<std::int64_t> offset = 0;
    if (!address.consume("(")) {
        offset = as.parse_absolute(address);
        if (!offset) return;
        if (!address.consume("(")) {
            as.error(location, "expected '(' before the base register");
            return;
        }
    }
    const auto base = gpr(as, address);
    if (!base) return;
    if (!address.consume(")") || !address.at_end()) {
        as.error(location, "expected ')' after the base register");
        return;
    }
    const bool return_address = (registers >> 31) != 0;
    const compressed::Encoding* chosen = nullptr;
    std::uint32_t word = 0;
    for (const auto& form : forms) {
        const auto& entry = *form.entry;
        const auto& encoding = *entry.compressed;
        if (!available(form) || encoding.mode != options_.mode || encoding.operands.size() != 2 ||
            (encoding.wide && !options_.gp64) || encoding.operands[0].field != compressed::Field::RegisterList ||
            (size && encoding.size != size) || (chosen && chosen->size <= encoding.size)) continue;
        const bool short_form = encoding.size == 2;
        const auto& address_type = encoding.operands[1];
        if (address_type.reg == compressed::Register::Stack && *base != 29) continue;
        if (short_form && (!return_address || count < 1 || count > 4)) continue;
        const auto scaled = compressed_value(address_type, *offset);
        if (!scaled) continue;
        OperandValue values[2]{};
        values[0].value = short_form ? count - 1 : count | (return_address ? 16U : 0U);
        values[1].value = *scaled;
        values[1].base = *base;
        const auto encoded = compressed_word(entry, values);
        if (!encoded) continue;
        chosen = &encoding;
        word = *encoded;
        if (short_form) break;
    }
    if (!chosen) {
        as.error(location, "register list or offset does not fit load/store multiple");
        return;
    }
    gpr_mask_ |= registers | (1U << *base);
    emit_compressed(as, *chosen, word, {}, location);
}

void MipsTarget::compressed_instruction(Assembler& as, Statement& statement,
                                        std::string_view mnemonic) {
    using namespace compressed;
    const bool m16 = options_.mode == IsaMode::Mips16;
    unsigned size = 0;
    bool explicit_extend = false;
    std::string widthless;
    const auto dot = mnemonic.find('.');
    const auto named_available = [&] {
        load_forms(mnemonic);
        const auto bucket = compressed_forms_.find(mnemonic);
        return bucket != compressed_forms_.end() &&
               std::ranges::any_of(bucket->second, [&](const Form& form) {
                   return form.entry->compressed->mode == options_.mode && available(form);
               });
    };
    if (m16 && (mnemonic.ends_with(".e") || mnemonic.ends_with(".t"))) {
        explicit_extend = mnemonic.ends_with(".e");
        size = explicit_extend ? 4 : 2;
        mnemonic.remove_suffix(2);
    } else if (!m16 && !named_available()) {
        auto stem = mnemonic.substr(0, dot);
        if (stem.ends_with("16") || stem.ends_with("32")) {
            size = stem.ends_with("16") ? 2 : 4;
            stem.remove_suffix(2);
            if (dot == std::string_view::npos) mnemonic = stem;
            else {
                widthless = std::string(stem) + std::string(mnemonic.substr(dot));
                mnemonic = widthless;
            }
        }
    }
    const auto location = statement.location;
    if (!m16 && options_.insn32) {
        if (size == 2) {
            as.error(location, "16-bit microMIPS instruction is unavailable in insn32 mode");
            return;
        }
        size = 4;
    }
    const bool r6 = (options_.architecture.isa & isa_r6) != 0;
    if (r6 && m16) {
        as.error(location, "MIPS16e is unavailable on Release 6");
        return;
    }
    load_forms(mnemonic);
    const auto bucket = compressed_forms_.find(mnemonic);
    const auto forms = bucket == compressed_forms_.end() ? std::span<const Form>{}
                                                         : std::span<const Form>(bucket->second);
    for (const auto& form : forms) {
        const auto& encoding = *form.entry->compressed;
        if (!available(form) || encoding.mode != options_.mode || encoding.operands.empty()) continue;
        const auto field = encoding.operands.front().field;
        if (field == Field::FrameSave || field == Field::FrameRestore) {
            compressed_frame(as, statement, forms, size, field == Field::FrameSave);
            return;
        }
        if (field == Field::RegisterList) {
            compressed_multiple(as, statement, forms, size);
            return;
        }
    }
    struct Parsed {
        static constexpr unsigned pc_number() { return 32; }
        std::optional<unsigned> reg;
        std::optional<unsigned> index;
        std::optional<Immediate> immediate;
        std::optional<std::int64_t> value;
        bool memory{};
    };
    const auto parse_register = [&](Cursor& cursor) -> std::optional<unsigned> {
        if (const auto cc = condition_code(cursor, "$fcc")) return 96U + *cc;
        if (const auto cc = condition_code(cursor, "$cc")) return 96U + *cc;
        if (const auto accumulator = condition_code(cursor, "$ac")) {
            if (*accumulator < 4) return 104U + *accumulator;
            as.error(cursor.location(), "expected an accumulator $ac0-$ac3");
            return {};
        }
        auto probe = cursor;
        if (probe.consume("$f") && probe.peek() >= '0' && probe.peek() <= '9') {
            const auto number = fpr(as, cursor);
            if (number) return *number + 64;
            return {};
        }
        if (probe.consume("$pc") || probe.consume("pc")) {
            if (probe.at_end() || probe.peek() == ')') {
                cursor = probe;
                return Parsed::pc_number();
            }
        }
        return gpr(as, cursor);
    };
    std::vector<Parsed> operands;
    for (const auto operand : split_operands(statement.operands.rest())) {
        Cursor cursor(operand, location, false);
        cursor.skip_space();
        Parsed parsed;
        if ((cursor.peek() == '$' && !operand.starts_with("$L")) || trimmed(operand) == "pc") {
            parsed.reg = parse_register(cursor);
            if (!parsed.reg) return;
            if (cursor.consume("(")) {
                parsed.index = parsed.reg;
                parsed.memory = true;
                parsed.reg = parse_register(cursor);
                if (!parsed.reg) return;
                if (!cursor.consume(")")) {
                    as.error(cursor.location(), "expected ')' after base register");
                    return;
                }
            }
        } else {
            auto base = cursor;
            if (base.consume("(") && base.peek() == '$') {
                parsed.immediate = Immediate{std::nullopt, as.constant(0, location), location};
            } else {
                parsed.immediate = immediate(as, cursor);
                if (!parsed.immediate) return;
            }
            parsed.value = as.absolute_now(parsed.immediate->expression);
            if (cursor.consume("(")) {
                parsed.memory = true;
                parsed.reg = parse_register(cursor);
                if (!parsed.reg) return;
                if (!cursor.consume(")")) {
                    as.error(cursor.location(), "expected ')' after base register");
                    return;
                }
            }
        }
        if (!cursor.at_end()) {
            as.error(cursor.location(), "unexpected text after compressed operand");
            return;
        }
        operands.push_back(parsed);
    }
    const auto encode_register = [&](Register kind, unsigned number) -> std::optional<unsigned> {
        switch (kind) {
        case Register::Gpr: case Register::Split: case Register::TiedGpr:
        case Register::PairFirst: case Register::PairSecond:
        case Register::Cp0: case Register::Cp2:
            if (number < 32) return number;
            break;
        case Register::Nonzero:
            if (number > 0 && number < 32) return number;
            break;
        case Register::MoveSource: {
            constexpr unsigned registers[]{0, 17, 2, 3, 16, 18, 19, 20};
            const auto found = std::find(std::begin(registers), std::end(registers), number);
            if (found != std::end(registers)) return static_cast<unsigned>(found - std::begin(registers));
            break;
        }
        case Register::Fpr64:
            if (options_.fpr != FprMode::Fp64 && (number & 1)) break;
            [[fallthrough]];
        case Register::Fpr:
            if (number >= 64 && number < 96 && !model_.soft_float) return number - 64;
            break;
        case Register::Cp1:
            if (!model_.soft_float && (number < 32 || (number >= 64 && number < 96)))
                return number & 31U;
            break;
        case Register::Fcc:
            if (!model_.soft_float && number >= 96 && number < 104) return number - 96;
            break;
        case Register::DspAccumulator:
            if (number >= 104 && number < 108) return number - 104;
            break;
        case Register::Store:
            if (number == 0 || number == 17) return number & 1U;
            if (number >= 2 && number <= 7) return number;
            break;
        case Register::Compact:
            if (number == 16 || number == 17 || (number >= 2 && number <= 7)) return number & 7U;
            break;
        case Register::Zero: if (number == 0) return 0; break;
        case Register::Stack: if (number == 29) return 0; break;
        case Register::Global: if (number == 28) return 0; break;
        case Register::Return: if (number == 31) return 0; break;
        case Register::Pc: if (number == Parsed::pc_number()) return 0; break;
        case Register::None: break;
        }
        return {};
    };
    struct Match {
        const ModelInstruction* entry{};
        std::uint32_t word{};
        std::optional<PendingFixup> fixup;
        bool pc_relative{};
    };
    const auto match = [&](const Form& candidate) -> std::optional<Match> {
        const auto& entry = *candidate.entry;
        const auto& form = *entry.compressed;
        if (!available(candidate) || form.mode != options_.mode || (form.wide && !options_.gp64))
            return {};
        if (size && size != form.size) return {};
        if (!m16 && options_.insn32 && form.slot == Slot::Short) return {};
        if (form.extended && !options_.autoextend && !explicit_extend) return {};
        if (compressed_slot_ == Slot::Long && size == 0 && form.size != 4 && mnemonic == "nop")
            return {};
        if (compressed_slot_ == Slot::Short && size == 0 && form.size != 2) return {};
        if (form.operands.size() != operands.size()) return {};
        Match result{};
        result.entry = &entry;
        std::vector<OperandValue> values(operands.size());
        for (std::size_t index = 0; index < operands.size(); ++index) {
            auto field = form.operands[index];
            const auto& arg = operands[index];
            if (arg.memory != field.memory ||
                arg.reg.has_value() != (field.reg != Register::None) ||
                arg.index.has_value() != (field.field == Field::Index) ||
                arg.immediate.has_value() != (field.field != Field::None && field.field != Field::Index))
                return {};
            if (arg.reg) {
                const auto encoded = encode_register(field.reg, *arg.reg);
                if (!encoded) return {};
                (field.memory ? values[index].base : values[index].value) = *encoded;
            }
            if (arg.index) {
                if (*arg.index >= 32) return {};
                values[index].value = *arg.index;
            }
            if (!arg.immediate) continue;
            const auto& operand = *arg.immediate;
            unsigned fix = 0;
            switch (field.field) {
            case Field::Jump:
            case Field::Exchange:
                if (operand.relocation) return {};
                fix = m16 ? (field.field == Field::Exchange ? static_cast<unsigned>(fixup_mips16_jalx)
                                                           : fixup_compressed_reloc + r_mips16_26)
                           : field.field == Field::Exchange ? static_cast<unsigned>(fixup_micro_jalx)
                             : fixup_compressed_reloc + r_micromips_26_s1;
                break;
            case Field::Branch:
                if (operand.relocation || arg.value) return {};
                result.pc_relative = true;
                if (m16) {
                    fix = form.extended ? fixup_compressed_reloc + r_mips16_pc16_s1
                        : static_cast<unsigned>(field.bits == 8 ? fixup_mips16_b8 : fixup_mips16_b11);
                } else {
                    fix = fixup_compressed_reloc + (field.bits == 7 ? r_micromips_pc7_s1
                        : field.bits == 10 ? r_micromips_pc10_s1 : field.bits == 21 ? r_micromips_pc21_s1
                        : field.bits == 26 ? r_micromips_pc26_s1 : r_micromips_pc16_s1);
                }
                break;
            case Field::PcRelative:
                if (operand.relocation) return {};
                if (!arg.value) {
                    fix = fixup_compressed_reloc + (field.bits == 23 ? r_micromips_pc23_s2
                        : field.bits == 19 ? r_micromips_pc19_s2 : r_micromips_pc18_s3);
                }
                break;
            case Field::PcAddress:
                if (!arg.memory && mnemonic != "addiu" && mnemonic != "daddiu" && arg.value) return {};
                if (!operand.relocation && !arg.value) {
                    result.pc_relative = true;
                    fix = field.scale == 3 ? (form.extended ? fixup_mips16_pc16_double : fixup_mips16_pc5_double)
                        : form.extended ? fixup_mips16_pc16
                        : field.bits == 5 ? fixup_mips16_pc5_word : fixup_mips16_pc8;
                }
                if (form.extended) field.field = Field::ExtendPcAddress;
                break;
            default: break;
            }
            if (!fix && operand.relocation) {
                const auto part = field.memory ? 2U : 0U;
                std::uint32_t mask = 0;
                for (const auto& bits : entry.fields) {
                    if (bits.terms.size() == 1 && bits.constant == 0 && !bits.terms.front().negative &&
                        bits.terms.front().operand == index && bits.terms.front().part == part)
                        mask |= ((1U << bits.width) - 1) << bits.shift;
                }
                if (!m16 && field.reg == Register::Global && field.field == Field::Signed &&
                    field.bits == 7 && field.scale == 2 && mask == 0x7f &&
                    *operand.relocation == fixup_gprel16) {
                    fix = fixup_compressed_reloc + r_micromips_gprel7_s2;
                } else {
                    if (field.bits != 16 || (m16 && !form.extended) ||
                        mask != (m16 ? mips16_extend_mask : 0xffffU)) return {};
                    if (!m16 && *operand.relocation == fixup_gp_disp_hi16) fix = fixup_micro_gp_disp_hi16;
                    else if (!m16 && *operand.relocation == fixup_gp_disp_lo16) fix = fixup_micro_gp_disp_lo16;
                    else {
                        const auto type = compressed_relocation(options_.mode, compressed_operator(*operand.relocation));
                        if (!type) return {};
                        fix = fixup_compressed_reloc + type;
                    }
                }
            }
            if (fix) {
                if (result.fixup) return {};
                result.fixup = PendingFixup{static_cast<std::uint16_t>(fix), operand.expression,
                                            operand.location};
            } else {
                if (!arg.value) return {};
                const auto encoded = compressed_value(field, *arg.value);
                if (!encoded) return {};
                values[index].value = *encoded;
            }
        }
        if (!form.operands.empty() && form.operands.front().reg == Register::PairFirst) {
            // MD00582 Table 5.13 defines the pairs that fit enc_dest.
            constexpr std::pair<unsigned, unsigned> pairs[]{
                {5, 6}, {5, 7}, {6, 7}, {4, 21}, {4, 22}, {4, 5}, {4, 6}, {4, 7},
            };
            const auto found = std::find(std::begin(pairs), std::end(pairs),
                                         std::pair{*operands[0].reg, *operands[1].reg});
            if (found == std::end(pairs)) return {};
            values[0].value = found - std::begin(pairs);
        }
        for (const auto& constraint : entry.constraints) {
            auto sum = static_cast<std::uint64_t>(constraint.constant);
            for (const auto& term : constraint.terms) {
                const auto& arg = operands[term.operand];
                const auto part = term.part != 2 && arg.reg
                    ? static_cast<std::int64_t>(*arg.reg) : arg.value.value_or(0);
                const auto bits = static_cast<std::uint64_t>(part);
                sum += term.negative ? 0 - bits : bits;
            }
            if (!constraint.holds(static_cast<std::int64_t>(sum))) return {};
        }
        const auto word = compressed_word(entry, values);
        if (!word) return {};
        result.word = *word;
        return result;
    };
    const auto short_gp = [&](const Match& candidate) {
        return size == 0 && candidate.fixup &&
               candidate.fixup->kind == fixup_compressed_reloc + r_micromips_gprel7_s2;
    };
    std::optional<Match> chosen;
    std::optional<std::pair<std::uint32_t, std::uint16_t>> longer;
    for (const auto& form : forms) {
        auto found = match(form);
        if (!found) continue;
        const auto& encoding = *found->entry->compressed;
        // A symbolic GP offset has no known short range until link time.
        // Prefer its full-width field unless the statement selects the short form.
        if (!chosen || (!m16 && !short_gp(*found) &&
                        (short_gp(*chosen) || encoding.size < chosen->entry->compressed->size))) {
            chosen = std::move(found);
            if ((!chosen->pc_relative || size || compressed_slot_ == Slot::Short) &&
                (m16 || (encoding.size == 2 && !short_gp(*chosen)))) break;
        } else if (chosen->entry->compressed->size == 2 && encoding.size == 4 &&
                   chosen->pc_relative && found->pc_relative && found->fixup) {
            longer.emplace(found->word, found->fixup->kind);
            break;
        }
    }
    if (!chosen) {
        as.error(location, "no " + std::string(m16 ? "MIPS16e" : "microMIPS") +
                           " encoding of '" + std::string(statement.name) + "' fits the operands");
        return;
    }
    const auto& encoding = *chosen->entry->compressed;
    for (std::size_t i = 0; i < operands.size(); ++i) {
        const auto& operand = operands[i];
        if (operand.index) gpr_mask_ |= 1U << *operand.index;
        if (!operand.reg) continue;
        const auto reg = encoding.operands[i].reg;
        if (reg == Register::Cp0 || reg == Register::Cp1 || reg == Register::Cp2) {
            if (!model_.gnu)
                cpr_mask_[reg == Register::Cp0 ? 0 : reg == Register::Cp1 ? 1 : 2] |= 1U << (*operand.reg & 31U);
        } else if (*operand.reg < 32) gpr_mask_ |= 1U << *operand.reg;
        else if (*operand.reg >= 64 && *operand.reg < 96) cpr_mask_[1] |= 1U << (*operand.reg - 64);
    }
    if (std::ranges::any_of(chosen->entry->writes, [](const ModelEffect& effect) {
            return effect.kind == ModelEffect::Kind::Register && effect.name == "ra";
        })) gpr_mask_ |= 1U << 31;
    emit_compressed(as, encoding, chosen->word, chosen->fixup, location, longer);
}

void MipsTarget::instruction(Assembler& as, Statement& statement) {
    const auto name = lower(statement.name);
    if (options_.mode != IsaMode::Standard) {
        compressed_instruction(as, statement, name);
        return;
    }
    auto& cursor = statement.operands;
    const auto location = statement.location;
    numeric_fpr_ = false;
    if ((options_.architecture.features & bit(Feature::Rsp)) &&
        (name == "jalx" || name == "div" || name == "divu" || name == "rem" || name == "remu")) {
        as.error(location, "instruction '" + name + "' is not available on the RSP");
        return;
    }
    if (name == "jalx" && (options_.architecture.isa & isa_r6) == 0) {
        const auto target = as.parse_expression(cursor);
        if (!target) return;
        if (!cursor.at_end()) {
            as.error(cursor.location(), "unexpected operand of jalx");
            return;
        }
        Effects effects{};
        effects.flags = effect::transfer | effect::delayed;
        effects.gpr_write = 1U << 31;
        append(as, 0b011101U << 26, PendingFixup{fixup_standard_jalx, *target, location}, effects);
        return;
    }
    if ((pic_ || model_.gnu) && (name == "la" || name == "dla")) {
        pic_la(as, statement, name == "dla");
        return;
    }
    const bool pair = model_.gnu && !options_.gp64 && (name == "ld" || name == "sd");
    const auto arithmetic = name.starts_with("dd") || name.starts_with("dr") ?
                            std::string_view(name).substr(1) : std::string_view(name);
    if (model_.gnu && (arithmetic == name || has_64bit_registers(options_.architecture.isa)) &&
        (options_.architecture.isa & isa_r6) == 0 &&
        (arithmetic == "div" || arithmetic == "rem" || arithmetic == "divu" || arithmetic == "remu")) {
        const auto args = split_operands(cursor.rest());
        if (args.size() != 3 || !arithmetic.starts_with("div") || !args.back().starts_with('$') ||
            (args.front() != "$zero" && args.front() != "$0")) {
            divide_macro(as, statement, name);
            return;
        }
    }
    const auto& spelling = pair ? (name == "ld" ? "lw" : "sw") : name;
    load_forms(spelling);
    auto found = forms_.find(spelling);
    std::string_view suffix;
    if (found == forms_.end() && name.starts_with('v') && !name.ends_with('.')) {
        if (const auto dot = name.find('.'); dot != name.npos) {
            const auto stem = std::string_view(name).substr(0, dot);
            load_forms(stem);
            found = forms_.find(stem);
            suffix = std::string_view(name).substr(dot + 1);
        }
    }
    if (found == forms_.end()) {
        as.error(location, "unknown instruction '" + std::string(statement.name) + "'");
        return;
    }
    if (pic_ && (name == "j" || name == "jal")) {
        auto probe = cursor;
        probe.skip_space();
        if (probe.peek() != '$') {
            pic_jump(as, name == "jal", statement);
            return;
        }
    }
    const auto& forms = found->second;
    // The first form the current ISA has whose operands the text has the
    // shape of and whose immediates take their values; without one, the
    // first form it has reports why the operands do not fit.
    const auto operands = split_operands(cursor.rest());
    std::vector<const Form*> candidates;
    const Form* unavailable = nullptr;
    for (const auto& form : forms) {
        if (form.features != bit(Feature::Vu0) && form.features != bit(Feature::Rsp) &&
            !shape_matches(*form.entry, operands)) continue;
        if (available(form)) {
            candidates.push_back(&form);
        } else if (!unavailable) {
            unavailable = &form;
        }
    }
    const Form* chosen = candidates.empty() ? nullptr : candidates.front();
    if (candidates.size() > 1) {
        const auto fitting = fitting_form(as, cursor, candidates, operands);
        if (!fitting) return;
        chosen = *fitting;
    }
    if (!chosen && !unavailable) {
        for (const auto& form : forms) {
            if (available(form)) {
                chosen = &form;
                break;
            }
        }
    }
    if (!chosen) {
        const bool other = std::any_of(forms.begin(), forms.end(),
                                       [&](const Form& form) { return available(form); });
        as.error(location, "instruction '" + name + "'" + (other ? " with these operands" : "") +
                               " is not available in " +
                               std::string(isa_level(options_.architecture.isa).name));
        return;
    }
    // With 32-bit GPRs GNU as expands ld and sd into word pairs.
    if (!model_.gnu && !options_.gp64 && (name == "ld" || name == "sd")) {
        as.error(location, "'" + name + "' with 32-bit GPRs is a two-word macro that is not "
                               "supported; select 64-bit GPRs with \".set gp=64\" or "
                               "\".set mips3\"");
        return;
    }
    const auto& entry = *chosen->entry;
    const bool vu = chosen->features == bit(Feature::Vu0);
    if (!vu && !suffix.empty()) {
        as.error(location, "unexpected instruction suffix");
        return;
    }
    auto values = chosen->features == bit(Feature::Rsp) ? rsp_operands(as, cursor, entry) :
                  vu ? vu_operands(as, cursor, entry, suffix) : parse_operands(as, cursor, entry, name);
    if (!values) return;
    if (pair || (values->size() == 2 && (*values)[1].address_macro &&
                 entry.operands[1].type.relocated_bits == 16)) {
        address_macro(as, chosen, *values, pair);
        return;
    }
    if (values->size() == 2 && (*values)[1].address_macro) {
        const auto& memory = entry.operands[1].type;
        if (memory.offset_minimum == 0 && memory.offset_maximum == 0) {
            as.error((*values)[1].location, "instruction '" + name +
                     "' requires a base register without an offset");
            return;
        }
        expand_short_memory(as, *chosen, *values);
        return;
    }
    if (!entry.macro.empty()) {
        // li and dli.
        const bool wide = entry.macro == "dli";
        const auto target = static_cast<unsigned>((*values)[0].value);
        const auto& value = (*values)[1];
        if (value.fixup) {
            put(as, "addiu", {target, 0}, value.fixup, value.location);
            return;
        }
        if (const auto number = as.absolute_now(value.expression)) {
            load_immediate(as, target, *number, wide, value.location);
            return;
        }
        if (wide) {
            (void)as.parse_absolute(cursor);
            as.error(value.location, "dli needs a value known before layout");
            return;
        }
        // A value only layout settles, such as a label difference: one addiu,
        // as GNU as assumes, whose immediate must then fit.
        std::vector<OperandValue> addiu(3);
        addiu[0].value = target;
        const auto symbol = as.evaluate(value.expression, false);
        const auto kind = model_.gnu && symbol && symbol->add && !symbol->subtract ? fixup_lo16 : fixup_signed16;
        addiu[2].fixup = PendingFixup{kind, value.expression, value.location};
        (void)emit(as, named("addiu"), addiu);
        return;
    }
    if (!entry.expands.empty() || !entry.otherwise.empty()) {
        expand(as, entry, *values, location);
        return;
    }
    for (const auto& constraint : entry.constraints) {
        std::int64_t sum = constraint.constant;
        for (const auto& term : constraint.terms) {
            const auto part = (*values)[term.operand].value;
            sum += term.negative ? -part : part;
        }
        if (!constraint.holds(sum)) {
            as.error((*values)[constraint.terms.back().operand].location,
                     "the operands of '" + name + "' must satisfy " + constraint.text);
            return;
        }
    }
    const auto storage = [&](unsigned index) {
        const auto& operand = entry.operands[index];
        const auto first = operand.type.kind == OperandKind::Memory ? (*values)[index].base : (*values)[index].value;
        const auto span = type_id(operand) == OperandTypeId::Fpr64 && options_.fpr != FprMode::Fp64 ? 2U : 1U;
        return std::tuple{operand.type.register_class, first, span};
    };
    for (const auto& group : entry.distinct) {
        for (std::size_t i = 0; i < group.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                const auto [left_bank, left, left_span] = storage(group[i]);
                const auto [right_bank, right, right_span] = storage(group[j]);
                if (left_bank == right_bank && left < right + right_span && right < left + left_span) {
                    as.error((*values)[group[i]].location,
                             "the operands of '" + name + "' must use distinct registers");
                    return;
                }
            }
        }
    }
    (void)emit(as, *chosen, *values);
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

std::optional<Architecture> MipsTarget::named_architecture(Assembler& as, std::string_view option,
                                                           SourceLocation location, bool& matched) {
    const auto level = std::find_if(isa_levels.begin(), isa_levels.end(),
                                    [&](const IsaLevel& entry) { return entry.name == option; });
    std::string_view name;
    if (option.starts_with("arch=")) {
        name = option.substr(5);
    } else if (level != isa_levels.end()) {
        name = option;
    } else {
        matched = false;
        return std::nullopt;
    }
    matched = true;
    // For assembler input, `mipsN` is the model's CPU of that name with
    // exactly that level, as GNU as selects the ISA's generic CPU; the
    // compiler's `.set mipsN` changes only the level of its CPU.
    const auto& table = *subtarget_.target().subtargets;
    if (!model_.gnu && level != isa_levels.end()) {
        return with_level(table, options_.architecture, level->name, true);
    }
    if (auto cpu = cpu_architecture(subtarget_, name)) {
        if (level != isa_levels.end()) return with_level(table, *cpu, level->name, false);
        return cpu;
    }
    if (level != isa_levels.end()) {
        return with_level(table, options_.architecture, level->name, false);
    }
    as.error(location, "unknown CPU '" + std::string(name) + "'");
    return std::nullopt;
}

MipsTarget::OptionResult MipsTarget::code_option(Assembler& as, std::string_view option,
                                                 SourceLocation location, Settings& settings) {
    if (option.starts_with("at=")) {
        Cursor cursor(option.substr(3), location, false);
        const auto number = gpr(as, cursor);
        if (!number) return OptionResult::Failed;
        if (*number != 1) {
            as.error(location, "only $1 can be the assembler temporary");
            return OptionResult::Failed;
        }
        settings.at = true;
    } else if (option == "at") {
        settings.at = true;
    } else if (option == "noat") {
        settings.at = false;
    } else if (option == "move" || option == "novolatile") {
        settings.move = true;
    } else if (option == "nomove" || option == "volatile") {
        settings.move = false;
    } else if (option == "sym32" || option == "nosym32") {
        settings.sym32 = option == "sym32";
    } else if (option == "gp=32" || option == "gp=64") {
        settings.gp64 = option == "gp=64";
    } else if (option == "fp=32" || option == "fp=xx" || option == "fp=64") {
        settings.fpr = option == "fp=32" ? FprMode::Fp32 : option == "fp=xx" ? FprMode::Fpxx
                                                                             : FprMode::Fp64;
    } else if (option == "oddspreg" || option == "nooddspreg") {
        settings.odd_spreg = option == "oddspreg";
    } else if (option == "autoextend" || option == "noautoextend") {
        settings.autoextend = option == "autoextend";
    } else if (option == "insn32" || option == "noinsn32") {
        settings.insn32 = option == "insn32";
    } else if (option == "softfloat" || option == "hardfloat" || option == "singlefloat" ||
               option == "doublefloat" || option == "bopt" || option == "nobopt") {
        // These select checks or macro forms Cross does not implement.
    } else {
        bool matched = false;
        const auto architecture = named_architecture(as, option, location, matched);
        if (!matched) return OptionResult::Unknown;
        if (!architecture) return OptionResult::Failed;
        settings.architecture = *architecture;
        return OptionResult::Architecture;
    }
    return OptionResult::Handled;
}

void MipsTarget::set_directive(Assembler& as, Statement& statement) {
    auto& cursor = statement.operands;
    {
        // `.set NAME, VALUE` assigns a symbol.
        auto probe = cursor;
        if (probe.symbol_name()) {
            probe.skip_space();
            if (probe.peek() == ',') {
                as.assignment_statement(statement);
                return;
            }
        }
    }
    started_ = true;
    const auto option = lower(trimmed(cursor.rest()));
    const auto location = statement.location;
    if (option.empty()) {
        as.error(location, "expected a .set option");
        return;
    }
    if (option == "mips16" || option == "micromips") {
        const auto mode = option == "mips16" ? IsaMode::Mips16 : IsaMode::MicroMips;
        if ((options_.mode != IsaMode::Standard && options_.mode != mode) ||
            (compressed_flags_ & (mode == IsaMode::Mips16 ? ef_mips_micromips : ef_mips_mips16))) {
            as.error(location, "MIPS16e and microMIPS cannot be used in the same object");
            return;
        }
        switch_mode(as, mode);
    } else if (option == "nomips16" || option == "nomicromips") {
        if (options_.mode == (option == "nomips16" ? IsaMode::Mips16 : IsaMode::MicroMips))
            switch_mode(as, IsaMode::Standard);
    } else if (option == "reorder") {
        if (options_.noreorder) end_noreorder(as);
        options_.noreorder = false;
    } else if (option == "noreorder") {
        if (!options_.noreorder) start_noreorder(as);
        options_.noreorder = true;
        noreorder_ = true;
    } else if (option == "macro") {
        options_.macro = true;
    } else if (option == "nomacro") {
        options_.macro = false;
    } else if (option == "push") {
        stack_.push_back(options_);
    } else if (option == "pop") {
        if (stack_.empty()) {
            as.error(location, ".set pop without a matching .set push");
            return;
        }
        const auto restored = stack_.back();
        stack_.pop_back();
        switch_mode(as, restored.mode);
        if (restored.noreorder && !options_.noreorder) {
            start_noreorder(as);
            noreorder_ = true;
        } else if (!restored.noreorder && options_.noreorder) {
            end_noreorder(as);
        }
        options_ = restored;
    } else if (option == "mips0" || option == "arch=default") {
        options_.architecture = file_.architecture;
        options_.gp64 = file_.gp64;
        options_.fpr = file_.fpr;
    } else if (option == "gp=default") {
        options_.gp64 = file_.gp64;
    } else if (option == "fp=default") {
        options_.fpr = file_.fpr;
    } else {
        switch (code_option(as, option, location, options_)) {
        case OptionResult::Unknown:
            as.error(location, "unsupported .set option '" + option + "'");
            return;
        case OptionResult::Failed:
        case OptionResult::Handled:
            return;
        case OptionResult::Architecture: {
            // As in GNU as, selecting an ISA fixes the register widths it
            // has.
            const auto isa = options_.architecture.isa;
            if (isa == isa_mips1) options_.fpr = FprMode::Fp32;
            options_.gp64 = has_64bit_registers(isa);
            if (options_.fpr != FprMode::Fpxx) {
                options_.fpr = options_.gp64 || (isa & isa_r6) != 0 ? FprMode::Fp64
                                                                   : FprMode::Fp32;
            }
            return;
        }
        }
    }
}

void MipsTarget::module_directive(Assembler& as, Statement& statement) {
    auto& cursor = statement.operands;
    const auto option = lower(trimmed(cursor.rest()));
    // The integrated assembler gets the compiler's FP64A mode directly.
    if (!model_.gnu && model_.fp_abi == 7 &&
        (option == "fp=64" || option == "nooddspreg")) return;
    const auto location = statement.location;
    if (started_) {
        as.error(location, ".module is not permitted after code or a .set directive");
        return;
    }
    auto settings = options_;
    if (option == "softfloat" || option == "hardfloat") {
        model_.soft_float = option == "softfloat";
    } else if (option == "singlefloat" || option == "doublefloat") {
        model_.single_float = option == "singlefloat";
    } else {
        switch (code_option(as, option, location, settings)) {
        case OptionResult::Unknown:
            as.error(location, "unsupported .module option '" + option + "'");
            return;
        case OptionResult::Failed:
            return;
        case OptionResult::Handled:
            if (option.starts_with("gp=")) gp_explicit_ = true;
            if (option.starts_with("fp=")) fp_explicit_ = true;
            if (option.ends_with("oddspreg")) odd_spreg_explicit_ = true;
            break;
        case OptionResult::Architecture:
            // The file's widths follow the new ISA unless given.
            if (!gp_explicit_) {
                settings.gp64 = has_64bit_registers(settings.architecture.isa) &&
                                abi_gpr_bits(subtarget_.abi_info()) == 64;
            }
            if (!fp_explicit_ && settings.fpr != FprMode::Fpxx) {
                settings.fpr = settings.gp64 || (settings.architecture.isa & isa_r6) != 0
                                   ? FprMode::Fp64
                                   : FprMode::Fp32;
            }
            break;
        }
    }
    if (!odd_spreg_explicit_) {
        settings.odd_spreg = settings.fpr != FprMode::Fpxx && !model_.soft_float;
    }
    // GNU as checks the file's widths against the ABI's registers.
    if (abi_gpr_bits(subtarget_.abi_info()) == 32) {
        if (settings.gp64) {
            as.error(location, "gp=64 needs an ABI with 64-bit registers, not " +
                                   std::string(subtarget_.abi()));
            return;
        }
        if (option == "fp=64") {
            as.warning(location, "fp=64 with the 32-bit registers of the " +
                                     std::string(subtarget_.abi()) + " ABI");
        }
    }
    options_ = settings;
    file_ = settings;
    model_.architecture = file_.architecture;
    model_.isa64 = has_64bit_registers(file_.architecture.isa);
    model_.gp64 = file_.gp64;
    model_.fpr_mode = file_.fpr;
    model_.odd_spreg = file_.odd_spreg;
    gnu_floating_abi(model_);
}

void MipsTarget::end_procedure(Assembler& as, Statement& statement) {
    auto& cursor = statement.operands;
    std::optional<assembler::SymbolId> symbol = procedure_.symbol;
    if (!cursor.at_end()) {
        const auto name = cursor.symbol_name();
        if (!name) {
            as.error(cursor.location(), "expected a symbol name");
            return;
        }
        symbol = as.symbol(*name, statement.location);
    }
    if (!cursor.at_end()) {
        as.error(cursor.location(), "unexpected text after .end");
        return;
    }
    if (!symbol) {
        as.error(statement.location, ".end without a procedure name");
        return;
    }
    // The size ends before any hazard nops the end of the code needs.
    const auto end = as.temporary_label();
    flush(as);
    const auto pdr = as.section(".pdr", elf::sht_progbits, 0);
    auto& section = as.section(pdr);
    section.alignment = std::max<std::uint64_t>(section.alignment, 4);
    as.push_section(pdr);
    as.emit_value(as.symbol_reference(*symbol, statement.location), 4, statement.location);
    for (const auto value : {std::int64_t{procedure_.gpr_mask}, procedure_.gpr_offset,
                             std::int64_t{procedure_.fpr_mask}, procedure_.fpr_offset,
                             procedure_.frame_offset, std::int64_t{procedure_.frame_register},
                             std::int64_t{procedure_.return_register}}) {
        as.emit_integer(static_cast<std::uint64_t>(value), 4);
    }
    as.pop_section(statement.location);
    // .end sets the size; a later .size replaces it.
    as.symbol(*symbol).size = as.binary(assembler::Operator::Subtract,
                                        as.symbol_reference(end, statement.location),
                                        as.symbol_reference(*symbol, statement.location));
    procedure_ = {};
}

void MipsTarget::align_with_labels(Assembler& as, std::uint64_t alignment,
                                   std::optional<std::uint8_t> fill,
                                   const std::vector<SymbolId>& labels) {
    as.emit_alignment(alignment, fill, 0);
    for (const auto label : labels) as.move_label(label);
}

void MipsTarget::align_data(Assembler& as, std::string_view name) {
    unsigned size = 0;
    if (name == ".half" || name == ".hword" || name == ".short") size = 2;
    else if (name == ".word" || name == ".int" || name == ".long" || name == ".float" ||
             name == ".single") size = 4;
    else if (name == ".dword" || name == ".quad" || name == ".double") size = 8;
    else return;
    const auto labels = labels_;
    flush(as);
    if (auto_align_) align_with_labels(as, size, std::nullopt, labels);
}

bool MipsTarget::directive(Assembler& as, Statement& statement) {
    const auto name = lower(statement.name);
    auto& cursor = statement.operands;
    if (name == ".set") {
        set_directive(as, statement);
        return true;
    }
    if (name == ".module") {
        module_directive(as, statement);
        return true;
    }
    if (model_.gnu && name == ".file") {
        // GNU as on MIPS names the file with the first .file, numbered or
        // not; the numbered form also enters the line table.
        auto probe = cursor;
        probe.skip_space();
        const bool numbered = probe.peek() != '"';
        if (numbered && !as.parse_absolute(probe)) return true;
        const auto file = probe.string_literal(as.diagnostics());
        if (!file) return false;
        if (!file_seen_) as.add_file_symbol(*file);
        file_seen_ = true;
        return !numbered;
    }
    const auto enable_abicalls = [&] {
        pic_ = abicalls_ = true;
        if (explicit_limit_ && small_data_limit_ != 0)
            as.warning(statement.location, "-G may not be used with SVR4 PIC code");
        small_data_limit_ = 0;
    };
    if (name == ".option") {
        const auto option = cursor.identifier();
        if (option && *option == "pic0") {
            pic_ = false;
        } else if (option && *option == "pic2") {
            enable_abicalls();
        } else {
            as.error(statement.location, "unsupported .option");
        }
        if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after .option");
        return true;
    }
    if (name == ".abicalls") {
        enable_abicalls();
        return true;
    }
    if (name == ".cpload" || name == ".cprestore" || name == ".cpsetup" || name == ".cplocal" ||
        name == ".cpreturn" || name == ".cpadd") {
        pic_directive(as, name, statement);
        return true;
    }
    if (name == ".gpword" || name == ".gpdword" || name == ".dtprelword" ||
        name == ".dtpreldword" || name == ".tprelword" || name == ".tpreldword") {
        relocated_data(as, name, statement);
        return true;
    }
    if (name == ".reloc") {
        flush(as);
        return false;
    }
    if (name == ".nan") {
        const auto mode = cursor.identifier();
        cursor.skip_space();
        const auto rest = cursor.rest();
        if (mode && *mode == "legacy") {
            nan2008_ = false;
        } else if (!mode && rest.starts_with("2008")) {
            cursor.set_position(cursor.position() + 4);
            nan2008_ = true;
        } else {
            as.error(statement.location, "expected '.nan 2008' or '.nan legacy'");
        }
        if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after .nan");
        return true;
    }
    if (name == ".ent") {
        const auto symbol_name = cursor.symbol_name();
        if (!symbol_name) {
            as.error(cursor.location(), "expected a symbol name");
            return true;
        }
        if (cursor.consume(",")) (void)as.parse_absolute(cursor);
        procedure_ = {};
        procedure_.symbol = as.symbol(*symbol_name, statement.location);
        as.symbol(*procedure_.symbol).type = elf::stt_func;
        frame_valid_ = cprestore_valid_ = false;
        if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after .ent");
        return true;
    }
    if (name == ".end") {
        end_procedure(as, statement);
        return true;
    }
    if (name == ".frame") {
        const auto frame = gpr(as, cursor);
        if (!frame || !comma(as, cursor)) return true;
        const auto size = as.parse_absolute(cursor);
        if (!size || !comma(as, cursor)) return true;
        const auto return_register = gpr(as, cursor);
        if (!return_register) return true;
        procedure_.frame_register = *frame;
        frame_register_ = *frame;
        frame_valid_ = true;
        procedure_.frame_offset = *size;
        procedure_.return_register = *return_register;
        if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after .frame");
        return true;
    }
    if (name == ".mask" || name == ".fmask") {
        const auto mask = as.parse_absolute(cursor);
        if (!mask || !comma(as, cursor)) return true;
        const auto offset = as.parse_absolute(cursor);
        if (!offset) return true;
        if (name == ".mask") {
            procedure_.gpr_mask = static_cast<std::uint32_t>(*mask);
            procedure_.gpr_offset = *offset;
        } else {
            procedure_.fpr_mask = static_cast<std::uint32_t>(*mask);
            procedure_.fpr_offset = *offset;
        }
        return true;
    }
    if (name == ".rdata" || name == ".sdata" || name == ".sbss") {
        flush(as);
        std::int64_t subsection = 0;
        if (!cursor.at_end()) {
            const auto value = as.parse_absolute(cursor);
            if (!value) return true;
            subsection = *value;
        }
        const auto section = name == ".rdata"
            ? as.section(".rodata", elf::sht_progbits, elf::shf_alloc)
            : as.section(name, name == ".sbss" ? elf::sht_nobits : elf::sht_progbits,
                         elf::shf_alloc | elf::shf_write);
        as.switch_section(section, subsection);
        auto_align_ = true;
        return true;
    }
    if (name == ".text" || name == ".data" || name == ".bss" || name == ".section" ||
        name == ".pushsection" || name == ".popsection" || name == ".previous" ||
        name == ".subsection") {
        auto_align_ = true;
        return false;
    }
    if (model_.gnu && name == ".align") {
        // GNU as's MIPS .align also moves the labels before it, and
        // `.align 0` stops data directives from aligning.
        const auto labels = labels_;
        flush(as);
        const auto location = cursor.location();
        const auto amount = as.parse_absolute(cursor);
        if (!amount) return true;
        std::optional<std::uint8_t> fill;
        if (cursor.consume(",")) {
            const auto value = as.parse_absolute(cursor);
            if (!value) return true;
            fill = static_cast<std::uint8_t>(*value);
        }
        if (!cursor.at_end()) {
            as.error(cursor.location(), "unexpected text after .align");
            return true;
        }
        if (*amount < 0 || *amount > 28) {
            as.error(location, "alignment power is out of range [0, 28]");
            return true;
        }
        auto_align_ = *amount != 0;
        if (*amount != 0) align_with_labels(as, std::uint64_t{1} << *amount, fill, labels);
        return true;
    }
    if (model_.gnu) align_data(as, name);
    if (name == ".insn") {
        started_ = true;
        if (options_.mode != IsaMode::Standard) mark_compressed(as);
        labels_.clear();
        if (!cursor.at_end()) as.error(cursor.location(), "unexpected operand of .insn");
        return true;
    }
    if (name == ".gnu_attribute") {
        gnu_attribute(as, statement);
        return true;
    }
    if (name == ".mips16" || name == ".micromips") {
        const auto symbol = cursor.symbol_name();
        if (!symbol || !cursor.at_end()) {
            as.error(statement.location, "expected a function symbol after " + name);
            return true;
        }
        const bool m16 = name == ".mips16";
        const auto other_ase = m16 ? ef_mips_micromips : ef_mips_mips16;
        if (compressed_flags_ & other_ase) {
            as.error(statement.location, "MIPS16e and microMIPS cannot be used in the same object");
            return true;
        }
        auto& entry = as.symbol(as.symbol(*symbol, statement.location));
        entry.type = elf::stt_func;
        entry.other |= m16 ? sto_mips16 : sto_micromips;
        compressed_flags_ |= m16 ? ef_mips_mips16 : ef_mips_micromips;
        compressed_ases_ |= m16 ? 0x400 : 0x800;
        return true;
    }
    return false;
}

void MipsTarget::put(Assembler& as, std::string_view name,
                     std::initializer_list<std::int64_t> registers,
                     std::optional<PendingFixup> fixup, SourceLocation location) {
    std::vector<OperandValue> values;
    for (const auto number : registers) {
        OperandValue item;
        item.value = number;
        item.location = location;
        values.push_back(item);
    }
    if (fixup) {
        OperandValue item;
        item.fixup = fixup;
        item.location = location;
        values.push_back(item);
    }
    (void)emit(as, named(name), values);
}

// o32 saves and reloads $gp using $at for offsets beyond the instruction
// field. NewABI .cpsetup and .cpreturn encode the low half directly.
void MipsTarget::gp_stack_access(Assembler& as, std::string_view mnemonic, std::int64_t reg,
                                 std::int64_t base, std::int64_t offset, SourceLocation location) {
    if (!model_.new_abi) {
        if (offset >= 0 && offset <= UINT32_MAX) offset = static_cast<std::int32_t>(offset);
        if (!is_int16(offset)) {
            if (!use_at(as, location)) return;
            if (offset < INT32_MIN - INT64_C(0x8000) || offset > INT32_MAX - 0x8000)
                as.warning(location, "operand overflow");
            put(as, "lui", {1, high16(static_cast<std::uint64_t>(offset))}, {}, location);
            put(as, "addu", {1, 1, base}, {}, location);
            base = 1;
        }
    }
    std::vector<OperandValue> values(2);
    values[0].value = reg;
    values[1].base = base;
    values[1].value = static_cast<std::int16_t>(offset);
    values[0].location = values[1].location = location;
    (void)emit(as, named(mnemonic), values);
}

// GNU as's PIC directives. Each is ignored outside SVR4 PIC mode, and
// .cpload and .cprestore apply to o32, .cpsetup, .cplocal and
// .cpreturn to n32 and n64.
void MipsTarget::pic_directive(Assembler& as, std::string_view name, Statement& statement) {
    auto& cursor = statement.operands;
    const auto location = statement.location;
    const bool new_abi = name == ".cpsetup" || name == ".cplocal" || name == ".cpreturn";
    if (!pic_ || (name != ".cpadd" && new_abi != model_.new_abi)) return;
    const auto gp = static_cast<std::int64_t>(gp_register_);
    const auto symbol = [&](std::string_view text) {
        const auto id = as.symbol(text, location);
        if (!as.symbol(id).defined()) as.symbol(id).type = elf::stt_object;
        return as.symbol_reference(id, location);
    };
    // -mno-shared code is an executable's: gp comes from __gnu_local_gp.
    const bool shared = subtarget_.has_feature(Feature::Shared) || (model_.elf64 && !options_.sym32);
    if (name == ".cpload") {
        const auto reg = gpr(as, cursor);
        if (!reg) return;
        if (!options_.noreorder) as.warning(location, ".cpload not in noreorder section");
        const auto base = symbol(shared ? "_gp_disp" : "__gnu_local_gp");
        put(as, "lui", {gp}, PendingFixup{fixup_hi16, base, location}, location);
        put(as, "addiu", {gp, gp}, PendingFixup{fixup_lo16, base, location}, location);
        if (shared) put(as, "addu", {gp, gp, *reg}, std::nullopt, location);
    } else if (name == ".cprestore") {
        const auto value = as.parse_absolute(cursor);
        if (!value) return;
        cprestore_offset_ = *value;
        cprestore_valid_ = true;
        gp_stack_access(as, "sw", gp, 29, *value, location);
    } else if (name == ".cpsetup") {
        const auto reg = gpr(as, cursor);
        if (!reg || !comma(as, cursor)) return;
        cursor.skip_space();
        if (cursor.peek() == '$') {
            cpreturn_register_ = gpr(as, cursor);
            cpreturn_offset_.reset();
            if (!cpreturn_register_) return;
        } else {
            cpreturn_offset_ = as.parse_absolute(cursor);
            cpreturn_register_.reset();
            if (!cpreturn_offset_) return;
        }
        if (!comma(as, cursor)) return;
        const auto label = as.parse_expression(cursor);
        if (!label) return;
        if (cpreturn_offset_) gp_stack_access(as, "sd", gp, 29, *cpreturn_offset_, location);
        else put(as, "or", {*cpreturn_register_, gp, 0}, std::nullopt, location);
        if (shared) {
            put(as, "lui", {gp}, PendingFixup{fixup_gp_disp_hi16, *label, location}, location);
            put(as, "addiu", {gp, gp}, PendingFixup{fixup_gp_disp_lo16, *label, location}, location);
            put(as, model_.elf64 ? "daddu" : "addu", {gp, gp, *reg}, std::nullopt, location);
        } else {
            const auto base = symbol("__gnu_local_gp");
            put(as, "lui", {gp}, PendingFixup{fixup_hi16, base, location}, location);
            put(as, "addiu", {gp, gp}, PendingFixup{fixup_lo16, base, location}, location);
        }
    } else if (name == ".cplocal") {
        const auto reg = gpr(as, cursor);
        if (reg) gp_register_ = *reg;
    } else if (name == ".cpreturn") {
        if (cpreturn_register_) put(as, "or", {gp, *cpreturn_register_, 0}, std::nullopt, location);
        else gp_stack_access(as, "ld", gp, 29, cpreturn_offset_.value_or(-1), location);
    } else {
        const auto reg = gpr(as, cursor);
        if (!reg) return;
        put(as, model_.elf64 ? "daddu" : "addu", {*reg, *reg, gp}, std::nullopt, location);
    }
    if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after " + std::string(name));
}

void MipsTarget::relocated_data(Assembler& as, std::string_view name, Statement& statement) {
    auto& cursor = statement.operands;
    const bool wide = name == ".gpdword" || name == ".dtpreldword" || name == ".tpreldword";
    const bool gp_relative = name == ".gpword" || name == ".gpdword";
    // Outside PIC code .gpword and .gpdword are .word and .dword.
    if (gp_relative && !pic_) {
        if (model_.gnu) align_data(as, wide ? ".dword" : ".word");
        flush(as);
        do {
            const auto value = as.parse_expression(cursor);
            if (!value) return;
            as.emit_value(*value, wide ? 8 : 4, statement.location);
        } while (cursor.consume(","));
        if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after " + std::string(name));
        return;
    }
    if (gp_relative && model_.gnu) align_data(as, wide ? ".dword" : ".word");
    flush(as);
    cursor.skip_space();
    const auto location = cursor.location();
    const auto value = as.parse_expression(cursor);
    if (!value) return;
    if (!cursor.at_end()) {
        as.error(cursor.location(), "unexpected text after " + std::string(name));
        return;
    }
    const auto kind = name == ".gpword"        ? fixup_gprel32
                      : name == ".gpdword"     ? fixup_gprel64
                      : name == ".dtprelword"  ? fixup_dtprel32
                      : name == ".dtpreldword" ? fixup_dtprel64
                      : name == ".tprelword"   ? fixup_tprel32
                                               : fixup_tprel64;
    as.add_fixup(FixupKind{kind}, *value, location);
    as.emit_integer(0, wide ? 8 : 4);
}

void MipsTarget::pic_la(Assembler& as, Statement& statement, bool doubleword) {
    auto& cursor = statement.operands;
    const auto dest = gpr(as, cursor);
    if (!dest || !comma(as, cursor)) return;
    cursor.skip_space();
    auto offset = cursor.rest().starts_with("($")
        ? std::optional(Immediate{{}, as.constant(0, cursor.location()), cursor.location()})
        : immediate(as, cursor);
    if (!offset) return;
    unsigned base = 0;
    if (cursor.consume("(")) {
        const auto reg = gpr(as, cursor);
        if (!reg) return;
        base = *reg;
        if (!cursor.consume(")")) {
            as.error(cursor.location(), "expected ')'");
            return;
        }
    }
    if (!cursor.at_end()) {
        as.error(cursor.location(), "unexpected text after operands");
        return;
    }
    if (model_.elf64 && !doubleword) as.warning(statement.location, "use dla to load a 64-bit address");
    if (!options_.gp64 && doubleword) as.warning(statement.location, "use la to load a 32-bit address");
    if (offset->relocation) {
        put(as, model_.elf64 ? "daddiu" : "addiu", {*dest, base},
            PendingFixup{*offset->relocation, offset->expression, offset->location}, offset->location);
        return;
    }
    if (pic_) pic_address(as, *dest, base, offset->expression, false, offset->location);
    else {
        std::vector<OperandValue> values(2);
        values[0].value = *dest;
        values[1].base = base;
        values[1].expression = offset->expression;
        values[1].value = as.absolute_now(offset->expression).value_or(0);
        values[1].location = offset->location;
        address_macro(as, nullptr, std::move(values));
    }
}

void MipsTarget::pic_address(Assembler& as, unsigned dest, unsigned base, ExpressionId address,
                             bool call, SourceLocation location) {
    const auto value = as.evaluate(address, false, true);
    if (!value || value->subtract || value->specifier) {
        as.error(location, "expected a symbol with a constant offset");
        return;
    }
    const auto offset = value->constant;
    const auto addi = model_.elf64 ? "daddiu" : "addiu";
    const auto add = model_.elf64 ? "daddu" : "addu";
    if (!call && value->absolute() && is_int16(offset)) {
        put(as, addi, {dest, base, offset}, std::nullopt, location);
        return;
    }
    const bool overlap = base != 0 && dest == base;
    if (overlap && !use_at(as, location)) return;
    const unsigned temp = overlap ? 1 : dest;
    if (value->absolute()) {
        if (call) {
            as.error(location, "PIC call requires a symbol");
            return;
        }
        load_immediate(as, temp, offset, model_.elf64, location);
        if (base) put(as, add, {dest, temp, base}, std::nullopt, location);
        return;
    }

    const bool large = !call && !is_int16(offset);
    if (large && !use_at(as, location)) return;
    if (large && (offset < INT32_MIN || offset > INT32_MAX)) {
        as.error(location, "PIC address offset needs a signed 32-bit value");
        return;
    }
    const auto symbol = as.symbol_reference(*value->add, location);
    const bool call_entry = call || (dest == 25 && !base && !offset);
    const auto got = model_.new_abi ? fixup_got_disp : fixup_got16;
    std::vector<OperandValue> load(2);
    load[0].value = temp;
    load[1].base = gp_register_;
    load[1].fixup = PendingFixup{call_entry ? fixup_call16 : got, call ? address : symbol, location};
    load[0].location = load[1].location = location;
    if (model_.new_abi && (call || !offset)) {
        if (call_entry) load[1].fixup->kind = fixup_call16_or_disp;
        (void)emit(as, named(model_.elf64 ? "ld" : "lw"), load);
        if (base) put(as, add, {dest, temp, base}, std::nullopt, location);
        return;
    }
    (void)emit(as, named(model_.elf64 ? "ld" : "lw"), load);
    const auto delay = [&] {
        if (!options_.architecture.interlocks.load) put(as, "nop", {}, std::nullopt, location);
    };
    auto local_address = address;
    if (large && !model_.new_abi) {
        local_address = as.binary(assembler::Operator::Add, symbol,
                                  as.constant(static_cast<std::int16_t>(offset), location));
    }
    auto& fragments = as.section(as.current_section()).fragments;
    const auto new_fragment = [&] {
        const auto subsection = fragments.back().subsection;
        fragments.emplace_back().subsection = subsection;
        return static_cast<std::uint32_t>(fragments.size() - 1);
    };
    PicAddress macro{address, as.current_section(), history_[0].fragment,
                     fragments.back().fixups.size() - 1, {got, local_address, location}, 0, 0};

    // The external sequence determines hazards after a relaxable macro.
    // Keep the local tail separate so no later label or fixup moves within
    // its fragment when the final binding selects a sequence.
    const auto after_load = history_;
    const auto tentative = tentative_;
    tentative_.reset();
    macro.local_tail = new_fragment();
    if (!model_.new_abi) {
        if (!large || overlap) delay();
        if (large) {
            if (overlap) put(as, add, {dest, temp, base}, std::nullopt, location);
            put(as, "lui", {1, high16(static_cast<std::uint64_t>(offset))}, std::nullopt, location);
        }
        const unsigned low = large ? 1 : temp;
        put(as, addi, {low, low}, PendingFixup{fixup_lo16, local_address, location}, location);
        if (large) put(as, add, {dest, overlap ? dest : temp, 1}, std::nullopt, location);
    } else if (large && overlap) {
        put(as, add, {dest, temp, base}, std::nullopt, location);
    }
    history_ = after_load;
    tentative_ = tentative;
    macro.external_tail = new_fragment();
    if (call || (!large && (base || offset)) || (large && overlap)) delay();
    if (!call && offset) {
        if (large) {
            if (overlap) put(as, add, {dest, temp, base}, std::nullopt, location);
            load_immediate(as, 1, offset, model_.elf64, location, false);
            put(as, add, {dest, overlap ? dest : temp, 1}, std::nullopt, location);
        } else {
            put(as, addi, {temp, temp, offset}, std::nullopt, location);
        }
    }
    new_fragment();
    pic_addresses_.push_back(macro);
    if (base && !(large && overlap)) put(as, add, {dest, temp, base}, std::nullopt, location);
}

void MipsTarget::pic_jump(Assembler& as, bool call, Statement& statement) {
    auto& cursor = statement.operands;
    const auto location = statement.location;
    cursor.skip_space();
    const auto target_location = cursor.location();
    const auto target = as.parse_expression(cursor);
    if (!target) return;
    if (!cursor.at_end()) {
        as.error(cursor.location(), "unexpected text after operands");
        return;
    }
    if (!call) {
        // A `j` cannot reach an absolute address in PIC code.
        std::vector<OperandValue> values(1);
        values[0].fixup = PendingFixup{fixup_branch16, *target, target_location};
        values[0].location = target_location;
        (void)emit(as, named("b"), values);
        return;
    }
    const auto gp = static_cast<std::int64_t>(gp_register_);
    pic_address(as, 25, 0, *target, true, target_location);
    const auto& expression = as.expression(*target);
    const bool bare = expression.kind == assembler::Expression::Kind::Symbol &&
                      expression.specifier == 0;
    // The R_MIPS_JALR hint, which REL objects give only a bare symbol.
    if (model_.new_abi || bare) as.add_fixup(FixupKind{fixup_jalr_hint}, *target, target_location);
    put(as, "jalr", {31, 25}, std::nullopt, location);
    if (model_.new_abi) return;
    if (!cprestore_offset_ || *cprestore_offset_ < 0) {
        as.warning(location, "no .cprestore pseudo-op used in PIC code");
        return;
    }
    if (!frame_valid_) {
        as.warning(location, "no .frame pseudo-op used in PIC code");
        frame_valid_ = true;
    }
    if (!cprestore_valid_) {
        as.warning(location, "no .cprestore pseudo-op used in PIC code");
        cprestore_valid_ = true;
    }
    if (options_.noreorder) put(as, "nop", {}, std::nullopt, location);
    gp_stack_access(as, "lw", gp, frame_register_, *cprestore_offset_, location);
}

void MipsTarget::gnu_attribute(Assembler& as, Statement& statement) {
    auto& cursor = statement.operands;
    auto probe = cursor;
    const auto name = probe.identifier();
    std::optional<std::int64_t> tag;
    if (name && (*name == "Tag_GNU_MIPS_ABI_FP" || *name == "Tag_GNU_MIPS_ABI_MSA")) {
        tag = *name == "Tag_GNU_MIPS_ABI_FP" ? 4 : 8;
        cursor = probe;
    } else tag = absolute(as, cursor, 4, UINT32_MAX, "GNU object attribute tag");
    if (!tag || !comma(as, cursor)) return;
    std::vector<std::uint8_t> bytes;
    if ((*tag & 1) == 0) {
        const auto number = absolute(as, cursor, 0, UINT32_MAX, "GNU object attribute value");
        if (!number) return;
        if (*tag == 4) attribute_fp_ = static_cast<unsigned>(*number);
        auto value = static_cast<unsigned>(*number);
        if (value || *tag == 32) do {
            bytes.push_back((value & 127) | (value >= 128 ? 128 : 0));
            value >>= 7;
        } while (value);
        if (*tag == 32 && !comma(as, cursor)) return;
    }
    if ((*tag & 1) || *tag == 32) {
        const auto text = cursor.string_literal(as.diagnostics());
        if (!text) return;
        if (!text->empty() || *tag == 32) {
            bytes.insert(bytes.end(), text->begin(), text->end());
            bytes.push_back(0);
        }
    }
    if (!cursor.at_end()) as.error(cursor.location(), "unexpected text after .gnu_attribute");
    attributes_[static_cast<unsigned>(*tag)] = std::move(bytes);
}

bool MipsTarget::small_symbol(const Assembler& as, const assembler::Symbol& symbol) const {
    const auto name = symbol.section ? std::string_view(as.section(*symbol.section).name) : std::string_view{};
    return (symbol.common && symbol.common_size && symbol.common_size <= small_data_limit_) ||
                       name == ".sdata" || name == ".sbss" || name.starts_with(".sdata.") ||
                       name.starts_with(".sbss.") || name.starts_with(".gnu.linkonce.s.") ||
                       name.starts_with(".gnu.linkonce.sb.");
}

void MipsTarget::finish(Assembler& as) {
    for (const auto& macro : small_addresses_) {
        const auto& symbol = as.symbol(macro.symbol);
        const bool small = small_symbol(as, symbol);
        if (macro.macro_warning && (!small || macro.short_multiple))
            as.warning(*macro.macro_warning, "macro instruction expanded into multiple instructions");
        auto& unused = as.section(macro.section).fragments[small ? macro.long_form : macro.short_form];
        unused.bytes.clear();
        unused.fixups.clear();
    }
    for (const auto& macro : pic_addresses_) {
        const auto value = as.evaluate(macro.address, false, true);
        const bool local = value && value->add && local_symbol(as.symbol(*value->add));
        auto& fragments = as.section(macro.section).fragments;
        if (local) {
            auto& load = fragments[macro.load_fragment].fixups[macro.load_fixup];
            load.kind = FixupKind{macro.local_load.kind};
            load.expression = macro.local_load.expression;
        }
        auto& unused = fragments[local ? macro.external_tail : macro.local_tail];
        unused.bytes.clear();
        unused.fixups.clear();
    }
    // .text, .data, and .bss always exist; LLVM MC aligns them to 16 bytes,
    // GNU as for embedded targets to what they hold.
    for (const auto& [name, type, flags] :
         {std::tuple{std::string_view{".text"}, elf::sht_progbits, elf::shf_alloc | elf::shf_execinstr},
          std::tuple{std::string_view{".data"}, elf::sht_progbits, elf::shf_alloc | elf::shf_write},
          std::tuple{std::string_view{".bss"}, elf::sht_nobits, elf::shf_alloc | elf::shf_write}}) {
        auto& section = as.section(as.section(name, type, flags));
        if (!model_.gnu) section.alignment = std::max<std::uint64_t>(section.alignment, 16);
    }
    if (model_.gnu) {
        // GNU as describes procedures in .pdr even when there are none.
        auto& pdr = as.section(as.section(".pdr", elf::sht_progbits, 0));
        pdr.alignment = std::max<std::uint64_t>(pdr.alignment, 4);
        // It pads the end of a code section to the section's alignment with
        // nops, gives pointer arrays a pointer-sized entry, and keeps the
        // other sections as large as their contents.
        for (std::size_t index = 0; index < as.sections().size(); ++index) {
            auto& section = as.section(assembler::SectionId{static_cast<std::uint32_t>(index)});
            if (section.type == elf::sht_init_array || section.type == elf::sht_fini_array ||
                section.type == elf::sht_preinit_array) {
                section.entry_size = model_.elf64 ? 8 : 4;
            }
            if ((section.flags & elf::shf_execinstr) == 0 || section.alignment <= 1) continue;
            assembler::Fragment padding;
            padding.kind = assembler::Fragment::Kind::Align;
            padding.alignment = section.alignment;
            padding.code_fill = true;
            if (const auto mode = last_code_mode_.find(static_cast<std::uint32_t>(index));
                mode != last_code_mode_.end()) padding.code_mode = static_cast<std::uint8_t>(mode->second);
            for (const auto& fragment : section.fragments) {
                padding.subsection = std::max(padding.subsection, fragment.subsection);
            }
            section.fragments.push_back(std::move(padding));
        }
    }
    // GNU as for embedded targets keeps the register usage record out of
    // the image.
    if (model_.elf64) {
        const auto id = as.section(".MIPS.options", sht_mips_options,
                                   (model_.gnu ? 0 : elf::shf_alloc) | shf_mips_nostrip, 1);
        as.section(id).alignment = 8;
        as.push_section(id);
        as.emit_integer(1, 1);  // ODK_REGINFO
        as.emit_integer(40, 1);
        as.emit_integer(0, 2);
        as.emit_integer(0, 4);
        as.emit_integer(gpr_mask_, 4);
        as.emit_integer(0, 4);
        for (const auto mask : cpr_mask_) as.emit_integer(mask, 4);
        as.emit_integer(0, 8);
        as.pop_section({});
    } else {
        const auto id = model_.gnu && !model_.new_abi
            ? as.section(".reginfo", sht_mips_reginfo, 0, 1)
            : as.section(".reginfo", sht_mips_reginfo, elf::shf_alloc, 24);
        as.section(id).alignment = model_.new_abi ? 8 : 4;
        as.push_section(id);
        as.emit_integer(gpr_mask_, 4);
        for (const auto mask : cpr_mask_) as.emit_integer(mask, 4);
        as.emit_integer(0, 4);
        as.pop_section({});
    }
    if (attribute_fp_ && *attribute_fp_ && *attribute_fp_ != model_.fp_abi && *attribute_fp_ != 8) {
        as.warning({}, ".gnu_attribute 4," + std::to_string(*attribute_fp_) +
                          " disagrees with the selected floating-point ABI");
    }
    const auto& level = isa_level(model_.architecture.isa);
    const auto id = as.section(".MIPS.abiflags", sht_mips_abiflags, elf::shf_alloc, 24);
    as.section(id).alignment = 8;
    as.push_section(id);
    as.emit_integer(0, 2);
    as.emit_integer(level.level, 1);
    unsigned revision = level.revision;
    if ((compressed_flags_ & ef_mips_micromips) != 0) {
        const auto cpu = subtarget_.cpu();
        if (cpu == "mips32r3" || cpu == "mips64r3") revision = 3;
        if (cpu == "mips32r5" || cpu == "mips64r5") revision = 5;
    }
    as.emit_integer(revision, 1);
    as.emit_integer(model_.gp64 ? 2 : 1, 1);
    as.emit_integer(model_.cpr1_size, 1);
    as.emit_integer(0, 1);
    as.emit_integer(attribute_fp_.value_or(model_.fp_abi), 1);
    as.emit_integer(model_.r5900() ? afl_ext_5900 : 0, 4);
    as.emit_integer(compressed_ases_, 4);
    const bool odd_flag = model_.gnu ? (model_.architecture.odd_single ||
                                        model_.fpr_mode == FprMode::Fp64) &&
                                           model_.odd_spreg
                                     : model_.odd_spreg;
    as.emit_integer(odd_flag ? 1 : 0, 4);
    as.emit_integer(0, 4);
    as.pop_section({});
    if (model_.gnu && !attribute_fp_ && model_.fp_abi) attributes_[4] = {model_.fp_abi};
    std::vector<std::uint8_t> payload;
    for (const auto& [tag, bytes] : attributes_) {
        if (bytes.empty()) continue;
        auto value = tag;
        do {
            payload.push_back((value & 127) | (value >= 128 ? 128 : 0));
            value >>= 7;
        } while (value);
        payload.insert(payload.end(), bytes.begin(), bytes.end());
    }
    if (!payload.empty()) {
        as.push_section(as.section(".gnu.attributes", elf::sht_gnu_attributes, 0));
        as.emit_integer('A', 1);
        as.emit_integer(13 + payload.size(), 4);
        static constexpr std::array<std::uint8_t, 4> vendor{'g', 'n', 'u', 0};
        as.emit_bytes(vendor);
        as.emit_integer(1, 1);
        as.emit_integer(5 + payload.size(), 4);
        as.emit_bytes(payload);
        as.pop_section({});
    }
}

bool MipsTarget::apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t value,
                             std::span<std::uint8_t> bytes, bool relocated) const {
    const auto kind = fixup.kind.value;
    const auto pc = compressed_pc(kind);
    if (kind == fixup_micro_gp_disp_hi16 || kind == fixup_micro_gp_disp_lo16) {
        if (!relocated) {
            as.error(fixup.location, "this relocation operator needs a symbol");
            return false;
        }
        as.write_integer(bytes.last(2), kind == fixup_micro_gp_disp_hi16
            ? high16(static_cast<std::uint64_t>(value)) : low16(static_cast<std::uint64_t>(value)));
        return true;
    }
    if (pc || kind >= fixup_compressed_reloc || kind == fixup_micro_jalx || kind == fixup_mips16_jalx) {
        auto word = static_cast<std::uint32_t>(as.read_integer(bytes.last(2)));
        if (bytes.size() == 4)
            word |= static_cast<std::uint32_t>(as.read_integer(bytes.first(2))) << 16;
        const auto type = kind == fixup_micro_jalx ? r_micromips_26_s1
                        : kind == fixup_mips16_jalx ? r_mips16_26
                        : kind >= fixup_compressed_reloc ? kind - fixup_compressed_reloc : 0;
        const auto mode = relocation_mode(type);
        std::uint32_t field;
        std::uint32_t mask;
        if (pc) {
            const auto encoded = compressed_value(pc->field, value - pc->bias);
            if (!encoded) {
                as.error(fixup.location, "compressed PC-relative target is out of range or misaligned");
                return false;
            }
            const bool extended = pc->field.field == compressed::Field::ExtendBranch ||
                                  pc->field.field == compressed::Field::ExtendPcAddress;
            field = extended ? mips16_extend(*encoded) : *encoded;
            mask = extended ? mips16_extend_mask : (1U << pc->field.bits) - 1;
        } else if (type == r_micromips_gprel7_s2) {
            if (!relocated || value % 4 != 0 || value < -256 || value > 252) {
                as.error(fixup.location, "short GP-relative addend must be a multiple of 4 in [-256, 252]");
                return false;
            }
            field = static_cast<std::uint32_t>(value / 4);
            mask = 0x7f;
        } else if (type == r_mips16_26 || type == r_micromips_26_s1) {
            const unsigned shift = type == r_mips16_26 || kind == fixup_micro_jalx ? 2 : 1;
            if ((value & ((1U << shift) - 1)) != 0) {
                as.error(fixup.location, "compressed jump target is misaligned");
                return false;
            }
            field = static_cast<std::uint32_t>(static_cast<std::uint64_t>(value) >> shift);
            if (type == r_mips16_26 && !relocated) field = mips16_jump_field(field);
            mask = jump26_mask;
        } else {
            const auto standard = standard_relocation(type);
            if (!relocated && standard != r_mips_hi16 && standard != r_mips_lo16 &&
                standard != r_mips_higher && standard != r_mips_highest) {
                as.error(fixup.location, "this relocation operator needs a symbol");
                return false;
            }
            const auto bits = static_cast<std::uint64_t>(value);
            field = compressed_high(standard) ||
                    (standard == r_mips_got16 && local_got(as, fixup)) ? high16(bits)
                  : standard == r_mips_higher ? higher16(bits)
                  : standard == r_mips_highest ? highest16(bits) : low16(bits);
            mask = 0xffffU;
            if (mode == IsaMode::Mips16) {
                field = mips16_extend(field);
                mask = mips16_extend_mask;
            }
        }
        word = insert_field(word, field, mask);
        if (bytes.size() == 4) as.write_integer(bytes.first(2), word >> 16);
        as.write_integer(bytes.last(2), word & 0xffffU);
        return true;
    }
    if (kind == fixup_jalr_hint) return true;
    if (kind >= fixup_got16 && !relocated) {
        as.error(fixup.location, "this relocation operator needs a symbol");
        return false;
    }
    if (kind >= fixup_gprel32 && kind <= fixup_tprel64) {
        // A data field holds a REL relocation's addend.
        as.write_integer(bytes, static_cast<std::uint64_t>(value));
        return true;
    }
    const auto word = static_cast<std::uint32_t>(as.read_integer(bytes));
    const auto unsigned_value = static_cast<std::uint64_t>(value);
    std::uint32_t field = 0;
    std::uint32_t mask = 0xffff;
    if (kind >= fixup_got16) {
        // A REL addend splits across a high part and its low part like
        // %hi and %lo; %got of a local symbol is such a high part, of a
        // global one a plain addend.
        const bool high = high_part_fixup(kind) || (kind == fixup_got16 && local_got(as, fixup));
        as.write_integer(bytes, insert_field(word, high ? high16(unsigned_value)
                                                         : low16(unsigned_value)));
        return true;
    }
    switch (kind) {
    case fixup_pchi16:
    case fixup_hi16: field = high16(unsigned_value); break;
    case fixup_pclo16:
    case fixup_lo16: field = low16(unsigned_value); break;
    case fixup_gprel16:
        if (!relocated) {
            as.error(fixup.location, "%gp_rel needs a symbol");
            return false;
        }
        if (!model_.new_abi && !is_int16(value)) {
            as.error(fixup.location, "the %gp_rel addend " + std::to_string(value) +
                                         " does not fit the 16-bit field of an o32 relocation");
            return false;
        }
        field = low16(unsigned_value);
        break;
    case fixup_higher: field = higher16(unsigned_value); break;
    case fixup_highest: field = highest16(unsigned_value); break;
    case fixup_rsp_lo7: {
        const auto displacement = rsp_displacement(word, unsigned_value);
        if (!displacement) {
            as.error(fixup.location, "RSP displacement must be a signed seven-bit multiple of " +
                                         std::to_string(rsp_scale(word)));
            return false;
        }
        field = *displacement;
        mask = rsp_displacement_mask;
        break;
    }
    case fixup_standard_jalx:
    case fixup_jump26:
        if (!relocated && (value & 3) != 0) {
            as.error(fixup.location, "jump target is not word aligned");
            return false;
        }
        field = jump26(unsigned_value);
        mask = jump26_mask;
        break;
    case fixup_branch16:
    case fixup_branch21:
    case fixup_branch26:
    case fixup_pc19:
    case fixup_pc18: {
        // Branches count from the next instruction, the PC-relative
        // operands from the instruction, LDPC's from its doubleword (which
        // its relocation's linker computes).
        const bool branch = kind == fixup_branch16 || kind == fixup_branch21 ||
                            kind == fixup_branch26;
        const unsigned bits = kind == fixup_branch16 ? 16
                              : kind == fixup_branch21 ? 21
                              : kind == fixup_branch26 ? 26
                              : kind == fixup_pc19     ? 19
                                                       : 18;
        const unsigned shift = kind == fixup_pc18 ? 3 : 2;
        const auto displacement = branch ? value - 4 : value;
        if (!relocated && (displacement & ((1 << shift) - 1)) != 0) {
            as.error(fixup.location, branch ? "branch target is not word aligned"
                                            : "PC-relative target is not aligned");
            return false;
        }
        const auto offset = displacement / (std::int64_t{1} << shift);
        const auto limit = std::int64_t{1} << (bits - 1);
        if (offset < -limit || offset >= limit) {
            as.error(fixup.location, branch ? "branch target is out of range"
                                            : "PC-relative target is out of range");
            return false;
        }
        mask = static_cast<std::uint32_t>((std::uint64_t{1} << bits) - 1);
        field = static_cast<std::uint32_t>(offset) & mask;
        break;
    }
    case fixup_signed16:
    case fixup_unsigned16: {
        const bool is_signed = fixup.kind.value == fixup_signed16;
        if (is_signed ? !is_int16(value) : !is_uint16(value)) {
            as.error(fixup.location, "immediate " + std::to_string(value) + " is out of range " +
                                         (is_signed ? "[-32768, 32767]" : "[0, 65535]"));
            return false;
        }
        field = static_cast<std::uint32_t>(value) & 0xffffU;
        break;
    }
    default:
        return false;
    }
    as.write_integer(bytes, insert_field(word, field, mask));
    return true;
}

std::optional<assembler::RelocationChoice> MipsTarget::relocation(
    Assembler& as, const assembler::Fixup& fixup, const assembler::Value& value,
    const assembler::Symbol& symbol, const assembler::Section* symbol_section) const {
    const bool merge = symbol_section && (symbol_section->flags & elf::shf_merge) != 0;
    const auto mode = symbol_mode(symbol.other);
    const auto kind = fixup.kind.value;
    if (kind == fixup_standard_jalx || kind == fixup_mips16_jalx || kind == fixup_micro_jalx) {
        const auto source_mode = kind == fixup_standard_jalx ? IsaMode::Standard
                               : kind == fixup_mips16_jalx ? IsaMode::Mips16 : IsaMode::MicroMips;
        if (symbol_section && mode == source_mode) {
            as.error(fixup.location, "JALX target uses the caller's ISA mode");
            return {};
        }
        const auto type = kind == fixup_standard_jalx ? r_mips_26
                        : kind == fixup_mips16_jalx ? r_mips16_26 : r_micromips_26_s1;
        return assembler::RelocationChoice{type, true};
    }
    if (kind == fixup_micro_gp_disp_hi16 || kind == fixup_micro_gp_disp_lo16) {
        const auto last = kind == fixup_micro_gp_disp_hi16 ? r_micromips_hi16 : r_micromips_lo16;
        const auto type = r_micromips_gprel16 | (r_micromips_sub << 8) | (last << 16);
        return assembler::RelocationChoice{type, mode != IsaMode::Standard};
    }
    if (kind >= fixup_compressed_reloc) {
        const auto type = static_cast<std::uint32_t>(kind - fixup_compressed_reloc);
        if (const auto pc = compressed_pc(kind))
            return assembler::RelocationChoice{type, true, -static_cast<std::int64_t>(pc->bias)};
        if (type == r_micromips_gprel7_s2) {
            bool keep = false;
            if (!model_.new_abi && symbol_section) {
                const auto offset = static_cast<std::int64_t>(
                    as.address(symbol) + static_cast<std::uint64_t>(value.constant));
                keep = offset < -256 || offset > 252;
            }
            return assembler::RelocationChoice{type, keep};
        }
        const auto standard = standard_relocation(type);
        const bool tls = standard >= r_mips_tls_gd && standard <= r_mips_tls_tprel_lo16;
        if (tls) as.symbol(*value.add).type = elf::stt_tls;
        if (standard == r_mips_got16 && local_symbol(symbol)) local_got16_.insert(value.add->value);
        return assembler::RelocationChoice{
            type, tls || mode != IsaMode::Standard || type == r_mips16_26 ||
                  type == r_micromips_26_s1 || (merge && !model_.new_abi)};
    }
    if (compressed_pc(kind)) {
        as.error(fixup.location, "short MIPS16e or PC-relative address operand needs a local target");
        return std::nullopt;
    }
    switch (kind) {
    case 1:
        as.error(fixup.location, "MIPS has no one-byte relocation");
        return std::nullopt;
    case 2:
        // As in GNU as: the n64 class has a 2-byte data relocation; o32 has
        // none (R_MIPS_16 relocates a word's low half).
        if (model_.new_abi) return assembler::RelocationChoice{r_mips_rel16};
        as.error(fixup.location, "an o32 object has no relocation for a 2-byte field");
        return std::nullopt;
    case 4: case 8:
        return assembler::RelocationChoice{kind == 4 ? r_mips_32 : r_mips_64, mode == IsaMode::Mips16,
                                           0, mode == IsaMode::MicroMips ? 1 : 0};
    case assembler::fixup::data4_pc.value: return assembler::RelocationChoice{r_mips_pc32};
    // REL HI16/LO16 pairs carry the offset across both halves, which a
    // linker must reassemble to find mergeable data; keep the symbol.
    case fixup_hi16: return assembler::RelocationChoice{r_mips_hi16, mode != IsaMode::Standard || (merge && !model_.new_abi)};
    case fixup_lo16: return assembler::RelocationChoice{r_mips_lo16, mode != IsaMode::Standard || (merge && !model_.new_abi)};
    case fixup_gprel16: {
        // A REL addend has 16 bits: a local symbol farther into its section
        // keeps its name rather than becoming the section plus offset.
        const bool far = !model_.new_abi && symbol.section &&
                         !is_int16(static_cast<std::int64_t>(as.address(symbol)) + value.constant);
        return assembler::RelocationChoice{r_mips_gprel16, far};
    }
    // The field holds a REL addend of its own reach only: keep the symbol.
    case fixup_rsp_lo7: return assembler::RelocationChoice{r_mips_rsp_lo7, true};
    case fixup_higher: return assembler::RelocationChoice{r_mips_higher};
    case fixup_highest: return assembler::RelocationChoice{r_mips_highest};
    case fixup_pchi16: return assembler::RelocationChoice{r_mips_pchi16};
    case fixup_pclo16: return assembler::RelocationChoice{r_mips_pclo16};
    case fixup_jump26: return assembler::RelocationChoice{r_mips_26, mode != IsaMode::Standard};
    // GNU as names a Release 6 PC-relative relocation's own symbol.
    case fixup_branch16:
    case fixup_branch21:
    case fixup_branch26:
    case fixup_pc19:
    case fixup_pc18: {
        const auto type = kind == fixup_branch16   ? r_mips_pc16
                          : kind == fixup_branch21 ? r_mips_pc21_s2
                          : kind == fixup_branch26 ? r_mips_pc26_s2
                          : kind == fixup_pc19     ? r_mips_pc19_s2
                                                   : r_mips_pc18_s3;
        const bool branch = kind == fixup_branch16 || kind == fixup_branch21 ||
                            kind == fixup_branch26;
        return assembler::RelocationChoice{
            type, mode != IsaMode::Standard || (model_.gnu && (model_.architecture.isa & isa_r6) != 0),
            branch ? -4 : 0};
    }
    default:
        break;
    }
    if (kind >= fixup_got16 && kind <= fixup_jalr_hint) {
        // Relocations of TLS operators name TLS symbols.
        if (tls_fixup(kind)) as.symbol(*value.add).type = elf::stt_tls;
        // A %got of a local symbol pairs with the %lo that follows it.
        if (kind == fixup_got16 && local_symbol(symbol)) local_got16_.insert(value.add->value);
        if ((kind == fixup_gprel64 || kind == fixup_gp_disp_hi16 ||
             kind == fixup_gp_disp_lo16) && !model_.new_abi) {
            as.error(fixup.location, "this relocation needs an n32 or n64 object");
            return std::nullopt;
        }
        std::uint32_t type = 0;
        switch (kind) {
        case fixup_got16: type = r_mips_got16; break;
        case fixup_call16: type = r_mips_call16; break;
        case fixup_got_disp: type = r_mips_got_disp; break;
        case fixup_got_page: type = r_mips_got_page; break;
        case fixup_got_ofst: type = r_mips_got_ofst; break;
        case fixup_got_hi16: type = r_mips_got_hi16; break;
        case fixup_got_lo16: type = r_mips_got_lo16; break;
        case fixup_call_hi16: type = r_mips_call_hi16; break;
        case fixup_call_lo16: type = r_mips_call_lo16; break;
        case fixup_gp_disp_hi16: type = r_mips_gprel16 | r_mips_sub << 8U | r_mips_hi16 << 16U; break;
        case fixup_gp_disp_lo16: type = r_mips_gprel16 | r_mips_sub << 8U | r_mips_lo16 << 16U; break;
        case fixup_tls_gd: type = r_mips_tls_gd; break;
        case fixup_tls_ldm: type = r_mips_tls_ldm; break;
        case fixup_dtprel_hi16: type = r_mips_tls_dtprel_hi16; break;
        case fixup_dtprel_lo16: type = r_mips_tls_dtprel_lo16; break;
        case fixup_gottprel: type = r_mips_tls_gottprel; break;
        case fixup_tprel_hi16: type = r_mips_tls_tprel_hi16; break;
        case fixup_tprel_lo16: type = r_mips_tls_tprel_lo16; break;
        case fixup_gprel32: type = r_mips_gprel32; break;
        case fixup_gprel64: type = r_mips_gprel32 | r_mips_64 << 8U; break;
        case fixup_dtprel32: type = r_mips_tls_dtprel32; break;
        case fixup_dtprel64: type = r_mips_tls_dtprel64; break;
        case fixup_tprel32: type = r_mips_tls_tprel32; break;
        case fixup_tprel64: type = r_mips_tls_tprel64; break;
        case fixup_call16_or_disp:
            type = local_symbol(symbol) ? r_mips_got_disp : r_mips_call16;
            break;
        default: type = r_mips_jalr; break;
        }
        // Which relocations keep a local symbol rather than its section:
        // GNU as keeps the TLS ones and R_MIPS_JALR, LLVM MC also those of
        // a single GOT entry and of calls. A REL %got pairs with its %lo
        // like %hi, so mergeable data keeps the symbol.
        const bool entry = kind == fixup_call16 || kind == fixup_got_disp ||
                           kind == fixup_got_hi16 || kind == fixup_got_lo16 ||
                           kind == fixup_call_hi16 || kind == fixup_call_lo16;
        const bool keep = tls_fixup(kind) ||
                          (kind == fixup_jalr_hint && !model_.new_abi) || (!model_.gnu && entry) ||
                          (kind == fixup_got16 && merge && !model_.new_abi);
        return assembler::RelocationChoice{type, keep};
    }
    as.error(fixup.location, "this operand must be absolute; use a relocation operator such as %lo");
    return std::nullopt;
}

bool MipsTarget::explicit_addend(const Assembler& as, std::span<std::uint8_t> contents,
                                 const assembler::Relocation& record) const {
    // PC32 and EH include the addend at the site even in n64 RELA objects.
    if (as.object().rela && record.type != r_mips_pc32 && record.type != r_mips_eh) return true;
    unsigned bytes = 4;
    unsigned bits = 16;
    unsigned shift = 0;
    unsigned position = 0;
    bool signed_field = false;
    auto addend = static_cast<std::uint64_t>(record.addend);
    const auto type = record.type;
    const auto mode = relocation_mode(type);
    bool split = false;
    if (type == r_micromips_gprel7_s2) {
        bytes = 2;
        bits = 7;
        shift = 2;
        signed_field = true;
    } else if (const auto pc = compressed_pc(fixup_compressed_reloc + type);
               mode != IsaMode::Standard && pc) {
        bytes = pc->size;
        bits = pc->field.bits;
        shift = pc->field.scale;
        signed_field = true;
    } else switch (standard_relocation(type)) {
    case r_micromips_jalr: case r_mips_none: case r_mips_jalr: case r_mips_glob_dat: case r_mips_copy: case r_mips_jump_slot:
        // Dynamic GLOB_DAT, COPY and JUMP_SLOT records have no in-place addend.
        return true;
    case r_mips_64: case r_mips_sub: bytes = 8; bits = 64; break;
    case r_micromips_scn_disp: case r_mips_32: case r_mips_rel32: case r_mips_gprel32: case r_mips_scn_disp: case r_mips_tls_dtpmod32:
    case r_mips_tls_dtprel32: case r_mips_tls_tprel32: bits = 32; break;
    case r_mips_pc32: case r_mips_eh: bits = 32; signed_field = as.object().rela; break;
    case r_mips_shift5: case r_mips_shift6: bits = 5; position = 6; break;
    case r_micromips_26_s1: bits = 26; shift = 1; break;
    case r_mips16_26: case r_mips_26: bits = 26; shift = 2; break;
    case r_mips_pc16: shift = 2; signed_field = true; break;
    case r_mips_pc26_s2: bits = 26; shift = 2; signed_field = true; break;
    case r_mips_pc21_s2: bits = 21; shift = 2; signed_field = true; break;
    case r_mips_pc18_s3: bits = 18; shift = 3; signed_field = true; break;
    case r_mips_pc19_s2: bits = 19; shift = 2; signed_field = true; break;
    case r_mips_hi16: case r_mips_pchi16: case r_mips_got_hi16: case r_mips_call_hi16:
    case r_mips_tls_dtprel_hi16: case r_mips_tls_tprel_hi16: addend += 0x8000; shift = 16; break;
    case r_mips_higher: addend += 0x80008000; shift = 32; break;
    case r_mips_highest: addend += 0x800080008000ULL; shift = 48; break;
    case r_mips_16: case r_mips_gprel16: case r_mips_literal: case r_mips_got16:
    case r_mips_call16: case r_mips_got_disp: case r_mips_got_page: case r_mips_got_ofst:
    case r_mips_tls_gd: case r_mips_tls_ldm: case r_mips_tls_gottprel: signed_field = true; break;
    case r_micromips_hi0_lo16: case r_mips_lo16: case r_mips_got_lo16: case r_mips_call_lo16: case r_mips_pclo16:
    case r_mips_tls_dtprel_lo16: case r_mips_tls_tprel_lo16: break;
    default: return false;
    }
    split = mode == IsaMode::Mips16 && type != r_mips16_26;
    if (mode != IsaMode::Standard && shift != 0 && signed_field &&
        record.addend % (std::int64_t{1} << shift) != 0) return false;
    if (contents.size() < bytes) return false;
    auto field = contents.first(bytes);
    const bool halfwords = mode != IsaMode::Standard && bytes == 4;
    const auto old = halfwords ? (as.read_integer(field.first(2)) << 16) |
                                   as.read_integer(field.last(2)) : as.read_integer(field);
    const bool jump = type == r_mips16_26 || type == r_micromips_26_s1;
    if (type == r_micromips_26_s1 && old >> 26 == 0b111100) shift = 2;
    if (jump && record.addend % (std::int64_t{1} << shift) != 0) return false;
    const auto mask = UINT64_MAX >> (64 - bits);
    const auto base = split ? mips16_extended_field(static_cast<std::uint32_t>(old))
                            : (old >> position) & mask;
    if (position) {
        const auto limit = record.type == r_mips_shift5 ? 32 : 64;
        const auto old_shift = static_cast<int>(base) - (base & 16U ? 32 : 0);
        if (record.addend < -limit || record.addend >= limit ||
            record.addend < -limit - old_shift || record.addend >= limit - old_shift) return false;
    }
    if (signed_field) {
        const auto limit = std::int64_t{1} << (bits - 1);
        const auto signed_base = base < static_cast<std::uint64_t>(limit) ? static_cast<std::int64_t>(base)
                                : static_cast<std::int64_t>(base) - 2 * limit;
        const auto delta = record.addend >> shift;
        if (delta < -limit - signed_base || delta >= limit - signed_base) return false;
    }
    const auto value = (base + (addend >> shift)) & mask;
    auto result = split ? insert_field(static_cast<std::uint32_t>(old),
                                       mips16_extend(static_cast<std::uint32_t>(value)), mips16_extend_mask)
                        : (old & ~(mask << position)) | (value << position);
    if (record.type == r_mips_64) {
        // Embedded o32 BFD writes a sign-extended 32-bit address in this field.
        result = static_cast<std::uint64_t>(static_cast<std::int32_t>(result));
    }
    if (halfwords) {
        as.write_integer(field.first(2), result >> 16);
        as.write_integer(field.last(2), result & 0xffffU);
    } else {
        as.write_integer(field, result);
    }
    return true;
}

void MipsTarget::order_relocations(const Assembler& as, std::span<std::uint8_t> contents,
                            std::vector<assembler::Relocation>& relocations) const {
    // A REL HI16 must precede a LO16 of the same symbol and addend, the
    // linker's rule for reassembling the split addend.
    if (model_.gnu) {
        gnu_order(as, contents, relocations);
        return;
    }
    std::stable_sort(relocations.begin(), relocations.end(),
                     [](const assembler::Relocation& left, const assembler::Relocation& right) {
                         return left.offset < right.offset;
                     });
    // As LLVM MC does, an unmatched HI16 (or GOT16 of a local symbol)
    // moves before the LO16 with the lowest addend no less than its own,
    // preferring an unmatched one.
    struct Entry {
        assembler::Relocation relocation;
        bool matched{};
    };
    std::list<Entry> sorted;
    std::vector<std::list<Entry>::iterator> highs;
    for (const auto& relocation : relocations) {
        sorted.push_back({relocation});
        if (paired_high(relocation)) highs.push_back(std::prev(sorted.end()));
    }
    for (const auto high : highs) {
        const auto& r = high->relocation;
        const auto next = std::next(high);
        if (next != sorted.end() && next->relocation.type == r_mips_lo16 &&
            next->relocation.symbol == r.symbol && next->relocation.addend == r.addend) {
            continue;
        }
        auto best = sorted.end();
        for (auto candidate = sorted.begin(); candidate != sorted.end(); ++candidate) {
            const auto& low = candidate->relocation;
            if (low.type == r_mips_lo16 && low.symbol == r.symbol && r.addend <= low.addend &&
                (best == sorted.end() || low.addend < best->relocation.addend ||
                 (!best->matched && low.addend == best->relocation.addend))) {
                best = candidate;
            }
        }
        if (best != sorted.end() && r.addend == best->relocation.addend) best->matched = true;
        sorted.splice(best, sorted, high);
    }
    std::size_t index = 0;
    for (const auto& entry : sorted) relocations[index++] = entry.relocation;
}

void MipsTarget::gnu_order(const Assembler& as, std::span<std::uint8_t> contents,
                            std::vector<assembler::Relocation>& relocations) const {
    // The section's fixups in creation order; a fixup resolved in place is
    // a gap, which separates a HI16 from the LO16 after it.
    struct Link {
        const assembler::Relocation* relocation{};
        std::int64_t addend{};
    };
    std::list<Link> chain;
    std::uint32_t next = 1;
    for (const auto& relocation : relocations) {
        for (; next < relocation.sequence; ++next) chain.push_back({});
        chain.push_back({&relocation, relocation.target_addend});
        next = relocation.sequence + 1;
    }
    using Position = std::list<Link>::iterator;
    const auto is = [](const Link& link, std::uint32_t type) {
        return link.relocation && link.relocation->type == type;
    };
    const auto high_part = [&](const Link& link) {
        return is(link, r_mips_pchi16) || (link.relocation && paired_high(*link.relocation));
    };
    const auto matches_low = [&](Position high, Position low) {
        if (!low->relocation || low->relocation->target != high->relocation->target) return false;
        if (is(*high, r_mips_pchi16)) {
            return is(*low, r_mips_pclo16) &&
                   static_cast<std::uint64_t>(low->addend) - static_cast<std::uint64_t>(high->addend) ==
                       low->relocation->offset - high->relocation->offset;
        }
        const auto mode = relocation_mode(high->relocation->type);
        const auto partner = mode == IsaMode::Standard ? r_mips_lo16 : compressed_relocation(mode, r_mips_lo16);
        return is(*low, partner) && low->addend >= high->addend;
    };
    const auto matched = [&](Position high) {
        const auto after = std::next(high);
        return after != chain.end() && matches_low(high, after) &&
               (is(*high, r_mips_pchi16) || after->addend == high->addend);
    };
    // A HI16 whose predecessor in the list has its LO16 next replaces it.
    std::vector<Position> highs;
    for (auto position = chain.begin(); position != chain.end(); ++position) {
        if (!high_part(*position)) continue;
        if (!highs.empty() && matched(highs.back())) highs.back() = position;
        else highs.push_back(position);
    }
    for (auto each = highs.rbegin(); each != highs.rend(); ++each) {
        const auto high = *each;
        if (matched(high)) continue;
        // The LO16 with the lowest addend no less than the HI16's; of equal
        // ones the last that no matched HI16 precedes.
        auto low = chain.end();
        bool claimed = false;
        for (auto position = chain.begin(); position != chain.end(); ++position) {
            if (matches_low(high, position) &&
                (low == chain.end() || position->addend < low->addend ||
                 (!claimed && position->addend == low->addend))) {
                low = position;
            }
            claimed = high_part(*position) && matched(position);
        }
        if (low == chain.end()) continue;
        if (!is(*high, r_mips_pchi16)) high->addend = low->addend;
        if (std::next(high) != low) chain.splice(low, chain, high);
    }
    std::vector<assembler::Relocation> ordered;
    ordered.reserve(relocations.size());
    for (const auto& link : chain) {
        if (!link.relocation) continue;
        auto& record = ordered.emplace_back(*link.relocation);
        if (record.target_addend == link.addend) continue;
        // Preserve the section offset folded into a local symbol's addend.
        const auto addend = static_cast<std::uint64_t>(record.addend) -
                            static_cast<std::uint64_t>(record.target_addend) +
                            static_cast<std::uint64_t>(link.addend);
        record.target_addend = link.addend;
        record.addend = static_cast<std::int64_t>(addend);
        if (record.offset <= contents.size() && contents.size() - record.offset >= 4) {
            auto field = contents.subspan(record.offset, 4);
            const auto mode = relocation_mode(record.type);
            if (mode == IsaMode::Standard) {
                const auto word = static_cast<std::uint32_t>(as.read_integer(field));
                as.write_integer(field, insert_field(word, high16(addend)));
            } else if (mode == IsaMode::MicroMips) {
                as.write_integer(field.last(2), high16(addend));
            } else {
                auto word = static_cast<std::uint32_t>((as.read_integer(field.first(2)) << 16) |
                                                      as.read_integer(field.last(2)));
                word = insert_field(word, mips16_extend(high16(addend)), mips16_extend_mask);
                as.write_integer(field.first(2), word >> 16);
                as.write_integer(field.last(2), word & 0xffffU);
            }
        }
    }
    relocations = std::move(ordered);
}

} // namespace

std::optional<std::vector<std::uint8_t>> assemble(
    const std::vector<const SourceFile*>& sources, const Subtarget& subtarget,
    const assembler::Options& options, SourceManager& manager, Diagnostics& diagnostics) {
    if (subtarget.has_feature(Feature::Mips16) && subtarget.has_feature(Feature::MicroMips)) {
        diagnostics.command_error("MIPS16e and microMIPS cannot be used in the same object");
        return std::nullopt;
    }
    if (options.small_data_limit.value_or(0) && subtarget.has_feature(Feature::AbiCalls)) {
        diagnostics.command_error("nonzero -G may not be used with abicalls");
        return std::nullopt;
    }
    if (new_abi(subtarget) && !subtarget.has_feature(Feature::Mips3)) {
        diagnostics.command_error("the new MIPS ABIs require 64-bit general registers");
        return std::nullopt;
    }
    MipsTarget target(model_for(subtarget, options.compiler_output), subtarget, options);
    return assembler::assemble(sources, target, options, manager, diagnostics);
}

} // namespace cross::mips
