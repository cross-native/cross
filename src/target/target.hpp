// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/byte_order.hpp"
#include "common/uint128.hpp"

#include "common/builtin_type.hpp"
#include "common/options.hpp"
#include "common/code_address.hpp"
#include "common/patch_address.hpp"

#include <optional>
#include <span>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross {

namespace mir { enum class CastOperation : std::uint8_t; }

class Diagnostics;
class SourceManager;
class Subtarget;
struct SourceFile;
struct SubtargetTable;

namespace assembler {
struct ObjectInfo;
struct Options;
}
namespace linker {
class Target;
}

// Assembles GNU-syntax target assembly into a relocatable object.
using IntegratedAssembler = std::optional<std::vector<std::uint8_t>> (*)(
    const std::vector<const SourceFile*>& sources, const Subtarget& subtarget,
    const assembler::Options& options, SourceManager& manager,
    Diagnostics& diagnostics);

// The linker's relocation and header-flag rules for an output of the
// target's ELF machine.
using LinkerTarget = std::unique_ptr<linker::Target> (*)(const assembler::ObjectInfo& output);

struct AbiId {
    static constexpr std::uint32_t invalid_value =
        std::numeric_limits<std::uint32_t>::max();
    std::uint32_t value{invalid_value};

    [[nodiscard]] constexpr bool valid() const { return value != invalid_value; }
    [[nodiscard]] constexpr bool empty() const { return !valid(); }
    friend constexpr bool operator==(AbiId, AbiId) = default;
};

// Variadic state IDs are dense only within their owning ABI model.
struct AbiStateId {
    static constexpr std::uint16_t invalid_value =
        std::numeric_limits<std::uint16_t>::max();
    std::uint16_t value{invalid_value};

    [[nodiscard]] constexpr bool valid() const { return value != invalid_value; }
    [[nodiscard]] constexpr bool empty() const { return !valid(); }
    friend constexpr bool operator==(AbiStateId, AbiStateId) = default;
};

enum class AbiValueKind {
    Any,
    Integer,
    Floating,
    Pointer,
    Pair,
    Aggregate,
    Array,
    Vector,
    Zero,
    // Aggregates of one form: structures, or unions.
    Structure,
    Union,
};

// Whether a rule places whole values, the members that a flatten rule
// places (fields and elements), or both.
enum class AbiMemberScope { Any, Only, None };

enum class AbiRuleAction {
    Direct,
    Split,
    Flatten,
    Coerce,
    Indirect,
    Stack,
    Ignore,
};

// A register transport can define physical bits wider than its declared
// carrier. This is an ABI wire-format guarantee, not source signedness.
enum class AbiExtensionKind : std::uint8_t { None, Zero, Sign };

// How the sender fills the carrier bits above a narrower piece; Type extends
// as the value's type does.
enum class AbiPromotionKind : std::uint8_t { None, Zero, Sign, Type };

enum class AbiRegisterFailure {
    Stack,
    Partial,
    Error,
    // As Stack, and no later value takes a register of the value's cursors.
    Exhaust,
};

enum class AbiStackLayout {
    Packed,
    Slots,
};

enum class AbiStackRegion {
    Arguments,
    Results,
    ArgumentSpills,
};

// Variadic policy remains model data.  The common ABI interpreter and target
// emitters consume these actions without recognizing conventional ABI names.
enum class AbiVariadicStateKind {
    CursorOffset,
    StackAddress,
    CursorAddress,
    RegisterSaveAddress,
    // The address of a frame record that holds the values of other states.
    RecordAddress,
};

// A member of a record_address state's record: another state's value at a
// byte offset.
struct AbiVariadicField {
    AbiStateId state;
    unsigned offset{};
};

struct AbiVariadicState {
    AbiStateId id;
    std::string canonical_name;
    std::string type;
    AbiVariadicStateKind kind{AbiVariadicStateKind::CursorOffset};
    std::vector<std::string> required_features;
    std::vector<std::string> forbidden_features;
    std::string cursor;
    int base{};
    int stride{};
    // The largest count of cursor positions the state uses, if any.
    std::optional<unsigned> limit;
    unsigned alignment{1};
    // A record_address state: the states its record holds, as written and
    // as laid out, and the record's size and alignment.
    std::vector<std::string> field_names;
    std::vector<AbiVariadicField> fields;
    unsigned record_bytes{};
    unsigned record_alignment{1};
    // Optional layout hook used only by the LLVM-text debug serializer.  The
    // production compiler derives the same state directly from the ABI plan.
    std::optional<unsigned> llvm_va_list_offset;
};

struct AbiVariadicShadow {
    std::string canonical_name;
    std::string source_bank;
    std::string target_bank;
    bool fixed_arguments{true};
    bool unnamed_arguments{true};
};

struct AbiRegisterBank {
    std::string canonical_name;
    std::string register_class;
    std::string cursor;
    std::vector<std::string> arguments;
    std::vector<std::string> results;
    unsigned register_bits{};
    // Nonzero for banks which share an allocation bitmap with their cursor.
    unsigned backfill_units{};
};

struct AbiRule {
    std::string canonical_name;
    std::vector<AbiValueKind> matches;
    AbiRuleAction action{AbiRuleAction::Direct};
    std::string bank;
    unsigned min_bits{};
    unsigned max_bits{};
    unsigned unit_bits{};
    // On a big-endian target a value that does not fill its units leaves the
    // first one short, not the last: the registers hold it like an integer.
    bool short_unit_first{};
    unsigned carrier_bits{};
    AbiExtensionKind extension{AbiExtensionKind::None};
    AbiPromotionKind promotion{AbiPromotionKind::None};
    unsigned max_elements{~0U};
    // The smallest alignment, in bytes, of a value that the rule places.
    unsigned min_alignment{};
    // Kinds of an array's elements or a vector's lanes; empty admits all.
    std::vector<AbiValueKind> element_kinds;
    // Register cursors are counted in model-defined slots rather than bytes.
    // Some ABIs align a value to an even slot and/or consume more slots than
    // the number of physical endpoints used by the value (for example a
    // double in the MIPS o32 paired-FPR convention).
    unsigned cursor_alignment{1};
    // Align instead to the placed value's alignment, at most the entry's
    // stack alignment, counted in `stack_slot_bytes` positions.
    bool cursor_alignment_value{};
    bool partial_before_stack{};
    bool require_argument_bank_capacity{};
    std::string required_member_bank;
    unsigned cursor_advance{};
    // Zero means unlimited.  This makes leading-argument conventions model
    // data without giving the common interpreter an architecture name.
    unsigned argument_limit{};
    // A rule can remain eligible only until another bank has classified a
    // value.  This expresses stateful conventions such as "leading floating
    // arguments use FPRs until a GPR argument is encountered".
    std::vector<std::string> requires_unused_banks;
    unsigned stack_alignment{};
    // Align a value that no register holds to its own alignment instead.
    bool stack_alignment_value{};
    unsigned stack_size{};
    bool stack_low_bytes{};
    // Nonzero: the largest alignment of a value the rule places on the
    // stack.
    unsigned max_stack_alignment{};
    // A flatten rule may merge recursively classified fields into fixed-size
    // chunks. Earlier banks dominate later banks when unlike field classes
    // overlap one chunk. This expresses policies such as the SysV INTEGER
    // over SSE eightbyte merge without teaching the interpreter an ABI name.
    std::vector<std::string> merge_banks;
    std::vector<std::string> merge_full_chunk_banks;
    // The bank of a merged chunk that no field overlaps; empty leaves such
    // a chunk without a register.
    std::string padding_bank;
    // A flatten rule applies only when every member it places takes one of
    // these banks, and keeps one piece per member.
    std::vector<std::string> member_banks;
    AbiMemberScope members{AbiMemberScope::Any};
    bool require_natural_alignment{};
    bool require_result_bank_capacity{};
    // A flatten rule applies only when its members, those at one offset
    // counting once, share one kind and width and fill the value; it places
    // at most max_members of them.
    bool uniform_members{};
    unsigned max_members{~0U};
    std::vector<std::string> required_features;
    std::vector<std::string> forbidden_features;
    bool arguments{true};
    // Named arguments, those of variadic functions too.
    bool fixed_arguments{true};
    bool variadic_arguments{true};
    // False: no argument of a variadic function, named or not.
    bool variadic_functions{true};
    bool results{true};
    bool failure_override{};
    AbiRegisterFailure failure{AbiRegisterFailure::Stack};
    // An "indirect" argument rule whose callee copies the value: the caller
    // may pass the address of the argument's own object.
    bool callee_copies{};
};

