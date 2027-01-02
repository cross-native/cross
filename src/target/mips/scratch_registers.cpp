// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/scratch_registers.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

bool is_scalar_staging(const machine::Function& function, machine::PhysicalRegisterId reg) {
    for (unsigned slot = 0; slot < scratch_register_names.size(); ++slot) {
        if (staging_gpr(function, slot) == reg) return true;
    }
    return false;
}

std::optional<std::string_view> assigned_gpr(
    const machine::Function& function,
    machine::Register value) {
    // A store of zero reads $zero (select_value_banks), and a PIC
    // jump table's dispatch $gp.
    if (value.kind == machine::RegisterKind::Physical && value.id < gpr_names.size()) {
        return gpr_names[value.id];
    }
    if (value.kind != machine::RegisterKind::Virtual ||
        value.id >= function.virtual_register_assignments.size() ||
        !function.virtual_register_assignments[value.id]) {
        return std::nullopt;
    }
    const auto name = gpr_name(
        *function.virtual_register_assignments[value.id]);
    return name.empty() ? std::nullopt
                        : std::optional<std::string_view>{name};
}

bool interface_uses_gpr(const ManagedSignatureLayout& layout, std::string_view name) {
    return layout_uses_register(layout, name) ||
        std::ranges::any_of(layout.manual_outputs, [&](const auto& output) {
            return output && output->location.reg == name;
        });
}

bool variadic_saves_bank(const AbiEntry& abi, const AbiRegisterBank& bank) {
    return bank.canonical_name == abi.variadic_home_bank ||
        std::ranges::find(abi.variadic_save_banks, bank.canonical_name) !=
            abi.variadic_save_banks.end();
}

machine::Instruction interface_call(const mir::ManagedValue& value) {
    machine::Instruction call;
    call.direct_callee = value.callee;
    call.call_signature = value.call_signature;
    call.must_tail = value.must_tail;
    for (const auto& argument : value.call_arguments) {
        call.call_argument_types.push_back(argument.type);
    }
    return call;
}

// The register that carries all of a direct result, if one does.
std::optional<std::string_view> result_register(const ManagedSignatureLayout& layout) {
    if (layout.results.size() != 1 || layout.results.front().pieces.size() != 1) return std::nullopt;
    const auto& location = layout.results.front().pieces.front().location;
    if (location.kind != LocationKind::Register || !layout.results.front().indirect_result_reg.empty())
        return std::nullopt;
    return location.reg;
}

namespace {

// The registers of `names` that carry a value across the boundary, apart
// from `result`.
unsigned layout_scratch_mask(const ManagedSignatureLayout& layout, const ScratchNames& names,
                             std::optional<std::string_view> result = {}) {
    const auto passed = [&](std::string_view name) {
        const auto in = [&](const auto& pieces) {
            return std::ranges::any_of(pieces, [&](const ValuePiece& piece) {
                return piece.location.kind == LocationKind::Register && piece.location.reg == name;
            });
        };
        return std::ranges::any_of(layout.call.implicit_register_values, [&](const auto& value) {
                   return value.reg == name;
               }) || std::ranges::any_of(layout.call.arguments, [&](const auto& argument) {
                   return in(argument.pieces) || in(argument.shadows);
               });
    };
    unsigned mask = 0;
    for (unsigned i = 0; i < names.size(); ++i) {
        const auto name = names[i];
        if (interface_uses_gpr(layout, name) && !(result == name && !passed(name)))
            mask |= 1U << i;
    }
    return mask;
}

} // namespace

unsigned own_scratch_mask(const hir::Module& module, const hir::Function& entity,
                          const Subtarget& subtarget, const CompilerOptions& options,
                          const ScratchNames& names, bool results) {
    const auto* abi = managed_abi_model(module, entity, subtarget, options);
    const auto layout = abi ? classify_managed_interface(module, entity, subtarget, *abi)
                            : std::nullopt;
    if (!layout) return 15U;
    auto mask = layout_scratch_mask(*layout, names, results ? std::nullopt : result_register(*layout));
    // Unnamed incoming arguments have no fixed types. Their register-save
    // and home banks can carry any remaining argument channel.
    if (entity.variadic) for (const auto& bank : abi->banks) {
        if (!variadic_saves_bank(*abi, bank)) continue;
        for (unsigned i = 0; i < names.size(); ++i) {
            if (std::find(bank.arguments.begin(), bank.arguments.end(),
                          names[i]) != bank.arguments.end()) mask |= 1U << i;
        }
    }
    for (const auto& name : entity.dynamic_outputs) {
        for (unsigned i = 0; i < names.size(); ++i) if (name == names[i]) mask |= 1U << i;
    }
    return mask;
}

