// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "assembler/assembler.hpp"
#include "common/block_profile.hpp"
#include "common/diagnostic.hpp"
#include "common/probe_map.hpp"

#include <numeric>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross::linker {

// The link engine reads objects, archives, binary data and symbol files.
// A script lays out the result. Relocation semantics, header flags and
// special sections belong to a Target.

namespace elf = assembler::elf;

struct InputFile;
struct OutputSection;
struct Symbol;

// Output format choices beyond the class and byte order: GNU ld's
// "traditional" formats (the `ts` emulations and `trad` formats).
struct OutputFormat {
    bool traditional{};
    std::uint32_t required_flags{};
};

struct InputSection {
    InputFile* file{};
    std::string name;
    std::string image_group;
    std::vector<std::string> source_names;
    std::uint32_t type{elf::sht_progbits};
    std::uint64_t flags{};
    std::uint64_t alignment{1};
    std::uint64_t entry_size{};
    std::vector<std::uint8_t> data;
    std::uint64_t size{};
    // The relocations that apply to this section, in file order. MIPS ELF64
    // packs up to three types into `type`, the first in the low byte.
    std::vector<assembler::Relocation> relocations;
    std::uint32_t characteristics{}; // Input COFF flags for partial links.
    bool rela{};
    std::vector<sample::BlockRange> block_profile;
    // SHF_LINK_ORDER metadata follows this section through COMDAT
    // selection and garbage collection.
    std::vector<InputSection*> dependents;
    // Placement.
    OutputSection* output{};
    std::uint64_t offset{};
    bool live{true};
    bool collected{};
    // A COMDAT duplicate, a /DISCARD/ match, or a section a target merged
    // into another.
    bool discarded{};
    // Local references to the selected copy of a COFF COMDAT.
    InputSection* replacement{};
    bool keep{};
    // Precedes the other sections that its script statement collects, and
    // keeps their output section even when all are empty.
    bool first{};
    std::optional<std::uint32_t> group;
    // A merged SHF_MERGE section: the group's first section, which holds
    // the merged contents, and each piece's input offset and offset there.
    InputSection* merged{};
    // A discarded section whose contents a target merged into this one.
    InputSection* combined{};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pieces;
    std::uint64_t input_address{};
    std::vector<sample::ProbePart> probe_parts;

    [[nodiscard]] bool nobits() const { return type == elf::sht_nobits; }
    [[nodiscard]] bool alloc() const { return (flags & elf::shf_alloc) != 0; }
    [[nodiscard]] bool included() const { return live && !discarded; }
    // "file:(section+0xOFFSET)", for diagnostics.
    [[nodiscard]] std::string location(std::uint64_t offset) const;
};

struct FileSymbol {
    std::string name;
    std::uint64_t value{};
    std::uint64_t size{};
    std::uint8_t type{};
    std::uint8_t binding{};
    std::uint8_t other{};
    std::uint32_t shndx{};
    // The global symbol of a non-local file symbol.
    Symbol* global{};
    std::string source_name{};
    bool indirect{};
    std::uint8_t weak_search{};
    std::uint32_t weak_default{}; // COFF weak external's fallback symbol index.
    [[nodiscard]] std::string_view source() const { return source_name.empty() ? name : source_name; }
    [[nodiscard]] bool named_definition() const {
        return shndx && !name.empty() && type != elf::stt_section && type != elf::stt_file;
    }
};

struct Group {
    std::string signature;
    // The signature's index in the file's symbol table.
    std::uint32_t symbol{};
    bool comdat{};
    std::vector<std::uint32_t> members;
    // For COFF the first member leads the associative sections.
    std::uint8_t selection{};
};

