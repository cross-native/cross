// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cross::linker::script {

SourceLocation location_at(const SourceFile& file, std::size_t offset);

// The GNU ld linker-script subset the linker accepts, as a syntax tree.

struct SelectionName {
    std::string pattern;
    bool source{};
    bool optional{};
    SourceLocation location;
};

// An input section description: `FILE(SECTION ...)`, possibly in KEEP.
struct InputPattern {
    // An absent prefix selects the enclosing link scope or the image's group.
    std::optional<std::string> image_group;
    std::string file{"*"};
    std::vector<std::string> exclude_files;
    std::vector<SelectionName> sections;
    bool keep{};
    bool sort_files{};
    // Canonical GNU map spelling, preserving each wildcard's own wrappers.
    std::string map_pattern;
    std::uint64_t required_flags{};
    std::uint64_t excluded_flags{};
    enum class Sort : std::uint8_t { None, Name, Alignment, InitPriority } sort{};
    SourceLocation location;
};

struct Expression;
// A format's expressions are shared by all its applications.
using ExpressionPtr = std::shared_ptr<Expression>;

struct Expression {
    enum class Kind : std::uint8_t { Number, Symbol, Dot, Unary, Binary, Conditional, Function, String, Index };
    Kind kind{};
    std::uint64_t number{};
    // The digits of a hexadecimal literal without a K or M suffix, which a
    // fill pattern takes whole.
    std::string digits;
    // A symbol, a function, or the section or region a function names.
    std::string name;
    // The symbol was written in quotes.
    bool quoted{};
    std::string op;
    std::vector<ExpressionPtr> operands;
    // The descriptions an image script's `size` measures.
    std::vector<InputPattern> descriptions;
    SourceLocation location;
};

struct Assignment {
    // "." for the location counter.
    std::string symbol;
    // "=", "+=", "-=", "*=", "/=", "<<=", ">>=", "&=", or "|=".
    std::string op;
    ExpressionPtr value;
    bool provide{};
    mutable bool active{};
    bool hidden{};
    bool defines_symbol{};
    SourceLocation location;
};

// BYTE, SHORT, LONG, or QUAD.
struct Data {
    unsigned size{};
    ExpressionPtr value;
    SourceLocation location;
};

struct Assert {
    ExpressionPtr condition;
    std::string message;
    SourceLocation location;
};

// A fill pattern: `=FILL` after an output section or `FILL(...)` inside one.
struct Fill {
    ExpressionPtr value;
    SourceLocation location;
};

struct Emit {
    enum class Kind : std::uint8_t {
        Integer, Patch, Repeat, Text, Decimal, Hex, Fill, Pad, Sections,
        Records, Mark, Suffix, Assert, Note, Contents, When
    };
    Kind kind{};
    std::string name;
    std::vector<ExpressionPtr> args;
    std::vector<std::string> patterns;
    std::vector<Emit> body;
    unsigned width{};
    bool big_endian{};
    bool grouped{};
    SourceLocation location;
};

using SectionItem = std::variant<Assignment, InputPattern, Data, Assert, Fill, Emit>;

struct OutputSection {
    std::string name;
    std::string image;
    std::optional<std::string> format_name;
    ExpressionPtr entry_size;
    ExpressionPtr sort_key;
    ExpressionPtr address;
    ExpressionPtr load_address;
    ExpressionPtr alignment;
    ExpressionPtr subalign;
    ExpressionPtr end_at;
    // (NOLOAD) gives zero-filled space; (DSECT), (COPY), (INFO), and
    // (OVERLAY) give a section without memory.
    enum class Kind : std::uint8_t { Normal, NoLoad, NoAlloc } kind{};
    bool by_name{};
    bool readonly{};
    // (TYPE = ...): the section type.
    ExpressionPtr type;
    // ONLY_IF_RO and ONLY_IF_RW.
    enum class Constraint : std::uint8_t { None, ReadOnly, ReadWrite } constraint{};
    // ALIGN_WITH_INPUT: the load address keeps the address's alignment gap.
    bool align_with_input{};
    // A section of an OVERLAY: the first, or a later one, whose load address
    // follows the previous section's.
    enum class Overlay : std::uint8_t { None, First, Later } overlay{};
    // The location counter after the section, for an OVERLAY's last one.
    ExpressionPtr update_dot;
    std::vector<SectionItem> items;
    std::string region;
    std::string load_region;
    std::vector<std::string> phdrs;
    std::optional<Fill> fill;
    SourceLocation location;
};

// INSERT AFTER or BEFORE an output section.
struct Insert {
    std::string section;
    bool before{};
    SourceLocation location;
};

struct FormatDefinition;
using Arguments = std::vector<std::pair<std::string, ExpressionPtr>>;

struct Image {
    enum class Format : std::uint8_t { Binary, Elf, Text, Defined };
    std::string name;
    ExpressionPtr address;
    ExpressionPtr load_address;
    Format format{Format::Binary};
    std::string format_name;
    Arguments arguments;
    const FormatDefinition* definition{};
    ExpressionPtr entry;
    ExpressionPtr flags;
    bool end{};
    SourceLocation location;
};