unsigned call_scratch_mask(const hir::Module& module, const Subtarget& subtarget,
                           const CompilerOptions& options, const machine::Instruction& call,
                           const ScratchNames& names, bool results) {
    const auto site = classify_call_site(module, subtarget, options, call);
    if (!site) return 15U;
    auto mask = layout_scratch_mask(site->second, names, results ? std::nullopt : result_register(site->second));
    if (call.direct_callee) {
        // A sibling call's stack arguments may need an address above the
        // frame's signed displacement range.
        if ((options.optimize_sibling_calls || call.must_tail) &&
            std::any_of(site->second.call.arguments.begin(), site->second.call.arguments.end(),
                        [](const ArgumentAssignment& argument) { return argument.stack_size != 0; })) {
            mask |= 1U; // first staging role
        }
        const auto& entity = module.function(*call.direct_callee);
        for (const auto& name : entity.dynamic_outputs) {
            for (unsigned i = 0; i < names.size(); ++i) if (name == names[i]) mask |= 1U << i;
        }
    }
    return mask;
}

// Odd FPRs take values where the FPU register model names odd single
// registers: on single-precision and 64-bit-FPR FPUs everywhere, and on
// an FR=0 FPU with doubles in a function without FR=0 pairs, whose
// halves would overlap them: no f64 value and no f64 in an FPR at its
// own or a call's boundary.
bool MachineLowerer::permits_odd_fpr_colors(const machine::Function& function) const {
    if (subtarget_.has_feature(Feature::Rsp)) return true;
    if (!odd_single_fprs(subtarget_)) return false;
    if (!paired_fprs(subtarget_)) return true;
    for (std::size_t id = 0; id < function.virtual_registers.size();
         ++id) {
        if (function.virtual_register_classes[id] ==
                machine::VirtualRegisterClass::Floating &&
            function.virtual_registers[id].bits > 32) {
            return false;
        }
    }
    const auto pairs = [](const SignatureLayout& layout) {
        const auto wide = [](const std::vector<ValuePiece>& pieces) {
            return std::any_of(
                pieces.begin(), pieces.end(), [](const ValuePiece& piece) {
                    return piece.location.kind == LocationKind::Register &&
                           fpr_id(piece.location.reg) &&
                           piece.carrier_bits > 32;
                });
        };
        return std::any_of(layout.call.arguments.begin(),
                           layout.call.arguments.end(),
                           [&](const ArgumentAssignment& assignment) {
                               return wide(assignment.pieces) ||
                                      wide(assignment.shadows);
                           }) ||
               std::any_of(layout.results.begin(), layout.results.end(),
                           [&](const ReturnAssignment& result) {
                               return wide(result.pieces);
                           });
    };
    const auto& entity = hir_.function(function.source);
    if (const auto* abi =
            managed_abi_model(hir_, entity, subtarget_, options_)) {
        const auto layout =
            classify_managed_interface(hir_, entity, subtarget_, *abi);
        if (!layout || pairs(*layout)) return false;
    }
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Call) {
                continue;
            }
            const auto site =
                classify_call_site(hir_, subtarget_, options_, instruction);
            if (!site || pairs(site->second)) return false;
        }
    }
    return true;
}

// Whether the expansion of `value` may write t2 or t3 when every integer value
// it reads or writes has a color: rotations without rotate
// instructions, atomics, dynamic stack operations, and, conservatively,
// aggregate and unaligned accesses and the entry and return boundaries.
// An INS result never holds its field (allocation_constraints), so INS
// works in its result.
bool MachineLowerer::uses_scratch_colors(const machine::Instruction& value) const {
    if (value.kind == machine::InstructionKind::Return ||
        value.kind == machine::InstructionKind::Call) return true;
    if (value.kind != machine::InstructionKind::Target) return false;
    switch (decode_opcode(value.opcode)) {
    case Opcode::Machine:
        return false;
    case Opcode::AggregateIndexedLoad:
    case Opcode::AggregateLoad:
    case Opcode::AggregateStore:
    case Opcode::UnalignedLoadSigned:
    case Opcode::UnalignedLoadUnsigned:
    case Opcode::UnalignedStore:
    case Opcode::Rotl:
    case Opcode::Rotr:
    case Opcode::StackAllocate:
    case Opcode::IncomingAddress:
    case Opcode::Parameter:
    case Opcode::Fparameter:
        return true;
    default: {
        const auto opcode = decode_opcode(value.opcode);
        return opcode >= Opcode::AtomicLoad &&
               opcode <= Opcode::AtomicSignalFence;
    }
    }
}

