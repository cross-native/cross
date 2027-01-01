// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "frontend/preprocessor.hpp"
#include "linker/linker.hpp"
#include "linker/sysroot.hpp"
#include "linker/input.hpp"
#include "linker/format.hpp"
#include "model/model.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace {

using namespace cross;

using linker::Format;

// GNU ld's target emulations.
constexpr std::array emulations{
    Format{"elf32lriscv", false, false, 0x1000, false, 243},
    Format{"elf64lriscv", true, false, 0x1000, false, 243},
    Format{"elf_x86_64", true, false, 0x1000, false, 62},
    Format{"i386pep", true, false, 0x1000, false, linker::coff_amd64},
    linker::mips_n32("elf32btsmipn32", true), linker::mips_n32("elf32ltsmipn32", false),
    Format{"elf32btsmip", false, true, 0x10000, true}, Format{"elf32ltsmip", false, false, 0x10000, true},
    Format{"elf32ebmip", false, true, 0x1000, false},  Format{"elf32elmip", false, false, 0x1000, false},
    Format{"elf64btsmip", true, true, 0x10000, true},  Format{"elf64ltsmip", true, false, 0x10000, true},
    Format{"armelf", false, false, 0x1000, false, 40}, Format{"armelf_linux_eabi", false, false, 0x1000, false, 40},
    Format{"aarch64linux", true, false, 0x10000, false, 183}, Format{"aarch64elf", true, false, 0x10000, false, 183},
    Format{"elf32ppclinux", false, true, 0x10000, false, 20}, Format{"elf32ppc", false, true, 0x10000, false, 20},
    Format{"elf32ppcsim", false, true, 0x10000, false, 20},   Format{"elf32ppceabi", false, true, 0x10000, false, 20},
};

// The layout shipped for an image format that --oformat can name.
std::optional<std::string> shipped_layout(std::string_view format) {
    using namespace std::string_view_literals;
    struct Layout {
        std::string_view name;
        std::initializer_list<std::string_view> parts;
    };
    const Layout layouts[] = {
#include "shipped_layouts.inc"
    };
    for (const auto& layout : layouts) {
        if (layout.name != format) continue;
        std::string text;
        for (const auto part : layout.parts) text += part;
        return text;
    }
    return std::nullopt;
}