struct InputFile {
    // The path as given, and for an archive member the member name.
    std::string path;
    std::string member;
    assembler::ObjectInfo object;
    std::uint32_t input_id{}; // Opening order, including archives and their members.
    std::uint32_t flags{};
    std::uint32_t timestamp{};
    std::vector<std::pair<std::string, std::uint32_t>> common_alignments;
    std::vector<std::string> directives;
    // Indexed like the file's section headers; null where no section is
    // linked (string tables, relocations, groups).
    std::vector<std::unique_ptr<InputSection>> sections;
    std::vector<FileSymbol> symbols;
    std::vector<Group> groups;
    bool has_image_groups{};
    std::string fallback_group;
    std::vector<std::string> image_groups;
    // A raw binary file, which has no header flags, and a file read only
    // for its symbol addresses.
    bool raw{};
    bool just_symbols{};
    bool cross_compiled{};
    // The file's .note.GNU-stack, and whether it asks for an executable
    // stack.
    bool stack_note{};
    bool executable_stack{};
    // MIPS: the gp value the object was assembled with.
    std::int64_t gp0{};
    [[nodiscard]] std::string name() const {
        return member.empty() ? path : path + "(" + member + ")";
    }
};

struct Symbol {
    enum class Kind : std::uint8_t { Undefined, Defined, Common, Lazy };
    std::string name;
    std::string source_name;
    Kind kind{Kind::Undefined};
    bool weak{};
    // A definition in an input section, at `value` within it; absolute when
    // `section` is null and `output` is null.
    InputSection* section{};
    // A linker-script definition inside an output section: `value` is then
    // the absolute address and `output` gives the symbol's section index.
    // With `absolute`, the value counts as absolute in expressions and
    // `output` only gives the index (a symbol assigned from `.` outside
    // output sections).
    OutputSection* output{};
    bool absolute{};
    std::uint64_t value{};
    std::uint64_t size{};
    std::uint64_t common_alignment{};
    std::uint8_t type{elf::stt_notype};
    std::uint8_t other{};
    // The defining file, or for an undefined symbol the first referencing
    // one; for a lazy symbol the archive member's index.
    InputFile* file{};
    std::size_t archive{};
    std::size_t member{};
    // The input-section name of a common symbol's storage, such as COMMON,
    // and the section index the object gave it.
    std::string_view common_section;
    std::uint32_t common_index{};
    bool script{};
    bool script_value_known{};
    std::uint32_t imported_section{}; // Original section index in a symbols-only input, or zero.
    bool referenced{};
    bool forced_undefined{}; // -u or EXTERN
    bool hidden{};
    [[nodiscard]] std::string_view source() const { return source_name.empty() ? name : source_name; }
    [[nodiscard]] bool defined() const {
        return kind == Kind::Defined || kind == Kind::Common;
    }
};

struct Fixup {
    std::uint64_t offset{};
    unsigned width{};
    std::optional<std::uint64_t> target;
    // Nonzero for a target relocation retained for the loader.
    std::uint32_t relocation{};
    const OutputSection* destination{};
    // Offset of a companion relocation in this output section, if any.
    std::optional<std::uint64_t> partner{};
    // A loader must replace the address of this cell by its contents.
    std::optional<std::uint64_t> cell{};
};

struct OutputSection {
    std::string name;
    std::string image;
    std::optional<std::string> format_name;
    std::vector<Fixup> fixups;
    std::uint32_t type{elf::sht_progbits};
    std::uint64_t flags{};
    std::uint64_t alignment{1};
    std::uint64_t entry_size{};
    std::uint64_t address{};
    std::uint64_t load_address{};
    bool explicit_image_load{};
    std::uint64_t size{};
    std::vector<InputSection*> sections;
    std::uint32_t index{};
    std::uint64_t offset{};
    std::vector<std::uint8_t> data;
    [[nodiscard]] bool nobits() const { return type == elf::sht_nobits; }
    [[nodiscard]] bool alloc() const { return (flags & elf::shf_alloc) != 0; }
    [[nodiscard]] std::uint64_t elf_alignment() const { return std::gcd(address, alignment); }
};

