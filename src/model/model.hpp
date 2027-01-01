// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/target.hpp"
#include "target/mips/compressed_encoding.hpp"
#include "target/x86_64/model_instruction.hpp"
#include "model/cpu.hpp"
#include "model/unwind.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

class Diagnostics;
struct CompilerOptions;
struct IndexedModel;
struct ModelDeclaration;
struct ModelDocument;

enum class ManglingExpressionKind {
    Literal,
    IntegerLiteral,
    BooleanLiteral,
    Name,
    Entity,
    Kind,
    Result,
    Variadic,
    ParameterCount,
    Text,
    Mode,
    Index,
    Count,
    SubstitutionIndex,
    Variable,
    HelperCall,
    Concat,
    Decimal,
    Hex,
    Radix,
    Bytes,
    Length,
    Path,
    Arguments,
    Parameters,
    Select,
    Equal,
    Not,
    And,
    Or,
    Add,
    Subtract,
    Slice,
    Replace,
    Lookup,
    Lower,
    Upper,
    StartsWith,
    EndsWith,
    Contains,
    Substitute,
};

struct ManglingExpression {
    ManglingExpressionKind kind{ManglingExpressionKind::Literal};
    std::string literal;
    std::uint64_t integer{};
    bool boolean{};
    std::vector<ManglingExpression> operands;
    unsigned line{};
};

enum class ManglingValueType { Text, Integer, Boolean };

struct ManglingHelperParameter {
    std::string name;
    ManglingValueType type{ManglingValueType::Text};
};

struct ManglingHelper {
    std::string name;
    ManglingValueType result_type{ManglingValueType::Text};
    std::vector<ManglingHelperParameter> parameters;
    ManglingExpression expression;
    unsigned line{};
};

struct ManglingEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    ManglingExpression entity;
    ManglingExpression label;
    ManglingExpression generic;
    // The link name of a static or compilation-group definition, unless
    // absent: then a name derived from its source unit.
    std::optional<ManglingExpression> local;
    std::vector<ManglingHelper> helpers;
    // Debuggers demangle the rules' names, so debug information gives the
    // definitions they name these link names.
    bool debug_linkage_names{};
};

struct ManglingArgument {
    enum class Kind { Type, Value } kind{Kind::Type};
    std::string spelling;
};

struct ManglingParameter {
    std::string spelling;
    std::string mode;
};

struct ManglingEntityDescriptor {
    std::string_view qualified_name;
    std::string_view kind;
    std::string_view result;
    std::span<const ManglingParameter> parameters;
    bool variadic{};
};

struct ProfileEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    std::vector<std::string> default_for;
    std::vector<std::string> reserved_registers;
    struct KnownRegister {
        std::string name;
        std::uint64_t value;
    };
    std::vector<KnownRegister> known_registers;
    // Absent inherits the target's models. An empty set disables TLS.
    std::optional<std::vector<std::string>> tls_models;
    std::optional<std::string> target;
    std::optional<std::string> abi;
    std::optional<std::string> mangling;
    std::optional<std::string> optimization;
    std::optional<std::string> debug;
    std::optional<std::string> unwind;
    // The init_table entries of [[constructor]] and [[destructor]].
    std::optional<std::string> constructors;
    std::optional<std::string> destructors;
    std::vector<OptionAssignment> options;
    unsigned minimum_protection_unit{32};
    floating::Environment floating_environment;
};

struct OptimizationEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    std::vector<std::string> inherits;  // the bases, in order
    std::shared_ptr<OptimizationEntry> previous;
    bool no_targets{};
    std::vector<std::string> targets;
    std::vector<OptionAssignment> options;
};

// The debugging information -g emits; `dwarf` is the only format.
struct DebugEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    unsigned version{5};
    // Call-frame information goes to the loaded .eh_frame, not .debug_frame.
    bool eh_frame{};
    bool lines{true};
    bool frames{true};
    bool variables{true};
    bool types{true};
};

