// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/floating_forms.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

namespace cross::x86_64 {

class SimdSelection {
    using Reg = machine::Register;
    using Mode = machine::IntegerMode;
    using Operand = machine::Operand;
    using Op = Opcode;

public:
    SimdSelection(const ExpansionRegisters& temps, const machine::Function& function, const Subtarget& subtarget,
                  const CompilerOptions& options,
                  const std::vector<std::optional<machine::StackSlotId>>& homes,
                  const machine::Instruction& value, std::vector<machine::Instruction>& code,
                  unsigned* next_local_label = nullptr,
                  const RegisterView* comparison_mask = nullptr, bool constrained = false)
        : temps_(temps), function_(function), subtarget_(subtarget), options_(options), homes_(homes),
          value_(value), code_(code), next_local_label_(next_local_label),
          comparison_mask_(comparison_mask), constrained_(constrained) {}

    bool run(Diagnostics& diagnostics);

    void select_x87_environment(std::size_t start,
                                std::optional<machine::StackSlotId> control,
                                std::optional<machine::StackSlotId> underflow);

    bool storage_access(SymbolAddress kind, const machine::SymbolOperand* symbol,
                        bool large_pic, unsigned& next_anchor, Diagnostics& diagnostics);

    void vector_literal();

    void zero_test();

    void layout_dispatch(const machine::JumpTable& table, std::uint32_t table_index);

    bool residual_scalar(bool zero_extended, bool literal_pool, Diagnostics& diagnostics);

    void wrapped_dword_offset(Reg input, const machine::Instruction& add);

    bool integer_arithmetic(bool dword_sum);

    void patch_cell(bool first, Diagnostics& diagnostics);

    void fused_address_add(const machine::Instruction& final);

    Op predicate(std::optional<machine::Instruction> advance);

private:
    Operand physical(const Operand& operand) const;

    bool floating(Reg reg) const;

    static Op float_move(unsigned bits);

    void float_zero(Reg dest, unsigned bits);

    void load_integer_pair(Reg source, Reg low, Reg high);

    void store_integer_pair(Reg target, Reg low, Reg high);

    void scalar_copy(bool literal_pool);

    static Op extension(unsigned from, unsigned to, bool sign);

    void scalar_cast(bool zero_extended);

    void float_conversion();

    bool literal_masks() const;

    static Operand sign_mask(unsigned bits, bool inverted = false);

    void masked(Op sse, Op vex, Reg input, const Operand& mask, Reg dest);

    void float_negate();

    struct Address {
        Reg base;
        std::optional<Reg> index;
        machine::ImmediateOperand scale;
        machine::ImmediateOperand displacement;
    };

    Address folded_address(std::size_t first);

    void float_arithmetic(bool literal_pool);

public:
    static Op compare_form(unsigned bits, bool test);

private:
    void set_condition(machine::TargetOpcodeId condition, Reg dest);

    bool scalar_condition();

    void float_comparison();

    void scalar_mask();

    void scalar_frame_access(bool load);

    void scalar_access(Diagnostics& diagnostics);

    Operand boundary_address(std::size_t i, Reg scratch, std::optional<Reg> avoid = {});

    void byte_slice(Op op, const RegisterView& view, std::initializer_list<Operand> from,
                    Operand to);

    void extend_abi_register(const RegisterView& view, unsigned bits, AbiExtensionKind extension);

    void abi_piece(Operand address, const RegisterView& endpoint, unsigned bits, bool read,
                   std::optional<Reg> scratch = {});

    void scalar_stack_transfer(bool load, machine::AbiStackArea area);

    void abi_access(Diagnostics& diagnostics);

    Operand offset_address(Operand address, unsigned bytes, unsigned bits) const;

    void copy_storage(Operand from, Operand to, unsigned bytes);

    void aggregate_access();

    void indexed_access(Diagnostics& diagnostics);

    void local_address();

    void relocation(Op op, machine::SymbolOperand symbol, AddressRelocation kind,
                    Reg dest, std::optional<Reg> base = {}, unsigned anchor = 0);