// What a relocation sees of its symbol.
struct SymbolValue {
    std::uint64_t value{};
    std::string_view name;
    // An undefined weak symbol, which resolves to zero.
    bool undefined{};
    bool local{};
    bool section{};
    // A symbol in a removed section, referenced from a non-allocated one.
    bool removed{};
    // A defined symbol whose value does not move with the image (SHN_ABS in
    // the output).
    bool absolute{};
    bool unplaced{};
    bool indirect{};
    // A section symbol of a merged section, whose addend RelocationContext::
    // merged maps.
    const InputSection* merge{};
    const OutputSection* output{};
    std::uint8_t other{};
};

struct RuntimeRelocation {
    const InputSection* section;
    std::uint64_t offset;
    std::uint32_t type;
    const Symbol* symbol{};
    std::int64_t addend{};
    const InputFile* tls_file{};
    std::uint32_t tls_index{};
};
struct RuntimeFixup {
    const InputSection* section;
    assembler::Relocation relocation;
    const InputSection* destination;
    std::uint64_t offset;
    std::optional<std::uint64_t> base_offset{};
};

class RelocationContext {
public:
    virtual ~RelocationContext() = default;
    [[nodiscard]] virtual SymbolValue symbol(std::uint32_t index) const = 0;
    // The address of an offset within the section being relocated.
    [[nodiscard]] virtual std::uint64_t place(std::uint64_t offset) const = 0;
    [[nodiscard]] virtual std::optional<std::uint64_t> image_base() const = 0;
    // The address of a defined global symbol, such as MIPS _gp.
    [[nodiscard]] virtual std::optional<std::uint64_t> symbol_address(std::string_view name) const = 0;
    // The start of the TLS segment, or nullopt without one, and its
    // alignment.
    [[nodiscard]] virtual std::optional<std::uint64_t> tls_base() const = 0;
    [[nodiscard]] virtual std::uint64_t tls_alignment() const = 0;
    // One past the TLS block, including zero-initialized storage.
    [[nodiscard]] virtual std::uint64_t tls_end() const = 0;
    // Whether the output is a position-independent executable, where an
    // address that moves with the image needs a relative dynamic relocation.
    [[nodiscard]] virtual bool position_independent() const = 0;
    // Records the relative dynamic relocation of the address-sized field at
    // an offset in the section, which holds `value` at the linked addresses;
    // `what` names the relocation for a diagnostic.
    virtual void relative(std::uint64_t offset, std::uint64_t value, std::string_view what) const = 0;
    // Report fields whose values depend on the image base or on the
    // address of the field itself.
    virtual void absolute(std::uint64_t offset, unsigned width, const SymbolValue& symbol,
                          std::uint64_t value) const = 0;
    virtual void retain(std::uint64_t offset, unsigned width, std::uint32_t relocation,
                        const SymbolValue& symbol, std::uint64_t target,
                        std::optional<std::uint64_t> partner = {}) const = 0;
    virtual void pc_relative(std::uint64_t offset) const = 0;
    // The address of an offset within a merged section.
    [[nodiscard]] virtual std::uint64_t merged(const InputSection& section,
                                               std::uint64_t offset) const = 0;
    [[nodiscard]] virtual const InputSection& section() const = 0;
    // What an absolute or DTP-relative field of this section holds when its
    // symbol is in a removed section, or nullopt for the target's own value.
    [[nodiscard]] virtual std::optional<std::uint64_t> tombstone() const = 0;
    virtual void error(std::uint64_t offset, std::string_view message) const = 0;
    virtual void warning(std::uint64_t offset, std::string_view message) const = 0;
};

// The relocation view of an included section, with the current addresses.
using ContextFactory = std::function<std::unique_ptr<RelocationContext>(const InputSection&)>;
// Places a section that a target creates right after an included input
// section, in the same output section.
using Insert = std::function<void(InputSection& after, std::unique_ptr<InputSection> section)>;

