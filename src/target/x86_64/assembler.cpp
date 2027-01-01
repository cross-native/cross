// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/assembler.hpp"

#include "assembler/assembler.hpp"
#include "model/model.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"
#include "target/x86_64/elf.hpp"
#include "target/x86_64/encodings.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace cross::x86_64 {
namespace {

using assembler::Assembler;
using assembler::Cursor;
using assembler::ExpressionId;
using assembler::FixupKind;
using assembler::Format;
using assembler::Statement;
namespace elf = assembler::elf;
namespace coff = assembler::coff;
namespace enc = encoding;

std::string lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

// Relocation specifiers written after '@'.
enum Specifier : std::uint8_t {
    spec_none,
    spec_plt,
    spec_gotpcrel,
    spec_gotpcrel_norelax,
    spec_got,
    spec_gotoff,
    spec_gotpc,
    spec_pltoff,
    spec_tpoff,
    spec_gottpoff,
    spec_dtpoff,
    spec_tlsgd,
    spec_tlsld,
    spec_tlsdesc,
    spec_tlscall,
    spec_size,
    spec_secrel32,
    spec_imgrel,
    spec_tlvp,
    spec_abs8,
};

struct SpecifierName {
    std::string_view name;
    Specifier value;
};

constexpr SpecifierName specifier_names[] = {
    {"plt", spec_plt},         {"gotpcrel", spec_gotpcrel}, {"gotpcrel_norelax", spec_gotpcrel_norelax},
    {"got", spec_got},         {"gotoff", spec_gotoff},     {"gotpc", spec_gotpc},
    {"pltoff", spec_pltoff},   {"tpoff", spec_tpoff},       {"gottpoff", spec_gottpoff},
    {"dtpoff", spec_dtpoff},   {"tlsgd", spec_tlsgd},       {"tlsld", spec_tlsld},
    {"tlsdesc", spec_tlsdesc}, {"tlscall", spec_tlscall},   {"size", spec_size},
    {"secrel32", spec_secrel32}, {"imgrel", spec_imgrel},   {"tlvp", spec_tlvp},
    {"abs8", spec_abs8},
};

// Target fixup kinds.
enum : std::uint16_t {
    fixup_pcrel1 = FixupKind::target_base,
    fixup_pcrel4,
    fixup_branch2,
    // A rel32 to a plain symbol: ELF PLT32.
    fixup_branch4,
    fixup_riprel4,
    // RIP-relative operands of instructions a linker may rewrite when
    // a GOT load resolves locally (GOTPCRELX, REX_GOTPCRELX, Mach-O
    // GOT_LOAD).
    fixup_riprel4_relax,
    fixup_riprel4_relax_rex,
    fixup_riprel4_movq_load,
    fixup_riprel4_code4,
    fixup_riprel4_code6,
    // A 32-bit field sign-extended to 64 bits (displacements, 64-bit
    // operations' immediates).
    fixup_signed4,
};

bool riprel(std::uint16_t kind) {
    return kind == fixup_riprel4 || kind == fixup_riprel4_relax || kind == fixup_riprel4_relax_rex ||
           kind == fixup_riprel4_movq_load || kind == fixup_riprel4_code4 ||
           kind == fixup_riprel4_code6;
}

// Registers.
enum class RegClass : std::uint8_t {
    None, Gpr8, Gpr8High, Gpr16, Gpr32, Gpr64, Rip, Xmm, Ymm, Zmm, Mask, Segment, St, Mmx, Control, Debug, Tile,
};

struct Register {
    RegClass cls{RegClass::None};
    std::uint8_t number{};
    [[nodiscard]] bool valid() const { return cls != RegClass::None; }
    friend bool operator==(Register, Register) = default;
};

std::optional<Register> parse_register_name(std::string_view text) {
    const auto name = lower(text);
    static constexpr std::array<std::string_view, 16> gpr64{"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                                                            "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};
    static constexpr std::array<std::string_view, 8> gpr32{"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    static constexpr std::array<std::string_view, 8> gpr16{"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
    static constexpr std::array<std::string_view, 8> gpr8{"al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil"};
    static constexpr std::array<std::string_view, 4> high8{"ah", "ch", "dh", "bh"};
    static constexpr std::array<std::string_view, 6> segments{"es", "cs", "ss", "ds", "fs", "gs"};
    for (std::uint8_t index = 0; index < 16; ++index) {
        if (name == gpr64[index]) return Register{RegClass::Gpr64, index};
    }
    for (std::uint8_t index = 0; index < 8; ++index) {
        if (name == gpr32[index]) return Register{RegClass::Gpr32, index};
        if (name == gpr16[index]) return Register{RegClass::Gpr16, index};
        if (name == gpr8[index]) return Register{RegClass::Gpr8, index};
    }
    for (std::uint8_t index = 0; index < 4; ++index) {
        if (name == high8[index]) return Register{RegClass::Gpr8High, static_cast<std::uint8_t>(index + 4)};
    }
    for (std::uint8_t index = 0; index < 6; ++index) {
        if (name == segments[index]) return Register{RegClass::Segment, index};
    }
    if (name == "rip") return Register{RegClass::Rip, 0};
    // r8d, r8w, r8b (and r8l), numbered registers of every class.
    const auto numbered = [&](std::string_view prefix, std::string_view suffix,
                              unsigned limit) -> std::optional<std::uint8_t> {
        if (!name.starts_with(prefix) || !name.ends_with(suffix) ||
            name.size() <= prefix.size() + suffix.size()) {
            return std::nullopt;
        }
        const auto digits = std::string_view(name).substr(prefix.size(), name.size() - prefix.size() - suffix.size());
        unsigned value = 0;
        const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size() || value >= limit ||
            (digits.size() > 1 && digits[0] == '0')) {
            return std::nullopt;
        }
        return static_cast<std::uint8_t>(value);
    };
    if (const auto number = numbered("r", "", 32); number && *number >= 16)
        return Register{RegClass::Gpr64, *number};
    for (const auto& [suffix, cls] : {std::pair{std::string_view{"d"}, RegClass::Gpr32},
                                      std::pair{std::string_view{"w"}, RegClass::Gpr16},
                                      std::pair{std::string_view{"b"}, RegClass::Gpr8},
                                      std::pair{std::string_view{"l"}, RegClass::Gpr8}}) {
        if (const auto number = numbered("r", suffix, 32); number && *number >= 8) return Register{cls, *number};
    }
    if (const auto number = numbered("xmm", "", 32)) return Register{RegClass::Xmm, *number};
    if (const auto number = numbered("ymm", "", 32)) return Register{RegClass::Ymm, *number};
    if (const auto number = numbered("zmm", "", 32)) return Register{RegClass::Zmm, *number};
    if (const auto number = numbered("k", "", 8)) return Register{RegClass::Mask, *number};
    if (const auto number = numbered("tmm", "", 8)) return Register{RegClass::Tile, *number};
    if (const auto number = numbered("mm", "", 8)) return Register{RegClass::Mmx, *number};
    if (const auto number = numbered("cr", "", 16)) return Register{RegClass::Control, *number};
    if (const auto number = numbered("db", "", 16)) return Register{RegClass::Debug, *number};
    if (const auto number = numbered("dr", "", 16)) return Register{RegClass::Debug, *number};
    if (name == "st") return Register{RegClass::St, 0};
    return std::nullopt;
}

unsigned register_size(Register reg) {
    switch (reg.cls) {
    case RegClass::Gpr8:
    case RegClass::Gpr8High: return 8;
    case RegClass::Gpr16: return 16;
    case RegClass::Gpr32: return 32;
    case RegClass::Gpr64: return 64;
    default: return 0;
    }
}

// An operand in either source dialect.
struct Operand {
    enum class Type : std::uint8_t { Register, Immediate, Memory, Target, Port } type{};
    Register reg;
    // The immediate, displacement, or branch target; none for a memory
    // operand without displacement.
    std::optional<ExpressionId> expression;
    // The expression's value when it involves no label.
    std::optional<std::int64_t> constant;
    Register segment;
    Register base;
    Register index;
    std::uint8_t scale{1};
    bool indirect{};
    unsigned memory_bits{};
    // AVX-512 decorations.
    std::uint8_t mask{};
    bool zeroing{};
    std::uint8_t broadcast{};
    SourceLocation location;
    [[nodiscard]] bool memory() const { return type == Type::Memory; }
};

// Rounding control of an AVX-512 instruction: {rn,rd,ru,rz}-sae or {sae}.
constexpr int rounding_sae_only = 4;
constexpr std::array<std::uint8_t, 6> segment_prefix{0x26, 0x2e, 0x36, 0x3e, 0x64, 0x65};

enum class Direction { Default, Load, Store };

struct Instruction {
    explicit Instruction(std::vector<Operand>& storage) : operands(storage) {}

    std::string mnemonic;
    std::vector<Operand>& operands;  // AT&T order
    int rounding{-1};
    unsigned rounding_position{};
    // Explicit prefixes.
    bool lock{};
    bool rep{};
    bool repne{};
    unsigned operand_bits{};
    unsigned address_bits{};
    Register segment;
    bool rex64{};
    bool notrack{};
    bool force_vex3{};
    bool force_evex{};
    bool force_rex2{};
    bool no_flags{};
    bool has_default_flags{};
    unsigned default_flags{};
    bool force_disp32{};
    Direction direction{};
    SourceLocation location;
};

// Short assembler identifiers fit in a word with their length. Compare
// the whole word on a hit. Longer spellings take the ordinary path.
std::uint64_t spelling(std::string_view name) {
    if (name.size() > 7) return 0;
    std::array<char, 8> bytes{};
    std::copy(name.begin(), name.end(), bytes.begin());
    bytes.back() = static_cast<char>(name.size());
    return std::bit_cast<std::uint64_t>(bytes);
}

struct AssemblyLookups {
    struct RegisterEntry { std::uint64_t name{}; Register reg; };
    std::array<RegisterEntry, 256> registers{};
    std::array<std::uint64_t, 256> ordinary{};

    // The plain AT&T operands that select an encoding. A displacement
    // changes the bytes but only its presence matters to form selection.
    struct Input {
        Operand::Type type{};
        Register reg, base, index;
        bool expression{};
        std::optional<std::int64_t> immediate;
        friend bool operator==(const Input&, const Input&) = default;
    };
    struct Selection {
        std::uint64_t name{};
        std::size_t count{};
        std::array<Input, 2> inputs{};
        friend bool operator==(const Selection&, const Selection&) = default;
    };
    struct Entry { Selection key; const enc::Form* form{}; };
    std::array<Entry, 1024> forms{};

    static std::size_t index(std::uint64_t word, unsigned bits) {
        return static_cast<std::size_t>((word * 0x9e3779b97f4a7c15ULL) >> (64 - bits));
    }

    Entry* lookup(const Instruction& instruction, Selection& key) {
        key.count = instruction.operands.size();
        if (key.count > key.inputs.size() || instruction.rounding >= 0 || instruction.has_default_flags)
            return nullptr;
        auto hash = key.name;
        for (std::size_t i = 0; i < key.count; ++i) {
            const auto& op = instruction.operands[i];
            if (op.mask || op.zeroing || op.broadcast || op.indirect || op.memory_bits || op.segment.valid())
                return nullptr;
            key.inputs[i] = {op.type, op.reg, op.base, op.index, op.expression.has_value(),
                             op.type == Operand::Type::Immediate ? op.constant : std::nullopt};
            hash = hash * 131 + static_cast<unsigned>(op.type) * 32 + op.reg.number +
                   static_cast<unsigned>(op.reg.cls) * 7 + op.base.number;
        }
        return &forms[index(hash, 10)];
    }
};

// One pending SEH frame (`.seh_proc` to `.seh_endproc`).
struct UnwindCode {
    std::uint8_t operation{};
    std::uint8_t reg{};
    std::uint32_t offset{};
    assembler::SymbolId label{};
};

struct UnwindFrame {
    assembler::SymbolId function{};
    assembler::SymbolId begin{};
    std::optional<assembler::SymbolId> prolog_end;
    std::optional<assembler::SymbolId> end;
    assembler::SectionId text{};
    std::vector<UnwindCode> codes;
    std::optional<std::size_t> frame_code;
    std::optional<assembler::SymbolId> handler;
    bool handles_unwind{};
    bool handles_exceptions{};
    std::optional<assembler::SymbolId> info;  // the UNWIND_INFO label
    bool format_emitted_{};
    SourceLocation location;
};

constexpr std::uint8_t uop_push_nonvol = 0;
constexpr std::uint8_t uop_alloc_large = 1;
constexpr std::uint8_t uop_alloc_small = 2;
constexpr std::uint8_t uop_set_fpreg = 3;
constexpr std::uint8_t uop_save_nonvol = 4;
constexpr std::uint8_t uop_save_xmm128 = 8;
constexpr std::uint8_t uop_push_machframe = 10;

struct Model {
    Format format{Format::Elf};
};

class X86Target final : public assembler::Target {
public:
    X86Target(Model model, const Subtarget& subtarget)
        : model_(model), subtarget_(subtarget),
          instructions_(model_registry().instruction_table(subtarget.target().architecture)) {}

    [[nodiscard]] assembler::ObjectInfo object() const override {
        assembler::ObjectInfo info;
        info.elf64 = true;
        info.big_endian = false;
        info.format = model_.format;
        switch (model_.format) {
        case Format::Elf:
            info.machine = 62;  // EM_X86_64
            info.rela = true;
            break;
        case Format::Coff:
            info.machine = 0x8664;  // IMAGE_FILE_MACHINE_AMD64
            break;
        case Format::MachO:
            info.cpu_type = 0x01000007;  // CPU_TYPE_X86_64
            info.cpu_subtype = 3;         // CPU_SUBTYPE_X86_64_ALL
            break;
        }
        return info;
    }
    [[nodiscard]] std::uint32_t elf_flags() const override { return 0; }
    [[nodiscard]] assembler::FrameFacts frame_facts() const override {
        assembler::FrameFacts facts;
        facts.code_alignment = 1;
        // COFF .debug_frame keeps the MCAsmInfo default slot size (4); ELF
        // and Mach-O use the 64-bit slot size (8), as LLVM MC does.
        facts.data_alignment = model_.format == Format::Coff ? -4 : -8;
        facts.return_address = 16;
        // DW_CFA_def_cfa %rsp, 8; DW_CFA_offset %rip, cfa-8 (the offset is
        // 8 / |data_alignment|).
        const std::uint8_t factor = model_.format == Format::Coff ? 2 : 1;
        facts.initial_instructions = {0x0c, 0x07, 0x08, 0x90, factor};
        facts.initial_cfa_offset = 8;
        // Mach-O: pcrel absptr (8 bytes); ELF and COFF: pcrel sdata4.
        facts.eh_pointer_encoding = model_.format == Format::MachO ? 0x10 : 0x1b;
        return facts;
    }
    [[nodiscard]] unsigned word_size() const override { return 2; }
    [[nodiscard]] bool power_of_two_align() const override { return model_.format == Format::MachO; }
    [[nodiscard]] std::uint32_t section_type(std::string_view name, std::uint32_t type) const override {
        // SHT_X86_64_UNWIND.
        if (model_.format == Format::Elf && name == ".eh_frame") return 0x70000001;
        return type;
    }
    [[nodiscard]] std::optional<unsigned> dwarf_register(std::string_view name) const override;
    [[nodiscard]] assembler::FixupInfo fixup_info(FixupKind kind) const override {
        switch (kind.value) {
        case fixup_pcrel1: return {1, true, false, r_x86_64_pc8, false, -1};
        case fixup_branch2: return {2, true, false, r_x86_64_pc16, false, -2};
        case fixup_pcrel4: case fixup_branch4: return {4, true, false, r_x86_64_pc32, false, -4};
        case fixup_signed4: return {4, false};
        default: return {4, true};
        }
    }
    [[nodiscard]] std::optional<std::uint8_t> specifier(std::string_view name) const override {
        const auto text = lower(name);
        for (const auto& entry : specifier_names) {
            if (entry.name == text) return entry.value;
        }
        return std::nullopt;
    }
    std::uint8_t code_mode() const override { return mode_; }
    void code_padding(std::span<std::uint8_t> bytes, std::uint8_t mode) const override;

    void instruction(Assembler& as, Statement& statement) override;
    bool directive(Assembler& as, Statement& statement) override;
    void finish(Assembler& as) override;
    void finish_tables(Assembler& as) override;
    bool apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t value,
                     std::span<std::uint8_t> bytes, bool relocated) const override;
    std::optional<assembler::RelocationChoice> relocation(
        Assembler& as, const assembler::Fixup& fixup, const assembler::Value& value,
        const assembler::Symbol& symbol, const assembler::Section* symbol_section) const override;
    bool macho_relocation(Assembler& as, assembler::SectionId section, const assembler::Fixup& fixup,
                          std::uint64_t place, std::uint64_t address, const assembler::Value& value,
                          std::int64_t& field, std::vector<assembler::Relocation>& relocations) const override;

private:
    struct Encoded {
        std::vector<std::uint8_t> bytes;
        struct Fixup {
            std::uint32_t offset{};
            FixupKind kind{};
            ExpressionId expression{};
        };
        std::vector<Fixup> fixups;
    };

