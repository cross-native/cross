// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/control_flow.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/jump_tables.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/tail_calls.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// Local fixed-operand transport need not bias colors toward ABI endpoints.
machine::Instruction MachineLowerer::integer_copy(const machine::Instruction& near,
                                          machine::Register to, machine::Register from,
                                          bool prefer_endpoint) {
    auto result = boundary_copy(to, from, near, false);
    result.take_debug_place(near);
    if (!prefer_endpoint) {
        result.kind = machine::InstructionKind::Target;
        result.opcode = Opcode::ScalarMove;
    }
    result.operands = {register_operand(from)};
    return result;
}

void MachineLowerer::select_fixed_scalar_operands() {
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    const auto require = [&](const auto& op, std::string_view name, std::string_view instruction) {
        if (register_reserved(subtarget_.target(), options_, *abi_model(current_.abi), name))
            diagnostics_.error(op.location, "reserved register '" + std::string(name) +
                "' is required by x86-64 instruction '" + std::string(instruction) + "'");
    };
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> selected;
        selected.reserve(block.instructions.size());
        for (auto& operation : block.instructions) {
            const auto pair_op = operation.opcode;
            if (pair_op == Opcode::PairUdiv || pair_op == Opcode::PairUrem || pair_op == Opcode::PairUdivrem) {
                const auto results = operation.defs;
                const auto left_sign = operation.uses[1];
                const auto right_sign = operation.uses[3];
                const bool adjust_left = std::get<machine::ImmediateOperand>(operation.operands[4]).value != 0;
                const bool adjust_right = std::get<machine::ImmediateOperand>(operation.operands[5]).value != 0;
                const auto correct = [&](machine::Register low, machine::Register high, machine::Register sign,
                                         std::optional<machine::Register> other = std::nullopt) {
                    auto fix = target_instruction(Opcode::PairDivSign, operation.location);
                    fix.inline_site = operation.inline_site;
                    fix.take_debug_place(operation);
                    fix.defs = {low, high};
                    fix.uses = {low, high, sign};
                    fix.ties = {{0, 0}, {1, 1}};
                    fix.clobbers = {flags};
                    if (other) {
                        const auto work = fixed_gpr("rcx", machine::i64);
                        selected.push_back(integer_copy(operation, work, sign, true));
                        fix.uses.back() = work;
                        fix.uses.push_back(*other);
                        fix.clobbers.push_back(work);
                    }
                    selected.push_back(std::move(fix));
                };
                std::optional<machine::Register> quotient_sign;
                // RDI and RSI are the ordinary volatile colors outside the
                // digit divider's fixed registers. When both are preserved,
                // carrying two input words through it costs a second save.
                if (pair_op == Opcode::PairUdiv && adjust_left && adjust_right &&
                    !boundary_may_clobber(hir_, dynamic_plans_, current_.source, *find_register_view("rdi")) &&
                    !boundary_may_clobber(hir_, dynamic_plans_, current_.source, *find_register_view("rsi"))) {
                    quotient_sign = integer_temporary(machine::i64, operation.location);
                    auto combine = target_instruction(Opcode::Xor, operation.location);
                    combine.inline_site = operation.inline_site;
                    combine.take_debug_place(operation);
                    combine.uses = {left_sign, right_sign};
                    combine.defs = {*quotient_sign};
                    combine.operands = {register_operand(left_sign), register_operand(right_sign)};
                    selected.push_back(std::move(combine));
                }
                // A three-input digit divide needs neither the divisor's
                // high word in R11 nor the restoring loop for that case.
                if (std::get<machine::ImmediateOperand>(operation.operands[6]).value)
                    operation.uses.pop_back();
                const std::array inputs{"r8", "r9", "r10", "r11"};
                for (unsigned i = 0; i < operation.uses.size(); ++i) {
                    const auto fixed = temps_(fixed_gpr(inputs[i], machine::i64));
                    selected.push_back(integer_copy(operation, fixed, operation.uses[i], true));
                    operation.uses[i] = fixed;
                }
                if (adjust_left) correct(operation.uses[0], operation.uses[1], operation.uses[1]);
                if (adjust_right) correct(operation.uses[2], operation.uses[3], operation.uses[3]);
                operation.operands.clear();
                operation.defs.clear();
                operation.clobbers = {flags, fixed_gpr("rcx", machine::i64)};
                const std::array outputs{"r8", "r9", "rax", "rdx"};
                for (unsigned i = 0; i < outputs.size(); ++i) {
                    const auto fixed = temps_(fixed_gpr(outputs[i], machine::i64));
                    const bool used = i < 2 ? pair_op != Opcode::PairUrem : pair_op != Opcode::PairUdiv;
                    (used ? operation.defs : operation.clobbers).push_back(fixed);
                }
                selected.push_back(operation);
                if (quotient_sign)
                    correct(operation.defs[0], operation.defs[1], *quotient_sign);
                else if (pair_op != Opcode::PairUrem && (adjust_left || adjust_right))
                    correct(operation.defs[0], operation.defs[1], adjust_left ? left_sign : right_sign,
                            adjust_left && adjust_right ? std::optional{right_sign} : std::nullopt);
                if (pair_op != Opcode::PairUdiv && adjust_left)
                    correct(operation.defs[results.size() - 2], operation.defs.back(), left_sign);
                for (unsigned i = 0; i < results.size(); ++i)
                    selected.push_back(integer_copy(operation, results[i], operation.defs[i], true));
                continue;
            }
            const bool pair_shift = pair_op == Opcode::PairShl || pair_op == Opcode::PairShrS ||
                                    pair_op == Opcode::PairShrU;
            const bool borrow = pair_op == Opcode::PairSubBorrow;
            if (pair_shift || pair_op == Opcode::PairNeg || pair_op == Opcode::PairAdd ||
                pair_op == Opcode::PairSub || borrow) {
                const auto results = operation.defs;
                const std::array inputs{borrow ? "rcx" : "rax", "rdx", borrow ? "rax" : "rcx", "r11"};
                // ADD/ADC and SUB/SBB each accept a register, a stack
                // slot or a signed immediate as their second operand.
                std::size_t use = 0;
                for (std::size_t i = 0; i < operation.operands.size(); ++i) {
                    auto* reg = std::get_if<machine::RegisterOperand>(&operation.operands[i]);
                    if (!reg) continue;
                    const auto from = operation.uses[use];
                    if (i < 2 || pair_shift || rematerialized_immediate(current_, from)) {
                        const auto fixed = temps_(fixed_gpr(inputs[i], from.mode));
                        selected.push_back(integer_copy(operation, fixed, from, true));
                        reg->value = operation.uses[use] = fixed;
                    }
                    ++use;
                }
                if (pair_shift) operation.operands.clear();
                operation.defs = {operation.uses[0], operation.uses[1]};
                operation.ties = {{0, 0}, {1, 1}};
                operation.clobbers = {flags};
                selected.push_back(operation);
                for (unsigned i = 0; i < 2; ++i)
                    selected.push_back(integer_copy(operation, results[i], operation.defs[i], true));
                continue;
            }
            if (operation.opcode == Opcode::MemoryCopy ||
                operation.opcode == Opcode::MemoryFill) {
                const bool copy = operation.opcode == Opcode::MemoryCopy;
                // REP has implicit address operands. With either withheld,
                // select a counted loop with explicit addresses instead.
                const auto& abi = *abi_model(current_.abi);
                const bool repeat = !register_reserved(subtarget_.target(), options_, abi, "rdi") &&
                    (!copy || !register_reserved(subtarget_.target(), options_, abi, "rsi"));
                const auto destination = fixed_gpr(repeat ? "rdi" : "rdx", machine::i64);
                const auto source = copy ? temps_(fixed_gpr(repeat ? "rsi" : "r10", machine::i64))
                                         : fixed_gpr("rax", machine::i8);
                const auto count = fixed_gpr("rcx", machine::i64);
                selected.push_back(integer_copy(operation, destination, operation.uses[0]));
                selected.push_back(integer_copy(operation, source, operation.uses[1]));
                selected.push_back(integer_copy(operation, count, operation.uses[2]));
                operation.uses = {destination, source, count};
                if (repeat) {
                    auto direction = target_instruction(Opcode::DirectionClear, operation.location);
                    direction.inline_site = operation.inline_site;
                    direction.take_debug_place(operation);
                    direction.clobbers = {flags};
                    selected.push_back(std::move(direction));
                    operation.opcode = copy ? Opcode::StringCopy : Opcode::StringFill;
                    operation.uses.push_back(flags);
                } else {
                    operation.clobbers = {flags};
                    if (copy) append_fixed_clobber(operation, "rax", machine::i64);
                }
                operation.defs = {destination, count};
                operation.ties = {{0, 0}, {1, 2}};
                if (copy) {
                    operation.defs.push_back(source);
                    operation.ties.push_back({2, 1});
                }
                operation.operands = {register_operand(destination),
                                      register_operand(source), register_operand(count)};
                selected.push_back(std::move(operation));
                continue;
            }
            if (!hir_.function(current_.source).naked && !variable_shift(operation.opcode).empty() &&
                operation.uses.front().mode.bits <= 64) {
                const auto mode = operation.uses.front().mode;
                const auto opcode = operation.opcode;
                if (mode.bits >= 32 && selects_bmi2_shifts(subtarget_) &&
                    opcode != Opcode::Rotl && opcode != Opcode::Rotr) {
                    operation.opcode = opcode == Opcode::Shl ? Opcode::Shlx
                        : opcode == Opcode::ShrS ? Opcode::Sarx : Opcode::Shrx;
                } else {
                    require(operation, "rcx", variable_shift(opcode));
                    const auto count = operation.uses[1];
                    selected.push_back(integer_copy(
                        operation, fixed_gpr("rcx", count.mode), count,
                        opcode == Opcode::Rotl || opcode == Opcode::Rotr));
                    const auto cl = fixed_gpr("rcx", machine::i8);
                    operation.uses[1] = cl;
                    operation.operands[1] = register_operand(cl);
                    operation.clobbers = {flags};
                    operation.ties = {{0, 0}};
                }
                selected.push_back(std::move(operation));
                continue;
            }
            if (!division_or_high_product(operation.opcode) ||
                operation.uses.front().mode.bits > 64) {
                selected.push_back(std::move(operation));
                continue;
            }
            const auto dividend = operation.uses[0];
            const auto divisor = operation.uses[1];
            const auto mode = dividend.mode;
            if (mode.bits != 32 && mode.bits != 64) {
                diagnostics_.error(operation.location,
                    "fixed x86 integer arithmetic requires 32-bit or 64-bit operands");
                selected.push_back(std::move(operation));
                continue;
            }
            const auto low = fixed_gpr("rax", mode);
            const auto high = fixed_gpr("rdx", mode);
            const auto copy = [&](machine::Register to, machine::Register from,
                                  bool prefer_endpoint = false) {
                selected.push_back(integer_copy(operation, to, from, prefer_endpoint));
            };
            const auto prepare = [&](Opcode opcode) {
                auto result = target_instruction(opcode, operation.location);
                result.inline_site = operation.inline_site;
                result.take_debug_place(operation);
                return result;
            };
            const bool widening = operation.opcode == Opcode::WideningMultiply ||
                                  operation.opcode == Opcode::WideningMultiplySigned;
            const bool product = widening || operation.opcode == Opcode::Mulhs ||
                                 operation.opcode == Opcode::Mulhu;
            const bool signed_form = operation.opcode == Opcode::Sdiv ||
                                     operation.opcode == Opcode::Srem ||
                                     operation.opcode == Opcode::Sdivrem ||
                                     operation.opcode == Opcode::Mulhs ||
                                     operation.opcode == Opcode::WideningMultiplySigned;
            const auto instruction = product ? (signed_form ? "imul" : "mul") : (signed_form ? "idiv" : "div");
            require(operation, "rax", instruction);
            require(operation, "rdx", instruction);
            copy(low, dividend, widening);
            if (!product) {
                auto extend = prepare(signed_form ? Opcode::DividendSign : Opcode::DividendZero);
                extend.defs = {high};
                if (signed_form) extend.uses = {low};
                else extend.clobbers = {flags};
                selected.push_back(std::move(extend));
            }
            auto execute = prepare(product
                ? (signed_form ? Opcode::ProductSigned : Opcode::Product)
                : (signed_form ? Opcode::DivideSigned : Opcode::Divide));
            execute.defs = {low, high};
            execute.uses = {divisor, low};
            execute.ties = {{0, 1}};
            if (!product) {
                execute.uses.push_back(high);
                execute.ties.push_back({1, 2});
            }
            execute.operands = {register_operand(divisor)};
            execute.clobbers = {flags};
            execute.may_trap = operation.may_trap;
            execute.has_side_effects = operation.has_side_effects;
            selected.push_back(std::move(execute));
            if (widening && operation.defs.size() == 1) {
                auto address = value_home(operation.defs.front());
                auto store_low = boundary_access(operation, address, low, 64, false);
                store_low.take_debug_place(operation);
                selected.push_back(std::move(store_low));
                address.offset += 8;
                auto store_high = boundary_access(operation, address, high, 64, false);
                store_high.take_debug_place(operation);
                store_high.defs = operation.defs;
                selected.push_back(std::move(store_high));
            } else if (operation.defs.size() == 2) {
                copy(operation.defs[0], low, true);
                copy(operation.defs[1], high, true);
            } else {
                const bool quotient = operation.opcode == Opcode::Sdiv ||
                                      operation.opcode == Opcode::Udiv;
                copy(operation.defs.front(), quotient ? low : high);
            }
        }
        block.instructions = std::move(selected);
    }
}