unsigned MachineLowerer::scratch_boundary_mask(const machine::Function& function) const {
    auto names = scratch_register_names;
    for (unsigned i = 0; i < names.size(); ++i)
        names[i] = gpr_name(staging_gpr(function, i));
    auto mask = own_scratch_mask(hir_, hir_.function(function.source), subtarget_, options_, names);
    for (unsigned i = 0; hard_units_.any() && i < names.size(); ++i)
        if (hard_units_.test(staging_gpr(function, i).value)) mask |= 1U << i;
    for (const auto& block : function.blocks) for (const auto& value : block.instructions) {
        if (value.kind == machine::InstructionKind::Call) {
            mask |= call_scratch_mask(hir_, subtarget_, options_, value, names);
        }
    }
    return mask;
}

machine::PhysicalRegisterId MachineLowerer::floating_scratch(unsigned slot) {
    return {fpr_physical_base + 2 * slot};
}

// The slots of F0, F2, and F4 that may hold values: those in which
// neither the function's interface nor one of its calls passes a value,
// apart from a result that is one register.
unsigned MachineLowerer::floating_scratch_channels(const machine::Function& function) const {
    if (!options_.register_allocation || naked_ || (!colorable_floating(subtarget_, 32) && !colorable_floating(subtarget_, 128))) return 0;
    static constexpr ScratchNames names{"f0", "f2", "f4", ""};
    auto mask = own_scratch_mask(hir_, hir_.function(function.source), subtarget_, options_, names, false);
    for (const auto& block : function.blocks) for (const auto& value : block.instructions) {
        if (value.kind == machine::InstructionKind::Call)
            mask |= call_scratch_mask(hir_, subtarget_, options_, value, names, false);
    }
    for (unsigned slot = 0; slot < 3; ++slot) {
        const auto scratch = floating_scratch(slot);
        if (hard_units_.test(scratch.value) ||
            (release6(subtarget_) && fpr_name(scratch) == release6_condition_fpr(subtarget_)))
            mask |= 1U << slot;
    }
    return ~mask & 7U;
}

// The slots of F0, F2, and F4 that the expansion of `value` writes
// (word selection, split_materialization, and the transfer plans).
unsigned MachineLowerer::written_floating_scratches(const machine::Instruction& value) {
    const bool zero_test = decode_opcode(value.condition_predicate) == Opcode::Fiszero;
    if (value.kind == machine::InstructionKind::ConditionalBranch) return zero_test ? 2U : 0U;
    if (value.kind != machine::InstructionKind::Target) return 0;
    if (value.patch) return 7U;
    const auto opcode = decode_opcode(value.opcode);
    if (opcode >= Opcode::AtomicLoad && opcode <= Opcode::AtomicFetchUpdate) return 1U;
    switch (opcode) {
    case Opcode::Fptosi:
    case Opcode::Fiszero: return 2U;
    case Opcode::Fptoui: return 6U;
    case Opcode::Uitofp: return 7U;
    case Opcode::Select:
    case Opcode::Fselect:
    case Opcode::FloatCondition: return zero_test ? 2U : 0U;
    default: return 0;
    }
}

void MachineLowerer::select_floating_scratches(machine::Function& function) const {
    for (auto& block : function.blocks) for (auto& value : block.instructions) {
        const auto written = written_floating_scratches(value) & floating_scratch_channels_;
        for (unsigned slot = 0; slot < 3; ++slot) {
            if (!(written & (1U << slot))) continue;
            const auto id = floating_scratch(slot).value;
            if (std::ranges::none_of(value.clobbers, [&](auto reg) {
                    return reg.kind == machine::RegisterKind::Physical && reg.id == id;
                }))
                value.clobbers.push_back(machine::Register::physical_register({id},
                    colorable_floating(subtarget_, 64) ? machine::i64 : machine::i32));
        }
    }
}

// Only classified transport reserves scratch colors at a boundary.
bool MachineLowerer::scratch_colors_eligible(const machine::Function& function) const {
    scratch_channels_ = 0;
    if (!options_.register_allocation || naked_) return false;
    scratch_channels_ = ~scratch_boundary_mask(function) & 15U;
    return scratch_channels_ != 0;
}

// Whether a value takes a register when allocation succeeds.
bool MachineLowerer::colorable_value(const machine::Function& function,
                     std::uint32_t id) const {
    if (id >= function.virtual_registers.size()) return false;
    const auto kind = function.virtual_register_classes[id];
    const auto bits = function.virtual_registers[id].bits;
    return (kind == machine::VirtualRegisterClass::Integer &&
            (bits <= 32 || subtarget_.has_feature(Feature::Mips3))) ||
           (kind == machine::VirtualRegisterClass::Floating &&
            colorable_floating(subtarget_, bits));
}

