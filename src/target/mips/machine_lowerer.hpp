// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "target/mips/features.hpp"

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/known_extension.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/access_order.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/issue.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/modulo.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

class MachineLowerer {
public:
    MachineLowerer(const mir::ManagedModule& managed,
                   const hir::Module& hir_module,
                   const Subtarget& subtarget,
                   const CompilerOptions& options,
                   Diagnostics& diagnostics,
                   std::function<bool(machine::Function&)> frame_lowering)
        : managed_(managed), hir_(hir_module), subtarget_(subtarget),
          options_(options), diagnostics_(diagnostics),
          pic_(pic_model(subtarget, options)),
          frame_lowering_(std::move(frame_lowering)) {}

    void schedule_bound_transfers(machine::Function& function, const BoundSchedule& plan);

    machine::Module run(const std::unordered_set<std::uint32_t>& branch_bases,
                        PrintedJobs* printed = nullptr);

private:
    void print_function(std::size_t index, LoweringGroup& group, PrintedJobs& jobs, Diagnostics& local);

    const PrivateCallSummary* earlier_summary(const hir::Function& callee) const;

    bool summarized(const hir::Function& entity) const;

    bool has_result(const mir::ManagedValue& value) const;

    machine::Register reg(mir::ValueId value) const;

    machine::Instruction target_instruction(
        machine::TargetOpcodeId opcode, SourceLocation location) const;

    void unsupported(const mir::ManagedValue& value,
                     std::string_view feature);

    bool in_fpr(hir::TypeId type) const;
    bool memory_value(hir::TypeId type) const;
    bool register_vector(const mir::ManagedValue& value) const;

    void create_registers(const mir::ManagedFunction& source);

    void find_exact_signs(const mir::ManagedFunction& source);

    bool native_float_sign(const mir::ManagedValue& value) const;

    bool sign_word_in_memory(const mir::ManagedValue& value) const;

    unsigned aggregate_alignment(const mir::ManagedValue& value) const;

    bool unaligned_pointer_access(const mir::ManagedValue& value) const;

    unsigned floating_merge_width(unsigned bits, bool load) const;

    bool unaligned_carrier_access(const mir::ManagedValue& value) const;

    bool returned_in_place(const mir::ManagedValue& value) const;

    machine::StackSlotId record_slot(mir::SlotId slot) const;

    bool whole_indirect_result() const;

    void create_stack_slots(const mir::ManagedFunction& source);

    void thread_pointer_clobber(machine::Instruction& result,
                                std::optional<hir::ObjectId> object) const;

    Opcode load_opcode(hir::TypeId type, Opcode signed_opcode,
                       Opcode unsigned_opcode, Opcode floating_opcode) const;

    bool wide_integer(hir::TypeId id) const;

    using WidePair = std::pair<machine::Register, machine::Register>;

    WidePair wide_halves(mir::ValueId id, SourceLocation location);

    machine::Instruction copy_instruction(machine::Register to,
                                          machine::Register from,
                                          SourceLocation location) const;

    machine::Instruction constant_instruction(machine::Register to,
                                              std::uint64_t bits,
                                              SourceLocation location);

    machine::Instruction register_instruction(
        machine::TargetOpcodeId opcode, machine::Register to,
        std::initializer_list<machine::Register> from,
        SourceLocation location) const;

    machine::Register promote(mir::ValueId id, const ValuePiece& piece,
                              SourceLocation location);

    using Instructions = std::vector<machine::Instruction>;

    machine::Register abi_temporary(unsigned bits, bool floating, SourceLocation location);

    machine::Operand send_piece(machine::Register source, const ValuePiece& piece, bool result,
                                SourceLocation location, Instructions& stores, Instructions& copies);

    // A record operand is either a frame object or a pointer to its bytes.
    // Stack ABI pieces are byte ranges of any size. A register piece takes
    // the first bytes of its carrier in address order on both byte orders.
    struct RecordObject {
        machine::Operand base;
        unsigned alignment;
    };

    void access_record(const RecordObject& object, unsigned at, machine::Register data, bool load,
                       bool unaligned, SourceLocation location, Instructions& code);

    machine::Register record_cast(machine::Register value, unsigned bits, Opcode opcode,
                                  SourceLocation location, Instructions& code, bool floating = false);

    machine::Register record_shift(machine::Register value, unsigned shift, Opcode opcode,
                                   SourceLocation location, Instructions& code);

    std::vector<ValuePiece> object_words(unsigned bits) const;

    machine::Operand transfer_record(const RecordObject& object, const ValuePiece& piece,
                                     bool send, bool result, const AbiEntry* incoming,
                                     SourceLocation location, Instructions& code, Instructions& copies);

    void interleave_transfers(Instructions& code, std::size_t first) const;

    unsigned record_alignment(hir::TypeId type) const;

    RecordObject result_object(machine::StackSlotId slot, hir::TypeId type) const;

    RecordObject transfer_base(RecordObject object, unsigned bytes, SourceLocation location, Instructions& code);