void MachineLowerer::resolve_fixed_scalar_memory() {
    std::vector<std::optional<machine::StackSlotId>> homes(current_.virtual_registers.size());
    for (const auto& slot : current_.stack_slots) {
        if (slot.spill_for) homes[slot.spill_for->value] = slot.id;
    }
    const auto storage = [&](machine::Register reg) {
        if (reg.kind == machine::RegisterKind::Physical)
            return std::optional(machine::PhysicalRegisterId{reg.id});
        return current_.virtual_register_assignments[reg.id];
    };
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& instruction : block.instructions) {
            const bool bmi2 = !three_operand_shift(instruction.opcode).empty();
            const bool legacy_shift = !variable_shift(instruction.opcode).empty() &&
                !instruction.ties.empty();
            if (bmi2 || legacy_shift) {
                const auto target = instruction.defs.front();
                const auto color = storage(target);
                const auto destination = color
                    ? machine::Register::physical_register(*color, target.mode)
                    : fixed_gpr("rax", target.mode);
                if (bmi2) {
                    const auto count = instruction.uses[1];
                    if (!storage(count)) {
                        const auto scratch = fixed_gpr("rcx", count.mode);
                        code.push_back(integer_copy(instruction, scratch, count));
                        instruction.uses[1] = scratch;
                        instruction.operands[1] = register_operand(scratch);
                    }
                } else {
                    const auto input = instruction.uses.front();
                    if (storage(input) != machine::PhysicalRegisterId{destination.id})
                        code.push_back(integer_copy(instruction, destination, input));
                    instruction.operands.front() = register_operand(destination);
                    instruction.uses.front() = destination;
                }
                if (bmi2 && !storage(instruction.uses.front())) {
                    const auto source = instruction.uses.front();
                    instruction.operands.front() = stack_operand(*homes[source.id], source.mode);
                    instruction.uses.erase(instruction.uses.begin());
                    instruction.may_load = true;
                }
                if (!color) {
                    instruction.defs.front() = destination;
                    auto spill = integer_copy(instruction, target, destination);
                    code.push_back(std::move(instruction));
                    code.push_back(std::move(spill));
                    continue;
                }
            }
            const auto opcode = instruction.opcode;
            if (opcode == Opcode::Divide || opcode == Opcode::DivideSigned ||
                opcode == Opcode::Product || opcode == Opcode::ProductSigned) {
                const auto source = instruction.uses.front();
                if (!storage(source)) {
                    instruction.operands.front() = stack_operand(*homes[source.id], source.mode);
                    instruction.uses.erase(instruction.uses.begin());
                    for (auto& tie : instruction.ties) --tie.use;
                    instruction.may_load = true;
                }
            }
            code.push_back(std::move(instruction));
        }
        block.instructions = std::move(code);
    }
}