// One `instruction` block of a cpu entry. `instruction` is valid once the
// loaded models are complete.
struct CpuInstructionEntry {
    std::string name;
    unsigned line{};
    InstructionCostId instruction;
    std::optional<unsigned> latency;
    std::optional<unsigned> issue;
    std::optional<bool> available;
    std::optional<unsigned> minimum_latency;
    std::optional<unsigned> minimum_issue;
};

// An operand of an `instruction` entry: a named operand of a target
// operand type, or a literal register.
struct ModelOperand {
    std::string spelling;  // as the entry lists it
    std::string name;      // empty for a literal register
    std::string type_name;
    OperandType type;
    std::optional<std::int64_t> default_value;
    std::optional<unsigned> default_operand;
    unsigned literal_number{};
};

// A term of an encoding field or a constraint: an operand's value, or the
// base (part 1) or offset (part 2) of a memory operand.
struct ModelTerm {
    unsigned operand{};
    unsigned part{};
    bool negative{};
};

// A field of an instruction word: the sum of its terms and constant, or a
// register's number, from bit `low` of that value up, at bit `shift`.
struct ModelField {
    unsigned shift{};
    unsigned width{};
    std::vector<ModelTerm> terms;
    std::int64_t constant{};
    unsigned low{};
    std::optional<unsigned> register_number;
    std::string_view register_class{};
};

// An item of `reads` or `writes`.
struct ModelEffect {
    enum class Kind : std::uint8_t { Operand, Register, Resource };
    Kind kind{};
    unsigned operand{};
    std::string name;  // the register or resource
};

// A line of `expands` or `otherwise`: an instruction and its operands,
// each an operand of the macro entry, its negation, or a register.
struct ModelExpansion {
    struct Operand {
        enum class Kind : std::uint8_t { Operand, Negated, Register };
        Kind kind{};
        unsigned operand{};
        std::string register_name;
        unsigned register_number{};
    };
    std::string mnemonic;
    std::vector<Operand> operands;
    // The entry it emits, once the table is complete.
    std::size_t entry{};
};

struct ModelConstraint {
    using Comparison = InstructionConstraint::Comparison;
    std::vector<ModelTerm> terms;
    std::int64_t constant{};
    Comparison comparison{};
    std::int64_t bound{};
    std::string text;

    // Whether `sum`, of the terms and the constant, satisfies the constraint.
    [[nodiscard]] bool holds(std::int64_t sum) const {
        return InstructionConstraint{{}, constant, comparison, bound}.holds(sum);
    }
};

// One `instruction` entry: a form of a machine instruction.
struct ModelInstruction {
    std::string name;
    std::string mnemonic;
    std::string architecture;
    std::string origin;  // the model file
    unsigned line{};
    bool shipped{};
    std::vector<ModelOperand> operands;
    std::uint64_t fixed_bits{};
    std::vector<ModelField> fields;
    bool encoded{};
    std::optional<x86_64::ModelInstructionForm> x86;
    std::optional<mips::compressed::Encoding> compressed;
    unsigned thumb_bytes{};
    unsigned encoding_bytes{};
    std::vector<std::string> features;
    std::vector<std::string> excludes;
    std::vector<ModelEffect> reads;
    std::vector<ModelEffect> writes;
    std::vector<std::string> hazards;
    InstructionControlEffect control{InstructionControlEffect::None};
    InstructionBranchCondition branch_condition{InstructionBranchCondition::None};
    InstructionOperation operation{InstructionOperation::None};
    bool delay_slot{};
    bool likely{};
    bool privileged{};
    bool volatile_effect{};
    std::optional<OperandCondition> undefines_memory;
    // HazardFact::resource refers to `hazard_resources`.
    std::vector<std::string> hazard_resources;
    std::vector<HazardFact> hazard_uses;
    std::vector<HazardFact> hazard_writes;
    std::optional<unsigned> latency;
    std::optional<unsigned> issue;
    // Register operands that the form writes only in part or only on a
    // condition, keeping the rest of their value.
    std::vector<unsigned> keeps;
    std::vector<std::vector<unsigned>> distinct;
    // The name of its built-in, "$::_NAME": `builtin`, or once the table is
    // complete the mnemonic's; empty with `builtin = false`.
    std::string builtin;
    bool no_builtin{};
    // Why the form gives no built-in, once the table is complete.
    std::string unexposed;
    std::string alias;
    std::size_t alias_entry{};
    std::string macro;
    std::vector<ModelExpansion> expands;
    std::vector<ModelExpansion> otherwise;
    std::vector<ModelConstraint> constraints;
    // The lines of the entry's properties, for checks of the whole table.
    std::vector<std::pair<std::string, unsigned>> property_lines;

