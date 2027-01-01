// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"

#include "assembler/elf_writer.hpp"
#include "target/aarch64/elf.hpp"
#include "target/arm/elf.hpp"
#include "target/powerpc/elf.hpp"
#include "target/mips/elf.hpp"
#include "target/riscv/plt.hpp"
#include "target/x86_64/elf.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <fstream>
#include <iterator>
#include <limits>

namespace cross::linker {
namespace {

using namespace x86_64;
using namespace aarch64;
using namespace powerpc;

constexpr std::uint32_t sht_dynamic = 6, sht_dynsym = 11, sht_gnu_hash = 0x6ffffff6;
constexpr std::uint32_t sht_verdef = 0x6ffffffd, sht_verneed = 0x6ffffffe, sht_versym = 0x6fffffff;
constexpr unsigned copy_reloc = 5, glob_dat = 6, jump_slot = 7, dtpmod64 = 16, tlsdesc = 36;
constexpr unsigned arm_dtpmod = 0x404, arm_dtprel = 0x405, arm_tprel = 0x406, arm_tlsdesc = 0x407;
constexpr unsigned arm_tlsdesc_call = 0x239, arm_tlsdesc_ld_prel19 = 0x230, arm_tlsdesc_adr_prel21 = 0x231;
constexpr unsigned arm_tlsgd_adr_prel21 = 0x200, arm_tlsld_adr_prel21 = 0x205, arm_tlsld_adr_page21 = 0x206;
constexpr unsigned arm_tlsld_add_lo12 = 0x207, arm_tlsld_ld_prel19 = 0x20a;
constexpr unsigned arm_plt32 = 0x13a, arm_gotpcrel32 = 0x13b;

// Dynamic relocations corresponding to each kind of runtime storage.
// Zero marks a slot kind the ABI does not use here.
struct RuntimeTypes {
    unsigned copy, address, tp_offset, descriptor, module, dtp_offset;
};

RuntimeTypes runtime_types(unsigned machine, bool wide) {
    switch (machine) {
    case arm::em_arm:
        return {arm::Copy, arm::GlobDat, arm::TlsTpOff, arm::TlsDesc, arm::TlsModule, arm::TlsDtpOff};
    case em_aarch64:
        return {r_aarch64_copy, r_aarch64_glob_dat, arm_tprel, arm_tlsdesc, arm_dtpmod, arm_dtprel};
    case riscv::em_riscv:
        return {riscv::Copy, wide ? riscv::Abs64 : riscv::Abs32,
                wide ? riscv::TpRel64 : riscv::TpRel32, riscv::TlsDesc,
                wide ? riscv::DtpMod64 : riscv::DtpMod32, wide ? riscv::DtpRel64 : riscv::DtpRel32};
    case em_ppc:
        return {r_ppc_copy, r_ppc_glob_dat, r_ppc_tprel32, 0, 0, 0};
    case mips::em_mips:
        if (wide) return {mips::r_mips_copy, 0, mips::r_mips_tls_tprel64, 0,
                          mips::r_mips_tls_dtpmod64, mips::r_mips_tls_dtprel64};
        return {mips::r_mips_copy, 0, mips::r_mips_tls_tprel32, 0,
                mips::r_mips_tls_dtpmod32, mips::r_mips_tls_dtprel32};
    default:
        return {copy_reloc, glob_dat, r_x86_64_tpoff64, tlsdesc, dtpmod64, r_x86_64_dtpoff64};
    }
}

// ELF class determines all record widths, independently of REL vs RELA.
struct DynamicFormat {
    explicit DynamicFormat(const assembler::ObjectInfo& object)
        : word(object.elf64 ? 8 : 4), symbol_size(object.elf64 ? 24 : 16),
          reloc_size(word * (object.rela ? 3 : 2)), big(object.big_endian) {}
    unsigned word, symbol_size, reloc_size;
    bool big;
    void put(std::span<std::uint8_t> bytes, std::uint64_t offset, std::uint64_t value, unsigned size) const {
        for (unsigned i = 0; i < size; ++i)
            bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * (big ? size - 1 - i : i)));
    }
};

bool got_reference(unsigned type) {
    switch (type) {
    case r_x86_64_got32:
    case r_x86_64_got64:
    case r_x86_64_gotpcrel:
    case r_x86_64_gotpcrel64:
    case r_x86_64_gotpcrelx:
    case r_x86_64_rex_gotpcrelx: return true;
    default: return false;
    }
}

bool direct_reference(unsigned type) {
    return type == r_x86_64_pc32 || type == r_x86_64_pc64 ||
           type == r_x86_64_32 || type == r_x86_64_32s || type == r_x86_64_gotoff64;
}

bool arm_direct_reference(unsigned type) {
    switch (type) {
    case r_aarch64_abs32:
    case r_aarch64_prel32:
    case r_aarch64_prel64:
    case r_aarch64_adr_prel_lo21:
    case r_aarch64_adr_prel_pg_hi21:
    case r_aarch64_adr_prel_pg_hi21_nc:
    case r_aarch64_add_abs_lo12_nc:
    case r_aarch64_ldst8_abs_lo12_nc:
    case r_aarch64_ldst16_abs_lo12_nc:
    case r_aarch64_ldst32_abs_lo12_nc:
    case r_aarch64_ldst64_abs_lo12_nc:
    case r_aarch64_ldst128_abs_lo12_nc: return true;
    default: return false;
    }
}

// Direct references that can use a copy, plus absolute fields that
// don't induce copies. GOT and PLT slots still allow runtime lookup.
bool direct_address(bool arm, unsigned type) {
    if (arm)
        return arm_direct_reference(type) || type == r_aarch64_abs64 || type == r_aarch64_abs16 ||
               (type >= r_aarch64_movw_uabs_g0 && type <= r_aarch64_movw_sabs_g2);
    return direct_reference(type) || type == r_x86_64_64 || type == r_x86_64_16 || type == r_x86_64_8;
}

enum class SlotKind { Address, InitialExec, Descriptor, GlobalDynamic, LocalDynamic };

struct SlotReference {
    SlotKind kind;
    std::uint32_t relocation;
};

// Address each synthetic slot through the target's regular PC-relative,
// page and low-offset relocations.
std::optional<SlotReference> slot_reference(unsigned type, unsigned machine) {
    using Kind = SlotKind;
    if (machine == riscv::em_riscv) {
        switch (type) {
        case riscv::GotHi: return {{Kind::Address, riscv::PcHi}};
        case riscv::GotPc32: return {{Kind::Address, riscv::Pc32}};
        case riscv::DescHi:
        case riscv::TlsGotHi: return {{Kind::InitialExec, riscv::PcHi}};
        case riscv::TlsGdHi: return {{Kind::GlobalDynamic, riscv::PcHi}};
        default: return {};
        }
    }
    if (machine == mips::em_mips) {
        switch (type) {
        case mips::r_mips_tls_gottprel: return {{Kind::InitialExec, 0}};
        case mips::r_mips_tls_gd: return {{Kind::GlobalDynamic, 0}};
        case mips::r_mips_tls_ldm: return {{Kind::LocalDynamic, 0}};
        default: return {};
        }
    }
    if (machine == em_ppc) {
        if (type >= r_ppc_got16 && type <= r_ppc_got16_ha) return {{Kind::Address, r_ppc_none}};
        if (type == r_ppc_got_tprel16) return {{Kind::InitialExec, r_ppc_none}};
        return {};
    }
    if (machine == arm::em_arm) {
        switch (type) {
        case arm::GotPrel: return {{Kind::Address, arm::Rel32}};
        case arm::GotBrel: return {{Kind::Address, arm::GotOff}};
        case arm::TlsIe: return {{Kind::InitialExec, arm::Rel32}};
        case arm::TlsGotDesc: return {{Kind::Descriptor, arm::Rel32}};
        case arm::TlsGd: return {{Kind::GlobalDynamic, arm::Rel32}};
        case arm::TlsLdm: return {{Kind::LocalDynamic, arm::Rel32}};
        default: return {};
        }
    }
    switch (type) {
    case r_aarch64_adr_got_page: return {{Kind::Address, r_aarch64_adr_prel_pg_hi21}};
    case r_aarch64_ld64_got_lo12_nc: return {{Kind::Address, r_aarch64_ldst64_abs_lo12_nc}};
    case r_aarch64_got_ld_prel19: return {{Kind::Address, r_aarch64_ld_prel_lo19}};
    case arm_gotpcrel32: return {{Kind::Address, r_aarch64_prel32}};
    case r_aarch64_tlsie_adr_gottprel_page21: return {{Kind::InitialExec, r_aarch64_adr_prel_pg_hi21}};
    case r_aarch64_tlsie_ld64_gottprel_lo12_nc: return {{Kind::InitialExec, r_aarch64_ldst64_abs_lo12_nc}};
    case r_aarch64_tlsie_ld_gottprel_prel19: return {{Kind::InitialExec, r_aarch64_ld_prel_lo19}};
    case r_aarch64_tlsdesc_adr_page21: return {{Kind::Descriptor, r_aarch64_adr_prel_pg_hi21}};
    case arm_tlsdesc_adr_prel21: return {{Kind::Descriptor, r_aarch64_adr_prel_lo21}};
    case r_aarch64_tlsdesc_ld64_lo12: return {{Kind::Descriptor, r_aarch64_ldst64_abs_lo12_nc}};
    case r_aarch64_tlsdesc_add_lo12: return {{Kind::Descriptor, r_aarch64_add_abs_lo12_nc}};
    case arm_tlsdesc_ld_prel19: return {{Kind::Descriptor, r_aarch64_ld_prel_lo19}};
    case arm_tlsgd_adr_prel21: return {{Kind::GlobalDynamic, r_aarch64_adr_prel_lo21}};
    case r_aarch64_tlsgd_adr_page21: return {{Kind::GlobalDynamic, r_aarch64_adr_prel_pg_hi21}};
    case r_aarch64_tlsgd_add_lo12_nc: return {{Kind::GlobalDynamic, r_aarch64_add_abs_lo12_nc}};
    case arm_tlsld_adr_prel21: return {{Kind::LocalDynamic, r_aarch64_adr_prel_lo21}};
    case arm_tlsld_adr_page21: return {{Kind::LocalDynamic, r_aarch64_adr_prel_pg_hi21}};
    case arm_tlsld_add_lo12: return {{Kind::LocalDynamic, r_aarch64_add_abs_lo12_nc}};
    case arm_tlsld_ld_prel19: return {{Kind::LocalDynamic, r_aarch64_ld_prel_lo19}};
    default: return std::nullopt;
    }
}

bool arm_local_exec(unsigned type) {
    return (type >= r_aarch64_tlsle_movw_tprel_g2 && type <= r_aarch64_tlsle_ldst64_tprel_lo12_nc) ||
           type == r_aarch64_tlsle_ldst128_tprel_lo12 || type == r_aarch64_tlsle_ldst128_tprel_lo12_nc;
}

bool function(unsigned type) {
    return type == elf::stt_func || type == elf::stt_gnu_ifunc;
}

