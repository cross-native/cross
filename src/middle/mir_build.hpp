// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/continuation_task.hpp"
#include "common/uint128.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "middle/abi_value.hpp"
#include "middle/initializer.hpp"
#include "middle/mir_profile.hpp"
#include "middle/naked.hpp"
#include "target/subtarget.hpp"
#include "target/variadic.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

class ManagedLowerer {
public:
    ManagedLowerer(hir::Module& module, const Subtarget& subtarget,
                   const CompilerOptions& options, Diagnostics& diagnostics,
                   const hir::AbiEndpoints& abi_endpoints, bool speculative = false)
        : hir_(module), subtarget_(subtarget), target_(subtarget.target()),
          options_(options), diagnostics_(diagnostics), abi_endpoints_(abi_endpoints),
          next_patch_id_(module.first_patch_identity),
          speculative_(speculative) {}

    ManagedModule run(const BodyRelease& release);

private:
    struct OrderedChange {};

    std::optional<ManagedFunction> lower_if_eligible(const hir::Function& function);

    bool check_record_transfer(hir::TypeId type, SourceLocation location) const;

    struct LocalBinding {
        SlotId slot;
        hir::TypeId type;
        std::optional<ValueId> dynamic_address;
        std::optional<ValueId> dynamic_size;
        bool register_storage{};
    };

    struct Scope {
        NameMap<LocalBinding> bindings;
        std::vector<SlotId> slots;
        std::optional<ValueId> dynamic_stack_mark;
    };

    struct LoopContext {
        BlockId break_target;
        BlockId continue_target;
        std::size_t retained_scopes{};
        bool is_switch{};
    };

    struct AtomicLvalue {
        ValueId address;
        hir::TypeId object_type;
        bool is_volatile{};
    };

    // WIDTH bits from OFFSET up in the integer that BYTES bytes hold.
    struct BitFieldAccess {
        unsigned width{};
        unsigned offset{};
        unsigned bytes{};
    };

    struct DesignatorAddress {
        ValueId address;
        hir::TypeId type;
        unsigned alignment{1};
        std::optional<BitFieldAccess> bit_field{};
        // The record or union whose object the designator's outermost
        // member access designates, kept through subscripts of array
        // members; none through a may_alias type. With it, where the
        // designated object starts in that object, when constant.
        std::optional<hir::RecordId> record{};
        std::optional<std::uint64_t> record_offset{};
        // The bytes of the last member at a constant offset on the path,
        // which hold what a variable subscript selects.
        std::uint32_t record_begin{}, record_end{};
    };

    // The record or union whose object a load or store accesses
    // (ManagedValue::access_record), and where its bytes start in it.
    struct AccessPath {
        std::optional<hir::RecordId> record;
        std::optional<std::uint64_t> offset;
        // Without an offset (ManagedValue::access_begin).
        std::uint32_t begin, end;
    };

    struct VectorLane {
        std::optional<LocalBinding> local;
        std::optional<DesignatorAddress> memory;
        ValueId index;
        hir::TypeId element_type;
        ManagedValue::LaneAccess access;
    };

    enum class ObjectAccess { Designator, Value };

    struct ActiveDynamicArray {
        const Statement* declaration{};
        std::size_t scope_depth{};

        friend bool operator==(const ActiveDynamicArray&,
                               const ActiveDynamicArray&) = default;
    };

    struct ControlPoint {
        std::size_t scope_depth{};
        std::vector<ActiveDynamicArray> dynamic_arrays;
        std::size_t scope{};
        // The node (scope_nodes_) of the statement that runs last before the
        // point in its scopes.
        std::size_t top{};
    };

    // A statement under the statement that runs before it in its scopes: the
    // one that contains it or the sibling before it (Clang's
    // VarBypassDetector). A parent's index is below its children's, and node
    // 0, the function, has no statement.
    struct ScopeNode {
        std::size_t parent{};
        const Statement* statement{};
        std::size_t scope{};
        // The source of the last bypass that marked the node.
        std::size_t marked_from{std::numeric_limits<std::size_t>::max()};
    };