    // Reuse the operand and byte buffers across statements.
    std::vector<Operand> operands_;
    std::vector<const Operand*> intel_;
    Encoded encoded_;

    bool parse_operands(Assembler& as, Cursor& cursor, Instruction& instruction);
    std::optional<Operand> parse_operand(Assembler& as, Cursor& cursor);
    std::optional<Operand> intel_operand(Assembler& as, Cursor& cursor);
    bool valid_address(Assembler& as, const Operand& operand) const;
    bool starts_register(Cursor cursor) const;
    std::optional<Register> parse_register(Assembler& as, Cursor& cursor);
    bool parse_decorations(Assembler& as, Cursor& cursor, Operand& operand);
    void rewrite_aliases(Assembler& as, Instruction& instruction);
    const enc::Form* match(Assembler& as, Instruction& instruction, std::vector<const Operand*>& intel);
    bool operand_matches(const enc::Form& form, enc::Kind kind, const Operand& operand,
                         const Instruction& instruction) const;
    void encode(Assembler& as, Instruction& instruction, const enc::Form& form,
                const std::vector<const Operand*>& operands);
    bool encode_memory(Assembler& as, Encoded& out, unsigned reg_field, const Operand& memory,
                       FixupKind rip_kind, FixupKind disp_kind, bool force_disp32, bool evex,
                       unsigned scale_bytes, unsigned trailing_bytes, unsigned address_bits, bool force_sib);
    void emit(Assembler& as, const Encoded& encoded, SourceLocation location);
    void emit_branch(Assembler& as, const Instruction& instruction, const enc::Form& form,
                     const Operand& target);

    // SEH.
    bool seh_directive(Assembler& as, std::string_view name, Statement& statement);
    UnwindFrame* current_frame(Assembler& as, SourceLocation location);
    void emit_unwind_info(Assembler& as, UnwindFrame& frame);
    assembler::SectionId unwind_section(Assembler& as, bool pdata, assembler::SectionId text);

    Model model_;
    const Subtarget& subtarget_;
    std::map<std::string_view, bool> extensions_;
    bool has_feature(std::string_view name) const {
        if (!extensions_.empty()) {
            const auto found = extensions_.find(name);
            if (found != extensions_.end()) return found->second;
        }
        return subtarget_.has_feature(name);
    }
    const InstructionTable* instructions_;
    std::unique_ptr<AssemblyLookups> lookups_;
    std::uint8_t mode_{64};
    bool intel_syntax_{};
    bool register_prefix_{true};
    std::vector<UnwindFrame> frames_;
    std::optional<std::size_t> open_frame_;
    // Unique unwind sections per text section, by text section.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> unwind_ids_;
};

std::optional<unsigned> X86Target::dwarf_register(std::string_view text) const {
    auto name = text;
    if (name.starts_with("%")) name.remove_prefix(1);
    const auto reg = parse_register_name(name);
    if (!reg) return std::nullopt;
    static constexpr std::array<unsigned, 8> low{0, 2, 1, 3, 7, 6, 4, 5};
    switch (reg->cls) {
    case RegClass::Gpr64:
    case RegClass::Gpr32:
        if (reg->number >= 16) return 130U + (reg->number - 16U);
        return reg->number < 8 ? low[reg->number] : reg->number;
    case RegClass::Rip: return 16;
    case RegClass::Xmm: return reg->number < 16 ? 17U + reg->number : 67U + (reg->number - 16U);
    case RegClass::St: return 33U + reg->number;
    case RegClass::Mmx: return 41U + reg->number;
    case RegClass::Mask: return 118U + reg->number;
    case RegClass::Segment: return 50U + reg->number;
    default: return std::nullopt;
    }
}

void X86Target::code_padding(std::span<std::uint8_t> bytes, std::uint8_t mode) const {
    if (mode == 16) {
        static constexpr std::uint8_t nops[][4] = {
            {0x90}, {0x66, 0x90}, {0x8d, 0x74, 0}, {0x8d, 0xb4, 0, 0},
        };
        while (!bytes.empty()) {
            const auto length = std::min<std::size_t>(bytes.size(), 4);
            std::copy_n(nops[length - 1], length, bytes.begin());
            bytes = bytes.subspan(length);
        }
        return;
    }
    if (mode == 32) {
        std::fill(bytes.begin(), bytes.end(), 0x90);
        return;
    }
    // The no-op sequences LLVM MC uses for x86-64, up to 15 bytes each
    // (longer ones repeat the 0x66 prefix).
    static constexpr std::array<std::array<std::uint8_t, 10>, 10> nops{{
        {0x90},
        {0x66, 0x90},
        {0x0f, 0x1f, 0x00},
        {0x0f, 0x1f, 0x40, 0x00},
        {0x0f, 0x1f, 0x44, 0x00, 0x00},
        {0x66, 0x0f, 0x1f, 0x44, 0x00, 0x00},
        {0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00},
        {0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
    }};
    std::size_t position = 0;
    while (position < bytes.size()) {
        const auto length = std::min<std::size_t>(bytes.size() - position, 15);
        const auto prefixes = length > 10 ? length - 10 : 0;
        for (std::size_t index = 0; index < prefixes; ++index) bytes[position++] = 0x66;
        const auto rest = length - prefixes;
        std::copy_n(nops[rest - 1].begin(), rest, bytes.begin() + static_cast<std::ptrdiff_t>(position));
        position += rest;
    }
}

bool X86Target::starts_register(Cursor cursor) const {
    if (register_prefix_) return cursor.peek() == '%';
    const auto name = cursor.identifier();
    return name && parse_register_name(*name).has_value();
}

std::optional<Register> X86Target::parse_register(Assembler& as, Cursor& cursor) {
    const auto location = cursor.location();
    if (register_prefix_ && !cursor.consume("%")) return std::nullopt;
    const auto name = cursor.identifier();
    if (!name) {
        as.error(location, "expected a register name after '%'");
        return std::nullopt;
    }
    const auto key = lookups_ ? spelling(*name) : 0;
    auto* entry = key ? &lookups_->registers[AssemblyLookups::index(key, 8)] : nullptr;
    auto reg = entry && entry->name == key ? std::optional{entry->reg} : parse_register_name(*name);
    if (reg && entry) *entry = {key, *reg};
    if (!reg) {
        as.error(location, "unknown register '%" + std::string(*name) + "'");
        return std::nullopt;
    }
    if (reg->cls == RegClass::St && cursor.rest().starts_with("(")) {
        cursor.consume("(");
        const auto index = as.parse_absolute(cursor);
        if (!index || !cursor.consume(")")) {
            as.error(location, "expected '%st(N)'");
            return std::nullopt;
        }
        if (*index < 0 || *index > 7) {
            as.error(location, "x87 stack register index out of range");
            return std::nullopt;
        }
        reg->number = static_cast<std::uint8_t>(*index);
    }
    return reg;
}

bool X86Target::parse_decorations(Assembler& as, Cursor& cursor, Operand& operand) {
    while (cursor.peek() == '{') {
        const auto location = cursor.location();
        cursor.consume("{");
        cursor.skip_space();
        if (starts_register(cursor)) {
            const auto reg = parse_register(as, cursor);
            if (!reg) return false;
            if (reg->cls != RegClass::Mask || reg->number == 0) {
                as.error(location, "expected a mask register %k1-%k7");
                return false;
            }
            operand.mask = reg->number;
        } else {
            const auto rest = cursor.rest();
            const auto close = rest.find('}');
            const auto word = lower(rest.substr(0, close));
            if (word == "z") {
                operand.zeroing = true;
            } else if (word.starts_with("1to")) {
                unsigned count = 0;
                const auto digits = std::string_view(word).substr(3);
                const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), count);
                if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size() ||
                    !std::has_single_bit(count) || count < 2 || count > 32) {
                    as.error(location, "invalid broadcast '{" + word + "}'");
                    return false;
                }
                operand.broadcast = static_cast<std::uint8_t>(count);
            } else {
                as.error(location, "unknown operand decoration '{" + word + "}'");
                return false;
            }
            cursor.set_position(cursor.position() + (close == std::string_view::npos ? rest.size() : close));
        }
        if (!cursor.consume("}")) {
            as.error(cursor.location(), "expected '}'");
            return false;
        }
    }
    return true;
}

std::optional<Operand> X86Target::parse_operand(Assembler& as, Cursor& cursor) {
    Operand operand;
    cursor.skip_space();
    operand.location = cursor.location();
    if (cursor.consume("*")) operand.indirect = true;
    cursor.skip_space();
    std::optional<Register> segment;
    if (starts_register(cursor)) {
        const auto reg = parse_register(as, cursor);
        if (!reg) return std::nullopt;
        if (cursor.peek() == ':') {
            if (reg->cls != RegClass::Segment) {
                as.error(operand.location, "expected a segment register before ':'");
                return std::nullopt;
            }
            cursor.consume(":");
            segment = reg;
        } else {
            operand.type = Operand::Type::Register;
            operand.reg = *reg;
            if (!parse_decorations(as, cursor, operand)) return std::nullopt;
            return operand;
        }
    } else if (cursor.peek() == '$') {
        cursor.consume("$");
        const auto expression = as.parse_expression(cursor);
        if (!expression) return std::nullopt;
        operand.type = Operand::Type::Immediate;
        operand.expression = *expression;
        operand.constant = as.constant_now(*expression);
        return operand;
    }
    // A displacement, unless a '(' starts the base and index.
    cursor.skip_space();
    bool base_follows = false;
    if (cursor.peek() == '(') {
        auto probe = cursor;
        probe.consume("(");
        const char next = probe.peek();
        base_follows = starts_register(probe) || next == ',';
    }
    if (!base_follows) {
        const auto expression = as.parse_expression(cursor);
        if (!expression) return std::nullopt;
        operand.expression = *expression;
        operand.constant = as.constant_now(*expression);
    }
    if (cursor.peek() != '(') {
        operand.type = segment ? Operand::Type::Memory : Operand::Type::Target;
        if (segment) operand.segment = *segment;
        if (!parse_decorations(as, cursor, operand)) return std::nullopt;
        return operand;
    }
    cursor.consume("(");
    operand.type = Operand::Type::Memory;
    if (segment) operand.segment = *segment;
    if (starts_register(cursor)) {
        const auto base = parse_register(as, cursor);
        if (!base) return std::nullopt;
        operand.base = *base;
    }
    if (cursor.consume(",")) {
        if (starts_register(cursor)) {
            const auto index = parse_register(as, cursor);
            if (!index) return std::nullopt;
            operand.index = *index;
        }
        if (cursor.consume(",")) {
            const auto location = cursor.location();
            const auto scale = as.parse_absolute(cursor);
            if (!scale) return std::nullopt;
            if (*scale != 1 && *scale != 2 && *scale != 4 && *scale != 8) {
                as.error(location, "scale factor must be 1, 2, 4, or 8");
                return std::nullopt;
            }
            operand.scale = static_cast<std::uint8_t>(*scale);
        }
    }
    if (!cursor.consume(")")) {
        as.error(cursor.location(), "expected ')' after the memory operand");
        return std::nullopt;
    }
    if (operand.base.cls == RegClass::Gpr16 && operand.base.number == 2 && !operand.index.valid() &&
        !operand.expression && !segment && !operand.indirect) {
        operand.type = Operand::Type::Port;
        return operand;
    }
    if (!valid_address(as, operand)) return std::nullopt;
    if (!parse_decorations(as, cursor, operand)) return std::nullopt;
    return operand;
}

bool X86Target::valid_address(Assembler& as, const Operand& operand) const {
    const auto valid_base = [&](Register reg) {
        return reg.cls == RegClass::Gpr32 || (mode_ == 64 && (reg.cls == RegClass::Gpr64 || reg.cls == RegClass::Rip)) ||
               (mode_ != 64 && reg.cls == RegClass::Gpr16);
    };
    if (operand.base.valid() && !valid_base(operand.base)) {
        as.error(operand.location, "invalid base register");
        return false;
    }
    if (operand.index.valid()) {
        const bool vector = operand.index.cls == RegClass::Xmm || operand.index.cls == RegClass::Ymm ||
                            operand.index.cls == RegClass::Zmm;
        if (!vector && ((!valid_base(operand.index) || operand.index.cls == RegClass::Rip) ||
                        operand.index.number == 4)) {
            as.error(operand.location, "invalid index register");
            return false;
        }
        if (operand.base.cls == RegClass::Rip) {
            as.error(operand.location, "%rip cannot be used with an index register");
            return false;
        }
    }
    if (operand.base.valid() && operand.index.valid() && !(operand.index.cls == RegClass::Xmm ||
        operand.index.cls == RegClass::Ymm || operand.index.cls == RegClass::Zmm) &&
        operand.base.cls != operand.index.cls) {
        as.error(operand.location, "base and index registers must have the same size");
        return false;
    }
    if (mode_ != 64 && ((operand.base.valid() && operand.base.number >= 8) ||
                        (operand.index.valid() && operand.index.number >= 8))) {
        as.error(operand.location, "extended address register requires 64-bit mode");
        return false;
    }
    return true;
}

namespace {

bool consume_word(Cursor& cursor, std::string_view word) {
    auto probe = cursor;
    const auto name = probe.identifier();
    if (!name || lower(*name) != word) return false;
    cursor = probe;
    return true;
}

} // namespace

std::optional<Operand> X86Target::intel_operand(Assembler& as, Cursor& cursor) {
    Operand operand;
    cursor.skip_space();
    operand.location = cursor.location();
    static constexpr std::pair<std::string_view, unsigned> sizes[] = {
        {"byte", 8}, {"word", 16}, {"dword", 32}, {"fword", 48}, {"qword", 64}, {"tbyte", 80},
        {"xmmword", 128}, {"oword", 128}, {"ymmword", 256}, {"zmmword", 512},
    };
    for (const auto& [name, width] : sizes) {
        auto probe = cursor;
        if (consume_word(probe, name) && consume_word(probe, "ptr")) {
            cursor = probe;
            operand.memory_bits = width;
            break;
        }
    }
    const bool offset = consume_word(cursor, "offset");
    if (offset) {
        auto probe = cursor;
        if (consume_word(probe, "flat") && probe.consume(":")) cursor = probe;
    }
    if (!offset && starts_register(cursor)) {
        const auto reg = parse_register(as, cursor);
        if (!reg) return std::nullopt;
        if (reg->cls == RegClass::Segment && cursor.consume(":")) {
            operand.segment = *reg;
        } else {
            if (operand.memory_bits) {
                as.error(operand.location, "expected memory after PTR");
                return std::nullopt;
            }
            operand.type = Operand::Type::Register;
            operand.reg = *reg;
            if (!parse_decorations(as, cursor, operand)) return std::nullopt;
            return operand;
        }
    }
    if (cursor.peek() != '[') {
        operand.expression = as.parse_expression(cursor);
        if (!operand.expression) return std::nullopt;
        operand.constant = as.constant_now(*operand.expression);
        operand.type = offset || (operand.constant && !operand.memory_bits && !operand.segment.valid())
                           ? Operand::Type::Immediate : Operand::Type::Target;
    }
    if (cursor.consume("[")) {
        operand.type = Operand::Type::Memory;
        bool subtract = cursor.consume("-");
        do {
            cursor.skip_space();
            const auto rest = cursor.rest();
            std::size_t end = 0;
            unsigned depth = 0;
            for (; end < rest.size(); ++end) {
                const auto ch = rest[end];
                if (!depth && (ch == '+' || ch == '-' || ch == ']')) break;
                if (ch == '(') ++depth;
                if (ch == ')' && depth) --depth;
            }
            Cursor term(rest.substr(0, end), cursor.location());
            cursor.set_position(cursor.position() + end);
            if (starts_register(term)) {
                const auto reg = parse_register(as, term);
                if (!reg) return std::nullopt;
                const bool scaled = term.consume("*");
                if (subtract || (operand.index.valid() && (operand.base.valid() || scaled))) {
                    as.error(operand.location, "invalid register term in memory address");
                    return std::nullopt;
                }
                if (scaled || operand.base.valid() || reg->cls == RegClass::Xmm ||
                    reg->cls == RegClass::Ymm || reg->cls == RegClass::Zmm) {
                    operand.index = *reg;
                    if (scaled) {
                        const auto scale = as.parse_absolute(term);
                        if (!scale || (*scale != 1 && *scale != 2 && *scale != 4 && *scale != 8)) {
                            as.error(operand.location, "scale factor must be 1, 2, 4, or 8");
                            return std::nullopt;
                        }
                        operand.scale = static_cast<std::uint8_t>(*scale);
                    } else if (reg->number == 4 && reg->cls == operand.base.cls) {
                        std::swap(operand.index, operand.base);
                    }
                } else {
                    operand.base = *reg;
                }
            } else {
                const auto expr = as.parse_expression(term);
                if (!expr) return std::nullopt;
                if (subtract || operand.expression) {
                    const auto left = operand.expression ? *operand.expression : as.constant(0, operand.location);
                    operand.expression = as.binary(subtract ? assembler::Operator::Subtract : assembler::Operator::Add,
                                                   left, *expr);
                } else {
                    operand.expression = expr;
                }
            }
            if (!term.at_end()) {
                as.error(term.location(), "unexpected text in memory address");
                return std::nullopt;
            }
            subtract = cursor.consume("-");
        } while (subtract || cursor.consume("+"));
        if (!cursor.consume("]")) {
            as.error(cursor.location(), "expected ']' after memory address");
            return std::nullopt;
        }
        if (!valid_address(as, operand)) return std::nullopt;
        if (operand.expression) operand.constant = as.constant_now(*operand.expression);
    } else if (operand.segment.valid() || operand.memory_bits) {
        operand.type = Operand::Type::Memory;
    }
    if (!parse_decorations(as, cursor, operand)) return std::nullopt;
    return operand;
}