// Whether the expansion of `value` leaves t0 and t1 alone when every
// integer value it reads or writes has a color: integer arithmetic,
// comparisons, and multiplies, word constants, addresses, loads and
// stores through a register or the frame, integer and floating
// reinterpretations, floating arithmetic, register copies, and
// branches. Other expansions may use them as scratches, and calls
// place results through them.
bool MachineLowerer::keeps_low_scratches(const machine::Function& function,
                         const machine::Instruction& value) const {
    // HI/LO tokens take no register; every other operand needs one.
    const auto registers_colorable = [&](bool tokens) {
        for (const auto* list : {&value.uses, &value.defs}) {
            for (const auto& operand : *list) {
                const auto& classes = function.virtual_register_classes;
                // Selected words can name the zero or condition register
                // directly. Neither register requires a scratch color.
                if (operand.kind == machine::RegisterKind::Physical && operand.id <= 1 &&
                    (order_test(value) ||
                     (value.kind == machine::InstructionKind::ConditionalBranch &&
                      decode_opcode(value.condition_predicate) >= Opcode::Beq &&
                      decode_opcode(value.condition_predicate) <= Opcode::Bnez)))
                    continue;
                if (operand.kind != machine::RegisterKind::Virtual ||
                    operand.id >= classes.size()) {
                    return false;
                }
                if (tokens && classes[operand.id] ==
                                  machine::VirtualRegisterClass::Memory) {
                    continue;
                }
                if (!colorable_value(function, operand.id)) return false;
            }
        }
        return true;
    };
    if (value.patch) return false;
    switch (value.kind) {
    case machine::InstructionKind::Copy: return registers_colorable(false);
    case machine::InstructionKind::Branch:
    case machine::InstructionKind::ConditionalBranch:
        return registers_colorable(false);
    case machine::InstructionKind::Target: break;
    default: return false;
    }
    const auto opcode = decode_opcode(value.opcode);
    if (opcode == Opcode::Phi || opcode == Opcode::LifetimeStart ||
        opcode == Opcode::LifetimeEnd || opcode == Opcode::IntrinsicNoop) {
        return true;
    }
    if (opcode == Opcode::Machine) return true;
    if (!registers_colorable(true)) return false;
    if (order_test(value)) return true;
    if ((opcode >= Opcode::Add && opcode <= Opcode::CmpUge) ||
        (opcode >= Opcode::Fadd && opcode <= Opcode::FcmpGe) ||
        (opcode >= Opcode::Sext && opcode <= Opcode::Ftruncate)) {
        return true;
    }
    switch (opcode) {
    case Opcode::Neg:
    case Opcode::Not:
    case Opcode::Iszero:
    case Opcode::GlobalHigh:
    case Opcode::StackAddress:
    case Opcode::IndexedAddress:
    case Opcode::PointerOffset:
    case Opcode::LoadSigned:
    case Opcode::LoadUnsigned:
    case Opcode::Fload:
    case Opcode::Store:
    case Opcode::Fstore:
    case Opcode::PointerLoadSigned:
    case Opcode::PointerLoadUnsigned:
    case Opcode::FpointerLoad:
    case Opcode::PointerStore:
    case Opcode::FpointerStore:
    case Opcode::IndexedLoadSigned:
    case Opcode::IndexedLoadUnsigned:
    case Opcode::MulStart:
    case Opcode::MultuStart:
    case Opcode::DivStart:
    case Opcode::DivuStart:
    case Opcode::MoveFromLo:
    case Opcode::MoveFromHi:
        return true;
    case Opcode::Fconstant: {
        const auto* immediate = value.operands.size() == 1
            ? std::get_if<machine::ImmediateOperand>(&value.operands.front()) : nullptr;
        return immediate && immediate->value == 0 && immediate->high == 0;
    }
    case Opcode::Constant:
        return value.defs.size() == 1 && value.defs.front().mode.bits <= 32;
    case Opcode::GlobalAddress: {
        const auto* symbol = value.operands.empty()
            ? nullptr
            : std::get_if<machine::SymbolOperand>(&value.operands.front());
        return symbol && pic_ == PicModel::None &&
            !thread_local_object(hir_, *symbol);
    }
    default: return false;
    }
}

bool MachineLowerer::low_scratch_colors_eligible(const machine::Function&) const {
    return (scratch_channels_ & 3U) != 0;
}

