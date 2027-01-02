// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_carry.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/tail_transport.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

class MachineLowerer {
public:
    MachineLowerer(const mir::ManagedModule& managed,
                   const hir::Module& hir_module,
                   const ManualAbiPlans& manual_plans,
                   const DynamicAbiPlans& dynamic_plans,
                   const Subtarget& subtarget,
                   const CompilerOptions& options,
                   Diagnostics& diagnostics)
        : managed_(managed), hir_(hir_module), manual_plans_(manual_plans),
          dynamic_plans_(dynamic_plans), subtarget_(subtarget),
          options_(options),
          diagnostics_(diagnostics) {}

    machine::Module run(const mir::ManagedFunction* only);

private:
    bool floating_value(mir::ValueId value) const;

    machine::Operand vector_metadata(hir::TypeId type, std::optional<bool> sign = {}) const;

    std::optional<std::vector<machine::ImmediateOperand>>
    constant_vector_lanes(mir::ValueId id, unsigned depth = 0) const;
    std::optional<std::vector<machine::ImmediateOperand>>
    find_constant_lanes(mir::ValueId id, unsigned depth) const;

    bool has_result(const mir::ManagedValue& value) const;

    machine::Register reg(mir::ValueId value) const;

    machine::Instruction target_instruction(machine::TargetOpcodeId opcode,
                                            SourceLocation location);

    machine::Register scalar_temporary(machine::IntegerMode mode, SourceLocation location,
                                       machine::VirtualRegisterClass bank);

    machine::Register integer_temporary(machine::IntegerMode mode, SourceLocation location);

    machine::ImmediateOperand argument_constant(mir::ValueId id, const ValuePiece& piece, machine::IntegerMode mode) const;

    machine::Register promote(mir::ValueId id, const ValuePiece& piece,
                              const machine::Instruction& user,
                              std::vector<machine::Instruction>& code);

    void promote_call_arguments(const mir::ManagedValue& value,
                                machine::Instruction& call,
                                const std::optional<SignatureLayout>& layout,
                                std::vector<machine::Instruction>& code);

    bool undefined(mir::ValueId id) const;

    void promote_result(const mir::ManagedTerminator& terminator,
                        machine::Instruction& result,
                        std::vector<machine::Instruction>& code);

    std::optional<machine::Instruction> receive_promoted(
        const mir::ManagedValue& value, machine::Instruction& instruction,
        const std::optional<SignatureLayout>& layout);

    std::optional<ReturnAssignment> own_result() const;

    bool scalar_boundary_type(hir::TypeId type) const;

    std::optional<machine::Instruction> select_short_vectors(
        const mir::ManagedValue& value, machine::Instruction& op,
        std::vector<machine::Instruction>& before);

    bool register_boundary_type(hir::TypeId type) const;

    std::optional<machine::Register> scalar_endpoint(
        const ValuePiece& piece, machine::Register value) const;

    static machine::Instruction boundary_copy(
        machine::Register target, machine::Register source,
        const machine::Instruction& boundary, bool abi_transport = true);

    struct BoundaryAddress {
        machine::Operand base;
        std::int64_t offset{};
        bool value_home{};
        // Owned bytes for an incoming, outgoing, or pointer-based object.
        // Frame and virtual homes derive their bounds from their own storage.
        unsigned extent{};
    };

    static BoundaryAddress frame_address(machine::StackSlotId slot);

    BoundaryAddress boundary_snapshot(unsigned bits, SourceLocation location);

    static BoundaryAddress abi_stack(machine::AbiStackArea area, std::size_t offset);

    BoundaryAddress value_home(machine::Register value);

    BoundaryAddress value_address(machine::Register value);

    unsigned boundary_capacity(const BoundaryAddress& address) const;

    machine::Instruction manual_memory_copy(
        const machine::Instruction& boundary, BoundaryAddress source,
        BoundaryAddress destination, unsigned bits);

    machine::Register record_piece_extension(machine::Register carrier, const ValuePiece& piece,
                                             const machine::Instruction& boundary,
                                             std::vector<machine::Instruction>& code);