bool X86Target::parse_operands(Assembler& as, Cursor& cursor, Instruction& instruction) {
    const auto conditional = [&](std::string_view name) {
        const auto has_condition = [&](std::string_view spelling) {
            return std::ranges::any_of(instructions_->x86_forms(spelling), [](const auto& item) {
                return item.encoding->apx == enc::Apx::Conditional;
            });
        };
        return has_condition(name) || (name.size() > 1 && mnemonic_suffix(name.back()) &&
                                       has_condition(name.substr(0, name.size() - 1)));
    };
    if (cursor.peek() == '{' && conditional(instruction.mnemonic) && cursor.consume("{")) {
        instruction.has_default_flags = true;
        const auto location = cursor.location();
        if (!consume_word(cursor, "dfv") || !cursor.consume("=")) {
            as.error(location, "expected {dfv=...} for the default flags");
            return false;
        }
        if (!cursor.consume("}")) {
            do {
                constexpr std::string_view flags[] = {"cf", "zf", "sf", "of"};
                const auto word = cursor.identifier();
                const auto found = word ? std::ranges::find(flags, lower(*word)) : std::end(flags);
                if (found == std::end(flags)) {
                    as.error(cursor.location(), "default flags must be of, sf, zf, or cf");
                    return false;
                }
                instruction.default_flags |= 1U << (found - std::begin(flags));
            } while (cursor.consume(","));
            if (!cursor.consume("}")) {
                as.error(cursor.location(), "expected '}' after default flags");
                return false;
            }
        }
    }
    if (cursor.at_end()) return true;
    for (;;) {
        cursor.skip_space();
        if (cursor.peek() == '{') {
            // A rounding operand: {rn-sae}, {rd-sae}, {ru-sae}, {rz-sae}, {sae}.
            const auto location = cursor.location();
            const auto rest = cursor.rest();
            const auto close = rest.find('}');
            const auto word = lower(rest.substr(1, close == std::string_view::npos ? rest.size() : close - 1));
            static constexpr std::array<std::string_view, 5> names{"rn-sae", "rd-sae", "ru-sae", "rz-sae", "sae"};
            const auto found = std::find(names.begin(), names.end(), word);
            if (close == std::string_view::npos || found == names.end()) {
                as.error(location, "expected a rounding operand such as {rn-sae}");
                return false;
            }
            if (instruction.rounding >= 0) {
                as.error(location, "repeated rounding operand");
                return false;
            }
            instruction.rounding = static_cast<int>(found - names.begin());
            instruction.rounding_position = static_cast<unsigned>(instruction.operands.size());
            cursor.set_position(cursor.position() + close + 1);
        } else {
            auto operand = intel_syntax_ ? intel_operand(as, cursor) : parse_operand(as, cursor);
            if (!operand) return false;
            instruction.operands.push_back(*operand);
        }
        if (intel_syntax_ && instruction.operands.size() == 1 &&
            (instruction.mnemonic == "call" || instruction.mnemonic == "jmp" ||
             instruction.mnemonic == "lcall" || instruction.mnemonic == "ljmp") && cursor.consume(":")) {
            if (instruction.mnemonic.front() != 'l') instruction.mnemonic.insert(0, "l");
            continue;
        }
        if (cursor.consume(",")) continue;
        if (!cursor.at_end()) {
            as.error(cursor.location(), "unexpected text after operand");
            return false;
        }
        return true;
    }
}

namespace {

struct PredicateName {
    std::string_view name;
    std::uint8_t value;
};

// SSE and AVX comparison predicates of the cmpXXps pseudo mnemonics.
constexpr PredicateName compare_predicates[] = {
    {"eq", 0},        {"lt", 1},        {"le", 2},        {"unord", 3},     {"neq", 4},
    {"nlt", 5},       {"nle", 6},       {"ord", 7},       {"eq_oq", 0},     {"lt_os", 1},
    {"le_os", 2},     {"unord_q", 3},   {"neq_uq", 4},    {"nlt_us", 5},    {"nle_us", 6},
    {"ord_q", 7},     {"eq_uq", 8},     {"nge", 9},       {"nge_us", 9},    {"ngt", 10},
    {"ngt_us", 10},   {"false", 11},    {"false_oq", 11}, {"neq_oq", 12},   {"ge", 13},
    {"ge_os", 13},    {"gt", 14},       {"gt_os", 14},    {"true", 15},     {"true_uq", 15},
    {"eq_os", 16},    {"lt_oq", 17},    {"le_oq", 18},    {"unord_s", 19},  {"neq_us", 20},
    {"nlt_uq", 21},   {"nle_uq", 22},   {"ord_s", 23},    {"eq_us", 24},    {"nge_uq", 25},
    {"ngt_uq", 26},   {"false_os", 27}, {"neq_os", 28},   {"ge_oq", 29},    {"gt_oq", 30},
    {"true_us", 31},
};

// AVX-512 integer comparison predicates of the vpcmpXX pseudo mnemonics.
constexpr PredicateName integer_predicates[] = {
    {"eq", 0}, {"lt", 1}, {"le", 2}, {"false", 3}, {"neq", 4}, {"nlt", 5}, {"nle", 6}, {"true", 7},
};

std::optional<std::pair<std::string_view, int>> pclmul_alias(std::string_view mnemonic) {
    const bool vector = mnemonic.starts_with("vpclmul");
    if (vector || mnemonic.starts_with("pclmul")) {
        const auto suffix = mnemonic.substr(vector ? 7 : 6);
        for (const auto& [name, selector] : {std::pair{"lqlqdq", 0}, {"hqlqdq", 1}, {"lqhqdq", 16}, {"hqhqdq", 17}}) {
            if (suffix == name) {
                return std::pair{vector ? "vpclmulqdq" : "pclmulqdq", selector};
            }
        }
    }
    return std::nullopt;
}

std::optional<std::pair<std::string, unsigned>> comparison_alias(std::string_view mnemonic) {
    // cmp<predicate>{ps,pd,ss,sd} and the v-prefixed forms.
    for (const bool vex : {false, true}) {
        const std::string_view prefix = vex ? "vcmp" : "cmp";
        if (!mnemonic.starts_with(prefix) || mnemonic.size() < prefix.size() + 3) continue;
        const auto type = mnemonic.substr(mnemonic.size() - 2);
        if (type != "ps" && type != "pd" && type != "ss" && type != "sd") continue;
        const auto predicate = mnemonic.substr(prefix.size(), mnemonic.size() - prefix.size() - 2);
        for (const auto& [name, value] : compare_predicates) {
            if (name != predicate || (!vex && value > 7)) continue;
            return std::pair{std::string(prefix) + std::string(type), value};
        }
    }
    // vpcmp<predicate>[u]{b,w,d,q}.
    if (mnemonic.starts_with("vpcmp") && mnemonic.size() > 6) {
        auto rest = mnemonic.substr(5);
        const char element = rest.back();
        if (element == 'b' || element == 'w' || element == 'd' || element == 'q') {
            rest.remove_suffix(1);
            bool is_unsigned = false;
            if (rest.ends_with('u')) {
                is_unsigned = true;
                rest.remove_suffix(1);
            }
            for (const auto& [name, value] : integer_predicates) {
                if (name != rest) continue;
                return std::pair{std::string("vpcmp") + (is_unsigned ? "u" : "") + element, value};
            }
        }
    }
    return std::nullopt;
}

constexpr std::pair<std::string_view, std::string_view> wait_forms[] = {
    {"feni", "fneni"}, {"fdisi", "fndisi"}, {"fsetpm", "fnsetpm"},
    {"fclex", "fnclex"}, {"finit", "fninit"}, {"fstcw", "fnstcw"},
    {"fstsw", "fnstsw"}, {"fstenv", "fnstenv"}, {"fsave", "fnsave"},
    {"fstenvs", "fnstenv"}, {"fstcww", "fnstcww"}, {"fstsww", "fnstsww"},
};

constexpr std::pair<std::string_view, std::string_view> intel_aliases[] = {
    {"iretd", "iretl"}, {"retf", "lret"}, {"pushfd", "pushfl"}, {"popfd", "popfl"},
    {"pushad", "pushal"}, {"popad", "popal"},
};

} // namespace

void X86Target::rewrite_aliases(Assembler& as, Instruction& instruction) {
    auto& mnemonic = instruction.mnemonic;
    const auto prepend_immediate = [&](std::int64_t value) {
        Operand immediate;
        immediate.type = Operand::Type::Immediate;
        immediate.expression = as.constant(value, instruction.location);
        immediate.constant = value;
        immediate.location = instruction.location;
        instruction.operands.insert(instruction.operands.begin(), immediate);
        if (!intel_syntax_ && instruction.rounding >= 0) ++instruction.rounding_position;
    };
    if (const auto alias = pclmul_alias(mnemonic)) {
        mnemonic = alias->first;
        prepend_immediate(alias->second);
        return;
    }
    if (!instructions_->x86_forms(mnemonic).empty()) {
        // `imul $imm, %reg` multiplies the register in place.
        if (mnemonic.starts_with("imul") && instruction.operands.size() == 2 &&
            instruction.operands[0].type == Operand::Type::Immediate &&
            instruction.operands[1].type == Operand::Type::Register) {
            instruction.operands.push_back(instruction.operands[1]);
        }
        return;
    }
    // Suffixed imul: imull $3, %ecx.
    if ((mnemonic.size() == 5 || mnemonic == "imulzuw") && mnemonic.starts_with("imul") && instruction.operands.size() == 2 &&
        instruction.operands[0].type == Operand::Type::Immediate &&
        instruction.operands[1].type == Operand::Type::Register) {
        instruction.operands.push_back(instruction.operands[1]);
        return;
    }
    if (const auto alias = comparison_alias(mnemonic)) {
        mnemonic = alias->first;
        prepend_immediate(alias->second);
    }
}

unsigned memory_width(const enc::Form& form, enc::Kind kind, unsigned broadcast) {
    using K = enc::Kind;
    unsigned width = 0;
    switch (kind) {
    case K::Rm8: case K::M8: case K::Xm8: case K::Km8: width = 8; break;
    case K::Rm16: case K::M16: case K::Xm16: case K::Km16: case K::R32m16: width = 16; break;
    case K::Mmm32: case K::Rm32: case K::M32: case K::Xm32: case K::Km32: width = 32; break;
    case K::Rm64: case K::M64: case K::Xm64: case K::Km64: case K::Mmm64: case K::Ym64: width = 64; break;
    case K::M48: width = 48; break;
    case K::M80: width = 80; break;
    case K::M128: case K::Xm128: case K::Ym128: case K::Zm128: width = 128; break;
    case K::M256: case K::Ym256: case K::Zm256: width = 256; break;
    case K::M512: case K::Zm512: width = 512; break;
    case K::Moffs: case K::SourceIndex: case K::DestIndex: width = form.size; break;
    case K::VsibX: case K::VsibY: case K::VsibZ: width = (form.flags & enc::flag::w) ? 64 : 32; break;
    default: break;
    }
    if (broadcast) width /= broadcast;
    return width;
}

bool X86Target::operand_matches(const enc::Form& form, enc::Kind kind, const Operand& operand,
                                const Instruction& instruction) const {
    using K = enc::Kind;
    const auto is_reg = [&](RegClass cls) {
        return operand.type == Operand::Type::Register && operand.reg.cls == cls;
    };
    const bool memory = operand.type == Operand::Type::Memory ||
                        (operand.type == Operand::Type::Target &&
                         (operand.indirect || form.layout != enc::Layout::D));
    const bool plain = operand.mask == 0 && !operand.zeroing && operand.broadcast == 0;
    const auto gpr8 = [&]() { return is_reg(RegClass::Gpr8) || is_reg(RegClass::Gpr8High); };
    const auto immediate = [&](std::int64_t low, std::int64_t high) {
        if (operand.type != Operand::Type::Immediate) return false;
        if (!operand.constant) return true;
        return *operand.constant >= low && *operand.constant <= high;
    };
    const bool vector_index = operand.index.cls == RegClass::Xmm || operand.index.cls == RegClass::Ymm ||
                              operand.index.cls == RegClass::Zmm;
    if (vector_index && (kind < K::VsibX || kind > K::VsibZ ||
        operand.base.cls == RegClass::Gpr16 || instruction.address_bits == 16 ||
        (mode_ == 16 && !operand.base.valid() && !instruction.address_bits))) return false;
    if (memory && operand.memory_bits && kind != K::Mem && kind != K::SibMem &&
        memory_width(form, kind, operand.broadcast) != operand.memory_bits) return false;
    switch (kind) {
    case K::None: return false;
    case K::R8: return gpr8();
    case K::R16: return is_reg(RegClass::Gpr16);
    case K::R32: return is_reg(RegClass::Gpr32);
    case K::R64: return is_reg(RegClass::Gpr64);
    case K::Rm8: return gpr8() || (memory && plain);
    case K::Rm16: return is_reg(RegClass::Gpr16) || (memory && plain);
    case K::R32m16: case K::Rm32: return is_reg(RegClass::Gpr32) || (memory && plain);
    case K::Rm64: return is_reg(RegClass::Gpr64) || (memory && plain);
    case K::Mem:
    case K::M8:
    case K::M16:
    case K::M32:
    case K::M64:
    case K::M48:
    case K::M80:
    case K::M128:
    case K::M256:
    case K::M512: return memory;
    case K::Al: return is_reg(RegClass::Gpr8) && operand.reg.number == 0;
    case K::Ax: return is_reg(RegClass::Gpr16) && operand.reg.number == 0;
    case K::Eax: return is_reg(RegClass::Gpr32) && operand.reg.number == 0;
    case K::Rax: return is_reg(RegClass::Gpr64) && operand.reg.number == 0;
    case K::Cl: return is_reg(RegClass::Gpr8) && operand.reg.number == 1;
    case K::Dx: return operand.type == Operand::Type::Port || (is_reg(RegClass::Gpr16) && operand.reg.number == 2);
    case K::St0: return is_reg(RegClass::St) && operand.reg.number == 0;
    case K::St: return is_reg(RegClass::St);
    case K::Xmm0: return is_reg(RegClass::Xmm) && operand.reg.number == 0;
    case K::I8: return immediate(-128, 255);
    case K::S8: {
        if (operand.type != Operand::Type::Immediate || !operand.constant) return false;
        const auto value = *operand.constant;
        if (value >= -128 && value <= 127) return true;
        // A value written as the operation's unsigned width.
        if (form.size == 16) return value >= 0xff80 && value <= 0xffff;
        if (form.size == 32) return value >= 0xffffff80LL && value <= 0xffffffffLL;
        return false;
    }
    case K::I16: return immediate(-32768, 65535);
    case K::I32: return immediate(INT32_MIN, 0xffffffffLL);
    case K::S32: return immediate(INT32_MIN, INT32_MAX);
    case K::I64: return operand.type == Operand::Type::Immediate;
    case K::One: return operand.type == Operand::Type::Immediate && operand.constant && *operand.constant == 1;
    case K::Target64:
        return plain && !operand.indirect && (operand.type == Operand::Type::Immediate ||
            (intel_syntax_ && operand.type == Operand::Type::Target && !operand.memory_bits && !operand.segment.valid()));
    case K::Rel8:
    case K::Rel32: return (operand.type == Operand::Type::Target ||
                           (intel_syntax_ && operand.type == Operand::Type::Immediate)) && !operand.indirect && plain;
    case K::Xmm: return is_reg(RegClass::Xmm);
    case K::Ymm: return is_reg(RegClass::Ymm);
    case K::Zmm: return is_reg(RegClass::Zmm);
    case K::Xm8:
    case K::Xm16:
    case K::Xm32:
    case K::Xm64:
    case K::Xm128: return is_reg(RegClass::Xmm) || memory;
    case K::Ym64: case K::Ym128: case K::Ym256: return is_reg(RegClass::Ymm) || memory;
    case K::Zm128: case K::Zm256: case K::Zm512: return is_reg(RegClass::Zmm) || memory;
    case K::K: return is_reg(RegClass::Mask);
    case K::Km8:
    case K::Km16:
    case K::Km32:
    case K::Km64: return is_reg(RegClass::Mask) || (memory && plain);
    case K::Tile: return is_reg(RegClass::Tile);
    case K::SibMem: return memory && operand.base.cls != RegClass::Rip && plain;
    case K::Mm: return is_reg(RegClass::Mmx);
    case K::SourceIndex: case K::DestIndex:
        return memory && register_size(operand.base) && operand.base.number == (kind == K::SourceIndex ? 6 : 7) &&
               !operand.index.valid() && !operand.expression &&
               (kind == K::SourceIndex || !operand.segment.valid() || operand.segment.number == 0);
    case K::Es: case K::Cs: case K::Ss: case K::Ds: case K::Fs: case K::Gs:
        return is_reg(RegClass::Segment) && operand.reg.number == unsigned(kind) - unsigned(K::Es);
    case K::VsibX: return memory && operand.index.cls == RegClass::Xmm;
    case K::VsibY: return memory && operand.index.cls == RegClass::Ymm;
    case K::VsibZ: return memory && operand.index.cls == RegClass::Zmm;
    case K::Mmm32:
    case K::Mmm64: return is_reg(RegClass::Mmx) || (memory && plain);
    case K::Control: return is_reg(RegClass::Control);
    case K::Debug: return is_reg(RegClass::Debug);
    case K::Three: return operand.type == Operand::Type::Immediate && operand.constant == 3;
    case K::Moffs: return memory && !operand.base.valid() && !operand.index.valid() &&
                          (!operand.memory_bits || operand.memory_bits == form.size);
    case K::Seg: return is_reg(RegClass::Segment);
    }
    (void)instruction;
    return false;
}