void print_help() {
    std::cout << R"(Usage: ld [options] file ...
  -o FILE                 write the output to FILE (default a.out)
  -o NAME=FILE            write named image, link scope, or output NAME (repeatable)
  NAME=FILE               read FILE in input group NAME
  -D NAME[=VALUE]         define a script preprocessor macro
  -U NAME                 remove a script preprocessor macro
  -I DIR, --include-path=DIR
                          search DIR for preprocessor #include files
  -T FILE, --script=FILE  lay out the output with linker script FILE
  -e SYMBOL, --entry=SYMBOL
                          start execution at SYMBOL (or an address)
  -L DIR                  search DIR for -l libraries and INCLUDE scripts
  --sysroot=DIR           use DIR for target dependencies and = paths
  -l NAME                 search for libNAME.so, then libNAME.a
                          (or the exact file name with -l:NAME)
  -Bstatic, -Bdynamic     select the library search for following inputs
  --as-needed, --no-as-needed
                          keep only needed shared inputs, or keep all
  --copy-dt-needed-entries, --no-copy-dt-needed-entries
                          let following shared inputs supply indirect symbols
  --allow-shlib-undefined, --no-allow-shlib-undefined
                          allow or diagnose unresolved shared-library symbols
  -R FILE, --just-symbols=FILE
                          use the symbol addresses of FILE, not its contents
  -b binary, --format=binary
                          read the following inputs as raw data (-b elf ends)
  -u SYMBOL               require SYMBOL, pulling archive members
  --defsym SYMBOL=EXPR    define SYMBOL as the script expression EXPR
  -Ttext=ADDR, -Tdata=ADDR, -Tbss=ADDR, --section-start=NAME=ADDR
                          place an output section at ADDR
  --icf[=safe|all|none]   fold identical leaf function sections
  --[no-]relax            enable or disable optional section relaxation
  --gc-sections           remove unreferenced sections
  --print-gc-sections     list the sections --gc-sections removes
  --gc-keep-exported      keep sections with global symbols of default or
                          protected visibility (with -r, the roots)
  -pie, --pie             write a position-independent executable
  -no-pie, --no-pie       write an executable for its link addresses (the
                          default)
  -shared                write an ELF shared library or Windows DLL
  --dll, -dll             write a Windows DLL
  --out-implib FILE       write a short import library
  --output-def FILE       write a module definition file
  --export-all-symbols    export eligible global definitions
  --exclude-all-symbols   disable automatic exports
  --exclude-symbols LIST  omit comma-separated names from automatic exports
  --dynamic-linker=PATH   select the dynamic executable's interpreter
  --no-dynamic-linker     omit the interpreter
  -E, --export-dynamic    export executable definitions for dynamic lookup
  -soname NAME            set a shared library's recorded name
  --version-script=FILE   select exported symbols and assign versions
  -rpath PATH             append the runtime library search path
  -rpath-link PATH        search PATH for dependencies at link time
  --enable-new-dtags, --disable-new-dtags
                          choose DT_RUNPATH (default) or DT_RPATH
  -d, -dc, -dp            allocate common symbols even with -r
  --eh-frame-hdr          write .eh_frame_hdr and PT_GNU_EH_FRAME
  --no-eh-frame-hdr       do not (the default)
  -nostdlib               omit default paths for indirect shared inputs
  -Map FILE, -M           write a link map to FILE, or to standard output
  -Map NAME=FILE         write the map of link scope NAME
  --print-export-list=FILE
                          write Cross link names used by outside inputs
  -m EMULATION            select the output: elf32btsmip, elf32ltsmip,
                          elf32btsmipn32, elf32ltsmipn32,
                          elf32ebmip, elf32elmip, elf64btsmip, elf64ltsmip,
                          armelf, armelf_linux_eabi,
                          aarch64linux, aarch64elf, elf_x86_64, i386pep
  --subsystem NAME[:MAJOR[.MINOR]], --image-base ADDRESS
                          set the PE subsystem and preferred load address
  --dynamicbase, --high-entropy-va, --nxcompat
                          set PE loader flags (--disable-... to clear)
  --stack SIZE[,COMMIT], --heap SIZE[,COMMIT]
                          set PE stack and heap sizes
  --major-subsystem-version N, --minor-subsystem-version N
  --major-os-version N, --minor-os-version N
                          set PE version fields
  --no-insert-timestamp   set the PE timestamp to zero (default)
  --oformat=FORMAT        select a BFD format, binary or a shipped image layout
                          or elf64-x86-64
  -G N                    set the MIPS small common size limit (default 8)
  -EB, -EL                select big- or little-endian output
  -z text, -z notext      reject (default) or allow PIE text relocations
  -z relro, -z norelro    enable or disable the GNU RELRO segment
  -z now, -z lazy        resolve PLT symbols at startup or on first call
  -z max-page-size=SIZE   align loadable segments in the file to SIZE
  -z dead-reloc-in-nonalloc=GLOB=VALUE
                          store VALUE in matching non-allocated sections for
                          addresses of removed code (default: DWARF tombstones)
  -s, --strip-all         omit symbols and debug sections
  -S, --strip-debug       omit debug sections
  --fatal-warnings        treat warnings as errors
  --start-group, --end-group
                          accepted; archives are searched in any order
  --sample-profile=FILE   order the hot code sections by the function counts
                          of FILE, a sample profile, for the instruction cache
  --dump-sample-probes ELF
                          print a linked ELF image's sample probe map
  --print-sample-profile ELF --sample-counts=FILE[,images=NAME:...] ...
                          print the probe sample profile that the execution
                          counts of one or more runs of the image give
  --dependency-file=FILE  write a make rule with the files that the link reads
  -march=CPU              use the caches of CPU's model
  --model=FILE            load a Cross model file, for its CPUs
  --temporal-profile=FILE  weigh cache conflicts using a temporal relationship graph
  --cache-map=FILE        give the sections the places in FILE, a cache map
  --cache-trace=FORMAT:FILE[,images=NAME:...]
                          place code and data to avoid the cache misses of a
                          line or run capture of the image that the cache map
                          describes; repeat for each capture
  --cache-trace-slack=BYTES
                          let a reordered input description grow by up to BYTES
  --print-cache-map=FILE  write the place of every input section
  --verbose               report the cache misses of each capture
  --profile-link=NAME     apply profile options to one named image link
  --print-section-order=FILE
                          write that order as input section descriptions
  --section-order-seed=FILE
                          preserve slots from a previous order fragment
  --section-order-slack=BYTES
                          reserve bytes after each new hot cluster (default 0)
  --section-order-reserve=BYTES
                          reserve bytes before each new range (default 64)
  --section-order-padding=BYTES
                          cap discretionary growth in each seeded range
  --[no-]section-order-range-conflicts
                          price cache conflicts of displaced seeded ranges
  --section-order-report=FILE
                          write stable order changes and padding to FILE
)";
}

std::optional<std::uint64_t> parse_number(std::string_view text) {
    if (text.empty()) return std::nullopt;
    const std::string copy(text);
    char* end = nullptr;
    const auto value = std::strtoull(copy.c_str(), &end, 0);
    if (!end || *end != '\0') return std::nullopt;
    return value;
}