// What a link writes.
enum class OutputKind : std::uint8_t { Executable, PositionIndependent, Relocatable };

// A COFF field decoded into the target's ordinary relocation vocabulary.
struct CoffRelocation {
    std::uint32_t type;
    unsigned width;
    int bias{};
};

class Target {
public:
    virtual void set_gnu_features(std::uint32_t) {}
    virtual ~Target() = default;
    // Checks one input object against the output and merges its header
    // flags; false after a diagnostic.
    virtual bool add_object(const InputFile& file, Diagnostics& diagnostics) = 0;
    [[nodiscard]] virtual std::uint32_t output_flags() const = 0;
    [[nodiscard]] virtual std::uint8_t definition_other(std::uint8_t visibility,
                                                         std::uint8_t) const {
        return visibility;
    }
    [[nodiscard]] virtual std::uint64_t entry_address(std::uint64_t address, std::uint8_t) const {
        return address;
    }
    // Maps show where an instruction lies, even on targets with tagged function pointers.
    [[nodiscard]] virtual std::uint64_t map_address(std::uint64_t address, std::uint8_t) const {
        return address;
    }
    [[nodiscard]] virtual std::optional<CoffRelocation> coff_relocation(std::uint16_t) const { return {}; }
    virtual void import_thunk(InputSection&, assembler::SymbolId) const {}
    // An address-sized absolute data relocation for group metadata.
    [[nodiscard]] virtual std::uint32_t absolute_relocation() const = 0;
    [[nodiscard]] virtual std::uint64_t page_size() const = 0;
    virtual std::uint32_t common_index(const FileSymbol& symbol, const OutputFormat&,
                                       unsigned /*limit*/) const { return symbol.shndx; }
    // Special symbol sections, such as MIPS small common (SHN_MIPS_SCOMMON):
    // the input-section name of a common symbol with this index, or empty.
    [[nodiscard]] virtual std::string_view common_section(std::uint32_t shndx) const = 0;
    // Whether a section index names an undefined symbol.
    [[nodiscard]] virtual bool undefined_index(std::uint32_t shndx) const = 0;
    // Drops the records of a section that describe code its file does not
    // contribute, such as MIPS .pdr entries of discarded functions;
    // `foreign` tells whether a symbol is such code.
    virtual void prune(InputSection& section,
                       const std::function<bool(std::uint32_t symbol)>& foreign) const = 0;
    // Merges the target's register-usage and ABI sections of all live inputs
    // into the first of each kind, discarding the rest.
    virtual void merge_sections(std::span<InputSection* const> sections,
                                Diagnostics& diagnostics) = 0;
    // Records the final gp in the merged sections that carry it.
    virtual void finish_sections(std::optional<std::uint64_t> gp) = 0;
    // The program headers the target adds ahead of the loadable segments,
    // each with the output section it describes, in order.
    [[nodiscard]] virtual std::vector<std::pair<std::uint32_t, OutputSection*>> extra_segments(
        std::span<OutputSection* const> sections) const = 0;
    // Applies a section's relocations to `bytes`, its copy in the output.
    virtual void relocate(const RelocationContext& context,
                          std::span<std::uint8_t> bytes) const = 0;
    // Input sections the linker creates for the relocations of the included
    // sections, such as the MIPS GOT, before placement. Each names the file
    // it belongs to; the link keeps them.
    virtual std::vector<std::unique_ptr<InputSection>> create_sections(
        std::span<InputSection* const> /*sections*/) {
        return {};
    }
    // The target supplies the jump through a slot and its IRELATIVE type.
    struct IndirectPlt {
        unsigned relocation{}, size{}, alignment{};
        bool (*jump)(std::span<std::uint8_t> code, std::uint64_t pc, std::uint64_t slot){};
    };
    virtual IndirectPlt indirect_plt() const { return {}; }
    virtual bool address_reference(std::uint32_t type) const { return type != 0; }
    // Symbols in created sections, such as MIPS _GLOBAL_OFFSET_TABLE_,
    // which the link defines hidden unless an input defines them.
    struct CreatedSymbol {
        std::string name;
        InputSection* section{};
        std::uint64_t offset{};
    };
    [[nodiscard]] virtual std::vector<CreatedSymbol> created_symbols() const { return {}; }
    // Rewrites static TLS sequences and consumes their resolver references
    // before the link checks for undefined symbols.
    virtual void relax_tls(InputSection&, Diagnostics&) const {}
    // Sizes the created sections for the sections that remain included.
    virtual void size_sections(std::span<InputSection* const> /*sections*/) {}
    // Dynamic GOT slots may need copies in additional addressing windows.
    virtual void size_runtime_sections(std::span<InputSection* const> sections,
                                       InputSection&, InputSection&, std::span<RuntimeFixup>,
                                       std::vector<RuntimeRelocation>&) {
        size_sections(sections);
    }
    // After each layout: adds range-extension thunks for the branches that
    // do not reach their targets, as sections placed after included code
    // sections, or resizes the ones it added; whether anything changed,
    // which makes the link lay out again.
    virtual bool relax_sections(std::span<OutputSection* const>, const ContextFactory&, bool) { return false; }
    virtual bool add_thunks(std::span<OutputSection* const> /*outputs*/, const ContextFactory& /*context*/,
                            const Insert& /*insert*/) {
        return false;
    }
    // Relocatable output and dynamic relocations use the target's addend convention.
    [[nodiscard]] virtual bool uses_rela(bool elf64) const { return elf64; }
    virtual bool dynamic_uses_rela(bool wide) const { return uses_rela(wide); }
    virtual std::uint64_t relocation_info(std::uint32_t symbol, std::uint32_t type, bool wide) const {
        return (std::uint64_t{symbol} << (wide ? 32 : 8)) | type;
    }
    // The type of relative dynamic relocations, which position-independent
    // executables need; 0 when the target has none.
    // GOT words relocated implicitly by the loader (including its header).
    [[nodiscard]] virtual std::size_t local_got_entries() const { return 0; }
    [[nodiscard]] virtual std::uint32_t relative_relocation() const { return 0; }
    // How many relative dynamic relocations relocate() and fill_sections()
    // report with the current addresses.
    [[nodiscard]] virtual std::size_t relative_relocations(std::span<InputSection* const> /*sections*/,
                                                           const ContextFactory& /*context*/) const {
        return 0;
    }
    // Fills the created sections once addresses are final.
    virtual void fill_sections(std::span<InputSection* const> /*sections*/, const ContextFactory& /*context*/) {}
    // A symbol the target defines for every link, such as MIPS _gp_disp,
    // which needs no definition and is left out of the symbol table.
    [[nodiscard]] virtual bool implicit_symbol(std::string_view /*name*/) const { return false; }
    // Whether the symbol table's sh_info counts the section symbols only,
    // not all local symbols (IRIX 5 conventions).
    [[nodiscard]] virtual bool sections_end_locals(const OutputFormat& format) const = 0;
    // Adjusts an output section's type, flags, and entry size to the
    // target's conventions for its name in the output format.
    virtual void finish_output_section(std::string_view name, const OutputFormat& format, std::uint32_t& type,
                                       std::uint64_t& flags, std::uint64_t& entry_size) const = 0;
    // The layout without a linker script, as script text; for a
    // relocatable link, the output sections that collect input sections
    // of given names, in order (the rest follow by name).
    [[nodiscard]] virtual std::string default_script(OutputKind kind) const = 0;
    // A separate-code default layout maps the headers at this base and
    // starts code and read-only data on pages with distinct permissions.
    [[nodiscard]] virtual std::optional<std::uint64_t> separate_code_base(OutputKind) const { return {}; }
    // Whether an object without a .note.GNU-stack section needs an
    // executable stack (GNU ld's default_execstack).
    [[nodiscard]] virtual bool default_executable_stack() const { return true; }
    // Whether a local symbol's name marks an assembler label, which the
    // symbol table drops in mergeable sections, beyond `.L` and `..`.
    [[nodiscard]] virtual bool local_label(std::string_view name) const = 0;
    // The addends of a section's relocations, as a relocatable link keeps
    // them: RELA's, or REL's read from the section.
    [[nodiscard]] virtual std::vector<std::int64_t> addends(const InputSection& section) const = 0;
    // Writes a REL relocation's addend into its field; false when the field
    // cannot hold it.
    virtual bool store_addend(std::uint32_t type, std::int64_t addend,
                              std::span<std::uint8_t> field) const = 0;
    // The associated output section for target-specific SHF_LINK_ORDER metadata.
    [[nodiscard]] virtual std::uint32_t link_order_index(const OutputSection&) const { return 0; }
    // Local ISA and data markers in sections created during layout.
    [[nodiscard]] virtual std::vector<CreatedSymbol> mapping_symbols() const { return {}; }
};