std::string_view base_name(std::string_view name) {
    return name.substr(0, name.find('@'));
}

std::uint32_t elf_hash(std::string_view name) {
    std::uint32_t value = 0;
    for (char byte : name) {
        value = (value << 4) + static_cast<unsigned char>(byte);
        value ^= (value & 0xf0000000) >> 24;
        value &= 0x0fffffff;
    }
    return value;
}

std::uint32_t gnu_hash(std::string_view name) {
    std::uint32_t value = 5381;
    for (char byte : name) value = value * 33 + static_cast<unsigned char>(byte);
    return value;
}

void resize(InputSection& section, std::uint64_t size) {
    section.size = size;
    if (!section.nobits()) section.data.resize(size);
}

class VersionTokens {
public:
    explicit VersionTokens(const SourceFile& file) : file_(file), rest_(file.text) { next(); }

    SourceLocation location() const { return script::location_at(file_, offset_); }

    std::string_view token() const { return token_; }
    bool good() const { return good_; }
    bool quoted() const { return quoted_; }

    bool eat(std::string_view token) {
        if (quoted_ || token_ != token) return false;
        next();
        return true;
    }

    std::string word() {
        if (token_.empty() ||
            (!quoted_ && (token_ == "{" || token_ == "}" || token_ == ":" || token_ == ";"))) return {};
        std::string value(token_);
        next();
        return value;
    }

private:
    void next() {
        for (;;) {
            while (!rest_.empty() && std::isspace(static_cast<unsigned char>(rest_.front()))) rest_.remove_prefix(1);
            offset_ = file_.text.size() - rest_.size();
            if (rest_.starts_with('#')) {
                const auto end = rest_.find('\n');
                rest_.remove_prefix(std::min(rest_.size(), end));
            } else if (rest_.starts_with("/*")) {
                const auto end = rest_.find("*/", 2);
                if (end == rest_.npos) {
                    good_ = false;
                    token_ = rest_ = {};
                    return;
                } else rest_.remove_prefix(end + 2);
            } else break;
        }
        constexpr std::string_view delimiters = "{}:;";
        quoted_ = false;
        if (rest_.empty()) {
            token_ = {};
        } else if (delimiters.find(rest_.front()) != delimiters.npos) {
            token_ = rest_.substr(0, 1);
            rest_.remove_prefix(1);
        } else if (rest_.front() == '"') {
            quoted_ = true;
            const auto end = rest_.find('"', 1);
            if (end == rest_.npos) {
                good_ = false;
                token_ = rest_ = {};
            } else {
                token_ = rest_.substr(1, end - 1);
                rest_.remove_prefix(end + 1);
            }
        } else {
            const auto end = rest_.find_first_of("{}:; \t\r\n");
            token_ = rest_.substr(0, end);
            rest_.remove_prefix(token_.size());
        }
    }

    const SourceFile& file_;
    std::string_view rest_, token_;
    std::size_t offset_{};
    bool good_{true};
    bool quoted_{};
};

} // namespace

bool supports_runtime_linking(std::uint16_t machine) {
    return machine == riscv::em_riscv || machine == em_x86_64 || machine == em_aarch64 || machine == arm::em_arm || machine == em_ppc || machine == mips::em_mips;
}

namespace {

template<class Visitor>
bool visit_shared_names(const SharedObject& object, Visitor visit) {
    for (const auto& definition : object.definitions) {
        if (definition.default_version && visit(definition.name, definition)) return true;
        if (!definition.version.empty() && visit(definition.name + "@" + definition.version, definition))
            return true;
    }
    return false;
}

} // namespace

Link::SharedDefinition Link::shared_definition(const Symbol& symbol) const {
    if (symbol.defined() || (symbol.other & 3u) != elf::stv_default || symbol.hidden) return {};
    const auto found = shared_definitions_.find(symbol.name);
    return found == shared_definitions_.end() ? SharedDefinition{} : found->second;
}

void Link::index_shared(const SharedObject& library,
                        std::unordered_map<std::string, SharedDefinition>& index) {
    visit_shared_names(library, [&](const auto& key, const auto& definition) {
        index.try_emplace(key, SharedDefinition{&library, &definition});
        return false;
    });
}

bool Link::add_shared_object(const Input& input, std::span<const std::uint8_t> bytes, const std::string& path) {
    if (input.static_libraries || options_.relocatable) {
        diagnostics_.command_error(path + ": a shared object cannot be used in a static or relocatable link");
        return false;
    }
    if (!supports_runtime_linking(object_.machine)) {
        diagnostics_.command_error(path + ": dynamic linking is unsupported for this ELF target");
        return false;
    }
    const auto name = input.kind == Input::Kind::Library ? std::filesystem::path(path).filename().string() : path;
    auto library = read_shared_object(bytes, path, name, object_, diagnostics_);
    if (!library) return false;
    if (std::ranges::any_of(shared_objects_, [&](const auto& item) { return item.name == library->name; }))
        return true;

    const auto defer = [&] {
        deferred_shared_paths_.try_emplace(library->name, library->path);
        deferred_shared_paths_.try_emplace(library->path.filename().string(), library->path);
        return true;
    };
    if (input.as_needed) {
        const bool needed_by_object = visit_shared_names(*library, [&](const auto& symbol, const auto&) {
            const auto* use = find(symbol);
            return use && use->referenced && !use->weak && !use->defined() &&
                   (use->other & 3u) == elf::stv_default && !use->hidden && !shared_definition(*use);
        });
        if (!needed_by_object) {
            if (std::ranges::any_of(shared_objects_, [&](const auto& other) {
                return std::ranges::find(other.needed, library->name) != other.needed.end();
            })) return defer();
            std::set<std::string> unresolved;
            for (const auto& other : shared_objects_) {
                for (const auto& ref : other.references) {
                    if (ref.weak) continue;
                    const auto* definition = find(ref.name);
                    if (definition && exported(*definition)) continue;
                    auto key = ref.version.empty() ? ref.name : ref.name + "@" + ref.version;
                    if (!shared_definitions_.contains(key)) unresolved.insert(std::move(key));
                }
            }
            if (!visit_shared_names(*library, [&](const auto& symbol, const auto&) { return unresolved.contains(symbol); }))
                return defer();
        }
    }

    // The first retained DSO providing a name wins. Regular definitions
    // remain in the ordinary symbol table and may supersede that provider.
    library->copy_needed = input.copy_needed;
    index_shared(shared_objects_.emplace_back(std::move(*library)), shared_definitions_);
    return true;
}

bool Link::exported(const Symbol& symbol) const {
    const auto visibility = symbol.other & 3u;
    return symbol.defined() && !symbol.hidden && !symbol.script && symbol.file && !symbol.file->just_symbols &&
           (visibility == elf::stv_default || visibility == elf::stv_protected);
}

bool Link::read_version_script() {
    if (!options_.version_script) return true;
    std::ifstream input(*options_.version_script);
    if (!input) {
        diagnostics_.file_error(options_.version_script->string(), "cannot read version script");
        return false;
    }
    const SourceFile file(*options_.version_script,
        std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()));
    VersionTokens tokens(file);
    const auto fail = [&](std::string message, SourceLocation where = {}) {
        if (!tokens.good()) message = "unterminated comment or quote in version script";
        diagnostics_.error(where.valid() && tokens.good() ? where : tokens.location(), message);
        return false;
    };
    std::set<std::string> names;
    std::map<std::pair<std::string, bool>, bool> pattern_scopes;
    while (!tokens.token().empty() || tokens.quoted()) {
        const auto node_location = tokens.location();
        VersionNode node;
        if (!tokens.eat("{")) {
            node.name = tokens.word();
            if (node.name.empty() || !tokens.eat("{")) return fail("expected '{' in version script");
        }
        if ((node.name.empty() && !version_nodes_.empty()) || names.contains("") ||
            !names.insert(node.name).second || version_nodes_.size() >= 0x7ffd)
            return fail("invalid or duplicate version node '" + node.name + "'", node_location);
        auto* patterns = &node.globals;
        while (!tokens.eat("}")) {
            const auto pattern_location = tokens.location();
            const bool quoted = tokens.quoted();
            auto pattern = tokens.word();
            if (pattern.empty()) return fail("expected a version pattern or '}'");
            if (tokens.eat(":")) {
                if (!quoted && pattern == "global") patterns = &node.globals;
                else if (!quoted && pattern == "local") patterns = &node.locals;
                else return fail("expected global: or local:", pattern_location);
                continue;
            }
            if (!quoted && pattern == "extern" && tokens.quoted() && tokens.token() == "C++")
                return fail("C++ version patterns require demangling, use link names instead", pattern_location);
            if (!tokens.eat(";")) return fail("expected ';' after version pattern");
            const bool literal = quoted || pattern.find_first_of("*?[") == pattern.npos;
            const bool global = patterns == &node.globals;
            const auto [scope, added] = pattern_scopes.try_emplace({pattern, literal}, global);
            if (!added && scope->second != global)
                return fail("duplicate version pattern '" + pattern + "' has conflicting scopes", pattern_location);
            patterns->push_back({std::move(pattern), literal});
        }
        while (!tokens.eat(";")) {
            const auto parent_location = tokens.location();
            auto parent = tokens.word();
            if (node.name.empty() || parent.empty() || parent == node.name || !names.contains(parent) ||
                node.parents.size() == std::numeric_limits<std::uint16_t>::max() - 1)
                return fail("invalid parent of version node '" + node.name + "'", parent_location);
            node.parents.push_back(std::move(parent));
        }
        version_nodes_.push_back(std::move(node));
    }
    if (!tokens.good()) return fail("unterminated comment or quote in version script");
    // An exact match wins in declaration order. Among wildcards, GNU ld
    // prefers global matches to local ones and specific patterns to '*'.
    enum class Match { None, LocalStar, GlobalStar, LocalGlob, GlobalGlob, Exact };
    for (auto& symbol : symbols_) {
        if (!exported(symbol)) continue;
        Match best = Match::None;
        bool global = false;
        std::size_t version = 0;
        const auto match = [&](const auto& patterns, bool is_global, std::size_t node) {
            for (const auto& pattern : patterns) {
                if (pattern.literal ? pattern.text != symbol.name :
                    !script::glob_match(pattern.text, symbol.name)) continue;
                const auto rank = pattern.literal ? Match::Exact :
                    pattern.text == "*" ? (is_global ? Match::GlobalStar : Match::LocalStar) :
                    (is_global ? Match::GlobalGlob : Match::LocalGlob);
                if (rank < best) continue;
                best = rank;
                global = is_global;
                version = node;
                if (rank == Match::Exact) break;
            }
        };
        for (std::size_t i = 0; i < version_nodes_.size() && best != Match::Exact; ++i) {
            match(version_nodes_[i].globals, true, i);
            if (best != Match::Exact) match(version_nodes_[i].locals, false, i);
        }
        if (global && !version_nodes_[version].name.empty())
            defined_versions_[&symbol] = static_cast<std::uint16_t>(version + 2);
        if (best != Match::None && !global) symbol.hidden = true;
    }
    return true;
}