    static machine::IntegerMode piece_mode(const ValuePiece& piece);

    bool selectable_register_piece(const ValuePiece& piece) const;

    static machine::Register piece_endpoint(const ValuePiece& piece,
                                            machine::IntegerMode mode);

    machine::Instruction boundary_access(
        const machine::Instruction& boundary, BoundaryAddress address,
        machine::Register reg, unsigned bits, bool load,
        const ValuePiece* piece = nullptr);

    void add_boundary_address(machine::Instruction& access,
                              BoundaryAddress address, std::string_view scratch,
                              bool reads_owner = true);

    machine::Instruction boundary_address(const machine::Instruction& boundary,
                                           BoundaryAddress address, machine::Register target);

    machine::Register take_boundary_address(
        const machine::Instruction& boundary, BoundaryAddress address,
        std::vector<machine::Instruction>& code);

    void declare_record_copy_loop(machine::Instruction& instruction, unsigned bytes);

    machine::Instruction boundary_memory_copy(
        const machine::Instruction& boundary, BoundaryAddress source,
        BoundaryAddress target, unsigned bits, bool extended_float = false);

    bool selectable_storage_pieces(const std::vector<ValuePiece>& pieces,
                                   bool indirect) const;
    machine::Register receive_pointer(
        const machine::Instruction& boundary, BoundaryAddress home,
        std::vector<machine::Instruction>& code, unsigned bits = 64);

    static bool fixed_piece_access(const ValuePiece& piece);

    std::optional<machine::StackSlotId> hidden_result_home(std::size_t index) const;

    bool select_storage_parameter(const mir::ManagedValue& value,
                                 const machine::Instruction& parameter,
                                 std::vector<machine::Instruction>& code);

    const CallLayout* entry_arguments() const;

    bool explicit_entry() const;

    bool vector_parameter(const machine::Instruction& op) const;

    void select_parameter(const mir::ManagedValue& value,
                          machine::Instruction& instruction);

    std::optional<machine::Instruction> select_call_result(
        const mir::ManagedValue& value, machine::Instruction& call,
        const std::optional<SignatureLayout>& layout);

    bool selectable_storage_result(const machine::Instruction& call,
                                  const ReturnAssignment& result) const;

    BoundaryAddress delivery_address(const machine::Instruction& call,
                                     std::vector<machine::Instruction>& code);

    void select_storage_call_result(machine::Instruction& call,
                                   const ReturnAssignment& result,
                                   std::vector<machine::Instruction>& code);

    machine::Instruction prepare_call(const machine::Instruction& call);

    void select_hard_register_transfers(
        const machine::Instruction& call, std::vector<machine::Instruction>& code,
        bool load);

    struct TailArguments {
        std::unordered_map<const ValuePiece*, BoundaryAddress> buffers;
        std::unordered_set<const ValuePiece*> untouched;
        std::vector<BoundaryAddress> result_pointers;
    };

    void select_call_arguments(const mir::ManagedValue& value, machine::Instruction& call,
                               const std::optional<SignatureLayout>& layout,
                               std::vector<machine::Instruction>& code,
                               const TailArguments* tail = nullptr);

    static machine::Register manual_register(const RegisterView& view, unsigned bits);

    static bool manual_direct_register(const ManualBoundary& boundary);

    BoundaryAddress manual_home(std::string_view name) const;

    static BoundaryAddress manual_stack(const ManualAbiPlan& plan, const ManualBoundary& boundary,
                                        machine::AbiStackArea area, unsigned extent = 0);

    static bool manual_shared_address(const ManualParameterPlan& parameter);

    static BoundaryAddress manual_operand_home(const machine::Operand& operand);

    static std::vector<ValuePiece> manual_pieces(const ManualBoundary& boundary, unsigned bits);

    void manual_register_transfer(const machine::Instruction& boundary,
                                  const ManualBoundary& channel, unsigned bits,
                                  BoundaryAddress address, bool load,
                                  std::vector<machine::Instruction>& code,
                                  std::vector<machine::Register>* endpoints = nullptr,
                                  const RegisterView* scratch = nullptr);