using TargetFactory = std::unique_ptr<Target> (*)(const assembler::ObjectInfo& output);

struct Input {
    enum class Kind : std::uint8_t { File, Library, JustSymbols, Binary, Format };
    Kind kind{Kind::File};
    std::string name;
    std::string group;
    bool static_libraries{};
    bool as_needed{};
    bool copy_needed{};
};

// The geometry of a level-one cache.
struct CacheGeometry {
    std::uint64_t size{};
    std::uint64_t line{};
    std::uint64_t ways{};
    enum class Replacement { Unknown, Lru, Fifo } replacement{};
    bool unified{};
};

// Finds a cache of the selected CPU for an ELF machine: nullopt when the
// CPU's model gives none; false after a diagnostic.
using CacheLookup = std::function<bool(std::uint16_t machine, std::optional<CacheGeometry>& cache,
                                       Diagnostics& diagnostics)>;

struct StableSectionOrder {
    std::optional<std::filesystem::path> seed;
    std::optional<std::filesystem::path> report;
    std::optional<std::uint32_t> slack;
    std::optional<std::uint32_t> reserve;
    std::optional<std::uint32_t> padding;
    bool range_conflicts{};

    explicit operator bool() const { return seed || report || slack || reserve || padding; }
};

// What was measured on a running image. Of the images that share
// addresses, `images` names those in memory at the time.
struct CaptureFile {
    std::filesystem::path path;
    std::vector<std::string> images;