    void collect_control_points(
        const Statement& statement, hir::FunctionId function,
        std::size_t scope_depth,
        std::vector<ActiveDynamicArray>& dynamic_arrays,
        std::size_t& top, std::size_t scope = 0);

    void bypass(std::size_t target, std::size_t source, std::size_t owner = 0);

    void bypass_gotos(const hir::Function& function);

    void add_scope_slot(SlotId slot);

    std::size_t retained_scopes(const ControlPoint& from, const ControlPoint& to) const;

    void lower_naked_return(const Statement& statement);

    EndpointRegisters endpoint_registers(const hir::Function& function) const;

    void bind_hard_register(const std::string& name, SourceLocation location,
                            hir::TypeId type, std::string_view register_name,
                            const NameKey& key, std::uint32_t index);

    std::optional<ManagedFunction> lower_function(const hir::Function& function);

    void check_effects(const hir::Function& function);

    BlockId new_block(SourceLocation location, bool entry = false);

    ManagedBlock& block(BlockId id) { return current_.blocks.at(id.value); }

    void enter(BlockId id);

    ValueId add_value(ValueKind kind, hir::TypeId type, SourceLocation location);

    ValueId add_effectful(ValueKind kind, hir::TypeId type,
                          SourceLocation location);

    void terminate_no_return(SourceLocation location);

    void terminate(TerminatorKind kind, SourceLocation location,
                   std::optional<ValueId> value, std::vector<BlockId> successors,
                   bool naked_must_tail = false);

    std::optional<NameKey> local_name(const Expr& expression) const;

    bool unbound_naked_parameter(const Expr& expression);

    const LocalBinding* find_local(const NameKey& name) const;

    bool global_scalar(const hir::Object& object) const;

    bool global_object(const hir::Object& object) const;

    const hir::Function* exact_function(std::string_view name,
                                        bool local_static) const;

    std::pair<const hir::Function*, const hir::Object*> resolve_value_name(NameUse name) const;

    const hir::Function* resolve_function(NameUse name) const;

    void collect_copyout_names(const Expr& expression);

    void collect_copyout_names(const Statement& statement);

    const hir::Object* exact_object(std::string_view name,
                                    bool local_static) const;

    const hir::Object* resolve_object(NameUse name) const;

    const hir::Label* resolve_label(NameUse name) const;

    ValueId label_address(const hir::Label& label,
                          SourceLocation location);

    std::optional<PatchSink> resolve_patch_sink(
        const Expr& expression, PatchAddressRepresentation representation);

    bool callable(const hir::Function& function) const;

    hir::TypeId function_pointer_type(const hir::Function& function);

    std::optional<ValueId> function_address(const hir::Function& function,
                                            SourceLocation location);

    ValueId lifetime(ValueKind kind, SlotId slot, SourceLocation location);

    ValueId dynamic_stack_save(SourceLocation location);

    ValueId dynamic_alloca(ValueId bytes, hir::TypeId element, unsigned alignment,
                           SourceLocation location);

    ValueId dynamic_stack_restore(ValueId mark,
                                  SourceLocation location);

    ValueId slot_address(const LocalBinding& binding,
                         SourceLocation location);

    ValueId variadic_state(AbiStateId state, hir::TypeId type,
                           SourceLocation location);

    SlotId variadic_record(const hir::VariadicBinding& binding,
                           const AbiVariadicState* state);

    ValueId variadic_value(const hir::VariadicBinding& binding,
                           std::optional<SlotId> record, SourceLocation location);

    // For private cursors whose reads all have one type and stride,
    // a single running address suffices. The end of the saved bank and
    // the beginning of the stack arguments are invariant across reads.
    struct VariadicRange { ValueId first, end, stack; };

    std::optional<VariadicRange> variadic_range(const AbiEntry& abi, const AbiVariadicState& state,
                                                const hir::VariadicBinding& binding, const Expr& read);

    ValueId variadic_offset(ValueId address, std::int64_t displacement, SourceLocation location);

    ValueId variadic_field(const AbiEntry& abi, ValueId base, const AbiVariadicField& field,
                           SourceLocation location);