enum class InterruptReturn { Ordinary, Iretq, ArmMovs, ArmSubs, Eret, Rfe, Rfi, Mret, Sret };

struct AbiEntry {
    bool no_caller{};
    std::vector<std::string> interrupt;
    std::vector<std::string> required_features;
    std::vector<std::string> forbidden_features;
    std::optional<unsigned> entry_stack_residue;
    InterruptReturn interrupt_return{};
    unsigned return_subtract{};
    bool save_exception_state{};
    bool frame_parameter{};
    bool error_code{};
    AbiId id;
    std::string canonical_name;
    std::string source;  // "file:line" of the model declaration
    std::vector<std::string> aliases;
    std::string architecture;
    unsigned address_bits{};
    // The model entry states no address_bits: loading makes one entry for
    // each address width of the architecture's triples, and a triple selects
    // the entry of its width.
    bool address_bits_from_triple{};
    std::string llvm_calling_convention;
    std::string gcc_calling_attribute;
    bool compilation_selectable{true};
    bool function_selectable{true};
    // One of the target's elf_abi_tags; empty keeps the object writer's
    // default.
    std::string elf_abi_tag;
    bool bare_elf_traditional_format{};
    // Subtarget features the ABI selects in place of the -march CPU's
    // conflicting ones; options override them.
    std::vector<std::string> features;
    // Nonzero marks a private-call convention candidate for subtargets whose
    // native integer registers have this width.
    unsigned private_carrier_bits{};
    // The largest natural alignment of a scalar and of a fixed vector in
    // compilations with this ABI, in bytes; zero keeps the target's.
    unsigned natural_alignment_limit{};
    unsigned vector_alignment_limit{};
    std::vector<AbiRegisterBank> banks;
    std::vector<AbiRule> rules;
    std::vector<std::string> call_clobbers;
    // The storage that a call also changes in position-independent code
    // (MIPS -mabicalls), where the callee sets up its own GOT pointer.
    std::vector<std::string> pic_call_clobbers;
    // Preserved views, including exceptions to call_clobbers: a call keeps
    // only their bits, such as d8 of AArch64's v8.
    std::vector<std::string> call_preserved_views;
    std::vector<std::string> reserved_registers;
    AbiRegisterFailure argument_register_failure{AbiRegisterFailure::Stack};
    AbiRegisterFailure result_register_failure{AbiRegisterFailure::Error};
    AbiStackLayout stack_layout{AbiStackLayout::Packed};
    unsigned argument_stack_base{};
    // Offsets within these bytes of the words where a function may keep its
    // return address and the stack pointer of its caller.
    std::optional<unsigned> link_word;
    std::optional<unsigned> back_chain;
    unsigned stack_alignment{};
    unsigned stack_slot_bytes{};
    bool promote_stack{true};
    // A nonzero width gives unnamed arguments their own stack-only slots.
    unsigned variadic_stack_slot_bytes{};
    unsigned return_address_bytes{};
    std::vector<AbiStackRegion> stack_order{AbiStackRegion::Arguments};

    bool variadic_supported{};
    bool writable_stack_arguments{};
    std::string variadic_count_cursor;
    std::string variadic_count_register;
    unsigned variadic_count_bits{};
    std::vector<AbiVariadicShadow> variadic_shadows;
    std::vector<AbiVariadicState> variadic_states;
    std::vector<std::string> variadic_save_banks;
    unsigned variadic_save_alignment{1};
    std::string variadic_home_bank;
    // Negative: the callee's home area directly below the incoming arguments.
    int variadic_home_base{};
    unsigned variadic_home_stride{};
    unsigned variadic_va_list_bytes{};
    unsigned variadic_va_list_alignment{1};
    // The `type.NAME` properties: scalar types the model names, such as the
    // C types of a C ABI, for $::meta::abi_type.
    std::vector<std::pair<std::string, BuiltinType>> named_types;
};

struct RegisterEntry {
    std::string_view name;
    std::string_view storage;
    unsigned bits;
    std::string_view register_class;
    std::string_view feature;
    bool address_capable{};
    // Empty means that the view is an ABI/instruction endpoint only (for
    // example an ordered register-stack position).  Otherwise these modes
    // describe the scalar values that a managed hard-bound local may carry.
    // This keeps target register legality out of the middle end.
    struct ScalarMode {
        unsigned bits{};
        bool floating{};
    };
    std::vector<ScalarMode> hard_scalar_modes;
    // Stack/frame pointers and analogous architectural state are unavailable
    // to the managed allocator. A local may observe their current value.
    bool compiler_owned{};
    // Instruction source constraints differ from managed hard-binding policy
    // (for example an ordered floating register can be instruction-only).
    std::vector<ScalarMode> instruction_scalar_modes{};
    bool instruction_vector_values{};
    bool instruction_writable{true};
    bool reads_zero{};

    bool managed_read_only() const { return compiler_owned || reads_zero; }
};

enum class InstructionOperandRole { Input, Output, InOut };
enum class InstructionLabelScope { AnyVisible, SameFunction };

struct InstructionOperandEntry {
    InstructionOperandRole role{InstructionOperandRole::Input};
    // An operand of role InOut whose earlier value only stays in the part
    // that the instruction does not write.
    bool keeps{};
    bool allow_register{};
    bool allow_immediate{};
    unsigned register_bits{};
    unsigned immediate_bits{};
    bool immediate_signed{};
    bool allow_label{};
    bool patchable{};
    // Empty accepts any target register class with the requested width.
    // Target instruction forms should name a class whenever two classes can
    // expose equal-width source registers (for example x86-64 GPR and opmask
    // storage).
    std::string_view register_class{};
    // Request the target assembler's indirect-register decoration. On x86
    // GNU syntax this renders `*%reg` for a computed control transfer.
    bool assembly_indirect{};
    // A typed lvalue may occupy this operand. A nonzero `memory_bits` is the
    // fixed accessed object width. Zero accepts any complete pointee and is
    // reserved for an address-only or hardware-sized region (for example a
    // cache line or an XSAVE area). Ordinary forms reject atomic-qualified
    // lvalues unless the target explicitly marks the form atomic.
    bool allow_memory{};
    unsigned memory_bits{};
    bool allow_atomic_memory{};
    // Optional exact physical storage constraint. Register class and width
    // alone cannot describe accumulator or ordered-register-stack forms.
    std::string_view register_storage{};
    // Exact scalar source types accepted by this patch field. This is distinct
    // from the range accepted for an ordinary (non-patch) immediate operand.
    std::vector<std::string_view> patch_types{};
    // With `immediate_range`, an immediate holds exactly the values from
    // `immediate_minimum` to `immediate_maximum`, which can be fewer than
    // its bits hold (such as a MIPS bit field size of 1 to 32).
    bool immediate_range{};
    std::int64_t immediate_minimum{};
    std::int64_t immediate_maximum{};
    PatchAddressRepresentation patch_address{PatchAddressRepresentation::Unavailable};
    bool patch_supports_symbol_relocation{};
    // A direct label field can impose an owner constraint independently of
    // its spelling or the source function's ABI.
    InstructionLabelScope label_scope{InstructionLabelScope::AnyVisible};
    // Nonzero: a register operand carries a value of exactly this width.
    // Forms of one mnemonic can differ only by value width, such as single
    // and double precision in the same floating registers.
    unsigned value_bits{};
    // Nonzero: the operand is a vector of integers of this width.
    unsigned lane_bits{};
    // The immediate names an architectural register by number and prints in
    // register syntax, such as a MIPS coprocessor register `$12`.
    std::string_view assembly_immediate_prefix{};
    // A symbol operand of the instruction itself, rather than a CFG edge.
    bool symbolic_label{};
    std::uint16_t operand_type{};
    std::string_view zero_register{};
    // The displacements a memory operand's encoding holds.
    std::int64_t memory_offset_minimum{-32768};
    std::int64_t memory_offset_maximum{32767};
};

