// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "common/floating_semantics.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace cross {

namespace native { struct CallInterfaces; class FitFunctionCache; }

enum class EmitKind {
    Link,
    Assembly,
    Object,
    LlvmTextDebug,
    GimpleTextDebug,
    GimpleRtlTextDebug,
    Preprocess,
};

enum class DependencyMode {
    None, Only, Alongside,
};

struct DependencyTarget {
    std::string spelling;
    bool quote{};
};

enum class OptimizationGoal { Debug, Speed, Size, MinimumSize };
enum class CodeModel { Small, Kernel, Medium, Large, Tiny };
enum class FpContractMode { Off, On, Fast };
enum class MergeFunctions { Off, Proven, All };
// -fstack-reuse: which automatic objects may share frame storage.
enum class StackReuse { None, NamedVariables, All };
struct UnwindEntry;
enum class UnwindModel { None, Platform };

enum class OptionValueKind { Boolean, Unsigned, Enumeration, Text };
enum class OptionCategory { Optimization, CodeGeneration, Semantic, Target, Warning };
enum class OptionImplementation { Implemented, Partial };
enum class OptionOrigin { Default, Preset, Profile, CommandLine };

using OptionValue = std::variant<bool, std::uint64_t, std::string>;

struct OptionDefinition {
    std::string name;
    std::vector<std::string> aliases;
    OptionValueKind kind{OptionValueKind::Boolean};
    OptionValue default_value{false};
    std::vector<std::string> allowed_values;
    std::uint64_t minimum{};
    std::uint64_t maximum{~std::uint64_t{}};
    OptionCategory category{OptionCategory::Optimization};
    bool presettable{};
    OptionImplementation implementation{OptionImplementation::Implemented};
    std::string description;
    // A warning option that nothing sets takes the value true when, for one
    // of these lists, every listed option is true (GCC's EnabledBy).
    std::vector<std::vector<std::string>> enabled_by{};
};

// Model assignments are already typed. Command-line value assignments retain
// text until the selected target registry supplies their type.
struct OptionAssignment {
    std::string name;
    OptionValue value;
    std::string source;
};

struct ResolvedOption {
    OptionValue value;
    OptionOrigin origin{OptionOrigin::Default};
    std::string source{"default"};
};

// Triple chosen when the toolchain was configured (CROSS_DEFAULT_TARGET).
std::string_view default_target();
// The toolchain name and version that --version prints first.
std::string_view toolchain_version();

// The contents of the debug model entry -g selected.
struct DebugInfoOptions {
    bool eh_frame{};
    bool lines{};
    bool frames{};
    bool variables{};
    bool types{};
};

// The contents of a data_base model entry that -mdata-bases selected.
struct DataBaseOptions {
    std::string name;
    // The base register, as the target's register registry names it.
    std::string base;
    std::vector<std::string> sections;
    unsigned max_size{};
    bool writable{};
    bool readonly{};
    bool literal{};
    bool external{};
};

// The contents of the init_table model entry that the profile names for
// [[constructor]] or [[destructor]].
struct InitTableOptions {
    std::string name;
    std::string section;
    // Empty when the table has no prioritized sections.
    std::string priority_section;
    bool invert_priority{};
    // The canonical ABI of the calls; empty for the compilation's.
    std::string abi;
};

// The sections of one of several compilation groups that one object holds:
// the assembler's `unique` ID that keeps them apart from same-named sections
// of the other groups, and each section's directive once, in first-use order.
struct GroupSections {
    std::uint32_t unique{};
    std::vector<std::string> directives;
    std::unordered_set<std::string> seen;
};