// Whether allocation gives this function's values registers.
bool MachineLowerer::allocates_registers() const {
    return options_.register_allocation &&
           std::none_of(current_.stack_slots.begin(),
                        current_.stack_slots.end(),
                        [](const machine::StackSlot& slot) {
                            return slot.hard_register.has_value();
                        });
}

void MachineLowerer::select_allocation_operands(machine::Instruction& instruction, bool share_dwords,
                                const native::LiveSet& overwritten) {
    if (instruction.defs.empty() || instruction.uses.empty()) return;
    using Kind = machine::AllocationOperand::Kind;
    using RegisterKind = machine::RegisterKind;
    using Class = machine::VirtualRegisterClass;
    const auto target = instruction.defs.front();
    const auto input = instruction.uses.front();
    const auto count = static_cast<std::uint16_t>(instruction.uses.size());
    const auto class_of = [&](machine::Register reg) { return current_.virtual_register_classes[reg.id]; };
    const auto same_class = [&](machine::Register source) {
        return target.kind == RegisterKind::Virtual && source.kind == RegisterKind::Virtual &&
               class_of(target) == class_of(source);
    };
    const auto add = [&](Kind kind, std::uint16_t use, std::optional<std::uint16_t> when_dead = {}) {
        instruction.allocation_operands.push_back({{0, use}, kind, when_dead});
    };
    const auto prefer = [&](std::uint16_t use) {
        if (same_class(instruction.uses[use])) add(Kind::Prefer, use);
    };
    const auto late = [&](std::uint16_t use) { add(Kind::ReadAfterWrite, use); };
    const auto op = instruction.opcode;
    if (op == Opcode::ScalarMove) {
        add(Kind::StorageCopy, 0);
        return;
    }
    const auto base = binary_base_opcode(op);
    const bool commute = base == Opcode::Add || base == Opcode::Mul ||
                         base == Opcode::And || base == Opcode::Or || base == Opcode::Xor;
    if (op == Opcode::ShldImm || op == Opcode::ShrdImm) {
        prefer(0);
        late(1);
    }
    if (instruction.defs.size() == 1) {
        // A dword write and a narrow load clear the upper bits.
        // Conversely a dword comparison only needs the low view.
        if (share_dwords && count == 1 &&
            ((op == Opcode::Zext && ((input.mode.bits == 32 && target.mode.bits == 64) ||
                                     (input.mode.bits < 32 && target.mode.bits == 32))) ||
             (op == Opcode::Trunc && input.mode.bits == 64 && target.mode.bits == 32)) &&
            same_class(input) &&
            class_of(target) == Class::Integer &&
            !overwritten.contains(input.id) && !overwritten.contains(target.id))
            add(Kind::PreserveLowBits, 0);
        // A low scalar view does not destroy the other lanes. A
        // high-lane shuffle or scalar conversion must write elsewhere.
        if (op == Opcode::FrecordLane && !std::get<machine::ImmediateOperand>(instruction.operands.back()).value)
            add(Kind::PreserveLowBits, 0);
        if (op == Opcode::Vsplat && count == 1 && input.mode.bits <= 64 && target.mode.bits >= 128 &&
            target.kind == RegisterKind::Virtual && input.kind == RegisterKind::Virtual &&
            class_of(target) == Class::Vector && class_of(input) == Class::Floating)
            add(Kind::PreserveLowBits, 0);

        // Folded arithmetic can load memory into the result first when
        // it commutes. Prefer the in-place update if its accumulator dies.
        if (has_property(op, OpcodeProperty::Memory)) {
            for (std::uint16_t i = 1; i < count; ++i) {
                const auto address = instruction.uses[i];
                if (!same_class(address)) continue;
                if (!commute) late(i);
                else if (address != input) add(Kind::ReadAfterWrite, i, 0);
            }
        }
        if (op == Opcode::Vcast && (target.mode.bits != input.mode.bits ||
            (instruction.operands.size() == 3 &&
             std::get<machine::ImmediateOperand>(instruction.operands[1]).value !=
                 vector_shape(instruction).element_bits))) {
            // Unpacking the low half reads it before overwriting the
            // destination. Lane-by-lane conversion still needs the rest.
            if (low_vector_view(instruction)) {
                add(Kind::PreserveLowBits, 0);
            } else if (packed_word_extension(instruction, current_, subtarget_, options_)) {
                add(Kind::Prefer, 0);
                if (count == 2) late(1);
            } else late(0);
        }
        if (op == Opcode::VreduceAddOrdered) {
            late(count - 1);
            if (count == 2) add(Kind::Prefer, 0);
        }
        if ((op == Opcode::VreduceAdd || op == Opcode::VreduceXor ||
             op == Opcode::VreduceAnd || op == Opcode::VreduceOr) && count == 2)
            late(0);
        if (op == Opcode::Vinsert) {
            prefer(0);
            for (std::uint16_t i = 1; i < count; ++i) late(i);
        }
        if (op == Opcode::Select) {
            if (instruction.condition_predicate == Opcode::SubBorrowImm) {
                // The decrement writes the result before CMOV reads the fallback.
                late(1);
            } else if (count >= 3) {
                prefer(count - 2);
                prefer(count - 1);
            }
        }
        const bool legacy_shift = !selects_bmi2_shifts(subtarget_) &&
            (base == Opcode::Shl || base == Opcode::ShrS || base == Opcode::ShrU);
        const bool legacy_float = !subtarget_.has_feature(Feature::Avx) &&
            (op == Opcode::Fsub || op == Opcode::Fdiv ||
             op == Opcode::Vsub || op == Opcode::Vsdiv || op == Opcode::VshuffleSingles || op == Opcode::VpermuteLanes ||
             op == Opcode::FselectMin || op == Opcode::FselectMax ||
             (op == Opcode::Vextremum && vector_shape(instruction).floating));
        if ((base == Opcode::Sub || legacy_shift || legacy_float) &&
            count >= 2 && same_class(instruction.uses[1]))
            late(1);
    }
    const bool rotate_anywhere = (op == Opcode::RotlImm || op == Opcode::RotrImm) &&
        options_.optimize_for == OptimizationGoal::Speed && overwritten_sources(instruction).empty();
    if (options_.cprop_registers && op == Opcode::Expect) {
        for (std::uint16_t i = 0; i < count; ++i) prefer(i);
    } else if (commute || base == Opcode::Sub || base == Opcode::Shl ||
               base == Opcode::ShrS || base == Opcode::ShrU ||
               ((base == Opcode::Rotl || base == Opcode::Rotr) && !rotate_anywhere) ||
               op == Opcode::Neg || op == Opcode::Not || op == Opcode::Bswap || op == Opcode::Sext ||
               op == Opcode::Zext || op == Opcode::Trunc || op == Opcode::Reinterpret ||
               op == Opcode::Fneg || op == Opcode::Fadd || op == Opcode::Fsub ||
               op == Opcode::Fmul || op == Opcode::Fdiv || op == Opcode::Vinsert ||
               op == Opcode::FselectMin || op == Opcode::FselectMax ||
               (op == Opcode::Vextremum && vector_shape(instruction).floating) ||
               op == Opcode::FrecordPack || op == Opcode::FrecordLane) {
        prefer(0);
        if (commute && count >= 2) prefer(1);
    }
}