// A pipeline resource the hardware does not interlock. A writer makes it
// available at `stage`; a user reads it at `stage`. A user that follows a
// writer of the same resource needs writer.stage - (user.stage + 1)
// instructions between them. With `operand`, the resource is qualified by
// that immediate operand's value (resource "cp0" and operand value 12 name
// "cp0.12").
struct HazardFact {
    std::string_view resource;
    unsigned stage{};
    std::optional<unsigned> operand{};
    // When set, the fact applies only while immediate operand
    // `when_operand` has one of `when_values`.
    std::optional<unsigned> when_operand{};
    std::vector<std::uint64_t> when_values{};
    std::string stage_name{};
};

// Whether a fact applies: always, or while immediate operand `operand` has one
// of `values`.
struct OperandCondition {
    std::optional<unsigned> operand{};
    std::vector<std::uint64_t> values{};
};

using HazardStages = std::unordered_map<std::string, unsigned>;

// Classes of instructions that implicitly use or write hazard resources.
enum class HazardEvent : std::uint8_t {
    Instruction,  // every instruction
    Load,
    Store,
    Cache,        // a cache-maintenance instruction
    Coprocessor,  // a coprocessor instruction
};

struct HazardEventEntry {
    HazardEvent event{HazardEvent::Instruction};
    HazardFact fact;
    bool writes{};
    // Instructions of these classes do not separate this write from a user.
    std::vector<HazardEvent> unseparated_by{};
};

enum class InstructionControlEffect {
    None,
    UnconditionalBranch,
    ConditionalBranch,
    RawReturn,
    // The instruction has no normal successor (for example x86 UD2).  Unlike
    // RawReturn it need not restore the entry stack depth.
    Trap,
};

// The comparison of a compare-and-branch form: of its two register operands,
// or of its one with zero, where an ordering compares signed integers unless
// it says unsigned. A target that lowers naked functions as managed code
// branches on it.
enum class InstructionBranchCondition {
    None,
    Equal,
    NotEqual,
    LessThanZero,
    GreaterEqualZero,
    LessEqualZero,
    GreaterThanZero,
    LessThan,
    GreaterEqual,
    LessThanUnsigned,
    GreaterEqualUnsigned,
    FccTrue,
    FccFalse,
    FprBitZero,
    FprBitNonzero,
    Overflow,
    NoOverflow,
    GprBitZero,
    GprBitNonzero,
};

inline bool encoded_branch_condition(InstructionBranchCondition condition) {
    return condition >= InstructionBranchCondition::FccTrue;
}

// A relation that a form's immediate operands keep: the sum of the
// operands `terms` names (each negated where it says so) and `constant`,
// compared with `bound`, such as pos+size <= 32.
struct InstructionConstraint {
    enum class Comparison : std::uint8_t {
        LessEqual, Less, GreaterEqual, Greater, Equal, NotEqual,
    };
    std::vector<std::pair<unsigned, bool>> terms;
    std::int64_t constant{};
    Comparison comparison{};
    std::int64_t bound{};

    // Whether `sum`, of the terms and the constant, satisfies it.
    [[nodiscard]] bool holds(std::int64_t sum) const {
        switch (comparison) {
        case Comparison::LessEqual: return sum <= bound;
        case Comparison::Less: return sum < bound;
        case Comparison::GreaterEqual: return sum >= bound;
        case Comparison::Greater: return sum > bound;
        case Comparison::Equal: return sum == bound;
        case Comparison::NotEqual: return sum != bound;
        }
        return false;
    }
};

// An operand of the assembler spelling that the built-in does not take,
// such as the `$zero` of MIPS `div $zero, rs, rt`: printed before the
// built-in's operand `position`.
struct AssemblyLiteral {
    unsigned position{};
    std::string_view text;
};

// A pure integer operation on the result register's value width.
enum class InstructionOperation : std::uint8_t {
    None, Add, Subtract, And, Or, Xor, ShiftLeft, ShiftRight, ShiftRightSigned,
};

struct InstructionEntry {
    std::string_view name;
    // `feature` is the primary feature retained for concise diagnostics and
    // registry output. Some instruction forms additionally require every
    // entry in `required_features` (for example AVX-512DQ + AVX-512VL).
    std::string_view feature;
    std::string_view assembly_mnemonic;
    std::vector<InstructionOperandEntry> operands;
    std::vector<std::string_view> implicit_reads;
    std::vector<std::string_view> implicit_writes;
    int stack_delta{};
    InstructionControlEffect control{InstructionControlEffect::None};
    std::vector<std::string_view> required_features{};
    // Ordered floating stacks are independent of the ordinary call stack.
    // Positive values push entries and negative values pop them.
    int ordered_stack_delta{};
    bool ordered_stack_reset{};
    // Optional assembler decorations used by targets whose encoded operands
    // are not printed as ordinary comma-separated operands. The designated
    // mask operand remains typed and feature-checked but is rendered as a
    // destination decorator. A broadcast decorates its memory operand, and
    // operand_prefix precedes the ordinary list (for example x86 EVEX
    // embedded rounding).
    std::optional<unsigned> assembly_mask_operand;
    bool assembly_zeroing{};
    std::optional<unsigned> assembly_broadcast_operand;
    unsigned assembly_broadcast_count{};
    std::string_view assembly_operand_prefix{};
    // The form is unavailable while any of these features is enabled.
    std::vector<std::string_view> forbidden_features{};
    // The instruction executes only in a privileged mode.
    bool privileged{};
    // Every execution is observable: the instruction reads state that can
    // change independently of the program (a timer, for example) or has an
    // effect beyond its operands. It is never merged, removed, or reordered
    // across another effect.
    bool volatile_effect{};
    // When the form's only effect on memory is to leave undefined contents.
    std::optional<OperandCondition> undefines_memory{};
    // Scheduling facts for resources the hardware does not interlock.
    std::vector<HazardFact> hazard_writes{};
    std::vector<HazardFact> hazard_uses{};
    // The condition of a ConditionalBranch form, when it has one.
    InstructionBranchCondition branch_condition{
        InstructionBranchCondition::None};
    // The instruction after a control transfer executes before it.
    bool delay_slot{};
    // Relations of the immediate operands that the form needs.
    std::vector<InstructionConstraint> constraints{};
    std::vector<AssemblyLiteral> assembly_literals{};
    // Encoding operand, followed by the built-in operand it repeats.
    std::vector<std::pair<unsigned, unsigned>> repeated_registers{};
    std::vector<InstructionConstraint> register_constraints{};
    InstructionOperation operation{InstructionOperation::None};
    std::vector<std::vector<unsigned>> distinct{};

    InstructionEntry() = default;