native::InstructionConstraints MachineLowerer::allocation_constraints(const machine::Function& function,
                                                     const machine::Instruction& instruction) const {
    native::InstructionConstraints result;
    if (instruction.kind != machine::InstructionKind::Target) return result;
    if (instruction.opcode == Opcode::Machine) {
        const auto& form = subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(instruction.operands.front()).value);
        if (!form.distinct.empty() || !form.register_constraints.empty()) {
            std::vector<std::optional<machine::Register>> registers;
            std::size_t next = 1;
            for (const auto& field : form.operands) {
                auto& reg = registers.emplace_back();
                if (const auto* operand = std::get_if<machine::RegisterOperand>(
                        &instruction.operands.at(next))) reg = operand->value;
                next += field.allow_memory || field.role == InstructionOperandRole::InOut ? 2 : 1;
            }
            for (const auto& group : form.distinct) {
                for (auto i = group.begin(); i != group.end(); ++i)
                    for (auto j = group.begin(); j != i; ++j)
                        result.distinct.emplace_back(*registers[*i], *registers[*j]);
            }
            for (const auto& relation : form.register_constraints) {
                if (relation.terms.size() == 1) {
                    const auto [index, negated] = relation.terms.front();
                    const auto reg = *registers[index];
                    const auto base = form.operands[index].register_class == "floating"
                        ? fpr_physical_base : 0;
                    for (unsigned number = 0; number < 32; ++number) {
                        if (!relation.holds(relation.constant +
                              (negated ? -static_cast<int>(number) : static_cast<int>(number))))
                            result.distinct.emplace_back(reg,
                                machine::Register::physical_register({base + number}, reg.mode));
                    }
                } else if (relation.terms.size() == 2 &&
                           relation.terms[0].second != relation.terms[1].second &&
                           registers[relation.terms[0].first] &&
                           registers[relation.terms[1].first] &&
                           !relation.holds(relation.constant)) {
                    result.distinct.emplace_back(*registers[relation.terms[0].first],
                                                 *registers[relation.terms[1].first]);
                }
            }
        }
    }
    if (instruction.opcode == Opcode::Reinterpret && instruction.uses.size() == 1 && instruction.defs.size() == 1) {
        const auto integer = [&](machine::Register reg) {
            return reg.kind == machine::RegisterKind::Virtual &&
                function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Integer;
        };
        result.same_bits = integer(instruction.defs.front()) && integer(instruction.uses.front());
    }
    if (instruction.opcode == Opcode::Select && instruction.condition_predicate.empty() &&
        instruction.uses.size() == 3 && instruction.defs.size() == 1 &&
        (naked_ || instruction.defs.front().mode.bits <= 32) && subtarget_.has_feature(Feature::CondMove) &&
        subtarget_.has_instruction(Instruction::Movn)) {
        result.distinct.emplace_back(instruction.defs.front(), instruction.uses.front());
    }
    for (const auto tie : instruction.ties) {
        for (auto input : instruction.uses) {
            if (input != instruction.uses[tie.use])
                result.distinct.emplace_back(instruction.defs[tie.definition], input);
        }
    }
    // A naked function scales an index in the result (indexed()).
    if (naked_ && (instruction.opcode == Opcode::IndexedLoadSigned ||
                   instruction.opcode == Opcode::IndexedLoadUnsigned ||
                   instruction.opcode == Opcode::IndexedAddress) &&
        std::get<machine::ImmediateOperand>(instruction.operands.back()).value > 1) {
        result.distinct.emplace_back(instruction.defs.front(), instruction.uses.front());
    }
    // With no staging definition, INS copies its base into its
    // result before it reads the field.
    if (instruction.opcode == Opcode::Insert && instruction.uses.size() == 2 &&
        instruction.defs.size() == 1) {
        result.distinct.emplace_back(instruction.defs.front(), instruction.uses.back());
    }
    // LWL and LDL write the result before LWR and LDR read the address
    // again (emit_unaligned_integer).
    if ((instruction.opcode == Opcode::UnalignedLoadSigned ||
         instruction.opcode == Opcode::UnalignedLoadUnsigned) &&
        !instruction.uses.empty() && instruction.defs.size() == 1 &&
        instruction.defs.front().mode.bits > 16 && !release6(subtarget_)) {
        result.distinct.emplace_back(instruction.defs.front(), instruction.uses.front());
    }
    // A multiword instruction may write its temporary before it has
    // all the bits of its result. Publish that timing to the allocator.
    if (instruction.kind != machine::InstructionKind::Call)
        for (auto def : instruction.defs) if (def.kind == machine::RegisterKind::Virtual)
            for (auto reg : instruction.clobbers) result.distinct.emplace_back(def, reg);
    return result;
}

bool MachineLowerer::add_scratch_clobbers(const machine::Function& function,
                          machine::Instruction& instruction, unsigned mask) const {
    const auto mode = subtarget_.has_feature(Feature::Mips3) ? machine::i64 : machine::i32;
    bool changed = false;
    for (unsigned i = 0; i < scratch_register_names.size(); ++i) {
        if ((scratch_channels_ & mask & (1U << i)) == 0) continue;
        const auto scratch = machine::Register::physical_register(
            staging_gpr(function, i), mode);
        if (std::find(instruction.clobbers.begin(), instruction.clobbers.end(),
                      scratch) == instruction.clobbers.end()) {
            instruction.clobbers.push_back(scratch);
            changed = true;
        }
    }
    return changed;
}