struct CompilerOptions {
    EmitKind emit{EmitKind::Link};
    unsigned jobs{1};
    std::string optimization{"O0"};
    std::string target{default_target()};
    std::string cpu{"generic"};
    std::string tune{"generic"};
    std::string abi{"default"};
    std::string mangling{"default"};
    std::string profile{"default"};
    std::vector<std::string> target_features;
    // Enabled non-selectable features of the resolved architecture CPU.
    std::vector<std::string> cpu_facts;
    std::vector<std::string> fixed_registers;
    std::vector<std::string> reserved_registers;
    std::vector<OptionAssignment> command_options;
    std::unordered_map<std::string, ResolvedOption> resolved_options;
    std::vector<std::filesystem::path> inputs;
    // cc: the compilation group that NAME=PATH gives each input, empty for
    // the default group; the response files read, for -M; and the outputs
    // that -o NAME=FILE declares for $::io::write.
    std::vector<std::string> input_groups;
    std::vector<std::filesystem::path> response_files;
    // cc: the arguments that GROUP=-OPTION gives a group, by group, and the
    // options that result; the other groups use these.
    std::vector<std::pair<std::string, std::vector<std::string>>> group_arguments;
    std::unordered_map<std::string, std::shared_ptr<const CompilerOptions>> group_options;
    [[nodiscard]] const CompilerOptions& for_group(const std::string& name) const {
        const auto found = group_options.find(name);
        return found == group_options.end() ? *this : *found->second;
    }
    std::vector<std::pair<std::string, std::filesystem::path>> named_outputs;
    // The group being compiled when a command compiles several groups into
    // one object: its name, empty for the default group, and its sections.
    std::string group;
    std::shared_ptr<GroupSections> group_sections;
    std::optional<std::filesystem::path> output;
    std::vector<std::filesystem::path> include_paths;
    std::vector<std::filesystem::path> system_include_paths;
    std::vector<std::filesystem::path> forced_includes;
    std::vector<std::filesystem::path> macro_includes;
    DependencyMode dependency_mode{DependencyMode::None};
    bool dependency_phony_targets{};
    std::optional<std::filesystem::path> dependency_file;
    std::vector<DependencyTarget> dependency_targets;
    std::vector<std::filesystem::path> model_paths;
    std::vector<std::filesystem::path> model_files;
    // The loaded model files' contents in load order, for cache keys.
    std::string model_text;
    // -DNAME[=VALUE] and -UNAME (undefine), in command-line order.
    struct MacroOption {
        std::string text;
        bool undefine{};
    };
    std::vector<MacroOption> macro_options;
    // -Werror=NAME (true) and -Wno-error=NAME (false), in command-line order.
    struct WarningSeverity {
        std::string name;
        bool error{};
        std::string source;
    };
    std::vector<WarningSeverity> warning_severities;
    // Unknown -Wno-NAME options, reported only when a diagnostic is.
    std::vector<std::string> ignored_warning_options;
    // -w: report no warning.
    bool inhibit_warnings{};