    [[nodiscard]] bool assembler_family() const { return x86 && !x86->alternatives.empty(); }

    // "file:line" of `property`, or of the entry.
    [[nodiscard]] std::string position(std::string_view property = {}) const;
    // The entry that an alias re-spells, or the entry itself.
    [[nodiscard]] bool is_alias() const { return !alias.empty(); }
};

// The instruction table of an architecture, from its `instruction`
// entries, and what it gives the target.
struct InstructionTable {
    std::string architecture;
    std::vector<ModelInstruction> entries;
    // The prepared catalog decodes individual entries on first use. The
    // text loader uses entries directly while completing the table.
    struct Prepared;
    std::shared_ptr<Prepared> prepared;
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] const ModelInstruction& entry(std::size_t index) const;
    [[nodiscard]] std::string_view mnemonic_for(std::string_view name) const;
    // The forms of each mnemonic, in table order.
    std::unordered_map<std::string_view, std::vector<std::size_t>> forms;
    struct X86Form {
        const x86_64::encoding::Form* encoding;
        const ModelInstruction* source;
    };
    std::unordered_map<std::string_view, std::vector<X86Form>> x86_encodings;
    [[nodiscard]] std::span<const X86Form> x86_forms(std::string_view mnemonic) const;
    // The target's instruction costs, registry forms, and their costs.
    std::vector<InstructionCostEntry> costs;
    std::vector<InstructionCostId> cost_listing;
    std::vector<InstructionEntry> builtins;
    std::vector<InstructionCostId> builtin_costs;
    // The entry of each registry form: the alias that spells it, or the
    // entry that encodes it.
    std::vector<std::size_t> builtin_entries;
    // The built-in names of entries that no form gives.
    std::vector<UnexposedInstruction> unexposed;
};

struct CpuEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    std::string architecture;
    std::vector<std::string> inherits;  // the bases, in order
    std::shared_ptr<CpuEntry> previous;
    // Provenance of the name shown by --print-cpus.
    std::string first_source;
    std::vector<std::string> first_inherits;
    std::optional<std::vector<std::string>> features;
    std::vector<std::string> feature_spelling;
    unsigned address_bits{};
    std::optional<std::vector<unsigned>> schedule;
    std::optional<unsigned> issue_width;
    std::optional<bool> in_order;
    std::optional<bool> per_site_indirect_prediction;
    std::optional<unsigned> indirect_miss_cost;
    std::optional<unsigned> switch_dispatch_cost;
    std::optional<unsigned> switch_dispatch_growth;
    // Bytes, a power of two.
    std::optional<unsigned> function_alignment;
    HazardStages hazard_stages;
    OperandNames operand_names;
    std::vector<CpuInstructionEntry> instructions;
    std::vector<CpuCache> caches;
    std::vector<CpuMemory> memories;
};

// Data that code reaches through a register holding a fixed base address.
struct DataBaseEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    std::string base;    // a register name
    std::string base_source;  // "file:line" of the base property
    std::vector<std::string> sections;
    unsigned max_size{};
    // The kinds of objects max_size places.
    bool writable{true};
    bool readonly{};
    bool literal{};
    // Objects of those kinds and sizes that a group declares without
    // defining are assumed to be in the sections.
    bool external{};
};

// A table of functions that a program's runtime calls, such as ELF's
// .init_array.
struct InitTableEntry {
    std::string canonical_name;
    std::string source;  // "file:line" of the declaration
    std::string section;
    // The start of the section names of prioritized entries.
    std::optional<std::string> priority_section;
    bool invert_priority{};
    // The ABI of the calls; unset, the compilation's.
    std::optional<std::string> abi;
};