const TargetInfo* linker_target(std::uint16_t machine) {
    for (const auto* target : all_targets()) {
        if (target->elf_machine == machine && target->linker) return target;
    }
    return nullptr;
}

// FILE[,images=NAME:NAME...]
linker::CaptureFile capture_file(std::string_view text) {
    constexpr std::string_view option = ",images=";
    linker::CaptureFile result;
    const auto at = text.rfind(option);
    result.path = text.substr(0, at);
    if (at == std::string_view::npos) return result;
    for (auto names = text.substr(at + option.size()); !names.empty();) {
        const auto end = std::min(names.find(':'), names.size());
        if (end) result.images.emplace_back(names.substr(0, end));
        names.remove_prefix(std::min(end + 1, names.size()));
    }
    return result;
}

bool lookup_cache(std::uint16_t machine, const std::string& text, CacheKind kind,
                  std::optional<linker::CacheGeometry>& cache, Diagnostics& diagnostics) {
    const auto* target = linker_target(machine);
    if (!target) return true;
    std::string error;
    const auto selection = parse_cpu_selection(*target, text, error);
    if (!selection) {
        diagnostics.command_error(!error.empty() ? error
                                                 : "unknown " + std::string(target->architecture) + " CPU '" +
                                                       text.substr(0, text.find('+')) + "'");
        return false;
    }
    const auto& registry = model_registry();
    const auto resolved = registry.resolve_cpu(*target, *registry.find_cpu(target->architecture, selection->cpu));
    const CpuCache* found = nullptr;
    for (const auto& candidate : resolved.caches) {
        if (candidate.level != 1) continue;
        if (candidate.kind == kind) found = &candidate;
        if (!found && candidate.kind == CacheKind::Unified && kind == CacheKind::Instruction) found = &candidate;
    }
    if (found) {
        const auto ways = found->fully_associative ? found->size / found->line : found->ways;
        using Replacement = linker::CacheGeometry::Replacement;
        auto replacement = Replacement::Unknown;
        if (found->replacement == CacheReplacement::Lru) replacement = Replacement::Lru;
        if (found->replacement == CacheReplacement::Fifo || found->replacement == CacheReplacement::Lrf)
            replacement = Replacement::Fifo;
        cache = linker::CacheGeometry{found->size, found->line, ways, replacement, found->kind == CacheKind::Unified};
    }
    return true;
}

linker::TargetFactory lookup(std::uint16_t machine) {
    const auto* target = linker_target(machine);
    return target ? target->linker : nullptr;
}

class CommandLine {
public:
    CommandLine(int argc, char** argv, Diagnostics& diagnostics)
        : argc_(argc), argv_(argv), diagnostics_(diagnostics) {}