    void variadic_piece(ValueId to, unsigned offset, ValueId from, unsigned bytes,
                        SourceLocation location);

    ValueId variadic_align(ValueId value, std::size_t alignment, SourceLocation location);

    ValueId variadic_record_read(const AbiEntry& abi, ValueId list, const VariadicArgument& plan,
                                 hir::TypeId type, SourceLocation location);

    ContinuationTask<std::optional<ValueId>> lower_variadic_async(const Expr& expression);

    ValueId global_address(const hir::Object& object,
                           SourceLocation location);

    ValueId address_index(ValueId index, SourceLocation location);

    ValueId indexed_address(ValueId base, ValueId index,
                            hir::TypeId pointee, SourceLocation location);

    hir::TypeId qualified_array_element(hir::TypeId array) const;

    ValueId decay_array_address(ValueId address, hir::TypeId array,
                                SourceLocation location);

    const hir::RecordMember* resolve_member(hir::TypeId record_type,
                                            const MemberName& name,
                                            SourceLocation location,
                                            bool diagnose = true);

    hir::TypeId qualified_member_type(hir::TypeId record_type,
                                      const hir::RecordMember& member);

    hir::TypeId bit_field_storage_type(hir::TypeId member_type, unsigned bytes);

    LocalBinding compound_storage(hir::TypeId type, SourceLocation location, bool is_volatile);

    ContinuationTask<std::optional<DesignatorAddress>> lower_designator_address_async(
        const Expr& expression, ObjectAccess access = ObjectAccess::Designator);

    std::optional<DesignatorAddress> lower_designator_address(
        const Expr& expression, ObjectAccess access = ObjectAccess::Designator);

    std::optional<hir::TypeId> designator_type(
        const Expr& expression, bool* is_bit_field = nullptr,
        ObjectAccess access = ObjectAccess::Designator);

    const Expr* vector_lane_expression(const Expr& expression);

    ContinuationTask<std::optional<VectorLane>> lower_vector_lane_async(const Expr& expression,
                                                bool require_address = false);

    std::optional<VectorLane> lower_vector_lane(const Expr& expression,
                                                bool require_address = false);

    std::optional<ValueId> load_vector_lane(const VectorLane& lane,
                                             SourceLocation location);

    std::optional<ValueId> store_vector_lane(const VectorLane& lane,
                                              ValueId value,
                                              SourceLocation location);

    ContinuationTask<std::optional<AtomicLvalue>> lower_atomic_lvalue_async(
        const Expr& expression);

    std::optional<AtomicLvalue> lower_atomic_lvalue(
        const Expr& expression);

    std::optional<ByteOrder> scalar_storage_order(hir::TypeId type) const;

    bool reverses_bytes(hir::TypeId type) const;

    bool reversed_extended_float(hir::TypeId type) const;

    hir::TypeId extended_float_image(hir::TypeId type, bool read);

    ValueId value_view(ValueId source, hir::TypeId type, SourceLocation location);

    ValueId bitwise_origin(ValueId source) const;

    std::optional<ValueId> unswapped(ValueId source) const;

    ValueId storage_order(ValueId source, hir::TypeId type, SourceLocation location);

    ValueId store_extended_float(ValueId address, hir::TypeId type, ValueId source,
                                 SourceLocation location, unsigned alignment, AccessPath path = {});

    ValueId atomic_operation(AtomicOperation operation, hir::TypeId type,
                             std::vector<ValueId> operands,
                             MemoryOrder order, SourceLocation location,
                             MemoryOrder failure = MemoryOrder::SeqCst,
                             bool is_volatile = false);

    ValueId load_slot(const LocalBinding& binding, SourceLocation location);

    ValueId store_slot(const LocalBinding& binding, ValueId source,
                       SourceLocation location, const Expr* output_operand = nullptr);

    ValueId load_global(const hir::Object& object, SourceLocation location);

    ValueId store_global(const hir::Object& object, ValueId source,
                         SourceLocation location);

    std::optional<ValueId> load_indexed(ValueId base, ValueId index,
                                        SourceLocation location);