// A cpu entry with its bases applied.
struct ResolvedCpu {
    std::vector<std::string> features;
    std::vector<unsigned> schedule;
    unsigned issue_width{1};
    bool in_order{};
    bool per_site_indirect_prediction{};
    unsigned switch_dispatch_cost{};
    unsigned switch_dispatch_growth{};
    std::optional<unsigned> indirect_miss_cost;
    // Unset: the target's choice.
    std::optional<unsigned> function_alignment;
    // By InstructionCostId; instructions no entry describes keep the
    // target's defaults.
    HazardStages hazard_stages;
    // Nearest first. Keep the CPU tables in the registry, even for a
    // subtarget that never uses a named operand.
    std::vector<const OperandNames*> operand_names;
    std::vector<InstructionCost> instructions;
    std::vector<CpuCache> caches;
    std::vector<CpuMemory> memories;
};

// A shipped model file's text, in pieces short enough for string literals.
struct ShippedModelSource {
    std::string_view name;
    std::span<const std::string_view> text;
    // Set for a file containing only this architecture's instruction entries.
    std::string_view instruction_architecture{};
};

std::span<const ShippedModelSource> shipped_model_sources();

class ModelRegistry {
public:
    explicit ModelRegistry(bool load_shipped = true);

    bool load_files(std::span<const std::filesystem::path> paths, Diagnostics& diagnostics);
    bool load_file(const std::filesystem::path& path, Diagnostics& diagnostics);

    bool print_entry(std::ostream& output, std::string_view query,
                     const TargetInfo& target, std::string_view triple, Diagnostics& diagnostics) const;
    [[nodiscard]] const AbiEntry* find_abi(
        std::string_view architecture, std::string_view name,
        std::string_view triple) const;
    [[nodiscard]] const AbiEntry* find_abi(AbiId id) const;
    [[nodiscard]] std::string_view default_abi(
        std::string_view architecture, std::string_view triple) const;
    [[nodiscard]] const ManglingEntry* find_mangling(
        std::string_view name) const;
    [[nodiscard]] const ProfileEntry* find_profile(
        std::string_view name) const;
    [[nodiscard]] const OptimizationEntry* find_optimization(
        std::string_view name) const;
    [[nodiscard]] const UnwindEntry* find_unwind(std::string_view name) const;
    [[nodiscard]] const DebugEntry* find_debug(std::string_view name) const;
    [[nodiscard]] const CpuEntry* find_cpu(std::string_view architecture,
                                           std::string_view name) const;
    [[nodiscard]] const DataBaseEntry* find_data_base(
        std::string_view name) const;
    [[nodiscard]] const InitTableEntry* find_init_table(
        std::string_view name) const;
    [[nodiscard]] ResolvedCpu resolve_cpu(const TargetInfo& target,
                                          const CpuEntry& entry) const;
    // The instruction table of an architecture whose instructions come from
    // models, or none.
    [[nodiscard]] const InstructionTable* instruction_table(
        std::string_view architecture) const;
    // The instructions that cpu entries of the target describe.
    [[nodiscard]] std::span<const InstructionCostEntry> instruction_costs(
        const TargetInfo& target) const;
    // Checks the instruction entries of every loaded file as a whole and
    // builds the instruction tables, then resolves the instructions that
    // cpu entries describe; returns false after a diagnostic.
    bool complete_instructions(Diagnostics& diagnostics,
                               std::optional<std::string_view> architecture = {});
    // Gives each target the instruction table that the models built.
    void install_instruction_tables();
    // The f.* and m.* settings of a preset with its bases applied, by name.
    [[nodiscard]] std::vector<OptionAssignment> resolve_optimization(
        const OptimizationEntry& entry) const;
    // The profiles whose default_for patterns match `triple` most
    // specifically; more than one is an ambiguous default.
    [[nodiscard]] std::vector<const ProfileEntry*> default_profiles(
        std::string_view triple) const;
    [[nodiscard]] const ProfileEntry* default_profile(
        std::string_view triple) const;