void MachineLowerer::select_operand_homes() {
    if (!allocates_registers()) return;
    select_boundary_homes();
    const auto count = current_.virtual_registers.size();
    const auto& parameters = hir_.function(current_.source).parameters;
    const bool manual = manual_plans_.find(current_.source);
    // A dead table selector can become the dispatch offset. Its
    // zero extension (or the original dword) may still be live.
    native::LiveSet overwritten;
    std::vector<unsigned> reads(count);
    for (const auto& block : current_.blocks) {
        for (const auto& op : block.instructions)
            for (const auto reg : op.uses)
                if (reg.kind == machine::RegisterKind::Virtual) ++reads[reg.id];
        if (block.instructions.empty()) continue;
        const auto& jump = block.instructions.back();
        const auto table = native::jump_table_index(jump);
        if (!table || jump.uses.front().kind != machine::RegisterKind::Virtual) continue;
        const auto needs = dispatch_scratch(jump_table_form(subtarget_, options_), current_.jump_tables[*table],
                                            jump.uses.front().mode.bits, true);
        if (needs.copy && jump.clobbers.size() == needs.base) overwritten.insert(jump.uses.front().id);
    }
    for (auto& block : current_.blocks) {
        // A capture with no consumer needs neither a color nor a home.
        if (!manual) erase_if(block.instructions, [&](const machine::Instruction& op) {
            if (!op.source_parameter || op.defs.size() != 1 ||
                (op.kind != machine::InstructionKind::Copy && op.opcode != Opcode::IncomingLoad)) return false;
            const auto def = op.defs.front();
            return def.kind == machine::RegisterKind::Virtual && !reads[def.id] &&
                (current_.virtual_register_classes[def.id] == machine::VirtualRegisterClass::Vector ||
                 vector_parameter(op));
        });
        native::LiveSet dword_writes;
        for (auto& instruction : block.instructions) {
            if (instruction.kind == machine::InstructionKind::Call) dword_writes = {};
            const bool local_write = instruction.opcode == Opcode::Zext &&
                !instruction.uses.empty() &&
                instruction.uses.front().kind == machine::RegisterKind::Virtual &&
                dword_writes.contains(instruction.uses.front().id);
            const bool dword = instruction.uses.size() == 1 &&
                instruction.uses.front().mode.bits == 32;
            const auto& branch = block.instructions.back();
            const bool low_test = options_.optimize_for == OptimizationGoal::Speed &&
                instruction.opcode == Opcode::Trunc && !instruction.patch &&
                instruction.defs.size() == 1 && instruction.defs[0].kind == machine::RegisterKind::Virtual &&
                reads[instruction.defs[0].id] == 1 && &instruction + 1 == &branch &&
                branch.kind == machine::InstructionKind::ConditionalBranch &&
                std::ranges::find(branch.uses, instruction.defs[0]) != branch.uses.end();
            select_allocation_operands(instruction, options_.peephole2 &&
                (dword || local_write || low_test), overwritten);
            const bool narrow_load = options_.optimize_for == OptimizationGoal::Speed &&
                (instruction.opcode == Opcode::PointerLoad || instruction.opcode == Opcode::IndexedLoad) &&
                instruction.defs.size() == 1 && instruction.defs.front().mode.bits < 32;
            if (options_.peephole2 && narrow_load &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual)
                dword_writes.insert(instruction.defs.front().id);
            const auto require_home = [&](machine::Register reg) {
                if (reg.kind == machine::RegisterKind::Virtual)
                    instruction.required_homes.push_back({reg.id});
            };
            const auto any_operand = [&](const auto& predicate) {
                return std::ranges::any_of(instruction.uses, predicate) ||
                       std::ranges::any_of(instruction.defs, predicate);
            };
            const auto vector_register_operand = [&](const auto& reg) {
                return reg.kind == machine::RegisterKind::Virtual &&
                       reg.id < count &&
                       current_.virtual_register_classes[reg.id] ==
                           machine::VirtualRegisterClass::Vector;
            };
            const bool has_vector_register = any_operand(vector_register_operand);
            static constexpr std::array direct_vector_forms{
                Opcode::IncomingLoad, Opcode::IncomingStore, Opcode::OutgoingStore,
                Opcode::Vphi, Opcode::Vsplat, Opcode::VsplatConstant, Opcode::Vconstant,
                Opcode::VinsertIndexed, Opcode::VinsertPointer,
                Opcode::VbroadcastIndexed, Opcode::VbroadcastPointer, Opcode::VlaneStoreIndexed, Opcode::VlaneStorePointer,
                Opcode::VindexedLoad, Opcode::VindexedStore, Opcode::Vload, Opcode::Vstore, Opcode::VpointerLoad, Opcode::VpointerStore,
                Opcode::VmaskedStore,
                Opcode::VglobalLoad, Opcode::VglobalStore, Opcode::Vadd, Opcode::Vsub, Opcode::Vand, Opcode::Vor, Opcode::Vxor,
                Opcode::VmulDwordsSigned, Opcode::VmulDwordsUnsigned,
                Opcode::VmulWordsSigned, Opcode::VmulWordsUnsigned, Opcode::VwordLowProduct,
                Opcode::VwordSignedHigh, Opcode::VwordUnsignedHigh, Opcode::VwordZipLow, Opcode::VwordZipHigh,
                Opcode::VpackMask, Opcode::VwordHalf, Opcode::Vsplice, Opcode::VshuffleSingles, Opcode::VpermuteLanes, Opcode::VpackSignedToFloat,
                Opcode::Vbswap16, Opcode::Vbswap16Mask, Opcode::VsignMask,
                Opcode::Vselect, Opcode::VselectSign, Opcode::Vextremum, Opcode::VandNot,
                Opcode::VsumBytes, Opcode::Vsad, Opcode::VcountBytes, Opcode::VdotPairs,
                Opcode::VshuffleBytes, Opcode::Vaverage, Opcode::VsaturatingAdd, Opcode::VabsDiff, Opcode::Vfraction,
            };
            bool vector_register_safe = std::ranges::find(
                direct_vector_forms, decode_opcode(instruction.opcode)) != direct_vector_forms.end() ||
                (instruction.kind == machine::InstructionKind::Copy && !instruction.abi_copy_endpoints.empty());
            if (instruction.kind ==
                    machine::InstructionKind::ConditionalBranch &&
                (instruction.condition_predicate == Opcode::VtestNone ||
                 instruction.condition_predicate == Opcode::VcmpNone)) {
                vector_register_safe = true;
            }
            if (subtarget_.has_feature(Feature::Avx2) &&
                (instruction.opcode == Opcode::Vshl ||
                 instruction.opcode == Opcode::VshrS ||
                 instruction.opcode == Opcode::VshrU ||
                 (has_property(instruction.opcode,
                               OpcodeProperty::Comparison) &&
                  has_property(instruction.opcode,
                               OpcodeProperty::Vector)))) {
                vector_register_safe = true;
            }
            // A 128-bit comparison without AVX2 reads its operands where
            // they are and computes in XMM0 or XMM1.
            if (has_property(instruction.opcode,
                             OpcodeProperty::Comparison) &&
                has_property(instruction.opcode, OpcodeProperty::Vector) &&
                !instruction.uses.empty() &&
                instruction.uses.front().mode.bits == 128) {
                vector_register_safe = true;
            }
            if (has_property(instruction.opcode,
                             OpcodeProperty::Reduction)) {
                vector_register_safe = true;
            }
            const machine::ImmediateOperand* vector_shape = nullptr;
            for (auto operand = instruction.operands.rbegin();
                 operand != instruction.operands.rend(); ++operand) {
                if ((vector_shape =
                         std::get_if<machine::ImmediateOperand>(
                             &*operand))) {
                    break;
                }
            }
            const bool floating_vector = vector_shape &&
                (vector_shape->high & (1ULL << 32U)) != 0;
            if (instruction.opcode == Opcode::Vmul ||
                instruction.opcode == Opcode::VmulImm) {
                vector_register_safe = floating_vector ||
                    (vector_shape && vector_shape->value == 8) ||
                    (vector_shape && vector_shape->value == 16) ||
                    (vector_shape && vector_shape->value == 32) ||
                    (vector_shape && vector_shape->value == 64 &&
                     (subtarget_.has_feature(Feature::Avx2) ||
                      subtarget_.has_feature(Feature::Avx512dq)));
            } else if (instruction.opcode == Opcode::Vsdiv) {
                vector_register_safe = floating_vector;
            }
            if (instruction.opcode == Opcode::Vneg || instruction.opcode == Opcode::Vnot) {
                const auto bits = instruction.defs.front().mode.bits;
                vector_register_safe = (bits == 128 ||
                    (bits == 256 && preferred_vector_width(options_) >= 256 &&
                     subtarget_.has_feature(Feature::Avx2))) &&
                    options_.code_model != CodeModel::Large && options_.code_model != CodeModel::Medium;
            } else if (instruction.opcode == Opcode::Vextract) {
                vector_register_safe =
                    instruction.operands.size() >= 2 &&
                    std::holds_alternative<machine::ImmediateOperand>(
                        instruction.operands[1]);
            } else if (instruction.opcode == Opcode::Vinsert) {
                vector_register_safe =
                    instruction.operands.size() >= 2 &&
                    std::holds_alternative<machine::ImmediateOperand>(
                        instruction.operands[1]) &&
                    !instruction.defs.empty() &&
                    vector_shape &&
                    memory_vector_width(subtarget_, instruction.defs.front()) == instruction.defs.front().mode.bits;
            } else if (instruction.opcode == Opcode::Vcast) {
                std::vector<const machine::ImmediateOperand*> shapes;
                for (const auto& operand : instruction.operands) {
                    if (const auto* shape =
                            std::get_if<machine::ImmediateOperand>(
                                &operand)) {
                        shapes.push_back(shape);
                    }
                }
                vector_register_safe =
                    shapes.size() >= 2 &&
                    shapes[0]->value == shapes[1]->value &&
                    shapes[0]->high == shapes[1]->high;
                if (low_vector_view(instruction) ||
                    packed_word_extension(instruction, current_, subtarget_, options_))
                    vector_register_safe = true;
            }
            const bool has_zmm_value = any_operand([](machine::Register reg) { return reg.mode.bits == 512; });
            // AVX-512F has no byte/word packed arithmetic or broadcasts.
            // Such logical 512-bit values are emitted as two YMM chunks
            // unless AVX-512BW is enabled, so they must retain their
            // addressable full-width home rather than receive one ZMM
            // color that chunked instructions cannot independently update.
            if (has_zmm_value && vector_shape &&
                vector_shape->value < 32 &&
                !subtarget_.has_feature(Feature::Avx512bw) &&
                (instruction.opcode == Opcode::Vsplat ||
                 instruction.opcode == Opcode::VsplatConstant ||
                 instruction.opcode == Opcode::Vadd ||
                 instruction.opcode == Opcode::Vsub ||
                 instruction.opcode == Opcode::Vmul)) {
                vector_register_safe = false;
            }
            // Selects issue at most 256 bits at a time, so their 512-bit
            // operands keep their homes as well.
            if (has_zmm_value &&
                (instruction.opcode == Opcode::Vselect ||
                 instruction.opcode == Opcode::VselectSign)) {
                vector_register_safe = false;
            }
            if (has_zmm_value &&
                packed_vector_compare_predicate(instruction.opcode) &&
                !comparison_mask_) {
                vector_register_safe = false;
            }
            if (has_vector_register) {
                const auto opcode = decode_opcode(instruction.opcode);
                const bool shift = opcode == Opcode::Vshl || opcode == Opcode::VshrS || opcode == Opcode::VshrU;
                const bool immediate_shift = shift && instruction.uses.size() == 1 &&
                    instruction.operands.size() >= 3 &&
                    std::holds_alternative<machine::ImmediateOperand>(instruction.operands[1]);
                const bool byte_swap = opcode == Opcode::Vbswap16 || opcode == Opcode::Vbswap16Mask;
                const bool integer_packed = shift || opcode == Opcode::Vadd || opcode == Opcode::Vsub ||
                    opcode == Opcode::Vand || opcode == Opcode::Vor || opcode == Opcode::Vxor ||
                    opcode == Opcode::Vmul || opcode == Opcode::VmulImm ||
                    packed_vector_compare_predicate(instruction.opcode).has_value();
                const auto register_form = [&](machine::Register reg) {
                    // A native immediate shift has one input. Legacy SSE
                    // copies it to the assigned destination before shifting.
                    if (!vector_register_safe &&
                        !(immediate_shift && vector_shape && !floating_vector && reg.mode.bits == 128)) return false;
                    if (!vector_shape || floating_vector || (!integer_packed && !byte_swap)) return true;
                    const auto bits = reg.mode.bits;
                    if (opcode == Opcode::Vmul && vector_shape->value == 8)
                        return bits == 128;
                    if (byte_swap) return bits == 128 ||
                        (bits == 256 && subtarget_.has_feature(Feature::Avx2)) ||
                        (bits == 512 && subtarget_.has_feature(Feature::Avx512bw));
                    return packed_integer_operation_supported(subtarget_, instruction.opcode,
                        static_cast<unsigned>(vector_shape->value), bits, immediate_shift);
                };
                for (const auto* registers : {&instruction.uses, &instruction.defs})
                    for (const auto reg : *registers)
                        if (vector_register_operand(reg) && !register_form(reg)) require_home(reg);
            }
            const bool parameter =
                instruction.source_parameter ||
                instruction.opcode == Opcode::Parameter ||
                instruction.opcode == Opcode::Fparameter ||
                instruction.opcode == Opcode::Vparameter ||
                instruction.opcode == Opcode::AggregateParameter;
            if (parameter && manual) {
                const auto index = parameter_index(instruction);
                if (index < parameters.size() && parameters[index].mode != ParameterMode::In)
                    for (const auto reg : instruction.defs) require_home(reg);
            }
            if (instruction.kind == machine::InstructionKind::Call) {
                // Scalar integer input arguments can remain allocated:
                // emit_call_body resolves their physical ABI placement as
                // one parallel-copy set.  Values whose address, pieces,
                // or non-in storage must be observed still need an
                // addressable home.
                const auto* callee = instruction.direct_callee
                    ? &hir_.function(*instruction.direct_callee)
                    : nullptr;
                const bool manual_call = manual_plans_.find(
                    instruction.direct_callee,
                    instruction.call_signature) != nullptr;
                for (std::size_t index = 0;
                     !instruction.fixed_arguments &&
                     index < instruction.call_argument_types.size();
                     ++index) {
                    const auto operand_index = index + 1U;
                    if (operand_index >= instruction.operands.size()) {
                        continue;
                    }
                    const auto* operand =
                        std::get_if<machine::RegisterOperand>(
                            &instruction.operands[operand_index]);
                    if (!operand) continue;
                    const auto type =
                        instruction.call_argument_types[index];
                    const bool input = !callee ||
                        index >= callee->parameters.size() ||
                        callee->parameters[index].mode ==
                            ParameterMode::In;
                    // A record that the call reads from memory has
                    // its address as its operand.
                    const bool scalar_integer =
                        (index < instruction.call_memory_alignments.size() &&
                         instruction.call_memory_alignments[index] != 0) ||
                        (!is_aggregate(hir_, type) &&
                         !is_vector(hir_, type) &&
                         !is_floating(hir_, type) &&
                         type_bits(hir_, type) <= 64);
                    if (manual_call || !input || !scalar_integer) {
                        require_home(operand->value);
                    }
                }
                // Manual call results may arrive through x87 or another
                // user-selected endpoint that requires an addressable
                // staging cell. Keep those definitions in their homes
                // until manual boundaries become explicit Machine IR
                // copies as well.
                if (manual_call) {
                    for (const auto& reg : instruction.defs) {
                        require_home(reg);
                    }
                }
            }
            const bool extended_float_cast =
                (instruction.opcode == Opcode::Fextend ||
                 instruction.opcode == Opcode::Ftruncate) &&
                (std::any_of(
                     instruction.uses.begin(), instruction.uses.end(),
                     [](const machine::Register& reg) {
                         return reg.mode.bits > 64;
                     }) ||
                 std::any_of(
                     instruction.defs.begin(), instruction.defs.end(),
                     [](const machine::Register& reg) {
                         // f32/f64 -> f80 feeds FLDS/FLDL from the
                         // source home, even when the source could
                         // otherwise reside in an XMM register.
                         return reg.mode.bits == 80;
                     }));
            if (extended_float_cast) {
                for (const auto& reg : instruction.defs) {
                    require_home(reg);
                }
                for (const auto& reg : instruction.uses) {
                    require_home(reg);
                }
            }
        }
    }
}

