// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backend/native/debug_info.hpp"
#include "backend/native/shared_endings.hpp"
#include "backend/native/symbols.hpp"
#include "backend/native/unwind_records.hpp"
#include "backend/native/probe_map.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/control_flow.hpp"
#include "target/abi_lowering.hpp"
#include "target/assembly_format.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/features.hpp"
#include "target/mips/issued_debug.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/native_backend.hpp"
#include "target/mips/select_operations.hpp"

#include <bit>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace cross::mips::detail {

bool occupies_fpr_pair(const Subtarget&, unsigned);

// Functions that must be emitted together for class hazard analysis.
std::unordered_set<std::uint32_t> hazard_group(const mir::ManagedModule&, const Subtarget&);

constexpr std::uint32_t fpr_physical_base = 32;

inline machine::PhysicalRegisterId staging_gpr(const machine::Function& function,
                                               unsigned slot) {
    return function.expansion_registers ? (*function.expansion_registers)[slot]
                                        : machine::PhysicalRegisterId{8 + slot};
}

// The color of the slot-th early definition of `value` in the class: a
// scratch that a naked function's expansion of `value` stages through.
inline std::optional<machine::PhysicalRegisterId> expansion_scratch(
    const machine::Function& function, const machine::Instruction& value,
    machine::VirtualRegisterClass kind, unsigned slot) {
    for (const auto& constraint : value.constraints) {
        if (constraint.kind != machine::OperandConstraint::Kind::Early ||
            constraint.role != machine::OperandConstraint::Role::Def) continue;
        const auto reg = value.defs[constraint.index];
        if (reg.kind != machine::RegisterKind::Virtual ||
            function.virtual_register_classes[reg.id] != kind) continue;
        if (slot-- == 0) return machine::storage_register(function, reg.id);
    }
    return std::nullopt;
}

// The definitions of `value` other than its expansion scratches.
inline std::size_t result_definitions(const machine::Instruction& value) {
    return value.defs.size() - static_cast<std::size_t>(std::ranges::count_if(value.constraints, [](const auto& constraint) {
        return constraint.kind == machine::OperandConstraint::Kind::Early &&
            constraint.role == machine::OperandConstraint::Role::Def;
    }));
}

inline machine::PhysicalRegisterId staging_gpr(const machine::Function& function,
                                               const machine::Instruction& value,
                                               unsigned slot) {
    const auto scratch = expansion_scratch(function, value, machine::VirtualRegisterClass::Integer, slot);
    return scratch ? *scratch : staging_gpr(function, slot);
}


constexpr machine::PhysicalRegisterId fcc0{64};

constexpr machine::PhysicalRegisterId hi_storage{65}, lo_storage{66};

// A full-width FPR operand occupies its even/odd pair on FR=0. A
// clobber naming the odd half, or an other-bank home, names one unit.
template <typename Visit>
void allocated_register_units(const Subtarget& subtarget, const machine::Function& function,
                              machine::Register value, bool homes, Visit visit) {
    bool home = false;
    if (value.kind == machine::RegisterKind::Virtual) {
        if (value.id >= function.virtual_register_assignments.size()) return;
        const auto color = function.virtual_register_assignments[value.id];
        const auto unit = !color && homes ? machine::home_register(function, value.id) : color;
        if (!unit) return;
        home = !color;
        value.id = unit->value;
    }
    if (value.id == 0) return;
    visit(value.id);
    if (!home && value.id >= fpr_physical_base && value.id < fcc0.value &&
        (value.id & 1U) == 0 &&
        occupies_fpr_pair(subtarget, value.mode.bits)) visit(value.id + 1);
}

using PhysicalSet = std::bitset<fcc0.value + 1>;

struct LoadReader {
    PhysicalSet reads;
    double probability;
};

// The planner keeps donor indices for debug placement and alternative
// entries. Scheduling within the gaps preserves all of those indices.
struct BoundSchedule {
    std::vector<std::vector<bool>> pinned;
    std::function<double(const machine::Block&, std::size_t, std::span<const std::size_t>)> cost;
};

struct BranchLoadGap {
    std::size_t load{};
    int spare{};
};

enum class MipsRelocation : std::uint16_t {
    Unspecified, Jump26, Hi, Lo, Highest, Higher, Call16, Got, GotPage, GotOfst,
    GpRelNegHi, GpRelNegLo, GpRel, GotDisp, GotTpRel, TpRelHi, TpRelLo, PcHi, PcLo,
};

class LoadTiming;

bool trap_order(const CompilerOptions& options, const hir::Function& entity);
std::optional<machine::PhysicalRegisterId> gpr_id(std::string_view name);
std::uint32_t encode_entry(const ModelInstruction& entry,
                           std::span<const std::int64_t> values,
                           std::span<const std::int64_t> bases = {});
std::string_view gpr_name(machine::PhysicalRegisterId id);
std::string_view fpr_name(machine::PhysicalRegisterId id);
std::optional<machine::PhysicalRegisterId> physical_register_id(
    std::string_view name);
std::string_view release6_condition_fpr(const Subtarget& subtarget);
machine::PhysicalRegisterId release6_condition_register(const Subtarget& subtarget);
bool fpr_words_through_memory(const Subtarget& subtarget);
bool is_aggregate(const hir::Module& module, hir::TypeId id);
const DataBaseOptions* object_data_base(const hir::Module& module,
                                        const CompilerOptions& options,
                                        const machine::SymbolOperand& symbol);
// Whether $sp leaves the bottom of the fixed frame, which $fp then addresses:
// for dynamic objects, or for outgoing arguments that need more alignment
// than the caller gives and no register to anchor an aligned frame.
bool has_dynamic_stack(const machine::Function& function);
std::uint32_t frame_realignment(const machine::Function& function);
bool phi_instruction(const machine::Instruction& instruction);
std::string jump_table_label(const hir::Module& module,
                             const machine::Function& function,
                             std::size_t index);
const DataBaseOptions* jump_table_data_base(const CompilerOptions& options,
                                            std::uint64_t bytes);
unsigned word_instructions(std::uint32_t word);
const DataBaseOptions* literal_data_base(const CompilerOptions& options);
bool prefer_integer_literal(const CompilerOptions& options, unsigned address_bits,
                            const machine::ImmediateOperand& immediate);
bool prefer_float_literal(const CompilerOptions& options, const Subtarget& subtarget,
                          unsigned address_bits, const machine::ImmediateOperand& immediate);
bool formed_value(const machine::Function& function, machine::Register value);
bool same_home_register(const machine::Function& function, machine::Register left,
                        machine::Register right);
const machine::SymbolOperand* low_part_symbol(const machine::Instruction& value);
bool bank_transfer(Opcode opcode);
bool trap_only(const machine::Instruction& value);
bool floating_predicate(Opcode opcode);
unsigned condition_latency(const Subtarget& subtarget,
                           const machine::Instruction& compare);
machine::Instruction select_float_condition(const Subtarget& subtarget,
                                            const machine::Instruction& branch);
machine::Instruction read_float_condition(machine::Instruction branch,
                                          const machine::Instruction& compare);
bool emits_nothing(const machine::Function& function,
                   const machine::Instruction& instruction);
bool in_frame_region(const machine::Instruction& value, machine::FrameRegion region);
bool movable_frame_save(const machine::Instruction& value);
bool displacement_access(const machine::Instruction& value, const Subtarget& subtarget);
bool prologue_save(const machine::Instruction& value);
std::span<const machine::Instruction> block_epilogue(const machine::Block& block);
std::size_t after_call(const machine::Block& block, std::size_t call);
bool is_frame_entry(const machine::Instruction& value);
bool frame_schedule_silent(const machine::Function& function,
                           const machine::Instruction& value);
unsigned load_latency(const Subtarget& subtarget, const machine::Instruction& load,
                      const machine::Function* function = nullptr);
unsigned load_gap(const Subtarget& subtarget, const machine::Instruction& load,
                  const machine::Function* function = nullptr);