    bool parse(linker::Options& options, bool& help, bool& version) {
        while (++index_ < argc_) {
            const std::string_view argument = argv_[index_];
            if (argument.size() < 2 || argument[0] != '-') {
                linker::Input input;
                input.static_libraries = static_libraries_;
                input.as_needed = as_needed_;
                input.copy_needed = copy_needed_;
                const auto equals = argument.find('=');
                if (equals != std::string_view::npos) {
                    input.group = argument.substr(0, equals);
                    input.name = argument.substr(equals + 1);
                    if (input.group.empty() || input.name.empty()) {
                        diagnostics_.command_error("group input expects NAME=FILE");
                        return false;
                    }
                } else input.name = argument;
                options.inputs.push_back(std::move(input));
                continue;
            }
            std::optional<std::string> value;
            if (argument == "--help") {
                help = true;
            } else if (argument == "--version" || argument == "-v" || argument == "-V") {
                version = true;
            } else if (argument.starts_with("--") && pe_option(argument)) {
                if (failed_) return false;
            } else if (argument == "-EB" || argument == "-EL") {
                options.big_endian = argument == "-EB";
            } else if (argument == "-r" || argument == "-i" || argument == "--relocatable") {
                options.relocatable = true;
            } else if (argument == "-pie" || argument == "--pie") {
                options.pie = true;
                options.no_pie = false;
            } else if (argument == "-no-pie" || argument == "--no-pie") {
                options.pie = false;
                options.no_pie = true;
            } else if (argument == "-shared" || argument == "--shared") {
                options.shared = true;
            } else if (argument == "--dll" || argument == "-dll") {
                options.shared = true;
                options.machine = linker::coff_amd64;
            } else if ((value = take(argument, "--out-implib", {}))) {
                options.import_library = *value;
            } else if ((value = take(argument, "--output-def", {}))) {
                options.output_def = *value;
            } else if ((value = take(argument, "--exclude-symbols", {}))) {
                options.exclude_symbols.push_back(*value);
            } else if (argument == "--export-all-symbols") {
                options.export_all = true;
            } else if (argument == "--exclude-all-symbols") {
                options.exclude_all = true;
            } else if (argument == "-Bstatic" || argument == "-static" || argument == "-dn" ||
                       argument == "-non_shared") {
                static_libraries_ = true;
            } else if (argument == "-Bdynamic" || argument == "-dy" || argument == "-call_shared") {
                static_libraries_ = false;
            } else if (argument == "--as-needed" || argument == "--no-as-needed") {
                as_needed_ = argument == "--as-needed";
            } else if (argument == "--copy-dt-needed-entries" || argument == "--no-copy-dt-needed-entries") {
                copy_needed_ = argument == "--copy-dt-needed-entries";
            } else if (argument == "--allow-shlib-undefined" || argument == "--no-allow-shlib-undefined") {
                options.allow_shlib_undefined = argument == "--allow-shlib-undefined";
            } else if (argument == "--enable-new-dtags" || argument == "--disable-new-dtags") {
                options.new_dtags = argument == "--enable-new-dtags";
            } else if (argument == "-E" || argument == "--export-dynamic" || argument == "--no-export-dynamic") {
                options.export_dynamic = argument != "--no-export-dynamic";
            } else if (argument == "--no-dynamic-linker") {
                options.interpreter = "";
            } else if ((value = take(argument, "--dynamic-linker", "-dynamic-linker"))) {
                options.interpreter = *value;
            } else if ((value = take(argument, "--soname", "-soname")) ||
                       (value = take(argument, {}, "-h", true))) {
                options.soname = *value;
            } else if ((value = take(argument, "--version-script", {}))) {
                options.version_script = *value;
            } else if ((value = take(argument, "--rpath", "-rpath"))) {
                options.run_paths.push_back(*value);
            } else if ((value = take(argument, "--rpath-link", "-rpath-link"))) {
                options.link_paths.push_back(*value);
            } else if (argument == "-s" || argument == "--strip-all") {
                options.strip_all = true;
                options.strip_debug = true;
            } else if (argument == "-S" || argument == "--strip-debug") {
                options.strip_debug = true;
            } else if (argument == "--icf" || argument == "--icf=safe") {
                options.icf = linker::Options::Icf::Safe;
            } else if (argument == "--icf=all") {
                options.icf = linker::Options::Icf::All;
            } else if (argument == "--icf=none") {
                options.icf = linker::Options::Icf::None;
            } else if (argument == "--relax" || argument == "--no-relax") {
                options.relax = argument == "--relax";
            } else if (argument == "--gc-sections") {
                options.gc_sections = true;
            } else if (argument == "--no-gc-sections") {
                options.gc_sections = false;
            } else if (argument == "--print-gc-sections") {
                options.print_gc_sections = true;
            } else if (argument == "--gc-keep-exported") {
                options.keep_exported = true;
            } else if (argument == "-d" || argument == "-dc" || argument == "-dp") {
                options.define_common = true;
            } else if (argument == "--eh-frame-hdr") {
                options.eh_frame_header = true;
            } else if (argument == "--no-eh-frame-hdr") {
                options.eh_frame_header = false;
            } else if (argument == "-nostdlib") {
                options.no_default_library_paths = true;
            } else if (argument == "--fatal-warnings") {
                options.fatal_warnings = true;
            } else if (argument == "--start-group" || argument == "--end-group" || argument == "-(" ||
                       argument == "-)") {
            } else if ((value = take(argument, "--sample-profile", {}))) {
                options.sample_profile = *value;
            } else if ((value = take(argument, "--temporal-profile", {}))) {
                options.temporal_profile = *value;
            } else if (argument == "--verbose") {
                options.verbose = true;
            } else if ((value = take(argument, "--cache-map", {}))) {
                options.cache_map = *value;
            } else if ((value = take(argument, "--print-cache-map", {}))) {
                options.print_cache_map = *value;
            } else if ((value = take(argument, "--profile-link", {}))) {
                options.profile_link = *value;
            } else if ((value = take(argument, "--cache-trace-slack", {}))) {
                options.cache_trace_slack = parse_number(*value);
                if (!options.cache_trace_slack || value->starts_with('-')) {
                    diagnostics_.command_error("--cache-trace-slack expects a nonnegative byte count");
                    return false;
                }
            } else if ((value = take(argument, "--cache-trace", {}))) {
                const auto colon = value->find(':');
                const auto format = value->substr(0, colon);
                if (colon == std::string::npos || colon + 1 == value->size() ||
                    (format != "line" && format != "run")) {
                    if (!failed_) diagnostics_.command_error("--cache-trace expects line:FILE or run:FILE");
                    return false;
                }
                options.cache_traces.push_back({capture_file(value->substr(colon + 1)), format == "run"});
            } else if ((value = take(argument, "--print-section-order", {}))) {
                options.section_order = *value;
            } else if (argument == "--section-order-range-conflicts" ||
                       argument == "--no-section-order-range-conflicts") {
                options.stable_order.range_conflicts = argument == "--section-order-range-conflicts";
            } else if ((value = take(argument, "--section-order-seed", {}))) {
                if (value->empty()) {
                    if (!failed_) diagnostics_.command_error("--section-order-seed expects a file name");
                    return false;
                }
                options.stable_order.seed = *value;
            } else if (const std::string_view flag =
                           argument.starts_with("--section-order-padding") ? "--section-order-padding" :
                           argument.starts_with("--section-order-reserve") ? "--section-order-reserve" :
                                                                             "--section-order-slack";
                       (value = take(argument, flag, {}))) {
                std::uint32_t bytes{};
                const auto end = value->data() + value->size();
                const auto parsed = std::from_chars(value->data(), end, bytes);
                if (parsed.ec != std::errc{} || parsed.ptr != end) {
                    if (!failed_) {
                        diagnostics_.command_error(std::string(flag) + " expects a byte count from 0 to 4294967295");
                    }
                    return false;
                }
                auto& stable = options.stable_order;
                if (flag == "--section-order-padding") stable.padding = bytes;
                else if (flag == "--section-order-reserve") stable.reserve = bytes;
                else stable.slack = bytes;
            } else if ((value = take(argument, "--section-order-report", {}))) {
                if (value->empty()) {
                    if (!failed_) diagnostics_.command_error("--section-order-report expects a file name");
                    return false;
                }
                options.stable_order.report = *value;
            } else if ((value = take(argument, "--print-export-list", {}))) {
                options.export_list = *value;
            } else if ((value = take(argument, "-march", {}))) {
                cpu_ = *value;
            } else if ((value = take(argument, "--model", {}))) {
                models_.emplace_back(*value);
            } else if (argument == "-M" || argument == "--print-map") {
                options.map = "-";
            } else if ((value = take(argument, "-Map", "--Map"))) {
                const auto equals = value->find('=');
                if (equals == std::string::npos) {
                    options.map = *value;
                } else {
                    if (equals == 0 || equals + 1 == value->size()) {
                        diagnostics_.command_error("scope map expects NAME=FILE");
                        return false;
                    }
                    options.link_maps.emplace_back(value->substr(0, equals), value->substr(equals + 1));
                }
            } else if ((value = take(argument, "-Ttext", "--Ttext"))) {
                if (!section_start(options, ".text", *value)) return false;
            } else if ((value = take(argument, "-Tdata", "--Tdata"))) {
                if (!section_start(options, ".data", *value)) return false;
            } else if ((value = take(argument, "-Tbss", "--Tbss"))) {
                if (!section_start(options, ".bss", *value)) return false;
            } else if ((value = take(argument, "--section-start", {}))) {
                const auto equals = value->find('=');
                if (equals == std::string::npos ||
                    !section_start(options, value->substr(0, equals), value->substr(equals + 1))) {
                    if (equals == std::string::npos) {
                        diagnostics_.command_error("--section-start expects NAME=ADDRESS");
                    }
                    return false;
                }
            } else if ((value = take(argument, "--defsym", {}))) {
                options.definitions.push_back(*value);
            } else if ((value = take(argument, "--gpsize", "-G", true))) {
                const auto size = parse_number(*value);
                if (!size || *size > std::numeric_limits<unsigned>::max()) {
                    diagnostics_.command_error("-G expects a nonnegative size");
                    return false;
                }
                options.small_data_limit = static_cast<unsigned>(*size);
            } else if ((value = take(argument, "--oformat", {}))) {
                options.binary_output = *value == "binary";
                options.image_layout = shipped_layout(*value);
                options.image_format = options.image_layout ? *value : "";
                if (!options.binary_output && !options.image_layout &&
                    !format(options, *value, linker::elf_formats, "output format"))
                    return false;
            } else if ((value = take(argument, "--format", "-b", true))) {
                options.inputs.push_back({linker::Input::Kind::Format, *value, {}});
            } else if ((value = take(argument, "--output", "-o", true))) {
                const auto equals = value->find('=');
                if (equals == std::string::npos) {
                    options.output = *value;
                    plain_output_ = true;
                } else {
                    if (equals == 0 || equals + 1 == value->size()) {
                        diagnostics_.command_error("image output expects NAME=FILE");
                        return false;
                    }
                    options.image_outputs.emplace_back(value->substr(0, equals), value->substr(equals + 1));
                }
            } else if ((value = take(argument, "--dependency-file", {}))) {
                dependency_file = *value;
                options.dependencies = std::make_shared<std::vector<std::filesystem::path>>();
            } else if ((value = take(argument, "--include-path", "-I", true))) {
                include_paths_.emplace_back(*value);
            } else if ((value = take(argument, {}, "-D", true))) {
                macros_.push_back({*value, false});
            } else if ((value = take(argument, {}, "-U", true))) {
                macros_.push_back({*value, true});
            } else if ((value = take(argument, "--script", "-T", true))) {
                options.script = *value;
                options.definitions_before_script = options.definitions.size();
                options.script_position = options.inputs.size();
                options.script_static_libraries = static_libraries_;
                options.script_as_needed = as_needed_;
                options.script_copy_needed = copy_needed_;
            } else if ((value = take(argument, "--entry", "-e", true))) {
                options.entry = *value;
            } else if ((value = take(argument, "--sysroot", {}))) {
                if (value->empty()) {
                    diagnostics_.command_error("--sysroot needs a directory");
                    return false;
                }
                options.sysroot = *value;
            } else if ((value = take(argument, "--library-path", "-L", true))) {
                options.library_paths.emplace_back(*value);
            } else if ((value = take(argument, "--library", "-l", true))) {
                options.inputs.push_back(
                    {linker::Input::Kind::Library, *value, {}, static_libraries_, as_needed_, copy_needed_});
            } else if ((value = take(argument, "--just-symbols", "-R", true))) {
                options.inputs.push_back({linker::Input::Kind::JustSymbols, *value, {}});
            } else if ((value = take(argument, "--undefined", "-u", true))) {
                options.undefined.push_back(*value);
            } else if ((value = take(argument, {}, "-m", true))) {
                if (!format(options, *value, emulations, "emulation")) return false;
            } else if ((value = take(argument, {}, "-z", true))) {
                if (*value == "text" || *value == "notext") {
                    options.allow_textrel = *value == "notext";
                    continue;
                }
                if (*value == "relro" || *value == "norelro") {
                    options.relro = *value == "relro";
                    continue;
                }
                if (*value == "now" || *value == "lazy") {
                    options.bind_now = *value == "now";
                    continue;
                }
                if (value->starts_with("dead-reloc-in-nonalloc=")) {
                    const auto rule = std::string_view(*value).substr(23);
                    const auto equals = rule.find('=');
                    const bool shaped = equals != std::string_view::npos && equals != 0 &&
                                        equals + 1 < rule.size() && rule[equals + 1] != '-';
                    const auto number = shaped ? parse_number(rule.substr(equals + 1)) : std::nullopt;
                    if (!number) {
                        diagnostics_.command_error("-z dead-reloc-in-nonalloc=: expected <section_glob>=<value> "
                                                   "with a non-negative integer value, got '" + std::string(rule) + "'");
                        return false;
                    }
                    options.dead_relocations.emplace_back(rule.substr(0, equals), *number);
                    continue;
                }
                const auto size = value->starts_with("max-page-size=")
                                      ? parse_number(std::string_view(*value).substr(14))
                                      : std::nullopt;
                if (!size || *size == 0 || (*size & (*size - 1)) != 0) {
                    diagnostics_.command_error("unsupported option '-z " + *value + "'");
                    return false;
                }
                options.page_size = *size;
            } else {
                if (!failed_) diagnostics_.command_error("unknown option '" + std::string(argument) + "'");
                return false;
            }
            if (failed_) return false;
        }
        options.executable_output = plain_output_ || (options.image_outputs.empty() && options.link_maps.empty());
        if (!models_.empty() && !model_registry().load_files(models_, diagnostics_)) return false;
        if (options.dependencies) *options.dependencies = models_;
        if (!cpu_.empty()) {
            options.instruction_cache = [cpu = cpu_](std::uint16_t machine, std::optional<linker::CacheGeometry>& cache,
                                                     Diagnostics& diagnostics) {
                return lookup_cache(machine, cpu, CacheKind::Instruction, cache, diagnostics);
            };
            options.data_cache = [cpu = cpu_](std::uint16_t machine, std::optional<linker::CacheGeometry>& cache,
                                             Diagnostics& diagnostics) {
                return lookup_cache(machine, cpu, CacheKind::Data, cache, diagnostics);
            };
        }
        if (!options.sysroot.empty()) {
            for (auto& directory : options.library_paths)
                directory = linker::search_directory(options.sysroot, directory.string());
        }
        if (options.shared) macros_.push_back({"PE_DLL=1", false});
        options.process_script = [macros = macros_, includes = include_paths_](
                                     const std::filesystem::path& path, SourceManager& sources,
                                     Diagnostics& diagnostics, std::optional<std::string> embedded) -> const SourceFile* {
            CompilerOptions preprocessing;
            preprocessing.macro_options = macros;
            preprocessing.include_paths = includes;
            Preprocessor cpp(sources, diagnostics, preprocessing, Preprocessor::Dialect::LinkerScript);
            auto text = cpp.process(path, std::move(embedded));
            if (diagnostics.errors() != 0) return nullptr;
            return sources.add(path, std::move(text), {}, {}, cpp.output_line_locations(), {},
                               std::move(cpp.output_column_origins()));
        };
        return true;
    }

private:
public:
    std::optional<std::filesystem::path> dependency_file;

private:
    // The value of `name=VALUE` or `name VALUE` (long), or of `-xVALUE` or
    // `-x VALUE` (short, when `joined`); nullopt when the argument is
    // another option.
    std::optional<std::string> take(std::string_view argument, std::string_view name,
                                    std::string_view short_name, bool joined = false) {
        for (const auto option : {name, short_name}) {
            if (option.empty() || !argument.starts_with(option)) continue;
            const auto rest = argument.substr(option.size());
            const bool is_short = option == short_name && joined;
            if (!rest.empty()) {
                if (rest.front() == '=' && !is_short) return std::string(rest.substr(1));
                if (is_short) return std::string(rest);
                continue;
            }
            if (index_ + 1 >= argc_) {
                diagnostics_.command_error("option '" + std::string(option) + "' needs a value");
                failed_ = true;
                return std::string();
            }
            return std::string(argv_[++index_]);
        }
        return std::nullopt;
    }