    // Whether `section` belongs to one of the images: it has the image's
    // name, or that name, a dot and its own.
    [[nodiscard]] bool names(std::string_view section) const;
};

struct Options {
    std::string shipped_formats;
    std::string windows_layout;
    std::vector<Input> inputs;
    std::filesystem::path sysroot;
    std::vector<std::filesystem::path> library_paths;
    std::optional<std::filesystem::path> script;
    // How many inputs precede the script, where its INPUT and GROUP files go.
    std::size_t script_position{};
    bool script_static_libraries{};
    bool script_as_needed{};
    bool script_copy_needed{};
    std::filesystem::path output;
    bool executable_output{true};
    std::vector<std::pair<std::string, std::filesystem::path>> image_outputs;
    // `--dependency-file`: receives every file that the link reads.
    std::shared_ptr<std::vector<std::filesystem::path>> dependencies;
    // The driver supplies the in-process script preprocessor.
    std::function<const SourceFile*(const std::filesystem::path&, SourceManager&, Diagnostics&,
                                    std::optional<std::string>)> process_script;
    std::optional<std::string> entry;
    std::optional<std::filesystem::path> map;
    std::vector<std::pair<std::string, std::filesystem::path>> link_maps;
    std::optional<std::filesystem::path> export_list;
    std::vector<std::string> undefined;
    // `--defsym NAME=EXPRESSION`, as script assignments.
    std::vector<std::string> definitions;
    // Definitions before the main -T, preserving assignment evaluation order.
    std::size_t definitions_before_script{};
    // `-Ttext=ADDRESS` and `--section-start=NAME=ADDRESS`.
    std::vector<std::pair<std::string, std::uint64_t>> section_starts;
    std::optional<bool> relro;
    std::optional<std::uint64_t> page_size;
    // Output format from `-m`, `--oformat`, `-EB`, and `-EL`; the first
    // object decides what these leave open.
    std::optional<std::uint16_t> machine;
    std::optional<bool> elf64;
    std::optional<bool> big_endian;
    OutputFormat format;
    bool binary_output{};
    // The image format that --oformat names, and the layout shipped for it,
    // which applies without a script.
    std::string image_format;
    std::optional<std::string> image_layout;
    bool relax{true};
    enum class Icf { None, Safe, All };
    Icf icf{Icf::None};
    bool gc_sections{};
    bool print_gc_sections{};
    // `-z dead-reloc-in-nonalloc=GLOB=VALUE`, in order; the last match wins.
    std::vector<std::pair<std::string, std::uint64_t>> dead_relocations;
    // `--gc-keep-exported`: global symbols of default or protected
    // visibility keep their sections.
    bool keep_exported{};
    bool relocatable{};
    // `-pie`: a position-independent executable, which the program or its
    // loader relocates by its relative dynamic relocations.
    bool pie{};
    bool no_pie{};
    bool shared{};
    bool export_all{};
    bool exclude_all{};
    std::vector<std::string> exclude_symbols;
    std::optional<std::filesystem::path> output_def;
    std::optional<std::filesystem::path> import_library;
    bool bind_now{};
    bool export_dynamic{};
    bool new_dtags{true};
    std::optional<std::string> interpreter;
    std::vector<std::string> run_paths;
    std::vector<std::string> link_paths;
    std::optional<bool> allow_shlib_undefined;
    bool no_default_library_paths{};
    std::optional<std::string> soname;
    std::optional<std::filesystem::path> version_script;
    bool allow_textrel{};
    // `-d`: allocate common symbols in a relocatable link too.
    bool define_common{};
    unsigned small_data_limit{8};
    // `--eh-frame-hdr`: a .eh_frame_hdr section and PT_GNU_EH_FRAME.
    bool eh_frame_header{};
    bool strip_all{};
    bool strip_debug{};
    bool fatal_warnings{};
    // `--sample-profile`: the function counts that order the hot code
    // sections for the instruction cache; `--print-section-order`, where to
    // write that order as input section descriptions; and the cache of the
    // `-march` CPU, which the order follows (unset without -march).
    std::optional<std::filesystem::path> sample_profile;
    std::optional<std::filesystem::path> temporal_profile;
    // The places of the input sections in an earlier link, which this one
    // keeps, or improves with captures of that link's image.
    std::optional<std::filesystem::path> cache_map;
    std::optional<std::filesystem::path> print_cache_map;
    std::optional<std::uint64_t> cache_trace_slack;
    bool verbose{};
    struct CacheTrace : CaptureFile {
        bool runs{};
    };
    std::vector<CacheTrace> cache_traces;
    std::optional<std::string> profile_link;
    std::optional<std::filesystem::path> section_order;
    StableSectionOrder stable_order;
    CacheLookup instruction_cache;
    CacheLookup data_cache;
};

// Finds the target of an ELF machine number.
using TargetLookup = TargetFactory (*)(std::uint16_t machine);

// Links `options.inputs` into `options.output`; false after any error.
[[nodiscard]] bool link(const Options& options, TargetLookup lookup,
                        Diagnostics& diagnostics);

} // namespace cross::linker
