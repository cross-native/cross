// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/target.hpp"
#include "model/cpu.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace cross {
struct CompilerOptions;
class Diagnostics;

enum class ObjectFormat { Elf, Coff, MachO, Unsupported };
[[nodiscard]] ObjectFormat format_for_triple(std::string_view triple);

// Feature identities are dense and local to one target description, like
// machine opcodes.  Names remain part of the command/model boundary, while
// optimization and instruction-selection queries use this compact value.
struct TargetFeatureId {
    static constexpr std::uint16_t invalid_value =
        std::numeric_limits<std::uint16_t>::max();

    std::uint16_t value{invalid_value};

    constexpr TargetFeatureId() = default;
    constexpr explicit TargetFeatureId(std::uint16_t raw) : value(raw) {}

    template <typename TargetFeature>
        requires std::is_enum_v<TargetFeature>
    constexpr TargetFeatureId(TargetFeature feature)
        : value(static_cast<std::uint16_t>(feature)) {}

    [[nodiscard]] constexpr bool valid() const {
        return value != invalid_value;
    }
    friend constexpr bool operator==(TargetFeatureId,
                                     TargetFeatureId) = default;
};

// These tables belong to a target implementation, not the driver.  Adding an
// architecture therefore only requires registering its TargetInfo, a
// matching SubtargetTable (until the table is embedded in TargetInfo itself),
// and `cpu` model entries for its CPUs.
struct SubtargetFeature {
    std::string_view name;
    bool enabled_by_default{};
    bool selectable{true};
    // ISA extensions frequently form dependency graphs (for example AVX2 ->
    // AVX, or RISC-V D -> F).  The common resolver expands these edges and
    // diagnoses explicit contradictions without architecture-name branches.
    std::vector<std::string_view> prerequisites;
    std::vector<std::string_view> conflicts;
    // Each list needs one of its features. The resolver does not choose
    // one: without any, the feature is unavailable.
    std::vector<std::vector<std::string_view>> any_prerequisites{};
    // Features that selecting this one enables, as an architecture level
    // enables its extensions; disabling one of them later keeps this one.
    std::vector<std::string_view> implies{};
    // Features that an explicit selection of this one also enables or, when
    // it disables it, also disables (GCC's EXPLICIT_ON and EXPLICIT_OFF).
    std::vector<std::string_view> explicit_on{};
    std::vector<std::string_view> explicit_off{};
};

struct ScheduleParameter {
    std::string_view name;
    unsigned minimum;
    unsigned maximum;
    bool optional{};
};

struct SubtargetTable {
    std::string_view architecture;
    std::vector<SubtargetFeature> features;
    std::vector<ScheduleParameter> schedule_parameters{};
    // A change of instruction set in either direction requires a call.
    std::string_view instruction_state{};
    // A reduced register set can change the compilation convention.
    struct AbiVariant {
        std::string_view abi;
        std::string_view feature;
        unsigned address_bits;
        std::string_view replacement;
    };
    std::vector<AbiVariant> abi_variants{};
};

class Subtarget {
public:
    [[nodiscard]] const TargetInfo& target() const { return *target_; }
    [[nodiscard]] ObjectFormat object_format() const { return object_format_; }
    [[nodiscard]] std::string_view abi() const { return abi_->canonical_name; }
    [[nodiscard]] const AbiEntry& abi_info() const { return *abi_; }
    // The convention that a reduced register set puts in place of ABI.
    [[nodiscard]] const AbiEntry& abi_variant(const AbiEntry& abi) const;
    [[nodiscard]] const auto& operand_names() const { return operand_names_; }
    [[nodiscard]] std::string_view operand_type_name(
        const InstructionEntry& form, std::size_t index) const;
    [[nodiscard]] std::optional<unsigned> operand_value(
        std::string_view type, std::string_view name, std::string_view* suggestion = nullptr) const;
    [[nodiscard]] const HazardStages& hazard_stages() const { return hazard_stages_; }
    [[nodiscard]] std::string_view cpu() const { return cpu_; }
    [[nodiscard]] std::string_view tune() const { return tune_; }
    [[nodiscard]] bool has_feature(TargetFeatureId feature) const;
    [[nodiscard]] bool includes(const Subtarget& callee) const;
    [[nodiscard]] const Subtarget& translation() const { return translation_ ? *translation_ : *this; }
    [[nodiscard]] const std::vector<std::string>& abi_features() const {
        return translation().enabled_features();
    }

    template <typename TargetFeature>
        requires std::is_enum_v<TargetFeature>
    [[nodiscard]] bool has_feature(TargetFeature feature) const {
        return has_feature(TargetFeatureId{feature});
    }