PhysicalSet register_units(const Subtarget& subtarget, const machine::Function& function,
                           machine::Register value);
PhysicalSet register_units(const Subtarget& subtarget, const machine::Function& function,
                           const std::vector<machine::Register>& values);
PhysicalSet edge_entry_reads(const Subtarget& subtarget, const machine::Function& function,
                             machine::BlockId from, const machine::Block& target,
                             std::optional<std::size_t> moved = {},
                             const std::function<bool(std::size_t)>& omitted = {},
                             std::size_t first = 0, std::size_t* consumer = nullptr);
EdgeCounts profiled_edges(const machine::Function& function);
double edge_probability(const EdgeCounts& edges, const machine::Block& source,
                        machine::BlockId target);
// A taken-only word saves one issue cycle. Price the opportunity
// lost to an annulled slot on the other edge in the same units.
inline std::int64_t likely_slot_gain(std::uint64_t taken, unsigned saved = 1) {
    return static_cast<std::int64_t>(taken * saved) -
           static_cast<std::int64_t>(branch_certain - taken);
}
double successor_load_wait(const LoadTiming& timing, std::span<const LoadReader> followers);
bool order_test(const machine::Instruction& word);
std::optional<BranchLoadGap> branch_load_gap(
    const Subtarget& subtarget, const machine::Function& function,
    const std::vector<machine::Instruction>& code);
bool returns_twice_or_interrupt(const hir::Function& entity);
bool register_interface(const SignatureLayout& layout);
unsigned storage_size(const hir::Module& module, hir::TypeId id,
                      const TargetInfo& target);
const AbiEntry* abi_model(AbiId id);
const AbiRegisterBank* abi_bank(const AbiEntry& abi, std::string_view name);
bool abi_clobbers(const AbiEntry& abi, std::string_view name, bool pic);
// Whether a call's interface lets the callee change special storage, such as
// "hi".
bool call_changes(const hir::Module& module, const machine::Instruction& call, std::string_view name);
bool local_symbol(const hir::Module& module, const machine::SymbolOperand& symbol);
bool got_symbol(PicModel pic, const hir::Module& module,
                const machine::SymbolOperand& symbol);
const hir::Object* thread_local_object(const hir::Module& module,
                                       const machine::SymbolOperand& symbol);
bool initial_exec(PicModel pic, const CompilerOptions& options, const hir::Object& object);
// Whether %lo alone is an address: the RSP has 4096 bytes of data memory.
bool low_addresses(const Subtarget& subtarget, const CompilerOptions& options);
// Whether whole vectors reach 16-byte constants from $zero.
bool low_constants(const Subtarget& subtarget, const CompilerOptions& options);
const hir::Object* pcrel_object(const Subtarget& subtarget, const CompilerOptions& options,
                                const hir::Module& module, const machine::SymbolOperand& symbol);
bool binds_variadic_state(const hir::Function& entity);
bool binds_variadic_kind(const hir::Function& entity, const AbiEntry& abi,
                         AbiVariadicStateKind kind);
// A fully custom function that is not naked.
bool managed_fully_custom(const hir::Module& module, const hir::Function& entity);
std::bitset<64> manual_writes(const Subtarget& subtarget, const hir::Module& module,
                              const hir::Function& entity);
void apply_dynamic_plan(const hir::Module& module, const hir::Function& entity,
                        SignatureLayout& layout);
bool keeps_whole(const hir::Function& entity, std::string_view name, bool word_addresses);
bool planned_preserves(const hir::Function& entity, std::string_view name);
bool planned_preserves(const hir::Function& entity, std::string_view name,
                       const machine::Function& body);
const AbiEntry* managed_abi_model(const hir::Module& module,
                                  const hir::Function& function,
                                  const Subtarget& subtarget,
                                  const CompilerOptions& options);
std::uint16_t kept_register_bits(const hir::Module& module, const Subtarget& subtarget,
                                 const CompilerOptions& options,
                                 const machine::Function& function,
                                 machine::PhysicalRegisterId reg);
struct ManagedSignatureLayout : SignatureLayout {
    // Addressed outputs are incoming pointer channels. Direct outputs are
    // captured by the caller after the call. Automatic cells use ABI pointers.
    std::vector<std::optional<ValuePiece>> manual_outputs;
};

struct ManagedSignatureClassification {
    ManagedSignatureLayout layout;
    ClassificationError error;
    std::size_t error_value;
    bool error_in_results;

    explicit operator bool() const { return error == ClassificationError::None; }
};

std::optional<ManagedSignatureLayout> classify_managed_interface(
    const hir::Module& module, const hir::Function& entity,
    const Subtarget& subtarget, const AbiEntry& abi);
ManagedSignatureClassification classify_signature_layout(
    const hir::Module& module, const Subtarget& subtarget,
    const hir::FunctionSignature& entity, const AbiEntry& abi,
    std::span<const hir::TypeId> actual_types = {},
    Diagnostics* diagnostics = nullptr, SourceLocation location = {});
std::optional<SignatureLayout> naked_signature_layout(
    const hir::Module& module, const Subtarget& subtarget,
    const AbiEntry& abi, const hir::FunctionSignature& signature,
    std::span<const hir::TypeId> actual_types = {});
bool compatible_result_pieces(const std::vector<ValuePiece>& caller, const std::vector<ValuePiece>& callee);
// The interface through which `function` receives its arguments: its naked
// interface or the one that selection gives it.
std::optional<SignatureLayout> entry_layout(const hir::Module& module, const Subtarget& subtarget,
                                            const CompilerOptions& options, const hir::Function& function);
// The stack alignment a function with this interface assumes at entry.
std::uint32_t interface_stack_alignment(const SignatureLayout& layout,
                                        const AbiEntry& transport,
                                        const AbiEntry* registered);
std::optional<std::pair<const AbiEntry*, ManagedSignatureLayout>>
classify_call_site(const hir::Module& module, const Subtarget& subtarget,
                   const CompilerOptions& options,
                   const machine::Instruction& call);
std::optional<std::string_view> assigned_gpr(
    const machine::Function& function,
    machine::Register value);
bool split_hilo_start(Opcode opcode);
bool split_hilo_read(Opcode opcode);
Instruction multiply_start_word(const Subtarget& subtarget, const machine::Instruction& value);
std::string_view integer_word_mnemonic(Opcode opcode);
Opcode invert_branch(Opcode opcode);
const ModelInstruction& registry_entry(const TargetInfo& target, const InstructionEntry& form);
bool safe_assembly_text(std::string_view text);
std::string assembly_symbol(std::string_view symbol);
std::string symbol_expression(const machine::SymbolOperand& symbol);
std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment);
std::string_view mips_relocation_name(machine::TargetRelocationId id);
machine::TargetRelocationId relocation_id(MipsRelocation kind);
machine::SymbolOperand relocated(machine::SymbolOperand symbol, MipsRelocation kind);

// Advance the issue clock through a concrete order. A reader waits until
// all its loaded inputs are ready. A wait already paid advances the clock
// for later readers too. A skipped index represents an issued NOP.
class LoadTiming {
public:
    LoadTiming(const Subtarget& subtarget, const machine::Function& function)
        : subtarget_(subtarget), function_(function) {}

    unsigned wait(const PhysicalSet& reads) const {
        if (cycle_ >= last_ready_) return 0;
        unsigned ready = cycle_;
        for (std::size_t unit = 0; unit < ready_.size(); ++unit)
            if (reads.test(unit)) ready = std::max(ready, ready_[unit]);
        return ready - cycle_;
    }

