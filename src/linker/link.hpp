// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "linker/input.hpp"
#include "linker/linker.hpp"
#include "linker/script.hpp"

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::linker {

// A gap in an output section that its fill pattern fills.
struct Padding {
    std::uint64_t offset{};
    std::uint64_t size{};
    // Zeros when null.
    const script::Fill* fill{};
};

// One output section statement in layout order, from the script or for
// orphan input sections.
struct Placement {
    const script::OutputSection* statement{};
    // Null for /DISCARD/.
    OutputSection* output{};
    Symbol* start_symbol{};
    Symbol* stop_symbol{};
    struct OrderAnchor {
        std::uint64_t address{};
        std::uint64_t alignment{1};
        [[nodiscard]] std::optional<std::uint64_t> start(std::uint64_t minimum, std::uint64_t limit) const;
    };
    struct Item {
        // Null for orphan input sections.
        const script::SectionItem* item{};
        std::vector<InputSection*> sections;
        // The offset within the output section of a data command or of an
        // input section description's start; a data command's value, or an
        // assignment's.
        std::uint64_t offset{};
        std::uint64_t value{};
        // Slot offsets are relative to the anchor, or to the output
        // section when the range has no anchor.
        std::map<const InputSection*, std::uint64_t> order_slots;
        std::optional<std::uint64_t> order_end;
        std::optional<OrderAnchor> order_anchor;
        std::uint64_t order_reserve{};
        std::uint64_t order_offset{};
    };
    std::vector<Item> items;
    // Slots without an anchor count from the output's start, or from the
    // first address behind it that is congruent to this one.
    std::optional<OrderAnchor> order_phase;
    [[nodiscard]] std::uint64_t order_phase_offset(std::uint64_t start) const {
        return order_phase ? (order_phase->address - start) % order_phase->alignment : 0;
    }
    // Whether input sections, data, assignments, or fills were placed in
    // the section (GNU ld creates it then), and whether it had contents on
    // the last layout pass.
    bool created{};
    bool emitted{};
    bool generates{};
    // Where an `end_at` output ends.
    std::optional<std::uint64_t> end_at;
    const script::Image* format{};
    // An assignment to a symbol, which keeps an empty section's address,
    // and what keeps an empty section (GNU ld's SEC_KEEP and early sizing):
    // a KEEP input section, an assignment to `.`, or contents before
    // .eh_frame and .pdr editing.
    bool symbols{};
    bool keep{};
    // Whether an assignment advanced `.`, which allocates a section of
    // assignments alone.
    bool advanced{};
    // The region attributes (script::region_*) of the contents.
    std::uint8_t attributes{};
    // The AT> region, carried from a previous section of the same region;
    // an orphan's regions, from the section it follows.
    std::string load_region;
    std::string region;
    std::string explicit_load_region;
    // The fill gaps of the last layout pass, and the region it used.
    std::vector<Padding> padding;
    std::size_t region_index{};
};

// A CIE or FDE of an .eh_frame input section that the linker edits (GNU
// ld's eh_cie_fde).
struct FrameEntry {
    enum class Kind : std::uint8_t { Cie, Fde, Terminator };
    Kind kind{};
    std::uint64_t offset{};
    // The size without trailing DW_CFA_nop padding.
    std::uint64_t size{};
    // The entry's relocations: [first, end) of the section's relocations,
    // and an FDE's for its initial location.
    std::size_t first_relocation{};
    std::size_t end_relocation{};
    std::size_t pc_relocation{};
    std::uint8_t fde_encoding{};
    bool removed{true};
    std::uint64_t new_offset{};
    // An FDE: its CIE in the section (none for an empty address range) and,
    // once kept, the CIE kept for it and that CIE's new offset.
    std::optional<std::size_t> cie;
    const InputSection* kept_section{};
    std::uint64_t kept_offset{};
    // A CIE: what decides whether it merges with another (empty when it
    // cannot), whether its personality pointer is 8-byte aligned, and the
    // CIE it merged with.
    std::string key;
    bool aligned8{};
    const InputSection* merged_section{};
    std::size_t merged_index{};
};

struct FrameSection {
    std::vector<FrameEntry> entries;
    std::uint64_t original_size{};
};

struct Step {
    const script::Command* command{};
    Placement* placement{};
    // An assignment's value on the last layout pass, for the map.
    std::uint64_t value{};
};

struct Segment {
    std::string image;
    std::uint32_t type{};
    std::uint32_t flags{};
    std::vector<OutputSection*> sections;
    bool file_header{};
    bool program_headers{};
    std::optional<std::uint64_t> physical;
    std::uint64_t offset{};
    std::uint64_t address{};
    std::uint64_t physical_address{};
    std::uint64_t file_size{};
    std::uint64_t memory_size{};
    std::uint64_t alignment{1};
};

// Whether an input section description matches an input section.
[[nodiscard]] bool matches(const script::InputPattern& pattern, const InputSection& section);
[[nodiscard]] bool supports_runtime_linking(std::uint16_t machine);

struct CacheMap;

class Link {
public:
    Link(const Options& options, TargetLookup lookup, Diagnostics& diagnostics)
        : options_(options), lookup_(lookup), diagnostics_(diagnostics) {}
    bool run(std::span<const std::string> scope_definitions = {});
    // Records the scripts and the files that options name.
    void depend_on_scripts();

    // Relocation support.
    [[nodiscard]] SymbolValue relocation_symbol(const InputSection& section, std::uint32_t index) const;
    [[nodiscard]] SymbolValue symbol_value(const InputFile& file, std::uint32_t index) const;
    [[nodiscard]] std::optional<std::uint64_t> tombstone(const InputSection& section) const;
    [[nodiscard]] std::uint64_t address(const InputSection& section) const {
        return section.output ? section.output->address + section.offset : 0;
    }
    // The address of an offset within an input section, merged or not.
    [[nodiscard]] std::uint64_t section_address(const InputSection& section,
                                                std::uint64_t offset) const;
    [[nodiscard]] std::optional<std::uint64_t> symbol_address(const std::string& name) const;
    [[nodiscard]] std::optional<std::uint64_t> gp() const { return symbol_address("_gp"); }
    [[nodiscard]] std::optional<std::uint64_t> tls_base() const;
    [[nodiscard]] std::uint64_t tls_alignment() const;
    [[nodiscard]] std::uint64_t tls_end() const;
    [[nodiscard]] bool position_independent() const { return options_.pie || options_.shared; }
    // Records a relative dynamic relocation of a field in a section.
    void add_relative(const InputSection& section, std::uint64_t offset, std::uint64_t value,
                      std::string_view what);
    // The relocation view of an included section.
    [[nodiscard]] std::unique_ptr<RelocationContext> context(const InputSection& section);
    // Whether a relocation's symbol is code that `file` does not contribute.
    [[nodiscard]] bool foreign(const InputFile& file, std::uint32_t index) const;
    [[nodiscard]] std::uint64_t mask(std::uint64_t value) const {
        return object_.elf64 ? value : value & 0xffffffffU;
    }
    Diagnostics& diagnostics() { return diagnostics_; }

private:
    // Inputs and symbols (link.cpp).
    using FileIdentity = std::pair<std::uint64_t, std::uint64_t>;
    std::map<std::filesystem::path, std::optional<FileIdentity>> file_identities_;
    std::optional<FileIdentity> file_identity(const std::filesystem::path& path);
    bool read_inputs(const std::set<std::string_view>& scopes);
    bool open_input(const Input& input, std::vector<std::uint8_t> bytes, const std::string& path);
    std::optional<std::string> find_library(const std::string& name, bool static_libraries, bool windows);
    std::optional<std::string> find_script_input(const script::ScriptInput& input, bool static_libraries, bool windows);
    void require(const std::string& name, bool forced = false);
    void resolve_externs();
    bool require_archive_sources(const Archive& archive);
    std::unordered_set<InputSection*> source_roots_;
    // How often the traces of a cache map visited each section.
    std::unordered_map<const InputSection*, std::uint64_t> cache_visits_;

    bool check_cross_references();
    bool add_file(std::unique_ptr<InputFile> file);
    bool load_object(std::span<const std::uint8_t> bytes, const std::string& path,
                     const std::string& member, const std::string& group);
    bool add_import(std::span<const std::uint8_t> bytes, const std::string& path,
                    const std::string& member, const std::string& group);
    void select_coff_groups(InputFile& file);
    void finish_coff_symbols();
    bool parse_def(std::string_view text, const std::string& path);
    bool collect_coff_exports();
    bool write_coff_exports();
    bool write_coff_object();
    void add_symbols(InputFile& file, std::size_t first = 1);
    void resolve_definition(Symbol& target, InputFile& file, const FileSymbol& entry, InputSection* section);
    Symbol& symbol(const std::string& name);
    [[nodiscard]] Symbol* find(const std::string& name) const;
    void reference(Symbol& symbol, bool weak, InputFile* file);
    void fetch_pending();
    void define_assignment(Symbol& target, const script::Assignment& assignment);
    void define_script_symbols(bool provides = false);
    [[nodiscard]] std::set<std::string> collect_exports() const;
    bool write_export_list(const std::set<std::string>& names);
    void allocate_commons();
    void collect_garbage();
    struct Pdata {
        std::unordered_map<InputSection*, std::vector<InputSection*>> owners;
        std::unordered_map<InputSection*, std::vector<InputSection*>> edges;
    };
    void index_pdata(Pdata& tables);
    void prune_pdata(const Pdata& tables);
    [[nodiscard]] bool gc_root_defined() const;
    void merge_properties();
    InputSection* property_{};
    std::uint32_t feature_bits_{};
    void merge_sections();
    void prune_records();
    bool check_undefined();
    // Position-independent executables (dynamic.cpp).
    std::vector<std::pair<std::uint64_t, std::uint64_t>> mips_tags() const;
    void create_dynamic_sections();
    void size_dynamic_relocations(std::size_t count);
    void write_dynamic_sections();
    // Shared objects and loader relocations (shared.cpp).
    struct SharedDefinition {
        const SharedObject* file{};
        const SharedSymbol* symbol{};
        explicit operator bool() const { return symbol != nullptr; }
    };
    bool add_shared_object(const Input& input, std::span<const std::uint8_t> bytes, const std::string& path);
    bool read_shared_dependencies();
    bool check_shared_undefined();
    void index_shared(const SharedObject& library, std::unordered_map<std::string, SharedDefinition>& index);
    [[nodiscard]] SharedDefinition shared_definition(const Symbol& symbol) const;
    [[nodiscard]] bool runtime_linkage() const { return options_.shared || !shared_objects_.empty(); }
    [[nodiscard]] bool exported(const Symbol& symbol) const;
    bool read_version_script();
    InputSection* make_runtime_section(InputFile& owner, std::string name, std::uint32_t type,
                                       std::uint64_t flags, unsigned align, unsigned entry_size = 0);
    void create_runtime_sections();
    struct {
        InputSection* code{};
        InputSection* got{};
        InputSection* relocations{};
        std::unordered_map<const void*, std::size_t> slots;
        std::vector<std::pair<const InputFile*, std::uint32_t>> resolvers;
    } iplt_;
    void create_iplt();
    void size_iplt();
    void fill_iplt();
    bool plan_runtime_relocations();
    void write_runtime_sections();
    std::string runtime_script(std::string script) const;
    struct RuntimeSymbol {
        const Symbol* symbol;
        SharedDefinition provider;
        std::uint32_t name_offset{};
        std::uint16_t version{1};
        bool defined{};
        std::uint64_t plt_offset{};
    };
    struct VersionPattern {
        std::string text;
        bool literal;
    };
    struct VersionNode {
        std::string name;
        std::vector<std::string> parents;
        std::vector<VersionPattern> globals;
        std::vector<VersionPattern> locals;
    };
    struct RuntimeSections {
        InputSection *interp{}, *plt{}, *got{}, *gotplt{}, *relplt{}, *copy{};
        InputSection *versions{}, *definitions{}, *requirements{}, *tlsdesc{};
        std::uint32_t definition_count{}, requirement_count{};
    } runtime_;
    std::deque<SharedObject> shared_objects_;
    std::unordered_map<std::string, std::filesystem::path> deferred_shared_paths_;
    std::unordered_map<std::string, SharedDefinition> shared_definitions_;
    std::unordered_map<std::string, SharedDefinition> dependency_definitions_;
    std::unordered_map<const Symbol*, SharedDefinition> copy_definitions_;
    std::vector<VersionNode> version_nodes_;
    std::unordered_map<const Symbol*, std::uint16_t> defined_versions_;
    std::vector<RuntimeSymbol> runtime_symbols_;
    std::unordered_map<const Symbol*, std::uint32_t> runtime_symbol_indices_;
    std::vector<RuntimeRelocation> runtime_relocations_;
    std::vector<RuntimeFixup> runtime_fixups_;
    std::vector<const Symbol*> plt_symbols_;
    unsigned plt_entry_size_{16};
    unsigned plt_header_size_{16};
    std::deque<Symbol> runtime_targets_;
    std::vector<std::uint32_t> needed_offsets_;
    std::uint32_t soname_offset_{}, path_offset_{};
    bool runtime_textrel_{}, static_tls_{};
    // Range-extension thunks: places a section after an included one.
    void insert_section(InputSection& after, std::unique_ptr<InputSection> section);
    void report_duplicate(const Symbol& existing, const InputFile& file, const FileSymbol& symbol);
    [[nodiscard]] std::vector<InputSection*> included_sections() const;
    [[nodiscard]] InputSection* defining_section(const InputFile& file, std::uint32_t index) const;

    // Unwind tables (eh_frame.cpp).
    void parse_frames();
    bool parse_frame_section(InputSection& section);
    void mark_frames(InputSection& section, const std::function<void(InputSection*)>& mark);
    void edit_frames(bool relocatable);
    void create_frame_header();
    void write_frame_header(OutputSection& output);
    void patch_frame_pointers(OutputSection& output);

    // The order of hot code for the instruction cache (order.cpp).
    bool order_sections(std::function<bool()>& finish);
    // The placement of sections for the caches (cache_order.cpp).
    bool apply_cache_map(bool has_thunks);
    CacheMap cache_map() const;
    bool keep_places(const CacheMap& map, std::span<const std::optional<CacheGeometry>, 2> caches);
    bool place_for_caches(const CacheMap& map, std::span<const std::optional<CacheGeometry>, 2> caches,
                          bool has_thunks);
    bool write_cache_map();

    void depend(const std::filesystem::path& path) {
        if (options_.dependencies) options_.dependencies->push_back(path);
    }

    // Placement and addresses (layout.cpp).
    bool place_sections();
    void place_orphans(std::vector<InputSection*>& orphans);
    // Without `final`, only the addresses, for the cache order.
    bool layout(bool final = true);
    bool layout_pass(bool final);
    void lay_out_section(Placement& placement, bool final);
    void lay_out_body(Placement& placement, std::uint64_t start, std::optional<std::uint64_t> subalign, bool final);
    std::optional<std::uint64_t> end_at_start(Placement& placement, std::uint64_t ceiling, std::uint64_t alignment);
    // An expression value: a plain number, an absolute address, or an
    // address in an output section (GNU ld's three kinds; inside an output
    // section a plain number assigned to a symbol is an offset in it).
    struct Value {
        enum class Kind : std::uint8_t { Number, Absolute, Relative };
        std::uint64_t value{};
        Kind kind{Kind::Number};
        OutputSection* section{};
    };
    std::optional<Value> evaluate(const script::Expression& expression);
    std::optional<Value> evaluate_outside_section(const script::Expression& expression);
    std::optional<Value> image_symbol(const script::Expression& expression);
    std::optional<Value> evaluate_assignment(const script::Assignment& assignment);
    // GNU ld's number for a value: a relative one is an offset in its
    // section.
    [[nodiscard]] static std::uint64_t raw(const Value& value) {
        return value.kind == Value::Kind::Relative && value.section ? value.value - value.section->address
                                                                     : value.value;
    }
    // A binary operator, or ALIGN, MAX, or MIN, applied to two values.
    std::optional<Value> combine(std::string_view op, const Value& left, const Value& right,
                                 const script::Expression& where);
    [[nodiscard]] Value location_counter();
    void assign(const script::Assignment& assignment, OutputSection* section, bool final);
    [[nodiscard]] std::uint64_t assigned_value(const script::Assignment& assignment) const;
    [[nodiscard]] OutputSection* output_named(std::string_view name) const;
    [[nodiscard]] OutputSection* section_for_dot() const;
    [[nodiscard]] const OutputSection* nearby_section(const OutputSection& section, std::uint64_t address) const;
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> fill_pattern(const script::Fill& fill);
    [[nodiscard]] std::size_t region_index(std::string_view name) const;
    [[nodiscard]] std::size_t default_region(const Placement& placement) const;
    void resolve_inserts();
    void compute_output_attributes();
    void propagate_load_regions();
    bool build_segments();
    void assign_offsets();
    [[nodiscard]] std::uint64_t headers_size() const;
    void expression_error(const script::Expression& expression, std::string_view message);
    void collected_reference(const script::Expression& expression, std::string_view kind,
                             std::string_view name);

    // Contents and files (output.cpp).
    [[nodiscard]] bool contributes(const InputFile& file) const;
    void partition_image_groups();
    void copy_contents(const Placement& placement);
    void relocate_contents(const Placement& placement, bool preview);
    bool write_contents();
    struct ExecutableSymbol {
        std::string name;
        std::uint64_t value;
        std::uint64_t size;
        std::uint8_t binding;
        std::uint8_t type;
        std::uint8_t other;
        std::uint16_t section;
    };
    std::vector<OutputSection*> emitted_sections(std::optional<std::string_view> image = {});
    std::vector<ExecutableSymbol> executable_symbols(const std::vector<OutputSection*>& emitted,
                                                     std::uint32_t& first_global,
                                                     std::optional<std::string_view> image = {});
    bool write_executable(const std::filesystem::path& path, const script::Image* image = nullptr);
    bool run_output_script(bool linked);
    bool write_sectioned_image(const std::filesystem::path& path, const script::Image& image);
    bool read_input_symbols(const script::SymbolTable& table,
                            const std::function<void(const FileSymbol&, const InputSection*)>& add);
    void import_symbols(std::unique_ptr<InputFile> file);
    struct Import {
        std::string_view name;
        Link* link;
        std::optional<std::string_view> image;
    };
    std::vector<Import> imports_;
    bool scoped_{};
    struct OutputState;
    OutputState* output_state_{};
    std::shared_ptr<OutputState> sizing_;
    std::shared_ptr<OutputState> layout_scopes_;
    bool size_statement(Placement::Item& item, const script::Emit& emit);
    bool generate_section(Placement& placement);
    bool sort_entries(Placement& placement);
    const script::Image* active_format_{};
    std::map<const script::Image*, std::map<std::string, Value>> parameters_;
    std::optional<Value> format_field(const script::Image& image, const script::Expression& expr);
    std::span<const std::uint8_t> sort_entry_;
    std::uint64_t sort_address_{};
    std::optional<Value> evaluate_output(const script::Expression& expression);
    bool write_raw_image(const std::filesystem::path& path, std::optional<std::string_view> image);
    bool layout_images(bool final);
    bool check_unplaced();
    bool write_relocatable();
    std::string map_expression(const script::Expression& expression);
    void write_map(const std::filesystem::path& path);
    void relax_tls();
    void finish_tls();
    std::uint64_t entry_address();

    Options options_;
    TargetLookup lookup_;
    Diagnostics& diagnostics_;
    bool exports_to_scope_{};
    SourceManager sources_;
    script::Script script_;
    std::unique_ptr<Target> target_;
    assembler::ObjectInfo object_{};
    std::uint64_t page_size_{};
    std::vector<std::unique_ptr<InputFile>> files_;
    std::uint32_t next_input_id_{1};
    std::vector<Archive> archives_;
    // Archive members (archive, member) that undefined references need.
    std::vector<std::pair<std::size_t, std::size_t>> pending_;
    bool fetching_{};
    std::deque<Symbol> symbols_;
    std::unordered_map<std::string, Symbol*> symbol_index_;
    std::unordered_set<std::string> comdat_signatures_;
    std::optional<std::uint16_t> input_machine_;
    struct Export {
        std::string name;
        std::string target;
        std::string location;
        const Symbol* symbol{};
        unsigned ordinal{};
        bool noname{};
        bool data{};
        bool private_import{};
    };
    std::vector<Export> exports_;
    std::string module_name_;
    bool dll_{};
    std::unordered_map<std::string, InputSection*> coff_groups_;
    std::map<std::pair<std::string, std::string>, InputFile*> import_files_;
    // Script references take part in symbol resolution independently of GC.
    std::set<std::string> script_references_;
    std::set<std::string> unconditional_references_;
    std::unordered_map<std::string, const script::Assignment*> pending_provides_;
    // First script command to initialize a section by taking its address.
    std::map<std::string, std::size_t> addressed_sections_;
    std::unordered_set<const Symbol*> live_references_;
    std::vector<std::unique_ptr<OutputSection>> outputs_;
    std::vector<std::unique_ptr<Placement>> placements_;
    std::vector<Step> steps_;
    std::vector<Segment> segments_;
    // Parsed .eh_frame sections, the FDEs of each code section, whether the
    // .eh_frame_hdr table can be built, and the .eh_frame_hdr section.
    std::unordered_map<const InputSection*, FrameSection> frames_;
    std::unordered_map<const InputSection*, std::vector<std::pair<InputSection*, std::size_t>>> fdes_;
    bool frame_table_{true};
    InputSection* frame_header_{};
    // A position-independent executable's dynamic sections, the relative
    // relocations they hold, and how many the layout made room for.
    InputSection* dynamic_{};
    InputSection* dynamic_relocations_{};
    InputSection* dynamic_symbols_{};
    InputSection* dynamic_strings_{};
    InputSection* sysv_hash_{};
    InputSection* gnu_hash_{};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> relatives_;
    std::size_t relative_count_{};

    // Layout pass state.
    std::uint64_t dot_{};
    Placement* current_{};
    std::uint64_t section_base_{};
    bool uses_headers_size_{};
    bool final_{};
    bool expression_failed_{};
    SourceLocation assignment_location_{};
    // Whether the expression being evaluated read the location counter
    // outside an output section (GNU ld's rel_from_abs).
    bool from_dot_{};
    std::uint64_t physical_{};
    OutputSection* image_run_section_{};
    std::unordered_map<std::string, Value> image_values_;
    struct ImageWord {
        std::unordered_map<std::string_view, Value> earlier;
    };
    std::map<const Placement::Item*, ImageWord> image_words_;
    const ImageWord* image_word_{};
    std::unordered_set<std::string> image_groups_;
    struct MeasuredSize {
        std::vector<InputSection*> sections;
        // Exact names are checked even if an earlier placement selected them.
        struct Exact {
            const script::SelectionName* name;
            std::vector<InputSection*> sections;
        };
        std::vector<Exact> exact;
    };
    // A shared format expression measures a different input set at
    // each application.
    std::unordered_map<const script::Expression*, std::map<std::string, MeasuredSize>> measured_;
    std::unordered_set<std::string> assigned_;
    // Memory regions in MEMORY order, then the default region: each one's
    // next address and the address, load address, and size of the last
    // section whose load address the following sections keep pace with.
    struct RegionState {
        std::uint64_t current{};
        bool has_last{};
        std::uint64_t last_address{};
        std::uint64_t last_load{};
        std::uint64_t last_size{};
        // The start and end of the run of TLS NOBITS sections that ends the
        // region: `.` stays at its start, and each such section follows the
        // previous one in the TLS block.
        std::optional<std::pair<std::uint64_t, std::uint64_t>> tbss_run;
    };
    std::vector<RegionState> regions_;
    // GNU ld's choice of a section for a symbol assigned from `.` outside
    // output sections: the step being evaluated, the last allocated output
    // section entered, whether `.` was assigned since, and whether `_end`
    // was assigned before each step.
    std::size_t step_index_{};
    const Placement* current_section_{};
    bool prefer_next_{};
    bool found_end_{};
    std::vector<bool> after_end_;
    // DATA_SEGMENT_ALIGN: whether the page-saving form was chosen, and what
    // the current pass saw.
    enum class SegmentPhase : std::uint8_t { None, AlignSeen, RelroSeen, EndSeen };
    bool segment_adjust_{};
    bool relro_enabled_{};
    bool relro_input_{};
    SegmentPhase segment_phase_{};
    std::optional<std::uint64_t> relro_base_;
    std::uint64_t relro_end_{};
    std::uint64_t relro_offset_{};
    std::uint64_t relro_page_{};
    std::uint64_t segment_base_{};
    std::uint64_t segment_end_{};
    std::uint64_t segment_common_page_{};
    std::size_t segment_estimate_{};
};

} // namespace cross::linker