    const RegisterView* manual_piece_scratch(const ManualAbiPlan& plan) const;

    static machine::Register x87_endpoint(unsigned position);

    machine::Instruction manual_x87_access(const machine::Instruction& boundary,
                                           BoundaryAddress address, hir::TypeId type,
                                           unsigned depth, bool push);

    BoundaryAddress manual_parameter_home(const machine::Instruction& value);

    BoundaryAddress manual_entry_snapshot(unsigned bytes, SourceLocation location,
                                          std::string name);

    std::vector<machine::Instruction> capture_manual_entry(
        const ManualAbiPlan& plan, machine::Block& block, std::size_t count);

    BoundaryAddress manual_dereference(const machine::Instruction& boundary, BoundaryAddress pointer,
                                       std::vector<machine::Instruction>& code, unsigned extent);

    void select_manual_parameter(const ManualAbiPlan& plan, const machine::Instruction& value,
                                 std::vector<machine::Instruction>& code);

    machine::Instruction manual_stack_rewind(const machine::Instruction& call, std::uint64_t bytes);

    struct ManualTailArguments {
        std::vector<std::optional<BoundaryAddress>> copies;
        std::vector<std::optional<BoundaryAddress>> channels;
        std::vector<bool> untouched;
        std::vector<machine::Register> delivered;
        std::optional<BoundaryAddress> result_pointer;
        const RegisterView* jump_register{};
    };

    void select_manual_call(const ManualAbiPlan& plan, machine::Instruction call,
                            bool tail, std::vector<machine::Instruction>& code,
                            const ManualTailArguments* mandatory = nullptr);

    void select_manual_return(const ManualAbiPlan& plan, machine::Instruction& result,
                              std::vector<machine::Instruction>& code);

    std::optional<BoundaryAddress> tail_output_pointer(
        const ManualParameterPlan& parameter, const machine::Instruction& call,
        std::vector<machine::Instruction>& code);

    static bool same_manual_output(const ManualAbiPlan& own, const ManualBoundary& left,
                                   const ManualAbiPlan& callee, const ManualBoundary& right);

    std::string_view deliver_manual_tail_outputs(const ManualAbiPlan& own, const mir::ManagedValue& value,
        const machine::Instruction& call, const CallLayout& outgoing,
        std::vector<machine::Instruction>& code, std::vector<machine::Register>& delivered,
        const ManualAbiPlan* callee = nullptr,
        const SignatureLayout* automatic = nullptr);

    std::string_view prepare_manual_tail(const ManualAbiPlan& plan, const mir::ManagedValue& value,
        const machine::Instruction& call, ManualTailArguments& tail, std::vector<machine::Instruction>& code);

    void select_manual_boundaries();

    static bool x87_results(const std::vector<ValuePiece>& pieces);

    void place_storage_result(machine::Instruction& result, bool undefined,
                             std::vector<machine::Instruction>& code);

    void place_result(const mir::ManagedTerminator& terminator,
                      machine::Instruction& result,
                      std::vector<machine::Instruction>& code);

    bool symbol_address_scratch(const machine::SymbolOperand& symbol) const;

    void declare_symbol_address_scratch(machine::Instruction& instruction,
                                        const machine::SymbolOperand& symbol);

    void declare_symbol_access_scratch(machine::Instruction& instruction,
                                       const machine::SymbolOperand& symbol);

    void declare_tls_descriptor(machine::Instruction& instruction, const machine::SymbolOperand& symbol);

    void declare_slot_staging(machine::Instruction& instruction, machine::Register value);

    void declare_home_staging(
        machine::Instruction& instruction,
        std::initializer_list<std::string_view> scratch = {"rax"});

    static void append_fixed_clobber(machine::Instruction& instruction,
                                     std::string_view name,
                                     machine::IntegerMode mode);

    bool current_function_may_clobber(
        const RegisterView& candidate) const;

    unsigned available_vector_bits() const;

    void diagnose_preservation_width(const RegisterView& view, unsigned bits);

    void add_preserved_storage(std::uint32_t storage, unsigned required_bits = 0);