    void issue(const machine::Instruction* value = nullptr, bool price_multiply = false) {
        if (!value) {
            ++cycle_;
            return;
        }
        if (cycle_ < last_ready_) {
            if (value->kind == machine::InstructionKind::Call) {
                if (const auto* target = std::get_if<machine::RegisterOperand>(&value->operands.front()))
                    stall(register_units(subtarget_, function_, target->value));
            } else if (value->kind != machine::InstructionKind::Return) {
                stall(register_units(subtarget_, function_, value->uses));
            }
            if (value->kind != machine::InstructionKind::Call)
                for (const auto reg : value->clobbers) write(reg, cycle_);
        }
        unsigned issue_cycles = 1;
        if (price_multiply) {
            const auto opcode = decode_opcode(value->opcode);
            if (opcode == Opcode::MulStart || opcode == Opcode::MultuStart) {
                const auto cost = subtarget_.instruction_cost(multiply_start_word(subtarget_, *value));
                issue_cycles = std::max(1U, cost.issue);
                hilo_ready_ = cycle_ + cost.latency;
            } else if (split_hilo_read(opcode) && cycle_ < hilo_ready_) {
                stalls_ += hilo_ready_ - cycle_;
                cycle_ = hilo_ready_;
            }
        }
        const auto gap = value->opcode == Opcode::FloatCondition
            ? condition_latency(subtarget_, *value) - 1
            : load_gap(subtarget_, *value, &function_);
        if (gap || cycle_ < last_ready_)
            for (const auto reg : value->defs) write(reg, cycle_ + gap + 1);
        cycle_ += issue_cycles;
    }

    void enter_callee(const machine::Instruction& call) {
        if (call.fixed_arguments && cycle_ < last_ready_)
            stall(register_units(subtarget_, function_, call.uses));
        ready_.fill(0);
        last_ready_ = cycle_;
    }

    unsigned stalls() const { return stalls_; }
    unsigned cycles() const { return cycle_; }

private:
    void stall(const PhysicalSet& reads) {
        const auto cycles = wait(reads);
        cycle_ += cycles;
        stalls_ += cycles;
    }
    void write(machine::Register reg, unsigned ready) {
        allocated_register_units(subtarget_, function_, reg, true, [&](std::size_t unit) {
            ready_[unit] = ready;
            last_ready_ = std::max(last_ready_, ready);
        });
    }

    const Subtarget& subtarget_;
    const machine::Function& function_;
    std::array<unsigned, PhysicalSet{}.size()> ready_{};
    unsigned cycle_{};
    unsigned last_ready_{};
    unsigned hilo_ready_{};
    unsigned stalls_{};
};

// Follow the existing doubleword materialization, leaving LI of a signed
// word to the caller. The callback gets the instruction, whether it reads
// the register it writes, and its immediate field.
template <typename Emit>
void immediate_parts(std::uint64_t value, unsigned bits, Emit emit, bool release6_upper = false) {
    const auto word = static_cast<std::int32_t>(value);
    if (bits <= 32 || static_cast<std::int64_t>(value) == word) {
        emit(Instruction::Li, false, word);
        return;
    }

    const auto shift = [&](Instruction op, Instruction op32, unsigned amount) {
        if (amount != 0) emit(amount >= 32 ? op32 : op, true, amount % 32U);
    };
    const auto low_bit = static_cast<unsigned>(std::countr_zero(value));
    const auto shifted = value >> low_bit;
    const auto high = static_cast<std::uint32_t>(value >> 32U);
    const auto low = static_cast<std::uint32_t>(value);
    const unsigned generic = (high ? word_instructions(high) : 0U) +
        ((low >> 16U) != 0 ? (high ? 3U : 2U) : 1U) +
        ((low & 0xffffU) != 0 ? 1U : 0U);
    const unsigned shift_cost = low_bit != 0 ? 1U : 0U;
    if (std::bit_width(shifted) <= 16 && 1U + shift_cost < generic) {
        emit(Instruction::Ori, false, static_cast<std::int64_t>(shifted));
        shift(Instruction::Dsll, Instruction::Dsll32, low_bit);
        return;
    }
    if ((shifted & (shifted + 1U)) == 0 && std::countl_zero(high) != 0 &&
        2U + shift_cost < generic) {
        emit(Instruction::Addiu, false, -1);
        shift(Instruction::Dsrl, Instruction::Dsrl32,
              64U - static_cast<unsigned>(std::bit_width(shifted)));
        shift(Instruction::Dsll, Instruction::Dsll32, low_bit);
        return;
    }
    if (release6_upper) {
        const auto [mid, top] = upper_immediates(value);
        if (word_instructions(low) + unsigned(mid != 0) + unsigned(top != 0) < generic) {
            emit(Instruction::Li, false, word);
            if (mid) emit(Instruction::Dahi, true, mid);
            if (top) emit(Instruction::Dati, true, top);
            return;
        }
    }
    if (high) emit(Instruction::Li, false, static_cast<std::int32_t>(high));
    if ((low >> 16U) != 0) {
        if (high) emit(Instruction::Dsll, true, 16);
        emit(Instruction::Ori, high != 0, low >> 16U);
        emit(Instruction::Dsll, true, 16);
    } else {
        emit(Instruction::Dsll32, true, 0);
    }
    if (low & 0xffffU) emit(Instruction::Ori, true, low & 0xffffU);
}

// An ordered comparison of a register with a constant right operand as
// SLTI/SLTIU: `x OP c` is `x < field`, or its complement. Registers hold
// `bits`-wide values sign-extended to the register, which keeps the unsigned
// order, so both forms compare against the sign-extended field.
struct CompareImmediate {
    bool is_unsigned{};
    std::int64_t field{};
    bool complement{};
};

std::optional<CompareImmediate> compare_immediate(Opcode predicate,
                                                  std::uint64_t constant,
                                                  unsigned bits);

// The integer instructions that materialize a predicate. Both the
// allocated split and the remaining spill path use the same word sequence.
template <typename Emit>
bool comparison_parts(Opcode predicate, const machine::ImmediateOperand* immediate,
                      machine::Register result, machine::Register left,
                      machine::Register right, Emit emit) {
    using R = machine::Register;
    const auto zero = R::physical_register({0}, left.mode);
    const auto temp = R{result.kind, result.id, left.mode};
    if (predicate == Opcode::CmpEq || predicate == Opcode::CmpNe) {
        auto tested = left;
        if (!immediate) {
            emit(Opcode::XorWord, temp, {left, right}, std::nullopt);
            tested = temp;
        } else if (immediate->value != 0) {
            const auto field = static_cast<std::int64_t>(immediate->value);
            const auto opcode = field > 0 ? Opcode::Xori :
                left.mode.bits > 32 ? Opcode::Daddiu : Opcode::Addiu;
            emit(opcode, temp, {left}, field > 0 ? field : -field);
            tested = temp;
        }
        if (predicate == Opcode::CmpEq)
            emit(Opcode::Sltiu, result, {tested}, 1);
        else
            emit(Opcode::Sltu, result, {zero, tested}, std::nullopt);
        return true;
    }

    if (immediate) {
        if (predicate == Opcode::CmpUgt && immediate->value == 0) {
            emit(Opcode::Sltu, result, {zero, left}, std::nullopt);
            return true;
        }
        const auto form = compare_immediate(predicate, immediate->value, left.mode.bits);
        if (!form) return false;
        emit(form->is_unsigned ? Opcode::Sltiu : Opcode::Slti,
             result, {left}, form->field);
        if (form->complement) emit(Opcode::Xori, result, {result}, 1);
        return true;
    }

    const auto opcode = predicate >= Opcode::CmpUlt ? Opcode::Sltu : Opcode::Slt;
    if (predicate == Opcode::CmpSgt || predicate == Opcode::CmpUgt ||
        predicate == Opcode::CmpSle || predicate == Opcode::CmpUle)
        std::swap(left, right);
    emit(opcode, result, {left, right}, std::nullopt);
    if (predicate == Opcode::CmpSle || predicate == Opcode::CmpUle ||
        predicate == Opcode::CmpSge || predicate == Opcode::CmpUge)
        emit(Opcode::Xori, result, {result}, 1);
    return true;
}

using BoundScheduler = std::function<void(machine::Function&, const BoundSchedule&)>;

std::string respell_registers(std::string_view operands, bool numeric_gprs);
void fill_issued_load_delays(HazardPass& hazards, const Subtarget& subtarget);