    InstructionEntry(
        std::string_view entry_name, std::string_view entry_feature,
        std::string_view mnemonic,
        std::vector<InstructionOperandEntry> explicit_operands,
        std::vector<std::string_view> reads,
        std::vector<std::string_view> writes, int raw_stack_delta,
        InstructionControlEffect control_effect,
        std::vector<std::string_view> extra_features = {},
        int floating_stack_delta = 0, bool resets_floating_stack = false)
        : name(entry_name), feature(entry_feature),
          assembly_mnemonic(mnemonic),
          operands(std::move(explicit_operands)),
          implicit_reads(std::move(reads)),
          implicit_writes(std::move(writes)), stack_delta(raw_stack_delta),
          control(control_effect),
          required_features(std::move(extra_features)),
          ordered_stack_delta(floating_stack_delta),
          ordered_stack_reset(resets_floating_stack) {}
};

// Dense identity of one instruction form: its index in
// `TargetInfo::instructions`.
struct InstructionFormId {
    std::uint32_t value{};
    friend bool operator==(InstructionFormId, InstructionFormId) = default;
};

struct InstructionFeatureConflict {
    std::string_view feature;
    // The feature is enabled but forbidden, rather than required but absent.
    bool forbidden{};
    // `feature` names the form's instruction, which the selected CPU lacks.
    bool unavailable{};
};

// The first feature that makes `form` unavailable under `enabled`, if any.
template <typename Enabled>
std::optional<InstructionFeatureConflict> instruction_feature_conflict(
    const InstructionEntry& form, const Enabled& enabled) {
    if (!enabled(form.feature)) return InstructionFeatureConflict{form.feature};
    for (const auto feature : form.required_features) {
        if (!enabled(feature)) return InstructionFeatureConflict{feature};
    }
    for (const auto feature : form.forbidden_features) {
        if (enabled(feature)) return InstructionFeatureConflict{feature, true};
    }
    return std::nullopt;
}

// Why a form is unusable, completing "target instruction 'NAME' ...".
std::string instruction_conflict_reason(
    const InstructionFeatureConflict& conflict, std::string_view cpu);

// An instruction the backend emits, by its assembler spelling, with the
// default costs that `cpu` model entries replace.
struct InstructionCostEntry {
    std::string_view name;
    unsigned latency{1};
    unsigned issue{1};
};

// Dense identity of an instruction: its index in
// `TargetInfo::instruction_costs`. Targets name their own instructions with
// an enumeration in table order.
struct InstructionCostId {
    std::uint16_t value{};

    constexpr InstructionCostId() = default;
    constexpr explicit InstructionCostId(std::uint16_t raw) : value(raw) {}

    template <typename TargetInstruction>
        requires std::is_enum_v<TargetInstruction>
    constexpr InstructionCostId(TargetInstruction instruction)
        : value(static_cast<std::uint16_t>(instruction)) {}

    friend constexpr bool operator==(InstructionCostId,
                                     InstructionCostId) = default;
};

// An instruction on the resolved CPUs: the -mtune entry's latency and issue
// cost, and whether the -march entry has it.
struct InstructionCost {
    unsigned latency{1};
    unsigned issue{1};
    bool available{true};
    std::optional<unsigned> minimum_latency;
    std::optional<unsigned> minimum_issue;
};

struct PatchValueMaterializerEntry {
    std::string_view type_name;
    unsigned bits{};
    std::string_view feature;
    PatchAddressRepresentation patch_address{PatchAddressRepresentation::Unavailable};
    // The contiguous encoded field accepts a link-time symbol plus addend.
    bool supports_symbol_relocation{};
    // Repeated lexical uses can read one immutable cell without duplicating
    // its physical field. The target owns the read/encoding sequence.
    bool supports_shared_cell{};
};

struct AtomicWidthEntry {
    unsigned bits{};
    std::vector<std::string_view> features;
    bool integer_only{}; // and pointers
    unsigned required_alignment{};
    bool load_requires_writable{};
};

// Native fixed-vector widths exposed to target-independent vectorization.
// Empty feature names mean that the width is part of the architecture
// baseline. Integer and floating operations may become legal at different
// feature levels (for example AVX2 versus AVX on x86-64). `lane_bits` is
// the widest lane that the width's packed operations implement.
struct VectorWidthEntry {
    unsigned bits{};
    std::string_view integer_feature;
    std::string_view floating_feature;
    unsigned lane_bits{64};
    bool integer_lanes{true};
    unsigned floating_lane_bits{64};
    unsigned minimum_lane_bits{};
    bool supports(const Subtarget& subtarget, bool floating, unsigned element_bits) const;
};

// Source-level pointer spaces are distinct from Machine IR frame/outgoing
// memory regions. A zero width uses the selected ABI's address width. A
// target must opt into native lowering before a numbered space is accepted.
struct AddressSpaceEntry {
    std::uint32_t number{};
    unsigned pointer_bits{};
    std::uint64_t null_low{};
    std::uint64_t null_high{};
    bool generic{};
    bool readable{};
    bool writable{};
    bool executable{};
    bool volatile_by_default{};
    bool abi_transport{};
    bool native_lowering{};
    std::string canonical_name{};
    std::uint64_t base{};
    std::string base_object{};
    std::optional<ByteOrder> byte_order{};
    std::string source{};
};

enum class BitFieldOrder { LeastSignificantFirst, MostSignificantFirst };

// Target storage facts used before instruction selection. Pointer width comes
// from the selected ABI because architectures such as MIPS may expose more
// than one address model through one target module.
struct TargetDataLayout {
    ByteOrder byte_order{ByteOrder::Little};
    unsigned natural_alignment_limit{1};
    unsigned f80_storage_bytes{10};
    unsigned f80_alignment{1};
    BitFieldOrder bit_field_order{BitFieldOrder::LeastSignificantFirst};
    CodeAddressRepresentation code_addresses{CodeAddressRepresentation::Opaque};
    // The NaN encoding and propagation, unless the resolved subtarget has
    // `nan2008_feature`, which selects `nan2008_encoding`.
    floating::NanEncoding nan_encoding{};
    std::string_view nan2008_feature{};
    floating::NanEncoding nan2008_encoding{};
    // Whether unnamed bit-fields count for the alignment of their structure.
    bool unnamed_bit_field_alignment{};
    // The largest natural alignment of a fixed vector; zero aligns every
    // vector to its size.
    unsigned vector_alignment_limit{};
};

// Target-independent optimizations describe the value they need priced;
// target modules decide how expensive that value is for the resolved ISA and
// tuning CPU.  Costs are relative rematerialization units rather than literal
// instruction counts: one means cheap enough to recreate at a use, while a
// larger value can justify extending a live range.
struct IntegerConstantCostQuery {
    unsigned bits{};
    std::uint64_t low{};
    std::uint64_t high{};
    bool is_signed{};
};

enum class CostedIntegerOperation {
    Add,
    Subtract,
    ShiftLeft,
    Negate,
    // The low half of the product.
    Multiply,
    // The high half of the double-width product.
    MultiplyHigh,
    // A quotient or remainder.
    Divide,
    // The condition for a select, or an ordered comparison materialized
    // as a full-width zero or one.
    CompareLess,
    CompareGreaterEqualResult,
    // Extend a signed input of the queried width to a general register. Only
    // report a separate instruction, excluding forms folded at the use.
    SignExtend,
    // A naturally aligned integer load, excluding address generation.
    Load,
};

struct IntegerOperationCostQuery {
    unsigned bits{};
    bool is_signed{};
    // An immediate selected by the target, when that form is enabled.
    std::optional<std::uint64_t> immediate{};
    // Require a native form, excluding decompositions into smaller products.
    // Targets may describe these forms before their scalar optimization costs.
    bool native_only{};
    // Scale in bytes for an extension consumed by an indexed address.
    std::optional<std::uint64_t> index_scale{};
};

// Bit operations on an unsigned operand, which MIR lowers to the target's
// own instructions or to inline sequences of ordinary operations.
enum class CostedBitOperation {
    CountLeadingZeros,
    CountTrailingZeros,
    PopulationCount,
    ByteSwap,
    RotateLeft,
    RotateRight,
};