    void preserve_boundary_contract();

    bool word_quad_load(const mir::ManagedValue& value) const;

    bool short_vector(hir::TypeId type) const;

    bool register_vector(hir::TypeId type) const;

    bool scalar_vector_load(const mir::ManagedValue& value) const;

    void create_registers(const mir::ManagedFunction& source,
                          const std::unordered_set<std::uint32_t>& word_loads);

    bool returned_in_place(const mir::ManagedValue& value) const;

    machine::StackSlotId record_slot(mir::SlotId slot) const;

    bool whole_indirect_result(const mir::ManagedFunction& source) const;

    unsigned vector_boundary(const AbiValue& value) const;

    void create_stack_slots(const mir::ManagedFunction& source);

    VariadicStateValue resolve_variadic_state(const mir::ManagedValue& value) const;

    std::optional<machine::Instruction> variadic_immediate_store(
        const mir::ManagedValue& store, const mir::ManagedValue& data,
        machine::StackSlotOperand address);

    machine::Instruction select_variadic_state(const mir::ManagedValue& value);

    std::optional<machine::Instruction> select_float_words(const mir::ManagedValue& value);

    std::optional<std::pair<mir::ValueId, unsigned>> word_half(const mir::ManagedValue& slice) const;

    std::optional<machine::Instruction> select_word_halves(const mir::ManagedValue& value,
                                                         std::vector<machine::Instruction>& before);

    Opcode dword_product(const mir::ManagedValue& product) const;

    std::optional<machine::Instruction> select_widening_word_product(
        const mir::ManagedValue& value, std::vector<machine::Instruction>& before);

    static bool wide_float_shift(const mir::ManagedFunction& function, const hir::Module& hir,
                                 const mir::ManagedValue& node, mir::BinaryOperation op);

    std::optional<machine::Instruction> select_composed_words(
        const mir::ManagedValue& input, machine::Register target);

    std::optional<machine::Instruction> select_four_singles(const mir::ManagedValue& value);

    // A mask has the same value in all unrolled copies. Share its
    // definition in the block so loop motion sees just one candidate.
    using LiteralKey = std::pair<unsigned, std::array<std::uint8_t, 64>>;
    std::map<LiteralKey, machine::Register> shuffle_literals_;
    std::unordered_set<std::uint32_t> local_packs_;
    std::unordered_set<std::uint32_t> narrow_conversions_;

    bool narrow_conversion(mir::ValueId id, const mir::UseLists& uses) const;

    void local_pack(const mir::ManagedValue& pack, const mir::UseLists& uses);

    // Share a literal where loop motion or repeated shuffles in a
    // peeled body can amortize the load. Charge one color per index.
    std::unordered_set<unsigned> resident_permutations_;
    bool priced_permutations_{};

    void price_shuffle_indices();

    machine::Instruction lower_permutation(const mir::ManagedValue& value,
                                           std::vector<machine::Instruction>& before);

    machine::Instruction lower_lane_steps(const mir::ManagedValue& value,
                                          std::vector<machine::Instruction>& before,
                                          const std::optional<PermutationRecipe>& plan,
                                          const LanePermutation* query = nullptr);

    machine::Instruction lower_value(const mir::ManagedValue& value,
                                     std::optional<mir::FrameSlotAccess> frame,
                                     std::vector<machine::Instruction>& before);

    machine::Instruction lower_terminator(
        const mir::ManagedTerminator& terminator);

    static bool same_tail_register(std::string_view a, std::string_view b);

    static CallLayout tail_manual_stack(const ManualAbiPlan& plan);

    void reserve_tail_outputs(const ManualAbiPlan& plan, TailCopyStorage& storage) const;

    std::vector<ReturnAssignment> tail_manual_results(const ManualAbiPlan& plan) const;

    std::string_view tail_boundary_failure(const machine::Instruction& call,
        const CallLayout& outgoing, const std::vector<ReturnAssignment>& results,
        const AbiEntry& abi, std::size_t callee_pop) const;

    bool extended_automatic_tail(const machine::Instruction& call, const SignatureLayout& layout) const;