// The registers that an issued word itself reads and writes. Its effects
// cover the whole expansion that it belongs to.
struct IssuedRegisters {
    IssuedUnits reads, writes;
};
IssuedRegisters issued_registers(const Subtarget& subtarget, const IssuedInstruction& word,
                                 const ModelInstruction& form);
void schedule_issued_words(HazardPass& hazards, const Subtarget& subtarget, bool ordered_traps);
void print_function_code(std::ostream& output, std::string_view directives,
                         std::span<const PlannedCode> code, bool numeric_gprs,
                         const machine::Function& function, native::EndingRecorder& endings,
                         std::span<std::size_t> positions);

struct ActiveSignature {
    const AbiEntry* abi{};
    SignatureLayout layout;
};

// `successor` holds the moved operation. An edge plan also records the
// edge's own target, which differs when the edge passes through empty
// blocks. When the operation is all its block does before it branches
// on, `forward` names that branch's target, where the edge resumes.
struct SuccessorDelayEntry {
    machine::BlockId successor;
    std::size_t instruction{};
    std::uint32_t resume_id{};
    bool fused_compare{};
    bool elide_original{};
    std::optional<machine::BlockId> forward;
    machine::BlockId edge_target;
    // An ordinary branch's slot runs the operation on its other edge
    // too, where its result is dead.
    bool speculative{};
};
// A preceding block donates to the transfer in its unique successor.
struct CrossBlockDelay {
    machine::BlockId source;
    std::size_t instruction{};
    std::int64_t displacement{};
    bool keeps_exit_slot{};
};
struct FallthroughDelay {
    machine::BlockId block;
    std::size_t instruction{};
};

struct SlotPlanning {
    std::unordered_map<std::uint64_t, SuccessorDelayEntry> edges;
    std::unordered_map<std::uint32_t, SuccessorDelayEntry> resume;
    std::unordered_map<std::uint32_t, CrossBlockDelay> preceding;
    std::unordered_map<std::uint32_t, FallthroughDelay> fallthrough;
    std::unordered_map<std::uint32_t, std::size_t> lent;
    std::unordered_set<std::uint32_t> returned;
    std::unordered_set<std::uint32_t> forwarded;
    std::uint32_t resume_labels{};
};

struct ForwardedOperation {
    std::size_t instruction{};
    machine::BlockId target;
};

struct InstructionPosition {
    machine::BlockId block;
    std::size_t index{};
};

// The original branch is also the owner of an eligible primary edge
// slot. Secondary jumps and fused compares still use their edge record.
enum class BranchSlot { Ordinary, Successor, Phi };

struct EdgeJump {
    machine::Instruction transfer;
    machine::Instruction ordinary;
    bool successor_slot{};
    std::optional<machine::BlockId> probe_successor;
};

struct ConditionMaterialization {
    machine::Instruction compare;
    std::optional<machine::Instruction> before;
    std::optional<machine::Instruction> branch;
    std::optional<machine::Instruction> after;
    bool likely{};
    machine::Instruction label;
};

struct PhiEdgeProgram {
    std::optional<machine::Instruction> transfer;
    bool forwarded{};
};

struct FrameExit {
    std::span<const machine::Instruction> restores;
    machine::Instruction transfer;
    std::string resume_name;
    std::shared_ptr<const machine::Instruction> first_restore;
    bool elide_first{};
};

// The branch targets are local block numbers within this late split.
struct LocalProgram {
    std::vector<std::vector<machine::Instruction>> code;
    std::vector<machine::Instruction> selected;
    std::size_t consumed{1};

    machine::Instruction& append(unsigned block, Opcode opcode, std::vector<machine::Register> defs,
                                 std::vector<machine::Register> uses) {
        auto& word = code[block].emplace_back();
        word.opcode = opcode;
        word.defs = std::move(defs);
        word.uses = std::move(uses);
        return word;
    }

    void copy(unsigned block, machine::Register dst, machine::Register src) {
        append(block, Opcode::None, {dst}, {src}).kind = machine::InstructionKind::Copy;
    }

    machine::Instruction& transfer(unsigned block, unsigned target, Opcode condition = Opcode::None,
                                   std::vector<machine::Register> uses = {}) {
        auto& jump = append(block, Opcode::None, {}, std::move(uses));
        jump.kind = condition == Opcode::None ? machine::InstructionKind::Branch
                                              : machine::InstructionKind::ConditionalBranch;
        jump.condition_predicate = condition;
        jump.operands.emplace_back(machine::BlockOperand{{target}});
        machine::Instruction nop;
        nop.opcode = Opcode::Nop;
        jump.delay_slot = std::make_shared<const machine::Instruction>(std::move(nop));
        return jump;
    }
};

struct ConditionalTransfer {
    machine::Instruction word;
    bool likely{};
    bool successor_slot{};
    std::optional<machine::BlockId> probe_successor;
    std::optional<machine::BlockId> copy_stub;
    std::optional<machine::BlockId> after_slot;
};

enum class ReturnRoute { Direct, InlineFrame, SharedJump, SharedFallthrough };

struct BlockPlan {
    // A donor remains in the allocated stream for debug locations and
    // existing frame/home queries, but its source position emits no code.
    // The optional consumer identifies where its location change is deferred.
    std::unordered_map<std::size_t, std::optional<InstructionPosition>> moved;
    // Explicit operations before the exit, or before the indicated load reader.
    std::vector<machine::Instruction> before_exit;
    std::optional<std::size_t> advance_slot_before;
    std::optional<machine::Instruction> condition_branch;
    std::optional<ConditionalTransfer> primary;
    std::optional<ConditionalTransfer> phi_branch;
    std::optional<EdgeJump> edge_jump;
    std::optional<FrameExit> epilogue;
    ReturnRoute return_route{ReturnRoute::Direct};
    std::optional<machine::Instruction> exit_word;
    std::optional<machine::Instruction> fallthrough;
    bool returns_on_edge{};
    bool return_edge_copies{};
    const machine::Instruction* edge_result{};
    std::unordered_map<std::size_t, ConditionMaterialization> conditions;
    std::unordered_map<std::size_t, LocalProgram> programs;
    std::unordered_map<std::size_t, std::vector<machine::Instruction>> calls;
    std::optional<SuccessorDelayEntry> resume;
    std::string resume_name;
    std::vector<SuccessorDelayEntry> edges;
    std::optional<machine::BlockId> taken_edge;
    std::optional<ForwardedOperation> phi_forward;
    std::shared_ptr<const machine::Instruction> phi_slot;
    bool inspect_likely_phi{};
    bool forwarded_or_returned{};
    bool filled_from_neighbor{};
    std::optional<InstructionPosition> slot_source;
    BranchSlot branch_slot{BranchSlot::Ordinary};
};

using DataPrograms = std::unordered_map<const machine::Instruction*, std::vector<machine::Instruction>>;

struct BlockTransfers {
    std::vector<BlockPlan> blocks;
    std::vector<machine::BlockId> emitted_blocks;
    std::vector<InstructionPosition> bindings;
    std::unordered_map<std::uint64_t, PhiEdgeProgram> phi_edges;
    std::uint32_t resume_labels{};
    std::array<std::optional<FrameExit>, 2> shared_epilogues;

    const BlockPlan& block(machine::BlockId id) const { return blocks[id.value]; }

    const SuccessorDelayEntry* edge(machine::BlockId from, machine::BlockId to) const {
        const auto& edges = block(from).edges;
        const auto found = std::ranges::find(edges, to, &SuccessorDelayEntry::edge_target);
        return found == edges.end() ? nullptr : &*found;
    }
};

// Edge plans are keyed by source and CFG target: a conditional branch
struct FloatLiteral {
    std::uint64_t bits{};
    unsigned width{};
    std::string label;
};

struct IntegerLiteral {
    std::uint64_t bits{};
    std::string label;
};

struct VectorLiteral {
    machine::ImmediateOperand value;
    std::string label;
};

struct UnitLiterals {
    std::vector<VectorLiteral> vectors;
    std::vector<FloatLiteral> floats;
    std::vector<IntegerLiteral> integers;
};