    void copy_record(RecordObject to, unsigned dst, RecordObject from, unsigned src,
                     unsigned bytes, SourceLocation location, Instructions& code);

    machine::Operand send_pointer(const RecordObject& object, unsigned at, const ValuePiece& piece,
                                  SourceLocation location, Instructions& code, Instructions& copies);

    RecordObject transfer_area(std::optional<machine::StackSlotId>& id, std::string_view name,
                               unsigned offset, unsigned size, unsigned alignment, SourceLocation location);

    RecordObject frame_record(machine::StackSlotId id) const;

    bool place_result_pieces(const std::vector<machine::Register>& pieces,
                             const std::vector<ValuePiece>& layout,
                             machine::Instruction& returned,
                             std::vector<machine::Instruction>& code) const;

    void receive_piece(machine::Register to, const ValuePiece& piece, bool sign,
                       const AbiEntry* incoming, SourceLocation location,
                       std::vector<machine::Instruction>& code, bool bit_image = false);

    void receive_scalar(machine::Register to, const std::vector<ValuePiece>& pieces, bool sign,
                        const AbiEntry* incoming, SourceLocation location,
                        std::vector<machine::Instruction>& code);

    void select_variadic_saves(const hir::Function& entity, const AbiEntry& abi,
                               const SignatureLayout& layout, Instructions& code);

    std::size_t select_parameter_copies(const hir::Function& entity, const AbiEntry& abi);

    void select_record_returns(const hir::Function& entity);

    struct ManualCallCells {
        std::vector<std::pair<machine::StackSlotId, ValuePiece>> outputs;
        std::optional<machine::StackSlotId> addressed_result;
    };
    using ManualCallSites = std::map<std::pair<unsigned, std::size_t>, ManualCallCells>;

    static bool uses_stack_result(const ReturnAssignment& result);

    void select_call_results(const ManualCallSites& cells);

    bool floating_argument(machine::Register value) const;

    machine::Register argument_piece(const machine::Operand& operand, const ValuePiece& piece,
                                     unsigned bits, bool extract, SourceLocation location,
                                     std::vector<machine::Instruction>& code);

    machine::Register tail_input_pointer(const ValuePiece& piece, SourceLocation location);

    void select_call_arguments(ManualCallSites& cells);

    void rematerialize_call_constants(const mir::ManagedValue& value, machine::Instruction& call);

    void promote_call_arguments(const mir::ManagedValue& value,
                                machine::Instruction& call);

    machine::Instruction shift_instruction(machine::TargetOpcodeId opcode,
                                           machine::Register to,
                                           machine::Register from,
                                           unsigned amount,
                                           SourceLocation location) const;

    machine::Register wide_piece(const WidePair& halves, const ValuePiece& piece,
                                 SourceLocation location,
                                 std::vector<machine::Instruction>& code);

    machine::Register wide_piece(mir::ValueId id, const ValuePiece& piece,
                                 SourceLocation location,
                                 std::vector<machine::Instruction>& code);

    void compose_wide(const WidePair& halves,
                      const std::vector<std::pair<machine::Register,
                                                  const ValuePiece*>>& pieces,
                      SourceLocation location,
                      std::vector<machine::Instruction>& code);

    void compose_wide(mir::ValueId id,
                      const std::vector<std::pair<machine::Register, const ValuePiece*>>& pieces,
                      SourceLocation location, std::vector<machine::Instruction>& code);

    bool direct_wide_pieces(const std::vector<ValuePiece>& pieces, bool indirect,
                            SourceLocation location);

    void lower_piece_call(const mir::ManagedValue& value,
                         machine::Instruction& call);

    machine::Instruction lower_word_boundary(const mir::ManagedValue& value);

    machine::Instruction lower_wide(const mir::ManagedValue& value);

    bool unsupported_vector_operation(const mir::ManagedValue& value) const;

    machine::Instruction lower_value(const mir::ManagedValue& value);

    machine::Instruction lower_machine_instruction(
        const mir::ManagedValue& value);

    bool encoded_branch(const mir::ManagedValue& value) const;

    void copy_manual_outputs(machine::Instruction& result, SourceLocation location,
                             const mir::ManagedValue* tail = nullptr);

    machine::Instruction lower_terminator(
        const mir::ManagedTerminator& terminator, bool tail);

    machine::Register cell_temporary(hir::TypeId type, SourceLocation loc);

    void check_hard_pairs(const mir::ManagedFunction& source);

    std::vector<RegisterUnits> hard_liveness(const mir::ManagedFunction& source) const;

    void protect_hard_registers(machine::Instruction& instruction, RegisterUnits live);

    void prepare_returned_cells(const mir::ManagedFunction& source);

    struct FloatingForm {
        mir::ManagedValue instruction;
        bool absolute{};
    };

    std::unordered_map<std::uint32_t, FloatingForm> select_floating_forms(
        const mir::ManagedFunction& source);