std::vector<MachineLowerer::LoopAddress> MachineLowerer::loop_address_candidates() const {
    if (!options_.rematerialize || !options_.move_loop_invariants ||
        options_.optimize_for != OptimizationGoal::Speed || !current_.labels.empty() ||
        options_.code_model == CodeModel::Large || options_.code_model == CodeModel::Medium ||
        !subtarget_.has_instruction(Instruction::Leaq)) return {};
    using Kind = machine::InstructionKind;
    std::vector<std::pair<machine::BlockId, const machine::Instruction*>> addresses;
    std::vector<machine::BlockId> calls;
    for (const auto& block : current_.blocks) {
        for (const auto& op : block.instructions) {
            if (op.kind == Kind::Call) calls.push_back(block.id);
            if (op.opcode != Opcode::GlobalAddress || op.defs.size() != 1 || op.operands.size() != 1 ||
                op.defs.front().kind != machine::RegisterKind::Virtual || op.patch) continue;
            const auto* symbol = std::get_if<machine::SymbolOperand>(&op.operands.front());
            if (!symbol || !symbol->object) continue;
            const auto& object = hir_.object(*symbol->object);
            if (object.is_thread_local || (options_.position_independent && object.linkage == Linkage::Global))
                continue;
            addresses.emplace_back(block.id, &op);
        }
    }
    if (addresses.empty() || calls.empty() || returns_twice_or_interrupt(hir_.function(current_.source))) return {};
    const auto required = native::required_allocation_homes(current_);
    const auto successors = [&](std::uint32_t b) -> const auto& { return current_.blocks[b].successors; };
    const auto predecessors = [&](std::uint32_t b) -> const auto& { return current_.blocks[b].predecessors; };
    const auto count = current_.blocks.size();
    const Dominance dominance(count, current_.entry.value, successors, predecessors);
    std::vector<LoopAddress> candidates;
    auto loops = natural_loops(count, successors, predecessors, dominance);
    if (loops.empty()) return {};
    const auto frequencies = native::estimated_block_frequencies(current_, 1024);
    std::ranges::stable_sort(loops, {}, &NaturalLoop::size);
    for (const auto& loop : loops) {
        if (std::ranges::any_of(calls, [&](auto call) { return loop.members[call.value]; })) continue;
        std::optional<machine::BlockId> preheader;
        for (const auto pred : predecessors(loop.header)) {
            if (loop.members[pred.value]) continue;
            if (preheader) { preheader.reset(); break; }
            preheader = pred;
        }
        if (!preheader || successors(preheader->value).size() != 1 ||
            !dominance.dominates(preheader->value, loop.header)) continue;
        const auto& entry = current_.blocks[preheader->value].instructions;
        if (entry.empty() || entry.back().kind != Kind::Branch) continue;
        for (const auto& [defined, recipe] : addresses) {
            if (required.contains(recipe->defs.front().id) || !std::ranges::any_of(calls, [&](auto call) {
                    return call != defined && dominance.dominates(defined.value, call.value) &&
                           dominance.dominates(call.value, preheader->value);
                })) continue;
            LoopAddress candidate{*preheader, recipe->defs.front(), *recipe, {}};
            double reads = 0;
            for (const auto& block : current_.blocks) {
                if (!loop.members[block.id.value] || !dominance.dominates(loop.header, block.id.value)) continue;
                for (std::size_t i = 0; i < block.instructions.size(); ++i) {
                    const auto& op = block.instructions[i];
                    if (phi_instruction(op) || op.patch ||
                        std::ranges::find(op.uses, candidate.address) == op.uses.end()) continue;
                    candidate.readers.emplace_back(block.id, i);
                    reads += static_cast<double>(frequencies[block.id.value]);
                }
            }
            const auto entries = static_cast<double>(frequencies[preheader->value]);
            if (reads > entries && reads * subtarget_.latency(Instruction::Movq) >=
                                   entries * subtarget_.latency(Instruction::Leaq))
                candidates.push_back(std::move(candidate));
        }
    }
    return candidates;
}