std::string Link::runtime_script(std::string script) const {
    if (object_.machine == riscv::em_riscv) return script;
    if (!object_.elf64 || object_.machine == mips::em_mips) {
        const bool ppc = object_.machine == em_ppc;
        const std::string rel = object_.rela ? ".rela" : ".rel";
        std::string result = "SECTIONS {\n  . = SEGMENT_START(\"text-segment\", " +
            std::string(position_independent() ? "0" : "0x10000") + ") + SIZEOF_HEADERS;\n";
        if (object_.machine == mips::em_mips && !options_.shared && find("__start") && !find("_start"))
            result.insert(0, "ENTRY(__start)\n");
        for (const std::string name : {".interp", ".note.gnu.build-id", ".hash", ".gnu.hash", ".dynsym", ".dynstr",
                                      ".gnu.version", ".gnu.version_d", ".gnu.version_r"})
            result += "  " + name + " : { *(" + name + ") }\n";
        if (object_.machine == mips::em_mips) result += R"(
  .MIPS.abiflags : { *(.MIPS.abiflags) }
  .MIPS.options : { *(.MIPS.options) }
  .reginfo : { *(.reginfo) }
)";
        for (const auto suffix : {".dyn", ".plt"})
            result += "  " + rel + suffix + " : { *(" + rel + suffix + ") }\n";
        result += R"(
  . = ALIGN(CONSTANT(MAXPAGESIZE));
  .init : { KEEP(*(.init)) }
)";
        result += ppc ? "  .glink : { *(.glink) }\n" : "  .plt : { *(.plt) }\n";
        result += R"(
  .text : { *(.text .text.* .stub .gnu.linkonce.t.*) }
  .fini : { KEEP(*(.fini)) }
  . = ALIGN(CONSTANT(MAXPAGESIZE));
  .rodata : { *(.rodata .rodata.* .gnu.linkonce.r.*) }
  .eh_frame_hdr : { *(.eh_frame_hdr) }
  .eh_frame : { KEEP(*(.eh_frame)) }
)";
        if (object_.machine == arm::em_arm) result += R"(
  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) }
  .ARM.exidx : {
    PROVIDE_HIDDEN(__exidx_start = .);
    *(.ARM.exidx* .gnu.linkonce.armexidx.*)
    PROVIDE_HIDDEN(__exidx_end = .);
  }
)";
        result += R"(
  . = DATA_SEGMENT_ALIGN(CONSTANT(MAXPAGESIZE), CONSTANT(COMMONPAGESIZE));
  .tdata : { *(.tdata .tdata.* .gnu.linkonce.td.*) }
  .tbss : { *(.tbss .tbss.* .gnu.linkonce.tb.*) *(.tcommon) }
)";
        for (const std::string name : {"preinit_array", "init_array", "fini_array"})
            result += "  ." + name + " : { PROVIDE_HIDDEN(__" + name + "_start = .); "
                      "KEEP(*(SORT_BY_INIT_PRIORITY(." + name + ".*))) KEEP(*(." + name + ")) "
                      "PROVIDE_HIDDEN(__" + name + "_end = .); }\n";
        result += R"(
  .ctors : { KEEP(*(.ctors .ctors.*)) }
  .dtors : { KEEP(*(.dtors .dtors.*)) }
  .data.rel.ro : { *(.data.rel.ro .data.rel.ro.*) }
  .dynamic : { *(.dynamic) }
)";
        if (object_.machine == mips::em_mips) result += "  HIDDEN(_gp = ALIGN(16) + 0x7ff0);\n";
        if (ppc) result += "  .got2 : { *(.got2) }\n";
        result += object_.machine == mips::em_mips ? "  .got : { *(.got) *(.got.global) *(.got.tls) }\n" :
                                                   "  .got : { *(.got) }\n";
        const std::string plt = ppc ? "  .plt : { *(.plt) }\n" : "  .got.plt : { *(.got.plt .igot.plt) }\n";
        if (options_.bind_now) result += plt;
        result += "  . = DATA_SEGMENT_RELRO_END(0, .);\n";
        if (!options_.bind_now) result += plt;
        result += R"(
  .data : { PROVIDE(__data_start = .); *(.data .data.* .gnu.linkonce.d.*) }
  .sdata : { *(.sdata .sdata.*) }
  PROVIDE(_edata = .);
  PROVIDE(__bss_start = .);
  .bss : { *(.sbss .sbss.* .bss .bss.* .gnu.linkonce.b.*) *(COMMON) }
  PROVIDE(_end = .);
  PROVIDE(end = .);
  . = DATA_SEGMENT_END(.);
  .ARM.attributes 0 : { KEEP(*(.ARM.attributes)) }
  .gnu.attributes 0 : { KEEP(*(.gnu.attributes)) }
  /DISCARD/ : { *(.note.GNU-stack) }
})";
        return result;
    }
    const bool arm = object_.machine == em_aarch64;
    const auto notes = script.find(arm ? "  .note.gnu.build-id" : "  .note.gnu.property");
    script.insert(notes, "  .interp : { *(.interp) }\n");
    const auto relocs = script.find("  .rela.dyn");
    script.insert(relocs, "  .gnu.version : { *(.gnu.version) }\n"
                          "  .gnu.version_d : { *(.gnu.version_d) }\n"
                          "  .gnu.version_r : { *(.gnu.version_r) }\n");
    if (arm) {
        const auto init = script.find("  .init :");
        if (script.find("  .rela.plt :") == std::string::npos)
            script.insert(init, "  .rela.plt : { *(.rela.plt) }\n");
        script.insert(script.find("  .init :"), "  . = ALIGN(CONSTANT(MAXPAGESIZE));\n");
        script.insert(script.find("  .rodata :"), "  . = ALIGN(CONSTANT(MAXPAGESIZE));\n");
        constexpr std::string_view marker = "DATA_SEGMENT_RELRO_END (24, .)";
        script.replace(script.find(marker), marker.size(),
                       "DATA_SEGMENT_RELRO_END(SIZEOF(.got.plt) >= 24 ? 24 : 0, .)");
    }
    if (options_.bind_now) {
        const auto begin = script.find("  . = DATA_SEGMENT_RELRO_END");
        const auto end = script.find("  .data :", begin);
        script.replace(begin, end - begin, "  .got.plt : { *(.got.plt .igot.plt) }\n"
                                           "  . = DATA_SEGMENT_RELRO_END(0, .);\n");
    }
    return script;
}

InputSection* Link::make_runtime_section(InputFile& owner, std::string name, std::uint32_t type,
                                         std::uint64_t flags, unsigned align, unsigned entry_size) {
    auto section = std::make_unique<InputSection>();
    section->file = &owner;
    section->name = std::move(name);
    section->type = type;
    section->flags = elf::shf_alloc | flags;
    section->alignment = align;
    section->entry_size = entry_size;
    section->keep = true;
    owner.sections.push_back(std::move(section));
    return owner.sections.back().get();
}

static const void* resolver_key(const InputFile& file, std::uint32_t index) {
    if (!index || index >= file.symbols.size()) return nullptr;
    const auto& entry = file.symbols[index];
    if (entry.global)
        return entry.global->defined() && entry.global->type == elf::stt_gnu_ifunc ? entry.global : nullptr;
    return entry.type == elf::stt_gnu_ifunc ? &entry : nullptr;
}

void Link::create_iplt() {
    const auto spec = target_->indirect_plt();
    if (!spec.jump) return;
    const DynamicFormat fmt(object_);
    for (auto* section : included_sections()) {
        if (!section->alloc()) continue;
        auto& owner = *section->file;
        for (const auto& rel : section->relocations) {
            if (!resolver_key(owner, rel.symbol.value) || !target_->address_reference(rel.type)) continue;
            iplt_.code = make_runtime_section(owner, ".iplt", elf::sht_progbits, elf::shf_execinstr,
                                              spec.alignment, spec.size);
            iplt_.got = make_runtime_section(owner, ".igot.plt", elf::sht_progbits, elf::shf_write,
                                             fmt.word, fmt.word);
            iplt_.relocations = make_runtime_section(owner, object_.rela ? ".rela.iplt" : ".rel.iplt",
                object_.rela ? elf::sht_rela : elf::sht_rel, elf::shf_info_link, fmt.word, fmt.reloc_size);
            return;
        }
    }
}

void Link::size_iplt() {
    if (!iplt_.code) return;
    for (auto* section : included_sections()) {
        if (!section->alloc()) continue;
        for (const auto& rel : section->relocations) {
            const auto* key = resolver_key(*section->file, rel.symbol.value);
            if (key && target_->address_reference(rel.type) &&
                iplt_.slots.emplace(key, iplt_.resolvers.size()).second)
                iplt_.resolvers.emplace_back(section->file, rel.symbol.value);
        }
    }
    for (auto* section : {iplt_.code, iplt_.got, iplt_.relocations})
        resize(*section, iplt_.resolvers.size() * section->entry_size);
}

SymbolValue Link::relocation_symbol(const InputSection& section, std::uint32_t index) const {
    auto result = symbol_value(*section.file, index);
    if (iplt_.code && section.alloc()) {
        const auto it = iplt_.slots.find(resolver_key(*section.file, index));
        if (it != iplt_.slots.end()) {
            result.value = address(*iplt_.code) + it->second * iplt_.code->entry_size;
            result.output = iplt_.code->output;
            result.absolute = false;
        }
    }
    return result;
}

void Link::fill_iplt() {
    if (iplt_.resolvers.empty()) return;
    for (auto* section : {iplt_.code, iplt_.got, iplt_.relocations}) {
        if (!section->included() || !section->output || section->output->nobits()) {
            diagnostics_.command_error("indirect functions require " + section->name);
            return;
        }
    }
    const auto spec = target_->indirect_plt();
    const DynamicFormat fmt(object_);
    auto& records = iplt_.relocations->data;
    for (std::size_t i = 0; i < iplt_.resolvers.size(); ++i) {
        const auto [file, index] = iplt_.resolvers[i];
        const auto resolver = symbol_value(*file, index).value;
        const auto slot = address(*iplt_.got) + i * fmt.word;
        const auto pc = address(*iplt_.code) + i * spec.size;
        auto code = std::span(iplt_.code->data).subspan(i * spec.size, spec.size);
        if (!spec.jump(code, pc, slot))
            diagnostics_.command_error(iplt_.code->location(i * spec.size) + ": indirect function GOT slot out of range");
        const auto at = i * fmt.reloc_size;
        fmt.put(records, at, slot, fmt.word);
        fmt.put(records, at + fmt.word, spec.relocation, fmt.word);
        if (object_.rela) fmt.put(records, at + 2 * fmt.word, resolver, fmt.word);
        else fmt.put(iplt_.got->data, i * fmt.word, resolver, fmt.word);
    }
}