namespace {

bool extended_gpr(Register reg) {
    return reg.number >= 16 && register_size(reg) != 0;
}

bool rex2_eligible(const enc::Form& form, bool explicit_operands) {
    if (form.space != enc::Space::Legacy || form.map > enc::Map::M0F ||
        !explicit_operands || form.layout == enc::Layout::A || form.layout == enc::Layout::D ||
        form.layout == enc::Layout::None || form.no_rex2)
        return false;
    const unsigned row = form.opcode >> 4;
    return form.map == enc::Map::One ? row != 4 && row != 7 && row != 10 && row != 14
                                    : row != 3 && row != 8;
}

} // namespace

const enc::Form* X86Target::match(Assembler& as, Instruction& instruction,
                                  std::vector<const Operand*>& intel) {
    const auto& mnemonic = instruction.mnemonic;
    struct Candidate {
        std::span<const InstructionTable::X86Form> forms;
        unsigned suffix{};
        unsigned vector_bits{};
    };
    std::array<Candidate, 2> candidates{};
    unsigned candidate_count = 0;
    const auto append = [&](std::string_view name, unsigned size, unsigned bits = 0) {
        const auto forms = instructions_->x86_forms(name);
        if (!forms.empty() && (!bits || std::ranges::any_of(forms, [](const auto& item) {
                return item.encoding->vector_suffix;
            }))) candidates[candidate_count++] = {forms, size, bits};
    };
    append(mnemonic, 0);
    if (mnemonic.size() > 1) {
        const auto base = std::string_view(mnemonic).substr(0, mnemonic.size() - 1);
        if (const unsigned size = mnemonic_suffix(mnemonic.back())) append(base, size);
        if (!intel_syntax_) {
            const char c = mnemonic.back();
            const unsigned bits = c == 'x' ? 128 : c == 'y' ? 256 : c == 'z' ? 512 : 0;
            if (bits) append(base, 0, bits);
        }
    }
    if (candidate_count == 0) {
        as.error(instruction.location, "unknown instruction '" + instruction.mnemonic + "'");
        return nullptr;
    }
    intel.clear();
    for (auto operand = instruction.operands.rbegin(); operand != instruction.operands.rend(); ++operand) {
        intel.push_back(&*operand);
    }
    const auto count = static_cast<unsigned>(intel.size());
    const bool decorated = instruction.rounding >= 0 ||
                           std::any_of(intel.begin(), intel.end(), [](const Operand* operand) {
                               return operand->mask != 0 || operand->zeroing || operand->broadcast != 0;
                           });
    const auto high_register = [](const Operand* operand) {
        const auto& reg = operand->type == Operand::Type::Register ? operand->reg : operand->index;
        return (reg.cls == RegClass::Xmm || reg.cls == RegClass::Ymm || reg.cls == RegClass::Zmm) &&
               reg.number >= 16;
    };
    const bool uses_high = std::any_of(intel.begin(), intel.end(), high_register);
    const bool has_egpr = std::ranges::any_of(intel, [](const Operand* operand) {
        return extended_gpr(operand->reg) || extended_gpr(operand->base) || extended_gpr(operand->index);
    });
    const bool explicit_gpr_or_mem = std::ranges::any_of(intel, [](const Operand* operand) {
        return register_size(operand->reg) != 0 || operand->memory() || operand->type == Operand::Type::Target;
    });
    const auto preferred_direction = [&](const enc::Form& form) {
        using L = enc::Layout;
        if (instruction.direction == Direction::Load) return form.layout == L::RM || form.layout == L::RVM;
        if (instruction.direction == Direction::Store) return form.layout == L::MR || form.layout == L::MVR;
        return false;
    };
    const enc::Form* first = nullptr;
    const ModelInstruction* first_source = nullptr;
    unsigned first_size = 0;
    bool size_pinned = false;
    bool ambiguous = false;
    unsigned inferred_memory_size = 0;
    bool vector_ambiguous = false;
    const bool explicit_size = std::any_of(intel.begin(), intel.end(), [](const Operand* op) {
        return op->memory_bits || (op->type == Operand::Type::Register && register_size(op->reg));
    });
    bool unavailable = false;
    for (const auto& [forms, suffix, vector_bits] : std::span(candidates).first(candidate_count)) {
        for (const auto& [encoding, model] : forms) {
            const auto& form = *encoding;
            if (vector_bits && !form.vector_suffix) continue;
            if (form.operand_count() != count || ((form.flags & enc::flag::rev_only) &&
                instruction.direction != Direction::Store)) continue;
            if (suffix != 0 && form.size != suffix) continue;
            if (vector_bits && vector_bits != (form.flags & enc::flag::l512 ? 512U :
                                               form.flags & enc::flag::l256 ? 256U : 128U)) continue;
            if (form.att_default32 && !intel_syntax_ && !explicit_size && !suffix && form.size != 32)
                continue;
            namespace fl = enc::flag;
            if (form.flags & (intel_syntax_ ? fl::att_only : fl::intel_only)) continue;
            if (mode_ == 64 && (form.flags & fl::legacy_mode)) continue;
            if (mode_ != 64 && ((form.flags & fl::long_mode) ||
                (form.space == enc::Space::Legacy && (form.flags & fl::w)))) continue;
            if ((form.flags & fl::address_count) &&
                ((mode_ == 64 && form.size == 16) || (mode_ != 64 && form.size == 64))) continue;
            const bool port = count == 1 && form.operands[0] == enc::Kind::Dx;
            const auto default_size = instruction.operand_bits ? instruction.operand_bits :
                                      mode_ == 64 && (form.flags & fl::long_default32) ? 32U : mode_;
            const bool sized = explicit_size && form.operands[0] != enc::Kind::Mem && !port;
            if (!suffix && !sized && (form.flags & fl::default_size) && form.size != default_size) continue;
            using Apx = enc::Apx;
            if (form.space != enc::Space::Evex && (decorated || uses_high || instruction.force_evex)) continue;
            if (instruction.has_default_flags && form.apx != Apx::Conditional) continue;
            if (instruction.no_flags && !form.apx_nf) continue;
            if (form.apx == Apx::Promoted && !has_egpr && !instruction.force_evex && !instruction.no_flags)
                continue;
            if (form.apx != Apx::None && (instruction.lock || instruction.rep || instruction.repne ||
                instruction.operand_bits || instruction.rex64 ||
                (instruction.address_bits && form.operands[0] == enc::Kind::Target64))) continue;
            if (instruction.force_rex2 || (has_egpr && form.space == enc::Space::Legacy)) {
                if (form.apx != Apx::Rex2 && !rex2_eligible(form, explicit_gpr_or_mem)) continue;
            }
            if (has_egpr && form.space == enc::Space::Vex) continue;
            if (form.apx == Apx::Push2 || form.apx == Apx::Pop2) {
                if (intel[0]->reg.number == 4 || intel[1]->reg.number == 4 ||
                    (form.apx == Apx::Pop2 && intel[0]->reg.number == intel[1]->reg.number)) continue;
            }
            if ((form.apx != Apx::None || has_egpr || instruction.force_rex2) &&
                std::ranges::any_of(intel, [](const Operand* operand) {
                    return operand->reg.cls == RegClass::Gpr8High;
                })) continue;
            if (form.space == enc::Space::Evex) {
                if ((form.flags & fl::mask_required) && (count == 0 || !intel[0]->mask)) continue;
                if (instruction.rounding >= 0) {
                    const auto required = instruction.rounding == rounding_sae_only ? fl::sae : fl::rounding;
                    if (!(form.flags & required)) continue;
                    // The scalar sources at the end of Intel operand order
                    // precede the rounding operand in AT&T order.
                    unsigned scalar_sources = 0;
                    for (auto i = count; i > 1; --i) {
                        const auto& source = *intel[i - 1];
                        if (source.type != Operand::Type::Immediate && !register_size(source.reg)) break;
                        ++scalar_sources;
                    }
                    const auto position = intel_syntax_ ? count - scalar_sources : scalar_sources;
                    if (instruction.rounding_position != position) continue;
                    if (std::any_of(intel.begin(), intel.end(), [](const Operand* operand) {
                            return operand->type != Operand::Type::Register &&
                                   operand->type != Operand::Type::Immediate;
                        })) {
                        continue;
                    }
                }
                bool fits = true;
                for (unsigned index = 0; index < count && fits; ++index) {
                    const auto* operand = intel[index];
                    if (operand->mask != 0 && (index != 0 || (form.flags & enc::flag::mask) == 0)) fits = false;
                    if (operand->zeroing && (index != 0 || operand->type != Operand::Type::Register ||
                                             !operand->mask ||
                                             (form.flags & enc::flag::zero) == 0)) fits = false;
                    if (operand->broadcast != 0) {
                        const unsigned element =
                            (form.flags & enc::flag::broadcast32) != 0   ? 32
                            : (form.flags & enc::flag::broadcast64) != 0 ? 64
                            : (form.flags & enc::flag::broadcast16) != 0 ? 16 : 0;
                        const auto width = memory_width(form, form.operands[index], 0);
                        if (!element || operand->type == Operand::Type::Register ||
                            operand->broadcast != width / element) {
                            fits = false;
                        }
                    }
                }
                if (!fits) continue;
            }
            bool ok = true;
            for (unsigned index = 0; index < count && ok; ++index) {
                ok = operand_matches(form, form.operands[index], *intel[index], instruction);
            }
            if (!ok) continue;
            if (((form.apx != Apx::None || has_egpr || instruction.force_rex2) &&
                 (mode_ != 64 || !has_feature("apx-f"))) ||
                (!baseline_registry_feature(&subtarget_.target(), form.required_feature) && !has_feature(form.required_feature))) {
                unavailable = true;
                continue;
            }
            if (!model->features.empty() || !model->x86->requires_features.empty() || !model->excludes.empty()) {
                const auto enabled = [&](std::string_view feature) {
                    if (has_feature(feature)) return true;
                    // AVX10.1 includes these AVX-512 families at every vector length.
                    constexpr std::string_view avx10_1[] = {
                        "avx512f", "avx512vl", "avx512dq", "avx512cd", "avx512bw", "avx512vbmi",
                        "avx512ifma", "avx512vnni", "avx512bf16", "avx512vpopcntdq", "avx512vbmi2",
                        "avx512bitalg", "avx512fp16",
                    };
                    return model->shipped && has_feature("avx10.1") &&
                           std::ranges::find(avx10_1, feature) != std::end(avx10_1);
                };
                if ((!model->features.empty() && std::ranges::none_of(model->features, enabled)) ||
                    !std::ranges::all_of(model->x86->requires_features, enabled) ||
                    std::ranges::any_of(model->excludes, enabled)) {
                    unavailable = true;
                    continue;
                }
            }
            if ((intel_syntax_ || (form.vector_suffix && !vector_bits)) && !suffix) {
                for (unsigned i = 0; i < count; ++i) {
                    if (intel[i]->memory_bits || (!intel[i]->memory() && intel[i]->type != Operand::Type::Target))
                        continue;
                    const auto width = memory_width(form, form.operands[i], intel[i]->broadcast);
                    if (!width) continue;
                    if (inferred_memory_size && inferred_memory_size != width) {
                        ambiguous = true;
                        vector_ambiguous = !intel_syntax_;
                    }
                    inferred_memory_size = width;
                }
            }
            // The accumulator exchange cannot name %eax: 0x90 is nop.
            if (form.exclude_eax_pair) {
                const bool accumulator_twice = std::all_of(intel.begin(), intel.end(), [](const Operand* operand) {
                    return operand->reg.number == 0;
                });
                if (accumulator_twice) continue;
            }
            const bool pinned =
                suffix != 0 || form.size == 0 ||
                std::any_of(intel.begin(), intel.end(), [](const Operand* operand) {
                    return operand->type == Operand::Type::Register && register_size(operand->reg) != 0;
                });
            if (!first || (first->space == form.space && preferred_direction(form) &&
                           !preferred_direction(*first))) {
                first = &form;
                first_source = model;
                first_size = form.size;
                size_pinned = pinned;
            } else if (!size_pinned && form.size != first_size && form.size != 0) {
                ambiguous = true;
            }
        }
    }
    if (!first) {
        as.error(instruction.location, unavailable
            ? "instruction '" + mnemonic + "' is unavailable with the selected x86-64 features"
            : "invalid operands for instruction '" + mnemonic + "'");
        return nullptr;
    }
    if (ambiguous) {
        as.error(instruction.location, "ambiguous operand size for '" + instruction.mnemonic +
                                       (intel_syntax_ ? "'; specify the memory width with PTR"
                                        : vector_ambiguous ? "'; add an x, y, or z suffix"
                                                           : "'; add a b, w, l, or q suffix"));
        return nullptr;
    }
    // Use the same mnemonic's store form when putting the extended source
    // in ModRM.reg saves a VEX prefix byte.
    if ((first->flags & enc::flag::reverse) && !instruction.force_vex3 && instruction.direction == Direction::Default &&
        intel.back()->type == Operand::Type::Register && intel.back()->reg.number >= 8 &&
        intel.front()->reg.number < 8) {
        const auto layout = first->layout == enc::Layout::RVM ? enc::Layout::MVR : enc::Layout::MR;
        for (const auto& item : instructions_->x86_forms(first->mnemonic)) {
            const auto& other = *item.encoding;
            constexpr auto match_flags = enc::flag::l256 | enc::flag::att_only | enc::flag::intel_only |
                                         enc::flag::legacy_mode | enc::flag::long_mode;
            if (item.source != first_source || other.required_feature != first->required_feature ||
                other.space != first->space || other.layout != layout || other.operand_count() != count ||
                ((other.flags ^ first->flags) & match_flags)) continue;
            bool fits = true;
            for (unsigned i = 0; i < count && fits; ++i)
                fits = operand_matches(other, other.operands[i], *intel[i], instruction);
            if (fits) return &other;
        }
    }
    return first;
}