    // Translate PE switches at their command-line position, like -D.
    bool pe_option(std::string_view argument) {
        const auto define = [&](std::string_view name, std::uint64_t value) {
            macros_.push_back({std::string(name) + "=" + std::to_string(value), false});
        };
        if (argument == "--no-insert-timestamp") {
            define("PE_TIMESTAMP", 0);
            return true;
        }
        const bool disable = argument.starts_with("--disable-");
        const auto flag = argument.substr(disable ? 10 : 2);
        if (flag == "dynamicbase") define("PE_DYNAMIC_BASE", !disable);
        else if (flag == "high-entropy-va") define("PE_HIGH_ENTROPY_VA", !disable);
        else if (flag == "nxcompat") define("PE_NX_COMPAT", !disable);
        else {
            const auto option = argument.substr(0, argument.find('='));
            if (option != "--image-base" && option != "--subsystem" && option != "--stack" &&
                option != "--heap" && option != "--major-subsystem-version" &&
                option != "--minor-subsystem-version" && option != "--major-os-version" &&
                option != "--minor-os-version") return false;
            const auto value = take(argument, option, {});
            if (failed_) return true;
            const auto number = [&](std::string_view name, std::string_view text, std::uint64_t limit = UINT64_MAX) {
                const bool hex = text.starts_with("0x") || text.starts_with("0X");
                if (hex) text.remove_prefix(2);
                std::uint64_t n{};
                const auto end = text.data() + text.size();
                const auto result = std::from_chars(text.data(), end, n, hex ? 16 : 10);
                if (result.ec != std::errc{} || result.ptr != end || n > limit) {
                    if (!failed_) diagnostics_.command_error("invalid value for " + std::string(option) + ": " + *value);
                    failed_ = true;
                } else define(name, n);
            };
            const std::string_view arg = *value;
            if (option == "--image-base") number("PE_IMAGE_BASE", arg);
            else if (option == "--stack" || option == "--heap") {
                const bool stack = option == "--stack";
                const auto comma = arg.find(',');
                number(stack ? "PE_STACK_RESERVE" : "PE_HEAP_RESERVE", arg.substr(0, comma));
                if (comma != arg.npos)
                    number(stack ? "PE_STACK_COMMIT" : "PE_HEAP_COMMIT", arg.substr(comma + 1));
            } else if (option == "--subsystem") {
                const auto colon = arg.find(':');
                const auto name = arg.substr(0, colon);
                if (name == "native") define("PE_SUBSYSTEM", 1);
                else if (name == "windows") define("PE_SUBSYSTEM", 2);
                else if (name == "console") define("PE_SUBSYSTEM", 3);
                else if (name == "posix") define("PE_SUBSYSTEM", 7);
                else number("PE_SUBSYSTEM", name, UINT16_MAX);
                if (colon != arg.npos) {
                    const auto version = arg.substr(colon + 1);
                    const auto dot = version.find('.');
                    number("PE_MAJOR_SUBSYSTEM_VERSION", version.substr(0, dot), UINT16_MAX);
                    if (dot != version.npos)
                        number("PE_MINOR_SUBSYSTEM_VERSION", version.substr(dot + 1), UINT16_MAX);
                }
            } else if (option == "--major-os-version") number("PE_MAJOR_OS_VERSION", arg, UINT16_MAX);
            else if (option == "--minor-os-version") number("PE_MINOR_OS_VERSION", arg, UINT16_MAX);
            else if (option == "--major-subsystem-version") number("PE_MAJOR_SUBSYSTEM_VERSION", arg, UINT16_MAX);
            else number("PE_MINOR_SUBSYSTEM_VERSION", arg, UINT16_MAX);
        }
        return true;
    }