// A choice between two computed values of one scalar type. The condition is
// a boolean or, with `floating_comparison`, a comparison of two floating
// values as wide as the selected ones, which the target may fuse into it.
struct SelectCostQuery {
    unsigned bits{};
    bool floating{};
    bool floating_comparison{};
    // Both selected values are constants the target can encode directly.
    bool constant_operands{};
};

// Cost of replacing the transfers of a single-result scalar diamond.
struct SelectSizeQuery {
    SelectCostQuery value;
    bool tests_zero{};
    bool has_second_transfer{};
    bool selects_decrement_on_zero_test{};
    // The test orders an arithmetic result against zero. The two arms
    // choose that result or add a constant to it.
    std::optional<std::uint64_t> sign_adjustment;
    // An ordered < or > selects between its two floating operands.
    bool ordered_extremum{};
};

// Contiguous loads or stores of `bytes` bytes each, scalar or vector,
// starting at an address aligned to `alignment` bytes.
struct MemoryAccessCostQuery {
    unsigned bytes{};
    unsigned alignment{};
    bool store{};
    bool vector{};
    bool constant_zero{};
    unsigned count{1};
};

// Consecutive same-type floating stores, with the first store's address
// available for the packed access. This executable-cost screen proposes
// packs for the subsequent code-and-literal size observation.
struct ConstantStorePackCostQuery {
    unsigned element_bits{};
    unsigned vector_bits{};
    bool all_zero{};
};

// A packed operation that target-independent vectorization creates on
// vectors of `vector_bits` holding lanes of `element_bits`; a uniform shift
// moves every lane by one immediate amount.
enum class CostedVectorOperation {
    Add,
    Subtract,
    Multiply,
    Divide,
    BitAnd,
    BitOr,
    BitXor,
    ShiftLeft,
    ShiftRightArithmetic,
    ShiftRightLogical,
    Compare,
    // The lane-wise minimum or maximum of two integer vectors.
    Extremum,
    Select,
    ExtractOrdered,
    // Accumulator-first scalar additions of each lane, including extracts.
    AddOrdered,
    // The memory element width and the packed floating result/input width.
    LoadSignedToFloat,
    LoadUnsignedToFloat,
    StoreFloatToSigned,
    StoreFloatToUnsigned,
    SelectNonnegative,
    // Integer lane operations on equal-width vectors. Differences
    // return the unsigned magnitude, regardless of input signedness.
    UnsignedRoundedAverage,
    UnsignedSaturatingAdd,
    // Low half of the exact signed product shifted right by lane bits
    // minus one. No rounding or saturation at the negative endpoint.
    SignedFractionalMultiply,
    SignedAbsoluteDifference,
    UnsignedAbsoluteDifference,
    // Partial reductions. Only the sum of all result lanes modulo
    // 2^32 is defined. A target may partition the inputs differently.
    ByteSum, ByteDistanceSum, EqualByteCount, SignedPairProducts,
    // Extend one half of a register, or join two registers in order.
    SignExtendLow, SignExtendHigh, ZeroExtendLow, ZeroExtendHigh,
    TruncateLanes, SaturateSigned, SaturateSignedToUnsigned, SaturateUnsigned,
    // The low bits after a logical right shift by an immediate (1..result bits).
    // Rounding adds half a unit before the shift.
    ShiftNarrow, RoundShiftNarrow,
    SignedMultiplyHigh, UnsignedMultiplyHigh,
    SignedPairSum, UnsignedPairSum,
    // One integer vector in and out. Counts (including clz/ctz of
    // zero) fit in the input lane. Rotation amounts are reduced.
    LaneClz, LaneCtz, LanePopcount, LaneBswap, LaneRotateLeft, LaneRotateRight,
    MaskedStore,
    SignExtendHalfWidth,
    ZeroExtendHalfWidth,
    SignExtendQuarterWidth,
    ZeroExtendQuarterWidth,
    WideningMultiply,
    PairedWideningMultiply,
    WideningMultiplyAdd,
    WideningMultiplySubtract,
    FloatToSignedInteger,
    FloatToUnsignedInteger,
    // Equal-width conversions. A saturating conversion maps a NaN to
    // zero. A bounded conversion requires a range proof in the planner.
    SignedLanesToFloat, UnsignedLanesToFloat,
    SaturatingFloatToSigned, SaturatingFloatToUnsigned, BoundedFloatToSigned,
    PackSignedToFloat,
    BroadcastWord,
    SplicePrevious,
    PackBytePairs,
    ClampWordToByte,
    PackFourBytes,
    ExtractWordPairs,
    BroadcastFloat,
    InsertFloat,
    ExtractFloat,
    JoinFloatPair,
    AlternatingSubtractAdd,
    MultiplyByElement,
    InsertFloatLoad,
    // A general register into a lane.
    InsertInteger,
};

// A lane index addresses the concatenation of one or two equal vectors.
// A recipe numbers its inputs 0 and 1, then its results from 2 upwards.
// The selector owns the instruction, arrangement and immediate of each step.
struct LanePermutation {
    unsigned element_bits;
    bool floating;
    std::span<const std::uint8_t> lanes;

    unsigned count() const { return static_cast<unsigned>(lanes.size()); }
    unsigned bits() const { return count() * element_bits; }
};

struct PermutationStep {
    InstructionCostId instruction;
    unsigned left{}, right{}, immediate{}, element_bits{};
};

struct PermutationRecipe {
    std::vector<PermutationStep> steps;
    unsigned issue{};
};

struct VectorOperationCostQuery {
    CostedVectorOperation operation{CostedVectorOperation::Add};
    unsigned element_bits{};
    unsigned vector_bits{};
    bool floating{};
    bool uniform_shift{};
    // The target may select an ordered accumulator-first extract/add chain
    // as one unit. The extraction cost excludes the additions themselves.
    bool ordered_chain{};
    std::optional<std::uint64_t> constant_multiplier{};
    // A comparison or an extremum orders its lanes without a sign.
    bool unsigned_order{};
    // Both factors were widened from half-width lanes. The extensions
    // remain in the graph and are priced separately.
    enum class Extension { None, Zero, Sign };
    Extension factors{Extension::None};
    unsigned lane_shift{};
};

// Function facts that affect the target's allocation palette before selection.
struct RegisterPressureQuery {
    std::vector<const AbiEntry*> interfaces;
    // Target-classified boundary channels; absent means unknown transport.
    std::optional<std::vector<std::string_view>> interface_registers;
    unsigned integer_bits{};
    unsigned floating_bits{};
    bool constrained{};
    bool frame_pointer{};
};

struct RegisterPressureBank {
    std::string_view register_class;
    unsigned register_bits{};
    unsigned vector_bits{};
    std::vector<std::string_view> registers;
    unsigned scratch_registers{};
    // Headroom kept free where a value crosses calls.
    unsigned call_scratch_registers{};
    // Cycles of scheduling slack lost when a loop load takes the last color.
    unsigned loop_load_interlock{};
    // The part of a register that a scalar of this width takes alone, or zero
    // where each scalar takes a register. Scratch registers count as parts.
    unsigned part_bits{};
};

struct RegisterPressureModel {
    RegisterPressureBank integer;
    RegisterPressureBank floating;
    // The allocator prices spills by loop: what a loop does not read waits in
    // memory, and an invariant without a register costs a load or is formed
    // again. Loops need registers only for what they read.
    bool spills_around_loops{};
};

// Issue work for the same complete rows using a structure instruction
// or ordinary transfers. Ordinary excludes the transpose itself.
struct InterleavedAccessCost {
    unsigned structure{}, ordinary{};
};