namespace {

std::uint8_t modrm(unsigned mod, unsigned reg, unsigned rm) {
    return static_cast<std::uint8_t>((mod << 6U) | ((reg & 7U) << 3U) | (rm & 7U));
}

// The byte count of a compressed-displacement scale for an EVEX tuple.
unsigned compressed_scale(const enc::Form& form, const Operand& memory, unsigned length_bytes) {
    using T = enc::Tuple;
    const unsigned element = (form.flags & enc::flag::element64) != 0 || (form.flags & enc::flag::broadcast64) != 0
                                 ? 8
                             : (form.flags & (enc::flag::element16 | enc::flag::broadcast16)) != 0 ? 2
                             : (form.flags & enc::flag::element8) != 0  ? 1
                                                                        : 4;
    switch (form.tuple) {
    case T::None: return 1;
    case T::Full: return memory.broadcast != 0 ? element : length_bytes;
    case T::Half: return memory.broadcast != 0 ? element : length_bytes / 2;
    case T::Quarter: return memory.broadcast != 0 ? element : length_bytes / 4;
    case T::FullMem: return length_bytes;
    case T::Tuple1Scalar: return element;
    case T::Tuple1Fixed: return (form.flags & enc::flag::element64) != 0 ? 8 : 4;
    case T::Tuple2: return (form.flags & enc::flag::w) != 0 ? 16 : 8;
    case T::Tuple4: return (form.flags & enc::flag::w) != 0 ? 32 : 16;
    case T::Tuple8: return 32;
    case T::HalfMem: return length_bytes / 2;
    case T::QuarterMem: return length_bytes / 4;
    case T::EighthMem: return length_bytes / 8;
    case T::Mem128: return 16;
    case T::Dup: return length_bytes;
    }
    return 1;
}

} // namespace

bool X86Target::encode_memory(Assembler& as, Encoded& out, unsigned reg_field, const Operand& memory,
                              FixupKind rip_kind, FixupKind disp_kind, bool force_disp32,
                              bool evex, unsigned scale_bytes, unsigned trailing_bytes, unsigned address_bits, bool force_sib) {
    const bool rip = memory.base.cls == RegClass::Rip;
    const bool has_base = memory.base.valid() && !rip;
    const bool has_index = memory.index.valid();
    const bool symbolic = memory.expression.has_value() && !memory.constant.has_value();
    const std::int64_t displacement = memory.constant.value_or(0);
    const auto emit_disp32 = [&](FixupKind kind, std::int64_t bias) {
        if (symbolic) {
            auto expression = *memory.expression;
            if (bias != 0) {
                expression = as.binary(assembler::Operator::Add, expression,
                                       as.constant(bias, memory.location));
            }
            out.fixups.push_back({static_cast<std::uint32_t>(out.bytes.size()), kind, expression});
        }
        for (int byte = 0; byte < 4; ++byte) {
            out.bytes.push_back(static_cast<std::uint8_t>(displacement >> (8 * byte)));
        }
    };
    if (address_bits == 16) {
        int base = has_base ? memory.base.number : -1;
        int index = has_index ? memory.index.number : -1;
        if (index >= 0 && (base < 0 || base > index)) std::swap(base, index);
        const bool absolute = base < 0;
        const int rm = absolute ? 6 : index < 0 ? (base == 3 ? 7 : base == 5 ? 6 :
                                                   base == 6 ? 4 : base == 7 ? 5 : -1)
                        : (base == 3 || base == 5) && (index == 6 || index == 7)
                            ? (base == 5 ? 2 : 0) + (index == 7) : -1;
        if (rm < 0 || memory.scale != 1 || (has_index && !has_base)) {
            as.error(memory.location, "invalid 16-bit addressing combination");
            return false;
        }
        const unsigned mod = absolute ? 0 : symbolic ? 2 : displacement == 0 && rm != 6 ? 0 :
                                           displacement >= -128 && displacement <= 127 ? 1 : 2;
        out.bytes.push_back(modrm(mod, reg_field, static_cast<unsigned>(rm)));
        const unsigned bytes = absolute || mod == 2 ? 2 : mod;
        if (symbolic) out.fixups.push_back({static_cast<std::uint32_t>(out.bytes.size()),
                                            assembler::fixup::data2, *memory.expression});
        for (unsigned i = 0; i < bytes; ++i)
            out.bytes.push_back(static_cast<std::uint8_t>(displacement >> (8 * i)));
        return true;
    }
    if (rip) {
        out.bytes.push_back(modrm(0, reg_field, 5));
        // A RIP-relative field is measured from the end of the instruction,
        // so an immediate that follows biases the stored displacement.
        emit_disp32(rip_kind, -static_cast<std::int64_t>(trailing_bytes));
        return true;
    }
    if (!has_base && !has_index) {
        if (mode_ == 64 || force_sib) {
            out.bytes.push_back(modrm(0, reg_field, 4));
            out.bytes.push_back(modrm(0, 4, 5));
        } else {
            out.bytes.push_back(modrm(0, reg_field, 5));
        }
        emit_disp32(mode_ == 64 ? disp_kind : assembler::fixup::data4, 0);
        return true;
    }
    const unsigned base_num = has_base ? memory.base.number : 5;
    const bool needs_sib = force_sib || has_index || (base_num & 7U) == 4 || !has_base;
    unsigned mode = 0;
    unsigned disp_bytes = 0;
    bool compressed = false;
    const bool is_ebp = (base_num & 7U) == 5;
    if (symbolic && has_base) {
        mode = 2;
        disp_bytes = 4;
    } else if (!has_base) {
        mode = 0;
        disp_bytes = 4;
    } else if (displacement == 0 && !is_ebp && !force_disp32) {
        mode = 0;
    } else if (!force_disp32 && evex && scale_bytes &&
               displacement % static_cast<std::int64_t>(scale_bytes) == 0 &&
               displacement / static_cast<std::int64_t>(scale_bytes) >= -128 &&
               displacement / static_cast<std::int64_t>(scale_bytes) <= 127) {
        mode = 1;
        disp_bytes = 1;
        compressed = true;
    } else if (!force_disp32 && !evex && displacement >= -128 && displacement <= 127) {
        mode = 1;
        disp_bytes = 1;
    } else {
        mode = 2;
        disp_bytes = 4;
    }
    if (needs_sib) {
        out.bytes.push_back(modrm(mode, reg_field, 4));
        const unsigned scale_log = memory.scale == 8 ? 3 : memory.scale == 4 ? 2 : memory.scale == 2 ? 1 : 0;
        const unsigned index_num = has_index ? memory.index.number : 4;
        out.bytes.push_back(modrm(scale_log, index_num & 7U, base_num & 7U));
    } else {
        out.bytes.push_back(modrm(mode, reg_field, base_num & 7U));
    }
    if (disp_bytes == 1) {
        const auto value = compressed ? displacement / static_cast<std::int64_t>(scale_bytes) : displacement;
        out.bytes.push_back(static_cast<std::uint8_t>(value));
    } else if (disp_bytes == 4) {
        emit_disp32(disp_kind, 0);
    }
    return true;
}

namespace {

unsigned reg_number(Register reg) { return reg.number; }

unsigned immediate_bytes(enc::Kind kind, unsigned size) {
    switch (kind) {
    case enc::Kind::I8:
    case enc::Kind::S8:
    case enc::Kind::One: return 1;
    case enc::Kind::I16: return 2;
    case enc::Kind::I32:
    case enc::Kind::S32: return 4;
    case enc::Kind::Target64: return 8;
    case enc::Kind::I64: return size == 16 ? 2 : size == 32 ? 4 : 8;
    default: return 0;
    }
}

// The roles operands play, derived from the form's layout.
struct Roles {
    const Operand* reg{};   // ModRM.reg register (null when a digit)
    const Operand* rm{};    // ModRM.rm (register or memory)
    const Operand* vvvv{};  // VEX/EVEX vvvv register
    const Operand* opcode_reg{};  // Layout::O
    const Operand* imm_reg{};     // Layout::RVMR
    std::vector<const Operand*> immediates;
};

Roles assign_roles(const enc::Form& form, const std::vector<const Operand*>& intel) {
    using L = enc::Layout;
    Roles roles;
    const auto at = [&](unsigned index) { return index < intel.size() ? intel[index] : nullptr; };
    switch (form.layout) {
    case L::None: break;
    // `xchg %acc, %reg` names the register that is not the accumulator.
    case L::O:
        roles.opcode_reg =
            intel.size() == 2 && (form.operands[0] == enc::Kind::Ax ||
                                  form.operands[0] == enc::Kind::Eax ||
                                  form.operands[0] == enc::Kind::Rax)
                ? at(1)
                : at(0);
        break;
    case L::M: roles.rm = at(0); break;
    case L::IM: roles.rm = at(1); break;
    case L::MRV: roles.rm = at(0); roles.reg = at(1); roles.vvvv = at(2); break;
    case L::RM: roles.reg = at(0); roles.rm = at(1); break;
    case L::MR: roles.rm = at(0); roles.reg = at(1); break;
    case L::RVM: roles.reg = at(0); roles.vvvv = at(1); roles.rm = at(2); break;
    case L::RMV: roles.reg = at(0); roles.rm = at(1); roles.vvvv = at(2); break;
    case L::VM: roles.vvvv = at(0); roles.rm = at(1); break;
    case L::VRM: roles.vvvv = at(0); roles.reg = at(1); roles.rm = at(2); break;
    case L::VMR: roles.vvvv = at(0); roles.rm = at(1); roles.reg = at(2); break;
    case L::MVR: roles.rm = at(0); roles.vvvv = at(1); roles.reg = at(2); break;
    case L::RVMR: roles.reg = at(0); roles.vvvv = at(1); roles.rm = at(2); roles.imm_reg = at(3); break;
    case L::A: roles.rm = form.operands[0] == enc::Kind::Moffs ? at(0) : at(1); break;
    case L::D: break;
    }
    for (unsigned index = 0; index < intel.size(); ++index) {
        // The implicit shift count $1 is encoded in the opcode, not emitted.
        if ((intel[index]->type == Operand::Type::Immediate || form.operands[index] == enc::Kind::Target64) &&
            intel[index] != roles.imm_reg &&
            form.operands[index] != enc::Kind::One && form.operands[index] != enc::Kind::Three) {
            roles.immediates.push_back(intel[index]);
        }
    }
    return roles;
}

} // namespace