    bool section_start(linker::Options& options, std::string_view name, std::string_view text) {
        const auto address = parse_number(text.starts_with("0x") || text.starts_with("0X")
                                              ? text
                                              : "0x" + std::string(text));
        if (!address) {
            diagnostics_.command_error("invalid address '" + std::string(text) + "'");
            return false;
        }
        options.section_starts.emplace_back(std::string(name), *address);
        return true;
    }

    template <typename Table>
    bool format(linker::Options& options, std::string_view name, const Table& table,
                std::string_view what) {
        for (const auto& entry : table) {
            if (entry.name != name) continue;
            options.machine = entry.machine;
            options.elf64 = entry.elf64;
            if (!options.big_endian) options.big_endian = entry.big_endian;
            if (!options.page_size) options.page_size = entry.page_size;
            options.format = {entry.traditional, entry.required_flags};
            return true;
        }
        diagnostics_.command_error("unsupported " + std::string(what) + " '" + std::string(name) + "'");
        return false;
    }

    int argc_;
    char** argv_;
    Diagnostics& diagnostics_;
    int index_{};
    bool failed_{};
    bool plain_output_{};
    bool static_libraries_{};
    bool as_needed_{};
    bool copy_needed_{};
    std::vector<CompilerOptions::MacroOption> macros_;
    std::vector<std::filesystem::path> include_paths_;
    std::string cpu_;
    std::vector<std::filesystem::path> models_;
};