struct AssignedPhiCopy {
    machine::Register source;
    machine::Register target;
};

struct DelayPlan {
    std::size_t candidate{};
    std::int64_t displacement{};
};

struct ExitSlot {
    const machine::Instruction* occupant{};
    bool fixed{};
};
struct DeferredLocations {
    std::uint32_t block{};
    std::size_t consumer{};
    std::vector<native::DebugLocation> written;
    // Where the deferred instruction stood.
    std::uint32_t source_block{};
    std::size_t source{};
};



// Working state for one function or one measurement of that function.
struct FunctionPlan {
    explicit FunctionPlan(const Subtarget& subtarget)
        : hazards(subtarget.target(), release2(subtarget), &subtarget.hazard_stages()) {}

    DataPrograms data;
    // The source position of the instructions being printed, and the
    // innermost inlined call they come from.
    SourceLocation pending_location;
    std::optional<mir::InlineSiteId> pending_site;
    std::optional<native::ProbeMap> probe_map;
    std::vector<bool> probe_uncovered;
    std::span<const mir::ProbeOrigin> block_probes;
    std::span<const mir::ProbeOrigin> edge_probes;
    const machine::Instruction* probe_call{};
    // Whether .cfi directives describe the active function, the state they
    // describe, and that of a frame program's body.
    bool cfi{};
    native::CfiState cfi_state;
    native::CfiState cfi_body;
    std::optional<native::UnwindRecords> records;
    // Complex and explicitly unwindable entry/exit sequences stay pinned.
    bool pinned_frame{};
    bool emitting_cold{};
    // For the function being emitted under -mabicalls: whether it reads
    // $gp, which it then sets up at entry or, when its ABI preserves $gp,
    // after saving the incoming value in its prologue; the calls after
    // which it reloads $gp from its frame; and the GOT accesses emitted.
    unsigned entry_alignment{4};
    machine::PhysicalRegisterId got_base{28};
    bool gp_setup{};
    bool gp_after_prologue{};
    std::unordered_set<const machine::Instruction*> gp_reloads;
    bool gp_used{};
    // Directive offsets in the issued stream refer into this buffer.
    std::ostringstream directives;
    std::optional<IssuedDebug> issued_debug;
    const machine::Function* issued_function{};
    HazardPass hazards;
    // Counts the instructions and the labels that code reaches, so that
    // what -g adds between them leaves the code alone.
    std::unordered_set<std::uint32_t> emitted_patch_cells;
    std::optional<ActiveSignature> active_signature;
    // Whether calls must account for a moving stack pointer.
    bool dynamic_stack{};
    std::uint32_t frame_size{};
    mir::StackUsage stack_usage;
    // Alignment of $fp in a realigned frame, or zero.
    std::uint32_t realignment{};
    // The register that holds a realigned dynamic frame's bottom, and where
    // its incoming value is saved.
    std::string_view anchor;
    std::uint32_t saved_anchor_offset{};
    std::uint32_t saved_fp_offset{};
    std::uint32_t saved_fp_bytes{};
    std::uint32_t saved_ra_offset{};
    // Blocks of the active function that run with its frame, and whether the
    // code being emitted does.
    std::vector<bool> framed;
    std::vector<bool> duplicated_epilogues;
    bool frame_active{true};
    // The separately wrapped registers' saves in effect on entry to each
    // block, by block ID.
    std::vector<std::vector<machine::FrameEffect>> component_entry_saves;
    SourceLocation function_location;
    // The register that addresses the locals. In a realigned frame that is
    // $sp, where $fp may only anchor the incoming frame.
    std::uint32_t local_frame_base{29};
    bool saves_fp{};
    bool saves_ra{};
    bool has_call{};
    std::uint32_t next_label{};
    // The layout of the call whose delay slot candidates are scanned.
    const SignatureLayout* call_slot_layout = nullptr;
    // Registry forms in this function and whether any form accesses
    // physical registers outside its operands.
    std::vector<const InstructionEntry*> hazard_forms;
    bool opaque_forms{};
    // Registers a naked function being emitted may write.
    std::optional<std::unordered_set<std::string>> naked_writable;
    std::vector<FloatLiteral> float_literals;
    std::vector<IntegerLiteral> integer_literals;
    std::vector<VectorLiteral> vector_literals;
    UnitLiterals* shared_literals{};
    bool used_shared_literals{};
    std::string epilogue_label;
    // Whether the function's operations that may raise a trapped floating
    // exception keep their order (trap_order).
    bool traps_in_place{};
    // The source position of the shared epilogue: that of the last return
    // through it.
    SourceLocation epilogue_location;
    std::optional<mir::InlineSiteId> epilogue_site;
    // Blocks the emitted layout omits.
    std::unordered_set<std::uint32_t> skipped_layout;
    // Each block's place in the layout, by block, and the places the
    // emitted layout keeps (index_layout).
    std::vector<std::size_t> layout_positions;
    std::set<std::size_t> kept_layout;
    // Each virtual register's first home slot, by register
    // (index_spill_homes).
    std::vector<std::optional<std::size_t>> spill_homes;
    // Physical registers live into each block after its PHIs, by block id;
    // empty when the function's registers are not all modeled.
    ReturnPaths return_paths;
    std::vector<PhysicalSet> live_in;
    // The static object address each GlobalAddress register holds.
    std::unordered_map<std::uint32_t, machine::SymbolOperand>
        static_addresses;
    EdgeCounts profile_edges;
    // Blocks whose short back edge requires an empty delay slot.
    std::unordered_set<std::uint32_t> unfilled_slots;
    std::size_t emitted_instructions{};
    // Stores whose call reuses the caller's incoming argument area.
    std::unordered_set<const machine::Instruction*> sibling_stores;
    std::uint32_t emitting_block{};
    // -g: where the variables of the function being emitted are; the
    // instruction being emitted; and the places that each instruction a
    // later delay slot runs writes, which hold stale values until the
    // instruction whose slot runs it.
    std::optional<native::VariableLocations> locations;
    std::size_t emitting_index{};
    std::vector<DeferredLocations> deferred_locations;
};

class FunctionPlanner {
public:
    FunctionPlanner(const mir::ManagedModule& managed,
                    const hir::Module& hir_module,
                    const Subtarget& subtarget,
                    const CompilerOptions& options,
                    Diagnostics& diagnostics,
                    FunctionPlan& plan,
                    native::DebugInfo* debug = nullptr);
    void prepare_frame(machine::Function& function);
    bool lower_frame(machine::Function& function);
    void select_final_frames_and_calls(machine::Function& function);
    struct LoopReadCost {
        double loop{};
        unsigned words{};
        // Range of modeled cycles per sequence of original conditional blocks.
        std::map<std::vector<unsigned>, std::pair<unsigned, unsigned>> paths;
    };
    std::optional<LoopReadCost> loop_load_pre_cost(machine::Function function,
        std::span<const unsigned char> region, std::span<const std::uint64_t> frequencies,
        unsigned header, bool from_predicate, const BoundScheduler& scheduler);
    bool requires_branch_base(const machine::Function& function, const BoundScheduler& scheduler);
    std::unordered_set<std::uint32_t> probe_branch_bases(machine::Module& module, const BoundScheduler& scheduler);
    mir::ManagedAssembly run(machine::Module& module,
                             const std::function<BoundScheduler(Diagnostics&)>& make_scheduler);
    // Whether the function's literals join its unit's shared pool.
    bool shares_unit_literals(const hir::Function& entity) const {
        return entity.section || !native::own_section(entity, options_);
    }

private:
    std::unordered_set<std::uint32_t> shorten_pic_calls(machine::Module& module, const BoundScheduler& scheduler);
    bool branch_scratch_available(const machine::Function& function) const;
    bool prepare_function(machine::Function& function);
    bool may_end_short_loop(const machine::Function& function) const;
    bool lower_function_plan(machine::Function& function, const BoundScheduler& scheduler,
                             bool measure, bool* needs_branch_base);
    bool plan_function_code(machine::Function& function, const BoundScheduler& scheduler,
                            bool* needs_branch_base = nullptr);