    std::optional<ValueId> load_pointer(ValueId address, SourceLocation location,
                                        unsigned alignment = 0, AccessPath path = {});

    std::optional<ValueId> store_pointer(ValueId address, ValueId source,
                                         SourceLocation location,
                                         unsigned alignment = 0, AccessPath path = {});

    AccessPath accessed_record(const DesignatorAddress& designator) const;

    std::optional<std::uint64_t> element_offset(std::optional<std::uint64_t> offset,
                                                ValueId index, hir::TypeId element) const;

    std::uint16_t lvalue_classes(hir::TypeId type, std::optional<ValueId> address = std::nullopt) const;

    bool atomic_alignment(hir::TypeId pointee, unsigned alignment, SourceLocation location);

    unsigned pointee_alignment(hir::TypeId pointee, unsigned alignment) const;

    ValueId integer_binary(BinaryOperation operation, hir::TypeId type,
                           ValueId left, ValueId right,
                           SourceLocation location);

    hir::TypeId bit_field_arithmetic_type(hir::TypeId storage);

    ValueId extract_bit_field(ValueId storage, hir::TypeId logical_type,
                              BitFieldAccess field,
                              SourceLocation location);

    hir::TypeId bit_field_value_type(hir::TypeId type);

    // STORAGE is absent for a field without one storage type.
    struct LoadedBitField {
        ValueId value;
        std::optional<ValueId> storage;
    };

    // A packed field that 3, 5 to 7, or 9 to 15 bytes hold is accessed as its
    // low bits and the SHIFT-th ones up, in two integers of the next smaller
    // size, which may overlap. Each is an unsigned field of its own.
    struct BitFieldPart {
        DesignatorAddress place;
        unsigned shift{};
    };

    std::array<BitFieldPart, 2> bit_field_parts(const DesignatorAddress& whole, SourceLocation location);

    std::optional<LoadedBitField> load_bit_field(
        const DesignatorAddress& designator, SourceLocation location);

    std::optional<ValueId> store_bit_field(
        const DesignatorAddress& designator, ValueId source,
        SourceLocation location,
        std::optional<ValueId> loaded_storage = std::nullopt);

    bool initialize_string_array(const LocalBinding& binding,
                                 const Expr& initializer);

    void zero_fill(ValueId base, hir::TypeId element, std::uint64_t first,
                   std::uint64_t limit, SourceLocation location,
                   unsigned alignment = 1);

    bool initialize_empty_dynamic_array(const LocalBinding& binding,
                                        SourceLocation location);

    bool require_dynamic_array_extent(ValueId count,
                                      std::uint64_t minimum,
                                      SourceLocation location);

    void require_within_object(ValueId address, hir::TypeId type, SourceLocation location);
    void require_within_object(ValueId address, ValueId bytes, SourceLocation location);
    void require_subscript_in_bounds(ValueId index, std::uint64_t fixed_count,
                                     std::optional<ValueId> dynamic_count,
                                     bool one_past, SourceLocation location);

    void require_output_channel(ValueId pointer, SourceLocation location);

    void require_bounds_condition(ValueId valid, SourceLocation location,
                                  bool array_subscript = false);

    bool copy_initializer_value(ValueId base, bool object_volatile,
                                const initializer::Item& item,
                                std::optional<DesignatorAddress> prepared = {},
                                bool backwards = false);

    unsigned unit_slot_alignment(hir::TypeId type) const;

    unsigned slot_alignment(const LocalBinding& binding) const;

    std::optional<UInt128> constant_entry_bits(const Expr& entry, hir::TypeId type);

    struct InitializerGap {
        std::uint64_t original, compact, removed;
    };

    std::vector<InitializerGap> initializer_gaps(const initializer::Plan& plan,
                                                  std::uint64_t size, unsigned alignment);

    std::vector<bool> store_initializer_image(ValueId base, std::uint64_t size,
                                              unsigned alignment,
                                              const initializer::Plan& plan,
                                              SourceLocation location,
                                              bool copied = false);

    // A scalar entry's destination: its address and the type it stores.
    struct EntryDestination {
        ValueId address;
        hir::TypeId type;
    };