    // Text lookup is retained for source/model supplied requirements. Hot
    // target code should resolve once and use TargetFeatureId instead.
    [[nodiscard]] bool has_feature(std::string_view name) const;
    // Registry requirements also permit an empty name, "base", or the target
    // architecture as baseline markers; these are not optional feature bits.
    [[nodiscard]] bool supports_registry_feature(std::string_view name) const;
    [[nodiscard]] std::optional<TargetFeatureId> feature_id(
        std::string_view name) const;
    [[nodiscard]] std::string_view feature_name(
        TargetFeatureId feature) const;
    [[nodiscard]] unsigned integer_constant_materialization_cost(
        const IntegerConstantCostQuery& query) const;
    // The sum of the -mtune latencies of the operation's instructions, or
    // no value when undescribed or unavailable on the -march CPU.
    [[nodiscard]] std::optional<unsigned> integer_operation_cost(
        CostedIntegerOperation operation,
        const IntegerOperationCostQuery& query) const;
    // The number of those instructions, with the same absent cases.
    [[nodiscard]] std::optional<unsigned> integer_operation_instructions(
        CostedIntegerOperation operation,
        const IntegerOperationCostQuery& query) const;
    // The same for the target's own lowering of a bit operation.
    [[nodiscard]] std::optional<unsigned> bit_operation_cost(
        CostedBitOperation operation, unsigned bits) const;
    // The same for a select without a branch.
    [[nodiscard]] std::optional<unsigned> select_cost(
        const SelectCostQuery& query) const;
    // The instructions of the target's packed form of a vector operation:
    // none when it computes the lanes one at a time or the -march CPU lacks
    // one of them, and no value when the target does not describe it.
    [[nodiscard]] std::optional<std::vector<InstructionCostId>>
    vector_operation(const VectorOperationCostQuery& query) const;
    // An identity has an empty recipe. No recipe means the mask is unsupported.
    [[nodiscard]] std::optional<PermutationRecipe> lane_permutation(const LanePermutation&) const;
    [[nodiscard]] unsigned integer_register_bits() const;
    [[nodiscard]] bool vector_float_allowed() const { return vector_float_allowed_; }
    [[nodiscard]] std::span<const VectorWidthEntry> vector_widths() const { return vector_widths_; }
    [[nodiscard]] std::optional<std::uint64_t> known_register(std::string_view name) const;
    [[nodiscard]] unsigned selected_integer_bits() const;
    // The instructions of one load or store, zero when it has none; without
    // a target description, one for a naturally aligned integer that fits a
    // general register.
    [[nodiscard]] unsigned memory_access_instructions(
        const CompilerOptions& options, const MemoryAccessCostQuery& query) const;
    // The -mtune latency of reloading an integer of that width from the
    // frame, or no value when the target does not describe it.
    [[nodiscard]] std::optional<unsigned> integer_reload_latency(unsigned bits) const;
    [[nodiscard]] floating::NanEncoding nan_encoding() const;
    [[nodiscard]] const std::vector<std::string>& enabled_features() const {
        return enabled_features_;
    }