    void partition_function(machine::Function& function);
    void index_layout(const machine::Function& function);
    void skip_layout(const machine::Function& function, machine::BlockId block,
                     bool skipped);
    std::vector<machine::BlockId>::const_iterator layout_position(
        const machine::Function& function, machine::BlockId block) const;
    std::optional<machine::BlockId> layout_successor(
        const machine::Function& function,
        machine::BlockId block) const;
    std::optional<machine::BlockId> layout_predecessor(
        const machine::Function& function,
        machine::BlockId block) const;
    bool last_in_layout(const machine::Function& function,
                        machine::BlockId block) const;
    bool move_bridge(const machine::Function& function, machine::BlockId from,
                     machine::BlockId to) const;
    bool forwardable_arm(const machine::Function& function, machine::BlockId to) const;
    // An expansion of several instructions can take $at, the staging
    // registers and $f0 to $f5 without naming them, so nothing that reads
    // or sets one of them may pass it. Allocated values need no check: the
    // expansion names the temporaries that allocation could give out.
    static PhysicalSet expansion_temporaries(const machine::Function& function);
    static bool names_temporary(const machine::Function& function, const machine::Instruction& instruction);
    bool may_take_temporaries(const machine::Function& function,
                              const machine::Instruction& instruction) const;
    bool may_lead(const machine::Function& function,
                  const std::vector<machine::Instruction>& instructions,
                  std::size_t first, std::size_t candidate,
                  bool speculative = false) const;
    bool profitable_edge_fill(const machine::Function& function,
                              const machine::Block& source, machine::BlockId edge,
                              const machine::Block& target, std::size_t candidate,
                              bool require_saving = false) const;
    void lead_branch_targets(machine::Function& function);
    bool place_jump_targets(machine::Function& function, const SlotPlanning& slots);
    static const machine::Block* find_block(const machine::Function& function,
                                            machine::BlockId id);
    std::optional<mir::FunctionAssembly> emit_function(machine::Function& function,
                                                       const BoundScheduler& scheduler);
    bool labeled_block(const machine::Function& function,
                       machine::BlockId id) const;
    bool no_output_prefix(const machine::Function& function,
                          const machine::Instruction& value) const;
    std::optional<machine::BlockId> branch_after(
        const machine::Function& function, const machine::Block& block,
        std::size_t first) const;
    machine::BlockId threaded_target(const machine::Function& function,
                                     machine::BlockId target) const;
    std::optional<machine::BlockId> falls_into_successor(
        const machine::Function& function, const BlockTransfers& layout,
        machine::BlockId id) const;
    bool falls_through_to(const machine::Function& function,
                          const BlockTransfers& layout, machine::BlockId block,
                          machine::BlockId target) const;

    void prepare_tail_returns(machine::Function& function);
    bool explicit_unwind() const;
    bool pinned_frame(const machine::Function& function) const;
    std::vector<bool> frame_uses(machine::Function& function);
    void materialize_frame(machine::Function& function);
    bool large_code_model() const;
    bool far_calls() const;
    bool got_call(const machine::Instruction& call) const;
    bool pc_relative_call(const machine::Function& function, const machine::Instruction& call) const;
    bool call_clobbers_gp(const machine::Instruction& call) const;
    bool reads_gp(const machine::Function& function, const machine::Instruction& value) const;
    void analyze_gp(const machine::Function& function);
    bool use_t9_got_base(const machine::Function& function) const;
    void prepare_gp_frame(machine::Function& function);
    machine::FrameAddressOperand call_frame_address(
        const machine::Function& function, std::string_view name) const;
    void append_control_frame_access(std::vector<machine::Instruction>& code,
                                     machine::Register data,
                                     machine::FrameAddressOperand address, bool load);
    void select_gp_entry(machine::Function& function);
    std::uint32_t address_bytes() const;
    void require_frame() const;
    bool direct_return() const;
    std::string_view frame_base() const;
    void index_spill_homes(const machine::Function& function);
    const machine::StackSlot* spill_slot(
        const machine::Function& function,
        machine::Register value) const;
    const machine::StackSlot* named_slot(
        const machine::Function& function,
        std::string_view name) const;
    std::int32_t slot_offset(const machine::Function& function,
                             machine::StackSlotId slot,
                             SourceLocation location);
    std::optional<ActiveSignature> classify_entity(
        const hir::Function& entity, SourceLocation location,
        std::span<const hir::TypeId> actual_types = {},
        bool definition = false);
    std::optional<ActiveSignature>
    classify_call(const machine::Instruction& call);
    std::optional<ActiveSignature>
    classify_interface(const hir::FunctionSignature& entity,
                       const AbiEntry* abi, SourceLocation location,
                       std::span<const hir::TypeId> actual_types,
                       bool definition = false);
    std::uint32_t variadic_home_reserve(
        const machine::Function& function) const;
    void select_frame_program(machine::Function& function, bool pinned = false);
    bool can_separate_saves(const machine::Function& function) const;
    void wrap_components(machine::Function& function, bool call_clobbers_only = false);
    bool can_shrink_wrap(const machine::Function& function) const;
    static std::optional<std::uint32_t> storage_id(
        const machine::Function& function, machine::Register value);
    void select_entry_unwind(machine::Function& function);
    bool doubleword_transfer(machine::Register value) const;
    std::uint32_t outgoing_size(const machine::Function& function);
    bool finalize_frame(machine::Function& function);
    std::string_view mandatory_tail_failure(const machine::Function& function,
        const machine::Instruction& call, const machine::Instruction& result);
    bool can_emit_tail_call(const machine::Function& function,
                            const machine::Instruction& call,
                            const machine::Instruction& result);
    void append_jump_address(std::vector<machine::Instruction>& code, machine::Register reg,
                             const machine::SymbolOperand& destination, bool got) const;
    void select_calls(machine::Function& function);
    void select_boundary_locations(machine::Function& function) const;
    void select_stack_probe(const machine::Function& function,
                            std::vector<machine::Instruction>& code, unsigned first_label);
    static void append_control_branch(std::vector<machine::Instruction>& code,
                                      Opcode opcode, unsigned label,
                                      std::vector<machine::Register> inputs = {});
    static void append_stack_immediate(std::vector<machine::Instruction>& code,
                                       machine::Register dst, std::uint64_t value);
    static void append_stack_copy(std::vector<machine::Instruction>& code,
                                  machine::Register to, machine::Register from);
    std::vector<machine::Instruction> select_dynamic_stack(
        const machine::Function& function, const machine::Instruction& value);
    void select_dynamic_frames(machine::Function& function);
    bool frame_motion_barrier(const machine::Function& function) const;
    bool independent_of_ra_reload(
        const machine::Function& function,
        const machine::Instruction& value) const;