// CVTSI2SS and CVTSI2SD read a dword or a qword. A byte or word fits a
// dword, and a load can extend it.
void MachineLowerer::extend_converted_integers() {
    if (!options_.machine_combine) return;
    for (auto& block : current_.blocks) {
        const auto narrow = [](const machine::Instruction& op) {
            return (op.opcode == Opcode::Sitofp || op.opcode == Opcode::Uitofp) && !op.patch &&
                op.uses.size() == 1 && op.uses.front().mode.bits < 32 && op.defs.front().mode.bits <= 64;
        };
        if (std::ranges::none_of(block.instructions, narrow)) continue;
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& op : block.instructions) {
            if (narrow(op)) {
                auto extension = target_instruction(
                    op.opcode == Opcode::Sitofp ? Opcode::Sext : Opcode::Zext, op.location);
                extension.take_debug_place(op);
                extension.inline_site = op.inline_site;
                extension.uses = op.uses;
                extension.operands = op.operands;
                const auto wide = integer_temporary(machine::i32, op.location);
                extension.defs = {wide};
                code.push_back(std::move(extension));
                op.opcode = Opcode::Sitofp;
                op.uses = {wide};
                op.operands = {register_operand(wide)};
            }
            code.push_back(std::move(op));
        }
        block.instructions = std::move(code);
    }
}