struct TargetCostModel {
    using IntegerConstantMaterializationCost =
        unsigned (*)(const Subtarget&, const IntegerConstantCostQuery&);
    // The instructions on the operation's result path, or none when the
    // form is undescribed or unavailable at that width. A
    // multiply-high with instructions is also legal in MIR at that width.
    using IntegerOperationInstructions = std::vector<InstructionCostId> (*)(
        const Subtarget&, CostedIntegerOperation,
        const IntegerOperationCostQuery&);

    // The instructions on the result path of the target's own lowering of a
    // bit operation at that width, the cheapest one the -march CPU has by
    // the -mtune costs, or none.
    using BitOperationInstructions = std::vector<InstructionCostId> (*)(
        const Subtarget&, CostedBitOperation, unsigned bits);
    // The width of a general register; a wider integer is a register pair.
    using IntegerRegisterBits = unsigned (*)(const Subtarget&);
    // The instructions a select adds to its condition and operands without
    // a branch, the cheapest the -march CPU has by the -mtune costs, or none
    // when the target branches.
    using SelectInstructions = std::vector<InstructionCostId> (*)(
        const Subtarget&, const SelectCostQuery&);
    // The instructions of the target's packed form of a vector operation, or
    // none when it computes the lanes one at a time.
    using VectorOperationInstructions = std::vector<InstructionCostId> (*)(
        const Subtarget&, const VectorOperationCostQuery&);
    // The instructions of a memory access, or zero when the target has no
    // sequence for it other than one access per byte; target options may
    // forbid some accesses.
    using MemoryAccessInstructions = unsigned (*)(
        const Subtarget&, const CompilerOptions&, const MemoryAccessCostQuery&);

    IntegerConstantMaterializationCost integer_constant_materialization{};
    IntegerOperationInstructions integer_operation{};
    BitOperationInstructions bit_operation{};
    IntegerRegisterBits integer_register_bits{};
    SelectInstructions select{};
    // Cost of an ordered floating comparison and a select of its two
    // inputs in one operation. Equality and unordered take the false arm.
    std::optional<unsigned> (*ordered_extremum_cost)(unsigned bits){};
    VectorOperationInstructions vector_operation{};
    std::optional<PermutationRecipe> (*lane_permutation)(const Subtarget&, const LanePermutation&){};
    InterleavedAccessCost (*interleaved_access)(const Subtarget&, const CompilerOptions&,
                                                const MemoryAccessCostQuery&, unsigned fields, unsigned lane_bytes){};
    // Allocation colors and emitter headroom for MIR loop profitability.
    RegisterPressureModel (*register_pressure)(
        const Subtarget&, const CompilerOptions&,
        const RegisterPressureQuery&){};
    // Extra address arithmetic of base + index * scale in a memory access
    // of bytes bytes, excluding a non-power-of-two scale's multiply.
    unsigned (*indexed_address)(const Subtarget&, std::uint64_t scale,
                                 unsigned bytes){};
    // Can a memory operand encode a scaled index and a byte displacement?
    bool (*indexed_displacement)(std::uint64_t scale, std::int64_t bytes){};
    // Can a memory operand of this access width encode this byte offset
    // from a base register?
    bool (*base_displacement)(std::uint64_t access_bytes, std::int64_t bytes){};
    // Can a memory access at this byte offset also advance its base?
    // Without writeback the pointer step costs one instruction.
    bool (*address_writeback)(const Subtarget&, const CompilerOptions&, std::uint64_t access_bytes,
                              std::int64_t offset, std::int64_t step){};
    // A restricted subset of the integer bank for ordinary ALU and
    // address operands (zero means no additional restriction).
    unsigned (*integer_operand_registers)(const Subtarget&){};
    MemoryAccessInstructions memory_access{};
    // Issue cost of an extra byte store and whether an ALU operation
    // can include an immediate shift of its second operand.
    std::optional<InstructionCostId> byte_store{};
    bool (*shifted_operand)(const Subtarget&){};
    struct PolynomialByteInstruction {
        InstructionFormId form;
        unsigned latency;
        unsigned input_bits;
    };
    // An instruction for one reflected, byte-at-a-time polynomial update.
    // Its arguments are the state and the byte in the specified carrier.
    // Reject expansions whose staging registers are reserved by the caller.
    std::optional<PolynomialByteInstruction> (*polynomial_byte)(
        const Subtarget&, const CompilerOptions&, AbiId, unsigned bits, std::uint64_t feedback){};
    // Cost of a bit-preserving scalar floating load or store for record
    // copies, or zero when the target has no such modeled access.
    unsigned (*floating_copy_access)(const Subtarget&, unsigned bytes,
                                     unsigned alignment){};
    // The -mtune cycles from reloading an integer of that many bits from
    // the frame until it can be used: the latency of its load.
    unsigned (*integer_reload_latency)(const Subtarget&, unsigned bits){};
    // Keep forward byte copy and fill as native operations where the target
    // has a more compact form than the portable loop.
    bool (*select_memory_intrinsics)(const CompilerOptions&){};
    // Representative arithmetic and edge copies of one floating width.
    struct FloatingInstructions {
        InstructionCostId add, subtract, multiply, divide, move;
        // Cycles between independent divides on the shared divider.
        unsigned divide_interval{};
        // Prefer fewer issued instructions on a latency tie from
        // this trip count onward. Zero leaves such loops scalar.
        unsigned ordered_tie_trips{};
    };
    // Bits contributed by each byte of a comparison mask in a GPR.
    // Zero where no such operation exists for the vector width.
    unsigned (*packed_mask_bits)(const Subtarget&, unsigned width){};
    // Additional delay when an integer operation consumes a packed
    // result. A search pays once per group, a reduction at the exit.
    unsigned (*vector_to_integer_delay)(const Subtarget&){};
    FloatingInstructions (*floating_instructions)(const Subtarget& target, unsigned bits){};
    // Estimated bytes per instruction of growth before instruction selection.
    unsigned inline_instruction_bytes{4};
    // Entry and return instructions for a wrapper that makes a returning call.
    unsigned inline_nonleaf_overhead{};
    // Integer uses can read an ordinary spill slot directly.
    bool integer_spill_operand{};
    // One instruction loads or stores two adjacent words.
    bool word_pair_access{};
    // Scalar floating selects consume a vector mask made from the condition.
    bool scalar_select_mask{};
    // Can select between two literal doubles with a bit-indexed table load.
    bool indexed_double_literal_select{};
    // A register-zero branch saves the comparison needed for an arbitrary bound.
    bool cheaper_zero_branch{};
    // Branches on a register's being zero without a comparison or flags.
    bool (*zero_test_branch)(const Subtarget&){};
    // The second instruction of a sum of two registers each reads the carry
    // of the first. Otherwise a comparison computes it.
    bool carry_flag{};
    // One multiplication gives both words of a product.
    bool (*long_product)(const Subtarget&){};
    // Branches on the equality of two registers without a comparison.
    bool equality_branch{};
    // A register of its own counts the passes of a loop without calls.
    bool count_register{};
    // Can test an integer against this immediate mask without a temporary.
    bool (*immediate_mask_test)(unsigned bits, std::uint64_t mask){};
    // Can set this bit of an integer with an immediate.
    bool (*immediate_bit_set)(unsigned bits, std::uint64_t bit){};
    // The instructions that move an integer's bits LEFT places up, or down
    // where that is negative, and clear the ones outside MASK; all ones keep
    // every bit.
    unsigned (*shifted_mask)(const Subtarget&, unsigned bits, int left, std::uint64_t mask){};
    // Can store this integer without forming it in a register?
    bool (*immediate_store)(unsigned bits, std::uint64_t value){};
    // Can branch on a single bit without forming the mask or flags.
    std::optional<InstructionCostId> bit_test_branch{};
    // Cost of transferring control on a computed condition.
    std::optional<InstructionCostId> conditional_branch{};
    // The instruction words of a conditional branch, with its delay slot.
    unsigned branch_words{1};
    std::optional<InstructionCostId> multiply_add{};
    std::optional<InstructionCostId> multiply_subtract{};
    unsigned (*scalar_conversion_instructions)(const Subtarget&, mir::CastOperation,
                                                unsigned source_bits, unsigned target_bits){};
    std::optional<int> (*select_size_delta)(
        const Subtarget&, const CompilerOptions&, const SelectSizeQuery&){};
    int (*constant_store_pack_saving)(
        const Subtarget&, const CompilerOptions&, const ConstantStorePackCostQuery&){};
};