    [[nodiscard]] const InstructionCost& instruction_cost(
        InstructionCostId instruction) const {
        return instruction_costs_[instruction.value];
    }
    [[nodiscard]] unsigned latency(InstructionCostId instruction) const {
        return instruction_costs_[instruction.value].latency;
    }
    [[nodiscard]] bool has_instruction(InstructionCostId instruction) const {
        return instruction_costs_[instruction.value].available;
    }
    // Whether the -march CPU lacks any instruction its features allow.
    [[nodiscard]] bool lacks_instructions() const {
        return lacks_instructions_;
    }
    // Physical memory facts of the -march CPU, independent of -mtune.
    [[nodiscard]] std::span<const CpuCache> caches() const { return caches_; }
    [[nodiscard]] std::span<const CpuMemory> memories() const { return memories_; }
    [[nodiscard]] const std::vector<unsigned>& schedule() const { return schedule_; }
    [[nodiscard]] unsigned issue_width() const { return issue_width_; }
    [[nodiscard]] bool in_order() const { return in_order_; }
    [[nodiscard]] bool per_site_indirect_prediction() const {
        return per_site_indirect_prediction_;
    }
    [[nodiscard]] std::optional<unsigned> indirect_miss_cost() const {
        return indirect_miss_cost_;
    }
    [[nodiscard]] unsigned switch_dispatch_cost() const { return switch_dispatch_cost_; }
    [[nodiscard]] unsigned switch_dispatch_growth() const { return switch_dispatch_growth_; }
    // The -mtune CPU's function alignment in bytes, if it sets one.
    [[nodiscard]] std::optional<unsigned> function_alignment() const {
        return function_alignment_;
    }
    // The first feature, or the instruction, that makes `form` unusable.
    [[nodiscard]] std::optional<InstructionFeatureConflict> form_conflict(
        const InstructionEntry& form) const;

private:
    Subtarget() = default;
    friend class FunctionTargets;
    const Subtarget* translation_{};
    // The summed -mtune latencies of an instruction path, or no value when
    // it is empty or the -march CPU lacks one of its instructions.
    [[nodiscard]] std::optional<unsigned> path_latency(
        const std::vector<InstructionCostId>& instructions) const;
    friend std::optional<Subtarget> resolve_subtarget(const TargetInfo&, const CompilerOptions&,
                                                       const SubtargetTable&, Diagnostics&);
    const TargetInfo* target_{};
    const AbiEntry* abi_{};
    const SubtargetTable* table_{};
    ObjectFormat object_format_{ObjectFormat::Unsupported};
    std::string cpu_;
    std::string tune_;
    std::vector<std::string> enabled_features_;
    std::span<const VectorWidthEntry> vector_widths_;
    bool vector_float_allowed_{true};
    std::vector<std::pair<std::string_view, std::uint64_t>> known_registers_;
    std::vector<std::uint64_t> enabled_feature_words_;
    HazardStages hazard_stages_;
    std::vector<const OperandNames*> operand_names_;
    std::vector<InstructionCost> instruction_costs_;
    bool lacks_instructions_{};
    std::vector<CpuCache> caches_;
    std::vector<CpuMemory> memories_;
    std::vector<unsigned> schedule_;
    unsigned issue_width_{1};
    bool in_order_{};
    bool per_site_indirect_prediction_{};
    std::optional<unsigned> indirect_miss_cost_;
    unsigned switch_dispatch_cost_{};
    unsigned switch_dispatch_growth_{};
    std::optional<unsigned> function_alignment_;
};

[[nodiscard]] bool baseline_registry_feature(const TargetInfo* target, std::string_view name);
[[nodiscard]] bool resolved_target_feature(const CompilerOptions& options, std::string_view name);

// Built-in table selected for a compiled-in target.  It is intentionally
// separate from command-line parsing and may be replaced by a target module's
// own table through the overload below.
[[nodiscard]] const SubtargetTable* subtarget_table_for(const TargetInfo& target);

// An m.arch value: a cpu entry name followed by `+FEATURE` and `+noFEATURE`
// modifiers, as in GCC's -march=armv8-a+crc+nofp.
struct CpuSelection {
    std::string cpu;
    struct Modifier {
        std::string feature;
        bool enable{};
    };
    std::vector<Modifier> modifiers;
};

// Splits `text` at the longest prefix that names a cpu entry of `target`;
// none when no prefix does. A modifier names a selectable feature, or `no`
// and one; `error` explains a modifier that does not.
[[nodiscard]] std::optional<CpuSelection> parse_cpu_selection(
    const TargetInfo& target, std::string_view text, std::string& error);

// Validates typed target options, expands architecture feature baselines, and
// writes the canonical CPU/tune/feature state consumed by preprocessing and
// lowering. It runs after model/profile/common option resolution.
bool normalize_subtarget_options(const TargetInfo& target,
                                 CompilerOptions& options,
                                 Diagnostics& diagnostics,
                                 const CompilerOptions* inherited = nullptr);

bool function_target_options(CompilerOptions& options, const CompilerOptions& base,
                             std::span<const std::string> features, Diagnostics& diagnostics,
                             std::size_t& index);

class FunctionTargets {
public:
    const Subtarget* resolve(const Subtarget& base, const CompilerOptions& options,
                             std::span<const std::string> features, Diagnostics& diagnostics,
                             std::size_t& index);
private:
    struct Selection {
        const Subtarget* base;
        std::vector<std::string> names;
        const Subtarget* processor;
    };
    std::vector<Selection> selections_;
    std::vector<std::unique_ptr<Subtarget>> processors_;
};

[[nodiscard]] std::optional<Subtarget> resolve_subtarget(const TargetInfo& target,
                                                          const CompilerOptions& options,
                                                          const SubtargetTable& table,
                                                          Diagnostics& diagnostics);

[[nodiscard]] std::optional<Subtarget> resolve_subtarget(const TargetInfo& target,
                                                          const CompilerOptions& options,
                                                          Diagnostics& diagnostics);

} // namespace cross