    void lower_blocks(const mir::ManagedFunction& source);

    std::optional<ManagedSignatureLayout> classify_function_interface(
        const hir::Function& entity, const AbiEntry& abi) const;

    void coalesce_hard_registers(
        machine::Function& function,
        const native::AllocationProblem& problem) const;

    bool frame_pointer_free(const machine::Function& function) const;

    std::vector<machine::PhysicalRegisterId> allocatable_gprs(
        const machine::Function& function) const;

    std::vector<machine::PhysicalRegisterId> allocatable_fprs() const;

    native::RegisterFile register_file(const machine::Function& function) const;

    std::uint16_t transfer_cycles(Instruction move, bool reload) const;

    std::uint16_t memory_issue_cycles(Instruction op) const;

    bool permits_odd_fpr_colors(const machine::Function& function) const;

    bool uses_scratch_colors(const machine::Instruction& value) const;

    unsigned scratch_boundary_mask(const machine::Function& function) const;

    static machine::PhysicalRegisterId floating_scratch(unsigned slot);

    unsigned floating_scratch_channels(const machine::Function& function) const;

    static unsigned written_floating_scratches(const machine::Instruction& value);

    void select_floating_scratches(machine::Function& function) const;

    bool scratch_colors_eligible(const machine::Function& function) const;

    bool colorable_value(const machine::Function& function,
                         std::uint32_t id) const;

    bool keeps_low_scratches(const machine::Function& function,
                             const machine::Instruction& value) const;

    bool low_scratch_colors_eligible(const machine::Function&) const;

    native::InstructionConstraints allocation_constraints(const machine::Function& function,
                                                         const machine::Instruction& instruction) const;

    bool add_scratch_clobbers(const machine::Function& function,
                              machine::Instruction& instruction, unsigned mask) const;

    void select_scratch_clobbers(machine::Function& function, bool low) const;


    std::pair<unsigned, unsigned> naked_scratches(const machine::Function& function,
                                                  const machine::Instruction& value) const;

    void form_naked_values_at_uses(machine::Function& function);

    void add_expansion_scratches(machine::Function& function);

    static machine::IntegerMode scratch_fpr_mode(const machine::Instruction& value);

    std::optional<unsigned> formation_instructions(
        const machine::Function& function,
        const machine::Instruction& definition) const;

    using LiveSet = std::unordered_set<std::uint32_t>;
    struct HomeAllocation {
        native::AllocationProblem problem;
        std::optional<ManagedSignatureLayout> layout;
    };

    HomeAllocation build_home_allocation(machine::Function& function, const native::RegisterFile& file,
                                         bool separate_call_views);

    bool scratch_values_colored(const machine::Function& function) const;

    native::RegisterFile spill_register_file(const machine::Function& function, bool scratch_temporaries,
                                             bool local_splits, bool returns) const;

    void expose_indirect_phi_edges(machine::Function& function);

    bool distant_slots(const machine::Function& function) const;

    bool materialize_phi_edges(machine::Function& function, bool distant) const;

    machine::Instruction spill_access(machine::StackSlotId home, machine::Register reg,
                                       bool floating, bool load, const machine::Instruction& near,
                                       machine::VirtualRegisterId owner) const;

    using SplitNames = std::map<std::uint32_t, std::unordered_set<std::uint32_t>>;

    void rename_split_ranges(machine::Function& function, const native::MachineLiveness& live,
                             const SplitNames& versions,
                             std::vector<std::optional<machine::StackSlotId>>& homes,
                             const auto& split_name,
                             std::span<const std::optional<machine::StackSlotId>> eviction_slots = {}) const;

    bool materialize_scalar_spills(machine::Function& function,
                                   bool scratch_temporaries = true,
                                   bool register_homes = false,
                                   bool local_splits = false) const;

    bool materialize_register_homes(machine::Function& function) const;

    void forward_frame_reloads(machine::Function& function) const;

    bool forward_scalar_spills(machine::Function& function) const;

    bool allocate_selected_registers(machine::Function& function);

    bool split_fpr_save(machine::PhysicalRegisterId physical) const;

    machine::PhysicalRegisterId save_register_identity(machine::PhysicalRegisterId physical) const;

    bool save_register(machine::Function& function, machine::PhysicalRegisterId physical) const;

    native::DenseSet call_required_saves(const machine::Function& function,
                                         const native::RegisterFile& file) const;

    PhysicalSet physical_writes(const machine::Function& function, const ReturnPaths& paths = {}) const;

    void forward_bound_reads(machine::Function& function) const;

    bool preserve_call_registers(machine::Function& function);

    void preserve_custom_registers(machine::Function& function);

    bool allocate_registers(machine::Function& function, bool separate_call_views = false);

    bool store_split_definitions(machine::Function& function) const;

    void verify_split_cells(const machine::Function& function,
                            const std::vector<std::optional<machine::StackSlotId>>& homes,
                            const std::unordered_map<std::uint32_t, std::uint32_t>& roots,
                            std::unordered_set<const machine::Instruction*>* redundant = nullptr);