// An access can name a symbol itself (fold_symbol_address). So an
// address that only a few accesses read is formed right before each of
// them, and holds no register from one to the next.
void MachineLowerer::localize_symbol_addresses() {
    if (!options_.fold_memory_operands || !options_.combine_addresses || !options_.rematerialize ||
        options_.optimize_for != OptimizationGoal::Speed || !allocates_registers() ||
        options_.code_model == CodeModel::Medium || options_.code_model == CodeModel::Large) return;
    struct Address {
        const machine::Instruction* recipe{};
        machine::BlockId home;
        unsigned readers{};
        bool local{true}, access{true};
    };
    std::vector<Address> addresses(current_.virtual_registers.size());
    const auto find = [&](machine::Register reg) -> Address* {
        return reg.kind == machine::RegisterKind::Virtual && addresses[reg.id].recipe ? &addresses[reg.id] : nullptr;
    };
    bool found = false;
    for (const auto& block : current_.blocks)
        for (const auto& op : block.instructions) {
            if (op.opcode != Opcode::GlobalAddress || op.patch || op.defs.size() != 1 || op.operands.size() != 1 ||
                !op.uses.empty() || op.defs.front().kind != machine::RegisterKind::Virtual) continue;
            const auto* symbol = std::get_if<machine::SymbolOperand>(&op.operands.front());
            if (!symbol || !symbol->object) continue;
            const auto& object = hir_.object(*symbol->object);
            if (object.is_thread_local || (options_.position_independent && object.linkage == Linkage::Global))
                continue;
            addresses[op.defs.front().id] = {&op, block.id};
            found = true;
        }
    if (!found) return;
    const bool absolute = absolute_indexed_address(subtarget_, options_);
    const auto accesses = [&](const machine::Instruction& op, machine::Register reg) {
        switch (decode_opcode(op.opcode)) {
        case Opcode::PointerLoad: case Opcode::PointerStore:
        case Opcode::FpointerLoad: case Opcode::FpointerStore: return op.uses.front() == reg;
        case Opcode::IndexedLoad: case Opcode::IndexedStore:
        case Opcode::FindexedLoad: case Opcode::FindexedStore: return absolute && op.uses.front() == reg;
        case Opcode::SextLoad: case Opcode::ZextLoad:
            return op.uses.front() == reg && (op.uses.size() == 1 || absolute);
        default: break;
        }
        const auto form = op.kind == machine::InstructionKind::ConditionalBranch ? op.condition_predicate : op.opcode;
        return has_property(form, OpcodeProperty::Memory) && op.uses.size() > 1 && op.uses[1] == reg &&
            (op.uses.size() == 2 || absolute);
    };
    for (const auto& block : current_.blocks) {
        for (const auto& op : block.instructions)
            for (const auto use : op.uses)
                if (auto* address = find(use)) {
                    ++address->readers;
                    address->local = address->local && address->home == block.id;
                    address->access = address->access && std::ranges::count(op.uses, use) == 1 && accesses(op, use);
                }
    }
    const auto moves = [&](const Address& address) {
        return address.access && !address.local && address.readers <= 3;
    };
    if (std::ranges::none_of(addresses, [&](const auto& a) { return a.recipe && moves(a); })) return;
    std::vector<machine::Instruction> recipes(addresses.size());
    std::vector<bool> gone(addresses.size());
    for (std::size_t id = 0; id < addresses.size(); ++id)
        if (addresses[id].recipe && moves(addresses[id])) {
            recipes[id] = *addresses[id].recipe;
            gone[id] = true;
        }
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& op : block.instructions) {
            if (op.opcode == Opcode::GlobalAddress && op.defs.size() == 1)
                if (const auto* address = find(op.defs.front()); address && moves(*address)) continue;
            for (auto& use : op.uses) {
                const auto* address = find(use);
                if (!address || !moves(*address)) continue;
                const auto near = integer_temporary(use.mode, op.location);
                auto recipe = recipes[use.id];
                recipe.defs = {near};
                recipe.location = op.location;
                recipe.inline_site = op.inline_site;
                recipe.take_debug_place(op);
                recipe.debug_definition.reset();
                for (auto& operand : op.operands)
                    if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && reg->value == use)
                        reg->value = near;
                use = near;
                code.push_back(std::move(recipe));
            }
            code.push_back(std::move(op));
        }
        block.instructions = std::move(code);
    }
    native::discard_debug_values(current_, gone);
}