void MachineLowerer::select_scratch_clobbers(machine::Function& function, bool low) const {
    for (auto& block : function.blocks) for (auto& instruction : block.instructions) {
        if (instruction.opcode == Opcode::Uitofp && instruction.uses.size() == 1 &&
            instruction.uses.front().mode.bits == 32 && !instruction.defs.empty()) {
            for (unsigned fp : {0U, 2U, 4U}) {
                if (fp == 4 && instruction.defs.front().mode.bits <= 32) continue;
                const auto reg = machine::Register::physical_register({fpr_physical_base + fp},
                    fp == 0 ? machine::i32 : instruction.defs.front().mode);
                if (std::ranges::find(instruction.clobbers, reg) == instruction.clobbers.end())
                    instruction.clobbers.push_back(reg);
            }
        }
        const bool clobbers = low
            ? !keeps_low_scratches(function, instruction)
            : uses_scratch_colors(instruction);
        if (clobbers) add_scratch_clobbers(function, instruction, low ? 3U : 12U);
    }
}

// The general and floating scratches that the expansion of `value`
// stages through in a naked function (word selection and
// split_materialization).
std::pair<unsigned, unsigned> MachineLowerer::naked_scratches(const machine::Function& function,
                                              const machine::Instruction& value) const {
    if (value.kind != machine::InstructionKind::Target) return {};
    const auto opcode = decode_opcode(value.opcode);
    if (opcode >= Opcode::AtomicLoad && opcode <= Opcode::AtomicFetchUpdate) {
        if (opcode == Opcode::AtomicLoad || opcode == Opcode::AtomicStore) return {2U, 0U};
        if (opcode == Opcode::AtomicAddDiscard) return {};
        return {opcode == Opcode::AtomicCompareExchange ? 6U : 4U, 0U};
    }
    switch (opcode) {
    case Opcode::GlobalAddress:
    case Opcode::GlobalLoadSigned:
    case Opcode::GlobalLoadUnsigned:
    case Opcode::GlobalLoadZeroWord:
    case Opcode::FglobalLoad:
    case Opcode::GlobalStore:
    case Opcode::FglobalStore: {
        // A data base addresses an object that is not thread-local.
        const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
        const bool tls = symbol && thread_local_object(hir_, *symbol);
        if (!tls && symbol && object_data_base(hir_, options_, *symbol) && !value.may_be_unaligned) return {};
        const bool stage = opcode == Opcode::FglobalLoad || opcode == Opcode::GlobalStore ||
                           opcode == Opcode::FglobalStore;
        return {unsigned(stage) + unsigned(tls), 0U};
    }
    case Opcode::UnalignedLoadSigned:
    case Opcode::UnalignedLoadUnsigned:
    case Opcode::UnalignedStore: {
        const bool store = opcode == Opcode::UnalignedStore;
        const auto data = store ? value.uses.back() : value.defs.front();
        const bool floating = data.kind == machine::RegisterKind::Physical
            ? data.id >= fpr_physical_base
            : function.virtual_register_classes[data.id] == machine::VirtualRegisterClass::Floating;
        if (floating || release6(subtarget_)) return {1U, 0U};
        if (data.mode.bits == 16) return {store ? 1U : 2U, 0U};
        return {};
    }
    case Opcode::TlsAddress:
    case Opcode::LoadSigned: case Opcode::LoadUnsigned: case Opcode::Store:
    case Opcode::Fload: case Opcode::Fstore: case Opcode::StackAddress:
    case Opcode::IncomingLoad: case Opcode::IncomingStore: case Opcode::IncomingAddress:
    case Opcode::OutgoingLoad: case Opcode::OutgoingStore:
        return {1U, 0U};
    case Opcode::Insert:
        // Staging the base preserves an overlapping field input.
        return {1U, 0U};
    case Opcode::Select:
        return {release6(subtarget_) ? 1U : 0U, 0U};
    case Opcode::IndexedLoadSigned:
    case Opcode::IndexedLoadUnsigned:
    case Opcode::IndexedAddress:
    case Opcode::FindexedLoad: {
        // A floating load's address, and a multiplier that is not a
        // power of two.
        const auto scale = std::get<machine::ImmediateOperand>(value.operands.back()).value;
        return {(opcode == Opcode::FindexedLoad ? 1U : 0U) +
                (scale > 1 && !std::has_single_bit(scale) ? 1U : 0U), 0U};
    }
    case Opcode::Fconstant: {
        const auto& immediate = std::get<machine::ImmediateOperand>(value.operands.front());
        if (immediate.value == 0 && immediate.high == 0) return {};
        const bool pair = value.defs.front().mode.bits == 64 && !subtarget_.has_feature(Feature::Mips3);
        if (prefer_float_literal(options_, subtarget_, hir_.address_bits, immediate) ||
            (pair && fpr_words_through_memory(subtarget_))) {
            return {literal_data_base(options_) || options_.code_model == CodeModel::Tiny ? 0U : 1U, 0U};
        }
        return {pair ? 2U : 1U, 0U};
    }
    case Opcode::Fabs: return {1U, 0U};
    case Opcode::FnegSign:
    case Opcode::Fcopysign: return {2U, 0U};
    case Opcode::Sitofp:
    case Opcode::Uitofp: {
        // A narrow general source is extended in a scratch.
        const auto source = value.uses.front();
        const bool general = source.kind == machine::RegisterKind::Physical
            ? source.id < fpr_physical_base
            : function.virtual_register_classes[source.id] == machine::VirtualRegisterClass::Integer;
        if (general && source.mode.bits == 32 && opcode == Opcode::Uitofp)
            return {2U, value.defs.front().mode.bits > 32 ? 1U : 0U};
        return {general && source.mode.bits < 32 ? 1U : 0U, 0U};
    }
    // The truncated word of a signed or narrow conversion.
    case Opcode::Fptosi: return {0U, 1U};
    case Opcode::Fptoui: return {0U, value.defs.front().mode.bits < 32 ? 1U : 0U};
    case Opcode::FloatCondition:
        return {0U, decode_opcode(value.condition_predicate) == Opcode::Fiszero ? 1U : 0U};
    case Opcode::Rotl:
        return {std::holds_alternative<machine::ImmediateOperand>(value.operands.at(1)) ? 0U : 1U, 0U};
    case Opcode::Patch: return {value.defs.size() == 2 ? 1U : 2U, 0U};
    default: return {};
    }
}