    bool string_entry(const initializer::Item& item) const;

    void store_string_entry(ValueId base, hir::TypeId byte, const initializer::Item& item);

    hir::TypeId entry_type(bool object_volatile, const initializer::Item& item);

    std::optional<EntryDestination> entry_destination(ValueId base, hir::TypeId byte,
                                                      bool object_volatile,
                                                      const initializer::Item& item);

    std::optional<ValueId> entry_value(const initializer::Item& item,
                                       const EntryDestination& destination);

    void store_entry(const initializer::Item& item, const EntryDestination& destination,
                     ValueId value);

    bool initialize_aggregate_items(
        ValueId base, hir::TypeId byte, bool object_volatile,
        const initializer::Plan& plan, const std::vector<bool>& folded = {},
        std::optional<DesignatorAddress> first_source = {});

    bool initialize_after_entries(ValueId base, hir::TypeId byte, std::uint64_t size,
                                  unsigned alignment, const initializer::Plan& plan,
                                  SourceLocation location,
                                  std::optional<DesignatorAddress> first_source = {},
                                  bool backwards = false);

    bool initialize_dynamic_array(const LocalBinding& binding,
                                  const Expr& source, ValueId count);

    std::optional<ValueId> vector_of_lanes(hir::TypeId type, const initializer::Plan& plan,
                                           SourceLocation location);

    bool initialize_aggregate(const LocalBinding& binding,
                              const Expr& source);

    void end_lifetimes_from(std::size_t retained_scopes,
                            SourceLocation location, bool restore_stack = true);

    void copy_out_parameters(SourceLocation location);

    std::optional<hir::TypeId> atomic_pointee(const Expr& expression);

    std::optional<hir::TypeId> infer_type(const Expr& expression);

    void forget_types();

    std::optional<hir::TypeId> compute_type(const Expr& expression);

    std::optional<hir::TypeId> promote(hir::TypeId type);

    std::optional<hir::TypeId> shift_type(hir::TypeId left, hir::TypeId right);

    std::optional<hir::TypeId> common_lane(hir::TypeId left, hir::TypeId right);

    std::optional<hir::TypeId> conditional_type(const Expr& expression, hir::TypeId left, hir::TypeId right);

    std::optional<hir::TypeId> conditional_type(hir::TypeId left, hir::TypeId right);

    std::optional<hir::TypeId> common_type(hir::TypeId left, hir::TypeId right);

    std::optional<hir::TypeId> vector_mask_type(hir::TypeId vector);

    ValueId address_space_base(const AddressSpaceEntry& space, SourceLocation location);

    ValueId convert_address_space(ValueId source, hir::TypeId destination,
                                  SourceLocation location, bool preserve_null = true);

    ValueId access_address(ValueId address, SourceLocation location);

    ValueId cast(ValueId source, hir::TypeId destination, SourceLocation location);

    bool compatible_pointer_conversion(hir::TypeId source,
                                       hir::TypeId destination,
                                       unsigned depth = 0,
                                       bool intermediate_const = true) const;

    std::optional<ValueId> embedded_pointer_cast(ValueId source, hir::TypeId destination,
                                                 bool explicit_cast, SourceLocation location);

    ValueId assignment_cast(ValueId source, hir::TypeId destination,
                            SourceLocation location);

    ValueId constant(UInt128 integer, hir::TypeId type, SourceLocation location);

    ValueId floating_constant(std::uint64_t bits, hir::TypeId type,
                              std::uint64_t bits_high,
                              SourceLocation location);

    bool null_pointer_value(ValueId value);

    std::optional<ValueId> null_pointer_constant(hir::TypeId type,
                                                 SourceLocation location);

    ValueId booleanize(ValueId source, SourceLocation location);

    ContinuationTask<std::optional<ValueId>> lower_expression_async(const Expr& expression,
                                            std::optional<hir::TypeId> destination = {});

    std::optional<ValueId> lower_expression(const Expr& expression,
                                            std::optional<hir::TypeId> destination = {});

    ContinuationTask<std::optional<ValueId>> lower_binary_async(const Expr& expression);