    bool select_automatic_tail(const mir::ManagedValue& value, machine::Instruction& call,
                               const std::optional<SignatureLayout>& layout,
                               std::vector<machine::Instruction>& code);

    std::optional<machine::SymbolOperand> materialize_large_tail_target(
        machine::Instruction& call, std::vector<machine::Instruction>& code);

    const RegisterView* tail_jump_register(std::span<const machine::Register> inputs) const;

    machine::StackSlotId tail_input_home(const ValuePiece& piece);

    static bool carry_preserving_value(const mir::ManagedFunction& function, const hir::Module& hir,
                                       const mir::ManagedValue& value);

    machine::Instruction lower_carry_step(const mir::ManagedValue& result,
                                           const mir::CarryStep& step);

    void lower_blocks(const mir::ManagedFunction& source);

    static bool parameter_instruction(
        const machine::Instruction& instruction);

    using Additions = std::unordered_map<const machine::Instruction*, std::vector<machine::Instruction>>;

    // A new operation can require scratch even when all its operands are
    // virtual. Keep incoming captures together (some inputs are implicit)
    // and wait for every explicit fixed input or result to be consumed.
    struct InsertionPoints {
        std::vector<const machine::Instruction*> after_definition;
        std::optional<std::size_t> entry;
        bool before_entry_terminator{};
    };

    InsertionPoints insertion_points() const;

    void insert_after(Additions& additions);

    static unsigned parameter_index(const machine::Instruction& instruction);

    void select_variadic_entry(std::vector<machine::Instruction>& registers);

    void fold_entry_pointer_captures(machine::Block& entry, std::size_t count);

    bool capture_forwarded_pointer(machine::Block& entry, std::size_t parameters,
                                   const ValuePiece& piece, const machine::Instruction& boundary,
                                   std::vector<machine::Instruction>& registers);

    void hoist_parameter_captures();

    void split_entry_parameters();

    void propagate_machine_copies();

    void fold_splat_constants();

    void fold_vector_qword_multiply_immediates();

    void hoist_vector_qword_multiply_high_halves();

    void fold_vector_shift_immediates();

    void recognize_vector_byte_swaps();

    void hoist_vector_byte_swap_masks();

    void fold_promoted_extensions();

    void eliminate_dead_machine_values();

    void select_boundary_homes();

    void share_unpack_zeros();

    void select_rematerialization();

    void fuse_vector_reductions();

    static bool immediate_binary_opcode(
        machine::TargetOpcodeId opcode);

    static machine::TargetOpcodeId binary_base_opcode(
        machine::TargetOpcodeId opcode);

    static bool immediate_commutative_opcode(
        machine::TargetOpcodeId opcode);

    static bool encodable_binary_immediate(
        machine::TargetOpcodeId opcode,
        const machine::ImmediateOperand& immediate,
        unsigned bits);

    void select_binary_immediates();

    void balance_prefix_sums(machine::Block& block, std::span<const unsigned> reads);

    void combine_machine_immediates();

    void eliminate_redundant_machine_expressions();

    void eliminate_redundant_machine_loads();

    void combine_division_results(bool wide_only);

    void fuse_scalar_division_results();

    void split_loop_guards(std::span<const unsigned> users);

    static bool speculatable_guard_instruction(const machine::Instruction& op);

    void fuse_compare_branches();

    void hoist_vector_comparison_sign_masks();

    void form_dense_jump_tables();

    void fuse_compare_selects();

    void fold_truncated_clamps(std::span<const unsigned> uses);

    void pack_clamped_bytes(
        const std::unordered_map<std::uint32_t, machine::Register>& inputs,
        std::span<const machine::Instruction* const> definitions,
        std::unordered_map<const machine::Instruction*, std::optional<machine::Instruction>>& stores);

    void fold_float_select_constants();

    static std::optional<bool> select_minimum(const machine::Instruction& compare,
                                              const machine::Instruction& select);

    void fuse_compare_float_selects();

    void fold_inverted_masks();

    void fuse_vector_selects();

    native::DenseSet call_live_addresses() const;

    void fold_constant_index_addresses(const native::DenseSet& keep);