// Direct typed instruction-memory addressing. These are encoding constraints,
// independent of ABI result/argument transport and managed address legalization.
struct InstructionAddressMode {
    unsigned pointer_bits{};
    unsigned register_bits{};
    std::string_view register_class;
    std::vector<std::uint32_t> address_spaces;
    std::vector<unsigned> index_scales;
    std::vector<std::string_view> forbidden_index_storage;
    unsigned displacement_bits{};
    std::string_view feature;
};

// An optional `$::feature::NAME` the target implements. A nonempty `option`
// gates it on that resolved boolean target option.
struct LanguageFeatureEntry {
    std::string_view name;
    std::string_view option;
    // The execution state can further restrict a CPU capability.
    bool (*available)(const CompilerOptions&){};
};

// An ELF ABI tag that model ABI entries of the architecture may request
// through `elf_abi_tag`; a nonzero `address_bits` restricts it to entries of
// that address width.
struct ElfAbiTagEntry {
    std::string_view name;
    unsigned address_bits{};
};


// A compiler intrinsic that the target lowers to a registry instruction is
// usable only where a form of that instruction is.
struct IntrinsicFormEntry {
    std::string_view intrinsic;
    std::string_view instruction;
};

// The kinds of operands that `instruction` model entries describe.
enum class OperandKind : std::uint8_t {
    Register,    // a register of `register_class`, encoded by its number
    Immediate,   // an integer from `minimum` to `maximum`
    Memory,      // a base register and a signed offset
    Label,       // a code address
    Expression,  // a value that only a macro consumes
};

// A width of register values that a machine instruction built-in accepts
// for an operand, with the feature that the width needs.
struct OperandWidth {
    unsigned bits{};
    std::string_view feature{};
    // Nonzero: the register holds a vector of integers of this width.
    unsigned lane_bits{};
};

// Bits of a relocated value in the instruction word: `width` bits of the
// value from its bit `low`, at bit `shift` of the word.
struct RelocatedSlice {
    unsigned shift{};
    unsigned width{};
    unsigned low{};
};

// An operand type that a target's `instruction` entries may name.
struct OperandType {
    OperandKind kind{};
    std::string_view register_class{};
    // The field values: register numbers, immediates, or what an encoder
    // makes of an operand's value.
    std::int64_t minimum{};
    std::int64_t maximum{};
    // A value that a relocation operator gives or layout settles has
    // `relocated_bits` bits, which go into the low bits of the word unless
    // `relocated_slices` places them.
    unsigned relocated_bits{};
    // Memory: the range of the offset's field values and the accessed
    // width, 0 for any.
    std::int64_t offset_minimum{};
    std::int64_t offset_maximum{};
    unsigned memory_bits{};
    // As an operand of a machine instruction built-in, which the type cannot
    // be unless `exposable`: register value widths, one form each; features
    // the operand needs or excludes; and immediates in register syntax.
    bool exposable{};
    std::vector<OperandWidth> widths{};
    std::vector<std::string_view> required_features{};
    std::vector<std::string_view> forbidden_features{};
    std::string_view immediate_prefix{};
    bool pc_relative_label{};
    bool entry_target{};
    // The target's identity of the type.
    std::uint16_t id{};
    // Where the word holds a relocated value, from its low bits up.
    std::vector<RelocatedSlice> relocated_slices{};
    // Encoded by the mnemonic or omitted in built-in assembly syntax.
    bool implicit_builtin{};
    // An operand supplied by the execution state or by a tied register.
    enum class Encoding { Field, Implicit, Tied } encoding{};
};

// A macro of the target's assembler that an entry's `macro` names, the
// operand kinds it takes, and the entries its expansion emits.
struct InstructionMacro {
    std::string_view name;
    std::vector<OperandKind> operands;
    std::vector<std::string_view> uses;
};

// An instruction that the backend selects, with each form it emits as
// "OPERANDS | EFFECTS", in the spelling of the entry's properties.
struct SelectedInstruction {
    std::string_view mnemonic;
    std::vector<std::string_view> forms;
};

// The facts by which models give a target its instruction table.
struct InstructionModel {
    unsigned instruction_bits{};
    std::optional<OperandType> (*operand_type)(std::string_view name){};
    // The number that encodes a register; none for one without.
    std::optional<unsigned> (*register_number)(std::string_view name){};
    std::vector<std::string_view> hazard_classes;
    std::vector<InstructionMacro> macros;
    // The register that macro expansions use as scratch.
    std::string_view macro_register;
    // The first entries of `TargetInfo::instruction_costs`, in the order of
    // the target's instruction enumeration.
    std::vector<SelectedInstruction> selected;
    // Encoded forms that the backend prices separately from their mnemonic.
    std::vector<std::string_view> costed_forms{};
    unsigned short_instruction_bits{};
    // Physical storage and the built-ins that adjust it by a constant.
    struct StackPointer {
        std::string_view storage{}, add{}, subtract{}, address{};
    } stack_pointer{};
    // Architectural state visible to explicit instructions in a naked body.
    bool fixed_operands{};
    bool two_register_popcount{};
    bool track_implicit_reads{};
    std::string_view arithmetic_flags{};
    std::vector<std::string_view> entry_resources{};
    std::string_view ordered_register_class{};
    std::vector<std::string_view> ordered_registers{};
};

// A machine instruction built-in name that no form gives, and why: an
// assembler macro, or an instruction whose operands or effects no built-in
// can express. `reason` completes "target instruction 'NAME' ".
struct UnexposedInstruction {
    std::string_view name;
    std::string reason;
};

// A target-triple prefix and the address width of the objects its triples
// produce, such as ELF32 for 32 and ELF64 for 64.
struct TriplePrefix {
    std::string_view prefix;
    unsigned address_bits{};
};

// Record extent and offsets in ABI layouts are measured in bits.
inline constexpr std::uint32_t max_record_transfer_bytes = std::numeric_limits<std::uint32_t>::max() / 8U;

enum class SoftwareFloatExpansion { None, Binary128, Binary32_64_128, Binary64_128 };

constexpr bool software_float_width(SoftwareFloatExpansion mode, unsigned bits) {
    return mode == SoftwareFloatExpansion::Binary32_64_128 ||
           (mode == SoftwareFloatExpansion::Binary64_128 && bits == 64) ||
           (mode != SoftwareFloatExpansion::None && bits == 128);
}