// Names in debug information that VALUE held keep its constant.
void MachineLowerer::bind_debug_constant(machine::Register value, const machine::ImmediateOperand& immediate) {
    for (auto& state : current_.debug_states) {
        for (auto& binding : state) {
            if (binding.value != value) continue;
            binding.value.reset();
            binding.constant = immediate;
        }
    }
}

// A copy that carries an integer constant to an argument, a result, or
// another fixed register becomes the constant itself, so that the value
// needs no register up to there, least of all a saved one across calls.
void MachineLowerer::place_fixed_constants() {
    if (!options_.rematerialize || !allocates_registers()) return;
    struct Constant { const machine::Instruction* recipe{}; unsigned uses{}, copies{}, far{}, segment{}; };
    std::vector<Constant> constants(current_.virtual_registers.size());
    const auto constant = [&](machine::Register reg) -> Constant* {
        return reg.kind == machine::RegisterKind::Virtual && constants[reg.id].recipe ? &constants[reg.id] : nullptr;
    };
    bool found = false;
    machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
        if (op.opcode != Opcode::Constant || op.patch || op.defs.size() != 1 || op.operands.size() != 1 ||
            op.defs.front().kind != machine::RegisterKind::Virtual || op.defs.front().mode.bits > 64 ||
            current_.virtual_register_classes[op.defs.front().id] != machine::VirtualRegisterClass::Integer) return;
        constants[op.defs.front().id].recipe = &op;
        found = true;
    });
    if (!found) return;
    const auto integer_copy = [](const machine::Instruction& op) {
        if (!fixed_register_copy(op)) return false;
        const auto* view = canonical_storage_view({op.defs.front().id});
        return view && view->register_class == RegisterClass::integer;
    };
    // Copies that a call or a block boundary separates from the
    // definition are far from it.
    const auto visit = [&](auto read) {
        unsigned segment = 0;
        for (auto& block : current_.blocks) {
            ++segment;
            for (auto& op : block.instructions) {
                for (std::size_t i = 0; i < op.uses.size(); ++i)
                    if (auto* value = constant(op.uses[i])) read(op, op.uses[i], *value, value->segment != segment);
                if (op.kind == machine::InstructionKind::Call) ++segment;
                if (op.opcode == Opcode::Constant && op.defs.size() == 1)
                    if (auto* value = constant(op.defs.front())) value->segment = segment;
            }
        }
    };
    visit([&](const auto& op, auto, Constant& value, bool far) {
        ++value.uses;
        if (!integer_copy(op)) return;
        ++value.copies;
        value.far += far;
    });
    const bool size = optimizing_for_size(options_);
    const auto placed = [&](const Constant& value, bool far) {
        const auto literal = std::get<machine::ImmediateOperand>(value.recipe->operands.front()).value;
        if (literal > std::numeric_limits<std::uint32_t>::max() &&
            !std::in_range<std::int32_t>(static_cast<std::int64_t>(literal))) return false;
        const bool only_copied = value.uses == value.copies;
        // Near its definition the value can be in the copy's register for
        // its other readers as well.
        if (!size) return far || only_copied;
        // Three bytes more than a register move pay for a register that
        // the value no longer needs. Zero costs as much as the move.
        return literal == 0 || (only_copied && value.copies <= 2) || (far && value.far <= 3);
    };
    std::vector<std::uint32_t> dead;
    visit([&](auto& op, auto reg, Constant& value, bool far) {
        if (!integer_copy(op) || !placed(value, far)) return;
        // A zero constant selects a dword XOR. Keep the byte copy
        // when a separate ABI value can occupy the high byte.
        const auto dest = op.defs.front();
        if (dest.mode.bits == 8 && !std::get<machine::ImmediateOperand>(value.recipe->operands.front()).value &&
            (high_byte_storages(current_) >> dest.id & 1U)) return;
        op.kind = machine::InstructionKind::Target;
        op.opcode = Opcode::Constant;
        op.operands = value.recipe->operands;
        op.uses.clear();
        if (--value.uses == 0) dead.push_back(reg.id);
    });
    for (const auto id : dead) {
        const auto reg = constants[id].recipe->defs.front();
        bind_debug_constant(reg, std::get<machine::ImmediateOperand>(constants[id].recipe->operands.front()));
    }
    for (auto& block : current_.blocks)
        std::erase_if(block.instructions, [&](const machine::Instruction& op) {
            return op.opcode == Opcode::Constant && !op.defs.empty() && constant(op.defs.front()) &&
                !constants[op.defs.front().id].uses && constants[op.defs.front().id].copies;
        });
}

} // namespace cross::x86_64