void Link::create_runtime_sections() {
    if (files_.empty()) {
        auto file = std::make_unique<InputFile>();
        file->object = object_;
        file->path = "<dynamic sections>";
        files_.push_back(std::move(file));
    }
    auto* owner = files_.front().get();
    const auto make = [&](std::string name, std::uint32_t type, std::uint64_t flags, unsigned align,
                          unsigned entry_size = 0) {
        return make_runtime_section(*owner, std::move(name), type, flags, align, entry_size);
    };
    const DynamicFormat fmt(object_);
    const auto word = fmt.word;
    const bool rela = object_.rela;
    const bool ppc = object_.machine == em_ppc;
    const bool mips_abi = object_.machine == mips::em_mips;
    if (ppc) {
        // GNU attributes have one format byte per output, followed by
        // length-delimited vendor records. Startup files and archive
        // members often carry exactly the same file attributes.
        InputSection* first = nullptr;
        for (auto* section : included_sections()) {
            if (section->type != elf::sht_gnu_attributes || section->data.empty()) continue;
            if (section->data.front() != 'A') {
                diagnostics_.command_error(section->location(0) + ": unknown GNU attributes format");
                continue;
            }
            if (!first) {
                first = section;
                continue;
            }
            if (section->data != first->data) {
                first->data.insert(first->data.end(), section->data.begin() + 1, section->data.end());
                first->size = first->data.size();
            }
            section->discarded = true;
            section->combined = first;
        }
    }
    const auto interp = options_.interpreter.value_or(object_.machine == riscv::em_riscv ?
        riscv::interpreter(object_.elf64, target_->output_flags()) : mips_abi && object_.elf64 ? "/lib64/ld.so.1" :
        mips_abi && (target_->output_flags() & mips::ef_mips_abi2) ? "/lib32/ld.so.1" :
        ppc || mips_abi ? "/lib/ld.so.1" : object_.machine == arm::em_arm ?
        (target_->output_flags() & 0x400 ? "/lib/ld-linux-armhf.so.3" : "/lib/ld-linux.so.3") :
        object_.machine == em_aarch64
        ? "/lib/ld-linux-aarch64.so.1" : "/lib64/ld-linux-x86-64.so.2");
    if (!options_.shared && !interp.empty()) {
        runtime_.interp = make(".interp", elf::sht_progbits, 0, 1);
        runtime_.interp->data.assign(interp.begin(), interp.end());
        runtime_.interp->data.push_back(0);
        runtime_.interp->size = runtime_.interp->data.size();
    }
    dynamic_ = make(".dynamic", sht_dynamic, elf::shf_write, word, 2 * word);
    dynamic_symbols_ = make(".dynsym", sht_dynsym, 0, word, fmt.symbol_size);
    dynamic_strings_ = make(".dynstr", elf::sht_strtab, 0, 1);
    sysv_hash_ = make(".hash", 5, 0, word, 4);
    gnu_hash_ = make(".gnu.hash", sht_gnu_hash, 0, word);
    dynamic_relocations_ = make(rela ? ".rela.dyn" : ".rel.dyn", rela ? elf::sht_rela : elf::sht_rel,
                                0, word, fmt.reloc_size);
    runtime_.plt = make(ppc ? ".glink" : ".plt", elf::sht_progbits, elf::shf_execinstr, 16, ppc ? 0 : 16);
    runtime_.got = make(mips_abi ? ".got.tls" : ".got", elf::sht_progbits, elf::shf_write, word, word);
    runtime_.gotplt = make(mips_abi ? ".got.global" : ppc ? ".plt" : ".got.plt", elf::sht_progbits, elf::shf_write, word, word);
    runtime_.relplt = make(rela ? ".rela.plt" : ".rel.plt", rela ? elf::sht_rela : elf::sht_rel,
                           elf::shf_info_link, word, fmt.reloc_size);
    if (object_.machine == arm::em_arm)
        runtime_.tlsdesc = make(".text.tlsdesc", elf::sht_progbits, elf::shf_execinstr, 4);
    runtime_.copy = make(".bss.copy", elf::sht_nobits, elf::shf_write, 1);
    runtime_.versions = make(".gnu.version", sht_versym, 0, 2, 2);
    runtime_.definitions = make(".gnu.version_d", sht_verdef, 0, 4);
    runtime_.requirements = make(".gnu.version_r", sht_verneed, 0, 4);
}