    std::optional<ValueId> lower_binary(const Expr& expression);

    ValueId record_assumption(const Expr& expression, SourceLocation location);

    std::optional<BinaryOperation> compound_operation(
        std::string_view spelling, hir::TypeId type,
        SourceLocation location);

    std::optional<hir::TypeId> division_type(std::string_view operation, hir::TypeId common);

    std::optional<ValueId> compound_value(std::string_view spelling,
                                           ValueId left, ValueId right,
                                           hir::TypeId destination,
                                           SourceLocation location);

    ValueId unit_value(hir::TypeId type, SourceLocation location);

    std::optional<ValueId> pointer_offset(ValueId base,
                                          hir::TypeId pointer_type_id,
                                          ValueId index, bool addition,
                                          SourceLocation location);

    template<class Compute>
    std::optional<ValueId> atomic_cas_update(const AtomicLvalue& lvalue, hir::TypeId type,
                                             MemoryOrder order, SourceLocation location,
                                             bool return_old, Compute compute);

    std::optional<ValueId> atomic_update(
        const AtomicLvalue& lvalue, ValueId right, std::string_view spelling,
        SourceLocation location, bool return_old = false);

    ContinuationTask<std::optional<ValueId>> lower_atomic_assignment_async(
        const Expr& expression, hir::TypeId object_type);

    std::optional<ValueId> lower_atomic_assignment(
        const Expr& expression, hir::TypeId object_type);

    bool accesses_memory(const Expr& expression, const std::optional<NameKey>& local) const;

    const Expr* literal_initializer(const Expr& expression, hir::TypeId type,
                                    hir::TypeId* resolved_type = nullptr);