    // Typed hot-path values populated from resolved_options. The registry and
    // its origin metadata remain authoritative; these fields keep lowering
    // independent from command/model spellings.
    OptimizationGoal optimize_for{OptimizationGoal::Debug};
    unsigned ccp_rounds{1};
    unsigned if_conversion_limit{6};
    // A budget a profile or the command line sets also covers selects that
    // the target performs with a branch; a preset's budget covers only
    // branchless ones.
    bool if_conversion_limit_explicit{};
    bool if_conversion_memory_limit_explicit{};
    unsigned if_conversion_memory_limit{12};
    unsigned unroll_factor{2};
    unsigned peel_limit{};
    unsigned peel_times{16};
    unsigned thread_jumps_limit{};
    unsigned size_loop_growth{};
    unsigned vector_interleave{2};
    unsigned risc_cisc_balance{50};
    unsigned function_alignment{};
    unsigned loop_alignment{};
    bool whole_program{};
    // Every -fwhole-program-exports file; their names accumulate.
    std::vector<std::string> whole_program_exports;
    bool mark_cross_object{};
    bool function_sections{};
    bool data_sections{};
    bool merge_constants{};
    MergeFunctions merge_functions{};
    bool position_independent{};
    bool pie{};
    bool use_plt{true};
    bool semantic_interposition{true};
    bool direct_external_data{};
    bool unwind_tables{};
    bool asynchronous_unwind_tables{};
    bool elide_noreturn_saves{};
    bool shrink_wrap{};
    bool shrink_wrap_separate{};
    StackReuse stack_reuse{StackReuse::None};
    // -fprofile-sample-use: the sample profile to read, if any.
    std::string profile_sample_use;
    bool profile_sample_capture{};
    std::string profile_sample_module;
    UnwindModel unwind_model{UnwindModel::None};
    // Present only when tables are enabled and use a record layout.
    std::shared_ptr<const UnwindEntry> unwind_records;
    CodeModel code_model{CodeModel::Small};
    bool fast_math{};
    FpContractMode fp_contract{FpContractMode::Off};
    bool finite_math_only{};
    bool signed_zeros{true};
    // From the selected profile's fp_traps, fp_denormal_operand, and
    // fp_denormal_result.
    unsigned minimum_protection_unit{32};
    floating::Environment floating_environment{};
    bool evaluate_calls{true};
    std::uint64_t eval_byte_limit{16 * 1024 * 1024};
    std::uint64_t eval_memory_limit{64 * 1024 * 1024};
    std::uint64_t eval_step_limit{1000000};
    std::uint64_t eval_opportunistic_step_limit{100000};
    unsigned eval_depth_limit{256};
    std::uint64_t generic_instance_limit{4096};
    unsigned generic_depth_limit{128};
    // -ffile-prefix-map settings in order; a later match takes precedence.
    std::vector<std::pair<std::string, std::string>> file_prefix_maps;
    bool zero_init_in_data{};
    bool stack_usage{};
    bool omit_frame_pointer{};
    bool tree_ccp{};
    bool fold_constant_additions{true};
    bool tree_bit_ccp{};
    bool tree_copy_prop{};
    bool tree_dce{};
    bool tree_dse{};
    bool tree_fre{};
    bool tree_pre{};
    bool tree_sra{};
    bool tree_tail_merge{};
    bool tree_sink{};
    bool thread_jumps{};
    bool tree_cfg_cleanup{};
    bool ivopts{};
    bool move_loop_invariants{};
    bool unroll_loops{};
    bool unroll_register_pressure{};
    bool peel_loops{};
    bool loop_bounds_from_extents{};
    bool optimize_crc{};
    bool tree_reassoc{};
    bool tree_slsr{};
    bool div_by_constant{};
    bool wide_digit_division{};
    bool tree_loop_rotate{};
    bool tree_loop_distribute_patterns{};
    bool tree_loop_vectorize{};
    bool tree_early_exit_vectorize{};
    bool tree_slp_vectorize{};
    bool if_conversion{};
    bool expensive_optimizations{};
    bool machine_combine{};
    bool vector_combine{};
    bool machine_cse{};
    bool machine_load_cse{};
    bool machine_dce{};
    bool compare_branch_fusion{};
    bool compare_select_fusion{};
    bool jump_tables{};
    bool store_merging{};
    bool tree_switch_conversion{};
    bool bit_tests{};
    bool combine_addresses{};
    bool fold_frame_offsets{true};
    bool fold_memory_operands{};
    bool schedule_insns{};
    bool schedule_insns2{};
    bool delayed_branch{};
    bool rename_registers{};
    bool reorder_blocks{};
    bool reorder_blocks_and_partition{};
    bool crossjumping{};
    bool register_allocation{};
    bool rematerialize{};
    bool spill_to_registers{};
    bool optimize_sibling_calls{};
    bool cprop_registers{};
    bool peephole2{};
    bool inline_functions{};
    bool inline_functions_called_once{};
    bool ipa_ra{};
    bool ipa_vrp{};
    bool ipa_pure_const{};
    bool ipa_modref{};
    bool strict_aliasing{};
    bool code_hoisting{};
    bool ipa_reference_addressable{};
    bool private_abi{};
    bool ipa_cp_clone{};
    unsigned ipa_cp_unit_growth{10};
    unsigned ipa_cp_function_growth{100};
    unsigned large_unit_insns{4096};
    unsigned inline_unit_limit{36};
    unsigned inline_growth_outside_loops{1048576};
    unsigned inline_callee_growth{};
    unsigned inline_large_function{1048576};
    unsigned inline_once_insns{2700};
    unsigned inline_once_growth{100};
    unsigned inline_hot_limit{};
    std::optional<unsigned> inline_unit_growth;
    std::optional<std::uint64_t> inline_group_growth;
    std::optional<std::uint64_t> inline_group_seed;
    std::optional<std::uint64_t> inline_group_allowance;
    unsigned inline_cold_ws_permille{};
    std::optional<DebugInfoOptions> debug_info;
    // In -mdata-bases order.
    std::vector<DataBaseOptions> data_bases;
    std::optional<InitTableOptions> constructor_table;
    std::optional<InitTableOptions> destructor_table;

    bool wrapv{};
    bool bounds_trap{};