struct LinkScope {
    std::string name;
    std::string layout;
    std::optional<std::string> entry;
    std::vector<std::string> imports;
    std::vector<std::string> roots;
    std::vector<std::pair<std::string, ExpressionPtr>> definitions;
    bool gc{};
    SourceLocation location;
};

struct SymbolTable {
    enum class Kind : std::uint8_t { Symbols, Sections, Fixups, Relocations, Exports };
    Kind kind{};
    bool from_image{};
    enum class Order : std::uint8_t { Input, Name, Address };
    std::string name;
    std::vector<std::string> from;
    std::vector<std::string> sections;
    std::vector<std::string> include;
    std::vector<std::string> exclude;
    ExpressionPtr low;
    ExpressionPtr high;
    ExpressionPtr where;
    ExpressionPtr order_key;
    ExpressionPtr prefer;
    ExpressionPtr gaps;
    Order sort{};
    Order unique{};
    bool inputs{};
    bool files{};
    bool undefined{};
    bool code{};
    SourceLocation location;
};

struct Output {
    std::string name;
    Image::Format format{Image::Format::Binary};
    std::vector<Emit> body;
    SourceLocation location;
};

struct Fold {
    std::string name;
    unsigned width{};
    bool big_endian{};
    std::optional<std::uint64_t> size;
    Arguments initial;
    Arguments step;
    ExpressionPtr result;
    SourceLocation location;
};

struct FormatDefinition {
    std::string name;
    bool replaces{};
    bool pie{};
    Arguments parameters;
    std::vector<SymbolTable> tables;
    std::vector<OutputSection> sections;
    std::vector<Emit> body;
    SourceLocation location;
};

// Between the layout's last statement and any appended sections.
struct ApplyFormat {};

using Command = std::variant<Assignment, OutputSection, Assert, Insert, Image, ApplyFormat,
                             LinkScope, SymbolTable, Output>;

struct Phdr {
    std::string name;
    std::uint32_t type{};
    bool file_header{};
    bool program_headers{};
    ExpressionPtr address;
    ExpressionPtr flags;
    SourceLocation location;
};

// Section attributes of MEMORY regions (GNU ld's R, W, X, A, and I or L).
enum : std::uint8_t {
    region_readonly = 1,
    region_writable = 2,
    region_executable = 4,
    region_allocated = 8,
    region_loaded = 16,
};

struct Region {
    std::string name;
    // REGION_ALIAS names.
    std::vector<std::string> aliases;
    // The attributes a section must have one of, and must have none of.
    std::uint8_t flags{};
    std::uint8_t not_flags{};
    ExpressionPtr origin;
    ExpressionPtr length;
    SourceLocation location;
};

// A file that INPUT, GROUP, or STARTUP names; `-lNAME` searches libraries.
struct ScriptInput {
    std::string name;
    enum class Kind { File, Library, Format, Startup } kind{};
    // The directory of the script that names it, searched first when that
    // is an implicit script.
    std::filesystem::path directory;
    SourceLocation location;
    bool as_needed{};
};

struct CrossReferences {
    std::vector<std::string> sections;
    // NOCROSSREFS_TO: only references to the first section are prohibited.
    bool to{};
    SourceLocation location;
};

struct Script {
    // The first top-level item that selects the image script language.
    std::optional<SourceLocation> images;
    std::vector<FormatDefinition> formats;
    std::vector<Fold> folds;
    bool uses_checksum{};
    std::optional<std::string> entry;
    std::optional<std::string> output;
    bool has_startup{};
    std::filesystem::path sysroot;
    std::vector<std::filesystem::path> search_directories;
    std::vector<std::string> externs;
    std::vector<SelectionName> extern_selectors;
    std::vector<Region> regions;
    std::vector<Phdr> phdrs;
    bool has_sections{};
    // Assignments and assertions outside SECTIONS and the commands inside
    // it, in script order.
    std::vector<Command> commands;
    std::vector<std::string> output_formats;
    // INPUT and GROUP files, and the STARTUP file first.
    std::vector<ScriptInput> inputs;
    std::vector<CrossReferences> cross_references;
    bool has_insert{};
    // A file that INCLUDE reads as empty: the section order the link
    // writes, which a script may include.
    std::optional<std::filesystem::path> generated;
};

// Parses a script into `script`, following INCLUDE through `search` (and
// the directories SEARCH_DIR adds); false after a diagnostic.
[[nodiscard]] bool parse(const SourceFile& file, Script& script,
                         const std::vector<std::filesystem::path>& search,
                         SourceManager& manager, Diagnostics& diagnostics);

// Bind format uses and insert each application's sections into the layout.
[[nodiscard]] bool resolve_formats(Script& script, std::string_view shipped,
                                    SourceManager& manager, Diagnostics& diagnostics);

// Parses `NAME=EXPRESSION` (from --defsym) as an assignment.
[[nodiscard]] bool parse_definition(const SourceFile& file, Script& script,
                                    SourceManager& manager, Diagnostics& diagnostics);

// GNU ld wildcard matching: `*`, `?`, and `[...]` classes, where `*` also
// matches `/`.
[[nodiscard]] bool glob_match(std::string_view pattern, std::string_view text);

} // namespace cross::linker::script