    void segment_access(Op op, ThreadSegment segment, unsigned offset, Reg dest);

    void symbol_address(machine::SymbolOperand symbol, SymbolAddress kind, Reg dest,
                        bool large_pic, unsigned& next_anchor);

    void indexed_symbol_load(Reg dest, Reg index, unsigned scale);

    void global_access(const Operand& address);

    void bind_result(std::size_t start, bool preserve_capture = false);

public:
    static Op locked_update(machine::TargetOpcodeId op, unsigned bits);

    static Op step_form(unsigned bits, bool increment);

    static Op alu_form(Op opcode, unsigned bits);

private:
    void lea(Reg base, Reg index, std::uint64_t scale, std::int64_t disp, Reg dest);

    void scalar_carry();

    void crc_byte();

    void carry_preserving_add();

    void integer_immediate(Op base, Op opcode, bool dword_sum);

    void integer_memory(Op base, Op opcode);

    static Mode mode(unsigned bits) { return {static_cast<std::uint16_t>(bits)}; }
    static Reg view(Reg reg, unsigned bits) { return {reg.kind, reg.id, mode(bits)}; }
    Reg xmm(unsigned index, unsigned bits = 128) const { return temps_(vector_scratch(index, mode(bits))); }
    static Operand r(Reg reg) { return register_operand(reg); }
    static Operand imm(std::uint64_t value, bool is_signed = false);
    Reg gpr(std::string_view name, unsigned bits) const { return temps_(fixed_gpr(name, mode(bits))); }
    static Reg flags() { return Reg::physical_register(flags_storage, machine::i64); }
    bool avx() const { return subtarget_.has_feature(Feature::Avx); }

    std::optional<Reg> color(Reg value) const;
    std::optional<Reg> resident(Reg value, unsigned bits) const;
    machine::StackSlotOperand slot(Reg value, unsigned bits, unsigned offset = 0) const;
    machine::StackSlotOperand lane_slot(Reg value, unsigned bits, unsigned lane) const;

    machine::Instruction& step(Op opcode);

    machine::Instruction& form(Op opcode, std::initializer_list<Operand> inputs,
                               std::optional<Operand> output = {}, bool tied = false);

    void move(Op opcode, Reg from, Reg to);
    void zero(Op op, Reg reg, bool vex);
    void zero_word(Reg reg);
    void all_ones(Reg reg, bool vex);
    void vector_zero(Reg reg);
    void vector_move(Operand from, Operand to);
    Reg load_vector(Reg value, unsigned scratch, unsigned chunk = 0, unsigned bits = 128);
    void store_vector(Reg value, Reg from, unsigned chunk = 0);
    void copy_vector(Reg from, Reg to);

    static Op integer_move(unsigned bits);
    void load_integer(Reg value, Reg reg);
    void store_integer(Reg value, Reg reg);
    void load_float(Reg value, Reg reg);
    void store_float(Reg value, Reg reg);
    void load_integer_lane(Reg value, unsigned bits, unsigned lane, Reg reg, bool signed_value);

    static Op by_lane(unsigned bits, Op b, Op w, Op d, Op q);
    void shift_sign_bit(Reg bias, unsigned bits);
    void sign_bias(Reg bias, unsigned bits, bool vex);
    void mask_to_vector(Reg mask, unsigned bits);

    void compare_lanes(const VectorShape& shape);

    Op compare(const VectorShape& shape, bool branch = false);

    void shuffle();
    void sign_mask(const VectorShape& shape);

    static Op broadcast_opcode(const VectorShape& shape);

    void splat(const VectorShape& shape);

    const machine::ImmediateOperand* lane_index() const;
    void record_float_piece();

    void extract(const VectorShape& shape);

    void insert(const VectorShape& shape);

    void scalar_add(Reg term, Reg acc, unsigned bits);
    void ordered_reduce(const VectorShape& shape, Reg vector, Reg source, Reg acc,
                        unsigned staging, bool seeded);