    bool defer_split_restores(machine::Function& function, const native::MachineLiveness& live,
                              const std::vector<std::optional<machine::StackSlotId>>& homes,
                              const std::unordered_map<std::uint32_t, std::uint32_t>& roots);

    bool materialize_call_splits(machine::Function& function);

    bool fold_pointer_offsets(machine::Function& function);

    bool fold_frame_accesses(machine::Function& function) const;

    bool displace_indexed_offsets(machine::Function& function);

    bool fold_form_displacements(
        machine::Instruction& instruction,
        const std::vector<const machine::Instruction*>& definitions) const;

    machine::Register create_integer_temporary(
        machine::Function& function, machine::IntegerMode mode,
        SourceLocation location, std::string_view purpose);

    machine::Register create_floating_temporary(
        machine::Function& function, SourceLocation location,
        std::string_view purpose, machine::IntegerMode mode = machine::i32);

    bool share_index_scales(machine::Function& function,
                            unsigned minimum_uses = 2);

    machine::SymbolOperand object_symbol(hir::ObjectId id) const;

    bool data_base_register(machine::PhysicalRegisterId physical) const;

    bool fold_data_base_addresses(machine::Function& function);

    bool fold_low_addresses(machine::Function& function) const;

    bool absolute_unreachable(const machine::SymbolOperand& symbol) const;

    static bool pic_invariant(Opcode opcode);

    bool split_pic_addresses(machine::Function& function);

    bool reuse_pic_values(machine::Function& function);

    bool fold_pcrel_word_extensions(machine::Function& function) const;

    bool split_global_addresses(machine::Function& function);

    const ArgumentAssignment* piece_parameter(
        const machine::Function& function, const SignatureLayout& layout,
        const machine::Instruction& value) const;

    std::optional<ManagedSignatureLayout> own_interface_layout(
        const machine::Function& function) const;

    bool split_boundary_results(machine::Function& function);

    bool split_unsigned_conversions(machine::Function& function);

    bool split_floating_words(machine::Function& function);

    bool select_scalar_returns(machine::Function& function);

    bool separable_piece(const ValuePiece& piece, unsigned bits,
                         bool stack) const;

    bool split_call_pieces(machine::Function& function);

    bool select_atomic_adds(machine::Function& function);

    // Bits [offset, offset + width) of an integer value, constant bits, or,
    // with `sign`, copies of the top bit of `value`.
    struct BitSource {
        std::optional<std::uint64_t> constant;
        machine::Register value;
        unsigned offset{};
        bool sign{};
    };

    bool select_bit_fields(machine::Function& function, bool split_inserts = false);

    bool narrow_word_loads(machine::Function& function);

    static std::optional<std::int64_t> second_word_offset(const machine::Instruction& access);

    static void advance_word(machine::Instruction& access, std::int64_t offset);

    void describe_word_joins(machine::Function& function,
        const std::unordered_map<std::uint32_t, std::array<machine::Register, 2>>& words) const;

    bool narrow_bit_ranges(machine::Function& function);

    bool fold_boolean_extensions(machine::Function& function);

    using KnownExtension = machine::KnownExtension;

    KnownExtension known_extension(
        const machine::Instruction& definition,
        const std::vector<const machine::Instruction*>& definitions,
        unsigned depth = 0, bool through_phi = false) const;

    unsigned narrow_result_width(const machine::Function& function) const;

    bool fold_undemanded_bits(machine::Function& function);

    bool fold_extended_shifts(machine::Function& function);

    bool split_sign_extensions(machine::Function& function);

    bool fold_narrow_extensions(machine::Function& function);

    bool select_integer_immediates(machine::Function& function);

    bool layout_blocks(machine::Function& function);

    void price_join_slots(const machine::Function& function, const machine::Block& source,
                          const machine::Block& arm, const machine::Block& join,
                          native::GuardedArmFallthroughs& gain, std::optional<bool>& frameless) const;

    std::optional<machine::BlockId> slot_fallthrough(
        const machine::Function& function, const machine::Block& source,
        const EdgeCounts& odds) const;

    bool merge_tails(machine::Function& function);

    bool copy_rotations(machine::Function& function);

    bool carry_operations(machine::Function& function);

    bool unchanging_vector(const machine::Instruction& value) const;

    bool hoist_constants(machine::Function& function);

    bool carried_operation(const machine::Function& function,
                           const machine::Instruction& value) const;

    static bool slot_needs_operation(
        const machine::Block& block, const native::MachineInstructionPredicate& eligible = {},
        unsigned reserved = 0);

    static void replace_store_use(machine::Instruction& value, std::size_t index,
                                  machine::Register replacement);

    bool select_floating_banks(machine::Function& function);

    bool select_value_banks(machine::Function& function);

    static bool register_store(const machine::Instruction& instruction);

    static bool ordered_store(const machine::Instruction& instruction);