// In a naked function, a value that one instruction forms without
// reading a register (a constant, an address, or a pure machine
// instruction's result) is formed again before each instruction that
// reads it, where the source writes it: no register holds it between.
void MachineLowerer::form_naked_values_at_uses(machine::Function& function) {
    const auto formed = [](const machine::Instruction& value) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::Constant:
        case Opcode::Fconstant:
        case Opcode::GlobalAddress:
        case Opcode::LabelAddress:
        case Opcode::GlobalHigh:
        case Opcode::Machine: break;
        default: return false;
        }
        return value.kind == machine::InstructionKind::Target && value.uses.empty() &&
            value.defs.size() == 1 && value.defs.front().kind == machine::RegisterKind::Virtual &&
            value.clobbers.empty() && !value.may_load && !value.may_store &&
            !value.has_side_effects && !value.patch;
    };
    struct Definition {
        machine::Instruction instruction;
        std::size_t block{};
        std::size_t index{};
        unsigned readers{};
    };
    std::unordered_map<std::uint32_t, Definition> definitions;
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        const auto& code = function.blocks[block].instructions;
        for (std::size_t index = 0; index < code.size(); ++index)
            if (formed(code[index])) definitions.emplace(code[index].defs.front().id, Definition{code[index], block, index});
    }
    if (definitions.empty()) return;
    // The formed values that `value` reads, each once; a PHI reads
    // them at the end of its predecessors and keeps the definitions.
    const auto reads = [&](const machine::Instruction& value) {
        std::vector<std::uint32_t> ids;
        if (phi_instruction(value)) return ids;
        for (const auto use : value.uses)
            if (use.kind == machine::RegisterKind::Virtual && definitions.contains(use.id) &&
                std::ranges::find(ids, use.id) == ids.end()) ids.push_back(use.id);
        return ids;
    };
    for (const auto& block : function.blocks)
        for (const auto& value : block.instructions)
            for (const auto id : reads(value)) ++definitions.at(id).readers;
    const auto rename = [](machine::Instruction& value, std::uint32_t from, std::uint32_t to) {
        for (auto& reg : value.uses)
            if (reg.kind == machine::RegisterKind::Virtual && reg.id == from) reg.id = to;
        for (auto& reg : value.defs)
            if (reg.kind == machine::RegisterKind::Virtual && reg.id == from) reg.id = to;
        for (auto& operand : value.operands)
            if (auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                reg && reg->value.kind == machine::RegisterKind::Virtual && reg->value.id == from) reg->value.id = to;
    };
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        auto& code = function.blocks[block].instructions;
        std::vector<machine::Instruction> result;
        result.reserve(code.size());
        for (std::size_t index = 0; index < code.size(); ++index) {
            for (const auto id : reads(code[index])) {
                const auto& definition = definitions.at(id);
                // A lone reader right after the definition reads it there.
                if (definition.readers == 1 && definition.block == block && definition.index + 1 == index) continue;
                auto clone = definition.instruction;
                const auto mode = clone.defs.front().mode;
                const auto fresh = function.virtual_register_classes[id] == machine::VirtualRegisterClass::Floating
                    ? create_floating_temporary(function, clone.location, "naked.formed", mode)
                    : create_integer_temporary(function, mode, clone.location, "naked.formed");
                function.rematerialized_immediates[fresh.id] = function.rematerialized_immediates[id];
                clone.location = code[index].location;
                rename(clone, id, fresh.id);
                rename(code[index], id, fresh.id);
                result.push_back(std::move(clone));
            }
            result.push_back(std::move(code[index]));
        }
        code = std::move(result);
    }
    // Definitions that each of their readers forms again.
    std::unordered_set<std::uint32_t> read;
    for (const auto& block : function.blocks)
        for (const auto& value : block.instructions)
            for (const auto use : value.uses)
                if (use.kind == machine::RegisterKind::Virtual) read.insert(use.id);
    for (auto& block : function.blocks)
        std::erase_if(block.instructions, [&](const machine::Instruction& value) {
            return formed(value) && definitions.contains(value.defs.front().id) &&
                !read.contains(value.defs.front().id);
        });
}