    void split_indexed_address_scales(const std::vector<unsigned>& uses);

    void group_far_offsets();

    void fold_indexed_memory_addresses();

    void fold_address_index_offsets();

    void fold_indexed_base_offsets(const native::DenseSet& keep);

    void fuse_borrow_selects();

    static Opcode inverted_equality(Opcode op);

    void fold_masked_zero_tests();

    void fold_vector_lane_memory();

    void fold_vector_memory_operands();

    void narrow_comparisons();

    void fold_narrow_loads();

    void fold_scalar_memory_operands();

    void fold_float_memory_operands();

    bool scheduling_barrier(const machine::Instruction& instruction) const;

    using BankPressure = std::array<unsigned, 2>;
    static constexpr std::initializer_list<std::string_view> ordinary_integer_names{
        "r8", "r9", "r10", "r11", "rdx", "rdi", "rsi", "rbx", "r12", "r13", "r14", "r15"};
    static constexpr BankPressure ordinary_bank_colors{12, 13};

    unsigned volatile_integer_colors() const;

    std::optional<unsigned> scheduling_bank(machine::Register reg) const;

    struct RegionReads {
        std::size_t uses{}, readers{}, reader_xor{};
    };

    void schedule_region(std::vector<machine::Instruction>& instructions,
                         std::size_t begin, std::size_t end,
                         machine::BlockId owner, const native::LiveSet& live_out,
                         bool favor_integer_copy, std::vector<RegionReads>& reads);

    std::vector<machine::Register> overwritten_sources(
        const machine::Instruction& value) const;

    void schedule_blocks();

    void cluster_shared_compare_selects();

    void merge_linear_blocks();

    void hoist_loop_constants();

    void schedule_block_layout();

    void rotate_guarded_loop_paths();

    static bool safely_speculatable_across_branch(
        const machine::Instruction& instruction);

    void schedule_across_blocks();

    void select_cfa_anchor();

    void split_wide_register_pairs();

    void fold_shifted_truncations();

    void widen_dword_high_products();

    void combine_word_borrows();

    void reuse_arithmetic_flags();

    void eliminate_identity_copies();

    void fold_phi_flag_branches();

    static machine::Instruction integer_copy(const machine::Instruction& near,
                                              machine::Register to, machine::Register from,
                                              bool prefer_endpoint = false);

    void select_fixed_scalar_operands();

    void resolve_fixed_scalar_memory();

    bool allocates_registers() const;

    void select_allocation_operands(machine::Instruction& instruction, bool share_dwords,
                                    const native::LiveSet& overwritten);

    void select_operand_homes();

    struct LoopAddress {
        machine::BlockId preheader;
        machine::Register address;
        machine::Instruction recipe;
        std::vector<std::pair<machine::BlockId, std::size_t>> readers;
    };

    std::vector<LoopAddress> loop_address_candidates() const;

    void extend_converted_integers();

    void localize_symbol_addresses();

    void bind_debug_constant(machine::Register value, const machine::ImmediateOperand& immediate);

    void place_fixed_constants();

    void allocate_naked();
    bool check_fixed_registers(std::unordered_set<unsigned> writable);
    void allocate_registers();

    void share_temporary_homes();

    void sink_test_extensions();

    void allocate_values();

    static bool immediate_home_update(const machine::Instruction& op);

    void color_registers();

    std::vector<std::optional<machine::StackSlotId>> spill_homes() const;

    machine::Instruction spill_transfer(const machine::Instruction& near,
                                               machine::Register reg,
                                               machine::StackSlotOperand slot, bool reload);

    std::optional<machine::Register> assigned(machine::Register value) const;

    bool cheap_call_recipe(const machine::Instruction& op) const;

    void materialize_call_saves();

    void materialize_simd_slot_access(const machine::Instruction& operation,
                                      const std::vector<std::optional<machine::StackSlotId>>& homes,
                                      std::vector<machine::Instruction>& code, bool load);

    bool materialize_x87_arithmetic(const machine::Instruction& operation,
                                    const std::vector<std::optional<machine::StackSlotId>>& homes,
                                    std::vector<machine::Instruction>& code);