bool Link::plan_runtime_relocations() {
    const auto sections = included_sections();
    const DynamicFormat fmt(object_);
    const auto word = fmt.word;
    const bool arm = object_.machine == em_aarch64;
    const bool guarded = property_ && property_->included() && (feature_bits_ & 1u);
    if (object_.machine == arm::em_arm) plt_header_size_ = 20;
    if (arm || object_.machine == riscv::em_riscv) plt_header_size_ = 32;
    if (guarded) plt_entry_size_ = arm ? 24 : 32;
    const auto error = [&](const InputSection& section, const assembler::Relocation& reloc, std::string message) {
        diagnostics_.command_error(section.location(reloc.offset) + ": " + std::move(message));
    };
    const auto regular = [](const InputSection& section, const assembler::Relocation& reloc) {
        return reloc.symbol.value ? section.file->symbols[reloc.symbol.value].global : nullptr;
    };
    const auto types = runtime_types(object_.machine, object_.elf64);
    const bool arm32 = object_.machine == arm::em_arm;
    const bool rv = object_.machine == riscv::em_riscv;
    const bool mips_abi = object_.machine == mips::em_mips;
    const bool ppc = object_.machine == em_ppc;
    if (ppc) {
        plt_header_size_ = 40;
        plt_entry_size_ = 44;
        resize(*runtime_.got, 12);
    }
    const auto direct = [&](unsigned type, const InputSection& section) {
        // A non-PIC ARM caller can take an absolute address in a
        // read-only literal pool. Bind it to the executable's copy or
        // canonical PLT entry, leaving writable pointers to the loader.
        if (arm32 && !position_independent() && !(section.flags & elf::shf_write) &&
            (type == arm::Abs32 || type == arm::Target1)) return true;
        if (rv) return type == riscv::Hi || type == riscv::LoI || type == riscv::LoS || type == riscv::PcHi;
        if (mips_abi) return type == mips::r_mips_hi16 || type == mips::r_mips_lo16;
        if (ppc) return (type >= r_ppc_addr16 && type <= r_ppc_addr16_ha) || type == r_ppc_rel32;
        if (arm32) return type == arm::Rel32 || type == arm::Movw || type == arm::Movt ||
            type == arm::ThumbMovw || type == arm::ThumbMovt || type == arm::MovwPrel ||
            type == arm::ThumbMovwPrel || type == arm::GotOff;
        return arm ? arm_direct_reference(type) : direct_reference(type);
    };

    // Select copy relocations before processing GOT and absolute references,
    // so all references in an executable use the same copy of a data symbol.
    if (!options_.shared) {
        auto& storage = *runtime_.copy;
        for (const auto* section : sections) {
            if (!section->alloc()) continue;
            for (const auto& reloc : section->relocations) {
                if (!direct(reloc.type, *section)) continue;
                auto* symbol = regular(*section, reloc);
                if (!symbol) continue;
                const auto definition = shared_definition(*symbol);
                if (!definition || function(definition.symbol->type) || definition.symbol->type == elf::stt_tls) continue;
                if (definition.symbol->visibility == elf::stv_protected) {
                    error(*section, reloc, "cannot copy protected shared symbol '" + symbol->name + "'");
                    continue;
                }
                const auto alignment = definition.symbol->alignment;
                const auto size = definition.symbol->size;
                const auto maximum = std::numeric_limits<std::uint64_t>::max();
                if (storage.size > maximum - alignment || size > maximum - alignment - storage.size) {
                    error(*section, reloc, "copy relocation storage overflows for '" + symbol->name + "'");
                    continue;
                }
                const auto offset = (storage.size + alignment - 1) & (0 - alignment);
                storage.alignment = std::max(storage.alignment, alignment);
                storage.size = offset + size;
                symbol->kind = Symbol::Kind::Defined;
                symbol->value = offset;
                symbol->size = size;
                symbol->type = definition.symbol->type;
                symbol->section = &storage;
                copy_definitions_.emplace(symbol, definition);
                runtime_relocations_.push_back({&storage, offset, types.copy, symbol});
            }
        }
    }

    std::map<const Symbol*, std::size_t> plt_indices;
    std::unordered_map<const Symbol*, std::uint64_t> canonical_plt;
    std::map<std::pair<const void*, unsigned>, std::uint64_t> got_indices;
    std::map<std::tuple<const void*, std::uint32_t, SlotKind>, std::uint64_t> slot_indices;
    std::map<std::pair<InputSection*, std::uint64_t>, Symbol*> targets;
    std::map<std::pair<InputFile*, Symbol*>, std::uint32_t> target_indices;
    const auto retarget = [&](InputFile& file, assembler::Relocation& reloc, InputSection& destination,
                              std::uint64_t offset, unsigned type) {
        const auto [target, new_target] = targets.try_emplace({&destination, offset}, nullptr);
        if (new_target) {
            auto& symbol = runtime_targets_.emplace_back();
            symbol.kind = Symbol::Kind::Defined;
            symbol.section = &destination;
            if (&destination == runtime_.plt || &destination == runtime_.tlsdesc)
                symbol.type = elf::stt_func;
            symbol.value = offset;
            symbol.file = destination.file;
            target->second = &symbol;
        }
        const auto [index, added] = target_indices.try_emplace({&file, target->second},
                                                             static_cast<std::uint32_t>(file.symbols.size()));
        if (added) file.symbols.emplace_back().global = target->second;
        reloc.symbol = assembler::SymbolId{index->second};
        reloc.type = type;
    };
    std::set<const Symbol*> used;
    const auto plt_offset = [&](const Symbol* symbol) {
        const auto [slot, added] = plt_indices.try_emplace(symbol, plt_symbols_.size());
        if (added) plt_symbols_.push_back(symbol);
        used.insert(symbol);
        return plt_header_size_ + slot->second * plt_entry_size_;
    };
    for (const auto& library : shared_objects_) {
        // Executable definitions can interpose on a DSO's own references,
        // even when the DSO has no undefined symbol of that name.
        for (const auto& def : library.definitions) {
            const auto* symbol = find(def.name);
            if (symbol && exported(*symbol) && def.visibility == elf::stv_default)
                used.insert(symbol);
        }
        for (const auto& ref : library.references) {
            const auto* symbol = find(ref.name);
            if (symbol && exported(*symbol) && (!symbol->section || symbol->section->included()))
                used.insert(symbol);
        }
    }
    for (auto* section : sections) {
        if (!section->alloc()) continue;
        for (auto& reloc : section->relocations) {
            const auto original = reloc;
            const auto index = reloc.symbol.value;
            auto* symbol = regular(*section, reloc);
            const auto found = symbol ? shared_definition(*symbol) : SharedDefinition{};
            const bool preemptible = options_.shared && symbol && exported(*symbol) &&
                                     (symbol->other & 3u) == elf::stv_default;
            const bool imported = symbol && !symbol->defined() &&
                                  (symbol->other & 3u) == elf::stv_default &&
                                  (found || options_.shared || symbol->weak) && !symbol->hidden;
            if (imported && !found && !position_independent() && (arm32 || ppc || mips_abi || rv ? direct(reloc.type, *section) : direct_address(arm, reloc.type)))
                continue; // The static relocation uses zero for this undefined weak symbol.
            const bool dynamic = imported || preemptible;
            const auto type = found ? found.symbol->type : symbol && symbol->defined() ? symbol->type :
                              index ? section->file->symbols[index].type : elf::stt_notype;
            if (arm32) {
                const auto r = reloc.type;
                if (r == arm::None || r == arm::V4Bx) continue;
                if ((r == arm::TlsCall || r == arm::ThumbTlsCall || r == arm::TlsGotDesc ||
                     (dynamic && (r == arm::Abs32 || r == arm::Target1))) &&
                    (reloc.offset > section->data.size() || section->data.size() - reloc.offset < 4)) {
                    error(*section, reloc, "ARM dynamic relocation outside its input section");
                    continue;
                }
                if (r == arm::TlsLe && (options_.shared || imported)) {
                    error(*section, reloc, "local-exec TLS requires a definition in the executable");
                    continue;
                }
                if (r == arm::TlsCall || r == arm::ThumbTlsCall) {
                    if (!options_.shared && !dynamic) continue;
                    auto& stub = *runtime_.tlsdesc;
                    if (!stub.size) {
                        resize(stub, 12);
                        fmt.put(stub.data, 0, 0xe08e0000, 4); // add r0, lr, r0
                        fmt.put(stub.data, 4, 0xe5901004, 4); // ldr r1, [r0, #4]
                        fmt.put(stub.data, 8, 0xe12fff11, 4); // bx r1
                    }
                    const bool thumb = r == arm::ThumbTlsCall;
                    arm::write_word(std::span(section->data).subspan(reloc.offset, 4), thumb ? 0xfffef7ffU : 0xebfffffeU);
                    retarget(*section->file, reloc, stub, 0, thumb ? arm::ThumbCall : arm::Call);
                    continue;
                }
            }
            if (mips_abi) {
                using namespace mips;
                const auto r = reloc.type;
                if (r == r_mips_none || (r & 255) == r_mips_gprel16 || (symbol && target_->implicit_symbol(symbol->name))) continue;
                const bool tls = slot_reference(r, object_.machine).has_value();
                if (!tls) {
                    if (!dynamic) continue;
                    if (r == r_mips_jalr) {
                        // A preemptible call must keep the indirect transfer.
                        reloc.type = r_mips_none;
                        continue;
                    }
                    if (r == r_mips_got16 || r == r_mips_call16 || r == r_mips_got_disp ||
                        r == r_mips_got_hi16 || r == r_mips_got_lo16 ||
                        r == r_mips_call_hi16 || r == r_mips_call_lo16) {
                        used.insert(symbol);
                        runtime_fixups_.push_back({section, original, runtime_.gotplt, 0});
                        reloc.type = r_mips_none;
                    } else if (r == target_->absolute_relocation() || r == target_->relative_relocation()) {
                        if (reloc.offset > section->data.size() || section->data.size() - reloc.offset < word) {
                            error(*section, reloc, "MIPS relocation outside its input section");
                            continue;
                        }
                        const auto bytes = std::span(section->data).subspan(reloc.offset, word);
                        auto a = reloc.addend;
                        if (!section->rela) {
                            std::uint64_t field = 0;
                            for (unsigned i = 0; i < word; ++i)
                                field = (field << 8) | bytes[fmt.big ? i : word - i - 1];
                            a = static_cast<std::int64_t>(field);
                        }
                        used.insert(symbol);
                        runtime_relocations_.push_back({section, reloc.offset, target_->relative_relocation(), symbol, a});
                        reloc.type = r_mips_none;
                    } else if (section->name != ".eh_frame")
                        error(*section, reloc, "MIPS relocation " + std::to_string(r) +
                                               " cannot bind dynamically to '" + symbol->name + "'");
                    continue;
                }
            }
            if (ppc && reloc.type == r_ppc_tls) {
                reloc.type = r_ppc_none; // Marker on the TP addition.
                continue;
            }
            if (arm || arm32 || ppc || mips_abi || rv) {
                if (arm && reloc.type == arm_tlsdesc_call) {
                    reloc.type = r_aarch64_none;
                    continue;
                }
                if (((arm && arm_local_exec(reloc.type)) ||
                     (rv && reloc.type >= riscv::TpHi && reloc.type <= riscv::TpAdd)) &&
                    (options_.shared || imported)) {
                    error(*section, reloc, "local-exec TLS requires a definition in the executable");
                    continue;
                }
                if (ppc && reloc.type >= r_ppc_tprel16 && reloc.type <= r_ppc_tprel16_ha &&
                    (options_.shared || imported)) {
                    error(*section, reloc, "local-exec TLS requires a definition in the executable");
                    continue;
                }
                const auto got = slot_reference(reloc.type, object_.machine);
                if ((arm32 || ppc) && got && !options_.shared && !dynamic &&
                    (got->kind == SlotKind::Descriptor || got->kind == SlotKind::InitialExec))
                    continue; // The static linker resolves these to TP offsets.
                if (got && symbol && !symbol->defined() && !dynamic && got->kind != SlotKind::LocalDynamic)
                    continue; // Keep the reference for the undefined-symbol check.
                if (got && (dynamic || got->kind != SlotKind::Address)) {
                    const bool ld = got->kind == SlotKind::LocalDynamic;
                    const void* owner = ld ? nullptr : symbol ? static_cast<const void*>(symbol) : section->file;
                    const auto [slot, added] = slot_indices.try_emplace(
                        {owner, symbol || ld ? 0 : index, got->kind}, runtime_.got->size);
                    const auto offset = slot->second;
                    const auto* lookup = dynamic && !ld ? symbol : nullptr;
                    if (lookup) used.insert(lookup);
                    if (added) {
                        using Kind = SlotKind;
                        if (got->kind == Kind::GlobalDynamic || ld) {
                            resize(*runtime_.got, offset + 2 * word);
                            runtime_relocations_.push_back({runtime_.got, offset, types.module, lookup});
                            if (!ld) runtime_relocations_.push_back({runtime_.got, offset + word, types.dtp_offset,
                                lookup, 0, lookup ? nullptr : section->file, index});
                        } else {
                            const auto reloc_type = got->kind == Kind::Address ? types.address :
                                got->kind == Kind::InitialExec ? types.tp_offset : types.descriptor;
                            resize(*runtime_.got, offset + (got->kind == Kind::Descriptor ? 2 : 1) * word);
                            static_tls_ |= got->kind == Kind::InitialExec;
                            runtime_relocations_.push_back({runtime_.got, offset, reloc_type, lookup,
                                                            0, lookup ? nullptr : section->file, index});
                        }
                    }
                    if (arm32 && got->kind == SlotKind::Descriptor) {
                        // The literal counts from the call. The stub adds LR,
                        // which includes the Thumb state bit.
                        auto field = std::span(section->data).subspan(reloc.offset, 4);
                        const auto addend = arm::read_word(field);
                        arm::write_word(field, addend - 4 - 2 * (addend & 1));
                    }
                    if (ppc || mips_abi) {
                        runtime_fixups_.push_back({section, original, runtime_.got, offset});
                        reloc.type = got->relocation;
                    } else retarget(*section->file, reloc, *runtime_.got, offset, got->relocation);
                } else if (dynamic) {
                    const auto r = reloc.type;
                    const bool branch = rv ?
                        r == riscv::Call || r == riscv::CallPlt || r == riscv::Jal || r == riscv::Plt32 :
                        ppc ? r == r_ppc_rel24 || r == r_ppc_pltrel24 :
                        arm32 ?
                        r == arm::Call || r == arm::ThumbCall || r == arm::Jump24 || r == arm::ThumbJump24 ||
                        r == arm::Pc24 || r == arm::Plt32 :
                        r == r_aarch64_call26 || r == r_aarch64_jump26 || r == arm_plt32;
                    if (branch || (direct(r, *section) && function(type))) {
                        const auto offset = plt_offset(symbol);
                        if (found && !position_independent() && direct(reloc.type, *section))
                            canonical_plt.try_emplace(symbol, offset);
                        retarget(*section->file, reloc, *runtime_.plt, offset, reloc.type);
                    } else if (rv ? r == target_->absolute_relocation() :
                               ppc ? r == r_ppc_addr32 || r == r_ppc_uaddr32 :
                               arm32 ? r == arm::Abs32 || r == arm::Target1 : r == r_aarch64_abs64) {
                        used.insert(symbol);
                        const auto addend = arm32 ? arm::read_word(std::span(section->data).subspan(reloc.offset, 4))
                                                  : reloc.addend;
                        runtime_relocations_.push_back({section, reloc.offset,
                            ppc || rv ? r : arm32 ? unsigned(arm::Abs32) : r_aarch64_abs64, symbol, addend});
                        reloc.type = r_aarch64_none;
                    } else if (r != r_aarch64_none && !(arm32 && r == arm::Prel31) && section->name != ".eh_frame") {
                        error(*section, reloc, "relocation " + std::to_string(reloc.type) +
                                               " cannot bind dynamically to '" + symbol->name + "'");
                    }
                }
                continue;
            }
            const auto fix = [&](const InputSection* destination, std::uint64_t offset) {
                runtime_fixups_.push_back({section, original, destination, offset});
                reloc.type = r_x86_64_none;
            };
            if (reloc.type == r_x86_64_tlsdesc_call) {
                reloc.type = r_x86_64_none;
                continue;
            }
            if (reloc.type == r_x86_64_dtpoff32 || reloc.type == r_x86_64_dtpoff64) {
                if (imported) {
                    if (reloc.type == r_x86_64_dtpoff64) {
                        used.insert(symbol);
                        runtime_relocations_.push_back({section, reloc.offset, r_x86_64_dtpoff64, symbol, reloc.addend});
                        reloc.type = r_x86_64_none;
                    } else error(*section, reloc, "32-bit TLS module offset requires a local definition");
                } else fix(nullptr, 0);
                continue;
            }
            if ((reloc.type == r_x86_64_tpoff32 || reloc.type == r_x86_64_tpoff64) &&
                (options_.shared || imported)) {
                error(*section, reloc, "local-exec TLS requires a definition in the executable");
                continue;
            }

            const bool gd = reloc.type == r_x86_64_tlsgd;
            const bool ld = reloc.type == r_x86_64_tlsld;
            const bool ie = reloc.type == r_x86_64_gottpoff;
            const bool desc = reloc.type == r_x86_64_gotpc32_tlsdesc;
            const bool got = dynamic && got_reference(reloc.type);
            if (gd || ld || ie || desc || got) {
                const void* key = ld ? nullptr : symbol ? static_cast<const void*>(symbol) :
                                  index ? &section->file->symbols[index] : nullptr;
                const auto kind = got ? r_x86_64_gotpcrel : reloc.type;
                const auto [slot, added] = got_indices.try_emplace({key, kind}, runtime_.got->size);
                auto* lookup = dynamic && !ld ? symbol : nullptr;
                if (lookup) used.insert(lookup);
                const auto offset = slot->second;
                if (added) {
                    resize(*runtime_.got, offset + ((gd || ld || desc) ? 16 : 8));
                    if (got) runtime_relocations_.push_back({runtime_.got, offset, glob_dat, lookup});
                    if (gd || ld) {
                        runtime_relocations_.push_back({runtime_.got, offset, dtpmod64, lookup});
                        if (gd) runtime_relocations_.push_back({runtime_.got, offset + 8, r_x86_64_dtpoff64,
                                                               lookup, 0, lookup ? nullptr : section->file, index});
                    }
                    if (ie || desc) {
                        static_tls_ |= ie;
                        runtime_relocations_.push_back({runtime_.got, offset, ie ? r_x86_64_tpoff64 : tlsdesc,
                                                       lookup, 0, lookup ? nullptr : section->file, index});
                    }
                }
                fix(runtime_.got, offset);
                continue;
            }
            if (!dynamic || reloc.type == r_x86_64_none) continue;

            if (reloc.type == r_x86_64_plt32 || reloc.type == r_x86_64_pltoff64 ||
                (direct(reloc.type, *section) && function(type))) {
                const auto offset = plt_offset(symbol);
                if (found && !position_independent() && direct_reference(reloc.type))
                    canonical_plt.try_emplace(symbol, offset);
                fix(runtime_.plt, offset);
            } else if (reloc.type == r_x86_64_64) {
                used.insert(symbol);
                runtime_relocations_.push_back({section, reloc.offset, r_x86_64_64, symbol, reloc.addend});
                reloc.type = r_x86_64_none;
            } else if (reloc.type == r_x86_64_size32 || reloc.type == r_x86_64_size64) {
                if (found) symbol->size = found.symbol->size;
            } else if (section->name != ".eh_frame") {
                error(*section, reloc, "relocation " + std::to_string(reloc.type) +
                                       " cannot bind dynamically to '" + symbol->name + "'");
            }
        }
    }
    if (diagnostics_.errors()) return false;

    if (!plt_symbols_.empty()) {
        resize(*runtime_.plt, plt_header_size_ + plt_symbols_.size() * plt_entry_size_);
        if (arm) runtime_.plt->entry_size = plt_entry_size_;
        resize(*runtime_.gotplt, (plt_symbols_.size() + (ppc ? 0 : rv ? 2 : 3)) * word);
        resize(*runtime_.relplt, plt_symbols_.size() * fmt.reloc_size);
    }

    assembler::StringTable strings;
    std::set<const SharedObject*> required_dependencies;
    for (const auto* symbol : used) {
        if (symbol->weak) continue;
        const auto copy = copy_definitions_.find(symbol);
        const auto provider = copy == copy_definitions_.end() ? shared_definition(*symbol) : copy->second;
        if (provider && !provider.file->direct) required_dependencies.insert(provider.file);
    }
    for (const auto& library : shared_objects_) {
        if (library.direct || required_dependencies.contains(&library))
            needed_offsets_.push_back(strings.add(library.name));
    }
    if (options_.shared && options_.soname) soname_offset_ = strings.add(*options_.soname);
    if (!options_.run_paths.empty()) {
        std::string search = options_.run_paths.front();
        for (std::size_t i = 1; i < options_.run_paths.size(); ++i) search += ":" + options_.run_paths[i];
        path_offset_ = strings.add(search);
    }
    for (const auto& symbol : symbols_) {
        if (!symbol.defined() && used.contains(&symbol) && !canonical_plt.contains(&symbol)) {
            const auto found = shared_definition(symbol);
            runtime_symbols_.push_back({&symbol, found, strings.add(base_name(symbol.name))});
        }
    }
    const auto first_defined = runtime_symbols_.size() + 1;
    for (const auto& symbol : symbols_) {
        const auto copy = copy_definitions_.find(&symbol);
        if (copy != copy_definitions_.end()) {
            runtime_symbols_.push_back({&symbol, copy->second, strings.add(base_name(symbol.name)), 1, true});
        } else if (const auto plt = canonical_plt.find(&symbol); plt != canonical_plt.end()) {
            runtime_symbols_.push_back({&symbol, shared_definition(symbol), strings.add(base_name(symbol.name)),
                                        1, false, plt->second});
        } else if (exported(symbol) && (options_.shared || options_.export_dynamic || used.contains(&symbol)) &&
                   (!symbol.section || symbol.section->included())) {
            const auto version = defined_versions_.find(&symbol);
            runtime_symbols_.push_back({&symbol, {}, strings.add(symbol.name),
                                        version == defined_versions_.end() ? std::uint16_t{1} : version->second, true});
        }
    }

    assembler::ByteWriter verdef(fmt.big), verneed(fmt.big), versym(fmt.big);
    unsigned next_version = 2;
    if (!version_nodes_.empty() && !version_nodes_.front().name.empty()) {
        const auto define = [&](const std::string& name, const std::vector<std::string>& parents,
                                bool base, bool last) {
            verdef.u16(1);                               // vd_version
            verdef.u16(base ? 1 : 0);                    // vd_flags
            verdef.u16(base ? 1 : next_version++);       // vd_ndx
            verdef.u16(1 + parents.size());              // vd_cnt
            verdef.u32(elf_hash(name));                  // vd_hash
            verdef.u32(20);                              // vd_aux
            verdef.u32(last ? 0 : 28 + 8 * parents.size()); // vd_next
            verdef.u32(strings.add(name));
            verdef.u32(parents.empty() ? 0 : 8);
            for (auto parent = parents.rbegin(); parent != parents.rend(); ++parent) {
                verdef.u32(strings.add(*parent));
                verdef.u32(parent + 1 == parents.rend() ? 0 : 8);
            }
            ++runtime_.definition_count;
        };
        define(options_.soname.value_or(options_.output.filename().string()), {}, true, false);
        for (const auto& node : version_nodes_)
            define(node.name, node.parents, false, &node == &version_nodes_.back());
    }

    std::size_t last_verneed = 0;
    for (const auto& library : shared_objects_) {
        std::map<std::string_view, unsigned> versions;
        for (auto& item : runtime_symbols_) {
            const auto provider = item.provider;
            if (provider.file != &library || provider.symbol->version.empty()) continue;
            const auto [ver, added] = versions.try_emplace(provider.symbol->version, next_version);
            if (added) ++next_version;
            if (ver->second >= 0x8000) {
                diagnostics_.command_error("too many dynamic symbol versions");
                return false;
            }
            item.version = static_cast<std::uint16_t>(ver->second);
        }
        if (versions.empty()) continue;
        last_verneed = verneed.size();
        verneed.u16(1);                         // vn_version
        verneed.u16(versions.size());           // vn_cnt
        verneed.u32(strings.add(library.name)); // vn_file
        verneed.u32(16);                        // vn_aux
        verneed.u32(16 + versions.size() * 16); // vn_next, cleared on the final record
        for (auto i = versions.begin(); i != versions.end(); ++i) {
            verneed.u32(elf_hash(i->first));     // vna_hash
            verneed.u16(0);                     // vna_flags
            verneed.u16(i->second);             // vna_other
            verneed.u32(strings.add(i->first)); // vna_name
            verneed.u32(std::next(i) == versions.end() ? 0 : 16); // vna_next
        }
        ++runtime_.requirement_count;
    }
    if (runtime_.requirement_count) fmt.put(verneed.data(), last_verneed + 12, 0, 4);
    const auto count = runtime_symbols_.size() + 1;
    const auto exports = count - first_defined;
    const auto gnu_buckets = std::max<std::size_t>(1, exports / 4);
    const auto dynamic_name = [](const RuntimeSymbol& item) -> std::string_view {
        return item.defined && !item.provider ? std::string_view(item.symbol->name) : base_name(item.symbol->name);
    };
    const auto bucket = [&](const RuntimeSymbol& item) {
        return gnu_hash(dynamic_name(item)) % gnu_buckets;
    };
    std::stable_sort(runtime_symbols_.begin() + static_cast<std::ptrdiff_t>(first_defined - 1),
                     runtime_symbols_.end(), [&](const auto& left, const auto& right) {
                         return bucket(left) < bucket(right);
                     });
    if (runtime_.definition_count || runtime_.requirement_count) {
        versym.u16(0);
        for (const auto& item : runtime_symbols_) versym.u16(item.version);
    }
    const auto fill = [](InputSection& section, auto data) {
        section.data = std::move(data);
        section.size = section.data.size();
    };
    fill(*runtime_.definitions, std::move(verdef.data()));
    fill(*runtime_.requirements, std::move(verneed.data()));
    fill(*runtime_.versions, std::move(versym.data()));
    fill(*dynamic_strings_, strings.data());

    // Allocate one contiguous global GOT suffix in .dynsym order. This
    // permits the normal GNU hash order without a MIPS translation table.
    if (mips_abi) {
        const auto* base = find("_GLOBAL_OFFSET_TABLE_");
        const auto header = base && base->section ? 0u : 2u;
        resize(*runtime_.gotplt, (count - 1 + header) * word);
        if (header) fmt.put(runtime_.gotplt->data, word, std::uint64_t{1} << (8 * word - 1), word);
    }
    resize(*dynamic_symbols_, count * fmt.symbol_size);
    resize(*dynamic_, (40 + needed_offsets_.size()) * dynamic_->entry_size);
    const auto sysv_buckets = std::max<std::size_t>(1, count / 4);
    std::vector<std::size_t> sysv_heads(sysv_buckets), gnu_heads(gnu_buckets);
    resize(*sysv_hash_, (2 + sysv_buckets + count) * 4);
    fmt.put(sysv_hash_->data, 0, sysv_buckets, 4);
    fmt.put(sysv_hash_->data, 4, count, 4);
    // Symbols visible to lookup, including canonical executable PLT
    // addresses, occupy a contiguous range per GNU hash bucket.
    constexpr unsigned shift = 6;
    std::vector<std::uint64_t> bloom(std::bit_ceil(std::max<std::size_t>(1, exports / 8)));
    const auto gnu_bucket_offset = 16 + bloom.size() * word;
    const auto chain_offset = gnu_bucket_offset + 4 * gnu_buckets;
    resize(*gnu_hash_, chain_offset + 4 * exports);
    fmt.put(gnu_hash_->data, 0, gnu_buckets, 4);
    fmt.put(gnu_hash_->data, 4, first_defined, 4);
    fmt.put(gnu_hash_->data, 8, bloom.size(), 4);
    fmt.put(gnu_hash_->data, 12, shift, 4);
    for (std::size_t index = count - 1; index > 0; --index) {
        const auto& item = runtime_symbols_[index - 1];
        runtime_symbol_indices_.emplace(item.symbol, static_cast<std::uint32_t>(index));
        const auto name = dynamic_name(item);
        auto& sysv_head = sysv_heads[elf_hash(name) % sysv_buckets];
        fmt.put(sysv_hash_->data, (2 + sysv_buckets + index) * 4, sysv_head, 4);
        sysv_head = index;
        if (index < first_defined) continue;
        const auto hash = gnu_hash(name);
        bloom[(hash / (word * 8)) % bloom.size()] |=
            (std::uint64_t{1} << (hash % (word * 8))) | (std::uint64_t{1} << ((hash >> shift) % (word * 8)));
        auto& gnu_head = gnu_heads[hash % gnu_buckets];
        fmt.put(gnu_hash_->data, chain_offset + (index - first_defined) * 4, (hash & ~1u) | (gnu_head == 0), 4);
        gnu_head = index;
    }
    for (std::size_t i = 0; i < bloom.size(); ++i) fmt.put(gnu_hash_->data, 16 + i * word, bloom[i], word);
    for (std::size_t i = 0; i < sysv_buckets; ++i) fmt.put(sysv_hash_->data, 8 + i * 4, sysv_heads[i], 4);
    for (std::size_t i = 0; i < gnu_buckets; ++i)
        fmt.put(gnu_hash_->data, gnu_bucket_offset + i * 4, gnu_heads[i], 4);
    return true;
}