    bool scheduling_barrier(const machine::Instruction& instruction) const;

    std::pair<unsigned, unsigned> implicit_units(const machine::Instruction& instruction) const;

    ValueIssue issue_facts(const machine::Instruction& instruction) const;

    static bool fixed_operation(Opcode opcode);

    unsigned estimated_latency(const machine::Instruction& instruction,
                               bool split_writer_only = false) const;

    unsigned estimated_issue(const machine::Instruction& instruction) const;

    Instruction float_to_integer_word(const machine::Instruction& instruction) const;

    bool operands_wide(const machine::Instruction& instruction) const;

    bool unit_overlaps(Instruction item) const;


    machine::Register create_hilo_dependency(machine::Function& function);

    bool indexed_operation_writes_hilo(
        const machine::Instruction& instruction) const;

    bool atomic_hilo_operation(const machine::Instruction& instruction) const;

    void preserve_hilo(machine::Function& function, std::size_t entry_copies);

    // The start that an operation computing in HI and LO splits into, and
    // whether its results are read from LO (the first result) and from HI
    // (the last). The R4000 can misexecute an extended or variable shift
    // while an integer multiply is in flight (-mfix-r4000), and the R4000
    // and R4400 one just after a division starts (-mfix-r4400), so those
    // stay atomic, their reads following at once. MUL computes a word
    // product in one instruction. A multiply-high or a division splits only
    // where the -mtune unit runs beside the pipeline, which leaves a wait
    // to fill; one that holds the pipeline for the whole operation keeps
    // its reads with it.
    struct HiloSplit {
        Opcode start{};
        bool low{};
        bool high{};
    };
    std::optional<HiloSplit> hilo_split(
        const machine::Instruction& instruction) const;

    static std::size_t product_sum(std::span<const machine::Instruction> code,
                                   const std::vector<unsigned>& uses);

    bool split_hilo_operations(machine::Function& function);

    // What scheduling a region needs to know of the code around it.
    struct RegionContext {
        // The values of each register bank that the region does not read
        // or write but that are live through it, and the bank's volatile
        // colors.
        std::array<unsigned, 4> through{};
        std::array<unsigned, 4> volatile_colors{};
        // The region's values that code after it reads.
        std::vector<std::uint32_t> read_after;
        // The region's definitions that update a loop PHI, with each PHI.
        std::unordered_multimap<std::uint32_t, std::uint32_t> phi_updates;
        // The accumulator parts and flags of the RSP that code after it
        // reads, and the flags known to be clear where it starts.
        unsigned units_after{}, clear_before{};
        // In a loop of this block alone, what each PHI takes from the pass before.
        std::unordered_map<std::uint32_t, std::uint32_t> carried;
    };

    static std::vector<std::uint64_t> block_weights(
        const machine::Function& function);

    std::vector<std::uint64_t> allocation_weights(
        const machine::Function& function) const;

    std::uint64_t allocation_unit() const;

    bool faultless_load(const machine::Instruction& value) const;

    bool schedule_region(std::vector<machine::Instruction>& instructions,
                         std::size_t begin, std::size_t end,
                         machine::BlockId owner,
                         const RegionContext& context);

    bool split_fpu_transfers(machine::Function& function);

    static std::vector<std::unordered_set<std::uint32_t>>
    virtual_live_out(const machine::Function& function);

    static Opcode negated_comparison(Opcode predicate);

    std::vector<std::size_t> release_condition_registers(machine::Function& function);

    static void bind_adjacent_conditions(machine::Function& function,
                                         const std::vector<std::size_t>& released);

    std::vector<ValueIssue> allocated_issue(const machine::Function& function, std::span<const machine::Instruction> code,
                                            const std::vector<bool>& silent) const;
    std::uint64_t pair_clocks(const machine::Function& function) const;
    bool stacked(const machine::Function& function) const;
    std::uint64_t pair_traffic(const machine::Function& function) const;
    unsigned units_needed(const std::vector<unsigned>& entry, const machine::Block& block, std::size_t from) const;
    std::vector<unsigned> units_on_entry(const machine::Function& function) const;
    // What is known of the carry: nothing that a program may rely on, that it
    // is clear, or that something set it.
    enum class Carry : std::uint8_t { Unspecified, Clear, Set };
    Carry carry_behind(std::span<const machine::Instruction> code, Carry before) const;
    std::vector<Carry> carry_on_entry(const machine::Function& function) const;
    static bool place_loop_steps(machine::Function& function);
    const machine::Block* pass_head(const machine::Function& function, const machine::Block& body) const;
    std::optional<std::int64_t> pass_stride(const machine::Function& function, const machine::Block& body,
                                            const machine::Instruction& access) const;
    bool displace_access(machine::Instruction& op, machine::Register from, machine::Register to, std::int64_t bytes) const;
    std::vector<bool> early_operations(const machine::Function& function, const machine::Block& body,
                                       const std::vector<bool>& wanted) const;
    bool overlap_passes(machine::Function& function, machine::BlockId block, const std::vector<bool>& early,
                        std::vector<unsigned>* clocks = nullptr);
    struct PassModel {
        std::vector<PassGroup> groups;
        std::vector<PassLink> links;
        // The group of each operation of the pass and its place there.
        std::vector<std::pair<std::size_t, int>> place;
        std::vector<PassValue> values;
        // The registers, scalar and vector, that the loop's own values may take.
        std::array<unsigned, 2> room{};
        int interval{};
    };
    PassModel pass_model(const machine::Function& function, const machine::Block& body, int stages);
    static std::optional<std::int64_t> pointer_step(const machine::Instruction& op);
    void clear_loop_carry(machine::Function& function, const machine::Block& body) const;
    bool overlap_loops(machine::Function& function);
    bool place_vector_copies(machine::Function& function) const;
    bool form_hilo_reductions(machine::Function& function) const;