    std::optional<std::optional<ValueId>> lower_literal_assignment(const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_assignment_async(const Expr& expression);

    std::optional<ValueId> lower_assignment(const Expr& expression);

    std::optional<MemoryOrder> parse_memory_order(const Expr& expression);

    bool lock_free_atomic_type(hir::TypeId type) const;

    bool valid_failure_order(MemoryOrder success,
                             MemoryOrder failure) const;

    ContinuationTask<std::optional<ValueId>> lower_atomic_call_async(const Expr& expression);

    std::optional<ValueId> lower_atomic_call(const Expr& expression);

    static const Expr& without_parentheses(const Expr& expression);

    static bool memory_designator(const Expr& expression);

    const hir::Function* named_function(const Expr& argument) const;

    const RegisterEntry* instruction_register(const Expr& argument) const;

    bool machine_operand_matches(const InstructionOperandEntry& field,
                                 const Expr& argument, unsigned& materialized);

    std::vector<std::optional<std::int64_t>> machine_immediates(const Expr& call);

    const InstructionEntry* select_machine_form(const Expr& call);

    std::optional<ValueId> lower_instruction_operation(
        InstructionOperation operation, hir::TypeId result_type,
        const std::vector<ValueId>& operands, SourceLocation location);

    bool check_label_transfer(const hir::Label& label, SourceLocation location);

    std::optional<ValueId> jump_target(const Expr& target);

    bool reads_zero(const Expr& argument) const;

    static bool undefines_memory(const InstructionEntry& form, const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_machine_instruction_async(
        const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_machine_branch_async(
        const Expr& expression, const InstructionEntry& form);

    ContinuationTask<std::optional<ValueId>> lower_bit_intrinsic_async(
        const Expr& expression, BitIntrinsic operation);

    ContinuationTask<std::optional<ValueId>> lower_call_async(const Expr& expression);

    std::optional<ValueId> lower_call(const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_indirect_call_async(const Expr& expression);

    std::optional<ValueId> lower_indirect_call(const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_resolved_call_async(
        const Expr& expression, hir::FunctionSignature signature,
        const hir::Function* callee, std::optional<ValueId> target = {},
        std::optional<hir::TypeId> indirect_signature = {});

    std::optional<ValueId> lower_resolved_call(
        const Expr& expression, hir::FunctionSignature signature,
        const hir::Function* callee, std::optional<ValueId> target = {},
        std::optional<hir::TypeId> indirect_signature = {});

    std::optional<ValueId> lower_patch(const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_logical_async(const Expr& expression);

    std::optional<ValueId> lower_logical(const Expr& expression);

    ContinuationTask<std::optional<ValueId>> lower_conditional_async(const Expr& expression);

    std::optional<ValueId> lower_conditional(const Expr& expression);

    void mark_path(BlockId block, const Statement& statement);

    void lower_statement(const Statement& statement);

    const Statement* entered_dynamic_array(const Statement& switch_statement,
                                           const Statement& label) const;

    void lower_switch(const Statement& statement);

    void lower_while(const Statement& statement);

    void lower_do_while(const Statement& statement);

    void lower_for(const Statement& statement);

    void lower_if(const Statement& statement);

    hir::Module& hir_;
    const Subtarget& subtarget_;
    const TargetInfo& target_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const hir::AbiEndpoints& abi_endpoints_;
    // Whether -fbounds-trap and -fobject-bounds-trap instrument the current function.
    bool bounds_checks_{};
    bool object_checks_{};
    // The subscript operand of `&`, which may form the one-past address.
    const Expr* one_past_subscript_{};
    // The expression of an expression statement, whose value no one reads.
    const Expr* discarded_expression_{};
    // Element counts of variable-length arrays, by allocation value.
    std::unordered_map<std::uint32_t, ValueId> dynamic_counts_;
    ManagedModule result_;
    ManagedFunction current_;
    std::optional<BlockId> current_block_;
    std::optional<EffectId> current_effect_;
    NameMap<ValueId> parameter_values_;
    // Parameter cells and the transport pointers their normal returns copy
    // them through.
    std::vector<std::pair<LocalBinding, ValueId>> copy_outs_;
    // The call of the `[[musttail]]` return being lowered.
    const Expr* musttail_call_{};
    NameSet address_taken_names_;
    NameSet modified_names_;
    NameSet local_names_;
    std::unordered_map<std::uint32_t, BlockId> label_blocks_;
    std::unordered_map<std::uint32_t, ControlPoint> label_control_points_;
    // First VLA released by an edge that stays inside its block.
    std::unordered_map<const Statement*, std::optional<ValueId>> dynamic_marks_;
    std::unordered_map<const Statement*, ControlPoint> statement_control_points_;
    // Statements that a goto or case label jumps past into their scopes
    // (Clang's VarBypassDetector); the statements visited during collection,
    // the nodes of the switches open, and each goto's label, none for a
    // computed goto, with its source statement.
    std::unordered_set<const Statement*> bypassed_statements_;
    std::vector<ScopeNode> scope_nodes_;
    std::vector<std::size_t> switches_;
    std::vector<std::pair<std::optional<hir::LabelId>, const Statement*>> gotos_;
    // While a bypassed statement lowers, the innermost scope whose new
    // objects keep their own storage.
    std::optional<std::size_t> bypass_scope_;
    std::unordered_map<const Statement*, BlockId> case_blocks_;
    std::vector<PathHint> path_hints_;
    std::vector<Scope> scopes_;
    std::unordered_map<const Expr*, std::optional<hir::TypeId>> inferred_types_;
    std::vector<LoopContext> loops_;
    std::set<std::pair<std::uint32_t, std::uint64_t>> patch_sinks_;
    std::set<std::pair<std::uint32_t, std::uint64_t>> current_patch_sinks_;
    std::unordered_map<TokenIdentity, ValueId, TokenIdentityHash> current_patch_origins_;
    std::uint32_t next_patch_id_{};
    bool speculative_{};
    bool has_dynamic_arrays_{};
    // The frame record of each variadic binding of a record_address state.
    std::vector<std::optional<SlotId>> variadic_records_;
    std::vector<SlotId> variadic_copies_;
    std::vector<std::optional<VariadicRange>> variadic_ranges_;
    // A naked body: hard-bound registers only, raw exits, no frame.
    bool naked_{};
    // The register of each parameter of a naked body and then its result.
    std::vector<std::optional<std::string>> naked_endpoints_;
    bool failed_{};
};

} // namespace cross::mir