void Link::write_runtime_sections() {
    if (diagnostics_.errors()) return;
    const DynamicFormat fmt(object_);
    const auto word = fmt.word;
    const bool arm = object_.machine == em_aarch64;
    const auto types = runtime_types(object_.machine, object_.elf64);
    const bool arm32 = object_.machine == arm::em_arm;
    const bool rv = object_.machine == riscv::em_riscv;
    const bool mips_abi = object_.machine == mips::em_mips;
    const bool ppc = object_.machine == em_ppc;
    emitted_sections();
    const auto present = [](const InputSection* section) {
        return section && section->included() && section->output && section->output->index;
    };
    for (const auto* section : {dynamic_, dynamic_strings_, dynamic_symbols_, sysv_hash_, gnu_hash_,
                                dynamic_relocations_, runtime_.interp, runtime_.plt, runtime_.got,
                                runtime_.gotplt, runtime_.relplt, runtime_.versions, runtime_.definitions,
                                runtime_.requirements, runtime_.copy}) {
        if (section && section->size && !present(section)) {
            diagnostics_.command_error("dynamic linking requires " + section->name);
            return;
        }
    }
    if (relatives_.size() != relative_count_) {
        diagnostics_.command_error("internal error: dynamic relative relocation count changed after layout");
        return;
    }
    const auto view = [](const InputSection& section) {
        return std::span(section.output->data).subspan(section.offset, section.size);
    };
    const auto address_of = [&](const InputSection& section) { return section_address(section, 0); };
    const auto tls_offset = [&](const InputFile& file, std::uint32_t index) {
        return symbol_value(file, index).value - tls_base().value_or(0);
    };
    const auto write_displacement = [&](const InputSection& section, std::uint64_t offset, std::uint64_t value,
                                        unsigned width, bool signed_field = true) {
        if (offset > section.size || width > section.size - offset || section.nobits() || section.output->nobits()) {
            diagnostics_.command_error(section.location(offset) + ": relocation lies outside its section contents");
        } else if (width == 4 && (signed_field ? !std::in_range<std::int32_t>(static_cast<std::int64_t>(value))
                                               : !std::in_range<std::uint32_t>(value))) {
            diagnostics_.command_error(section.location(offset) + ": dynamic relocation target is out of range");
        } else fmt.put(view(section), offset, value, width);
    };

    const auto* got_symbol = find("_GLOBAL_OFFSET_TABLE_");
    const auto got_base = got_symbol && got_symbol->section ? address_of(*got_symbol->section) : 0;
    for (const auto& fix : runtime_fixups_) {
        const auto& source = *fix.section;
        const auto& reloc = fix.relocation;
        const auto type = reloc.type;
        auto value = static_cast<std::uint64_t>(reloc.addend);
        if (mips_abi) {
            using namespace mips;
            auto addr = address_of(*fix.destination) + fix.offset;
            if (fix.destination == runtime_.gotplt) {
                const auto* symbol = source.file->symbols[reloc.symbol.value].global;
                addr += (runtime_symbol_indices_.at(symbol) - 1) * word;
            }
            const auto base = fix.base_offset ? address_of(*fix.destination) + *fix.base_offset : gp().value_or(0);
            const auto delta = static_cast<std::int32_t>(addr - base);
            const bool high = type == r_mips_got_hi16 || type == r_mips_call_hi16;
            if (!high && type != r_mips_got_lo16 && type != r_mips_call_lo16 &&
                !std::in_range<std::int16_t>(delta))
                diagnostics_.command_error(source.location(reloc.offset) + ": MIPS GOT offset out of range");
            if (reloc.offset > source.size || 4 > source.size - reloc.offset) {
                diagnostics_.command_error(source.location(reloc.offset) + ": truncated MIPS GOT reference");
                continue;
            }
            const auto bits = static_cast<std::uint32_t>(delta);
            write_displacement(source, reloc.offset + (fmt.big ? 2 : 0), high ? (bits + 0x8000) >> 16 : bits, 2);
            continue;
        }
        if (ppc) {
            value += address_of(*fix.destination) + fix.offset - got_base;
            if ((type == r_ppc_got16 || type == r_ppc_got_tprel16) &&
                !std::in_range<std::int16_t>(static_cast<std::int64_t>(value)))
                diagnostics_.command_error(source.location(reloc.offset) + ": PowerPC GOT offset out of range");
            if (type == r_ppc_got16_ha) value += 0x8000;
            if (type == r_ppc_got16_hi || type == r_ppc_got16_ha) value >>= 16;
            write_displacement(source, reloc.offset, value, 2);
            continue;
        }
        switch (type) {
        case r_x86_64_dtpoff32:
        case r_x86_64_dtpoff64:
            value += tls_offset(*source.file, reloc.symbol.value);
            break;
        case r_x86_64_got32:
        case r_x86_64_got64:
        case r_x86_64_pltoff64:
        case r_x86_64_gotoff64:
            value += address_of(*fix.destination) + fix.offset - got_base;
            break;
        case r_x86_64_32:
        case r_x86_64_32s:
            if (position_independent()) {
                diagnostics_.command_error(source.location(reloc.offset) +
                                           ": narrow absolute function address requires a non-PIE executable");
                continue;
            }
            value += address_of(*fix.destination) + fix.offset;
            break;
        default:
            value += address_of(*fix.destination) + fix.offset - (address(source) + reloc.offset);
            break;
        }
        const unsigned width = type == r_x86_64_pc64 || type == r_x86_64_dtpoff64 ||
                               type == r_x86_64_got64 || type == r_x86_64_gotpcrel64 ||
                               type == r_x86_64_pltoff64 || type == r_x86_64_gotoff64 ? 8 : 4;
        write_displacement(source, reloc.offset, value, width, type != r_x86_64_32);
    }

    const auto dynsym = view(*dynamic_symbols_);
    for (std::size_t index = 0; index < runtime_symbols_.size(); ++index) {
        const auto& item = runtime_symbols_[index];
        const auto& symbol = *item.symbol;
        const auto* shared = item.provider.symbol;
        const auto at = (index + 1) * fmt.symbol_size;
        const auto info = at + (word == 8 ? 4 : 12);
        const auto type = item.plt_offset ? elf::stt_func : item.defined ? symbol.type :
                          shared ? shared->type : symbol.type;
        const auto binding = symbol.weak ? elf::stb_weak : elf::stb_global;
        fmt.put(dynsym, at, item.name_offset, 4);
        fmt.put(dynsym, info, (unsigned(binding) << 4u) | type, 1);
        fmt.put(dynsym, info + 1, item.defined ? symbol.other & 3u : 0, 1);
        if (item.defined) {
            const auto section = symbol.section ? symbol.section->output->index : 0xfff1;
            auto value = symbol.section ? section_address(*symbol.section, symbol.value) : symbol.value;
            if (type == elf::stt_tls) value -= tls_base().value_or(0);
            fmt.put(dynsym, info + 2, section, 2);
            // A defined MIPS function whose GOT word differs from st_value
            // looks like a lazy stub to the runtime linker.
            if (mips_abi) {
                const auto header = target_->local_got_entries() ? 0u : 2u;
                fmt.put(view(*runtime_.gotplt), (index + header) * word, value, word);
            }
            fmt.put(dynsym, at + word, value, word);
            fmt.put(dynsym, at + 2 * word, symbol.size, word);
        } else if (item.plt_offset) fmt.put(dynsym, at + word, address_of(*runtime_.plt) + item.plt_offset, word);
    }

    const auto write_relocation = [&](std::span<std::uint8_t> bytes, std::uint64_t offset, std::uint64_t place,
                               std::uint32_t type, std::uint32_t symbol, std::uint64_t addend) {
        fmt.put(bytes, offset, place, word);
        fmt.put(bytes, offset + word, target_->relocation_info(symbol, type, object_.elf64), word);
        if (object_.rela) fmt.put(bytes, offset + 2 * word, addend, word);
    };
    if (!plt_symbols_.empty()) {
        const auto& plt = *runtime_.plt;
        const auto got = view(*runtime_.gotplt);
        const auto got_address = address_of(*runtime_.gotplt);
        const auto code = view(plt);
        const auto code_address = address_of(plt);
        const auto relocs = view(*runtime_.relplt);
        const auto displacement = [&](std::uint64_t at, std::uint64_t to) {
            write_displacement(plt, at, to - (code_address + at + 4), 4);
        };

        if (rv) fmt.put(got, 0, ~std::uint64_t{0}, word);
        else fmt.put(ppc ? view(*runtime_.got) : got, 0, address_of(*dynamic_), word);
        constexpr unsigned arm_bti_c = 0xd503245f, arm_nop = 0xd503201f;
        const bool arm_bti = arm && plt_entry_size_ == 24;
        const auto arm_jump = [&](std::uint64_t at, std::uint64_t slot) {
            if (!target_->indirect_plt().jump(code.subspan(at, 16), code_address + at, got_address + slot))
                diagnostics_.command_error(plt.location(at) + ": PLT slot is out of ADRP range");
        };
        // Secure PLT: .plt contains only writable addresses. Each .glink
        // entry uses the link register to find its slot, independent of the
        // caller's .got2 base. The lazy tail passes the RELA offset in r11.
        const auto ppc_pc = [&](std::uint64_t at, std::uint64_t target) {
            const auto delta = target - (code_address + at + 8);
            fmt.put(code, at, 0x7c0802a6, 4);      // mflr r0
            fmt.put(code, at + 4, 0x429f0005, 4);  // bcl 20,31,.+4
            fmt.put(code, at + 8, 0x7d8802a6, 4);  // mflr r12
            fmt.put(code, at + 12, 0x7c0803a6, 4); // mtlr r0
            fmt.put(code, at + 16, 0x3d8c0000 | (((delta + 0x8000) >> 16) & 65535), 4);
            return delta & 65535;
        };
        if (rv) {
            if (!riscv::plt(code, code_address, got_address, object_.elf64, true))
                diagnostics_.command_error(plt.location(0) + ": RISC-V GOT out of range");
        } else if (ppc) {
            const auto low = ppc_pc(0, address_of(*runtime_.got));
            fmt.put(code, 20, 0x398c0000 | low, 4); // addi r12,r12,lo
            fmt.put(code, 24, 0x800c0004, 4);       // lwz r0,4(r12)
            fmt.put(code, 28, 0x818c0008, 4);       // lwz r12,8(r12)
            fmt.put(code, 32, 0x7c0903a6, 4);       // mtctr r0
            fmt.put(code, 36, 0x4e800420, 4);       // bctr
        } else if (arm32) {
            fmt.put(code, 0, 0xe52de004, 4); // push {lr}
            fmt.put(code, 4, 0xe59fe004, 4); // ldr lr, [pc, #4]
            fmt.put(code, 8, 0xe08fe00e, 4); // add lr, pc, lr
            fmt.put(code, 12, 0xe5bef008, 4); // ldr pc, [lr, #8]!
            fmt.put(code, 16, got_address - code_address - 16, 4);
        } else if (arm) {
            for (std::uint64_t at = 0; at < code.size(); at += 4) fmt.put(code, at, arm_nop, 4);
            if (arm_bti) fmt.put(code, 0, arm_bti_c, 4);
            const unsigned start = arm_bti ? 4 : 0;
            fmt.put(code, start, 0xa9bf7bf0u, 4); // stp x16, x30, [sp, #-16]!
            arm_jump(start + 4, 16);
        } else {
            fmt.put(code, 0, 0x35ff, 2);       // pushq GOTPLT[1](%rip)
            displacement(2, got_address + 8);
            fmt.put(code, 6, 0x25ff, 2);       // jmp *GOTPLT[2](%rip)
            displacement(8, got_address + 16);
            fmt.put(code, 12, 0x00401f0f, 4);  // nop
        }
        for (std::size_t i = 0; i < plt_symbols_.size(); ++i) {
            const auto at = plt_header_size_ + i * plt_entry_size_;
            const auto slot = (i + (ppc ? 0 : rv ? 2 : 3)) * word;
            if (rv) {
                if (!riscv::plt(code.subspan(at), code_address + at, got_address + slot, object_.elf64, false))
                    diagnostics_.command_error(plt.location(at) + ": RISC-V PLT slot out of range");
                fmt.put(got, slot, code_address, word);
                write_relocation(relocs, i * fmt.reloc_size, got_address + slot, riscv::JumpSlot,
                                 runtime_symbol_indices_.at(plt_symbols_[i]), 0);
                continue;
            }
            if (ppc) {
                target_->indirect_plt().jump(code.subspan(at, 32), code_address + at, got_address + slot);
                const auto offset = i * fmt.reloc_size;
                fmt.put(code, at + 32, 0x3d600000 | (offset >> 16), 4);
                fmt.put(code, at + 36, 0x616b0000 | (offset & 65535), 4);
                fmt.put(code, at + 40, 0x48000000 | ((0 - at - 40) & 0x03fffffc), 4);
                fmt.put(got, slot, code_address + at + 32, word);
                write_relocation(relocs, offset, got_address + slot, r_ppc_jmp_slot,
                           runtime_symbol_indices_.at(plt_symbols_[i]), 0);
                continue;
            }
            if (arm32) {
                target_->indirect_plt().jump(code.subspan(at, 16), code_address + at, got_address + slot);
                fmt.put(got, slot, code_address, word);
                write_relocation(relocs, i * fmt.reloc_size, got_address + slot, arm::JumpSlot,
                           runtime_symbol_indices_.at(plt_symbols_[i]), 0);
                continue;
            }
            if (arm) {
                if (arm_bti) fmt.put(code, at, arm_bti_c, 4);
                arm_jump(at + (arm_bti ? 4 : 0), slot);
                fmt.put(got, slot, code_address, 8);
                write_relocation(relocs, i * fmt.reloc_size, got_address + slot, r_aarch64_jump_slot,
                           runtime_symbol_indices_.at(plt_symbols_[i]), 0);
                continue;
            }
            const bool ibt = plt_entry_size_ == 32;
            auto jump = at;
            auto lazy = at + 6;
            if (ibt) {
                constexpr std::uint32_t endbr64 = 0xfa1e0ff3;
                fmt.put(code, at, endbr64, 4);
                fmt.put(code, at + 16, endbr64, 4);
                std::fill_n(code.data() + at + 10, 6, 0x90);
                jump += 4;
                lazy = at + 20;
            }
            fmt.put(code, jump, 0x25ff, 2);  // jmp *slot(%rip)
            displacement(jump + 2, got_address + slot);
            fmt.put(code, lazy, 0x68, 1);
            fmt.put(code, lazy + 1, runtime_.relplt->offset / fmt.reloc_size + i, 4);
            fmt.put(code, lazy + 5, 0xe9, 1);
            displacement(lazy + 6, code_address);
            if (ibt) fmt.put(code, lazy + 10, 0x9066, 2);
            fmt.put(got, slot, code_address + (ibt ? at + 16 : lazy), 8);
            write_relocation(relocs, i * fmt.reloc_size, got_address + slot, jump_slot,
                       runtime_symbol_indices_.at(plt_symbols_[i]), 0);
        }
    }

    const auto relocs = dynamic_relocations_->size ? view(*dynamic_relocations_) : std::span<std::uint8_t>{};
    std::sort(relatives_.begin(), relatives_.end());
    std::uint64_t at = 0;
    for (const auto& [place, value] : relatives_) {
        write_relocation(relocs, at, place, target_->relative_relocation(), 0, value);
        at += fmt.reloc_size;
    }
    for (const auto& reloc : runtime_relocations_) {
        auto addend = static_cast<std::uint64_t>(reloc.addend);
        if (reloc.tls_file) addend += tls_offset(*reloc.tls_file, reloc.tls_index);
        const auto& section = *reloc.section;
        const unsigned width = reloc.type == types.descriptor ? 2 * word : word;
        const bool copy = reloc.type == types.copy;
        if (!copy &&
            (reloc.offset > section.size || width > section.size - reloc.offset)) {
            diagnostics_.command_error(section.location(reloc.offset) + ": dynamic relocation lies outside its section");
            continue;
        }
        if ((section.output->flags & elf::shf_write) == 0) {
            if (!options_.allow_textrel)
                diagnostics_.command_error(section.location(reloc.offset) +
                                           ": dynamic relocation in read-only section '" + section.output->name + "'");
            runtime_textrel_ = true;
        }
        if (!object_.rela && !copy && !section.nobits())
            fmt.put(view(section), reloc.offset, addend, word);
        write_relocation(relocs, at, address(section) + reloc.offset, reloc.type,
                   reloc.symbol ? runtime_symbol_indices_.at(reloc.symbol) : 0, addend);
        at += fmt.reloc_size;
    }

    const auto data = view(*dynamic_);
    at = 0;
    const auto tag = [&](std::uint64_t type, std::uint64_t value) {
        fmt.put(data, at, type, word);
        fmt.put(data, at + word, value, word);
        at += 2 * word;
    };
    for (const auto offset : needed_offsets_) tag(1, offset);       // DT_NEEDED
    if (options_.shared && options_.soname) tag(14, soname_offset_); // DT_SONAME
    if (!options_.run_paths.empty()) tag(options_.new_dtags ? 29 : 15, path_offset_);
    tag(4, address_of(*sysv_hash_));                  // DT_HASH
    tag(0x6ffffef5, address_of(*gnu_hash_));           // DT_GNU_HASH
    tag(5, address_of(*dynamic_strings_));            // DT_STRTAB
    tag(6, address_of(*dynamic_symbols_));            // DT_SYMTAB
    tag(10, dynamic_strings_->size);                  // DT_STRSZ
    tag(11, fmt.symbol_size);                         // DT_SYMENT
    if (arm32) tag(0x70000001, dynamic_symbols_->size / fmt.symbol_size); // DT_ARM_SYMTABSZ
    if (mips_abi) for (const auto& [type, value] : mips_tags()) tag(type, value);
    if (!options_.shared) tag(21, 0);                 // DT_DEBUG
    if (dynamic_relocations_->size) {
        tag(object_.rela ? 7 : 17, address_of(*dynamic_relocations_));    // DT_RELA
        tag(object_.rela ? 8 : 18, dynamic_relocations_->size);           // DT_RELASZ
        tag(object_.rela ? 9 : 19, fmt.reloc_size);                            // DT_RELAENT
        // MIPS processes R_MIPS_REL32 through the symbol-aware path.
        if (relative_count_ && !mips_abi) tag(object_.rela ? 0x6ffffff9 : 0x6ffffffa, relative_count_); // DT_RELACOUNT
    }
    if (const auto* relplt = output_named(runtime_.relplt->name); relplt && relplt->index && relplt->size) {
        if (runtime_.gotplt->size) tag(3, address_of(*runtime_.gotplt)); // DT_PLTGOT
        tag(23, relplt->address);                     // DT_JMPREL
        tag(2, relplt->size);                         // DT_PLTRELSZ
        tag(20, object_.rela ? 7 : 17);                                  // DT_PLTREL = DT_RELA
        if (ppc) tag(0x70000000, address_of(*runtime_.got)); // DT_PPC_GOT
        if (arm && plt_entry_size_ == 24) tag(0x70000001, 0); // DT_AARCH64_BTI_PLT
    }
    if (runtime_.versions->size) tag(0x6ffffff0, address_of(*runtime_.versions));
    if (runtime_.definition_count) {
        tag(0x6ffffffc, address_of(*runtime_.definitions)); // DT_VERDEF
        tag(0x6ffffffd, runtime_.definition_count);        // DT_VERDEFNUM
    }
    if (runtime_.requirement_count) {
        tag(0x6ffffffe, address_of(*runtime_.requirements)); // DT_VERNEED
        tag(0x6fffffff, runtime_.requirement_count);         // DT_VERNEEDNUM
    }
    const auto section_tag = [&](std::string_view name, unsigned addr_tag, unsigned size_tag) {
        if (const auto* section = output_named(name); section && section->index && section->size) {
            tag(addr_tag, section->address);
            if (size_tag) tag(size_tag, section->size);
        }
    };
    section_tag(".init", 12, 0);
    section_tag(".fini", 13, 0);
    if (!options_.shared) section_tag(".preinit_array", 32, 33);
    section_tag(".init_array", 25, 27);
    section_tag(".fini_array", 26, 28);
    if (runtime_textrel_) tag(22, 0);                  // DT_TEXTREL
    const unsigned flags = (runtime_textrel_ ? 4u : 0u) | (options_.bind_now ? 8u : 0u) |
                           (options_.shared && static_tls_ ? 16u : 0u);
    if (flags) tag(30, flags);                        // DT_FLAGS
    const unsigned flags_1 = (options_.pie ? 0x08000000u : 0u) | (options_.bind_now ? 1u : 0u);
    if (flags_1) tag(0x6ffffffb, flags_1);            // DT_FLAGS_1
    tag(0, 0);                                       // DT_NULL
}

} // namespace cross::linker