    bool schedule_instructions(machine::Function& function);

    bool latency_pass(machine::Function& function,
                      const std::vector<bool>& blocks = {});

    bool latency_skips(std::size_t index) const;

    bool has_hazard_forms(const machine::Block& block) const;

    bool has_hazard_forms(const machine::Function& function) const;

    std::vector<bool> placed_store_blocks(const machine::Function& function) const;

    std::vector<std::pair<machine::Register, std::uint64_t>> piece_reads(
        const machine::Instruction& instruction,
        const std::optional<ManagedSignatureLayout>& function_layout) const;

    std::uint64_t frame_accesses(
        const machine::Function& function,
        const std::vector<std::uint64_t>& weights,
        std::span<std::uint64_t> per_block = {}) const;

    static std::uint64_t weighted_moves(
        const machine::Function& function,
        const std::vector<std::uint64_t>& weights,
        const EdgeCounts* odds = nullptr,
        std::span<std::uint64_t> per_block = {});

    static std::uint64_t weighted_moves(const machine::Function& function);

    std::size_t coloring_saves(const machine::Function& function) const;

    bool allocate_scheduled_registers(machine::Function& function);

    std::vector<std::uint64_t> block_costs(
        const machine::Function& function) const;

    bool allocate_schedule(machine::Function& function);

    bool schedule_regions(machine::Function& function);

    // Keys of what allocated instructions read and write: physical
    // registers by number, HI and LO individually after them, and the
    // tokens that order HI/LO operations by their numbers after that.
    static constexpr std::uint32_t hi_unit = fpr_physical_base + 32;
    static constexpr std::uint32_t lo_unit = hi_unit + 1;
    static constexpr std::uint32_t token_units = lo_unit + 1 + rsp_resources.size();

    bool allocated_barrier(const machine::Function& function,
                           const machine::Instruction& instruction,
                           bool ordered_stores, bool boundary_motion = false) const;

    std::optional<StackAccess> allocated_effects(const machine::Function& function,
                           const machine::Instruction& instruction,
                           std::vector<std::uint32_t>& reads,
                           std::vector<std::uint32_t>& writes,
                           std::vector<std::uint32_t>& clobbers,
                           const std::vector<bool>* own = nullptr,
                           bool include_homes = false) const;

    unsigned hilo_reads(const machine::Instruction& instruction) const;

    bool delayed_result(const machine::Instruction& instruction) const;

    static bool slot_operation(const machine::Instruction& instruction);

    bool slot_candidate(const machine::Instruction& instruction,
                        bool stores) const;

    static bool fused_floating_branch(const machine::Instruction& branch);

    bool schedule_allocated_instructions(machine::Function& function,
                                         const BoundSchedule* bound = nullptr) const;

    bool schedule_frame_regions(machine::Function& function) const;

    bool schedule_prologue_saves(machine::Function& function) const;

    // An order of the instructions [begin, end) of a block, by their
    // indices in the region, with its estimated cost and that of the
    // instructions' own order.
    struct AllocatedSchedule {
        std::vector<std::size_t> order;
        std::pair<double, double> cost;
        std::pair<double, double> kept;
    };

    bool schedule_pointer_updates(const machine::Function& function,
                                  machine::Block& block,
                                  std::size_t begin, std::size_t end,
                                  AllocatedSchedule& plan) const;

    // What rename_allocated_region reads: the register file; per register
    // class, the registers a value may take without a further save, in the
    // allocator's order, and of those the preserved ones, which a block
    // takes only where it already uses them, so that shrink-wrapping keeps
    // its frame; the values that keep their colors (defined more than once,
    // live across a call, or with a frame home); the function's virtual and
    // physical liveness, and that of the registers, whatever value holds
    // them; and for the block `block`, the registers live after each
    // instruction, by value and by register, those each instruction reads,
    // writes, or clobbers, and all that the block uses.
    struct RenameState {
        native::RegisterFile file;
        std::vector<std::vector<native::RegisterCandidate>> colors;
        native::DenseSet preserved;
        std::vector<bool> kept;
        native::MachineLiveness values;
        native::MachineLiveness units;
        native::MachineLiveness registers;
        std::optional<machine::BlockId> block;
        std::optional<std::unordered_map<std::uint64_t, std::size_t>> last_reads;
        std::vector<native::DenseSet> live;
        std::vector<native::DenseSet> held;
        std::vector<native::DenseSet> touched;
        native::DenseSet used;
    };