    void annotate_qword_multiply_scales();

    void reload_vector_literals(const std::vector<std::optional<machine::StackSlotId>>& homes);

    void materialize_simd_operands();

    void forward_scalar_spills(std::vector<machine::Instruction>& code,
                               const std::vector<unsigned>& reads);

    void materialize_scalar_spills();

    struct CallArea {
        std::size_t size{};
        std::size_t alignment{};
    };

    void overlay_variadic_layout(const ManualAbiPlan& manual,
                                 const hir::FunctionSignature& signature,
                                 SignatureLayout& layout);

    std::optional<CallArea> call_outgoing_area(
        const machine::Instruction& call,
        std::optional<SignatureLayout>* layout, bool diagnose);

    bool outgoing_area_realigned();

    void select_sibling_calls(bool dynamic_stack);

    void select_x87_stack();

    void elide_inactive_homes(const std::vector<bool>& candidates);

    void protect_private_calls();

    std::uint32_t place_local_slots(const std::vector<machine::StackSlotId>& order,
                                    std::uint32_t begin);

    void keep_argument_homes();

    void finalize_frame();

    void prepare_edge_programs();

    bool placeable(const hir::FunctionSignature& signature,
                   const std::vector<hir::TypeId>& argument_types,
                   SourceLocation location, bool definition);

    bool interfaces_placeable(const mir::ManagedFunction& source);

    std::optional<machine::Function> lower_function(const mir::ManagedFunction& original);

    const mir::ManagedModule& managed_;
    const hir::Module& hir_;
    const ManualAbiPlans& manual_plans_;
    const DynamicAbiPlans& dynamic_plans_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    ExpansionRegisters temps_;
    machine::Function current_;
    struct ImpliedMask {
        machine::Register input;
        std::uint64_t bits;
    };
    std::unordered_map<std::uint32_t, ImpliedMask> implied_masks_;
    std::vector<bool> shared_gpr_ranges_;
    std::vector<std::uint32_t> address_uses_;
    const mir::ManagedFunction* source_{};
    // Gives the selected instructions what the variables hold, for -g.
    native::DebugBindingSelection* debug_selection_{};
    struct WordProducts {
        std::array<mir::ValueId, 2> inputs;
        mir::CastOperation extension;
        machine::Register low, high;
    };
    std::optional<WordProducts> word_products_;
    std::unordered_set<std::uint32_t> transferred_words_;
    std::unordered_set<std::uint32_t> software_float_returns_;
    std::vector<std::optional<machine::VirtualRegisterId>> value_registers_;
    // Expressions share operands, so each value answers once.
    mutable std::unordered_map<std::uint32_t, std::optional<std::vector<machine::ImmediateOperand>>> constant_lanes_;
    // The home of the hidden pointer to the function's result object.
    std::optional<machine::StackSlotId> result_pointer_home_;
    // The function's automatic interface; none for a manual or dynamic plan.
    std::optional<SignatureLayout> own_layout_;
    ParameterStoragePlan parameter_storage_;
    // The carrier of a received narrow register, which the sender extended
    // by `promotion`.
    struct PromotedValue {
        machine::Register carrier;
        AbiExtensionKind promotion{};
    };
    std::unordered_map<std::uint32_t, PromotedValue> promoted_;
    bool explicit_entry_{};
    const RegisterView* comparison_mask_{};
    std::vector<machine::StackSlotId> selected_result_homes_;
    std::vector<std::pair<ValuePiece, machine::StackSlotId>> tail_input_homes_;
    bool dynamic_stack_{};
    bool hard_register_boundaries_{};
    std::vector<std::pair<machine::Register, machine::StackSlotId>> hard_register_saves_;
    // Reads of each virtual register in the function and, in the block
    // being scheduled, their number and the index of the last one.
    std::vector<unsigned> function_uses_;
    struct BlockReads {
        unsigned count{};
        std::size_t last{};
    };
    std::unordered_map<std::uint32_t, BlockReads> block_reads_;
};

} // namespace cross::x86_64