    static Op packed_extremum(unsigned kind, unsigned bits, bool three);

    void word_extremum(bool maximum, Reg left, Reg right, Reg dest, Reg excess);

    void integer_reduce(const VectorShape& shape, Reg source, Reg target, bool seeded);

    void reduce(const VectorShape& shape);

    void packed_byte_shift();

    bool integer_lane_fallback(const VectorShape& shape) const;

    void integer_lanes(const VectorShape& shape);

    void packed_operation(Op legacy, Op vex, Reg left, Reg right, Reg output, bool three);

    void qword_multiply(const VectorShape& shape);

    void byte_multiply();

    void word_binary();

    void widening_word_product();

    void dword_multiply_sse2();

    void partial_sum();

    void packed_pair(const VectorShape& shape);

    void vector_extremum(const VectorShape& shape);

    void select_vector(const VectorShape& shape);

    void unary_vector(const VectorShape& shape);

    bool vector_memory();

    void integer_lane_to_float(bool unsigned_qword, unsigned bits, Reg reg, Reg dest);

    void float_lane_to_integer(bool unsigned_qword, unsigned bits, Reg source, Reg result);

    void cast_vector(const VectorShape& to);

    // These labels belong to a late split sequence. Its operations and flag
    // edges are fixed after allocation and stay in their selected order.
    unsigned new_label() { return (*next_local_label_)++; }
    void place_label(unsigned label);
    void branch(Op condition, unsigned label);
    void jump(unsigned label) { branch(Op::None, label); }

    void select_floating_constant();

    void scalar_constant();

    void bit_operation(Diagnostics& diagnostics);

    void integer128_to_float();

    void scalar_float_intrinsic();

    void atomic_bits(Reg value, Reg work, bool load);

    void atomic_update(mir::BinaryOperation op, Reg old, Reg rhs, Reg next,
                       bool floating, Diagnostics& diagnostics);

    void atomic_pair();

    void atomic(Diagnostics& diagnostics);

    void wide_form(Op opcode, std::initializer_list<Operand> sources,
                   std::optional<Operand> destination = {}, bool destructive = false);

    void load_halves(Reg value, Reg low, Reg high, bool defined = true);
    void store_halves(Reg value, Reg low, Reg high);
    Reg st(unsigned position) const;

    void x87_push(Op opcode, machine::StackSlotOperand cell, unsigned depth);

    void x87_pop(Op opcode, unsigned depth);

    void x87_store(Op opcode, machine::StackSlotOperand cell);

    void flush_x87_result(machine::StackSlotId underflow);

    void integer_to_extended(Reg source, Reg target, bool signed_value);

    bool wide_control();

    void wide_compare();

    void wide_immediate_shift(Reg source, Reg target);

    void shift_words(bool left, bool arithmetic);

    void wide_shift(machine::Register left,
                    machine::Register right,
                    machine::Register target);

    void negate_when_negative(Reg low, Reg high, Operand sign,
                              std::optional<Operand> other = std::nullopt);

    void wide_divide(machine::Register left, machine::Register right);

    void stage_ieee_integer(machine::Register source, machine::Register target);

    void stage_extended_integer(machine::Register source, machine::Register target);

    void extended_to_integer();

    void finish_staged_integer(machine::Register source);

    static bool wide_integer_form(const machine::Instruction& inst);

    void wide_integer();

    static bool x87_form(const machine::Instruction& inst);

    void x87();

    void append_address(machine::Instruction& access, Reg base, std::optional<Reg> index,
                        std::uint64_t scale, machine::ImmediateOperand displacement);

    void lane_access(const VectorShape& shape);

    const ExpansionRegisters& temps_;
    const machine::Function& function_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    const std::vector<std::optional<machine::StackSlotId>>& homes_;
    const machine::Instruction& value_;
    std::vector<machine::Instruction>& code_;
    unsigned* next_local_label_;
    const RegisterView* comparison_mask_;
    bool constrained_;
};

} // namespace cross::x86_64