    bool verbose{};
    bool save_temps{};
    bool show_help{};
    bool show_version{};
    bool print_targets{};
    bool print_abis{};
    bool print_models{};
    std::vector<std::string> print_model_entries;
    bool print_profiles{};
    bool print_manglings{};
    bool print_optimizations{};
    bool print_cpus{};
    bool print_costs{};
    bool print_data_bases{};
    bool print_init_tables{};
    bool print_options{};
    std::string print_options_category{"all"};
    bool print_attributes{};
    bool print_registers{};
    bool print_keywords{};
    bool print_builtins{};
    bool print_instructions{};
    bool print_features{};
    // --print-machine-after: the target's machine passes, or the points
    // selection, allocation, and final, after which Machine IR is printed
    // to standard error; `all` names every one.
    std::vector<std::string> print_machine_after;
    bool print_call_interfaces{};
    bool print_inlining{};
    bool measure_inline_sizes{};
    native::FitFunctionCache* fit_function_cache{}; // Borrowed for the duration of a fit trial.
    // The listing of this compilation group, shared with its target passes.
    std::shared_ptr<native::CallInterfaces> call_interfaces;
    // Receives the inlining and call-interface records instead of standard
    // error, as for a fit trial whose records may be published.
    std::ostream* listing{};

    // Profiles supply defaults only. These markers preserve explicit routing
    // choices independently of argument order. Registered -f/-m settings are
    // kept in command_options and are always applied last.
    bool target_explicit{};
    bool abi_explicit{};
    bool mangling_explicit{};
    bool profile_explicit{};
    bool optimization_explicit{};
};

// Applies `arguments`, the options of compilation group `group`, to a copy of
// the command's options before the models resolve them. An option that shapes
// more than the group's own code and data is an error.
bool parse_group_options(const std::string& group, const std::vector<std::string>& arguments,
                         CompilerOptions& options, Diagnostics& diagnostics);
bool parse_cc_options(int argc, char** argv, CompilerOptions& options,
                      Diagnostics& diagnostics);
bool parse_cpp_options(int argc, char** argv, CompilerOptions& options,
                       Diagnostics& diagnostics);

// The `as` options beyond target selection, output, and include paths.
struct AssemblerCommand {
    std::optional<unsigned> small_data_limit;
    // GNU as -EB/-EL and -32/-64, applied to the selected triple.
    std::optional<bool> big_endian;
    std::optional<unsigned> address_bits;
    bool fatal_warnings{};
    bool debug_lines{};
    bool traditional_format{};
    bool mips_trap{};
    bool no_warnings{};
    // The GNU as -O level: 0, 1, or 2 (the default).
    unsigned optimize{2};
    // Target options that mean what a directive means, as directives.
    std::vector<std::string> directives;
};
bool parse_as_options(int argc, char** argv, CompilerOptions& options,
                      AssemblerCommand& command, Diagnostics& diagnostics);

std::span<const OptionDefinition> common_option_definitions();
// The warning settings of resolved options, for Diagnostics.
WarningPolicy warning_policy(const CompilerOptions& options);
// After a compilation, as GCC does: that -Werror made warnings errors, and,
// when a diagnostic was reported, each unknown -Wno- option, which may have
// been meant to silence it.
void report_warning_summary(const CompilerOptions& options,
                            Diagnostics& diagnostics);
// The edit distance between two names, for "did you mean" suggestions.
std::size_t edit_distance(std::string_view left, std::string_view right);
// The typed value of `value` for `definition`, or nothing with `reason` set.
std::optional<OptionValue> checked_option_value(
    const OptionDefinition& definition, const OptionValue& value,
    std::string& reason);
bool resolve_registered_options(
    CompilerOptions& options,
    std::span<const OptionDefinition> target_definitions,
    std::span<const OptionAssignment> preset_options,
    std::span<const OptionAssignment> profile_options,
    Diagnostics& diagnostics);

const ResolvedOption* find_resolved_option(const CompilerOptions& options,
                                           std::string_view name);
bool resolved_bool(const CompilerOptions& options, std::string_view name,
                   bool fallback = false);
std::uint64_t resolved_unsigned(const CompilerOptions& options,
                                std::string_view name,
                                std::uint64_t fallback = 0);
std::string_view resolved_text(const CompilerOptions& options,
                               std::string_view name,
                               std::string_view fallback = {});
// -ffast-math reassociation and -ffp-contract=fast contraction, unless the
// floating environment traps an exception that they could newly raise.
bool floating_reassociation(const CompilerOptions& options);
bool floating_contraction(const CompilerOptions& options);
// The spelling of a source path in output: its generic form with the last
// matching -ffile-prefix-map applied.
std::string mapped_source_path(const CompilerOptions& options,
                               const std::filesystem::path& path);
std::string mapped_source_path(const CompilerOptions& options, const SourceFile& file);
std::string_view option_origin_name(OptionOrigin origin);
std::string option_value_text(const OptionValue& value);
std::string option_type_text(const OptionDefinition& definition);

void print_cc_help();
void print_cpp_help();
void print_as_help();
void print_version();

} // namespace cross