void X86Target::encode(Assembler& as, Instruction& instruction, const enc::Form& form,
                       const std::vector<const Operand*>& intel) {
    using L = enc::Layout;
    namespace fl = enc::flag;
    if (form.layout == L::D) {
        emit_branch(as, instruction, form, *intel[0]);
        return;
    }
    Roles roles = assign_roles(form, intel);
    const unsigned size = form.size;
    const bool w = (form.flags & fl::w) != 0;
    const bool operand16 = (form.flags & fl::operand16) != 0;
    const bool evex = form.space == enc::Space::Evex;
    const bool vex = form.space == enc::Space::Vex;

    // Operand encodings.
    const auto number = [&](const Operand* operand) -> unsigned {
        if (!operand) return 0;
        if (operand->type == Operand::Type::Register) return reg_number(operand->reg);
        return 0;
    };
    unsigned reg = roles.reg ? number(roles.reg) : (form.digit >= 0 && (form.flags & fl::fixed_modrm) == 0
                                                        ? static_cast<unsigned>(form.digit)
                                                        : 0);
    const Operand* rm_operand = roles.rm;
    unsigned rm_reg = 0;
    bool rm_is_memory = false;
    const Operand* memory = nullptr;
    if (rm_operand) {
        if (rm_operand->type == Operand::Type::Register) {
            rm_reg = reg_number(rm_operand->reg);
        } else {
            rm_is_memory = true;
            memory = rm_operand;
        }
    }
    for (unsigned i = 0; i < intel.size(); ++i) {
        const auto kind = form.operands[i];
        if (kind == enc::Kind::SourceIndex || kind == enc::Kind::DestIndex) {
            const auto bits = register_size(intel[i]->base);
            if (instruction.address_bits && instruction.address_bits != bits) {
                as.error(intel[i]->location, "string operands must have the same address size");
                return;
            }
            instruction.address_bits = bits;
            if (kind == enc::Kind::SourceIndex && intel[i]->segment.valid()) instruction.segment = intel[i]->segment;
        }
    }
    if (roles.opcode_reg) rm_reg = number(roles.opcode_reg);
    unsigned vvvv = roles.vvvv ? number(roles.vvvv) : 0;
    unsigned index_reg = (memory && memory->index.valid()) ? memory->index.number : 0;
    unsigned base_reg = (memory && memory->base.valid() && memory->base.cls != RegClass::Rip)
                            ? memory->base.number
                            : 0;

    const std::uint8_t opcode = form.opcode;
    // A commutable VEX op on the 0F map whose rm register is extended but
    // vvvv is not swaps the two, so a two-byte VEX prefix fits.
    if (vex && (form.flags & fl::commute) != 0 && form.map == enc::Map::M0F && !w &&
        form.layout == L::RVM && !rm_is_memory && roles.vvvv && rm_reg >= 8 && vvvv < 8 &&
        !instruction.force_vex3) {
        std::swap(rm_reg, vvvv);
    }

    // REX bits (also VEX/EVEX R/X/B).
    const unsigned base_or_rm = rm_is_memory ? base_reg : rm_reg;
    const unsigned rex_r = (reg >> 3U) & 1U;
    const unsigned rex_x = (index_reg >> 3U) & 1U;
    const unsigned rex_b = (base_or_rm >> 3U) & 1U;
    const unsigned r4 = (reg >> 4U) & 1U;
    const unsigned x4 = (index_reg >> 4U) & 1U;
    const unsigned b4 = (base_or_rm >> 4U) & 1U;
    const bool rex2 = !vex && !evex &&
        (instruction.force_rex2 || form.apx == enc::Apx::Rex2 || r4 || x4 || b4);

    auto& out = encoded_;
    out.bytes.clear();
    out.fixups.clear();
    // Prefixes from the statement.
    if (instruction.rep) out.bytes.push_back(0xf3);
    if (instruction.repne) out.bytes.push_back(0xf2);
    if (instruction.notrack) out.bytes.push_back(0x3e);
    const auto segment = memory && memory->segment.valid() ? memory->segment : instruction.segment;
    const auto emit_segment = [&] {
        if (!segment.valid()) return;
        out.bytes.push_back(segment_prefix[segment.number]);
    };
    if (memory) emit_segment();
    unsigned address_bits = instruction.address_bits ? instruction.address_bits : mode_;
    if (memory) {
        const auto base_or_index = memory->base.valid() ? memory->base : memory->index;
        if (const auto bits = register_size(base_or_index)) {
            if (instruction.address_bits && instruction.address_bits != bits) {
                as.error(memory->location, "address-size prefix conflicts with address registers");
                return;
            }
            address_bits = bits;
        }
    }
    if (address_bits != mode_) out.bytes.push_back(0x67);
    if (!memory) emit_segment();

    const auto map_prefix = [&](enc::Prefix prefix) -> std::optional<std::uint8_t> {
        switch (prefix) {
        case enc::Prefix::P66: return 0x66;
        case enc::Prefix::PF3: return 0xf3;
        case enc::Prefix::PF2: return 0xf2;
        default: return std::nullopt;
        }
    };
    const auto map_pp = [&](enc::Prefix prefix) -> unsigned {
        switch (prefix) {
        case enc::Prefix::P66: return 1;
        case enc::Prefix::PF3: return 2;
        case enc::Prefix::PF2: return 3;
        default: return 0;
        }
    };

    if (!vex && !evex) {
        if ((operand16 && mode_ != 16) || ((form.flags & fl::operand32) && mode_ == 16) ||
            instruction.operand_bits) out.bytes.push_back(0x66);
        if (instruction.lock) out.bytes.push_back(0xf0);
        if (const auto prefix = map_prefix(form.prefix)) out.bytes.push_back(*prefix);
        // REX.
        const bool needs_rex_8bit = [&]() {
            for (const auto* operand : intel) {
                if (operand->type == Operand::Type::Register && operand->reg.cls == RegClass::Gpr8 &&
                    operand->reg.number >= 4) {
                    return true;
                }
            }
            return false;
        }();
        const bool has_high8 = std::any_of(intel.begin(), intel.end(), [](const Operand* operand) {
            return operand->type == Operand::Type::Register && operand->reg.cls == RegClass::Gpr8High;
        });
        const unsigned rex = (w || instruction.rex64 ? 8U : 0U) | (rex_r << 2U) | (rex_x << 1U) | rex_b;
        if (rex2 || rex != 0 || needs_rex_8bit || instruction.rex64) {
            if (mode_ != 64) {
                as.error(instruction.location, "REX prefix requires 64-bit mode");
                return;
            }
            if (has_high8) {
                as.error(instruction.location, "cannot use a high 8-bit register with a REX prefix");
                return;
            }
            if (rex2) {
                const unsigned map = form.map == enc::Map::M0F ? 0x80U : 0;
                out.bytes.push_back(0xd5);
                out.bytes.push_back(static_cast<std::uint8_t>(map | (r4 << 6U) | (x4 << 5U) |
                                                              (b4 << 4U) | rex));
            } else {
                out.bytes.push_back(static_cast<std::uint8_t>(0x40 | rex));
            }
        }
        // Opcode map escape.
        if (!rex2 && form.map != enc::Map::One) {
            out.bytes.push_back(0x0f);
        }
        if (form.map == enc::Map::M0F38) out.bytes.push_back(0x38);
        if (form.map == enc::Map::M0F3A) out.bytes.push_back(0x3a);
        out.bytes.push_back(static_cast<std::uint8_t>(opcode + (roles.opcode_reg ? (rm_reg & 7U) : 0U)));
        if (form.flags & fl::fixed_modrm) {
            // An x87 stack register (Kind::St) adds its index to the ModRM byte.
            unsigned st_extra = 0;
            for (unsigned index = 0; index < intel.size(); ++index) {
                if (form.operands[index] == enc::Kind::St) st_extra = intel[index]->reg.number;
            }
            out.bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned>(form.digit) + st_extra));
        }
    } else {
        const unsigned pp = map_pp(form.prefix);
        const unsigned mm = static_cast<unsigned>(form.map);
        const unsigned length = (form.flags & fl::l512) != 0 ? 2U : (form.flags & fl::l256) != 0 ? 1U : 0U;
        if (vex) {
            const bool two_byte = mm == 1 && !w && !rex_x && !rex_b && !instruction.force_vex3;
            if (two_byte) {
                out.bytes.push_back(0xc5);
                out.bytes.push_back(static_cast<std::uint8_t>(((rex_r ? 0U : 1U) << 7U) |
                                                              ((~vvvv & 0xfU) << 3U) | (length << 2U) | pp));
            } else {
                out.bytes.push_back(0xc4);
                out.bytes.push_back(static_cast<std::uint8_t>(((rex_r ? 0U : 1U) << 7U) |
                                                              ((rex_x ? 0U : 1U) << 6U) |
                                                              ((rex_b ? 0U : 1U) << 5U) | mm));
                out.bytes.push_back(static_cast<std::uint8_t>(((w ? 1U : 0U) << 7U) | ((~vvvv & 0xfU) << 3U) |
                                                              (length << 2U) | pp));
            }
        } else {
            // EVEX. The register fields split across P1 (bits 3 and 4) and,
            // for vvvv, P2 and P3 (bit 4).
            const bool broadcast = memory && memory->broadcast != 0;
            const bool vsib_index = memory && (memory->index.cls == RegClass::Xmm ||
                                    memory->index.cls == RegClass::Ymm || memory->index.cls == RegClass::Zmm);
            // With EVEX.b on a register form, LL carries rounding control.
            // SAE without an explicit rounding direction has LL=0.
            const unsigned ll = instruction.rounding < 0 ? length : instruction.rounding == rounding_sae_only
                                    ? 0U : static_cast<unsigned>(instruction.rounding);
            const unsigned mask = intel.empty() ? 0 : intel[0]->mask;
            const unsigned zeroing = (!intel.empty() && intel[0]->zeroing) ? 1U : 0U;
            const unsigned b_bit = broadcast || instruction.rounding >= 0 ? 1U : 0U;
            const bool rm_gpr = rm_operand && register_size(rm_operand->reg) != 0;
            const unsigned b4_field = rm_is_memory || rm_gpr ? b4 : 0;
            const unsigned x3_field = rm_is_memory ? rex_x : rm_gpr ? 0 : b4;
            const unsigned u = rm_is_memory && !vsib_index ? 1U ^ x4 : 1U;
            // In VSIB addressing V' extends the vector index, even when
            // its low SIB bits are 4 (an ordinary vector register).
            const unsigned v_b4 = ((vsib_index ? index_reg : vvvv) >> 4U) & 1U;
            unsigned payload_v = ~vvvv & 0xfU;
            unsigned payload_control = (zeroing << 7U) | (ll << 5U) | (b_bit << 4U) |
                                       ((v_b4 ^ 1U) << 3U) | mask;
            if (form.apx == enc::Apx::Conditional) {
                payload_v = instruction.default_flags;
                payload_control = form.condition;
            } else if (form.apx != enc::Apx::None) {
                const bool nd = form.apx == enc::Apx::Ndd || form.apx == enc::Apx::Push2 ||
                                form.apx == enc::Apx::Pop2 || form.apx == enc::Apx::ZeroUpper;
                payload_control = (unsigned(nd) << 4U) | ((v_b4 ^ 1U) << 3U) |
                                  (unsigned(instruction.no_flags || form.fixed_nf) << 2U);
            }
            out.bytes.push_back(0x62);
            out.bytes.push_back(static_cast<std::uint8_t>(((rex_r ^ 1U) << 7U) |
                ((x3_field ^ 1U) << 6U) | ((rex_b ^ 1U) << 5U) | ((r4 ^ 1U) << 4U) |
                (b4_field << 3U) | mm));
            out.bytes.push_back(static_cast<std::uint8_t>((unsigned(w) << 7U) | (payload_v << 3U) |
                                                          (u << 2U) | pp));
            out.bytes.push_back(static_cast<std::uint8_t>(payload_control));
        }
        if (form.map == enc::Map::One) out.bytes.push_back(0x0f);  // only for XOP-like, unused here
        out.bytes.push_back(opcode);
    }

    // Trailing immediate bytes, for the RIP displacement bias.
    unsigned trailing = 0;
    for (const auto* immediate : roles.immediates) {
        trailing += immediate_bytes(form.operands[static_cast<std::size_t>(
            std::find(intel.begin(), intel.end(), immediate) - intel.begin())], size);
    }
    if (roles.imm_reg) trailing += 1;

    // ModRM / SIB / displacement.
    if (form.layout == L::A) {
        const unsigned bytes = address_bits / 8;
        if (!memory->constant && memory->expression) {
            const auto kind = bytes == 2 ? assembler::fixup::data2 : bytes == 4 ? assembler::fixup::data4 :
                                                                                  assembler::fixup::data8;
            out.fixups.push_back({static_cast<std::uint32_t>(out.bytes.size()), kind, *memory->expression});
        }
        for (unsigned i = 0; i < bytes; ++i)
            out.bytes.push_back(static_cast<std::uint8_t>(memory->constant.value_or(0) >> (8 * i)));
    } else if (form.layout != L::None && form.layout != L::O) {
        if (rm_is_memory) {
            FixupKind rip_kind{fixup_riprel4};
            if (memory->expression) {
                const auto& expression = as.expression(*memory->expression);
                const auto value = expression.kind == assembler::Expression::Kind::Binary
                    ? as.evaluate(*memory->expression, false) : std::nullopt;
                const auto specifier = value ? value->specifier : expression.specifier;
                const bool got = specifier == spec_gotpcrel && (!value || !value->constant);
                const bool legacy = form.space == enc::Space::Legacy && form.map == enc::Map::One;
                const bool promoted = form.map == enc::Map::M4 &&
                    (form.apx == enc::Apx::Promoted || form.apx == enc::Apx::Ndd);
                const bool integer = legacy || promoted;
                const bool mov_load = legacy && opcode == 0x8b;
                const bool add_load = integer && (opcode == 0x03 ||
                    (opcode == 0x01 && form.layout == L::VMR));
                const bool tls_offset = specifier == spec_gottpoff;
                const bool tls_descriptor = specifier == spec_tlsdesc;
                if (model_.format == Format::Elf &&
                    ((tls_offset && !(w && (mov_load || add_load))) ||
                     (tls_descriptor && !(w && legacy && opcode == 0x8d)))) {
                    as.error(memory->location, tls_offset
                        ? "@GOTTPOFF needs a 64-bit MOV or ADD register destination"
                        : "@TLSDESC needs a 64-bit LEA register destination");
                    return;
                }
                const bool wide = w || instruction.rex64 || (form.prefix != enc::Prefix::P66 &&
                    !operand16 && instruction.operand_bits != 16 && (mode_ != 16 || (form.flags & fl::operand32)));
                const bool alu_load = integer && opcode < 0x40 && (opcode & 7U) == 3;
                const bool indirect_branch = legacy && opcode == 0xff && (form.digit == 2 || form.digit == 4);
                const bool got_relaxable = got &&
                    ((wide && (mov_load || alu_load || (integer && opcode == 0x85))) || indirect_branch);
                if (model_.format == Format::Elf && (rex2 || evex) &&
                    (got_relaxable || tls_offset || tls_descriptor)) {
                    rip_kind = FixupKind{rex2 ? fixup_riprel4_code4 : fixup_riprel4_code6};
                } else if (got && mov_load && w) {
                    rip_kind = FixupKind{fixup_riprel4_movq_load};
                } else if (got_relaxable) {
                    rip_kind = FixupKind{w || rex_r || instruction.rex64 ? fixup_riprel4_relax_rex
                                                                        : fixup_riprel4_relax};
                }
            }
            const unsigned vector_length = (form.flags & fl::l512) != 0 ? 2U
                                           : (form.flags & fl::l256) != 0 ? 1U : 0U;
            const unsigned scale = evex ? compressed_scale(form, *memory, 16U << vector_length) : 0U;
            const auto disp_kind = address_bits == 32 ? assembler::fixup::data4 : FixupKind{fixup_signed4};
            if (!encode_memory(as, out, reg, *memory, rip_kind, disp_kind,
                          instruction.force_disp32, evex, scale, trailing, address_bits,
                          std::ranges::find(form.operands, enc::Kind::SibMem) != form.operands.end())) return;
        } else {
            out.bytes.push_back(modrm(3, reg, rm_reg));
        }
    }

    // Immediates.
    for (const auto* immediate : roles.immediates) {
        const auto kind = form.operands[static_cast<std::size_t>(
            std::find(intel.begin(), intel.end(), immediate) - intel.begin())];
        const unsigned bytes = immediate_bytes(kind, size);
        const bool is_signed = kind == enc::Kind::S8 || kind == enc::Kind::S32;
        FixupKind fixup = bytes == 1 ? FixupKind{assembler::fixup::data1}
                          : bytes == 2 ? FixupKind{assembler::fixup::data2}
                          : bytes == 8 ? FixupKind{assembler::fixup::data8}
                          : is_signed ? FixupKind{fixup_signed4} : assembler::fixup::data4;
        if (immediate->constant) {
            for (unsigned byte = 0; byte < bytes; ++byte) {
                out.bytes.push_back(static_cast<std::uint8_t>(*immediate->constant >> (8 * byte)));
            }
        } else if (immediate->expression) {
            out.fixups.push_back({static_cast<std::uint32_t>(out.bytes.size()), fixup, *immediate->expression});
            for (unsigned byte = 0; byte < bytes; ++byte) out.bytes.push_back(0);
        }

    }
    if (roles.imm_reg) {
        out.bytes.push_back(static_cast<std::uint8_t>((number(roles.imm_reg) & 0xfU) << 4U));
    }
    if (out.bytes.size() > 15) {
        as.error(instruction.location, "x86 instruction exceeds 15 bytes");
        return;
    }
    emit(as, out, instruction.location);
}

void X86Target::emit(Assembler& as, const Encoded& encoded, SourceLocation location) {
    as.begin_instruction();
    // Emit bytes, placing each fixup before the bytes it covers.
    std::size_t next = 0;
    for (const auto& fixup : encoded.fixups) {
        if (fixup.offset > next) {
            as.emit_bytes(std::span(encoded.bytes.data() + next, fixup.offset - next));
            next = fixup.offset;
        }
        as.add_fixup(fixup.kind, fixup.expression, location);
    }
    if (next < encoded.bytes.size()) {
        as.emit_bytes(std::span(encoded.bytes.data() + next, encoded.bytes.size() - next));
    }
}

void X86Target::emit_branch(Assembler& as, const Instruction& instruction, const enc::Form& form,
                            const Operand& target) {
    namespace fl = enc::flag;
    if (!target.expression) {
        as.error(instruction.location, "a branch needs a target");
        return;
    }
    as.begin_instruction();
    const bool relaxable = form.near_opcode != 0;
    const auto width = instruction.operand_bits ? instruction.operand_bits : relaxable ? mode_ : form.size;
    const bool short_only = !relaxable && form.operands[0] == enc::Kind::Rel8;
    if (instruction.rep) as.emit_integer(0xf3, 1);
    if (instruction.repne) as.emit_integer(0xf2, 1);
    if (instruction.segment.valid()) as.emit_integer(segment_prefix[instruction.segment.number], 1);
    if ((form.flags & fl::address_count) ? form.size != mode_ : short_only && instruction.address_bits)
        as.emit_integer(0x67, 1);
    if (!short_only && (width == 16) != (mode_ == 16)) as.emit_integer(0x66, 1);
    if (instruction.rex64) as.emit_integer(0x48, 1);
    const unsigned near_bytes = width == 16 ? 2 : 4;
    const auto near_kind = FixupKind{width == 16 ? fixup_branch2 : mode_ == 64 ? fixup_branch4 : fixup_pcrel4};
    if (relaxable) {
        std::vector<std::uint8_t> near;
        if (form.near_opcode > 0xff) near.push_back(0x0f);
        near.push_back(static_cast<std::uint8_t>(form.near_opcode));
        const auto field = static_cast<std::uint32_t>(near.size());
        near.insert(near.end(), near_bytes, 0);
        as.emit_relaxable({form.opcode, 0}, 1, FixupKind{fixup_pcrel1}, std::move(near),
                          field, near_kind, *target.expression, instruction.location);
        return;
    }
    as.emit_integer(form.opcode, 1);
    as.add_fixup(short_only ? FixupKind{fixup_pcrel1} : near_kind, *target.expression, instruction.location);
    as.emit_integer(0, short_only ? 1 : near_bytes);
}