// Gives each instruction of a naked function the scratches that its
// expansion stages through as early definitions, which allocation
// colors with registers that no operand or value live across it holds.
void MachineLowerer::add_expansion_scratches(machine::Function& function) {
    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            if (result_definitions(value) != value.defs.size()) continue;
            const auto [general, floating] = naked_scratches(function, value);
            for (unsigned index = 0; index < general + floating; ++index) {
                const auto scratch = index < general
                    ? create_integer_temporary(function, subtarget_.has_feature(Feature::Mips3) ? machine::i64 : machine::i32,
                                               value.location, "naked.scratch")
                    : create_floating_temporary(function, value.location, "naked.scratch",
                                                scratch_fpr_mode(value));
                value.constraints.push_back({machine::OperandConstraint::Role::Def,
                                             static_cast<std::uint16_t>(value.defs.size()),
                                             machine::OperandConstraint::Kind::Early, 0, {}});
                value.defs.push_back(scratch);
            }
        }
    }
}

// The width of the floating scratch of a comparison with zero or of a
// conversion's truncated word.
machine::IntegerMode MachineLowerer::scratch_fpr_mode(const machine::Instruction& value) {
    const auto bits = value.opcode == Opcode::FloatCondition ? value.uses.front().mode.bits
                                                             : value.defs.front().mode.bits;
    return bits > 32 ? machine::i64 : machine::i32;
}

// Candidates for forming at reads or restoring a split color. Bound
// the full recipe by the load-to-use latency (one word at size goals).
// A read may fold an address's low part, a restore needs both words.
std::optional<unsigned> MachineLowerer::formation_instructions(
    const machine::Function& function,
    const machine::Instruction& definition) const {
    if (!options_.rematerialize || naked_ ||
        definition.kind != machine::InstructionKind::Target ||
        definition.defs.size() != 1 || !definition.uses.empty() ||
        definition.operands.size() != 1) {
        return std::nullopt;
    }
    const auto target = definition.defs.front();
    if (target.kind != machine::RegisterKind::Virtual ||
        function.virtual_register_classes[target.id] !=
            machine::VirtualRegisterClass::Integer ||
        target.mode.bits > (subtarget_.has_feature(Feature::Mips3) ? 64U : 32U)) {
        return std::nullopt;
    }
    std::optional<unsigned> instructions;
    const auto* immediate =
        std::get_if<machine::ImmediateOperand>(&definition.operands.front());
    const auto* symbol =
        std::get_if<machine::SymbolOperand>(&definition.operands.front());
    const bool absolute = symbol && pic_ == PicModel::None &&
        !(hir_.address_bits > 32 && options_.code_model == CodeModel::Large) &&
        !absolute_unreachable(*symbol);
    switch (decode_opcode(definition.opcode)) {
    case Opcode::Constant:
        if (immediate) {
            instructions = subtarget_.integer_constant_materialization_cost(
                {target.mode.bits, immediate->value, immediate->high,
                 immediate->is_signed});
        }
        break;
    case Opcode::GlobalAddress:
        if (absolute) {
            instructions = object_data_base(hir_, options_, *symbol) ? 1U : 2U;
        }
        break;
    case Opcode::GlobalHigh:
        if (absolute) instructions = 1;
        break;
    case Opcode::StackAddress: instructions = 1; break;
    default: break;
    }
    const bool size = options_.optimize_for == OptimizationGoal::Size ||
                      options_.optimize_for == OptimizationGoal::MinimumSize;
    const auto reload = size ? 1U : subtarget_.integer_reload_latency(target.mode.bits).value_or(1U);
    if (!instructions || *instructions > reload) return std::nullopt;
    return instructions;
}

} // namespace detail

} // namespace cross::mips