    static std::uint64_t edge_key(machine::BlockId source,
                                  machine::BlockId target);
    std::string label_prefix(const machine::Function& function) const;
    std::string block_label(const machine::Function& function,
                            machine::BlockId block) const;
    bool same_physical_assignment(const machine::Function& function,
                                  machine::Register left,
                                  machine::Register right) const;
    bool same_phi_location(const machine::Function& function, machine::Register source,
                           machine::Register target) const;
    bool edge_has_phi_copies(const machine::Function& function,
                             machine::BlockId predecessor,
                             machine::BlockId successor) const;
    std::optional<AssignedPhiCopy> single_assigned_gpr_phi_copy(
        const machine::Function& function,
        machine::BlockId predecessor,
        machine::BlockId successor) const;
    std::string numbered_label(const machine::Function& function,
                               std::uint32_t number) const;
    std::string local_label(const machine::Function& function);
    std::string resume_label(const machine::Function& function,
                             const SuccessorDelayEntry& entry) const;
    static machine::ImmediateOperand control_immediate(std::int64_t value);
    Opcode address_adjustment() const;
    static machine::Instruction control_word(
        Opcode opcode, std::vector<machine::Register> defs = {},
        std::vector<machine::Register> uses = {},
        std::optional<machine::Operand> field = std::nullopt);
    static bool selected_call_transfer(Opcode opcode);
    machine::Register control_register(std::string_view name) const;
    LocalProgram select_atomic(const machine::Function& function, const machine::Instruction& value);
    PhiEdgeProgram select_phi_edge_program(const machine::Function& function,
                                               const BlockTransfers& layout,
                                               machine::BlockId predecessor, machine::BlockId successor,
                                               std::optional<machine::Instruction> transfer);
    machine::Instruction select_layout_jump(
            const machine::Function& function, machine::BlockId from, machine::BlockId to,
            const SuccessorDelayEntry* resume = nullptr) const;
    FrameExit select_frame_exit(std::span<const machine::Instruction> epilogue,
                                    const machine::Instruction& value) const;
    std::shared_ptr<const machine::Instruction> copy_slot_word(const machine::Instruction& head);
    bool jump_slot_word(const machine::Function& function, const machine::Instruction& op);
    void fill_direct_call_slots(const machine::Function& function, BlockTransfers& layout);
    void fill_jump_slots(machine::Function& function, BlockTransfers& layout);
    void select_transfer_templates(const machine::Function& function, BlockTransfers& layout);
    void select_local_labels(const machine::Function& function, BlockTransfers& layout);

    const VectorLiteral& vector_literal(const machine::Function& function,
                                         const machine::ImmediateOperand& immediate);
    const FloatLiteral& float_literal(
        const machine::Function& function,
        const machine::ImmediateOperand& immediate);
    const IntegerLiteral& integer_literal(
        const machine::Function& function,
        const machine::ImmediateOperand& immediate);
    template<class Writer>
    void debug_boundary(Writer write) {
        if (plan_.issued_debug)
            plan_.issued_debug->fixed(plan_.directives.tellp(), std::move(write));
        else
            write(plan_.directives);
    }
    bool scheduled_debug_cfi() const {
        return plan_.issued_debug && !options_.unwind_tables && !options_.asynchronous_unwind_tables;
    }
    template<class Writer>
    void frame_directives(bool after_word, Writer write) {
        if (scheduled_debug_cfi())
            plan_.issued_debug->frame(plan_.directives.tellp(), after_word, write);
        else
            write(plan_.directives);
    }
    void variable_locations(IssuedDebug::State state,
                            std::optional<IssuedDebug::State> writing = {});
    void append_word(IssuedInstruction word);
    bool writes_hilo(std::string_view opcode) const;
    static bool memory_load(std::string_view opcode);
    static std::optional<std::string> register_operand(
        std::string_view operands, std::size_t wanted);
    const InstructionEntry& machine_form(
        const machine::Instruction& instruction) const;
    std::string_view set_level() const;
    bool level_gives(std::string_view level, std::string_view feature) const;
    bool extension_entry(const ModelInstruction& entry) const;
    void emit_machine_form(const machine::Function& function,
                           const machine::Instruction& value,
                           std::string_view branch_target = {});
    bool check_naked_storage(const machine::Function& function);
    std::unordered_set<std::string> naked_registers(
        const machine::Function& function) const;
    std::vector<std::string> written_registers(
        std::string_view opcode, std::string_view operands) const;
    void audit_naked_write(std::string_view opcode,
                           std::string_view operands);
    void audit_naked_registers(const std::vector<std::string>& written,
                               std::string_view opcode,
                               std::string_view operands);
    static bool hazard_load(std::string_view opcode);
    static bool hazard_store(std::string_view opcode);
    static bool in_hazard_event(std::string_view opcode, HazardEvent event);
    static bool control_transfer(std::string_view opcode);
    void code_label(std::string_view name, bool external_entry = false);
    static bool issued_field_boundaries(IssuedInstruction& word);
    static bool issued_fields_match(const IssuedInstruction& word, const ModelInstruction& form);
    void resolve_form_accesses(WordEffects& effects, const InstructionEntry& form,
                                      std::span<const std::uint64_t> immediates);
    void mark_delayed_result(std::string_view name);
    WordEffects word_effects(const machine::Instruction& selected, std::string_view opcode,
                             bool defer_load_delay) const;
    IssuedInstruction issued_word(std::string_view opcode, std::string_view operands);
    void instruction(const machine::Instruction& selected, std::string_view opcode,
                     std::string_view operands = {},
                     bool defer_load_delay = false,
                     std::optional<std::uint32_t> encoding = {},
                     const InstructionEntry* form = nullptr,
                     std::span<const std::uint64_t> immediates = {});
    void diagnose_unavailable(std::string_view opcode);
    bool selects_rotate() const;
    bool selects_branch_likely() const;
    static std::string reg_name(std::string_view name);
    static std::string memory(std::int64_t offset, std::string_view base);
    void emit_gp_frame_entry(const machine::Function& function);
    std::optional<std::string_view> assigned_fpr(
        const machine::Function& function,
        machine::Register value) const;
    std::string_view gpr_operand(const machine::Function& function, machine::Register reg) const;
    native::FrameCfi frame_cfi() const;
    void emit_frame_unwind(const machine::Instruction& word);
    std::string control_operands(const machine::Instruction& word);
    void emit_control_word(const machine::Instruction& word, std::string_view mnemonic);
    void emit_frame_instruction(const machine::Function& function, const machine::Instruction& value,
                                bool describe = true);
    void emit_frame_entry(const machine::Function& function, const machine::Block& block);
    bool same_storage(std::uint32_t left, std::uint32_t right) const;
    void cfi_enter_block(const machine::Function& function, machine::BlockId id);
    static std::string_view control_mnemonic(Opcode opcode);
    void floating_branch(const machine::Instruction& word, bool on_condition, std::string_view target,
                         bool likely = false, std::string_view condition = {});
    void condition_value(const machine::Function& function, const ConditionMaterialization& plan);
    void emit_delay_slot(const machine::Function& function,
                         const machine::Instruction& value,
                         const machine::Instruction* call = nullptr);
    void emit_successor_delay_instruction(
        const machine::Function& function, const machine::Instruction& value);
    void emit_copy(const machine::Function& function, const machine::Instruction& value);
    void prepare_variable_locations(const machine::Function& function);
    static native::VariableLocations::State common_locations(
        const native::VariableLocations::State& left,
        const native::VariableLocations::State& right);
    void show_locations(const machine::Function& function, native::VariableLocations::State state,
                        machine::BlockId block, std::size_t index,
                        std::optional<native::VariableLocations::State> writing = std::nullopt);
    void defer_locations(const machine::Function& function, native::VariableLocations::State& state,
                         machine::BlockId block, std::size_t index);
    void emit_selected_call(const machine::Function& function, const machine::Instruction& call,
                            std::span<const machine::Instruction> code);
    bool emit_phi_edge_copies(const machine::Function& function, const BlockTransfers& layout,
                                   machine::BlockId predecessor, machine::BlockId successor,
                                   bool emit_transfer = false);
    void issue_target(const machine::Function& function,
                         const machine::Instruction& value,
                         const ConditionMaterialization* materialization = nullptr);
    void emit_condition_transfer(const machine::Function& function, const machine::Instruction& word,
                                     const std::string& destination, bool likely);
    void emit_local_word(const machine::Function& function, const machine::Instruction& word);
    void emit_edge_jump(const machine::Function& function, const EdgeJump& jump);
    void emit_terminator(const machine::Function& function,
                              const BlockTransfers& layout,
                              const machine::Instruction& value,
                              machine::BlockId predecessor,
                              ExitSlot slot,
                              std::string_view resume_after_compare = {});
    void interrupt_frame(const machine::Function& function, bool load);
    void emit_frame_exit(const machine::Function& function, const FrameExit& epilogue);
    void relax_function_branches(const machine::Function&);
    void build_issued_stream(const machine::Function& function, const BlockTransfers& layout);
    void select_compact_transfers();
    void select_pc_relative_addresses();
    void describe_homes(const machine::Function& function);