// A make rule for the files that the link wrote, with every file it read,
// and an empty rule for each of these in case it disappears.
bool write_dependencies(const std::filesystem::path& path, const linker::Options& options, Diagnostics& diagnostics) {
    std::ofstream out(path);
    if (options.executable_output) out << make_escape(options.output.generic_string());
    for (const char* separator = options.executable_output ? " " : ""; const auto& [name, file] : options.image_outputs) {
        out << separator << make_escape(file.generic_string());
        separator = " ";
    }
    out << ':';
    std::set<std::filesystem::path> seen;
    std::string rules;
    for (const auto& file : *options.dependencies) {
        if (!seen.insert(file.lexically_normal()).second) continue;
        const auto name = make_escape(file.generic_string());
        out << ' ' << name;
        rules += name + ":\n";
    }
    out << '\n' << rules;
    if (out.flush()) return true;
    diagnostics.command_error("cannot write '" + path.string() + "'");
    return false;
}

int link_main(int argc, char** argv) {
    Diagnostics diagnostics(std::cerr, "ld");
    if (argc > 1 && std::string_view(argv[1]) == "--dump-sample-probes") {
        if (argc != 3) {
            diagnostics.command_error("--dump-sample-probes expects one linked ELF image");
            return 1;
        }
        return linker::dump_sample_probes(argv[2], std::cout, diagnostics) ? 0 : 1;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--print-sample-profile") {
        constexpr std::string_view option = "--sample-counts=";
        std::vector<linker::CaptureFile> counts;
        for (int i = 3; i < argc; ++i) {
            const std::string_view argument = argv[i];
            if (!argument.starts_with(option)) break;
            counts.push_back(capture_file(argument.substr(option.size())));
        }
        if (argc < 4 || counts.size() != static_cast<std::size_t>(argc) - 3) {
            diagnostics.command_error("--print-sample-profile expects one linked ELF image and "
                                      "--sample-counts=FILE for each run");
            return 1;
        }
        return linker::print_sample_profile(argv[2], counts, std::cout, diagnostics) ? 0 : 1;
    }
    linker::Options options;
    using namespace std::string_view_literals;
    for (const auto part : {
#include "shipped_formats.inc"
    }) options.shipped_formats += part;
    for (const auto part : {
#include "windows_layout.inc"
    }) options.windows_layout += part;
    bool help = false;
    bool version = false;
    CommandLine command(argc, argv, diagnostics);
    if (!command.parse(options, help, version)) return 1;
    if (help) {
        print_help();
        return 0;
    }
    if (version) {
        print_version();
        return 0;
    }
    if (options.inputs.empty()) {
        diagnostics.command_error("no input files");
        return 1;
    }
    if (!linker::link(options, &lookup, diagnostics)) return 1;
    return !command.dependency_file || write_dependencies(*command.dependency_file, options, diagnostics) ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) { return link_main(argc, argv); }
