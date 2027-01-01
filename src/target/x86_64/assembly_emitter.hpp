// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/flag_reuse.hpp"
#include "backend/native/literal_pool.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/shared_endings.hpp"
#include "backend/native/unwind_records.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/symbols.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

class AssemblyEmitter {
public:
    AssemblyEmitter(machine::Module& module,
                    const hir::Module& hir_module,
                    const ManualAbiPlans& manual_plans,
                    const DynamicAbiPlans& dynamic_plans,
                    const Subtarget& subtarget,
                    const CompilerOptions& options,
                    Diagnostics& diagnostics,
                    native::DebugInfo* debug = nullptr)
        : module_(module), hir_(hir_module), manual_plans_(manual_plans),
          dynamic_plans_(dynamic_plans), base_(subtarget),
          options_(options),
          diagnostics_(diagnostics),
          format_(subtarget.object_format()),
          debug_(debug && debug->active() ? debug : nullptr) {
        if (audit_writes_) {
            for (const auto& form : subtarget.target().instructions)
                audited_mnemonics_.insert(form.assembly_mnemonic);
#define SIMD_FORM(name, spelling, assembly, operands) audited_mnemonics_.insert(assembly);
#include "target/x86_64/simd_forms.def"
#undef SIMD_FORM
        }
        if (!subtarget.lacks_instructions()) return;
        const auto& instructions = subtarget.target().instruction_costs;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            if (!subtarget.has_instruction(
                    InstructionCostId{static_cast<std::uint16_t>(index)})) {
                unavailable_.insert(instructions[index].name);
            }
        }
    }

    void partition_functions();

    void prepare_frames();

    void plan_edge_programs(machine::Function& function);

    void select_block_instructions();

    static void widen_copies(machine::Function& function);

    void elide_repeated_copies(machine::Function& function) const;

    void reuse_edge_register_copies(machine::Function& function) const;

    static auto spill_slots(const machine::Function& function) {
        std::vector<std::optional<machine::StackSlotId>> homes(function.virtual_registers.size());
        for (const auto& slot : function.stack_slots)
            if (slot.spill_for && !homes[slot.spill_for->value]) homes[slot.spill_for->value] = slot.id;
        return homes;
    }

    void duplicate_dispatch(machine::Function& function) const;

    void elide_upper_clears(machine::Function& function) const;

    void prepare_control();

    static void fold_indirect_loads(machine::Function& function);

    static bool integer_move_form(machine::TargetOpcodeId op);

    static bool extension_form(machine::TargetOpcodeId op);

    static bool lea_form(machine::TargetOpcodeId op);

    static bool integer_result_flags(machine::TargetOpcodeId op);

    mir::ManagedAssembly run();