    bool loads_literal(const machine::Function& function,
                       const machine::Instruction& value) const;
    bool can_hide_condition_latency(const machine::Function& function,
                                    const machine::Instruction& compare) const;
    std::optional<std::pair<std::size_t, std::int64_t>> schedule_exit_producer(
        const machine::Function& function, const machine::Block& block,
        const BlockPlan& plan, const machine::Instruction& producer,
        const machine::Instruction& consumer) const;
    static bool placed_result(const machine::Instruction& value);
    static const machine::Instruction* result_copy(const machine::Block& block);
    const machine::Instruction* inlined_return(
        const machine::Function& function, machine::BlockId predecessor,
        machine::BlockId successor, bool candidate) const;
    bool fills_call_slot(const machine::Function& function,
                         const machine::Instruction& candidate,
                         const machine::Instruction& call,
                         const SignatureLayout& layout) const;
    std::optional<std::size_t> scan_call_slot(
        const machine::Function& function, const machine::Block& block,
        std::size_t call_index);
    bool return_transfers(const machine::Function& function,
                          machine::BlockId block) const;
    bool duplicate_epilogue(const machine::Function& function,
                            machine::BlockId block) const;
    bool short_epilogue(const machine::Function& function) const;
    std::vector<bool> price_epilogue_copies(const machine::Function& function,
                                           const std::vector<bool>& framed) const;
    bool trapping_branch(const machine::Instruction& terminator) const;
    bool single_delay_slot_instruction(
        const machine::Function& function,
        const machine::Instruction& candidate, bool adjacent = false) const;
    bool successor_zero_transfer(const machine::Function& function,
                                 const machine::Instruction& value) const;
    bool slot_store(const machine::Function& function,
                    const machine::Instruction& candidate) const;
    bool single_doubleword_fpr_access(bool load) const;
    bool can_fill_delay_slot(const machine::Function& function,
                             const machine::Instruction& candidate,
                             const machine::Instruction& terminator,
                             machine::BlockId predecessor,
                             bool materializations, bool adjacent) const;
    bool single_fused_compare_instruction(const machine::Function& function,
                                          const machine::Instruction& candidate) const;
    std::optional<DelayPlan> scan_local_slot(
        const machine::Function& function,
        const machine::Block& block, bool allow_saves = false,
        bool price_edges = true, bool materializations = false) const;
    std::optional<std::pair<std::size_t, std::int64_t>> scan_delay_candidates(
        const machine::Function& function,
        const std::vector<const machine::Instruction*>& sequence,
        std::size_t limit, const machine::Instruction& terminator,
        machine::BlockId block,
        std::optional<std::size_t> reserved = std::nullopt,
        std::size_t kept_from = std::numeric_limits<std::size_t>::max(),
        std::size_t frame_kept_from = std::numeric_limits<std::size_t>::max(),
        bool allow_saves = false, bool materializations = false) const;
    void plan_cross_block_delays(const machine::Function& function, SlotPlanning& slots);
    PhysicalSet physical_registers(const machine::Function& function,
                                   machine::Register value) const;
    static bool hilo_access(const machine::Function& function,
                            const machine::Instruction& value);
    bool separates_hazard(const machine::Function& function,
                          const machine::Instruction& before,
                          const machine::Instruction& after) const;
    std::pair<PhysicalSet, PhysicalSet> phi_edge_registers(
        const machine::Function& function, const machine::Block& block,
        machine::BlockId predecessor) const;
    PhysicalSet live_on_edge(const machine::Function& function,
                             machine::BlockId predecessor,
                             machine::BlockId successor) const;
    void compute_physical_liveness(const machine::Function& function);
    bool nonfaulting_load(const machine::Instruction& load) const;
    std::optional<std::uint64_t> previous_element_load(const machine::Function& function,
                                                       const machine::Block& source,
                                                       const machine::Instruction& load) const;
    bool speculative_delay_instruction(
        const machine::Function& function,
        const machine::Instruction& candidate,
        const machine::Block* source = nullptr,
        std::optional<machine::BlockId> donor = {}, unsigned* bypass_cost = nullptr) const;
    void plan_fallthrough_delays(const machine::Function& function, SlotPlanning& slots);
    void settle_fallthrough_delays(const machine::Function& function, SlotPlanning& slots);
    static std::optional<std::size_t> given_delay_instruction(
        const SlotPlanning& slots, machine::BlockId block);
    machine::Instruction moved_delay_instruction(
        const machine::Instruction& value, std::int64_t displacement) const;
    void plan_elided_returns(const machine::Function& function, SlotPlanning& slots);
    std::optional<ForwardedOperation> forwarded_operation(
        const machine::Function& function, const SlotPlanning& slots,
        machine::BlockId id) const;
    bool place_guarded_join_slots(machine::Function& function, const SlotPlanning& slots);
    void forward_fallthrough_arms(const machine::Function& function, SlotPlanning& slots);
    bool hilo_writer_fits_slot(const machine::Function& function,
                               machine::BlockId source) const;
    void plan_successor_delay_slots(const machine::Function& function, SlotPlanning& slots);
    ExitSlot plan_exit_slot(const machine::Function& function, const BlockPlan& block,
                                const machine::Instruction& transfer);
    bool fill_common_branch_slots(machine::Function& function, const SlotPlanning& slots);
    std::optional<std::pair<InstructionPosition, InstructionPosition>>
    common_successor_loads(const machine::Function& function,
                           const machine::Block& source) const;
    bool fill_common_successor_load(machine::Function& function, machine::Block& source,
                                    const SlotPlanning& slots);
    bool fill_common_successor_loads(machine::Function& function, const SlotPlanning& slots);
    void fold_likely_slot_constants(machine::Function& function, BlockTransfers& layout) const;
    void exchange_branch_slots(machine::Function& function, BlockTransfers& layout) const;
    bool fill_branch_load_gaps(machine::Function& function, const SlotPlanning& slots);
    bool fill_prologue_slot(machine::Function& function, const BlockTransfers& layout) const;
    BlockTransfers plan_function(machine::Function& function, bool speculate = true);
    void plan_block_slots(machine::Function& function, const SlotPlanning& slots,
                              BlockTransfers& layout);
    void schedule_bound_transfers(machine::Function& function, const BlockTransfers& layout,
                                  const BoundScheduler& scheduler);

    void emit_literal_pools(const machine::Function& function, std::ostream& out);
    void emit_jump_tables(const machine::Function& function, std::ostream& out);
    const DataBaseOptions* jump_table_base(const machine::Function& function,
                                           std::size_t index) const;
    void print_final_layout(const machine::Function& function, const BlockTransfers& layout);

    void select_data_words(const machine::Function&, const BlockTransfers&);
    void audit_expansions(const machine::Function& function, const BlockTransfers& layout) const;
    bool issue_data_words(const machine::Function&, const machine::Instruction&);

    const mir::ManagedModule& managed_;
    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    bool audit_writes_{resolved_bool(options_, "f.check-machine-writes")};
    Diagnostics& diagnostics_;
    FunctionPlan& plan_;
    ObjectFormat format_;
    // Null without -g.
    native::DebugInfo* debug_{};
    // -g describes frames; debug_ is null while -mfix-r5900 measures.
    bool debug_frames_{};
    bool numeric_gprs_{};
    bool wide_addresses_{};
    const PicModel pic_;
    // The instructions the -march CPU lacks, and those already reported.
    std::unordered_set<std::string_view> unavailable_;
    std::unordered_set<std::string> reported_unavailable_;
    std::unordered_map<std::string_view, InstructionCostId> issued_opcodes_;
    // Interfaces already diagnosed as unplaceable, by source position.
    std::set<std::pair<const SourceFile*, std::size_t>> unplaceable_;
    // Literals in the shared read-only section by unit, and those the active
    // function may use. Parallel emitters use their parent's pools.
    std::unordered_map<std::uint32_t, UnitLiterals> unit_literals_;
    std::unordered_map<std::uint32_t, UnitLiterals>* parent_literals_{};
};

} // namespace cross::mips::detail