    RenameState rename_state(const machine::Function& function) const;

    void occupy(const machine::Function& function, const machine::Block& block,
                RenameState& state) const;

    static bool ties_registers(const machine::Instruction& instruction);

    bool rename_allocated_region(machine::Function& function,
                                 const machine::Block& block, std::size_t begin,
                                 std::size_t end, bool ordered_stores,
                                 RenameState& state,
                                 AllocatedSchedule& plan) const;

    std::optional<AllocatedSchedule> plan_allocated_region(
        const machine::Function& function,
        const std::vector<machine::Instruction>& code, std::size_t begin,
        std::size_t end, bool ordered_stores,
        const std::vector<bool>* own = nullptr,
        const machine::Instruction* frame_exit = nullptr, bool boundary_motion = false) const;

    bool fuse_compare_selects(machine::Function& function);

    bool fold_select_zero_tests(machine::Function& function);

    bool expand_selects(machine::Function& function);

    bool fuse_compare_branches(machine::Function& function);

    bool sink_branch_comparisons(machine::Function& function);

    bool form_jump_tables(machine::Function& function);

    void expand_jump_table(machine::Function& function, std::size_t block_index,
                           std::size_t table_index);

    void optimize_machine_function(std::size_t entry_copies);

    bool bundle_fixed_delay_slots(machine::Function& function) const;

    bool describe_constant_temporaries(machine::Function& function) const;

    bool schedule_merge_copy_step(const machine::Function& function,
                                  std::vector<machine::Instruction>& words,
                                  std::size_t load, std::size_t store) const;

    bool schedule_merge_load_gaps(const machine::Function& function,
                                  const machine::Block& block,
                                  std::vector<machine::Instruction>& words) const;

    bool split_allocated_materializations(machine::Function& function) const;

    bool split_aggregate_copy(const machine::Function& function, const machine::Instruction& op,
                              std::vector<machine::Instruction>& words) const;

    bool split_select(const machine::Function& function, const machine::Instruction& value,
                      std::vector<machine::Instruction>& words) const;

    bool split_unaligned(const machine::Function& function, const machine::Instruction& op,
                         std::vector<machine::Instruction>& words) const;

    bool split_materialization(const machine::Function& function,
                               const machine::Instruction& value,
                               std::vector<machine::Instruction>& words,
                               bool count_integer_words) const;

    bool materialize_slot_operands(machine::Function& function) const;

    bool split_entry_parameters(machine::Function& function) const;

    bool private_clobbers(const hir::Function& entity) const;

    AllocatedInterface allocated_interface(
        const machine::Function& function, const std::optional<PrivateCallSummary>& summary) const;

    void save_priced_clobbers(machine::Function& function) const;

    void record_private_clobbers(const machine::Function& function);

    static bool uses_floating_registers(const machine::Function& function);

    std::unordered_set<std::uint32_t> clobbered_registers(
        const machine::Function& function, bool homes, bool include_calls = true,
        const ReturnPaths& paths = {}) const;

    std::uint16_t private_kept_bits(const machine::Function& function) const;

    void color_home_slots(machine::Function& function) const;

    bool resolve_registry_ties(machine::Function& function);

    void select_storage_operands(machine::Function& function);

    void verify_registers(const machine::Function& function);

    void select_staging_registers(const mir::ManagedFunction& source, const AbiEntry& abi);

    std::optional<mir::ManagedFunction> loop_load_pre_trial(
        const mir::ManagedFunction& source, const mir::GroupEffects* effects) const;

    machine::Function lower_function(const mir::ManagedFunction& source,
                                     const FunctionInputs* trial_inputs = nullptr);

    std::optional<machine::Function> price_loop_load_pre(
        const machine::Function& baseline, const mir::ManagedFunction& trial,
        const FunctionInputs* trial_inputs);

    machine::Function lower_function_body(const mir::ManagedFunction& source);

    std::optional<machine::PhysicalRegisterId> find_frame_anchor(
        const hir::Function& entity, bool static_stack = false) const;

    void select_frame_anchor(const hir::Function& entity);