private:
    enum class FrameLabel : std::uint8_t {
        StaticProbe, StaticFinal, VlaOverflow, VlaProbe, VlaFinal, VlaReady, HomeProbe, HomeFinal, Count,
    };

    static machine::Instruction frame_adjustment(machine::Register sp, std::int32_t delta,
                                                   SourceLocation location);

    static machine::Instruction frame_copy(machine::Register source, machine::Register target,
                                            SourceLocation location);

    static machine::Instruction frame_transfer(const machine::StackSlot& slot,
                                                machine::Register base, std::int32_t offset,
                                                bool push_pop, bool load, SourceLocation location);

    static machine::Instruction frame_form(Opcode opcode, SourceLocation location,
                                            std::initializer_list<machine::Operand> operands,
                                            std::optional<machine::Register> destination = {},
                                            bool reads_memory = false, bool writes_memory = false,
                                            bool changes_flags = false, bool destructive = false);

    static machine::Operand frame_number(std::int64_t value);

    static machine::Instruction frame_align(machine::Register reg, std::uint32_t alignment,
                                             SourceLocation location);

    static machine::Instruction frame_label(Opcode opcode, FrameLabel label,
                                             SourceLocation location);

    static machine::Instruction frame_jump(Opcode condition, FrameLabel label,
                                            SourceLocation location);

    static std::size_t append_frame_probe(std::vector<machine::Instruction>& code,
                                          FrameLabel probe, machine::Register next,
                                          machine::Register goal, SourceLocation location,
                                          bool reserve_labels = true);

    static machine::FrameAddressOperand local_address(const machine::FrameProgram& program,
                                                       std::int32_t offset);

    std::int64_t variadic_home_reservation(const hir::Function& entity) const;

    void prepare_frame(machine::Function& function);

    static Opcode frame_move_opcode(machine::IntegerMode mode);

    machine::Operand frame_value(const machine::Function& function, machine::Register value);

    void select_stack_operation(machine::Function& function, const machine::Instruction& value,
                                bool framed, std::vector<machine::Instruction>& code);

    static machine::Instruction reload_cfa_anchor(const machine::Function& function, const machine::Instruction& call);

    void prepare_frame_body(machine::Function& function);

    bool describe_frame_with_cfi() const;

    bool can_shrink_wrap(const machine::Function& function,
                         const hir::Function& entity) const;

    std::vector<bool> frame_uses(const machine::Function& function) const;

    void emit_frame_instruction(const machine::Function& function,
                                const machine::Instruction& value);

    void emit_frame_unwind(std::span<const machine::FrameUnwindRecord> records);

    void emit_frame_program_instruction(const machine::Instruction& value);

    bool unwind_enabled() const;

    static constexpr std::string_view dwarf_general_[] = {
        "rax", "rdx", "rcx", "rbx", "rsi", "rdi", "rbp", "rsp",
        "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15",
    };

    static std::optional<unsigned> dwarf_register(std::string_view storage);

    static std::optional<unsigned> unwind_register(std::string_view name);

    static unsigned frame_dwarf_reg(machine::Register reg);

    static native::FrameCfi frame_cfi(const machine::Function& function);

    void plan_unsaved_registers(const machine::Function& function,
                               machine::FrameProgram& program, bool saved_fp);

    void cfi_enter_block(const machine::Function& function, machine::BlockId id);

    struct DeferredEdgeStub {
        machine::BlockId block;
        machine::BlockId predecessor;
        machine::BlockId successor;
    };

    struct SpeculativeVectorAdvance {
        const machine::Instruction* additive{};
        machine::Register index;
        std::uint32_t step{};
    };

    machine::Instruction vector_advance_step(const machine::Function& function, const machine::Instruction& branch,
                                             const SpeculativeVectorAdvance& advance, bool restore);

    std::vector<const machine::Instruction*> plan_early_select_tests(
        const machine::Function& function, const machine::Block& value) const;

    static void debug_result(const machine::Function& function, const machine::Instruction& op,
                             std::span<machine::Instruction> selected);

    static bool bounded_dword_sum(const machine::Instruction& op,
                                  std::unordered_map<std::uint32_t, std::uint32_t>& bounds);

    void select_integer_arithmetic(machine::Function& function);

    SymbolAddress select_symbol_address(const machine::SymbolOperand& symbol, bool call) const;

    void select_storage(machine::Function& function);

    static bool shift_flags(const machine::Instruction& op);

    static native::FlagEffect flag_effect(const machine::Instruction& op);

    static bool rewrite_flag_reader(machine::Instruction& reader, native::FlagRelation relation);

    bool preserve_flags(machine::Instruction& op, const machine::Instruction& compare) const;

    void reuse_integer_flags(machine::Function& function) const;

    static bool same_spill_home(const machine::Function& function, const machine::StackSlotOperand& a,
                                const machine::StackSlotOperand& b);

    static void fold_spill_updates(const machine::Function& function, std::vector<machine::Instruction>& code);

    struct SpillCopy {
        machine::Register scratch;
        machine::StackSlotOperand home;
        // The upper half of a register that holds a dword is zero.
        bool extended;
    };

    void reuse_spill_reloads(const machine::Function& function, std::vector<machine::Instruction>& code,
                             std::vector<SpillCopy>& known) const;

    void select_residual_scalars(machine::Function& function);

    // Use the same address on both sides of an update, including the
    // physical register views of a selected extending load.
    struct IntegerAddress {
        machine::Operand operand;
        std::optional<machine::Register> index{};
        unsigned scale{1};

        bool uses(std::size_t id) const {
            const auto* frame = std::get_if<machine::FrameAddressOperand>(&operand);
            return (frame && frame->base.id == id) || (index && index->id == id);
        }

        void append(machine::Instruction& op) const {
            op.operands.push_back(operand);
            if (const auto* frame = std::get_if<machine::FrameAddressOperand>(&operand))
                op.uses.push_back(frame->base);
            if (index) {
                op.operands.push_back(register_operand(*index));
                op.operands.push_back(immediate_operand(scale, 0, machine::i64));
                op.uses.push_back(*index);
            }
        }

        bool operator==(const IntegerAddress&) const = default;
    };

    static std::optional<IntegerAddress> integer_address(const machine::Function& function,
                                                        const machine::Instruction& op, bool indexed);

    struct IntegerLoad {
        IntegerAddress address;
        unsigned bits;
        std::size_t result;
        bool sign_extended{};
        bool zero_extended{};
    };

    static std::optional<IntegerLoad> integer_load(const machine::Function& function,
                                                   const machine::Instruction& load);

    // The memory operand of a selected scalar load: an address, a symbol or
    // a pool constant, or the base, index and scale of an indexed one.
    struct LoadedOperand {
        std::vector<machine::Operand> operands;
        std::vector<machine::Register> uses;
        std::size_t result;
        unsigned bits;
        bool floating;
        bool constant{};
    };

    static std::optional<LoadedOperand> loaded_operand(const machine::Function& function,
                                                       const machine::Instruction& load);

    static bool reads_memory_first(const machine::Instruction& op, const LoadedOperand& input);

    static bool tests_equality(std::span<const machine::Instruction> code, std::size_t i);

    static std::optional<std::size_t> fold_loaded_operand(const machine::Function& function,
                                                          std::vector<machine::Instruction>& code, std::size_t i,
                                                          const std::vector<bool>& removed,
                                                          const native::LiveSet& after);

    bool name_base_symbol(const machine::Function& function, machine::Instruction& op, std::size_t base,
                          const machine::SymbolOperand& symbol, bool absolute) const;

    unsigned fold_symbol_address(const machine::Function& function, std::vector<machine::Instruction>& code,
                                 std::size_t i, const std::vector<bool>& removed,
                                 const std::vector<native::LiveSet>& after,
                                 const std::unordered_set<std::uint32_t>& repeated_stores) const;

    bool fold_stored_constant(const machine::Function& function, std::vector<machine::Instruction>& code,
                              std::size_t i, const std::vector<bool>& removed,
                              const std::vector<native::LiveSet>& after) const;

    static bool memory_compare(const IntegerLoad& input, const machine::Instruction& load,
                               machine::Instruction& cmp, machine::TargetOpcodeId reader);

    static std::optional<std::size_t> preceding_load(const machine::Function& function,
                                                     std::span<const machine::Instruction> code,
                                                     const std::vector<bool>& removed, std::size_t end,
                                                     std::size_t result, bool* at_load = nullptr);

    std::optional<std::size_t> fold_integer_compare(const machine::Function& function,
                                                    std::span<machine::Instruction> code, std::size_t i,
                                                    const std::vector<bool>& removed,
                                                    const std::vector<native::LiveSet>& after) const;

    static bool symbol_store(const machine::Instruction& op);

    bool memory_update(const machine::Function& function, machine::Instruction& store,
                       const machine::Instruction& alu, const std::optional<IntegerLoad>& input,
                       bool flags_live, const native::LiveSet& after) const;

    void shorten_integer_form(const machine::Function& function, machine::Instruction& op,
                              bool flags_live) const;

    static std::optional<std::size_t> forward_condition(const machine::Function& function, const machine::Block& block,
                                                       std::size_t first, std::span<machine::Instruction> code,
                                                       const std::vector<bool>& removed,
                                                       const std::vector<native::LiveSet>& after);

    void shorten_call_constant(const machine::Function& function, machine::Instruction& op,
                               const machine::Instruction& call) const;

    void compact_accumulator_copy(const machine::Function& function, machine::Instruction& op,
                                  const native::LiveSet& after) const;

    static void extend_life(std::vector<native::LiveSet>& after, std::size_t from, std::size_t to,
                            machine::Register reg);

    static bool fold_address_sum(const machine::Function& function, std::span<machine::Instruction> code,
                                 std::size_t i, const std::vector<bool>& removed,
                                 std::vector<native::LiveSet>& after);

    bool copy_to_lea(machine::Instruction& op, machine::Register from, machine::Register to) const;

    static bool forward_low_copy(const machine::Function& function, machine::Instruction& op,
                                 machine::Register from, machine::Register to, const native::LiveSet& after);

    bool fold_integer_copy(const machine::Function& function, std::span<machine::Instruction> code,
                           std::size_t i, const std::vector<bool>& removed,
                           std::vector<native::LiveSet>& after) const;

    static void widen_tested_word(const machine::Function& function, std::span<machine::Instruction> code,
                                  std::size_t i, const std::vector<bool>& removed,
                                  const std::vector<native::LiveSet>& after);

    void compact_integer_forms(machine::Function& function) const;

    static void fold_byte_reversing_accesses(machine::Function& function);

    void fold_carry_addresses(machine::Function& function) const;

    void select_vector_literals(machine::Function& function);

    void prepare_predicates(machine::Function& function);

    void emit_jump_tables(const machine::Function& function, bool in_code);

    std::string assembly_symbol(std::string_view link_name) const;

    std::string operand_symbol(const machine::SymbolOperand& source) const;

    std::string symbol_with_addend(
        const machine::SymbolOperand& source) const;

    std::string symbol_displacement(const machine::SymbolOperand& symbol) const;

    std::string symbol_memory(const machine::SymbolOperand& symbol) const;

    const hir::Object* symbol_object(
        const machine::SymbolOperand& source) const;

    bool thread_local_symbol(
        const machine::SymbolOperand& source) const;

    bool externally_preemptible(const hir::Object& object) const;

    bool externally_preemptible(const hir::Function& function) const;

    bool global_requires_got(
        const machine::SymbolOperand& source) const;

    bool absolute_data_model() const;

    bool elf_large_pic_model() const;

    bool macho_large_pic_model() const;

    void require_frame() const;

    std::string frame_memory(machine::FrameAddressOperand address) const;

    std::string memory(std::int32_t offset) const;

    std::pair<unsigned, std::int64_t> frame_home(std::int32_t offset) const;

    std::string outgoing_memory(std::size_t offset) const;

    std::string indexed_frame_memory(std::int32_t offset,
                                     std::string_view index,
                                     unsigned scale) const;

    std::string incoming_memory(std::size_t caller_offset) const;

    std::string label_prefix(const machine::Function& function) const;

    static bool is_edge_stub(const machine::Block& block);

    std::string block_label(const machine::Function& function,
                            machine::BlockId block) const;

    std::string jump_table_label(const machine::Function& function, std::uint32_t index) const;

    std::string private_label(const machine::Function& function,
                              std::string_view purpose);

    const machine::Block& block(const machine::Function&,
                                machine::BlockId id) const;

    bool resolves_tls_descriptor(const machine::Instruction& instruction) const;

    bool has_calls(const machine::Function& function) const;

    bool automatic_interface_uses_stack(const hir::Function& entity) const;

    bool use_red_zone(const machine::Function& function,
                      const hir::Function& entity,
                      std::uint32_t span) const;

    std::uint32_t fixed_cfa_save_size(
        const machine::Function& function) const;

    bool has_patch(const machine::Function& function) const;

    std::int32_t slot_offset(const machine::Function& function,
                             machine::StackSlotId id) const;

    const RegisterView* assigned_register(
        const machine::Function& function,
        machine::Register value,
        RegisterClass register_class) const;

    const RegisterView* assigned_integer_register(
        const machine::Function& function,
        machine::Register value) const;

    const RegisterView* assigned_simd_register(
        const machine::Function& function,
        machine::Register value) const;

    bool same_physical_assignment(const machine::Function& function,
                                  machine::Register left,
                                  machine::Register right) const;

    std::int32_t vreg_offset(const machine::Function& function,
                             machine::Register value) const;

    std::optional<std::int32_t> named_slot_offset(
        const machine::Function& function, std::string_view name) const;

    static bool has_hard_registers(const machine::Function& function);

    void verify_preserved_vector_encoding(std::string_view opcode,
                                          std::string_view operands);

    void check_staging(unsigned unit, std::string_view opcode);

    void check_staging_operands(std::string_view opcode, std::string_view operands);

    void check_writes(std::string_view opcode, std::string_view operands,
                      std::string_view legacy_opcode = {});

    void instruction(std::string_view opcode,
                     std::string_view operands = {});

    void emit_integer_load(unsigned bits, const std::string& address,
                           std::string_view destination);

    std::string float_suffix(machine::Register value) const;

    void load_x87_slot(const machine::Function& function,
                       const machine::StackSlotOperand& source);

    void store_x87_slot(const machine::Function& function,
                        const machine::StackSlotOperand& target);

    bool short_vector_moves() const;

    std::string vector_move_opcode(unsigned width, bool aligned = false) const;

    void zero_vector_register(std::string_view reg_name,
                              unsigned width);

    void plan_fused_integer_address_adds(
        const machine::Function& function);

    void plan_speculative_vector_advances(
        const machine::Function& function);

    void prepare_variable_locations(const machine::Function& function);

    const RegisterView* selected_view(const machine::Function& function,
                                      machine::Register reg) const;

    std::string scalar_operand(const machine::Function& function,
                               const machine::Operand& operand) const;

    std::string indexed_symbol(const machine::SymbolOperand& symbol, const std::string& index,
                               std::uint64_t scale) const;

    std::string scalar_address(const machine::Function& function,
                               const machine::Instruction& value, bool indexed, bool load) const;

    void emit_scalar_access(const machine::Function& function,
                            const machine::Instruction& value);

    void emit_spill_transfer(const machine::Function& function,
                             const machine::Instruction& value);

    std::string simd_register(const RegisterView& view,
                              unsigned value_bits = 64) const;

    void emit_builtin(const machine::Function& function, const machine::Instruction& op);
    void emit_patch_cell(const machine::Instruction& value);

    std::string condition_code(machine::TargetOpcodeId opcode) const;

    bool emitted_instruction_preserves_flags(
        const machine::Function& function,
        const machine::Instruction& value) const;

    std::string simd_vector_move_opcode(unsigned bits) const;

    bool preserves_upper_vector_bits(
        std::optional<hir::FunctionId> direct,
        std::optional<hir::TypeId> signature = std::nullopt) const;

    void emit_call_encoding(const machine::Function& function,
                            const machine::Instruction& value);

    std::vector<std::pair<machine::Register, const machine::Instruction*>>
    scalar_edge_copies(const machine::Function& function,
                       machine::BlockId predecessor,
                       machine::BlockId successor) const;

    void hoist_shared_edge_copies(const machine::Function& function,
                                  machine::BlockId predecessor,
                                  const machine::Instruction& branch,
                                  machine::BlockId truth,
                                  machine::BlockId falsity,
                                  std::vector<machine::Instruction>& code);

    void hoist_dead_edge_copies(const machine::Function& function,
                                machine::BlockId predecessor,
                                const machine::Instruction& branch,
                                machine::BlockId truth, machine::BlockId falsity,
                                std::vector<machine::Instruction>& code);

    machine::Operand phi_operand(const machine::Function& function, machine::Register value) const;

    machine::Operand phi_source(const machine::Function& function, machine::Register value,
                                Opcode phi) const;

    void append_direct_phi_copy(const machine::Function& function, std::vector<machine::Instruction>& code,
                                const machine::Instruction& branch, machine::Register source,
                                machine::Register target, Opcode phi);

    static machine::StackSlotOperand edge_home(machine::Function& function, std::string_view name,
                                               machine::IntegerMode mode);

    struct PhiCopy {
        machine::Operand from, to;
        CopyLocation source, target;
        machine::IntegerMode mode;
        Opcode phi;
        std::vector<machine::Instruction> moves;
    };

    std::vector<machine::Instruction> expand_phi_copy(const machine::Function& function, const PhiCopy& copy,
                                                       const machine::Instruction& branch) const;

    std::vector<machine::Instruction> lower_edge_copies(machine::Function& function,
                                                         machine::BlockId predecessor,
                                                         machine::BlockId successor,
                                                         const machine::Instruction& branch,
                                                         std::optional<native::MachineLiveness>& live);

    const machine::EdgeProgram* edge_program(const machine::Function& function,
                                             machine::BlockId source,
                                             std::optional<machine::BlockId> target) const;

    std::unordered_set<std::uint32_t> aligned_loop_headers(const machine::Function& function) const;

    void select_empty_body_trap(machine::Function& function);

    bool uses_wide_vectors(const machine::Function& function) const;

    bool needs_upper_clear(const machine::Instruction& transfer,
                           std::optional<hir::FunctionId> callee) const;

    void select_call_transfer(const machine::Function& function, const machine::Instruction& call,
                              const std::vector<std::optional<machine::StackSlotId>>& homes,
                              std::vector<machine::Instruction>& code, bool in_frame, bool wide);

    bool continues_loop(const machine::Function& function, machine::BlockId source,
                        machine::BlockId copied, machine::BlockId work,
                        std::span<const unsigned> depths) const;

    void select_return_transfer(const machine::Function& function, const machine::Instruction& transfer,
                                std::vector<machine::Instruction>& code, bool in_frame, bool wide);

    static std::string_view form_mnemonic(machine::TargetOpcodeId op);

    unsigned stack_move_bytes(const machine::Function& function, const machine::Instruction& op) const;

    unsigned epilogue_bytes(const machine::Function& function) const;

    unsigned instruction_bytes(const machine::Function& function, const machine::Instruction& op) const;

    void place_chains(const machine::Function& function, const std::vector<machine::BlockId>& target,
                      std::vector<machine::BlockId>& order) const;

    std::vector<machine::BlockId> compact_layout(machine::Function& function,
                                                const std::unordered_set<std::uint32_t>& aligned) const;

    bool share_allocated_tails(machine::Function& function, bool wide);

    void select_block_transfer(machine::Function& function, const machine::Block& owner,
                               const machine::Instruction& transfer, std::optional<machine::BlockId> next,
                               const std::vector<std::optional<machine::StackSlotId>>& homes,
                               std::span<const unsigned> depths, const native::DispatchPaths& dispatches,
                               std::vector<machine::Instruction>& code,
                               std::vector<DeferredEdgeStub>& stubs, unsigned& next_label,
                               bool in_frame, bool wide);

    void place_edge_stubs(machine::Function& function, const std::vector<DeferredEdgeStub>& stubs);

    bool edge_requires_copies(const machine::Function& function, machine::BlockId from,
                              machine::BlockId to) const;

    void emit_location_move(const machine::Function& function, const machine::Instruction& value);

    void emit_frame_exit(const machine::Function& function);

    void emit_layout(const machine::Function& function, const machine::Instruction& value);

    void emit_simd_form(const machine::Function& function, const machine::Instruction& value);

    void emit_relocation(const machine::Function& function, const machine::Instruction& value);

    void emit_target(const machine::Function& function,
                     const machine::Instruction& value);

    void print_target(const machine::Function& function,
                      const machine::Instruction& value);

    void emit_block(const machine::Function& function, const machine::Block& value);

    void index_storage(const machine::Function& function);

    void emit_function(machine::Function& function);

    machine::Module& module_;
    const hir::Module& hir_;
    const ManualAbiPlans& manual_plans_;
    const DynamicAbiPlans& dynamic_plans_;
    const Subtarget& base_;
    const Subtarget* active_{};
    const Subtarget& processor() const { return active_ ? *active_ : base_; }
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    ObjectFormat format_;
    // Null without -g.
    native::DebugInfo* debug_{};
    bool audit_writes_{resolved_bool(options_, "f.check-machine-writes")};
    const machine::Instruction* emitted_{};
    native::DenseSet audit_reserved_, requested_staging_;
    std::unordered_set<std::string_view> audited_mnemonics_;
    // The stack the function being emitted uses.
    mir::StackUsage stack_usage_;
    native::EndingRecorder endings_;
    // The source position of the instructions being printed, and the
    // innermost inlined call they come from.
    SourceLocation pending_location_;
    std::optional<mir::InlineSiteId> pending_site_;
    // The instructions the -march CPU lacks, and those already reported.
    std::unordered_set<std::string_view> unavailable_;
    std::unordered_set<std::string> reported_unavailable_;
    bool cfi_{};
    // Inside a legacy frame's exit, between remember and restore.
    // The state the printed directives describe, and that of the body.
    native::CfiState cfi_state_;
    native::CfiState cfi_body_;
    std::optional<native::UnwindRecords> records_;
    std::ostringstream output_;
    std::unordered_set<std::uint32_t> selected_patch_cells_;
    native::LiteralPool literal_pool_;
    std::vector<std::uint32_t> emitted_tables_;
    std::uint32_t next_label_{};
    std::array<std::string, static_cast<unsigned>(FrameLabel::Count)> frame_labels_;
    bool uses_wide_vectors_{};
    bool check_vector_encoding_{};
    std::array<bool, 64> unsavable_vector_views_{};
    // Blocks of the active function that run with its frame, and whether the
    // code being emitted does.
    std::vector<bool> framed_;
    bool frame_active_{true};
    std::string current_operation_;
    ExpansionRegisters temps_;
    const machine::Function* active_function_{};
    // Index of each virtual register's first spill home in the active function.
    std::vector<std::size_t> spill_homes_;
    // -g: where the variables of the function being emitted are, and the
    // instruction being emitted.
    std::optional<native::VariableLocations> locations_;
    std::uint32_t emitting_block_{};
    std::size_t emitting_index_{};
    // Blocks by id, storage locations, and parallel-copy temporaries of the
    // active function.
    std::vector<const machine::Block*> blocks_by_id_;
    std::optional<CopyLocations> copy_locations_;
    // Phi copies already run before their predecessor's branch, by
    // (predecessor block, phi result).
    std::set<std::pair<std::uint32_t, std::uint32_t>> hoisted_edge_copies_;
    std::unordered_map<const machine::Instruction*,
                       const machine::Instruction*> fused_integer_adds_;
    std::unordered_set<const machine::Instruction*>
        fused_integer_add_outputs_;
    std::unordered_map<const machine::Instruction*,
                       SpeculativeVectorAdvance>
        speculative_vector_advances_;
};

} // namespace cross::x86_64