void X86Target::instruction(Assembler& as, Statement& statement) {
    operands_.clear();
    Instruction instruction(operands_);
    instruction.location = statement.location;
    auto mnemonic = lower(statement.name);
    auto& cursor = statement.operands;
    if (!lookups_ && as.options().compiler_output) lookups_ = std::make_unique<AssemblyLookups>();
    auto key = lookups_ && !intel_syntax_ && mode_ == 64 ? spelling(mnemonic) : 0;
    auto* ordinary = key ? &lookups_->ordinary[AssemblyLookups::index(key, 8)] : nullptr;
    const bool known = ordinary && *ordinary == key;
    // Prefix mnemonics that can stand alone or precede an instruction.
    while (!known) {
        bool prefix = true;
        if (mnemonic == "lock") instruction.lock = true;
        else if (mnemonic == "rep" || mnemonic == "repe" || mnemonic == "repz") instruction.rep = true;
        else if (mnemonic == "repne" || mnemonic == "repnz") instruction.repne = true;
        else if (mnemonic == "data16" || mnemonic == "data32") instruction.operand_bits = mnemonic == "data16" ? 16 : 32;
        else if (mnemonic == "notrack") instruction.notrack = true;
        else if (mnemonic == "rex.w" || mnemonic == "rex64") instruction.rex64 = true;
        else if (mnemonic == "addr32") instruction.address_bits = 32;
        else if (mnemonic == "addr16") instruction.address_bits = 16;
        else if (auto reg = parse_register_name(mnemonic); reg && reg->cls == RegClass::Segment)
            instruction.segment = *reg;
        else if (mnemonic == "{vex3}" || mnemonic == "{vex}") instruction.force_vex3 = true;
        else if (mnemonic == "{load}" || mnemonic == "{store}") {
            if (instruction.direction != Direction::Default) {
                as.error(instruction.location, "repeated encoding direction");
                return;
            }
            instruction.direction = mnemonic == "{store}" ? Direction::Store : Direction::Load;
        } else if (mnemonic == "{evex}") instruction.force_evex = true;
        else if (mnemonic == "{rex2}") instruction.force_rex2 = true;
        else if (mnemonic == "{nf}") instruction.no_flags = true;
        else if (mnemonic == "{disp32}") instruction.force_disp32 = true;
        else prefix = false;
        if (!prefix) break;
        key = 0;
        if ((instruction.operand_bits == 16 && mode_ == 16) || (instruction.operand_bits == 32 && mode_ != 16) ||
            instruction.address_bits == mode_) {
            as.error(instruction.location, "redundant size prefix for the current instruction mode");
            return;
        }
        if (instruction.address_bits == 16 && mode_ == 64) {
            as.error(instruction.location, "16-bit addressing is unavailable in 64-bit mode");
            return;
        }
        if (instruction.rex64 && mode_ != 64) {
            as.error(instruction.location, "REX prefix requires 64-bit mode");
            return;
        }
        cursor.skip_space();
        if (cursor.at_end()) {
            // A standalone prefix: emit the lone byte (lock/rep/data16).
            Encoded out;
            if (instruction.lock) out.bytes.push_back(0xf0);
            if (instruction.rep) out.bytes.push_back(0xf3);
            if (instruction.repne) out.bytes.push_back(0xf2);
            if (instruction.operand_bits) out.bytes.push_back(0x66);
            if (instruction.segment.valid()) out.bytes.push_back(segment_prefix[instruction.segment.number]);
            if (instruction.notrack) out.bytes.push_back(0x3e);
            if (instruction.address_bits) out.bytes.push_back(0x67);
            if (instruction.rex64) out.bytes.push_back(0x48);
            if (instruction.direction != Direction::Default) {
                as.error(instruction.location, "expected an instruction after the direction prefix");
                return;
            }
            if (instruction.force_rex2 || instruction.no_flags) {
                as.error(instruction.location, "expected an instruction after the APX prefix");
                return;
            }
            if (!out.bytes.empty()) emit(as, out, instruction.location);
            return;
        }
        if (const auto decorator = cursor.braced_word()) {
            mnemonic = "{" + lower(*decorator) + "}";
            continue;
        }
        const auto next = cursor.identifier();
        if (!next) {
            as.error(cursor.location(), "expected an instruction after the prefix");
            return;
        }
        mnemonic = lower(*next);
    }
    // Waiting x87 forms are fwait (0x9b) followed by the no-wait form.
    if (!known) {
        for (const auto& [waiting, bare] : wait_forms) {
            if (mnemonic != waiting) continue;
            Encoded prefix;
            prefix.bytes.push_back(0x9b);
            emit(as, prefix, instruction.location);
            mnemonic = std::string(bare);
            key = 0;
            break;
        }
    }
    if (key) *ordinary = key;
    instruction.mnemonic = mnemonic;
    if (intel_syntax_ && mnemonic.starts_with('j')) {
        auto probe = cursor;
        if (consume_word(probe, "short") && !probe.at_end()) cursor = probe;
    }
    if (intel_syntax_ && (mnemonic == "jmp" || mnemonic == "call") && consume_word(cursor, "far")) {
        consume_word(cursor, "ptr");
        instruction.mnemonic.insert(0, "l");
    }
    if (!parse_operands(as, cursor, instruction)) return;
    const bool far_immediate = intel_syntax_ && instruction.operands.size() == 2 &&
                               (instruction.mnemonic == "ljmp" || instruction.mnemonic == "lcall");
    if (far_immediate) {
        for (auto& operand : instruction.operands)
            if (operand.type == Operand::Type::Target) operand.type = Operand::Type::Immediate;
    }
    // Alias expansion operates on source-first operands.
    if ((intel_syntax_ && !far_immediate) || mnemonic.starts_with("enter") || mnemonic.starts_with("bound")) {
        std::reverse(instruction.operands.begin(), instruction.operands.end());
    }
    if (intel_syntax_) {
        for (const auto& [from, to] : intel_aliases)
            if (mnemonic == from) instruction.mnemonic = to;
        if (mnemonic == "retf") instruction.mnemonic += mode_ == 16 ? "w" : "l";
    }
    if (mnemonic == "iret" || mnemonic == "lret") instruction.mnemonic += mode_ == 16 ? "w" : "l";
    for (const auto& operand : instruction.operands) {
        if (mode_ != 64 && operand.type == Operand::Type::Register &&
            (operand.reg.cls == RegClass::Gpr64 || operand.reg.number >= 8 ||
             (operand.reg.cls == RegClass::Gpr8 && operand.reg.number >= 4))) {
            as.error(operand.location, "register requires 64-bit mode");
            return;
        }
    }
    AssemblyLookups::Selection selection{key};
    auto* entry = key ? lookups_->lookup(instruction, selection) : nullptr;
    auto& intel = intel_;
    intel.clear();
    const enc::Form* form;
    if (entry && entry->key == selection) {
        form = entry->form;
        for (auto operand = instruction.operands.rbegin(); operand != instruction.operands.rend(); ++operand)
            intel.push_back(&*operand);
    } else {
        rewrite_aliases(as, instruction);
        form = match(as, instruction, intel);
        if (!form) return;
        // Aliases that insert or duplicate operands must run on every use.
        if (entry && instruction.mnemonic == mnemonic && instruction.operands.size() == selection.count)
            *entry = {selection, form};
    }
    if (instruction.lock && (!(form->flags & enc::flag::lock_ok) ||
        std::none_of(intel.begin(), intel.end(), [](const Operand* operand) {
            return operand->memory() || operand->type == Operand::Type::Target;
        }))) {
        as.error(instruction.location, "lock requires an instruction that modifies memory");
        return;
    }
    if ((form->flags & enc::flag::distinct_vsib) && intel[0]->reg.number == intel[1]->index.number)
        as.warning(instruction.location, "index and destination registers should be distinct");
    encode(as, instruction, *form, intel);
}

bool X86Target::apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t value,
                            std::span<std::uint8_t> bytes, bool relocated) const {
    const auto size = bytes.size();
    const bool pc_relative = fixup.kind == FixupKind{fixup_pcrel1} || fixup.kind == FixupKind{fixup_pcrel4} ||
                             fixup.kind == FixupKind{fixup_branch2} || fixup.kind == FixupKind{fixup_branch4} || riprel(fixup.kind.value);
    auto field = value;
    if (!relocated && pc_relative) {
        // The field is measured from the end of the instruction.
        field -= static_cast<std::int64_t>(size);
        if (fixup.kind == FixupKind{fixup_pcrel1} && (field < -128 || field > 127)) {
            as.error(fixup.location, "branch target is out of range for a short jump");
            return false;
        }
    }
    for (std::size_t byte = 0; byte < size; ++byte) {
        bytes[byte] = static_cast<std::uint8_t>(field >> (8 * byte));
    }
    return true;
}

namespace {

// COFF AMD64 relocation numbers.
enum : std::uint32_t {
    coff_addr64 = 1, coff_addr32 = 2, coff_addr32nb = 3, coff_rel32 = 4, coff_section = 10,
    coff_secrel = 11,
};

} // namespace