    const mir::ManagedModule& managed_;
    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const PicModel pic_;
    std::function<bool(machine::Function&)> frame_lowering_;
    // Whether the function's operations that may raise a trapped floating
    // exception keep their order (trap_order).
    bool traps_in_place_{};
    const FunctionInputs* inputs_{};
    std::optional<PrivateCallSummary> summary_;
    unsigned result_width_{64};
    AllocatedInterface allocated_interface_;
    LoweringGroup* group_{};
    machine::Function current_;
    std::vector<std::uint32_t> address_uses_;
    const mir::ManagedFunction* source_{};
    mir::RecordResultCaptures record_captures_;
    std::unordered_set<std::uint32_t> forwarded_results_;
    // Whether calls need a separately allocated outgoing area.
    // Numbers the selected instructions for -g's variable bindings.
    std::unordered_map<std::uint32_t, hir::TypeId> call_result_types_;
    native::DebugBindingSelection* debug_selection_{};
    std::vector<std::optional<machine::VirtualRegisterId>> value_registers_;
    // The low and high halves of each 128-bit value, and the halves that
    // selection defined as zero.
    std::unordered_map<std::uint32_t, std::vector<machine::Register>> wide_registers_;
    std::unordered_set<std::uint32_t> zero_registers_;
    // The function is naked: frameless, spill-free allocation over its
    // declared registers, and hard-bound objects live in their registers.
    bool naked_{};
    // The naked body binds a data base's register, through which it then
    // reaches no object.
    bool binds_data_base_{};
    // The allocation may color t2 and t3, which the instructions whose
    // expansions use them as scratches clobber.
    mutable unsigned scratch_channels_{};
    bool scratch_colors_{};
    bool low_scratch_colors_{};
    unsigned floating_scratch_channels_{};
    // The function's values may take odd FPRs (permits_odd_fpr_colors).
    bool odd_fpr_colors_{};
    // Instructions that the instruction being selected needs before it,
    // and after it.
    std::vector<machine::Instruction> prelude_;
    std::vector<machine::Instruction> postlude_;
    // Speed-goal load-latency schedules; see schedule_instructions.
    bool latency_schedules_{};
    bool ordered_stores_{};
    std::vector<bool> placed_stores_;
    // The blocks whose regions the latency pass may reorder (all when
    // empty), and those whose code it changed, by block id.
    std::vector<bool> latency_blocks_;
    std::vector<bool> latency_changed_;
    std::optional<machine::Function> schedule_fallback_;
    // The clocks that the last latency pass left in each block on two pipes,
    // whose orders it can search less, or not at all (0) beside a plan, and
    // the function behind the first such pass, whose loops may still overlap
    // their passes.
    std::vector<unsigned> latency_clocks_;
    std::optional<machine::Function> scheduled_;
    std::vector<unsigned> scheduled_clocks_;
    // For each block whose passes overlap, the clock that the modulo
    // schedule gives each instruction.
    std::unordered_map<std::uint32_t, std::vector<unsigned>> pass_plans_;
    unsigned search_effort_{1};
    // The function with loop constants hoisted only below the headroom,
    // and the weighted cycles that hoisting into the headroom saves; see
    // hoist_constants.
    std::optional<machine::Function> headroom_fallback_;
    std::uint64_t headroom_gain_{};
    // How often the block being scheduled runs, and the cycles the latency
    // schedules save, weighted by how often their blocks run.
    std::uint64_t region_weight_{1};
    std::uint64_t latency_gain_{};
    // The registers of each bank that the RSP's schedule leaves to the allocator.
    std::size_t spared_colors_{};
    std::unordered_map<std::uint32_t, machine::PhysicalRegisterId>
        hard_slots_;
    // The home of the hidden pointer to the function's result object.
    std::optional<machine::StackSlotId> result_pointer_home_, argument_copies_, record_carrier_, variadic_save_slot_;
    std::vector<machine::Register> result_pointers_;
    std::vector<std::pair<ValuePiece, machine::Register>> tail_input_pointers_;
    std::unordered_map<std::uint32_t, machine::StackSlotId> aggregate_homes_;
    // Cells that planned functions return (plan_dynamic_interfaces). In
    // such a function: the parameter index of each channel value, and the
    // final cell that the copy-out of the block being lowered stores. In a
    // caller: the copy-ins and channel lifetimes that vanish, the word each
    // copy-in passes, the call and argument that each copy-out reads, the
    // only copy-out of a cell, whose value its call defines, and the value
    // each call defines for a cell.
    RegisterUnits hard_units_;
    std::map<std::uint32_t, unsigned> hard_widths_;
    std::map<std::size_t, machine::Register> manual_channels_, manual_output_pointers_;
    std::optional<machine::StackSlotId> scalar_result_home_;
    std::unordered_map<std::uint32_t, std::uint32_t> returned_channels_;
    std::unordered_map<std::uint32_t, mir::ValueId> block_cells_;
    std::unordered_set<std::uint32_t> vanishing_values_;
    std::unordered_set<std::uint32_t> exact_signs_;
    std::unordered_set<std::uint32_t> vanishing_slots_;
    std::map<std::pair<std::uint32_t, std::size_t>, mir::ValueId> cell_inputs_;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> cell_loads_;
    std::map<std::pair<std::uint32_t, std::size_t>, mir::ValueId> cell_definitions_;
    std::map<std::pair<std::uint32_t, std::size_t>, machine::Register> cell_outputs_;
};

} // namespace detail

} // namespace cross::mips