    [[nodiscard]] const std::vector<AbiEntry>& abis() const { return abis_; }
    [[nodiscard]] const std::vector<ManglingEntry>& manglings() const {
        return manglings_;
    }
    [[nodiscard]] const std::vector<ProfileEntry>& profiles() const {
        return profiles_;
    }
    [[nodiscard]] const std::vector<OptimizationEntry>& optimizations() const {
        return optimizations_;
    }
    [[nodiscard]] const std::vector<UnwindEntry>& unwinds() const { return unwinds_; }
    [[nodiscard]] const std::vector<DebugEntry>& debugs() const {
        return debugs_;
    }
    [[nodiscard]] const std::vector<CpuEntry>& cpus() const { return cpus_; }
    [[nodiscard]] const std::vector<DataBaseEntry>& data_bases() const {
        return data_bases_;
    }
    [[nodiscard]] const std::vector<AddressSpaceEntry>& address_spaces() const { return address_spaces_; }
    [[nodiscard]] const std::vector<InitTableEntry>& init_tables() const {
        return init_tables_;
    }
    [[nodiscard]] const std::vector<std::string>& origins() const {
        return origins_;
    }

private:
    friend bool configure_models(CompilerOptions&, Diagnostics&);
    template<bool> friend class ModelImage;
    std::string_view prepared_architecture_;
    // Retain the original bytes for an incremental load after an overlay.
    std::vector<std::pair<std::string, std::string>> prepared_files_;
    bool restore_shipped(const CompilerOptions& options);
    bool load_text(CompilerOptions& options, Diagnostics& diagnostics);
    bool expand_shipped(Diagnostics& diagnostics);
    bool load_sources(std::span<IndexedModel> sources, Diagnostics& diagnostics,
                      bool profiles_only = false,
                      std::optional<std::string_view> architecture = {},
                      ModelRegistry* prepared = nullptr);
    bool install_document(ModelDocument& document, const std::string& origin, Diagnostics& diagnostics);
    std::vector<std::shared_ptr<ModelDeclaration>> declarations_;

    std::vector<AbiEntry> abis_;
    std::vector<ManglingEntry> manglings_;
    std::vector<ProfileEntry> profiles_;
    std::vector<OptimizationEntry> optimizations_;
    std::vector<UnwindEntry> unwinds_;
    std::vector<DebugEntry> debugs_;
    std::vector<CpuEntry> cpus_;
    std::vector<DataBaseEntry> data_bases_;
    std::vector<InitTableEntry> init_tables_;
    std::vector<AddressSpaceEntry> address_spaces_;
    std::vector<InstructionTable> instruction_tables_;
    // Instruction entries arrived since the tables were completed.
    bool instructions_pending_{};
    bool instruction_tables_installed_{};
    std::vector<std::string> origins_;
    std::unordered_set<std::string> loaded_files_;
    std::unordered_map<std::string, std::unordered_set<std::size_t>> loaded_entries_;
};

// The first caller chooses whether to load all shipped entries immediately.
ModelRegistry& model_registry(bool load_shipped = true);

// Loads explicitly requested model sources and applies one profile. Command-line
// selections always override profile defaults, independent of argument order.
bool configure_models(CompilerOptions& options, Diagnostics& diagnostics);

std::string encode_model_link_name(std::string_view qualified_name, bool label,
                                   std::string_view mangling_name);
std::string encode_model_link_name(
    const ManglingEntityDescriptor& entity, bool label,
    std::string_view mangling_name);
// The `local` rule's name for ENTITY, or nothing when the mangling has none.
std::optional<std::string> encode_model_local_name(
    const ManglingEntityDescriptor& entity, std::string_view mangling_name);
std::string encode_model_generic_link_name(
    std::string_view qualified_name,
    std::span<const ManglingArgument> arguments,
    std::string_view mangling_name);
std::string encode_model_generic_link_name(
    const ManglingEntityDescriptor& entity,
    std::span<const ManglingArgument> arguments,
    std::string_view mangling_name);

} // namespace cross