std::optional<assembler::RelocationChoice> X86Target::relocation(
    Assembler& as, const assembler::Fixup& fixup, const assembler::Value& value,
    const assembler::Symbol& symbol, const assembler::Section*) const {
    using assembler::fixup::data1;
    using assembler::fixup::data2;
    using assembler::fixup::data4;
    using assembler::fixup::data8;
    using assembler::fixup::data4_pc;
    using assembler::fixup::data8_pc;
    using assembler::fixup::section_offset4;
    using assembler::fixup::section_index2;
    using assembler::fixup::image_offset4;
    const auto kind = fixup.kind.value;
    const auto specifier = value.specifier;
    auto choice = [](std::uint32_t type, std::int64_t bias = 0, bool keep = false) {
        return assembler::RelocationChoice{type, keep, bias};
    };
    if (model_.format == Format::Coff) {
        switch (kind) {
        case data8.value: return choice(coff_addr64);
        case data4.value:
        case fixup_signed4:
            if (specifier == spec_secrel32) return choice(coff_secrel);
            if (specifier == spec_imgrel) return choice(coff_addr32nb);
            return choice(coff_addr32);
        case data4_pc.value:
        case fixup_pcrel4:
        case fixup_branch4:
        case fixup_riprel4:
        case fixup_riprel4_relax:
        case fixup_riprel4_relax_rex:
        case fixup_riprel4_movq_load: return choice(coff_rel32);
        case section_offset4.value: return choice(coff_secrel);
        case section_index2.value: return choice(coff_section);
        case image_offset4.value: return choice(coff_addr32nb);
        default:
            as.error(fixup.location, "unsupported COFF relocation");
            return std::nullopt;
        }
    }
    // ELF. A TLS relocation marks its symbol STT_TLS, as LLVM MC does.
    if (value.add && (specifier == spec_tpoff || specifier == spec_dtpoff ||
                      specifier == spec_gottpoff || specifier == spec_tlsgd ||
                      specifier == spec_tlsld || specifier == spec_tlsdesc)) {
        as.symbol(*value.add).type = elf::stt_tls;
    }
    const bool is_got_base = symbol.name == "_GLOBAL_OFFSET_TABLE_";
    if (is_got_base && specifier == spec_none) {
        switch (kind) {
        case data8_pc.value: return choice(r_x86_64_gotpc64, 0, true);
        case data4_pc.value: return choice(r_x86_64_gotpc32, 0, true);
        case fixup_pcrel4:
        case fixup_riprel4:
        case fixup_riprel4_relax:
        case fixup_riprel4_relax_rex:
        case fixup_riprel4_movq_load: return choice(r_x86_64_gotpc32, -4, true);
        default: break;
        }
    }
    switch (kind) {
    case data1.value: return choice(r_x86_64_8);
    case data2.value: return choice(r_x86_64_16);
    case assembler::fixup::data2_pc.value: return choice(r_x86_64_pc16);
    case data8.value:
        switch (specifier) {
        case spec_none: return choice(r_x86_64_64);
        case spec_got: return choice(r_x86_64_got64);
        case spec_gotoff: return choice(r_x86_64_gotoff64);
        case spec_gotpcrel: return choice(r_x86_64_gotpcrel64, 0, true);
        case spec_pltoff: return choice(r_x86_64_pltoff64);
        case spec_size: return choice(r_x86_64_size64, value.constant);
        case spec_tpoff: return choice(r_x86_64_tpoff64);
        case spec_dtpoff: return choice(r_x86_64_dtpoff64);
        default: break;
        }
        break;
    case data8_pc.value: return choice(r_x86_64_pc64);
    case data4.value:
        switch (specifier) {
        case spec_none: return choice(r_x86_64_32);
        case spec_got: return choice(r_x86_64_got32, 0, true);
        case spec_gotoff: return choice(r_x86_64_gotoff64);  // 32-bit gotoff unsupported in x86-64
        case spec_size: return choice(r_x86_64_size32, value.constant);
        case spec_tpoff: return choice(r_x86_64_tpoff32, 0, true);
        case spec_dtpoff: return choice(r_x86_64_dtpoff32, 0, true);
        default: break;
        }
        break;
    case fixup_signed4:
        switch (specifier) {
        case spec_none: return choice(r_x86_64_32s);
        case spec_tpoff: return choice(r_x86_64_tpoff32, 0, true);
        case spec_dtpoff: return choice(r_x86_64_dtpoff32, 0, true);
        case spec_size: return choice(r_x86_64_size32, value.constant, true);
        case spec_got: return choice(r_x86_64_got32, 0, true);
        default: break;
        }
        break;
    case data4_pc.value: return choice(r_x86_64_pc32);
    case fixup_pcrel4: return choice(specifier == spec_plt ? r_x86_64_plt32 : r_x86_64_pc32, -4);
    case fixup_pcrel1: return choice(r_x86_64_pc8, -1);
    case fixup_branch2:
        if (specifier == spec_none) return choice(r_x86_64_pc16, -2);
        break;
    case fixup_branch4:
        if (specifier == spec_plt) return choice(r_x86_64_plt32, value.constant - 4);
        return choice(r_x86_64_plt32, -4);
    case fixup_riprel4:
    case fixup_riprel4_relax:
    case fixup_riprel4_relax_rex:
    case fixup_riprel4_code4:
    case fixup_riprel4_code6:
    case fixup_riprel4_movq_load:
        switch (specifier) {
        case spec_none: return choice(r_x86_64_pc32, -4);
        case spec_plt: return choice(r_x86_64_plt32, -4);
        case spec_gotpcrel:
            if (kind == fixup_riprel4_code4) return choice(r_x86_64_code4_gotpcrelx, -4, true);
            if (kind == fixup_riprel4_code6) return choice(r_x86_64_code6_gotpcrelx, -4, true);
            return choice(kind == fixup_riprel4_relax ? r_x86_64_gotpcrelx
                          : kind == fixup_riprel4_relax_rex || kind == fixup_riprel4_movq_load
                              ? r_x86_64_rex_gotpcrelx
                              : r_x86_64_gotpcrel,
                          -4, true);
        case spec_gotpcrel_norelax: return choice(r_x86_64_gotpcrel, -4, true);
        case spec_gottpoff:
            return choice(kind == fixup_riprel4_code4 ? r_x86_64_code4_gottpoff :
                          kind == fixup_riprel4_code6 ? r_x86_64_code6_gottpoff : r_x86_64_gottpoff, -4, true);
        case spec_tlsgd: return choice(r_x86_64_tlsgd, -4, true);
        case spec_tlsld: return choice(r_x86_64_tlsld, -4, true);
        case spec_tlsdesc:
            return choice(kind == fixup_riprel4_code4 ? r_x86_64_code4_tlsdesc :
                          kind == fixup_riprel4_code6 ? r_x86_64_code6_tlsdesc : r_x86_64_gotpc32_tlsdesc, -4, true);
        default: break;
        }
        break;
    case section_offset4.value: return choice(r_x86_64_32);
    default: break;
    }
    as.error(fixup.location, "unsupported relocation for this operand");
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// COFF SEH unwind directives.

UnwindFrame* X86Target::current_frame(Assembler& as, SourceLocation location) {
    if (!open_frame_) {
        as.error(location, "this directive must appear inside a .seh_proc/.seh_endproc pair");
        return nullptr;
    }
    return &frames_[*open_frame_];
}

bool X86Target::seh_directive(Assembler& as, std::string_view name, Statement& statement) {
    auto& cursor = statement.operands;
    const auto seh_register = [&]() -> std::optional<unsigned> {
        const auto reg = parse_register(as, cursor);
        if (!reg) return std::nullopt;
        if (reg->cls == RegClass::Gpr64) {
            static constexpr std::array<unsigned, 16> seh{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
            return seh[reg->number];
        }
        if (reg->cls == RegClass::Xmm) return reg->number;
        as.error(statement.location, "expected a general or XMM register");
        return std::nullopt;
    };
    if (name == ".seh_proc") {
        if (open_frame_) {
            as.error(statement.location, ".seh_proc before the previous .seh_endproc");
            return true;
        }
        const auto symbol_name = cursor.symbol_name();
        if (!symbol_name) {
            as.error(cursor.location(), "expected a function symbol");
            return true;
        }
        UnwindFrame frame;
        frame.function = as.symbol(*symbol_name, statement.location);
        frame.begin = as.temporary_label();
        frame.text = as.current_section();
        frame.location = statement.location;
        open_frame_ = frames_.size();
        frames_.push_back(std::move(frame));
        return true;
    }
    auto* frame = current_frame(as, statement.location);
    if (!frame) return true;
    const auto code_label = [&]() { return as.temporary_label(); };
    if (name == ".seh_endproc") {
        frame->end = as.temporary_label();
        emit_unwind_info(as, *frame);
        open_frame_.reset();
        return true;
    }
    if (name == ".seh_endprologue") {
        frame->prolog_end = code_label();
        return true;
    }
    if (name == ".seh_pushreg") {
        const auto reg = seh_register();
        if (!reg) return true;
        frame->codes.push_back({uop_push_nonvol, static_cast<std::uint8_t>(*reg), 0, code_label()});
        return true;
    }
    if (name == ".seh_stackalloc") {
        const auto size = as.parse_absolute(cursor);
        if (!size) return true;
        if (*size == 0 || (*size & 7) != 0) {
            as.error(statement.location, "stack allocation size must be a nonzero multiple of 8");
            return true;
        }
        frame->codes.push_back({uop_alloc_large, 0, static_cast<std::uint32_t>(*size), code_label()});
        return true;
    }
    if (name == ".seh_setframe") {
        const auto reg = seh_register();
        if (!reg || !cursor.consume(",")) {
            as.error(cursor.location(), "expected 'register, offset'");
            return true;
        }
        const auto offset = as.parse_absolute(cursor);
        if (!offset) return true;
        if ((*offset & 0x0f) != 0 || *offset > 240) {
            as.error(statement.location, "frame offset must be a multiple of 16 no greater than 240");
            return true;
        }
        frame->codes.push_back({uop_set_fpreg, static_cast<std::uint8_t>(*reg),
                                static_cast<std::uint32_t>(*offset), code_label()});
        frame->frame_code = frame->codes.size() - 1;
        return true;
    }
    if (name == ".seh_savereg" || name == ".seh_savexmm") {
        const auto reg = seh_register();
        if (!reg || !cursor.consume(",")) {
            as.error(cursor.location(), "expected 'register, offset'");
            return true;
        }
        const auto offset = as.parse_absolute(cursor);
        if (!offset) return true;
        const bool xmm = name == ".seh_savexmm";
        if ((xmm && (*offset & 0x0f) != 0) || (!xmm && (*offset & 7) != 0)) {
            as.error(statement.location, "save offset is not correctly aligned");
            return true;
        }
        frame->codes.push_back({static_cast<std::uint8_t>(xmm ? uop_save_xmm128 : uop_save_nonvol),
                                static_cast<std::uint8_t>(*reg), static_cast<std::uint32_t>(*offset),
                                code_label()});
        return true;
    }
    if (name == ".seh_pushframe") {
        std::uint32_t code = 0;
        if (const auto word = cursor.identifier(); word && *word == "code") code = 1;
        frame->codes.push_back({uop_push_machframe, 0, code, code_label()});
        return true;
    }
    if (name == ".seh_handler") {
        const auto handler = cursor.symbol_name();
        if (!handler) {
            as.error(cursor.location(), "expected a handler symbol");
            return true;
        }
        frame->handler = as.symbol(*handler, statement.location);
        while (cursor.consume(",")) {
            const auto word = cursor.identifier();
            if (word && *word == "@except") frame->handles_exceptions = true;
            else if (word && *word == "@unwind") frame->handles_unwind = true;
        }
        return true;
    }
    if (name == ".seh_handlerdata" || name == ".seh_savexmm128" || name == ".seh_pushframe") return true;
    return false;
}

assembler::SectionId X86Target::unwind_section(Assembler& as, bool pdata, assembler::SectionId text) {
    const char* base = pdata ? ".pdata" : ".xdata";
    const std::uint32_t characteristics = coff::scn_cnt_initialized_data | coff::scn_mem_read;
    const auto name = as.section(text).name;
    const auto comdat = as.section(text).group;
    if (comdat) {
        // A COMDAT function's unwind section is its own COMDAT named
        // `.pdata$<suffix>` (the part after the text section's first `$`), as
        // LLVM MC does without associative COMDATs.
        const auto dollar = name.find('$');
        const auto suffix = dollar == std::string::npos ? name : name.substr(dollar + 1);
        return as.coff_section(std::string(base) + "$" + suffix,
                               characteristics | coff::scn_lnk_comdat, std::nullopt,
                               coff::comdat_select_any);
    }
    return as.coff_section(base, characteristics);
}

void X86Target::emit_unwind_info(Assembler& as, UnwindFrame& frame) {
    if (frame.format_emitted_) return;
    const auto xdata = unwind_section(as, false, frame.text);
    const auto pdata = unwind_section(as, true, frame.text);
    const auto saved = as.current_section();

    // UNWIND_INFO in .xdata.
    as.push_section(xdata);
    as.section(xdata).alignment = std::max<std::uint64_t>(as.section(xdata).alignment, 4);
    as.emit_alignment(4, std::uint8_t{0}, 0);
    const auto info_label = as.temporary_label();
    frame.info = info_label;

    // Count unwind-code slots.
    const auto slot_count = [&](const UnwindCode& code) -> unsigned {
        switch (code.operation) {
        case uop_alloc_large:
            return code.offset <= 128 ? 1 : code.offset > 512 * 1024 - 8 ? 3 : 2;
        case uop_save_nonvol:
        case uop_save_xmm128: return code.offset > 512 * 1024 - 8 ? 3 : 2;
        default: return 1;
        }
    };
    unsigned codes = 0;
    for (const auto& code : frame.codes) codes += slot_count(code);
    std::uint8_t flags = 1;  // version 1
    if (frame.handler) {
        if (frame.handles_exceptions) flags |= 0x08;
        if (frame.handles_unwind) flags |= 0x10;
    }
    as.emit_integer(flags, 1);
    // Size of prolog.
    if (frame.prolog_end) {
        const auto expression = as.binary(assembler::Operator::Subtract,
                                          as.symbol_reference(*frame.prolog_end, {}),
                                          as.symbol_reference(frame.begin, {}));
        as.emit_value(expression, 1, frame.location);
    } else {
        as.emit_integer(0, 1);
    }
    as.emit_integer(codes, 1);
    std::uint8_t frame_register = 0;
    if (frame.frame_code) {
        const auto& code = frame.codes[*frame.frame_code];
        frame_register = static_cast<std::uint8_t>((code.reg & 0x0f) | (code.offset & 0xf0));
    }
    as.emit_integer(frame_register, 1);

    // Unwind codes in reverse order.
    for (auto code = frame.codes.rbegin(); code != frame.codes.rend(); ++code) {
        const auto offset_in_prolog = as.binary(assembler::Operator::Subtract,
                                                as.symbol_reference(code->label, {}),
                                                as.symbol_reference(frame.begin, {}));
        const auto emit_code = [&](std::uint8_t op_info) {
            as.emit_value(offset_in_prolog, 1, frame.location);
            as.emit_integer(static_cast<std::uint64_t>((op_info << 4U) | code->operation), 1);
        };
        switch (code->operation) {
        case uop_push_nonvol:
        case uop_set_fpreg:
            emit_code(static_cast<std::uint8_t>(code->operation == uop_set_fpreg ? 0 : code->reg));
            break;
        case uop_alloc_large:
            if (code->offset <= 128) {
                // UWOP_ALLOC_SMALL: op_info = size/8 - 1, no extra slot.
                as.emit_value(offset_in_prolog, 1, frame.location);
                as.emit_integer(static_cast<std::uint64_t>(((code->offset / 8 - 1) << 4U) | uop_alloc_small), 1);
            } else if (code->offset > 512 * 1024 - 8) {
                emit_code(1);
                as.emit_integer(code->offset & 0xffff, 2);
                as.emit_integer(code->offset >> 16U, 2);
            } else {
                emit_code(0);
                as.emit_integer(code->offset >> 3U, 2);
            }
            break;
        case uop_save_nonvol:
        case uop_save_xmm128: {
            const bool big = code->offset > 512 * 1024 - 8;
            emit_code(static_cast<std::uint8_t>(code->reg));
            if (big) {
                as.emit_integer(code->offset, 4);
            } else {
                as.emit_integer(code->operation == uop_save_xmm128 ? code->offset >> 4U : code->offset >> 3U, 2);
            }
            break;
        }
        case uop_push_machframe: emit_code(static_cast<std::uint8_t>(code->offset == 1 ? 1 : 0)); break;
        default: break;
        }
    }
    if ((codes & 1) != 0) as.emit_integer(0, 2);
    if (codes == 0 && !frame.handler) {
        as.emit_integer(0, 4);
    }
    if (frame.handler) {
        as.emit_value(as.symbol_reference(*frame.handler, {}, spec_imgrel), 4, frame.location);
    }
    as.pop_section({});

    // RUNTIME_FUNCTION in .pdata.
    as.push_section(pdata);
    as.section(pdata).alignment = std::max<std::uint64_t>(as.section(pdata).alignment, 4);
    as.emit_alignment(4, std::uint8_t{0}, 0);
    const auto begin_rva = as.symbol_reference(frame.begin, {}, spec_imgrel);
    const auto end_rva = as.binary(assembler::Operator::Add, as.symbol_reference(frame.begin, {}, spec_imgrel),
                                   as.binary(assembler::Operator::Subtract, as.symbol_reference(*frame.end, {}),
                                             as.symbol_reference(frame.begin, {})));
    as.emit_value(begin_rva, 4, frame.location);
    as.emit_value(end_rva, 4, frame.location);
    as.emit_value(as.symbol_reference(info_label, {}, spec_imgrel), 4, frame.location);
    as.pop_section({});
    as.switch_section(saved);
    frame.format_emitted_ = true;
}

bool X86Target::directive(Assembler& as, Statement& statement) {
    const auto name = lower(statement.name);
    if (name == ".arch") {
        auto& at = statement.operands;
        at.skip_space();
        auto spelling = lower(at.rest());
        while (!spelling.empty() && std::isspace(static_cast<unsigned char>(spelling.back()))) spelling.pop_back();
        std::string_view feature = spelling;
        const bool extension = feature.starts_with('.');
        if (extension) feature.remove_prefix(1);
        const bool enable = !feature.starts_with("no");
        if (!enable) feature.remove_prefix(2);
        const auto id = subtarget_.feature_id(feature);
        if (!extension || !id || !subtarget_table_for(subtarget_.target())->features[id->value].selectable)
            as.error(statement.location, "unknown x86-64 architecture extension '" + spelling + "'");
        else extensions_[subtarget_.feature_name(*id)] = enable;
        return true;
    }
    if (name.starts_with(".seh_")) return seh_directive(as, name, statement);
    if (name == ".code64" || name == ".code32" || name == ".code16") {
        if (!statement.operands.at_end()) as.error(statement.operands.location(), "unexpected text after code mode");
        mode_ = name == ".code64" ? 64 : name == ".code32" ? 32 : 16;
        return true;
    }
    if (name == ".intel_syntax" || name == ".att_syntax") {
        intel_syntax_ = name == ".intel_syntax";
        register_prefix_ = !intel_syntax_;
        if (consume_word(statement.operands, "prefix")) register_prefix_ = true;
        else if (consume_word(statement.operands, "noprefix")) register_prefix_ = false;
        if (!statement.operands.at_end()) as.error(statement.operands.location(), "expected prefix or noprefix");
        return true;
    }
    if (name == ".value") {
        // `.value` is a 2-byte datum; the generic `.word` is also 2 bytes here.
        return false;
    }
    return false;
}

void X86Target::finish(Assembler& as) {
    if (open_frame_) {
        as.error(frames_[*open_frame_].location, "missing .seh_endproc");
    }
    if (model_.format != Format::Elf) return;
    // A symbol defined in a thread-local section is STT_TLS.
    for (std::uint32_t index = 0; index < as.symbols().size(); ++index) {
        const auto& symbol = as.symbol(assembler::SymbolId{index});
        if (symbol.section && symbol.type == elf::stt_notype &&
            (as.section(*symbol.section).flags & elf::shf_tls) != 0) {
            as.symbol(assembler::SymbolId{index}).type = elf::stt_tls;
        }
    }
}

void X86Target::finish_tables(Assembler&) {}

bool X86Target::macho_relocation(Assembler& as, assembler::SectionId section, const assembler::Fixup& fixup,
                                 std::uint64_t place, std::uint64_t address, const assembler::Value& value,
                                 std::int64_t& field, std::vector<assembler::Relocation>& relocations) const {
    // Mach-O x86-64 relocations (reloc.h); each is RELA-less and the field
    // holds the addend.
    enum : std::uint32_t {
        x86_64_unsigned = 0, x86_64_signed = 1, x86_64_branch = 2, x86_64_got_load = 3, x86_64_got = 4,
        x86_64_subtractor = 5, x86_64_signed1 = 6, x86_64_signed2 = 7, x86_64_signed4 = 8, x86_64_tlv = 9,
    };
    const auto kind = fixup.kind.value;
    const bool pc_relative = kind == fixup_pcrel1 || kind == fixup_pcrel4 || kind == fixup_branch4 ||
                             riprel(kind) || kind == assembler::fixup::data4_pc.value ||
                             kind == assembler::fixup::data8_pc.value;
    const unsigned length = kind == assembler::fixup::data8.value || kind == assembler::fixup::data8_pc.value ? 3U
                            : kind == assembler::fixup::data2.value ? 1U
                            : kind == fixup_pcrel1 || kind == assembler::fixup::data1.value ? 0U
                                                                                            : 2U;
    const bool debug = (as.section(section).characteristics & assembler::macho::s_attr_debug) != 0;
    const auto push = [&](std::uint32_t type, assembler::SymbolId symbol, bool external, bool pcrel) {
        relocations.push_back({place, type, symbol, 0, pcrel, static_cast<std::uint8_t>(length), external});
    };

    // Darwin's linker reads the function address from the FDE itself.
    // LLVM MC writes the object-relative distance without a relocation.
    if ((fixup.kind == assembler::fixup::data4_pc || fixup.kind == assembler::fixup::data8_pc) &&
        as.section(section).segment == "__TEXT" && as.section(section).name == "__eh_frame" &&
        value.add && !value.subtract) {
        const auto& begin = as.symbol(*value.add);
        if (begin.section) {
            const auto target = as.section_address(*begin.section) + as.address(begin);
            field = static_cast<std::int64_t>(target) + value.constant -
                    static_cast<std::int64_t>(address);
            return true;
        }
    }

    // A - B + constant: SUBTRACTOR then UNSIGNED, both section-relative when
    // local (debug sections), external otherwise.
    if (value.subtract) {
        if (!value.add) {
            as.error(fixup.location, "a Mach-O relocation needs a base symbol");
            return false;
        }
        auto& minuend = as.symbol(*value.add);
        auto& subtrahend = as.symbol(*value.subtract);
        const auto minuend_atom = as.atom(*value.add);
        const auto subtrahend_atom = as.atom(*value.subtract);
        field = value.constant + static_cast<std::int64_t>(as.address(minuend)) -
                static_cast<std::int64_t>(as.address(subtrahend));
        const bool sub_external = subtrahend_atom.has_value() && !debug;
        const auto sub_symbol = sub_external ? *subtrahend_atom
                                : subtrahend.section ? as.section(*subtrahend.section).symbol
                                                     : *value.subtract;
        if (sub_external && *subtrahend_atom != *value.subtract) {
            field += static_cast<std::int64_t>(as.address(subtrahend)) -
                     static_cast<std::int64_t>(as.address(as.symbol(*subtrahend_atom)));
        }
        push(x86_64_subtractor, sub_symbol, sub_external, false);
        const bool add_external = minuend_atom.has_value() && !debug;
        const auto add_symbol = add_external ? *minuend_atom
                                : minuend.section ? as.section(*minuend.section).symbol
                                                  : *value.add;
        if (add_external && *minuend_atom != *value.add) {
            field += static_cast<std::int64_t>(as.address(as.symbol(*minuend_atom))) -
                     static_cast<std::int64_t>(as.address(minuend));
        }
        push(x86_64_unsigned, add_symbol, add_external, false);
        return true;
    }
    if (!value.add) {
        as.error(fixup.location, "a Mach-O relocation needs a symbol");
        return false;
    }
    auto& symbol = as.symbol(*value.add);
    const auto atom = as.atom(*value.add);
    const auto* base = as.base_symbol(symbol);
    field = value.constant;
    std::uint32_t type = x86_64_unsigned;
    if (value.specifier == spec_gotpcrel) {
        type = kind == fixup_riprel4_movq_load ? x86_64_got_load : x86_64_got;
    } else if (value.specifier == spec_tlvp) {
        type = x86_64_tlv;
    } else if (pc_relative) {
        type = (kind == fixup_branch4 || kind == fixup_pcrel4 || kind == fixup_pcrel1) ? x86_64_branch
                                                                                       : x86_64_signed;
        // A PC-relative relocation records the PC adjustment itself, so the
        // in-place field carries no (1 << length) bias. SIGNED_1/2/4 describe
        // trailing immediate bytes after a RIP field.
        if (type == x86_64_signed) {
            switch (-value.constant) {
            case 1: type = x86_64_signed1; break;
            case 2: type = x86_64_signed2; break;
            case 4: type = x86_64_signed4; break;
            default: break;
            }
        }
    }
    const bool external = atom.has_value() && !(debug && base && base->section);
    if (external) {
        if (*atom != *value.add && base && base->section) {
            field += static_cast<std::int64_t>(as.address(symbol)) -
                     static_cast<std::int64_t>(as.address(as.symbol(*atom)));
        }
        push(type, *atom, true, pc_relative);
    } else if (base && base->section) {
        field += static_cast<std::int64_t>(as.section_address(*base->section) + as.address(symbol));
        if (pc_relative) field -= static_cast<std::int64_t>(address + (1LL << length));
        push(type, as.section(*base->section).symbol, false, pc_relative);
    } else {
        push(type, *value.add, true, pc_relative);
    }
    return true;
}


} // namespace

unsigned mnemonic_suffix(char last) {
    return last == 'b' ? 8 : last == 'w' ? 16 : last == 'l' ? 32 : last == 'q' ? 64 : 0;
}

bool assembler_alias(std::string_view mnemonic) {
    if (pclmul_alias(mnemonic) || comparison_alias(mnemonic)) return true;
    if (std::ranges::any_of(wait_forms, [&](auto item) { return item.first == mnemonic; }) ||
        std::ranges::any_of(intel_aliases, [&](auto item) { return item.first == mnemonic; })) return true;
    constexpr std::string_view reserved[] = {
        "iret", "lret", "lock", "rep", "repe", "repz", "repne", "repnz", "data16", "data32",
        "notrack", "rex.w", "rex64", "addr32", "addr16"};
    if (std::ranges::find(reserved, mnemonic) != std::end(reserved)) return true;
    const auto reg = parse_register_name(mnemonic);
    return reg && reg->cls == RegClass::Segment;
}

std::optional<std::vector<std::uint8_t>> assemble(
    const std::vector<const SourceFile*>& sources, const Subtarget& subtarget,
    const assembler::Options& options, SourceManager& manager, Diagnostics& diagnostics) {
    Model model;
    switch (subtarget.object_format()) {
    case ObjectFormat::Elf: model.format = Format::Elf; break;
    case ObjectFormat::Coff: model.format = Format::Coff; break;
    case ObjectFormat::MachO: model.format = Format::MachO; break;
    case ObjectFormat::Unsupported:
        diagnostics.command_error("the target's object format has no x86-64 assembler");
        return std::nullopt;
    }
    X86Target target(model, subtarget);
    return assembler::assemble(sources, target, options, manager, diagnostics);
}

} // namespace cross::x86_64