struct TargetInfo {
    std::string_view architecture;
    std::vector<TriplePrefix> triple_prefixes;
    TargetDataLayout data_layout;
    std::vector<RegisterEntry> registers;
    std::vector<PatchValueMaterializerEntry> patch_value_materializers;
    std::vector<InstructionEntry> instructions;
    // Widths that this architecture can implement without a runtime helper.
    // Individual backends still choose the concrete LL/SC, CAS, AMO, or CISC
    // sequence and may gate it on resolved subtarget features.
    std::vector<AtomicWidthEntry> lock_free_atomic_widths;
    std::vector<VectorWidthEntry> native_vector_widths;
    std::vector<OptionDefinition> options;
    const SubtargetTable* subtargets{};
    TargetCostModel cost_model;
    std::vector<AddressSpaceEntry> address_spaces;
    std::vector<InstructionAddressMode> instruction_address_modes{};
    std::vector<LanguageFeatureEntry> language_features{};
    std::vector<ElfAbiTagEntry> elf_abi_tags{};
    // Hazard resources that classes of instructions use or write implicitly.
    std::vector<HazardEventEntry> hazard_events{};
    std::vector<IntrinsicFormEntry> intrinsic_forms{};
    // The instructions `cpu` entries describe and `--print-costs` lists:
    // the backend's own, then each registry form's mnemonic.
    std::vector<InstructionCostEntry> instruction_costs{};
    // The instruction of each registry form, by InstructionFormId.
    std::vector<InstructionCostId> form_instructions{};
    // Names of a model table's instructions that no form gives.
    std::vector<UnexposedInstruction> unexposed_instructions{};
    // The order in which `--print-costs` lists `instruction_costs`; empty
    // lists them in table order.
    std::vector<InstructionCostId> cost_listing{};
    // How models give the target its instruction table, which then fills
    // `instructions`, `instruction_costs`, and `form_instructions`; none
    // when the target's table is compiled in.
    const InstructionModel* instruction_model{};
    // The registers that can hold the base of `data_base` model entries;
    // none when the target has no base-relative data addressing.
    std::vector<std::string_view> data_base_registers{};
    // The widest integer the native backend selects. MIR splits integers
    // twice as wide into halves first (mir::expand_wide_integers).
    unsigned (*selected_integer_bits)(const Subtarget&){};
    // Keep pair additions, subtractions, comparisons and conversions to
    // double for instruction selection.
    bool select_pair_arithmetic{};
    // Shifts by a register read the count modulo the width of the shifted
    // word or doubleword.
    bool modular_shift_counts{};
    // Cross's own assembler; none while objects of the target still go
    // through llvm-mc.
    IntegratedAssembler integrated_assembler{};
    // The ELF machine number of the target's objects, and the linker's
    // rules for them; none while the linker does not support the target.
    std::uint16_t elf_machine{};
    LinkerTarget linker{};
    // A local that asks for more alignment than the stack gives gets an
    // address of its own, which the body rounds up in a larger slot
    // (mir::ManagedSlot::rounded_alignment), instead of a frame that the
    // prologue realigns.
    bool round_overaligned_locals{};
    // A missing source lane limit leaves lane legality to the backend.
    std::optional<unsigned> max_source_integer_vector_lane_bits{};
    // Whether named variadic arguments may overlay their automatic locations.
    bool supports_manual_variadic_parameters{};
    // A doubleword store of a floating register represents f32 as f64.
    bool saves_f32_as_f64{};
    // The target can deliver a manual output or pass its cell on at a tail transfer.
    bool supports_manual_tail_outputs{};
    // The registered ABI places a naked function's automatic endpoints;
    // otherwise they must be explicit.
    bool places_naked_endpoints{};
    // Some vector instructions require register state promised by a profile.
    bool (*native_vectors_available)(const Subtarget&){};

    std::uint32_t record_transfer_limit_bytes{max_record_transfer_bytes};
    bool expand_wide_integer_vector_lanes{};
    // Shapes the selector accepts as a whole, including its own multi-register
    // forms. Split other shapes using native_vector_widths, down to scalars.
    bool (*select_vector)(const Subtarget&, unsigned lane_bits, unsigned lanes, bool floating){};
    // Whether the backend overlaps the passes of loops (-fmodulo-sched).
    bool (*overlaps_passes)(const Subtarget&){};
    // The bytes from the address of its memory operand on that hold all
    // that a registry form accesses: none if it accesses no memory, and no
    // number if it may do anything else there.
    std::optional<unsigned> (*form_access_bytes)(const InstructionEntry&){};
    // A native register shape can still lack a packed operation (e.g.
    // integer division). Legalize those operations lane by lane in MIR.
    bool legalize_vector_arithmetic{};
    bool vector_float_requires_fast_math{};
    unsigned narrow_before_vector_split{};
    SoftwareFloatExpansion (*software_float_expansion)(const Subtarget&, bool native_output){};
    // Extra feature switches for an out-of-line arithmetic routine.
    std::vector<std::string> (*shared_operation_features)(const Subtarget&){};
    bool reusable_native_fit_results{};
    bool supports_sample_capture{};
    bool supports_assembler_small_data{};
    bool descriptor_tls{};
    // Assembly for one address-sized DTP-relative offset in a DWARF expression.
    std::string (*dwarf_dtprel)(unsigned address_bytes, const std::string& symbol){};

    [[nodiscard]] bool matches(std::string_view triple) const;
    // The address width of `triple`'s objects; 0 when no prefix matches.
    [[nodiscard]] unsigned address_bits(std::string_view triple) const;
    [[nodiscard]] std::string_view default_abi(std::string_view triple) const;
};

const std::vector<const TargetInfo*>& all_targets();
const TargetInfo* target_for_triple(std::string_view triple);
// Language feature names (without `$::feature::`) available for the resolved
// target and options; target instruction-set extensions are listed separately.
std::vector<std::string_view> language_features(const CompilerOptions& options);
const AbiEntry* find_abi(const TargetInfo& target, std::string_view name,
                         std::string_view triple);
const AbiEntry* find_abi(const TargetInfo& target, AbiId id);
const RegisterEntry* find_register(const TargetInfo& target, std::string_view name);
[[nodiscard]] bool register_reserved(const TargetInfo& target, const CompilerOptions& options,
                                     const AbiEntry& abi, std::string_view name);
// Whether `abi` carries an argument or result in the register `name` names
// or in one sharing its storage.
bool abi_carries_register(const TargetInfo& target, const AbiEntry& abi,
                          std::string_view name);
const PatchValueMaterializerEntry* find_patch_value_materializer(
    const TargetInfo& target, std::string_view type_name);
bool patch_operand_accepts_type(const InstructionOperandEntry& operand, std::string_view type_name,
                               unsigned source_bits);
const InstructionEntry* find_instruction(const TargetInfo& target, std::string_view name);
// A source mnemonic can expose several typed forms.  `find_instruction` is
// retained for callers that need only an existence check or a canonical form;
// lowering should inspect every entry returned here.
std::vector<const InstructionEntry*> find_instruction_forms(
    const TargetInfo& target, std::string_view name);
bool target_has_instruction(const TargetInfo& target, std::string_view name);
[[nodiscard]] inline InstructionFormId instruction_form_id(
    const TargetInfo& target, const InstructionEntry& form) {
    return {static_cast<std::uint32_t>(&form - target.instructions.data())};
}
[[nodiscard]] inline const InstructionEntry& instruction_form(
    const TargetInfo& target, InstructionFormId id) {
    return target.instructions.at(id.value);
}
// Named entries have internal IDs separate from the source numbered spaces.
constexpr std::uint32_t first_model_address_space = std::uint32_t{1} << 31;
const AddressSpaceEntry* model_address_space(std::string_view name);
const AddressSpaceEntry* model_address_space(std::uint32_t id);
bool address_space_convertible(std::uint32_t from, std::uint32_t to, bool explicit_cast = false);
std::optional<UInt128> rebase_constant_pointer(UInt128 value, unsigned address_bits,
                                               std::uint32_t from, std::uint32_t to);
std::optional<std::uint32_t> join_model_address_spaces(std::uint32_t left, std::uint32_t right);
const AddressSpaceEntry* find_address_space(const TargetInfo& target,
                                            std::uint32_t number);
std::optional<InstructionCostId> find_instruction_cost(
    const TargetInfo& target, std::string_view name);
// Source pointer types require an explicitly registered native representation.
// Shared by ordinary HIR validation and pre-erasure expansion validation.
std::optional<std::string> address_space_type_error(const TargetInfo& target,
                                                   std::uint32_t number);

} // namespace cross
